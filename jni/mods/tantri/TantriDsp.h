#pragma once
// Shared DSP for Tantri: the jawari contact string (digital waveguide with a distributed one-sided
// bridge barrier), modal body resonators, DC blocker and an 8-line FDN reverb.
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstdint>
#include <vector>

namespace tantri
{
// Tafel: read one byte per 4 KB page (warm() before an app starts, so page faults don't land in the audio thread)
inline void touchBytes (const void* p, size_t bytes)
{
    const volatile char* c = (const volatile char*) p;
    char sink = 0;
    for (size_t k = 0; k < bytes; k += 4096) sink ^= c[k];
    if (bytes) sink ^= c[bytes - 1];
    (void) sink;
}
template <class V> inline void touchVec (const V& v) { if (! v.empty()) touchBytes (v.data(), v.size() * sizeof (v[0])); }

// Tafel: contact points per jawari barrier the strings may use (the overload guard lowers it; 1000 = all)
inline int& jawariLimit() { static int v = 1000; return v; }

constexpr double kPi = 3.14159265358979323846;

// Tafel low power: sqrt(1 - k^2) of the curved-bridge allpass, k = 0.3 - js (js = how hard the string presses,
// 0..1), 64 steps with linear interpolation. sqrt is concave, so the chord lies under it: the termination can
// only lose (never gain) energy, by at most 8e-5 per section, and at rest (js = 0) it is exact.
struct JawTable
{
    float c[66];
    JawTable() { for (int i = 0; i < 66; ++i) { const double k = 0.3 - std::min (1.0, i / 64.0); c[i] = float (std::sqrt (1.0 - k * k)); } }
};
inline const JawTable& jawTable() { static const JawTable t; return t; }

inline int nextPow2 (int n) { int p = 1; while (p < n) p <<= 1; return p; }

struct Rng
{
    uint32_t s = 0x9e3779b9u;
    float next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return float (s) * (2.0f / 4294967296.0f) - 1.0f; }
    float uni()  { return 0.5f * (next() + 1.0f); }
};

struct DcBlock
{
    float x1 = 0, y1 = 0, r = 0.9995f;
    void prepare (double fs) { r = float (1.0 - 2.0 * kPi * 12.0 / fs); }
    float tick (float x) { float y = x - x1 + r * y1; x1 = x; y1 = y; return y; }
    void reset() { x1 = y1 = 0; }
};

// RBJ band-pass (0 dB peak), transposed direct form II
struct Biquad
{
    float b0 = 0, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    void bandpass (double fs, double f, double q)
    {
        double w = 2 * kPi * std::min (f, fs * 0.45) / fs, al = std::sin (w) / (2 * q), a0 = 1 + al;
        b0 = float (al / a0); b1 = 0; b2 = float (-al / a0);
        a1 = float (-2 * std::cos (w) / a0); a2 = float ((1 - al) / a0);
    }
    void lowpass (double fs, double f, double q)
    {
        double w = 2 * kPi * std::min (f, fs * 0.45) / fs, al = std::sin (w) / (2 * q), c = std::cos (w), a0 = 1 + al;
        b0 = float ((1 - c) / 2 / a0); b1 = float ((1 - c) / a0); b2 = b0;
        a1 = float (-2 * c / a0); a2 = float ((1 - al) / a0);
    }
    float tick (float x) { float y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return y; }
    void reset() { z1 = z2 = 0; }
};

// Body: a bank of resonant modes (gourd / tabli / neck). Input = bridge force, output = radiated sound.
struct ModalBody
{
    struct Mode { float f, q, g; };
    std::vector<Biquad> bank;
    std::vector<float> gains;
    // Tafel: the modes run four at a time as the lanes of one vector biquad (transposed DF2); same response
    typedef float v4 __attribute__((vector_size (16)));
    static constexpr int kMaxGroups = 8;   // up to 32 modes
    v4 vb0[kMaxGroups], vb1[kMaxGroups], vb2[kMaxGroups], va1[kMaxGroups], va2[kMaxGroups], vz1[kMaxGroups], vz2[kMaxGroups], vg[kMaxGroups];
    int groups = 0;
    void prepare (double fs, const std::vector<Mode>& modes, float qScale = 1.0f)
    {
        bank.assign (modes.size(), {});
        gains.clear();
        for (size_t i = 0; i < modes.size(); ++i)
        {
            bank[i].bandpass (fs, modes[i].f, modes[i].q * qScale);
            gains.push_back (modes[i].g);
        }
        groups = std::min (kMaxGroups, int ((modes.size() + 3) / 4));
        for (int gi = 0; gi < kMaxGroups; ++gi)
            for (int l = 0; l < 4; ++l)
            {
                const size_t i = size_t (gi * 4 + l);
                const bool on = i < bank.size();
                vb0[gi][l] = on ? bank[i].b0 : 0; vb1[gi][l] = on ? bank[i].b1 : 0; vb2[gi][l] = on ? bank[i].b2 : 0;
                va1[gi][l] = on ? bank[i].a1 : 0; va2[gi][l] = on ? bank[i].a2 : 0;
                vz1[gi][l] = 0; vz2[gi][l] = 0; vg[gi][l] = on ? gains[i] : 0;
            }
    }
    float tick (float x)
    {
        v4 acc = { 0, 0, 0, 0 };
        for (int gi = 0; gi < groups; ++gi)
        {
            const v4 y = vb0[gi] * x + vz1[gi];
            vz1[gi] = vb1[gi] * x - va1[gi] * y + vz2[gi];
            vz2[gi] = vb2[gi] * x - va2[gi] * y;
            acc += vg[gi] * y;
        }
        return acc[0] + acc[1] + acc[2] + acc[3];
    }
    void reset() { for (auto& b : bank) b.reset(); for (int gi = 0; gi < kMaxGroups; ++gi) { vz1[gi] = (v4) { 0, 0, 0, 0 }; vz2[gi] = (v4) { 0, 0, 0, 0 }; } }
};

