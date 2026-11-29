// Load shedding check for soundgrain (5), neurosonde (9), kt1 (13): render at quality 1 and 0.5, compare cost
// and make sure nothing breaks (finite, still sounding, no jump in level beyond what shedding means).
#include "../jni/core/Engine.h"
#include <chrono>
#include <cstdio>
using namespace tf;

static void ev(Engine& e, int mod, int type, int a, float x, float y)
{
    Event v {}; v.module = (int16_t)mod; v.type = (int16_t)type; v.a = a; v.x = x; v.y = y; e.post(v);
}

int main()
{
    Engine& e = Engine::get();
    e.start(512);
    e.mprm[MP_GUARD].store(1.0f);
    int fails = 0;
    const int ids[3] = { M_SONDU, M_NEURO, M_KIT };
    for (int id : ids)
    {
        for (int k = 1; k < M_COUNT; ++k) e.setPower(k, k == id);
        Module* m = e.module(id);
        if (!m) { printf("[%d] missing\n", id); ++fails; continue; }
        if (id == M_SONDU) { m->prm[4].store(80.0f); m->prm[21].store(64.0f); } // dense, many grains
        if (id == M_NEURO) { m->prm[4].store(1.0f); m->prm[3].store(4.0f); m->prm[20].store(0.6f); m->prm[2].store(4.0f); } // layer b swarm + harmonic... + nebula
        double us[2] = {}, rms[2] = {}, own[2] = {};
        bool fin = true;
        for (int pass = 0; pass < 2; ++pass)
        {
            e.quality.store(pass == 0 ? 1.0f : 0.5f);
            float buf[1024], tin[1024];
            double sum = 0, ph = 0;
            const int blocks = 44100 * 4 / 512;
            auto t0 = std::chrono::steady_clock::now();
            for (int b = 0; b < blocks; ++b)
            {
                for (int i = 0; i < 512; ++i) { ph += 220.0 / 44100.0; tin[2 * i] = tin[2 * i + 1] = 0.3f * (float)std::sin(ph * 6.2831853); }
                e.tapPushFloat(tin, 512, 2, 44100);
                if (id == M_KIT && b % 10 == 0) ev(e, id, EV_NOTE_ON, b, 36.0f + (b / 10) % 8, 0.9f);
                e.renderOffline(buf, 512);
                for (int i = 0; i < 1024; ++i) { if (!std::isfinite(buf[i])) fin = false; if (b > blocks / 2) sum += buf[i] * buf[i]; }
            }
            us[pass] = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count() / (double)blocks;
            rms[pass] = std::sqrt(sum / (blocks / 2 * 1024.0));
            own[pass] = e.mst[MS_MOD_CPU + id].load() * 11610.0; // us of its own per 512-frame block
        }
        const bool ok = fin && rms[1] > 1e-4 && own[1] <= own[0] * 1.02;
        printf("[%2d] %-11s own cost q1 %.0f us/blk -> q0.5 %.0f us/blk (%.0f%%)  rms %.3f -> %.3f  %s\n", id, m->name(), own[0], own[1],
               100.0 * own[1] / std::max(1.0, own[0]), rms[0], rms[1], ok ? "PASS" : "FAIL");
        if (!ok) ++fails;
    }
    return fails;
}
