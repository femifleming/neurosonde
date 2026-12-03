// Oneirophone for the tablet: port of ~/oneirophone/Source/Engine.h (JUCE replaced: random, IIR, reverb,
// voice stack) on the unchanged model (jni/mods/oneiro/Model.h = the user's Model.h).
//
// Sine primaries chosen so the EAR makes the tones you ask for (difference tones, after Chechile).
// Tablet additions:
//  - the touch voice: on the primaries pad, one finger = f1 (x, log Hz) with f2 = f1 x ratio (y);
//    two fingers = f1 and f2 directly; three = a three-tone chord. y of the 2nd/3rd finger = its level.
//  - the predicted ear tones of the sounding voice (power-series model + salience) are published for the
//    screen, with the 0.229 detection threshold.
//  - listening: route the Tap (or any app) into it and the EAR tone follows the input's pitch (YIN, oneiro/Listen.h)
//    times an interval; the solver finds the primaries exactly as for a key. Its loudness follows the input's, so
//    it breathes with the source; low confidence (noise, silence) holds the last pitch or fades, never jumps.
#include "Module.h"
#include "Dsp.h"
#include "oneiro/Model.h"
#include "oneiro/Listen.h"
#include <array>

namespace tf
{
namespace
{
using namespace oneiro;

enum P
{
    O_MODE = 0, O_KEYTARGET, O_KEYOCT, O_QDT, O_CDT, O_C3, O_F1, O_F2, O_RATIO, O_HALFBY, O_PARTIALS, O_SCALENOTE,
    O_LVL1, O_LVL2, O_LVL3, O_PHASE2, O_SPREAD, O_CLUSTER, O_CLUSTERHZ, O_DRIFT, O_TREMRATE, O_TREMDEPTH, O_TREMASYNC,
    O_PULSE, O_PULSEMS, O_PROBE, O_PROBETARGET, O_GUIDE, O_GUIDETARGET, O_PHANTOM, O_MASK, O_MASKLO, O_MASKHI,
    O_ATTACK, O_DECAY, O_SUSTAIN, O_RELEASE, O_GLIDE, O_VELSENS, O_MONO, O_HOLD, O_DREAMCYCLE, O_DREAMDEPTH,
    O_CAVERN, O_CAVERNSIZE, O_BLURMS, O_BLURFB, O_BLURMIX, O_LEVEL, O_PADLO, O_PADHI, O_PADRATIO,
    // listening (appended 2026-12: the indices above are unchanged)
    O_LISTEN, O_INTERVAL, O_LGLIDE, O_LCONF, O_LHOLD, O_THROUGH,
    O_COUNT
};

const ParamSpec kSpecs[O_COUNT] = {
    { "mode", 0, 6, 0, INT, "", "mode" },
    { "keytarget", 0, 4, 1, INT, "", "keys play" },
    { "keyoct", -3, 3, 0, INT, "", "key octave" },
    { "qdt", 20, 2000, 400, EXP, "hz", "qdt  f2-f1" },
    { "cdt", 20, 3000, 1200, EXP, "hz", "cdt  2f1-f2" },
    { "c3", 20, 2000, 300, EXP, "hz", "c3  f1+f2-f3" },
    { "f1", 100, 8000, 1600, EXP, "hz", "f1" },
    { "f2", 100, 10000, 2000, EXP, "hz", "f2" },
    { "ratio", 1.01f, 2.0f, 1.22f, LIN, "x", "ratio f2/f1" },
    { "halfby", 0, 1, 0, INT, "", "half by" },
    { "partials", 2, 12, 12, INT, "", "dp partials" },
    { "scalenote", 1, 33, 10, INT, "", "scale vii note" },
    { "lvl1", 0, 1, 1, LIN, "%", "level f1" },
    { "lvl2", 0, 1, 1, LIN, "%", "level f2" },
    { "lvl3", 0, 1, 1, LIN, "%", "level f3+" },
    { "phase2", 0, 360, 0, LIN, "°", "phase f2" },
    { "spread", 0, 1, 0.35f, LIN, "%", "spread" },
    { "cluster", 1, 4, 1, INT, "", "cluster" },
    { "clusterhz", 0, 10, 2, LIN, "hz", "cluster beat" },
    { "drift", 0, 1.5f, 0, LIN, "", "drift" },
    { "tremrate", 0.1f, 20, 4, EXP, "hz", "tremor rate" },
    { "tremdepth", 0, 1, 0, LIN, "%", "tremor" },
    { "tremasync", 0, 1, 0, BOOL, "", "tremor async" },
    { "pulse", 0, 1, 0, BOOL, "", "pulsation" },
    { "pulsems", 20, 500, 100, EXP, "ms", "pulse length" },
    { "probe", 0, 1, 0, LIN, "%", "probe" },
    { "probetarget", 0, 3, 0, INT, "", "probe tone" },
    { "guide", 0, 1, 0, LIN, "%", "guide" },
    { "guidetarget", 0, 3, 0, INT, "", "guide tone" },
    { "phantom", 0, 1, 0, LIN, "%", "phantom tones" },
    { "mask", 0, 1, 0, LIN, "%", "masking noise" },
    { "masklo", 20, 5000, 300, EXP, "hz", "mask low" },
    { "maskhi", 100, 12000, 1500, EXP, "hz", "mask high" },
    { "attack", 0.001f, 5, 0.3f, EXP, "s", "attack" },
    { "decay", 0.01f, 5, 0.4f, EXP, "s", "decay" },
    { "sustain", 0, 1, 1, LIN, "%", "sustain" },
    { "release", 0.01f, 10, 1.2f, EXP, "s", "release" },
    { "glide", 0, 2, 0, LIN, "s", "glide" },
    { "velsens", 0, 1, 0.5f, LIN, "%", "velocity" },
    { "mono", 0, 1, 0, BOOL, "", "mono" },
    { "hold", 0, 1, 0, BOOL, "", "hold drone" },
    { "dreamcycle", 10, 600, 90, EXP, "s", "night length" },
    { "dreamdepth", 0, 1, 0, LIN, "%", "dream" },
    { "cavern", 0, 1, 0.15f, LIN, "%", "cavern" },
    { "cavernsize", 0, 1, 0.85f, LIN, "%", "cavern size" },
    { "blurms", 10, 2000, 300, EXP, "ms", "blur time" },
    { "blurfb", 0, 0.95f, 0.3f, LIN, "%", "blur feedback" },
    { "blurmix", 0, 1, 0, LIN, "%", "blur" },
    { "level", 0, 1, 0.5f, LIN, "%", "level" },
    { "padlo", 100, 2000, 400, EXP, "hz", "pad low" },
    { "padhi", 800, 10000, 4000, EXP, "hz", "pad high" },
    { "padratio", 1.02f, 1.8f, 1.22f, LIN, "x", "pad ratio" },
    { "listen", 0, 2, 0, INT, "", "listen" },                  // 0 off, 1 follow the input's pitch, 2 follow + harmonies
    { "interval", 0, 7, 0, INT, "", "interval" },              // the ear tone against the input (kIntervals)
    { "listenglide", 1, 2000, 40, EXP, "ms", "listen glide" },
    { "listenconf", 0, 1, 0.6f, LIN, "%", "confidence" },      // below it the pitch is not trusted
    { "listenhold", 0, 1, 0, BOOL, "", "hold pitch" },         // input gone: keep sounding the last pitch
    { "through", 0, 1, 0, LIN, "%", "input through" },         // the input heard dry while listening (off: all of it)
};

// the ear tone against the input's pitch: unison, octave down, octave up, fifth, fourth, major third, minor third,
// two octaves down
const float kIntervals[8] = { 1.0f, 0.5f, 2.0f, 1.5f, 4.0f / 3.0f, 1.25f, 1.2f, 0.25f };
// "+ harmonies": two more listening voices, a fifth and an octave above the first
const float kHarmony[3] = { 1.0f, 1.5f, 2.0f };
const float kHarmonyAmp[3] = { 1.0f, 0.6f, 0.5f };

struct Params
{
    Settings s;
    int keyTarget = kQDT, keyOct = 0;
    float lvl[3] { 1, 1, 1 };
    float phase2 = 0, spread = 0.35f;
    int cluster = 1; float clusterHz = 2;
    float drift = 0, tremRate = 4, tremDepth = 0; bool tremAsync = false;
    bool pulse = false; float pulseMs = 100, probe = 0; int probeTarget = 0;
    float guide = 0; int guideTarget = 0; float phantom = 0;
    float mask = 0, maskLo = 300, maskHi = 1500;
    float attack = 0.3f, decay = 0.4f, sustain = 1, release = 1.2f, glide = 0, velSens = 0.5f;
    bool mono = false, hold = false;
    float dreamCycle = 90, dreamDepth = 0;
    float cavern = 0.15f, cavernSize = 0.85f, blurMs = 300, blurFb = 0.3f, blurMix = 0;
    float level = 0.5f;
};

struct JRand // juce::Random stand-in: nextFloat in [0,1)
{
    uint32_t s = 1;
    void setSeed(uint32_t v) { s = v ? v : 1; }
    float nextFloat() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return (float)(s >> 8) * (1.0f / 16777216.0f); }
};

struct SineTable
{
    static const SineTable& get() { static SineTable t; return t; }
    inline float at(double ph) const
    {
        const double x = ph * N; const int i = (int)x; const float fr = (float)(x - i);
        return t[(size_t)i] + fr * (t[(size_t)i + 1] - t[(size_t)i]);
    }
    static constexpr int N = 4096;
    std::array<float, N + 1> t {};
    SineTable() { for (int i = 0; i <= N; ++i) t[(size_t)i] = (float)std::sin(2.0 * 3.14159265358979 * i / N); }
};

struct Osc
{
    double ph = 0;
    inline float tick(double inc) { const float v = SineTable::get().at(ph); ph += inc; ph -= std::floor(ph); return v; }
};

struct Wander
{
    float v = 0, target = 0; int count = 0;
    JRand rng;
    float tick(float rateHz, float sr)
    {
        if (--count <= 0) { target = rng.nextFloat() * 2 - 1; count = std::max(1, (int)(sr / std::max(0.01f, rateHz))); }
        v += (target - v) * std::min(1.0f, rateHz * 3.0f / sr);
        return v;
    }
};

// Freeverb (what juce::Reverb is): 8 combs + 4 allpasses per side
struct Freeverb
{
    static constexpr int NC = 8, NA = 4;
    std::vector<float> comb[2][NC], ap[2][NA];
    int ci[2][NC] = {}, ai[2][NA] = {};
    float cst[2][NC] = {};
    float roomSize = 0.85f, damping = 0.25f, wet = 0.1f;
    void prepare()
    {
        static const int cl[NC] = { 1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617 };
        static const int al[NA] = { 556, 441, 341, 225 };
        for (int s = 0; s < 2; ++s)
        {
            for (int i = 0; i < NC; ++i) comb[s][i].assign((size_t)(cl[i] + s * 23), 0.0f);
            for (int i = 0; i < NA; ++i) ap[s][i].assign((size_t)(al[i] + s * 23), 0.0f);
        }
    }
    void process(float* L, float* R, int n)
    {
        const float fb = 0.7f + 0.28f * roomSize, d = damping * 0.4f;
        for (int k = 0; k < n; ++k)
        {
            const float in = (L[k] + R[k]) * 0.015f;
            float out[2];
            for (int s = 0; s < 2; ++s)
            {
                float acc = 0;
                for (int i = 0; i < NC; ++i)
                {
                    auto& b = comb[s][i];
                    float y = b[(size_t)ci[s][i]];
                    cst[s][i] = y * (1 - d) + cst[s][i] * d;
                    b[(size_t)ci[s][i]] = in + cst[s][i] * fb;
                    if (++ci[s][i] >= (int)b.size()) ci[s][i] = 0;
                    acc += y;
                }
                for (int i = 0; i < NA; ++i)
                {
                    auto& b = ap[s][i];
                    float bo = b[(size_t)ai[s][i]];
                    b[(size_t)ai[s][i]] = acc + bo * 0.5f;
                    acc = bo - acc;
                    if (++ai[s][i] >= (int)b.size()) ai[s][i] = 0;
                }
                out[s] = acc;
            }
            L[k] += out[0] * wet * 3.0f;
            R[k] += out[1] * wet * 3.0f;
        }
    }
};

enum Cmd { C_DREAM_PHASE = 1, C_ALLOFF = 2 };
}

