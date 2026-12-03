#pragma once
// Tanpura: four strings plucked in an endless cycle (Pa/Ma/Ni - Sa - Sa - kharaj sa). Each string has
// two polarisations, both grazing a wide flat bridge whose contact is opened by the jawari thread;
// that is where the slow "swirl" of harmonics comes from.
#include "TantriDsp.h"
#include "Scales.h"

namespace tantri
{
struct TanpuraParams
{
    bool on = true;
    float cycleBpm = 56;
    float jawari = 0.8f;
    int first = 0;          // 0 auto, 1 Pa, 2 Ma, 3 Ni, 4 komal ni
    float human = 0.5f;
    int octave = 0;         // -1, 0, +1
    float width = 0.6f;
    float level = 0.6f;
    // drone: the strings sound on and on instead of being plucked in turn
    int mode = 0;           // 0 cycle (plucked), 1 drone (sustained, no decay)
    int voicing = 1;        // 0 single note, 1 chord
    int note = 1;           // single: which string (0 first, 1 Sa, 2 upper-beating Sa, 3 kharaj sa)
    int chordMask = 0xF;    // chord: bit i = string i drones
    // the drone's "bow": the pulse oscillator that keeps the strings sounding. Its rate is a ratio of
    // each string's own pitch (1 = locked to it, 1/2 = every other period, 1.5 = between
    // harmonics), its width the length of each pulse in milliseconds
    float bowRate = 1.0f;
    float bowWidthMs = 0.7f;
};

class Tanpura
{
public:
    void prepare (double sampleRate)
    {
        fs = sampleRate;
        for (auto& s : str) { s.a.prepare (fs, 20.0); s.b.prepare (fs, 20.0); }
        body.prepare (fs, { { 82, 9, 0.8f }, { 128, 11, 1.0f }, { 186, 13, 0.9f }, { 255, 14, 0.8f }, { 336, 16, 0.75f },
                            { 448, 18, 0.65f }, { 598, 20, 0.55f }, { 795, 22, 0.5f }, { 1046, 25, 0.42f },
                            { 1395, 28, 0.36f }, { 1840, 30, 0.3f }, { 2400, 32, 0.24f }, { 3120, 35, 0.18f } });
        dcL.prepare (fs); dcR.prepare (fs);
        lp.lowpass (fs, 9000, 0.7);
        nzK = float (1.0 - std::exp (-2.0 * kPi * 2500.0 / fs));
        pulseLen = float (0.0007 * fs);
        timer = 0.3; step = 0;
        configured = false;
    }

    void setParams (const TanpuraParams& p, const ActiveScale& sc, unsigned version, double saHz)
    {
        bool retune = ! configured || contactScale != lastContact || p.first != prm.first || p.octave != prm.octave || saHz != sa || version != scaleVersion;
        prm = p; sa = saHz;
        if (version != scaleVersion) { scale = sc; scaleVersion = version; }
        if (retune) configure();
        double c = 0.0035 * std::pow (0.3, prm.jawari);
        double jd = 30.0 * std::pow (prm.jawari, 1.3);
        for (auto& s : str) { s.a.setContact (c, 1.0); s.b.setContact (c * 1.6, 0.8); s.a.setJawari (jd); s.b.setJawari (jd * 0.7); }
    }

    int firstStringChoice() const
    {
        if (prm.first != 0) return prm.first;
        if (nearestCents (scale, 702, 25, -1) >= 0) return 1;                                     // Pa
        if (nearestCents (scale, 498, 40, -1) >= 0 || nearestCents (scale, 590, 30, -1) >= 0) return 2;  // Ma
        return 3;                                                                                 // Ni
    }

