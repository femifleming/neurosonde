// Neurosonde weather — live weather from the National Weather Service API (US) and Open-Meteo (worldwide),
// fetched politely on a background thread, cached to files, parsed into plain structs and time series, with
// derived quantities (sun, moon, wet bulb, tendencies, sounding indices ...) and the modulation sources.
//
// Threads: WeatherService runs two background threads.
//   fetch thread — the only one that touches the network; one request at a time, >= 0.5 s apart, every request
//                  with a timeout and cancellable; rebuilds the Snapshot after each successful fetch.
//   mod thread   — ~10 times a second evaluates the modulation sources at the chosen time (live / offset /
//                  time lapse) and publishes them into the ModBank the audio thread reads (lock-free).
// The UI calls snapshot(): a shared_ptr<const Snapshot> copied under a mutex (never from the audio thread).
// Shutdown (destructor) cancels any request in flight and joins within ~2 s.
//
// Refresh intervals: observations 10 min (history 30 min, incremental), alerts 2 min, forecasts / grid 60 min,
// Open-Meteo current 15 min, Open-Meteo hourly / air quality / marine 60 min, NWS point + stations 24 h,
// AFD 60 min, NWR broadcast text 30 min. Failures back off exponentially (1 min .. 30 min).
// Cache: <cacheFolder>/<lat_lon>/<endpoint>.json (or .xml) — written atomically, read at start / on location change.
#pragma once
#include "Location.h"
#include "Net.h"
#include "WeatherMod.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <condition_variable>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

