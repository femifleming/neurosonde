// Neurosonde — microsound engines, after Curtis Roads, "Microsound" (MIT Press 2001):
//   fof       formant particles: FOF grains (Rodet) and Vosim pulse trains (Kaegi & Tempelaars), book pp.163-168
//   wavesets  Trevor Wishart's waveset distortions, applied to the live input, book pp.205-209 and pp.317-318
//
// This header has no #includes and no namespace: it is included inside namespace ns::dsp in Synths.h, after every
// engine and helper (just before enum class Mode), and uses only what is defined there (Engine, Control, Corpus, Rand,
// SineTable, envAt, hzToMel, dbToGain, kTwoPi, kMel / kHarm / kNoise / kZ) and the standard headers Synths.h already
// pulls in. Synth::prepare must hand WavesetEngine the corpus, as it does for grains / mosaic / tape. Everything is allocated in prepare(); setControl() and render() do
// bounded work with no allocation, locks or I/O. prepare() again (Synth's reset after a non-finite sample) allocates
// nothing when the rate is unchanged.
#pragma once

// ===============================================================================================================
/** FOF / Vosim formant particles (Roads pp.163-168).

    Formants, each hop: the decoded mel envelope on a log grid (100 Hz .. 7.5 kHz), its power averaged over one harmonic
    spacing when voiced and f0 <= 500 Hz (the mel bands resolve single harmonics there; that ripple is not a formant)
    and over 1/11 octave always; its 3-5 strongest peaks (>= 2 dB prominent, >= 1/4 octave apart, within 30 dB; neutral
    vowel positions fill up to three) give
      p1  the centre frequency (parabolic between grid points)
      p2  the -6 dB bandwidth: the peak's measured -6 dB width less what the analysis and the smoothing add
          (w^1.25 = B^1.25 + X^1.25, X = max(2.3 mel bands, one harmonic spacing): fitted on 148 known formants)
      p3  the peak level: the envelope there; a grain's amplitude is scaled by alpha (and the attack's loss) so the
          spectral peak, not the grain, has that level
      p4  the skirt: the attack time tex, 4 ms for smooth tonal sound .. 0.25 ms for noisy, busy or struck sound (flatness,
          flux, onsets), kept within 1/alpha (a longer attack narrows the formant itself; the <= 8 % it still does is
          made up in alpha)
    and the decay alpha = pi B / sqrt(3) (a damped sinusoid's amplitude spectrum is -6 dB at +-sqrt(3) alpha).
    A grain is  env(t) sin(w t + phi),  env = 1/2 (1 - cos(pi t / tex)) e^(-alpha t) for t < tex, then e^(-alpha t),
    ending at -60 dB (or at 40 ms / 12 periods, the overlap cap, with a linear release over its last quarter).
    Voiced (decoded voicing), one grain per formant per period, all launched at the exact sub-sample instant, so the
    output's period is 1/f0 exactly (a formant under the rate is lifted to it: only the fundamental is there to excite);
    unvoiced, grains per formant at random times and phases (Poisson), the density from the decoded noise band at that
    formant (sparse crackle .. dense noise). Voicing splits the power between the two streams. The level is computed
    each hop and set to the decoded loudness: voiced, a periodic train's mean square from the autocorrelation of one
    period's grains (closed form: overlapping grains and formants on one frequency add coherently, those between
    harmonics cancel; the Vosim trains' DC removed); unvoiced, density x grain energy (Campbell). A soft ceiling at 2..3.5.
    character: 0 FOF at the decoded pitch; 0 -> 0.45 the particles become Vosim trains (N sin^2 pulses of width T = 1/p1,
    each b = e^(-alpha T) of the last, then the delay M that completes the period: buzzier, more "electronic", the same
    formants and pitch); 0.6 -> 1 the particle rate falls from f0 to 3 Hz (log; unvoiced density toward 2 / s per
    formant) while the shape returns to FOF and the formants narrow to resonances (Q >= ~16): the tone turns into rhythm,
    the "rhythmic pops" of the infrasonic end (p.168), a decoded onset kicking a pop. Pitched (period 1/f0) up to 0.6. */
struct FofEngine : Engine
{
    static constexpr int F = 5;                  // formants (p.163: five formant regions in 0-5 kHz)
    static constexpr int kCap = 12;              // voiced grains overlapping per formant (the overlap cap)
    static constexpr int kAsyncMax = 40;         // asynchronous grains at once, all formants
    static constexpr int kPool = 192;
    static constexpr int kChunk = 64;            // schedule + render granularity (finished grains are freed between)
    static constexpr float kMaxGrain = 0.04f;    // s
    static constexpr float kPopHz = 3.0f;        // the particle rate at character 1

    struct Grain
    {
        float zr = 1, zi = 0, cr = 1, ci = 0, pc = 1, ps = 0;      // carrier phasor e^{j(w t + phi)}, its step, e^{j phi}
        float env = 1, envMul = 1, ar = 1, ai = 0, acr = 1, aci = 0; // e^{-alpha t}; attack phasor e^{j pi t / tex}
        float vt = 0, vT = 1, vStep = 1, vb = 1;                    // Vosim: time into the pulse, pulse length, b^k, b
        float amp = 0, wf = 1, wv = 0, gl = 1, gr = 1, relInv = 0;
        int attLeft = 0, fLeft = 0, fRel = 0, vLeft = 0, start = 0;
        bool async = false;
    };
    struct Formant { float hz = 500, alpha = 600, tex = 0.002f, amp = 0, dens = 0; };
    struct Shape { float Lf = 0, relF = 0, N = 0, T = 0, b = 1; };

    std::array<Grain, kPool> pool {};
    std::array<int, kPool> freeList {}, live {};
    int nFree = 0, nLive = 0, nAsync = 0;
    std::array<Formant, F> tgt {}, cur {};
    std::array<float, F> asyncLeft {};
    float rateT = 220, rate = 220, texT = 0.003f, wvT = 0, wv = 0, gvT = 0, gv = 0, gaT = 0, ga = 0;
    double ph = 0; bool kick = false, first = true; unsigned tick = 0;
    float kRate = 0.002f, kPar = 0.03f, dcR = 0.999f, dxL = 0, dyL = 0, dxR = 0, dyR = 0;
    std::array<float, kChunk> mixL {}, mixR {};
    Rand rnd;
    // (measurement: the formants chosen at the last hop, for tests and the UI)
    int nFormants = 0; float lastHz[F] {}, lastBw[F] {}, lastDb[F] {}, lastW[F] {};

    static float pan (int k) { static const float p[F] = { 0.0f, -0.3f, 0.3f, -0.2f, 0.2f }; return p[k]; }

    void prepare (float s) override
    {
        Engine::prepare (s);
        nFree = kPool; for (int i = 0; i < kPool; ++i) freeList[(size_t) i] = kPool - 1 - i;
        nLive = 0; nAsync = 0;
        for (auto& g : pool) g = Grain {};
        tgt = {}; cur = {}; asyncLeft.fill (1.0f);
        rateT = rate = 220; texT = 0.003f; wvT = wv = 0; gvT = gv = gaT = ga = 0; ph = 0; kick = false; first = true; tick = 0;
        kRate = 1 - std::exp (-1.0f / (0.01f * sr));
        kPar = 1 - std::exp (-16.0f / (0.012f * sr));
        dcR = std::exp (-kTwoPi * 8.0f / sr); dxL = dyL = dxR = dyR = 0;
        rnd.s = 0x2545F491u; nFormants = 0;
    }

