#pragma once
// ns::words::Story — the patch notes as a score. JUCE-free, header-only C++20.
//
//   compile()   (message thread, allocates): text -> per-word meaning vectors in reading order, sentence
//               ranges, negation / intensifier / repetition already folded in, the whole-text sum, and a
//               map from the host's parameter list to what the words may steer.
//   evaluate()  (audio thread: no allocation, no locks): at a reading position (fractional word index, or < 0
//               for the whole text at once) a Hann-weighted window of words -> 35 axes + engine and option
//               affinities -> one normalised offset per float parameter (add to the knob's 0..1 value, clamp)
//               and, for choice/bool parameters, an override (-1 = leave the knob) with a confidence.
//               Choices only change at word boundaries, layer engines only at sentence boundaries, and with an
//               EvalState they have hysteresis.
//   topPushes() / topAxes() / wordAt() … (UI thread): why the text pushes what it pushes.
#include "Lexicon.h"
#include <atomic>
#include <climits>
#include <cstdio>
#include <memory>

namespace ns::words
{
enum ParamKind { kFloatParam = 0, kChoiceParam = 1, kBoolParam = 2 };
struct ParamInfo { std::string id; int kind = kFloatParam; int nChoices = 0; float defaultNorm = 0; };

/** everything the words can steer. Ids follow Processor::layout(); layer ids are "l1on" … "l4char". */
enum Target
{
    TLayerOn, TLayerMode = TLayerOn + 4, TLayerLevel = TLayerMode + 4, TLayerPan = TLayerLevel + 4, TLayerChar = TLayerPan + 4,
    TCombine = TLayerChar + 4, TMorph, TMorphSrc, TMorphRate, TLucid, TTemp, TDrift, TDream, TGravity, TProbeX, TProbeY, TRoute, TRouteSpeed,
    TTranspose, TPitchSrc, TGrainSize, TSpray, TFocus, TSpace, TPlayback, TRing, TPitchFollow, TImprint, TTilt, TWidth, TSpin, TNebula,
    TDecay, TLearnWidth, TFollow, TSpan, TElev, TOrbit, TDistance, TLSpread, TRoom, TEarly, TLate, TRDecay, TYaw, TSTilt,
    // the pages the words leave alone unless "reach every page": gain, notes, timeline, radio
    TInGain, TOut, TMix, TReadSpeed, TAttention, TPMorph, TPGlide, TTlLen, TRdLevel, TRdDry, TSwFollow, TSwJump,
    kTargets
};

namespace detail
{
struct TargetDef { const char* id; int target; int kind; const char* label; };
inline const std::vector<TargetDef>& targetDefs()
{
    static const std::vector<TargetDef> T = [] {
        std::vector<TargetDef> t;
        static const char* lnames[4][5] = {
            { "layer 1 on", "layer 1 engine", "layer 1 level", "layer 1 pan", "layer 1 character" }, { "layer 2 on", "layer 2 engine", "layer 2 level", "layer 2 pan", "layer 2 character" },
            { "layer 3 on", "layer 3 engine", "layer 3 level", "layer 3 pan", "layer 3 character" }, { "layer 4 on", "layer 4 engine", "layer 4 level", "layer 4 pan", "layer 4 character" } };
        static const char* lids[4][5] = { { "l1on", "l1mode", "l1level", "l1pan", "l1char" }, { "l2on", "l2mode", "l2level", "l2pan", "l2char" },
                                          { "l3on", "l3mode", "l3level", "l3pan", "l3char" }, { "l4on", "l4mode", "l4level", "l4pan", "l4char" } };
        for (int k = 0; k < 4; ++k)
        {
            t.push_back ({ lids[k][0], TLayerOn + k, kBoolParam, lnames[k][0] });
            t.push_back ({ lids[k][1], TLayerMode + k, kChoiceParam, lnames[k][1] });
            t.push_back ({ lids[k][2], TLayerLevel + k, kFloatParam, lnames[k][2] });
            t.push_back ({ lids[k][3], TLayerPan + k, kFloatParam, lnames[k][3] });
            t.push_back ({ lids[k][4], TLayerChar + k, kFloatParam, lnames[k][4] });
        }
        const TargetDef rest[] = {
            { "combine", TCombine, kChoiceParam, "combine" }, { "morph", TMorph, kFloatParam, "morph" }, { "morphsrc", TMorphSrc, kChoiceParam, "morph source" },
            { "morphrate", TMorphRate, kFloatParam, "morph rate" }, { "lucid", TLucid, kFloatParam, "lucidity" }, { "temp", TTemp, kFloatParam, "temperature" },
            { "drift", TDrift, kFloatParam, "drift" }, { "dream", TDream, kChoiceParam, "dream engine" }, { "gravity", TGravity, kFloatParam, "probe gravity" },
            { "probex", TProbeX, kFloatParam, "probe x" }, { "probey", TProbeY, kFloatParam, "probe y" }, { "route", TRoute, kBoolParam, "autopilot" },
            { "routespeed", TRouteSpeed, kFloatParam, "autopilot speed" }, { "transpose", TTranspose, kFloatParam, "transpose" },
            { "pitchsrc", TPitchSrc, kChoiceParam, "pitch source" }, { "grainsize", TGrainSize, kFloatParam, "grain size" }, { "spray", TSpray, kFloatParam, "spray" },
            { "focus", TFocus, kFloatParam, "recall focus" }, { "space", TSpace, kChoiceParam, "similarity" }, { "playback", TPlayback, kChoiceParam, "mosaic playback" },
            { "ring", TRing, kFloatParam, "ring size" }, { "pitchfollow", TPitchFollow, kFloatParam, "pitch follow" }, { "imprint", TImprint, kFloatParam, "imprint" },
            { "tilt", TTilt, kFloatParam, "tilt" }, { "width", TWidth, kFloatParam, "width" }, { "spin", TSpin, kFloatParam, "spin" },
            { "nebula", TNebula, kFloatParam, "nebula" }, { "decay", TDecay, kFloatParam, "nebula decay" }, { "learnwidth", TLearnWidth, kFloatParam, "learned width" },
            { "follow", TFollow, kFloatParam, "follow the network" }, { "span", TSpan, kFloatParam, "azimuth span" }, { "elev", TElev, kFloatParam, "elevation span" },
            { "orbit", TOrbit, kFloatParam, "orbit" }, { "distance", TDistance, kFloatParam, "distance" }, { "lspread", TLSpread, kFloatParam, "layer spread" },
            { "room", TRoom, kFloatParam, "room size" }, { "early", TEarly, kFloatParam, "early reflections" }, { "late", TLate, kFloatParam, "late field" },
            { "rdecay", TRDecay, kFloatParam, "room decay" }, { "yaw", TYaw, kFloatParam, "scene yaw" }, { "stilt", TSTilt, kFloatParam, "scene tilt" },
            { "ingain", TInGain, kFloatParam, "input gain" }, { "out", TOut, kFloatParam, "output" }, { "mix", TMix, kFloatParam, "dry / wet" },
            { "nrwpm", TReadSpeed, kFloatParam, "reading speed" }, { "nrwin", TAttention, kFloatParam, "attention" },
            { "pmorph", TPMorph, kFloatParam, "preset morph" }, { "pmglide", TPGlide, kFloatParam, "recall glide" }, { "tllen", TTlLen, kFloatParam, "timeline length" },
            { "rdlevel", TRdLevel, kFloatParam, "radio level" }, { "rddry", TRdDry, kFloatParam, "radio, dry" },
            { "swfollow", TSwFollow, kFloatParam, "radios follow" }, { "swjump", TSwJump, kFloatParam, "radios jump" } };
        for (auto& r : rest) t.push_back (r);
        return t;
    }();
    return T;
}

/** the mapping: normalised axes / engines / options -> parameters. Raw weights; offsets = cap * tanh (gain * influence * raw / cap). */
struct Rows
{
    struct Row { std::array<float, kD> w {}; float cap = 0.6f; };
    std::array<Row, kTargets> target {};
    std::array<std::array<float, kD>, kEngines> engine {};   // derived engine evocation (added to explicit affinity)
    std::array<std::array<float, kD>, kOpts> option {};      // derived option scores
    std::string errors;

