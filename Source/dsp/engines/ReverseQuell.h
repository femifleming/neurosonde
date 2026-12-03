// Neurosonde — reverse quell: everything Quell would take out of the input, and only that, as the source of a
// network-driven synthesis.
//
// Quell (~/poppsphere-bundle/quell/Source/Engine.h) is the user's resonance suppressor. Each hop it analyses the last N
// input samples, finds the bins that stand above their own smoothed spectral envelope, turns the excess into a per-bin
// reduction (soft knee x depth), smooths it across frequency (Detail) and in time (Attack / Release), and applies the
// gain g as a minimum-phase filter by overlap-add. Its Delta button plays what it removes: x - Quell(x), the filter
// 1 - H. QuellCore below is that processing, ported line by line (one channel, Normal quality, minimum phase), and this
// engine plays its delta: with the network's modulation neutral (setNeutral) the output IS input - Quell(input).
//
// The network then decides what is taken and how it sounds, through Quell's own controls:
//   character        -> Detail (0..10): selectivity. 0 broad, smooth cuts (wide bands of removed sound), 1 narrow, deep
//                       needles (only the sharpest partials). 0.5 = Quell's default 5.
//   flatness         -> Depth (Quell's 0..20 scale, 3.3..11.5 here): a tonal decode takes its resonances more completely,
//                       a noisy one only the strongest peaks. flatness 0.1 = Quell's default 5.
//   flux             -> Attack / Release (Quell's 0..10 scales, +-2 around its defaults 4 / 5): busy sound grips faster.
//   z[0..7]          -> Quell's depth curve, drawn with Quell's own Bell band shape: eight bells an octave apart
//                       (80 Hz .. 10 kHz, Q 0.7, +-6 dB): the latent decides which regions give up their resonances.
//   f0, harm, voicing-> a harmonic sieve on the same depth curve: resonances between the decoded pitch's harmonics are
//                       taken less (x0.35), those on them (weighted by the decoded harmonic distribution) a little more
//                       (up to x1.7); voiced decodes only. With keys or the network's own pitch, it picks the input's
//                       resonances that fit the played note.
//   mel              -> imprint: the removed resonances are re-weighted (+-18 dB) from the input's own envelope (power over
//                       each mel band's width, as the analyser measures it) to the decoded envelope (the shape only,
//                       through a minimum-phase filter folded into Quell's). A lucid network decodes the input's own
//                       envelope: then the weight is ~flat; dreaming, morphing or the tilt / warm notes move it.
//   loud, gate       -> the level: the removed sound (usually far below the input) is brought to the decoded loudness
//                       (-40..+30 dB, ~250 ms), never lifted off near-silence.
//   z (recall)       -> with no live input (listen off: the corpus stops) the engine feeds Quell remembered moments: the
//                       corpus unit nearest the decoded latent (or the last 2 s), crossfaded.
//
// Latency: Quell's own N (2048 samples at 44.1 / 48 kHz, 4096 at 88.2 / 96 kHz, 8192 at 176.4 / 192 kHz): the corpus is
// read at the live edge (the block just written), so nothing is added to it.
//
// Checked against Quell itself (its Engine.h, unmodified, built with JUCE): with setNeutral(true) the output nulls
// input - Quell(input) to -115..-146 dB re the input at 44.1 / 48 / 96 / 192 kHz, blocks of 1 to 4096 samples; QuellCore
// matches Quell's wet and delta to -106..-153 dB over its settings (soft / hard, depth 0.5..20, detail 0..10, attack /
// release 0..10). The Mac uses vDSP / vForce (Accelerate); Windows and Linux the SplitFFT below and plain loops
// (define NS_RQUELL_PORTABLE to run that path on the Mac).
//
// This header has no #includes and no namespace: it is included inside namespace ns::dsp in Synths.h, after every
// engine and helper (just before enum class Mode), and uses only what is defined there (Engine, Control, Corpus,
// RealFFT, envAt's mel mapping, dbToGain, kMel / kHarm / kZ).
#pragma once

/** Quell's processing (Engine.h), one channel, ported without JUCE: minimum phase, Normal quality (hop N/8), no
    sidechain, link / focus / tilts / mix / wet trim at their defaults. Everything is allocated in prepare().
    Two additions, both neutral by default (and then the arithmetic is Quell's): `curve`, Quell's per-bin depth curve
    (its bands' job), set by the caller; and `imprintDb` / `imprintAmt`, a per-bin weight folded into the filter as a
    second minimum-phase factor. */
struct QuellCore
{
    // ---- Quell's settings (Settings in Engine.h; defaults: the plug-in's parameter defaults, PluginProcessor.cpp:22-36)
    int mode = 0;                                       // 0 soft, 1 hard
    float depth = 5, detail = 5, attack = 4, release = 5, maxCut = 40;
    bool delta = true;                                  // true: what Quell removes (its Delta); false: Quell's output
    // ---- additions
    std::vector<float> curve;                           // depth curve per bin (Quell: depthCurve(); 1 = no bands)
    const float* imprintDb = nullptr;                   // per-bin target envelope, dB (power density); null = none
    float imprintAmt = 0;                               // 0..1
    float imprintRangeDb = 18;

