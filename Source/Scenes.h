// Neurosonde — scenes: what the knobs say, blended. Every parameter as one normalised value (0..1, in the plug-in's
// parameter order) is a "sound". Sounds are kept as presets (factory + the user's, on disk), as snapshots (in the
// session), and placed on a timeline. The audio thread turns the knob values into the values the instrument plays:
//   knobs -> preset morph A..B (when on) -> timeline (morph between markers, or hard cuts) -> recall glide -> out
// (the patch notes' words are added after this, in the processor). Choices and switches change at the midpoint of a
// blend; everything else moves continuously, block by block. No allocation and no blocking on the audio thread: the
// message thread publishes under a spin lock, the audio thread copies with a try-lock when the version changed.
#pragma once
#include <juce_core/juce_core.h>
#include <vector>
#include <atomic>
#include <algorithm>
#include <cmath>

namespace ns
{
using Sound = std::vector<float>;

struct ParamMeta
{
    juce::String id;
    int steps = 0;            // 0 continuous; n > 1: a choice of n items (a switch is 2)
    bool morphable = true;    // presets / snapshots / timeline / glide move it (the learning settings and bus formats stay)
};

/** a blend of one parameter: continuous ones linearly, choices and switches change at the midpoint */
inline float blendParam (const ParamMeta& m, float a, float b, float t)
{
    if (m.steps > 1) return t < 0.5f ? a : b;   // a choice switches once, half way (never through the items in between)
    return juce::jlimit (0.0f, 1.0f, a + (b - a) * t);
}

struct Marker { double beat = 0; int snap = 0; };

/** where the timeline is: computed by the processor from the host's playhead or its own clock */
struct TimelinePos { bool active = false; bool cut = false; double beat = 0, lengthBeats = 16; };

class SceneEngine
{
public:
    static constexpr int kMaxSnaps = 64, kMaxMarkers = 256;

    void init (std::vector<ParamMeta> m)
    {
        meta = std::move (m); n = (int) meta.size();
        const size_t N = (size_t) n;
        pendSnaps.assign (N * kMaxSnaps, 0); liveSnaps.assign (N * kMaxSnaps, 0);
        pendMarkers.assign (kMaxMarkers, {}); liveMarkers.assign (kMaxMarkers, {});
        pendA.assign (N, 0); pendB.assign (N, 0); liveA.assign (N, 0); liveB.assign (N, 0);
        last.assign (N, 0); glideFrom.assign (N, 0); scratch.assign (N, 0);
    }
    int size() const { return n; }
    const std::vector<ParamMeta>& params() const { return meta; }

    // ---- message thread ------------------------------------------------------------------------------------------
    void publishSnapshots (const std::vector<Sound>& snaps)
    {
        const juce::SpinLock::ScopedLockType l (lock);
        nPendSnaps = std::min ((int) snaps.size(), kMaxSnaps);
        for (int s = 0; s < nPendSnaps; ++s)
            for (int i = 0; i < n; ++i) pendSnaps[(size_t) (s * n + i)] = i < (int) snaps[(size_t) s].size() ? snaps[(size_t) s][(size_t) i] : 0.0f;
        ++version;
    }
    void publishMarkers (std::vector<Marker> m)
    {
        std::sort (m.begin(), m.end(), [] (const Marker& a, const Marker& b) { return a.beat < b.beat; });
        const juce::SpinLock::ScopedLockType l (lock);
        nPendMarkers = std::min ((int) m.size(), kMaxMarkers);
        for (int k = 0; k < nPendMarkers; ++k) pendMarkers[(size_t) k] = m[(size_t) k];
        ++version;
    }
    /** the two ends of the preset morph (empty = none) */
    void publishAB (const Sound& a, const Sound& b)
    {
        const juce::SpinLock::ScopedLockType l (lock);
        pendHaveAB = (int) a.size() == n && (int) b.size() == n;
        if (pendHaveAB) { std::copy (a.begin(), a.end(), pendA.begin()); std::copy (b.begin(), b.end(), pendB.begin()); }
        ++version;
    }
    /** a recall: glide from what is playing now to the new knob values over `seconds` */
    void requestGlide (double seconds) { glideSeconds.store (seconds); glideRequest.fetch_add (1); }

