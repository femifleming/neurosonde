// Spreekbuis for the tablet (sp4): port of the user's plug-in (~/spreek). Layers:
//   spraak  - the speech computer (Klatt formant voice; text -> Dutch / English; sources dict, alpha, keyb, markov,
//             lettr, list, les; triggers auto/trig/gate/ph.trg/ph.gate; engines classic / vocoder / vosinger; tunings)
//   klinker - formant filter steered by the vowel chart (touch zone 0); sources saw, noise, the Tap, loop, wolk, spraak
//   g       - the Dutch g / ch (touch zone 1: x hard Holland /x/ .. soft Flanders /ɣ/, y pitch)
//   loop    - the lesson as call and response (on the engine clock), whispered English in the answer bars
//   wolk    - granular cloud of the lesson's words
//   fx, mod - bitcrush, width, ping-pong echo, reverb; 4 LFOs, 4 matrix slots, 3 macros
// The words are spoken by the built-in voice (no recordings needed); a rendered bank can be pushed (push-spreek.sh).
// Processor logic follows ~/spreek/Source/Processor.cpp processBlock; MIDI/host parts are replaced by Tafel events
// and the engine clock, the Orca UDP bridge by Seaflake Grid notes.
#include "Module.h"
#include "Dsp.h"
#include "spreek/Planner.h"
#include "spreek/Voice.h"
#include "spreek/Vocoder.h"
#include "spreek/SbDsp.h"
#include "spreek/Bank.h"
#include "spreek/Phonemes.h"
#include <cstdlib>
#include <cstring>
#include <memory>

namespace tf
{
namespace
{
enum P
{
    MASTER = 0, SPACE, KEYS, VOICE,
    LOOP_ON, LOOP_LEVEL, LOOP_UNIT, LOOP_SET, LOOP_BARS, LOOP_GAP, LOOP_ORDER, LOOP_WHISPER, LOOP_PITCH,
    CLOUD_ON, CLOUD_LEVEL, CLOUD_DENSITY, CLOUD_SIZE, CLOUD_SCATTER, CLOUD_POS, CLOUD_PITCH, CLOUD_SPREAD, CLOUD_REVERSE, CLOUD_WHISPER, WHISPER_LEVEL,
    VOWEL_ON, VOWEL_LEVEL, VOWEL_X, VOWEL_Y, VOWEL_GLIDE, VOWEL_RATE, VOWEL_SRC, VOWEL_NOISE, VOWEL_Q, VOWEL_SHIFT, VOWEL_ATTACK, VOWEL_RELEASE,
    G_ON, G_LEVEL, G_SOFT, G_RASP, G_VOICE, G_HARM, G_RELEASE,
    SPRAAK_ON, PITCH, FORMANT, INTON, BRIGHT, SPEED, EMOTION, M1, M2, M3, CV1, CV2, CV3, CV4,
    TRIG, RETRIG, RATE, SOURCE, LIST, ORDER, START, LANG, ENGINE, POLY, CHORD, FINE, MICRO, GLIDE, ROOT, BANDS, CARRIER,
    BITS, DOWN, WIDTH, DLYTIME, DLYFB, DLYMIX, REVSIZE, REVMIX, LEVEL,
    LFO1RATE, LFO1SHAPE, LFO2RATE, LFO2SHAPE, LFO3RATE, LFO3SHAPE, LFO4RATE, LFO4SHAPE,
    CV1SRC, CV1DST, CV1AMT, CV2SRC, CV2DST, CV2AMT, CV3SRC, CV3DST, CV3AMT, CV4SRC, CV4DST, CV4AMT,
    M1DST, M2DST, M3DST,
    LOOP_ECHO, LOOP_TRIG, VOCMOD, FX_SRC,
    P_COUNT
};

const ParamSpec kSpecs[P_COUNT] = {
    { "master", 0, 1.5f, 0.8f, LIN, "", "master" },
    { "space", 0, 1, 0.25f, LIN, "%", "ruimte" },
    { "keys", 0, 5, 5, INT, "", "keys play" },
    { "voice", 0, 1, 0, INT, "", "stem" },
    { "loop_on", 0, 1, 0, BOOL, "", "loop" },
    { "loop_level", 0, 1.5f, 0.9f, LIN, "", "loop level" },
    { "loop_unit", 1, 36, 1, INT, "", "les" },
    { "loop_set", 0, 3, 0, INT, "", "loop plays" },
    { "loop_bars", 0, 2, 0, INT, "", "call bars" },
    { "loop_gap", 0, 3, 1, INT, "", "answer bars" },
    { "loop_order", 0, 1, 0, INT, "", "order" },
    { "loop_whisper", 0, 1, 1, BOOL, "", "whisper english" },
    { "loop_pitch", -12, 12, 0, LIN, "st", "loop pitch" },
    { "cloud_on", 0, 1, 0, BOOL, "", "wolk" },
    { "cloud_level", 0, 1.5f, 0.7f, LIN, "", "wolk level" },
    { "cloud_density", 0, 80, 8, LIN, "/s", "density" },
    { "cloud_size", 15, 900, 180, EXP, "ms", "grain" },
    { "cloud_scatter", 0, 1, 0.6f, LIN, "%", "scatter" },
    { "cloud_pos", 0, 1, 0.3f, LIN, "%", "position" },
    { "cloud_pitch", -24, 24, 0, LIN, "st", "wolk pitch" },
    { "cloud_spread", 0, 1, 0.7f, LIN, "%", "spread" },
    { "cloud_reverse", 0, 1, 0.1f, LIN, "%", "reverse" },
    { "cloud_whisper", 0, 1, 0.15f, LIN, "%", "english grains" },
    { "whisper_level", 0, 1.5f, 0.6f, LIN, "", "whisper level" },
    { "vowel_on", 0, 1, 0, BOOL, "", "klinker" },
    { "vowel_level", 0, 1.5f, 0.6f, LIN, "", "klinker level" },
    { "vowel_x", 0, 1, 0.35f, LIN, "", "front-back" },
    { "vowel_y", 0, 1, 1.0f, LIN, "", "close-open" },
    { "vowel_glide", 0, 3, 0, INT, "", "glide" },
    { "vowel_rate", 0.02f, 8, 0.3f, EXP, "hz", "glide rate" },
    { "vowel_src", 0, 8, 0, INT, "", "source" },
    { "vowel_noise", 0, 1, 0.15f, LIN, "%", "breath" },
    { "vowel_q", 0.3f, 3, 1, LIN, "", "resonance" },
    { "vowel_shift", -12, 12, 0, LIN, "st", "formant shift" },
    { "vowel_attack", 0.001f, 2, 0.02f, EXP, "s", "attack" },
    { "vowel_release", 0.01f, 4, 0.4f, EXP, "s", "release" },
    { "g_on", 0, 1, 0, BOOL, "", "g" },
    { "g_level", 0, 1.5f, 0.6f, LIN, "", "g level" },
    { "g_soft", 0, 1, 0, LIN, "%", "holland-flanders" },
    { "g_rasp", 0, 1, 0.5f, LIN, "%", "rasp" },
    { "g_voice", 0, 1, 0.5f, LIN, "%", "voicing" },
    { "g_harm", 1, 24, 8, EXP, "x", "resonance x" },
    { "g_release", 0.01f, 2, 0.15f, EXP, "s", "g release" },
    { "spraak_on", 0, 1, 1, BOOL, "", "spraak" },
    { "pitch", -24, 24, 0, LIN, "st", "pitch" },
    { "formant", 0, 1, 0.5f, LIN, "%", "formant" },
    { "inton", 0, 1, 0.5f, LIN, "%", "intonation" },
    { "bright", 0, 1, 0.5f, LIN, "%", "brightness" },
    { "speed", 0, 1, 0.5f, LIN, "%", "speed" },
    { "emotion", 0, 1, 0.5f, LIN, "%", "emotion" },
    { "m1", 0, 1, 0, LIN, "%", "m1" },
    { "m2", 0, 1, 0, LIN, "%", "m2" },
    { "m3", 0, 1, 0, LIN, "%", "m3" },
    { "cv1", 0, 1, 0, LIN, "%", "cv1" },
    { "cv2", 0, 1, 0, LIN, "%", "cv2" },
    { "cv3", 0, 1, 0, LIN, "%", "cv3" },
    { "cv4", 0, 1, 0, LIN, "%", "cv4" },
    { "trig", 0, 4, 1, INT, "", "trigger" },
    { "retrig", 0, 1, 1, BOOL, "", "retrigger" },
    { "rate", 0, 7, 5, INT, "", "auto rate" },
    { "source", 0, 6, 0, INT, "", "source" },
    { "list", 1, 99, 1, INT, "", "list" },
    { "order", 0, 1, 0, INT, "", "order" },
    { "start", 0, 1, 0, LIN, "%", "start point" },
    { "lang", 0, 1, 1, INT, "", "language" },
    { "engine", 0, 2, 0, INT, "", "engine" },
    { "poly", 1, 4, 1, INT, "", "poly" },
    { "chord", 1, 10, 1, INT, "", "chord" },
    { "fine", 0, 50, 8, LIN, "ct", "detune" },
    { "micro", 0, 4, 0, INT, "", "tuning" },
    { "glide", 0, 1, 0.1f, LIN, "%", "glide" },
    { "root", 24, 84, 48, INT, "", "root note" },
    { "bands", 8, 20, 16, INT, "", "vocoder bands" },
    { "carrier", 0, 2, 0, INT, "", "carrier" },
    { "bits", 4, 16, 16, INT, "", "bits" },
    { "down", 1, 16, 1, INT, "x", "downsample" },
    { "width", 0, 1, 0.3f, LIN, "%", "width" },
    { "dlytime", 0, 5, 2, INT, "", "echo time" },
    { "dlyfb", 0, 0.9f, 0.35f, LIN, "%", "echo feedback" },
    { "dlymix", 0, 1, 0, LIN, "%", "echo" },
    { "revsize", 0, 1, 0.5f, LIN, "%", "reverb size" },
    { "revmix", 0, 1, 0.15f, LIN, "%", "reverb" },
    { "level", 0, 1, 0.8f, LIN, "%", "spraak level" },
    { "lfo1rate", 0.01f, 20, 0.5f, EXP, "hz", "lfo1 rate" }, { "lfo1shape", 0, 4, 0, INT, "", "lfo1 shape" },
    { "lfo2rate", 0.01f, 20, 0.13f, EXP, "hz", "lfo2 rate" }, { "lfo2shape", 0, 4, 0, INT, "", "lfo2 shape" },
    { "lfo3rate", 0.01f, 20, 2, EXP, "hz", "lfo3 rate" }, { "lfo3shape", 0, 4, 0, INT, "", "lfo3 shape" },
    { "lfo4rate", 0.01f, 20, 6, EXP, "hz", "lfo4 rate" }, { "lfo4shape", 0, 4, 4, INT, "", "lfo4 shape" },
    { "cv1src", 0, 12, 0, INT, "", "slot1 source" }, { "cv1dst", 0, 20, 0, INT, "", "slot1 dest" }, { "cv1amt", -1, 1, 0.5f, LIN, "", "slot1 amount" },
    { "cv2src", 0, 12, 0, INT, "", "slot2 source" }, { "cv2dst", 0, 20, 0, INT, "", "slot2 dest" }, { "cv2amt", -1, 1, 0.5f, LIN, "", "slot2 amount" },
    { "cv3src", 0, 12, 0, INT, "", "slot3 source" }, { "cv3dst", 0, 20, 0, INT, "", "slot3 dest" }, { "cv3amt", -1, 1, 0.5f, LIN, "", "slot3 amount" },
    { "cv4src", 0, 12, 0, INT, "", "slot4 source" }, { "cv4dst", 0, 20, 0, INT, "", "slot4 dest" }, { "cv4amt", -1, 1, 0.5f, LIN, "", "slot4 amount" },
    { "m1dst", 0, 20, 7, INT, "", "m1 dest" }, { "m2dst", 0, 20, 8, INT, "", "m2 dest" }, { "m3dst", 0, 20, 11, INT, "", "m3 dest" },
    { "loop_echo", 0, 1, 0, BOOL, "", "spraak answers loop" },
    { "loop_trig", 0, 2, 0, INT, "", "loop words trigger" },
    { "vocmod", 0, 3, 0, INT, "", "vocoder hears" },
    { "fx_src", 0, 1, 0, INT, "", "fx on" },
};

// prm:: enums of the original
enum CvSrc { sKnob, sLfo1, sLfo2, sLfo3, sLfo4, sVel, sModWheel, sRand, sWord, sBank, sSpraak, sVowelX, sVowelY, sCount };
enum Dest { dNone, dPitch, dFormant, dInton, dBright, dSpeed, dEmotion, dStart, dFine, dCrush, dDelay, dReverb, dWidth,
            dVowelX, dVowelY, dCloudDens, dCloudPos, dCloudPitch, dLoopPitch, dGSoft, dWhisper, dCount };
enum Keys { kWords, kVowel, kG, kWordsVowel, kEverything, kSpraak };

const int kChords[10][4] = { { 0, 0, 0, 0 }, { 0, 12, 0, 12 }, { 0, 7, 12, 19 }, { 0, 4, 7, 12 }, { 0, 3, 7, 12 },
                             { 0, 5, 7, 12 }, { 0, 4, 7, 11 }, { 0, 3, 7, 10 }, { 0, 3, 6, 9 }, { 0, 1, 2, 3 } };
const float kJust[12] = { 0, 11.73f, 3.91f, 15.64f, -13.69f, -1.96f, -9.78f, 1.96f, 13.69f, -15.64f, 17.6f, -11.73f };
const float kPyth[12] = { 0, -9.78f, 3.91f, -5.87f, 7.82f, -1.96f, -11.73f, 1.96f, -7.82f, 5.87f, -3.91f, 9.78f };
const float kMean[12] = { 0, -24.f, -6.8f, 10.3f, -13.7f, 3.4f, -20.5f, -3.4f, -27.4f, -10.3f, 6.8f, -17.1f };
inline float hz(float m) { return 440.f * std::pow(2.f, (m - 69.f) / 12.f); }

enum Cmd { C_TRIGGER = 1, C_KEYB = 2, C_LISTS = 3, C_G_GATE = 4, C_WORD = 5, C_STOP = 6, C_VOWEL_AT = 7 };

// juce::Reverb stand-in (Freeverb): wet/dry/room/damping on a stereo pair
struct JReverb
{
    static constexpr int NC = 8, NA = 4;
    std::vector<float> comb[2][NC], ap[2][NA];
    int ci[2][NC] = {}, ai[2][NA] = {};
    float cst[2][NC] = {};
    float roomSize = 0.5f, damping = 0.5f, wet = 0.33f, dry = 1.0f;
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
                    const float y = b[(size_t)ci[s][i]];
                    cst[s][i] = y * (1 - d) + cst[s][i] * d;
                    b[(size_t)ci[s][i]] = in + cst[s][i] * fb;
                    if (++ci[s][i] >= (int)b.size()) ci[s][i] = 0;
                    acc += y;
                }
                for (int i = 0; i < NA; ++i)
                {
                    auto& b = ap[s][i];
                    const float bo = b[(size_t)ai[s][i]];
                    b[(size_t)ai[s][i]] = acc + bo * 0.5f;
                    acc = bo - acc;
                    if (++ai[s][i] >= (int)b.size()) ai[s][i] = 0;
                }
                out[s] = acc;
            }
            L[k] = L[k] * dry + out[0] * wet * 3.0f;
            R[k] = R[k] * dry + out[1] * wet * 3.0f;
        }
    }
};

