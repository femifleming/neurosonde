// Neurosonde weather — NOAA Weather Radio as an audio input.
//
// Stations: the volunteer internet relays listed on https://wxradio.us/ (parsed from the page: call sign, frequency,
// city / state, provider, stream URL, quality), placed on the map with the NWS's own transmitter list
// (https://www.weather.gov/source/nwr/JS/CCL.js: call sign -> site, lat/lon, power, the SAME county codes served)
// and, failing that, by geocoding the city once. Both lists are cached (page 24 h, transmitters 30 days).
//
// Stream: one background thread connects (HTTP Icecast / Shoutcast MP3 through juce::WebInputStream, ICY metadata
// stripped and read), decodes with minimp3, mixes to mono and pushes into a lock-free FIFO; the audio thread pulls
// from it through an adaptive-ratio resampler that keeps the FIFO near its target fill (no drift, no glitches;
// prebuffers after an underrun). Reconnects with exponential back-off; status + reason strings for the UI.
// NWS "direct audio" entries are MP3 files: they are downloaded, played at real time, and replayed / refreshed.
//
// SAME: the decoded audio also feeds the SAME / EAS header decoder and the 1050 Hz alarm detector (Same.h);
// decoded headers are kept in a log with the area names from the transmitter list.
//
// Threading: render() / prepare() / setVolume() are for the audio thread (render: no locks, no allocation);
// everything else is for the UI / message thread. The destructor stops both worker threads within ~2 s.
// Every target that includes this header must also compile weather/Minimp3.cpp.
#pragma once
#include "Location.h"
#include "Net.h"
#include "Same.h"
#include "../../third_party/minimp3/minimp3.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <condition_variable>
#include <cstddef>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

namespace ns::weather
{
inline constexpr const char* kWxRadioAttribution = "NOAA Weather Radio relays listed by WXRadio.us / NOAAWeatherRadio.org (volunteer streams); transmitter data: National Weather Service";

//==============================================================================
struct NwrStation
{
    enum class Kind : int { Stream = 0, File, Inactive };
    Kind kind = Kind::Stream;
    std::string callSign, city, state, stateCode, provider, url, info;
    double frequencyMHz = kNaN;
    int quality = 0;                 // 0 unknown, 1 good, 2 great (the page's stars)
    bool alt = false;
    // from the NWS transmitter list
    std::string siteName, siteLocation, wfo, status, remarks, locationSource;
    double lat = kNaN, lon = kNaN, powerW = kNaN;
    std::vector<std::string> sameCodes;
    // filled by nearest()
    double distanceKm = kNaN, bearing = kNaN;

    std::string label() const
    {
        char f[32]; std::snprintf (f, sizeof (f), "%.3f", frequencyMHz);
        return (callSign.empty() ? std::string ("NWR") : callSign) + " " + f + " MHz — " + city + ", " + (stateCode.empty() ? state : stateCode)
             + (alt ? " (alt)" : "") + (kind == Kind::File ? " (NWS recording)" : "");
    }
};

/** presets: remember the chosen relay (enough to reconnect without the list) */
inline juce::var stationToVar (const NwrStation& s)
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("url", juce::String (s.url)); o->setProperty ("callSign", juce::String (s.callSign)); o->setProperty ("city", juce::String (s.city));
    o->setProperty ("state", juce::String (s.state)); o->setProperty ("stateCode", juce::String (s.stateCode)); o->setProperty ("provider", juce::String (s.provider));
    o->setProperty ("kind", (int) s.kind); o->setProperty ("alt", s.alt);
    if (isNum (s.frequencyMHz)) o->setProperty ("frequency", s.frequencyMHz);
    if (isNum (s.lat)) o->setProperty ("lat", s.lat);
    if (isNum (s.lon)) o->setProperty ("lon", s.lon);
    return juce::var (o);
}
inline NwrStation stationFromVar (const juce::var& v)
{
    NwrStation s;
    s.url = net::str (net::at (v, "url")); s.callSign = net::str (net::at (v, "callSign")); s.city = net::str (net::at (v, "city"));
    s.state = net::str (net::at (v, "state")); s.stateCode = net::str (net::at (v, "stateCode")); s.provider = net::str (net::at (v, "provider"));
    const double k = net::num (net::at (v, "kind"));
    s.kind = (isNum (k) && k >= 0 && k <= 2) ? (NwrStation::Kind) (int) k : NwrStation::Kind::Stream;
    s.alt = net::at (v, "alt").isBool() && (bool) net::at (v, "alt");
    s.frequencyMHz = net::num (net::at (v, "frequency")); s.lat = net::num (net::at (v, "lat")); s.lon = net::num (net::at (v, "lon"));
    return s;
}

struct Transmitter
{
    std::string callSign, siteName, siteLocation, siteState, frequency, status, wfo, remarks;
    double lat = kNaN, lon = kNaN, powerW = kNaN;
    std::vector<std::pair<std::string, std::string>> counties;   // SAME code -> "County, ST"
};

namespace detail
{
    inline std::string decodeEntities (std::string s)
    {
        static const std::pair<const char*, const char*> ents[] = { { "&amp;", "&" }, { "&lt;", "<" }, { "&gt;", ">" }, { "&quot;", "\"" }, { "&#39;", "'" },
            { "&#47;", "/" }, { "&mdash;", "-" }, { "&ndash;", "-" }, { "&nbsp;", " " }, { "&emsp;", " " }, { "&starf;", "" }, { "&star;", "" }, { "&#168;", "" } };
        for (auto& [a, b] : ents) { size_t p = 0; while ((p = s.find (a, p)) != std::string::npos) { s.replace (p, std::strlen (a), b); p += std::strlen (b); } }
        return s;
    }
    inline std::string stripTags (const std::string& s)
    {
        std::string o; bool in = false;
        for (char c : s) { if (c == '<') { in = true; o += ' '; } else if (c == '>') in = false; else if (! in) o += c; }
        return o;
    }
    inline std::string collapse (const std::string& s)
    {
        std::string o; bool sp = true;
        for (char c : s) { const bool ws = c == ' ' || c == '\t' || c == '\n' || c == '\r'; if (ws) { if (! sp) o += ' '; sp = true; } else { o += c; sp = false; } }
        while (! o.empty() && o.back() == ' ') o.pop_back();
        return o;
    }
    inline std::string attr (const std::string& tag, const char* name)
    {
        const std::string k = std::string (name) + "=\"";
        const auto p = tag.find (k);
        if (p == std::string::npos) return {};
        const auto e = tag.find ('"', p + k.size());
        return e == std::string::npos ? std::string() : tag.substr (p + k.size(), e - p - k.size());
    }
    inline bool isCallSign (const std::string& t)
    {
        if (t.size() < 4 || t.size() > 7) return false;
        size_t i = 0; while (i < t.size() && std::isupper ((unsigned char) t[i])) ++i;
        if (i < 2 || i > 3) return false;
        const size_t d = t.size() - i;
        if (d < 2 || d > 4) return false;
        for (; i < t.size(); ++i) if (! std::isdigit ((unsigned char) t[i])) return false;
        return true;
    }
    inline std::string lower (std::string s) { for (auto& c : s) c = (char) std::tolower ((unsigned char) c); return s; }
    inline std::string stateCodeFor (const std::string& name)
    {
        for (int f = 1; f < 79; ++f) if (name == same::stateName (f) && *same::stateAbbrev (f)) return same::stateAbbrev (f);
        return {};
    }
}

