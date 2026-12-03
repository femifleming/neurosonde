// Neurosonde for Tafel (ns9), stereo, after ~/neural-instrument (Source/dsp/Synths.h, Analysis.h, ml/Brain.h).
//
// It listens to what is routed into it (the Tap by default), learns it, and resynthesises from what it learned.
//   * analysis (background thread, every 10 ms): 24 mel bands, pitch (YIN on a decimated window), voicing,
//     loudness, centroid, flatness, flux / onsets, the harmonic distribution at k·f0 and 12 noise bands -
//     the same descriptors as the original's Analyser, fewer bands.
//   * the brain, tablet-sized: a 12 x 12 self-organising map (Kohonen) whose nodes hold whole frames, trained
//     online on the background thread (learning rate + neighbourhood shrinking to floors, a gate so silence
//     isn't learned), hit counts, a U-matrix, and a Markov chain over the nodes the input moves through (the
//     "dream": a second way of moving, standing in for the original's GRU). Memories: 4 slots on the sdcard.
//   * the probe: where on the map the sound comes from - your finger, or it wanders (temperature), follows the
//     input's own node (follow), dreams along learned transitions, or flies a route of waypoints.
//   * synthesis: seven of the original's engines, driven every 10 ms by the frame decoded at the probe
//     (bilinear between 4 nodes): harmonic (DDSP harmonics + noise bands), modal, fm, pulsar, swarm, scanned,
//     bowed. Two layers (A, B) with a morph, each level-matched to the decoded loudness (-24..+18 dB), then
//     gain / auto gain, dry-wet, width, a small reverb and the look-ahead limiter at the ceiling.
#include "Module.h"
#include "Dsp.h"
#include "Engine.h"
#include "Master.h"
#include "NeuroConv.h"
#include "NeuroRadio.h" // the KiwiSDR receiver, NOAA Weather Radio, the weather (Neurosonde 1.2, synced)
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>
#include <sys/stat.h>
#include <string>
#include <vector>
#include "neuro_words/Lexicon.h" // the user's own lexicon from ~/neural-instrument (vendored unchanged)