class OneiroModule : public Module
{
public:
    static constexpr int maxVoices = 8, ctl = 32, maxCluster = 4, maxPhantom = 12;
    static constexpr int HOLD = maxVoices, TOUCH = maxVoices + 1, LISTEN = maxVoices + 2, NLISTEN = 3, NV = maxVoices + 2 + NLISTEN;

    int id() const override { return M_ONEIRO; }
    const char* name() const override { return "oneirophone"; }
    const ParamSpec* specs(int& n) const override { n = O_COUNT; return kSpecs; }
    // it listens: routed audio drives the ear tone (listen on); the input is heard through it (all of it while
    // listen is off, the "input through" share while on). A fresh session doesn't route the Tap into it.
    bool takesInput() const override { return true; }
    bool passesInput() const override { return true; }
    bool tapByDefault() const override { return false; }

    void prepare() override
    {
        sr = 44100.0;
        SineTable::get();
        for (auto& v : voices) v = Voice();
        delay[0].assign((size_t)(sr * 2.1) + 8, 0.0f);
        delay[1].assign((size_t)(sr * 2.1) + 8, 0.0f);
        dpos = 0;
        reverb.prepare();
        for (int i = 0; i < NV; ++i) voices[(size_t)i].wander.rng.setSeed(1234 + i * 77);
        noise.setSeed(99);
        driftJit.setSeed(5);
        hypnogram(); // build the static table here, not on the audio thread
        readParams();
    }

