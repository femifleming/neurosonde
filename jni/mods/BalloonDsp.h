// Balloon Shop (bs2) building blocks: compact ports of the user's Pinkie Pie's Balloon Shop DSP
// (~/PinkiePiesBalloonShop/Source/dsp: Utils, SpectralGate, PitchShifter, GrainShifter, FDNReverb,
// Stutter, StoreFX, Scales) for the tablet. Same designs; JUCE replaced by tf::RealFFT, sizes chosen for
// a Cortex-A9 at 44.1 kHz.
#pragma once
#include "../core/Dsp.h"
#include <array>
#include <vector>

namespace tf
{
namespace bal
{
constexpr double kPiD = 3.14159265358979323846, kTwoPiD = 6.28318530717958647692;
constexpr double SR = 44100.0;

inline float flushD(float x) { return std::fabs(x) < 1.0e-20f ? 0.0f : x; }
inline float smoothstep(float x) { x = clampf(x, 0.0f, 1.0f); return x * x * (3.0f - 2.0f * x); }
inline float softClipB(float x)
{
    constexpr float k = 0.7f;
    const float a = std::fabs(x);
    if (a <= k) return x;
    const float y = k + (1.0f - k) * tanhFast((a - k) / (1.0f - k));
    return x < 0.0f ? -y : y;
}
inline float hermite4(float xm1, float x0, float x1, float x2, float t)
{
    const float c1 = 0.5f * (x1 - xm1), c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2, c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
    return ((c3 * t + c2) * t + c1) * t + x0;
}

// fast approximations (plenty for spectral phases and gains)
inline float fastLog2(float x)
{
    union { float f; uint32_t i; } v = { x };
    const float e = (float)(int)((v.i >> 23) & 255) - 128.0f;
    v.i = (v.i & 0x007FFFFF) | 0x3F800000;
    const float m = v.f;
    return e + (-0.34484843f * m + 2.02466578f) * m - 0.67487759f + 1.0f;
}
inline float fastExp2(float x)
{
    x = clampf(x, -126.0f, 126.0f);
    const float fl = std::floor(x), f = x - fl;
    union { uint32_t i; float f; } v;
    v.i = (uint32_t)((int)fl + 127) << 23;
    return v.f * (1.0f + f * (0.6960656421638072f + f * (0.224494337302845f + f * 0.07944023841053369f)));
}
inline float fsin(float turns) { return sin01(turns - std::floor(turns)); }               // sin(2 pi turns)
inline float fcos(float turns) { return sin01(turns + 0.25f - std::floor(turns + 0.25f)); } // cos(2 pi turns)
// atan2 in turns (-0.5..0.5), max error ~0.001 turn
inline float atan2Turns(float y, float x)
{
    const float ax = std::fabs(x), ay = std::fabs(y), mx = std::max(ax, ay), mn = std::min(ax, ay);
    if (mx < 1e-30f) return 0.0f;
    const float a = mn / mx, s = a * a;
    float r = ((-0.0464964749f * s + 0.15931422f) * s - 0.327622764f) * s * a + a;
    if (ay > ax) r = 1.57079637f - r;
    if (x < 0) r = 3.14159274f - r;
    if (y < 0) r = -r;
    return r * 0.159154943f;
}

struct R64 // xorshift64*
{
    uint64_t s = 0x9E3779B97F4A7C15ull;
    void seed(uint64_t v) { s = v ? v : 0x9E3779B97F4A7C15ull; }
    uint64_t next() { s ^= s >> 12; s ^= s << 25; s ^= s >> 27; return s * 2685821657736338717ull; }
    float uni() { return (float)((next() >> 40) * (1.0 / 16777216.0)); }
    float range(float lo, float hi) { return lo + (hi - lo) * uni(); }
    float bi() { return uni() * 2.0f - 1.0f; }
    int integer(int n) { return n <= 0 ? 0 : (int)(uni() * (float)n) % n; }
};

// grain envelopes: 0 saw, 1 reverse saw, 2 bell, 3 triangle, 4 pulse, 5 sine, 6 chalk (24 drawn points)
struct Chalk
{
    float v[24];
    float power = 0.5f;
    Chalk() { for (int i = 0; i < 24; ++i) v[i] = std::sin(3.14159265f * (float)i / 23.0f); update(); }
    float at(float t) const
    {
        const float x = clampf(t, 0, 1) * 23.0f;
        const int i = std::min((int)x, 22);
        const float f = x - (float)i;
        return v[i] + f * (v[i + 1] - v[i]);
    }
    void update()
    {
        double s = 0;
        for (int k = 0; k < 128; ++k) { const float e = at(k / 127.0f); s += e * e; }
        power = std::max(0.02f, (float)(s / 128.0));
    }
};

inline float grainShape(int shape, float t, const Chalk* chalk)
{
    t = clampf(t, 0.0f, 1.0f);
    auto saw = [](float u) { return u < 0.85f ? u / 0.85f : 0.5f * (1.0f + fcos(0.5f * (u - 0.85f) / 0.15f)); };
    switch (shape)
    {
        case 1: return saw(1.0f - t);
        case 2: return 0.5f - 0.5f * fcos(t);
        case 3: return 1.0f - std::fabs(2.0f * t - 1.0f);
        case 5: return fsin(0.5f * t);
        case 6: return chalk ? chalk->at(t) : fsin(0.5f * t);
        case 4: { auto ss = [](float x) { x = clampf(x, 0, 1); return x * x * (3.0f - 2.0f * x); }; return ss(t / 0.12f) * ss((1.0f - t) / 0.12f); }
        default: return saw(t);
    }
}
inline float grainShapePower(int shape, const Chalk* chalk)
{
    static const float p[7] = { 0.34f, 0.34f, 0.375f, 0.333f, 0.80f, 0.5f, 0.5f };
    if (shape == 6 && chalk) return chalk->power;
    return p[clampi(shape, 0, 6)];
}

struct BQ
{
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    void reset() { z1 = z2 = 0; }
    float process(float x) { const float y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return y; }
    void set(double nb0, double nb1, double nb2, double na0, double na1, double na2)
    {
        b0 = (float)(nb0 / na0); b1 = (float)(nb1 / na0); b2 = (float)(nb2 / na0); a1 = (float)(na1 / na0); a2 = (float)(na2 / na0);
    }
    void lowpass(double f, double q) { const double w = kTwoPiD * std::min(f, SR * 0.49) / SR, c = std::cos(w), a = std::sin(w) / (2 * q); set((1 - c) / 2, 1 - c, (1 - c) / 2, 1 + a, -2 * c, 1 - a); }
    void highpass(double f, double q) { const double w = kTwoPiD * std::min(f, SR * 0.49) / SR, c = std::cos(w), a = std::sin(w) / (2 * q); set((1 + c) / 2, -(1 + c), (1 + c) / 2, 1 + a, -2 * c, 1 - a); }
    void bandpass(double f, double q) { const double w = kTwoPiD * std::min(f, SR * 0.49) / SR, c = std::cos(w), a = std::sin(w) / (2 * q); set(a, 0, -a, 1 + a, -2 * c, 1 - a); }
    void peak(double f, double q, double db)
    {
        const double A = std::pow(10.0, db / 40.0), w = kTwoPiD * std::min(f, SR * 0.49) / SR, c = std::cos(w), a = std::sin(w) / (2 * q);
        set(1 + a * A, -2 * c, 1 - a * A, 1 + a / A, -2 * c, 1 - a / A);
    }
    void shelf(double f, double db, bool high)
    {
        const double A = std::pow(10.0, db / 40.0), w = kTwoPiD * std::min(f, SR * 0.49) / SR, c = std::cos(w), s = std::sin(w);
        const double al = s / 2 * std::sqrt(2.0), sa = 2 * std::sqrt(A) * al;
        if (!high) set(A * ((A + 1) - (A - 1) * c + sa), 2 * A * ((A - 1) - (A + 1) * c), A * ((A + 1) - (A - 1) * c - sa), (A + 1) + (A - 1) * c + sa, -2 * ((A - 1) + (A + 1) * c), (A + 1) + (A - 1) * c - sa);
        else set(A * ((A + 1) + (A - 1) * c + sa), -2 * A * ((A - 1) + (A + 1) * c), A * ((A + 1) + (A - 1) * c - sa), (A + 1) - (A - 1) * c + sa, 2 * ((A - 1) - (A + 1) * c), (A + 1) - (A - 1) * c - sa);
    }
};

struct Butter8LP // (4th order on the tablet: two biquads)
{
    BQ s[2];
    void setup(double f) { static const double qs[2] = { 0.54119610, 1.30656296 }; for (int i = 0; i < 2; ++i) s[i].lowpass(f, qs[i]); }
    void reset() { for (auto& b : s) b.reset(); }
    float process(float x) { for (auto& b : s) x = b.process(x); return x; }
};

struct DCB
{
    float r = 0.9995f, x1 = 0, y1 = 0;
    void setup(double hz) { r = (float)std::exp(-kTwoPiD * hz / SR); }
    void reset() { x1 = y1 = 0; }
    float process(float x) { const float y = x - x1 + r * y1; x1 = x; y1 = flushD(y); return y1; }
};

struct LP1
{
    float a = 1, z = 0;
    void setup(double hz) { a = (float)(1.0 - std::exp(-kTwoPiD * hz / SR)); }
    void reset() { z = 0; }
    float process(float x) { z += a * (x - z); z = flushD(z); return z; }
};

struct Ramp
{
    float cur = 0, target = 0, step = 0;
    int left = 0, len = 1;
    void setup(double seconds) { len = std::max(1, (int)(SR * seconds)); }
    void snap(float v) { cur = target = v; left = 0; step = 0; }
    void set(float v) { if (v == target) return; target = v; left = len; step = (target - cur) / (float)len; }
    float next() { if (left > 0) { cur += step; if (--left == 0) cur = target; } return cur; }
};

struct RandomWalk
{
    float value = 0.5f, from = 0.5f, to = 0.5f, phase = 1.0f, inc = 0.0f;
    int hold = 0;
    float minHold = 0.15f, maxHold = 2.5f, minSlew = 0.03f, maxSlew = 2.0f;
    R64* rng = nullptr;
    void prepare(R64& r, float minH, float maxH, float minS, float maxS)
    {
        rng = &r; minHold = minH; maxHold = maxH; minSlew = minS; maxSlew = maxS;
        value = from = to = rng->uni(); phase = 1.0f; hold = (int)(SR * rng->range(minHold, maxHold));
    }
    float next()
    {
        if (phase < 1.0f) { phase = std::min(1.0f, phase + inc); value = from + (to - from) * smoothstep(phase); }
        else if (--hold <= 0)
        {
            from = value; to = rng->uni();
            const float slew = minSlew * std::pow(maxSlew / minSlew, rng->uni());
            inc = 1.0f / (float)std::max(1.0, slew * SR);
            phase = 0.0f;
            hold = (int)(SR * (slew + rng->range(minHold, maxHold)));
        }
        return value;
    }
};

struct DLine
{
    std::vector<float> buf;
    int mask = 0, w = 0;
    void prepare(int minSize) { int n = 1; while (n < minSize + 4) n <<= 1; buf.assign((size_t)n, 0.0f); mask = n - 1; w = 0; }
    void reset() { std::fill(buf.begin(), buf.end(), 0.0f); w = 0; }
    void push(float x) { buf[(size_t)w] = x; w = (w + 1) & mask; }
    float read(float delay) const
    {
        const float p = (float)(w - 1) - delay, fl = std::floor(p);
        const int i = (int)fl;
        const float t = p - fl;
        return hermite4(buf[(size_t)((i - 1) & mask)], buf[(size_t)(i & mask)], buf[(size_t)((i + 1) & mask)], buf[(size_t)((i + 2) & mask)], t);
    }
    float readLin(float delay) const
    {
        // floor without std::floor: shift into positive range (the ring is a power of two, so the offset is invisible)
        const float p = (float)(w - 1) - delay + (float)(mask + 1) * 4.0f;
        const int i = (int)p;
        const float t = p - (float)i;
        const float a = buf[(size_t)(i & mask)], b = buf[(size_t)((i + 1) & mask)];
        return a + t * (b - a);
    }
    float readInt(int delay) const { return buf[(size_t)((w - 1 - delay) & mask)]; }
};

// ------------------------------------------------------------------------------------------------
// Scales (the card): the pitch shifter, plucks and store pitches snap to them
struct ScaleDef { const char* name; int n; float cents[24]; float period; };
inline const ScaleDef* scales(int& count)
{
    auto rc = [](double n, double d) { return (float)(1200.0 * std::log2(n / d)); };
    static ScaleDef list[] = {
        { "major", 7, { 0, 200, 400, 500, 700, 900, 1100 }, 1200 },
        { "minor", 7, { 0, 200, 300, 500, 700, 800, 1000 }, 1200 },
        { "harmonic minor", 7, { 0, 200, 300, 500, 700, 800, 1100 }, 1200 },
        { "melodic minor", 7, { 0, 200, 300, 500, 700, 900, 1100 }, 1200 },
        { "dorian", 7, { 0, 200, 300, 500, 700, 900, 1000 }, 1200 },
        { "phrygian", 7, { 0, 100, 300, 500, 700, 800, 1000 }, 1200 },
        { "lydian", 7, { 0, 200, 400, 600, 700, 900, 1100 }, 1200 },
        { "mixolydian", 7, { 0, 200, 400, 500, 700, 900, 1000 }, 1200 },
        { "locrian", 7, { 0, 100, 300, 500, 600, 800, 1000 }, 1200 },
        { "major pentatonic", 5, { 0, 200, 400, 700, 900 }, 1200 },
        { "minor pentatonic", 5, { 0, 300, 500, 700, 1000 }, 1200 },
        { "blues", 6, { 0, 300, 500, 600, 700, 1000 }, 1200 },
        { "phrygian dominant", 7, { 0, 100, 400, 500, 700, 800, 1000 }, 1200 },
        { "whole tone", 6, { 0, 200, 400, 600, 800, 1000 }, 1200 },
        { "diminished", 8, { 0, 200, 300, 500, 600, 800, 900, 1100 }, 1200 },
        { "chromatic", 12, { 0, 100, 200, 300, 400, 500, 600, 700, 800, 900, 1000, 1100 }, 1200 },
        { "well-tuned piano", 12, {}, 1200 },
        { "raga bhairav", 7, {}, 1200 },
        { "raga yaman", 7, {}, 1200 },
        { "raga bhairavi", 7, {}, 1200 },
        { "raga todi", 7, {}, 1200 },
        { "raga marwa", 6, {}, 1200 },
        { "raga kafi", 7, {}, 1200 },
        { "raga malkauns", 5, {}, 1200 },
        { "raga bhupali", 5, {}, 1200 },
        { "maqam rast", 7, { 0, 200, 350, 500, 700, 900, 1050 }, 1200 },
        { "maqam bayati", 7, { 0, 150, 300, 500, 700, 800, 1000 }, 1200 },
        { "maqam saba", 7, { 0, 150, 300, 400, 600, 800, 1000 }, 1200 },
        { "slendro", 5, { 0, 231, 474, 717, 955 }, 1200 },
        { "pelog", 7, { 0, 120, 270, 540, 670, 785, 950 }, 1200 },
        { "harmonic series 8-16", 8, {}, 1200 },
        { "bohlen-pierce", 13, {}, 1901.955f },
        { "quarter-tone", 24, {}, 1200 },
        { "19-edo", 19, {}, 1200 },
    };
    static bool init = false;
    if (!init)
    {
        init = true;
        const int wtp[12][2] = { {1,1},{567,512},{9,8},{147,128},{1323,1024},{21,16},{189,128},{3,2},{49,32},{441,256},{7,4},{63,32} };
        for (int i = 0; i < 12; ++i) list[16].cents[i] = rc(wtp[i][0], wtp[i][1]);
        const int rag[8][7][2] = {
            { {1,1},{16,15},{5,4},{4,3},{3,2},{8,5},{15,8} }, { {1,1},{9,8},{5,4},{45,32},{3,2},{27,16},{15,8} },
            { {1,1},{16,15},{6,5},{4,3},{3,2},{8,5},{9,5} }, { {1,1},{16,15},{6,5},{45,32},{3,2},{8,5},{15,8} },
            { {1,1},{16,15},{5,4},{45,32},{27,16},{15,8},{0,0} }, { {1,1},{9,8},{6,5},{4,3},{3,2},{5,3},{9,5} },
            { {1,1},{6,5},{4,3},{8,5},{9,5},{0,0},{0,0} }, { {1,1},{9,8},{5,4},{3,2},{5,3},{0,0},{0,0} } };
        for (int r = 0; r < 8; ++r) for (int i = 0; i < list[17 + r].n; ++i) list[17 + r].cents[i] = rc(rag[r][i][0], rag[r][i][1]);
        for (int i = 0; i < 8; ++i) list[30].cents[i] = rc(8 + i, 8);
        const int bp[13][2] = { {1,1},{27,25},{25,21},{9,7},{7,5},{75,49},{5,3},{9,5},{49,25},{15,7},{7,3},{63,25},{25,9} };
        for (int i = 0; i < 13; ++i) list[31].cents[i] = rc(bp[i][0], bp[i][1]);
        for (int i = 0; i < 24; ++i) list[32].cents[i] = 50.0f * i;
        for (int i = 0; i < 19; ++i) list[33].cents[i] = 1200.0f * i / 19.0f;
    }
    count = (int)(sizeof(list) / sizeof(list[0]));
    return list;
}
inline float quantiseCents(int scale, float cents)
{
    int n = 0;
    const ScaleDef* s = scales(n);
    const ScaleDef& d = s[clampi(scale, 0, n - 1)];
    const float per = d.period;
    const float oct = std::floor(cents / per);
    const float r = cents - oct * per;
    float best = 0, bd = 1e9f;
    for (int i = 0; i < d.n; ++i)
        for (int o = -1; o <= 1; ++o)
        {
            const float c = d.cents[i] + per * o;
            if (std::fabs(c - r) < bd) { bd = std::fabs(c - r); best = c; }
        }
    return oct * per + best;
}
inline float scaleNote(int scale, int degree) // cents of the degree-th note (may run past the period)
{
    int n = 0;
    const ScaleDef* s = scales(n);
    const ScaleDef& d = s[clampi(scale, 0, n - 1)];
    const int oct = (int)std::floor((float)degree / d.n);
    const int k = degree - oct * d.n;
    return d.cents[k] + d.period * oct;
}

// ------------------------------------------------------------------------------------------------
// Spectral gate + smear (STFT N=2048 / hop 512 at 44.1k: half the original window, to fit the tablet)
class SpectralGate
{
public:
    static constexpr int N = 512, HOP = N / 2, BINS = N / 2 + 1;
    static constexpr double HSR = SR / 2; // it runs at half the sample rate
    void prepare()
    {
        fft.init(N);
        for (int i = 0; i < N; ++i) window[i] = (float)std::sqrt(0.5 - 0.5 * std::cos(kTwoPiD * i / N)); // sqrt-Hann in and out: 50 % overlap sums to 1
        for (int k = 0; k < BINS; ++k) omega[k] = (float)((double)k * HOP / N - std::floor((double)k * HOP / N)); // turns per hop
        hopSec = (double)HOP / HSR;
        gateCoef = (float)(1.0 - std::exp(-hopSec / 0.030));
        magNorm = 4.0f / (float)N;
        lastAttack = lastSmear = lastTilt = -1e9f;
        setAttackMs(150); setSmearSeconds(3.0f); setTiltDb(0);
        reset();
    }
    void reset()
    {
        for (auto& c : ch) c.clear();
        idx = 0; hopCount = 0; fz = 0; captured = false; followFrames = 0; frozenEnergy = 0;
    }
    void setCutoffDb(float db) { cutoffLin = std::pow(10.0f, db / 20.0f); }
    void setAttackMs(float ms) { if (ms == lastAttack) return; lastAttack = ms; attackCoef = (float)(1.0 - std::exp(-hopSec / std::max(0.0005, (double)ms * 0.001))); }
    void setSmearSeconds(float s) { if (s == lastSmear) return; lastSmear = s; releaseCoef = (float)(1.0 - std::exp(-hopSec / std::max(0.01, (double)s))); }
    void setKnee(float k) { knee = clampf(k, 0.5f, 12.0f); }
    void setBlur(float b) { blur = clampf(b, 0, 1); }
    void setScatter(float s) { scatter = clampf(s, 0, 1); }
    void setFreeze(bool on) { freezeOn = on; }
    float freezeAmount() const { return fz; }
    float quality = 1; // 1 .. 0.5: under load, bins above (0.5 + 0.5 q) of the band are left out
    void setTiltDb(float dbPerOct)
    {
        if (std::fabs(dbPerOct - lastTilt) < 0.01f) return;
        lastTilt = dbPerOct;
        double num = 0, den = 0;
        for (int k = 0; k < BINS; ++k)
        {
            const double f = std::max(30.0, (double)k * HSR / N);
            const double g = std::pow(10.0, clampf((float)(dbPerOct * std::log2(f / 1000.0)), -30, 30) / 20.0);
            tiltGain[k] = (float)g;
            if (k > 0) { num += 1.0 / f; den += g * g / f; }
        }
        const double norm = (dbPerOct == 0.0f || den <= 0) ? 1.0 : std::sqrt(num / den);
        for (auto& g : tiltGain) g = (float)(g * norm);
    }
    void process(float inL, float inR, float& outL, float& outR)
    {
        // the smear runs on the mid, at half the sample rate (a quarter of the spectral work): pairs of samples
        // are averaged going in, and the half-rate output is interpolated coming out
        const float m = 0.5f * (inL + inR);
        if (!odd) { acc = m; outL = outR = 0.5f * (prevOut + curOut); }
        else
        {
            prevOut = curOut;
            curOut = ch[0].out[idx]; ch[0].out[idx] = 0; ch[0].in[idx] = 0.5f * (acc + m);
            idx = (idx + 1) & (N - 1);
            if (++hopCount >= HOP) { hopCount = 0; frame(); }
            outL = outR = curOut;
        }
        odd = !odd;
    }
    bool odd = false;
    float acc = 0, prevOut = 0, curOut = 0;

private:
    struct Channel
    {
        float in[N], out[N], prevPhase[BINS], outPhase[BINS], adv[BINS], env[BINS], gate[BINS], mag[BINS], ph[BINS];
        float fMag[BINS], fAdv[BINS], fPhase[BINS];
        void clear()
        {
            std::memset(this, 0, sizeof(*this));
        }
    };
    static float wrap(float p) { return p - std::floor(p + 0.5f); } // turns, to -0.5..0.5
    // fast atan2 (max error ~0.005 rad) - plenty for instantaneous frequency here
    static float atan2f_(float y, float x)
    {
        const float ax = std::fabs(x), ay = std::fabs(y);
        const float mx = std::max(ax, ay), mn = std::min(ax, ay);
        if (mx < 1e-30f) return 0.0f;
        const float a = mn / mx, s = a * a;
        float r = ((-0.0464964749f * s + 0.15931422f) * s - 0.327622764f) * s * a + a;
        if (ay > ax) r = 1.57079637f - r;
        if (x < 0) r = 3.14159274f - r;
        if (y < 0) r = -r;
        return r;
    }
    void frame()
    {
        float peak = 0;
        const int NB = clampi((int)(BINS * (0.45f + 0.55f * clampf(quality, 0.5f, 1.0f))), 64, BINS);
        for (auto& c : ch)
        {
            for (int i = 0; i < N; ++i) frameIn[i] = c.in[(idx + i) & (N - 1)] * window[i];
            fft.forward(frameIn, spec);
            for (int k = 0; k < NB; ++k)
            {
                const float re = spec[2 * k], im = spec[2 * k + 1];
                const float m = std::sqrt(re * re + im * im);
                c.mag[k] = m;
                c.ph[k] = atan2Turns(im, re);
                peak = std::max(peak, m);
            }
        }
        const float thr = std::max(peak * magNorm * cutoffLin, 1.0e-4f) / magNorm;
        const float fzStep = (float)(hopSec / 0.25);
        if (freezeOn)
        {
            const bool silent = captured && frozenEnergy < 1.0e-3f;
            if (silent) followFrames = 8;
            if (!captured || silent || followFrames > 0)
            {
                if (captured && !silent) --followFrames;
                frozenEnergy = 0;
                for (auto& c : ch)
                {
                    std::memcpy(c.fMag, c.env, sizeof(c.env));
                    std::memcpy(c.fAdv, c.adv, sizeof(c.adv));
                    std::memcpy(c.fPhase, c.outPhase, sizeof(c.outPhase));
                    for (int k = 0; k < BINS; ++k) frozenEnergy += c.env[k] * magNorm;
                }
                captured = true;
            }
        }
        else followFrames = 0;
        fz = freezeOn ? std::min(1.0f, fz + fzStep) : std::max(0.0f, fz - fzStep);
        if (!freezeOn && fz <= 0) captured = false;
        const float liveGain = 1.0f - fz;
        const float scat = scatter * scatter * 0.5f; // turns
        for (auto& c : ch)
        {
            for (int k = NB; k < BINS; ++k) { c.env[k] = 0; blurBuf[k] = 0; }
            for (int k = 0; k < NB; ++k)
            {
                const float m = c.mag[k];
                const float r = m / thr;
                // 1 / (1 + r^-knee) via exp/log
                const float g = r > 1.0e-9f ? 1.0f / (1.0f + fastExp2(-knee * fastLog2(r))) : 0.0f;
                c.gate[k] += gateCoef * (g - c.gate[k]);
                const float dphi = wrap(c.ph[k] - c.prevPhase[k] - omega[k]);
                c.prevPhase[k] = c.ph[k];
                if (c.gate[k] > 0.25f) c.adv[k] = omega[k] + dphi;
                else if (c.env[k] < 1.0e-9f) c.adv[k] = omega[k];
                const float target = m * c.gate[k] * tiltGain[k];
                const float coef = target > c.env[k] ? attackCoef : releaseCoef;
                c.env[k] = flushD(c.env[k] + coef * (target - c.env[k]));
                blurBuf[k] = c.env[k];
            }
            blurInPlace(blurBuf);
            for (int k = NB; k < BINS; ++k) { spec[2 * k] = 0; spec[2 * k + 1] = 0; }
            for (int k = 0; k < NB; ++k)
            {
                float advance = c.adv[k];
                if (scat > 0) advance += scat * rng.bi();
                c.outPhase[k] = wrap(c.outPhase[k] + advance);
                spec[2 * k] = liveGain * blurBuf[k] * fcos(c.outPhase[k]);
                spec[2 * k + 1] = liveGain * blurBuf[k] * fsin(c.outPhase[k]);
            }
            if (captured && fz > 0)
            {
                std::memcpy(blurBuf, c.fMag, sizeof(blurBuf));
                blurInPlace(blurBuf);
                for (int k = 0; k < NB; ++k)
                {
                    float advance = c.fAdv[k];
                    if (scat > 0) advance += scat * rng.bi();
                    c.fPhase[k] = wrap(c.fPhase[k] + advance);
                    spec[2 * k] += fz * blurBuf[k] * fcos(c.fPhase[k]);
                    spec[2 * k + 1] += fz * blurBuf[k] * fsin(c.fPhase[k]);
                }
            }
            spec[1] = 0; spec[2 * (BINS - 1) + 1] = 0;
            fft.inverse(spec, frameIn);
            const float ola = 0.7f;
            for (int i = 0; i < N; ++i) c.out[(idx + i) & (N - 1)] += frameIn[i] * window[i] * ola;
        }
    }
    void blurInPlace(float* v) const
    {
        if (blur <= 0.001f) return;
        const float a = 1.0f - 0.97f * blur;
        float s = v[0];
        for (int k = 0; k < BINS; ++k) { s += a * (v[k] - s); v[k] = s; }
        s = v[BINS - 1];
        for (int k = BINS - 1; k >= 0; --k) { s += a * (v[k] - s); v[k] = s; }
    }
    RealFFT fft;
    float window[N], omega[BINS], blurBuf[BINS], tiltGain[BINS], frameIn[N], spec[N + 2];
    Channel ch[1];
    R64 rng;
    bool freezeOn = false, captured = false;
    float fz = 0, frozenEnergy = 0;
    int followFrames = 0, idx = 0, hopCount = 0;
    double hopSec = 0.01;
    float cutoffLin = 0.001f, attackCoef = 0.1f, releaseCoef = 0.01f, gateCoef = 0.3f, magNorm = 1;
    float knee = 1.0f, blur = 0, scatter = 0, lastAttack, lastSmear, lastTilt;
};

// ------------------------------------------------------------------------------------------------
// rotating-tape-head pitch shifter with feedback (exact port)
class PitchShifter
{
public:
    void prepare(float windowSec = 0.065f)
    {
        windowLen = (float)(windowSec * SR);
        for (auto& d : line) d.prepare((int)(windowLen + 16));
        for (int c = 0; c < 2; ++c) { fbLP[c].setup(9000.0); fbHP[c].highpass(60.0, 0.707); dc[c].setup(8.0); }
        logRatio.setup(0.02);
        logRatio.snap(0);
        reset();
    }
    void reset()
    {
        for (auto& d : line) d.reset();
        for (int c = 0; c < 2; ++c) { fbLP[c].reset(); fbHP[c].reset(); dc[c].reset(); fbState[c] = 0; }
        phase = 0;
    }
    void setPitchOctaves(float o) { if (o != logRatio.target) { logRatio.set(o); ratioC = -1; } }
    void process(float inL, float inR, float feedback, float& outL, float& outR)
    {
        if (logRatio.left > 0 || ratioC < 0) { ratioC = std::exp2(logRatio.next()); } 
        const float ratio = ratioC;
        if (mono)
        {
            // one tape for the mid (the shop's shifter: its wet layer sits in the middle, the dry keeps the stereo)
            line[0].push(0.5f * (inL + inR) + feedback * fbState[0]);
            phase += (1.0f - ratio) / windowLen;
            phase -= std::floor(phase);
            float q2 = phase + 0.5f;
            if (q2 >= 1.0f) q2 -= 1.0f;
            const float g1 = 1.0f - std::fabs(2.0f * phase - 1.0f);
            const float o = g1 * line[0].readLin(minDelay + phase * windowLen) + (1.0f - g1) * line[0].readLin(minDelay + q2 * windowLen);
            fbState[0] = feedback > 0.0005f ? softClipB(fbHP[0].process(fbLP[0].process(dc[0].process(o)))) : 0.0f;
            outL = outR = o;
            return;
        }
        const float in[2] = { inL, inR };
        for (int c = 0; c < 2; ++c) line[c].push(in[c] + feedback * fbState[c]);
        phase += (1.0f - ratio) / windowLen;
        phase -= std::floor(phase);
        float p2 = phase + 0.5f;
        if (p2 >= 1.0f) p2 -= 1.0f;
        const float d1 = minDelay + phase * windowLen, d2 = minDelay + p2 * windowLen;
        const float g1 = 1.0f - std::fabs(2.0f * phase - 1.0f), g2 = 1.0f - g1; // complementary triangles: they sum to one
        float out[2];
        for (int c = 0; c < 2; ++c)
        {
            out[c] = g1 * line[c].readLin(d1) + g2 * line[c].readLin(d2);
            fbState[c] = feedback > 0.0005f ? softClipB(fbHP[c].process(fbLP[c].process(dc[c].process(out[c])))) : 0.0f; // (no feedback: no filters)
        }
        outL = out[0]; outR = out[1];
    }
private:
    float windowLen = 3000, minDelay = 4, phase = 0, ratioC = -1;
public:
    bool mono = false;
private:
    DLine line[2];
    LP1 fbLP[2];
    BQ fbHP[2];
    DCB dc[2];
    float fbState[2] = {};
    Ramp logRatio;
};

// ------------------------------------------------------------------------------------------------
// live granular shifter: two 4-second tapes (one can be frozen), 3 bands for anti-aliased octave-ups
class GrainShifter
{
public:
    static constexpr int kGrains = 16;
    const Chalk* chalk = nullptr;
    float quality = 1; // 1 .. 0.5 (EngineApi::quality): caps the grains sounding at once
    void prepare(uint64_t seed)
    {
        N = (int)(4.0 * SR);
        rng.seed(seed);
        for (auto& t : tapes) { for (auto& b : t.data) for (auto& c : b) c.assign((size_t)N, 0.0f); t.recording = true; t.validLen = 0; t.heldAt = 0; }
        for (int c = 0; c < 2; ++c) { aa1[c].setup(SR * 0.22); aa2[c].setup(SR * 0.11); }
        sizeWalk.prepare(rng, 0.15f, 2.2f, 0.02f, 2.5f);
        posWalk.prepare(rng, 0.10f, 2.0f, 0.02f, 3.0f);
        reset();
    }
    void reset()
    {
        // (cheap on purpose: it runs on the audio thread when the grains wake up; the tapes were zeroed in prepare)
        tapes[0].recording = true; tapes[0].validLen = 0;
        tapes[1].recording = false; tapes[1].validLen = 0;
        for (auto& g : grains) g.active = false;
        for (int c = 0; c < 2; ++c) { aa1[c].reset(); aa2[c].reset(); }
        w = 0; frozen = false; heldTape = -1; x = 0; nextSpawn[0] = nextSpawn[1] = 0;
        oct.cur = oct.prev = 0; oct.q = 1;
    }
    void setFadeTime(float s) { xInc = 1.0f / (float)std::max(1.0, s * SR); }
    float envTab[257] = {};
    unsigned slow = 0;
    int envShape = -1;
    float envChalk = -1;
    void buildEnv()
    {
        envShape = shape;
        envChalk = chalk ? chalk->power : 0;
        for (int i = 0; i <= 256; ++i) envTab[i] = grainShape(shape, i / 256.0f, chalk);
    }
    void setGrainParams(float sizeMs, float dens, int shp, float pan, float rev)
    {
        sizeSec = clampf(sizeMs, 5, 3000) * 0.001f; density = clampf(dens, 0.5f, 32.0f); shape = clampi(shp, 0, 6); panAmt = clampf(pan, 0, 1); reverseAmt = clampf(rev, 0, 1);
        if (shape != envShape || (shape == 6 && chalk && chalk->power != envChalk)) buildEnv();
    }
    void setPosition(float p, float r) { posC = clampf(p, 0, 1); posRand = clampf(r, 0, 1); }
    void setOctave(int o, bool rnd) { oct.manual = clampi(o, -2, 2); oct.random = rnd; }
    void setFreeze(bool on)
    {
        if (on == frozen) return;
        frozen = on;
        if (on && heldTape < 0)
        {
            heldTape = tapes[0].recording ? 0 : 1;          // hold the tape that was recording ...
            auto& t = tapes[heldTape];
            t.recording = false;
            t.heldAt = w;
            tapes[1 - heldTape].recording = true;          // ... and the other one carries on recording
            tapes[1 - heldTape].validLen = 0;
            for (auto& g : grains)
                if (g.active && g.tape == heldTape)
                {
                    const double age = wrapAge((double)w - g.pos), endAge = age - g.rate * (double)(g.len - g.age);
                    if (endAge < margin || endAge > (double)t.validLen - margin) g.startKill();
                }
        }
    }
    float freezeAmount() const { return x; }
    void process(float inL, float inR, float& outL, float& outR)
    {
        const float in[2] = { inL, inR };
        float b1[2], b2[2];
        // the anti-aliased copies are only needed when a grain can play an octave (or two) up
        const bool need1 = oct.random || oct.manual >= 1 || oct.cur >= 1 || oct.prev >= 1;
        const bool need2 = oct.manual >= 1 || oct.cur >= 2 || oct.prev >= 2;
        for (int c = 0; c < 2; ++c) { b1[c] = need1 ? aa1[c].process(in[c]) : in[c]; b2[c] = need2 ? aa2[c].process(in[c]) : b1[c]; }
        for (auto& t : tapes)
            if (t.recording)
            {
                for (int c = 0; c < 2; ++c) { t.data[0][c][(size_t)w] = in[c]; t.data[1][c][(size_t)w] = b1[c]; t.data[2][c][(size_t)w] = b2[c]; }
                t.validLen = std::min(N, t.validLen + 1);
            }
        w = (w + 1 == N) ? 0 : w + 1;
        if (frozen) x = std::min(1.0f, x + xInc); else x = std::max(0.0f, x - xInc);
        if (!frozen && x <= 0 && heldTape >= 0)
        {
            for (auto& g : grains) if (g.active && !g.live) g.active = false;
            tapes[heldTape].validLen = 0; heldTape = -1;   // (the other tape is the one recording now)
        }
        const float layerGain[2] = { x <= 0 ? 1.0f : fcos(x * 0.25f), x <= 0 ? 0.0f : fsin(x * 0.25f) };
        if ((++slow & 7) == 0) { for (int k = 0; k < 8; ++k) { sizeWalk.next(); posWalk.next(); } oct.tick(rng); } // slow movers: every 8 samples
        for (int layer = 0; layer < 2; ++layer)
        {
            if (--nextSpawn[layer] > 0) continue;
            nextSpawn[layer] = (int)(0.005 * SR);
            if (layerGain[layer] < 1e-4f) continue;
            if (layer == 1 && heldTape < 0) continue;
            spawn(layer == 0);
        }
        float accL = 0, accR = 0;
        for (auto& g : grains)
        {
            if (!g.active) continue;
            const auto& t = tapes[g.tape];
            float e = envTab[(g.age * 256) / g.len];
            if (g.killStep > 0) { g.kill = std::max(0.0f, g.kill - g.killStep); e *= g.kill; }
            const float env = e * layerGain[g.live ? 0 : 1];
            accL += env * g.gl * readTape(t, g.band, 0, g.pos);
            accR += env * g.gr * readTape(t, g.band, 1, g.pos);
            g.pos += g.rate;
            if (g.pos >= (double)N) g.pos -= (double)N; else if (g.pos < 0) g.pos += (double)N;
            if (++g.age >= g.len || g.killDone()) g.active = false;
        }
        const float tg = std::min(4.0f, 1.3f / std::sqrt(std::max(0.05f, density * grainShapePower(shape, chalk))));
        gainSm += 0.0005f * (tg - gainSm);
        outL = accL * gainSm; outR = accR * gainSm;
    }
private:
    struct Tape { std::array<std::array<std::vector<float>, 2>, 3> data; bool recording = true; int validLen = 0, heldAt = 0; };
    struct Grain
    {
        bool active = false, live = true;
        int tape = 0, band = 0, len = 1, age = 0, shape = 0;
        double pos = 0, rate = 1;
        float gl = 1, gr = 1, kill = 1, killStep = 0;
        float envelope(const Chalk* ch) { float e = grainShape(shape, (float)age / (float)len, ch); if (killStep > 0) { kill = std::max(0.0f, kill - killStep); e *= kill; } return e; }
        void startKill() { if (killStep == 0) killStep = 1.0f / (float)(0.006 * SR); }
        bool killDone() const { return killStep > 0 && kill <= 0; }
    };
    struct OctSel
    {
        int cur = 0, prev = 0, manual = 0, hold = 0;
        bool random = false;
        float q = 1, qInc = 0;
        void moveTo(int o, float slew) { if (o == cur) return; prev = q >= 0.5f ? cur : prev; cur = o; q = 0; qInc = 1.0f / (float)std::max(1.0, slew * SR); }
        void tick(R64& r)
        {
            if (q < 1) q = std::min(1.0f, q + qInc);
            if (random) { if (--hold <= 0) { hold = (int)(SR * r.range(0.4f, 5.0f)); moveTo(clampi(manual + r.integer(3) - 1, -2, 2), 0.04f * std::pow(60.0f, r.uni())); } }
            else moveTo(manual, 0.12f);
        }
        int pick(R64& r) { return r.uni() < smoothstep(q) ? cur : prev; }
    };
    double wrapAge(double a) const { while (a < 0) a += N; while (a >= N) a -= N; return a; }
    float readTape(const Tape& t, int band, int c, double pos) const
    {
        const auto& d = t.data[band][c];
        const int i = (int)pos;
        const float f = (float)(pos - i);
        if (f == 0.0f) return d[(size_t)i];                                          // on a sample: rate 1 or 2
        if (f == 0.5f && i + 1 < N) return 0.5f * (d[(size_t)i] + d[(size_t)i + 1]);  // half way: rate 1/2
        if (i >= 1 && i + 2 < N) { const float* q = d.data() + i; return hermite4(q[-1], q[0], q[1], q[2], f); } // (the usual case: no wrap)
        auto at = [&](int k) { k += i; if (k < 0) k += N; else if (k >= N) k -= N; return d[(size_t)k]; };
        return hermite4(at(-1), at(0), at(1), at(2), f);
    }
    void spawn(bool live)
    {
        int ti;
        if (live) { ti = -1; for (int i = 0; i < 2; ++i) if (tapes[i].recording && (ti < 0 || tapes[i].validLen > tapes[ti].validLen)) ti = i; if (ti < 0) return; }
        else ti = heldTape;
        const auto& t = tapes[ti];
        if (t.validLen < (int)(0.05 * SR)) return;
        int activeN = 0;
        for (auto& c : grains) activeN += c.active ? 1 : 0;
        if (activeN >= (int)(kGrains * quality)) return; // the overload guard: fewer grains at once
        Grain* g = nullptr;
        for (auto& c : grains) if (!c.active) { g = &c; break; }
        if (!g) return;
        const int o = clampi(oct.pick(rng), -2, 2);
        const bool back = rng.uni() < reverseAmt;
        const double rate = std::exp2((double)o) * (back ? -1.0 : 1.0);
        double L = (double)sizeSec * std::pow(2.0, ((double)sizeWalk.value - 0.5) * 3.0) * rng.range(0.85f, 1.15f) * SR;
        const double head = t.recording ? 1.0 : 0.0;
        const double usable = (double)t.validLen - 2.0 * margin;
        if (std::fabs((head - rate) * L) > usable * 0.9) L = usable * 0.9 / std::max(1e-6, std::fabs(head - rate));
        if (L < 0.010 * SR) return;
        const double d2 = (head - rate) * L;
        const double lo = margin + std::max(0.0, -d2), hi = (double)t.validLen - margin - std::max(0.0, d2);
        if (hi <= lo) return;
        const double v = clampf((float)(posC + posRand * ((posWalk.value - 0.5) + 0.1 * rng.bi())), 0, 1);
        const double age0 = lo + v * (hi - lo);
        const double hp = t.recording ? (double)w : (double)t.heldAt;
        g->active = true; g->live = live; g->tape = ti; g->band = o >= 2 ? 2 : (o == 1 ? 1 : 0); g->rate = rate;
        g->len = (int)L; g->age = 0; g->pos = std::floor(wrapAge(hp - age0)); g->kill = 1; g->killStep = 0; g->shape = shape;
        const float pan = rng.bi() * panAmt;
        g->gl = 1.0f - std::max(0.0f, pan); g->gr = 1.0f + std::min(0.0f, pan);
        nextSpawn[live ? 0 : 1] = std::max(1, (int)(L / density * rng.range(0.6f, 1.4f)));
    }
    double margin = 16;
    int N = 176400, w = 0;
    std::array<Tape, 2> tapes;
    std::array<Grain, kGrains> grains;
    Butter8LP aa1[2], aa2[2];
    R64 rng;
    RandomWalk sizeWalk, posWalk;
    OctSel oct;
    bool frozen = false;
    int heldTape = -1;
    float x = 0, xInc = 1.0f / 44100.0f;
    int nextSpawn[2] = {};
    float density = 7, sizeSec = 0.12f, panAmt = 0.45f, reverseAmt = 0, gainSm = 0.85f, posC = 0.5f, posRand = 1;
    int shape = 0;
};

// ------------------------------------------------------------------------------------------------
// 8-line FDN reverb with a 500 Hz high-pass on its input (exact port)
class FDNReverb
{
public:
    static constexpr int L = 8;
    void prepare(float hpHz = 500.0f, float dampHz = 7500.0f, float sizeMul = 1.0f)
    {
        const double scale = SR / 1000.0;
        static const double ms[L] = { 43.1, 51.7, 59.3, 67.9, 76.3, 83.9, 94.7, 103.1 };
        for (int i = 0; i < L; ++i)
        {
            len[i] = (float)(ms[i] * scale * sizeMul);
            lines[i].prepare((int)(len[i] + 64));
            damp[i].setup(dampHz);
            modRate[i] = (float)((0.07 + 0.053 * i) / SR);
            modPhase[i] = (float)(i * 0.77 / kTwoPiD);
        }
        modDepth = (float)(0.00028 * SR);
        static const double apMs[2][4] = { { 12.73, 4.77, 3.59, 9.31 }, { 11.83, 5.21, 3.97, 8.71 } };
        for (int c = 0; c < 2; ++c)
        {
            hp[c][0].highpass(hpHz, 0.54119610); hp[c][1].highpass(hpHz, 1.30656296);
            for (int a = 0; a < 4; ++a) { apLen[c][a] = std::max(1, (int)(apMs[c][a] * scale)); ap[c][a].prepare(apLen[c][a] + 2); }
        }
        decay.setup(0.15); decay.snap(3.0f); updateGains(3.0f);
        reset();
    }
    void reset()
    {
        for (auto& l : lines) l.reset();
        for (auto& d : damp) d.reset();
        for (int c = 0; c < 2; ++c) { for (auto& h : hp[c]) h.reset(); for (auto& a : ap[c]) a.reset(); }
        counter = 0;
    }
    void setDecay(float s) { decay.set(s); }
    void process(float inL, float inR, float& outL, float& outR)
    {
        const float t60 = decay.next();
        if (++counter >= 16) { counter = 0; updateGains(t60); }
        float in[2] = { inL, inR };
        for (int c = 0; c < 2; ++c)
        {
            float s = hp[c][1].process(hp[c][0].process(in[c]));
            for (int a = 0; a < 2; ++a) { const float d = ap[c][a].readInt(apLen[c][a] - 1); const float v = s + 0.62f * d; ap[c][a].push(v); s = d - 0.62f * v; }
            in[c] = s;
        }
        float y[L];
        for (int i = 0; i < L; ++i)
        {
            modPhase[i] += modRate[i];
            if (modPhase[i] >= 1.0f) modPhase[i] -= 1.0f;
            y[i] = damp[i].process(lines[i].readLin(len[i] + modDepth * sin01(modPhase[i]))) * gain[i];
        }
        outL = 0.55f * (y[0] - y[1] + y[2] + y[3] - y[4] + y[5] - y[6] + y[7]);
        outR = 0.55f * (y[0] + y[1] - y[2] + y[3] + y[4] - y[5] - y[6] - y[7]);
        for (int h = 1; h < L; h <<= 1)
            for (int i = 0; i < L; i += h << 1)
                for (int j = i; j < i + h; ++j) { const float a = y[j], b = y[j + h]; y[j] = a + b; y[j + h] = a - b; }
        for (int i = 0; i < L; ++i) lines[i].push(flushD(y[i] * 0.35355339f + ((i & 1) ? in[1] : in[0]) * 0.5f));
    }
private:
    void updateGains(float t60) { for (int i = 0; i < L; ++i) gain[i] = (float)std::pow(10.0, -3.0 * (double)len[i] / ((double)t60 * SR)); }
    DLine lines[L];
    LP1 damp[L];
    float len[L] = {}, gain[L] = {}, modRate[L] = {}, modPhase[L] = {}, modDepth = 10;
    BQ hp[2][2];
    DLine ap[2][4];
    int apLen[2][4] = {};
    Ramp decay;
    int counter = 0;
};

// ------------------------------------------------------------------------------------------------
// a light 4-line FDN reverb for the tablet: integer delay taps (no interpolation), a 500 Hz high-pass in front,
// one-pole damping in the loop, Householder mixing; decay set by a T60 in seconds
class LiteVerb
{
public:
    void prepare()
    {
        static const int L[4] = { 1559, 1867, 2207, 2593 };
        for (int i = 0; i < 4; ++i) { len[i] = L[i]; line[i].assign(4096, 0.0f); }
        hp[0].setup(500.0); hp[1].setup(500.0);
        setDecay(3.0f, 0.4f);
    }
    void reset() { for (auto& l : line) std::fill(l.begin(), l.end(), 0.0f); for (float& v : lp) v = 0; w = 0; hp[0].reset(); hp[1].reset(); }
    void setDecay(float t60, float damp)
    {
        if (t60 == lastT && damp == lastD) return;
        lastT = t60; lastD = damp;
        for (int i = 0; i < 4; ++i) g[i] = (float)std::pow(10.0, -3.0 * len[i] / (std::max(0.1f, t60) * SR));
        a = 1.0f - clampf(damp, 0.0f, 0.95f);
    }
    void process(float inL, float inR, float& outL, float& outR)
    {
        const float xl = inL - hp[0].process(inL), xr = inR - hp[1].process(inR); // one-pole high-pass
        float o[4];
        for (int i = 0; i < 4; ++i) { o[i] = line[i][(size_t)((w - len[i]) & 4095)]; lp[i] += a * (o[i] - lp[i]); }
        const float sum = 0.5f * (lp[0] * g[0] + lp[1] * g[1] + lp[2] * g[2] + lp[3] * g[3]);
        const float in[4] = { xl, xr, xr, xl };
        for (int i = 0; i < 4; ++i) line[i][(size_t)w] = flushD(lp[i] * g[i] - sum + 0.35f * in[i]);
        w = (w + 1) & 4095;
        outL = 0.9f * (o[0] - o[2]); outR = 0.9f * (o[1] - o[3]);
    }
private:
    std::vector<float> line[4];
    int len[4] = {}, w = 0;
    float g[4] = {}, lp[4] = {}, a = 0.6f, lastT = -1, lastD = -1;
    LP1 hp[2];
};

// ------------------------------------------------------------------------------------------------
// the gumball machine: generative stutter (port)
class Stutter
{
public:
    enum Type { roll2 = 0, roll3, roll4, roll5, delay32, recursive, bounce, expand, freeze, jump, numTypes };
    float amount = 0, bnc = 0.5f, sway = 0, cutup = 0.25f;
    bool on = false;
    int events = 0;
    bool engaged() const { return on || presence > 0; }
    void prepare()
    {
        int size = 1;
        while (size < (int)(SR * 8.0)) size <<= 1;
        mask = size - 1;
        for (auto& b : ring) b.assign((size_t)size, 0.0f);
        fadeLen = std::max(16, (int)(0.0015 * SR));
        presenceStep = (float)(1.0 / (0.03 * SR));
        rng.seed(0x57A7);
        now = 0; lastStep = -1; active = false; tail = 0;
    }
    void begin(double bpm, double beat)
    {
        stepLen = std::max(32, (int)(SR * 60.0 / std::max(30.0, bpm) / 4.0));
        inc = bpm / 60.0 * 4.0 / SR;
        pos16 = beat * 4.0;
    }
    void tick(float& l, float& r)
    {
        const float xl = l, xr = r;
        ring[0][(size_t)(now & mask)] = xl;
        ring[1][(size_t)(now & mask)] = xr;
        const double f = std::floor(pos16);
        int64_t k = (int64_t)f;
        if ((k & 1) && (pos16 - f) < 0.45 * (double)sway) --k;
        if (k != lastStep) { lastStep = k; if (on && amount > 0) onStep(); }
        pos16 += inc;
        if (!on && presence <= 0) { active = false; tail = 0; ++now; return; }
        if (active) render(xl, xr, l, r);
        else if (tail > 0) { const float g = 1.0f - (float)tail / (float)fadeLen; l = xl * g; r = xr * g; --tail; }
        if (!on || presence < 1)
        {
            presence = clampf(presence + (on ? presenceStep : -presenceStep), 0, 1);
            l = xl + presence * (l - xl); r = xr + presence * (r - xr);
        }
        ++now;
    }
private:
    void add(int len, float g) { if (len > 0 && nI < 400) { intervals[nI] = len; gains[nI] = g; ++nI; } }
    void onStep()
    {
        if (active || rng.uni() >= amount) return;
        const float b = clampf(bnc, 0, 1), cut = clampf(cutup, 0, 1);
        const float w[numTypes] = { (1 - b), (1 - b) * 0.7f, (1 - b) * 0.6f, (1 - b) * 0.4f, (1 - b) * 0.5f, 0.25f + 0.5f * b, b, b * 0.6f, b * 0.6f, cut * 1.2f };
        float total = 0;
        for (float v : w) total += v;
        if (total <= 0) return;
        float pick = rng.uni() * total;
        int ti = 0;
        while (ti < numTypes - 1 && pick >= w[ti]) { pick -= w[ti]; ++ti; }
        type = (Type)ti;
        const bool elsewhere = type == jump || rng.uni() < cut;
        src = elsewhere ? now - (int64_t)stepLen * (1 + rng.integer(15)) : now;
        liveFirst = !elsewhere;
        nI = 0;
        const int S = stepLen;
        switch (type)
        {
            case roll2: case roll3: case roll4: case roll5: { const int kk = 2 + (int)type; for (int j = 0; j < kk; ++j) add(j == kk - 1 ? S - (kk - 1) * (S / kk) : S / kk, 1); break; }
            case delay32: add(S, 1); break;
            case recursive: for (int lv = 1; lv <= 4; ++lv) { const int len = S >> lv, cnt = 1 << (lv - 1); for (int j = 0; j < cnt * 2 && nI < 64; ++j) add(len, 1); } break;
            case bounce: case expand:
            {
                float len = 0.75f * (float)S, g = 1;
                const float stop = (float)(0.0015 * SR);
                while (len > stop && nI < 400) { add((int)len, g); len *= 0.82f; g *= 0.97f; }
                if (type == expand)
                {
                    std::reverse(intervals, intervals + nI);
                    std::reverse(gains, gains + nI);
                    src = now - (int64_t)intervals[nI - 1] - (elsewhere ? (int64_t)stepLen * (1 + rng.integer(14)) : 0);
                    liveFirst = false;
                }
                break;
            }
            case freeze:
            {
                const int width = std::max(8, (int)(SR * (0.020 + 0.060 * rng.uni())));
                const int steps = 1 + rng.integer(2);
                for (int j = 0; j < (S * steps) / width && j < 400; ++j) add(width, 1);
                if (!elsewhere) src = now - width;
                liveFirst = false;
                break;
            }
            case jump: add(S, 1); break;
            default: break;
        }
        if (nI == 0) return;
        active = true; grain = 0; tPos = 0;
        ++events;
    }
    float window(int pos, int len) const
    {
        const int fl = std::min(fadeLen, std::max(1, len / 3));
        if (pos < fl) return (float)(pos + 1) / (float)fl;
        if (pos >= len - fl) return (float)(len - pos) / (float)fl;
        return 1;
    }
    float readRing(int c, int64_t at) const { return ring[c][(size_t)(at & mask)]; }
    void render(float xl, float xr, float& yl, float& yr)
    {
        const int len = intervals[grain];
        if (type == delay32)
        {
            const int64_t back = now - (int64_t)(stepLen / 2);
            const float e = tPos < fadeLen ? (float)tPos / fadeLen : (tPos >= len - fadeLen ? (float)(len - tPos) / fadeLen : 1.0f);
            yl = xl + 0.55f * e * readRing(0, back); yr = xr + 0.55f * e * readRing(1, back);
        }
        else if (grain == 0 && liveFirst)
        {
            const int fl = std::min(fadeLen, std::max(1, len / 3));
            const float g = (nI > 1 && tPos >= len - fl) ? (float)(len - tPos) / fl : 1.0f;
            yl = xl * g; yr = xr * g;
        }
        else
        {
            const float g = gains[grain] * window(tPos, len);
            yl = g * readRing(0, src + tPos); yr = g * readRing(1, src + tPos);
        }
        if (++tPos >= len) { tPos = 0; if (++grain >= nI) { active = false; tail = fadeLen; } }
    }
    double pos16 = 0, inc = 0;
    std::vector<float> ring[2];
    int64_t mask = 0, now = 0, src = 0, lastStep = -1;
    float presence = 0, presenceStep = 0.001f;
    int fadeLen = 72, stepLen = 6000, grain = 0, tPos = 0, tail = 0;
    bool active = false, liveFirst = true;
    Type type = roll2;
    int intervals[400];
    float gains[400];
    int nI = 0;
    R64 rng;
};

// ------------------------------------------------------------------------------------------------
// the balloon store: SoundGrain's FX balls + a ring mod (port), each added to what reaches it
class StoreFX
{
public:
    static constexpr int kNum = 11;
    enum Kind { reverb = 0, delay, disto, waveguide, complexRes, degrade, harmonizer, clipper, phaser, allpassWG, ringMod };
    struct Info { const char* name; const char* c1; float lo1, hi1, def1; bool log1; const char* u1; int pitch1; const char* c2; float lo2, hi2, def2; bool log2; const char* u2; };
    static const Info* infos()
    {
        static const Info list[kNum] = {
            { "reverb", "feedback", 0, 1, 0.75f, false, "", 0, "cutoff", 100, 15000, 5000, true, "Hz" },
            { "delay", "delay", 0.01f, 1, 0.25f, false, "s", 0, "feedback", 0, 1, 0.5f, false, "" },
            { "disto", "drive", 0, 1, 0.75f, false, "", 0, "slope", 0, 0.99f, 0.75f, false, "" },
            { "waveguide", "frequency", 20, 500, 100, true, "Hz", 1, "fall time", 1, 60, 30, false, "s" },
            { "resonator", "frequency", 20, 4000, 500, true, "Hz", 1, "decay", 0.001f, 5, 1, true, "s" },
            { "degrade", "bit depth", 2, 32, 8, true, "bits", 0, "sr scale", 0.01f, 1, 0.25f, true, "" },
            { "harmonizer", "transpose", -12, 12, -7, false, "st", 2, "feedback", 0, 1, 0.25f, false, "" },
            { "clipper", "threshold", 0.001f, 0.25f, 0.1f, true, "", 0, "cutoff", 100, 15000, 5000, true, "Hz" },
            { "phaser", "lfo freq", 0.05f, 10, 0.3f, true, "Hz", 0, "feedback", 0, 1, 0.5f, false, "" },
            { "detuned", "frequency", 20, 500, 100, true, "Hz", 1, "detune", 0, 1, 0.5f, false, "" },
            { "ring mod", "frequency", 20, 5000, 440, true, "Hz", 1, "follow", 0, 1, 0.3f, false, "" },
        };
        return list;
    }
    struct Set { bool owned = false; float c1 = 0, c2 = 0, level = 1, width = 0.5f; };

