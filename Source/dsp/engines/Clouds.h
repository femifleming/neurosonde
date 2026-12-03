// Neurosonde — microsound: three particle-cloud engines after Curtis Roads, "Microsound" (MIT Press 2001), on one
// shared grain machinery (a fixed pool of voices, an asynchronous / quasi-synchronous scheduler whose density comes
// from the fill-factor rule, a stereo position per grain, Roads' grain envelopes):
//   glissons   every grain a glissando, magnetised toward or away from a moving centre          (pp. 121–125)
//   trainlets  short trains of band-limited impulses (gbuzz, chroma) into a constant-Q formant    (pp. 129–137)
//   grainlets  durations in cycles with an attractor, a linkage matrix, linked degrees of order  (pp. 125–129, 304)
// Grain envelopes pp. 88–90 and 99–100; asynchronous clouds pp. 96–97; grain duration effects pp. 101–102; cumulus and
// stratus pp. 104–105; density and fill factor pp. 105–106; graceful degradation at the overlap limit p. 194; Cloud
// Generator's cloud parameters (density, bandlimits, random stereo, random duration) appendix A pp. 385–387.
//
// Every engine adds into L/R at about the decoded loudness — within ±1 dB of `loud` while the cloud is covered or packed,
// up to ~6–8 dB under it in the sparsest clouds (glissons and trainlets thin out below about -50 dBFS) — whatever its
// density: one gain scales every live grain by the cloud's expected overlap.
//
// This header opens namespace ns::dsp itself and needs what Synths.h defines before `enum class Mode` (Engine,
// Control, SVF, Rand, SineTable, dbToGain, hzToMel / melToHz, noiseBandEdge). Include it at global scope: after
// Synths.h, or inside Synths.h just before `enum class Mode` with the namespace closed around it:
//     }   // namespace ns::dsp
//     #include "engines/Clouds.h"
//     namespace ns::dsp {
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace ns::dsp
{
namespace clouds
{
// (included from inside namespace ns::dsp this file would define ns::dsp::ns::dsp; this line stops that at once)
struct ScopeProbe {};
static_assert (sizeof (::ns::dsp::clouds::ScopeProbe) == 1, "Clouds.h opens namespace ns::dsp itself: include it at global scope");

constexpr int kPool = 256;      // voices per cloud, preallocated
constexpr int kChunk = 256;     // samples per pass (onsets are placed sample-exactly inside it)
constexpr int kMaxSpawn = 64;   // onsets per pass at most: bounded work per call; any more are dropped (p. 194)
constexpr float kHop = 0.01f;   // seconds between setControl calls (the decoder's hop)

inline float fin (float x, float d) { return std::isfinite (x) ? x : d; }

/** Roads' grain envelopes (fig. 3.2, pp. 88–90; their spectra pp. 99–100): Gaussian (smoothest), quasi-Gaussian / Tukey
    (louder, wider), expodec (attack < 10 ms + exponential decay: articulates rhythm), rexpodec (sounds reversed),
    triangle, sinc (strong modulation: "frying"). Tables over the grain's duration; power = mean of env². */
enum Env : uint8_t { Gauss, Tukey, Expodec, Rexpodec, Triangle, Sinc, kEnvs };
struct EnvTables
{
    static constexpr int N = 1024;
    std::array<std::array<float, N + 2>, kEnvs> t {};
    std::array<float, kEnvs> power {};
    EnvTables()
    {
        const double pi = 3.14159265358979323846;
        auto expodec = [pi] (double u)
        {
            const double a = 0.04;   // 4 % attack: under 10 ms for every grain up to 250 ms
            if (u < a) return 0.5 - 0.5 * std::cos (pi * u / a);
            const double x = (u - a) / (1 - a), k = 6.9;   // -60 dB at the end, then lifted to reach zero
            return (std::exp (-k * x) - std::exp (-k)) / (1 - std::exp (-k));
        };
        for (int e = 0; e < kEnvs; ++e)
        {
            double p = 0;
            for (int i = 0; i <= N; ++i)
            {
                const double u = (double) i / N; double v = 0;
                switch (e)
                {
                    case Gauss: { const double s = 0.16, g0 = std::exp (-0.5 * (0.5 / s) * (0.5 / s)); v = (std::exp (-0.5 * ((u - 0.5) / s) * ((u - 0.5) / s)) - g0) / (1 - g0); break; }
                    case Tukey: v = u < 0.25 ? 0.5 - 0.5 * std::cos (pi * u / 0.25) : u > 0.75 ? 0.5 - 0.5 * std::cos (pi * (1 - u) / 0.25) : 1.0; break;
                    case Expodec: v = expodec (u); break;
                    case Rexpodec: v = expodec (1 - u); break;
                    case Triangle: v = 1 - std::abs (2 * u - 1); break;
                    case Sinc: { const double x = (u - 0.5) * 7.0; v = (std::abs (x) < 1e-9 ? 1.0 : std::sin (pi * x) / (pi * x)) * (0.5 + 0.5 * std::cos (2 * pi * (u - 0.5))); break; }
                    default: break;
                }
                t[(size_t) e][(size_t) i] = (float) v; if (i < N) p += v * v;
            }
            t[(size_t) e][N + 1] = 0; power[(size_t) e] = (float) (p / N);
        }
    }
    static const EnvTables& get() { static const EnvTables s; return s; }
};

/** sine from SineTable's 4097 points, phase in [0, 1) */
inline float sine (const float* t, float ph) { const float x = ph * 4096.0f; const int i = (int) x; return t[i] + (t[i + 1] - t[i]) * (x - (float) i); }

/** equal-power pan scaled so that 0.5 (l² + r²) = g² (the level the Synth measures does not move with position) */
inline void panGains (float p, float g, float& l, float& r)
{
    const float th = (std::clamp (p, -1.0f, 1.0f) + 1.0f) * 0.78539816f;
    l = g * 1.41421356f * std::cos (th); r = g * 1.41421356f * std::sin (th);
}

/** a cumulative distribution over M cells, drawn by inverse transform */
template <int M> struct Cdf
{
    std::array<float, M> c {}; int n = 0; float total = 0;
    void build (const float* w, int count)
    {
        n = std::clamp (count, 0, M); total = 0;
        for (int i = 0; i < n; ++i) { total += std::max (0.0f, fin (w[i], 0.0f)); c[(size_t) i] = total; }
    }
    bool ok() const { return n > 0 && total > 1e-30f; }
    int draw (float u) const
    {
        const float x = u * total; int lo = 0, hi = n - 1;
        while (lo < hi) { const int mid = (lo + hi) / 2; if (c[(size_t) mid] > x) hi = mid; else lo = mid + 1; }
        return lo;
    }
};

/** the decoder's mel bands (as Analysis / envAt define them: 30 Hz .. min(16 kHz, 0.48 sr)) */
struct MelBands
{
    float mLo = 0, mHi = 1; int valid = kMel;
    void prepare (float sr)
    {
        mLo = hzToMel (30.0f); mHi = hzToMel (std::min (16000.0f, sr * 0.48f)); valid = 0;
        for (int b = 0; b < kMel; ++b) if (centreHz (b) < 0.45f * sr) valid = b + 1;
    }
    float centreHz (int b) const { return melToHz (mLo + (mHi - mLo) * (float) (b + 1) / (kMel + 1)); }
    /** a frequency inside band b (uniform in mel across the band's half-way points), u in [0, 1) */
    float drawHz (int b, float u) const { return melToHz (mLo + (mHi - mLo) * ((float) b + 0.5f + u) / (kMel + 1)); }
    /** power weights (relative to the strongest band) raised to q: q 1 = probability ∝ band energy */
    void weights (const Control& c, float q, float* w) const
    {
        float mx = -300; for (int b = 0; b < valid; ++b) mx = std::max (mx, fin (c.mel[b], -300.0f));
        for (int b = 0; b < valid; ++b)
        {
            const float d = (fin (c.mel[b], -300.0f) - mx) * q;
            w[b] = d < -70.0f ? 0.0f : std::pow (10.0f, d * 0.1f);
        }
    }
    /** the strongest peak (a local maximum: a formant, not the top of a slope) between lo and hi Hz, else the strongest
        band there; parabolically refined (Hz) */
    float peakHz (const Control& c, float lo, float hi) const
    {
        int best = -1, top = -1; float bv = -1e30f, tv = -1e30f;
        for (int b = 0; b < valid; ++b)
        {
            const float hz = centreHz (b), v = fin (c.mel[b], -300.0f);
            if (hz < lo || hz > hi) continue;
            if (v > tv) { tv = v; top = b; }
            const bool peak = b > 0 && b < valid - 1 && v > fin (c.mel[b - 1], -300.0f) && v >= fin (c.mel[b + 1], -300.0f);
            if (peak && v > bv) { bv = v; best = b; }
        }
        if (best < 0) { best = top; bv = tv; }
        if (best < 0) return std::sqrt (lo * hi);
        float pos = (float) best;
        if (best > 0 && best < valid - 1)
        {
            const float a = fin (c.mel[best - 1], -300.0f), b2 = fin (c.mel[best + 1], -300.0f), den = a - 2 * bv + b2;
            if (den < -1e-6f) pos += std::clamp (0.5f * (a - b2) / den, -0.5f, 0.5f);
        }
        return std::clamp (melToHz (mLo + (mHi - mLo) * (pos + 1) / (kMel + 1)), lo, hi);
    }
};

/** onsets from a density: synchronous (irregular 0: one every 1/density), quasi-synchronous, or asynchronous
    (irregular 1: Poisson, exponential gaps), pp. 93 and 96. `spawn (offset)` is called for each onset in the pass. */
struct Scheduler
{
    double next = 0;
    template <class F> int run (int n, float density, float irregular, float sr, Rand& r, F&& spawn)
    {
        if (! (density > 0.0f) || ! std::isfinite (density) || ! std::isfinite (next)) { next = std::max (0.0, std::isfinite (next) ? next - n : 0.0); return 0; }
        const double mean = (double) sr / density;
        if (next > 4 * mean) next = mean * r.uni();   // (the density rose: the old gap is not waited out)
        int k = 0;
        while (next < n && k < kMaxSpawn)
        {
            spawn ((int) std::max (0.0, next)); ++k;
            const double e = std::min (12.0, (double) -std::log (std::max (1e-7f, r.uni())));
            next += mean * ((1.0 - irregular) + irregular * e);
        }
        if (next < n) next = n;   // (more onsets than one pass may hold: the rest are dropped)
        next -= n; return k;
    }
};

/** level: the bus out at the decoded loudness × the cloud's overlap normalisation (one gain for every live grain, so a
    grain born into a sparse cloud is not left too loud when the cloud thickens), smoothed over 10 ms; a soft safety
    above |2| (never reaching 4); a non-finite bus is reported (the engine resets itself) and adds nothing */
struct OutStage
{
    float g = 0, gT = 0, a = 0.002f;
    // (1.3 integration) a downward-only burst hold: a sparse cloud can cluster into a burst far over the decoded
    // loudness (GainCheck: grainlets +24 dB in 100 ms); power follower 3 ms up / 150 ms down, ceiling = loudness
    // + 6 dB, the hold gain smoothed 2 ms down / 50 ms up. Under the ceiling the cloud keeps all its dynamics.
    float ceil2 = 0, pw = 0, h = 1, aUp = 0.01f, aDn = 0.0001f, hDn = 0.01f, hUp = 0.0004f;
    void prepare (float sr)
    {
        a = 1 - std::exp (-1.0f / (0.01f * sr)); g = 0; gT = 0; pw = 0; h = 1;
        aUp = 1 - std::exp (-1.0f / (0.003f * sr)); aDn = 1 - std::exp (-1.0f / (0.15f * sr));
        hDn = 1 - std::exp (-1.0f / (0.002f * sr)); hUp = 1 - std::exp (-1.0f / (0.05f * sr));
    }
    void target (float loudDb, float gate, float norm)
    {
        gT = dbToGain (std::clamp (fin (loudDb, -100.0f), -120.0f, 12.0f)) * std::clamp (fin (gate, 1.0f), 0.0f, 1.0f) * std::clamp (fin (norm, 1.0f), 0.0f, 16.0f);
        const float c = 2.0f * dbToGain (std::clamp (fin (loudDb, -100.0f), -120.0f, 12.0f)) * std::clamp (fin (gate, 1.0f), 0.0f, 1.0f);
        ceil2 = c * c;
    }
    static float safe (float x) { const float m = std::abs (x); return m <= 2.0f ? x : std::copysign (2.0f + 1.9f * std::tanh ((m - 2.0f) / 1.9f), x); }
    bool mix (const float* bl, const float* br, float* L, float* R, int n)
    {
        float s = 0; for (int i = 0; i < n; ++i) s += std::abs (bl[i]) + std::abs (br[i]);
        if (! std::isfinite (s)) return false;
        for (int i = 0; i < n; ++i)
        {
            g += (gT - g) * a;
            const float l = bl[i] * g, r = br[i] * g, p = 0.5f * (l * l + r * r);
            pw += (p - pw) * (p > pw ? aUp : aDn);
            const float want = (ceil2 > 0 && pw > ceil2) ? std::sqrt (ceil2 / pw) : 1.0f;
            h += (want - h) * (want < h ? hDn : hUp);
            L[i] += safe (l * h); R[i] += safe (r * h);
        }
        if (! std::isfinite (pw) || ! std::isfinite (h)) { pw = 0; h = 1; }
        if (! std::isfinite (g) || g < 1e-20f) g = 0;   // (no denormals as it fades out)
        return true;
    }
};

/** a sine grain: an exponential glissando from inc to inc·mul^len (mul 1: a steady grain), its envelope from a table;
    WithSend: it also feeds a depth bus (grainlets' reverberation, p. 127) */
struct SineGrain { float ph = 0, inc = 0, mul = 1, u = 0, du = 0, aL = 0, aR = 0, sL = 0, sR = 0; int left = 0, delay = 0; uint8_t env = 0; };

template <bool WithSend>
inline void renderSine (SineGrain& g, int n, float* bl, float* br, float* sl, float* sr2)
{
    const float* et = EnvTables::get().t[g.env].data();
    const float* st = SineTable::get().t.data();
    const int s = g.delay, e = std::min (n, s + g.left);
    float ph = g.ph, inc = g.inc, u = g.u;
    const float mul = g.mul, du = g.du, aL = g.aL, aR = g.aR, sL = g.sL, sR = g.sR;
    for (int i = s; i < e; ++i)
    {
        const int k = std::min ((int) u, EnvTables::N); const float env = et[k] + (et[k + 1] - et[k]) * (u - (float) k); u += du;
        const float v = env * sine (st, ph);
        ph += inc; ph -= ph >= 1.0f ? 1.0f : 0.0f; inc *= mul;
        bl[i] += v * aL; br[i] += v * aR;
        if constexpr (WithSend) { sl[i] += v * sL; sr2[i] += v * sR; }
    }
    g.ph = ph; g.inc = inc; g.u = u; g.left -= std::max (0, e - s); g.delay = 0;
}
} // namespace clouds

// ---------------------------------------------------------------------------------------------------------------
/** glisson synthesis (Roads, Microsound pp. 121–125): an asynchronous cloud in which every grain is a glissando.
    Start frequencies come from the decoded mel envelope (cumulus: probability ∝ band energy) or from the harmonics
    k·f0 weighted by harm[] (stratus, p. 104): the voicing chooses. Sweep depth from the spectral flux and the pitch
    slope between hops; direction from the f0 slope (both ways at random when unvoiced); magnetisation (fig. 4.1)
    converging on or diverging from a moving centre, f0 or the centroid (the latent chooses both; a gliding pitch
    suspends it, the glide's direction wins). Onsets and
    unvoiced sound make chirps under 10 ms (wood block at ~400 Hz, claves at ~1.5 kHz), voiced sound tweets of
    25–100 ms, steady voiced sound cascades over 200 ms. Density from loudness and flux by the fill factor (sparse
    under 0.5, covered ~1, packed over 1, pp. 105–106). character = sweep depth and magnetisation strength; above
    0.75 a growing share of grains are octave-locked into one endless Shepard glissando (p. 123). */
struct GlissonEngine : Engine
{
    using G = clouds::SineGrain;
    std::array<G, clouds::kPool> pool {}; int active = 0;
    clouds::Scheduler sched; clouds::OutStage out; clouds::MelBands bands; Rand rnd;
    clouds::Cdf<kMel> melCdf; clouds::Cdf<kHarm> harmCdf;
    std::array<float, clouds::kChunk> bl {}, br {};
    float f0 = 220, lf0 = 7.78f, slope = 0, fluxN = 0, onsetEnv = 0, voicing = 0, centroid = 1000; bool primed = false;
    float pStratus = 0, pChirp = 1, pUp = 0.5f, pConverge = 0.5f, mag = 0, depthOct = 0.2f, logTweet = 3.2f, lCentre = 9.97f;
    float shepAmt = 0, shepPhase = 0, shepDir = 1, shepRate = 0.2f, panW = 0.8f;
    float density = 0, norm = 1, fill = 0;
    int peakActive = 0; long spawned = 0, dropped = 0;   // (statistics, for tests and meters)

    void prepare (float s) override
    {
        Engine::prepare (s); if (! (sr > 1000.0f)) sr = 48000;
        (void) clouds::EnvTables::get(); (void) SineTable::get();
        bands.prepare (sr); out.prepare (sr); reset();
        rnd.s = 0x6c15a; primed = false; slope = 0; onsetEnv = 0; shepPhase = 0; density = 0; peakActive = 0; spawned = dropped = 0;
    }
    void reset() { active = 0; sched.next = 0; out.g = 0; }

    void setControl (const Control& c, float character) override
    {
        using namespace clouds;
        const float ch = std::clamp (fin (character, 0.3f), 0.0f, 1.0f), top = 0.45f * sr;
        const float vo = std::clamp (fin (c.voicing, 0.0f), 0.0f, 1.0f);
        const float f = std::clamp (fin (c.f0, 220.0f), 20.0f, top), lf = std::log2 (f);
        // the pitch slope (octaves per hop) while voiced; a leap counts up to half an octave
        const float d = (primed && vo > 0.5f && voicing > 0.5f) ? std::clamp (lf - lf0, -0.5f, 0.5f) : 0.0f;
        slope += 0.35f * (d - slope);
        lf0 = lf; f0 = f; voicing = vo; primed = true;
        fluxN = std::clamp (fin (c.flux, 0.0f) / 6.0f, 0.0f, 1.0f);
        onsetEnv = c.onset ? 1.0f : onsetEnv * 0.85f;
        centroid = std::clamp (fin (c.centroid, 1000.0f), 40.0f, top);
        // where grains start: cumulus (the envelope) or stratus (the harmonics)
        float w[kMel]; bands.weights (c, 1.0f, w); melCdf.build (w, bands.valid);
        float hw[kHarm]; int nh = 0;
        for (int k = 0; k < kHarm && (float) (k + 1) * f < top; ++k) { const float h = std::max (0.0f, fin (c.harm[k], 0.0f)); hw[k] = h * h; nh = k + 1; }
        harmCdf.build (hw, nh);
        pStratus = harmCdf.ok() ? std::clamp ((vo - 0.3f) / 0.5f, 0.0f, 1.0f) : 0.0f;
        // duration classes (p. 122): chirps at onsets and in unvoiced sound, tweets → cascades as voiced sound steadies
        pChirp = std::max (onsetEnv, std::clamp ((0.6f - vo) / 0.4f, 0.0f, 1.0f));
        const float stab = vo * (1 - fluxN), tweetMs = 25.0f * std::pow (14.0f, stab * stab);
        logTweet = std::log (tweetMs);
        // sweep (deep / shallow), direction (up / down / both), magnetisation (converging / diverging), fig. 4.1
        depthOct = std::min (3.0f, (0.04f + 0.96f * ch) * (0.3f + 1.2f * fluxN + 10.0f * std::abs (slope)));
        pUp = vo > 0.5f ? 0.5f + 0.45f * std::tanh (slope * 60.0f) : 0.5f;
        pConverge = 1.0f / (1.0f + std::exp (-3.0f * std::clamp (fin (c.z[0], 0.0f), -5.0f, 5.0f)));
        const float wc = 1.0f / (1.0f + std::exp (-4.0f * std::clamp (fin (c.z[1], 0.0f), -5.0f, 5.0f)));   // (centre: f0 or the centroid)
        lCentre = wc * lf + (1 - wc) * std::log2 (centroid);
        mag = ch * std::max (0.0f, 1 - 2.5f * std::abs (2 * pUp - 1));   // (a gliding pitch wins: magnetisation returns as it steadies)
        panW = 0.5f + 0.4f * ch;
        // Shepard: one pitch class gliding for ever (direction from the pitch slope, else the latent), octaves in a bell
        shepAmt = 0.7f * std::clamp ((ch - 0.75f) / 0.25f, 0.0f, 1.0f);
        if (std::abs (slope) > 0.002f) shepDir = slope > 0 ? 1.0f : -1.0f;
        else if (std::abs (fin (c.z[2], 0.0f)) > 0.5f) shepDir = c.z[2] > 0 ? 1.0f : -1.0f;
        shepRate = 0.15f + 0.35f * fluxN;
        shepPhase += shepDir * shepRate * kHop; shepPhase -= std::floor (shepPhase);
        // density by the fill factor (pp. 105–106): sparse when quiet, packed when loud or busy
        const auto& E = EnvTables::get();
        const float tw = tweetMs * 1e-3f * 1.0422f, twP = tweetMs > 150 ? E.power[Tukey] : E.power[Gauss];
        const float chirpS = 0.0065f, shS = 0.235f;
        const float eDur = shepAmt * shS + (1 - shepAmt) * (pChirp * chirpS + (1 - pChirp) * tw);
        const float eDurP = shepAmt * shS * E.power[Gauss] + (1 - shepAmt) * (pChirp * chirpS * E.power[Expodec] + (1 - pChirp) * tw * twP);
        const float loudN = std::clamp ((fin (c.loud, -60.0f) + 60.0f) / 50.0f, 0.0f, 1.0f);
        fill = 0.2f * std::pow (15.0f, loudN) * (1 + 0.8f * fluxN);
        density = std::min ({ fill / eDur, 32.0f / eDur, 3000.0f });
        norm = 1.0f / std::sqrt (0.5f * std::max (density * eDurP, 0.1f));   // (scaled by the expected overlap)
        out.target (c.loud, c.gate, norm);
    }

    void spawn (int at)
    {
        using namespace clouds;
        if (active >= kPool) { ++dropped; return; }
        const float lo = std::log2 (20.0f), hi = std::log2 (0.45f * sr);
        float ls, le, durS, p; uint8_t env;
        if (rnd.uni() < shepAmt)
        {
            const float pc = lf0 + shepPhase, lc = std::log2 (centroid);
            const float gsn = (rnd.uni() + rnd.uni() + rnd.uni() - 1.5f) * 2.0f;   // (≈ unit normal)
            ls = pc + std::round (lc + 1.3f * gsn - pc);
            for (int k = 0; k < 16 && ls < lo + 0.5f; ++k) ls += 1;
            for (int k = 0; k < 16 && ls > hi - 1.0f; ++k) ls -= 1;
            durS = 0.12f + 0.23f * rnd.uni();
            le = ls + shepDir * shepRate * durS;
            env = Gauss; p = 0.6f * rnd.bi();
        }
        else
        {
            float f = centroid;
            if (rnd.uni() < pStratus) f = (float) (harmCdf.draw (rnd.uni()) + 1) * f0;
            else if (melCdf.ok()) f = bands.drawHz (melCdf.draw (rnd.uni()), rnd.uni());
            ls = std::log2 (std::max (20.0f, f));
            const bool chirp = rnd.uni() < pChirp;
            durS = chirp ? (3.0f + 7.0f * rnd.uni()) * 1e-3f : std::exp (logTweet + 0.5f * rnd.bi()) * 1e-3f;
            env = chirp ? Expodec : durS > 0.15f ? Tukey : Gauss;
            float depth = depthOct * (0.5f + rnd.uni());
            const bool up = rnd.uni() < pUp;
            le = ls + (up ? depth : -depth);
            if (mag > 0)
            {
                if (rnd.uni() < pConverge) le += mag * (lCentre - le);          // converging: the glissando ends on the centre
                else
                {                                                               // diverging: from the centre outward
                    const float away = ls + (ls >= lCentre ? depth : -depth);
                    le += mag * (away - le); ls += mag * (lCentre - ls);
                }
            }
            if (chirp && std::abs (std::exp2 (le) - std::exp2 (ls)) < 120.0f)   // (a chirp sweeps over 100 Hz, p. 122)
            {
                const float dir = le != ls ? (le > ls ? 1.0f : -1.0f) : (up ? 1.0f : -1.0f), fsHz = std::exp2 (ls);
                le = std::log2 (dir > 0 || fsHz < 260.0f ? fsHz + 120.0f : fsHz - 120.0f);
            }
            p = panW * rnd.bi();
        }
        ls = std::clamp (ls, lo, hi); le = std::clamp (le, lo, hi);
        const int len = std::max (16, (int) (durS * sr));
        G& g = pool[(size_t) active++];
        g.ph = rnd.uni(); g.inc = std::exp2 (ls) / sr; g.mul = std::exp2 ((le - ls) / (float) len);
        g.u = 0; g.du = (float) EnvTables::N / (float) len; g.left = len; g.delay = at; g.env = env;
        panGains (p, 1.0f, g.aL, g.aR);
        ++spawned;
    }

    void render (float* L, float* R, int n) override
    {
        for (int off = 0; off < n; off += clouds::kChunk) chunk (L + off, R + off, std::min (clouds::kChunk, n - off));
    }
    void chunk (float* L, float* R, int m)
    {
        using namespace clouds;
        std::fill_n (bl.data(), m, 0.0f); std::fill_n (br.data(), m, 0.0f);
        sched.run (m, density, 1.0f, sr, rnd, [this] (int at) { spawn (at); });
        peakActive = std::max (peakActive, active);
        for (int i = 0; i < active;)
        {
            renderSine<false> (pool[(size_t) i], m, bl.data(), br.data(), nullptr, nullptr);
            if (pool[(size_t) i].left <= 0) pool[(size_t) i] = pool[(size_t) --active]; else ++i;
        }
        if (! out.mix (bl.data(), br.data(), L, R, m)) reset();
    }
};

// ---------------------------------------------------------------------------------------------------------------
/** trainlet synthesis (Roads, Microsound pp. 129–137): a cloud of trainlets, each a short train of band-limited
    impulses — gbuzz: N harmonic cosines from the lowest L, harmonic L+n of strength A·c^n (chroma c: 1 flat, < 1
    lowpass-like, > 1 highpass-like). Each hop N, L and c are fitted to the decoded harm[] (c from an exponential fit of
    the harmonic slope); the pulse rate is f0 (scattered by up to half an octave as the voicing falls under 0.75), N so that
    the top harmonic stays under Nyquist. Durations 40–100 ms (Roads' best, p. 137), longer as the sound steadies;
    attack 5–50 ms (sharp at onsets and with flux); exponential attack, linear sustain, linear decay; density 1–300 per
    second from loudness; quasi-synchronous when steady, asynchronous when not (p. 134); a random place in the stereo
    field per trainlet. After the cloud a constant-Q bandpass on the strongest decoded mel peak among the trainlets' own
    partials adds a formant (p. 137), level-compensated: character = its Q (0.7 → 12) and its mix. */
struct TrainletEngine : Engine
{
    static constexpr int kTab = 2048;
    struct T { float ph = 0, inc = 0, y = 0, aL = 0, aR = 0, m[3] {}, b[3] {}; int len[3] {}, seg = 0, left = 0, delay = 0; };
    std::array<T, clouds::kPool> pool {}; int active = 0;
    std::array<std::array<float, kTab + 1>, 3> tab {}; int cur = 0, nxt = 1, spare = 2; bool fading = false, pending = false; float xf = 0, dxf = 0.002f;
    clouds::Scheduler sched; clouds::OutStage out; clouds::MelBands bands; Rand rnd;
    std::array<float, clouds::kChunk> bl {}, br {};
    SVF bpL, bpR; float fc = 1000, fcT = 1000, q = 0.7f, qT = 0.7f, mix = 0, mixT = 0, comp = 1, compT = 1, mixN = 1, mixNT = 1, gDry = 1, gWet = 0;
    float f0 = 220, spreadOct = 0, lc = -0.2f, onsetEnv = 0, fluxN = 0, durMs = 60, attackMs = 20, irregular = 1, density = 0, norm = 1, fill = 0;
    int L = 1, N = 16, builtL = -1, builtN = -1; float builtLc = 99;
    int peakActive = 0; long spawned = 0, dropped = 0, rebuilds = 0;

    static const std::array<double, kTab>& cosTab()
    {
        static const std::array<double, kTab> t = [] { std::array<double, kTab> a {}; for (int i = 0; i < kTab; ++i) a[(size_t) i] = std::cos (6.283185307179586 * i / kTab); return a; }();
        return t;
    }
    /** one period of gbuzz into tab[slot] (closed form, Moorer 1976), scaled to a sine's mean square (0.5) */
    void build (int slot, int l, int nh, float c)
    {
        const auto& C = cosTab(); auto& t = tab[(size_t) slot];
        const double cc = c, cN = std::pow (cc, nh), cN1 = cN * cc;
        double sum = 0, sum2 = 0, ck = 1; for (int k = 0; k < nh; ++k) { sum += ck; sum2 += ck * ck; ck *= cc; }
        const double scale = 1.0 / std::sqrt (sum2);
        const int msk = kTab - 1;
        for (int i = 0; i < kTab; ++i)
        {
            const double den = 1 - 2 * cc * C[(size_t) i] + cc * cc;
            double v;
            if (std::abs (den) < 1e-9) v = sum;   // (θ = 0 with c = 1: the limit)
            else v = (C[(size_t) ((l * i) & msk)] - cc * C[(size_t) (((l - 1) * i) & msk)] - cN * C[(size_t) (((l + nh) * i) & msk)]
                      + cN1 * C[(size_t) (((l + nh - 1) * i) & msk)]) / den;
            t[(size_t) i] = (float) (v * scale);
        }
        t[kTab] = t[0];
    }

    void prepare (float s) override
    {
        Engine::prepare (s); if (! (sr > 1000.0f)) sr = 48000;
        (void) cosTab(); bands.prepare (sr); out.prepare (sr);
        cur = 0; nxt = 1; spare = 2; fading = pending = false; xf = 0; dxf = 1.0f / (clouds::kHop * sr);
        L = 1; N = 16; lc = std::log (0.8f); build (cur, L, N, 0.8f); builtL = L; builtN = N; builtLc = lc;
        fc = fcT = 1000; q = qT = 0.7f; mix = mixT = 0; comp = compT = 1; mixN = mixNT = 1; gDry = 1; gWet = 0; bpL.set (fc, q, sr); bpR.set (fc, q, sr);
        rnd.s = 0x7a11e7; onsetEnv = 0; density = 0; peakActive = 0; spawned = dropped = rebuilds = 0;
        reset();
    }
    void reset() { active = 0; sched.next = 0; out.g = 0; bpL.reset(); bpR.reset(); }

    void setControl (const Control& c, float character) override
    {
        using namespace clouds;
        const float ch = std::clamp (fin (character, 0.3f), 0.0f, 1.0f), top = 0.45f * sr;
        const float vo = std::clamp (fin (c.voicing, 0.0f), 0.0f, 1.0f);
        f0 = std::clamp (fin (c.f0, 220.0f), 25.0f, std::min (4000.0f, 0.4f * sr));
        spreadOct = 0.5f * std::clamp ((0.75f - vo) / 0.5f, 0.0f, 1.0f);   // (voiced: one pulse rate, the trainlets are in tune)
        fluxN = std::clamp (fin (c.flux, 0.0f) / 6.0f, 0.0f, 1.0f);
        onsetEnv = c.onset ? 1.0f : onsetEnv * 0.85f;
        // fit N, L and chroma to the decoded harmonics (Roads' table 4.2: harmonics 1–64, lowest harmonic, chroma)
        const int maxH = std::max (1, (int) std::floor (top / (f0 * std::exp2 (spreadOct))));   // (top harmonic < Nyquist at the fastest rate)
        const int kMax = std::min (kHarm, maxH);
        float hmax = 0; for (int k = 0; k < kMax; ++k) hmax = std::max (hmax, fin (c.harm[k], 0.0f));
        int l = 1, last = 1; float lcT = std::log (0.8f);
        if (hmax > 1e-12f)
        {
            l = 1; while (l < kMax && fin (c.harm[l - 1], 0.0f) < 0.1f * hmax) ++l;
            l = std::min (l, 16);
            last = l; for (int k = l; k <= kMax; ++k) if (fin (c.harm[k - 1], 0.0f) >= 0.003f * hmax) last = k;
            // chroma: weighted least squares of ln(amplitude) against the harmonic number
            double sw = 0, sx = 0, sy = 0, sxx = 0, sxy = 0;
            for (int k = l; k <= last; ++k)
            {
                const double h = fin (c.harm[k - 1], 0.0f); if (h <= hmax * 1e-4) continue;
                const double x = k, y = std::log (h), wt = h;
                sw += wt; sx += wt * x; sy += wt * y; sxx += wt * x * x; sxy += wt * x * y;
            }
            const double den = sw * sxx - sx * sx;
            if (sw > 0 && den > 1e-12) lcT = (float) std::clamp ((sw * sxy - sx * sy) / den, std::log (0.25), std::log (1.6));
            else lcT = 0;
        }
        int nh = std::max (1, last - l + 1);
        if (last >= kHarm) nh = std::max (1, std::min (64, maxH) - l + 1);   // (the decoder stops at 48; a trainlet may go on to 64)
        nh = std::min ({ nh, 64, maxH - l + 1 }); nh = std::max (1, nh);
        lc += 0.3f * (lcT - lc);
        L = std::min (l, maxH); N = nh;
        if (L != builtL || N != builtN || std::abs (lc - builtLc) > 0.01f)
        {
            build (spare, L, N, std::exp (lc)); pending = true; builtL = L; builtN = N; builtLc = lc; ++rebuilds;
        }
        // durations, attacks, density (table 4.2; p. 137)
        const float stab = vo * (1 - fluxN);
        durMs = 40.0f * std::pow (2.5f, stab);
        attackMs = 50.0f * std::pow (0.1f, std::max (onsetEnv, fluxN));
        irregular = 1.0f - 0.6f * stab;
        const float d = durMs * 1e-3f * 1.01f, a = std::min (attackMs * 1e-3f, 0.4f * d), dec = 0.3f * d, sus = std::max (0.0f, d - a - dec);
        const float eDurP = a * 0.0722f + sus * 0.8575f + dec * 0.2408f;
        const float loudN = std::clamp ((fin (c.loud, -70.0f) + 70.0f) / 60.0f, 0.0f, 1.0f);
        density = std::min (std::pow (300.0f, loudN), 24.0f / d);
        fill = density * d;
        norm = 1.0f / std::sqrt (0.5f * std::max (density * eDurP, 0.1f));
        // the formant: a constant-Q bandpass at the strongest mel peak within the trainlets' own partials ("to accentuate
        // a particular formant in the partial spectrum", p. 137), level-compensated for what it lets through (averaged
        // over the scattered pulse rates)
        {
            const float pLo = std::max (100.0f, (float) L * f0), pHi = std::min ({ 8000.0f, 0.4f * sr, (float) (L + N - 1) * f0 });
            fcT = pHi > pLo * 1.05f ? bands.peakHz (c, pLo, pHi) : std::clamp (std::sqrt ((float) L * (float) (L + N - 1)) * f0, 100.0f, 0.4f * sr);
        }
        qT = 0.7f + 11.3f * ch; mixT = std::pow (ch, 0.7f);
        {
            double num = 0, den = 0; const double cc = std::exp (lc);
            for (int j = 0; j < 5; ++j)
            {
                const double rate = f0 * std::exp2 (spreadOct * (j / 2.0 - 1.0)); double ck = 1;
                for (int k = 0; k < N; ++k)
                {
                    const double r = (L + k) * rate / fcT, x = qT * (r - 1 / r), h2 = 1 / (1 + x * x);
                    num += ck * ck * h2; den += ck * ck; ck *= cc;
                }
            }
            const double frac = std::max (0.01, den > 0 ? num / den : 1.0);
            // (dry and the compensated band are correlated by √frac: their sum is brought back to unit power)
            const double pw = (1 - mixT) * (1 - mixT) + mixT * mixT + 2 * (1 - mixT) * mixT * std::sqrt (frac);
            compT = (float) (1 / std::sqrt (frac)); mixNT = (float) (1 / std::sqrt (std::max (0.25, pw)));
        }
        out.target (c.loud, c.gate, norm);
    }

    void spawn (int at)
    {
        if (active >= clouds::kPool) { ++dropped; return; }
        T& t = pool[(size_t) active++];
        const float rate = f0 * std::exp2 (spreadOct * rnd.bi());
        const float dS = durMs * 1e-3f * std::exp2 (0.35f * rnd.bi());
        const int len = std::max (32, (int) (dS * sr));
        const int A = std::clamp ((int) (attackMs * 1e-3f * sr), 1, (int) (0.4f * len)), D = std::max (1, (int) (0.3f * len)), S = std::max (0, len - A - D);
        const float ra = std::pow (1000.0f, 1.0f / (float) A);
        t.ph = 0; t.inc = rate / sr; t.y = 0;
        t.len[0] = A; t.len[1] = S; t.len[2] = D;
        t.m[0] = ra; t.b[0] = (ra - 1) / 999.0f;     // exponential attack (−60 dB → 0 dB)
        t.m[1] = 1; t.b[1] = 0; t.m[2] = 1; t.b[2] = 0;   // linear sustain and decay (slopes set as each begins)
        t.seg = 0; t.left = A; t.delay = at;
        clouds::panGains (0.75f * rnd.bi(), 1.0f, t.aL, t.aR);
        ++spawned;
    }

    template <bool Fade>
    void renderOne (T& t, int m, const float* ta, const float* tb, float x0)
    {
        int i = t.delay; t.delay = 0;
        float y = t.y, ph = t.ph; const float inc = t.inc, aL = t.aL, aR = t.aR;
        while (i < m && t.seg < 3)
        {
            const int run = std::min (m - i, t.left);
            const float mm = t.m[t.seg], bb = t.b[t.seg];
            for (int k = i; k < i + run; ++k)
            {
                y = y * mm + bb;
                const float x = ph * (float) kTab; const int j = (int) x; const float fr = x - (float) j;
                float w = ta[j] + (ta[j + 1] - ta[j]) * fr;
                if constexpr (Fade) { const float wb = tb[j] + (tb[j + 1] - tb[j]) * fr; w += (wb - w) * std::min (1.0f, x0 + dxf * (float) k); }
                ph += inc; ph -= ph >= 1.0f ? 1.0f : 0.0f;
                const float v = y * w; bl[(size_t) k] += v * aL; br[(size_t) k] += v * aR;
            }
            i += run; t.left -= run;
            if (t.left <= 0)
            {
                ++t.seg;
                while (t.seg < 3 && t.len[t.seg] <= 0) ++t.seg;
                if (t.seg < 3)
                {
                    t.left = t.len[t.seg];
                    t.b[t.seg] = t.seg == 1 ? -0.15f * y / (float) t.left : -y / (float) t.left;
                }
            }
        }
        t.y = y; t.ph = ph;
    }

    void render (float* L_, float* R_, int n) override
    {
        for (int off = 0; off < n; off += clouds::kChunk) chunk (L_ + off, R_ + off, std::min (clouds::kChunk, n - off));
    }
    void chunk (float* L_, float* R_, int m)
    {
        using namespace clouds;
        std::fill_n (bl.data(), m, 0.0f); std::fill_n (br.data(), m, 0.0f);
        if (! fading && pending) { std::swap (nxt, spare); fading = true; xf = 0; pending = false; }
        sched.run (m, density, irregular, sr, rnd, [this] (int at) { spawn (at); });
        peakActive = std::max (peakActive, active);
        const float* ta = tab[(size_t) cur].data(); const float* tb = tab[(size_t) nxt].data();
        for (int i = 0; i < active;)
        {
            if (fading) renderOne<true> (pool[(size_t) i], m, ta, tb, xf); else renderOne<false> (pool[(size_t) i], m, ta, tb, 0);
            if (pool[(size_t) i].seg >= 3) pool[(size_t) i] = pool[(size_t) --active]; else ++i;
        }
        if (fading) { xf += dxf * (float) m; if (xf >= 1) { fading = false; std::swap (cur, nxt); } }
        // the formant: centre, Q, mix and compensation glide (~30 ms); coefficients every 32 samples, gains ramped per sample
        for (int s0 = 0; s0 < m; s0 += 32)
        {
            const int len = std::min (32, m - s0);
            const float ac = 1 - std::exp (-(float) len / (0.03f * sr));
            fc = std::exp (std::log (fc) + ac * (std::log (fcT) - std::log (fc))); q += ac * (qT - q); mix += ac * (mixT - mix);
            comp += ac * (compT - comp); mixN += ac * (mixNT - mixN);
            const float k = 1.0f / std::max (0.05f, q), wetT = mix * comp * k * mixN, dryT = (1 - mix) * mixN;   // (k·bp: unity gain at the centre)
            if (mix < 1e-4f && mixT < 1e-4f && gWet < 1e-6f)
            {   // (no formant: the filters rest)
                gWet = 0; const float dd = (dryT - gDry) / (float) len;
                for (int i = s0; i < s0 + len; ++i) { gDry += dd; bl[(size_t) i] *= gDry; br[(size_t) i] *= gDry; }
                bpL.reset(); bpR.reset(); continue;
            }
            bpL.set (fc, q, sr); bpR.set (fc, q, sr);
            const float dd = (dryT - gDry) / (float) len, dw = (wetT - gWet) / (float) len;
            for (int i = s0; i < s0 + len; ++i)
            {
                gDry += dd; gWet += dw;
                bl[(size_t) i] = gDry * bl[(size_t) i] + gWet * bpL.bp (bl[(size_t) i]); br[(size_t) i] = gDry * br[(size_t) i] + gWet * bpR.bp (br[(size_t) i]);
            }
        }
        for (SVF* f : { &bpL, &bpR }) { if (std::abs (f->ic1) < 1e-20f) f->ic1 = 0; if (std::abs (f->ic2) < 1e-20f) f->ic2 = 0; }
        if (! std::isfinite (gDry) || ! std::isfinite (gWet)) { gDry = 1; gWet = 0; }
        if (! out.mix (bl.data(), br.data(), L_, R_, m)) reset();
    }
};

// ---------------------------------------------------------------------------------------------------------------
/** grainlet synthesis (Roads, Microsound pp. 125–129; "linking the degree of order", p. 304): an asynchronous cloud of
    sine grains whose frequencies come from the decoded mel envelope and noise bands, whose durations are counted in
    cycles of their own period (k = 1..20, as in wavelets) with an attractor — at f0 when voiced, else at the main mel
    peak — near which grains grow long into a continuous band (fig. 4.5). A linkage matrix ties duration, amplitude,
    stereo position and depth (a per-grain send into a short, dark diffusion tail: "spatial depth, the amount of
    reverberation", p. 127) to frequency, duration, amplitude and the time since the last onset; the latent sets each
    link's sign (direct or inverse, fig. 4.3) and strength. The flux sets the master's degree of order: steady sound
    keeps grains on the strongest peaks and their linked parameters drifting slowly (stable), busy sound scatters them;
    a parameter linked inversely (the latent again) does the opposite. character = cloud density as fill factor:
    0.3 (pointillist, under 0.5/D) → 4 (packed, over 2/D). */
struct GrainletEngine : Engine
{
    using G = clouds::SineGrain;
    std::array<G, clouds::kPool> pool {}; int active = 0;
    clouds::Scheduler sched; clouds::OutStage out; clouds::MelBands bands; Rand rnd, mc;
    clouds::Cdf<kMel> melCdf; clouds::Cdf<kNoise> noiseCdf;
    std::array<float, clouds::kChunk> bl {}, br {}, sl {}, sr2 {};
    // the depth: two allpass diffusers per side into a 2 x 2 feedback delay with a lowpass in the loop (~0.4 s tail)
    std::vector<float> dbuf; struct Line { int off = 0, len = 1, w = 0; }; std::array<Line, 6> lines {}; float lpL = 0, lpR = 0, damp = 0.3f;
    // the cloud, as set each hop
    float lfa = 8, f0 = 220, voicing = 0, wNoise = 0.2f, order = 0.2f, sinceOnset = 0;
    float link[9] {};                     // d←f, a←d, a←f, p←f, p←d, p←a, r←d, r←f, r←t (signs and strengths from z[0..8])
    float dis[4] { 0.5f, 0.5f, 0.5f, 0.5f }, walk[4] {};   // degree of disorder (order links from z[9..12]) and slow drift of d, a, p, r
    float density = 0, norm = 1, fill = 0.3f, eDur = 0.03f, eEnergy = 0.01f; bool primedE = false;
    int peakActive = 0; long spawned = 0, dropped = 0;
    struct Spec { float hz = 440, dur = 0.02f, amp = 1, pan = 0, depth = 0; uint8_t env = 0; };

    void prepare (float s) override
    {
        Engine::prepare (s); if (! (sr > 1000.0f)) sr = 48000;
        (void) clouds::EnvTables::get(); (void) SineTable::get();
        bands.prepare (sr); out.prepare (sr);
        const float ms[6] = { 5.3f, 11.7f, 6.1f, 12.9f, 31.3f, 41.9f };
        int off = 0; for (int i = 0; i < 6; ++i) { lines[(size_t) i].off = off; lines[(size_t) i].len = std::max (2, (int) (ms[i] * 1e-3f * sr)); lines[(size_t) i].w = 0; off += lines[(size_t) i].len; }
        dbuf.assign ((size_t) off, 0.0f);   // (same size on a reset: no allocation)
        damp = 1 - std::exp (-kTwoPi * 2800.0f / sr);
        rnd.s = 0x9e3779b9u; mc.s = 0x51ed27u; primedE = false; sinceOnset = 0; density = 0; peakActive = 0; spawned = dropped = 0; order = 0.2f;
        for (int i = 0; i < 4; ++i) { walk[i] = 0; dis[i] = 0.5f; }
        for (auto& l : link) l = 0;
        reset();
    }
    void reset() { active = 0; sched.next = 0; out.g = 0; std::fill (dbuf.begin(), dbuf.end(), 0.0f); lpL = lpR = 0; }

    void setControl (const Control& c, float character) override
    {
        using namespace clouds;
        const float ch = std::clamp (fin (character, 0.3f), 0.0f, 1.0f), top = 0.45f * sr;
        const float vo = std::clamp (fin (c.voicing, 0.0f), 0.0f, 1.0f);
        f0 = std::clamp (fin (c.f0, 220.0f), 20.0f, top); voicing = vo;
        sinceOnset = c.onset ? 0.0f : std::min (10.0f, sinceOnset + kHop);
        // the master's degree of order (p. 304): steady → ordered, busy → erratic (≈ 100 ms)
        order += 0.1f * (std::clamp (fin (c.flux, 0.0f) / 5.0f, 0.0f, 1.0f) - order);
        const float D = order;
        // the links (fig. 4.3): sign = direct / inverse, from the latent
        for (int i = 0; i < 9; ++i) link[i] += 0.2f * (std::tanh (0.9f * std::clamp (fin (c.z[i], 0.0f), -5.0f, 5.0f)) - link[i]);
        // linking the degree of order: a direct link keeps the dependent as ordered as the master, an inverse one not
        for (int i = 0; i < 4; ++i)
        {
            const float s = std::tanh (1.2f * std::clamp (fin (c.z[9 + i], 0.0f), -5.0f, 5.0f));
            const float t = 0.5f + std::abs (s) * ((s >= 0 ? D : 1 - D) - 0.5f);
            dis[i] += 0.1f * (t - dis[i]);
            walk[i] += 0.06f * rnd.bi(); if (walk[i] > 1) walk[i] = 2 - walk[i]; if (walk[i] < -1) walk[i] = -2 - walk[i];
        }
        // where grains are: the mel envelope (ordered: on its peaks; erratic: across it) and the noise bands
        const float qx = 2.5f - 1.9f * D;
        float w[kMel]; bands.weights (c, qx, w); melCdf.build (w, bands.valid);
        float nw[kNoise]; int nn = 0; float mx = -300;
        for (int b = 0; b < kNoise && noiseBandEdge (b) < top; ++b) { mx = std::max (mx, fin (c.noise[b], -300.0f)); nn = b + 1; }
        for (int b = 0; b < nn; ++b) { const float d = (fin (c.noise[b], -300.0f) - mx) * qx; nw[b] = d < -70.0f ? 0.0f : std::pow (10.0f, d * 0.1f); }
        noiseCdf.build (nw, nn);
        wNoise = noiseCdf.ok() ? std::clamp ((1 - vo) * 0.6f + fin (c.flatness, 0.1f), 0.05f, 0.85f) : 0.0f;
        if (! melCdf.ok()) wNoise = noiseCdf.ok() ? 1.0f : 0.0f;
        // the attractor: f0 when voiced, else the main mel peak (log-blended, glides)
        const float va = std::clamp ((vo - 0.3f) / 0.4f, 0.0f, 1.0f);
        const float lfaT = va * std::log2 (f0) + (1 - va) * std::log2 (bands.peakHz (c, 60.0f, std::min (8000.0f, top)));
        lfa = primedE ? lfa + 0.3f * (lfaT - lfa) : lfaT;
        // fill factor from character (pp. 105–106); density = fill / mean duration, estimated from the cloud itself
        fill = 0.3f * std::pow (4.0f / 0.3f, ch);
        {
            float sd = 0, se = 0; const auto& E = EnvTables::get();
            for (int j = 0; j < 32; ++j)
            {
                const Spec s = draw (mc);
                sd += s.dur; se += s.amp * s.amp * s.dur * E.power[s.env] * ((1 - 0.5f * s.depth) * (1 - 0.5f * s.depth) + s.depth * s.depth);
            }
            sd /= 32; se /= 32;
            if (! primedE) { eDur = sd; eEnergy = se; primedE = true; } else { eDur += 0.25f * (sd - eDur); eEnergy += 0.25f * (se - eEnergy); }
        }
        eDur = std::max (eDur, 1e-4f);
        density = std::min ({ fill / eDur, 40.0f / eDur, 4000.0f });
        norm = 1.0f / std::sqrt (0.5f * std::max (density * eEnergy, 0.1f));
        out.target (c.loud, c.gate, norm);
    }

    /** one grainlet's parameters by the links; uses only state set in setControl (the random source is the caller's) */
    Spec draw (Rand& r) const
    {
        using namespace clouds;
        Spec s; const float top = 0.45f * sr;
        if (r.uni() < wNoise) { const int b = noiseCdf.draw (r.uni()); const float lo = noiseBandEdge (b), hi = std::min (top, noiseBandEdge (b + 1)); s.hz = lo * std::pow (std::max (1.0f, hi / lo), r.uni()); }
        else if (melCdf.ok()) s.hz = bands.drawHz (melCdf.draw (r.uni()), r.uni());
        else s.hz = std::exp2 (lfa);
        s.hz = std::clamp (s.hz, 20.0f, top);
        const float rel = std::log2 (s.hz) - lfa, xf = std::clamp (rel / 3.0f, -1.0f, 1.0f);
        auto jit = [&] (int i) { return (1 - dis[i]) * walk[i] + dis[i] * r.bi(); };   // ordered: drifts slowly; erratic: anew each grain
        // duration in cycles: long near the attractor (fig. 4.5), linked to frequency, with its own (dis)order
        float k = 1 + 19 * std::exp (-0.5f * (rel / 0.45f) * (rel / 0.45f));
        k *= std::exp2 (1.2f * link[0] * xf + 0.8f * jit (0));
        k = std::clamp (k, 1.0f, 20.0f);
        s.dur = std::clamp (k / s.hz, 0.001f, 0.5f);
        const float xd = std::clamp (std::log2 (s.dur / 0.03f) / 2.5f, -1.0f, 1.0f);
        // amplitude ← duration, frequency (direct: long / high grains louder; inverse: short / low ones)
        const float adb = std::clamp (9 * (link[1] * xd + link[2] * xf) + 8 * jit (1), -18.0f, 18.0f);
        s.amp = std::pow (10.0f, adb / 20.0f);
        const float xa = std::clamp (adb / 12.0f, -1.0f, 1.0f);
        // position ← frequency, duration, amplitude (frequency-space, space-duration, amplitude-space experiments)
        const float lsum = std::abs (link[3]) + std::abs (link[4]) + std::abs (link[5]);
        s.pan = std::clamp (link[3] * xf + link[4] * xd + link[5] * xa + std::max (0.3f, 1 - 0.5f * lsum) * jit (2), -1.0f, 1.0f);
        // depth ← duration, frequency, time since the onset (fig. 4.3: later grainlets more reverberation)
        const float xt = std::clamp (sinceOnset / 1.5f, 0.0f, 1.0f) * 2 - 1;
        s.depth = std::clamp (0.35f + 0.35f * (link[6] * xd + link[7] * xf + link[8] * xt) + 0.3f * jit (3), 0.0f, 1.0f);
        // envelope: long attractor grains a quasi-Gaussian band, others Gaussian; erratic amplitude, odd shapes
        s.env = k > 12 ? Tukey : Gauss;
        // (odd shapes only from 12.5 ms: an expodec's 4 % edge stays over 0.5 ms, and a loud grain of a few cycles with a
        // kinked or sudden envelope is a click, not an articulation; under that every grain is Gaussian)
        if (r.uni() < 0.6f * dis[1] && s.dur >= 0.0125f) { static constexpr uint8_t odd[4] = { Triangle, Sinc, Expodec, Rexpodec }; s.env = odd[std::min (3, (int) (r.uni() * 4))]; }
        return s;
    }

    void spawn (int at)
    {
        using namespace clouds;
        if (active >= kPool) { ++dropped; return; }
        const Spec s = draw (rnd);
        const int len = std::max (16, (int) (s.dur * sr));
        G& g = pool[(size_t) active++];
        g.ph = rnd.uni(); g.inc = s.hz / sr; g.mul = 1; g.u = 0; g.du = (float) EnvTables::N / (float) len; g.left = len; g.delay = at; g.env = s.env;
        panGains (s.pan, s.amp * (1 - 0.5f * s.depth), g.aL, g.aR);
        panGains (s.pan, s.amp * s.depth, g.sL, g.sR);
        ++spawned;
    }

    void diffuse (int m)
    {
        float* b = dbuf.data();
        auto ap = [b] (Line& l, float x) { float& d = b[l.off + l.w]; const float y = d; const float v = x + 0.6f * y; d = v; if (++l.w >= l.len) l.w = 0; return y - 0.6f * v; };
        Line& fl = lines[4]; Line& fr = lines[5];
        for (int i = 0; i < m; ++i)
        {
            const float xl = ap (lines[1], ap (lines[0], sl[(size_t) i] + 1e-20f)), xr = ap (lines[3], ap (lines[2], sr2[(size_t) i] + 1e-20f));
            float& dl = b[fl.off + fl.w]; float& dr = b[fr.off + fr.w];
            const float oL = dl, oR = dr;
            lpL += damp * (0.42f * (oL + oR) - lpL); lpR += damp * (0.42f * (oL - oR) - lpR);   // (Hadamard × 0.6, lowpass)
            dl = xl + lpL; dr = xr + lpR;   // (the 1e-20 offset at the inputs keeps every line out of denormals)
            if (++fl.w >= fl.len) fl.w = 0; if (++fr.w >= fr.len) fr.w = 0;
            bl[(size_t) i] += 0.35f * xl + 0.6f * oL; br[(size_t) i] += 0.35f * xr + 0.6f * oR;
        }
        if (! std::isfinite (lpL) || ! std::isfinite (lpR)) { std::fill (dbuf.begin(), dbuf.end(), 0.0f); lpL = lpR = 0; }
    }

    void render (float* L, float* R, int n) override
    {
        for (int off = 0; off < n; off += clouds::kChunk) chunk (L + off, R + off, std::min (clouds::kChunk, n - off));
    }
    void chunk (float* L, float* R, int m)
    {
        using namespace clouds;
        std::fill_n (bl.data(), m, 0.0f); std::fill_n (br.data(), m, 0.0f); std::fill_n (sl.data(), m, 0.0f); std::fill_n (sr2.data(), m, 0.0f);
        sched.run (m, density, 1.0f, sr, rnd, [this] (int at) { spawn (at); });
        peakActive = std::max (peakActive, active);
        for (int i = 0; i < active;)
        {
            renderSine<true> (pool[(size_t) i], m, bl.data(), br.data(), sl.data(), sr2.data());
            if (pool[(size_t) i].left <= 0) pool[(size_t) i] = pool[(size_t) --active]; else ++i;
        }
        diffuse (m);
        if (! out.mix (bl.data(), br.data(), L, R, m)) reset();
    }
};
} // namespace ns::dsp
