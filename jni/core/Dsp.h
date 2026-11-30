// Small DSP toolkit shared by every Tafel module. Header only, no allocation in the hot paths.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>
#include <algorithm>

namespace tf
{
constexpr float kPi = 3.14159265358979f;
constexpr float kTwoPi = 6.28318530717959f;

inline float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }
inline int clampi(int v, int a, int b) { return v < a ? a : (v > b ? b : v); }
inline float lerp(float a, float b, float t) { return a + (b - a) * t; }
inline float dbToGain(float db) { return std::pow(10.0f, db * 0.05f); }
inline float gainToDb(float g) { return 20.0f * std::log10(g > 1e-9f ? g : 1e-9f); }
inline float mtof(float m) { return 440.0f * std::pow(2.0f, (m - 69.0f) / 12.0f); }
inline float ftom(float f) { return 69.0f + 12.0f * std::log2(f > 1e-3f ? f : 1e-3f); }
inline float softclip(float x) { return x / (1.0f + std::fabs(x)); }
inline float tanhFast(float x)
{
    if (x > 4.97f) return 1.0f;
    if (x < -4.97f) return -1.0f;
    const float x2 = x * x;
    return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}
inline float hermite(float xm1, float x0, float x1, float x2, float t)
{
    const float c = (x1 - xm1) * 0.5f, v = x0 - x1, w = c + v, a = w + v + (x2 - x0) * 0.5f, b = w + a;
    return ((a * t - b) * t + c) * t + x0;
}
// fast sine for phase in [0,1)
inline float sin01(float ph)
{
    float x = ph - (float)(int)ph; // 0..1
    x = x * kTwoPi - kPi;          // -pi..pi
    const float y = 1.27323954f * x - 0.405284735f * x * std::fabs(x);
    return -(0.225f * (y * std::fabs(y) - y) + y);
}

// flush denormals on ARM VFP (NEON already flushes); call once at the top of each audio callback
inline void denormalsOff()
{
#if defined(__arm__)
    uint32_t fpscr;
    __asm__ volatile("vmrs %0, fpscr" : "=r"(fpscr));
    fpscr |= (1u << 24); // FZ
    __asm__ volatile("vmsr fpscr, %0" : : "r"(fpscr));
#endif
}

struct Rng
{
    uint32_t s = 0x12345678u;
    explicit Rng(uint32_t seed = 0x12345678u) : s(seed ? seed : 1u) {}
    uint32_t next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    float uni() { return (float)(next() >> 8) * (1.0f / 16777216.0f); } // 0..1
    float bi() { return uni() * 2.0f - 1.0f; }                         // -1..1
};

struct Smooth // one-pole parameter smoother
{
    float v = 0, k = 0.002f;
    void setTime(float ms) { k = 1.0f - std::exp(-1.0f / (0.001f * ms * kSRf())); }
    static float kSRf() { return 44100.0f; }
    void snap(float x) { v = x; }
    float step(float target) { v += (target - v) * k; return v; }
};

struct OnePole
{
    float z = 0, a = 0.1f;
    void setHz(float hz) { a = 1.0f - std::exp(-kTwoPi * hz / 44100.0f); }
    float lp(float x) { z += a * (x - z); return z; }
    float hp(float x) { z += a * (x - z); return x - z; }
};

