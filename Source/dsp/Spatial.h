// Neurogrande — the spatial renderer.
//   encoding   each source is a stereo pair (two points ± width/2 around its direction) in Ambisonics (ACN / SN3D,
//              up to 7th order, Ambi.h), with distance gain (1/r, unity at 2 m), air absorption (a one-pole whose cut
//              falls with distance) and a near-field spread (higher orders faded as a source gets close / diffuse)
//   room       first-order early reflections of a shoebox (image-source method, Allen & Berkley 1979): six images
//              per source, delayed by their path length, absorbed, encoded from their direction (order ≤ 3);
//              a late tail from an 8-line feedback delay network whose lines are encoded from the cube's corners
//   level      a source's pair carries half of each side, so a pair playing the same signal on both sides is a point
//              source of that signal (SN3D: W = the mono signal), and the room is fed the same mid signal
//   decoding   AmbiX passthrough; speaker layouts by a sampling decoder with max-rE weights (Zotter & Frank);
//              binaural through virtual loudspeakers on a Fibonacci sphere, each filtered by the Brown & Duda (1998)
//              structural HRTF model: Woodworth ITD, the one-pole/one-zero head shadow, an elevation-dependent
//              pinna notch
//   calibration a point source at the front plays at the level it was given: stereo, each speaker at unity; speaker
//              layouts, the same total power as the stereo pair; binaural, unity at each ear in the lows, where the
//              virtual speakers add up in phase, and above them a high shelf (spectral equalisation of an
//              order-truncated binaural signal, Ben-Hur et al. 2017), fitted to the decoder's own front response,
//              that gives back what the virtual speakers' differing delays take away (above ~2 kHz: some 13-18 dB at
//              orders 1-3, up to 25 dB at higher orders, where more virtual speakers carry a source)
#pragma once
#include "Ambi.h"
#include "Synths.h"
#include <complex>