// the room on the tablet: a 4-line FDN like the core MiniVerb (same lengths, Householder mix, damping) but with
// integer taps set once per block and no modulation - about a quarter of its cost
struct LiteRoom
{
    static constexpr int kLen = 8192, kMask = kLen - 1;
    std::vector<float> buf[4];
    int w = 0, len[4] = { 1557, 1617, 1491, 1422 };
    float lp[4] = {}, g = 0.8f, a = 0.5f;
    void init() { for (auto& b : buf) b.assign(kLen, 0.0f); }
    void set(float size, float damp)   // per block
    {
        static const float base[4] = { 1557.0f, 1617.0f, 1491.0f, 1422.0f };
        const float scale = 0.6f + size * 1.6f;
        for (int i = 0; i < 4; ++i) len[i] = clampi((int)(base[i] * scale), 64, kLen - 2);
        g = 0.55f + 0.44f * size;
        a = 1.0f - (0.15f + 0.8f * damp) * 0.9f;
    }
    inline void process(float inL, float inR, float& outL, float& outR)
    {
        float o[4];
        for (int i = 0; i < 4; ++i) o[i] = buf[i][(size_t)((w - len[i]) & kMask)];
        const float s = (o[0] + o[1] + o[2] + o[3]) * 0.5f;
        const float in[4] = { inL, inR, inL, inR };
        for (int i = 0; i < 4; ++i)
        {
            const float v = (o[i] - s) * g;
            lp[i] += (v - lp[i]) * a;
            buf[i][(size_t)w] = lp[i] + in[i] * 0.35f;
        }
        w = (w + 1) & kMask;
        outL = (o[0] + o[2]) * 0.5f;
        outR = (o[1] + o[3]) * 0.5f;
    }
};

std::string dataRoot()
{
    const char* e = std::getenv("SPREEK_ROOT");
    return e ? std::string(e) : std::string("/sdcard/Tafel/Spreekbuis");
}
}

class SpreekModule : public Module
{
public:
    int id() const override { return M_SPREEK; }
    const char* name() const override { return "spreekbuis"; }
    const ParamSpec* specs(int& n) const override { n = P_COUNT; return kSpecs; }
    bool takesInput() const override { return true; }

