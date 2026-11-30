// Neurosonde — scenes: what the knobs say, blended. Every parameter as one normalised value (0..1, in the plug-in's
// parameter order) is a "sound". Sounds are kept as presets (factory + the user's, on disk), as snapshots (in the
// session), and placed on a timeline as segments (seconds). The audio thread turns the knob values into the values
// the instrument plays:
//   knobs -> preset morph A..B (when on) -> timeline (the segment under the playhead; a gliding segment morphs in from
//   the one before it, a cutting one switches) -> recall glide -> out
// (the patch notes' words are added after this, in the processor). Choices and switches change at the midpoint of a
// blend; everything else moves continuously, block by block. A snapshot also keeps a loop of the input it heard: while
// the timeline plays, those loops become what the network hears (crossfaded across glides, switched at cuts).
// No allocation and no blocking on the audio thread: the message thread publishes under a spin lock, the audio thread
// copies with a try-lock when the version changed; audio loops are kept alive by the message thread.
#pragma once
#include <juce_core/juce_core.h>
#include <juce_audio_basics/juce_audio_basics.h>
#include <vector>
#include <atomic>
#include <algorithm>
#include <memory>
#include <cmath>

namespace ns
{
using Sound = std::vector<float>;

struct ParamMeta
{
    juce::String id;
    int steps = 0;            // 0 continuous; n > 1: a choice of n items (a switch is 2)
    bool morphable = true;    // presets / the preset morph move it (the learning settings and bus formats stay)
    bool captured = true;     // snapshots keep it and the timeline plays it: everything but the timeline's and the preset
                              // morph's own controls and the bus layout
};

/** a blend of one parameter: continuous ones linearly, choices and switches change at the midpoint */
inline float blendParam (const ParamMeta& m, float a, float b, float t)
{
    if (m.steps > 1) return t < 0.5f ? a : b;   // a choice switches once, half way (never through the items in between)
    return juce::jlimit (0.0f, 1.0f, a + (b - a) * t);
}

/** a snapshot placed on the timeline: from `start` for `len` seconds. A cut switches to its scene; otherwise the first
    `glide` seconds morph from the scene before it (the segment that ends where it starts) into it */
struct Segment { double start = 0, len = 4; int snap = 0; bool cut = false; double glide = 2; };

/** a snapshot's loop of the input it heard: stereo, seamless (the end runs on into the start) */
struct SnapAudio
{
    juce::AudioBuffer<float> buf; double rate = 48000;
    std::array<float, 48> overview {};   // peaks for the chip
    /** the saved form (FLAC, base64), made once: the loop never changes (a copy starts without it) */
    struct Cache { juce::SpinLock lock; juce::String text; Cache() = default; Cache (const Cache&) {} Cache& operator= (const Cache&) { return *this; } };
    mutable Cache saved;
    int length() const { return buf.getNumSamples(); }
    void makeOverview()
    {
        overview.fill (0.0f);
        const int n = length(); if (n <= 0) return;
        for (int c = 0; c < std::min (2, buf.getNumChannels()); ++c)
            for (int i = 0; i < n; ++i)
            {
                auto& o = overview[(size_t) std::min (47, i * 48 / n)];
                o = std::max (o, std::abs (buf.getSample (c, i)));
            }
    }
};
using SnapAudioPtr = std::shared_ptr<const SnapAudio>;

/** the timeline's segments, ready to play: sorted by start, clipped to the length, each knows the one it glides from */
struct TimelineMap
{
    struct Seg { double start = 0, end = 0, glide = 0; int snap = 0; bool cut = true; int from = -1; int index = -1; };
    struct At { int seg = -1, from = -1; float w = 1.0f; };   // seg -1: a gap. from -1: the glide comes from the knobs
    static constexpr double kJoin = 0.5;                       // a gap this short before a glide still joins the two

    static float smooth (float u) { u = juce::jlimit (0.0f, 1.0f, u); return u * u * (3.0f - 2.0f * u); }