    void prepare()
    {
        static const int rvLen[8] = { 2473, 2767, 3217, 3557, 3907, 4127, 2143, 1933 };
        for (int i = 0; i < 8; ++i) { rv.lines[i].prepare(rvLen[i] + 8); rv.len[i] = (float)rvLen[i]; }
        dl.line.prepare((int)(1.05 * SR) + 8);
        wg.line.prepare((int)(SR / 20.0) + 16);
        hz.line.prepare((int)(0.25 * SR) + 8);
        ap.line.prepare((int)(SR / 20.0) + 16);
        for (auto& a : ap.ap) a.prepare((int)(SR / 20.0) + 16);
        fadeCoef = (float)(1.0 - std::exp(-1.0 / (0.03 * SR)));
        smoothCoef = (float)(1.0 - std::exp(-1.0 / (0.05 * SR)));
        for (int i = 0; i < kNum; ++i)
        {
            for (int k = 0; k < 2; ++k) { decorLen[i][k] = std::max(8, (int)(SR * 0.001 * (k == 0 ? 4.7 + 0.37 * i : 7.9 + 0.53 * i))); decor[i][k].prepare(decorLen[i][k] + 4); }
            gain[i] = 0;
        }
    }
    static double snapHz(double hz, int scale)
    {
        const double root = 261.6255653;
        const double cents = 1200.0 * std::log2(std::max(1.0, hz) / root);
        return root * std::exp2(quantiseCents(scale, (float)cents) / 1200.0);
    }
    void beginBlock(const Set* set, int scale)
    {
        for (int e = 0; e < kNum; ++e)
        {
            const Set& s = set[e];
            target[e] = s.owned ? 1.0f : 0.0f;
            live[e] = !(target[e] == 0 && gain[e] < 1e-5f);
            if (!live[e]) { if (gain[e] != 0) { gain[e] = 0; resetEffect(e); } continue; }
            level[e] = s.level; width[e] = clampf(s.width, 0, 1);
            prepareBlock(e, s, scale);
        }
    }
    bool isLive(int e) const { return live[e]; }
    void tickOne(int e, float& l, float& r)
    {
        if (!live[e]) return;
        gain[e] += fadeCoef * (target[e] - gain[e]);
        const float x = 0.5f * (l + r);
        const float dc = x - dcX[e] + 0.995f * dcY[e];
        dcX[e] = x; dcY[e] = flushD(dc);
        const float y = tick(e, dc) * level[e] * gain[e];
        const float w = width[e];
        float side = 0;
        if (w > 0)
        {
            float v = y;
            for (int k = 0; k < 2; ++k) { auto& line = decor[e][k]; const float d = line.readInt(decorLen[e][k] - 1); const float out = d - 0.6f * v; line.push(v + 0.6f * out); v = out; }
            side = v;
        }
        const float c = 0.70710678f / std::sqrt(1.0f + w * w);
        l += c * (y + w * side); r += c * (y - w * side);
    }
private:
    void resetEffect(int e)
    {
        switch (e)
        {
            case reverb: for (auto& l : rv.lines) l.reset(); for (auto& v : rv.lp) v = 0; break;
            case delay: dl.line.reset(); break;
            case disto: ds.y = 0; break;
            case waveguide: wg.line.reset(); wg.prev = 0; break;
            case complexRes: cx.re = cx.im = 0; break;
            case harmonizer: hz.line.reset(); break;
            case phaser: for (auto& z : ph.z) z = 0; ph.last = 0; break;
            case allpassWG: ap.line.reset(); for (auto& a : ap.ap) a.reset(); break;
            case ringMod: rm.env = 0; break;
            default: break;
        }
        for (int k = 0; k < 2; ++k) decor[e][k].reset();
        dcX[e] = dcY[e] = 0;
    }
    void prepareBlock(int e, const Set& s, int scale)
    {
        switch (e)
        {
            case reverb: rv.fb = std::min(s.c1, 0.995f); rv.a = (float)std::exp(-kTwoPiD * clampf(s.c2, 20, (float)(SR * 0.45)) / SR); break;
            case delay: dl.target = clampf(s.c1, 0.01f, 1); dl.fb = std::min(s.c2, 0.995f); break;
            case disto: ds.d = 0.4f - 0.3999f * clampf(s.c1, 0, 1); ds.slope = clampf(s.c2, 0, 0.99f); break;
            case waveguide: { const double f = snapHz(s.c1, scale); wg.len = (float)std::min((double)wg.line.buf.size() - 8.0, SR / f); wg.g = (float)std::pow(0.01, 1.0 / (f * std::max(0.1, (double)s.c2))); wg.in = 1.5f * std::sqrt(1.0f - wg.g * wg.g); break; }
            case complexRes: { const double f = snapHz(s.c1, scale); const double r = std::exp(-1.0 / (std::max(0.001, (double)s.c2) * SR)); const double w = kTwoPiD * std::min(f, SR * 0.45) / SR; cx.cr = (float)(r * std::cos(w)); cx.ci = (float)(r * std::sin(w)); cx.norm = (float)(1.5 * std::sqrt(1.0 - r * r)); break; }
            case degrade: dg.steps = std::exp2(clampf(s.c1, 2, 32) - 1.0f); dg.rate = clampf(s.c2, 0.01f, 1); break;
            case harmonizer: hz.ratio = std::exp2(quantiseCents(scale, s.c1 * 100.0f) / 1200.0f); hz.fb = std::min(s.c2, 0.99f); hz.win = (float)(0.1 * SR); break;
            case clipper: cl.t = clampf(s.c1, 0.001f, 0.25f); cl.mul = 0.33f / cl.t; cl.f.lowpass(s.c2, 0.707); break;
            case phaser: ph.inc = (float)(kTwoPiD * s.c1 / SR); ph.fb = 0.85f * clampf(s.c2, 0, 1); ph.lo = std::log(200.0); ph.hi = std::log(5000.0); break;
            case ringMod: rm.inc = (float)(kTwoPiD * snapHz(s.c1, scale) / SR); rm.follow = clampf(s.c2, 0, 1); rm.atk = (float)(1.0 - std::exp(-1.0 / (0.003 * SR))); rm.rel = (float)(1.0 - std::exp(-1.0 / (0.120 * SR))); break;
            case allpassWG: { const double f = snapHz(s.c1, scale); ap.len = (float)std::min((double)ap.line.buf.size() - 8.0, SR / f); const float det = clampf(s.c2, 0, 1); static const float spread[3] = { 1.0f, 0.9981f, 0.9957f }; for (int k = 0; k < 3; ++k) ap.dly[k] = std::max(1.0f, ap.len * 0.5f * det * spread[k]); break; }
            default: break;
        }
    }
    float tick(int e, float x)
    {
        switch (e)
        {
            case reverb:
            {
                float y[8], sum = 0;
                for (int k = 0; k < 8; ++k) { const float o = rv.lines[k].readInt((int)rv.len[k]); rv.lp[k] = flushD(o + rv.a * (rv.lp[k] - o)); y[k] = rv.lp[k] * rv.fb; sum += y[k]; }
                const float j = 0.25f * sum;
                for (int k = 0; k < 8; ++k) rv.lines[k].push(x + j - y[k]);
                return 0.7f * 0.25f * sum;
            }
            case delay: { dl.time += smoothCoef * (dl.target - dl.time); const float y = dl.line.readLin(dl.time * (float)SR); dl.line.push(x + y * dl.fb); return y; }
            case disto: { const float v = std::atan2(x, ds.d) * 0.6366f; ds.y = flushD(v + (ds.y - v) * ds.slope); return 0.5f * ds.y; }
            case waveguide: { const float o = wg.line.read(wg.len - 0.5f); const float lp = 0.5f * (o + wg.prev); wg.prev = o; wg.line.push(x * wg.in + lp * wg.g); return softClipB(lp); }
            case complexRes: { const float re = x + cx.cr * cx.re - cx.ci * cx.im, im = cx.ci * cx.re + cx.cr * cx.im; cx.re = flushD(re); cx.im = flushD(im); return softClipB(cx.im * cx.norm); }
            case degrade: { dg.phase += dg.rate; if (dg.phase >= 1) { dg.phase -= 1; dg.held = std::round(x * dg.steps) / dg.steps; } return dg.held; }
            case harmonizer:
            {
                hz.phase += (1.0f - hz.ratio) / hz.win; hz.phase -= std::floor(hz.phase);
                const float p2 = hz.phase + 0.5f - std::floor(hz.phase + 0.5f);
                const float w1 = std::sin((float)kPiD * hz.phase), w2 = std::sin((float)kPiD * p2);
                const float y = hz.line.readLin(1 + hz.phase * hz.win) * w1 * w1 + hz.line.readLin(1 + p2 * hz.win) * w2 * w2;
                hz.line.push(x + y * hz.fb);
                return y;
            }
            case clipper: return cl.f.process(clampf(x, -cl.t, cl.t) * cl.mul);
            case phaser:
            {
                ph.ph += ph.inc; if (ph.ph > kTwoPiD) ph.ph -= kTwoPiD;
                if ((++ph.k & 15) == 0) { const double f = std::exp(ph.lo + (ph.hi - ph.lo) * (0.5 + 0.5 * std::sin(ph.ph))); const double tn = std::tan(kPiD * f / SR); ph.a = (float)((tn - 1) / (tn + 1)); }
                float v = x + ph.fb * ph.last;
                for (auto& z : ph.z) { const float y = ph.a * v + z; z = flushD(v - ph.a * y); v = y; }
                ph.last = tanhFast(v);
                return 0.7f * (x + v);
            }
            case allpassWG:
            {
                float v = ap.line.readLin(ap.len) * 0.999f;
                for (int k = 0; k < 3; ++k) { const float d = ap.ap[k].readLin(ap.dly[k]); const float in = v - 0.3f * d; ap.ap[k].push(in); v = d + 0.3f * in; }
                ap.line.push(x * 0.1f + v);
                return softClipB(0.6f * v);
            }
            case ringMod:
            {
                const float ax = std::fabs(x);
                rm.env = flushD(rm.env + (ax > rm.env ? rm.atk : rm.rel) * (ax - rm.env));
                rm.ph += (double)rm.inc * (1.0 + 6.0 * rm.follow * std::min(1.0f, rm.env * 3.0f));
                if (rm.ph > kTwoPiD) rm.ph -= kTwoPiD;
                return 1.4f * x * (float)std::sin(rm.ph);
            }
            default: return 0;
        }
    }
    struct { DLine lines[8]; float len[8] = {}, lp[8] = {}, fb = 0, a = 0; } rv;
    struct { DLine line; float time = 0.25f, target = 0.25f, fb = 0; } dl;
    struct { float d = 0.1f, slope = 0, y = 0; } ds;
    struct { DLine line; float len = 100, g = 0, in = 1, prev = 0; } wg;
    struct { float cr = 0, ci = 0, re = 0, im = 0, norm = 1; } cx;
    struct { float steps = 128, rate = 1, phase = 0, held = 0; } dg;
    struct { DLine line; float ratio = 1, fb = 0, win = 4410, phase = 0; } hz;
    struct { float t = 0.1f, mul = 1; BQ f; } cl;
    struct { float z[6] = {}, last = 0, a = 0; double ph = 0, lo = 0, hi = 0; float inc = 0, fb = 0; int k = 0; } ph;
    struct { DLine line, ap[3]; float len = 100, dly[3] = { 1, 1, 1 }; } ap;
    struct { double ph = 0; float inc = 0, follow = 0, env = 0, atk = 0, rel = 0; } rm;
    float fadeCoef = 0.001f, smoothCoef = 0.001f;
    float gain[kNum] = {}, dcX[kNum] = {}, dcY[kNum] = {}, target[kNum] = {}, level[kNum] = {}, width[kNum] = {};
    bool live[kNum] = {};
    DLine decor[kNum][2];
    int decorLen[kNum][2] = {};
};
} // namespace bal
} // namespace tf