namespace tf
{
namespace ns
{
constexpr int kMel = 24, kHarm = 24, kNoise = 12;
constexpr int G = 12, NN = G * G;
constexpr float SR = 44100.0f;
constexpr int HOP = 441; // 10 ms

inline float hzToMel(float f) { return 2595.0f * std::log10(1.0f + f / 700.0f); }
inline float melToHz(float m) { return 700.0f * (std::pow(10.0f, m / 2595.0f) - 1.0f); }
inline float noiseBandEdge(int i) { return 40.0f * std::pow(400.0f, (float)i / kNoise); }
inline float melCenter(int i) { const float lo = hzToMel(30.0f), hi = hzToMel(16000.0f); return melToHz(lo + (hi - lo) * (i + 1) / (kMel + 1)); }

struct SineTable
{
    static constexpr int N = 4096;
    float t[N + 1];
    SineTable() { for (int i = 0; i <= N; ++i) t[i] = std::sin(kTwoPi * i / N); }
    static const SineTable& get() { static SineTable s; return s; }
    inline float operator()(double ph) const
    {
        double q = ph - std::floor(ph);
        const float x = (float)(q * N);
        const int i = (int)x;
        return t[i] + (t[i + 1] - t[i]) * (x - i);
    }
    /** the same lookup for a 32-bit fixed-point phase (one turn = 2^32: it wraps by itself, no floor) */
    inline float at(uint32_t ph) const
    {
        static_assert(N == 4096, "12 index bits");
        const uint32_t i = ph >> 20;
        return t[i] + (t[i + 1] - t[i]) * ((float)(ph & 0xFFFFFu) * (1.0f / 1048576.0f));
    }
};

/** a whole decoded frame: what a node holds and what the engines play */
struct Frame
{
    float mel[kMel];   // dB
    float harm[kHarm]; // distribution (sums to ~1)
    float noise[kNoise]; // dB
    float lf0;         // log2 Hz
    float voicing, loud, lcent, flat, flux;
    static constexpr int kSize = kMel + kHarm + kNoise + 6;
    float* data() { return mel; }
    const float* data() const { return mel; }
};
static_assert(sizeof(Frame) == sizeof(float) * Frame::kSize, "frame packing");

/** the control the engines read (Neurosonde's Control, in plain units) */
struct Control
{
    float mel[kMel], harm[kHarm], noise[kNoise];
    float f0 = 220, voicing = 0, loud = -60, centroid = 1000, flatness = 0.1f, flux = 0;
    bool onset = false;
    float gate = 1, z2 = 0;
    // the ear tones (Oneirophone's difference tones as a layer): the input's tracked pitch (0 = none), how to use it
    float earF0 = 0, earGlideMs = 40; int earMode = 0, earInterval = 0;
};
inline float earIntervalRatio(int i) { static const float r[] = { 1.0f, 0.5f, 2.0f, 1.5f, 4.0f / 3.0f, 1.25f, 1.2f }; return r[std::min(6, std::max(0, i))]; }

inline float envAt(const Control& c, float hz)
{
    const float mLo = hzToMel(30.0f), mHi = hzToMel(16000.0f);
    const float pos = (hzToMel(std::max(30.0f, hz)) - mLo) / (mHi - mLo) * (kMel + 1) - 1;
    if (pos <= 0) return c.mel[0];
    if (pos >= kMel - 1) return c.mel[kMel - 1] - 6 * (pos - (kMel - 1));
    const int i = (int)pos;
    const float f = pos - i;
    return c.mel[i] * (1 - f) + c.mel[i + 1] * f;
}

inline int envelopePeaks(const Control& c, float lo, float hi, float* hz, float* db, int maxN)
{
    struct Pk { float hz, db; } pk[kMel];
    int np = 0;
    for (int i = 1; i < kMel - 1; ++i)
    {
        const float f = melCenter(i);
        if (f < lo || f > hi) continue;
        if (c.mel[i] > c.mel[i - 1] && c.mel[i] >= c.mel[i + 1])
        {
            // parabolic refinement in mel
            const float a = c.mel[i - 1], b = c.mel[i], d = c.mel[i + 1], den = a - 2 * b + d;
            const float off = std::fabs(den) > 1e-6f ? clampf(0.5f * (a - d) / den, -0.5f, 0.5f) : 0.0f;
            const float m0 = hzToMel(melCenter(i)), m1 = hzToMel(melCenter(i + 1));
            pk[np++] = { melToHz(m0 + off * (m1 - m0)), b - 0.25f * (a - d) * off };
        }
    }
    std::sort(pk, pk + np, [](const Pk& x, const Pk& y) { return x.db > y.db; });
    const int n = std::min(np, maxN);
    for (int i = 0; i < n; ++i) { hz[i] = pk[i].hz; db[i] = pk[i].db; }
    return n;
}

struct Rand { uint32_t s = 22222; float uni() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return (float)(s & 0xffffff) / 16777216.0f; } float bi() { return 2 * uni() - 1; } };

struct SVF
{
    float g = 0, k = 1, ic1 = 0, ic2 = 0, a1 = 0, a2 = 0, a3 = 0;
    void set(float fc, float q)
    {
        g = std::tan(kPi * clampf(fc, 10.0f, SR * 0.45f) / SR); k = 1.0f / std::max(0.05f, q);
        a1 = 1 / (1 + g * (g + k)); a2 = g * a1; a3 = g * a2;
    }
    float bp(float x) { const float v3 = x - ic2, v1 = a1 * ic1 + a2 * v3, v2 = ic2 + a2 * ic1 + a3 * v3; ic1 = 2 * v1 - ic1; ic2 = 2 * v2 - ic2; return v1; }
    float lp(float x) { const float v3 = x - ic2, v1 = a1 * ic1 + a2 * v3, v2 = ic2 + a2 * ic1 + a3 * v3; ic1 = 2 * v1 - ic1; ic2 = 2 * v2 - ic2; return v2; }
};

struct Eng
{
    float q = 1; // CPU quality 0.3..1 (EngineApi::quality): engines with many partials / modes use fewer
    int count(int n) const { return std::max(4, (int)(n * q)); }
    virtual ~Eng() {}
    virtual void setControl(const Control& c, float character) = 0;
    virtual void render(float* L, float* R, int n) = 0; // adds
    virtual void reset() {}
};

// ---- harmonic: DDSP, harmonics at the decoded distribution + filtered noise bands (Engel et al.)
struct HarmonicEng : Eng
{
    uint32_t ph[kHarm] = {}; float amp[kHarm] = {}, tgt[kHarm] = {}, f0 = 220, f0t = 220;
    SVF bands[kNoise]; float bg[kNoise] = {}, bgT[kNoise] = {}; Rand rnd;
    HarmonicEng() { for (int b = 0; b < kNoise; ++b) { const float lo = noiseBandEdge(b), hi = noiseBandEdge(b + 1), c = std::sqrt(lo * hi); bands[b].set(c, c / (hi - lo) * 1.2f); } }
    void setControl(const Control& c, float ch) override
    {
        f0t = c.f0;
        const float a = dbToGain(c.loud + 6) * c.gate;
        const float harmonic = clampf(c.voicing * 1.2f - 0.1f, 0.0f, 1.0f) * (1 - 0.6f * ch);
        for (int k = 0; k < kHarm; ++k) tgt[k] = (c.f0 * (k + 1) < SR * 0.45f) ? a * harmonic * c.harm[k] * 1.4f : 0.0f;
        float mx = -200; for (int b = 0; b < kNoise; ++b) mx = std::max(mx, c.noise[b]);
        const float noiseRel = std::min(1.0f, dbToGain(mx - c.loud + 26));
        for (int b = 0; b < kNoise; ++b) bgT[b] = dbToGain(c.noise[b] - mx) * noiseRel * a * (1 - harmonic * 0.7f) * (0.35f + ch) * 1.6f;
    }
    void render(float* L, float* R, int n) override
    {
        // the same sound as one sample at a time over every harmonic, arranged for speed: the glide once per sample,
        // then one harmonic (one noise band) at a time over the block, phases in 32-bit fixed point
        const auto& S = SineTable::get();
        const float sm = 1 - std::exp(-1.0f / (0.01f * SR));
        const int nh = count(kHarm);
        float out[kMaxBlock], wn[kMaxBlock];
        uint32_t winc[kMaxBlock], incSum = 0;
        for (int i = 0; i < n; ++i)
        {
            f0 += (f0t - f0) * sm;
            double w = (double)f0 / SR; w -= std::floor(w);
            winc[i] = (uint32_t)std::min(4294967295.0, w * 4294967296.0 + 0.5); // nearest: no slow drift
            incSum += winc[i];
            wn[i] = rnd.bi();
            out[i] = 0;
        }
        const float keep = std::pow(1 - sm, (float)n);
        // the sounding harmonics (silent ones just move their phase on), four at a time: four independent chains
        int act[kHarm], na = 0;
        for (int k = 0; k < nh; ++k)
        {
            const float tg = tgt[k], a = amp[k];
            if (a <= 1e-6f && tg <= 1e-6f) { ph[k] += (uint32_t)(k + 1) * incSum; amp[k] = tg + (a - tg) * keep; continue; }
            act[na++] = k;
        }
        int j = 0;
        for (; j + 4 <= na; j += 4)
        {
            const int k0 = act[j], k1 = act[j + 1], k2 = act[j + 2], k3 = act[j + 3];
            const uint32_t m0 = k0 + 1, m1 = k1 + 1, m2 = k2 + 1, m3 = k3 + 1;
            const float t0 = tgt[k0], t1 = tgt[k1], t2 = tgt[k2], t3 = tgt[k3];
            uint32_t p0 = ph[k0], p1 = ph[k1], p2 = ph[k2], p3 = ph[k3];
            float a0 = amp[k0], a1 = amp[k1], a2 = amp[k2], a3 = amp[k3];
            for (int i = 0; i < n; ++i)
            {
                const uint32_t w = winc[i];
                a0 += (t0 - a0) * sm; a1 += (t1 - a1) * sm; a2 += (t2 - a2) * sm; a3 += (t3 - a3) * sm;
                p0 += m0 * w; p1 += m1 * w; p2 += m2 * w; p3 += m3 * w;
                float acc = out[i];
                if (a0 > 1e-6f) acc += a0 * S.at(p0);
                if (a1 > 1e-6f) acc += a1 * S.at(p1);
                if (a2 > 1e-6f) acc += a2 * S.at(p2);
                if (a3 > 1e-6f) acc += a3 * S.at(p3);
                out[i] = acc;
            }
            ph[k0] = p0; ph[k1] = p1; ph[k2] = p2; ph[k3] = p3;
            amp[k0] = a0; amp[k1] = a1; amp[k2] = a2; amp[k3] = a3;
        }
        for (; j < na; ++j)
        {
            const int k = act[j];
            const uint32_t mul = (uint32_t)(k + 1);
            const float tg = tgt[k];
            float a = amp[k];
            uint32_t p = ph[k];
            for (int i = 0; i < n; ++i)
            {
                a += (tg - a) * sm;
                p += mul * winc[i];
                if (a > 1e-6f) out[i] += a * S.at(p);
            }
            ph[k] = p; amp[k] = a;
        }
        // the noise bands, likewise four at a time
        int ab[kNoise], nb = 0;
        for (int b = 0; b < kNoise; ++b)
        {
            const float g = bg[b], gt = bgT[b];
            if (g <= 1e-6f && gt <= 1e-6f) { bg[b] = gt + (g - gt) * keep; continue; }
            ab[nb++] = b;
        }
        j = 0;
        for (; j + 4 <= nb; j += 4)
        {
            const int b0 = ab[j], b1 = ab[j + 1], b2 = ab[j + 2], b3 = ab[j + 3];
            SVF f0 = bands[b0], f1 = bands[b1], f2 = bands[b2], f3 = bands[b3];
            float g0 = bg[b0], g1 = bg[b1], g2 = bg[b2], g3 = bg[b3];
            const float u0 = bgT[b0], u1 = bgT[b1], u2 = bgT[b2], u3 = bgT[b3];
            for (int i = 0; i < n; ++i)
            {
                const float x = wn[i];
                g0 += (u0 - g0) * sm; g1 += (u1 - g1) * sm; g2 += (u2 - g2) * sm; g3 += (u3 - g3) * sm;
                float acc = out[i];
                if (g0 > 1e-6f) acc += g0 * f0.bp(x);
                if (g1 > 1e-6f) acc += g1 * f1.bp(x);
                if (g2 > 1e-6f) acc += g2 * f2.bp(x);
                if (g3 > 1e-6f) acc += g3 * f3.bp(x);
                out[i] = acc;
            }
            bands[b0] = f0; bands[b1] = f1; bands[b2] = f2; bands[b3] = f3;
            bg[b0] = g0; bg[b1] = g1; bg[b2] = g2; bg[b3] = g3;
        }
        for (; j < nb; ++j)
        {
            const int b = ab[j];
            float g = bg[b]; const float gt = bgT[b];
            SVF f = bands[b];
            for (int i = 0; i < n; ++i) { g += (gt - g) * sm; if (g > 1e-6f) out[i] += g * f.bp(wn[i]); }
            bands[b] = f; bg[b] = g;
        }
        for (int i = 0; i < n; ++i) { L[i] += out[i]; R[i] += out[i]; }
    }
};

// ---- modal: resonant modes at the envelope's peaks + a partial series (string → free bar), struck + stirred
struct ModalEng : Eng
{
    static constexpr int M = 24;
    float fr[M], frT[M], g[M] = {}, gT[M] = {}, pan[M], re[M] = {}, im[M] = {}, cr[M] = {}, ci[M] = {}, rad[M] = {};
    float t60 = 1.5f, strike = 0, stir = 0, stirT = 0; bool onset = false; Rand rnd; SVF exLp;
    ModalEng() { exLp.set(3000, 0.7f); for (int m = 0; m < M; ++m) { fr[m] = frT[m] = 100.0f * (m + 1); pan[m] = (m % 2 ? 1 : -1) * (0.2f + 0.6f * rnd.uni()); } }
    void reset() override { for (int m = 0; m < M; ++m) re[m] = im[m] = 0; }
    void setControl(const Control& c, float ch) override
    {
        float phz[10], pdb[10];
        const int np = envelopePeaks(c, 60, 12000, phz, pdb, 10);
        float mx = -300; for (int k = 0; k < np; ++k) mx = std::max(mx, pdb[k]);
        static const float bar[] = { 1.0f, 2.756f, 5.404f, 8.933f, 13.34f, 18.64f, 24.81f, 31.87f, 39.81f, 48.63f, 58.33f, 68.91f };
        const float base = clampf(c.f0 > 30 ? c.f0 : 110.0f, 40.0f, 1500.0f);
        for (int m = 0; m < M; ++m)
        {
            float hz, db;
            if (m < np) { hz = phz[m]; db = pdb[m] - mx; }
            else
            {
                const int k = m - np;
                const float harm = (float)(k + 1), inh = k < 12 ? bar[k] : bar[11] + (k - 11) * 10.7f;
                hz = base * (harm + (inh - harm) * ch);
                db = envAt(c, hz) - std::max(mx, envAt(c, base)) - 3.0f * k * (1 - ch * 0.5f);
            }
            frT[m] = clampf(hz, 30.0f, SR * 0.45f);
            gT[m] = dbToGain(std::max(-80.0f, db)) * (m < np ? 1.0f : 0.6f);
        }
        t60 = clampf(0.25f + 3.5f * c.voicing * (1 - c.flatness) + 4.0f * ch, 0.15f, 8.0f);
        if (c.onset) { onset = true; strike = dbToGain(c.loud + 12) * c.gate; }
        stirT = dbToGain(c.loud - 2) * c.gate * (0.15f + 0.6f * clampf(c.flatness * 2, 0.0f, 1.0f));
    }
    void render(float* L, float* R, int n) override
    {
        const float sm = 1 - std::exp(-1.0f / (0.02f * SR));
        float nrm[M];
        const int nm = count(M);
        for (int m = nm; m < M; ++m) { re[m] *= 0.5f; im[m] *= 0.5f; }
        for (int m = 0; m < M; ++m)
        {
            fr[m] += (frT[m] - fr[m]) * std::min(1.0f, sm * n);
            const float w = kTwoPi * fr[m] / SR, t = t60 / (1 + fr[m] / 2500.0f);
            rad[m] = std::exp(-6.9078f / (t * SR));
            cr[m] = rad[m] * std::cos(w); ci[m] = rad[m] * std::sin(w);
            nrm[m] = std::sqrt(std::max(1e-6f, 1 - rad[m] * rad[m]));
        }
        for (int i = 0; i < n; ++i)
        {
            stir += (stirT - stir) * sm;
            const float nz = exLp.lp(rnd.bi()) * stir * 0.5f;
            float imp = 0; if (onset) { imp = strike * 0.35f; onset = false; }
            float l = 0, r = 0;
            for (int m = 0; m < nm; ++m)
            {
                g[m] += (gT[m] - g[m]) * sm;
                const float x = (imp + nz * nrm[m]) * g[m];
                const float nr = re[m] * cr[m] - im[m] * ci[m] + x, ni = re[m] * ci[m] + im[m] * cr[m];
                re[m] = nr; im[m] = ni;
                l += ni * (1 - pan[m]); r += ni * (1 + pan[m]);
            }
            L[i] += l * 0.5f; R[i] += r * 0.5f;
        }
        for (int m = 0; m < M; ++m) if (!std::isfinite(re[m]) || !std::isfinite(im[m])) re[m] = im[m] = 0;
    }
};

// ---- fm: four operators, ratios from the strongest decoded harmonics, indices from brightness / noisiness
struct FMEng : Eng
{
    double ph[4] = {}; float ratio[4] = { 1, 1, 2, 3 }, ratioT[4] = { 1, 1, 2, 3 }, idx[4] = {}, idxT[4] = {}, f0 = 220, f0T = 220;
    float amp = 0, ampT = 0, fb = 0, fbT = 0, algo = 0, prev4 = 0, prev4b = 0, detune = 1.003f;
    void setControl(const Control& c, float ch) override
    {
        f0T = clampf(c.f0 > 30 ? c.f0 : f0T, 30.0f, 4000.0f);
        int best[3] = { 1, 2, 3 }; float bv[3] = { -1, -1, -1 };
        for (int k = 1; k < 16; ++k)
        {
            const float v = c.harm[k];
            if (v > bv[0]) { bv[2] = bv[1]; best[2] = best[1]; bv[1] = bv[0]; best[1] = best[0]; bv[0] = v; best[0] = k; }
            else if (v > bv[1]) { bv[2] = bv[1]; best[2] = best[1]; bv[1] = v; best[1] = k; }
            else if (v > bv[2]) { bv[2] = v; best[2] = k; }
        }
        ratioT[0] = 1; ratioT[1] = (best[0] + 1) * 0.5f; ratioT[2] = (float)(best[1] + 1); ratioT[3] = (best[2] + 1) * 0.5f;
        const float bright = clampf((c.centroid / std::max(60.0f, f0T)) / 8.0f, 0.0f, 1.0f);
        const float noisy = clampf(c.flatness * 3, 0.0f, 1.0f);
        const float carson = std::max(0.0f, (SR * 0.45f) / (2 * f0T * std::max(1.0f, ratioT[1])) - 1);
        idxT[1] = std::min(carson, 0.5f + 4.0f * bright);
        idxT[2] = std::min(carson, 0.3f + 3.0f * bright * (1 - ch * 0.5f));
        idxT[3] = std::min(carson, 0.2f + 2.5f * noisy + 2 * ch);
        fbT = 0.1f + 0.9f * ch * (0.4f + 0.6f * noisy);
        algo = ch;
        ampT = dbToGain(c.loud + 6) * c.gate;
    }
    void render(float* L, float* R, int n) override
    {
        const auto& S = SineTable::get();
        const float sm = 1 - std::exp(-1.0f / (0.01f * SR));
        for (int i = 0; i < n; ++i)
        {
            f0 += (f0T - f0) * sm; amp += (ampT - amp) * sm; fb += (fbT - fb) * sm;
            for (int k = 0; k < 4; ++k) { ratio[k] += (ratioT[k] - ratio[k]) * sm * 0.2f; idx[k] += (idxT[k] - idx[k]) * sm; }
            for (int k = 0; k < 4; ++k) { ph[k] += f0 * ratio[k] / SR; if (ph[k] >= 1) ph[k] -= std::floor(ph[k]); }
            const float o4 = S(ph[3] + fb * 0.5f * (prev4 + prev4b) * 0.25f);
            prev4b = prev4; prev4 = o4;
            const float o3 = S(ph[2] + idx[3] * o4 * (1 - algo) * 0.159f);
            const float o2 = S(ph[1] + idx[2] * o3 * 0.159f);
            const float c1 = S(ph[0] + idx[1] * o2 * 0.159f + idx[3] * o4 * algo * 0.159f);
            const float c2 = S(ph[2] * detune + idx[3] * o4 * 0.159f);
            const float y = (c1 * (1 - 0.4f * algo) + c2 * 0.4f * algo) * amp * 0.5f;
            L[i] += y * (1 - 0.15f * algo); R[i] += y * (1 + 0.15f * algo) * (1 - 0.3f * algo) + c2 * 0.3f * algo * amp * 0.5f;
        }
    }
};

// ---- pulsar (Roads): pulsarets at the two strongest formants, one per period; noisiness masks pulses
struct PulsarEng : Eng
{
    double ph = 0; float f0 = 110, f0T = 110, fmt[2] = { 600, 1400 }, fmtT[2] = { 600, 1400 }, duty = 0.5f, amp = 0, ampT = 0, mask = 0;
    bool on = true; Rand rnd;
    void setControl(const Control& c, float ch) override
    {
        f0T = clampf(c.f0 > 30 ? c.f0 : f0T, 8.0f, 1200.0f);
        float hz[2], db[2];
        const int np = envelopePeaks(c, 250, 8000, hz, db, 2);
        fmtT[0] = np > 0 ? hz[0] : 700; fmtT[1] = np > 1 ? hz[1] * (1 + 0.5f * ch) : 1500;
        for (auto& f : fmtT) f = clampf(f, f0T, SR * 0.4f);
        duty = clampf(0.9f - 0.75f * ch, 0.08f, 0.95f);
        mask = clampf(c.flatness * 2.5f, 0.0f, 0.85f);
        ampT = dbToGain(c.loud + 8) * c.gate;
    }
    void render(float* L, float* R, int n) override
    {
        const auto& S = SineTable::get();
        const float sm = 1 - std::exp(-1.0f / (0.01f * SR));
        for (int i = 0; i < n; ++i)
        {
            f0 += (f0T - f0) * sm; amp += (ampT - amp) * sm; for (int k = 0; k < 2; ++k) fmt[k] += (fmtT[k] - fmt[k]) * sm;
            ph += f0 / SR;
            if (ph >= 1) { ph -= 1; on = rnd.uni() >= mask; }
            float l = 0, r = 0;
            if (on && ph < duty)
            {
                const float u = (float)(ph / duty), w = 0.5f - 0.5f * std::cos(kTwoPi * u);
                const double t = ph / f0;
                l = w * S(t * fmt[0]); r = w * S(t * fmt[1]);
            }
            L[i] += (0.8f * l + 0.2f * r) * amp * 0.6f; R[i] += (0.2f * l + 0.8f * r) * amp * 0.6f;
        }
    }
};

// ---- swarm: partials as boids in log-frequency, drawn up the envelope's slope, kept apart, aligned
struct SwarmEng : Eng
{
    static constexpr int B = 24;
    float pos[B], vel[B] = {}, amp[B] = {}, ampT[B] = {}, pan[B]; double ph[B] = {}; Rand rnd; float level = 0, levelT = 0, lo, hi;
    SwarmEng() { lo = std::log2(60.0f); hi = std::log2(12000.0f); for (int b = 0; b < B; ++b) { pos[b] = lo + (hi - lo) * (b + 0.5f) / B; pan[b] = rnd.bi() * 0.8f; } }
    void setControl(const Control& c, float ch) override
    {
        levelT = dbToGain(c.loud + 6) * c.gate;
        float mx = -300; for (int i = 0; i < kMel; ++i) mx = std::max(mx, c.mel[i]);
        for (int b = 0; b < B; ++b)
        {
            const float hz = std::exp2(pos[b]);
            const float d = (envAt(c, std::exp2(pos[b] + 0.15f)) - envAt(c, std::exp2(pos[b] - 0.15f))) / 0.3f;
            float acc = 0.0025f * clampf(d, -30.0f, 30.0f);
            for (int o = 0; o < B; ++o)
            {
                if (o == b) continue;
                const float dx = pos[b] - pos[o];
                if (std::fabs(dx) < 0.18f) { acc += 0.004f * (dx > 0 ? 1 : -1) * (0.18f - std::fabs(dx)) / 0.18f; acc += 0.02f * (vel[o] - vel[b]) / B; }
            }
            acc += ch * 0.03f * rnd.bi();
            vel[b] = clampf((vel[b] + acc) * 0.9f, -0.2f, 0.2f);
            pos[b] = clampf(pos[b] + vel[b], lo, hi);
            ampT[b] = dbToGain((envAt(c, hz) - mx) * 0.8f) / B * 6;
        }
    }
    void render(float* L, float* R, int n) override
    {
        const auto& S = SineTable::get();
        const float sm = 1 - std::exp(-1.0f / (0.02f * SR));
        float hz[B]; for (int b = 0; b < B; ++b) hz[b] = std::exp2(pos[b]);
        const int nb = count(B);
        const float comp = std::sqrt((float)B / nb); // keep the level as partials drop out
        for (int i = 0; i < n; ++i)
        {
            level += (levelT - level) * sm;
            float l = 0, r = 0;
            for (int b = 0; b < nb; ++b)
            {
                amp[b] += (ampT[b] - amp[b]) * sm;
                ph[b] += hz[b] / SR; if (ph[b] >= 1) ph[b] -= 1;
                const float y = amp[b] * S(ph[b]);
                l += y * (1 - pan[b]); r += y * (1 + pan[b]);
            }
            L[i] += l * level * comp; R[i] += r * level * comp;
        }
    }
};

// ---- scanned (Verplank, Mathews & Shaw): a ring of masses pushed by the mel bands, read as a wavetable
struct ScannedEng : Eng
{
    static constexpr int K = kMel, TN = 1024;
    float x[K], v[K] = {}, force[K] = {}; float tbl[2][TN + 1] = {}; int cur = 0; float xf = 1; double ph = 0;
    float f0 = 220, f0T = 220, amp = 0, ampT = 0, k1 = 0.2f, k0 = 0.02f, damp = 0.05f, dc = 0;
    ScannedEng() { for (int i = 0; i < K; ++i) x[i] = 0.3f * std::sin(kTwoPi * i / K); }
    void setControl(const Control& c, float ch) override
    {
        f0T = clampf(c.f0 > 30 ? c.f0 : f0T, 30.0f, 3000.0f);
        ampT = dbToGain(c.loud + 6) * c.gate;
        float mx = -300; for (int i = 0; i < K; ++i) mx = std::max(mx, c.mel[i]);
        for (int i = 0; i < K; ++i) force[i] = dbToGain((c.mel[i] - mx) * 0.5f) * (i % 2 ? -1.0f : 1.0f);
        k1 = 0.35f - 0.27f * ch; k0 = 0.03f; damp = 0.08f - 0.06f * ch;
        for (int s = 0; s < 10; ++s)
        {
            float nx[K];
            for (int i = 0; i < K; ++i)
            {
                const float l = x[(i + K - 1) % K], r = x[(i + 1) % K];
                const float a = k1 * (l + r - 2 * x[i]) - k0 * x[i] - damp * v[i] + 0.02f * force[i];
                v[i] += a; nx[i] = x[i] + v[i];
            }
            for (int i = 0; i < K; ++i) x[i] = std::isfinite(nx[i]) ? clampf(nx[i], -4.0f, 4.0f) : 0.0f;
        }
        const int kmax = clampi((int)(0.45f * SR / std::max(f0T, 1.0f)), 1, K / 2);
        float ca[K / 2 + 1] = {}, cb[K / 2 + 1] = {};
        for (int k = 1; k <= kmax; ++k)
            for (int i = 0; i < K; ++i) { const float w = kTwoPi * k * i / K; ca[k] += x[i] * std::cos(w); cb[k] += x[i] * std::sin(w); }
        float* t = tbl[1 - cur];
        const auto& S = SineTable::get();
        float pk = 1e-6f;
        for (int j = 0; j < TN; ++j)
        {
            float y = 0;
            for (int k = 1; k <= kmax; ++k) { const double p = (double)k * j / TN; y += ca[k] * S(p + 0.25) + cb[k] * S(p); }
            t[j] = y; pk = std::max(pk, std::fabs(y));
        }
        for (int j = 0; j < TN; ++j) t[j] /= pk;
        t[TN] = t[0];
        cur = 1 - cur; xf = 0;
    }
    float read(const float* t, double p) const { const double q = p * TN; const int i = (int)q; const float f = (float)(q - i); return t[i] + (t[i + 1] - t[i]) * f; }
    void render(float* L, float* R, int n) override
    {
        const float sm = 1 - std::exp(-1.0f / (0.01f * SR)), xs = 1.0f / (0.01f * SR);
        for (int i = 0; i < n; ++i)
        {
            f0 += (f0T - f0) * sm; amp += (ampT - amp) * sm; xf = std::min(1.0f, xf + xs);
            ph += f0 / SR; if (ph >= 1) ph -= 1;
            const float y = read(tbl[cur], ph) * xf + read(tbl[1 - cur], ph) * (1 - xf);
            dc += 0.001f * (y - dc);
            const float o = (y - dc) * amp * 0.45f;
            L[i] += o; R[i] += o;
        }
    }
};

// ---- bowed string (McIntyre, Schumacher & Woodhouse; Smith): two waveguides, a bow table, three body modes
// ---- shortwave (Synths.h ExternalEngine): the receiver as a layer; in match mode its voices are tuned live so
// their spectra add up to what the network decodes. character = how much it follows the decoded loudness
struct ShortwaveEng : Eng
{
    const float* srcL = nullptr; const float* srcR = nullptr; int srcN = 0, base = 0; float g = 0, gT = 0;
    void setSource(const float* L, const float* R, int n) { srcL = L; srcR = R ? R : L; srcN = srcL ? n : 0; base = 0; }
    void setControl(const Control& c, float ch) override
    {
        const float follow = clampf(ch, 0.0f, 1.0f);
        gT = ((1 - follow) + follow * std::min(2.0f, dbToGain(std::max(c.loud, -60.0f) + 20))) * c.gate;
    }
    void render(float* L, float* R, int n) override
    {
        const float sm = 1 - std::exp(-1.0f / (0.02f * SR));
        for (int i = 0; i < n; ++i)
        {
            g += (gT - g) * sm;
            const int k = base + i;
            if (k < srcN) { L[i] += g * srcL[k]; R[i] += g * srcR[k]; }
        }
        base += n;
    }
};

struct BowedEng : Eng
{
    struct DL { float b[2300] = {}; int w = 0; float len = 100;
        float read() const { const float p = (float)w - len; float fp = std::floor(p); const float f = p - fp; int i = (int)fp; const int N = 2300; i = ((i % N) + N) % N; return b[i] * (1 - f) + b[(i + 1) % N] * f; }
        void write(float x) { b[w] = x; w = (w + 1) % 2300; } };
    static constexpr float kMaxBow = 0.2f;
    DL neck, bridge; float lp = 0, f0 = 220, f0T = 220, vel = 0, velT = 0, gain = 1, gainT = 1, slope = 3, beta = 0.13f, dc = 0;
    SVF body[3]; float bodyG[3] = { 1.0f, 0.7f, 0.45f };
    BowedEng() { const float bf[3] = { 280, 460, 1100 }; for (int k = 0; k < 3; ++k) body[k].set(bf[k], 2.5f); }
    void reset() override { std::memset(neck.b, 0, sizeof(neck.b)); std::memset(bridge.b, 0, sizeof(bridge.b)); lp = 0; }
    void setControl(const Control& c, float ch) override
    {
        f0T = clampf(c.f0 > 30 ? c.f0 : f0T, 40.0f, 2000.0f);
        // (desktop 1.3) the bow's speed follows the loudness only up to what keeps the string in Helmholtz motion on
        // its fundamental (a faster bow breaks into the octave or the twelfth); louder than that is output gain
        const float drive = clampf(dbToGain(c.loud + 14) * c.gate, 0.0f, 0.95f) * (c.voicing > 0.2f || c.loud > -40 ? 1.0f : 0.3f);
        velT = std::min(drive, kMaxBow); gainT = velT > 1e-6f ? drive / velT : 1.0f;
        slope = 5.0f - 3.0f * clampf(c.flatness * 2 + ch * 0.5f, 0.0f, 1.0f);
        beta = 0.08f + 0.12f * (0.5f + 0.5f * std::tanh(c.z2));
    }
    static float bowTable(float x, float slope) { float s = std::fabs((x + 0.001f) * slope) + 0.75f; s = 1.0f / (s * s * s * s); return std::min(1.0f, s); }
    void render(float* L, float* R, int n) override
    {
        const float sm = 1 - std::exp(-1.0f / (0.02f * SR));
        for (int i = 0; i < n; ++i)
        {
            f0 += (f0T - f0) * sm; vel += (velT - vel) * sm; gain += (gainT - gain) * sm;
            const float la = clampf(0.75f - 0.22f * std::log2(std::max(1.0f, f0 / 220.0f)), 0.12f, 0.75f);
            const float total = std::max(6.0f, SR / f0 - la / (1 - la) + 0.1f);
            bridge.len = std::max(2.0f, total * beta); neck.len = std::max(2.0f, total - bridge.len);
            const float nutRefl = -neck.read();
            lp = la * lp + (1 - la) * bridge.read();
            const float bridgeRefl = -lp * 0.995f;
            const float stringVel = bridgeRefl + nutRefl;
            const float dv = vel * 0.5f - stringVel;
            const float newVel = dv * bowTable(dv, slope);
            neck.write(bridgeRefl + newVel);
            bridge.write(nutRefl + newVel);
            float y = 0; const float x = bridge.read();
            for (int k = 0; k < 3; ++k) y += bodyG[k] * body[k].bp(x);
            y += 0.3f * x;
            dc += 0.0005f * (y - dc); y -= dc;
            if (!std::isfinite(y)) { y = 0; reset(); }
            L[i] += y * 0.8f * gain; R[i] += y * 0.8f * gain;
        }
    }
};
// ---- ear tones: Oneirophone's difference tones as a layer (from the desktop's EarToneEngine, 1.3 fallback):
// pairs of sine primaries high up (1.6-3.4 kHz) whose difference (f2 - f1, and one cubic 2f1 - f2) is what the
// EAR hears: the network's pitch, or the input's tracked pitch at an interval, plus the two strongest envelope
// peaks under 1.2 kHz (or a fifth and an octave: "+ harmonies"). No confident input pitch: the network's stands in.
struct EarEng : Eng
{
    static constexpr int T = 3;
    uint32_t ph[T][2] = {}; float f[T][2] = {}, ft[T][2] = {}, a[T] = {}, at[T] = {}; float glideMs = 30;
    void reset() override { for (int t = 0; t < T; ++t) { a[t] = 0; ph[t][0] = ph[t][1] = 0; } }
    void setControl(const Control& c, float ch) override
    {
        const bool track = c.earMode >= 1;
        const float base = (track && c.earF0 > 0 ? c.earF0 : c.f0) * (track ? earIntervalRatio(c.earInterval) : 1.0f);
        glideMs = track ? std::max(2.0f, c.earGlideMs) : 30.0f;
        float targets[T] = { base, c.f0 * 2, c.f0 * 3 };
        float best[2] = { -200, -200 };
        for (int i = 0; i < 48; ++i)
        {
            const float hz = 150.0f * std::pow(8.0f, i / 47.0f), d = envAt(c, hz);
            if (d > best[0]) { best[1] = best[0]; targets[2] = targets[1]; best[0] = d; targets[1] = hz; }
            else if (d > best[1] && std::fabs(hz - targets[1]) > 120) { best[1] = d; targets[2] = hz; }
        }
        if (c.earMode == 2) { targets[1] = base * 1.5f; targets[2] = base * 2.0f; }
        const float region = 1600 + 1800 * ch;
        const float amp = dbToGain(std::max(c.loud, -40.0f) + 3) * c.gate * 0.5f;
        for (int t = 0; t < T; ++t)
        {
            const float tg = clampf(targets[t], 40.0f, 1200.0f);
            if (t == 1) { ft[t][0] = region * 1.1f; ft[t][1] = 2 * ft[t][0] - tg; }   // cubic: 2f1 - f2
            else { ft[t][0] = region * (1 + 0.13f * t); ft[t][1] = ft[t][0] + tg; } // quadratic: f2 - f1
            at[t] = amp * (t == 0 ? 1.0f : 0.6f) * (t > 0 && q < 0.6f ? 0.0f : 1.0f);  // under CPU pressure: one pair
        }
    }
    float differenceTone() const { return f[0][1] - f[0][0]; }
    void render(float* L, float* R, int n) override
    {
        const auto& sn = SineTable::get();
        const float sm = 1 - std::exp(-1.0f / (glideMs * 0.001f * SR));
        const double toPh = 4294967296.0 / SR;
        for (int i = 0; i < n; ++i)
        {
            float l = 0, r = 0;
            for (int t = 0; t < T; ++t)
            {
                a[t] += (at[t] - a[t]) * sm;
                if (a[t] < 1e-6f && at[t] <= 0) continue;
                f[t][0] += (ft[t][0] - f[t][0]) * sm; f[t][1] += (ft[t][1] - f[t][1]) * sm;
                ph[t][0] += (uint32_t)(int64_t)(f[t][0] * toPh); ph[t][1] += (uint32_t)(int64_t)(f[t][1] * toPh);
                const float s1 = sn.at(ph[t][0]), s2 = sn.at(ph[t][1]);
                l += a[t] * (s1 + 0.9f * s2) * 0.5f; r += a[t] * (0.9f * s1 + s2) * 0.5f;
            }
            L[i] += l; R[i] += r;
        }
    }
};
} // namespace ns

