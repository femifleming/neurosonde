// quick per-module debug: note on/off levels, voice count, timing.  host/out/dbg_mod <id>
#include "../jni/core/Engine.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
using namespace tf;
int main(int argc, char** argv)
{
    const int id = argc > 1 ? std::atoi(argv[1]) : 1;
    Engine& e = Engine::get();
    e.start(512);
    e.setPower(id, true);
    Module* m = e.module(id);
    for (int a = 2; a + 1 < argc; a += 2) m->prm[std::atoi(argv[a])].store((float)std::atof(argv[a + 1]));
    float buf[1024];
    auto run = [&](int blocks) {
        double s = 0;
        for (int b = 0; b < blocks; ++b) { e.renderOffline(buf, 512); for (int i = 0; i < 1024; ++i) s += buf[i] * buf[i]; }
        return std::sqrt(s / (blocks * 1024.0));
    };
    Event v {};
    v.module = (int16_t)id; v.type = EV_NOTE_ON; v.a = 5; v.x = 60; v.y = 0.8f; v.z = 0.5f;
    e.post(v);
    printf("on   %.4f  voices %.0f\n", run(40), m->st[1].load());
    v.type = EV_NOTE_OFF;
    e.post(v);
    printf("off  %.4f\n", run(40));
    printf("off2 %.4f  voices %.0f\n", run(200), m->st[1].load());
    // 6-note chord timing
    for (int k = 0; k < 6; ++k) { v.type = EV_NOTE_ON; v.a = 100 + k; v.x = 48.0f + k * 4; e.post(v); }
    auto t0 = std::chrono::steady_clock::now();
    double r = run(200);
    auto us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
    printf("chord rms %.4f  %.1f us/blk  voices %.0f\n", r, us / 200.0, m->st[1].load());
    return 0;
}
