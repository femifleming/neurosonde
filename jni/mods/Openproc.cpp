// openprocess for Tafel (op7): port of ~/poppsphere-bundle/openprocess (after Oval's ovalprocess).
//
// Everything loops, all the time. A browser of 8 x 8 colour-coded loops (the built-in bank is
// synthesised exactly like the original's Bank.cpp: organ, guitar, feedback, skips, glass, low, noise,
// skipped; each made into a loop by the "CD skipping" cutter), plus loops grabbed from the Tap or
// loaded from files. Sounds in the play area: x = pan, y = loudness, each with its two loop pointers
// (s/e) and an effect (fade in+out, fade in, fade out, mute, solo, freeze). Snapshots and a timeline
// of reels with cut or glide.
//
// The play area is 24 items held as parameters (i1c cell, i1x, i1y, i1s, i1e, i1f ...), so a mix is a
// preset and survives the session. Snapshots + timeline arrive as commands. Loops are made on a
// worker thread (never on the audio thread) and swapped in atomically; old ones are freed later.
#include "../core/Engine.h"
#include "../core/Dsp.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>

namespace tf
{
namespace op
{
constexpr int kCells = 64, kLive = 64, kItems = 24, kSnaps = 10, kSegs = 64, kSlots = 32, kFreezers = 2;
enum { FX_NONE = -1, FX_FADEINOUT = 0, FX_FADEIN, FX_FADEOUT, FX_MUTE, FX_SOLO, FX_FREEZE, FX_COUNT };

// ------------------------------------------------------------------------------------------------
// the bank (Bank.cpp)
struct Rng2
{
    uint32_t s;
    explicit Rng2(uint32_t seed) : s(seed * 2654435761u + 0x9E3779B9u) { if (s == 0) s = 1; next(); next(); }
    uint32_t next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    float uni() { return (float)(next() >> 8) * (1.0f / 16777216.0f); }
    float range(float a, float b) { return a + (b - a) * uni(); }
    int below(int n) { return n <= 1 ? 0 : (int)(next() % (uint32_t)n); }
    bool chance(float p) { return uni() < p; }
};

struct SineTable
{
    float t[4097];
    SineTable() { for (int i = 0; i <= 4096; ++i) t[i] = (float)std::sin(6.283185307179586 * i / 4096.0); }
    float operator()(double cycles) const
    {
        const double p = cycles - std::floor(cycles);
        const double x = p * 4096.0;
        const int i = (int)x;
        const float f = (float)(x - i);
        return t[i] + (t[i + 1] - t[i]) * f;
    }
};
static const SineTable& sine() { static SineTable s; return s; }

static const int kScale[] = { 0, 2, 4, 7, 9, 11 };
static double noteHz(int degree, int octave)
{
    int o = octave + (degree >= 0 ? degree / 6 : -((5 - degree) / 6));
    int d = ((degree % 6) + 6) % 6;
    return 146.832 * std::pow(2.0, (kScale[d] + 12 * o) / 12.0);
}
static const int kChords[8][3] = { { 0, 2, 4 }, { 1, 3, 5 }, { 2, 4, 6 }, { 3, 5, 7 }, { 0, 3, 5 }, { 4, 6, 8 }, { 1, 4, 6 }, { 5, 7, 9 } };
constexpr double kRate = 44100.0;

struct Buf
{
    std::vector<float> c[2];
    int n = 0;
    void make(double secs) { n = std::max(64, (int)(secs * kRate)); c[0].assign(n, 0.0f); c[1].assign(n, 0.0f); }
    void add(int ch, int i, float v) { if (i >= 0 && i < n) c[ch][i] += v; }
};

static void organ(Buf& b, const int* chord, double secs, Rng2& r)
{
    b.make(secs);
    const float harm[] = { 1, 2, 3, 4, 6, 8 };
    const float amp[] = { 1.0f, 0.62f, 0.38f, 0.26f, 0.13f, 0.08f };
    const auto& sn = sine();
    const float trem = r.range(4.6f, 6.4f);
    for (int nn = 0; nn < 3; ++nn)
    {
        const double f = noteHz(chord[nn], 0) * (1.0 + r.range(-0.0015f, 0.0015f));
        for (int h = 0; h < 6; ++h)
        {
            const double inc = f * harm[h] / kRate;
            if (f * harm[h] > 16000.0) continue;
            double ph = r.uni();
            const float a = amp[h] * (nn == 0 ? 1.0f : 0.8f);
            for (int i = 0; i < b.n; ++i, ph += inc)
            {
                const float v = a * sn(ph);
                const double t = i / kRate;
                b.c[0][i] += v * (1.0f - 0.16f * (0.5f + 0.5f * sn(trem * t)));
                b.c[1][i] += v * (1.0f - 0.16f * (0.5f + 0.5f * sn(trem * t + 0.31)));
            }
        }
    }
}

static void guitar(Buf& b, const int* chord, double secs, Rng2& r)
{
    b.make(secs);
    std::vector<float> line;
    double t = r.range(0.0f, 0.1f);
    while (t < secs)
    {
        const int deg = chord[r.below(3)] + (r.chance(0.35f) ? 6 : 0);
        const double f = noteHz(deg, -1);
        const int N = std::max(2, (int)std::lround(kRate / f));
        line.assign(N, 0.0f);
        float lp = 0;
        for (auto& x : line) { lp += 0.5f * ((r.uni() * 2 - 1) - lp); x = lp; }
        const float pan = r.range(0.2f, 0.8f), gain = r.range(0.5f, 0.9f);
        const int start = (int)(t * kRate);
        const int len = std::min(b.n - start, (int)(kRate * 3.0));
        int idx = 0;
        for (int i = 0; i < len; ++i)
        {
            const int nx = (idx + 1) % N;
            const float y = line[idx];
            line[idx] = 0.5f * (line[idx] + line[nx]) * 0.9965f;
            idx = nx;
            b.add(0, start + i, y * gain * (1.0f - pan) * 1.6f);
            b.add(1, start + i, y * gain * pan * 1.6f);
        }
        t += r.range(0.17f, 0.85f);
    }
}

static void feedback(Buf& b, const int* chord, double secs, Rng2& r)
{
    b.make(secs);
    const auto& sn = sine();
    for (int nn = 0; nn < 2; ++nn)
    {
        const double f = noteHz(chord[nn * 2], 1);
        double phL = r.uni(), phR = r.uni();
        const float wob = r.range(0.04f, 0.11f), fl = r.range(5.0f, 8.0f), off = r.uni();
        for (int i = 0; i < b.n; ++i)
        {
            const double t = i / kRate;
            const float env = 0.35f + 0.65f * (0.5f - 0.5f * sn(t / secs * 1.0 + 0.25 + nn * 0.37));
            const double drift = 1.0 + 0.0035 * sn(wob * t + off);
            phL += f * drift / kRate;
            phR += (f * drift + 0.45) / kRate;
            const float flut = 1.0f - 0.12f * (0.5f + 0.5f * sn(fl * t + off));
            const float drive = 1.2f + 2.5f * env;
            auto shape = [&](double ph) {
                const float s = sn(ph) + 0.3f * sn(ph * 2.0) + 0.12f * sn(ph * 3.0);
                return std::tanh(drive * s) / std::tanh(drive);
            };
            b.c[0][i] += 0.5f * env * flut * shape(phL);
            b.c[1][i] += 0.5f * env * flut * shape(phR);
        }
    }
}

static void skips(Buf& b, int col, double secs, Rng2& r)
{
    b.make(secs);
    const auto& sn = sine();
    double t = 0.01;
    while (t < secs)
    {
        const int start = (int)(t * kRate);
        const float pan = r.uni();
        auto put = [&](int i, float v) { b.add(0, i, v * (1.0f - pan)); b.add(1, i, v * pan); };
        const int kind = r.below(4);
        if (kind == 0)
        {
            const float a = r.range(0.4f, 0.9f) * (r.chance(0.5f) ? 1 : -1);
            for (int k = 0; k < 6; ++k) put(start + k, a * std::pow(0.45f, (float)k));
        }
        else if (kind == 1)
        {
            const double f = noteHz(r.below(12), 3 + r.below(2));
            const int len = (int)(kRate * r.range(0.003f, 0.03f));
            for (int k = 0; k < len; ++k) put(start + k, 0.5f * sn(f * k / kRate) * std::exp(-6.0f * k / (float)len));
        }
        else if (kind == 2)
        {
            const int len = (int)(kRate * r.range(0.001f, 0.006f));
            for (int k = 0; k < len; ++k) put(start + k, 0.4f * (r.uni() * 2 - 1) * (1.0f - k / (float)len));
        }
        else
        {
            const int reps = 3 + r.below(6);
            const int gap = (int)(kRate * r.range(0.008f, 0.04f));
            const double f = noteHz(r.below(12), 2 + r.below(2));
            for (int q = 0; q < reps; ++q)
                for (int k = 0; k < gap; ++k) put(start + q * gap + k, 0.3f * sn(f * k / kRate) * (1.0f - k / (float)gap));
        }
        t += r.range(0.03f, 0.42f) * (1.0f - 0.07f * (float)col);
    }
}

static void glass(Buf& b, const int* chord, double secs, Rng2& r, int col)
{
    b.make(secs);
    const auto& sn = sine();
    const double ratio = (col % 2 == 0) ? 3.5 : 1.414;
    double t = r.range(0.0f, 0.15f);
    while (t < secs)
    {
        const double f = noteHz(chord[r.below(3)], 1 + r.below(2));
        const int start = (int)(t * kRate);
        const int len = std::min(b.n - start, (int)(kRate * 2.6));
        const float pan = r.range(0.25f, 0.75f);
        for (int k = 0; k < len; ++k)
        {
            const double tt = k / kRate;
            const float I = 2.6f * std::exp(-3.5f * (float)tt) + 0.25f;
            const float a = 0.35f * std::exp(-1.7f * (float)tt) * std::min(1.0f, (float)tt / 0.003f);
            const float yl = sn(f * tt + I * sn(f * ratio * tt) / 6.283185307179586);
            const float yr = sn(f * 1.0021 * tt + I * sn(f * ratio * tt) / 6.283185307179586);
            b.add(0, start + k, a * yl * (1.0f - pan) * 1.4f);
            b.add(1, start + k, a * yr * pan * 1.4f);
        }
        t += r.range(0.28f, 1.3f);
    }
}

static void low(Buf& b, const int* chord, double secs, Rng2& r)
{
    b.make(secs);
    const auto& sn = sine();
    double t = 0;
    while (t < secs)
    {
        const double f = noteHz(chord[r.below(2) * 2], -1);
        const double dur = r.range(1.0f, 3.0f);
        const int start = (int)(t * kRate), len = std::min(b.n - start, (int)(dur * kRate));
        double ph = 0;
        for (int k = 0; k < len; ++k)
        {
            const float tt = (float)(k / kRate);
            const float env = std::min(1.0f, tt / 0.35f) * std::min(1.0f, ((float)dur - tt) / 0.6f);
            ph += f / kRate;
            const float y = std::tanh(1.6f * (sn(ph) + 0.22f * sn(ph * 2.0) + 0.08f * sn(ph * 3.0))) * 0.5f * env;
            b.add(0, start + k, y);
            b.add(1, start + k, y);
        }
        t += dur * r.range(0.7f, 1.05f);
    }
}

static void noise(Buf& b, int col, double secs, Rng2& r)
{
    b.make(secs);
    const auto& sn = sine();
    for (int ch = 0; ch < 2; ++ch)
    {
        float ic1 = 0, ic2 = 0, hiss = 0;
        const float rate = r.range(0.06f, 0.25f), off = r.uni();
        for (int i = 0; i < b.n; ++i)
        {
            const double t = i / kRate;
            const float fc = 300.0f * std::pow(2.0f, 3.5f * (0.5f + 0.5f * sn(rate * t + off + ch * 0.1)) + col * 0.2f);
            const float g = std::tan(3.14159265f * std::min(fc, 15000.0f) / (float)kRate);
            const float k = 1.0f / 5.0f;
            const float x = r.uni() * 2 - 1;
            const float a1 = 1.0f / (1.0f + g * (g + k)), a2 = g * a1, a3 = g * a2;
            const float v3 = x - ic2;
            const float bp = a1 * ic1 + a2 * v3;
            const float v2 = ic2 + a2 * ic1 + a3 * v3;
            ic1 = 2 * bp - ic1;
            ic2 = 2 * v2 - ic2;
            hiss += 0.05f * (x - hiss);
            float y = 0.55f * bp + 0.25f * hiss;
            if (r.chance(0.0007f)) y += r.range(-0.7f, 0.7f);
            b.c[ch][i] = y;
        }
    }
}

static void normalise(Buf& b, bool sparse)
{
    double sum = 0;
    float peak = 0;
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < b.n; ++i) { const float v = b.c[ch][i]; sum += v * v; peak = std::max(peak, std::fabs(v)); }
    if (peak < 1.0e-6f) return;
    const float rms = (float)std::sqrt(sum / std::max(1, 2 * b.n));
    const float g = std::min(sparse ? 0.5f / peak : 0.13f / std::max(rms, 1.0e-6f), 0.85f / peak);
    for (int ch = 0; ch < 2; ++ch) for (int i = 0; i < b.n; ++i) b.c[ch][i] *= g;
}

static void copyFrag(const Buf& src, int pos, int frag, Buf& out, int at, int ramp)
{
    const int S = src.n, N = out.n;
    for (int k = 0; k < frag && at + k < N; ++k)
    {
        const float g = std::min(1.0f, std::min((float)k / ramp, (float)(frag - 1 - k) / ramp));
        const int si = (pos + k) % S;
        for (int ch = 0; ch < 2; ++ch) out.c[ch][at + k] += src.c[ch][si] * g;
    }
}

// chop src into a loop of targetSeconds from tiny fragments, the way a skipping CD does
static void cdSkip(const Buf& src, Buf& out, double targetSeconds, float intensity, uint32_t seed)
{
    Rng2 r(seed ^ 0xC0FFEEu);
    out.make(targetSeconds);
    const int N = out.n;
    const int S = src.n;
    if (S < 64) return;
    const int ramp = std::max(8, (int)(kRate * 0.0005));
    if (intensity <= 0.001f) { copyFrag(src, r.below(std::max(1, S - N)), N, out, 0, ramp); return; }
    int pos = r.below(std::max(1, S - N / 2));
    int i = 0;
    auto jmap = [](float v, float a, float b) { return a + (b - a) * v; };
    while (i < N)
    {
        const float maxMs = jmap(intensity, 1500.0f, 70.0f);
        const float minMs = jmap(intensity, 220.0f, 9.0f);
        const float ms = minMs * std::pow(maxMs / minMs, r.uni());
        const int frag = std::max(ramp * 2 + 2, (int)(ms * kRate / 1000.0));
        const int reps = r.chance(intensity * 0.6f) ? 2 + r.below(1 + (int)(intensity * 7)) : 1;
        for (int q = 0; q < reps && i < N; ++q) { copyFrag(src, pos, frag, out, i, ramp); i += frag; }
        if (i < N && r.chance(intensity * 0.12f))
        {
            const int e = (int)(r.range(2.0f, 25.0f) * kRate / 1000.0);
            switch (r.below(3))
            {
                case 0: i += e; break;
                case 1:
                {
                    float held[2] = { 0, 0 };
                    for (int k = 0; k < e && i + k < N; ++k)
                        for (int ch = 0; ch < 2; ++ch)
                        {
                            if (k % 9 == 0) held[ch] = std::round(src.c[ch][(pos + k) % S] * 8.0f) / 8.0f;
                            out.c[ch][i + k] += held[ch] * 0.8f;
                        }
                    i += e;
                    break;
                }
                default:
                    for (int ch = 0; ch < 2; ++ch) out.add(ch, i, r.chance(0.5f) ? 0.5f : -0.5f);
                    i += e / 4 + 1;
                    break;
            }
        }
        if (r.chance(intensity * 0.35f)) pos = r.below(std::max(1, S - frag));
        else if (r.chance(intensity * 0.2f)) pos = std::max(0, pos - frag * 2);
        else
        {
            pos += frag;
            if (pos + frag >= S) pos = r.below(std::max(1, S / 2));
        }
    }
}

static double loopSeconds(int cell)
{
    static const double base[] = { 0.93, 1.37, 1.81, 2.47, 3.19, 4.13, 5.29, 6.71 };
    static const double rowF[] = { 1.0, 0.85, 1.2, 0.55, 1.0, 1.3, 0.9, 0.62 };
    return base[cell % 8] * rowF[(cell / 8) % 8];
}

static void makeBuiltin(int cell, uint32_t seed, Buf& out)
{
    const int row = cell / 8, col = cell % 8;
    Rng2 r((uint32_t)(cell * 7919 + 17) ^ (seed * 0x85EBCA6Bu));
    const double loop = loopSeconds(cell);
    const double srcSecs = std::min(14.0, loop * 1.8 + 1.5);
    const int* chord = kChords[col];
    Buf src;
    switch (row)
    {
        case 0: organ(src, chord, srcSecs, r); break;
        case 1: guitar(src, chord, srcSecs, r); break;
        case 2: feedback(src, chord, srcSecs, r); break;
        case 3: skips(src, col, srcSecs, r); break;
        case 4: glass(src, chord, srcSecs, r, col); break;
        case 5: low(src, chord, srcSecs, r); break;
        case 6: noise(src, col, srcSecs, r); break;
        default:
        {
            organ(src, chord, srcSecs, r);
            for (int ch = 0; ch < 2; ++ch) for (int i = 0; i < src.n; ++i) src.c[ch][i] *= 0.5f;
            Buf g;
            glass(g, chord, srcSecs, r, col);
            for (int ch = 0; ch < 2; ++ch) for (int i = 0; i < std::min(src.n, g.n); ++i) src.c[ch][i] += g.c[ch][i] * 0.8f;
            break;
        }
    }
    static const float baseI[] = { 0.12f, 0.22f, 0.08f, 0.45f, 0.2f, 0.05f, 0.3f, 0.72f };
    const float intensity = std::min(0.95f, baseI[row] + col * 0.055f + (seed != 0 ? 0.2f : 0.0f));
    cdSkip(src, out, loop, intensity, (uint32_t)cell * 31u + seed * 977u + 5u);
    normalise(out, row == 3);
}

// a finished loop as the audio thread reads it
struct Cell
{
    std::vector<int16_t> d; // interleaved stereo
    int frames = 0;
    float peaks[2048];
    int kind = 0; // 0 built-in, 1 grabbed / file
};

static Cell* toCell(const Buf& b, int kind)
{
    Cell* c = new Cell();
    c->frames = b.n;
    c->kind = kind;
    c->d.resize((size_t)b.n * 2);
    for (int i = 0; i < b.n; ++i)
    {
        c->d[2 * i] = (int16_t)std::lrint(clampf(b.c[0][i], -1, 1) * 32767.0f);
        c->d[2 * i + 1] = (int16_t)std::lrint(clampf(b.c[1][i], -1, 1) * 32767.0f);
    }
    for (int k = 0; k < 1024; ++k)
    {
        const int a = (int)((int64_t)k * b.n / 1024), e = std::max(a + 1, (int)((int64_t)(k + 1) * b.n / 1024));
        float lo = 0, hi = 0;
        for (int i = a; i < std::min(e, b.n); ++i) { const float v = 0.5f * (b.c[0][i] + b.c[1][i]); lo = std::min(lo, v); hi = std::max(hi, v); }
        c->peaks[2 * k] = lo;
        c->peaks[2 * k + 1] = hi;
    }
    return c;
}

// ------------------------------------------------------------------------------------------------
// spectral freeze, after Jean-Francois Charles' freeze8 (openprocess Freeze.h), sized for the tablet:
// 2048-point FFT at 4x overlap (the original: 4096). Matrix mode: per bin one of the last 8 frames at
// random each hop, phase accumulating; scan mode: sweeps back and forth through the last 32 frames.
class Freezer
{
public:
    static constexpr int kN = 2048, kHop = kN / 4, kBins = kN / 2 + 1, kFrames = 8, kScan = 32;
    Freezer()
    {
        fft.init(kN);
        for (int i = 0; i < kN; ++i) window[i] = 0.5f - 0.5f * std::cos(kTwoPi * i / kN);
        for (auto& c : ch) c.alloc();
        reset();
    }
    void reset()
    {
        for (auto& c : ch) c.clear();
        pos = 0; hopCount = 0; framesSeen = 0; captured = false; pending = false; wet = 0; sinceFreeze = 0;
        scanLen = 0; scanPos = 0; scanDir = 1; wasScan = scanMode;
    }
    void freezeAgain() { pending = true; }
    void process(float* L, float* R, int n, float slide, float denoise, float every, int mode, float scanSpeed)
    {
        scanMode = mode == 1;
        scanStep = scanSpeed * scanSpeed * 2.0f;
        const float slideHops = 1.0f + slide * slide * 80.0f;
        for (int i = 0; i < n; ++i)
        {
            float* io[2] = { L, R };
            for (int c = 0; c < 2; ++c)
            {
                auto& s = ch[c];
                s.in[pos] = io[c][i];
                io[c][i] = io[c][i] * (1.0f - wet) + s.out[pos] * wet;
                s.out[pos] = 0.0f;
            }
            wet += ((captured ? 1.0f : 0.0f) - wet) * 0.0005f;
            if (++pos >= kN) pos = 0;
            if (++hopCount >= kHop)
            {
                hopCount = 0;
                sinceFreeze += (double)kHop / kSR;
                if (every > 0.0f && captured && sinceFreeze >= every) pending = true;
                if (scanMode && !wasScan) pending = true;
                wasScan = scanMode;
                hop(slideHops, denoise);
            }
        }
    }

private:
    struct Channel
    {
        std::vector<float> in, out, lastPhase, acc, recMag, recDph, tgtMag, tgtDph, playMag, ringMag, ringDph, scanMag, scanDph;
        void alloc()
        {
            ringMag.assign(kScan * kBins, 0); ringDph.assign(kScan * kBins, 0);
            scanMag.assign(kScan * kBins, 0); scanDph.assign(kScan * kBins, 0);
            in.assign(kN, 0); out.assign(kN, 0); lastPhase.assign(kBins, 0); acc.assign(kBins, 0);
            recMag.assign(kFrames * kBins, 0); recDph.assign(kFrames * kBins, 0);
            tgtMag.assign(kFrames * kBins, 0); tgtDph.assign(kFrames * kBins, 0); playMag.assign(kFrames * kBins, 0);
        }
        void clear()
        {
            for (auto* v : { &in, &out, &lastPhase, &acc, &recMag, &recDph, &tgtMag, &tgtDph, &playMag, &ringMag, &ringDph, &scanMag, &scanDph })
                std::fill(v->begin(), v->end(), 0.0f);
        }
    };
    static float wrap(float d) { return d - kTwoPi * std::round(d / kTwoPi); }
    void hop(float slideHops, float denoise)
    {
        const int slot = framesSeen % kFrames, rslot = framesSeen % kScan;
        ++framesSeen;
        const int need = scanMode ? std::min(kScan, 16) : kFrames;
        const bool freezeNow = (!captured && framesSeen >= need) || (pending && framesSeen >= need);
        if (freezeNow) { scanLen = std::min(framesSeen, kScan); scanPos = 0; scanDir = 1; scanStart = framesSeen % kScan; }
        for (auto& s : ch)
        {
            for (int i = 0; i < kN; ++i) frame[i] = s.in[(pos + i) % kN] * window[i];
            fft.forward(frame, spec);
            for (int b = 0; b < kBins; ++b)
            {
                const float re = spec[2 * b], im = spec[2 * b + 1];
                const float ph = std::atan2(im, re);
                const float d = wrap(ph - s.lastPhase[b]);
                s.lastPhase[b] = ph;
                const float mag = std::sqrt(re * re + im * im);
                s.recMag[slot * kBins + b] = mag; s.recDph[slot * kBins + b] = d;
                s.ringMag[rslot * kBins + b] = mag; s.ringDph[rslot * kBins + b] = d;
            }
            if (freezeNow)
            {
                std::copy(s.recMag.begin(), s.recMag.end(), s.tgtMag.begin());
                std::copy(s.recDph.begin(), s.recDph.end(), s.tgtDph.begin());
                if (!captured) std::copy(s.tgtMag.begin(), s.tgtMag.end(), s.playMag.begin());
                if (scanMode) { std::copy(s.ringMag.begin(), s.ringMag.end(), s.scanMag.begin()); std::copy(s.ringDph.begin(), s.ringDph.end(), s.scanDph.begin()); }
            }
            if (!captured && !freezeNow) continue;
            float peak = 0;
            if (scanMode)
            {
                const int i0 = (int)scanPos, i1 = std::min(i0 + 1, std::max(0, scanLen - 1));
                const float f = scanPos - (float)i0;
                auto idx = [&](int k) { return ((scanStart - scanLen + k) % kScan + kScan) % kScan; };
                const int a0 = idx(i0), a1 = idx(i1), an = f < 0.5f ? a0 : a1;
                for (int b = 0; b < kBins; ++b) peak = std::max(peak, s.scanMag[a0 * kBins + b]);
                const float thr = denoise * denoise * 0.25f * peak;
                for (int b = 0; b < kBins; ++b)
                {
                    float a = s.scanMag[a0 * kBins + b] * (1 - f) + s.scanMag[a1 * kBins + b] * f;
                    const float expected = kTwoPi * (float)b * kHop / kN;
                    s.acc[b] += expected + wrap(s.scanDph[an * kBins + b] - expected);
                    if (a < thr) a = 0;
                    spec[2 * b] = a * std::cos(s.acc[b]);
                    spec[2 * b + 1] = a * std::sin(s.acc[b]);
                }
            }
            else
            {
                const float k = 1.0f / slideHops;
                for (size_t j = 0; j < s.playMag.size(); ++j) { s.playMag[j] += (s.tgtMag[j] - s.playMag[j]) * k; peak = std::max(peak, s.playMag[j]); }
                const float thr = denoise * denoise * 0.25f * peak;
                for (int b = 0; b < kBins; ++b)
                {
                    const int f = (int)(rng.uni() * kFrames) % kFrames;
                    float a = s.playMag[f * kBins + b];
                    const float expected = kTwoPi * (float)b * kHop / kN;
                    s.acc[b] += expected + wrap(s.tgtDph[f * kBins + b] - expected);
                    if (a < thr) a = 0;
                    spec[2 * b] = a * std::cos(s.acc[b]);
                    spec[2 * b + 1] = a * std::sin(s.acc[b]);
                }
            }
            fft.inverse(spec, frame);
            const float g = 1.0f / 1.5f;
            for (int i = 0; i < kN; ++i) s.out[(pos + i) % kN] += frame[i] * window[i] * g;
        }
        if (freezeNow) { captured = true; pending = false; sinceFreeze = 0; }
        if (scanMode && scanLen > 1)
        {
            scanPos += scanDir * scanStep;
            if (scanPos > scanLen - 1) { scanPos = 2.0f * (scanLen - 1) - scanPos; scanDir = -1; }
            if (scanPos < 0) { scanPos = -scanPos; scanDir = 1; }
            scanPos = clampf(scanPos, 0, (float)(scanLen - 1));
        }
    }
    RealFFT fft;
    float window[kN], frame[kN], spec[kN + 2];
    Channel ch[2];
    int pos = 0, hopCount = 0, framesSeen = 0, scanLen = 0, scanStart = 0;
    bool captured = false, pending = false, scanMode = false, wasScan = false;
    float scanPos = 0, scanDir = 1, scanStep = 0.18f, wet = 0;
    double sinceFreeze = 0;
    Rng rng { 22222 };
};
}

