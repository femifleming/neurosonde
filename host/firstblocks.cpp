// First-block cost of a module (lazy setup on the audio thread = a dropout when an app is opened):
// the 20 blocks after setPower(true), after the first note, after the first spoken trigger and after switching the
// engine, each against the module's steady median. PASS when every one is <= 2x the median.
//   firstblocks <id> [cmd]      (cmd = the module's "speak now" command, if it has one)
#include "../jni/core/Engine.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>
using namespace tf;

static double block(Engine& e, float* buf)
{
    const auto t0 = std::chrono::steady_clock::now();
    e.renderOffline(buf, 512);
    return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
}
static void ev(Engine& e, int mod, int type, int a, float x, float y)
{ Event v {}; v.module = (int16_t)mod; v.type = (int16_t)type; v.a = a; v.x = x; v.y = y; e.post(v); }

int main(int argc, char** argv)
{
    const int id = argc > 1 ? std::atoi(argv[1]) : M_SPREEK;
    const int speakCmd = argc > 2 ? std::atoi(argv[2]) : -1;
    Engine& e = Engine::get();
    e.start(512);
    e.mprm[MP_THREADS].store(1);
    for (int k = 1; k < M_COUNT; ++k) e.setPower(k, false);
    Module* m = e.module(id);
    if (!m) { printf("no module %d\n", id); return 1; }
    float buf[1024];
    // let background threads (dictionaries, word bank) settle while the module is off
    for (int i = 0; i < 40; ++i) { e.renderOffline(buf, 512); std::this_thread::sleep_for(std::chrono::milliseconds(50)); }
    auto paced = [&](int n, std::vector<double>* out) {
        for (int i = 0; i < n; ++i) { const double t = block(e, buf); if (out) out->push_back(t); std::this_thread::sleep_for(std::chrono::microseconds(2000)); }
    };
    std::vector<double> on, note, speak, engine, steady;
    e.setPower(id, true);
    paced(20, &on);
    ev(e, id, EV_NOTE_ON, 7, 60, 0.8f);
    paced(20, &note);
    if (speakCmd >= 0) { ev(e, id, EV_CMD, speakCmd, 0, 0); paced(20, &speak); }
    // switch to the vocoder engine (id 14: param "engine")
    int np = 0; const ParamSpec* ps = m->specs(np);
    int engineIdx = -1;
    for (int i = 0; i < np; ++i) if (std::string(ps[i].name) == "engine") engineIdx = i;
    if (engineIdx >= 0) { m->prm[engineIdx].store(1); if (speakCmd >= 0) ev(e, id, EV_CMD, speakCmd, 0, 0); paced(20, &engine); m->prm[engineIdx].store(ps[engineIdx].def); }
    ev(e, id, EV_NOTE_OFF, 7, 0, 0);
    // steady state: speaking on its own beat, notes now and then
    for (int b = 0; b < 400; ++b)
    {
        if (b % 40 == 0) ev(e, id, EV_NOTE_ON, 100 + b, 48 + (b / 40) % 12, 0.8f);
        if (b % 40 == 20) ev(e, id, EV_NOTE_OFF, 100 + b - 20, 0, 0);
        if (speakCmd >= 0 && b % 60 == 0) ev(e, id, EV_CMD, speakCmd, 0, 0);
        steady.push_back(block(e, buf));
        std::this_thread::sleep_for(std::chrono::microseconds(2000));
    }
    std::vector<double> s = steady;
    std::sort(s.begin(), s.end());
    const double med = s[s.size() / 2];
    int fails = 0;
    auto report = [&](const char* what, const std::vector<double>& v) {
        if (v.empty()) return;
        const double mx = *std::max_element(v.begin(), v.end());
        const bool ok = mx <= 2.0 * med || mx <= med + 15.0;   // (+15 us: timer noise on tiny medians)
        if (!ok) ++fails;
        printf("  %-22s first block %6.0f us  max of 20 %6.0f us  = %.2fx median  %s\n", what, v[0], mx, mx / med, ok ? "ok" : "SLOW");
    };
    printf("[%2d] %s  steady median %.0f us\n", id, m->name(), med);
    report("after setPower(true)", on);
    report("after the first note", note);
    report("after the first speech", speak);
    report("after engine -> vocoder", engine);
    printf("%s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
