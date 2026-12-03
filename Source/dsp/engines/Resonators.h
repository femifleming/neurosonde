// Neurosonde — resonators rung by the decoded noise: the network's own residual noise, shaped by its 32 decoded noise
// bands, excites a bank of 32 resonators on the harmonic series of the decoded pitch (weighted by the decoded harmonic
// distribution) and a tuned comb (a plucked string, Karplus-Strong), struck at onsets.
//
// Include this header from Synths.h after every engine and helper it uses (Engine, Control, SVF, Rand, envAt,
// dbToGain, noiseBandEdge, kTwoPi, kNoise, kHarm), at file scope: it opens namespace ns::dsp itself, so close that
// namespace before the #include and reopen it after.
#pragma once
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>
#include <vector>

namespace ns::dsp
{
/** A resonator bank rung by the decoded noise (after the resonator banks of Ableton's Resonators / Corpus and the
    tuned combs of Karplus-Strong; physically: a set of resonant bodies stirred by breath).
    - excitation: white noise through the 32 noise-band filters at their decoded levels (relative to the loudest band,
      as the harmonic engine shapes its noise), plus a strike at each onset. Neighbouring bands take independent noise
      (8 sources, a band and the one 8 above share: they do not overlap), so the bands sum in power: one noise through
      all 32 sums coherently and notches the spectrum between the bands, which pulled a broad resonance off its pole.
    - bank: 32 resonators, each a complex one-pole (a decaying phasor: unconditionally stable, retunable without a click,
      its resonance exactly at its pole: the fundamental mode sits on f0 to the cent). The n-th mode is at n f0 for
      `character` up to 0.5, then stretched toward a stiff, bell-like inharmonic series (n f0 sqrt (1 + B (n^2 - 1)),
      B up to 0.004, and a fixed +-1.5 % scatter; the fundamental staying on f0). Weights: the decoded harmonic distribution (voiced) or the decoded envelope at the
      mode (unvoiced), half-whitened against the excitation (the modes keep the harmonic distribution's shape, the
      excitation's colour shows through by half). Each mode's input is scaled to unit noise gain (exact, from its
      pole), so its level does not grow with its Q: it samples the excitation's spectrum at its frequency.
    - Q: the decay T60 of the fundamental runs from 60 ms (noisy, unvoiced input) to 0.7 s (tonal input), times
      1 .. 4 with `character`; higher modes die faster; no mode is ever wider than half the spacing of the series
      (Q >= 2: the bank always rings as a bank, never smears into a filter), and for tonal input Q >= 20 (a resonance
      broader than that is pulled off f0 by the slope of the excitation under it).
    - strikes: each mode is struck (a real impulse into its phasor: it starts at zero phase, no click) with the energy
      of ~0.1 s of its steady sound whatever its decay; the comb is plucked (one period of the excitation, boosted).
    - comb: a feedback comb tuned to f0: an integer delay, a fractional one (linear interpolation, its phase delay
      solved exactly at f0) and a linear-phase damping filter ([g, 1 - 2g, g] twice: every tap >= 0, so its gain is <= 1
      everywhere, and its delay is 2 samples at every frequency: the comb's harmonics stay harmonic; a one-pole
      low-pass here made them run sharp, its heard pitch +4 .. +16 cents), g darker as the decoded centroid nears f0.
      It is joined in by `character` (none at 0 and 1, most at 0.5): the dense harmonics of a string.
    - dry: the excitation itself, by how noisy the input is (the decoded noise against the loudness, flatness, voicing);
      none for tonal input.
    - level: every path is set from its expected variance (computed each hop from the excitation's spectrum, the
      modes' weights and the comb's loop gain at each harmonic) so the output's rms follows the decoded loudness. */
struct ResonatorEngine : Engine
{
    static constexpr int K = 32, kGrid = 128, kChunk = 16;
    static constexpr float kVar = 1.0f / 3;           // variance of Rand::bi()
    static constexpr float kLevel = 1.0f;
    // excitation
    static constexpr int kSrc = 8;
    SVF bands[kNoise]; float bg[kNoise] {}, bgT[kNoise] {}; Rand rnd[kSrc];
    std::vector<float> hb;                             // each band's power response on the grid [kNoise][kGrid]
    float gridHz[kGrid] {}, gridDf[kGrid] {}, le2[kGrid] {}; float logLo = 0, logStep = 1;
    // bank
    float re[K] {}, im[K] {}, cr[K] {}, ci[K] {}, nrm[K] {}, fr[K] {}, frT[K] {}, t6[K] {}, t6T[K] {}, g[K] {}, gT[K] {};
    float panL[K] {}, panR[K] {}, det[K] {}, strikeA[K] {};
    // comb
    std::vector<float> line; int wpos = 0, M = 10; float d = 0, fb = 0, cin = 0, cinT = 0, dcI = 0, dcO = 0, fc[3] { 0, 0, 1 };
    float gf = 0.2f, gfT = 0.2f, t60c = 0.3f, t60cT = 0.3f, burstB = 0; int burstLeft = 0, burstLen = 1, burstN = 1;
    // dry, pitch, smoothing
    float dry = 0, dryT = 0, f0 = 220, f0T = 220, sm = 0.002f, kc = 0.03f, dcR = 0.999f;
    int chunk = 0; bool strike = false; uint32_t hash = 0x2545f491u;
    float forceShares[3] { -1, -1, -1 };              // (tests: bank / comb / dry shares instead of the decoded ones)
    uint64_t resets = 0;

