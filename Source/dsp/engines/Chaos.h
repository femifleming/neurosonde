// Neurosonde — chaotic flows at audio rate: the Lorenz system (1963), Chua's circuit (1983; the double scroll,
// Matsumoto, Chua & Komuro 1985) and Rössler's spiral (1976). Each is integrated with classical RK4 at the time step
// that makes its mean rotation (the orbit rate) run at the decoded f0; the latent and `character` move the flow's
// parameters inside ranges where it stays chaotic and bounded (scanned: see each flow); the output is a blend of the
// state variables, DC-blocked, tilted toward the decoded centroid with the flow's own velocity, at the decoded loudness.
//
// Include this header from Synths.h after every engine and helper it uses (Engine, Control, SVF, dbToGain, kTwoPi,
// kZ), at file scope: it opens namespace ns::dsp itself, so close that namespace before the #include and reopen it
// after (an #include inside the namespace would nest it as ns::dsp::ns::dsp).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace ns::dsp
{
// ---------------------------------------------------------------------------------------------------------------
/** What the chaotic engines share. The flow (System) supplies its derivative, a phase plane in which it turns about a
    centre, a feed-forward estimate of how many turns it makes per unit time, its two outputs and its parameters.
    Here:
    - time: flow time per sample tau = f0 / (sr * turns per unit time). The flow's turns per unit time come from a fit
      over its parameter box (each flow's own, within tens of cents), corrected online by measuring the angle the
      trajectory sweeps in its phase plane each sample: the ratio measured / assumed, averaged over ~100 turns and then
      ~400 (at least 0.5 s / 2 s, at most 2 s / 8 s: the turns themselves jitter by ~15 %, so a faster average would
      wobble the pitch). tau does not feed back into what is measured (the flow's turns per unit time do not depend on
      the step), so the correction cannot oscillate; the long-run mean orbit rate lands on f0, the single orbits wander
      around it as the chaos makes them (that wander is the sound).
    - integration: RK4 in double precision, substepped so no step exceeds System::kHMax (each flow's stiffest
      eigenvalue times kHMax stays well inside RK4's stability region); the outputs are averaged over the substeps (a
      boxcar decimator: the flow is smooth, its harmonics fall fast, so what aliases is far down).
    - safety: a state that is non-finite or outside the flow's trapping region is put back on the attractor (counted
      in `resets`; never seen in the tests), and the output passes a soft limit above 2.5 (never above 3.95).
    - pitch: System::kTrim sets the mean orbit rate against f0 so the pitch heard (the autocorrelation's) lands on it
      (Lorenz: its big, slow loops carry the energy, so its heard pitch sits ~30 cents under its mean turn rate).
    - level: the flow's own amplitude is normalised by an rms follower (down in 0.3 .. 1.5 s, up 4 x faster; it runs on the
      flow, not on the loudness, so the decoded dynamics pass untouched), then scaled to the decoded loudness. */
template <class System>
struct ChaosEngine : Engine
{
    System sys;
    double v[3] {};
    double ratio = 1, corr = 1, pa = 0, pb = 0; bool havePrev = false;
    float f0 = 220, f0T = 220, level = 0, levelT = 0, bright = 0, brightT = 0, lpHz = 4000, lpHzT = 4000;
    float dcR = 0.999f, dcInL = 0, dcInR = 0, dcOutL = 0, dcOutR = 0, prevL = 0, prevR = 0, ms = 0.3f;
    float acc = 0, accT = 0; int pushLeft = 0; double pushStep = 0;
    float smF = 0.002f, smP = 0.001f, smP16 = 0.02f, smO = 0.01f, kR = 1e-4f, kC = 2e-5f, kMs = 1e-4f, kMsUp = 1e-3f, kAccAtt = 0.01f, kAccDec = 0.9997f;
    int lpCount = 0; SVF lpL, lpR;
    uint64_t resets = 0;

    void prepare (float s) override
    {
        Engine::prepare (s);
        smF = 1 - std::exp (-1.0f / (0.01f * sr));      // pitch, level, brightness: 10 ms
        smP = 1 - std::exp (-1.0f / (0.03f * sr));      // flow parameters: 30 ms
        smP16 = 1 - std::exp (-16.0f / (0.03f * sr));
        smO = 1 - std::exp (-1.0f / (0.002f * sr));
        kAccAtt = 1 - std::exp (-1.0f / (0.003f * sr)); kAccDec = std::exp (-1.0f / (0.08f * sr));
        sys.snap(); sys.start (v);
        warmUp();
        f0 = f0T = 220; level = levelT = 0; bright = brightT = 0; lpHz = lpHzT = std::min (4000.0f, sr * 0.42f);
        dcInL = dcInR = dcOutL = dcOutR = prevL = prevR = 0; ms = 0.3f; acc = accT = 0; pushLeft = 0;
        lpL.set (lpHz, 0.7f, sr); lpR.set (lpHz, 0.7f, sr); lpL.reset(); lpR.reset(); lpCount = 0;
        setDc(); setRates();
    }
    /** settle onto the attractor (a few dozen turns; ~0.2 ms: prepare() may run on the audio thread after a reset) */
    void warmUp()
    {
        const double h = System::kHMax * 0.5;
        for (int i = 0; i < 6000; ++i) rk4 (h);
        if (! stateOk()) sys.start (v);
        ratio = corr = 1; havePrev = false;
    }
    /** the correction's averaging, in turns of the orbit (see above) */
    void setRates()
    {
        const float tc = std::clamp (400.0f / std::max (f0, 1.0f), 2.0f, 8.0f);
        kR = 1 - std::exp (-4.0f / (tc * sr)); kC = 1 - std::exp (-1.0f / (tc * sr));
        // the rms follower: down in ~0.3 s (longer at low f0, where the lobe / scroll switching is slow), up 4 x faster
        const float tm = std::clamp (40.0f / std::max (f0, 1.0f), 0.3f, 1.5f);
        kMs = 1 - std::exp (-1.0f / (tm * sr)); kMsUp = 1 - std::exp (-4.0f / (tm * sr));
    }
    void setDc() { dcR = std::exp (-kTwoPi * std::clamp (0.15f * f0, 3.0f, 25.0f) / sr); }
    bool stateOk() const { return std::isfinite (v[0]) && std::isfinite (v[1]) && std::isfinite (v[2]) && ! sys.lost (v); }
    void rk4 (double h)
    {
        double k1[3], k2[3], k3[3], k4[3], t[3];
        sys.deriv (v, k1); for (int i = 0; i < 3; ++i) t[i] = v[i] + 0.5 * h * k1[i];
        sys.deriv (t, k2); for (int i = 0; i < 3; ++i) t[i] = v[i] + 0.5 * h * k2[i];
        sys.deriv (t, k3); for (int i = 0; i < 3; ++i) t[i] = v[i] + h * k3[i];
        sys.deriv (t, k4); for (int i = 0; i < 3; ++i) v[i] += h / 6 * (k1[i] + 2 * k2[i] + 2 * k3[i] + k4[i]);
    }
    void setControl (const Control& c, float character) override
    {
        const float ch = std::isfinite (character) ? std::clamp (character, 0.0f, 1.0f) : 0.0f;
        if (std::isfinite (c.f0) && c.f0 > 0) f0T = std::clamp (c.f0, 20.0f, std::min (5000.0f, sr * 0.2f));
        const float loud = std::isfinite (c.loud) ? std::clamp (c.loud, -120.0f, 6.0f) : -120.0f;
        const float gate = std::isfinite (c.gate) ? std::clamp (c.gate, 0.0f, 1.0f) : 1.0f;
        levelT = dbToGain (loud) * gate * System::kLevel;
        // noisier input pushes the flow a little further into its chaos
        const float noisy = std::isfinite (c.flatness) ? std::clamp (c.flatness * 2.5f, 0.0f, 1.0f) : 0.0f;
        sys.target (c, ch, noisy);
        // brightness: how far the decoded centroid sits above f0 (2 x f0: none, 32 x f0 and more: most)
        const float cen = std::isfinite (c.centroid) && c.centroid > 0 ? c.centroid : 1000.0f;
        brightT = 0.8f * std::clamp ((std::log2 (cen / f0T) - 1.0f) / 4.0f, 0.0f, 1.0f);
        lpHzT = std::clamp (std::max (cen * 2.0f, f0T * 2.5f), 200.0f, sr * 0.42f);
        if (c.onset)
        {
            // a strike: the flow is pushed (a short force, ~5 ms, not a jump in its state) and the level accented
            accT = 0.5f; pushLeft = std::max (1, (int) (0.005f * sr)); pushStep = 1.0 / pushLeft;
        }
    }
    /** ~3 tanh (y / 3), by tanh's [3/2] Pade form (flat at +-3 from |y| 9 on; within 0.07 of 3 tanh (y / 3) everywhere) */
    static float round3 (float y)
    {
        const float t = std::clamp (y * (1.0f / 3), -3.0f, 3.0f), t2 = t * t;
        return 3.0f * t * (27 + t2) / (27 + 9 * t2);
    }
    /** atan2 within 1e-6 rad (an odd polynomial on the octant) */
    static double fastAtan2 (double y, double x)
    {
        const double ax = std::abs (x), ay = std::abs (y), mx = std::max (ax, ay);
        if (mx <= 0) return 0;
        const double a = std::min (ax, ay) / mx, s = a * a;
        double r = (((((((-0.0040540580 * s + 0.0218612288) * s - 0.0559098861) * s + 0.0964200441) * s - 0.1390853351) * s + 0.1994653599) * s - 0.3332985605) * s + 1) * a;
        if (ay > ax) r = 1.5707963267948966 - r;
        if (x < 0) r = 3.141592653589793 - r;
        return y < 0 ? -r : r;
    }
    static float softLimit (float y)
    {
        const float a = std::abs (y);
        return a <= 2.5f ? y : std::copysign (2.5f + 1.45f * std::tanh ((a - 2.5f) / 1.45f), y);
    }
    void render (float* L, float* R, int n) override
    {
        for (int i = 0; i < n; ++i)
        {
            f0 += (f0T - f0) * smF; level += (levelT - level) * smF; bright += (brightT - bright) * smF;
            sys.w += (sys.wT - sys.w) * smP;                       // the output blend glides per sample,
            if ((lpCount & 15) == 0) sys.glide (smP16);            // the flow's parameters every 16 (0.3 ms at 48 kHz),
            sys.smooth (smO);                                      // the outputs' scalings follow those per sample (steps
                                                                   // in them, differentiated by the tilt, clicked)
            if (++lpCount >= 32)
            {
                lpCount = 0; lpHz += (lpHzT - lpHz) * std::min (1.0f, smF * 32);
                lpL.set (lpHz, 0.7f, sr); lpR.set (lpHz, 0.7f, sr); setDc(); setRates();
            }
            // flow time per sample, and as many RK4 substeps as keep each under kHMax
            const double tau = (double) f0 * System::kTrim / sr / (sys.rate() * corr);
            const int ns = std::clamp ((int) std::ceil (tau / System::kHMax), 1, 64);
            const double h = tau / ns;
            float ol = 0, orr = 0;
            for (int k = 0; k < ns; ++k)
            {
                rk4 (h);
                float a, b; sys.out (v, a, b); ol += a; orr += b;
            }
            ol /= (float) ns; orr /= (float) ns;
            if (pushLeft > 0) { sys.kick (v, pushStep); --pushLeft; }
            if (! stateOk() || ! std::isfinite (ol) || ! std::isfinite (orr))
            {
                sys.start (v); havePrev = false; ++resets; ol = orr = 0;
            }
            // the orbit rate: the angle swept in the phase plane this sample, against what was assumed
            {
                double a, b; sys.plane (v, a, b);
                if (havePrev)
                {
                    const double d = fastAtan2 (pa * b - pb * a, pa * a + pb * b);
                    const double inst = d / (kTwoPi * tau) / sys.rate();
                    ratio += kR * (std::clamp (inst, -4.0, 8.0) - ratio);
                    corr += kC * (std::clamp (ratio, 0.5, 2.0) - corr);
                }
                pa = a; pb = b; havePrev = true;
            }
            // DC block, then the tilt: the signal's own velocity (a differentiator normalised to the orbit rate) mixed
            // in by the brightness, low-passed at 2 x the decoded centroid (at least 2.5 x f0)
            const float hl = ol - dcInL + dcR * dcOutL, hr = orr - dcInR + dcR * dcOutR;
            dcInL = ol; dcInR = orr; dcOutL = hl; dcOutR = hr;
            const float dk = sr / (kTwoPi * f0);
            float yl = hl + bright * ((hl - prevL) * dk - hl), yr = hr + bright * ((hr - prevR) * dk - hr);
            prevL = hl; prevR = hr;
            yl = lpL.lp (yl); yr = lpR.lp (yr);
            // the flow's own amplitude, normalised (slowly); then the decoded loudness and the strike's accent
            {   // (rises 4 x faster than it falls: a burst of switching is not let through at the gain of the calm before it)
                const float e2 = 0.5f * (yl * yl + yr * yr);
                ms += (e2 > ms ? kMsUp : kMs) * (e2 - ms);
            }
            if (! std::isfinite (ms) || ! std::isfinite (yl) || ! std::isfinite (yr)) { ms = 0.3f; yl = yr = 0; lpL.reset(); lpR.reset(); dcOutL = dcOutR = 0; }
            acc += (accT - acc) * kAccAtt; accT *= kAccDec; if (accT < 1e-6f) accT = 0;
            // (at unit rms, peaks past ~3x rms are rounded off: the flows' cusps and spikes would otherwise stand
            // 13 .. 24 dB over their rms, and the level matching works on rms)
            const float nm = std::clamp (1.0f / std::sqrt (ms + 1e-9f), 0.25f, 8.0f), g = level * (1 + acc);
            L[i] += softLimit (round3 (yl * nm) * g); R[i] += softLimit (round3 (yr * nm) * g);
        }
        if (std::abs (dcOutL) < 1e-20f) dcOutL = 0;
        if (std::abs (dcOutR) < 1e-20f) dcOutR = 0;
    }
};

// ---------------------------------------------------------------------------------------------------------------
/** The Lorenz system: x' = s (y - x), y' = x (r - z) - y, z' = x y - b z.
    Parameters (scanned with RK4 and the largest Lyapunov exponent):
      s (sigma) 9 .. 13 from z[0];  b (beta) 1.7 .. 3.1 from z[1];
      r (rho) from max (28, 1.2 x the Hopf value s (s + b + 3) / (s - b - 1)) up to 52, by `character` (and z[2], and
      noisiness): above the Hopf value the two fixed points are unstable and the butterfly is the only attractor (no
      silent fixed point to fall into). A 13 x 11 x 25 grid over this box: every point chaotic, largest Lyapunov
      exponent 0.72 .. 1.5 (with sigma down to 8 or rho up to 60 thin periodic windows appear: lambda ~ 0).
    Orbit rate: turns per unit time = sqrt (b (s + r)) / 2 pi (~ the complex eigenvalues at the wings' centres) times
    a quadratic fit over the box (500 samples: within +-24 cents); the online correction does the rest.
    Phase plane: (sqrt (x^2 + y^2) - sqrt (2 b (r - 1)), z - (r - 1)), in which both wings turn the same way about one
    centre (the Pikovsky-Rosenblum-Kurths projection), so the orbit rate is the rate of z's oscillation.
    Output: z (the orbit: the most pitched of the three) toward x (left) and y (right) as `character` rises: the lobe
    switching, a chaotic telegraph under the orbit, the roughness of the attractor. */
struct LorenzFlow
{
    static constexpr double kHMax = 0.014;      // eigenvalues: ~ -(s + b + 1) ~ -17 and ~ +-16 i at most: |lambda h| < 0.25
    static constexpr double kTrim = 1.0163;     // +28 cents (see ChaosEngine: the heard pitch)
    static constexpr float kLevel = 1.30f;     // (measured: the output rms then sits on the decoded loudness)
    double s = 11, r = 36, b = 2.4, sT = 11, rT = 36, bT = 2.4;
    double xsInv = 0, z0 = 27, zInv = 0, u0 = 0, F = 1, oXs = 0, oZ0 = 27, oZi = 0;
    float w = 0.2f, wT = 0.2f;
    void snap() { s = sT; r = rT; b = bT; w = wT; cache(); oXs = xsInv; oZ0 = z0; oZi = zInv; }
    void smooth (double k) { oXs += (xsInv - oXs) * k; oZ0 += (z0 - oZ0) * k; oZi += (zInv - oZi) * k; }
    void cache()
    {
        xsInv = 1.0 / std::sqrt (b * (r - 1)); z0 = r - 1; zInv = 3.3 / z0; u0 = std::sqrt (2 * b * (r - 1));
        const double t0 = (s - 11) / 2, t1 = (b - 2.4) / 0.7, lo = rhoLow (s, b), u = std::clamp ((r - lo) / std::max (1e-6, 52 - lo), 0.0, 1.0);
        F = std::sqrt (b * (s + r)) / kTwoPi * (0.85496 - 0.01159 * t0 - 0.01139 * t1 + 0.16776 * u - 0.00792 * t0 * t0 - 0.00799 * t1 * t1
                                                 - 0.07885 * u * u + 0.02021 * t0 * t1 + 0.01955 * t0 * u - 0.01030 * t1 * u);
    }
    /** the lowest rho used: 1.2 x the Hopf value (and at least 28) */
    static double rhoLow (double s, double b) { return std::max (28.0, 1.2 * s * (s + b + 3) / (s - b - 1)); }
    void target (const Control& c, float ch, float noisy)
    {
        sT = 11 + 2 * std::tanh (0.6 * (double) c.z[0]);
        bT = 2.4 + 0.7 * std::tanh (0.6 * (double) c.z[1]);
        const double lo = rhoLow (sT, bT);
        const double u = std::clamp (0.1 + 0.65 * ch + 0.15 * noisy + 0.15 * std::tanh (0.6 * (double) c.z[2]), 0.0, 1.0);
        rT = lo + (52 - lo) * u;
        wT = 0.12f + 0.7f * ch;
    }
    void glide (double k) { s += (sT - s) * k; r += (rT - r) * k; b += (bT - b) * k; cache(); }
    void deriv (const double* p, double* d) const { d[0] = s * (p[1] - p[0]); d[1] = p[0] * (r - p[2]) - p[1]; d[2] = p[0] * p[1] - b * p[2]; }
    double rate() const { return F; }
    void plane (const double* p, double& a, double& c) const { a = std::sqrt (p[0] * p[0] + p[1] * p[1]) - u0; c = p[2] - z0; }
    void out (const double* p, float& l, float& rr) const
    {
        const float zn = (float) ((p[2] - oZ0) * oZi);
        l = (1 - w) * zn + w * (float) (p[0] * oXs); rr = (1 - w) * zn + w * (float) (p[1] * oXs);
    }
    void start (double* p) const { const double q = std::sqrt (b * (r - 1)); p[0] = q + 1; p[1] = q; p[2] = r - 1; }
    bool lost (const double* p) const { const double m = 8 * (r + s); return ! (std::abs (p[0]) < m && std::abs (p[1]) < m && std::abs (p[2] - r) < m); }
    /** a strike: y pushed by one fixed-point distance (spread over the push) */
    void kick (double* p, double amt) const { p[1] += amt * (p[0] >= 0 ? -1.0 : 1.0) / xsInv; }
};

// ---------------------------------------------------------------------------------------------------------------
/** Chua's circuit, dimensionless: x' = a (y - x - f (x)), y' = x - y + z, z' = -b y, with the Chua diode f a
    five-segment piecewise-linear resistor: slope m0 = -8/7 inside |x| < 1, m1 = -5/7 out to |x| < 3, and m2 = +1.5
    beyond: the op-amp saturation of the real circuit (Kennedy 1992), which keeps every orbit bounded (the textbook
    three-segment diode lets trajectories escape to infinity past the double scroll's boundary crisis).
    Parameters: b (beta) 17 .. 31 from z[0]; a (alpha) placed in the band where the
    flow is interesting at that b, a = aS (b) + u (aX (b) - aS (b)), aS = 8.6 + 0.382 (b - 14.3) the onset of chaos
    (single-scroll spiral), aX = 10.4 + 0.57 (b - 14.3) just under the crisis; u = -0.2 + character (+- 0.1 from z[1],
    + 0.15 x noisiness), clamped to -0.25 .. 0.8: character 0 sits in the period-doubling cascade of the spiral (nearly
    periodic: subharmonics), ~0.2 single-scroll chaos, from ~0.35 the double scroll, at 1 deep in it (u 0.8, under the
    crisis at u 1). Scanned (RK4, largest Lyapunov exponent; a 5 x 22 grid over (b, u) and 400 random points): u < 0
    periodic, u > 0.05 chaotic at ~90 % of points (the rest thin periodic windows: still turning at f0); the orbit never
    beyond |x| 2.3 (the outer segments never reached), never a fixed point, never unbounded.
    Phase plane: (x + z, 3 y): both scrolls' centres (+-1.5, 0, -+1.5) and the origin map to (0, 0), and both turn the
    same way there. Output: y (left) and z (right) (the spiral, in quadrature), toward x (the scroll switching) as
    `character` rises. */
struct ChuaFlow
{
    static constexpr double kHMax = 0.035;      // in the band |lambda h| < 0.35; the outer segment (never reached in the
                                                // scans) -a (1 + m2) > -50: |lambda h| < 1.75, inside RK4's 2.78
    static constexpr double kTrim = 1.0;
    static constexpr float kLevel = 1.08f;
    static constexpr double m0 = -8.0 / 7, m1 = -5.0 / 7, m2 = 1.5, E2 = 3;
    double a = 15.6, b = 28, aT = 15.6, bT = 28, uS = 0.3, uT = 0.3, F = 0.65;
    float w = 0.1f, wT = 0.1f;
    void snap() { a = aT; b = bT; uS = uT; w = wT; cache(); }
    /** turns per unit time: sqrt (b) times a fit: in the period-doubling cascade (u < 0) a cubic in u (within 3 cents),
        over the chaotic band a quadratic (400 samples: within +-60 cents for 90 %, +-110 in the periodic windows),
        blended across u 0 .. 0.1; the online correction does the rest */
    void cache()
    {
        const double t0 = (b - 24) / 7, u = uS, q = (u + 0.25) / 1.05;
        const double lo = 0.122189 + 0.004054 * t0 - 0.000918 * t0 * t0 - 0.000593 * u + 0.002909 * u * t0 + 0.044622 * u * u + 0.040438 * u * u * u;
        const double hi = 0.12088 + 0.00449 * t0 + 0.02135 * q - 0.00013 * t0 * t0 - 0.02116 * q * q - 0.00138 * t0 * q;
        F = std::sqrt (b) * (lo + (hi - lo) * std::clamp (u * 10, 0.0, 1.0));
    }
    void target (const Control& c, float ch, float noisy)
    {
        bT = 24 + 7 * std::tanh (0.6 * (double) c.z[0]);
        const double aS = 8.6 + 0.382 * (bT - 14.3), aX = 10.4 + 0.57 * (bT - 14.3);
        uT = std::clamp (-0.2 + (double) ch + 0.15 * noisy + 0.12 * std::tanh (0.6 * (double) c.z[1]), -0.25, 0.8);
        aT = aS + uT * (aX - aS);
        wT = 0.08f + 0.55f * ch;
    }
    void glide (double k) { a += (aT - a) * k; b += (bT - b) * k; uS += (uT - uS) * k; cache(); }
    void smooth (double) {}                     // (its output scalings are constants)
    static double diode (double x) { return m2 * x + 0.5 * (m1 - m2) * (std::abs (x + E2) - std::abs (x - E2)) + 0.5 * (m0 - m1) * (std::abs (x + 1) - std::abs (x - 1)); }
    void deriv (const double* p, double* d) const { d[0] = a * (p[1] - p[0] - diode (p[0])); d[1] = p[0] - p[1] + p[2]; d[2] = -b * p[1]; }
    double rate() const { return F; }
    void plane (const double* p, double& x, double& y) const { x = p[0] + p[2]; y = 3 * p[1]; }
    void out (const double* p, float& l, float& r) const
    {
        const float xn = (float) (p[0] * (1 / 1.6)), yn = (float) (p[1] * (1 / 0.22)), zn = (float) (p[2] * (1 / 2.0));
        l = (1 - w) * yn + w * xn; r = -(1 - w) * zn + w * xn;
    }
    void start (double* p) const { p[0] = 0.7; p[1] = 0; p[2] = -0.7; }
    bool lost (const double* p) const { return ! (std::abs (p[0]) < 30 && std::abs (p[1]) < 30 && std::abs (p[2]) < 60); }
    /** a strike: x pushed toward the other scroll */
    void kick (double* p, double amt) const { p[0] += amt * (p[0] >= 0 ? -1.2 : 1.2); }
};

// ---------------------------------------------------------------------------------------------------------------
/** Rössler's flow: x' = -y - z, y' = x + a y, z' = b + z (x - c). A spiral that turns at an almost constant rate
    (phase-coherent: its chaos is in the amplitude of each turn and in z's spikes, hardly in its timing).
    Parameters: a 0.16 .. 0.2 from z[0] (above ~0.22 the attractor becomes the funnel and the turns lose their
    centre), b = 0.2, c 2.8 .. 7.5 by `character` (+- 0.45 from z[1], + noisiness): c ~ 3 a periodic orbit (pure,
    pitched; period 2 adds the subharmonic), the period-doubling cascade to ~4.2, chaos above (with its small periodic
    windows: still a turning orbit at f0, never a fixed point). Scanned (RK4; 300 random points of the box, and a
    7 x 47 map over a 0.1 .. 0.4, c 2.5 .. 14): bounded everywhere in the box (it escapes only from a ~0.4), chaotic at
    ~70 % of points in the upper half of c.
    Phase plane: (x, y). Output: x (left) and y (right), in quadrature; z's spikes (one per turn, chaotic heights: a
    pulse train) blended in by `character`. */
struct RosslerFlow
{
    static constexpr double kHMax = 0.04;       // z grows at (x - c) < ~8 on a spike: |lambda h| < 0.35
    static constexpr double kTrim = 1.0;
    static constexpr float kLevel = 1.13f;
    double a = 0.2, b = 0.2, c = 5.7, aT = 0.2, cT = 5.7, F = 0.17, sInv = 0.2, zInv = 0.35, oS = 0.2, oZ = 0.35;
    float w = 0.1f, wT = 0.1f;
    void snap() { a = aT; c = cT; w = wT; cache(); oS = sInv; oZ = zInv; }
    void smooth (double k) { oS += (sInv - oS) * k; oZ += (zInv - oZ) * k; }
    /** turns per unit time: almost constant (0.167 .. 0.173 over the box); a linear fit is within +-8 cents */
    void cache() { F = 0.17177 + 0.0865 * (a - 0.18) - 0.000815 * (c - 2.8); sInv = 1 / (0.9 * c); zInv = 1 / (0.5 * c); }
    void target (const Control& ctl, float ch, float noisy)
    {
        aT = 0.18 + 0.02 * std::tanh (0.6 * (double) ctl.z[0]);
        cT = std::clamp (3.0 + 4.0 * (double) ch + 0.5 * noisy + 0.45 * std::tanh (0.6 * (double) ctl.z[1]), 2.8, 7.5);
        wT = 0.05f + 0.4f * ch;
    }
    void glide (double k) { a += (aT - a) * k; c += (cT - c) * k; cache(); }
    void deriv (const double* p, double* d) const { d[0] = -p[1] - p[2]; d[1] = p[0] + a * p[1]; d[2] = b + p[2] * (p[0] - c); }
    double rate() const { return F; }
    void plane (const double* p, double& x, double& y) const { x = p[0]; y = p[1]; }
    void out (const double* p, float& l, float& r) const
    {
        const float zn = 1.5f * std::sqrt ((float) std::max (0.0, p[2] * oZ));   // (the spikes' square root: still one pulse a turn, 10 dB less crest)
        l = (1 - w) * (float) (p[0] * oS) + w * zn; r = (1 - w) * (float) (p[1] * oS) + w * zn;
    }
    void start (double* p) const { p[0] = 2; p[1] = 0; p[2] = 0.1; }
    bool lost (const double* p) const { const double m = 30 * c; return ! (std::abs (p[0]) < m && std::abs (p[1]) < m && p[2] > -1 && p[2] < 10 * m); }
    /** a strike: the turn pushed outward (a bigger turn, and with it a spike) */
    void kick (double* p, double amt) const { const double r = std::sqrt (p[0] * p[0] + p[1] * p[1]) + 1e-9; p[0] += amt * 0.12 * c * p[0] / r; p[1] += amt * 0.12 * c * p[1] / r; }
};

/** the Lorenz attractor at audio rate, its orbit rate on f0 (Lorenz 1963) */
struct LorenzEngine : ChaosEngine<LorenzFlow> {};
/** Chua's double scroll at audio rate, its orbit rate on f0 (Chua 1983; Matsumoto, Chua & Komuro 1985) */
struct ChuaEngine : ChaosEngine<ChuaFlow> {};
/** Rössler's spiral at audio rate, its turns on f0 (Rössler 1976) */
struct RosslerEngine : ChaosEngine<RosslerFlow> {};
} // namespace ns::dsp
