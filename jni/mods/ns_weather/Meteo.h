// Neurosonde weather — meteorological formulas and code tables (JUCE-free).
// Temperatures in °C, pressures in hPa, wind in m/s unless the name says otherwise.
#pragma once
#include "Series.h"
#include <array>
#include <cmath>
#include <string>

namespace ns::weather::meteo
{
// --- humidity -----------------------------------------------------------------
/** saturation vapour pressure over water, hPa (Magnus, Alduchov & Eskridge 1996) */
inline double satVapourPressure (double tC) noexcept { return 6.1094 * std::exp (17.625 * tC / (tC + 243.04)); }
inline double dewPoint (double tC, double rh) noexcept
{
    if (! isNum (tC) || ! isNum (rh) || rh <= 0) return kNaN;
    const double g = std::log (std::min (rh, 100.0) / 100.0) + 17.625 * tC / (243.04 + tC);
    return 243.04 * g / (17.625 - g);
}
inline double relativeHumidity (double tC, double tdC) noexcept
{
    if (! isNum (tC) || ! isNum (tdC)) return kNaN;
    return std::clamp (100.0 * satVapourPressure (tdC) / satVapourPressure (tC), 0.0, 100.0);
}
/** wet-bulb temperature (Stull 2011; valid for RH 5..99 %, T -20..50 °C; ±0.3 °C) */
inline double wetBulb (double tC, double rh) noexcept
{
    if (! isNum (tC) || ! isNum (rh)) return kNaN;
    rh = std::clamp (rh, 1.0, 100.0);
    return tC * std::atan (0.151977 * std::sqrt (rh + 8.313659)) + std::atan (tC + rh) - std::atan (rh - 1.676331)
         + 0.00391838 * std::pow (rh, 1.5) * std::atan (0.023101 * rh) - 4.686035;
}
/** mixing ratio, g/kg, at dewpoint td and pressure p */
inline double mixingRatio (double tdC, double pHpa) noexcept
{
    if (! isNum (tdC) || ! isNum (pHpa) || pHpa <= 0) return kNaN;
    const double e = satVapourPressure (tdC);
    return 1000.0 * 0.622 * e / std::max (1.0, pHpa - e);
}
/** absolute humidity, g/m³ */
inline double absoluteHumidity (double tC, double rh) noexcept
{
    if (! isNum (tC) || ! isNum (rh)) return kNaN;
    return 216.7 * (rh / 100.0 * satVapourPressure (tC)) / (273.15 + tC);
}
/** vapour pressure deficit, kPa */
inline double vpd (double tC, double rh) noexcept
{
    if (! isNum (tC) || ! isNum (rh)) return kNaN;
    return satVapourPressure (tC) * (1 - rh / 100.0) / 10.0;
}

// --- thermodynamics -----------------------------------------------------------
inline double potentialTemperatureK (double tC, double pHpa) noexcept { return (tC + 273.15) * std::pow (1000.0 / pHpa, 0.2857); }
inline double virtualTemperatureC (double tC, double tdC, double pHpa) noexcept
{
    const double w = mixingRatio (tdC, pHpa) / 1000.0;
    return isNum (w) ? (tC + 273.15) * (1 + 0.61 * w) - 273.15 : kNaN;
}
/** equivalent potential temperature, K (Bolton 1980 approximate form) */
inline double thetaEK (double tC, double tdC, double pHpa) noexcept
{
    const double w = mixingRatio (tdC, pHpa);
    if (! isNum (w)) return kNaN;
    const double tk = tC + 273.15, tdk = tdC + 273.15;
    const double tl = 1.0 / (1.0 / (tdk - 56) + std::log (tk / tdk) / 800) + 56;
    return tk * std::pow (1000.0 / pHpa, 0.2854 * (1 - 0.00028 * w)) * std::exp ((3.376 / tl - 0.00254) * w * (1 + 0.00081 * w));
}
/** moist air density, kg/m³ */
inline double airDensity (double tC, double rh, double pHpa) noexcept
{
    if (! isNum (tC) || ! isNum (rh) || ! isNum (pHpa)) return kNaN;
    const double pv = rh / 100.0 * satVapourPressure (tC) * 100.0, pd = pHpa * 100.0 - pv;
    return pd / (287.058 * (tC + 273.15)) + pv / (461.495 * (tC + 273.15));
}
/** density altitude, m (NWS approximation from station pressure and temperature) */
inline double densityAltitude (double tC, double stationPressureHpa) noexcept
{
    if (! isNum (tC) || ! isNum (stationPressureHpa)) return kNaN;
    const double tf = tC * 9 / 5 + 32, pin = stationPressureHpa * 0.0295300;
    return 0.3048 * 145442.16 * (1 - std::pow (17.326 * pin / (459.67 + tf), 0.235));
}
/** lifted condensation level / convective cloud base, m above ground (Espy: 125 m per °C of spread) */
inline double cloudBase (double tC, double tdC) noexcept
{
    return (isNum (tC) && isNum (tdC)) ? std::max (0.0, (tC - tdC) * 125.0) : kNaN;
}

// --- comfort ------------------------------------------------------------------
/** NWS heat index (Rothfusz regression with the NWS adjustments), °C; returns tC itself when below 26.7 °C */
inline double heatIndex (double tC, double rh) noexcept
{
    if (! isNum (tC) || ! isNum (rh)) return kNaN;
    const double T = tC * 9 / 5 + 32, R = rh;
    double hi = 0.5 * (T + 61.0 + (T - 68.0) * 1.2 + R * 0.094);
    if ((hi + T) / 2 >= 80)
    {
        hi = -42.379 + 2.04901523 * T + 10.14333127 * R - 0.22475541 * T * R - 0.00683783 * T * T - 0.05481717 * R * R
           + 0.00122874 * T * T * R + 0.00085282 * T * R * R - 0.00000199 * T * T * R * R;
        if (R < 13 && T >= 80 && T <= 112) hi -= ((13 - R) / 4) * std::sqrt ((17 - std::abs (T - 95)) / 17);
        else if (R > 85 && T >= 80 && T <= 87) hi += ((R - 85) / 10) * ((87 - T) / 5);
    }
    return T < 80 ? tC : (hi - 32) * 5 / 9;
}
/** NWS wind chill (2001), °C; returns tC itself when T > 10 °C or wind < 4.8 km/h */
inline double windChill (double tC, double windMs) noexcept
{
    if (! isNum (tC) || ! isNum (windMs)) return kNaN;
    const double v = windMs * 3.6;
    if (tC > 10 || v < 4.8) return tC;
    const double p = std::pow (v, 0.16);
    return 13.12 + 0.6215 * tC - 11.37 * p + 0.3965 * tC * p;
}
/** feels-like: heat index when warm, wind chill when cold, else air temperature */
inline double feelsLike (double tC, double rh, double windMs) noexcept
{
    if (! isNum (tC)) return kNaN;
    if (tC >= 26.7 && isNum (rh)) return heatIndex (tC, rh);
    if (tC <= 10 && isNum (windMs)) return windChill (tC, windMs);
    return tC;
}

// --- wind ---------------------------------------------------------------------
inline int beaufort (double ms) noexcept
{
    if (! isNum (ms)) return -1;
    static constexpr double lim[12] = { 0.5, 1.6, 3.4, 5.5, 8.0, 10.8, 13.9, 17.2, 20.8, 24.5, 28.5, 32.7 };
    int b = 0; while (b < 12 && ms >= lim[b]) ++b;
    return b;
}
inline const char* beaufortName (int b) noexcept
{
    static constexpr const char* n[13] = { "calm", "light air", "light breeze", "gentle breeze", "moderate breeze", "fresh breeze", "strong breeze",
                                           "near gale", "gale", "strong gale", "storm", "violent storm", "hurricane force" };
    return b >= 0 && b <= 12 ? n[b] : "-";
}
inline const char* compass16 (double deg) noexcept
{
    static constexpr const char* n[16] = { "N", "NNE", "NE", "ENE", "E", "ESE", "SE", "SSE", "S", "SSW", "SW", "WSW", "W", "WNW", "NW", "NNW" };
    if (! isNum (deg)) return "-";
    double d = std::fmod (deg, 360.0); if (d < 0) d += 360;
    return n[(int) std::floor (d / 22.5 + 0.5) % 16];
}

// --- stability ----------------------------------------------------------------
inline const char* stabilityFromCape (double cape, double li) noexcept
{
    if (! isNum (cape) && ! isNum (li)) return "-";
    const double c = isNum (cape) ? cape : 0;
    if ((isNum (li) && li <= -8) || c >= 3500) return "extremely unstable";
    if ((isNum (li) && li <= -5) || c >= 2500) return "very unstable";
    if ((isNum (li) && li <= -2) || c >= 1000) return "moderately unstable";
    if ((isNum (li) && li < 0) || c >= 300) return "marginally unstable";
    if (isNum (li) && li >= 4) return "very stable";
    return "stable";
}
/** K-index (thunderstorm potential): (T850 - T500) + Td850 - (T700 - Td700) */
inline double kIndex (double t850, double td850, double t700, double td700, double t500) noexcept { return (t850 - t500) + td850 - (t700 - td700); }
/** Total Totals: T850 + Td850 - 2 T500 */
inline double totalTotals (double t850, double td850, double t500) noexcept { return t850 + td850 - 2 * t500; }
/** lapse rate between two levels, °C/km (positive = cooling with height) */
inline double lapseRate (double tLow, double zLow, double tHigh, double zHigh) noexcept
{
    return (isNum (tLow) && isNum (tHigh) && zHigh > zLow) ? (tLow - tHigh) / ((zHigh - zLow) / 1000.0) : kNaN;
}

// --- pressure -----------------------------------------------------------------
/** WMO-style tendency description for a 3-hour change, hPa */
inline const char* pressureTendencyName (double d3h) noexcept
{
    if (! isNum (d3h)) return "-";
    if (d3h <= -6) return "falling very rapidly";
    if (d3h <= -3.6) return "falling rapidly";
    if (d3h <= -1.6) return "falling";
    if (d3h < -0.1) return "falling slowly";
    if (d3h <= 0.1) return "steady";
    if (d3h < 1.6) return "rising slowly";
    if (d3h < 3.6) return "rising";
    if (d3h < 6) return "rising rapidly";
    return "rising very rapidly";
}

// --- codes --------------------------------------------------------------------
/** WMO 4677 (as used by Open-Meteo) weather code -> text */
inline const char* wmoWeatherCode (int c) noexcept
{
    switch (c)
    {
        case 0: return "clear sky";
        case 1: return "mainly clear";
        case 2: return "partly cloudy";
        case 3: return "overcast";
        case 45: return "fog";
        case 48: return "depositing rime fog";
        case 51: return "light drizzle";
        case 53: return "moderate drizzle";
        case 55: return "dense drizzle";
        case 56: return "light freezing drizzle";
        case 57: return "dense freezing drizzle";
        case 61: return "slight rain";
        case 63: return "moderate rain";
        case 65: return "heavy rain";
        case 66: return "light freezing rain";
        case 67: return "heavy freezing rain";
        case 71: return "slight snow fall";
        case 73: return "moderate snow fall";
        case 75: return "heavy snow fall";
        case 77: return "snow grains";
        case 80: return "slight rain showers";
        case 81: return "moderate rain showers";
        case 82: return "violent rain showers";
        case 85: return "slight snow showers";
        case 86: return "heavy snow showers";
        case 95: return "thunderstorm";
        case 96: return "thunderstorm with slight hail";
        case 99: return "thunderstorm with heavy hail";
        default: return "-";
    }
}
/** rough 0..1 "how stormy is this weather code" (used by the storminess source) */
inline double wmoSeverity (int c) noexcept
{
    if (c >= 95) return c == 95 ? 0.85 : 1.0;
    if (c == 82 || c == 65 || c == 67 || c == 75 || c == 86) return 0.6;
    if (c >= 80 || c == 63 || c == 73 || c == 66 || c == 57) return 0.4;
    if (c >= 51) return 0.2;
    if (c == 45 || c == 48) return 0.1;
    return 0.0;
}
inline const char* usAqiCategory (double aqi) noexcept
{
    if (! isNum (aqi)) return "-";
    if (aqi <= 50) return "good";
    if (aqi <= 100) return "moderate";
    if (aqi <= 150) return "unhealthy for sensitive groups";
    if (aqi <= 200) return "unhealthy";
    if (aqi <= 300) return "very unhealthy";
    return "hazardous";
}
inline const char* uvCategory (double uv) noexcept
{
    if (! isNum (uv)) return "-";
    if (uv < 3) return "low";
    if (uv < 6) return "moderate";
    if (uv < 8) return "high";
    if (uv < 11) return "very high";
    return "extreme";
}
/** CAP severity word -> 0..1 */
inline double severityLevel (const std::string& s) noexcept
{
    if (s == "Extreme") return 1.0;
    if (s == "Severe") return 0.75;
    if (s == "Moderate") return 0.5;
    if (s == "Minor") return 0.25;
    return s.empty() || s == "Unknown" ? 0.1 : 0.1;
}

// --- units --------------------------------------------------------------------
inline double cToF (double c) noexcept { return c * 9 / 5 + 32; }
inline double fToC (double f) noexcept { return (f - 32) * 5 / 9; }
inline double kmhToMs (double v) noexcept { return v / 3.6; }
inline double mphToMs (double v) noexcept { return v * 0.44704; }
inline double knToMs (double v) noexcept { return v * 0.514444; }
inline double msToKn (double v) noexcept { return v / 0.514444; }
inline double msToMph (double v) noexcept { return v / 0.44704; }

/** convert a value in a WMO/NWS unit code ("wmoUnit:degC", "wmoUnit:km_h-1", "nwsUnit:s", "wmoUnit:Pa", ...) to SI-ish
    base units used here: °C, m/s, hPa, m, mm, %, degrees, s. Writes the resulting unit to `unitOut`. */
inline double toBaseUnit (double v, const std::string& uom, std::string& unitOut)
{
    auto has = [&] (const char* s) { return uom.find (s) != std::string::npos; };
    if (has ("degC")) { unitOut = "°C"; return v; }
    if (has ("degF")) { unitOut = "°C"; return fToC (v); }
    if (has ("K") && uom.size() >= 2 && uom.substr (uom.size() - 2) == ":K") { unitOut = "°C"; return v - 273.15; }
    if (has ("km_h-1")) { unitOut = "m/s"; return kmhToMs (v); }
    if (has ("m_s-1")) { unitOut = "m/s"; return v; }
    if (has ("kn")) { unitOut = "m/s"; return knToMs (v); }
    if (has (":Pa")) { unitOut = "hPa"; return v / 100.0; }
    if (has ("hPa")) { unitOut = "hPa"; return v; }
    if (has ("percent")) { unitOut = "%"; return v; }
    if (has ("degree_(angle)")) { unitOut = "°"; return v; }
    if (has (":mm")) { unitOut = "mm"; return v; }
    if (has (":km")) { unitOut = "m"; return v * 1000.0; }
    if (has (":m")) { unitOut = "m"; return v; }
    if (has (":s")) { unitOut = "s"; return v; }
    unitOut = uom.substr (uom.find (':') == std::string::npos ? 0 : uom.find (':') + 1);
    return v;
}
} // namespace ns::weather::meteo