// 4-point Lagrange read from a circular buffer: value delayed by d samples (d >= 1)
inline float lagrangeRead (const float* buf, int mask, int w, double d)
{
    int i = int (d);
    float f = float (d - i);
    float x0 = buf[(w - i + 1) & mask], x1 = buf[(w - i) & mask], x2 = buf[(w - i - 1) & mask], x3 = buf[(w - i - 2) & mask];
    float t = f + 1.0f;   // position relative to x0 (delay i-1)
    float h0 = -(t - 1) * (t - 2) * (t - 3) / 6.0f;
    float h1 = t * (t - 2) * (t - 3) / 2.0f;
    float h2 = -t * (t - 1) * (t - 3) / 2.0f;
    float h3 = t * (t - 1) * (t - 2) / 6.0f;
    return h0 * x0 + h1 * x1 + h2 * x2 + h3 * x3;
}

// ----------------------------------------------------------------------------------------------
// ContactString: two travelling-wave rails between nut and bridge. The bridge end has a frequency
// dependent loss filter; the nut end has a variable fractional delay (fretting / meend / gamak).
// Near the bridge, K points of the string can strike a curved one-sided barrier h_j = c * j^2:
// this is the jawari. When the string displacement there falls below -h_j it is pushed back to
// the barrier. Bigger amplitude -> longer contact -> energy thrown into high partials that then
// sweep down as the note decays: the sitar / tanpura buzz.
// ----------------------------------------------------------------------------------------------
class ContactString
{
public:
    // runs internally at 2x the host rate: the fractional-delay interpolation then costs nothing in
    // the audible band and the jawari's new harmonics do not alias
    static constexpr int OS = 1;   // Tafel: 1x on the tablet (the desktop runs 2x); the A9 cannot afford 2x
    void prepare (double sampleRate, double lowestHz)
    {
        fs = sampleRate * OS;
        int maxLoop = int (fs / lowestHz) + 16;
        size = nextPow2 (maxLoop / 2 + 64); mask = size - 1;
        R.assign ((size_t) size, 0.0f); L.assign ((size_t) size, 0.0f);
        nsize = nextPow2 (maxLoop + 64); nmask = nsize - 1;
        nut.assign ((size_t) nsize, 0.0f);
        hpR = float (1.0 - 2.0 * kPi * 0.5 / fs);   // 0.5 Hz: removes DC without detuning the fundamental against its harmonics
        jawSm = float (1.0 - std::exp (-2.0 * kPi * 2500.0 / fs));
        jawAvgK = float (1.0 - std::exp (-1.0 / (0.03 * fs)));
        runN = -1;
        (void) jawTable();   // built here, not on the audio thread
        for (int j = 0; j <= 48; ++j) hTab[j] = cCurv * float (j * j);
        reset();
    }
    void reset()
    {
        std::fill (R.begin(), R.end(), 0.0f); std::fill (L.begin(), L.end(), 0.0f); std::fill (nut.begin(), nut.end(), 0.0f);
        for (auto& x : apS) x = 0; jawY = 0; hpX = hpY = 0; jawS = 0; jawAvg = 0;
        lp = 0; w = 0; nw = 0; exPos = exLen = 0; energy = 0; runInit = false; runAcc = 0;
    }

    // base frequency and the largest upward bend (cents) that must be reachable without re-layout
    void configure (double f0, double maxUpCents, double contactLenFrac)
    {
        double N = fs / f0;
        double Nmin = N / std::pow (2.0, std::max (0.0, maxUpCents) / 1200.0);
        M = std::max (6, int ((Nmin - 8.0 - 6.0) * 0.5) + 1);
        M = std::min (M, size - 40);
        K = std::clamp (int (contactLenFrac * M), 0, std::min (48, M / 3));
        V = std::max (2.0, N - 2.0 * M - lossDelay (f0));
        Vtarget = V;
    }
    void setLoss (double t60, double brightness, double f0)
    {
        // brightness 0..1 -> pole a (darker = larger a)
        a = float (std::clamp (0.32 - 0.31 * brightness, 0.004, 0.6));
        if (halfRate) a *= a;   // Tafel low power: a string run at fs/2 keeps the same loss cutoff in Hz
        double periods = t60 * f0;
        g = float (std::pow (10.0, -3.0 / std::max (1.0, periods)));
        // the one-pole loses gain at f0 too; compensate so T60 holds for the fundamental
        double w0 = 2 * kPi * f0 / fs;
        double mag = (1 - a) / std::sqrt (1 - 2 * a * std::cos (w0) + a * a);
        g = float (std::min (0.99999, g / mag));
        curF0 = f0;
    }
    void setContact (double curvature, double depth = 1.0)
    {
        if (float (curvature) != cCurv) for (int j = 0; j <= 48; ++j) hTab[j] = float (curvature) * float (j * j);
        cCurv = float (curvature); cDepth = float (depth);
    }
    // jawari length modulation: samples of shortening per unit of bridge-side displacement
    void setJawari (double perUnit) { jawDepth = float (perUnit); }
    void setFreq (double f)   // target pitch; applied by ramping the nut delay
    {
        // Tafel: the loss filter's phase delay is complex arithmetic: only redo it when the pitch or loss moves
        // (the sitar calls this for every voice every 16 samples)
        if (f == lastSetF && a == lastSetA && M == lastSetM) return;
        // low power: the loss filters' phase delay changes by ~1e-4 samples over a few cents: keep the last one
        // while the pitch stays within ldTol of where it was computed (tanpura drift, small meend steps)
        if (ldTol > 0 && a == lastSetA && M == lastSetM && std::fabs (f - ldF) < ldTol * ldF)
        {
            lastSetF = f;
            Vtarget = std::clamp (fs / f - 2.0 * M - ldVal, 1.5, double (nsize - 8));
            return;
        }
        lastSetF = f; lastSetA = a; lastSetM = M;
        ldF = f; ldVal = lossDelay (f);
        Vtarget = std::clamp (fs / f - 2.0 * M - ldVal, 1.5, double (nsize - 8));
    }
    double ldTol = 0, ldF = -1, ldVal = 0;
    double lastSetF = -1; float lastSetA = -1; int lastSetM = -1;
    void snapFreq() { V = Vtarget; runInit = false; }

