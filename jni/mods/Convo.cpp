// ConvoSolution for Tafel (cv6): port of ~/convosolution (after the Tasty Chips ECR+ convolver).
//
// Two stereo convolvers A and B with a crossfade, each with its own response, start position,
// attack / release envelope, pitch (-2..+2 octaves), predelay, high-pass, stereo width; plus the
// tablet's additions: reverse, damping (the tail darkens as it goes), the "where you stand" distance,
// freeze (the input is held as a looping texture), tone tilt. Three LFOs (sine, triangle, saw,
// square, random, drift, Lorenz, Roessler, boid flock: ported from the original Lfo.h) with an
// 3 x 11 modulation matrix to the original's eleven destinations.
//
// Convolution: two-level non-uniform partitioned FFT convolution.
//   level A (audio thread): 128-sample partitions covering the first 4096 taps (256-point FFT);
//   level B (worker thread, the tablet's second core): 2048-sample partitions for the rest
//   (4096-point FFT). Level B has one whole block of slack (its first tap is 2 blocks in), so the
//   worker has 46 ms for each job. The wet path has 128 samples (2.9 ms) of latency.
// Responses are prepared (pitch, crop, envelope, reverse, damping, length, level match) and turned
// into partition spectra on a render thread; the audio thread swaps engines with a short crossfade.
// Engines come from a fixed pool and are never freed while the worker could still touch them.
#include "../core/Engine.h"
#include "../core/Dsp.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <thread>

