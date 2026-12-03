// ArchCheck: the three brain sizes (small / medium / large).
//   1. shapes: each size's networks have the widths it says; the parameter formula matches the networks; the medium
//      brain is the 1.3 network (same sizes, same initial weights from the same seed, same shape hash)
//   2. each size learns (held-out error falls), saves and loads back exactly
//   3. no size ever reads another's file: a file of another size, in the wrong place, is refused and set aside, never
//      overwritten; memories of another size are not loaded
//   4. compatibility: a brain file written by the unmodified 1.3 code (tests/data/brain) loads into the medium brain,
//      computes what 1.3 computed from it, and is written back byte for byte; as a memory too; small / large leave it be
//   5. the size is a setting shared through the folder: another brain on it (another process) follows; federated sync
//      merges only brains of the same size; switching back loads what was saved; refused during offline training
//   6. switching sizes while several instances play on their own threads, repeatedly: no non-finite sample, no silent
//      block, no crash, every instance plays the new size, the audio threads never wait for the switch
// ARCHCHECK_ONLY=switch runs only part 6 (for the thread sanitizer build).
#include "../Source/Core.h"
#include "TestDir.h"
#include <cstdio>
#include <fstream>
#include <sstream>
#include <thread>
#include <filesystem>
#include <iterator>
#include <map>
using namespace ns;
namespace fs = std::filesystem;
static int fails = 0;
#define CHECK(c, ...) do { std::printf ((c) ? "  ok   " : "  FAIL "); std::printf (__VA_ARGS__); std::printf ("\n"); std::fflush (stdout); if (! (c)) ++fails; } while (0)

#ifndef NS_TEST_DATA_DIR
 #define NS_TEST_DATA_DIR "tests/data"
#endif

static std::vector<FeedItem> feed (std::function<float (int)> gen, double seconds, const char* notes, int offset = 0)
{
    Analyser a; a.prepare (48000);
    std::vector<FeedItem> out; std::vector<float> x ((size_t) (48000 * seconds));
    for (size_t i = 0; i < x.size(); ++i) x[i] = gen ((int) i + offset);
    const auto c = TextEmbed::embed (notes);
    a.push (x.data(), (int) x.size(), [&] (const RawFrame& r)
    {
        FeedItem it; toFeatures (r, it.x); std::copy (r.harm, r.harm + kHarm, it.harm); std::copy (r.noise, r.noise + kNoise, it.noise);
        std::copy (c.begin(), c.end(), it.cond); it.voiced = r.voicing; out.push_back (it);
    });
    return out;
}
static std::string readAll (const std::string& p) { std::ifstream f (p, std::ios::binary); std::stringstream s; s << f.rdbuf(); return s.str(); }
static void writeAll (const std::string& p, const std::string& d) { std::ofstream f (p, std::ios::binary); f << d; }
static uint32_t headerWord (const std::string& p, int k) { const auto d = readAll (p); uint32_t v = 0; if (d.size() >= (size_t) (k + 1) * 4) std::memcpy (&v, d.data() + k * 4, 4); return v; }

static double heldError (Brain& b, const std::vector<FeedItem>& items)
{
    const Snapshot& S = b.acquire(); double e = 0; int n = 0;
    for (size_t i = 10; i < items.size(); i += 3)
    {
        float x[kFeat], mu[kZ], out[kOut]; S.feat.apply (items[i].x, x); for (auto& v : x) v = std::clamp (v, -6.0f, 6.0f);
        S.vae.encode (x, items[i].cond, mu); S.vae.decode (mu, items[i].cond, out);
        double s = 0; for (int k = 0; k < kFeat; ++k) s += (double) (out[k] - x[k]) * (out[k] - x[k]); e += s / kFeat; ++n;
    }
    b.release(); return e / std::max (1, n);
}

static float toneAt (int i) { const double t = i / 48000.0; return (float) (0.3 * std::sin (2 * M_PI * 220 * t) + 0.15 * std::sin (2 * M_PI * 440 * t)); }

