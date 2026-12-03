// WeatherTest: the JUCE side of the weather backend.
//  offline (always): every saved API response in tests/data/weather parses with sane values (and truncated /
//    garbage copies of them parse without crashing); the service builds a full snapshot from a cache folder with
//    the network off; the wxradio.us page and the NWS transmitter list parse and place the relays; the adaptive
//    resampler holds a drifting FIFO without underruns; the MP3 stream path end to end against a local HTTP server
//    (Icecast-style, ICY metadata): the 1 kHz tone arrives at the host rate, reconnects after the server drops,
//    SAME headers + the 1050 Hz alarm + NNNN decode through MP3, NWS-recording (file) mode replays, and destroying
//    the radio mid-stream / mid-connect returns within 2 s.
//  live (NS_WEATHER_LIVE=1): fetch every source for Washington DC and play 10 s of the nearest NWR relay.
#include <juce_core/juce_core.h>
#include "weather/Weather.h"
#include "weather/WeatherRadio.h"
#include "TestDir.h"
#include <csignal>
#include <cstdio>
#include <random>
#include <set>
using namespace ns::weather;
static int fails = 0;
#define CHECK(c, ...) do { std::printf ((c) ? "  ok   " : "  FAIL "); std::printf (__VA_ARGS__); std::printf ("\n"); std::fflush (stdout); if (! (c)) ++fails; } while (0)

#ifndef NS_WEATHER_DATA_DIR
 #define NS_WEATHER_DATA_DIR "tests/data/weather"
#endif

static std::string sample (const char* name)
{
    std::string s;
    if (! net::readFile (juce::File (NS_WEATHER_DATA_DIR).getChildFile (name), s)) std::printf ("  (missing sample %s)\n", name);
    return s;
}
static bool inRange (double v, double lo, double hi) { return std::isfinite (v) && v >= lo && v <= hi; }
static double secondsSince (std::chrono::steady_clock::time_point t0) { return std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count(); }

//==============================================================================
/** a tiny Icecast-like server: loops an MP3 at its bitrate with ICY metadata, drops after N seconds */
class TestServer : public juce::Thread
{
public:
    struct Options { std::string mp3; int metaInt = 8000; double bytesPerSecond = 4000; double dropAfter = 1e9; bool blackHole = false; bool once = false; };
    explicit TestServer (Options o) : juce::Thread ("test icecast"), opt (std::move (o)) {}
    ~TestServer() override { stop(); }
    bool start()
    {
        if (! listener.createListener (0, "127.0.0.1")) return false;
        port = listener.getBoundPort();
        startThread();
        return port > 0;
    }
    void stop() { signalThreadShouldExit(); listener.close(); stopThread (4000); }
    std::string url (const char* path = "/stream") const { return "http://127.0.0.1:" + std::to_string (port) + path; }
    std::atomic<int> connections { 0 };   // HTTP requests served
    std::string lastRequest() const { const std::lock_guard<std::mutex> l (m); return request; }

    void run() override
    {
        while (! threadShouldExit())
        {
            std::unique_ptr<juce::StreamingSocket> c (listener.waitForNextConnection());
            if (c == nullptr) break;
            serve (*c);
        }
    }

private:
    void serve (juce::StreamingSocket& c)
    {
        std::string req; char b[1024];
        const auto t0 = std::chrono::steady_clock::now();
        while (req.find ("\r\n\r\n") == std::string::npos && secondsSince (t0) < 3 && ! threadShouldExit())
        {
            if (c.waitUntilReady (true, 100) <= 0) continue;
            const int n = c.read (b, sizeof (b), false);
            if (n <= 0) return;
            req.append (b, (size_t) n);
        }
        if (req.find ("\r\n\r\n") == std::string::npos) return;    // e.g. the Linux reachability probe: no request
        ++connections;
        { const std::lock_guard<std::mutex> l (m); request = req; }
        if (opt.blackHole) { while (! threadShouldExit() && secondsSince (t0) < opt.dropAfter) juce::Thread::sleep (20); return; }
        const bool wantMeta = juce::String (req).containsIgnoreCase ("Icy-MetaData: 1") && ! opt.once;
        std::string h = "HTTP/1.0 200 OK\r\nContent-Type: audio/mpeg\r\nServer: neurosonde-test\r\nicy-name: Neurosonde test\r\nicy-description: a 1 kHz tone\r\nicy-genre: Weather Radio\r\nicy-br: 32\r\n";
        if (wantMeta) h += "icy-metaint: " + std::to_string (opt.metaInt) + "\r\n";
        if (opt.once) h += "Content-Length: " + std::to_string (opt.mp3.size()) + "\r\n";
        h += "\r\n";
        if (c.write (h.data(), (int) h.size()) != (int) h.size()) return;
        size_t pos = 0; int64_t audioSent = 0, untilMeta = opt.metaInt; int titles = 0;
        const auto start = std::chrono::steady_clock::now();
        const double burst = 2.0 * opt.bytesPerSecond;      // Icecast-style burst on connect
        while (! threadShouldExit())
        {
            const double el = secondsSince (start);
            if (el > opt.dropAfter) return;
            if (opt.once && pos >= opt.mp3.size()) { juce::Thread::sleep (200); return; }
            const double allowed = burst + el * opt.bytesPerSecond;
            if ((double) audioSent >= allowed) { juce::Thread::sleep (10); continue; }
            int n = (int) std::min<double> (512, allowed - (double) audioSent);
            if (wantMeta) n = (int) std::min<int64_t> (n, untilMeta);
            std::string chunk;
            for (int i = 0; i < n; ++i) { chunk += opt.mp3[pos]; if (++pos >= opt.mp3.size()) { if (opt.once) break; pos = 0; } }
            audioSent += (int64_t) chunk.size();
            if (wantMeta)
            {
                untilMeta -= (int64_t) chunk.size();
                if (untilMeta == 0)
                {
                    std::string md = "StreamTitle='Test " + std::to_string (++titles) + "';";
                    while (md.size() % 16) md += '\0';
                    chunk += (char) (md.size() / 16); chunk += md;
                    untilMeta = opt.metaInt;
                }
            }
            if (c.write (chunk.data(), (int) chunk.size()) != (int) chunk.size()) return;
        }
    }
    Options opt;
    juce::StreamingSocket listener;
    int port = 0;
    mutable std::mutex m;
    std::string request;
};

/** a host-like audio thread pulling from the radio in real time */
struct Puller
{
    WeatherRadio& radio; double sr; int block;
    std::vector<float> out; std::atomic<bool> stopFlag { false }; std::atomic<int64_t> got { 0 };
    std::thread t;
    Puller (WeatherRadio& r, double rate, int blk, double maxSeconds) : radio (r), sr (rate), block (blk) { out.reserve ((size_t) (rate * maxSeconds) + 4096); }
    void start()
    {
        radio.prepare (sr, block);
        t = std::thread ([this]
        {
            std::vector<float> L ((size_t) block), R ((size_t) block);
            auto next = std::chrono::steady_clock::now();
            while (! stopFlag.load() && out.size() + (size_t) block <= out.capacity())
            {
                got += radio.render (L.data(), R.data(), block);
                out.insert (out.end(), L.begin(), L.end());
                next += std::chrono::microseconds ((int64_t) (1e6 * block / sr));
                std::this_thread::sleep_until (next);
            }
        });
    }
    void stop() { stopFlag = true; if (t.joinable()) t.join(); }
    ~Puller() { stop(); }
};

