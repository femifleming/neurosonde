#pragma once
// Spreekbuis DSP building blocks: filters, sample voices, grains, whisperizer, vowel chart, g generator.
#include <cmath>
#include <cstdint>
#include <vector>
#include <array>
#include <algorithm>

namespace sb {

constexpr float kPi = 3.14159265358979f;

struct Rng {
    uint32_t s = 0x9e3779b9u;
    float next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return (float) (s & 0xffffff) / 16777216.0f; } // 0..1
    float bi() { return next() * 2.0f - 1.0f; }
};

// TPT state-variable filter (Zavalishin), band/low/high outputs
struct Svf {
    float g = 0, k = 1, a1 = 0, a2 = 0, a3 = 0, ic1 = 0, ic2 = 0;
    void set(float freq, float q, float sr) {
        freq = std::clamp(freq, 20.0f, sr * 0.45f);
        g = std::tan(kPi * freq / sr); k = 1.0f / std::max(0.05f, q);
        a1 = 1.0f / (1.0f + g * (g + k)); a2 = g * a1; a3 = g * a2;
    }
    void reset() { ic1 = ic2 = 0; }
    // returns band; low/high via refs
    float process(float x, float& lp, float& hp) {
        float v3 = x - ic2, v1 = a1 * ic1 + a2 * v3, v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2 * v1 - ic1; ic2 = 2 * v2 - ic2;
        lp = v2; hp = x - k * v1 - v2;
        return v1;
    }
    float bp(float x) { float l, h; return process(x, l, h); }
    float lp(float x) { float l, h; process(x, l, h); return l; }
    float hp(float x) { float l, h; process(x, l, h); return h; }
};

// the same as readS16 on a raw pointer + size (the block renders: no vector bounds per sample)
inline float readS16p(const int16_t* d, size_t sz, double pos) {
    if (pos < 0) return 0;
    const size_t i = (size_t) pos;
    if (i + 1 >= sz) return i < sz ? d[i] * (1.0f / 32768.0f) : 0.0f;
    const float f = (float) (pos - (double) i);
    return ((float) d[i] + (float) (d[i + 1] - d[i]) * f) * (1.0f / 32768.0f);
}

inline float readS16(const std::vector<int16_t>& d, double pos) {
    if (pos < 0) return 0;
    size_t i = (size_t) pos;
    if (i + 1 >= d.size()) return i < d.size() ? d[i] / 32768.0f : 0.0f;
    float f = (float) (pos - (double) i);
    return (d[i] + (d[i + 1] - d[i]) * f) / 32768.0f;
}

// One-shot sample voice (word / sentence playback)
struct OneShot {
    const std::vector<int16_t>* data = nullptr;
    double pos = 0, inc = 1;
    int item = -1;
    float gain = 1, pan = 0, fade = 1;
    bool active = false;
    void start(const std::vector<int16_t>* d, int it, double increment, float g = 1, float p = 0) {
        data = d; item = it; pos = 0; inc = increment; gain = g; pan = p; active = d && !d->empty(); fade = 1;
    }
    float tick() {
        if (!active) return 0;
        float v = readS16(*data, pos) * gain;
        pos += inc;
        if (pos >= (double) data->size()) active = false;
        return v;
    }
    // Tafel: n samples at once, added into L (* gl) and R (* gr; R may be null)
    void render(float* L, float* R, int n, float gl, float gr) {
        if (!active) return;
        const int16_t* dp = data->data();
        const size_t sz = data->size();
        const double size = (double) sz;
        for (int k = 0; k < n; ++k) {
            const float v = readS16p(dp, sz, pos) * gain;
            pos += inc;
            L[k] += v * gl;
            if (R) R[k] += v * gr;
            if (pos >= size) { active = false; break; }
        }
    }
};