namespace tf
{
namespace cv
{
// ------------------------------------------------------------------------------------------------
// LFOs (from ConvoSolution Source/dsp/Lfo.h)
enum LfoShape { kSine, kTriangle, kSaw, kSquare, kRandom, kDrift, kLorenz, kRossler, kBoid, kNumLfoShapes };

class Lfo
{
public:
    explicit Lfo(uint32_t seed = 1) : rng(seed * 2654435761u + 12345u)
    {
        lx = 0.1 + 0.3 * rnd(); ly = 0.0; lz = 20.0;
        rx = 1.0 + rnd(); ry = 1.0; rz = 1.0;
        for (auto& b : boids) { b.x = bip(); b.y = bip(); b.vx = bip(); b.vy = bip(); }
        from = bip(); to = bip();
    }
    float advance(int shape, double hz, double seconds)
    {
        const double cycles = hz * seconds;
        phase += cycles;
        bool wrapped = false;
        if (phase >= 1.0) { phase -= std::floor(phase); wrapped = true; }
        const double twoPi = 6.283185307179586;
        switch (shape)
        {
            case kSine: value = std::sin(twoPi * phase); break;
            case kTriangle: value = phase < 0.5 ? 4.0 * phase - 1.0 : 3.0 - 4.0 * phase; break;
            case kSaw: value = 2.0 * phase - 1.0; break;
            case kSquare: value = phase < 0.5 ? 1.0 : -1.0; break;
            case kRandom: if (wrapped) to = bip(); value = to; break;
            case kDrift:
                if (wrapped) { from = to; to = bip(); }
                value = from + (to - from) * (0.5 - 0.5 * std::cos(3.141592653589793 * phase));
                break;
            case kLorenz:
            {
                double t = cycles * 0.9;
                while (t > 0.0)
                {
                    const double h = std::min(t, 0.002);
                    const double dx = 10.0 * (ly - lx), dy = lx * (28.0 - lz) - ly, dz = lx * ly - (8.0 / 3.0) * lz;
                    lx += dx * h; ly += dy * h; lz += dz * h;
                    t -= h;
                }
                value = lx / 20.0;
                break;
            }
            case kRossler:
            {
                double t = cycles * 6.0;
                while (t > 0.0)
                {
                    const double h = std::min(t, 0.01);
                    const double dx = -ry - rz, dy = rx + 0.2 * ry, dz = 0.2 + rz * (rx - 5.7);
                    rx += dx * h; ry += dy * h; rz += dz * h;
                    t -= h;
                }
                value = rx / 11.0;
                break;
            }
            case kBoid:
            {
                double t = cycles * 2.5;
                while (t > 0.0) { const double h = std::min(t, 0.02); stepBoids(h); t -= h; }
                value = boids[0].x;
                break;
            }
            default: value = 0.0; break;
        }
        if (!std::isfinite(value)) { value = 0; lx = 0.1; ly = 0; lz = 20; rx = 1; ry = 1; rz = 1; }
        value = std::max(-1.0, std::min(1.0, value));
        return (float)value;
    }

private:
    struct Boid { double x, y, vx, vy; };
    double rnd() { rng = rng * 1664525u + 1013904223u; return (rng >> 8) / 16777216.0; }
    double bip() { return rnd() * 2.0 - 1.0; }
    void stepBoids(double h)
    {
        double cx = 0, cy = 0, avx = 0, avy = 0;
        for (const auto& b : boids) { cx += b.x; cy += b.y; avx += b.vx; avy += b.vy; }
        cx /= kBoids; cy /= kBoids; avx /= kBoids; avy /= kBoids;
        for (int i = 0; i < kBoids; ++i)
        {
            auto& b = boids[i];
            double ax = (cx - b.x) * 0.8 + (avx - b.vx) * 0.4 + bip() * 3.0;
            double ay = (cy - b.y) * 0.8 + (avy - b.vy) * 0.4 + bip() * 3.0;
            for (int j = 0; j < kBoids; ++j)
            {
                if (j == i) continue;
                const double dx = b.x - boids[j].x, dy = b.y - boids[j].y, d2 = dx * dx + dy * dy + 1e-4;
                if (d2 < 0.16) { ax += dx / d2 * 0.05; ay += dy / d2 * 0.05; }
            }
            ax -= b.x * b.x * b.x * 4.0;
            ay -= b.y * b.y * b.y * 4.0;
            b.vx += ax * h; b.vy += ay * h;
            const double sp = std::sqrt(b.vx * b.vx + b.vy * b.vy);
            if (sp > 1.6) { b.vx *= 1.6 / sp; b.vy *= 1.6 / sp; }
            else if (sp < 0.5 && sp > 1e-6) { b.vx *= 0.5 / sp; b.vy *= 0.5 / sp; }
            b.x += b.vx * h; b.y += b.vy * h;
        }
    }
    static constexpr int kBoids = 7;
    uint32_t rng;
    double phase = 0.0, value = 0.0, from = 0.0, to = 0.0;
    double lx, ly, lz, rx, ry, rz;
    Boid boids[kBoids];
};

// ------------------------------------------------------------------------------------------------
// the rooms
constexpr int kBundled = 8, kGenerated = 8, kUserRoom = 16, kRooms = 17;
static const char* kBundledFiles[kBundled] = { "bottledungeon", "falkland_palace", "hamilton_mausoleum", "lady_chapel",
                                               "middle_tunnel", "r1_omni", "terrys_warehouse", "york_minster" };

struct Src // a response before treatment (stereo, 44.1 kHz)
{
    std::vector<float> L, R;
    int room = -1;
};

static bool readWav16(const char* path, Src& s)
{
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    unsigned char h[12];
    if (fread(h, 1, 12, f) != 12 || h[0] != 'R' || h[8] != 'W') { fclose(f); return false; }
    int ch = 2, bits = 16, fmt = 1;
    unsigned char ck[8];
    bool ok = false;
    while (fread(ck, 1, 8, f) == 8)
    {
        const uint32_t len = ck[4] | ck[5] << 8 | ck[6] << 16 | (uint32_t)ck[7] << 24;
        if (!std::memcmp(ck, "fmt ", 4))
        {
            unsigned char b[64] = {};
            const size_t rd = std::min<uint32_t>(len, 64);
            if (fread(b, 1, rd, f) != rd) break;
            if (len > 64) fseek(f, len - 64, SEEK_CUR);
            fmt = b[0] | b[1] << 8;
            ch = b[2] | b[3] << 8;
            bits = b[14] | b[15] << 8;
        }
        else if (!std::memcmp(ck, "data", 4))
        {
            if (fmt != 1 || bits != 16 || ch < 1) break;
            const int frames = (int)(len / (2 * ch));
            std::vector<int16_t> d((size_t)frames * ch);
            const size_t got = fread(d.data(), 2, d.size(), f) / ch;
            s.L.resize(got);
            s.R.resize(got);
            for (size_t i = 0; i < got; ++i)
            {
                s.L[i] = d[i * ch] / 32768.0f;
                s.R[i] = d[i * ch + (ch > 1 ? 1 : 0)] / 32768.0f;
            }
            ok = got > 16;
            break;
        }
        else fseek(f, len + (len & 1), SEEK_CUR);
    }
    fclose(f);
    return ok;
}

// algorithmic responses (and stand-ins for the bundled rooms when their files are missing)
static void generate(int type, Src& s)
{
    Rng r(0x51ED + type * 977);
    float secs = 1.0f;
    switch (type)
    {
        case 0: secs = 0.7f; break;  // small room
        case 1: secs = 2.8f; break;  // plate
        case 2: secs = 3.5f; break;  // hall
        case 3: secs = 6.0f; break;  // vast
        case 4: secs = 2.5f; break;  // spring
        case 5: secs = 0.45f; break; // gated
        case 6: secs = 1.8f; break;  // bloom
        default: secs = 3.0f; break; // metal
    }
    const int n = (int)(secs * kSR);
    s.L.assign(n, 0.0f);
    s.R.assign(n, 0.0f);
    float rt60 = secs * 0.55f;
    if (type == 1) rt60 = 2.0f;
    if (type == 2) rt60 = 2.4f;
    if (type == 3) rt60 = 4.5f;
    const float k = 6.9078f / (rt60 * kSR); // -60 dB at rt60
    OnePole lpL, lpR;
    for (int c = 0; c < 2; ++c)
    {
        float* o = c ? s.R.data() : s.L.data();
        OnePole& lp = c ? lpR : lpL;
        float bright = type == 1 ? 0.95f : (type == 0 ? 0.5f : 0.35f);
        for (int i = 0; i < n; ++i)
        {
            const float t = (float)i / kSR;
            float env = std::exp(-k * i);
            float v = r.bi();
            switch (type)
            {
                case 5: env = t < 0.33f ? 1.0f : std::max(0.0f, 1.0f - (t - 0.33f) / 0.05f); break; // gated
                case 6: env = std::pow(std::min(1.0f, t / (secs * 0.92f)), 2.2f) * (t > secs * 0.92f ? std::max(0.0f, 1 - (t - secs * 0.92f) / (secs * 0.08f)) : 1.0f); break; // bloom (reverse swell)
                case 3: env *= std::min(1.0f, t / 0.25f); break; // vast: slow build
                default: break;
            }
            // the tail darkens as it decays
            const float cutoff = 400.0f + 15000.0f * bright * std::exp(-t * (type == 1 ? 0.6f : 1.6f));
            lp.setHz(cutoff);
            o[i] = lp.lp(v) * env;
        }
        // early reflections
        if (type == 0 || type == 2 || type == 3)
        {
            const int nr = type == 0 ? 10 : 16;
            for (int e = 0; e < nr; ++e)
            {
                const int at = (int)((0.003f + r.uni() * (type == 0 ? 0.03f : 0.08f)) * kSR);
                if (at < n) o[at] += (0.8f - 0.4f * r.uni()) * (r.uni() < 0.5f ? -1 : 1);
            }
        }
        o[0] += 0.6f; // the direct-ish first tap
    }
    if (type == 4) // spring: dispersive chirps repeating every ~37 ms
    {
        for (int c = 0; c < 2; ++c)
        {
            float* o = c ? s.R.data() : s.L.data();
            for (int i = 0; i < n; ++i) o[i] *= 0.25f;
            const int period = (int)((0.037f + 0.003f * c) * kSR);
            float amp = 0.9f;
            for (int at = 0; at < n; at += period, amp *= 0.82f)
            {
                double ph = 0;
                const int len = (int)(0.02f * kSR);
                for (int j = 0; j < len && at + j < n; ++j)
                {
                    const float tt = (float)j / len;
                    const float f = 4500.0f * std::pow(0.05f, tt);
                    ph += f / kSR;
                    o[at + j] += amp * 0.5f * sin01((float)ph) * (1.0f - tt);
                }
            }
        }
    }
    if (type == 7) // metal: an inharmonic tank
    {
        const float fr[] = { 211, 337, 523, 811, 1187, 1693, 2399, 3301 };
        for (int c = 0; c < 2; ++c)
        {
            float* o = c ? s.R.data() : s.L.data();
            for (int i = 0; i < n; ++i) o[i] *= 0.3f;
            for (int m = 0; m < 8; ++m)
            {
                const float f = fr[m] * (1.0f + 0.004f * c), d = 1.2f + 0.3f * m;
                float ph = r.uni();
                for (int i = 0; i < n; ++i)
                {
                    ph += f / kSR;
                    o[i] += 0.12f * sin01(ph) * std::exp(-(float)i / (kSR * (3.0f / d)));
                }
            }
        }
    }
}

// ------------------------------------------------------------------------------------------------
// one stereo convolver (two independent paths: L->L, R->R)
struct Conv
{
    enum State { FREE = 0, BUILDING, READY, ACTIVE, FADING, RETIRED };
    static constexpr int b = 128, NA = 256, BA = 129;
    // level B block: 2048 normally; 1024 under load (the audio thread's head halves to 2048 taps)
    static constexpr int BMAX = 2048, NBMAX = 4096, BBMAX = 2049;
    int B = 2048, NB = 4096, BB = 2049;
    static constexpr int kAcc = 8192;

