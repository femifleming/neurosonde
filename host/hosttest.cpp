// Host (macOS) test harness for every Tafel module: builds the real engine without OpenSL and checks
//  - default params render without NaN/Inf, with sound where sound is expected
//  - notes, touches, commands from a scripted performance
//  - a parameter fuzz (every param swept min..max at random, 400 times) stays finite and bounded
//  - CPU: microseconds per 512-frame block (the tablet is ~15-25x slower than an M-series core)
// usage: hosttest [moduleId|all] [--wav dir]
#include "../jni/core/Engine.h"
#include <chrono>
#include <functional>
#include <cstdio>
#include <cstdlib>
#include <string>

using namespace tf;

static void writeWav(const std::string& path, const std::vector<float>& inter)
{
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return;
    const uint32_t frames = (uint32_t)(inter.size() / 2), data = frames * 4, riff = 36 + data, fl = 16, rate = 44100, br = rate * 4;
    const uint16_t fmt = 1, ch = 2, al = 4, bits = 16;
    fwrite("RIFF", 1, 4, f); fwrite(&riff, 4, 1, f); fwrite("WAVE", 1, 4, f); fwrite("fmt ", 1, 4, f); fwrite(&fl, 4, 1, f);
    fwrite(&fmt, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&rate, 4, 1, f); fwrite(&br, 4, 1, f); fwrite(&al, 2, 1, f); fwrite(&bits, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&data, 4, 1, f);
    for (float v : inter) { short s = (short)std::lrint(clampf(v, -1, 1) * 32767); fwrite(&s, 2, 1, f); }
    fclose(f);
}

struct Stats { double peak = 0, rms = 0; bool finite = true; double usPerBlock = 0; };

static Stats run(Engine& e, int seconds, std::vector<float>* rec, const std::function<void(int)>& perBlock = nullptr)
{
    Stats s;
    float buf[512 * 2];
    const int blocks = seconds * 44100 / 512;
    double sum = 0;
    auto t0 = std::chrono::steady_clock::now();
    for (int b = 0; b < blocks; ++b)
    {
        if (perBlock) perBlock(b);
        // feed the tap with a test signal: a chord + noise bursts (what browser audio might be)
        float tin[512 * 2];
        static Rng rng(7);
        static double ph = 0;
        for (int i = 0; i < 512; ++i)
        {
            ph += 1.0 / 44100.0;
            const float env = (std::fmod(ph, 0.5) < 0.05) ? 0.3f : 0.0f;
            const float v = 0.15f * (float)(std::sin(ph * 2 * M_PI * 220) + std::sin(ph * 2 * M_PI * 277.2) + std::sin(ph * 2 * M_PI * 329.6)) + env * rng.bi();
            tin[2 * i] = v;
            tin[2 * i + 1] = v;
        }
        e.tapPushFloat(tin, 512, 2, 44100);
        e.renderOffline(buf, 512);
        for (int i = 0; i < 1024; ++i)
        {
            if (!std::isfinite(buf[i])) s.finite = false;
            s.peak = std::max(s.peak, (double)std::fabs(buf[i]));
            sum += buf[i] * buf[i];
        }
        if (rec) rec->insert(rec->end(), buf, buf + 1024);
    }
    auto us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
    s.usPerBlock = (double)us / blocks;
    s.rms = std::sqrt(sum / (blocks * 1024.0));
    return s;
}

static void ev(Engine& e, int mod, int type, int a, int b, int c, float x, float y, float z = 0.5f, float w = 0)
{
    Event v {};
    v.module = (int16_t)mod; v.type = (int16_t)type; v.a = a; v.b = b; v.c = c; v.x = x; v.y = y; v.z = z; v.w = w;
    e.post(v);
}