/** the station list on https://wxradio.us/ (<li data-path="URL" ... data-buy-url="..."><p><span class="pwsited">State</span>City 162.400 ...) */
inline std::vector<NwrStation> parseWxRadioPage (const std::string& html)
{
    std::vector<NwrStation> out;
    size_t pos = 0;
    while ((pos = html.find ("<li data-path=\"", pos)) != std::string::npos)
    {
        const size_t tagEnd = html.find ('>', pos);
        const size_t liEnd = html.find ("</li>", pos);
        if (tagEnd == std::string::npos || liEnd == std::string::npos) break;
        const std::string tag = html.substr (pos, tagEnd - pos + 1);
        const std::string inner = html.substr (tagEnd + 1, liEnd - tagEnd - 1);
        pos = liEnd + 5;
        NwrStation s;
        std::string url = detail::attr (tag, "data-path");
        const std::string buy = detail::attr (tag, "data-buy-url");
        const auto sp = inner.find ("class=\"pwsited\">");
        if (sp == std::string::npos) continue;
        const auto se = inner.find ("</span>", sp);
        if (se == std::string::npos) continue;
        s.state = detail::collapse (detail::decodeEntities (inner.substr (sp + 16, se - sp - 16)));
        if (s.state.empty()) continue;                     // announcements / promos, not stations
        s.stateCode = detail::stateCodeFor (s.state);
        std::string rest = detail::collapse (detail::decodeEntities (detail::stripTags (inner.substr (se + 7))));
        // "City Name 162.400 provider text"
        size_t fpos = std::string::npos;
        for (size_t i = 0; i + 7 <= rest.size(); ++i)
            if (rest.compare (i, 4, "162.") == 0 && std::isdigit ((unsigned char) rest[i + 4]) && std::isdigit ((unsigned char) rest[i + 5]) && std::isdigit ((unsigned char) rest[i + 6])
                && (i == 0 || rest[i - 1] == ' ')) { fpos = i; break; }
        if (fpos == std::string::npos) continue;
        s.city = detail::collapse (rest.substr (0, fpos));
        s.frequencyMHz = std::atof (rest.substr (fpos, 7).c_str());
        s.provider = detail::collapse (rest.substr (fpos + 7));
        while (! s.provider.empty() && (s.provider.back() == '*' || s.provider.back() == ' ')) s.provider.pop_back();
        if (inner.find ("Great Quality") != std::string::npos) s.quality = 2;
        else if (inner.find ("Good Quality") != std::string::npos) s.quality = 1;
        // kind + absolute URL
        if (url.rfind ("http", 0) != 0) url = "https://wxradio.us/" + url;
        s.url = url;
        if (url.find ("inactive.mp3") != std::string::npos) s.kind = NwrStation::Kind::Inactive;
        else if (url.find ("weather.gov/media/") != std::string::npos || url.find ("wxradio.us/content/audio") != std::string::npos) s.kind = NwrStation::Kind::File;
        else s.kind = NwrStation::Kind::Stream;
        s.info = buy;
        // call sign: a token of the URL path ("AL-Columbus-WXM32", "...-KIH24-alt", "khb36.mp3"), else ?site=
        std::string last = url.substr (url.find_last_of ('/') + 1);
        if (const auto dot = last.find ('.'); dot != std::string::npos) last = last.substr (0, dot);
        std::string tok;
        for (size_t i = 0; i <= last.size(); ++i)
        {
            if (i == last.size() || last[i] == '-' || last[i] == '_')
            {
                std::string up = tok; for (auto& c : up) c = (char) std::toupper ((unsigned char) c);
                if (detail::isCallSign (up)) s.callSign = up;
                if (tok.rfind ("alt", 0) == 0 || tok == "A") s.alt = true;
                tok.clear();
            }
            else tok += last[i];
        }
        if (s.callSign.empty()) { const auto sp2 = buy.find ("site="); if (sp2 != std::string::npos) s.callSign = buy.substr (sp2 + 5); }
        if (s.provider.find ("(alt)") != std::string::npos) s.alt = true;
        out.push_back (std::move (s));
    }
    return out;
}

/** the NWS transmitter list (CCL.js: KEY[n] = "value"; one entry per transmitter and county), keyed by call sign */
inline std::map<std::string, Transmitter> parseTransmitterList (const std::string& js)
{
    std::map<int, std::map<std::string, std::string>> rows;
    size_t pos = 0;
    while (pos < js.size())
    {
        size_t e = js.find ('\n', pos); if (e == std::string::npos) e = js.size();
        const std::string line = js.substr (pos, e - pos);
        pos = e + 1;
        const auto b = line.find ('['), c = line.find ("] = \"");
        if (b == std::string::npos || c == std::string::npos || c < b) continue;
        const auto q = line.rfind ('"');
        if (q == std::string::npos || q <= c + 5) { if (q != c + 4) continue; }
        const std::string key = line.substr (0, b);
        const int idx = std::atoi (line.substr (b + 1, c - b - 1).c_str());
        const std::string val = q > c + 5 ? line.substr (c + 5, q - c - 5) : std::string();
        rows[idx][key] = val;
    }
    std::map<std::string, Transmitter> out;
    for (auto& [i, r] : rows)
    {
        const auto call = r["CALLSIGN"];
        if (call.empty()) continue;
        auto& t = out[call];
        if (t.callSign.empty())
        {
            t.callSign = call; t.siteName = r["SITENAME"]; t.siteLocation = r["SITELOC"]; t.siteState = r["SITESTATE"]; t.frequency = r["FREQ"];
            t.status = r["STATUS"]; t.wfo = r["WFO"]; t.remarks = r["REMARKS"];
            t.lat = r["LAT"].empty() ? kNaN : std::atof (r["LAT"].c_str()); t.lon = r["LON"].empty() ? kNaN : std::atof (r["LON"].c_str());
            t.powerW = r["PWR"].empty() ? kNaN : std::atof (r["PWR"].c_str());
            if (t.lat == 0 && t.lon == 0) { t.lat = kNaN; t.lon = kNaN; }
        }
        if (! r["SAME"].empty()) t.counties.push_back ({ r["SAME"], r["COUNTY"] + ", " + r["ST"] });
    }
    return out;
}

