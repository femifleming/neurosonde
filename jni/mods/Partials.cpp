// Partials for the tablet: the additive synth from ~/partials (after the Harmor manual), rebuilt for
// a Cortex-A9. Per voice: up to 128 harmonics x up to 5 unison copies, computed at control rate
// (every 64 samples) and rendered by a bank of rotating phasors (one complex multiply per partial per
// sample, laid out so NEON vectorises it).
//
// Per-partial chain (the original's unit order): timbre A/B (drawn) blended -> tilt / odd-even ->
// stretch + prism (partial ratios) -> resynthesis frames mixed in -> harmonic blur -> pluck ->
// filter (19 shapes incl. a drawn one, 10 resonance shapes, envelope, LFO, key tracking) -> phaser ->
// volume envelope. Then drive, chorus, ping-pong delay and a room.
//
// Resynthesis: a sample (Tap grab or file, slot 0) is analysed on a worker thread into harmonic frames
// (FFT 2048 / hop 512, per-frame pitch from the autocorrelation), then played on the keys: either at the
// played pitch (timbre only) or following the recording's own melody, scrubbed by a finger (zone 1).
#include "Module.h"
#include "Dsp.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>

namespace tf
{
namespace pa
{
enum
{
    VOL, MORPH, BLEND, NPART, NVOICE, STRETCH, ODDEVEN, PRISM, PHRAND, TILT,
    FTYPE, FFREQ, FWIDTH, FRES, FRESW, FRESTYPE, FKB, FENV, FLFORATE, FLFODEPTH,
    PHMIX, PHWIDTH, PHOFS, PHSPEED, BLUR, BLURA, BLURD, PLUCK, UNI, UNIDET,
    UNIPAN, AA, AD, AS, AR, FA, FD, FS, FR, GLIDE,
    VIBD, VIBR, YTGT, MONO, SUB, DRIVE, CHORUS, DLMIX, DLTIME, DLFB,
    RVMIX, RVSIZE, RSON, RSMIX, RSSPEED, RSLOOP, RSSTART, RSFORM, RSSHARP, RSPITCH,
    VELSENS, NGLOBAL,
    HA = 64, HB = 112, HC = 160, NPARAMS = 184
};
constexpr int NBAR = 48, NCURVE = 24, MAXH = 128, MAXU = 5, MAXV = 8, CB = 256, RSH = 96;

// sin and cos of w in [0, pi] (a phasor increment): Taylor to x^11 after folding into [0, pi/2], ~1e-7
inline void sinCos(float w, float& sn, float& cs)
{
    auto s0 = [](float x) { const float x2 = x * x; return x * (1.0f + x2 * (-1.0f / 6 + x2 * (1.0f / 120 + x2 * (-1.0f / 5040 + x2 * (1.0f / 362880 + x2 * (-1.0f / 39916800)))))); };
    const float h = 1.5707963268f;
    w = clampf(w, 0.0f, 3.1415926536f);
    sn = w <= h ? s0(w) : s0(3.1415926536f - w);
    cs = w <= h ? s0(h - w) : -s0(w - h);
}
struct Tabs
{
    float log2n[MAXH + 2], barPos[MAXH + 2];
    Tabs()
    {
        for (int n = 1; n <= MAXH + 1; ++n)
        {
            log2n[n] = std::log2((float)n);
            barPos[n] = n <= 32 ? (float)(n - 1) : 31.0f + 16.0f * std::log((float)n / 32.0f) / std::log(4.0f);
        }
        log2n[0] = 0; barPos[0] = 0;
    }
};
static const Tabs gT;
// start phases for new voices (built at load time, never on the audio thread)
struct PhaseTab { float c[1024], s[1024]; PhaseTab() { for (int i = 0; i < 1024; ++i) { c[i] = std::cos(6.2831853f * i / 1024.0f); s[i] = std::sin(6.2831853f * i / 1024.0f); } } };
static const PhaseTab gPhase;

// bar i (0..47) -> harmonic number: 1..32 exact, then 16 log bands up to 128
inline float barHarm(int i) { return i < 32 ? (float)(i + 1) : 32.0f * std::pow(4.0f, (float)(i - 31) / 16.0f); }
inline float harmBarPos(float n) { return n <= 32.0f ? n - 1.0f : 31.0f + 16.0f * std::log(n / 32.0f) / std::log(4.0f); }

static ParamSpec gSpecs[NPARAMS];
static char gNames[NPARAMS][12];
static char gLabels[NPARAMS][20];

static void buildSpecs()
{
    static bool built = false;
    if (built) return;
    built = true;
    auto S = [](int i, const char* n, const char* l, float mn, float mx, float d, int c, const char* u) { gSpecs[i] = { n, mn, mx, d, c, u, l }; };
    S(VOL, "vol", "volume", -40, 6, -4, LIN, "dB");
    S(MORPH, "morph", "timbre a↔b", 0, 1, 0, LIN, "");
    S(BLEND, "blend", "blend", 0, 4, 0, INT, "");
    S(NPART, "partials", "partials", 8, 128, 48, INT, "");
    S(NVOICE, "voices", "voices", 1, 8, 6, INT, "");
    S(STRETCH, "stretch", "stretch", -1, 1, 0, LIN, "");
    S(ODDEVEN, "oddeven", "odd · even", -1, 1, 0, LIN, "");
    S(PRISM, "prism", "prism", -1, 1, 0, LIN, "");
    S(PHRAND, "phrand", "phase random", 0, 1, 0, LIN, "");
    S(TILT, "tilt", "tilt", -1, 1, 0, LIN, "");
    S(FTYPE, "ftype", "filter shape", 0, 17, 1, INT, "");
    S(FFREQ, "ffreq", "frequency", 0, 1, 0.78f, LIN, "");
    S(FWIDTH, "fwidth", "width", 0, 1, 0.5f, LIN, "");
    S(FRES, "fres", "resonance", 0, 1, 0.15f, LIN, "");
    S(FRESW, "fresw", "res width", 0, 1, 0.4f, LIN, "");
    S(FRESTYPE, "frestype", "res shape", 0, 9, 0, INT, "");
    S(FKB, "fkb", "key track", -2, 2, 0.5f, LIN, "");
    S(FENV, "fenv", "env amount", -1, 1, 0.2f, LIN, "");
    S(FLFORATE, "flforate", "lfo rate", 0.05f, 20, 0.6f, EXP, "Hz");
    S(FLFODEPTH, "flfodepth", "lfo depth", 0, 1, 0, LIN, "");
    S(PHMIX, "phmix", "phaser", 0, 1, 0, LIN, "");
    S(PHWIDTH, "phwidth", "phaser width", 0, 1, 0.5f, LIN, "");
    S(PHOFS, "phofs", "phaser offset", 0, 1, 0, LIN, "");
    S(PHSPEED, "phspeed", "phaser speed", -1, 1, 0.25f, LIN, "");
    S(BLUR, "blur", "harmonic blur", 0, 1, 0, LIN, "");
    S(BLURA, "blura", "time blur in", 0, 1, 0, LIN, "");
    S(BLURD, "blurd", "time blur out", 0, 1, 0, LIN, "");
    S(PLUCK, "pluck", "pluck", 0, 1, 0, LIN, "");
    S(UNI, "uni", "unison", 1, 5, 1, INT, "");
    S(UNIDET, "unidet", "unison detune", 0, 1, 0.3f, LIN, "");
    S(UNIPAN, "unipan", "unison width", 0, 1, 0.7f, LIN, "");
    S(AA, "aa", "attack", 1, 4000, 4, EXP, "ms");
    S(AD, "ad", "decay", 5, 8000, 400, EXP, "ms");
    S(AS, "as", "sustain", 0, 1, 0.75f, LIN, "");
    S(AR, "ar", "release", 5, 8000, 300, EXP, "ms");
    S(FA, "fa", "f attack", 1, 4000, 2, EXP, "ms");
    S(FD, "fd", "f decay", 5, 8000, 600, EXP, "ms");
    S(FS, "fs", "f sustain", 0, 1, 0.3f, LIN, "");
    S(FR, "fr", "f release", 5, 8000, 400, EXP, "ms");
    S(GLIDE, "glide", "glide", 1, 2000, 1, EXP, "ms");
    S(VIBD, "vibd", "vibrato", 0, 100, 0, LIN, "ct");
    S(VIBR, "vibr", "vibrato rate", 0.5f, 12, 5, EXP, "Hz");
    S(YTGT, "ytarget", "finger height", 0, 2, 2, INT, "");
    S(MONO, "mono", "mono legato", 0, 1, 0, BOOL, "");
    S(SUB, "sub", "sub octave", 0, 1, 0, LIN, "");
    S(DRIVE, "drive", "drive", 0, 1, 0, LIN, "");
    S(CHORUS, "chorus", "chorus", 0, 1, 0.15f, LIN, "");
    S(DLMIX, "dlmix", "delay", 0, 1, 0, LIN, "");
    S(DLTIME, "dltime", "delay time", 20, 1500, 375, EXP, "ms");
    S(DLFB, "dlfb", "feedback", 0, 0.95f, 0.4f, LIN, "");
    S(RVMIX, "rvmix", "room", 0, 1, 0.18f, LIN, "");
    S(RVSIZE, "rvsize", "room size", 0, 1, 0.6f, LIN, "");
    S(RSON, "rson", "resynth", 0, 1, 0, BOOL, "");
    S(RSMIX, "rsmix", "image mix", 0, 1, 1, LIN, "");
    S(RSSPEED, "rsspeed", "image speed", -2, 2, 1, LIN, "x");
    S(RSLOOP, "rsloop", "looping", 0, 2, 1, INT, "");
    S(RSSTART, "rsstart", "start", 0, 1, 0, LIN, "");
    S(RSFORM, "rsform", "formant", -24, 24, 0, LIN, "st");
    S(RSSHARP, "rssharp", "sharpen", 0, 1, 0, LIN, "");
    S(RSPITCH, "rspitch", "image pitch", 0, 1, 0, INT, "");
    S(VELSENS, "velsens", "velocity", 0, 1, 0.6f, LIN, "");
    for (int i = NGLOBAL; i < HA; ++i) S(i, "", "", 0, 1, 0, LIN, "");
    for (int i = NGLOBAL; i < HA; ++i)
    {
        std::snprintf(gNames[i], sizeof(gNames[i]), "spare%d", i);
        gSpecs[i].name = gNames[i];
        gSpecs[i].label = gNames[i];
    }
    for (int i = 0; i < NBAR; ++i)
    {
        const float h = barHarm(i);
        // A: saw (1/h amplitude). B: odd harmonics (square-like); log bands get the band average.
        const float a = std::sqrt(1.0f / h);
        const float b = i < 32 ? (((i + 1) & 1) ? std::sqrt(1.0f / h) : 0.0f) : 0.7f * std::sqrt(1.0f / h);
        std::snprintf(gNames[HA + i], 12, "a%d", i + 1);
        std::snprintf(gNames[HB + i], 12, "b%d", i + 1);
        std::snprintf(gLabels[HA + i], 20, "a h%d", (int)std::round(h));
        std::snprintf(gLabels[HB + i], 20, "b h%d", (int)std::round(h));
        gSpecs[HA + i] = { gNames[HA + i], 0, 1, a, LIN, "", gLabels[HA + i] };
        gSpecs[HB + i] = { gNames[HB + i], 0, 1, b, LIN, "", gLabels[HB + i] };
    }
    for (int i = 0; i < NCURVE; ++i)
    {
        // default drawn filter: a band pass with a shoulder
        const float x = (float)i / (NCURVE - 1);
        const float d = std::exp(-std::pow((x - 0.5f) * 5.0f, 2.0f)) + 0.35f * std::exp(-std::pow((x - 0.72f) * 14.0f, 2.0f));
        std::snprintf(gNames[HC + i], 12, "c%d", i + 1);
        std::snprintf(gLabels[HC + i], 20, "curve %d", i + 1);
        gSpecs[HC + i] = { gNames[HC + i], 0, 1, clampf(d, 0, 1), LIN, "", gLabels[HC + i] };
    }
}

// 2^x to ~1e-6 relative (polynomial on the fraction, exponent from the bits): the per-partial shapes run it a lot
inline float fexp2(float x)
{
    x = clampf(x, -60.0f, 60.0f);
    const float fi = std::floor(x), f = x - fi;
    const float p = 1.0f + f * (0.6931472f + f * (0.2402265f + f * (0.0555041f + f * (0.0096181f + f * 0.0013334f))));
    union { float f; int32_t i; } u;
    u.i = ((int32_t)fi + 127) << 23;
    return p * u.f;
}
inline float fexp(float x) { return fexp2(x * 1.4426950f); }

// ---- the original's filter and resonance shapes (Engine.h filterShape / resShape)
inline float filterShape(int type, float d, const float* custom)
{
    const float ad = std::fabs(d);
    switch (type)
    {
        case 0: return d < 0 ? 1.0f : std::max(0.0f, 1.0f - d);
        case 1: return 1.0f / std::sqrt(1.0f + fexp2(4.0f * d));
        case 2: return 1.0f / std::sqrt(1.0f + fexp2(8.0f * d));
        case 3: return 1.0f / std::sqrt(1.0f + fexp2(2.0f * d));
        case 4: return d > 0 ? 1.0f : std::max(0.0f, 1.0f + d);
        case 5: return 1.0f / std::sqrt(1.0f + fexp2(-4.0f * d));
        case 6: return 1.0f / std::sqrt(1.0f + fexp2(-8.0f * d));
        case 7: return 1.0f / std::sqrt(1.0f + fexp2(-2.0f * d));
        case 8: return std::max(0.0f, 1.0f - ad);
        case 9: { const float q = fexp2(d) - fexp2(-d); return 1.0f / std::sqrt(1.0f + 1.5f * q * q); }
        case 10: return ad < 1.0f ? 1.0f : std::max(0.0f, 2.0f - ad);
        case 11: return 0.15f + 0.85f * std::max(0.0f, 1.0f - ad);
        case 12: return 1.0f - std::max(0.0f, 1.0f - ad);
        case 13: return 1.0f - fexp(-8.0f * d * d);
        case 14: return 0.5f + 0.5f * std::cos(kPi * d);
        case 15: return (0.5f + 0.5f * std::cos(kPi * d)) * std::max(0.0f, 1.0f - ad * 0.25f);
        case 16: { const float c = std::cos(1.5707963f * clampf(d, -1, 1)); return c * c * c * c; }
        default:
        {
            const float x = clampf(d * 0.125f + 0.5f, 0, 1) * (NCURVE - 1);
            const int i = (int)x, j = std::min(NCURVE - 1, i + 1);
            return custom[i] + (custom[j] - custom[i]) * (x - (float)i);
        }
    }
}

inline float resShape(int type, float d, Rng& r)
{
    const float ad = std::fabs(d);
    switch (type)
    {
        case 0: return fexp(-8.0f * d * d);
        case 1: { const float t = std::max(0.0f, 1.0f - ad); return t * std::sqrt(t); }
        case 2: return (ad < 1.0f ? 0.4f : 0.4f * std::max(0.0f, 1.5f - ad) * 2.0f) + 0.6f * fexp(-14.0f * d * d);
        case 3: return 0.45f * std::max(0.0f, 1.0f - ad * 0.4f) + 0.55f * std::max(0.0f, 1.0f - ad * 2.0f);
        case 4: return 1.0f / (1.0f + d * d);
        case 5: return std::max(0.0f, 1.0f - std::fabs(ad - 0.9f) * 1.6f);
        case 6: return fexp(-5.0f * (ad - 1.0f) * (ad - 1.0f)) - 0.18f * fexp(-5.0f * d * d);
        case 7: return fexp(-24.0f * (ad - 0.6f) * (ad - 0.6f)) - 0.2f * fexp(-30.0f * d * d);
        case 8: return fexp(-2.0f * d * d) * 2.0f * r.uni();
        default: return fexp(-(d < 0 ? 2.0f : 6.0f) * d * d) - (d > 0 ? 0.16f * fexp(-2.0f * (d - 1.3f) * (d - 1.3f)) : 0.0f);
    }
}

// ---- analysed sample
struct Image
{
    int frames = 0;
    float hopSec = 512.0f / 44100.0f;
    std::vector<float> amp; // frames x RSH, normalised so the loudest frame's power is 1
    std::vector<float> f0;  // per frame, Hz
    float medianF0 = 261.6f;
};

struct Env // ADSR at control rate (seconds); linear attack, exponential decay / release
{
    int stage = 0; // 0 idle 1 a 2 d 3 s 4 r
    float v = 0;
    void on() { stage = 1; }
    void off() { if (stage) stage = 4; }
    float tick(float dt, float a, float d, float s, float r)
    {
        switch (stage)
        {
            case 1: v += dt / std::max(0.001f, a); if (v >= 1) { v = 1; stage = 2; } break;
            case 2: v += (s - v) * (1.0f - std::exp(-dt * 3.0f / std::max(0.005f, d))); if (std::fabs(v - s) < 1e-4f) stage = 3; break;
            case 3: v = s; break;
            case 4: v -= v * (1.0f - std::exp(-dt * 3.0f / std::max(0.005f, r))); if (v < 1e-4f) { v = 0; stage = 0; } break;
            default: break;
        }
        return v;
    }
};

struct Voice
{
    bool active = false, gate = false;
    int tag = -1;
    int64_t order = 0;
    float note = 60, target = 60, vel = 0.8f, timbre = 0.5f;
    float age = 0, rsPos = 0, rsDir = 1, vibPh = 0;
    Env amp, filt;
    int nOsc = 0;
    // oscillators: index u * MAXH + n
    alignas(16) float re[MAXH * MAXU], im[MAXH * MAXU], c[MAXH * MAXU], s[MAXH * MAXU];
    alignas(16) float aL[MAXH * MAXU], aR[MAXH * MAXU], dL[MAXH * MAXU], dR[MAXH * MAXU];
    float blur[MAXH];
    float coefKey = -1;
    float subRe = 1, subIm = 0, subA = 0, subC = 1, subS = 0;
    Rng rng;
};
}

using namespace pa;

class Partials : public Module
{
public:
    Partials() { buildSpecs(); }
    int id() const override { return M_PARTIALS; }
    const char* name() const override { return "partials"; }
    const ParamSpec* specs(int& n) const override { n = NPARAMS; return gSpecs; }
    bool takesInput() const override { return false; }