// Tafel low power: a 4-point half-band interpolator (x0, then (9 (x0 + x1) - (x-1 + x2)) / 16): a stage that runs at
// half the rate is brought back up to the full rate. run() makes n output samples for any n (an odd n carries one over).
struct Up2 {
    static constexpr int kUpMax = 512;   // most half-rate samples per runBuf call
    float h[4] {};
    bool carry = false;
    float cv = 0;
    void reset() { h[0] = h[1] = h[2] = h[3] = 0; carry = false; cv = 0; }
    // gen(j): the next half-rate sample, from the input at j (and j + 1 when j + 1 < n)
    template <class G> void run(float* out, int n, G&& gen) {
        int j = 0;
        if (carry && n > 0) { out[j++] = cv; carry = false; }
        while (j < n) {
            h[0] = h[1]; h[1] = h[2]; h[2] = h[3]; h[3] = gen(j);
            const float o = 0.5625f * (h[1] + h[2]) - 0.0625f * (h[0] + h[3]);
            out[j++] = h[1];
            if (j < n) out[j++] = o; else { carry = true; cv = o; }
        }
    }
    // the same from a buffer: need(n) half-rate samples, the k-th made from the input at first(n) + 2 k
    int first() const { return carry ? 1 : 0; }
    int need(int n) const { return (n - first() + 1) / 2; }
    void runBuf(float* out, int n, const float* hs) {
        if (n <= 0) return;
        int j = 0;
        if (carry) { out[j++] = cv; carry = false; }
        const int m = (n - j + 1) / 2;
        if (m == 0) return;
        // the window as one array: x[k] = h0 h1 h2 then hs (so every output is a plain function of x: vectorizes)
        float x[kUpMax + 4];
        x[0] = h[1]; x[1] = h[2]; x[2] = h[3];
        for (int k = 0; k < m; ++k) x[k + 3] = hs[k];
        const int full = (n - j) / 2;
        float* o = out + j;
        for (int k = 0; k < full; ++k) {
            o[2 * k] = x[k + 1];
            o[2 * k + 1] = 0.5625f * (x[k + 1] + x[k + 2]) - 0.0625f * (x[k] + x[k + 3]);
        }
        if (full < m) {   // an odd count left: the even sample now, the odd one next call
            o[2 * full] = x[full + 1];
            carry = true;
            cv = 0.5625f * (x[full + 1] + x[full + 2]) - 0.0625f * (x[full] + x[full + 3]);
        }
        h[0] = x[m - 1]; h[1] = x[m]; h[2] = x[m + 1]; h[3] = x[m + 2];
    }
    // decimate an input for runBuf: the pair average at first(n) + 2 k (the last one alone when n runs out)
    void decimate(const float* in, int n, float* hs) const {
        const int m = need(n), f = first(), full = (n - f) / 2;
        for (int k = 0; k < full; ++k) hs[k] = 0.5f * (in[f + 2 * k] + in[f + 2 * k + 1]);
        if (full < m) hs[full] = in[f + 2 * full];
    }
};


// a Hann window as a table (grains: no cos per grain per sample)
inline const float* hannTable() {
    static float t[1026];
    static bool made = false;
    if (!made) { for (int i = 0; i < 1026; ++i) t[i] = 0.5f - 0.5f * std::cos(2 * kPi * (float) i / 1024.0f); made = true; }
    return t;
}

// Granular cloud grain
struct Grain {
    const std::vector<int16_t>* data = nullptr;
    double pos = 0, inc = 1;
    int len = 0, age = 0;
    float panL = 0.7f, panR = 0.7f, gain = 1;
    bool active = false, whisper = false;
    float tick() {
        if (!active) return 0;
        const float ph = (float) age / (float) len * 1024.0f;
        const int pi = (int) ph;
        const float* ht = hannTable();
        const float w = ht[pi] + (ht[pi + 1] - ht[pi]) * (ph - (float) pi);
        float v = readS16(*data, pos) * w * gain;
        pos += inc; ++age;
        if (age >= len || pos < 0 || pos >= (double) data->size()) active = false;
        return v;
    }
    // Tafel: n samples at once: the panned grain into L / R, or (an English whisper grain) * 0.7 into W
    void render(float* L, float* R, float* W, int n) {
        const float* ht = hannTable();
        const int16_t* dp = data->data();
        const size_t sz = data->size();
        const double size = (double) sz;
        const float step = 1024.0f / (float) len;
        for (int k = 0; k < n && active; ++k) {
            const float ph = (float) age * step;
            const int pi = (int) ph;
            const float w = ht[pi] + (ht[pi + 1] - ht[pi]) * (ph - (float) pi);
            const float v = readS16p(dp, sz, pos) * w * gain;
            pos += inc; ++age;
            if (age >= len || pos < 0 || pos >= size) active = false;
            if (whisper) W[k] += v * 0.7f;
            else { L[k] += v * panL; R[k] += v * panR; }
        }
    }
};

