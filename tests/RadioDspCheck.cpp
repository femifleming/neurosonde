// Neurosonde radio — JUCE-free checks of the receiver chain (Source/radio/RadioDsp.h) and the band tables:
// every demodulator on synthesised IQ, passband edges, AGC, squelch, noise reduction, autonotch, noise blanker,
// the resampler's accuracy and its clock recovery against a drifting server, and robustness on bad input.
#include "../Source/radio/RadioDsp.h"
#include "../Source/radio/Bands.h"
#include "../Source/radio/SpectralTuner.h"
#include "../Source/dsp/Analysis.h"
#include <chrono>
#include <cstdio>
#include <random>
#include <string>
#include <vector>

// (1.3) portable random draws from the raw generator (std::mt19937's output is the same everywhere; the standard
// distributions are not: MSVC's draw different numbers, so Windows tested different signals)
struct PUniform { double a = 0, b = 1; PUniform (double lo = 0, double hi = 1) : a (lo), b (hi) {}
                  template <class G> double operator() (G& g) const { return a + (b - a) * ((double) (g() >> 5) * 67108864.0 + (double) (g() >> 6)) / 9007199254740992.0; } };
struct PGauss { template <class G> float operator() (G& g) const
                { const double u1 = std::max (1e-300, PUniform() (g)), u2 = PUniform() (g); return (float) (std::sqrt (-2.0 * std::log (u1)) * std::cos (6.283185307179586 * u2)); } };

using namespace ns::radio;
using namespace ns::radio::dsp;
static int fails = 0;
#define CHECK(c, ...) do { const bool ok_ = (c); std::printf (ok_ ? "  ok   " : "  FAIL "); std::printf (__VA_ARGS__); std::printf ("\n"); if (! ok_) ++fails; } while (0)

static constexpr double FS = 12000.0;

/** amplitude of the component at f (Hz) in y (rate fs), by projection */
static double toneAmp (const std::vector<float>& y, double f, double fs, size_t from = 0)
{
    double re = 0, im = 0; size_t n = 0;
    for (size_t i = from; i < y.size(); ++i, ++n) { const double ph = kTwoPi * f * (double) i / fs; re += y[i] * std::cos (ph); im += y[i] * std::sin (ph); }
    return n ? 2.0 * std::sqrt (re * re + im * im) / (double) n : 0.0;
}
static double rms (const std::vector<float>& y, size_t from = 0)
{
    double e = 0; size_t n = 0;
    for (size_t i = from; i < y.size(); ++i, ++n) e += (double) y[i] * y[i];
    return n ? std::sqrt (e / (double) n) : 0.0;
}
/** fraction of the power that is the tone at f */
static double toneFraction (const std::vector<float>& y, double f, double fs, size_t from)
{
    const double a = toneAmp (y, f, fs, from), r = rms (y, from);
    return r > 0 ? (a * a / 2) / (r * r) : 0.0;
}
static double db (double x) { return 20.0 * std::log10 (std::max (x, 1e-12)); }

static std::vector<float> run (Receiver& rx, const std::vector<cf>& iq)
{
    std::vector<float> out (iq.size());
    for (size_t i = 0; i < iq.size(); i += 256)
    {
        const int n = (int) std::min<size_t> (256, iq.size() - i);
        rx.process (iq.data() + i, out.data() + i, n);
    }
    return out;
}
static Settings plain (Mode m)
{
    Settings s; s.mode = m; s.pb = defaultPassband (m); s.agc = AgcMode::Off; s.volume = 1.0f;
    return s;
}
static Receiver make (const Settings& s)
{
    Receiver rx; rx.set (s); rx.prepare (FS); rx.set (s);
    return rx;
}

