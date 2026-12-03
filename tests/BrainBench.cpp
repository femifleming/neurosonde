// BrainBench: measures the three brain sizes (small / medium / large) on this machine, the same way for each, and
// writes the table the network page and the README show. Nothing here is estimated:
//   parameters        counted from the networks themselves (and held to the formula in ml/Models.h)
//   memory            heap bytes in use (the allocator's own count) held by a brain after 10 minutes of learning,
//                     minus what was in use before it was made: weights, gradients, Adam moments, the replay and
//                     held-out frames, the reservoir's RLS matrix, the two published snapshots, scratch
//   file              the size of its brain file
//   train step        wall time of one gradient step as the trainer takes them (the VAE on 32 frames, the spatial
//                     network every 2nd step, the GRU on 8 x 25 frames every 4th), mean of 100
//   (every timing is this thread's CPU time, not wall time, so other programs' load does not inflate it (on Windows,
//   wall time); on the brains after all their learning, in 5 rounds that interleave the sizes, the median round; on the Mac
//   this program runs at the user-interactive QoS, i.e. on a performance core)
//   frame             wall time to take in one 10 ms frame (encode, the map, the reservoir's RLS update)
//   trainer cpu       live learning: per second of audio, 100 frames taken in, 50 steps, 10 publishes, as the
//                     trainer thread does it; the time that takes, as a share of one core
//   inference         the network's own work in one 10 ms hop on the audio thread (encode, dream, decode, the map,
//                     the spatial network), timed inside Instance::hop on the real code path: median and 99th pct
//   held-out error    responsiveness / capacity: the same 2 minutes of material (six kinds of sound, every 7th 2-s
//                     block held out and never heard), learned live in the same order; the eval-mode feature error
//                     on the held-out blocks after 30 s, 2 min and 10 min of learning (1.0 = knows nothing), each the
//                     mean over the window's second half (15-30 s, 60-120 s, 540-600 s): online learning leans
//                     towards whatever it heard last, so one evaluation alone swings with the material
// Usage: BrainBench [--quick] [--header <file>] [--markdown <file>]
#include "../Source/Core.h"
#include "TestDir.h"
#include <cstdio>
#include <ctime>
#include <cstring>
#if defined(__APPLE__)
 #include <malloc/malloc.h>
 #include <sys/sysctl.h>
 #include <pthread/qos.h>
#endif
using namespace ns;

static double heapInUse()
{
   #if defined(__APPLE__)
    malloc_statistics_t st {}; malloc_zone_statistics (nullptr, &st); return (double) st.size_in_use;
   #else
    return -1;
   #endif
}
static std::string machine()
{
   #if defined(__APPLE__)
    char buf[256] {}; size_t n = sizeof (buf);
    if (sysctlbyname ("machdep.cpu.brand_string", buf, &n, nullptr, 0) == 0) return buf;
   #endif
    return "unknown CPU";
}