namespace ns::dsp
{
enum class OutFormat { Ambix, Binaural, Stereo, Quad, Surround51, Surround714 };

struct SourceCtl
{
    float az = 0, el = 0;      // radians: az + = left, el + = up
    float dist = 2;            // metres
    float width = 0.6f;        // radians between the pair
    float diffuse = 0;         // 0..1: spreads the direction (higher orders faded)
    float send = 0.3f;         // to the room
};

/** max-rE weights per order (Zotter & Frank 2012): g_n = P_n(cos(137.9° / (N + 1.51))) */
inline std::array<float, ambi::kMaxOrder + 1> maxRe (int N)
{
    std::array<float, ambi::kMaxOrder + 1> g {};
    const double x = std::cos (137.9 * M_PI / 180.0 / (N + 1.51));
    double a = 1, b = x; g[0] = 1; if (N >= 1) g[1] = (float) x;
    for (int n = 2; n <= N; ++n) { const double c = ((2 * n - 1) * x * b - (n - 1) * a) / n; a = b; b = c; g[(size_t) n] = (float) c; }   // Legendre recursion
    return g;
}

/** a fractional delay line (power-of-two ring, linear interpolation) */
struct Delay
{
    std::vector<float> d; int w = 0, mask = 0;
    void prepare (int n) { int sz = 1; while (sz < n + 2) sz <<= 1; d.assign ((size_t) sz, 0); w = 0; mask = sz - 1; }
    void push (float x) { d[(size_t) w] = x; w = (w + 1) & mask; }
    float read (float delay) const
    {
        const int di = (int) delay; const float f = delay - (float) di;
        const int i = (w - 1 - di) & mask, j = (i - 1) & mask;
        return d[(size_t) i] * (1 - f) + d[(size_t) j] * f;
    }
    int capacity() const { return mask + 1; }
};

/** Brown & Duda (1998) head-shadow: H(s) = (α s + β)/(s + β), β = 2c/a, α(θ) = 1.05 + 0.95 cos(θ·180/150),
    bilinear-transformed; θ = angle between the source and the ear's axis */
struct HeadShadow
{
    float b0 = 1, b1 = 0, a1 = 0, z = 0;
    void set (float thetaRad, float sr)
    {
        const float a = 0.0875f, c = 343.0f, beta = 2 * c / a;
        const float alpha = 1.05f + 0.95f * std::cos (thetaRad * 180.0f / 150.0f);
        const float k = 2 * sr;   // bilinear
        const float n0 = alpha * k + beta, n1 = -alpha * k + beta, d0 = k + beta, d1 = -k + beta;
        b0 = n0 / d0; b1 = n1 / d0; a1 = d1 / d0;
    }
    float process (float x) { const float y = b0 * x + z; z = b1 * x - a1 * y; return y; }
};

/** a peaking notch (RBJ) for the pinna cue */
struct Notch
{
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    void set (float f, float q, float gainDb, float sr)
    {
        const float A = std::pow (10.0f, gainDb / 40), w = 2 * (float) M_PI * f / sr, al = std::sin (w) / (2 * q), cw = std::cos (w);
        const float a0 = 1 + al / A;
        b0 = (1 + al * A) / a0; b1 = -2 * cw / a0; b2 = (1 - al * A) / a0; a1 = -2 * cw / a0; a2 = (1 - al / A) / a0;
    }
    float process (float x) { const float y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return y; }
};

class SpatialScene
{
public:
    static constexpr int kSources = Synth::kLayers + 1;   // the four layers + the dry input
    static constexpr float kRefDist = 2.0f;               // the distance that plays at unity (the default scene's)
    void prepare (float sampleRate, int maxBlock)
    {
        sr = sampleRate; block = maxBlock;
        for (auto& c : hoa) c.assign ((size_t) maxBlock, 0.0f);
        hoaFlat.assign ((size_t) ambi::kCh * (size_t) maxBlock, 0.0f);
        for (auto& d : srcDelay) d.prepare ((int) (sr * 0.25f));
        for (auto& l : air) l = 0; for (auto& l : airR) l = 0;
        // late tail: 8 lines, encoded from the cube's corners
        const int base[8] = { 1103, 1307, 1499, 1693, 1873, 2087, 2297, 2539 };
        // (room up to 3x: the lines are allocated for it; their lengths follow roomSize smoothly)
        for (int k = 0; k < 8; ++k) { fdnBase[(size_t) k] = (float) (base[k] * sr / 48000.0f * 2.2f); fdn[(size_t) k].prepare ((int) (fdnBase[(size_t) k] * 3.2f) + 16); fdnLen[(size_t) k] = fdnBase[(size_t) k]; fdnLp[(size_t) k] = 0; }
        preDelay.prepare ((int) (sr * 0.08f) + 8);
        for (int k = 0; k < 8; ++k)
        {
            const float x = (k & 1) ? 1.f : -1.f, y = (k & 2) ? 1.f : -1.f, z = (k & 4) ? 1.f : -1.f;
            cornerSh[(size_t) k] = ambi::sh (std::atan2 (y, x), std::atan2 (z, std::sqrt (x * x + y * y)), ambi::kMaxOrder);
        }
        reflDirs.reserve (16);
        // the binaural calibration of every order, worked out here, off the audio thread (setOrder then looks it up)
        const int o0 = order; const OutFormat f0 = format;
        for (auto& c : binCal) c.valid = false;
        for (int o = 1; o <= ambi::kMaxOrder; ++o) setOrder (o, OutFormat::Binaural, true);
        setOrder (o0, f0, true);
    }
    void setOrder (int o, OutFormat f, bool force = false)
    {
        o = std::clamp (o, 1, ambi::kMaxOrder);
        if (! force && o == order && f == format) return;
        order = o; format = f; nCh = ambi::chFor (order);
        // decoder
        speakers.clear();
        auto add = [&] (float azDeg, float elDeg) { speakers.push_back ({ azDeg * (float) M_PI / 180, elDeg * (float) M_PI / 180 }); };
        switch (format)
        {
            case OutFormat::Stereo: add (30, 0); add (-30, 0); break;
            case OutFormat::Quad: add (45, 0); add (-45, 0); add (135, 0); add (-135, 0); break;
            case OutFormat::Surround51: add (30, 0); add (-30, 0); add (0, 0); add (0, -90); add (110, 0); add (-110, 0); break;          // L R C LFE Ls Rs
            case OutFormat::Surround714: add (30, 0); add (-30, 0); add (0, 0); add (0, -90); add (90, 0); add (-90, 0); add (135, 0); add (-135, 0);
                                         add (45, 45); add (-45, 45); add (135, 45); add (-135, 45); break;                          // L R C LFE Ls Rs Lrs Rrs Ltf Rtf Ltr Rtr
            case OutFormat::Binaural:
            {
                const int L = std::clamp (2 * nCh, 16, 64);
                for (int i = 0; i < L; ++i)   // Fibonacci sphere
                {
                    const float zz = 1 - 2 * (i + 0.5f) / L, r = std::sqrt (1 - zz * zz), phi = i * 2.399963f;
                    speakers.push_back ({ std::atan2 (r * std::sin (phi), r * std::cos (phi)), std::asin (zz) });
                }
                break;
            }
            default: break;
        }
        // sampling decoder with max-rE weights, energy-normalised: D_s = (4π / L) g_n Y_nm(θ_s)
        const auto g = maxRe (order);
        dec.assign (speakers.size(), std::vector<float> ((size_t) nCh, 0));
        float en = 0; for (int n = 0; n <= order; ++n) en += (2 * n + 1) * g[(size_t) n] * g[(size_t) n];
        const float norm = 1.0f / std::sqrt (std::max (1e-6f, en));
        for (size_t s = 0; s < speakers.size(); ++s)
        {
            if (format == OutFormat::Surround51 && s == 3) continue;     // LFE stays silent
            if (format == OutFormat::Surround714 && s == 3) continue;
            const auto y = ambi::sh (speakers[s].az, speakers[s].el, order);
            for (int c = 0; c < nCh; ++c)
            {
                const int n = ambi::orderOf (c);
                // SN3D → N3D for the decoder: multiply by sqrt(2n+1)
                dec[s][(size_t) c] = y[(size_t) c] * g[(size_t) n] * std::sqrt (2.0f * n + 1) * norm;
            }
        }
        // calibration: a point source at the front plays at the level it was given. Stereo: each speaker at unity
        // (the decoder alone gives a front source +2.4 to +3 dB at orders 1-3, -2.5 dB at 7th). Speaker layouts: the
        // same total power as the stereo pair (2 x the source's), shared over the speakers that carry it.
        // (Binaural is calibrated below, at the ears.)
        {
            const auto yf = ambi::sh (0, 0, order);
            std::array<double, 64> v {};   // (at most 64 virtual speakers)
            for (size_t s = 0; s < std::min<size_t> (speakers.size(), v.size()); ++s) for (int c = 0; c < nCh; ++c) v[s] += dec[s][(size_t) c] * yf[(size_t) c];
            double k = 1;
            if (format == OutFormat::Stereo) k = v[0] > 1e-9 ? 1.0 / v[0] : 1.0;
            else if (format == OutFormat::Quad || format == OutFormat::Surround51 || format == OutFormat::Surround714)
            { double p = 0; for (size_t s = 0; s < std::min<size_t> (speakers.size(), v.size()); ++s) p += v[s] * v[s]; k = p > 1e-12 ? std::sqrt (2.0 / p) : 1.0; }
            for (auto& D : dec) for (auto& x : D) x = (float) (x * k);
        }
        decFlat.assign (speakers.size() * (size_t) nCh, 0.0f);
        for (size_t s = 0; s < speakers.size(); ++s) for (int c = 0; c < nCh; ++c) decFlat[s * (size_t) nCh + (size_t) c] = dec[s][(size_t) c];
        spk.assign (speakers.size() * (size_t) block, 0.0f);
        // binaural: Brown & Duda filters per virtual speaker and ear
        if (format == OutFormat::Binaural)
        {
            ears.assign (speakers.size(), {});
            for (size_t s = 0; s < speakers.size(); ++s)
            {
                const float az = speakers[s].az, el = speakers[s].el;
                // direction vector; ears on the ±y axis
                const float vy = std::cos (el) * std::sin (az);
                for (int e = 0; e < 2; ++e)
                {
                    const float earY = e == 0 ? 1.0f : -1.0f;            // left ear at +y
                    const float cosT = std::clamp (vy * earY, -1.0f, 1.0f), theta = std::acos (cosT);
                    auto& E = ears[s][(size_t) e];
                    E.shadow.set (theta, sr);
                    // Woodworth ITD relative to the head centre: a/c (−cos θ) for the near side, a/c (|θ| − π/2) for the far
                    const float a = 0.0875f, c = 343.0f;
                    const float tau = theta < (float) M_PI / 2 ? -a / c * std::cos (theta) : a / c * (theta - (float) M_PI / 2);
                    E.delay = (tau + a / c) * sr;   // ≥ 0
                    E.pinna.set (std::min (0.42f * sr, 6500.0f + 4000.0f * (el / ((float) M_PI / 2))), 4.0f, -10.0f + 6.0f * std::abs (el) / ((float) M_PI / 2), sr);
                    E.line.prepare (64);
                }
            }
            calibrateBinaural();
        }
        for (auto& r : reflections) r.ready = false;
    }
    int channels() const { return nCh; }
    int ord() const { return order; }
    OutFormat fmt() const { return format; }
    const std::vector<std::pair<float, float>>& reflectionDirs() const { return reflDirs; }

