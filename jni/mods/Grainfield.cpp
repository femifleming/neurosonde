// Grainfield: the EX-GF Granulator + Spectral Freeze (~/disting-ex-plugins/Source/algorithms) for the tablet.
//
// Granulator (faithful to the plug-in): a mono record buffer (1-30 s) fed by the routed input (the Tap) with
// input/main feedback; clouds spawn Hann/Tukey/... windowed grains stochastically (rate mean/spread) or on the
// clock; grain size, pitch (mean, spread in cents, quantize to octaves/4ths/5ths/triads), pan, position
// (how far back) + spread, position LFO, reverse, opacity, grain limit, normalize. Every FINGER on the
// waveform is a cloud: x = where in the buffer (right edge = now), y = pitch on a scale (or size, or density),
// pressure = level. Keys / Seaflake notes play clouds at the position fader, pitched from "natural".
//
// Spectral Freeze (faithful phase-vocoder freeze, N=1024 / hop 256 on the tablet): 4 layers; freezing a
// layer snapshots the recent input (or the grains) and resynthesises a window of `depth` frames that it moves
// through (forwards, backwards, alternating, random walk, random skip) at `rate`, keeping only the strongest
// peaks (etherization); each layer has its own pitch (resampled) and pan; one layer can run live.
//
// Microsound (Curtis Roads, 2001), added 2026-12-03 — every new parameter defaults to the sound from before:
//   envelopes of fig. 3.2 (gaussian, quasi-gaussian/tukey, three-stage line, triangle, sinc, expodec, rexpodec) and
//   "polychrome" (each grain its own random shape); temporal pattern quasi-synchronous (as before) / synchronous /
//   asynchronous, onsets sample-exact, density 0.5 .. 500 grains/s (where density turns into pitch); selection
//   order (where you touch / sequential at a scan speed = time-stretch / statistical evolution / random); pitch
//   band cumulus (scatter between limits) vs stratus (snap: octaves, 4ths, 5ths, triads, the scale, harmonics);
//   glissons (each grain glides: depth, up / down / both / diverging / converging round the centre); grainlet
//   linkage (duration / amplitude / pan follow pitch, +-); GranQ (a constant-Q band-pass per grain, centre random
//   between limits); cloud evolution initial -> final over a time (pitch centre, band width, density, duration, pan
//   sweep; once / loop / ping-pong); x -> pan; synthetic grains (sine, saw, square, an extracted 2048-sample cycle,
//   a band-limited pulse = trainlet) instead of the sound; selective granulation (only grains whose source is
//   above / below a level). Out: fill factor (density x duration), and the last grains for a time-frequency plot.
#include "../core/Module.h"
#include "../core/Dsp.h"
#include <algorithm>
#include <functional>

