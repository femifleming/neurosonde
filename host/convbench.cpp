// NeuroConv alone: retired instructions of each 512-sample block (Apple silicon), the FFTs and multiply-adds apart
#include "../jni/mods/NeuroConv.h"
#include <algorithm>
#include <cstdio>
#include <vector>
using namespace tf;
extern "C" int thread_selfcounts(int type, void* buf, size_t nbytes);
static double kInstr() { uint64_t c[2] = {}; thread_selfcounts(1, c, sizeof c); return (double)c[0] / 1000.0; }
int main()
{
    NeuroConv& c = *new NeuroConv();
    c.init();
    std::vector<float> env(NeuroConv::K, -10.0f);
    c.write(env.data(), 1.2f, 0.5f, NeuroConv::P);
    Rng r(1);
    float in[512], l[512], rr[512];
    std::vector<double> t;
    for (int b = 0; b < 400; ++b)
    {
        for (float& v : in) v = r.bi() * 0.1f;
        const double i0 = kInstr();
        c.process(in, l, rr, 512);
        t.push_back(kInstr() - i0);
    }
    std::printf("blocks (k instr): ");
    for (int b = 380; b < 390; ++b) std::printf("%.0f ", t[b]);
    float a[NeuroConv::N + 2], o[NeuroConv::N];
    for (float& v : a) v = r.bi();
    double i0 = kInstr();
    for (int k = 0; k < 100; ++k) c.fft.inverse(a, o);
    const double fftK = (kInstr() - i0) / 100;
    i0 = kInstr();
    for (int k = 0; k < 100; ++k) c.accumulate(c.H[0], c.acc, 3, 1, 2, true);
    const double macK = (kInstr() - i0) / 100;
    std::printf("\none 2048 inverse real FFT %.1f k, one partition both sides %.1f k\n", fftK, macK);
    return 0;
}