// ---- the material: six kinds of sound, 20 s each, stereo, interleaved in 2-s blocks -----------------------------------
struct Material { std::vector<float> L, R; };
static Material makeMaterial (double seconds)
{
    const double sr = 48000; const size_t n = (size_t) (seconds * sr);
    Material m; m.L.assign (n, 0); m.R.assign (n, 0);
    uint32_t seed = 12345; auto rnd = [&] { seed = seed * 1664525u + 1013904223u; return (float) ((seed >> 8) & 0xffff) / 65535.0f; };
    double ksBuf[2048] {}; int ksLen = 200, ksPos = 0; float lp = 0, lp2 = 0, f1 = 0, f2 = 0;
    double phase[8] {};
    for (size_t i = 0; i < n; ++i)
    {
        const double t = (double) i / sr; const int block = (int) (t / 2.0), kind = block % 6; const double tb = std::fmod (t, 2.0);
        float l = 0, r = 0;
        switch (kind)
        {
            case 0: { // a melody: decaying harmonic notes, three a second, panned
                const int note = (int) (t * 3); static const int scale[] = { 0, 2, 4, 7, 9, 12, 14 };
                const double f = 220 * std::pow (2.0, scale[(note * 5 + block) % 7] / 12.0), env = std::exp (-std::fmod (t, 1 / 3.0) * 6);
                const double s = env * (0.25 * std::sin (2 * M_PI * f * t) + 0.08 * std::sin (4 * M_PI * f * t) + 0.04 * std::sin (6 * M_PI * f * t));
                const float pan = 0.5f + 0.4f * (float) std::sin (note * 1.7); l = (float) s * (1 - pan); r = (float) s * pan; break; }
            case 1: { // a drone, beating, wide
                l = (float) (0.18 * std::sin (2 * M_PI * 110 * t) + 0.12 * std::sin (2 * M_PI * 110.7 * t) + 0.05 * std::sin (2 * M_PI * 330.4 * t));
                r = (float) (0.18 * std::sin (2 * M_PI * 110.35 * t) + 0.12 * std::sin (2 * M_PI * 111.1 * t) + 0.05 * std::sin (2 * M_PI * 329.6 * t)); break; }
            case 2: { // noise swells through a moving low-pass, decorrelated
                const float c = 0.02f + 0.3f * (float) (0.5 + 0.5 * std::sin (t * 0.9)), a = (float) (0.3 * (0.5 + 0.5 * std::sin (t * 1.7)));
                lp += c * ((rnd() * 2 - 1) - lp); lp2 += c * ((rnd() * 2 - 1) - lp2); l = a * lp; r = a * lp2; break; }
            case 3: { // FM bells, one every 0.67 s at a new pitch
                const int k = (int) (t * 1.5); const double tk = std::fmod (t, 1 / 1.5), f = 300 + 400 * std::fmod (k * 0.618, 1.0);
                const double idx = 4 * std::exp (-tk * 3), env = std::exp (-tk * 2.5);
                const double s = 0.2 * env * std::sin (2 * M_PI * f * t + idx * std::sin (2 * M_PI * f * 1.41 * t));
                l = (float) s; r = (float) (s * 0.7); break; }
            case 4: { // plucked strings (Karplus-Strong), four a second
                if (std::fmod (t, 0.25) < 1.0 / sr)
                { ksLen = 60 + (int) (rnd() * 300); for (int k = 0; k < ksLen; ++k) ksBuf[k] = rnd() * 2 - 1; ksPos = 0; }
                const int nx = (ksPos + 1) % ksLen; const double y = ksBuf[ksPos]; ksBuf[ksPos] = 0.497 * (ksBuf[ksPos] + ksBuf[nx]); ksPos = nx;
                l = (float) (0.3 * y); r = (float) (0.25 * y); break; }
            default: { // a voice: a pulse train through two moving formants
                const double f0 = 130 + 40 * std::sin (t * 0.7);
                phase[0] += f0 / sr; float pulse = 0; if (phase[0] >= 1) { phase[0] -= 1; pulse = 1; }
                const double F1 = 500 + 300 * std::sin (t * 1.1), F2 = 1500 + 700 * std::sin (t * 0.8 + 1);
                // two resonators (two-pole), state in phase[1..4]
                auto reson = [&] (double F, double& y1, double& y2, double in) { const double rr = 0.985, w = 2 * M_PI * F / sr; const double y = in + 2 * rr * std::cos (w) * y1 - rr * rr * y2; y2 = y1; y1 = y; return y; };
                const double s = 0.02 * (reson (F1, phase[1], phase[2], pulse) + 0.6 * reson (F2, phase[3], phase[4], pulse));
                l = r = (float) s; f1 = f2 = 0; break; }
        }
        (void) tb;
        m.L[i] = l; m.R[i] = r;
    }
    return m;
}