    ~SpreekModule() override { shutdown(); }

    // stop the planner and bank threads (they use the speech code's global tables, which exit() destroys)
    void shutdown()
    {
        maker.reset();
        plan.reset();
    }
    static SpreekModule*& live() { static SpreekModule* m = nullptr; return m; }

    void prepare() override
    {
        // registered after the speech code's globals were built, so it runs before they are destroyed
        live() = this;
        std::atexit([] { if (SpreekModule* m = live()) m->shutdown(); });
        const std::string root = dataRoot();
        sm::setDataDir(root + "/data");
        plan = std::make_unique<sm::Planner>(root);
        plan->start();
        maker = std::make_unique<sb::BankMaker>();
        maker->want(1, false);
        maker->start(root, plan.get());
        // one-time tables built here, never lazily on the audio thread
        sb::vowelChart(); sb::glides(); sm::numPhons(); sm::findPhon("a"); sm::silIndex();
        whisper.prepare((float)sr);
        vowel.prepare((float)sr);
        gv.prepare((float)sr);
        room.init();
        for (auto& v : voices) v.prepare(sr);
        vocoder.prepare((float)sr);
        carrierOsc.prepare((float)sr);
        dlyL.assign((size_t)(sr * 4.0) + 1, 0.f);
        dlyR.assign((size_t)(sr * 4.0) + 1, 0.f);
        widthBuf.assign(4096, 0.f);
        for (auto* v : { &wordsL, &wordsR, &cloudL, &cloudR, &whisL, &whisR, &spk, &fxL, &fxR, &bankMod, &speech }) v->assign(kMaxBlock, 0.0f);
        for (int k = 0; k < 4; ++k) baseSemis[k] = 48;
        updateTuning();
    }

    void reset() override
    {
        for (auto& v : voices) v.stop();
        loopVoice.active = loopWhisper.active = false;
        for (auto& s : shots) s.active = false;
        for (auto& g : grains) g.active = false;
        nHeld = 0; gate = false; padHeld = false; vowel.gate = 0; gv.gate = 0; nVowelNotes = nGNotes = 0;
    }

    // ------------------------------------------------------------------ tuning
    void updateTuning()
    {
        const int m = (int)p(MICRO);
        lastMicro = m;
        for (int n = 0; n < 128; ++n)
        {
            float c = 0;
            switch (m)
            {
                case 1: c = kJust[n % 12]; break;
                case 2: c = kPyth[n % 12]; break;
                case 3: c = kMean[n % 12]; break;
                case 4: c = ((60.f + (n - 60) * 0.5f) - (float)n) * 100.f; break;
                default: break;
            }
            centsTable[n] = c;
        }
    }

    // ------------------------------------------------------------------ the bank's layers
    int pickLessonItem(const sb::Bank& b, int set)
    {
        const auto& Ls = b.lesson[clampi(set, 0, 3)];
        const auto& list = Ls.empty() ? b.lesson[3] : Ls;
        if (list.empty()) return b.pool.empty() ? -1 : b.pool[(size_t)(rng.next() * b.pool.size()) % b.pool.size()];
        if (p(LOOP_ORDER) > 0.5f) lessonPos = (int)(rng.next() * list.size());
        else lessonPos = (lessonPos + 1) % (int)list.size();
        return list[(size_t)lessonPos % list.size()];
    }

    void triggerWord(const sb::Bank& b, int item, float semis, float gain)
    {
        if (item < 0 || item >= (int)b.items.size()) return;
        auto& s = shots[(size_t)nextShot];
        nextShot = (nextShot + 1) % (int)(sizeof(shots) / sizeof(shots[0]));
        s.start(&b.items[(size_t)item].nlS, item, sb::kBankRate / sr * std::pow(2.0, semis / 12.0), gain, rng.bi() * 0.3f);
        shownItem = item; shownWord = -1;
        wordEnv = 1.0f;
    }

    struct Held { int tag, note; };
    Held tagNote[32];
    int nTag = 0;
    void rememberTag(int tag, int note)
    {
        for (int i = 0; i < nTag; ++i) if (tagNote[i].tag == tag) { tagNote[i].note = note; return; }
        if (nTag < 32) tagNote[nTag++] = { tag, note };
    }
    int forgetTag(int tag)
    {
        for (int i = 0; i < nTag; ++i)
            if (tagNote[i].tag == tag) { const int n = tagNote[i].note; tagNote[i] = tagNote[--nTag]; return n; }
        return -1;
    }

    void bankNoteOn(const sb::Bank* b, int note, float vel)
    {
        const int km = (int)p(KEYS);
        const bool words = km == kWords || km == kWordsVowel || km == kEverything, vow = km == kVowel || km == kWordsVowel || km == kEverything,
                   g = km == kG || km == kEverything;
        if (words && b && !b->pool.empty())
        {
            const int n = (int)b->pool.size();
            const int idx = b->pool[(size_t)(((note - 24) % n + n) % n)];
            noteItem[note & 127] = idx;
            heldItems[idx & 1023] = 1;
            triggerWord(*b, idx, p(CLOUD_PITCH), 0.4f + 0.6f * vel);
        }
        if (vow) { if (nVowelNotes < 16) vowelNotes[nVowelNotes++] = note; vowel.freq = lastVowelFreq = hz((float)note); vowel.gate = vel; }
        if (g) { if (nGNotes < 16) gNotes[nGNotes++] = note; gv.freq = hz((float)note); gv.gate = 0.4f + 0.6f * vel; }
    }

    void bankNoteOff(int note)
    {
        if (noteItem[note & 127] >= 0)
        {
            const int it = noteItem[note & 127];
            noteItem[note & 127] = -1;
            bool still = false;
            for (int n = 0; n < 128; ++n) still |= noteItem[n] == it;
            if (!still) heldItems[it & 1023] = 0;
        }
        auto drop = [](int* a, int& n, int v) { int k = 0; for (int i = 0; i < n; ++i) if (a[i] != v) a[k++] = a[i]; n = k; };
        drop(vowelNotes, nVowelNotes, note);
        if (nVowelNotes == 0) vowel.gate = padHeld ? 0.8f : 0.0f; else vowel.freq = hz((float)vowelNotes[nVowelNotes - 1]);
        drop(gNotes, nGNotes, note);
        if (nGNotes == 0) gv.gate = gTouch ? 0.9f : 0.0f; else gv.freq = hz((float)gNotes[nGNotes - 1]);
    }

    // ------------------------------------------------------------------ the speech computer
    void startNext(float velocity)
    {
        if (plan->urgentWaiting() || !(plan->popUrgent(scratch) || plan->pop(scratch))) { pendingTrig = (int)(sr * 3.0); pendingVel = velocity; return; }
        pendingTrig = 0;
        startNextFromScratch(velocity);
    }

    void startNextFromScratch(float velocity)
    {
        if (plan->urgentPending()) plan->popUrgent(scratch);
        const int engine = (int)p(ENGINE);
        const int nv = engine == 0 ? std::min(polyNow, (int)p(POLY)) : 1;
        const float startP = clampf(p(START) + startOff, 0.f, 1.f);
        for (int k = 0; k < 4; ++k)
        {
            if (k < nv) voices[k].start(scratch, startP);
            else voices[k].stop();
        }
        lastVel = velocity;
        for (auto& r : randCv) r = rng.next();
        ++trigCounter;
    }

    void handleTrigger(bool on, float velocity)
    {
        const int mode = (int)p(TRIG);
        const bool retrig = p(RETRIG) > 0.5f;
        const bool running = !voices[0].finished();
        if (on)
        {
            switch (mode)
            {
                case 0: break;
                case 1: if (retrig || !running) startNext(velocity); break;
                case 2: gate = true; startNext(velocity); break;
                case 3: case 4:
                    gate = true;
                    if (running) { for (auto& v : voices) v.advance(); ++trigCounter; }
                    else startNext(velocity);
                    for (auto& v : voices) v.setGate(true);
                    break;
            }
        }
        else if (nHeld == 0)
        {
            gate = false;
            if (mode == 2) for (auto& v : voices) v.stop();
            if (mode == 4) for (auto& v : voices) v.setGate(false);
        }
    }

    struct Ev { int pos; int type; int note; float vel; }; // 0 on, 1 off, 2 trigger, 3 echo, 4 loop word
    Ev evs[320];
    int nev = 0;

