// Balloon Shop weather on the master output, after the Shop's Weather / MoreWeather / Snow / Heat /
// Rainboom / MasterEq (see the comments in ~/PinkiePiesBalloonShop/Source/dsp). Same behaviour, sized for the
// tablet: the snow and heat share one 4096-point STFT (instead of 16384) that rests while both are off.
#pragma once
#include "BalloonDsp.h"

namespace tf
{
namespace bal
{
// rain (lowpass sweeping to ~6 kHz), helium (highpass up to ~200 Hz), clouds (thunder rolls pulling the lowpass down)
class Weather
{
public:
    void prepare() { coef = (float)(1.0 - std::exp(-1.0 / (0.35 * SR))); reset(); }
    void reset()
    {
        for (auto& s : lp) s = {};
        for (auto& s : hp) s = {};
        rainAmt = heliumAmt = cloudAmt = roll = thunderEnv = thunderDepth = flutter = flutterTarget = 0;
        clapIn = -1; flutterIn = 0; counter = 0;
        update();
    }
    void clap(int delaySamples, float loud) { clapIn = std::max(0, delaySamples); clapSize = loud; }
    void process(float* L, float* R, int n, bool rainOn, bool heliumOn, bool cloudOn)
    {
        const float rT = rainOn ? 1.0f : 0.0f, hT = heliumOn ? 1.0f : 0.0f, cT = cloudOn ? 1.0f : 0.0f;
        if (rT == 0 && hT == 0 && cT == 0 && rainAmt == 0 && heliumAmt == 0 && cloudAmt == 0) { thunderDepth = 0; return; } // clear sky: untouched
        float* ch[2] = { L, R };
        for (int i = 0; i < n; ++i)
        {
            rainAmt += coef * (rT - rainAmt); heliumAmt += coef * (hT - heliumAmt); cloudAmt += coef * (cT - cloudAmt);
            if (rT == 0 && rainAmt < 1e-4f) rainAmt = 0;
            if (hT == 0 && heliumAmt < 1e-4f) heliumAmt = 0;
            if (cT == 0 && cloudAmt < 1e-4f) cloudAmt = 0;
            if (++counter >= 32) { counter = 0; thunderTick(); update(); }
            const float lpAmt = std::max(rainAmt, cloudAmt);
            if (lpAmt == 0 && heliumAmt == 0) continue;
            const float wl = smoothstep(lpAmt * 3), wh = smoothstep(heliumAmt * 3);
            for (int c = 0; c < 2; ++c)
            {
                const float x = ch[c][i];
                const float lo = lp[c].process(x, lpC, true);
                const float y1 = lpAmt > 0 ? x + wl * (lo - x) : x;
                const float hy = hp[c].process(y1, hpC, false);
                ch[c][i] = heliumAmt > 0 ? y1 + wh * (hy - y1) : y1;
            }
        }
    }
    float rain() const { return rainAmt; }
    float helium() const { return heliumAmt; }
    float clouds() const { return cloudAmt; }
    float thunder() const { return thunderDepth; }
private:
    struct Coefs { float a1 = 0, a2 = 0, a3 = 0, k = 1.4142f; };
    struct SVF
    {
        float ic1 = 0, ic2 = 0;
        float process(float x, const Coefs& c, bool lowpass)
        {
            const float v3 = x - ic2, v1 = c.a1 * ic1 + c.a2 * v3, v2 = ic2 + c.a2 * ic1 + c.a3 * v3;
            ic1 = flushD(2 * v1 - ic1); ic2 = flushD(2 * v2 - ic2);
            return lowpass ? v2 : x - c.k * v1 - v2;
        }
    };
    static Coefs design(double f)
    {
        Coefs c;
        const double g = std::tan(kPiD * std::min(std::max(f, 10.0), SR * 0.45) / SR);
        c.k = 1.41421356f; c.a1 = (float)(1.0 / (1.0 + g * (g + c.k))); c.a2 = (float)g * c.a1; c.a3 = (float)g * c.a2;
        return c;
    }
    void thunderTick()
    {
        const double tick = 32.0 / SR;
        if (clapIn >= 0) { clapIn -= 32; if (clapIn < 0) roll = std::max(roll, clapSize); }
        if (cloudAmt > 0.5f && rnd() < (float)(tick / 9.0)) roll = std::max(roll, 0.25f + 0.35f * rnd());
        if (cloudAmt <= 0) roll = 0;
        roll *= (float)std::exp(-tick / 1.7);
        thunderEnv += (roll > thunderEnv ? (float)(1.0 - std::exp(-tick / 0.06)) : 1.0f) * (roll - thunderEnv);
        if ((flutterIn -= 32) <= 0) { flutterIn = (int)(SR * (0.05 + 0.12 * rnd())); flutterTarget = rnd(); }
        flutter += (float)(1.0 - std::exp(-tick / 0.04)) * (flutterTarget - flutter);
        thunderDepth = flushD(thunderEnv * (0.55f + 0.45f * flutter) * cloudAmt);
    }
    float rnd() { seed = seed * 1664525u + 1013904223u; return (float)(seed >> 8) * (1.0f / 16777216.0f); }
    void update()
    {
        lpC = design(16000.0 * std::pow(6000.0 / 16000.0, (double)rainAmt) * std::pow(0.1, (double)thunderDepth));
        hpC = design(20.0 * std::pow(10.0, (double)heliumAmt));
    }
    float coef = 1e-4f, rainAmt = 0, heliumAmt = 0, cloudAmt = 0, roll = 0, thunderEnv = 0, thunderDepth = 0, flutter = 0, flutterTarget = 0, clapSize = 1;
    int clapIn = -1, flutterIn = 0, counter = 0;
    uint32_t seed = 0x5eed1234u;
    SVF lp[2], hp[2];
    Coefs lpC, hpC;
};

// fog: six short allpasses blur every attack, highs sink to 4.5 kHz. wind: a drifting delay (pitch wavers a few
// cents) in gusts that swell and lean the sound. twister: 10-20 s, pitch climbs a fifth and back, whirling.
class Air
{
public:
    void prepare()
    {
        static const float apMs[6] = { 1.3f, 2.1f, 2.9f, 3.7f, 4.6f, 5.9f };
        for (int c = 0; c < 2; ++c)
        {
            for (int k = 0; k < 6; ++k) { apLen[k] = (int)(apMs[k] * (c ? 1.07f : 1.0f) * SR / 1000.0); ap[c][k].prepare(apLen[k] + 8); }
            fogLP[c].setup(4500.0);
            windLine[c].prepare((int)(0.05 * SR));
        }
        tw.prepare(0.08f);
        coef = (float)(1.0 - std::exp(-1.0 / (0.5 * SR)));
    }
    void startTwister(float seconds) { if (twLeft <= 0) { twLen = twLeft = (int)(seconds * SR); } }
    void process(float* L, float* R, int n, bool fogOn, bool windOn)
    {
        const float fT = fogOn ? 1.0f : 0.0f, wT = windOn ? 1.0f : 0.0f;
        if (fT == 0 && wT == 0 && fog == 0 && wind == 0 && twLeft <= 0) return; // still air
        float* ch[2] = { L, R };
        for (int i = 0; i < n; ++i)
        {
            fog += coef * (fT - fog); if (fT == 0 && fog < 1e-4f) fog = 0;
            wind += coef * (wT - wind); if (wT == 0 && wind < 1e-4f) wind = 0;
            if (++ctl >= 32) { ctl = 0; if (wind > 0) control(); else gust = gustTarget = 0; }
            if (fog > 0)
                for (int c = 0; c < 2; ++c)
                {
                    float s = ch[c][i];
                    for (int k = 0; k < 6; ++k) { const float d = ap[c][k].readInt(apLen[k] - 1); const float v = s + 0.55f * d; ap[c][k].push(v); s = d - 0.55f * v; }
                    s = fogLP[c].process(s);
                    ch[c][i] += smoothstep(fog * 2) * (s - ch[c][i]);
                }
            if (wind > 0)
            {
                windPh += (0.21 + 0.4 * gust) / SR;
                if (windPh > 1) windPh -= 1;
                const float depth = (0.0008f + 0.0055f * gust) * (float)SR * wind;
                for (int c = 0; c < 2; ++c)
                {
                    windLine[c].push(ch[c][i]);
                    const float d = 12.0f + depth * (1.0f + sin01((float)windPh + (c ? 0.25f : 0.0f)));
                    const float y = windLine[c].read(d) * (1.0f + 0.18f * gust * wind);
                    const float lean = c == 0 ? 1.0f - 0.35f * std::max(0.0f, gustSide * gust) : 1.0f + 0.35f * std::min(0.0f, gustSide * gust);
                    ch[c][i] = y * lean;
                }
            }
            if (twLeft > 0)
            {
                const float p = 1.0f - (float)twLeft / (float)twLen;
                const float env = std::sin(3.14159265f * p);
                tw.setPitchOctaves(env * 7.0f / 12.0f);
                float a, b;
                tw.process(ch[0][i], ch[1][i], 0.0f, a, b);
                twPh += (0.3 + 6.0 * p) / SR;
                const float pan = std::sin((float)(kTwoPiD * twPh)) * env;
                const float m = 0.5f * (a + b);
                const float wet = smoothstep(std::min(1.0f, env * 3));
                ch[0][i] += wet * (m * (1.0f - pan) - ch[0][i]);
                ch[1][i] += wet * (m * (1.0f + pan) - ch[1][i]);
                if (--twLeft == 0) tw.reset();
            }
        }
    }
    float fogAmt() const { return fog; }
    float gustAmt() const { return gust * wind * gustSide; }
    float twister() const { return twLeft > 0 ? std::sin(3.14159265f * (1.0f - (float)twLeft / std::max(1, twLen))) : 0.0f; }
private:
    void control()
    {
        // gusts: swell in quickly, die away slowly, a new one every few seconds
        if (--gustIn <= 0) { gustIn = (int)((1.5 + 5.0 * r.uni()) * SR / 32); gustTarget = 0.3f + 0.7f * r.uni(); gustSide = r.bi(); }
        gust += (gustTarget > gust ? 0.02f : 0.004f) * (gustTarget - gust);
        gustTarget *= 0.995f;
    }
    DLine ap[2][6];
    int apLen[6] = {};
    LP1 fogLP[2];
    DLine windLine[2];
    PitchShifter tw;
    R64 r;
    float coef = 1e-4f, fog = 0, wind = 0, gust = 0, gustTarget = 0, gustSide = 0;
    double windPh = 0, twPh = 0;
    int ctl = 0, gustIn = 0, twLen = 1, twLeft = 0;
};

// hail (slices of the last quarter second bouncing like a dropped ball), the rainbow after rain (seven octave
// bands, red to violet, left to right), the aurora (the sound an octave up in a long reverb, four curtains)
class Sky
{
public:
    void prepare()
    {
        hist.prepare((int)(0.3 * SR));
        for (int b = 0; b < 7; ++b) { const double f = 110.0 * std::pow(2.0, b); bands[b].bandpass(f, 2.0); ring[b].prepare((int)(SR / f * 2) + 8); ringLen[b] = (int)(SR / f); }
        auroraShift.prepare(0.06f);
        auroraVerb.prepare(300.0f, 6000.0f, 1.6f);
        auroraVerb.setDecay(9.0f);
        for (int k = 0; k < 4; ++k) curtain[k].prepare(r, 1.0f, 5.0f, 1.0f, 4.0f);
    }
    void startRainbow(float seconds) { rbLen = rbLeft = (int)(seconds * SR); }
    float rainbowAmt() const { return rbLeft > 0 ? (float)rbLeft / std::max(1, rbLen) : 0.0f; }
    float bandLevel(int b) const { return bandLvl[b]; }
    float auroraAmt() const { return aurora; }
    int hailCount() const { int n = 0; for (auto& s : stones) n += s.on; return n; }
    // adds into L/R; m = what's playing (mono)
    void process(const float* m, float* L, float* R, int n, bool hailOn, bool auroraOn)
    {
        const float aT = auroraOn ? 1.0f : 0.0f;
        if (!hailOn && !auroraOn && aurora == 0 && rbLeft <= 0 && hailCount() == 0) { for (int i = 0; i < n; ++i) hist.push(m[i]); return; }
        const float ac = (float)(1.0 - std::exp(-1.0 / (1.2 * SR)));
        for (int i = 0; i < n; ++i)
        {
            const float x = m[i];
            hist.push(x);
            // hail
            if (hailOn && --hailIn <= 0)
            {
                hailIn = (int)(SR * (0.08 + 0.5 * r.uni()));
                for (auto& s : stones) if (!s.on)
                {
                    s.on = true; s.len = (int)(SR * r.range(0.012f, 0.045f)); s.src = (int)(SR * r.range(0.02f, 0.25f));
                    s.gap = (int)(SR * r.range(0.18f, 0.32f)); s.gain = r.range(0.5f, 1.0f); s.pan = r.bi(); s.age = 0; s.next = 0; s.bounces = 0;
                    break;
                }
            }
            float hl = 0, hr = 0;
            for (auto& s : stones)
            {
                if (!s.on) continue;
                if (s.age >= s.next && s.age < s.next + s.len)
                {
                    const int t = s.age - s.next;
                    const float w = std::sin(3.14159265f * t / s.len);
                    const float v = hist.readInt(s.src + s.len - t) * w * s.gain * 2.0f;
                    hl += v * (1.0f - std::max(0.0f, s.pan)); hr += v * (1.0f + std::min(0.0f, s.pan));
                }
                if (++s.age >= s.next + s.len)
                {
                    s.next = s.age + s.gap;
                    s.gap = (int)(s.gap * 0.7f);
                    s.gain *= 0.62f;
                    if (++s.bounces > 9 || s.gap < (int)(0.01 * SR)) s.on = false;
                }
            }
            L[i] += hl; R[i] += hr;
            // rainbow
            if (rbLeft > 0)
            {
                const float p = 1.0f - (float)rbLeft / rbLen;
                const float el = (float)rbLen / SR;
                for (int b = 0; b < 7; ++b)
                {
                    const float start = b * 0.35f / el;
                    float env = p < start ? 0.0f : std::min(1.0f, (p - start) * el / 0.4f) * (1.0f - p);
                    float y = bands[b].process(x);
                    // ring: a short comb at the band's own pitch
                    const float rr = ring[b].readInt(ringLen[b] - 1);
                    ring[b].push(y + rr * 0.9f);
                    y = (y + 0.5f * rr) * env * 1.4f;
                    const float pan = (b / 3.0f - 1.0f) * std::min(1.0f, p * 4.0f);
                    L[i] += y * (1.0f - std::max(0.0f, pan)); R[i] += y * (1.0f + std::min(0.0f, pan));
                    bandLvl[b] = std::max(std::fabs(y), bandLvl[b] * 0.9999f);
                }
                --rbLeft;
            }
            // aurora
            aurora += ac * (aT - aurora);
            if (aT == 0 && aurora < 1e-4f) aurora = 0;
            if (aurora > 0)
            {
                auroraShift.setPitchOctaves(1.0f);
                float a, b;
                auroraShift.process(x, x, 0.0f, a, b);
                float vl, vr;
                auroraVerb.process(a * aurora, a * aurora, vl, vr);
                if ((i & 31) == 0) for (int k = 0; k < 4; ++k) cg[k] = curtain[k].value;
                for (int k = 0; k < 4; ++k) curtain[k].next();
                const float pans[4] = { -0.8f, -0.3f, 0.3f, 0.8f };
                const float srcs[4] = { vl, vr, -vl, -vr };
                for (int k = 0; k < 4; ++k)
                {
                    const float v = srcs[k] * cg[k] * 0.7f;
                    L[i] += v * (1.0f - std::max(0.0f, pans[k])); R[i] += v * (1.0f + std::min(0.0f, pans[k]));
                }
            }
        }
    }
private:
    struct Stone { bool on = false; int len = 0, src = 0, gap = 0, age = 0, next = 0, bounces = 0; float gain = 1, pan = 0; };
    DLine hist;
    Stone stones[8];
    int hailIn = 0;
    BQ bands[7];
    DLine ring[7];
    int ringLen[7] = {};
    float bandLvl[7] = {};
    int rbLen = 1, rbLeft = 0;
    PitchShifter auroraShift;
    FDNReverb auroraVerb;
    RandomWalk curtain[4];
    float cg[4] = {}, aurora = 0;
    R64 r;
};

// snow (freezes everything over its fade-in, holds, thaws) and heatwave (melts into a slow drifting smear,
// paulstretch-style random phases, a wobbling lowpass) on one STFT that rests while both are off
class SnowHeat
{
public:
    static constexpr int N = 4096, HOP = N / 4, BINS = N / 2 + 1;
    void prepare()
    {
        fft.init(N);
        for (int i = 0; i < N; ++i) win[i] = (float)(0.5 - 0.5 * std::cos(kTwoPiD * i / N));
        for (int k = 0; k < BINS; ++k) omega[k] = (float)((double)k * HOP / N - std::floor((double)k * HOP / N)); // turns
        for (auto& c : ch) std::memset(&c, 0, sizeof(c));
        for (int c = 0; c < 2; ++c) { lp1[c].reset(); lp2[c].reset(); }
    }
    void setTimes(float snowIn, float snowOut, float heatIn, float heatOut) { sIn = snowIn; sOut = snowOut; hIn = heatIn; hOut = heatOut; }
    float snow() const { return snowAmt; }
    float heat() const { return heatAmt; }
    void process(float* L, float* R, int n, bool snowOn, bool heatOn)
    {
        const float dt = 1.0f / (float)SR;
        if (!snowOn && !heatOn && snowAmt <= 0 && heatAmt <= 0 && hand <= 0) { frames = -8; hop = 0; return; } // resting: the output is untouched
        for (int i = 0; i < n; ++i)
        {
            snowAmt = snowOn ? std::min(1.0f, snowAmt + dt / sIn) : std::max(0.0f, snowAmt - dt / sOut);
            heatAmt = heatOn ? std::min(1.0f, heatAmt + dt / hIn) : std::max(0.0f, heatAmt - dt / hOut);
            const bool busy = snowAmt > 0 || heatAmt > 0 || snowOn || heatOn;
            const float in[2] = { L[i], R[i] };
            for (int c = 0; c < 2; ++c) ch[c].in[idx] = in[c];
            float wet[2] = { ch[0].out[idx], ch[1].out[idx] };
            ch[0].out[idx] = ch[1].out[idx] = 0;
            idx = (idx + 1) & (N - 1);
            if (busy) { if (++frames > 0 && ++hop >= HOP) { hop = 0; frame(); } }
            else { hop = 0; frames = -8; hand = 0; }
            // hand over to the resynthesis once it has heard a full window (40 ms), and back when it's clear
            const bool wantWet = busy && frames >= 4;
            hand += (wantWet ? 1.0f : -1.0f) * dt / 0.04f;
            hand = clampf(hand, 0, 1);
            if (hand <= 0) continue;
            // heat: an equal-power crossfade into the wash; snow: the resynthesis holds as it freezes
            const float hx = heatAmt * (float)kPiD * 0.5f;
            const float heatDry = snowAmt > 0 ? 0.0f : std::cos(hx);
            for (int c = 0; c < 2; ++c)
            {
                if ((i & 31) == 0)
                {
                    wob += 0.0f;
                    const double f = 10000.0 + 4000.0 * std::sin(wobA) * std::sin(wobB * 1.37);
                    lp1[c].lowpass(f, 0.707); lp2[c].lowpass(f, 0.707);
                }
                float y = wet[c];
                if (heatAmt > 0) { const float h = lp2[c].process(lp1[c].process(y)); y += heatAmt * (h - y); }
                const float out = snowAmt > 0 ? y : heatDry * in[c] + std::sin(hx) * y;
                (c == 0 ? L[i] : R[i]) = in[c] + hand * (out - in[c]);
            }
            wobA += 0.31 / SR * kTwoPiD; wobB += 0.17 / SR * kTwoPiD;
        }
    }
private:
    void frame()
    {
        const float a = snowAmt, follow = (1.0f - a) * (1.0f - a);
        const float heatFollow = (float)(1.0 - std::exp(-(double)HOP / SR / 8.0));
        for (auto& c : ch)
        {
            for (int i = 0; i < N; ++i) buf[i] = c.in[(idx + i) & (N - 1)] * win[i];
            fft.forward(buf, spec);
            for (int k = 0; k < BINS; ++k)
            {
                const float re = spec[2 * k], im = spec[2 * k + 1];
                const float m = std::sqrt(re * re + im * im), ph = atan2Turns(im, re);
                float d = ph - c.prev[k] - omega[k];
                d -= std::floor(d + 0.5f);
                c.prev[k] = ph;
                if (snowAmt > 0)
                {
                    c.mag[k] += follow * (m - c.mag[k]);
                    c.adv[k] += follow * (omega[k] + d - c.adv[k]);
                }
                else c.mag[k] += heatFollow * (m - c.mag[k]);
            }
            for (int k = 0; k < BINS; ++k)
            {
                float phase;
                if (snowAmt > 0)
                {
                    // tones (peaks) keep their phase running; the wash between them gets fresh random phases as it freezes
                    const bool peak = k > 1 && k < BINS - 2 && c.mag[k] > c.mag[k - 1] && c.mag[k] > c.mag[k + 1] && c.mag[k] > 2.0f * (c.mag[k - 2] + c.mag[k + 2]) * 0.5f;
                    c.out_[k] += c.adv[k];
                    c.out_[k] -= std::floor(c.out_[k]);
                    phase = peak || rng.uni() > a ? c.out_[k] : rng.uni();
                }
                else phase = rng.uni();
                spec[2 * k] = c.mag[k] * fcos(phase);
                spec[2 * k + 1] = c.mag[k] * fsin(phase);
            }
            spec[1] = 0; spec[2 * (BINS - 1) + 1] = 0;
            fft.inverse(spec, buf);
            const float ola = 1.0f / 1.5f;
            for (int i = 0; i < N; ++i) c.out[(idx + i) & (N - 1)] += buf[i] * win[i] * ola;
        }
    }
    struct Ch { float in[N], out[N], prev[BINS], mag[BINS], adv[BINS], out_[BINS]; };
    RealFFT fft;
    float win[N], omega[BINS], buf[N], spec[N + 2];
    Ch ch[2];
    BQ lp1[2], lp2[2];
    R64 rng;
    int idx = 0, hop = 0, frames = -8;
    float hand = 0, snowAmt = 0, heatAmt = 0, sIn = 10, sOut = 10, hIn = 10, hOut = 10, wob = 0;
    double wobA = 0, wobB = 0;
};

// the seven-colour burst: a dive (Doppler squeeze + rising rush of air), the boom (an N-wave double crack),
// then seven octave bands of the sound, red (110 Hz) first to violet (7 kHz), fanning out left to right and ringing
class Burst
{
public:
    void prepare()
    {
        line.prepare((int)(1.0 * SR));
        for (int b = 0; b < 7; ++b) { const double f = 110.0 * std::pow(2.0, b); band[b].bandpass(f, 1.6); ping[b].bandpass(f, 30.0); comb[b].prepare((int)(SR / f * 2) + 8); combLen[b] = (int)(SR / f); }
        rush.bandpass(300, 1.2);
    }
    bool start(float diveSec, float rainbowSec, float loud)
    {
        if (stage == 1) return false;
        diveLen = diveLeft = (int)(std::max(0.0f, diveSec) * SR);
        rbLen = (int)(rainbowSec * SR); rbAge = 0; gain = loud;
        stage = diveLen > 0 ? 1 : 2;
        boomAge = 0;
        return true;
    }
    float phase() const { return stage == 0 ? 0.0f : stage == 1 ? 1.0f - (float)diveLeft / std::max(1, diveLen) : 1.0f + std::min(1.0f, (float)rbAge / std::max(1, rbLen)); }
    // m: what it colours (mono). adds into L/R
    void process(const float* m, float* L, float* R, int n)
    {
        for (int i = 0; i < n; ++i)
        {
            const float x = m[i];
            line.push(x);
            if (stage == 0) continue;
            float l = 0, r = 0;
            if (stage == 1)
            {
                const float u = 1.0f - (float)diveLeft / diveLen, e = u * u;
                // the delay shrinks quicker and quicker: a Doppler rise of about five semitones by the end
                const float d = 2.0f + 0.25f * (float)SR * (1.0f - e) * (1.0f - e);
                const float y = line.read(d) * (0.4f + 0.6f * e);
                if ((i & 31) == 0) rush.bandpass(300.0 * std::pow(20.0, e), 1.2);
                const float a = rush.process(rng.bi()) * 0.35f * e;
                l = r = (y + a) * gain;
                if (--diveLeft <= 0) { stage = 2; boomAge = 0; rbAge = 0; }
            }
            else
            {
                // the boom: an N-wave, 160 ms, with a crack of noise at each shock
                if (boomAge < (int)(0.2 * SR))
                {
                    const float t = boomAge / (float)SR, T = 0.16f;
                    float nw = 0;
                    if (t < T) nw = 1.0f - 2.0f * t / T;
                    if (boomAge < (int)(0.004 * SR) || (t > T && t < T + 0.004f)) nw += 0.6f * rng.bi();
                    l += nw * 0.9f * gain; r += nw * 0.9f * gain;
                    ++boomAge;
                }
                const float p = (float)rbAge / std::max(1, rbLen);
                for (int b = 0; b < 7; ++b)
                {
                    const float start = 0.12f * b * (float)SR;
                    if (rbAge < start) continue;
                    const float age = (rbAge - start) / (float)SR;
                    const float env = std::min(1.0f, age / 0.05f) * std::max(0.0f, 1.0f - p);
                    float y = band[b].process(x) * env;
                    if (age < 0.002f) y += 0.4f;
                    y += ping[b].process(age < 0.003f ? rng.bi() : 0.0f) * 3.0f;
                    const float cv = comb[b].readInt(combLen[b] - 1);
                    comb[b].push(y + cv * 0.88f);
                    y = (y + 0.6f * cv) * gain;
                    const float pan = (b / 3.0f - 1.0f) * std::min(1.0f, age * 2.0f);
                    l += y * (1.0f - std::max(0.0f, pan)); r += y * (1.0f + std::min(0.0f, pan));
                }
                if (++rbAge > rbLen + (int)(SR)) stage = 0;
            }
            L[i] += l; R[i] += r;
        }
    }
private:
    DLine line;
    BQ band[7], ping[7], rush;
    DLine comb[7];
    int combLen[7] = {};
    R64 rng;
    int stage = 0, diveLen = 1, diveLeft = 0, rbLen = 1, rbAge = 0, boomAge = 0;
    float gain = 0.7f;
};

// the chalkboard master EQ: 24 drawn points (0..1, 0.5 = flat, +-24 dB) -> a 16-band graphic EQ
class MasterEq
{
public:
    float pts[24];
    MasterEq() { for (auto& p : pts) p = 0.5f; }
    static double bandFreq(int b) { return 25.0 * std::pow(640.0, (double)b / 15.0); }
    float dbAt(double f) const
    {
        const double t = clampf((float)(std::log(std::max(1.0, f) / 20.0) / std::log(1000.0)), 0, 1) * 23.0;
        const int i = std::min((int)t, 22);
        const float fr = (float)(t - i);
        return ((pts[i] + fr * (pts[i + 1] - pts[i])) - 0.5f) * 48.0f;
    }
    void update()
    {
        flat = true;
        for (int b = 0; b < 16; ++b)
        {
            float db = dbAt(bandFreq(b));
            // neighbouring bells overlap: take a little off so the sum follows the drawing
            db *= 0.72f;
            if (std::fabs(db) > 0.05f) flat = false;
            for (int c = 0; c < 2; ++c)
            {
                if (b == 0) bq[c][b].shelf(bandFreq(b) * 1.4, db, false);
                else if (b == 15) bq[c][b].shelf(bandFreq(b) / 1.4, db, true);
                else bq[c][b].peak(bandFreq(b), 1.0, db);
            }
        }
    }
    void process(float* L, float* R, int n)
    {
        if (flat) return;
        for (int i = 0; i < n; ++i)
        {
            float l = L[i], r = R[i];
            for (int b = 0; b < 16; ++b) { l = bq[0][b].process(l); r = bq[1][b].process(r); }
            L[i] = l; R[i] = r;
        }
    }
    bool flat = true;
private:
    BQ bq[2][16];
};
} // namespace bal
} // namespace tf