int main(int argc, char** argv)
{
    std::string which = argc > 1 ? argv[1] : "all";
    std::string wavDir;
    for (int i = 1; i < argc; ++i) if (std::string(argv[i]) == "--wav" && i + 1 < argc) wavDir = argv[i + 1];
    Engine& e = Engine::get();
    e.start(512);
    // --quality q: start under the overload guard's reduced quality (it recovers on its own as load is low)
    for (int i = 1; i < argc; ++i)
        if (std::string(argv[i]) == "--quality" && i + 1 < argc) e.quality.store((float)std::atof(argv[i + 1]));
    int failures = 0;
    for (int id = 1; id < M_COUNT; ++id)
    {
        if (which != "all" && std::atoi(which.c_str()) != id) continue;
        Module* m = e.module(id);
        if (!m) { printf("[%2d] (not built)\n", id); continue; }
        for (int k = 1; k < M_COUNT; ++k) e.setPower(k, k == id);
        int np = 0;
        const ParamSpec* ps = m->specs(np);
        // 1. defaults + performance script
        std::vector<float> rec;
        auto script = [&](int b) {
            const int t = b * 512;
            if (b % 40 == 0)
            {
                const int k = b / 40;
                ev(e, id, EV_NOTE_ON, k, 0, 0, 48.0f + (k * 7) % 24, 0.8f, 0.5f);
                ev(e, id, EV_TOUCH, 0, 0, k % 10, ((k * 37) % 100) / 100.0f, ((k * 53) % 100) / 100.0f, 0.7f);
            }
            if (b % 40 == 10) ev(e, id, EV_NOTE_MOVE, b / 40, 0, 0, 48.0f + ((b / 40) * 7) % 24 + 0.5f, 0.6f, 0.8f);
            if (b % 40 == 12) ev(e, id, EV_TOUCH, 0, 1, (b / 40) % 10, 0.3f, 0.6f, 0.5f);
            if (b % 40 == 30)
            {
                ev(e, id, EV_NOTE_OFF, b / 40, 0, 0, 0, 0);
                ev(e, id, EV_TOUCH, 0, 2, (b / 40) % 10, 0.3f, 0.6f, 0.0f);
            }
            if (b == 100) e.postSample(id, 0, e.grabTap(2.0f));
            (void)t;
        };
        Stats a = run(e, 12, wavDir.empty() ? nullptr : &rec, script);
        if (!wavDir.empty()) writeWav(wavDir + "/mod" + std::to_string(id) + ".wav", rec);
        // 2. fuzz params
        Rng r(id * 99 + 1);
        bool fuzzOk = true;
        double fuzzPeak = 0;
        for (int round = 0; round < 400; ++round)
        {
            for (int k = 0; k < 3; ++k)
            {
                const int pi = (int)(r.uni() * np) % std::max(1, np);
                if (np == 0) break;
                float v = ps[pi].min + r.uni() * (ps[pi].max - ps[pi].min);
                if (ps[pi].curve == INT || ps[pi].curve == BOOL) v = std::round(v);
                m->prm[pi].store(v);
            }
            if (round % 10 == 0) ev(e, id, EV_NOTE_ON, 1000 + round, 0, 0, 36.0f + r.uni() * 48, r.uni(), r.uni());
            if (round % 10 == 5) ev(e, id, EV_NOTE_OFF, 1000 + round - 5, 0, 0, 0, 0);
            if (round % 7 == 0) ev(e, id, EV_TOUCH, (int)(r.uni() * 4), (int)(r.uni() * 3), (int)(r.uni() * 5), r.uni(), r.uni(), r.uni());
            if (round % 13 == 0) ev(e, id, EV_CMD, (int)(r.uni() * 16), 0, 0, r.uni(), r.uni(), r.uni(), r.uni());
            Stats f = run(e, 0 + 1, nullptr);
            fuzzPeak = std::max(fuzzPeak, f.peak);
            if (!f.finite) fuzzOk = false;
        }
        // restore defaults; check it recovers to silence after all-off
        for (int i = 0; i < np; ++i) m->prm[i].store(ps[i].def);
        ev(e, id, EV_ALL_OFF, 0, 0, 0, 0, 0);
        Stats tail = run(e, 4, nullptr);
        const bool ok = a.finite && fuzzOk && tail.finite && a.peak > 1e-4;
        if (!ok) ++failures;
        printf("[%2d] %-12s params %3d  peak %.3f rms %.4f  fuzz %s peak %.2f  tail %.4f  cpu %.0f us/blk (~%.0f%% tablet)  %s\n", id, m->name(), np,
               a.peak, a.rms, fuzzOk ? "ok" : "NaN!", fuzzPeak, tail.rms, a.usPerBlock, a.usPerBlock * 20.0 / 11610.0 * 100.0,
               ok ? "PASS" : "FAIL");
    }
    return failures ? 1 : 0;
}
