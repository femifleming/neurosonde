// SlowCheck: (1.3) the slow dreamer and the autonomous ecology.
//   SlowCheck [--minutes m]   (the ecology's long run, default 60 minutes of audio with no input; or NS_SLOW_MINUTES)
//
//   1. the slow dreamer learns from an AABA piece played with a host clock at 120 bpm; its loss falls
//   2. on a fresh pass of the piece (never heard), its prediction of each beat's summary against "repeat the last one",
//      overall, at the section boundaries and inside the sections; and with the clock taken away
//   3. leading the dream: with no input and the host playing, does the dream follow the form (lead 1 vs lead 0)?
//   4. host sync: a simulated playhead at 137 bpm; every beat closes on the beat; relocation; the free tempo when stopped
//   5. the ecology: an hour with no input — SOM coverage over time, level, silence, non-finite, CPU — and the same
//      instrument dreaming without the ecology for comparison
//   6. the brain file: with the slow dreamer's trailer, without it (an older file), with a damaged one
#include "../Source/Core.h"
#include "TestDir.h"
#include <cstdio>
#include <chrono>
#include <set>
using namespace ns;
static int fails = 0;
#define CHECK(c, ...) do { std::printf ((c) ? "  ok   " : "  FAIL "); std::printf (__VA_ARGS__); std::printf ("\n"); std::fflush (stdout); if (! (c)) ++fails; } while (0)
#define INFO(...) do { std::printf ("       "); std::printf (__VA_ARGS__); std::printf ("\n"); std::fflush (stdout); } while (0)

static constexpr double kSr = 48000, kBeat = 24000;   // 120 bpm

/** an AABA piece: each section one phrase (4 bars of 4 beats), the form four phrases. A: a bright arpeggio, a note a
    beat (C E G C'); B: a dark drone with noise breaths on the off-beats */
struct Piece
{
    uint32_t seed; double ph = 0, ph2 = 0; float lp = 0;
    explicit Piece (uint32_t s) : seed (s) {}
    float noise() { seed = seed * 1664525u + 1013904223u; return (float) ((seed >> 8) & 0xffff) / 32768.0f - 1.0f; }
    float next (int64_t i)
    {
        const int64_t beat = (int64_t) ((double) i / kBeat); const double tb = ((double) i - (double) beat * kBeat) / kSr;
        const int phrase = (int) ((beat / 16) % 4), bb = (int) (beat % 4);
        const float n = noise();
        if (phrase != 2)
        {
            static const int st[4] = { 0, 4, 7, 12 };
            ph += 2 * M_PI * 523.25 * std::pow (2.0, st[bb] / 12.0) / kSr;
            const double env = 0.3 + 0.7 * std::exp (-tb * 5);
            return (float) (0.22 * env * (std::sin (ph) + 0.4 * std::sin (2 * ph) + 0.2 * std::sin (3 * ph)) + 0.002 * n);
        }
        ph2 += 2 * M_PI * 98.0 / kSr;
        lp += 0.08f * (n - lp);
        const double breath = (bb % 2) ? 0.7 * std::exp (-tb * 3) : 0.08;
        return (float) (0.16 * (std::sin (ph2) + 0.5 * std::sin (2 * ph2)) + breath * lp * 1.5);
    }
};

static float dbOf (double ms) { return (float) (10 * std::log10 (ms + 1e-20)); }