namespace ns::weather
{
inline constexpr const char* kNwsAttribution = "National Weather Service (api.weather.gov)";
inline constexpr const char* kOpenMeteoAttribution = "Open-Meteo.com (CC BY 4.0)";
inline constexpr const char* kOpenMeteoAirAttribution = "Open-Meteo.com (CC BY 4.0) — air quality: CAMS / Copernicus Atmosphere Monitoring Service";
inline constexpr const char* kOpenMeteoMarineAttribution = "Open-Meteo.com (CC BY 4.0) — marine: DWD, NOAA, ECMWF, Météo-France wave models";
inline constexpr const char* kGeocodingAttribution = "Open-Meteo geocoding (CC BY 4.0), data from GeoNames";

//==============================================================================
struct NwsPoint
{
    bool valid = false;
    std::string office, gridId, forecastUrl, hourlyUrl, gridUrl, stationsUrl, forecastZone, county, fireWeatherZone, timeZone, radarStation;
    int gridX = 0, gridY = 0;
    std::string city, state;                 // nearest named place
    double cityDistanceKm = kNaN, cityBearing = kNaN;
    std::string nwrTransmitter, nwrSameCode, nwrAreaBroadcastUrl, nwrPointBroadcastUrl;
    double sunrise = kNaN, sunset = kNaN, transit = kNaN, civilBegin = kNaN, civilEnd = kNaN, nauticalBegin = kNaN, nauticalEnd = kNaN, astroBegin = kNaN, astroEnd = kNaN;
};

struct ForecastPeriod
{
    int number = 0;
    std::string name, trend, windSpeed, windDirection, icon, shortForecast, detailedForecast, tempUnit;
    double start = kNaN, end = kNaN;
    bool isDaytime = false;
    double tempC = kNaN, tempOriginal = kNaN, pop = kNaN, dewC = kNaN, rh = kNaN, windMs = kNaN;
};
struct NwsForecast
{
    bool valid = false;
    double generated = kNaN, updated = kNaN, elevation = kNaN;
    std::string validTimes, units, generator;
    std::vector<ForecastPeriod> periods;
};

/** one numeric layer of the NWS raw forecast grid */
struct GridLayer
{
    std::string key, uom, unit;        // "temperature", "wmoUnit:degC", "°C"
    std::vector<Interval> intervals;   // as published (values converted to `unit`)
    Series hourly;                     // expanded to one value per hour (amounts -> per hour)
};
struct GridWeather { double start = kNaN, duration = 0; std::string coverage, weather, intensity, attributes; double visibilityM = kNaN; };
struct GridHazard { double start = kNaN, duration = 0; std::string phenomenon, significance; int eventNumber = 0; };
struct NwsGrid
{
    bool valid = false;
    double updated = kNaN, elevation = kNaN;
    std::string validTimes, office;
    std::vector<GridLayer> layers;           // every numeric layer, including the empty ones
    std::vector<GridWeather> weather;
    std::vector<GridHazard> hazards;
    const GridLayer* layer (const std::string& key) const noexcept
    {
        for (const auto& l : layers) if (l.key == key) return &l;
        return nullptr;
    }
};

struct Station
{
    std::string id, name, timezone, forecastZone, county;
    double lat = kNaN, lon = kNaN, elevation = kNaN, distanceKm = kNaN, bearing = kNaN;
};
struct CloudLayer { double baseM = kNaN; std::string amount; };
struct PresentWeather { std::string intensity, modifier, weather, raw; bool inVicinity = false; };
struct Observation
{
    bool valid = false;
    std::string stationId, stationName, rawMessage, text, icon;
    double time = kNaN, lat = kNaN, lon = kNaN, elevation = kNaN;
    double tempC = kNaN, dewC = kNaN, windDir = kNaN, windMs = kNaN, gustMs = kNaN, pressureHpa = kNaN, seaLevelHpa = kNaN, visibilityM = kNaN;
    double max24C = kNaN, min24C = kNaN, precip1h = kNaN, precip3h = kNaN, precip6h = kNaN, rh = kNaN, windChillC = kNaN, heatIndexC = kNaN;
    std::vector<CloudLayer> clouds;
    std::vector<PresentWeather> present;
    std::map<std::string, std::string> qc;   // quality control flag per field ("V" verified, "C" coarse pass, "Z" not checked ...)
};

/** a P-VTEC string "/O.NEW.KLWX.WI.Y.0009.261130T1400Z-261130T1800Z/" */
struct Vtec
{
    std::string raw, productClass, action, actionName, office, phenomena, phenomenaName, significance, significanceName;
    int etn = 0;
    double begin = kNaN, end = kNaN;      // NaN = "until further notice" / "already in effect"
    bool valid = false;
};
struct Alert
{
    std::string id, event, severity, urgency, certainty, status, messageType, category, response, headline, description, instruction,
                areaDesc, sender, senderName, nwsHeadline, awipsId, wmoId, easOriginator, eventCodeSame, eventCodeNws, scope, web;
    double sent = kNaN, effective = kNaN, onset = kNaN, expires = kNaN, ends = kNaN;
    double severityLevel = 0;                     // 0..1 (meteo::severityLevel)
    std::vector<std::string> same, ugc, blockChannels, affectedZones;
    std::vector<Vtec> vtec;
};
struct Product
{
    bool valid = false;
    std::string id, code, name, office, wmoId, text;
    double issued = kNaN;
    struct Section { std::string title, body; };
    std::vector<Section> sections;               // ".SYNOPSIS...", ".NEAR TERM..." etc.
};
/** the NWS's own text of what a NOAA Weather Radio transmitter is broadcasting (SSML) */
struct NwrBroadcast
{
    bool valid = false;
    std::string transmitter, frequency, stationId, requesterSameCode;
    std::vector<std::string> sameLocations, paragraphs;
};

struct NwsData
{
    NwsPoint point;
    NwsForecast forecast, hourly;
    NwsGrid grid;
    std::vector<Station> stations;
    Observation latest;
    std::vector<Observation> history;            // oldest first, last ~24 h
    std::vector<Alert> alerts;
    double alertsUpdated = kNaN;
    std::string alertsTitle;
    Product afd;
    NwrBroadcast nwr;
};

/** an Open-Meteo response (forecast, air quality or marine) */
struct OpenMeteo
{
    bool valid = false;
    std::string error, timezone, timezoneAbbrev;
    double lat = kNaN, lon = kNaN, elevation = kNaN, generationMs = kNaN;
    int utcOffset = 0;
    double currentTime = kNaN; int currentInterval = 0;
    std::map<std::string, double> current;
    std::map<std::string, std::string> currentUnits, hourlyUnits, m15Units, dailyUnits;
    std::map<std::string, Series> hourly, minutely15;
    std::vector<double> dailyTime;
    std::map<std::string, std::vector<double>> daily;
    const Series* h (const std::string& k) const noexcept { auto it = hourly.find (k); return it == hourly.end() ? nullptr : &it->second; }
    double cur (const std::string& k) const noexcept { auto it = current.find (k); return it == current.end() ? kNaN : it->second; }
};

struct SoundingLevel { int hPa = 0; double tC = kNaN, rh = kNaN, tdC = kNaN, windMs = kNaN, windDir = kNaN, heightM = kNaN; };
struct Sounding
{
    double time = kNaN;
    std::vector<SoundingLevel> levels;           // 1000 .. 250 hPa
    double kIndex = kNaN, totalTotals = kNaN, lapse850to500 = kNaN, lapse700to500 = kNaN, shear0to6kmMs = kNaN;
};

/** everything computed locally for "now" */
struct Derived
{
    double time = kNaN;
    astro::SunState sun; astro::SunTimes sunTimes; astro::MoonState moon;
    double nextNewMoon = kNaN, nextFirstQuarter = kNaN, nextFullMoon = kNaN, nextLastQuarter = kNaN;
    std::string nowSource;                       // which source "now" comes from
    double tempC = kNaN, dewC = kNaN, rh = kNaN, windMs = kNaN, gustMs = kNaN, windDir = kNaN, pressureHpa = kNaN, surfacePressureHpa = kNaN, visibilityM = kNaN;
    double pressureTendency3h = kNaN; std::string pressureTendencyText, pressureTendencySource;
    double dewDepression = kNaN, wetBulbC = kNaN, heatIndexC = kNaN, windChillC = kNaN, feelsLikeC = kNaN;
    int beaufort = -1; std::string beaufortName, compass;
    double cloudBaseM = kNaN, mixingRatio = kNaN, absoluteHumidity = kNaN, vpdKpa = kNaN, thetaK = kNaN, thetaEK = kNaN, airDensity = kNaN, densityAltitudeM = kNaN;
    double cape = kNaN, liftedIndex = kNaN, cin = kNaN, freezingLevelM = kNaN, boundaryLayerM = kNaN;
    std::string stability;
    int weatherCode = -1; std::string weatherText;
    double aqi = kNaN, uv = kNaN; std::string aqiCategory, uvCategory;
    Sounding sounding;
};

struct SourceStatus
{
    std::string key, name, attribution, url, state = "waiting", error;
    int http = 0;
    double lastAttempt = kNaN, lastSuccess = kNaN, nextDue = kNaN;
    size_t bytes = 0;
    double millis = 0;
    bool fromCache = false, applicable = true;
};

struct Snapshot
{
    uint64_t version = 0;
    double built = kNaN;
    Location location;
    bool us = false, marineApplicable = true;
    NwsData nws;
    OpenMeteo om, air, marine;
    std::map<std::string, Series> observed;     // obs history as series: temp, dew, rh, pressure, wind, gust, wind_dir, visibility
    Derived derived;
    ModData mod;
    std::vector<SourceStatus> status;
    std::vector<std::string> attributions;
};

//==============================================================================
// parsers (pure functions of the response text; malformed input gives valid = false, never a crash)
namespace detail
{
    inline double qv (const juce::var& obj, const char* key, std::string* unitOut = nullptr, std::string* qcOut = nullptr)
    {
        const auto& q = net::at (obj, key);
        if (q.isObject())
        {
            const double v = net::num (net::at (q, "value"));
            std::string u;
            const double r = isNum (v) ? meteo::toBaseUnit (v, net::str (net::at (q, "unitCode")), u) : kNaN;
            if (unitOut) *unitOut = u;
            if (qcOut) *qcOut = net::str (net::at (q, "qualityControl"));
            return r;
        }
        return net::num (q);
    }
    inline std::string lastPathPart (const std::string& url)
    {
        const auto p = url.find_last_of ('/');
        return p == std::string::npos ? url : url.substr (p + 1);
    }
    /** "10 to 15 mph" / "5 mph" / "20 km/h" -> the largest number, m/s */
    inline double windTextMs (const std::string& s)
    {
        double best = kNaN; double cur = 0; bool in = false;
        for (size_t i = 0; i <= s.size(); ++i)
        {
            const char c = i < s.size() ? s[i] : ' ';
            if (c >= '0' && c <= '9') { cur = cur * 10 + (c - '0'); in = true; }
            else if (in) { best = isNum (best) ? std::max (best, cur) : cur; cur = 0; in = false; }
        }
        if (! isNum (best)) return kNaN;
        if (s.find ("km") != std::string::npos) return best / 3.6;
        if (s.find ("kt") != std::string::npos) return meteo::knToMs (best);
        return meteo::mphToMs (best);
    }
}

inline NwsPoint parseNwsPoint (const std::string& json)
{
    NwsPoint p;
    const auto v = net::parseJson (json);
    const auto& pr = net::at (v, "properties");
    if (! pr.isObject()) return p;
    p.office = net::str (net::at (pr, "cwa")); p.gridId = net::str (net::at (pr, "gridId"));
    p.gridX = (int) std::lround (isNum (net::num (net::at (pr, "gridX"))) ? net::num (net::at (pr, "gridX")) : 0);
    p.gridY = (int) std::lround (isNum (net::num (net::at (pr, "gridY"))) ? net::num (net::at (pr, "gridY")) : 0);
    p.forecastUrl = net::str (net::at (pr, "forecast")); p.hourlyUrl = net::str (net::at (pr, "forecastHourly"));
    p.gridUrl = net::str (net::at (pr, "forecastGridData")); p.stationsUrl = net::str (net::at (pr, "observationStations"));
    p.forecastZone = detail::lastPathPart (net::str (net::at (pr, "forecastZone")));
    p.county = detail::lastPathPart (net::str (net::at (pr, "county")));
    p.fireWeatherZone = detail::lastPathPart (net::str (net::at (pr, "fireWeatherZone")));
    p.timeZone = net::str (net::at (pr, "timeZone")); p.radarStation = net::str (net::at (pr, "radarStation"));
    const auto& rl = net::at (net::at (pr, "relativeLocation"), "properties");
    p.city = net::str (net::at (rl, "city")); p.state = net::str (net::at (rl, "state"));
    p.cityDistanceKm = detail::qv (rl, "distance") / 1000.0; p.cityBearing = detail::qv (rl, "bearing");
    const auto& nwr = net::at (pr, "nwr");
    p.nwrTransmitter = net::str (net::at (nwr, "transmitter")); p.nwrSameCode = net::str (net::at (nwr, "sameCode"));
    p.nwrAreaBroadcastUrl = net::str (net::at (nwr, "areaBroadcast")); p.nwrPointBroadcastUrl = net::str (net::at (nwr, "pointBroadcast"));
    const auto& a = net::at (pr, "astronomicalData");
    p.sunrise = net::time (net::at (a, "sunrise")); p.sunset = net::time (net::at (a, "sunset")); p.transit = net::time (net::at (a, "transit"));
    p.civilBegin = net::time (net::at (a, "civilTwilightBegin")); p.civilEnd = net::time (net::at (a, "civilTwilightEnd"));
    p.nauticalBegin = net::time (net::at (a, "nauticalTwilightBegin")); p.nauticalEnd = net::time (net::at (a, "nauticalTwilightEnd"));
    p.astroBegin = net::time (net::at (a, "astronomicalTwilightBegin")); p.astroEnd = net::time (net::at (a, "astronomicalTwilightEnd"));
    p.valid = ! p.gridId.empty() && ! p.forecastUrl.empty();
    return p;
}

inline NwsForecast parseNwsForecast (const std::string& json)
{
    NwsForecast f;
    const auto v = net::parseJson (json);
    const auto& pr = net::at (v, "properties");
    if (! pr.isObject()) return f;
    f.generated = net::time (net::at (pr, "generatedAt")); f.updated = net::time (net::at (pr, "updateTime"));
    f.validTimes = net::str (net::at (pr, "validTimes")); f.units = net::str (net::at (pr, "units")); f.generator = net::str (net::at (pr, "forecastGenerator"));
    f.elevation = detail::qv (pr, "elevation");
    const auto& per = net::at (pr, "periods");
    if (per.isArray())
        for (int i = 0; i < per.size(); ++i)
        {
            const auto& p = per[i];
            ForecastPeriod fp;
            fp.number = (int) (isNum (net::num (net::at (p, "number"))) ? net::num (net::at (p, "number")) : i + 1);
            fp.name = net::str (net::at (p, "name")); fp.start = net::time (net::at (p, "startTime")); fp.end = net::time (net::at (p, "endTime"));
            fp.isDaytime = net::at (p, "isDaytime").isBool() && (bool) net::at (p, "isDaytime");
            fp.tempOriginal = net::num (net::at (p, "temperature")); fp.tempUnit = net::str (net::at (p, "temperatureUnit"));
            if (net::at (p, "temperature").isObject()) { std::string u; fp.tempC = detail::qv (p, "temperature", &u); }
            else fp.tempC = fp.tempUnit == "F" ? meteo::fToC (fp.tempOriginal) : fp.tempOriginal;
            fp.trend = net::str (net::at (p, "temperatureTrend"));
            fp.pop = detail::qv (p, "probabilityOfPrecipitation"); fp.dewC = detail::qv (p, "dewpoint"); fp.rh = detail::qv (p, "relativeHumidity");
            fp.windSpeed = net::str (net::at (p, "windSpeed")); fp.windDirection = net::str (net::at (p, "windDirection"));
            fp.windMs = detail::windTextMs (fp.windSpeed);
            fp.icon = net::str (net::at (p, "icon")); fp.shortForecast = net::str (net::at (p, "shortForecast")); fp.detailedForecast = net::str (net::at (p, "detailedForecast"));
            if (isNum (fp.start)) f.periods.push_back (std::move (fp));
        }
    f.valid = ! f.periods.empty();
    return f;
}

/** grid layers whose values are amounts over the interval (expanded to per-hour rates) */
inline bool isAmountLayer (const std::string& k) { return k == "quantitativePrecipitation" || k == "snowfallAmount" || k == "iceAccumulation"; }

inline NwsGrid parseNwsGrid (const std::string& json)
{
    NwsGrid g;
    const auto v = net::parseJson (json);
    const auto& pr = net::at (v, "properties");
    if (! pr.isObject() || pr.getDynamicObject() == nullptr) return g;
    g.updated = net::time (net::at (pr, "updateTime")); g.validTimes = net::str (net::at (pr, "validTimes"));
    g.elevation = detail::qv (pr, "elevation"); g.office = net::str (net::at (pr, "gridId"));
    for (const auto& prop : pr.getDynamicObject()->getProperties())
    {
        const auto key = prop.name.toString().toStdString();
        const auto& layer = prop.value;
        const auto& values = net::at (layer, "values");
        if (! layer.isObject() || ! values.isArray()) continue;
        if (key == "weather")
        {
            for (int i = 0; i < values.size(); ++i)
            {
                double s = kNaN, d = 0;
                if (! parseValidTime (net::str (net::at (values[i], "validTime")), s, d)) continue;
                const auto& arr = net::at (values[i], "value");
                for (int j = 0; arr.isArray() && j < arr.size(); ++j)
                {
                    GridWeather w; w.start = s; w.duration = d;
                    w.coverage = net::str (net::at (arr[j], "coverage")); w.weather = net::str (net::at (arr[j], "weather"));
                    w.intensity = net::str (net::at (arr[j], "intensity")); w.visibilityM = detail::qv (arr[j], "visibility");
                    for (auto& a : net::strings (net::at (arr[j], "attributes"))) w.attributes += (w.attributes.empty() ? "" : ", ") + a;
                    if (! w.weather.empty() || ! w.coverage.empty()) g.weather.push_back (w);
                }
            }
            continue;
        }
        if (key == "hazards")
        {
            for (int i = 0; i < values.size(); ++i)
            {
                double s = kNaN, d = 0;
                if (! parseValidTime (net::str (net::at (values[i], "validTime")), s, d)) continue;
                const auto& arr = net::at (values[i], "value");
                for (int j = 0; arr.isArray() && j < arr.size(); ++j)
                {
                    GridHazard h; h.start = s; h.duration = d;
                    h.phenomenon = net::str (net::at (arr[j], "phenomenon")); h.significance = net::str (net::at (arr[j], "significance"));
                    const double en = net::num (net::at (arr[j], "event_number")); h.eventNumber = isNum (en) ? (int) en : 0;
                    g.hazards.push_back (h);
                }
            }
            continue;
        }
        GridLayer L; L.key = key; L.uom = net::str (net::at (layer, "uom"));
        for (int i = 0; i < values.size(); ++i)
        {
            double s = kNaN, d = 0;
            if (! parseValidTime (net::str (net::at (values[i], "validTime")), s, d)) continue;
            const double raw = net::num (net::at (values[i], "value"));
            std::string u;
            const double val = isNum (raw) ? (L.uom.empty() ? raw : meteo::toBaseUnit (raw, L.uom, u)) : kNaN;
            if (! u.empty()) L.unit = u;
            L.intervals.push_back ({ s, d, val });
        }
        if (L.unit.empty() && ! L.uom.empty()) meteo::toBaseUnit (0, L.uom, L.unit);
        const bool amount = isAmountLayer (key);
        const bool angle = key.find ("Direction") != std::string::npos;
        L.hourly = expandIntervals (L.intervals, key, amount ? L.unit + "/h" : L.unit, amount, 3600.0, angle ? Interp::Angle : Interp::Smooth);
        g.layers.push_back (std::move (L));
    }
    g.valid = ! g.layers.empty();
    return g;
}

inline std::vector<Station> parseNwsStations (const std::string& json, double lat = kNaN, double lon = kNaN)
{
    std::vector<Station> out;
    const auto v = net::parseJson (json);
    const auto& feats = net::at (v, "features");
    if (! feats.isArray()) return out;
    for (int i = 0; i < feats.size(); ++i)
    {
        const auto& f = feats[i];
        const auto& p = net::at (f, "properties");
        Station s;
        s.id = net::str (net::at (p, "stationIdentifier")); s.name = net::str (net::at (p, "name")); s.timezone = net::str (net::at (p, "timeZone"));
        s.forecastZone = detail::lastPathPart (net::str (net::at (p, "forecast"))); s.county = detail::lastPathPart (net::str (net::at (p, "county")));
        s.elevation = detail::qv (p, "elevation");
        const auto& c = net::at (net::at (f, "geometry"), "coordinates");
        s.lon = net::num (net::at (c, 0)); s.lat = net::num (net::at (c, 1));
        s.distanceKm = detail::qv (p, "distance") / 1000.0; s.bearing = detail::qv (p, "bearing");
        if (isNum (lat) && isNum (s.lat)) { s.distanceKm = distanceKm (lat, lon, s.lat, s.lon); s.bearing = bearingDeg (lat, lon, s.lat, s.lon); }
        if (! s.id.empty()) out.push_back (std::move (s));
    }
    if (isNum (lat)) std::stable_sort (out.begin(), out.end(), [] (const Station& a, const Station& b) { return a.distanceKm < b.distanceKm; });
    return out;
}

/** one observation from a feature's "properties" object */
inline Observation parseNwsObservationProperties (const juce::var& p)
{
    Observation o;
    if (! p.isObject()) return o;
    o.stationId = net::str (net::at (p, "stationId"));
    if (o.stationId.empty()) o.stationId = detail::lastPathPart (net::str (net::at (p, "station")));
    o.stationName = net::str (net::at (p, "stationName"));
    o.time = net::time (net::at (p, "timestamp"));
    o.rawMessage = net::str (net::at (p, "rawMessage")); o.text = net::str (net::at (p, "textDescription")); o.icon = net::str (net::at (p, "icon"));
    o.elevation = detail::qv (p, "elevation");
    auto q = [&] (const char* key) { std::string u, qc; const double v = detail::qv (p, key, &u, &qc); if (! qc.empty()) o.qc[key] = qc; return v; };
    o.tempC = q ("temperature"); o.dewC = q ("dewpoint"); o.windDir = q ("windDirection"); o.windMs = q ("windSpeed"); o.gustMs = q ("windGust");
    o.pressureHpa = q ("barometricPressure"); o.seaLevelHpa = q ("seaLevelPressure"); o.visibilityM = q ("visibility");
    o.max24C = q ("maxTemperatureLast24Hours"); o.min24C = q ("minTemperatureLast24Hours");
    o.precip1h = q ("precipitationLastHour"); o.precip3h = q ("precipitationLast3Hours"); o.precip6h = q ("precipitationLast6Hours");
    o.rh = q ("relativeHumidity"); o.windChillC = q ("windChill"); o.heatIndexC = q ("heatIndex");
    const auto& cl = net::at (p, "cloudLayers");
    for (int i = 0; cl.isArray() && i < cl.size(); ++i) o.clouds.push_back ({ detail::qv (cl[i], "base"), net::str (net::at (cl[i], "amount")) });
    const auto& pw = net::at (p, "presentWeather");
    for (int i = 0; pw.isArray() && i < pw.size(); ++i)
    {
        PresentWeather w;
        w.intensity = net::str (net::at (pw[i], "intensity")); w.modifier = net::str (net::at (pw[i], "modifier"));
        w.weather = net::str (net::at (pw[i], "weather")); w.raw = net::str (net::at (pw[i], "rawString"));
        w.inVicinity = net::at (pw[i], "inVicinity").isBool() && (bool) net::at (pw[i], "inVicinity");
        o.present.push_back (w);
    }
    o.valid = isNum (o.time) && (isNum (o.tempC) || isNum (o.windMs) || isNum (o.pressureHpa) || isNum (o.dewC));
    return o;
}
inline Observation parseNwsObservation (const std::string& json)
{
    const auto v = net::parseJson (json);
    auto o = parseNwsObservationProperties (net::at (v, "properties"));
    const auto& c = net::at (net::at (v, "geometry"), "coordinates");
    o.lon = net::num (net::at (c, 0)); o.lat = net::num (net::at (c, 1));
    return o;
}
/** an observations collection -> oldest first */
inline std::vector<Observation> parseNwsObservations (const std::string& json)
{
    std::vector<Observation> out;
    const auto v = net::parseJson (json);
    const auto& feats = net::at (v, "features");
    for (int i = 0; feats.isArray() && i < feats.size(); ++i)
    {
        auto o = parseNwsObservationProperties (net::at (feats[i], "properties"));
        if (isNum (o.time)) out.push_back (std::move (o));
    }
    std::sort (out.begin(), out.end(), [] (const Observation& a, const Observation& b) { return a.time < b.time; });
    out.erase (std::unique (out.begin(), out.end(), [] (const Observation& a, const Observation& b) { return a.time == b.time; }), out.end());
    return out;
}

inline const char* vtecPhenomenon (const std::string& p)
{
    struct P { const char* c; const char* n; };
    static constexpr P t[] = { { "AF", "Ashfall" }, { "AS", "Air Stagnation" }, { "BH", "Beach Hazard" }, { "BW", "Brisk Wind" }, { "BZ", "Blizzard" },
        { "CF", "Coastal Flood" }, { "CW", "Cold Weather" }, { "DF", "Debris Flow" }, { "DS", "Dust Storm" }, { "DU", "Blowing Dust" }, { "EC", "Extreme Cold" },
        { "EH", "Excessive Heat" }, { "XH", "Extreme Heat" }, { "EW", "Extreme Wind" }, { "FA", "Areal Flood" }, { "FF", "Flash Flood" }, { "FG", "Dense Fog" },
        { "FL", "Flood" }, { "FR", "Frost" }, { "FW", "Fire Weather" }, { "FZ", "Freeze" }, { "GL", "Gale" }, { "HF", "Hurricane Force Wind" },
        { "HT", "Heat" }, { "HU", "Hurricane" }, { "HW", "High Wind" }, { "HY", "Hydrologic" }, { "HZ", "Hard Freeze" }, { "IS", "Ice Storm" },
        { "LE", "Lake Effect Snow" }, { "LO", "Low Water" }, { "LS", "Lakeshore Flood" }, { "LW", "Lake Wind" }, { "MA", "Marine" }, { "MF", "Dense Fog (marine)" },
        { "MH", "Ashfall (marine)" }, { "MS", "Dense Smoke (marine)" }, { "RB", "Small Craft for Rough Bar" }, { "RP", "Rip Current" }, { "SC", "Small Craft" },
        { "SE", "Hazardous Seas" }, { "SI", "Small Craft for Winds" }, { "SM", "Dense Smoke" }, { "SQ", "Snow Squall" }, { "SR", "Storm" }, { "SS", "Storm Surge" },
        { "SU", "High Surf" }, { "SV", "Severe Thunderstorm" }, { "SW", "Small Craft for Hazardous Seas" }, { "TO", "Tornado" }, { "TR", "Tropical Storm" },
        { "TS", "Tsunami" }, { "TY", "Typhoon" }, { "UP", "Heavy Freezing Spray" }, { "WC", "Wind Chill" }, { "WI", "Wind" }, { "WS", "Winter Storm" },
        { "WW", "Winter Weather" }, { "ZF", "Freezing Fog" }, { "ZR", "Freezing Rain" }, { "ZY", "Freezing Spray" } };
    for (auto& x : t) if (p == x.c) return x.n;
    return "unknown phenomenon";
}

inline Vtec parseVtec (const std::string& raw)
{
    Vtec v; v.raw = raw;
    std::string s = raw;
    while (! s.empty() && (s.front() == '/' || s.front() == ' ')) s.erase (s.begin());
    while (! s.empty() && (s.back() == '/' || s.back() == ' ')) s.pop_back();
    std::vector<std::string> f; std::string cur;
    for (char c : s) { if (c == '.') { f.push_back (cur); cur.clear(); } else cur += c; }
    f.push_back (cur);
    if (f.size() != 7) return v;
    v.productClass = f[0]; v.action = f[1]; v.office = f[2]; v.phenomena = f[3]; v.significance = f[4];
    v.etn = std::atoi (f[5].c_str());
    static const std::map<std::string, std::string> acts { { "NEW", "new" }, { "CON", "continued" }, { "EXT", "extended in time" }, { "EXA", "extended in area" },
        { "EXB", "extended in time and area" }, { "UPG", "upgraded" }, { "CAN", "cancelled" }, { "EXP", "expired" }, { "COR", "correction" }, { "ROU", "routine" } };
    auto it = acts.find (v.action); v.actionName = it == acts.end() ? v.action : it->second;
    static const std::map<std::string, std::string> sig { { "W", "Warning" }, { "A", "Watch" }, { "Y", "Advisory" }, { "S", "Statement" },
        { "F", "Forecast" }, { "O", "Outlook" }, { "N", "Synopsis" } };
    auto is = sig.find (v.significance); v.significanceName = is == sig.end() ? v.significance : is->second;
    v.phenomenaName = vtecPhenomenon (v.phenomena);
    auto vt = [] (const std::string& t) -> double   // yymmddThhnnZ
    {
        if (t.size() != 12 || t == "000000T0000Z") return kNaN;
        const int yy = std::atoi (t.substr (0, 2).c_str()), mm = std::atoi (t.substr (2, 2).c_str()), dd = std::atoi (t.substr (4, 2).c_str());
        const int hh = std::atoi (t.substr (7, 2).c_str()), mi = std::atoi (t.substr (9, 2).c_str());
        if (mm < 1 || mm > 12 || dd < 1 || dd > 31) return kNaN;
        return unixFromUtc (2000 + yy, mm, dd, hh, mi);
    };
    const auto dash = f[6].find ('-');
    if (dash != std::string::npos) { v.begin = vt (f[6].substr (0, dash)); v.end = vt (f[6].substr (dash + 1)); }
    v.valid = v.productClass.size() == 1 && v.office.size() == 4;
    return v;
}

inline std::vector<Alert> parseNwsAlerts (const std::string& json, double* updated = nullptr, std::string* title = nullptr)
{
    std::vector<Alert> out;
    const auto v = net::parseJson (json);
    if (updated) *updated = net::time (net::at (v, "updated"));
    if (title) *title = net::str (net::at (v, "title"));
    const auto& feats = net::at (v, "features");
    for (int i = 0; feats.isArray() && i < feats.size(); ++i)
    {
        const auto& p = net::at (feats[i], "properties");
        if (! p.isObject()) continue;
        Alert a;
        a.id = net::str (net::at (p, "id")); a.event = net::str (net::at (p, "event"));
        a.severity = net::str (net::at (p, "severity")); a.urgency = net::str (net::at (p, "urgency")); a.certainty = net::str (net::at (p, "certainty"));
        a.status = net::str (net::at (p, "status")); a.messageType = net::str (net::at (p, "messageType")); a.category = net::str (net::at (p, "category"));
        a.response = net::str (net::at (p, "response")); a.headline = net::str (net::at (p, "headline")); a.description = net::str (net::at (p, "description"));
        a.instruction = net::str (net::at (p, "instruction")); a.areaDesc = net::str (net::at (p, "areaDesc"));
        a.sender = net::str (net::at (p, "sender")); a.senderName = net::str (net::at (p, "senderName")); a.scope = net::str (net::at (p, "scope"));
        a.web = net::str (net::at (p, "web"));
        a.sent = net::time (net::at (p, "sent")); a.effective = net::time (net::at (p, "effective")); a.onset = net::time (net::at (p, "onset"));
        a.expires = net::time (net::at (p, "expires")); a.ends = net::time (net::at (p, "ends"));
        const auto& geo = net::at (p, "geocode");
        a.same = net::strings (net::at (geo, "SAME")); a.ugc = net::strings (net::at (geo, "UGC"));
        for (auto& z : net::strings (net::at (p, "affectedZones"))) a.affectedZones.push_back (detail::lastPathPart (z));
        const auto& par = net::at (p, "parameters");
        auto first = [&] (const char* k) { auto s = net::strings (net::at (par, k)); return s.empty() ? std::string() : s[0]; };
        a.nwsHeadline = first ("NWSheadline"); a.awipsId = first ("AWIPSidentifier"); a.wmoId = first ("WMOidentifier"); a.easOriginator = first ("EAS-ORG");
        a.blockChannels = net::strings (net::at (par, "BLOCKCHANNEL"));
        for (auto& s : net::strings (net::at (par, "VTEC"))) a.vtec.push_back (parseVtec (s));
        const auto& ec = net::at (p, "eventCode");
        { auto s = net::strings (net::at (ec, "SAME")); a.eventCodeSame = s.empty() ? "" : s[0]; }
        { auto s = net::strings (net::at (ec, "NationalWeatherService")); a.eventCodeNws = s.empty() ? "" : s[0]; }
        a.severityLevel = meteo::severityLevel (a.severity);
        if (! a.event.empty()) out.push_back (std::move (a));
    }
    // most severe first, then soonest
    std::stable_sort (out.begin(), out.end(), [] (const Alert& x, const Alert& y) { return x.severityLevel > y.severityLevel; });
    return out;
}

/** /products/types/AFD/locations/XXX -> the newest product's URL */
inline std::string parseProductListLatest (const std::string& json)
{
    const auto v = net::parseJson (json);
    const auto& g = net::at (v, "@graph");
    double best = -1; std::string url;
    for (int i = 0; g.isArray() && i < g.size(); ++i)
    {
        const double t = net::time (net::at (g[i], "issuanceTime"));
        const auto id = net::str (net::at (g[i], "@id"));
        if (! id.empty() && (url.empty() || (isNum (t) && t > best))) { best = isNum (t) ? t : best; url = id; }
    }
    return url;
}

inline Product parseNwsProduct (const std::string& json)
{
    Product p;
    const auto v = net::parseJson (json);
    p.id = net::str (net::at (v, "id")); p.code = net::str (net::at (v, "productCode")); p.name = net::str (net::at (v, "productName"));
    p.office = net::str (net::at (v, "issuingOffice")); p.wmoId = net::str (net::at (v, "wmoCollectiveId"));
    p.issued = net::time (net::at (v, "issuanceTime")); p.text = net::str (net::at (v, "productText"));
    // sections: lines starting with ".NAME..." up to "&&"
    std::string title, body;
    size_t pos = 0;
    auto flush = [&] { if (! title.empty() || ! body.empty()) { while (! body.empty() && (body.back() == '\n' || body.back() == ' ')) body.pop_back(); if (! body.empty() || ! title.empty()) p.sections.push_back ({ title, body }); } title.clear(); body.clear(); };
    while (pos < p.text.size())
    {
        size_t e = p.text.find ('\n', pos); if (e == std::string::npos) e = p.text.size();
        const std::string line = p.text.substr (pos, e - pos);
        pos = e + 1;
        if (line.size() > 1 && line[0] == '.' && std::isupper ((unsigned char) line[1]))
        {
            flush();
            const auto dots = line.find ("...");
            title = line.substr (1, dots == std::string::npos ? std::string::npos : dots - 1);
            if (dots != std::string::npos && dots + 3 < line.size()) body = line.substr (dots + 3) + "\n";
        }
        else if (line == "&&" || line == "$$") flush();
        else if (! title.empty()) body += line + "\n";
    }
    flush();
    p.valid = ! p.text.empty();
    return p;
}

/** the NWR broadcast SSML (<speak><p><s>..</s><mark name="{'transmitter': '162.400'}"/></p>...) */
inline NwrBroadcast parseNwrSsml (const std::string& xml)
{
    NwrBroadcast b;
    auto doc = juce::XmlDocument::parse (juce::String::fromUTF8 (xml.data(), (int) xml.size()));
    if (doc == nullptr) return b;
    auto markValue = [] (const juce::String& name, const char* key) -> std::string
    {
        const auto k = juce::String ("'") + key + "'";
        const int i = name.indexOf (k);
        if (i < 0) return {};
        auto rest = name.substring (i + k.length()).fromFirstOccurrenceOf (":", false, false).trim();
        rest = rest.trimCharactersAtStart (" '\"").upToFirstOccurrenceOf ("'", false, false);
        return rest.trim().toStdString();
    };
    std::function<void (const juce::XmlElement&)> walk = [&] (const juce::XmlElement& e)
    {
        for (auto* c : e.getChildIterator())
        {
            if (c->hasTagName ("mark"))
            {
                const auto n = c->getStringAttribute ("name");
                if (auto s = markValue (n, "transmitter"); ! s.empty()) b.frequency = s;
                if (auto s = markValue (n, "stationId"); ! s.empty()) b.stationId = s;
                if (auto s = markValue (n, "requesterSameCode"); ! s.empty()) b.requesterSameCode = s;
                if (auto s = markValue (n, "sameLocations"); ! s.empty())
                {
                    juce::StringArray parts; parts.addTokens (juce::String (s), ",", "");
                    for (auto& x : parts) if (x.trim().isNotEmpty()) b.sameLocations.push_back (x.trim().toStdString());
                }
            }
            else if (c->hasTagName ("p"))
            {
                auto t = c->getAllSubText().replace ("\n", " ").trim();
                while (t.contains ("  ")) t = t.replace ("  ", " ");
                if (t.isNotEmpty()) b.paragraphs.push_back (t.toStdString());
                walk (*c);
            }
            else walk (*c);
        }
    };
    walk (*doc);
    b.transmitter = b.stationId;
    b.valid = ! b.paragraphs.empty();
    return b;
}

/** any Open-Meteo response: forecast, air quality, marine */
inline OpenMeteo parseOpenMeteo (const std::string& json)
{
    OpenMeteo o;
    const auto v = net::parseJson (json);
    if (! v.isObject()) { o.error = "unreadable response"; return o; }
    if (net::at (v, "error").isBool() && (bool) net::at (v, "error")) { o.error = net::str (net::at (v, "reason")); return o; }
    o.lat = net::num (net::at (v, "latitude")); o.lon = net::num (net::at (v, "longitude")); o.elevation = net::num (net::at (v, "elevation"));
    o.generationMs = net::num (net::at (v, "generationtime_ms"));
    { const double u = net::num (net::at (v, "utc_offset_seconds")); o.utcOffset = isNum (u) ? (int) u : 0; }
    o.timezone = net::str (net::at (v, "timezone")); o.timezoneAbbrev = net::str (net::at (v, "timezone_abbreviation"));
    auto units = [] (const juce::var& u, std::map<std::string, std::string>& out)
    {
        if (auto* d = u.getDynamicObject()) for (const auto& p : d->getProperties()) out[p.name.toString().toStdString()] = net::str (p.value);
    };
    units (net::at (v, "current_units"), o.currentUnits); units (net::at (v, "hourly_units"), o.hourlyUnits);
    units (net::at (v, "minutely_15_units"), o.m15Units); units (net::at (v, "daily_units"), o.dailyUnits);
    if (auto* c = net::at (v, "current").getDynamicObject())
        for (const auto& p : c->getProperties())
        {
            const auto k = p.name.toString().toStdString();
            if (k == "time") o.currentTime = net::time (p.value);
            else if (k == "interval") { const double iv = net::num (p.value); o.currentInterval = isNum (iv) ? (int) iv : 0; }
            else o.current[k] = net::num (p.value);
        }
    auto block = [] (const juce::var& b, const std::map<std::string, std::string>& un, std::map<std::string, Series>& out)
    {
        const auto& times = net::at (b, "time");
        auto* d = b.getDynamicObject();
        if (! times.isArray() || d == nullptr) return;
        std::vector<double> t ((size_t) times.size());
        for (int i = 0; i < times.size(); ++i) t[(size_t) i] = net::time (times[i]);
        for (const auto& p : d->getProperties())
        {
            const auto k = p.name.toString().toStdString();
            if (k == "time" || ! p.value.isArray()) continue;
            Series s; s.key = k;
            auto u = un.find (k); if (u != un.end()) s.unit = u->second;
            s.interp = k.find ("direction") != std::string::npos ? Interp::Angle : (k == "weather_code" || k == "is_day") ? Interp::Step : Interp::Smooth;
            const int n = std::min (p.value.size(), (int) t.size());
            s.pts.reserve ((size_t) n);
            for (int i = 0; i < n; ++i) { const double x = net::num (p.value[i]); if (isNum (x) && isNum (t[(size_t) i])) s.pts.push_back ({ t[(size_t) i], x }); }
            out[k] = std::move (s);
        }
    };
    block (net::at (v, "hourly"), o.hourlyUnits, o.hourly);
    block (net::at (v, "minutely_15"), o.m15Units, o.minutely15);
    const auto& daily = net::at (v, "daily");
    if (auto* d = daily.getDynamicObject())
    {
        const auto& times = net::at (daily, "time");
        for (int i = 0; times.isArray() && i < times.size(); ++i) o.dailyTime.push_back (net::time (times[i]));
        for (const auto& p : d->getProperties())
        {
            const auto k = p.name.toString().toStdString();
            if (k == "time" || ! p.value.isArray()) continue;
            auto& vec = o.daily[k];
            for (int i = 0; i < p.value.size(); ++i) vec.push_back (net::num (p.value[i]));
        }
    }
    o.valid = ! o.hourly.empty() || ! o.current.empty() || ! o.minutely15.empty() || ! o.daily.empty();
    if (! o.valid && o.error.empty()) o.error = "no data in response";
    return o;
}

/** true when a marine response actually has waves (inland points come back all-null) */
inline bool marineHasData (const OpenMeteo& m)
{
    auto it = m.hourly.find ("wave_height");
    return it != m.hourly.end() && ! it->second.empty();
}

//==============================================================================
// Open-Meteo request URLs
inline const std::vector<std::string>& omHourlyVars()
{
    static const std::vector<std::string> v = []
    {
        std::vector<std::string> x { "temperature_2m", "relative_humidity_2m", "dew_point_2m", "apparent_temperature", "precipitation_probability", "precipitation",
            "rain", "showers", "snowfall", "snow_depth", "weather_code", "pressure_msl", "surface_pressure", "cloud_cover", "cloud_cover_low", "cloud_cover_mid",
            "cloud_cover_high", "visibility", "evapotranspiration", "et0_fao_evapotranspiration", "vapour_pressure_deficit", "wind_speed_10m", "wind_speed_80m",
            "wind_speed_120m", "wind_speed_180m", "wind_direction_10m", "wind_direction_80m", "wind_direction_120m", "wind_direction_180m", "wind_gusts_10m",
            "temperature_80m", "temperature_120m", "temperature_180m", "soil_temperature_0cm", "soil_temperature_6cm", "soil_temperature_18cm",
            "soil_temperature_54cm", "soil_moisture_0_to_1cm", "soil_moisture_1_to_3cm", "soil_moisture_3_to_9cm", "soil_moisture_9_to_27cm",
            "soil_moisture_27_to_81cm", "uv_index", "uv_index_clear_sky", "is_day", "sunshine_duration", "shortwave_radiation", "direct_radiation",
            "diffuse_radiation", "direct_normal_irradiance", "terrestrial_radiation", "cape", "lifted_index", "convective_inhibition", "freezing_level_height",
            "boundary_layer_height" };
        for (int p : { 1000, 925, 850, 700, 500, 300, 250 })
            for (const char* f : { "temperature_", "relative_humidity_", "wind_speed_", "wind_direction_", "geopotential_height_" })
                x.push_back (std::string (f) + std::to_string (p) + "hPa");
        return x;
    }();
    return v;
}
inline juce::String joinVars (const std::vector<std::string>& v)
{
    juce::String s; for (size_t i = 0; i < v.size(); ++i) s << (i ? "," : "") << v[i];
    return s;
}
inline juce::String latLonQuery (const Location& l)
{
    return "latitude=" + juce::String (l.lat, 4) + "&longitude=" + juce::String (l.lon, 4);
}
inline juce::String omCurrentUrl (const Location& l)
{
    static const std::vector<std::string> cur { "temperature_2m", "relative_humidity_2m", "dew_point_2m", "apparent_temperature", "is_day", "precipitation", "rain",
        "showers", "snowfall", "weather_code", "cloud_cover", "pressure_msl", "surface_pressure", "wind_speed_10m", "wind_direction_10m", "wind_gusts_10m",
        "visibility", "uv_index", "cape", "shortwave_radiation" };
    static const std::vector<std::string> m15 { "temperature_2m", "relative_humidity_2m", "dew_point_2m", "apparent_temperature", "precipitation", "rain", "snowfall",
        "weather_code", "wind_speed_10m", "wind_direction_10m", "wind_gusts_10m", "visibility", "cape", "lightning_potential", "shortwave_radiation", "is_day",
        "sunshine_duration", "freezing_level_height" };
    return "https://api.open-meteo.com/v1/forecast?" + latLonQuery (l) + "&current=" + joinVars (cur) + "&minutely_15=" + joinVars (m15)
         + "&past_minutely_15=12&forecast_minutely_15=192&timezone=auto&timeformat=unixtime&wind_speed_unit=ms";
}
inline juce::String omForecastUrl (const Location& l)
{
    static const std::vector<std::string> daily { "weather_code", "temperature_2m_max", "temperature_2m_min", "sunrise", "sunset", "daylight_duration",
        "sunshine_duration", "uv_index_max", "precipitation_sum", "precipitation_probability_max", "wind_speed_10m_max", "wind_gusts_10m_max",
        "wind_direction_10m_dominant", "shortwave_radiation_sum" };
    return "https://api.open-meteo.com/v1/forecast?" + latLonQuery (l) + "&hourly=" + joinVars (omHourlyVars()) + "&daily=" + joinVars (daily)
         + "&timezone=auto&timeformat=unixtime&wind_speed_unit=ms&past_days=1&forecast_days=7";
}
inline juce::String omAirUrl (const Location& l)
{
    return "https://air-quality-api.open-meteo.com/v1/air-quality?" + latLonQuery (l)
         + "&current=us_aqi,european_aqi,pm10,pm2_5,ozone,nitrogen_dioxide,sulphur_dioxide,carbon_monoxide,dust,aerosol_optical_depth"
           "&hourly=pm10,pm2_5,ozone,nitrogen_dioxide,sulphur_dioxide,carbon_monoxide,us_aqi,european_aqi,alder_pollen,birch_pollen,grass_pollen,"
           "mugwort_pollen,olive_pollen,ragweed_pollen&timezone=auto&timeformat=unixtime&past_days=1&forecast_days=5";
}
inline juce::String omMarineUrl (const Location& l)
{
    return "https://marine-api.open-meteo.com/v1/marine?" + latLonQuery (l)
         + "&current=wave_height,wave_direction,wave_period,sea_surface_temperature"
           "&hourly=wave_height,wave_direction,wave_period,wind_wave_height,wind_wave_direction,wind_wave_period,swell_wave_height,swell_wave_direction,"
           "swell_wave_period,sea_surface_temperature,ocean_current_velocity,ocean_current_direction&timezone=auto&timeformat=unixtime&past_days=1&forecast_days=5";
}

//==============================================================================
// building the derived values and the modulation data
namespace detail
{
    /** hourly series with the 15-minute data laid over the span it covers. scale converts a per-15-min amount to per hour. */
    inline Series merged (const OpenMeteo& om, const std::string& key, double m15Scale = 1.0)
    {
        Series s;
        if (auto* h = om.h (key)) s = *h;
        auto it = om.minutely15.find (key);
        if (it != om.minutely15.end() && it->second.size() > 2)
        {
            const double a = it->second.firstTime(), b = it->second.lastTime();
            std::vector<Sample> keep;
            for (auto& p : s.pts) if (p.t < a || p.t > b) keep.push_back (p);
            for (auto p : it->second.pts) { p.v *= m15Scale; keep.push_back (p); }
            s.pts = std::move (keep);
            if (s.key.empty()) { s.key = key; s.interp = it->second.interp; s.unit = it->second.unit; }
            s.normalise();
        }
        return s;
    }
    inline Series fromGrid (const NwsGrid& g, const char* key, double scale = 1.0, double offset = 0.0)
    {
        Series s;
        if (auto* l = g.layer (key)) { s = l->hourly; for (auto& p : s.pts) p.v = p.v * scale + offset; }
        return s;
    }
    /** pull the forecast toward the latest observation near the observation time (the gap decays with a 3 h time constant) */
    inline void biasToObservation (Series& s, double obsTime, double obsValue, bool angle = false)
    {
        if (s.empty() || ! isNum (obsTime) || ! isNum (obsValue)) return;
        const double f = s.at (obsTime, 3600);
        if (! isNum (f)) return;
        double d = obsValue - f;
        if (angle) { d = std::fmod (d, 360.0); if (d > 180) d -= 360; if (d < -180) d += 360; }
        for (auto& p : s.pts)
        {
            if (p.t < obsTime - 3 * 3600) continue;
            const double w = std::exp (-std::abs (p.t - obsTime) / (3 * 3600.0));
            p.v += d * w;
            if (angle) { p.v = std::fmod (p.v, 360.0); if (p.v < 0) p.v += 360; }
        }
        // the observation itself as a sample
        s.add (obsTime, obsValue); s.normalise();
    }
}

inline ModData buildModData (const Location& loc, const NwsData& nws, const OpenMeteo& om, const OpenMeteo& air, const OpenMeteo& marine, bool us)
{
    ModData d; d.lat = loc.lat; d.lon = loc.lon;
    auto pick = [&] (Var v, Series s) { if (! s.empty()) d[v] = std::move (s); };
    pick (Var::Temp, detail::merged (om, "temperature_2m"));
    pick (Var::Apparent, detail::merged (om, "apparent_temperature"));
    pick (Var::Dew, detail::merged (om, "dew_point_2m"));
    pick (Var::Humidity, detail::merged (om, "relative_humidity_2m"));
    pick (Var::PressureMsl, detail::merged (om, "pressure_msl"));
    pick (Var::Wind, detail::merged (om, "wind_speed_10m"));
    pick (Var::Gust, detail::merged (om, "wind_gusts_10m"));
    pick (Var::WindDir, detail::merged (om, "wind_direction_10m"));
    pick (Var::Wind850, detail::merged (om, "wind_speed_850hPa"));
    pick (Var::Cloud, detail::merged (om, "cloud_cover"));
    pick (Var::CloudLow, detail::merged (om, "cloud_cover_low"));
    pick (Var::CloudMid, detail::merged (om, "cloud_cover_mid"));
    pick (Var::CloudHigh, detail::merged (om, "cloud_cover_high"));
    pick (Var::Visibility, detail::merged (om, "visibility"));
    pick (Var::PrecipProb, detail::merged (om, "precipitation_probability"));
    pick (Var::Precip, detail::merged (om, "precipitation", 4.0));
    pick (Var::Snowfall, detail::merged (om, "snowfall", 4.0));
    pick (Var::Cape, detail::merged (om, "cape"));
    pick (Var::LiftedIndex, detail::merged (om, "lifted_index"));
    pick (Var::Cin, detail::merged (om, "convective_inhibition"));
    pick (Var::FreezingLevel, detail::merged (om, "freezing_level_height"));
    pick (Var::BoundaryLayer, detail::merged (om, "boundary_layer_height"));
    pick (Var::Uv, detail::merged (om, "uv_index"));
    pick (Var::Solar, detail::merged (om, "shortwave_radiation"));
    pick (Var::Sunshine, detail::merged (om, "sunshine_duration", 4.0));
    pick (Var::WeatherCode, detail::merged (om, "weather_code"));
    pick (Var::Aqi, detail::merged (air, "us_aqi"));
    pick (Var::Pm25, detail::merged (air, "pm2_5"));
    pick (Var::WaveHeight, detail::merged (marine, "wave_height"));
    if (us && nws.grid.valid)
    {
        const auto& g = nws.grid;
        // NWS-only and NWS-preferred layers
        pick (Var::PrecipProb, detail::fromGrid (g, "probabilityOfPrecipitation"));
        pick (Var::Thunder, detail::fromGrid (g, "probabilityOfThunder"));
        if (d[Var::Thunder].empty())
        {   // lightning activity level 1..6 -> %
            auto lal = detail::fromGrid (g, "lightningActivityLevel");
            for (auto& p : lal.pts) p.v = std::clamp ((p.v - 1) * 20.0, 0.0, 100.0);
            pick (Var::Thunder, lal);
        }
        // fall back to the grid where Open-Meteo has nothing
        auto fill = [&] (Var v, const char* key, double scale = 1.0) { if (d[v].empty()) pick (v, detail::fromGrid (g, key, scale)); };
        fill (Var::Temp, "temperature"); fill (Var::Apparent, "apparentTemperature"); fill (Var::Dew, "dewpoint"); fill (Var::Humidity, "relativeHumidity");
        fill (Var::Wind, "windSpeed"); fill (Var::Gust, "windGust"); fill (Var::WindDir, "windDirection"); fill (Var::Cloud, "skyCover");
        fill (Var::Visibility, "visibility"); fill (Var::Precip, "quantitativePrecipitation"); fill (Var::Snowfall, "snowfallAmount", 0.1);
        fill (Var::WaveHeight, "waveHeight");
        if (d[Var::WindDir].interp != Interp::Angle) d[Var::WindDir].interp = Interp::Angle;
    }
    // the latest observation bends the near-term forecast toward what is measured
    if (us && nws.latest.valid && isNum (nws.latest.time))
    {
        const auto& o = nws.latest;
        detail::biasToObservation (d[Var::Temp], o.time, o.tempC);
        detail::biasToObservation (d[Var::Dew], o.time, o.dewC);
        detail::biasToObservation (d[Var::Humidity], o.time, o.rh);
        detail::biasToObservation (d[Var::Wind], o.time, o.windMs);
        if (isNum (o.windDir) && isNum (o.windMs) && o.windMs > 0.5) detail::biasToObservation (d[Var::WindDir], o.time, o.windDir, true);
        detail::biasToObservation (d[Var::PressureMsl], o.time, o.seaLevelHpa);
    }
    d[Var::WindDir].interp = Interp::Angle; d[Var::WeatherCode].interp = Interp::Step;
    for (const auto& a : nws.alerts)
        if (a.status == "Actual" || a.status.empty())
            d.alerts.push_back ({ isNum (a.onset) ? a.onset : a.effective, isNum (a.ends) ? a.ends : a.expires, a.severityLevel, a.event });
    return d;
}

inline Sounding buildSounding (const OpenMeteo& om, double t)
{
    Sounding s; s.time = t;
    auto at = [&] (const std::string& k) { auto* x = om.h (k); return x ? x->at (t) : kNaN; };
    for (int p : { 1000, 925, 850, 700, 500, 300, 250 })
    {
        SoundingLevel L; L.hPa = p;
        const auto suf = std::to_string (p) + "hPa";
        L.tC = at ("temperature_" + suf); L.rh = at ("relative_humidity_" + suf); L.windMs = at ("wind_speed_" + suf);
        L.windDir = at ("wind_direction_" + suf); L.heightM = at ("geopotential_height_" + suf);
        L.tdC = meteo::dewPoint (L.tC, L.rh);
        if (isNum (L.tC) || isNum (L.heightM)) s.levels.push_back (L);
    }
    auto lev = [&] (int p) -> const SoundingLevel* { for (auto& l : s.levels) if (l.hPa == p) return &l; return nullptr; };
    if (auto* a = lev (850)) if (auto* b = lev (700)) if (auto* c = lev (500))
    {
        s.kIndex = meteo::kIndex (a->tC, a->tdC, b->tC, b->tdC, c->tC);
        s.totalTotals = meteo::totalTotals (a->tC, a->tdC, c->tC);
        s.lapse850to500 = meteo::lapseRate (a->tC, a->heightM, c->tC, c->heightM);
        s.lapse700to500 = meteo::lapseRate (b->tC, b->heightM, c->tC, c->heightM);
    }
    // bulk shear surface (10 m) -> 500 hPa (~5.5 km), the usual 0-6 km proxy
    const double ws = at ("wind_speed_10m"), wd = at ("wind_direction_10m");
    if (auto* c = lev (500); c && isNum (ws) && isNum (wd) && isNum (c->windMs) && isNum (c->windDir))
    {
        const double r = kPi / 180;
        const double u = c->windMs * std::sin (c->windDir * r) - ws * std::sin (wd * r), v = c->windMs * std::cos (c->windDir * r) - ws * std::cos (wd * r);
        s.shear0to6kmMs = std::sqrt (u * u + v * v);
    }
    return s;
}

inline std::map<std::string, Series> observedSeries (const std::vector<Observation>& hist)
{
    std::map<std::string, Series> m;
    auto add = [&] (const char* k, const char* unit, double t, double v, Interp ip = Interp::Linear)
    {
        auto& s = m[k]; s.key = k; s.unit = unit; s.interp = ip;
        if (isNum (v)) s.add (t, v);
    };
    for (const auto& o : hist)
    {
        add ("temp", "°C", o.time, o.tempC); add ("dew", "°C", o.time, o.dewC); add ("rh", "%", o.time, o.rh);
        add ("pressure", "hPa", o.time, isNum (o.seaLevelHpa) ? o.seaLevelHpa : kNaN); add ("station_pressure", "hPa", o.time, o.pressureHpa);
        add ("wind", "m/s", o.time, o.windMs); add ("gust", "m/s", o.time, o.gustMs); add ("wind_dir", "°", o.time, o.windDir, Interp::Angle);
        add ("visibility", "m", o.time, o.visibilityM); add ("precip_1h", "mm", o.time, o.precip1h);
    }
    for (auto& [k, s] : m) s.normalise();
    return m;
}

inline Derived buildDerived (const Location& loc, const NwsData& nws, const OpenMeteo& om, const OpenMeteo& air, const std::map<std::string, Series>& observed,
                             bool us, double now)
{
    Derived d; d.time = now;
    d.sun = astro::sunPosition (loc.lat, loc.lon, now);
    d.sunTimes = astro::sunTimes (loc.lat, loc.lon, now);
    d.moon = astro::moonPhase (now);
    d.nextNewMoon = astro::nextMoonPhase (now, 0.0); d.nextFirstQuarter = astro::nextMoonPhase (now, 0.25);
    d.nextFullMoon = astro::nextMoonPhase (now, 0.5); d.nextLastQuarter = astro::nextMoonPhase (now, 0.75);
    const auto& o = nws.latest;
    const bool obsFresh = us && o.valid && isNum (o.tempC) && now - o.time < 2 * 3600;
    auto omNow = [&] (const char* k)
    {
        const double c = om.cur (k);
        if (isNum (c) && isNum (om.currentTime) && std::abs (now - om.currentTime) < 3600) return c;
        auto it = om.minutely15.find (k);
        if (it != om.minutely15.end()) { const double v = it->second.at (now, 1800); if (isNum (v)) return v; }
        if (auto* h = om.h (k)) return h->at (now, 3600);
        return kNaN;
    };
    if (obsFresh)
    {
        d.nowSource = "NWS observation " + o.stationId + " (" + o.stationName + ")";
        d.tempC = o.tempC; d.dewC = o.dewC; d.rh = o.rh; d.windMs = o.windMs; d.gustMs = o.gustMs; d.windDir = o.windDir;
        d.pressureHpa = o.seaLevelHpa; d.surfacePressureHpa = o.pressureHpa; d.visibilityM = o.visibilityM;
        if (! isNum (d.pressureHpa)) d.pressureHpa = omNow ("pressure_msl");
        if (! isNum (d.gustMs)) d.gustMs = omNow ("wind_gusts_10m");
    }
    else
    {
        d.nowSource = "Open-Meteo model (current)";
        d.tempC = omNow ("temperature_2m"); d.dewC = omNow ("dew_point_2m"); d.rh = omNow ("relative_humidity_2m");
        d.windMs = omNow ("wind_speed_10m"); d.gustMs = omNow ("wind_gusts_10m"); d.windDir = omNow ("wind_direction_10m");
        d.pressureHpa = omNow ("pressure_msl"); d.surfacePressureHpa = omNow ("surface_pressure"); d.visibilityM = omNow ("visibility");
    }
    if (! isNum (d.dewC)) d.dewC = meteo::dewPoint (d.tempC, d.rh);
    if (! isNum (d.rh)) d.rh = meteo::relativeHumidity (d.tempC, d.dewC);
    // pressure tendency: measured (station history) when it spans 3 h, else the model
    auto pt = observed.find ("pressure");
    if (pt == observed.end() || pt->second.empty()) pt = observed.find ("station_pressure");
    if (pt != observed.end() && pt->second.size() > 2 && pt->second.lastTime() - pt->second.firstTime() >= 3 * 3600 - 600)
    {
        d.pressureTendency3h = pt->second.changeOver (pt->second.lastTime(), 3 * 3600);
        d.pressureTendencySource = "observed";
    }
    if (! isNum (d.pressureTendency3h)) if (auto* h = om.h ("pressure_msl")) { d.pressureTendency3h = h->changeOver (now, 3 * 3600); d.pressureTendencySource = "model"; }
    d.pressureTendencyText = meteo::pressureTendencyName (d.pressureTendency3h);
    d.dewDepression = (isNum (d.tempC) && isNum (d.dewC)) ? d.tempC - d.dewC : kNaN;
    d.wetBulbC = meteo::wetBulb (d.tempC, d.rh);
    d.heatIndexC = obsFresh && isNum (o.heatIndexC) ? o.heatIndexC : meteo::heatIndex (d.tempC, d.rh);
    d.windChillC = obsFresh && isNum (o.windChillC) ? o.windChillC : meteo::windChill (d.tempC, d.windMs);
    d.feelsLikeC = meteo::feelsLike (d.tempC, d.rh, d.windMs);
    d.beaufort = meteo::beaufort (d.windMs); d.beaufortName = meteo::beaufortName (d.beaufort); d.compass = meteo::compass16 (d.windDir);
    d.cloudBaseM = meteo::cloudBase (d.tempC, d.dewC);
    const double sp = isNum (d.surfacePressureHpa) ? d.surfacePressureHpa : d.pressureHpa;
    d.mixingRatio = meteo::mixingRatio (d.dewC, sp); d.absoluteHumidity = meteo::absoluteHumidity (d.tempC, d.rh); d.vpdKpa = meteo::vpd (d.tempC, d.rh);
    d.thetaK = isNum (sp) ? meteo::potentialTemperatureK (d.tempC, sp) : kNaN; d.thetaEK = isNum (sp) ? meteo::thetaEK (d.tempC, d.dewC, sp) : kNaN;
    d.airDensity = meteo::airDensity (d.tempC, d.rh, sp); d.densityAltitudeM = meteo::densityAltitude (d.tempC, sp);
    d.cape = omNow ("cape"); d.liftedIndex = omNow ("lifted_index"); d.cin = omNow ("convective_inhibition");
    d.freezingLevelM = omNow ("freezing_level_height"); d.boundaryLayerM = omNow ("boundary_layer_height");
    d.stability = meteo::stabilityFromCape (d.cape, d.liftedIndex);
    { const double c = omNow ("weather_code"); d.weatherCode = isNum (c) ? (int) c : -1; d.weatherText = meteo::wmoWeatherCode (d.weatherCode); }
    if (obsFresh && ! o.text.empty()) d.weatherText = o.text;
    d.aqi = air.cur ("us_aqi"); if (! isNum (d.aqi)) if (auto* h = air.h ("us_aqi")) d.aqi = h->at (now);
    d.aqiCategory = meteo::usAqiCategory (d.aqi);
    d.uv = omNow ("uv_index"); d.uvCategory = meteo::uvCategory (d.uv);
    d.sounding = buildSounding (om, now);
    return d;
}

//==============================================================================
/** presets: the time control as a juce::var */
inline juce::var timeControlToVar (const TimeControl& c)
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("mode", (int) c.mode); o->setProperty ("offsetHours", c.offsetHours); o->setProperty ("lapseHours", c.lapseHours);
    o->setProperty ("lapseSeconds", c.lapseSeconds); o->setProperty ("lapsePingPong", c.lapsePingPong);
    return juce::var (o);
}
inline TimeControl timeControlFromVar (const juce::var& v)
{
    TimeControl c;
    const double m = net::num (net::at (v, "mode"));
    c.mode = (isNum (m) && m >= 0 && m <= 2) ? (TimeControl::Mode) (int) m : TimeControl::Mode::Live;
    auto get = [&] (const char* k, double def, double lo, double hi) { const double x = net::num (net::at (v, k)); return isNum (x) ? std::clamp (x, lo, hi) : def; };
    c.offsetHours = get ("offsetHours", 0, -24, 168); c.lapseHours = get ("lapseHours", 48, 1, 168); c.lapseSeconds = get ("lapseSeconds", 60, 1, 86400);
    c.lapsePingPong = net::at (v, "lapsePingPong").isBool() && (bool) net::at (v, "lapsePingPong");
    return c;
}

