// Neurosonde weather — time series and ISO-8601 times (JUCE-free).
// A Series is a sorted list of {time, value} samples, time in Unix seconds (UTC), value in the series' unit;
// missing values are NaN and are skipped by the interpolators. The NWS grid gives values over ISO-8601
// intervals ("2026-11-29T18:00:00+00:00/PT3H"); expandIntervals() turns those into an hourly series.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ns::weather
{
inline constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
inline constexpr double kPi = 3.14159265358979323846;
inline bool isNum (double v) noexcept { return std::isfinite (v); }

//==============================================================================
// civil dates <-> days since 1970-01-01 (proleptic Gregorian; H. Hinnant's algorithms)
inline int64_t daysFromCivil (int64_t y, int m, int d) noexcept
{
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const int64_t yoe = y - era * 400;
    const int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}
inline void civilFromDays (int64_t z, int& y, int& m, int& d) noexcept
{
    z += 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const int64_t doe = z - era * 146097;
    const int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const int64_t mp = (5 * doy + 2) / 153;
    d = (int) (doy - (153 * mp + 2) / 5 + 1);
    m = (int) (mp < 10 ? mp + 3 : mp - 9);
    y = (int) (yoe + era * 400 + (m <= 2));
}
inline double unixFromUtc (int y, int mo, int d, int h = 0, int mi = 0, double s = 0) noexcept
{
    return (double) daysFromCivil (y, mo, d) * 86400.0 + h * 3600.0 + mi * 60.0 + s;
}
inline double nowUnix() noexcept
{
    return (double) std::time (nullptr);
}

//==============================================================================
namespace detail
{
    inline bool digits (std::string_view s, size_t& p, int n, int& out) noexcept
    {
        if (p + (size_t) n > s.size()) return false;
        int v = 0;
        for (int i = 0; i < n; ++i)
        {
            const char c = s[p + (size_t) i];
            if (c < '0' || c > '9') return false;
            v = v * 10 + (c - '0');
        }
        out = v; p += (size_t) n; return true;
    }
}

/** "2026-11-29T18:00:00+00:00", "...Z", "...-05:00", "2026-11-29T18:00", "2026-11-29T18:00:00.123Z", "2026-11-29"
    (no offset = UTC). Returns false (and leaves t alone) on anything else. */
inline bool parseIsoTime (std::string_view s, double& t) noexcept
{
    while (! s.empty() && (s.front() == ' ' || s.front() == '"')) s.remove_prefix (1);
    while (! s.empty() && (s.back() == ' ' || s.back() == '"')) s.remove_suffix (1);
    size_t p = 0; int y = 0, mo = 0, d = 0, h = 0, mi = 0, sec = 0; double frac = 0;
    if (! detail::digits (s, p, 4, y) || p >= s.size() || s[p++] != '-' || ! detail::digits (s, p, 2, mo)
        || p >= s.size() || s[p++] != '-' || ! detail::digits (s, p, 2, d)) return false;
    if (mo < 1 || mo > 12 || d < 1 || d > 31) return false;
    double offset = 0;
    if (p < s.size() && (s[p] == 'T' || s[p] == 't' || s[p] == ' '))
    {
        ++p;
        if (! detail::digits (s, p, 2, h) || p >= s.size() || s[p++] != ':' || ! detail::digits (s, p, 2, mi)) return false;
        if (p < s.size() && s[p] == ':')
        {
            ++p;
            if (! detail::digits (s, p, 2, sec)) return false;
            if (p < s.size() && (s[p] == '.' || s[p] == ','))
            {
                ++p; double scale = 0.1;
                while (p < s.size() && s[p] >= '0' && s[p] <= '9') { frac += (s[p] - '0') * scale; scale *= 0.1; ++p; }
            }
        }
        if (h > 24 || mi > 59 || sec > 60) return false;
        if (p < s.size())
        {
            if (s[p] == 'Z' || s[p] == 'z') ++p;
            else if (s[p] == '+' || s[p] == '-')
            {
                const int sign = s[p] == '-' ? -1 : 1; ++p;
                int oh = 0, om = 0;
                if (! detail::digits (s, p, 2, oh)) return false;
                if (p < s.size() && s[p] == ':') ++p;
                if (p < s.size()) { if (! detail::digits (s, p, 2, om)) return false; }
                offset = sign * (oh * 3600.0 + om * 60.0);
            }
        }
    }
    if (p != s.size()) return false;
    t = unixFromUtc (y, mo, d, h, mi, sec + frac) - offset;
    return true;
}

/** "PT1H", "P7DT15H", "PT30M", "P1D", "PT1H30M", "PT45S", "P1W" -> seconds (years/months approximated) */
inline bool parseIsoDuration (std::string_view s, double& seconds) noexcept
{
    if (s.empty() || (s[0] != 'P' && s[0] != 'p')) return false;
    size_t p = 1; bool inTime = false, any = false; double total = 0;
    while (p < s.size())
    {
        if (s[p] == 'T' || s[p] == 't') { inTime = true; ++p; continue; }
        double v = 0; bool got = false, dot = false; double scale = 0.1;
        while (p < s.size() && ((s[p] >= '0' && s[p] <= '9') || s[p] == '.' || s[p] == ','))
        {
            if (s[p] == '.' || s[p] == ',') dot = true;
            else if (dot) { v += (s[p] - '0') * scale; scale *= 0.1; }
            else v = v * 10 + (s[p] - '0');
            got = true; ++p;
        }
        if (! got || p >= s.size()) return false;
        const char u = (char) (s[p] & ~0x20); ++p;
        if (! inTime)
        {
            if (u == 'Y') total += v * 365.2425 * 86400;
            else if (u == 'M') total += v * 30.436875 * 86400;
            else if (u == 'W') total += v * 7 * 86400;
            else if (u == 'D') total += v * 86400;
            else return false;
        }
        else
        {
            if (u == 'H') total += v * 3600;
            else if (u == 'M') total += v * 60;
            else if (u == 'S') total += v;
            else return false;
        }
        any = true;
    }
    if (! any) return false;
    seconds = total;
    return true;
}

/** an NWS "validTime": "start/duration" (or "start/end", or a lone start = an instant) */
inline bool parseValidTime (std::string_view s, double& start, double& duration) noexcept
{
    const auto slash = s.find ('/');
    double t0 = 0;
    if (! parseIsoTime (s.substr (0, slash), t0)) return false;
    double dur = 0;
    if (slash != std::string_view::npos)
    {
        const auto rest = s.substr (slash + 1);
        double t1 = 0;
        if (parseIsoDuration (rest, dur)) {}
        else if (parseIsoTime (rest, t1)) dur = t1 - t0;
        else return false;
    }
    if (dur < 0) return false;
    start = t0; duration = dur;
    return true;
}

/** "2026-11-29T18:00:00Z" (UTC) or with a fixed offset ("2026-11-29 13:00 -05:00" style when offsetSec != 0) */
inline std::string formatIso (double t, int offsetSec = 0, bool withSeconds = true)
{
    if (! isNum (t)) return "-";
    const double lt = std::floor (t) + offsetSec;
    const int64_t days = (int64_t) std::floor (lt / 86400.0);
    int64_t sod = (int64_t) (lt - (double) days * 86400.0);
    int y, m, d; civilFromDays (days, y, m, d);
    char buf[64];
    const int h = (int) (sod / 3600), mi = (int) ((sod / 60) % 60), se = (int) (sod % 60);
    if (offsetSec == 0)
        std::snprintf (buf, sizeof (buf), withSeconds ? "%04d-%02d-%02dT%02d:%02d:%02dZ" : "%04d-%02d-%02dT%02d:%02dZ", y, m, d, h, mi, se);
    else
    {
        const int oa = std::abs (offsetSec);
        if (withSeconds)
            std::snprintf (buf, sizeof (buf), "%04d-%02d-%02d %02d:%02d:%02d %c%02d:%02d", y, m, d, h, mi, se, offsetSec < 0 ? '-' : '+', oa / 3600, (oa / 60) % 60);
        else
            std::snprintf (buf, sizeof (buf), "%04d-%02d-%02d %02d:%02d %c%02d:%02d", y, m, d, h, mi, offsetSec < 0 ? '-' : '+', oa / 3600, (oa / 60) % 60);
    }
    return buf;
}
/** "3h 12m", "45 s", "2 d 4 h" */
inline std::string formatAge (double seconds)
{
    char buf[48];
    if (! isNum (seconds)) return "-";
    const double a = std::abs (seconds);
    if (a < 90) std::snprintf (buf, sizeof (buf), "%.0f s", seconds);
    else if (a < 5400) std::snprintf (buf, sizeof (buf), "%.0f min", seconds / 60);
    else if (a < 172800) std::snprintf (buf, sizeof (buf), "%.1f h", seconds / 3600);
    else std::snprintf (buf, sizeof (buf), "%.1f d", seconds / 86400);
    return buf;
}

//==============================================================================
struct Sample { double t = 0, v = kNaN; };

/** how values between samples are found */
enum class Interp : int { Linear = 0, Smooth, Step, Angle };

struct Series
{
    std::string key, unit;
    std::vector<Sample> pts;
    Interp interp = Interp::Smooth;

    bool empty() const noexcept { return pts.empty(); }
    size_t size() const noexcept { return pts.size(); }
    double firstTime() const noexcept { return pts.empty() ? kNaN : pts.front().t; }
    double lastTime() const noexcept { return pts.empty() ? kNaN : pts.back().t; }

    void add (double t, double v) { pts.push_back ({ t, v }); }

    /** sort by time; where times repeat the later-added finite value wins; NaNs are dropped */
    void normalise()
    {
        std::stable_sort (pts.begin(), pts.end(), [] (const Sample& a, const Sample& b) { return a.t < b.t; });
        std::vector<Sample> out; out.reserve (pts.size());
        for (const auto& s : pts)
        {
            if (! isNum (s.v) || ! isNum (s.t)) continue;
            if (! out.empty() && out.back().t == s.t) out.back() = s;
            else out.push_back (s);
        }
        pts.swap (out);
    }

    /** min / max of the finite values in [t0, t1] (whole series by default) */
    std::pair<double, double> range (double t0 = -1e300, double t1 = 1e300) const noexcept
    {
        double lo = kNaN, hi = kNaN;
        for (const auto& s : pts)
            if (s.t >= t0 && s.t <= t1 && isNum (s.v))
            {
                lo = isNum (lo) ? std::min (lo, s.v) : s.v;
                hi = isNum (hi) ? std::max (hi, s.v) : s.v;
            }
        return { lo, hi };
    }

    /** the value at time t. Before the first / after the last sample the end value is held for at most
        maxHold seconds, then NaN. Smooth = monotone cubic Hermite (no overshoot between samples). */
    double at (double t, double maxHold = 3 * 3600.0) const noexcept
    {
        const size_t n = pts.size();
        if (n == 0 || ! isNum (t)) return kNaN;
        if (t <= pts[0].t) return (pts[0].t - t <= maxHold) ? pts[0].v : kNaN;
        if (t >= pts[n - 1].t) return (t - pts[n - 1].t <= maxHold) ? pts[n - 1].v : kNaN;
        const auto it = std::upper_bound (pts.begin(), pts.end(), t, [] (double x, const Sample& s) { return x < s.t; });
        const size_t i1 = (size_t) (it - pts.begin()), i0 = i1 - 1;
        const Sample& a = pts[i0]; const Sample& b = pts[i1];
        const double h = b.t - a.t;
        if (h <= 0) return b.v;
        const double u = (t - a.t) / h;
        switch (interp)
        {
            case Interp::Step: return a.v;
            case Interp::Linear: return a.v + (b.v - a.v) * u;
            case Interp::Angle:
            {
                double d = std::fmod (b.v - a.v, 360.0);
                if (d > 180) d -= 360; else if (d < -180) d += 360;
                double r = std::fmod (a.v + d * u, 360.0);
                return r < 0 ? r + 360 : r;
            }
            case Interp::Smooth: default: break;
        }
        // monotone cubic Hermite (Fritsch-Carlson slopes)
        auto secant = [&] (size_t j) { const double dt = pts[j + 1].t - pts[j].t; return dt > 0 ? (pts[j + 1].v - pts[j].v) / dt : 0.0; };
        const double d1 = secant (i0);
        auto slopeAt = [&] (size_t j) -> double
        {
            if (j == 0 || j + 1 >= n) return j == 0 ? secant (0) : secant (n - 2);
            const double s0 = secant (j - 1), s1 = secant (j);
            if (s0 * s1 <= 0) return 0.0;
            const double w0 = 2 * (pts[j + 1].t - pts[j].t) + (pts[j].t - pts[j - 1].t);
            const double w1 = (pts[j + 1].t - pts[j].t) + 2 * (pts[j].t - pts[j - 1].t);
            return (w0 + w1) / (w0 / s0 + w1 / s1);
        };
        double m0 = slopeAt (i0), m1 = slopeAt (i1);
        if (d1 == 0) { m0 = 0; m1 = 0; }
        const double u2 = u * u, u3 = u2 * u;
        return (2 * u3 - 3 * u2 + 1) * a.v + (u3 - 2 * u2 + u) * h * m0 + (-2 * u3 + 3 * u2) * b.v + (u3 - u2) * h * m1;
    }

    /** the change over the dt seconds before t (NaN if either end is missing) */
    double changeOver (double t, double dt) const noexcept
    {
        const double a = at (t - dt, 3600), b = at (t, 3600);
        return (isNum (a) && isNum (b)) ? b - a : kNaN;
    }
};

/** one NWS grid value over an interval */
struct Interval { double start = 0, duration = 0, value = kNaN; };

/** NWS grid intervals -> a series with one sample per `step` seconds (at each step boundary inside each interval).
    perHour: the value is an amount over the interval (precipitation, snow, ice) -> divided into a rate per hour. */
inline Series expandIntervals (const std::vector<Interval>& in, const std::string& key, const std::string& unit,
                               bool perHour = false, double step = 3600.0, Interp interp = Interp::Smooth)
{
    Series s; s.key = key; s.unit = unit; s.interp = interp;
    for (const auto& iv : in)
    {
        if (! isNum (iv.value) || ! isNum (iv.start)) continue;
        const double dur = std::max (iv.duration, step);
        const double v = perHour ? iv.value / std::max (1.0, iv.duration / 3600.0) : iv.value;
        const double first = std::ceil (iv.start / step - 1e-9) * step;
        for (double t = first; t < iv.start + dur - 1e-6 && s.pts.size() < 100000; t += step)
            s.add (t, v);
    }
    s.normalise();
    return s;
}
} // namespace ns::weather