using namespace ns;

namespace
{
enum P
{
    P_LEARN = 0, P_RATE, P_ENGA, P_ENGB, P_LAYERB, P_MORPH, P_CHARA, P_CHARB, P_FOLLOW, P_WANDER, P_DREAM, P_TEMP,
    P_GLIDE, P_ROUTE, P_ROUTESPD, P_TRANSPOSE, P_QUANT, P_BRIGHT, P_DENSITY, P_WIDTH, P_REVERB, P_SIZE, P_GAIN,
    P_AUTOGAIN, P_MATCH, P_MIX, P_CEILING, P_SOFT, P_GATE,
    P_NCONV, P_NCSIZE, P_NCFREEZE, // the neural convolution reverb (1.2)
    // scenes (after the original's Scenes.h): run on the audio thread, so they move with the screen closed
    P_SMORPHON, P_SMORPH, P_SA, P_SB, P_TLON, P_TLBEATS, P_TLCUT, P_SGLIDE,
    // words (1.2's patch notes / story): how much they steer, whole text or read along, reading speed
    P_WORDS, P_READ, P_WPS,
    // the radio (1.2): listen to, its level, heard dry; the shortwave engine's match options; the weather mapping
    P_RDIN, P_RDLEVEL, P_RDDRY, P_SWVOICES, P_SWTARGET, P_SWFOLLOW, P_SWJUMP, P_WXON, P_WXAHEAD, P_WXLAPSE, P_WX1AMT,
    // (2026-12) appended, so earlier indices never move: radios use (LSB/USB, AM, both); the ear tones' input tracking
    P_SWDEMOD = P_WX1AMT + 8, P_ETTRACK, P_ETINT, P_ETGLIDE, P_ETCONF, P_ETHOLD,
    P_COUNT
};
const ParamSpec kSpecs[P_COUNT] = {
    { "learn", 0, 1, 1, BOOL, "", "learn" },
    { "rate", 0, 1, 0.5f, LIN, "", "learning rate" },
    { "enga", 0, 8, 0, INT, "", "layer a" },
    { "engb", 0, 8, 1, INT, "", "layer b" },
    { "layerb", 0, 1, 0, BOOL, "", "layer b on" },
    { "morph", 0, 1, 0.5f, LIN, "", "morph a ↔ b" },
    { "chara", 0, 1, 0.3f, LIN, "", "character a" },
    { "charb", 0, 1, 0.3f, LIN, "", "character b" },
    { "follow", 0, 1, 0.3f, LIN, "", "follow input" },
    { "wander", 0, 1, 0.25f, LIN, "", "wander" },
    { "dream", 0, 1, 0, BOOL, "", "dream" },
    { "temp", 0.1f, 3.0f, 1.0f, EXP, "", "temperature" },
    { "glide", 10, 3000, 300, EXP, "ms", "glide" },
    { "route", 0, 1, 0, BOOL, "", "fly route" },
    { "routespd", 0.2f, 10, 2, EXP, "s", "route step" },
    { "transpose", -24, 24, 0, LIN, "st", "transpose" },
    { "quantize", 0, 10, 0, INT, "", "pitch scale" },
    { "bright", -1, 1, 0, LIN, "", "brightness" },
    { "density", 0, 1, 0.3f, LIN, "", "strikes" },
    { "width", 0, 1, 0.6f, LIN, "", "width" },
    { "reverb", 0, 1, 0.25f, LIN, "", "nebula" },
    { "size", 0, 1, 0.6f, LIN, "", "nebula size" },
    { "gain", -24, 24, 0, LIN, "dB", "output gain" },
    { "autogain", 0, 1, 0, BOOL, "", "auto gain" },
    { "match", 0, 1, 1, BOOL, "", "match engine levels" },
    { "mix", 0, 1, 1, LIN, "", "dry / wet" },
    { "ceiling", -12, 0, -1, LIN, "dB", "ceiling (moved to the master)" },
    { "soft", 0, 1, 0, BOOL, "", "soft clip" },
    { "gate", -80, -20, -52, LIN, "dB", "learn gate" },
    { "nconv", 0, 1, 0.25f, LIN, "", "neural reverb" },
    { "ncsize", 0.2f, 4, 1.2f, EXP, "s", "neural decay" },
    { "ncfreeze", 0, 1, 0, BOOL, "", "freeze the ir" },
    { "smorphon", 0, 1, 0, BOOL, "", "morph a / b" },
    { "smorph", 0, 1, 0, LIN, "", "scene morph" },
    { "scenea", 0, 7, 0, INT, "", "scene a" },
    { "sceneb", 0, 7, 1, INT, "", "scene b" },
    { "timeline", 0, 1, 0, BOOL, "", "timeline" },
    { "tlbeats", 0, 4, 2, INT, "", "beats per scene" },
    { "tlcut", 0, 1, 0, BOOL, "", "hard cuts" },
    { "sglide", 0, 10, 2, LIN, "s", "recall glide" },
    { "words", 0, 1, 0.5f, LIN, "", "words steer" },
    { "read", 0, 1, 1, INT, "", "read" },
    { "wps", 0.5f, 6, 2, EXP, "w/s", "reading speed" },
    { "rdin", 0, 4, 0, INT, "", "listen to" },
    { "rdlevel", -24, 24, 0, LIN, "dB", "radio level" },
    { "rddry", 0, 1, 0, LIN, "", "radio, dry" },
    { "swvoices", 0, 3, 0, INT, "", "shortwave voices" },
    { "swtarget", 0, 1, 0.5f, LIN, "", "match the input / the network" },
    { "swfollow", 0, 1, 0.5f, LIN, "", "match speed" },
    { "swjump", 0, 1, 0.3f, LIN, "", "match pickiness" },
    { "wxon", 0, 1, 0, BOOL, "", "weather mapping" },
    { "wxahead", 0, 168, 0, LIN, "h", "forecast look-ahead" },
    { "wxlapse", 0, 48, 0, LIN, "h/min", "forecast time-lapse" },
    { "wx1amt", -1, 1, 0.5f, LIN, "", "weather 1 depth" },
    { "wx2amt", -1, 1, 0.5f, LIN, "", "weather 2 depth" },
    { "wx3amt", -1, 1, 0.5f, LIN, "", "weather 3 depth" },
    { "wx4amt", -1, 1, 0.5f, LIN, "", "weather 4 depth" },
    { "wx5amt", -1, 1, 0.5f, LIN, "", "weather 5 depth" },
    { "wx6amt", -1, 1, 0.5f, LIN, "", "weather 6 depth" },
    { "wx7amt", -1, 1, 0.5f, LIN, "", "weather 7 depth" },
    { "wx8amt", -1, 1, 0.5f, LIN, "", "weather 8 depth" },
    { "swdemod", 0, 2, 0, INT, "", "radios use" },
    { "ettrack", 0, 2, 1, INT, "", "ear tones track" },
    { "etint", 0, 6, 0, INT, "", "ear interval" },
    { "etglide", 2, 1000, 40, EXP, "ms", "ear glide" },
    { "etconf", 0.05f, 0.95f, 0.35f, LIN, "", "ear confidence" },
    { "ethold", 0, 1, 1, BOOL, "", "ear hold" },
};

/** mono SPSC ring: audio thread writes the input, the brain thread reads it */
struct MonoRing
{
    static constexpr int N = 1 << 15;
    float b[N];
    std::atomic<uint32_t> w { 0 }, r { 0 };
    void push(const float* x, int n)
    {
        uint32_t wp = w.load(std::memory_order_relaxed);
        const uint32_t rp = r.load(std::memory_order_acquire);
        if ((int)(wp - rp) + n > N) return; // brain behind: drop
        for (int i = 0; i < n; ++i) b[(wp + i) & (N - 1)] = x[i];
        w.store(wp + n, std::memory_order_release);
    }
    int pop(float* x, int n)
    {
        const uint32_t rp = r.load(std::memory_order_relaxed), wp = w.load(std::memory_order_acquire);
        const int m = std::min(n, (int)(wp - rp));
        for (int i = 0; i < m; ++i) x[i] = b[(rp + i) & (N - 1)];
        r.store(rp + m, std::memory_order_release);
        return m;
    }
    int fill() const { return (int)(w.load() - r.load()); }
};
}

