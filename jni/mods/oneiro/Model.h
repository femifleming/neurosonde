// Oneirophone — the difference-tone model.
//
// Everything here follows A. Chechile, "Practical Applications of Difference Tones in Electronic Music
// Composition and Synthesis" (Stanford, 2020):
//  * Chapter 4 (the Ear Tone Toolbox): the five ways of solving acoustic primaries from wanted ear tones
//    (DiffTone, f1ratio, f1half/f2half, DiffTone_3t, DPSpec), all reproduced in solvePrimaries().
//  * Chapter 2 (power series model): quadratic and cubic distortion products of any set of components,
//    reproduced in predictEarTones().
//  * Chapter 3 (perceptual study): mean discrimination indices per difference tone class (Table 3.4,
//    mean of groups A and B) used as "salience" for display and for the phantom (simulated) ear tones.
//  * Chapter 5 (Table 5.1): the 33-note scale of On the Sensations of Tone VII (constant 1200 Hz CDT).
#pragma once
#include <array>
#include <vector>
#include <cmath>
#include <algorithm>
#include <cstdio>
#include <string>

namespace oneiro
{
enum Mode { mDiffTone = 0, mF1Ratio, mF1Half, mF2Half, mThreeTone, mSpectrum, mScaleVII, numModes };
inline const char* modeName (int m)
{
    static const char* n[] = { "DiffTone", "f1 · ratio", "f1 · half", "f2 · half", "Three-tone", "DP spectrum", "Scale VII" };
    return n[std::clamp (m, 0, numModes - 1)];
}

// what a MIDI key sets
enum KeyTarget { kFixed = 0, kQDT, kCDT, kC3, kPrimary, numKeyTargets };
inline const char* keyTargetName (int k)
{
    static const char* n[] = { "nothing (fixed)", "QDT  f2-f1", "CDT  2f1-f2", "CDT  f1+f2-f3", "primary f1" };
    return n[std::clamp (k, 0, numKeyTargets - 1)];
}

// Table 5.1: f1, f2 of the Sensations of Tone VII scale (QDT varies, CDT held at 1200 Hz)
inline const std::array<std::array<float, 2>, 33>& scaleVII()
{
    static const std::array<std::array<float, 2>, 33> t { {
        {1289,1378},{1301,1402},{1339,1478},{1349,1498},{1376,1552},{1446,1692},{1464,1728},{1514,1828},
        {1560,1920},{1600,2000},{1650,2100},{1709,2218},{1756,2312},{1828,2456},{1850,2500},{1890,2580},
        {1923,2646},{1960,2720},{2029,2858},{2081,2962},{2110,3020},{2142,3084},{2304,3408},{2375,3550},
        {2480,3760},{2518,3836},{2634,4068},{2689,4178},{2728,4256},{2814,4428},{2870,4540},{2947,4694},{3017,4834} } };
    return t;
}

struct Settings
{
    int mode = mDiffTone;
    float qdt = 400, cdt = 1200, c3 = 300;     // wanted ear tones (Hz)
    float f1 = 1600, f2 = 2000, ratio = 1.22f; // primaries
    int halfBy = 0;                            // f1/f2 half: 0 = by QDT, 1 = by CDT
    int partials = 12;                         // DP spectrum count (2..12)
    int scaleNote = 10;                        // Scale VII note (1..33) when no key sets it
};

struct Primaries
{
    int n = 0;
    std::array<float, 12> f {};
    bool valid = true;     // false if the request could not be met (negative or misordered primaries)
};

// keyHz < 0 : no key (use the knobs). keyNote: MIDI note (for Scale VII)
inline Primaries solvePrimaries (Settings s, int keyTarget, float keyHz, int keyNote = -1)
{
    Primaries p;
    const bool key = keyHz > 0 && keyTarget != kFixed;
    auto kt = key ? keyTarget : kFixed;

    switch (s.mode)
    {
        case mDiffTone:   // f1 = fQ + fC, f2 = 2fQ + fC
            if (kt == kQDT || kt == kC3) s.qdt = keyHz;
            else if (kt == kCDT) s.cdt = keyHz;
            else if (kt == kPrimary) s.qdt = keyHz - s.cdt;
            p.n = 2; p.f[0] = s.qdt + s.cdt; p.f[1] = 2 * s.qdt + s.cdt;
            p.valid = s.qdt > 0 && s.cdt > 0;
            break;

        case mF1Ratio:    // f2 = f1 * r
        {
            const float r = s.ratio;
            if (kt == kQDT || kt == kC3) s.f1 = keyHz / (r - 1);
            else if (kt == kCDT) s.f1 = r < 2 ? keyHz / (2 - r) : s.f1;
            else if (kt == kPrimary) s.f1 = keyHz;
            p.n = 2; p.f[0] = s.f1; p.f[1] = s.f1 * r;
            break;
        }

        case mF1Half:     // f1 given; f2 = fQ + f1 or f2 = 2f1 - fC
            if (kt == kPrimary) s.f1 = keyHz;
            p.n = 2; p.f[0] = s.f1;
            if (kt == kQDT || kt == kC3 || (kt != kCDT && s.halfBy == 0))
                p.f[1] = s.f1 + ((kt == kQDT || kt == kC3) ? keyHz : s.qdt);
            else
                p.f[1] = 2 * s.f1 - (kt == kCDT ? keyHz : s.cdt);
            p.valid = p.f[1] > p.f[0];
            break;

        case mF2Half:     // f2 given; f1 = f2 - fQ or f1 = (fC + f2) / 2
            if (kt == kPrimary) s.f2 = keyHz;
            p.n = 2; p.f[1] = s.f2;
            if (kt == kQDT || kt == kC3 || (kt != kCDT && s.halfBy == 0))
                p.f[0] = s.f2 - ((kt == kQDT || kt == kC3) ? keyHz : s.qdt);
            else
                p.f[0] = 0.5f * ((kt == kCDT ? keyHz : s.cdt) + s.f2);
            p.valid = p.f[0] > 0 && p.f[1] > p.f[0];
            break;

        case mThreeTone:  // f1 = fQ + fC, f2 = f1 + fQ, f3 = f1 + f2 - fCDT2
            if (kt == kQDT) s.qdt = keyHz;
            else if (kt == kCDT) s.cdt = keyHz;
            else if (kt == kC3) s.c3 = keyHz;
            else if (kt == kPrimary) s.qdt = keyHz - s.cdt;
            p.n = 3; p.f[0] = s.qdt + s.cdt; p.f[1] = p.f[0] + s.qdt; p.f[2] = p.f[0] + p.f[1] - s.c3;
            p.valid = s.qdt > 0 && s.cdt > 0 && p.f[2] > p.f[1];
            break;

        case mSpectrum:   // fn = (n-1) f0 + f1
        {
            float f0 = s.qdt, f1 = s.f1;
            if (kt == kQDT || kt == kC3) f0 = keyHz;
            else if (kt == kCDT) f1 = keyHz + f0;   // CDT 2f1-f2 = f1 - f0
            else if (kt == kPrimary) f1 = keyHz;
            p.n = std::clamp (s.partials, 2, 12);
            for (int i = 0; i < p.n; ++i) p.f[(size_t) i] = f1 + (float) i * f0;
            break;
        }

        case mScaleVII:
        default:
        {
            int idx = s.scaleNote;
            if (key && keyNote >= 0) idx = keyNote - 60 + 1;          // middle C = note 1
            idx = std::clamp (idx, 1, 33);
            p.n = 2; p.f[0] = scaleVII()[(size_t) idx - 1][0]; p.f[1] = scaleVII()[(size_t) idx - 1][1];
            break;
        }
    }
    for (int i = 0; i < p.n; ++i)
        if (! (p.f[(size_t) i] > 1.0f) || ! std::isfinite (p.f[(size_t) i])) p.valid = false;
    return p;
}

// ---------------------------------------------------------------------------------------------------
// Ear tone prediction (Chapter 2): quadratic (fi - fj) and cubic (2fi - fj, fi + fj - fk) products that
// fall below the lowest primary (Table 3.2.b excludes the ones above it).
enum DPClass { dQDT2t = 0, dCDT2t, dCDT_211, dCDT_213, dCDT_223, dCDT_123, dQDT_21, dQDT_31, dQDT_32, dOther, numDPClasses };

inline const char* dpClassName (int c)
{
    static const char* n[] = { "f2-f1", "2f1-f2", "2f1-f2", "2f1-f3", "2f2-f3", "f1+f2-f3", "f2-f1", "f3-f1", "f3-f2", "" };
    return n[std::clamp (c, 0, numDPClasses - 1)];
}

// mean discrimination index, mean of groups A and B (Table 3.4); threshold was 0.2294
inline float classSalience (int c)
{
    static const float d[] = { 0.513f, 0.421f, 0.337f, 0.113f, 0.146f, 0.305f, 0.339f, 0.256f, 0.453f, 0.2f };
    return d[std::clamp (c, 0, numDPClasses - 1)];
}
constexpr float salienceThreshold = 0.2294f;

struct DP
{
    float hz = 0;
    int kind = 0;           // 0 quadratic fb-fa, 1 cubic 2fa-fb, 2 cubic fa+fb-fc (a<b<c, by frequency order)
    int cls = dOther;
    float salience = 0;     // discrimination-index scale (0..~0.6)
    int a = 0, b = 0, c = 0;
    int order() const { return kind == 0 ? 2 : 3; }
};

// Allocation-free (safe on the audio thread). amps: relative linear level per primary, in frequency order
// of p.f (may be null). Writes up to cap tones sorted by salience; returns the count.
inline int predictCore (const Primaries& p, const float* amps, DP* out, int cap)
{
    if (p.n < 2 || cap <= 0) return 0;
    const int n = p.n;
    std::array<int, 12> idx {};
    for (int i = 0; i < n; ++i) idx[(size_t) i] = i;
    std::sort (idx.begin(), idx.begin() + n, [&] (int x, int y) { return p.f[(size_t) x] < p.f[(size_t) y]; });
    auto F = [&] (int k) { return p.f[(size_t) idx[(size_t) k]]; };
    auto A = [&] (int k) { return amps ? std::max (0.0f, amps[idx[(size_t) k]]) : 1.0f; };
    const float lowest = F (0);

    constexpr int pool = 96;
    DP tmp[pool]; int cnt = 0;
    auto add = [&] (float hz, int kind, int cls, float sal, int a, int b, int c)
    {
        if (! (hz > 15.0f) || hz >= lowest - 1.0f || sal <= 0.0005f) return;
        for (int i = 0; i < cnt; ++i)
            if (std::abs (tmp[i].hz - hz) < 0.75f) { tmp[i].salience = std::max (tmp[i].salience, sal) + 0.02f; return; } // coinciding products reinforce
        if (cnt < pool) tmp[cnt++] = { hz, kind, cls, sal, a, b, c };
    };
    // cubic tones depend on the primary ratio: strongest near f2/f1 = 1.22, fading above ~1.5 (Ch. 3, Ch. 4)
    auto cubicRatio = [] (float r) { return std::clamp (1.0f - std::max (0.0f, r - 1.25f) / 0.45f, 0.08f, 1.0f); };
    // quadratic tones are largely ratio independent, slight decrease at high ratios
    auto quadRatio = [] (float r) { return std::clamp (1.0f - std::max (0.0f, r - 1.6f) / 0.8f, 0.3f, 1.0f); };

    const bool two = n == 2, three = n == 3;
    for (int a = 0; a < n; ++a)
        for (int b = a + 1; b < n; ++b)
        {
            const float r = F (b) / F (a);
            const int cq = two ? dQDT2t : three ? (a == 0 && b == 1 ? dQDT_21 : a == 0 ? dQDT_31 : dQDT_32) : dOther;
            const float sq = (cq == dOther ? 0.42f / std::sqrt ((float) (b - a)) : classSalience (cq)) * quadRatio (r) * std::sqrt (A (a) * A (b));
            add (F (b) - F (a), 0, cq, sq, a, b, 0);

            const int cc = two ? dCDT2t : three ? (a == 0 && b == 1 ? dCDT_211 : a == 0 ? dCDT_213 : dCDT_223) : dOther;
            const float sc = (cc == dOther ? 0.28f / (float) (b - a) : classSalience (cc)) * cubicRatio (r) * std::cbrt (A (a) * A (a) * A (b));
            add (2 * F (a) - F (b), 1, cc, sc, a, b, 0);
        }
    for (int a = 0; a < n; ++a)
        for (int b = a + 1; b < n; ++b)
            for (int c = b + 1; c < n; ++c)
            {
                const int cl = three ? dCDT_123 : dOther;
                const float s = (cl == dOther ? 0.10f : classSalience (cl)) * cubicRatio (0.9f * F (c) / F (a)) * std::cbrt (A (a) * A (b) * A (c));
                add (F (a) + F (b) - F (c), 2, cl, s, a, b, c);
            }
    std::sort (tmp, tmp + cnt, [] (const DP& x, const DP& y) { return x.salience > y.salience; });
    const int m = std::min (cnt, cap);
    for (int i = 0; i < m; ++i) out[i] = tmp[i];
    return m;
}

inline std::string dpLabel (const DP& d)
{
    auto nm = [] (int i) { return "f" + std::to_string (i + 1); };
    if (d.kind == 0) return nm (d.b) + "-" + nm (d.a);
    if (d.kind == 1) return "2" + nm (d.a) + "-" + nm (d.b);
    return nm (d.a) + "+" + nm (d.b) + "-" + nm (d.c);
}

inline std::vector<DP> predictEarTones (const Primaries& p, const float* amps = nullptr, int maxTones = 32)
{
    std::vector<DP> v ((size_t) maxTones);
    v.resize ((size_t) predictCore (p, amps, v.data(), maxTones));
    return v;
}

inline std::string noteName (float hz)
{
    if (hz <= 0) return "-";
    static const char* n[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    const float m = 69.0f + 12.0f * std::log2 (hz / 440.0f);
    const int r = (int) std::lround (m);
    const int cents = (int) std::lround ((m - (float) r) * 100.0f);
    char buf[32];
    std::snprintf (buf, sizeof buf, "%s%d%s%d", n[((r % 12) + 12) % 12], r / 12 - 1, cents >= 0 ? "+" : "", cents);
    return buf;
}

// Greenwood (1990) human cochlear map: place from apex (0) to base (1) for a frequency
inline float cochlearPlace (float hz)
{
    const float x = std::log10 (std::max (hz, 20.0f) / 165.4f + 0.88f) / 2.1f;
    return std::clamp (x, 0.0f, 1.0f);
}

// ---------------------------------------------------------------------------------------------------
// Oneirology: a compressed sleep cycle (hypnogram). Stages: 0 wake, 1 REM, 2 N1, 3 N2, 4 N3.
// One "night" = 4 cycles, deeper slow-wave sleep early, longer REM late — the classic shape.
struct HypnoPoint { float t; int stage; };
inline const std::vector<HypnoPoint>& hypnogram()
{
    static const std::vector<HypnoPoint> h {
        {0.00f,0},{0.03f,2},{0.06f,3},{0.10f,4},{0.17f,3},{0.20f,4},{0.24f,3},{0.27f,1},
        {0.30f,3},{0.34f,4},{0.39f,3},{0.44f,1},{0.48f,0},{0.49f,2},{0.52f,3},{0.58f,4},
        {0.61f,3},{0.65f,1},{0.72f,2},{0.75f,3},{0.81f,1},{0.90f,3},{0.93f,1},{0.985f,0},{1.0f,0} };
    return h;
}
inline const char* stageName (int s) { static const char* n[] = { "wake", "REM", "N1", "N2", "N3" }; return n[std::clamp (s, 0, 4)]; }

// band energies delta, theta, alpha, beta (0..1) per stage
inline std::array<float, 4> stageBands (int s)
{
    static const float b[5][4] = { {0.10f,0.20f,0.85f,0.70f}, {0.15f,0.85f,0.20f,0.65f}, {0.20f,0.70f,0.35f,0.20f},
                                   {0.50f,0.50f,0.15f,0.20f}, {1.00f,0.30f,0.05f,0.05f} };
    s = std::clamp (s, 0, 4);
    return { b[s][0], b[s][1], b[s][2], b[s][3] };
}

inline int stageAt (float phase)
{
    const auto& h = hypnogram();
    phase = phase - std::floor (phase);
    int st = 0;
    for (auto& pnt : h) { if (pnt.t <= phase) st = pnt.stage; else break; }
    return st;
}
} // namespace oneiro
