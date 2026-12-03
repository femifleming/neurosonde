// Grainfield = two engines on one sound (2026-12-03): grainfield's clouds (module 2) + soundgrain's paths (5).
// One sample posted to both (Engine::postSampleShared: a copy each, cut to 30 s), fingers on the clouds and drawn
// paths on the paths at the same time. Checks: output finite, peaks sane, BOTH modules sounding (held sound and
// live Tap), the same length in both, the 30 s cut, repeated loads while playing (no leaks / no stale sample),
// focus on both (the guard never stops either), cost per block.
// build: clang++ -std=c++17 -O2 -g -Ijni/core host/grainmerge.cpp jni/core/Engine.cpp jni/core/Registry.cpp $(find jni/mods -name "*.cpp") -o host/out/grainmerge
#include "../jni/core/Engine.h"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <functional>

using namespace tf;

static int failures = 0;
static void check(bool ok, const char* what)
{
    printf("  %-58s %s\n", what, ok ? "ok" : "FAIL");
    if (!ok) ++failures;
}

static int pidx(Module* m, const char* name)
{
    int n = 0;
    const ParamSpec* s = m->specs(n);
    for (int i = 0; i < n; ++i) if (!std::strcmp(s[i].name, name)) return i;
    printf("no param %s\n", name);
    std::exit(2);
}
static void setp(Module* m, const char* name, float v) { m->prm[pidx(m, name)].store(v); }
static float getp(Module* m, const char* name) { return m->prm[pidx(m, name)].load(); }

static void ev(Engine& e, int mod, int type, int a, int b, int c, float x, float y, float z = 0.7f, float w = 0)
{
    Event v {};
    v.module = (int16_t)mod; v.type = (int16_t)type; v.a = a; v.b = b; v.c = c; v.x = x; v.y = y; v.z = z; v.w = w;
    e.post(v);
}
static void touch(Engine& e, int mod, int act, int pid, float x, float y) { ev(e, mod, EV_TOUCH, 0, act, pid, x, y, 0.7f); }

static SampleBuf* makeSound(float seconds)
{
    SampleBuf* s = new SampleBuf();
    const int n = (int)(seconds * 44100);
    s->L.resize(n); s->R.resize(n); s->frames = n;
    Rng r(3);
    for (int i = 0; i < n; ++i)
    {
        const double t = i / 44100.0;
        const float env = 0.6f + 0.4f * (float)std::sin(t * 1.3);
        const float v = env * 0.2f * (float)(std::sin(t * 2 * M_PI * 196) + std::sin(t * 2 * M_PI * 293.7) + 0.5 * std::sin(t * 2 * M_PI * 440 * (1 + 0.1 * std::sin(t))))
                        + ((i / 11025) % 4 == 0 ? 0.08f * r.bi() : 0.0f);
        s->L[i] = v; s->R[i] = 0.9f * v;
    }
    std::snprintf(s->name, sizeof(s->name), "test %.0fs", seconds);
    s->buildPeaks();
    return s;
}

struct Run { double peak = 0, rms = 0, pk2 = 0, pk5 = 0, usBlk = 0, usMax = 0, cpu2 = 0, cpu5 = 0; bool finite = true; };

static Run run(Engine& e, int blocks, bool feedTap, const std::function<void(int)>& perBlock = nullptr)
{
    Run r;
    float buf[512 * 2], tin[512 * 2];
    static double ph = 0;
    double sum = 0, us = 0;
    for (int b = 0; b < blocks; ++b)
    {
        if (perBlock) perBlock(b);
        if (feedTap)
        {
            for (int i = 0; i < 512; ++i)
            {
                ph += 1.0 / 44100.0;
                const float v = 0.2f * (float)(std::sin(ph * 2 * M_PI * 220) + std::sin(ph * 2 * M_PI * 330));
                tin[2 * i] = tin[2 * i + 1] = v;
            }
            e.tapPushFloat(tin, 512, 2, 44100);
        }
        auto t0 = std::chrono::steady_clock::now();
        e.renderOffline(buf, 512);
        const double d = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
        us += d;
        r.usMax = std::max(r.usMax, d);
        for (int i = 0; i < 1024; ++i)
        {
            if (!std::isfinite(buf[i])) r.finite = false;
            r.peak = std::max(r.peak, (double)std::fabs(buf[i]));
            sum += (double)buf[i] * buf[i];
        }
        r.pk2 = std::max(r.pk2, (double)e.mst[MS_MOD_PEAK + 2].load());
        r.pk5 = std::max(r.pk5, (double)e.mst[MS_MOD_PEAK + 5].load());
        r.cpu2 += e.mst[MS_MOD_CPU + 2].load();
        r.cpu5 += e.mst[MS_MOD_CPU + 5].load();
        if (b % 50 == 0) e.collectGarbage(); // the UI thread does this every 10 s and on every post
    }
    r.usBlk = us / blocks;
    r.rms = std::sqrt(sum / (blocks * 1024.0));
    r.cpu2 /= blocks; r.cpu5 /= blocks;
    return r;
}