    void prepare() override
    {
        for (int v = 0; v < MAXV; ++v) { voices[v] = new Voice(); voices[v]->rng = Rng(0x9e3779b9u * (v + 1)); }
        dlL.init(70000); dlR.init(70000);
        chL.init(4096); chR.init(4096);
        verb.init();
        std::memset(peaks, 0, sizeof(peaks));
        std::memset(sono, 0, sizeof(sono));
        worker = std::thread([this]() { threadBackground(); work(); });
        worker.detach();
    }

    // ---------------------------------------------------------------- events
    void onEvent(const Event& e) override
    {
        switch (e.type)
        {
            case EV_NOTE_ON: noteOn(e.a, e.x, e.y, e.z); break;
            case EV_NOTE_MOVE:
                for (Voice* v : voices) if (v->active && v->tag == e.a && v->gate) { v->target = e.x; v->timbre = e.z; }
                break;
            case EV_NOTE_OFF: noteOff(e.a); break;
            case EV_ALL_OFF: for (Voice* v : voices) { v->gate = false; v->amp.off(); v->filt.off(); } nHeld = 0; break;
            case EV_TOUCH:
                if (e.a == 1)
                {
                    if (e.b == 0 || e.b == 1) { scrubbing = true; scrubPos = clampf(e.x, 0, 1); }
                    else scrubbing = false;
                }
                break;
            case EV_CMD:
                if (e.a == 3 && smp) job.store(smp);           // analyse again
                if (e.a == 4) { Image* im = cur; cur = nullptr; if (im) retire.store(im); } // forget the image
                break;
            default: break;
        }
    }

