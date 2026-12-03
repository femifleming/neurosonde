#pragma once
// (1.3 words) ns::words::personal — the personal lexicon: what the journal teaches the words. JUCE-free, header-only.
//
// Every journal entry saved from 1.3 on keeps, next to its notes and knobs, a summary of the sound it was written with
// ("heard": the axes that have a measured counterpart in the sound — brightness, weight, loudness, noise … — and how
// much each engine was heard). From those pairs each word the entries use is nudged toward the sounds it was written
// with. The rule, for a word w written in n entries (each entry counts once; a negated use counts with the opposite sign):
//
//     target_a(w) = the mean, over those entries, of the sound's axis a          (only axes the sound measured)
//     η(n)        = 0.5 · n / (n + 3)                                           (one entry: 0.125, three: 0.25, many: → 0.5)
//     Δ_a(w)      = clamp (η(n) · (target_a − built-in_a), ±0.5)
//     Δ_e(w)      = clamp (η(n) · (½ share_e − built-in_e), ±0.3)              (engines; not from negated uses)
//
// so a word moves at most half way toward its sounds, never more than 0.5 on an axis, and only on axes something was
// measured on. Unknown words (the lexicon's hash vectors) learn the same way. The change is kept apart from the built-in
// lexicon (a file next to the brain, `lexicon-personal.txt`); the built-in lexicon is never changed, and "reset" deletes the
// file. It is recomputed from the whole journal each time (deterministic, and deleting entries takes their influence away).
#include "Story.h"
#include <map>

namespace ns::words::personal
{
constexpr float kRate = 0.5f, kHalfUses = 3.0f, kMaxAxis = 0.5f, kMaxEngine = 0.3f;
constexpr int kFileVersion = 1;

/** calls fn (dimension index, value) for each "name+value" / "name-value" token (axes, engines, options) */
template <typename Fn>
inline int forEachTag (std::string_view spec, Fn&& fn, std::string* err = nullptr)
{
    int n = 0; size_t i = 0;
    while (i < spec.size())
    {
        while (i < spec.size() && (spec[i] == ' ' || spec[i] == '|' || spec[i] == '\t' || spec[i] == ',')) ++i;
        size_t j = i; while (j < spec.size() && spec[j] != ' ' && spec[j] != '|' && spec[j] != '\t' && spec[j] != ',') ++j;
        if (j == i) break;
        const auto tok = spec.substr (i, j - i); i = j;
        size_t s = std::string_view::npos;
        for (size_t k = 1; k < tok.size(); ++k) if (tok[k] == '+' || tok[k] == '-') { s = k; break; }
        const int d = s == std::string_view::npos ? -1 : tagIndex (tok.substr (0, s));
        if (d < 0) { if (err) *err += "unknown tag '" + std::string (tok) + "' "; continue; }
        char* e = nullptr; const std::string num (tok.substr (s));
        const float v = std::strtof (num.c_str(), &e);
        if (e == num.c_str() || ! std::isfinite (v)) { if (err) *err += "bad value '" + std::string (tok) + "' "; continue; }
        fn (d, v); ++n;
    }
    return n;
}

//==============================================================================
/** the sound a journal entry was written with (see words/Describe.h: measure()) */
struct Heard
{
    bool valid = false;
    float presence = 0;                       // how much sound there was (0..1)
    std::array<float, kAxes> axes {};         // -1..1 on the measured axes
    std::array<uint8_t, kAxes> mask {};       // 1 = measured
    std::array<float, kEngines> engines {};   // share of what was heard, per engine (sums to 1 when anything played)
    int bmu = -1;                             // the map node the output sat on