inline std::string transmittersToJson (const std::map<std::string, Transmitter>& m)
{
    juce::Array<juce::var> arr;
    for (auto& [k, t] : m)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("call", juce::String (t.callSign)); o->setProperty ("site", juce::String (t.siteName)); o->setProperty ("loc", juce::String (t.siteLocation));
        o->setProperty ("st", juce::String (t.siteState)); o->setProperty ("freq", juce::String (t.frequency)); o->setProperty ("status", juce::String (t.status));
        o->setProperty ("wfo", juce::String (t.wfo)); o->setProperty ("remarks", juce::String (t.remarks));
        if (isNum (t.lat)) o->setProperty ("lat", t.lat);
        if (isNum (t.lon)) o->setProperty ("lon", t.lon);
        if (isNum (t.powerW)) o->setProperty ("pwr", t.powerW);
        juce::Array<juce::var> cs; for (auto& [c, n] : t.counties) { juce::Array<juce::var> p; p.add (juce::String (c)); p.add (juce::String::fromUTF8 (n.c_str())); cs.add (p); }
        o->setProperty ("counties", cs);
        arr.add (juce::var (o));
    }
    return juce::JSON::toString (juce::var (arr), true).toStdString();
}
inline std::map<std::string, Transmitter> transmittersFromJson (const std::string& json)
{
    std::map<std::string, Transmitter> m;
    const auto v = net::parseJson (json);
    for (int i = 0; v.isArray() && i < v.size(); ++i)
    {
        const auto& o = v[i];
        Transmitter t;
        t.callSign = net::str (net::at (o, "call")); t.siteName = net::str (net::at (o, "site")); t.siteLocation = net::str (net::at (o, "loc"));
        t.siteState = net::str (net::at (o, "st")); t.frequency = net::str (net::at (o, "freq")); t.status = net::str (net::at (o, "status"));
        t.wfo = net::str (net::at (o, "wfo")); t.remarks = net::str (net::at (o, "remarks"));
        t.lat = net::num (net::at (o, "lat")); t.lon = net::num (net::at (o, "lon")); t.powerW = net::num (net::at (o, "pwr"));
        const auto& cs = net::at (o, "counties");
        for (int k = 0; cs.isArray() && k < cs.size(); ++k) t.counties.push_back ({ net::str (net::at (cs[k], 0)), net::str (net::at (cs[k], 1)) });
        if (! t.callSign.empty()) m[t.callSign] = std::move (t);
    }
    return m;
}

/** place stations with the transmitter list: by call sign, else by state + frequency + site name */
inline int locateStations (std::vector<NwrStation>& st, const std::map<std::string, Transmitter>& tx)
{
    int located = 0;
    auto fill = [&] (NwrStation& s, const Transmitter& t)
    {
        s.lat = t.lat; s.lon = t.lon; s.powerW = t.powerW; s.siteName = t.siteName; s.siteLocation = t.siteLocation; s.wfo = t.wfo; s.status = t.status; s.remarks = t.remarks;
        s.sameCodes.clear(); for (auto& c : t.counties) s.sameCodes.push_back (c.first);
        if (s.callSign.empty()) s.callSign = t.callSign;
        s.locationSource = "NWS transmitter list";
    };
    for (auto& s : st)
    {
        if (! s.callSign.empty()) { auto it = tx.find (s.callSign); if (it != tx.end() && isNum (it->second.lat)) { fill (s, it->second); ++located; continue; } }
        const auto city = detail::lower (s.city);
        char f[16]; std::snprintf (f, sizeof (f), "%.3f", s.frequencyMHz);
        for (auto& [k, t] : tx)
        {
            if (t.frequency != f || t.siteState != s.stateCode || ! isNum (t.lat)) continue;
            const auto a = detail::lower (t.siteName), b = detail::lower (t.siteLocation);
            if ((! a.empty() && (a.find (city) != std::string::npos || city.find (a) != std::string::npos)) || (! b.empty() && (b.find (city) != std::string::npos || city.find (b) != std::string::npos)))
            { fill (s, t); ++located; break; }
        }
    }
    return located;
}

/** stations sorted by distance from a point (kinds: streams + NWS recordings; inactive ones left out unless asked) */
inline std::vector<NwrStation> nearestStations (std::vector<NwrStation> st, double lat, double lon, int n = 10, bool includeInactive = false)
{
    std::vector<NwrStation> out;
    for (auto& s : st)
    {
        if (s.kind == NwrStation::Kind::Inactive && ! includeInactive) continue;
        if (! isNum (s.lat)) continue;
        s.distanceKm = distanceKm (lat, lon, s.lat, s.lon); s.bearing = bearingDeg (lat, lon, s.lat, s.lon);
        out.push_back (s);
    }
    std::stable_sort (out.begin(), out.end(), [] (const NwrStation& a, const NwrStation& b)
    {
        if (std::abs (a.distanceKm - b.distanceKm) > 1) return a.distanceKm < b.distanceKm;
        if (a.alt != b.alt) return ! a.alt;                     // primary relay before alternates
        return a.quality > b.quality;
    });
    if ((int) out.size() > n) out.resize ((size_t) n);
    return out;
}

//==============================================================================
/** lock-free single-producer / single-consumer float FIFO (capacity is a power of two) */
class FloatFifo
{
public:
    explicit FloatFifo (size_t capacityPow2 = (size_t) 1 << 20) : buf (capacityPow2, 0.0f), mask (capacityPow2 - 1) {}
    size_t capacity() const noexcept { return buf.size(); }
    size_t available() const noexcept { return w.load (std::memory_order_acquire) - r.load (std::memory_order_acquire); }
    /** producer: returns how many were written (the rest are dropped when full) */
    size_t push (const float* x, size_t n) noexcept
    {
        const size_t wi = w.load (std::memory_order_relaxed), ri = r.load (std::memory_order_acquire);
        const size_t room = buf.size() - (wi - ri);
        n = std::min (n, room);
        for (size_t i = 0; i < n; ++i) buf[(wi + i) & mask] = x[i];
        w.store (wi + n, std::memory_order_release);
        return n;
    }
    /** consumer */
    bool pop (float& v) noexcept
    {
        const size_t ri = r.load (std::memory_order_relaxed);
        if (ri == w.load (std::memory_order_acquire)) return false;
        v = buf[ri & mask];
        r.store (ri + 1, std::memory_order_release);
        return true;
    }
    /** consumer: drop n (or everything) */
    void skip (size_t n) noexcept
    {
        const size_t ri = r.load (std::memory_order_relaxed), wi = w.load (std::memory_order_acquire);
        r.store (ri + std::min (n, wi - ri), std::memory_order_release);
    }
    void skipAll() noexcept { r.store (w.load (std::memory_order_acquire), std::memory_order_release); }
    /** consumer: look at the i-th unread sample without taking it */
    bool peek (size_t i, float& v) const noexcept
    {
        const size_t ri = r.load (std::memory_order_relaxed);
        if (i >= w.load (std::memory_order_acquire) - ri) return false;
        v = buf[(ri + i) & mask];
        return true;
    }

private:
    std::vector<float> buf;
    size_t mask;
    std::atomic<size_t> w { 0 }, r { 0 };
};