    // switched on: page in the voices, delay lines and room here (UI thread), not in the first audio block
    void warm() override
    {
        for (Voice* v : voices) if (v) touch(v, sizeof(Voice));
        touch(dlL.buf.data(), dlL.buf.size() * sizeof(float));
        touch(dlR.buf.data(), dlR.buf.size() * sizeof(float));
        touch(chL.buf.data(), chL.buf.size() * sizeof(float));
        touch(chR.buf.data(), chR.buf.size() * sizeof(float));
        for (auto& d : verb.d) touch(d.buf.data(), d.buf.size() * sizeof(float));
        touch(verb.pre.buf.data(), verb.pre.buf.size() * sizeof(float));
        touch(peaks, sizeof(peaks));
        touch(sono, sizeof(sono));
        touch(this, sizeof(*this));
    }

    SampleBuf* adoptSample(int slot, SampleBuf* s) override
    {
        if (slot != 0 || busy.load()) return s;          // still analysing the last one: refuse
        SampleBuf* old = smp;
        smp = s;
        std::memcpy(peaks, s->peaks.data(), sizeof(float) * std::min<size_t>(2048, s->peaks.size()));
        npeaks = (int)std::min<size_t>(2048, s->peaks.size());
        busy.store(true);
        job.store(s);
        return old;
    }