    /** "bright+0.31 heavy-0.20 | harmonic+0.60" (the measured axes, then the engines heard) */
    std::string toSpec() const
    {
        std::string s; char b[64];
        for (int a = 0; a < kAxes; ++a) if (mask[(size_t) a]) { std::snprintf (b, sizeof b, "%s%s%+.3f", s.empty() ? "" : " ", axisName (a), (double) axes[(size_t) a]); s += b; }
        s += " |";
        for (int e = 0; e < kEngines; ++e) if (engines[(size_t) e] > 0.005f) { std::snprintf (b, sizeof b, " %s%+.3f", engineTag (e), (double) engines[(size_t) e]); s += b; }
        return s;
    }
    static Heard fromSpec (std::string_view spec, float presence = 1)
    {
        Heard h; h.presence = presence;
        forEachTag (spec, [&] (int d, float v) {
            if (d < kAxes) { h.axes[(size_t) d] = std::clamp (v, -1.0f, 1.0f); h.mask[(size_t) d] = 1; }
            else if (d < kEngBase + kEngines) h.engines[(size_t) (d - kEngBase)] = std::clamp (v, 0.0f, 1.0f);
        });
        for (auto m : h.mask) if (m) { h.valid = true; break; }
        return h;
    }
};

/** one journal entry: its notes and (when it has one) the sound it was written with */
struct Use { int64_t id = 0; std::string notes; Heard heard; };

/** what one word learned */
struct Learned
{
    std::string key;                          // the headword (or, for a word the lexicon does not know, the word itself)
    int entry = -1;                           // lexicon entry, -1 for an unknown word
    int uses = 0;                             // entries it was written in (with a sound)
    std::vector<int64_t> from;                // those entries' ids
    std::array<float, kAxes> dAxes {};
    std::array<float, kEngines> dEng {};
    float size() const { float s = 0; for (float v : dAxes) s += v * v; for (float v : dEng) s += v * v; return std::sqrt (s); }
};

/** the meaning a word has without the personal lexicon (its lexicon vector, or the hash vector of an unknown word) */
inline Vec builtinVec (int entry, const std::string& key)
{
    if (entry >= 0 && entry < Lexicon::get().size()) return Lexicon::get().vec (entry);
    return hashVec (key);
}

/** a written word -> the key it is learned under (lemmatised like the notes are), its entry; "" when it carries no meaning */
inline std::string keyFor (const std::string& written, int* entryOut = nullptr)
{
    if (entryOut) *entryOut = -1;
    const auto toks = tokenize (written);
    if (toks.empty()) return {};
    const auto bare = bareWord (toks[0].text);
    if (toks[0].isNumber || isStopWord (bare) || isNegator (bare) || modifierGain (bare) > 0) return {};
    const auto r = resolve (toks[0].text);
    if (r.entry2 >= 0) return {};
    if (entryOut) *entryOut = r.entry;
    return r.entry >= 0 ? Lexicon::get().words[(size_t) r.entry] : r.lemma;
}

//==============================================================================
class PersonalLexicon : public MeaningOverlay
{
public:
    bool adjust (int entry, const std::string& lemma, Vec& v) const override
    {
        const Learned* l = nullptr;
        if (entry >= 0) { auto it = byEntry.find (entry); if (it != byEntry.end()) l = &list[it->second]; }
        else { auto it = byKey.find (lemma); if (it != byKey.end() && list[it->second].entry < 0) l = &list[it->second]; }
        if (! l) return false;
        for (int a = 0; a < kAxes; ++a) v[(size_t) a] = std::clamp (v[(size_t) a] + l->dAxes[(size_t) a], -1.25f, 1.25f);
        for (int e = 0; e < kEngines; ++e) v[(size_t) (kEngBase + e)] = std::clamp (v[(size_t) (kEngBase + e)] + l->dEng[(size_t) e], -1.25f, 1.25f);
        return true;
    }

    int size() const { return (int) list.size(); }
    bool empty() const { return list.empty(); }
    const std::vector<Learned>& words() const { return list; }
    const Learned* find (const std::string& key) const { auto it = byKey.find (key); return it == byKey.end() ? nullptr : &list[it->second]; }
    int entriesUsed = 0, entriesWithout = 0;   // journal entries learned from / skipped (no sound kept)

    /** a word's meaning: built-in, and with what it learned */
    Vec original (const std::string& key, int entry) const { return builtinVec (entry, key); }
    Vec learned (const std::string& key, int entry) const { Vec v = builtinVec (entry, key); adjust (entry, entry >= 0 ? Lexicon::get().words[(size_t) entry] : key, v); return v; }