    std::atomic<int> state { FREE };
    std::atomic<int64_t> posted { 0 }, done { 0 };
    int64_t retiredAt = 0;
    int len = 0;

    RealFFT fa, fb4, fb2; // fa: audio thread only; fb4 / fb2 (4096 / 2048): worker only
    RealFFT* fb = &fb4;
    int PA = 0, PB = 0;
    std::vector<float> HA[2], XA[2], HB[2], XB[2];
    int xaPos = 0, xbPos = 0;
    float inA[2][NA], inB[2][NBMAX];
    int fillA = 0, fillB = 0;
    int64_t jobsPosted = 0; // audio side
    float jobIn[2][2][NBMAX], jobOut[2][2][BMAX];
    float acc[2][kAcc];
    int64_t t = 0;
    float specA[2 * BA + 2], tA[NA], specB[2 * BBMAX + 2], tB[NBMAX];
    float gain = 0, target = 1, step = 0;
    int late = 0;

    Conv() { fa.init(NA); fb4.init(4096); fb2.init(2048); }

    void resetRun()
    {
        std::memset(inA, 0, sizeof(inA));
        std::memset(inB, 0, sizeof(inB));
        std::memset(acc, 0, sizeof(acc));
        std::memset(jobIn, 0, sizeof(jobIn));
        std::memset(jobOut, 0, sizeof(jobOut));
        fillA = fillB = 0;
        xaPos = xbPos = 0;
        t = 0;
        jobsPosted = 0;
        posted.store(0);
        done.store(0);
        late = 0;
        for (int c = 0; c < 2; ++c)
        {
            std::fill(XA[c].begin(), XA[c].end(), 0.0f);
            std::fill(XB[c].begin(), XB[c].end(), 0.0f);
        }
    }

    // render thread: build the partition spectra for a response
    void build(const float* h0, const float* h1, int n, int blockB = BMAX)
    {
        B = blockB == 1024 ? 1024 : 2048;
        NB = 2 * B;
        BB = B + 1;
        fb = B == 2048 ? &fb4 : &fb2;
        len = n;
        const int headLen = std::min(n, 2 * B);
        PA = std::max(1, (headLen + b - 1) / b);
        PB = n > 2 * B ? (n - 2 * B + B - 1) / B : 0;
        const float* hs[2] = { h0, h1 };
        std::vector<float> frame(NBMAX);
        for (int c = 0; c < 2; ++c)
        {
            HA[c].assign((size_t)PA * BA * 2, 0.0f);
            XA[c].assign((size_t)PA * BA * 2, 0.0f);
            for (int p = 0; p < PA; ++p)
            {
                std::fill(frame.begin(), frame.begin() + NA, 0.0f);
                for (int k = 0; k < b; ++k)
                {
                    const int i = p * b + k;
                    if (i < headLen) frame[k] = hs[c][i];
                }
                fa.forward(frame.data(), &HA[c][(size_t)p * BA * 2]);
            }
            HB[c].assign((size_t)std::max(1, PB) * BB * 2, 0.0f);
            XB[c].assign((size_t)std::max(1, PB) * BB * 2, 0.0f);
            for (int p = 0; p < PB; ++p)
            {
                std::fill(frame.begin(), frame.begin() + NB, 0.0f);
                for (int k = 0; k < B; ++k)
                {
                    const int i = 2 * B + p * B + k;
                    if (i < n) frame[k] = hs[c][i];
                }
                fb->forward(frame.data(), &HB[c][(size_t)p * BB * 2]);
            }
        }
        resetRun();
    }

    static inline void cmac(float* y, const float* x, const float* h, int bins)
    {
        for (int k = 0; k < bins; ++k)
        {
            const float xr = x[2 * k], xi = x[2 * k + 1], hr = h[2 * k], hi = h[2 * k + 1];
            y[2 * k] += xr * hr - xi * hi;
            y[2 * k + 1] += xr * hi + xi * hr;
        }
    }

    void blockA()
    {
        const int64_t T = t + 1;
        for (int c = 0; c < 2; ++c)
        {
            float* X = &XA[c][(size_t)xaPos * BA * 2];
            fa.forward(inA[c], X);
            std::memset(specA, 0, sizeof(specA));
            for (int p = 0; p < PA; ++p)
            {
                int xp = xaPos - p;
                if (xp < 0) xp += PA;
                cmac(specA, &XA[c][(size_t)xp * BA * 2], &HA[c][(size_t)p * BA * 2], BA);
            }
            fa.inverse(specA, tA);
            for (int k = 0; k < b; ++k) acc[c][(T + k) & (kAcc - 1)] += tA[b + k];
            std::memcpy(inA[c], inA[c] + b, sizeof(float) * b);
        }
        if (++xaPos >= PA) xaPos = 0;
    }

    void blockB()
    {
        const int64_t T = t + 1;
        const int64_t j = jobsPosted;
        if (j >= 1)
        {
            if (done.load(std::memory_order_acquire) >= j)
            {
                const int q = (int)((j - 1) & 1);
                for (int c = 0; c < 2; ++c)
                    for (int k = 0; k < B; ++k) acc[c][(T + b + k) & (kAcc - 1)] += jobOut[q][c][k];
            }
            else ++late;
        }
        const int q = (int)(j & 1);
        for (int c = 0; c < 2; ++c)
        {
            std::memcpy(jobIn[q][c], inB[c], sizeof(float) * NB);
            std::memcpy(inB[c], inB[c] + B, sizeof(float) * B);
        }
        jobsPosted = j + 1;
        posted.store(jobsPosted, std::memory_order_release);
    }

    // worker: one level-B job
    void runJob()
    {
        const int64_t j = done.load(std::memory_order_relaxed);
        const int q = (int)(j & 1);
        for (int c = 0; c < 2; ++c)
        {
            float* X = &XB[c][(size_t)xbPos * BB * 2];
            fb->forward(jobIn[q][c], X);
            std::memset(specB, 0, sizeof(float) * (2 * BB + 2));
            for (int p = 0; p < PB; ++p)
            {
                int xp = xbPos - p;
                if (xp < 0) xp += PB;
                cmac(specB, &XB[c][(size_t)xp * BB * 2], &HB[c][(size_t)p * BB * 2], BB);
            }
            fb->inverse(specB, tB);
            std::memcpy(jobOut[q][c], tB + B, sizeof(float) * B);
        }
        if (++xbPos >= PB) xbPos = 0;
        done.store(j + 1, std::memory_order_release);
    }