    /** The real FFT off the Mac (Windows, Linux): the same transform, conventions and scaling as RealFFTPortable
        (Analysis.h: a complex FFT of N/2 points on the even / odd samples, then the real split), its complex FFT on split
        real / imaginary arrays, two radix-2 stages per pass: about 2.1x faster than RealFFTPortable, within 3e-7 of vDSP.
        (Quell needs six transforms of 2N every N/8 samples; with RealFFTPortable that alone was ~2.6 % of real time.) */
    struct SplitFFT
    {
        int N = 0, H = 0;
        std::vector<int> rev; std::vector<float> tw, xr, xi, wrr, wri;   // tw: per stage (len 2..H), half re then half im
        void init (int n)
        {
            N = n; H = n / 2;
            int bits = 0; while ((1 << bits) < H) ++bits;
            rev.assign ((size_t) H, 0);
            for (int i = 0; i < H; ++i) { int r = 0; for (int b = 0; b < bits; ++b) if (i & (1 << b)) r |= 1 << (bits - 1 - b); rev[(size_t) i] = r; }
            tw.clear(); tw.reserve ((size_t) 2 * H);
            for (int len = 2; len <= H; len <<= 1)
            {
                const int half = len / 2;
                for (int j = 0; j < half; ++j) tw.push_back ((float) std::cos (-2.0 * 3.14159265358979323846 * j / len));
                for (int j = 0; j < half; ++j) tw.push_back ((float) std::sin (-2.0 * 3.14159265358979323846 * j / len));
            }
            wrr.resize ((size_t) H); wri.resize ((size_t) H);
            for (int k = 0; k < H; ++k) { wrr[(size_t) k] = (float) std::cos (-2.0 * 3.14159265358979323846 * k / N); wri[(size_t) k] = (float) std::sin (-2.0 * 3.14159265358979323846 * k / N); }
            xr.assign ((size_t) H, 0.0f); xi.assign ((size_t) H, 0.0f);
        }
        /** in place on xr / xi (already in bit-reversed order); sign -1 forward, +1 inverse, unscaled. Radix-2 DIT, two
            stages at a time (radix 2^2: half the passes over memory), a single radix-2 stage first when log2(H) is odd. */
        void cfft (bool inverse)
        {
            float* __restrict re = xr.data(); float* __restrict im = xi.data();
            const float sg = inverse ? -1.0f : 1.0f;
            int lenDone = 1;                                     // butterflies of this length are done
            int stages = 0; while ((1 << stages) < H) ++stages;
            if (stages & 1)
            {
                for (int i = 0; i < H; i += 2)
                {
                    const float ar = re[i], ai = im[i], br = re[i + 1], bi = im[i + 1];
                    re[i] = ar + br; im[i] = ai + bi; re[i + 1] = ar - br; im[i + 1] = ai - bi;
                }
                lenDone = 2;
            }
            if (lenDone == 1 && H >= 4)
            {
                // the first radix-4 pass: every twiddle is 1 (and -i / +i)
                for (int i = 0; i < H; i += 4)
                {
                    const float b0r = re[i] + re[i + 1], b0i = im[i] + im[i + 1], b1r = re[i] - re[i + 1], b1i = im[i] - im[i + 1];
                    const float b2r = re[i + 2] + re[i + 3], b2i = im[i + 2] + im[i + 3], b3r = re[i + 2] - re[i + 3], b3i = im[i + 2] - im[i + 3];
                    const float u3r = sg * b3i, u3i = -sg * b3r;
                    re[i] = b0r + b2r; im[i] = b0i + b2i; re[i + 2] = b0r - b2r; im[i + 2] = b0i - b2i;
                    re[i + 1] = b1r + u3r; im[i + 1] = b1i + u3i; re[i + 3] = b1r - u3r; im[i + 3] = b1i - u3i;
                }
                lenDone = 4;
            }
            while (lenDone < H)
            {
                const int h = lenDone, len4 = 4 * h;
                // twiddles: w1 = W_{2h}^j (stage of length 2h), w2 = W_{4h}^j (stage of length 4h); w3 = W_{4h}^{j+h} = -i w2 (forward)
                const float* __restrict w1r = twFor (2 * h); const float* __restrict w1i = w1r + h;
                const float* __restrict w2r = twFor (4 * h); const float* __restrict w2i = w2r + 2 * h;
                for (int i = 0; i < H; i += len4)
                {
                    float* __restrict r0 = re + i; float* __restrict i0 = im + i;
                    float* __restrict r1 = r0 + h; float* __restrict i1 = i0 + h;
                    float* __restrict r2 = r0 + 2 * h; float* __restrict i2 = i0 + 2 * h;
                    float* __restrict r3 = r0 + 3 * h; float* __restrict i3 = i0 + 3 * h;
                    for (int j = 0; j < h; ++j)
                    {
                        const float c1 = w1r[j], s1 = sg * w1i[j], c2 = w2r[j], s2 = sg * w2i[j];
                        // stage 2h: (a0, a1), (a2, a3)
                        const float t1r = r1[j] * c1 - i1[j] * s1, t1i = r1[j] * s1 + i1[j] * c1;
                        const float t3r = r3[j] * c1 - i3[j] * s1, t3i = r3[j] * s1 + i3[j] * c1;
                        const float b0r = r0[j] + t1r, b0i = i0[j] + t1i, b1r = r0[j] - t1r, b1i = i0[j] - t1i;
                        const float b2r = r2[j] + t3r, b2i = i2[j] + t3i, b3r = r2[j] - t3r, b3i = i2[j] - t3i;
                        // stage 4h: (b0, b2) with w2, (b1, b3) with w3 = w2 * W_{4h}^h (-i forward, +i inverse)
                        const float u2r = b2r * c2 - b2i * s2, u2i = b2r * s2 + b2i * c2;
                        const float v3r = b3r * c2 - b3i * s2, v3i = b3r * s2 + b3i * c2;
                        const float u3r = sg * v3i, u3i = -sg * v3r;    // x (-i) forward: (a + ib)(-i) = b - ia
                        r0[j] = b0r + u2r; i0[j] = b0i + u2i; r2[j] = b0r - u2r; i2[j] = b0i - u2i;
                        r1[j] = b1r + u3r; i1[j] = b1i + u3i; r3[j] = b1r - u3r; i3[j] = b1i - u3i;
                    }
                }
                lenDone *= 4;
            }
        }
        const float* twFor (int len) const   // the stage of this length: half cosines, then half sines
        {
            size_t off = 0; for (int l = 2; l < len; l <<= 1) off += (size_t) l;
            return tw.data() + off;
        }
        void forward (const float* x, std::complex<float>* X)
        {
            for (int n = 0; n < H; ++n) { const int r = rev[(size_t) n]; xr[(size_t) r] = x[2 * n]; xi[(size_t) r] = x[2 * n + 1]; }
            cfft (false);
            // the real split: X[k] = even + W^k odd, even = (z[k] + conj z[H-k]) / 2, odd = -i (z[k] - conj z[H-k]) / 2
            X[0] = { xr[0] + xi[0], 0.0f }; X[H] = { xr[0] - xi[0], 0.0f };
            const float* __restrict zr = xr.data(); const float* __restrict zi = xi.data();
            const float* __restrict cw = wrr.data(); const float* __restrict sw = wri.data();
            for (int k = 1; k < H; ++k)
            {
                const float ar = zr[k], ai = zi[k], br = zr[H - k], bi = -zi[H - k];
                const float er = 0.5f * (ar + br), ei = 0.5f * (ai + bi), orr = 0.5f * (ai - bi), oi = -0.5f * (ar - br);
                X[k] = { er + cw[k] * orr - sw[k] * oi, ei + cw[k] * oi + sw[k] * orr };
            }
        }
        void inverse (const std::complex<float>* X, float* x)
        {
            {   // k = 0: DC and Nyquist (their imaginary parts ignored, as vDSP does)
                const float ar = X[0].real(), br = X[H].real();
                xr[0] = ar + br; xi[0] = ar - br;   // even = a + b, odd = (a - b) * conj (W^0) = a - b, z = even + i odd
            }
            for (int k = 1; k < H; ++k)
            {
                const float ar = X[k].real(), ai = X[k].imag(), br = X[H - k].real(), bi = -X[H - k].imag();
                const float er = ar + br, ei = ai + bi, dr = ar - br, di = ai - bi;
                const float cr = wrr[(size_t) k], ci = -wri[(size_t) k];
                const float orr = dr * cr - di * ci, oi = dr * ci + di * cr;
                const int r = rev[(size_t) k];
                xr[(size_t) r] = er - oi; xi[(size_t) r] = ei + orr;
            }
            cfft (true);
            const float s = 0.5f / (float) H;
            for (int n = 0; n < H; ++n) { x[2 * n] = xr[(size_t) n] * s; x[2 * n + 1] = xi[(size_t) n] * s; }
        }
    };