    /** the rule (see the top of this file), over the whole journal */
    static PersonalLexicon learn (const std::vector<Use>& uses)
    {
        struct Acc { int n = 0, ne = 0, entry = -1; std::vector<int64_t> ids; std::array<double, kAxes> s {}; std::array<int, kAxes> cnt {}; std::array<double, kEngines> e {}; };
        std::map<std::string, Acc> acc;   // (ordered: the result does not depend on hash order)
        PersonalLexicon P;
        for (const auto& u : uses)
        {
            if (! u.heard.valid || u.heard.presence < 0.2f || u.notes.empty()) { ++P.entriesWithout; continue; }
            ++P.entriesUsed;
            const auto c = compile (u.notes, {});
            std::map<std::string, std::pair<int, bool>> seen;   // key -> entry, negated (first use in the entry)
            for (const auto& w : c->words)
            {
                if (w.kind != WordKind::Known && w.kind != WordKind::Unknown) continue;
                if (w.lemma.find ('+') != std::string::npos) continue;   // (compounds are two words)
                const std::string key = w.entry >= 0 ? Lexicon::get().words[(size_t) w.entry] : w.lemma;
                if (key.empty()) continue;
                seen.emplace (key, std::make_pair (w.entry, w.negated));
            }
            for (const auto& [key, en] : seen)
            {
                auto& a = acc[key]; a.entry = en.first; ++a.n; a.ids.push_back (u.id);
                const double sign = en.second ? -1.0 : 1.0;
                for (int x = 0; x < kAxes; ++x) if (u.heard.mask[(size_t) x]) { a.s[(size_t) x] += sign * u.heard.axes[(size_t) x]; ++a.cnt[(size_t) x]; }
                if (! en.second) { ++a.ne; for (int e = 0; e < kEngines; ++e) a.e[(size_t) e] += u.heard.engines[(size_t) e]; }
            }
        }
        for (auto& [key, a] : acc)
        {
            Learned l; l.key = key; l.entry = a.entry; l.uses = a.n; l.from = a.ids;
            const float eta = kRate * (float) a.n / ((float) a.n + kHalfUses);
            const Vec v0 = builtinVec (a.entry, key);
            for (int x = 0; x < kAxes; ++x)
                if (a.cnt[(size_t) x] > 0)
                    l.dAxes[(size_t) x] = std::clamp (eta * ((float) (a.s[(size_t) x] / a.cnt[(size_t) x]) - v0[(size_t) x]), -kMaxAxis, kMaxAxis);
            if (a.ne > 0)
                for (int e = 0; e < kEngines; ++e)
                {
                    const float share = (float) (a.e[(size_t) e] / a.ne);
                    l.dEng[(size_t) e] = std::clamp (eta * (0.5f * share - v0[(size_t) (kEngBase + e)]), -kMaxEngine, kMaxEngine);
                }
            if (l.size() < 1e-4f) continue;
            P.add (std::move (l));
        }
        return P;
    }

