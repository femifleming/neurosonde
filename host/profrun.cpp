// profiling driver: renders one module for N seconds with the spiketest note pattern (no param moves), so
// `sample <pid>` / Instruments can see where the time goes.   host/out/profrun <id> <seconds>
#include "../jni/core/Engine.h"
#include <cstdio>
#include <cstdlib>
using namespace tf;
static void ev(Engine& e, int mod, int type, int a, float x, float y)
{ Event v {}; v.module = (int16_t)mod; v.type = (int16_t)type; v.a = a; v.x = x; v.y = y; v.z = 0.5f; e.post(v); }
int main(int argc, char** argv)
{
    const int id = argc > 1 ? std::atoi(argv[1]) : 10, secs = argc > 2 ? std::atoi(argv[2]) : 30;
    Engine& e = Engine::get();
    e.start(512);
    e.mprm[MP_THREADS].store(1);
    for (int k = 1; k < M_COUNT; ++k) e.setPower(k, k == id);
    float buf[1024];
    for (int b = 0; b < 44100 * secs / 512; ++b)
    {
        if (b % 25 == 0) ev(e, id, EV_NOTE_ON, b, 48 + (b / 25) % 24, 0.8f);
        if (b % 25 == 12) ev(e, id, EV_NOTE_OFF, b - 12, 0, 0);
        e.renderOffline(buf, 512);
    }
    return 0;
}