    int n = 2048, M = 4096, bins = 2049, hop = 256;
    double sr = 48000;
    bool due = false;                                   // a hop is complete: call runFrame() (after the sample's output)

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        n = sr <= 50000.0 ? 2048 : sr <= 100000.0 ? 4096 : 8192;      // Engine.h:164
        M = n * 2; bins = n + 1; hop = n / 8;                         // Normal quality (Engine.h:227)
        if (fft.N != M) fft.init (M);                                 // (a re-prepare at the same rate allocates nothing)
        win.resize ((size_t) n);
        for (int i = 0; i < n; ++i) win[(size_t) i] = 0.5f - 0.5f * std::cos (6.28318530717958647692f * ((float) i + 0.5f) / (float) n);
        freq.resize ((size_t) bins); baseA.resize ((size_t) bins); baseR.resize ((size_t) bins);
        for (int k = 0; k < bins; ++k)
        {
            freq[(size_t) k] = (float) (k * sr / M);
            const float f = std::clamp (freq[(size_t) k], 30.0f, 20000.0f);
            baseA[(size_t) k] = std::pow (1000.0f / f, 0.35f); baseR[(size_t) k] = std::pow (1000.0f / f, 0.3f);
        }
        for (auto* v : { &L, &tmp, &tmp2, &R, &lg, &lw, &envA, &envB, &wDb, &va, &vb, &vs, &vc, &pw }) v->assign ((size_t) bins, 0.0f);
        curve.assign ((size_t) bins, 1.0f);
        envHi.assign ((size_t) bins, 1); smHi.assign ((size_t) bins, 0); impHi.assign ((size_t) bins, 1); prefix.assign ((size_t) bins + 1, 0.0);
        invW.assign ((size_t) bins + 1, 0.0); for (int w = 1; w <= bins; ++w) invW[(size_t) w] = 1.0 / (double) w;
        {   // the analyser's mel bands (64, 30 Hz .. 16 kHz): two boxes of half a band's half-width each make its triangle
            const double mLo = hzToMel (30.0f), mHi = hzToMel ((float) std::min (16000.0, sr * 0.48)), dm = (mHi - mLo) / (kMel + 1);
            for (int k = 0; k < bins; ++k)
            {
                const double f = std::min ((double) k * sr / M, (double) melToHz ((float) mHi));
                const double halfBaseHz = dm * (700.0 + f) * 2.302585093 / 2595.0;
                impHi[(size_t) k] = std::clamp ((int) std::lround (0.5 * halfBaseHz * M / sr), 1, bins - 1);
            }
        }
        uw.assign ((size_t) bins, 0.0f);
        impLo = std::max (1, (int) (40.0 * M / sr)); impTop = std::min (bins - 1, (int) (std::min (16000.0, 0.45 * sr) * M / sr));
        for (int k = 0; k < bins; ++k) uw[(size_t) k] = 1.0f / (700.0f + freq[(size_t) k]);   // equal weight per mel
        ring.assign ((size_t) n, 0.0f); outAcc.assign ((size_t) (M + n), 0.0f);
        fr.assign ((size_t) M, 0.0f); tw.assign ((size_t) M, 0.0f);
        X.assign ((size_t) bins, {}); C.assign ((size_t) bins, {}); F.assign ((size_t) bins, {}); Wm.assign ((size_t) bins, {});
        builtDetail = -1; builtMode = -1;
        reset();
    }
    void reset()
    {
        std::fill (R.begin(), R.end(), 0.0f); std::fill (ring.begin(), ring.end(), 0.0f); std::fill (outAcc.begin(), outAcc.end(), 0.0f);
        std::fill (wDb.begin(), wDb.end(), 0.0f); weighted = false;
        ringPos = 0; sinceHop = 0; accPos = 0; due = false;
    }
    int latency() const { return n; }                   // Engine.h:222 (minimum phase)

    /** one input sample in, one output sample out (Engine::process, one channel). When `due` is set the caller runs
        runFrame() before the next sample, exactly where Quell runs frame(). */
    float push (float x)
    {
        ring[(size_t) ringPos] = x;
        if (++ringPos == n) ringPos = 0;
        float& a = outAcc[(size_t) accPos];
        const float y = a; a = 0.0f;
        if (++accPos == M + n) accPos = 0;
        if (++sinceHop >= hop) { sinceHop = 0; due = true; }
        return y;
    }

    /** Engine::frame() for one channel (link has nothing to blend with) */
    void runFrame()
    {
        due = false;
        if (builtDetail != detail || builtMode != mode) buildTables();
        const float norm = 4.0f / (float) n;  // full-scale sine -> 1.0
        const float hopSec = (float) hop / (float) sr;
        // 1. analyse (loadFrame: the last n samples, oldest first, windowed, zero-padded to M)
        for (int i = 0, j = ringPos; i < n; ++i, j = j + 1 == n ? 0 : j + 1) fr[(size_t) i] = ring[(size_t) j] * win[(size_t) i];
        std::fill (fr.begin() + n, fr.end(), 0.0f);
        fft.forward (fr.data(), X.data());
        // 2. level per bin (powerOf, link)
        for (int k = 0; k < bins; ++k)
        {
            const float re = X[(size_t) k].real() * norm, im = X[(size_t) k].imag() * norm;
            va[(size_t) k] = re * re + im * im + 1.0e-12f;
        }
        std::copy (va.begin(), va.end(), pw.begin());
        vlog10 (L.data(), va.data(), bins);
        for (int k = 0; k < bins; ++k) L[(size_t) k] *= 10.0f;
        // 3. spectral envelope (two passes of a log-width box) and the excess above it
        smooth (L, tmp, envHi);
        smooth (tmp, tmp2, envHi);
        const float depthN = depth / 10.0f;
        for (int k = 0; k < bins; ++k)
        {
            const float ex = L[(size_t) k] - tmp2[(size_t) k];
            float r;
            if (mode == 0)
            {
                const float x = ex - 2.5f;
                const float knee = x > 3.0f ? x : x < -3.0f ? 0.0f : (x + 3.0f) * (x + 3.0f) / 12.0f;
                r = knee * depthN * 1.1f;
            }
            else
            {
                const float thr = -18.0f - depth * 3.6f;
                const float over = std::max (0.0f, L[(size_t) k] - thr);
                const float peak = std::clamp ((ex + 4.0f) / 10.0f, 0.0f, 1.0f);
                const float ratio = 1.0f + depth * 0.7f;
                r = over * (1.0f - 1.0f / ratio) * peak;
            }
            if (L[(size_t) k] < -110.0f) r = 0.0f;
            tmp[(size_t) k] = r;
        }
        // 4. Detail: width of the cuts
        smooth (tmp, tmp2, smHi);
        smooth (tmp2, tmp, smHi);
        // 5. time: attack / release per bin (the time constants of buildTables, Engine.h:305-312)
        const float ka = 0.0006f * std::pow (2.0f, attack * 0.75f), kr = 0.006f * std::pow (2.0f, release * 0.72f);
        const bool slow = mode == 0 && detail > 6.0f;
        const float fa = 1.0f + (detail - 6.0f) * 0.12f, frl = 1.0f + (detail - 6.0f) * 0.08f;
        for (int k = 0; k < bins; ++k)
        {
            float t;
            if (tmp[(size_t) k] > R[(size_t) k]) { t = ka * baseA[(size_t) k]; if (slow) t *= fa; }
            else                                 { t = kr * baseR[(size_t) k]; if (slow) t *= frl; }
            va[(size_t) k] = -hopSec / t;
        }
        vexp (va.data(), va.data(), bins);
        for (int k = 0; k < bins; ++k)
        {
            const float target = tmp[(size_t) k];
            float& r = R[(size_t) k];
            r += (target - r) * (1.0f - va[(size_t) k]);
            if (! (r > 1.0e-20f)) r = 0.0f;                 // (denormals; and a non-finite r starts again)
        }
        // 6. depth curve, max cut, gain: log of the gain magnitude (mix 1, wet trim 0: gainMag = g = 10^(-rr/20) >= 0.01)
        for (int k = 0; k < bins; ++k)
        {
            const float rr = std::min (maxCut, R[(size_t) k] * curve[(size_t) k]);
            lg[(size_t) k] = std::max (-11.5129255f, -rr * 0.115129255f);   // = log (max (1e-5, 10^(-rr/20)))
        }
        // (addition) imprint weight: the input's own envelope (a third of an octave) moved onto the target's shape
        const bool freshW = imprintWeights (hopSec);
        // 7. the filter (minimum phase via the folded real cepstrum), its response windowed to n, applied by overlap-add
        if (weighted)
        {
            // W·(1 - H) = Wmin - (W·G)min: both minimum phase (logs add, the cepstrum is linear); the same W in both
            for (int k = 0; k < bins; ++k) lg[(size_t) k] += lw[(size_t) k];
            if (freshW) minPhase (lw, Wm);
            minPhase (lg, F);
            if (delta) for (int k = 0; k < bins; ++k) F[(size_t) k] = { Wm[(size_t) k].real() - F[(size_t) k].real(), Wm[(size_t) k].imag() - F[(size_t) k].imag() };
        }
        else
        {
            minPhase (lg, F);
            if (delta) for (int k = 0; k < bins; ++k) F[(size_t) k] = { 1.0f - F[(size_t) k].real(), -F[(size_t) k].imag() };
        }
        irWindowAndBack();
        applyFilter();
    }