static void print(const char* name, const Run& r)
{
    printf("%-34s peak %.3f rms %.4f  clouds %.3f paths %.3f  %5.0f us/blk (max %5.0f)  clouds %.1f%% paths %.1f%% of a block  (~%.0f%% tablet)\n",
           name, r.peak, r.rms, r.pk2, r.pk5, r.usBlk, r.usMax, r.cpu2 * 100, r.cpu5 * 100, r.usBlk * 20.0 / 11610.0 * 100.0);
}

int main()
{
    Engine& e = Engine::get();
    e.start(512);
    Module* gf = e.module(M_GRAINFIELD);
    Module* sg = e.module(M_SONDU);
    if (!gf || !sg) { printf("modules missing\n"); return 2; }
    for (int k = 1; k < M_COUNT; ++k) e.setPower(k, k == M_GRAINFIELD || k == M_SONDU);
    const int both = Engine::shareCode(M_GRAINFIELD, M_SONDU);
    check(both == (2 | 6 << 8), "shareCode(2, 5) = 2 | 6 << 8 (Native.share)");

    // ---- 1. one held sound into both, fingers + paths together
    printf("1. a 6 s sound into both, two fingers on the clouds, two paths drawn on the paths\n");
    check(e.postSampleShared(both, 0, makeSound(6.0f)), "posted to both");
    setp(sg, "source", 0);
    Run idle = run(e, 20, false);
    check(getp(gf, "rec") < 0.5f, "clouds stopped listening (held the sound)");
    check(std::fabs(gf->st[0].load() - 6.0f) < 0.05f, "clouds hold 6.0 s");
    check(std::fabs(sg->st[33].load() - 6.0f) < 0.05f && sg->st[36].load() > 0.5f, "paths hold the same 6.0 s");
    (void)idle;
    ev(e, M_SONDU, EV_CMD, 2, 0, 0, 0, 0); // clear the demo paths: only what we draw
    Run perf = run(e, 600, false, [&](int b) {
        // clouds: two fingers, held, moving
        if (b == 5) { touch(e, 2, 0, 0, 0.25f, 0.4f); touch(e, 2, 0, 1, 0.7f, 0.6f); }
        if (b > 5 && b < 400 && b % 4 == 0) { touch(e, 2, 1, 0, 0.25f + 0.0005f * b, 0.4f); touch(e, 2, 1, 1, 0.7f - 0.0004f * b, 0.6f - 0.0003f * b); }
        if (b == 400) { touch(e, 2, 2, 0, 0.45f, 0.4f); touch(e, 2, 2, 1, 0.55f, 0.5f); }
        // paths: a free path left to right, then a circle
        if (b == 10) { setp(sg, "draw", 0); touch(e, 5, 0, 0, 0.1f, 0.5f); }
        if (b > 10 && b < 60) touch(e, 5, 1, 0, 0.1f + (b - 10) * 0.016f, 0.5f - 0.2f * (float)std::sin((b - 10) * 0.12f));
        if (b == 60) touch(e, 5, 2, 0, 0.9f, 0.4f);
        if (b == 80) { setp(sg, "draw", 1); touch(e, 5, 0, 1, 0.6f, 0.4f); }
        if (b > 80 && b < 100) touch(e, 5, 1, 1, 0.6f + (b - 80) * 0.006f, 0.4f);
        if (b == 100) touch(e, 5, 2, 1, 0.72f, 0.4f);
    });
    print("held sound, fingers + paths", perf);
    check(perf.finite, "finite");
    check(perf.peak > 0.02 && perf.peak <= 1.0, "master peak sane (0.02 .. 1)");
    check(perf.pk2 > 0.01, "clouds sounding");
    check(perf.pk5 > 0.01, "paths sounding");
    check(sg->st[0].load() > 0.5f && sg->st[4].load() > 0.5f, "paths 1 + 2 drawn");
    check(sg->st[35].load() == 2.0f, "exactly the two drawn paths live");

    // ---- 2. a 45 s sound: both cut to 30 s (the clouds' buffer), the same sound in both
    printf("2. a 45 s sound: both get the same first 30 s\n");
    check(e.postSampleShared(both, 0, makeSound(45.0f)), "posted to both");
    run(e, 10, false);
    check(std::fabs(gf->st[0].load() - 30.0f) < 0.05f, "clouds hold 30.0 s");
    check(std::fabs(sg->st[33].load() - 30.0f) < 0.05f, "paths hold 30.0 s");
    // a plain id still posts to one module only (other apps' loads unchanged)
    check(e.postSampleShared(M_SONDU, 0, makeSound(3.0f)), "plain id: one module");
    run(e, 10, false);
    check(std::fabs(sg->st[33].load() - 3.0f) < 0.05f && std::fabs(gf->st[0].load() - 30.0f) < 0.05f, "only the paths changed");

    // ---- 3. loads hammered while both play (fingers down): no crash, no NaN, the last load wins
    printf("3. 40 loads while playing\n");
    touch(e, 2, 0, 3, 0.5f, 0.5f);
    Run ham = run(e, 400, false, [&](int b) {
        if (b % 10 == 0) e.postSampleShared(both, 0, makeSound(1.0f + (b / 10) % 7));
        if (b % 7 == 0) touch(e, 5, b % 14 == 0 ? 0 : 2, 4, 0.2f + 0.001f * b, 0.5f);
    });
    touch(e, 2, 2, 3, 0.5f, 0.5f);
    e.postSampleShared(both, 0, makeSound(4.0f));
    run(e, 20, false);
    print("loads while playing", ham);
    check(ham.finite && ham.peak <= 1.0, "finite, peak <= 1");
    check(std::fabs(gf->st[0].load() - 4.0f) < 0.05f && std::fabs(sg->st[33].load() - 4.0f) < 0.05f, "last load (4 s) in both");
    e.collectGarbage();
    int pend = 0;
    for (auto& p : e.pending) if (p.load()) ++pend;
    check(pend == 0, "no sample left pending");

    // ---- 4. live: the clouds listen to the Tap, the paths read the Tap's last seconds
    printf("4. live Tap into both\n");
    setp(gf, "rec", 1); setp(gf, "buflen", 8); setp(sg, "source", 1); setp(sg, "livewin", 8);
    e.route[0][2].store(1.0f);
    touch(e, 2, 0, 0, 0.5f, 0.5f);
    Run live = run(e, 500, true);
    touch(e, 2, 2, 0, 0.5f, 0.5f);
    print("live tap, a finger + 2 paths", live);
    check(live.finite && live.peak <= 1.0, "finite, peak <= 1");
    check(live.pk2 > 0.01 && live.pk5 > 0.01, "both sounding from the Tap");

    // ---- 5. the overload guard at its lowest: neither engine sheds (the user: the granular app gets the CPU)
    printf("5. quality 0.5 (guard down): same grains\n");
    setp(sg, "source", 0);
    e.postSampleShared(both, 0, makeSound(6.0f));
    run(e, 10, false);
    e.mprm[MP_GUARD].store(0.0f); // the guard off so it can't restore quality meanwhile; quality forced
    setp(sg, "density", 100); setp(sg, "size", 800); setp(sg, "grains", 64); setp(sg, "draw", 0);
    setp(gf, "rate", 2); setp(gf, "size", 1000); setp(gf, "limit", 40);
    touch(e, 2, 0, 0, 0.4f, 0.5f); touch(e, 2, 0, 1, 0.6f, 0.5f);
    ev(e, M_SONDU, EV_CMD, 4, 0, 0, 0, 0); // the demo paths back: busy
    double g1 = 0, g2 = 0;
    e.quality.store(1.0f);
    run(e, 200, false, [&](int) { g1 += sg->st[32].load() + gf->st[2].load(); });
    e.quality.store(0.5f);
    run(e, 200, false, [&](int) { e.quality.store(0.5f); g2 += sg->st[32].load() + gf->st[2].load(); });
    touch(e, 2, 2, 0, 0.4f, 0.5f); touch(e, 2, 2, 1, 0.6f, 0.5f);
    e.quality.store(1.0f);
    printf("  grains per block: quality 1 %.1f, quality 0.5 %.1f\n", g1 / 200, g2 / 200);
    check(g2 > 0.8 * g1, "no grains shed at quality 0.5");

    // ---- 6. power off both (Home long-press): silent; on again: sound
    printf("6. off / on\n");
    e.setPower(2, false); e.setPower(5, false);
    run(e, 20, false); // the switch-off fade
    Run off = run(e, 40, false);
    printf("  off: peak %.6f\n", off.peak);
    check(off.peak < 1e-4, "both off: silence");
    e.setPower(2, true); e.setPower(5, true);
    touch(e, 2, 0, 0, 0.3f, 0.3f);
    Run on = run(e, 200, false);
    touch(e, 2, 2, 0, 0.3f, 0.3f);
    check(on.pk2 > 0.01 && on.pk5 > 0.01, "both on again: sounding");

    printf(failures ? "grainmerge: %d FAILED\n" : "grainmerge: all ok\n", failures);
    return failures ? 1 : 0;
}