// ------------------------------------------------------------------------------------------------
enum OpParam { G_LEVEL = 0, G_SPEED, G_SKIP, G_FZSLIDE, G_FZDENOISE, G_FZEVERY, G_FZMODE, G_FZSCAN, G_MINUTES, G_TLPLAY, G_COUNT,
               I_BASE = 10, I_STRIDE = 6, OP_PCOUNT = I_BASE + op::kItems * I_STRIDE };
enum ItemField { F_CELL = 0, F_X, F_Y, F_S, F_E, F_FX };
enum OpCmd { C_SNAP_ITEM = 1, C_SNAP_CLEAR, C_SEG_CLEAR, C_SEG_ADD, C_TL_SEEK, C_REGEN, C_FREEZE_AGAIN, C_RESTORE, C_PREFETCH };

static ParamSpec gOpSpecs[OP_PCOUNT];
static char gOpNames[OP_PCOUNT][16], gOpLabels[OP_PCOUNT][28];

static void initOpSpecs()
{
    static bool done = false;
    if (done) return;
    done = true;
    auto set = [](int i, const char* name, const char* label, float mn, float mx, float def, int curve, const char* unit) {
        std::snprintf(gOpNames[i], 16, "%s", name);
        std::snprintf(gOpLabels[i], 28, "%s", label);
        gOpSpecs[i] = { gOpNames[i], mn, mx, def, curve, unit, gOpLabels[i] };
    };
    set(G_LEVEL, "level", "level", 0, 2, 1, LIN, "x");
    set(G_SPEED, "speed", "speed", 0.25f, 4.0f, 1.0f, EXP, "x");
    set(G_SKIP, "skip", "cd skip", 0, 1, 0.35f, LIN, "%");
    set(G_FZSLIDE, "fzslide", "freeze slide", 0, 1, 0.3f, LIN, "%");
    set(G_FZDENOISE, "fzdenoise", "freeze denoise", 0, 1, 0, LIN, "%");
    set(G_FZEVERY, "fzevery", "re-freeze", 0, 1, 0, LIN, "%");
    set(G_FZMODE, "fzmode", "freeze mode", 0, 1, 0, INT, "");
    set(G_FZSCAN, "fzscan", "scan speed", 0, 1, 0.6f, LIN, "%");
    set(G_MINUTES, "minutes", "length", 1, 30, 2, LIN, "min");
    set(G_TLPLAY, "tlplay", "play timeline", 0, 1, 0, BOOL, "");
    // a starting mix: an organ, a glass loop and a low drone (everything loops from the first second)
    const int defCell[3] = { 0, 35, 42 };
    const float defX[3] = { 0.3f, 0.7f, 0.5f }, defY[3] = { 0.62f, 0.55f, 0.5f };
    for (int k = 0; k < op::kItems; ++k)
    {
        const int o = I_BASE + k * I_STRIDE;
        char n[16], l[28];
        std::snprintf(n, 16, "i%dc", k + 1); std::snprintf(l, 28, "sound %d", k + 1);
        set(o + F_CELL, n, l, -1, 64, k < 3 ? (float)defCell[k] : -1.0f, INT, "");
        std::snprintf(n, 16, "i%dx", k + 1); std::snprintf(l, 28, "sound %d pan", k + 1);
        set(o + F_X, n, l, 0, 1, k < 3 ? defX[k] : 0.5f, LIN, "");
        std::snprintf(n, 16, "i%dy", k + 1); std::snprintf(l, 28, "sound %d volume", k + 1);
        set(o + F_Y, n, l, 0, 1, k < 3 ? defY[k] : 0.7f, LIN, "");
        std::snprintf(n, 16, "i%ds", k + 1); std::snprintf(l, 28, "sound %d start", k + 1);
        set(o + F_S, n, l, 0, 1, 0, LIN, "");
        std::snprintf(n, 16, "i%de", k + 1); std::snprintf(l, 28, "sound %d end", k + 1);
        set(o + F_E, n, l, 0, 1, 1, LIN, "");
        std::snprintf(n, 16, "i%df", k + 1); std::snprintf(l, 28, "sound %d effect", k + 1);
        set(o + F_FX, n, l, -1, 5, -1, INT, "");
    }
}