    // audio thread: adds into outL/outR
    void process(const float* inL, const float* inR, float* outL, float* outR, int n)
    {
        const bool hasB = PB > 0;
        for (int i = 0; i < n; ++i)
        {
            inA[0][b + fillA] = inL[i];
            inA[1][b + fillA] = inR[i];
            if (hasB) { inB[0][B + fillB] = inL[i]; inB[1][B + fillB] = inR[i]; }
            const int ai = (int)(t & (kAcc - 1));
            gain += step;
            if ((step > 0 && gain > target) || (step < 0 && gain < target)) { gain = target; step = 0; }
            outL[i] += acc[0][ai] * gain;
            outR[i] += acc[1][ai] * gain;
            acc[0][ai] = 0;
            acc[1][ai] = 0;
            if (++fillA == b) { blockA(); fillA = 0; }
            if (hasB && ++fillB == B) { blockB(); fillB = 0; }
            ++t;
        }
    }

    void fadeTo(float g, float seconds)
    {
        target = g;
        step = (g - gain) / std::max(1.0f, seconds * kSR);
        if (step == 0) gain = g;
    }
};

constexpr int kPool = 5;
}

// ------------------------------------------------------------------------------------------------
enum CvParam
{
    P_WET = 0, P_DRY, P_XFADE, P_DIST, P_INLVL, P_SLEW, P_QUALITY, P_FREEZE, P_TILT,
    P_A = 9, // slot params follow: room, pos, attack, release, pitch, predelay, hpf, width, damp, reverse
    P_B = 19,
    P_L1SHAPE = 29, P_L1RATE, P_L2SHAPE, P_L2RATE, P_L3SHAPE, P_L3RATE,
    P_MATRIX = 35, // 3 x 11
    P_COUNT = 68
};
enum SlotParam { S_ROOM = 0, S_POS, S_ATTACK, S_RELEASE, S_PITCH, S_PREDELAY, S_HPF, S_WIDTH, S_DAMP, S_REVERSE, S_N };
enum ModDest { D_POS, D_WIDTH, D_PITCH, D_XFADE, D_PREDELAY, D_HPF, D_WET, D_DRY, D_ATTACK, D_RELEASE, D_INLVL, D_N };

static ParamSpec gConvoSpecs[P_COUNT];
static char gNames[P_COUNT][24], gLabels[P_COUNT][32];

static void initConvoSpecs()
{
    static bool done = false;
    if (done) return;
    done = true;
    auto set = [](int i, const char* name, const char* label, float mn, float mx, float def, int curve, const char* unit) {
        std::snprintf(gNames[i], 24, "%s", name);
        std::snprintf(gLabels[i], 32, "%s", label);
        gConvoSpecs[i] = { gNames[i], mn, mx, def, curve, unit, gLabels[i] };
    };
    set(P_WET, "wet", "wet", 0, 1, 0.55f, LIN, "%");
    set(P_DRY, "dry", "dry", 0, 1, 0.8f, LIN, "%");
    set(P_XFADE, "xfade", "a ↔ b", 0, 1, 0, LIN, "%");
    set(P_DIST, "dist", "distance", 0, 1, 0.5f, LIN, "%");
    set(P_INLVL, "inlvl", "input", 0, 2, 1, LIN, "x");
    set(P_SLEW, "slew", "slew", 0.02f, 2.0f, 0.12f, EXP, "s");
    set(P_QUALITY, "quality", "length", 0, 2, 1, INT, "");
    set(P_FREEZE, "freeze", "freeze", 0, 1, 0, BOOL, "");
    set(P_TILT, "tilt", "tone", -1, 1, 0, LIN, "");
    for (int s = 0; s < 2; ++s)
    {
        const int o = s == 0 ? P_A : P_B;
        const char* px = s == 0 ? "a_" : "b_";
        const char* pl = s == 0 ? "a " : "b ";
        char n[24], l[32];
        auto sp = [&](int k, const char* name, const char* label, float mn, float mx, float def, int curve, const char* unit) {
            std::snprintf(n, 24, "%s%s", px, name);
            std::snprintf(l, 32, "%s%s", pl, label);
            set(o + k, n, l, mn, mx, def, curve, unit);
        };
        sp(S_ROOM, "room", "room", 0, cv::kRooms - 1, s == 0 ? 3 : 10, INT, "");
        sp(S_POS, "pos", "start", 0, 1, 0, LIN, "%");
        sp(S_ATTACK, "attack", "attack", 0, 1, 0, LIN, "%");
        sp(S_RELEASE, "release", "length", 0.02f, 1, 1, LIN, "%");
        sp(S_PITCH, "pitch", "pitch", -2, 2, 0, LIN, "oct");
        sp(S_PREDELAY, "predelay", "predelay", 0, 1000, 0, LIN, "ms");
        sp(S_HPF, "hpf", "high-pass", 10, 2000, 10, EXP, "Hz");
        sp(S_WIDTH, "width", "width", 0, 2, 1, LIN, "x");
        sp(S_DAMP, "damp", "damping", 0, 1, 0.15f, LIN, "%");
        sp(S_REVERSE, "reverse", "reverse", 0, 1, 0, BOOL, "");
    }
    static const char* shapes[3] = { "l1", "l2", "l3" };
    for (int l = 0; l < 3; ++l)
    {
        char n[24], lb[32];
        std::snprintf(n, 24, "%sshape", shapes[l]);
        std::snprintf(lb, 32, "lfo %d shape", l + 1);
        set(P_L1SHAPE + 2 * l, n, lb, 0, cv::kNumLfoShapes - 1, l == 0 ? 0 : (l == 1 ? 5 : 6), INT, "");
        std::snprintf(n, 24, "%srate", shapes[l]);
        std::snprintf(lb, 32, "lfo %d rate", l + 1);
        set(P_L1RATE + 2 * l, n, lb, 0.01f, 20.0f, l == 0 ? 0.25f : (l == 1 ? 0.08f : 0.05f), EXP, "Hz");
    }
    static const char* dn[D_N] = { "pos", "width", "pitch", "xfade", "predelay", "hpf", "wet", "dry", "attack", "release", "inlvl" };
    for (int l = 0; l < 3; ++l)
        for (int d = 0; d < D_N; ++d)
        {
            char n[24], lb[32];
            std::snprintf(n, 24, "l%d_%s", l + 1, dn[d]);
            std::snprintf(lb, 32, "lfo %d > %s", l + 1, dn[d]);
            set(P_MATRIX + l * D_N + d, n, lb, -1, 1, 0, LIN, "%");
        }
}

class Convo : public Module
{
public:
    Convo() { initConvoSpecs(); }
    ~Convo() override
    {
        quit.store(true);
        if (renderThread.joinable()) renderThread.join();
        if (workerThread.joinable()) workerThread.join();
        for (auto* c : pool) delete c;
        for (auto& in : inbox) delete in.exchange(nullptr);
    }
    int id() const override { return M_CONVO; }
    const char* name() const override { return "convosolution"; }
    const ParamSpec* specs(int& n) const override { n = P_COUNT; return gConvoSpecs; }
    bool takesInput() const override { return true; }

