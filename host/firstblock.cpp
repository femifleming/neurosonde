// First-block cost after switching an app on, and after its first touch: lazy work on the audio thread shows up as
// a block costing many times the median (a dropout on the tablet). PASS when each of the first 20 blocks after
// setPower(true) and after the first touch costs <= 2x the median.  usage: firstblock [id]
#include "../jni/core/Engine.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <vector>
using namespace tf;

static double timeBlock(Engine& e, float* buf, float* tin, Rng& r)
{
    for (int i = 0; i < 512; ++i) { float v = 0.2f * r.bi(); tin[2 * i] = tin[2 * i + 1] = v; }
    e.tapPushFloat(tin, 512, 2, 44100);
    const auto t0 = std::chrono::steady_clock::now();
    e.renderOffline(buf, 512);
    return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
}

int main(int argc, char** argv)
{
    const int id = argc > 1 ? std::atoi(argv[1]) : M_GAME;
    Engine& e = Engine::get();
    e.start(512);
    e.mprm[MP_THREADS].store(1);
    for (int k = 1; k < M_COUNT; ++k) e.setPower(k, false);
    float buf[1024], tin[1024];
    Rng r(9);
    for (int b = 0; b < 50; ++b) timeBlock(e, buf, tin, r);          // the engine alone, warm
    e.setPower(id, true);
    std::vector<double> first;
    for (int b = 0; b < 20; ++b) first.push_back(timeBlock(e, buf, tin, r));
    std::vector<double> steady;
    for (int b = 0; b < 300; ++b) steady.push_back(timeBlock(e, buf, tin, r));
    // the first touch: a finger, a note, the shop's pumps and burst (commands 1, 3, 7)
    Event v {};
    v.module = (int16_t)id;
    v.type = EV_TOUCH; v.a = 0; v.b = 0; v.c = 0; v.x = 0.5f; v.y = 0.5f; v.z = 0.7f; e.post(v);
    v.type = EV_NOTE_ON; v.a = 1; v.x = 60; v.y = 0.8f; e.post(v);
    v.type = EV_CMD; v.a = 1; e.post(v);
    v.type = EV_CMD; v.a = 3; e.post(v);
    v.type = EV_CMD; v.a = 7; v.x = 0; v.y = 1; v.z = 1.6f; e.post(v);
    std::vector<double> touch;
    for (int b = 0; b < 20; ++b) touch.push_back(timeBlock(e, buf, tin, r));
    std::vector<double> s = steady;
    std::sort(s.begin(), s.end());
    const double med = s[s.size() / 2];
    const double f1 = *std::max_element(first.begin(), first.end()), t1 = *std::max_element(touch.begin(), touch.end());
    const bool ok = f1 <= 2.0 * med && t1 <= 2.0 * med;
    printf("[%2d] %-14s median %6.0f us  first 20 after power-on: worst %6.0f (x%.1f, block 1: %.0f)  first 20 after touch: worst %6.0f (x%.1f)  %s\n",
           id, e.module(id) ? e.module(id)->name() : "?", med, f1, f1 / med, first[0], t1, t1 / med, ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