    bool liteOn = false;
    inline void tick (float& outL, float& outR)
    {
        if (liteOn) { liteOn = false; for (auto& s : str) { s.a.ldTol = 0; s.b.ldTol = 0; } }
        if ((ctl++ & 31) == 0) control();
        float force = 0, l = 0, r = 0;
        for (int i = 0; i < 4; ++i)
        {
            auto& s = str[i];
            float ex = 0.0f;
            if (s.exG > 0.0f)
            {
                // drone excitation: a "bow" - one soft bipolar pulse per period of the string's own
                // pitch (stick-slip, as a bow makes), a trace of noise; its gain is held by control()
                // so the level never decays while the jawari keeps the harmonics turning
                s.ph += s.inc;
                if (s.ph >= 1.0)
                {
                    s.ph -= 1.0; s.pk = 0;
                    s.plen = pulseLen * (1.0f + 0.15f * prm.human * rng.next());
                    if (s.inc > 0.0) s.plen = std::min (s.plen, float (0.9 / s.inc));   // never longer than its period
                }
                float p = 0.0f;
                if (s.pk < s.plen) { p = std::sin (2.0f * float (kPi) * s.pk / s.plen); s.pk += 1.0f; }
                s.nz += (rng.next() - s.nz) * nzK;
                ex = s.exG * (p + 0.03f * s.nz);
            }
            float y = s.a.tick (coupling + ex) + 0.8f * s.b.tick (coupling + 0.7f * ex);
                        force += y;
            float pan = float (i - 1.5) / 1.5f * prm.width * 0.8f;
            l += y * (1 - pan); r += y * (1 + pan);
            s.level = s.level * 0.9995f + 0.0005f * y * y;
        }
        coupling = force * 0.0015f;
        float b = lp.tick (body.tick (force)) * 0.9f;
        float L = 0.45f * l * 0.5f + b, R = 0.45f * r * 0.5f + b;
        outL = dcL.tick (L) * prm.level * 7.7f;
        outR = dcR.tick (R) * prm.level * 7.7f;
    }

    // ---- Tafel low power: n (<= 32) samples at once, every string rendering its run on its own
    // (ContactString::runLite). The strings hear each other through the bridge one run (32 samples) later instead
    // of one sample later; a string that is silent and not being bowed or plucked sleeps.
    int liteK = 1000;
    void renderLite (float* outL, float* outR, int n)
    {
        if (! liteOn) { liteOn = true; for (auto& s : str) { s.a.ldTol = 1e-3; s.b.ldTol = 1e-3; } }
        if (ctlLite <= 0) { control(); ctlLite += 32; }
        ctlLite -= n;
        float force[32] = {}, l[32] = {}, r[32] = {}, cpl[32], ea[32], eb[32], ya[32], yb[32];
        for (int i = 0; i < n; ++i) cpl[i] = prevForce[i] * 0.0015f;
        for (int k = 0; k < 4; ++k)
        {
            auto& s = str[k];
            if (s.exG <= 0.0f && ! s.a.exciting() && ! s.b.exciting() && s.a.level() < 1e-12f && s.b.level() < 1e-12f && s.level < 1e-12f)
            {
                s.level *= std::pow (0.9995f, float (n));
                continue;
            }
            if (s.exG > 0.0f)
            {
                for (int i = 0; i < n; ++i)
                {
                    s.ph += s.inc;
                    if (s.ph >= 1.0)
                    {
                        s.ph -= 1.0; s.pk = 0;
                        s.plen = pulseLen * (1.0f + 0.15f * prm.human * rng.next());
                        if (s.inc > 0.0) s.plen = std::min (s.plen, float (0.9 / s.inc));
                    }
                    float p = 0.0f;
                    if (s.pk < s.plen) { p = std::sin (2.0f * float (kPi) * s.pk / s.plen); s.pk += 1.0f; }
                    s.nz += (rng.next() - s.nz) * nzK;
                    const float ex = s.exG * (p + 0.03f * s.nz);
                    ea[i] = cpl[i] + ex; eb[i] = cpl[i] + 0.7f * ex;
                }
                s.a.liteK = liteK; s.b.liteK = liteK;
                s.a.runLite (ya, ea, n);
                s.b.runLite (yb, eb, n);
            }
            else
            {
                s.a.liteK = liteK; s.b.liteK = liteK;
                s.a.runLite (ya, cpl, n);
                s.b.runLite (yb, cpl, n);
            }
            const float pan = float (k - 1.5) / 1.5f * prm.width * 0.8f, pl = 1 - pan, pr = 1 + pan;
            float lv = s.level;
            for (int i = 0; i < n; ++i)
            {
                const float y = ya[i] + 0.8f * yb[i];
                force[i] += y; l[i] += y * pl; r[i] += y * pr;
                lv = lv * 0.9995f + 0.0005f * y * y;
            }
            s.level = lv < 1e-30f ? 0.0f : lv;
        }
        const float lev = prm.level * 7.7f;
        for (int i = 0; i < n; ++i)
        {
            prevForce[i] = force[i];
            const float b = lp.tick (body.tick (force[i])) * 0.9f;
            const float L = 0.45f * l[i] * 0.5f + b, R = 0.45f * r[i] * 0.5f + b;
            outL[i] = dcL.tick (L) * lev;
            outR[i] = dcR.tick (R) * lev;
        }
        coupling = force[n - 1] * 0.0015f;
    }