// ---- 6. switching while instances play ---------------------------------------------------------------------------
static void switchingWhilePlaying()
{
    std::printf ("6. switching sizes while instances play on their own threads\n");
    const std::string dir = testDir ("ns_arch_switch");
    auto brain = std::make_shared<Brain> (dir);   // with its trainer thread, as in the plug-in
    brain->settings.intensive = false;
    brain->debugSwitchDelayMs = 1200;              // each switch holds its locks 1200 ms longer: an audio thread waiting on it would show
    struct Player
    {
        std::unique_ptr<Instance> inst; std::thread th; std::atomic<bool> stop { false };
        std::atomic<long> blocks { 0 }, nonFinite { 0 }, silent { 0 }; std::atomic<double> maxMs { 0 };
    };
    const int B = 512; const double sr = 48000;
    auto start = [&] (Player& p, int seed)
    {
        p.inst = std::make_unique<Instance> (brain); p.inst->prepare (sr, B);
        p.inst->setNotes (seed % 2 ? "warm drone" : "glass rain");
        p.inst->params.layer[0] = { true, seed % 3, 1, 0, 0.4f }; p.inst->params.layer[1] = { true, 2 + seed % 5, 0.6f, 0, 0.5f };
        p.inst->params.dreamEngine = 2;   // the GRU and the reservoir (both change size)
        p.th = std::thread ([&p, seed, B, sr]
        {
            std::vector<float> L ((size_t) B), R ((size_t) B), oL ((size_t) B), oR ((size_t) B);
            int64_t pos = 0; std::mt19937 r ((uint32_t) seed); std::uniform_real_distribution<float> u (-1, 1);
            while (! p.stop.load())
            {
                for (int i = 0; i < B; ++i) { const double t = (double) (pos + i) / sr; L[(size_t) i] = (float) (0.25 * std::sin (2 * M_PI * (110 + 55 * seed) * t)) + 0.02f * u (r); R[(size_t) i] = L[(size_t) i]; }
                pos += B;
                const auto t0 = std::chrono::steady_clock::now();
                p.inst->process (L.data(), R.data(), oL.data(), oR.data(), B);
                const double ms = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t0).count();
                if (pos > (int64_t) sr && ms > p.maxMs.load()) p.maxMs.store (ms);
                bool any = false;
                for (int i = 0; i < B; ++i) { if (! std::isfinite (oL[(size_t) i]) || ! std::isfinite (oR[(size_t) i])) p.nonFinite++; if (oL[(size_t) i] != 0.0f) any = true; }
                if (! any && pos > (int64_t) sr) p.silent++;
                p.blocks++;
                std::this_thread::sleep_for (std::chrono::microseconds (2000));   // ~ real time x 5: leaves the trainer room
            }
        });
    };
    std::array<Player, 3> players;
    for (int k = 0; k < 3; ++k) start (players[(size_t) k], k);
    std::this_thread::sleep_for (std::chrono::milliseconds (3000));
    double baseMs = 0; for (auto& p : players) { baseMs = std::max (baseMs, p.maxMs.load()); p.maxMs = 0; }   // the slowest block without switching
    const Arch cycle[] = { Arch::Large, Arch::Small, Arch::Medium, Arch::Small, Arch::Large, Arch::Medium, Arch::Large, Arch::Large, Arch::Small, Arch::Medium,
                           Arch::Small, Arch::Large, Arch::Medium, Arch::Large, Arch::Small };
    std::atomic<int> switched { 0 }; double maxSwitchMs = 0; bool allSeen = true; int holdsChecked = 0, realSwitches = 0; long minPlayedInHold = 1L << 30;
    Player extra;   // an instance made and destroyed in the middle of it
    for (int k = 0; k < (int) std::size (cycle); ++k)
    {
        // the switch on its own thread; in the middle of its 1200 ms hold (every lock it takes held), count each
        // instance's blocks: an audio thread that waited for the switch would play none
        const Arch before = brain->architecture();   // (a real switch is a change from the size the brain has now)
        const auto t0 = std::chrono::steady_clock::now();
        std::atomic<bool> done { false }; double ms = 0;
        std::thread sw ([&] { if (brain->setArchitecture (cycle[k])) ++switched; ms = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t0).count(); done = true; });
        // (wait for the hold itself to begin, then count over 300 ms and ask whether the hold was still running: a fixed
        //  sleep from the start overslept on a loaded CI machine and measured after the hold had ended)
        for (int w = 0; w < 400 && ! brain->debugInSwitchHold.load() && ! done.load(); ++w) std::this_thread::sleep_for (std::chrono::milliseconds (5));
        long c0[3]; for (int q = 0; q < 3; ++q) c0[q] = players[(size_t) q].blocks.load();
        std::this_thread::sleep_for (std::chrono::milliseconds (300));
        long played = 1L << 30; for (int q = 0; q < 3; ++q) played = std::min (played, players[(size_t) q].blocks.load() - c0[q]);
        const bool inside = brain->debugInSwitchHold.load();
        sw.join();
        if (cycle[k] != before) { ++realSwitches; holdsChecked += inside ? 1 : 0; minPlayedInHold = std::min (minPlayedInHold, inside ? played : minPlayedInHold); }
        maxSwitchMs = std::max (maxSwitchMs, ms);
        std::printf ("       -> %-6s %5.0f ms (waited %3.0f ms for the model, switched in %4.0f ms incl. the 1200 ms hold); during the hold each instance played >= %ld blocks\n", archName (cycle[k]), ms,
                     (double) brain->lastSwitchWaitMs.load(), (double) brain->lastSwitchMs.load(), played);
        if (k == 4) start (extra, 7);
        if (k == 9) { extra.stop = true; extra.th.join(); extra.inst.reset(); }
        // every playing instance picks the new size up within its next hops
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds (3);
        bool seen = false;
        while (! seen && std::chrono::steady_clock::now() < until)
        {
            seen = true; for (auto& p : players) seen = seen && p.inst->archSeen.load() == (int) cycle[k];
            std::this_thread::sleep_for (std::chrono::milliseconds (5));
        }
        allSeen = allSeen && seen;
        std::this_thread::sleep_for (std::chrono::milliseconds (100 + 40 * (k % 4)));
    }
    std::this_thread::sleep_for (std::chrono::milliseconds (500));
    for (auto& p : players) { p.stop = true; p.th.join(); }
    long blocks = 0, nf = 0, sil = 0; double maxMs = 0;
    for (auto& p : players) { blocks += p.blocks; nf += p.nonFinite; sil += p.silent; maxMs = std::max (maxMs, p.maxMs.load()); }
    blocks += extra.blocks; nf += extra.nonFinite; sil += extra.silent;
    CHECK (switched == (int) std::size (cycle), "%d size switches while 3 instances played (and a 4th came and went)", switched.load());
    CHECK (nf == 0, "%ld blocks played, no non-finite sample (%ld)", blocks, nf);
    CHECK (sil == 0, "no silent block: the sound never stopped for a switch (%ld silent)", sil);
    CHECK (allSeen, "every instance played the new size within its next hops, every time");
    {
        const Snapshot& S = brain->acquire(); const Arch a = S.arch; const int H = S.gru.gru.H, N = S.esn.N, e1 = S.vae.e1.out; brain->release();
        CHECK (a == Arch::Small && brain->architecture() == Arch::Small && H == archSpec (Arch::Small).gruH && N == archSpec (Arch::Small).esnN && e1 == archSpec (Arch::Small).enc1,
               "the published networks are the last size chosen (%s: gru %d, reservoir %d, enc %d)", archName (a), H, N, e1);
    }
    const int real = realSwitches;   // (counted from the size the brain actually had before each one: large -> large is no switch)
    CHECK (holdsChecked == real && minPlayedInHold >= 3, "the audio threads never waited for a switch: in each of the %d switches, while it held every lock it takes, every instance kept playing (>= %ld blocks in 300 ms)",
           holdsChecked, minPlayedInHold);
    std::printf ("       (slowest block %.2f ms while switching, %.2f ms before; slowest switch %.0f ms)\n", maxMs, baseMs, maxSwitchMs);
    CHECK (brain->stats.health.modelValid.load(), "the model is valid after it all");
    brain.reset();
    // every size's file is there, each the size it says
    int ok = 0;
    for (int a = 0; a < kArchCount; ++a) { Arch got; uint64_t st = 0; if (Brain::peekFile (dir + "/" + Brain::brainFileName ((Arch) a), got, st) && got == (Arch) a) ++ok; }
    CHECK (ok == 3, "each size's brain is in its own file, of its own size (%d of 3)", ok);
    testDir ("ns_arch_switch");
}