/** the audio-thread side: FIFO (at the stream rate) -> host rate, with the ratio steered by the FIFO fill */
class AdaptiveResampler
{
public:
    void prepare (double hostRate) noexcept { host = hostRate; reset(); }
    void reset() noexcept { h = { 0, 0, 0, 0 }; frac = 0; primed = 0; fillAvg = -1; integ = 0; }
    /** pull n output samples. Returns false (and stops early, writing what it had) when the FIFO runs dry. */
    bool process (FloatFifo& fifo, double srcRate, double targetSamples, float* out, int n, int& written, bool mayDrain = true) noexcept
    {
        const double avail = (double) fifo.available();
        // fill tracking: smoothed over ~3 s of blocks so frame-sized network bursts do not move the ratio
        const double a = std::min (1.0, (double) n / (host * 3.0));
        fillAvg = fillAvg < 0 ? avail : fillAvg + a * (avail - fillAvg);
        // PI on the fill error (relative to the target). The plant is an integrator with gain 1/T (T = target in
        // seconds), so ki = kp^2 / (4 T) is critically damped; the integral only runs near the target (no wind-up
        // from a startup burst) and absorbs the clock offset between the stream and the host.
        const double T = std::max (0.05, targetSamples / std::max (1.0, srcRate));
        const double err = (fillAvg - targetSamples) / std::max (1.0, targetSamples);
        const double kp = 0.005, ki = kp * kp / (4 * T);
        if (std::abs (err) < 0.5) integ = std::clamp (integ + ki * err * (double) n / host, -0.002, 0.002);
        corr = std::clamp (kp * err + integ, -0.002, mayDrain ? 0.002 : 0.0);   // at most ±0.2 % (3.5 cents): clock drift is ~0.01 %; big excesses go through silences
        const double step = srcRate / host * (1.0 + corr);
        written = 0;
        for (int i = 0; i < n; ++i)
        {
            while (frac >= 1.0 || primed < 4)
            {
                float v;
                if (! fifo.pop (v)) return false;
                h[0] = h[1]; h[1] = h[2]; h[2] = h[3]; h[3] = v;
                if (primed < 4) ++primed; else frac -= 1.0;
            }
            // 4-point, 3rd-order Hermite between h[1] and h[2]
            const float x = (float) frac;
            const float c0 = h[1], c1 = 0.5f * (h[2] - h[0]), c2 = h[0] - 2.5f * h[1] + 2.0f * h[2] - 0.5f * h[3], c3 = 0.5f * (h[3] - h[0]) + 1.5f * (h[1] - h[2]);
            out[i] = ((c3 * x + c2) * x + c1) * x + c0;
            frac += step;
            ++written;
        }
        return true;
    }
    double correction() const noexcept { return corr; }
    double smoothedFill() const noexcept { return fillAvg; }

private:
    std::array<float, 4> h {};
    double host = 48000, frac = 0, fillAvg = -1, integ = 0, corr = 0;
    int primed = 0;
};

//==============================================================================
enum class RadioState : int { Off = 0, Connecting, Buffering, Playing, Waiting, Failed };
inline const char* radioStateName (RadioState s) noexcept
{
    switch (s)
    {
        case RadioState::Off: return "off";
        case RadioState::Connecting: return "connecting";
        case RadioState::Buffering: return "buffering";
        case RadioState::Playing: return "playing";
        case RadioState::Waiting: return "waiting to reconnect";
        case RadioState::Failed: return "failed";
        default: return "?";
    }
}

struct RadioStatus
{
    RadioState state = RadioState::Off;
    std::string reason, url, stationLabel, contentType, icyName, icyDescription, icyGenre, icyUrl, streamTitle, server;
    int httpStatus = 0, icyBitrate = 0, icyMetaInt = 0;
    int mp3Bitrate = 0, mp3Layer = 0, sampleRate = 0, channels = 0;
    double bufferSeconds = 0, targetSeconds = 0, ratioCorrectionPpm = 0, connectedSeconds = 0, nextRetrySeconds = 0;
    double arrivalGapSeconds = 0;     // the longest wait for data lately (servers that send in lumps raise the target)
    double baseTargetSeconds = 0;     // the target asked for with setBufferTarget()
    int64_t bytes = 0, mp3Frames = 0, decodeErrors = 0, underruns = 0, reconnects = 0, metaBlocks = 0, droppedSamples = 0, skippedSilenceSamples = 0;
    float rmsDb = -120, peakDb = -120;
    double sameCarrier = 0;
    bool alarmActive = false; double alarmSeconds = 0;
};

/** one decoded SAME / alarm event with where it came from */
struct RadioAlert
{
    same::Event event;
    std::string station;      // label of the station it was heard on
    std::string text;         // event.summary()
};

//==============================================================================
class WeatherRadio
{
public:
    explicit WeatherRadio (juce::File cacheFolder) : folder (std::move (cacheFolder))
    {
        streamThread = std::thread ([this] { streamLoop(); });
    }
    ~WeatherRadio() { shutdown(); }
    WeatherRadio (const WeatherRadio&) = delete;
    WeatherRadio& operator= (const WeatherRadio&) = delete;

    void shutdown()
    {
        {
            const std::lock_guard<std::mutex> l (lock);
            quit = true;
        }
        streamCancel.cancel(); dirCancel.cancel();
        cv.notify_all();
        if (streamThread.joinable()) streamThread.join();
        if (dirThread.joinable()) dirThread.join();
    }

    // ---- stations (UI thread) -------------------------------------------------
    /** load the station list (cache first, then the network when stale or forced) on a background thread */
    void refreshStations (bool force = false)
    {
        const std::lock_guard<std::mutex> l (lock);
        if (dirBusy || quit) return;
        if (dirThread.joinable()) dirThread.join();
        dirBusy = true;
        dirThread = std::thread ([this, force] { loadDirectory (force); const std::lock_guard<std::mutex> l2 (lock); dirBusy = false; });
    }
    bool stationsLoading() const { const std::lock_guard<std::mutex> l (lock); return dirBusy; }
    std::vector<NwrStation> stations() const { const std::lock_guard<std::mutex> l (lock); return stationList; }
    uint32_t stationsVersion() const noexcept { return stationsVer.load(); }
    std::string stationsStatus() const { const std::lock_guard<std::mutex> l (lock); return dirStatus; }
    std::vector<NwrStation> nearest (double lat, double lon, int n = 10) const { return nearestStations (stations(), lat, lon, n); }
    /** "011001" -> "District of Columbia, DC" from the transmitter list (empty if unknown) */
    std::string countyName (const std::string& sameCode) const
    {
        const std::lock_guard<std::mutex> l (lock);
        auto it = countyNames.find (sameCode);
        return it == countyNames.end() ? std::string() : it->second;
    }
    void setNetworkEnabled (bool on) noexcept { network.store (on); }

    // ---- stream (UI thread) ----------------------------------------------------
    void connect (const NwrStation& s)
    {
        if (s.kind == NwrStation::Kind::Inactive) { setReason ("that relay is inactive"); return; }
        setTarget (s.url, s.label(), s.kind == NwrStation::Kind::File);
    }
    void connectUrl (const std::string& url, const std::string& label = {}, bool isFile = false) { setTarget (url, label.empty() ? url : label, isFile); }
    void disconnect() { setTarget ({}, {}, false); }
    bool isActive() const { const std::lock_guard<std::mutex> l (lock); return ! target.url.empty(); }
    RadioStatus status() const
    {
        RadioStatus s;
        {
            const std::lock_guard<std::mutex> l (lock);
            s = st;
        }
        s.state = state.load();
        s.bytes = bytes.load(); s.mp3Frames = frames.load(); s.decodeErrors = decodeErrors.load(); s.underruns = underruns.load();
        s.reconnects = reconnects.load(); s.metaBlocks = metaBlocks.load(); s.skippedSilenceSamples = skippedSilence.load(); s.droppedSamples = dropped.load();
        s.sampleRate = srcRateI.load(); s.bufferSeconds = s.sampleRate > 0 ? (double) fifo.available() / s.sampleRate : 0;
        s.targetSeconds = effectiveTarget(); s.baseTargetSeconds = targetSeconds.load(); s.arrivalGapSeconds = gapSeconds.load(); s.ratioCorrectionPpm = corrPpm.load();
        s.rmsDb = rmsDb.load(); s.peakDb = peakDb.load();
        s.alarmActive = alarmOn.load(); s.alarmSeconds = alarmSecs.load(); s.sameCarrier = carrier.load();
        const double c0 = connectedAt.load();
        s.connectedSeconds = (s.state == RadioState::Playing || s.state == RadioState::Buffering) && c0 > 0 ? nowSeconds() - c0 : 0;
        const double rt = retryAt.load(); s.nextRetrySeconds = s.state == RadioState::Waiting ? std::max (0.0, rt - nowSeconds()) : 0;
        return s;
    }
    /** reconnect back-off (seconds), for tests */
    void setReconnectDelays (double minSeconds, double maxSeconds) { minDelay.store (minSeconds); maxDelay.store (maxSeconds); }

