// Neurosonde — two engines that work on what the instrument has heard and learned, still driven by the network's
// decoded Control every hop:
//   psola       pitch-synchronous overlap-add on the live-input corpus (Moulines & Charpentier 1990; Roads'
//               pitch-synchronous granular synthesis): the remembered sound's own periods, re-spaced at the decoded pitch
//   dictionary  a dictionary of spectral atoms learned online from the decoded envelopes by NMF (Lee & Seung 2001),
//               each atom played as its own drifting source
// Uses what Synths.h defines before `enum class Mode` (Engine, Control, Corpus, Unit, Rand, RealFFT, dbToGain,
// hzToMel, melToHz, kTwoPi); it never includes Synths.h. It opens namespace ns::dsp itself: include it at file scope
// after Synths.h's namespace is closed, or define NS_ENGINES_INSIDE_NAMESPACE before including it from inside
// namespace ns::dsp (the standard headers below are then already there).
#pragma once
#ifndef NS_ENGINES_INSIDE_NAMESPACE
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstdint>
#include <vector>
namespace ns::dsp
{
#endif

namespace spectral2
{
// (included from inside namespace ns::dsp without NS_ENGINES_INSIDE_NAMESPACE this file would define
// ns::dsp::ns::dsp::...; the line below fails to compile at once instead)
struct ScopeProbe {};
static_assert (sizeof (::ns::dsp::spectral2::ScopeProbe) == 1, "Spectral2.h: include at global scope, or define NS_ENGINES_INSIDE_NAMESPACE first");

/** a Hann window as a table over 0..1 (linear interpolation) */
struct HannTable
{
    static constexpr int N = 4096;
    std::array<float, N + 2> t {};
    HannTable() { for (int i = 0; i <= N + 1; ++i) t[(size_t) i] = (float) (0.5 - 0.5 * std::cos (2.0 * M_PI * std::min (i, N) / N)); }
    float operator() (float x) const
    {
        const float p = std::clamp (x, 0.0f, 1.0f) * (float) N; const int i = (int) p; const float f = p - (float) i;
        return t[(size_t) i] + (t[(size_t) i + 1] - t[(size_t) i]) * f;
    }
    static const HannTable& get() { static const HannTable h; return h; }
};

inline int nextPow2 (int x) { int p = 1; while (p < x) p <<= 1; return p; }

/** 4-point, 3rd-order Hermite interpolation between x0 and x1 (t in 0..1) */
inline float hermite (float xm1, float x0, float x1, float x2, float t)
{
    const float c = 0.5f * (x1 - xm1), v = x0 - x1, w = c + v, a = w + v + 0.5f * (x2 - x0), b = w + a;
    return ((a * t - b) * t + c) * t + x0;
}

inline float ringAt (const std::vector<float>& ring, int64_t i)
{
    const int64_t n = (int64_t) ring.size(); int64_t k = i % n; if (k < 0) k += n;
    return ring[(size_t) k];
}
inline float ringHermite (const std::vector<float>& ring, double pos)
{
    const double fl = std::floor (pos); const float t = (float) (pos - fl);
    const int64_t n = (int64_t) ring.size(); int64_t k = ((int64_t) fl - 1) % n; if (k < 0) k += n;
    const int64_t b = k + 1 == n ? 0 : k + 1, c = b + 1 == n ? 0 : b + 1, d = c + 1 == n ? 0 : c + 1;
    return hermite (ring[(size_t) k], ring[(size_t) b], ring[(size_t) c], ring[(size_t) d], t);
}

/** soft ceiling: untouched up to 2, never past 3.9 */
inline float softLimit (float x)
{
    const float a = std::abs (x);
    if (a <= 2.0f) return x;
    return std::copysign (2.0f + 1.9f * std::tanh ((a - 2.0f) / 1.9f), x);
}
} // namespace spectral2

// ---------------------------------------------------------------------------------------------------------------
/** TD-PSOLA / pitch-synchronous granular synthesis on the live-input corpus. The decoded latent chooses a remembered
    unit (the nearest, preferring one whose pitch is near the decoded f0); its loudest stretch becomes the region. The
    region is pitch-marked a little each hop, preallocated and bounded: a YIN period estimate per chunk (~21 ms), the
    first mark on the strongest peak (a glottal-closure-like epoch), each next one where the waveform's one-period
    neighbourhood best matches the last (normalised cross-correlation within +-15 % of the period), so the marks stay on
    the same feature period after period. A play head walks the region back and forth; once per period of the decoded
    f0 a Hann-windowed, zero-mean grain two source periods long (never longer than two output periods) is lifted from
    the mark nearest the play head and laid down — so the output repeats at the decoded pitch, exactly (grains are
    placed to the fraction of a sample), while each grain keeps the source's spectral envelope: its formants. Where the
    source has (almost) no energy near the asked-for pitch (a pure tone sent up two octaves) PSOLA has nothing to sample,
    and the grains are transposed toward f0 instead (see spawnPsola). Low decoded voicing or an unpitched region
    crossfades (equal power) to plain time-domain granular synthesis: grains at random places in the region.
    `character` scatters: PSOLA grains are drawn from further across the region, among periods of the same pitch
    (Roads' pitch-synchronous granular synthesis; the pitch stays), and the granular grains get shorter (90 → 20 ms).
    Changing region crossfades over 30 ms. Each source's level is measured and the output is set to the decoded
    loudness. Empty corpus (no valid units): the most recent half second heard; nothing heard: silence. */
struct PsolaEngine : Engine
{
    Corpus* corpus = nullptr;
    float formantShift = 0;     // semitones (a host parameter may set it): grains are read faster / slower, 0 keeps the formants
    float scanRate = 0.6f;      // the play head's speed through the region (x real time; it turns at the ends)

    // read-outs (a display, tests)
    float voiced = 0;           // the pitch-synchronous path's weight now (0 = granular)
    float transpose = 0;        // how far the last grain was transposed toward f0 (0: pure PSOLA, 1: resampled; see spawnPsola)
    float sourceHz = 0;         // the source's pitch under the play head (0 = unpitched / none)
    int marksFound = 0;         // pitch marks in the current region
    int64_t regionStart = 0, regionEnd = 0;

    static constexpr int kMaxMarks = 1024, kGrains = 64, kMaxChunks = 128, kEdges = 32;   // (edges: 40 Hz x 2^(j/4), to 8.6 kHz)
    static constexpr float kSilent = 5.6e-4f;   // a source quieter than -65 dBFS rms is not raised: silence
    static constexpr float kMaxBoost = 100.0f;  // +40 dB at most onto a quiet source

    void prepare (float s) override
    {
        Engine::prepare (s);
        spectral2::HannTable::get();
        dec = std::max (1, (int) std::lround (s / 48000.0f)); sra = s / (float) dec;
        W = spectral2::nextPow2 ((int) (sra * 0.04f));
        if (fft.N != 2 * W) fft.init (2 * W);
        minRegion = (int64_t) (0.05f * s); spanW = (int64_t) W * dec;
        abuf.assign ((size_t) (2 * W), 0.0f); rbuf.assign ((size_t) (2 * W), 0.0f); X.assign ((size_t) W + 1, {});
        cm.assign ((size_t) W / 2 + 2, 1.0f); e2.assign ((size_t) W + 1, 0.0);
        for (int k = 0; k < 2; ++k)
        {
            mk[(size_t) k].assign (kMaxMarks, 0.0); mP[(size_t) k].assign (kMaxMarks, 0.0f); mC[(size_t) k].assign (kMaxMarks, 1.0f); mR[(size_t) k].assign (kMaxMarks, 0.0f);
            mCh[(size_t) k].assign (kMaxMarks, 0); chAbove[(size_t) k].assign ((size_t) (kMaxChunks * kEdges), 1.0f);
        }
        lin.assign ((size_t) (spanW + 4 * (int64_t) (s / 40.0f) + 64), 0.0f);
        reset();
    }
    void reset()
    {
        str[0] = Stream {}; str[1] = Stream {}; curS = 0; nAct = 0;
        ph = 0; gAcc = 0; f0 = f0T = 220; voiced = voicedT = 0; target = 0; ch = 0;
        dcxL = dcyL = dcxR = dcyR = 0; sourceHz = 0; marksFound = 0;
        smF = 1 - std::exp (-1.0f / (0.01f * sr)); smV = 1 - std::exp (-1.0f / (0.03f * sr)); wStep = 1.0f / (0.03f * sr);
        dcR = 1 - kTwoPi * 15.0f / sr;
    }

