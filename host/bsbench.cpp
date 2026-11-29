// Balloon Shop CPU breakdown on the host: time per 512-frame block with one stage at a time turned up.
// build: host/build.sh, then: clang++ -std=c++17 -O2 -Ijni/core host/bsbench.cpp jni/core/Engine.cpp jni/core/Registry.cpp jni/mods/*.cpp -o host/out/bsbench
#include "../jni/core/Engine.h"
#include <chrono>
#include <cstdio>
#include <string>
using namespace tf;

static int pi(Module* m, const char* n) { int c = 0; const ParamSpec* s = m->specs(c); for (int i = 0; i < c; ++i) if (std::string(s[i].name) == n) return i; return -1; }

int main()
{
    Engine& e = Engine::get();
    e.start(512);
    Module* m = e.module(M_GAME);
    float inL[512], inR[512], oL[512], oR[512];
    Rng r(3);
    auto run = [&](const char* label) {
        // warm up then time 400 blocks
        for (int b = 0; b < 200; ++b) { for (int i = 0; i < 512; ++i) inL[i] = inR[i] = 0.2f * r.bi(); m->process(inL, inR, oL, oR, 512); }
        auto t0 = std::chrono::steady_clock::now();
        for (int b = 0; b < 400; ++b) { for (int i = 0; i < 512; ++i) inL[i] = inR[i] = 0.2f * r.bi(); m->process(inL, inR, oL, oR, 512); }
        double us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count() / 400.0;
        printf("%-28s %7.1f us/blk\n", label, us);
    };
    const char* mixes[] = { "sgmix", "psmix", "grmix", "rvmix" };
    for (auto* n : mixes) m->prm[pi(m, n)].store(0.0f);
    run("everything off");
    for (auto* n : mixes) { m->prm[pi(m, n)].store(0.4f); char b[64]; snprintf(b, 64, "only %s", n); run(b); m->prm[pi(m, n)].store(0.0f); }
    for (auto* n : mixes) m->prm[pi(m, n)].store(0.4f);
    run("defaults (all four)");
    const char* wx[] = { "rain", "clouds", "snow", "heat", "fog", "wind", "hail", "aurora" };
    for (auto* n : wx) { m->prm[pi(m, n)].store(1.0f); char b[64]; snprintf(b, 64, "+ %s", n); run(b); m->prm[pi(m, n)].store(0.0f); }
    m->prm[pi(m, "stut_on")].store(1.0f); run("+ gumball machine"); m->prm[pi(m, "stut_on")].store(0.0f);
    for (int s = 0; s < 11; ++s) { char n[16]; snprintf(n, 16, "st%d_own", s); m->prm[pi(m, n)].store(1.0f); }
    run("+ all 11 store effects");
    return 0;
}