    // ---- audio thread ----------------------------------------------------------------
    void prepare (double hostRate, int /*maxBlock*/) noexcept
    {
        hostSr = hostRate; rs.prepare (hostRate); buffering = true; seenFlush = flushGen.load(); fade = 0; gainNow = volume.load();
        prepared.store (true);
    }
    void setVolume (float g) noexcept { volume.store (std::max (0.0f, g)); }
    float getVolume() const noexcept { return volume.load(); }
    /** seconds of audio kept in the FIFO (jitter cover; latency). 0.3 .. 5 s, default 1.5. Raised automatically (up to
        8 s) for relays that deliver in lumps: base + 0.6 x the longest recent wait for data. */
    void setBufferTarget (double seconds) noexcept { targetSeconds.store (std::clamp (seconds, 0.3, 5.0)); }
    /** writes n samples to L and R (overwrites; mono duplicated). Returns how many came from the stream (rest silent). */
    int render (float* L, float* R, int n) noexcept
    {
        if (n <= 0) return 0;
        std::fill (L, L + n, 0.0f);
        if (R != nullptr && R != L) std::fill (R, R + n, 0.0f);
        if (! prepared.load (std::memory_order_relaxed)) return 0;
        const uint32_t fg = flushGen.load (std::memory_order_acquire);
        if (fg != seenFlush) { seenFlush = fg; fifo.skipAll(); rs.reset(); buffering = true; fade = 0; }
        const double sr = srcRate.load (std::memory_order_relaxed);
        if (sr <= 0) return 0;
        const double target = effectiveTarget() * sr;
        const double avail = (double) fifo.available();
        if (buffering)
        {
            if (avail < target) return 0;
            buffering = false; rs.reset();
            // a server's burst on connect: keep up to 6 s of it as a cushion (relays that deliver in lumps need it
            // before their gaps have been measured); the excess drains through silences, see below
            const double keep = std::max (target, 6.0 * sr);
            if (avail > keep) fifo.skip ((size_t) (avail - keep));
        }
        else if (avail > target + 0.5 * sr && ! learning.load (std::memory_order_relaxed))
        {   // too much buffered (start-up burst, or the target came down): drop silent stretches — pauses in the
            // speech — rather than speeding up for minutes. Bounded scan, no clicks (silence on both sides).
            size_t silent = 0; float v = 0;
            const size_t maxSkip = (size_t) std::min (avail - target, 0.25 * sr), run = (size_t) (0.02 * sr);
            while (silent < maxSkip && fifo.peek (silent, v) && std::abs (v) < 0.003f) ++silent;
            if (silent >= run) { fifo.skip (silent - run / 2); skippedSilence.fetch_add ((int64_t) (silent - run / 2), std::memory_order_relaxed); }
        }
        if (avail > target * 3 + sr)      // e.g. the host stopped calling us for a while: jump back to the target
        { fifo.skip ((size_t) (avail - target)); rs.reset(); fade = 0; }
        int written = 0;
        const bool ok = rs.process (fifo, sr, target, L, n, written, ! learning.load (std::memory_order_relaxed));
        corrPpm.store (rs.correction() * 1e6, std::memory_order_relaxed);
        const float g = volume.load (std::memory_order_relaxed);
        const float fadeStep = (float) (1.0 / (0.02 * hostSr));
        for (int i = 0; i < written; ++i)
        {
            fade = std::min (1.0f, fade + fadeStep);
            gainNow += 0.002f * (g - gainNow);
            L[i] *= fade * gainNow;
        }
        if (! ok)
        {   // ran dry: a short fade-out over what we have, then prebuffer again
            for (int i = 0; i < written && i < 64; ++i) L[written - 1 - i] *= (float) i / 64.0f;
            buffering = true; fade = 0; underruns.fetch_add (1, std::memory_order_relaxed);
        }
        if (R != nullptr && R != L) std::copy (L, L + written, R);
        return written;
    }

    // ---- SAME log / spectrum (UI thread) ------------------------------------------------
    std::vector<RadioAlert> alertLog() const { const std::lock_guard<std::mutex> l (lock); return log; }
    uint32_t alertLogVersion() const noexcept { return logVer.load(); }
    void clearAlertLog() { const std::lock_guard<std::mutex> l (lock); log.clear(); logVer++; }

    static constexpr int kSpectrumBins = 256;
    /** magnitudes in dBFS of the last 512 decoded samples (Hann), bins 0..rate/2. Returns the stream sample rate (0 = none). */
    double spectrum (float* mags, int bins = kSpectrumBins) const
    {
        std::array<float, 512> x {};
        double rate = 0;
        {
            const std::lock_guard<std::mutex> l (specLock);
            rate = specRate;
            for (size_t i = 0; i < 512; ++i) x[i] = specRing[(specPos + specRing.size() - 512 + i) % specRing.size()];
        }
        std::array<double, 512> re {}, im {};
        for (size_t i = 0; i < 512; ++i) re[i] = x[i] * (0.5 - 0.5 * std::cos (2 * kPi * (double) i / 511.0));
        fft (re, im);
        for (int b = 0; b < bins; ++b)
        {
            const size_t k = (size_t) std::min (255, b * 256 / std::max (1, bins));
            const double m = std::sqrt (re[k] * re[k] + im[k] * im[k]) / 128.0;
            mags[b] = (float) (20 * std::log10 (std::max (1e-7, m)));
        }
        return rate;
    }

private:
    struct Target { std::string url, label; bool file = false; uint64_t gen = 0; };

    juce::File folder;
    mutable std::mutex lock;
    std::condition_variable cv;
    bool quit = false, dirBusy = false;
    Target target;
    uint64_t targetGen = 0;
    RadioStatus st;
    std::vector<NwrStation> stationList;
    std::map<std::string, std::string> countyNames;
    std::string dirStatus = "not loaded";
    std::atomic<uint32_t> stationsVer { 0 }, logVer { 0 };
    std::vector<RadioAlert> log;
    std::atomic<bool> network { true };
    net::Cancel streamCancel, dirCancel;
    std::thread streamThread, dirThread;