/** dominant frequency of the loud 0.25 s windows of x (median of zero-crossing estimates) and their RMS */
static void toneOf (const std::vector<float>& x, double sr, size_t from, size_t to, double& freq, double& rmsDb)
{
    std::vector<double> fs, rs;
    const size_t w = (size_t) (sr / 4);
    for (size_t a = from; a + w <= std::min (to, x.size()); a += w)
    {
        double e = 0; int zc = 0; double first = -1, last = -1;
        for (size_t i = a; i < a + w; ++i)
        {
            e += x[i] * x[i];
            if (i > a && x[i - 1] < 0 && x[i] >= 0)
            {
                const double tz = (double) (i - 1) + x[i - 1] / (x[i - 1] - x[i]);
                if (first < 0) first = tz; else ++zc;
                last = tz;
            }
        }
        const double rms = std::sqrt (e / (double) w);
        if (rms > 0.05 && zc > 10) { fs.push_back (zc * sr / (last - first)); rs.push_back (rms); }
        if (std::getenv ("NS_WEATHER_VERBOSE")) std::printf ("         window %.2f s: rms %.3f, %d crossings, %.1f Hz\n", (double) a / sr, rms, zc, zc > 0 ? zc * sr / (last - first) : 0.0);
    }
    if (fs.empty()) { freq = 0; rmsDb = -120; return; }
    // only windows that are tone all the way through (the test signal has tone / silence edges and reconnect splices)
    const double top = *std::max_element (rs.begin(), rs.end());
    std::vector<double> f2, r2;
    for (size_t i = 0; i < fs.size(); ++i) if (rs[i] > 0.92 * top) { f2.push_back (fs[i]); r2.push_back (rs[i]); }
    std::sort (f2.begin(), f2.end()); std::sort (r2.begin(), r2.end());
    freq = f2[f2.size() / 2]; rmsDb = 20 * std::log10 (r2[r2.size() / 2]);
}