    void prepare (float s) override
    {
        Engine::prepare (s);
        for (int b = 0; b < kNoise; ++b)
        {
            const float lo = noiseBandEdge (b), hi = noiseBandEdge (b + 1);
            bands[b].set (std::sqrt (lo * hi), std::sqrt (lo * hi) / (hi - lo) * 1.2f, sr); bands[b].reset();
            bg[b] = bgT[b] = 0;
        }
        // the frequency grid (log, 20 Hz .. 0.49 fs) and each band's response on it: the TPT SVF's band-pass is the
        // bilinear image of s / (s^2 + k s + 1), s = j tan (pi f / fs) / g
        const float fLo = 20, fHi = 0.49f * sr;
        logLo = std::log (fLo); logStep = (std::log (fHi) - logLo) / (kGrid - 1);
        for (int i = 0; i < kGrid; ++i) gridHz[i] = std::exp (logLo + logStep * i);
        for (int i = 0; i < kGrid; ++i) gridDf[i] = 0.5f * (gridHz[std::min (kGrid - 1, i + 1)] - gridHz[std::max (0, i - 1)]);
        hb.assign ((size_t) kNoise * kGrid, 0.0f);
        for (int b = 0; b < kNoise; ++b)
            for (int i = 0; i < kGrid; ++i)
            {
                const float W = std::tan ((float) M_PI * gridHz[i] / sr) / bands[b].g;
                hb[(size_t) (b * kGrid + i)] = std::norm (std::complex<float> (0, W) / std::complex<float> (1 - W * W, bands[b].k * W));
            }
        for (int q = 0; q < kSrc; ++q) rnd[q].s = 22222u + 7919u * (uint32_t) q;
        line.assign ((size_t) (sr / 20) + 16, 0.0f); wpos = 0; dcI = dcO = 0; cin = cinT = 0; burstLeft = 0;
        for (int k = 0; k < K; ++k)
        {
            re[k] = im[k] = g[k] = gT[k] = strikeA[k] = 0;
            fr[k] = frT[k] = std::min (220.0f * (k + 1), 0.45f * sr); t6[k] = t6T[k] = 0.3f;
            hash = hash * 1664525u + 1013904223u; const float h1 = (float) (hash >> 8) / 16777216.0f;
            hash = hash * 1664525u + 1013904223u; const float h2 = (float) (hash >> 8) / 16777216.0f;
            const float p = k == 0 ? 0.0f : (k % 2 ? 1.0f : -1.0f) * (0.2f + 0.5f * h1);
            panL[k] = 1 - p; panR[k] = 1 + p; det[k] = k == 0 ? 0.0f : 2 * h2 - 1;
        }
        for (auto& v : le2) v = -60;
        dry = dryT = 0; f0 = f0T = 220; gf = gfT = 0.2f; t60c = t60cT = 0.3f; strike = false; chunk = 0;
        sm = 1 - std::exp (-1.0f / (0.01f * sr)); kc = 1 - std::exp (-(float) kChunk / (0.01f * sr));
        dcR = std::exp (-kTwoPi * 10.0f / sr);
        updateCoefficients (true);
    }

