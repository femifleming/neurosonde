// Neurosonde weather — modulation sources (JUCE-free).
// A fixed, ordered list of named sources (the index is the source id; keys are stable strings for presets).
// The evaluator reads hourly / 15-minutely series (ModData, filled by WeatherService from Open-Meteo and the NWS)
// at any time — now, now + an offset, or a time-lapse position through the next 48..168 h — with smooth monotone
// interpolation between samples, and returns every source as a raw value and as 0..1.
// Realtime: the background thread publishes frames into a ModBank (an array of std::atomic<float>); the audio
// thread reads it with relaxed loads (ModBank::get) and may smooth it per block with a ModSmoother.
#pragma once
#include "Astro.h"
#include "Meteo.h"
#include "Series.h"
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace ns::weather
{
/** the input series the evaluator reads (SI-ish units as noted) */
enum class Var : int
{
    Temp = 0,        // °C at 2 m
    Apparent,        // °C
    Dew,             // °C
    Humidity,        // %
    PressureMsl,     // hPa
    Wind,            // m/s at 10 m
    Gust,            // m/s
    WindDir,         // degrees (from), Interp::Angle
    Wind850,         // m/s at 850 hPa
    Cloud, CloudLow, CloudMid, CloudHigh,   // %
    Visibility,      // m
    PrecipProb,      // %
    Precip,          // mm/h
    Snowfall,        // cm/h
    Cape,            // J/kg
    LiftedIndex,     // K
    Cin,             // J/kg (positive magnitude)
    FreezingLevel,   // m
    BoundaryLayer,   // m
    Uv,              // index
    Solar,           // W/m² shortwave
    Sunshine,        // s per hour
    Aqi,             // US AQI
    Pm25,            // µg/m³
    WaveHeight,      // m
    Thunder,         // % probability of thunder (NWS) — derived from CAPE/LI/weather code when absent
    WeatherCode,     // WMO code, Interp::Step
    Count
};

inline const char* varKey (Var v) noexcept
{
    static constexpr const char* k[(int) Var::Count] = { "temp", "apparent", "dew", "humidity", "pressure_msl", "wind", "gust", "wind_dir", "wind_850",
        "cloud", "cloud_low", "cloud_mid", "cloud_high", "visibility", "precip_prob", "precip", "snowfall", "cape", "lifted_index", "cin",
        "freezing_level", "boundary_layer", "uv", "solar", "sunshine", "aqi", "pm25", "wave_height", "thunder", "weather_code" };
    return (int) v >= 0 && (int) v < (int) Var::Count ? k[(int) v] : "";
}

/** an alert's time span and severity, for the alert sources (they follow the evaluation time) */
struct AlertSpan { double onset = kNaN, ends = kNaN; double severity = 0; std::string event; };

struct ModData
{
    double lat = kNaN, lon = kNaN;
    std::array<Series, (size_t) Var::Count> series;
    std::vector<AlertSpan> alerts;
    Series& operator[] (Var v) noexcept { return series[(size_t) v]; }
    const Series& operator[] (Var v) const noexcept { return series[(size_t) v]; }
    /** the time span covered by the temperature series (the backbone) */
    double start() const noexcept { return series[0].firstTime(); }
    double end() const noexcept { return series[0].lastTime(); }
    bool hasLocation() const noexcept { return isNum (lat) && isNum (lon); }
};

//==============================================================================
enum class Curve : int { Linear = 0, Sqrt, Log };

struct ModSourceInfo
{
    const char* key;          // stable id for presets
    const char* name;
    const char* unit;
    double lo, hi;            // raw range -> 0..1
    Curve curve;
    float neutral;            // 0..1 value used when the data is missing
    const char* group;
    const char* about;
};

enum ModId : int
{
    kTemp = 0, kFeels, kDew, kHumidity, kDewSpread, kWetBulb, kPressure, kPressureTrend, kWind, kGust, kWindDir, kWindEast, kWindNorth,
    kBeaufort, kWindAloft, kCloud, kCloudLow, kCloudMid, kCloudHigh, kCloudBase, kVisibility, kPrecipProb, kPrecip, kSnowfall, kCape,
    kLiftedIndex, kCin, kFreezingLevel, kBoundaryLayer, kUv, kSolar, kSunshine, kSunElevation, kSunAzimuth, kDaylight, kMoonIllumination,
    kMoonPhase, kAqi, kPm25, kWaves, kThunder, kAlertSeverity, kAlertCount, kTempTrend, kStorminess,
    kNumModSources
};

inline const std::array<ModSourceInfo, kNumModSources>& modSources() noexcept
{
    static const std::array<ModSourceInfo, kNumModSources> s { {
        { "temp",        "Temperature",              "°C",    -20,   40,    Curve::Linear, 0.5f, "air",      "air temperature at 2 m" },
        { "feels",       "Feels like",               "°C",    -25,   45,    Curve::Linear, 0.5f, "air",      "apparent temperature (wind chill / heat index)" },
        { "dewpoint",    "Dew point",                "°C",    -25,   30,    Curve::Linear, 0.5f, "air",      "dew point at 2 m" },
        { "humidity",    "Humidity",                 "%",       0,  100,    Curve::Linear, 0.5f, "air",      "relative humidity at 2 m" },
        { "dewspread",   "Dew-point depression",     "°C",      0,   25,    Curve::Linear, 0.3f, "air",      "temperature minus dew point (dryness)" },
        { "wetbulb",     "Wet-bulb temperature",     "°C",    -20,   35,    Curve::Linear, 0.5f, "air",      "Stull wet-bulb temperature" },
        { "pressure",    "Pressure",                 "hPa",   970, 1040,    Curve::Linear, 0.6f, "pressure", "mean sea-level pressure" },
        { "ptrend",      "Pressure tendency (3 h)",  "hPa",    -6,    6,    Curve::Linear, 0.5f, "pressure", "pressure change over the past 3 hours" },
        { "wind",        "Wind speed",               "m/s",     0,   25,    Curve::Linear, 0.0f, "wind",     "10 m wind speed" },
        { "gust",        "Wind gust",                "m/s",     0,   35,    Curve::Linear, 0.0f, "wind",     "10 m wind gusts" },
        { "winddir",     "Wind direction",           "°",       0,  360,    Curve::Linear, 0.0f, "wind",     "direction the wind blows from, around the compass (0 = N)" },
        { "windeast",    "Wind from east",           "",       -1,    1,    Curve::Linear, 0.5f, "wind",     "sin of the wind direction: 1 = from the east, 0 = from the west" },
        { "windnorth",   "Wind from north",          "",       -1,    1,    Curve::Linear, 0.5f, "wind",     "cos of the wind direction: 1 = from the north, 0 = from the south" },
        { "beaufort",    "Beaufort",                 "Bft",     0,   12,    Curve::Linear, 0.0f, "wind",     "Beaufort force (continuous)" },
        { "windaloft",   "Wind aloft (850 hPa)",     "m/s",     0,   50,    Curve::Linear, 0.0f, "wind",     "wind speed at 850 hPa (~1.5 km)" },
        { "cloud",       "Cloud cover",              "%",       0,  100,    Curve::Linear, 0.5f, "sky",      "total cloud cover" },
        { "cloudlow",    "Low cloud",                "%",       0,  100,    Curve::Linear, 0.3f, "sky",      "low cloud cover (below ~2 km)" },
        { "cloudmid",    "Mid cloud",                "%",       0,  100,    Curve::Linear, 0.3f, "sky",      "mid cloud cover (2..6 km)" },
        { "cloudhigh",   "High cloud",               "%",       0,  100,    Curve::Linear, 0.3f, "sky",      "high cloud cover (above ~6 km)" },
        { "cloudbase",   "Cloud base (estimate)",    "m",       0, 3000,    Curve::Linear, 0.5f, "sky",      "convective cloud base: dew-point spread x 125 m" },
        { "visibility",  "Visibility",               "m",     100, 30000,   Curve::Log,    1.0f, "sky",      "horizontal visibility (log scale)" },
        { "pop",         "Precipitation chance",     "%",       0,  100,    Curve::Linear, 0.0f, "precip",   "probability of precipitation" },
        { "precip",      "Precipitation rate",       "mm/h",    0,   10,    Curve::Sqrt,   0.0f, "precip",   "rain + showers + snow water (sqrt scale)" },
        { "snowfall",    "Snowfall rate",            "cm/h",    0,    5,    Curve::Sqrt,   0.0f, "precip",   "snowfall (sqrt scale)" },
        { "cape",        "CAPE",                     "J/kg",    0, 4000,    Curve::Sqrt,   0.0f, "storm",    "convective available potential energy (sqrt scale)" },
        { "lifted",      "Lifted index",             "K",     -10,   10,    Curve::Linear, 0.7f, "storm",    "lifted index (low = unstable)" },
        { "cin",         "Convective inhibition",    "J/kg",    0,  500,    Curve::Sqrt,   0.0f, "storm",    "CIN magnitude (sqrt scale)" },
        { "freezing",    "Freezing level",           "m",       0, 5000,    Curve::Linear, 0.5f, "air",      "height of the 0 °C isotherm" },
        { "blh",         "Boundary-layer height",    "m",       0, 3000,    Curve::Linear, 0.3f, "air",      "planetary boundary-layer height" },
        { "uv",          "UV index",                 "",        0,   11,    Curve::Linear, 0.0f, "sun",      "UV index" },
        { "solar",       "Solar radiation",          "W/m²",    0, 1000,    Curve::Linear, 0.0f, "sun",      "global horizontal shortwave radiation" },
        { "sunshine",    "Sunshine",                 "",        0,    1,    Curve::Linear, 0.0f, "sun",      "fraction of the hour with sunshine" },
        { "sunelev",     "Sun elevation",            "°",     -90,   90,    Curve::Linear, 0.5f, "sun",      "solar elevation (computed locally)" },
        { "sunaz",       "Sun azimuth",              "°",       0,  360,    Curve::Linear, 0.5f, "sun",      "solar azimuth from north (computed locally)" },
        { "daylight",    "Daylight",                 "",        0,    1,    Curve::Linear, 0.5f, "sun",      "0 night .. 1 day, smooth through civil twilight" },
        { "moonillum",   "Moon illumination",        "",        0,    1,    Curve::Linear, 0.5f, "moon",     "illuminated fraction of the moon" },
        { "moonphase",   "Moon phase",               "",        0,    1,    Curve::Linear, 0.5f, "moon",     "0 new, 0.25 first quarter, 0.5 full, 0.75 last quarter" },
        { "aqi",         "Air quality (US AQI)",     "",        0,  300,    Curve::Linear, 0.1f, "air quality", "US EPA air quality index" },
        { "pm25",        "PM2.5",                    "µg/m³",   0,  100,    Curve::Sqrt,   0.1f, "air quality", "fine particulate matter (sqrt scale)" },
        { "waves",       "Wave height",              "m",       0,    6,    Curve::Linear, 0.0f, "marine",   "significant wave height (coastal)" },
        { "thunder",     "Thunder / lightning",      "%",       0,  100,    Curve::Linear, 0.0f, "storm",    "NWS probability of thunder, else from CAPE / LI / weather code" },
        { "alertsev",    "Alert severity",           "",        0,    1,    Curve::Linear, 0.0f, "alerts",   "highest active alert: 0 none, .25 minor, .5 moderate, .75 severe, 1 extreme" },
        { "alertcount",  "Active alerts",            "",        0,    5,    Curve::Linear, 0.0f, "alerts",   "number of active alerts for the location" },
        { "temptrend",   "Temperature trend (3 h)",  "°C",     -6,    6,    Curve::Linear, 0.5f, "air",      "temperature in 3 hours minus now" },
        { "storm",       "Storminess",               "",        0,    1,    Curve::Linear, 0.0f, "storm",    "composite: gusts, precipitation, thunder, falling pressure, weather code, alerts" },
    } };
    return s;
}

inline int modSourceIndex (const std::string& key) noexcept
{
    const auto& s = modSources();
    for (int i = 0; i < kNumModSources; ++i) if (key == s[(size_t) i].key) return i;
    return -1;
}

/** raw physical value -> 0..1 for source i (NaN -> the source's neutral value) */
inline float normaliseSource (int i, double raw) noexcept
{
    if (i < 0 || i >= kNumModSources) return 0.0f;
    const auto& s = modSources()[(size_t) i];
    if (! isNum (raw)) return s.neutral;
    double u;
    switch (s.curve)
    {
        case Curve::Log: u = std::log (std::max (raw, s.lo) / s.lo) / std::log (s.hi / s.lo); break;
        case Curve::Sqrt:
        {   // a square-root curve with a finite slope at 0 (onsets of rain etc. rise steeply but never jump)
            constexpr double e = 0.01;
            const double x = std::clamp ((raw - s.lo) / (s.hi - s.lo), 0.0, 1.0);
            u = (std::sqrt (x + e) - std::sqrt (e)) / (std::sqrt (1 + e) - std::sqrt (e));
            break;
        }
        case Curve::Linear: default: u = (raw - s.lo) / (s.hi - s.lo); break;
    }
    return (float) std::clamp (u, 0.0, 1.0);
}

/** "12.3 °C", "1013 hPa", "62 %" */
inline std::string formatSource (int i, double raw)
{
    if (i < 0 || i >= kNumModSources) return {};
    if (! isNum (raw)) return "—";
    const auto& s = modSources()[(size_t) i];
    char buf[64];
    const double a = std::abs (raw);
    const int dec = (s.hi - s.lo) <= 2 ? 2 : (a < 10 ? 1 : 0);
    if (i == kWindDir) std::snprintf (buf, sizeof (buf), "%.0f° %s", raw, meteo::compass16 (raw));
    else std::snprintf (buf, sizeof (buf), "%.*f%s%s", dec, raw, *s.unit ? " " : "", s.unit);
    return buf;
}

//==============================================================================
struct ModFrame
{
    double time = kNaN;                              // the evaluated (data) time
    std::array<double, kNumModSources> raw {};
    std::array<float, kNumModSources> norm {};
    uint64_t validMask = 0;                          // bit i set = source i had data
    bool valid (int i) const noexcept { return (validMask >> i) & 1u; }
};

namespace detail
{
    /** a categorical series (weather codes): map the two samples around t through fn and blend linearly */
    template <class Fn>
    double blendCodes (const Series& s, double t, Fn&& fn) noexcept
    {
        const size_t n = s.pts.size();
        if (n == 0 || ! isNum (t)) return kNaN;
        if (t <= s.pts[0].t) return s.pts[0].t - t <= 3 * 3600.0 ? fn (s.pts[0].v) : kNaN;
        if (t >= s.pts[n - 1].t) return t - s.pts[n - 1].t <= 3 * 3600.0 ? fn (s.pts[n - 1].v) : kNaN;
        const auto it = std::upper_bound (s.pts.begin(), s.pts.end(), t, [] (double x, const Sample& p) { return x < p.t; });
        const Sample& b = *it; const Sample& a = *(it - 1);
        const double u = b.t > a.t ? (t - a.t) / (b.t - a.t) : 1.0;
        return fn (a.v) * (1 - u) + fn (b.v) * u;
    }
}

/** evaluate every source at time t */
inline ModFrame evaluateMods (const ModData& d, double t)
{
    ModFrame f; f.time = t;
    auto S = [&] (Var v) { return d[v].at (t); };
    auto& r = f.raw;
    for (auto& x : r) x = kNaN;
    const double temp = S (Var::Temp), rh = S (Var::Humidity), wind = S (Var::Wind);
    double dew = S (Var::Dew);
    if (! isNum (dew)) dew = meteo::dewPoint (temp, rh);
    double hum = rh; if (! isNum (hum)) hum = meteo::relativeHumidity (temp, dew);
    double feels = S (Var::Apparent); if (! isNum (feels)) feels = meteo::feelsLike (temp, hum, wind);
    r[kTemp] = temp; r[kFeels] = feels; r[kDew] = dew; r[kHumidity] = hum;
    r[kDewSpread] = (isNum (temp) && isNum (dew)) ? std::max (0.0, temp - dew) : kNaN;
    r[kWetBulb] = meteo::wetBulb (temp, hum);
    r[kPressure] = S (Var::PressureMsl);
    r[kPressureTrend] = d[Var::PressureMsl].changeOver (t, 3 * 3600.0);
    r[kWind] = wind;
    double gust = S (Var::Gust); if (isNum (gust) && isNum (wind)) gust = std::max (gust, wind);
    r[kGust] = gust;
    const double dir = S (Var::WindDir);
    r[kWindDir] = dir;
    r[kWindEast] = isNum (dir) ? std::sin (dir * kPi / 180) : kNaN;
    r[kWindNorth] = isNum (dir) ? std::cos (dir * kPi / 180) : kNaN;
    if (isNum (wind))
    {   // continuous Beaufort: B = (v / 0.836)^(2/3)
        r[kBeaufort] = std::min (12.0, std::pow (wind / 0.836, 2.0 / 3.0));
    }
    r[kWindAloft] = S (Var::Wind850);
    r[kCloud] = S (Var::Cloud); r[kCloudLow] = S (Var::CloudLow); r[kCloudMid] = S (Var::CloudMid); r[kCloudHigh] = S (Var::CloudHigh);
    r[kCloudBase] = meteo::cloudBase (temp, dew);
    r[kVisibility] = S (Var::Visibility);
    r[kPrecipProb] = S (Var::PrecipProb);
    { const double p = S (Var::Precip); r[kPrecip] = isNum (p) ? std::max (0.0, p) : kNaN; }
    { const double p = S (Var::Snowfall); r[kSnowfall] = isNum (p) ? std::max (0.0, p) : kNaN; }
    const double cape = S (Var::Cape), li = S (Var::LiftedIndex);
    r[kCape] = isNum (cape) ? std::max (0.0, cape) : kNaN;
    r[kLiftedIndex] = li;
    { const double c = S (Var::Cin); r[kCin] = isNum (c) ? std::abs (c) : kNaN; }
    r[kFreezingLevel] = S (Var::FreezingLevel);
    r[kBoundaryLayer] = S (Var::BoundaryLayer);
    { const double u = S (Var::Uv); r[kUv] = isNum (u) ? std::max (0.0, u) : kNaN; }
    { const double s = S (Var::Solar); r[kSolar] = isNum (s) ? std::max (0.0, s) : kNaN; }
    { const double s = S (Var::Sunshine); r[kSunshine] = isNum (s) ? std::clamp (s / 3600.0, 0.0, 1.0) : kNaN; }
    if (d.hasLocation())
    {
        const auto sun = astro::sunPosition (d.lat, d.lon, t);
        r[kSunElevation] = sun.elevation; r[kSunAzimuth] = sun.azimuth;
        r[kDaylight] = std::clamp ((sun.elevation + 6.0) / 12.0, 0.0, 1.0);
        r[kDaylight] = r[kDaylight] * r[kDaylight] * (3 - 2 * r[kDaylight]);
    }
    const auto moon = astro::moonPhase (t);
    r[kMoonIllumination] = moon.illumination; r[kMoonPhase] = moon.phase;
    r[kAqi] = S (Var::Aqi); r[kPm25] = S (Var::Pm25); r[kWaves] = S (Var::WaveHeight);
    // thunder: the NWS probability when present, else derived
    double thunder = S (Var::Thunder);
    const double code = d[Var::WeatherCode].at (t);
    // weather codes are categorical: blend what they mean between the bracketing samples, never step
    const double codeSeverity = detail::blendCodes (d[Var::WeatherCode], t, [] (double c) { return meteo::wmoSeverity ((int) c); });
    const double codeThunder = detail::blendCodes (d[Var::WeatherCode], t, [] (double c) { return c >= 95 ? 90.0 : 0.0; });
    if (! isNum (thunder) && (isNum (cape) || isNum (code)))
    {
        double th = 0;
        if (isNum (cape)) th = 100 * std::clamp ((cape - 200) / 2500.0, 0.0, 1.0) * (isNum (li) ? std::clamp ((1 - li) / 6.0, 0.0, 1.0) : 0.6);
        if (isNum (codeThunder)) th = std::max (th, codeThunder);
        thunder = th;
    }
    r[kThunder] = thunder;
    double sev = 0, sevRamp = 0; int count = 0;
    for (const auto& a : d.alerts)
    {
        const bool started = ! isNum (a.onset) || a.onset <= t;
        const bool notEnded = ! isNum (a.ends) || a.ends > t;
        if (started && notEnded) { sev = std::max (sev, a.severity); ++count; }
        // for the composite: fade in over the 15 min before onset and out over the 15 min after the end
        double w = 1;
        if (isNum (a.onset)) w = std::min (w, std::clamp ((t - a.onset) / 900.0 + 1.0, 0.0, 1.0));
        if (isNum (a.ends)) w = std::min (w, std::clamp ((a.ends - t) / 900.0 + 1.0, 0.0, 1.0));
        sevRamp = std::max (sevRamp, w * a.severity);
    }
    r[kAlertSeverity] = sev; r[kAlertCount] = count;
    { const double a = d[Var::Temp].at (t + 3 * 3600.0); r[kTempTrend] = (isNum (a) && isNum (temp)) ? a - temp : kNaN; }
    {
        double s = 0;
        if (isNum (gust)) s += 0.25 * std::clamp (gust / 30.0, 0.0, 1.0);
        if (isNum (r[kPrecip])) s += 0.2 * std::sqrt (std::clamp (r[kPrecip] / 10.0, 0.0, 1.0));
        if (isNum (thunder)) s += 0.2 * std::clamp (thunder / 100.0, 0.0, 1.0);
        if (isNum (r[kPressureTrend])) s += 0.1 * std::clamp (-r[kPressureTrend] / 6.0, 0.0, 1.0);
        if (isNum (codeSeverity)) s += 0.1 * codeSeverity;
        s += 0.1 * sevRamp;
        if (isNum (r[kCloud])) s += 0.05 * r[kCloud] / 100.0;
        r[kStorminess] = std::clamp (s, 0.0, 1.0);
    }
    for (int i = 0; i < kNumModSources; ++i)
    {
        f.norm[(size_t) i] = normaliseSource (i, r[(size_t) i]);
        if (isNum (r[(size_t) i])) f.validMask |= (uint64_t) 1 << i;
    }
    return f;
}

//==============================================================================
/** which time the sources follow */
struct TimeControl
{
    enum class Mode : int { Live = 0, Offset, Lapse };
    Mode mode = Mode::Live;
    double offsetHours = 0;      // Offset: now + offsetHours (clamped to -24..+168)
    double lapseHours = 48;      // Lapse: sweep now .. now + lapseHours (48..168)
    double lapseSeconds = 60;    // Lapse: real seconds per sweep (free-running)
    bool lapsePingPong = false;  // Lapse: back and forth instead of wrapping
};

/** the data time for a time control. lapsePos: 0..1 through the sweep (host-synced), or < 0 to free-run on `now` */
inline double resolveTime (const TimeControl& c, double now, double lapsePos = -1)
{
    switch (c.mode)
    {
        case TimeControl::Mode::Offset: return now + std::clamp (c.offsetHours, -24.0, 168.0) * 3600.0;
        case TimeControl::Mode::Lapse:
        {
            const double span = std::clamp (c.lapseHours, 1.0, 168.0) * 3600.0;
            double p = lapsePos;
            if (p < 0) { const double per = std::max (1.0, c.lapseSeconds); p = std::fmod (now, per) / per; }
            p = std::clamp (p - std::floor (p), 0.0, 1.0);
            if (c.lapsePingPong) p = p < 0.5 ? 2 * p : 2 - 2 * p;
            return now + p * span;
        }
        case TimeControl::Mode::Live: default: return now;
    }
}

//==============================================================================
/** the realtime-safe hand-over: written by one background thread, read by any thread (audio included) */
class ModBank
{
public:
    static constexpr int kMax = 64;
    static_assert (kNumModSources <= kMax);
    ModBank() noexcept
    {
        for (int i = 0; i < kMax; ++i)
        {
            n[(size_t) i].store (i < kNumModSources ? modSources()[(size_t) i].neutral : 0.0f, std::memory_order_relaxed);
            r[(size_t) i].store (0.0f, std::memory_order_relaxed);
        }
    }
    void publish (const ModFrame& f) noexcept
    {
        for (int i = 0; i < kNumModSources; ++i)
        {
            n[(size_t) i].store (f.norm[(size_t) i], std::memory_order_relaxed);
            r[(size_t) i].store ((float) f.raw[(size_t) i], std::memory_order_relaxed);
        }
        mask.store (f.validMask, std::memory_order_relaxed);
        t.store (f.time, std::memory_order_relaxed);
        ver.fetch_add (1, std::memory_order_release);
    }
    /** 0..1 */
    float get (int i) const noexcept { return (i >= 0 && i < kNumModSources) ? n[(size_t) i].load (std::memory_order_relaxed) : 0.0f; }
    /** physical value (NaN when missing) */
    float raw (int i) const noexcept { return (i >= 0 && i < kNumModSources) ? r[(size_t) i].load (std::memory_order_relaxed) : 0.0f; }
    bool valid (int i) const noexcept { return (i >= 0 && i < kNumModSources) && ((mask.load (std::memory_order_relaxed) >> i) & 1u); }
    double time() const noexcept { return t.load (std::memory_order_relaxed); }
    uint32_t version() const noexcept { return ver.load (std::memory_order_acquire); }

private:
    std::array<std::atomic<float>, kMax> n, r;
    std::atomic<uint64_t> mask { 0 };
    std::atomic<double> t { 0.0 };
    std::atomic<uint32_t> ver { 0 };
};

/** audio-thread smoothing of the bank (one-pole per source, per block). No allocation, no locks. */
class ModSmoother
{
public:
    void prepare (double sampleRate, double timeConstantSeconds = 0.5) noexcept { sr = sampleRate; tau = timeConstantSeconds; primed = false; }
    void setTimeConstant (double seconds) noexcept { tau = seconds; }
    void process (const ModBank& bank, int numSamples) noexcept
    {
        const double a = 1.0 - std::exp (-(double) numSamples / std::max (1.0, sr * std::max (1e-3, tau)));
        for (int i = 0; i < kNumModSources; ++i)
        {
            const float target = bank.get (i);
            if (! primed) v[(size_t) i] = target;
            else if (i == kWindDir || i == kSunAzimuth || i == kMoonPhase)
            {   // wrap-around sources: move the short way round
                float d = target - v[(size_t) i]; d -= std::floor (d + 0.5f);
                v[(size_t) i] += (float) a * d; v[(size_t) i] -= std::floor (v[(size_t) i]);
            }
            else v[(size_t) i] += (float) a * (target - v[(size_t) i]);
        }
        primed = true;
    }
    float value (int i) const noexcept { return (i >= 0 && i < kNumModSources) ? v[(size_t) i] : 0.0f; }

private:
    std::array<float, kNumModSources> v {};
    double sr = 48000, tau = 0.5;
    bool primed = false;
};
} // namespace ns::weather
