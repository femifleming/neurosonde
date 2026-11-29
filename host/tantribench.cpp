// per-instrument CPU of the Tantri models on the host (x ~20 for the tablet)
#include "../jni/mods/tantri/Sitar.h"
#include "../jni/mods/tantri/Tabla.h"
#include "../jni/mods/tantri/Tanpura.h"
#include <chrono>
#include <cstdio>
using namespace tantri;
template <class F> double us(F f, int n)
{
    auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < n; ++i) f();
    return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
}
int main()
{
    const int N = 44100;
    float l, r;
    volatile float sink = 0;
    ActiveScale sc = makeScale(0, scaleLibrary()[0].bits);
    for (float cq : { 1.0f, 0.5f, 0.25f })
    {
        Sitar s;
        s.prepare(44100);
        s.contactScale = cq;
        s.setScale(sc, 138.59, 1);
        SitarParams sp;
        s.setParams(sp);
        double idle = us([&] { s.tick(l, r); sink += l; }, N);
        for (int v = 0; v < 4; ++v) s.noteOnTag(100 + v, 60 + v * 2, 0.8f, 60, mapSteps);
        double four = us([&] { s.tick(l, r); sink += l; }, N);
        printf("sitar q%.2f: idle %.0f us/s, 4 voices %.0f us/s\n", cq, idle, four);
    }
    Tabla t;
    t.prepare(44100);
    TablaParams tp;
    t.setParams(tp, 138.59);
    t.play(Dha, 0.8f);
    printf("tabla %.0f us/s\n", us([&] { t.tick(l, r); sink += l; }, N));
    for (float cq : { 1.0f, 0.5f, 0.25f })
    {
        Tanpura n;
        n.prepare(44100);
        n.contactScale = cq;
        TanpuraParams np;
        n.setParams(np, sc, 1, 138.59);
        printf("tanpura q%.2f %.0f us/s\n", cq, us([&] { n.tick(l, r); sink += l; }, N));
    }
    FdnReverb fd;
    fd.prepare(44100);
    fd.setSize(0.5f);
    printf("fdn %.0f us/s\n", us([&] { fd.process(0.1f, 0.1f, l, r); sink += l; }, N));
}
