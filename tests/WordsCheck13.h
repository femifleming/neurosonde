// (1.3 words) WordsCheck, continued: outside text (the sources' parsers on fixtures), the wire and its reader, the personal
// lexicon's rule, and describe mode. JUCE-free; included by tests/WordsCheck.cpp (its CHECK, gAllocs, PARAMS, eval()).
#pragma once
#include "words/TextSources.h"
#include "words/Personal.h"
#include "words/Describe.h"
#include "weather/Same.h"

#ifndef NS_TEST_DATA_DIR
 #define NS_TEST_DATA_DIR "tests/data"
#endif

namespace w13
{
using namespace ns::words;
inline std::string fixture (const char* rel) { std::ifstream f (std::string (NS_TEST_DATA_DIR) + "/" + rel, std::ios::binary); std::stringstream s; s << f.rdbuf(); return s.str(); }
inline bool has (const std::string& s, const char* sub) { return s.find (sub) != std::string::npos; }
inline personal::Heard heard (std::initializer_list<std::pair<int, float>> axes, int engine = -1, float presence = 1)
{
    personal::Heard h; h.presence = presence;
    for (auto [a, v] : axes) { h.axes[(size_t) a] = v; h.mask[(size_t) a] = 1; }
    if (engine >= 0) h.engines[(size_t) engine] = 1;
    h.valid = true; return h;
}
} // namespace w13

