#pragma once
// (1.3 words) ns::words::sources — outside text into the words. JUCE-free, header-only C++20.
//
// Every source ends as plain text in "the wire": a short rolling text (the newest items, a few hundred words) that the
// word engine reads exactly as it reads the patch notes — the same lexicon, the same 35 axes, the same mapping onto the
// parameters — as a second layer under the notes, each source's words weighted by its own influence. This file holds the
// parts that do not need JUCE, so the tests can run them on fixtures:
//   * text clean-up (entities, tags, links, codes), splitting into chunks a few sentences long,
//   * RSS 2.0 / RSS 1.0 / Atom items (title + description / summary),
//   * the NWS Area Forecast Discussion (its product text: the header, the watches / warnings list and the
//     forecasters' initials left out),
//   * SAME headers (the event, its level and who sent it, as words; the county codes are left out),
//   * the decoded-text inbox: lines written by an outside decoder (WSJT-X's ALL.TXT for FT8 / FT4 / JT65 …, fldigi or
//     any program for CW / RTTY / PSK, as "MODE: text" or plain lines). Neurosonde decodes none of these modes
//     itself: the inbox is the interface for programs that do.
//   * the wire's weighting (each item's words scaled by its source's influence), and its reader for the audio thread
//     (no allocation, no locks).
#include "Story.h"
#include <cctype>
#include <deque>

namespace ns::words::sources
{
enum Kind { kFile, kRss, kNws, kSame, kJournal, kSpeech, kInbox, kKinds };
inline const char* kindName (int k)
{
    static const char* n[] = { "text files", "rss feeds", "nws discussion", "same headers", "journal", "speech", "decoded inbox" };
    return k >= 0 && k < kKinds ? n[k] : "?";
}
inline const char* kindTag (int k)
{
    static const char* n[] = { "file", "rss", "nws", "same", "journal", "speech", "inbox" };
    return k >= 0 && k < kKinds ? n[k] : "?";
}

//==============================================================================
namespace detail
{
inline void putUtf8 (std::string& o, uint32_t cp)
{
    if (cp < 0x80) o += (char) cp;
    else if (cp < 0x800) { o += (char) (0xC0 | (cp >> 6)); o += (char) (0x80 | (cp & 0x3F)); }
    else if (cp < 0x10000) { o += (char) (0xE0 | (cp >> 12)); o += (char) (0x80 | ((cp >> 6) & 0x3F)); o += (char) (0x80 | (cp & 0x3F)); }
    else { o += (char) (0xF0 | (cp >> 18)); o += (char) (0x80 | ((cp >> 12) & 0x3F)); o += (char) (0x80 | ((cp >> 6) & 0x3F)); o += (char) (0x80 | (cp & 0x3F)); }
}
inline bool ieq (std::string_view a, std::string_view b)
{
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) if (std::tolower ((unsigned char) a[i]) != std::tolower ((unsigned char) b[i])) return false;
    return true;
}
inline std::string trim (std::string_view s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::isspace ((unsigned char) s[a])) ++a;
    while (b > a && std::isspace ((unsigned char) s[b - 1])) --b;
    return std::string (s.substr (a, b - a));
}
} // namespace detail

/** &amp; &lt; &gt; &quot; &apos; &nbsp; &#NNN; &#xHH; -> UTF-8 (unknown entities are kept as they are) */
inline std::string decodeEntities (std::string_view s)
{
    std::string o; o.reserve (s.size());
    for (size_t i = 0; i < s.size(); ++i)
    {
        if (s[i] != '&') { o += s[i]; continue; }
        const size_t semi = s.find (';', i);
        if (semi == std::string_view::npos || semi - i > 10) { o += '&'; continue; }
        const std::string_view e = s.substr (i + 1, semi - i - 1);
        uint32_t cp = 0; bool ok = true;
        if (e == "amp") cp = '&'; else if (e == "lt") cp = '<'; else if (e == "gt") cp = '>'; else if (e == "quot") cp = '"';
        else if (e == "apos") cp = '\''; else if (e == "nbsp") cp = ' '; else if (e == "mdash") cp = 0x2014; else if (e == "ndash") cp = 0x2013;
        else if (e == "hellip") cp = 0x2026; else if (e == "rsquo" || e == "lsquo") cp = '\''; else if (e == "rdquo" || e == "ldquo") cp = '"';
        else if (e.size() >= 2 && e[0] == '#')
        {
            const bool hex = e[1] == 'x' || e[1] == 'X';
            const std::string num (e.substr (hex ? 2 : 1));
            char* end = nullptr; cp = (uint32_t) std::strtoul (num.c_str(), &end, hex ? 16 : 10);
            ok = end != num.c_str() && cp > 0 && cp < 0x110000;
        }
        else ok = false;
        if (! ok) { o += '&'; continue; }
        detail::putUtf8 (o, cp); i = semi;
    }
    return o;
}