    float contactScale = 1.0f;   // Tafel: jawari contact length (CPU)
    void setGate (bool g) { gate = g; }
    // Tafel: pluck one string by touch
    void pluck (int i, float vel)
    {
        if (i < 0 || i > 3) return;
        float amp = 0.2f * (0.4f + 0.7f * vel);
        str[i].a.pluck (amp, float (0.0026 * fs), 0.32f, 0.0f, rng);
        str[i].b.pluck (amp * 0.6f, float (0.003 * fs), 0.3f, 0.0f, rng);
        pluckFlash[i] = 1.0f; lastPlucked = i;
    }
    float bowMod = 1.0f;   // the bow rate multiplied by a modulator (Tantri Akasha)
    bool droning (int i) const { return str[i].fade > 0.01f; }
    float stringLevel (int i) const { return std::min (1.0f, std::sqrt (str[i].level) * 25.0f); }
    float pluckFlash[4] {};
    double stringHz[4] {};
    int lastPlucked = -1;

private:
    struct Str
    {
        ContactString a, b; float level = 0;
        float exG = 0, lg = -7.0f, fade = 0, nz = 0, breath = 0, pk = 1e9f, plen = 30;   // drone state
        double ph = 0, inc = 0;
    };

    void configure()
    {
        double base = sa * std::pow (2.0, prm.octave);
        // the first string takes the scale's own pitch for Pa / Ma / Ni (one octave down)
        double c = 702;
        switch (firstStringChoice())
        {
            case 1: c = nearestCents (scale, 702, 25, 701.955); break;
            case 2: { double m = nearestCents (scale, 498, 40, -1); c = m >= 0 ? m : nearestCents (scale, 590, 30, 498.045); } break;
            case 3: c = nearestCents (scale, 1088, 40, 1088.269); break;
            case 4: c = nearestCents (scale, 1018, 40, 1017.596); break;
            default: break;
        }
        double firstR = std::pow (2.0, (c - 1200.0) / 1200.0);
        stringHz[0] = base * firstR; stringHz[1] = base; stringHz[2] = base; stringHz[3] = base * 0.5;
        for (int i = 0; i < 4; ++i)
        {
            auto& s = str[i];
            double f = stringHz[i];
            double detune = (i == 2) ? 0.9 : (i == 1 ? -0.4 : 0.0);   // the two Sa strings beat gently
            f *= std::pow (2.0, detune / 1200.0);
            s.a.configure (f, 10, 0.12 * contactScale);
            s.b.configure (f * std::pow (2.0, 0.7 / 1200.0), 10, 0.10 * contactScale);
            double t60 = (i == 3 ? 11.0 : 8.5) * std::pow (f / 130.0, -0.25);
            s.a.setLoss (t60, i == 3 ? 0.62 : 0.74, f);
            s.b.setLoss (t60 * 0.85, 0.65, f);
            s.a.setFreq (f); s.a.snapFreq();
            s.b.setFreq (f * std::pow (2.0, 0.7 / 1200.0)); s.b.snapFreq();
            drift[i] = 0;
        }
        configured = true;
        lastContact = contactScale;
    }

