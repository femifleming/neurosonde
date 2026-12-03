// Neurosonde — waveguide engines: four physical models driven by the network's decoded Control every hop.
//   tract    a Kelly–Lochbaum vocal tract (44 tube sections) shaped by fitting its formants to the decoded envelope
//   reed     a single-reed (clarinet) bore: reed reflection table, bell (Smith 1986; Cook's STK Clarinet)
//   flute    an air-jet flute: jet delay + jet nonlinearity + bore (Cook's STK Flute, Fletcher's jet drive)
//   bowed2   a bowed string with a hyperbolic friction curve and stick / slip hysteresis (McIntyre, Schumacher &
//            Woodhouse 1983; Smith & Woodhouse 2000), meant to replace BowedEngine in the same slot
// Included from Synths.h *inside namespace ns::dsp*, after every engine and helper there (Engine, Control, SVF, Rand,
// dbToGain, envAt, noiseBandEdge), just before `enum class Mode`: so it opens no namespace of its own (its classes
// are ns::dsp's) and includes nothing (everything it uses, <algorithm> <array> <cmath> <cstdint> <vector>, is already
// in through Synths.h; a standard header included inside a namespace would break). Its helpers live in ns::dsp::wg.
//
// Tuning. Every loop filter in the three self-oscillating models is linear-phase (a symmetric FIR of exactly M
// samples' delay) and the delay lines are read with 4-point Lagrange interpolation (maximally flat phase delay), so
// each bore / string is harmonic and its period is exactly the sum of its delays: the models play the decoded f0
// by construction, not by a measured fudge.
#pragma once

namespace wg
{
/** a state value that went denormal-small or non-finite (or ran away) comes back as 0 */
inline float clean (float x) { const float a = std::abs (x); return (a > 1e-18f && a < 1e4f) ? x : 0.0f; }
inline float smoothCoef (float seconds, float sr) { return 1 - std::exp (-1.0f / (std::max (1e-4f, seconds) * sr)); }
inline float finiteOr (float x, float def) { return std::isfinite (x) ? x : def; }

/** a power-of-two ring, read with 4-point Lagrange interpolation. read (d) before write() in a loop gives a loop
    delay of exactly d samples (d >= 2). */
struct Delay
{
    std::vector<float> b; int mask = 0, w = 0;
    void prepare (int maxDelay) { int n = 16; while (n < maxDelay + 8) n <<= 1; b.assign ((size_t) n, 0.0f); mask = n - 1; w = 0; }
    void clear() { std::fill (b.begin(), b.end(), 0.0f); w = 0; }
    float maxDelay() const { return (float) (mask - 3); }
    void write (float x) { b[(size_t) w] = x; w = (w + 1) & mask; }
    float tap (int k) const { return b[(size_t) ((w - k) & mask)]; }   // written k samples ago (k >= 1)
    float read (float d) const
    {
        d = std::clamp (d, 2.0f, maxDelay());
        const int i = (int) d; const float f = d - (float) i;
        const float xm = tap (i - 1), x0 = tap (i), x1 = tap (i + 1), x2 = tap (i + 2);
        const float fp = f + 1, fm = f - 1, fm2 = f - 2;
        return -f * fm * fm2 * (1.0f / 6) * xm + fp * fm * fm2 * 0.5f * x0 - fp * f * fm2 * 0.5f * x1 + fp * f * fm * (1.0f / 6) * x2;
    }
};

/** linear-phase loss: (1 - b) * (a delay of M) + b * (a Gaussian of fixed width in seconds, so the same in Hz at any
    sample rate). Exactly M samples of delay at every frequency (the loop stays harmonic) and 1 - b <= |H| <= 1
    (passive); b sets how much the highs lose on each pass. */
struct LossFIR
{
    static constexpr int kMaxM = 16;
    float h[kMaxM + 1] {}; float x[2 * (2 * kMaxM + 1)] {}; int M = 1, L = 3, pos = 0; float centre = 0;
    void prepare (float sr, float sigmaSeconds)
    {
        const float s = std::max (0.35f, sigmaSeconds * sr);
        M = std::clamp ((int) std::ceil (2.5f * s), 1, kMaxM); L = 2 * M + 1;
        float sum = 0; for (int j = 0; j <= M; ++j) { h[j] = std::exp (-0.5f * (float) (j * j) / (s * s)); sum += j ? 2 * h[j] : h[j]; }
        for (int j = 0; j <= M; ++j) h[j] /= sum;
        clear();
    }
    void clear() { std::fill (std::begin (x), std::end (x), 0.0f); pos = 0; centre = 0; }
    float process (float in, float b)
    {
        x[pos] = in; x[pos + L] = in;
        const float* w = x + pos + 1;                 // w[0] the oldest .. w[L - 1] = in
        float g = h[0] * w[M]; for (int j = 1; j <= M; ++j) g += h[j] * (w[M - j] + w[M + j]);
        centre = w[M];
        pos = pos + 1 == L ? 0 : pos + 1;
        return centre + b * (g - centre);
    }
};

struct DCBlock
{
    float x1 = 0, y1 = 0, R = 0.999f;
    void prepare (float sr, float hz) { R = std::exp (-6.2831853f * hz / sr); x1 = y1 = 0; }
    float process (float x) { const float y = x - x1 + R * y1; x1 = x; y1 = clean (y); return y; }
};

struct OnePole
{
    float z = 0, a = 1;
    void set (float hz, float sr) { a = 1 - std::exp (-6.2831853f * std::min (hz, 0.49f * sr) / sr); }
    float process (float x) { z = clean (z + a * (x - z)); return z; }
};

/** the last guard on an engine's output: linear up to 2.5, then a soft knee that never passes 3.9 (an engine at
    0 dBFS with a high crest factor — a 25 Hz glottal pulse train — would otherwise reach the hard limit) */
inline float safety (float y)
{
    const float a = std::abs (y);
    if (a <= 2.5f) return y;
    const float o = 2.5f + 1.4f * std::tanh ((a - 2.5f) / 1.4f);
    return y < 0 ? -o : o;
}

/** how loud the decoded noise is against the frame (as HarmonicEngine reads it: the analysis gives per-bin power,
    about 31 dB under the frame's loudness for white noise), 0..1 */
inline float noiseShare (const Control& c, float loud)
{
    float mx = -200; for (int b = 0; b < kNoise; ++b) if (std::isfinite (c.noise[b])) mx = std::max (mx, c.noise[b]);
    return std::clamp (dbToGain (std::min (mx - loud + 31, 0.0f)), 0.0f, 1.0f);
}

/** the player's ear: measures the period an instrument really plays (upward zero crossings of a band-passed copy,
    interpolated, averaged over several periods) against the one asked for, and nudges the length (a log2 ratio,
    at most ~70 cents) as a string player's finger corrects the flattening that bow force causes. It only listens
    while the target is steady and the periods are whole (a bow change, a double slip or a glide is skipped). */
struct PitchServo
{
    SVF bp; float prev = 0, corr = 0, target = 100, hz = 0; double lastCross = 0, acc = 0; int64_t n = 0; int count = 0, need = 4; bool armed = false;
    void reset() { bp.reset(); prev = 0; acc = 0; count = 0; armed = false; n = 0; lastCross = 0; }
    void retune (float f0, float sr)
    {
        target = sr / f0; need = std::clamp ((int) (f0 * 0.05f), 6, 64);
        if (std::abs (f0 - hz) > 1e-3f * f0) { bp.set (f0, 1.5f, sr); hz = f0; }
    }
    void push (float x, bool steady)
    {
        const float y = bp.bp (x); ++n;
        if (prev < 0 && y >= 0)
        {
            const double t = (double) (n - 1) + (double) (prev / (prev - y));
            if (armed && steady)
            {
                const double per = t - lastCross;
                if (std::abs (per / target - 1) < 0.06) { acc += per; ++count; } else { acc = 0; count = 0; }
                if (count >= need) { corr = std::clamp (corr + 0.35f * (float) std::log2 (acc / count / target), -0.06f, 0.06f); acc = 0; count = 0; }
            }
            else { acc = 0; count = 0; }
            lastCross = t; armed = true;
        }
        prev = clean (y);
        bp.ic1 = clean (bp.ic1); bp.ic2 = clean (bp.ic2);
        if (! std::isfinite (corr)) corr = 0;
    }
};
} // namespace wg