// Tafel: 4-wide vectors (NEON on the tablet; aligned 4 so no member is over-aligned)
typedef float F4 __attribute__((vector_size(16), aligned(4)));
typedef int32_t I4 __attribute__((vector_size(16), aligned(4)));
typedef uint32_t U4 __attribute__((vector_size(16), aligned(4)));

// Noise vocoder: turns any voice into a whisper (band envelopes applied to white noise). Tafel: the 12 bands run four
// at a time (the same Svf band-passes and envelopes; each band its own white noise, from a 4-lane xorshift)
struct Whisperizer {
    static constexpr int N = 12, G = N / 4;
    struct Svf4 {
        F4 a1 {}, a2 {}, a3 {}, ic1 {}, ic2 {};
        void setLane(int k, const Svf& s) { a1[k] = s.a1; a2[k] = s.a2; a3[k] = s.a3; }
        F4 bp(F4 x) {
            const F4 v3 = x - ic2, v1 = a1 * ic1 + a2 * v3, v2 = ic2 + a2 * ic1 + a3 * v3;
            ic1 = v1 + v1 - ic1; ic2 = v2 + v2 - ic2;
            return v1;
        }
    };
    Svf4 an[G], sy[G];
    F4 env[G] {}, wgt[G] {};
    U4 rs = { 0x9e3779b9u, 0x7f4a7c15u, 0x85ebca6bu, 0xc2b2ae35u };
    float atk = 0, rel = 0, nGain = 1;   // nGain: white noise at a lower rate is denser per Hz (half rate: -3 dB)
    Svf hp;
    void prepare(float sr) {
        for (int i = 0; i < N; ++i) {
            float f = 180.0f * std::pow(7000.0f / 180.0f, (float) i / (N - 1));
            Svf t; t.set(f, 4.0f, sr);
            an[i / 4].setLane(i & 3, t); sy[i / 4].setLane(i & 3, t);
            wgt[i / 4][i & 3] = 1.0f + i * 0.25f;
        }
        for (int g = 0; g < G; ++g) { an[g].ic1 = an[g].ic2 = sy[g].ic1 = sy[g].ic2 = env[g] = F4 {}; }
        atk = 1 - std::exp(-1.0f / (0.002f * sr)); rel = 1 - std::exp(-1.0f / (0.03f * sr));
        hp.set(300, 0.7f, sr); nGain = std::sqrt(std::min(1.0f, sr / 44100.0f));
    }
    float process(float x) {
        const F4 xv = { x, x, x, x }, at = { atk, atk, atk, atk }, rl = { rel, rel, rel, rel };
        const I4 absMask = { 0x7fffffff, 0x7fffffff, 0x7fffffff, 0x7fffffff };
        const U4 m24 = { 0xffffffu, 0xffffffu, 0xffffffu, 0xffffffu };
        const float ns = nGain / 8388608.0f;
        const F4 nsc = { ns, ns, ns, ns }, nof = { nGain, nGain, nGain, nGain };
        F4 out {};
        for (int g = 0; g < G; ++g) {
            const F4 b = (F4) ((I4) an[g].bp(xv) & absMask);
            const I4 up = b > env[g];
            env[g] += (b - env[g]) * (F4) ((up & (I4) at) | (~up & (I4) rl));
            rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5;
            const F4 nv = __builtin_convertvector((I4) (rs & m24), F4) * nsc - nof;   // -1..1 white, * nGain
            out += sy[g].bp(nv) * env[g] * wgt[g];
        }
        return hp.hp(((out[0] + out[1]) + (out[2] + out[3])) * 2.5f);
    }
};