    int readArray(int which, float* out, int max) override
    {
        if (which == 1) { const int n = std::min(max, npeaks); std::memcpy(out, peaks, sizeof(float) * n); return n; }
        if (which == 2) { const int n = std::min(max, 128 * 32); std::memcpy(out, sono, sizeof(float) * n); return n; }
        return 0;
    }

    void reset() override
    {
        for (Voice* v : voices) { v->active = false; v->gate = false; v->amp.stage = 0; v->amp.v = 0; v->filt.stage = 0; }
        dlL.clear(); dlR.clear(); chL.clear(); chR.clear(); verb.clear();
        nHeld = 0;
    }

    // ---------------------------------------------------------------- audio
    void process(const float*, const float*, float* outL, float* outR, int n) override
    {
        // a new image from the worker?
        if (Image* im = fresh.exchange(nullptr))
        {
            if (cur) retire.store(cur);
            cur = im;
        }
        std::memset(outL, 0, sizeof(float) * n);
        std::memset(outR, 0, sizeof(float) * n);
        int done = 0;
        while (done < n)
        {
            if (phase == 0) control();
            const int m = std::min(n - done, CB - phase);
            render(outL + done, outR + done, m);
            phase = (phase + m) % CB;
            done += m;
        }
        fx(outL, outR, n);
        setState(2, busy.load() ? 1.0f : (cur ? 2.0f : 0.0f));
        setState(3, cur ? (float)cur->frames : 0.0f);
        setState(4, cur ? ftom(cur->medianF0) : 0.0f);
    }

private:
    Voice* voices[MAXV] = {};
    int64_t orderCount = 0;
    int phase = 0;
    float qs = 1.0f; // smoothed quality
    int heldTags[16];
    float heldNotes[16];
    int nHeld = 0;
    float lastNote = 60;
    float lfoPh = 0, phClock = 0;
    bool scrubbing = false;
    float scrubPos = 0;
    // fx
    Delay dlL, dlR, chL, chR;
    MiniVerb verb;
    float chPh = 0;
    OnePole dlTone[2];
    // sample + image
    SampleBuf* smp = nullptr;
    float peaks[2048];
    int npeaks = 0;
    float sono[128 * 32];
    Image* cur = nullptr;
    std::atomic<Image*> fresh { nullptr }, retire { nullptr };
    std::atomic<SampleBuf*> job { nullptr };
    std::atomic<bool> busy { false };
    std::thread worker;
    // scratch (control)
    float tabA[MAXH + 1], tabB[MAXH + 1], curve[NCURVE];

    float P(int i) const { return p(i); }

    // ------------------------------------------------------------ notes
    Voice* findFree()
    {
        // overload guard: fewer voices for new notes (ringing ones finish)
        const int nv = clampi((int)std::lround(P(NVOICE) * EngineApi::quality()), 1, MAXV);
        Voice* best = nullptr;
        for (int i = 0; i < nv; ++i) if (!voices[i]->active) return voices[i];
        // steal: released first, then oldest
        for (int i = 0; i < nv; ++i)
        {
            Voice* v = voices[i];
            if (!best) { best = v; continue; }
            const bool vr = !v->gate, br = !best->gate;
            if (vr != br) { if (vr) best = v; continue; }
            if (v->order < best->order) best = v;
        }
        return best;
    }

    void startVoice(Voice* v, int tag, float pitch, float vel, float z, bool legato)
    {
        const bool wasActive = v->active;
        v->tag = tag;
        v->target = pitch;
        v->timbre = z;
        v->vel = vel;
        v->order = ++orderCount;
        if (!legato)
        {
            v->note = P(GLIDE) > 2.0f && wasActive ? v->note : (P(GLIDE) > 2.0f ? lastNote : pitch);
            v->age = 0;
            v->rsPos = P(RSSTART);
            v->rsDir = P(RSSPEED) < 0 ? -1.0f : 1.0f;
            v->amp.on();
            v->filt.on();
            if (!wasActive) { seedPhases(v); v->coefKey = -1; }
            for (float& b : v->blur) b = 0;
        }
        v->active = true;
        v->gate = true;
        lastNote = pitch;
    }

    void seedPhases(Voice* v)
    {
        // a note-on runs on the audio thread: start phases come from a table (was 1280 cos/sin per new voice)
        const PhaseTab& tab = gPhase;
        const float pr = P(PHRAND);
        for (int k = 0; k < MAXH * MAXU; ++k)
        {
            const int idx = (int)((0.25f + pr * v->rng.uni()) * 1024.0f) & 1023;
            v->re[k] = tab.c[idx]; v->im[k] = tab.s[idx];
            v->aL[k] = v->aR[k] = v->dL[k] = v->dR[k] = 0;
        }
        v->subRe = 1; v->subIm = 0; v->subA = 0;
    }

    void noteOn(int tag, float pitch, float vel, float z)
    {
        vel = clampf(vel, 0, 1);
        if (P(MONO) > 0.5f)
        {
            if (nHeld < 16) { heldTags[nHeld] = tag; heldNotes[nHeld] = pitch; ++nHeld; }
            Voice* v = voices[0];
            const bool legato = v->active && v->gate;
            startVoice(v, tag, pitch, vel, z, legato);
            return;
        }
        for (Voice* v : voices) if (v->active && v->tag == tag) { startVoice(v, tag, pitch, vel, z, false); return; }
        startVoice(findFree(), tag, pitch, vel, z, false);
    }

    void noteOff(int tag)
    {
        if (P(MONO) > 0.5f)
        {
            int k = -1;
            for (int i = 0; i < nHeld; ++i) if (heldTags[i] == tag) k = i;
            if (k >= 0) { for (int i = k; i < nHeld - 1; ++i) { heldTags[i] = heldTags[i + 1]; heldNotes[i] = heldNotes[i + 1]; } --nHeld; }
            Voice* v = voices[0];
            if (nHeld > 0) { v->tag = heldTags[nHeld - 1]; v->target = heldNotes[nHeld - 1]; return; }
            if (v->tag == tag || true) { v->gate = false; v->amp.off(); v->filt.off(); }
            return;
        }
        for (Voice* v : voices) if (v->active && v->tag == tag && v->gate) { v->gate = false; v->amp.off(); v->filt.off(); }
    }