    void setControl (const Control& c, float character) override
    {
        f0T = std::clamp (std::isfinite (c.f0) && c.f0 > 0 ? c.f0 : f0T, 20.0f, sr * 0.45f);
        const float ld = std::isfinite (c.loud) ? std::clamp (c.loud, -120.0f, 12.0f) : -120.0f;
        const float gate = std::isfinite (c.gate) ? std::clamp (c.gate, 0.0f, 1.0f) : 1.0f;
        target = dbToGain (ld) * gate;
        ch = std::isfinite (character) ? std::clamp (character, 0.0f, 1.0f) : 0.0f;
        for (int j = 0; j < kZ; ++j) z[j] = std::isfinite (c.z[j]) ? c.z[j] : 0.0f;
        fr = std::exp2 (std::clamp (std::isfinite (formantShift) ? formantShift : 0.0f, -24.0f, 24.0f) / 12.0f);
        grainLen = sr * (0.09f - 0.07f * ch);
        chooseSource();
        // a bounded amount of pitch marking per hop: two period analyses for the current region, one for the old
        for (int s = 0; s < 2; ++s)
            if (str[s].on && ! str[s].complete && (s == curS || str[s].wT > 0 || str[s].w > 0)) markSome (s, s == curS ? 2 : 1);
        // voiced: the decoded voicing and the source's own periodicity under the play head
        const float voicing = std::isfinite (c.voicing) ? c.voicing : 0.0f;
        const float wDec = std::clamp ((voicing - 0.35f) / 0.3f, 0.0f, 1.0f);
        float wSrc = 0; sourceHz = 0;
        const Stream& cs = str[curS];
        if (cs.on && cs.n > 0)
        {
            const int i = std::clamp (cs.cur, 0, cs.n - 1);
            wSrc = std::clamp ((0.45f - mC[(size_t) curS][(size_t) i]) / 0.25f, 0.0f, 1.0f);
            if (wSrc > 0) sourceHz = sr / mP[(size_t) curS][(size_t) i];
        }
        voicedT = wDec * wSrc;
        marksFound = cs.on ? cs.n : 0; regionStart = cs.rs; regionEnd = cs.re;
        if (! std::isfinite (f0) || ! std::isfinite (voiced) || ! std::isfinite (ph)) reset();
    }

    void render (float* L, float* R, int n) override
    {
        if (n <= 0) return;
        const bool have = corpus && corpus->ring.size() > 4;
        if (! have) nAct = 0;
        const auto& H = spectral2::HannTable::get();
        const float gRate = 3.0f / std::max (16.0f, grainLen);   // three granular grains overlap
        for (int i = 0; i < n; ++i)
        {
            f0 += (f0T - f0) * smF; voiced += (voicedT - voiced) * smV;
            for (int s = 0; s < 2; ++s)
            {
                Stream& st = str[s];
                st.w = st.w < st.wT ? std::min (st.wT, st.w + wStep) : std::max (st.wT, st.w - wStep);
                if (s != curS && st.on && st.w <= 0 && st.wT <= 0) st.on = false;   // (faded out: no more marking)
            }
            if (have)
            {
                const double inc = (double) f0 / sr;
                ph += inc;
                if (ph >= 1.0) { ph -= 1.0; if (ph >= 1.0) ph = 0; spawnPsola ((float) (ph / inc)); }
                gAcc += gRate; if (! (gAcc < 4)) gAcc = 0;
                while (gAcc >= 1) { gAcc -= 1; spawnGrain(); }
                for (int s = 0; s < 2; ++s) moveHead (str[s], mk[(size_t) s].data());
            }
            float l = 0, r = 0;
            if (have)
            {
                const auto& ring = corpus->ring;
                for (int g = 0; g < nAct;)
                {
                    Grain& G = act[(size_t) g];
                    const float x = (spectral2::ringHermite (ring, G.src + G.age * G.rate) - G.mu) * H ((float) G.age * G.inv) * G.gain;
                    l += x * G.gl; r += x * G.gr;
                    G.age += 1.0;
                    if (G.age >= G.len) { act[(size_t) g] = act[(size_t) --nAct]; continue; }
                    ++g;
                }
            }
            // DC blocker (a run of grains centred on one polarity's peaks carries DC)
            const float yl = l - dcxL + dcR * dcyL, yr = r - dcxR + dcR * dcyR;
            dcxL = l; dcyL = yl; dcxR = r; dcyR = yr;
            L[i] += spectral2::softLimit (yl); R[i] += spectral2::softLimit (yr);
        }
        if (std::abs (dcyL) < 1e-15f) dcyL = 0;
        if (std::abs (dcyR) < 1e-15f) dcyR = 0;
        if (voicedT == 0 && voiced < 1e-9f) voiced = 0;   // (no denormals while it decays)
        if (! std::isfinite (dcyL) || ! std::isfinite (dcyR) || ! std::isfinite (ph) || ! std::isfinite (f0)) reset();
    }

    // ---- internals -----------------------------------------------------------------------------------------------
    struct Stream
    {
        bool on = false, fallback = false, complete = false;
        int64_t uStart = -1; int uLen = 0;
        int64_t rs = 0, re = 0; float regionRms = 0;
        double head = 0, frontier = 0; int dir = 1, bounces = 0, heldHops = 0;
        int n = 0, cur = 0, pol = 1, chunks = 0;
        float w = 0, wT = 0;
    };
    struct Grain { double src = 0, age = 0; float rate = 1, len = 1, inv = 1, gain = 0, gl = 1, gr = 1, mu = 0; };

    Stream str[2]; int curS = 0;
    std::array<std::vector<double>, 2> mk; std::array<std::vector<float>, 2> mP, mC, mR;   // marks: position, period, YIN dip, rms
    std::array<std::vector<int>, 2> mCh;            // each mark's analysis chunk
    std::array<std::vector<float>, 2> chAbove;      // per chunk, the share of its energy above each of kEdges frequencies
    std::vector<float> lin; int64_t linBase = 0; int linN = 0;   // the chunk being marked, copied out of the ring
    std::array<Grain, kGrains> act {}; int nAct = 0;
    RealFFT fft; std::vector<float> abuf, rbuf, cm; std::vector<std::complex<float>> X; std::vector<double> e2;
    int W = 2048, dec = 1; float sra = 48000; int64_t minRegion = 2400, spanW = 2048;
    double ph = 0, gAcc = 0; float f0 = 220, f0T = 220, voicedT = 0, target = 0, ch = 0, fr = 1, grainLen = 4320;
    float smF = 0.002f, smV = 0.001f, wStep = 0.001f, dcR = 0.998f, dcxL = 0, dcyL = 0, dcxR = 0, dcyR = 0;
    float z[kZ] {}; Rand rnd;

    float ampFor (float rms) const { return rms > kSilent ? std::min (kMaxBoost, target / rms) : 0.0f; }
    int64_t validLo() const { return std::max<int64_t> (0, corpus->written - (int64_t) corpus->ring.size() + 4096); }