/** markup out: <![CDATA[...]]> unwrapped, tags (and <script> / <style> bodies) removed, block tags become line breaks */
inline std::string stripTags (std::string_view s)
{
    std::string o; o.reserve (s.size());
    for (size_t i = 0; i < s.size();)
    {
        if (s.compare (i, 9, "<![CDATA[") == 0)
        {
            const size_t e = s.find ("]]>", i + 9);
            const auto inner = s.substr (i + 9, (e == std::string_view::npos ? s.size() : e) - i - 9);
            o += stripTags (inner);
            i = e == std::string_view::npos ? s.size() : e + 3; continue;
        }
        if (s[i] == '<')
        {
            const size_t e = s.find ('>', i);
            if (e == std::string_view::npos) break;
            std::string_view tag = s.substr (i + 1, e - i - 1);
            size_t n = 0; while (n < tag.size() && (std::isalnum ((unsigned char) tag[n]) || tag[n] == '/')) ++n;
            const std::string_view name = tag.substr (0, n);
            if (detail::ieq (name, "script") || detail::ieq (name, "style"))
            {
                const std::string close = "</" + std::string (name);
                size_t c = e;
                for (; c < s.size(); ++c) if (s[c] == '<' && c + close.size() <= s.size() && detail::ieq (s.substr (c, close.size()), close)) break;
                const size_t ce = s.find ('>', c);
                i = ce == std::string_view::npos ? s.size() : ce + 1; continue;
            }
            for (const char* b : { "p", "/p", "br", "br/", "div", "/div", "li", "/li", "h1", "h2", "h3", "/h1", "/h2", "/h3", "tr", "blockquote" })
                if (detail::ieq (name, b)) { o += '\n'; break; }
            o += ' ';
            i = e + 1; continue;
        }
        o += s[i++];
    }
    return o;
}

/** one clean line of words: control characters and links out, whitespace collapsed; `noCodes` also drops numbers and
    tokens that mix letters and digits (temperatures, zone codes, call signs: in the words, numbers set the ring size, and
    codes mean nothing); at most `maxChars` (cut at a word) */
inline std::string clean (std::string_view in, bool noCodes = false, size_t maxChars = 800)
{
    std::string s; s.reserve (in.size());
    for (unsigned char c : in) s += (c < 0x20 || c == 0x7F) ? ' ' : (char) c;
    std::string out; out.reserve (s.size());
    size_t i = 0; bool afterNumber = false;
    while (i < s.size())
    {
        while (i < s.size() && s[i] == ' ') ++i;
        size_t j = i; while (j < s.size() && s[j] != ' ') ++j;
        if (j == i) break;
        std::string_view tok (s.data() + i, j - i);
        i = j;
        if (tok.find ("://") != std::string_view::npos || tok.substr (0, 4) == "www." || tok.find ('@') != std::string_view::npos) continue;
        if (noCodes)
        {
            bool digit = false;
            for (unsigned char c : tok) if (std::isdigit (c)) digit = true;
            if (digit)
            {
                // keep the punctuation that ends a sentence when a number ends it
                const char last = tok.back();
                if (last == '.' || last == '!' || last == '?' || last == ';') { if (! out.empty() && out.back() != '.') out += '.'; }
                afterNumber = true;
                continue;
            }
            if (tok.find ('>') != std::string_view::npos || tok.find ('/') != std::string_view::npos) { afterNumber = false; continue; }
            // the unit of a number just dropped ("34 kt", "45 mph", "4:30 pm")
            if (afterNumber)
            {
                std::string u; for (char c : tok) if (std::isalpha ((unsigned char) c)) u += (char) std::tolower ((unsigned char) c);
                static const char* units[] = { "kt", "kts", "knots", "mph", "kph", "km", "kmh", "mi", "nm", "ft", "feet", "m", "cm", "mm", "inch", "inches", "mb", "hpa",
                                               "f", "c", "deg", "degrees", "pm", "am", "utc", "z", "est", "edt", "cst", "cdt", "mst", "pst", "gmt", "percent", "db", "dbm", "khz", "mhz", "hz", "w" };
                bool unit = false; for (const char* x : units) if (u == x) unit = true;
                afterNumber = false;
                if (unit) { const char last = tok.back(); if ((last == '.' || last == '!' || last == '?' || last == ';') && ! out.empty() && out.back() != '.') out += '.'; continue; }
            }
        }
        if (! out.empty()) out += ' ';
        out += tok;
        if (out.size() >= maxChars) { while (! out.empty() && out.back() != ' ') out.pop_back(); break; }
    }
    return detail::trim (out);
}