    // start an excitation: a raised-cosine displacement pulse of `widthSamples`, injected at
    // `pos` (0 = bridge, 1 = nut) as a fraction of the rail length
    void pluck (float amp, float widthSamples, float pos, float noiseAmt, Rng& rng)
    {
        exLen = std::clamp (int (widthSamples * OS), 2, 1024);
        exPos = 0; exAmp = amp; exNoise = noiseAmt; rngRef = &rng;
        exAt = std::clamp (int (pos * (M - 2)), 2, M - 3);
    }
    void damp (float extra) { dampG = extra; }   // 1 = none, <1 extra loss per period (release)

    // one host sample. `couple` is injected next to the bridge (sympathetic drive); returns bridge force
    inline float tick (float couple = 0.0f)
    {
        if (OS == 1) return step (couple);
        float a0 = step (couple), a1 = step (0.0f);
        float o = 0.25f * (z1 + 2.0f * a0 + a1);   // [1 2 1]/4 across the pair: simple anti-alias decimation
        z1 = a1;
        return o;
    }
    float level() const { return energy; }
    int railLen() const { return M; }
    bool exciting() const { return exPos < exLen; }

    // Tafel low power: n samples in one go (out = the bridge-end wave, like tick()), `couple` (may be null) the
    // per-sample drive next to the bridge. Same string as step(), but the state lives in registers for the whole
    // run, the nut delay (meend glide, pitch compensation of the wrap) moves every 16 samples instead of every
    // sample, sqrt comes from a table and the barrier has at most liteK contact points.
    int liteK = 1000;
    bool halfRate = false;   // prepared at half the host rate (set before setLoss)
    void runLite (float* out, const float* couple, int n)
    {
        // the nut delay + its interpolation taps: every 32 samples (of this string's rate), the smoothing step()
        // does per sample applied 32 (or however many passed) at a time
        runAcc += n;
        if (runAcc >= 32 || ! runInit)
        {
            const int na = runInit ? runAcc : 1;
            runAcc = 0; runInit = true;
            if (na != runN) { runN = na; runKj = 1.0 - std::pow (1.0 - double (jawAvgK), double (na)); runKv = 1.0 - std::pow (0.998, double (na)); }
            const double kj = runKj, kv = runKv;
            jawAvg += float ((jawS - jawAvg) * kj);
            const float kAvg = kRest - (kRest - kMin) * jawAvg;
            const double comp = kSections * ((1 + kRest) / (1 - kRest) - (1 + kAvg) / (1 - kAvg));
            V += (Vtarget + comp - V) * kv;
            liteI = int (V);
            const float t = float (V - liteI) + 1.0f;
            liteC[0] = -(t - 1) * (t - 2) * (t - 3) / 6.0f;
            liteC[1] = t * (t - 2) * (t - 3) / 2.0f;
            liteC[2] = -t * (t - 1) * (t - 3) / 2.0f;
            liteC[3] = t * (t - 1) * (t - 2) / 6.0f;
        }
        const int Ke = (K > 0 && cDepth > 0) ? std::min (std::min (K, jawariLimit()), liteK) : 0;
        // no wrap of the ring buffers inside this run: plain pointers instead of masked indices
        const int lo = (w - (M - 1)) & mask, lo2 = (nw - liteI - 2) & nmask;
        const bool flat = lo + M + n + 1 < size && lo2 + liteI + n + 3 < nsize && exPos >= exLen;
        if (flat)
        {
            if (couple) { if (Ke > 0) runFlat<true, true> (out, couple, n, Ke, lo, lo2); else runFlat<true, false> (out, couple, n, Ke, lo, lo2); }
            else { if (Ke > 0) runFlat<false, true> (out, couple, n, Ke, lo, lo2); else runFlat<false, false> (out, couple, n, Ke, lo, lo2); }
        }
        else runMasked (out, couple, n, Ke);
    }

private:
    // one run without wrap: R/L index (w - (M-1)) + x is Rp[x], nut index (nw - li - 2) + x is Np[x]
    template <bool Cp, bool Bar>
    void runFlat (float* out, const float* couple, int n, int Ke, int lo, int lo2)
    {
        float* const Rp = R.data() + lo;
        float* const Lp = L.data() + lo;
        float* const Np = nut.data() + lo2;
        const int M1 = M - 1, li = liteI;
        float lpv = lp, hX = hpX, hY = hpY, js = jawS, jy = jawY, en = energy;
        float s0 = apS[0], s1 = apS[1], s2 = apS[2];
        const float gg = -g * dampG, aa = a, oma = 1.0f - a, hr = hpR, jd = jawDepth, jsm = jawSm, cd = 0.5f * cDepth;
        const float c0 = liteC[0], c1 = liteC[1], c2 = liteC[2], c3 = liteC[3];
        const float* const ct = jawTable().c;
        float hloc[49];
        if (Bar) for (int j = 1; j <= Ke; ++j) hloc[j] = hTab[j];
        for (int i = 0; i < n; ++i)
        {
            const float rEnd = Rp[i];
            const float lEnd = Lp[i];
            const float press = std::max (0.0f, -jy);
            const float want = std::min (1.0f, jd * press);
            js += (want - js) * jsm;
            const float k = kRest - (kRest - kMin) * js;
            const float fi = js * 64.0f;
            const int ii = int (fi);
            const float c = ct[ii] + (ct[ii + 1] - ct[ii]) * (fi - float (ii));
            float b = rEnd, y;
            y = -k * b + c * s0; s0 = c * b + k * s0; b = y;
            y = -k * b + c * s1; s1 = c * b + k * s1; b = y;
            y = -k * b + c * s2; s2 = c * b + k * s2; b = y;
            lpv = oma * b + aa * lpv;
            const float hp = lpv - hX + hr * hY; hX = lpv; hY = hp;
            Np[i + li + 2] = lEnd;
            const float nutOut = c0 * Np[i + 3] + c1 * Np[i + 2] + c2 * Np[i + 1] + c3 * Np[i];
            Rp[i + M1 + 1] = -nutOut;
            Lp[i + M1 + 1] = gg * hp;
            if (Cp)
            {
                const float cv = 0.5f * couple[i];
                Rp[i + 3] += cv;
                Lp[i + M1 - 1] += cv;
            }
            if (Bar)
                for (int j = 1; j <= Ke; ++j)
                {
                    float& rr = Rp[i + 1 + j];
                    float& ll = Lp[i + M1 + 1 - j];
                    const float yy = rr + ll;
                    const float h = hloc[j];
                    if (yy < -h)
                    {
                        const float d = (-h - yy) * cd;
                        rr += d; ll += d;
                    }
                }
            jy = Rp[i + 4] + Lp[i + M1 - 2];
            en = en * 0.9995f + 0.0005f * rEnd * rEnd;
            out[i] = rEnd;
        }
        w += n; nw += n;
        lp = lpv; hpX = hX; hpY = hY; jawS = js < 1e-9f ? 0.0f : js; jawY = jy; energy = en < 1e-30f ? 0.0f : en;
        apS[0] = s0; apS[1] = s1; apS[2] = s2;
    }