class Openproc : public Module
{
public:
    struct Item { int cell = -1, fx = -1; float x = 0.5f, y = 0.7f, s = 0, e = 1; };
    struct Snap { Item items[op::kItems]; int n = 0; };
    struct Seg { int snap = 0; float start = 0, len = 0.125f, morph = 0; int from = -1; float end = 0.125f; };
    struct Spec { int id; int cell; int item; float s, e, gain, pan; int fx; };

    Openproc() { initOpSpecs(); }
    ~Openproc() override
    {
        quit.store(true);
        if (worker.joinable()) worker.join();
        for (auto& c : cells) delete c.load();
        for (auto& c : inbox) delete c.load();
        for (auto& r : retired) delete r.cell;
        for (auto* f : freezers) delete f;
    }
    int id() const override { return M_OPENPROC; }
    const char* name() const override { return "openprocess"; }
    const ParamSpec* specs(int& n) const override { n = OP_PCOUNT; return gOpSpecs; }
    bool takesInput() const override { return true; }

    void prepare() override
    {
        for (auto& c : cells) c.store(nullptr);
        for (auto& c : inbox) c.store(nullptr);
        for (auto& w : wanted) w.store(0);
        for (auto& r : regen) r.store(-1);
        for (int i = 0; i < op::kFreezers; ++i) freezers[i] = new op::Freezer();
        worker = std::thread([this] { threadBackground(); workLoop(); });
    }