    // ---- audio thread --------------------------------------------------------------------------------------------
    /** values: in = the knobs, out = what plays (before the words). morphOn / morph: the preset morph. */
    void process (float* values, double blockSeconds, bool morphOn, float morph, const TimelinePos& tl)
    {
        sync();
        if (morphOn && haveAB)
            for (int i = 0; i < n; ++i)
                if (meta[(size_t) i].morphable) values[i] = blendParam (meta[(size_t) i], liveA[(size_t) i], liveB[(size_t) i], morph);
        timelineActive = false;
        if (tl.active && nMarkers > 0 && nSnaps > 0)
        {
            int a = -1, b = -1; double t = 0;
            locate (tl.beat, tl.lengthBeats, a, b, t);
            const int sa = juce::jlimit (0, nSnaps - 1, liveMarkers[(size_t) a].snap), sb = juce::jlimit (0, nSnaps - 1, liveMarkers[(size_t) b].snap);
            for (int i = 0; i < n; ++i)
            {
                if (! meta[(size_t) i].morphable) continue;
                const float va = liveSnaps[(size_t) (sa * n + i)], vb = liveSnaps[(size_t) (sb * n + i)];
                values[i] = tl.cut ? va : blendParam (meta[(size_t) i], va, vb, (float) t);
            }
            timelineActive = true; currentMarker = a; markerT = tl.cut ? 0.0f : (float) t;
        }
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
            for (int i = 0; i < n; ++i) if (meta[(size_t) i].morphable) values[i] = blendParam (meta[(size_t) i], glideFrom[(size_t) i], values[i], e);
            if (t >= 1) gliding = false;
        }
        std::copy (values, values + n, last.begin()); primed = true;
    }
    bool isGliding() const { return gliding; }
    bool timelineIsActive() const { return timelineActive; }
    int marker() const { return currentMarker; }
    float markerProgress() const { return markerT; }

    /** the two markers around a beat (wrapping round the loop) and how far between them; markers must be sorted */
    static void locate (const Marker* m, int count, double beat, double len, int& a, int& b, double& t)
    {
        len = std::max (1e-6, len);
        beat = std::fmod (std::fmod (beat, len) + len, len);
        a = count - 1;
        for (int k = 0; k < count; ++k) if (m[k].beat <= beat + 1e-9) a = k;
        b = (a + 1) % count;
        double span = m[b].beat - m[a].beat; if (span <= 1e-9) span += len;
        double into = beat - m[a].beat; if (into < 0) into += len;
        t = count > 1 ? juce::jlimit (0.0, 1.0, into / span) : 0.0;
    }

private:
    void locate (double beat, double len, int& a, int& b, double& t) const { locate (liveMarkers.data(), nMarkers, beat, len, a, b, t); }
    void sync()
    {
        const int v = version.load();
        if (v == seen) return;
        const juce::SpinLock::ScopedTryLockType l (lock);
        if (! l.isLocked()) return;   // next block
        nSnaps = nPendSnaps; nMarkers = nPendMarkers; haveAB = pendHaveAB;
        std::copy (pendSnaps.begin(), pendSnaps.begin() + (ptrdiff_t) nSnaps * n, liveSnaps.begin());
        std::copy (pendMarkers.begin(), pendMarkers.begin() + nMarkers, liveMarkers.begin());
        if (haveAB) { std::copy (pendA.begin(), pendA.end(), liveA.begin()); std::copy (pendB.begin(), pendB.end(), liveB.begin()); }
        seen = v;
    }

    std::vector<ParamMeta> meta; int n = 0;
    juce::SpinLock lock; std::atomic<int> version { 0 }; int seen = -1;
    std::vector<float> pendSnaps, liveSnaps; int nPendSnaps = 0, nSnaps = 0;
    std::vector<Marker> pendMarkers, liveMarkers; int nPendMarkers = 0, nMarkers = 0;
    std::vector<float> pendA, pendB, liveA, liveB; bool pendHaveAB = false, haveAB = false;
    std::vector<float> last, glideFrom, scratch; bool primed = false;
    std::atomic<int> glideRequest { 0 }; int glideSeen = 0; std::atomic<double> glideSeconds { 2.0 };
    double glideLen = 0, glidePos = 0; bool gliding = false;
    bool timelineActive = false; int currentMarker = -1; float markerT = 0;
};
} // namespace ns
