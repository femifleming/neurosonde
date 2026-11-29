// Neurosonde radio — solar-terrestrial data for the receiver page: N0NBH's feed (hamqsl.com/solarxml.php: SFI,
// sunspots, A and K index, X-ray, 304 A, proton and electron flux, aurora, Bz, solar wind, HF band conditions
// day/night, VHF phenomena, geomagnetic field, noise, MUF) and, from NOAA SWPC, the planetary K-index of the
// last days and the real-time solar wind (speed, density, Bt, Bz) as time series for small plots.
// Fetched in the background, cached to files, refreshed every 30 min, on demand at most every 5 min.
// The page must show kAttribution (and kNoaaAttribution with the plots).
#pragma once
#include "WebSocket.h"
#include <cmath>
#include <map>
#include <mutex>
#include <vector>

namespace ns::radio
{
struct SolarData
{
    static constexpr const char* kAttribution = "Solar-terrestrial data: N0NBH, hamqsl.com";
    static constexpr const char* kNoaaAttribution = "Kp and solar wind: NOAA SWPC";

    juce::String updated, source;               // "29 Nov 2026 1759 GMT", "N0NBH"
    int solarFlux = -1, sunspots = -1, aIndex = -1, kIndex = -1, aurora = -1;
    juce::String kIndexNt;                      // the feed's "kindexnt" (often "No Report")
    juce::String xray;                          // class, e.g. "B3.4"
    double heliumLine = NAN;                    // 304 A
    double protonFlux = NAN, electronFlux = NAN;
    double auroraNormalization = NAN;           // the "n=" shown with aurora
    double auroraLatitude = NAN;
    double solarWind = NAN;                     // km/s
    double bz = NAN;                            // nT ("magneticfield")
    juce::String geomagField, signalNoise, fof2, mufFactor, muf;

    struct BandCondition { juce::String band, day, night; };   // "80m-40m": "Poor" / "Fair"
    std::vector<BandCondition> hf;
    struct Phenomenon { juce::String name, location, value; };  // "E-Skip", "europe_6m", "Band Closed"
    std::vector<Phenomenon> vhf;
    juce::String vhfAurora, esEurope, esEurope6m, esEurope4m, esNorthAmerica;
    juce::String emeDegradation;                // not in the XML feed (left empty)

    std::map<juce::String, juce::String> raw;   // every leaf element as text
    bool valid = false;