struct Data { std::vector<FeedItem> items; std::vector<int> train, held; };
static Data analyse (const Material& m)
{
    Analyser a; a.prepare (48000); StereoAnalyser st; st.prepare (48000);
    static const char* notes[6] = { "a small melody, bright", "drone, beating, warm", "noise swells, rain", "bells, glass", "plucked strings, wood", "a voice, close" };
    std::array<std::array<float, kCond>, 6> cond; for (int k = 0; k < 6; ++k) cond[(size_t) k] = TextEmbed::embed (notes[k]);
    Data d; std::array<float, kSpatial> spat {}; std::vector<float> mono (480);
    const size_t hop = 480;
    for (size_t p = 0; p + hop <= m.L.size(); p += hop)
    {
        for (size_t k = 0; k < hop; ++k) mono[k] = 0.5f * (m.L[p + k] + m.R[p + k]);
        st.push (m.L.data() + p, m.R.data() + p, (int) hop, [&] (const std::array<float, kSpatial>& f) { spat = f; });
        a.push (mono.data(), (int) hop, [&] (const RawFrame& r)
        {
            const int idx = (int) d.items.size(), block = idx / 200, kind = block % 6;
            FeedItem it; toFeatures (r, it.x); std::copy (r.harm, r.harm + kHarm, it.harm); std::copy (r.noise, r.noise + kNoise, it.noise);
            std::copy (cond[(size_t) kind].begin(), cond[(size_t) kind].end(), it.cond); it.voiced = r.voicing; it.learn = r.loud > -60;
            it.hasSpat = r.loud > -60; std::copy (spat.begin(), spat.end(), it.spat);
            d.items.push_back (it);
            if (! it.learn) return;
            if (block % 7 == 3) { if (idx % 200 >= 5) d.held.push_back (idx); }   // (the first frames still see the block before)
            else d.train.push_back (idx);
        });
    }
    return d;
}

static double heldOutError (Brain& b, const Data& d)
{
    const Snapshot& S = b.acquire(); double e = 0; int n = 0;
    for (int i : d.held)
    {
        const auto& it = d.items[(size_t) i];
        float x[kFeat], mu[kZ], out[kOut]; S.feat.apply (it.x, x); for (auto& v : x) v = std::clamp (v, -6.0f, 6.0f);
        S.vae.encode (x, it.cond, mu); S.vae.decode (mu, it.cond, out);
        double s = 0; for (int k = 0; k < kFeat; ++k) s += (double) (out[k] - x[k]) * (out[k] - x[k]);
        e += s / kFeat; ++n;
    }
    b.release();
    return e / std::max (1, n);
}

struct Result { Arch arch; double params = 0, heapMB = 0, fileMB = 0, stepUs = 0, frameUs = 0, cpu = 0, inferUs = 0, inferP99 = 0, err30 = 0, err120 = 0, err600 = 0; size_t formula = 0, counted = 0;
                std::vector<double> steps, frames, cpus, infers, p99s; };