    void reset() override
    {
        for (auto& v : voices) { v.active = false; }
        nstack = 0;
        for (auto& f : fingerDown) f = false;
        listenForget();
        tracker.reset();
        listenMode = 0;
    }

    // ---------------------------------------------------------------- params
    void readParams()
    {
        Params np;
        np.s.mode = (int)p(O_MODE); np.s.qdt = p(O_QDT); np.s.cdt = p(O_CDT); np.s.c3 = p(O_C3);
        np.s.f1 = p(O_F1); np.s.f2 = p(O_F2); np.s.ratio = p(O_RATIO); np.s.halfBy = (int)p(O_HALFBY);
        np.s.partials = (int)p(O_PARTIALS); np.s.scaleNote = (int)p(O_SCALENOTE);
        np.keyTarget = (int)p(O_KEYTARGET); np.keyOct = (int)p(O_KEYOCT);
        np.lvl[0] = p(O_LVL1); np.lvl[1] = p(O_LVL2); np.lvl[2] = p(O_LVL3);
        np.phase2 = p(O_PHASE2); np.spread = p(O_SPREAD); np.cluster = clampi((int)p(O_CLUSTER), 1, maxCluster); np.clusterHz = p(O_CLUSTERHZ);
        np.drift = p(O_DRIFT); np.tremRate = p(O_TREMRATE); np.tremDepth = p(O_TREMDEPTH); np.tremAsync = p(O_TREMASYNC) > 0.5f;
        np.pulse = p(O_PULSE) > 0.5f; np.pulseMs = p(O_PULSEMS); np.probe = p(O_PROBE); np.probeTarget = (int)p(O_PROBETARGET);
        np.guide = p(O_GUIDE); np.guideTarget = (int)p(O_GUIDETARGET); np.phantom = p(O_PHANTOM);
        np.mask = p(O_MASK); np.maskLo = p(O_MASKLO); np.maskHi = p(O_MASKHI);
        np.attack = p(O_ATTACK); np.decay = p(O_DECAY); np.sustain = p(O_SUSTAIN); np.release = p(O_RELEASE);
        np.glide = p(O_GLIDE); np.velSens = p(O_VELSENS); np.mono = p(O_MONO) > 0.5f; np.hold = p(O_HOLD) > 0.5f;
        np.dreamCycle = p(O_DREAMCYCLE); np.dreamDepth = p(O_DREAMDEPTH);
        np.cavern = p(O_CAVERN); np.cavernSize = p(O_CAVERNSIZE); np.blurMs = p(O_BLURMS); np.blurFb = p(O_BLURFB); np.blurMix = p(O_BLURMIX);
        np.level = p(O_LEVEL);
        if (np.mono != prm.mono) allOff();
        prm = np;
        auto& h = voices[HOLD];
        if (prm.hold && (!h.active || h.stage == Release)) { h.note = -1; h.keyHz = -1; h.vel = 0.8f; h.age = ++ageCounter; start(h, h.active); }
        if (!prm.hold && h.active && h.stage != Release) h.stage = Release;
    }

    // ---------------------------------------------------------------- notes (MIDI-like, from keys / seaflake)
    void noteOn(int note, float vel, int tag)
    {
        const double hz = 440.0 * std::pow(2.0, (note - 69) / 12.0);
        if (prm.mono)
        {
            removeStack(note);
            if (nstack < 16) stack[nstack++] = note;
            auto& v = voices[0];
            const bool legato = v.active && v.stage != Release;
            v.note = note; v.tag = tag; v.keyHz = (float)hz; v.vel = vel; v.age = ++ageCounter;
            if (!legato) start(v, false); else v.stage = v.stage == Attack ? Attack : Decay;
            return;
        }
        Voice* pick = nullptr;
        for (int i = 0; i < maxVoices; ++i) if (voices[(size_t)i].active && voices[(size_t)i].tag == tag) pick = &voices[(size_t)i];
        // overload guard: under load new notes use fewer voices (ringing ones finish)
        const int nAlloc = clampi((int)std::lround(maxVoices * EngineApi::quality()), 2, maxVoices);
        if (!pick) for (int i = 0; i < nAlloc; ++i) if (!voices[(size_t)i].active) { pick = &voices[(size_t)i]; break; }
        if (!pick)
            for (int pass = 0; pass < 2 && !pick; ++pass)
            {
                uint64_t best = UINT64_MAX;
                for (int i = 0; i < nAlloc; ++i)
                {
                    auto& v = voices[(size_t)i];
                    if (pass == 0 && v.stage != Release) continue;
                    if (v.age < best) { best = v.age; pick = &v; }
                }
            }
        const bool fresh = !pick->active;
        pick->note = note; pick->tag = tag; pick->keyHz = (float)hz; pick->vel = vel; pick->age = ++ageCounter;
        start(*pick, !fresh);
    }

    void noteMove(int tag, float pitch)
    {
        for (int i = 0; i < maxVoices; ++i)
        {
            auto& v = voices[(size_t)i];
            if (v.active && v.tag == tag) v.keyHz = 440.0f * std::pow(2.0f, (pitch - 69.0f) / 12.0f);
        }
    }

    void noteOff(int tag)
    {
        if (prm.mono)
        {
            auto& v = voices[0];
            if (v.tag != tag) { return; }
            removeStack(v.note);
            if (nstack > 0) { v.note = stack[nstack - 1]; v.keyHz = 440.0f * std::pow(2.0f, (v.note - 69) / 12.0f); return; }
            v.stage = Release;
            return;
        }
        for (int i = 0; i < maxVoices; ++i)
        {
            auto& v = voices[(size_t)i];
            if (v.active && v.tag == tag && v.stage != Release) v.stage = Release;
        }
    }

    void removeStack(int note)
    {
        int k = 0;
        for (int i = 0; i < nstack; ++i) if (stack[i] != note) stack[k++] = stack[i];
        nstack = k;
    }

    void allOff()
    {
        for (int i = 0; i < NV; ++i) if (voices[(size_t)i].active && i != HOLD) voices[(size_t)i].stage = Release;
        nstack = 0;
        for (auto& f : fingerDown) f = false;
        listenForget(); // a held listening pitch stops too; listening starts again with the next confident pitch
    }

    // ---------------------------------------------------------------- listening
    // forget the tracked pitch (silence, power off, mode change)
    void listenForget()
    {
        lTracked = 0; lSmoothLog = 0; lHz = 0; lNc = 0; lFollowing = false; lHeldAmp = 0; lAmpT = 0;
        lRawHz = 0; lConf = 0; inMs = 0; lLevel = 0; lState = 0;
    }