    /** ln |E|^2 at hz (the excitation's power response), interpolated on the grid */
    float excitationLogPower (float hz) const
    {
        const float p = std::clamp ((std::log (std::max (hz, 1.0f)) - logLo) / logStep, 0.0f, (float) (kGrid - 1) - 1e-3f);
        const int i = (int) p; const float f = p - i;
        return le2[i] + (le2[std::min (kGrid - 1, i + 1)] - le2[i]) * f;
    }
    /** the damping filter's gain at w: ([g, 1 - 2g, g] twice) */
    static double firGain (double g, double w) { const double h = 1 - 2 * g * (1 - std::cos (w)); return h * h; }
    /** the comb, designed for pitch (Hz), damping g (0 .. 0.25), fundamental T60 (s): integer delay m, fraction dd
        (linear interpolation), feedback gg; returns the loop gain at f0. The loop: m + the interpolator's phase delay
        + 2 (the damping filter, at every frequency) = fs / f0 exactly at f0 */
    float combDesign (float pitch, float damp, float t60, int& m, float& dd, float& gg) const
    {
        const double P = (double) sr / pitch, w0 = kTwoPi * (double) pitch / sr;
        const double total = P - 2; m = std::clamp ((int) std::floor (total), 1, (int) line.size() - 8);
        const double fr0 = std::clamp (total - m, 0.0, 0.999);
        // linear interpolation (1 - d) + d z^-1 has phase delay atan2 (d sin w, 1 - d + d cos w) / w at w: solved for d
        const double tn = std::tan (fr0 * w0);
        dd = (float) std::clamp (tn / (std::sin (w0) + tn * (1 - std::cos (w0))), 0.0, 1.0);
        const double hl = firGain (damp, w0);
        const double hi = std::sqrt (std::max (0.0, 1 - 2 * (double) dd * (1 - dd) * (1 - std::cos (w0))));
        const double want = std::exp (-6.9078 / (std::max (0.01f, t60) * pitch));
        gg = (float) std::min (0.9995, want / std::max (1e-6, hl * hi));
        return (float) (gg * hl * hi);
    }
    void setControl (const Control& c, float character) override
    {
        const float ch = std::isfinite (character) ? std::clamp (character, 0.0f, 1.0f) : 0.0f;
        if (std::isfinite (c.f0) && c.f0 > 0) f0T = std::clamp (c.f0, 20.0f, std::min (5000.0f, 0.2f * sr));
        const float loud = std::isfinite (c.loud) ? std::clamp (c.loud, -120.0f, 6.0f) : -120.0f;
        const float gate = std::isfinite (c.gate) ? std::clamp (c.gate, 0.0f, 1.0f) : 1.0f;
        const float T = dbToGain (loud) * gate * kLevel;
        auto fin = [] (float v, float def) { return std::isfinite (v) ? v : def; };
        // ---- the excitation: the decoded noise bands relative to the loudest, and its spectrum on the grid
        float mx = -300; for (int b = 0; b < kNoise; ++b) mx = std::max (mx, fin (c.noise[b], -300.0f));
        for (int b = 0; b < kNoise; ++b) bgT[b] = dbToGain (std::max (-120.0f, fin (c.noise[b], -300.0f) - mx));
        float e2max = 1e-30f;
        for (int i = 0; i < kGrid; ++i)
        {
            float p = 0;
            for (int b = 0; b < kNoise; ++b) if (bgT[b] > 1e-6f) p += bgT[b] * bgT[b] * hb[(size_t) (b * kGrid + i)];
            e2max = std::max (e2max, p); le2[i] = std::log (p + 1e-30f);
        }
        const float eFloor = 0.03f * std::sqrt (e2max);   // (-30 dB: no mode is whitened, or counted, from less)
        // ---- how tonal / how noisy
        const float voiced = std::clamp (fin (c.voicing, 0.0f) * 1.2f - 0.1f, 0.0f, 1.0f);
        const float tonal = voiced * (1 - std::clamp (fin (c.flatness, 0.1f) * 2.5f, 0.0f, 1.0f));
        const float noiseRel = std::min (1.0f, dbToGain (mx - loud + 31));    // white noise ~ 1, a tonal sound's residual far lower
        const float nz = std::clamp (std::max (noiseRel * noiseRel, 1 - tonal), 0.0f, 1.0f);
        // (the dry path opens only for noisy input: it is the very noise the resonators ring with, so even a little of
        // it correlates with their ringing and drew a tonal sound's heard pitch ~3 cents flat)
        const float dryOpen = std::clamp ((nz - 0.2f) / 0.8f, 0.0f, 1.0f);
        float pDry = 0.6f * dryOpen * dryOpen; const float combMix = std::clamp (0.5f * std::sin ((float) M_PI * ch), 0.0f, 0.5f);
        float pComb = (1 - pDry) * combMix, pBank = std::max (0.0f, 1 - pDry - pComb);
        if (forceShares[0] >= 0) { pBank = forceShares[0]; pComb = forceShares[1]; pDry = forceShares[2]; }
        // ---- decay: the fundamental's T60, for Q >= 2 (tonal: 20): T60 = Q 6.91 / (pi f)
        const float tMin = 2.2f * (2 + 18 * tonal) / f0T;
        const float t60 = std::clamp ((0.06f + 0.64f * tonal) * (1 + 3 * ch), tMin, 8.0f);
        // ---- the modes
        const float stretch = std::clamp ((ch - 0.5f) * 2, 0.0f, 1.0f), B = 0.004f * stretch * stretch;
        float W[K], Ek[K]; bool valid[K]; float hs = 0, es = 0, emx = -300;
        float envDb[K];
        for (int k = 0; k < K; ++k)
        {
            const float h = (float) (k + 1);
            const float ratio = h * std::sqrt (1 + B * (h * h - 1)) * (1 + 0.015f * stretch * det[k]);
            const float f = f0T * ratio;
            valid[k] = f < 0.45f * sr;
            frT[k] = std::min (f, 0.45f * sr);
            t6T[k] = std::max (tMin, t60 / (1 + std::max (0.0f, f - f0T) / 3000.0f));
            Ek[k] = std::sqrt (std::exp (excitationLogPower (f)));
            envDb[k] = envAt (c, f, sr); if (valid[k]) emx = std::max (emx, envDb[k]);
            if (valid[k]) hs += std::max (0.0f, fin (c.harm[k], 0.0f));
        }
        for (int k = 0; k < K; ++k) { W[k] = valid[k] ? dbToGain (std::max (-60.0f, envDb[k] - emx)) : 0.0f; es += W[k]; }
        double vBank = 0;
        for (int k = 0; k < K; ++k)
        {
            if (! valid[k]) { W[k] = 0; continue; }
            const float h = hs > 1e-9f ? std::max (0.0f, fin (c.harm[k], 0.0f)) / hs : 0.0f, e = es > 1e-9f ? W[k] / es : 0.0f;
            W[k] = voiced * h + (1 - voiced) * e;
            vBank += (double) W[k] * W[k] * std::max (Ek[k], eFloor) * (1 + (panR[k] - 1) * (panR[k] - 1));
        }
        vBank *= kVar;
        const float aBank = vBank > 1e-20 && pBank > 0 ? T * std::sqrt ((float) (pBank / vBank)) : 0.0f;
        // the strike: each mode gets the energy of ~0.1 s of its steady sound (s^2 x its steady power x T60 / 13.8),
        // so a long ring is struck more gently than a short one; no more than 2.5 x its steady amplitude; less when
        // loud (the peaks); a random sign
        const float loudK = std::clamp (0.5f / std::max (T, 1e-6f), 0.0f, 1.0f);
        for (int k = 0; k < K; ++k)
        {
            const float G = valid[k] ? W[k] / std::sqrt (std::max (Ek[k], eFloor)) : 0.0f;
            gT[k] = aBank * G;
            hash = hash * 1664525u + 1013904223u;
            const float sk = std::clamp (std::sqrt (1.4f / t6T[k]), 0.3f, 2.5f) * loudK;
            strikeA[k] = (hash & 0x100000u ? 1.0f : -1.0f) * sk * 1.4142f * std::sqrt (kVar) * gT[k] * Ek[k];
        }
        // ---- the comb: designed at the target pitch, its variance summed over its harmonics (up to 48 sampled)
        const float cen = std::isfinite (c.centroid) && c.centroid > 0 ? c.centroid : 1000.0f;
        gfT = 0.25f * std::clamp (1 - (std::log2 (cen / f0T) - 1) / 5, 0.0f, 1.0f); t60cT = t60;   // (centroid 2 x f0: darkest, 64 x: none)
        {
            int m; float dd, gg; const float g1 = combDesign (f0T, gfT, t60cT, m, dd, gg);
            const int H = std::max (1, (int) (0.49f * sr / f0T)), stride = std::max (1, H / 48);
            const double w0 = kTwoPi * (double) f0T / sr;
            double v = 0;
            for (int h = 1; h <= H; h += stride)
            {
                const double w = w0 * h;
                const double hl = firGain (gfT, w);
                const double hi = std::sqrt (std::max (0.0, 1 - 2 * (double) dd * (1 - dd) * (1 - std::cos (w))));
                const double gh = std::min (0.99995, gg * hl * hi);
                v += std::exp ((double) excitationLogPower (f0T * h)) / (1 - gh * gh) * stride;
            }
            v *= kVar * 2.0 * f0T / sr;
            cinT = v > 1e-20 && pComb > 0 ? T * std::sqrt ((float) (pComb / v)) : 0.0f;
            burstLen = std::max (8, (int) std::lround (sr / f0T));
            burstB = std::min (60.0f, 1.2f * std::clamp (std::sqrt (1.4f / t60), 0.3f, 2.5f) * loudK / std::sqrt (std::max (1e-6f, 1 - g1 * g1)));
        }
        // ---- the dry path: the excitation's variance, integrated over the grid
        {
            double v = 0; for (int i = 0; i < kGrid; ++i) v += std::exp ((double) le2[i]) * gridDf[i];
            v *= kVar * 2.0 / sr;
            dryT = v > 1e-20 && pDry > 0 ? T * std::sqrt ((float) (pDry / v)) : 0.0f;
        }
        if (c.onset && T > 1e-6f) strike = true;
    }
    /** every kChunk samples: glide the pitch, the modes and the comb toward their targets and recompute coefficients */
    void updateCoefficients (bool snap = false)
    {
        const float k = snap ? 1.0f : kc;
        f0 += (f0T - f0) * k; gf += (gfT - gf) * k; t60c += (t60cT - t60c) * k;
        for (int m = 0; m < K; ++m)
        {
            fr[m] += (frT[m] - fr[m]) * k; t6[m] += (t6T[m] - t6[m]) * k;
            const float w = kTwoPi * fr[m] / sr, r = std::exp (-6.9078f / (std::max (1e-3f, t6[m]) * sr));
            cr[m] = r * std::cos (w); ci[m] = r * std::sin (w);
            // the Im part's impulse response r^n sin (w n) has energy (1/2) (1 / (1 - r^2) - Re 1 / (1 - r^2 e^{2iw}))
            const double r2 = (double) r * r, c2 = std::cos (2.0 * w);
            const double en = 0.5 * (1 / (1 - r2) - (1 - r2 * c2) / (1 - 2 * r2 * c2 + r2 * r2));
            nrm[m] = (float) (1 / std::sqrt (std::max (en, 1e-9)));
            if (std::abs (re[m]) + std::abs (im[m]) < 1e-15f) re[m] = im[m] = 0;   // (denormals)
        }
        float gg; combDesign (f0, gf, t60c, M, d, gg);
        fb = gg; fc[0] = gf * gf; fc[1] = 2 * gf * (1 - 2 * gf); fc[2] = (1 - 2 * gf) * (1 - 2 * gf) + 2 * gf * gf;
        if (std::abs (dcO) < 1e-15f) dcO = 0;
    }
    static float softLimit (float y)
    {
        const float a = std::abs (y);
        return a <= 2.5f ? y : std::copysign (2.5f + 1.45f * std::tanh ((a - 2.5f) / 1.45f), y);
    }
    void render (float* L, float* R, int n) override
    {
        if (strike)
        {
            strike = false;
            for (int k = 0; k < K; ++k) re[k] += strikeA[k];
            burstLeft = burstN = burstLen;
        }
        const int N = (int) line.size();
        for (int i = 0; i < n; ++i)
        {
            if (chunk == 0) updateCoefficients();
            if (++chunk >= kChunk) chunk = 0;
            // the excitation
            float wn[kSrc]; for (int q = 0; q < kSrc; ++q) wn[q] = rnd[q].bi();
            float e = 0;
            for (int b = 0; b < kNoise; ++b) { bg[b] += (bgT[b] - bg[b]) * sm; if (bg[b] > 1e-6f) e += bg[b] * bands[b].bp (wn[b % kSrc]); }
            // the bank
            float l = 0, r = 0;
            for (int k = 0; k < K; ++k)
            {
                g[k] += (gT[k] - g[k]) * sm;
                const float x = e * g[k] * nrm[k];
                const float nr = re[k] * cr[k] - im[k] * ci[k] + x, ni = re[k] * ci[k] + im[k] * cr[k];
                re[k] = nr; im[k] = ni;
                l += ni * panL[k]; r += ni * panR[k];
            }
            // the comb (a strike: one period of the excitation, Hann-shaped, boosted into the loop)
            cin += (cinT - cin) * sm;
            float xin = e * cin;
            if (burstLeft > 0) { const float u = 1 - (float) burstLeft / burstN; xin *= 1 + burstB * (0.5f - 0.5f * std::cos (kTwoPi * u)); --burstLeft; }
            // the delayed signal at M + d + j, j = 0 .. 4 (linear interpolation), through the damping filter
            float li[5];
            {
                int i0 = wpos - M; if (i0 < 0) i0 += N;
                float a = line[(size_t) i0];
                for (int j = 0; j < 5; ++j)
                {
                    int i1 = i0 - 1; if (i1 < 0) i1 += N;
                    const float b = line[(size_t) i1];
                    li[j] = a + d * (b - a); a = b; i0 = i1;
                }
            }
            const float yv = xin + fb * (fc[0] * (li[0] + li[4]) + fc[1] * (li[1] + li[3]) + fc[2] * li[2]);
            line[(size_t) wpos] = yv; if (++wpos >= N) wpos = 0;
            const float yc = yv - dcI + dcR * dcO; dcI = yv; dcO = yc;
            // the dry excitation
            dry += (dryT - dry) * sm;
            const float common = yc + e * dry;
            float ol = l + common, orr = r + common;
            if (! std::isfinite (ol) || ! std::isfinite (orr))
            {
                for (int k = 0; k < K; ++k) re[k] = im[k] = 0;
                std::fill (line.begin(), line.end(), 0.0f); dcI = dcO = 0;
                for (auto& b : bands) b.reset();
                ol = orr = 0; ++resets;
            }
            L[i] += softLimit (ol); R[i] += softLimit (orr);
        }
    }
};
} // namespace ns::dsp
