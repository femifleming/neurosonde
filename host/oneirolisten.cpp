// oneirolisten: Oneirophone listening to a routed input. Feeds the module (directly, and once through the engine's
// Tap -> oneirophone route) sung-like signals and checks
//   - the tracked pitch is within 1% on tones (steady sines, a sine glide, a harmonic tone with vibrato)
//   - white noise never makes the tracked pitch jump (held/faded), and noise alone never acquires a pitch
//   - silence fades out (hold off) or holds (hold on)
//   - a NaN/Inf burst in the input: output stays finite, tracking comes back
//   - output peak sane, and the cost of listening vs. playing a key (instructions + thread cpu time per block)
// usage: oneirolisten [--block N]   exit code 1 on any failure
#include "../jni/core/Engine.h"
#include "../jni/core/Dsp.h"
#include "../jni/mods/oneiro/Listen.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <limits>
#include <string>
#include <time.h>
#include <vector>
using namespace tf;

extern "C" int thread_selfcounts(int type, void* buf, size_t nbytes);
static double kInstr() { uint64_t c[2] = {}; thread_selfcounts(1, c, sizeof c); return (double)c[0] / 1000.0; }
static double cpuUs() { timespec t; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t); return t.tv_sec * 1e6 + t.tv_nsec / 1e3; }

static int failures = 0;
static void check(bool ok, const char* what, const std::string& detail)
{
    std::printf("  %-4s %-46s %s\n", ok ? "ok" : "FAIL", what, detail.c_str());
    if (!ok) ++failures;
}
static std::string fmt(const char* f, double a = 0, double b = 0, double c = 0, double d = 0)
{
    char buf[256]; std::snprintf(buf, sizeof buf, f, a, b, c, d); return buf;
}

static int paramIndex(Module* m, const char* name)
{
    int n = 0; const ParamSpec* s = m->specs(n);
    for (int i = 0; i < n; ++i) if (!std::strcmp(s[i].name, name)) return i;
    std::printf("no param %s\n", name);
    std::exit(2);
}
static void setP(Module* m, const char* name, float v) { m->prm[paramIndex(m, name)].store(v); }
static float S(Module* m, int i) { return m->st[i].load(); }

// a signal generator: fills n mono samples at time t (seconds), also returns the true pitch (0 = none)
using Gen = std::function<float(double t, float& hz)>;

struct Run
{
    Module* m;
    int block;
    double t = 0;
    float peak = 0; bool finite = true;
    std::vector<float> L, R, in;
    // per block: time at the block end, true pitch at each block end, tracked, state, conf
    std::vector<double> bt; std::vector<float> truth, tracked, state, conf, outRms;
    Run(Module* mm, int b) : m(mm), block(b), L(b), R(b), in(b) {}
    void go(double secs, const Gen& g)
    {
        const int blocks = (int)std::lround(secs * 44100.0 / block);
        for (int k = 0; k < blocks; ++k)
        {
            float hz = 0;
            for (int i = 0; i < block; ++i) { in[i] = g(t, hz); t += 1.0 / 44100.0; }
            m->process(in.data(), in.data(), L.data(), R.data(), block);
            double s2 = 0;
            for (int i = 0; i < block; ++i)
            {
                if (!std::isfinite(L[i]) || !std::isfinite(R[i])) finite = false;
                peak = std::max(peak, std::max(std::fabs(L[i]), std::fabs(R[i])));
                s2 += L[i] * L[i] + R[i] * R[i];
            }
            bt.push_back(t); truth.push_back(hz); tracked.push_back(S(m, 121)); state.push_back(S(m, 123)); conf.push_back(S(m, 122));
            outRms.push_back((float)std::sqrt(s2 / (2.0 * block)));
        }
    }
    size_t mark() const { return bt.size(); }
    // worst relative error of the tracked pitch over blocks [a, b) against the truth anywhere in the last `lagS` s
    double worstErr(size_t a, size_t b, double lagS) const
    {
        double worst = 0;
        for (size_t k = a; k < b; ++k)
        {
            double best = 1e9;
            for (size_t j = k + 1; j-- > 0;)
            {
                if (bt[k] - bt[j] > lagS) break;
                if (truth[j] > 0) best = std::min(best, std::fabs(tracked[k] / truth[j] - 1.0));
            }
            if (best < 1e8) worst = std::max(worst, best);
        }
        return worst;
    }
    double meanRms(size_t a, size_t b) const { double s = 0; for (size_t k = a; k < b; ++k) s += outRms[k]; return b > a ? s / (b - a) : 0; }
};

