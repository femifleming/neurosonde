// Spreekbuis smoke check on the host: the bank fills, the planner speaks, the layers sound.
//   SPREEK_ROOT=<dir with data/> host/out/spreekcheck
#include "../jni/core/Engine.h"
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>
using namespace tf;

static std::string text(Module* m, int which)
{
    float b[256];
    int n = m->readArray(which, b, 256);
    std::string s;
    for (int i = 0; i < n; ++i) { int c = (int)b[i]; if (c < 128) s += (char)c; else s += '?'; }
    return s;
}

int main()
{
    Engine& e = Engine::get();
    e.start(512);
    for (int k = 1; k < M_COUNT; ++k) e.setPower(k, k == M_SPREEK);
    Module* m = e.module(M_SPREEK);
    if (!m) { printf("no module\n"); return 1; }
    float buf[1024];
    auto runSec = [&](double s) {
        for (int b = 0; b < (int)(s * 44100 / 512); ++b) { e.renderOffline(buf, 512); std::this_thread::sleep_for(std::chrono::microseconds(300)); }
    };
    auto set = [&](const char* name, float v) {
        int n = 0; const ParamSpec* ps = m->specs(n);
        for (int i = 0; i < n; ++i) if (std::string(ps[i].name) == name) { m->prm[i].store(v); return; }
        printf("no param %s\n", name);
    };
    double peaks[7] = {};
    for (int t = 0; t < 12; ++t)
    {
        runSec(1.0);
        for (int k = 0; k < 7; ++k) peaks[k] = std::max(peaks[k], (double)m->st[k].load());
        printf("t=%2ds bank state %.0f items %.0f progress %.2f | speaking %.0f text '%s' word '%s' ph '%s'\n", t + 1,
               m->st[16].load(), m->st[15].load(), m->st[45].load(), m->st[7].load(), text(m, 1).c_str(), text(m, 2).c_str(), text(m, 3).c_str());
        if (t == 4) { set("loop_on", 1); set("cloud_on", 1); set("vowel_on", 1); set("g_on", 1); }
        if (t == 6) { set("engine", 2); set("poly", 3); set("chord", 4); }
        if (t == 8) { set("engine", 1); set("source", 3); set("lang", 0); }
    }
    printf("peaks loop %.3f wolk %.3f whisper %.3f klinker %.3f g %.3f spraak %.3f out %.3f | loop item '%s' / '%s'\n",
           peaks[0], peaks[1], peaks[2], peaks[3], peaks[4], peaks[5], peaks[6], text(m, 4).c_str(), text(m, 5).c_str());
    return 0;
}