    // stream counters (written by the stream thread)
    std::atomic<RadioState> state { RadioState::Off };
    std::atomic<int64_t> bytes { 0 }, frames { 0 }, decodeErrors { 0 }, underruns { 0 }, reconnects { 0 }, metaBlocks { 0 }, dropped { 0 };
    std::atomic<int> srcRateI { 0 };
    std::atomic<double> srcRate { 0.0 }, targetSeconds { 1.5 }, corrPpm { 0.0 }, connectedAt { 0.0 }, retryAt { 0.0 }, carrier { 0.0 }, alarmSecs { 0.0 };
    std::atomic<double> minDelay { 2.0 }, maxDelay { 60.0 }, gapSeconds { 0.0 };
    std::atomic<int64_t> skippedSilence { 0 };
    std::atomic<bool> learning { false };   // the first ~10 s of a connection: arrival gaps unknown, so keep any cushion
    double effectiveTarget() const noexcept
    {
        const double base = targetSeconds.load (std::memory_order_relaxed);
        // the fill saws between lumps: its mean must sit half a gap (plus margin) above the base cushion
        return std::clamp (base + 0.6 * gapSeconds.load (std::memory_order_relaxed), base, 8.0);
    }
    std::atomic<float> rmsDb { -120.0f }, peakDb { -120.0f }, volume { 1.0f };
    std::atomic<bool> alarmOn { false }, prepared { false };
    std::atomic<uint32_t> flushGen { 0 };

    // audio thread state
    FloatFifo fifo;
    AdaptiveResampler rs;
    double hostSr = 48000;
    bool buffering = true;
    uint32_t seenFlush = 0;
    float fade = 0, gainNow = 1;

    // spectrum ring (stream thread writes, UI reads)
    mutable std::mutex specLock;
    std::array<float, 4096> specRing {};
    size_t specPos = 0;
    double specRate = 0;

    static double nowSeconds() { return (double) juce::Time::getMillisecondCounterHiRes() / 1000.0; }

    void setReason (const std::string& r) { const std::lock_guard<std::mutex> l (lock); st.reason = r; }

    void setTarget (const std::string& url, const std::string& label, bool file)
    {
        streamCancel.cancel();     // first: the session in flight stops; then the new target is picked up
        {
            const std::lock_guard<std::mutex> l (lock);
            target = { url, label, file, ++targetGen };
        }
        cv.notify_all();
    }

    static void fft (std::array<double, 512>& re, std::array<double, 512>& im)
    {
        const size_t n = 512;
        for (size_t i = 1, j = 0; i < n; ++i)
        {
            size_t bit = n >> 1;
            for (; j & bit; bit >>= 1) j ^= bit;
            j ^= bit;
            if (i < j) { std::swap (re[i], re[j]); std::swap (im[i], im[j]); }
        }
        for (size_t len = 2; len <= n; len <<= 1)
        {
            const double ang = -2 * kPi / (double) len;
            for (size_t i = 0; i < n; i += len)
                for (size_t k = 0; k < len / 2; ++k)
                {
                    const double wr = std::cos (ang * (double) k), wi = std::sin (ang * (double) k);
                    const double ur = re[i + k], ui = im[i + k];
                    const double vr = re[i + k + len / 2] * wr - im[i + k + len / 2] * wi, vi = re[i + k + len / 2] * wi + im[i + k + len / 2] * wr;
                    re[i + k] = ur + vr; im[i + k] = ui + vi; re[i + k + len / 2] = ur - vr; im[i + k + len / 2] = ui - vi;
                }
        }
    }

    // ---- the station directory (directory thread) ------------------------------------
    void loadDirectory (bool force)
    {
        auto setStatus = [&] (const std::string& s) { const std::lock_guard<std::mutex> l (lock); dirStatus = s; };
        const auto pageFile = folder.getChildFile ("nwr").getChildFile ("wxradio.html");
        const auto txFile = folder.getChildFile ("nwr").getChildFile ("transmitters.json");
        const auto geoFile = folder.getChildFile ("nwr").getChildFile ("geocoded.json");
        std::string page, txJson; double pageTime = 0, txTime = 0;
        const bool havePage = net::readFile (pageFile, page, &pageTime), haveTx = net::readFile (txFile, txJson, &txTime);
        const double now = nowUnix();
        std::string problems;
        if (network.load() && (force || ! havePage || now - pageTime > 86400))
        {
            setStatus ("downloading the wxradio.us station list");
            auto r = net::get ("https://wxradio.us/", "text/html", &dirCancel, 10000, 30, (size_t) 4 << 20);
            if (r.ok() && r.body.find ("data-path") != std::string::npos) { page = r.body; net::writeFile (pageFile, page); }
            else problems += "wxradio.us: " + (r.error.empty() ? std::string ("unexpected page") : r.error) + "; ";
        }
        std::map<std::string, Transmitter> tx = haveTx ? transmittersFromJson (txJson) : std::map<std::string, Transmitter>();
        if (network.load() && (force || tx.empty() || now - txTime > 30 * 86400))
        {
            setStatus ("downloading the NWS transmitter list");
            auto r = net::get ("https://www.weather.gov/source/nwr/JS/CCL.js", "application/javascript", &dirCancel, 10000, 60, (size_t) 16 << 20);
            if (r.ok())
            {
                auto t = parseTransmitterList (r.body);
                if (t.size() > 100) { tx = std::move (t); net::writeFile (txFile, transmittersToJson (tx)); }
                else problems += "transmitter list did not parse; ";
            }
            else problems += "transmitter list: " + r.error + "; ";
        }
        if (dirCancel.cancelled()) return;
        auto list = parseWxRadioPage (page);
        locateStations (list, tx);
        // anything still unplaced: geocode "City, State" once and remember it
        std::string geoJson; net::readFile (geoFile, geoJson);
        auto geo = net::parseJson (geoJson);
        if (! geo.isObject()) geo = juce::var (new juce::DynamicObject());
        int lookups = 0; bool geoChanged = false;
        for (auto& s : list)
        {
            if (isNum (s.lat) || s.kind == NwrStation::Kind::Inactive) continue;
            const auto key = juce::Identifier (juce::String (s.city + "|" + s.state));
            const auto& known = geo[key];
            if (known.isArray() && known.size() == 2) { s.lat = net::num (known[0]); s.lon = net::num (known[1]); s.locationSource = "geocoded"; continue; }
            if (! network.load() || lookups >= 40 || dirCancel.cancelled()) continue;
            ++lookups;
            std::string name = s.city;
            if (const auto sl = name.find ('/'); sl != std::string::npos) name = name.substr (0, sl);
            for (const char* w : { " Marine", " County", " N.", " S." }) if (const auto p = name.find (w); p != std::string::npos) name = name.substr (0, p);
            std::string err;
            for (auto& l : geocode (name, &err, 10, &dirCancel))
                if (l.admin1 == s.state || l.countryCode == "US")
                {
                    s.lat = l.lat; s.lon = l.lon; s.locationSource = "geocoded";
                    juce::Array<juce::var> ll; ll.add (l.lat); ll.add (l.lon);
                    if (auto* o = geo.getDynamicObject()) o->setProperty (key, ll);
                    geoChanged = true;
                    if (l.admin1 == s.state) break;
                }
        }
        if (geoChanged) net::writeFile (geoFile, juce::JSON::toString (geo, true).toStdString());
        std::map<std::string, std::string> names;
        for (auto& [k, t] : tx) for (auto& [c, n] : t.counties) names[c] = n;
        int located = 0, streams = 0;
        for (auto& s : list) { located += isNum (s.lat); streams += s.kind == NwrStation::Kind::Stream; }
        {
            const std::lock_guard<std::mutex> l (lock);
            stationList = std::move (list);
            countyNames = std::move (names);
            dirStatus = std::to_string (stationList.size()) + " relays (" + std::to_string (streams) + " live streams, " + std::to_string (located) + " located), "
                      + std::to_string (tx.size()) + " NWS transmitters" + (problems.empty() ? "" : " — " + problems);
        }
        stationsVer++;
    }

