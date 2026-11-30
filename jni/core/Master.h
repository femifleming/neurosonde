// Master output chain: Quell (resonance suppressor, after ~/poppsphere-bundle/quell, soft mode)
// -> glue compressor -> tone tilt -> look-ahead limiter. Runs on the audio thread at the end of every block.
//
// Quell on the tablet: STFT N=1024, hop 256, sqrt-Hann analysis + synthesis. Per bin: power (L/R linked),
// log-width spectral envelope (two box passes), excess above it through Quell's soft knee, smoothed across
// frequency (Detail) and time (attack/release per bin, faster up high), scaled by depth, clamped to max cut,
// applied as a zero-phase gain (smooth so time aliasing stays far below audibility).
#pragma once
#include "Dsp.h"
#include <atomic>

namespace tf
{
struct QuellLite
{
    static constexpr int N = 1024, H = 256, B = N / 2 + 1;
    RealFFT fft;
    float win[N];
    float inRing[2][N] = {}, outAcc[2][N * 2] = {};
    int ringPos = 0, since = 0, accPos = 0;
    float spec[2][N + 2], frame[N], L[B], P[2][B], env[B], tmp[B], tmp2[B], red[B], gain[B];
    int envHalf[B], smHalf[B];
    float tA[B], tR[B], cA[B], cR[B]; // per-bin attack / release times and their per-hop coefficients
    double prefix[B + 1];
    float depth = 5, detail = 5, attack = 5, release = 5, mix = 1, maxCut = 18;
    float lastD = -1, lastA = -1, lastR = -1;
    float meter = 0; // max reduction dB (this frame)
    float meterBand[16] = {}; // reduction per 16 log bands for the UI

    void init()
    {
        fft.init(N);
        for (int i = 0; i < N; ++i) win[i] = std::sqrt(0.5f - 0.5f * std::cos(kTwoPi * ((float)i + 0.5f) / (float)N));
        for (int k = 0; k < B; ++k) red[k] = 0;
        tables();
    }

    void tables()
    {
        lastD = detail; lastA = attack; lastR = release;
        const float d = clampf(detail / 10.0f, 0, 1);
        for (int k = 0; k < B; ++k)
        {
            const float f = std::max(43.0f, (float)k * 44100.0f / N);
            const float envOct = std::pow(2.0f, lerp(std::log2(1.2f), std::log2(0.3f), d));
            const float smOct = std::pow(2.0f, lerp(std::log2(0.5f), std::log2(1.0f / 30.0f), d));
            auto halfBins = [&](float oct) { return (float)k * (std::pow(2.0f, oct * 0.5f) - 1.0f); };
            envHalf[k] = clampi((int)std::round(halfBins(envOct) + 2.0f), 1, B - 1);
            smHalf[k] = clampi((int)std::round(halfBins(smOct)), 0, B - 1);
            const float ff = clampf(f, 30.0f, 20000.0f);
            tA[k] = 0.0006f * std::pow(2.0f, attack * 0.75f) * std::pow(1000.0f / ff, 0.35f);
            tR[k] = 0.006f * std::pow(2.0f, release * 0.72f) * std::pow(1000.0f / ff, 0.3f);
            const float hopSec = (float)H / 44100.0f;
            cA[k] = 1.0f - std::exp(-hopSec / tA[k]);
            cR[k] = 1.0f - std::exp(-hopSec / tR[k]);
        }
    }

    void smooth(const float* in, float* out, const int* half)
    {
        prefix[0] = 0;
        for (int k = 0; k < B; ++k) prefix[k + 1] = prefix[k] + in[k];
        for (int k = 0; k < B; ++k)
        {
            const int h = half[k], a = std::max(0, k - h), b = std::min(B, k + h + 1);
            out[k] = (float)((prefix[b] - prefix[a]) / (double)(b - a));
        }
    }