    void onEvent(const Event& e) override
    {
        const sb::Bank* b = bank;
        switch (e.type)
        {
            case EV_NOTE_ON:
            {
                const int note = clampi((int)std::lround(e.x), 0, 127);
                rememberTag(e.a, note);
                bankNoteOn(b, note, clampf(e.y, 0.05f, 1));
                const int km = (int)p(KEYS);
                if ((km == kEverything || km == kSpraak) && nev < 250) evs[nev++] = { 0, 0, note, clampf(e.y, 0.05f, 1) };
                break;
            }
            case EV_NOTE_OFF:
            {
                const int note = forgetTag(e.a);
                if (note < 0) break;
                bankNoteOff(note);
                if (nev < 250) evs[nev++] = { 0, 1, note, 0.f };
                break;
            }
            case EV_ALL_OFF:
                for (int n = 0; n < 128; ++n) bankNoteOff(n);
                nTag = 0;
                if (nev < 250) evs[nev++] = { 0, 1, -1, 0.f };
                break;
            case EV_TOUCH:
                if (e.a == 0)
                {
                    // the vowel chart: x front..back, y close (top) .. open (bottom)
                    if (e.b <= 1)
                    {
                        padX = clampf(e.x, 0, 1); padY = clampf(e.y, 0, 1);
                        prm[VOWEL_X].store(padX); prm[VOWEL_Y].store(padY);
                        padHeld = true;
                    }
                    else padHeld = false;
                }
                else if (e.a == 1)
                {
                    // the g pad: x hard .. soft, y pitch (top high)
                    if (e.b <= 1)
                    {
                        prm[G_SOFT].store(clampf(e.x, 0, 1));
                        if (nGNotes == 0) gv.freq = hz(36.0f + (1.0f - clampf(e.y, 0, 1)) * 36.0f);
                        gv.gate = 0.4f + 0.6f * clampf(e.z, 0, 1);
                        gTouch = true;
                    }
                    else { gTouch = false; if (nGNotes == 0) gv.gate = 0; }
                }
                break;
            case EV_CMD:
                switch (e.a)
                {
                    case C_TRIGGER: manualTrig = true; break;
                    case C_KEYB: if (plan) plan->requestKeyboard(e.x > 0.5f ? 2 : 1); if (e.x > 0.5f) manualTrig = true; break;
                    case C_LISTS: if (plan) plan->requestLists(); break;
                    case C_G_GATE: gv.freq = hz(48.0f + e.y); gv.gate = 1; gHold = (int)(0.12 * sr); break;
                    case C_WORD: if (b && !b->pool.empty()) triggerWord(*b, b->pool[(size_t)clampi((int)e.x, 0, 1 << 20) % b->pool.size()], p(CLOUD_PITCH), 0.9f); break;
                    case C_STOP: for (auto& v : voices) v.stop(); break;
                    case C_VOWEL_AT: padX = clampf(e.x, 0, 1); padY = clampf(e.y, 0, 1); prm[VOWEL_X].store(padX); prm[VOWEL_Y].store(padY); vowelHold = (int)(0.35 * sr); vowel.gate = 1; if (nVowelNotes == 0) vowel.freq = p(VOICE) > 0.5f ? 220.0f : 110.0f; break;
                    default: break;
                }
                break;
            default: break;
        }
    }