    // ---- the envelope's formants --------------------------------------------------------------------------------
    static constexpr int GM = 384;                 // the envelope on a log grid, 100 Hz .. 7.5 kHz (1/51 octave)
    std::array<float, GM> gHz {}, gRaw {}, gSm {};
    std::array<double, GM + 1> gPre {}, gDen {};
    float deblurBand = 2.3f, deblurSmooth = 1.0f;  // (calibrated against known formants: see the notes in setControl)
    /** one side's -6 dB half-width (Hz) of the smoothed envelope's peak at grid index i; a valley met before -6 dB is
        extrapolated from the drop so far (a shoulder counts as wide) */
    float halfWidth (int i0, int dir) const
    {
        const float f = gHz[(size_t) i0], pk = gSm[(size_t) i0];
        float prev = pk, fPrev = f;
        for (int i = i0 + dir; i >= 0 && i < GM; i += dir)
        {
            const float d = gSm[(size_t) i], fs = gHz[(size_t) i];
            if (d <= pk - 6)
            {
                const float t = (prev - (pk - 6)) / std::max (1e-6f, prev - d);
                return std::abs (fPrev + (fs - fPrev) * t - f);
            }
            if (d > prev + 0.02f)
            {
                const float drop = pk - prev, dist = std::abs (fPrev - f);
                return drop > 0.5f ? dist * 6 / drop : dist * 3 + 20;
            }
            prev = d; fPrev = fs;
        }
        return std::abs (fPrev - f) * 1.5f + 20;     // (the edge of the range)
    }

    /** a voiced grain's frequency: a formant under the particle rate is lifted to it (only the fundamental is there to
        excite; left below, it would sound only through its far skirt) */
    static float voicedHz (const Formant& f, float r) { return std::max (f.hz, r); }
    /** a grain's lengths (s): the FOF part (to -60 dB, at most 40 ms, voiced at most kCap periods) and its release;
        the Vosim train: N pulses of T = 1/p1 at b per pulse (voiced: N T fits in the period) */
    Shape shapeOf (const Formant& f, float r, bool async, float wvv) const
    {
        Shape s;
        const float hz = async ? f.hz : voicedHz (f, r);
        const float decay = 6.9f / std::max (1.0f, f.alpha);
        s.Lf = std::min (decay, kMaxGrain); if (! async) s.Lf = std::min (s.Lf, (float) kCap / std::max (1.0f, r));
        s.relF = s.Lf < decay * 0.999f ? 0.25f * s.Lf : 0.0f;
        s.T = 1.0f / std::max (1.0f, hz);
        if (wvv > 0.001f)
        {
            float N = std::min (std::ceil (decay / s.T), std::floor (kMaxGrain / s.T));
            if (! async) N = std::min (N, std::floor (hz / std::max (1.0f, r)));
            s.N = std::max (1.0f, N); s.b = std::exp (-f.alpha * s.T);
        }
        return s;
    }
    /** energy of the FOF part per unit amplitude, integral of (env sin)^2, and the envelope's peak */
    static float fofEnergy (float alpha, float texS, float L, float rel, float* peak = nullptr)
    {
        if (peak) *peak = 0;
        if (L <= 0) return 0;
        constexpr int M = 64; const float dt = L / M; float e = 0, pk = 0;
        for (int i = 0; i < M; ++i)
        {
            const float t = ((float) i + 0.5f) * dt;
            float v = std::exp (-alpha * t);
            if (t < texS) v *= 0.5f - 0.5f * std::cos ((float) M_PI * t / texS);
            if (rel > 0 && t > L - rel) v *= (L - t) / rel;
            e += v * v; pk = std::max (pk, v);
        }
        if (peak) *peak = pk;
        return 0.5f * e * dt;
    }
    /** the Vosim train per unit amplitude (2 b^j sin^2 pulses): energy and area */
    static void vosimMoments (const Shape& s, float& E, float& area)
    {
        if (s.N <= 0) { E = area = 0; return; }
        const float b = s.b, b2 = b * b;
        const float g1 = 1 - b > 1e-6f ? (1 - std::pow (b, s.N)) / (1 - b) : s.N, g2 = 1 - b2 > 1e-6f ? (1 - std::pow (b2, s.N)) / (1 - b2) : s.N;
        E = 1.5f * s.T * g2; area = s.T * g1;
    }

