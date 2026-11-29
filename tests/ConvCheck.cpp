// ConvCheck: the neural convolution reverb. Its output is exactly the network-written response (overlap-save at a
// 256-sample latency), it follows the network (a new response every `rate` seconds, crossfaded without clicks), freeze
// holds it, a bright decoded sound makes a bright tail and a voiced one rings at its pitch, the four ambisonic channels
// are decorrelated, and the audio path does not allocate.
#include "../Source/dsp/NeuralConv.h"
#include "TestDir.h"
#include <cstdio>
#include <chrono>
#include <thread>
#include <new>
#include <cstdlib>
using namespace ns; using namespace ns::dsp;
static int fails = 0;
#define CHECK(c, ...) do { std::printf ((c) ? "  ok   " : "  FAIL "); std::printf (__VA_ARGS__); std::printf ("\n"); if (! (c)) ++fails; } while (0)

static std::atomic<long> allocs { 0 }; static thread_local bool counting = false;   // (this thread only: the writer thread allocates, by design)
void* operator new (size_t n) { if (counting) allocs.fetch_add (1); if (void* p = std::malloc (n ? n : 1)) return p; throw std::bad_alloc(); }
void operator delete (void* p) noexcept { std::free (p); }
void operator delete (void* p, size_t) noexcept { std::free (p); }

static Control seedBright (bool bright, float f0 = 0, float voicing = 0)
{
    Control c; c.loud = -20; c.f0 = f0 > 0 ? f0 : 220; c.voicing = voicing; c.centroid = bright ? 4000 : 400; c.flatness = 0.3f;
    for (int b = 0; b < kMel; ++b) { const float pos = (float) b / (kMel - 1); c.mel[b] = bright ? -60 + 50 * pos : -10 - 50 * pos; }
    for (int h = 0; h < kHarm; ++h) c.harm[h] = h == 0 ? 0.6f : 0.4f / (kHarm - 1);
    for (int j = 0; j < kZ; ++j) c.z[j] = 0.3f * std::sin ((float) j);
    return c;
}
static double centroidOf (const std::vector<float>& x, float sr)
{
    RealFFT f; const int N = 4096; f.init (N); std::vector<float> seg (N, 0.0f); std::vector<std::complex<float>> X (N / 2 + 1);
    double num = 0, den = 0;
    for (size_t at = 0; at + N <= x.size(); at += N)
    {
        std::copy (x.begin() + (long) at, x.begin() + (long) at + N, seg.begin()); f.forward (seg.data(), X.data());
        for (int j = 1; j <= N / 2; ++j) { const double p = std::norm (X[(size_t) j]); num += p * j * sr / N; den += p; }
    }
    return num / (den + 1e-30);
}

