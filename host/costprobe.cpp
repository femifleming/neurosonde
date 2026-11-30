// What one app costs at its defaults, measured so it holds while the machine is busy: every 512-frame block's
// retired instructions (Apple silicon, this thread only) and thread CPU time.
//   1. 20 blocks right after setPower(true) (the Tap playing, nothing touched)
//   2. 20 blocks after the first note + touch
//   3. spiketest's 20 s performance (notes, touches, the Tap) -> the median; --moves adds its random parameter moves
//   4. the block that switches it off (reset() runs on the audio thread)
// usage: costprobe <id> [--moves] [--secs=N] [name=value ...]
#include "../jni/core/Engine.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <time.h>
#include <vector>
using namespace tf;

static double cpuUs() { timespec t; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t); return t.tv_sec * 1e6 + t.tv_nsec / 1e3; }
extern "C" int thread_selfcounts(int type, void* buf, size_t nbytes);
static double kInstr() { uint64_t c[2] = {}; thread_selfcounts(1, c, sizeof c); return (double)c[0] / 1000.0; }

static void ev(Engine& e, int mod, int type, int a, int b, int c, float x, float y, float z = 0.5f)
{ Event v {}; v.module = (int16_t)mod; v.type = (int16_t)type; v.a = a; v.b = b; v.c = c; v.x = x; v.y = y; v.z = z; e.post(v); }

struct Cost { double ki, us; long faults; };
#include <sys/resource.h>
// page faults of the whole process (the audio work is single-threaded here; the brain threads add a little noise)
static long faultsNow() { rusage u; getrusage(RUSAGE_SELF, &u); return u.ru_minflt + u.ru_majflt; }

