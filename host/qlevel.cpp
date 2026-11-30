// Loudness under load shedding: one app alone (Quell + glue off), reset, one note + one touch, 2 s at a fixed
// quality; peak and RMS at q 1 / 0.75 / 0.5 (and q 1 again, to see what is order, not quality).
// PASS when the RMS at 0.75 and 0.5 stays within +-1.5 dB of q 1.    qlevel <id> [name=value ...]
#include "../jni/core/Engine.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
using namespace tf;
static void ev(Engine& e, int mod, int type, int a, int b, int c, float x, float y, float z = 0.5f)
{ Event v {}; v.module = (int16_t)mod; v.type = (int16_t)type; v.a = a; v.b = b; v.c = c; v.x = x; v.y = y; v.z = z; e.post(v); }
int main(int argc, char** argv)
{
    const int id = argc > 1 ? std::atoi(argv[1]) : M_NEURO;
    int secs = 2; // --secs=N: longer windows for engines with random strikes
    Engine& e = Engine::get();
    e.start(512);
    e.mprm[MP_THREADS].store(1);
    e.mprm[MP_GUARD].store(1.0f);   // (on: quality is what we set, not forced to 1)
    e.mprm[MP_QUELL_ON].store(0.0f);
    e.mprm[MP_GLUE_ON].store(0.0f);
    Module* m = e.module(id);
    int np = 0; const ParamSpec* ps = m->specs(np);
    for (int a = 2; a < argc; ++a)
    {
        if (!std::strncmp(argv[a], "--secs=", 7)) { secs = std::max(1, std::atoi(argv[a] + 7)); continue; }
        const char* eq = std::strchr(argv[a], '=');
        if (!eq) continue;
        const std::string name(argv[a], eq - argv[a]);
        for (int i = 0; i < np; ++i) if (ps[i].name && name == ps[i].name) m->prm[i].store((float)std::atof(eq + 1));
    }
    // pass 0 (q 1) warms up and is not counted; then q 1, 0.75, 0.5, and q 1 again
    const float qs[5] = { 1.0f, 1.0f, 0.75f, 0.5f, 1.0f };
    double rms[5] = {}, peak[5] = {};
    float buf[1024];
    for (int k = 0; k < 5; ++k)
    {
        for (int j = 1; j < M_COUNT; ++j) e.setPower(j, false);
        for (int b = 0; b < 10; ++b) { e.quality.store(qs[k]); e.renderOffline(buf, 512); } // switched off: reset()
        e.setPower(id, true);
        for (int b = 0; b < 40; ++b) { e.quality.store(qs[k]); e.renderOffline(buf, 512); } // the app settles to it
        ev(e, id, EV_NOTE_ON, 1, 0, 0, 60, 0.8f);
        ev(e, id, EV_TOUCH, 0, 0, 0, 0.5f, 0.5f, 0.7f);
        double s = 0, pk = 0; long cnt = 0;
        for (int b = 0; b < 44100 * secs / 512; ++b)
        {
            e.quality.store(qs[k]);
            e.renderOffline(buf, 512);
            for (int i = 0; i < 1024; ++i) { pk = std::max(pk, (double)std::fabs(buf[i])); s += (double)buf[i] * buf[i]; ++cnt; }
        }
        ev(e, id, EV_NOTE_OFF, 1, 0, 0, 0, 0);
        ev(e, id, EV_TOUCH, 0, 2, 0, 0.5f, 0.5f, 0);
        rms[k] = std::sqrt(s / cnt); peak[k] = pk;
    }
    bool ok = true;
    std::printf("[%d] ", id);
    for (int k = 1; k < 5; ++k)
    {
        const double d = 20 * std::log10(std::max(1e-9, rms[k]) / std::max(1e-9, rms[1]));
        if (k < 4 && std::fabs(d) > 1.5) ok = false;
        std::printf("q%.2f peak %.3f rms %.4f (%+.1f dB)   ", qs[k], peak[k], rms[k], d);
    }
    std::printf("(warm-up q1 rms %.4f)  %s\n", rms[0], ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