    // ---------------------------------------------------------------- audio
    void process(const float* inL, const float* inR, float* outL, float* outR, int n) override
    {
        std::memset(outL, 0, sizeof(float) * n);
        std::memset(outR, 0, sizeof(float) * n);
        const bool tl = p(G_TLPLAY) > 0.5f && nsegs > 0;
        int ns = tl ? buildTimeline(n) : buildMix();
        if (!tl) { setState(48, tlPos); setState(49, 0); }
        // overload guard: fewer voices (the quietest fade out first) and no new freezes below 0.7;
        // a freeze already sounding crossfades back to its loop instead of stopping dead
        const float q = EngineApi::quality();
        const int budget = 4 + (int)(28.0f * clampf((q - 0.5f) / 0.5f, 0.0f, 1.0f));
        if (ns > budget)
        {
            int order[48];
            for (int k = 0; k < ns; ++k) order[k] = k;
            for (int a = 1; a < ns; ++a)
                for (int b = a; b > 0 && vspecs[order[b]].gain > vspecs[order[b - 1]].gain; --b) std::swap(order[b], order[b - 1]);
            for (int r = budget; r < ns; ++r) vspecs[order[r]].gain = 0.0f;
        }
        const bool shedFreeze = q < 0.7f;
        setState(53, (float)budget);
        // mark the cells this moment needs (the worker makes missing ones first)
        for (int k = 0; k < ns; ++k) if (vspecs[k].cell >= 0 && vspecs[k].cell < op::kCells) wanted[vspecs[k].cell].store(1, std::memory_order_relaxed);

        for (auto& v : voices) v.used = false;
        for (int k = 0; k < ns; ++k)
        {
            const Spec& sp = vspecs[k];
            Voice* v = nullptr;
            for (auto& x : voices) if (x.id == sp.id) { v = &x; break; }
            if (!v) for (auto& x : voices) if (x.id < 0) { v = &x; break; }
            if (!v) continue;
            if (v->id != sp.id)
            {
                if (v->fz >= 0) fzUsed[v->fz] = false;
                *v = Voice();
                v->id = sp.id;
                v->phase = -1;
            }
            v->cell = sp.cell;
            v->item = sp.item;
            v->s = sp.s; v->e = sp.e;
            v->fx = sp.fx;
            const float pan = clampf(sp.pan, 0, 1);
            v->tgtL = sp.gain * std::min(1.0f, 2.0f * (1.0f - pan));
            v->tgtR = sp.gain * std::min(1.0f, 2.0f * pan);
            v->used = true;
            v->fzKeep = sp.fx == op::FX_FREEZE && !shedFreeze;
            if (sp.fx == op::FX_FREEZE && !shedFreeze && v->fz < 0)
                for (int f = 0; f < op::kFreezers; ++f)
                    if (!fzUsed[f]) { fzUsed[f] = true; v->fz = f; freezers[f]->reset(); v->fzGen = sp.item >= 0 ? fzGen[sp.item] : 0; break; }
            if (v->fz >= 0 && sp.fx != op::FX_FREEZE) { fzUsed[v->fz] = false; v->fz = -1; v->fzMix = 0; }
            if (v->fz >= 0 && sp.item >= 0 && fzGen[sp.item] != v->fzGen) { v->fzGen = fzGen[sp.item]; freezers[v->fz]->freezeAgain(); }
        }

        for (int k = 0; k < op::kItems; ++k) { setState(k, -1); setState(24 + k, 0); }
        const float speed = p(G_SPEED);
        for (auto& v : voices)
        {
            if (v.id < 0) continue;
            if (!v.used) { v.tgtL = 0; v.tgtR = 0; }
            for (int off = 0; off < n; off += 256) render(v, inL, inR, outL, outR, off, std::min(256, n - off), speed);
            if (v.item >= 0 && v.used) { setState(v.item, v.frac); setState(24 + v.item, v.gL + v.gR); }
            if (!v.used && std::fabs(v.gL) + std::fabs(v.gR) < 1e-4f)
            {
                if (v.fz >= 0) { fzUsed[v.fz] = false; v.fz = -1; }
                v.id = -1;
            }
        }
        const float lv = p(G_LEVEL);
        for (int i = 0; i < n; ++i) { outL[i] *= lv; outR[i] *= lv; }
        int ready = 0;
        for (int c = 0; c < op::kCells; ++c) ready += cells[c].load(std::memory_order_relaxed) != nullptr;
        setState(50, (float)ready);
        clock += n;
    }