    // the general run (the ring buffers wrap inside it, or a pluck is being injected)
    void runMasked (float* out, const float* couple, int n, int Ke)
    {
        float* const Rb = R.data();
        float* const Lb = L.data();
        float* const Nb = nut.data();
        const int msk = mask, nmsk = nmask, M1 = M - 1, M3 = M - 3, M4 = M - 4, li = liteI;
        int wi = w, nwi = nw;
        float lpv = lp, hX = hpX, hY = hpY, js = jawS, jy = jawY, en = energy;
        float s0 = apS[0], s1 = apS[1], s2 = apS[2];
        const float gg = -g * dampG, aa = a, oma = 1.0f - a, hr = hpR, jd = jawDepth, jsm = jawSm, cd = 0.5f * cDepth;
        const float c0 = liteC[0], c1 = liteC[1], c2 = liteC[2], c3 = liteC[3];
        const float* const ct = jawTable().c;
        float hloc[49];
        for (int j = 1; j <= Ke; ++j) hloc[j] = hTab[j];
        for (int i = 0; i < n; ++i)
        {
            const float rEnd = Rb[(wi - M1) & msk];
            const float lEnd = Lb[(wi - M1) & msk];
            const float press = std::max (0.0f, -jy);
            const float want = std::min (1.0f, jd * press);
            js += (want - js) * jsm;
            const float k = kRest - (kRest - kMin) * js;
            const float fi = js * 64.0f;
            const int ii = int (fi);
            const float c = ct[ii] + (ct[ii + 1] - ct[ii]) * (fi - float (ii));
            float b = rEnd, y;
            y = -k * b + c * s0; s0 = c * b + k * s0; b = y;
            y = -k * b + c * s1; s1 = c * b + k * s1; b = y;
            y = -k * b + c * s2; s2 = c * b + k * s2; b = y;
            lpv = oma * b + aa * lpv;
            const float hp = lpv - hX + hr * hY; hX = lpv; hY = hp;
            Nb[nwi & nmsk] = lEnd;
            const float nutOut = c0 * Nb[(nwi - li + 1) & nmsk] + c1 * Nb[(nwi - li) & nmsk] + c2 * Nb[(nwi - li - 1) & nmsk] + c3 * Nb[(nwi - li - 2) & nmsk];
            ++nwi;
            ++wi;
            Rb[wi & msk] = -nutOut;
            Lb[wi & msk] = gg * hp;
            if (exPos < exLen)
            {
                const float ph = float (exPos) / float (exLen);
                float e = exAmp * 0.5f * (1.0f - std::cos (2.0f * float (kPi) * ph));
                if (exNoise > 0 && rngRef) e += exAmp * exNoise * rngRef->next() * (1.0f - ph);
                Rb[(wi - (M1 - exAt)) & msk] += 0.5f * e;
                Lb[(wi - exAt) & msk] += 0.5f * e;
                ++exPos;
            }
            if (couple)
            {
                const float cv = 0.5f * couple[i];
                Rb[(wi - M3) & msk] += cv;
                Lb[(wi - 2) & msk] += cv;
            }
            for (int j = 1; j <= Ke; ++j)
            {
                float& rr = Rb[(wi - (M1 - j)) & msk];
                float& ll = Lb[(wi - j) & msk];
                const float yy = rr + ll;
                const float h = hloc[j];
                if (yy < -h)
                {
                    const float d = (-h - yy) * cd;
                    rr += d; ll += d;
                }
            }
            jy = Rb[(wi - M4) & msk] + Lb[(wi - 3) & msk];
            en = en * 0.9995f + 0.0005f * rEnd * rEnd;
            out[i] = rEnd;
        }
        w = wi; nw = nwi; lp = lpv; hpX = hX; hpY = hY; jawS = js < 1e-9f ? 0.0f : js; jawY = jy; energy = en < 1e-30f ? 0.0f : en;
        apS[0] = s0; apS[1] = s1; apS[2] = s2;
    }