    void setControl (const Control& in, float character) override
    {
        Control c = in;
        for (auto& v : c.mel) if (! std::isfinite (v)) v = -100;
        for (auto& v : c.noise) if (! std::isfinite (v)) v = -100;
        auto fin = [] (float v, float d) { return std::isfinite (v) ? v : d; };
        const float ch = std::clamp (fin (character, 0.0f), 0.0f, 1.0f);
        const float f0 = std::clamp (fin (c.f0, 220.0f), 20.0f, 4000.0f);
        const float loud = std::clamp (fin (c.loud, -60.0f), -140.0f, 12.0f), gate = std::clamp (fin (c.gate, 1.0f), 0.0f, 1.0f);
        auto ss = [] (float t) { t = std::clamp (t, 0.0f, 1.0f); return t * t * (3 - 2 * t); };

        // character: the shape (FOF -> Vosim -> FOF) and the particle rate (f0 .. 3 Hz past 0.6)
        const float x = ch > 0.6f ? (ch - 0.6f) / 0.4f : 0.0f;
        rateT = f0 * std::pow (kPopHz / f0, x);
        wvT = ch < 0.45f ? ss (ch / 0.45f) : ch < 0.6f ? 1.0f : 1.0f - ss ((ch - 0.6f) / 0.3f);
        if (in.onset && rateT < 25.0f) kick = true;
        const float voiced = std::clamp ((fin (c.voicing, 0.0f) - 0.2f) / 0.55f, 0.0f, 1.0f);

        // the skirt: attack time from flatness, flux and onsets
        const float flat = std::clamp (fin (c.flatness, 0.1f) / 0.5f, 0.0f, 1.0f), fl = std::clamp (fin (c.flux, 0.0f) / 6.0f, 0.0f, 1.0f);
        float sharp = std::clamp (0.65f * std::sqrt (flat) + 0.35f * fl, 0.0f, 1.0f);
        if (in.onset) sharp = std::max (sharp, 0.7f);
        texT = 0.004f + (0.00025f - 0.004f) * sharp;

        // the formants. The envelope on a log grid, its power averaged over one harmonic spacing when voiced (below a few
        // kHz the mel bands resolve single harmonics: that ripple is not a formant; one whole period of it cancels) and
        // over 1/11 octave always; its strongest peaks (>= 1/4 octave apart, within 30 dB) are the formants, else
        // neutral-vowel positions fill up to three
        const float hiHz = std::min (7500.0f, sr * 0.45f), loHz = 100.0f, step = std::log (hiHz / loHz) / (GM - 1);
        const float W0 = fin (c.voicing, 0.0f) >= 0.1f && f0 <= 500.0f ? f0 : 0.0f;   // (above, harmonic peaks are where formants belong)
        gPre[0] = gDen[0] = 0;
        for (int i = 0; i < GM; ++i)
        {
            gHz[(size_t) i] = loHz * std::exp (step * (float) i); gRaw[(size_t) i] = envAt (c, gHz[(size_t) i], sr);
            const double df = gHz[(size_t) i] * step;
            gPre[(size_t) i + 1] = gPre[(size_t) i] + std::pow (10.0, 0.1 * (gRaw[(size_t) i] + 100.0)) * df; gDen[(size_t) i + 1] = gDen[(size_t) i] + df;
        }
        // (prefix sums read at fractional grid positions: the window's edges exactly)
        auto at = [&] (const std::array<double, GM + 1>& p, float hz)
        {
            const float gx = std::clamp (std::log (std::max (hz, 1.0f) / loHz) / step + 0.5f, 0.0f, (float) GM);
            const int i = std::min (GM - 1, (int) gx); const double t = gx - (float) i;
            return p[(size_t) i] + (p[(size_t) i + 1] - p[(size_t) i]) * t;
        };
        for (int i = 0; i < GM; ++i)
        {
            const float half = 0.5f * std::max (0.09f * gHz[(size_t) i], W0), a = gHz[(size_t) i] - half, b = gHz[(size_t) i] + half;
            const double den = at (gDen, b) - at (gDen, a);
            gSm[(size_t) i] = den > 1e-9 ? (float) (10.0 * std::log10 ((at (gPre, b) - at (gPre, a)) / den + 1e-30) - 100.0) : gRaw[(size_t) i];
        }
        // local maxima standing at least 2 dB above the lowest point between them and the next higher peak (or the end)
        int pkI[GM / 2]; int np = 0;
        for (int i = 1; i + 1 < GM; ++i)
        {
            const float v = gSm[(size_t) i];
            if (! (v > gSm[(size_t) i - 1] && v >= gSm[(size_t) i + 1])) continue;
            float lo = v, loL = v, loR = v;
            for (int j = i - 1; j >= 0 && gSm[(size_t) j] <= v; --j) loL = std::min (loL, gSm[(size_t) j]);
            for (int j = i + 1; j < GM && gSm[(size_t) j] <= v; ++j) loR = std::min (loR, gSm[(size_t) j]);
            lo = std::max (loL, loR);
            if (v - lo >= 2.0f) pkI[np++] = i;
        }
        std::sort (pkI, pkI + np, [&] (int a2, int b2) { return gSm[(size_t) a2] > gSm[(size_t) b2]; });
        float fh[F], fd[F], fw[F]; int nf = 0;
        for (int j = 0; j < np && nf < F; ++j)
        {
            const int i = pkI[j];
            if (gSm[(size_t) i] < gSm[(size_t) pkI[0]] - 30) break;
            // (the peak between grid points: a parabola in log frequency)
            const float a0 = gSm[(size_t) i - 1], b0 = gSm[(size_t) i], c0 = gSm[(size_t) i + 1], den = a0 - 2 * b0 + c0;
            const float dlt = std::abs (den) > 1e-9f ? std::clamp (0.5f * (a0 - c0) / den, -0.5f, 0.5f) : 0.0f;
            const float f = gHz[(size_t) i] * std::exp (step * dlt);
            bool near = false; for (int q = 0; q < nf; ++q) near = near || std::abs (std::log2 (f / fh[q])) < 0.25f;
            if (near) continue;
            fh[nf] = f; fd[nf] = b0 - 0.25f * (a0 - c0) * dlt;
            fw[nf] = halfWidth (i, -1) + halfWidth (i, +1);
            ++nf;
        }
        static const float neutral[] = { 500, 1500, 2500, 3500, 4500 };
        for (float f : neutral)
        {
            if (nf >= 3) break;
            if (f > hiHz) continue;
            // (not inside a found formant's own -6 dB region: that is its skirt, not a formant missing)
            bool near = false; for (int q = 0; q < nf; ++q) near = near || std::abs (std::log2 (f / fh[q])) < 0.33f || std::abs (f - fh[q]) < fw[q];
            if (! near) { fh[nf] = f; fd[nf] = envAt (c, f, sr); fw[nf] = 0.6f * f; ++nf; }
        }
        for (int i = 1; i < nf; ++i) for (int j = i; j > 0 && fh[j] < fh[j - 1]; --j) { std::swap (fh[j], fh[j - 1]); std::swap (fd[j], fd[j - 1]); std::swap (fw[j], fw[j - 1]); }
        float mx = -300; for (int k = 0; k < nf; ++k) mx = std::max (mx, fd[k]);
        const float mLo = hzToMel (30.0f), mHi = hzToMel (std::min (16000.0f, sr * 0.48f)), dMel = (mHi - mLo) / (kMel + 1);
        nFormants = nf;
        for (int k = 0; k < F; ++k)
        {
            if (k >= nf) { tgt[(size_t) k].amp = 0; tgt[(size_t) k].dens = 0; continue; }
            const float f = fh[k];
            // the bandwidth: the measured -6 dB width less what the analysis (the mel triangles) and the smoothing add.
            // Fitted on 148 known formants (350 Hz .. 6 kHz, 80 .. 800 Hz wide; voiced at 100 / 150 / 220 Hz and noise):
            // w^1.25 = B^1.25 + X^1.25, X = the larger of 2.3 mel bands and one harmonic spacing. Widths from 250 Hz
            // up come back within ~10-20 %; narrower ones are below what 64 mel bands (or the harmonics) can resolve
            const float band = dMel * (700 + f) / 1127.0f, X = std::max (deblurBand * band, deblurSmooth * W0);
            float B = std::pow (std::max (0.0f, std::pow (fw[k], 1.25f) - std::pow (X, 1.25f)), 0.8f);
            B = std::clamp (B, std::max (50.0f, 0.25f * fw[k]), std::max (150.0f, 0.8f * f));
            // toward the infrasonic end the formants narrow into resonances (a woodblock's pop, p.168: Q >= ~16), so a
            // pop rings for tens of ms instead of clicking
            if (x > 0) B *= std::pow (std::min (1.0f, std::max (60.0f, 0.06f * f) / B), x);
            auto& t = tgt[(size_t) k];
            t.hz = f;
            // decay alpha = pi B / sqrt 3 (a damped sinusoid's spectrum is -6 dB at +-sqrt 3 alpha); the attack is kept
            // within 1/alpha (longer, it narrows the formant itself: at r = alpha tex <= 1 by at most 8 %, made up here)
            float al = (float) M_PI * B / 1.7320508f;
            t.tex = std::min (texT, 1.0f / al);
            const float rr = al * t.tex; al /= 1.0f - 0.078f * rr * rr;
            t.alpha = al; t.tex = std::min (texT, 1.0f / al);
            // the spectral peak, not the grain, at the envelope's level: amplitude ~ alpha (and the attack's loss)
            t.amp = dbToGain (std::max (-60.0f, fd[k] - mx)) * al * (1 + 0.6f * al * t.tex) * 0.001f;
            // unvoiced density from the noise band at the formant (the inverse of noiseBandEdge): the residual's level
            // against white noise's (per-bin power ~ loud - 31 dB)
            const int b = std::clamp ((int) (std::log (f / 40.0f) / std::log (500.0f) * kNoise), 0, kNoise - 1);
            const float rel = std::clamp (dbToGain (c.noise[b] - (loud - 31)), 0.0f, 1.0f);
            t.dens = 40.0f + 2500.0f * rel; t.dens *= std::pow (2.0f / t.dens, x);   // (past 0.6, toward 2 random pops / s)
            lastHz[k] = f; lastBw[k] = B; lastDb[k] = fd[k]; lastW[k] = fw[k];
        }

        // the level: each stream's mean square from its grains, set to the decoded loudness (voiced : unvoiced split)
        const float Pt = dbToGain (loud) * dbToGain (loud) * gate * gate;
        double Pv = 0, Pa = 0, dcV = 0, sumA = 0, maxA = 0;
        float Ak[F] {}, ak[F] {}, wk[F] {}, Lk[F] {}, wvk[F] {}, Lvk[F] {};
        for (int k = 0; k < nf; ++k)
        {
            auto& t = tgt[(size_t) k];
            const float A = t.amp;
            // voiced: the FOF part enters the period sum below; its attack and release as an energy factor
            const Shape s = shapeOf (t, rateT, false, wvT);
            const float wvv = s.N > 0 ? wvT : 0.0f, wff = 1 - wvv;
            float pkEnv = 0; const float Ef = fofEnergy (t.alpha, t.tex, s.Lf, s.relF, &pkEnv);
            const float Ee = 0.25f * (1 - std::exp (-2 * t.alpha * s.Lf)) / t.alpha;      // the plain exponential's
            Ak[k] = A * wff * std::sqrt (Ef / std::max (1e-12f, Ee)); ak[k] = t.alpha; wk[k] = kTwoPi * voicedHz (t, rateT); Lk[k] = s.Lf;
            float E, area; vosimMoments (s, E, area);
            Pv += (double) rateT * A * A * wvv * wvv * E;
            dcV += (double) rateT * A * wvv * area;
            wvk[k] = wvv; Lvk[k] = s.N * s.T;
            sumA += A * (wff * pkEnv + 2 * wvv); maxA = std::max (maxA, (double) A * (wff * pkEnv + 2 * wvv));
            // unvoiced
            const Shape sa = shapeOf (t, rateT, true, wvT);
            const float wva = sa.N > 0 ? wvT : 0.0f, wfa = 1 - wva;
            float Ea, aa; vosimMoments (sa, Ea, aa); (void) aa;
            // (the density can't outrun the pool: at most kAsyncMax / F grains of a formant at once)
            t.dens = std::min ({ t.dens, (float) kAsyncMax / F / std::max (1e-4f, std::max (sa.Lf, sa.N * sa.T)), sr * 0.25f });
            // (random instants: by Campbell's theorem the power without its DC is density x grain energy)
            Pa += (double) t.dens * A * A * (wfa * wfa * fofEnergy (t.alpha, t.tex, sa.Lf, sa.relF) + wva * wva * Ea);
        }
        // the voiced FOF grains, exactly: a periodic train's mean square is r * sum over m of R(m T), R the
        // autocorrelation of one period's grains (all formants; overlapping grains and formants on the same frequency
        // add coherently, those between harmonics cancel). For exponential grains truncated at L, closed form:
        // R_kl(tau) = 1/2 A_k A_l e^{-a_l tau} Re[e^{j w_l tau} ((1 - e^{(-a + j d) U}) / (a - j d) - (same, d -> s))]
        {
            const double T = 1.0 / rateT; double P = 0;
            float Lmax = 0; for (int k = 0; k < nf; ++k) Lmax = std::max (Lmax, Lk[k]);
            const int M = std::min (kCap + 2, (int) std::ceil (Lmax / T));
            auto Rkl = [&] (int k, int l, double tau)
            {
                const double U = std::min ((double) Lk[k], (double) Lk[l] - tau);
                if (U <= 0 || Ak[k] == 0 || Ak[l] == 0) return 0.0;
                const double a = (double) ak[k] + ak[l], d = (double) wk[l] - wk[k], sm = (double) wk[l] + wk[k];
                const std::complex<double> ph = std::polar (1.0, (double) wk[l] * tau);
                const std::complex<double> s1 (-a, d), s2 (-a, sm);
                const std::complex<double> t1 = (1.0 - std::exp (s1 * U)) / -s1, t2 = (1.0 - std::exp (s2 * U)) / -s2;
                return 0.5 * Ak[k] * Ak[l] * std::exp (-(double) ak[l] * tau) * std::real (ph * (t1 - t2));
            };
            for (int k = 0; k < nf; ++k)
                for (int l = 0; l < nf; ++l)
                {
                    if (k != l && std::abs (wk[l] - wk[k]) > 30 * (ak[k] + ak[l])) continue;   // (far apart: nothing shared)
                    for (int m = -M; m <= M; ++m) P += m >= 0 ? Rkl (k, l, m * T) : Rkl (l, k, -m * T);
                }
            Pv += rateT * std::max (0.0, P);
        }
        // the Vosim trains of different formants start together: b^j (1 - cos w_k t) x b^j (1 - cos w_l t) shares the
        // slow (unipolar) part always and half the oscillation's when the two frequencies meet (formants lifted together)
        for (int k = 0; k < nf; ++k) for (int l = k + 1; l < nf; ++l)
            if (wvk[k] > 0 && wvk[l] > 0)
            {
                const double a = (double) ak[k] + ak[l], L = std::min (Lvk[k], Lvk[l]), d = (double) wk[l] - wk[k];
                const std::complex<double> s1 (-a, d);
                const double cr = (1 - std::exp (-a * L)) / a + 0.5 * std::real ((1.0 - std::exp (s1 * L)) / -s1);
                Pv += 2.0 * rateT * wvk[k] * wvk[l] * tgt[(size_t) k].amp * tgt[(size_t) l].amp * cr;
            }
        Pv = std::max (Pv - dcV * dcV, 1e-3 * Pv);   // (periodic: the mean square of one period, less the DC the blocker takes)
        gvT = voiced > 0 && Pv > 1e-30 ? (float) std::sqrt (voiced * Pt / Pv) : 0.0f;
        gaT = voiced < 1 && Pa > 1e-30 ? (float) std::sqrt ((1 - voiced) * Pt / Pa) : 0.0f;
        // peaks: voiced grains start together (their peaks add, less than fully: different frequencies); unvoiced ones
        // are independent
        if (sumA > 0) { gvT = std::min (gvT, (float) (2.5 / std::max (maxA, 0.7 * sumA))); gaT = std::min (gaT, (float) (2.5 / maxA)); }
        if (! std::isfinite (gvT)) gvT = 0;
        if (! std::isfinite (gaT)) gaT = 0;
        if (first)
        {
            first = false; cur = tgt; wv = wvT; rate = rateT; gv = gvT; ga = gaT;
            for (int k = 0; k < F; ++k) asyncLeft[(size_t) k] = 1 + rnd.uni() * sr / std::max (1.0f, cur[(size_t) k].dens);
        }
    }