namespace tf
{
namespace
{
enum P
{
    BUFLEN, REC, INGAIN, DRY, GRAIN, RATE, RATESPREAD, SIZE, SIZESPREAD, PITCH, PITCHSPREAD, QUANT, PAN, PANSPREAD,
    POS, POSSPREAD, SHAPE, OPACITY, LFODEPTH, LFOSPEED, LFOSHAPE, INFB, MAINFB, ATTACK, RELEASE, LIMIT, REVERSE,
    NORMALIZE, NATURAL, YAXIS, SCALE, YRANGE, SYNC, DRONE, DRONEPITCH, DLYMODE, DLYTIME, DLYFB, DLYLEVEL, RVBMIX,
    RVBSIZE, RVBDAMP, FZ_MOVE, FZ_RATE, FZ_DEPTH, FZ_OFFSET, FZ_ETHER, FZ_ATTACK, FZ_RELEASE, FZ_GAIN, FZ_SRC,
    FZ_PITCH1, FZ_PITCH2, FZ_PITCH3, FZ_PITCH4, FZ_PAN1, FZ_PAN2, FZ_PAN3, FZ_PAN4, FZ_SHIMMER,
    // microsound (appended 2026-12-03)
    PATTERN, POLY, ORDER, SCAN, GLISS, GLISSDIR, LINK_DUR, LINK_AMP, LINK_PAN, GRANQ, Q_LO, Q_HI, QQ,
    EVO_TIME, EVO_PITCH, EVO_SPREAD, EVO_DENS, EVO_SIZE, EVO_PAN, EVO_LOOP, XPAN, SOURCE, SYNFREQ, SEL_THR, SEL_MODE,
    NPARAMS
};

const ParamSpec kSpecs[NPARAMS] = {
    { "buflen", 1, 30, 8, LIN, "s", "buffer" },
    { "rec", 0, 1, 1, BOOL, "", "listen" },
    { "ingain", 0, 2, 1, LIN, "x", "input gain" },
    { "dry", 0, 1, 0.5f, LIN, "%", "dry" },
    { "grain", 0, 2, 1, LIN, "x", "grains" },
    { "rate", 2, 2000, 40, EXP, "ms", "every" },
    { "ratespread", 0, 2, 0.3f, LIN, "x", "rate spread" },
    { "size", 5, 1000, 120, EXP, "ms", "size" },
    { "sizespread", 0, 2, 0.2f, LIN, "x", "size spread" },
    { "pitch", -24, 24, 0, LIN, "st", "pitch" },
    { "pitchspread", 0, 1200, 0, LIN, "ct", "pitch spread" },
    { "quant", 0, 7, 0, INT, "", "quantize" },
    { "pan", -1, 1, 0, LIN, "", "pan" },
    { "panspread", 0, 1, 0.5f, LIN, "%", "pan spread" },
    { "pos", 0, 1, 0.25f, LIN, "%", "position" },
    { "posspread", 0, 1, 0.05f, LIN, "%", "spray" },
    { "shape", 0, 7, 0, INT, "", "shape" },
    { "opacity", 0, 1, 1, LIN, "%", "opacity" },
    { "lfodepth", -1, 1, 0, LIN, "", "lfo depth" },
    { "lfospeed", 0.01f, 20, 0.2f, EXP, "Hz", "lfo speed" },
    { "lfoshape", 0, 2, 0, INT, "", "lfo shape" },
    { "infb", 0, 1, 0, LIN, "%", "input feedback" },
    { "mainfb", 0, 1, 0, LIN, "%", "main feedback" },
    { "attack", 0.005f, 10, 0.05f, EXP, "s", "attack" },
    { "release", 0.01f, 20, 0.6f, EXP, "s", "release" },
    { "limit", 1, 128, 24, INT, "", "grain limit" },
    { "reverse", 0, 1, 0, LIN, "%", "reverse" },
    { "normalize", 0, 1, 1, BOOL, "", "normalize" },
    { "natural", 24, 96, 60, INT, "", "natural pitch" },
    { "yaxis", 0, 2, 0, INT, "", "finger y" },
    { "scale", 0, 9, 4, INT, "", "scale" },
    { "yrange", 1, 4, 2, INT, "oct", "y range" },
    { "sync", 0, 4, 0, INT, "", "clock" },
    { "drone", 0, 1, 0, BOOL, "", "drone" },
    { "dronepitch", 24, 96, 48, INT, "", "drone pitch" },
    { "dlymode", 0, 2, 0, INT, "", "delay" },
    { "dlytime", 10, 2000, 375, EXP, "ms", "delay time" },
    { "dlyfb", 0, 0.95f, 0.4f, LIN, "%", "delay feedback" },
    { "dlylevel", 0, 1, 0.5f, LIN, "%", "delay level" },
    { "rvbmix", 0, 1, 0.25f, LIN, "%", "reverb" },
    { "rvbsize", 0, 1, 0.7f, LIN, "%", "reverb size" },
    { "rvbdamp", 0, 1, 0.4f, LIN, "%", "reverb damp" },
    { "fz_move", 0, 4, 2, INT, "", "movement" },
    { "fz_rate", 0, 1, 0.3f, LIN, "%", "freeze rate" },
    { "fz_depth", 1, 64, 8, INT, "fr", "freeze depth" },
    { "fz_offset", 0, 64, 0, INT, "fr", "freeze offset" },
    { "fz_ether", 0, 1, 1, LIN, "%", "etherization" },
    { "fz_attack", 0.001f, 10, 0.15f, EXP, "s", "freeze attack" },
    { "fz_release", 0.01f, 20, 1.2f, EXP, "s", "freeze release" },
    { "fz_gain", 0, 2, 1, LIN, "x", "freeze gain" },
    { "fz_src", 0, 1, 0, INT, "", "freeze source" },
    { "fz_pitch1", -24, 24, 0, LIN, "st", "layer 1 pitch" },
    { "fz_pitch2", -24, 24, 0, LIN, "st", "layer 2 pitch" },
    { "fz_pitch3", -24, 24, 0, LIN, "st", "layer 3 pitch" },
    { "fz_pitch4", -24, 24, 0, LIN, "st", "layer 4 pitch" },
    { "fz_pan1", -1, 1, -0.5f, LIN, "", "layer 1 pan" },
    { "fz_pan2", -1, 1, 0.5f, LIN, "", "layer 2 pan" },
    { "fz_pan3", -1, 1, -0.2f, LIN, "", "layer 3 pan" },
    { "fz_pan4", -1, 1, 0.2f, LIN, "", "layer 4 pan" },
    { "fz_shimmer", 0, 1, 0, LIN, "%", "drift" },
    // microsound
    { "pattern", 0, 2, 0, INT, "", "pattern" },             // quasi-sync (jitter = rate spread) / sync / async
    { "poly", 0, 1, 0, LIN, "%", "polychrome" },
    { "order", 0, 3, 0, INT, "", "selection" },             // touch / sequential / statistical / random
    { "scan", -4, 4, 1, LIN, "x", "scan speed" },
    { "gliss", 0, 24, 0, LIN, "st", "glisson depth" },
    { "glissdir", 0, 4, 2, INT, "", "glisson" },            // up / down / both / diverge / converge
    { "link_dur", -1, 1, 0, LIN, "", "duration ~ pitch" },
    { "link_amp", -1, 1, 0, LIN, "", "level ~ pitch" },
    { "link_pan", -1, 1, 0, LIN, "", "pan ~ pitch" },
    { "granq", 0, 1, 0, LIN, "%", "granQ" },
    { "q_lo", 40, 16000, 200, EXP, "Hz", "filter low" },
    { "q_hi", 40, 16000, 6000, EXP, "Hz", "filter high" },
    { "qq", 0.5f, 20, 4, EXP, "", "filter Q" },
    { "evo_time", 0.2f, 60, 8, EXP, "s", "evolve over" },
    { "evo_pitch", -24, 24, 0, LIN, "st", "final pitch" },
    { "evo_spread", 0, 4, 1, LIN, "x", "final band" },
    { "evo_dens", 0.125f, 8, 1, EXP, "x", "final density" },
    { "evo_size", 0.125f, 8, 1, EXP, "x", "final duration" },
    { "evo_pan", -2, 2, 0, LIN, "", "pan sweep" },
    { "evo_loop", 0, 2, 0, INT, "", "evolution" },          // once / loop / ping-pong
    { "xpan", 0, 1, 0, LIN, "", "x -> pan" },
    { "source", 0, 5, 0, INT, "", "grain source" },         // the sound / sine / saw / square / cycle / pulse
    { "synfreq", 20, 2000, 220, EXP, "Hz", "synth pitch" },
    { "sel_thr", 0, 0.5f, 0, LIN, "", "select level" },
    { "sel_mode", 0, 1, 0, INT, "", "select" },             // grains above / below the level
};

// commands (EV_CMD a)
enum Cmd { C_FZ_TOGGLE = 1, C_FZ_ON = 2, C_FZ_OFF = 3, C_FZ_LIVE = 4, C_FZ_ALLOFF = 5, C_CLEAR = 6, C_FZ_AUTO = 7 };

constexpr int kWin = 512;
constexpr int kMaxGrains = 128;  // the "grain limit" param chooses how many may sound (default 24)
constexpr int kShownGrains = 40; // positions published for the surface (st 10..49)
constexpr int kShapes = 8;
constexpr int kTab = 2048, kTF = 256;
constexpr int kFingers = 10, kKeyNotes = 16;
constexpr int kNotes = kFingers + kKeyNotes + 1; // + drone
constexpr int kDrone = kNotes - 1;
constexpr int kMaxLen = 44100 * 30 + 8;

// freeze
constexpr int kN = 1024, kHop = 256, kBins = kN / 2 + 1, kFzVoices = 4, kMaxDepth = 64, kMaxOffset = 64;
constexpr int kHistSize = (kMaxOffset + kMaxDepth + 8) * kHop + kN;

const float* window(int shape)
{
    static float t[kShapes][kWin + 2];
    static bool init = false;
    if (!init)
    {
        for (int i = 0; i < kWin + 2; ++i)
        {
            const float p = clampf((float)i / (float)kWin, 0, 1);
            const float g = (p - 0.5f) / 0.15f;
            t[0][i] = std::exp(-0.5f * g * g);
            t[1][i] = p < 0.25f ? 0.5f * (1.0f - std::cos(kPi * p * 4.0f)) : p > 0.75f ? 0.5f * (1.0f - std::cos(kPi * (1.0f - p) * 4.0f)) : 1.0f;
            t[2][i] = 1.0f - std::fabs(2.0f * p - 1.0f);
            t[3][i] = std::exp(-6.0f * p) * std::min(1.0f, p * 100.0f);
            t[4][i] = std::exp(-6.0f * (1.0f - p)) * std::min(1.0f, (1.0f - p) * 100.0f);
            t[5][i] = std::sqrt(std::max(0.0f, p < 0.5f ? 2.0f * p : 2.0f * (1.0f - p)));
            // three-stage line segment (Roads fig. 3.2c): 20 % up, flat, 20 % down
            t[6][i] = p < 0.2f ? p / 0.2f : p > 0.8f ? (1.0f - p) / 0.2f : 1.0f;
            // band-limited pulse / sinc (fig. 3.2e): three lobes each side, zero at the ends; the side lobes
            // flip the grain's phase: the "bubbling / frying" modulation
            const float x = (p - 0.5f) * 6.0f;
            t[7][i] = std::fabs(x) < 1e-6f ? 1.0f : std::sin(kPi * x) / (kPi * x);
        }
        init = true;
    }
    return t[clampi(shape, 0, kShapes - 1)];
}

float quantizeDeviation(float semis, int mode, int scale)
{
    switch (mode)
    {
        case 6: return Scales::quantize(semis, scale);
        case 7: // the harmonic (above) / subharmonic (below) series: partials 1..8
        {
            static const float h[8] = { 0.0f, 12.0f, 19.02f, 24.0f, 27.86f, 31.02f, 33.69f, 36.0f };
            const float a = std::fabs(semis);
            float best = 0, bd = 1e9f;
            for (float v : h) if (std::fabs(a - v) < bd) { bd = std::fabs(a - v); best = v; }
            return semis < 0 ? -best : best;
        }
        case 1: return std::round(semis / 12.0f) * 12.0f;
        case 2: return std::round(semis / 5.0f) * 5.0f;
        case 3: return std::round(semis / 7.0f) * 7.0f;
        case 4: case 5:
        {
            const float third = mode == 4 ? 4.0f : 3.0f;
            const float base = std::floor(semis / 12.0f) * 12.0f;
            const float c[4] = { base, base + third, base + 7.0f, base + 12.0f };
            float best = base, bd = 1e9f;
            for (float v : c) if (std::fabs(semis - v) < bd) { bd = std::fabs(semis - v); best = v; }
            return best;
        }
        default: return semis;
    }
}
} // namespace

class Grainfield : public Module
{
public:
    int id() const override { return M_GRAINFIELD; }
    const char* name() const override { return "grainfield"; }
    const ParamSpec* specs(int& n) const override { n = NPARAMS; return kSpecs; }
    bool takesInput() const override { return true; }

