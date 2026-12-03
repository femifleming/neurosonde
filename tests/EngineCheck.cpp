// Every synthesis engine on its own, driven by controls like the network's (a harmonic spectrum with formants, a
// noisy one, pitches from 55 Hz to 1.76 kHz, onsets), at character 0, 0.5 and 1: finite, bounded, audible, at a
// level near the harmonic engine's, and well inside real time. Then the output limiter: nothing above the ceiling,
// sample-exact latency, bit-transparent below the ceiling.
//   clang++ -std=c++20 -O2 -ISource tests/EngineCheck.cpp -framework Accelerate -o /tmp/enginecheck && /tmp/enginecheck
#include "dsp/Synths.h"
#include "dsp/Limiter.h"
#include <chrono>
#include <memory>
#include <cstdio>
#include <cstdlib>
#include <string>
using namespace ns; using namespace ns::dsp;
static int fails = 0;
#define CHECK(c, ...) do { std::printf ((c) ? "  ok   " : "  FAIL "); std::printf (__VA_ARGS__); std::printf ("\n"); if (! (c)) ++fails; } while (0)

static Control makeControl (float f0, bool noisy, float loud, int hop)
{
    Control c;
    c.f0 = f0; c.voicing = noisy ? 0.1f : 0.9f; c.loud = loud; c.flatness = noisy ? 0.5f : 0.05f; c.flux = noisy ? 3 : 0.5f;
    c.centroid = noisy ? 4000 : f0 * 4; c.gate = 1; c.onset = hop % 40 == 0;
    for (int i = 0; i < kMel; ++i)
    {
        const float hz = melToHz (hzToMel (30) + (hzToMel (16000) - hzToMel (30)) * (i + 1) / (kMel + 1));
        // a spectral tilt with two formants (a vowel-ish envelope), or flat noise
        float db = noisy ? loud - 6 - 3 * std::log2 (hz / 1000 + 1) : loud - 6 * std::log2 (std::max (1.0f, hz / f0));
        if (! noisy) db += 12 * std::exp (-std::pow (std::log2 (hz / 700), 2) * 8) + 9 * std::exp (-std::pow (std::log2 (hz / 1800), 2) * 8);
        c.mel[i] = db;
    }
    float hs = 0; for (int k = 0; k < kHarm; ++k) { c.harm[k] = 1.0f / (k + 1); hs += c.harm[k]; } for (auto& h : c.harm) h /= hs;
    for (int b = 0; b < kNoise; ++b) c.noise[b] = loud - 31 - (noisy ? 2 : 30) - b * 0.3f;   // the analysis' scale: per-bin power, white noise ~ loud - 31
    for (int i = 0; i < kChroma; ++i) c.chroma[i] = i == 9 ? 0.5f : 0.05f;
    for (int j = 0; j < kZ; ++j) c.z[j] = std::sin (hop * 0.01f + j);
    return c;
}