static void words13Checks()
{
    using namespace w13;
    namespace S = ns::words::sources;
    std::printf ("\n1.3 words: outside text, the wire, the personal lexicon, describe\n");

    // ---- RSS / Atom ---------------------------------------------------------------------------------------------------
    {
        const auto xml = fixture ("words/rss_sample.xml");
        const auto items = S::parseFeed (xml);
        CHECK (items.size() == 3, "rss: %d items in the sample", (int) items.size());
        if (items.size() == 3)
        {
            CHECK (items[0].title == "Storm over the harbour & the bells ring" && items[0].id == "sample-0001", "rss: entities decoded, guid kept ('%s')", items[0].title.c_str());
            CHECK (has (items[0].text, "dark storm") && ! has (items[0].text, "<b>") && ! has (items[0].text, "CDATA"), "rss: CDATA and HTML taken out ('%s')", items[0].text.c_str());
            CHECK (items[1].text == "Still, cold and clear. Ice humming softly under the moon.", "rss: escaped HTML in a description ('%s')", items[1].text.c_str());
            CHECK (has (items[2].text, "Rusted metal") && ! has (items[2].text, "never read"), "rss: content:encoded read, <script> left out");
            const auto t = S::feedItemText (items[0]);
            CHECK (! has (t, "https") && ! has (t, "45") && ! has (t, "4:30") && has (t, "thunder"), "rss: the item as words: links and numbers out ('%s')", t.c_str());
            auto c = compile (t, {});
            CHECK (c->knownFraction() > 0.8f, "rss: %.0f%% of its content words known to the lexicon", 100 * c->knownFraction());
        }
        const auto atom = S::parseFeed (fixture ("words/atom_sample.xml"));
        CHECK (atom.size() == 2 && atom[0].title == "Wind in the pines" && has (atom[1].text, "heavy metal rumble") && has (atom[0].id, "urn:uuid"),
               "atom: %d entries, summary and escaped content read", (int) atom.size());
        CHECK (S::parseFeed ("<html><body>not a feed</body></html>").empty() && S::parseFeed ("").empty() && S::parseFeed ("<rss><item><title>cut off").empty(),
               "rss: not a feed / empty / cut off: no items, no crash");
    }
    // ---- the NWS forecast discussion (the weather fixture's product text) -------------------------------------------------------
    {
        const auto product = S::jsonStringField (fixture ("weather/nws_afd.json"), "productText");
        const auto secs = S::afdSections (product);
        std::string titles; for (auto& [t, b] : secs) titles += t + "; ";
        const auto all = S::afdText (product);
        CHECK (secs.size() >= 4 && has (titles, "key messages") && has (titles, "discussion") && ! has (titles, "watches"), "afd: sections %s", titles.c_str());
        CHECK (has (all, "low pressure") && has (all, "gusty winds") && ! has (all, "mdz") && ! has (all, "anz") && ! has (all, "$$") && ! has (all, "&&") && ! has (all, "kt "),
               "afd: the discussion as words, no zone codes / markers / numbers (%d chars)", (int) all.size());
        CHECK (! has (all, "fxus") && ! has (all, "afdlwx") && ! has (all, "lfr/cpb"), "afd: the WMO header and the forecasters' initials left out");
        auto c = compile (all, {});
        CHECK (c->knownFraction() > 0.6f, "afd: %.0f%% of its content words known", 100 * c->knownFraction());
        const auto ck = S::chunks (all, 40);
        int worst = 0; for (auto& x : ck) worst = std::max (worst, (int) tokenize (x).size());
        CHECK (ck.size() > 5 && worst <= 44, "afd: %d chunks of whole sentences, the longest %d words", (int) ck.size(), worst);
    }
    // ---- SAME headers ---------------------------------------------------------------------------------------------------
    {
        std::istringstream in (fixture ("words/same_headers.txt")); std::string line; std::vector<std::string> texts;
        while (std::getline (in, line))
        {
            if (line.empty()) continue;
            const auto h = ns::weather::same::parseHeader (line);
            S::SameInfo s; s.originator = h.originator; s.event = h.event; s.eventName = h.eventName; s.level = h.eventLevel; s.purgeMinutes = h.purgeMinutes;
            texts.push_back (h.valid ? S::sameText (s) : std::string ("(invalid)"));
        }
        CHECK (texts.size() == 4, "same: %d headers in the sample", (int) texts.size());
        if (texts.size() == 4)
        {
            CHECK (has (texts[0], "tornado") && has (texts[0], "storm") && has (texts[0], "alarm") && has (texts[0], "brief"), "same TOR: '%s'", texts[0].c_str());
            CHECK (has (texts[1], "thunder") && has (texts[1], "waiting") && has (texts[1], "lasting long"), "same SVA: '%s'", texts[1].c_str());
            CHECK (has (texts[2], "test") && has (texts[2], "calm"), "same RWT: '%s'", texts[2].c_str());
            CHECK (has (texts[3], "shelter") && ! has (texts[3], "machine voice"), "same EVI (civil): '%s'", texts[3].c_str());
            bool noPlace = true; float known = 1;
            for (auto& t : texts) { noPlace = noPlace && ! has (t, "011001") && ! has (t, "columbia") && ! has (t, "klwx"); known = std::min (known, compile (t, {})->knownFraction()); }
            CHECK (noPlace, "same: no county codes, places or station ids in the words");
            CHECK (known >= 0.75f, "same: at least 75%% of every event's words known to the lexicon (worst %.0f%%: the event's own name)", 100 * known);
        }
        // end to end: SAME audio -> the decoder -> words
        {
            const std::string hdr = ns::weather::same::makeHeader ("WXR", "FFW", { "011001" }, "0100", "3341705", "KLWX/NWS");
            auto x = ns::weather::same::synthesise (hdr, 22050.0, 3, 0.5);
            x.resize (x.size() + 22050, 0.0f);
            ns::weather::same::Decoder d; d.prepare (22050.0);
            std::vector<ns::weather::same::Event> ev; d.process (x.data(), (int) x.size(), ev);
            std::string t;
            for (auto& e : ev) if (e.kind == ns::weather::same::Event::Kind::Header && e.header.valid)
            { S::SameInfo s; s.originator = e.header.originator; s.event = e.header.event; s.eventName = e.header.eventName; s.level = e.header.eventLevel; s.purgeMinutes = e.header.purgeMinutes; t = S::sameText (s); }
            CHECK (has (t, "flood") && has (t, "rising water"), "same: decoded from audio, then words: '%s'", t.c_str());
        }
        S::SameInfo tone; tone.alarmTone = true;
        CHECK (has (S::sameText (tone), "alarm tone"), "same: the 1050 hz alarm tone as words");
    }
    // ---- the decoded-text inbox ---------------------------------------------------------------------------------------------
    {
        std::istringstream in (fixture ("words/inbox_sample.txt")); std::string line; std::vector<S::InboxLine> v; std::vector<std::string> words;
        while (std::getline (in, line)) { auto l = S::parseInboxLine (line); if (l.valid) { v.push_back (l); words.push_back (S::inboxText (l)); } }
        CHECK (v.size() == 8, "inbox: %d lines read (comments and the station's own transmission skipped)", (int) v.size());
        if (v.size() == 8)
        {
            CHECK (v[0].mode == "ft8" && v[0].snr == -12 && v[0].text == "CQ DX K1ABC FN42" && v[3].mode == "ft4", "inbox: wsjt-x all.txt lines (mode, snr, message)");
            CHECK (words[0] == "calling distant faint" && words[1] == "faint, buried in noise" && words[2] == "heard, parting clear, strong" && words[3] == "parting",
                   "inbox: ft8 exchanges as words: '%s' | '%s' | '%s' | '%s'", words[0].c_str(), words[1].c_str(), words[2].c_str(), words[3].c_str());
            bool noCalls = true; for (auto& w : words) noCalls = noCalls && ! has (w, "k1abc") && ! has (w, "fn42") && ! has (w, "w9xyz") && ! has (w, "n0call");
            CHECK (noCalls, "inbox: no call signs or locators in the words");
            CHECK (v[4].mode == "cw" && has (words[4], "wind and rain") && v[5].mode == "rtty" && has (words[5], "rough seas") && v[6].mode == "psk31" && v[7].mode == "text",
                   "inbox: 'CW:' / 'RTTY:' / '[psk31]' / plain lines ('%s')", words[5].c_str());
        }
    }
    // ---- the wire ---------------------------------------------------------------------------------------------------------
    {
        std::deque<S::WireItem> items;
        items.push_back ({ S::kRss, "a dark slow cathedral in the fog", 0, 1.0f });
        items.push_back ({ S::kInbox, "bright glass sparkle", 0, 0.0f });
        const auto wt = S::joinWire (items);
        auto c = S::compileWire (wt, PARAMS);
        auto alone = compile ("a dark slow cathedral in the fog", PARAMS);
        bool same = true; for (int d = 0; d < kD; ++d) same = same && std::abs (c->whole[(size_t) d] - alone->whole[(size_t) d]) < 1e-5f;
        CHECK (same && std::abs (c->wholeN - alone->wholeN) < 1e-5f, "wire: an item at influence 0 adds nothing; at 1 it counts as its own text");
        CHECK (c->size() == (int) (tokenize (items[0].text).size() + tokenize (items[1].text).size()), "wire: items never run into each other (%d words)", c->size());
        items[1].weight = 0.5f;
        auto c2 = S::compileWire (S::joinWire (items), PARAMS);
        const int i0 = (int) tokenize (items[0].text).size();
        CHECK (std::abs (c2->wordVec (i0)[Bright] - 0.5f * compile ("bright", PARAMS)->wordVec (0)[Bright]) < 1e-5f, "wire: an item at influence 0.5 has half its meaning");
        // the reader: no allocation, the cursor at the reading speed, the fade, old words dropping off the front
        S::WireReader r; r.prepare (PARAMS.size());
        S::WireSettings s; s.amount = 1; s.readAlong = true; s.wpm = 120; s.holdSeconds = 2;
        r.process (c2.get(), 100, 0.01, s);
        const long before = gAllocs.load();
        for (int k = 0; k < 200; ++k) r.process (c2.get(), 100, 0.01, s);   // 2 s at 120 wpm: 4 words
        CHECK (gAllocs.load() == before, "wire reader: no allocation on the audio thread (%ld)", gAllocs.load() - before);
        CHECK (std::abs (r.readAbs - 100 - 4.02) < 0.05, "wire reader: 2 s at 120 wpm advance %.2f words", r.readAbs - 100);
        const double was = r.readAbs;
        r.process (c2.get(), 102, 0.0, s);   // two words dropped off the front: the cursor stays on its word
        CHECK (std::abs (r.position - (was - 102)) < 1e-9 && r.readAbs == was, "wire reader: the cursor keeps its word when old words drop off");
        for (int k = 0; k < 2000; ++k) r.process (c2.get(), 102, 0.01, s);
        const float faded = r.fade;
        CHECK (faded < 0.01f && r.readAbs < 102 + c2->size(), "wire reader: after the last word it fades (%.4f after %.0f s)", faded, 20.0);
        bool none = true; for (int x : r.choice) none = none && x < 0;
        S::WireReader r2; r2.prepare (PARAMS.size()); S::WireSettings w2; w2.readAlong = false; w2.amount = 1; w2.choices = false;
        auto c3 = S::compileWire (S::joinWire ({ { S::kFile, "static hiss machines rushing, bells ringing in a stone cathedral, a choir of voices", 0, 1 } }), PARAMS);
        r2.process (c3.get(), 0, 0.01, w2);
        bool none2 = true, moved = false; for (size_t p = 0; p < PARAMS.size(); ++p) { none2 = none2 && r2.choice[p] < 0; moved = moved || std::abs (r2.off[p]) > 0.02f; }
        w2.choices = true; r2.process (c3.get(), 0, 0.01, w2);
        bool any = false; for (int x : r2.choice) any = any || x >= 0;
        CHECK (none2 && moved && any, "wire reader: continuous controls always; engines and choices only when allowed");
        w2.amount = 0; r2.process (c3.get(), 0, 0.01, w2);
        bool zero = true; for (float x : r2.off) zero = zero && x == 0; for (int x : r2.choice) zero = zero && x < 0;
        CHECK (zero, "wire reader: 'sources steer' 0 moves nothing");
        (void) none;
    }
    // ---- the personal lexicon -------------------------------------------------------------------------------------------
    {
        namespace P = ns::words::personal;
        const auto& L = Lexicon::get();
        const auto snapshot = L.vecs;   // (the built-in lexicon, to prove it is never changed)
        const int glass = L.find ("glass");
        const Vec g0 = L.vec (glass);
        std::vector<P::Use> uses { { 1, "glass, and more glass", heard ({ { Bright, -1.0f }, { Heavy, 0.8f } }, 2) } };
        auto one = P::PersonalLexicon::learn (uses);
        const auto* lg = one.find ("glass");
        const float eta1 = P::kRate * 1 / (1 + P::kHalfUses);
        CHECK (lg && std::abs (lg->dAxes[Bright] - std::clamp (eta1 * (-1.0f - g0[Bright]), -P::kMaxAxis, P::kMaxAxis)) < 1e-6f
                  && std::abs (lg->dAxes[Heavy] - std::clamp (eta1 * (0.8f - g0[Heavy]), -P::kMaxAxis, P::kMaxAxis)) < 1e-6f,
               "personal: one entry moves 'glass' %.3f on bright (= 0.125 x (sound - built-in), built-in %+.2f)", lg ? lg->dAxes[Bright] : 0.0f, g0[Bright]);
        bool onlyMeasured = lg != nullptr;
        if (lg) for (int a = 0; a < kAxes; ++a) if (a != Bright && a != Heavy) onlyMeasured = onlyMeasured && lg->dAxes[(size_t) a] == 0.0f;
        CHECK (onlyMeasured && lg && lg->uses == 1 && lg->from == std::vector<int64_t> { 1 }, "personal: only the measured axes move; the entry is remembered");
        CHECK (lg && lg->dEng[2] != 0 && std::abs (lg->dEng[2] - std::clamp (eta1 * (0.5f - g0[kEngBase + 2]), -P::kMaxEngine, P::kMaxEngine)) < 1e-6f,
               "personal: the engine heard (partials) moves its affinity toward half its share: %+.3f (built-in %+.2f)", lg ? lg->dEng[2] : 0.0f, g0[kEngBase + 2]);
        // more uses move further, never past the bounds
        std::vector<P::Use> many;
        for (int k = 0; k < 200; ++k) many.push_back ({ 100 + k, "glass bells shimmer in a bright cold hall, not dark", heard ({ { Bright, -1 }, { Heavy, 1 }, { Loud, 1 }, { Noise, -1 }, { Rough, 1 } }, 7) });
        auto big = P::PersonalLexicon::learn (many);
        float maxA = 0, maxE = 0; for (auto& l : big.words()) { for (float x : l.dAxes) maxA = std::max (maxA, std::abs (x)); for (float x : l.dEng) maxE = std::max (maxE, std::abs (x)); }
        CHECK (maxA <= P::kMaxAxis + 1e-6f && maxE <= P::kMaxEngine + 1e-6f, "personal: bounded (largest change %.3f per axis, %.3f per engine, 200 entries)", maxA, maxE);
        const auto* lg3 = big.find ("glass");
        CHECK (lg3 && std::abs (lg3->dAxes[Bright]) > std::abs (lg->dAxes[Bright]), "personal: 200 entries move further than one (%.3f vs %.3f)", lg3 ? lg3->dAxes[Bright] : 0.0f, lg->dAxes[Bright]);
        const auto* dark = big.find ("dark");
        CHECK (dark && dark->dAxes[Bright] > 0, "personal: a negated use teaches the opposite ('not dark' in dark sounds: dark moves %+.3f on bright)", dark ? dark->dAxes[Bright] : 0.0f);
        CHECK (dark && dark->dEng[7] == 0.0f, "personal: negated uses teach nothing about engines");
        CHECK (L.vecs == snapshot, "personal: the built-in lexicon is untouched");
        // the overlay: an empty one changes nothing; a learned one changes what the words do; reset (empty) is the built-in again
        const std::string text = "glass bells shimmer in a bright cold hall";
        auto base = compile (text, PARAMS);
        P::PersonalLexicon empty;
        auto withEmpty = compile (text, PARAMS, &empty);
        auto withBig = compile (text, PARAMS, &big);
        CHECK (base->vec == withEmpty->vec && base->whole == withEmpty->whole, "personal: an empty lexicon (reset) compiles exactly like the built-in one");
        const auto ob = eval (*base), ol = eval (*withBig);
        CHECK (ax (ol, Bright) < ax (ob, Bright) - 0.1f && off (ol, "tilt") < off (ob, "tilt"), "personal: learned, the same text reads darker (bright %.2f -> %.2f, tilt %+.2f -> %+.2f)", ax (ob, Bright), ax (ol, Bright), off (ob, "tilt"), off (ol, "tilt"));
        // an unknown word learns a meaning, and then counts as fully as a known one
        std::vector<P::Use> un { { 7, "zorblax", heard ({ { Bright, 1 }, { Loud, 1 } }) }, { 8, "zorblax zorblax", heard ({ { Bright, 1 }, { Loud, 0.5f } }) } };
        auto ul = P::PersonalLexicon::learn (un);
        const auto* z = ul.find ("zorblax");
        auto cu0 = compile ("zorblax", PARAMS), cu1 = compile ("zorblax", PARAMS, &ul);
        CHECK (z && z->entry < 0 && z->uses == 2 && cu1->content[0] == 1.0f && cu0->content[0] == 0.5f && cu1->wordVec (0)[Bright] > cu0->wordVec (0)[Bright],
               "personal: an unknown word learns from its sounds ('zorblax' bright %+.2f -> %+.2f)", cu0->wordVec (0)[Bright], cu1->wordVec (0)[Bright]);
        // export / import round trip
        const auto txt = big.toText();
        P::PersonalLexicon back; std::string err;
        const bool ok = P::PersonalLexicon::fromText (txt, back, &err);
        bool same = ok && back.size() == big.size();
        float worst = 0;
        for (size_t i = 0; same && i < big.words().size(); ++i)
        {
            const auto& a = big.words()[i]; const auto* b = back.find (a.key);
            same = b && b->uses == a.uses && b->from == a.from && b->entry == a.entry;
            if (b) for (int x = 0; x < kAxes; ++x) worst = std::max (worst, std::abs (a.dAxes[(size_t) x] - b->dAxes[(size_t) x]));
            if (b) for (int x = 0; x < kEngines; ++x) worst = std::max (worst, std::abs (a.dEng[(size_t) x] - b->dEng[(size_t) x]));
        }
        CHECK (same && worst <= 6e-5f && err.empty() && back.toText() == txt, "personal: export / import round trip (%d words, largest difference %.1e)", back.size(), worst);
        P::PersonalLexicon bad; std::string err2;
        const bool okBad = P::PersonalLexicon::fromText ("# neurosonde personal lexicon 1\nglass\t3\t1\tbright+5.0 wobble+1 | modal-2\n", bad, &err2);
        CHECK (okBad && bad.find ("glass") && bad.find ("glass")->dAxes[Bright] == P::kMaxAxis && bad.find ("glass")->dEng[11] == -P::kMaxEngine && has (err2, "wobble"),
               "personal: an imported file is held to the bounds, unknown tags reported");
        CHECK (! P::PersonalLexicon::fromText ("hello world", bad), "personal: not a lexicon file: refused");
        // inspection
        const auto n1 = P::nearest (L.vec (glass), 6, nullptr, "glass"), n2 = P::nearest (L.vec (glass), 6, nullptr, "glass");
        bool sorted = true; for (size_t i = 1; i < n1.size(); ++i) sorted = sorted && n1[i].second <= n1[i - 1].second;
        bool self = false; for (auto& [w, s] : n1) self = self || w == "glass";
        CHECK (n1 == n2 && sorted && ! self && n1.size() == 6, "personal: nearest words deterministic, best first, without the word itself (%s %.2f)", n1[0].first.c_str(), n1[0].second);
        const auto& Pj = P::Projection::get();
        float d11 = 0, d22 = 0, d12 = 0; for (int a = 0; a < kAxes; ++a) { d11 += Pj.pc1[(size_t) a] * Pj.pc1[(size_t) a]; d22 += Pj.pc2[(size_t) a] * Pj.pc2[(size_t) a]; d12 += Pj.pc1[(size_t) a] * Pj.pc2[(size_t) a]; }
        CHECK (std::abs (d11 - 1) < 1e-4f && std::abs (d22 - 1) < 1e-4f && std::abs (d12) < 1e-4f, "personal: the map of meaning: two orthonormal principal axes (%s | %s)", Pj.poles (0, true).c_str(), Pj.poles (1, true).c_str());
        // a heard sound survives its journal form
        const auto h0 = heard ({ { Bright, 0.31f }, { Heavy, -0.2f }, { Pulse, 0.0f } }, 4);
        const auto h1 = P::Heard::fromSpec (h0.toSpec());
        CHECK (h1.valid && h1.mask == h0.mask && std::abs (h1.axes[Bright] - 0.31f) < 1e-3f && h1.engines[4] == 1.0f, "personal: a heard sound's journal form round-trips ('%s')", h0.toSpec().c_str());
    }
    // ---- describe -----------------------------------------------------------------------------------------------------
    {
        namespace D = ns::words::describe;
        auto frame = [] (float centroid, float flat, float loud, float voicing, float f0, float flux, float zShift)
        {
            D::Frame f; f.centroidHz = centroid; f.flatness = flat; f.loudDb = loud; f.voicing = voicing; f.f0 = f0; f.flux = flux; f.presence = 1;
            for (int j = 0; j < D::kLatent; ++j) f.z[j] = 0.1f * j + zShift;
            for (int b = 0; b < D::kMelBands; ++b) f.mel[b] = -20.0f - 0.5f * b;
            f.engines[0] = 1; f.bmu = 17; f.inputBmu = 18; f.qErr = 0.3f;
            return f;
        };
        D::Listener bright, dark, silent;
        for (int k = 0; k < 40; ++k) { bright.push (frame (4500, 0.4f, -14, 0.1f, 0, 3.0f, 0.4f * (k % 2)), 0.1); dark.push (frame (180, 0.003f, -30, 0.95f, 80, 0.1f, 0), 0.1); }
        for (int k = 0; k < 40; ++k) { auto f = frame (1000, 0.1f, -80, 0, 0, 0, 0); f.presence = 0; silent.push (f, 0.1); }
        const auto hb = bright.heard(), hd = dark.heard();
        CHECK (hb.valid && hd.valid && ! silent.heard().valid, "describe: a sound is measured, silence is not");
        CHECK (hb.axes[Bright] > 0.5f && hd.axes[Bright] < -0.5f && hb.axes[Noise] > 0.5f && hd.axes[Noise] < 0 && hd.axes[Heavy] > 0.3f && hd.axes[Drone] > 0.3f && hb.axes[Motion] > hd.axes[Motion],
               "describe: bright %.2f / %.2f, noise %.2f / %.2f, heavy %.2f, drone %.2f, motion %.2f / %.2f", hb.axes[Bright], hd.axes[Bright], hb.axes[Noise], hd.axes[Noise], hd.axes[Heavy], hd.axes[Drone], hb.axes[Motion], hd.axes[Motion]);
        int measured = 0; bool unmeasuredZero = true;
        for (int a = 0; a < kAxes; ++a) { measured += hb.mask[(size_t) a]; if (! D::measurable (a)) unmeasuredZero = unmeasuredZero && hb.mask[(size_t) a] == 0 && hb.axes[(size_t) a] == 0; }
        CHECK (measured == 13 && unmeasuredZero, "describe: 13 axes measured, the other 22 left alone (not guessed)");
        const auto d1 = D::describe (hb, bright.z, bright.bmu, bright.inputBmu, bright.qErr), d2 = D::describe (hb, bright.z, bright.bmu, bright.inputBmu, bright.qErr);
        CHECK (d1.words == d2.words && d1.axes == d2.axes && d1.confidence == d2.confidence, "describe: deterministic for the same telemetry");
        bool order = d1.words.size() == 8; for (size_t i = 1; i < d1.words.size(); ++i) order = order && d1.words[i].second <= d1.words[i - 1].second;
        CHECK (order, "describe: 8 closest words, best first (%s %.2f, %s %.2f, %s %.2f)", d1.words[0].first.c_str(), d1.words[0].second, d1.words[1].first.c_str(), d1.words[1].second, d1.words[2].first.c_str(), d1.words[2].second);
        const auto& L = Lexicon::get();
        const auto dd = D::describe (hd, dark.z, dark.bmu, dark.inputBmu, dark.qErr);
        auto mean = [&] (const D::Description& d, int a) { float s = 0; for (auto& [w, x] : d.words) s += L.vec (L.find (w))[(size_t) a]; return s / std::max<size_t> (1, d.words.size()); };
        CHECK (mean (d1, Bright) > mean (dd, Bright) + 0.2f && mean (d1, Noise) > mean (dd, Noise) && mean (dd, Drone) > mean (d1, Drone),
               "describe: the words follow the sound: bright noisy -> '%s' (mean bright %+.2f, noise %+.2f); dark drone -> '%s' (%+.2f, %+.2f, drone %+.2f)",
               d1.line.c_str(), mean (d1, Bright), mean (d1, Noise), dd.line.c_str(), mean (dd, Bright), mean (dd, Noise), mean (dd, Drone));
        // similarity is the cosine between the measured axes and the word's whole axis vector
        {
            const auto& v = L.vec (L.find (d1.words[0].first));
            double dot = 0, vv = 0, mm = 0;
            for (int a = 0; a < kAxes; ++a) { vv += v[(size_t) a] * v[(size_t) a]; if (hb.mask[(size_t) a]) { dot += v[(size_t) a] * hb.axes[(size_t) a]; mm += hb.axes[(size_t) a] * hb.axes[(size_t) a]; } }
            CHECK (std::abs (dot / std::sqrt (vv * mm) - d1.words[0].second) < 1e-5, "describe: the similarity is the cosine (measured axes vs the word's axes)");
        }
        CHECK (d1.confidence > 0 && d1.confidence <= 1 && std::abs (d1.confidence - std::max (0.0f, d1.words[0].second) / (1 + 0.3f)) < 1e-4f && d1.latent.size() == 4 && d1.bmu == 17,
               "describe: confidence %.2f = presence x best similarity / (1 + map error); the 4 latent dims that stand out; the node", d1.confidence);
        D::History h; h.add (d1, 0); h.add (d1, 1); h.add (dd, 2);
        CHECK (h.items.size() == 3 && h.items[1].change < 1e-6f && h.items[2].change > 0.5f, "describe: over time: unchanged %.3f, bright -> dark %.2f", h.items[1].change, h.items[2].change);
        // the personal lexicon reads into describe too
        std::vector<ns::words::personal::Use> u; for (int k = 0; k < 20; ++k) u.push_back ({ k, d1.words[0].first, w13::heard ({ { Bright, -1 }, { Noise, -1 } }) });
        auto PL = ns::words::personal::PersonalLexicon::learn (u);
        const auto d3 = D::describe (hb, bright.z, bright.bmu, bright.inputBmu, bright.qErr, &PL);
        float before = 0, after = 0; for (auto& [w, s] : d1.words) if (w == d1.words[0].first) before = s; for (auto& [w, s] : d3.words) if (w == d1.words[0].first) after = s;
        CHECK (after < before, "describe: read with the personal lexicon ('%s' learned dark: %.2f -> %s)", d1.words[0].first.c_str(), before, after > 0 ? std::to_string (after).c_str() : "out of the top 8");
    }
}