    // ------------------------------------------------------------ control rate: every partial of every voice
    void control()
    {
        const float dt = (float)CB / kSR;
        // overload guard: follow EngineApi::quality() slowly so partials and unison copies fade, never jump
        const float qt = clampf(EngineApi::quality(), 0.25f, 1.0f);
        qs += (qt - qs) * 0.02f;
        if (std::fabs(qt - qs) < 0.002f) qs = qt;
        // drawn tables, expanded to harmonics 1..128
        for (int i = 0; i < NCURVE; ++i) curve[i] = P(HC + i);
        for (int h = 1; h <= MAXH; ++h)
        {
            const float pos = gT.barPos[h];
            const int i = clampi((int)pos, 0, NBAR - 1), j = std::min(NBAR - 1, i + 1);
            const float f = clampf(pos - (float)i, 0, 1);
            const float ya = P(HA + i) + (P(HA + j) - P(HA + i)) * f, yb = P(HB + i) + (P(HB + j) - P(HB + i)) * f;
            tabA[h] = ya * ya;
            tabB[h] = yb * yb;
        }
        lfoPh += P(FLFORATE) * dt;
        if (lfoPh > 1) lfoPh -= 1;
        const float lfo = std::sin(kTwoPi * lfoPh);
        const float sp = P(PHSPEED);
        phClock += sp * sp * sp * 2.0f * dt;
        phClock -= std::floor(phClock);

        int active = 0;
        Voice* newest = nullptr;
        for (Voice* v : voices)
        {
            if (!v->active) continue;
            ++active;
            voiceControl(v, dt, lfo);
            if (!newest || v->order > newest->order) newest = v;
        }
        setState(1, (float)active);
        if (newest) setState(0, cur && cur->frames > 0 ? newest->rsPos : 0.0f);
    }