    // ---- the particles --------------------------------------------------------------------------------------------
    void glide()
    {
        for (int k = 0; k < F; ++k)
        {
            auto& c = cur[(size_t) k]; const auto& t = tgt[(size_t) k];
            c.hz *= std::pow (t.hz / c.hz, kPar); c.alpha += (t.alpha - c.alpha) * kPar; c.tex += (t.tex - c.tex) * kPar; c.amp += (t.amp - c.amp) * kPar; c.dens = t.dens;
        }
        wv += (wvT - wv) * kPar;
    }
    void launch (int k, int idx, float t0, bool async)
    {
        const Formant& f = cur[(size_t) k];
        const float amp = f.amp * (async ? ga : gv);
        if (! (amp > 1e-9f) || nFree <= 0 || (async && nAsync >= kAsyncMax) || f.hz >= sr * 0.49f) return;
        const Shape s = shapeOf (f, rate, async, wv);
        const float hz = async ? f.hz : voicedHz (f, rate);
        const int id = freeList[(size_t) --nFree]; live[(size_t) nLive++] = id;
        Grain& g = pool[(size_t) id];
        const float w = kTwoPi * hz / sr, phi = async ? kTwoPi * rnd.uni() : 0.0f, a0 = phi + w * t0;
        g.zr = std::cos (a0); g.zi = std::sin (a0); g.cr = std::cos (w); g.ci = std::sin (w); g.pc = std::cos (phi); g.ps = std::sin (phi);
        const float aS = f.alpha / sr; g.env = std::exp (-aS * t0); g.envMul = std::exp (-aS);
        const float texN = f.tex * sr;
        if (texN > 1.0f && t0 < texN)
        {
            const float aw = (float) M_PI / texN;
            g.ar = std::cos (aw * t0); g.ai = std::sin (aw * t0); g.acr = std::cos (aw); g.aci = std::sin (aw); g.attLeft = (int) std::ceil (texN - t0);
        }
        else g.attLeft = 0;
        const bool vos = s.N > 0;
        g.wv = vos ? wv : 0.0f; g.wf = 1 - g.wv;
        g.fLeft = g.wf > 1e-4f ? std::max (1, (int) std::ceil (s.Lf * sr - t0)) : 0;
        g.fRel = s.relF > 0 ? std::min (g.fLeft, std::max (8, (int) (s.relF * sr))) : 0; g.relInv = g.fRel > 0 ? 1.0f / (float) g.fRel : 0.0f;
        if (vos && g.wv > 1e-4f) { g.vT = sr / hz; g.vt = t0; g.vStep = 1; g.vb = s.b; g.vLeft = (int) s.N; } else g.vLeft = 0;
        g.amp = amp;
        const float p = async ? 0.5f * rnd.bi() : pan (k); g.gl = 1 - p; g.gr = 1 + p;
        g.start = idx; g.async = async; if (async) ++nAsync;
    }
    void render (float* L, float* R, int n) override
    {
        for (int off = 0; off < n; off += kChunk) chunk (L + off, R + off, std::min (kChunk, n - off));
    }
    void chunk (float* L, float* R, int n)
    {
        // 1. the schedule: every grain of this chunk at its exact (sub-sample) instant
        for (int i = 0; i < n; ++i)
        {
            if ((tick++ & 15u) == 0) glide();
            rate += (rateT - rate) * kRate; gv += (gvT - gv) * kRate; ga += (gaT - ga) * kRate;
            const double inc = (double) rate / sr;
            ph += inc;
            if (kick) { kick = false; if (ph < 1) ph = 1; }
            if (ph >= 1)
            {
                const float t0 = (float) std::clamp ((ph - 1) / inc, 0.0, 0.999);
                ph -= 1; if (! (ph < 1 && ph >= 0)) ph = 0;
                if (gv > 1e-9f) for (int k = 0; k < F; ++k) launch (k, i, t0, false);
            }
            if (ga > 1e-9f)
                for (int k = 0; k < F; ++k)
                {
                    const float d = cur[(size_t) k].dens;
                    if (! (d > 0)) continue;
                    float& left = asyncLeft[(size_t) k];
                    left -= 1;
                    for (int guard = 0; left <= 0 && guard < 4; ++guard)
                    {
                        launch (k, i, std::min (0.999f, -left), true);
                        left += -std::log (1.0f - rnd.uni()) * sr / d;
                    }
                    if (! (left > 0)) left = 1;
                }
        }
        // 2. the grains
        std::fill (mixL.begin(), mixL.begin() + n, 0.0f); std::fill (mixR.begin(), mixR.begin() + n, 0.0f);
        for (int a = nLive - 1; a >= 0; --a)
        {
            Grain& g = pool[(size_t) live[(size_t) a]];
            for (int i = g.start; i < n; ++i)
            {
                float y = 0;
                if (g.fLeft > 0)
                {
                    float e = g.env;
                    if (g.attLeft > 0)
                    {
                        e *= 0.5f - 0.5f * g.ar;
                        const float r2 = g.ar * g.acr - g.ai * g.aci; g.ai = g.ar * g.aci + g.ai * g.acr; g.ar = r2; --g.attLeft;
                    }
                    if (g.fLeft <= g.fRel) e *= (float) g.fLeft * g.relInv;
                    y = g.wf * e * g.zi;
                    g.env *= g.envMul; --g.fLeft;
                }
                if (g.vLeft > 0)
                {
                    y += g.wv * g.vStep * (1 - (g.zr * g.pc + g.zi * g.ps));   // 2 b^k sin^2(pi t / T)
                    g.vt += 1; if (g.vt >= g.vT) { g.vt -= g.vT; g.vStep *= g.vb; --g.vLeft; }
                }
                y *= g.amp;
                mixL[(size_t) i] += y * g.gl; mixR[(size_t) i] += y * g.gr;
                const float zr = g.zr * g.cr - g.zi * g.ci; g.zi = g.zr * g.ci + g.zi * g.cr; g.zr = zr;
                if (g.fLeft <= 0 && g.vLeft <= 0) break;
            }
            g.start = 0;
            if (g.fLeft <= 0 && g.vLeft <= 0)
            {
                if (g.async) --nAsync;
                freeList[(size_t) nFree++] = live[(size_t) a]; live[(size_t) a] = live[(size_t) --nLive];
            }
        }
        // 3. DC (the Vosim trains are unipolar), a soft ceiling, out
        for (int i = 0; i < n; ++i)
        {
            const float l = mixL[(size_t) i], r = mixR[(size_t) i];
            dyL = l - dxL + dcR * dyL; dxL = l; dyR = r - dxR + dcR * dyR; dxR = r;
            L[i] += ceiling (dyL); R[i] += ceiling (dyR);
        }
        if (std::abs (dyL) < 1e-25f) dyL = 0;
        if (std::abs (dyR) < 1e-25f) dyR = 0;
        if (! std::isfinite (dyL) || ! std::isfinite (dyR) || ! std::isfinite (rate) || ! std::isfinite (gv) || ! std::isfinite (ga) || ! std::isfinite (ph))
        {   // (never seen: a non-finite state starts the particles again)
            const float s = sr; const auto t = tgt; prepare (s); tgt = t; cur = t; first = false;
        }
    }
    static float ceiling (float x)
    {
        const float a = std::abs (x);
        if (a <= 2.0f) return x;
        const float y = 2.0f + 1.5f * std::tanh ((a - 2.0f) / 1.5f);
        return x < 0 ? -y : y;
    }
};