// ===============================================================================================================
/** a Kelly–Lochbaum vocal tract (Kelly & Lochbaum 1962; Smith; Story; as in Thapen's Pink Trombone): 44 cylindrical
    sections from glottis to lips, pressure waves scattering at every change of area, a partly closed glottis
    (+0.75) and open lips (-0.85), the lips radiating (a differentiator). The tract runs at its own step rate,
    44 c / length, so its length is physical at any host rate; the output is resampled.

    Its shape comes from the decoded envelope by articulatory inversion: the formants F1..F4 are picked from the
    envelope (smoothed over a sixth of an octave, tilt-compensated), and the log-area function is a sum of the four
    cosines cos ((2n - 1) pi x / L) — the sensitivity functions of a uniform tube's formants (Mermelstein 1967; Story
    2005), so the n-th coefficient moves the n-th formant and (to first order) no other. Each hop runs three Newton
    steps: the tube's own formants (zeros of K22 of its chain matrix, found on a 40 Hz grid) against the targets,
    c_n += 2 ln (target / actual). The reflection coefficients glide to the new shape over ~20 ms.

    The source is a Rosenberg glottal flow pulse at f0 (exact: a phase accumulator), its open quotient from tense
    (loud) to lax (quiet, breathy); voicing mixes it with aspiration noise shaped by the decoded noise bands
    (pulsed by the flow) and, for unvoiced high noise, frication injected behind the lips. `character` is the
    speaker's size: the tract from 19.5 cm (0) to 12.5 cm (1) with the same shape, so every formant scales. */
struct TractEngine : Engine
{
    static constexpr int N = 44, NF = 4, NG = 128;
    static constexpr float kC = 350.0f, kLRef = 0.174f, kGlottis = 0.75f, kLips = -0.85f, kDamp = 0.999f;
    static constexpr float kGridLo = 100.0f, kGridStep = 40.0f;
    // waveguide
    float R[N] {}, Lw[N] {}, jR[N + 1] {}, jL[N + 1] {}, kk[N] {}, kT[N] {};
    // the shape: four sensitivity-function coefficients, and the grid for finding the tube's formants
    float cfit[NF] {}, basis[NF][N] {}, gcos[NG] {}, gsin[NG] {}, target[NF] {};
    // source and output
    double gph = 0; float f0 = 120, f0T = 120, oq = 0.6f, oqT = 0.6f, amp = 0, ampT = 0, asp = 0, aspT = 0, fric = 0, fricT = 0;
    // (1.3 integration) a slow leveller on the output: the tube's resonances add a gain that depends on its shape
    // (measured: +20 dB on a formant-rich envelope), more than the Synth's matcher should have to take back; this
    // keeps the raw output on the decoded loudness whatever vowel the tract makes
    float levPow = 0, lev = 1, levTgt = 0, levA = 1e-4f, levG = 0.05f; int levN = 0;
    float len = 0.174f, lenT = 0.174f, acc = 0, yPrev = 0, yCur = 0, radPrev = 0, fsT = 88500;
    SVF nsh[4], outLp; float nshG[4] { 0.5f, 0.5f, 0.5f, 0.5f }, nshGT[4] { 0.5f, 0.5f, 0.5f, 0.5f }; wg::DCBlock dc; Rand rnd;
    int stepCount = 0; float kSm = 0.01f, lastFsT = 0, nInt = 0, aInt = 0.02f;
    static constexpr float kOut = 5000.0f;   // (measured: the radiated level against the source's)

