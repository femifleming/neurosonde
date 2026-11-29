// Neurosonde radio — the station directories. The public KiwiSDR list (rx.linkfanel.net/kiwisdr_com.js: a
// comment header, "var kiwisdr_com =", then a JSON array with a trailing comma), searched, filtered and sorted
// by name / location / distance / listeners; and a browse-only directory of websdr.org stations (their audio
// is not used here: the WebSDR client's licence rules that out). websdr.org frames the list page and builds
// its table in the browser, so the parser takes: a frameset (returns the frame to follow), the rendered table
// (a saved copy of the page), or a JSON array of the same station objects. Maidenhead locators, distances.
#pragma once
#include "Kiwi.h"
#include <algorithm>
#include <cmath>
#include <set>
#include <string>
#include <vector>

namespace ns::radio
{
//==============================================================================
/** Maidenhead locator (4, 6 or 8 characters) -> centre of the square */
inline bool locatorToLatLon (std::string loc, double& lat, double& lon)
{
    loc = net::trim (loc);
    if (loc.size() < 4 || loc.size() % 2) return false;
    for (auto& c : loc) c = (char) std::toupper ((unsigned char) c);
    if (loc[0] < 'A' || loc[0] > 'R' || loc[1] < 'A' || loc[1] > 'R' || ! std::isdigit ((unsigned char) loc[2]) || ! std::isdigit ((unsigned char) loc[3])) return false;
    double lo = -180 + (loc[0] - 'A') * 20.0 + (loc[2] - '0') * 2.0, la = -90 + (loc[1] - 'A') * 10.0 + (loc[3] - '0') * 1.0;
    double wLo = 2.0, wLa = 1.0;
    if (loc.size() >= 6)
    {
        if (loc[4] < 'A' || loc[4] > 'X' || loc[5] < 'A' || loc[5] > 'X') return false;
        lo += (loc[4] - 'A') * (2.0 / 24); la += (loc[5] - 'A') * (1.0 / 24); wLo = 2.0 / 24; wLa = 1.0 / 24;
        if (loc.size() >= 8 && std::isdigit ((unsigned char) loc[6]) && std::isdigit ((unsigned char) loc[7]))
        { lo += (loc[6] - '0') * (wLo / 10); la += (loc[7] - '0') * (wLa / 10); wLo /= 10; wLa /= 10; }
    }
    lon = lo + wLo / 2; lat = la + wLa / 2;
    return true;
}
/** great-circle distance in km (NaN if either end is unknown) */
inline double distanceKm (double lat1, double lon1, double lat2, double lon2)
{
    if (std::isnan (lat1) || std::isnan (lat2)) return std::nan ("");
    const double r = dsp::kPi / 180, a = std::sin ((lat2 - lat1) * r / 2), b = std::sin ((lon2 - lon1) * r / 2);
    const double h = a * a + std::cos (lat1 * r) * std::cos (lat2 * r) * b * b;
    return 2 * 6371.0 * std::asin (std::min (1.0, std::sqrt (h)));
}

//==============================================================================
struct KiwiStation
{
    std::string id, name, url, location, antenna, hardware, version, grid, bandsText;
    double loKHz = 0, hiKHz = 30000;
    int users = 0, usersMax = 0, snr = -1, altitude = 0;
    double lat = std::nan (""), lon = std::nan ("");
    bool offline = false;
    bool full() const { return usersMax > 0 && users >= usersMax; }
    bool covers (double kHz) const { return kHz >= loKHz && kHz <= hiKHz; }
};

/** strips the JS wrapper and trailing commas (outside strings) so juce::JSON can read it */
inline std::string jsArrayToJson (const std::string& js)
{
    const auto a = js.find ('['), b = js.rfind (']');
    if (a == std::string::npos || b == std::string::npos || b < a) return {};
    std::string s = js.substr (a, b - a + 1), o;
    o.reserve (s.size());
    bool str = false, esc = false;
    for (size_t i = 0; i < s.size(); ++i)
    {
        const char c = s[i];
        if (str) { o += c; if (esc) esc = false; else if (c == '\\') esc = true; else if (c == '"') str = false; continue; }
        if (c == '"') { str = true; o += c; continue; }
        if (c == ',')
        {
            size_t j = i + 1; while (j < s.size() && std::isspace ((unsigned char) s[j])) ++j;
            if (j < s.size() && (s[j] == ']' || s[j] == '}')) continue;
        }
        o += c;
    }
    return o;
}

inline std::vector<KiwiStation> parseKiwiList (const std::string& js)
{
    std::vector<KiwiStation> out;
    const std::string json = jsArrayToJson (js);
    if (json.empty()) return out;
    const juce::var v = juce::JSON::parse (juce::String::fromUTF8 (json.c_str(), (int) json.size()));
    if (! v.isArray()) return out;
    out.reserve ((size_t) v.size());
    for (const auto& e : *v.getArray())
    {
        if (! e.isObject()) continue;
        auto str = [&] (const char* k) { return e[k].toString().toStdString(); };
        KiwiStation s;
        s.url = net::trim (str ("url"));
        if (! net::parseUrl (s.url).valid) continue;
        s.id = str ("id"); s.name = str ("name"); s.location = str ("loc"); s.antenna = str ("antenna"); s.hardware = str ("sdr_hw");
        s.version = str ("sw_version"); s.grid = str ("grid"); s.bandsText = str ("bands");
        s.users = std::atoi (str ("users").c_str()); s.usersMax = std::atoi (str ("users_max").c_str());
        s.snr = str ("snr").empty() ? -1 : std::atoi (str ("snr").c_str());
        s.altitude = std::atoi (str ("asl").c_str());
        s.offline = str ("offline") == "yes" || (! str ("status").empty() && str ("status") != "active");
        parseBands (s.bandsText, s.loKHz, s.hiKHz);
        if (! parseGps (str ("gps"), s.lat, s.lon)) locatorToLatLon (s.grid, s.lat, s.lon);
        out.push_back (std::move (s));
    }
    return out;
}

enum class StationSort : int { Name = 0, Location, Distance, Users, Free, Snr };
struct StationQuery
{
    std::string text;                  // matches name, location, antenna, url (case-insensitive)
    double coversKHz = -1;             // only receivers whose bands include this frequency
    bool hideFull = false, hideOffline = true, favouritesOnly = false;
    StationSort sort = StationSort::Distance;
    double fromLat = std::nan (""), fromLon = std::nan ("");
    const std::set<std::string>* favourites = nullptr;
};
inline bool containsNoCase (const std::string& hay, const std::string& needle)
{
    if (needle.empty()) return true;
    return net::toLower (hay).find (net::toLower (needle)) != std::string::npos;
}
/** indices into the list, filtered and sorted (stations without a position sort last by distance) */
inline std::vector<int> queryStations (const std::vector<KiwiStation>& list, const StationQuery& q)
{
    std::vector<int> r;
    std::vector<double> dist (list.size(), 1e9);
    for (int i = 0; i < (int) list.size(); ++i)
    {
        const auto& s = list[(size_t) i];
        if (q.hideOffline && s.offline) continue;
        if (q.hideFull && s.full()) continue;
        if (q.coversKHz >= 0 && ! s.covers (q.coversKHz)) continue;
        if (q.favouritesOnly && (q.favourites == nullptr || q.favourites->count (s.url) == 0)) continue;
        if (! q.text.empty() && ! (containsNoCase (s.name, q.text) || containsNoCase (s.location, q.text) || containsNoCase (s.antenna, q.text) || containsNoCase (s.url, q.text))) continue;
        const double d = distanceKm (q.fromLat, q.fromLon, s.lat, s.lon);
        dist[(size_t) i] = std::isnan (d) ? 1e9 : d;
        r.push_back (i);
    }
    auto byName = [&] (int a, int b) { return net::toLower (list[(size_t) a].name) < net::toLower (list[(size_t) b].name); };
    std::stable_sort (r.begin(), r.end(), [&] (int a, int b)
    {
        const auto& x = list[(size_t) a]; const auto& y = list[(size_t) b];
        switch (q.sort)
        {
            case StationSort::Name:     return byName (a, b);
            case StationSort::Location: return net::toLower (x.location) < net::toLower (y.location);
            case StationSort::Distance: return dist[(size_t) a] < dist[(size_t) b];
            case StationSort::Users:    return x.users != y.users ? x.users < y.users : byName (a, b);
            case StationSort::Free:     { const int fx = x.usersMax - x.users, fy = y.usersMax - y.users; return fx != fy ? fx > fy : byName (a, b); }
            case StationSort::Snr:      return x.snr != y.snr ? x.snr > y.snr : byName (a, b);
            default:                    return false;
        }
    });
    return r;
}
/** the k nearest receivers with room that are online (and cover kHz if >= 0) */
inline std::vector<int> nearestStations (const std::vector<KiwiStation>& list, double lat, double lon, int k, double coversKHz = -1)
{
    StationQuery q; q.hideFull = true; q.fromLat = lat; q.fromLon = lon; q.coversKHz = coversKHz; q.sort = StationSort::Distance;
    auto r = queryStations (list, q);
    r.erase (std::remove_if (r.begin(), r.end(), [&] (int i) { return std::isnan (list[(size_t) i].lat); }), r.end());
    if ((int) r.size() > k) r.resize ((size_t) k);
    return r;
}
inline bool inNetherlands (const KiwiStation& s)
{
    const std::string t = net::toLower (s.location + " | " + s.name);
    return t.find ("netherland") != std::string::npos || t.find ("nederland") != std::string::npos || t.find ("holland") != std::string::npos
        || t.find (", nl") != std::string::npos || t.find (" nl ") != std::string::npos;
}
/** a sensible default: online, room for two more, covering 0-30 MHz, in the Netherlands near Twente if any,
    else the nearest in Europe; -1 if the list is empty */
inline int chooseDefaultStation (const std::vector<KiwiStation>& list, double lat = 52.24, double lon = 6.85)
{
    int best = -1; double bestScore = 1e18;
    for (int i = 0; i < (int) list.size(); ++i)
    {
        const auto& s = list[(size_t) i];
        if (s.offline || s.usersMax <= 0 || s.users > s.usersMax - 2 || s.loKHz > 150 || s.hiKHz < 29000) continue;
        double d = distanceKm (lat, lon, s.lat, s.lon);
        if (std::isnan (d)) d = 5000;
        const double score = d + (inNetherlands (s) ? 0 : 2000) + 40.0 * s.users - 2.0 * std::max (0, s.snr);
        if (score < bestScore) { bestScore = score; best = i; }
    }
    return best;
}
/** used when no list could be fetched or cached */
inline const std::vector<std::string>& fallbackReceivers()
{
    static const std::vector<std::string> f { "http://212.204.138.247:8073", "http://21366.proxy.kiwisdr.com", "http://82.139.82.247:8073" };
    return f;
}

//==============================================================================
/** a websdr.org station (browse only) */
struct WebSdrBand { double loMHz = 0, hiMHz = 0; std::string antenna; };
struct WebSdrStation
{
    std::string description, url, locator;
    int users = -1;
    double lat = std::nan (""), lon = std::nan ("");
    std::vector<WebSdrBand> bands;
    bool covers (double kHz) const { for (auto& b : bands) if (kHz >= b.loMHz * 1000 && kHz <= b.hiMHz * 1000) return true; return false; }
};
struct WebSdrDirectory
{
    std::vector<WebSdrStation> stations;
    std::string followUrl;     // set when the page was the websdr.org frameset
};

inline std::string stripTags (const std::string& h)
{
    std::string o; bool tag = false;
    for (char c : h) { if (c == '<') tag = true; else if (c == '>') tag = false; else if (! tag) o += c; }
    const juce::String dec = juce::String (o).replace ("&amp;", "&").replace ("&nbsp;", " ").replace ("&lt;", "<").replace ("&gt;", ">").replace ("&quot;", "\"").replace ("&#39;", "'");
    return net::trim (dec.toStdString());
}
/** the value of attribute name in a tag's text (quoted with ' or ", or bare) */
inline std::string attrOf (const std::string& tag, const std::string& name)
{
    const std::string lt = net::toLower (tag);
    size_t p = 0;
    while ((p = lt.find (name, p)) != std::string::npos)
    {
        const bool boundary = p == 0 || std::isspace ((unsigned char) lt[p - 1]);
        size_t q = p + name.size();
        while (q < lt.size() && std::isspace ((unsigned char) lt[q])) ++q;
        if (! boundary || q >= lt.size() || lt[q] != '=') { p += name.size(); continue; }
        ++q; while (q < lt.size() && std::isspace ((unsigned char) lt[q])) ++q;
        if (q >= tag.size()) return {};
        if (tag[q] == '"' || tag[q] == '\'') { const char d = tag[q]; const auto e = tag.find (d, q + 1); return tag.substr (q + 1, e == std::string::npos ? std::string::npos : e - q - 1); }
        size_t e = q; while (e < tag.size() && ! std::isspace ((unsigned char) tag[e]) && tag[e] != '>') ++e;
        return tag.substr (q, e - q);
    }
    return {};
}
/** "3.500 - 3.800 MHz" */
inline bool parseMHzRange (const std::string& t, double& lo, double& hi)
{
    const auto m = net::toLower (t).find ("mhz");
    if (m == std::string::npos) return false;
    return std::sscanf (t.c_str(), " %lf - %lf", &lo, &hi) == 2 && hi >= lo;
}
inline void parseWebSdrJson (const std::string& text, WebSdrDirectory& d)
{
    const std::string json = jsArrayToJson (text);
    const juce::var v = juce::JSON::parse (juce::String::fromUTF8 (json.c_str(), (int) json.size()));
    if (! v.isArray()) return;
    for (const auto& e : *v.getArray())
    {
        if (! e.isObject()) continue;
        WebSdrStation s;
        s.url = e["url"].toString().toStdString();
        s.description = stripTags (e["desc"].toString().toStdString());
        s.locator = e["qth"].toString().toStdString();
        s.users = e.hasProperty ("users") ? (int) e["users"].toString().getIntValue() : -1;
        if (e.hasProperty ("lat") && e.hasProperty ("lon")) { s.lat = (double) e["lat"]; s.lon = (double) e["lon"]; }
        else locatorToLatLon (s.locator, s.lat, s.lon);
        if (const auto* bands = e["bands"].getArray())
            for (const auto& b : *bands)
                if (b.isObject()) s.bands.push_back ({ (double) b["l"], (double) b["h"], stripTags (b["a"].toString().toStdString()) });
        if (! s.url.empty()) d.stations.push_back (std::move (s));
    }
}
/** parses websdr.org (frameset, rendered table, or JSON array) */
inline WebSdrDirectory parseWebSdrPage (const std::string& html)
{
    WebSdrDirectory d;
    const std::string lo = net::toLower (html);
    // a JSON answer (starts with an array, possibly after a prefix)
    {
        size_t p = 0; while (p < html.size() && std::isspace ((unsigned char) html[p])) ++p;
        if (p < html.size() && (html[p] == '[' || (lo.find ("<html") == std::string::npos && lo.find ('[') != std::string::npos && lo.find ("\"url\"") != std::string::npos)))
        { parseWebSdrJson (html, d); return d; }
    }
    // the frameset
    if (lo.find ("<frameset") != std::string::npos)
    {
        const auto f = lo.find ("<frame ");
        if (f != std::string::npos) { const auto e = html.find ('>', f); d.followUrl = attrOf (html.substr (f, e - f), "src"); }
        return d;
    }
    // an inline array: var sdrs = [ ... ];
    {
        const auto v = lo.find ("var sdrs");
        if (v != std::string::npos)
        {
            const auto a = html.find ('[', v), e = html.find ("];", v);
            if (a != std::string::npos && e != std::string::npos && e > a) parseWebSdrJson (html.substr (a, e - a + 1), d);
            if (! d.stations.empty()) return d;
        }
    }
    // the rendered table: one station per "int2" cell, then its band and antenna cells
    std::set<std::string> seen;
    size_t p = 0;
    while ((p = lo.find ("int2", p)) != std::string::npos)
    {
        const size_t tagStart = lo.rfind ("<td", p);
        const size_t cellStart = html.find ('>', p);
        if (tagStart == std::string::npos || cellStart == std::string::npos) break;
        const size_t cellEnd = lo.find ("</td", cellStart);
        const size_t next = lo.find ("int2", p + 4);
        const size_t stationEnd = next == std::string::npos ? html.size() : lo.rfind ("<tr", next) == std::string::npos ? next : std::max (lo.rfind ("<tr", next), cellEnd);
        p = next == std::string::npos ? html.size() : next;
        if (cellEnd == std::string::npos) break;
        const std::string cell = html.substr (cellStart + 1, cellEnd - cellStart - 1);
        const std::string cl = net::toLower (cell);
        WebSdrStation s;
        const auto br = cl.find ("<br");
        s.description = stripTags (cell.substr (0, br));
        const auto a = cl.find ("<a ");
        if (a != std::string::npos) s.url = attrOf (cell.substr (a, cell.find ('>', a) - a), "href");
        const auto aEnd = cl.find ("</a>");
        if (aEnd != std::string::npos)
        {
            const auto br2 = cl.find ("<br", aEnd);
            if (br2 != std::string::npos)
            {
                const std::string tail = stripTags (cell.substr (cell.find ('>', br2) + 1));
                const auto semi = tail.rfind (';');
                s.locator = net::trim (tail.substr (0, semi));
                if (semi != std::string::npos) s.users = std::atoi (tail.c_str() + semi + 1);
            }
        }
        if (s.url.empty() || seen.count (s.url)) continue;
        locatorToLatLon (s.locator, s.lat, s.lon);
        // band and antenna cells after the station's own cell
        size_t q = lo.find ("</table>", cellEnd);
        if (q == std::string::npos || q > stationEnd) q = cellEnd;
        std::string antenna;
        while ((q = lo.find ("<td", q)) != std::string::npos && q < stationEnd)
        {
            const size_t te = html.find ('>', q);
            if (te == std::string::npos) break;
            const std::string tag = html.substr (q, te - q);
            const size_t ce = lo.find ("</td", te);
            const std::string text = stripTags (html.substr (te + 1, (ce == std::string::npos ? html.size() : ce) - te - 1));
            q = te;
            const std::string cls = net::toLower (attrOf (tag, "class"));
            if (cls.find ("onerxmarker") != std::string::npos || cls.find ("separation") != std::string::npos) continue;
            double l = 0, h = 0;
            if (parseMHzRange (text, l, h)) s.bands.push_back ({ l, h, antenna });
            else if (! text.empty() && ! s.bands.empty()) { s.bands.back().antenna = text; antenna = text; }
        }
        seen.insert (s.url);
        d.stations.push_back (std::move (s));
    }
    return d;
}
} // namespace ns::radio
