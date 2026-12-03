#include "../Source/dsp/Spatial.h"
#include "../Source/dsp/Room.h"
#include <random>
#include <cstdio>
using namespace ns::dsp;
static int fails = 0;
#define CHECK(c, ...) do { std::printf ((c) ? "  ok   " : "  FAIL "); std::printf (__VA_ARGS__); std::printf ("\n"); if (! (c)) ++fails; } while (0)
struct Out { std::vector<std::vector<float>> ch; std::vector<float> in; };
// stimuli: pink noise (equal power per octave, like program material: the default), white noise, noise below 1.5 kHz,
// noise above 3 kHz. The binaural decoder is equalised flat on average; white noise would weigh every check by its
// top octaves, where the virtual speakers' differing delays comb the response
enum Stim { Pink, White, Low, High };
static Out render (OutFormat f, int order, float azDeg, float elDeg, int nOut, float early = 0, float late = 0, float width = 0.0f, Stim stim = Pink)
{
    SpatialScene sc; sc.setOrder (order, f, true); sc.prepare (48000, 512); sc.setOrder (order, f, true);
    sc.early = early; sc.late = late;
    std::mt19937 rng (3); std::normal_distribution<float> nd;
    std::vector<float> L (512), R (512);
    std::array<SourceCtl, SpatialScene::kSources> ctl {}; ctl[0].az = azDeg * (float) M_PI / 180; ctl[0].el = elDeg * (float) M_PI / 180; ctl[0].dist = 1; ctl[0].width = width; ctl[0].send = late > 0 ? 0.5f : 0.0f;
    Out o; o.ch.assign ((size_t) nOut, {});
    std::vector<std::vector<float>> blk ((size_t) nOut, std::vector<float> (512)); std::vector<float*> ptr; for (auto& b : blk) ptr.push_back (b.data());
    float p[7] {}, lp[4] {}; const float aLo = 1 - std::exp (-2 * (float) M_PI * 1500 / 48000.0f), aHi = 1 - std::exp (-2 * (float) M_PI * 3000 / 48000.0f);
    for (int b = 0; b < 60; ++b)
    {
        for (int i = 0; i < 512; ++i)
        {
            const float w = nd (rng); float x = w;
            if (stim == Pink)   // Paul Kellet's filter
            {
                p[0] = 0.99886f * p[0] + w * 0.0555179f; p[1] = 0.99332f * p[1] + w * 0.0750759f; p[2] = 0.96900f * p[2] + w * 0.1538520f;
                p[3] = 0.86650f * p[3] + w * 0.3104856f; p[4] = 0.55000f * p[4] + w * 0.5329522f; p[5] = -0.7616f * p[5] - w * 0.0168980f;
                x = (p[0] + p[1] + p[2] + p[3] + p[4] + p[5] + p[6] + w * 0.5362f) * 0.25f; p[6] = w * 0.115926f;
            }
            else if (stim == Low) { float y = w; for (auto& q : lp) { q += aLo * (y - q); y = q; } x = 3 * y; }
            else if (stim == High) { float y = w; for (auto& q : lp) { q += aHi * (y - q); y = q; } x = w - y; }
            L[(size_t) i] = R[(size_t) i] = 0.2f * x;
        }
        std::array<const float*, SpatialScene::kSources> l { L.data() }, r { R.data() };
        sc.process (l, r, ctl, ptr.data(), nOut, 512);
        if (b >= 10) { for (int c = 0; c < nOut; ++c) o.ch[(size_t) c].insert (o.ch[(size_t) c].end(), blk[(size_t) c].begin(), blk[(size_t) c].end()); o.in.insert (o.in.end(), L.begin(), L.end()); }
    }
    return o;
}
/** a front source's gain (dB) at each output for a sine (L = R: a pair with no width is a point source of it) */
static std::vector<double> sineGains (OutFormat f, int order, double hz, int nOut, float azDeg = 0)
{
    SpatialScene sc; sc.prepare (48000, 512); sc.setOrder (order, f, true); sc.early = 0; sc.late = 0;
    std::array<SourceCtl, SpatialScene::kSources> ctl {}; ctl[0].az = azDeg * (float) M_PI / 180; ctl[0].dist = 0.3f; ctl[0].width = 0; ctl[0].send = 0;   // (the nearest: air absorption above 17 kHz only)
    std::vector<float> L (512); std::vector<std::vector<float>> blk ((size_t) nOut, std::vector<float> (512)); std::vector<float*> ptr; for (auto& b : blk) ptr.push_back (b.data());
    std::vector<double> e ((size_t) nOut, 0.0); int64_t t = 0, cnt = 0;
    for (int b = 0; b < 50; ++b)
    {
        for (int i = 0; i < 512; ++i, ++t) L[(size_t) i] = (float) std::sin (2 * M_PI * hz * (double) t / 48000.0);
        std::array<const float*, SpatialScene::kSources> l { L.data() }, r { L.data() };
        sc.process (l, r, ctl, ptr.data(), nOut, 512);
        if (b >= 20) { for (int c = 0; c < nOut; ++c) for (float v : blk[(size_t) c]) e[(size_t) c] += (double) v * v; cnt += 512; }
    }
    // (the source sits at 0.3 m, inside the reference distance: its known distance gain is taken out, so the decoders are measured)
    const double near = 20 * std::log10 (SpatialScene::kRefDist / std::max (1.0f, 0.3f));
    std::vector<double> g ((size_t) nOut); for (int c = 0; c < nOut; ++c) g[(size_t) c] = 10 * std::log10 (2 * e[(size_t) c] / (double) cnt + 1e-30) - near;
    return g;
}
static double rms (const std::vector<float>& x) { double e = 0; for (float v : x) e += v * v; return std::sqrt (e / x.size()); }
static double db (double x) { return 20 * std::log10 (x + 1e-12); }
// lag (samples) of y relative to x by cross-correlation (positive: y later)
static int lag (const std::vector<float>& x, const std::vector<float>& y)
{
    int best = 0; double bv = -1e30;
    for (int l = -40; l <= 40; ++l) { double s = 0; for (size_t i = 64; i + 64 < x.size(); ++i) s += x[i] * y[(size_t) ((int) i + l)]; if (s > bv) { bv = s; best = l; } }
    return best;
}
int main()
{
    // ---- calibration: a source at the front plays at the level it was given
    {
        // stereo: each speaker at unity, at every order
        double worst = 0; for (int o : { 1, 2, 3, 5, 7 }) for (double g : sineGains (OutFormat::Stereo, o, 1000, 2)) worst = std::max (worst, std::abs (g));
        CHECK (worst < 0.3, "calibration, stereo: a front source reaches each speaker at unity (orders 1-7, worst %+.2f dB)", worst);
        // speakers: the stereo pair's total power (2 x the source's), shared over the layout
        double worstP = 0;
        for (auto [fmt, n] : { std::pair { OutFormat::Quad, 4 }, std::pair { OutFormat::Surround51, 6 }, std::pair { OutFormat::Surround714, 12 } })
            for (int o : { 1, 3, 7 })
            { double p = 0; for (double g : sineGains (fmt, o, 1000, n)) p += std::pow (10.0, g / 10); worstP = std::max (worstP, std::abs (10 * std::log10 (p / 2))); }
        CHECK (worstP < 0.3, "calibration, speakers: a front source has the stereo pair's power over quad / 5.1 / 7.1.4 (orders 1, 3, 7, worst %+.2f dB)", worstP);
        // ambix: SN3D, a front source's W is the signal itself
        double worstW = 0; for (int o : { 1, 3, 7 }) worstW = std::max (worstW, std::abs (sineGains (OutFormat::Ambix, o, 1000, 1)[0]));
        CHECK (worstW < 0.1, "calibration, ambix: a front point source (a pair with the same signal on both sides) has W = the signal (worst %+.2f dB)", worstW);
        // a pair with independent sides: W carries their mid (each side at half)
        auto ind = [] { SpatialScene sc; sc.prepare (48000, 512); sc.setOrder (1, OutFormat::Ambix, true); sc.early = 0; sc.late = 0;
                        std::array<SourceCtl, SpatialScene::kSources> ctl {}; ctl[0].dist = 1; ctl[0].width = 0.8f; ctl[0].send = 0;
                        std::vector<float> L (512), R (512), W (512), z1 (512), z2 (512), z3 (512); float* p[4] = { W.data(), z1.data(), z2.data(), z3.data() };
                        double e = 0, em = 0;
                        for (int b = 0; b < 40; ++b)
                        {
                            for (int i = 0; i < 512; ++i) { const double t = (b * 512 + i) / 48000.0; L[(size_t) i] = (float) std::sin (2 * M_PI * 500 * t); R[(size_t) i] = (float) std::sin (2 * M_PI * 700 * t); }
                            std::array<const float*, SpatialScene::kSources> l { L.data() }, r { R.data() };
                            sc.process (l, r, ctl, p, 4, 512);
                            if (b >= 10) for (int i = 0; i < 512; ++i) { e += W[(size_t) i] * (double) W[(size_t) i]; const double m = 0.5 * (L[(size_t) i] + R[(size_t) i]); em += m * m; }
                        }
                        return 10 * std::log10 (e / em) - 20 * std::log10 (SpatialScene::kRefDist); }();   // (at 1 m: the distance gain taken out)
        CHECK (std::abs (ind) < 0.1, "calibration, ambix: an independent pair's W is its mid (%+.2f dB)", ind);
        // binaural: flat for a front source, at each ear: unity to 2 kHz, and on average above
        for (int o : { 1, 2, 3, 5, 7 })
        {
            const double tol = o == 1 ? 3.5 : 2.0;   // (first order's own decode rises some 3 dB about 2 kHz)
            double lo = 1e9, hi = -1e9; for (double hz = 63; hz <= 2000; hz *= std::pow (2.0, 1.0 / 3)) for (double g : sineGains (OutFormat::Binaural, o, hz, 2)) { lo = std::min (lo, g); hi = std::max (hi, g); }
            double pw = 0; int n = 0; for (double hz = 3000; hz <= 12000; hz *= std::pow (2.0, 1.0 / 24)) for (double g : sineGains (OutFormat::Binaural, o, hz, 2)) { pw += std::pow (10.0, g / 10); ++n; }
            const double avg = 10 * std::log10 (pw / n);
            CHECK (lo > -tol && hi < tol && std::abs (avg) < 2, "calibration, binaural order %d: a front source at each ear %+.1f..%+.1f dB from 63 Hz to 2 kHz, %+.1f dB on average from 3 to 12 kHz", o, lo, hi, avg);
        }
    }
    // binaural: a source on the left is louder and earlier in the left ear
    auto left = render (OutFormat::Binaural, 3, 90, 0, 2), right = render (OutFormat::Binaural, 3, -90, 0, 2), front = render (OutFormat::Binaural, 3, 0, 0, 2);
    const double ildL = db (rms (left.ch[0])) - db (rms (left.ch[1])), ildR = db (rms (right.ch[0])) - db (rms (right.ch[1])), ildF = db (rms (front.ch[0])) - db (rms (front.ch[1]));
    CHECK (ildL > 3 && ildR < -3 && std::abs (ildF) < 1.0, "binaural ILD: left source %+.1f dB, right %+.1f dB, front %+.1f dB", ildL, ildR, ildF);
    const double frontRe = db (rms (front.ch[0])) - db (rms (front.in)) - 20 * std::log10 (SpatialScene::kRefDist);   // (rendered at 1 m: its distance gain taken out)
    CHECK (std::abs (frontRe) < 1.5, "binaural level: a frontal source (pink noise) reaches each ear at %+.1f dB re. the input (at the reference distance)", frontRe);
    const int itdL = lag (left.ch[0], left.ch[1]);
    CHECK (itdL > 5 && itdL < 40, "binaural ITD: a left source reaches the right ear %d samples later (%.2f ms; Woodworth ~0.66 ms max)", itdL, itdL / 48.0);
    // ambix: first order, ACN 1 = Y (left), ACN 3 = X (front)
    auto ax = render (OutFormat::Ambix, 1, 90, 0, 4);
    double c1 = 0, c3 = 0; for (size_t i = 0; i < ax.ch[0].size(); ++i) { c1 += ax.ch[0][i] * ax.ch[1][i]; c3 += ax.ch[0][i] * ax.ch[3][i]; }
    CHECK (c1 > 0 && std::abs (c3) < std::abs (c1) * 0.05, "ambix: a left source is in Y (ACN 1), not X (corr W·Y %+.3g, W·X %+.3g)", c1, c3);
    // stereo decode: a source at +30° is in the left speaker
    auto st = render (OutFormat::Stereo, 3, 30, 0, 2);
    CHECK (db (rms (st.ch[0])) - db (rms (st.ch[1])) > 6, "stereo decode: +30° source %.1f dB louder on the left", db (rms (st.ch[0])) - db (rms (st.ch[1])));
    // max-rE decoding keeps the loudness steady as a source travels round (order 3, 8 directions). Below 1.5 kHz the
    // decoder sets it; above 3 kHz the head shadow does (Brown & Duda: the near ear of a lateral source +6 dB, the far
    // one -11 dB, each ear of a frontal source -2.4 dB: 5.5 dB more power at the sides), so there the variation is
    // checked against the model's own
    auto round = [] (Stim s) { double lo = 1e9, hi = -1e9;
        for (int a = 0; a < 360; a += 45) { auto q = render (OutFormat::Binaural, 3, (float) a, 0, 2, 0, 0, 0, s); const double e = db (std::sqrt (rms (q.ch[0]) * rms (q.ch[0]) + rms (q.ch[1]) * rms (q.ch[1]))); lo = std::min (lo, e); hi = std::max (hi, e); }
        return hi - lo; };
    {
        const double vLow = round (Low), vHigh = round (High), vPink = round (Pink);
        const auto alpha = [] (double th) { return 1.05 + 0.95 * std::cos (th * 180.0 / 150.0); };
        const double model = 10 * std::log10 ((alpha (0) * alpha (0) + alpha (M_PI) * alpha (M_PI)) / (2 * alpha (M_PI / 2) * alpha (M_PI / 2)));
        CHECK (vLow < 3.0, "binaural loudness round the head below 1.5 kHz varies %.1f dB (max-rE decoding)", vLow);
        CHECK (std::abs (vHigh - model) < 1.5, "binaural loudness round the head above 3 kHz varies %.1f dB (the head shadow model's own: %.1f dB); pink noise %.1f dB", vHigh, model, vPink);
    }
    // 7th order 7.1.4
    auto s714 = render (OutFormat::Surround714, 7, 45, 45, 12);
    int loud = 0; double m = 0; for (int c = 0; c < 12; ++c) if (rms (s714.ch[(size_t) c]) > m) { m = rms (s714.ch[(size_t) c]); loud = c; }
    CHECK (loud == 8 && rms (s714.ch[3]) == 0, "7.1.4: a source up-left-front is loudest in Ltf (channel %d), LFE silent", loud);
    // room: reflections and tail add energy after the direct sound stops
    auto dry = render (OutFormat::Binaural, 3, 0, 0, 2, 0, 0), wet = render (OutFormat::Binaural, 3, 0, 0, 2, 0.6f, 0.6f);
    CHECK (rms (wet.ch[0]) > rms (dry.ch[0]) * 1.12, "early reflections + late tail (send 0.5) add energy (%.1f dB)", db (rms (wet.ch[0])) - db (rms (dry.ch[0])));
    // the pair and the room hear the same half: a pair's room share does not depend on how it is fed (both sides or one)
    {
        auto share = [] (bool both)
        {
            auto run = [&] (float early, float late)
            {
                SpatialScene sc; sc.prepare (48000, 512); sc.setOrder (3, OutFormat::Ambix, true); sc.early = early; sc.late = late; sc.rt60 = 1.0f;
                std::array<SourceCtl, SpatialScene::kSources> ctl {}; ctl[0].dist = 2; ctl[0].width = 0; ctl[0].send = 0.5f;
                std::vector<float> L (512), R (512); std::vector<std::vector<float>> blk (16, std::vector<float> (512)); std::vector<float*> ptr; for (auto& b : blk) ptr.push_back (b.data());
                std::mt19937 rng (5); std::normal_distribution<float> nd; double e = 0;
                for (int b = 0; b < 120; ++b)
                {
                    for (int i = 0; i < 512; ++i) { L[(size_t) i] = 0.2f * nd (rng); R[(size_t) i] = both ? L[(size_t) i] : 0.0f; }
                    std::array<const float*, SpatialScene::kSources> l { L.data() }, r { R.data() };
                    sc.process (l, r, ctl, ptr.data(), 16, 512);
                    if (b >= 40) for (float v : blk[0]) e += (double) v * v;
                }
                return e;
            };
            return 10 * std::log10 (run (0.6f, 0.6f) / run (0, 0));
        };
        const double a = share (true), b = share (false);
        CHECK (std::abs (a - b) < 0.3, "the room's share of a pair: %.1f dB fed on both sides, %.1f dB on one (the same)", a, b);
    }
    // ---- the late field: the decay it is asked for (RT60 measured on an impulse, Schroeder backwards integration)
    auto measureRt = [] (float rt60, float size, float hf, bool highs) -> double
    {
        SpatialScene sc; sc.setOrder (1, OutFormat::Ambix, true); sc.prepare (48000, 256); sc.setOrder (1, OutFormat::Ambix, true);
        sc.early = 0; sc.late = 1; sc.rt60 = rt60; sc.roomSize = size; sc.hfRatio = hf; sc.preDelayMs = 0;
        std::array<SourceCtl, SpatialScene::kSources> ctl {}; ctl[0].dist = 1; ctl[0].send = 1;
        std::vector<float> L (256, 0.0f), W; std::vector<std::vector<float>> blk (4, std::vector<float> (256)); std::vector<float*> ptr; for (auto& q : blk) ptr.push_back (q.data());
        // settle the line lengths at this size first (silence), then the impulse
        for (int b = 0; b < 400; ++b) { std::array<const float*, SpatialScene::kSources> l { L.data() }, r { L.data() }; sc.process (l, r, ctl, ptr.data(), 4, 256); }
        std::mt19937 rng (7); std::normal_distribution<float> nd;
        for (int b = 0; b < (int) (48000 * 3.0 * std::max (1.0f, rt60) / 256); ++b)
        {
            for (int i = 0; i < 256; ++i) L[(size_t) i] = (b < 4) ? 0.5f * nd (rng) : 0.0f;   // a 21 ms noise burst
            std::array<const float*, SpatialScene::kSources> l { L.data() }, r { L.data() };
            sc.process (l, r, ctl, ptr.data(), 4, 256);
            W.insert (W.end(), blk[0].begin(), blk[0].end());
        }
        if (highs) for (int pass = 0; pass < 3; ++pass) { float prev = 0; for (auto& v : W) { const float y = v - prev; prev = v; v = y; } }   // three differences: +18 dB / octave towards the top
        std::vector<double> sch (W.size()); double acc = 0; for (size_t i = W.size(); i-- > 0;) { acc += (double) W[i] * W[i]; sch[i] = acc; }
        auto dbAt = [&] (size_t i) { return 10 * std::log10 (sch[i] / sch[0] + 1e-30); };
        size_t i5 = 0, i25 = 0; for (size_t i = 0; i < sch.size(); ++i) { if (! i5 && dbAt (i) < -5) i5 = i; if (! i25 && dbAt (i) < -25) { i25 = i; break; } }
        return i25 > i5 ? 3.0 * (double) (i25 - i5) / 48000.0 : -1;   // T20 x 3
    };
    for (float rt : { 0.4f, 1.0f, 2.5f })
    {
        const double m = measureRt (rt, 1.0f, 1.0f, false);
        CHECK (m > 0 && std::abs (m - rt) / rt < 0.2, "late field: asked for rt60 %.1f s, measured %.2f s (T20)", rt, m);
    }
    {
        const double small = measureRt (1.0f, 0.4f, 1.0f, false), big = measureRt (1.0f, 2.5f, 1.0f, false);
        CHECK (std::abs (small - 1.0) < 0.25 && std::abs (big - 1.0) < 0.25, "the reverb time holds at any room size (x0.4: %.2f s, x2.5: %.2f s)", small, big);
        const double hiFull = measureRt (1.5f, 1.0f, 1.0f, true), hiDamped = measureRt (1.5f, 1.0f, 0.4f, true);
        CHECK (hiDamped < hiFull * 0.75, "highs decay sooner with hf ratio 0.4: %.2f s against %.2f s", hiDamped, hiFull);
    }
    // ---- the room analyser: a synthetic room (noise bursts through an exponential decay, decorrelated L/R, an echo)
    auto analyse = [] (float rt60, float echoMs) -> std::array<float, kRoomF>
    {
        RoomAnalyser ra; ra.prepare (48000);
        std::mt19937 rng (11); std::normal_distribution<float> nd;
        const int len = (int) (48000 * std::max (1.5f, rt60 * 1.5f));
        std::vector<float> irL ((size_t) len), irR ((size_t) len);
        const float k = std::log (1000.0f) / (rt60 * 48000);   // amplitude -60 dB at rt60
        for (int i = 0; i < len; ++i) { const float e = std::exp (-k * i); irL[(size_t) i] = nd (rng) * e * 0.3f; irR[(size_t) i] = nd (rng) * e * 0.3f; }
        irL[0] = irR[0] = 1.0f;   // direct sound
        const int ed = (int) (echoMs * 48); if (ed > 0 && ed < len) { irL[(size_t) ed] += 0.7f; irR[(size_t) ed] += 0.7f; }
        std::array<float, kRoomF> out {};
        std::vector<float> L (480), R (480);
        int64_t t = 0; const int period = (int) (48000 * std::max (1.2f, rt60 * 1.4f));
        for (int b = 0; b < 48000 * 30 / 480; ++b)
        {
            for (int i = 0; i < 480; ++i)
            {
                const int64_t ph = (t + i) % period;
                // a click every period, through the impulse response (a short noise burst excites it)
                L[(size_t) i] = ph < len ? irL[(size_t) ph] : 0.0f; R[(size_t) i] = ph < len ? irR[(size_t) ph] : 0.0f;
            }
            t += 480;
            ra.push (L.data(), R.data(), 480, [&] (const std::array<float, kRoomF>& f, bool) { out = f; });
        }
        return out;
    };
    for (float rt : { 0.5f, 1.5f })
    {
        const auto f = analyse (rt, 0);
        CHECK (std::abs (f[0] - rt) / rt < 0.3, "room analyser: a room of rt60 %.1f s measures %.2f s (edt %.2f s)", rt, f[0], f[3]);
    }
    {
        const auto f = analyse (0.8f, 12.0f);
        CHECK (std::abs (f[6] - 12.0f) < 1.5f && f[7] > 0.15f, "room analyser: an echo at 12 ms is found at %.1f ms (strength %.2f)", f[6], f[7]);
        CHECK (f[9] > 0.5f, "room analyser: decorrelated tails read as diffuse (%.2f)", f[9]);
        CHECK (f[5] > -15 && f[5] < 30 && f[11] >= 1 && f[11] <= 60, "room analyser: clarity %.1f dB, size %.1f m (in range)", f[5], f[11]);
    }
    std::printf (fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails;
}
// (timing harness, compiled with -DTIMING)
