// Spreekbuis parts timed on the host (us per 512-frame block): the Klatt voice, the room, the engine alone.
#include "../jni/core/Engine.h"
#include "../jni/mods/spreek/Voice.h"
#include "../jni/mods/spreek/G2P.h"
#include <chrono>
#include <cstdio>
using namespace tf;
template <class F> double per512(F f, int blocks)
{
    auto t0 = std::chrono::steady_clock::now();
    for (int b = 0; b < blocks; ++b) f();
    return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / blocks;
}
int main()
{
    float buf[1024];
    Engine& e = Engine::get();
    e.start(512);
    e.mprm[MP_THREADS].store(1);
    for (int k = 1; k < M_COUNT; ++k) e.setPower(k, false);
    printf("engine alone (master chain)  %.1f us\n", per512([&] { e.renderOffline(buf, 512); }, 2000));
    sm::Voice v; v.prepare(44100);
    sm::Utterance u;
    sm::buildUtterance(sm::G2P::get().text("goedemorgen, hoe gaat het met u vandaag", sm::Lang::NL), u, "x");
    sm::VoiceParams vp;
    float out[32];
    volatile float sink = 0;
    double t = per512([&] {
        if (v.finished()) v.start(u, 0);
        for (int c = 0; c < 16; ++c) { v.render(out, 32, vp, nullptr); sink += out[0]; }
    }, 2000);
    printf("klatt voice (1 voice)        %.1f us\n", t);
    v.setHalfRate(true);   // low power: source + cascade at 22.05 kHz, frication at the full rate
    t = per512([&] {
        if (v.finished()) v.start(u, 0);
        for (int c = 0; c < 16; ++c) { v.render(out, 32, vp, nullptr); sink += out[0]; }
    }, 2000);
    printf("klatt voice, low power       %.1f us\n", t);
    MiniVerb mv; mv.init();
    printf("miniverb                     %.1f us\n", per512([&] { for (int i = 0; i < 512; ++i) { float l, r; mv.process(0.1f, 0.1f, l, r); sink += l; } }, 2000));
    return 0;
}