    // the routed input: sanitise, track its pitch and loudness, keep the listening voices alive
    void listenBlock(const float* inL, const float* inR, int n)
    {
        const int mode = clampi((int)p(O_LISTEN), 0, 2);
        if (mode != listenMode)
        {
            if (mode == 0) { listenForget(); tracker.reset(); }
            listenMode = mode;
        }
        if (mode == 0)
        {
            for (int h = 0; h < NLISTEN; ++h)
            {
                auto& v = voices[(size_t)(LISTEN + h)];
                if (v.active && v.stage != Release) v.stage = Release;
            }
            return;
        }
        // mono, non-finite -> silence, absurd levels clamped (keeps every sum below finite)
        float mono[kMaxBlock];
        float ms = 0;
        n = std::min(n, kMaxBlock);
        for (int i = 0; i < n; ++i)
        {
            float m = 0.5f * (inL[i] + inR[i]);
            m = std::isfinite(m) ? clampf(m, -8.0f, 8.0f) : 0.0f;
            mono[i] = m;
            ms += m * m;
        }
        ms /= (float)std::max(1, n);
        // loudness: fast up (~5 ms), slower down (~80 ms)
        const float dt = (float)n / (float)sr;
        const float k = 1.0f - std::exp(-dt / (ms > inMs ? 0.005f : 0.08f));
        inMs += (ms - inMs) * k;
        if (!std::isfinite(inMs)) inMs = 0;
        const float db = 10.0f * std::log10(inMs + 1e-12f);
        lLevel = clampf((db + 54.0f) / 42.0f, 0.0f, 1.0f); // -54 dBFS rms .. -12 dBFS rms -> 0..1

        if (tracker.push(mono, n)) onPitch();

        // the listening voices' loudness: the input's while the pitch is trusted; held (hold) or 0 (fade) when not
        const float lvlAmp = lLevel * lLevel;
        if (lFollowing) lHeldAmp = std::max(lvlAmp, lHeldAmp * std::exp(-dt / 0.6f));
        const bool hold = p(O_LHOLD) > 0.5f;
        if (lFollowing) lAmpT = lvlAmp;
        else lAmpT = hold && lTracked > 0 ? lHeldAmp : 0.0f;
        lState = lTracked <= 0 ? 0 : lFollowing ? 1 : hold ? 2 : 3;

        for (int h = 0; h < NLISTEN; ++h)
        {
            auto& v = voices[(size_t)(LISTEN + h)];
            const bool want = h == 0 || mode == 2;
            if (want && (!v.active || v.stage == Release))
            {
                v.note = -3 - h; v.tag = -3 - h; v.keyHz = -1; v.vel = 1.0f; v.age = ++ageCounter;
                start(v, v.active);
                v.stage = Follow;
            }
            else if (!want && v.active && v.stage != Release) v.stage = Release;
            if (v.active && v.stage == Follow) v.followT = lAmpT * kHarmonyAmp[h];
        }
    }

    // one finished analysis: trust it (confidence), confirm it (two agreeing frames to start, median of three after)
    void onPitch()
    {
        lRawHz = tracker.hz; lConf = tracker.conf;
        const bool ok = lConf >= p(O_LCONF) && lRawHz > 50.0f && lRawHz < 1200.0f;
        if (!ok) { lNc = 0; lFollowing = false; return; }
        lCand[lNc % 3] = lRawHz;
        ++lNc;
        if (lNc == 1) { lFollowing = false; return; } // one frame alone (after a gap) is not trusted yet
        float f;
        if (lNc == 2)
        {
            const float a = lCand[0], b = lCand[1];
            if (std::fabs(std::log2(b / a)) > 1.0f / 12.0f) { lCand[0] = b; lNc = 1; lFollowing = false; return; }
            f = b;
        }
        else
        {
            float a = lCand[0], b = lCand[1], c = lCand[2];
            f = std::max(std::min(a, b), std::min(std::max(a, b), c)); // median of three
        }
        if (lNc > 1000) lNc = 3 + lNc % 3; // same ring slot, stays >= 3
        lTracked = f;
        lFollowing = true;
    }

    // ---------------------------------------------------------------- touch voice
    float padHz(float x) const { return p(O_PADLO) * std::pow(p(O_PADHI) / p(O_PADLO), clampf(x, 0, 1)); }

    void updateTouch()
    {
        int idx[3], n = 0;
        for (int i = 0; i < 10 && n < 3; ++i) if (fingerDown[i]) idx[n++] = i;
        auto& v = voices[TOUCH];
        if (n == 0) { if (v.active && v.stage != Release) v.stage = Release; return; }
        Primaries pr;
        if (n == 1)
        {
            // one finger: f1 from x, ratio from y (top = wide, bottom = narrow: 1.02 .. padratio*1.4)
            const float f1 = padHz(fx[idx[0]]);
            const float r = 1.02f + (1.0f - fy[idx[0]]) * (p(O_PADRATIO) * 1.3f - 1.02f);
            pr.n = 2; pr.f[0] = f1; pr.f[1] = f1 * r;
            touchAmp[0] = touchAmp[1] = 1;
        }
        else
        {
            pr.n = n;
            for (int k = 0; k < n; ++k)
            {
                pr.f[(size_t)k] = padHz(fx[idx[k]]);
                touchAmp[k] = k == 0 ? 1.0f : clampf(1.15f - fy[idx[k]], 0.1f, 1.0f);
            }
        }
        touchPr = pr;
        touchN = n;
        if (!v.active || v.stage == Release)
        {
            v.note = -2; v.tag = -2; v.keyHz = -1; v.vel = 0.85f; v.age = ++ageCounter;
            start(v, v.active);
        }
    }

    void onEvent(const Event& e) override
    {
        switch (e.type)
        {
            case EV_TOUCH:
            {
                if (e.a != 0) break;
                const int pid = clampi(e.c, 0, 9);
                if (e.b == 0 || e.b == 1) { fingerDown[pid] = true; fx[pid] = e.x; fy[pid] = e.y; }
                else fingerDown[pid] = false;
                updateTouch();
                break;
            }
            case EV_NOTE_ON:
            {
                const int note = (int)std::lround(e.x);
                noteOn(note, clampf(e.y, 0.05f, 1), e.a);
                if (std::fabs(e.x - note) > 0.001f) noteMove(e.a, e.x);
                break;
            }
            case EV_NOTE_MOVE: noteMove(e.a, e.x); break;
            case EV_NOTE_OFF: noteOff(e.a); break;
            case EV_ALL_OFF: allOff(); break;
            case EV_CMD:
                if (e.a == C_DREAM_PHASE) dreamPhase = clampf(e.x, 0, 0.9999f);
                else if (e.a == C_ALLOFF) allOff();
                break;
            default: break;
        }
    }

    // ---------------------------------------------------------------- render
    // switched on: page in the voices, reverb and blur delay here (UI thread), not in the first audio block
    void warm() override
    {
        touch(voices.data(), sizeof(voices));
        for (int s = 0; s < 2; ++s)
        {
            for (auto& c : reverb.comb[s]) touch(c.data(), c.size() * sizeof(float));
            for (auto& a : reverb.ap[s]) touch(a.data(), a.size() * sizeof(float));
            touch(delay[s].data(), delay[s].size() * sizeof(float));
        }
        touch(this, sizeof(*this));
    }