    /** YIN (de Cheveigné & Kawahara) on the corpus around `centre` (decimated to ~48 kHz above 72 kHz): period in
        samples at the engine's rate, the CMND dip, the window's rms and the sign of its larger extreme */
    bool analyse (double centre, float& P, float& dip, float& rms, int& pol, float* above = nullptr)
    {
        const auto& ring = corpus->ring;
        int64_t a0 = (int64_t) std::floor (centre) - spanW / 2;
        const int64_t lo = validLo(), hi = corpus->written - spanW;
        if (hi < lo) return false;
        a0 = std::clamp (a0, lo, hi);
        double ss = 0; float mx = 0, mn = 0;
        for (int i = 0; i < W; ++i)
        {
            float v = 0;
            for (int d = 0; d < dec; ++d) v += spectral2::ringAt (ring, a0 + (int64_t) i * dec + d);
            v /= (float) dec;
            abuf[(size_t) i] = v; ss += (double) v * v; mx = std::max (mx, v); mn = std::min (mn, v);
        }
        std::fill (abuf.begin() + W, abuf.end(), 0.0f);
        rms = (float) std::sqrt (ss / W); pol = mx >= -mn ? 1 : -1; P = 0; dip = 1;
        if (! (rms > 1e-6f)) return true;
        fft.forward (abuf.data(), X.data());
        for (auto& x : X) x = { std::norm (x), 0.0f };
        if (above)
        {
            // the share of the window's energy above 40 Hz x 2^(j/4) (rectangular window: its leakage sits 35 dB+ down
            // two octaves away, far under the thresholds used)
            double tot = 0; for (int k = 1; k <= W; ++k) tot += X[(size_t) k].real();
            int k = W; double acc = 0;
            for (int j = kEdges - 1; j >= 0; --j)
            {
                const int kb = std::max (1, (int) std::lround (40.0f * std::exp2 ((float) j / 4) * (float) (2 * W) / sra));
                while (k >= kb) { acc += X[(size_t) k].real(); --k; }
                above[j] = tot > 0 ? (float) (acc / tot) : 1.0f;
            }
        }
        fft.inverse (X.data(), rbuf.data());   // the autocorrelation r(t) = sum a[n] a[n+t]
        e2[0] = 0; for (int i = 0; i < W; ++i) e2[(size_t) i + 1] = e2[(size_t) i] + (double) abuf[(size_t) i] * abuf[(size_t) i];
        const int tMin = std::max (2, (int) (sra / 1500.0f)), tMax = std::min (W / 2, (int) (sra / 45.0f));
        double run = 0; int bt = -1; float best = 1;
        for (int t = 1; t <= tMax; ++t)
        {
            const double d = std::max (0.0, e2[(size_t) (W - t)] + (e2[(size_t) W] - e2[(size_t) t]) - 2.0 * rbuf[(size_t) t]);
            run += d; cm[(size_t) t] = run > 0 ? (float) (d * t / run) : 1.0f;
        }
        for (int t = tMin; t < tMax; ++t)
            if (cm[(size_t) t] < 0.15f) { while (t + 1 < tMax && cm[(size_t) t + 1] < cm[(size_t) t]) ++t; bt = t; best = cm[(size_t) t]; break; }
        if (bt < 0) for (int t = tMin; t < tMax; ++t) if (cm[(size_t) t] < best) { best = cm[(size_t) t]; bt = t; }
        if (bt <= 0) return true;
        const float y0 = cm[(size_t) bt - 1], y1 = cm[(size_t) bt], y2 = cm[(size_t) bt + 1], den = y0 - 2 * y1 + y2;
        const float sh = den > 1e-9f ? std::clamp (0.5f * (y0 - y2) / den, -0.5f, 0.5f) : 0.0f;
        P = ((float) bt + sh) * (float) dec; dip = best;
        return true;
    }
    /** the strongest sample of polarity `pol` in [a, b], refined to a fraction of a sample (parabola) */
    double peakIn (double a, double b, int pol) const
    {
        const auto& ring = corpus->ring;
        const int64_t i0 = (int64_t) std::ceil (a), i1 = std::max (i0, (int64_t) std::floor (b));
        float best = -1e30f; int64_t bi = i0;
        for (int64_t i = i0; i <= i1; ++i) { const float v = (float) pol * spectral2::ringAt (ring, i); if (v > best) { best = v; bi = i; } }
        const float y0 = (float) pol * spectral2::ringAt (ring, bi - 1), y2 = (float) pol * spectral2::ringAt (ring, bi + 1), den = y0 - 2 * best + y2;
        const double d = den < -1e-12f ? std::clamp (0.5 * (y0 - y2) / den, -0.5, 0.5) : 0.0;
        return (double) bi + d;
    }
    /** the epoch one period on from m: the position in [m + lo, m + hi] whose one-period neighbourhood best matches
        m's (normalised cross-correlation of up to 64 taps; lags coarse then fine; parabola on the best). Following the
        waveform this way, consecutive marks land on the same feature (the strongest peak alone alternates between the
        near-equal peaks of a formant's ringing). Reads `lin`, the chunk's copy of the ring. */
    double nextMark (double m, float P, double lo, double hi)
    {
        auto at = [&] (double p) { const double q = p - (double) linBase; const int i = std::clamp ((int) q, 0, linN - 2); const float f = std::clamp ((float) (q - i), 0.0f, 1.0f); return lin[(size_t) i] + (lin[(size_t) i + 1] - lin[(size_t) i]) * f; };
        const int taps = std::clamp ((int) P, 8, 64); const double step = (double) P / taps;
        float a[64]; float ea = 0;
        for (int j = 0; j < taps; ++j) { a[j] = at (m + (j - taps / 2) * step); ea += a[j] * a[j]; }
        auto score = [&] (int d)
        {
            float sab = 0, eb = 0;
            for (int j = 0; j < taps; ++j) { const float b = at (m + d + (j - taps / 2) * step); sab += a[j] * b; eb += b * b; }
            return sab / std::sqrt (ea * eb + 1e-30f);
        };
        const int d0 = (int) std::ceil (lo), d1 = std::max (d0, (int) std::floor (hi)), cs = std::max (1, (int) (P / 200));
        int bd = d0; float bv = -2;
        for (int d = d0; d <= d1; d += cs) { const float v = score (d); if (v > bv) { bv = v; bd = d; } }
        if (cs > 1) { const int c0 = bd; for (int d = std::max (d0, c0 - cs + 1); d <= std::min (d1, c0 + cs - 1); ++d) { if (d == c0) continue; const float v = score (d); if (v > bv) { bv = v; bd = d; } } }
        double off = 0;
        if (bd > d0 && bd < d1)
        {
            const float y0 = score (bd - 1), y2 = score (bd + 1), den = y0 - 2 * bv + y2;
            if (den < -1e-9f) off = std::clamp (0.5 * (y0 - y2) / den, -0.5, 0.5);
        }
        return m + bd + off;
    }
    /** pitch-mark the region ahead of its frontier: `chunks` analyses, each marking about half an analysis window */
    void markSome (int s, int chunks)
    {
        Stream& st = str[s];
        auto& M = mk[(size_t) s]; auto& MP = mP[(size_t) s]; auto& MC = mC[(size_t) s]; auto& MR = mR[(size_t) s];
        for (int c = 0; c < chunks && ! st.complete; ++c)
        {
            float P, dip, rms; int pol;
            if (st.chunks >= kMaxChunks) { st.complete = true; break; }
            float* above = &chAbove[(size_t) s][(size_t) (st.chunks * kEdges)];
            if (! analyse (st.frontier + (double) spanW / 4, P, dip, rms, pol, above)) { st.complete = true; break; }
            const int chunk = st.chunks++;
            const bool periodic = P > 0 && dip < 0.5f;
            const float Pu = periodic ? std::clamp (P, sr / 1500.0f, sr / 40.0f) : sr / 200.0f;
            auto push = [&] (double m) { M[(size_t) st.n] = m; MP[(size_t) st.n] = Pu; MC[(size_t) st.n] = periodic ? dip : 1.0f; MR[(size_t) st.n] = rms; mCh[(size_t) s][(size_t) st.n] = chunk; ++st.n; };
            double m;
            if (st.n == 0)
            {
                st.pol = pol;
                m = periodic ? peakIn (st.frontier, st.frontier + Pu, st.pol) : st.frontier;
                push (m);
            }
            else m = M[(size_t) st.n - 1];
            const double stop = st.frontier + (double) spanW / 2;
            {   // the span the marks of this chunk can reach, copied once (no ring arithmetic in the correlation)
                linBase = (int64_t) std::floor (m - Pu) - 2; linN = (int) std::min ((int64_t) lin.size(), (int64_t) std::ceil (stop - m + 3.5 * Pu) + 6);
                for (int i = 0; i < linN; ++i) lin[(size_t) i] = spectral2::ringAt (corpus->ring, linBase + i);
            }
            while (st.n < kMaxMarks)
            {
                double nx = periodic ? nextMark (m, Pu, 0.85 * Pu, 1.15 * Pu) : m + Pu;
                if (! (nx > m + 0.5 * Pu)) nx = m + Pu;
                if (nx > (double) st.re) { st.complete = true; break; }
                push (nx); m = nx;
                if (m >= stop) break;
            }
            if (st.n >= kMaxMarks) st.complete = true;
            st.frontier = m;
        }
    }
    void moveHead (Stream& st, const double* marks)
    {
        if (! st.on || st.n < 2) return;
        const double lo = marks[0], hi = marks[st.n - 1];
        st.head += st.dir * (double) scanRate;
        // (it waits at the frontier while marking goes on; it turns at the ends once the region is marked)
        if (st.head > hi) { if (st.complete) { st.head = std::max (lo, 2 * hi - st.head); st.dir = -1; ++st.bounces; } else st.head = hi; }
        else if (st.head < lo) { if (st.dir < 0) { st.head = std::min (hi, 2 * lo - st.head); st.dir = 1; ++st.bounces; } else st.head = lo; }
    }
    void addGrain (const Grain& g) { if (nAct < kGrains) act[(size_t) nAct++] = g; }
    /** the grain's window-weighted mean (at most 64 points): taken off, every grain is zero-mean — a grain shorter than
        the source's period is a hump of one polarity, and a train of them is mostly DC that steps as the marks move */
    float windowedMean (const Grain& g) const
    {
        const auto& ring = corpus->ring; const auto& H = spectral2::HannTable::get();
        const int m = std::clamp ((int) g.len, 4, 64); const float step = g.len / (float) m;
        float sxw = 0, sw = 0;
        for (int j = 0; j < m; ++j)
        {
            const float a = ((float) j + 0.5f) * step, w = H (a * g.inv);
            const double p = g.src + (double) a * g.rate; const double fl = std::floor (p);
            const float x0 = spectral2::ringAt (ring, (int64_t) fl), x1 = spectral2::ringAt (ring, (int64_t) fl + 1);
            sxw += (x0 + (x1 - x0) * (float) (p - fl)) * w; sw += w;
        }
        return sw > 0 ? sxw / sw : 0.0f;
    }
    /** one grain per stream at the mark nearest the play head (scattered by `character`), laid at the period's start */
    void spawnPsola (float frac)
    {
        const float wv = std::sqrt (std::max (0.0f, voiced));
        if (wv < 1e-3f) return;
        const float Po = sr / f0, jit = ch * ch;
        for (int s = 0; s < 2; ++s)
        {
            Stream& st = str[s];
            if (! st.on || st.w < 1e-3f || st.n < 1) continue;
            const auto& M = mk[(size_t) s];
            int& c = st.cur; c = std::clamp (c, 0, st.n - 1);
            while (c + 1 < st.n && std::abs (M[(size_t) c + 1] - st.head) < std::abs (M[(size_t) c] - st.head)) ++c;
            while (c > 0 && std::abs (M[(size_t) c - 1] - st.head) < std::abs (M[(size_t) c] - st.head)) --c;
            int idx = c;
            if (jit > 0)
            {
                // scattered across the region, among the periods of the same pitch (a grain from another note is
                // another waveform: the overlap would no longer repeat)
                const int j = std::clamp (idx + (int) std::lround (jit * rnd.bi() * 0.5f * (float) st.n), 0, st.n - 1);
                if (std::abs (mP[(size_t) s][(size_t) j] - mP[(size_t) s][(size_t) c]) < 0.03f * mP[(size_t) s][(size_t) c]) idx = j;
            }
            const float a = ampFor (mR[(size_t) s][(size_t) idx]);
            if (a <= 0) continue;
            const float Ps = mP[(size_t) s][(size_t) idx];
            // PSOLA samples the source's envelope at the harmonics of f0: where the source has (almost) nothing at and
            // above f0 (a pure tone asked to go up two octaves) that is silence and what is left is the grains'
            // differences, not a pitch. There the grains are transposed toward f0 instead (resampled by (Ps/Po)^beta):
            // the source's share of energy above 0.7 f0 at -6 dB or more: beta 0 (formants kept); -18 dB or less: 1
            float rate = fr;
            if (Ps > 1.05f * Po)
            {
                const float* above = &chAbove[(size_t) s][(size_t) (mCh[(size_t) s][(size_t) idx] * kEdges)];
                const float jf = std::clamp (4 * std::log2 (0.7f * f0 / 40.0f), 0.0f, (float) (kEdges - 1)); const int j0 = std::min (kEdges - 2, (int) jf);
                const float sup = above[j0] + (above[j0 + 1] - above[j0]) * (jf - (float) j0);
                const float beta = std::clamp ((-10 * std::log10 (std::max (sup, 1e-6f)) - 6) / 12, 0.0f, 1.0f);
                rate *= std::pow (std::min (Ps / Po, 8.0f), beta); transpose = beta;
            }
            else transpose = 0;
            const float Lout = std::max (4.0f, std::min (2 * Ps / rate, 2 * Po)), Ls = Lout * rate;
            // the overlap-add's mean square against the source's (gaps when the output period is longer)
            const float rho = std::min (2.0f, Lout / Po), ms = rho <= 1 ? 0.375f * rho : 0.375f + 0.625f * (rho - 1);
            Grain g; g.src = M[(size_t) idx] - 0.5 * Ls; g.rate = rate; g.age = frac; g.len = Lout; g.inv = 1.0f / Lout;
            g.gain = a * wv * st.w / std::sqrt (std::max (ms, 0.05f)); g.gl = g.gr = 1;
            g.mu = windowedMean (g);
            addGrain (g);
        }
    }
    /** a time-domain grain at a random place in a region (the streams chosen by their weight), panned at random */
    void spawnGrain()
    {
        const float wg = std::sqrt (std::max (0.0f, 1 - voiced));
        if (wg < 1e-3f) return;
        const float wsum = (str[0].on ? str[0].w : 0) + (str[1].on ? str[1].w : 0);
        if (wsum < 1e-3f) return;
        const int s = (str[0].on && rnd.uni() * wsum < str[0].w) ? 0 : 1;
        const Stream& st = str[s];
        if (! st.on) return;
        const float a = ampFor (st.regionRms);
        if (a <= 0) return;
        // (never reading past what the region and the analysis margin after it hold)
        const float len = std::max (16.0f, std::min (grainLen, (float) (st.re - st.rs + spanW / 2) / fr)), Ls = len * fr;
        const double span = (double) (st.re - st.rs) - Ls;
        const float pan = 0.5f * rnd.bi(), th = 0.25f * (float) M_PI * (1 + pan);
        Grain g; g.src = (double) st.rs + (span > 0 ? rnd.uni() * span : 0.0); g.rate = fr; g.age = 0; g.len = len; g.inv = 1.0f / len;
        g.gain = a * wg * 0.943f; g.gl = 1.41421356f * std::cos (th); g.gr = 1.41421356f * std::sin (th);   // (0.943: three incoherent Hann grains overlap)
        addGrain (g);
    }
    /** the loudest stretch of a unit (8 blocks; those within 15 dB of the loudest) inside what the ring still holds */
    bool setRegion (Stream& st, int64_t start, int len)
    {
        const auto& ring = corpus->ring;
        constexpr int B = 8; double e[B] {}; const int64_t bl = std::max<int64_t> (1, len / B);
        for (int b = 0; b < B; ++b)
        {
            double s = 0; int cnt = 0;
            for (int64_t i = start + b * bl; i < start + (b + 1) * bl; i += 4) { const float v = spectral2::ringAt (ring, i); s += (double) v * v; ++cnt; }
            e[b] = cnt ? s / cnt : 0;
        }
        double mx = 0; for (double v : e) mx = std::max (mx, v);
        int first = 0, last = B - 1;
        while (first < B - 1 && e[first] < mx * 0.0316) ++first;
        while (last > first && e[last] < mx * 0.0316) --last;
        int64_t rs = start + first * bl, re = start + (last + 1) * bl;
        const int64_t lo = validLo() + spanW, hi = corpus->written - spanW;
        if (re - rs < minRegion) { const int64_t mid = (rs + re) / 2; rs = std::max (start, mid - minRegion / 2); re = std::min (start + (int64_t) len, rs + minRegion); }
        rs = std::max (rs, lo); re = std::min ({ re, hi, rs + (int64_t) sr });
        if (re - rs < minRegion) return false;
        double ms = 0; int cnt = 0; for (int b = first; b <= last; ++b) { ms += e[b]; ++cnt; }
        st.rs = rs; st.re = re; st.regionRms = (float) std::sqrt (ms / std::max (1, cnt));
        st.frontier = (double) rs; st.head = (double) rs; st.dir = 1; st.n = 0; st.cur = 0; st.chunks = 0; st.complete = false; st.bounces = 0; st.heldHops = 0;
        return true;
    }
    void switchTo (int64_t start, int len, bool fallback)
    {
        Stream st; st.on = true; st.fallback = fallback; st.uStart = start; st.uLen = len; st.w = 0; st.wT = 1;
        if (! setRegion (st, start, len)) return;   // (not usable yet, e.g. still under the write head: keep playing)
        str[curS].wT = 0;   // the old region fades out over 30 ms (its grains play on)
        const int s = 1 - curS;
        str[s] = st; curS = s;
        markSome (s, 1);
    }
    /** the unit nearest the decoded latent (preferring a pitch near f0); kept while it stays near, changed when a much
        nearer one appears, after the play head has been there and back, or when it is gone */
    void chooseSource()
    {
        Stream& cs = str[curS];
        ++cs.heldHops;
        if (! corpus || corpus->ring.size() < (size_t) (8 * spanW) || corpus->written < 4 * spanW) { str[0].wT = str[1].wT = 0; return; }
        const auto& U = corpus->units;
        int best = -1; float bestS = 1e30f, curScore = 1e30f; bool curFound = false;
        for (int i = 0; i < (int) U.size(); ++i)
        {
            const Unit& u = U[(size_t) i];
            if (! corpus->valid (u) || u.loud < -60 || u.len < minRegion) continue;
            float d = 0; for (int j = 0; j < kZ; ++j) { const float e = u.z[(size_t) j] - z[j]; d += e * e; }
            const float pr = u.f0 > 0 ? std::abs (std::log2 (f0T / u.f0)) : 1.0f;
            const float score = (d + 1e-4f) * (1 + 0.3f * pr);
            if (cs.on && ! cs.fallback && u.start == cs.uStart && u.len == cs.uLen) { curFound = true; curScore = score; }
            if (score < bestS) { bestS = score; best = i; }
        }
        if (best < 0)
        {
            // nothing remembered yet: the most recent half second heard (silence stays silence: nothing is raised from it)
            if (cs.on && cs.fallback && cs.wT > 0 && cs.heldHops < 50) return;
            const int64_t start = std::max (validLo(), corpus->written - (int64_t) (0.5f * sr));
            if (corpus->written - start < 2 * minRegion) { cs.wT = 0; return; }
            switchTo (start, (int) (corpus->written - start), true);
            return;
        }
        const Unit& b = U[(size_t) best];
        if (cs.on && cs.wT > 0 && ! cs.fallback && b.start == cs.uStart && b.len == cs.uLen) return;
        if (cs.on && cs.wT > 0 && ! cs.fallback && curFound && ! (bestS < 0.6f * curScore && cs.heldHops >= 10) && cs.bounces < 2) return;
        switchTo (b.start, b.len, false);
    }
};

// ---------------------------------------------------------------------------------------------------------------
/** A dictionary of K spectral atoms learned online from the decoded mel envelopes (KL multiplicative-update NMF, Lee &
    Seung 2001): the last 32 sounding frames (one kept every other hop: 0.64 s) are re-fitted twice per hop, V ≈ W H,
    and each atom W_k (a 64-band envelope) moves toward what it explains there; an atom that has not been used in that
    window keeps its shape (a stiffness prior), so the dictionary remembers timbres heard earlier. Each hop the decoded
    spectrum is decomposed onto the atoms (non-negative activations, ten multiplicative updates, smoothed) and every
    atom sounds as a source of its own: noise shaped by its envelope (inverse STFT, random phase) and a harmonic voice
    at the decoded f0 whose partials it weights (a band-limited wavetable rebuilt from the atom); `character`
    crossfades noise (0) to tonal (1). Each atom drifts on its own: a slow stereo position (0.02 - 0.11 Hz) and a slow
    detune (+-7 cents). The sum is set to the decoded loudness. The dictionary and the activations are public, for a
    display. */
struct DictionaryEngine : Engine
{
    static constexpr int K = 12, F = kMel, T = 32, TN = 2048, kMaxHarm = 256;
    // ---- for a display (written on the audio thread once per hop: read as a snapshot)
    std::array<std::array<float, F>, K> atoms {};   // the dictionary W: atom k over the 64 mel bands (linear amplitude, each sums to 1)
    std::array<float, K> activation {};             // each atom's share of the current spectrum (smoothed, sums to ~1)
    std::array<float, K> pan {}, detuneCents {};    // each atom's slow motion now
    float frameError = 1, windowError = 1;          // relative L1 error of this frame's / the learning window's fit
    int64_t framesLearned = 0;                      // frames that entered the learning window
    // ---- settings
    int stride = 2;          // hops between frames kept for learning
    int itersPerHop = 2;     // multiplicative updates of the window per hop
    float stiffness = 0.05f; // an atom used less than this (summed activation) in the window barely moves
    bool learn = true;