//==============================================================================
static void offlineParsing()
{
    std::printf ("NWS samples (Washington DC 38.8951,-77.0364)\n");
    const auto pt = parseNwsPoint (sample ("nws_points.json"));
    CHECK (pt.valid && pt.office == "LWX" && pt.gridId == "LWX" && pt.gridX == 97 && pt.gridY == 71 && pt.forecastZone == "DCZ001" && pt.county == "DCC001"
           && pt.timeZone == "America/New_York" && pt.radarStation == "KLWX", "point: %s %d,%d zone %s county %s radar %s", pt.gridId.c_str(), pt.gridX, pt.gridY, pt.forecastZone.c_str(), pt.county.c_str(), pt.radarStation.c_str());
    CHECK (pt.city == "Washington" && pt.state == "DC" && pt.nwrTransmitter == "WNG736" && pt.nwrSameCode == "011001" && ! pt.nwrAreaBroadcastUrl.empty(), "relative location %s, %s; NWR %s SAME %s", pt.city.c_str(), pt.state.c_str(), pt.nwrTransmitter.c_str(), pt.nwrSameCode.c_str());
    CHECK (std::isfinite (pt.sunrise) && pt.sunset - pt.sunrise > 9 * 3600 && pt.sunset - pt.sunrise < 10 * 3600 && pt.astroBegin < pt.nauticalBegin && pt.nauticalBegin < pt.civilBegin && pt.civilBegin < pt.sunrise,
           "astronomical data: day %.2f h, twilights ordered", (pt.sunset - pt.sunrise) / 3600);
    const auto fc = parseNwsForecast (sample ("nws_forecast.json"));
    bool fcOk = fc.periods.size() >= 10;
    for (auto& p : fc.periods) fcOk &= inRange (p.tempC, -50, 55) && p.end > p.start && ! p.name.empty() && ! p.shortForecast.empty() && ! p.detailedForecast.empty();
    CHECK (fc.valid && fcOk && std::isfinite (fc.updated) && std::isfinite (fc.elevation), "forecast: %zu periods, \"%s: %s\" %.1f °C, wind %s %s (%.1f m/s)", fc.periods.size(),
           fc.periods[0].name.c_str(), fc.periods[0].shortForecast.c_str(), fc.periods[0].tempC, fc.periods[0].windDirection.c_str(), fc.periods[0].windSpeed.c_str(), fc.periods[0].windMs);
    const auto hr = parseNwsForecast (sample ("nws_hourly.json"));
    bool hrOk = hr.periods.size() >= 100;
    for (auto& p : hr.periods) hrOk &= inRange (p.tempC, -50, 55) && inRange (p.dewC, -60, 40) && inRange (p.rh, 0, 100) && inRange (p.pop, 0, 100) && std::abs (p.end - p.start - 3600) < 1;
    CHECK (hr.valid && hrOk, "hourly forecast: %zu one-hour periods with temperature, dew point, RH, PoP", hr.periods.size());

    const auto g = parseNwsGrid (sample ("nws_grid.json"));
    static const char* layers[] = { "temperature", "dewpoint", "maxTemperature", "minTemperature", "relativeHumidity", "apparentTemperature", "heatIndex", "windChill",
        "skyCover", "windDirection", "windSpeed", "windGust", "probabilityOfPrecipitation", "quantitativePrecipitation", "iceAccumulation", "snowfallAmount", "snowLevel",
        "ceilingHeight", "visibility", "transportWindSpeed", "transportWindDirection", "mixingHeight", "hainesIndex", "lightningActivityLevel", "twentyFootWindSpeed",
        "twentyFootWindDirection", "waveHeight", "wavePeriod", "waveDirection", "primarySwellHeight", "primarySwellDirection", "secondarySwellHeight", "grasslandFireDangerIndex",
        "wetBulbGlobeTemperature", "davisStabilityIndex", "atmosphericDispersionIndex", "lowVisibilityOccurrenceRiskIndex", "stability", "redFlagThreatIndex", "probabilityOfThunder" };
    std::string missing;
    for (auto* k : layers) if (! g.layer (k)) missing += std::string (k) + " ";
    CHECK (g.valid && missing.empty() && g.layers.size() >= 50, "grid: %zu numeric layers, all named layers present%s%s", g.layers.size(), missing.empty() ? "" : "; missing: ", missing.c_str());
    const auto* T = g.layer ("temperature");
    bool tOk = T && T->hourly.size() >= 140 && T->unit == "°C";
    for (auto& p : T->hourly.pts) tOk &= inRange (p.v, -40, 45);
    CHECK (tOk, "temperature: %zu intervals -> %zu hourly values (°C), %s .. %s", T->intervals.size(), T->hourly.size(), formatIso (T->hourly.firstTime()).c_str(), formatIso (T->hourly.lastTime()).c_str());
    const auto* ws = g.layer ("windSpeed");
    const auto* wd = g.layer ("windDirection");
    const auto* qpf = g.layer ("quantitativePrecipitation");
    const auto* ceil = g.layer ("ceilingHeight");
    CHECK (ws && ws->unit == "m/s" && ws->hourly.size() > 100 && ws->hourly.range().second < 40 && wd && wd->hourly.interp == Interp::Angle && inRange (wd->hourly.range().second, 0, 360),
           "wind: km/h -> m/s (max %.1f), direction interpolates as an angle", ws->hourly.range().second);
    CHECK (qpf && qpf->unit == "mm" && qpf->hourly.unit == "mm/h" && qpf->hourly.size() >= 60 && ceil && (ceil->intervals.empty() || ceil->unit == "m") && g.layer ("mixingHeight")->unit == "m", "QPF amounts -> mm/h (max %.2f), heights in m", qpf->hourly.range().second);
    double sumIv = 0, sumH = 0;
    for (auto& iv : qpf->intervals) if (std::isfinite (iv.value)) sumIv += iv.value;
    for (auto& p : qpf->hourly.pts) sumH += p.v;
    CHECK (std::abs (sumIv - sumH) < 0.01 * std::max (1.0, sumIv), "QPF total preserved by the hourly expansion (%.2f mm vs %.2f mm)", sumIv, sumH);
    CHECK (! g.weather.empty() && ! g.weather[0].weather.empty() && std::isfinite (g.updated) && std::isfinite (g.elevation), "grid weather: %zu entries (e.g. %s %s %s)", g.weather.size(),
           g.weather[0].coverage.c_str(), g.weather[0].intensity.c_str(), g.weather[0].weather.c_str());

    const auto stations = parseNwsStations (sample ("nws_stations.json"), 38.8951, -77.0364);
    bool sorted = true; for (size_t i = 1; i < stations.size(); ++i) sorted &= stations[i].distanceKm >= stations[i - 1].distanceKm;
    CHECK (stations.size() >= 20 && sorted && stations[0].distanceKm < 20 && inRange (stations[0].lat, 38, 40), "stations: %zu, nearest %s %s at %.1f km bearing %.0f°", stations.size(),
           stations[0].id.c_str(), stations[0].name.c_str(), stations[0].distanceKm, stations[0].bearing);
    const auto ob = parseNwsObservation (sample ("nws_obs_latest.json"));
    CHECK (ob.valid && ob.stationId == "KDCA" && inRange (ob.tempC, -40, 45) && inRange (ob.dewC, -50, 35) && inRange (ob.pressureHpa, 950, 1060) && inRange (ob.windMs, 0, 60)
           && inRange (ob.rh, 0, 100) && inRange (ob.visibilityM, 0, 100000) && ! ob.qc.empty(),
           "latest obs %s %s: %.1f °C, dew %.1f, %.1f hPa, wind %.0f° %.1f m/s, RH %.0f %%, vis %.0f m, %zu QC flags", ob.stationId.c_str(), formatIso (ob.time).c_str(), ob.tempC, ob.dewC,
           ob.pressureHpa, ob.windDir, ob.windMs, ob.rh, ob.visibilityM, ob.qc.size());
    const auto hist = parseNwsObservations (sample ("nws_obs_history.json"));
    int metars = 0, clouds = 0; bool hsorted = true;
    for (size_t i = 0; i < hist.size(); ++i) { metars += ! hist[i].rawMessage.empty(); clouds += ! hist[i].clouds.empty(); if (i) hsorted &= hist[i].time > hist[i - 1].time; }
    std::string aMetar; for (auto& o : hist) if (! o.rawMessage.empty()) aMetar = o.rawMessage;
    CHECK (hist.size() >= 40 && hsorted && metars > 0 && clouds > 0, "history: %zu obs oldest first, %d with METAR (\"%s\"), %d with cloud layers", hist.size(), metars, aMetar.c_str(), clouds);
    const auto obsSeries = observedSeries (hist);
    CHECK (obsSeries.at ("temp").size() >= 40 && obsSeries.at ("station_pressure").size() >= 40, "observed series for plots (temp %zu, station pressure %zu)", obsSeries.at ("temp").size(), obsSeries.at ("station_pressure").size());

    double upd = 0; std::string title;
    const auto alerts = parseNwsAlerts (sample ("nws_alerts.json"), &upd, &title);
    bool alOk = alerts.size() >= 2;
    for (auto& a : alerts) alOk &= ! a.event.empty() && ! a.headline.empty() && ! a.description.empty() && ! a.same.empty() && ! a.ugc.empty() && ! a.vtec.empty() && a.vtec[0].valid
                                   && std::isfinite (a.sent) && std::isfinite (a.expires) && ! a.senderName.empty() && ! a.areaDesc.empty() && a.severityLevel > 0;
    CHECK (alOk && std::isfinite (upd) && ! title.empty(), "alerts: %zu (\"%s\")", alerts.size(), title.c_str());
    for (auto& a : alerts)
        std::printf ("         %s — %s/%s/%s, %s; SAME %s; VTEC %s = %s %s %s #%d, ends %s; SAME event %s, NWS code %s\n", a.event.c_str(), a.severity.c_str(), a.urgency.c_str(), a.certainty.c_str(),
                     a.senderName.c_str(), a.same[0].c_str(), a.vtec[0].raw.c_str(), a.vtec[0].phenomenaName.c_str(), a.vtec[0].significanceName.c_str(), a.vtec[0].actionName.c_str(),
                     a.vtec[0].etn, formatIso (a.vtec[0].end).c_str(), a.eventCodeSame.c_str(), a.eventCodeNws.c_str());
    // the fixture is a state-wide list (Oregon, 2026-11-29): the new High Wind Warning from KPQR
    const auto wind = std::find_if (alerts.begin(), alerts.end(), [] (const Alert& a) { return a.event == "High Wind Warning" && ! a.vtec.empty() && a.vtec[0].action == "NEW"; });
    CHECK (wind != alerts.end() && wind->vtec[0].phenomena == "HW" && wind->vtec[0].significance == "W" && wind->vtec[0].office == "KPQR" && wind->vtec[0].etn == 4
           && wind->vtec[0].begin == unixFromUtc (2026, 11, 30, 9) && wind->vtec[0].end == unixFromUtc (2026, 11, 30, 21) && wind->onset == unixFromUtc (2026, 11, 30, 9)
           && alerts[0].severityLevel >= alerts.back().severityLevel, "VTEC times decode; most severe first");
    CHECK (parseNwsAlerts (sample ("nws_alerts_point_empty.json")).empty(), "no alerts at the point -> empty list");

    const auto afdUrl = parseProductListLatest (sample ("nws_afd_list.json"));
    const auto afd = parseNwsProduct (sample ("nws_afd.json"));
    std::string secs; for (auto& s : afd.sections) secs += s.title + " | ";
    CHECK (afdUrl.find ("https://api.weather.gov/products/") == 0 && afd.valid && afd.code == "AFD" && afd.office == "KLWX" && afd.text.find ("Area Forecast Discussion") != std::string::npos
           && afd.sections.size() >= 3, "AFD %s issued %s, %zu chars, sections: %s", afd.id.substr (0, 8).c_str(), formatIso (afd.issued).c_str(), afd.text.size(), secs.c_str());
    const auto nwr = parseNwrSsml (sample ("nws_nwr.xml"));
    CHECK (nwr.valid && nwr.frequency == "162.450" && nwr.stationId == "WNG736" && nwr.sameLocations.size() == 9 && nwr.requesterSameCode == "011001" && nwr.paragraphs.size() >= 5,
           "NWR broadcast text: %s %s MHz, %zu SAME areas, %zu paragraphs (\"%s\")", nwr.stationId.c_str(), nwr.frequency.c_str(), nwr.sameLocations.size(), nwr.paragraphs.size(), nwr.paragraphs[0].substr (0, 60).c_str());
    CHECK (parseNwrSsml (sample ("nws_nwr_point.xml")).valid, "point broadcast text parses");

    std::printf ("Open-Meteo samples\n");
    const auto om = parseOpenMeteo (sample ("om_forecast.json"));
    std::string missingVars;
    for (auto& k : omHourlyVars()) if (! om.h (k) || om.h (k)->size() < 150) missingVars += k + " ";
    CHECK (om.valid && missingVars.empty(), "forecast: %zu hourly series, every requested variable present%s%s", om.hourly.size(), missingVars.empty() ? "" : "; missing ", missingVars.c_str());
    CHECK (om.timezone == "America/New_York" && om.utcOffset == -18000 && inRange (om.lat, 38.6, 39.2) && inRange (om.elevation, -10, 100), "time zone %s (%s), elevation %.0f m", om.timezone.c_str(), om.timezoneAbbrev.c_str(), om.elevation);
    CHECK (inRange (om.cur ("temperature_2m"), -40, 45) && inRange (om.cur ("pressure_msl"), 950, 1060) && inRange (om.cur ("relative_humidity_2m"), 0, 100) && om.currentInterval == 900
           && om.currentUnits.at ("temperature_2m") == "°C" && om.currentUnits.at ("wind_speed_10m") == "m/s", "current: %.1f °C, %.1f hPa, RH %.0f %%, wind %.1f m/s, code %.0f (%s)",
           om.cur ("temperature_2m"), om.cur ("pressure_msl"), om.cur ("relative_humidity_2m"), om.cur ("wind_speed_10m"), om.cur ("weather_code"), meteo::wmoWeatherCode ((int) om.cur ("weather_code")));
    CHECK (om.minutely15.size() >= 15 && om.minutely15.at ("temperature_2m").size() >= 600, "15-minutely: %zu series, %zu samples", om.minutely15.size(), om.minutely15.at ("temperature_2m").size());
    bool sane = true;
    sane &= inRange (om.h ("temperature_850hPa")->range().first, -40, 30) && inRange (om.h ("geopotential_height_500hPa")->range().first, 4800, 6000);
    sane &= inRange (om.h ("cape")->range().second, 0, 6000) && inRange (om.h ("soil_moisture_0_to_1cm")->range().second, 0, 1) && inRange (om.h ("uv_index")->range().second, 0, 15);
    sane &= inRange (om.h ("cloud_cover_low")->range().second, 0, 100) && inRange (om.h ("boundary_layer_height")->range().second, 0, 5000) && inRange (om.h ("direct_normal_irradiance")->range().second, 0, 1400);
    CHECK (sane, "pressure-level, convective, soil, radiation and boundary-layer values in range");
    const auto& dsr = om.daily.at ("sunrise");
    const double t28 = unixFromUtc (2026, 11, 28, 17);
    size_t di = 0; for (size_t i = 0; i < om.dailyTime.size(); ++i) if (std::abs (om.dailyTime[i] + 43200 - t28) < 43200) di = i;
    const auto st = astro::sunTimes (38.8951, -77.0364, t28);
    CHECK (om.dailyTime.size() >= 7 && std::abs (dsr[di] - st.sunrise) < 120, "daily: %zu days; Open-Meteo sunrise %s vs computed %s", om.dailyTime.size(), formatIso (dsr[di]).c_str(), formatIso (st.sunrise).c_str());
    const auto air = parseOpenMeteo (sample ("om_air.json"));
    CHECK (air.valid && inRange (air.cur ("us_aqi"), 0, 500) && inRange (air.cur ("pm2_5"), 0, 1000) && air.h ("pm2_5") && air.h ("pm2_5")->size() > 100 && air.h ("us_aqi"),
           "air quality: US AQI %.0f (%s), PM2.5 %.1f µg/m³, O3 %.0f, NO2 %.1f", air.cur ("us_aqi"), meteo::usAqiCategory (air.cur ("us_aqi")), air.cur ("pm2_5"), air.cur ("ozone"), air.cur ("nitrogen_dioxide"));
    const auto inland = parseOpenMeteo (sample ("om_marine.json"));
    CHECK (inland.valid && ! marineHasData (inland), "marine at Washington DC: no waves inland -> not applicable");
    const auto marine = parseOpenMeteo (sample ("om_marine_coastal.json"));
    CHECK (marine.valid && marineHasData (marine) && inRange (marine.cur ("wave_height"), 0, 20) && inRange (marine.cur ("wave_period"), 0, 30), "marine (coastal sample, Ocean City MD): waves %.2f m from %.0f°, %.1f s",
           marine.cur ("wave_height"), marine.cur ("wave_direction"), marine.cur ("wave_period"));
    const auto err = parseOpenMeteo ("{\"error\":true,\"reason\":\"Cannot initialize WeatherVariable from invalid String value nope\"}");
    CHECK (! err.valid && err.error.find ("invalid String") != std::string::npos, "an Open-Meteo error is reported: %s", err.error.c_str());
    const auto geo = parseGeocoding (sample ("om_geocoding.json"));
    CHECK (geo.size() >= 5 && geo[0].name == "Washington D.C." && geo[0].admin1 == "District of Columbia" && geo[0].countryCode == "US" && geo[0].isUS() && inRange (geo[0].lat, 38.85, 38.95)
           && geo[0].timezone == "America/New_York", "geocoding: %zu places, first %s (%s)", geo.size(), geo[0].displayName().c_str(), geo[0].coordinates().c_str());
    const auto back = Location::fromVar (juce::JSON::parse (juce::JSON::toString (geo[0].toVar())));
    CHECK (back.name == geo[0].name && back.admin1 == geo[0].admin1 && back.lat == geo[0].lat && back.lon == geo[0].lon && back.timezone == geo[0].timezone && back.population == geo[0].population,
           "Location -> var -> JSON -> var -> Location round trip");
    Location paris; paris.countryCode = "FR"; paris.lat = 48.85; paris.lon = 2.35;
    Location bare; bare.lat = 38.9; bare.lon = -77.0;
    CHECK (! paris.isUS() && bare.isUS() && ! Location::fromVar (juce::var()).valid() && parseGeocoding ("{}").empty() && parseGeocoding ("garbage").empty(), "US detection; empty / bad input");

    std::printf ("robustness\n");
    {
        std::mt19937 rng (5);
        int runs = 0;
        for (const char* f : { "nws_points.json", "nws_forecast.json", "nws_hourly.json", "nws_grid.json", "nws_stations.json", "nws_obs_latest.json", "nws_obs_history.json",
                               "nws_alerts.json", "nws_afd.json", "nws_afd_list.json", "nws_nwr.xml", "om_forecast.json", "om_air.json", "om_marine.json", "om_marine_coastal.json", "om_geocoding.json", "wxradio.html" })
        {
            const auto s = sample (f);
            std::vector<std::string> variants { "", "null", "[]", "{}", "{\"properties\":null}", "{\"properties\":{\"periods\":[1,2,null,{}]}}", "{\"hourly\":{\"time\":[1,2],\"x\":[\"a\",null]}}" };
            for (int k = 0; k < 6; ++k) variants.push_back (s.substr (0, std::uniform_int_distribution<size_t> (0, s.size()) (rng)));
            std::string flipped = s; for (int k = 0; k < 50 && ! flipped.empty(); ++k) flipped[std::uniform_int_distribution<size_t> (0, flipped.size() - 1) (rng)] = "{}[]\",:0x"[k % 9];
            variants.push_back (flipped);
            for (auto& v : variants)
            {
                parseNwsPoint (v); parseNwsForecast (v); parseNwsGrid (v); parseNwsStations (v, 1, 2); parseNwsObservation (v); parseNwsObservations (v);
                parseNwsAlerts (v); parseProductListLatest (v); parseNwsProduct (v); parseNwrSsml (v); parseOpenMeteo (v); parseGeocoding (v); parseWxRadioPage (v);
                parseTransmitterList (v); transmittersFromJson (v); ++runs;
            }
        }
        CHECK (runs > 200, "%d truncated / corrupted / wrong-shape inputs through every parser: no crash", runs);
        CHECK (! parseVtec ("garbage").valid && ! parseVtec ("").valid && parseVtec ("/O.CON.KLWX.FL.W.0013.000000T0000Z-000000T0000Z/").valid
               && ! std::isfinite (parseVtec ("/O.CON.KLWX.FL.W.0013.000000T0000Z-000000T0000Z/").end), "VTEC: malformed rejected, 'until further notice' -> no end");
    }
}