    void doFrame()
    {
        if (detail != lastD || attack != lastA || release != lastR) tables();
        const float norm = 4.0f / (float)N;
        for (int c = 0; c < 2; ++c)
        {
            for (int i = 0; i < N; ++i) frame[i] = inRing[c][(ringPos + i) & (N - 1)] * win[i];
            fft.forward(frame, spec[c]);
            for (int k = 0; k < B; ++k)
            {
                const float re = spec[c][2 * k] * norm, im = spec[c][2 * k + 1] * norm;
                P[c][k] = re * re + im * im;
            }
        }
        for (int k = 0; k < B; ++k) L[k] = 10.0f * std::log10(0.5f * (P[0][k] + P[1][k]) + 1e-12f);
        smooth(L, tmp, envHalf);
        smooth(tmp, env, envHalf);
        const float depthN = depth / 10.0f;
        for (int k = 0; k < B; ++k)
        {
            const float x = (L[k] - env[k]) - 2.5f;
            const float knee = x > 3.0f ? x : (x < -3.0f ? 0.0f : (x + 3.0f) * (x + 3.0f) / 12.0f);
            float r = knee * depthN * 1.1f;
            if (L[k] < -100.0f || k < 2) r = 0;
            tmp[k] = r;
        }
        smooth(tmp, tmp2, smHalf);
        smooth(tmp2, tmp, smHalf);
        float mx = 0;
        for (int k = 0; k < B; ++k)
        {
            red[k] += (tmp[k] - red[k]) * (tmp[k] > red[k] ? cA[k] : cR[k]);
            const float rr = std::min(maxCut, red[k]);
            if (rr > mx && k > 2) mx = rr;
            gain[k] = 1.0f - mix + mix * (rr == 0.0f ? 1.0f : dbToGain(-rr)); // dbToGain(0) is 1
        }
        meter = mx;
        for (int b = 0; b < 16; ++b)
        {
            const int k0 = (int)(2.0f * std::pow(256.0f, b / 16.0f)), k1 = (int)(2.0f * std::pow(256.0f, (b + 1) / 16.0f));
            float m = 0;
            for (int k = k0; k <= std::min(B - 1, k1); ++k) m = std::max(m, std::min(maxCut, red[k]) * mix);
            meterBand[b] = m;
        }
        // synthesis: gain * spectrum, inverse, sqrt-Hann, overlap-add (sqrt-hann^2 at 4x overlap sums to 2)
        for (int c = 0; c < 2; ++c)
        {
            float* s = spec[c];
            for (int k = 0; k < B; ++k) { s[2 * k] *= gain[k]; s[2 * k + 1] *= gain[k]; }
            fft.inverse(s, frame);
            for (int i = 0; i < N; ++i) outAcc[c][(accPos + i) & (2 * N - 1)] += frame[i] * win[i] * 0.5f;
        }
    }