    void prepare (float s) override
    {
        Engine::prepare (s);
        hopN = std::max (16, (int) std::lround (s * 0.01f));
        N = std::clamp (spectral2::nextPow2 ((int) (s * 0.02f)), 512, 8192); Hn = N / 4; nb = N / 2 + 1;
        if (nfft.N != N) nfft.init (N);
        if (tfft.N != TN) tfft.init (TN);
        win.assign ((size_t) N, 0.0f); for (int i = 0; i < N; ++i) win[(size_t) i] = (float) (0.5 - 0.5 * std::cos (2.0 * M_PI * i / N));
        Xn.assign ((size_t) nb, {}); frame.assign ((size_t) N, 0.0f); olaL.assign ((size_t) N, 0.0f); olaR.assign ((size_t) N, 0.0f);
        fifoL.assign ((size_t) Hn, 0.0f); fifoR.assign ((size_t) Hn, 0.0f); fifoPos = Hn;
        magL.assign ((size_t) nb, 0.0f); magR.assign ((size_t) nb, 0.0f); M2.assign ((size_t) (K * nb), 0.0f);
        binI.assign ((size_t) nb, 0); binF.assign ((size_t) nb, 0.0f); binG.assign ((size_t) nb, 0.0f);
        tX.assign ((size_t) TN / 2 + 1, {}); tbuf.assign ((size_t) TN, 0.0f); tabs.assign ((size_t) (K * 2 * (TN + 1)), 0.0f);
        // the mel geometry of the analysis (30 Hz .. min (16 kHz, 0.48 fs), 64 triangles): where each bin falls, and the
        // per-bin amplitude of a band's energy (a band's energy grows with its width: divide it out)
        mLo = hzToMel (30.0f); mHi = hzToMel (std::min (16000.0f, s * 0.48f));
        float c[F + 2], corr[F];
        for (int i = 0; i < F + 2; ++i) c[i] = melToHz (mLo + (mHi - mLo) * (float) i / (F + 1));
        for (int b = 0; b < F; ++b) corr[b] = 1.0f / std::sqrt (std::max (1.0f, 0.5f * (c[b + 2] - c[b])));
        const float cref = corr[F / 2];
        for (int b = 0; b < F; ++b) bandG[b] = corr[b] / cref;
        for (int k = 0; k < nb; ++k)
        {
            const float hz = (float) k * s / (float) N;
            int i0; float f, g; bandPos (hz, i0, f, g);
            binI[(size_t) k] = i0; binF[(size_t) k] = f; binG[(size_t) k] = k == 0 ? 0.0f : g;
        }
        // fixed random phases: the noise's per-frame phasors, the tables' harmonics
        uint32_t r = 0x51ed2701u;
        for (auto& p : phasors) { r ^= r << 13; r ^= r >> 17; r ^= r << 5; const float a = kTwoPi * (float) (r & 0xffffff) / 16777216.0f; p = { std::cos (a), std::sin (a) }; }
        for (auto& p : hPhase) { r ^= r << 13; r ^= r >> 17; r ^= r << 5; p = kTwoPi * (float) (r & 0xffffff) / 16777216.0f; }
        // each atom's slow motion: incommensurate rates, spread phases
        for (int k = 0; k < K; ++k)
        {
            const float g1 = std::fmod (0.6180340f * (float) (k + 1), 1.0f), g2 = std::fmod (0.4142136f * (float) (k + 1) + 0.2f, 1.0f);
            panRate[k] = 0.02f + 0.09f * g1; detRate[k] = 0.04f + 0.11f * g2;
            panPh[k] = kTwoPi * std::fmod (0.37f * (float) k + 0.11f, 1.0f); detPh[k] = kTwoPi * std::fmod (0.73f * (float) k + 0.29f, 1.0f);
        }
        initDictionary();
        reset();
    }
    void initDictionary()
    {
        // a filterbank to start from: K overlapping bumps across the mel bands; learning reshapes them
        const float sig = 0.55f * (float) F / K;
        for (int k = 0; k < K; ++k)
        {
            const float c0 = ((float) k + 0.5f) * (float) F / K; float s = 0;
            for (int f = 0; f < F; ++f) { const float d = ((float) f - c0) / sig; Wd[k][f] = std::exp (-0.5f * d * d) + 0.01f; s += Wd[k][f]; }
            for (int f = 0; f < F; ++f) Wd[k][f] /= s;
        }
        nWin = 0; headWin = 0; hopCount = 0; framesLearned = 0; frameError = windowError = 1;
        for (auto& h : hNow) h = 1.0f / K;
        activation.fill (0); atoms = Wd; atomsChanged = true;
    }
    void reset()
    {
        std::fill (olaL.begin(), olaL.end(), 0.0f); std::fill (olaR.begin(), olaR.end(), 0.0f);
        std::fill (fifoL.begin(), fifoL.end(), 0.0f); std::fill (fifoR.begin(), fifoR.end(), 0.0f); fifoPos = Hn;
        std::fill (magL.begin(), magL.end(), 0.0f); std::fill (magR.begin(), magR.end(), 0.0f); noiseOn = false;
        std::fill (tabs.begin(), tabs.end(), 0.0f);
        for (int k = 0; k < K; ++k) { cur[k] = 0; stale[k] = true; xf[k] = 1; builtF0[k] = 0; tonePow[k] = 0; amp[k] = ampT[k] = 0; gl[k] = glT[k] = gr[k] = grT[k] = 1; ratio[k] = 1; tph[k] = 0.1 * k; }
        f0 = f0T = 220; target = 0; tau = 0; timeS = 0; rr = 0x2545f491u; rrTurn = 0; harmF0 = 0; nHarm = 0;
        smA = 1 - std::exp (-1.0f / (0.015f * sr)); smF = 1 - std::exp (-1.0f / (0.01f * sr)); xs = 1.0f / (float) hopN;
    }