int main (int argc, char** argv)
{
    double ecoMinutes = 60;
    if (const char* e = std::getenv ("NS_SLOW_MINUTES")) ecoMinutes = std::atof (e);   // (CI: shorter)
    for (int i = 1; i < argc; ++i) if (std::string (argv[i]) == "--minutes" && i + 1 < argc) ecoMinutes = std::atof (argv[++i]);
    const int B = 256;
    std::vector<float> L (B), R (B), oL (B), oR (B);
    const char* notes = "an arpeggio in a bright room, then the dark drone breathing";

    // ---- 1. learning the piece ---------------------------------------------------------------------------------------
    std::printf ("the slow dreamer learns an AABA piece (host clock, 120 bpm)\n");
    auto brain = std::make_shared<Brain> (testDir ("ns_slow_test"));
    brain->settings.intensive = true;
    auto inst = std::make_unique<Instance> (brain);
    inst->prepare (kSr, B); inst->setNotes (notes);
    inst->params.layer[0] = { true, 0, 1, 0, 0.3f };
    inst->params.slowLead = 0; inst->params.lucid = 0.9f;
    Piece pc (1); int64_t pos = 0;
    auto feed = [&] (Instance& in, Piece& p, double secs, bool clock = true)
    {
        for (int64_t k = 0; k < (int64_t) (secs * kSr / B); ++k)
        {
            for (int i = 0; i < B; ++i) L[(size_t) i] = R[(size_t) i] = p.next (pos + i);
            HostClock hc; hc.valid = clock; hc.playing = clock; hc.ppq = (double) pos / kBeat; hc.bpm = 120; hc.beatsPerBar = 4;
            in.setHostClock (hc);
            in.process (L.data(), R.data(), oL.data(), oR.data(), B);
            pos += B;
        }
    };
    feed (*inst, pc, 480);                       // 8 minutes: 960 beats, 15 forms
    brain->trainFor (1500);
    brain->settings.frozen = true;               // (the encoder holds still from here: the slow dreamer is measured alone)
    brain->trainSlowFor (0);                     // (take every beat that was sent)
    const auto tel1 = inst->telemetry().autoTel;
    CHECK (tel1.synced && tel1.beatsClosed >= 950 && brain->slow.windows.load() >= 80,
           "the instance sent a summary a beat: %llu beats closed, %llu items, %llu windows of 25 beats (%d held out)",
           (unsigned long long) tel1.beatsClosed, (unsigned long long) brain->slow.items.load(), (unsigned long long) brain->slow.windows.load(), brain->slow.heldN.load());
    brain->slow.repair (4242);                   // start the measured training from fresh weights
    brain->slow.evaluate();
    const float nll0 = brain->slow.heldNll.load(), mse0 = brain->slow.heldMse.load();
    const auto t0 = std::chrono::steady_clock::now();
    const int did = brain->trainSlowFor (2500);
    const double trainSec = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
    brain->slow.evaluate();
    const float nll1 = brain->slow.heldNll.load(), mse1 = brain->slow.heldMse.load();
    CHECK (did >= 2400 && nll1 < nll0 - 0.2f && mse1 < mse0,
           "training reduces its loss: held-out nll %.3f -> %.3f / dim, next-region mse %.4f -> %.4f (%d steps, %.2f ms a step)",
           nll0, nll1, mse0, mse1, did, 1000 * trainSec / std::max (1, did));
    INFO ("held-out windows (overlap the training material in time): skill vs repeat-last %+.0f%%", 100 * brain->slow.heldSkill.load());

    // ---- 2. a fresh pass of the piece, never heard: prediction against repeating the last summary -------------------------
    std::printf ("prediction on a fresh pass (another noise seed), beat by beat\n");
    brain->trainFor (0);   // (publish)
    {
        const Snapshot& S = brain->acquire();
        const auto cond = TextEmbed::embed (notes);
        const int nBeats = 192;   // three forms
        Piece p2 (99); std::vector<float> x ((size_t) (nBeats * kBeat));
        for (size_t i = 0; i < x.size(); ++i) x[i] = p2.next ((int64_t) i);
        Analyser an; an.prepare (kSr);
        std::vector<std::vector<std::array<float, kFeat>>> frames ((size_t) nBeats);
        int64_t fn = 0;
        an.push (x.data(), (int) x.size(), [&] (const RawFrame& r)
        {
            std::array<float, kFeat> f; toFeatures (r, f.data()); ++fn;
            const int64_t b = (fn * an.hopSize() - 1) / (int64_t) kBeat;
            if (b < nBeats) frames[(size_t) b].push_back (f);
        });
        std::vector<std::array<float, kSlowS>> s ((size_t) nBeats);
        for (int b = 0; b < nBeats; ++b)
        {
            SlowTrainer::Entry e; e.it.beat = b; e.it.bpb = 4; std::copy (cond.begin(), cond.end(), e.it.cond);
            const auto& fr = frames[(size_t) b];
            for (int k = 0; k < kSlowK; ++k) { const size_t idx = std::min (fr.size() - 1, (size_t) ((k + 0.5) * (double) fr.size() / kSlowK)); std::copy (fr[idx].begin(), fr[idx].end(), e.it.x[k]); }
            SlowTrainer::encode (e, S.vae, S.feat, S.som);
            s[(size_t) b] = e.s;
        }
        // predict beat t from the 24 before it, run from rest (as the instrument does); `shift` moves the clock
        double sea = 0, seaBd = 0;   // a stronger baseline: the same beat one bar ago ("seasonal naive")
        auto evalRun = [&] (int shift, double& mAll, double& bAll, double& mBd, double& bBd, double& mIn, double& bIn, int& nBd)
        {
            mAll = bAll = mBd = bBd = mIn = bIn = 0; int nAll = 0, nIn = 0; nBd = 0; sea = seaBd = 0;
            for (int t = kSlowT; t < nBeats; ++t)
            {
                float h[kSlowH] {}, mean[kSlowS], lv[kSlowS], ph[kSlowPh];
                for (int u = t - kSlowT; u < t; ++u) { slowPhase (u + 1 + shift, 4, ph); S.slow.net.step (s[(size_t) u].data(), ph, h, mean, lv); }
                double m = 0, b0 = 0, b4 = 0;
                for (int j = 0; j < kZ; ++j) { const double e = s[(size_t) t][(size_t) j] - mean[j], e0 = s[(size_t) t][(size_t) j] - s[(size_t) t - 1][(size_t) j], e4 = s[(size_t) t][(size_t) j] - s[(size_t) t - 4][(size_t) j]; m += e * e / kZ; b0 += e0 * e0 / kZ; b4 += e4 * e4 / kZ; }
                mAll += m; bAll += b0; sea += b4; ++nAll;
                if (t % 16 == 0) { mBd += m; bBd += b0; seaBd += b4; ++nBd; } else { mIn += m; bIn += b0; ++nIn; }
            }
            sea /= nAll; seaBd /= std::max (1, nBd); mAll /= nAll; bAll /= nAll; mBd /= std::max (1, nBd); bBd /= std::max (1, nBd); mIn /= std::max (1, nIn); bIn /= std::max (1, nIn);
        };
        double mAll, bAll, mBd, bBd, mIn, bIn; int nBd;
        evalRun (0, mAll, bAll, mBd, bBd, mIn, bIn, nBd);
        CHECK (mAll < bAll, "next-beat mean latent, %d beats: slow dreamer mse %.4f vs repeat-last %.4f (skill %+.0f%%)", nBeats - kSlowT, mAll, bAll, 100 * (1 - mAll / bAll));
        INFO ("at the %d section boundaries (A->A, A->B, B->A): slow %.4f vs repeat-last %.4f (skill %+.0f%%)", nBd, mBd, bBd, 100 * (1 - mBd / std::max (1e-9, bBd)));
        INFO ("inside the sections: slow %.4f vs repeat-last %.4f (skill %+.0f%%)", mIn, bIn, 100 * (1 - mIn / std::max (1e-9, bIn)));
        INFO ("a stronger baseline, the same beat one bar ago: %.4f overall (slow %+.0f%% better), %.4f at the boundaries (slow %+.0f%% better)", sea, 100 * (1 - mAll / std::max (1e-9, sea)), seaBd, 100 * (1 - mBd / std::max (1e-9, seaBd)));
        double sAll, sb, sBd, sbBd, sIn, sbIn; int n2;
        evalRun (5, sAll, sb, sBd, sbBd, sIn, sbIn, n2);
        INFO ("the clock moved 5 beats off (what a free-running clock would give): mse %.4f vs %.4f (skill %+.0f%%), boundaries %+.0f%%",
              sAll, sb, 100 * (1 - sAll / sb), 100 * (1 - sBd / std::max (1e-9, sbBd)));
        // generating: from the first 24 beats heard, the slow dreamer goes on alone (its own predictions fed back, the
        // window of 24 run from rest each beat as the instrument does) for the next 128 beats; against the piece
        {
            std::vector<std::array<float, kSlowS>> roll (s.begin(), s.begin() + kSlowT);
            double eRoll = 0, eHold = 0; int n = 0, same = 0;
            for (int t = kSlowT; t < nBeats; ++t)
            {
                float h[kSlowH] {}, mean[kSlowS], lv[kSlowS], ph[kSlowPh];
                for (int u = t - kSlowT; u < t; ++u) { slowPhase (u + 1, 4, ph); S.slow.net.step (roll[(size_t) u].data(), ph, h, mean, lv); }
                std::array<float, kSlowS> nx {}; std::copy (mean, mean + kSlowS, nx.begin()); roll.push_back (nx);
                double e = 0, e0 = 0;
                for (int j = 0; j < kZ; ++j) { const double q = s[(size_t) t][(size_t) j] - mean[j], q0 = s[(size_t) t][(size_t) j] - s[kSlowT - 1][(size_t) j]; e += q * q; e0 += q0 * q0; }
                eRoll += std::sqrt (e); eHold += std::sqrt (e0); ++n;
                same += S.som.bmu (mean) == S.som.bmu (s[(size_t) t].data()) ? 1 : 0;
            }
            INFO ("generating alone for %d beats from 24 heard: latent distance to the piece %.3f (holding the last heard beat: %.3f); same node on %.0f%% of beats",
                  n, eRoll / n, eHold / n, 100.0 * same / n);
        }
        // summaries of the form, by position (for 3.)
        brain->release();

        // ---- 3. leading the dream: no input, the host playing; how close is each beat's played latent to the piece's ----
        std::printf ("leading the dream (no input, host playing)\n");
        auto dreamDist = [&] (float lead, double& dist, double& nodeMatch)
        {
            auto dp = std::make_unique<Instance> (brain); auto& d = *dp;   // (on the heap: an instance is ~380 KB, and MSVC gives each of main's scopes its own room in one frame, past Windows' 1 MB stack)
            d.prepare (kSr, B); d.setNotes (notes);
            d.params.layer[0] = { true, 0, 1, 0, 0.3f }; d.params.lucid = 0.0f; d.params.learn = false; d.params.slowLead = lead; d.params.temperature = 0.4f;
            int64_t p = 0; std::vector<float> zero (B, 0.0f);
            std::vector<std::array<double, kZ>> sumz (64); std::vector<int> cnt (64, 0);
            const Snapshot& S2 = brain->acquire(); auto som = S2.som; brain->release();
            for (int64_t k = 0; k < (int64_t) (64 * 6 * kBeat / B); ++k)   // six forms
            {
                HostClock hc; hc.valid = hc.playing = true; hc.ppq = (double) p / kBeat; hc.bpm = 120;
                d.setHostClock (hc);
                d.process (zero.data(), zero.data(), oL.data(), oR.data(), B);
                p += B;
                if (p > 64 * 2 * kBeat)   // after two forms
                {
                    const auto t = d.telemetry(); const int fb = (int) (((int64_t) ((double) p / kBeat)) % 64);
                    for (int j = 0; j < kZ; ++j) sumz[(size_t) fb][(size_t) j] += t.z[j];
                    ++cnt[(size_t) fb];
                }
            }
            dist = 0; nodeMatch = 0; int n = 0;
            for (int fb = 0; fb < 64; ++fb)
            {
                if (cnt[(size_t) fb] == 0) continue;
                float m[kZ]; double e = 0;
                for (int j = 0; j < kZ; ++j) { m[j] = (float) (sumz[(size_t) fb][(size_t) j] / cnt[(size_t) fb]); const double q = m[j] - s[(size_t) fb + 64][(size_t) j]; e += q * q; }
                dist += std::sqrt (e); ++n;
                nodeMatch += som.bmu (m) == som.bmu (s[(size_t) fb + 64].data()) ? 1 : 0;
            }
            dist /= std::max (1, n); nodeMatch /= std::max (1, n);
        };
        double d0, d1, n0, n1;
        dreamDist (0.0f, d0, n0); dreamDist (1.0f, d1, n1);
        CHECK (d1 < d0, "the dream played against the piece's form, beat by beat: distance %.3f with the slow dreamer leading, %.3f without (same node %.0f%% vs %.0f%% of beats)", d1, d0, 100 * n1, 100 * n0);
    }

    // ---- 4. host sync --------------------------------------------------------------------------------------------------
    std::printf ("host sync\n");
    {
        auto hp = std::make_unique<Instance> (brain); auto& h = *hp; h.prepare (kSr, B); h.setNotes (notes); h.params.layer[0] = { true, 0, 1, 0, 0.3f };
        const double bpm = 137, ppq0 = 3.25; int64_t p = 0; double worst = 0; bool allSynced = true; int jumps = 0; int64_t lastBeat = -1; int64_t firstBad = -1;
        Piece pp (3); std::vector<float> in (B);
        for (int64_t k = 0; k < (int64_t) (20 * kSr / B); ++k)
        {
            for (int i = 0; i < B; ++i) in[(size_t) i] = pp.next (p + i);
            HostClock hc; hc.valid = hc.playing = true; hc.bpm = bpm; hc.ppq = ppq0 + (double) p / kSr * bpm / 60; hc.beatsPerBar = 4;
            h.setHostClock (hc); h.process (in.data(), in.data(), oL.data(), oR.data(), B);
            p += B;
            const auto t = h.telemetry().autoTel;
            if (k >= 2) allSynced = allSynced && t.synced;
            // the last hop of this block fell at most one hop before its end: the beat and its phase are the playhead's there
            const double ppqEnd = ppq0 + (double) p / kSr * bpm / 60, got = (double) t.beat + t.beatFrac;
            const double lag = ppqEnd - got, hopPpq = 480.0 / kSr * bpm / 60;
            if (k >= 2) worst = std::max (worst, lag < -1e-6 ? 1e9 : lag > hopPpq + 1e-6 ? lag : 0.0);   // (the first hop comes after 480 samples)
            if (k >= 2 && (lag < -1e-6 || lag > hopPpq + 1e-6) && worst > 0 && firstBad < 0) { firstBad = k; std::printf ("       (block %lld: playhead %.5f, the instance %lld + %.5f, synced %d)\n", (long long) k, ppqEnd, (long long) t.beat, (double) t.beatFrac, (int) t.synced); }
            if (k >= 2 && lastBeat >= 0 && t.beat != lastBeat && t.beat != lastBeat + 1) ++jumps;
            if (k >= 2) lastBeat = t.beat;
        }
        const auto t = h.telemetry().autoTel;
        const double beats = 20 * bpm / 60;
        CHECK (allSynced && worst == 0 && jumps == 0, "a playhead at %.0f bpm (from ppq %.2f): every hop's beat and phase are the playhead's (within one 10 ms hop), no beat skipped (synced %d, jumps %d)", bpm, ppq0, (int) allSynced, jumps);
        CHECK (std::abs ((double) t.beatsClosed - (std::floor (ppq0 + beats) - std::floor (ppq0))) <= 1, "%llu beats closed in 20 s (the playhead crossed %.0f)", (unsigned long long) t.beatsClosed, std::floor (ppq0 + beats) - std::floor (ppq0));
        CHECK (t.posBar == (int) (((int64_t) std::floor (ppq0 + beats) / 4) % 4) && t.bpb == 4, "bar %d of the phrase, beat %d of the bar: the host's (ppq %.2f)", t.posBar + 1, t.posBeat + 1, ppq0 + beats);
        // a relocation: the run of summaries starts again
        {
            HostClock hc; hc.valid = hc.playing = true; hc.bpm = bpm; hc.ppq = 1.0; h.setHostClock (hc);
            for (int k = 0; k < 4; ++k) { h.process (in.data(), in.data(), oL.data(), oR.data(), B); hc.ppq += B / kSr * bpm / 60; h.setHostClock (hc); }
            const auto t2 = h.telemetry().autoTel;
            CHECK (t2.beat == 1 && t2.run <= 1, "the host jumps back to beat 1: the slow dreamer follows (beat %lld) and its run starts again (%d summaries)", (long long) t2.beat, t2.run);
        }
        // the host stops: the free tempo carries on
        {
            h.params.slowBpm = 90; HostClock hc; hc.valid = true; hc.playing = false; hc.bpm = bpm; hc.ppq = 50; h.setHostClock (hc);
            const auto a = h.telemetry().autoTel;
            for (int64_t k = 0; k < (int64_t) (10 * kSr / B); ++k) h.process (in.data(), in.data(), oL.data(), oR.data(), B);
            const auto b2 = h.telemetry().autoTel;
            CHECK (! b2.synced && std::abs ((double) (b2.beatsClosed - a.beatsClosed) - 15) <= 1, "stopped: its own tempo (90 bpm): %llu beats in 10 s", (unsigned long long) (b2.beatsClosed - a.beatsClosed));
        }
    }
    inst.reset();
    brain.reset();

    // ---- 5. the ecology: an hour with no input --------------------------------------------------------------------------
    if (ecoMinutes > 0)
    {
        std::printf ("the ecology: %.0f minutes with no input\n", ecoMinutes);
        auto eb = std::make_shared<Brain> (testDir ("ns_eco_test"));
        eb->settings.intensive = true;
        auto ep = std::make_unique<Instance> (eb); auto& e = *ep; e.prepare (kSr, B); e.setNotes (notes);
        e.params.layer[0] = { true, 0, 1, 0, 0.3f };      // harmonic
        e.params.layer[1] = { true, 3, 0.8f, 0, 0.3f };   // grains: Hopfield recall of remembered moments
        e.params.layer[2] = { true, 11, 0.7f, 0, 0.3f };  // modal: waits for strikes
        e.params.combine = 0;
        Piece pe (7); pos = 0;
        feed (e, pe, 150, false);                          // what it learns from: 2.5 minutes of the piece (no host)
        eb->trainFor (1500);
        eb->settings.intensive = false;
        const int units = e.telemetry().corpusUnits;
        INFO ("learned: %llu VAE steps, %d remembered moments, slow dreamer %llu steps", (unsigned long long) eb->stats.vaeSteps.load(), units, (unsigned long long) eb->slow.steps.load());
        struct Run { std::vector<float> minuteDb, tenSecDb; std::vector<int> win5Nodes; int distinct = 0; double maxDwell = 0; long nonFinite = 0; double cpu = 0; AutoTel tel; double peak = 0; };
        auto runQuiet = [&] (Instance& in, double minutes)
        {
            Run r; std::vector<float> zero (B, 0.0f);
            std::set<int> all, win; double e10 = 0, eMin = 0; int64_t n10 = 0, nMin = 0;
            int anchor = -1; double since = 0;
            const int64_t blocks = (int64_t) (minutes * 60 * kSr / B);
            const auto c0 = std::chrono::steady_clock::now();
            for (int64_t k = 0; k < blocks; ++k)
            {
                in.process (zero.data(), zero.data(), oL.data(), oR.data(), B);
                for (int i = 0; i < B; ++i)
                {
                    const float a = oL[(size_t) i], b = oR[(size_t) i];
                    if (! std::isfinite (a) || ! std::isfinite (b)) { ++r.nonFinite; continue; }
                    const double q = 0.5 * (a * a + b * b); e10 += q; eMin += q; r.peak = std::max (r.peak, (double) std::max (std::abs (a), std::abs (b)));
                }
                n10 += B; nMin += B;
                if (k % 4 == 0)
                {
                    const auto t = in.telemetry();
                    if (t.bmu >= 0)
                    {
                        all.insert (t.bmu); win.insert (t.bmu);
                        const int dr = anchor < 0 ? 99 : std::max (std::abs (t.bmu % kSom - anchor % kSom), std::abs (t.bmu / kSom - anchor / kSom));
                        if (dr >= 2) { anchor = t.bmu; since = 0; } else { since += 4.0 * B / kSr; r.maxDwell = std::max (r.maxDwell, since); }
                    }
                    for (int j = 0; j < kZ; ++j) if (! std::isfinite (t.z[j])) ++r.nonFinite;
                }
                if (n10 >= (int64_t) (10 * kSr)) { r.tenSecDb.push_back (dbOf (e10 / n10)); e10 = 0; n10 = 0; }
                if (nMin >= (int64_t) (60 * kSr)) { r.minuteDb.push_back (dbOf (eMin / nMin)); eMin = 0; nMin = 0; }
                if ((k + 1) % (int64_t) (300 * kSr / B) == 0) { r.win5Nodes.push_back ((int) win.size()); win.clear(); }
            }
            if (r.win5Nodes.empty() && ! win.empty()) r.win5Nodes.push_back ((int) win.size());   // (a run shorter than 5 minutes)
            r.cpu = std::chrono::duration<double> (std::chrono::steady_clock::now() - c0).count() / (minutes * 60);
            r.distinct = (int) all.size(); r.tel = in.telemetry().autoTel;
            return r;
        };
        auto summary = [&] (const char* name, const Run& r)
        {
            const float lo = r.tenSecDb.empty() ? -200 : *std::min_element (r.tenSecDb.begin(), r.tenSecDb.end());
            const float mlo = r.minuteDb.empty() ? -200 : *std::min_element (r.minuteDb.begin(), r.minuteDb.end());
            const float mhi = r.minuteDb.empty() ? -200 : *std::max_element (r.minuteDb.begin(), r.minuteDb.end());
            std::string w5; for (int v : r.win5Nodes) w5 += std::to_string (v) + " ";
            INFO ("%s: %d of 256 nodes visited; nodes per 5 min: %s", name, r.distinct, w5.c_str());
            INFO ("%s: level per minute %.1f .. %.1f dBFS, quietest 10 s %.1f dBFS, peak %.2f; longest stay within 2 nodes %.0f s; %ld non-finite; cpu %.2f%% of real time",
                  name, mlo, mhi, lo, r.peak, r.maxDwell, r.nonFinite, 100 * r.cpu);
            return std::make_pair (lo, mhi - mlo);
        };
        e.params.ecology = true; e.params.lucid = 0.7f; e.params.slowBpm = 90;
        const Run eco = runQuiet (e, ecoMinutes);
        const auto [lo, spread] = summary ("ecology", eco);
        INFO ("ecology: %u destinations, %u stall rescues, %u silence rescues, %llu beats; balance now learned %.2f imagined %.2f live %.2f",
              eco.tel.destinations, eco.tel.stalls, eco.tel.silences, (unsigned long long) eco.tel.beatsClosed, eco.tel.wLearn, eco.tel.wImag, eco.tel.wLive);
        CHECK (eco.nonFinite == 0, "never non-finite over %.0f minutes", ecoMinutes);
        CHECK (lo > -60, "never silent: the quietest 10 s is %.1f dBFS", lo);
        CHECK (eco.maxDwell < 120, "never stalls: the longest stay within two nodes is %.0f s", eco.maxDwell);
        bool keepsMoving = ! eco.win5Nodes.empty(); for (int v : eco.win5Nodes) keepsMoving = keepsMoving && v >= 4;
        CHECK (keepsMoving && eco.distinct >= 20, "keeps evolving: at least 4 nodes in every 5 minutes, %d nodes in all", eco.distinct);
        CHECK (spread < 24, "level stability: the per-minute level stays within %.1f dB", spread);
        CHECK (eco.cpu < 0.5, "cpu: %.2f%% of real time (one core, the whole instance)", 100 * eco.cpu);
        // the stall guard, provoked: only imagined, a cold, still dream (temperature 0, no drift, a dream step every ~10 s)
        {
            const Params keep = e.params;
            e.params.ecoLearned = 0; e.params.ecoImagined = 1; e.params.ecoLive = 0; e.params.temperature = 0; e.params.drift = 0;
            e.params.dreamSpeed = 0.001f; e.params.slowLead = 0;
            const auto before = e.telemetry().autoTel.stalls;
            const Run st = runQuiet (e, 6);
            const auto rescues = st.tel.stalls - before;
            CHECK (rescues >= 1 && st.maxDwell < 90 && st.nonFinite == 0, "a still dream is rescued: %u stall rescues in 6 minutes, never longer than %.0f s within two nodes (%d nodes)", rescues, st.maxDwell, st.distinct);
            e.params = keep;
        }
        // the same instrument dreaming without the ecology (lucidity 0, no input), for comparison
        e.params.ecology = false; e.params.lucid = 0;
        const Run plain = runQuiet (e, std::min (20.0, ecoMinutes));
        summary ("dream only (no ecology)", plain);
    }

    // ---- 6. the brain file ------------------------------------------------------------------------------------------------
    std::printf ("the brain file\n");
    {
        const std::string dir = testDir ("ns_slow_file");
        Vec w1; uint64_t st1 = 0, vae1 = 0;
        {
            auto b = std::make_unique<Brain> (dir);
            b->settings.frozen = true;
            // weights that are not the initial ones, and a step count
            Vec w; b->slow.weightsTo (w); for (size_t i = 0; i < w.size(); ++i) w[i] += 0.001f * (float) ((i * 7919) % 13);
            b->slow.weightsFrom (w, 1234);
            b->slow.weightsTo (w1); st1 = b->slow.steps; vae1 = b->stats.vaeSteps;
            b->sync();
        }
        {
            auto b = std::make_unique<Brain> (dir); b->settings.frozen = true;
            Vec w2; b->slow.weightsTo (w2);
            CHECK (w2 == w1 && b->slow.steps == st1, "round trip with the slow dreamer's trailer: %zu weights, %llu steps back", w2.size(), (unsigned long long) b->slow.steps.load());
        }
        const std::string path = dir + "/brain.nsb";
        const auto full = std::filesystem::file_size (path);
        const auto trailer = (uintmax_t) (4 + 4 + 8 + 8 + w1.size() * 4);   // tag, version, steps, the weights
        {   // an older file: the same without the trailer
            std::filesystem::resize_file (path, full - trailer);
            auto b = std::make_unique<Brain> (dir); b->settings.frozen = true;
            Vec w3; b->slow.weightsTo (w3);
            CHECK (b->stats.vaeSteps == vae1 && b->slow.steps == 0 && w3 != w1 && ! b->stats.health.loadDamaged,
                   "an older file (no trailer, %llu bytes) loads: the rest is there, the slow dreamer starts fresh", (unsigned long long) (full - trailer));
            b->sync();   // (merge: an untrained slow dreamer writes no trailer, so an older file is written back as it was)
        }
        CHECK (std::filesystem::file_size (path) == full - trailer, "saved again before the slow dreamer has learned: no trailer yet, the older file kept byte-compatible (%llu bytes)", (unsigned long long) std::filesystem::file_size (path));
        {   // a damaged trailer (cut in the middle): the rest loads
            std::filesystem::resize_file (path, full - trailer / 2);
            auto b = std::make_unique<Brain> (dir); b->settings.frozen = true;
            CHECK (b->stats.vaeSteps == vae1 && b->slow.steps == 0, "a damaged trailer is ignored, the rest loads (%llu VAE steps)", (unsigned long long) b->stats.vaeSteps.load());
        }
    }
    std::printf (fails ? "SlowCheck: %d FAILED\n" : "SlowCheck: all passed\n", fails);
    return fails;
}