int main()
{
    std::mt19937 rng (std::getenv ("NS_SEED") ? (unsigned) std::atoi (std::getenv ("NS_SEED")) : 7u);   // (NS_SEED: other signal realisations)
    PGauss gauss;
    const size_t N = (size_t) (FS * 3);
    const size_t settle = (size_t) (FS * 1);

    // ---- AM: carrier + 1 kHz modulation
    {
        std::vector<cf> iq (N);
        for (size_t i = 0; i < N; ++i) { const double t = i / FS; iq[i] = cf ((float) (0.3 * (1 + 0.5 * std::cos (kTwoPi * 1000 * t))), 0) + 0.001f * cf (gauss (rng), gauss (rng)); }
        auto rx = make (plain (Mode::AM)); const auto y = run (rx, iq);
        const double fr = toneFraction (y, 1000, FS, settle);
        CHECK (fr > 0.9, "AM recovers the 1 kHz tone (%.1f %% of the power, amplitude %.3f)", fr * 100, toneAmp (y, 1000, FS, settle));
    }
    // ---- USB / LSB: sideband selection and opposite-sideband rejection
    {
        for (int sign : { +1, -1 })
        {
            std::vector<cf> iq (N);
            for (size_t i = 0; i < N; ++i) { const double ph = sign * kTwoPi * 1200 * i / FS; iq[i] = 0.2f * cf ((float) std::cos (ph), (float) std::sin (ph)); }
            auto u = make (plain (Mode::USB)); auto l = make (plain (Mode::LSB));
            const auto yu = run (u, iq), yl = run (l, iq);
            const double au = toneAmp (yu, 1200, FS, settle), al = toneAmp (yl, 1200, FS, settle);
            const double want = sign > 0 ? au : al, other = sign > 0 ? al : au;
            CHECK (want > 0.15 && db (want / other) > 30, "%s tone at %+d Hz: heard in %s (%.3f), %.0f dB down in the other sideband",
                   sign > 0 ? "upper" : "lower", sign * 1200, sign > 0 ? "USB" : "LSB", want, db (want / other));
        }
    }
    // ---- CW: a carrier at the dial is heard at the BFO pitch; 100 Hz above it, 100 Hz higher
    {
        for (double off : { 0.0, 100.0 })
        {
            std::vector<cf> iq (N);
            for (size_t i = 0; i < N; ++i) { const double ph = kTwoPi * off * i / FS; iq[i] = 0.1f * cf ((float) std::cos (ph), (float) std::sin (ph)); }
            auto s = plain (Mode::CW); s.cwPitch = 700;
            auto rx = make (s); const auto y = run (rx, iq);
            const double fr = toneFraction (y, 700 + off, FS, settle);
            CHECK (fr > 0.9, "CW carrier %+.0f Hz from the dial sounds at %.0f Hz (%.1f %%)", off, 700 + off, fr * 100);
        }
        // pitch change
        std::vector<cf> iq (N, cf (0.1f, 0));
        auto s = plain (Mode::CW); s.cwPitch = 500; auto rx = make (s); const auto y = run (rx, iq);
        CHECK (toneFraction (y, 500, FS, settle) > 0.9, "CW pitch 500 Hz");
    }
    // ---- FM: narrowband, 2.5 kHz deviation, 800 Hz tone
    {
        std::vector<cf> iq (N);
        for (size_t i = 0; i < N; ++i) { const double t = i / FS; const double ph = 2500.0 / 800.0 * std::sin (kTwoPi * 800 * t); iq[i] = 0.3f * cf ((float) std::cos (ph), (float) std::sin (ph)) + 0.003f * cf (gauss (rng), gauss (rng)); }
        auto rx = make (plain (Mode::FM)); const auto y = run (rx, iq);
        const double fr = toneFraction (y, 800, FS, settle);
        CHECK (fr > 0.85, "FM recovers the 800 Hz tone (%.1f %%, amplitude %.3f)", fr * 100, toneAmp (y, 800, FS, settle));
    }
    // ---- AM sync locks to a carrier 150 Hz off
    {
        std::vector<cf> iq (N);
        for (size_t i = 0; i < N; ++i)
        {
            const double t = i / FS; const double ph = kTwoPi * 150 * t + 0.7;
            iq[i] = (float) (0.3 * (1 + 0.5 * std::cos (kTwoPi * 1000 * t))) * cf ((float) std::cos (ph), (float) std::sin (ph)) + 0.002f * cf (gauss (rng), gauss (rng));
        }
        auto rx = make (plain (Mode::AMsync)); const auto y = run (rx, iq);
        const double fr = toneFraction (y, 1000, FS, settle);
        CHECK (std::abs (rx.syncOffsetHz() - 150) < 3 && rx.syncLocked() && fr > 0.85,
               "AM sync locks to a carrier at +150 Hz (NCO %.1f Hz, locked %d) and recovers the tone (%.1f %%)", rx.syncOffsetHz(), (int) rx.syncLocked(), fr * 100);
    }
    // ---- passband edges: in-band kept, out-of-band and the mirror attenuated; moving the edges does not click
    {
        auto tone = [&] (double f) { std::vector<cf> iq (N); for (size_t i = 0; i < N; ++i) { const double ph = kTwoPi * f * i / FS; iq[i] = 0.2f * cf ((float) std::cos (ph), (float) std::sin (ph)); } return iq; };
        auto s = plain (Mode::USB); s.pb = { 300, 2700 };
        auto a = make (s); const double in = toneAmp (run (a, tone (1500)), 1500, FS, settle);
        auto b = make (s); const double above = toneAmp (run (b, tone (3600)), 3600, FS, settle);
        auto c = make (s); const double below = toneAmp (run (c, tone (100)), 100, FS, settle);
        CHECK (db (in / above) > 50 && db (in / below) > 30, "USB 300-2700 Hz: 3.6 kHz %.0f dB down, 100 Hz %.0f dB down", db (in / above), db (in / below));
        // drag the edges while a tone plays: the largest sample step stays near a steady tone's
        Receiver rx = make (s);
        const auto iq = tone (1000);
        std::vector<float> y (iq.size());
        float maxJump = 0, prev = 0;
        for (size_t i = 0; i < iq.size(); i += 64)
        {
            s.pb.hi = 1500.0f + 1200.0f * (float) std::sin (i / 3000.0); s.pb.lo = 200.0f + 100.0f * (float) std::cos (i / 2000.0);
            const size_t len = std::min<size_t> (64, iq.size() - i);
            rx.set (s); rx.process (iq.data() + i, y.data() + i, (int) len);
            for (size_t k = i; k < i + len; ++k) { if (k > settle) maxJump = std::max (maxJump, std::abs (y[k] - prev)); prev = y[k]; }
        }
        const float steady = (float) (2 * std::sin (kPi * 1000 / FS) * 0.2);
        CHECK (maxJump < steady * 1.6f, "moving passband edges: largest step %.4f vs a steady tone's %.4f (no clicks)", maxJump, steady);
    }
    // ---- AGC: quiet and loud signals come out near the target; peaks stay under the ceiling
    {
        for (AgcMode m : { AgcMode::Fast, AgcMode::Slow })
        {
            auto s = plain (Mode::USB); s.agc = m;
            std::vector<cf> iq (N * 2);
            for (size_t i = 0; i < iq.size(); ++i) { const double ph = kTwoPi * 1000 * i / FS; const float a = i < N ? 0.001f : 0.2f; iq[i] = a * cf ((float) std::cos (ph), (float) std::sin (ph)); }
            auto rx = make (s); const auto y = run (rx, iq);
            std::vector<float> q (y.begin() + (long) (N / 2), y.begin() + (long) N), l (y.begin() + (long) (N + N / 2), y.end());
            float pk = 0; for (float v : y) pk = std::max (pk, std::abs (v));
            CHECK (std::abs (db (rms (q) / 0.177)) < 3 && std::abs (db (rms (l) / 0.177)) < 3 && pk < 0.95f,
                   "AGC %s: quiet %.1f dB, loud %.1f dB from target, peak %.2f", agcName (m), db (rms (q) / 0.177), db (rms (l) / 0.177), pk);
        }
        auto s = plain (Mode::USB); s.agc = AgcMode::Manual; s.manualGainDb = 20;
        std::vector<cf> iq (N); for (size_t i = 0; i < N; ++i) { const double ph = kTwoPi * 1000 * i / FS; iq[i] = 0.01f * cf ((float) std::cos (ph), (float) std::sin (ph)); }
        auto rx = make (s); const auto y = run (rx, iq);
        CHECK (std::abs (toneAmp (y, 1000, FS, settle) - 0.1) < 0.01, "manual gain +20 dB: 0.01 -> %.3f", toneAmp (y, 1000, FS, settle));
    }
    // ---- squelch: AM by level (dBFS here, no server calibration), FM by noise
    {
        auto s = plain (Mode::AM); s.squelch = true; s.squelchLevel = (-50.0f + 127.0f) / 94.0f;   // -50 dB
        std::vector<cf> iq (N * 2);
        for (size_t i = 0; i < iq.size(); ++i) { const double t = i / FS; const bool on = i < N; iq[i] = (on ? cf ((float) (0.1 * (1 + 0.5 * std::cos (kTwoPi * 700 * t))), 0) : cf()) + 1e-4f * cf (gauss (rng), gauss (rng)); }
        auto rx = make (s); const auto y = run (rx, iq);
        std::vector<float> a (y.begin() + (long) settle, y.begin() + (long) N), b (y.begin() + (long) (N + settle), y.end());
        CHECK (rms (a) > 0.01 && rms (b) < 1e-5, "AM squelch: open on a signal (rms %.4f), shut on noise (rms %.2g)", rms (a), rms (b));
        auto f = plain (Mode::FM); f.squelch = true; f.squelchLevel = 0.3f;
        std::vector<cf> q (N * 2);
        for (size_t i = 0; i < q.size(); ++i)
        {
            const double t = i / FS; const double ph = 2500.0 / 800.0 * std::sin (kTwoPi * 800 * t);
            q[i] = (i < N ? 0.3f * cf ((float) std::cos (ph), (float) std::sin (ph)) : cf()) + 0.003f * cf (gauss (rng), gauss (rng));
        }
        auto fx = make (f); const auto z = run (fx, q);
        std::vector<float> c (z.begin() + (long) settle, z.begin() + (long) N), d (z.begin() + (long) (N + settle), z.end());
        CHECK (rms (c) > 0.05 && rms (d) < 1e-4, "FM noise squelch: open on a carrier (rms %.3f), shut on noise (rms %.2g)", rms (c), rms (d));
    }
    // ---- noise reduction: lowers the noise, keeps the tone
    {
        SpectralNR nr; nr.amount = 1.0f;
        const size_t n = (size_t) (FS * 4);
        std::vector<float> x (n), y (n);
        for (size_t i = 0; i < n; ++i) x[i] = 0.3f * (float) std::sin (kTwoPi * 1000 * i / FS) + 0.1f * gauss (rng);
        for (size_t i = 0; i < n; ++i) y[i] = nr.process (x[i]);
        const size_t from = (size_t) (FS * 2);
        const double tin = toneAmp (x, 1000, FS, from), tout = toneAmp (y, 1000, FS, from);
        const double nin = std::sqrt (std::max (0.0, rms (x, from) * rms (x, from) - tin * tin / 2)), nout = std::sqrt (std::max (0.0, rms (y, from) * rms (y, from) - tout * tout / 2));
        CHECK (std::abs (db (tout / tin)) < 2 && db (nin / nout) > 8, "noise reduction: tone %.1f dB, noise down %.1f dB", db (tout / tin), db (nin / nout));
        SpectralNR off; off.amount = 0;
        std::vector<float> z (n); for (size_t i = 0; i < n; ++i) z[i] = off.process (x[i]);
        double err = 0; for (size_t i = 1000; i < n; ++i) err = std::max (err, (double) std::abs (z[i] - x[i - SpectralNR::N]));
        CHECK (err < 1e-4, "noise reduction at amount 0 is transparent (max error %.2g, latency %d samples)", err, SpectralNR::N);
    }
    // ---- autonotch: removes a steady carrier, keeps speech-like bursts
    {
        AutoNotch an;
        const size_t n = (size_t) (FS * 4);
        std::vector<float> sp (n), x (n), y (n);
        float r1 = 0, r2 = 0;
        const double w0 = kTwoPi * 900 / FS, rr = 0.97;
        for (size_t i = 0; i < n; ++i)
        {
            const float v = gauss (rng) + (float) (2 * rr * std::cos (w0)) * r1 - (float) (rr * rr) * r2;   // resonant noise around 900 Hz
            r2 = r1; r1 = v;
            const double env = std::max (0.0, std::sin (kTwoPi * 3.0 * i / FS));                           // syllables
            sp[i] = (float) (0.02 * v * env);
        }
        for (size_t i = 0; i < n; ++i) x[i] = sp[i] + 0.5f * (float) std::sin (kTwoPi * 1500 * i / FS);
        for (size_t i = 0; i < n; ++i) y[i] = an.process (x[i]);
        const size_t from = (size_t) (FS * 2);
        const double cin = toneAmp (x, 1500, FS, from), cout = toneAmp (y, 1500, FS, from);
        double num = 0, den = 0; for (size_t i = from; i < n; ++i) { num += (double) y[i] * sp[i]; den += (double) sp[i] * sp[i]; }
        const double keep = num / den;
        CHECK (db (cin / cout) > 25 && keep > 0.7, "autonotch: carrier down %.0f dB, speech-like signal kept at %.0f %%", db (cin / cout), keep * 100);
    }
    // ---- noise blanker
    {
        NoiseBlanker nb; nb.on = true; nb.threshold = 8;
        const size_t n = (size_t) (FS * 2);
        std::vector<float> out (n);
        float pk = 0; double e = 0; size_t cnt = 0;
        for (size_t i = 0; i < n; ++i)
        {
            const double ph = kTwoPi * 600 * i / FS;
            cf x = 0.05f * cf ((float) std::cos (ph), (float) std::sin (ph)) + 0.005f * cf (gauss (rng), gauss (rng));
            if (i % 1200 == 600) x += cf (5.0f, -4.0f);
            const cf y = nb.process (x);
            if (i > FS / 2) { pk = std::max (pk, std::abs (y)); e += std::norm (y); ++cnt; }
        }
        CHECK (pk < 0.2f && std::sqrt (e / cnt) > 0.04, "noise blanker: impulses of 6.4 removed (peak %.3f), signal kept (rms %.3f)", pk, std::sqrt (e / cnt));
    }
    // ---- resampler accuracy 12000 -> 44100 / 48000 / 96000 (and down to 8000)
    {
        for (double outRate : { 44100.0, 48000.0, 96000.0, 8000.0 })
        {
            Resampler rs; rs.prepare (FS, outRate);
            const double f = 1000.0;
            size_t inPos = 0;
            auto pull = [&] (float* d, int n) { for (int i = 0; i < n; ++i) d[i] = 0.5f * (float) std::sin (kTwoPi * f * (double) (inPos + (size_t) i) / FS); inPos += (size_t) n; return n; };
            std::vector<float> y ((size_t) outRate * 2);
            rs.process (y.data(), (int) y.size(), FS / outRate, pull);
            // fit a*sin + b*cos at f over the second half; the residual is the error
            const size_t from = y.size() / 2;
            double ss = 0, sc = 0, cc = 0, ys = 0, yc = 0;
            for (size_t i = from; i < y.size(); ++i) { const double s = std::sin (kTwoPi * f * i / outRate), c = std::cos (kTwoPi * f * i / outRate); ss += s * s; sc += s * c; cc += c * c; ys += y[i] * s; yc += y[i] * c; }
            const double det = ss * cc - sc * sc, a = (ys * cc - yc * sc) / det, b = (yc * ss - ys * sc) / det;
            double err = 0, sig = 0;
            for (size_t i = from; i < y.size(); ++i) { const double s = std::sin (kTwoPi * f * i / outRate), c = std::cos (kTwoPi * f * i / outRate); const double m = a * s + b * c; err += (y[i] - m) * (y[i] - m); sig += m * m; }
            const double snr = 10 * std::log10 (sig / std::max (err, 1e-30));
            CHECK (snr > 80 && std::abs (std::sqrt (a * a + b * b) - 0.5) < 0.005, "resampler 12000 -> %.0f: SNR %.0f dB, amplitude %.4f", outRate, snr, std::sqrt (a * a + b * b));
        }
    }
    // ---- clock recovery: a server running 300 ppm fast (and one 500 ppm slow), network chunks of 512 samples
    {
        for (double ppm : { 300.0, -500.0 })
        {
            const double host = 48000, server = 11998.9 * (1 + ppm * 1e-6), nominalServer = 11998.9;
            SpscRing<float> fifo (1 << 16);
            Resampler rs; rs.prepare (nominalServer, host);
            DriftLoop dl; dl.prepare (nominalServer, host, 0.3);
            std::vector<float> chunk (512), out (256);
            double tProd = 0, tIdeal = 0, tCons = 0, ratioSum = 0; int ratioN = 0, underruns = 0; bool started = false;
            double minFill = 1e9, maxFill = 0; size_t prodPos = 0;
            const double total = 400.0;
            while (tCons < total)
            {
                while (tProd <= tCons)
                {
                    for (int i = 0; i < 512; ++i) chunk[(size_t) i] = 0.5f * (float) std::sin (kTwoPi * 700 * (double) (prodPos + (size_t) i) / server);
                    prodPos += 512; fifo.push (chunk.data(), 512);
                    // network jitter: each chunk is late by 0-150 ms against the server's clock, in order
                    tIdeal += 512 / server;
                    tProd = std::max (tProd, tIdeal + 0.15 * PUniform() (rng));
                }
                const double fill = fifo.size() + rs.buffered();
                if (! started) { if (fill >= 0.3 * nominalServer) started = true; }
                if (started)
                {
                    const double r = dl.update (fill, 256 / host);
                    const int got = rs.process (out.data(), 256, r, [&] (float* d, int n) { return fifo.pop (d, n); });
                    if (got < 256) ++underruns;
                    if (tCons > 150) { ratioSum += r; ++ratioN; minFill = std::min (minFill, fill); maxFill = std::max (maxFill, fill); }
                }
                tCons += 256 / host;
            }
            const double ratio = ratioSum / ratioN, want = server / host;
            CHECK (underruns == 0 && std::abs (ratio / want - 1) < 30e-6 && minFill > 0.15 * nominalServer && maxFill < 0.45 * nominalServer,
                   "clock recovery at %+.0f ppm: ratio error %.1f ppm, fill %.0f-%.0f ms, %d underruns", ppm, (ratio / want - 1) * 1e6,
                   minFill / nominalServer * 1000, maxFill / nominalServer * 1000, underruns);
        }
    }
    // ---- robustness: silence, garbage, huge values, NaN/inf, every mode with everything on
    {
        bool finite = true; float pk = 0;
        for (int m = 0; m < (int) Mode::Count; ++m)
        {
            Settings s = plain ((Mode) m); s.agc = AgcMode::Fast; s.nr = true; s.notch = true; s.nb = true; s.squelch = false;
            Receiver rx = make (s);
            std::vector<cf> iq (4096);
            std::vector<float> y (4096);
            for (int round = 0; round < 6; ++round)
            {
                for (size_t i = 0; i < iq.size(); ++i)
                {
                    switch (round)
                    {
                        case 0: iq[i] = {}; break;
                        case 1: iq[i] = cf ((float) (rng() % 65536) - 32768.0f, (float) (rng() % 65536) - 32768.0f); break;
                        case 2: iq[i] = cf (1e30f, -1e30f); break;
                        case 3: iq[i] = (i % 7 == 0) ? cf (std::numeric_limits<float>::quiet_NaN(), 0) : cf (std::numeric_limits<float>::infinity(), 1); break;
                        case 4: iq[i] = cf (1e-38f, 1e-39f); break;
                        default: iq[i] = 0.1f * cf (gauss (rng), gauss (rng)); break;
                    }
                }
                rx.process (iq.data(), y.data(), (int) y.size());
                for (float v : y) { if (! std::isfinite (v)) finite = false; pk = std::max (pk, std::abs (v)); }
            }
        }
        CHECK (finite && pk <= 1.0f, "silence / garbage / 1e30 / NaN / denormals in every mode: finite, peak %.2f", pk);
    }
    // ---- realtime cost
    {
        Settings s = plain (Mode::AMsync); s.nr = true; s.notch = true; s.nb = true; s.agc = AgcMode::Slow;
        Receiver rx = make (s);
        std::vector<cf> iq ((size_t) FS * 10); for (auto& v : iq) v = 0.1f * cf (gauss (rng), gauss (rng));
        const auto t0 = std::chrono::steady_clock::now();
        const auto y = run (rx, iq);
        const double el = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
        #ifdef NDEBUG
        CHECK (el / 10 < 0.05, "whole chain with everything on: %.2f %% of real time", el / 10 * 100);
       #else
        std::printf ("  (debug build: whole chain %.2f %% of real time, not checked)\n", el / 10 * 100);
       #endif
    }
    // ---- S-meter and S-units
    {
        char a[16], b[16], c[16], d[16];
        sUnitsText (-73, a, sizeof a); sUnitsText (-53, b, sizeof b); sUnitsText (-121, c, sizeof c); sUnitsText (-140, d, sizeof d);
        CHECK (std::string (a) == "S9" && std::string (b) == "S9+20" && std::string (c) == "S1" && std::string (d) == "S0", "S-units: -73 %s, -53 %s, -121 %s, -140 %s", a, b, c, d);
        SMeter m;
        for (int i = 0; i < 100; ++i) m.push (i == 10 ? -40.0f : -90.0f, 0.05);
        float h[600]; m.copyHistory (h, 600);
        CHECK (m.peak < -40.0f && m.peak > -90.0f && h[599] == -90.0f && m.filled == 50, "S-meter: peak holds then falls (%.1f), 10 Hz history (%d values)", m.peak, m.filled);
    }
    // ---- bands and steps
    {
        bool sorted = true; const auto& bp = bandPlan();
        for (size_t i = 1; i < bp.size(); ++i) if (bp[i].loKHz < bp[i - 1].loKHz) sorted = false;
        const int i40 = bandPresetAt (7100);
        CHECK (sorted && i40 >= 0 && std::string (bandPresets()[(size_t) i40].name) == "40 m" && bandPresets()[(size_t) i40].mode == Mode::LSB, "band plan sorted (%d segments), 7100 kHz is the 40 m preset in LSB", (int) bp.size());
        CHECK (std::abs (stepFrom (7100.0, +1, Step::Normal, Mode::LSB) - 7100.1) < 1e-9 && std::abs (stepFrom (1008, +1, Step::Normal, Mode::AM) - 1017) < 1e-9
                   && std::abs (stepFrom (6070.3, -1, Step::Normal, Mode::AM) - 6070) < 1e-9, "tuning steps: 0.1 kHz SSB, 9 kHz MW, snap to grid");
        CHECK (bandPlanIn (7000, 7300).size() >= 4, "segments in 7.0-7.3 MHz: %d", (int) bandPlanIn (7000, 7300).size());
    }

    // ================= match mode (SpectralTuner.h) =================
    std::printf ("match mode\n");
    using namespace ns::radio::match;
    // a synthetic band 7000-7300 kHz: stations of every width on a noise floor (dB on the 25 Hz grid)
    const int nCells = 12000;
    std::vector<float> band ((size_t) nCells, -120.0f);
    {
        PUniform u (0, 1);
        for (auto& v : band) v += 2.0f * (float) u (rng);
        for (int st = 0; st < 320; ++st)
        {
            const int c = (int) (u (rng) * nCells), wdt = 1 + (int) (u (rng) * 30);
            const float amp = 15 + 40 * (float) u (rng);
            for (int k = -3 * wdt; k <= 3 * wdt; ++k)
                if (c + k >= 0 && c + k < nCells)
                {
                    const float g = amp * std::exp (-0.5f * (float) (k * k) / (float) (wdt * wdt));
                    band[(size_t) (c + k)] = 10.0f * std::log10 (std::pow (10.0f, band[(size_t) (c + k)] / 10.0f) + std::pow (10.0f, (-120.0f + g) / 10.0f));
                }
        }
    }
    auto makeTuner = [&] (SpectralTuner& t, int voices, float follow, bool live)
    {
        TunerOptions o; o.voices = voices; o.followSpeed = follow; o.useLive = live; o.am = false;
        t.setOptions (o); t.setRange (7000.0, 7300.0); t.setAtlasCells (0, band.data(), nCells, 1);
    };
    // audio whose spectrum is a stretch of the band (USB: cells D..D+K, LSB: D-1-k), as sines on the cell centres
    auto bandAudio = [&] (int D, bool lsb, double seconds, std::vector<float>& out)
    {
        const int K = 120; const double sr = 48000;
        std::vector<double> amp (K), ph (K);
        float mx = -200; for (int k = 0; k < K; ++k) mx = std::max (mx, band[(size_t) (lsb ? D - 1 - k : D + k)]);
        for (int k = 0; k < K; ++k) { amp[(size_t) k] = 0.05 * std::pow (10.0, (band[(size_t) (lsb ? D - 1 - k : D + k)] - mx) / 20.0); ph[(size_t) k] = kTwoPi * (double) rng() / 4294967296.0; }   // (1.3: the raw generator, the same on every platform — MSVC's uniform_real_distribution draws different numbers, so Windows tested another signal)
        out.assign ((size_t) (seconds * sr), 0.0f);
        for (int k = 0; k < K; ++k)
        {
            const double w = kTwoPi * (k + 0.5) * kCellHz / sr;
            for (size_t i = 0; i < out.size(); ++i) out[i] += (float) (amp[(size_t) k] * std::sin (w * (double) i + ph[(size_t) k]));
        }
    };
    auto runAudio = [&] (SpectralTuner& t, const std::vector<float>& x, int& retunes)
    {
        retunes = 0; int64_t now = 0;
        for (size_t i = 0; i + 480 <= x.size(); i += 480)
        {
            t.input.push (x.data() + i, 480, 48000);
            now += 10;
            for (auto& d : t.update (now, 100)) if (d.retune) ++retunes;
        }
    };
    for (bool lsb : { false, true })
    {
        SpectralTuner t; makeTuner (t, 1, 0.7f, false);
        const int D = lsb ? 7654 : 4321;
        std::vector<float> x; bandAudio (D, lsb, 2.0, x);
        int retunes; runAudio (t, x, retunes);
        const auto c = t.chosenCandidate();
        const double want = 7000.0 + D * kCellHz / 1000.0;
        CHECK (std::abs (c.dialKHz - want) < 0.0251 && c.side == (lsb ? Side::LSB : Side::USB) && retunes <= 3,
               "the tuner finds a %s stretch of the band from the input's audio: %.3f kHz %s (wanted %.3f), score %.2f, %d retunes",
               lsb ? "mirrored (LSB)" : "USB", c.dialKHz, sideName (c.side), want, c.score, retunes);
    }
    {
        // "both" (sidebands and AM, matched to 4.5 kHz): a sideband stretch of a band without carriers is still found
        SpectralTuner t; makeTuner (t, 1, 0.7f, false);
        TunerOptions o = t.options(); setRadiosUse (o, RadiosUse::Both); t.setOptions (o);
        const int D = 4321;
        std::vector<float> x; bandAudio (D, false, 2.0, x);
        int retunes; runAudio (t, x, retunes);
        const auto c = t.chosenCandidate();
        const double want = 7000.0 + D * kCellHz / 1000.0;
        CHECK (std::abs (c.dialKHz - want) < 0.0251 && c.side == Side::USB, "both: a USB stretch is still found as USB (%.3f kHz %s, wanted %.3f, score %.2f)", c.dialKHz, sideName (c.side), want, c.score);
    }
    {
        SpectralTuner t; makeTuner (t, 1, 0.5f, false);
        std::vector<float> x ((size_t) 48000 * 3); for (auto& v : x) v = 0.05f * gauss (rng);
        int retunes; runAudio (t, x, retunes);
        CHECK (retunes == 0 && t.targetContrastDb() < 3.0f, "white noise in: no structure (contrast %.1f dB), no retunes (%d)", t.targetContrastDb(), retunes);
    }
    // matching pursuit: a target made of four stretches of the band; the fit improves with every voice
    {
        const int D[4] = { 1500, 4200, 7100, 9900 }; const float G[4] = { 1.0f, 0.6f, 0.35f, 0.2f };
        float tgt[kAudioCells];
        for (int k = 0; k < kAudioCells; ++k)
        {
            double p = 1e-14;
            if (k < 120) for (int j = 0; j < 4; ++j) p += G[j] * std::pow (10.0, band[(size_t) (D[j] + k)] / 10.0);
            tgt[k] = (float) (10.0 * std::log10 (p));
        }
        float err[5] = {};
        for (int V = 1; V <= 4; ++V)
        {
            SpectralTuner t; makeTuner (t, V, 1.0f, false);
            TunerOptions o = t.options(); o.minScore = 0.0f; t.setOptions (o);
            t.overrideTarget (tgt);
            for (int it = 0; it < 6; ++it) t.update (1000 * (it + 1), 0);
            err[V] = t.fitErrorNow();
        }
        CHECK (err[2] < err[1] && err[3] < err[2] * 1.001f && err[4] < err[3] * 1.001f && err[4] < 0.6f * err[1],
               "matching pursuit: fit error with 1..4 voices %.3f %.3f %.3f %.3f", err[1], err[2], err[3], err[4]);
    }
    // shaping EQ: white noise through it comes out with the asked-for envelope
    {
        ShapingEq eq; eq.prepare (48000);
        float g[kAudioCells]; for (int k = 0; k < kAudioCells; ++k) g[k] = 8.0f * (float) std::sin (kTwoPi * 1.5 * k / kAudioCells);
        eq.setCellGainsDb (g, kAudioCells);
        AudioSpectrum a, b;
        std::vector<double> pa (kAudioCells, 0.0), pb (kAudioCells, 0.0);
        std::vector<float> x (480), y (480);
        for (int blk = 0; blk < 800; ++blk)
        {
            for (auto& v : x) v = 0.1f * gauss (rng);
            y = x; eq.process (y.data(), 480);
            a.push (x.data(), 480, 48000); b.push (y.data(), 480, 48000);
            const bool fa = a.update(), fb = b.update();
            if (blk > 100 && fa && fb) for (int k = 0; k < kAudioCells; ++k) { pa[(size_t) k] += a.power()[(size_t) k]; pb[(size_t) k] += b.power()[(size_t) k]; }
        }
        float worst = 0;
        for (int k = 12; k < 220; ++k) worst = std::max (worst, std::abs ((float) (10.0 * std::log10 (pb[(size_t) k] / pa[(size_t) k])) - g[k]));
        CHECK (worst < 3.0f && eq.latencySamples() <= 480, "shaping EQ follows a +-8 dB envelope within %.1f dB (300 Hz-5.5 kHz), latency %.1f ms", worst, eq.latencySamples() / 48.0);
    }
    // the network's mel spectrum maps onto the grid like the audio itself
    {
        ns::dsp::Analyser an; an.prepare (48000);
        AudioSpectrum a;
        // a smooth, sloping spectrum: noise through a one-pole lowpass (-6 dB/octave above ~800 Hz)
        std::vector<float> x ((size_t) 48000 * 2);
        float lp1 = 0;
        for (auto& v : x) { const float g = gauss (rng); lp1 += 0.1f * (g - lp1); v = 0.5f * lp1; }
        float melDb[64] = {};
        double melP[64] = {}; int frames = 0;
        an.push (x.data(), (int) x.size(), [&] (const ns::dsp::RawFrame& f) { if (++frames > 20) for (int i = 0; i < 64; ++i) melP[i] += std::pow (10.0, f.mel[i] / 10.0); });
        for (int i = 0; i < 64; ++i) melDb[i] = (float) (10.0 * std::log10 (melP[i] / std::max (1, frames - 20) + 1e-30));
        for (size_t i = 0; i + 480 <= x.size(); i += 480) { a.push (x.data() + i, 480, 48000); a.update(); }
        float cells[kAudioCells]; melToCells (melDb, 64, 48000, cells);
        if (std::getenv ("NS_DEBUG_MEL")) for (int k = 0; k < kAudioCells; k += 20) std::printf ("    cell %d (%d Hz): audio %.1f mel %.1f\n", k, (int) ((k + 0.5) * 25), a.dB()[(size_t) k], cells[k]);
        // compare over 200 Hz - 3 kHz (where the mel bands are narrow enough), as shapes and as levels
        double sa = 0, sb = 0, n = 0;
        for (int k = 8; k < 120; ++k) { sa += a.dB()[(size_t) k]; sb += cells[k]; ++n; }
        sa /= n; sb /= n;
        double num = 0, da = 0, db2 = 0;
        for (int k = 8; k < 120; ++k) { const double p = a.dB()[(size_t) k] - sa, q = cells[k] - sb; num += p * q; da += p * p; db2 += q * q; }
        const double r = num / std::sqrt (da * db2);
        CHECK (r > 0.9 && std::abs (sa - sb) < 2.0, "mel target -> 25 Hz grid: shape correlation %.2f with the audio's own spectrum, level difference %.1f dB", r, sa - sb);
        SpectralTuner t; TunerOptions o; o.targetMix = 1.0f; t.setOptions (o);
        t.setTargetMel (melDb, 64, 48000);
        t.update (10);
        const auto td = t.targetDb();
        CHECK (std::abs (td[50] - cells[50]) < 0.01f, "setTargetMel with targetMix 1 becomes the target (%.1f dB at 1.26 kHz)", td[50]);
    }
    // ---- AM in match mode: a band of AM broadcasts (carriers on the 5 kHz raster, audio to 4.5 kHz) and SSB
    // signals, synthesised as the receiver's IQ; the atlas built from 12 kS/s slices swept across it (as the
    // waterfall does), the voice demodulated, shaped and analysed like Radio::render. A target with content above
    // 3 kHz: AM finds the station that carries it and the resynthesis has that content; sidebands cannot.
    {
        struct Tone { double hz, m; };
        struct Station { double kHz; bool am; int sideSign; std::vector<Tone> tones; };
        std::vector<Station> st;
        st.push_back ({ 7015.0, true, 0, { { 800, 0.25 }, { 3400, 0.25 }, { 4200, 0.25 } } });     // the one the target describes
        st.push_back ({ 7040.0, true, 0, { { 400, 0.3 }, { 1200, 0.3 }, { 2000, 0.2 } } });
        st.push_back ({ 7065.0, true, 0, { { 600, 0.3 }, { 2600, 0.3 } } });
        std::mt19937 r2 (11);
        for (double f0 : { 7025.0, 7080.0 })            // SSB voices: 40 random lines in 300-2700 Hz
        {
            Station s; s.kHz = f0; s.am = false; s.sideSign = f0 < 7050 ? +1 : -1;
            for (int k = 0; k < 40; ++k) s.tones.push_back ({ 300 + 2400 * PUniform() (r2), 0.02 + 0.03 * PUniform() (r2) });
            st.push_back (s);
        }
        // the IQ a receiver tuned to dialKHz gets, samples [i0, i0 + n) at 12 kS/s (only what is within +-6 kHz)
        PGauss g2;
        auto slice = [&] (double dialKHz, size_t i0, int n, cf* out)
        {
            for (int i = 0; i < n; ++i) out[i] = 0.0005f * cf (g2 (r2), g2 (r2));
            for (auto& s : st)
            {
                const double off = (s.kHz - dialKHz) * 1000.0;
                if (std::abs (off) > 10500) continue;
                for (int i = 0; i < n; ++i)
                {
                    const double t = (double) (i0 + (size_t) i) / FS;
                    cf v;
                    if (s.am)
                    {
                        double env = 1; for (auto& q : s.tones) env += q.m * std::cos (kTwoPi * q.hz * t + q.hz);
                        v = (float) (0.1 * env) * cf ((float) std::cos (kTwoPi * off * t), (float) std::sin (kTwoPi * off * t));
                    }
                    else for (auto& q : s.tones) { const double ph = kTwoPi * (off + s.sideSign * q.hz) * t + q.hz; v += (float) (0.1 * q.m) * cf ((float) std::cos (ph), (float) std::sin (ph)); }
                    // the receiver's own IQ filter (+-5.85 kHz): what lies beyond it is not there
                    if (std::abs (off) + (s.am ? 4200.0 : 2700.0) > 5850.0 && std::abs (off) > 5850.0) v = {};
                    out[i] += v;
                }
            }
        };
        auto runMatch = [&] (RadiosUse use, Candidate& chosen, double& above3k, int& retunes)
        {
            SpectralTuner t; TunerOptions o; o.voices = 1; o.followSpeed = 0.7f; setRadiosUse (o, use);
            t.setOptions (o); t.setRange (7000.0, 7100.0);
            // the atlas: 12 kS/s slices every 10 kHz, analysed like the live slice
            for (double c = 7005.0; c <= 7095.0; c += 10.0)
            {
                IqSpectrum sp; std::vector<cf> iq (6000);
                slice (c, 0, 6000, iq.data());
                for (int i = 0; i < 6000; i += 120) { sp.push (iq.data() + i, 120, FS, c); sp.update(); }
                const int from = (int) std::lround ((c - 7000.0) * 1000.0 / kCellHz) - IqSpectrum::kHalf;
                t.setAtlasCells (from + 8, sp.dB().data() + 8, IqSpectrum::kCells - 16, 1);
            }
            t.eq[0].prepare (FS);
            // the target: tones at 800, 3400 and 4200 Hz (and a little noise) at 48 kHz
            std::vector<float> in (480), y (120); std::vector<cf> iq (120);
            double ph[3] = { 0, 0, 0 }; const double fq[3] = { 800, 3400, 4200 };
            Receiver rx; double dial = 7050.0; Side side = Side::USB;
            auto tuneRx = [&]
            {
                Settings s = plain (side == Side::AM ? Mode::AM : side == Side::USB ? Mode::USB : Mode::LSB);
                const float B = o.bandwidthHz;
                s.pb = side == Side::AM ? Passband { -B, B } : side == Side::USB ? Passband { 50.0f, B } : Passband { -B, -50.0f };
                s.agc = AgcMode::Fast; rx.set (s);
            };
            tuneRx(); rx.prepare (FS); tuneRx();
            AudioSpectrum meter; std::vector<double> pw (kAudioCells, 0.0);
            retunes = 0; size_t i0 = 0;
            for (int blk = 0; blk < 400; ++blk)        // 4 s
            {
                for (auto& v : in) { v = 0.0f; for (int k = 0; k < 3; ++k) { v += 0.05f * (float) std::sin (ph[k]); ph[k] += kTwoPi * fq[k] / 48000.0; } v += 0.0005f * g2 (r2); }
                t.input.push (in.data(), 480, 48000);
                slice (dial, i0, 120, iq.data()); i0 += 120;
                t.live[0].push (iq.data(), 120, FS, dial);
                rx.process (iq.data(), y.data(), 120);
                t.pre[0].push (y.data(), 120, FS);
                t.eq[0].process (y.data(), 120);
                t.radio.push (y.data(), 120, FS);
                meter.push (y.data(), 120, FS);
                if (meter.update() && blk >= 300) for (int k = 0; k < kAudioCells; ++k) pw[(size_t) k] += meter.power()[(size_t) k];
                for (auto& d : t.update (10 * (blk + 1), 100))
                    if (d.retune) { ++retunes; dial = d.target.dialKHz; side = d.target.side; tuneRx(); t.setCurrent (0, dial, side); }
            }
            chosen = t.chosenCandidate();
            double hi = 0, all = 0; for (int k = 4; k < kAudioCells; ++k) { all += pw[(size_t) k]; if (k >= 120) hi += pw[(size_t) k]; }
            above3k = all > 0 ? hi / all : 0;
        };
        Candidate cs, ca, cb; double hs, ha, hb; int rs, ra, rb;
        runMatch (RadiosUse::Sidebands, cs, hs, rs);
        runMatch (RadiosUse::AM, ca, ha, ra);
        runMatch (RadiosUse::Both, cb, hb, rb);
        std::printf ("    share of the resynthesis above 3 kHz: sidebands %.1f %% (%.3f kHz %s), AM %.1f %% (%.3f kHz %s), both %.1f %% (%.3f kHz %s)\n",
                     hs * 100, cs.dialKHz, sideName (cs.side), ha * 100, ca.dialKHz, sideName (ca.side), hb * 100, cb.dialKHz, sideName (cb.side));
        CHECK (ca.side == Side::AM && std::abs (ca.dialKHz - 7015.0) < 1e-6 && ha > 0.4 && ra <= 3,
               "AM: the tuner finds the AM station whose audio has the target's content above 3 kHz (%.3f kHz, on the raster), %.0f %% of the resynthesis above 3 kHz, %d retunes", ca.dialKHz, ha * 100, ra);
        CHECK (cs.side != Side::AM && hs < 0.05, "sidebands (as before): matched to 3 kHz, %.1f %% above 3 kHz", hs * 100);
        CHECK (cb.side == Side::AM && hb > 0.4, "both: the voice takes AM here (%.0f %% above 3 kHz)", hb * 100);
        // carriers: found on the atlas, put on the raster; nothing found on a band of SSB only
        {
            std::vector<float> flat ((size_t) 4000, -120.0f); for (int k = 0; k < 4000; ++k) flat[(size_t) k] += 3.0f * std::sin (0.37f * k);
            std::vector<int> cc; findCarriers (flat.data(), 4000, 180, cc);
            const float pk[3] = { -100.0f, -80.0f, -100.0f };       // a symmetric peak: the carrier at cell 1's centre (base + 37.5 Hz)
            CHECK (cc.empty() && std::abs (carrierKHz (pk, 3, 1, 6069.9425) - 6070.0) < 1e-9 && std::abs (carrierKHz (pk, 3, 1, 1007.9925) - 1008.0) < 1e-9
                       && std::abs (carrierKHz (pk, 3, 1, 6072.4625) - 6072.5) < 1e-9,
                   "AM carriers: none in a band without them; refined peaks go onto the 5 kHz (SW) / 9 kHz (MW) raster when near it, else stay");
        }
    }
    // an AM voice retuned inside its slice: the carrier 700 Hz off the slice's centre, shifted onto the dial, still
    // passes its 4.2 kHz content (the +-4.5 kHz passband fits in the +-5.85 kHz slice)
    {
        auto s = plain (Mode::AM); s.pb = { -4500, 4500 };
        Receiver rx = make (s);
        std::vector<cf> iq ((size_t) FS * 2);
        for (size_t i = 0; i < iq.size(); ++i)
        {
            const double t = i / FS, ph = kTwoPi * 700 * t;
            iq[i] = (float) (0.2 * (1 + 0.4 * std::cos (kTwoPi * 4200 * t))) * cf ((float) std::cos (ph), (float) std::sin (ph));
        }
        rx.setShiftHz (700.0);
        const auto y = run (rx, iq);
        CHECK (toneFraction (y, 4200, FS, (size_t) FS) > 0.8, "AM voice tuned locally 700 Hz off the slice centre: its 4.2 kHz tone is %.0f %% of the audio", toneFraction (y, 4200, FS, (size_t) FS) * 100);
    }
    // a local retune (dial moves inside the slice) is heard at once and does not click
    {
        auto s = plain (Mode::USB); s.pb = { 300, 2700 };
        Receiver rx = make (s);
        std::vector<cf> iq ((size_t) FS * 2);
        for (size_t i = 0; i < iq.size(); ++i)
        {
            const double a1 = kTwoPi * 1000 * i / FS, a2 = kTwoPi * 3500 * i / FS;
            iq[i] = 0.1f * cf ((float) (std::cos (a1) + std::cos (a2)), (float) (std::sin (a1) + std::sin (a2)));
        }
        std::vector<float> y (iq.size());
        const size_t at = 64 * 190;        // on a block boundary, ~1 s in
        for (size_t i = 0; i < iq.size(); i += 64)
        {
            if (i == at) rx.setShiftHz (2000.0);
            rx.process (iq.data() + i, y.data() + i, 64);
        }
        float maxJump = 0; for (size_t i = at - 2000; i < at + 2000; ++i) maxJump = std::max (maxJump, std::abs (y[i] - y[i - 1]));
        const std::vector<float> after (y.begin() + (long) (at + 600), y.begin() + (long) (at + 1800));      // from 50 ms after (the chain's delay is ~40 ms)
        const float steady = (float) (2 * std::sin (kPi * 1500 / FS) * 0.1);
        CHECK (toneFraction (after, 1500, FS, 0) > 0.9 && maxJump < steady * 1.6f, "local retune by 2 kHz: the new station is there 50 ms later (%.0f %%), largest step %.4f (a steady tone's %.4f)",
               toneFraction (after, 1500, FS, 0) * 100, maxJump, steady);
    }

    std::printf (fails ? "\n%d radio DSP check(s) FAILED\n" : "\nall radio DSP checks passed\n", fails);
    return fails > 0;
}