/** lowercase ASCII letters (AFDs and SAME are often all capitals; the word engine folds case anyway, this is for show) */
inline std::string lower (std::string s) { for (auto& c : s) c = (char) std::tolower ((unsigned char) c); return s; }

/** text -> chunks of whole sentences, each at most `maxWords` words (a sentence longer than that is cut) */
inline std::vector<std::string> chunks (std::string_view text, int maxWords = 40)
{
    std::vector<std::string> out; std::string cur; int curWords = 0;
    std::string sentence; int sw = 0;
    auto endSentence = [&] {
        const auto t = detail::trim (sentence); sentence.clear();
        if (t.empty()) { sw = 0; return; }
        if (curWords > 0 && curWords + sw > maxWords) { out.push_back (detail::trim (cur)); cur.clear(); curWords = 0; }
        cur += (cur.empty() ? "" : " ") + t; curWords += sw; sw = 0;
        if (curWords >= maxWords) { out.push_back (detail::trim (cur)); cur.clear(); curWords = 0; }
    };
    bool inWord = false;
    for (size_t i = 0; i < text.size(); ++i)
    {
        const char c = text[i];
        const bool space = c == ' ' || c == '\n' || c == '\t' || c == '\r';
        if (! space && ! inWord) { ++sw; inWord = true; if (sw > maxWords) { endSentence(); ++sw; } }
        if (space) inWord = false;
        sentence += (c == '\n' || c == '\r' || c == '\t') ? ' ' : c;
        if (c == '.' || c == '!' || c == '?' || c == '\n') { if (c == '\n' && detail::trim (sentence).empty()) continue; endSentence(); }
    }
    endSentence();
    if (! detail::trim (cur).empty()) out.push_back (detail::trim (cur));
    return out;
}

//==============================================================================
// RSS / Atom
struct FeedItem { std::string title, text, id; };