    struct Grain
    {
        double pos = 0, inc = 1, incMul = 1; // incMul: the glisson (per sample)
        int len = 0, age = 0, owner = 0, shape = 0, delay = 0, wave = 0;
        float aoff = 0; // a fractional onset: how far (in samples) the grain already is at its first sample
        float gl = 0, gr = 0;
        float q = 0, k = 1, kk = 1, a1 = 0, a2 = 0, a3 = 0, ic1 = 0, ic2 = 0; // granQ band-pass (TPT SVF), q = mix, k = make-up
        bool active = false;
    };
    struct Note
    {
        bool active = false, gate = false;
        float env = 0, pitch = 0, vel = 1, frac = 0.25f, sizeMul = 1, densMul = 1, level = 0, x = -1;
        float countdown = 0;
        int tag = -1;
        double lastBeatIdx = -1;
        float age = 0;     // seconds since the cloud began (evolution)
        double scan = 0;   // samples the sequential selection has moved on since the touch
    };
    struct FzVoice
    {
        std::vector<float> snap, ola, outBuf, phRe, phIm;
        bool gate = false, live = false, active = false, fresh = true;
        float env = 0;
        double rp = 0, u = 0, skipAcc = 0;
        int dir = -1;
        uint32_t seed = 1;
        int age = 0;
        float drift = 0, driftPh = 0;
    };

    void prepare() override
    {
        buf.assign(kMaxLen + 4, 0.0f);
        bufLen = (int)(8 * kSR);
        w = 0;
        for (auto& g : grains) g = Grain();
        for (auto& n : notes) n = Note();
        dl.init(90000);
        dr.init(90000);
        verb.init();
        fft.init(kN);
        hist.assign(kHistSize, 0.0f);
        histW = 0;
        histCount = 0;
        for (int i = 0; i < kN; ++i) win[i] = 0.5f - 0.5f * std::cos(kTwoPi * (float)i / (float)kN);
        bufA.assign(kN + 2, 0.0f);
        bufB.assign(kN + 2, 0.0f);
        frame.assign(kN, 0.0f);
        mags.assign(kBins, 0.0f);
        peakScratch.assign(kBins, 0.0f);
        keep.assign(kBins, 0);
        for (int i = 0; i < kFzVoices; ++i)
        {
            auto& v = fz[i];
            v.snap.assign(kHistSize, 0.0f);
            v.ola.assign(kN, 0.0f);
            v.outBuf.assign(kHop + 2, 0.0f);
            v.phRe.assign(kBins, 1.0f);
            v.phIm.assign(kBins, 0.0f);
            v.seed = (uint32_t)(i * 7919 + 17);
            v.driftPh = 0.23f * i;
        }
        window(0);
        buildTables();
        for (int i = 0; i < kShownGrains; ++i) setState(10 + i, -1);
        for (int i = 0; i < kFingers; ++i) setState(60 + i, -1);
    }

    void reset() override
    {
        for (auto& g : grains) g.active = false;
        for (auto& n : notes) { n.active = false; n.gate = false; n.env = 0; }
        for (auto& v : fz) { v.active = false; v.gate = false; v.env = 0; }
        dl.clear(); dr.clear(); verb.clear();
    }

    // ---------------------------------------------------------------------------------- events
    void onEvent(const Event& e) override
    {
        switch (e.type)
        {
            case EV_TOUCH:
            {
                if (e.a != 0) break;
                const int pid = e.c;
                if (pid < 0 || pid >= kFingers) break;
                Note& n = notes[pid];
                if (e.b == 0 || e.b == 1)
                {
                    if (e.b == 0 || !n.active)
                    {
                        n.active = true; n.gate = true; n.countdown = 0;
                        if (e.b == 0) { n.env = 0; n.age = 0; n.scan = 0; }
                    }
                    fingerTo(n, e.x, e.y, e.z);
                }
                else { n.gate = false; }
                break;
            }
            case EV_NOTE_ON:
            {
                Note* n = findTag(e.a);
                if (!n) n = freeKeyNote();
                n->tag = e.a; n->active = true; n->gate = true; n->env = 0; n->countdown = 0; n->age = 0; n->scan = 0;
                n->pitch = e.x - p(NATURAL);
                n->vel = clampf(e.y, 0.05f, 1.0f);
                n->frac = -1; // follows the position fader
                n->sizeMul = 1; n->densMul = 1; n->x = -1;
                break;
            }
            case EV_NOTE_MOVE:
                if (Note* n = findTag(e.a)) n->pitch = e.x - p(NATURAL);
                break;
            case EV_NOTE_OFF:
                if (Note* n = findTag(e.a)) { n->gate = false; n->tag = -1; }
                break;
            case EV_ALL_OFF:
                for (auto& n : notes) n.gate = false;
                for (int i = 0; i < kFzVoices; ++i) releaseVoice(i);
                break;
            case EV_CMD:
            {
                const int v = clampi((int)e.x, 0, kFzVoices - 1);
                switch (e.a)
                {
                    case C_FZ_TOGGLE: if (fz[v].gate) releaseVoice(v); else startVoice(v, false); break;
                    case C_FZ_ON: startVoice(v, false); break;
                    case C_FZ_OFF: releaseVoice(v); break;
                    case C_FZ_LIVE: if (fz[v].gate && fz[v].live) releaseVoice(v); else startVoice(v, true); break;
                    case C_FZ_ALLOFF: for (int i = 0; i < kFzVoices; ++i) releaseVoice(i); break;
                    case C_CLEAR: std::fill(buf.begin(), buf.end(), 0.0f); for (auto& g : grains) g.active = false; break;
                    case C_FZ_AUTO:
                    {
                        if (autoHeld >= 0 && fz[autoHeld].gate) { releaseVoice(autoHeld); autoHeld = -1; }
                        else { const int nv = nextVoice(); startVoice(nv, false); autoHeld = nv; }
                        break;
                    }
                    default: break;
                }
                break;
            }
            default: break;
        }
    }

    SampleBuf* adoptSample(int slot, SampleBuf* s) override
    {
        if (!s || s->frames <= 0) return s;
        // the sample becomes the buffer (mono), listening stops so it stays
        const int n = std::min(s->frames, kMaxLen - 8);
        for (int i = 0; i < n; ++i) buf[i] = 0.5f * (s->L[i] + s->R[i]);
        bufLen = std::max(64, n);
        loadedLen = bufLen;
        w = 0;
        prm[REC].store(0.0f);
        prm[BUFLEN].store(clampf((float)bufLen / kSR, 1.0f, 30.0f));
        lastBuflenParam = prm[BUFLEN].load();
        for (auto& g : grains) g.active = false;
        return s; // copied: the engine frees it
    }

    // oldest -> newest min/max pairs (UI thread; reads the ring without locking: harmless tearing)
    int readArray(int which, float* out, int max) override
    {
        if (which == 1)
        {
            // the last grains, newest first: age (s), start / end pitch (st), duration (s), amplitude
            const float now = (float)clockSamples / kSR;
            const int w0 = tfW;
            int k = 0;
            for (int j = 1; j <= kTF && (k + 1) * 5 <= max; ++j)
            {
                const TfRec& r = tf[(w0 - j) & (kTF - 1)];
                const float age = now - r.t;
                if (age > 8.0f || age < -1.0f) break;
                out[k * 5] = age; out[k * 5 + 1] = r.s0; out[k * 5 + 2] = r.s1; out[k * 5 + 3] = r.dur; out[k * 5 + 4] = r.amp;
                ++k;
            }
            return k * 5;
        }
        if (which != 0) return 0;
        const int P = std::min(1024, max / 2);
        const int len = bufLen, wp = w;
        if (len <= 0 || P <= 0) return 0;
        for (int i = 0; i < P; ++i)
        {
            const int a = (int)((int64_t)i * len / P), b = std::max(a + 1, (int)((int64_t)(i + 1) * len / P));
            const int step = std::max(1, (b - a) / 48);
            float lo = 0, hi = 0;
            for (int k = a; k < b; k += step)
            {
                const float v = buf[(wp + k) % len];
                lo = std::min(lo, v); hi = std::max(hi, v);
            }
            out[2 * i] = clampf(lo, -1, 1);
            out[2 * i + 1] = clampf(hi, -1, 1);
        }
        return P * 2;
    }

