// Which apps make sound on their own (powered on, no touch, no notes, silent Tap)? Reports peak and how much is above 4 kHz.
#include "../jni/core/Engine.h"
#include <cstdio>
using namespace tf;
int main()
{
    Engine& e = Engine::get();
    e.start(512);
    e.mprm[MP_QUELL_ON].store(0); e.mprm[MP_GLUE_ON].store(0);
    for (int id = 1; id < M_COUNT; ++id)
    {
        if (!e.module(id)) continue;
        for (int k = 1; k < M_COUNT; ++k) e.setPower(k, k == id);
        float buf[1024];
        double pk = 0, hi = 0, all = 0; float hpz = 0, prev = 0;
        for (int b = 0; b < 44100 * 4 / 512; ++b)
        {
            e.renderOffline(buf, 512);
            if (b < 44100 / 512) continue; // skip the first second
            for (int i = 0; i < 512; ++i)
            {
                float x = buf[2 * i];
                pk = std::max(pk, (double)std::fabs(x));
                float h = x - prev; prev = x; // crude highpass (rising ~6 dB/oct): emphasises > 4 kHz
                hi += h * h; all += x * x;
            }
        }
        printf("[%2d] %-14s idle peak %.4f  bright %.2f\n", id, e.module(id)->name(), pk, all > 1e-9 ? hi / all : 0.0);
        e.setPower(id, false);
        float tmp[1024]; for (int i = 0; i < 20; ++i) e.renderOffline(tmp, 512);
    }
}