class Neuro : public Module
{
public:
    ~Neuro() override { quit.store(true); if (brain.joinable()) brain.join(); }
    int id() const override { return M_NEURO; }
    const char* name() const override { return "neurosonde"; }
    const ParamSpec* specs(int& count) const override { count = P_COUNT; return kSpecs; }
    bool takesInput() const override { return true; }

    // switched on: page in the map, the engines, the neural reverb's spectra and the nebula here (UI thread), not in
    // the first audio block
    void warm() override
    {
        touch(this, sizeof(*this));
        for (auto& b : nconv.H) for (auto& s : b) touch(s.data(), s.size() * sizeof(float));
        touch(nconv.X.data(), nconv.X.size() * sizeof(float));
        for (auto& d : verb.d) touch(d.buf.data(), d.buf.size() * sizeof(float));
        touch(verb.pre.buf.data(), verb.pre.buf.size() * sizeof(float));
        touch(&SineTable::get(), sizeof(SineTable));
    }

    void prepare() override
    {
        eng[0] = &harm; eng[1] = &modal; eng[2] = &fm; eng[3] = &pulsar; eng[4] = &swarm; eng[5] = &scanned; eng[6] = &bowed; eng[7] = &shortwave; eng[8] = &ear;
        NeuroRadio::get().start();
        SineTable::get(); // built here, not in the first audio block (4097 sin() calls: a dropout on the tablet)
        seed();
        scenesLoad();
        for (auto& o : wOff) o.store(0);
        nconv.init();
        wordsLoad();
        verb.init();
        analysisInit();
        brain = std::thread([this] { threadBackground(); brainLoop(); });
    }

    void reset() override
    {
        for (auto* e : eng) e->reset();
        verb.clear();
        woke = false;
        wakeG = 0;
    }

    // ------------------------------------------------------------------------------------------- the map
    // a playable map before anything is learned: x = brightness (spectral tilt), y = noisiness (top = tonal)
    void seed()
    {
        for (int r = 0; r < G; ++r)
            for (int c = 0; c < G; ++c)
            {
                Frame& f = nodes[r * G + c];
                const float bx = (float)c / (G - 1), ny = (float)r / (G - 1);
                const float tilt = lerp(-18.0f, -3.0f, bx);
                for (int i = 0; i < kMel; ++i)
                {
                    const float oct = std::log2(melCenter(i) / 200.0f);
                    f.mel[i] = -22.0f + tilt * std::max(0.0f, oct) + 4.0f * std::sin(i * 0.9f + c * 0.7f + r * 0.4f);
                }
                float sum = 0;
                for (int k = 0; k < kHarm; ++k) { f.harm[k] = std::pow((float)(k + 1), -lerp(2.2f, 0.7f, bx)) * (1.0f + 0.4f * std::sin(k * (1.3f + r * 0.2f))); f.harm[k] = std::max(0.0f, f.harm[k]); sum += f.harm[k]; }
                for (int k = 0; k < kHarm; ++k) f.harm[k] /= sum;
                for (int b = 0; b < kNoise; ++b) f.noise[b] = -48.0f + 20.0f * ny + tilt * 0.3f * b / kNoise * 4;
                // pitches over the map: a pentatonic lattice from A1 up, so wandering stays musical
                static const int penta[5] = { 0, 3, 5, 7, 10 };
                const int step = c + (G - 1 - r) / 2;
                f.lf0 = std::log2(55.0f) + (12.0f * (step / 5) + penta[step % 5]) / 12.0f;
                f.voicing = 1.0f - ny * 0.85f;
                f.loud = -16.0f;
                f.lcent = std::log2(400.0f + 3000.0f * bx);
                f.flat = 0.03f + 0.5f * ny;
                f.flux = 0.1f + 0.3f * ny;
                hits[r * G + c] = 0;
            }
        std::memset(trans, 0, sizeof(trans));
        frames.store(0);
    }

    // ------------------------------------------------------------------------------------------- analysis (brain thread)
    static constexpr int W = 1024;
    float win[W], melW[kMel][W / 2 + 1];
    int melLo[kMel], melHi[kMel];
    RealFFT fft;
    float prevMag[W / 2 + 1] = {};
    float fluxAvg = 0;

    void analysisInit()
    {
        fft.init(W);
        for (int i = 0; i < W; ++i) win[i] = 0.5f - 0.5f * std::cos(kTwoPi * i / W);
        const float lo = hzToMel(30.0f), hi = hzToMel(16000.0f);
        for (int b = 0; b < kMel; ++b)
        {
            const float f0 = melToHz(lo + (hi - lo) * b / (kMel + 1)), f1 = melToHz(lo + (hi - lo) * (b + 1) / (kMel + 1)), f2 = melToHz(lo + (hi - lo) * (b + 2) / (kMel + 1));
            melLo[b] = W / 2; melHi[b] = 0;
            for (int k = 0; k <= W / 2; ++k)
            {
                const float f = k * SR / W;
                float w = 0;
                if (f > f0 && f < f1) w = (f - f0) / (f1 - f0);
                else if (f >= f1 && f < f2) w = (f2 - f) / (f2 - f1);
                melW[b][k] = w;
                if (w > 0) { melLo[b] = std::min(melLo[b], k); melHi[b] = std::max(melHi[b], k); }
            }
            if (melHi[b] < melLo[b]) { melLo[b] = melHi[b] = (int)(f1 * W / SR); melW[b][melLo[b]] = 1; }
        }
    }

    // YIN on the window decimated by 2 (22.05 kHz), 60..1000 Hz; returns f0 (0 = none) and the voicing
    float yin(const float* x, float& voicing)
    {
        constexpr int N2 = W / 2, maxLag = 368, minLag = 22;
        float d[maxLag + 1];
        float xd[N2];
        for (int i = 0; i < N2; ++i) xd[i] = 0.5f * (x[2 * i] + x[2 * i + 1]);
        const int len = N2 - maxLag;
        d[0] = 0;
        for (int tau = 1; tau <= maxLag; ++tau)
        {
            float s = 0;
            for (int j = 0; j < len; ++j) { const float e = xd[j] - xd[j + tau]; s += e * e; }
            d[tau] = s;
        }
        float run = 0;
        int best = -1;
        float bestV = 1;
        for (int tau = 1; tau <= maxLag; ++tau)
        {
            run += d[tau];
            const float cm = run > 0 ? d[tau] * tau / run : 1;
            d[tau] = cm;
        }
        for (int tau = minLag; tau < maxLag; ++tau)
            if (d[tau] < 0.2f && d[tau] < d[tau - 1] && d[tau] <= d[tau + 1]) { best = tau; bestV = d[tau]; break; }
        if (best < 0) { for (int tau = minLag; tau <= maxLag; ++tau) if (d[tau] < bestV) { bestV = d[tau]; best = tau; } }
        voicing = clampf(1.0f - bestV, 0.0f, 1.0f);
        if (best <= minLag || best >= maxLag) { voicing *= 0.5f; return 0; }
        const float a = d[best - 1], b = d[best], c = d[best + 1], den = a - 2 * b + c;
        const float off = std::fabs(den) > 1e-9f ? clampf(0.5f * (a - c) / den, -0.5f, 0.5f) : 0;
        return (SR * 0.5f) / (best + off);
    }