//==============================================================================
static void offlineService()
{
    std::printf ("service from cache (network off)\n");
    const auto dir = juce::File (testDir ("ns_weather_service"));
    const auto loc = defaultLocation();
    const auto locDir = dir.getChildFile (loc.key());
    locDir.createDirectory();
    const std::pair<const char*, const char*> files[] = { { "nws_points.json", "nws_points.json" }, { "nws_stations.json", "nws_stations.json" },
        { "nws_obs_latest.json", "nws_obs_latest.json" }, { "nws_obs_history.json", "nws_obs_history.json" }, { "nws_alerts.json", "nws_alerts.json" },
        { "nws_forecast.json", "nws_forecast.json" }, { "nws_hourly.json", "nws_hourly.json" }, { "nws_grid.json", "nws_grid.json" }, { "nws_afd.json", "nws_afd.json" },
        { "nws_nwr.xml", "nws_nwr.xml" }, { "om_forecast.json", "om_current.json" }, { "om_forecast.json", "om_forecast.json" }, { "om_air.json", "om_air.json" },
        { "om_marine.json", "om_marine.json" } };
    for (auto& [from, to] : files) juce::File (NS_WEATHER_DATA_DIR).getChildFile (from).copyFileTo (locDir.getChildFile (to));
    const auto t0 = std::chrono::steady_clock::now();
    WeatherService svc (dir, false);
    svc.setNetworkEnabled (false);
    svc.pump();
    auto s = svc.snapshot();
    CHECK (s != nullptr, "snapshot built from the cache in %.0f ms", secondsSince (t0) * 1000);
    if (! s) return;
    int cached = 0; for (auto& x : s->status) cached += x.state == "cached";
    CHECK (cached == 14 && s->us && s->nws.point.valid && s->nws.grid.valid && s->nws.forecast.valid && s->nws.hourly.valid && s->nws.latest.valid && s->nws.history.size() > 40
           && s->nws.alerts.size() == 10 && s->nws.afd.valid && s->nws.nwr.valid && s->om.valid && s->air.valid && s->marine.valid && ! s->marineApplicable,
           "all %d sources loaded from cache files", cached);
    CHECK (s->om.minutely15.size() > 10 && std::isfinite (s->om.currentTime) && ! s->om.hourly.empty(), "Open-Meteo current/15-min merged with hourly");
    CHECK (s->attributions.size() >= 4 && std::find (s->attributions.begin(), s->attributions.end(), std::string (kNwsAttribution)) != s->attributions.end(), "attributions: %zu", s->attributions.size());
    // derived, at the time of the samples
    const double t = unixFromUtc (2026, 11, 29, 18, 25);
    const auto d = buildDerived (s->location, s->nws, s->om, s->air, s->observed, true, t);
    CHECK (d.nowSource.find ("KDCA") != std::string::npos && inRange (d.tempC, -40, 45) && inRange (d.wetBulbC, -40, d.tempC + 0.01) && d.beaufort >= 0 && inRange (d.cloudBaseM, 0, 6000),
           "now (%s): %.1f °C, wet bulb %.1f, %s, Bft %d, cloud base %.0f m", d.nowSource.c_str(), d.tempC, d.wetBulbC, d.compass.c_str(), d.beaufort, d.cloudBaseM);
    CHECK (std::isfinite (d.pressureTendency3h) && d.pressureTendencySource == "observed" && inRange (d.thetaK, 260, 330) && inRange (d.airDensity, 1.0, 1.4) && std::isfinite (d.mixingRatio),
           "pressure tendency %.2f hPa/3 h (%s, %s), θ %.1f K, θe %.1f K, ρ %.4f kg/m³", d.pressureTendency3h, d.pressureTendencySource.c_str(), d.pressureTendencyText.c_str(), d.thetaK, d.thetaEK, d.airDensity);
    CHECK (d.sounding.levels.size() == 7 && std::isfinite (d.sounding.kIndex) && std::isfinite (d.sounding.totalTotals) && inRange (d.sounding.lapse850to500, 2, 10.5) && std::isfinite (d.sounding.shear0to6kmMs),
           "sounding: 7 levels, K %.1f, TT %.1f, lapse 850-500 %.2f °C/km, shear %.1f m/s", d.sounding.kIndex, d.sounding.totalTotals, d.sounding.lapse850to500, d.sounding.shear0to6kmMs);
    CHECK (inRange (d.sun.elevation, 20, 30) && inRange (d.moon.illumination, 0.5, 1) && std::isfinite (d.nextFullMoon) && inRange (d.aqi, 0, 500) && d.stability != "-",
           "sun %.1f° at %.1f°, moon %.0f %% (%s), AQI %.0f, %s", d.sun.elevation, d.sun.azimuth, d.moon.illumination * 100, d.moon.name, d.aqi, d.stability.c_str());
    // the modulation sources over the sample's span
    const auto f = svc.modsAt (t);
    int valid = 0; for (int i = 0; i < kNumModSources; ++i) valid += f.valid (i);
    bool inR = true; for (auto v : f.norm) inR &= v >= 0 && v <= 1;
    CHECK (valid >= kNumModSources - 1 && inR, "mod sources at the sample time: %d of %d have data, all in 0..1", valid, kNumModSources);
    for (int i = 0; i < kNumModSources; ++i)
        std::printf ("         %-24s %-14s -> %.3f%s\n", modSources()[(size_t) i].name, formatSource (i, f.raw[(size_t) i]).c_str(), f.norm[(size_t) i], f.valid (i) ? "" : "  (no data)");
    CHECK (std::abs (f.raw[kTemp] - s->nws.latest.tempC) < 2.5, "near the observation the forecast is pulled to it (%.2f vs obs %.2f)", f.raw[kTemp], s->nws.latest.tempC);
    const auto later = svc.modsAt (t + 21 * 3600);
    CHECK (later.valid (kTemp) && later.valid (kPrecipProb) && later.valid (kThunder) && later.raw[kAlertCount] >= 1, "+21 h: temp %.1f, PoP %.0f %%, thunder %.0f %%, alerts %.0f (from the state-wide sample list)",
           later.raw[kTemp], later.raw[kPrecipProb], later.raw[kThunder], later.raw[kAlertCount]);
    // no jumps: at 10 s resolution every source moves by less than 1 % of its range per step (real weather can
    // still change fast — cloud cover 0 -> 100 % within the hour — but continuously)
    auto skip = [] (int i) { return i == kWindDir || i == kSunAzimuth || i == kMoonPhase || i == kAlertCount || i == kAlertSeverity; };  // wrap-around / discrete by nature
    double maxStep = 0; int worst = 0; double worstT = 0; auto prev = svc.modsAt (t);
    for (double tt = t + 10; tt < t + 48 * 3600; tt += 10)
    {
        const auto g = svc.modsAt (tt);
        for (int i = 0; i < kNumModSources; ++i)
        {
            if (skip (i)) continue;
            const double st = std::abs (g.norm[(size_t) i] - prev.norm[(size_t) i]);
            if (st > maxStep) { maxStep = st; worst = i; worstT = tt; }
        }
        prev = g;
    }
    // the steepest place, at 1 s: a continuous source moves ~10x less per step there; a jump would not
    double fine = 0;
    for (double tt = worstT - 10; tt < worstT; tt += 1)
        fine = std::max (fine, (double) std::abs (svc.modsAt (tt + 1).norm[(size_t) worst] - svc.modsAt (tt).norm[(size_t) worst]));
    CHECK (fine < 0.25 * maxStep && maxStep < 0.1, "48 h time lapse at 10 s steps on real data: steepest %.4f per 10 s (%s at %s), %.4f per 1 s there — continuous",
           maxStep, modSources()[(size_t) worst].key, formatIso (worstT).c_str(), fine);
    const auto rows = detailRows (*s);
    std::set<std::string> sections; for (auto& r : rows) sections.insert (r.section);
    CHECK (rows.size() > 60 && sections.size() >= 10, "detail table: %zu rows in %zu sections", rows.size(), sections.size());
    {
        TimeControl c; c.mode = TimeControl::Mode::Lapse; c.lapseHours = 120; c.lapseSeconds = 300; c.lapsePingPong = true;
        const auto c2 = timeControlFromVar (juce::JSON::parse (juce::JSON::toString (timeControlToVar (c))));
        CHECK (c2.mode == c.mode && c2.lapseHours == 120 && c2.lapseSeconds == 300 && c2.lapsePingPong && timeControlFromVar (juce::var()).mode == TimeControl::Mode::Live, "time control -> var -> JSON round trip");
    }
    // the mod thread path
    TimeControl tc; tc.mode = TimeControl::Mode::Offset; tc.offsetHours = (t - nowUnix()) / 3600.0;
    svc.setTimeControl (tc);
    svc.pumpMods();
    // (1.3: the offset is clamped to -24..+168 h from now, so the bank is valid where the fixed sample data covers the
    // clamped time; this used to compare against the unclamped offset and started failing once the data was a day old)
    {
        const double at = nowUnix() + std::clamp (tc.offsetHours, -24.0, 168.0) * 3600.0;
        CHECK (svc.mods().version() == 1 && svc.mods().valid (kTemp) == svc.modsAt (at).valid (kTemp), "bank published by the mod step");
    }
    // a location change while offline: the old data is dropped, nothing cached for the new place
    Location paris; paris.name = "Paris"; paris.countryCode = "FR"; paris.lat = 48.8534; paris.lon = 2.3488;
    svc.setLocation (paris); svc.pump();
    auto s2 = svc.snapshot();
    CHECK (s2 && s2->location.name == "Paris" && ! s2->us && ! s2->nws.point.valid && ! s2->om.valid, "location change resets the data (no cache for Paris)");
    svc.setLocation (loc); svc.pump();
    CHECK (svc.snapshot()->om.valid && svc.snapshot()->nws.grid.valid, "and back: cached data again");
    dir.deleteRecursively();
}

