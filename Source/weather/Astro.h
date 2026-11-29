// Neurosonde weather — the sun and the moon, computed locally (JUCE-free).
// Sun: the NOAA solar calculator (Meeus, "Astronomical Algorithms", low-precision terms): declination, equation of
// time, hour angle, elevation (with the NOAA refraction model) and azimuth (degrees clockwise from true north);
// sunrise / sunset / twilights from the hour angle at the given zenith. Good to ~1 minute for |lat| < 72.
// Moon: phase angle from the mean elongation with the six largest perturbation terms (Meeus ch. 48), illuminated
// fraction k = (1 + cos i) / 2 (error < 0.01).
#pragma once
#include "Series.h"
#include <cmath>
#include <string>

namespace ns::weather::astro
{
inline double rad (double d) noexcept { return d * kPi / 180.0; }
inline double deg (double r) noexcept { return r * 180.0 / kPi; }
inline double wrap360 (double d) noexcept { d = std::fmod (d, 360.0); return d < 0 ? d + 360.0 : d; }
inline double julianDay (double ut) noexcept { return ut / 86400.0 + 2440587.5; }
inline double centuries (double ut) noexcept { return (julianDay (ut) - 2451545.0) / 36525.0; }

struct SunState
{
    double declination = kNaN;     // degrees
    double equationOfTime = kNaN;  // minutes
    double hourAngle = kNaN;       // degrees, 0 at local solar noon, + afternoon
    double elevation = kNaN;       // degrees above the horizon, refraction-corrected
    double elevationGeometric = kNaN;
    double azimuth = kNaN;         // degrees from true north, clockwise
    double distanceAU = kNaN;      // earth-sun distance
};

namespace detail
{
    struct SunBase { double decl, eot, distAU; };
    inline SunBase sunBase (double ut) noexcept
    {
        const double T = centuries (ut);
        const double L0 = wrap360 (280.46646 + T * (36000.76983 + T * 0.0003032));
        const double M = 357.52911 + T * (35999.05029 - 0.0001537 * T);
        const double e = 0.016708634 - T * (0.000042037 + 0.0000001267 * T);
        const double C = std::sin (rad (M)) * (1.914602 - T * (0.004817 + 0.000014 * T))
                       + std::sin (rad (2 * M)) * (0.019993 - 0.000101 * T) + std::sin (rad (3 * M)) * 0.000289;
        const double trueLong = L0 + C;
        const double trueAnom = M + C;
        const double dist = (1.000001018 * (1 - e * e)) / (1 + e * std::cos (rad (trueAnom)));
        const double omega = 125.04 - 1934.136 * T;
        const double lambda = trueLong - 0.00569 - 0.00478 * std::sin (rad (omega));
        const double eps0 = 23.0 + (26.0 + (21.448 - T * (46.815 + T * (0.00059 - T * 0.001813))) / 60.0) / 60.0;
        const double eps = eps0 + 0.00256 * std::cos (rad (omega));
        const double decl = deg (std::asin (std::sin (rad (eps)) * std::sin (rad (lambda))));
        const double y = std::pow (std::tan (rad (eps / 2)), 2);
        const double eot = 4 * deg (y * std::sin (2 * rad (L0)) - 2 * e * std::sin (rad (M)) + 4 * e * y * std::sin (rad (M)) * std::cos (2 * rad (L0))
                                    - 0.5 * y * y * std::sin (4 * rad (L0)) - 1.25 * e * e * std::sin (2 * rad (M)));
        return { decl, eot, dist };
    }
    /** NOAA's atmospheric refraction approximation, degrees, for a geometric elevation in degrees */
    inline double refraction (double h) noexcept
    {
        if (h > 85) return 0;
        const double te = std::tan (rad (h));
        double r;
        if (h > 5) r = 58.1 / te - 0.07 / (te * te * te) + 0.000086 / std::pow (te, 5);
        else if (h > -0.575) r = 1735 + h * (-518.2 + h * (103.4 + h * (-12.79 + h * 0.711)));
        else r = -20.772 / te;
        return r / 3600.0;
    }
}

inline SunState sunPosition (double lat, double lon, double ut) noexcept
{
    SunState s;
    if (! isNum (lat) || ! isNum (lon) || ! isNum (ut)) return s;
    const auto b = detail::sunBase (ut);
    s.declination = b.decl; s.equationOfTime = b.eot; s.distanceAU = b.distAU;
    double minutes = std::fmod (ut, 86400.0) / 60.0; if (minutes < 0) minutes += 1440;
    double tst = std::fmod (minutes + b.eot + 4 * lon, 1440.0); if (tst < 0) tst += 1440;
    double ha = tst / 4 - 180;
    s.hourAngle = ha;
    const double cz = std::clamp (std::sin (rad (lat)) * std::sin (rad (b.decl)) + std::cos (rad (lat)) * std::cos (rad (b.decl)) * std::cos (rad (ha)), -1.0, 1.0);
    const double zen = deg (std::acos (cz));
    s.elevationGeometric = 90 - zen;
    s.elevation = s.elevationGeometric + detail::refraction (s.elevationGeometric);
    const double az = deg (std::atan2 (std::sin (rad (ha)), std::cos (rad (ha)) * std::sin (rad (lat)) - std::tan (rad (b.decl)) * std::cos (rad (lat))));
    s.azimuth = wrap360 (az + 180);
    return s;
}

struct SunTimes
{
    double solarNoon = kNaN, sunrise = kNaN, sunset = kNaN;
    double civilDawn = kNaN, civilDusk = kNaN, nauticalDawn = kNaN, nauticalDusk = kNaN, astroDawn = kNaN, astroDusk = kNaN;
    double dayLength = kNaN;         // seconds between sunrise and sunset (0 = polar night, 86400 = midnight sun)
    double noonElevation = kNaN;
    bool polarDay = false, polarNight = false;
};

/** the sun's events on the local solar day containing t */
inline SunTimes sunTimes (double lat, double lon, double t) noexcept
{
    SunTimes r;
    if (! isNum (lat) || ! isNum (lon) || ! isNum (t)) return r;
    const double day = std::floor ((t + lon / 360.0 * 86400.0) / 86400.0);
    double noon = day * 86400.0 + 43200.0 - lon / 360.0 * 86400.0;
    for (int k = 0; k < 3; ++k) noon = day * 86400.0 + 43200.0 - lon / 360.0 * 86400.0 - detail::sunBase (noon).eot * 60.0;
    r.solarNoon = noon;
    r.noonElevation = sunPosition (lat, lon, noon).elevation;
    // time when the centre of the sun is at `zenith` degrees, before (sign -1) or after (sign +1) noon
    auto event = [&] (double zenith, int sign, bool& never, bool& always) -> double
    {
        double tt = noon;
        for (int k = 0; k < 4; ++k)
        {
            const auto b = detail::sunBase (tt);
            const double c = (std::cos (rad (zenith)) - std::sin (rad (lat)) * std::sin (rad (b.decl))) / (std::cos (rad (lat)) * std::cos (rad (b.decl)));
            if (c > 1) { never = true; return kNaN; }
            if (c < -1) { always = true; return kNaN; }
            const double ha = deg (std::acos (c));
            const double n = day * 86400.0 + 43200.0 - lon / 360.0 * 86400.0 - b.eot * 60.0;
            tt = n + sign * ha * 240.0;
        }
        return tt;
    };
    bool nv = false, al = false;
    r.sunrise = event (90.833, -1, nv, al); r.sunset = event (90.833, +1, nv, al);
    r.polarNight = nv; r.polarDay = al;
    r.dayLength = nv ? 0.0 : (al ? 86400.0 : r.sunset - r.sunrise);
    bool a = false, b2 = false;
    r.civilDawn = event (96, -1, a, b2); r.civilDusk = event (96, +1, a, b2);
    r.nauticalDawn = event (102, -1, a, b2); r.nauticalDusk = event (102, +1, a, b2);
    r.astroDawn = event (108, -1, a, b2); r.astroDusk = event (108, +1, a, b2);
    return r;
}

//==============================================================================
struct MoonState
{
    double phaseAngle = kNaN;     // degrees, 0 = full, 180 = new
    double illumination = kNaN;   // 0..1
    double elongation = kNaN;     // degrees 0..360 (0 new, 180 full) along the cycle
    double phase = kNaN;          // 0..1 through the synodic month: 0 new, 0.25 first quarter, 0.5 full, 0.75 last quarter
    double ageDays = kNaN;
    bool waxing = false;
    const char* name = "";
};
inline constexpr double kSynodicMonth = 29.530588853;

inline MoonState moonPhase (double ut) noexcept
{
    MoonState m;
    if (! isNum (ut)) return m;
    const double T = centuries (ut);
    const double D = wrap360 (297.8501921 + 445267.1114034 * T - 0.0018819 * T * T);
    const double M = wrap360 (357.5291092 + 35999.0502909 * T - 0.0001536 * T * T);
    const double Mp = wrap360 (134.9633964 + 477198.8675055 * T + 0.0087414 * T * T);
    const double i = wrap360 (180 - D - 6.289 * std::sin (rad (Mp)) + 2.100 * std::sin (rad (M)) - 1.274 * std::sin (rad (2 * D - Mp))
                              - 0.658 * std::sin (rad (2 * D)) - 0.214 * std::sin (rad (2 * Mp)) - 0.110 * std::sin (rad (D)));
    // i in 0..360: 0..180 waning side (i measured past full), fold to 0..180
    const double elong = wrap360 (180 - i);           // true elongation-like angle, 0 new .. 180 full .. 360 new
    m.elongation = elong;
    m.phaseAngle = elong <= 180 ? 180 - elong : elong - 180;
    m.illumination = (1 + std::cos (rad (m.phaseAngle))) / 2;
    m.waxing = elong < 180;
    m.phase = elong / 360.0;
    m.ageDays = m.phase * kSynodicMonth;
    const double p = m.phase;
    m.name = p < 0.0169 ? "new moon" : p < 0.2331 ? "waxing crescent" : p < 0.2669 ? "first quarter" : p < 0.4831 ? "waxing gibbous"
           : p < 0.5169 ? "full moon" : p < 0.7331 ? "waning gibbous" : p < 0.7669 ? "last quarter" : p < 0.9831 ? "waning crescent" : "new moon";
    return m;
}

/** the next time after t at which the moon's cycle phase passes `target` (0 new, 0.25, 0.5 full, 0.75) */
inline double nextMoonPhase (double t, double target) noexcept
{
    auto diff = [&] (double x) { double d = moonPhase (x).phase - target; d -= std::floor (d + 0.5); return d; };
    double a = t, da = diff (a);
    for (int k = 0; k < 24 * 32; ++k)
    {
        double b = a + 3600; const double db = diff (b);
        if (da < 0 && db >= 0 && db - da < 0.5)
        {
            for (int j = 0; j < 40; ++j) { const double c = 0.5 * (a + b), dc = diff (c); if (dc < 0) a = c; else b = c; }
            return 0.5 * (a + b);
        }
        a = b; da = db;
    }
    return kNaN;
}
} // namespace ns::weather::astro