    void reset() override
    {
        for (auto& v : voices) { if (v.fz >= 0) fzUsed[v.fz] = false; v = Voice(); }
    }

    void onEvent(const Event& e) override
    {
        if (e.type != EV_CMD) return;
        switch (e.a)
        {
            case C_SNAP_ITEM:
            {
                const int sn = e.b / 32, it = e.b % 32;
                if (sn < 0 || sn >= op::kSnaps || it < 0 || it >= op::kItems) return;
                Item& x = snaps[sn].items[it];
                x.cell = e.c / 8 - 1;
                x.fx = e.c % 8 - 1;
                x.x = e.x; x.y = e.y;
                x.s = std::floor(e.z / 1001.0f) / 1000.0f;
                x.e = (e.z - std::floor(e.z / 1001.0f) * 1001.0f) / 1000.0f;
                snaps[sn].n = std::max(snaps[sn].n, it + 1);
                if (x.cell >= 0 && x.cell < op::kCells) wanted[x.cell].store(1);
                break;
            }
            case C_SNAP_CLEAR:
                if (e.b >= 0 && e.b < op::kSnaps) { snaps[e.b] = Snap(); }
                break;
            case C_SEG_CLEAR: nsegs = 0; break;
            case C_SEG_ADD:
                if (nsegs < op::kSegs)
                {
                    Seg& s = segs[nsegs++];
                    s.snap = clampi(e.b, 0, op::kSnaps - 1);
                    s.start = clampf(e.x, 0, 1);
                    s.len = clampf(e.y, 0.002f, 1);
                    s.morph = clampf(e.z, 0, 1);
                    link();
                }
                break;
            case C_TL_SEEK: tlPos = clampf(e.x, 0, 1); break;
            case C_REGEN: if (e.b >= 0 && e.b < op::kCells) regen[e.b].store(std::max(1, e.c)); break;
            case C_RESTORE: if (e.b >= 0 && e.b < op::kCells) regen[e.b].store(0); break;
            case C_FREEZE_AGAIN: if (e.b >= 0 && e.b < op::kItems) ++fzGen[e.b]; break;
            case C_PREFETCH: if (e.b >= 0 && e.b < op::kCells) wanted[e.b].store(1); break;
            default: break;
        }
    }