    static const Rows& get() { static const Rows R; return R; }

    Rows()
    {
        auto parse = [&] (std::array<float, kD>& w, const char* spec) {
            w.fill (0);
            Vec v {}; v.fill (0);
            parseSpec (spec, v, [] (std::string_view, float) { return false; }, &errors);
            for (int d = 0; d < kD; ++d) w[(size_t) d] = v[(size_t) d];
        };
        auto T = [&] (int t, const char* spec, float cap = 0.6f) { parse (target[(size_t) t].w, spec); target[(size_t) t].cap = cap; };
        // ---- layers (level is driven by engine strength in evaluate(); this is the text's loudness on top)
        for (int k = 0; k < 4; ++k) T (TLayerLevel + k, "loud+.12 dense+.04", k == 0 ? 0.3f : 0.6f);
        T (TLayerPan + 0, "side+.25 swirl+.04", 0.45f);
        T (TLayerPan + 1, "side+.2 wide-.18 swirl-.06 chaos-.04", 0.5f);
        T (TLayerPan + 2, "side+.2 wide+.18 swirl+.06 chaos+.04", 0.5f);
        T (TLayerPan + 3, "side-.15 wide+.12 swirl+.1 chaos+.08", 0.5f);
        T (TLayerChar + 0, "rough+.25 chaos+.12 bright+.1 fire+.06 glitch+.06");
        T (TLayerChar + 1, "bright+.18 dense+.18 glitch+.1 metal+.06 rough+.06");
        T (TLayerChar + 2, "dream+.18 wet+.18 rough+.1 organic+.06 swirl+.06");
        T (TLayerChar + 3, "tension+.18 noise+.18 metal+.1 chaos+.06 heavy+.05");
        // ---- the network & morph
        T (TMorph, "motion+.18 dream+.22 swirl+.12 chaos+.1 memory+.05 morph+.35");
        T (TMorphRate, "fast+.45 motion+.18 pulse+.12 chaos+.1 glitch+.05 sleep-.18 drone-.15");
        T (TLucid, "sleep+.3 chaos-.25 glass+.12 bright+.08 joy+.06 tension-.12 glitch-.12 motion-.1 noise-.08 fast-.06");
        T (TTemp, "chaos+.35 noise+.28 glitch+.18 tension+.15 fire+.08 fast+.05 motion+.08 sleep-.25 repeat-.1");
        T (TDrift, "motion+.3 fast+.22 chaos+.2 swirl+.1 air+.08 dream+.05 sleep-.22 drone-.06 heavy-.04");
        T (TGravity, "heavy+.28 stone+.12 rise-.2 memory+.08 sleep+.08 motion-.08 air-.1");
        T (TProbeX, "bright+.22 rough+.14 machine+.1 metal+.06 organic-.1 warm-.08");
        T (TProbeY, "rise+.28 air+.1 dream+.1 far+.08 spirit+.08 heavy-.18");
        T (TRouteSpeed, "fast+.4 motion+.22 chaos+.1 swirl+.08 sleep-.2 drone-.1");
        T (TTranspose, "rise+.1 heavy-.14 bright+.06 glass+.04", 0.2f);           // ±0.2 of ±24 st = ±9.6 st
        // ---- the other pages (only with "reach every page")
        T (TInGain, "loud+.18 heavy+.06 dense+.05 sleep-.1", 0.3f);
        T (TOut, "loud+.22 fire+.05 sleep-.15 far-.08", 0.3f);
        T (TMix, "wet+.22 dream+.18 far+.1 memory+.06 human-.12 stone-.06", 0.5f);
        T (TReadSpeed, "fast+.4 motion+.18 glitch+.1 sleep-.3 drone-.2 heavy-.08");
        T (TAttention, "memory+.3 drone+.18 wide+.08 fast-.2 glitch-.15");
        T (TPMorph, "motion+.2 dream+.2 swirl+.1 memory+.06");
        T (TPGlide, "sleep+.3 drone+.2 wet+.06 fast-.3 glitch-.2");
        T (TTlLen, "drone+.22 sleep+.18 far+.06 fast-.2 pulse-.08", 0.4f);
        T (TRdLevel, "noise+.2 air+.12 far+.1 machine+.06", 0.4f);
        T (TRdDry, "noise+.18 machine+.12 air+.1 far+.06 human-.06", 0.5f);
        T (TSwFollow, "motion+.25 fast+.15 swirl+.08 sleep-.15");
        T (TSwJump, "chaos+.28 glitch+.18 fast+.1 repeat-.12");
        // ---- mosaic / grains
        T (TGrainSize, "drone+.28 sleep+.14 wide+.08 dream+.08 rough-.12 fast-.2 glitch-.18 pulse-.1 noise-.08 dense-.06");
        T (TSpray, "chaos+.32 noise+.18 glitch+.18 rough+.12 air+.08 wet+.08 repeat-.15");
        T (TFocus, "chaos-.25 repeat+.18 memory+.14 glass+.08 motion-.08 dream-.08");
        T (TRing, "repeat+.22 swirl+.15 dense+.08 ring+.15");
        T (TPitchFollow, "human+.22 chaos-.12 dream-.1 drone+.08 glass+.06 chroma+.15");
        T (TImprint, "human+.12 memory+.15 rough+.08 dense+.08 imprint+.35");
        // ---- tone & stereo space
        T (TTilt, "bright+.5 heavy-.22 glass+.12 metal+.06 air+.08 rise+.08 warm-.1 fire-.04 sleep-.08");
        T (TWidth, "wide+.4 far+.08 swirl+.12 air+.1 dream+.05 heavy-.04");
        T (TSpin, "swirl+.5 motion+.12 chaos+.1 fast+.08 dream+.06");
        T (TNebula, "wide+.25 dream+.25 wet+.15 spirit+.25 far+.18 sleep+.12 drone+.12 memory+.08 bright-.12 fast-.1 rough-.06");
        T (TDecay, "wide+.3 spirit+.22 drone+.25 far+.12 stone+.08 dream+.08 sleep+.08 fast-.2 pulse-.12 glitch-.08");
        T (TLearnWidth, "memory+.18 wide+.15 dream+.12 organic+.08 human+.05");
        // ---- spatial build
        T (TFollow, "dream+.18 chaos+.12 motion+.15 swirl+.08 sleep-.08 human-.05");
        T (TSpan, "wide+.4 far+.1 swirl+.05");
        T (TElev, "rise+.3 spirit+.15 air+.15 wide+.1 heavy-.1");
        T (TOrbit, "swirl+.35 fast+.08 motion+.06", 0.4f);
        T (TDistance, "far+.4 wide+.18 memory+.1 spirit+.08 dream+.08");
        T (TLSpread, "wide+.28 chaos+.12 dense+.08 swirl+.06");
        T (TRoom, "wide+.35 spirit+.2 stone+.12 far+.1 metal+.04");
        T (TEarly, "stone+.25 metal+.12 glass+.12 wood+.08 wide+.06 air-.08 organic-.04");
        T (TLate, "wide+.28 spirit+.22 dream+.12 far+.12 wet+.1 drone+.1");
        T (TRDecay, "wide+.28 spirit+.22 drone+.18 stone+.12 wet+.08 fast-.15 pulse-.08");
        T (TYaw, "side+.3 swirl+.1", 0.5f);
        T (TSTilt, "rise+.3 heavy-.1", 0.5f);
        // ---- engines: what the axes evoke on top of explicit word affinities
        static const char* E[kEngines] = {
            "drone+.15 warm+.12 human+.08 chaos-.08 rough-.08",                 // harmonic
            "dream+.25 far+.15 wet+.1 memory+.1 glitch+.05 spirit+.05",         // phantom
            "glass+.35 bright+.15 metal+.1 warm-.08",                           // partials
            "wet+.25 rough+.1 air+.1 dense+.08 chaos+.08",                      // grains
            "memory+.35 repeat+.1 human+.05",                                   // mosaic
            "tension+.15 bright+.08 glass+.08 drone+.08 heavy-.08",             // ear tones
            "wood+.18 drone+.12 spirit+.12 warm+.08",                           // strings
            "human+.45 organic+.08",                                            // voice
            "noise+.35 chaos+.25 rough+.1 tension+.08",                         // gendy
            "machine+.3 repeat+.12 chaos-.05",                                  // table
            "glitch+.35 memory+.18 repeat+.08 rough+.05",                       // tape
            "metal+.25 glass+.18 spirit+.1 stone+.08",                          // modal
            "pulse+.25 organic+.15 wood+.08 heavy+.08 loud+.08",                // membrane
            "metal+.15 machine+.15 noise+.08 bright+.08",                       // fm
            "drone+.22 wood+.18 warm+.08 joy-.12",                              // bowed
            "swirl+.18 motion+.12 wet+.08 organic+.08 stone+.05",               // scanned
            "pulse+.3 fast+.1 noise+.08",                                       // pulsar
            "organic+.2 chaos+.18 dense+.18 motion+.08 air+.08",                // swarm
            // 1.3 (kept under the 1.1 engines' strongest evocations, so the words' old choices stand)
            "human+.3 organic+.12 air+.05 machine-.08",                         // tract
            "wood+.22 warm+.1 air+.1 human+.05",                                // reed
            "air+.3 wood+.1 bright+.06 spirit+.06 heavy-.08",                   // flute
            "metal+.18 glass+.12 noise+.1 spirit+.1 wet+.05",                   // resonators
            "chaos+.22 swirl+.18 motion+.1 machine+.05",                        // lorenz
            "chaos+.2 machine+.18 noise+.08 glitch+.06",                        // chua
            "swirl+.25 chaos+.12 drone+.08 wide+.05",                           // rossler
            "human+.15 memory+.2 repeat+.08",                                   // psola
            "memory+.15 dense+.12 far+.1 dream+.08",                            // dictionary
            "human+.18 pulse+.12 glass+.06 spirit+.08",                         // fof
            "rise+.2 motion+.15 air+.1 fast+.08",                               // glissons
            "pulse+.18 metal+.12 bright+.08 glass+.06",                         // trainlets
            "dense+.15 wet+.1 air+.1 chaos+.06 swirl+.06",                      // grainlets
            "glitch+.25 machine+.12 rough+.12 repeat+.06",                      // wavesets
            "glass+.15 metal+.12 tension+.1 noise+.06 far+.05" };               // reverse quell
        for (int e = 0; e < kEngines; ++e) parse (engine[(size_t) e], E[e]);
        static const char* O[kOpts] = {
            "dense+.1 machine+.1 repeat+.05",                 // stack
            "motion+.2 dream+.15 swirl+.15",                  // morph
            "wet+.15 dense+.15 organic+.1 drone+.1",          // merge
            "human+.15 memory+.1 rough+.1",                   // imprint
            "motion-.15 human+.1 sleep+.05",                  // hand
            "dream+.2 chaos+.1 memory+.1",                    // network
            "far+.15 spirit+.15 rise+.1 bright+.05",          // stars
            "pulse+.2 repeat+.2 swirl+.1",                    // lfo
            "memory+.15 human+.05 chaos-.1",                  // gru
            "wet+.2 chaos+.15 swirl+.05",                     // reservoir
            "dream+.2 dense+.1",                              // both
            "motion-.2 sleep+.1",                             // point
            "repeat+.2 swirl+.2",                             // ring
            "motion+.2 far+.1 fast+.05",                      // path
            "dream+.15 spirit+.05 memory+.05",                // latent
            "metal+.1 wood+.1 glass+.1 stone+.1 rough+.1",    // timbre
            "joy+.05 glass+.05 bright+.05",                   // chroma
            "loud+.15 pulse+.15",                             // loudness
            "human+.1 dream-.1",                              // input pitch
            "dream+.15 chaos+.1",                             // network pitch
            "motion+.25 fast+.2 far+.12 sleep-.15" };         // autopilot (score < 0 turns it off)
        for (int o = 0; o < kOpts; ++o) { parse (option[(size_t) o], O[o]); option[(size_t) o][(size_t) (kOptBase + o)] += 1.0f; }
    }
};

inline float smoothstep01 (float x) { x = std::clamp (x, 0.0f, 1.0f); return x * x * (3 - 2 * x); }
} // namespace detail

/** the name of option `o` of a choice target ("merge", "stars", "reservoir" …; engines for layer modes) */
inline const char* optionName (int t, int o)
{
    static const char* combine[] = { "stack", "morph", "merge", "imprint" }, *src[] = { "hand", "network", "stars", "lfo" }, *dream[] = { "gru", "reservoir", "both" },
                      *play[] = { "point", "ring", "path" }, *space[] = { "latent", "timbre", "chroma", "loudness" }, *pitch[] = { "input", "network" }, *onoff[] = { "off", "on" };
    if (o < 0) return "";
    if (t >= TLayerMode && t < TLayerMode + 4) return o == 18 ? "shortwave" : engineName (modeEngine (o));
    if ((t >= TLayerOn && t < TLayerOn + 4) || t == TRoute) return o < 2 ? onoff[o] : "?";
    if (t == TCombine && o < 4) return combine[o];
    if (t == TMorphSrc && o < 4) return src[o];
    if (t == TDream && o < 3) return dream[o];
    if (t == TPlayback && o < 3) return play[o];
    if (t == TSpace && o < 4) return space[o];
    if (t == TPitchSrc && o < 2) return pitch[o];
    return "?";
}

inline const char* targetLabel (int t)
{
    for (auto& d : detail::targetDefs()) if (d.target == t) return d.label;
    return "?";
}

//==============================================================================
enum class WordKind : uint8_t { Stop, Known, Unknown, Number, Modifier, Negator };

struct Word
{
    std::string text, lemma;          // as written (lowercase, folded) / what it was understood as
    int byteBegin = 0, byteEnd = 0, charBegin = 0, charEnd = 0;
    int sentence = 0;
    WordKind kind = WordKind::Stop;
    bool negated = false;             // flipped by not / no / never / without / un- / -less …
    float gain = 1;                   // intensifier / diminisher multiplier that reached it
    double number = 0;                // for numbers
    int entry = -1;                   // lexicon entry (or -1)
};

struct Compiled
{
    std::vector<Word> words;
    std::vector<std::array<int, 2>> sentences;   // [first word, last word + 1)
    std::vector<float> vec;                      // words.size() * kD, sign / gain applied
    std::vector<float> content;                  // per word: how much it counts toward the normaliser
    std::vector<float> repLocal, repGlobal;      // repetition weights (reading / whole text)
    Vec whole {}; float wholeN = 0;              // whole-text sums
    std::vector<ParamInfo> params;
    std::vector<int> target;                     // per param: Target or -1
    int nKnown = 0, nUnknown = 0, nContent = 0;
    uint64_t serial = 0;
    const detail::Rows* rows = nullptr;