    static std::vector<Seg> build (const std::vector<Segment>& in, double length, int nSnaps)
    {
        std::vector<Seg> s;
        for (int k = 0; k < (int) in.size(); ++k)
        {
            const auto& g = in[(size_t) k];
            if (! juce::isPositiveAndBelow (g.snap, nSnaps) || g.start >= length || g.len <= 1e-6) continue;
            Seg q; q.start = std::max (0.0, g.start); q.end = std::min (length, g.start + g.len); q.snap = g.snap; q.cut = g.cut;
            q.glide = g.cut ? 0.0 : juce::jlimit (0.0, q.end - q.start, g.glide); q.index = k;
            if (q.end > q.start) s.push_back (q);
        }
        std::stable_sort (s.begin(), s.end(), [] (const Seg& a, const Seg& b) { return a.start < b.start; });
        for (int b = 0; b < (int) s.size(); ++b)
        {
            auto& B = s[(size_t) b];
            if (B.glide <= 0) continue;
            // the scene before: what plays just before it starts, else the last one to end within kJoin of its start
            int best = -1;
            for (int a = 0; a < b; ++a) if (s[(size_t) a].end >= B.start - 1e-9 && s[(size_t) a].start < B.start + 1e-12) best = a;
            if (best < 0)
            {
                double bestEnd = -1;
                for (int a = 0; a < b; ++a) if (s[(size_t) a].end >= B.start - kJoin && s[(size_t) a].end > bestEnd) { bestEnd = s[(size_t) a].end; best = a; }
            }
            B.from = best;
        }
        return s;
    }
    /** what plays at t seconds (0 .. length): the latest-starting segment under t; in its glide, how far it has come */
    static At at (const Seg* s, int n, double t)
    {
        At r;
        for (int k = 0; k < n; ++k) if (s[k].start <= t + 1e-12 && t < s[k].end) r.seg = k;
        if (r.seg < 0) return r;
        const auto& B = s[r.seg];
        if (B.glide > 0 && t - B.start < B.glide) { r.w = smooth ((float) ((t - B.start) / B.glide)); r.from = B.from; }
        return r;
    }
};

/** where the timeline is: computed by the processor from the host's playhead or its own clock (seconds) */
struct TimelinePos { bool active = false; double t = 0, length = 30; };

/** the last seconds of the input the network hears (audio thread writes, the message thread copies out) */
class InputRing
{
public:
    void prepare (double sr, double seconds)
    {
        rate = sr; size = std::max (1024, (int) std::ceil (sr * seconds));
        l.assign ((size_t) size, 0.0f); r.assign ((size_t) size, 0.0f); written.store (0);
    }
    void push (const float* a, const float* b, int n)
    {
        if (size <= 0) return;
        int64_t w = written.load (std::memory_order_relaxed);
        for (int i = 0; i < n; ++i) { const auto p = (size_t) (w % size); l[p] = a[i]; r[p] = b[i]; ++w; }
        written.store (w, std::memory_order_release);
    }
    double sampleRate() const { return rate; }
    int64_t samplesWritten() const { return written.load(); }
    /** the newest `n` samples (or as many as there are), oldest first */
    int copyLast (int n, juce::AudioBuffer<float>& out) const
    {
        const int64_t w = written.load (std::memory_order_acquire);
        n = (int) std::min<int64_t> ({ (int64_t) n, w, (int64_t) size - 4096 });   // (room for the block being written)
        if (n <= 0) return 0;
        out.setSize (2, n);
        for (int i = 0; i < n; ++i) { const auto p = (size_t) ((w - n + i) % size); out.setSample (0, i, l[p]); out.setSample (1, i, r[p]); }
        return n;
    }
    /** a seamless loop of the last `seconds` (the material just after the loop is crossfaded into its head); null when
        there is too little or it is silent */
    SnapAudioPtr takeLoop (double seconds, double fadeSeconds = 0.05, float silence = 0.001f) const
    {
        const int L = (int) std::round (seconds * rate), X = std::max (16, (int) std::round (fadeSeconds * rate));
        juce::AudioBuffer<float> src;
        const int got = copyLast (L + X, src);
        if (got < X + (int) (0.5 * rate)) return nullptr;
        const int len = got - X;
        auto a = std::make_shared<SnapAudio>(); a->rate = rate; a->buf.setSize (2, len);
        float peak = 0;
        for (int c = 0; c < 2; ++c)
        {
            const float* s = src.getReadPointer (c); float* d = a->buf.getWritePointer (c);
            for (int i = 0; i < len; ++i) d[i] = s[i];
            // the head: the samples that follow the loop's end fade out while the loop's own start fades in, so the end
            // (s[len - 1]) runs straight on into the start (s[len]) as it did when it was played (equal power)
            for (int i = 0; i < X && i < len; ++i)
            {
                const float u = (float) (i + 0.5f) / (float) X;
                d[i] = s[len + i] * std::cos (u * juce::MathConstants<float>::halfPi) + s[i] * std::sin (u * juce::MathConstants<float>::halfPi);
            }
            for (int i = 0; i < len; ++i) peak = std::max (peak, std::abs (d[i]));
        }
        if (peak < silence) return nullptr;
        a->makeOverview();
        return a;
    }
private:
    std::vector<float> l, r; int size = 0; double rate = 48000; std::atomic<int64_t> written { 0 };
};

/** a loop at another sample rate (cubic, wrapping round, so it stays seamless) */
inline SnapAudioPtr resampleLoop (const SnapAudio& a, double toRate)
{
    if (std::abs (a.rate - toRate) < 1e-6 || a.length() < 4) return std::make_shared<SnapAudio> (a);
    const int n = a.length(), m = std::max (4, (int) std::round (n * toRate / a.rate));
    auto o = std::make_shared<SnapAudio>(); o->rate = toRate; o->buf.setSize (2, m);
    const double step = (double) n / m;
    for (int c = 0; c < 2; ++c)
    {
        const float* s = a.buf.getReadPointer (std::min (c, a.buf.getNumChannels() - 1)); float* d = o->buf.getWritePointer (c);
        for (int k = 0; k < m; ++k)
        {
            const double x = k * step; const int i = (int) x; const float f = (float) (x - i);
            const float y0 = s[(i - 1 + n) % n], y1 = s[i % n], y2 = s[(i + 1) % n], y3 = s[(i + 2) % n];
            d[k] = y1 + 0.5f * f * (y2 - y0 + f * (2 * y0 - 5 * y1 + 4 * y2 - y3 + f * (3 * (y1 - y2) + y3 - y0)));
        }
    }
    o->overview = a.overview;
    return o;
}

class SceneEngine
{
public:
    static constexpr int kMaxSnaps = 64, kMaxSegs = 256;