    SampleBuf* adoptSample(int slot, SampleBuf* s) override
    {
        if (slot < 0 || slot >= op::kCells) return s;
        return inbox[slot].exchange(s); // the worker cuts it into a loop
    }

    int readArray(int which, float* out, int max) override
    {
        if (which >= 0 && which < op::kCells)
        {
            op::Cell* c = cells[which].load();
            if (!c) return 0;
            const int n = std::min(max, 2048);
            for (int i = 0; i < n; ++i) out[i] = c->peaks[i];
            return n;
        }
        if (which == 100) // per cell: ready (0/1), seconds, kind
        {
            int n = 0;
            for (int c = 0; c < op::kCells && n + 3 <= max; ++c)
            {
                op::Cell* x = cells[c].load();
                out[n++] = x ? 1.0f : 0.0f;
                out[n++] = x ? (float)x->frames / kSR : (float)op::loopSeconds(c);
                out[n++] = x ? (float)x->kind : 0.0f;
            }
            return n;
        }
        return 0;
    }

private:
    struct Voice
    {
        int id = -1, cell = -1, item = -1, fx = -1, fz = -1, fzGen = 0;
        bool fzKeep = false;   // false while a freeze is being shed: it crossfades back to the loop, then goes
        float fzMix = 0;
        double phase = -1;
        float s = 0, e = 1, tgtL = 0, tgtR = 0, gL = 0, gR = 0, env = 0, frac = 0;
        bool used = false;
    };

    // voice id: the same sound (cell + which copy of it) keeps its voice from the mix into the
    // timeline and from reel to reel, so its loop runs on
    static int voiceId(int cell, int copy) { return (cell + 1) * 32 + copy; }