    void prepare (float s) override
    {
        levA = 1 - std::exp (-1.0f / (0.04f * s)); levG = 1 - std::exp (-64.0f / (0.03f * s)); levPow = 0; lev = 0.3f; levN = 0;
        Engine::prepare (s);
        const float fsRef = N * kC / kLRef;
        for (int j = 0; j < NG; ++j) { const float th = 6.2831853f * (kGridLo + kGridStep * (float) j) / fsRef; gcos[j] = std::cos (th); gsin[j] = std::sin (th); }
        for (int n = 0; n < NF; ++n) for (int i = 0; i < N; ++i) basis[n][i] = -std::cos ((float) M_PI * (float) (2 * n + 1) * ((float) i + 0.5f) / (float) N);
        reset();
        dc.prepare (s, 20);
        lastFsT = 0;
    }
    void reset()
    {
        std::fill (std::begin (R), std::end (R), 0.0f); std::fill (std::begin (Lw), std::end (Lw), 0.0f);
        std::fill (std::begin (jR), std::end (jR), 0.0f); std::fill (std::begin (jL), std::end (jL), 0.0f);
        std::fill (std::begin (kk), std::end (kk), 0.0f); std::fill (std::begin (kT), std::end (kT), 0.0f);
        std::fill (std::begin (cfit), std::end (cfit), 0.0f);
        for (auto& f : nsh) f.reset(); outLp.reset();
        gph = 0; acc = 0; yPrev = yCur = radPrev = 0; amp = asp = fric = 0; nInt = 0;
    }
    /** the formants of a tube of these areas (cm², glottis first, reference length), closed at the glottis and open at
        the lips: the zeros of K22 of its chain matrix (real for a lossless tube), ascending */
    int tubeFormants (const float* A, float* F, int maxF) const
    {
        float iA[N]; for (int i = 0; i < N; ++i) iA[i] = 1.0f / A[i];
        int n = 0; float dPrev = 1;
        for (int j = 0; j < NG && n < maxF; ++j)
        {
            const float c = gcos[j], s = gsin[j];
            float a = 1, b = 0, e = 0, d = 1;
            for (int i = 0; i < N; ++i)
            {
                const float na = a * c - b * s * A[i], nb = a * s * iA[i] + b * c, ne = e * c + d * s * A[i], nd = d * c - e * s * iA[i];
                a = na; b = nb; e = ne; d = nd;
            }
            if (j > 0 && ((d < 0) != (dPrev < 0))) { const float t = dPrev / (dPrev - d); F[n++] = kGridLo + kGridStep * ((float) (j - 1) + t); }
            dPrev = d;
        }
        return n;
    }
    void areas (float* A) const
    {
        for (int i = 0; i < N; ++i)
        {
            float la = std::log (3.0f); for (int n = 0; n < NF; ++n) la += cfit[n] * basis[n][i];
            A[i] = std::exp (std::clamp (la, std::log (0.25f), std::log (12.0f)));
        }
    }
    /** F1..F4 from the decoded envelope (0 = none found): peaks of the envelope smoothed over ~a sixth of an octave and
        tilted up 6 dB / octave (the glottal source's slope taken off, as a formant tracker's pre-emphasis does) */
    void findFormants (const Control& c, float* F) const
    {
        constexpr int G = 96;
        float e[G], s[G];
        const float lo = 150.0f, hi = std::min (5500.0f, sr * 0.45f), st = std::log2 (hi / lo) / (G - 1);
        for (int g = 0; g < G; ++g) { const float hz = lo * std::exp2 (st * (float) g); e[g] = wg::finiteOr (envAt (c, hz, sr), -100.0f) + 6 * std::log2 (hz / 500.0f); }
        const float sg = 0.12f / st; const int K = std::max (1, (int) std::ceil (2.5f * sg));
        for (int g = 0; g < G; ++g)
        {
            float a = 0, w = 0;
            for (int j = -K; j <= K; ++j) { const float q = std::exp (-0.5f * (float) (j * j) / (sg * sg)); a += q * e[std::clamp (g + j, 0, G - 1)]; w += q; }
            s[g] = a / w;
        }
        for (int n = 0; n < NF; ++n) F[n] = 0;
        static const float rLo[NF] = { 200, 550, 1400, 2500 }, rHi[NF] = { 1100, 3000, 3900, 5200 }, gap[NF] = { 1.0f, 1.25f, 1.15f, 1.1f };
        const int W = std::max (2, (int) (0.4f / st));
        int slot = 0; float prev = 0;
        for (int g = 1; g < G - 1 && slot < NF; ++g)
        {
            if (! (s[g] > s[g - 1] && s[g] >= s[g + 1])) continue;
            float mn = s[g]; for (int j = std::max (0, g - W); j <= std::min (G - 1, g + W); ++j) mn = std::min (mn, s[j]);
            if (s[g] - mn < 1.5f) continue;
            const float a = s[g - 1], b = s[g], q = s[g + 1], den = a - 2 * b + q;
            const float off = std::abs (den) > 1e-9f ? std::clamp (0.5f * (a - q) / den, -0.5f, 0.5f) : 0.0f;
            const float hz = lo * std::exp2 (st * ((float) g + off));
            while (slot < NF)
            {
                if (hz < rLo[slot] || hz < prev * gap[slot]) break;            // too low for this slot: the next peak
                if (hz > rHi[slot]) { ++slot; continue; }                     // this slot has none: try the next one
                F[slot++] = hz; prev = hz; break;
            }
        }
    }
    void setControl (const Control& c, float character) override
    {
        const float loud = std::clamp (wg::finiteOr (c.loud, -80.0f), -100.0f, 6.0f), gate = std::clamp (wg::finiteOr (c.gate, 1.0f), 0.0f, 1.0f);
        f0T = std::clamp (wg::finiteOr (c.f0, f0T), 25.0f, 4000.0f);
        const float voiced = std::clamp (wg::finiteOr (c.voicing, 0.0f) * 1.3f - 0.2f, 0.0f, 1.0f);
        const float breathy = std::clamp (wg::finiteOr (c.flatness, 0.1f) * 3, 0.0f, 1.0f);
        const float tense = std::clamp ((loud + 50) / 40, 0.0f, 1.0f) * (1 - 0.6f * breathy);
        oqT = 0.8f - 0.4f * tense;
        lenT = 0.195f - 0.07f * std::clamp (wg::finiteOr (character, 0.3f), 0.0f, 1.0f);
        // level: the radiated pulse grows with f0 (the lips differentiate a pulse that gets shorter); taken back here
        const float level = dbToGain (loud) * gate * std::pow (150.0f / f0T, 0.85f);
        ampT = level * voiced;
        // noise: aspiration at the glottis (whisper when unvoiced, a little breath always), frication near the lips
        float band[4] {}; float tot = 0;
        for (int b = 0; b < kNoise; ++b)
        {
            const float hz = std::sqrt (noiseBandEdge (b) * noiseBandEdge (b + 1)), p = dbToGain (wg::finiteOr (c.noise[b], -100.0f) - loud) ;
            band[hz < 400 ? 0 : hz < 1500 ? 1 : hz < 4500 ? 2 : 3] += p * p; tot += p * p;
        }
        for (int k = 0; k < 4; ++k) nshGT[k] = tot > 1e-20f ? std::sqrt (band[k] / tot) : 0.5f;
        const float share = wg::noiseShare (c, loud);
        const float whisper = (1 - voiced) * (0.4f + 0.6f * share);
        aspT = dbToGain (loud) * gate * (0.55f * whisper + voiced * (0.04f + 0.12f * breathy));
        levTgt = loud > -70 ? dbToGain (loud) * gate : 0.0f;
        fricT = dbToGain (loud) * gate * (1 - voiced) * share * nshGT[3] * 0.025f;
        // articulatory inversion: three Newton steps of the four sensitivity coefficients towards the decoded formants
        findFormants (c, target);
        float A[N], Fa[NF + 2];
        for (int it = 0; it < 3; ++it)
        {
            areas (A);
            const int na = tubeFormants (A, Fa, NF);
            for (int n = 0; n < NF; ++n)
            {
                if (target[n] > 0 && n < na && Fa[n] > 0) cfit[n] += 0.8f * 2 * std::log (target[n] / Fa[n]);
                else if (target[n] <= 0) cfit[n] *= 0.97f;             // nothing to fit: back towards the neutral tube
                cfit[n] = std::clamp (wg::finiteOr (cfit[n], 0.0f), -2.2f, 2.2f);
            }
        }
        areas (A);
        kT[0] = 0; for (int i = 1; i < N; ++i) kT[i] = (A[i - 1] - A[i]) / (A[i - 1] + A[i]);
    }
    static float rosenberg (float t, float oq)
    {
        const float tp = 0.62f * oq;
        if (t < tp) return 0.5f - 0.5f * std::cos ((float) M_PI * t / tp);
        if (t < oq) return std::cos (0.5f * (float) M_PI * (t - tp) / (oq - tp));
        return 0.0f;
    }
    void step()
    {
        gph += f0 / fsT; if (gph >= 1) gph -= std::floor (gph);
        const float flow = rosenberg ((float) gph, oq);
        const float wn = rnd.bi();
        float bands[4], sh = 0;
        for (int b = 0; b < 4; ++b) { bands[b] = nsh[b].bp (wn) * 1.1f; sh += nshG[b] * bands[b]; }   // (unity-peak band-passes)
        // (the aspiration is integrated before it goes in: the lips differentiate, so what radiates wears the decoded
        // noise bands' shape, times the tract's formants)
        nInt += (sh - nInt) * aInt;
        const float src = amp * flow + asp * nInt * (0.3f + 0.7f * flow);
        jR[0] = kGlottis * Lw[0] + src;
        jL[N] = kLips * R[N - 1];
        for (int i = 1; i < N; ++i) { const float w = kk[i] * (R[i - 1] - Lw[i]); jR[i] = R[i - 1] + w; jL[i] = Lw[i] + w; }
        const float lip = (1 + kLips) * R[N - 1];
        for (int i = 0; i < N; ++i) { R[i] = wg::clean (jR[i] * kDamp); Lw[i] = wg::clean (jL[i + 1] * kDamp); }
        R[N - 6] += fric * (0.4f * bands[2] + bands[3]);                // frication, about 2.4 cm behind the lips
        // the lips radiate the derivative of the flow; then a guard low-pass for the host rate
        const float rad = (lip - 0.97f * radPrev) * (fsT * (1.0f / 88500)); radPrev = lip;   // (the same level at any length)
        yPrev = yCur; yCur = wg::clean (outLp.lp (rad));
        if (++stepCount >= 8)
        {
            stepCount = 0;
            for (int i = 1; i < N; ++i) kk[i] += (kT[i] - kk[i]) * kSm;
        }
    }
    void render (float* L, float* Rt, int n) override
    {
        const float sm = wg::smoothCoef (0.015f, sr), smLen = wg::smoothCoef (0.05f, sr);
        for (int i = 0; i < n; ++i)
        {
            f0 += (f0T - f0) * sm; amp += (ampT - amp) * sm; asp += (aspT - asp) * sm; fric += (fricT - fric) * sm; oq += (oqT - oq) * sm;
            for (int b = 0; b < 4; ++b) nshG[b] += (nshGT[b] - nshG[b]) * sm;
            len += (lenT - len) * smLen;
            fsT = (float) N * kC / len;
            if (std::abs (fsT - lastFsT) > 0.002f * fsT)
            {   // the step rate moved (a new length): the filters that run at it follow
                lastFsT = fsT;
                static const float bc[4] = { 250, 900, 2600, 7000 };
                for (int b = 0; b < 4; ++b) nsh[b].set (bc[b], 0.9f, fsT);
                outLp.set (0.42f * sr, 0.6f, fsT);
                kSm = 1 - std::exp (-8.0f / (0.02f * fsT));
                aInt = 1 - std::exp (-6.2831853f * 250.0f / fsT);
            }
            acc += fsT / sr;
            while (acc >= 1) { acc -= 1; step(); }
            float y = yPrev + (yCur - yPrev) * acc;
            y = dc.process (y) * kOut;
            if (! std::isfinite (y)) { reset(); y = 0; }
            {   // the leveller: power over ~40 ms; every 64 samples the gain glides (~30 ms) toward target / measured,
                // within x1/16..x4 of the model's own level (from x0.3 at the start); held while the target is near silence
                levPow += (y * y - levPow) * levA;
                if (++levN >= 64)
                {
                    levN = 0;
                    if (levTgt > 0 && levPow > 1e-14f) { const float want = std::clamp (levTgt / std::sqrt (levPow), 0.0625f, 4.0f); lev += (want - lev) * levG; }
                    if (! std::isfinite (lev)) lev = 1;
                }
                y *= lev;
            }
            y = wg::safety (y);
            L[i] += y; Rt[i] += y;
        }
        outLp.ic1 = wg::clean (outLp.ic1); outLp.ic2 = wg::clean (outLp.ic2);
    }
};

