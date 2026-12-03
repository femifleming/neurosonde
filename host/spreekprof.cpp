// Where Spreekbuis's time goes: costprobe's 20 s performance (notes, touches, the Tap) with Spreek.cpp built with
// -DSPREEK_PROF, which counts the retired instructions (Apple silicon, this thread) of each part of process().
//   clang++ ... -DSPREEK_PROF host/spreekprof.cpp <engine + mods> -o host/out/spreekprof
//   SPREEK_ROOT=<dir with data/> host/out/spreekprof [--bank] [name=value ...]
#include "../jni/core/Engine.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <chrono>
#include <thread>
using namespace tf;
namespace tf { extern double gSpProf[16]; }
extern "C" int thread_selfcounts(int type, void* buf, size_t nbytes);
static double kInstr() { uint64_t c[2] = {}; thread_selfcounts(1, c, sizeof c); return (double)c[0] / 1000.0; }

static void ev(Engine& e, int mod, int type, int a, int b, int c, float x, float y, float z = 0.5f)
{ Event v {}; v.module = (int16_t)mod; v.type = (int16_t)type; v.a = a; v.b = b; v.c = c; v.x = x; v.y = y; v.z = z; e.post(v); }

int main(int argc, char** argv)
{
    const int id = M_SPREEK;
    Engine& e = Engine::get();
    e.start(512);
    e.mprm[MP_THREADS].store(1);
    Module* m = e.module(id);
    for (int k = 1; k < M_COUNT; ++k) e.setPower(k, false);
    int np = 0; const ParamSpec* ps = m->specs(np);
    bool bank = false;
    for (int a = 1; a < argc; ++a)
    {
        if (!std::strcmp(argv[a], "--bank")) bank = true;
        if (!std::strncmp(argv[a], "--preset=", 9))
        {
            // a factory preset: {"params": {"name": value, ...}} (flat reader, like leveltest's)
            FILE* f = std::fopen(argv[a] + 9, "r");
            if (!f) { std::printf("no preset %s\n", argv[a] + 9); return 1; }
            std::string s; char cb[4096]; size_t n;
            while ((n = std::fread(cb, 1, sizeof cb, f)) > 0) s.append(cb, n);
            std::fclose(f);
            size_t p = s.find("\"params\"");
            p = p == std::string::npos ? 0 : s.find('{', p);
            while (p != std::string::npos && (p = s.find('"', p + 1)) != std::string::npos)
            {
                const size_t q = s.find('"', p + 1);
                const size_t c = q == std::string::npos ? q : s.find(':', q);
                if (c == std::string::npos) break;
                const std::string key = s.substr(p + 1, q - p - 1);
                for (int i = 0; i < np; ++i) if (key == ps[i].name) m->prm[i].store((float)std::atof(s.c_str() + c + 1));
                if ((key == "loop_on" || key == "cloud_on") && std::atof(s.c_str() + c + 1) > 0.5) bank = true;
                p = c;
            }
            continue;
        }
        const char* eq = std::strchr(argv[a], '=');
        if (!eq) continue;
        const std::string name(argv[a], eq - argv[a]);
        bool found = false;
        for (int i = 0; i < np; ++i) if (name == ps[i].name) { m->prm[i].store((float)std::atof(eq + 1)); found = true; }
        if (!found) std::printf("no param %s\n", name.c_str());
    }
    float buf[1024], tin[1024];
    Rng r(id);
    long blk = 0;
    auto feed = [&] {
        for (int i = 0; i < 512; ++i) { float v = 0.2f * std::sin(blk * 512 + i) * (r.uni() < 0.5f ? 1 : 0.3f); tin[2 * i] = tin[2 * i + 1] = v + 0.05f * r.bi(); }
        e.tapPushFloat(tin, 512, 2, 44100);
        ++blk;
    };
    e.setPower(id, true);
    // --bank: first wait (rendering, with pauses) until the lesson's words are in the bank (loop / wolk / whispers)
    // (a preset with the loop or the wolk on waits too)
    if (bank)
            for (int t = 0; t < 30000 && m->st[16].load() < 3.0f; ++t) { feed(); e.renderOffline(buf, 512); std::this_thread::sleep_for(std::chrono::microseconds(300)); }
    for (int b = 0; b < 40; ++b) { feed(); e.renderOffline(buf, 512); }
    std::memset(gSpProf, 0, sizeof gSpProf);
    const int nb = 44100 * 20 / 512;
    std::vector<double> tot;
    for (int b = 0; b < nb; ++b)
    {
        if (b % 25 == 0) { ev(e, id, EV_NOTE_ON, b, 0, 0, 48 + (b / 25) % 24, 0.8f); ev(e, id, EV_TOUCH, 0, 0, (b / 25) % 5, r.uni(), r.uni(), 0.7f); }
        if (b % 25 == 12) { ev(e, id, EV_NOTE_OFF, b - 12, 0, 0, 0, 0); ev(e, id, EV_TOUCH, 0, 2, ((b - 12) / 25) % 5, 0.5f, 0.5f, 0); }
        if (b % 5 == 0) ev(e, id, EV_TOUCH, 0, 1, ((b) / 25) % 5, r.uni(), r.uni(), 0.6f);
        feed();
        const double k0 = kInstr();
        e.renderOffline(buf, 512);
        tot.push_back(kInstr() - k0);
    }
    std::sort(tot.begin(), tot.end());
    static const char* names[] = { "mod+setup", "s1 whispers", "voice render", "vocoder/copy", "stage3 setup", "master+tanh", "room", "clip+envs", "publish", "s3 bank mix", "s3 vowel", "s3 g", "s3 fx", "s1 grains+loop" };
    double sum = 0;
    for (int k = 0; k < 14; ++k) sum += gSpProf[k];
    std::printf("whole block (engine + spreek): median %.0f k instr, p99 %.0f, worst %.0f\n", tot[tot.size() / 2], tot[tot.size() * 99 / 100], tot.back());
    for (int k = 0; k < 14; ++k) if (gSpProf[k] > 0) std::printf("  %-14s %7.1f k instr/block  %4.1f%%\n", names[k], gSpProf[k] / nb / 1000.0, 100.0 * gSpProf[k] / sum);
    std::printf("  spreek total   %7.1f k instr/block\n", sum / nb / 1000.0);
    return 0;
}