    void setControl (const Control& c, float character) override
    {
        f0T = std::clamp (std::isfinite (c.f0) && c.f0 > 0 ? c.f0 : f0T, 20.0f, sr * 0.45f);
        const float ld = std::isfinite (c.loud) ? std::clamp (c.loud, -120.0f, 12.0f) : -120.0f;
        const float gate = std::isfinite (c.gate) ? std::clamp (c.gate, 0.0f, 1.0f) : 1.0f;
        target = dbToGain (ld) * gate;
        tau = std::isfinite (character) ? std::clamp (character, 0.0f, 1.0f) : 0.0f;
        // ---- the frame: the mel envelope as amplitudes, 70 dB deep, normalised (the shape, not the level)
        float mel[F], mx = -300;
        for (int f = 0; f < F; ++f) { mel[f] = std::isfinite (c.mel[f]) ? std::clamp (c.mel[f], -200.0f, 60.0f) : -200.0f; mx = std::max (mx, mel[f]); }
        const bool sound = ld > -70 && mx > -110 && target > 1e-5f;
        if (sound)
        {
            float sv = 0;
            for (int f = 0; f < F; ++f) { v[f] = dbToGain (std::max (mel[f], mx - 70) - mx); sv += v[f]; }
            for (int f = 0; f < F; ++f) v[f] /= sv;
            fitFrame();
            if (learn && ++hopCount % std::max (1, stride) == 0)
            {
                std::copy (v, v + F, winV[(size_t) headWin].begin()); for (int k = 0; k < K; ++k) winH[(size_t) headWin][(size_t) k] = std::max (1e-6f, hNow[k]);
                headWin = (headWin + 1) % T; nWin = std::min (T, nWin + 1); ++framesLearned;
            }
            if (learn && nWin >= 2) { for (int it = 0; it < std::clamp (itersPerHop, 0, 8); ++it) updateWindow(); fitFrame(); }
            for (int k = 0; k < K; ++k) activation[(size_t) k] += 0.35f * (hNow[k] - activation[(size_t) k]);
        }
        else for (auto& a : activation) a = a > 1e-12f ? a * 0.9f : 0.0f;   // (silence: they fade; no denormals)
        if (! dictionaryFinite()) initDictionary();
        if (atomsChanged) { atoms = Wd; perBin(); atomsChanged = false; }
        // ---- each atom's slow motion
        const float t = (float) (timeS / sr);
        for (int k = 0; k < K; ++k)
        {
            pan[(size_t) k] = 0.8f * std::sin (kTwoPi * std::fmod (panRate[k] * t, 1.0f) + panPh[k]);
            detuneCents[(size_t) k] = 7.0f * std::sin (kTwoPi * std::fmod (detRate[k] * t, 1.0f) + detPh[k]);
            const float th = 0.25f * (float) M_PI * (1 + pan[(size_t) k]);
            glT[k] = 1.41421356f * std::cos (th); grT[k] = 1.41421356f * std::sin (th);
            ratio[k] = std::exp2 (detuneCents[(size_t) k] / 1200.0f);
        }
        // ---- noise: per channel the atoms' shaped noise, summed in power, scaled to (1 - character) of the loudness
        {
            double e = 0;
            for (int k = 0; k < K; ++k) e += (double) activation[(size_t) k] * activation[(size_t) k] * atomE[k];
            const float want = (1 - tau) * target * target;
            // an inverse STFT of random-phase frames, Hann, hop N/4: mean square = 3 / (4 N hop) * sum |X|^2
            const float S2 = e > 1e-30 && want > 1e-14f ? (float) (want / (3.0 / (4.0 * N * Hn) * e)) : 0.0f;
            noiseOn = S2 > 0;
            float wL[K], wR[K];
            for (int k = 0; k < K; ++k) { const float a2 = activation[(size_t) k] * activation[(size_t) k] * S2; wL[k] = a2 * glT[k] * glT[k]; wR[k] = a2 * grT[k] * grT[k]; }
            for (int b = 0; b < nb; ++b)
            {
                float pl = 0, pr = 0;
                if (noiseOn) for (int k = 0; k < K; ++k) { const float m2 = M2[(size_t) (k * nb + b)]; pl += wL[k] * m2; pr += wR[k] * m2; }
                magL[(size_t) b] = std::sqrt (pl); magR[(size_t) b] = std::sqrt (pr);
            }
        }
        // ---- tonal: each atom's wavetable at f0 (a few rebuilt per hop, all at once after a jump in pitch)
        if (tau > 1e-3f) buildTables();
        {
            double e = 0; for (int k = 0; k < K; ++k) e += (double) activation[(size_t) k] * activation[(size_t) k] * tonePow[k];
            const float gt = e > 1e-30 && tau > 1e-3f ? std::sqrt ((float) (tau * target * target / e)) : 0.0f;
            for (int k = 0; k < K; ++k) ampT[k] = gt * activation[(size_t) k];
        }
    }