// ===============================================================================================================
/** a single-reed instrument (clarinet): one bore waveguide (Smith 1986; Cook's STK Clarinet). The mouthpiece
    pressure meets the wave coming back from the bell; their difference opens or closes the reed, a reflection
    table (offset + slope * difference, clipped: closed at 1). The bell reflects the wave inverted through the
    linear-phase loss, so the bore's resonances are exactly the odd harmonics and its period is twice the loop:
    the bore is 1/2 (sr / f0) - M samples. The bell radiates the highs (a shelf on the arriving wave).
    Breath pressure is set as a fraction of the reed's closing pressure (1 - offset) / |slope| (the clarinet speaks
    from about half of it and chokes shut at it), so every reed plays: quiet or unvoiced frames blow just over the
    threshold (a soft, nearly sinusoidal tone, breathier), loud voiced ones toward the beating, square regime; onsets
    tongue an accent; noisiness = turbulence in the breath. `character` = the reed: soft and dark (0) to stiff and
    bright (1). */
struct ReedEngine : Engine
{
    wg::Delay bore; wg::LossFIR loss; wg::DCBlock dc; wg::OnePole bell, breathLp; Rand rnd;
    float f0 = 220, f0T = 220, pm = 0, pmT = 0, accent = 0, nz = 0, nzT = 0, slope = -0.3f, slopeT = -0.3f;   // pm: of the closing pressure
    float bright = 0.4f, brightT = 0.4f, gain = 0, gainT = 0, maxF0 = 3000, accentK = 0.999f, accentT = 0;
    static constexpr float kBell = 0.95f, kOffset = 0.7f;
    void prepare (float s) override
    {
        Engine::prepare (s);
        loss.prepare (s, 25e-6f);
        bore.prepare ((int) (0.5f * s / 25.0f) + loss.M + 16);
        dc.prepare (s, 15); bell.set (1500, s); breathLp.set (6000, s);
        maxF0 = std::min (4000.0f, s / (2.0f * ((float) loss.M + 2.5f)));
        accentK = std::exp (-1.0f / (0.05f * s));
        reset();
    }
    void reset() { bore.clear(); loss.clear(); dc.x1 = dc.y1 = 0; bell.z = 0; breathLp.z = 0; accent = accentT = 0; pm = 0; }
    void setControl (const Control& c, float character) override
    {
        const float loud = std::clamp (wg::finiteOr (c.loud, -80.0f), -100.0f, 6.0f), gate = std::clamp (wg::finiteOr (c.gate, 1.0f), 0.0f, 1.0f);
        const float ch = std::clamp (wg::finiteOr (character, 0.3f), 0.0f, 1.0f);
        f0T = std::clamp (wg::finiteOr (c.f0, f0T), 25.0f, maxF0);
        const float voiced = std::clamp (wg::finiteOr (c.voicing, 0.0f) * 1.4f - 0.2f, 0.0f, 1.0f);
        const float ln = std::clamp ((loud + 60) / 54, 0.0f, 1.0f);
        // breath pressure, as a fraction of the reed's closing pressure: just over the threshold (~0.55) when quiet or
        // unvoiced, toward the beating regime when loud and voiced; silence lets the bore ring out
        pmT = (loud > -75 && gate > 0.001f) ? (0.62f + 0.08f * voiced + 0.22f * ln * (0.5f + 0.5f * voiced)) * (0.85f + 0.15f * gate) : 0.0f;
        if (c.onset) accentT = 0.1f;                 // a tongued accent (3 ms up, 50 ms down)
        nzT = 0.03f + 0.3f * std::clamp (wg::finiteOr (c.flatness, 0.1f) * 2.5f, 0.0f, 1.0f) + 0.15f * (1 - voiced);
        slopeT = -0.42f + 0.2f * ch;                 // a stiffer reed opens less with the pressure difference
        brightT = 0.55f - 0.4f * ch;                 // and less is lost on each pass: brighter
        gainT = dbToGain (loud + 10) * gate;
    }
    void render (float* L, float* R, int n) override
    {
        const float sm = wg::smoothCoef (0.015f, sr), smP = wg::smoothCoef (0.008f, sr), smAcc = wg::smoothCoef (0.003f, sr);
        for (int i = 0; i < n; ++i)
        {
            f0 += (f0T - f0) * sm; pm += (pmT - pm) * smP; nz += (nzT - nz) * sm; slope += (slopeT - slope) * sm;
            bright += (brightT - bright) * sm; gain += (gainT - gain) * sm; accentT *= accentK; accent += (accentT - accent) * smAcc;
            const float Db = 0.5f * sr / f0 - (float) loss.M;
            const float b = bore.read (Db);
            const float r = -kBell * loss.process (b, bright);                   // the bell's reflection
            const float pc = (1 - kOffset) / std::max (0.05f, -slope);              // the closing pressure
            const float p = pc * std::min (0.97f, pm + accent) * (1 + nz * breathLp.process (rnd.bi()) * 1.7f);   // mouthpiece
            const float pd = r - p;
            const float rho = std::clamp (kOffset + slope * pd, -1.0f, 1.0f);    // the reed: 1 closed, less open
            bore.write (wg::clean (p + pd * rho));
            float y = b - 0.88f * bell.process (b);                              // the bell radiates the highs
            y = dc.process (y) * gain * 1.6f;
            if (! std::isfinite (y)) { reset(); y = 0; }
            y = wg::safety (y);
            L[i] += y; R[i] += y;
        }
    }
};

