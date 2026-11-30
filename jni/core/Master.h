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
    static constexpr int N = 1024, H = 512, B = N / 2 + 1; // 50% overlap: half the work of 4x, sqrt-Hann still sums flat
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
            const float hopSec = (float)H / 44100.0f;   // the per-hop coefficients, made once here, not per bin per frame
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
        // synthesis: gain * spectrum, inverse, sqrt-Hann, overlap-add (sqrt-hann^2 at 2x overlap sums to 1)
        for (int c = 0; c < 2; ++c)
        {
            float* s = spec[c];
            for (int k = 0; k < B; ++k) { s[2 * k] *= gain[k]; s[2 * k + 1] *= gain[k]; }
            fft.inverse(s, frame);
            for (int i = 0; i < N; ++i) outAcc[c][(accPos + i) & (2 * N - 1)] += frame[i] * win[i];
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

struct Glue // RMS bus compressor, gentle. Detector per sample; gain law every 16 samples (log/pow are costly).
{
    float env = 0, gr = 1, target = 1, amount = 0.3f;
    float grDb = 0;
    void process(float* l, float* r, int n)
    {
        const float thrDb = -10.0f - 14.0f * amount, slope = 1.0f - 1.0f / (1.5f + 2.5f * amount);
        const float aA = 1.0f - std::exp(-1.0f / (0.010f * 44100.0f)), aR = 1.0f - std::exp(-1.0f / (0.180f * 44100.0f));
        const float makeup = dbToGain(amount * 4.0f);
        float minGr = gr;
        for (int i = 0; i < n; i += 16)
        {
            const int m = std::min(16, n - i);
            for (int k = 0; k < m; ++k)
            {
                const float x = 0.5f * (l[i + k] * l[i + k] + r[i + k] * r[i + k]);
                env += (x - env) * (x > env ? aA : aR);
            }
            const float over = 10.0f * std::log10(env + 1e-12f) - thrDb;
            target = over > 0 ? dbToGain(-over * slope) : 1.0f;
            for (int k = 0; k < m; ++k)
            {
                gr += (target - gr) * 0.002f;
                const float g = gr * makeup;
                l[i + k] *= g; r[i + k] *= g;
            }
            minGr = std::min(minGr, gr);
        }
        grDb = -gainToDb(minGr);
    }
};

struct Limiter // 64-sample look-ahead peak limiter, ceiling in dB; running minimum via a monotonic queue (O(1)/sample)
{
    static constexpr int LA = 64;
    float dl[2][LA] = {}, g = 1;
    int pos = 0;
    // monotonic queue of (sample index, needed gain) with increasing gains
    float qv[LA + 1]; long qi[LA + 1]; int qh = 0, qt = 0; long t = 0;
    float ceiling = -0.5f, grDb = 0;
    void process(float* l, float* r, int n)
    {
        const float c = dbToGain(ceiling);
        const float rel = 1.0f - std::exp(-1.0f / (0.08f * 44100.0f));
        float minG = g;
        for (int i = 0; i < n; ++i, ++t)
        {
            const float pk = std::max(std::fabs(l[i]), std::fabs(r[i]));
            const float need = pk > c ? c / pk : 1.0f;
            // push: drop larger-or-equal values from the back, then append; drop expired from the front
            while (qt > qh && qv[(qt - 1) % (LA + 1)] >= need) --qt;
            qv[qt % (LA + 1)] = need; qi[qt % (LA + 1)] = t; ++qt;
            while (qi[qh % (LA + 1)] <= t - LA) ++qh;
            if (qh > 1000000) { const int sh = (qh / (LA + 1)) * (LA + 1); qh -= sh; qt -= sh; } // same slots, smaller counters
            const float mn = qv[qh % (LA + 1)];
            if (mn < g) g += (mn - g) * 0.25f; else g += (mn - g) * rel;
            const float ol = dl[0][pos], orr = dl[1][pos];
            dl[0][pos] = l[i]; dl[1][pos] = r[i];
            if (++pos == LA) pos = 0;
            l[i] = clampf(ol * g, -c, c);
            r[i] = clampf(orr * g, -c, c);
            if (g < minG) minG = g;
        }
        grDb = -gainToDb(minG);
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