    // ---- the stream (stream thread) ---------------------------------------------------
    void streamLoop()
    {
        juce::Thread::setCurrentThreadName ("neurosonde weather radio");
        uint64_t doneGen = 0;
        for (;;)
        {
            Target t;
            {
                std::unique_lock<std::mutex> l (lock);
                cv.wait (l, [&] { return quit || target.gen != doneGen; });
                if (quit) return;
                t = target; doneGen = t.gen;
            }
            streamCancel.reset();
            if (t.url.empty()) { state.store (RadioState::Off); setReason ("disconnected"); flush(); continue; }
            {
                const std::lock_guard<std::mutex> l (lock);
                st = RadioStatus(); st.url = t.url; st.stationLabel = t.label;
            }
            bytes = 0; frames = 0; decodeErrors = 0; underruns = 0; reconnects = 0; metaBlocks = 0; dropped = 0; skippedSilence = 0; gapSeconds = 0;
            flush();    // a new station: drop the old one's queue
            int attempts = 0;
            std::string fileCache;    // NWS recordings: the bytes, replayed until they are 15 min old
            double fileTime = 0;
            while (stillWanted (t.gen))
            {
                const double started = nowSeconds();
                std::string why = runSession (t, fileCache, fileTime);
                if (! stillWanted (t.gen)) break;
                const bool cleanFileEnd = t.file && why == "end of recording";
                if (nowSeconds() - started > 30) attempts = 0;
                double delay = cleanFileEnd ? 2.0 : std::min (maxDelay.load(), minDelay.load() * std::pow (2.0, std::min (attempts, 8)));
                ++attempts;
                reconnects++;
                state.store (RadioState::Waiting);
                retryAt.store (nowSeconds() + delay);
                setReason (why + (cleanFileEnd ? " — replaying" : " — reconnecting in " + std::to_string ((int) std::ceil (delay)) + " s"));
                std::unique_lock<std::mutex> l (lock);
                cv.wait_for (l, std::chrono::milliseconds ((int) (delay * 1000)), [&] { return quit || target.gen != t.gen; });
            }
        }
    }
    bool stillWanted (uint64_t gen) const { const std::lock_guard<std::mutex> l (lock); return ! quit && target.gen == gen; }

    void flush() { flushGen.fetch_add (1, std::memory_order_release); }