// ===============================================================================================================
/** an air-jet flute (Cook's STK Flute after Fletcher's jet-drive model): the breath's jet crosses the embouchure (a
    delay), is deflected by the bore's acoustic flow there and split by the labium (a tanh, biased for the even
    harmonics), and drives an open-open bore whose far end reflects inverted through the linear-phase loss (so its
    resonances are exactly k f0: the bore is sr / f0 - M samples). The jet is in phase with the fundamental when its
    travel time is half a period; a faster jet (a shorter delay) moves the drive toward the octave: overblowing.
    Breath = the loudness (unvoiced frames: an airy, under-blown tone); noisiness = turbulence on the jet and breath
    heard at the lips; `character` = the player's air: at 0 a soft round tone, up to ~0.55 brighter and more
    driven, from there the jet shortens with the breath and the flute overblows into its octave when blown hard. */
struct FluteEngine : Engine
{
    wg::Delay bore, jet; wg::LossFIR loss; wg::DCBlock dc; wg::OnePole rad, turbLp; Rand rnd; SVF airBp;
    float f0 = 440, f0T = 440, A = 0, AT = 0, ratio = 0.5f, ratioT = 0.5f, nz = 0, nzT = 0, bright = 0.3f, brightT = 0.3f;
    float gain = 0, gainT = 0, air = 0, airT = 0, accent = 0, accentT = 0, accentK = 0.999f, maxF0 = 3000, airHz = 3000; bool over = false;
    static constexpr float kEnd = 0.97f, kEmb = 0.72f, kJet = 1.6f, kBias = 0.3f;
    void prepare (float s) override
    {
        Engine::prepare (s);
        loss.prepare (s, 25e-6f);
        bore.prepare ((int) (s / 25.0f) + loss.M + 16); jet.prepare ((int) (s / 25.0f) + 16);
        dc.prepare (s, 15); rad.set (900, s); turbLp.set (5000, s); airBp.set (3000, 0.8f, s);
        maxF0 = std::min (4000.0f, s / ((float) loss.M + 3.0f));
        accentK = std::exp (-1.0f / (0.04f * s));
        reset();
    }
    void reset() { bore.clear(); jet.clear(); loss.clear(); dc.x1 = dc.y1 = 0; rad.z = turbLp.z = 0; airBp.reset(); A = 0; accent = accentT = 0; over = false; ratio = ratioT = 0.5f; }
    void setControl (const Control& c, float character) override
    {
        const float loud = std::clamp (wg::finiteOr (c.loud, -80.0f), -100.0f, 6.0f), gate = std::clamp (wg::finiteOr (c.gate, 1.0f), 0.0f, 1.0f);
        const float ch = std::clamp (wg::finiteOr (character, 0.3f), 0.0f, 1.0f);
        f0T = std::clamp (wg::finiteOr (c.f0, f0T), 25.0f, maxF0);
        const float voiced = std::clamp (wg::finiteOr (c.voicing, 0.0f) * 1.4f - 0.2f, 0.0f, 1.0f);
        const float ln = std::clamp ((loud + 60) / 54, 0.0f, 1.0f);
        const float flat = std::clamp (wg::finiteOr (c.flatness, 0.1f) * 2.5f, 0.0f, 1.0f);
        // the jet's drive: speaks from ~0.27; unvoiced frames just over it (airy), loud voiced ones fuller
        AT = (loud > -75 && gate > 0.001f) ? (0.27f + 0.12f * voiced + 0.45f * ln * (0.3f + 0.7f * voiced) + 0.1f * std::min (ch, 0.55f)) * (0.85f + 0.15f * gate) : 0.0f;
        if (c.onset) accentT = 0.25f * AT;          // a tongued accent (3 ms up, 40 ms down)
        // overblowing: past 0.55 a hard enough breath shortens the jet to a quarter period and the flute jumps to its
        // octave (a register switch with hysteresis: in between the jet drives no resonance cleanly, so it only passes
        // through, a crack of ~25 ms, as a flute's does)
        const float thr = 1.0f - 0.55f * std::clamp ((ch - 0.55f) / 0.45f, 0.0f, 1.0f);
        if (ch <= 0.55f) over = false;
        else if (! over && ln > thr + 0.04f && voiced > 0.3f) over = true;
        else if (over && (ln < thr - 0.04f || voiced < 0.2f)) over = false;
        ratioT = over ? 0.25f : 0.5f;
        nzT = 0.02f + 0.25f * flat + 0.2f * (1 - voiced);
        brightT = 0.5f - 0.35f * std::min (1.0f, ch / 0.55f);
        gainT = dbToGain (loud + 3) * gate;
        airT = dbToGain (loud - 4) * gate * (0.06f + 0.5f * flat * (0.3f + 0.7f * wg::noiseShare (c, loud)) + 0.3f * (1 - voiced));
        airHz = std::clamp (wg::finiteOr (c.centroid, 2000.0f), 800.0f, std::min (9000.0f, sr * 0.4f));
    }
    void render (float* L, float* R, int n) override
    {
        const float sm = wg::smoothCoef (0.015f, sr), smA = wg::smoothCoef (0.01f, sr), smR = wg::smoothCoef (0.008f, sr), smAcc = wg::smoothCoef (0.003f, sr);
        airBp.set (airHz, 0.8f, sr);
        for (int i = 0; i < n; ++i)
        {
            f0 += (f0T - f0) * sm; A += (AT - A) * smA; ratio += (ratioT - ratio) * smR; nz += (nzT - nz) * sm;
            bright += (brightT - bright) * sm; gain += (gainT - gain) * sm; air += (airT - air) * sm; accentT *= accentK; accent += (accentT - accent) * smAcc;
            const float P = sr / f0;
            const float b = bore.read (P - (float) loss.M);
            const float a = -kEnd * loss.process (b, bright);                    // the far (open) end's reflection
            const float jd = jet.read (ratio * P);                               // the jet arriving at the labium
            const float drive = A + accent;
            const float jo = drive * (std::tanh (kJet * jd + kBias) - std::tanh (kBias));
            const float wn = rnd.bi();
            jet.write (wg::clean (a + drive * nz * turbLp.process (wn) * 2));   // the bore's flow deflects the jet (+ turbulence)
            bore.write (wg::clean (-kEmb * a + jo));
            float y = b - 0.75f * rad.process (b);                               // radiation: the highs leave the pipe
            y = dc.process (y) * gain * 0.38f / std::max (0.2f, drive) + air * airBp.bp (wn) * 0.8f;   // (the level is the loudness, not the drive)
            if (! std::isfinite (y)) { reset(); y = 0; }
            y = wg::safety (y);
            L[i] += y; R[i] += y;
        }
    }
};