private:
    void buildTables()
    {
        // Engine.h:294-303 (tilts 0: tiltScale = 1)
        const float d = std::clamp (detail / 10.0f * 1.0f, 0.0f, 1.0f);
        const float l12 = std::log2 (1.2f), l022 = std::log2 (0.22f), l05 = std::log2 (0.5f), l60 = std::log2 (1.0f / 60.0f);
        const float envOct = std::pow (2.0f, l12 + d * (l022 - l12));
        const float smOct = std::pow (2.0f, l05 + d * (l60 - l05));
        const float eF = std::pow (2.0f, envOct * 0.5f) - 1.0f, sF = std::pow (2.0f, smOct * 0.5f) - 1.0f;
        for (int k = 0; k < bins; ++k)
        {
            envHi[(size_t) k] = std::clamp ((int) std::round ((float) k * eF + 2.0f), 1, bins - 1);
            smHi[(size_t) k] = std::clamp ((int) std::round ((float) k * sF * (mode == 1 ? 0.8f : 1.0f)), 0, bins - 1);
        }
        builtDetail = detail; builtMode = mode;
    }
    // centred moving average with per-bin half widths (prefix sums), Engine.h:321
    void smooth (const std::vector<float>& in, std::vector<float>& out, const std::vector<int>& half)
    {
        prefix[0] = 0.0;
        for (int k = 0; k < bins; ++k) prefix[(size_t) k + 1] = prefix[(size_t) k] + in[(size_t) k];
        for (int k = 0; k < bins; ++k)
        {
            const int h = half[(size_t) k], a = std::max (0, k - h), b = std::min (bins, k + h + 1);
            out[(size_t) k] = (float) ((prefix[(size_t) b] - prefix[(size_t) a]) * invW[(size_t) (b - a)]);   // (/ (b - a))
        }
    }
    /** log magnitude (bins) -> the minimum-phase spectrum with that magnitude (Engine.h:460-475) */
    void minPhase (const std::vector<float>& logMag, std::vector<std::complex<float>>& out)
    {
        for (int k = 0; k < bins; ++k) C[(size_t) k] = { logMag[(size_t) k], 0.0f };
        fft.inverse (C.data(), tw.data());
        // fold: c[0], 2c[1..M/2-1], c[M/2], 0
        for (int i = 1; i < M / 2; ++i) tw[(size_t) i] *= 2.0f;
        for (int i = M / 2 + 1; i < M; ++i) tw[(size_t) i] = 0.0f;
        fft.forward (tw.data(), C.data());
        for (int k = 0; k < bins; ++k) { va[(size_t) k] = C[(size_t) k].real(); vb[(size_t) k] = C[(size_t) k].imag(); }
        vexp (va.data(), va.data(), bins);
        vsincos (vs.data(), vc.data(), vb.data(), bins);
        for (int k = 0; k < bins; ++k) out[(size_t) k] = { va[(size_t) k] * vc[(size_t) k], va[(size_t) k] * vs[(size_t) k] };
    }
    // vector maths: Accelerate's vForce on the Mac (as Analysis.h uses vDSP), the plain loop elsewhere
    // (NS_RQUELL_PORTABLE: the Windows / Linux path on the Mac too, for testing)
    static void vexp (float* y, const float* x, int n)
    {
#if defined(__APPLE__) && ! defined(NS_RQUELL_PORTABLE)
        vvexpf (y, x, &n);
#else
        for (int i = 0; i < n; ++i) y[i] = std::exp (x[i]);
#endif
    }
    static void vlog10 (float* y, const float* x, int n)
    {
#if defined(__APPLE__) && ! defined(NS_RQUELL_PORTABLE)
        vvlog10f (y, x, &n);
#else
        for (int i = 0; i < n; ++i) y[i] = std::log10 (x[i]);
#endif
    }
    static void vsincos (float* s, float* c, const float* x, int n)
    {
#if defined(__APPLE__) && ! defined(NS_RQUELL_PORTABLE)
        vvsincosf (s, c, x, &n);
#else
        for (int i = 0; i < n; ++i) { s[i] = std::sin (x[i]); c[i] = std::cos (x[i]); }
#endif
    }
    /** the impulse response limited to [0, n) with a raised-cosine taper over its last quarter (Engine.h:480-510) */
    void irWindowAndBack()
    {
        fft.inverse (F.data(), tw.data());
        const int len = n, taper = len / 4;
        for (int i = 0; i < len; ++i)
            if (i > len - taper) tw[(size_t) i] *= 0.5f + 0.5f * std::cos (3.14159265358979323846f * (float) (i - (len - taper)) / (float) taper);
        std::fill (tw.begin() + n, tw.end(), 0.0f);
        fft.forward (tw.data(), F.data());
    }
    /** Engine.h:512-529: frame spectrum x filter, inverse, overlap-add (no synthesis window: Hann at hop N/8 sums to 4) */
    void applyFilter()
    {
        const float olaNorm = 2.0f * (float) hop / (float) n;
        for (int k = 0; k < bins; ++k)
        {
            const float a = X[(size_t) k].real(), b = X[(size_t) k].imag(), fr0 = F[(size_t) k].real(), fi = F[(size_t) k].imag();
            C[(size_t) k] = { (a * fr0 - b * fi) * olaNorm, (a * fi + b * fr0) * olaNorm };
        }
        fft.inverse (C.data(), tw.data());
        const int total = M + n;
        const int first = std::min (M, total - accPos);
        for (int i = 0; i < first; ++i) outAcc[(size_t) (accPos + i)] += tw[(size_t) i];
        for (int i = first; i < M; ++i) outAcc[(size_t) (accPos + i - total)] += tw[(size_t) i];
    }
    /** (addition) per-bin weight in dB, from the target envelope against the input's own (a third of an octave, two
        passes), the mean difference taken out (the shape moves, not the level), bounded, gliding (~25 ms). */
    bool imprintWeights (float hopSec)
    {
        bool on = imprintDb != nullptr && imprintAmt > 0.0f;
        if (! on && ! weighted) return false;
        if ((++impFrame & 1) != 0 && weighted) return false;   // (the weight moves every second frame, ~10 ms: held, both factors share it)
        const float a = 1.0f - std::exp (-2.0f * hopSec / 0.025f);
        float target = 0.0f;
        if (on)
        {
            // the input's envelope as the mel bands see it: power averaged over a band's width (a dB average would sit
            // under every peak, and a lucid network's envelope, which sums power, would then pull the resonances up)
            smooth (pw, envA, impHi); smooth (envA, envB, impHi);
            vlog10 (envB.data(), envB.data(), bins);
            for (auto& v : envB) v *= 10.0f;
            float mx = -300.0f; for (int k = impLo; k <= impTop; ++k) mx = std::max (mx, envB[(size_t) k]);
            double s = 0, w = 0;
            for (int k = impLo; k <= impTop; ++k)
                if (envB[(size_t) k] > mx - 70.0f && envB[(size_t) k] > -110.0f) { s += (double) uw[(size_t) k] * (imprintDb[k] - envB[(size_t) k]); w += uw[(size_t) k]; }
            if (w > 0)
            {
                const float mean = (float) (s / w), amt = std::clamp (imprintAmt, 0.0f, 1.0f);
                float big = 0.0f;
                for (int k = 0; k < bins; ++k)
                {
                    const int kk = std::clamp (k, impLo, impTop);   // (outside 40 Hz .. 16 kHz: the edge's weight)
                    float t = (imprintDb[kk] - envB[(size_t) kk] - mean) * amt;
                    if (! std::isfinite (t)) t = 0.0f;
                    t = std::clamp (t, -imprintRangeDb, imprintRangeDb);
                    wDb[(size_t) k] += (t - wDb[(size_t) k]) * a;
                    big = std::max (big, std::abs (wDb[(size_t) k]));
                    lw[(size_t) k] = wDb[(size_t) k] * 0.115129255f;     // dB -> natural log of the magnitude
                }
                weighted = big > 1.0e-3f;
                if (! weighted) std::fill (lw.begin(), lw.end(), 0.0f);
                return true;
            }
        }
        // off (or nothing to measure): the weight glides back to flat, then the plain Quell path takes over
        float big = 0.0f;
        for (int k = 0; k < bins; ++k) { wDb[(size_t) k] += (target - wDb[(size_t) k]) * a; big = std::max (big, std::abs (wDb[(size_t) k])); lw[(size_t) k] = wDb[(size_t) k] * 0.115129255f; }
        if (big < 1.0e-3f) { std::fill (wDb.begin(), wDb.end(), 0.0f); std::fill (lw.begin(), lw.end(), 0.0f); weighted = false; }
        else weighted = true;
        return true;
    }

