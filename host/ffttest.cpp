// the core FFT (per-stage contiguous twiddles) against the old strided version: must be bit-identical
#include "../jni/core/Dsp.h"
#include <cstdio>
#include <cstring>
using namespace tf;
extern "C" int thread_selfcounts(int type, void* buf, size_t nbytes);
struct OldFFT
{
    int n = 0, logn = 0;
    std::vector<float> cs, sn;
    std::vector<int> rev;
    void init(int N)
    {
        n = N; logn = 0;
        while ((1 << logn) < N) ++logn;
        cs.resize(N / 2); sn.resize(N / 2);
        for (int i = 0; i < N / 2; ++i) { cs[i] = std::cos(kTwoPi * i / N); sn[i] = -std::sin(kTwoPi * i / N); }
        rev.resize(N);
        for (int i = 0; i < N; ++i) { int r = 0; for (int b = 0; b < logn; ++b) r |= ((i >> b) & 1) << (logn - 1 - b); rev[i] = r; }
    }
    void run(float* d, bool inverse) const
    {
        for (int i = 0; i < n; ++i) { const int r = rev[i]; if (r > i) { std::swap(d[2 * i], d[2 * r]); std::swap(d[2 * i + 1], d[2 * r + 1]); } }
        for (int size = 2; size <= n; size <<= 1)
        {
            const int half = size >> 1, step = n / size;
            for (int st = 0; st < n; st += size)
                for (int k = 0; k < half; ++k)
                {
                    const float wr = cs[k * step], wi = inverse ? -sn[k * step] : sn[k * step];
                    float* a = d + 2 * (st + k);
                    float* b = d + 2 * (st + k + half);
                    const float tr = b[0] * wr - b[1] * wi, ti = b[0] * wi + b[1] * wr;
                    b[0] = a[0] - tr; b[1] = a[1] - ti;
                    a[0] += tr; a[1] += ti;
                }
        }
    }
};
int main()
{
    Rng r(3);
    long diffs = 0, total = 0;
    for (int N = 2; N <= 8192; N <<= 1)
        for (int inv = 0; inv < 2; ++inv)
            for (int trial = 0; trial < 20; ++trial)
            {
                OldFFT a; FFT b; a.init(N); b.init(N);
                std::vector<float> x(2 * N), y;
                for (auto& v : x) v = r.bi() * (trial % 3 == 0 ? 1000.0f : 1.0f);
                y = x;
                a.run(x.data(), inv); b.run(y.data(), inv);
                for (int i = 0; i < 2 * N; ++i) { ++total; if (std::memcmp(&x[i], &y[i], 4)) ++diffs; }
            }
    // cost: retired instructions of one 1024-point complex transform, old and new
    {
        OldFFT a; FFT b; a.init(1024); b.init(1024);
        std::vector<float> x(2048);
        for (auto& v : x) v = r.bi();
        uint64_t c0[2], c1[2];
        thread_selfcounts(1, c0, sizeof c0); for (int k = 0; k < 200; ++k) a.run(x.data(), k & 1); thread_selfcounts(1, c1, sizeof c1);
        const double oldK = (c1[0] - c0[0]) / 200.0 / 1000.0;
        thread_selfcounts(1, c0, sizeof c0); for (int k = 0; k < 200; ++k) b.run(x.data(), k & 1); thread_selfcounts(1, c1, sizeof c1);
        std::printf("1024-point complex FFT: old %.1f k instructions, new %.1f k\n", oldK, (c1[0] - c0[0]) / 200.0 / 1000.0);
    }
    std::printf("%ld of %ld values differ: %s\n", diffs, total, diffs ? "FAIL" : "PASS");
    return diffs ? 1 : 0;
}
