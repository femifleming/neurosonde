// WeatherCheck: JUCE-free checks of the weather backend — ISO-8601 times and intervals, series interpolation,
// sun and moon against known values, the meteorological formulas against NWS tables, every modulation source's
// normalisation and the evaluator, and the SAME decoder + 1050 Hz alarm detector on synthesised AFSK with noise,
// phase offsets, baud-rate error and corrupted bursts.
#include "../Source/weather/Same.h"
#include "../Source/weather/WeatherMod.h"
#include <cstdio>
#include <random>
#include <set>
using namespace ns::weather;
static int fails = 0;
#define CHECK(c, ...) do { std::printf ((c) ? "  ok   " : "  FAIL "); std::printf (__VA_ARGS__); std::printf ("\n"); if (! (c)) ++fails; } while (0)

static bool near (double a, double b, double tol) { return std::isfinite (a) && std::isfinite (b) && std::abs (a - b) <= tol; }

// feed audio in random-sized chunks, collect events
static std::vector<same::Event> decode (const std::vector<float>& x, double fs, std::mt19937& rng)
{
    same::Decoder d; d.prepare (fs);
    d.setClock ([] { return unixFromUtc (2026, 11, 30, 18, 0); });
    std::vector<same::Event> ev;
    std::uniform_int_distribution<int> chunk (1, 3000);
    size_t p = 0;
    while (p < x.size()) { const int n = (int) std::min<size_t> ((size_t) chunk (rng), x.size() - p); d.process (x.data() + p, n, ev); p += (size_t) n; }
    std::vector<float> tail ((size_t) (fs * 5), 0.0f);
    d.process (tail.data(), (int) tail.size(), ev);
    return ev;
}

