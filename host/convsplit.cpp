// NeuroConv (partitions summed half at mid-partition, half at its end): an impulse anywhere gives the same tail,
// shifted (time invariance across both split points and odd block sizes), latency B, a sensible energy.
#include "../jni/mods/NeuroConv.h"
#include <cstdio>
#include <vector>
using namespace tf;

static std::vector<float> run(int impulseAt, int total, int blockN)
{
    NeuroConv& c = *new NeuroConv(); // big: not on the stack (a test: never freed)

    c.init();
    std::vector<float> env(NeuroConv::K);
    for (int k = 0; k < NeuroConv::K; ++k) env[k] = -0.01f * k;
    c.write(env.data(), 1.2f, 0.5f, NeuroConv::P);
    // let the IR swap in on silence
    std::vector<float> z(blockN, 0.0f), l(blockN), r(blockN), out;
    for (int b = 0; b < 3 * NeuroConv::B / blockN + 2; ++b) c.process(z.data(), l.data(), r.data(), blockN);
    int t = 0;
    while (t < total)
    {
        std::vector<float> in(blockN, 0.0f);
        if (impulseAt >= t && impulseAt < t + blockN) in[impulseAt - t] = 1.0f;
        c.process(in.data(), l.data(), r.data(), blockN);
        for (int i = 0; i < blockN; ++i) out.push_back(l[i]);
        t += blockN;
    }
    return out;
}

int main()
{
    // the IR is random-phase, and each NeuroConv draws the same one (same seed): compare the two responses
    const int total = 44100;
    auto a = run(1000, total, 512), b = run(1333, total, 333);
    double e = 0, err = 0; int first = -1;
    for (int i = 0; i + 333 < total && i < (int)a.size(); ++i)
    {
        e += (double)a[i] * a[i];
        if (first < 0 && std::fabs(a[i]) > 1e-6f) first = i;
        if (i + 333 < (int)b.size()) err = std::max(err, (double)std::fabs(a[i] - b[i + 333]));
    }
    std::printf("latency %d samples (impulse at 1000, B %d), energy %.3f, max |a - b shifted| %.2e\n", first - 1000, NeuroConv::B, e, err);
    const bool ok = first - 1000 == NeuroConv::B && e > 0.01 && e < 10 && err < 1e-4;
    std::printf("%s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