    void process(const float* inL, const float* inR, float* L, float* R, int n) override
    {
        readParams();
        listenBlock(inL, inR, n);
        std::fill(L, L + n, 0.0f);
        std::fill(R, R + n, 0.0f);
        int pos = 0;
        while (pos < n)
        {
            if (ctlCount <= 0) { control(); ctlCount = ctl; }
            const int m = std::min(n - pos, ctlCount);
            renderChunk(L + pos, R + pos, m);
            pos += m; ctlCount -= m;
        }
        // nothing may stay NaN for good: a poisoned block is silenced and the state that carries it is cleared
        const float chk = effects(L, R, n, inL, inR);
        if (heavyAge < 1000) ++heavyAge;
        if (!std::isfinite(chk)) recoverFromNaN(L, R, n);
        publish();
    }

    void recoverFromNaN(float* L, float* R, int n)
    {
        std::fill(L, L + n, 0.0f);
        std::fill(R, R + n, 0.0f);
        for (auto& v : voices)
        {
            v.env = 0; v.validGain = 0; v.firstSolve = true;
            for (int i = 0; i < 12; ++i) { v.amp[(size_t)i] = 0; v.hz[(size_t)i] = 100; for (auto& j : v.jit[(size_t)i]) j = 0; }
            for (auto& a : v.phAmpSm) a = 0;
            for (auto& o : v.osc) for (auto& c : o) c.ph = 0;
            for (auto& o : v.guide) o.ph = 0;
            for (auto& o : v.ph) o.ph = 0;
            v.probe.ph = 0;
        }
        // the delay lines (~0.8 MB) at most every 40 blocks: a NaN that keeps coming can't make every block heavy,
        // and one that went away is cleared out of them within half a second
        if (heavyAge >= 40)
        {
            heavyAge = 0;
            for (auto& d : delay) std::fill(d.begin(), d.end(), 0.0f);
            for (int s = 0; s < 2; ++s)
            {
                for (auto& c : reverb.comb[s]) std::fill(c.begin(), c.end(), 0.0f);
                for (auto& a : reverb.ap[s]) std::fill(a.begin(), a.end(), 0.0f);
            }
        }
        for (int s = 0; s < 2; ++s) for (auto& c : reverb.cst[s]) c = 0;
        for (int c = 0; c < 2; ++c) { maskHp[c] = Svf(); maskLp[c] = Svf(); }
        lastLo = lastHi = -1;
        limGain = 1; activity = 0; gateSm = 1;
        listenForget();
        tracker.reset();
        ++nanResets;
    }

private:
    enum Stage { Attack, Decay, Sustain, Release, Follow /* listening: the envelope follows the input's loudness */ };
    struct Voice
    {
        bool active = false;
        int note = -1, tag = -1; float keyHz = -1, vel = 0.8f; uint64_t age = 0;
        Stage stage = Attack; float env = 0;
        int n = 0;
        std::array<float, 12> hz {}, hzTarget {}, amp {}, ampTarget {}, pan {};
        std::array<std::array<Osc, maxCluster>, 12> osc {};
        std::array<std::array<float, maxCluster>, 12> jit {};
        std::array<Osc, 4> guide {}; std::array<float, 4> guideHz {};
        std::array<Osc, maxPhantom> ph {}; std::array<float, maxPhantom> phHz {}, phAmp {}, phAmpSm {};
        Osc probe; float probeHz = 0;
        std::array<float, 12> tremPh {}, tremRateMul {};
        bool firstSolve = true;
        Wander wander;
        float validGain = 1, validTarget = 1;
        float followT = 0; // Follow stage: the envelope's target
    };

    void start(Voice& v, bool retrigger)
    {
        if (!retrigger || !v.active)
        {
            v.env = 0; v.firstSolve = true;
            JRand r; r.setSeed((uint32_t)v.age * 31 + 7);
            for (int i = 0; i < 12; ++i)
            {
                for (int c = 0; c < maxCluster; ++c) v.osc[(size_t)i][(size_t)c].ph = 0;
                v.tremPh[(size_t)i] = r.nextFloat(); v.tremRateMul[(size_t)i] = 0.8f + 0.4f * r.nextFloat();
                for (int c = 0; c < maxCluster; ++c) v.jit[(size_t)i][(size_t)c] = 0;
            }
            for (int c = 0; c < maxCluster; ++c) v.osc[1][(size_t)c].ph = prm.phase2 / 360.0;
            for (auto& o : v.ph) o.ph = 0;
            for (auto& a : v.phAmpSm) a = 0;
        }
        v.active = true; v.stage = Attack;
    }

    float targetHz(const Voice& v) const
    {
        if (v.keyHz <= 0) return -1;
        return v.keyHz * std::pow(2.0f, (float)prm.keyOct);
    }