    // in place, latency N samples
    void process(float* l, float* r, int n)
    {
        for (int i = 0; i < n; ++i)
        {
            inRing[0][ringPos] = l[i];
            inRing[1][ringPos] = r[i];
            ringPos = (ringPos + 1) & (N - 1);
            float& a = outAcc[0][accPos];
            float& b = outAcc[1][accPos];
            l[i] = a; r[i] = b;
            a = 0; b = 0;
            accPos = (accPos + 1) & (2 * N - 1);
            if (++since >= H)
            {
                since = 0;
                // frame covers the last N inputs; its output starts at accPos (emitted from now on)
                doFrame();
            }
        }
    }
};

struct Glue // RMS bus compressor, gentle
{
    float env = 0, gr = 1, amount = 0.3f;
    float grDb = 0;
    void process(float* l, float* r, int n)
    {
        const float thrDb = -10.0f - 14.0f * amount, ratio = 1.5f + 2.5f * amount;
        const float aA = 1.0f - std::exp(-1.0f / (0.010f * 44100.0f)), aR = 1.0f - std::exp(-1.0f / (0.180f * 44100.0f));
        const float makeup = dbToGain(amount * 4.0f);
        float worst = 0;
        for (int i = 0; i < n; ++i)
        {
            const float x = 0.5f * (l[i] * l[i] + r[i] * r[i]);
            env += (x - env) * (x > env ? aA : aR);
            const float db = 10.0f * std::log10(env + 1e-12f);
            const float over = db - thrDb;
            const float target = over > 0 ? dbToGain(-over * (1.0f - 1.0f / ratio)) : 1.0f;
            gr += (target - gr) * 0.002f;
            l[i] *= gr * makeup; r[i] *= gr * makeup;
            worst = std::max(worst, -gainToDb(gr));
        }
        grDb = worst;
    }
};

struct Limiter // 64-sample look-ahead peak limiter, ceiling in dB
{
    static constexpr int LA = 64, QN = LA + 1;
    float dl[2][LA] = {}, g = 1;
    int pos = 0;
    float ceiling = -0.5f, grDb = 0;
    // the minimum gain needed over the last LA samples, as a monotonic queue: the same value the old per-sample scan
    // of all LA needs gave (the window starts as LA zeros, as that scan's hold[] did), at O(1) a sample
    float qv[QN] = { 0.0f };
    int64_t qi[QN] = { -1 }, t = 0;
    int qh = 0, qn = 1;
    void process(float* l, float* r, int n)
    {
        const float c = dbToGain(ceiling);
        const float rel = 1.0f - std::exp(-1.0f / (0.08f * 44100.0f));
        float gmin = 1.0f;
        for (int i = 0; i < n; ++i)
        {
            const float pk = std::max(std::fabs(l[i]), std::fabs(r[i]));
            const float need = pk > c ? c / pk : 1.0f;
            while (qn > 0 && qv[(qh + qn - 1) % QN] >= need) --qn;
            qv[(qh + qn) % QN] = need; qi[(qh + qn) % QN] = t; ++qn;
            while (qi[qh] <= t - LA) { qh = (qh + 1) % QN; --qn; }
            ++t;
            const float mn = std::min(1.0f, qv[qh]);
            if (mn < g) g += (mn - g) * 0.25f; // fast ramp down within the look-ahead
            else g += (mn - g) * rel;
            const float ol = dl[0][pos], orr = dl[1][pos];
            dl[0][pos] = l[i]; dl[1][pos] = r[i];
            pos = (pos + 1) % LA;
            float yl = ol * g, yr = orr * g;
            yl = clampf(yl, -c, c); yr = clampf(yr, -c, c); // safety: never above the ceiling
            l[i] = yl; r[i] = yr;
            gmin = std::min(gmin, g);
        }
        grDb = std::max(0.0f, -gainToDb(gmin)); // = the most reduction this block (gainToDb is monotonic)
    }
};

struct MasterChain
{
    QuellLite quell;
    Glue glue;
    Limiter lim;
    Biquad tiltLo[2], tiltHi[2];
    float lastTilt = 999;
    bool quellOn = true;
    void init() { quell.init(); }
    // params: volume dB, quell on, depth, detail, attack, release, mix, glue, tilt(-1..1), ceiling
    void process(float* l, float* r, int n, float volDb, bool qOn, float tilt, bool glueOn, bool limOn)
    {
        if (qOn) quell.process(l, r, n);
        else quell.meter = 0;
        if (tilt != lastTilt)
        {
            lastTilt = tilt;
            for (int c = 0; c < 2; ++c) { tiltLo[c].lowshelf(250.0f, -tilt * 4.0f); tiltHi[c].highshelf(4000.0f, tilt * 4.0f); }
        }
        if (std::fabs(tilt) > 0.001f)
            for (int i = 0; i < n; ++i)
            {
                l[i] = tiltHi[0].tick(tiltLo[0].tick(l[i]));
                r[i] = tiltHi[1].tick(tiltLo[1].tick(r[i]));
            }
        if (glueOn) glue.process(l, r, n);
        else glue.grDb = 0;
        const float v = dbToGain(volDb);
        for (int i = 0; i < n; ++i) { l[i] *= v; r[i] *= v; }
        if (limOn) lim.process(l, r, n);
        else
        {
            lim.grDb = 0;
            for (int i = 0; i < n; ++i) { l[i] = clampf(l[i], -1, 1); r[i] = clampf(r[i], -1, 1); }
        }
    }
};
}