    bool analyse(const float* x, Frame& f, bool& onset)
    {
        float buf[W], spec[W + 2], mag[W / 2 + 1];
        double e = 0;
        for (int i = 0; i < W; ++i) { buf[i] = x[i] * win[i]; e += x[i] * x[i]; }
        f.loud = 10.0f * std::log10((float)(e / W) + 1e-12f) + 3.0f;
        fft.forward(buf, spec);
        const float norm = 2.0f / (W * 0.5f);
        double sm = 0, sf = 0, slog = 0;
        int nb = 0;
        for (int k = 0; k <= W / 2; ++k)
        {
            const float re = spec[2 * k] * norm, im = spec[2 * k + 1] * norm;
            mag[k] = std::sqrt(re * re + im * im);
            if (k >= 2 && k <= 400) { const float pw = mag[k] * mag[k] + 1e-12f; sm += pw; slog += std::log(pw); ++nb; }
            sf += mag[k] * (k * SR / W);
        }
        double msum = 0; for (int k = 1; k <= W / 2; ++k) msum += mag[k];
        f.lcent = std::log2(std::max(50.0f, (float)(sf / std::max(1e-9, msum))));
        f.flat = clampf((float)(std::exp(slog / nb) / (sm / nb)), 0.0f, 1.0f);
        for (int b = 0; b < kMel; ++b)
        {
            double s = 0;
            for (int k = melLo[b]; k <= melHi[b]; ++k) s += melW[b][k] * mag[k] * mag[k];
            f.mel[b] = 10.0f * std::log10((float)s + 1e-12f);
        }
        float flux = 0;
        for (int k = 1; k <= W / 2; ++k) { const float d = mag[k] - prevMag[k]; if (d > 0) flux += d; prevMag[k] = mag[k]; }
        flux /= (float)(msum + 1e-6);
        f.flux = clampf(flux, 0, 1);
        onset = flux > fluxAvg * 1.8f + 0.04f && f.loud > -45.0f;
        fluxAvg += (flux - fluxAvg) * 0.05f;
        float voicing = 0;
        const float f0 = yin(x, voicing);
        f.voicing = voicing;
        f.lf0 = f0 > 0 ? std::log2(f0) : -1.0f;
        // harmonic distribution at k·f0 (DDSP target), noise bands from the rest
        float sum = 0;
        const float useF0 = f0 > 0 ? f0 : 110.0f;
        for (int h = 0; h < kHarm; ++h)
        {
            const float bin = useF0 * (h + 1) * W / SR;
            const int k = (int)bin;
            float a = 0;
            if (k + 1 <= W / 2) a = std::max(mag[k], mag[k + 1]);
            f.harm[h] = a * a;
            sum += f.harm[h];
        }
        for (int h = 0; h < kHarm; ++h) f.harm[h] = sum > 0 ? f.harm[h] / sum : (h == 0 ? 1.0f : 0.0f);
        for (int b = 0; b < kNoise; ++b)
        {
            const int k0 = std::max(1, (int)(noiseBandEdge(b) * W / SR)), k1 = std::min(W / 2, std::max(k0 + 1, (int)(noiseBandEdge(b + 1) * W / SR)));
            double s = 0;
            for (int k = k0; k < k1; ++k) s += mag[k] * mag[k];
            f.noise[b] = 10.0f * std::log10((float)(s / (k1 - k0)) + 1e-14f);
        }
        return true;
    }

    // distance between two frames in the map's feature space (spectral shape, brightness, noisiness, pitch)
    static float dist(const Frame& a, const Frame& b)
    {
        float d = 0;
        float ma = 0, mb = 0;
        for (int i = 0; i < kMel; ++i) { ma += a.mel[i]; mb += b.mel[i]; }
        ma /= kMel; mb /= kMel;
        for (int i = 0; i < kMel; ++i) { const float e = ((a.mel[i] - ma) - (b.mel[i] - mb)) / 12.0f; d += e * e; }
        float e = (a.lcent - b.lcent) * 1.5f; d += e * e;
        e = (a.flat - b.flat) * 4.0f; d += e * e;
        const float va = std::min(a.voicing, b.voicing);
        if (a.lf0 > 0 && b.lf0 > 0) { e = (a.lf0 - b.lf0) * 1.2f * va; d += e * e; }
        e = (a.loud - b.loud) / 30.0f; d += e * e;
        return d;
    }

    int bmu(const Frame& f, float& qe, float& sx, float& sy)
    {
        int best = 0;
        float bd = 1e30f;
        float dd[NN];
        for (int n = 0; n < NN; ++n) { dd[n] = dist(nodes[n], f); if (dd[n] < bd) { bd = dd[n]; best = n; } }
        qe = std::sqrt(bd);
        // soft position: a softmin over the nodes around the best one
        const int br = best / G, bc = best % G;
        float wsum = 0, ax = 0, ay = 0;
        for (int r = std::max(0, br - 1); r <= std::min(G - 1, br + 1); ++r)
            for (int c = std::max(0, bc - 1); c <= std::min(G - 1, bc + 1); ++c)
            {
                const float w = std::exp(-(dd[r * G + c] - bd) * 2.0f);
                wsum += w; ax += w * c; ay += w * r;
            }
        sx = (ax / wsum) / (G - 1);
        sy = (ay / wsum) / (G - 1);
        return best;
    }

    void train(const Frame& f, int best)
    {
        const long n = frames.load();
        const float rate = p(P_RATE);
        const float lr = std::max(0.01f + 0.04f * rate, (0.08f + 0.4f * rate) * std::exp(-n / 3000.0f));
        const float sigma = std::max(0.7f, 3.5f * std::exp(-n / 2500.0f));
        const int br = best / G, bc = best % G;
        const int reach = (int)std::ceil(sigma * 2.5f);
        for (int r = std::max(0, br - reach); r <= std::min(G - 1, br + reach); ++r)
            for (int c = std::max(0, bc - reach); c <= std::min(G - 1, bc + reach); ++c)
            {
                const float d2 = (float)((r - br) * (r - br) + (c - bc) * (c - bc));
                const float h = lr * std::exp(-d2 / (2 * sigma * sigma));
                if (h < 1e-4f) continue;
                Frame& w = nodes[r * G + c];
                for (int i = 0; i < kMel; ++i) w.mel[i] += h * (f.mel[i] - w.mel[i]);
                for (int i = 0; i < kHarm; ++i) w.harm[i] += h * (f.harm[i] - w.harm[i]);
                for (int i = 0; i < kNoise; ++i) w.noise[i] += h * (f.noise[i] - w.noise[i]);
                if (f.lf0 > 0) w.lf0 += h * f.voicing * (f.lf0 - w.lf0);
                w.voicing += h * (f.voicing - w.voicing);
                w.loud += h * (f.loud - w.loud);
                w.lcent += h * (f.lcent - w.lcent);
                w.flat += h * (f.flat - w.flat);
                w.flux += h * (f.flux - w.flux);
            }
        setState(17, sigma);
    }

    void brainLoop()
    {
        float ring[W] = {};
        float hopBuf[HOP];
        int sincePitch = 0;
        int lastBmu = -1;
        while (!quit.load())
        {
            if (forgetReq.exchange(false)) { seed(); lastBmu = -1; }
            if (scenesDirty.exchange(false)) scenesSave();
            nconvTick();
            { const auto tn = std::chrono::steady_clock::now(); if (std::chrono::duration<double>(tn - lastWordsTick).count() > 0.02) { lastWordsTick = tn; wordsTick(); } }
            const int ms = memReq.exchange(-1);
            if (ms >= 0) memory(ms & 7, ms >= 8);
            if (in.fill() < HOP) { std::this_thread::sleep_for(std::chrono::milliseconds(4)); continue; }
            in.pop(hopBuf, HOP);
            std::memmove(ring, ring + HOP, sizeof(float) * (W - HOP));
            std::memcpy(ring + W - HOP, hopBuf, sizeof(float) * HOP);
            Frame f;
            bool onset = false;
            analyse(ring, f, onset);
            (void)sincePitch;
            {   // (desktop 1.3) a frame with a non-finite value is never learned: one used to poison the map for good
                bool ok = true; const float* d = f.data();
                for (int i = 0; i < Frame::kSize; ++i) if (!std::isfinite(d[i])) { ok = false; break; }
                if (!ok) { recoveries.fetch_add(1); std::memset(prevMag, 0, sizeof(prevMag)); fluxAvg = 0; continue; }
            }
            // the input's own pitch, for the ear tones (heard only when it is above the gate)
            if (f.loud > p(P_GATE) && f.lf0 > 0) { inF0.store(std::exp2(f.lf0)); inVoice.store(f.voicing); }
            else { inF0.store(0); inVoice.store(0); }
            setState(6, f.loud);
            const bool loudEnough = f.loud > p(P_GATE);
            setState(16, loudEnough ? 1.0f : 0.0f);
            if (!loudEnough) { inPresent.store(std::max(0.0f, inPresent.load() - 0.02f)); continue; }
            inPresent.store(std::min(1.0f, inPresent.load() + 0.05f));
            float qe, sx, sy;
            const int b = bmu(f, qe, sx, sy);
            inX.store(sx); inY.store(sy); inNode.store(b);
            if (onset) inOnset.store(true);
            setState(4, qe);
            for (int n = 0; n < NN; ++n) hits[n] *= 0.9995f;
            hits[b] += 1.0f;
            if (lastBmu >= 0 && lastBmu != b) trans[lastBmu][b] += 1.0f;
            lastBmu = b;
            if (p(P_LEARN) > 0.5f)
            {
                train(f, b);
                frames.store(frames.load() + 1);
                setState(5, (float)frames.load());
            }
        }
    }

    // memories: 4 slots in /sdcard/Tafel/Neuro (nodes + hits + transitions)
    void memory(int slot, bool load)
    {
        char path[128];
        std::snprintf(path, sizeof(path), "/sdcard/Tafel/Neuro/memory%d.bin", slot + 1);
        mkdir("/sdcard/Tafel/Neuro", 0777);
        FILE* fp = std::fopen(path, load ? "rb" : "wb");
        if (!fp) { setState(30, -1); return; }
        bool ok;
        if (load)
        {
            static Frame tmp[NN];
            ok = std::fread(tmp, sizeof(tmp), 1, fp) == 1;
            // a damaged (or non-finite) memory is refused rather than loaded into the map
            if (ok) for (int k = 0; k < NN && ok; ++k) { const float* d = tmp[k].data(); for (int i = 0; i < Frame::kSize; ++i) if (!std::isfinite(d[i])) { ok = false; break; } }
            if (ok)
            {
                std::memcpy(nodes, tmp, sizeof(tmp));
                if (std::fread(hits, sizeof(hits), 1, fp) != 1) std::memset(hits, 0, sizeof(hits));
                if (std::fread(trans, sizeof(trans), 1, fp) != 1) std::memset(trans, 0, sizeof(trans));
                for (auto& h : hits) if (!std::isfinite(h) || h < 0) h = 0;
                for (auto& row : trans) for (auto& t : row) if (!std::isfinite(t) || t < 0) t = 0;
            }
        }
        else ok = std::fwrite(nodes, sizeof(nodes), 1, fp) == 1 && std::fwrite(hits, sizeof(hits), 1, fp) == 1 && std::fwrite(trans, sizeof(trans), 1, fp) == 1;
        std::fclose(fp);
        setState(30, ok ? (float)(slot + 1) * (load ? -1.0f : 1.0f) + (load ? -10.0f : 10.0f) : -1.0f);
    }

    // ------------------------------------------------------------------------------------------- neural reverb
    // brain thread: about once a second (unless frozen) the network writes a new impulse response from the frame
    // it decodes where the probe is
    NeuroConv nconv;
    std::chrono::steady_clock::time_point lastIr = std::chrono::steady_clock::now() - std::chrono::seconds(5);
    float lastIrSize = -1;
    void nconvTick()
    {
        const auto now = std::chrono::steady_clock::now();
        const float size = p(P_NCSIZE);
        if (p(P_NCFREEZE) > 0.5f && lastIrSize > 0) return;
        if (std::chrono::duration<double>(now - lastIr).count() < 1.0 && std::fabs(size - lastIrSize) < 0.05f) return;
        Frame f;
        decodeAt(px, py, f);
        Control c;
        float mx = -300;
        for (int i = 0; i < kMel; ++i) { c.mel[i] = f.mel[i]; mx = std::max(mx, f.mel[i]); }
        static float env[NeuroConv::K];
        for (int k = 0; k < NeuroConv::K; ++k) env[k] = std::max(-60.0f, envAt(c, std::max(30.0f, k * SR / NeuroConv::N)) - mx);
        const int parts = clampi((int)(size * 1.5f * 44100.0f / NeuroConv::B), 3, NeuroConv::P);
        if (!nconv.write(env, size, clampf(f.voicing, 0, 1), parts)) return; // the last one is still being taken up
        lastIr = now; lastIrSize = size;
        setState(53, (float)parts * NeuroConv::B / 44100.0f);
    }

    // ------------------------------------------------------------------------------------------- words
    // Neurosonde 1.2's patch notes on the tablet: the text is read through the user's lexicon (35 axes of meaning +
    // engine affinities); whole text at once, or word by word at a reading speed. The brain thread turns the axes
    // into offsets for the controls; the audio thread adds them (x the "words steer" amount) to what it plays.
    struct Tk { ::ns::words::Vec v; float gain = 1; bool content = false; int cb = 0, ce = 0; };
    std::vector<Tk> toks;               // brain thread only
    double readPos = 0;
    float axes[::ns::words::kD] = {};   // smoothed
    char textBuf[4096];
    std::atomic<int> textLen { 0 }, textSeq { 0 };
    int seenSeq = -1;
    std::atomic<float> wOff[P_COUNT];
    std::atomic<int> wEngine { -1 };
    int heldEngine = -1;
    std::chrono::steady_clock::time_point lastWords = std::chrono::steady_clock::now(), lastWordsTick = lastWords;