    void render (float* L, float* R, int n) override
    {
        if (n <= 0) return;
        for (int i = 0; i < n; ++i)
        {
            if (fifoPos >= Hn) { noiseFrame(); fifoPos = 0; }
            float l = fifoL[(size_t) fifoPos], r = fifoR[(size_t) fifoPos]; ++fifoPos;
            f0 += (f0T - f0) * smF;
            const double inc = (double) f0 / sr;
            for (int k = 0; k < K; ++k)
            {
                amp[k] += (ampT[k] - amp[k]) * smA; gl[k] += (glT[k] - gl[k]) * smA; gr[k] += (grT[k] - gr[k]) * smA;
                tph[k] += inc * ratio[k]; if (tph[k] >= 1) tph[k] -= std::floor (tph[k]);
                if (amp[k] < 1e-7f) { xf[k] = std::min (1.0f, xf[k] + xs); continue; }
                const float* tc = &tabs[(size_t) ((k * 2 + cur[k]) * (TN + 1))];
                const float* to = &tabs[(size_t) ((k * 2 + 1 - cur[k]) * (TN + 1))];
                const double p = tph[k] * TN; const int j = (int) p; const float fj = (float) (p - j);
                const float yc = tc[j] + (tc[j + 1] - tc[j]) * fj, yo = to[j] + (to[j + 1] - to[j]) * fj;
                const float y = (yo + (yc - yo) * xf[k]) * amp[k];
                xf[k] = std::min (1.0f, xf[k] + xs);
                l += y * gl[k]; r += y * gr[k];
            }
            L[i] += spectral2::softLimit (l); R[i] += spectral2::softLimit (r);
        }
        timeS += n;
        for (int k = 0; k < K; ++k) if (amp[k] < 1e-12f && ampT[k] == 0) amp[k] = 0;
        bool ok = std::isfinite (f0);
        for (int k = 0; k < K && ok; ++k) ok = std::isfinite (amp[k]) && std::isfinite (tph[k]);
        for (int i = 0; i < N && ok; i += 64) ok = std::isfinite (olaL[(size_t) i]) && std::isfinite (olaR[(size_t) i]);
        if (! ok) reset();
    }