int main()
{
    std::printf ("ISO-8601\n");
    {
        double t = 0, d = 0, s = 0;
        CHECK (parseIsoTime ("2026-11-29T18:00:00+00:00", t) && t == unixFromUtc (2026, 11, 29, 18), "UTC with +00:00 offset");
        CHECK (parseIsoTime ("2026-11-29T13:00:00-05:00", t) && t == unixFromUtc (2026, 11, 29, 18), "-05:00 offset");
        CHECK (parseIsoTime ("2026-11-29T18:00Z", t) && t == unixFromUtc (2026, 11, 29, 18), "no seconds, Z");
        CHECK (parseIsoTime ("2026-11-29T18:00:00.500Z", t) && t == unixFromUtc (2026, 11, 29, 18) + 0.5, "fractional seconds");
        CHECK (parseIsoTime ("2026-11-29", t) && t == unixFromUtc (2026, 11, 29), "date only");
        CHECK (parseIsoTime ("1970-01-01T00:00:00Z", t) && t == 0, "epoch");
        CHECK (! parseIsoTime ("2026-13-29T18:00Z", t) && ! parseIsoTime ("nonsense", t) && ! parseIsoTime ("", t) && ! parseIsoTime ("2026-11-29T18:00:00+00:00junk", t), "rejects malformed times");
        CHECK (parseIsoDuration ("PT1H", s) && s == 3600 && parseIsoDuration ("P7DT15H", s) && s == 7 * 86400 + 15 * 3600
               && parseIsoDuration ("PT1H30M", s) && s == 5400 && parseIsoDuration ("P1D", s) && s == 86400 && parseIsoDuration ("PT45S", s) && s == 45, "durations");
        CHECK (! parseIsoDuration ("P", s) && ! parseIsoDuration ("PT", s) && ! parseIsoDuration ("1H", s) && ! parseIsoDuration ("PT3X", s), "rejects malformed durations");
        CHECK (parseValidTime ("2026-11-29T18:00:00+00:00/PT3H", t, d) && t == unixFromUtc (2026, 11, 29, 18) && d == 10800, "validTime start/duration");
        CHECK (parseValidTime ("2026-11-29T18:00:00Z/2026-11-30T00:00:00Z", t, d) && d == 6 * 3600, "validTime start/end");
        CHECK (! parseValidTime ("2026-11-29T18:00:00Z/garbage", t, d), "validTime rejects garbage");
        CHECK (formatIso (unixFromUtc (2026, 11, 29, 18, 5, 7)) == "2026-11-29T18:05:07Z" && formatIso (unixFromUtc (2026, 11, 29, 18), -5 * 3600, false) == "2026-11-29 13:00 -05:00", "formatting");
        int y, m, dd; civilFromDays (daysFromCivil (2024, 2, 29), y, m, dd);
        CHECK (y == 2024 && m == 2 && dd == 29 && daysFromCivil (2000, 3, 1) - daysFromCivil (2000, 2, 28) == 2, "civil date round trip and leap years");
    }

    std::printf ("series\n");
    {
        const double t0 = unixFromUtc (2026, 11, 29, 18);
        auto s = expandIntervals ({ { t0, 3 * 3600.0, 5.0 }, { t0 + 3 * 3600, 3600, 8.0 }, { t0 + 4 * 3600, 3600, kNaN } }, "t", "°C");
        CHECK (s.size() == 4 && s.pts[0].v == 5 && s.pts[2].v == 5 && s.pts[3].v == 8 && s.pts[3].t == t0 + 3 * 3600, "PT3H interval -> three hourly samples (%zu)", s.size());
        auto p = expandIntervals ({ { t0, 6 * 3600.0, 6.0 } }, "q", "mm", true);
        CHECK (p.size() == 6 && p.pts[0].v == 1.0, "a 6 h amount becomes a per-hour rate");
        auto off = expandIntervals ({ { t0 + 1800, 3600, 2.0 } }, "o", "");
        CHECK (off.size() == 1 && off.pts[0].t == t0 + 3600, "off-hour interval starts on the next hour");
        Series lin; lin.interp = Interp::Linear; lin.add (0, 0); lin.add (3600, 10); lin.add (7200, 10); lin.normalise();
        CHECK (near (lin.at (1800), 5, 1e-9) && near (lin.at (5400), 10, 1e-9), "linear interpolation");
        CHECK (near (lin.at (-3600), 0, 0) && ! std::isfinite (lin.at (-4 * 3600.0)) && ! std::isfinite (lin.at (7200 + 4 * 3600.0)), "ends held for 3 h then NaN");
        Series sm; for (int i = 0; i < 10; ++i) sm.add (i * 3600.0, i < 5 ? 0.0 : 10.0);
        sm.normalise();
        double lo = 1e9, hi = -1e9;
        for (double t = 0; t <= 9 * 3600; t += 60) { const double v = sm.at (t); lo = std::min (lo, v); hi = std::max (hi, v); }
        CHECK (lo >= -1e-9 && hi <= 10 + 1e-9, "smooth interpolation does not overshoot a step (%.3f..%.3f)", lo, hi);
        CHECK (near (sm.at (4.5 * 3600), 5, 0.01), "smooth is symmetric through the step (%.3f)", sm.at (4.5 * 3600));
        double maxJump = 0, prev = sm.at (0);
        for (double t = 60; t <= 9 * 3600; t += 60) { const double v = sm.at (t); maxJump = std::max (maxJump, std::abs (v - prev)); prev = v; }
        CHECK (maxJump < 0.5, "smooth interpolation is continuous at minute resolution (max step %.3f)", maxJump);
        Series ang; ang.interp = Interp::Angle; ang.add (0, 350); ang.add (3600, 10);
        CHECK (near (ang.at (1800), 0, 1e-6) || near (ang.at (1800), 360, 1e-6), "angles interpolate the short way round (%.1f)", ang.at (1800));
        Series dup; dup.add (5, 1); dup.add (1, 2); dup.add (5, 3); dup.add (3, kNaN); dup.normalise();
        CHECK (dup.size() == 2 && dup.pts[0].t == 1 && dup.pts[1].v == 3, "normalise sorts, dedupes (later wins) and drops NaN");
        Series pr; pr.interp = Interp::Linear; for (int i = 0; i <= 6; ++i) pr.add (i * 3600.0, 1010 - i);
        CHECK (near (pr.changeOver (6 * 3600.0, 3 * 3600.0), -3, 1e-9), "change over 3 h");
        Series empty;
        CHECK (! std::isfinite (empty.at (0)), "empty series -> NaN");
    }

    std::printf ("sun and moon\n");
    {
        // NWS astronomicalData for Washington DC (38.8951, -77.0364), 2026-11-28: sunrise 07:04:53, transit 11:56:09, sunset 16:47:26 (-05:00)
        const double lat = 38.8951, lon = -77.0364;
        const auto st = astro::sunTimes (lat, lon, unixFromUtc (2026, 11, 28, 17));
        CHECK (near (st.sunrise, unixFromUtc (2026, 11, 28, 12, 4, 53), 90), "sunrise %s vs NWS 12:04:53Z", formatIso (st.sunrise).c_str());
        CHECK (near (st.sunset, unixFromUtc (2026, 11, 28, 21, 47, 26), 90), "sunset %s vs NWS 21:47:26Z", formatIso (st.sunset).c_str());
        CHECK (near (st.solarNoon, unixFromUtc (2026, 11, 28, 16, 56, 9), 30), "solar noon %s vs NWS 16:56:09Z", formatIso (st.solarNoon).c_str());
        CHECK (near (st.civilDawn, unixFromUtc (2026, 11, 28, 11, 35, 43), 90) && near (st.astroDusk, unixFromUtc (2026, 11, 28, 23, 21, 31), 120), "civil dawn / astronomical dusk vs NWS");
        const auto noon = astro::sunPosition (lat, lon, st.solarNoon);
        CHECK (near (noon.azimuth, 180, 0.5) && near (noon.elevation, 90 - lat + noon.declination, 0.1), "noon: azimuth %.2f, elevation %.2f (decl %.2f)", noon.azimuth, noon.elevation, noon.declination);
        const auto sol = astro::sunPosition (0, 0, unixFromUtc (2024, 6, 20, 20, 51));
        CHECK (near (sol.declination, 23.44, 0.01), "June solstice 2024 declination %.3f", sol.declination);
        const auto eq = astro::sunPosition (0, 0, unixFromUtc (2024, 3, 20, 3, 6));
        CHECK (near (eq.declination, 0, 0.01), "March equinox 2024 declination %.4f", eq.declination);
        const auto sr = astro::sunPosition (lat, lon, st.sunrise);
        CHECK (near (sr.elevationGeometric, -0.833, 0.02) && sr.elevation > sr.elevationGeometric && sr.azimuth > 100 && sr.azimuth < 125, "at sunrise: geometric elevation %.3f (-0.833), refracted %.2f, azimuth %.1f", sr.elevationGeometric, sr.elevation, sr.azimuth);
        const auto polar = astro::sunTimes (78.2, 15.6, unixFromUtc (2026, 12, 21, 12));
        CHECK (polar.polarNight && polar.dayLength == 0, "Svalbard in December: polar night");
        const auto newMoon = astro::moonPhase (unixFromUtc (2024, 4, 8, 18, 21));
        const auto fullMoon = astro::moonPhase (unixFromUtc (2024, 4, 23, 23, 49));
        CHECK (newMoon.illumination < 0.005, "new moon 2024-04-08 18:21Z: illumination %.4f (%s)", newMoon.illumination, newMoon.name);
        CHECK (fullMoon.illumination > 0.995 && std::string (fullMoon.name) == "full moon", "full moon 2024-04-23 23:49Z: illumination %.4f", fullMoon.illumination);
        const auto fq = astro::moonPhase (unixFromUtc (2024, 4, 15, 19, 13));
        CHECK (near (fq.illumination, 0.5, 0.02) && fq.waxing, "first quarter 2024-04-15 19:13Z: illumination %.3f, waxing", fq.illumination);
        const double nm = astro::nextMoonPhase (unixFromUtc (2024, 4, 1), 0.0);
        CHECK (near (nm, unixFromUtc (2024, 4, 8, 18, 21), 3 * 3600), "next new moon after 2024-04-01: %s (true 18:21Z)", formatIso (nm).c_str());
        const double nf = astro::nextMoonPhase (unixFromUtc (2026, 11, 1), 0.5);
        CHECK (near (nf, unixFromUtc (2026, 11, 24, 14, 53), 3 * 3600), "full moon Nov 2026: %s (true 2026-11-24 14:53Z)", formatIso (nf).c_str());
    }

    std::printf ("meteorology\n");
    {
        CHECK (near (meteo::dewPoint (20, 50), 9.3, 0.1), "dew point 20 °C / 50 %% = %.2f (9.3)", meteo::dewPoint (20, 50));
        CHECK (near (meteo::relativeHumidity (20, meteo::dewPoint (20, 37)), 37, 1e-6), "RH <-> dew point round trip");
        CHECK (near (meteo::wetBulb (20, 50), 13.7, 0.1), "wet bulb 20 °C / 50 %% = %.2f (Stull: 13.7)", meteo::wetBulb (20, 50));
        CHECK (near (meteo::cToF (meteo::heatIndex (meteo::fToC (90), 70)), 106, 1.0), "heat index 90 °F / 70 %% = %.1f °F (NWS table 106)", meteo::cToF (meteo::heatIndex (meteo::fToC (90), 70)));
        CHECK (near (meteo::cToF (meteo::heatIndex (meteo::fToC (100), 40)), 109, 1.0), "heat index 100 °F / 40 %% = %.1f °F (NWS table 109)", meteo::cToF (meteo::heatIndex (meteo::fToC (100), 40)));
        CHECK (meteo::heatIndex (20, 90) == 20, "no heat index below 80 °F");
        CHECK (near (meteo::windChill (meteo::fToC (0), meteo::mphToMs (15)), meteo::fToC (-19), 0.6), "wind chill 0 °F, 15 mph = %.1f °F (NWS table -19)", meteo::cToF (meteo::windChill (meteo::fToC (0), meteo::mphToMs (15))));
        CHECK (meteo::windChill (15, 10) == 15, "no wind chill above 10 °C");
        CHECK (meteo::beaufort (0.2) == 0 && meteo::beaufort (10.8) == 6 && meteo::beaufort (33) == 12 && std::string (meteo::beaufortName (8)) == "gale", "Beaufort scale");
        CHECK (std::string (meteo::compass16 (0)) == "N" && std::string (meteo::compass16 (359)) == "N" && std::string (meteo::compass16 (225)) == "SW" && std::string (meteo::compass16 (100)) == "E", "compass points");
        CHECK (near (meteo::cloudBase (20, 12), 1000, 1e-9), "cloud base: 8 °C spread -> 1000 m");
        CHECK (near (meteo::potentialTemperatureK (20, 1000), 293.15, 1e-6) && meteo::thetaEK (20, 15, 1000) > 320, "potential and equivalent potential temperature");
        CHECK (near (meteo::airDensity (15, 0, 1013.25), 1.225, 0.002), "ISA air density %.4f", meteo::airDensity (15, 0, 1013.25));
        CHECK (std::string (meteo::stabilityFromCape (3000, -6)) == "very unstable" && std::string (meteo::stabilityFromCape (0, 5)) == "very stable", "stability summary");
        CHECK (std::string (meteo::pressureTendencyName (-2)) == "falling" && std::string (meteo::pressureTendencyName (0)) == "steady", "pressure tendency text");
        CHECK (std::string (meteo::wmoWeatherCode (95)) == "thunderstorm" && std::string (meteo::usAqiCategory (120)) == "unhealthy for sensitive groups", "code tables");
        std::string u;
        CHECK (near (meteo::toBaseUnit (36, "wmoUnit:km_h-1", u), 10, 1e-9) && u == "m/s" && near (meteo::toBaseUnit (101325, "wmoUnit:Pa", u), 1013.25, 1e-9) && u == "hPa"
               && near (meteo::toBaseUnit (1.5, "wmoUnit:km", u), 1500, 1e-9) && near (meteo::toBaseUnit (5, "wmoUnit:mm", u), 5, 0) && u == "mm", "NWS unit codes");
        CHECK (near (meteo::kIndex (15, 10, 5, 0, -15), 35, 1e-9) && near (meteo::totalTotals (15, 10, -15), 55, 1e-9), "K-index and Total Totals");
    }

    std::printf ("modulation sources\n");
    {
        const auto& src = modSources();
        std::set<std::string> keys;
        bool rangesOk = true, endsOk = true, nanOk = true, clampOk = true, midOk = true, idxOk = true;
        for (int i = 0; i < kNumModSources; ++i)
        {
            const auto& s = src[(size_t) i];
            keys.insert (s.key);
            rangesOk &= s.hi > s.lo && s.neutral >= 0 && s.neutral <= 1;
            endsOk &= std::abs (normaliseSource (i, s.lo) - 0.0f) < 1e-6 && std::abs (normaliseSource (i, s.hi) - 1.0f) < 1e-6;
            nanOk &= normaliseSource (i, kNaN) == s.neutral;
            clampOk &= normaliseSource (i, s.lo - 1e6) == 0.0f && normaliseSource (i, s.hi + 1e6) == 1.0f;
            const double mid = 0.5 * (s.lo + s.hi);
            const float m = normaliseSource (i, mid);
            if (s.curve == Curve::Linear) midOk &= std::abs (m - 0.5f) < 1e-6;
            else if (s.curve == Curve::Sqrt) midOk &= std::abs (m - (float) ((std::sqrt (0.51) - 0.1) / (std::sqrt (1.01) - 0.1))) < 1e-5;
            else midOk &= m > 0.5f;   // log: the arithmetic midpoint lies above the geometric one
            idxOk &= modSourceIndex (s.key) == i;
            std::printf ("         %2d %-11s %-26s %8g .. %-8g %-6s -> 0..1  e.g. %s\n", i, s.key, s.name, s.lo, s.hi, s.unit, formatSource (i, mid).c_str());
        }
        CHECK (kNumModSources >= 30 && kNumModSources <= 64, "%d sources", kNumModSources);
        CHECK (keys.size() == (size_t) kNumModSources && idxOk && modSourceIndex ("nope") == -1, "keys unique, index lookup");
        CHECK (rangesOk, "ranges sane");
        CHECK (endsOk, "lo -> 0, hi -> 1 for every source");
        CHECK (midOk, "midpoints follow each curve");
        CHECK (nanOk, "missing data -> the neutral value");
        CHECK (clampOk, "out of range clamps");

        // a synthetic two-day forecast
        ModData d; d.lat = 38.8951; d.lon = -77.0364;
        const double t0 = unixFromUtc (2026, 11, 29, 0);
        d[Var::WindDir].interp = Interp::Angle; d[Var::WeatherCode].interp = Interp::Step;
        for (int h = 0; h <= 48; ++h)
        {
            const double t = t0 + h * 3600.0;
            d[Var::Temp].add (t, 5 + 5 * std::sin (h * 2 * kPi / 24)); d[Var::Humidity].add (t, 70); d[Var::PressureMsl].add (t, 1015 - h * 0.5);
            d[Var::Wind].add (t, 5); d[Var::Gust].add (t, 12); d[Var::WindDir].add (t, h % 2 ? 350 : 10); d[Var::Cloud].add (t, 50);
            d[Var::Precip].add (t, h >= 30 && h < 36 ? 4.0 : 0.0); d[Var::Cape].add (t, 1500); d[Var::LiftedIndex].add (t, -3);
            d[Var::Visibility].add (t, 10000); d[Var::WeatherCode].add (t, h == 33 ? 95 : 3);
        }
        d.alerts.push_back ({ t0 + 30 * 3600.0, t0 + 40 * 3600.0, 0.75, "Wind Advisory" });
        const auto f = evaluateMods (d, t0 + 6.5 * 3600);
        bool allIn = true; for (auto v : f.norm) allIn &= v >= 0 && v <= 1 && std::isfinite (v);
        CHECK (allIn, "every normalised value in 0..1");
        CHECK (near (f.raw[kTemp], d[Var::Temp].at (t0 + 6.5 * 3600), 1e-9) && f.raw[kTemp] > 9.8 && f.raw[kTemp] <= 10.0 + 1e-9, "temperature between hours %.3f", f.raw[kTemp]);
        CHECK (near (f.raw[kDew], meteo::dewPoint (f.raw[kTemp], 70), 1e-9) && f.valid (kDew) && f.valid (kWetBulb) && f.valid (kCloudBase), "dew point / wet bulb / cloud base derived when absent");
        CHECK (near (f.raw[kPressureTrend], -1.5, 1e-6), "pressure tendency %.2f hPa / 3 h", f.raw[kPressureTrend]);
        CHECK (near (f.raw[kWindDir], 0, 1.0) || near (f.raw[kWindDir], 360, 1.0), "wind direction through north %.1f", f.raw[kWindDir]);
        CHECK (f.valid (kSunElevation) && f.valid (kMoonIllumination) && f.valid (kDaylight) && ! f.valid (kAqi) && f.norm[kAqi] == modSources()[kAqi].neutral, "sun / moon always, missing AQI -> neutral");
        CHECK (f.raw[kAlertCount] == 0 && evaluateMods (d, t0 + 31 * 3600).raw[kAlertCount] == 1 && evaluateMods (d, t0 + 31 * 3600).raw[kAlertSeverity] == 0.75, "alerts follow the evaluation time");
        CHECK (evaluateMods (d, t0 + 33 * 3600).raw[kThunder] >= 90 && evaluateMods (d, t0 + 33 * 3600).raw[kStorminess] > f.raw[kStorminess], "thunder and storminess rise in the storm hour");
        CHECK (near (evaluateMods (d, t0 + 6 * 3600).raw[kTempTrend], d[Var::Temp].at (t0 + 9 * 3600) - d[Var::Temp].at (t0 + 6 * 3600), 1e-9), "temperature trend = T(+3 h) - T");
        double maxD = 0, maxDay = 0; auto prev = evaluateMods (d, t0 + 4 * 3600);
        for (double t = t0 + 4 * 3600 + 60; t < t0 + 47 * 3600; t += 60)
        {
            const auto g = evaluateMods (d, t);
            for (int i : { (int) kTemp, (int) kPressure, (int) kWind, (int) kSunElevation, (int) kMoonIllumination, (int) kStorminess }) maxD = std::max (maxD, (double) std::abs (g.norm[(size_t) i] - prev.norm[(size_t) i]));
            maxDay = std::max (maxDay, (double) std::abs (g.norm[kDaylight] - prev.norm[kDaylight]));
            prev = g;
        }
        CHECK (maxD < 0.01 && maxDay < 0.05, "smooth over a minute-by-minute time lapse (max step %.4f; daylight through twilight %.4f)", maxD, maxDay);
        TimeControl tc; tc.mode = TimeControl::Mode::Lapse; tc.lapseHours = 48; tc.lapseSeconds = 60;
        CHECK (near (resolveTime (tc, 1000, 0.5), 1000 + 24 * 3600, 1e-6) && near (resolveTime (tc, 1000, 0.0), 1000, 1e-6), "time lapse position -> time");
        tc.lapsePingPong = true;
        CHECK (near (resolveTime (tc, 1000, 0.75), 1000 + 24 * 3600, 1e-6), "ping-pong lapse");
        tc.mode = TimeControl::Mode::Offset; tc.offsetHours = 500;
        CHECK (near (resolveTime (tc, 0), 168 * 3600, 1e-6), "offset clamps to +168 h");
        ModBank bank; bank.publish (f);
        CHECK (bank.get (kTemp) == f.norm[kTemp] && bank.valid (kTemp) && ! bank.valid (kAqi) && bank.version() == 1 && bank.get (-1) == 0 && bank.get (999) == 0, "bank publish / read");
        ModSmoother sm; sm.prepare (48000, 0.1); sm.process (bank, 256);
        CHECK (sm.value (kTemp) == f.norm[kTemp], "smoother primes to the first value");
        auto f2 = f; f2.norm[kTemp] = 0; f2.norm[kWindDir] = 0.02f; bank.publish (f2);
        auto f3 = f; f3.norm[kWindDir] = 0.98f; ModBank b3; b3.publish (f3); ModSmoother s3; s3.prepare (48000, 0.1); s3.process (b3, 256);
        b3.publish (f2); for (int k = 0; k < 10; ++k) s3.process (b3, 256);
        CHECK (s3.value (kWindDir) < 0.05f || s3.value (kWindDir) > 0.95f, "wind direction smooths the short way round (%.3f)", s3.value (kWindDir));
        for (int k = 0; k < 2000; ++k) sm.process (bank, 256);
        CHECK (std::abs (sm.value (kTemp)) < 1e-3, "smoother converges");
    }

    std::printf ("SAME decoder\n");
    {
        std::mt19937 rng (7);
        const std::string hdr = same::makeHeader ("WXR", "TOR", { "011001", "024031", "151009" }, "0045", "3341705", "KLWX/NWS");
        const auto h = same::parseHeader (hdr, unixFromUtc (2026, 11, 30, 18));
        CHECK (h.valid && h.originator == "WXR" && h.event == "TOR" && h.eventName == "Tornado Warning" && h.eventLevel == std::string ("warning"), "parse: %s", hdr.c_str());
        CHECK (h.areas.size() == 3 && h.areas[0].state == 11 && h.areas[0].county == 1 && h.areas[2].part == 1 && h.areas[2].state == 51 && h.areas[2].text.find ("northwest") == 0, "areas: %s | %s | %s", h.areas[0].text.c_str(), h.areas[1].text.c_str(), h.areas[2].text.c_str());
        CHECK (h.purgeMinutes == 45 && h.julianDay == 334 && h.hour == 17 && h.minute == 5 && h.stationId == "KLWX/NWS", "purge / issue / station: %s", h.issuedText.c_str());
        CHECK (h.issued == unixFromUtc (2026, 11, 30, 17, 5) && h.expires == h.issued + 45 * 60, "issue time resolves to 2026-11-30 17:05Z");
        const auto hl = same::parseHeader (hdr, kNaN, [] (const std::string& c) { return c == "011001" ? std::string ("District of Columbia, DC") : std::string(); });
        CHECK (hl.areas[0].text == "District of Columbia, DC", "county lookup");
        CHECK (! same::parseHeader ("ZCZC-WXR-TOR-01100+0045-3341705-KLWX/NWS-").valid && ! same::parseHeader ("ZCZC-WXR-TOR-011001-3341705-KLWX/NWS-").valid
               && ! same::parseHeader ("ZCZC-WXR-TOR-011001+0045-3991705-KLWX/NWS-").valid && ! same::parseHeader ("NNNN").valid && ! same::parseHeader ("").valid, "rejects malformed headers");
        const auto rwt = same::parseHeader ("ZCZC-WXR-RWT-024000+0015-3341705-KLWX/NWS-");
        CHECK (rwt.valid && rwt.eventLevel == std::string ("test") && rwt.areas[0].text == "all of Maryland", "weekly test, whole state");

        struct Case { double fs, snrDb, baud, phase, amp; const char* what; };
        for (const Case c : { Case { 22050, 99, 1.0, 0.0, 0.5, "22.05 kHz clean" }, Case { 48000, 12, 1.0, 1.3, 0.3, "48 kHz, 12 dB SNR, phase offset" },
                              Case { 44100, 8, 1.004, 2.2, 0.2, "44.1 kHz, 8 dB SNR, +0.4 % baud" }, Case { 24000, 10, 0.996, 4.0, 0.7, "24 kHz, 10 dB SNR, -0.4 % baud" },
                              Case { 16000, 10, 1.0, 0.5, 0.4, "16 kHz, 10 dB SNR" } })
        {
            std::vector<float> x ((size_t) (c.fs * 1.37), 0.0f);    // a non-integer lead-in
            auto burst = same::synthesise (hdr, c.fs, 3, c.amp, c.baud, c.phase);
            x.insert (x.end(), burst.begin(), burst.end());
            auto eom = same::synthesise ("NNNN", c.fs, 3, c.amp, c.baud, c.phase + 1);
            x.insert (x.end(), (size_t) (c.fs * 2), 0.0f);
            x.insert (x.end(), eom.begin(), eom.end());
            std::normal_distribution<float> n (0, (float) (c.amp / std::sqrt (2.0) / std::pow (10.0, c.snrDb / 20)));
            for (auto& v : x) v += c.snrDb < 90 ? n (rng) : 0.0f;
            const auto ev = decode (x, c.fs, rng);
            int heads = 0, eoms = 0, bursts = 0; bool exact = false;
            for (auto& e : ev)
            {
                if (e.kind == same::Event::Kind::Header) { ++heads; bursts = e.bursts; exact = e.header.valid && e.header.raw == hdr; }
                if (e.kind == same::Event::Kind::EndOfMessage) ++eoms;
            }
            CHECK (heads == 1 && exact && bursts == 3 && eoms == 1, "%s: %d header (%d/3 bursts, %s), %d EOM", c.what, heads, bursts, exact ? "exact" : "WRONG", eoms);
        }
        // one burst corrupted: the vote repairs it
        {
            const double fs = 22050;
            std::string bad = hdr; bad[12] = 'X'; bad[20] = '9';
            auto a = same::synthesise (hdr, fs, 1), b = same::synthesise (bad, fs, 1), c2 = same::synthesise (hdr, fs, 1);
            std::vector<float> x; for (auto* v : { &a, &b, &c2 }) x.insert (x.end(), v->begin(), v->end());
            const auto ev = decode (x, fs, rng);
            CHECK (ev.size() == 1 && ev[0].header.valid && ev[0].header.raw == hdr && ev[0].burstTexts.size() == 3 && ev[0].burstTexts[1] == bad, "2-of-3 vote repairs a corrupted burst");
            const auto m = same::majorityVote ({ "ABCD", "ABXD", "QBCD" });
            CHECK (m == "ABCD", "majority vote per character");
        }
        // a single burst still decodes
        {
            const double fs = 22050;
            auto x = same::synthesise (hdr, fs, 1);
            const auto ev = decode (x, fs, rng);
            CHECK (ev.size() == 1 && ev[0].bursts == 1 && ev[0].header.valid, "a lone burst decodes (1/3)");
        }
        // noise only: nothing
        {
            const double fs = 22050;
            std::vector<float> x ((size_t) (fs * 120));
            std::normal_distribution<float> n (0, 0.2f);
            for (auto& v : x) v = n (rng);
            for (size_t i = 0; i < x.size(); ++i) x[i] += 0.2f * (float) std::sin (2 * kPi * 1800 * (double) i / fs) * (float) (0.5 + 0.5 * std::sin ((double) i / fs * 3));
            const auto ev = decode (x, fs, rng);
            CHECK (ev.empty(), "two minutes of noise + a warbling tone: no false events (%zu)", ev.size());
        }
    }

    std::printf ("1050 Hz alarm\n");
    {
        std::mt19937 rng (3);
        for (double fs : { 22050.0, 48000.0 })
        {
            std::vector<float> x ((size_t) (fs * 1.0), 0.0f);
            for (int i = 0; i < (int) (fs * 8.0); ++i) x.push_back (0.4f * (float) std::sin (2 * kPi * 1050 * i / fs + 0.3));
            x.insert (x.end(), (size_t) (fs * 2), 0.0f);
            std::normal_distribution<float> n (0, 0.02f);
            for (auto& v : x) v += n (rng);
            same::AlarmToneDetector d; d.prepare (fs);
            std::vector<same::AlarmToneDetector::Tone> tones;
            for (size_t p = 0; p < x.size(); p += 777) d.process (x.data() + p, (int) std::min<size_t> (777, x.size() - p), tones);
            CHECK (tones.size() == 1 && near (tones[0].duration, 8.0, 0.12) && near (tones[0].start, 1.0, 0.12) && near (tones[0].levelDb, 20 * std::log10 (0.4), 1.0),
                   "%.0f Hz: 8 s tone -> %zu tone(s), %.2f s from %.2f s, %.1f dBFS", fs, tones.size(), tones.empty() ? 0 : tones[0].duration, tones.empty() ? 0 : tones[0].start, tones.empty() ? 0 : tones[0].levelDb);
        }
        {
            const double fs = 22050;
            std::vector<float> x;
            for (int i = 0; i < (int) (fs * 0.5); ++i) x.push_back (0.4f * (float) std::sin (2 * kPi * 1050 * i / fs));
            x.insert (x.end(), (size_t) fs, 0.0f);
            for (int i = 0; i < (int) (fs * 5); ++i)   // "speech-like": a 1050 Hz partial among others
                x.push_back ((float) (0.1 * std::sin (2 * kPi * 1050 * i / fs) + 0.2 * std::sin (2 * kPi * 300 * i / fs) + 0.15 * std::sin (2 * kPi * 600 * i / fs) + 0.1 * std::sin (2 * kPi * 2400 * i / fs)));
            x.insert (x.end(), (size_t) fs, 0.0f);
            same::AlarmToneDetector d; d.prepare (fs);
            std::vector<same::AlarmToneDetector::Tone> tones;
            d.process (x.data(), (int) x.size(), tones);
            CHECK (tones.empty(), "a 0.5 s blip and a 1050 Hz partial inside a chord are not alarms");
        }
        {   // the whole sequence through the Decoder: headers, alarm, EOM
            const double fs = 22050;
            std::mt19937 r2 (11);
            const std::string hdr = same::makeHeader ("WXR", "SVR", { "011001" }, "0100", "3341830", "KLWX/NWS");
            auto x = same::synthesise (hdr, fs, 3, 0.4);
            for (int i = 0; i < (int) (fs * 9); ++i) x.push_back (0.4f * (float) std::sin (2 * kPi * 1050 * i / fs));
            x.insert (x.end(), (size_t) (fs * 3), 0.0f);
            auto e = same::synthesise ("NNNN", fs, 3, 0.4); x.insert (x.end(), e.begin(), e.end());
            const auto ev = decode (x, fs, r2);
            CHECK (ev.size() == 3 && ev[0].kind == same::Event::Kind::Header && ev[1].kind == same::Event::Kind::AlarmTone && ev[2].kind == same::Event::Kind::EndOfMessage
                   && near (ev[1].toneSeconds, 9, 0.15), "header -> 9 s alarm -> EOM, in order (%zu events)", ev.size());
            for (auto& v : ev) std::printf ("         %s\n", v.summary().c_str());
        }
    }

    std::printf (fails ? "\nWeatherCheck: %d FAILED\n" : "\nWeatherCheck: all passed\n", fails);
    return fails ? 1 : 0;
}