    void init (std::vector<ParamMeta> m)
    {
        meta = std::move (m); n = (int) meta.size();
        const size_t N = (size_t) n;
        pendSnaps.assign (N * kMaxSnaps, 0); liveSnaps.assign (N * kMaxSnaps, 0);
        pendSegs.assign (kMaxSegs, {}); liveSegs.assign (kMaxSegs, {});
        pendA.assign (N, 0); pendB.assign (N, 0); liveA.assign (N, 0); liveB.assign (N, 0);
        last.assign (N, 0); glideFrom.assign (N, 0); latch.assign (N, 0);
        for (auto& p : pendLoops) p = nullptr;
        for (auto& p : liveLoops) p = nullptr;
    }
    int size() const { return n; }
    const std::vector<ParamMeta>& params() const { return meta; }

    // ---- message thread ------------------------------------------------------------------------------------------
    /** the snapshots' sounds and their loops (at the playing sample rate; the caller keeps them alive until
        `audioHasSeenLatest()`) */
    void publishSnapshots (const std::vector<Sound>& snaps, const std::vector<const SnapAudio*>& loops = {})
    {
        const juce::SpinLock::ScopedLockType l (lock);
        nPendSnaps = std::min ((int) snaps.size(), kMaxSnaps);
        for (int s = 0; s < nPendSnaps; ++s)
            for (int i = 0; i < n; ++i) pendSnaps[(size_t) (s * n + i)] = i < (int) snaps[(size_t) s].size() ? snaps[(size_t) s][(size_t) i] : 0.0f;
        for (int s = 0; s < kMaxSnaps; ++s) pendLoops[(size_t) s] = s < nPendSnaps && s < (int) loops.size() ? loops[(size_t) s] : nullptr;
        version.fetch_add (1);
    }
    void publishSegments (const std::vector<TimelineMap::Seg>& s)
    {
        const juce::SpinLock::ScopedLockType l (lock);
        nPendSegs = std::min ((int) s.size(), kMaxSegs);
        for (int k = 0; k < nPendSegs; ++k) pendSegs[(size_t) k] = s[(size_t) k];
        version.fetch_add (1);
    }
    /** the two ends of the preset morph (empty = none) */
    void publishAB (const Sound& a, const Sound& b)
    {
        const juce::SpinLock::ScopedLockType l (lock);
        pendHaveAB = (int) a.size() == n && (int) b.size() == n;
        if (pendHaveAB) { std::copy (a.begin(), a.end(), pendA.begin()); std::copy (b.begin(), b.end(), pendB.begin()); }
        version.fetch_add (1);
    }
    /** a recall: glide from what is playing now to the new knob values over `seconds` */
    void requestGlide (double seconds) { glideSeconds.store (seconds); glideRequest.fetch_add (1); }
    /** the audio thread plays what was published last (so older loops may go) */
    bool audioHasSeenLatest() const { return seenShared.load() == version.load(); }