    // ------------------------------------------------------------------ process (after Processor::processBlock)
    void process(const float* inL, const float* inR, float* L, float* R, int N) override
    {
        if (!maker || !plan) { std::fill(L, L + N, 0.0f); std::fill(R, R + N, 0.0f); return; }
        if (lastMicro != (int)p(MICRO)) updateTuning();
        maker->want((int)p(LOOP_UNIT), p(VOICE) > 0.5f);
        const sb::Bank* b = maker->current();
        if (b != bank)
        {
            bank = b;
            loopVoice.active = loopWhisper.active = false;
            for (auto& s : shots) s.active = false;
            for (auto& g : grains) g.active = false;
            for (auto& h : heldItems) h = 0;
            for (auto& n : noteItem) n = -1;
            lessonPos = -1; loopItem = -1; lastCycle = -1;
        }
        maker->acknowledge(b);

        // inputs: the Tap (or what the patch bay sends) = the vowel chart's "ingang" and the vocoder's carrier
        bool hasCar = false;
        {
            double ss = 0;
            for (int i = 0; i < N; ++i) { const float m = 0.5f * (inL[i] + inR[i]); ss += m * m; }
            hasCar = ss / N > 1.0e-8;
        }

        // the clock: the engine's
        Clock& ck = EngineApi::clock();
        const double ppq = ck.beat, bpm = ck.bpm, barLen = 4.0;
        const double ppqPerSample = ck.beatsPerSample;

        // modulation: four LFOs, four slots, three macros
        float lfo[4];
        for (int k = 0; k < 4; ++k)
        {
            const float rate = p(LFO1RATE + 2 * k);
            const int shape = (int)p(LFO1SHAPE + 2 * k);
            float& ph = lfoPhase[k];
            ph += rate * (float)N / (float)sr;
            if (ph >= 1.f) { ph -= std::floor(ph); lfoSH[k] = rng.next() * 2.f - 1.f; }
            switch (shape)
            {
                case 0: lfo[k] = std::sin(6.2831853f * ph); break;
                case 1: lfo[k] = 1.f - 4.f * std::fabs(ph - 0.5f); break;
                case 2: lfo[k] = 2.f * ph - 1.f; break;
                case 3: lfo[k] = ph < 0.5f ? 1.f : -1.f; break;
                default: lfo[k] = lfoSH[k]; break;
            }
            setState(18 + k, lfo[k]);
        }
        float off[dCount] {};
        for (int k = 0; k < 4; ++k)
        {
            const int s = (int)p(CV1SRC + 3 * k), d = (int)p(CV1DST + 3 * k);
            if (d <= 0 || d >= dCount) continue;
            float v = 0;
            switch (s)
            {
                case sKnob: v = p(CV1 + k); break;
                case sLfo1: case sLfo2: case sLfo3: case sLfo4: v = lfo[s - 1]; break;
                case sVel: v = lastVel; break;
                case sModWheel: v = EngineApi::follow(); break;   // (the tablet: Listen-mode loudness stands in for the mod wheel)
                case sRand: v = randCv[k]; break;
                case sWord: v = wordEnv; break;
                case sBank: v = bankEnv; break;
                case sSpraak: v = spraakEnv; break;
                case sVowelX: v = padX * 2.f - 1.f; break;
                case sVowelY: v = padY * 2.f - 1.f; break;
                default: break;
            }
            off[d] += v * p(CV1AMT + 3 * k);
        }
        for (int k = 0; k < 3; ++k)
        {
            const int d = (int)p(M1DST + k);
            if (d > 0 && d < dCount) off[d] += p(M1 + k);
        }
        for (int d = 0; d < dCount; ++d) setState(22 + d, off[d]);
        auto cl01 = [](float v) { return clampf(v, 0.f, 1.f); };

        // the bank's layers: parameters
        static const int callOpts[] = { 1, 2, 4 }, gapOpts[] = { 0, 1, 2, 4 };
        const int callBars = callOpts[clampi((int)p(LOOP_BARS), 0, 2)];
        const int gapBars = gapOpts[clampi((int)p(LOOP_GAP), 0, 3)];
        const double cycleLen = barLen * (callBars + gapBars);
        const float loopRate = (float)(sb::kBankRate / sr * std::pow(2.0, clampf(p(LOOP_PITCH) + off[dLoopPitch] * 12.0f, -24.f, 24.f) / 12.0));
        const int loopSet = (int)p(LOOP_SET);
        const bool loopOn = p(LOOP_ON) > 0.5f && ck.running;
        const bool spraakOn = p(SPRAAK_ON) > 0.5f;
        const bool echoOn = spraakOn && p(LOOP_ECHO) > 0.5f;
        const int loopTrig = spraakOn ? (int)p(LOOP_TRIG) : 0;
        const bool cloudOn = p(CLOUD_ON) > 0.5f;
        const float density = clampf(p(CLOUD_DENSITY) + off[dCloudDens] * 40.0f, 0.0f, 80.0f), sizeMs = p(CLOUD_SIZE), scatter = p(CLOUD_SCATTER);
        const float posP = cl01(p(CLOUD_POS) + off[dCloudPos]);
        const float cPitch = clampf(p(CLOUD_PITCH) + off[dCloudPitch] * 24.0f, -48.f, 48.f), spread = p(CLOUD_SPREAD), revP = p(CLOUD_REVERSE), cWhisper = p(CLOUD_WHISPER);
        const float lLoop = p(LOOP_LEVEL), lCloud = p(CLOUD_LEVEL), lWh = clampf(p(WHISPER_LEVEL) + off[dWhisper], 0.0f, 1.5f), lVow = p(VOWEL_LEVEL), lG = p(G_LEVEL);
        const float master = p(MASTER);
        const bool whisperOn = p(LOOP_WHISPER) > 0.5f;
        int nOnsets = 0;
        int echoAt = -1;
        struct On { int pos, note; } onsets[16];
        float pkLoop = 0, pkCloud = 0, pkWh = 0, pkVow = 0, pkG = 0, pkSpk = 0;
        static const int kScale[] = { 0, 3, 5, 7, 10, 12, 15, 17 };

        // stage 1: the lesson loop, the words played by keys, the cloud, the whispers.
        // Skipped entirely (zeros) when nothing in it is on or still sounding.
        const float qual = EngineApi::quality();   // 1 normal .. 0.5 overloaded: shed voices, bands, grains
        const int maxGrains = clampi((int)(40 * qual), 8, 40);
        bool stage1 = (loopOn && b && cycleLen > 0) || (cloudOn && b && density > 0.01f) || whisperTail > 0
                      || loopVoice.active || loopWhisper.active;
        for (const auto& s : shots) stage1 |= s.active;
        for (const auto& g : grains) stage1 |= g.active;
        if (!stage1)
        {
            std::memset(wordsL.data(), 0, sizeof(float) * (size_t)N); std::memset(wordsR.data(), 0, sizeof(float) * (size_t)N);
            std::memset(cloudL.data(), 0, sizeof(float) * (size_t)N); std::memset(cloudR.data(), 0, sizeof(float) * (size_t)N);
            std::memset(whisL.data(), 0, sizeof(float) * (size_t)N); std::memset(whisR.data(), 0, sizeof(float) * (size_t)N);
        }
        for (int i = 0; stage1 && i < N; ++i)
        {
            if (loopOn && b && cycleLen > 0)
            {
                const double pp = ppq + i * ppqPerSample;
                const long long cyc = (long long)std::floor(pp / cycleLen);
                if (cyc != lastCycle)
                {
                    lastCycle = cyc; whisperFired = false; echoFired = false;
                    loopItem = pickLessonItem(*b, loopSet);
                    if (loopItem >= 0)
                    {
                        loopVoice.start(&b->items[(size_t)loopItem].nlS, loopItem, loopRate, 1.0f);
                        loopWord = -1; shownItem = loopItem; shownWord = -1;
                        if (echoOn) plan->requestItem(loopItem);
                    }
                }
                const bool answer = gapBars > 0 && pp - (double)cyc * cycleLen >= barLen * callBars;
                if (!whisperFired && answer && whisperOn)
                {
                    whisperFired = true;
                    if (loopItem >= 0 && loopItem < (int)b->items.size()) loopWhisper.start(&b->items[(size_t)loopItem].enS, loopItem, sb::kBankRate / sr, 1.0f);
                }
                if (!echoFired && answer && echoOn) { echoFired = true; if (echoAt < 0) echoAt = i; }
                if (loopVoice.active && loopItem >= 0 && loopItem < (int)b->items.size())
                {
                    const auto& ons = b->items[(size_t)loopItem].onsets;
                    const int w = loopWord + 1;
                    if (w < (int)ons.size() && loopVoice.pos >= ons[(size_t)w])
                    {
                        loopWord = w; shownWord = w;
                        if (nOnsets < 16) onsets[nOnsets++] = { i, clampi((int)p(ROOT) + 12 + kScale[w % 8], 0, 127) };
                        wordEnv = 1.0f;
                    }
                }
            }
            float wIn = 0, loopL = 0, loopR = 0;
            if (b)
            {
                const float lv = loopVoice.tick() * lLoop; loopL += lv; loopR += lv;
                wIn += loopWhisper.tick();
                for (auto& s : shots)
                {
                    if (!s.active) continue;
                    const float v = s.tick() * lLoop;
                    loopL += v * (1 - s.pan); loopR += v * (1 + s.pan);
                }
            }
            wordsL[i] = loopL; wordsR[i] = loopR;

            if (cloudOn && b && density > 0.01f)
            {
                grainCountdown -= 1;
                if (grainCountdown <= 0)
                {
                    grainCountdown = sr / density * (0.5 + rng.next());
                    int item = -1;
                    int nh = 0, pickH = -1;
                    for (int k = 0; k < 1024 && k < (int)b->items.size(); ++k) if (heldItems[k]) { ++nh; if (rng.next() * nh < 1.0f) pickH = k; }
                    if (pickH >= 0) item = pickH;
                    else if (!b->pool.empty()) item = b->pool[(size_t)(rng.next() * b->pool.size()) % b->pool.size()];
                    if (item >= 0 && item < (int)b->items.size())
                    {
                        const auto& it = b->items[(size_t)item];
                        const bool en = rng.next() < cWhisper && !it.enS.empty();
                        const auto& d = en ? it.enS : it.nlS;
                        for (int gi = 0; gi < maxGrains; ++gi)
                        {
                            auto& g = grains[gi];
                            if (g.active || d.empty()) continue;
                            const float centre = clampf(posP + scatter * rng.bi() * 0.5f, 0.0f, 1.0f);
                            g.data = &d; g.len = std::max(16, (int)(sizeMs * 0.001 * sr));
                            double inc = sb::kBankRate / sr * std::pow(2.0, (cPitch + (scatter * 0.3f) * rng.bi()) / 12.0);
                            if (rng.next() < revP) inc = -inc;
                            g.inc = inc; g.pos = centre * (double)d.size(); g.age = 0;
                            const float pan = spread * rng.bi();
                            g.panL = std::sqrt(0.5f * (1 - pan)); g.panR = std::sqrt(0.5f * (1 + pan));
                            g.gain = 0.6f; g.whisper = en; g.active = true;
                            break;
                        }
                    }
                }
            }
            float cl = 0, cr = 0;
            for (auto& g : grains)
            {
                if (!g.active) continue;
                const float v = g.tick();
                if (g.whisper) wIn += v * 0.7f;
                else { cl += v * g.panL; cr += v * g.panR; }
            }
            cloudL[i] = cl; cloudR[i] = cr;
            {
                const float w = (wIn != 0.0f || whisperTail > 0) ? whisper.process(wIn) * lWh : 0.0f;
                if (wIn != 0.0f) whisperTail = (int)sr; else if (whisperTail > 0) --whisperTail;
                whisL[i] = w * 0.9f; whisR[i] = w;
            }
            pkLoop = std::max(pkLoop, std::fabs(loopL)); pkCloud = std::max(pkCloud, std::fabs(cl) * lCloud); pkWh = std::max(pkWh, std::fabs(whisR[i]));
        }

        // routing
        const bool vowelOn = p(VOWEL_ON) > 0.5f;
        const int glide = (int)p(VOWEL_GLIDE), src = (int)p(VOWEL_SRC);
        const int engine = (int)p(ENGINE);
        const int vocMod = (spraakOn && engine != 0) ? (int)p(VOCMOD) : 0;
        const bool loopToVoc = vocMod == 1 || vocMod == 3, cloudToVoc = vocMod == 2 || vocMod == 3;
        const bool loopToVowel = vowelOn && !loopToVoc && (src == 4 || src == 6 || src == 8), cloudToVowel = vowelOn && !cloudToVoc && (src == 5 || src == 6 || src == 8);
        const bool spraakToVowel = vowelOn && (src == 7 || src == 8);

        // stage 2: the speech computer
        if (spraakOn)
        {
            for (int k = 0; k < nOnsets && nev < 300; ++k) if (loopTrig > 0) evs[nev++] = { onsets[k].pos, 4, loopTrig == 2 ? onsets[k].note : -1, 1.f };
            if (echoAt >= 0 && nev < 310) evs[nev++] = { echoAt, 3, -1, 1.f };
        }
        if (loopTrig != 2) loopNote = -1;
        plan->lang = (int)p(LANG); plan->source = (int)p(SOURCE); plan->listNum = (int)p(LIST); plan->order = (int)p(ORDER); plan->lesSet = loopSet;
        plan->discardStale();
        const bool manual = manualTrig;
        manualTrig = false;
        if (manual) { if (nev < 315) evs[nev++] = { 0, 2, -1, 1.f }; if (!spraakOn) forcedSpeech = true; }
        const bool run = spraakOn || forcedSpeech;
        bool anyActive = false;
        for (auto& v : voices) anyActive |= v.active();
        if (!run && spraakWasOn) { for (auto& v : voices) v.stop(); nHeld = 0; gate = false; pendingTrig = 0; pendingEcho = 0; }
        spraakWasOn = run;
        if (run || anyActive)
        {
            if (loopToVoc || cloudToVoc)
                for (int i = 0; i < N; ++i)
                    bankMod[i] = (loopToVoc ? 0.5f * (wordsL[i] + wordsR[i]) : 0.0f) + (cloudToVoc ? 0.5f * (cloudL[i] + cloudR[i]) * lCloud : 0.0f);
            std::stable_sort(evs, evs + nev, [](const Ev& a, const Ev& e) { return a.pos < e.pos; });
            const bool female = p(VOICE) > 0.5f;
            const float pitchSemis = p(PITCH) + off[dPitch] * 24.f;
            const float formantScale = 0.7f * std::pow(2.0714f, cl01(p(FORMANT) + off[dFormant])) * (female ? 1.17f : 1.0f);
            const float intonation = 2.f * cl01(p(INTON) + off[dInton]);
            const float bright = cl01(p(BRIGHT) + off[dBright]);
            const float speed = 0.4f * std::pow(6.25f, cl01(p(SPEED) + off[dSpeed]));
            const float emotion = 2.f * cl01(p(EMOTION) + off[dEmotion]) - 1.f;
            const float fine = clampf(p(FINE) + off[dFine] * 50.f, 0.f, 100.f);
            const int mode = (int)p(TRIG), poly = (int)p(POLY), chord = clampi((int)p(CHORD), 1, 10) - 1;
            const int rootParam = (int)p(ROOT) + (female ? 12 : 0);
            startOff = off[dStart];
            const int rateSel = (int)p(RATE);
            if (spraakOn && mode == 0 && rateSel > 0 && ck.running)
            {
                static const double q[8] = { 0, 0.25, 0.5, 1, 2, 0, 0, 0 };
                const double rq = rateSel >= 5 ? barLen * (rateSel == 5 ? 1 : rateSel == 6 ? 2 : 4) : q[rateSel];
                double k = std::ceil((ppq - 1e-9) / rq) * rq;
                int added = 0;
                while (k < ppq + N * ppqPerSample && nev < 319)
                {
                    evs[nev++] = { clampi((int)((k - ppq) / ppqPerSample), 0, N - 1), 2, -1, 1.f };
                    k += rq; ++added;
                }
                if (added) std::stable_sort(evs, evs + nev, [](const Ev& a, const Ev& e) { return a.pos < e.pos; });
            }
            auto rootNow = [&]() { return nHeld > 0 ? held[nHeld - 1] : loopNote >= 0 ? loopNote : rootParam; };
            auto voiceNote = [&](int k, int count) -> float {
                float note;
                if (engine == 0 && nHeld > 1 && count > 1) note = (float)held[std::max(0, nHeld - 1 - k)];
                else note = (float)rootNow() + (float)kChords[chord][k % 4] + (k >= 4 ? 12.f : 0.f);
                const float det = count > 1 ? fine * ((float)k - (count - 1) * 0.5f) / std::max(1.f, (count - 1) * 0.5f) : 0.f;
                return note + centsTable[clampi((int)note, 0, 127)] / 100.f + det / 100.f;
            };
            polyNow = std::max(1, (int)std::lround(poly * (qual < 0.999f ? qual : 1.0f)));
            const int nSpeech = engine == 0 ? polyNow : 1;
            const float glideT = p(GLIDE);
            const float glideCoef = 1.f - std::exp(-32.f / (float)sr / (0.002f + glideT * 0.6f));
            const int hold = mode == 3 ? 1 : mode == 4 ? 2 : 0;
            std::fill(speech.begin(), speech.begin() + N, 0.f);
            int evi = 0;
            const int chunk = 32;
            float tmp[32];
            for (int pos = 0; pos < N; pos += chunk)
            {
                const int len = std::min(chunk, N - pos);
                while (evi < nev && evs[evi].pos < pos + len)
                {
                    const Ev& e = evs[evi++];
                    if (e.type == 0)
                    {
                        if (!spraakOn) continue;
                        if (nHeld < 16) held[nHeld++] = e.note;
                        handleTrigger(true, e.vel);
                    }
                    else if (e.type == 1)
                    {
                        if (e.note < 0) nHeld = 0;
                        bool was = false;
                        for (int h = 0; h < nHeld; ++h)
                            if (held[h] == e.note) { std::memmove(held + h, held + h + 1, sizeof(int) * (size_t)(nHeld - h - 1)); --nHeld; was = true; break; }
                        if (was || e.note < 0) handleTrigger(false, 0.f);
                    }
                    else if (e.type == 3)
                    {
                        if (plan->popItem(scratch, loopItem)) { pendingEcho = 0; pendingTrig = 0; startNextFromScratch(1.f); }
                        else pendingEcho = (int)(sr * 1.0);
                    }
                    else
                    {
                        if (e.type == 4 && e.note >= 0) loopNote = e.note;
                        const bool running = !voices[0].finished();
                        const bool retrig = p(RETRIG) > 0.5f;
                        if (mode == 3 || mode == 4) handleTrigger(true, 1.f);
                        else if (retrig || !running) startNext(1.f);
                    }
                }
                if (pendingTrig > 0)
                {
                    pendingTrig -= len;
                    if (plan->urgentPending()) { pendingTrig = 0; plan->popUrgent(scratch); startNextFromScratch(pendingVel); }
                    else if (!plan->urgentWaiting() && plan->pop(scratch)) { pendingTrig = 0; startNextFromScratch(pendingVel); }
                }
                if (pendingEcho > 0)
                {
                    pendingEcho -= len;
                    if (plan->popItem(scratch, loopItem)) { pendingEcho = 0; pendingTrig = 0; startNextFromScratch(1.f); }
                }
                if (spraakOn && mode == 0 && rateSel == 0)
                {
                    if (voices[0].finished()) { freeGap += len; if (freeGap > (int)(sr * 0.25 / speed)) { freeGap = 0; startNext(1.f); } }
                    else freeGap = 0;
                }
                if (spraakOn && mode == 2 && gate && voices[0].finished()) startNext(lastVel);
                for (int k = 0; k < nSpeech; ++k)
                {
                    const float target = voiceNote(k, nSpeech) + pitchSemis;
                    baseSemis[k] += (target - baseSemis[k]) * glideCoef;
                    sm::VoiceParams vp;
                    vp.f0 = hz(baseSemis[k]);
                    vp.formant = formantScale; vp.intonation = intonation; vp.brightness = bright;
                    vp.speed = speed; vp.emotion = emotion; vp.hold = hold;
                    vp.level = 1.f / std::sqrt((float)nSpeech);
                    if (!voices[k].active()) continue;
                    events[k].clear();
                    voices[k].render(tmp, len, vp, k == 0 ? &events[0] : nullptr);
                    for (int i = 0; i < len; ++i) speech[pos + i] += tmp[i];
                    if (k == 0 && events[0].nWord > 0) ++trigCounter;
                }
                for (int k = nSpeech; k < 4; ++k) if (voices[k].active()) voices[k].stop();
            }
            if (engine == 0) std::copy(speech.begin(), speech.begin() + N, spk.begin());
            else
            {
                const bool extC = engine == 1 && hasCar;
                const int nCar = std::max(1, poly);
                float carFreq[4];
                for (int k = 0; k < nCar; ++k)
                {
                    float note;
                    if (engine == 2 && nHeld > 0) note = (float)held[std::max(0, nHeld - 1 - (k % nHeld))] + (k >= nHeld ? 12.f : 0.f);
                    else note = (float)rootNow() + (float)kChords[chord][k % 4];
                    const float det = nCar > 1 ? fine * ((float)k - (nCar - 1) * 0.5f) / std::max(1.f, (nCar - 1) * 0.5f) : 0.f;
                    carFreq[k] = hz(note + centsTable[clampi((int)note, 0, 127)] / 100.f + det / 100.f + (engine == 2 ? 0.f : pitchSemis));
                }
                vocoder.configure(std::max(8, (int)std::lround(p(BANDS) * qual)), formantScale, bright);
                const int wave = (int)p(CARRIER);
                const bool fromBank = loopToVoc || cloudToVoc;
                for (int i = 0; i < N; ++i)
                {
                    const float m = fromBank ? bankMod[i] * 0.5f : speech[i];
                    const float c = extC ? 0.5f * (inL[i] + inR[i]) : carrierOsc.tick(carFreq, nCar, wave);
                    spk[i] = vocoder.tick(m, c);
                }
            }
            meterLevel = voices[0].meter();
            bool still = false;
            for (auto& v : voices) still |= v.active();
            speakingNow = still;
            if (forcedSpeech && !still && pendingTrig <= 0 && !plan->urgentWaiting() && !plan->urgentPending()) forcedSpeech = false;
        }
        else
        {
            std::fill(spk.begin(), spk.begin() + N, 0.0f);
            meterLevel = 0; speakingNow = false;
        }
        nev = 0;

        // stage 3: the vowel chart, the g, the effects, the mix
        const float vRate = p(VOWEL_RATE), vNoise = p(VOWEL_NOISE), vQ = p(VOWEL_Q), vShift = std::pow(2.0f, p(VOWEL_SHIFT) / 12.0f);
        const float vAtk = 1 - std::exp(-1.0f / (p(VOWEL_ATTACK) * (float)sr)), vRel = 1 - std::exp(-1.0f / (p(VOWEL_RELEASE) * (float)sr));
        const float fSmooth = 1 - std::exp(-1.0f / (0.01f * (float)sr));
        const bool female = p(VOICE) > 0.5f;
        const float fF1 = female ? 1.17f : 1.0f, fF2 = female ? 1.18f : 1.0f, fF3 = female ? 1.15f : 1.0f;
        if (padHeld != padWasHeld)
        {
            padWasHeld = padHeld;
            if (padHeld) { if (nVowelNotes == 0) vowel.freq = lastVowelFreq > 0 ? lastVowelFreq : (female ? 220.0f : 110.0f); vowel.gate = std::max(vowel.gate, 0.8f); }
            else if (nVowelNotes == 0 && vowelHold == 0) vowel.gate = 0;
        }
        const bool gOn = p(G_ON) > 0.5f || gTouch;
        const float gSoft = cl01(p(G_SOFT) + off[dGSoft]), gRasp = p(G_RASP), gVoice = p(G_VOICE), gHarm = p(G_HARM);
        const float gRel = 1 - std::exp(-1.0f / (p(G_RELEASE) * (float)sr));
        const float vxOff = off[dVowelX], vyOff = off[dVowelY];
        const bool fxAll = (int)p(FX_SRC) == 1;
        const float spkGain = p(LEVEL) * 1.2f;
        const int bits = clampi((int)std::round(p(BITS) - off[dCrush] * 12.f), 2, 16);
        const int down = clampi((int)std::round(p(DOWN) + off[dCrush] * 8.f), 1, 32);
        const float dlyMix = cl01(p(DLYMIX) + off[dDelay]);
        const float revMix = cl01(p(REVMIX) + off[dReverb]);
        const float width = cl01(p(WIDTH) + off[dWidth]);
        const float q = std::pow(2.f, (float)(bits - 1));
        static const double dlyQ[6] = { 0.25, 0.5, 0.75, 1.0, 1.5, 2.0 };
        const int dsz = (int)dlyL.size();
        const int dlySamples = clampi((int)(dlyQ[clampi((int)p(DLYTIME), 0, 5)] * 60.0 / bpm * sr), 1, dsz - 2);
        const float fb = p(DLYFB);
        const int wsz = (int)widthBuf.size();
        bool spkPresent = speakingNow;
        if (!spkPresent) for (int i = 0; i < N; i += 16) if (std::fabs(spk[i]) > 1.0e-6f) { spkPresent = true; break; }
        if (spkPresent || fxAll) fxTail = (int)(sr * 12.0);
        const bool fxRun = fxTail > 0;
        if (fxRun) fxTail -= N;
        // per-block controls: the width taps move at 0.25 Hz, so once per block is plenty
        widthPhase += 0.25f * (float)N / (float)sr; if (widthPhase >= 1.f) widthPhase -= 1.f;
        const float wd1 = (0.011f + 0.002f * std::sin(6.2831853f * widthPhase)) * (float)sr;
        const float wd2 = (0.017f + 0.002f * std::cos(6.2831853f * widthPhase)) * (float)sr;
        const int wi1 = (int)wd1, wi2 = (int)wd2;
        const float wf1 = wd1 - (float)wi1, wf2 = wd2 - (float)wi2;
        const bool useWidth = width > 0.0005f, useDelay = dlyMix > 0.0005f, useCrush = down > 1 || bits < 16;
        // the vowel chart's formants follow at a control rate (every 16 samples)
        const float fSmooth16 = 1.0f - std::pow(1.0f - fSmooth, 16.0f);

        for (int i = 0; i < N; ++i)
        {
            float l = 0, r = 0;
            const float loopL = wordsL[i], loopR = wordsR[i];
            const float cl = cloudL[i], cr = cloudR[i];
            const float s = spk[i];
            float vowelFeed = 0;
            if (loopToVoc) {}
            else if (loopToVowel) vowelFeed += 0.5f * (loopL + loopR); else { l += loopL; r += loopR; }
            if (cloudToVoc) {}
            else if (cloudToVowel) vowelFeed += 0.5f * (cl + cr) * lCloud; else { l += cl * lCloud; r += cr * lCloud; }
            if (spraakToVowel) vowelFeed += s * spkGain * 1.5f;
            l += whisL[i]; r += whisR[i];

            if (vowelOn || padHeld || vowelHold > 0 || vowel.env > 1e-4f)
            {
                float x = cl01(p(VOWEL_X) + vxOff), y = cl01(p(VOWEL_Y) + vyOff);
                if (glide > 0)
                {
                    glidePh += vRate / (float)sr; if (glidePh >= 1) glidePh -= 1;
                    if ((i & 15) == 0) glideT = 0.5f - 0.5f * std::cos(2 * kPi * glidePh);
                    const auto& gl = sb::glides()[(size_t)glide - 1];
                    x = gl.x0 + (gl.x1 - gl.x0) * glideT; y = gl.y0 + (gl.y1 - gl.y0) * glideT;
                }
                if (vowelHold > 0 && --vowelHold == 0 && nVowelNotes == 0 && !padHeld) vowel.gate = 0;
                if ((i & 15) == 0)
                {
                    padX = x; padY = y;
                    float f1, f2, f3;
                    sb::formantsAt(x, y, f1, f2, f3);
                    f1s += fSmooth16 * (f1 * fF1 * vShift - f1s); f2s += fSmooth16 * (f2 * fF2 * vShift - f2s); f3s += fSmooth16 * (f3 * fF3 * vShift - f3s);
                    vowel.b1.set(f1s, 6.0f * vQ, vowel.sr); vowel.b2.set(f2s, 9.0f * vQ, vowel.sr); vowel.b3.set(f3s, 12.0f * vQ, vowel.sr);
                }
                float srcSig = 0;
                const float inMono = 0.5f * (inL[i] + inR[i]);
                const bool synthSrc = src == 0 || src == 1 || src == 3;
                const float gateNow = (vowelOn || padHeld || vowelHold > 0) ? vowel.gate : 0.0f;
                vowel.env += (gateNow > vowel.env ? vAtk : vRel) * (gateNow - vowel.env);
                if (synthSrc) srcSig += vowel.osc(src == 1 ? 1.0f : vNoise) * vowel.env;
                if (src == 2 || src == 3) srcSig += inMono * 2.0f;
                if (src >= 4) srcSig += vowelFeed * 2.0f;
                const float v = (vowel.b1.bp(srcSig) + vowel.b2.bp(srcSig) * 0.7f + vowel.b3.bp(srcSig) * 0.4f) * 0.5f * lVow;
                l += v; r += v;
                pkVow = std::max(pkVow, std::fabs(v));
            }

            if (gOn || gHold > 0 || gv.env > 1e-5f)
            {
                if (gHold > 0 && --gHold == 0 && nGNotes == 0 && !gTouch) gv.gate = 0;
                const float g = gv.tick(gSoft, gRasp, gVoice, gHarm, gRel) * 0.5f * lG;
                l += g; r += g;
                pkG = std::max(pkG, std::fabs(g));
            }

            if (fxRun)
            {
                float xs = spraakToVowel ? 0.0f : s, bl = 0, br = 0;
                if (fxAll) { bl = l; br = r; l = 0; r = 0; }
                if (useCrush)
                {
                    if (down > 1) { if (crushCount++ % down == 0) { crushS = xs; crushL = bl; crushR = br; } xs = crushS; bl = crushL; br = crushR; }
                    if (bits < 16) { xs = std::round(xs * q) / q; bl = std::round(bl * q) / q; br = std::round(br * q) / q; }
                }
                xs *= spkGain;
                float side = 0;
                widthBuf[(size_t)widthW] = xs + 0.5f * (bl + br);
                if (useWidth)
                {
                    auto tap = [&](int di, float fr) {
                        const float a = widthBuf[(size_t)((widthW - di + wsz) & (wsz - 1))], bb = widthBuf[(size_t)((widthW - di - 1 + wsz) & (wsz - 1))];
                        return a + (bb - a) * fr; };
                    side = 0.5f * (tap(wi1, wf1) - tap(wi2, wf2)) * width * 1.6f;
                }
                widthW = (widthW + 1) & (wsz - 1);
                const float fl = xs + bl + side, fr = xs + br - side;
                if (useDelay)
                {
                    int rd = dlyW - dlySamples; if (rd < 0) rd += dsz;
                    const float dl = dlyL[(size_t)rd], dr = dlyR[(size_t)rd];
                    dlyL[(size_t)dlyW] = 0.5f * (fl + fr) + dr * fb;
                    dlyR[(size_t)dlyW] = dl * fb;
                    if (++dlyW >= dsz) dlyW = 0;
                    fxL[i] = fl + dl * dlyMix; fxR[i] = fr + dr * dlyMix;
                }
                else { fxL[i] = fl; fxR[i] = fr; }
            }
            pkSpk = std::max(pkSpk, std::fabs(s) * spkGain);
            L[i] = l; R[i] = r;
        }
        if (fxRun) for (int i = 0; i < N; ++i) { L[i] = (L[i] + tanhFast(fxL[i])) * master; R[i] = (R[i] + tanhFast(fxR[i])) * master; }
        else for (int i = 0; i < N; ++i) { L[i] *= master; R[i] *= master; }

        // one shared room for the fx reverb send and the space (an FDN is linear: two sends into one verb = two verbs
        // of the same size); skipped when both are at 0
        const float space = p(SPACE);
        const bool useRoom = space > 0.001f, useFxVerb = fxRun && revMix > 0.0005f;
        if (useRoom || useFxVerb)
        {
            room.set(useRoom ? 0.55f + 0.4f * space : 0.05f + 0.9f * p(REVSIZE), useRoom ? 0.4f : 0.45f);
            const float roomSend = useRoom ? 0.9f * space : 0.0f, fxSend = useFxVerb ? revMix * 1.1f * master : 0.0f;
            const float dry = useRoom ? 1.0f - 0.3f * space : 1.0f;
            for (int i = 0; i < N; ++i)
            {
                float wl, wr;
                room.process(L[i] * roomSend + fxL[i] * fxSend, R[i] * roomSend + fxR[i] * fxSend, wl, wr);
                L[i] = L[i] * dry + wl; R[i] = R[i] * dry + wr;
            }
        }
        float pkOut = 0;
        for (int i = 0; i < N; ++i)
        {
            for (float* d : { &L[i], &R[i] })
            {
                const float x = std::isfinite(*d) ? *d : 0.0f, a = std::fabs(x);
                *d = a <= 0.7f ? x : std::copysign(0.7f + 0.3f * std::tanh((a - 0.7f) / 0.3f), x);
                pkOut = std::max(pkOut, std::fabs(*d));
            }
        }

        // what moves the modulation next block, and what the screen draws
        const float blockSec = (float)N / (float)sr;
        if (nOnsets == 0) wordEnv *= std::exp(-blockSec / 0.25f);
        {
            const float target = clampf((pkLoop + pkCloud) * 2.0f, 0.0f, 1.0f);
            bankEnv += (target - bankEnv) * (target > bankEnv ? 0.6f : 1.0f - std::exp(-blockSec / 0.15f));
            const float stv = clampf(meterLevel * 9.0f, 0.0f, 1.0f);
            spraakEnv += (stv - spraakEnv) * (stv > spraakEnv ? 0.6f : 1.0f - std::exp(-blockSec / 0.15f));
        }
        const float decay = std::exp(-blockSec / 0.3f);
        const float pk[6] = { pkLoop, pkCloud, pkWh, pkVow, pkG, pkSpk };
        for (int k = 0; k < 6; ++k) setState(k, std::max(pk[k], st[k].load(std::memory_order_relaxed) * decay));
        setState(6, std::max(pkOut, st[6].load(std::memory_order_relaxed) * decay));
        publish();
    }