namespace detail
{
/** the inner text of the first <tag ...>...</tag> inside [from, to) (namespaced tags such as content:encoded allowed) */
inline std::string_view element (std::string_view s, std::string_view tag)
{
    size_t p = 0;
    while ((p = s.find ('<', p)) != std::string_view::npos)
    {
        if (s.compare (p + 1, tag.size(), tag) == 0)
        {
            const char after = p + 1 + tag.size() < s.size() ? s[p + 1 + tag.size()] : '>';
            if (after == '>' || after == ' ' || after == '/' || after == '\t' || after == '\n')
            {
                const size_t gt = s.find ('>', p);
                if (gt == std::string_view::npos) return {};
                if (s[gt - 1] == '/') return {};   // <tag/>
                const std::string close = "</" + std::string (tag) + ">";
                // the closing tag that is not inside a CDATA section
                size_t q = gt + 1;
                for (;;)
                {
                    const size_t cd = s.find ("<![CDATA[", q), cl = s.find (close, q);
                    if (cl == std::string_view::npos) return {};
                    if (cd != std::string_view::npos && cd < cl) { const size_t ce = s.find ("]]>", cd); if (ce == std::string_view::npos) return {}; q = ce + 3; continue; }
                    return s.substr (gt + 1, cl - gt - 1);
                }
            }
        }
        ++p;
    }
    return {};
}
/** an attribute of the first <tag ...> (Atom's <link href="...">) */
inline std::string attribute (std::string_view s, std::string_view tag, std::string_view attr)
{
    const size_t p = s.find ("<" + std::string (tag));
    if (p == std::string_view::npos) return {};
    const size_t gt = s.find ('>', p);
    const auto head = s.substr (p, (gt == std::string_view::npos ? s.size() : gt) - p);
    const size_t a = head.find (std::string (attr) + "=\"");
    if (a == std::string_view::npos) return {};
    const size_t b = head.find ('"', a + attr.size() + 2);
    return b == std::string_view::npos ? std::string() : std::string (head.substr (a + attr.size() + 2, b - a - attr.size() - 2));
}
inline std::string textOf (std::string_view inner)
{
    const auto t = decodeEntities (stripTags (decodeEntities (stripTags (inner))));   // (descriptions are often escaped HTML)
    std::string o; o.reserve (t.size()); bool space = false;
    for (char c : t)
    {
        const bool ws = c == ' ' || c == '\n' || c == '\r' || c == '\t';
        if (ws) { space = ! o.empty(); continue; }
        if (space) { o += ' '; space = false; }
        o += c;
    }
    return o;
}
} // namespace detail

/** the items of an RSS 2.0 / RSS 1.0 / Atom document, in document order (newest first in nearly every feed) */
inline std::vector<FeedItem> parseFeed (std::string_view xml)
{
    std::vector<FeedItem> out;
    const bool atom = xml.find ("<entry") != std::string_view::npos && xml.find ("<item") == std::string_view::npos;
    const std::string open = atom ? "<entry" : "<item", close = atom ? "</entry>" : "</item>";
    size_t p = 0;
    while ((p = xml.find (open, p)) != std::string_view::npos)
    {
        const char after = p + open.size() < xml.size() ? xml[p + open.size()] : '>';
        if (after != '>' && after != ' ' && after != '\n' && after != '\t' && after != '\r') { ++p; continue; }
        const size_t e = xml.find (close, p);
        if (e == std::string_view::npos) break;
        const auto body = xml.substr (p, e - p);
        p = e + close.size();
        FeedItem it;
        it.title = detail::textOf (detail::element (body, "title"));
        std::string_view d = detail::element (body, atom ? "summary" : "description");
        if (d.empty()) d = detail::element (body, "content:encoded");
        if (d.empty()) d = detail::element (body, "content");
        it.text = detail::textOf (d);
        it.id = detail::trim (decodeEntities (stripTags (detail::element (body, atom ? "id" : "guid"))));
        if (it.id.empty()) it.id = detail::trim (decodeEntities (stripTags (detail::element (body, "link"))));
        if (it.id.empty() && atom) it.id = detail::attribute (body, "link", "href");
        if (it.id.empty()) it.id = it.title;
        if (it.title.empty() && it.text.empty()) continue;
        out.push_back (std::move (it));
    }
    return out;
}

/** a feed item as words: the title, then the description (the title is not repeated when the description starts with it) */
inline std::string feedItemText (const FeedItem& it, size_t maxChars = 600)
{
    std::string t = it.title;
    if (! it.text.empty() && it.text.rfind (it.title, 0) != 0) t += (t.empty() || t.back() == '.' ? " " : ". ") + it.text;
    else if (! it.text.empty()) t = it.text;
    return clean (t, true, maxChars);
}

//==============================================================================
// the NWS Area Forecast Discussion

/** the forecasters' discussion as plain sentences: (title, text) per section, the WMO / AWIPS header, the watches /
    warnings / advisories list (zone codes), "&&" / "$$" and the forecasters' initials left out; lowercase */