int main(int argc, char** argv)
{
    if (argc < 2) { std::printf("usage: costprobe <id> [--moves] [--secs=N] [name=value ...]\n"); return 1; }
    const int id = std::atoi(argv[1]);
    Engine& e = Engine::get();
    e.start(512);
    e.mprm[MP_THREADS].store(1);
    Module* m = e.module(id);
    for (int k = 1; k < M_COUNT; ++k) e.setPower(k, false);
    int np = 0; const ParamSpec* ps = m->specs(np);
    bool moves = false;
    int secs = 20;
    float fixedQ = -1; // --q=X: hold the load-shedding quality at X (the guard on, set every block)
    for (int a = 2; a < argc; ++a)
    {
        if (!std::strcmp(argv[a], "--moves")) { moves = true; continue; }
        if (!std::strncmp(argv[a], "--secs=", 7)) { secs = std::atoi(argv[a] + 7); continue; }
        if (!std::strncmp(argv[a], "--q=", 4)) { fixedQ = (float)std::atof(argv[a] + 4); e.mprm[MP_GUARD].store(1.0f); continue; }
        const char* eq = std::strchr(argv[a], '=');
        if (!eq) continue;
        const std::string name(argv[a], eq - argv[a]);
        bool found = false;
        for (int i = 0; i < np; ++i) if (ps[i].name && name == ps[i].name) { m->prm[i].store((float)std::atof(eq + 1)); found = true; }
        if (!found) std::printf("no param %s\n", name.c_str());
    }
    float buf[1024], tin[1024];
    Rng r(id);
    long blk = 0;
    auto feed = [&] {
        for (int i = 0; i < 512; ++i) { float v = 0.2f * std::sin(blk * 512 + i) * (r.uni() < 0.5f ? 1 : 0.3f); tin[2 * i] = tin[2 * i + 1] = v + 0.05f * r.bi(); }
        e.tapPushFloat(tin, 512, 2, 44100);
        ++blk;
    };
    auto block = [&]() -> Cost { feed(); if (fixedQ > 0) e.quality.store(fixedQ); const long f0 = faultsNow(); const double i0 = kInstr(), t0 = cpuUs(); e.renderOffline(buf, 512); const double ki = kInstr() - i0, us = cpuUs() - t0; return { ki, us, faultsNow() - f0 }; };
    // the engine alone (master chain), warmed up
    std::vector<Cost> idle;
    for (int b = 0; b < 60; ++b) idle.push_back(block());
    // 1. switched on
    e.setPower(id, true);
    std::vector<Cost> on;
    for (int b = 0; b < 20; ++b) on.push_back(block());
    // 2. the first note + touch
    ev(e, id, EV_NOTE_ON, 1, 0, 0, 60, 0.8f); ev(e, id, EV_TOUCH, 0, 0, 0, 0.5f, 0.5f, 0.7f);
    std::vector<Cost> touched;
    for (int b = 0; b < 20; ++b) touched.push_back(block());
    ev(e, id, EV_NOTE_OFF, 1, 0, 0, 0, 0); ev(e, id, EV_TOUCH, 0, 2, 0, 0.5f, 0.5f, 0);
    // 3. the performance
    std::vector<Cost> perf;
    for (int b = 0; b < 44100 * secs / 512; ++b)
    {
        if (b % 25 == 0) { ev(e, id, EV_NOTE_ON, b, 0, 0, 48 + (b / 25) % 24, 0.8f); ev(e, id, EV_TOUCH, 0, 0, (b / 25) % 5, r.uni(), r.uni(), 0.7f); }
        if (b % 25 == 12) { ev(e, id, EV_NOTE_OFF, b - 12, 0, 0, 0, 0); ev(e, id, EV_TOUCH, 0, 2, ((b - 12) / 25) % 5, 0.5f, 0.5f, 0); }
        if (b % 5 == 0) ev(e, id, EV_TOUCH, 0, 1, ((b) / 25) % 5, r.uni(), r.uni(), 0.6f);
        if (moves && b % 40 == 0 && np > 0) { int pi = (int)(r.uni() * np) % np; if (ps[pi].curve == LIN || ps[pi].curve == EXP) m->prm[pi].store(ps[pi].min + r.uni() * (ps[pi].max - ps[pi].min) * 0.6f + (ps[pi].max - ps[pi].min) * 0.2f); }
        perf.push_back(block());
    }
    // 4. switched off
    e.setPower(id, false);
    const Cost off = block();

    auto med = [](std::vector<Cost> v, bool us) { std::vector<double> x; for (auto& c : v) x.push_back(us ? c.us : c.ki); std::sort(x.begin(), x.end()); return x[x.size() / 2]; };
    auto worst = [](const std::vector<Cost>& v, bool us) { double w = 0; for (auto& c : v) w = std::max(w, us ? c.us : c.ki); return w; };
    auto pct = [](std::vector<Cost> v, double q) { std::vector<double> x; for (auto& c : v) x.push_back(c.us); std::sort(x.begin(), x.end()); return x[(size_t)(x.size() * q)]; };
    const double mi = med(perf, false), mu = med(perf, true);
    std::printf("[%2d] median %4.0f us (p90 %4.0f) %6.0f k instr | engine alone %3.0f us %5.0f k | first 20 after on: worst x%.2f | after first touch: worst x%.2f | switch-off block x%.2f\n",
                id, mu, pct(perf, 0.9), mi, med(idle, true), med(idle, false), worst(on, false) / mi, worst(touched, false) / mi, off.ki / mi);
    // page faults: memory first touched on the audio thread (each costs far more on the tablet than here)
    auto faults = [](const std::vector<Cost>& v) { long s = 0; for (auto& c : v) s += c.faults; return s; };
    long perfMax = 0; for (auto& c : perf) perfMax = std::max(perfMax, c.faults);
    std::printf("     page faults: first 20 blocks after on %ld (first block %ld), after first touch %ld, performance worst block %ld\n",
                faults(on), on.empty() ? 0L : on[0].faults, faults(touched), perfMax);
    return 0;
}