//==============================================================================
/** one labelled value for a "technical detail" table */
struct DetailRow { std::string section, label, value, source; };

inline std::string fmt (double v, const char* unit, int dec = 1)
{
    if (! isNum (v)) return "—";
    char b[64]; std::snprintf (b, sizeof (b), "%.*f%s%s", dec, v, *unit ? " " : "", unit);
    return b;
}

/** every value worth showing, flattened into rows (the UI can render this as-is, or pick from the structs) */
inline std::vector<DetailRow> detailRows (const Snapshot& s)
{
    std::vector<DetailRow> r;
    const auto& d = s.derived;
    const int off = s.om.valid ? s.om.utcOffset : 0;
    auto T = [&] (double t) { return formatIso (t, off, false); };
    auto add = [&] (const char* sec, const std::string& label, const std::string& value, const char* src) { r.push_back ({ sec, label, value, src }); };
    add ("location", "place", s.location.displayName(), "");
    add ("location", "coordinates", s.location.coordinates(), "");
    if (s.om.valid) add ("location", "time zone", s.om.timezone + " (" + s.om.timezoneAbbrev + ", UTC" + fmt (s.om.utcOffset / 3600.0, "h", 1) + ")", kOpenMeteoAttribution);
    if (s.nws.point.valid)
    {
        const auto& p = s.nws.point;
        add ("location", "NWS forecast office", p.office + "  grid " + p.gridId + " " + std::to_string (p.gridX) + "," + std::to_string (p.gridY), kNwsAttribution);
        add ("location", "zones", "forecast " + p.forecastZone + ", county " + p.county + ", fire " + p.fireWeatherZone + ", radar " + p.radarStation, kNwsAttribution);
        if (! p.nwrTransmitter.empty()) add ("location", "NOAA Weather Radio", p.nwrTransmitter + " (SAME " + p.nwrSameCode + ")", kNwsAttribution);
    }
    add ("now", "source", d.nowSource, "");
    add ("now", "conditions", d.weatherText, "");
    add ("now", "temperature", fmt (d.tempC, "°C") + " / " + fmt (meteo::cToF (d.tempC), "°F"), "");
    add ("now", "dew point", fmt (d.dewC, "°C") + "  (depression " + fmt (d.dewDepression, "°C") + ")", "");
    add ("now", "relative humidity", fmt (d.rh, "%", 0), "");
    add ("now", "wet-bulb temperature", fmt (d.wetBulbC, "°C"), "derived (Stull 2011)");
    add ("now", "feels like", fmt (d.feelsLikeC, "°C") + "  heat index " + fmt (d.heatIndexC, "°C") + ", wind chill " + fmt (d.windChillC, "°C"), "derived (NWS)");
    add ("now", "wind", fmt (d.windMs, "m/s") + " (" + fmt (meteo::msToKn (d.windMs), "kn", 0) + ") from " + fmt (d.windDir, "°", 0) + " " + d.compass
                       + ", gusts " + fmt (d.gustMs, "m/s") + ", Beaufort " + std::to_string (d.beaufort) + " " + d.beaufortName, "");
    add ("now", "pressure (sea level)", fmt (d.pressureHpa, "hPa") + " / " + fmt (d.pressureHpa * 0.0295300, "inHg", 2), "");
    add ("now", "pressure (station)", fmt (d.surfacePressureHpa, "hPa"), "");
    add ("now", "pressure tendency (3 h)", fmt (d.pressureTendency3h, "hPa") + " " + d.pressureTendencyText + " (" + d.pressureTendencySource + ")", "");
    add ("now", "visibility", fmt (d.visibilityM / 1000.0, "km") + " / " + fmt (d.visibilityM / 1609.344, "mi"), "");
    add ("now", "cloud base (estimate)", fmt (d.cloudBaseM, "m", 0) + " AGL", "derived (spread x 125 m)");
    add ("thermodynamics", "mixing ratio", fmt (d.mixingRatio, "g/kg", 2), "derived");
    add ("thermodynamics", "absolute humidity", fmt (d.absoluteHumidity, "g/m³", 2), "derived");
    add ("thermodynamics", "vapour pressure deficit", fmt (d.vpdKpa, "kPa", 2), "derived");
    add ("thermodynamics", "potential temperature θ", fmt (d.thetaK, "K"), "derived");
    add ("thermodynamics", "equivalent potential temperature θe", fmt (d.thetaEK, "K"), "derived (Bolton 1980)");
    add ("thermodynamics", "air density", fmt (d.airDensity, "kg/m³", 4), "derived");
    add ("thermodynamics", "density altitude", fmt (d.densityAltitudeM, "m", 0), "derived");
    add ("stability", "CAPE / CIN / lifted index", fmt (d.cape, "J/kg", 0) + " / " + fmt (d.cin, "J/kg", 0) + " / " + fmt (d.liftedIndex, "K"), kOpenMeteoAttribution);
    add ("stability", "summary", d.stability, "derived");
    add ("stability", "K-index / Total Totals", fmt (d.sounding.kIndex, "", 1) + " / " + fmt (d.sounding.totalTotals, "", 1), "derived");
    add ("stability", "lapse rate 850-500 / 700-500 hPa", fmt (d.sounding.lapse850to500, "°C/km", 2) + " / " + fmt (d.sounding.lapse700to500, "°C/km", 2), "derived");
    add ("stability", "bulk shear 10 m-500 hPa", fmt (d.sounding.shear0to6kmMs, "m/s"), "derived");
    add ("stability", "freezing level / boundary layer", fmt (d.freezingLevelM, "m", 0) + " / " + fmt (d.boundaryLayerM, "m", 0), kOpenMeteoAttribution);
    for (const auto& L : d.sounding.levels)
        add ("sounding", std::to_string (L.hPa) + " hPa", fmt (L.heightM, "m", 0) + "  " + fmt (L.tC, "°C") + "  Td " + fmt (L.tdC, "°C") + "  RH " + fmt (L.rh, "%", 0)
                                                            + "  " + fmt (L.windMs, "m/s") + " from " + fmt (L.windDir, "°", 0), kOpenMeteoAttribution);
    add ("sun", "position", "elevation " + fmt (d.sun.elevation, "°", 2) + ", azimuth " + fmt (d.sun.azimuth, "°", 2) + ", declination " + fmt (d.sun.declination, "°", 3), "computed");
    add ("sun", "equation of time / distance", fmt (d.sun.equationOfTime, "min", 2) + " / " + fmt (d.sun.distanceAU, "AU", 5), "computed");
    add ("sun", "sunrise / noon / sunset", T (d.sunTimes.sunrise) + " / " + T (d.sunTimes.solarNoon) + " / " + T (d.sunTimes.sunset), "computed");
    add ("sun", "civil / nautical / astronomical dawn", T (d.sunTimes.civilDawn) + " / " + T (d.sunTimes.nauticalDawn) + " / " + T (d.sunTimes.astroDawn), "computed");
    add ("sun", "day length", fmt (d.sunTimes.dayLength / 3600.0, "h", 3), "computed");
    add ("sun", "UV index", fmt (d.uv, "", 1) + " " + d.uvCategory, kOpenMeteoAttribution);
    add ("moon", "phase", std::string (d.moon.name) + ", " + fmt (d.moon.illumination * 100, "% lit", 1) + ", age " + fmt (d.moon.ageDays, "d", 2), "computed");
    add ("moon", "next new / first quarter / full / last quarter", T (d.nextNewMoon) + " / " + T (d.nextFirstQuarter) + " / " + T (d.nextFullMoon) + " / " + T (d.nextLastQuarter), "computed");
    add ("air quality", "US AQI", fmt (d.aqi, "", 0) + " " + d.aqiCategory, kOpenMeteoAirAttribution);
    for (const char* k : { "pm2_5", "pm10", "ozone", "nitrogen_dioxide", "sulphur_dioxide", "carbon_monoxide", "dust", "aerosol_optical_depth", "european_aqi" })
        if (isNum (s.air.cur (k))) { auto u = s.air.currentUnits.find (k); add ("air quality", k, fmt (s.air.cur (k), u == s.air.currentUnits.end() ? "" : u->second.c_str()), kOpenMeteoAirAttribution); }
    if (s.marineApplicable && s.marine.valid)
        for (const char* k : { "wave_height", "wave_direction", "wave_period", "sea_surface_temperature" })
            if (isNum (s.marine.cur (k))) { auto u = s.marine.currentUnits.find (k); add ("marine", k, fmt (s.marine.cur (k), u == s.marine.currentUnits.end() ? "" : u->second.c_str()), kOpenMeteoMarineAttribution); }
    const auto& o = s.nws.latest;
    if (o.valid)
    {
        add ("observation", "station", o.stationId + " " + o.stationName + " at " + T (o.time), kNwsAttribution);
        if (! o.rawMessage.empty()) add ("observation", "METAR", o.rawMessage, kNwsAttribution);
        std::string clouds; for (auto& c : o.clouds) clouds += c.amount + (isNum (c.baseM) ? " " + fmt (c.baseM, "m", 0) : "") + "  ";
        add ("observation", "cloud layers", clouds.empty() ? "—" : clouds, kNwsAttribution);
        std::string pw; for (auto& w : o.present) pw += (w.raw.empty() ? w.intensity + " " + w.weather : w.raw) + "  ";
        if (! pw.empty()) add ("observation", "present weather", pw, kNwsAttribution);
        add ("observation", "24 h max / min", fmt (o.max24C, "°C") + " / " + fmt (o.min24C, "°C"), kNwsAttribution);
        add ("observation", "precipitation 1 / 3 / 6 h", fmt (o.precip1h, "mm") + " / " + fmt (o.precip3h, "mm") + " / " + fmt (o.precip6h, "mm"), kNwsAttribution);
        std::string qc; for (auto& [k, v] : o.qc) qc += k + "=" + v + " ";
        add ("observation", "quality control", qc, kNwsAttribution);
    }
    for (const auto& a : s.nws.alerts)
    {
        add ("alerts", a.event, a.severity + " / " + a.urgency + " / " + a.certainty + " — " + a.headline, kNwsAttribution);
        for (auto& v : a.vtec) if (v.valid) add ("alerts", "  VTEC " + v.raw, v.phenomenaName + " " + v.significanceName + " (" + v.actionName + ") #" + std::to_string (v.etn) + " " + v.office, kNwsAttribution);
    }
    for (const auto& st : s.status)
        add ("sources", st.name, st.state + (st.error.empty() ? "" : " — " + st.error) + (isNum (st.lastSuccess) ? ", updated " + formatAge (d.time - st.lastSuccess) + " ago" : ""), st.attribution.c_str());
    return r;
}

