// Grainfield's clouds engine (module 2) after Curtis Roads' Microsound (2026-12-03): every envelope, temporal
// pattern, selection order, glisson direction, grain source, granQ, evolution, linkage and selective granulation
// renders finite with sane peaks; synchronous density 200/s is heard (autocorrelation) as ~200 Hz and the
// asynchronous pattern isn't periodic; glissons glide the way they're told; fill factor + time-frequency
// readouts; cost per block (default and a heavy cloud with the grain limit at 128).
// build: clang++ -std=c++17 -O2 -g -Ijni/core host/micro.cpp jni/core/Engine.cpp jni/core/Registry.cpp $(find jni/mods -name "*.cpp") -o host/out/micro
#include "../jni/core/Engine.h"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>

using namespace tf;

static int failures = 0;
static void check(bool ok, const char* what)
{
    printf("  %-62s %s\n", what, ok ? "ok" : "FAIL");
    if (!ok) ++failures;
}

static Module* gf;
static int pidx(const char* name)
{
    int n = 0;
    const ParamSpec* s = gf->specs(n);
    for (int i = 0; i < n; ++i) if (!std::strcmp(s[i].name, name)) return i;
    printf("no param %s\n", name);
    std::exit(2);
}
static void setp(const char* name, float v) { gf->prm[pidx(name)].store(v); }
static void defaults()
{
    int n = 0;
    const ParamSpec* s = gf->specs(n);
    for (int i = 0; i < n; ++i) gf->prm[i].store(s[i].def);
}

static void ev(Engine& e, int type, int a, int b, int c, float x, float y, float z = 0.7f)
{
    Event v {};
    v.module = 2; v.type = (int16_t)type; v.a = a; v.b = b; v.c = c; v.x = x; v.y = y; v.z = z;
    e.post(v);
}
static void touch(Engine& e, int act, int pid, float x, float y) { ev(e, EV_TOUCH, 0, act, pid, x, y); }
static void allOff(Engine& e) { ev(e, EV_ALL_OFF, 0, 0, 0, 0, 0); }

static SampleBuf* noiseSound(float seconds, bool tones)
{
    SampleBuf* s = new SampleBuf();
    const int n = (int)(seconds * 44100);
    s->L.resize(n); s->R.resize(n); s->frames = n;
    Rng r(11);
    for (int i = 0; i < n; ++i)
    {
        const double t = i / 44100.0;
        static float lp = 0;
        lp += 0.25f * (r.bi() - lp); // noise, low-passed (~2 kHz): no pitch of its own, smooth between samples
        float v = 0.8f * lp;
        if (tones) v = 0.25f * (float)(std::sin(t * 2 * M_PI * 196) + std::sin(t * 2 * M_PI * 311)) * (0.5f + 0.5f * (float)std::sin(t * 3)) + 0.05f * r.bi();
        s->L[i] = s->R[i] = v;
    }
    s->buildPeaks();
    return s;
}

struct Run { double peak = 0, rms = 0, usBlk = 0, usMax = 0; bool finite = true; std::vector<float> L; };

static Run run(Engine& e, int blocks, bool keep = false, const std::function<void(int)>& perBlock = nullptr)
{
    Run r;
    float buf[512 * 2];
    double sum = 0, us = 0;
    for (int b = 0; b < blocks; ++b)
    {
        if (perBlock) perBlock(b);
        auto t0 = std::chrono::steady_clock::now();
        e.renderOffline(buf, 512);
        const double d = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
        us += d;
        if (b > 2) r.usMax = std::max(r.usMax, d);
        for (int i = 0; i < 1024; ++i)
        {
            if (!std::isfinite(buf[i])) r.finite = false;
            r.peak = std::max(r.peak, (double)std::fabs(buf[i]));
            sum += (double)buf[i] * buf[i];
        }
        if (keep) for (int i = 0; i < 512; ++i) r.L.push_back(buf[2 * i]);
    }
    r.usBlk = us / blocks;
    r.rms = std::sqrt(sum / (blocks * 1024.0));
    return r;
}

static bool gTones = true;
static void fresh(Engine& e)
{
    allOff(e);
    run(e, 120); // everything dies away (release, reverb)
    defaults();
    setp("rvbmix", 0); setp("dry", 0);
    e.postSample(2, 0, noiseSound(6.0f, gTones)); // held sound (stops listening), the buffer as new
    run(e, 1);
}

