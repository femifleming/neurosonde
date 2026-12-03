// Patch-notes word engine (Source/words): lexicon, lemmatiser, negation / intensifiers / numbers, the
// parameter mapping, reading mode, realtime safety, determinism and speed.
//   clang++ -std=c++20 -O2 -Wall -I Source tests/WordsCheck.cpp -o /tmp/wordscheck && /tmp/wordscheck
// The journal-coverage part reads the user's two journals from $NS_JOURNAL_DIR ((skipped when unset)
// location) and is skipped when they are not there.
#include "words/Story.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <new>
#include <sstream>

static std::atomic<long> gAllocs { 0 };
void* operator new (std::size_t n) { ++gAllocs; if (void* p = std::malloc (n ? n : 1)) return p; throw std::bad_alloc(); }
void* operator new[] (std::size_t n) { ++gAllocs; if (void* p = std::malloc (n ? n : 1)) return p; throw std::bad_alloc(); }
void operator delete (void* p) noexcept { std::free (p); }
void operator delete[] (void* p) noexcept { std::free (p); }
void operator delete (void* p, std::size_t) noexcept { std::free (p); }
void operator delete[] (void* p, std::size_t) noexcept { std::free (p); }

using namespace ns::words;
static int fails = 0;
#define CHECK(c, ...) do { std::printf ((c) ? "  ok   " : "  FAIL "); std::printf (__VA_ARGS__); std::printf ("\n"); if (! (c)) ++fails; } while (0)

// the plug-in's parameter list (Processor::layout(), spatial build), plus ids the words must never touch
static std::vector<ParamInfo> pluginParams()
{
    std::vector<ParamInfo> P;
    auto f = [&] (const char* id, float lo, float hi, float def, float skew = 1) { P.push_back ({ id, kFloatParam, 0, std::pow ((def - lo) / (hi - lo), skew) }); };
    auto c = [&] (const char* id, int n, int def) { P.push_back ({ id, kChoiceParam, n, n > 1 ? (float) def / (float) (n - 1) : 0 }); };
    auto b = [&] (const char* id, bool def) { P.push_back ({ id, kBoolParam, 2, def ? 1.0f : 0.0f }); };
    const int defModes[4] = { 0, 3, 6, 1 };
    for (int k = 0; k < 4; ++k)
    {
        const std::string l = "l" + std::to_string (k + 1);
        b ((l + "on").c_str(), k == 0); c ((l + "mode").c_str(), 18, defModes[k]);
        f ((l + "level").c_str(), 0, 1.5f, 1); f ((l + "pan").c_str(), -1, 1, 0); f ((l + "char").c_str(), 0, 1, 0.3f);
    }
    c ("combine", 4, 1); f ("morph", 0, 1, 0); c ("morphsrc", 4, 0); f ("morphrate", 0.005f, 2, 0.05f, 0.3f); f ("lucid", 0, 1, 0.7f);
    f ("temp", 0, 2, 0.5f); f ("drift", 0, 1, 0.1f); c ("dream", 3, 0); f ("gravity", 0, 1, 0); f ("probex", 0, 1, 0.5f); f ("probey", 0, 1, 0.5f);
    b ("route", false); f ("routespeed", 0.5f, 60, 4, 0.4f); c ("learnmode", 2, 0); f ("epochs", 2, 200, 40, 0.5f); b ("listen", true);
    f ("plastic", 0, 2, 1); f ("sleep", 0, 1, 0.25f); f ("betamax", 0.01f, 1, 0.2f, 0.4f); f ("gate", -90, -20, -58); f ("ingain", -24, 24, 0);
    f ("mix", 0, 1, 1); f ("out", -36, 12, 0); f ("ceiling", -12, 0, -1); c ("limiter", 2, 0); b ("autogain", false); b ("match", true);
    f ("transpose", -24, 24, 0); c ("pitchsrc", 2, 0); f ("grainsize", 10, 1000, 120, 0.4f); f ("spray", 0, 1, 0.3f); f ("focus", 0.5f, 40, 6, 0.4f);
    c ("space", 4, 0); c ("playback", 3, 2); f ("ring", 1, 16, 6); f ("pitchfollow", 0, 1, 0.5f); f ("imprint", 0, 1, 0); f ("tilt", -1, 1, 0);
    f ("notesinf", 0, 1.5f, 0.6f); f ("width", 0, 1.5f, 0.7f); f ("spin", 0, 1, 0); f ("nebula", 0, 1, 0.25f); f ("decay", 0, 1, 0.6f); f ("learnwidth", 0, 1, 0);
    c ("sformat", 6, 1); c ("sorder", 7, 2); f ("follow", 0, 1, 0.7f); f ("span", 0, 1, 0.75f); f ("elev", 0, 1, 0.5f); f ("orbit", -12, 12, 0);
    f ("distance", 0.5f, 12, 2, 0.5f); f ("lspread", 0, 1, 0.35f); f ("room", 0.3f, 3, 1, 0.6f); f ("early", 0, 1, 0.35f); f ("late", 0, 1, 0.3f);
    f ("rdecay", 0, 1, 0.6f); f ("yaw", -180, 180, 0); f ("stilt", -90, 90, 0);
    // the plug-in's own preset-morph / timeline / radio / notes-reading controls (hypothetical ids)
    f ("pmamount", 0, 1, 0); c ("pmslot", 8, 0); f ("tlpos", 0, 1, 0); b ("tlplay", false); f ("rdmix", 0, 1, 0); c ("rdband", 3, 0); f ("nrwpm", 30, 400, 120); b ("nrread", false);
    return P;
}
static const std::vector<ParamInfo> PARAMS = pluginParams();
static int pidx (const std::string& id) { for (size_t i = 0; i < PARAMS.size(); ++i) if (PARAMS[i].id == id) return (int) i; return -1; }
// never steered by the words, whatever the text: learning, the format, safety (ceiling, limiter), the words' own influence,
// the transports. (Input gain, output, dry / wet, reading speed, the preset morph, the radio level ... ARE mapped now, and the
// processor holds them back unless "reach every page": tested in NeuroTest.)
static const char* NEVER[] = { "learnmode", "epochs", "listen", "plastic", "sleep", "betamax", "gate", "ceiling", "limiter", "autogain",
                               "match", "notesinf", "sformat", "sorder", "pmamount", "pmslot", "tlpos", "tlplay", "rdmix", "rdband", "nrread" };