    float z1 = 0;
    inline float step (float couple)
    {
        // the wrapped string is shorter; lengthen the nut side by the average wrap so the settled
        // pitch stays on the shruti (the attack keeps its brief, real sharpness)
        jawAvg += (jawS - jawAvg) * jawAvgK;
        float kAvg = kRest - (kRest - kMin) * jawAvg;
        double comp = kSections * ((1 + kRest) / (1 - kRest) - (1 + kAvg) / (1 - kAvg));
        V += (Vtarget + comp - V) * 0.002;   // smooth nut motion (meend glides)
        const float rEnd = R[(w - (M - 1)) & mask];
        const float lEnd = L[(w - (M - 1)) & mask];
        // bridge: passive curved-bridge termination (Pierce & Van Duyne). A chain of normalised
        // lattice allpasses whose pole follows how hard the string presses into the bridge: the
        // effective length shortens while it wraps onto the curve. Each step is a rotation, so the
        // termination can never add energy, however fast it is modulated.
        float press = std::max (0.0f, -jawY);
        float want = std::min (1.0f, jawDepth * press);
        jawS += (want - jawS) * jawSm;
        float k = kRest - (kRest - kMin) * jawS;
        float c = std::sqrt (1.0f - k * k);
        float bOut = rEnd;
        for (int i = 0; i < kSections; ++i)
        {
            float y = -k * bOut + c * apS[i];
            apS[i] = c * bOut + k * apS[i];
            bOut = y;
        }
        lp = (1 - a) * bOut + a * lp;
        float hp = lp - hpX + hpR * hpY; hpX = lp; hpY = hp;   // a fixed-end string carries no DC
        float lIn = -g * dampG * hp;
        // nut: variable fractional delay + inversion
        nut[nw & nmask] = lEnd;
        float nutOut = lagrangeRead (nut.data(), nmask, nw, V);
        ++nw;
        float rIn = -nutOut;
        ++w;
        R[w & mask] = rIn;
        L[w & mask] = lIn;

        // excitation pulse
        if (exPos < exLen)
        {
            float ph = float (exPos) / float (exLen);
            float e = exAmp * 0.5f * (1.0f - std::cos (2.0f * float (kPi) * ph));
            if (exNoise > 0 && rngRef) e += exAmp * exNoise * rngRef->next() * (1.0f - ph);
            R[(w - (M - 1 - exAt)) & mask] += 0.5f * e;
            L[(w - exAt) & mask] += 0.5f * e;
            ++exPos;
        }
        if (couple != 0.0f)
        {
            R[(w - (M - 3)) & mask] += 0.5f * couple;
            L[(w - 2) & mask] += 0.5f * couple;
        }
        // jawari: distributed one-sided barrier near the bridge
        if (K > 0 && cDepth > 0)
        {
            // Tafel overload guard: the far end of the barrier (where contact is rarest) is dropped first
            const int Ke = std::min (K, jawariLimit());
            for (int j = 1; j <= Ke; ++j)
            {
                float& rr = R[(w - (M - 1 - j)) & mask];
                float& ll = L[(w - j) & mask];
                float y = rr + ll;
                float h = cCurv * float (j * j);
                if (y < -h)
                {
                    float d = (-h - y) * 0.5f * cDepth;
                    rr += d; ll += d;
                }
            }
        }
        jawY = R[(w - (M - 4)) & mask] + L[(w - 3) & mask];
        energy = energy * (1.0f - 0.00025f * OS * 0 - (OS == 1 ? 0.0005f : 0.00025f)) + (OS == 1 ? 0.0005f : 0.00025f) * rEnd * rEnd;
        return rEnd;
    }

    double lossDelay (double f) const
    {
        // phase delay of the loop filters at f: one-pole lowpass + in-loop DC blocker (negative delay)
        double wv = 2 * kPi * f / fs;
        std::complex<double> z1 = std::polar (1.0, -wv);
        std::complex<double> H = ((1.0 - double (a)) / (1.0 - double (a) * z1));
        std::complex<double> ap = (-double (kRest) + z1) / (1.0 - double (kRest) * z1);   // resting bridge
        for (int i = 0; i < kSections; ++i) H *= ap;
        return -std::arg (H) / wv;
    }
    double fs = 48000;
    std::vector<float> R, L, nut;
public:
    void touchMem() const { touchVec (R); touchVec (L); touchVec (nut); }
private:
    int size = 0, mask = 0, nsize = 0, nmask = 0, w = 0, nw = 0;
    int M = 64, K = 0;
    double V = 4, Vtarget = 4, curF0 = 100;
    float a = 0.2f, g = 0.999f, lp = 0, dampG = 1.0f, hpX = 0, hpY = 0, hpR = 0.9996f;
    float cCurv = 0.001f, cDepth = 1.0f;
    // curved-bridge length modulation (Valimaki / Siddiq style): bridge delay shortens while the
    // string presses into the bridge
    static constexpr int kSections = 3;
    static constexpr float kRest = 0.3f, kMin = -0.7f;
    float apS[kSections] {};
    float jawDepth = 0.0f, jawY = 0.0f, jawS = 0, jawSm = 0.2f, jawAvg = 0, jawAvgK = 0.0003f;
    int runN = -1, runAcc = 0;
    bool runInit = false;
    double runKj = 0, runKv = 0;   // per-run smoothing for runs of runN samples
    float hTab[49] {};
    int liteI = 4;
    float liteC[4] = { 0, 1, 0, 0 };
    int exPos = 0, exLen = 0, exAt = 4;
    float exAmp = 0, exNoise = 0;
    Rng* rngRef = nullptr;
    float energy = 0;
};