//==============================================================================
class WeatherService
{
public:
    /** cacheFolder: where responses are kept between sessions. startThreads = false is for tests (call pump()). */
    explicit WeatherService (juce::File cacheFolder, bool startThreads = true) : cache (std::move (cacheFolder))
    {
        loc = defaultLocation();
        status = makeStatusTable();
        if (startThreads)
        {
            fetchThread = ns::BgThread ([this] { fetchLoop(); });
            modThread = ns::BgThread ([this] { modLoop(); });
        }
    }
    ~WeatherService() { stop(); }
    WeatherService (const WeatherService&) = delete;
    WeatherService& operator= (const WeatherService&) = delete;

    /** stop both threads (cancels a request in flight); safe to call twice */
    void stop()
    {
        {
            const std::lock_guard<std::mutex> l (wakeLock);
            quit = true;
        }
        cancel.cancel();
        wake.notify_all();
        if (fetchThread.joinable()) fetchThread.join();
        if (modThread.joinable()) modThread.join();
    }

    /** the platform's default place for the cache */
    static juce::File defaultCacheFolder()
    {
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Neurosonde").getChildFile ("weather");
    }

    void setLocation (const Location& l)
    {
        if (! l.valid()) return;
        {
            const std::lock_guard<std::mutex> lk (wakeLock);
            pendingLoc = l; locGen++;
        }
        cancel.cancel();
        wake.notify_all();
    }
    Location getLocation() const { const std::lock_guard<std::mutex> lk (wakeLock); return locGen != appliedGen ? pendingLoc : loc; }