    void control()
    {
        const float csr = (float)sr / ctl;
        dreamPhase += 1.0 / (prm.dreamCycle * csr);
        dreamPhase -= std::floor(dreamPhase);
        const int st = stageAt((float)dreamPhase);
        const auto target = stageBands(st);
        const float k = std::min(1.0f, 1.0f / (1.2f * csr));
        for (int b = 0; b < 4; ++b) bands[(size_t)b] += (target[(size_t)b] - bands[(size_t)b]) * k;
        ebbPhase += 0.045 / csr; ebbPhase -= std::floor(ebbPhase);
        stage = st;
        const float d = prm.dreamDepth;
        const float ebb = 0.5f - 0.5f * std::cos((float)ebbPhase * kTwoPi);
        const float driftAmt = clampf(prm.drift + d * bands[3] * 0.6f, 0.0f, 1.5f);
        const float tremAmt = clampf(prm.tremDepth + d * bands[2] * 0.5f, 0.0f, 1.0f);

        if (prm.pulse)
        {
            pulsePhase += (double)ctl / (sr * 2.0 * prm.pulseMs / 1000.0);
            pulsePhase -= std::floor(pulsePhase);
            gateTarget = pulsePhase < 0.5 ? 1.0f : 0.0f;
        }
        else gateTarget = 1;

        // listening: the tracked pitch, glided in octaves; a silent voice starts on the pitch (no slide from the last)
        if (listenMode > 0 && lTracked > 0)
        {
            const float tl = std::log2(lTracked);
            const float gk = 1.0f - std::exp(-1.0f / (std::max(1.0f, p(O_LGLIDE)) * 0.001f * csr));
            if (lSmoothLog == 0 || voices[LISTEN].env < 0.003f || !std::isfinite(lSmoothLog)) lSmoothLog = tl;
            else lSmoothLog += (tl - lSmoothLog) * gk;
            lHz = std::exp2(lSmoothLog);
        }
        else lHz = 0;
        lEarShow = -1;
        lPr.n = 0;
        const float lInterval = kIntervals[clampi((int)p(O_INTERVAL), 0, 7)];

        int nAct = 0; float maxEnv = 0; int showIdx = -1; uint64_t newest = 0;
        for (int vi = 0; vi < NV; ++vi)
        {
            auto& v = voices[(size_t)vi];
            if (!v.active) continue;
            ++nAct; maxEnv = std::max(maxEnv, v.env);
            // a listening voice shows on the play page only while it has a pitch and sounds
            const bool showable = vi < LISTEN || (lHz > 0 && (v.env > 0.001f || v.followT > 0.001f));
            if (showable && v.age >= newest && v.stage != Release) { newest = v.age; showIdx = vi; }

            const float w = v.wander.tick(0.25f, csr);
            const float wMul = std::pow(2.0f, d * bands[1] * w * 2.0f / 12.0f);
            if (vi == showIdx || showIdx < 0) wanderShow = wMul;

            Primaries pr;
            if (vi == TOUCH)
            {
                pr = touchPr;
                for (int i = 0; i < pr.n; ++i) pr.f[(size_t)i] *= wMul;
            }
            else if (vi >= LISTEN)
            {
                // the input's pitch x interval (x the harmony) is the EAR tone; the solver finds the primaries as for
                // a key (the keys' target; "fixed" asks for the qdt). key octave belongs to the keys, not to this.
                const int h = vi - LISTEN;
                float kh = lHz > 0 ? lHz * lInterval * kHarmony[h] * wMul : -1.0f;
                if (kh > 0) kh = clampf(kh, 20.0f, 4000.0f);
                v.keyHz = kh;
                const int kt = prm.keyTarget == kFixed ? kQDT : prm.keyTarget;
                pr = solvePrimaries(prm.s, kt, kh, kh > 0 ? (int)std::lround(ftom(kh)) : -1);
                if (kh <= 0) pr.valid = false;
                if (h == 0) { lEarShow = kh; lPr = pr; }
                if (vi == showIdx) keyShow = kh;
            }
            else
            {
                Settings s = prm.s;
                s.qdt *= wMul; s.c3 *= wMul;
                float kh = targetHz(v);
                if (kh > 0) kh *= wMul;
                pr = solvePrimaries(s, prm.keyTarget, kh, v.note >= 0 ? v.note + 12 * prm.keyOct : -1);
                if (vi == showIdx) keyShow = kh;
            }
            v.validTarget = pr.valid ? 1.0f : 0.0f;
            const float nyq = (float)sr * 0.45f;
            v.n = pr.n;
            const float base = 0.36f / std::sqrt((float)std::max(2, pr.n) * 0.5f) / std::sqrt((float)prm.cluster);
            for (int i = 0; i < pr.n; ++i)
            {
                float f = pr.f[(size_t)i];
                float a = base * prm.lvl[std::min(i, 2)];
                if (vi == TOUCH) a *= touchAmp[std::min(i, 2)];
                if (i == pr.n - 1) a *= 1.0f - d * bands[0] * 0.9f * ebb;
                else if (i == pr.n - 2 && pr.n >= 3) a *= 1.0f - d * bands[0] * 0.6f * (1.0f - ebb);
                if (!(f > 5.0f) || f > nyq) { a = 0; f = clampf(std::isfinite(f) ? f : 100.0f, 5.0f, nyq); }
                v.hzTarget[(size_t)i] = f;
                v.ampTarget[(size_t)i] = a;
                float pan = (i % 2 == 0 ? -1.0f : 1.0f) * prm.spread;
                if (pr.n == 3 && i == 2) pan = 0;
                v.pan[(size_t)i] = pan;
                for (int c = 0; c < prm.cluster; ++c)
                {
                    auto& j = v.jit[(size_t)i][(size_t)c];
                    j += ((driftJit.nextFloat() * 2 - 1) * 0.004f * driftAmt - j * 0.02f);
                }
                if (v.firstSolve) v.hz[(size_t)i] = f;
            }
            for (int i = pr.n; i < 12; ++i) v.ampTarget[(size_t)i] = 0;
            v.firstSolve = false;

            std::array<float, 12> fs {};
            for (int i = 0; i < pr.n; ++i) fs[(size_t)i] = pr.f[(size_t)i];
            std::sort(fs.begin(), fs.begin() + pr.n);
            const float q = pr.n >= 2 ? fs[1] - fs[0] : -1, c = pr.n >= 2 ? 2 * fs[0] - fs[1] : -1;
            const float c3 = pr.n >= 3 ? fs[0] + fs[1] - fs[2] : -1;
            const float q32 = pr.n >= 3 ? fs[2] - fs[1] : -1;
            const float tg[4] { q, c, c3, q32 };
            for (int g = 0; g < 4; ++g) v.guideHz[(size_t)g] = tg[g];
            v.probeHz = tg[clampi(prm.probeTarget, 0, 3)];

            if (prm.phantom > 0.0001f)
            {
                DP dps[maxPhantom];
                std::array<float, 12> amps {};
                for (int i = 0; i < pr.n; ++i) amps[(size_t)i] = v.ampTarget[(size_t)i] / std::max(1e-6f, base);
                const int m = predictCore(pr, amps.data(), dps, maxPhantom);
                for (int kk = 0; kk < maxPhantom; ++kk)
                {
                    if (kk < m) { v.phHz[(size_t)kk] = dps[kk].hz; v.phAmp[(size_t)kk] = 0.3f * dps[kk].salience / 0.5f; }
                    else v.phAmp[(size_t)kk] = 0;
                }
            }
            else for (auto& a : v.phAmp) a = 0;

            if (vi == showIdx)
            {
                showPr = pr;
                for (int i = 0; i < pr.n; ++i) showAmp[(size_t)i] = v.ampTarget[(size_t)i] / std::max(1e-6f, base);
                showValid = pr.valid;
                if (vi == TOUCH) keyShow = -1;
            }
        }
        voicesShow = nAct;
        envShow = showIdx < 0 ? 0 : maxEnv;
        if (showIdx < 0) showPr.n = 0;
        activityTarget = maxEnv;
        tremAmtNow = tremAmt;
        // ear-tone prediction for the screen, a few times per second
        if (++predictCount >= 40)
        {
            predictCount = 0;
            nDp = showPr.n >= 2 ? predictCore(showPr, showAmp.data(), dps, 16) : 0;
        }
    }