    // ---------------------------------------------------------------------------------- audio
    void process(const float* inL, const float* inR, float* outL, float* outR, int n) override
    {
        configure();
        if ((int)p(SOURCE) == 4) grabCycle();
        for (int pos = 0; pos < n; pos += 32)
        {
            const int m = std::min(32, n - pos);
            chunk(inL + pos, inR + pos, outL + pos, outR + pos, m, pos);
        }
        publish();
    }

private:
    std::vector<float> buf;
    int bufLen = 64, w = 0, loadedLen = 0;
    float lastBuflenParam = -1;
    Grain grains[kMaxGrains];
    Note notes[kNotes];
    Rng rng { 0x9e3779b9u };
    float lfoPhase = 0, recG = 1, normG = 1, inPeak = 0;
    int activeGrains = 0;
    bool droneWas = false;
    float limitScale = 1, verbTarget = 1, verbFade = 1;
    int fzAllowed = kFzVoices;
    Delay dl, dr;
    MiniVerb verb;

    // freeze
    RealFFT fft;
    float win[kN];
    std::vector<float> hist, bufA, bufB, frame, mags, peakScratch;
    std::vector<uint8_t> keep;
    int histW = 0;
    int64_t histCount = 0;
    FzVoice fz[kFzVoices];
    int ageCounter = 0, lastAuto = -1, autoHeld = -1;
    double winLen = 7, speed = 0.01;
    float ratio[kFzVoices] = { 1, 1, 1, 1 }, gainL[kFzVoices] = {}, gainR[kFzVoices] = {};
    float attackInc = 0.001f, releaseInc = 0.001f;
    int movement = 2, offsetFrames = 0;
    float ether = 1;

    // microsound state
    struct TfRec { float t = -100, s0 = 0, s1 = 0, dur = 0, amp = 0; };
    TfRec tf[kTF];
    int tfW = 0;
    int64_t clockSamples = 0;
    float lastFrac = 0.25f;
    double ffAcc = 0;
    int ffN = 0;
    float ffShown = 0;
    // synthetic grain waveforms: [source 1..5][band level 0..3] -> tables[source * 4 + level], kTab + 1 points
    float tables[24][kTab + 1];

    void buildTables()
    {
        std::memset(tables, 0, sizeof(tables));
        static const int harm[4] = { 64, 16, 4, 1 };
        for (int src = 1; src <= 5; ++src)
            for (int lv = 0; lv < 4; ++lv)
            {
                float* t = tables[src * 4 + lv];
                if (src == 4) continue; // the extracted cycle: grabCycle()
                const int H = src == 1 ? 1 : harm[lv];
                float peak = 0;
                for (int i = 0; i < kTab; ++i)
                {
                    const double ph = kTwoPi * (double)i / kTab;
                    double v = 0;
                    for (int h = 1; h <= H; ++h)
                    {
                        switch (src)
                        {
                            case 2: v += std::sin(h * ph) / h; break;                          // saw
                            case 3: if (h & 1) v += std::sin(h * ph) / h; break;               // square
                            case 5: v += std::cos(h * ph); break;                              // pulse train (trainlet)
                            default: if (h == 1) v = std::sin(ph); break;                      // sine
                        }
                    }
                    t[i] = (float)v;
                    peak = std::max(peak, std::fabs(t[i]));
                }
                // level by loudness (rms 0.5), a pulse train's peak held to 3
                double ms = 0;
                for (int i = 0; i < kTab; ++i) ms += (double)t[i] * t[i];
                const float rms = (float)std::sqrt(ms / kTab);
                if (peak > 0 && rms > 0) { const float gn = std::min(0.5f / rms, 3.0f / peak); for (int i = 0; i < kTab; ++i) t[i] *= gn; }
                t[kTab] = t[0];
            }
    }

    // the extracted cycle: 2048 samples of the sound where the clouds last read, normalised, its ends blended
    void grabCycle()
    {
        if (cycleWait-- > 0) return;
        cycleWait = 8; // every ~90 ms
        float* t = tables[16];
        const int len = bufLen;
        int i = (int)std::fmod((double)w - (double)lastFrac * len + 4.0 * len, (double)len);
        float peak = 1e-6f;
        for (int k = 0; k < kTab; ++k) { t[k] = buf[i]; peak = std::max(peak, std::fabs(t[k])); if (++i >= len) i = 0; }
        const int X = 128;
        for (int k = 0; k < X; ++k) { const float a = (float)k / X; t[kTab - X + k] = t[kTab - X + k] * (1.0f - a) + t[k] * a; }
        const float sc = 1.0f / peak;
        for (int k = 0; k < kTab; ++k) t[k] *= sc;
        t[kTab] = t[0];
        for (int lv = 1; lv < 4; ++lv) std::memcpy(tables[16 + lv], t, sizeof(float) * (kTab + 1));
    }
    int cycleWait = 0;

    float rnd() { return rng.uni(); }
    float rnd2() { return rng.bi(); }

    Note* findTag(int tag)
    {
        for (int i = kFingers; i < kDrone; ++i) if (notes[i].active && notes[i].tag == tag) return &notes[i];
        return nullptr;
    }
    Note* freeKeyNote()
    {
        for (int i = kFingers; i < kDrone; ++i) if (!notes[i].active) return &notes[i];
        int best = kFingers;
        for (int i = kFingers; i < kDrone; ++i) if (notes[i].env < notes[best].env) best = i;
        return &notes[best];
    }

    void fingerTo(Note& n, float x, float y, float z)
    {
        n.x = clampf(x, 0, 1);
        n.frac = 1.0f - n.x; // right edge = now
        n.vel = clampf(0.35f + 0.65f * z, 0.1f, 1.0f);
        const float yy = 0.5f - clampf(y, 0, 1); // +0.5 top
        n.sizeMul = 1; n.densMul = 1; n.pitch = 0;
        switch ((int)p(YAXIS))
        {
            case 1: n.sizeMul = std::pow(2.0f, yy * 4.0f); break;
            case 2: n.densMul = std::pow(2.0f, yy * 5.0f); break;
            default:
            {
                const float semis = yy * 2.0f * 12.0f * p(YRANGE);
                n.pitch = Scales::quantize(semis, (int)p(SCALE));
                break;
            }
        }
    }

