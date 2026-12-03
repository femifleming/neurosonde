#include "../Source/Core.h"
#include "TestDir.h"
#include <cstdio>
#include <iterator>
#include <fstream>
#include <chrono>
#include <random>
#include <functional>
using namespace ns;
static int fails = 0;
#define CHECK(c, ...) do { std::printf ((c) ? "  ok   " : "  FAIL "); std::printf (__VA_ARGS__); std::printf ("\n"); if (! (c)) ++fails; } while (0)
int main()
{
    auto brain = std::make_shared<Brain> (testDir ("ns_core_test"));
    brain->settings.intensive = true;
    Instance inst (brain);
    const int B = 256; const double sr = 48000;
    inst.prepare (sr, B);
    inst.setNotes ("warm dusty warehouse, golden light, slow drift");
    // a little piece: a melody of tones with noise breaths
    auto music = [] (int64_t i) {
        const double t = i / 48000.0; const int note = (int) (t * 2) % 5; const double f = 220 * std::pow (2.0, (std::array<int, 5> { 0, 3, 7, 10, 12 }[(size_t) note]) / 12.0);
        const double env = std::exp (-std::fmod (t, 0.5) * 3);
        return (float) (0.3 * env * (std::sin (2 * M_PI * f * t) + 0.3 * std::sin (4 * M_PI * f * t)) + 0.01 * std::sin (t * 1e5));
    };
    std::vector<float> L (B), R (B), oL (B), oR (B);
    int64_t pos = 0;
    auto run = [&] (double seconds, bool withInput, double* peak = nullptr, double* rms = nullptr, double* cpu = nullptr)
    {
        double e = 0, pk = 0; int64_t cnt = 0; bool finite = true;
        const auto t0 = std::chrono::steady_clock::now();
        for (int64_t k = 0; k < (int64_t) (seconds * sr / B); ++k)
        {
            for (int i = 0; i < B; ++i) L[(size_t) i] = R[(size_t) i] = withInput ? music (pos + i) : 0.0f;
            pos += B;
            inst.process (L.data(), R.data(), oL.data(), oR.data(), B);
            for (int i = 0; i < B; ++i) { if (! std::isfinite (oL[(size_t) i])) finite = false; e += oL[(size_t) i] * oL[(size_t) i]; pk = std::max (pk, (double) std::abs (oL[(size_t) i])); ++cnt; }
        }
        const double el = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
        if (peak) *peak = pk; if (rms) *rms = std::sqrt (e / std::max<int64_t> (1, cnt)); if (cpu) *cpu = el / seconds;
        return finite;
    };
    inst.params.layer[0] = { true, 0, 1, 0, 0.3f };
    run (20, true);
    brain->trainFor (200);
    CHECK (brain->stats.vaeSteps > 100, "learned while playing: %llu steps, recon %.3f, corpus units %d", (unsigned long long) brain->stats.vaeSteps.load(), brain->stats.recon.load(), inst.telemetry().corpusUnits);
    for (int m = 0; m < (int) Mode::Count; ++m)
    {
        inst.params.layer = {}; inst.params.layer[0] = { true, m, 1, 0, 0.4f }; inst.params.combine = 0;
        double pk, rms, cpu;
        const bool fin = run (3, true, &pk, &rms, &cpu);
        CHECK (fin && rms > 1e-4 && pk < 4, "%-10s rms %.4f peak %.2f  cpu %.1f%% of real time", modeName (m), rms, pk, cpu * 100);
    }
    // dreaming without input
    inst.params.layer = {}; inst.params.layer[0] = { true, 0, 1, 0, 0.3f }; inst.params.lucid = 0.0f;
    double pk, rms, cpu; run (4, false, &pk, &rms, &cpu);
    CHECK (rms > 1e-4, "dreams on after the input stops (rms %.4f)", rms);
    // combining: stack / morph / merge / imprint with three layers
    for (int c = 0; c < 4; ++c)
    {
        inst.params.layer = {};
        inst.params.layer[0] = { true, 0, 1, -0.3f, 0.3f }; inst.params.layer[1] = { true, 3, 1, 0.3f, 0.5f }; inst.params.layer[2] = { true, 6, 1, 0, 0.4f };
        inst.params.combine = c; inst.params.morphSource = 3; inst.params.morphRate = 0.5f; inst.params.lucid = 0.6f;
        const bool fin = run (3, true, &pk, &rms, &cpu);
        CHECK (fin && rms > 1e-4 && pk < 4, "%-7s harmonic + grains + strings: rms %.4f, cpu %.1f%%", combineName (c), rms, cpu * 100);
    }
    // ---- dynamics on a trained brain: an input 12 dB quieter comes out about 12 dB quieter when lucid (the decoder alone
    // squeezed it to ~7.5 dB, the acceptance suite heard); dreaming keeps what it decodes
    {
        const Params keep = inst.params;
        inst.params.layer = {}; inst.params.layer[0] = { true, 0, 1, 0, 0.3f }; inst.params.combine = 0; inst.params.nebula = 0;
        inst.params.learn = false; inst.params.lucid = 0.7f; inst.params.drift = 0.1f;
        double ph = 0;
        auto saw = [&] (double seconds, float amp)
        {
            double e = 0; int64_t cnt = 0; const int64_t blocks = (int64_t) (seconds * sr / B);
            for (int64_t k = 0; k < blocks; ++k)
            {
                for (int i = 0; i < B; ++i) { double v = 0; for (int h = 1; h <= 30; ++h) v += std::sin (h * ph) / h; ph += 2 * M_PI * 220 / sr; L[(size_t) i] = R[(size_t) i] = (float) (amp * 0.55 * v); }
                inst.process (L.data(), R.data(), oL.data(), oR.data(), B);
                if (k >= blocks / 3) for (int i = 0; i < B; ++i) { e += 0.5 * (oL[(size_t) i] * oL[(size_t) i] + oR[(size_t) i] * oR[(size_t) i]); ++cnt; }
            }
            return 10 * std::log10 (e / std::max<int64_t> (1, cnt) + 1e-20);
        };
        const double a = saw (3, 0.3f), b2 = saw (3, 0.3f * 0.2512f);
        const bool netDrives = inst.telemetry().netDrives;
        CHECK (netDrives && std::abs ((b2 - a) + 12) < 4, "lucid (%.2f), the network driving: input -12 dB -> output %+.1f dB (%.1f -> %.1f dBFS)", inst.telemetry().lucidMix, b2 - a, a, b2);
        inst.params = keep;
    }
    // ---- spatial: two timbres, each with its own stereo image; the spatial network should learn which goes with which
    {
        auto b2 = std::make_shared<Brain> (testDir ("ns_spat_test")); b2->settings.intensive = true;
        Instance s2 (b2); s2.prepare (sr, B); s2.params.layer[0] = { true, 0, 1, 0, 0.3f };
        std::mt19937 rng (4); std::normal_distribution<float> nd;
        int64_t p2 = 0;
        auto feed = [&] (double seconds)
        {
            for (int64_t k = 0; k < (int64_t) (seconds * sr / B); ++k)
            {
                const bool low = ((p2 / 48000) % 2) == 0;   // alternate each second
                for (int i = 0; i < B; ++i)
                {
                    const double t = (p2 + i) / sr;
                    if (low) { const float x = 0.3f * (float) std::sin (2 * M_PI * 110 * t); L[(size_t) i] = x; R[(size_t) i] = 0.1f * x; }           // dark tone, left, narrow
                    else { L[(size_t) i] = 0.15f * nd (rng); R[(size_t) i] = 0.15f * nd (rng); }                                                   // bright noise, wide
                }
                p2 += B;
                s2.process (L.data(), R.data(), oL.data(), oR.data(), B);
            }
        };
        feed (40); b2->trainFor (3000); feed (20); b2->trainFor (3000);
        // probe: ask what the network predicts while each kind is playing
        auto probe = [&] (bool low)
        {
            p2 = low ? 0 : 48000; float bal = 0, wid = 0; int n = 0;
            for (int k = 0; k < 150; ++k)
            {
                for (int i = 0; i < B; ++i) { const double t = (p2 + i) / sr; if (low) { const float x = 0.3f * (float) std::sin (2 * M_PI * 110 * t); L[(size_t) i] = x; R[(size_t) i] = 0.1f * x; } else { L[(size_t) i] = 0.15f * nd (rng); R[(size_t) i] = 0.15f * nd (rng); } }
                p2 = (low ? 0 : 48000) + ((k + 1) * B) % 40000;   // continuous audio, staying in the same kind
                s2.process (L.data(), R.data(), oL.data(), oR.data(), B);
                if (k > 50) { const auto t = s2.telemetry(); bal += t.spatPred[19]; wid += t.spatPred[20]; ++n; }
            }
            return std::pair<float, float> { bal / n, wid / n };
        };
        s2.params.lucid = 1.0f; s2.params.drift = 0.0f;   // follow the input exactly while probing
        const auto lo = probe (true), hi = probe (false);
        const auto tel = s2.telemetry();
        CHECK (b2->stats.spatCoverage > 0.45f && b2->stats.spatCoverage < 0.95f, "spatial σ is calibrated on held-out frames: %.0f%% inside ±1σ (Gaussian: 68%%), held-out NLL %.2f", b2->stats.spatCoverage * 100.0f, b2->stats.spatValNll.load());
        CHECK (tel.spatSteps > 100, "spatial network trained (%llu steps, NLL %.2f)", (unsigned long long) tel.spatSteps, b2->stats.spatNll.load());
        CHECK (lo.first > hi.first + 0.2f && hi.second > lo.second + 0.3f,
               "it learned which image goes with which timbre: tone → azimuth %+.2f diffuseness %.2f (measured +0.84, 0), noise → azimuth %+.2f diffuseness %.2f (true 0, ≈1)", lo.first, lo.second, hi.first, hi.second);
        // spatial render: 7th-order AmbiX and binaural, finite and non-silent
        for (int fmt : { 0, 1 })
        {
            s2.params.spatial = true; s2.params.order = 7; s2.params.format = fmt;
            const int nOut = fmt == 0 ? 64 : 2;
            std::vector<std::vector<float>> o ((size_t) nOut, std::vector<float> ((size_t) B)); std::vector<float*> op; for (auto& v : o) op.push_back (v.data());
            s2.setSpatialOutput (op.data(), nOut);
            double e = 0; bool fin = true; const auto t0 = std::chrono::steady_clock::now();
            for (int k = 0; k < 400; ++k)
            {
                for (int i = 0; i < B; ++i) L[(size_t) i] = R[(size_t) i] = 0.2f * (float) std::sin (i * 0.05);
                s2.process (L.data(), R.data(), oL.data(), oR.data(), B);
                for (auto& v : o) for (float x : v) { if (! std::isfinite (x)) fin = false; e += x * x; }
            }
            const double cpu = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count() / (400.0 * B / sr);
            CHECK (fin && e > 1e-3, "%s order 7: finite, energy %.2f, cpu %.1f%%", fmt == 0 ? "ambix" : "binaural", e, cpu * 100);
            s2.setSpatialOutput (nullptr, 0);
        }
    }
    // ---- Neurogrande's room: the input's room recreated (measured, then learned), the sources never still
    {
        const std::string dir = testDir ("ns_core_test_room");
        uint64_t stepsBefore = 0, roomBefore = 0;
        {
            auto br = std::make_shared<Brain> (dir); br->settings.intensive = true;
            Instance sp (br); sp.prepare (sr, B);
            sp.params.spatial = true; sp.params.order = 3; sp.params.format = 1;   // binaural
            sp.params.layer[0] = { true, 0, 1, 0, 0.3f };
            std::vector<std::vector<float>> o (2, std::vector<float> ((size_t) B)); std::vector<float*> op { o[0].data(), o[1].data() };
            sp.setSpatialOutput (op.data(), 2);
            // a reverberant input: tones through a 1.2 s stereo room (exponential noise tails, decorrelated)
            std::mt19937 rr (3); std::normal_distribution<float> nd2;
            const int irLen = (int) (sr * 1.6);
            std::vector<float> irL ((size_t) irLen), irR ((size_t) irLen);
            const float kk = std::log (1000.0f) / (1.2f * (float) sr);
            for (int i = 0; i < irLen; ++i) { const float e = std::exp (-kk * i) * 0.12f; irL[(size_t) i] = nd2 (rr) * e; irR[(size_t) i] = nd2 (rr) * e; }
            irL[0] = irR[0] = 1;
            std::vector<float> histL ((size_t) irLen, 0.0f); int hp = 0;
            auto play = [&] (double seconds, float roomLearn, float wander, std::vector<float>* azTrace)
            {
                sp.params.roomLearn = roomLearn; sp.params.wander = wander;
                for (int64_t k = 0; k < (int64_t) (seconds * sr / B); ++k)
                {
                    for (int i = 0; i < B; ++i)
                    {
                        const int64_t t = k * B + i; const double tt = t / sr;
                        const float x = (std::fmod (tt, 1.5) < 0.15) ? 0.4f * (float) std::sin (2 * M_PI * 330 * tt) : 0.0f;   // a short tone every 1.5 s
                        histL[(size_t) hp] = x;
                        // the room (sparse convolution: the direct sound + every 16th tap of the tail is enough for a test)
                        float l = 0, r = 0;
                        for (int q = 0; q < irLen; q += 16) { const float h = histL[(size_t) ((hp - q + irLen) % irLen)]; if (h != 0) { l += h * irL[(size_t) q] * (q ? 4.0f : 1.0f); r += h * irR[(size_t) q] * (q ? 4.0f : 1.0f); } }
                        hp = (hp + 1) % irLen;
                        L[(size_t) i] = l; R[(size_t) i] = r;
                    }
                    sp.process (L.data(), R.data(), oL.data(), oR.data(), B);
                    if (azTrace && k % 10 == 0) azTrace->push_back (sp.telemetry().sources[0].az);
                }
            };
            play (25.0, 1.0f, 0.3f, nullptr);
            auto t = sp.telemetry();
            CHECK (t.roomValid && std::abs (t.roomIn[0] - 1.2f) / 1.2f < 0.35, "the input's room is measured: rt60 %.2f s (true 1.2 s), clarity %.1f dB, size %.1f m", t.roomIn[0], t.roomIn[5], t.roomIn[11]);
            CHECK (std::abs (t.roomRt60Now - t.roomPred[0]) / std::max (0.1f, t.roomPred[0]) < 0.25 && t.roomRt60Now > 0.6f,
                   "learn the room 100%%: the renderer's rt60 follows it (%.2f s, network %.2f s, %llu room steps)", t.roomRt60Now, t.roomPred[0], (unsigned long long) t.roomSteps);
            play (4.0, 0.0f, 0.3f, nullptr);
            t = sp.telemetry();
            const float knobRt = 0.2f * std::pow (40.0f, sp.params.roomDecay);
            CHECK (std::abs (t.roomRt60Now - knobRt) / knobRt < 0.1f, "learn the room 0%%: the knobs set it (rt60 %.2f s, knob %.2f s)", t.roomRt60Now, knobRt);
            // never still: the sources keep moving with the wander, even at wander 0 (the floor)
            for (float w : { 0.6f, 0.0f })
            {
                std::vector<float> az; play (6.0, 0.5f, w, &az);
                double mv = 0; for (size_t q = 1; q < az.size(); ++q) mv += std::abs (std::remainder (az[q] - az[q - 1], 2 * M_PI));
                CHECK (mv > 0.05, "wander %.1f: layer 1 travels %.2f rad in 6 s (never still)", w, mv);
            }
            t = sp.telemetry(); roomBefore = t.roomSteps;
            stepsBefore = br->stats.vaeSteps; sp.setSpatialOutput (nullptr, 0);
        }
        // the room network is saved with the brain (a trailer) and comes back
        {
            auto br = std::make_shared<Brain> (dir);
            CHECK (br->stats.roomSteps.load() > 0 && br->stats.roomSteps.load() + 50 >= roomBefore, "the room network is saved and loaded (%llu steps)", (unsigned long long) br->stats.roomSteps.load());
        }
        // a brain file from before the room network (no trailer) still loads, with a fresh room network
        {
            const auto path = dir + "/brain.nsb";
            std::ifstream in (path, std::ios::binary); std::string bytes ((std::istreambuf_iterator<char> (in)), {}); in.close();
            const auto at = bytes.rfind ("ROOM");
            CHECK (at != std::string::npos, "the brain file carries the room trailer");
            if (at != std::string::npos) { std::ofstream out (path, std::ios::binary | std::ios::trunc); out.write (bytes.data(), (std::streamsize) at); }
            auto br = std::make_shared<Brain> (dir);
            CHECK (br->stats.vaeSteps.load() + 50 >= stepsBefore && br->stats.roomSteps.load() == 0, "an older brain file loads: %llu network steps kept, room network fresh", (unsigned long long) br->stats.vaeSteps.load());
        }
    }
    // ---- the radio, dry: what is handed in reaches the output as it is (below the ceiling: only the limiter's delay)
    {
        auto bd = std::make_shared<Brain> (testDir ("ns_core_test_dry"));
        Instance in (bd); in.prepare (sr, B); in.params.mix = 0; in.params.autoGain = false;
        std::vector<float> dry (B), zl (B, 0.0f), zr (B, 0.0f), ol (B), orr (B), got, want;
        for (int k = 0; k < 400; ++k)
        {
            for (int i = 0; i < B; ++i) dry[(size_t) i] = 0.3f * (float) std::sin ((k * B + i) * 2 * M_PI * 440 / sr);
            in.setDryAdd (dry.data(), dry.data(), 1.0f);
            in.process (zl.data(), zr.data(), ol.data(), orr.data(), B);
            if (k > 100) { got.insert (got.end(), ol.begin(), ol.end()); want.insert (want.end(), dry.begin(), dry.end()); }
        }
        const int lat = in.latencySamples(); double err = 0, ref = 0;
        for (size_t i = (size_t) lat; i < got.size(); ++i) { const double d = got[i] - want[i - (size_t) lat]; err += d * d; ref += want[i - (size_t) lat] * (double) want[i - (size_t) lat]; }
        CHECK (err / ref < 1e-4, "the radio, dry: it reaches the output as it is (error %.1e, %d samples' look-ahead)", err / ref, lat);
    }
    // ---- Neurogrande's levels: a source in front plays at the level it was given; dry / wet 0 is the input; auto gain
    //      brings what the scene makes (distance, room, decoder) to the input's loudness
    {
        auto bl = std::make_shared<Brain> (testDir ("ns_core_test_space_level"));
        auto melody = [] (int64_t i, int ch) { const double t = i / 48000.0; const double f = 220 * std::pow (2.0, ((int) (t * 2) % 4) * 3 / 12.0);
                                              return (float) (0.25 * std::exp (-std::fmod (t, 0.5) * 2) * (std::sin (2 * M_PI * f * t) + 0.4 * std::sin (2 * M_PI * (ch ? 3.01 : 2.0) * f * t))); };
        // (fmt -1: the stereo build). Returns the loudness (dB, 0.5 (l² + r²) of the first pair; W for ambix) of the last 2 s
        auto play = [&] (int fmt, int nOut, double seconds, const std::function<void (Instance&)>& set, std::vector<std::vector<float>>* keep, double* inDb)
        {
            Instance in (bl); in.prepare (sr, B); in.params.learn = false; in.params.nebula = 0;
            in.params.layer[0] = { true, 0, 1, 0, 0.3f };
            if (fmt >= 0) { in.params.spatial = true; in.params.order = 3; in.params.format = fmt; }
            if (set) set (in);
            std::vector<std::vector<float>> o ((size_t) std::max (2, nOut), std::vector<float> ((size_t) B)); std::vector<float*> op; for (auto& v : o) op.push_back (v.data());
            if (fmt >= 0) in.setSpatialOutput (op.data(), nOut);
            if (keep) keep->assign ((size_t) std::max (2, nOut), {});
            const int64_t nb = (int64_t) (seconds * sr / B), from = nb - (int64_t) (2 * sr / B);
            double e = 0, ei = 0; int64_t cnt = 0;
            std::vector<float> l (B), r (B);
            for (int64_t k = 0; k < nb; ++k)
            {
                for (int i = 0; i < B; ++i) { l[(size_t) i] = melody (k * B + i, 0); r[(size_t) i] = melody (k * B + i, 1); }
                in.process (l.data(), r.data(), op[0], op[1], B);
                if (keep) for (size_t c = 0; c < o.size(); ++c) (*keep)[c].insert ((*keep)[c].end(), o[c].begin(), o[c].end());
                if (k >= from) for (int i = 0; i < B; ++i)
                {
                    e += fmt == 0 ? o[0][(size_t) i] * (double) o[0][(size_t) i] : 0.5 * (o[0][(size_t) i] * (double) o[0][(size_t) i] + o[1][(size_t) i] * (double) o[1][(size_t) i]);
                    ei += 0.5 * (l[(size_t) i] * (double) l[(size_t) i] + r[(size_t) i] * (double) r[(size_t) i]); ++cnt;
                }
            }
            if (fmt >= 0) in.setSpatialOutput (nullptr, 0);
            if (inDb) *inDb = 10 * std::log10 (ei / (double) cnt + 1e-30);
            return 10 * std::log10 (e / (double) cnt + 1e-30);
        };
        auto neutral = [] (Instance& in) { auto& p = in.params; p.early = 0; p.late = 0; p.wander = 0; p.follow = 0; p.distance = 2.0f;   /* the reference distance: unity */  p.orbit = 0; p.span = 0; p.elevSpan = 0; p.layerSpread = 0; p.roomLearn = 0; };
        double inDb = 0;
        const double ref = play (-1, 2, 5, {}, nullptr, &inDb);
        const double st = play (2, 2, 5, neutral, nullptr, nullptr), bi = play (1, 2, 5, neutral, nullptr, nullptr);
        CHECK (std::abs (st - ref) < 1.5 && std::abs (bi - ref) < 1.5, "neurogrande level: a layer in front, at the default 2 m, no room, plays where neurosonde's does (stereo %+.1f dB, binaural %+.1f dB against %.1f dBFS; input %.1f)", st - ref, bi - ref, ref, inDb);
        // auto gain with the scene as it comes (binaural, 2 m, the room): the output at the input's loudness
        const double ag = play (1, 2, 10, [] (Instance& in) { in.params.layer[0].level = 0.25f; in.params.autoGain = true; }, nullptr, &inDb);
        CHECK (std::abs (ag - inDb) < 2.0, "neurogrande auto gain: the scene's output (distance and room included) comes to the input's loudness (%.1f dBFS against %.1f)", ag, inDb);
        // dry / wet 0: the input as it is, delayed only by the limiter (stereo, binaural and the speakers' front pair)
        for (auto [fmt, n] : { std::pair { 2, 2 }, std::pair { 1, 2 }, std::pair { 3, 4 }, std::pair { 4, 6 } })
        {
            std::vector<std::vector<float>> o; int la = 0;
            play (fmt, n, 2, [&] (Instance& in) { in.params.mix = 0; la = in.latencySamples(); }, &o, nullptr);
            double err = 0, rest = 0;
            for (size_t i = (size_t) la + 1000; i < o[0].size(); ++i)
            {
                err = std::max (err, (double) std::abs (o[0][i] - melody ((int64_t) (i - (size_t) la), 0)));
                err = std::max (err, (double) std::abs (o[1][i] - melody ((int64_t) (i - (size_t) la), 1)));
                for (int c = 2; c < n; ++c) rest = std::max (rest, (double) std::abs (o[(size_t) c][i]));
            }
            CHECK (err == 0 && rest == 0, "neurogrande dry / wet 0, %s: the input comes out unchanged, %d samples late (max error %.2g, other channels %.2g)", fmt == 1 ? "binaural" : fmt == 2 ? "stereo" : fmt == 3 ? "quad" : "5.1", la, err, rest);
        }
        {   // ambix: the input encoded plainly, a stereo pair at ±30° in front, each side at half (W = the mid)
            std::vector<std::vector<float>> o; int la = 0;
            play (0, 16, 2, [&] (Instance& in) { in.params.mix = 0; la = in.latencySamples(); }, &o, nullptr);
            const auto yl = ambi::sh ((float) M_PI / 6, 0, 3), yr = ambi::sh (-(float) M_PI / 6, 0, 3);
            double err = 0;
            for (size_t i = (size_t) la + 1000; i < o[0].size(); ++i)
                for (int c = 0; c < 16; ++c)
                    err = std::max (err, (double) std::abs (o[(size_t) c][i] - 0.5f * (yl[(size_t) c] * melody ((int64_t) (i - (size_t) la), 0) + yr[(size_t) c] * melody ((int64_t) (i - (size_t) la), 1))));
            CHECK (err < 1e-6, "neurogrande dry / wet 0, ambix: the input encoded as a stereo pair at ±30° in front, W its mid (max error %.2g)", err);
        }
    }
    // ---- Neurogrande: live weather as a spatial tool
    {
        auto bw = std::make_shared<Brain> (testDir ("ns_core_test_wxspace"));
        auto make = [&] (float ws, float windDir, float wind, float cloud, float vis, float rain)
        {
            auto in = std::make_unique<Instance> (bw); in->prepare (sr, B);
            in->params.spatial = true; in->params.order = 3; in->params.format = 1; in->params.layer[0] = { true, 0, 1, 0, 0.3f };
            in->params.wander = 0; in->params.follow = 0; in->params.orbit = 0;
            in->params.wxSpace = ws; in->params.wxWindDir = windDir; in->params.wxWind = wind; in->params.wxCloud = cloud; in->params.wxVis = vis; in->params.wxRain = rain;
            return in;
        };
        std::vector<std::vector<float>> o (2, std::vector<float> ((size_t) B)); std::vector<float*> op { o[0].data(), o[1].data() };
        auto run = [&] (Instance& in, double seconds, std::vector<float>* az)
        {
            in.setSpatialOutput (op.data(), 2);
            for (int64_t k = 0; k < (int64_t) (seconds * sr / B); ++k)
            {
                for (int i = 0; i < B; ++i) L[(size_t) i] = R[(size_t) i] = 0.2f * (float) std::sin ((k * B + i) * 0.03);
                in.process (L.data(), R.data(), oL.data(), oR.data(), B);
                if (az && k % 8 == 0) az->push_back (in.telemetry().sources[0].az);
            }
            in.setSpatialOutput (nullptr, 0);
        };
        auto meanAz = [] (const std::vector<float>& v) { double c = 0, s2 = 0; for (size_t i = v.size() / 2; i < v.size(); ++i) { c += std::cos (v[i]); s2 += std::sin (v[i]); } return std::atan2 (s2, c); };
        // one instance, before and after the wind rises (two instances would each place their sources their own way)
        auto east = make (0, 0, 0, 0, 1, 0);
        std::vector<float> a0, a1; run (*east, 12, &a0);
        east->params.wxSpace = 1; east->params.wxWindDir = 0.25f;
        run (*east, 12, &a1);
        const double turn = std::remainder (meanAz (a1) - meanAz (a0), 2 * M_PI);
        const float yaw = east->telemetry().wxYawNow;
        CHECK (std::abs (std::remainder (yaw + M_PI / 2, 2 * M_PI)) < 0.05, "weather -> space: an east wind turns the scene %.1f deg (the sound comes from the east: -90)", yaw * 180 / M_PI);
        // (the sources also move on their own, with the network: the scene's turn above is exact; here only that they follow it east)
        // (reported, not checked: the sources also move with the network, differently on every machine; the scene's turn
        // above is the exact measure of the wind)
        std::printf ("  info weather -> space: the sources' mean direction moved %.0f deg (their own movement included)\n", turn * 180 / M_PI);
        auto windy = make (1, 0.25f, 1, 0, 1, 0); std::vector<float> a2;
        // (1.3) the spin measured exactly: the scene's orbit phase, which the wind's speed turns at 0.1 rev/s at full wind.
        // (It used to be inferred from the sources' directions, which also move with the network: on a slower CI runner
        // their own movement came out as large as the spin.)
        run (*windy, 4, nullptr); const float o0 = windy->telemetry().orbitNow; run (*windy, 4, &a2); const float o1 = windy->telemetry().orbitNow;
        const float c0 = east->telemetry().orbitNow; run (*east, 4, nullptr); const float c1 = east->telemetry().orbitNow;
        const double spin = o1 - o0, calm = c1 - c0, want = 0.1 * 2 * M_PI * 4;
        CHECK (std::abs (spin - want) < 0.05 * want && std::abs (calm) < 1e-3, "weather -> space: a strong wind spins the scene (%.2f rad in 4 s, %.2f expected; calm %.3f)", spin, want, calm);
        auto net = [] (const std::vector<float>& v) { double sum = 0; for (size_t q = v.size() / 2 + 1; q < v.size(); ++q) sum += std::remainder (v[q] - v[q - 1], 2 * M_PI); return std::abs (sum); };
        std::printf ("  info weather -> space: the sources' own net turn in the wind %.2f rad (their movement with the network included)\n", net (a2));
        auto foggy = make (1, 0.25f, 0, 1, 0, 1); run (*foggy, 4, nullptr);
        const auto tf = foggy->telemetry(), tc = east->telemetry();
        CHECK (tf.sources[0].dist > tc.sources[0].dist * 1.5f, "weather -> space: cloud and fog push the sources away (%.1f m against %.1f m)", tf.sources[0].dist, tc.sources[0].dist);
        CHECK (tf.roomRt60Now > tc.roomRt60Now * 1.2f, "weather -> space: rain makes the room longer (rt60 %.2f s against %.2f s)", tf.roomRt60Now, tc.roomRt60Now);
    }
    // ---- the ear tones' pitch tracking of the input, end to end through the instance (YIN per hop, gate, median, hold)
    {
        auto b2 = std::make_shared<Brain> (testDir ("ns_core_test_ear"));
        Instance s3 (b2); s3.prepare (sr, B);
        s3.params.layer[0].on = true; s3.params.layer[0].mode = (int) Mode::EarTones;
        for (int k = 1; k < Synth::kLayers; ++k) s3.params.layer[(size_t) k].on = false;
        s3.params.earTrack = 1; s3.params.earHold = true; s3.params.gateDb = -60;
        double ph = 0; int64_t n = 0;
        auto feed = [&] (double seconds, std::function<float (double)> hzAt, float amp)
        {
            for (int64_t k = 0; k < (int64_t) (seconds * sr / B); ++k)
            {
                for (int i = 0; i < B; ++i) { const double t = (double) (n + i) / sr; const float hz = hzAt (t); ph += 2 * M_PI * hz / sr;
                    L[(size_t) i] = R[(size_t) i] = amp * (float) (std::sin (ph) + 0.5 * std::sin (2 * ph) + 0.25 * std::sin (3 * ph)); }
                n += B; s3.process (L.data(), R.data(), oL.data(), oR.data(), B);
            }
        };
        feed (1.0, [] (double) { return 196.0f; }, 0.3f);
        const float a = s3.earTracked.load();
        feed (1.0, [] (double) { return 294.0f; }, 0.3f);
        const float b = s3.earTracked.load();
        CHECK (std::abs (1200 * std::log2 (a / 196)) < 15 && std::abs (1200 * std::log2 (b / 294)) < 15, "the instance tracks the input: 196 Hz -> %.1f, 294 Hz -> %.1f", a, b);
        // a gliding input is followed
        feed (1.0, [] (double t) { return (float) (220 * std::pow (2.0, std::fmod (t, 1.0))); }, 0.3f);
        CHECK (s3.earTracked.load() > 220 && s3.earTracked.load() < 460, "a glide is followed (now %.1f Hz)", s3.earTracked.load());
        // silence: held, then released when hold is off
        feed (0.5, [] (double) { return 300.0f; }, 0.3f);
        const float before = s3.earTracked.load();
        feed (0.5, [] (double) { return 300.0f; }, 0.0f);
        CHECK (std::abs (s3.earTracked.load() - before) < 1 && before > 0, "silence: the pitch is held (%.1f Hz)", s3.earTracked.load());
        s3.params.earHold = false; feed (0.3, [] (double) { return 300.0f; }, 0.0f);
        CHECK (s3.earTracked.load() == 0, "silence without hold: nothing to track");
        // transpose applies to the tracked pitch
        s3.params.earHold = true; s3.params.transpose = 12; feed (1.0, [] (double) { return 200.0f; }, 0.3f);
        CHECK (std::abs (1200 * std::log2 (s3.earTracked.load() / 400)) < 15, "transpose +12 st: 200 Hz in -> %.1f Hz tracked", s3.earTracked.load());
        s3.params.transpose = 0;
        // noise is not a pitch: the confidence gate holds the last one
        { std::mt19937 rn (5); std::normal_distribution<float> nd2;
          for (int k = 0; k < (int) (sr / B); ++k) { for (int i = 0; i < B; ++i) L[(size_t) i] = R[(size_t) i] = 0.3f * nd2 (rn); s3.process (L.data(), R.data(), oL.data(), oR.data(), B); } }
        CHECK (std::abs (1200 * std::log2 (s3.earTracked.load() / 200)) < 15, "noise does not move the tracked pitch (%.1f Hz)", s3.earTracked.load());
    }
    std::printf (fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails;
}