struct Out { std::vector<float> off, conf, axes; std::vector<int> ch; };
static Out eval (const Compiled& c, double pos = -1, float window = 12, float influence = 1, EvalState* st = nullptr)
{
    Out o; o.off.resize (PARAMS.size()); o.conf.resize (PARAMS.size()); o.ch.resize (PARAMS.size()); o.axes.resize (kAxes);
    evaluate (c, pos, window, influence, o.off.data(), o.ch.data(), o.axes.data(), o.conf.data(), st);
    return o;
}
static Out evalText (const std::string& s) { auto c = compile (s, PARAMS); return eval (*c); }
static float off (const Out& o, const char* id) { return o.off[(size_t) pidx (id)]; }
static int ch (const Out& o, const char* id) { return o.ch[(size_t) pidx (id)]; }
static float ax (const Out& o, int a) { return o.axes[(size_t) a]; }
static std::string readFile (const std::string& p) { std::ifstream f (p); if (! f) return {}; std::stringstream s; s << f.rdbuf(); return s.str(); }
static bool resolvesTo (const char* w, const char* lemma, bool negated = false)
{
    auto r = resolve (w);
    return r.entry >= 0 && r.lemma.find (lemma) != std::string::npos && r.negated == negated;
}
static std::vector<int> layerEngines (const Out& o)
{
    std::vector<int> v;
    for (int k = 1; k <= 4; ++k) { const std::string l = "l" + std::to_string (k); if (ch (o, (l + "on").c_str()) == 1 || (k == 1 && ch (o, "l1mode") >= 0)) v.push_back (ch (o, (l + "mode").c_str())); }
    return v;
}
static bool hasEngine (const Out& o, int e, int within = 2) { auto v = layerEngines (o); for (int k = 0; k < (int) v.size() && k < within; ++k) if (v[(size_t) k] == e) return true; return false; }
static std::string engines (const Out& o) { std::string s; for (int e : layerEngines (o)) s += std::string (s.empty() ? "" : ", ") + (e >= 0 ? engineName (e) : "-"); return s; }
enum { HARMONIC, PHANTOM, PARTIALS, GRAINS, MOSAIC, EARTONES, STRINGS, VOICE, GENDY, TABLE, TAPE, MODAL, MEMBRANE, FM, BOWED, SCANNED, PULSAR, SWARM };

#include "WordsCheck13.h"   // (1.3 words) outside text, the personal lexicon, describe