// ===============================================================================================================
/** a bowed string (McIntyre, Schumacher & Woodhouse 1983; Smith; Woodhouse & Galluzzo 2004): two waveguides, nut to
    bow and bow to bridge, the bridge reflecting through the linear-phase loss, the nut rigid. At the bow the string's
    velocity meets a hyperbolic friction curve, mu = mu_d + (mu_s - mu_d) v0 / (v0 + |slip|) (after Smith &
    Woodhouse's rosin measurements), solved exactly against the string's load line each sample (a quadratic), with
    MSW's stick / slip hysteresis: a sticking string stays stuck while the static limit holds, a slipping one keeps
    slipping while a sliding solution exists. Helmholtz motion's period is the whole loop, so the two delays plus the
    loss's M are sr / f0 — but stick-slip hysteresis with a rounded corner plays flat as the force rises (the
    "flattening effect", up to ~15 cents at 880 Hz), so a slow servo (wg::PitchServo) corrects the string length as a
    player's finger does. The bridge force drives a body of eight modes (violin A0, CBR, B1-, B1+, ... the bridge
    hill), scaled slowly toward a viola's or cello's for low notes, rolled off above ~7 kHz.
    The player: bow velocity = the loudness (timbre; the level follows the loudness itself); bow force = a place in
    Schelleng's triangle, from a floor that keeps Helmholtz motion (higher for low notes) toward the maximum, by
    character, noisiness and flux; every stroke starts with a bite (Guettler: weight first, then draw); onsets
    re-articulate the stroke with a lighter bite and change the bow only once the stroke has run a while (its
    velocity glides through zero and reverses), as a player slurs rather than turning the bow on every note;
    noisiness = rosin noise on the force; the latent moves the contact point a little.
    `character` = sul tasto, light (0) to sul ponticello, pressed (1). */