    // st: 0..5 layer levels (loop, wolk, whisper, klinker, g, spraak), 6 out, 7 speaking, 8 phoneme index, 9 word index,
    // 10 pad x, 11 pad y, 12..14 f1..f3, 15 bank items, 16 bank state, 17 loop word, 18..21 lfos, 22..42 mod offsets,
    // 43 vowel env, 44 trigger count, 45 bank progress, 46 bank unit, 47 mouth open, 48 mouth wide, 49 shown item, 50 recorded
    void publish()
    {
        setState(7, speakingNow ? 1.f : 0.f);
        const auto& u = voices[0].utterance();
        const int ph = voices[0].currentPhon();
        setState(8, (float)ph);
        setState(9, (float)voices[0].currentWord());
        setState(10, padX); setState(11, padY);
        setState(12, f1s); setState(13, f2s); setState(14, f3s);
        setState(15, bank ? (float)bank->items.size() : 0.f);
        setState(16, (float)maker->state.load());
        setState(17, (float)shownWord);
        setState(43, vowel.env);
        setState(44, (float)trigCounter);
        setState(45, maker->progress.load());
        setState(46, bank ? (float)bank->unit : 0.f);
        // mouth: open from F1, wide from F2, of the phoneme being said (silent: closed)
        float open = 0, wide = 0.5f;
        if (speakingNow && ph >= 0 && ph < sm::numPhons() && ph != sm::silIndex())
        {
            const auto& pp = sm::phon(ph);
            open = clampf((pp.f1 - 250.f) / 600.f, 0.05f, 1.f) * clampf(meterLevel * 12.f, 0.2f, 1.f);
            wide = clampf((pp.f2 - 800.f) / 1600.f, 0.f, 1.f);
        }
        setState(47, open); setState(48, wide);
        setState(49, (float)shownItem);
        setState(50, bank && bank->recorded ? 1.f : 0.f);
        (void)u;
    }