    void wordsCompile(const std::string& text)
    {
        namespace W = ::ns::words;
        toks.clear();
        bool neg = false; float gain = 1; int known = 0, content = 0;
        for (const auto& t : W::tokenize(text))
        {
            Tk k; k.cb = t.charBegin; k.ce = t.charEnd;
            const std::string bw = W::bareWord(t.text);
            if (t.isNumber || W::isStopWord(bw)) { toks.push_back(k); if (t.clauseEnd) { neg = false; gain = 1; } continue; }
            if (W::isNegator(bw)) { neg = true; toks.push_back(k); continue; }
            const float mg = W::modifierGain(bw);
            if (mg > 0) { gain *= mg; toks.push_back(k); continue; }
            const auto r = W::resolve(bw);
            k.v.fill(0);
            if (r.entry >= 0) { k.v = W::Lexicon::get().vec(r.entry); ++known; if (r.entry2 >= 0) for (int d = 0; d < W::kD; ++d) k.v[d] = 0.5f * (k.v[d] + W::Lexicon::get().vec(r.entry2)[d]); }
            else k.v = W::hashVec(bw);
            if (neg ^ r.negated) for (int a = 0; a < W::kAxes; ++a) k.v[a] = -k.v[a] * 0.8f;
            k.gain = gain; k.content = true; ++content;
            toks.push_back(k);
            neg = false; gain = 1;
            if (t.clauseEnd) { neg = false; gain = 1; }
        }
        readPos = 0;
        setState(99, content > 0 ? (float)known / content : 1.0f);
        setState(95, (float)content);
    }

    void wordsLoad()
    {
        FILE* f = std::fopen("/sdcard/Tafel/Neuro/notes.txt", "rb");
        if (!f) return;
        const size_t n = std::fread(textBuf, 1, sizeof(textBuf) - 1, f);
        std::fclose(f);
        textBuf[n] = 0;
        wordsCompile(std::string(textBuf, n));
    }

    void wordsSave(const std::string& text)
    {
        mkdir("/sdcard/Tafel/Neuro", 0777);
        if (FILE* f = std::fopen("/sdcard/Tafel/Neuro/notes.txt", "wb")) { std::fwrite(text.data(), 1, text.size(), f); std::fclose(f); }
    }

    // brain thread, every loop: new text? advance the reading, gather the axes, publish the offsets
    void wordsTick()
    {
        namespace W = ::ns::words;
        const int seq = textSeq.load();
        if (seq != seenSeq)
        {
            seenSeq = seq;
            const int n = std::min(textLen.load(), (int)sizeof(textBuf) - 1);
            const std::string text(textBuf, (size_t)n);
            wordsCompile(text);
            wordsSave(text);
        }
        const auto now = std::chrono::steady_clock::now();
        const double dt = std::min(0.25, std::chrono::duration<double>(now - lastWords).count());
        lastWords = now;
        float target[W::kD] = {};
        const int nt = (int)toks.size();
        if (nt > 0)
        {
            float wsum = 0;
            if (p(P_READ) < 0.5f) // the whole text at once
            {
                for (const auto& k : toks) if (k.content) { for (int d = 0; d < W::kD; ++d) target[d] += k.v[d] * k.gain; wsum += 1; }
                setState(96, -1); setState(97, -1);
            }
            else // read along: the last few words weigh most
            {
                readPos += dt * p(P_WPS);
                if (readPos >= nt) readPos = std::fmod(readPos, (double)nt);
                const int cur = (int)readPos;
                for (int back = 0; back < 8; ++back)
                {
                    const int i = ((cur - back) % nt + nt) % nt;
                    if (!toks[i].content) continue;
                    const float w = std::exp(-back / 2.0f);
                    for (int d = 0; d < W::kD; ++d) target[d] += toks[i].v[d] * toks[i].gain * w;
                    wsum += w;
                }
                setState(96, (float)toks[cur].cb); setState(97, (float)toks[cur].ce);
            }
            if (wsum > 0) for (int d = 0; d < W::kD; ++d) target[d] = clampf(target[d] / std::sqrt(wsum), -1.25f, 1.25f);
        }
        const float k = 1.0f - std::exp(-(float)dt / 0.35f);
        for (int d = 0; d < W::kD; ++d) axes[d] += (target[d] - axes[d]) * k;
        for (int a = 0; a < W::kAxes; ++a) setState(60 + a, axes[a]);
        auto A = [&](int a) { return axes[a]; };
        using X = W::Axis;
        float off[P_COUNT] = {};
        off[P_BRIGHT] = 0.8f * A(X::Bright) - 0.3f * A(X::Heavy) + 0.2f * A(X::Glass);
        off[P_DENSITY] = 0.35f * A(X::Dense) + 0.3f * A(X::Pulse) + 0.25f * A(X::Fast) + 0.2f * A(X::Chaos) - 0.25f * A(X::Drone);
        off[P_WANDER] = 0.3f * A(X::Motion) + 0.25f * A(X::Chaos) + 0.2f * A(X::Swirl) + 0.15f * A(X::Fast) - 0.2f * A(X::Drone);
        off[P_TEMP] = 0.8f * A(X::Chaos) + 0.4f * A(X::Dream);
        off[P_GLIDE] = 600.0f * (A(X::Drone) + A(X::Sleep) + 0.5f * A(X::Dream)) - 400.0f * A(X::Fast);
        off[P_TRANSPOSE] = 5.0f * A(X::Rise) - 5.0f * A(X::Heavy);
        off[P_WIDTH] = 0.4f * A(X::Wide) + 0.2f * A(X::Far) + 0.15f * A(X::Swirl);
        off[P_REVERB] = 0.4f * A(X::Wet) + 0.3f * A(X::Far) + 0.25f * A(X::Spirit);
        off[P_SIZE] = 0.4f * A(X::Wide) + 0.3f * A(X::Stone) + 0.3f * A(X::Far);
        off[P_CHARA] = 0.4f * A(X::Rough) + 0.3f * A(X::Noise) + 0.3f * A(X::Glitch) + 0.2f * A(X::Metal);
        off[P_CHARB] = 0.4f * A(X::Glass) + 0.3f * A(X::Metal) + 0.2f * A(X::Spirit);
        off[P_MORPH] = 0.3f * A(X::Memory) + 0.3f * A(X::Dream);
        off[P_DREAM] = A(X::Dream) > 0.45f ? 1.0f : 0.0f;
        for (int i = 0; i < P_COUNT; ++i) wOff[i].store(off[i], std::memory_order_relaxed);
        // engine affinity among the tablet's seven (their indices in the original's 18)
        static const int map[7] = { 0, 11, 13, 16, 17, 15, 14 };
        int best = -1; float bv = 0.15f, second = -1;
        for (int e = 0; e < 7; ++e)
        {
            const float v = axes[W::kEngBase + map[e]];
            if (v > bv) { second = bv; bv = v; best = e; } else if (v > second) second = v;
        }
        if (best >= 0 && (heldEngine < 0 || bv > axes[W::kEngBase + map[heldEngine]] + 0.05f)) heldEngine = best;
        if (best < 0) heldEngine = -1;
        wEngine.store(heldEngine);
        setState(98, (float)heldEngine);
    }

    // the value the instrument plays: the knob plus what the words push (the hollow marks on the page)
    static float normOf(int i, float v) { const auto& s = kSpecs[i]; if (s.curve == EXP && s.min > 0) return std::log(v / s.min) / std::log(s.max / s.min); return (v - s.min) / (s.max - s.min); }
    static float fromNorm(int i, float n) { const auto& s = kSpecs[i]; n = clampf(n, 0, 1); if (s.curve == EXP && s.min > 0) return s.min * std::pow(s.max / s.min, n); return s.min + (s.max - s.min) * n; }
    float weatherOff(int i) const
    {
        if (p(P_WXON) < 0.5f) return 0;
        auto& hub = NeuroRadio::get();
        float add = 0;
        for (int k = 0; k < NeuroRadio::kSlots; ++k)
            if (hub.slotTarget(k) == i && hub.slotSource(k) >= 0) add += p(P_WX1AMT + k) * hub.weatherValue(hub.slotSource(k));
        return add;
    }
    float pe(int i) const
    {
        const float wx = weatherOff(i);
        if (wx != 0.0f)
        {
            const float w = p(P_WORDS);
            const float base = p(i) + (w > 0 ? wOff[i].load(std::memory_order_relaxed) * w : 0.0f);
            return fromNorm(i, normOf(i, clampf(base, kSpecs[i].min, kSpecs[i].max)) + wx);
        }
        const float w = p(P_WORDS);
        const float v = p(i) + (w > 0 ? wOff[i].load(std::memory_order_relaxed) * w : 0.0f);
        return clampf(v, kSpecs[i].min, kSpecs[i].max);
    }

    // ------------------------------------------------------------------------------------------- scenes
    // every parameter is a value; the learning settings and the scene controls themselves never move
    static bool fixedParam(int i) { return i == P_LEARN || i == P_RATE || i == P_GATE || i >= P_SMORPHON; }
    static bool choiceParam(int i) { return kSpecs[i].curve == INT || kSpecs[i].curve == BOOL; }
    float blend(int i, float a, float b, float t) const { return choiceParam(i) ? (t < 0.5f ? a : b) : a + (b - a) * t; }
    void put(int i, float v) { if (prm[i].load(std::memory_order_relaxed) != v) prm[i].store(v, std::memory_order_relaxed); }

    void sceneStore(int k)
    {
        for (int i = 0; i < P_COUNT; ++i) snap[k][i] = p(i);
        hasSnap[k] = true;
        setState(40 + k, 1);
        scenesDirty.store(true);
    }
    void sceneRecall(int k)
    {
        if (!hasSnap[k]) return;
        for (int i = 0; i < P_COUNT; ++i) { glideFrom[i] = p(i); glideTo[i] = snap[k][i]; }
        prm[P_SMORPHON].store(0); prm[P_TLON].store(0);
        glideLen = p(P_SGLIDE); glideT = 0;
        lastRecall = k;
        setState(50, (float)k);
        if (glideLen < 0.01f) { glideT = 1; for (int i = 0; i < P_COUNT; ++i) if (!fixedParam(i)) put(i, glideTo[i]); }
    }
    void scenesHop()
    {
        const float hopS = HOP / SR;
        if (glideT < 1)
        {
            glideT = std::min(1.0f, glideT + hopS / std::max(0.01f, glideLen));
            const float t = glideT * glideT * (3 - 2 * glideT);
            for (int i = 0; i < P_COUNT; ++i) if (!fixedParam(i)) put(i, blend(i, glideFrom[i], glideTo[i], t));
            setState(52, glideT);
            return;
        }
        if (p(P_SMORPHON) > 0.5f)
        {
            const int a = clampi((int)p(P_SA), 0, 7), b = clampi((int)p(P_SB), 0, 7);
            if (hasSnap[a] && hasSnap[b])
                for (int i = 0; i < P_COUNT; ++i) if (!fixedParam(i)) put(i, blend(i, snap[a][i], snap[b][i], p(P_SMORPH)));
            return;
        }
        if (p(P_TLON) > 0.5f)
        {
            int order[8], n = 0;
            for (int i = 0; i < 8; ++i) if (hasSnap[i]) order[n++] = i;
            if (n < 2) { setState(51, -1); return; }
            static const float beatsTab[5] = { 2, 4, 8, 16, 32 };
            const float len = beatsTab[clampi((int)p(P_TLBEATS), 0, 4)];
            const double pos = std::fmod(EngineApi::clock().beat / len, (double)n);
            const int i0 = (int)pos, i1 = (i0 + 1) % n;
            const float fr = (float)(pos - i0);
            setState(51, (float)order[i0]);
            const bool cut = p(P_TLCUT) > 0.5f;
            for (int i = 0; i < P_COUNT; ++i)
                if (!fixedParam(i)) put(i, cut ? snap[order[i0]][i] : blend(i, snap[order[i0]][i], snap[order[i1]][i], fr));
            return;
        }
        setState(51, -1);
    }

    // snapshots on the sdcard (written by the brain thread, read at start)
    void scenesSave()
    {
        mkdir("/sdcard/Tafel/Neuro", 0777);
        FILE* f = std::fopen("/sdcard/Tafel/Neuro/scenes.bin", "wb");
        if (!f) return;
        const int n = P_COUNT;
        std::fwrite("NSC1", 1, 4, f);
        std::fwrite(&n, sizeof(int), 1, f);
        std::fwrite(hasSnap, sizeof(hasSnap), 1, f);
        std::fwrite(snap, sizeof(snap), 1, f);
        std::fclose(f);
    }
    void scenesLoad()
    {
        FILE* f = std::fopen("/sdcard/Tafel/Neuro/scenes.bin", "rb");
        if (!f) return;
        char magic[4]; int n = 0;
        if (std::fread(magic, 1, 4, f) == 4 && std::memcmp(magic, "NSC1", 4) == 0 && std::fread(&n, sizeof(int), 1, f) == 1 && n == P_COUNT)
        {
            std::fread(hasSnap, sizeof(hasSnap), 1, f);
            std::fread(snap, sizeof(snap), 1, f);
            for (int k = 0; k < 8; ++k) setState(40 + k, hasSnap[k] ? 1.0f : 0.0f);
        }
        std::fclose(f);
    }

    // ------------------------------------------------------------------------------------------- events
    // the screen draws node n at the centre of its cell: screen 0..1 -> map 0..1 (node centres)
    static float cellToMap(float v) { return clampf((v * G - 0.5f) / (G - 1), 0, 1); }

    bool woke = false;
    float wakeG = 0;

    void onEvent(const Event& e) override
    {
        if (e.type == EV_TOUCH || e.type == EV_NOTE_ON) woke = true;
        if (e.type == EV_TOUCH && e.a == 0)
        {
            const int pid = e.c & 15;
            if (e.b == 0 || e.b == 1) { fx[pid] = cellToMap(e.x); fy[pid] = cellToMap(e.y); fdown[pid] = true; }
            else fdown[pid] = false;
            return;
        }
        if (e.type == EV_NOTE_ON)
        {
            // from the grid: jump the probe to the node whose pitch is nearest, and strike
            const float lf = std::log2(mtof(e.x));
            int best = 0; float bd = 1e9f;
            for (int n = 0; n < NN; ++n) { const float d = std::fabs(nodes[n].lf0 - lf); if (d < bd) { bd = d; best = n; } }
            tx = (best % G) / (float)(G - 1); ty = (best / G) / (float)(G - 1);
            noteStrike = true;
            return;
        }
        if (e.type != EV_CMD) return;
        switch (e.a)
        {
            case 1: forgetReq.store(true); break;
            case 2: if (nRoute < 16) { routeX[nRoute] = cellToMap(e.x); routeY[nRoute] = cellToMap(e.y); ++nRoute; } break;
            case 3: nRoute = 0; routeIdx = 0; break;
            case 4: memReq.store(clampi((int)e.x, 0, 3)); break;      // save
            case 5: memReq.store(8 + clampi((int)e.x, 0, 3)); break;  // load
            case 20: textLen.store(0); break;                                  // patch notes: begin
            case 21:                                                            // up to 4 UTF-8 bytes
            {
                int n = textLen.load();
                const float b[4] = { e.x, e.y, e.z, e.w };
                for (float v : b) { const int c = (int)v; if (c > 0 && c < 256 && n < (int)sizeof(textBuf) - 1) textBuf[n++] = (char)c; }
                textLen.store(n);
                break;
            }
            case 22: textSeq.fetch_add(1); break;                              // commit: the brain thread reads it
            case 10: sceneStore(clampi((int)e.x, 0, 7)); break;        // keep the sound as snapshot x
            case 11: sceneRecall(clampi((int)e.x, 0, 7)); break;       // recall snapshot x (with the glide)
            case 12: { const int k = clampi((int)e.x, 0, 7); hasSnap[k] = false; setState(40 + k, 0); scenesDirty.store(true); break; }
            default: break;
        }
        setState(15, (float)nRoute);
    }