// best normalised autocorrelation lag in [lo, hi]
static double bestLag(const std::vector<float>& x, int from, int n, int lo, int hi, double& score)
{
    double e0 = 0;
    for (int i = 0; i < n; ++i) e0 += (double)x[from + i] * x[from + i];
    double best = -1; int bl = lo;
    std::vector<double> c(hi + 2, 0);
    for (int L = lo; L <= hi + 1; ++L)
    {
        double s = 0;
        for (int i = 0; i < n; ++i) s += (double)x[from + i] * x[from + i + L];
        c[L] = s / std::max(1e-12, e0);
    }
    for (int L = lo; L <= hi; ++L) if (c[L] > best) { best = c[L]; bl = L; }
    score = best;
    // parabolic refinement
    if (bl > lo && bl < hi + 1)
    {
        const double a = c[bl - 1], b = c[bl], d = c[bl + 1], den = a - 2 * b + d;
        if (std::fabs(den) > 1e-12) return bl + 0.5 * (a - d) / den;
    }
    return bl;
}

static double zcRate(const std::vector<float>& x, int a, int b)
{
    int z = 0;
    for (int i = a + 1; i < b; ++i) if ((x[i - 1] < 0) != (x[i] < 0)) ++z;
    return z * 0.5 * 44100.0 / (b - a);
}