    int buildMix()
    {
        bool anySolo = false;
        Item items[op::kItems];
        for (int k = 0; k < op::kItems; ++k)
        {
            const int o = I_BASE + k * I_STRIDE;
            Item& x = items[k];
            x.cell = (int)std::lround(p(o + F_CELL));
            x.fx = (int)std::lround(p(o + F_FX));
            x.x = p(o + F_X); x.y = p(o + F_Y); x.s = p(o + F_S); x.e = p(o + F_E);
            if (x.cell >= 0 && x.fx == op::FX_SOLO) anySolo = true;
        }
        setState(52, anySolo ? 1.0f : 0.0f);
        int ns = 0;
        for (int k = 0; k < op::kItems; ++k)
        {
            const Item& x = items[k];
            if (x.cell < 0 || x.cell > op::kLive) continue;
            int copy = 0;
            for (int j = 0; j < k; ++j) if (items[j].cell == x.cell) ++copy;
            float g = x.y * x.y;
            if (anySolo && x.fx != op::FX_SOLO) g = 0;
            vspecs[ns++] = { voiceId(x.cell, copy), x.cell, k, x.s, x.e, g, x.x, x.fx };
        }
        return ns;
    }

    // who glides from whom, and where each reel really stops
    void link()
    {
        for (int i = 0; i < nsegs; ++i) { segs[i].from = -1; segs[i].end = segs[i].start + segs[i].len; }
        for (int i = 0; i < nsegs; ++i)
        {
            Seg& b = segs[i];
            if (b.morph <= 0) continue;
            int best = -1;
            for (int j = 0; j < nsegs; ++j)
            {
                if (j == i) continue;
                const Seg& a = segs[j];
                if (a.start < b.start && a.start + a.len >= b.start - 0.0005f && (best < 0 || a.start > segs[best].start)) best = j;
            }
            b.from = best;
        }
        for (int i = 0; i < nsegs; ++i)
            for (int j = 0; j < nsegs; ++j)
                if (segs[j].from == i) segs[i].end = std::min(segs[i].end, segs[j].start); // handed on: the glide carries its sounds
    }

    int buildTimeline(int n)
    {
        const double L = p(G_MINUTES) * 60.0;
        tlPos += (float)(n / kSR / L);
        if (tlPos >= 1.0f) { tlPos = 0; prm[G_TLPLAY].store(0.0f); }
        setState(48, tlPos);
        setState(49, 1);
        int ns = 0;
        const float t = tlPos;
        for (int si = 0; si < nsegs && ns < 46; ++si)
        {
            const Seg& B = segs[si];
            if (t < B.start || t >= B.end) continue;
            setState(51, (float)si);
            const float mlen = B.morph * B.len;
            float w = 1.0f;
            if (mlen > 0) { float u = clampf((t - B.start) / mlen, 0, 1); w = u * u * (3 - 2 * u); }
            const float secs = (float)L;
            const float edgeIn = mlen > 0 && B.from >= 0 ? 1.0f : std::min(1.0f, (t - B.start) * secs / 0.03f);
            const bool handed = B.end < B.start + B.len - 1e-6f;
            const float edgeOut = handed ? 1.0f : std::min(1.0f, (B.end - t) * secs / 0.03f);
            const float edge = std::min(edgeIn, edgeOut);
            const Snap& sb = snaps[B.snap];
            const Snap* sa = (B.from >= 0 && w < 1.0f) ? &snaps[segs[B.from].snap] : nullptr;
            bool aTaken[op::kItems] = {};
            bool anySolo = false;
            for (int k = 0; k < sb.n; ++k) if (sb.items[k].cell >= 0 && sb.items[k].fx == op::FX_SOLO) anySolo = true;
            for (int k = 0; k < sb.n && ns < 46; ++k)
            {
                const Item& b = sb.items[k];
                if (b.cell < 0) continue;
                int copy = 0;
                for (int j = 0; j < k; ++j) if (sb.items[j].cell == b.cell) ++copy;
                int match = -1;
                if (sa)
                {
                    int c2 = 0;
                    for (int j = 0; j < sa->n; ++j)
                        if (sa->items[j].cell == b.cell && !aTaken[j]) { if (c2 == copy) { match = j; break; } ++c2; }
                }
                Item x = b;
                float g = b.y * b.y;
                if (match >= 0)
                {
                    const Item& a = sa->items[match];
                    aTaken[match] = true;
                    x.x = a.x + (b.x - a.x) * w; x.s = a.s + (b.s - a.s) * w; x.e = a.e + (b.e - a.e) * w;
                    const float ya = a.y + (b.y - a.y) * w;
                    g = ya * ya;
                }
                else if (sa) g *= w;
                if (anySolo && b.fx != op::FX_SOLO) g = 0;
                vspecs[ns++] = { voiceId(b.cell, copy), b.cell, -1, x.s, x.e, g * edge, x.x, b.fx };
            }
            if (sa)
                for (int j = 0; j < sa->n && ns < 46; ++j)
                {
                    const Item& a = sa->items[j];
                    if (a.cell < 0 || aTaken[j]) continue;
                    int copy = 0;
                    for (int q = 0; q < j; ++q) if (sa->items[q].cell == a.cell) ++copy;
                    vspecs[ns++] = { voiceId(a.cell, copy) + 16, a.cell, -1, a.s, a.e, a.y * a.y * (1 - w) * edge, a.x, a.fx };
                }
        }
        return ns;
    }

    static float effectEnv(int fx, float prog)
    {
        switch (fx)
        {
            case op::FX_FADEINOUT: return std::sin(kPi * prog);
            case op::FX_FADEIN: return prog;
            case op::FX_FADEOUT: return 1.0f - prog;
            default: return 1.0f;
        }
    }