// ===============================================================================================================
/** Waveset distortion (Wishart; Roads pp.205-209, 317-318): the live input cut at every other zero crossing and played
    again transformed.

    Input: the corpus' newest samples (the plug-in writes each segment of input just before rendering it), copied
    through a 10 Hz DC blocker into the engine's own 2.5 s ring. With nothing new written for 30 ms (listen off, or a
    static corpus) it holds: the last second of the corpus, looped. An empty corpus is silent.
    Segmentation, in real time, O(1) per input sample: a waveset runs from one positive-going zero crossing (linearly
    interpolated, sub-sample) to the next (= the third zero crossing), at least 0.6 ms (shorter ones are grouped, as for
    noise or high pitches) and at most 50 ms (silence, DC or infrasound: cut there). Each goes into a queue with its
    start, length, peak and RMS.
    Playback: events of 1..8 wavesets, each a list of segments (a waveset, or for averaging up to 4, read with 4-point
    Hermite interpolation at any rate or direction). The operations (Table 5.1, pp.207-208; p.318) and what the
    network's decoded features set (all scaled by character):
      time-stretch   each waveset repeated R times, R from voicing x (1 - flux): steady voiced sound makes beat streams
      omission       a waveset replaced by its own length of silence, density from flatness
      reversal       individual wavesets (latent z0) and groups of 2..6 (z6, order and each waveset reversed)
      inversion      sign flip (z1); shuffle: pairs swapped, (a, b) -> (b, a) (z2)
      substitution   a single cycle built from the decoded harm[48] (zero-phase sines, band-limited to the waveset's
                     length) replaces the waveset at its peak level: its micro-rhythm and amplitude, the decoded timbre
                     (amount from z3)
      harmonic       N harmonics, each M x the last: the waveset read 1..N times faster within its span; M = 2^slope of
                     the decoded harmonics, N from how bright they are
      averaging      N (2..4) wavesets' shapes averaged and played N times at their mean length, N and the odds from
                     smoothness (1 - flux)(1 - flatness)
      distortion     square or cube, normalised to the waveset's peak (z10, z11)
      shaking        successive wavesets alternately compressed and expanded in time (z9)
      transposition  N copies in the space of M: 2 in 1, 1 in 2, 3 in 2, 2 in 3 (z7, z8)
      time-shrink    the loudest of N repeated N times (Distort replace) (z5)
      fireworks      the loudest of N stretched (resampled) to span all N (p.318), the odds from flux (onsets burst)
    character = depth: 0 plays the input as it is (delayed), 1 every probability at its full value.
    Latency: a waveset is playable once complete (its own length, 0.6..50 ms) and 3 samples old. When the oldest unplayed
    waveset finished more than 35 ms + 250 ms x character ago (stretching makes the queue grow) the player skips to the
    newest, at an event boundary, so at character 0 it stays within ~5..35 ms of the input; when the queue runs dry it
    repeats the last waveset (a one-waveset stretch).
    Boundaries: a waveset begins and ends at zero, so most operations join without a step in value; the slope breaks
    remain (the technique's broadband "electronic" clicks, p.209). A step in value (cuts at 50 ms, the hold loop, a skip)
    is smoothed by a decaying offset of ~0.6 ms only where it happens (declick = false lets them through).
    Level: the input's own, nudged toward the decoded loudness (at most +-16 dB from the input's level, measured over
    ~50 ms), omission's lost energy made up (up to +7 dB), never lifting near-silence (< -75 dBFS); the gain keeps the
    input's recent peak under 2, a soft ceiling (2 .. 3.5) after. */
struct WavesetEngine : Engine
{
    Corpus* corpus = nullptr;
    bool declick = true;
    static constexpr int QN = 4096, kSegs = 8, TN = 512, kLv = 4, kChunk = 256;
    static constexpr float kHoldSec = 1.0f, kMinSec = 0.0006f, kMaxSec = 0.05f;
    struct WS { double start = 0; float len = 0, peak = 0, rms = 0; bool cutA = false, cutB = false; };   // (cut: an end not at a zero crossing)
    struct Seg
    {
        double st[4] {}; float ln[4] {}; int ns = 1;
        float outLen = 1; int reps = 1; bool rev = false, omit = false, cutA = false, cutB = false;
        float sign = 1, pk = 0, sub = 0, hM = 0.5f, hNorm = 1; int qexp = 1, hN = 1, lvl = -1;
    };
    static int lvK (int l) { static const int k[kLv] = { 1, 4, 12, 48 }; return k[l]; }