#if defined(__APPLE__) && ! defined(NS_RQUELL_PORTABLE)
    RealFFT fft;                                        // vDSP (Analysis.h)
#else
    SplitFFT fft;
#endif
    std::vector<float> win, freq, baseA, baseR, L, tmp, tmp2, R, lg, lw, envA, envB, wDb, uw, ring, outAcc, fr, tw, va, vb, vs, vc, pw;
    std::vector<int> envHi, smHi, impHi; std::vector<double> prefix, invW;
    std::vector<std::complex<float>> X, C, F, Wm;
    int ringPos = 0, sinceHop = 0, accPos = 0, impLo = 1, impTop = 1, builtMode = -1; unsigned impFrame = 0;
    float builtDetail = -1;
    bool weighted = false;
};

// ---------------------------------------------------------------------------------------------------------------
/** reverse quell: the live input (the corpus' newest samples) through QuellCore's delta, its parameters set by the
    network every hop. See the top of this file for the mapping. */
struct ReverseQuellEngine : Engine
{
    Corpus* corpus = nullptr;
    QuellCore q;
    // telemetry (audio thread): the removed sound's level before the make-up gain, and the gain applied (dB)
    float removedDb = -120, makeupDb = 0;
    bool live = false;                                  // reading the live edge (false: recalling memory, or silent)