    // room
    float roomSize = 1.0f;   // scales a 9 x 7 x 3.5 m shoebox (and the late field's line lengths)
    float early = 0.4f, late = 0.3f, decay = 0.6f;
    float rt60 = -1;         // > 0: the late field decays by 60 dB in this many seconds (each line's feedback from its length)
    float hfRatio = 0.8f;    // RT60 of the highs / of the lows (air and absorption: the highs die sooner)
    float preDelayMs = 8;    // the late field starts after the first reflection
    // an outside first-order field added before decoding (the neural convolution: W Y Z X, ACN 0..3), and its gain
    std::array<const float*, 4> extFoa {}; float extFoaGain = 0;

    /** in: per-source stereo buffers. out: nOut channels (AmbiX = nCh channels; others = speakers / 2). */
    void process (const std::array<const float*, kSources>& L, const std::array<const float*, kSources>& R, const std::array<SourceCtl, kSources>& ctl,
                  float* const* out, int nOut, int n)
    {
        if (n > block || hoa[0].size() < (size_t) n) { for (int o = 0; o < nOut; ++o) std::fill (out[o], out[o] + n, 0.0f); return; }   // not prepared for this block
        for (int c = 0; c < nCh; ++c) std::fill (hoa[(size_t) c].begin(), hoa[(size_t) c].begin() + n, 0.0f);
        reflDirs.clear();
        std::array<float, 8> lateIn {};
        const int reflOrder = std::min (order, 3), reflCh = ambi::chFor (reflOrder);
        const float lw = 1.0f / sr * 0.0f;
        (void) lw;
        for (int s = 0; s < kSources; ++s)
        {
            if (! L[(size_t) s]) continue;
            const auto& c = ctl[(size_t) s];
            // direct: the pair
            // (each side of the pair at half: the same signal on both sides is a point source of that signal)
            // (kRefDist: the default distance, 2 m, plays at the input's level; nearer is louder, farther quieter, 1/r)
            const float d = std::max (0.3f, c.dist), gain = 0.5f * kRefDist / std::max (1.0f, d);
            const float hw = 0.5f * c.width;
            auto yL = ambi::sh (c.az + hw, c.el, order), yR = ambi::sh (c.az - hw, c.el, order);
            // diffuse / near: fade the higher orders (a wider, vaguer image)
            for (int ch = 0; ch < nCh; ++ch)
            {
                const int nn = ambi::orderOf (ch);
                const float k = std::pow (std::max (0.0f, 1.0f - c.diffuse), (float) nn);
                yL[(size_t) ch] *= k; yR[(size_t) ch] *= k;
            }
            const float airK = 1.0f - std::exp (-2 * (float) M_PI * std::clamp (20000.0f / (1 + 0.6f * d), 1500.0f, 20000.0f) / sr);
            for (int i = 0; i < n; ++i)
            {
                air[(size_t) s] += airK * (L[(size_t) s][i] - air[(size_t) s]);
                airR[(size_t) s] += airK * (R[(size_t) s][i] - airR[(size_t) s]);
                const float l = air[(size_t) s] * gain, r = airR[(size_t) s] * gain;
                for (int ch = 0; ch < nCh; ++ch) hoa[(size_t) ch][(size_t) i] += l * yL[(size_t) ch] + r * yR[(size_t) ch];
                srcDelay[(size_t) s].push (0.25f * (L[(size_t) s][i] + R[(size_t) s][i]));   // (the room hears the pair at the same half)
            }
            // early reflections: the six first-order images of a shoebox (listener at the centre)
            if (early > 0.001f)
            {
                const float Wd = 9.0f * roomSize, Dd = 7.0f * roomSize, Hd = 3.5f * roomSize;
                const float sx = d * std::cos (c.el) * std::cos (c.az), sy = d * std::cos (c.el) * std::sin (c.az), sz = d * std::sin (c.el);
                const float img[6][3] = { { Wd - sx, sy, sz }, { -Wd - sx, sy, sz }, { sx, Dd - sy, sz }, { sx, -Dd - sy, sz }, { sx, sy, Hd - sz }, { sx, sy, -Hd * 0.6f - sz } };
                for (int k = 0; k < 6; ++k)
                {
                    const float x = img[k][0], y = img[k][1], z = img[k][2];
                    const float dist = std::sqrt (x * x + y * y + z * z), az = std::atan2 (y, x), el = std::atan2 (z, std::sqrt (x * x + y * y));
                    if (s == 0) reflDirs.push_back ({ az, el });
                    const float delay = std::min ((float) srcDelay[(size_t) s].capacity() - n - 4, (dist - d) / 343.0f * sr);
                    const float g = early * 0.7f * kRefDist / std::max (1.0f, dist);
                    const auto y2 = ambi::sh (az, el, reflOrder);
                    for (int i = 0; i < n; ++i)
                    {
                        const float x0 = srcDelay[(size_t) s].read (std::max (1.0f, delay + (float) (n - 1 - i))) * g;
                        for (int ch = 0; ch < reflCh; ++ch) hoa[(size_t) ch][(size_t) i] += x0 * y2[(size_t) ch];
                    }
                }
            }
            lateIn[(size_t) s % 8] += c.send;
        }
        // late tail: an 8-line FDN fed by the sources' mono mix, lines encoded from the cube's corners
        if (late > 0.001f)
        {
            const float gOld = 0.6f + 0.38f * std::clamp (decay, 0.0f, 1.0f);
            // per line: the feedback that gives rt60 for its length (Jot), and a one-pole lowpass whose loss at high
            // frequencies makes them decay at rt60 x hfRatio
            float gk[8], lpk[8];
            const float size = std::clamp (roomSize, 0.3f, 3.0f), rt = std::clamp (rt60, 0.05f, 12.0f), hf = std::clamp (hfRatio, 0.1f, 1.5f);
            for (int k = 0; k < 8; ++k)
            {
                const float target = fdnBase[(size_t) k] * size;
                fdnLen[(size_t) k] += (target - fdnLen[(size_t) k]) * (1 - std::exp (-(float) n / (0.4f * sr)));   // a slow glide (no clicks)
                fdnLen[(size_t) k] = std::clamp (fdnLen[(size_t) k], 16.0f, (float) fdn[(size_t) k].capacity() - 8);
                if (rt60 > 0)
                {
                    const float secs = fdnLen[(size_t) k] / sr;
                    gk[k] = std::pow (10.0f, -3.0f * secs / rt);
                    // highs: g_hi = 10^(-3 secs / (rt hf)); a one-pole with DC gain 1 whose Nyquist gain is g_hi / g
                    const float ghi = std::pow (10.0f, -3.0f * secs / (rt * hf)), r = std::clamp (ghi / std::max (1e-6f, gk[k]), 0.05f, 1.0f);
                    // a one-pole y += (1 - b)(x - y) whose gain at 6 kHz is r: (r² - 1) b² + (2 - 2 r² cos w) b + (r² - 1) = 0
                    if (r >= 0.999f) lpk[k] = 1.0f;
                    else
                    {
                        const float c = std::cos (2 * (float) M_PI * std::min (6000.0f, 0.45f * sr) / sr), A = r * r - 1, B = 2 - 2 * r * r * c;
                        const float disc = std::max (0.0f, B * B - 4 * A * A), bb = (-B + std::sqrt (disc)) / (2 * A);
                        lpk[k] = std::clamp (1 - bb, 0.02f, 1.0f);
                    }
                }
                else { gk[k] = gOld; lpk[k] = 0.4f; }
            }
            const float preSamples = std::clamp (preDelayMs, 0.0f, 75.0f) * 0.001f * sr;
            for (int i = 0; i < n; ++i)
            {
                float in0 = 0; for (int s = 0; s < kSources; ++s) if (L[(size_t) s]) in0 += 0.25f * (L[(size_t) s][i] + R[(size_t) s][i]) * ctl[(size_t) s].send;
                preDelay.push (in0);
                const float in = preSamples >= 1 ? preDelay.read (preSamples) : in0;
                float o[8]; float sum = 0;
                for (int k = 0; k < 8; ++k) { const float v = fdn[(size_t) k].read (fdnLen[(size_t) k]); fdnLp[(size_t) k] += lpk[k] * (v - fdnLp[(size_t) k]); o[k] = fdnLp[(size_t) k]; sum += o[k]; }
                const float h = sum * 0.25f;
                // irregular injection gains (they must not sum to zero, or the lines cancel in the low orders)
                static const float inj[8] = { 1.0f, 0.8f, -0.6f, 0.9f, 0.7f, -0.5f, 0.75f, 0.85f };
                for (int k = 0; k < 8; ++k) fdn[(size_t) k].push ((o[k] - h) * gk[k] + in * 0.7f * inj[k]);
                for (int k = 0; k < 8; ++k)
                {
                    const float x = o[k] * late * 1.6f * kRefDist;   // (the room keeps its balance with the direct sound)
                    for (int ch = 0; ch < nCh; ++ch) hoa[(size_t) ch][(size_t) i] += x * cornerSh[(size_t) k][(size_t) ch];
                }
            }
        }
        if (extFoaGain > 0 && nCh >= 4)
            for (int c = 0; c < 4; ++c) if (extFoa[(size_t) c]) for (int i = 0; i < n; ++i) hoa[(size_t) c][(size_t) i] += extFoaGain * extFoa[(size_t) c][i];
        // DirAC-style analysis of the output field (first order): intensity vector I = W·(X, Y, Z), diffuseness
        if (nCh >= 4)
        {
            double ix = 0, iy = 0, iz = 0, e = 0;
            for (int i = 0; i < n; ++i)
            {
                const double w = hoa[0][(size_t) i], y = hoa[1][(size_t) i], z = hoa[2][(size_t) i], x = hoa[3][(size_t) i];
                ix += w * x; iy += w * y; iz += w * z; e += 0.5 * (w * w + x * x + y * y + z * z);
            }
            const double mag = std::sqrt (ix * ix + iy * iy + iz * iz);
            fieldAz = (float) std::atan2 (iy, ix); fieldEl = (float) std::atan2 (iz, std::sqrt (ix * ix + iy * iy));
            fieldDiffuse = (float) std::clamp (1.0 - mag / (e + 1e-12), 0.0, 1.0); fieldEnergy = (float) (e / n);
        }
        decode (out, nOut, n);
    }
    float fieldAz = 0, fieldEl = 0, fieldDiffuse = 1, fieldEnergy = 0;
    /** the HOA bus of the last block (for meters) */
    const std::vector<float>& channel (int c) const { return hoa[(size_t) c]; }

private:
    void decode (float* const* out, int nOut, int n)
    {
        for (int o = 0; o < nOut; ++o) std::fill (out[o], out[o] + n, 0.0f);
        if (format == OutFormat::Ambix)
        {
            for (int c = 0; c < std::min (nOut, nCh); ++c) std::copy (hoa[(size_t) c].begin(), hoa[(size_t) c].begin() + n, out[c]);
            return;
        }
        // speaker feeds for the whole block in one matrix product: [S x nCh] · [nCh x n]
        const int S = (int) speakers.size();
        for (int c = 0; c < nCh; ++c) std::copy (hoa[(size_t) c].begin(), hoa[(size_t) c].begin() + n, hoaFlat.begin() + (long) c * n);
        ns::ml::gemm (false, false, S, n, nCh, 1.0f, decFlat.data(), hoaFlat.data(), 0.0f, spk.data());   // Accelerate on the Mac
        if (format == OutFormat::Binaural)
        {
            if (nOut < 2) return;
            for (int s = 0; s < S; ++s)
            {
                const float* x = spk.data() + (size_t) s * (size_t) n;
                for (int e = 0; e < 2; ++e)
                {
                    auto& E = ears[(size_t) s][(size_t) e]; float* o = out[e];
                    for (int i = 0; i < n; ++i) { E.line.push (x[i]); o[i] += E.pinna.process (E.shadow.process (E.line.read (E.delay))); }
                }
            }
            for (int e = 0; e < 2; ++e) { auto& q = earEq[(size_t) e]; float* o = out[e]; for (int i = 0; i < n; ++i) o[i] = q.process (o[i]); }
            return;
        }
        for (int s = 0; s < std::min (nOut, S); ++s) std::copy (spk.begin() + (long) s * n, spk.begin() + (long) (s + 1) * n, out[s]);
    }