    // ---- audio thread --------------------------------------------------------------------------------------------
    /** values: in = the knobs, out = what plays (before the words). morphOn / morph: the preset morph. */
    void process (float* values, double blockSeconds, bool morphOn, float morph, const TimelinePos& tl)
    {
        sync();
        if (morphOn && haveAB)
            for (int i = 0; i < n; ++i)
                if (meta[(size_t) i].morphable) values[i] = blendParam (meta[(size_t) i], liveA[(size_t) i], liveB[(size_t) i], morph);
        pos = tl; posValid = tl.active && nSegs > 0 && nSnaps > 0;
        bool active = false; int seg = -1; float w = 1;
        if (posValid)
        {
            const auto at = TimelineMap::at (liveSegs.data(), nSegs, tl.t);
            // entering a segment (or starting): what the knobs say now is where a glide from the knobs starts
            const double key0 = at.seg >= 0 ? liveSegs[(size_t) at.seg].start : -1.0; const int key1 = at.seg >= 0 ? liveSegs[(size_t) at.seg].snap : -1;
            if (key0 != lastStart || key1 != lastSnap || ! wasActive) std::copy (values, values + n, latch.begin());
            lastStart = key0; lastSnap = key1;
            if (at.seg >= 0)
            {
                const auto& B = liveSegs[(size_t) at.seg];
                const int sb = juce::jlimit (0, nSnaps - 1, B.snap);
                const float* vb = &liveSnaps[(size_t) (sb * n)];
                const float* va = at.w < 1.0f ? (at.from >= 0 ? &liveSnaps[(size_t) (juce::jlimit (0, nSnaps - 1, liveSegs[(size_t) at.from].snap) * n)] : latch.data()) : nullptr;
                for (int i = 0; i < n; ++i)
                {
                    if (! meta[(size_t) i].captured) continue;
                    values[i] = va != nullptr ? blendParam (meta[(size_t) i], va[i], vb[i], at.w) : vb[i];
                }
                seg = B.index; w = at.w;
            }
            active = true;
        }
        wasActive = active;
        timelineActive.store (active); currentSeg.store (seg); segW.store (w);
        // a recall glides from what was playing
        if (const int req = glideRequest.load(); req != glideSeen)
        {
            glideSeen = req; std::copy (last.begin(), last.end(), glideFrom.begin());
            glideLen = std::max (0.0, glideSeconds.load()); glidePos = 0; gliding = glideLen > 1e-3 && primed;
        }
        if (gliding)
        {
            glidePos += blockSeconds;
            const float t = (float) juce::jlimit (0.0, 1.0, glidePos / glideLen);
            const float e = t * t * (3 - 2 * t);
            for (int i = 0; i < n; ++i) if (meta[(size_t) i].captured) values[i] = blendParam (meta[(size_t) i], glideFrom[(size_t) i], values[i], e);
            if (t >= 1) gliding = false;
        }
        isGlidingNow.store (gliding);
        std::copy (values, values + n, last.begin()); primed = true;
    }