    void prepare (float s) override
    {
        Engine::prepare (s);
        q.prepare (s);
        const int B = q.bins;
        curveT.assign ((size_t) B, 1.0f); edecDb.assign ((size_t) B, 0.0f); melPos.assign ((size_t) B, 0.0f); bwDb.assign ((size_t) B, 0.0f);
        bellA.assign ((size_t) kBells * B, 0.0f); bellR2.assign ((size_t) kBells * B, 0.0f);
        // the decoded envelope per Quell bin: envAt's mel position, and the mel band's width in the analyser's bins (its
        // dB are band sums; Quell's are per bin: a wide band at 8 kHz reads ~11 dB more than a 100 Hz one for white noise)
        const float mLo = hzToMel (30.0f), mHi = hzToMel (std::min (16000.0f, sr * 0.48f)), dm = (mHi - mLo) / (kMel + 1);
        const float anaBinHz = sr / 2048.0f;
        for (int k = 0; k < B; ++k)
        {
            const float hz = (float) k * sr / (float) q.M;
            melPos[(size_t) k] = (hzToMel (std::max (30.0f, hz)) - mLo) / (mHi - mLo) * (kMel + 1) - 1;
            const float fc = std::min (hz, melToHz (mHi));
            const float areaHz = dm * (700.0f + fc) * 2.302585093f / 2595.0f;
            bwDb[(size_t) k] = 10.0f * std::log10 (std::max (1.0f, areaHz / anaBinHz));
            for (int b = 0; b < kBells; ++b)
            {
                const float r = std::max (1.0f, hz) / bellHz (b), r2 = r * r;
                bellA[(size_t) (b * B + k)] = (1.0f - r2) * (1.0f - r2); bellR2[(size_t) (b * B + k)] = r2;
            }
        }
        fadeLen = std::max (16, (int) std::lround (0.01 * s));
        {   // glides: Quell's parameters ~50 ms and the depth curve ~30 ms (per Quell frame), the level ~30 ms (per sample)
            const float hopSec = (float) q.hop / s;
            aP = 1.0f - std::exp (-hopSec / 0.05f); aC = 1.0f - std::exp (-hopSec / 0.03f); aG = 1.0f - std::exp (-1.0f / (0.03f * s));
        }
        fadeTab.resize ((size_t) fadeLen);
        for (int i = 0; i < fadeLen; ++i) fadeTab[(size_t) i] = std::sin (1.5707963268f * ((float) i + 0.5f) / (float) fadeLen);
        reset();
    }
    void reset()
    {
        q.reset();
        active = false; live = false; fadeLeft = 0; aDead = false; headA = headB = 0; iA = iB = 0; segEnd = 0; lastW = 0;
        levelMs = 0; levelSet = false; levelAcc = 0; levelN = 0; gain = 0; makeupDb = 0; makeupT = 0; removedDb = -120;
        pDepth = depthT; pDetail = detailT; pAttack = attackT; pRelease = releaseT; pImprint = imprintT;
        if (! q.curve.empty()) std::copy (curveT.begin(), curveT.end(), q.curve.begin());
        if (neutral) applyNeutral();
    }

    /** test hook: true = the network's modulation off. Quell's defaults (soft, depth 5, detail 5, attack 4, release
        5, max cut 40, no bands), no imprint, unity level: render() then gives exactly input - Quell(input) (the corpus'
        newest samples), delayed by latency(). */
    void setNeutral (bool on) { neutral = on; if (on) applyNeutral(); }
    int latency() const { return q.n; }