/** one size's brain, driven by this program (no trainer thread of its own) */
struct Bench
{
    using clk = std::chrono::steady_clock;
    Arch arch; const Data& d; const Material& m;
    std::shared_ptr<Brain> brain; std::shared_ptr<Brain::Ring> ring; std::string dir; size_t pos = 0; int sec = 0;
    Result r;
    double s30 = 0, s120 = 0, s600 = 0; int n30 = 0, n120 = 0, n600 = 0;
    Bench (Arch a, const Data& data, const Material& mat) : arch (a), d (data), m (mat)
    {
        r.arch = a;
        dir = testDir (std::string ("ns_bench_") + archName (a));
        Brain::writeArchSetting (dir, a);
        const double heap0 = heapInUse();
        brain = std::make_shared<Brain> (dir, false);
        if (brain->architecture() != a) { std::printf ("wrong size\n"); std::exit (1); }
        r.counted = brain->shape().trainable(); r.formula = archParams (a).total(); r.params = (double) r.counted;
        ring = brain->addFeeder();
        live (60, true);
        r.heapMB = heap0 >= 0 ? (heapInUse() - heap0 - (double) sizeof (Brain::Ring)) / 1048576.0 : -1;   // (the feed ring is an instance's)
    }
    /** seconds of live learning: per second of audio 100 frames, the trainer's work, 10 publishes (as the trainer
        thread does it); returns the trainer's busy share of each second, in % of one core */
    double live (int seconds, bool evaluate)
    {
        double busy = 0;
        for (int k = 0; k < seconds; ++k)
        {
            ++sec;
            for (int q = 0; q < 100; ++q) { ring->push (d.items[(size_t) d.train[pos % d.train.size()]]); ++pos; }
            const double c0 = Instance::threadCpuUs();
            brain->trainPending (100000);
            for (int q = 0; q < 10; ++q) brain->publishForTests();
            busy += (Instance::threadCpuUs() - c0) * 1e-6;
            if (! evaluate) continue;
            // (online learning leans towards what it heard last: each figure is the mean over the second half of its
            // window, 15-30 s, 60-120 s, 540-600 s, evaluated every 3 / 6 / 6 s)
            if (sec >= 15 && sec <= 30 && sec % 3 == 0) { s30 += heldOutError (*brain, d); ++n30; }
            if (sec >= 60 && sec <= 120 && sec % 6 == 0) { s120 += heldOutError (*brain, d); ++n120; }
            if (sec >= 540 && sec <= 600 && sec % 6 == 0) { s600 += heldOutError (*brain, d); ++n600; }
            if (sec % 60 == 0) { std::printf ("  %-6s %4d s learned: held-out %.4f, %llu steps\n", archName (arch), sec, heldOutError (*brain, d), (unsigned long long) brain->stats.vaeSteps.load()); std::fflush (stdout); }
        }
        return 100.0 * busy / std::max (1, seconds);
    }
    /** one round of timings on the warm brain (the rounds interleave the sizes: drift in the machine hits all three) */
    void timeRound()
    {
        r.cpus.push_back (live (10, false));
        {
            brain->trainSteps (20);
            const double c0 = Instance::threadCpuUs(); brain->trainSteps (100);
            r.steps.push_back ((Instance::threadCpuUs() - c0) / 100);
        }
        {   // one frame taken in (learning on, no steps: plasticity 0 skips the steps, not the frame)
            brain->settings.plasticity = 0;
            for (int k = 0; k < 500; ++k) ring->push (d.items[(size_t) d.train[(pos + (size_t) k) % d.train.size()]]);
            const double c0 = Instance::threadCpuUs(); brain->trainPending (100000);
            r.frames.push_back ((Instance::threadCpuUs() - c0) / 500);
            brain->settings.plasticity = 1;
        }
        {   // inference on the audio side, on the real code path (Instance::hop)
            brain->publishForTests();
            auto inst = std::make_unique<Instance> (brain);
            inst->prepare (48000, 480); inst->setNotes ("a small melody, bright");
            inst->params.dreamEngine = 2;   // both dreamers: the GRU and the reservoir, every hop
            std::vector<float> oL (480), oR (480); std::vector<double> us;
            const size_t hops = std::min<size_t> (m.L.size() / 480, 3000);
            for (size_t h = 0; h < hops; ++h)
            {
                inst->process (m.L.data() + h * 480, m.R.data() + h * 480, oL.data(), oR.data(), 480);
                if (h >= 200) us.push_back (inst->lastInferCpuUs.load());
            }
            std::sort (us.begin(), us.end());
            r.infers.push_back (us[us.size() / 2]); r.p99s.push_back (us[(size_t) (us.size() * 0.99)]);
        }
    }
    Result finish()
    {
        auto med = [] (std::vector<double> v) { std::sort (v.begin(), v.end()); return v.empty() ? 0.0 : v[v.size() / 2]; };
        r.stepUs = med (r.steps); r.frameUs = med (r.frames); r.cpu = med (r.cpus); r.inferUs = med (r.infers); r.inferP99 = med (r.p99s);
        r.err30 = s30 / std::max (1, n30); r.err120 = s120 / std::max (1, n120); r.err600 = s600 / std::max (1, n600);
        brain->removeFeeder (ring);
        brain->sync();
        { std::error_code ec; r.fileMB = (double) std::filesystem::file_size (brain->brainFile(), ec) / 1048576.0; }
        brain.reset();
        testDir (std::string ("ns_bench_") + archName (arch));
        return r;
    }
};