    /** the network's input while the timeline plays (after process() for the same block): the segments' loops instead of
        (mode 1) or on top of (mode 2) the live input; mode 0: the live input. Returns false when the live input is
        what plays unchanged (out is then untouched). */
    bool renderInput (const float* inL, const float* inR, float* outL, float* outR, int count, int mode, double sr)
    {
        float tgt[kMaxSnaps]; float tgtLive = 1.0f;
        std::fill (tgt, tgt + kMaxSnaps, 0.0f);
        const double t1 = pos.t + count / std::max (1.0, sr);
        if (mode != 0 && posValid)
        {
            const auto at = TimelineMap::at (liveSegs.data(), nSegs, std::min (t1, pos.length - 1e-9));
            if (at.seg >= 0)
            {
                tgtLive = 0.0f;
                auto give = [&] (const TimelineMap::Seg& s, float g)
                {
                    const int sn = juce::jlimit (0, nSnaps - 1, s.snap);
                    if (liveLoops[(size_t) sn] != nullptr && liveLoops[(size_t) sn]->length() > 0) { tgt[sn] += g; anchor[(size_t) sn] = s.start; }
                    else tgtLive += g;   // no audio: the live input
                };
                const auto& B = liveSegs[(size_t) at.seg];
                give (B, at.w);
                if (at.w < 1.0f) { if (at.from >= 0) give (liveSegs[(size_t) at.from], 1.0f - at.w); else tgtLive += 1.0f - at.w; }
            }
            if (mode == 2) tgtLive = 1.0f;
        }
        bool any = std::abs (tgtLive - 1.0f) > 1e-6f || std::abs (gLive - 1.0f) > 1e-6f;
        for (int s = 0; s < kMaxSnaps && ! any; ++s) any = tgt[s] > 0 || g[(size_t) s] > 0;
        if (! any) return false;
        const float inv = 1.0f / (float) std::max (1, count);
        for (int i = 0; i < count; ++i)
        {
            const float gl = gLive + (tgtLive - gLive) * (float) (i + 1) * inv;
            outL[i] = inL[i] * gl; outR[i] = inR[i] * gl;
        }
        for (int s = 0; s < kMaxSnaps; ++s)
        {
            const float g0 = g[(size_t) s], g1 = tgt[s];
            if (g0 <= 0 && g1 <= 0) continue;
            const SnapAudio* a = s < nSnaps ? liveLoops[(size_t) s] : nullptr;
            if (a == nullptr || a->length() <= 0) continue;
            const int len = a->length();
            const float* l = a->buf.getReadPointer (0); const float* r = a->buf.getReadPointer (std::min (1, a->buf.getNumChannels() - 1));
            // the loop starts with its segment: its place follows the timeline's clock (and runs on from the last block
            // when that is within a sample or two of it: no repeated or skipped samples from rounding)
            double p = std::fmod ((pos.t - anchor[(size_t) s]) * a->rate, (double) len); if (p < 0) p += len;
            int k = (int) std::llround (p) % len;
            if (g0 > 0) { int d = std::abs (k - cont[(size_t) s]); d = std::min (d, len - d); if (d <= 2) k = cont[(size_t) s] % len; }
            for (int i = 0; i < count; ++i)
            {
                const float gg = g0 + (g1 - g0) * (float) (i + 1) * inv;
                outL[i] += l[k] * gg; outR[i] += r[k] * gg;
                if (++k >= len) k = 0;
            }
            cont[(size_t) s] = k;
        }
        gLive = tgtLive;
        for (int s = 0; s < kMaxSnaps; ++s) g[(size_t) s] = tgt[s];
        return true;
    }

    bool isGliding() const { return isGlidingNow.load(); }
    bool timelineIsActive() const { return timelineActive.load(); }
    /** the segment playing (its index in the processor's list; -1 none) and how far its glide has come */
    int segment() const { return currentSeg.load(); }
    float segmentProgress() const { return segW.load(); }

private:
    void sync()
    {
        const int v = version.load();
        if (v == seen) return;
        const juce::SpinLock::ScopedTryLockType l (lock);
        if (! l.isLocked()) return;   // next block
        nSnaps = nPendSnaps; nSegs = nPendSegs; haveAB = pendHaveAB;
        std::copy (pendSnaps.begin(), pendSnaps.begin() + (ptrdiff_t) nSnaps * n, liveSnaps.begin());
        std::copy (pendSegs.begin(), pendSegs.begin() + nSegs, liveSegs.begin());
        liveLoops = pendLoops;
        if (haveAB) { std::copy (pendA.begin(), pendA.end(), liveA.begin()); std::copy (pendB.begin(), pendB.end(), liveB.begin()); }
        seen = v; seenShared.store (v);
    }

    std::vector<ParamMeta> meta; int n = 0;
    juce::SpinLock lock; std::atomic<int> version { 0 }, seenShared { -1 }; int seen = -1;
    std::vector<float> pendSnaps, liveSnaps; int nPendSnaps = 0, nSnaps = 0;
    std::vector<TimelineMap::Seg> pendSegs, liveSegs; int nPendSegs = 0, nSegs = 0;
    std::array<const SnapAudio*, kMaxSnaps> pendLoops {}, liveLoops {};
    std::vector<float> pendA, pendB, liveA, liveB; bool pendHaveAB = false, haveAB = false;
    std::vector<float> last, glideFrom, latch; bool primed = false;
    std::atomic<int> glideRequest { 0 }; int glideSeen = 0; std::atomic<double> glideSeconds { 2.0 };
    double glideLen = 0, glidePos = 0; bool gliding = false;
    TimelinePos pos; bool posValid = false, wasActive = false; double lastStart = -2; int lastSnap = -2;
    std::array<float, kMaxSnaps> g {}; float gLive = 1.0f; std::array<double, kMaxSnaps> anchor {}; std::array<int, kMaxSnaps> cont {};
    std::atomic<bool> timelineActive { false }, isGlidingNow { false }; std::atomic<int> currentSeg { -1 }; std::atomic<float> segW { 1.0f };
};
} // namespace ns