//==============================================================================
static void offlineStations()
{
    std::printf ("NWR relays\n");
    auto list = parseWxRadioPage (sample ("wxradio.html"));
    int streams = 0, files = 0, inactive = 0, withCall = 0, alts = 0;
    for (auto& s : list) { streams += s.kind == NwrStation::Kind::Stream; files += s.kind == NwrStation::Kind::File; inactive += s.kind == NwrStation::Kind::Inactive; withCall += ! s.callSign.empty(); alts += s.alt; }
    CHECK (list.size() >= 120 && streams >= 100 && files >= 5 && inactive >= 3 && alts >= 10, "wxradio.us: %zu relays — %d streams, %d NWS recordings, %d inactive, %d alternates", list.size(), streams, files, inactive, alts);
    const auto mer = std::find_if (list.begin(), list.end(), [] (const NwrStation& s) { return s.callSign == "WXJ42"; });
    CHECK (mer != list.end() && mer->city == "Meriden" && mer->state == "Connecticut" && mer->stateCode == "CT" && std::abs (mer->frequencyMHz - 162.4) < 1e-6 && mer->quality == 2
           && mer->url == "https://wxradio.org/CT-Meriden-WXJ42" && mer->provider == "Newington Weather", "Meriden CT WXJ42 162.400, provider \"%s\"", mer == list.end() ? "" : mer->provider.c_str());
    bool freqs = true; for (auto& s : list) freqs &= s.frequencyMHz >= 162.39 && s.frequencyMHz <= 162.56;
    CHECK (freqs && withCall >= streams - 3, "every frequency in 162.400..162.550; %d with call signs", withCall);
    const auto tx = parseTransmitterList (sample ("nws_transmitters_ccl.js"));
    const auto tx0 = tx.find ("WNG736");
    CHECK (tx.size() >= 100 && tx0 != tx.end() && inRange (tx0->second.lat, 38.8, 39.2) && tx0->second.frequency == "162.450" && tx0->second.counties.size() >= 5,
           "NWS transmitter list: %zu transmitters; WNG736 %s at %.4f,%.4f, %.0f W, %zu counties", tx.size(), tx0->second.siteName.c_str(), tx0->second.lat, tx0->second.lon, tx0->second.powerW, tx0->second.counties.size());
    const auto rt = transmittersFromJson (transmittersToJson (tx));
    CHECK (rt.size() == tx.size() && rt.at ("WNG736").counties == tx.at ("WNG736").counties && rt.at ("WNG736").lat == tx.at ("WNG736").lat, "transmitter cache round trip");
    const int located = locateStations (list, tx);
    int directLocated = 0; for (auto& s : list) directLocated += s.kind == NwrStation::Kind::File && std::isfinite (s.lat);
    CHECK (located >= streams && directLocated >= 5, "%d relays placed from the transmitter list (%d NWS recordings by state + frequency + site)", located, directLocated);
    const auto near = nearestStations (list, 38.8951, -77.0364, 5);
    CHECK (near.size() == 5 && near[0].distanceKm < 100 && near[0].kind != NwrStation::Kind::Inactive, "nearest to Washington: %s (%.0f km, %.0f°)", near[0].label().c_str(), near[0].distanceKm, near[0].bearing);
    for (auto& s : near) std::printf ("         %-48s %6.1f km  %s\n", s.label().c_str(), s.distanceKm, s.url.c_str());
    const auto rv = stationFromVar (juce::JSON::parse (juce::JSON::toString (stationToVar (near[0]))));
    CHECK (rv.url == near[0].url && rv.callSign == near[0].callSign && rv.kind == near[0].kind && rv.frequencyMHz == near[0].frequencyMHz && rv.lat == near[0].lat, "station -> var -> JSON round trip");
    std::map<std::string, std::string> names; for (auto& [k, t] : tx) for (auto& [c, n] : t.counties) names[c] = n;
    CHECK (names.count ("011001") && names["011001"].find ("District of Columbia") != std::string::npos, "SAME 011001 = %s", names["011001"].c_str());
}

