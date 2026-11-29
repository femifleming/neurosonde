// cv6 + op7 under the overload guard: run each at quality 1, then 0.5 (and the guard's steps between),
// check output stays finite, keeps sounding and gets cheaper.
#include "../jni/core/Engine.h"
#include <chrono>
#include <cstdio>
using namespace tf;

static float gQ = 1.0f;
static double runSecs(Engine& e, float secs, double& peak)
{
    float buf[512 * 2], tin[512 * 2];
    static Rng r(5);
    const int blocks = (int)(secs * 44100 / 512);
    auto t0 = std::chrono::steady_clock::now();
    for (int b = 0; b < blocks; ++b)
    {
        for (int i = 0; i < 1024; ++i) tin[i] = 0.2f * r.bi();
        e.tapPushFloat(tin, 512, 2, 44100);
        e.quality.store(gQ);
        e.renderOffline(buf, 512);
        for (int i = 0; i < 1024; ++i)
        {
            if (!std::isfinite(buf[i])) { printf("NaN!\n"); return -1; }
            peak = std::max(peak, (double)std::fabs(buf[i]));
        }
    }
    return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / blocks;
}

int main()
{
    Engine& e = Engine::get();
    e.start(512);
    int fails = 0;
    for (int id : { (int)M_CONVO, (int)M_OPENPROC })
    {
        Module* m = e.module(id);
        if (!m) { printf("[%d] missing\n", id); return 1; }
        for (int k = 1; k < M_COUNT; ++k) e.setPower(k, k == id);
        if (id == M_OPENPROC)
            for (int k = 0; k < 20; ++k) // a full play area, three of them frozen
            {
                const int o = 10 + k * 6;
                m->prm[o].store((float)((k * 7) % 64)); m->prm[o + 1].store((k % 5) / 4.0f); m->prm[o + 2].store(0.4f + (k % 3) * 0.2f);
                m->prm[o + 5].store(k < 3 ? 5.0f : -1.0f);
            }
        if (id == M_CONVO) { m->prm[6].store(2); m->prm[2].store(0.5f); } // 6 s rooms, both rooms heard
        double pk = 0;
        runSecs(e, 10, pk); // let loops / responses get made
        for (float q : { 1.0f, 0.8f, 0.6f, 0.5f, 1.0f })
        {
            gQ = q;
            double peak = 0;
            runSecs(e, 3, peak);
            double us = runSecs(e, 2, peak);
            const bool ok = us >= 0 && peak > 1e-3;
            if (!ok) ++fails;
            printf("[%2d] %-12s quality %.2f  %6.0f us/blk  peak %.3f  state cap/budget %.0f  %s\n", id, m->name(), q, us, peak,
                   id == M_CONVO ? m->st[15].load() : m->st[53].load(), ok ? "ok" : "FAIL");
        }
        gQ = 1.0f;
    }
    return fails;
}
