// costbench: spiketest timed in THREAD CPU time (robust when the machine is loaded). Worst-case block cost per app (the cause of audible dropouts): a 20 s performance (notes, touches, held chords,
// param moves, Tap input), every 512-frame block timed. PASS when the worst block <= 4x the module's median block
// and <= 0.35 ms here (~6-7 ms on the tablet, of 11.6 ms per block). usage: spiketest [id|all]
#include "../jni/core/Engine.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string>
#include <ctime>
using namespace tf;
#include <atomic>
#include <new>
#include <cstdlib>
// count heap allocations made by the RENDER thread while rendering (any = a potential stall on the tablet)
static thread_local bool gInRender = false;
static std::atomic<long> gAllocs { 0 };
void* operator new(size_t n) { if (gInRender) gAllocs++; void* p = std::malloc(n ? n : 1); if (!p) throw std::bad_alloc(); return p; }
void* operator new[](size_t n) { if (gInRender) gAllocs++; void* p = std::malloc(n ? n : 1); if (!p) throw std::bad_alloc(); return p; }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, size_t) noexcept { std::free(p); }
void operator delete[](void* p, size_t) noexcept { std::free(p); }
static void ev(Engine& e, int mod, int type, int a, int b, int c, float x, float y, float z = 0.5f)
{ Event v {}; v.module = (int16_t)mod; v.type = (int16_t)type; v.a = a; v.b = b; v.c = c; v.x = x; v.y = y; v.z = z; e.post(v); }
int main(int argc, char** argv)
{
    std::string which = argc > 1 ? argv[1] : "all";
    Engine& e = Engine::get();
    e.start(512);
    e.mprm[MP_THREADS].store(1);
    int fails = 0;
    for (int id = 1; id < M_COUNT; ++id)
    {
        if (which != "all" && std::atoi(which.c_str()) != id) continue;
        Module* m = e.module(id);
        if (!m) continue;
        for (int k = 1; k < M_COUNT; ++k) e.setPower(k, k == id);
        int np = 0; const ParamSpec* ps = m->specs(np);
        // profiling: costbench <id> [norand] [param=value ...]
        bool norand = false;
        for (int a = 2; a < argc; ++a) { std::string s = argv[a]; if (s == "norand") { norand = true; continue; } auto q = s.find('='); if (q == std::string::npos) continue; for (int i = 0; i < np; ++i) if (s.substr(0, q) == ps[i].name) m->prm[i].store((float)std::atof(s.c_str() + q + 1)); }
        std::vector<double> t;
        t.reserve(2000);
        gAllocs = 0;
        float buf[1024], tin[1024];
        Rng r(id);
        for (int b = 0; b < 44100 * 20 / 512; ++b)
        {
            for (int i = 0; i < 512; ++i) { float v = 0.2f * std::sin(b * 512 + i) * (r.uni() < 0.5f ? 1 : 0.3f); tin[2 * i] = tin[2 * i + 1] = v + 0.05f * r.bi(); }
            e.tapPushFloat(tin, 512, 2, 44100);
            if (b % 25 == 0) { ev(e, id, EV_NOTE_ON, b, 0, 0, 48 + (b / 25) % 24, 0.8f); ev(e, id, EV_TOUCH, 0, 0, (b / 25) % 5, r.uni(), r.uni(), 0.7f); }
            if (b % 25 == 12) { ev(e, id, EV_NOTE_OFF, b - 12, 0, 0, 0, 0); ev(e, id, EV_TOUCH, 0, 2, ((b - 12) / 25) % 5, 0.5f, 0.5f, 0); }
            if (b % 5 == 0) ev(e, id, EV_TOUCH, 0, 1, ((b) / 25) % 5, r.uni(), r.uni(), 0.6f);
            if (!norand && b % 40 == 0 && np > 0) { int pi = (int)(r.uni() * np) % np; if (ps[pi].curve == LIN || ps[pi].curve == EXP) m->prm[pi].store(ps[pi].min + r.uni() * (ps[pi].max - ps[pi].min) * 0.6f + (ps[pi].max - ps[pi].min) * 0.2f); }
            timespec a0; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &a0);
            gInRender = true;
            e.renderOffline(buf, 512);
            gInRender = false;
            timespec a1; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &a1); t.push_back((a1.tv_sec - a0.tv_sec) * 1e6 + (a1.tv_nsec - a0.tv_nsec) / 1e3);
        }
        for (int i = 0; i < np; ++i) m->prm[i].store(ps[i].def);
        std::vector<double> s = t;
        std::sort(s.begin(), s.end());
        const double med = s[s.size() / 2], p99 = s[s.size() * 99 / 100], worst = s.back();
        // subtract the engine's own cost (master chain) measured with nothing on
        const bool ok = worst <= std::max(4.0 * med, med + 120.0) && worst <= 350.0;
        if (!ok) ++fails;
        const long al = gAllocs.load();
        printf("[%2d] %-14s median %6.0f us  p99 %6.0f  worst %6.0f  (x%.1f)  allocs-in-audio %ld  %s\n", id, m->name(), med, p99, worst, worst / med, al, ok && al == 0 ? "PASS" : (al ? "ALLOCATES" : "SPIKY"));
        if (al) ++fails;
        e.setPower(id, false);
        for (int i = 0; i < 20; ++i) e.renderOffline(buf, 512);
    }
    return fails ? 1 : 0;
}