    void voiceControl(Voice* v, float dt, float lfo)
    {
        const float aenv = v->amp.tick(dt, P(AA) * 0.001f, P(AD) * 0.001f, P(AS), P(AR) * 0.001f);
        const float fenv = v->filt.tick(dt, P(FA) * 0.001f, P(FD) * 0.001f, P(FS), P(FR) * 0.001f);
        if (v->amp.stage == 0) { v->active = false; v->gate = false; for (int k = 0; k < v->nOsc; ++k) { v->aL[k] = v->aR[k] = v->dL[k] = v->dR[k] = 0; } return; }
        v->age += dt;
        // pitch: glide toward the target
        const float g = P(GLIDE);
        if (g <= 2.0f) v->note = v->target;
        else v->note += (v->target - v->note) * (1.0f - std::exp(-dt / (g * 0.001f * 0.5f)));
        v->vibPh += P(VIBR) * dt;
        if (v->vibPh > 1) v->vibPh -= 1;
        float pitch = v->note + P(VIBD) * 0.01f * std::sin(kTwoPi * v->vibPh);

        // resynthesis frame
        const Image* im = cur;
        const bool rs = P(RSON) > 0.5f && im && im->frames > 1;
        float frame[RSH];
        float frameF0 = 0;
        if (rs)
        {
            if (scrubbing) v->rsPos += (scrubPos - v->rsPos) * 0.3f;
            else
            {
                const float spd = P(RSSPEED);
                const float durN = (float)im->frames * im->hopSec;
                v->rsPos += std::fabs(spd) * v->rsDir * dt / std::max(0.05f, durN);
                const int loop = (int)P(RSLOOP);
                if (v->rsPos > 1 || v->rsPos < 0)
                {
                    if (loop == 0) v->rsPos = clampf(v->rsPos, 0, 1);
                    else if (loop == 1) v->rsPos -= std::floor(v->rsPos);
                    else { v->rsDir = -v->rsDir; v->rsPos = clampf(v->rsPos, 0, 1); }
                }
            }
            const float fp = clampf(v->rsPos, 0, 1) * (im->frames - 1);
            const int f0i = (int)fp, f1i = std::min(im->frames - 1, f0i + 1);
            const float t = fp - (float)f0i;
            const float* A = &im->amp[(size_t)f0i * RSH];
            const float* B = &im->amp[(size_t)f1i * RSH];
            for (int h = 0; h < RSH; ++h) frame[h] = A[h] + (B[h] - A[h]) * t;
            frameF0 = im->f0[f0i] + (im->f0[f1i] - im->f0[f0i]) * t;
            const float sh = P(RSSHARP);
            if (sh > 0.001f)
            {
                float mx = 1e-9f;
                for (int h = 0; h < RSH; ++h) mx = std::max(mx, frame[h]);
                for (int h = 0; h < RSH; ++h) frame[h] = mx * std::pow(frame[h] / mx, 1.0f + sh * 2.0f);
            }
            if (P(RSPITCH) > 0.5f && frameF0 > 20.0f) pitch += ftom(frameF0) - ftom(im->medianF0);
        }
        const float f0 = mtof(pitch);
        const float lkey = std::log2(f0 / 261.6256f);

        // partial count (clamped so unison copies stay inside the budget)
        // at reduced quality: fewer unison copies and partials (the removed ones ramp out over a block)
        const int U = clampi(qs >= 0.999f ? (int)P(UNI) : (int)std::lround(P(UNI) * qs), 1, MAXU);
        int K = clampi((int)P(NPART), 8, MAXH);
        if (qs < 0.999f) K = std::max(8, (int)(K * qs));
        K = std::min(K, 256 / U);
        const float nyqH = 19000.0f / f0;
        int Kuse = std::min(K, (int)nyqH);
        if (Kuse < 1) Kuse = 1;

        // timbre: blend A/B, finger height can push the morph
        const int yt = (int)P(YTGT);
        const float zz = v->timbre - 0.5f;
        const float morph = clampf(P(MORPH) + ((yt == 0 || yt == 2) ? zz * 1.2f : 0.0f), 0, 1);
        const int blend = (int)P(BLEND);
        const float tilt = P(TILT), oe = P(ODDEVEN), stretch = P(STRETCH), prism = P(PRISM);
        float a[MAXH + 1], rat[MAXH + 1], lf[MAXH + 1];
        float pow0 = 1e-9f;
        for (int n = 1; n <= Kuse; ++n)
        {
            const float A = tabA[n], B = tabB[n];
            float x;
            switch (blend)
            {
                case 1: x = std::max(0.0f, A - morph * B); break;
                case 2: x = A * (1.0f - morph + morph * std::sqrt(B)); break;
                case 3: x = A + (std::max(A, B) - A) * morph; break;
                case 4: x = A + (std::min(A, B) - A) * morph; break;
                default: x = A + (B - A) * morph; break;
            }
            if (tilt != 0.0f) x *= fexp2(tilt * gT.log2n[n]);
            if (n > 1)
            {
                if (oe > 0 && (n & 1) == 0) x *= 1.0f - oe;
                if (oe < 0 && (n & 1) == 1) x *= 1.0f + oe;
            }
            a[n] = x;
            pow0 += x * x;
            float r = 1.0f;
            if (n > 1) r = std::max(0.05f, 1.0f + (float)(n - 1) * (1.0f + stretch * 0.03f * (float)(n - 1)));
            if (n > 1 && std::fabs(prism) > 1e-4f) r = std::max(0.05f, r + prism * 0.5f * std::sin(kTwoPi * gT.log2n[n]));
            rat[n] = r;
        }
        float norm = 0.45f / std::sqrt(pow0);
        if (rs)
        {
            const float mix = P(RSMIX);
            const float form = std::exp2(-P(RSFORM) / 12.0f);
            for (int n = 1; n <= Kuse; ++n)
            {
                const float src = (float)n * form - 1.0f;
                float y = 0;
                if (src >= 0 && src < RSH - 1) { const int i = (int)src; const float t = src - (float)i; y = frame[i] + (frame[i + 1] - frame[i]) * t; }
                a[n] = a[n] * norm * (1.0f - mix) + y * 0.45f * mix;
            }
            norm = 1.0f;
        }
        const float lf0 = std::log2(f0);
        const bool plain = stretch == 0.0f && std::fabs(prism) <= 1e-4f;
        for (int n = 1; n <= Kuse; ++n) { a[n] *= norm; lf[n] = lf0 + (plain ? gT.log2n[n] : std::log2(rat[n])); }

        // harmonic blur (the original's two max passes over the amplitude x ratio curve)
        const float hb = P(BLUR);
        if (hb > 1e-3f && Kuse > 1)
        {
            const float ru = std::log2(std::max(1e-4f, hb)), rd = std::log2(std::max(1e-4f, std::pow(hb, 1.5f)));
            float up[MAXH + 1], tmp[MAXH + 1];
            for (int n = 1; n <= Kuse; ++n) tmp[n] = a[n] * rat[n];
            float y = tmp[1];
            up[1] = y;
            for (int n = 2; n <= Kuse; ++n) { y = std::max(tmp[n], y * fexp2(ru * (lf[n] - lf[n - 1]))); up[n] = y; }
            y = up[Kuse];
            for (int n = Kuse - 1; n >= 1; --n) { y = std::max(up[n], y * fexp2(rd * (lf[n + 1] - lf[n]))); up[n] = y; }
            for (int n = 1; n <= Kuse; ++n) a[n] = std::max(tmp[n], up[n]) / rat[n];
        }
        const float ba = P(BLURA), bd = P(BLURD);
        if (ba > 1e-3f || bd > 1e-3f)
        {
            const float ca = ba > 1e-3f ? 1.0f - std::exp(-dt / (ba * ba * 4.0f)) : 1.0f, cd = bd > 1e-3f ? 1.0f - std::exp(-dt / (bd * bd * 4.0f)) : 1.0f;
            for (int n = 1; n <= Kuse; ++n)
            {
                float& s = v->blur[n - 1];
                s += (a[n] - s) * (a[n] > s ? ca : cd);
                a[n] = s;
            }
        }
        // pluck: higher partials die away sooner
        const float pl = P(PLUCK);
        if (pl > 1e-3f)
        {
            const float tau0 = 0.03f + 3.0f * (1.0f - pl) * (1.0f - pl);
            for (int n = 2; n <= Kuse; ++n) a[n] *= fexp(-v->age * (1.0f + (float)(n - 1) * 0.35f) / tau0);
        }
        // filter
        {
            const int type = (int)P(FTYPE), rtype = (int)P(FRESTYPE);
            const float fy = (yt == 1 || yt == 2) ? zz * 0.5f : 0.0f;
            const float fn = clampf(P(FFREQ) + P(FENV) * fenv + P(FLFODEPTH) * 0.35f * lfo + fy, 0, 1);
            const float lfc = std::log2(20.0f) + fn * 9.9658f + P(FKB) * lkey;
            const float wOct = 0.1f * std::pow(40.0f, P(FWIDTH));
            const float res = P(FRES), rw = 0.05f * std::pow(40.0f, P(FRESW));
            const bool open = type <= 3 && lfc > 14.2f && res <= 0.0f;
            if (!open)
                for (int n = 1; n <= Kuse; ++n)
                {
                    const float d = (lf[n] - lfc) / wOct;
                    float gg = filterShape(type, d, curve);
                    if (res > 0.0f)
                    {
                        const float dr = (lf[n] - lfc) / rw;
                        if (std::fabs(dr) < 6.0f)
                        {
                            const float r = resShape(rtype, dr, v->rng);
                            gg = rtype == 8 ? gg + res * 2.0f * r : std::max(0.0f, gg * (1.0f + res * 5.0f * r) + res * r * 0.5f);
                        }
                    }
                    a[n] *= gg;
                }
        }
        // phaser (classic)
        const float pm = P(PHMIX);
        if (pm > 1e-4f)
        {
            const float per = 0.25f * std::pow(16.0f, P(PHWIDTH));
            const float ofs = P(PHOFS) + phClock;
            for (int n = 1; n <= Kuse; ++n)
            {
                float u = lf[n] / per - ofs;
                u -= std::floor(u);
                const float c = 0.5f + 0.5f * std::cos(kTwoPi * u);
                a[n] *= 1.0f - pm * c * c;
            }
        }
        // level
        const float vs = P(VELSENS);
        const float gain = aenv * (1.0f - vs + vs * v->vel) * dbToGain(P(VOL));
        // ramp targets into the phasor bank
        const float det = P(UNIDET), wid = P(UNIPAN);
        static const float uoff[MAXU] = { 0.0f, -1.0f, 1.0f, -0.5f, 0.5f };
        const float ug = 1.0f / std::sqrt((float)U);
        const float inv = 1.0f / (float)CB;
        // phasor increments only change with pitch / ratios / unison
        const float key = f0 * 1.0001f + stretch * 7.0f + prism * 13.0f + det * 17.0f + (float)U * 19.0f + (float)Kuse * 23.0f;
        const bool retune = key != v->coefKey;
        v->coefKey = key;
        float shown[MAXH];
        float mxShown = 1e-9f;
        for (int u = 0; u < U; ++u)
        {
            const float cents = U > 1 ? uoff[u] * det * 35.0f : 0.0f;
            const float fu = f0 * std::exp2(cents / 1200.0f);
            const float pan = U > 1 ? clampf(uoff[u] * wid, -1, 1) : 0.0f;
            const float gl = std::sqrt(0.5f * (1.0f - pan)) * 1.4142f, gr = std::sqrt(0.5f * (1.0f + pan)) * 1.4142f;
            // partials above both this block's range and what was sounding in this copy need no work
            const int nTop = std::min(MAXH, std::max(Kuse, v->nOsc - u * MAXH));
            for (int n = 1; n <= nTop; ++n)
            {
                const int k = u * MAXH + (n - 1);
                float tgt = 0.0f;
                if (n <= Kuse)
                {
                    const float fr = fu * rat[n];
                    const float fade = fr > 17000.0f ? clampf((19500.0f - fr) / 2500.0f, 0, 1) : 1.0f;
                    tgt = a[n] * gain * ug * fade;
                    if (retune) sinCos(kTwoPi * std::min(fr, 20000.0f) / kSR, v->s[k], v->c[k]);
                    // keep the phasor on the unit circle
                    const float m = 1.5f - 0.5f * (v->re[k] * v->re[k] + v->im[k] * v->im[k]);
                    v->re[k] *= m; v->im[k] *= m;
                    if (u == 0) { shown[n - 1] = a[n]; mxShown = std::max(mxShown, a[n]); }
                }
                v->dL[k] = (tgt * gl - v->aL[k]) * inv;
                v->dR[k] = (tgt * gr - v->aR[k]) * inv;
                if (n > Kuse && v->aL[k] == 0.0f && v->aR[k] == 0.0f) { v->c[k] = 1; v->s[k] = 0; }
            }
        }
        // clear unison copies no longer used (only those that were sounding)
        const int prevTop = v->nOsc;
        for (int u = U; u < MAXU && u * MAXH < prevTop; ++u)
            for (int n = 0; n < MAXH; ++n) { const int k = u * MAXH + n; v->dL[k] = -v->aL[k] * inv; v->dR[k] = -v->aR[k] * inv; }
        // trim the bank to what is sounding: scan down from the larger of the old top and this block's range
        int top = std::max(prevTop, (U - 1) * MAXH + Kuse);
        top = std::min(top, MAXU * MAXH);
        while (top > 0)
        {
            const int k = top - 1;
            if (v->aL[k] != 0.0f || v->aR[k] != 0.0f || v->dL[k] != 0.0f || v->dR[k] != 0.0f) break;
            --top;
        }
        v->nOsc = top;
        // sub octave
        sinCos(kTwoPi * f0 * 0.5f / kSR, v->subS, v->subC);
        v->subA = P(SUB) * 0.25f * gain;
        if (v->order == orderCount)
        {
            setState(5, fenv);
            setState(6, (float)Kuse);
            for (int n = 0; n < MAXH; ++n) setState(10 + n, n < Kuse ? shown[n] / mxShown : 0.0f);
        }
    }