inline std::vector<std::pair<std::string, std::string>> afdSections (std::string_view productText)
{
    std::vector<std::pair<std::string, std::string>> out;
    std::string title, body; bool started = false, skip = false;
    auto flush = [&] {
        if (started && ! skip)
        {
            const auto t = clean (body, true, 4000);
            if (! t.empty()) out.push_back ({ lower (title), lower (t) });
        }
        title.clear(); body.clear();
    };
    size_t p = 0;
    while (p <= productText.size())
    {
        size_t e = productText.find ('\n', p); if (e == std::string_view::npos) e = productText.size();
        const std::string line = detail::trim (productText.substr (p, e - p));
        p = e + 1;
        if (line == "$$") { flush(); started = false; break; }
        if (line == "&&") { flush(); skip = false; continue; }
        if (line.size() > 3 && line[0] == '.' && std::isalpha ((unsigned char) line[1]))
        {
            const size_t dots = line.find ("...");
            if (dots != std::string::npos)
            {
                flush(); started = true;
                title = line.substr (1, dots - 1);
                const auto up = lower (title);
                skip = up.find ("watches") != std::string::npos || up.find ("warnings") != std::string::npos || up.find ("advisories") != std::string::npos;
                body = line.substr (dots + 3) + " ";
                continue;
            }
        }
        if (started) body += line + (line.empty() ? "\n" : " ");
        if (p > productText.size()) break;
    }
    flush();
    return out;
}
/** all of it as one text */
inline std::string afdText (std::string_view productText)
{
    std::string t;
    for (auto& [title, body] : afdSections (productText)) t += (t.empty() ? "" : " ") + body;
    return t;
}

/** a string field of a JSON object, unescaped (\n \" \\ \/ \t \uXXXX): enough to read an api.weather.gov product without
    a JSON library (the plug-in itself goes through weather::parseNwsProduct) */
inline std::string jsonStringField (std::string_view json, std::string_view key)
{
    const std::string k = "\"" + std::string (key) + "\"";
    size_t p = json.find (k);
    if (p == std::string_view::npos) return {};
    p = json.find (':', p + k.size()); if (p == std::string_view::npos) return {};
    p = json.find ('"', p); if (p == std::string_view::npos) return {};
    std::string o;
    for (size_t i = p + 1; i < json.size(); ++i)
    {
        const char c = json[i];
        if (c == '"') return o;
        if (c != '\\' || i + 1 >= json.size()) { o += c; continue; }
        const char n = json[++i];
        switch (n)
        {
            case 'n': o += '\n'; break; case 't': o += '\t'; break; case 'r': break; case 'b': case 'f': o += ' '; break;
            case 'u':
                if (i + 4 < json.size()) { detail::putUtf8 (o, (uint32_t) std::strtoul (std::string (json.substr (i + 1, 4)).c_str(), nullptr, 16)); i += 4; }
                break;
            default: o += n;
        }
    }
    return o;
}

//==============================================================================
// SAME headers (decoded by weather/Same.h from the NOAA Weather Radio audio): the event as words

/** a decoded header as plain fields (weather::same::Header's), so this stays independent of the decoder */
struct SameInfo
{
    std::string originator, event, eventName, level;   // "WXR", "TOR", "Tornado Warning", "warning"
    int purgeMinutes = 0;
    bool alarmTone = false;                             // the 1050 Hz warning alarm (no header)
};