int main()
{
    Engine& e = Engine::get();
    e.start(512);
    gf = e.module(M_GRAINFIELD);
    if (!gf) { printf("no grainfield\n"); return 2; }
    for (int k = 1; k < M_COUNT; ++k) e.setPower(k, k == M_GRAINFIELD);
    e.mprm[MP_GUARD].store(0.0f);
    int np = 0;
    gf->specs(np);
    printf("grainfield params: %d\n", np);
    e.postSample(2, 0, noiseSound(6.0f, true));
    run(e, 4);

    auto sweep = [&](const char* name, const char* param, int n, const std::function<void()>& setup) {
        bool ok = true;
        double worst = 0, pmin = 9, pmax = 0;
        for (int v = 0; v < n; ++v)
        {
            fresh(e);
            if (setup) setup();
            setp(param, (float)v);
            touch(e, 0, 0, 0.3f, 0.4f); touch(e, 0, 1, 0.7f, 0.6f);
            Run r = run(e, 120, false, [&](int b) { if (b % 6 == 0) touch(e, 1, 0, 0.3f + 0.003f * b, 0.4f); });
            touch(e, 2, 0, 0, 0); touch(e, 2, 1, 0, 0);
            ok = ok && r.finite && r.peak <= 1.0 && r.peak > 0.005;
            worst = std::max(worst, r.usMax);
            pmin = std::min(pmin, r.peak); pmax = std::max(pmax, r.peak);
        }
        char line[160];
        std::snprintf(line, sizeof line, "%s: all %d finite, peaks %.3f .. %.3f, worst block %.0f us", name, n, pmin, pmax, worst);
        check(ok, line);
    };
    printf("1. every value renders\n");
    sweep("envelope shapes", "shape", 8, nullptr);
    sweep("temporal patterns", "pattern", 3, nullptr);
    sweep("selection orders", "order", 4, nullptr);
    sweep("glisson directions (12 st)", "glissdir", 5, [&] { setp("gliss", 12); });
    sweep("grain sources", "source", 6, nullptr);
    sweep("stratus sets (quantize)", "quant", 8, [&] { setp("pitchspread", 1200); });
    sweep("evolution modes (2 s, all finals)", "evo_loop", 3, [&] { setp("evo_time", 2); setp("evo_pitch", 12); setp("evo_spread", 3); setp("evo_dens", 4); setp("evo_size", 0.25f); setp("evo_pan", 1.5f); setp("pitchspread", 300); });
    sweep("selective granulation (above / below 0.1)", "sel_mode", 2, [&] { setp("sel_thr", 0.1f); });
    sweep("granQ (mix 1, Q 12) x pattern", "pattern", 3, [&] { setp("granq", 1); setp("qq", 12); });
    sweep("polychrome 1 + linkage +-1 x order", "order", 4, [&] { setp("poly", 1); setp("link_dur", 1); setp("link_amp", -1); setp("link_pan", 1); setp("pitchspread", 1200); setp("xpan", 1); });
    sweep("sync 500/s, 2 ms grains, sinc (clicks) x source", "source", 6, [&] { setp("pattern", 1); setp("rate", 2); setp("size", 5); setp("shape", 7); });

    // ---- 2. synchronous density 200/s is a 200 Hz pitch
    printf("2. density as pitch\n");
    gTones = false;
    for (int pat : { 1, 2 })
    {
        fresh(e);
        setp("pattern", (float)pat); setp("rate", 5.0f); setp("size", 4.0f); setp("posspread", 0); setp("sizespread", 0);
        setp("pitchspread", 0); setp("panspread", 0); setp("normalize", 0); setp("attack", 0.005f); setp("ratespread", 0);
        touch(e, 0, 0, 0.5f, 0.5f);
        Run r = run(e, 120, true);
        touch(e, 2, 0, 0.5f, 0.5f);
        double sc = 0, sc2 = 0;
        char line[160];
        if (pat == 1)
        {
            // the period of the stream (between 120 and 400 samples) and no subharmonic: one period on (441) correlates
            // no better than the period itself (sample-exact onsets with a fractional start keep 220.5 exact)
            const double lag = bestLag(r.L, 44100, 8192, 120, 400, sc);
            bestLag(r.L, 44100, 8192, 430, 452, sc2);
            std::snprintf(line, sizeof line, "sync 200/s: period %.1f samples = %.1f Hz (corr %.2f; at 2 periods %.2f)", lag, 44100.0 / lag, sc, sc2);
            check(std::fabs(44100.0 / lag - 200.0) < 4.0 && sc > 0.8 && sc > 0.9 * sc2, line);
        }
        else
        {
            const double lag = bestLag(r.L, 44100, 8192, 40, 1200, sc);
            std::snprintf(line, sizeof line, "async 200/s: no period (best corr %.2f at %.0f samples)", sc, lag);
            check(sc < 0.5, line);
        }
    }

    // ---- 3. glissons: a sine grain gliding up / down an octave
    printf("3. glissons\n");
    for (int dir : { 0, 1 })
    {
        fresh(e);
        setp("source", 1); setp("synfreq", 440); setp("size", 300); setp("rate", 1000); setp("pattern", 1);
        setp("gliss", 12); setp("glissdir", (float)dir); setp("shape", 6); setp("pitchspread", 0); setp("panspread", 0);
        setp("sizespread", 0); setp("attack", 0.005f);
        touch(e, 0, 0, 0.5f, 0.5f);
        Run r = run(e, 40, true);
        touch(e, 2, 0, 0.5f, 0.5f);
        const int L = (int)(0.3 * 44100);
        const double f0 = zcRate(r.L, (int)(0.22 * L), (int)(0.38 * L)), f1 = zcRate(r.L, (int)(0.62 * L), (int)(0.78 * L));
        // exponential glide over the grain: at 30 % and 70 % the pitch is 440 x 2^(+-0.3 / 0.7)
        const double e0 = 440 * std::pow(2.0, dir == 0 ? 0.3 : -0.3), e1 = 440 * std::pow(2.0, dir == 0 ? 0.7 : -0.7);
        char line[160];
        std::snprintf(line, sizeof line, "glisson %s: %.0f Hz -> %.0f Hz (expected ~%.0f -> ~%.0f)", dir == 0 ? "up" : "down", f0, f1, e0, e1);
        check(std::fabs(f0 / e0 - 1) < 0.08 && std::fabs(f1 / e1 - 1) < 0.08, line);
    }

    // ---- 4. readouts: fill factor, time-frequency
    printf("4. readouts\n");
    gTones = true;
    fresh(e);
    setp("rate", 20); setp("size", 60); setp("pattern", 1); setp("sizespread", 0);
    touch(e, 0, 0, 0.5f, 0.5f);
    run(e, 100);
    {
        const float ff = gf->st[95].load(), meas = gf->st[96].load();
        char line[160];
        std::snprintf(line, sizeof line, "fill factor 60 ms x 50/s = %.2f (measured overlap %.2f, packed)", ff, meas);
        check(std::fabs(ff - 3.0f) < 0.01f && meas > 2.0f && meas < 4.0f, line);
        float tfb[1280];
        int k = gf->readArray(1, tfb, 1280) / 5;
        bool sane = k > 50;
        k = std::min(k, 40);
        for (int i = 0; i < k; ++i) sane = sane && tfb[i * 5] >= -0.1f && tfb[i * 5] < 8.1f && std::fabs(tfb[i * 5 + 3] - 0.06f) < 0.002f;
        std::snprintf(line, sizeof line, "time-frequency record: newest %d grains, ages 0..8 s, 60 ms each", k);
        check(sane, line);
    }
    touch(e, 2, 0, 0.5f, 0.5f);

    // ---- 5. cost
    printf("5. cost per 512-frame block (this Mac; the tablet is ~20x slower)\n");
    auto cost = [&](const char* name, const std::function<void()>& setup, int fingers) {
        fresh(e);
        setup();
        for (int f = 0; f < fingers; ++f) touch(e, 0, f, 0.1f + 0.08f * f, 0.2f + 0.06f * f);
        Run r = run(e, 400, false, [&](int b) { if (b % 5 == 0) for (int f = 0; f < fingers; ++f) touch(e, 1, f, 0.1f + 0.08f * f + 0.0005f * b, 0.2f + 0.06f * f); });
        for (int f = 0; f < fingers; ++f) touch(e, 2, f, 0, 0);
        printf("  %-52s %5.0f us/blk, worst %5.0f us (~%.0f%% of a tablet block), grains %d, peak %.2f\n", name, r.usBlk, r.usMax,
               r.usBlk * 20.0 / 11610.0 * 100.0, (int)gf->st[2].load(), r.peak);
        return r;
    };
    Run d1 = cost("defaults, 2 fingers", [] {}, 2);
    check(d1.usMax < 500 && d1.finite, "defaults: worst block < 0.5 ms");
    Run d2 = cost("micro on (glisson, granQ, poly, links), 4 fingers", [] {
        setp("gliss", 7); setp("granq", 1); setp("poly", 1); setp("link_dur", 0.5f); setp("pitchspread", 700); setp("pattern", 2);
    }, 4);
    check(d2.usMax < 500 && d2.finite, "micro, sane density: worst block < 0.5 ms");
    Run d3 = cost("heavy: limit 128, 10 fingers, 5 ms apart, granQ", [] {
        setp("limit", 128); setp("rate", 5); setp("size", 200); setp("granq", 1); setp("gliss", 5); setp("pattern", 2);
    }, 10);
    check(d3.finite && d3.peak <= 1.0, "heavy: finite, peak <= 1 (cost reported, guarded by the grain limit)");

    // ---- 6. every factory preset (on the defaults, as the app loads them): two fingers on a held sound
    printf("6. factory presets (assets/presets/2)\n");
    {
        DIR* d = opendir("assets/presets/2");
        int n = 0, bad = 0;
        double lo = 9, hi = 0;
        while (d)
        {
            dirent* de = readdir(d);
            if (!de) break;
            std::string f = de->d_name;
            if (f.size() < 6 || f.substr(f.size() - 5) != ".json") continue;
            std::ifstream in("assets/presets/2/" + f);
            std::stringstream ss;
            ss << in.rdbuf();
            const std::string js = ss.str();
            fresh(e);
            setp("rvbmix", 0.25f); setp("dry", 0.5f);
            size_t at = js.find("\"params\"");
            if (at != std::string::npos) at += 9;
            while (at != std::string::npos)
            {
                const size_t q0 = js.find('"', at);
                if (q0 == std::string::npos) break;
                const size_t q1 = js.find('"', q0 + 1);
                const std::string key = js.substr(q0 + 1, q1 - q0 - 1);
                const size_t c = js.find(':', q1);
                setp(key.c_str(), (float)std::atof(js.c_str() + c + 1));
                at = c + 1;
            }
            touch(e, 0, 0, 0.3f, 0.45f); touch(e, 0, 1, 0.75f, 0.55f);
            Run r = run(e, 260);
            touch(e, 2, 0, 0, 0); touch(e, 2, 1, 0, 0);
            const bool ok = r.finite && r.peak > 0.02 && r.peak <= 1.0;
            if (!ok) ++bad;
            printf("    %-22s peak %.3f rms %.4f worst block %4.0f us %s\n", f.c_str(), r.peak, r.rms, r.usMax, ok ? "" : "BAD");
            lo = std::min(lo, r.peak); hi = std::max(hi, r.peak);
            ++n;
        }
        if (d) closedir(d);
        char line[160];
        std::snprintf(line, sizeof line, "%d presets: finite, sounding, peaks %.3f .. %.3f", n, lo, hi);
        check(n >= 18 && bad == 0, line);
    }

    printf(failures ? "micro: %d FAILED\n" : "micro: all ok\n", failures);
    return failures ? 1 : 0;
}