    // ---- internals -----------------------------------------------------------------------------------------------
    std::array<std::array<float, F>, K> Wd {};   // the dictionary, as learned (atoms[] is its copy for a display)
    std::array<std::array<float, F>, T> winV {}, lam {}, rat {};
    std::array<std::array<float, K>, T> winH {};
    int nWin = 0, headWin = 0; int64_t hopCount = 0; bool atomsChanged = true;
    float v[F] {}, hNow[K] {};
    // synthesis
    int hopN = 480, N = 1024, Hn = 256, nb = 513, fifoPos = 0;
    RealFFT nfft, tfft;
    std::vector<float> win, frame, olaL, olaR, fifoL, fifoR, magL, magR, M2, binF, binG, tbuf, tabs; std::vector<int> binI;
    std::vector<std::complex<float>> Xn, tX; std::array<std::complex<float>, 4096> phasors {}; std::array<float, kMaxHarm + 1> hPhase {};
    float bandG[F] {}, atomE[K] {}, mLo = 0, mHi = 1; bool noiseOn = false;
    int cur[K] {}; bool stale[K] {}; float xf[K] {}, builtF0[K] {}, tonePow[K] {}, amp[K] {}, ampT[K] {}, gl[K] {}, glT[K] {}, gr[K] {}, grT[K] {}, ratio[K] {};
    double tph[K] {}; float panRate[K] {}, detRate[K] {}, panPh[K] {}, detPh[K] {};
    int hI[kMaxHarm + 1] {}; float hF[kMaxHarm + 1] {}, hG[kMaxHarm + 1] {}; int nHarm = 0; float harmF0 = 0;
    float f0 = 220, f0T = 220, target = 0, tau = 0, smA = 0.001f, smF = 0.002f, xs = 0.002f; int64_t timeS = 0; uint32_t rr = 1; int rrTurn = 0;