    // ------------------------------------------------------------ audio rate: the phasor bank
    void render(float* L, float* R, int m)
    {
        for (Voice* v : voices)
        {
            if (!v->active) continue;
            const int N = v->nOsc;
            float* __restrict re = v->re;
            float* __restrict im = v->im;
            const float* __restrict c = v->c;
            const float* __restrict s = v->s;
            float* __restrict aL = v->aL;
            float* __restrict aR = v->aR;
            const float* __restrict dL = v->dL;
            const float* __restrict dR = v->dR;
            float sr = v->subRe, si = v->subIm;
            const float sa = v->subA;
            typedef float v4 __attribute__((vector_size(16)));
            const int N4 = (N + 3) >> 2;
            v4* __restrict vre = (v4*)re;
            v4* __restrict vim = (v4*)im;
            const v4* __restrict vc = (const v4*)c;
            const v4* __restrict vs = (const v4*)s;
            v4* __restrict vaL = (v4*)aL;
            v4* __restrict vaR = (v4*)aR;
            const v4* __restrict vdL = (const v4*)dL;
            const v4* __restrict vdR = (const v4*)dR;
            // one unison copy (the default): left and right gains are equal, so ramp and sum once
            const bool mono = N <= MAXH && P(UNI) < 1.5f;
            if (mono)
            {
                for (int i = 0; i < m; ++i)
                {
                    v4 acc = { 0, 0, 0, 0 };
                    for (int k = 0; k < N4; ++k)
                    {
                        const v4 r = vre[k] * vc[k] - vim[k] * vs[k];
                        vim[k] = vre[k] * vs[k] + vim[k] * vc[k];
                        vre[k] = r;
                        acc += r * vaL[k];
                        vaL[k] += vdL[k];
                    }
                    float sum = acc[0] + acc[1] + acc[2] + acc[3];
                    if (sa > 0)
                    {
                        const float r = sr * v->subC - si * v->subS;
                        si = sr * v->subS + si * v->subC;
                        sr = r;
                        sum += r * sa;
                    }
                    L[i] += sum;
                    R[i] += sum;
                }
                std::memcpy(aR, aL, sizeof(float) * (size_t)N4 * 4);   // keep the right side in step
                const float mm = 1.5f - 0.5f * (sr * sr + si * si);
                v->subRe = sr * mm; v->subIm = si * mm;
                continue;
            }
            for (int i = 0; i < m; ++i)
            {
                v4 accL = { 0, 0, 0, 0 }, accR = { 0, 0, 0, 0 };
                for (int k = 0; k < N4; ++k)
                {
                    const v4 r = vre[k] * vc[k] - vim[k] * vs[k];
                    vim[k] = vre[k] * vs[k] + vim[k] * vc[k];
                    vre[k] = r;
                    accL += r * vaL[k];
                    accR += r * vaR[k];
                    vaL[k] += vdL[k];
                    vaR[k] += vdR[k];
                }
                float sumL = accL[0] + accL[1] + accL[2] + accL[3], sumR = accR[0] + accR[1] + accR[2] + accR[3];
                if (sa > 0)
                {
                    const float r = sr * v->subC - si * v->subS;
                    si = sr * v->subS + si * v->subC;
                    sr = r;
                    sumL += r * sa; sumR += r * sa;
                }
                L[i] += sumL;
                R[i] += sumR;
            }
            const float mm = 1.5f - 0.5f * (sr * sr + si * si);
            v->subRe = sr * mm; v->subIm = si * mm;
        }
    }

    // ------------------------------------------------------------ fx
    static inline float tapLin(const Delay& d, float dl)
    {
        const float rp = (float)d.w - dl;
        const int i = (int)std::floor(rp);
        const float f = rp - (float)i;
        const float a = d.buf[i & d.mask], b = d.buf[(i + 1) & d.mask];
        return a + (b - a) * f;
    }
    void fx(float* L, float* R, int n)
    {
        const float drive = P(DRIVE), ch = P(CHORUS), dm = P(DLMIX), rv = P(RVMIX);
        const float dts = clampf(P(DLTIME) * 0.001f * kSR, 10.0f, 65000.0f), fb = P(DLFB);
        verb.size = P(RVSIZE);
        verb.damp = 0.45f;
        dlTone[0].setHz(4500.0f);
        dlTone[1].setHz(4500.0f);
        const float dg = 1.0f + drive * 6.0f, dc = 1.0f / (1.0f + drive * 2.0f);
        for (int i = 0; i < n; ++i)
        {
            float l = L[i], r = R[i];
            if (drive > 0.001f) { l = tanhFast(l * dg) * dc; r = tanhFast(r * dg) * dc; }
            if (ch > 0.001f)
            {
                chPh += 0.37f / kSR;
                if (chPh > 1) chPh -= 1;
                chL.push(l); chR.push(r);
                const float m1 = 300.0f + 120.0f * sin01(chPh), m2 = 340.0f + 120.0f * sin01(chPh + 0.33f);
                const float cl = tapLin(chL, m1), cr = tapLin(chR, m2);
                l = l * (1.0f - ch * 0.4f) + cr * ch * 0.6f;
                r = r * (1.0f - ch * 0.4f) + cl * ch * 0.6f;
            }
            if (dm > 0.001f)
            {
                const float tl = dlL.tap(dts), tr = dlR.tap(dts);
                dlL.push(dlTone[0].lp(l + tr * fb));   // ping-pong
                dlR.push(dlTone[1].lp(tl * fb));
                l += tl * dm; r += tr * dm;
            }
            else { dlL.push(0); dlR.push(0); }
            if (rv > 0.001f)
            {
                float ol, orr;
                verb.process(l, r, ol, orr);
                l += ol * rv * 1.2f; r += orr * rv * 1.2f;
            }
            L[i] = l; R[i] = r;
        }
    }