int main(int argc, char** argv)
{
    int block = 512;
    for (int i = 1; i < argc; ++i) if (!std::strcmp(argv[i], "--block") && i + 1 < argc) block = std::atoi(argv[i + 1]);
    Engine& e = Engine::get();
    e.start(512);

    const double TWO_PI = 6.283185307179586;
    Rng noise(12345);

    // ---------------------------------------------------------------- tones, glide, vibrato, noise, silence, NaN
    std::printf("oneirophone listening, block %d\n", block);
    Module* m = createModule(M_ONEIRO);
    m->eng = &e; m->initDefaults(); m->prepare();
    setP(m, "listen", 1);
    Run r(m, block);

    // 1. steady sines
    {
        const float f[] = { 82.4f, 110, 196, 330, 440, 660, 880 };
        double worst = 0; double ph = 0;
        for (float hz : f)
        {
            const size_t a = r.mark();
            r.go(0.8, [&](double, float& h) { h = hz; ph += hz / 44100.0; ph -= std::floor(ph); return 0.3f * (float)std::sin(TWO_PI * ph); });
            // skip the first 200 ms (confirmation + glide)
            const size_t from = a + (size_t)(0.2 * 44100 / block);
            worst = std::max(worst, r.worstErr(from, r.mark(), 0.0));
        }
        check(worst < 0.01, "steady sines 82..880 hz within 1%", fmt("worst error %.3f%%", worst * 100));
    }
    // 2. a sine glide 150 -> 600 hz over 3 s (2 octaves: 0.67 oct/s)
    {
        double ph = 0;
        const size_t a = r.mark();
        const double t0 = r.t;
        r.go(3.0, [&](double t, float& h) { const double u = (t - t0) / 3.0; h = (float)(150.0 * std::pow(4.0, u)); ph += h / 44100.0; ph -= std::floor(ph); return 0.3f * (float)std::sin(TWO_PI * ph); });
        const size_t from = a + (size_t)(0.2 * 44100 / block);
        // the analysis window (36 ms) + hop (17 ms) + confirmation: compare with the truth up to 90 ms back
        const double w = r.worstErr(from, r.mark(), 0.09);
        check(w < 0.01, "sine glide 150->600 hz within 1% (90 ms latency)", fmt("worst error %.3f%%", w * 100));
    }
    // 3. a harmonic tone (12 partials, 1/k) with vibrato 5.5 hz +-40 cents, around G3
    double holdHz = 0;
    {
        double ph = 0;
        const double t0 = r.t;
        const size_t a = r.mark();
        r.go(3.0, [&](double t, float& h) {
            const double vib = 0.4 / 12.0 * std::sin(TWO_PI * 5.5 * (t - t0));
            h = (float)(196.0 * std::pow(2.0, vib));
            ph += h / 44100.0; ph -= std::floor(ph);
            double s = 0;
            for (int k = 1; k <= 12; ++k) s += std::sin(TWO_PI * ph * k) / k;
            return 0.18f * (float)s;
        });
        const size_t from = a + (size_t)(0.2 * 44100 / block);
        const double w = r.worstErr(from, r.mark(), 0.09);
        // with glide (40 ms) the voice's ear tone lags a little more; the TRACKED pitch is what's checked here
        check(w < 0.01, "harmonic tone + vibrato within 1% (90 ms latency)", fmt("worst error %.3f%%", w * 100));
        holdHz = r.tracked.back();
        // the ear tone asked (interval unison) follows it, the listening voice sounds
        const float ear = S(m, 124), env = S(m, 127);
        check(ear > 0 && std::fabs(ear / holdHz - 1) < 0.03, "ear tone asked follows the input", fmt("ear %.1f hz, input %.1f hz, env %.2f", ear, holdHz, env));
        check(S(m, 130) >= 2 && S(m, 143) > 0.5f, "listening primaries solved", fmt("n %.0f  f1 %.0f  f2 %.0f  (qdt f2-f1 = %.1f)", S(m, 130), S(m, 131), S(m, 132), S(m, 132) - S(m, 131)));
        check(r.meanRms(r.mark() - 20, r.mark()) > 1e-3, "it sounds while following", fmt("rms %.4f", r.meanRms(r.mark() - 20, r.mark())));
    }
    // 4. white noise: the tracked pitch must not jump (it stays the held one), the voice fades (hold off)
    {
        const size_t a = r.mark();
        r.go(2.0, [&](double, float& h) { h = 0; return 0.25f * noise.bi(); });
        int jumps = 0; float lo = 1e9f, hi = 0;
        for (size_t k = a; k < r.mark(); ++k)
        {
            if (std::fabs(std::log2(std::max(1.0f, r.tracked[k]) / (float)holdHz)) > 1.0 / 24.0) ++jumps;
            lo = std::min(lo, r.tracked[k]); hi = std::max(hi, r.tracked[k]);
        }
        double cmax = 0; for (size_t k = a + 8; k < r.mark(); ++k) cmax = std::max(cmax, (double)r.conf[k]);
        check(jumps == 0, "white noise: no pitch jumps", fmt("%.0f blocks off the held pitch (tracked %.1f..%.1f hz), max conf %.2f", jumps, lo, hi, cmax));
        const double tail = r.meanRms(r.mark() - 20, r.mark());
        // (the cavern reverb's tail is still ringing: the voice's own envelope is what has to be gone)
        check(S(m, 127) < 1e-3 && tail < 2e-3, "white noise, hold off: the voice fades", fmt("env %.5f, rms %.5f (reverb tail), state %.0f", S(m, 127), tail, r.state.back()));
    }
    // 5. silence, hold off: silent
    {
        r.go(1.0, [&](double, float& h) { h = 0; return 0.0f; });
        const double tail = r.meanRms(r.mark() - 20, r.mark());
        check(S(m, 127) < 1e-5 && tail < 5e-4, "silence, hold off: silent", fmt("env %.6f, rms %.6f (reverb tail)", S(m, 127), tail));
    }
    // 6. hold on: tone, then silence keeps sounding at the same pitch
    {
        setP(m, "listenhold", 1);
        double ph = 0;
        r.go(1.0, [&](double, float& h) { h = 247; ph += 247 / 44100.0; ph -= std::floor(ph); return 0.3f * (float)std::sin(TWO_PI * ph); });
        const float before = r.tracked.back();
        const size_t a = r.mark();
        r.go(1.5, [&](double, float& h) { h = 0; return 0.0f; });
        const double tail = r.meanRms(r.mark() - 20, r.mark());
        bool same = true; for (size_t k = a; k < r.mark(); ++k) if (std::fabs(r.tracked[k] / before - 1) > 0.001) same = false;
        check(tail > 1e-3 && same && r.state.back() == 2, "silence, hold on: holds the pitch, keeps sounding", fmt("rms %.4f, pitch %.1f hz, state %.0f", tail, before, r.state.back()));
        // and noise while holding: still no jump
        const size_t b = r.mark();
        r.go(1.0, [&](double, float& h) { h = 0; return 0.3f * noise.bi(); });
        bool still = true; for (size_t k = b; k < r.mark(); ++k) if (std::fabs(r.tracked[k] / before - 1) > 0.001) still = false;
        check(still, "noise while holding: no jump", fmt("pitch %.1f hz", r.tracked.back()));
        setP(m, "listenhold", 0);
    }
    // 7. NaN / Inf burst inside a tone, then the tone again
    {
        double ph = 0;
        r.go(0.5, [&](double, float& h) { h = 330; ph += 330 / 44100.0; ph -= std::floor(ph); return 0.3f * (float)std::sin(TWO_PI * ph); });
        int k = 0;
        r.go(0.1, [&](double, float& h) { h = 0; ++k; return (k % 3 == 0) ? std::numeric_limits<float>::infinity() : (k % 3 == 1 ? std::nanf("") : 1e30f); });
        const size_t a = r.mark();
        r.go(1.0, [&](double, float& h) { h = 523.25f; ph += 523.25 / 44100.0; ph -= std::floor(ph); return 0.3f * (float)std::sin(TWO_PI * ph); });
        size_t back = r.mark();
        for (size_t j = a; j < r.mark(); ++j) if (std::fabs(r.tracked[j] / 523.25f - 1) < 0.01) { back = j; break; }
        const double ms = back < r.mark() ? (r.bt[back] - r.bt[a]) * 1000.0 : -1;
        check(r.finite && back < r.mark(), "NaN/Inf burst: finite out, tracking back", fmt("finite %.0f, back on 523 hz after %.0f ms, nan resets %.0f", r.finite, ms, S(m, 129)));
    }
    check(r.finite && r.peak <= 1.0f, "output finite, peak sane", fmt("peak %.3f", r.peak));
    delete m;

    // ---------------------------------------------------------------- noise alone never acquires a pitch
    {
        Module* q = createModule(M_ONEIRO);
        q->eng = &e; q->initDefaults(); q->prepare();
        setP(q, "listen", 2);
        Run n(q, block);
        n.go(6.0, [&](double, float& h) { h = 0; return 0.3f * noise.bi(); });
        float hi = 0; for (float v : n.tracked) hi = std::max(hi, v);
        double peakOut = 0; for (float v : n.outRms) peakOut = std::max(peakOut, (double)v);
        check(hi == 0 && peakOut < 1e-4, "noise alone (6 s): no pitch acquired, silent", fmt("tracked max %.1f hz, out rms max %.6f", hi, peakOut));
        // pink-ish (low-passed) noise, a harder case
        float lp = 0;
        n.go(6.0, [&](double, float& h) { h = 0; lp += 0.05f * (noise.bi() - lp); return 1.2f * lp; });
        hi = 0; for (float v : n.tracked) hi = std::max(hi, v);
        check(hi == 0, "low-passed noise (6 s): no pitch acquired", fmt("tracked max %.1f hz", hi));
        delete q;
    }

    // ---------------------------------------------------------------- intervals and harmonies
    {
        Module* q = createModule(M_ONEIRO);
        q->eng = &e; q->initDefaults(); q->prepare();
        setP(q, "listen", 2);
        setP(q, "interval", 1); // octave down
        Run n(q, block);
        double ph = 0;
        n.go(1.5, [&](double, float& h) { h = 440; ph += 440 / 44100.0; ph -= std::floor(ph); return 0.3f * (float)std::sin(TWO_PI * ph); });
        const float ear = S(q, 124);
        check(std::fabs(ear / 220.0f - 1) < 0.03, "interval octave down: ear tone 220 for 440 in", fmt("ear %.1f hz (difftone qdt: f2-f1 = %.1f)", ear, S(q, 132) - S(q, 131)));
        check(n.finite && n.peak <= 1.0f, "+ harmonies: finite, peak sane", fmt("peak %.3f", n.peak));
        delete q;
    }

    // ---------------------------------------------------------------- fuzz: random params, tone / noise / NaN input
    {
        Module* q = createModule(M_ONEIRO);
        q->eng = &e; q->initDefaults(); q->prepare();
        setP(q, "listen", 1);
        int np = 0; const ParamSpec* ps = q->specs(np);
        Rng rr(777);
        Run n(q, block);
        double ph = 0;
        for (int round = 0; round < 300; ++round)
        {
            for (int k = 0; k < 3; ++k)
            {
                const int pi = (int)(rr.uni() * np) % np;
                float v = ps[pi].min + rr.uni() * (ps[pi].max - ps[pi].min);
                if (ps[pi].curve == INT || ps[pi].curve == BOOL) v = std::round(v);
                q->prm[pi].store(v);
            }
            if (round % 5 == 0) setP(q, "listen", (float)(1 + round / 5 % 2));
            const int kind = round % 4;
            const float hz = 80.0f + rr.uni() * 900.0f;
            n.go(0.1, [&](double, float& h) {
                h = 0;
                if (kind == 0) { ph += hz / 44100.0; ph -= std::floor(ph); return 0.5f * (float)std::sin(TWO_PI * ph); }
                if (kind == 1) return 0.5f * noise.bi();
                if (kind == 2) return rr.uni() < 0.01f ? std::nanf("") : 0.2f * noise.bi();
                return 0.0f;
            });
        }
        check(n.finite && n.peak <= 1.0f, "fuzz (300 rounds, listening, tone/noise/NaN in)", fmt("finite %.0f, peak %.3f, nan resets %.0f", n.finite, n.peak, S(q, 129)));
        delete q;
    }

    // ---------------------------------------------------------------- NaN inside the module (a poisoned param): recovers
    {
        Module* q = createModule(M_ONEIRO);
        q->eng = &e; q->initDefaults(); q->prepare();
        setP(q, "listen", 1);
        setP(q, "blurmix", 0.5f);
        Run n(q, block);
        double ph = 0;
        auto tone = [&](double, float& h) { h = 300; ph += 300 / 44100.0; ph -= std::floor(ph); return 0.3f * (float)std::sin(TWO_PI * ph); };
        n.go(0.5, tone);
        const float nan = std::nanf("");
        setP(q, "glide", nan); setP(q, "cavern", nan); setP(q, "blurfb", nan);
        n.go(1.0, tone); // a NaN that stays for a second: every block silenced, the delay lines cleared at most every 40 blocks
        setP(q, "glide", 0); setP(q, "cavern", 0.15f); setP(q, "blurfb", 0.3f);
        Run after(q, block);
        after.go(1.0, tone);
        check(n.finite && after.finite && S(q, 129) > 0 && after.meanRms(after.mark() - 20, after.mark()) > 1e-3, "NaN params: state reset, sound comes back",
              fmt("finite after %.0f, nan resets %.0f, rms %.4f", after.finite, S(q, 129), after.meanRms(after.mark() - 20, after.mark())));
        delete q;
    }

    // ---------------------------------------------------------------- through the engine: Tap -> oneirophone route
    {
        Module* om = e.module(M_ONEIRO);
        for (int k = 1; k < M_COUNT; ++k) e.setPower(k, k == M_ONEIRO);
        check(om->takesInput() && e.route[M_TAP][M_ONEIRO].load() == 0.0f, "takes input, the Tap is not routed by default", "");
        e.route[M_TAP][M_ONEIRO].store(1.0f);
        setP(om, "listen", 1);
        std::vector<float> tin(1024), out(1024);
        double ph = 0; float seen = 0;
        for (int b = 0; b < 200; ++b)
        {
            for (int i = 0; i < 512; ++i) { ph += 330 / 44100.0; ph -= std::floor(ph); tin[2 * i] = tin[2 * i + 1] = 0.3f * (float)std::sin(TWO_PI * ph); }
            e.tapPushFloat(tin.data(), 512, 2, 44100);
            e.renderOffline(out.data(), 512);
            seen = S(om, 121);
        }
        check(std::fabs(seen / 330.0f - 1) < 0.01, "routed Tap: oneirophone hears 330 hz", fmt("tracked %.2f hz", seen));
        setP(om, "listen", 0);
        e.route[M_TAP][M_ONEIRO].store(0.0f);
        e.setPower(M_ONEIRO, false);
    }

    // ---------------------------------------------------------------- cost
    {
        auto cost = [&](bool listen, bool key, int which, double& us) {
            Module* q = createModule(M_ONEIRO);
            q->eng = &e; q->initDefaults(); q->prepare();
            if (listen) setP(q, "listen", (float)which);
            if (key) { Event v {}; v.module = M_ONEIRO; v.type = EV_NOTE_ON; v.a = 1; v.x = 55; v.y = 0.8f; q->onEvent(v); }
            std::vector<float> in(512), L(512), R(512);
            double ph = 0, vt = 0;
            std::vector<double> ki, t;
            for (int b = 0; b < 1200; ++b)
            {
                for (int i = 0; i < 512; ++i)
                {
                    vt += 1.0 / 44100.0;
                    const double hz = 196.0 * std::pow(2.0, 0.4 / 12.0 * std::sin(TWO_PI * 5.5 * vt));
                    ph += hz / 44100.0; ph -= std::floor(ph);
                    double s = 0; for (int k = 1; k <= 8; ++k) s += std::sin(TWO_PI * ph * k) / k;
                    in[i] = 0.18f * (float)s;
                }
                const double i0 = kInstr(), t0 = cpuUs();
                q->process(in.data(), in.data(), L.data(), R.data(), 512);
                ki.push_back(kInstr() - i0); t.push_back(cpuUs() - t0);
            }
            delete q;
            std::sort(ki.begin(), ki.end()); std::sort(t.begin(), t.end());
            us = t[t.size() / 2];
            return ki[ki.size() / 2];
        };
        // each case 3 times, the lowest median (the machine may be busy)
        auto best = [&](bool listen, bool key, int which, double& us) {
            double ki = 1e18; us = 1e18;
            for (int k = 0; k < 3; ++k) { double u; ki = std::min(ki, cost(listen, key, which, u)); us = std::min(us, u); }
            return ki;
        };
        double u0, u1, u2, u3;
        const double idle = best(false, false, 0, u0);   // nothing playing, input ignored (listen off)
        const double key = best(false, true, 0, u1);     // one key held (one voice), listen off
        const double lis = best(true, false, 1, u2);     // listening (one voice following), no key
        const double har = best(true, false, 2, u3);     // + harmonies (three voices)
        // the tracker alone: the same input, PitchTracker::push only
        {
            oneiro::PitchTracker tr;
            std::vector<float> in(512);
            double ph = 0, vt = 0;
            std::vector<double> ki, t;
            for (int b = 0; b < 1200; ++b)
            {
                for (int i = 0; i < 512; ++i)
                {
                    vt += 1.0 / 44100.0;
                    const double hz = 196.0 * std::pow(2.0, 0.4 / 12.0 * std::sin(TWO_PI * 5.5 * vt));
                    ph += hz / 44100.0; ph -= std::floor(ph);
                    double s = 0; for (int k = 1; k <= 8; ++k) s += std::sin(TWO_PI * ph * k) / k;
                    in[i] = 0.18f * (float)s;
                }
                const double i0 = kInstr(), t0 = cpuUs();
                tr.push(in.data(), 512);
                ki.push_back(kInstr() - i0); t.push_back(cpuUs() - t0);
            }
            std::sort(ki.begin(), ki.end()); std::sort(t.begin(), t.end());
            std::printf("  tracker alone per block: median %.1f k instr %.2f us, worst %.1f k instr (flat: lag search spread over the hop)\n",
                        ki[ki.size() / 2], t[t.size() / 2], ki.back());
            check(ki.back() < 2.0 * ki[ki.size() / 2] + 5, "tracker cost is flat across blocks", fmt("worst/median x%.2f", ki.back() / ki[ki.size() / 2]));
        }
        std::printf("  cost per 512-frame block (median): listen off, idle %.0f k instr %.1f us | one key %.0f k %.1f us | listening %.0f k %.1f us | + harmonies %.0f k %.1f us\n",
                    idle, u0, key, u1, lis, u2, har, u3);
        const double extra = (lis - key) / key;
        check(extra < 0.15, "listening vs. playing one key: < 15% extra", fmt("%+.1f%% instructions, %+.1f%% time", extra * 100, (u2 - u1) / u1 * 100));
    }

    std::printf(failures ? "FAILED (%d)\n" : "all ok\n", failures);
    return failures ? 1 : 0;
}