// Cytomic/Simper state-variable filter (stable under fast modulation)
struct Svf
{
    float ic1 = 0, ic2 = 0, g = 0.1f, k = 1.0f, a1 = 0, a2 = 0, a3 = 0;
    void set(float hz, float q)
    {
        hz = clampf(hz, 10.0f, 20000.0f);
        g = std::tan(kPi * hz / 44100.0f);
        k = 1.0f / std::max(0.05f, q);
        a1 = 1.0f / (1.0f + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
    }
    // returns lp; bp/hp via refs
    inline float tick(float v0, float& bp, float& hp)
    {
        const float v3 = v0 - ic2;
        const float v1 = a1 * ic1 + a2 * v3;
        const float v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2.0f * v1 - ic1;
        ic2 = 2.0f * v2 - ic2;
        bp = v1;
        hp = v0 - k * v1 - v2;
        return v2;
    }
    inline float lp(float x) { float b, h; return tick(x, b, h); }
    inline float bp(float x) { float b, h; tick(x, b, h); return b; }
    inline float hp(float x) { float b, h; tick(x, b, h); return h; }
    void clear() { ic1 = ic2 = 0; }
};

struct Biquad
{
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    inline float tick(float x) { const float y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return y; }
    void peak(float hz, float q, float db)
    {
        const float A = std::pow(10.0f, db / 40.0f), w = kTwoPi * hz / 44100.0f, al = std::sin(w) / (2.0f * q), c = std::cos(w);
        const float a0 = 1.0f + al / A;
        b0 = (1.0f + al * A) / a0; b1 = -2.0f * c / a0; b2 = (1.0f - al * A) / a0; a1 = -2.0f * c / a0; a2 = (1.0f - al / A) / a0;
    }
    void lowshelf(float hz, float db)
    {
        const float A = std::pow(10.0f, db / 40.0f), w = kTwoPi * hz / 44100.0f, c = std::cos(w), s = std::sin(w);
        const float al = s / 2.0f * std::sqrt(2.0f), sa = 2.0f * std::sqrt(A) * al;
        const float a0 = (A + 1) + (A - 1) * c + sa;
        b0 = A * ((A + 1) - (A - 1) * c + sa) / a0; b1 = 2 * A * ((A - 1) - (A + 1) * c) / a0; b2 = A * ((A + 1) - (A - 1) * c - sa) / a0;
        a1 = -2 * ((A - 1) + (A + 1) * c) / a0; a2 = ((A + 1) + (A - 1) * c - sa) / a0;
    }
    void highshelf(float hz, float db)
    {
        const float A = std::pow(10.0f, db / 40.0f), w = kTwoPi * hz / 44100.0f, c = std::cos(w), s = std::sin(w);
        const float al = s / 2.0f * std::sqrt(2.0f), sa = 2.0f * std::sqrt(A) * al;
        const float a0 = (A + 1) - (A - 1) * c + sa;
        b0 = A * ((A + 1) + (A - 1) * c + sa) / a0; b1 = -2 * A * ((A - 1) + (A + 1) * c) / a0; b2 = A * ((A + 1) + (A - 1) * c - sa) / a0;
        a1 = 2 * ((A - 1) - (A + 1) * c) / a0; a2 = ((A + 1) - (A - 1) * c - sa) / a0;
    }
    void clear() { z1 = z2 = 0; }
};

// fractional delay line (power-of-two ring)
struct Delay
{
    std::vector<float> buf;
    int mask = 0, w = 0;
    void init(int maxSamples)
    {
        int n = 1;
        while (n < maxSamples + 4) n <<= 1;
        buf.assign(n, 0.0f);
        mask = n - 1;
        w = 0;
    }
    inline void push(float x) { buf[w] = x; w = (w + 1) & mask; }
    inline float tap(float d) const // d samples ago (>= 1)
    {
        const float rp = (float)w - d;
        int i = (int)std::floor(rp);
        const float f = rp - (float)i;
        const float a = buf[(i - 1) & mask], b = buf[i & mask], c = buf[(i + 1) & mask], e = buf[(i + 2) & mask];
        return hermite(a, b, c, e, f);
    }
    inline float tapInt(int d) const { return buf[(w - d) & mask]; }
    void clear() { std::fill(buf.begin(), buf.end(), 0.0f); }
};

// in-place radix-2 complex FFT, interleaved re/im, size N (power of two)
struct FFT
{
    int n = 0, logn = 0;
    std::vector<float> cs, sn;
    std::vector<int> rev;
    // each stage's twiddles side by side (the stage of half-size h uses [h-1, 2h-1)): the same values as cs/sn at
    // stride n/size, read contiguously; the inverse's are pre-negated (exact), so run() has no branch inside
    std::vector<float> twr, twi, twiInv;
    void init(int N)
    {
        n = N;
        logn = 0;
        while ((1 << logn) < N) ++logn;
        cs.resize(N / 2);
        sn.resize(N / 2);
        for (int i = 0; i < N / 2; ++i) { cs[i] = std::cos(kTwoPi * i / N); sn[i] = -std::sin(kTwoPi * i / N); }
        rev.resize(N);
        for (int i = 0; i < N; ++i)
        {
            int r = 0;
            for (int b = 0; b < logn; ++b) r |= ((i >> b) & 1) << (logn - 1 - b);
            rev[i] = r;
        }
        twr.assign(std::max(1, N - 1), 0.0f); twi.assign(twr.size(), 0.0f); twiInv.assign(twr.size(), 0.0f);
        work.assign(2 * (size_t)N, 0.0f);
        for (int size = 2; size <= N; size <<= 1)
        {
            const int half = size >> 1, step = N / size;
            for (int k = 0; k < half; ++k) { twr[half - 1 + k] = cs[k * step]; twi[half - 1 + k] = sn[k * step]; twiInv[half - 1 + k] = -sn[k * step]; }
        }
    }
    // the butterflies run on split real / imaginary arrays (contiguous: 4 at a time on NEON); the same operations on
    // every element as on interleaved data, so the same results. Scratch: an FFT is used by one thread at a time.
    mutable std::vector<float> work;
    // inverse: conj twiddles, no scaling (caller divides by n)
    void run(float* d, bool inverse) const
    {
        if ((int)work.size() < 2 * n) work.assign(2 * (size_t)n, 0.0f); // (init() sizes it: never on the audio thread)
        float* re = work.data();
        float* im = re + n;
        for (int i = 0; i < n; ++i) { const int r = rev[i]; re[i] = d[2 * r]; im[i] = d[2 * r + 1]; } // bit reversal
        const float* TI = inverse ? twiInv.data() : twi.data();
        // the first two stages unrolled (their loops would be 1 and 2 long), twiddles as in the table
        auto bf = [](float& yr, float& yi, float& xr, float& xi, float wr, float wi) {
            const float tr = xr * wr - xi * wi, ti = xr * wi + xi * wr;
            const float ar = yr, ai = yi;
            xr = ar - tr; xi = ai - ti; yr = ar + tr; yi = ai + ti;
        };
        if (n >= 2)
        {
            const float wr = twr[0], wi = TI[0];
            for (int st = 0; st < n; st += 2) bf(re[st], im[st], re[st + 1], im[st + 1], wr, wi);
        }
        if (n >= 4)
        {
            const float wr0 = twr[1], wi0 = TI[1], wr1 = twr[2], wi1 = TI[2];
            for (int st = 0; st < n; st += 4)
            {
                bf(re[st], im[st], re[st + 2], im[st + 2], wr0, wi0);
                bf(re[st + 1], im[st + 1], re[st + 3], im[st + 3], wr1, wi1);
            }
        }
        // then the stages two at a time (half h, then 2h, in one pass over each group of 4h): every element gets the
        // same two butterflies with the same twiddles as stage by stage, loaded and stored once instead of twice
        int size = 8;
        for (; size * 2 <= n; size <<= 2)
        {
            const int h = size >> 1;
            const float* __restrict WA = twr.data() + h - 1;
            const float* __restrict VA = TI + h - 1;
            const float* __restrict WB = twr.data() + 2 * h - 1;
            const float* __restrict VB = TI + 2 * h - 1;
            for (int st = 0; st < n; st += 4 * h)
            {
                float* __restrict r0 = re + st; float* __restrict i0 = im + st;
                float* __restrict r1 = r0 + h;  float* __restrict i1 = i0 + h;
                float* __restrict r2 = r0 + 2 * h; float* __restrict i2 = i0 + 2 * h;
                float* __restrict r3 = r0 + 3 * h; float* __restrict i3 = i0 + 3 * h;
                for (int k = 0; k < h; ++k)
                {
                    float a0r = r0[k], a0i = i0[k], a1r = r1[k], a1i = i1[k], a2r = r2[k], a2i = i2[k], a3r = r3[k], a3i = i3[k];
                    const float wa = WA[k], va = VA[k];
                    { const float tr = a1r * wa - a1i * va, ti = a1r * va + a1i * wa; const float yr = a0r, yi = a0i; a1r = yr - tr; a1i = yi - ti; a0r = yr + tr; a0i = yi + ti; }
                    { const float tr = a3r * wa - a3i * va, ti = a3r * va + a3i * wa; const float yr = a2r, yi = a2i; a3r = yr - tr; a3i = yi - ti; a2r = yr + tr; a2i = yi + ti; }
                    const float wb0 = WB[k], vb0 = VB[k], wb1 = WB[k + h], vb1 = VB[k + h];
                    { const float tr = a2r * wb0 - a2i * vb0, ti = a2r * vb0 + a2i * wb0; const float yr = a0r, yi = a0i; r2[k] = yr - tr; i2[k] = yi - ti; r0[k] = yr + tr; i0[k] = yi + ti; }
                    { const float tr = a3r * wb1 - a3i * vb1, ti = a3r * vb1 + a3i * wb1; const float yr = a1r, yi = a1i; r3[k] = yr - tr; i3[k] = yi - ti; r1[k] = yr + tr; i1[k] = yi + ti; }
                }
            }
        }
        for (; size <= n; size <<= 1)
        {
            const int half = size >> 1;
            const float* __restrict WR = twr.data() + half - 1;
            const float* __restrict WI = TI + half - 1;
            for (int st = 0; st < n; st += size)
            {
                float* __restrict ar = re + st;
                float* __restrict ai = im + st;
                float* __restrict br = re + st + half;
                float* __restrict bi = im + st + half;
                for (int k = 0; k < half; ++k)
                {
                    const float wr = WR[k], wi = WI[k];
                    const float xr = br[k], xi = bi[k];
                    const float tr = xr * wr - xi * wi, ti = xr * wi + xi * wr;
                    const float yr = ar[k], yi = ai[k];
                    br[k] = yr - tr; bi[k] = yi - ti;
                    ar[k] = yr + tr; ai[k] = yi + ti;
                }
            }
        }
        for (int i = 0; i < n; ++i) { d[2 * i] = re[i]; d[2 * i + 1] = im[i]; }
    }
};

// Real FFT of size N via an N/2 complex FFT. Spectrum: N/2+1 bins packed as re/im pairs (2N/2+2 floats).
struct RealFFT
{
    int n = 0;
    FFT c;
    std::vector<float> tmp, tw;
    void init(int N)
    {
        n = N;
        c.init(N / 2);
        tmp.assign(N + 2, 0.0f);
        tw.resize(N);
        for (int k = 0; k < N / 2; ++k) { tw[2 * k] = std::cos(kTwoPi * k / N); tw[2 * k + 1] = -std::sin(kTwoPi * k / N); }
    }
    // in: n real samples. out: (n/2+1)*2 floats
    void forward(const float* in, float* out)
    {
        const int h = n / 2;
        for (int i = 0; i < n; ++i) tmp[i] = in[i];
        c.run(tmp.data(), false);
        // split
        const float z0r = tmp[0], z0i = tmp[1];
        out[0] = z0r + z0i; out[1] = 0;
        out[2 * h] = z0r - z0i; out[2 * h + 1] = 0;
        for (int k = 1; k < h; ++k)
        {
            const float ar = tmp[2 * k], ai = tmp[2 * k + 1], br = tmp[2 * (h - k)], bi = -tmp[2 * (h - k) + 1];
            const float er = 0.5f * (ar + br), ei = 0.5f * (ai + bi);
            const float orr = 0.5f * (ai - bi), oi = -0.5f * (ar - br);
            const float wr = tw[2 * k], wi = tw[2 * k + 1];
            out[2 * k] = er + (orr * wr - oi * wi);
            out[2 * k + 1] = ei + (orr * wi + oi * wr);
        }
    }
    // in: (n/2+1)*2 floats spectrum; out: n real samples (scaled by 1/n)
    void inverse(const float* in, float* out)
    {
        const int h = n / 2;
        for (int k = 0; k < h; ++k)
        {
            const float ar = in[2 * k], ai = in[2 * k + 1], br = in[2 * (h - k)], bi = -in[2 * (h - k) + 1];
            const float er = 0.5f * (ar + br), ei = 0.5f * (ai + bi);
            const float dr = 0.5f * (ar - br), di = 0.5f * (ai - bi);
            const float wr = tw[2 * k], wi = -tw[2 * k + 1]; // conj
            const float orr = dr * wr - di * wi, oi = dr * wi + di * wr;
            tmp[2 * k] = er - oi;
            tmp[2 * k + 1] = ei + orr;
        }
        c.run(tmp.data(), true);
        // tmp holds z[m] = x[2m] + i x[2m+1] times h; scale so forward->inverse is identity
        for (int i = 0; i < n; ++i) out[i] = tmp[i] * (1.0f / (float)h);
    }
};

// compact stereo reverb (4-line FDN with modulation) for modules that want their own room
struct MiniVerb
{
    Delay d[4], pre;
    float fb[4] = {}, lp[4] = {};
    float size = 0.7f, damp = 0.4f, mod = 0.3f;
    float ph = 0;
    const float len[4] = { 1557.0f, 1617.0f, 1491.0f, 1422.0f };
    void init() { for (auto& x : d) x.init(8192); pre.init(4410); }
    void process(float inL, float inR, float& outL, float& outR)
    {
        ph += 0.7f / 44100.0f;
        if (ph > 1) ph -= 1;
        const float m = mod * 12.0f * sin01(ph);
        float o[4];
        const float scale = 0.6f + size * 1.6f;
        for (int i = 0; i < 4; ++i) o[i] = d[i].tap(len[i] * scale + (i & 1 ? m : -m));
        // Householder mix
        const float s = (o[0] + o[1] + o[2] + o[3]) * 0.5f;
        const float g = 0.55f + 0.44f * size;
        const float a = 0.15f + 0.8f * damp;
        float in[4] = { inL, inR, inL, inR };
        for (int i = 0; i < 4; ++i)
        {
            float v = (o[i] - s) * g;
            lp[i] += (v - lp[i]) * (1.0f - a * 0.9f);
            d[i].push(lp[i] + in[i] * 0.35f);
        }
        outL = (o[0] + o[2]) * 0.5f;
        outR = (o[1] + o[3]) * 0.5f;
    }
    void clear() { for (auto& x : d) x.clear(); for (float& v : lp) v = 0; }
};

// ADSR (linear attack, exponential decay/release), times in seconds
struct Adsr
{
    enum { IDLE, A, D, S, R } stage = IDLE;
    float v = 0, a = 0.01f, d = 0.2f, s = 0.7f, r = 0.3f;
    void on() { stage = A; }
    void off() { if (stage != IDLE) stage = R; }
    void kill() { stage = IDLE; v = 0; }
    bool active() const { return stage != IDLE; }
    inline float tick()
    {
        switch (stage)
        {
            case A: v += 1.0f / (std::max(0.0005f, a) * 44100.0f); if (v >= 1) { v = 1; stage = D; } break;
            case D: v += (s - v) * (1.0f - std::exp(-1.0f / (std::max(0.001f, d) * 44100.0f * 0.3f))); if (std::fabs(v - s) < 1e-4f) stage = S; break;
            case S: v = s; break;
            case R: v -= v * (1.0f - std::exp(-1.0f / (std::max(0.001f, r) * 44100.0f * 0.3f))); if (v < 1e-5f) { v = 0; stage = IDLE; } break;
            default: break;
        }
        return v;
    }
};

// musical scales: semitone sets
struct Scales
{
    static int count() { return 10; }
    static const char* name(int i)
    {
        static const char* n[] = { "chromatic", "major", "minor", "dorian", "pentatonic", "minor pent", "whole tone", "hirajoshi", "phrygian", "lydian" };
        return n[clampi(i, 0, 9)];
    }
    static float quantize(float semis, int scale)
    {
        static const int sets[10][12] = {
            {0,1,2,3,4,5,6,7,8,9,10,11}, {0,2,4,5,7,9,11,-1}, {0,2,3,5,7,8,10,-1}, {0,2,3,5,7,9,10,-1},
            {0,2,4,7,9,-1}, {0,3,5,7,10,-1}, {0,2,4,6,8,10,-1}, {0,2,3,7,8,-1}, {0,1,3,5,7,8,10,-1}, {0,2,4,6,7,9,11,-1} };
        scale = clampi(scale, 0, 9);
        const float oct = std::floor(semis / 12.0f);
        const float r = semis - oct * 12.0f;
        float best = 0, bd = 99;
        for (int i = 0; i < 12; ++i)
        {
            const int s = sets[scale][i];
            if (s < 0 || (i > 0 && s == 0)) break;
            for (int o = -1; o <= 1; ++o)
            {
                const float c = (float)s + 12.0f * o;
                if (std::fabs(c - r) < bd) { bd = std::fabs(c - r); best = c; }
            }
        }
        return oct * 12.0f + best;
    }
};
}