    /** the panel's legend for the geomagnetic field */
    struct LegendRow { const char* level; const char* kRange; const char* aRange; };
    static const std::vector<LegendRow>& legend()
    {
        static const std::vector<LegendRow> l {
            { "Quiet", "0-1", "0-7" }, { "Unsettled", "2", "8-15" }, { "Active", "3", "16-29" },
            { "Minor storm", "4", "30-49" }, { "Major storm", "5-6", "50-99" }, { "Severe storm", "7-9", "100-400" } };
        return l;
    }
    /** "Quiet" .. "Severe storm" from K */
    static const char* kLevel (int k)
    {
        if (k < 0) return "";
        if (k <= 1) return "Quiet";
        if (k == 2) return "Unsettled";
        if (k == 3) return "Active";
        if (k == 4) return "Minor storm";
        if (k <= 6) return "Major storm";
        return "Severe storm";
    }
};

inline SolarData parseSolarXml (const juce::String& text)
{
    SolarData d;
    auto xml = juce::XmlDocument::parse (text);
    if (xml == nullptr) return d;
    const juce::XmlElement* sd = xml->getChildByName ("solardata");
    if (sd == nullptr) sd = xml->hasTagName ("solardata") ? xml.get() : nullptr;
    if (sd == nullptr) return d;
    for (auto* e : sd->getChildIterator())
    {
        bool leaf = ! e->isTextElement();
        for (auto* c : e->getChildIterator()) if (! c->isTextElement()) leaf = false;
        if (leaf) d.raw[e->getTagName()] = e->getAllSubText().trim();
    }
    auto s = [&] (const char* k) { auto it = d.raw.find (k); return it == d.raw.end() ? juce::String() : it->second; };
    auto i = [&] (const char* k) { const auto v = s (k); return v.containsAnyOf ("0123456789") ? v.getIntValue() : -1; };
    auto f = [&] (const char* k) { const auto v = s (k); return v.containsAnyOf ("0123456789") ? v.getDoubleValue() : NAN; };
    d.updated = s ("updated"); d.source = s ("source");
    d.solarFlux = i ("solarflux"); d.sunspots = i ("sunspots"); d.aIndex = i ("aindex"); d.kIndex = i ("kindex");
    d.kIndexNt = s ("kindexnt"); d.xray = s ("xray"); d.heliumLine = f ("heliumline");
    d.protonFlux = f ("protonflux"); d.electronFlux = f ("electonflux");     // (sic: the feed spells it so)
    if (std::isnan (d.electronFlux)) d.electronFlux = f ("electronflux");
    d.aurora = i ("aurora"); d.auroraNormalization = f ("normalization"); d.auroraLatitude = f ("latdegree");
    d.solarWind = f ("solarwind"); d.bz = f ("magneticfield");
    d.geomagField = s ("geomagfield"); d.signalNoise = s ("signalnoise"); d.fof2 = s ("fof2"); d.mufFactor = s ("muffactor"); d.muf = s ("muf");
    if (auto* hf = sd->getChildByName ("calculatedconditions"))
        for (auto* b : hf->getChildWithTagNameIterator ("band"))
        {
            const auto name = b->getStringAttribute ("name"), time = b->getStringAttribute ("time").toLowerCase();
            auto it = std::find_if (d.hf.begin(), d.hf.end(), [&] (auto& c) { return c.band == name; });
            if (it == d.hf.end()) { d.hf.push_back ({ name, {}, {} }); it = d.hf.end() - 1; }
            (time == "night" ? it->night : it->day) = b->getAllSubText().trim();
        }
    if (auto* vhf = sd->getChildByName ("calculatedvhfconditions"))
        for (auto* p : vhf->getChildWithTagNameIterator ("phenomenon"))
        {
            SolarData::Phenomenon ph { p->getStringAttribute ("name"), p->getStringAttribute ("location"), p->getAllSubText().trim() };
            const auto n = ph.name.toLowerCase(), l = ph.location.toLowerCase();
            if (n == "vhf-aurora") d.vhfAurora = ph.value;
            else if (l == "europe") d.esEurope = ph.value;
            else if (l == "europe_6m") d.esEurope6m = ph.value;
            else if (l == "europe_4m") d.esEurope4m = ph.value;
            else if (l == "north_america") d.esNorthAmerica = ph.value;
            d.vhf.push_back (ph);
        }
    d.valid = d.solarFlux >= 0 || d.kIndex >= 0 || ! d.hf.empty();
    return d;
}

//==============================================================================
struct TimeSeries
{
    juce::String name, unit;
    std::vector<int64_t> timeMs;     // ms since 1970, UTC
    std::vector<float> value;
    bool empty() const { return value.empty(); }
};
/** "2026-11-29T17:57:00" or with "Z" -> ms */
inline int64_t parseIsoUtc (const juce::String& t)
{
    int Y = 0, M = 0, D = 0, h = 0, m = 0; double s = 0;
    if (std::sscanf (t.toRawUTF8(), "%d-%d-%d%*c%d:%d:%lf", &Y, &M, &D, &h, &m, &s) < 5) return 0;
    // days from civil (Howard Hinnant)
    Y -= M <= 2;
    const int era = (Y >= 0 ? Y : Y - 399) / 400;
    const unsigned yoe = (unsigned) (Y - era * 400);
    const unsigned doy = (153u * (unsigned) (M + (M > 2 ? -3 : 9)) + 2) / 5 + (unsigned) D - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    const int64_t days = (int64_t) era * 146097 + (int64_t) doe - 719468;
    return ((days * 24 + h) * 60 + m) * 60000 + (int64_t) (s * 1000);
}
/** NOAA planetary K index: [{"time_tag":..., "Kp":..}, ...] (or the older array-of-arrays with a header row) */
inline TimeSeries parseKpJson (const juce::String& text)
{
    TimeSeries ts; ts.name = "Kp"; ts.unit = "";
    const juce::var v = juce::JSON::parse (text);
    if (! v.isArray()) return ts;
    for (const auto& e : *v.getArray())
    {
        juce::String t; double kp = NAN;
        if (e.isObject()) { t = e["time_tag"].toString(); if (! e["Kp"].isVoid()) kp = (double) e["Kp"]; }
        else if (e.isArray() && e.size() >= 2) { t = e[0].toString(); const auto k = e[1].toString(); if (k.containsAnyOf ("0123456789")) kp = k.getDoubleValue(); }
        const int64_t ms = parseIsoUtc (t);
        if (ms > 0 && std::isfinite (kp)) { ts.timeMs.push_back (ms); ts.value.push_back ((float) kp); }
    }
    return ts;
}
/** NOAA real-time solar wind (rtsw_wind_1m / rtsw_mag_1m: newest first, several spacecraft per minute):
    keeps the "active" source, averages into bins of binMinutes over the last hours */
inline std::vector<TimeSeries> parseRtswJson (const juce::String& text, const std::vector<std::pair<const char*, const char*>>& fields,
                                               double hours = 24, int binMinutes = 10)
{
    std::vector<TimeSeries> out;
    for (auto& f : fields) { TimeSeries t; t.name = f.first; t.unit = f.second; out.push_back (t); }
    const juce::var v = juce::JSON::parse (text);
    if (! v.isArray()) return out;
    int64_t newest = 0;
    for (const auto& e : *v.getArray()) if (e.isObject() && (bool) e["active"]) newest = std::max (newest, parseIsoUtc (e["time_tag"].toString()));
    if (newest == 0) return out;
    const int64_t from = newest - (int64_t) (hours * 3600000.0), bin = (int64_t) binMinutes * 60000;
    const int nb = (int) ((newest - from) / bin) + 1;
    std::vector<std::vector<double>> sum (fields.size(), std::vector<double> ((size_t) nb, 0.0));
    std::vector<std::vector<int>> cnt (fields.size(), std::vector<int> ((size_t) nb, 0));
    for (const auto& e : *v.getArray())
    {
        if (! e.isObject() || ! (bool) e["active"]) continue;
        const int64_t t = parseIsoUtc (e["time_tag"].toString());
        if (t < from) continue;
        const int b = (int) ((t - from) / bin);
        for (size_t k = 0; k < fields.size(); ++k)
        {
            const auto& x = e[fields[k].first];
            if (x.isVoid() || x.toString() == "null" || x.toString().isEmpty()) continue;
            const double val = (double) x;
            if (std::isfinite (val)) { sum[k][(size_t) b] += val; ++cnt[k][(size_t) b]; }
        }
    }
    for (size_t k = 0; k < fields.size(); ++k)
        for (int b = 0; b < nb; ++b)
            if (cnt[k][(size_t) b] > 0) { out[k].timeMs.push_back (from + b * bin + bin / 2); out[k].value.push_back ((float) (sum[k][(size_t) b] / cnt[k][(size_t) b])); }
    return out;
}

//==============================================================================
/** Background fetcher with a cache folder. refresh() is polite: never more often than every 5 minutes;
    tick() (call it now and then, e.g. from a UI timer) refreshes every 30 minutes. */
class SolarFeed
{
public:
    static constexpr const char* kSolarUrl = "https://www.hamqsl.com/solarxml.php";
    static constexpr const char* kKpUrl = "https://services.swpc.noaa.gov/products/noaa-planetary-k-index.json";
    static constexpr const char* kWindUrl = "https://services.swpc.noaa.gov/json/rtsw/rtsw_wind_1m.json";
    static constexpr const char* kMagUrl = "https://services.swpc.noaa.gov/json/rtsw/rtsw_mag_1m.json";