    void configure()
    {
        // buffer length (a loaded sample keeps its own length until the fader moves)
        const float bl = p(BUFLEN);
        if (bl != lastBuflenParam)
        {
            lastBuflenParam = bl;
            const int len = clampi((int)(bl * kSR), 64, kMaxLen - 8);
            if (loadedLen > 0 && std::abs(len - loadedLen) < (int)(kSR * 0.5f)) { /* still the sample */ }
            else
            {
                loadedLen = 0;
                if (len != bufLen) { bufLen = len; w %= bufLen; }
            }
        }
        // drone
        const bool dOn = p(DRONE) > 0.5f;
        Note& d = notes[kDrone];
        if (dOn && !droneWas) { d.active = true; d.countdown = 0; d.env = 0; d.age = 0; d.scan = 0; }
        droneWas = dOn;
        d.gate = dOn;
        d.pitch = p(DRONEPITCH) - p(NATURAL);
        d.vel = 1; d.frac = -1; d.sizeMul = 1; d.densMul = 1;

        // freeze settings
        const int depth = clampi((int)p(FZ_DEPTH), 1, kMaxDepth);
        winLen = (double)(depth - 1);
        offsetFrames = clampi((int)p(FZ_OFFSET), 0, kMaxOffset);
        movement = clampi((int)p(FZ_MOVE), 0, 4);
        const float r = p(FZ_RATE) * 100.0f;
        speed = r <= 0.5f ? 0.0 : std::pow(2.0, (r - 100.0) / 10.0);
        ether = p(FZ_ETHER);
        attackInc = 1.0f / (p(FZ_ATTACK) * kSR);
        releaseInc = 1.0f / (p(FZ_RELEASE) * kSR);
        const float fg = p(FZ_GAIN);
        const float sh = p(FZ_SHIMMER);
        for (int v = 0; v < kFzVoices; ++v)
        {
            auto& fv = fz[v];
            fv.driftPh += 0.05f * (0.7f + 0.2f * v) * 512.0f / kSR;
            if (fv.driftPh > 1) fv.driftPh -= 1;
            const float drift = sh * 35.0f * sin01(fv.driftPh) + sh * 8.0f * rng.bi() * 0.1f; // cents
            const float semis = clampf(p(FZ_PITCH1 + v), -24, 24) + drift * 0.01f;
            ratio[v] = std::pow(2.0f, semis / 12.0f);
            const float a = (p(FZ_PAN1 + v) + 1.0f) * 0.25f * kPi;
            gainL[v] = fg * std::cos(a) * 1.41421356f;
            gainR[v] = fg * std::sin(a) * 1.41421356f;
        }
        verb.size = p(RVBSIZE);
        verb.damp = p(RVBDAMP);

        // overload guard (1 = full .. 0.5): fewer grains, fewer freeze layers, the reverb fades away.
        // Everything sheds by letting sounds finish (grains end, layers release), so nothing is cut off.
        // (2026-12-03, the user: the granular app gets the CPU, never sheds; it isn't played next to neurosonde)
        const float q = 1.0f;
        const float k = (q - 0.5f) * 2.0f; // 1 .. 0
        limitScale = 0.35f + 0.65f * k;
        fzAllowed = q >= 0.99f ? kFzVoices : q >= 0.74f ? 3 : 2;
        for (int v = fzAllowed; v < kFzVoices; ++v) if (fz[v].gate) releaseVoice(v);
        verbTarget = clampf(k * 2.0f, 0.0f, 1.0f); // gone at 3/4 .. 1/2 of the way down
    }

    // where a cloud is in its evolution 0..1 (once / loop / ping-pong)
    float evoU(const Note& nt) const
    {
        const float u = nt.age / std::max(0.05f, p(EVO_TIME));
        switch ((int)p(EVO_LOOP))
        {
            case 1: return u - std::floor(u);
            case 2: { const float f = u - 2.0f * std::floor(u * 0.5f); return f < 1.0f ? f : 2.0f - f; }
            default: return std::min(1.0f, u);
        }
    }

    // mean amplitude of the sound round a read position (selective granulation)
    float levelAt(double pos) const
    {
        const int len = bufLen;
        int i = (int)pos;
        float a = 0;
        for (int k = 0; k < 64; ++k) { a += std::fabs(buf[i]); if (++i >= len) i = 0; }
        return a * (1.0f / 64.0f);
    }

    // delay: whole samples into the chunk; sub: the onset's fraction of a sample (exact periods at audio rates)
    bool spawn(int ni, int delay = 0, float sub = 0)
    {
        const int limit = clampi((int)std::lround(p(LIMIT) * limitScale), 1, kMaxGrains);
        int slot = -1, count = 0;
        for (int i = 0; i < kMaxGrains; ++i) { if (grains[i].active) ++count; else if (slot < 0) slot = i; }
        if (slot < 0 || count >= limit) return false;
        Note& nt = notes[ni];
        Grain& g = grains[slot];
        const float len = (float)bufLen;
        // the cloud's evolution: initial (the params) -> final (x the final multipliers / + offsets)
        const float u = evoU(nt);
        const float evoPitch = p(EVO_PITCH) * u;
        const float spreadMul = 1.0f + (p(EVO_SPREAD) - 1.0f) * u;
        const float sizeMul = std::pow(p(EVO_SIZE), u);
        // pitch band: the centre, a scatter (cumulus) snapped to a set (stratus) when quantize is on
        const float centre = nt.pitch + p(PITCH) + evoPitch;
        // (the pitch fader is snapped together with the scatter, as before)
        float s0 = nt.pitch + quantizeDeviation(p(PITCH) + evoPitch + p(PITCHSPREAD) * 0.01f * spreadMul * rnd2(), (int)p(QUANT), (int)p(SCALE));
        const float dev = s0 - centre;
        float s1 = s0;
        // glissons: each grain glides (Roads ch. 4: magnetization patterns)
        const float gd = p(GLISS);
        const int gdir = (int)p(GLISSDIR);
        if (gd > 0.001f || gdir >= 3)
        {
            const float sgn = dev > 0.0f ? 1.0f : dev < 0.0f ? -1.0f : (rnd() < 0.5f ? -1.0f : 1.0f);
            switch (gdir)
            {
                case 0: s1 = s0 + gd; break;
                case 1: s1 = s0 - gd; break;
                case 3: s1 = s0 + sgn * gd; s0 = centre; break;          // diverging from the centre
                case 4: s0 = s0 + sgn * gd; s1 = centre; break;          // converging on it
                default: s1 = s0 + (rnd() < 0.5f ? -gd : gd); break;     // bidirectional
            }
        }
        const float ratio = clampf(std::pow(2.0f, s0 / 12.0f), 1.0f / 64.0f, 64.0f);
        const float ratio1 = clampf(std::pow(2.0f, s1 / 12.0f), 1.0f / 64.0f, 64.0f);
        float size = p(SIZE) * 0.001f * kSR * nt.sizeMul * sizeMul;
        size *= 1.0f + p(SIZESPREAD) * rnd2() * 0.5f;
        // grainlet linkage: duration follows pitch (+: higher = shorter, the wavelet idea)
        const float ld = p(LINK_DUR);
        if (ld != 0.0f) size *= std::pow(2.0f, -ld * 0.5f * (s0 + s1) / 12.0f);
        const int src = (int)p(SOURCE);
        const int maxLen = src > 0 ? (int)(4.0f * kSR) : std::max(8, bufLen - 2);
        g.len = clampi((int)size, 8, maxLen);
        const bool reverse = rnd() < p(REVERSE);
        const int ls = (int)p(LFOSHAPE);
        const float lfo = ls == 0 ? (lfoPhase < 0.5f ? 4.0f * lfoPhase - 1.0f : 3.0f - 4.0f * lfoPhase) : ls == 1 ? 2.0f * lfoPhase - 1.0f : 1.0f - 2.0f * lfoPhase;
        const float base = nt.frac >= 0 ? nt.frac : p(POS);
        // selection order: where you touch (+ spray) / sequential / statistical evolution / random
        const int order = (int)p(ORDER);
        float frac;
        if (order == 3) frac = rnd();
        else
        {
            const float scanned = order >= 1 ? base - (float)(nt.scan / std::max(1.0, (double)len)) : base;
            frac = scanned + (order == 1 ? 0.0f : p(POSSPREAD) * rnd2() * 0.5f) - p(LFODEPTH) * 0.25f * lfo;
        }
        // fingers right at "now" must not read past the write head: keep a grain's length behind it
        const float minFrac = (float)g.len * std::max(1.0f, std::max(ratio, ratio1)) / len;
        if (p(REC) > 0.5f && frac < minFrac) frac = minFrac;
        frac -= std::floor(frac);
        lastFrac = frac;
        double pos = (double)w - (double)(frac * len) - (reverse ? 0.0 : 0.0);
        pos = std::fmod(pos, (double)bufLen);
        if (pos < 0) pos += bufLen;
        // selective granulation: only grains whose source is above (or below) the level
        const float thr = p(SEL_THR);
        if (thr > 0.0005f && src == 0)
        {
            const float lv = levelAt(pos);
            if (p(SEL_MODE) < 0.5f ? lv < thr : lv > thr) return false;
        }
        // a glide's total read length: sum of inc over len samples (geometric)
        const double mul = std::pow((double)ratio1 / (double)ratio, 1.0 / std::max(1, g.len));
        if (reverse) pos = std::fmod(pos + g.len * 0.5 * (ratio + ratio1), (double)bufLen);
        g.pos = pos;
        g.inc = reverse ? -(double)ratio : (double)ratio;
        g.incMul = mul;
        g.wave = src;
        if (src > 0)
        {
            // synthetic grain: an oscillator at synth pitch x the grain's ratio; the table level keeps it band-limited
            const double f0 = p(SYNFREQ);
            g.pos = rnd() * kTab;
            g.inc = f0 * ratio * kTab / kSR;
            const float fmax = (float)(f0 * std::max(ratio, ratio1));
            g.wave = src * 4 + (fmax < 18000.0f / 64.0f ? 0 : fmax < 18000.0f / 16.0f ? 1 : fmax < 18000.0f / 4.0f ? 2 : 3);
        }
        g.age = 0;
        g.delay = delay;
        g.aoff = sub;
        g.pos += (double)sub * g.inc;
        if (src > 0 && g.pos >= (double)kTab) g.pos -= (double)kTab;
        g.owner = ni;
        const float poly = p(POLY);
        g.shape = poly > 0.0f && rnd() < poly ? (int)(rnd() * kShapes) % kShapes : (int)p(SHAPE);
        // space: dispersion round the pan, the cloud's sweep, the finger's x, pan ~ pitch
        float pan = p(PAN) + p(PANSPREAD) * rnd2() + p(EVO_PAN) * u + p(LINK_PAN) * 0.5f * (s0 + s1) / 24.0f;
        if (nt.x >= 0) pan += p(XPAN) * (nt.x - 0.5f) * 2.0f;
        pan = clampf(pan, -1, 1);
        const float a = (pan + 1.0f) * 0.25f * kPi;
        float amp = src > 0 ? 0.35f : 1.0f;
        const float la = p(LINK_AMP);
        if (la != 0.0f) amp *= clampf(std::pow(2.0f, la * 0.5f * (s0 + s1) / 24.0f), 0.125f, 2.0f);
        g.gl = std::cos(a) * 1.41421356f * 0.7071f * amp;
        g.gr = std::sin(a) * 1.41421356f * 0.7071f * amp;
        // granQ: a constant-Q band-pass of its own, centre random (log) between the limits
        const float qm = p(GRANQ);
        g.q = qm;
        g.ic1 = g.ic2 = 0;
        if (qm > 0.001f)
        {
            float lo = p(Q_LO), hi = p(Q_HI);
            if (hi < lo) std::swap(lo, hi);
            const float fc = std::min(18000.0f, lo * std::pow(hi / lo, rnd()));
            const float gg = std::tan(kPi * fc / kSR), k = 1.0f / std::max(0.1f, p(QQ));
            g.k = std::min(4.0f, std::sqrt(p(QQ))); // make-up for the narrow band (bp x kk is unity at the centre)
            g.a1 = 1.0f / (1.0f + gg * (gg + k));
            g.a2 = gg * g.a1;
            g.a3 = gg * g.a2;
            g.kk = k;
        }
        // the time-frequency record (Cloud Generator's display)
        TfRec& r = tf[tfW & (kTF - 1)];
        r.t = (float)(clockSamples + delay) / kSR;
        r.s0 = s0; r.s1 = s1;
        r.dur = (float)g.len / kSR;
        r.amp = amp;
        tfW = (tfW + 1) & 0x3fffffff;
        g.active = true;
        return true;
    }