    void prepare() override
    {
        for (int i = 0; i < cv::kPool; ++i) pool[i] = new cv::Conv();
        for (int s = 0; s < 2; ++s)
        {
            pre[s].init(44100 + 64);
            preR[s].init(44100 + 64);
            pending[s].store(-1);
            active[s] = -1;
            peaks[s].assign(2048, 0.0f);
            loadedRoom[s].store(-1);
        }
        frz.assign(44100 * 2 * 2, 0.0f);
        for (int s = 0; s < 2; ++s) for (int k = 0; k < 4; ++k) modVal[s][k].store(0);
        renderThread = std::thread([this] { threadBackground(); renderLoop(); });
        workerThread = std::thread([this] { threadAudioHelper(); workerLoop(); });
    }

    // knob value 0..1 of a param (curve-aware), and back
    float norm(int i) const
    {
        const ParamSpec& s = gConvoSpecs[i];
        const float v = p(i);
        if (s.curve == EXP) return std::log(std::max(v, s.min) / s.min) / std::log(s.max / s.min);
        return (v - s.min) / (s.max - s.min);
    }
    static float fromNorm(int i, float n)
    {
        const ParamSpec& s = gConvoSpecs[i];
        n = clampf(n, 0, 1);
        if (s.curve == EXP) return s.min * std::pow(s.max / s.min, n);
        return s.min + (s.max - s.min) * n;
    }

    void process(const float* inL, const float* inR, float* outL, float* outR, int n) override
    {
        // overload guard: below 1 the engine asks for less. Responses get shorter (rebuilt by the render
        // thread, with hysteresis, crossfaded) and replaced engines fade out faster, so two never overlap long.
        const float q = EngineApi::quality();
        quality.store(q, std::memory_order_relaxed);
        // LFOs, once per block
        const double sec = (double)n / kSR;
        float lv[3];
        for (int l = 0; l < 3; ++l)
        {
            lv[l] = lfo[l].advance((int)p(P_L1SHAPE + 2 * l), p(P_L1RATE + 2 * l), sec);
            setState(l, lv[l]);
        }
        float mod[D_N];
        for (int d = 0; d < D_N; ++d)
        {
            float m = 0;
            for (int l = 0; l < 3; ++l) m += lv[l] * p(P_MATRIX + l * D_N + d);
            mod[d] = m;
        }
        auto knob = [&](int param, int dest) { return clampf(norm(param) + mod[dest], 0, 1); };

        // values the render thread reads (pos, pitch, attack, release per slot)
        for (int s = 0; s < 2; ++s)
        {
            const int o = s == 0 ? P_A : P_B;
            modVal[s][0].store(fromNorm(o + S_POS, knob(o + S_POS, D_POS)));
            modVal[s][1].store(fromNorm(o + S_PITCH, knob(o + S_PITCH, D_PITCH)));
            modVal[s][2].store(fromNorm(o + S_ATTACK, knob(o + S_ATTACK, D_ATTACK)));
            modVal[s][3].store(fromNorm(o + S_RELEASE, knob(o + S_RELEASE, D_RELEASE)));
        }

        // take new engines
        for (int s = 0; s < 2; ++s)
        {
            const int idx = pending[s].exchange(-1);
            if (idx < 0) continue;
            cv::Conv* nc = pool[idx];
            if (active[s] >= 0)
            {
                cv::Conv* old = pool[active[s]];
                old->state.store(cv::Conv::FADING);
                old->fadeTo(0.0f, q < 0.85f ? 0.08f : 0.35f);
                addFading(active[s]);
            }
            nc->gain = 0;
            nc->fadeTo(1.0f, 0.04f);
            nc->state.store(cv::Conv::ACTIVE);
            active[s] = idx;
        }

        const float inG = fromNorm(P_INLVL, knob(P_INLVL, D_INLVL));
        float pkIn = 0;
        for (int i = 0; i < n; ++i)
        {
            cl[i] = inL[i] * inG;
            cr[i] = inR[i] * inG;
            pkIn = std::max(pkIn, std::max(std::fabs(cl[i]), std::fabs(cr[i])));
        }
        setState(13, std::max(pkIn, st[13].load() * 0.95f));

        // freeze: the convolvers hear a looping texture of what came in before
        freezeStep(n);

        float xf = knob(P_XFADE, D_XFADE);
        const float wetK = fromNorm(P_WET, knob(P_WET, D_WET)), dryK = fromNorm(P_DRY, knob(P_DRY, D_DRY));
        const float dist = p(P_DIST);
        const float wetT = wetK * (0.35f + 0.65f * dist) * 1.6f, dryT = dryK * (1.0f - 0.6f * dist);
        const float gA = std::cos(xf * kPi * 0.5f), gB = std::sin(xf * kPi * 0.5f);

        std::memset(wl, 0, sizeof(float) * n);
        std::memset(wr, 0, sizeof(float) * n);
        for (int s = 0; s < 2; ++s)
        {
            const float gs = s == 0 ? gA : gB;
            const int o = s == 0 ? P_A : P_B;
            const bool anyFading = fadingCount(s) > 0;
            // a convolver crossfaded fully out costs nothing (its history goes a little stale, which only
            // matters for the first moment it comes back)
            if ((gs < 0.001f || active[s] < 0) && !anyFading) continue;
            // predelay
            const float pdMs = fromNorm(o + S_PREDELAY, knob(o + S_PREDELAY, D_PREDELAY));
            for (int i = 0; i < n; ++i)
            {
                pdS[s].v += (pdMs * 44.1f - pdS[s].v) * 0.0008f;
                pre[s].push(cl[i]);
                preR[s].push(cr[i]);
                if (pdMs < 0.5f && pdS[s].v < 2.0f) { pl[i] = cl[i]; pr[i] = cr[i]; }
                else
                {
                    const float d = std::max(1.0f, pdS[s].v);
                    pl[i] = pre[s].tap(d);
                    pr[i] = preR[s].tap(d);
                }
            }
            std::memset(sl, 0, sizeof(float) * n);
            std::memset(sr, 0, sizeof(float) * n);
            runEngines(s, pl, pr, n);
            // high-pass + width
            const float hz = fromNorm(o + S_HPF, knob(o + S_HPF, D_HPF));
            const float width = fromNorm(o + S_WIDTH, knob(o + S_WIDTH, D_WIDTH));
            if (hz > 12.0f) { hpL[s].set(hz, 0.7071f); hpR[s].set(hz, 0.7071f); }
            for (int i = 0; i < n; ++i)
            {
                float a = sl[i], b = sr[i];
                if (hz > 12.0f) { a = hpL[s].hp(a); b = hpR[s].hp(b); }
                const float m = 0.5f * (a + b), sd = 0.5f * (b - a) * width;
                wl[i] += (m - sd) * gs;
                wr[i] += (m + sd) * gs;
            }
        }
        // tone
        const float tilt = p(P_TILT);
        if (tilt != lastTilt)
        {
            lastTilt = tilt;
            for (int c = 0; c < 2; ++c) { tlo[c].lowshelf(300.0f, -tilt * 6.0f); thi[c].highshelf(3500.0f, tilt * 6.0f); }
        }
        float pkW = 0;
        for (int i = 0; i < n; ++i)
        {
            wetS.v += (wetT - wetS.v) * 0.002f;
            dryS.v += (dryT - dryS.v) * 0.002f;
            float a = wl[i], b = wr[i];
            if (std::fabs(tilt) > 0.001f) { a = thi[0].tick(tlo[0].tick(a)); b = thi[1].tick(tlo[1].tick(b)); }
            a *= wetS.v; b *= wetS.v;
            pkW = std::max(pkW, std::max(std::fabs(a), std::fabs(b)));
            outL[i] = inL[i] * dryS.v + a;
            outR[i] = inR[i] * dryS.v + b;
        }
        setState(14, std::max(pkW, st[14].load() * 0.95f));
        sampleClock.store(sampleClock.load(std::memory_order_relaxed) + n, std::memory_order_relaxed);
        int late = 0;
        for (auto* c : pool) late += c->late;
        setState(9, (float)late);
        for (int s = 0; s < 2; ++s) setState(10 + s, s == 0 ? gA : gB);
    }