    /** the binaural decoder's response at one ear to a unit point source at the front, from the filters themselves:
        sum over the virtual speakers of decoder gain x head shadow x pinna notch x the interpolated delay */
    std::complex<double> frontResponse (double f, int e) const
    {
        const double w = 2 * M_PI * f / sr; const std::complex<double> z1 = std::polar (1.0, -w), z2 = z1 * z1;
        std::complex<double> h = 0;
        for (size_t s = 0; s < speakers.size(); ++s)
        {
            const double v = frontGain[s];
            const auto& E = ears[s][(size_t) e];
            const auto hs = ((double) E.shadow.b0 + (double) E.shadow.b1 * z1) / (1.0 + (double) E.shadow.a1 * z1);
            const auto hp = ((double) E.pinna.b0 + (double) E.pinna.b1 * z1 + (double) E.pinna.b2 * z2) / (1.0 + (double) E.pinna.a1 * z1 + (double) E.pinna.a2 * z2);
            const int di = (int) E.delay; const double fr = E.delay - di;
            const auto hd = std::pow (z1, di) * ((1 - fr) + fr * z1);
            h += v * hs * hp * hd;
        }
        return h;
    }
    /** binaural level: unity at the ears for a front source in the lows (60-250 Hz: the virtual speakers add in phase),
        and a high shelf whose gain brings the average power of the highs (3-12 kHz, where they add out of phase) back to
        unity, its corner fitted to the fall in between (200 Hz - 3 kHz) */
    void calibrateBinaural()
    {
        auto& cal = binCal[(size_t) order];
        if (cal.valid && cal.rate == sr)
        {
            for (auto& D : dec) for (auto& x : D) x = (float) (x * cal.k);
            for (size_t s = 0; s < speakers.size(); ++s) for (int c = 0; c < nCh; ++c) decFlat[s * (size_t) nCh + (size_t) c] = dec[s][(size_t) c];
            shelfGainDb = cal.shelfDb; shelfHz = cal.shelfHz;
            for (auto& q : earEq) q.setHighShelf (shelfHz, shelfGainDb, sr);
            return;
        }
        const auto yf = ambi::sh (0, 0, order);
        frontGain.assign (speakers.size(), 0.0);
        for (size_t s = 0; s < speakers.size(); ++s) for (int c = 0; c < nCh; ++c) frontGain[s] += dec[s][(size_t) c] * yf[(size_t) c];
        double lo = 0; int nl = 0;
        for (double f = 60; f <= 250; f *= 1.25) { for (int e = 0; e < 2; ++e) lo += std::norm (frontResponse (f, e)); nl += 2; }
        lo = std::sqrt (lo / std::max (1, nl));
        const double k = lo > 1e-9 ? 1.0 / lo : 1.0;
        for (auto& D : dec) for (auto& x : D) x = (float) (x * k);
        for (auto& v : frontGain) v *= k;
        for (size_t s = 0; s < speakers.size(); ++s) for (int c = 0; c < nCh; ++c) decFlat[s * (size_t) nCh + (size_t) c] = dec[s][(size_t) c];
        // the response on a log grid (both ears' mean power)
        std::array<double, 160> fq {}, pw {}; std::array<std::complex<double>, 160> zz {}; int n = 0;
        for (double f = 200; f <= std::min (12000.0, 0.45 * sr) && n < (int) fq.size(); f *= 1.03, ++n)
        { fq[(size_t) n] = f; zz[(size_t) n] = std::polar (1.0, -2 * M_PI * f / sr); pw[(size_t) n] = 0.5 * (std::norm (frontResponse (f, 0)) + std::norm (frontResponse (f, 1))); }
        auto shelf2 = [&zz] (const Shelf& q, int i)   // |S(f_i)|²
        {
            const std::complex<double> z1 = zz[(size_t) i], z2 = z1 * z1;
            return std::norm (((double) q.b0 + (double) q.b1 * z1 + (double) q.b2 * z2) / (1.0 + (double) q.a1 * z1 + (double) q.a2 * z2));
        };
        double bestErr = 1e30, bestF = 2000, bestG = 0;
        for (double f0 = 300; f0 <= 5000; f0 *= 1.06)
        {
            // the gain: the highs' mean power x the shelf = 1 (bisection; more gain, more power)
            double g0 = 0, g1 = 30; Shelf q;
            for (int it = 0; it < 18; ++it)
            {
                const double g = 0.5 * (g0 + g1); q.setHighShelf ((float) f0, (float) g, sr);
                double m = 0; int c = 0; for (int i = 0; i < n; ++i) if (fq[(size_t) i] >= 3000) { m += pw[(size_t) i] * shelf2 (q, i); ++c; }
                (c > 0 && m / c < 1 ? g0 : g1) = g;
            }
            const double g = 0.5 * (g0 + g1); q.setHighShelf ((float) f0, (float) g, sr);
            double err = 0; for (int i = 0; i < n; ++i) if (fq[(size_t) i] <= 3000) { const double d = 10 * std::log10 (pw[(size_t) i] * shelf2 (q, i) + 1e-30); err += d * d; }
            if (err < bestErr) { bestErr = err; bestF = f0; bestG = g; }
        }
        shelfGainDb = (float) bestG; shelfHz = (float) bestF;
        for (auto& q : earEq) q.setHighShelf (shelfHz, shelfGainDb, sr);
        cal = { true, sr, k, shelfGainDb, shelfHz };
    }
    struct BinCal { bool valid = false; float rate = 0; double k = 1; float shelfDb = 0, shelfHz = 0; };
    std::array<BinCal, ambi::kMaxOrder + 1> binCal {};
public:
    float shelfGainDb = 0, shelfHz = 0;   // the binaural equaliser (for the tests)
private:

