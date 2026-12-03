// HealthCheck (1.3): the network must never go dead. In 1.2, after 20-30 minutes of learning, the echo-state
// reservoir's RLS covariance overflowed float (it grows as lambda^-n in every direction the input does not excite),
// its readout became NaN, and the NaN stayed for good in the audio side's GRU memory, reservoir state, drift and
// previous latent: black cells in the dream panel and silence until the plug-in was reloaded. A NaN reaching the
// output's DC filter silenced it for good as well, and one reaching the auto gain froze it.
//
// This runs the instrument the way a long session does, faster than real time:
//   1. the reservoir alone on held notes, past the point where 1.2 failed (unit level)
//   2. an instance for NS_HEALTH_MINUTES (default 40) minutes of audio: a held note with slow changes, the reservoir
//      dreaming ("both" engines), the parameters changed every few seconds, every minute checked for sound and for
//      finite latents
//   3. fault injection: non-finite feed items, NaN / inf in the input, the trainer's model poisoned directly
//   4. several instances on one brain, instances created and destroyed while it trains
//   5. the brain file: a damaged file is set aside, never loaded and never overwritten
#include "../Source/Core.h"
#include "TestDir.h"
#include <cstdio>
#include <chrono>
#include <random>
#include <fstream>
#include <filesystem>
using namespace ns;
static int fails = 0;
#define CHECK(c, ...) do { std::printf ((c) ? "  ok   " : "  FAIL "); std::printf (__VA_ARGS__); std::printf ("\n"); std::fflush (stdout); if (! (c)) ++fails; } while (0)

static bool finiteArr (const float* v, int n) { for (int i = 0; i < n; ++i) if (! std::isfinite (v[i])) return false; return true; }
static bool snapshotFinite (Brain& b)
{
    const auto& S = b.acquire();
    bool ok = S.esn.finite();
    for (float x : S.som.w) ok = ok && std::isfinite (x);
    for (float x : S.feat.mean) ok = ok && std::isfinite (x);
    for (float x : S.feat.var) ok = ok && std::isfinite (x);
    b.release();
    return ok;
}