    /** network on/off (off: cached data only) */
    void setNetworkEnabled (bool on) { network.store (on); wake.notify_all(); }
    bool isNetworkEnabled() const noexcept { return network.load(); }
    /** fetch everything that is not fresh now (still polite: due endpoints only, spaced) */
    void refreshNow() { forceAll.store (true); wake.notify_all(); }

    /** the current data (UI thread; never the audio thread) */
    std::shared_ptr<const Snapshot> snapshot() const
    {
        const std::lock_guard<std::mutex> l (snapLock);
        return snap;
    }
    uint64_t snapshotVersion() const noexcept { return snapVersion.load(); }

    void setTimeControl (const TimeControl& c) { const std::lock_guard<std::mutex> l (tcLock); tc = c; }
    TimeControl getTimeControl() const { const std::lock_guard<std::mutex> l (tcLock); return tc; }
    /** host-synced time-lapse position 0..1, or < 0 to free-run (any thread, realtime safe) */
    void setLapsePosition (double p) noexcept { lapsePos.store (p, std::memory_order_relaxed); }
    /** how often the mod thread evaluates (1..60 Hz) */
    void setModRate (double hz) noexcept { modHz.store (std::clamp (hz, 1.0, 60.0)); }

    /** the realtime-safe source values */
    const ModBank& mods() const noexcept { return bank; }
    /** evaluate at any time (UI preview / plots) */
    ModFrame modsAt (double t) const
    {
        auto s = snapshot();
        return s ? evaluateMods (s->mod, t) : ModFrame {};
    }
    /** the time the mod thread is following right now */
    double modTime() const noexcept { return bank.time(); }