    struct Dir { float az, el; };
    struct Ear { HeadShadow shadow; Notch pinna; Delay line; float delay = 0; };
    struct Refl { bool ready = false; };
    float sr = 48000; int block = 512, order = 3, nCh = 16; OutFormat format = OutFormat::Binaural;
    std::array<std::vector<float>, ambi::kCh> hoa;
    std::array<Delay, kSources> srcDelay; std::array<float, kSources> air {}, airR {};
    std::array<Delay, 8> fdn; std::array<float, 8> fdnLen {}, fdnLp {}, fdnBase {}; std::array<ambi::Coefs, 8> cornerSh {}; Delay preDelay;
    struct Shelf   // RBJ high shelf (S = 1)
    {
        float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
        void setHighShelf (float f, float gainDb, float rate)
        {
            const double A = std::pow (10.0, gainDb / 40), w = 2 * M_PI * f / rate, cw = std::cos (w), al = std::sin (w) / 2 * std::sqrt (2.0), sa = 2 * std::sqrt (A) * al;
            const double a0 = (A + 1) - (A - 1) * cw + sa;
            b0 = (float) (A * ((A + 1) + (A - 1) * cw + sa) / a0); b1 = (float) (-2 * A * ((A - 1) + (A + 1) * cw) / a0); b2 = (float) (A * ((A + 1) + (A - 1) * cw - sa) / a0);
            a1 = (float) (2 * ((A - 1) - (A + 1) * cw) / a0); a2 = (float) (((A + 1) - (A - 1) * cw - sa) / a0);
            z1 = z2 = 0;
        }
        float process (float x) { const float y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return y; }
    };
    std::array<Shelf, 2> earEq {}; std::vector<double> frontGain;
    std::vector<Dir> speakers; std::vector<std::vector<float>> dec; std::vector<float> decFlat, spk, hoaFlat; std::vector<std::array<Ear, 2>> ears;
    std::array<Refl, 6> reflections; std::vector<std::pair<float, float>> reflDirs;
};
} // namespace ns::dsp