    // ------------------------------------------------------------------------------------------- audio
    void decodeAt(float x, float y, Frame& out)
    {
        const float gx = clampf(x, 0, 1) * (G - 1), gy = clampf(y, 0, 1) * (G - 1);
        const int c0 = std::min(G - 2, (int)gx), r0 = std::min(G - 2, (int)gy);
        const float fx = gx - c0, fy = gy - r0;
        const float w[4] = { (1 - fx) * (1 - fy), fx * (1 - fy), (1 - fx) * fy, fx * fy };
        const Frame* n[4] = { &nodes[r0 * G + c0], &nodes[r0 * G + c0 + 1], &nodes[(r0 + 1) * G + c0], &nodes[(r0 + 1) * G + c0 + 1] };
        float* o = out.data();
        for (int i = 0; i < Frame::kSize; ++i) o[i] = w[0] * n[0]->data()[i] + w[1] * n[1]->data()[i] + w[2] * n[2]->data()[i] + w[3] * n[3]->data()[i];
    }

    void controlHop()
    {
        scenesHop();
        const float hopS = HOP / SR;
        // where the probe is going
        bool held = false;
        float hx = 0, hy = 0; int nh = 0;
        for (int i = 0; i < 16; ++i) if (fdown[i]) { hx += fx[i]; hy += fy[i]; ++nh; }
        if (nh > 0) { tx = hx / nh; ty = hy / nh; held = true; }
        else
        {
            if (p(P_ROUTE) > 0.5f && nRoute > 0)
            {
                routeT += hopS;
                if (routeT >= p(P_ROUTESPD)) { routeT = 0; routeIdx = (routeIdx + 1) % nRoute; }
                tx = routeX[routeIdx]; ty = routeY[routeIdx];
            }
            else if (pe(P_DREAM) > 0.5f)
            {
                dreamT += hopS;
                const float stepS = 0.15f + 1.2f * (1.0f - clampf(pe(P_WANDER), 0, 1));
                if (dreamT >= stepS)
                {
                    dreamT = 0;
                    const int cur = clampi((int)std::lround(py * (G - 1)), 0, G - 1) * G + clampi((int)std::lround(px * (G - 1)), 0, G - 1);
                    float tot = 0, w[NN];
                    const float invT = 1.0f / pe(P_TEMP);
                    for (int n = 0; n < NN; ++n) { w[n] = trans[cur][n] > 0 ? std::pow(trans[cur][n], invT) : 0; tot += w[n]; }
                    int nxt;
                    if (tot <= 0) // nothing learned from here: a neighbour
                    {
                        const int r = cur / G + (int)std::lround(rng.bi()), c = cur % G + (int)std::lround(rng.bi());
                        nxt = clampi(r, 0, G - 1) * G + clampi(c, 0, G - 1);
                    }
                    else
                    {
                        float u = rng.uni() * tot; nxt = cur;
                        for (int n = 0; n < NN; ++n) { u -= w[n]; if (u <= 0) { nxt = n; break; } }
                    }
                    tx = (nxt % G) / (float)(G - 1); ty = (nxt / G) / (float)(G - 1);
                    setState(19, (float)nxt);
                }
            }
            else
            {
                // wander: a random walk whose step is the temperature
                const float wv = pe(P_WANDER) * pe(P_TEMP);
                wvx += (rng.bi() * 0.6f - wvx * 0.2f) * hopS * 4.0f;
                wvy += (rng.bi() * 0.6f - wvy * 0.2f) * hopS * 4.0f;
                tx = clampf(tx + wvx * wv * hopS, 0, 1);
                ty = clampf(ty + wvy * wv * hopS, 0, 1);
                if (tx <= 0 || tx >= 1) wvx = -wvx;
                if (ty <= 0 || ty >= 1) wvy = -wvy;
            }
            // follow: pulled to the input's own place on the map
            const float fol = p(P_FOLLOW) * inPresent.load();
            if (fol > 0) { tx += (inX.load() - tx) * fol * 0.35f; ty += (inY.load() - ty) * fol * 0.35f; }
        }
        const float g = 1.0f - std::exp(-hopS / (pe(P_GLIDE) * 0.001f * (held ? 0.3f : 1.0f)));
        px += (tx - px) * g;
        py += (ty - py) * g;
        setState(0, px); setState(1, py);
        setState(2, inX.load()); setState(3, inY.load());

        Frame f;
        decodeAt(px, py, f);
        Control c;
        const float bright = pe(P_BRIGHT);
        for (int i = 0; i < kMel; ++i) c.mel[i] = f.mel[i] + bright * 12.0f * ((float)i / (kMel - 1) - 0.5f);
        for (int i = 0; i < kHarm; ++i) c.harm[i] = std::max(0.0f, f.harm[i]) * std::pow(1.0f + 0.12f * i, bright * 1.5f);
        for (int i = 0; i < kNoise; ++i) c.noise[i] = f.noise[i] + bright * 8.0f * ((float)i / (kNoise - 1) - 0.5f);
        float f0 = std::exp2(clampf(f.lf0, 4.5f, 11.5f)) * std::pow(2.0f, pe(P_TRANSPOSE) / 12.0f);
        const int q = (int)p(P_QUANT);
        if (q > 0) { const float m = ftom(f0); f0 = mtof(57.0f + Scales::quantize(m - 57.0f, q - 1)); }
        c.f0 = f0;
        c.voicing = clampf(f.voicing, 0, 1);
        c.loud = clampf(f.loud, -70.0f, 0.0f);
        c.centroid = std::exp2(f.lcent);
        c.flatness = clampf(f.flat, 0, 1);
        c.flux = f.flux;
        c.z2 = (px - 0.5f) * 2.0f;
        {   // the ear tones: the input's pitch when the tracker is confident; held (or let go) when it isn't
            const float fin = inF0.load(), vin = inVoice.load();
            if (fin > 30 && vin >= p(P_ETCONF)) { earTracked = earTracked > 0 ? earTracked + (fin - earTracked) * 0.5f : fin; earSince = 0; }
            else { earSince += hopS; if (p(P_ETHOLD) < 0.5f && earSince > 0.25f) earTracked = 0; }
            if (!std::isfinite(earTracked)) { earTracked = 0; recoveries.fetch_add(1); }
            c.earF0 = earTracked > 0 ? earTracked * std::pow(2.0f, pe(P_TRANSPOSE) / 12.0f) : 0.0f;
            c.earMode = clampi((int)p(P_ETTRACK), 0, 2); c.earInterval = clampi((int)p(P_ETINT), 0, 6); c.earGlideMs = p(P_ETGLIDE);
            setState(212, earTracked);
            setState(213, ear.differenceTone());
        }
        // strikes: the input's onsets (when it follows), the grid's notes, and the map's own flux at a rate
        bool onset = false;
        if (inOnset.exchange(false) && p(P_FOLLOW) > 0.05f) onset = true;
        if (noteStrike) { onset = true; noteStrike = false; }
        if (rng.uni() < pe(P_DENSITY) * (0.02f + 0.25f * f.flux)) onset = true;
        c.onset = onset;
        if (onset) setState(14, 1.0f);
        else setState(14, st[14].load() * 0.85f);
        cur = c;
        NeuroRadio::get().targetMel(c.mel, kMel);
        targetLoud = dbToGain(c.loud);
        setState(7, f0);
        setState(12, c.voicing);
        setState(13, c.centroid);
        setState(8, outLevel);
        setState(10, gainToDb(layerGain[0]));
        setState(11, gainToDb(layerGain[1]));
        { const int we = p(P_WORDS) > 0.4f ? wEngine.load() : -1; setState(18, we >= 0 ? (float)we : p(P_ENGA)); }
        // where the words push each control (in the control's units): the hollow marks on the page
        for (int i = 0; i < P_COUNT; ++i) setState(100 + i, pe(i) - p(i));
    }

    static bool finiteBlock(const float* l, const float* r, int n)
    {
        for (int i = 0; i < n; ++i) if (!std::isfinite(l[i]) || !std::isfinite(r[i])) return false;
        return true;
    }