int main()
{
    const float sr = 48000; const int n = 480;
    NeuralConvolver cv; cv.prepare (sr, 4.0f);
    cv.channels.store (2); cv.lengthSec.store (1.0f); cv.rateSec.store (0.5f); cv.preDelayMs.store (0.0f);
    std::vector<float> in (n, 0.0f), o0 (n), o1 (n), o2 (n), o3 (n); float* outs[4] = { o0.data(), o1.data(), o2.data(), o3.data() };
    auto run = [&] (double seconds, int ch, std::vector<float>* rec = nullptr, std::vector<float>* rec2 = nullptr, const std::function<float (int64_t)>& sig = {})
    {
        static int64_t t = 0;
        for (int b = 0; b < (int) (seconds * sr / n); ++b)
        {
            for (int i = 0; i < n; ++i) in[(size_t) i] = sig ? sig (t + i) : 0.0f;
            t += n; cv.process (in.data(), outs, ch, n);
            if (rec) rec->insert (rec->end(), o0.begin(), o0.end());
            if (rec2) rec2->insert (rec2->end(), o1.begin(), o1.end());
            std::this_thread::sleep_for (std::chrono::milliseconds (2));
        }
    };
    // a new response from the network, written and faded in (however long the writing takes on this machine)
    auto waitNew = [&] (int ch)
    {
        const auto g = cv.generationCount(); cv.regenerate();
        for (int k = 0; k < 100 && cv.generationCount() == g; ++k) run (0.1, ch);
        run (0.6, ch);   // (the crossfade)
    };
    // nothing decoded yet: silent
    run (0.3, 2);
    float pk = 0; for (float v : o0) pk = std::max (pk, std::abs (v));
    CHECK (pk == 0.0f, "before the network has said anything: silent");
    // the network speaks: a response is written and faded in
    cv.setSeed (seedBright (false));
    run (1.5, 2);
    CHECK (cv.generationCount() >= 1, "the network wrote a response (%llu so far)", (unsigned long long) cv.generationCount());
    // exactness: freeze, let the fade finish, then an impulse in -> the response out, 256 samples late
    cv.frozen.store (true); run (1.0, 2);
    std::vector<std::vector<float>> ir; cv.current (ir);
    std::vector<float> y, yR;
    run (1.3, 2, &y, &yR, [] (int64_t t) { static int64_t first = -1; if (first < 0) first = t; return t == first ? 1.0f : 0.0f; });
    double err = 0, ref = 0;
    for (size_t i = 0; i < ir[0].size() && i + NeuralConvolver::B < y.size(); ++i) { const double d = y[i + NeuralConvolver::B] - ir[0][i]; err += d * d; ref += (double) ir[0][i] * ir[0][i]; }
    CHECK (ref > 0 && err / ref < 1e-8, "the output is the network's response, exactly, %d samples late (relative error %.1e)", NeuralConvolver::B, err / std::max (1e-30, ref));
    // freeze holds it
    const auto g0 = cv.generationCount(); run (2.0, 2);
    CHECK (cv.generationCount() == g0, "frozen: no new response in 2 s (still %llu)", (unsigned long long) g0);
    // unfreezing follows the network: a bright sound makes a bright tail
    cv.frozen.store (false); cv.setSeed (seedBright (true)); waitNew (2);
    std::vector<std::vector<float>> irB; cv.current (irB);
    const double cDark = centroidOf (ir[0], sr), cBright = centroidOf (irB[0], sr);
    CHECK (cv.generationCount() > g0 && cBright > cDark * 1.5, "it follows the network: a dark sound's tail centroid %.0f Hz, a bright one's %.0f Hz", cDark, cBright);
    // a voiced sound rings at its pitch in the tail
    cv.setSeed (seedBright (false, 300, 1)); waitNew (2);
    std::vector<std::vector<float>> irV; cv.current (irV);
    {
        RealFFT f; const int N = 16384; f.init (N); std::vector<float> seg (N, 0.0f); std::vector<std::complex<float>> X (N / 2 + 1);
        for (int i = 0; i < N && i < (int) irV[0].size(); ++i) seg[(size_t) i] = irV[0][(size_t) i];
        f.forward (seg.data(), X.data());
        auto band = [&] (float hz) { const int j = (int) (hz * N / sr); double e = 0; for (int q = j - 3; q <= j + 3; ++q) e += std::norm (X[(size_t) q]); return e; };
        const double atF0 = band (300), off = 0.5 * (band (250) + band (350));
        CHECK (atF0 > off * 3, "a voiced sound rings at its pitch in the tail (300 Hz %.1f dB above its neighbours)", 10 * std::log10 (atF0 / (off + 1e-30)));
    }
    // stereo decorrelated
    {
        double xy = 0, xx = 0, yy = 0; for (size_t i = 0; i < irV[0].size(); ++i) { xy += (double) irV[0][i] * irV[1][i]; xx += (double) irV[0][i] * irV[0][i]; yy += (double) irV[1][i] * irV[1][i]; }
        CHECK (std::abs (xy / std::sqrt (xx * yy)) < 0.2, "stereo: the two responses are decorrelated (r = %.3f)", xy / std::sqrt (xx * yy));
    }
    // no clicks while it changes under a continuous signal; no allocation in process
    {
        std::vector<float> y2; cv.rateSec.store (0.25f);
        std::mt19937 r (5); std::normal_distribution<float> nd;
        (void) r; (void) nd;
        const auto gBefore = cv.generationCount();
        for (int k = 0; k < 12; ++k)
        {
            cv.setSeed (seedBright (k % 2 == 0));
            // a low tone: the output is smooth, so a click (a step out of proportion) would stand out
            run (0.3, 2, &y2, nullptr, [&] (int64_t t) { return 0.2f * (float) std::sin (2 * M_PI * 110 * t / 48000.0); });
        }
        float jump = 0, level = 0; for (size_t i = 1; i < y2.size(); ++i) { jump = std::max (jump, std::abs (y2[i] - y2[i - 1])); level = std::max (level, std::abs (y2[i])); }
        CHECK (cv.generationCount() >= gBefore + 3 && jump < level * 0.2f, "%llu new responses in 3.6 s under a tone: no clicks (largest step %.4f against peak %.3f)",
               (unsigned long long) (cv.generationCount() - gBefore), jump, level);
        // allocation: count only around process() itself
        std::vector<float> z (n, 0.0f); allocs.store (0); counting = true;
        for (int b = 0; b < 400; ++b) cv.process (z.data(), outs, 2, n);
        counting = false;
        CHECK (allocs.load() == 0, "process() allocates nothing (%ld allocations in 400 blocks)", allocs.load());
    }
    // Neurogrande: four channels, first-order ambisonics
    {
        cv.channels.store (4); waitNew (4);
        std::vector<std::vector<float>> ir4; cv.current (ir4);
        double e[4] {}, c01 = 0;
        for (size_t i = 0; i < ir4[0].size(); ++i) { for (int c = 0; c < 4; ++c) e[c] += (double) ir4[(size_t) c][i] * ir4[(size_t) c][i]; c01 += (double) ir4[0][i] * ir4[1][i]; }
        CHECK (ir4.size() == 4 && std::abs (c01 / std::sqrt (e[0] * e[1])) < 0.2 && e[1] < e[0] * 0.5 && e[1] > e[0] * 0.2,
               "four channels W Y Z X: decorrelated (r = %.3f), X Y Z at %.1f dB of W (a diffuse field, SN3D)", c01 / std::sqrt (e[0] * e[1]), 10 * std::log10 (e[1] / e[0]));
    }
    // CPU: 4 s responses, stereo and four channels
    for (int ch : { 2, 4 })
    {
        cv.channels.store (ch); cv.lengthSec.store (4.0f); cv.regenerate(); run (2.0, ch);
        const auto t0 = std::chrono::steady_clock::now();
        std::vector<float> z (n, 0.01f);
        for (int b = 0; b < 200; ++b) cv.process (z.data(), outs, ch, n);
        const double cpu = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count() / (200.0 * n / sr);
        CHECK (cpu < 0.5, "%d channels, 4 s response: %.1f%% of real time", ch, cpu * 100);
    }
    cv.stop();
    std::printf (fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails;
}
