// core DSP checks: real FFT round trip, Quell identity at depth 0 (latency 1024), limiter ceiling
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
    // quell identity
    QuellLite q; q.init(); q.depth = 0; q.mix = 1;
    std::vector<float> L(44100), R(44100), L0;
    for (int i = 0; i < 44100; ++i) L[i] = R[i] = 0.5f * std::sin(kTwoPi * 440 * i / 44100.0f) + 0.1f * r.bi();
    L0 = L;
    for (int i = 0; i < 44100; i += 256) q.process(&L[i], &R[i], std::min(256, 44100 - i));
    err = 0; for (int i = 4096; i < 44100; ++i) err = std::max(err, (double)std::fabs(L[i] - L0[i - 1024]));
    printf("quell depth0 identity err %.2e %s\n", err, err < 2e-3 ? "ok" : "FAIL"); fails += err >= 2e-3;
    // quell on a resonant signal reduces the peak tone
    QuellLite q2; q2.init(); q2.depth = 8;
    for (int i = 0; i < 44100; ++i) L[i] = R[i] = 0.05f * r.bi() + 0.5f * std::sin(kTwoPi * 2500 * i / 44100.0f);
    for (int i = 0; i < 44100; i += 256) q2.process(&L[i], &R[i], 256 < 44100 - i ? 256 : 44100 - i);
    printf("quell resonance meter %.1f dB (expect > 3)\n", q2.meter); fails += q2.meter < 3;
    Limiter lim; lim.ceiling = -1;
    for (int i = 0; i < 44100; ++i) L[i] = R[i] = 3.0f * std::sin(kTwoPi * 100 * i / 44100.0f);
    for (int i = 0; i < 44100; i += 256) lim.process(&L[i], &R[i], 256 < 44100 - i ? 256 : 44100 - i);
    double pk = 0; for (float v : L) pk = std::max(pk, (double)std::fabs(v));
    printf("limiter peak %.3f (ceiling %.3f) %s\n", pk, dbToGain(-1), pk <= dbToGain(-1) + 1e-6 ? "ok" : "FAIL"); fails += pk > dbToGain(-1) + 1e-6;
    return fails;
}