    explicit SolarFeed (juce::File cacheFolder) : st (std::make_shared<State>())
    {
        st->folder = cacheFolder;
        loadCache (*st);
    }
    ~SolarFeed() { job.stop(); }
    void requestStop() { job.requestStop(); }
    void stop (int waitMs) { job.stop (waitMs); }

    /** includeHistory: also the NOAA series (the solar wind files are a few MB) */
    void refresh (bool includeHistory = true, bool force = false)
    {
        const int64_t now = juce::Time::currentTimeMillis();
        {
            std::lock_guard<std::mutex> l (st->m);
            if (! force && now - st->lastAttempt < 5 * 60 * 1000) return;
            if (job.running()) return;
            st->lastAttempt = now; st->busy = true;
        }
        auto s = st;
        job.start ([s, includeHistory] (const std::atomic<bool>& cancel)
        {
            auto stop = [&cancel] { return cancel.load(); };
            auto r = net::httpGet (kSolarUrl, 15000, stop, 1 << 20);
            juce::String err;
            if (r.ok())
            {
                auto d = parseSolarXml (juce::String::fromUTF8 (r.body.data(), (int) r.body.size()));
                if (d.valid)
                {
                    s->folder.createDirectory();
                    s->folder.getChildFile ("solar.xml").replaceWithText (juce::String::fromUTF8 (r.body.data(), (int) r.body.size()));
                    std::lock_guard<std::mutex> l (s->m); s->data = d; s->fetchedMs = juce::Time::currentTimeMillis();
                }
                else err = "the solar feed could not be read";
            }
            else err = r.error.empty() ? "solar feed: HTTP " + juce::String (r.status) : juce::String (r.error);
            if (includeHistory && ! cancel)
            {
                auto kp = net::httpGet (kKpUrl, 15000, stop, 4 << 20);
                if (kp.ok()) { const auto t = juce::String::fromUTF8 (kp.body.data(), (int) kp.body.size()); auto ser = parseKpJson (t);
                               if (! ser.empty()) { s->folder.getChildFile ("noaa-kp.json").replaceWithText (t); std::lock_guard<std::mutex> l (s->m); s->kp = ser; } }
                auto w = net::httpGet (kWindUrl, 30000, stop, 32 << 20);
                if (w.ok()) { auto ser = parseRtswJson (juce::String::fromUTF8 (w.body.data(), (int) w.body.size()), { { "proton_speed", "km/s" }, { "proton_density", "p/cm3" } });
                              if (! ser[0].empty()) { saveSeries (s->folder.getChildFile ("noaa-wind.json"), ser); std::lock_guard<std::mutex> l (s->m); s->windSpeed = ser[0]; s->windDensity = ser[1]; } }
                auto mg = net::httpGet (kMagUrl, 30000, stop, 32 << 20);
                if (mg.ok()) { auto ser = parseRtswJson (juce::String::fromUTF8 (mg.body.data(), (int) mg.body.size()), { { "bt", "nT" }, { "bz_gsm", "nT" } });
                               if (! ser[0].empty()) { saveSeries (s->folder.getChildFile ("noaa-mag.json"), ser); std::lock_guard<std::mutex> l (s->m); s->bt = ser[0]; s->bzSeries = ser[1]; } }
            }
            std::lock_guard<std::mutex> l (s->m);
            s->error = err; s->busy = false; ++s->version;
        });
    }
    /** call periodically: refreshes every 30 minutes (or soon after start if the cache is old) */
    void tick()
    {
        int64_t fetched, attempt;
        { std::lock_guard<std::mutex> l (st->m); fetched = st->fetchedMs; attempt = st->lastAttempt; }
        const int64_t now = juce::Time::currentTimeMillis();
        if (now - fetched > 30 * 60 * 1000 && now - attempt > 5 * 60 * 1000) refresh (true);
    }