    // the engine's own copy of the input (DC-blocked) and the waveset queue
    std::vector<float> buf; int64_t mask = 0, head = 0;
    std::array<WS, QN> q {}; int64_t qW = 0, qR = 0;
    // the scanner
    int64_t scanPos = -1, lastW = -1, holdLo = 0, holdHi = 0, stall = 0; bool hold = false, active = false;
    float dcX = 0, dcY = 0, dcR = 0.999f, prevY = 0, segPeak = 0, minLen = 29, maxLen = 2400; double segStart = -1, segE = 0; int waitN = 0; bool segCut = false;
    float inMs = 0, inPk = 0, kIn = 0.001f, pkDecay = 0.9999f;
    // the player
    std::array<Seg, kSegs> ev {}; int evN = 0, evI = 0, repLeft = 0; double pos = 0; bool playing = false, junction = false, flip = false;
    Seg last {}; bool haveLast = false;
    float lastY = 0, off = 0, offMul = 0.97f, prevPk = 0; bool prevCut = false;
    // the substitution cycles: two banks (the one playing, the one setControl fills) of kLv band-limited tables
    std::array<float, (TN + 1) * kLv> tab[2] {}; int front = 0; bool backReady = false;
    // the decoded mix
    float pRev = 0, pInv = 0, pShuf = 0, pOmit = 0, Rmean = 1, sub = 0, pHarm = 0, hM = 0.5f, pAvg = 0, pFw = 0, pRep = 0, pGRev = 0, pTr = 0, sh = 0, pDist = 0, maxLag = 0.035f;
    int hN = 1, nAvg = 2, nFw = 2, nRep = 2, nGRev = 2; bool trUp = true, trFifth = false, cube = false;
    float gainT = 0, gain = 0, kGain = 0.001f, oX = 0, oY = 0, oR = 0.999f;
    Rand rnd;
    // (measurement)
    int64_t emitted = 0, skips = 0, dryRepeats = 0;

    void prepare (float s) override
    {
        Engine::prepare (s);
        size_t n = 1; while ((float) n < 2.5f * s) n <<= 1;
        if (buf.size() != n) buf.assign (n, 0.0f); else std::fill (buf.begin(), buf.end(), 0.0f);
        mask = (int64_t) n - 1;
        minLen = std::max (4.0f, kMinSec * s); maxLen = kMaxSec * s;
        dcR = std::exp (-kTwoPi * 10.0f / s); oR = std::exp (-kTwoPi * 8.0f / s);
        kIn = 1 - std::exp (-1.0f / (0.05f * s)); pkDecay = std::exp (-1.0f / (0.5f * s));
        offMul = std::exp (-1.0f / (0.0006f * s)); kGain = 1 - std::exp (-1.0f / (0.02f * s));
        for (int b = 0; b < 2; ++b) for (int l = 0; l < kLv; ++l)
            for (int i = 0; i <= TN; ++i) tab[b][(size_t) (l * (TN + 1) + i)] = std::sin (kTwoPi * (float) i / TN);
        front = 0; backReady = false;
        gainT = gain = 0;
        reset();
    }
    /** state back to the start, nothing allocated */
    void reset()
    {
        head = 0; qW = qR = 0; scanPos = -1; lastW = -1; stall = 0; hold = false; active = false;
        dcX = dcY = 0; inMs = 0; inPk = 0; resetSeg();
        evN = evI = repLeft = 0; pos = 0; playing = junction = flip = false; haveLast = false;
        lastY = off = prevPk = 0; prevCut = false; oX = oY = 0; gain = gainT;
        emitted = skips = dryRepeats = 0;
    }
    void resetSeg() { segStart = -1; waitN = 0; prevY = 0; segPeak = 0; segE = 0; segCut = false; }

    // ---- the decoded features -> the transformation mix ------------------------------------------------------------
    void setControl (const Control& c, float character) override
    {
        auto fin = [] (float v, float d) { return std::isfinite (v) ? v : d; };
        const float d = std::clamp (fin (character, 0.0f), 0.0f, 1.0f);
        const float vo = std::clamp (fin (c.voicing, 0.0f), 0.0f, 1.0f), fl = std::clamp (fin (c.flux, 0.0f) / 6.0f, 0.0f, 1.0f);
        const float fn = std::clamp (fin (c.flatness, 0.1f) / 0.5f, 0.0f, 1.0f), smooth = (1 - fl) * (1 - fn);
        auto sg = [&] (int j) { return 0.5f + 0.5f * std::tanh (fin (c.z[j % kZ], 0.0f)); };
        pRev = d * 0.5f * sg (0); pInv = d * 0.5f * sg (1); pShuf = d * 0.45f * sg (2);
        pOmit = d * 0.8f * fn;
        Rmean = 1 + d * 7 * vo * (1 - fl);
        sub = d * (0.25f + 0.75f * sg (3));
        // harmonic distortion from the decoded harmonics' slope (log amplitude against log harmonic number)
        {
            double sx = 0, sy = 0, sxx = 0, sxy = 0; int m = 0;
            for (int k = 1; k <= 16; ++k) { const float a = fin (c.harm[k - 1], 0.0f); if (a > 1e-5f) { const double x = std::log ((double) k), y = std::log ((double) a); sx += x; sy += y; sxx += x * x; sxy += x * y; ++m; } }
            float b = m >= 3 && (m * sxx - sx * sx) > 1e-9 ? (float) ((m * sxy - sx * sy) / (m * sxx - sx * sx)) : -1.0f;
            b = std::clamp (fin (b, -1.0f), -4.0f, 0.5f);
            hM = std::clamp (std::exp2 (b), 0.15f, 0.9f);
            hN = 1 + (int) std::lround (d * 4 * std::clamp (1 + b / 3, 0.2f, 1.0f));
            pHarm = d * 0.6f;
        }
        pAvg = d * 0.5f * smooth; nAvg = 2 + (int) std::lround (2 * smooth);
        pFw = d * 0.6f * fl; nFw = 2 + (int) std::lround (6 * d * sg (4));
        pRep = d * 0.3f * sg (5); nRep = 2 + (int) std::lround (2 * sg (5));
        pGRev = d * 0.3f * sg (6); nGRev = 2 + (int) std::lround (4 * sg (6));
        pTr = d * 0.35f * sg (7); trUp = fin (c.z[8], 0.0f) >= 0; trFifth = std::abs (fin (c.z[8], 0.0f)) > 0.5f;
        sh = d * 0.6f * sg (9);
        pDist = d * 0.5f * sg (10); cube = fin (c.z[11], 0.0f) > 0;
        maxLag = 0.035f + 0.25f * d;
        // the level
        const float loud = std::clamp (fin (c.loud, -60.0f), -140.0f, 12.0f), gate = std::clamp (fin (c.gate, 1.0f), 0.0f, 1.0f);
        const float inDb = 10 * std::log10 (inMs + 1e-14f);
        float gDb = inDb > -75 ? std::clamp (loud - inDb, -16.0f, 16.0f) : 0.0f;
        gDb += std::min (7.0f, -10 * std::log10 (std::max (0.2f, 1 - pOmit)));
        float g = dbToGain (gDb) * gate;
        if (inPk * g > 2.0f) g = 2.0f / inPk;
        gainT = std::isfinite (g) ? g : 0.0f;
        // the substitution cycles from the decoded harmonics, into the bank not playing
        {
            float acc[TN] {};
            auto& T = tab[1 - front];
            const auto& S = SineTable::get();
            int l = 0;
            for (int k = 1; k <= kHarm && l < kLv; ++k)
            {
                const float a = std::max (0.0f, fin (c.harm[k - 1], 0.0f));
                if (a > 1e-6f) for (int i = 0; i < TN; ++i) acc[i] += a * S.t[(size_t) ((k * i * (SineTable::N / TN)) & (SineTable::N - 1))];
                if (k == lvK (l))
                {
                    float mx = 0; for (int i = 0; i < TN; ++i) mx = std::max (mx, std::abs (acc[i]));
                    float* t = T.data() + l * (TN + 1);
                    for (int i = 0; i < TN; ++i) t[i] = mx > 1e-9f ? acc[i] / mx : S.t[(size_t) ((i * (SineTable::N / TN)) & (SineTable::N - 1))];
                    t[TN] = t[0];
                    ++l;
                }
            }
            backReady = true;
        }
    }

