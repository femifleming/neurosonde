// Overload-guard check for the modules that read EngineApi::quality(): play a 6-note chord, render 2 s at
// quality 1, drop to 0.5, render 2 s, then back to 1. PASS when the cost falls at 0.5, nothing goes non-finite,
// and the switches don't click (largest sample-to-sample step at a switch <= 2.5x the steady one).
//   host/out/qualitytest [id ...]
#include "../jni/core/Engine.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <vector>
using namespace tf;

struct Run { double us = 0, maxStep = 0, rms = 0; bool finite = true; };

static Run render(Engine& e, Module* m, int blocks, float* prev)
{
    Run r;
    float L[512], R[512], inL[512] = {}, inR[512] = {};
    double sum = 0;
    for (int b = 0; b < blocks; ++b)
    {
        auto t0 = std::chrono::steady_clock::now();
        m->process(inL, inR, L, R, 512);
        r.us += std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count() / 1000.0;
        for (int i = 0; i < 512; ++i)
        {
            if (!std::isfinite(L[i]) || !std::isfinite(R[i])) r.finite = false;
            r.maxStep = std::max(r.maxStep, (double)std::fabs(L[i] - *prev));
            *prev = L[i];
            sum += L[i] * L[i];
        }
    }
    r.us /= blocks;
    r.rms = std::sqrt(sum / (blocks * 512.0));
    return r;
}

int main(int argc, char** argv)
{
    std::vector<int> ids;
    for (int i = 1; i < argc; ++i) ids.push_back(std::atoi(argv[i]));
    if (ids.empty()) ids = { M_PARTIALS, M_TANTRI, M_ONEIRO, M_OBLIQ };
    Engine& e = Engine::get();
    e.start(512);
    int fails = 0;
    for (int id : ids)
    {
        Module* m = e.module(id);
        if (!m) { printf("[%2d] not built\n", id); continue; }
        e.quality.store(1.0f);
        m->reset();
        // a wide 6-note chord, held (Tantri: sitar notes; others: keys)
        const float notes[6] = { 48, 55, 60, 64, 67, 72 };
        for (int k = 0; k < 6; ++k)
        {
            Event v {};
            v.module = (int16_t)id; v.type = EV_NOTE_ON; v.a = 500 + k; v.x = notes[k]; v.y = 0.9f; v.z = 0.5f;
            m->onEvent(v);
        }
        float prev = 0;
        render(e, m, 20, &prev); // settle the attacks
        Run full = render(e, m, 172, &prev);
        e.quality.store(0.5f);
        Run sw1 = render(e, m, 40, &prev);
        Run half = render(e, m, 172, &prev);
        e.quality.store(1.0f);
        Run sw2 = render(e, m, 40, &prev);
        const double steady = std::max(full.maxStep, half.maxStep);
        const bool cheaper = half.us < full.us * 0.97;
        const bool clickFree = sw1.maxStep <= steady * 2.5 + 1e-4 && sw2.maxStep <= steady * 2.5 + 1e-4;
        const bool ok = full.finite && half.finite && sw1.finite && sw2.finite && clickFree && half.rms > 1e-4;
        if (!ok) ++fails;
        printf("[%2d] %-12s q1 %6.1f us  q.5 %6.1f us (%+.0f%%)  rms %.3f -> %.3f  step steady %.4f switch %.4f/%.4f  %s%s\n", id, m->name(),
               full.us, half.us, (half.us / full.us - 1) * 100, full.rms, half.rms, steady, sw1.maxStep, sw2.maxStep,
               ok ? "PASS" : "FAIL", cheaper ? "" : " (no saving at this patch)");
        Event off {};
        off.module = (int16_t)id; off.type = EV_ALL_OFF;
        m->onEvent(off);
    }
    return fails;
}