    /** tests: run one step of the fetch loop on the calling thread (load caches / fetch what is due) */
    void pump() { step(); }
    /** tests: evaluate + publish the mods once on the calling thread */
    void pumpMods() { publishMods(); }

private:
    enum Ep : int { NwsPoints = 0, NwsStations, NwsObsLatest, NwsObsHistory, NwsAlerts, NwsForecast, NwsHourly, NwsGrid, NwsAfd, NwsNwr,
                    OmCurrent, OmForecast, OmAir, OmMarine, EpCount };
    struct EpInfo { const char* key; const char* name; const char* attribution; bool nws; double interval; const char* ext; };
    static const EpInfo& info (int e)
    {
        static const EpInfo t[EpCount] = {
            { "nws_points",      "NWS point metadata",          kNwsAttribution, true, 86400, "json" },
            { "nws_stations",    "NWS observation stations",    kNwsAttribution, true, 86400, "json" },
            { "nws_obs_latest",  "NWS latest observation",      kNwsAttribution, true, 600, "json" },
            { "nws_obs_history", "NWS observation history",     kNwsAttribution, true, 1800, "json" },
            { "nws_alerts",      "NWS active alerts",           kNwsAttribution, true, 120, "json" },
            { "nws_forecast",    "NWS forecast (12 h periods)", kNwsAttribution, true, 3600, "json" },
            { "nws_hourly",      "NWS hourly forecast",         kNwsAttribution, true, 3600, "json" },
            { "nws_grid",        "NWS raw forecast grid",       kNwsAttribution, true, 3600, "json" },
            { "nws_afd",         "NWS Area Forecast Discussion", kNwsAttribution, true, 3600, "json" },
            { "nws_nwr",         "NOAA Weather Radio broadcast text", kNwsAttribution, true, 1800, "xml" },
            { "om_current",      "Open-Meteo current + 15-minutely", kOpenMeteoAttribution, false, 900, "json" },
            { "om_forecast",     "Open-Meteo hourly + daily",   kOpenMeteoAttribution, false, 3600, "json" },
            { "om_air",          "Open-Meteo air quality",      kOpenMeteoAirAttribution, false, 3600, "json" },
            { "om_marine",       "Open-Meteo marine",           kOpenMeteoMarineAttribution, false, 3600, "json" },
        };
        return t[e];
    }
    static std::vector<SourceStatus> makeStatusTable()
    {
        std::vector<SourceStatus> s;
        for (int e = 0; e < EpCount; ++e) { SourceStatus x; x.key = info (e).key; x.name = info (e).name; x.attribution = info (e).attribution; s.push_back (x); }
        return s;
    }