int main()
{
    if (const char* only = std::getenv ("ARCHCHECK_ONLY"); only && std::string (only) == "switch") { switchingWhilePlaying(); std::printf (fails ? "ArchCheck: %d FAILED\n" : "ArchCheck: all passed\n", fails); return fails ? 1 : 0; }
    std::mt19937 rng (1); std::uniform_real_distribution<float> u (-1, 1);
    auto tone = feed (toneAt, 6, "warm tungsten organ");
    auto hiss = feed ([&] (int) { return 0.2f * u (rng); }, 6, "dust and rain");
    auto toneHeld = feed (toneAt, 2, "warm tungsten organ", 48000 * 7);   // not fed: held out
    std::mt19937 rng2 (99); auto hissHeld = feed ([&] (int) { return 0.2f * u (rng2); }, 2, "dust and rain");
    std::vector<FeedItem> held = toneHeld; held.insert (held.end(), hissHeld.begin(), hissHeld.end());

    // ---- 1. shapes ---------------------------------------------------------------------------------------------
    std::printf ("1. shapes\n");
    for (int a = 0; a < kArchCount; ++a)
    {
        const Arch A = (Arch) a; const auto& S = archSpec (A);
        VAE v; v.init (1234, A); LatentGRU g; g.init (1235, A); EchoState e; e.init (1236, S.esnN); SpatialNet sp; sp.init (1238, A); RoomNet rm; rm.init (1239, A);
        const auto f = archParams (A);
        const bool widths = v.e1.out == S.enc1 && v.e2.out == S.enc2 && v.d1.out == S.dec1 && v.d2.out == S.dec2 && v.dout.in == S.dec2 && g.gru.H == S.gruH && e.N == S.esnN && sp.h1.out == S.gaussH;
        CHECK (widths && f.vae == v.ps.count() && f.gru == g.ps.count() && f.spatial == sp.ps.count() && f.room == rm.ps.count() && f.readout == e.Wout.size(),
               "%-6s enc %d-%d dec %d-%d gru %d reservoir %d: %zu learned parameters (vae %zu, gru %zu, spatial %zu, room %zu, readout %zu)",
               S.name, S.enc1, S.enc2, S.dec1, S.dec2, S.gruH, S.esnN, f.total(), f.vae, f.gru, f.spatial, f.room, f.readout);
    }
    {
        // medium = 1.3: the 1.3 widths, and from the same seeds the very weights 1.3 drew (the fixture's header holds
        // the 1.3 shape hash, checked in part 4)
        VAE v; v.init (7); const auto& M = archSpec (Arch::Medium);
        CHECK (M.enc1 == 128 && M.enc2 == 64 && M.dec1 == 128 && M.dec2 == 128 && M.gruH == kGruH && M.esnN == 256 && M.gaussH == 64 && v.ps.count() == 77956,
               "medium is the 1.3 network: 84-128-64-32 / 16-128-128-164, gru 96, reservoir 256 (%zu VAE parameters)", v.ps.count());
        // FNV-1a over every initial weight of a medium brain's models (VAE, GRU, reservoir, map, spatial, room at seeds
        // 1234..1239); 0x2b93d2920552b386 is what the unmodified 1.3 code (cf98240) gives for the same program
        auto fnv = [] (const void* p, size_t n, uint64_t h) { auto* b = (const unsigned char*) p; for (size_t i = 0; i < n; ++i) { h ^= b[i]; h *= 1099511628211ull; } return h; };
        auto hashPs = [&] (const ParamSet& ps, uint64_t h) { for (auto* q : ps.list) h = fnv (q->w.data(), q->w.size() * 4, h); return h; };
        uint64_t h = 1469598103934665603ull;
        { VAE a; a.init (1234); h = hashPs (a.ps, h); LatentGRU g; g.init (1235); h = hashPs (g.ps, h);
          EchoState e; e.init (1236); h = fnv (e.Win.data(), e.Win.size() * 4, h); h = fnv (e.W.data(), e.W.size() * 4, h); h = fnv (e.Wout.data(), e.Wout.size() * 4, h);
          SOM s; s.init (1237); h = fnv (s.w.data(), s.w.size() * 4, h); SpatialNet sp; sp.init (1238); h = hashPs (sp.ps, h); RoomNet rm; rm.init (1239); h = hashPs (rm.ps, h); }
       #if defined (__APPLE__)
        CHECK (h == 0x2b93d2920552b386ull, "a new medium brain starts from exactly the weights 1.2 drew (hash %016llx)", (unsigned long long) h);
       #else
        // (the reference was recorded on macOS: the standard library's random distributions draw different numbers on
        // libstdc++ and MSVC, so 1.2 itself drew different starting weights there; the weights' shapes are checked above)
        std::printf ("  info a new medium brain's starting weights hash %016llx here (the macOS reference is 2b93d2920552b386: distributions differ by platform)\n", (unsigned long long) h);
       #endif
        CHECK (archSpec (Arch::Small).enc1 < M.enc1 && archSpec (Arch::Large).enc1 > M.enc1 && archParams (Arch::Small).total() < archParams (Arch::Medium).total()
               && archParams (Arch::Large).total() > 2 * archParams (Arch::Medium).total(), "small < medium < large (%zu < %zu < %zu)",
               archParams (Arch::Small).total(), archParams (Arch::Medium).total(), archParams (Arch::Large).total());
    }

    // ---- 2. each size learns, saves and loads -------------------------------------------------------------------
    std::printf ("2. each size learns, saves, loads\n");
    for (int a = 0; a < kArchCount; ++a)
    {
        const Arch A = (Arch) a;
        const std::string dir = testDir (std::string ("ns_arch_") + archName (A));
        Brain::writeArchSetting (dir, A);
        double before = 0, after = 0; uint64_t steps = 0; float zA[kZ] {};
        {
            auto b = std::make_unique<Brain> (dir, false);
            CHECK (b->architecture() == A, "%-6s the folder's setting gives a %s brain", archName (A), archName (b->architecture()));
            auto ring = b->addFeeder();
            for (int k = 0; k < 200; ++k) { ring->push (tone[(size_t) k]); ring->push (hiss[(size_t) k]); }
            b->settings.plasticity = 0; b->trainFor (3); b->settings.plasticity = 1;   // the statistics, the replay: no step yet
            before = heldError (*b, held);
            size_t i = 200;
            for (int round = 0; round < 30; ++round)
            {
                for (int k = 0; k < 30; ++k) { ring->push (tone[i % tone.size()]); ring->push (hiss[i % hiss.size()]); ++i; }
                b->trainFor (40);
            }
            b->settings.intensive = true; b->trainFor (1500);
            after = heldError (*b, held); steps = b->stats.vaeSteps;
            const Snapshot& S = b->acquire(); float x[kFeat]; S.feat.apply (tone[300].x, x); S.vae.encode (x, tone[300].cond, zA); b->release();
            b->sync();
        }
        CHECK (after < 0.2 * before && steps > 1000, "%-6s learns: held-out error %.4f (untrained) -> %.4f in %llu steps", archName (A), before, after, (unsigned long long) steps);
        const std::string file = dir + "/" + Brain::brainFileName (A);
        Arch pa; uint64_t ps = 0;
        CHECK (Brain::peekFile (file, pa, ps) && pa == A && ps == steps && headerWord (file, 1) == (A == Arch::Medium ? 2u : 3u),
               "%-6s saved as %s (version %u, says %s, %llu steps)", archName (A), Brain::brainFileName (A).c_str(), headerWord (file, 1), archName (pa), (unsigned long long) ps);
        {
            auto b = std::make_unique<Brain> (dir, false);
            const Snapshot& S = b->acquire(); float x[kFeat], z[kZ]; S.feat.apply (tone[300].x, x); S.vae.encode (x, tone[300].cond, z); b->release();
            bool same = true; for (int j = 0; j < kZ; ++j) same = same && z[j] == zA[j];
            CHECK (b->stats.vaeSteps == steps && same, "%-6s loads back exactly (%llu steps, the same latent bit for bit)", archName (A), (unsigned long long) b->stats.vaeSteps.load());
            b->settings.frozen = true;
        }
    }

    // ---- 3. no size reads another's file ------------------------------------------------------------------------
    std::printf ("3. a file of another size is never read, never overwritten\n");
    {
        const std::string large = readAll (testDir ("ns_arch_large", false) + "/brain-large.nsb"), small = readAll (testDir ("ns_arch_small", false) + "/brain-small.nsb");
        const std::string dir = testDir ("ns_arch_wrong");
        fs::create_directories (dir);
        writeAll (dir + "/brain.nsb", large);         // a large brain where the medium one belongs
        writeAll (dir + "/brain-small.nsb", large);   // and where the small one belongs
        writeAll (dir + "/brain-large.nsb", small);   // a small one where the large one belongs
        for (int a = 0; a < kArchCount; ++a)
        {
            const Arch A = (Arch) a; Brain::writeArchSetting (dir, A);
            auto b = std::make_unique<Brain> (dir, false);
            CHECK (b->architecture() == A && b->stats.vaeSteps == 0, "%-6s refuses the %s brain in %s: starts new (%llu steps)", archName (A), A == Arch::Large ? "small" : "large",
                   Brain::brainFileName (A).c_str(), (unsigned long long) b->stats.vaeSteps.load());
            b->settings.frozen = true;
            b.reset();   // syncs: the file that is not its own is set aside first
        }
        int aside = 0, asideIntact = 0;
        for (auto& e : fs::directory_iterator (dir))
        {
            const auto n = e.path().filename().string();
            if (n.find ("-unreadable-") != std::string::npos) { ++aside; const auto d = readAll (e.path().string()); if (d == large || d == small) ++asideIntact; }
        }
        Arch got; uint64_t st;
        bool own = true; for (int a = 0; a < kArchCount; ++a) own = own && Brain::peekFile (dir + "/" + Brain::brainFileName ((Arch) a), got, st) && got == (Arch) a;
        CHECK (aside == 3 && asideIntact == 3 && own, "each was set aside unchanged (%d of 3), and each size wrote its own file in its place", asideIntact);
        // a memory of another size is not loaded
        Brain::writeArchSetting (dir, Arch::Medium);
        fs::create_directories (dir + "/memories"); writeAll (dir + "/memories/m1_9.nsb", large);
        { std::ofstream idx (dir + "/memories/index.txt"); idx << "m1_9.nsb\t9\t1700000000\ta large one, misplaced\n"; }
        auto b = std::make_unique<Brain> (dir, false); b->settings.frozen = true;
        const auto st0 = b->stats.vaeSteps.load();
        CHECK (b->memories().size() == 1 && ! b->recall ("m1_9.nsb") && b->stats.vaeSteps == st0, "a memory of another size is listed where it lies but never loaded into this one");
    }

    // ---- 4. compatibility with 1.3 ------------------------------------------------------------------------------
    std::printf ("4. a brain written by 1.3 (tests/data/brain/brain-v2-medium.nsb)\n");
    {
        const std::string fixture = readAll (std::string (NS_TEST_DATA_DIR) + "/brain/brain-v2-medium.nsb");
        std::ifstream ex (std::string (NS_TEST_DATA_DIR) + "/brain/brain-v2-medium.expected.txt");
        CHECK (fixture.size() == 916112 && ex.good(), "the fixture is there (%zu bytes)", fixture.size());
        const std::string dir = testDir ("ns_arch_legacy");
        fs::create_directories (dir); writeAll (dir + "/brain.nsb", fixture);
        CHECK (! fs::exists (dir + "/" + Brain::kSizeFile), "a 1.3 folder has no size setting: medium");
        auto b = std::make_unique<Brain> (dir, false); b->settings.frozen = true;
        std::string tok; uint64_t steps = 0; ex >> tok >> steps;
        CHECK (b->architecture() == Arch::Medium && b->stats.vaeSteps == steps && headerWord (dir + "/brain.nsb", 1) == 2, "it loads as the medium brain, %llu steps (the file says %llu)",
               (unsigned long long) b->stats.vaeSteps.load(), (unsigned long long) steps);
        // what 1.3 computed from it, for four frames: encoder, decoder, the dreamer, the reservoir, the map, the spatial net
        const Snapshot& S = b->acquire();
        double worst = 0; int compared = 0, bmuSame = 0, items = 0;
        std::map<std::string, std::vector<float>> want;
        auto readRow = [&] (std::vector<float>& v, int& n) { v.clear(); ex >> n; for (int k = 0; k < n; ++k) { std::string h; ex >> h; v.push_back ((float) std::strtod (h.c_str(), nullptr)); } };
        while (ex >> tok)
        {
            std::vector<float> v; int n = 0;
            if (tok == "bmu") { ex >> n; int bm = 0; ex >> bm; want["bmu"] = { (float) bm }; }
            else { readRow (v, n); want[tok] = v; }
            if (tok == "spl")   // the last row of an item: compute and compare
            {
                ++items;
                const auto& rx = want["rawx"]; const auto& cd = want["cond"];
                float xs[kFeat]; S.feat.apply (rx.data(), xs); for (auto& q : xs) q = std::clamp (q, -6.0f, 6.0f);
                float mu[kZ], lv[kZ], o[kOut]; S.vae.encode (xs, cd.data(), mu, lv); S.vae.decode (mu, cd.data(), o);
                float h[kMaxGruH] {}, zn[kZ]; std::mt19937 r (5); S.gru.step (mu, cd.data(), h, zn, 0.0f, r);
                std::vector<float> s ((size_t) S.esn.N, 0.0f); float in[EchoState::I]; std::copy (mu, mu + kZ, in); std::copy (cd.begin(), cd.end(), in + kZ);
                S.esn.advance (s.data(), in); S.esn.advance (s.data(), in); float ze[kZ]; S.esn.readout (s.data(), ze);
                float m[kSpatial], sl[kSpatial]; S.spatial.infer (mu, cd.data(), m, sl);
                auto cmp = [&] (const char* k, const float* got, int n2) { const auto& w = want[k]; for (int q = 0; q < n2 && q < (int) w.size(); ++q) { worst = std::max (worst, (double) std::abs (got[q] - w[(size_t) q]) / (1.0 + std::abs (w[(size_t) q]))); ++compared; } };
                cmp ("mu", mu, kZ); cmp ("lv", lv, kZ); cmp ("out", o, kOut); cmp ("gruz", zn, kZ); cmp ("gruh", h, kGruH); cmp ("esnz", ze, kZ); cmp ("spm", m, kSpatial); cmp ("spl", sl, kSpatial);
                if (S.som.bmu (mu) == (int) want["bmu"][0]) ++bmuSame;
            }
        }
        b->release();
        CHECK (items == 4 && compared > 1000 && worst < 1e-5 && bmuSame == 4, "it computes what 1.3 computed: %d values over %d frames, worst relative difference %.2g, the same stars (%d of 4)",
               compared, items, worst, bmuSame);
        b->sync();   // nothing learned: the merge adds nothing
        const std::string back = readAll (dir + "/brain.nsb");
        CHECK (back == fixture, "written back byte for byte as 1.3 wrote it (version 2, %zu bytes, %s)", back.size(), back == fixture ? "identical" : "DIFFERENT");
        CHECK (Brain::lockFileName (Arch::Medium) == "brain.lock" && Brain::brainFileName (Arch::Medium) == "brain.nsb" && Brain::memoriesFolderName (Arch::Medium) == "memories",
               "medium keeps 1.3's names: brain.nsb, brain.lock, memories/ (1.3 peers lock and merge the same file)");
        b.reset();
        // the small and large brains on the same folder leave it alone
        for (Arch A : { Arch::Small, Arch::Large })
        {
            Brain::writeArchSetting (dir, A);
            auto o = std::make_unique<Brain> (dir, false);
            CHECK (o->stats.vaeSteps == 0, "%s on a 1.3 folder: a new %s brain, the 1.3 one not read", archName (A), archName (A));
            o.reset();
        }
        CHECK (readAll (dir + "/brain.nsb") == fixture, "and brain.nsb is untouched by them");
        // a 1.3 memory: the same format, in memories/ with 1.3's index
        fs::create_directories (dir + "/memories"); writeAll (dir + "/memories/m1700000000_" + std::to_string (steps) + ".nsb", fixture);
        { std::ofstream idx (dir + "/memories/index.txt"); idx << "m1700000000_" << steps << ".nsb\t" << steps << "\t1700000000\tfirst night (1.3)\n"; }
        Brain::writeArchSetting (dir, Arch::Medium);
        auto m = std::make_unique<Brain> (dir, false); m->settings.frozen = true;
        m->reset();
        const auto mem = m->memories();
        CHECK (mem.size() == 1 && mem[0].label == "first night (1.3)" && m->recall (mem[0].file) && m->stats.vaeSteps == steps, "a 1.3 memory is listed and recalled (%llu steps)", (unsigned long long) m->stats.vaeSteps.load());
        m.reset();
        Brain::writeArchSetting (dir, Arch::Small);
        auto s2 = std::make_unique<Brain> (dir, false);
        CHECK (s2->memories().empty(), "the small brain lists its own memories (none), not medium's");
        s2->remember ("small one"); const auto sm = s2->memories();
        CHECK (sm.size() == 1 && fs::exists (dir + "/memories-small/index.txt"), "its memories go to memories-small/");
        s2.reset();
        Brain::writeArchSetting (dir, Arch::Medium);
        auto m2 = std::make_unique<Brain> (dir, false); m2->settings.frozen = true;
        CHECK (m2->memories().size() == 1, "and medium still lists only its own (%zu)", m2->memories().size());
    }

    // ---- 5. a shared setting; merges only within a size --------------------------------------------------------------
    std::printf ("5. the size is shared through the folder; sync merges only brains of the same size\n");
    {
        const std::string dir = testDir ("ns_arch_shared");
        auto a = std::make_unique<Brain> (dir), b = std::make_unique<Brain> (dir);   // two "processes" (their own trainer threads)
        auto ra = a->addFeeder(), rb = b->addFeeder();
        a->settings.intensive = b->settings.intensive = true;
        for (int k = 0; k < 400; ++k) { ra->push (tone[(size_t) k]); rb->push (hiss[(size_t) k]); }
        a->trainFor (200); b->trainFor (200); a->sync(); b->sync();
        Arch got; uint64_t medSteps = 0; Brain::peekFile (dir + "/brain.nsb", got, medSteps);
        CHECK (a->setArchitecture (Arch::Large), "one switches to large");
        bool followed = false;
        for (int k = 0; k < 300 && ! followed; ++k) { followed = b->architecture() == Arch::Large; std::this_thread::sleep_for (std::chrono::milliseconds (10)); }
        CHECK (followed && Brain::readArchSetting (dir) == Arch::Large, "the other follows through the folder's setting (brain-size.txt: %s)", archName (Brain::readArchSetting (dir)));
        std::this_thread::sleep_for (std::chrono::milliseconds (100));
        const std::string medAfterSwitch = readAll (dir + "/brain.nsb");
        Brain::peekFile (dir + "/brain.nsb", got, medSteps);
        for (int k = 0; k < 400; ++k) { ra->push (tone[(size_t) k + 100]); rb->push (hiss[(size_t) k + 100]); }
        a->trainFor (200); b->trainFor (200);
        const auto la = a->stats.vaeSteps.load(), lb = b->stats.vaeSteps.load();
        a->sync(); b->sync();
        uint64_t largeSteps = 0; Brain::peekFile (dir + "/brain-large.nsb", got, largeSteps);
        // (each side's count can already hold some of the other's: their trainers also merge every 30 s on their own)
        CHECK (got == Arch::Large && largeSteps > std::max (la, lb) + 100 && b->stats.merges.load() > 0, "the large brains merged with each other (%llu and %llu steps -> %llu in brain-large.nsb)",
               (unsigned long long) la, (unsigned long long) lb, (unsigned long long) largeSteps);
        CHECK (readAll (dir + "/brain.nsb") == medAfterSwitch, "and never into the medium brain: brain.nsb unchanged since the switch (%llu steps)", (unsigned long long) medSteps);
        CHECK (b->setArchitecture (Arch::Medium), "the other switches back to medium");
        followed = false;
        for (int k = 0; k < 300 && ! followed; ++k) { followed = a->architecture() == Arch::Medium; std::this_thread::sleep_for (std::chrono::milliseconds (10)); }
        std::this_thread::sleep_for (std::chrono::milliseconds (50));
        CHECK (followed && a->stats.vaeSteps.load() >= medSteps && b->stats.vaeSteps.load() >= medSteps, "both are back on the medium brain they had: nothing lost (%llu, %llu >= %llu steps)",
               (unsigned long long) a->stats.vaeSteps.load(), (unsigned long long) b->stats.vaeSteps.load(), (unsigned long long) medSteps);
        a->removeFeeder (ra); b->removeFeeder (rb);
        // refused while offline training runs
        std::vector<std::vector<FeedItem>> files { tone, hiss, tone };
        for (auto& f : files) for (auto& it : f) it.learn = true;
        std::atomic<bool> during { false };
        std::thread t ([&] { a->trainOffline (files, 30, 30); });
        bool refused = false;
        for (int k = 0; k < 2000 && ! refused; ++k)
        {
            if (a->offlineTrainingRunning()) { refused = ! a->setArchitecture (Arch::Small); during = true; }
            std::this_thread::sleep_for (std::chrono::milliseconds (1));
        }
        a->offline.cancel = true; t.join();
        CHECK (during && refused && a->architecture() == Arch::Medium, "a switch is refused while offline training runs (it keeps this size's best weights)");
        CHECK (a->setArchitecture (Arch::Small) && a->architecture() == Arch::Small, "and allowed once it has finished");
        a.reset(); b.reset();
        testDir ("ns_arch_shared");
    }

    switchingWhilePlaying();
    for (const char* d : { "ns_arch_small", "ns_arch_medium", "ns_arch_large", "ns_arch_wrong", "ns_arch_legacy" }) testDir (d);
    std::printf (fails ? "ArchCheck: %d FAILED\n" : "ArchCheck: all passed\n", fails);
    return fails ? 1 : 0;
}