    /** the file: a header, then one line per word: word, uses, entry ids, the change in the lexicon's own spec syntax */
    std::string toText() const
    {
        std::string s = "# neurosonde personal lexicon " + std::to_string (kFileVersion) + "\n"
                        "# what the journal taught the words: per word, the change over the 35 axes | the engines (the built-in lexicon is unchanged)\n"
                        "# rule: change = clamp (0.5 * n / (n + 3) * (sound - built-in), +-0.5 per axis, +-0.3 per engine), n = the entries the word was written in\n"
                        "# word\tuses\tentries\tchange\n";
        char b[64];
        for (const auto& l : list)
        {
            s += l.key + "\t" + std::to_string (l.uses) + "\t";
            for (size_t k = 0; k < l.from.size(); ++k) s += (k ? "," : "") + std::to_string ((long long) l.from[k]);
            s += "\t";
            bool first = true;
            for (int a = 0; a < kAxes; ++a) if (std::abs (l.dAxes[(size_t) a]) >= 5e-5f) { std::snprintf (b, sizeof b, "%s%s%+.4f", first ? "" : " ", axisName (a), (double) l.dAxes[(size_t) a]); s += b; first = false; }
            s += " |";
            for (int e = 0; e < kEngines; ++e) if (std::abs (l.dEng[(size_t) e]) >= 5e-5f) { std::snprintf (b, sizeof b, " %s%+.4f", engineTag (e), (double) l.dEng[(size_t) e]); s += b; }
            s += "\n";
        }
        return s;
    }
    /** read a file written by toText() (an exported lexicon too). Values are held to the rule's bounds. Returns false when
        nothing could be read; `err` collects the lines it could not use. */
    static bool fromText (const std::string& text, PersonalLexicon& out, std::string* err = nullptr)
    {
        PersonalLexicon P; bool header = false; int lineNo = 0;
        size_t p = 0;
        while (p < text.size())
        {
            size_t e = text.find ('\n', p); if (e == std::string::npos) e = text.size();
            std::string line = text.substr (p, e - p); p = e + 1; ++lineNo;
            if (! line.empty() && line.back() == '\r') line.pop_back();
            if (line.rfind ("# neurosonde personal lexicon", 0) == 0) { header = true; continue; }
            if (line.empty() || line[0] == '#') continue;
            std::vector<std::string> f; size_t q = 0;
            for (;;) { const size_t t = line.find ('\t', q); f.push_back (line.substr (q, t == std::string::npos ? std::string::npos : t - q)); if (t == std::string::npos) break; q = t + 1; }
            if (f.size() < 4 || f[0].empty()) { if (err) *err += "line " + std::to_string (lineNo) + ": not word / uses / entries / change\n"; continue; }
            Learned l; l.key = f[0];
            for (auto& ch : l.key) ch = (char) std::tolower ((unsigned char) ch);
            l.uses = std::max (0, std::atoi (f[1].c_str()));
            for (size_t a = 0; a < f[2].size();) { size_t c = f[2].find (',', a); if (c == std::string::npos) c = f[2].size(); if (c > a) l.from.push_back (std::strtoll (f[2].substr (a, c - a).c_str(), nullptr, 10)); a = c + 1; }
            std::string e2;
            forEachTag (f[3], [&] (int d, float v) {
                if (d < kAxes) l.dAxes[(size_t) d] = std::clamp (v, -kMaxAxis, kMaxAxis);
                else if (d < kEngBase + kEngines) l.dEng[(size_t) (d - kEngBase)] = std::clamp (v, -kMaxEngine, kMaxEngine);
            }, &e2);
            if (! e2.empty() && err) *err += "line " + std::to_string (lineNo) + ": " + e2 + "\n";
            l.entry = Lexicon::get().find (l.key);
            P.add (std::move (l));
        }
        if (! header && P.empty()) { if (err) *err += "not a personal lexicon\n"; return false; }
        out = std::move (P);
        return true;
    }

private:
    std::vector<Learned> list;
    std::unordered_map<int, size_t> byEntry;
    std::unordered_map<std::string, size_t> byKey;
    void add (Learned l)
    {
        if (auto it = byKey.find (l.key); it != byKey.end()) { list[it->second] = std::move (l); return; }
        byKey[l.key] = list.size();
        if (l.entry >= 0) byEntry[l.entry] = list.size();
        list.push_back (std::move (l));
    }
};

//==============================================================================
// inspection: nearest words, and a fixed 2-D map of meaning (the lexicon's two principal axes)

inline float cosineAxes (const Vec& a, const Vec& b)
{
    double ab = 0, aa = 0, bb = 0;
    for (int d = 0; d < kAxes; ++d) { ab += (double) a[(size_t) d] * b[(size_t) d]; aa += (double) a[(size_t) d] * a[(size_t) d]; bb += (double) b[(size_t) d] * b[(size_t) d]; }
    return aa > 1e-12 && bb > 1e-12 ? (float) (ab / std::sqrt (aa * bb)) : 0.0f;
}

/** the k headwords whose axes are closest (cosine) to v; with `pl`, every word as the personal lexicon has it (and its
    learned unknown words too). `skip`: a key to leave out (the word itself). Deterministic. */
inline std::vector<std::pair<std::string, float>> nearest (const Vec& v, int k, const PersonalLexicon* pl = nullptr, const std::string& skip = {})
{
    const auto& L = Lexicon::get();
    std::vector<std::pair<float, int>> best;   // (similarity, entry) ; entry >= L.size(): learned unknown word
    auto consider = [&] (float s, int id) {
        if ((int) best.size() < k) { best.push_back ({ s, id }); std::sort (best.begin(), best.end(), [] (auto& x, auto& y) { return x.first > y.first || (x.first == y.first && x.second < y.second); }); return; }
        if (s > best.back().first || (s == best.back().first && id < best.back().second)) { best.back() = { s, id }; std::sort (best.begin(), best.end(), [] (auto& x, auto& y) { return x.first > y.first || (x.first == y.first && x.second < y.second); }); }
    };
    for (int e = 0; e < L.size(); ++e)
    {
        if (L.words[(size_t) e] == skip) continue;
        Vec w = L.vec (e); if (pl) pl->adjust (e, L.words[(size_t) e], w);
        consider (cosineAxes (v, w), e);
    }
    if (pl)
        for (size_t i = 0; i < pl->words().size(); ++i)
        {
            const auto& l = pl->words()[i];
            if (l.entry >= 0 || l.key == skip) continue;
            consider (cosineAxes (v, pl->learned (l.key, -1)), L.size() + (int) i);
        }
    std::vector<std::pair<std::string, float>> out;
    for (auto& [s, id] : best) out.push_back ({ id < L.size() ? L.words[(size_t) id] : pl->words()[(size_t) (id - L.size())].key, s });
    return out;
}

/** the built-in lexicon's two principal components over the 35 axes: a fixed plane to draw meanings on */
struct Projection
{
    std::array<float, kAxes> mean {}, pc1 {}, pc2 {};
    static const Projection& get() { static const Projection P; return P; }
    std::pair<float, float> at (const Vec& v) const
    {
        float x = 0, y = 0;
        for (int a = 0; a < kAxes; ++a) { const float d = v[(size_t) a] - mean[(size_t) a]; x += d * pc1[(size_t) a]; y += d * pc2[(size_t) a]; }
        return { x, y };
    }
    /** "bright / dark"-like names for the ends of a component: its two strongest axes */
    std::string poles (int which, bool positive) const
    {
        const auto& pc = which == 0 ? pc1 : pc2;
        std::vector<std::pair<float, int>> v; for (int a = 0; a < kAxes; ++a) v.push_back ({ positive ? pc[(size_t) a] : -pc[(size_t) a], a });
        std::sort (v.begin(), v.end(), [] (auto& p, auto& q) { return p.first > q.first; });
        return std::string (axisName (v[0].second)) + ", " + axisName (v[1].second);
    }
    Projection()
    {
        const auto& L = Lexicon::get();
        const int n = L.size();
        std::array<double, kAxes> m {};
        for (int e = 0; e < n; ++e) for (int a = 0; a < kAxes; ++a) m[(size_t) a] += L.vec (e)[(size_t) a];
        for (int a = 0; a < kAxes; ++a) mean[(size_t) a] = (float) (m[(size_t) a] / std::max (1, n));
        std::vector<double> C ((size_t) kAxes * kAxes, 0.0);
        for (int e = 0; e < n; ++e)
        {
            const auto& v = L.vec (e);
            for (int a = 0; a < kAxes; ++a) for (int b = 0; b < kAxes; ++b) C[(size_t) (a * kAxes + b)] += (v[(size_t) a] - mean[(size_t) a]) * (v[(size_t) b] - mean[(size_t) b]);
        }
        auto power = [&] (std::array<float, kAxes>& out, const std::array<float, kAxes>* orth)
        {
            std::array<double, kAxes> x {}; for (int a = 0; a < kAxes; ++a) x[(size_t) a] = 1.0 + 0.01 * a;
            for (int it = 0; it < 300; ++it)
            {
                std::array<double, kAxes> y {};
                for (int a = 0; a < kAxes; ++a) for (int b = 0; b < kAxes; ++b) y[(size_t) a] += C[(size_t) (a * kAxes + b)] * x[(size_t) b];
                if (orth) { double d = 0; for (int a = 0; a < kAxes; ++a) d += y[(size_t) a] * (*orth)[(size_t) a]; for (int a = 0; a < kAxes; ++a) y[(size_t) a] -= d * (*orth)[(size_t) a]; }
                double nn = 0; for (double q : y) nn += q * q; nn = std::sqrt (nn);
                if (nn < 1e-12) break;
                for (int a = 0; a < kAxes; ++a) x[(size_t) a] = y[(size_t) a] / nn;
            }
            // sign: the largest loading positive (a stable orientation)
            int big = 0; for (int a = 1; a < kAxes; ++a) if (std::abs (x[(size_t) a]) > std::abs (x[(size_t) big])) big = a;
            const double s = x[(size_t) big] < 0 ? -1.0 : 1.0;
            for (int a = 0; a < kAxes; ++a) out[(size_t) a] = (float) (s * x[(size_t) a]);
        };
        power (pc1, nullptr);
        power (pc2, &pc1);
    }
};
} // namespace ns::words::personal