    // power off: silence everything; the render thread builds fresh engines for the next start
    void reset() override
    {
        for (int s = 0; s < 2; ++s)
        {
            if (active[s] >= 0) { retire(active[s]); active[s] = -1; }
            for (int k = 0; k < 2; ++k)
                if (fading[s][k] >= 0) { retire(fading[s][k]); fading[s][k] = -1; }
            pre[s].clear();
            preR[s].clear();
            rebuild[s].store(true);
        }
        frzOn = 0;
        frzMix = 0;
    }

    SampleBuf* adoptSample(int slot, SampleBuf* s) override
    {
        if (slot < 0 || slot > 1) return s;
        // hand the raw response to the render thread (it frees what it replaces)
        SampleBuf* old = inbox[slot].exchange(s);
        return old; // an unconsumed earlier one: the engine frees it later
    }

    int readArray(int which, float* out, int max) override
    {
        if (which < 0 || which > 1) return 0;
        const int n = std::min(max, 2048);
        for (int i = 0; i < n; ++i) out[i] = peaks[which][i];
        return n;
    }

private:
    void runEngines(int s, const float* a, const float* b, int n)
    {
        if (active[s] >= 0) pool[active[s]]->process(a, b, sl, sr, n);
        for (int k = 0; k < 2; ++k)
        {
            const int f = fading[s][k];
            if (f < 0) continue;
            cv::Conv* c = pool[f];
            c->process(a, b, sl, sr, n);
            if (c->gain <= 0.0001f && c->step == 0) { retire(f); fading[s][k] = -1; }
        }
    }
    int fadingCount(int s) const { return (fading[s][0] >= 0) + (fading[s][1] >= 0); }
    void addFading(int idx)
    {
        int s = -1;
        for (int k = 0; k < 2; ++k) if (active[k] == idx) s = k;
        if (s < 0) return;
        for (int k = 0; k < 2; ++k) if (fading[s][k] < 0) { fading[s][k] = idx; return; }
        // both busy: drop the older one now
        retire(fading[s][0]);
        fading[s][0] = fading[s][1];
        fading[s][1] = idx;
    }
    void retire(int idx)
    {
        cv::Conv* c = pool[idx];
        c->retiredAt = sampleClock.load(std::memory_order_relaxed);
        c->state.store(cv::Conv::RETIRED, std::memory_order_release);
    }

    void freezeStep(int n)
    {
        const bool want = p(P_FREEZE) > 0.5f;
        const int N = (int)(frz.size() / 2);
        if (!want)
        {
            for (int i = 0; i < n; ++i)
            {
                frz[2 * frzW] = cl[i];
                frz[2 * frzW + 1] = cr[i];
                if (++frzW >= N) frzW = 0;
            }
        }
        if (want && frzOn == 0)
        {
            // grains read from the second before the freeze
            frzOn = 1;
            for (int g = 0; g < 2; ++g) startGrain(g, N);
            grainPos[1] = grainLen / 2;
        }
        if (!want && frzOn) frzOn = 0;
        float target = want ? 1.0f : 0.0f;
        for (int i = 0; i < n; ++i)
        {
            frzMix += (target - frzMix) * 0.0015f;
            if (frzMix < 0.0005f && !want) continue;
            float fl = 0, fr = 0;
            for (int g = 0; g < 2; ++g)
            {
                if (grainPos[g] >= grainLen) startGrain(g, N);
                const float w = 0.5f - 0.5f * std::cos(kTwoPi * grainPos[g] / grainLen);
                int k = grainStart[g] + grainPos[g];
                k %= N;
                fl += frz[2 * k] * w;
                fr += frz[2 * k + 1] * w;
                ++grainPos[g];
            }
            cl[i] = cl[i] * (1.0f - frzMix) + fl * frzMix;
            cr[i] = cr[i] * (1.0f - frzMix) + fr * frzMix;
        }
        setState(12, frzMix);
    }
    void startGrain(int g, int N)
    {
        const int span = (int)(1.2f * kSR);
        int st0 = frzW - span + (int)(frng.uni() * (span - grainLen));
        while (st0 < 0) st0 += N;
        grainStart[g] = st0 % N;
        grainPos[g] = 0;
    }