    void renderChunk(float* L, float* R, int n)
    {
        // overload guard: follow EngineApi::quality() slowly; cluster oscillators and phantom partials above
        // the budget fade out over ~15 ms and then stop costing anything
        {
            const float qt = clampf(EngineApi::quality(), 0.25f, 1.0f);
            qs += (qt - qs) * 0.03f;
            if (std::fabs(qt - qs) < 0.002f) qs = qt;
            const int clEff = qs >= 0.999f ? prm.cluster : std::max(1, (int)std::lround(prm.cluster * qs));
            const int phEff = qs >= 0.999f ? maxPhantom : std::max(3, (int)std::lround(maxPhantom * qs));
            for (int c = 0; c < maxCluster; ++c) { const float t = c < clEff ? 1.0f : 0.0f; cg[c] += clampf(t - cg[c], -0.06f, 0.06f); }
            for (int k = 0; k < maxPhantom; ++k) { const float t = k < phEff ? 1.0f : 0.0f; phg[k] += clampf(t - phg[k], -0.06f, 0.06f); }
        }
        const double isr = 1.0 / sr;
        const float att = 1.0f / std::max(1.0f, prm.attack * (float)sr);
        const float dec = 1.0f / std::max(1.0f, prm.decay * (float)sr);
        const float rel = 1.0f / std::max(1.0f, prm.release * (float)sr);
        const float glideK = prm.glide > 0.0005f ? 1.0f - std::exp(-1.0f / (prm.glide * (float)sr * 0.25f)) : 1.0f;
        const float ampK = 1.0f - std::exp(-1.0f / (0.004f * (float)sr));
        const float gateK = 1.0f - std::exp(-1.0f / (0.003f * (float)sr));
        static constexpr float clusterOff[maxCluster] { 0.0f, 1.0f, 3.0f, 5.0f };
        const float tremInc = prm.tremRate / (float)sr;
        const float folAtt = 1.0f - std::exp(-1.0f / (0.008f * (float)sr)), folRel = 1.0f - std::exp(-1.0f / (0.12f * (float)sr));

        for (int vi = 0; vi < NV; ++vi)
        {
            auto& v = voices[(size_t)vi];
            if (!v.active) continue;
            // a listening voice with nothing to follow costs nothing (it stays alive, silent)
            if (v.stage == Follow && v.env < 1e-5f && v.followT <= 0.0f) { v.env = 0; continue; }
            const float velGain = (1.0f - prm.velSens) + prm.velSens * v.vel; // (listening voices: vel 1)
            float gs = gateSm;
            for (int s = 0; s < n; ++s)
            {
                switch (v.stage)
                {
                    case Attack: v.env += att; if (v.env >= 1) { v.env = 1; v.stage = Decay; } break;
                    case Decay: v.env -= dec * (1.0f - prm.sustain + 0.001f); if (v.env <= prm.sustain) { v.env = prm.sustain; v.stage = Sustain; } break;
                    case Sustain: v.env = prm.sustain; break;
                    case Release: v.env -= rel; if (v.env <= 0) { v.env = 0; v.active = false; } break;
                    case Follow: v.env += (v.followT - v.env) * (v.followT > v.env ? folAtt : folRel); break;
                }
                if (!v.active) break;
                v.validGain += (v.validTarget - v.validGain) * ampK;
                gs += (gateTarget - gs) * gateK;
                const float e = v.env * velGain * v.validGain;
                float l = 0, r = 0;
                for (int i = 0; i < v.n; ++i)
                {
                    v.hz[(size_t)i] += (v.hzTarget[(size_t)i] - v.hz[(size_t)i]) * glideK;
                    v.amp[(size_t)i] += (v.ampTarget[(size_t)i] - v.amp[(size_t)i]) * ampK;
                    float am = 1;
                    if (tremAmtNow > 0.0005f)
                    {
                        auto& tp = v.tremPh[(size_t)i];
                        const float ph = prm.tremAsync ? tp : globalTrem;
                        am = 1.0f - tremAmtNow * (0.5f - 0.5f * SineTable::get().at(ph));
                        if (prm.tremAsync) { tp += tremInc * v.tremRateMul[(size_t)i]; tp -= std::floor(tp); }
                    }
                    const float a = v.amp[(size_t)i] * am * e * gs;
                    if (a < 1e-7f) continue;
                    float sum = 0;
                    for (int c = 0; c < prm.cluster; ++c)
                    {
                        if (cg[c] <= 0.0f) continue;
                        const float f = (v.hz[(size_t)i] + clusterOff[c] * prm.clusterHz * 0.5f) * (1.0f + v.jit[(size_t)i][(size_t)c]);
                        sum += v.osc[(size_t)i][(size_t)c].tick(f * isr) * cg[c];
                    }
                    const float pan = v.pan[(size_t)i];
                    l += sum * a * std::sqrt(0.5f * (1.0f - pan));
                    r += sum * a * std::sqrt(0.5f * (1.0f + pan));
                }
                float mid = 0;
                if (prm.guide > 0.0001f)
                {
                    const int g0 = prm.guideTarget == 3 ? 0 : prm.guideTarget, g1 = prm.guideTarget == 3 ? 2 : prm.guideTarget;
                    for (int g = g0; g <= g1; ++g)
                        if (v.guideHz[(size_t)g] > 15.0f) mid += v.guide[(size_t)g].tick(v.guideHz[(size_t)g] * isr) * prm.guide * 0.25f * e;
                }
                if (prm.pulse && prm.probe > 0.0001f && v.probeHz > 15.0f)
                    mid += v.probe.tick(v.probeHz * isr) * prm.probe * 0.25f * e * (1.0f - gs);
                if (prm.phantom > 0.0001f)
                    for (int kk = 0; kk < maxPhantom; ++kk)
                    {
                        auto& as = v.phAmpSm[(size_t)kk];
                        as += (v.phAmp[(size_t)kk] - as) * ampK;
                        if (as > 0.0001f && phg[kk] > 0.0f) mid += v.ph[(size_t)kk].tick(v.phHz[(size_t)kk] * isr) * as * phg[kk] * prm.phantom * 0.25f * e;
                    }
                L[s] += l + mid * 0.7071f;
                R[s] += r + mid * 0.7071f;
            }
        }
        for (int s = 0; s < n; ++s) gateSm += (gateTarget - gateSm) * gateK;
        globalTrem += tremInc * n; globalTrem -= std::floor(globalTrem);
    }