    // ------------------------------------------------------------ the analysis worker (never the audio thread)
    void work()
    {
        while (true)
        {
            if (Image* old = retire.exchange(nullptr)) delete old;
            SampleBuf* s = job.exchange(nullptr);
            if (!s) { std::this_thread::sleep_for(std::chrono::milliseconds(40)); continue; }
            busy.store(true);
            Image* im = analyse(s);
            // wait until the audio thread has taken the previous fresh image
            while (fresh.load() != nullptr) std::this_thread::sleep_for(std::chrono::milliseconds(10));
            fresh.store(im);
            busy.store(false);
        }
    }

    Image* analyse(const SampleBuf* s)
    {
        const int N = 2048, H = 512;
        Image* im = new Image();
        const int len = s->frames;
        const int F = std::max(1, std::min(6000, (len - N) / H + 1));
        im->frames = F;
        im->amp.assign((size_t)F * RSH, 0.0f);
        im->f0.assign((size_t)F, 0.0f);
        RealFFT fft;
        fft.init(N);
        std::vector<float> win(N), x(N), X(N + 2), ac(N + 2), acs(N), mag(N / 2 + 1);
        for (int i = 0; i < N; ++i) win[i] = 0.5f - 0.5f * std::cos(kTwoPi * ((float)i + 0.5f) / N);
        float wsum = 0;
        for (float w : win) wsum += w;
        std::vector<float> rawF0((size_t)F, 0.0f), voiced((size_t)F, 0.0f);
        for (int f = 0; f < F; ++f)
        {
            const int st = f * H;
            for (int i = 0; i < N; ++i)
            {
                const int k = st + i;
                const float v = k < len ? 0.5f * (s->L[k] + s->R[k]) : 0.0f;
                x[i] = v * win[i];
            }
            fft.forward(x.data(), X.data());
            for (int k = 0; k <= N / 2; ++k) mag[k] = std::sqrt(X[2 * k] * X[2 * k] + X[2 * k + 1] * X[2 * k + 1]) * 2.0f / wsum;
            // autocorrelation from the power spectrum
            for (int k = 0; k <= N / 2; ++k) { ac[2 * k] = X[2 * k] * X[2 * k] + X[2 * k + 1] * X[2 * k + 1]; ac[2 * k + 1] = 0; }
            fft.inverse(ac.data(), acs.data());
            const float r0 = acs[0] + 1e-9f;
            int best = 0;
            float bv = 0;
            const int lagMin = 44100 / 1000, lagMax = 44100 / 45;
            for (int lag = lagMin; lag < lagMax && lag < N - 1; ++lag)
            {
                const float v = acs[lag] / r0;
                if (v > bv && acs[lag] >= acs[lag - 1] && acs[lag] >= acs[lag + 1]) { bv = v; best = lag; }
            }
            if (best > 0 && bv > 0.35f)
            {
                // parabolic refinement
                const float a = acs[best - 1], b = acs[best], c = acs[best + 1];
                const float den = a - 2 * b + c;
                const float off = std::fabs(den) > 1e-12f ? 0.5f * (a - c) / den : 0.0f;
                rawF0[f] = 44100.0f / ((float)best + clampf(off, -0.5f, 0.5f));
                voiced[f] = bv;
            }
        }
        // median pitch of the voiced frames (C3 if nothing is pitched)
        std::vector<float> vf;
        for (int f = 0; f < F; ++f) if (rawF0[f] > 0) vf.push_back(rawF0[f]);
        float med = 130.81f;
        if (vf.size() >= 3) { std::nth_element(vf.begin(), vf.begin() + vf.size() / 2, vf.end()); med = vf[vf.size() / 2]; }
        im->medianF0 = med;
        // per-frame f0: voiced frames keep theirs (octave errors folded toward the median), others hold the last
        float last = med;
        for (int f = 0; f < F; ++f)
        {
            float v = rawF0[f];
            if (v > 0)
            {
                while (v > med * 1.9f) v *= 0.5f;
                while (v < med * 0.53f) v *= 2.0f;
                last = v;
            }
            im->f0[f] = last;
        }
        // harmonic amplitudes per frame, sampled at h x f0 (interpolated magnitude, max of the neighbours)
        float maxPow = 1e-12f;
        for (int f = 0; f < F; ++f)
        {
            const int st = f * H;
            for (int i = 0; i < N; ++i)
            {
                const int k = st + i;
                x[i] = (k < len ? 0.5f * (s->L[k] + s->R[k]) : 0.0f) * win[i];
            }
            fft.forward(x.data(), X.data());
            for (int k = 0; k <= N / 2; ++k) mag[k] = std::sqrt(X[2 * k] * X[2 * k] + X[2 * k + 1] * X[2 * k + 1]) * 2.0f / wsum;
            const float binHz = 44100.0f / N;
            float pw = 0;
            for (int h = 0; h < RSH; ++h)
            {
                const float b = (float)(h + 1) * im->f0[f] / binHz;
                float y = 0;
                if (b < N / 2 - 2)
                {
                    const int i = (int)b;
                    y = std::max(mag[i], std::max(mag[i + 1], i > 0 ? mag[i - 1] * 0.7f : 0.0f));
                }
                im->amp[(size_t)f * RSH + h] = y;
                pw += y * y;
            }
            maxPow = std::max(maxPow, pw);
        }
        const float g = 1.0f / std::sqrt(maxPow);
        for (float& v : im->amp) v *= g;
        // a small sonogram for the screen: 128 time columns x 32 harmonic rows
        for (int c = 0; c < 128; ++c)
        {
            const int f = std::min(F - 1, c * F / 128);
            for (int r = 0; r < 32; ++r)
            {
                const float v = im->amp[(size_t)f * RSH + std::min(RSH - 1, r * 3)];
                sono[c * 32 + r] = clampf(std::sqrt(v) * 1.6f, 0, 1);
            }
        }
        return im;
    }
};

Module* makePartials() { return new Partials(); }
}