// The Dutch vowel chart: x = front(0)..back(1), y = close(0)..open(1); formants for an adult voice
struct Vowel { const char* ipa; float x, y, f1, f2, f3; };
inline const std::array<Vowel, 13>& vowelChart() {
    static const std::array<Vowel, 13> v { {
        { "i", 0.00f, 0.00f, 294, 2208, 2766 }, { "y", 0.30f, 0.00f, 305, 1730, 2208 }, { "u", 1.00f, 0.00f, 339, 810, 2200 },
        { "\xc9\xaa", 0.15f, 0.25f, 388, 2003, 2571 }, { "\xca\x8f", 0.40f, 0.25f, 410, 1625, 2150 },
        { "e", 0.05f, 0.38f, 407, 2017, 2553 }, { "\xc3\xb8", 0.35f, 0.38f, 443, 1497, 2260 }, { "o", 0.95f, 0.38f, 487, 911, 2450 },
        { "\xc9\x99", 0.50f, 0.52f, 500, 1500, 2500 }, { "\xc9\x94", 0.90f, 0.62f, 523, 866, 2550 },
        { "\xc9\x9b", 0.15f, 0.66f, 583, 1725, 2471 }, { "a", 0.35f, 1.00f, 795, 1301, 2565 }, { "\xc9\x91", 0.80f, 1.00f, 679, 1051, 2619 },
    } };
    return v;
}
// diphthong glide paths (start x,y -> end x,y): ɛi, œy, ʌu
struct Glide { const char* name; float x0, y0, x1, y1; };
inline const std::array<Glide, 3>& glides() {
    static const std::array<Glide, 3> g { { { "\xc9\x9bi", 0.15f, 0.66f, 0.02f, 0.05f }, { "\xc5\x93y", 0.40f, 0.62f, 0.30f, 0.02f },
                                            { "\xca\x8cu", 0.72f, 0.80f, 1.00f, 0.02f } } };
    return g;
}
inline void formantsAt(float x, float y, float& f1, float& f2, float& f3) {
    float w = 0, a = 0, b = 0, c = 0;
    for (auto& v : vowelChart()) {
        float d = (v.x - x) * (v.x - x) + (v.y - y) * (v.y - y);
        float k = 1.0f / (d * d + 1e-5f);
        w += k; a += k * v.f1; b += k * v.f2; c += k * v.f3;
    }
    f1 = a / w; f2 = b / w; f3 = c / w;
}

inline float polyBlep(float t, float dt) {
    if (t < dt) { t /= dt; return t + t - t * t - 1; }
    if (t > 1 - dt) { t = (t - 1) / dt; return t * t + t + t + 1; }
    return 0;
}

// Vowel pad: saw/noise (or input) through three formant band-passes
struct VowelVoice {
    Svf b1, b2, b3;
    float phase = 0, freq = 110, env = 0, gate = 0, sr = 48000;
    float cf1 = 500, cf2 = 1500, cf3 = 2500;
    Rng rng;
    void prepare(float s) { sr = s; b1.reset(); b2.reset(); b3.reset(); env = 0; }
    float osc(float noiseMix) { return oscAt(noiseMix, sr); }
    float oscAt(float noiseMix, float rate) {
        float dt = freq / rate;
        phase += dt; if (phase >= 1) phase -= 1;
        float saw = 2 * phase - 1 - polyBlep(phase, dt);
        return saw * (1 - noiseMix) + rng.bi() * noiseMix * 0.8f;
    }
    // x: source sample; formants already smoothed by caller
    float filter(float x, float f1, float f2, float f3, float q) {
        b1.set(f1, 6.0f * q, sr); b2.set(f2, 9.0f * q, sr); b3.set(f3, 12.0f * q, sr);
        return b1.bp(x) * 1.0f + b2.bp(x) * 0.7f + b3.bp(x) * 0.4f;
    }
};