/** what an event is, in words the lexicon knows (an interpretation of the event code, not the broadcast's own text) */
inline const char* sameEventWords (std::string_view ev)
{
    struct E { const char* codes; const char* words; };
    static const E table[] = {
        { "TOR TOA", "a violent turning storm, roaring wind, debris, danger" },
        { "SVR SVA SVS", "thunder and lightning, hard rain, gusting wind" },
        { "FFW FFA FFS FLW FLA FLS", "rising water, a rushing flood, heavy rain" },
        { "WSW WSA", "a winter storm, snow and ice, cold wind" },
        { "BZW", "a blizzard, blinding snow, howling wind" },
        { "SQW", "a sudden squall of white snow" },
        { "HUW HUA HLS", "a vast spiralling storm, roaring wind and rain, the sea rising" },
        { "TRW TRA", "a tropical storm, warm heavy rain and wind" },
        { "HWW HWA EWW", "a high roaring wind" },
        { "FRW WFW WFA IFW", "fire, smoke and heat" },
        { "FZW FSW", "a hard freeze, ice, still cold" },
        { "DSW", "a storm of dust, dry wind" },
        { "SSW SSA", "the sea surging, rising water" },
        { "TSW TSA", "the sea rising, a wall of water" },
        { "CFW CFA", "the sea flooding the shore" },
        { "EQW", "the ground shaking, a deep rumble" },
        { "VOW", "fire and ash, a deep rumble" },
        { "AVW AVA", "snow falling from the mountain, a rumble" },
        { "LSW", "the earth sliding, falling stone" },
        { "DBW DBA", "water breaking through, a flood" },
        { "HMW CHW RHW NUW BHW", "an invisible poison, danger in the air" },
        { "CWW BWW FCW DEW", "a hidden sickness, care" },
        { "RWT RMT NPT DMO NAT NST", "a test, a steady tone, calm" },
        { "ADR NMN NIC TXB TXF TXO TXP", "an ordinary machine message" },
        { "SPS", "a weather statement, a change coming" },
        { "POS", "the power gone, darkness, silence" },
        { "TOE", "the lines gone quiet" },
        { "EAN EAT PEP", "a national emergency, a voice everywhere" },
        { "CAE MEP BLU LEW", "a search, someone missing, tension" },
        { "CDW CEM LAE SPW EVI EVA", "an emergency, shelter, people moving, tension" },
        { "IBW", "ice drifting at sea" },
    };
    for (const auto& e : table)
        for (std::string_view codes = e.codes; ! codes.empty();)
        {
            const size_t sp = codes.find (' ');
            if (codes.substr (0, sp) == ev) return e.words;
            if (sp == std::string_view::npos) break;
            codes.remove_prefix (sp + 1);
        }
    return nullptr;
}

/** a SAME event as a sentence of words: what it is, its level, who sent it, how long it lasts (no places: the county
    codes are left out) */
inline std::string sameText (const SameInfo& h)
{
    if (h.alarmTone) return "a long piercing alarm tone, danger, tension.";
    // the event's name without its level word ("Tornado Warning" -> "tornado"): the level is said in words below
    std::string name = lower (h.eventName.empty() ? h.event : h.eventName);
    for (const char* lv : { " warning", " watch", " statement", " emergency", " advisory", " message", " notification" })
        if (name.size() > std::strlen (lv) && name.compare (name.size() - std::strlen (lv), std::strlen (lv), lv) == 0) { name.resize (name.size() - std::strlen (lv)); break; }
    std::string s = name;
    if (const char* w = sameEventWords (h.event)) s += ": " + std::string (w);
    const std::string lv = lower (h.level);
    if (lv == "warning") s += ". an alarm, danger, now";
    else if (lv == "watch") s += ". waiting, tension";
    else if (lv == "emergency") s += ". an alarm, danger";
    else if (lv == "statement") s += ". a message";
    if (h.originator == "WXR") s += ", a machine voice";   // (NOAA Weather Radio speaks with a synthetic voice)
    if (h.purgeMinutes > 0) s += h.purgeMinutes <= 30 ? ", brief" : h.purgeMinutes >= 360 ? ", lasting long" : "";
    return clean (s + ".", true);
}

//==============================================================================
// the decoded-text inbox (an outside decoder writes, neurosonde reads)

struct InboxLine
{
    bool valid = false;
    std::string mode;      // "ft8", "cw", "rtty", "text" …
    std::string text;      // the decoded message (for FT8 & co.: the message field)
    float snr = -999;      // dB, when the decoder says (WSJT-X)
};

/** one line of an inbox file:
      WSJT-X ALL.TXT   "251203_120015    14.074 Rx FT8    -12  0.2 1234 CQ K1ABC FN42"
      tagged           "CW: cq test de …", "RTTY: …", "FT8: …", "PSK31: …", "[cw] …"
      anything else    plain text (mode "text") */
