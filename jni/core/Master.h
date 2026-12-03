// Master output chain: tone tilt -> glue compressor -> volume -> Neurosonde's limiter (clean or soft, at the
// ceiling). Runs on the audio thread at the end of every block.
// (2026-12-03: Quell was taken off the master at the user's request; Neurosonde's own output limiter moved here,
// in its place. Neurosonde itself no longer limits: everything it plays passes this one.)
#pragma once
#include "Dsp.h"
#include <atomic>

namespace tf
{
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
    Glue glue;
    Limiter lim;
    Biquad tiltLo[2], tiltHi[2];
    float lastTilt = 999;
    void init() {}
    // volume dB, soft (Neurosonde's soft clip before the limiter), tilt (-1..1), glue on, limiter on
    void process(float* l, float* r, int n, float volDb, bool soft, float tilt, bool glueOn, bool limOn)
    {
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
        for (int i = 0; i < n; ++i)
        {
            float a = l[i] * v, b = r[i] * v;
            if (!std::isfinite(a)) a = 0; // one bad sample never reaches the speaker (nor the limiter's state)
            if (!std::isfinite(b)) b = 0;
            if (soft) { a = tanhFast(a); b = tanhFast(b); }
            l[i] = a; r[i] = b;
        }
        if (limOn) lim.process(l, r, n);
        else
        {
            lim.grDb = 0;
            for (int i = 0; i < n; ++i) { l[i] = clampf(l[i], -1, 1); r[i] = clampf(r[i], -1, 1); }
        }
    }
};
}