    // ---------------------------------------------------------------- worker (level B jobs)
    void workerLoop()
    {
        while (!quit.load())
        {
            bool any = false;
            for (auto* c : pool)
            {
                const int s = c->state.load(std::memory_order_acquire);
                if (s != cv::Conv::ACTIVE && s != cv::Conv::FADING && s != cv::Conv::RETIRED) continue;
                if (c->PB <= 0) continue;
                if (c->posted.load(std::memory_order_acquire) > c->done.load(std::memory_order_relaxed)) { c->runJob(); any = true; }
            }
            if (!any) std::this_thread::sleep_for(std::chrono::microseconds(800));
        }
    }

    // ---------------------------------------------------------------- render (responses -> engines)
    struct Built { int room = -2; float pos = -1, pitch = -9, attack = -1, release = -1, damp = -1; int reverse = -1, quality = -1; int srcGen = -1; };

    void renderLoop()
    {
        cv::Src src[2];
        int srcGen[2] = { 0, 0 };
        Built built[2];
        double lastBuild[2] = { -10, -10 }, lastTry[2] = { 0, 0 };
        bool missing[2] = { false, false };
        auto now = []() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); };
        while (!quit.load())
        {
            // recycle engines nobody uses any more
            const int64_t clk = sampleClock.load(std::memory_order_relaxed);
            for (auto* c : pool)
                if (c->state.load() == cv::Conv::RETIRED && clk - c->retiredAt > (int64_t)(0.3f * kSR)
                    && c->posted.load() == c->done.load())
                    c->state.store(cv::Conv::FREE);

            for (int s = 0; s < 2; ++s)
            {
                const int o = s == 0 ? P_A : P_B;
                // a response handed over (file, grab): it becomes "yours"
                if (SampleBuf* in = inbox[s].exchange(nullptr))
                {
                    src[s].L = in->L;
                    src[s].R = in->R;
                    src[s].room = cv::kUserRoom;
                    ++srcGen[s];
                    delete in;
                    prm[o + S_ROOM].store((float)cv::kUserRoom);
                    loadedRoom[s].store(cv::kUserRoom);
                }
                const int room = clampi((int)std::lround(p(o + S_ROOM)), 0, cv::kRooms - 1);
                // a bundled room whose file wasn't there yet (the screen copies them on first open): retry
                if (room == src[s].room && room < cv::kBundled && missing[s] && now() - lastTry[s] > 2.0)
                {
                    char path[256];
                    std::snprintf(path, sizeof(path), "/sdcard/Tafel/IRs/convosolution/%s.wav", cv::kBundledFiles[room]);
                    lastTry[s] = now();
                    cv::Src fresh;
                    if (cv::readWav16(path, fresh)) { src[s].L.swap(fresh.L); src[s].R.swap(fresh.R); missing[s] = false; ++srcGen[s]; setState(20 + s, 1.0f); }
                }
                if (room != src[s].room && room != cv::kUserRoom)
                {
                    src[s].L.clear();
                    src[s].R.clear();
                    bool ok = false;
                    if (room < cv::kBundled)
                    {
                        char path[256];
                        std::snprintf(path, sizeof(path), "/sdcard/Tafel/IRs/convosolution/%s.wav", cv::kBundledFiles[room]);
                        ok = cv::readWav16(path, src[s]);
                        if (!ok) cv::generate(room % cv::kGenerated, src[s]); // stand-in until the files are there
                        missing[s] = !ok;
                        lastTry[s] = now();
                        setState(20 + s, ok ? 1.0f : 0.0f);
                    }
                    else { cv::generate(room - cv::kBundled, src[s]); missing[s] = false; }
                    src[s].room = room;
                    ++srcGen[s];
                    loadedRoom[s].store(room);
                }
                if (room == cv::kUserRoom && src[s].L.empty()) { cv::generate(0, src[s]); src[s].room = room; ++srcGen[s]; }

                Built want;
                want.room = room;
                want.srcGen = srcGen[s];
                want.pos = std::round(modVal[s][0].load() * 200.0f) / 200.0f;
                want.pitch = std::round(modVal[s][1].load() * 48.0f) / 48.0f;
                want.attack = std::round(modVal[s][2].load() * 100.0f) / 100.0f;
                want.release = std::round(modVal[s][3].load() * 100.0f) / 100.0f;
                want.damp = std::round(p(o + S_DAMP) * 50.0f) / 50.0f;
                want.reverse = p(o + S_REVERSE) > 0.5f;
                want.quality = std::min(clampi((int)std::lround(p(P_QUALITY)), 0, 2), lengthCap((double)sampleClock.load() / kSR));
                const bool same = want.srcGen == built[s].srcGen && want.pos == built[s].pos && want.pitch == built[s].pitch
                                  && want.attack == built[s].attack && want.release == built[s].release && want.damp == built[s].damp
                                  && want.reverse == built[s].reverse && want.quality == built[s].quality;
                const double t = now();
                // structural changes rebuild at once; modulated moves at most every two slew times
                bool structural = want.srcGen != built[s].srcGen || want.quality != built[s].quality || want.reverse != built[s].reverse;
                const bool forced = rebuild[s].exchange(false);
                structural = structural || forced;
                if ((!same || forced) && (structural || t - lastBuild[s] >= 2.0 * p(P_SLEW)))
                {
                    int idx = -1;
                    for (int k = 0; k < cv::kPool; ++k)
                        if (pool[k]->state.load() == cv::Conv::FREE) { idx = k; break; }
                    if (idx >= 0)
                    {
                        setState(7 + s, 1);
                        pool[idx]->state.store(cv::Conv::BUILDING);
                        buildEngine(*pool[idx], src[s], want, s);
                        pool[idx]->state.store(cv::Conv::READY);
                        const int prev = pending[s].exchange(idx);
                        if (prev >= 0) pool[prev]->state.store(cv::Conv::FREE);
                        built[s] = want;
                        lastBuild[s] = t;
                        setState(7 + s, 0);
                    }
                }
                setState(3 + s, (float)loadedRoom[s].load());
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
        }
    }

    // the longest response the load allows: 6 s at full quality, 3 s below 0.85, 1.5 s below 0.65; a new
    // cap only takes effect once it has held for 2 s (no flapping), and lifts again the same way
    int lengthCap(double t)
    {
        const float q = quality.load(std::memory_order_relaxed);
        const int want = q < 0.65f ? 0 : (q < 0.85f ? 1 : 2);
        if (want != capPending) { capPending = want; capSince = t; }
        if (capPending != cap && t - capSince >= 2.0) cap = capPending;
        setState(15, (float)cap);
        return cap;
    }
    int cap = 2, capPending = 2;
    double capSince = 0;

