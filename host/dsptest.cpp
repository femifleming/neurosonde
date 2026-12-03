// core DSP checks: real FFT round trip, master chain (limiter, soft clip, NaN guard), limiter ceiling
#include "../jni/core/Master.h"
#include <cstdio>
using namespace tf;
int main()
{
    int fails = 0;
    RealFFT f; f.init(1024);
    std::vector<float> x(1024), X(1026), y(1024);
    Rng r(3);
    for (auto& v : x) v = r.bi();
    f.forward(x.data(), X.data());
    f.inverse(X.data(), y.data());
    double err = 0; for (int i = 0; i < 1024; ++i) err = std::max(err, (double)std::fabs(x[i] - y[i]));
    printf("rfft roundtrip err %.2e %s\n", err, err < 1e-4 ? "ok" : "FAIL"); fails += err >= 1e-4;
    // DC/nyquist and a bin check: sine at bin 10
    for (int i = 0; i < 1024; ++i) x[i] = std::cos(kTwoPi * 10 * i / 1024.0f);
    f.forward(x.data(), X.data());
    printf("bin10 re %.1f (expect 512)\n", X[20]); fails += std::fabs(X[20] - 512) > 1;
    std::vector<float> L(44100), R(44100);
    // the master chain (neurosonde's limiter, soft and clean): never above the ceiling, NaN silenced
    for (int soft = 0; soft < 2; ++soft)
    {
        MasterChain mc; mc.init(); mc.lim.ceiling = -1;
        for (int i = 0; i < 44100; ++i) L[i] = R[i] = 4.0f * std::sin(kTwoPi * 220 * i / 44100.0f);
        L[5000] = NAN; R[7000] = INFINITY;
        for (int i = 0; i < 44100; i += 256) mc.process(&L[i], &R[i], std::min(256, 44100 - i), 6.0f, soft, 0.3f, true, true);
        double mp = 0; bool fin = true;
        for (int i = 0; i < 44100; ++i) { fin &= std::isfinite(L[i]) && std::isfinite(R[i]); mp = std::max(mp, (double)std::max(std::fabs(L[i]), std::fabs(R[i]))); }
        const bool ok = fin && mp <= dbToGain(-1) + 1e-6;
        printf("master chain (%s) peak %.4f finite %d %s\n", soft ? "soft" : "clean", mp, fin, ok ? "ok" : "FAIL"); fails += !ok;
    }
    Limiter lim; lim.ceiling = -1;
    for (int i = 0; i < 44100; ++i) L[i] = R[i] = 3.0f * std::sin(kTwoPi * 100 * i / 44100.0f);
    for (int i = 0; i < 44100; i += 256) lim.process(&L[i], &R[i], 256 < 44100 - i ? 256 : 44100 - i);
    double pk = 0; for (float v : L) pk = std::max(pk, (double)std::fabs(v));
    printf("limiter peak %.3f (ceiling %.3f) %s\n", pk, dbToGain(-1), pk <= dbToGain(-1) + 1e-6 ? "ok" : "FAIL"); fails += pk > dbToGain(-1) + 1e-6;
    return fails;
}