    // ---- fetch thread state (only the fetch thread touches these, except under the noted locks) ----
    juce::File cache;
    Location loc;
    std::vector<SourceStatus> status;
    std::array<int, EpCount> failures {};
    NwsData nws;
    OpenMeteo omNow, omFc, air, marine;
    bool marineApplicable = true;
    std::vector<juce::var> historyFeatures;   // raw observation features, merged by timestamp
    std::string afdUrl;
    int stationIndex = 0;
    bool loaded = false;
    double lastRequest = 0;

    mutable std::mutex wakeLock;
    std::condition_variable wake;
    bool quit = false;
    Location pendingLoc;
    uint64_t locGen = 0, appliedGen = 0;
    std::atomic<bool> network { true }, forceAll { false };
    net::Cancel cancel;

    mutable std::mutex snapLock;
    std::shared_ptr<const Snapshot> snap;
    std::atomic<uint64_t> snapVersion { 0 };

    mutable std::mutex tcLock;
    TimeControl tc;
    std::atomic<double> lapsePos { -1.0 }, modHz { 10.0 };
    ModBank bank;

    ns::BgThread fetchThread, modThread;

    // ------------------------------------------------------------------------
    juce::File fileFor (int e) const { return cache.getChildFile (loc.key()).getChildFile (juce::String (info (e).key) + "." + info (e).ext); }
    bool applicable (int e) const
    {
        if (info (e).nws && ! loc.isUS()) return false;
        if (e == OmMarine && ! marineApplicable) return true;    // still checked, but rarely (see interval)
        if (e != NwsPoints && info (e).nws && ! nws.point.valid) return false;
        if ((e == NwsObsLatest || e == NwsObsHistory) && nws.stations.empty()) return false;
        if (e == NwsNwr && nws.point.nwrAreaBroadcastUrl.empty()) return false;
        return true;
    }
    double intervalFor (int e) const
    {
        if (e == OmMarine && ! marineApplicable) return 86400;
        return info (e).interval;
    }

    juce::String urlFor (int e) const
    {
        const auto ll = juce::String (loc.lat, 4) + "," + juce::String (loc.lon, 4);
        switch (e)
        {
            case NwsPoints: return "https://api.weather.gov/points/" + ll;
            case NwsStations: return nws.point.stationsUrl;
            case NwsObsLatest: return nws.stations.empty() ? juce::String() : "https://api.weather.gov/stations/" + juce::String (nws.stations[(size_t) std::min<int> (stationIndex, (int) nws.stations.size() - 1)].id) + "/observations/latest";
            case NwsObsHistory:
            {
                if (nws.stations.empty()) return {};
                const double newest = nws.history.empty() ? nowUnix() - 24 * 3600 : nws.history.back().time + 1;
                return "https://api.weather.gov/stations/" + juce::String (nws.stations[0].id) + "/observations?start=" + juce::URL::addEscapeChars (formatIso (newest), true);
            }
            case NwsAlerts: return "https://api.weather.gov/alerts/active?point=" + ll;
            case NwsForecast: return nws.point.forecastUrl;
            case NwsHourly: return nws.point.hourlyUrl;
            case NwsGrid: return nws.point.gridUrl;
            case NwsAfd: return "https://api.weather.gov/products/types/AFD/locations/" + juce::String (nws.point.office);
            case NwsNwr: return nws.point.nwrAreaBroadcastUrl;
            case OmCurrent: return omCurrentUrl (loc);
            case OmForecast: return omForecastUrl (loc);
            case OmAir: return omAirUrl (loc);
            case OmMarine: return omMarineUrl (loc);
            default: return {};
        }
    }