// Plain sympathetic string (single delay loop): used for the taraf
class SympString
{
public:
    void prepare (double sampleRate, double lowestHz)
    {
        fs = sampleRate;
        size = nextPow2 (int (fs / lowestHz) + 64); mask = size - 1;
        buf.assign ((size_t) size, 0.0f); w = 0; lp = 0;
    }
    void tune (double f, double t60, double bright)
    {
        a = float (std::clamp (0.6 - 0.55 * bright, 0.02, 0.7));
        double wv = 2 * kPi * f / fs;
        double ld = std::atan2 (a * std::sin (wv), 1 - a * std::cos (wv)) / wv;
        D = std::clamp (fs / f - ld, 2.0, double (size - 8));
        double mag = (1 - a) / std::sqrt (1 - 2 * a * std::cos (wv) + a * a);
        g = float (std::min (0.99995, std::pow (10.0, -3.0 / (t60 * f)) / mag));
        // Tafel: the delay is fixed between tunings: the Lagrange taps once here, not every sample
        const double d = D - 1.0;
        di = int (d);
        const float t = float (d - di) + 1.0f;
        h[0] = -(t - 1) * (t - 2) * (t - 3) / 6.0f;
        h[1] = t * (t - 2) * (t - 3) / 2.0f;
        h[2] = -t * (t - 1) * (t - 3) / 2.0f;
        h[3] = t * (t - 1) * (t - 2) / 6.0f;
        // low power: the same loop delay D as Thiran allpass: x[w - tN] .. x[w - tN - 1] with delta in [0.5, 1.5)
        tN = int (d - 0.5);
        const double delta = d - tN;
        tC = float ((1.0 - delta) / (1.0 + delta));
    }
    inline float tick (float in)
    {
        const float* b = buf.data();
        const float d = h[0] * b[(w - di + 1) & mask] + h[1] * b[(w - di) & mask] + h[2] * b[(w - di - 1) & mask] + h[3] * b[(w - di - 2) & mask];
        lp = (1 - a) * d + a * lp;
        float y = in + g * lp;
        buf[(++w) & mask] = y;
        return y;
    }
    // Tafel low power: n samples with the state in registers, ADDED to out. The fractional delay is a first-order
    // Thiran allpass (2 taps, flat magnitude) instead of the 4-tap Lagrange; env follows sum |y| once per run (the
    // taraf meter / wake level), gain fades the string in or out (the guard thinning the taraf).
    void runLite (const float* in, float* out, int n, float gain0, float gain1, float& env, float envDecay)
    {
        float* const b = buf.data();
        const int m = mask, d0 = tN;
        int wi = w;
        float lpv = lp, ap = tAp, sum = 0;
        const float aa = a, oma = 1.0f - a, gg = g, c = tC;
        if (gain0 == 1.0f && gain1 == 1.0f)
            for (int i = 0; i < n; ++i)
            {
                const float x0 = b[(wi - d0) & m], x1 = b[(wi - d0 - 1) & m];
                const float d = c * (x0 - ap) + x1;
                ap = d;
                lpv = oma * d + aa * lpv;
                const float y = in[i] + gg * lpv;
                b[(++wi) & m] = y;
                sum += std::fabs (y);
                out[i] += y;
            }
        else
        {
            const float dg = (gain1 - gain0) / float (std::max (1, n));
            float gn = gain0;
            for (int i = 0; i < n; ++i)
            {
                const float x0 = b[(wi - d0) & m], x1 = b[(wi - d0 - 1) & m];
                const float d = c * (x0 - ap) + x1;
                ap = d;
                lpv = oma * d + aa * lpv;
                const float y = in[i] + gg * lpv;
                b[(++wi) & m] = y;
                gn += dg;
                const float o = y * gn;
                sum += std::fabs (o);
                out[i] += o;
            }
        }
        w = wi; lp = lpv; tAp = std::fabs (ap) < 1e-30f ? 0.0f : ap;
        env = env * envDecay + 0.02f * sum;
    }
    void reset() { std::fill (buf.begin(), buf.end(), 0.0f); lp = 0; }
private:
    double fs = 48000, D = 100;
    std::vector<float> buf;
public:
    void touchMem() const { touchVec (buf); }
private:
    int size = 0, mask = 0, w = 0, di = 99, tN = 99;
    float a = 0.3f, g = 0.999f, lp = 0, h[4] = { 0, 1, 0, 0 }, tC = 0, tAp = 0;
};