    void process(const float* inL, const float* inR, float* outL, float* outR, int n) override
    {
        // (desktop 1.3) the input: a non-finite (or absurd) sample is silenced before anything here hears it
        float cleanL[kMaxBlock], cleanR[kMaxBlock];
        {
            int bad = 0;
            for (int i = 0; i < n; ++i) if (!std::isfinite(inL[i]) || !std::isfinite(inR[i]) || std::fabs(inL[i]) > 1e4f || std::fabs(inR[i]) > 1e4f) ++bad;
            if (bad)
            {
                for (int i = 0; i < n; ++i)
                {
                    cleanL[i] = std::isfinite(inL[i]) && std::fabs(inL[i]) <= 1e4f ? inL[i] : 0.0f;
                    cleanR[i] = std::isfinite(inR[i]) && std::fabs(inR[i]) <= 1e4f ? inR[i] : 0.0f;
                }
                inL = cleanL; inR = cleanR;
                badInput.fetch_add(bad);
            }
        }
        // the radio (1.2): the receiver or NOAA Weather Radio as what the network hears, or with the input; heard dry
        auto& hub = NeuroRadio::get();
        const int rsrc = clampi((int)p(P_RDIN), 0, 4);
        const int eaSel = clampi((int)p(P_ENGA), 0, 8), ebSel = clampi((int)p(P_ENGB), 0, 8);
        const bool swLayer = eaSel == 7 || (p(P_LAYERB) > 0.5f && ebSel == 7);
        hub.src.store(rsrc, std::memory_order_relaxed);
        hub.dry.store(p(P_RDDRY), std::memory_order_relaxed);
        hub.match.store(swLayer, std::memory_order_relaxed);
        hub.wxOn.store(p(P_WXON) > 0.5f, std::memory_order_relaxed);
        hub.ahead.store(p(P_WXAHEAD), std::memory_order_relaxed);
        hub.lapse.store(p(P_WXLAPSE), std::memory_order_relaxed);
        hub.swVoices.store((int)p(P_SWVOICES) + 1, std::memory_order_relaxed);
        hub.swTarget.store(p(P_SWTARGET), std::memory_order_relaxed);
        hub.swFollow.store(p(P_SWFOLLOW), std::memory_order_relaxed);
        hub.swJump.store(p(P_SWJUMP), std::memory_order_relaxed);
        hub.swDemod.store((int)p(P_SWDEMOD), std::memory_order_relaxed);
        // nothing of the radio runs unless something uses it (listen to, heard dry, the shortwave engine)
        const bool radioUsed = rsrc > 0 || p(P_RDDRY) > 0.0005f || swLayer || hub.streaming();
        if (!radioUsed)
        {
            shortwave.setSource(nullptr, nullptr, 0);
            rdPeak *= 0.95f;
            setState(200, rdPeak);
            setState(201, 0.0f);
        }
        else
        {
            int got = 0;
            if (rsrc == 2 || rsrc == 4) got = hub.renderWeatherRadio(rdL, rdR, n);
            else got = hub.renderRadio(rdL, rdR, n);
            if (got == 0) { std::memset(rdL, 0, sizeof(float) * n); std::memset(rdR, 0, sizeof(float) * n); }
            for (int i = 0; i < n; ++i) { if (!std::isfinite(rdL[i])) rdL[i] = 0; if (!std::isfinite(rdR[i])) rdR[i] = 0; }
            // in match mode the receiver's render() is the shortwave voices: they feed the layer, the tap stays the input
            if (hub.matchActive() && rsrc != 2 && rsrc != 4) { shortwave.setSource(rdL, rdR, n); }
            else shortwave.setSource(hub.matchActive() ? rdL : nullptr, rdR, hub.matchActive() ? n : 0);
            float pk = 0;
            for (int i = 0; i < n; ++i) pk = std::max(pk, std::max(std::fabs(rdL[i]), std::fabs(rdR[i])));
            rdPeak = std::max(pk, rdPeak * 0.95f);
            setState(200, rdPeak);
            setState(201, (float)got);
        }
        float mixL[kMaxBlock], mixR[kMaxBlock];
        if (rsrc >= 1)
        {
            const float g = dbToGain(p(P_RDLEVEL)), keep = rsrc >= 3 ? 1.0f : 0.0f;
            for (int i = 0; i < n; ++i) { mixL[i] = inL[i] * keep + rdL[i] * g; mixR[i] = inR[i] * keep + rdR[i] * g; }
            inL = mixL; inR = mixR;
        }
        const float dryG = p(P_RDDRY);
        // to the brain (mono)
        float mono[kMaxBlock];
        float inPk = 0;
        for (int i = 0; i < n; ++i) { mono[i] = 0.5f * (inL[i] + inR[i]); inPk = std::max(inPk, std::fabs(mono[i])); }
        in.push(mono, n);
        hub.pushMatchInput(mono, n);
        inRms += (inPk - inRms) * 0.05f;
        if (inPk > 0.003f || (dryG > 0.0005f && rdPeak > 0.003f)) woke = true; // silent until it hears something or is touched
        if (!woke && wakeG < 1e-4f)
        {
            // asleep: keep learning on the brain thread but render nothing (saves the synthesis CPU)
            for (int i = 0; i < n; ++i) { outL[i] = 0; outR[i] = 0; }
            return;
        }

        float a[2][kMaxBlock];
        int done = 0;
        // under CPU pressure: fewer partials / modes, then layer 2 rests (< 0.6), then the nebula (< 0.7)
        qual += (clampf(EngineApi::quality(), 0.3f, 1.0f) - qual) * 0.05f;
        for (auto* e : eng) e->q = qual;
        const int we = p(P_WORDS) > 0.4f ? wEngine.load() : -1;
        const int ea = we >= 0 ? we : eaSel, eb = ebSel;
        const bool useB = p(P_LAYERB) > 0.5f && eb != ea && qual >= 0.6f;
        while (done < n)
        {
            if (hopCount <= 0) { controlHop(); hopCount = HOP; eng[ea]->setControl(cur, pe(P_CHARA)); if (useB) eng[eb]->setControl(cur, pe(P_CHARB)); }
            const int m = std::min(n - done, hopCount);
            float aL[kMaxBlock], aR[kMaxBlock], bL[kMaxBlock], bR[kMaxBlock];
            std::memset(aL, 0, sizeof(float) * m); std::memset(aR, 0, sizeof(float) * m);
            eng[ea]->render(aL, aR, m);
            if (useB) { std::memset(bL, 0, sizeof(float) * m); std::memset(bR, 0, sizeof(float) * m); eng[eb]->render(bL, bR, m); }
            // (desktop 1.3) an engine that blows up is silenced and starts again, never left dead
            if (!finiteBlock(aL, aR, m)) { std::memset(aL, 0, sizeof(float) * m); std::memset(aR, 0, sizeof(float) * m); eng[ea]->reset(); recoveries.fetch_add(1); }
            if (useB && !finiteBlock(bL, bR, m)) { std::memset(bL, 0, sizeof(float) * m); std::memset(bR, 0, sizeof(float) * m); eng[eb]->reset(); recoveries.fetch_add(1); }
            // level match each layer to the decoded loudness (~300 ms, only while there is sound to match)
            const bool match = p(P_MATCH) > 0.5f;
            for (int l = 0; l < (useB ? 2 : 1); ++l)
            {
                const float* xl = l == 0 ? aL : bL; const float* xr = l == 0 ? aR : bR;
                double e = 0; for (int i = 0; i < m; ++i) e += 0.5f * (xl[i] * xl[i] + xr[i] * xr[i]);
                const float rms = (float)std::sqrt(e / m);
                const float k = 1.0f - std::exp(-(float)m / (0.3f * SR));
                // like an AGC: the level is taken quickly when it rises (10 ms) and let go slowly (300 ms), the gain
                // comes down quickly (30 ms) and goes up slowly. (Rising slowly from silence, the level read low at
                // every start and the gain overshot: the first sound was ~4 dB too loud, up to the ceiling.)
                const float kUp = 1.0f - std::exp(-(float)m / (0.01f * SR)), kDown = 1.0f - std::exp(-(float)m / (0.03f * SR));
                layerRms[l] += (rms - layerRms[l]) * (rms > layerRms[l] ? kUp : k);
                if (match && layerRms[l] > 1e-4f && targetLoud > dbToGain(-60))
                {
                    const float want = clampf(targetLoud * 0.7f / layerRms[l], dbToGain(-24), dbToGain(18));
                    layerGain[l] += (want - layerGain[l]) * (want < layerGain[l] ? kDown : k);
                }
                else if (!match) layerGain[l] += (1.0f - layerGain[l]) * k;
            }
            const float mo = useB ? pe(P_MORPH) : 0.0f;
            const float ga = layerGain[0] * (useB ? std::cos(mo * kPi * 0.5f) : 1.0f), gb = layerGain[1] * std::sin(mo * kPi * 0.5f);
            // each layer's gain glides per sample from where the last segment left it (1.2: a step every segment crackled)
            const float dga = (ga - gaNow) / m, dgb = (gb - gbNow) / m;
            for (int i = 0; i < m; ++i)
            {
                gaNow += dga; gbNow += dgb;
                a[0][done + i] = aL[i] * gaNow + (useB ? bL[i] * gbNow : 0.0f);
                a[1][done + i] = aR[i] * gaNow + (useB ? bR[i] * gbNow : 0.0f);
            }
            gaNow = ga; gbNow = gb;
            for (int l = 0; l < 2; ++l) if (!std::isfinite(layerRms[l]) || !std::isfinite(layerGain[l])) { layerRms[l] = 0; layerGain[l] = 1; recoveries.fetch_add(1); }
            if (!std::isfinite(gaNow) || !std::isfinite(gbNow)) { gaNow = 1; gbNow = 0; }
            done += m;
            hopCount -= m;
        }
        // the synthesis' energy (what the shed effects are measured against)
        { double ed = 0; for (int i = 0; i < n; ++i) ed += (double)a[0][i] * a[0][i] + (double)a[1][i] * a[1][i]; eDry += ((float)(ed / n) - eDry) * 0.15f; }
        // the neural reverb on the mid of the synthesis (fades out under CPU pressure below 0.8)
        ncAmt += ((qual < 0.8f ? 0.0f : 1.0f) - ncAmt) * 0.05f;
        const float ncFull = pe(P_NCONV), ncMix = ncFull * ncAmt;
        if (ncMix > 0.0005f || ncTail > 0)
        {
            ncTail = ncMix > 0.0005f ? 44100 * 3 : ncTail - n;
            float mid[kMaxBlock], wl[kMaxBlock], wr[kMaxBlock];
            for (int i = 0; i < n; ++i) mid[i] = 0.5f * (a[0][i] + a[1][i]);
            nconv.process(mid, wl, wr, n);
            for (int i = 0; i < n; ++i) { a[0][i] += wl[i] * ncMix; a[1][i] += wr[i] * ncMix; }
        }
        // width (mid/side), nebula, gain / auto gain, dry-wet, limiter
        const float wd = pe(P_WIDTH) * 2.0f;
        verb.size = pe(P_SIZE);
        verb.damp = 0.35f;
        verbAmt += ((qual < 0.7f ? 0.0f : 1.0f) - verbAmt) * 0.05f;
        const float rvFull = pe(P_REVERB), rv = rvFull * verbAmt;
        const bool runVerb = rv > 0.0005f;
        float g = dbToGain(p(P_GAIN));
        // shedding keeps the loudness: how much the neural reverb + the nebula add to the synthesis (energy after them
        // / before them) is learnt while both run in full; while they rest the difference is made up, so quality 0.5
        // sounds as loud as 1 (measured on the real signal: the nebula hears the neural reverb, so they don't simply add)
        {
            const bool full = ncAmt > 0.9f && verbAmt > 0.9f;
            const float want = !full && rNow > 1e-6f && rFull > 0 ? clampf(std::sqrt(rFull / rNow), 1.0f, 4.0f) : 1.0f;
            shedComp += (want - shedComp) * 0.05f;
            g *= shedComp;
        }
        if (p(P_AUTOGAIN) > 0.5f && inRms > 1e-3f && outLevel > 1e-4f)
            autoG += (clampf(inRms / outLevel, dbToGain(-24), dbToGain(24)) - autoG) * 0.002f;
        else autoG += (1.0f - autoG) * 0.002f;
        g *= autoG;
        const float mix = p(P_MIX);
        float pk = 0;
        double ev = 0;
        for (int i = 0; i < n; ++i)
        {
            const float mid = 0.5f * (a[0][i] + a[1][i]), side = 0.5f * (a[0][i] - a[1][i]) * wd;
            float l = mid + side, r = mid - side;
            float vl = 0, vr = 0;
            if (runVerb) verb.process(l * rv, r * rv, vl, vr);
            ev += (double)(l + vl) * (l + vl) + (double)(r + vr) * (r + vr);
            wakeG += ((woke ? 1.0f : 0.0f) - wakeG) * 0.0004f;
            l = (l + vl) * g * wakeG; r = (r + vr) * g * wakeG;
            pk = std::max(pk, std::max(std::fabs(l), std::fabs(r)));
            outL[i] = inL[i] * (1 - mix) + l * mix;
            outR[i] = inR[i] * (1 - mix) + r * mix;
        }
        outLevel += (pk - outLevel) * 0.1f;
        // (a ratio of smoothed energies: blocks of reverb tail over a silent synthesis don't swing it)
        eOut += ((float)(ev / n) - eOut) * 0.15f;
        if (eDry > 1e-8f)
        {
            rNow = eOut / eDry;
            if (ncAmt > 0.9f && verbAmt > 0.9f) rFull += (rNow - rFull) * 0.05f;
        }
        if (dryG > 0.0005f)
            for (int i = 0; i < n; ++i) { outL[i] += rdL[i] * dryG; outR[i] += rdR[i] * dryG; }
        // (desktop 1.3) the effects' and gains' states: reset where they went non-finite
        if (!finiteBlock(outL, outR, n) || !std::isfinite(autoG) || !std::isfinite(outLevel) || !std::isfinite(eOut) || !std::isfinite(shedComp))
        {
            verb.clear(); nconv.clear();
            autoG = 1; outLevel = 0; eOut = eDry = rNow = rFull = 0; shedComp = 1;
            recoveries.fetch_add(1);
        }
        setState(210, (float)recoveries.load(std::memory_order_relaxed));
        setState(211, (float)badInput.load(std::memory_order_relaxed));
        // (2026-12-03) Neurosonde's limiter now sits on the master out, for every app: nothing to limit here. A
        // non-finite sample is silenced so it can't reach the apps this one feeds (the desktop's 1.3 fix)
        for (int i = 0; i < n; ++i) { if (!std::isfinite(outL[i])) outL[i] = 0; if (!std::isfinite(outR[i])) outR[i] = 0; }
    }

    // UI thread: 0 U-matrix, 1 hits (0..1), 2 brightness per node (0..1), 3 pitch per node (log2 Hz), 4 route
    int readArray(int which, float* out, int max) override
    {
        if (max < NN) return 0;
        if (which == 0)
        {
            float mx = 1e-6f;
            for (int n = 0; n < NN; ++n)
            {
                const int r = n / G, c = n % G;
                float s = 0; int k = 0;
                if (r > 0) { s += std::sqrt(dist(nodes[n], nodes[n - G])); ++k; }
                if (r < G - 1) { s += std::sqrt(dist(nodes[n], nodes[n + G])); ++k; }
                if (c > 0) { s += std::sqrt(dist(nodes[n], nodes[n - 1])); ++k; }
                if (c < G - 1) { s += std::sqrt(dist(nodes[n], nodes[n + 1])); ++k; }
                out[n] = s / k; mx = std::max(mx, out[n]);
            }
            for (int n = 0; n < NN; ++n) out[n] /= mx;
            return NN;
        }
        if (which == 1)
        {
            float mx = 1e-6f;
            for (int n = 0; n < NN; ++n) mx = std::max(mx, hits[n]);
            for (int n = 0; n < NN; ++n) out[n] = hits[n] / mx;
            return NN;
        }
        if (which == 2) { for (int n = 0; n < NN; ++n) out[n] = clampf((nodes[n].lcent - 8.0f) / 5.5f, 0, 1); return NN; }
        if (which == 3) { for (int n = 0; n < NN; ++n) out[n] = nodes[n].lf0; return NN; }
        if (which == 4) { const int k = std::min(nRoute, max / 2); for (int i = 0; i < k; ++i) { out[2 * i] = routeX[i]; out[2 * i + 1] = routeY[i]; } return k * 2; }
        return 0;
    }

private:
    Frame nodes[NN];
    float hits[NN] = {};
    float trans[NN][NN];
    std::atomic<long> frames { 0 };
    std::thread brain;
    std::atomic<bool> quit { false }, forgetReq { false }, inOnset { false };
    std::atomic<int> memReq { -1 }, inNode { 0 };
    // scenes
    float snap[8][P_COUNT] = {};
    bool hasSnap[8] = {};
    float glideFrom[P_COUNT] = {}, glideTo[P_COUNT] = {};
    float glideT = 1, glideLen = 0;
    int lastRecall = -1;
    std::atomic<bool> scenesDirty { false };
    std::atomic<float> inX { 0.5f }, inY { 0.5f }, inPresent { 0 };
    MonoRing in;

    HarmonicEng harm; ModalEng modal; FMEng fm; PulsarEng pulsar; SwarmEng swarm; ScannedEng scanned; BowedEng bowed;
    ShortwaveEng shortwave; EarEng ear;
    Eng* eng[9] = {};
    // the input's pitch for the ear tones (brain thread -> audio thread), the tracker's state (audio thread)
    std::atomic<float> inF0 { 0 }, inVoice { 0 }; float earTracked = 0, earSince = 0;
    // (desktop 1.3) health: states reset because something went non-finite; non-finite input samples silenced
    std::atomic<int> recoveries { 0 }, badInput { 0 };
    float rdL[kMaxBlock] = {}, rdR[kMaxBlock] = {};
    float rdPeak = 0;
    Control cur;
    int hopCount = 0;
    float px = 0.5f, py = 0.3f, tx = 0.5f, ty = 0.3f, wvx = 0.3f, wvy = -0.2f, dreamT = 0, routeT = 0;
    float fx[16] = {}, fy[16] = {};
    bool fdown[16] = {};
    bool noteStrike = false;
    float routeX[16] = {}, routeY[16] = {};
    int nRoute = 0, routeIdx = 0;
    float qual = 1, verbAmt = 1, ncAmt = 1;
    float eDry = 0, eOut = 0, rNow = 0, rFull = 0, shedComp = 1; // energy after / before the effects, for the make-up when they are shed
    int ncTail = 0;
    float targetLoud = 0.1f, layerRms[2] = {}, layerGain[2] = { 1, 1 }, gaNow = 1, gbNow = 0, outLevel = 0, inRms = 0, autoG = 1;
    MiniVerb verb;
    Rng rng { 0x9e37 };
};

Module* makeNeuro() { return new Neuro(); }
}