int main()
{
    std::printf ("lexicon\n");
    const auto& L = Lexicon::get();
    CHECK (L.errors.empty(), "lexicon specs parse cleanly %s", L.errors.c_str());
    CHECK (detail::Rows::get().errors.empty(), "mapping rows parse cleanly %s", detail::Rows::get().errors.c_str());
    CHECK (L.size() >= 2500, "%d headwords (>= 2500), %d semantic fields", L.size(), L.nFields);
    {
        int empty = 0; for (int e = 0; e < L.size(); ++e) { float m = 0; for (int d = 0; d < kNumTarget; ++d) m = std::max (m, std::abs (L.vec (e)[(size_t) d])); if (m < 0.05f) ++empty; }
        CHECK (empty == 0, "every headword means something (%d near-empty)", empty);
    }

    std::printf ("journal coverage\n");
    {
        const char* env = std::getenv ("NS_JOURNAL_DIR");
        const std::string dir = env ? env : "";   // NS_JOURNAL_DIR: a folder with the two journal text files (not in the repo)
        bool any = false;
        for (const char* name : { "journal-log.txt", "journal-dream.txt" })
        {
            const std::string txt = readFile (dir + "/" + name);
            if (txt.empty()) { std::printf ("  skip  %s not found (set NS_JOURNAL_DIR)\n", name); continue; }
            any = true;
            auto c = compile (txt, PARAMS);
            std::map<std::string, int> unk;
            for (auto& w : c->words) if (w.kind == WordKind::Unknown) unk[w.lemma]++;
            std::string list; for (auto& [w, n] : unk) list += w + " ";
            CHECK (c->knownFraction() >= 0.98f, "%s: %d content tokens, %.2f%% known %s", name, c->nContent, 100.0 * c->knownFraction(), list.substr (0, 300).c_str());
        }
        if (! any) std::printf ("  skip  journals not available\n");
    }

    std::printf ("tokens & lemmas\n");
    {
        auto t = tokenize ("I didn\xe2\x80\x99t see the caf\xc3\xa9 \xe2\x80\x9cglow\xe2\x80\x9d\xe2\x80\xa6 then rain");
        CHECK (t.size() == 8 && t[1].text == "didn't" && t[4].text == "cafe" && t[5].text == "glow" && t[5].sentenceEnd, "curly apostrophes, accents, quotes, ellipsis (%zu tokens)", t.size());
        CHECK (t.size() == 8 && t[4].charBegin == 17 && t[4].charEnd == 21 && t[4].byteEnd - t[4].byteBegin == 5, "char and byte ranges of a multi-byte word");
        auto u = tokenize ("8pm, grass-stained final_mix3.wav 2.5");
        CHECK (u.size() == 9 && u[0].isNumber && u[1].text == "pm" && u[3].text == "stained" && u[5].text == "mix" && u[6].isNumber && u[8].isNumber && u[8].number == 2.5, "digits/letters split, hyphens, underscores, decimals");
        CHECK (resolvesTo ("foggy", "fog") && resolvesTo ("darker", "dark") && resolvesTo ("darkness", "dark") && resolvesTo ("running", "run"), "foggy darker darkness running");
        CHECK (resolvesTo ("flew", "fly") && resolvesTo ("ran", "run") && resolvesTo ("slept", "sleep") && resolvesTo ("ate", "eat") && resolvesTo ("children", "child") && resolvesTo ("brought", "bring"), "irregulars: flew ran slept ate children brought");
        CHECK (resolvesTo ("cathedrals", "cathedral") && resolvesTo ("softly", "soft") && resolvesTo ("colorful", "color") && resolvesTo ("glittery", "glitter"), "plurals, -ly, -ful, -y");
        CHECK (resolvesTo ("uncomfortable", "comfort", true) && resolvesTo ("colorless", "color", true) && resolvesTo ("unfinished", "finish", true), "un- and -less negate");
        CHECK (resolvesTo ("soundscapes", "sound") && resolvesTo ("rainwater", "rain") && resolvesTo ("dogvoice", "voice"), "compounds");
        CHECK (resolvesTo ("sawb", "saw") && resolvesTo ("hornf", "horn") && resolvesTo ("zitherc", "zither"), "patch-code variants (sawb hornf zitherc)");
        CHECK (resolvesTo ("loooong", "long") && resolvesTo ("releif", "relief") && resolvesTo ("cacophany", "cacophony"), "stretched letters and journal typos");
        auto c = compile ("hmmm the of and xqzzt", PARAMS);
        CHECK (c->words[0].kind == WordKind::Stop && c->words[4].kind == WordKind::Unknown, "hmmm is a function word, xqzzt is unknown");
        float um = 0; for (float v : evalText ("xqzzt").axes) um = std::max (um, std::abs (v));
        CHECK (um > 0.03f && um < 0.3f, "an unknown word moves the axes a little (max %.3f)", um);
    }

    std::printf ("negation, intensity, numbers, repetition\n");
    {
        const float dark = ax (evalText ("dark"), Bright), notDark = ax (evalText ("not dark"), Bright), veryDark = ax (evalText ("very dark"), Bright);
        const float bitDark = ax (evalText ("a bit dark"), Bright), slightDark = ax (evalText ("slightly dark"), Bright);
        CHECK (dark < -0.3f && notDark > 0.15f, "dark %.2f, not dark %.2f", dark, notDark);
        CHECK (veryDark < dark - 0.05f && slightDark > dark + 0.1f && bitDark > dark + 0.1f, "very dark %.2f < dark < slightly %.2f / a bit %.2f", veryDark, slightDark, bitDark);
        auto c = compile ("not dark or cold, warm. never the rain. no friends at the party", PARAMS);
        auto neg = [&] (const char* w) { for (auto& x : c->words) if (x.text == w) return x.negated; return false; };
        CHECK (neg ("dark") && neg ("cold") && ! neg ("warm") && neg ("rain") && neg ("friends") && ! neg ("party"), "negation scope: next word, or-chains, stops at commas and after 3 words");
        auto d = compile ("I didn't sleep", PARAMS);
        CHECK (d->words[2].negated && ax (eval (*d), Sleep) < 0, "n't negates (sleep %.2f)", ax (eval (*d), Sleep));
        const float one = ax (evalText ("dark"), Bright), three = ax (evalText ("dark dark dark"), Bright), five = ax (evalText ("dark dark dark dark dark"), Bright);
        CHECK (three < one - 0.05f && three - five < one - three, "repetition strengthens with diminishing returns (%.2f %.2f %.2f)", one, three, five);
        const float ring3 = off (evalText ("three"), "ring"), ring16 = off (evalText ("16"), "ring"), ring1 = off (evalText ("one"), "ring");
        CHECK (ring16 > 0.2f && ring1 < -0.1f && ring3 < 0 && ring3 > ring1, "numbers set ring size (one %.2f, three %.2f, 16 %.2f)", ring1, ring3, ring16);
    }

    std::printf ("every steerable parameter answers to a word\n");
    {
        // id, word, expected sign (+1/-1) for floats; for choices the expected option
        struct F { const char* id; const char* text; float sign; };
        const F floats[] = {
            { "ingain", "loud thunder", 1 }, { "out", "loud fire", 1 }, { "mix", "wet distant dream", 1 }, { "nrwpm", "fast racing", 1 },
            { "l1level", "loud thunder drum", 1 }, { "l2level", "bells and drums and voices and tape", 1 }, { "l1pan", "right", 1 }, { "l2pan", "left", -1 },
            { "l3pan", "vast", 1 }, { "l4pan", "left", 1 }, { "l1char", "rough", 1 }, { "l2char", "bright", 1 }, { "l3char", "wet dream", 1 }, { "l4char", "fear", 1 },
            { "l3level", "bells and drums and voices and tape", 1 }, { "l4level", "bells and drums and voices and tape and bees", 1 },
            { "morph", "transform", 1 }, { "morphrate", "fast", 1 }, { "morphrate", "slow", -1 }, { "lucid", "sleep", 1 }, { "lucid", "chaos", -1 },
            { "temp", "static", 1 }, { "temp", "sleep", -1 }, { "drift", "rush", 1 }, { "drift", "still", -1 }, { "gravity", "heavy", 1 }, { "gravity", "float", -1 },
            { "probex", "bright", 1 }, { "probey", "rise", 1 }, { "probey", "heavy", -1 }, { "routespeed", "fast", 1 }, { "transpose", "high", 1 }, { "transpose", "deep", -1 },
            { "grainsize", "drone", 1 }, { "grainsize", "glitch", -1 }, { "spray", "random", 1 }, { "focus", "order", 1 }, { "ring", "loop", 1 },
            { "pitchfollow", "voice", 1 }, { "imprint", "imprint", 1 }, { "tilt", "bright", 1 }, { "tilt", "dark", -1 }, { "width", "vast", 1 }, { "width", "close", -1 },
            { "spin", "spinning", 1 }, { "nebula", "fog", 1 }, { "decay", "cathedral", 1 }, { "learnwidth", "memory", 1 },
            { "follow", "dream", 1 }, { "span", "wide", 1 }, { "elev", "sky", 1 }, { "orbit", "orbit", 1 }, { "distance", "distant", 1 }, { "lspread", "wide", 1 },
            { "room", "cathedral", 1 }, { "early", "concrete", 1 }, { "late", "temple", 1 }, { "rdecay", "cathedral", 1 }, { "yaw", "right", 1 }, { "stilt", "rise", 1 } };
        std::map<std::string, bool> moved;
        for (auto& x : floats)
        {
            const float v = off (evalText (x.text), x.id);
            const bool ok = v * x.sign > 0.05f;
            moved[x.id] = moved[x.id] || ok;
            if (! ok) CHECK (false, "%s should move %s by '%s' (got %+.3f)", x.id, x.sign > 0 ? "up" : "down", x.text, v);
        }
        struct C { const char* id; const char* text; int option; };
        const C choices[] = {
            { "l1on", "bells", 1 }, { "l2on", "bells and drums and voices", 1 }, { "l3on", "bells and drums and voices and tape", 1 }, { "l4on", "bells and drums and voices and tape and bees", 1 },
            { "l2on", "bell", 0 }, { "l1mode", "bells", MODAL }, { "l2mode", "bells and drums", -2 }, { "l3mode", "bells and drums and voices", -2 }, { "l4mode", "bells and drums and voices and tape and bees", -2 },
            { "combine", "merge", 2 }, { "combine", "stack of layers", 0 }, { "combine", "imprint", 3 }, { "combine", "transform", 1 },
            { "morphsrc", "stars", 2 }, { "morphsrc", "pulse", 3 }, { "morphsrc", "mind", 1 }, { "morphsrc", "hand", 0 },
            { "dream", "water", 1 }, { "dream", "memory", 0 }, { "dream", "dream", 2 },
            { "playback", "circle", 1 }, { "playback", "journey", 2 }, { "playback", "still", 0 },
            { "space", "chord", 2 }, { "space", "texture", 1 }, { "space", "loud drums", 3 }, { "space", "dream", 0 },
            { "pitchsrc", "listen", 0 }, { "pitchsrc", "surreal", 1 }, { "route", "journey", 1 }, { "route", "still", 0 } };
        for (auto& x : choices)
        {
            const int v = ch (evalText (x.text), x.id);
            const bool ok = x.option == -2 ? v >= 0 : v == x.option;
            moved[x.id] = moved[x.id] || ok;
            if (! ok) CHECK (false, "%s should be %d for '%s' (got %d)", x.id, x.option, x.text, v);
        }
        int steer = 0, hit = 0; std::string missing;
        for (size_t p = 0; p < PARAMS.size(); ++p)
        {
            bool never = false; for (auto* n : NEVER) if (PARAMS[p].id == n) never = true;
            if (never) continue;
            ++steer;
            if (moved[PARAMS[p].id]) ++hit; else missing += PARAMS[p].id + " ";
        }
        CHECK (hit == steer, "%d of %d steerable parameters move with a plausible word %s", hit, steer, missing.c_str());
        // the never-steer list stays untouched, whatever the text
        auto c = compile (readFile ("/dev/null") + "a vast cathedral of bells, mix loud output gain, sleep plastic gate timeline radio preset notes reading three", PARAMS);
        bool clean = true;
        for (double pos : { -1.0, 2.0, 7.5 })
        {
            auto o = eval (*c, pos);
            for (auto* n : NEVER) { const int i = pidx (n); if (o.off[(size_t) i] != 0 || o.ch[(size_t) i] != -1) clean = false; }
        }
        CHECK (clean, "never-steer ids (learning, ceiling, limiter, format, the words' influence, transports) always 0 / -1");
    }

    std::printf ("sentences move the sound the right way\n");
    {
        auto o = evalText ("a dark, slow, vast cathedral in the fog");
        CHECK (off (o, "tilt") < -0.1f && off (o, "drift") < -0.05f && off (o, "width") > 0.1f && off (o, "nebula") > 0.1f && off (o, "decay") > 0.1f && off (o, "room") > 0.1f,
               "dark slow vast cathedral fog: tilt %+.2f drift %+.2f width %+.2f nebula %+.2f decay %+.2f room %+.2f",
               off (o, "tilt"), off (o, "drift"), off (o, "width"), off (o, "nebula"), off (o, "decay"), off (o, "room"));
        o = evalText ("bright fast metal machine");
        CHECK (off (o, "tilt") > 0.1f && off (o, "morphrate") > 0.1f && off (o, "drift") > 0.05f && off (o, "routespeed") > 0.05f && off (o, "early") > 0.03f,
               "bright fast metal machine: tilt %+.2f morph rate %+.2f drift %+.2f autopilot speed %+.2f early %+.2f",
               off (o, "tilt"), off (o, "morphrate"), off (o, "drift"), off (o, "routespeed"), off (o, "early"));
        o = evalText ("static noise, crackle and hiss, a stochastic storm");
        CHECK (off (o, "temp") > 0.15f && off (o, "spray") > 0.1f && off (o, "lucid") < -0.05f && hasEngine (o, GENDY), "static noise storm: temp %+.2f spray %+.2f lucid %+.2f engines %s",
               off (o, "temp"), off (o, "spray"), off (o, "lucid"), engines (o).c_str());
        o = evalText ("still and asleep, calm, quiet, at rest");
        CHECK (off (o, "drift") < -0.1f && off (o, "temp") < -0.1f && off (o, "lucid") > 0.05f && off (o, "morphrate") < -0.05f, "still sleep calm: drift %+.2f temp %+.2f lucid %+.2f morph rate %+.2f",
               off (o, "drift"), off (o, "temp"), off (o, "lucid"), off (o, "morphrate"));
        o = evalText ("the river runs into the sea under the rain");
        CHECK ((hasEngine (o, GRAINS) || hasEngine (o, PHANTOM)) && ax (o, Wet) > 0.3f && ch (o, "dream") == 1, "water: wet %.2f, engines %s, dream engine %d", ax (o, Wet), engines (o).c_str(), ch (o, "dream"));
        o = evalText ("a spinning wheel in orbit, turning and turning");
        CHECK (off (o, "spin") > 0.15f && off (o, "orbit") > 0.1f && ch (o, "playback") == 1, "spinning wheel orbit: spin %+.2f orbit %+.2f playback %d", off (o, "spin"), off (o, "orbit"), ch (o, "playback"));
        o = evalText ("we fell down into the deep basement, heavy and low");
        CHECK (off (o, "stilt") < -0.05f && off (o, "gravity") > 0.1f && off (o, "transpose") < 0 && off (o, "tilt") < 0, "falling into the deep basement: scene tilt %+.2f gravity %+.2f transpose %+.2f tilt %+.2f",
               off (o, "stilt"), off (o, "gravity"), off (o, "transpose"), off (o, "tilt"));
        o = evalText ("the journey went on, far away along the road, travelling for miles");
        CHECK (ch (o, "route") == 1 && off (o, "distance") > 0.1f, "a journey: autopilot %d, distance %+.2f", ch (o, "route"), off (o, "distance"));
        // the user's own words
        o = evalText ("It all feels like static now, foggy and hazy. A noise, shrieking and pounding.");
        CHECK (off (o, "temp") > 0.1f && off (o, "nebula") > 0.0f && hasEngine (o, GENDY, 3), "journal (static, foggy): temp %+.2f nebula %+.2f engines %s", off (o, "temp"), off (o, "nebula"), engines (o).c_str());
        o = evalText ("I think about dark streets and long corridors.");
        CHECK (off (o, "tilt") < 0 && off (o, "decay") > 0.05f && ch (o, "playback") == 2, "journal (dark corridors): tilt %+.2f decay %+.2f playback %d", off (o, "tilt"), off (o, "decay"), ch (o, "playback"));
    }

    std::printf ("engines from words\n");
    {
        struct E { const char* text; int engine; };
        const E cases[] = { { "the sitar and the tanpura, a string drone", STRINGS }, { "bells and chimes, a gong", MODAL }, { "a drum, skin, a knock", MEMBRANE },
                            { "bees swarm, insects, a crowd", SWARM }, { "a child's voice, singing and speaking", VOICE }, { "glass and crystal", PARTIALS },
                            { "tape skips, the vinyl record", TAPE }, { "static noise, stochastic", GENDY }, { "a pulse, a beat, my heartbeat", PULSAR },
                            { "water, the sea, the river", GRAINS }, { "memory, an archive, a mosaic of the past", MOSAIC }, { "ringing in the ear, a tone", EARTONES },
                            { "a machine, a wavetable computer", TABLE }, { "radio signal, fm", FM }, { "a cello, bowed", BOWED }, { "a scan of the surface, waves on a plate", SCANNED },
                            { "a ghost in the fog, dreaming", PHANTOM }, { "harmony, a warm chord, harmonics", HARMONIC } };
        for (auto& e : cases)
        {
            auto o = evalText (e.text);
            CHECK (hasEngine (o, e.engine), "'%s' -> %s (layers: %s)", e.text, engineName (e.engine), engines (o).c_str());
        }
        auto one = evalText ("bells");
        auto many = evalText ("bells ring over drums while voices sing on tape, bees swarm in the static");
        CHECK (layerEngines (one).size() <= 2 && ch (one, "l3on") == 0 && layerEngines (many).size() >= 3, "one image -> %zu layers, many images -> %zu layers", layerEngines (one).size(), layerEngines (many).size());
    }

    std::printf ("reading along\n");
    const std::string story =
        "I had a dream I was floating in a vast dark cathedral full of fog. The bells rang slowly, far away. "
        "Then the floor broke and I fell through static and noise into a fast machine, metal wheels spinning. "
        "Bright sparks, a scream, a crash! Afterwards it was quiet. I slept by the river under soft rain, warm and still.";
    {
        auto c = compile (story, PARAMS);
        CHECK (c->size() >= 55 && c->sentences.size() == 6, "%d words, %zu sentences", c->size(), c->sentences.size());
        EvalState st;
        Out prev = eval (*c, 0, 12, 1, &st);
        float maxStep = 0, maxWord = 0; bool wordBoundaries = true, sentenceBoundaries = true;
        std::vector<Out> atWord;
        int switches = 0; std::string badSwitch;
        for (int step = 1; step < (c->size() - 1) * 50; ++step)
        {
            const double p = step / 50.0;
            Out o = eval (*c, p, 12, 1, &st);
            for (size_t i = 0; i < PARAMS.size(); ++i)
            {
                maxStep = std::max (maxStep, std::abs (o.off[i] - prev.off[i]));
                if (o.ch[i] != prev.ch[i])
                {
                    ++switches;
                    const bool atBoundary = std::floor (p) != std::floor (p - 0.02);
                    const std::string id = PARAMS[i].id;
                    if (! atBoundary) { wordBoundaries = false; badSwitch += id + "@" + std::to_string (p) + " "; }
                    if (id.size() == 6 && id[0] == 'l' && id.substr (2) == "mode" && ! (prev.ch[i] == -1 && p <= 3) && c->sentenceOf ((int) std::floor (p)) == c->sentenceOf ((int) std::floor (p - 0.02)))
                    { sentenceBoundaries = false; badSwitch += id + "@" + std::to_string (p) + " "; }
                }
            }
            prev = o;
        }
        for (int w = 3; w + 1 < c->size(); ++w)
        {
            Out a = eval (*c, w), b = eval (*c, w + 1);
            for (size_t i = 0; i < PARAMS.size(); ++i) maxWord = std::max (maxWord, std::abs (a.off[i] - b.off[i]));
        }
        CHECK (maxStep < 0.06f, "parameters glide: largest change per 1/50 word %.3f", maxStep);
        CHECK (maxWord < 0.4f, "largest change from one word to the next %.3f", maxWord);
        CHECK (wordBoundaries && sentenceBoundaries && switches > 3, "choices change only at word boundaries, engines only at sentence boundaries (%d switches) %s", switches, badSwitch.c_str());
        // the story moves: compare the cathedral sentence with the machine sentence
        Out cath = eval (*c, 14), mach = eval (*c, 36);
        CHECK (off (cath, "nebula") > off (mach, "nebula") + 0.1f && off (mach, "temp") > off (cath, "temp") + 0.1f, "cathedral vs machine: nebula %+.2f / %+.2f, temp %+.2f / %+.2f",
               off (cath, "nebula"), off (mach, "nebula"), off (cath, "temp"), off (mach, "temp"));
        // bounded everywhere
        bool bounded = true; float l1min = 1;
        for (double p = -1; p < c->size(); p += 0.25)
        {
            Out o = eval (*c, p < 0 ? -1 : p, 12, 1.5f);
            for (float v : o.off) if (std::abs (v) > 0.6001f) bounded = false;
            l1min = std::min (l1min, off (o, "l1level"));
        }
        CHECK (bounded && l1min >= -0.2501f, "offsets within +-0.6, layer 1 level never below -0.25 (min %.2f)", l1min);
        auto pushes = topPushes (*c, 14, 12, 1, 5);
        std::string s; for (auto& u : pushes) s += "\n         " + u.text;
        CHECK (! pushes.empty() && ! pushes[0].because.empty(), "why (at the cathedral):%s", s.c_str());
        float axes[kAxes]; { auto o = eval (*c, 14); std::copy (o.axes.begin(), o.axes.end(), axes); }
        CHECK (! describeAxes (axes).empty(), "axes at the cathedral: %s", describeAxes (axes).c_str());
        auto pw = topPushes (*c, -1, 12, 1, 4);
        s.clear(); for (auto& u : pw) s += "\n         " + u.text;
        CHECK (! pw.empty(), "why (the whole story):%s", s.c_str());
        // empty and punctuation-only texts are harmless
        bool quiet = true;
        for (const char* txt : { "", "...!!! -- \xe2\x80\x9c\xe2\x80\x9d", "the of and a" })
        {
            auto e = compile (txt, PARAMS);
            for (double pos : { -1.0, 0.0, 3.0 }) { Out o = eval (*e, pos); for (size_t i = 0; i < PARAMS.size(); ++i) if (o.ch[i] != -1 || std::abs (o.off[i]) > 0.2f) quiet = false; }
        }
        CHECK (quiet, "empty, punctuation-only and function-word-only texts leave the knobs (almost) alone");
        // influence 0 does nothing
        Out z = eval (*c, 20, 12, 0);
        bool silent = true; for (size_t i = 0; i < PARAMS.size(); ++i) if (z.off[i] != 0 || z.ch[i] != -1) silent = false;
        CHECK (silent, "influence 0 leaves every knob alone");
    }

    std::printf ("realtime safety, determinism, speed\n");
    {
        auto c = compile (story, PARAMS);
        std::vector<float> o (PARAMS.size()), cf (PARAMS.size()); std::vector<int> chs (PARAMS.size()); float axes[kAxes];
        EvalState st;
        evaluate (*c, 3.3, 12, 1, o.data(), chs.data(), axes, cf.data(), &st);
        const long before = gAllocs.load();
        for (double p = -1; p < c->size(); p += 0.1) evaluate (*c, p, 16, 1, o.data(), chs.data(), axes, cf.data(), &st);
        CHECK (gAllocs.load() == before, "evaluate allocates nothing (%ld allocations)", gAllocs.load() - before);
        auto c2 = compile (story, PARAMS);
        bool same = c->vec == c2->vec && c->words.size() == c2->words.size();
        Out a = eval (*c, 17.4), b = eval (*c2, 17.4);
        same = same && a.off == b.off && a.ch == b.ch;
        CHECK (same, "deterministic: same text, same numbers");
        // 10k words: the journals when they are here (many different words), else the story repeated
        const char* env = std::getenv ("NS_JOURNAL_DIR");
        const std::string dir = env ? env : "";   // NS_JOURNAL_DIR: a folder with the two journal text files (not in the repo)
        std::string big = readFile (dir + "/journal-log.txt") + readFile (dir + "/journal-dream.txt");
        while ((int) tokenize (big).size() < 10000) big += story + " ";
        auto t0 = std::chrono::steady_clock::now();
        auto cb = compile (big, PARAMS);
        const double ms = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t0).count();
        CHECK (ms < 50 && cb->size() >= 10000, "compile %d words in %.1f ms (< 50)", cb->size(), ms);
        const int N = 20000;
        t0 = std::chrono::steady_clock::now();
        for (int k = 0; k < N; ++k) evaluate (*cb, std::fmod (k * 0.37, (double) cb->size()), 12, 1, o.data(), chs.data(), axes, cf.data(), &st);
        const double us = std::chrono::duration<double, std::micro> (std::chrono::steady_clock::now() - t0).count() / N;
        t0 = std::chrono::steady_clock::now();
        for (int k = 0; k < N; ++k) evaluate (*cb, std::fmod (k * 0.37, (double) cb->size()), 64, 1, o.data(), chs.data(), axes, cf.data(), &st);
        const double us64 = std::chrono::duration<double, std::micro> (std::chrono::steady_clock::now() - t0).count() / N;
        t0 = std::chrono::steady_clock::now();
        for (int k = 0; k < N; ++k) evaluate (*cb, -1, 12, 1, o.data(), chs.data(), axes, cf.data(), &st);
        const double usW = std::chrono::duration<double, std::micro> (std::chrono::steady_clock::now() - t0).count() / N;
        CHECK (us < 60 && us64 < 60 && usW < 60, "evaluate %.2f us (window 12), %.2f us (window 64), %.2f us (whole text)", us, us64, usW);
    }
    words13Checks();   // (1.3 words)

    std::printf (fails ? "\n%d FAILED\n" : "\nall ok\n", fails);
    return fails ? 1 : 0;
}