    void chunk(const float* inL, const float* inR, float* outL, float* outR, int n, int offset)
    {
        float gl[32] = {}, gr[32] = {};
        const float aStep = (float)n / (p(ATTACK) * kSR), rStep = (float)n / (p(RELEASE) * kSR);
        const float opacity = p(OPACITY);
        const float rateS = p(RATE) * 0.001f * kSR, rateSpread = p(RATESPREAD);
        const int sync = (int)p(SYNC);
        Clock& ck = EngineApi::clock();
        const double beatNow = ck.beat + ck.beatsPerSample * offset;
        const double beatEnd = beatNow + ck.beatsPerSample * n;
        static const double divs[5] = { 0, 1, 2, 4, 8 };
        const int pattern = (int)p(PATTERN);
        const bool evoDensFlat = p(EVO_DENS) == 1.0f;
        const double scanStep = (double)p(SCAN) * n;
        for (int ni = 0; ni < kNotes; ++ni)
        {
            Note& nt = notes[ni];
            if (!nt.active) continue;
            if (nt.gate) nt.env = std::min(1.0f, nt.env + aStep);
            else
            {
                nt.env -= rStep;
                if (nt.env <= 0) { nt.env = 0; nt.active = false; nt.x = -1; continue; }
            }
            nt.level = nt.env * nt.vel;
            const float op = opacity;
            if (sync > 0 && ck.running)
            {
                const double d = divs[sync];
                const double i0 = std::floor(beatNow * d), i1 = std::floor(beatEnd * d);
                if (i1 > i0 && i1 != nt.lastBeatIdx)
                {
                    nt.lastBeatIdx = i1;
                    const int burst = 1 + (int)(nt.densMul > 1.5f ? nt.densMul : 0);
                    for (int k = 0; k < burst; ++k) if (rnd() < op) spawn(ni);
                }
            }
            else if (pattern == 0 && evoDensFlat)
            {
                // quasi-synchronous (as before): intervals jitter by the rate spread
                nt.countdown -= (float)n;
                for (int k = 0; k < 8 && nt.countdown <= 0; ++k)
                {
                    if (rnd() < op) spawn(ni);
                    nt.countdown += std::max(1.0f, rateS / nt.densMul * (1.0f + rateSpread * rnd2() * 0.5f));
                }
                if (nt.countdown < 0) nt.countdown = 0;
            }
            else
            {
                // sample-exact onsets (countdown = samples from this chunk's start to the next grain):
                // synchronous = an exact period (at audio rates the density is heard as a pitch), quasi = jittered,
                // asynchronous = Poisson (exponential intervals round the mean)
                const float period = rateS / (nt.densMul * std::pow(p(EVO_DENS), evoU(nt)));
                for (int k = 0; k < 16 && nt.countdown < (float)n; ++k)
                {
                    if (rnd() < op)
                    {
                        const float c = std::max(0.0f, nt.countdown);
                        const float d = std::ceil(c);
                        spawn(ni, (int)d, d - c);
                    }
                    float per = period;
                    if (pattern == 0) per *= 1.0f + rateSpread * rnd2() * 0.5f;
                    else if (pattern == 2) per *= -std::log(std::max(1e-6f, 1.0f - rnd()));
                    nt.countdown += std::max(1.0f, per);
                }
                nt.countdown -= (float)n;
                if (nt.countdown < -(float)n) nt.countdown = 0;
            }
            nt.age += (float)n / kSR;
            nt.scan += scanStep;
        }
        // grains
        const float* b = buf.data();
        const int len = bufLen;
        const double dlen = (double)len;
        int active = 0;
        float gs[32];
        for (int gi = 0; gi < kMaxGrains; ++gi)
        {
            Grain& g = grains[gi];
            if (!g.active) continue;
            ++active;
            int i = 0;
            if (g.delay > 0) { i = std::min(n, g.delay); g.delay -= i; if (i >= n) continue; } // starts later
            const float* wn = window(g.shape);
            const float lvl = notes[g.owner].level, scale = (float)kWin / (float)g.len;
            const float al = g.gl * lvl, ar = g.gr * lvl;
            const int i0s = i;
            int m = std::min(n, i + (g.len - g.age));
            if (g.wave == 0)
            {
                if (g.pos >= dlen || g.pos < 0) g.pos = std::fmod(std::fmod(g.pos, dlen) + dlen, dlen);
                const bool glide = g.incMul != 1.0;
                for (; i < m; ++i)
                {
                    const int i0 = (int)g.pos;
                    const float fr = (float)(g.pos - i0);
                    const int i1 = i0 + 1 >= len ? 0 : i0 + 1;
                    float s = b[i0] + fr * (b[i1] - b[i0]);
                    const float wp = ((float)g.age + g.aoff) * scale;
                    const int w0 = (int)wp;
                    gs[i] = s * (wn[w0] + (wp - (float)w0) * (wn[w0 + 1] - wn[w0]));
                    g.pos += g.inc;
                    if (glide) g.inc *= g.incMul;
                    if (g.pos >= dlen) g.pos -= dlen;
                    else if (g.pos < 0) g.pos += dlen;
                    ++g.age;
                }
            }
            else
            {
                const float* tb = tables[clampi(g.wave, 4, 23)];
                for (; i < m; ++i)
                {
                    const int i0 = (int)g.pos;
                    const float fr = (float)(g.pos - i0);
                    float s = tb[i0] + fr * (tb[i0 + 1] - tb[i0]);
                    const float wp = ((float)g.age + g.aoff) * scale;
                    const int w0 = (int)wp;
                    gs[i] = s * (wn[w0] + (wp - (float)w0) * (wn[w0 + 1] - wn[w0]));
                    g.pos += g.inc;
                    g.inc *= g.incMul;
                    if (g.pos >= (double)kTab) g.pos -= (double)kTab;
                    else if (g.pos < 0) g.pos += (double)kTab;
                    ++g.age;
                }
            }
            if (g.q > 0.001f)
            {
                // granQ: the grain through its own constant-Q band-pass
                const float qm = g.q, mk = g.k * g.kk;
                float ic1 = g.ic1, ic2 = g.ic2;
                const float a1 = g.a1, a2 = g.a2, a3 = g.a3;
                for (int j = i0s; j < m; ++j)
                {
                    const float v0 = gs[j], v3 = v0 - ic2;
                    const float v1 = a1 * ic1 + a2 * v3;
                    const float v2 = ic2 + a2 * ic1 + a3 * v3;
                    ic1 = 2.0f * v1 - ic1;
                    ic2 = 2.0f * v2 - ic2;
                    gs[j] = v0 + qm * (v1 * mk - v0);
                }
                g.ic1 = ic1; g.ic2 = ic2;
            }
            for (int j = i0s; j < m; ++j) { gl[j] += gs[j] * al; gr[j] += gs[j] * ar; }
            if (g.age >= g.len) g.active = false;
        }
        clockSamples += n;
        activeGrains = active;
        const float normTarget = p(NORMALIZE) > 0.5f ? 1.0f / std::sqrt((float)std::max(1, active)) * 1.6f : 1.0f;
        const float inGain = p(INGAIN), inFb = p(INFB), mainFb = p(MAINFB);
        const float recTarget = p(REC) > 0.5f ? 1.0f : 0.0f;
        const float grainG = p(GRAIN), dry = p(DRY);
        const int dmode = (int)p(DLYMODE);
        const float dtime = p(DLYTIME) * 0.001f * kSR, dfb = p(DLYFB), dlev = p(DLYLEVEL), rmix = p(RVBMIX);
        const bool fzFromGrains = p(FZ_SRC) > 0.5f;
        float pk = inPeak * 0.9f;
        for (int i = 0; i < n; ++i)
        {
            normG += (normTarget - normG) * 0.002f;
            float l = gl[i] * normG, r = gr[i] * normG;
            const float x = 0.5f * (inL[i] + inR[i]);
            pk = std::max(pk, std::fabs(x));
            // record
            if (recG < recTarget) recG = std::min(recTarget, recG + 1.0f / 220.0f);
            else if (recG > recTarget) recG = std::max(recTarget, recG - 1.0f / 220.0f);
            if (recG > 0.0f)
            {
                const float old = buf[w];
                const float nw = clampf(x * inGain + inFb * old + mainFb * 0.5f * (l + r), -4.0f, 4.0f);
                buf[w] = old + recG * (nw - old);
                if (++w >= len) w = 0;
            }
            // freeze history + voices
            hist[histW] = fzFromGrains ? 0.5f * (l + r) : x;
            if (++histW >= kHistSize) histW = 0;
            ++histCount;
            float fl = 0, fr = 0;
            for (int vi = 0; vi < kFzVoices; ++vi)
            {
                FzVoice& v = fz[vi];
                if (!v.active) continue;
                if (v.rp >= (double)kHop) { v.rp -= (double)kHop; synthHop(v, vi); }
                const int j0 = (int)v.rp;
                const float f = (float)(v.rp - j0);
                float s = v.outBuf[j0] + f * (v.outBuf[j0 + 1] - v.outBuf[j0]);
                v.rp += ratio[vi];
                if (v.gate) v.env = std::min(1.0f, v.env + attackInc);
                else
                {
                    v.env -= releaseInc;
                    if (v.env <= 0) { v.env = 0; v.active = false; }
                }
                s *= v.env;
                fl += s * gainL[vi];
                fr += s * gainR[vi];
            }
            l = l * grainG + fl;
            r = r * grainG + fr;
            // delay (stereo / ping-pong) on the grain + freeze bus
            if (dmode > 0)
            {
                const float yl = dl.tap(dtime), yr = dr.tap(dtime);
                if (dmode == 1) { dl.push(l + yl * dfb); dr.push(r + yr * dfb); }
                else { dl.push(0.5f * (l + r) + yr * dfb); dr.push(yl * dfb); }
                l += yl * dlev;
                r += yr * dlev;
            }
            verbFade += (verbTarget - verbFade) * 0.0002f; // ~110 ms glide
            const float rm = rmix * verbFade;
            if (rm > 0.001f)
            {
                float wl, wr;
                verb.process(l, r, wl, wr);
                l += rm * (wl - l);
                r += rm * (wr - r);
            }
            outL[i] = softclip(l + inL[i] * dry);
            outR[i] = softclip(r + inR[i] * dry);
        }
        inPeak = pk;
        // position LFO
        const float inc = p(LFOSPEED) / kSR;
        lfoPhase += inc * (float)n;
        lfoPhase -= std::floor(lfoPhase);
    }