// 8-line feedback delay network with Householder mixing and per-line damping
class FdnReverb
{
public:
    // halfRate (Tafel low power): the same room run at fs/2 by processHalf() (the tail is damped above ~5 kHz anyway)
    void prepare (double sampleRate, bool halfRate = false)
    {
        half = halfRate;
        fs = halfRate ? sampleRate * 0.5 : sampleRate;
        static const int base[8] = { 1103, 1307, 1499, 1637, 1871, 2063, 2309, 2539 };
        for (int i = 0; i < 8; ++i)
        {
            int n = int (base[i] * fs / 48000.0 * 1.6) + 8;
            lines[(size_t) i].assign ((size_t) nextPow2 (n + 8), 0.0f);
        }
        pre.assign ((size_t) nextPow2 (int (fs * 0.05) + 8), 0.0f);
        setSize (0.5f);
        reset();
    }
    void setSize (float s)
    {
        static const int base[8] = { 1103, 1307, 1499, 1637, 1871, 2063, 2309, 2539 };
        float scale = 0.55f + 1.0f * s;
        double t60 = 0.8 + 3.2 * s;
        for (int i = 0; i < 8; ++i)
        {
            len[i] = int (base[i] * fs / 48000.0 * scale);
            gain[i] = float (std::pow (10.0, -3.0 * len[i] / (fs * t60)));
        }
        damp = 0.35f + 0.25f * (1 - s);
        if (half) damp *= damp;   // the same damping cutoff at half the rate
    }
    // half rate: pairs of input samples averaged in, the output linearly interpolated back up (n even)
    void processHalf (const float* inL, const float* inR, float* outL, float* outR, int n)
    {
        float* lb[8];
        int lm[8];
        for (int k = 0; k < 8; ++k) { lb[k] = lines[(size_t) k].data(); lm[k] = int (lines[(size_t) k].size()) - 1; }
        float* const pb = pre.data();
        const int pm = int (pre.size()) - 1, pd = int (fs * 0.018);
        const float dmp = damp;
        int i = 0;
        for (; i + 1 < n; i += 2)
        {
            // x sqrt2: half as many input samples carry the same power into a tail that is half as many samples long
            // (the same arithmetic as process(), the line pointers hoisted)
            pb[pw & pm] = 0.5f * (0.7071f * (inL[i] + inL[i + 1]) + 0.7071f * (inR[i] + inR[i + 1]));
            const float x = pb[(pw - pd) & pm];
            ++pw;
            float o[8], sm = 0;
            for (int k = 0; k < 8; ++k)
            {
                const float v = lb[k][(wp[k] - len[k]) & lm[k]];
                lpz[k] = v + dmp * (lpz[k] - v);
                o[k] = lpz[k] * gain[k];
                sm += o[k];
            }
            sm *= 0.25f;
            for (int k = 0; k < 8; ++k) lb[k][(++wp[k]) & lm[k]] = o[k] - sm + ((k & 1) ? x : -x) * 0.35f;
            const float l = 0.6f * (o[0] - o[2] + o[4] - o[6]), r = 0.6f * (o[1] - o[3] + o[5] - o[7]);
            outL[i] = 0.5f * (hl + l); outR[i] = 0.5f * (hr + r);
            outL[i + 1] = l; outR[i + 1] = r;
            hl = l; hr = r;
        }
        if (i < n) { outL[i] = hl; outR[i] = hr; }   // odd run: hold
    }
    void process (float inL, float inR, float& outL, float& outR)
    {
        int pm = int (pre.size()) - 1;
        pre[(size_t) (pw & pm)] = 0.5f * (inL + inR);
        float x = pre[(size_t) ((pw - int (fs * 0.018)) & pm)];
        ++pw;
        float o[8], s = 0;
        for (int i = 0; i < 8; ++i)
        {
            auto& b = lines[(size_t) i];
            int m = int (b.size()) - 1;
            float v = b[(size_t) ((wp[i] - len[i]) & m)];
            lpz[i] = v + damp * (lpz[i] - v);
            o[i] = lpz[i] * gain[i];
            s += o[i];
        }
        s *= 0.25f;   // Householder: y = x - 2/N * sum
        for (int i = 0; i < 8; ++i)
        {
            auto& b = lines[(size_t) i];
            int m = int (b.size()) - 1;
            float inj = (i & 1) ? x : -x;
            b[(size_t) ((++wp[i]) & m)] = o[i] - s + inj * 0.35f;
        }
        outL = 0.6f * (o[0] - o[2] + o[4] - o[6]);
        outR = 0.6f * (o[1] - o[3] + o[5] - o[7]);
    }
    void reset()
    {
        for (auto& l : lines) std::fill (l.begin(), l.end(), 0.0f);
        std::fill (pre.begin(), pre.end(), 0.0f);
        for (int i = 0; i < 8; ++i) { lpz[i] = 0; wp[i] = 0; }
        pw = 0; hl = hr = 0;
    }
private:
    double fs = 48000;
    std::array<std::vector<float>, 8> lines;
    std::vector<float> pre;
public:
    void touchMem() const { for (auto& l : lines) touchVec (l); touchVec (pre); }
private:
    int len[8] {}, wp[8] {}, pw = 0;
    float gain[8] {}, lpz[8] {}, damp = 0.4f, hl = 0, hr = 0;
    bool half = false;
};
} // namespace tantri