    SolarData data() const { std::lock_guard<std::mutex> l (st->m); return st->data; }
    TimeSeries kpHistory() const { std::lock_guard<std::mutex> l (st->m); return st->kp; }
    TimeSeries windSpeedHistory() const { std::lock_guard<std::mutex> l (st->m); return st->windSpeed; }
    TimeSeries windDensityHistory() const { std::lock_guard<std::mutex> l (st->m); return st->windDensity; }
    TimeSeries btHistory() const { std::lock_guard<std::mutex> l (st->m); return st->bt; }
    TimeSeries bzHistory() const { std::lock_guard<std::mutex> l (st->m); return st->bzSeries; }
    int64_t fetchedMs() const { std::lock_guard<std::mutex> l (st->m); return st->fetchedMs; }
    bool busy() const { std::lock_guard<std::mutex> l (st->m); return st->busy; }
    juce::String error() const { std::lock_guard<std::mutex> l (st->m); return st->error; }
    uint32_t version() const { std::lock_guard<std::mutex> l (st->m); return st->version; }

private:
    struct State
    {
        mutable std::mutex m;
        juce::File folder;
        SolarData data;
        TimeSeries kp, windSpeed, windDensity, bt, bzSeries;
        int64_t fetchedMs = 0, lastAttempt = 0;
        bool busy = false;
        juce::String error;
        uint32_t version = 0;
    };
    static void saveSeries (const juce::File& f, const std::vector<TimeSeries>& ser)
    {
        juce::Array<juce::var> arr;
        for (auto& s : ser)
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("name", s.name); o->setProperty ("unit", s.unit);
            juce::Array<juce::var> t, v;
            for (size_t i = 0; i < s.value.size(); ++i) { t.add ((juce::int64) s.timeMs[i]); v.add (s.value[i]); }
            o->setProperty ("t", t); o->setProperty ("v", v);
            arr.add (juce::var (o));
        }
        f.replaceWithText (juce::JSON::toString (juce::var (arr), true));
    }
    static std::vector<TimeSeries> loadSeries (const juce::File& f)
    {
        std::vector<TimeSeries> out;
        const auto v = juce::JSON::parse (f.loadFileAsString());
        if (! v.isArray()) return out;
        for (auto& e : *v.getArray())
        {
            TimeSeries s; s.name = e["name"].toString(); s.unit = e["unit"].toString();
            if (auto* t = e["t"].getArray()) for (auto& x : *t) s.timeMs.push_back ((int64_t) (juce::int64) x);
            if (auto* vv = e["v"].getArray()) for (auto& x : *vv) s.value.push_back ((float) (double) x);
            if (s.timeMs.size() == s.value.size()) out.push_back (s);
        }
        return out;
    }
    static void loadCache (State& s)
    {
        const auto x = s.folder.getChildFile ("solar.xml");
        if (x.existsAsFile()) { s.data = parseSolarXml (x.loadFileAsString()); s.fetchedMs = x.getLastModificationTime().toMilliseconds(); }
        const auto k = s.folder.getChildFile ("noaa-kp.json");
        if (k.existsAsFile()) s.kp = parseKpJson (k.loadFileAsString());
        auto w = loadSeries (s.folder.getChildFile ("noaa-wind.json"));
        if (w.size() == 2) { s.windSpeed = w[0]; s.windDensity = w[1]; }
        auto mg = loadSeries (s.folder.getChildFile ("noaa-mag.json"));
        if (mg.size() == 2) { s.bt = mg[0]; s.bzSeries = mg[1]; }
    }

    std::shared_ptr<State> st;
    net::Job job;
};
} // namespace ns::radio