    /** one connection: returns why it ended */
    std::string runSession (const Target& t, std::string& fileCache, double& fileTime)
    {
        state.store (RadioState::Connecting);
        setReason ("connecting");
        connectedAt.store (0);
        if (! network.load()) return "network disabled";
        mp3dec_t dec; mp3dec_init (&dec);
        std::vector<uint8_t> in; in.reserve (1 << 16);
        std::vector<mp3d_sample_t> pcm ((size_t) MINIMP3_MAX_SAMPLES_PER_FRAME);
        std::vector<float> mono ((size_t) MINIMP3_MAX_SAMPLES_PER_FRAME);
        std::vector<same::Event> events;
        same::Decoder sameDec;
        sameDec.setLookup ([this] (const std::string& c) { const std::lock_guard<std::mutex> l (lock); auto it = countyNames.find (c); return it == countyNames.end() ? std::string() : it->second; });
        int curRate = 0;
        double paceStart = 0; int64_t pacedSamples = 0;
        float peakHold = 0; double rmsAcc = 0; int rmsN = 0;

        auto emit = [&] (const float* x, int n, int rate) -> bool
        {
            if (rate != curRate)
            {
                curRate = rate;
                // a new rate invalidates what is queued; a reconnect at the same rate just continues the queue
                // (keeping the cushion: the splice is inaudible next to a gap)
                if (srcRateI.load() != rate) { srcRate.store (rate); srcRateI.store (rate); flush(); }
                sameDec.prepare (rate);
                { const std::lock_guard<std::mutex> l (specLock); specRate = rate; }
            }
            // pace recordings (and anything arriving faster than real time) to the FIFO's high-water mark
            const double high = (effectiveTarget() + 0.05) * rate;
            while (t.file && prepared.load() && (double) fifo.available() > high)
            {
                if (! stillWanted (t.gen)) return false;
                std::this_thread::sleep_for (std::chrono::milliseconds (20));
            }
            if (! prepared.load() && t.file)
            {   // no audio thread: keep the recording at real time anyway (SAME + meters still run)
                if (paceStart == 0) paceStart = nowSeconds();
                pacedSamples += n;
                const double ahead = (double) pacedSamples / rate - (nowSeconds() - paceStart);
                if (ahead > 0.5) std::this_thread::sleep_for (std::chrono::milliseconds ((int) (ahead * 1000 - 400)));
            }
            const size_t w = fifo.push (x, (size_t) n);
            if (w < (size_t) n) dropped += (int64_t) ((size_t) n - w);
            sameDec.process (x, n, events);
            {
                const std::lock_guard<std::mutex> l (specLock);
                for (int i = 0; i < n; ++i) { specRing[specPos] = x[i]; specPos = (specPos + 1) % specRing.size(); }
            }
            for (int i = 0; i < n; ++i) { peakHold = std::max (peakHold, std::abs (x[i])); rmsAcc += (double) x[i] * x[i]; }
            rmsN += n;
            if (rmsN >= rate / 10)
            {
                rmsDb.store ((float) (10 * std::log10 (std::max (1e-12, rmsAcc / rmsN))));
                peakDb.store (20 * std::log10 (std::max (1e-6f, peakHold)));
                rmsAcc = 0; rmsN = 0; peakHold *= 0.5f;
            }
            carrier.store (sameDec.carrierPresence()); alarmOn.store (sameDec.alarmActive()); alarmSecs.store (sameDec.alarmSeconds());
            if (! events.empty())
            {
                const std::lock_guard<std::mutex> l (lock);
                for (auto& e : events) { log.push_back ({ e, t.label, e.summary() }); if (log.size() > 200) log.erase (log.begin()); }
                logVer++;
                events.clear();
            }
            return true;
        };

        int lastFrameBytes = 0;    // 0 = not in sync yet
        // juce::WebInputStream::read blocks until the whole request is filled, so a live stream is read in pieces
        // of ~40 ms (a 32 kbit/s relay would otherwise arrive in 2 s lumps); recordings in big ones
        int readSize = t.file ? 16384 : 256;
        auto decodeAvailable = [&] (bool eof) -> bool
        {
            size_t pos = 0;
            // in sync, a frame plus the next header is enough (minimp3 confirms with the next sync word);
            // finding sync needs several frames in a row
            while (in.size() - pos >= (eof ? 1u : (lastFrameBytes > 0 ? (size_t) lastFrameBytes * 2 + 8 : 4096u)))
            {
                mp3dec_frame_info_t info {};
                const int ns = mp3dec_decode_frame (&dec, in.data() + pos, (int) std::min<size_t> (in.size() - pos, 1 << 20), pcm.data(), &info);
                if (info.frame_bytes <= 0) { if (eof) pos = in.size(); lastFrameBytes = 0; break; }
                pos += (size_t) info.frame_bytes;
                lastFrameBytes = ns > 0 ? std::min (info.frame_bytes, 2881) : 0;
                if (ns <= 0) { decodeErrors++; continue; }
                frames++;
                const int ch = std::max (1, info.channels);
                for (int i = 0; i < ns; ++i)
                {
                    float s = 0;
                    for (int c = 0; c < ch; ++c) s += (float) pcm[(size_t) (i * ch + c)] / 32768.0f;
                    mono[(size_t) i] = s / (float) ch;
                }
                {
                    const std::lock_guard<std::mutex> l (lock);
                    st.mp3Bitrate = info.bitrate_kbps; st.mp3Layer = info.layer; st.channels = info.channels;
                    if (info.bitrate_kbps > 0) readSize = std::clamp (info.bitrate_kbps * 125 / 25, 64, 8192);   // ~40 ms of stream per read
                }
                if (state.load() != RadioState::Playing) { state.store (RadioState::Playing); setReason ("playing"); if (connectedAt.load() == 0) connectedAt.store (nowSeconds()); }
                if (! emit (mono.data(), ns, info.hz)) return false;
            }
            in.erase (in.begin(), in.begin() + (ptrdiff_t) pos);
            return true;
        };

        // NWS recordings: replay from memory while fresh
        if (t.file && ! fileCache.empty() && nowUnix() - fileTime < 900)
        {
            state.store (RadioState::Buffering);
            for (size_t p = 0; p < fileCache.size(); p += 4096)
            {
                if (! stillWanted (t.gen)) return "stopped";
                const size_t n = std::min<size_t> (4096, fileCache.size() - p);
                in.insert (in.end(), fileCache.begin() + (ptrdiff_t) p, fileCache.begin() + (ptrdiff_t) (p + n));
                if (! decodeAvailable (false)) return "stopped";
            }
            decodeAvailable (true);
            return "end of recording";
        }

        if (std::string err; ! net::preflight (juce::String (t.url), &streamCancel, 10000, err)) return stillWanted (t.gen) ? err : std::string ("stopped");
        juce::WebInputStream s (juce::URL (juce::String (t.url)), false);
        s.withExtraHeaders (juce::String ("User-Agent: ") + net::userAgent() + "\r\nIcy-MetaData: 1\r\nAccept: audio/mpeg, audio/*;q=0.9, */*;q=0.5")
         .withConnectionTimeout (10000).withNumRedirectsToFollow (5);
        if (! streamCancel.attach (&s)) return "stopped";
        struct Detach { net::Cancel& c; juce::WebInputStream* p; ~Detach() { c.detach (p); } } detach { streamCancel, &s };
        const bool ok = s.connect (nullptr);
        if (! stillWanted (t.gen)) return "stopped";
        const int http = s.getStatusCode();
        const auto headers = s.getResponseHeaders();
        auto header = [&] (const char* name) -> std::string
        {
            for (auto& k : headers.getAllKeys()) if (k.equalsIgnoreCase (name)) return headers[k].toStdString();
            return {};
        };
        const int metaInt = std::atoi (header ("icy-metaint").c_str());
        {
            const std::lock_guard<std::mutex> l (lock);
            st.httpStatus = http; st.contentType = header ("Content-Type"); st.icyName = header ("icy-name"); st.icyDescription = header ("icy-description");
            st.icyGenre = header ("icy-genre"); st.icyUrl = header ("icy-url"); st.icyBitrate = std::atoi (header ("icy-br").c_str()); st.icyMetaInt = metaInt;
            st.server = header ("Server");
        }
        if (! ok || s.isError()) return http > 0 ? "HTTP " + std::to_string (http) : "could not connect";
        if (http >= 400) return "HTTP " + std::to_string (http);
        const auto ct = juce::String (header ("Content-Type")).toLowerCase();
        if (ct.contains ("text/html")) return "not an audio stream (" + ct.toStdString() + ")";
        state.store (RadioState::Buffering);
        setReason ("buffering");
        int64_t audioLeft = metaInt > 0 ? metaInt : -1;
        int metaLeft = -1;
        std::string meta;
        std::vector<char> buf (16384);
        double lastData = nowSeconds();
        learning.store (! t.file);
        double firstData = 0;
        int64_t bytesAtStart = -1;
        if (t.file) fileCache.clear();
        for (;;)
        {
            if (! stillWanted (t.gen)) return "stopped";
            const double before = nowSeconds();
            const int n = s.read (buf.data(), std::min (readSize, (int) buf.size()));
            {   // arrival gaps: the longest wait for a read lately, forgotten slowly (1 % per second); the connect burst is skipped
                const double now = nowSeconds(), waited = now - before;
                if (bytesAtStart < 0) bytesAtStart = 0;
                else if (! t.file) gapSeconds.store (std::max (waited, gapSeconds.load() - 0.01 * (now - lastData)));
                if (n > 0 && firstData == 0) firstData = now;
                if (firstData > 0 && now - firstData > 10) learning.store (false);
            }
            if (n <= 0)
            {
                if (! stillWanted (t.gen)) return "stopped";
                if (s.isExhausted() || n == 0)
                {
                    if (t.file) { fileTime = nowUnix(); decodeAvailable (true); return "end of recording"; }
                    return nowSeconds() - lastData > 9 ? "stream stalled (no data)" : "the server closed the stream";
                }
                return "read error";
            }
            lastData = nowSeconds();
            bytes += n;
            if (t.file) fileCache.append (buf.data(), (size_t) n);
            // ICY: every metaInt audio bytes, one length byte (x16) of "StreamTitle='...';"
            for (int i = 0; i < n;)
            {
                if (audioLeft != 0)
                {
                    const int take = audioLeft < 0 ? n - i : (int) std::min<int64_t> (audioLeft, n - i);
                    in.insert (in.end(), (const uint8_t*) buf.data() + i, (const uint8_t*) buf.data() + i + take);
                    i += take; if (audioLeft > 0) audioLeft -= take;
                }
                else if (metaLeft < 0) { metaLeft = (uint8_t) buf[(size_t) i++] * 16; meta.clear(); if (metaLeft == 0) { metaLeft = -1; audioLeft = metaInt; } }
                else
                {
                    const int take = std::min (metaLeft, n - i);
                    meta.append (buf.data() + i, (size_t) take); i += take; metaLeft -= take;
                    if (metaLeft == 0)
                    {
                        metaBlocks++;
                        const auto p = meta.find ("StreamTitle='");
                        if (p != std::string::npos)
                        {
                            const auto e = meta.find ("';", p + 13);
                            const std::lock_guard<std::mutex> l (lock);
                            st.streamTitle = meta.substr (p + 13, e == std::string::npos ? std::string::npos : e - p - 13);
                        }
                        metaLeft = -1; audioLeft = metaInt;
                    }
                }
            }
            if (in.size() > ((size_t) 1 << 20)) { in.clear(); decodeErrors++; }   // garbage that never syncs
            if (! decodeAvailable (false)) return "stopped";
            if (t.file && fileCache.size() > ((size_t) 24 << 20)) return "recording too large";
        }
    }
};
} // namespace ns::weather