struct BowedEngine2 : Engine
{
    static constexpr int NB = 8;
    static constexpr float kMuS = 0.8f, kMuD = 0.3f, kV0 = 0.08f, kZ = 1.0f, kNut = 0.995f, kBridge = 0.97f;
    wg::Delay neck, bridge; wg::LossFIR loss; wg::DCBlock dc; wg::OnePole rosinLp, directLp; wg::PitchServo ear; SVF outLp; Rand rnd;
    SVF body[NB]; float bodyHz[NB] { 275, 405, 460, 540, 700, 1000, 2500, 3600 }, bodyQ[NB] { 14, 18, 16, 16, 12, 5, 2.2f, 3 },
                        bodyG[NB] { 1.0f, 0.3f, 0.9f, 0.85f, 0.4f, 0.5f, 0.9f, 0.45f };
    float f0 = 220, f0T = 220, vb = 0, vbT = 0, phi = 0.2f, phiT = 0.2f, beta = 0.12f, betaT = 0.12f, bright = 0.3f, brightT = 0.3f;
    float gain = 0, gainT = 0, nz = 0, nzT = 0, accent = 0, accentK = 0.999f, dir = 1, dirT = 1, maxF0 = 2000;
    float bodyScale = 1, bodyScaleT = 1, f0Slow = 220; int bodyCount = 0;
    bool stick = true, change = false; float reBite = 0; float slipSign = 1, stroke = 0;   // stroke: how much bow is used (seconds at a moderate speed)
    void prepare (float s) override
    {
        Engine::prepare (s);
        loss.prepare (s, 25e-6f);
        neck.prepare ((int) (s / 25.0f) + 16); bridge.prepare ((int) (s / 25.0f) + 16);
        dc.prepare (s, 20); rosinLp.set (2500, s); directLp.set (2500, s); outLp.set (std::min (7000.0f, 0.4f * s), 0.6f, s);
        maxF0 = std::min (3000.0f, s / ((float) loss.M + 9.0f));
        setBody (1.0f);
        reset();
    }
    void reset() { neck.clear(); bridge.clear(); loss.clear(); dc.x1 = dc.y1 = 0; rosinLp.z = directLp.z = 0; outLp.reset(); for (auto& b : body) b.reset(); stick = true; slipSign = 1; accent = reBite = 0; ear.reset(); ear.corr = 0; stroke = 0; change = false; }
    void setBody (float scale) { for (int k = 0; k < NB; ++k) body[k].set (bodyHz[k] * scale, bodyQ[k], sr); bodyScale = scale; }
    void setControl (const Control& c, float character) override
    {
        const float loud = std::clamp (wg::finiteOr (c.loud, -80.0f), -100.0f, 6.0f), gate = std::clamp (wg::finiteOr (c.gate, 1.0f), 0.0f, 1.0f);
        const float ch = std::clamp (wg::finiteOr (character, 0.3f), 0.0f, 1.0f);
        f0T = std::clamp (wg::finiteOr (c.f0, f0T), 25.0f, maxF0);
        const float ln = std::clamp ((loud + 60) / 54, 0.0f, 1.0f);
        const float flat = std::clamp (wg::finiteOr (c.flatness, 0.1f) * 2.5f, 0.0f, 1.0f);
        // the bow: speed with the loudness (a faster bow, a brighter, fuller tone); stopped in silence
        vbT = (loud > -75 && gate > 0.001f) ? (0.08f + 0.22f * ln) * std::sqrt (gate) : 0.0f;
        betaT = std::clamp (0.16f - 0.1f * ch + 0.015f * std::tanh (wg::finiteOr (c.z[2], 0.0f)), 0.04f, 0.2f);
        // force: a place in Schelleng's triangle, from a floor that keeps Helmholtz motion (higher for low notes: their
        // ripples have longer to break the sticking) toward the maximum, by character, noisiness and flux
        const float floorPhi = std::clamp (0.32f - 0.1f * std::log2 (std::max (f0T, 25.0f) / 110.0f), 0.12f, 0.5f);
        phiT = std::clamp (floorPhi + (0.8f - floorPhi) * (0.05f + 0.5f * ch + 0.15f * flat + 0.06f * std::clamp (wg::finiteOr (c.flux, 0.0f) / 4, 0.0f, 1.0f)), 0.05f, 0.8f);
        nzT = 0.02f + 0.25f * flat;
        brightT = 0.55f - 0.4f * ch;
        // an onset re-articulates the stroke with a bite; the bow changes direction there only once the stroke has run
        // a while (as a player slurs or re-takes rather than turning the bow on every note), and anyway at its end
        if (c.onset && vb > 0.02f) { reBite = 1; if (stroke > 1.2f) change = true; }
        gainT = dbToGain (loud + 17.5f) * gate;
        bodyScaleT = std::clamp (std::pow (std::min (f0Slow, 196.0f) / 196.0f, 0.6f), 0.5f, 1.0f);
    }
    /** the larger root u > 0 where the load line meets the friction curve on the slipping branch (dvp: the bow's velocity
        over the string's free velocity, along the slip direction); -1 if there is none */
    static float slipRoot (float dvp, float F)
    {
        const float A = 2 * kZ, B = 2 * kZ * (kV0 - dvp) + F * kMuD, C = kV0 * (F * kMuS - 2 * kZ * dvp);
        const float disc = B * B - 4 * A * C;
        if (disc < 0) return -1;
        const float u = (-B + std::sqrt (disc)) / (2 * A);
        return u > 0 ? u : -1;
    }
    /** the friction force at the bow, given dv = bow velocity - the string's velocity without it */
    float friction (float dv, float F)
    {
        const float fs = 2 * kZ * dv, fMax = kMuS * F;          // the force that holds the string to the bow
        if (stick && std::abs (fs) <= fMax) return fs;
        float s = stick ? (dv >= 0 ? 1.0f : -1.0f) : slipSign;
        float u = slipRoot (s * dv, F);
        if (u < 0)
        {
            if (std::abs (fs) <= fMax) { stick = true; return fs; }
            s = -s; u = slipRoot (s * dv, F);
            if (u < 0) { stick = true; return std::clamp (fs, -fMax, fMax); }
        }
        stick = false; slipSign = s;
        return 2 * kZ * (dv - s * u);
    }
    void render (float* L, float* R, int n) override
    {
        const float sm = wg::smoothCoef (0.02f, sr), smV = wg::smoothCoef (0.012f, sr), smD = wg::smoothCoef (0.012f, sr);
        // the body follows the register slowly (a viola's, a cello's for low notes); retuned once in a while
        f0Slow += (f0 - f0Slow) * std::min (1.0f, (float) n / (2.0f * sr));
        bodyScale += (bodyScaleT - bodyScale) * std::min (1.0f, (float) n / (1.0f * sr));
        if (++bodyCount >= 8 || n > 256) { bodyCount = 0; const float s0 = bodyScale; for (int k = 0; k < NB; ++k) body[k].set (bodyHz[k] * s0, bodyQ[k], sr); }
        ear.retune (f0T, sr);
        stroke += (float) n / sr * vb / 0.2f;
        if (stroke > 4.0f) change = true;
        if (change) { change = false; stroke = 0; dirT = -dirT; accent = 1; }
        accentK = std::exp (-1.0f / (std::max (0.06f, 8.0f / f0) * sr));   // (the bite lasts at least 8 periods)
        for (int i = 0; i < n; ++i)
        {
            f0 += (f0T - f0) * sm; vb += (vbT - vb) * smV; phi += (phiT - phi) * sm; beta += (betaT - beta) * sm;
            bright += (brightT - bright) * sm; gain += (gainT - gain) * sm; nz += (nzT - nz) * sm; dir += (dirT - dir) * smD; accent *= accentK; reBite *= accentK;
            const float P = sr / f0 * std::exp2 (-ear.corr), M = (float) loss.M;      // (the player's finger: see PitchServo)
            const float Db = std::clamp (beta * P - M, 2.0f, P - M - 2.0f), Dn = P - M - Db;
            const float b = (Db + M) / P;                                           // where the bow really is (high notes: further out)
            const float vBow = vb * dir;
            // bow force: a fraction of Schelleng's maximum for this speed and place, plus rosin noise; every stroke starts
            // with a bite (the weight on, 0.85 of the maximum, relaxing over ~60 ms): it is what lands the attack in
            // Helmholtz motion within a few periods instead of a multiple-slip motion that a light string keeps
            if (vbT > 0.02f && vb < 0.3f * vbT) accent = 1;
            // (the force comes from the bow speed asked for, not the speed reached: a player puts the weight on first
            // and then draws, which is what lands the attack in Helmholtz motion (Guettler); a force that grew with the
            // bow's own acceleration left it in multiple slipping for the rest of the note)
            const float Fmax = 2 * kZ * std::max (vbT, 0.6f * vb) / (b * (kMuS - kMuD));
            const float F = std::max (0.0f, Fmax * std::max (phi + (0.85f - phi) * accent, phi + (0.6f - phi) * reBite) * (1 + nz * rosinLp.process (rnd.bi()) * 3));
            const float vinN = -kNut * neck.read (Dn);                              // from the nut, reflected
            const float arr = bridge.read (Db);                                     // arriving at the bridge
            const float vinB = -kBridge * loss.process (arr, bright);               // from the bridge, reflected
            const float vh = vinN + vinB;
            const float f = friction (vBow - vh, F);
            const float half = f / (2 * kZ);
            bridge.write (wg::clean (vinN + half));
            neck.write (wg::clean (vinB + half));
            // the bridge force (~ the arriving wave), normalised by the Helmholtz amplitude (v / beta), into the body
            const float x = arr * b / std::max (0.03f, std::abs (vb));
            ear.push (x, std::abs (f0 - f0T) < 1e-3f * f0T && std::abs (dir) > 0.97f && vb > 0.03f);
            // (the direct path rounded and the whole rolled off above ~7 kHz, as a violin radiates: the Helmholtz
            // corner passed raw is a step every period, which reads as a click train)
            float y = 0.25f * directLp.process (x); for (int k = 0; k < NB; ++k) y += bodyG[k] * body[k].bp (x) / bodyQ[k];
            y = outLp.lp (dc.process (y)) * gain;
            if (! std::isfinite (y)) { reset(); y = 0; }
            y = wg::safety (y);
            L[i] += y; R[i] += y;
        }
        for (auto& bq : body) { bq.ic1 = wg::clean (bq.ic1); bq.ic2 = wg::clean (bq.ic2); }
        outLp.ic1 = wg::clean (outLp.ic1); outLp.ic2 = wg::clean (outLp.ic2);
    }
};