    void setControl (const Control& c, float character) override
    {
        for (int j = 0; j < kZ; ++j) zNow[j] = std::isfinite (c.z[j]) ? c.z[j] : 0.0f;
        if (neutral) return;
        auto fin = [] (float v, float def) { return std::isfinite (v) ? v : def; };
        const float ch = std::clamp (fin (character, 0.5f), 0.0f, 1.0f);
        detailT = 10.0f * ch;
        const float lf = std::clamp (std::log10 (std::max (1.0e-4f, fin (c.flatness, 0.1f))), -3.0f, 0.0f);
        depthT = std::clamp (5.0f * std::exp2 (-0.6f * (lf + 1.0f)), 1.25f, 20.0f);   // flatness 0.1 -> 5, 0.01 -> 7.6, 0.001 -> 11.5, 1 -> 3.3
        const float sp = std::clamp (0.75f * std::log2 (std::max (0.05f, fin (c.flux, 1.0f))), -2.0f, 2.0f);
        attackT = 4.0f - sp; releaseT = 5.0f - sp;
        // the depth curve: eight Quell bells from the latent (Engine.h bandAt, Bell: the RBJ analog peaking magnitude;
        // depthCurve sums their dB = multiplies sqrt(num/den)), times the harmonic sieve of the decoded pitch
        float Ab[kBells];
        for (int b = 0; b < kBells; ++b)
        {
            const float gdb = 6.0f * std::tanh (0.5f * zNow[b]);
            const float A = std::pow (10.0f, gdb / 40.0f), Q = kBellQ;
            Ab[b] = A / Q; Ab[b] *= Ab[b];                     // (A/Q)^2 for num; den uses 1/(A Q)^2
            bellDen[b] = 1.0f / (A * Q * A * Q);
        }
        const float v = std::clamp ((fin (c.voicing, 0.0f) - 0.2f) / 0.6f, 0.0f, 1.0f);
        const float f0 = std::clamp (fin (c.f0, 220.0f), 25.0f, 4000.0f);
        float hmax = 0; for (int h = 0; h < kHarm; ++h) hmax = std::max (hmax, fin (c.harm[h], 0.0f));
        for (int h = 0; h < kHarm; ++h) hw[h] = hmax > 0 ? std::clamp (1.0f + 20.0f * std::log10 (std::max (1.0e-6f, fin (c.harm[h], 0.0f) / hmax)) / 40.0f, 0.0f, 1.0f) : 0.0f;
        const float sieve = f0 >= 40.0f ? 1.5f * v : 0.0f, invF0 = 1.0f / f0;
        // (a bell round each harmonic, half height at 0.12 harmonic, never narrower than 1.5 of Quell's bins)
        const float wH = std::max (0.12f, 1.5f * sr / (float) q.M * invF0), gK = 1.0f / (wH * wH);
        const int B = q.bins;
        for (int k = 0; k < B; ++k)
        {
            double num = 1.0, den = 1.0;   // (a product of eight ratios: one division; double holds r^32 at 16 kHz / 80 Hz)
            for (int b = 0; b < kBells; ++b)
            {
                const double a = bellA[(size_t) (b * B + k)], r2 = bellR2[(size_t) (b * B + k)];
                num *= a + r2 * Ab[b]; den *= a + r2 * bellDen[b];
            }
            float cv = (float) std::sqrt (num / den);
            if (sieve > 0)
            {
                const float h = (float) k * sr / (float) q.M * invF0, m = std::floor (h + 0.5f), d = h - m;
                const int mi = (int) m;
                // on the grid at most x1.7 deeper (more would run every partial into Quell's max cut, and Detail would have
                // nothing left to choose), off it x0.35
                const float u = d * d * gK;   // a bell of half height at wH: 1 / (1 + (d / wH)^4)
                if (mi <= kHarm) cv *= std::exp2 (sieve * (1.5f * (mi >= 1 ? hw[mi - 1] : 0.0f) / (1.0f + u * u) - 1.0f));
            }
            curveT[(size_t) k] = std::isfinite (cv) ? std::clamp (cv, 0.0f, 8.0f) : 1.0f;
        }
        // imprint: the decoded envelope per Quell bin, as power density (dB per analyser bin)
        for (int k = 0; k < B; ++k)
        {
            const float pos = melPos[(size_t) k];
            float db;
            if (pos <= 0) db = c.mel[0];
            else if (pos >= kMel - 1) db = c.mel[kMel - 1] - 6 * (pos - (kMel - 1));
            else { const int i = (int) pos; const float f = pos - i; db = c.mel[i] * (1 - f) + c.mel[i + 1] * f; }
            edecDb[(size_t) k] = fin (db, -80.0f) - bwDb[(size_t) k];
        }
        imprintT = 1.0f;
        loudT = std::clamp (fin (c.loud, -60.0f), -100.0f, 6.0f); gateT = std::clamp (fin (c.gate, 1.0f), 0.0f, 1.0f);
    }

    void render (float* outL, float* outR, int n) override
    {
        if (! corpus || corpus->ring.empty() || corpus->written <= 0 || n <= 0)
        {
            if (active) reset();                         // (an emptied corpus: silent, and starts afresh)
            return;
        }
        const int64_t W = corpus->written, N = (int64_t) corpus->ring.size();
        ringN = N;
        if (! active)
        {
            active = true; q.reset(); live = true; lastW = W; fadeLeft = 0; aDead = false;
            headA = W - n; iA = ringIndex (headA);       // the stream starts here: from its beginning, as Quell would
            if (W > n) beginFade (W - n, true);           // memory already there: fade in from silence
        }
        else if (W != lastW)
        {
            const int64_t moved = W - lastW; lastW = W;
            if (! live || (fadeLeft > 0 ? headB : headA) != W - n)
            {
                // off the live edge (memory recall, a file chunk written at once, a gap): back to it. After a gap of
                // more than a second (the layer was off) the old frames are stale: start Quell again
                if (moved > n + (int64_t) sr) { q.reset(); fadeLeft = 0; headA = W - n; iA = ringIndex (headA); aDead = true; beginFade (W - n, true); }
                else beginFade (W - n, aDead || headA >= W);
                live = true;
            }
        }
        for (int i = 0; i < n; ++i)
        {
            if (fadeLeft == 0)
            {
                if (live) { if (headA >= W) { live = false; recall (W, N, true); } }
                else if (headA >= segEnd - fadeLen) recall (W, N, false);
            }
            float x = aDead ? 0.0f : tap (headA, iA, W, N);
            ++headA; if (++iA == (size_t) N) iA = 0;
            if (fadeLeft > 0)
            {
                const float b = tap (headB, iB, W, N);
                ++headB; if (++iB == (size_t) N) iB = 0;
                const int j = fadeLen - fadeLeft;
                x = x * fadeTab[(size_t) (fadeLen - 1 - j)] + b * fadeTab[(size_t) j];
                if (--fadeLeft == 0) { headA = headB; iA = iB; aDead = false; }
            }
            if (! (std::abs (x) > 1.0e-20f)) x = 0.0f;   // (denormals, NaN)
            float y = q.push (x);
            if (q.due)
            {
                if (! neutral) modulate();
                q.runFrame();
            }
            if (! std::isfinite (y)) { y = 0.0f; q.reset(); }
            levelAcc += (double) y * y;
            gain += (gainT - gain) * aG;
            float s = y * gain;
            // safety: transparent to |2|, then a soft knee to 3.9 (|sample| never above 4)
            const float as = std::abs (s);
            if (as > 2.0f) s = std::copysign (2.0f + 1.9f * std::tanh ((as - 2.0f) / 1.9f), s);
            outL[i] += s; outR[i] += s;
        }
        // the level: the removed sound brought to the decoded loudness (~250 ms), never lifted off near-silence
        // (measured over at least 64 samples: tiny blocks are gathered)
        levelN += n;
        if (levelN < 64) return;
        const float ms = (float) (levelAcc / levelN);
        const int got = levelN; levelAcc = 0; levelN = 0;
        if (! levelSet) { levelMs = ms; levelSet = ms > 0; }
        else levelMs += (ms - levelMs) * (1.0f - std::exp (-(float) got / (0.25f * sr)));
        if (! (levelMs > 1.0e-30f)) levelMs = 0.0f;
        removedDb = 10.0f * std::log10 (levelMs + 1.0e-20f);
        if (neutral) gainT = 1.0f;
        else
        {
            if (removedDb > -100.0f) makeupT = std::clamp (loudT - removedDb, -40.0f, 30.0f);
            makeupDb += (makeupT - makeupDb) * std::min (1.0f, (float) got / (0.05f * sr));
            gainT = dbToGain (makeupDb) * gateT;
        }
        if (! std::isfinite (gain) || ! std::isfinite (gainT)) { gain = 0; gainT = 0; makeupDb = makeupT = 0; }
    }

private:
    static constexpr int kBells = 8;
    static constexpr float kBellQ = 0.7f;
    static float bellHz (int b) { return 80.0f * std::exp2 ((float) b); }   // 80 Hz .. 10.24 kHz
    bool neutral = false, active = false, aDead = false, levelSet = false;
    // network targets and their glides (per Quell frame)
    float depthT = 5, detailT = 5, attackT = 4, releaseT = 5, imprintT = 0, loudT = -60, gateT = 1;
    float pDepth = 5, pDetail = 5, pAttack = 4, pRelease = 5, pImprint = 0;
    float zNow[kZ] {}, hw[kHarm] {}, bellDen[kBells] {};
    std::vector<float> curveT, edecDb, melPos, bwDb, bellA, bellR2, fadeTab;
    float levelMs = 0, gain = 0, gainT = 0, makeupT = 0, aP = 0, aC = 0, aG = 0;
    double levelAcc = 0; int levelN = 0;
    // the corpus reader: head A, and head B while crossfading to it
    int64_t headA = 0, headB = 0, segEnd = 0, lastW = 0, ringN = 0; size_t iA = 0, iB = 0; int fadeLeft = 0, fadeLen = 480;