    void control()
    {
        const double dt = 32.0 / fs;
        pulseLen = std::max (2.0f, float (prm.bowWidthMs * 0.001 * fs));
        for (auto& f : pluckFlash) f = std::max (0.0f, f - float (dt) * 1.5f);
        // slow pitch drift: the instrument is alive, never a frozen oscillator
        for (int i = 0; i < 4; ++i)
        {
            drift[i] += (rng.next() * 0.02 - drift[i] * 0.002);
            double cents = std::clamp (drift[i], -1.2, 1.2);
            double f = stringHz[i] * std::pow (2.0, cents / 1200.0) * std::pow (2.0, ((i == 2) ? 0.9 : (i == 1 ? -0.4 : 0.0)) / 1200.0);
            str[i].inc = f * double (prm.bowRate * bowMod) / fs;
            str[i].a.setFreq (f);
            str[i].b.setFreq (f * std::pow (2.0, 0.7 / 1200.0));
        }
        const bool running = prm.on || gate;
        // drone: each chosen string is kept sounding at a steady level (a slow "breath" from HUMAN);
        // a string that leaves the drone simply rings out
        int nDrone = 0;
        for (int i = 0; i < 4; ++i)
            nDrone += (prm.voicing == 0 ? i == prm.note : ((prm.chordMask >> i) & 1) != 0) ? 1 : 0;
        const float perString = kDroneRms * std::pow (4.0f / float (std::max (1, nDrone)), 0.25f);   // fewer strings: each a little louder
        for (int i = 0; i < 4; ++i)
        {
            auto& s = str[i];
            const bool want = running && prm.mode == 1
                              && (prm.voicing == 0 ? i == prm.note : ((prm.chordMask >> i) & 1) != 0);
            s.fade = want ? std::min (1.0f, s.fade + float (dt) / 1.2f) : std::max (0.0f, s.fade - float (dt) / 0.25f);
            if (s.fade <= 0.0f) { s.exG = 0.0f; s.lg = -7.0f; continue; }
            s.breath += (rng.next() * 0.6f - s.breath * 0.15f) * float (dt);
            const float tgt = perString * (i == 3 ? 1.1f : 1.0f) * s.fade * (1.0f + 0.35f * prm.human * std::clamp (s.breath, -1.0f, 1.0f));
            const float rms = std::sqrt (s.level) + 1.0e-7f;
            s.lg = std::clamp (s.lg + 0.04f * std::clamp (std::log (tgt / rms), -2.0f, 2.0f), -12.0f, 0.5f);
            s.exG = std::exp (s.lg) * s.fade;
        }
        if (prm.mode == 1 && running) { timer = 0.05; step = 0; return; }   // no plucking while droning
        if (! running) { timer = 0.05; step = 0; return; }
        timer -= dt;
        if (timer <= 0)
        {
            // cycle: 1 . 2 . 3 . 4 . . . ; the gap after the kharaj lets the swirl bloom
            int i = step;
            float vel = 0.75f + 0.25f * rng.next() * prm.human;
            if (i == 3) vel *= 1.1f;
            float amp = 0.2f * vel;
            str[i].a.pluck (amp, float (0.0026 * fs * (1 + 0.2 * rng.next() * prm.human)), 0.32f, 0.0f, rng);
            str[i].b.pluck (amp * 0.6f, float (0.003 * fs), 0.3f, 0.0f, rng);
            pluckFlash[i] = 1.0f; lastPlucked = i;
            double beat = 60.0 / std::max (10.0f, prm.cycleBpm);
            double next = (step == 3) ? beat * 2.0 : beat;
            next *= 1.0 + 0.08 * prm.human * rng.next();
            timer += next;
            step = (step + 1) & 3;
        }
    }

    double fs = 48000, sa = 138.59, timer = 0.3;
    std::array<Str, 4> str;
public:
    void touchMem() const { for (auto& s : str) { s.a.touchMem(); s.b.touchMem(); } touchBytes (this, sizeof (*this)); }
private:
    double drift[4] {};
    ModalBody body;
    Biquad lp;
    DcBlock dcL, dcR;
    TanpuraParams prm;
    ActiveScale scale = makeScale (0, parseRaga (kRagas[0].spec));
    unsigned scaleVersion = ~0u;
    Rng rng;
    float coupling = 0, nzK = 0.3f, pulseLen = 34, prevForce[32] {};
    int ctlLite = 0;
    static constexpr float kDroneRms = 0.018f;   // per-string level held by the drone (set from --drone)
    int step = 0;
    bool gate = false, configured = false;
    float lastContact = -1;
    unsigned ctl = 0;
};
} // namespace tantri
