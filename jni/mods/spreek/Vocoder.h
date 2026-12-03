// Spraakmaker — channel vocoder (8–20 bands) and a small polyphonic carrier oscillator.
#pragma once
#include <cmath>
#include <vector>
#include <algorithm>
#include <cstdint>

namespace sm {

struct Biquad {
    float b0 = 0, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    void bandpass (float f, float q, float sr) {
        f = std::clamp (f, 20.f, sr * 0.45f);
        const float w = 6.2831853f * f / sr, al = std::sin (w) / (2 * q), a0 = 1 + al;
        b0 = al / a0; b1 = 0; b2 = -al / a0; a1 = -2 * std::cos (w) / a0; a2 = (1 - al) / a0;
    }
    void highpass (float f, float q, float sr) {
        const float w = 6.2831853f * f / sr, al = std::sin (w) / (2 * q), c = std::cos (w), a0 = 1 + al;
        b0 = (1 + c) / 2 / a0; b1 = -(1 + c) / a0; b2 = (1 + c) / 2 / a0; a1 = -2 * c / a0; a2 = (1 - al) / a0;
    }
    float tick (float x) { const float y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return y; }
    void reset() { z1 = z2 = 0; }
};

// Tafel: the bands run four at a time (one 4-wide vector per group of four bands: NEON on the tablet). Same filters,
// same envelopes, same sums as the band-by-band original; unused lanes of the last group have zero gain.
typedef float VF4 __attribute__ ((vector_size (16), aligned (4)));   // (aligned 4: no over-aligned members)
typedef int32_t VI4 __attribute__ ((vector_size (16), aligned (4)));

struct BandBank4 {   // four RBJ band-passes (b1 = 0, b2 = -b0), transposed direct form II like Biquad
    VF4 b0 {}, a1 {}, a2 {}, z1 {}, z2 {};
    VF4 tick (VF4 x) { const VF4 y = b0 * x + z1; z1 = z2 - a1 * y; z2 = -(b0 * x) - a2 * y; return y; }
    void reset() { z1 = VF4 {}; z2 = VF4 {}; }
    void setLane (int k, const Biquad& q) { b0[k] = q.b0; a1[k] = q.a1; a2[k] = q.a2; }
};

class Vocoder {
public:
    static constexpr int kMaxGroups = 6;   // 24 bands
    void prepare (float sampleRate)
    {
        sr = sampleRate;
        configure (16, 1.f, 0.5f, true); hp.highpass (4500.f, 0.7f, sr);
    }
    void configure (int nBands, float shift, float tilt, bool force = false)
    {
        nBands = std::clamp (nBands, 4, 24);
        if (! force && nBands == bands && std::fabs (shift - curShift) < 1e-3f && std::fabs (tilt - curTilt) < 1e-3f) return;
        bands = nBands; curShift = shift; curTilt = tilt;
        groups = (bands + 3) / 4;
        for (auto& e : env) e = VF4 {};
        const float lo = 110.f, hi = 7600.f;
        const float q = 1.2f * (float) bands / 8.f;
        for (int b = 0; b < groups * 4; ++b)
        {
            const int g = b >> 2, k = b & 3;
            const int bb = std::min (b, bands - 1);   // padding lanes copy the top band, with no gain
            const float f = lo * std::pow (hi / lo, (float) bb / (float) (bands - 1));
            Biquad m, c;
            m.bandpass (f, q, sr);
            c.bandpass (f * shift, q, sr);
            mod1[g].setLane (k, m); mod2[g].setLane (k, m);
            car1[g].setLane (k, c); car2[g].setLane (k, c);
            const float pos = (float) bb / (float) (bands - 1);
            gain[g][k] = b < bands ? std::pow (10.f, ((tilt - 0.5f) * 24.f * (pos - 0.5f)) / 20.f) * 3.0f : 0.f;
        }
        att = 1.f - std::exp (-1.f / (0.004f * sr));
        rel = 1.f - std::exp (-1.f / (0.035f * sr));
    }
    // Tafel low power: the bands at another rate (half), the sibilance high-pass stays at the prepare() rate
    void setRate (float s)
    {
        if (s == sr) return;
        sr = s;
        if (bands > 0) configure (bands, curShift, curTilt, true);
    }
    float rate() const { return sr; }
    float norm() const { return (float) std::sqrt (16.0 / bands) * 4.f; }
    float tickBands (float m, float c)
    {
        const VF4 mv = { m, m, m, m }, cv = { c, c, c, c };
        const VF4 at = { att, att, att, att }, rl = { rel, rel, rel, rel };
        const VI4 absMask = { 0x7fffffff, 0x7fffffff, 0x7fffffff, 0x7fffffff };
        VF4 acc {};
        for (int g = 0; g < groups; ++g)
        {
            const VF4 mb = mod2[g].tick (mod1[g].tick (mv));
            const VF4 cb = car2[g].tick (car1[g].tick (cv));
            const VF4 a = (VF4) ((VI4) mb & absMask);
            VF4& e = env[g];
            const VI4 up = a > e;                              // -1 where rising
            const VF4 coef = (VF4) ((up & (VI4) at) | (~up & (VI4) rl));
            e += (a - e) * coef;
            acc += cb * e * gain[g];
        }
        return (acc[0] + acc[1]) + (acc[2] + acc[3]);
    }
    float hpTick (float m) { return hp.tick (m) * 0.5f; }
    float tick (float m, float c)
    {
        float out = tickBands (m, c);
        out += hp.tick (m) * 0.5f;    // sibilance pass-through keeps consonants intelligible
        return out * norm();
    }
private:
    float sr = 48000.f, att = 0.1f, rel = 0.01f, curShift = 1.f, curTilt = 0.5f;
    int bands = 0, groups = 0;
    BandBank4 mod1[kMaxGroups], mod2[kMaxGroups], car1[kMaxGroups], car2[kMaxGroups];
    VF4 env[kMaxGroups] {}, gain[kMaxGroups] {};
    Biquad hp;
};

class PolyOsc {
public:
    void prepare (float sampleRate) { sr = sampleRate; nScale = 0.6f * std::sqrt (std::min (1.f, sr / 44100.f)); }   // (half rate: the same noise density per Hz)
    // freqs: up to 4, wave 0 saw 1 pulse 2 noise
    float tick (const float* freqs, int n, int wave)
    {
        float s = 0;
        for (int i = 0; i < n; ++i)
        {
            const float dt = freqs[i] / sr;
            float& p = ph[i];
            p += dt; if (p >= 1.f) p -= 1.f;
            if (wave == 2) { rs = rs * 1664525u + 1013904223u; s += (float) (int32_t) rs * (1.0f / 2147483648.0f) * nScale; continue; }
            float v = 2.f * p - 1.f - blep (p, dt);
            if (wave == 1) { float q = p + 0.5f; if (q >= 1.f) q -= 1.f; v -= 2.f * q - 1.f - blep (q, dt); }
            s += v * 0.5f;
        }
        return n > 0 ? s / std::sqrt ((float) n) : 0.f;
    }
private:
    static float blep (float t, float dt) {
        if (t < dt) { t /= dt; return t + t - t * t - 1.f; }
        if (t > 1.f - dt) { t = (t - 1.f) / dt; return t * t + t + t + 1.f; }
        return 0.f;
    }
    float sr = 48000.f, ph[4] {}, nScale = 0.6f;
    uint32_t rs = 777u;
};

} // namespace sm