int main()
{
    const int minutes = std::getenv ("NS_HEALTH_MINUTES") ? std::max (1, std::atoi (std::getenv ("NS_HEALTH_MINUTES"))) : 40;
    // ---- 1. the reservoir alone ----------------------------------------------------------------------------------
    {
        std::printf ("1. the reservoir's RLS on held notes (1.2 overflowed at 120k-180k frames: 20-30 min)\n");
        for (int mode = 0; mode < 3; ++mode)
        {
            auto e = std::make_unique<EchoState>(); e->init (3);
            std::vector<float> s ((size_t) e->N, 0.0f); float in[EchoState::I] {}, mu[kZ], prev[kZ] {};
            std::mt19937 r (1); std::normal_distribution<float> nd; double err = 0; int ne = 0; bool fin = true;
            const long N = 240000;   // 40 minutes at 100 frames/s
            for (long n = 0; n < N; ++n)
            {
                for (int j = 0; j < kZ; ++j) mu[j] = mode == 0 ? 0.5f : mode == 1 ? 0.5f + 0.01f * nd (r) : std::sin ((float) n * 0.01f * (float) (j + 1)) + 0.1f * nd (r);
                std::copy (prev, prev + kZ, in); e->advance (s.data(), in);
                if (n > N - 20000) { float p[kZ]; e->readout (s.data(), p); double d = 0; for (int j = 0; j < kZ; ++j) d += (p[j] - mu[j]) * (p[j] - mu[j]); err += d / kZ; ++ne; }
                e->learn (s.data(), mu); std::copy (mu, mu + kZ, prev);
                if (! e->finite()) { fin = false; break; }
            }
            const char* nm[] = { "a constant latent", "a held note (tiny noise)", "a moving latent" };
            CHECK (fin && e->resets == 0, "%-26s 40 min: readout finite, %llu resets, prediction mse over the last 200 s %.4f", nm[mode], (unsigned long long) e->resets, err / std::max (1, ne));
            if (mode == 2) CHECK (err / ne < 0.05, "the bound leaves a well-excited reservoir learning as before (mse %.4f < 0.05)", err / ne);
        }
    }

    // ---- 2. a long session ---------------------------------------------------------------------------------------
    const std::string dir = testDir ("ns_health_test");
    {
        std::printf ("2. one instance, %d minutes of audio: a held note, the reservoir dreaming, parameters moving\n", minutes);
        auto brain = std::make_shared<Brain> (dir);
        auto inst = std::make_unique<Instance> (brain);
        const int B = 512; const double sr = 48000;
        inst->prepare (sr, B);
        inst->setNotes ("a held note in a warm room");
        inst->params.layer[0] = { true, 0, 1, 0, 0.3f };
        inst->params.layer[1] = { true, 2, 0.7f, 0, 0.5f };
        inst->params.dreamEngine = 2;   // both: the reservoir drives the dream (1.2 died here)
        std::vector<float> L (B), R (B), oL (B), oR (B);
        std::mt19937 rng (7); std::uniform_real_distribution<float> u (0, 1);
        int64_t pos = 0; int deadMinutes = 0, nanLatentMinutes = 0, nonFiniteOut = 0;
        const auto t0 = std::chrono::steady_clock::now();
        for (int m = 0; m < minutes; ++m)
        {
            double e = 0; int64_t cnt = 0; bool zOk = true;
            for (int64_t k = 0; k < (int64_t) (60 * sr / B); ++k)
            {
                // a held note that changes slowly (a drone: little excitation, the case that overflowed)
                const double f = 110.0 * std::pow (2.0, (double) ((pos / (int64_t) (sr * 240)) % 3) / 12.0);
                for (int i = 0; i < B; ++i) { const double t = (double) (pos + i) / sr; L[(size_t) i] = R[(size_t) i] = (float) (0.25 * std::sin (2 * M_PI * f * t) + 0.08 * std::sin (6 * M_PI * f * t)); }
                pos += B;
                // the parameters change every ~5 s, as a performance does
                if (k % 470 == 0)
                {
                    inst->params.temperature = 2 * u (rng); inst->params.drift = u (rng); inst->params.lucid = u (rng);
                    inst->params.gravity = u (rng) < 0.3f ? u (rng) : 0; inst->params.probeX = u (rng); inst->params.probeY = u (rng);
                    inst->params.dreamEngine = u (rng) < 0.6f ? 2 : (u (rng) < 0.5f ? 1 : 0);
                    inst->params.layer[1].mode = (int) (u (rng) * (float) ((int) Mode::Count - 1));
                }
                inst->process (L.data(), R.data(), oL.data(), oR.data(), B);
                for (int i = 0; i < B; ++i) { if (! std::isfinite (oL[(size_t) i])) ++nonFiniteOut; e += (double) oL[(size_t) i] * oL[(size_t) i]; ++cnt; }
                if (k % 50 == 0) { const auto tel = inst->telemetry(); zOk = zOk && finiteArr (tel.z, kZ) && finiteArr (tel.zDream, kZ); }
            }
            const double rms = std::sqrt (e / std::max<int64_t> (1, cnt));
            if (rms < 1e-4) ++deadMinutes;
            if (! zOk) ++nanLatentMinutes;
            if (m % 5 == 4 || m == minutes - 1)
            {
                auto& h = brain->stats.health;
                std::printf ("       minute %2d: rms %.4f  learned %llu frames  vae steps %llu  esn updates %llu  recoveries %llu (audio %llu)  model valid %d  [%.0f s]\n",
                             m + 1, rms, (unsigned long long) brain->stats.framesLearned.load(), (unsigned long long) brain->stats.vaeSteps.load(),
                             (unsigned long long) brain->stats.esnUpdates.load(), (unsigned long long) h.recoveries(), (unsigned long long) h.audioRecoveries.load(), (int) h.modelValid.load(),
                             std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count());
                std::fflush (stdout);
            }
        }
        CHECK (brain->stats.framesLearned > (uint64_t) (minutes * 60 * 100 * 0.8 * 0.9), "it learned the whole session (%llu frames)", (unsigned long long) brain->stats.framesLearned.load());
        CHECK (deadMinutes == 0, "sound in every one of the %d minutes (silent minutes: %d)", minutes, deadMinutes);
        CHECK (nanLatentMinutes == 0 && nonFiniteOut == 0, "the latent and the dream stayed finite (minutes with NaN: %d), no non-finite output samples (%d)", nanLatentMinutes, nonFiniteOut);
        CHECK (snapshotFinite (*brain) && brain->stats.health.modelValid, "the published model is finite and valid at the end");
        CHECK (std::isfinite (brain->stats.surprise.load()), "surprise is a number (%.2f)", brain->stats.surprise.load());

        // ---- 3. fault injection --------------------------------------------------------------------------------
        std::printf ("3. faults injected\n");
        {
            auto ring = brain->addFeeder();
            const auto rej0 = brain->stats.health.rejectedFrames.load();
            FeedItem bad {}; for (auto& v : bad.x) v = 0; bad.x[3] = std::numeric_limits<float>::quiet_NaN(); bad.noise[2] = INFINITY;
            for (int k = 0; k < 200; ++k) ring->push (bad);
            brain->trainFor (20);
            CHECK (brain->stats.health.rejectedFrames.load() >= rej0 + 200, "non-finite frames are refused, never learned (%llu refused)", (unsigned long long) (brain->stats.health.rejectedFrames.load() - rej0));
            CHECK (snapshotFinite (*brain), "the model is still finite after them");
            brain->removeFeeder (ring);
        }
        {
            // NaN and inf straight into an instance (the plug-in clears them first; the instance must survive them too)
            double before = 0, after = 0;
            for (int k = 0; k < 200; ++k)
            {
                for (int i = 0; i < B; ++i) { const double t = (double) (pos + i) / sr; L[(size_t) i] = R[(size_t) i] = (float) (0.25 * std::sin (2 * M_PI * 220 * t)); }
                pos += B;
                if (k >= 100 && k < 110) for (int i = 0; i < B; i += 7) { L[(size_t) i] = std::numeric_limits<float>::quiet_NaN(); R[(size_t) i] = INFINITY; }
                inst->process (L.data(), R.data(), oL.data(), oR.data(), B);
                double e = 0; for (int i = 0; i < B; ++i) e += std::isfinite (oL[(size_t) i]) ? (double) oL[(size_t) i] * oL[(size_t) i] : 0.0;
                if (k < 100) before += e; else if (k >= 150) after += e;
            }
            const double rb = std::sqrt (before / (100.0 * B)), ra = std::sqrt (after / (50.0 * B));
            CHECK (ra > 1e-4 && ra > rb * 0.05, "sound returns within a second of NaN / inf in the input (rms %.4f before, %.4f after)", rb, ra);
            const auto tel = inst->telemetry();
            CHECK (finiteArr (tel.z, kZ), "the latent is finite after them");
        }
        {
            // the trainer's own model poisoned: the publish refuses it, repairs it, and the audio keeps the last good one
            const auto pub0 = brain->stats.health.publishSkips.load();
            brain->debugPoison();
            brain->requestPublish();
            for (int k = 0; k < 50 && brain->stats.health.publishSkips.load() == pub0; ++k) inst->process (L.data(), R.data(), oL.data(), oR.data(), B);
            for (int k = 0; k < 100; ++k) { for (int i = 0; i < B; ++i) { const double t = (double) (pos + i) / sr; L[(size_t) i] = R[(size_t) i] = (float) (0.25 * std::sin (2 * M_PI * 220 * t)); } pos += B; inst->process (L.data(), R.data(), oL.data(), oR.data(), B); }
            brain->trainFor (5);
            double e = 0; for (int k = 0; k < 100; ++k) { inst->process (L.data(), R.data(), oL.data(), oR.data(), B); for (int i = 0; i < B; ++i) e += (double) oL[(size_t) i] * oL[(size_t) i]; }
            CHECK (brain->stats.health.publishSkips.load() > pub0 || brain->stats.health.recoveries() > 0, "a poisoned model is refused at publishing and repaired (skips %llu, recoveries %llu)",
                   (unsigned long long) (brain->stats.health.publishSkips.load() - pub0), (unsigned long long) brain->stats.health.recoveries());
            CHECK (snapshotFinite (*brain) && std::sqrt (e / (100.0 * B)) > 1e-4, "after the repair the model is finite and it sounds (rms %.4f)", std::sqrt (e / (100.0 * B)));
        }

        // ---- 4. several instances, created and destroyed while training ---------------------------------------
        std::printf ("4. several instances on one brain\n");
        {
            std::vector<std::unique_ptr<Instance>> many;
            int bad = 0;
            for (int round = 0; round < 12; ++round)
            {
                many.push_back (std::make_unique<Instance> (brain)); many.back()->prepare (sr, B);
                many.back()->params.layer[0] = { true, round % (int) Mode::Count, 1, 0, 0.4f };
                if (many.size() > 4) many.erase (many.begin());   // unload the oldest while the others play
                for (int k = 0; k < 94; ++k)   // ~1 s
                    for (auto& x : many)
                    {
                        for (int i = 0; i < B; ++i) { const double t = (double) (pos + i) / sr; L[(size_t) i] = R[(size_t) i] = (float) (0.2 * std::sin (2 * M_PI * (110 + 30 * round) * t)); }
                        x->process (L.data(), R.data(), oL.data(), oR.data(), B);
                        for (int i = 0; i < B; ++i) if (! std::isfinite (oL[(size_t) i])) ++bad;
                    }
                pos += 94 * B;
            }
            CHECK (bad == 0 && snapshotFinite (*brain), "12 instances loaded and unloaded, up to 4 at once: no non-finite sample, the model finite");
        }
        inst.reset();
        brain.reset();   // syncs the brain file
    }

    // ---- 5. the brain file ---------------------------------------------------------------------------------------
    std::printf ("5. the brain file\n");
    {
        namespace fs = std::filesystem;
        const auto file = fs::path (dir) / "brain.nsb";
        CHECK (fs::exists (file), "the long session was saved (%s)", file.string().c_str());
        {
            auto b = std::make_unique<Brain> (dir);
            CHECK (! b->stats.health.loadDamaged && snapshotFinite (*b), "it loads clean");
            b->settings.frozen = true;
        }
        // damage it: NaN over the middle of the weights
        const auto size = fs::file_size (file);
        {
            std::fstream f (file, std::ios::in | std::ios::out | std::ios::binary);
            f.seekp ((std::streamoff) (size / 2));
            const float nan = std::numeric_limits<float>::quiet_NaN(); for (int k = 0; k < 64; ++k) f.write ((const char*) &nan, 4);
        }
        {
            auto b = std::make_unique<Brain> (dir);
            int damaged = 0; for (auto& e : fs::directory_iterator (dir)) if (e.path().filename().string().rfind ("brain-damaged-", 0) == 0) ++damaged;
            CHECK (b->stats.health.loadDamaged && damaged == 1, "a damaged brain is not loaded; it is kept aside as brain-damaged-*.nsb (%d)", damaged);
            CHECK (snapshotFinite (*b), "and the network starts fresh, finite");
        }
    }
    std::printf (fails ? "HealthCheck: %d FAILED\n" : "HealthCheck: all passed\n", fails);
    return fails ? 1 : 0;
}
