// Neurosonde robustness + the ear-tone layer (2026-12): NaN / inf / absurd input bursts are silenced and the sound
// comes back; every engine (0..8, ear = 8) renders finite audio after a NaN storm; the ear tones follow the
// input's pitch (tracked) at an interval; the master (neurosonde's limiter) never passes the ceiling.
// host/out/neurorobust
#include "../jni/core/Engine.h"
#include <chrono>
#include <cstdio>
#include <thread>
using namespace tf;

static int pidx(Module* m, const char* name) { int n = 0; const ParamSpec* s = m->specs(n); for (int i = 0; i < n; ++i) if (!std::strcmp(s[i].name, name)) return i; return -1; }

int main()
{
    Engine& e = Engine::get();
    e.start(512);
    for (int k = 1; k < M_COUNT; ++k) e.setPower(k, k == M_NEURO);
    Module* m = e.module(M_NEURO);
    if (!m) { printf("no module\n"); return 1; }
    e.route[M_TAP][M_NEURO].store(1.0f);
    float buf[1024], tin[1024];
    double ph = 0;
    Rng r(5);
    int fails = 0;
    auto feed = [&](float hz, float amp, int blocks, int bad /*0 none 1 nan 2 inf 3 huge*/, double* peak, bool* fin) {
        for (int b = 0; b < blocks; ++b)
        {
            for (int i = 0; i < 512; ++i)
            {
                ph += hz / 44100.0;
                float v = amp * ((float)std::sin(ph * 2 * M_PI) + 0.4f * (float)std::sin(ph * 4 * M_PI) + 0.2f * (float)std::sin(ph * 6 * M_PI)) / 1.6f;
                if (bad == 1 && i % 7 == 0) v = NAN;
                if (bad == 2 && i % 11 == 0) v = (i & 1) ? INFINITY : -INFINITY;
                if (bad == 3 && i % 5 == 0) v = 3e30f;
                tin[2 * i] = tin[2 * i + 1] = v;
            }
            e.tapPushFloat(tin, 512, 2, 44100);
            e.renderOffline(buf, 512);
            for (int i = 0; i < 1024; ++i) { if (!std::isfinite(buf[i])) *fin = false; *peak = std::max(*peak, (double)std::fabs(buf[i])); }
            if (b % 8 == 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    };
    // learn a little first
    { double pk = 0; bool fin = true; feed(220, 0.4f, 44100 * 6 / 512, 0, &pk, &fin); }
    const float ceil = dbToGain(e.mprm[MP_CEILING].load());
    for (int eng = 0; eng <= 8; ++eng)
    {
        m->prm[pidx(m, "enga")].store((float)eng);
        double pk = 0; bool fin = true;
        feed(220, 0.4f, 40, 0, &pk, &fin);
        double pkStorm = 0; bool finStorm = true;
        for (int bad = 1; bad <= 3; ++bad) feed(330, 0.4f, 20, bad, &pkStorm, &finStorm);
        double pkAfter = 0; bool finAfter = true;
        feed(220, 0.4f, 120, 0, &pkAfter, &finAfter);   // ~1.4 s of clean input: it must sound again
        const bool ok = fin && finStorm && finAfter && pkAfter > 1e-3 && pk <= ceil + 1e-4 && pkStorm <= ceil + 1e-4 && pkAfter <= ceil + 1e-4;
        printf("engine %d: before %.3f  storm %.3f  after %.3f  finite %d%d%d  %s\n", eng, pk, pkStorm, pkAfter, fin, finStorm, finAfter, ok ? "ok" : "FAIL");
        fails += !ok;
    }
    printf("recoveries %.0f, bad input samples %.0f\n", m->st[210].load(), m->st[211].load());
    if (m->st[211].load() < 1) { printf("FAIL: bad input not counted\n"); ++fails; }
    // the ear tones track the input's pitch: 1:1 then an octave down
    m->prm[pidx(m, "enga")].store(8.0f);
    m->prm[pidx(m, "ettrack")].store(1.0f);
    for (int iv = 0; iv < 2; ++iv)
    {
        m->prm[pidx(m, "etint")].store((float)iv);
        for (float hz : { 196.0f, 440.0f, 261.6f })
        {
            double pk = 0; bool fin = true;
            feed(hz, 0.4f, 44100 * 1 / 512, 0, &pk, &fin);
            const float tracked = m->st[212].load(), tone = m->st[213].load();
            const float want = hz * (iv == 1 ? 0.5f : 1.0f);
            const bool ok = std::fabs(tracked / hz - 1) < 0.02f && std::fabs(tone / want - 1) < 0.03f && fin;
            printf("ear: input %.1f hz -> tracked %.1f, difference tone %.1f (want %.1f) %s\n", hz, tracked, tone, want, ok ? "ok" : "FAIL");
            fails += !ok;
        }
    }
    printf(fails ? "FAIL\n" : "PASS\n");
    return fails;
}