    // returns the sum of the block (a NaN check for the caller)
    float effects(float* L, float* R, int n, const float* inL, const float* inR)
    {
        if (prm.mask > 0.0001f)
        {
            const float lo = clampf(prm.maskLo, 20.0f, (float)sr * 0.45f);
            const float hi = clampf(prm.maskHi, lo * 1.05f, (float)sr * 0.45f);
            if (std::fabs(lo - lastLo) > 0.5f || std::fabs(hi - lastHi) > 0.5f)
            {
                for (int c = 0; c < 2; ++c) { maskHp[c].set(lo, 0.707f); maskLp[c].set(hi, 0.707f); }
                lastLo = lo; lastHi = hi;
            }
            const float k = 1.0f - std::exp(-1.0f / (0.02f * (float)sr));
            for (int s = 0; s < n; ++s)
            {
                activity += (activityTarget - activity) * k;
                const float g = prm.mask * activity * 0.25f;
                L[s] += maskLp[0].lp(maskHp[0].hp(noise.nextFloat() * 2 - 1)) * g;
                R[s] += maskLp[1].lp(maskHp[1].hp(noise.nextFloat() * 2 - 1)) * g;
            }
        }
        if (prm.blurMix > 0.0001f)
        {
            const int len = (int)delay[0].size();
            const int dl = clampi((int)(prm.blurMs * 0.001 * sr), 1, len - 2);
            float* dL = delay[0].data();
            float* dR = delay[1].data();
            for (int s = 0; s < n; ++s)
            {
                int rp = dpos - dl; if (rp < 0) rp += len;
                const float yl = dL[rp], yr = dR[rp];
                dL[dpos] = L[s] + yr * prm.blurFb;
                dR[dpos] = R[s] + yl * prm.blurFb;
                L[s] += yl * prm.blurMix; R[s] += yr * prm.blurMix;
                if (++dpos >= len) dpos = 0;
            }
        }
        if (prm.cavern > 0.0001f)
        {
            reverb.roomSize = clampf(prm.cavernSize, 0, 1);
            reverb.damping = 0.25f;
            reverb.wet = prm.cavern * 0.6f;
            reverb.process(L, R, n);
        }
        const float relK = 1.0f - std::exp(-1.0f / (0.25f * (float)sr));
        // the routed input, dry: all of it while not listening (routing through Oneirophone changes nothing),
        // the "input through" share while listening (0 = only the ear tones it drives are heard)
        float thru = listenMode > 0 ? clampf(p(O_THROUGH), 0.0f, 1.0f) : 1.0f;
        if (thru > 0.0001f)
        {
            // nothing routed in (zeros): skip it (a NaN is not 0, so a poisoned input still goes through dry())
            bool any = false;
            for (int s = 0; s < n && !any; ++s) any = inL[s] != 0.0f || inR[s] != 0.0f;
            if (!any) thru = 0;
        }
        auto dry = [](float v) { return std::isfinite(v) ? clampf(v, -8.0f, 8.0f) : 0.0f; };
        float chk = 0;
        for (int s = 0; s < n; ++s)
        {
            float l = L[s] * prm.level, r = R[s] * prm.level;
            if (thru > 0.0f) { l += dry(inL[s]) * thru; r += dry(inR[s]) * thru; }
            const float pk = std::max(std::fabs(l), std::fabs(r));
            const float need = pk * limGain > 0.97f ? 0.97f / pk : 1.0f;
            if (need < limGain) limGain = need; else limGain += (1.0f - limGain) * relK;
            L[s] = l * limGain; R[s] = r * limGain;
            chk += L[s] + R[s];
        }
        return chk;
    }

    // state for the screen: 0 n primaries, 1..12 f, 13..24 amps, 30 nDP, 31..46 dp hz, 47..62 dp salience,
    // 63..78 dp class, 79..94 dp kind, 100 stage, 101 dream phase, 102..105 bands, 106 voices, 107 valid,
    // 108 key hz, 109 wander, 110 gate, 111 env, 112 touch fingers, 113 threshold,
    // listening: 120 listen mode, 121 tracked input pitch (hz, 0 none), 122 confidence of the last analysis 0..1,
    // 123 state (0 nothing, 1 following, 2 holding, 3 fading), 124 ear tone asked (hz, -1 none), 125 input level 0..1,
    // 126 last raw pitch estimate (hz, trusted or not), 127 listening voice envelope, 128 analyses so far,
    // 129 NaN recoveries, 130 listening primaries n, 131..142 their hz, 143 valid
    void publish()
    {
        auto fin = [](float v) { return std::isfinite(v) ? v : 0.0f; };
        setState(120, (float)listenMode);
        setState(121, fin(lTracked));
        setState(122, fin(lConf));
        setState(123, (float)lState);
        setState(124, fin(lEarShow));
        setState(125, fin(lLevel));
        setState(126, fin(lRawHz));
        setState(127, fin(voices[LISTEN].active ? voices[LISTEN].env : 0.0f));
        setState(128, (float)tracker.seq);
        setState(129, (float)nanResets);
        setState(130, (float)lPr.n);
        for (int i = 0; i < 12; ++i) setState(131 + i, i < lPr.n ? fin(lPr.f[(size_t)i]) : 0.0f);
        setState(143, lPr.n > 0 && lPr.valid ? 1.0f : 0.0f);
        setState(0, (float)showPr.n);
        for (int i = 0; i < 12; ++i)
        {
            setState(1 + i, i < showPr.n ? showPr.f[(size_t)i] : 0.0f);
            setState(13 + i, i < showPr.n ? showAmp[(size_t)i] : 0.0f);
        }
        setState(30, (float)nDp);
        for (int i = 0; i < 16; ++i)
        {
            const bool ok = i < nDp;
            setState(31 + i, ok ? dps[i].hz : 0.0f);
            setState(47 + i, ok ? dps[i].salience : 0.0f);
            setState(63 + i, ok ? (float)dps[i].cls : 0.0f);
            setState(79 + i, ok ? (float)dps[i].kind : 0.0f);
        }
        setState(100, (float)stage);
        setState(101, (float)dreamPhase);
        for (int b = 0; b < 4; ++b) setState(102 + b, bands[(size_t)b]);
        setState(106, (float)voicesShow);
        setState(107, showValid ? 1.0f : 0.0f);
        setState(108, keyShow);
        setState(109, wanderShow);
        setState(110, gateSm);
        setState(111, envShow);
        setState(112, (float)touchN);
        setState(113, salienceThreshold);
    }

    double sr = 44100;
    Params prm;
    std::array<Voice, NV> voices {};
    int stack[16] = {}, nstack = 0;
    uint64_t ageCounter = 0;
    int ctlCount = 0;
    double dreamPhase = 0, ebbPhase = 0, pulsePhase = 0;
    std::array<float, 4> bands { 0.1f, 0.2f, 0.85f, 0.7f };
    float qs = 1.0f, cg[maxCluster] = { 1, 1, 1, 1 }, phg[maxPhantom] = { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 };
    float gateTarget = 1, gateSm = 1, globalTrem = 0, tremAmtNow = 0;
    float activity = 0, activityTarget = 0, limGain = 1;
    JRand noise, driftJit;
    Svf maskHp[2], maskLp[2];
    float lastLo = -1, lastHi = -1;
    std::vector<float> delay[2];
    int dpos = 0;
    Freeverb reverb;
    // touch
    bool fingerDown[10] = {};
    float fx[10] = {}, fy[10] = {};
    Primaries touchPr;
    float touchAmp[3] = { 1, 1, 1 };
    int touchN = 0;
    // display
    Primaries showPr;
    std::array<float, 12> showAmp {};
    bool showValid = true;
    float keyShow = -1, wanderShow = 1, envShow = 0;
    int voicesShow = 0, stage = 0, predictCount = 0, nDp = 0;
    DP dps[16];
    // listening
    PitchTracker tracker;
    int listenMode = 0, lNc = 0, lState = 0;
    float lCand[3] = {};
    float lTracked = 0, lSmoothLog = 0, lHz = 0, lRawHz = 0, lConf = 0, lLevel = 0, inMs = 0;
    float lHeldAmp = 0, lAmpT = 0, lEarShow = -1;
    bool lFollowing = false;
    Primaries lPr;
    unsigned nanResets = 0;
    int heavyAge = 1000; // blocks since the delay lines were last cleared by recoverFromNaN()
};

Module* makeOneiro() { return new OneiroModule(); }
}
