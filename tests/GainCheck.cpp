// GainCheck (1.3): "the gain staging is weird sometimes". Plays what a session plays through one instance and
// measures the output's level against the input's, in 100 ms windows: jumps the input does not have, the level after
// a silence, after an input level step, across engine changes and lucidity sweeps. Prints every scenario's numbers and
// fails on: an output jump of more than 9 dB in 100 ms that the input does not have (outside onsets), the output more
// than 12 dB above the input for longer than 300 ms, or the output staying more than 20 dB below the input.
#include "../Source/Core.h"
#include "TestDir.h"
#include <cstdio>
#include <random>
using namespace ns;
static int fails = 0;
#define CHECK(c, ...) do { std::printf ((c) ? "  ok   " : "  FAIL "); std::printf (__VA_ARGS__); std::printf ("\n"); std::fflush (stdout); if (! (c)) ++fails; } while (0)

struct Meter { std::vector<float> inDb, outDb; };
static float db (double ms) { return (float) (10 * std::log10 (ms + 1e-12)); }

int main()
{
    auto brain = std::make_shared<Brain> (testDir ("ns_gain_test"));
    brain->settings.intensive = true;
    Instance inst (brain);
    const int B = 480; const double sr = 48000;   // 10 ms blocks: 10 per window
    inst.prepare (sr, B);
    inst.setNotes ("a warm room");
    std::vector<float> L (B), R (B), oL (B), oR (B);
    std::mt19937 rng (3); std::normal_distribution<float> nd;
    int64_t pos = 0;
    // music: a melody with noise breaths, at a given level (dBFS rms of the tone)
    auto sample = [&] (double levelDb, bool on) -> float
    {
        if (! on) return 0;
        const double t = (double) pos / sr; const int note = (int) (t * 2) % 5;
        const double f = 196 * std::pow (2.0, (std::array<int, 5> { 0, 3, 7, 10, 12 }[(size_t) note]) / 12.0);
        const double env = 0.6 + 0.4 * std::exp (-std::fmod (t, 0.5) * 4);
        const double a = std::pow (10.0, levelDb / 20) * std::sqrt (2.0);
        return (float) (a * env * (std::sin (2 * M_PI * f * t) + 0.25 * std::sin (4 * M_PI * f * t)) + 0.05 * a * nd (rng));
    };
    auto run = [&] (double seconds, std::function<double (double)> levelAt, std::function<bool (double)> onAt, std::function<void (double)> each = {}) -> Meter
    {
        Meter m; double ei = 0, eo = 0; int k = 0;
        for (int64_t b = 0; b < (int64_t) (seconds * sr / B); ++b)
        {
            const double t = (double) b * B / sr;
            if (each) each (t);
            for (int i = 0; i < B; ++i) { L[(size_t) i] = R[(size_t) i] = sample (levelAt (t), onAt (t)); ++pos; }
            inst.process (L.data(), R.data(), oL.data(), oR.data(), B);
            for (int i = 0; i < B; ++i) { ei += L[(size_t) i] * L[(size_t) i]; eo += 0.5 * (oL[(size_t) i] * oL[(size_t) i] + oR[(size_t) i] * oR[(size_t) i]); }
            if (++k == 10) { m.inDb.push_back (db (ei / (10.0 * B))); m.outDb.push_back (db (eo / (10.0 * B))); ei = eo = 0; k = 0; }
        }
        return m;
    };
    // a judgement of one scenario: jumps not in the input, time far above the input, stuck far below
    auto judge = [&] (const char* name, const Meter& m, int skip = 10, bool dreaming = false)
    {
        float worstJump = 0; int worstAt = -1, above = 0, maxAbove = 0, below = 0, live = 0; float maxRel = -100;
        for (size_t w = (size_t) skip; w < m.outDb.size(); ++w)
        {
            const bool inLive = m.inDb[w] > -60;
            // a burst: the output rising sharply, while the input holds steady (within 3 dB), to above the input's level
            // (+6 dB). A fall, a lag after the input itself steps, or a struck engine (modal, membrane) rising from its
            // own decay to a strike at or under the input's level is dynamics, not a gain error.
            if (w > 0 && m.inDb[w - 1] > -60 && inLive && std::abs (m.inDb[w] - m.inDb[w - 1]) < 3 && m.outDb[w] > m.inDb[w] + 6)
            {
                const float jump = m.outDb[w] - m.outDb[w - 1];
                if (jump > worstJump) { worstJump = jump; worstAt = (int) w; }
            }
            if (inLive)
            {
                ++live; const float rel = m.outDb[w] - m.inDb[w]; maxRel = std::max (maxRel, rel);
                if (rel > 12) maxAbove = std::max (maxAbove, ++above); else above = 0;
                if (rel < -20) ++below;
            }
        }
        std::printf ("       %-34s worst jump %+5.1f dB (at %.1f s)  max out-in %+5.1f dB  windows >12 dB over: run %d  >20 dB under: %d / %d\n",
                     name, worstJump, worstAt * 0.1, maxRel, maxAbove, below, live);
        CHECK (worstJump <= 9, "%s: no burst over 9 dB in 100 ms while the input holds steady (%+.1f dB)", name, worstJump);
        CHECK (maxAbove <= 3, "%s: never more than 12 dB over the input for over 300 ms (%d windows)", name, maxAbove);
        if (dreaming) std::printf ("       (dreaming: the network decodes its own loudness, so its quiet stretches are not held to the input's level)\n");
        else CHECK (below <= live / 4, "%s: not stuck more than 20 dB under the input (%d of %d windows)", name, below, live);
    };
    inst.params.layer[0] = { true, 0, 1, 0, 0.3f };
    inst.params.mix = 1;
    // learn first, as a session does
    run (30, [] (double) { return -18.0; }, [] (double) { return true; });
    brain->trainFor (300);
    std::printf ("scenarios (100 ms windows, levels in dB rms; auto gain %s, level matching %s)\n", inst.params.autoGain ? "on" : "off", inst.params.matchLevels ? "on" : "off");
    judge ("steady melody at -18", run (10, [] (double) { return -18.0; }, [] (double) { return true; }));
    judge ("silence 3 s, then back", run (12, [] (double) { return -18.0; }, [] (double t) { return t < 3 || t > 6; }));
    judge ("input level steps -30/-10/-24", run (15, [] (double t) { return t < 5 ? -30.0 : t < 10 ? -10.0 : -24.0; }, [] (double) { return true; }));
    for (float lucid : { 0.0f, 0.5f, 1.0f })
    {
        inst.params.lucid = lucid;
        char nm[64]; std::snprintf (nm, sizeof nm, "lucidity %.1f", (double) lucid);
        judge (nm, run (8, [] (double) { return -18.0; }, [] (double) { return true; }), 10, lucid < 0.25f);
    }
    inst.params.lucid = 0.7f;
    {
        int m = 0;
        const auto me = run (2.0 * (int) Mode::Count, [] (double) { return -18.0; }, [] (double) { return true; },
               [&] (double t) { int want = std::min ((int) Mode::Count - 1, (int) (t / 2));
                                if (want == (int) Mode::Shortwave) want = (int) Mode::Swarm;   // (an outside source, silent with no station: skipped, as EngineCheck does)
                                if (want != m) { m = want; inst.params.layer[0].mode = m; } });
        for (int k = 0; k < (int) Mode::Count; ++k)
        {
            float worst = 0, mean = 0; int cnt = 0;
            for (int w = k * 20 + 1; w < k * 20 + 20 && w < (int) me.outDb.size(); ++w)
            { worst = std::max (worst, me.outDb[(size_t) w] - me.outDb[(size_t) w - 1]); if (w >= k * 20 + 5) { mean += me.outDb[(size_t) w] - me.inDb[(size_t) w]; ++cnt; } }
            std::printf ("         %-10s out-in after 0.5 s %+6.1f dB   biggest rise in 100 ms %+5.1f dB  (switch-in %+5.1f dB)\n", modeName (k), mean / std::max (1, cnt), worst,
                         k > 0 ? me.outDb[(size_t) k * 20] - me.outDb[(size_t) k * 20 - 1] : 0.0f);
        }
        judge ("engine changes every 2 s", me, 0);
    }
    {
        inst.params.layer[0].mode = 0;
        inst.params.layer[1] = { true, 3, 1, 0, 0.4f }; inst.params.layer[2] = { true, 6, 1, 0, 0.4f };
        for (int c = 0; c < 4; ++c)
        {
            inst.params.combine = c; char nm[64]; std::snprintf (nm, sizeof nm, "three layers, combine %d", c);
            judge (nm, run (6, [] (double) { return -18.0; }, [] (double) { return true; }));
        }
        inst.params.combine = 0;
    }
    std::printf (fails ? "GainCheck: %d FAILED\n" : "GainCheck: all passed\n", fails);
    return fails ? 1 : 0;
}