int main()
{
    const float sr = 48000; const int hop = 480;
    // a corpus for grains / mosaic / tape: 20 s of a melody, units every 160 ms
    Corpus corpus; corpus.prepare (sr, 60);
    {
        std::vector<float> a ((size_t) (20 * sr));
        for (size_t i = 0; i < a.size(); ++i) { const double t = i / sr; const double f = 220 * std::pow (2.0, ((int) (t * 3) % 7) / 12.0); a[i] = (float) (0.3 * std::sin (2 * M_PI * f * t) * std::exp (-std::fmod (t, 0.333) * 4)); }
        corpus.write (a.data(), (int) a.size());
        for (int64_t s = 0; s + 7680 < (int64_t) a.size(); s += 7680)
        {
            Unit u; u.start = s; u.len = 7680; u.loud = -20; u.f0 = 220; for (int j = 0; j < kZ; ++j) u.z[(size_t) j] = std::sin (s * 1e-4f + j); corpus.add (u);
        }
    }
    std::printf ("engines, level-matched to the decoded loudness, -18 dBFS (5 s each, 4 pitches x tonal/noisy x character 0 / 0.5 / 1):\n");
    double refRms = 0;
    for (int m = 0; m < (int) Mode::Count; ++m)
    {
        if (m == (int) Mode::Shortwave) continue;   // an outside source: checked on its own below
        auto synth = std::make_unique<Synth>();
        synth->prepare (sr, hop, &corpus);
        synth->matchLevels = std::getenv ("NS_RAW") == nullptr;
        double worstPk = 0, sumRms = 0, worstCpu = 0; int nRuns = 0, silent = 0; bool finite = true;
        for (float ch : { 0.0f, 0.5f, 1.0f })
            for (float f0 : { 55.0f, 220.0f, 880.0f, 1760.0f })
                for (bool noisy : { false, true })
                {
                    synth->layers = {}; synth->layers[0] = { m, true, 1.0f, 0.0f, ch };
                    std::vector<float> L (hop), R (hop);
                    double e = 0, pk = 0; long n = 0;
                    const auto t0 = std::chrono::steady_clock::now();
                    for (int h = 0; h < (int) (5 * sr / hop); ++h)
                    {
                        synth->setControl (makeControl (f0, noisy, -18, h));
                        std::fill (L.begin(), L.end(), 0.0f); std::fill (R.begin(), R.end(), 0.0f);
                        synth->render (L.data(), R.data(), hop, Combine::Stack, 0);
                        for (int i = 0; i < hop; ++i)
                        {
                            if (! std::isfinite (L[(size_t) i]) || ! std::isfinite (R[(size_t) i])) finite = false;
                            if (h > 50) { e += 0.5 * (L[(size_t) i] * L[(size_t) i] + R[(size_t) i] * R[(size_t) i]); pk = std::max (pk, (double) std::max (std::abs (L[(size_t) i]), std::abs (R[(size_t) i]))); ++n; }
                        }
                    }
                    const double cpu = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count() / 5.0;
                    const double rms = std::sqrt (e / std::max (1L, n));
                    worstPk = std::max (worstPk, pk); worstCpu = std::max (worstCpu, cpu); sumRms += 20 * std::log10 (rms + 1e-9); ++nRuns;
                    if (rms < 1e-4) ++silent;
                    if (std::getenv ("NS_VERBOSE") && std::string (std::getenv ("NS_VERBOSE")) == modeName (m))
                        std::printf ("      ch %.1f f0 %6.0f %s  rms %6.1f dB  peak %6.2f\n", ch, f0, noisy ? "noisy" : "tonal", 20 * std::log10 (rms + 1e-9), pk);
                }
        const double meanDb = sumRms / nRuns;
        if (m == 0) refRms = meanDb;
        const bool ok = finite && worstPk < 4.0 && silent <= 4 && worstCpu < 0.15 && (std::getenv ("NS_RAW") || std::abs (meanDb + 18) < 4.5);
        CHECK (ok, "%-9s mean level %6.1f dB (%+5.1f vs harmonic)  peak %5.2f  silent runs %d/24  cpu %4.1f%% of real time", modeName (m), meanDb, meanDb - refRms, worstPk, silent, worstCpu * 100);
    }

    std::printf ("pitch (autocorrelation, tonal, character 0.3):\n");
    // (1.3: the new pitched engines join: tract, reed, flute, resonators, rossler, psola, fof, trainlets)
    for (int m : { (int) Mode::Harmonic, (int) Mode::Table, (int) Mode::Voice, (int) Mode::FM, (int) Mode::Bowed, (int) Mode::Scanned, (int) Mode::Pulsar,
                   (int) Mode::Tract, (int) Mode::Reed, (int) Mode::Flute, (int) Mode::Resonators, (int) Mode::Rossler, (int) Mode::Psola, (int) Mode::Fof,
                   (int) Mode::Trainlets })
    {
        float worst = 0;
        for (float f0 : { 110.0f, 220.0f, 440.0f, 880.0f })
        {
            auto synth = std::make_unique<Synth>(); synth->prepare (sr, hop, &corpus);
            synth->layers = {}; synth->layers[0] = { m, true, 1.0f, 0.0f, 0.3f };
            std::vector<float> L (hop), R (hop), rec;
            for (int h = 0; h < 200; ++h)
            {
                auto c = makeControl (f0, false, -18, h); c.onset = false;
                synth->setControl (c);
                std::fill (L.begin(), L.end(), 0.0f); std::fill (R.begin(), R.end(), 0.0f);
                synth->render (L.data(), R.data(), hop, Combine::Stack, 0);
                if (h >= 150) for (int i = 0; i < hop; ++i) rec.push_back (L[(size_t) i] + R[(size_t) i]);
            }
            // the strongest autocorrelation peak within 2.2x either side of the intended period (an octave error either
            // way shows up), then the shortest lag that is nearly as strong
            const double T = sr / f0;
            const int lo = std::max (2, (int) (T / 2.2)), hi = (int) (T * 2.2) + 2, n = (int) rec.size() - hi - 2;
            std::vector<double> ac ((size_t) hi + 3);
            double e0 = 0; for (int i = 0; i < n; ++i) e0 += rec[(size_t) i] * rec[(size_t) i];
            for (int lag = lo - 1; lag <= hi + 1; ++lag) { double a2 = 0; for (int i = 0; i < n; ++i) a2 += rec[(size_t) i] * rec[(size_t) (i + lag)]; ac[(size_t) lag] = a2 / (e0 + 1e-12); }
            double best = -1; int bl = 0;
            for (int lag = lo; lag <= hi; ++lag) if (ac[(size_t) lag] > best && ac[(size_t) lag] >= ac[(size_t) lag - 1] && ac[(size_t) lag] >= ac[(size_t) lag + 1]) { best = ac[(size_t) lag]; bl = lag; }
            {
                const int c0 = (int) std::lround (bl / 2.0); int cb = 0; double cv = -1;
                for (int lag = std::max (lo, c0 - 2); lag <= std::min (hi, c0 + 2); ++lag) if (ac[(size_t) lag] > cv) { cv = ac[(size_t) lag]; cb = lag; }
                if (cb > 0 && cv > 0.9 * best) bl = cb;
            }
            float est = 0;
            if (bl > 0) { const double a = ac[(size_t) bl - 1], b = ac[(size_t) bl], c = ac[(size_t) bl + 1]; const double d = 0.5 * (a - c) / (a - 2 * b + c); est = (float) (sr / (bl + d)); }
            const float cents = est > 0 ? 1200 * std::log2 (est / f0) : 9999;
            // an octave error counts as wrong
            worst = std::max (worst, std::abs (cents));
            if (std::getenv ("NS_PITCH")) std::printf ("      %-9s %6.1f Hz -> %7.1f Hz (%+.1f cents, ac %.2f)\n", modeName (m), f0, est, cents, best);
        }
        CHECK (worst < 25, "%-9s worst pitch error %.1f cents (110 / 220 / 440 / 880 Hz)", modeName (m), worst);
    }

    std::printf ("limiter:\n");
    {
        Limiter lim; lim.prepare (sr, 2);
        std::mt19937 rng (5); std::normal_distribution<float> nd;
        const float ceil = std::pow (10.0f, -1.0f / 20);
        std::vector<float> a (48000), b (48000);
        for (size_t i = 0; i < a.size(); ++i) { const float burst = (i / 4800) % 2 ? 8.0f : 0.3f; a[i] = nd (rng) * burst; b[i] = std::sin (i * 0.05f) * burst * 1.3f; }
        float* ch[2] = { a.data(), b.data() };
        lim.process (ch, 2, (int) a.size(), ceil, Limiter::Clean);
        float pk = 0; for (size_t i = 0; i < a.size(); ++i) pk = std::max (pk, std::max (std::abs (a[i]), std::abs (b[i])));
        CHECK (pk <= ceil + 1e-6f && lim.outOvers == 0, "clean: input up to +24 dBFS, output peak %.4f <= ceiling %.4f, %ld samples were above the ceiling going in", pk, ceil, lim.overs);
        Limiter soft; soft.prepare (sr, 2);
        for (size_t i = 0; i < a.size(); ++i) { a[i] = nd (rng) * 6; b[i] = nd (rng) * 6; }
        soft.process (ch, 2, (int) a.size(), ceil, Limiter::Soft);
        pk = 0; for (size_t i = 0; i < a.size(); ++i) pk = std::max (pk, std::max (std::abs (a[i]), std::abs (b[i])));
        CHECK (pk <= ceil + 1e-6f, "soft: output peak %.4f <= ceiling", pk);
        // latency and transparency: a quiet signal comes out exactly, delayed by latency()
        Limiter t; t.prepare (sr, 2);
        std::vector<float> x (4096), y (4096), x0;
        for (size_t i = 0; i < x.size(); ++i) x[i] = 0.25f * std::sin (i * 0.031f) + (i == 1000 ? 0.4f : 0.0f);
        x0 = x; y = x; float* c2[2] = { x.data(), y.data() };
        t.process (c2, 2, (int) x.size(), ceil, Limiter::Clean);
        const int L = t.latency(); float err = 0;
        for (size_t i = (size_t) L; i < x.size(); ++i) err = std::max (err, std::abs (x[i] - x0[i - (size_t) L]));
        CHECK (err == 0.0f, "transparent below the ceiling, delayed by exactly %d samples (%.2f ms): max difference %.1e", L, 1000.0 * L / sr, err);
        // 96 kHz, 64 channels (Neurogrande)
        Limiter big; big.prepare (96000, 64);
        std::vector<std::vector<float>> bufs (64, std::vector<float> (9600));
        std::vector<float*> ptr; for (auto& v : bufs) { for (auto& s2 : v) s2 = nd (rng) * 3; ptr.push_back (v.data()); }
        big.process (ptr.data(), 64, 9600, 1.0f, Limiter::Clean);
        pk = 0; for (auto& v : bufs) for (float s2 : v) pk = std::max (pk, std::abs (s2));
        CHECK (pk <= 1.0f && big.latency() > 100, "64 channels at 96 kHz, linked: peak %.4f, look-ahead %d samples", pk, big.latency());
    }
    // ---- merge and imprint: unity level, a real blend at every morph, the envelope really carried
    {
        const float sr = 48000; const int hop = 480; Corpus cc; cc.prepare (sr);
        auto render = [&] (int comb, float morph, int only, int mA, int mB)
        {
            auto s = std::make_unique<Synth>(); s->prepare (sr, hop, &cc); s->matchLevels = true; s->layers = {};
            if (only != 1) s->layers[0] = { mA, true, 1.0f, 0.0f, 0.5f };
            if (only != 0) s->layers[1] = { mB, true, 1.0f, 0.0f, 0.5f };
            std::vector<float> L (hop), R (hop), out;
            for (int h = 0; h < (int) (3 * sr / hop); ++h)
            {
                s->setControl (makeControl (220.0f * (1 + (h / 50) % 3 * 0.25f), false, -18, h));
                std::fill (L.begin(), L.end(), 0.0f); std::fill (R.begin(), R.end(), 0.0f);
                s->render (L.data(), R.data(), hop, (Combine) comb, morph);
                if (h > 50) out.insert (out.end(), L.begin(), L.end());
            }
            return out;
        };
        auto db = [] (const std::vector<float>& x) { double e = 0; for (float v : x) e += v * v; return 10 * std::log10 (e / x.size() + 1e-20); };
        // log spectrum (fine) and its envelope (smoothed over a third of an octave), 100 Hz .. 8 kHz
        auto logSpec = [&] (const std::vector<float>& x, bool envelope)
        {
            RealFFT f; const int N = 4096; f.init (N); std::vector<float> fr (N); std::vector<std::complex<float>> X (N / 2 + 1); std::vector<double> m (N / 2 + 1, 0.0);
            for (size_t at = 0; at + N <= x.size(); at += N / 2) { for (int i = 0; i < N; ++i) fr[(size_t) i] = x[at + (size_t) i] * (0.5f - 0.5f * std::cos (kTwoPi * i / N)); f.forward (fr.data(), X.data()); for (int k = 0; k <= N / 2; ++k) m[(size_t) k] += std::norm (X[(size_t) k]); }
            std::vector<double> out;
            for (int k = 9; k < 683; ++k)
            {
                double v = m[(size_t) k];
                if (envelope) { const int w = std::max (25, k / 6); double a2 = 0; for (int j = k - w; j <= k + w; ++j) a2 += m[(size_t) j]; v = a2 / (2 * w + 1); }
                out.push_back (std::log (v + 1e-12));
            }
            return out;
        };
        auto r = [] (const std::vector<double>& a, const std::vector<double>& b2)
        { double ma = 0, mb = 0; for (size_t i = 0; i < a.size(); ++i) { ma += a[i]; mb += b2[i]; } ma /= a.size(); mb /= a.size();
          double xy = 0, xx = 0, yy = 0; for (size_t i = 0; i < a.size(); ++i) { xy += (a[i] - ma) * (b2[i] - mb); xx += (a[i] - ma) * (a[i] - ma); yy += (b2[i] - mb) * (b2[i] - mb); } return xy / std::sqrt (xx * yy + 1e-30); };
        const int mA = (int) Mode::Harmonic, mB = (int) Mode::Strings;
        const auto A = render (0, 0, 0, mA, mB), B = render (0, 0, 1, mA, mB);
        const auto one = render (2, 0, 0, mA, mB);   // merge with one layer: the layer, at its level
        CHECK (std::abs (db (one) - db (A)) < 0.7, "merge, one layer: comes back at its own level (%.1f dB against %.1f)", db (one), db (A));
        const auto fA = logSpec (A, false), fB = logSpec (B, false);
        const auto m0 = render (2, 0, -1, mA, mB), m5 = render (2, 0.5f, -1, mA, mB), m1 = render (2, 1, -1, mA, mB);
        const auto f0 = logSpec (m0, false), f5 = logSpec (m5, false), f1 = logSpec (m1, false);
        CHECK (r (f0, fA) > r (f0, fB) && r (f1, fB) > r (f1, fA) && r (f5, fA) > 0.55 && r (f5, fB) > 0.55 && r (f0, fB) > r (fA, fB) + 0.08,
               "merge blends at every morph: at 0 like the first (r %.2f / %.2f), at 0.5 both (%.2f / %.2f), at 1 like the second (%.2f / %.2f)",
               r (f0, fA), r (f0, fB), r (f5, fA), r (f5, fB), r (f1, fA), r (f1, fB));
        CHECK (std::abs (db (m5) - 0.5 * (db (A) + db (B))) < 3, "merge keeps the level: %.1f dB between layers at %.1f and %.1f", db (m5), db (A), db (B));
        const auto eA = logSpec (A, true), eB = logSpec (B, true);
        const auto i0 = render (3, 0, -1, mA, mB), i1 = render (3, 1, -1, mA, mB);
        const auto ei0 = logSpec (i0, true), ei1 = logSpec (i1, true), fi0 = logSpec (i0, false), fi1 = logSpec (i1, false);
        auto dist = [] (const std::vector<double>& a, const std::vector<double>& b2)   // mean |dB| apart, levels aligned
        { double ma = 0, mb = 0; for (size_t i = 0; i < a.size(); ++i) { ma += a[i]; mb += b2[i]; } ma /= a.size(); mb /= a.size();
          double d = 0; for (size_t i = 0; i < a.size(); ++i) d += std::abs ((a[i] - ma) - (b2[i] - mb)); return 4.343 * d / a.size(); };
        CHECK (dist (ei0, eA) < 0.6 * dist (ei0, eB) && r (fi0, fB) > r (fi0, fA), "imprint at 0: the first layer's envelope (%.1f dB from it, %.1f from the other's) on the second's detail (r %.2f vs %.2f)", dist (ei0, eA), dist (ei0, eB), r (fi0, fB), r (fi0, fA));
        CHECK (dist (ei1, eB) < 0.6 * dist (ei1, eA) && r (fi1, fA) > r (fi1, fB), "imprint at 1: the reverse: the second's envelope (%.1f dB from it, %.1f from the other's) on the first's detail (r %.2f vs %.2f)", dist (ei1, eB), dist (ei1, eA), r (fi1, fA), r (fi1, fB));
        CHECK (std::abs (db (i0) - db (B)) < 3 && std::abs (db (i1) - db (A)) < 3, "imprint keeps the level (%.1f / %.1f dB)", db (i0), db (i1));
        // four layers, each a tone of its own (300, 700, 1500, 3100 Hz): every one is in the merge; at 0.5 about equally
        {
            const float hz[4] = { 300, 700, 1500, 3100 };
            auto tones = [&] (float morph, double* lvl)
            {
                float ww[4]; float s = 0; const float pos = morph * 3, sg = 2.4f, den = 2 * sg * sg;
                for (int j = 0; j < 4; ++j) { const float d = j - pos; ww[j] = std::exp (-d * d / den); s += ww[j]; } for (auto& v : ww) v /= s;
                SpectralCombiner sc; sc.prepare(); std::vector<float> y;
                for (int i = 0; i < 48000; ++i) { float x[4]; for (int l = 0; l < 4; ++l) x[l] = 0.25f * std::sin (kTwoPi * hz[l] * i / sr); const float o = sc.process (x, ww, 0); if (i > 4096) y.push_back (o); }
                for (int l = 0; l < 4; ++l) { double re = 0, im = 0; for (size_t i = 0; i < y.size(); ++i) { const double ph = kTwoPi * hz[l] * (i + 4097) / sr; re += y[i] * std::cos (ph); im += y[i] * std::sin (ph); }
                                              lvl[l] = 20 * std::log10 (2 * std::sqrt (re * re + im * im) / y.size() + 1e-12); }
            };
            double a5[4], a0[4]; tones (0.5f, a5); tones (0.0f, a0);
            const double lo5 = *std::min_element (a5, a5 + 4), hi5 = *std::max_element (a5, a5 + 4);
            CHECK (hi5 - lo5 < 5 && a0[3] > a0[0] - 18 && a0[0] > a0[3],
                   "merge of four layers: all four spectra in it (morph 0.5: %.1f %.1f %.1f %.1f dB; morph 0: %.1f %.1f %.1f %.1f)", a5[0], a5[1], a5[2], a5[3], a0[0], a0[1], a0[2], a0[3]);
        }
        // the layer rows show who takes part: merge at morph 0 (the first full, the second blended in), imprint (both)
        {
            auto shownAt = [&] (int comb, float morph, float out[2])
            {
                auto s = std::make_unique<Synth>(); s->prepare (sr, hop, &cc); s->layers = {};
                s->layers[0] = { mA, true, 1.0f, 0.0f, 0.5f }; s->layers[1] = { mB, true, 1.0f, 0.0f, 0.5f };
                std::vector<float> L (hop), R (hop); s->setControl (makeControl (220, false, -18, 0));
                s->render (L.data(), R.data(), hop, (Combine) comb, morph); out[0] = s->lastW[0]; out[1] = s->lastW[1];
            };
            float mg0[2], mg5[2], im0[2]; shownAt (2, 0, mg0); shownAt (2, 0.5f, mg5); shownAt (3, 0, im0);
            CHECK (mg0[0] > 0.99f && mg0[1] > 0.4f && mg0[1] < 0.95f && mg5[0] > 0.99f && mg5[1] > 0.99f && im0[0] > 0.99f && im0[1] > 0.99f,
                   "the layer rows show who takes part: merge at 0 %.2f / %.2f, at 0.5 %.2f / %.2f; imprint %.2f / %.2f", mg0[0], mg0[1], mg5[0], mg5[1], im0[0], im0[1]);
        }
    }
    // ---- merge and imprint, measured as a listener would (regressions from the acceptance suite, 2026-11-30)
    {
        const float sr = 48000;
        // third-octave band levels (dB, 125 Hz .. 8 kHz) of a signal, Welch 4096
        auto bands = [&] (const std::vector<float>& x)
        {
            RealFFT f; const int N = 4096; f.init (N); std::vector<float> fr (N), pw (N / 2 + 1); std::vector<double> P (N / 2 + 1, 0.0);
            for (size_t at = 0; at + N <= x.size(); at += N / 2) { for (int i = 0; i < N; ++i) fr[(size_t) i] = x[at + (size_t) i] * (0.5f - 0.5f * std::cos (kTwoPi * i / N)); f.power (fr.data(), pw.data()); for (int k = 0; k <= N / 2; ++k) P[(size_t) k] += pw[(size_t) k]; }
            std::vector<double> b;
            for (double lo = 125; lo < 8000; lo *= std::pow (2.0, 1.0 / 3)) { double e = 0; for (int k = (int) (lo * N / sr); k < (int) (lo * std::pow (2.0, 1.0 / 3) * N / sr); ++k) e += P[(size_t) k]; b.push_back (10 * std::log10 (e + 1e-30)); }
            return b;
        };
        auto rms = [] (const std::vector<float>& x) { double e = 0; for (float v : x) e += v * v; return 10 * std::log10 (e / std::max<size_t> (1, x.size()) + 1e-20); };
        // merge, four layers (four tones), with the synth's own morph weights: at either end of the morph the farthest
        // layer is still clearly there (it was 13.6 dB under the leader at morph 0, and the acceptance suite heard it missing)
        {
            const float hz[4] = { 300, 700, 1500, 3100 };
            auto tones = [&] (float morph, double* lvl)
            {
                const bool live[4] = { true, true, true, true }; float ww[4]; Synth::mergeWeights (live, morph, ww);
                SpectralCombiner sc; sc.prepare(); std::vector<float> y;
                for (int i = 0; i < 48000; ++i) { float x[4]; for (int l = 0; l < 4; ++l) x[l] = 0.25f * std::sin (kTwoPi * hz[l] * i / sr); const float o = sc.process (x, ww, 0); if (i > 4096) y.push_back (o); }
                for (int l = 0; l < 4; ++l) { double re = 0, im = 0; for (size_t i = 0; i < y.size(); ++i) { const double ph = kTwoPi * hz[l] * (i + 4097) / sr; re += y[i] * std::cos (ph); im += y[i] * std::sin (ph); }
                                              lvl[l] = 20 * std::log10 (2 * std::sqrt (re * re + im * im) / y.size() + 1e-12); }
            };
            double a0[4], a1[4]; tones (0.0f, a0); tones (1.0f, a1);
            CHECK (a0[3] > a0[0] - 8 && a0[0] > a0[3] + 1 && a1[0] > a1[3] - 8 && a1[3] > a1[0] + 1,
                   "merge, four layers, the synth's weights: every layer clearly in at the ends of the morph, the near one leading (morph 0: %.1f %.1f %.1f %.1f dB; 1: %.1f %.1f %.1f %.1f)",
                   a0[0], a0[1], a0[2], a0[3], a1[0], a1[1], a1[2], a1[3]);
        }
        // imprint: a steep envelope (noise low-passed at 1.5 kHz, falling 24 dB an octave above) onto white noise: the
        // output wears that envelope over its whole range, ~55 dB (the old per-bin gain cap of 18 dB flattened it), at
        // the layers' level
        {
            std::vector<float> e0, c0, y; uint32_t r = 99, q = 7; SVF lp, lp2; lp.set (1500, 0.7f, sr); lp2.set (1500, 0.7f, sr);
            SpectralCombiner sc; sc.prepare();
            for (int i = 0; i < 4 * 48000; ++i)
            {
                r = r * 1664525u + 1013904223u; q = q * 22695477u + 1u;
                const float ne = lp2.lp (lp.lp (0.4f * ((float) (r >> 8) / 8388608.0f - 1))), nc = 0.1f * ((float) (q >> 8) / 8388608.0f - 1);
                float x[4] = { ne, nc, 0, 0 }; const float w[4] = { 1, 0, 0, 0 };
                const float o = sc.process (x, w, 2);
                if (i >= 48000) { e0.push_back (x[0]); c0.push_back (x[1]); }
                if (i >= 48000 + SpectralCombiner::N) y.push_back (o);
            }
            const auto be = bands (e0), by = bands (y);
            double me = 0, my = 0; for (size_t i = 0; i < be.size(); ++i) { me += be[i]; my += by[i]; } me /= be.size(); my /= be.size();
            double d = 0, lo = 1e9, hi = -1e9; for (size_t i = 0; i < be.size(); ++i) { d += std::abs ((be[i] - me) - (by[i] - my)); lo = std::min (lo, be[i]); hi = std::max (hi, be[i]); }
            d /= be.size(); if (std::getenv ("NS_BANDS")) { for (size_t i = 0; i < be.size(); ++i) std::printf (" %5.1f/%5.1f", be[i] - me, by[i] - my); std::printf ("\n"); }
            CHECK (d < 2 && hi - lo > 40 && std::abs (rms (y) - 0.5 * (rms (e0) + rms (c0))) < 4,
                   "imprint, a steep envelope (%.0f dB deep, 125 Hz - 8 kHz) on noise: worn %.1f dB (mean third-octave) from it; level %.1f dB, layers %.1f / %.1f", hi - lo, d, rms (y), rms (e0), rms (c0));
        }
        // imprint: an envelope where the carrier has nothing (noise under 1 kHz onto a 3 kHz tone) still comes back at the
        // layers' level, and the envelope is voiced (the acceptance suite heard -30 dB)
        {
            std::vector<float> e0, c0, y; uint32_t r = 5; SVF lp; lp.set (600, 0.7f, sr); double ph = 0;
            SpectralCombiner sc; sc.prepare();
            for (int i = 0; i < 4 * 48000; ++i)
            {
                r = r * 1664525u + 1013904223u; const float nz = lp.lp (0.5f * ((float) (r >> 8) / 8388608.0f - 1));
                float x[4] = { nz, (float) (0.1 * std::sin (ph)), 0, 0 }; ph += kTwoPi * 3000 / sr; const float w[4] = { 1, 0, 0, 0 };
                const float o = sc.process (x, w, 2);
                if (i >= 48000) { e0.push_back (x[0]); c0.push_back (x[1]); }
                if (i >= 48000 + SpectralCombiner::N) y.push_back (o);
            }
            const auto be = bands (e0), by = bands (y);
            double r2 = 0, ma = 0, mb = 0; for (size_t i = 0; i < be.size(); ++i) { ma += be[i]; mb += by[i]; } ma /= be.size(); mb /= be.size();
            double sab = 0, saa = 0, sbb = 0; for (size_t i = 0; i < be.size(); ++i) { sab += (be[i] - ma) * (by[i] - mb); saa += (be[i] - ma) * (be[i] - ma); sbb += (by[i] - mb) * (by[i] - mb); } r2 = sab / std::sqrt (saa * sbb + 1e-30);
            CHECK (std::abs (rms (y) - rms (e0)) < 4 && r2 > 0.8, "imprint where the carrier is silent: at the envelope layer's level (%.1f dB against %.1f) and wearing its envelope (r %.2f)", rms (y), rms (e0), r2);
        }
        // imprint onto struck engines (the harmonic engine's envelope on modal, gendy, tape, bowed): no clicks the two
        // layers stacked do not have (the acceptance suite counted 7-31 after the onsets), peaks bounded
        {
            const int hop = 480; Corpus cc; cc.prepare (sr, 60);
            { std::vector<float> a ((size_t) (20 * sr)); for (size_t i = 0; i < a.size(); ++i) { const double t = i / sr; a[i] = (float) (0.3 * std::sin (2 * M_PI * 220 * std::pow (2.0, ((int) (t * 3) % 7) / 12.0) * t) * std::exp (-std::fmod (t, 0.333) * 4)); }
              cc.write (a.data(), (int) a.size());
              for (int64_t s0 = 0; s0 + 7680 < (int64_t) a.size(); s0 += 7680) { Unit u; u.start = s0; u.len = 7680; u.loud = -20; u.f0 = 220; for (int j = 0; j < kZ; ++j) u.z[(size_t) j] = std::sin (s0 * 1e-4f + j); cc.add (u); } }
            auto clicks = [] (const std::vector<float>& x)
            {
                const size_t N = x.size(); std::vector<float> d (N, 0.0f); for (size_t i = 2; i < N; ++i) d[i] = std::abs (x[i] - 2 * x[i - 1] + x[i - 2]);
                const int W = 480; double acc = 0; for (size_t i = 0; i < N && i < (size_t) (2 * W); ++i) acc += d[i] * d[i];
                int c = 0; int64_t last = -100000;
                for (size_t i = W; i + W < N; ++i) { const double local = std::sqrt (acc / (2 * W)) + 1e-5; if (d[i] > 12 * local && d[i] > 0.02f && (int64_t) i - last > 480) { ++c; last = (int64_t) i; } acc += d[i + W] * d[i + W] - d[i - W] * d[i - W]; if (acc < 0) acc = 0; }
                return c;
            };
            std::string bad; int worst = 0;
            for (int m : { (int) Mode::Modal, (int) Mode::Gendy, (int) Mode::Tape, (int) Mode::Bowed, (int) Mode::Membrane })
            {
                auto run = [&] (int comb, float morph, float* peak)
                {
                    auto s2 = std::make_unique<Synth>(); s2->prepare (sr, hop, &cc); s2->layers = {};
                    s2->layers[0] = { m, true, 1.0f, 0.0f, 0.3f }; s2->layers[1] = { (int) Mode::Harmonic, comb >= 0, 1.0f, 0.0f, 0.3f };
                    if (comb < 0) comb = 0;   // (the struck engine alone: its own attacks)
                    std::vector<float> L (hop), R (hop), out; *peak = 0;
                    for (int h = 0; h < (int) (4 * sr / hop); ++h)
                    {
                        auto c = makeControl (220.0f * std::pow (2.0f, (float) ((h / 50) % 5) / 12.0f), false, -18, h); c.onset = h % 50 == 0;
                        s2->setControl (c); std::fill (L.begin(), L.end(), 0.0f); std::fill (R.begin(), R.end(), 0.0f);
                        s2->render (L.data(), R.data(), hop, (Combine) comb, morph);
                        if (h > 50) { for (int i = 0; i < hop; ++i) { out.push_back (0.5f * (L[(size_t) i] + R[(size_t) i])); *peak = std::max (*peak, std::abs (L[(size_t) i])); } }
                    }
                    return out;
                };
                float pkS, pkI, pkA; const auto st = run (0, 0, &pkS), im = run (3, 1.0f, &pkI), alone = run (-1, 0, &pkA);
                const int cs = std::max (clicks (st), clicks (alone)), ci = clicks (im); worst = std::max (worst, ci - cs);
                if (ci > cs + 1 || pkI > 2 * pkS + 0.05f) { char b[200]; std::snprintf (b, sizeof b, "  %s: %d clicks (stacked %d, alone %d), peak %.2f (stacked %.2f)", modeName (m), ci, clicks (st), clicks (alone), pkI, pkS); bad += b; }
            }
            CHECK (bad.empty(), "imprint of the harmonic engine's envelope on struck engines: no clicks beyond the stack's or the engine's own (worst %+d)%s", worst, bad.c_str());
        }
    }
    // ---- every engine through every combine mode: with the harmonic engine both ways round, and the newer engines
    // with each other: finite, at the layers' level, no clicks the layers do not have, peaks bounded
    {
        const float sr2 = 48000; const int hop2 = 480;
        std::vector<float> swsrc ((size_t) (10 * sr2));
        { uint32_t rr = 7; for (size_t i = 0; i < swsrc.size(); ++i) { rr = rr * 1664525u + 1013904223u; swsrc[i] = 0.2f * (float) std::sin (2 * M_PI * 700 * i / sr2) * (0.6f + 0.4f * (float) std::sin (i * 1e-4)) + 0.02f * ((rr >> 9) / 4194304.0f - 1); } }
        struct Out { std::vector<float> y; bool finite = true; float peak = 0; };
        auto render = [&] (int comb, float morph, int only, int mA, int mB)
        {
            auto s = std::make_unique<Synth>(); s->prepare (sr2, hop2, &corpus); s->matchLevels = true; s->layers = {};
            if (only != 1) s->layers[0] = { mA, true, 1.0f, 0.0f, 0.5f };
            if (only != 0) s->layers[1] = { mB, true, 1.0f, 0.0f, 0.5f };
            Out o; std::vector<float> L (hop2), R (hop2); long pos = 0;
            for (int h = 0; h < (int) (2 * sr2 / hop2); ++h)
            {
                s->setControl (makeControl (220.0f * (1 + (h / 50) % 3 * 0.25f), (h / 75) % 2 == 1, -18, h));
                s->shortwave.setSource (swsrc.data() + (pos % (long) (swsrc.size() - hop2)), nullptr, hop2); pos += hop2;
                std::fill (L.begin(), L.end(), 0.0f); std::fill (R.begin(), R.end(), 0.0f);
                s->render (L.data(), R.data(), hop2, (Combine) comb, morph);
                for (int i = 0; i < hop2; ++i) { if (! std::isfinite (L[(size_t) i]) || ! std::isfinite (R[(size_t) i])) o.finite = false; o.peak = std::max (o.peak, std::abs (L[(size_t) i])); }
                if (h > 40) o.y.insert (o.y.end(), L.begin(), L.end());
            }
            return o;
        };
        auto lev = [] (const std::vector<float>& x) { double e = 0; for (float v : x) e += v * v; return 10 * std::log10 (e / std::max<size_t> (1, x.size()) + 1e-20); };
        auto clicks = [] (const std::vector<float>& x)
        {
            const size_t N = x.size(); std::vector<float> d (N, 0.0f); for (size_t i = 2; i < N; ++i) d[i] = std::abs (x[i] - 2 * x[i - 1] + x[i - 2]);
            const int W = 480; double acc = 0; for (size_t i = 0; i < N && i < (size_t) (2 * W); ++i) acc += d[i] * d[i];
            int c = 0; int64_t last = -100000;
            for (size_t i = W; i + W < N; ++i) { const double local = std::sqrt (acc / (2 * W)) + 1e-5; if (d[i] > 12 * local && d[i] > 0.02f && (int64_t) i - last > 480) { ++c; last = (int64_t) i; } acc += d[i + W] * d[i + W] - d[i - W] * d[i - W]; if (acc < 0) acc = 0; }
            return c;
        };
        int pairs = 0, renders = 0; std::string bad;
        auto pairTest = [&] (int mA, int mB)
        {
            const auto A = render (0, 0, 0, mA, mB), B = render (0, 0, 1, mA, mB);
            const int cA = clicks (A.y), cB = clicks (B.y); ++pairs;
            for (int c = 0; c < 4; ++c) for (float m : { 0.0f, 0.5f, 1.0f })
            {
                if (c == 0 && m != 0.0f) continue;
                const auto y = render (c, m, -1, mA, mB); ++renders;
                const double l = lev (y.y); const int cl = clicks (y.y); const bool im = c == 3;
                const double lo = std::min (lev (A.y), lev (B.y)), hi = std::max (lev (A.y), lev (B.y));
                const bool ok = y.finite && y.peak <= (im ? 4.0f : 2.0f) * std::max (A.peak, B.peak) + 0.05f
                                && l > lo - (im ? 15 : 9) && l < hi + (c == 0 ? 7 : 4) && cl <= std::max (cA, cB) * 2 + 3;
                if (! ok) { char buf[200]; std::snprintf (buf, sizeof buf, "  %s %s+%s %.1f (%.1f dB, peak %.2f, %d clicks)", combineName (c), modeName (mA), modeName (mB), m, l, y.peak, cl); bad += buf; }
            }
        };
        for (int m = 0; m < (int) Mode::Count; ++m) { pairTest (0, m); if (m != 0) pairTest (m, 0); }
        const int nw[] = { (int) Mode::Modal, (int) Mode::Membrane, (int) Mode::FM, (int) Mode::Bowed, (int) Mode::Scanned, (int) Mode::Pulsar, (int) Mode::Swarm, (int) Mode::Shortwave, (int) Mode::EarTones, (int) Mode::Grains };
        for (int i = 0; i < 10; ++i) pairTest (nw[i], nw[(i + 3) % 10]);
        CHECK (bad.empty(), "every engine through stack, morph, merge and imprint: %d pairs, %d renders: finite, level, no new clicks%s", pairs, renders, bad.c_str());
    }
    // ---- the shortwave engine plays its outside source, once per segment however many layers read it
    {
        const float sr = 48000; const int n = 480;
        Synth syn; Corpus corpus2; syn.prepare (sr, n, &corpus2); syn.matchLevels = false;
        for (int l = 0; l < Synth::kLayers; ++l) syn.layers[(size_t) l].on = false;
        syn.layers[0] = { (int) Mode::Shortwave, true, 1, 0, 0.0f };
        Control c; c.loud = -20; syn.setControl (c);
        std::vector<float> src (n * 4), L (n), R (n), out;
        for (int i = 0; i < n * 4; ++i) src[(size_t) i] = 0.3f * std::sin (i * 0.05f);
        for (int b = 0; b < 40; ++b)
        {
            syn.shortwave.setSource (src.data() + (b % 4) * n, nullptr, n);
            std::fill (L.begin(), L.end(), 0.0f); std::fill (R.begin(), R.end(), 0.0f);
            syn.render (L.data(), R.data(), n / 2, Combine::Stack, 0); syn.render (L.data() + n / 2, R.data() + n / 2, n / 2, Combine::Stack, 0);   // two segments
            if (b >= 30) out.insert (out.end(), L.begin(), L.end());
        }
        float err = 0; for (size_t i = 0; i < out.size(); ++i) err = std::max (err, std::abs (out[i] - src[(size_t) (i % (size_t) (n * 4))] * 0.5f * std::sqrt (2.0f)) );
        float pk = 0; for (float v : out) pk = std::max (pk, std::abs (v));
        CHECK (pk > 0.1f && std::isfinite (pk), "shortwave engine: plays its source (peak %.3f)", pk);
        // level matching moves the gain smoothly: while the network's loudness jumps between -10 and -40 dB every
        // segment, the output stays a smooth sine (a gain step per segment was heard as crackle)
        {
            Synth s3; s3.prepare (sr, n, &corpus2); s3.matchLevels = true;
            for (int l = 0; l < Synth::kLayers; ++l) s3.layers[(size_t) l].on = false;
            s3.layers[0] = { (int) Mode::Shortwave, true, 1, 0, 0.0f };
            std::vector<float> s3src (n), y; double ph3 = 0;
            for (int b = 0; b < 300; ++b)
            {
                Control c3; c3.loud = (b / 3) % 2 ? -10.0f : -40.0f; s3.setControl (c3);
                for (int i = 0; i < n; ++i) { s3src[(size_t) i] = 0.3f * (float) std::sin (ph3); ph3 += 0.05; }
                s3.shortwave.setSource (s3src.data(), nullptr, n);
                std::fill (L.begin(), L.end(), 0.0f); std::fill (R.begin(), R.end(), 0.0f);
                s3.render (L.data(), R.data(), n, Combine::Stack, 0);
                if (b >= 60) y.insert (y.end(), L.begin(), L.end());
            }
            float d2 = 0, pk3 = 0;
            for (size_t i = 2; i < y.size(); ++i) { d2 = std::max (d2, std::abs (y[i] - 2 * y[i - 1] + y[i - 2])); pk3 = std::max (pk3, std::abs (y[i])); }
            const float smooth = pk3 * 0.05f * 0.05f;   // a sine's own largest second difference
            CHECK (d2 < smooth * 2.5f && pk3 > 0.01f, "level matching glides: no steps while the level jumps (largest second difference %.5f, a smooth sine's %.5f)", d2, smooth);
        }
        // two layers on the shortwave engine read the same samples (the source advances once per segment)
        Synth s2; s2.prepare (sr, n, &corpus2); s2.matchLevels = false;
        for (int l = 0; l < Synth::kLayers; ++l) s2.layers[(size_t) l].on = false;
        s2.layers[0] = { (int) Mode::Shortwave, true, 1, 0, 0.0f }; s2.layers[1] = { (int) Mode::Shortwave, true, 1, 0, 0.0f };
        s2.setControl (c);
        std::vector<float> a1 (n), a2 (n), b1 (n), b2 (n);
        float worst = 0;
        for (int b = 0; b < 20; ++b)
        {
            syn.shortwave.setSource (src.data(), nullptr, n); s2.shortwave.setSource (src.data(), nullptr, n);
            std::fill (a1.begin(), a1.end(), 0.0f); std::fill (a2.begin(), a2.end(), 0.0f); std::fill (b1.begin(), b1.end(), 0.0f); std::fill (b2.begin(), b2.end(), 0.0f);
            syn.render (a1.data(), a2.data(), n, Combine::Stack, 0); s2.render (b1.data(), b2.data(), n, Combine::Stack, 0);
            if (b > 10)
            {
                double xy = 0, xx = 0, yy = 0;
                for (int i = 0; i < n; ++i) { xy += (double) a1[(size_t) i] * b1[(size_t) i]; xx += (double) a1[(size_t) i] * a1[(size_t) i]; yy += (double) b1[(size_t) i] * b1[(size_t) i]; }
                worst = std::max (worst, (float) (1.0 - xy / std::sqrt (xx * yy + 1e-30)));
            }
        }
        CHECK (worst < 1e-4f, "shortwave engine: two layers read the same samples (1 - correlation %.2e)", worst);
        // nothing to play: silent
        syn.shortwave.setSource (nullptr, nullptr, 0); std::fill (L.begin(), L.end(), 0.0f);
        for (int b = 0; b < 5; ++b) syn.render (L.data(), R.data(), n, Combine::Stack, 0);
        pk = 0; for (float v : L) pk = std::max (pk, std::abs (v));
        CHECK (pk == 0.0f, "shortwave engine: no source, silence");
        (void) err;
    }
    // ---- the ear tones track the input's pitch: the difference tone the primaries make sits on it (or an interval off it)
    {
        const float sr = 48000;
        auto settle = [&] (EarToneEngine& e, const Control& c, int ms)
        { std::vector<float> l (480), r (480); for (int k = 0; k < ms / 10; ++k) { e.setControl (c, 0.4f); std::fill (l.begin(), l.end(), 0.0f); std::fill (r.begin(), r.end(), 0.0f); e.render (l.data(), r.data(), 480); } };
        EarToneEngine e; e.prepare (sr);
        Control c; c.loud = -20; c.f0 = 500; c.earMode = 1; c.earGlideMs = 20;
        bool ok = true; float worst = 0;
        for (float hz : { 110.0f, 196.0f, 261.6f, 440.0f, 880.0f })
        {
            c.earF0 = hz; c.earInterval = 0; settle (e, c, 300);
            const float cents = std::abs (1200 * std::log2 (e.differenceTone() / std::min (hz, 1200.0f)));
            worst = std::max (worst, cents); ok = ok && cents < 2;
        }
        CHECK (ok, "ear tones track the input: difference tone within %.2f cents of 110 / 196 / 262 / 440 / 880 Hz (ignoring the pitch source's 500 Hz)", worst);
        c.earF0 = 200; c.earInterval = 3; settle (e, c, 300);
        CHECK (std::abs (e.differenceTone() - 300) < 0.5f, "interval: a fifth above 200 Hz -> %.2f Hz", e.differenceTone());
        c.earInterval = 1; settle (e, c, 300);
        CHECK (std::abs (e.differenceTone() - 100) < 0.5f, "interval: an octave below 200 Hz -> %.2f Hz", e.differenceTone());
        // glide: 40 ms vs 400 ms after a jump 200 -> 400 Hz, measured 50 ms in
        auto after = [&] (float glideMs)
        {
            EarToneEngine g; g.prepare (sr); Control k = c; k.earInterval = 0; k.earGlideMs = glideMs; k.earF0 = 200; settle (g, k, 2000);
            k.earF0 = 400; settle (g, k, 50); return g.differenceTone();
        };
        const float fast = after (10), slow = after (400);
        CHECK (fast > 390 && slow < 300, "glide: 50 ms after a jump to 400 Hz, 10 ms glide is at %.1f Hz, 400 ms glide at %.1f Hz", fast, slow);
        // no confident pitch to track (noise, speech, the radio; or released with hold off): the network's f0 stands in
        // and the ear tones still sound, from the first frame (a fresh engine, nothing ever tracked) and after a release
        for (int fresh = 1; fresh >= 0; --fresh)
        {
            EarToneEngine g; g.prepare (sr); EarToneEngine& x = fresh ? g : e;
            Control k = c; k.earF0 = 0; k.earInterval = 0; k.f0 = 260; k.loud = -24; k.earMode = fresh ? 1 : 2; settle (x, k, 400);
            std::vector<float> l (4800), r (4800); x.setControl (k, 0.4f); x.render (l.data(), r.data(), 4800);
            double e2 = 0; for (float v : l) e2 += (double) v * v; const double db = 10 * std::log10 (e2 / l.size() + 1e-20);
            CHECK (db > -40 && std::abs (x.differenceTone() - 260) < 0.5f, "tracking with no confident pitch (%s, %s): falls back to the network's f0 (difference %.2f Hz for 260) and sounds (%.1f dBFS)",
                   fresh ? "never tracked" : "released", fresh ? "track" : "track + harmonies", x.differenceTone(), db);
        }
        // "follow the pitch source" still follows f0
        c.earMode = 0; c.f0 = 330; c.earF0 = 100; settle (e, c, 400);
        CHECK (std::abs (e.differenceTone() - 330) < 0.5f, "pitch source mode follows the control's f0: %.2f Hz", e.differenceTone());
    }
    // ---- membrane and bowed play the decoded pitch at every level (-40 .. -6 dBFS), with and without strikes; the
    // membrane's partial at f0 is (about) its strongest. YIN, the median over 10 windows of the last 2 s.
    {
        const float sr = 48000;
        auto yin = [&] (const std::vector<float>& x, size_t from) -> double
        {
            const size_t n = 4096; const int tauMax = (int) (sr / 50), tauMin = (int) (sr / 1500), W = (int) n - tauMax;
            if (from + n > x.size()) return 0;
            std::vector<double> d ((size_t) tauMax + 1, 0.0), cm ((size_t) tauMax + 1, 1.0);
            for (int tau = 1; tau <= tauMax; ++tau) { double s = 0; for (int i = 0; i < W; ++i) { const double q = x[from + (size_t) i] - x[from + (size_t) (i + tau)]; s += q * q; } d[(size_t) tau] = s; }
            double run = 0; for (int tau = 1; tau <= tauMax; ++tau) { run += d[(size_t) tau]; cm[(size_t) tau] = d[(size_t) tau] * tau / (run + 1e-20); }
            for (int tau = tauMin; tau < tauMax; ++tau)
                if (cm[(size_t) tau] < 0.2)
                {
                    while (tau + 1 < tauMax && cm[(size_t) tau + 1] < cm[(size_t) tau]) ++tau;
                    const double a = cm[(size_t) tau - 1], b = cm[(size_t) tau], q = cm[(size_t) tau + 1], den = a - 2 * b + q;
                    return sr / (tau + (std::abs (den) > 1e-12 ? 0.5 * (a - q) / den : 0));
                }
            return 0;
        };
        auto goertzel = [&] (const std::vector<float>& x, double hz)
        {
            double re = 0, im = 0; const size_t N = std::min<size_t> (x.size(), 16384);
            for (size_t i = 0; i < N; ++i) { const double w = 0.5 - 0.5 * std::cos (2 * M_PI * i / N), p = 2 * M_PI * hz * i / sr; re += x[i] * w * std::cos (p); im += x[i] * w * std::sin (p); }
            return std::sqrt (re * re + im * im);
        };
        for (int m : { (int) Mode::Membrane, (int) Mode::Bowed, (int) Mode::Tract, (int) Mode::Reed })   // (1.3: + tract, reed)
        {
            float worst = 0, worstRel = 0; int runs = 0, bad = 0; char where[160] = "";
            for (float f0 : { 110.0f, 220.0f, 440.0f, 880.0f })
                for (float loud : { -40.0f, -30.0f, -20.0f, -12.0f, -6.0f })
                    for (float ch : { 0.0f, 0.5f, 1.0f })
                        for (bool strikes : { false, true })
                        {
                            if (m == (int) Mode::Bowed && strikes) continue;
                            auto synth = std::make_unique<Synth>(); synth->prepare (sr, hop, &corpus);
                            synth->layers = {}; synth->layers[0] = { m, true, 1.0f, 0.0f, ch };
                            std::vector<float> L (hop), R (hop), rec;
                            for (int h = 0; h < 400; ++h)
                            {
                                auto c = makeControl (f0, false, loud, h); c.onset = strikes ? h % 40 == 0 : h == 0;
                                synth->setControl (c);
                                std::fill (L.begin(), L.end(), 0.0f); std::fill (R.begin(), R.end(), 0.0f);
                                synth->render (L.data(), R.data(), hop, Combine::Stack, 0);
                                if (h >= 200) for (int i = 0; i < hop; ++i) rec.push_back (0.5f * (L[(size_t) i] + R[(size_t) i]));
                            }
                            std::vector<double> fs; for (size_t at = 8000; at + 5000 < rec.size(); at += 9000) fs.push_back (yin (rec, at));
                            std::sort (fs.begin(), fs.end()); const double p = fs[fs.size() / 2];
                            const float cents = p > 0 ? (float) std::abs (1200 * std::log2 (p / f0)) : 9999.0f;
                            float rel = 0;
                            if (m == (int) Mode::Membrane)
                            {
                                double mx = 0; for (double hz = 60; hz < 2500; hz += 4) mx = std::max (mx, goertzel (rec, hz));
                                double a = 0; for (double hz = f0 - 3; hz <= f0 + 3; hz += 1) a = std::max (a, goertzel (rec, hz));
                                rel = (float) (20 * std::log10 (a / (mx + 1e-20) + 1e-20));
                            }
                            ++runs; if (cents >= 50 || rel < -6) { ++bad; std::snprintf (where, sizeof where, " (e.g. f0 %.0f, %.0f dBFS, character %.1f%s: %.1f Hz, f0 partial %+.1f dB)", f0, loud, ch, strikes ? ", struck every 400 ms" : "", p, rel); }
                            worst = std::max (worst, cents); worstRel = std::min (worstRel, rel);
                        }
            CHECK (bad == 0, "%-9s plays f0 at -40 .. -6 dBFS, 110 .. 880 Hz, character 0 / 0.5 / 1: %d / %d runs off (worst %.1f cents%s)%s", modeName (m), bad, runs, worst,
                   m == (int) Mode::Membrane ? (std::string (", f0 partial at worst ") + std::to_string ((int) std::lround (worstRel)) + " dB under the strongest").c_str() : "", where);
        }
    }
    // ---- the spatial path (Synth::renderLayers, stack / morph) meters every playing layer for the gain page, as render() does
    {
        const float sr = 48000;
        for (int comb : { (int) Combine::Stack, (int) Combine::Morph })
        {
            auto a = std::make_unique<Synth>(), b = std::make_unique<Synth>();
            a->prepare (sr, hop, &corpus); b->prepare (sr, hop, &corpus);
            a->layers = {}; a->layers[0] = { (int) Mode::Harmonic, true, 0.8f, 0.0f, 0.3f }; a->layers[1] = { (int) Mode::Gendy, true, 0.5f, 0.0f, 0.3f };
            b->layers = a->layers;
            std::vector<std::vector<float>> Lb (Synth::kLayers, std::vector<float> (hop)), Rb = Lb; std::vector<float> L (hop), R (hop);
            float* Ls[Synth::kLayers]; float* Rs[Synth::kLayers]; for (int l = 0; l < Synth::kLayers; ++l) { Ls[l] = Lb[(size_t) l].data(); Rs[l] = Rb[(size_t) l].data(); }
            float worst = 0; bool live = true;
            for (int h = 0; h < 100; ++h)
            {
                const auto c = makeControl (220, false, -18, h);
                a->setControl (c); b->setControl (c);
                std::fill (L.begin(), L.end(), 0.0f); std::fill (R.begin(), R.end(), 0.0f);
                a->render (L.data(), R.data(), hop, (Combine) comb, 0.5f);
                b->renderLayers (Ls, Rs, hop, (Combine) comb, 0.5f);
                if (h > 20)
                    for (int l = 0; l < 2; ++l)
                    {
                        live = live && b->layerPeak[l] > 1e-3f;
                        worst = std::max (worst, std::abs (20 * std::log10 ((b->layerPeak[l] + 1e-9f) / (a->layerPeak[l] + 1e-9f))));
                    }
                for (int l = 2; l < Synth::kLayers; ++l) live = live && b->layerPeak[l] == 0.0f;
            }
            CHECK (live && worst < 0.01f, "renderLayers (%s) meters each playing layer (and only those) for the gain page, as render() does (worst %.3f dB apart; last l1 %.1f, l2 %.1f dBFS)",
                   combineName (comb), worst, 20 * std::log10 (b->layerPeak[0] + 1e-9f), 20 * std::log10 (b->layerPeak[1] + 1e-9f));
        }
    }
    std::printf (fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails ? 1 : 0;
}