    /** where `hz` falls among the mel bands (band, fraction) and the per-bin amplitude factor there */
    void bandPos (float hz, int& i0, float& f, float& g) const
    {
        const float pos = (hzToMel (std::max (30.0f, hz)) - mLo) / (mHi - mLo) * (F + 1) - 1;
        if (pos <= 0) { i0 = 0; f = 0; g = bandG[0]; return; }
        if (pos >= F - 1) { i0 = F - 2; f = 1; g = bandG[F - 1] * dbToGain (-6 * (pos - (F - 1))); return; }
        i0 = std::min (F - 2, (int) pos); f = pos - (float) i0; g = bandG[i0] + (bandG[i0 + 1] - bandG[i0]) * f;
    }
    bool dictionaryFinite() const
    {
        for (int k = 0; k < K; ++k) for (int f = 0; f < F; ++f) if (! std::isfinite (Wd[k][f])) return false;
        for (int k = 0; k < K; ++k) if (! std::isfinite (hNow[k]) || ! std::isfinite (activation[(size_t) k])) return false;
        return true;
    }
    /** the frame's activations on the dictionary as it is: KL multiplicative updates, warm-started from the last hop */
    void fitFrame()
    {
        float hs = 0; for (int k = 0; k < K; ++k) hs += hNow[k];
        if (! (hs > 1e-6f)) for (auto& h : hNow) h = 1.0f / K;
        float lm[F], q[F];
        for (int it = 0; it < 10; ++it)
        {
            for (int f = 0; f < F; ++f) lm[f] = 1e-12f;
            for (int k = 0; k < K; ++k) for (int f = 0; f < F; ++f) lm[f] += Wd[k][f] * hNow[k];
            for (int f = 0; f < F; ++f) q[f] = v[f] / lm[f];
            for (int k = 0; k < K; ++k) { float s = 0; for (int f = 0; f < F; ++f) s += Wd[k][f] * q[f]; hNow[k] = std::max (1e-9f, hNow[k] * s); }
        }
        float err = 0;
        for (int f = 0; f < F; ++f) { float y = 0; for (int k = 0; k < K; ++k) y += Wd[k][f] * hNow[k]; err += std::abs (v[f] - y); }
        frameError = err;   // (v sums to 1)
    }
    void computeRatio (bool measure)
    {
        float err = 0;
        for (int t = 0; t < nWin; ++t)
        {
            auto& lm = lam[(size_t) t]; auto& q = rat[(size_t) t]; const auto& h = winH[(size_t) t]; const auto& vv = winV[(size_t) t];
            for (int f = 0; f < F; ++f) lm[(size_t) f] = 1e-12f;
            for (int k = 0; k < K; ++k) { const float hk = h[(size_t) k]; for (int f = 0; f < F; ++f) lm[(size_t) f] += Wd[k][f] * hk; }
            for (int f = 0; f < F; ++f) { q[(size_t) f] = vv[(size_t) f] / lm[(size_t) f]; if (measure) err += std::abs (vv[(size_t) f] - lm[(size_t) f]); }
        }
        if (measure) windowError = err / (float) std::max (1, nWin);
    }
    /** one multiplicative update of the window's activations, then of the dictionary (KL; Lee & Seung) */
    void updateWindow()
    {
        computeRatio (true);
        for (int t = 0; t < nWin; ++t)
        {
            auto& h = winH[(size_t) t]; const auto& q = rat[(size_t) t];
            for (int k = 0; k < K; ++k) { float s = 0; for (int f = 0; f < F; ++f) s += Wd[k][f] * q[(size_t) f]; h[(size_t) k] = std::max (1e-9f, h[(size_t) k] * s); }
        }
        computeRatio (false);
        for (int k = 0; k < K; ++k)
        {
            float num[F]; for (int f = 0; f < F; ++f) num[f] = stiffness;
            float den = stiffness;
            for (int t = 0; t < nWin; ++t) { const float hk = winH[(size_t) t][(size_t) k]; den += hk; const auto& q = rat[(size_t) t]; for (int f = 0; f < F; ++f) num[f] += q[(size_t) f] * hk; }
            float s = 0;
            for (int f = 0; f < F; ++f) { Wd[k][f] = std::max (1e-7f, Wd[k][f] * num[f] / den); s += Wd[k][f]; }
            // each atom sums to 1; its activations carry the scale
            for (int f = 0; f < F; ++f) Wd[k][f] /= s;
            for (int t = 0; t < nWin; ++t) winH[(size_t) t][(size_t) k] *= s;
            hNow[k] *= s;
        }
        atomsChanged = true;
    }
    /** each atom's per-bin power (noise), its total */
    void perBin()
    {
        for (int k = 0; k < K; ++k)
        {
            double e = 0;
            for (int b = 0; b < nb; ++b)
            {
                const int i0 = binI[(size_t) b]; const float f = binF[(size_t) b];
                const float m = (Wd[k][i0] + (Wd[k][i0 + 1] - Wd[k][i0]) * f) * binG[(size_t) b];
                M2[(size_t) (k * nb + b)] = m * m; e += (double) m * m;
            }
            atomE[k] = (float) e;
        }
        for (auto& b : stale) b = true;   // (the tables follow the new atoms, a few per hop)
    }
    /** rebuild a few atoms' wavetables: harmonics of f0 (under 0.45 fs, at most 256), each weighted by the atom's
        envelope there, through one inverse FFT; every atom at once when f0 has moved more than 4 % since its table */
    void buildTables()
    {
        if (std::abs (f0T - harmF0) > 1e-4f * f0T)
        {
            harmF0 = f0T; nHarm = std::min (kMaxHarm, (int) (std::min (0.45f * sr, 18000.0f) / f0T));
            for (int h = 1; h <= nHarm; ++h) bandPos (f0T * (float) h, hI[h], hF[h], hG[h]);
        }
        // never built, or f0 moved more than 4 % (its partials would sit off the envelope, or alias): now; otherwise
        // (the atoms moved, f0 moved a little) three a hop in turn
        int budget = 3;
        for (int pass = 0; pass < 2; ++pass)
            for (int j = 0; j < K; ++j)
            {
                const int k = (rrTurn + j) % K;
                if (xf[k] < 1) continue;   // (its last crossfade first)
                const bool urgent = builtF0[k] <= 0 || std::abs (std::log (f0T / builtF0[k])) > 0.04f;
                if (pass == 0 ? ! urgent : (budget <= 0 || (! stale[k] && builtF0[k] == f0T))) continue;
                buildTable (k); if (pass == 1) --budget;
            }
        rrTurn = (rrTurn + 3) % K;
    }
    void buildTable (int k)
    {
        std::fill (tX.begin(), tX.end(), std::complex<float> (0, 0));
        double pw = 0;
        for (int h = 1; h <= nHarm; ++h)
        {
            const float a = (Wd[k][hI[h]] + (Wd[k][hI[h] + 1] - Wd[k][hI[h]]) * hF[h]) * hG[h];
            tX[(size_t) h] = std::polar (0.5f * TN * a, hPhase[(size_t) h]); pw += 0.5 * (double) a * a;
        }
        tfft.inverse (tX.data(), tbuf.data());
        const int dst = 1 - cur[k]; float* t = &tabs[(size_t) ((k * 2 + dst) * (TN + 1))];
        for (int i = 0; i < TN; ++i) t[i] = tbuf[(size_t) i];
        t[TN] = t[0];
        cur[k] = dst; xf[k] = 0; tonePow[k] = (float) pw; builtF0[k] = f0T; stale[k] = false;
    }
    /** one hop of noise: the same random phase in both channels (each atom a coherent source where it is panned) */
    void noiseFrame()
    {
        for (int c = 0; c < 2; ++c)
        {
            auto& ola = c == 0 ? olaL : olaR; auto& fifo = c == 0 ? fifoL : fifoR; const auto& mag = c == 0 ? magL : magR;
            if (noiseOn)
            {
                uint32_t r = rr;
                Xn[0] = 0; Xn[(size_t) nb - 1] = 0;
                for (int b = 1; b < nb - 1; ++b) { r ^= r << 13; r ^= r >> 17; r ^= r << 5; Xn[(size_t) b] = mag[(size_t) b] * phasors[(size_t) (r & 4095u)]; }
                if (c == 1) rr = r;
                nfft.inverse (Xn.data(), frame.data());
                for (int i = 0; i < N; ++i) ola[(size_t) i] += frame[(size_t) i] * win[(size_t) i];
            }
            for (int i = 0; i < Hn; ++i) fifo[(size_t) i] = ola[(size_t) i];
            std::move (ola.begin() + Hn, ola.end(), ola.begin()); std::fill (ola.end() - Hn, ola.end(), 0.0f);
        }
    }
};

#ifndef NS_ENGINES_INSIDE_NAMESPACE
} // namespace ns::dsp
#endif