    // the original's treatment: pitch, start position, attack/release envelope; plus reverse, damping,
    // the length cap for the quality setting, tail trim and level matching
    void buildEngine(cv::Conv& c, const cv::Src& src, const Built& w, int slot)
    {
        const int srcLen = (int)src.L.size();
        const double ratio = std::pow(2.0, w.pitch); // source samples per output sample
        const float maxSec = w.quality == 0 ? 1.5f : (w.quality == 1 ? 3.0f : 6.0f);
        int outLen = (int)std::min<double>(srcLen / ratio, 12.0 * kSR);
        std::vector<float> L(std::max(1, outLen)), R(std::max(1, outLen));
        auto at = [&](const std::vector<float>& v, int i) { return v[(size_t)clampi(i, 0, srcLen - 1)]; };
        for (int i = 0; i < outLen; ++i)
        {
            const double pp = i * ratio;
            const int k = (int)pp;
            const float f = (float)(pp - k);
            L[i] = hermite(at(src.L, k - 1), at(src.L, k), at(src.L, k + 1), at(src.L, k + 2), f);
            R[i] = hermite(at(src.R, k - 1), at(src.R, k), at(src.R, k + 1), at(src.R, k + 2), f);
        }
        if (w.reverse) { std::reverse(L.begin(), L.end()); std::reverse(R.begin(), R.end()); }
        const int start = std::min(outLen - 1, (int)std::lround(w.pos * outLen));
        int len = std::max(1, outLen - start);
        const int attack = (int)(w.attack * len);
        const bool full = w.release >= 0.995f;
        const int keep = full ? len : std::max(64, (int)(w.release * len));
        len = std::min(len, std::max(keep, attack + 64));
        len = std::min(len, (int)(maxSec * kSR));
        std::vector<float> h0(len), h1(len);
        OnePole d0, d1;
        float lastHz = -1;
        for (int i = 0; i < len; ++i)
        {
            float e = 1.0f;
            if (i < attack) e = (float)i / std::max(1, attack);
            else if (!full && i >= attack) e = std::max(0.0f, 1.0f - (float)(i - attack) / std::max(1, keep - attack));
            // close the last 40 ms when the cap cut it
            const int tail = (int)(0.04f * kSR);
            if (i > len - tail) e *= (float)(len - i) / tail;
            float a = L[start + i] * e, b = R[start + i] * e;
            if (w.damp > 0.001f)
            {
                const float tt = (float)i / kSR;
                const float hz = 18000.0f * std::pow(0.03f, std::min(1.0f, w.damp * tt * 1.2f));
                if (std::fabs(hz - lastHz) > 20.0f || i == 0) { d0.setHz(hz); d1.setHz(hz); lastHz = hz; }
                a = d0.lp(a); b = d1.lp(b);
            }
            h0[i] = a; h1[i] = b;
        }
        // trim a tail below -80 dB of the peak
        float peak = 0;
        for (int i = 0; i < len; ++i) peak = std::max(peak, std::max(std::fabs(h0[i]), std::fabs(h1[i])));
        const float floorv = peak * 1e-4f;
        int last = len;
        while (last > 256 && std::fabs(h0[last - 1]) <= floorv && std::fabs(h1[last - 1]) <= floorv) --last;
        len = last;
        // level match: unit energy per channel (white noise in, about the same loudness out)
        double e0 = 0, e1 = 0;
        for (int i = 0; i < len; ++i) { e0 += h0[i] * h0[i]; e1 += h1[i] * h1[i]; }
        const float g = (float)(0.7 / std::sqrt(std::max(1e-12, 0.5 * (e0 + e1))));
        for (int i = 0; i < len; ++i) { h0[i] *= g; h1[i] *= g; }
        // overview for the screen
        for (int pk = 0; pk < 1024; ++pk)
        {
            const int a = (int)((int64_t)pk * len / 1024), b = std::max(a + 1, (int)((int64_t)(pk + 1) * len / 1024));
            float lo = 0, hi = 0;
            for (int k = a; k < std::min(b, len); ++k) { const float v = 0.5f * (h0[k] + h1[k]); lo = std::min(lo, v); hi = std::max(hi, v); }
            // shown on a 60 dB scale so the tail reads, not just the first reflection
            auto db = [&](float v) { const float a = std::fabs(v) / std::max(1e-9f, peak * g); return a < 0.001f ? 0.0f : (1.0f + gainToDb(a) / 60.0f) * (v < 0 ? -1.0f : 1.0f); };
            peaks[slot][2 * pk] = db(lo);
            peaks[slot][2 * pk + 1] = db(hi);
        }
        setState(5 + slot, (float)len / kSR);
        c.build(h0.data(), h1.data(), len, w.quality < 2 && cap < 2 ? 1024 : 2048);
        c.gain = 0;
        c.target = 1;
        c.step = 0;
    }

    cv::Conv* pool[cv::kPool] = {};
    std::atomic<int> pending[2];
    int active[2] = { -1, -1 };
    int fading[2][2] = { { -1, -1 }, { -1, -1 } };
    std::atomic<SampleBuf*> inbox[2] { { nullptr }, { nullptr } };
    std::atomic<float> modVal[2][4];
    std::atomic<int> loadedRoom[2];
    std::atomic<int64_t> sampleClock { 0 };
    std::atomic<bool> quit { false };
    std::atomic<float> quality { 1.0f };
    std::atomic<bool> rebuild[2] { { false }, { false } };
    std::thread renderThread, workerThread;
    std::vector<float> peaks[2];
    cv::Lfo lfo[3] = { cv::Lfo(1), cv::Lfo(2), cv::Lfo(3) };
    Delay pre[2], preR[2];
    Smooth pdS[2], wetS, dryS;
    Svf hpL[2], hpR[2];
    Biquad tlo[2], thi[2];
    float lastTilt = 99;
    float cl[kMaxBlock], cr[kMaxBlock], pl[kMaxBlock], pr[kMaxBlock], sl[kMaxBlock], sr[kMaxBlock], wl[kMaxBlock], wr[kMaxBlock];
    // freeze
    std::vector<float> frz;
    int frzW = 0, frzOn = 0;
    float frzMix = 0;
    int grainStart[2] = {}, grainPos[2] = {};
    const int grainLen = (int)(0.5f * kSR);
    Rng frng { 99 };
};

Module* makeConvo() { return new Convo(); }
}