// The Dutch g / ch: fricative noise, hard Holland /x/ <-> soft Flemish /ɣ/ (voiced)
struct GVoice {
    Svf r1, r2, lpv, raspLp;
    Rng rng;
    float sr = 48000, env = 0, gate = 0, freq = 262, phase = 0, raspPh = 0;
    float lastCentre = -1, lastQ = -1;
    void prepare(float s) { sr = s; r1.reset(); r2.reset(); lpv.reset(); env = 0; raspLp.set(40, 0.7f, s); lpv.set(900, 0.8f, s); lastCentre = lastQ = -1; }
    float tick(float soft, float rasp, float voicing, float harm, float relCoef) {
        float target = gate;
        env += (target > env ? 0.02f : relCoef) * (target - env);
        if (env < 1e-5f && gate == 0) return 0;
        float centre = std::clamp(freq * harm * (1.0f - 0.35f * soft), 300.0f, 9000.0f);
        float q = 7.0f - 5.0f * soft;
        if (centre != lastCentre || q != lastQ) { r1.set(centre, q, sr); r2.set(centre * 1.62f, q * 0.8f, sr); lastCentre = centre; lastQ = q; }   // Tafel: only on change
        float n = rng.bi();
        // uvular scrape: slow random amplitude flutter (~30 Hz)
        float fl = raspLp.lp(rng.bi() * 6.0f);
        float scrape = 1.0f + rasp * (0.8f * fl);
        float fric = (r1.bp(n) + 0.6f * r2.bp(n)) * scrape;
        // voicing (soft g): pulse at note pitch, low-passed
        float dt = freq / sr; phase += dt; if (phase >= 1) phase -= 1;
        float pulse = (phase < 0.12f ? 1.0f : -0.14f);
        float voiced = lpv.lp(pulse) * voicing * soft;
        return (fric * (1.2f - 0.5f * soft) + voiced * 0.6f) * env;
    }
    // Tafel: n samples added into out (* gain), the state in locals; the voiced pulse only when it sounds (a hard g
    // has none). Stops where tick() would return nothing but zeros.
    void render(float* out, int n, float soft, float rasp, float voicing, float harm, float relCoef, float gain) {
        float centre = std::clamp(freq * harm * (1.0f - 0.35f * soft), 300.0f, 9000.0f);
        float q = 7.0f - 5.0f * soft;
        if (centre != lastCentre || q != lastQ) { r1.set(centre, q, sr); r2.set(centre * 1.62f, q * 0.8f, sr); lastCentre = centre; lastQ = q; }
        Svf a = r1, b = r2, rl = raspLp, lv = lpv;
        Rng rg = rng;
        float e = env, ph = phase;
        const float g = gate, dt = freq / sr, fg = 1.2f - 0.5f * soft, vg = voicing * soft * 0.6f, ra = rasp * 0.8f;
        const float coef = g > e ? 0.02f : relCoef;   // (the env never crosses the gate: one side per call)
        for (int k = 0; k < n; ++k) {
            e += coef * (g - e);
            if (e < 1e-5f && g == 0) break;
            const float nz = rg.bi();
            const float scrape = 1.0f + ra * rl.lp(rg.bi() * 6.0f);
            float v = (a.bp(nz) + 0.6f * b.bp(nz)) * scrape * fg;
            if (vg != 0.0f) { ph += dt; if (ph >= 1) ph -= 1; v += lv.lp(ph < 0.12f ? 1.0f : -0.14f) * vg; }
            out[k] += v * e * gain;
        }
        r1 = a; r2 = b; raspLp = rl; lpv = lv; rng = rg; env = e; phase = ph;
    }
};

} // namespace sb