int main (int argc, char** argv)
{
    bool quick = false; std::string header, markdown;
    for (int i = 1; i < argc; ++i)
    {
        if (! std::strcmp (argv[i], "--quick")) quick = true;
        else if (! std::strcmp (argv[i], "--header") && i + 1 < argc) header = argv[++i];
        else if (! std::strcmp (argv[i], "--markdown") && i + 1 < argc) markdown = argv[++i];
    }
    const int seconds = quick ? 60 : 600;
    std::printf ("BrainBench on %s: %d s of live learning per size%s\n", machine().c_str(), seconds, quick ? " (quick)" : "");
    const auto m = makeMaterial (120);
    const auto d = analyse (m);
    std::printf ("material: 120 s, %zu frames, %zu learned from, %zu held out (every 7th 2-s block)\n", d.items.size(), d.train.size(), d.held.size());
   #if defined(__APPLE__)
    pthread_set_qos_class_self_np (QOS_CLASS_USER_INTERACTIVE, 0);   // (a performance core, as an audio thread gets)
   #endif
    Instance::timeCpu = true;
    // 1. each size: a new brain, 60 s of live learning (its memory measured then); 2. live learning on to `seconds`
    // (the held-out errors: every size has learned exactly the same frames, in the same order, with the same steps);
    // 3. the timings, in rounds over the three brains, interleaved, medians
    std::vector<std::unique_ptr<Bench>> bs;
    for (int a = 0; a < kArchCount; ++a) bs.push_back (std::make_unique<Bench> ((Arch) a, d, m));
    for (auto& b : bs) b->live (seconds - b->sec, true);
    for (int round = 0; round < (quick ? 3 : 5); ++round) for (auto& b : bs) b->timeRound();
    std::vector<Result> rs;
    for (auto& b : bs) rs.push_back (b->finish());
    // what else the machine was doing (CPU time is robust to it, not immune: caches and memory are shared)
    double load[3] { -1, -1, -1 };
   #if ! defined(_WIN32)
    getloadavg (load, 3);
   #endif
    std::printf ("load average while measuring (1 / 5 / 15 min): %.1f / %.1f / %.1f on %u hardware threads\n", load[0], load[1], load[2], std::thread::hardware_concurrency());
    int fails = 0;
    for (auto& r : rs) if (r.counted != r.formula) { std::printf ("FAIL %s: %zu parameters counted, formula says %zu\n", archName (r.arch), r.counted, r.formula); ++fails; }
    char date[32]; { const std::time_t t = std::time (nullptr); std::strftime (date, sizeof (date), "%Y-%m-%d", std::localtime (&t)); }
    auto k = [] (double p) { char b[32]; if (p >= 1e6) std::snprintf (b, sizeof (b), "%.2fM", p / 1e6); else std::snprintf (b, sizeof (b), "%.0fk", p / 1e3); return std::string (b); };
    std::string md;
    {
        char b[512];
        std::snprintf (b, sizeof (b), "| measured on %s, %s | small | medium | large |\n|---|---:|---:|---:|\n", machine().c_str(), date); md += b;
        auto row = [&] (const char* name, auto f) { md += "| "; md += name; md += " |"; for (auto& r : rs) { md += " "; md += f (r); md += " |"; } md += "\n"; };
        auto fmt = [] (const char* f, double v) { char c[64]; std::snprintf (c, sizeof (c), f, v); return std::string (c); };
        row ("learned parameters", [&] (const Result& r) { return k (r.params); });
        row ("trainer memory (heap in use)", [&] (const Result& r) { return r.heapMB < 0 ? std::string ("n/a") : fmt ("%.1f MB", r.heapMB); });
        row ("brain file", [&] (const Result& r) { return fmt ("%.2f MB", r.fileMB); });
        row ("one training step", [&] (const Result& r) { return fmt ("%.0f µs", r.stepUs); });
        row ("one frame taken in", [&] (const Result& r) { return fmt ("%.0f µs", r.frameUs); });
        row ("trainer CPU, learning live", [&] (const Result& r) { return fmt ("%.1f %% of a core", r.cpu); });
        row ("inference per 10 ms hop (median)", [&] (const Result& r) { return fmt ("%.1f µs", r.inferUs); });
        row ("inference per hop (99th pct)", [&] (const Result& r) { return fmt ("%.1f µs", r.inferP99); });
        row ("held-out error after 30 s", [&] (const Result& r) { return fmt ("%.3f", r.err30); });
        if (! quick) row ("held-out error after 2 min", [&] (const Result& r) { return fmt ("%.3f", r.err120); });
        if (! quick) row ("held-out error after 10 min", [&] (const Result& r) { return fmt ("%.3f", r.err600); });
    }
    std::printf ("\n%s\n", md.c_str());
    if (! markdown.empty()) { std::ofstream o (markdown); o << md; }
    if (! header.empty() && ! quick)
    {
        std::ofstream o (header);
        o << "// Generated by tests/BrainBench.cpp (BrainBench --header): the three brain sizes, measured on one machine, not\n"
             "// estimated. Shown on the network page next to the size choice, labelled with the machine and date.\n"
             "// Material: 2 min of six kinds of sound (melody, drone, noise swells, FM bells, plucked strings, a voice),\n"
             "// learned live at 100 frames / 50 steps per second; held-out error = eval-mode feature MSE on blocks never heard,\n"
             "// averaged over 15-30 s, 60-120 s and 540-600 s of learning. Times are CPU time of the measuring thread.\n"
             "#pragma once\nnamespace ns::ml\n{\n"
             "struct ArchMeasured { double params, heapMB, fileMB, stepUs, frameUs, trainerCpu, inferUs, inferP99Us, err30s, err2min, err10min; };\n";
        o << "inline constexpr const char* kArchMeasuredOn = \"" << machine() << "\";\n";
        o << "inline constexpr const char* kArchMeasuredDate = \"" << date << "\";\n";
        { char b[200]; std::snprintf (b, sizeof (b), "// (the machine's load average while measuring, 1 / 5 / 15 min: %.1f / %.1f / %.1f on %u hardware threads)\n", load[0], load[1], load[2], std::thread::hardware_concurrency()); o << b; }
        o << "inline constexpr ArchMeasured kArchMeasured[3] = {\n";
        for (auto& r : rs)
        {
            char b[400];
            std::snprintf (b, sizeof (b), "    { %.0f, %.2f, %.3f, %.1f, %.1f, %.2f, %.2f, %.2f, %.4f, %.4f, %.4f },   // %s\n",
                           r.params, r.heapMB, r.fileMB, r.stepUs, r.frameUs, r.cpu, r.inferUs, r.inferP99, r.err30, r.err120, r.err600, archName (r.arch));
            o << b;
        }
        o << "};\n} // namespace ns::ml\n";
        std::printf ("wrote %s\n", header.c_str());
    }
    // sanity: every size learned something, and the inference fits the hop many times over
    for (auto& r : rs)
    {
        if (! (r.err30 > 0 && r.err30 < 1.0)) { std::printf ("FAIL %s did not learn in 30 s (held-out %.3f)\n", archName (r.arch), r.err30); ++fails; }
        if (! (r.inferP99 < 5000)) { std::printf ("FAIL %s inference %.0f µs per hop (the hop is 10 ms)\n", archName (r.arch), r.inferP99); ++fails; }
    }
    std::printf (fails ? "BrainBench: %d FAILED\n" : "BrainBench: done\n", fails);
    return fails ? 1 : 0;
}
