// The engine's own floor: median us per 512-frame block with no app powered (master chain + tap), same
// conditions as spiketest. Subtract it from a spiketest median to get what an app itself costs.
#include "../jni/core/Engine.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <vector>
#include <ctime>
using namespace tf;
int main()
{
    Engine& e = Engine::get();
    e.start(512);
    e.mprm[MP_THREADS].store(1);
    for (int k = 1; k < M_COUNT; ++k) e.setPower(k, false);
    float buf[1024], tin[1024];
    Rng r(1);
    std::vector<double> t;
    for (int b = 0; b < 44100 * 10 / 512; ++b)
    {
        for (int i = 0; i < 512; ++i) { float v = 0.2f * std::sin(b * 512 + i); tin[2 * i] = tin[2 * i + 1] = v + 0.05f * r.bi(); }
        e.tapPushFloat(tin, 512, 2, 44100);
        timespec a0; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &a0);
        e.renderOffline(buf, 512);
        timespec a1; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &a1); t.push_back((a1.tv_sec - a0.tv_sec) * 1e6 + (a1.tv_nsec - a0.tv_nsec) / 1e3);
    }
    std::sort(t.begin(), t.end());
    printf("engine floor: median %.0f us  p99 %.0f  worst %.0f\n", t[t.size() / 2], t[t.size() * 99 / 100], t.back());
    return 0;
}
