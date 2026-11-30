// First-block cost: an app switched on must not spend more on its first blocks than on any other (lazy
// table building, first-touch page faults, buffer clears...). For each app: power on, time the first 20 blocks,
// play a note, time the next 20, then 300 ordinary blocks for the median; then power off/on again (reset())
// and repeat. Thread CPU time. PASS when every first block <= 2x the median (+20 us of timer noise).
//   host/out/firstblock [id ...]
#include "../jni/core/Engine.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <vector>
using namespace tf;

static double cpuUs()
{
    timespec t;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return t.tv_sec * 1e6 + t.tv_nsec / 1e3;
}
static void ev(Engine& e, int mod, int type, int a, float x)
{ Event v {}; v.module = (int16_t)mod; v.type = (int16_t)type; v.a = a; v.x = x; v.y = 0.8f; v.z = 0.5f; e.post(v); }

int main(int argc, char** argv)
{
    std::vector<int> ids;
    for (int i = 1; i < argc; ++i) ids.push_back(std::atoi(argv[i]));
    if (ids.empty()) ids = { M_PARTIALS, M_TANTRI, M_ONEIRO, M_OBLIQ };
    Engine& e = Engine::get();
    e.start(512);
    e.mprm[MP_THREADS].store(1);
    for (int k = 1; k < M_COUNT; ++k) e.setPower(k, false);
    float buf[1024];
    int fails = 0;
    auto block = [&]() { const double t0 = cpuUs(); e.renderOffline(buf, 512); return cpuUs() - t0; };
    for (int id : ids)
    {
        Module* m = e.module(id);
        if (!m) { printf("[%2d] not built\n", id); continue; }
        for (int round = 0; round < 2; ++round)
        {
            for (int i = 0; i < 10; ++i) block();          // engine warm, app off
            const double floorUs = block();
            e.setPower(id, true);
            double firstOn = 0, firstNote = 0;
            for (int i = 0; i < 20; ++i) firstOn = std::max(firstOn, block());
            ev(e, id, EV_NOTE_ON, 77, 60);
            for (int i = 0; i < 20; ++i) firstNote = std::max(firstNote, block());
            ev(e, id, EV_NOTE_OFF, 77, 0);
            std::vector<double> t;
            for (int i = 0; i < 300; ++i)
            {
                if (i % 25 == 0) ev(e, id, EV_NOTE_ON, 100 + i, 48 + (i / 25) % 24);
                if (i % 25 == 12) ev(e, id, EV_NOTE_OFF, 100 + i - 12, 0);
                t.push_back(block());
            }
            std::sort(t.begin(), t.end());
            const double med = t[t.size() / 2];
            const double lim = 2.0 * med + 20.0;
            const bool ok = firstOn <= lim && firstNote <= lim;
            if (!ok) ++fails;
            printf("[%2d] %-12s %s  first-on max %6.0f us  first-note max %6.0f us  median %5.0f us  (floor %3.0f)  %s\n", id, m->name(),
                   round == 0 ? "cold" : "again", firstOn, firstNote, med, floorUs, ok ? "PASS" : "FAIL");
            ev(e, id, EV_ALL_OFF, 0, 0);
            e.setPower(id, false);
        }
    }
    return fails ? 1 : 0;
}