    int size() const { return (int) words.size(); }
    const float* wordVec (int i) const { return vec.data() + (size_t) i * kD; }
    int wordAt (double position) const
    {
        if (words.empty()) return -1;
        return std::clamp ((int) std::floor (std::max (0.0, position)), 0, (int) words.size() - 1);
    }
    int sentenceOf (int w) const { return w >= 0 && w < (int) words.size() ? words[(size_t) w].sentence : -1; }
    /** fraction of content words the lexicon understood */
    float knownFraction() const { return nContent > 0 ? (float) nKnown / (float) nContent : 1.0f; }
};

//==============================================================================
/** caller-owned state for hysteresis (one per reader; reset() when a new Compiled arrives). POD, realtime-safe. */
struct EvalState
{
    static constexpr int kMaxParams = 512;
    uint64_t serial = 0;
    std::array<int16_t, kMaxParams> held {};
    std::array<int8_t, 4> layerEngine {};
    std::array<int8_t, 4> layerOn {};
    EvalState() { reset(); }
    void reset() { serial = 0; held.fill (-1); layerEngine.fill (-1); layerOn.fill (-1); }
};

// (1.3 words) an optional adjustment of word meanings applied while compiling (the personal lexicon, words/Personal.h):
// gets the lexicon entry (or -1) and the lemma, changes `v` and returns true when it knows the word. The built-in
// lexicon itself is never changed.
struct MeaningOverlay
{
    virtual ~MeaningOverlay() = default;
    virtual bool adjust (int entry, const std::string& lemma, Vec& v) const = 0;
};

namespace detail
{
inline uint64_t nextSerial() { static std::atomic<uint64_t> s { 1 }; return s++; }

inline bool isConj (std::string_view w) { return w == "and" || w == "or" || w == "nor" || w == "&"; }
} // namespace detail

/** text -> Compiled. `params` is the host's parameter list (ids as in layout(); kinds; choice counts; defaults). */
inline std::shared_ptr<const Compiled> compile (const std::string& text, const std::vector<ParamInfo>& params, const MeaningOverlay* overlay = nullptr)
{
    const auto& L = Lexicon::get();
    const auto& R = detail::Rows::get();
    auto c = std::make_shared<Compiled>();
    c->rows = &R; c->serial = detail::nextSerial(); c->params = params;
    // parameters -> targets
    c->target.assign (params.size(), -1);
    for (size_t p = 0; p < params.size(); ++p)
        for (auto& d : detail::targetDefs())
            if (params[p].id == d.id)
            {
                const bool okKind = d.kind == kFloatParam ? params[p].kind == kFloatParam : params[p].kind != kFloatParam;
                if (okKind) c->target[p] = d.target;
                break;
            }

    const auto toks = tokenize (text);
    const size_t n = toks.size();
    c->words.resize (n); c->vec.assign (n * kD, 0.0f); c->content.assign (n, 0.0f); c->repLocal.assign (n, 1.0f); c->repGlobal.assign (n, 1.0f);
    std::vector<uint64_t> key (n, 0);
    std::unordered_map<std::string, Resolved> cache;
    std::unordered_map<uint64_t, int> seen;

    int sentence = 0; float pendingGain = 1; int gainLeft = 0;
    bool negActive = false; int negLeft = 0; bool chainArmed = false, chainPending = false;
    for (size_t i = 0; i < n; ++i)
    {
        const Token& t = toks[i];
        Word& w = c->words[i];
        w.text = t.text; w.lemma = t.text; w.byteBegin = t.byteBegin; w.byteEnd = t.byteEnd; w.charBegin = t.charBegin; w.charEnd = t.charEnd; w.sentence = sentence;
        const std::string bare = bareWord (t.text);
        float* v = c->vec.data() + i * kD;
        const std::string nextBare = i + 1 < n ? bareWord (toks[i + 1].text) : std::string();
        bool isContent = false;
        if (t.isNumber || numberWord (bare) > 0)
        {
            w.kind = WordKind::Number; w.number = t.isNumber ? t.number : numberWord (bare);
            const double num = w.number >= 0.5 ? std::round (w.number) : 0;
            if (num >= 1 && num <= 16) { v[kNumTarget] = (float) ((num - 1) / 15.0); v[kNumWeight] = 1; }
            w.lemma = std::to_string ((long long) std::llround (w.number));
        }
        else if (isNegator (t.text) || isNegator (bare))
        {
            w.kind = WordKind::Negator; negActive = true; negLeft = 3; chainArmed = chainPending = false;
        }
        else if (float g = modifierGain (bare); g > 0)
        {
            w.kind = WordKind::Modifier; w.gain = g;
            pendingGain = std::clamp (pendingGain * g, 0.25f, 2.6f); gainLeft = 3;
        }
        else if ((bare == "bit" || bare == "little" || bare == "lot") && i > 0 && bareWord (toks[i - 1].text) == "a")
        {
            w.kind = WordKind::Modifier; w.gain = bare == "lot" ? 1.3f : 0.5f;
            pendingGain = std::clamp (pendingGain * w.gain, 0.25f, 2.6f); gainLeft = 3;
        }
        else if ((bare == "kind" || bare == "sort") && nextBare == "of")
        {
            w.kind = WordKind::Modifier; w.gain = 0.6f; pendingGain = std::clamp (pendingGain * 0.6f, 0.25f, 2.6f); gainLeft = 3;
        }
        else if (isStopWord (bare) || isStopWord (t.text))
        {
            w.kind = WordKind::Stop;
            if (chainArmed && detail::isConj (bare)) chainPending = true;
        }
        else
        {
            auto it = cache.find (t.text);
            if (it == cache.end()) it = cache.emplace (t.text, resolve (t.text)).first;
            const Resolved& r = it->second;
            isContent = true; ++c->nContent;
            Vec mv {}; mv.fill (0);
            float weight = 1;
            if (r.entry >= 0)
            {
                w.kind = WordKind::Known; w.entry = r.entry; w.lemma = r.lemma; ++c->nKnown;
                mv = L.vec (r.entry);
                if (r.entry2 >= 0) { const auto& b = L.vec (r.entry2); for (int d = 0; d < kD; ++d) mv[(size_t) d] = (mv[(size_t) d] + b[(size_t) d]) * 0.7071f; }
                key[i] = (uint64_t) r.entry * 1000003ull + (uint64_t) (r.entry2 + 1);
            }
            else
            {
                w.kind = WordKind::Unknown; w.lemma = r.lemma; ++c->nUnknown;
                mv = hashVec (r.lemma); weight = 0.5f;
                key[i] = fnv1a (r.lemma) | 1ull << 63;
            }
            // (1.3 words) the personal lexicon: a word it has learned (a known word, or one the lexicon did not know) counts fully
            if (overlay && r.entry2 < 0 && overlay->adjust (r.entry, r.entry >= 0 ? L.words[(size_t) r.entry] : r.lemma, mv)) weight = 1;
            bool neg = r.negated;
            if (negActive || chainPending) { neg = ! neg; negActive = false; chainPending = false; chainArmed = true; }
            else chainArmed = false;
            w.negated = neg;
            w.gain = gainLeft > 0 ? pendingGain : 1.0f;
            pendingGain = 1; gainLeft = 0;
            if (neg)
            {
                for (int d = 0; d < kAxes; ++d) mv[(size_t) d] *= -0.7f;
                for (int d = kAxes; d < kNumTarget; ++d) mv[(size_t) d] *= -0.3f;
            }
            for (int d = 0; d < kNumTarget; ++d) v[d] = mv[(size_t) d] * w.gain;
            c->content[i] = weight * std::min (w.gain, 1.6f);
        }
        if (! isContent && w.kind != WordKind::Negator && w.kind != WordKind::Modifier)
        {
            if (negActive && --negLeft <= 0) negActive = false;
            if (gainLeft > 0 && --gainLeft <= 0) pendingGain = 1;
        }
        if (t.clauseEnd) { negActive = false; chainArmed = chainPending = false; pendingGain = 1; gainLeft = 0; }
        if (t.sentenceEnd)
        {
            const int first = c->sentences.empty() ? 0 : c->sentences.back()[1];
            c->sentences.push_back ({ first, (int) i + 1 });
            ++sentence;
        }
    }
    if (n > 0 && (c->sentences.empty() || c->sentences.back()[1] != (int) n))
        c->sentences.push_back ({ c->sentences.empty() ? 0 : c->sentences.back()[1], (int) n });

    // repetition: the k-th time a word comes back it weighs 1/sqrt(k) (whole text) or 1/sqrt(1 + recent repeats) (reading)
    for (size_t i = 0; i < n; ++i)
    {
        if (key[i] == 0) continue;
        const int k = ++seen[key[i]];
        c->repGlobal[i] = 1.0f / std::sqrt ((float) k);
        int recent = 0;
        for (size_t j = i >= 16 ? i - 16 : 0; j < i; ++j) if (key[j] == key[i]) ++recent;
        c->repLocal[i] = 1.0f / std::sqrt (1.0f + (float) recent);
    }
    c->whole.fill (0); c->wholeN = 0;
    for (size_t i = 0; i < n; ++i)
    {
        const float r = c->repGlobal[i]; const float* v = c->wordVec ((int) i);
        for (int d = 0; d < kD; ++d) c->whole[(size_t) d] += r * v[d];
        c->wholeN += r * c->content[i];
    }
    return c;
}

//==============================================================================
namespace detail
{
/** reading weight of a word `d` words behind the cursor (d < 0: the word about to be read, fading in) */
inline float readWeight (double d, float window)
{
    if (d < -1.0 || d > (double) window) return 0.0f;
    if (d < 0.0) return smoothstep01 ((float) (d + 1.0));
    return 0.5f + 0.5f * std::cos ((float) (3.14159265358979 * d / window));
}

/** sum of weighted word vectors around a position (or the whole text when position < 0); returns the normaliser */
inline float gather (const Compiled& c, double position, float window, float* A)
{
    std::fill (A, A + kD, 0.0f);
    if (position < 0)
    {
        std::copy (c.whole.begin(), c.whole.end(), A);
        return c.wholeN;
    }
    const int n = c.size();
    if (n == 0) return 0.0f;
    const int lo = std::max (0, (int) std::floor (position - window)), hi = std::min (n - 1, (int) std::floor (position) + 1);
    float N = 0;
    for (int i = lo; i <= hi; ++i)
    {
        const float w = readWeight (position - i, window) * c.repLocal[(size_t) i];
        if (w <= 0.0f) continue;
        const float* v = c.wordVec (i);
        for (int d = 0; d < kD; ++d) A[d] += w * v[d];
        N += w * c.content[(size_t) i];
    }
    return N;
}

/** sums -> normalised meaning in -1..1 (number channel: [target, presence]) */
inline void normalise (const float* A, float N, float* a)
{
    const float s = 1.25f / std::sqrt (N + 2.0f);
    for (int d = 0; d < kNumTarget; ++d) a[d] = std::tanh (A[d] * s);
    a[kNumTarget] = A[kNumWeight] > 1e-6f ? A[kNumTarget] / A[kNumWeight] : 0.0f;
    a[kNumWeight] = A[kNumWeight] / (A[kNumWeight] + 1.5f);
}

inline float dot (const std::array<float, kD>& w, const float* a)
{
    float s = 0;
    for (int d = 0; d < kNumTarget; ++d) s += w[(size_t) d] * a[d];
    return s;
}

struct Choice { int pick = -1; float conf = 0; };

/** hysteresis pick among scores: switch only for a clear winner, hold the current one while it stays reasonable */
inline Choice pick (const float* s, int count, int held, float thr = 0.16f, float margin = 0.05f)
{
    int b = -1; float best = -1e9f, second = -1e9f;
    for (int o = 0; o < count; ++o)
    {
        if (s[o] > best) { second = best; best = s[o]; b = o; }
        else if (s[o] > second) second = s[o];
    }
    if (count == 1) second = 0;
    Choice r;
    if (b < 0) return r;
    if (held >= 0 && held < count)
    {
        if (s[held] >= 0.6f * thr && (b == held || best < s[held] + margin)) { r.pick = held; }
        else if (best >= thr && best - second >= 0.5f * margin) r.pick = b;
    }
    else if (best >= thr && best - second >= margin) r.pick = b;
    if (r.pick >= 0)
    {
        float s2 = -1e9f; for (int o = 0; o < count; ++o) if (o != r.pick) s2 = std::max (s2, s[o]);
        if (count == 1) s2 = 0;
        r.conf = std::clamp (s[r.pick] / 0.5f, 0.0f, 1.0f) * std::clamp ((s[r.pick] - s2) / 0.2f + 0.25f, 0.0f, 1.0f);
    }
    return r;
}

/** engine scores at a meaning vector */
inline void engineScores (const Rows& R, const float* a, float* score)
{
    for (int e = 0; e < kEngines; ++e) score[e] = a[kEngBase + e] + dot (R.engine[(size_t) e], a);
}
} // namespace detail

/** realtime-safe evaluation. offsets / choiceOverride have params.size() entries; axesOut kAxes (may be null); confidence
    params.size() (may be null); state (may be null) adds hysteresis. position < 0: the whole text at once. */
inline void evaluate (const Compiled& c, double position, float window, float influence, float* offsets, int* choiceOverride, float* axesOut,
                      float* confidence = nullptr, EvalState* state = nullptr)
{
    const size_t np = c.params.size();
    for (size_t p = 0; p < np; ++p) { if (offsets) offsets[p] = 0; if (choiceOverride) choiceOverride[p] = -1; if (confidence) confidence[p] = 0; }
    if (axesOut) std::fill (axesOut, axesOut + kAxes, 0.0f);
    if (c.rows == nullptr || c.words.empty()) return;
    const auto& R = *c.rows;
    if (state && state->serial != c.serial) { state->reset(); state->serial = c.serial; }
    window = std::clamp (window, 1.0f, 128.0f);
    influence = std::clamp (influence, 0.0f, 1.5f);
    const bool whole = position < 0;
    if (! whole) position = std::min (position, (double) c.size() - 1.0 + 0.999);

    float A[kD], a[kD], aq[kD], as[kD];
    const float N = detail::gather (c, position, window, A);
    detail::normalise (A, N, a);
    float Nq = N;
    // choices see whole words (they change at word boundaries); layer engines see whole sentences
    if (whole) { std::copy (a, a + kD, aq); std::copy (a, a + kD, as); }
    else
    {
        const int q = c.wordAt (position);
        Nq = detail::gather (c, (double) q, window, A);
        detail::normalise (A, Nq, aq);
        const int s = c.sentenceOf (q);
        const int sEnd = c.sentences[(size_t) std::clamp (s, 0, (int) c.sentences.size() - 1)][1] - 1;
        detail::normalise (A, detail::gather (c, (double) sEnd, std::max (window, (float) (sEnd - c.sentences[(size_t) s][0] + 1)), A), as);
    }
    if (axesOut) std::copy (a, a + kAxes, axesOut);
    const float gain = 1.3f * influence;
    auto shape = [] (float raw, float cap) { return cap * std::tanh (raw / cap); };

    // ---- layers: rank engines by how strongly the sentence evokes them
    float es[kEngines]; detail::engineScores (R, as, es);
    int order[kEngines]; for (int e = 0; e < kEngines; ++e) order[e] = e;
    std::sort (order, order + kEngines, [&] (int x, int y) { return es[x] > es[y] || (es[x] == es[y] && x < y); });
    int layerEng[4] = { -1, -1, -1, -1 }; bool layerOn[4] = { false, false, false, false }; float layerConf[4] = { 0, 0, 0, 0 };
    {
        bool used[kEngines] = {};
        const float top = std::max (es[order[0]], 0.0f);
        int r = 0;
        for (int k = 0; k < 4; ++k)
        {
            while (r < kEngines && used[order[r]]) ++r;
            int cand = r < kEngines ? order[r] : -1;
            if (state && state->layerEngine[(size_t) k] >= 0)
            {
                const int h = state->layerEngine[(size_t) k];
                if (! used[h] && cand >= 0 && es[h] >= es[cand] - 0.06f) cand = h;
            }
            if (cand < 0) break;
            used[cand] = true;
            const float s = es[cand] * influence;
            const bool wasOn = state && state->layerOn[(size_t) k] == 1;
            const float thr = (k == 0 ? 0.14f : 0.3f) * (wasOn ? 0.8f : 1.0f);
            layerOn[k] = s >= thr && (k == 0 || es[cand] >= (wasOn ? 0.5f : 0.6f) * top);
            layerEng[k] = cand;
            layerConf[k] = std::clamp (s / 0.6f, 0.0f, 1.0f);
        }
        if (state) for (int k = 0; k < 4; ++k) { state->layerEngine[(size_t) k] = (int8_t) (layerOn[k] ? layerEng[k] : -1); state->layerOn[(size_t) k] = (int8_t) (layerOn[k] ? 1 : 0); }
    }
    const bool speaking = Nq > 0.5f && influence > 0.05f;     // enough meaning in view (whole words) to override choices
    const float presence = N / (N + 1.0f);                    // continuous: how much the text is saying here
    // layer levels follow the k-th strongest engine evocation at the reading position: continuous (the k-th largest of
    // continuous scores), so levels glide even when the engines themselves switch at a sentence boundary
    float rankScore[4] = { 0, 0, 0, 0 };
    {
        float ec[kEngines]; detail::engineScores (R, a, ec);
        std::partial_sort (ec, ec + 4, ec + kEngines, [] (float x, float y) { return x > y; });
        for (int k = 0; k < 4; ++k) rankScore[k] = ec[k];
    }

    // ---- option scores at the word boundary
    float os[kOpts];
    for (int o = 0; o < kOpts; ++o) os[o] = detail::dot (R.option[(size_t) o], aq) * influence;

    for (size_t p = 0; p < np; ++p)
    {
        const int t = c.target[p];
        if (t < 0) continue;
        const ParamInfo& info = c.params[p];
        const int held = state && p < (size_t) EvalState::kMaxParams ? state->held[p] : -1;
        detail::Choice ch;
        if (t >= TLayerOn && t < TLayerOn + 4)
        {
            const int k = t - TLayerOn;
            if (speaking && (layerOn[k] || k > 0)) { ch.pick = layerOn[k] ? 1 : 0; ch.conf = layerOn[k] ? layerConf[k] : 0.5f; }
        }
        else if (t >= TLayerMode && t < TLayerMode + 4)
        {
            const int k = t - TLayerMode;
            if (speaking && layerOn[k] && layerEng[k] >= 0 && engineMode (layerEng[k]) < std::max (1, info.nChoices)) { ch.pick = engineMode (layerEng[k]); ch.conf = layerConf[k]; }
        }
        else if (t >= TLayerLevel && t < TLayerLevel + 4)
        {
            const int k = t - TLayerLevel;
            const float raw = detail::dot (R.target[(size_t) t].w, a) + presence * 0.35f * (rankScore[k] - 0.35f);
            float off = shape (gain * raw, R.target[(size_t) t].cap);
            if (k == 0) off = std::max (off, -0.25f);
            if (offsets) offsets[p] = off;
            continue;
        }
        else if (t == TCombine) ch = detail::pick (os + OStack, 4, held);
        else if (t == TMorphSrc) ch = detail::pick (os + OHand, 4, held);
        else if (t == TDream) ch = detail::pick (os + OGru, 3, held);
        else if (t == TPlayback) ch = detail::pick (os + OPoint, 3, held);
        else if (t == TSpace) ch = detail::pick (os + OLatent, 4, held);
        else if (t == TPitchSrc) ch = detail::pick (os + OInput, 2, held);
        else if (t == TRoute)
        {
            const float s = os[OAutopilot];
            const bool on = held == 1 ? s > 0.1f : s > 0.2f;
            const bool off = held == 0 ? s < -0.08f : s < -0.15f;
            if (on) { ch.pick = 1; ch.conf = std::clamp (s / 0.5f, 0.0f, 1.0f); }
            else if (off) { ch.pick = 0; ch.conf = std::clamp (-s / 0.4f, 0.0f, 1.0f); }
        }
        else
        {
            float raw = detail::dot (R.target[(size_t) t].w, a);
            float off = shape (gain * raw, R.target[(size_t) t].cap);
            if (t == TRing && a[kNumWeight] > 0)
                off = std::clamp (off * (1 - a[kNumWeight]) + a[kNumWeight] * influence * (a[kNumTarget] - info.defaultNorm), -0.6f, 0.6f);
            if (offsets) offsets[p] = off;
            continue;
        }
        if (ch.pick >= (info.kind == kBoolParam ? 2 : std::max (1, info.nChoices))) ch.pick = -1;
        if (choiceOverride) choiceOverride[p] = ch.pick;
        if (confidence) confidence[p] = ch.pick >= 0 ? ch.conf : 0.0f;
        if (state && p < (size_t) EvalState::kMaxParams) state->held[p] = (int16_t) ch.pick;
    }
}

//==============================================================================
// UI helpers (message thread; these allocate)

/** strongest axes of an axes vector, by magnitude */
inline std::vector<std::pair<int, float>> topAxes (const float* axes, int n)
{
    std::vector<std::pair<int, float>> v;
    for (int a = 0; a < kAxes; ++a) v.push_back ({ a, axes[a] });
    std::sort (v.begin(), v.end(), [] (auto& x, auto& y) { return std::abs (x.second) > std::abs (y.second); });
    if ((int) v.size() > n) v.resize ((size_t) std::max (0, n));
    return v;
}

struct Push
{
    int param = -1;                    // index into the ParamInfo list
    std::string id, label;
    float offset = 0;                  // float params
    int choice = -1;                   // choice / bool params (override)
    std::vector<std::string> because;  // the words that push it most
    std::string text;                  // "nebula +0.31 ← fog, cathedral, corridor"
};

/** the parameters the text pushes hardest at a position, with the words responsible */
inline std::vector<Push> topPushes (const Compiled& c, double position, float window, float influence, int n = 6, const std::vector<bool>* skip = nullptr)
{
    std::vector<Push> out;
    const size_t np = c.params.size();
    if (np == 0 || c.words.empty() || c.rows == nullptr) return out;
    std::vector<float> off (np), conf (np); std::vector<int> ch (np);
    evaluate (c, position, window, influence, off.data(), ch.data(), nullptr, conf.data(), nullptr);
    const auto& R = *c.rows;
    std::vector<std::pair<float, size_t>> rank;
    for (size_t p = 0; p < np; ++p)
    {
        if (c.target[p] < 0) continue;
        if (skip && p < skip->size() && (*skip)[p]) continue;   // (parameters the words are told to leave alone)
        const int t = c.target[p];
        if (t >= TLayerOn && t < TLayerOn + 4) continue;   // the engine line says it
        const float m = c.params[p].kind == kFloatParam ? std::abs (off[p]) : (ch[p] >= 0 ? 0.12f + 0.3f * conf[p] : 0.0f);
        if (m > 0.02f) rank.push_back ({ m, p });
    }
    std::sort (rank.begin(), rank.end(), [] (auto& x, auto& y) { return x.first > y.first; });
    if ((int) rank.size() > n) rank.resize ((size_t) n);
    window = std::clamp (window, 1.0f, 128.0f);
    const int lo = position < 0 ? 0 : std::max (0, (int) std::floor (position - window));
    const int hi = position < 0 ? c.size() - 1 : std::min (c.size() - 1, (int) std::floor (position) + 1);
    for (auto& [m, p] : rank)
    {
        Push u; u.param = (int) p; u.id = c.params[p].id; const int t = c.target[p]; u.label = targetLabel (t);
        // what a word contributes to this parameter
        std::array<float, kD> row {}; float sign = 1;
        if (c.params[p].kind == kFloatParam) { row = R.target[(size_t) t].w; u.offset = off[p]; sign = off[p] >= 0 ? 1.0f : -1.0f; }
        else
        {
            u.choice = ch[p];
            if (t >= TLayerOn && t < TLayerOn + 4) { row.fill (0); }
            auto optRow = [&] (int base) { if (ch[p] >= 0) row = R.option[(size_t) (base + ch[p])]; };
            if (t >= TLayerMode && t < TLayerMode + 4 && ch[p] >= 0 && modeEngine (ch[p]) >= 0) { const int e = modeEngine (ch[p]); row = R.engine[(size_t) e]; row[(size_t) (kEngBase + e)] += 1; }
            else if (t == TCombine) optRow (OStack); else if (t == TMorphSrc) optRow (OHand); else if (t == TDream) optRow (OGru);
            else if (t == TPlayback) optRow (OPoint); else if (t == TSpace) optRow (OLatent); else if (t == TPitchSrc) optRow (OInput);
            else if (t == TRoute) { row = R.option[OAutopilot]; sign = ch[p] == 1 ? 1.0f : -1.0f; }
        }
        std::vector<std::pair<float, std::string>> contrib;
        for (int i = lo; i <= hi; ++i)
        {
            const Word& w = c.words[(size_t) i];
            if (w.kind != WordKind::Known && w.kind != WordKind::Unknown) continue;
            const float wt = position < 0 ? c.repGlobal[(size_t) i] : detail::readWeight (position - i, window) * c.repLocal[(size_t) i];
            if (wt <= 0) continue;
            const float v = wt * detail::dot (row, c.wordVec (i)) * sign;
            if (v <= 0.01f) continue;
            const std::string name = (w.negated ? "not " : "") + w.lemma;
            auto it = std::find_if (contrib.begin(), contrib.end(), [&] (auto& x) { return x.second == name; });
            if (it == contrib.end()) contrib.push_back ({ v, name }); else it->first += v;
        }
        std::sort (contrib.begin(), contrib.end(), [] (auto& x, auto& y) { return x.first > y.first; });
        for (size_t k = 0; k < contrib.size() && k < 3; ++k) u.because.push_back (contrib[k].second);
        char buf[64];
        if (c.params[p].kind == kFloatParam) std::snprintf (buf, sizeof buf, "%s %+.2f", u.label.c_str(), u.offset);
        else if (c.params[p].kind == kBoolParam) std::snprintf (buf, sizeof buf, "%s %s", u.label.c_str(), u.choice == 1 ? "on" : "off");
        else std::snprintf (buf, sizeof buf, "%s: %s", u.label.c_str(), optionName (t, u.choice));
        u.text = buf;
        if (! u.because.empty())
        {
            u.text += " \xe2\x86\x90 ";
            for (size_t k = 0; k < u.because.size(); ++k) u.text += (k ? ", " : "") + u.because[k];
        }
        out.push_back (std::move (u));
    }
    return out;
}

/** "dark, vast, dreaming" — the strongest poles of an axes vector, for display */
inline std::string describeAxes (const float* axes, int n = 3)
{
    std::string s;
    for (auto& [a, v] : topAxes (axes, n))
    {
        if (std::abs (v) < 0.05f) break;
        std::string poles = axisPoles (a);
        const auto slash = poles.find (" / ");
        std::string name = v >= 0 || slash == std::string::npos ? poles.substr (0, slash) : poles.substr (slash + 3);
        if (v < 0 && slash == std::string::npos) name = "not " + name;
        s += (s.empty() ? "" : ", ") + name;
    }
    return s;
}
} // namespace ns::words