    /** apply a response body to the working data; false if it did not parse */
    bool apply (int e, const std::string& body, std::string& err, bool fromCache)
    {
        switch (e)
        {
            case NwsPoints: { auto p = parseNwsPoint (body); if (! p.valid) { err = "point metadata did not parse"; return false; } nws.point = p; return true; }
            case NwsStations: { auto s = parseNwsStations (body, loc.lat, loc.lon); if (s.empty()) { err = "no stations"; return false; } nws.stations = s; return true; }
            case NwsObsLatest:
            {
                auto o = parseNwsObservation (body);
                if (! o.valid) { err = "observation has no values"; if (! fromCache) stationIndex = (stationIndex + 1) % 3; return false; }
                if (! fromCache && nowUnix() - o.time > 3 * 3600) { err = "observation is stale"; stationIndex = (stationIndex + 1) % 3; }
                for (auto& st : nws.stations) if (st.id == o.stationId) { o.lat = isNum (o.lat) ? o.lat : st.lat; o.lon = isNum (o.lon) ? o.lon : st.lon; if (o.stationName.empty()) o.stationName = st.name; }
                nws.latest = o; return err.empty();
            }
            case NwsObsHistory:
            {
                const auto v = net::parseJson (body);
                const auto& f = net::at (v, "features");
                if (! f.isArray()) { err = "observation history did not parse"; return false; }
                std::map<double, juce::var> byTime;
                for (auto& x : historyFeatures) { const double t = net::time (net::at (net::at (x, "properties"), "timestamp")); if (isNum (t)) byTime[t] = x; }
                for (int i = 0; i < f.size(); ++i) { const double t = net::time (net::at (net::at (f[i], "properties"), "timestamp")); if (isNum (t)) byTime[t] = f[i]; }
                const double cut = (byTime.empty() ? nowUnix() : byTime.rbegin()->first) - 26 * 3600;
                historyFeatures.clear();
                for (auto& [t, x] : byTime) if (t >= cut) historyFeatures.push_back (x);
                nws.history.clear();
                for (auto& x : historyFeatures) { auto o = parseNwsObservationProperties (net::at (x, "properties")); if (isNum (o.time)) nws.history.push_back (o); }
                return true;
            }
            case NwsAlerts: { const auto v = net::parseJson (body); if (! net::at (v, "features").isArray()) { err = "alerts did not parse"; return false; }
                              nws.alerts = parseNwsAlerts (body, &nws.alertsUpdated, &nws.alertsTitle); return true; }
            case NwsForecast: { auto f = parseNwsForecast (body); if (! f.valid) { err = "forecast did not parse"; return false; } nws.forecast = f; return true; }
            case NwsHourly: { auto f = parseNwsForecast (body); if (! f.valid) { err = "hourly forecast did not parse"; return false; } nws.hourly = f; return true; }
            case NwsGrid: { auto g = parseNwsGrid (body); if (! g.valid) { err = "grid did not parse"; return false; } nws.grid = std::move (g); return true; }
            case NwsAfd: { auto p = parseNwsProduct (body); if (! p.valid) { err = "AFD did not parse"; return false; } nws.afd = p; return true; }
            case NwsNwr: { auto b = parseNwrSsml (body); if (! b.valid) { err = "broadcast text did not parse"; return false; } nws.nwr = b; return true; }
            case OmCurrent: { auto o = parseOpenMeteo (body); if (! o.valid) { err = o.error; return false; } omNow = std::move (o); return true; }
            case OmForecast: { auto o = parseOpenMeteo (body); if (! o.valid) { err = o.error; return false; } omFc = std::move (o); return true; }
            case OmAir: { auto o = parseOpenMeteo (body); if (! o.valid) { err = o.error; return false; } air = std::move (o); return true; }
            case OmMarine:
            {
                auto o = parseOpenMeteo (body);
                if (! o.valid) { err = o.error; marineApplicable = false; return false; }
                marineApplicable = marineHasData (o);
                if (! marineApplicable) err = "no marine data here (inland)";
                marine = std::move (o); return true;
            }
            default: return false;
        }
    }

    std::string bodyToCache (int e, const std::string& body) const
    {
        if (e == NwsObsHistory)
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("type", "FeatureCollection");
            juce::Array<juce::var> arr; for (auto& f : historyFeatures) arr.add (f);
            o->setProperty ("features", arr);
            return juce::JSON::toString (juce::var (o), true).toStdString();
        }
        return body;
    }

    void loadCaches()
    {
        for (int e = 0; e < EpCount; ++e)
        {
            std::string body; double mtime = 0;
            if (! net::readFile (fileFor (e), body, &mtime)) continue;
            if (e == NwsAfd) { /* the product itself is cached */ }
            std::string err;
            if (apply (e, body, err, true))
            {
                auto& s = status[(size_t) e];
                s.state = "cached"; s.fromCache = true; s.lastSuccess = mtime; s.bytes = body.size(); s.error.clear();
                s.nextDue = mtime + intervalFor (e);
            }
        }
    }

    void resetForLocation (const Location& l)
    {
        {
            const std::lock_guard<std::mutex> lk (wakeLock);   // getLocation() reads it from other threads
            loc = l;
        }
        nws = NwsData(); omNow = OpenMeteo(); omFc = OpenMeteo(); air = OpenMeteo(); marine = OpenMeteo();
        marineApplicable = true; historyFeatures.clear(); stationIndex = 0;
        status = makeStatusTable(); failures.fill (0);
        loadCaches();
        loaded = true;
        rebuild();
    }

    void fetch (int e)
    {
        auto& s = status[(size_t) e];
        const auto url = urlFor (e);
        if (url.isEmpty()) return;
        // polite spacing between requests
        const double since = nowUnix() - lastRequest;
        if (since < 0.5) { std::unique_lock<std::mutex> l (wakeLock); wake.wait_for (l, std::chrono::milliseconds ((int) ((0.5 - since) * 1000)), [this] { return quit; }); if (quit) return; }
        lastRequest = nowUnix();
        s.lastAttempt = nowUnix(); s.url = url.toStdString();
        const char* accept = info (e).nws ? (e == NwsNwr ? "application/ssml+xml" : "application/geo+json") : "application/json";
        auto r = net::get (url, accept, &cancel, 10000, 45);
        if (r.ok() && e == NwsAfd)
        {   // list -> latest product
            const auto latest = parseProductListLatest (r.body);
            if (latest.empty()) { r.error = "no AFD products listed"; }
            else if (latest != afdUrl || ! nws.afd.valid)
            {
                auto r2 = net::get (juce::String (latest), "application/ld+json", &cancel, 10000, 45);
                if (r2.ok()) afdUrl = latest;
                r2.millis += r.millis; r = r2;
            }
            else { s.lastSuccess = nowUnix(); s.nextDue = s.lastSuccess + intervalFor (e); s.state = "ok (unchanged)"; failures[(size_t) e] = 0; return; }
        }
        if (cancel.cancelled()) return;
        s.http = r.status; s.millis = r.millis; s.bytes = r.body.size();
        std::string err = r.error;
        if (err.empty() && ! apply (e, r.body, err, false) && err.empty()) err = "did not parse";
        const bool parsedOk = err.empty() || (e == OmMarine && ! marineApplicable) || (e == NwsObsLatest && err == "observation is stale");
        if (r.ok() && parsedOk)
        {
            failures[(size_t) e] = 0;
            s.state = err.empty() ? "ok" : "ok — " + err; s.error.clear(); s.fromCache = false;
            s.lastSuccess = nowUnix(); s.nextDue = s.lastSuccess + intervalFor (e);
            if (e == NwsObsLatest && ! err.empty()) s.nextDue = nowUnix() + 60;   // try the next station soon
            net::writeFile (fileFor (e), bodyToCache (e, r.body));
            if (e == NwsPoints && nws.point.valid)
            {   // the point decides everything downstream: make them due now
                for (int k = NwsStations; k <= NwsNwr; ++k) if (! isNum (status[(size_t) k].lastSuccess) || status[(size_t) k].fromCache) status[(size_t) k].nextDue = 0;
            }
            if (e == NwsStations) { status[NwsObsLatest].nextDue = 0; status[NwsObsHistory].nextDue = 0; }
            rebuild();
        }
        else
        {
            const int f = ++failures[(size_t) e];
            s.state = "error"; s.error = err;
            s.nextDue = nowUnix() + std::min (1800.0, 60.0 * std::pow (2.0, std::min (f - 1, 5)));
            rebuild();
        }
    }

    /** one pass: apply a location change, then fetch the most overdue endpoint (if any) */
    double step()
    {
        bool changed = false; Location newLoc;
        {
            const std::lock_guard<std::mutex> l (wakeLock);
            if (locGen != appliedGen) { appliedGen = locGen; newLoc = pendingLoc; changed = true; }
        }
        if (changed || ! loaded) { cancel.reset(); resetForLocation (changed ? newLoc : loc); }
        if (! network.load()) return 5.0;
        const double now = nowUnix();
        if (forceAll.exchange (false))
            for (int e = 0; e < EpCount; ++e)
                if (! isNum (status[(size_t) e].lastSuccess) || now - status[(size_t) e].lastSuccess > 60) status[(size_t) e].nextDue = std::min (status[(size_t) e].nextDue, now);
        int best = -1; double bestDue = 1e300;
        for (int e = 0; e < EpCount; ++e)
        {
            auto& s = status[(size_t) e];
            s.applicable = applicable (e);
            if (! s.applicable) { if (! loc.isUS() && info (e).nws) s.state = "not applicable (outside the US)"; continue; }
            const double due = isNum (s.nextDue) ? s.nextDue : 0;
            if (due < bestDue) { bestDue = due; best = e; }
        }
        if (best < 0) return 30.0;
        if (bestDue > now) return std::min (30.0, bestDue - now);
        fetch (best);
        return 0.0;
    }

    void fetchLoop()
    {
        juce::Thread::setCurrentThreadName ("neurosonde weather fetch");
        for (;;)
        {
            {
                const std::lock_guard<std::mutex> l (wakeLock);
                if (quit) return;
            }
            const double wait = step();
            std::unique_lock<std::mutex> l (wakeLock);
            if (quit) return;
            if (wait > 0)
                wake.wait_for (l, std::chrono::milliseconds ((int) (wait * 1000) + 1), [this] { return quit || locGen != appliedGen || forceAll.load(); });
        }
    }

    void rebuild()
    {
        auto s = std::make_shared<Snapshot>();
        s->location = loc; s->us = loc.isUS(); s->marineApplicable = marineApplicable;
        s->built = nowUnix();
        s->nws = nws;
        // Open-Meteo: hourly/daily from the forecast request, current/15-minutely from the current one
        s->om = omFc;
        if (omNow.valid)
        {
            if (! s->om.valid) s->om = omNow;
            s->om.current = omNow.current; s->om.currentUnits = omNow.currentUnits; s->om.currentTime = omNow.currentTime; s->om.currentInterval = omNow.currentInterval;
            s->om.minutely15 = omNow.minutely15; s->om.m15Units = omNow.m15Units;
            s->om.valid = true;
        }
        s->air = air; s->marine = marine;
        s->observed = observedSeries (nws.history);
        s->derived = buildDerived (loc, nws, s->om, air, s->observed, s->us, s->built);
        s->mod = buildModData (loc, nws, s->om, air, marineApplicable ? marine : OpenMeteo(), s->us);
        s->status = status;
        s->attributions.push_back (kOpenMeteoAttribution);
        if (s->us) s->attributions.push_back (kNwsAttribution);
        if (air.valid) s->attributions.push_back (kOpenMeteoAirAttribution);
        if (marineApplicable && marine.valid) s->attributions.push_back (kOpenMeteoMarineAttribution);
        s->attributions.push_back (kGeocodingAttribution);
        s->version = snapVersion.load() + 1;
        {
            const std::lock_guard<std::mutex> l (snapLock);
            snap = std::move (s);
        }
        snapVersion.fetch_add (1);
    }

    void publishMods()
    {
        auto s = snapshot();
        if (! s) return;
        TimeControl c; { const std::lock_guard<std::mutex> l (tcLock); c = tc; }
        const double t = resolveTime (c, (double) juce::Time::currentTimeMillis() / 1000.0, lapsePos.load (std::memory_order_relaxed));
        bank.publish (evaluateMods (s->mod, t));
    }

    void modLoop()
    {
        juce::Thread::setCurrentThreadName ("neurosonde weather mods");
        for (;;)
        {
            publishMods();
            std::unique_lock<std::mutex> l (wakeLock);
            if (quit) return;
            wake.wait_for (l, std::chrono::milliseconds ((int) (1000.0 / modHz.load())), [this] { return quit; });
            if (quit) return;
        }
    }
};
} // namespace ns::weather