namespace tantri
{
// Stereo-linked look-ahead peak limiter. The gain needed for the loudest sample in the next
// `look` samples is reached before that sample leaves the delay line, so the output never
// exceeds the ceiling and nothing is ever clipped or saturated.
class Limiter
{
public:
    void prepare (double fs, double lookMs = 1.5, double releaseMs = 150.0, float ceilingDb = -1.0f)
    {
        look = std::max (8, int (fs * lookMs * 0.001));
        size = nextPow2 (look + 4); mask = size - 1;
        dl[0].assign ((size_t) size, 0.0f); dl[1].assign ((size_t) size, 0.0f);
        pk.assign ((size_t) size, 0.0f);
        dqIdx.assign ((size_t) size, 0); dqHead = dqTail = 0;
        ceiling = std::pow (10.0f, ceilingDb / 20.0f);
        atk = 1.0f - std::exp (-5.0f / float (look));
        rel = 1.0f - float (std::exp (-1.0 / (fs * releaseMs * 0.001)));
        g = 1.0f; w = 0; minGain = 1.0f; lastOver = -1000000; dqLive = false;
    }
    int latency() const { return look; }
    inline void process (float& l, float& r)
    {
        float a = std::max (std::fabs (l), std::fabs (r));
        dl[0][(size_t) (w & mask)] = l; dl[1][(size_t) (w & mask)] = r; pk[(size_t) (w & mask)] = a;
        // Tafel: while nothing in the window is over the ceiling the target is simply 1: skip the deque. When a
        // loud sample arrives, rebuild the deque from the window and run it until the window is clear again.
        if (a > ceiling) lastOver = w;
        float target = 1.0f;
        if (w - lastOver <= look)
        {
            if (! dqLive)
            {
                dqHead = dqTail = 0;
                for (int k = w - look; k <= w; ++k)
                {
                    const float v = pk[(size_t) (k & mask)];
                    while (dqTail != dqHead && pk[(size_t) (dqIdx[(size_t) ((dqTail - 1) & mask)] & mask)] <= v) --dqTail;
                    dqIdx[(size_t) (dqTail & mask)] = k; ++dqTail;
                }
                dqLive = true;
            }
            else
            {
                // sliding max over the last look+1 samples (monotonic deque of indices)
                while (dqTail != dqHead && pk[(size_t) (dqIdx[(size_t) ((dqTail - 1) & mask)] & mask)] <= a) --dqTail;
                dqIdx[(size_t) (dqTail & mask)] = w; ++dqTail;
            }
            while (dqIdx[(size_t) (dqHead & mask)] <= w - look - 1) ++dqHead;
            float peak = pk[(size_t) (dqIdx[(size_t) (dqHead & mask)] & mask)];
            target = peak > ceiling ? ceiling / peak : 1.0f;
        }
        else dqLive = false;
        g += (target - g) * (target < g ? atk : rel);
        int rd = (w - look) & mask;
        ++w;
        l = dl[0][(size_t) rd] * g; r = dl[1][(size_t) rd] * g;
        // the ramp above lands within 0.7 % of the target in time; this catches that remainder
        float o = std::max (std::fabs (l), std::fabs (r));
        if (o > ceiling) { float s = ceiling / o; l *= s; r *= s; }
        minGain = std::min (minGain, g);
    }
    float takeMinGain() { float m = minGain; minGain = 1.0f; return m; }
    // Tafel low power: a whole run. While nothing in it (or in the look-ahead window) is over the ceiling and the
    // gain has recovered, the samples only pass through the delay line; otherwise process() per sample.
    void processBlock (float* l, float* r, int n)
    {
        float pkn = 0;
        for (int i = 0; i < n; ++i) pkn = std::max (pkn, std::max (std::fabs (l[i]), std::fabs (r[i])));
        if (pkn > ceiling || g < 0.99999f || dqLive || w - lastOver <= look + n)
        {
            for (int i = 0; i < n; ++i) process (l[i], r[i]);
            return;
        }
        g = 1.0f;
        for (int i = 0; i < n; ++i)
        {
            const int wi = int (w & mask), rd = int ((w - look) & mask);
            dl[0][(size_t) wi] = l[i]; dl[1][(size_t) wi] = r[i]; pk[(size_t) wi] = std::max (std::fabs (l[i]), std::fabs (r[i]));
            ++w;
            l[i] = dl[0][(size_t) rd]; r[i] = dl[1][(size_t) rd];
        }
    }
    int lastOver = -1000000; bool dqLive = false;
private:
    std::vector<float> dl[2], pk;
public:
    void touchMem() const { touchVec (dl[0]); touchVec (dl[1]); touchVec (pk); touchVec (dqIdx); }
private:
    std::vector<int64_t> dqIdx;
    int64_t w = 0, dqHead = 0, dqTail = 0;
    int look = 72, size = 128, mask = 127;
    float ceiling = 0.89f, atk = 0.1f, rel = 0.001f, g = 1.0f, minGain = 1.0f;
};

// The same look-ahead ceiling for many channels (Ambisonics): one gain for all of them, taken from
// the loudest, so the spatial image never tilts while it limits
class LimiterN
{
public:
    void prepare (double fs, int channels, double lookMs = 1.5, double releaseMs = 150.0, float ceilingDb = -1.0f)
    {
        nch = std::max (1, channels);
        look = std::max (8, int (fs * lookMs * 0.001));
        size = nextPow2 (look + 4); mask = size - 1;
        dl.assign ((size_t) (size * nch), 0.0f);
        pk.assign ((size_t) size, 0.0f);
        dqIdx.assign ((size_t) size, 0); dqHead = dqTail = 0;
        ceiling = std::pow (10.0f, ceilingDb / 20.0f);
        atk = 1.0f - std::exp (-5.0f / float (look));
        rel = 1.0f - float (std::exp (-1.0 / (fs * releaseMs * 0.001)));
        g = 1.0f; w = 0; minGain = 1.0f;
    }
    int latency() const { return look; }
    int channels() const { return nch; }
    // x[c] for c < n (n <= channels()), in place
    inline void process (float* const* x, int n, int i)
    {
        float a = 0;
        const int base = (int) ((w & mask) * nch);
        for (int c = 0; c < nch; ++c)
        {
            const float v = c < n ? x[c][i] : 0.0f;
            dl[(size_t) (base + c)] = v;
            a = std::max (a, std::fabs (v));
        }
        pk[(size_t) (w & mask)] = a;
        while (dqTail != dqHead && pk[(size_t) (dqIdx[(size_t) ((dqTail - 1) & mask)] & mask)] <= a) --dqTail;
        dqIdx[(size_t) (dqTail & mask)] = w; ++dqTail;
        while (dqIdx[(size_t) (dqHead & mask)] <= w - look - 1) ++dqHead;
        float peak = pk[(size_t) (dqIdx[(size_t) (dqHead & mask)] & mask)];
        float target = peak > ceiling ? ceiling / peak : 1.0f;
        g += (target - g) * (target < g ? atk : rel);
        const int rd = (int) (((w - look) & mask) * nch);
        ++w;
        float o = 0;
        for (int c = 0; c < n; ++c) { x[c][i] = dl[(size_t) (rd + c)] * g; o = std::max (o, std::fabs (x[c][i])); }
        if (o > ceiling) { float s = ceiling / o; for (int c = 0; c < n; ++c) x[c][i] *= s; }
        minGain = std::min (minGain, g);
    }
    float takeMinGain() { float m = minGain; minGain = 1.0f; return m; }
private:
    std::vector<float> dl, pk;
    std::vector<int64_t> dqIdx;
    int64_t w = 0, dqHead = 0, dqTail = 0;
    int look = 72, size = 128, mask = 127, nch = 2;
    float ceiling = 0.89f, atk = 0.1f, rel = 0.001f, g = 1.0f, minGain = 1.0f;
};
} // namespace tantri
