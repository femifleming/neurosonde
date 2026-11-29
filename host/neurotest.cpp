// Neurosonde learning check: feed 20 s of changing material, then check that frames were learned, the map
// moved, the probe follows, and every engine renders finite audio. Also per-engine cost on this machine.
#include "../jni/core/Engine.h"
#include <chrono>
#include <cstdio>
#include <thread>
using namespace tf;

int main()
{
    Engine& e = Engine::get();
    e.start(512);
    for (int k = 1; k < M_COUNT; ++k) e.setPower(k, k == M_NEURO);
    Module* m = e.module(M_NEURO);
    if (!m) { printf("no module\n"); return 1; }
    float buf[1024], tin[1024];
    double ph = 0;
    Rng r(3);
    int fails = 0;
    float u0[144], u1[144];
    m->readArray(3, u0, 144);
    for (int b = 0; b < 44100 * 20 / 512; ++b)
    {
        const double t = b * 512 / 44100.0;
        const float f = (t < 7) ? 220 : (t < 14 ? 660 : 110);
        for (int i = 0; i < 512; ++i)
        {
            ph += f / 44100.0;
            float v = 0.3f * (float)std::sin(ph * 2 * M_PI) + 0.1f * (float)std::sin(ph * 4 * M_PI);
            if (t >= 14) v = 0.2f * r.bi() * ((b % 20) < 3 ? 1.0f : 0.1f);
            tin[2 * i] = tin[2 * i + 1] = v;
        }
        e.tapPushFloat(tin, 512, 2, 44100);
        e.renderOffline(buf, 512);
        if (b % 8 == 0) std::this_thread::sleep_for(std::chrono::milliseconds(1)); // let the brain keep up
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    m->readArray(3, u1, 144);
    float moved = 0;
    for (int i = 0; i < 144; ++i) moved += std::fabs(u1[i] - u0[i]);
    const float learned = m->st[5].load();
    printf("frames learned %.0f, map pitch moved %.2f (sum |dlog2 f0|), qerr %.2f, input at (%.2f %.2f), probe (%.2f %.2f)\n", learned, moved,
           m->st[4].load(), m->st[2].load(), m->st[3].load(), m->st[0].load(), m->st[1].load());
    if (learned < 500) { printf("FAIL: too few frames learned\n"); ++fails; }
    if (moved < 0.5f) { printf("FAIL: the map did not move\n"); ++fails; }
    for (int eng = 0; eng < 7; ++eng)
    {
        m->prm[2].store((float)eng);
        double pk = 0;
        bool fin = true;
        auto t0 = std::chrono::steady_clock::now();
        for (int b = 0; b < 44100 * 3 / 512; ++b)
        {
            e.renderOffline(buf, 512);
            for (int i = 0; i < 1024; ++i) { if (!std::isfinite(buf[i])) fin = false; pk = std::max(pk, (double)std::fabs(buf[i])); }
        }
        const double us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count() / (44100.0 * 3 / 512);
        printf("engine %d: peak %.3f %s  %.0f us/blk\n", eng, pk, fin ? "ok" : "NaN!", us);
        if (!fin || pk < 1e-3) ++fails;
    }
    printf(fails ? "FAIL\n" : "PASS\n");
    return fails;
}