    void render(Voice& v, const float* inL, const float* inR, float* outL, float* outR, int off, int n, float speed)
    {
        const float kG = 1.0f - std::exp(-1.0f / (kSR * 0.012f)), kE = 1.0f - std::exp(-1.0f / (kSR * 0.0015f));
        if (v.cell == op::kLive)
        {
            for (int i = 0; i < n; ++i)
            {
                v.env += ((v.fx == op::FX_MUTE ? 0.0f : 1.0f) - v.env) * kE;
                tl[i] = inL[off + i] * v.env;
                tr[i] = inR[off + i] * v.env;
            }
            v.frac = -1;
        }
        else
        {
            op::Cell* c = v.cell >= 0 && v.cell < op::kCells ? cells[v.cell].load(std::memory_order_acquire) : nullptr;
            if (!c || c->frames < 64) { std::memset(tl, 0, sizeof(float) * n); std::memset(tr, 0, sizeof(float) * n); v.frac = 0; }
            else
            {
                const int len = c->frames;
                const int16_t* d = c->d.data();
                double S = clampf(std::min(v.s, v.e), 0, 1) * (double)len, E = clampf(std::max(v.s, v.e), 0, 1) * (double)len;
                S = std::min(S, (double)len - 2);
                E = std::max(S + 2, std::min(E, (double)len - 1));
                const double minLen = std::max(32.0, kSR * 0.004);
                if (E - S < minLen) E = std::min((double)len - 1, S + minLen);
                const double xf = std::min(256.0, (E - S) * 0.25);
                const double body = std::max(1.0, E - S - xf);
                if (v.phase < S || v.phase >= E) v.phase = S;
                auto read = [&](int ch, double pos) {
                    const int i = (int)pos;
                    const float f = (float)(pos - i);
                    const int j = std::min(i + 1, len - 1);
                    return (d[2 * i + ch] + (d[2 * j + ch] - d[2 * i + ch]) * f) * (1.0f / 32768.0f);
                };
                const float mute = v.fx == op::FX_MUTE ? 0.0f : 1.0f;
                for (int i = 0; i < n; ++i)
                {
                    double ph = v.phase;
                    float l = read(0, ph), r = read(1, ph);
                    if (ph > E - xf)
                    {
                        const float t = (float)((ph - (E - xf)) / xf);
                        const double q = S + (ph - (E - xf));
                        l = l * (1.0f - t) + read(0, q) * t;
                        r = r * (1.0f - t) + read(1, q) * t;
                    }
                    const float prog = (float)clampf((float)((ph - S) / body), 0, 1);
                    v.env += (effectEnv(v.fx, prog) * mute - v.env) * kE;
                    tl[i] = l * v.env;
                    tr[i] = r * v.env;
                    ph += speed;
                    if (ph >= E) ph -= body;
                    if (ph < S) ph = S;
                    v.phase = ph;
                }
                v.frac = (float)clampf((float)((v.phase - S) / body), 0, 1);
            }
        }
        if (v.fz >= 0)
        {
            std::memcpy(dl, tl, sizeof(float) * n);
            std::memcpy(dr, tr, sizeof(float) * n);
            freezers[v.fz]->process(tl, tr, n, p(G_FZSLIDE), p(G_FZDENOISE),
                                    p(G_FZEVERY) <= 0.001f ? 0.0f : 0.5f * std::pow(40.0f, p(G_FZEVERY)), (int)std::lround(p(G_FZMODE)), p(G_FZSCAN));
            const float target = v.fzKeep ? 1.0f : 0.0f, k = 1.0f / (0.3f * kSR);
            for (int i = 0; i < n; ++i)
            {
                v.fzMix += clampf(target - v.fzMix, -k, k);
                tl[i] = dl[i] + (tl[i] - dl[i]) * v.fzMix;
                tr[i] = dr[i] + (tr[i] - dr[i]) * v.fzMix;
            }
            if (!v.fzKeep && v.fzMix <= 0.0f) { fzUsed[v.fz] = false; v.fz = -1; }
        }
        for (int i = 0; i < n; ++i)
        {
            v.gL += (v.tgtL - v.gL) * kG;
            v.gR += (v.tgtR - v.gR) * kG;
            outL[off + i] += tl[i] * v.gL;
            outR[off + i] += tr[i] * v.gR;
        }
    }

    // ---------------------------------------------------------------- worker: makes loops
    void install(int c, op::Cell* x)
    {
        op::Cell* old = cells[c].exchange(x);
        if (old) retire(old);
    }
    void retire(op::Cell* c)
    {
        for (auto& r : retired) if (!r.cell) { r.cell = c; r.at = clock; return; }
        // full: keep it (never free what the audio thread may hold)
    }

    void workLoop()
    {
        int next = 0;
        while (!quit.load())
        {
            bool did = false;
            // free loops nobody can be reading any more (a second after they were replaced)
            for (auto& r : retired) if (r.cell && clock - r.at > (int64_t)kSR) { delete r.cell; r.cell = nullptr; }
            // grabs and files: cut into loops
            for (int c = 0; c < op::kCells && !quit.load(); ++c)
            {
                SampleBuf* s = inbox[c].exchange(nullptr);
                if (!s) continue;
                op::Buf src;
                src.n = s->frames;
                src.c[0] = s->L;
                src.c[1] = s->R;
                delete s;
                const float skip = p(G_SKIP);
                op::Buf out;
                const double secs = src.n / kRateD();
                if (skip < 0.01f || src.n < 4096)
                {
                    const int n = std::min(src.n, (int)(12.0 * kSR));
                    out.make(n / kRateD());
                    for (int ch = 0; ch < 2; ++ch) std::copy(src.c[ch].begin(), src.c[ch].begin() + std::min(n, out.n), out.c[ch].begin());
                    // short fades at the loop's ends
                    const int f = std::min(256, out.n / 4);
                    for (int i = 0; i < f; ++i) for (int ch = 0; ch < 2; ++ch) { out.c[ch][i] *= (float)i / f; out.c[ch][out.n - 1 - i] *= (float)i / f; }
                }
                else op::cdSkip(src, out, clampf((float)(secs * 0.6), 0.5f, 8.0f), skip, (uint32_t)(c * 131 + clock));
                op::normalise(out, false);
                install(c, op::toCell(out, 1));
                did = true;
            }
            // re-skips / back to the built-in loop
            for (int c = 0; c < op::kCells && !quit.load(); ++c)
            {
                const int seed = regen[c].exchange(-1);
                if (seed < 0) continue;
                op::Buf out;
                op::makeBuiltin(c, (uint32_t)seed, out);
                install(c, op::toCell(out, 0));
                did = true;
            }
            // built-in loops are made when first wanted (a sound in the mix, a snapshot, a finger on the
            // browser): the whole bank would be ~26 MB, too much to hold on the tablet for nothing
            int pick = -1;
            for (int k = 0; k < op::kCells; ++k)
            {
                const int c = (next + k) % op::kCells;
                if (wanted[c].load() && !cells[c].load()) { pick = c; next = c + 1; break; }
            }
            if (pick >= 0 && !quit.load())
            {
                op::Buf out;
                op::makeBuiltin(pick, 0, out);
                op::Cell* x = op::toCell(out, 0);
                op::Cell* exp = nullptr;
                if (!cells[pick].compare_exchange_strong(exp, x)) delete x;
                did = true;
            }
            if (!did) std::this_thread::sleep_for(std::chrono::milliseconds(30));
        }
    }
    static double kRateD() { return 44100.0; }

    std::atomic<op::Cell*> cells[op::kCells];
    std::atomic<SampleBuf*> inbox[op::kCells];
    std::atomic<int> wanted[op::kCells];
    std::atomic<int> regen[op::kCells];
    struct Retired { op::Cell* cell = nullptr; int64_t at = 0; };
    Retired retired[256];
    volatile int64_t clock = 0;
    std::thread worker;
    std::atomic<bool> quit { false };

    Voice voices[op::kSlots];
    Spec vspecs[48];
    op::Freezer* freezers[op::kFreezers] = {};
    bool fzUsed[op::kFreezers] = {};
    int fzGen[op::kItems] = {};
    float tl[256], tr[256], dl[256], dr[256];

    Snap snaps[op::kSnaps];
    Seg segs[op::kSegs];
    int nsegs = 0;
    float tlPos = 0;
};

Module* makeOpenproc() { return new Openproc(); }
}