//==============================================================================
static void offlineResampler()
{
    std::printf ("adaptive resampler\n");
    // a 22050 Hz source whose clock runs 250 ppm fast, network bursts of ~0.25 s, a 48000 Hz host, 20 simulated minutes
    FloatFifo fifo;
    AdaptiveResampler rs; rs.prepare (48000);
    const double src = 22050 * 1.00025, target = 1.0 * 22050;
    std::vector<float> out (512), chunk;
    double phase = 0, produced = 0, fillMin = 1e9, fillMax = 0;
    int dry = 0;
    for (int i = 0; i < (int) target; ++i) { const float v = (float) std::sin (phase); phase += 2 * kPi * 1000 / 22050; fifo.push (&v, 1); }
    double t = 0, nextBurst = 0; int written = 0;
    double sumRatio = 0; int nr = 0;
    while (t < 1200)
    {
        if (t >= nextBurst)
        {
            const int n = (int) (src * 0.25 + (produced - std::floor (produced)));
            produced += src * 0.25;
            chunk.resize ((size_t) n);
            for (auto& v : chunk) { v = (float) std::sin (phase); phase += 2 * kPi * 1000 / 22050; }
            fifo.push (chunk.data(), chunk.size());
            nextBurst += 0.25;
        }
        if (! rs.process (fifo, 22050, target, out.data(), 512, written)) ++dry;
        t += 512 / 48000.0;
        if (t > 60) { const double f = (double) fifo.available(); fillMin = std::min (fillMin, f); fillMax = std::max (fillMax, f); }
        if (t > 600) { sumRatio += rs.correction(); ++nr; }
    }
    CHECK (dry == 0, "20 min with a +250 ppm source clock and 0.25 s bursts: no underruns");
    CHECK (fillMin > 0.5 * target && fillMax < 1.6 * target, "FIFO stays near its 1 s target (%.2f .. %.2f s)", fillMin / 22050, fillMax / 22050);
    CHECK (std::abs (sumRatio / nr - 250e-6) < 40e-6 && std::abs (rs.smoothedFill() - target) < 0.1 * target, "the ratio converges to the clock offset (mean correction %.0f ppm over the last 10 min, fill %.3f s)", 1e6 * sumRatio / nr, rs.smoothedFill() / 22050);
}

