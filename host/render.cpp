// render one app's output (spiketest's performance, deterministic) to a raw float file, to compare two builds
// byte for byte: render <id> <out.raw> [seconds] [name=value ...]
#include "../jni/core/Engine.h"
#include <cstdio>
#include <cstring>
#include <string>
using namespace tf;
static void ev(Engine& e, int mod, int type, int a, int b, int c, float x, float y, float z = 0.5f)
{ Event v {}; v.module = (int16_t)mod; v.type = (int16_t)type; v.a = a; v.b = b; v.c = c; v.x = x; v.y = y; v.z = z; e.post(v); }
int main(int argc, char** argv)
{
    if (argc < 3) return 1;
    const int id = std::atoi(argv[1]);
    const int secs = argc > 3 ? std::atoi(argv[3]) : 10;
    Engine& e = Engine::get();
    e.start(512);
    e.mprm[MP_THREADS].store(1);
    Module* m = e.module(id);
    for (int k = 1; k < M_COUNT; ++k) e.setPower(k, k == id);
    int np = 0; const ParamSpec* ps = m->specs(np);
    for (int a = 4; a < argc; ++a)
    {
        const char* eq = std::strchr(argv[a], '=');
        if (!eq) continue;
        const std::string name(argv[a], eq - argv[a]);
        for (int i = 0; i < np; ++i) if (ps[i].name && name == ps[i].name) m->prm[i].store((float)std::atof(eq + 1));
    }
    FILE* f = std::fopen(argv[2], "wb");
    float buf[1024], tin[1024];
    Rng r(id);
    for (int b = 0; b < 44100 * secs / 512; ++b)
    {
        for (int i = 0; i < 512; ++i) { float v = 0.2f * std::sin(b * 512 + i) * (r.uni() < 0.5f ? 1 : 0.3f); tin[2 * i] = tin[2 * i + 1] = v + 0.05f * r.bi(); }
        e.tapPushFloat(tin, 512, 2, 44100);
        if (b % 25 == 0) { ev(e, id, EV_NOTE_ON, b, 0, 0, 48 + (b / 25) % 24, 0.8f); ev(e, id, EV_TOUCH, 0, 0, (b / 25) % 5, r.uni(), r.uni(), 0.7f); }
        if (b % 25 == 12) { ev(e, id, EV_NOTE_OFF, b - 12, 0, 0, 0, 0); ev(e, id, EV_TOUCH, 0, 2, ((b - 12) / 25) % 5, 0.5f, 0.5f, 0); }
        if (b % 5 == 0) ev(e, id, EV_TOUCH, 0, 1, ((b) / 25) % 5, r.uni(), r.uni(), 0.6f);
        e.renderOffline(buf, 512);
        std::fwrite(buf, sizeof(float), 1024, f);
    }
    std::fclose(f);
    return 0;
}