inline InboxLine parseInboxLine (std::string_view raw)
{
    InboxLine r;
    std::string line = detail::trim (raw);
    if (line.empty() || line[0] == '#') return r;
    // WSJT-X ALL.TXT: date_time  MHz  Rx|Tx  MODE  snr  dt  df  message
    {
        std::vector<std::string> t; size_t i = 0;
        while (i < line.size() && t.size() < 7)
        {
            while (i < line.size() && line[i] == ' ') ++i;
            size_t j = i; while (j < line.size() && line[j] != ' ') ++j;
            if (j > i) t.emplace_back (line.substr (i, j - i));
            i = j;
        }
        auto isNum = [] (const std::string& s) { if (s.empty()) return false; char* e = nullptr; std::strtod (s.c_str(), &e); return e && *e == 0; };
        if (t.size() == 7 && t[0].size() == 13 && t[0][6] == '_' && (t[2] == "Rx" || t[2] == "Tx") && isNum (t[1]) && isNum (t[4]) && isNum (t[5]) && isNum (t[6]))
        {
            r.valid = true; r.mode = lower (t[3]); r.snr = (float) std::strtod (t[4].c_str(), nullptr);
            r.text = detail::trim (std::string_view (line).substr (i));
            if (t[2] == "Tx") r.valid = false;   // (what the user's own station sent: not something heard)
            return r;
        }
    }
    // MODE: text  /  [mode] text
    static const char* modes[] = { "cw", "rtty", "ft8", "ft4", "jt65", "jt9", "wspr", "psk31", "psk", "olivia", "sstv", "fax", "navtex", "sitor", "js8", "text" };
    std::string head; std::string rest;
    if (line[0] == '[') { const size_t e = line.find (']'); if (e != std::string::npos) { head = line.substr (1, e - 1); rest = line.substr (e + 1); } }
    else if (const size_t c = line.find (':'); c != std::string::npos && c <= 8) { head = line.substr (0, c); rest = line.substr (c + 1); }
    if (! head.empty())
        for (const char* m : modes)
            if (lower (head) == m) { r.valid = true; r.mode = m; r.text = detail::trim (rest); return r; }
    r.valid = true; r.mode = "text"; r.text = line;
    return r;
}

/** FT8 / FT4 / JT messages are call signs, locators and reports, not language: only the words of the exchange are kept
    (CQ calling, DX distant, 73 parting, RR73 / RRR heard, QRZ who …) and the signal-to-noise ratio says how faint */
inline std::string exchangeWords (std::string_view message, float snr)
{
    std::string out;
    size_t i = 0;
    while (i < message.size())
    {
        while (i < message.size() && message[i] == ' ') ++i;
        size_t j = i; while (j < message.size() && message[j] != ' ') ++j;
        const std::string t (message.substr (i, j - i)); i = j;
        if (t.empty()) continue;
        const char* w = nullptr;
        if (t == "CQ") w = "calling";
        else if (t == "DX") w = "distant";
        else if (t == "73" || t == "RR73") w = t == "73" ? "parting" : "heard, parting";
        else if (t == "RRR" || t == "R") w = "heard";
        else if (t == "QRZ") w = "who";
        else if (t == "TNX" || t == "TU" || t == "TKS") w = "thanks";
        else if (t == "TEST" || t == "CONTEST") w = "race";
        else if (t == "POTA" || t == "SOTA") w = "a park, a summit";
        if (w) out += (out.empty() ? "" : " ") + std::string (w);
    }
    if (snr > -900)
        out += snr <= -18 ? " faint, buried in noise" : snr <= -8 ? " faint" : snr >= 5 ? " clear, strong" : "";
    return detail::trim (out);
}

/** an inbox line as words for the wire ("" when there is nothing to say) */
inline std::string inboxText (const InboxLine& l)
{
    if (! l.valid) return {};
    static const char* exchange[] = { "ft8", "ft4", "jt65", "jt9", "wspr", "js8", "q65", "msk144", "fst4" };
    for (const char* m : exchange) if (l.mode == m) return exchangeWords (l.text, l.snr);
    return clean (lower (l.text), true, 400);
}

//==============================================================================
// the wire: the newest items of every source, read by the word engine as a second layer under the notes

struct WireItem
{
    int source = 0;        // Kind
    std::string text;
    double time = 0;       // seconds (the hub's clock)
    float weight = 1;      // the source's influence when it arrived
};

/** the items' text joined into one, with each item's byte range (for the weights) */
struct WireText
{
    std::string text;
    struct Span { int begin = 0, end = 0; float weight = 1; int source = 0; };
    std::vector<Span> spans;
};
inline WireText joinWire (const std::deque<WireItem>& items)
{
    WireText w;
    for (const auto& it : items)
    {
        if (it.text.empty()) continue;
        if (! w.text.empty()) w.text += "\n";       // (a line break ends a sentence: items never run into each other)
        const int b = (int) w.text.size();
        w.text += it.text;
        w.spans.push_back ({ b, (int) w.text.size(), it.weight, it.source });
    }
    return w;
}