    void applyNeutral()
    {
        q.mode = 0; q.depth = 5; q.detail = 5; q.attack = 4; q.release = 5; q.maxCut = 40; q.delta = true;
        q.imprintDb = nullptr; q.imprintAmt = 0;
        std::fill (q.curve.begin(), q.curve.end(), 1.0f);
        gain = gainT = 1.0f; makeupDb = makeupT = 0;
    }
    /** once per Quell frame: Quell's parameters glide to the network's (~50 ms), the depth curve (~30 ms) */
    void modulate()
    {
        pDepth += (depthT - pDepth) * aP; pDetail += (detailT - pDetail) * aP;
        pAttack += (attackT - pAttack) * aP; pRelease += (releaseT - pRelease) * aP; pImprint += (imprintT - pImprint) * aP;
        q.mode = 0; q.maxCut = 40; q.delta = true;
        q.depth = std::clamp (pDepth, 0.0f, 20.0f);
        q.detail = std::clamp (std::round (pDetail * 100.0f) / 100.0f, 0.0f, 10.0f);   // (Quell's 0.01 step: its tables rebuild only on a change)
        q.attack = std::clamp (pAttack, 0.0f, 10.0f); q.release = std::clamp (pRelease, 0.0f, 10.0f);
        for (size_t k = 0; k < curveT.size(); ++k) q.curve[k] += (curveT[k] - q.curve[k]) * aC;
        q.imprintDb = edecDb.data(); q.imprintAmt = pImprint;
    }
    /** the corpus sample at stream position p (ring index i, kept alongside); 0 outside what the ring still holds */
    float tap (int64_t p, size_t i, int64_t W, int64_t N) const
    {
        if (p < 0 || p >= W || p <= W - N) return 0.0f;
        return corpus->ring[i];
    }
    size_t ringIndex (int64_t p) const { return ringN > 0 ? (size_t) (((p % ringN) + ringN) % ringN) : 0; }
    /** crossfade (equal power, 10 ms) from head A to `to` (from silence when A has nothing) */
    void beginFade (int64_t to, bool fromSilence)
    {
        if (fadeLeft > 0 && fadeLeft < fadeLen / 2) { headA = headB; iA = iB; aDead = false; }   // (mostly there already: B is the one to leave)
        headB = to; iB = ringIndex (to); fadeLeft = fadeLen; aDead = aDead || fromSilence;
    }
    /** no live input: the next remembered stretch (the unit nearest the decoded latent, or the last 2 s) */
    void recall (int64_t W, int64_t N, bool fromSilence)
    {
        const int64_t lo = std::max<int64_t> (0, W - N + (int64_t) fadeLen + 1);
        int64_t s = -1, e = -1;
        const int64_t minLen = (int64_t) std::max (3 * fadeLen, (int) (0.5f * sr));
        if (! corpus->units.empty())
        {
            float bd = 1e30f; int best = -1;
            for (int i = 0; i < (int) corpus->units.size(); ++i)
            {
                const Unit& u = corpus->units[(size_t) i];
                if (! corpus->valid (u) || u.start < lo || u.len <= 0) continue;
                float d = 0; for (int j = 0; j < kZ; ++j) { const float t = u.z[(size_t) j] - zNow[j]; d += t * t; }
                if (d < bd) { bd = d; best = i; }
            }
            if (best >= 0)
            {
                const Unit& u = corpus->units[(size_t) best];
                s = u.start; e = std::min (W, s + std::max<int64_t> (u.len, minLen));
            }
        }
        if (s < 0 || e - s < 3 * fadeLen)
        {
            const int64_t len = std::min<int64_t> ((int64_t) (2.0f * sr), W - lo);
            s = W - len; e = W;
        }
        if (e - s < 3 * fadeLen) { beginFade (W, true); segEnd = std::numeric_limits<int64_t>::max(); return; }   // (nothing worth playing: silence)
        segEnd = e;
        beginFade (s, fromSilence);
    }
};