    // ---- the scanner: corpus -> own ring -> wavesets -------------------------------------------------------------------
    void emit (double a, double b, bool cutB)
    {
        WS w; w.start = a; w.len = (float) (b - a); w.peak = segPeak; w.rms = (float) std::sqrt (segE / std::max (1.0, b - a));
        w.cutA = segCut; w.cutB = cutB; segCut = cutB;
        q[(size_t) (qW % QN)] = w; ++qW; ++emitted;
        if (qW - qR > QN - 16) qR = qW - (QN - 16);
    }
    void segment (float y)
    {
        const int64_t h = head;
        const bool up = prevY < 0 && y >= 0;
        if (segStart < 0)
        {
            if (up) { segStart = (double) (h - 1) + prevY / (prevY - y); segPeak = 0; segE = 0; segCut = false; }
            else if (++waitN >= (int) maxLen || (std::abs (y) < 1e-5f && waitN >= (int) minLen)) { segStart = (double) h; segPeak = 0; segE = 0; segCut = true; }
        }
        else if (up)
        {
            const double zc = (double) (h - 1) + prevY / (prevY - y);
            if (zc - segStart >= minLen) { emit (segStart, zc, false); segStart = zc; segPeak = 0; segE = 0; }
        }
        else if ((double) h - segStart >= maxLen || (segPeak < 1e-5f && std::abs (y) < 1e-5f && (double) h - segStart >= minLen))
        {   // no crossing for 50 ms (infrasound, a DC step) or silence (cut short: silence should not add latency)
            emit (segStart, (double) h, true); segStart = (double) h; segPeak = 0; segE = 0;
        }
        segPeak = std::max (segPeak, std::abs (y)); segE += (double) y * y;
        prevY = y;
    }
    void copyIn (int64_t from, int64_t cnt)
    {
        const auto& ring = corpus->ring; const int64_t N = (int64_t) ring.size();
        int64_t idx = from % N; if (idx < 0) idx += N;
        for (int64_t j = 0; j < cnt; ++j)
        {
            float x = ring[(size_t) idx]; if (++idx == N) idx = 0;
            x = std::isfinite (x) ? std::clamp (x, -16.0f, 16.0f) : 0.0f;
            float y = x - dcX + dcR * dcY; dcX = x; if (! (std::abs (y) > 1e-20f)) y = 0; dcY = y;
            buf[(size_t) (head & mask)] = y;
            segment (y);
            inMs += (y * y - inMs) * kIn; inPk = std::max (inPk * pkDecay, std::abs (y));
            ++head;
        }
        if (inMs < 1e-30f) inMs = 0;
    }
    void jumpTo (int64_t p) { scanPos = p; resetSeg(); qR = qW; }   // (what was queued is stale)
    void scan (int n)
    {
        const int64_t W = corpus->written, N = (int64_t) corpus->ring.size(), maxCopy = n + 2048;
        if (scanPos < 0 || scanPos > W || W - scanPos >= N) jumpTo (W - std::min<int64_t> (W, n));
        if (W != lastW)
        {
            lastW = W; stall = 0;
            if (hold) { hold = false; jumpTo (W - std::min<int64_t> (W, n)); }
            if (W - scanPos > (int64_t) (0.25f * sr)) jumpTo (W - std::min<int64_t> (W, n));   // (a chunk written at once, a gap)
            const int64_t cnt = std::min (W - scanPos, maxCopy);
            copyIn (scanPos, cnt); scanPos += cnt;
            return;
        }
        stall += n;
        if (scanPos < W) { const int64_t cnt = std::min (W - scanPos, maxCopy); copyIn (scanPos, cnt); scanPos += cnt; return; }
        if (! hold && stall > (int64_t) (0.03f * sr) && W >= (int64_t) (0.05f * sr))
        {
            hold = true; holdHi = W; holdLo = std::max ({ (int64_t) 0, W - (int64_t) (kHoldSec * sr), W - N + 1 });
            scanPos = holdLo; resetSeg();
        }
        if (hold && holdHi > holdLo)
        {
            int64_t left = n;
            while (left > 0)
            {
                const int64_t m = std::min (left, holdHi - scanPos);
                if (m > 0) { copyIn (scanPos, m); scanPos += m; left -= m; }
                if (scanPos >= holdHi) { scanPos = holdLo; resetSeg(); }
            }
        }
    }