    // chars as floats: 1 utterance text, 2 current word, 3 phoneme (ipa), 4 shown item nl, 5 shown item en,
    // 6.. word w of the shown item (100 + w)
    int readArray(int which, float* out, int max) override
    {
        std::string s;
        const sb::Bank* b = bank;
        if (which == 1) s = voices[0].utterance().text;
        else if (which == 2)
        {
            const auto& u = voices[0].utterance();
            const int w = voices[0].currentWord();
            if (u.nWords > 0 && w >= 0 && w < u.nWords) s = u.words[w];
        }
        else if (which == 3)
        {
            const int ph = voices[0].currentPhon();
            if (speakingNow && ph >= 0 && ph < sm::numPhons()) s = sm::phon(ph).id;
        }
        else if ((which == 4 || which == 5) && b && shownItem >= 0 && shownItem < (int)b->items.size())
            s = which == 4 ? b->items[(size_t)shownItem].nl : b->items[(size_t)shownItem].en;
        else if (which >= 100 && which < 140 && b && shownItem >= 0 && shownItem < (int)b->items.size())
        {
            const auto& ws = b->items[(size_t)shownItem].words;
            if (which - 100 < (int)ws.size()) s = ws[(size_t)(which - 100)];
        }
        // utf-8 -> code points
        int n = 0;
        for (size_t i = 0; i < s.size() && n < max;)
        {
            const unsigned char c = (unsigned char)s[i];
            uint32_t cp = c;
            int len = 1;
            if (c >= 0xF0 && i + 3 < s.size()) { cp = ((c & 7) << 18) | ((s[i + 1] & 63) << 12) | ((s[i + 2] & 63) << 6) | (s[i + 3] & 63); len = 4; }
            else if (c >= 0xE0 && i + 2 < s.size()) { cp = ((c & 15) << 12) | ((s[i + 1] & 63) << 6) | (s[i + 2] & 63); len = 3; }
            else if (c >= 0xC0 && i + 1 < s.size()) { cp = ((c & 31) << 6) | (s[i + 1] & 63); len = 2; }
            out[n++] = (float)cp;
            i += (size_t)len;
        }
        return n;
    }

private:
    double sr = 44100.0;
    std::unique_ptr<sm::Planner> plan;
    std::unique_ptr<sb::BankMaker> maker;
    const sb::Bank* bank = nullptr;
    sm::Voice voices[4];
    sm::VoiceEvents events[4];
    sm::Utterance scratch;
    sm::Vocoder vocoder;
    sm::PolyOsc carrierOsc;
    sb::OneShot loopVoice, loopWhisper, shots[8];
    sb::Grain grains[40];
    sb::Whisperizer whisper;
    sb::VowelVoice vowel;
    sb::GVoice gv;
    sb::Rng rng;
    LiteRoom room;   // one light 4-line FDN shared by the space and the fx reverb (was a Freeverb pair)
    float glideT = 0;
    std::vector<float> wordsL, wordsR, cloudL, cloudR, whisL, whisR, spk, fxL, fxR, bankMod, speech;
    std::vector<float> dlyL, dlyR, widthBuf;
    int dlyW = 0, widthW = 0;
    float widthPhase = 0;
    int crushCount = 0;
    float crushS = 0, crushL = 0, crushR = 0;
    int fxTail = 0;
    float centsTable[128] = {};
    int lastMicro = -1;
    float baseSemis[4] = {};
    int held[16] = {}, nHeld = 0;
    int polyNow = 4;
    bool gate = false, manualTrig = false, forcedSpeech = false, spraakWasOn = false, speakingNow = false;
    int pendingTrig = 0, pendingEcho = 0, freeGap = 0;
    float pendingVel = 1, lastVel = 1, startOff = 0, meterLevel = 0;
    float randCv[4] = {};
    float lfoPhase[4] = {}, lfoSH[4] = {};
    float wordEnv = 0, bankEnv = 0, spraakEnv = 0;
    int trigCounter = 0;
    // loop / cloud
    long long lastCycle = -1;
    int loopItem = -1, loopWord = -1, lessonPos = -1, shownItem = -1, shownWord = -1, loopNote = -1, nextShot = 0;
    bool whisperFired = false, echoFired = false;
    double grainCountdown = 0;
    int whisperTail = 0;
    int noteItem[128] = {};
    unsigned char heldItems[1024] = {};
    // vowel / g
    float padX = 0.35f, padY = 1.0f, f1s = 500, f2s = 1500, f3s = 2500, glidePh = 0, lastVowelFreq = 0;
    bool padHeld = false, padWasHeld = false, gTouch = false;
    int vowelNotes[16] = {}, nVowelNotes = 0, gNotes[16] = {}, nGNotes = 0;
    int vowelHold = 0, gHold = 0;

public:
    SpreekModule() { for (auto& n : noteItem) n = -1; }
};

Module* makeSpreek() { return new SpreekModule(); }
}