/** compile the wire, each word's meaning (and its weight in the normaliser) scaled by its item's weight */
inline std::shared_ptr<const Compiled> compileWire (const WireText& w, const std::vector<ParamInfo>& params, const MeaningOverlay* overlay = nullptr)
{
    auto base = compile (w.text, params, overlay);
    auto c = std::make_shared<Compiled> (*base);
    size_t s = 0;
    for (int i = 0; i < c->size(); ++i)
    {
        const int b = c->words[(size_t) i].byteBegin;
        while (s + 1 < w.spans.size() && b >= w.spans[s].end) ++s;
        const float wt = w.spans.empty() ? 1.0f : std::clamp (w.spans[s].weight, 0.0f, 1.0f);
        float* v = c->vec.data() + (size_t) i * kD;
        for (int d = 0; d < kD; ++d) v[d] *= wt;
        c->content[(size_t) i] *= wt;
    }
    c->whole.fill (0); c->wholeN = 0;
    for (int i = 0; i < c->size(); ++i)
    {
        const float r = c->repGlobal[(size_t) i]; const float* v = c->wordVec (i);
        for (int d = 0; d < kD; ++d) c->whole[(size_t) d] += r * v[d];
        c->wholeN += r * c->content[(size_t) i];
    }
    return c;
}

/** the wire's reading settings (the hub's, copied in per block) */
struct WireSettings
{
    float amount = 0.6f;       // "sources steer": like the notes' "words steer" (0 .. 1.5)
    bool readAlong = true;     // a reading cursor at `wpm`, or the whole wire at once
    float wpm = 140, window = 12;
    bool choices = false;      // may the wire switch engines and the other choices (off: only continuous controls)
    float holdSeconds = 30;    // after the last word is read the wire fades over this time (read along)
};

/** the audio thread's side: no allocation, no locks. The caller hands over the newest compiled wire (owned elsewhere and
    kept alive while read) with the absolute index of its first word, so the cursor stays on the same word when old
    items drop off the front. */
struct WireReader
{
    std::vector<float> off; std::vector<int> choice; EvalState state; float axes[kAxes] {};
    double readAbs = -1; double idle = 0; float fade = 0; double position = -1;
    void prepare (size_t nParams) { off.assign (nParams, 0.0f); choice.assign (nParams, -1); state.reset(); readAbs = -1; idle = 0; fade = 0; }
    /** play `seconds` of reading and evaluate; then off / choice hold this block's push (zeros / -1 when silent) */
    void process (const Compiled* c, int64_t firstAbs, double seconds, const WireSettings& s)
    {
        std::fill (off.begin(), off.end(), 0.0f); std::fill (choice.begin(), choice.end(), -1); std::fill (axes, axes + kAxes, 0.0f);
        position = -1;
        if (c == nullptr || c->size() == 0 || s.amount <= 0.001f || off.size() < c->params.size()) { fade = 0; return; }
        double pos = -1;
        float f = 1;
        if (s.readAlong)
        {
            const double end = (double) firstAbs + c->size();
            if (readAbs < (double) firstAbs) readAbs = (double) firstAbs;
            if (readAbs < end - 1e-3) { readAbs = std::min (end - 1e-3, readAbs + seconds * std::max (1.0f, s.wpm) / 60.0); idle = 0; }
            else idle += seconds;
            f = s.holdSeconds > 0 ? (float) std::exp (-idle / s.holdSeconds) : (idle > 0 ? 0.0f : 1.0f);
            pos = readAbs - (double) firstAbs;
        }
        fade = f; position = pos;
        if (f < 0.002f) return;
        evaluate (*c, pos, s.window, std::clamp (s.amount, 0.0f, 1.5f) * f, off.data(), choice.data(), axes, nullptr, &state);
        if (! s.choices) std::fill (choice.begin(), choice.end(), -1);
    }
};
} // namespace ns::words::sources