//==============================================================================
static void offlineStream()
{
    std::printf ("MP3 stream end to end (local server)\n");
    const auto tone = sample ("test_tone_1khz_22k_32kbps.mp3");
    const auto sameMp3 = sample ("test_same_svr_22k_32kbps.mp3");
    const auto cacheDir = juce::File (testDir ("ns_weather_radio"));
    {
        TestServer::Options o; o.mp3 = tone; o.dropAfter = 5.0;
        TestServer server (o);
        CHECK (server.start(), "server on %s", server.url().c_str());
        WeatherRadio radio (cacheDir);
        radio.setReconnectDelays (0.5, 2.0);
        radio.setBufferTarget (0.5);
        Puller pull (radio, 48000, 512, 12);
        pull.start();
        radio.connectUrl (server.url(), "local test relay");
        for (int k = 0; k < 16; ++k)
        {
            std::this_thread::sleep_for (std::chrono::milliseconds (250));
            if (std::getenv ("NS_WEATHER_VERBOSE")) { const auto q = radio.status(); std::printf ("         %.2f s: %s buffer %.3f s ratio %+.0f ppm underruns %lld bytes %lld\n", (k + 1) * 0.25, radioStateName (q.state), q.bufferSeconds, q.ratioCorrectionPpm, (long long) q.underruns, (long long) q.bytes); }
        }
        auto st = radio.status();
        for (int k = 0; k < 40 && st.state != RadioState::Playing; ++k) { std::this_thread::sleep_for (std::chrono::milliseconds (100)); st = radio.status(); }   // (slow machines)
        CHECK (st.state == RadioState::Playing && st.sampleRate == 22050 && st.channels == 1 && st.mp3Bitrate == 32 && st.httpStatus == 200,
               "playing: %s, %d Hz %d ch %d kbps layer %d, buffer %.2f s (target %.1f, arrival gaps %.2f s), ratio %+.0f ppm, %.2f s of silence skipped", radioStateName (st.state), st.sampleRate, st.channels, st.mp3Bitrate, st.mp3Layer, st.bufferSeconds, st.targetSeconds, st.arrivalGapSeconds, st.ratioCorrectionPpm, st.skippedSilenceSamples / 22050.0);
        CHECK (st.icyName == "Neurosonde test" && st.icyBitrate == 32 && st.icyMetaInt == 8000 && st.metaBlocks >= 1 && st.streamTitle.rfind ("Test ", 0) == 0 && st.contentType == "audio/mpeg",
               "ICY: name \"%s\", genre \"%s\", metaint %d, %lld metadata blocks, title \"%s\"", st.icyName.c_str(), st.icyGenre.c_str(), st.icyMetaInt, (long long) st.metaBlocks, st.streamTitle.c_str());
        const auto req = server.lastRequest();
        CHECK (req.find ("User-Agent: (neurosonde weather, github.com/femifleming/neurosonde)") != std::string::npos && juce::String (req).containsIgnoreCase ("Icy-MetaData: 1"),
               "request carries the generic User-Agent and Icy-MetaData");
        float mags[WeatherRadio::kSpectrumBins];
        const double specRate = radio.spectrum (mags);
        const int peakBin = (int) (std::max_element (mags, mags + WeatherRadio::kSpectrumBins) - mags);
        CHECK (specRate == 22050 && std::abs (peakBin * specRate / 2 / WeatherRadio::kSpectrumBins - 1000) < 60 && st.rmsDb > -15 && st.rmsDb < -5,
               "spectrum peak at %.0f Hz, level %.1f dB RMS / %.1f dB peak", peakBin * specRate / 2 / WeatherRadio::kSpectrumBins, st.rmsDb, st.peakDb);
        std::this_thread::sleep_for (std::chrono::milliseconds (5500));   // the server drops at 5 s; we reconnect
        st = radio.status();
        for (int k = 0; k < 80 && ! (server.connections >= 2 && st.reconnects >= 1 && st.state == RadioState::Playing); ++k)
        { std::this_thread::sleep_for (std::chrono::milliseconds (100)); st = radio.status(); }
        pull.stop();
        CHECK (server.connections >= 2 && st.reconnects >= 1 && st.state == RadioState::Playing, "reconnected after the server dropped (%d connections, %lld reconnects, %lld underruns): %s",
               server.connections.load(), (long long) st.reconnects, (long long) st.underruns, st.reason.c_str());
        double f1, r1, f2, r2;
        toneOf (pull.out, 48000, 48000 * 1, 48000 * 4, f1, r1);
        toneOf (pull.out, 48000, (size_t) (48000 * 7.5), (size_t) (48000 * 9.4), f2, r2);
        CHECK (std::abs (f1 - 1000) < 3 && std::abs (r1 - 20 * std::log10 (0.5 / std::sqrt (2.0))) < 1.5, "at the host rate (48 kHz): %.2f Hz at %.1f dBFS before the drop", f1, r1);
        CHECK (std::abs (f2 - 1000) < 3 && r2 > -12, "and %.2f Hz at %.1f dBFS after reconnecting", f2, r2);
        // discontinuities inside the steady part: the largest sample-to-sample jump of a 1 kHz sine at 0.5 is 2*pi*1000/48000*0.5 = 0.065
        double maxJump = 0;
        for (size_t i = 48000 * 1 + 1; i < 48000 * 4 && i < pull.out.size(); ++i) maxJump = std::max (maxJump, (double) std::abs (pull.out[i] - pull.out[i - 1]));
        CHECK (maxJump < 0.09, "no clicks while steady (max step %.3f)", maxJump);
        radio.setVolume (0.25f);
        const auto t0 = std::chrono::steady_clock::now();
        radio.shutdown();
        CHECK (secondsSince (t0) < 2.0, "shutdown while streaming: %.0f ms", secondsSince (t0) * 1000);
    }
    {
        TestServer::Options o; o.mp3 = sameMp3;
        TestServer server (o);
        server.start();
        WeatherRadio radio (cacheDir);
        radio.connectUrl (server.url(), "SAME test relay");
        const auto t0 = std::chrono::steady_clock::now();
        bool header = false, eom = false, alarm = false;
        while (secondsSince (t0) < 25 && ! (header && eom && alarm))
        {
            std::this_thread::sleep_for (std::chrono::milliseconds (250));
            for (auto& a : radio.alertLog())
            {
                if (a.event.kind == same::Event::Kind::Header && a.event.header.valid && a.event.header.event == "SVR" && a.event.header.areas.size() == 2) header = true;
                if (a.event.kind == same::Event::Kind::EndOfMessage) eom = true;
                if (a.event.kind == same::Event::Kind::AlarmTone && std::abs (a.event.toneSeconds - 2.5) < 0.3) alarm = true;
            }
        }
        CHECK (header && alarm && eom, "SAME through MP3 (no audio thread running): header %s, alarm %s, EOM %s in %.1f s", header ? "yes" : "no", alarm ? "yes" : "no", eom ? "yes" : "no", secondsSince (t0));
        for (auto& a : radio.alertLog()) { std::printf ("         [%s] %s\n", a.station.c_str(), a.text.c_str()); if (a.event.kind == same::Event::Kind::EndOfMessage) break; }
    }
    {
        TestServer::Options o; o.mp3 = tone; o.once = true; o.bytesPerSecond = 1e6;
        TestServer server (o);
        server.start();
        WeatherRadio radio (cacheDir);
        radio.setBufferTarget (0.5);
        Puller pull (radio, 44100, 256, 14);
        pull.start();
        radio.connectUrl (server.url ("/recording.mp3"), "NWS recording", true);
        const auto t0 = std::chrono::steady_clock::now();
        bool replayed = false;
        while (secondsSince (t0) < 12 && ! replayed) { std::this_thread::sleep_for (std::chrono::milliseconds (200)); replayed = radio.status().reason.find ("replaying") != std::string::npos; }
        std::this_thread::sleep_for (std::chrono::milliseconds (2500));
        pull.stop();
        double f, r; toneOf (pull.out, 44100, 0, pull.out.size(), f, r);
        CHECK (replayed && server.connections == 1 && std::abs (f - 1000) < 3, "recording mode: played at real time (%.1f Hz at 44.1 kHz), replayed from memory (%d download)", f, server.connections.load());
    }
    {
        TestServer::Options o; o.blackHole = true; o.dropAfter = 30;
        TestServer server (o);
        server.start();
        auto radio = std::make_unique<WeatherRadio> (cacheDir);
        radio->connectUrl (server.url(), "black hole");
        std::this_thread::sleep_for (std::chrono::milliseconds (1500));
        const auto st = radio->status().state;
        const auto t0 = std::chrono::steady_clock::now();
        radio.reset();
        CHECK (st == RadioState::Connecting && secondsSince (t0) < 2.0, "destroyed while connecting to a server that never answers: %.0f ms", secondsSince (t0) * 1000);
    }
    {
        auto radio = std::make_unique<WeatherRadio> (cacheDir);
        radio->connectUrl ("http://10.255.255.1:8000/stream", "unroutable");
        std::this_thread::sleep_for (std::chrono::milliseconds (700));
        const auto t0 = std::chrono::steady_clock::now();
        radio.reset();
        CHECK (secondsSince (t0) < 2.0, "destroyed while connecting to an unroutable address: %.0f ms", secondsSince (t0) * 1000);
    }
    {
        auto radio = std::make_unique<WeatherRadio> (cacheDir);
        radio->connectUrl ("http://127.0.0.1:9/nothing", "refused");
        radio->setReconnectDelays (0.2, 0.4);
        std::this_thread::sleep_for (std::chrono::milliseconds (1500));
        auto st = radio->status();
        // (Windows retries a refused connection for about 2 s before it reports it)
        for (int k = 0; k < 60 && st.reconnects < 1; ++k) { std::this_thread::sleep_for (std::chrono::milliseconds (100)); st = radio->status(); }
        CHECK ((st.state == RadioState::Waiting || st.state == RadioState::Connecting) && st.reconnects >= 1 && ! st.reason.empty(), "connection refused -> %s: \"%s\"", radioStateName (st.state), st.reason.c_str());
        radio->disconnect();
        std::this_thread::sleep_for (std::chrono::milliseconds (200));
        CHECK (radio->status().state == RadioState::Off, "disconnect -> off");
    }
    {   // the weather service shuts down promptly mid-request too
        TestServer::Options o; o.blackHole = true; o.dropAfter = 30;
        TestServer server (o);
        server.start();
        auto svc = std::make_unique<WeatherService> (juce::File (testDir ("ns_weather_shutdown")), true);
        std::this_thread::sleep_for (std::chrono::milliseconds (300));
        const auto t0 = std::chrono::steady_clock::now();
        svc.reset();
        CHECK (secondsSince (t0) < 2.0, "weather service destroyed mid-fetch: %.0f ms", secondsSince (t0) * 1000);
    }
    cacheDir.deleteRecursively();
}