    // ------------------------------------------------------------------ freeze (port of SpectralFreeze)
    void startVoice(int i, bool live)
    {
        FzVoice& v = fz[i];
        if (!live)
        {
            const int tail = kHistSize - histW;
            std::memcpy(v.snap.data(), hist.data() + histW, sizeof(float) * tail);
            std::memcpy(v.snap.data() + tail, hist.data(), sizeof(float) * histW);
        }
        std::fill(v.ola.begin(), v.ola.end(), 0.0f);
        std::fill(v.outBuf.begin(), v.outBuf.end(), 0.0f);
        v.live = live; v.gate = true; v.active = true; v.fresh = true;
        v.rp = kHop; v.u = winLen; v.dir = -1; v.skipAcc = 0;
        v.age = ++ageCounter;
    }
    void releaseVoice(int i)
    {
        fz[i].gate = false;
        if (autoHeld == i) autoHeld = -1;
    }
    int nextVoice()
    {
        const int nv = std::max(1, fzAllowed); // under load only the first layers are handed out
        for (int k = 1; k <= nv; ++k)
        {
            const int v = (lastAuto + k + nv) % nv;
            if (!fz[v].active) return lastAuto = v;
        }
        int best = -1;
        for (int v = 0; v < nv; ++v) if (!fz[v].gate && (best < 0 || fz[v].env < fz[best].env)) best = v;
        if (best < 0) for (int v = 0; v < nv; ++v) if (best < 0 || fz[v].age < fz[best].age) best = v;
        return lastAuto = best;
    }
    void fetch(const FzVoice& v, int64_t end, float* dst)
    {
        if (v.live)
        {
            int idx = (int)(((end - kN) % kHistSize + kHistSize) % kHistSize);
            for (int j = 0; j < kN; ++j) { frame[j] = hist[idx] * win[j]; if (++idx >= kHistSize) idx = 0; }
        }
        else
        {
            const float* src = v.snap.data() + (end - kN);
            for (int j = 0; j < kN; ++j) frame[j] = src[j] * win[j];
        }
        fft.forward(frame.data(), dst);
    }
    void advance(FzVoice& v, double step)
    {
        if (winLen <= 0.0) { v.u = 0; return; }
        auto r = [&v] { v.seed = v.seed * 1664525u + 1013904223u; return (double)(v.seed >> 8) / 16777216.0; };
        switch (movement)
        {
            case 0: v.u += step; while (v.u >= winLen) v.u -= winLen; break;
            case 1: v.u -= step; while (v.u < 0.0) v.u += winLen; break;
            case 3: if (r() < 0.04) v.dir = -v.dir; /* fallthrough */
            case 2:
                v.u += step * v.dir;
                if (v.u >= winLen) { v.u = winLen; v.dir = -1; }
                else if (v.u <= 0.0) { v.u = 0; v.dir = 1; }
                break;
            default:
                v.skipAcc += step;
                if (v.skipAcc >= 1.0) { v.skipAcc -= std::floor(v.skipAcc); v.u = r() * winLen; }
                break;
        }
        v.u = std::max(0.0, std::min(winLen, v.u));
    }
    void synthHop(FzVoice& v, int index)
    {
        v.outBuf[0] = v.outBuf[kHop];
        int64_t end;
        if (v.live) end = histCount;
        else
        {
            v.u = std::max(0.0, std::min(winLen, v.u));
            const double back = std::max(0.0, std::min((double)(kMaxOffset + kMaxDepth - 1), (double)offsetFrames + (winLen - v.u)));
            end = (int64_t)kHistSize - (int64_t)std::llround(back * kHop);
            end = std::max((int64_t)(kN + kHop), std::min((int64_t)kHistSize, end));
        }
        fetch(v, end - kHop, bufA.data());
        fetch(v, end, bufB.data());
        for (int k = 0; k < kBins; ++k)
        {
            const float ar = bufA[2 * k], ai = bufA[2 * k + 1], br = bufB[2 * k], bi = bufB[2 * k + 1];
            const float mag = std::sqrt(br * br + bi * bi);
            mags[k] = mag;
            float pr = v.phRe[k], pi = v.phIm[k];
            if (v.fresh)
            {
                if (mag > 1e-12f) { pr = br / mag; pi = bi / mag; } else { pr = 1; pi = 0; }
            }
            else
            {
                const float cr = br * ar + bi * ai, ci = bi * ar - br * ai;
                const float cm = std::sqrt(cr * cr + ci * ci);
                if (cm > 1e-20f)
                {
                    const float nr = (pr * cr - pi * ci) / cm, nim = (pr * ci + pi * cr) / cm;
                    const float nm = std::sqrt(nr * nr + nim * nim);
                    if (nm > 1e-12f) { pr = nr / nm; pi = nim / nm; }
                }
            }
            v.phRe[k] = pr;
            v.phIm[k] = pi;
        }
        v.fresh = false;
        if (ether < 0.999f)
        {
            int numPeaks = 0;
            for (int k = 1; k < kBins - 1; ++k)
                if (mags[k] > mags[k - 1] && mags[k] >= mags[k + 1]) peakScratch[numPeaks++] = mags[k];
            const float e = ether;
            const int wanted = std::max(2, (int)(0.25f * (float)kBins * e * e * e));
            float thr = 0;
            if (numPeaks > wanted)
            {
                std::nth_element(peakScratch.begin(), peakScratch.begin() + (wanted - 1), peakScratch.begin() + numPeaks, std::greater<float>());
                thr = peakScratch[wanted - 1];
            }
            std::fill(keep.begin(), keep.end(), (uint8_t)0);
            for (int k = 1; k < kBins - 1; ++k)
                if (mags[k] >= thr && mags[k] > mags[k - 1] && mags[k] >= mags[k + 1])
                    for (int j = std::max(0, k - 2); j <= std::min(kBins - 1, k + 2); ++j) keep[j] = 1;
            for (int k = 0; k < kBins; ++k) if (!keep[k]) mags[k] = 0;
        }
        for (int k = 0; k < kBins; ++k) { bufB[2 * k] = mags[k] * v.phRe[k]; bufB[2 * k + 1] = mags[k] * v.phIm[k]; }
        fft.inverse(bufB.data(), frame.data());
        const float norm = 2.0f / 3.0f;
        for (int j = 0; j < kN; ++j) v.ola[j] += frame[j] * win[j] * norm;
        std::memcpy(v.outBuf.data() + 1, v.ola.data(), sizeof(float) * kHop);
        std::memmove(v.ola.data(), v.ola.data() + kHop, sizeof(float) * (kN - kHop));
        std::fill(v.ola.end() - kHop, v.ola.end(), 0.0f);
        if (!v.live) advance(v, speed / ratio[index]);
    }