    // ---- the player ------------------------------------------------------------------------------------------------
    double endOf (int64_t k) const { const WS& w = q[(size_t) (k % QN)]; return w.start + w.len; }
    Seg segOf (const WS& w) const { Seg s; s.st[0] = w.start; s.ln[0] = std::max (1.0f, w.len); s.outLen = s.ln[0]; s.pk = w.peak; s.cutA = w.cutA; s.cutB = w.cutB; return s; }
    void push (const Seg& s) { if (evN < kSegs) ev[(size_t) evN++] = s; }
    void decorate (Seg& s, bool stretch)
    {
        if (stretch) { int R = (int) Rmean; if (rnd.uni() < Rmean - (float) R) ++R; s.reps *= std::max (1, R); }
        if (rnd.uni() < pRev) s.rev = ! s.rev;
        if (rnd.uni() < pInv) s.sign = -s.sign;
        if (sh > 0.001f) { s.outLen *= flip ? 1.0f / (1 + sh) : 1 + sh; flip = ! flip; }
        s.omit = rnd.uni() < pOmit;
        s.qexp = rnd.uni() < pDist ? (cube ? 3 : 2) : 1;
        s.outLen = std::max (2.0f, s.outLen);
        if (s.ns == 1 && hN > 1 && rnd.uni() < pHarm)
        {
            s.hN = std::clamp ((int) (0.25f * s.outLen), 1, hN); s.hM = hM;
            float w = 1, t = 0; for (int h = 0; h < s.hN; ++h) { t += w; w *= hM; } s.hNorm = 1 / t;
        }
        const float allowed = 0.45f * s.outLen;   // harmonics under 0.45 sr at this waveset's rate
        s.lvl = -1; for (int l = kLv - 1; l >= 0; --l) if ((float) lvK (l) <= allowed) { s.lvl = l; break; }
        s.sub = s.lvl >= 0 ? sub : 0.0f;
    }
    int loudestOf (int G) const
    {
        int b = 0; float br = -1;
        for (int j = 0; j < G; ++j) { const float r = q[(size_t) ((qR + j) % QN)].rms; if (r > br) { br = r; b = j; } }
        return b;
    }
    bool buildEvent()
    {
        evN = evI = 0;
        if (qR < qW - (QN - 16)) qR = qW - (QN - 16);
        // latency: past maxLag, skip (at this event boundary) to the wavesets finished within 40 % of it
        const double lagMax = maxLag * sr, lagTgt = 0.4 * lagMax;
        if (qR < qW && (double) head - endOf (qR) > lagMax)
        {
            while (qR + 1 < qW && (double) head - endOf (qR) > lagTgt) ++qR;
            ++skips;
        }
        int avail = 0; for (int64_t k = qR; k < qW && avail < 9; ++k) { if (endOf (k) + 3 <= (double) head) ++avail; else break; }
        // (the very start: wait for 10 ms of input, so the player does not begin dry)
        if (! haveLast && (avail == 0 || (double) head - q[(size_t) (qR % QN)].start < 0.01 * sr)) return false;
        if (avail == 0)
        {
            Seg s = last; s.reps = 1; push (s); ++dryRepeats;   // dry: the last waveset once more (a one-waveset stretch)
            return true;
        }
        float pF = pFw, pR = pRep, pA = pAvg, pG = pGRev, pS = pShuf, pT = pTr;
        const float sum = pF + pR + pA + pG + pS + pT;
        if (sum > 0.85f) { const float k = 0.85f / sum; pF *= k; pR *= k; pA *= k; pG *= k; pS *= k; pT *= k; }
        float r = rnd.uni();
        if (avail >= 2 && (r -= pF) < 0)
        {   // fireworks: the loudest of N stretched to span all N
            const int G = std::min (nFw, avail), b = loudestOf (G);
            float span = 0; for (int j = 0; j < G; ++j) span += q[(size_t) ((qR + j) % QN)].len;
            Seg s = segOf (q[(size_t) ((qR + b) % QN)]); s.outLen = span; qR += G; decorate (s, false); push (s);
        }
        else if (avail >= 2 && (r -= pR) < 0)
        {   // time-shrink as Distort replace: the loudest of N, N times
            const int G = std::min (nRep, avail), b = loudestOf (G);
            Seg s = segOf (q[(size_t) ((qR + b) % QN)]); s.reps = G; qR += G; decorate (s, false); push (s);
        }
        else if (avail >= 2 && (r -= pA) < 0)
        {   // averaging: N shapes at their mean length, N times
            const int G = std::min ({ nAvg, avail, 4 });
            Seg s; s.ns = G; float sl = 0, pk = 0;
            for (int j = 0; j < G; ++j) { const WS& w = q[(size_t) ((qR + j) % QN)]; s.st[j] = w.start; s.ln[j] = std::max (1.0f, w.len); sl += s.ln[j]; pk += w.peak; s.cutA = s.cutA || w.cutA; s.cutB = s.cutB || w.cutB; }
            s.outLen = sl / (float) G; s.reps = G; s.pk = pk / (float) G; qR += G; decorate (s, false); push (s);
        }
        else if (avail >= 2 && (r -= pG) < 0)
        {   // a group reversed: the order and each waveset
            const int G = std::min (nGRev, avail);
            for (int j = G - 1; j >= 0; --j) { Seg s = segOf (q[(size_t) ((qR + j) % QN)]); s.rev = true; decorate (s, true); push (s); }
            qR += G;
        }
        else if (avail >= 2 && (r -= pS) < 0)
        {   // shuffle: (a, b) -> (b, a)
            Seg b = segOf (q[(size_t) ((qR + 1) % QN)]), a = segOf (q[(size_t) (qR % QN)]); qR += 2;
            decorate (b, true); decorate (a, true); push (b); push (a);
        }
        else if ((r -= pT) < 0 && (trUp && ! trFifth ? 1 : trUp ? 2 : trFifth ? 3 : 2) <= avail)
        {   // transposition: Nc copies in the space of M
            const int Nc = trFifth ? (trUp ? 3 : 2) : (trUp ? 2 : 1), M = trFifth ? (trUp ? 2 : 3) : (trUp ? 1 : 2);
            float span = 0; for (int j = 0; j < M; ++j) span += q[(size_t) ((qR + j) % QN)].len;
            Seg s = segOf (q[(size_t) (qR % QN)]); s.outLen = span / (float) Nc; s.reps = Nc; qR += M; decorate (s, false); push (s);
        }
        else { Seg s = segOf (q[(size_t) (qR % QN)]); ++qR; decorate (s, true); push (s); }
        // an event lasts at most 0.45 s
        double tot = 0; for (int i = 0; i < evN; ++i) tot += (double) ev[(size_t) i].outLen * ev[(size_t) i].reps;
        if (tot > 0.45 * sr) { const double k = 0.45 * sr / tot; for (int i = 0; i < evN; ++i) ev[(size_t) i].reps = std::max (1, (int) (ev[(size_t) i].reps * k)); }
        last = ev[(size_t) (evN - 1)]; haveLast = true;
        return evN > 0;
    }
    float tap (double p) const
    {
        if (! (p >= (double) (head - (int64_t) buf.size() + 3)) || p > (double) (head - 3)) return 0.0f;
        const int64_t i = (int64_t) std::floor (p); const float t = (float) (p - (double) i);
        const float xm = buf[(size_t) ((i - 1) & mask)], x0 = buf[(size_t) (i & mask)], x1 = buf[(size_t) ((i + 1) & mask)], x2 = buf[(size_t) ((i + 2) & mask)];
        const float c1 = 0.5f * (x1 - xm), c2 = xm - 2.5f * x0 + 2 * x1 - 0.5f * x2, c3 = 0.5f * (x2 - xm) + 1.5f * (x0 - x1);
        return ((c3 * t + c2) * t + c1) * t + x0;
    }
    float sampleOf (const Seg& s, float u) const
    {
        if (s.omit) return 0.0f;
        const float uu = s.rev ? 1 - u : u;
        float x;
        if (s.ns > 1) { x = 0; for (int j = 0; j < s.ns; ++j) x += tap (s.st[j] + (double) (uu * s.ln[j])); x /= (float) s.ns; }
        else if (s.hN > 1)
        {
            x = 0; float w = 1;
            for (int h = 1; h <= s.hN; ++h) { float uh = (float) h * uu; uh -= std::floor (uh); x += w * tap (s.st[0] + (double) (uh * s.ln[0])); w *= s.hM; }
            x *= s.hNorm;
        }
        else x = tap (s.st[0] + (double) (uu * s.ln[0]));
        if (s.qexp != 1 && s.pk > 1e-9f) { const float v = x / s.pk; x = s.pk * (s.qexp == 2 ? v * std::abs (v) : v * v * v); }
        if (s.sub > 0 && s.lvl >= 0)
        {
            const float* t = tab[front].data() + s.lvl * (TN + 1);
            const float p = uu * TN; const int i = std::min (TN - 1, (int) p); const float f = p - (float) i;
            x += s.sub * (s.pk * (t[i] + (t[i + 1] - t[i]) * f) - x);
        }
        return x * s.sign;
    }
    float nextSample()
    {
        if (! playing)
        {
            if (evI >= evN && ! buildEvent())
            {   // nothing to play yet: silence (and any step into it smoothed)
                const float y = off; off *= offMul; if (std::abs (off) < 1e-7f) off = 0; lastY = y; return y;
            }
            const Seg& s0 = ev[(size_t) evI];
            repLeft = s0.reps; playing = true; junction = true;
            if (backReady) { front = 1 - front; backReady = false; }
            // a waveset played as it is reads whole samples (its start moves by under a sample, at a zero crossing): at
            // character 0 the output is then the input exactly, delayed
            if (s0.ns == 1 && s0.hN == 1 && ! s0.rev && s0.qexp == 1 && s0.sub <= 0 && std::abs (s0.outLen - s0.ln[0]) < 1e-3f)
                pos = std::ceil (s0.st[0]) - s0.st[0];
        }
        const Seg& s = ev[(size_t) evI];
        float y = sampleOf (s, (float) (pos / s.outLen));
        if (junction)
        {   // a step in value can only come from a cut (an end not at a zero crossing) on either side of the join
            junction = false;
            const float jump = lastY - y;
            const bool cutHere = s.rev ? s.cutB : s.cutA;
            if (declick && (prevCut || cutHere) && std::abs (jump) > 0.05f * std::max (s.pk, prevPk) + 1e-5f) off = jump;
            prevPk = s.pk; prevCut = s.omit ? false : (s.rev ? s.cutA : s.cutB);
        }
        y += off; off *= offMul; if (std::abs (off) < 1e-7f) off = 0;
        lastY = y;
        pos += 1;
        if (pos >= s.outLen)
        {
            pos -= s.outLen; if (! (pos >= 0 && pos < 1)) pos = 0;
            if (--repLeft > 0) junction = true;
            else { ++evI; playing = false; }
        }
        return y;
    }
    void render (float* L, float* R, int n) override
    {
        if (! corpus || corpus->ring.empty() || corpus->written <= 0 || n <= 0) { if (active) reset(); return; }
        if (lastW >= 0 && corpus->written < lastW) reset();   // (the corpus was cleared)
        active = true;
        for (int o = 0; o < n; o += kChunk)
        {
            const int m = std::min (kChunk, n - o);
            scan (m);
            for (int i = 0; i < m; ++i)
            {
                gain += (gainT - gain) * kGain;
                const float x = nextSample() * gain;
                oY = x - oX + oR * oY; oX = x;
                float v = oY;
                if (std::abs (v) > 2.0f) v = (v < 0 ? -1.0f : 1.0f) * (2.0f + 1.5f * std::tanh ((std::abs (v) - 2.0f) / 1.5f));
                L[o + i] += v; R[o + i] += v;
            }
            if (std::abs (oY) < 1e-25f) oY = 0;
        }
        if (! std::isfinite (oY) || ! std::isfinite (gain) || ! std::isfinite (lastY) || ! std::isfinite (dcY) || ! std::isfinite (inMs) || ! std::isfinite (off))
        {   // (never seen: a non-finite state starts again)
            dcX = dcY = 0; inMs = inPk = 0; std::fill (buf.begin(), buf.end(), 0.0f); reset();
        }
    }
};