//==============================================================================
static void live()
{
    std::printf ("LIVE: all sources for Washington DC\n");
    const auto dir = juce::File (testDir ("ns_weather_live"));
    {
        std::string err;
        const auto places = geocode ("Washington", &err);
        CHECK (! places.empty() && places[0].admin1 == "District of Columbia", "geocode \"Washington\": %zu places, first %s %s", places.size(), places.empty() ? "" : places[0].displayName().c_str(), err.c_str());
    }
    WeatherService svc (dir, true);
    svc.setLocation (defaultLocation());
    const auto t0 = std::chrono::steady_clock::now();
    std::shared_ptr<const Snapshot> s;
    while (secondsSince (t0) < 120)
    {
        std::this_thread::sleep_for (std::chrono::milliseconds (500));
        s = svc.snapshot();
        if (! s) continue;
        bool done = true;
        for (auto& x : s->status) if (x.applicable && (x.state == "waiting" || x.state == "cached")) done = false;
        if (done) break;
    }
    CHECK (s != nullptr, "snapshot after %.1f s", secondsSince (t0));
    if (! s) return;
    int ok = 0;
    for (auto& x : s->status)
    {
        ok += x.state.rfind ("ok", 0) == 0;
        std::printf ("         %-34s %-28s HTTP %3d %8zu B %6.0f ms %s\n", x.name.c_str(), x.state.c_str(), x.http, x.bytes, x.millis, x.error.c_str());
    }
    CHECK (ok >= 13, "%d of 14 sources fetched", ok);
    const auto& d = s->derived;
    std::printf ("         now: %s — %s, %.1f °C, dew %.1f, RH %.0f %%, %.1f hPa (%+.1f / 3 h %s), wind %s %.1f m/s gust %.1f, vis %.0f m, AQI %.0f\n", d.nowSource.c_str(), d.weatherText.c_str(),
                 d.tempC, d.dewC, d.rh, d.pressureHpa, d.pressureTendency3h, d.pressureTendencyText.c_str(), d.compass.c_str(), d.windMs, d.gustMs, d.visibilityM, d.aqi);
    std::printf ("         alerts: %zu; AFD %s; NWR text %s; METAR %s\n", s->nws.alerts.size(), formatIso (s->nws.afd.issued).c_str(), s->nws.nwr.stationId.c_str(), s->nws.latest.rawMessage.c_str());
    svc.pumpMods();
    CHECK (svc.mods().valid (kTemp) && svc.mods().valid (kPressure), "live mods: temperature %.3f, pressure %.3f, storminess %.3f", svc.mods().get (kTemp), svc.mods().get (kPressure), svc.mods().get (kStorminess));
    CHECK (detailRows (*s).size() > 60, "%zu detail rows", detailRows (*s).size());

    std::printf ("LIVE: NOAA Weather Radio\n");
    WeatherRadio radio (dir);
    radio.refreshStations (true);
    const auto t1 = std::chrono::steady_clock::now();
    while (secondsSince (t1) < 120 && (radio.stationsLoading() || radio.stations().empty())) std::this_thread::sleep_for (std::chrono::milliseconds (200));
    std::printf ("         %s (%.1f s)\n", radio.stationsStatus().c_str(), secondsSince (t1));
    auto near = radio.nearest (38.8951, -77.0364, 6);
    CHECK (! near.empty(), "nearest relays: %zu", near.size());
    for (auto& n : near) std::printf ("         %-50s %6.1f km %s\n", n.label().c_str(), n.distanceKm, n.url.c_str());
    for (auto& n : near)
    {
        if (n.kind != NwrStation::Kind::Stream) continue;
        Puller pull (radio, 48000, 512, 12);
        pull.start();
        radio.connect (n);
        for (int k = 0; k < 20; ++k)
        {
            std::this_thread::sleep_for (std::chrono::milliseconds (500));
            if (std::getenv ("NS_WEATHER_VERBOSE")) { const auto q = radio.status(); std::printf ("         %.1f s: %s buffer %.3f s (target %.2f, gaps %.2f s) ratio %+.0f ppm underruns %lld bytes %lld frames %lld silence skipped %.2f s rendered %.2f s\n", (k + 1) * 0.5, radioStateName (q.state), q.bufferSeconds, q.targetSeconds, q.arrivalGapSeconds, q.ratioCorrectionPpm, (long long) q.underruns, (long long) q.bytes, (long long) q.mp3Frames, q.sampleRate > 0 ? (double) q.skippedSilenceSamples / q.sampleRate : 0.0, pull.got.load() / 48000.0); }
        }
        const auto st = radio.status();
        pull.stop();
        double e = 0; for (size_t i = pull.out.size() / 2; i < pull.out.size(); ++i) e += pull.out[i] * pull.out[i];
        const double rms = 10 * std::log10 (std::max (1e-12, e / std::max<size_t> (1, pull.out.size() / 2)));
        std::printf ("         %s: %s (%s), HTTP %d, %s, \"%s\", %d Hz %d ch %d kbps, %lld bytes, %lld frames, buffer %.2f s (target %.2f, gaps %.2f s), ratio %+.0f ppm, underruns %lld, output %.1f dBFS, title \"%s\"\n",
                     n.label().c_str(), radioStateName (st.state), st.reason.c_str(), st.httpStatus, st.server.c_str(), st.icyName.c_str(), st.sampleRate, st.channels, st.mp3Bitrate,
                     (long long) st.bytes, (long long) st.mp3Frames, st.bufferSeconds, st.targetSeconds, st.arrivalGapSeconds, st.ratioCorrectionPpm, (long long) st.underruns, rms, st.streamTitle.c_str());
        CHECK (st.mp3Frames > 50 && pull.got > 48000 * 5, "10 s live from %s: %lld frames decoded, %.1f s rendered", n.callSign.c_str(), (long long) st.mp3Frames, pull.got.load() / 48000.0);
        if (st.mp3Frames > 50) break;
    }
    radio.disconnect();
    for (auto& a : radio.alertLog()) std::printf ("         SAME: %s\n", a.text.c_str());
}

int main()
{
   #if ! defined(_WIN32)
    std::signal (SIGPIPE, SIG_IGN);    // the test server writes to sockets the radio closes
   #endif
    offlineParsing();
    offlineService();
    offlineStations();
    offlineResampler();
    offlineStream();
    if (const char* l = std::getenv ("NS_WEATHER_LIVE"); l != nullptr && std::string (l) == "1") live();
    else std::printf ("(set NS_WEATHER_LIVE=1 for the live fetch + stream)\n");
    std::printf (fails ? "\nWeatherTest: %d FAILED\n" : "\nWeatherTest: all passed\n", fails);
    return fails ? 1 : 0;
}