    void publish()
    {
        setState(0, (float)bufLen / kSR);
        setState(1, p(REC) > 0.5f ? 1.0f : 0.0f);
        setState(2, (float)activeGrains);
        setState(3, inPeak);
        const double dlen = (double)bufLen;
        for (int gi = 0; gi < kShownGrains; ++gi)
        {
            const Grain& g = grains[gi];
            if (!g.active || g.wave != 0) { setState(10 + gi, -1); continue; }
            double behind = (double)w - g.pos;
            if (behind < 0) behind += dlen;
            setState(10 + gi, (float)(1.0 - behind / dlen));
        }
        for (int i = 0; i < kFingers; ++i)
        {
            setState(60 + i, notes[i].active ? notes[i].x : -1);
            setState(70 + i, notes[i].active ? notes[i].env : 0);
        }
        for (int v = 0; v < kFzVoices; ++v)
        {
            const FzVoice& f = fz[v];
            setState(80 + v, !f.active ? 0.0f : !f.gate ? 3.0f : f.live ? 2.0f : 1.0f);
            setState(84 + v, f.env);
            setState(88 + v, f.live || winLen <= 0 ? 1.0f : (float)(f.u / winLen));
        }
        setState(92, notes[kDrone].env);
        int k = 0;
        for (int i = kFingers; i < kDrone; ++i) if (notes[i].active) ++k;
        setState(93, (float)k);
        // where key / drone clouds read
        setState(94, 1.0f - p(POS));
        // fill factor (Roads): density x grain duration per cloud (nominal), and the measured overlap
        const float dens = 1000.0f / std::max(2.0f, p(RATE));
        setState(95, dens * p(SIZE) * 0.001f);
        ffAcc += activeGrains; ++ffN;
        if (ffN >= 20) { ffShown = (float)(ffAcc / ffN); ffAcc = 0; ffN = 0; }
        setState(96, ffShown);
        setState(97, dens);
        int clouds = 0;
        for (const Note& nt : notes) if (nt.active) ++clouds;
        setState(98, (float)clouds);
        setState(99, (float)clockSamples / kSR);
    }
};

Module* makeGrainfield() { return new Grainfield(); }
}
