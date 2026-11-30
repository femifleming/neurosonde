// Neurosonde radio — the network side, against a fake KiwiSDR on localhost: the websocket handshake, the
// commands the receiver gets (tuning, mode, keepalive), audio that demodulates to the known tone at the host
// rate, waterfall rows and DX labels, the S-meter, a full receiver, disconnect / reconnect, rapid retuning,
// destroying the Radio while connected or connecting; recording, memories, logbook, state. Also the parsers
// (receiver list, websdr.org, solar data, NOAA series) on saved copies in tests/data.
// NS_RADIO_LIVE=1 adds a short test against a real public receiver (and one fetch of each directory/feed).
#include <juce_core/juce_core.h>
#include "radio/Radio.h"
#include "TestDir.h"
#include <cstdio>
#include <random>
#include <functional>
#include <set>

using namespace ns::radio;
static int fails = 0;
#define CHECK(c, ...) do { const bool ok_ = (c); std::printf (ok_ ? "  ok   " : "  FAIL "); std::printf (__VA_ARGS__); std::printf ("\n"); std::fflush (stdout); if (! ok_) ++fails; } while (0)

static juce::File dataDir()
{
   #ifdef NS_TEST_DATA_DIR
    return juce::File (NS_TEST_DATA_DIR);
   #else
    return juce::File (__FILE__).getParentDirectory().getChildFile ("data");
   #endif
}
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
 #define NS_SANITIZED 1
#elif defined(__has_feature)
 #if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
  #define NS_SANITIZED 1
 #endif
#endif
static void sleepMs (int ms) { std::this_thread::sleep_for (std::chrono::milliseconds (ms)); }
template <class Pred> static bool waitFor (Pred p, int ms) { const auto end = net::nowMs() + ms; while (net::nowMs() < end) { if (p()) return true; sleepMs (10); } return p(); }

//==============================================================================
/** A fake KiwiSDR: /status over HTTP, /<ts>/SND streaming IQ of a tone 1 kHz above the dial, /<ts>/W/F rows. */
struct FakeKiwi
{
    juce::StreamingSocket listener;
    int port = 0;
    std::atomic<bool> stop { false };
    std::thread acceptThread;
    std::mutex m;
    std::vector<std::thread> conns;
    // behaviour
    bool tooBusy = false;           // too_busy on the audio socket
    bool statusFull = false;        // /status says users == users_max
    bool noAudio = false;           // accepts the audio socket, answers, but never streams
    double rate = 12001.0;          // a little off 12 kHz, as real ones are
    float rssiDbm = -73.0f;         // S9
    double toneHz = 1000.0;
    // what it saw
    std::vector<std::string> sndCmds, wfCmds;
    std::set<std::string> openSndTs;
    std::atomic<int> sndConnections { 0 }, wfConnections { 0 }, statusRequests { 0 }, keepalives { 0 }, framesSent { 0 }, rowsSent { 0 }, wfRefused { 0 };

    bool start()
    {
        for (int tries = 0; tries < 50; ++tries)
        {
            const int p = 20000 + (int) (juce::Random::getSystemRandom().nextInt (30000));
            if (listener.createListener (p, "127.0.0.1")) { port = p; break; }
        }
        if (port == 0) return false;
        acceptThread = std::thread ([this]
        {
            while (! stop)
            {
                if (listener.waitUntilReady (true, 50) <= 0) continue;
                if (auto* s = listener.waitForNextConnection())
                {
                    std::lock_guard<std::mutex> l (m);
                    conns.emplace_back ([this, s] { handle (std::unique_ptr<juce::StreamingSocket> (s)); });
                }
            }
        });
        return true;
    }
    ~FakeKiwi() { shutdown(); }
    void shutdown()
    {
        if (stop.exchange (true)) return;
        if (acceptThread.joinable()) acceptThread.join();
        listener.close();
        std::vector<std::thread> t; { std::lock_guard<std::mutex> l (m); t.swap (conns); }
        for (auto& th : t) th.join();
    }
    std::string url() const { return "http://127.0.0.1:" + std::to_string (port); }
    std::vector<std::string> snd() { std::lock_guard<std::mutex> l (m); return sndCmds; }
    std::vector<std::string> wfc() { std::lock_guard<std::mutex> l (m); return wfCmds; }
    bool sawSnd (const std::string& prefix) { for (auto& c : snd()) if (c.rfind (prefix, 0) == 0) return true; return false; }
    bool sawWf (const std::string& prefix) { for (auto& c : wfc()) if (c.rfind (prefix, 0) == 0) return true; return false; }
    /** freq= of the last "SET mod=" */
    double lastFreq()
    {
        double f = -1;
        for (auto& c : snd()) if (c.rfind ("SET mod=", 0) == 0) { const auto p = c.find ("freq="); if (p != std::string::npos) f = std::atof (c.c_str() + p + 5); }
        return f;
    }

    static void msg (net::WebSocket& ws, const std::string& t) { const std::string s = "MSG " + t; ws.sendBinary (s.data(), s.size()); }

    void handle (std::unique_ptr<juce::StreamingSocket> s)
    {
        net::WebSocket ws; std::string path;
        if (! ws.accept (std::move (s), path))
        {
            if (path == "/status" && ws.rawSocket() != nullptr)
            {
                ++statusRequests;
                const std::string body = "status=active\noffline=no\nname=Fake Kiwi | Testland\nsdr_hw=KiwiSDR test\nusers=" + std::string (statusFull ? "4" : "1")
                                       + "\nusers_max=4\ngps=(52.0, 6.0)\ngrid=JO32\nloc=Testland\nantenna=dummy load\nbands=0-30000000\nsw_version=KiwiSDR_v1.902\n";
                const std::string resp = "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nTransfer-Encoding: chunked\r\n\r\n"
                                       + juce::String::toHexString ((int) body.size()).toStdString() + "\r\n" + body + "\r\n0\r\n\r\n";
                net::writeAll (*ws.rawSocket(), resp.data(), resp.size());
            }
            return;
        }
        const auto slash = path.find ('/', 1);
        const std::string ts = path.substr (1, slash == std::string::npos ? std::string::npos : slash - 1);
        if (path.size() > 4 && path.compare (path.size() - 4, 4, "/SND") == 0) sndSession (ws, ts);
        else if (path.size() > 4 && path.compare (path.size() - 4, 4, "/W/F") == 0) wfSession (ws, ts);
    }
    bool waitAuth (net::WebSocket& ws, std::vector<std::string>& log)
    {
        const auto end = net::nowMs() + 3000;
        net::WebSocket::Message mm;
        while (! stop && net::nowMs() < end)
        {
            const int r = ws.receive (mm, 20);
            if (r < 0) return false;
            if (r > 0) { std::lock_guard<std::mutex> l (m); log.push_back (mm.text()); if (mm.text().rfind ("SET auth", 0) == 0) return true; }
        }
        return false;
    }
    void sndSession (net::WebSocket& ws, const std::string& ts)
    {
        ++sndConnections;
        if (! waitAuth (ws, sndCmds)) return;
        if (tooBusy) { msg (ws, "too_busy=4"); sleepMs (50); ws.close(); return; }
        { std::lock_guard<std::mutex> l (m); openSndTs.insert (ts); }
        char sr[64]; std::snprintf (sr, sizeof sr, "sample_rate=%.6f", rate);
        msg (ws, sr);
        msg (ws, "client_public_ip=127.0.0.1");
        msg (ws, "rx_chans=4 firmware_sel=5");
        msg (ws, "badp=0");
        msg (ws, "version_maj=1 version_min=902 debian_ver=11 model=1 platform=0 ext_clk=0 freq_offset=0.000 abyy=A26");
        msg (ws, "load_cfg=%7b%22inactivity_timeout_mins%22%3a%2060%7d");
        msg (ws, "audio_init=0 audio_rate=12000");
        bool streaming = false, newFreq = false;
        double phase = 0; uint32_t seq = 0; int64_t sent = 0;
        int64_t t0 = 0, lastKeep = net::nowMs();
        std::vector<uint8_t> frame;
        net::WebSocket::Message mm;
        while (! stop && ws.isOpen())
        {
            int r;
            while ((r = ws.receive (mm, 0)) == net::WebSocket::kMessage)
            {
                const auto t = mm.text();
                { std::lock_guard<std::mutex> l (m); sndCmds.push_back (t); }
                if (t == "SET keepalive") { ++keepalives; lastKeep = net::nowMs(); }
                if (t.rfind ("SET mod=", 0) == 0) { newFreq = true; if (! streaming) { streaming = true; t0 = net::nowMs(); } }
            }
            if (r == net::WebSocket::kClosed) break;
            if (net::nowMs() - lastKeep > 10000) break;          // as a real one does without keepalives
            if (streaming && ! noAudio)
            {
                const int64_t due = (int64_t) ((double) (net::nowMs() - t0) / 1000.0 * rate) + 1024;   // a little ahead, like a network buffer
                while (sent < due)
                {
                    frame.assign ({ 'S', 'N', 'D' });
                    frame.push_back (newFreq ? 0x0c : 0x08);        // like a real one: the first frame at a new frequency is flagged
                    newFreq = false;
                    ++seq; for (int i = 0; i < 4; ++i) frame.push_back ((uint8_t) (seq >> (8 * i)));
                    const int sm = (int) std::lround ((rssiDbm + 127.0f) * 10.0f);
                    frame.push_back ((uint8_t) (sm >> 8)); frame.push_back ((uint8_t) sm);
                    for (int i = 0; i < 10; ++i) frame.push_back (0);
                    for (int i = 0; i < 512; ++i)
                    {
                        const auto I = (int16_t) std::lround (8000.0 * std::cos (phase)), Q = (int16_t) std::lround (8000.0 * std::sin (phase));
                        phase += 2 * dsp::kPi * toneHz / rate; if (phase > dsp::kPi) phase -= 2 * dsp::kPi;
                        frame.push_back ((uint8_t) ((uint16_t) I >> 8)); frame.push_back ((uint8_t) I);
                        frame.push_back ((uint8_t) ((uint16_t) Q >> 8)); frame.push_back ((uint8_t) Q);
                    }
                    if (! ws.sendBinary (frame.data(), frame.size())) break;
                    sent += 512; ++framesSent;
                }
            }
            sleepMs (5);
        }
        { std::lock_guard<std::mutex> l (m); openSndTs.erase (ts); }
    }
    void wfSession (net::WebSocket& ws, const std::string& ts)
    {
        ++wfConnections;
        bool paired; { std::lock_guard<std::mutex> l (m); paired = openSndTs.count (ts) > 0; }
        if (! waitAuth (ws, wfCmds)) return;
        if (! paired) { ++wfRefused; msg (ws, "badp=5"); sleepMs (50); ws.close(); return; }      // the real ones refuse an unpaired waterfall
        msg (ws, "center_freq=15000000 bandwidth=30000000 adc_clk_nom=66666600");
        msg (ws, "wf_fft_size=1024 wf_fps=23 wf_fps_max=23 zoom_max=14 zoom_cap=11 rx_chans=4 wf_chans=4 wf_chans_real=4 wf_share=1 wf_cal=-13 wf_setup");
        msg (ws, "request_dx_update");
        int zoom = 0; uint32_t xBin = 0, seq = 0;
        int64_t nextRow = net::nowMs();
        std::mt19937 rng (3);
        net::WebSocket::Message mm;
        while (! stop && ws.isOpen())
        {
            int r;
            while ((r = ws.receive (mm, 0)) == net::WebSocket::kMessage)
            {
                const auto t = mm.text();
                { std::lock_guard<std::mutex> l (m); wfCmds.push_back (t); }
                int z; double c;
                if (std::sscanf (t.c_str(), "SET zoom=%d cf=%lf", &z, &c) == 2)
                {
                    zoom = z;
                    const double span = 30000.0 / std::pow (2.0, z), start = std::clamp (c - span / 2, 0.0, 30000.0 - span);
                    xBin = (uint32_t) std::lround (start * 1024.0 * 16384.0 / 30000.0);
                    msg (ws, "zoom=" + std::to_string (z) + " start=" + std::to_string (xBin));
                }
                if (t.rfind ("SET MARKER db=", 0) == 0)
                    msg (ws, "mkr=[{\"t\":4,\"n\":2,\"s\":1,\"m\":2,\"f\":0,\"pe\":0,\"fe\":0},"
                             "{\"g\":7,\"f\":7100.000,\"lo\":0,\"hi\":0,\"o\":0,\"s\":0,\"fl\":2,\"b\":0,\"e\":2400,\"c\":\"\",\"l\":\"\",\"t\":\"\",\"i\":\"Test%20station\",\"n\":\"a%20note\"},"
                             "{\"g\":8,\"f\":9650.000,\"lo\":0,\"hi\":0,\"o\":0,\"s\":0,\"fl\":0,\"b\":0,\"e\":2400,\"c\":\"\",\"l\":\"\",\"t\":\"\",\"i\":\"Broadcaster\"}]");
            }
            if (r == net::WebSocket::kClosed) break;
            if (net::nowMs() >= nextRow)
            {
                nextRow += 50;
                std::vector<uint8_t> f { 'W', '/', 'F', 0x20 };
                ++seq;
                for (uint32_t v : { xBin, (uint32_t) zoom, seq }) for (int i = 0; i < 4; ++i) f.push_back ((uint8_t) (v >> (8 * i)));
                for (int i = 0; i < 1024; ++i) f.push_back ((uint8_t) (i == 100 ? 220 : 120 + (int) (rng() % 20)));
                ws.sendBinary (f.data(), f.size());
                ++rowsSent;
            }
            sleepMs (5);
        }
    }
};

/** an audio thread: render() in 256-sample blocks at real-time pace, collecting the output */
struct AudioThread
{
    Radio& radio;
    std::atomic<bool> run { true };
    std::mutex m;
    std::vector<float> out;
    std::atomic<int64_t> realSamples { 0 }, calls { 0 };
    std::atomic<double> worstMs { 0 };
    std::vector<double> times;
    std::thread th;
    /** the p-th percentile of render() times so far, ms */
    double percentile (double p) { std::lock_guard<std::mutex> l (m); auto t = times; if (t.empty()) return 0; std::sort (t.begin(), t.end()); return t[(size_t) std::min<double> ((double) t.size() - 1, p * (double) t.size())]; }
    std::function<void (float*, int)> input;     // optional: the plug-in's input, pushed to the radio before render
    explicit AudioThread (Radio& r, double rate = 48000, std::function<void (float*, int)> in = {}) : radio (r), input (std::move (in))
    {
        times.reserve (1 << 16);
        th = std::thread ([this, rate]
        {
            std::vector<float> L (256), R (256), I (256);
            auto next = std::chrono::steady_clock::now();
            while (run)
            {
                if (input) { input (I.data(), 256); radio.pushInput (I.data(), 256, rate); }
                const auto t0 = std::chrono::steady_clock::now();
                const int got = radio.render (L.data(), R.data(), 256);
                const double ms = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t0).count();
                if (ms > worstMs) worstMs = ms;
                { std::lock_guard<std::mutex> l (m); if (times.size() < times.capacity()) times.push_back (ms); }
                realSamples += got; ++calls;
                { std::lock_guard<std::mutex> l (m); out.insert (out.end(), L.begin(), L.end()); }
                next += std::chrono::microseconds ((int64_t) (256 / rate * 1e6));
                std::this_thread::sleep_until (next);
            }
        });
    }
    ~AudioThread() { run = false; th.join(); }
    std::vector<float> take() { std::lock_guard<std::mutex> l (m); std::vector<float> o; o.swap (out); return o; }
};
static double toneFractionAt (const std::vector<float>& y, double f, double fs);
/** the strongest tone near f (the clock-recovery loop may shift pitch by a few 0.01 %): fraction of the power */
static double toneFraction (const std::vector<float>& y, double f, double fs, double* found = nullptr)
{
    const size_t n = std::min<size_t> (y.size(), (size_t) (fs / 2));
    const std::vector<float> tail (y.end() - (long) n, y.end());
    double best = 0, bf = f;
    for (double g = f * 0.98; g <= f * 1.02; g += 0.5) { const double v = toneFractionAt (tail, g, fs); if (v > best) { best = v; bf = g; } }
    if (found) *found = bf;
    return best;
}
static double toneFractionAt (const std::vector<float>& y, double f, double fs)
{
    double re = 0, im = 0, e = 0;
    for (size_t i = 0; i < y.size(); ++i) { const double ph = 2 * dsp::kPi * f * (double) i / fs; re += y[i] * std::cos (ph); im += y[i] * std::sin (ph); e += (double) y[i] * y[i]; }
    if (e <= 0 || y.empty()) return 0;
    const double a = 2 * std::sqrt (re * re + im * im) / (double) y.size();
    return (a * a / 2) / (e / (double) y.size());
}

//==============================================================================
static void parserChecks()
{
    std::printf ("parsers\n");
    // websocket accept key (RFC 6455's example)
    CHECK (net::websocketAccept ("dGhlIHNhbXBsZSBub25jZQ==") == "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=", "websocket accept key (RFC 6455 example)");
    {
        auto u = net::parseUrl ("21366.proxy.kiwisdr.com"); auto v = net::parseUrl ("http://82.139.82.247:8073/"); auto w = net::parseUrl ("ws://[::1]:8073/x");
        CHECK (u.valid && u.port == 80 && v.port == 8073 && v.host == "82.139.82.247" && w.host == "::1" && w.port == 8073 && w.path == "/x", "receiver addresses: host, host:port, ipv6");
    }
    // the KiwiSDR list
    const auto js = dataDir().getChildFile ("kiwisdr_com_sample.js").loadFileAsString().toStdString();
    const auto list = parseKiwiList (js);
    int withPos = 0, nl = 0;
    for (auto& s : list) { withPos += ! std::isnan (s.lat); nl += inNetherlands (s); }
    CHECK (list.size() == 40 && withPos >= 38 && nl >= 10, "KiwiSDR list (JS wrapper, trailing comma): %d receivers, %d with a position, %d in the Netherlands", (int) list.size(), withPos, nl);
    {
        StationQuery q; q.fromLat = 52.22; q.fromLon = 6.89; q.sort = StationSort::Distance;
        const auto r = queryStations (list, q);
        bool sorted = true; double prev = 0;
        for (int i : r) { const double d = distanceKm (q.fromLat, q.fromLon, list[(size_t) i].lat, list[(size_t) i].lon); if (! std::isnan (d)) { if (d + 1e-9 < prev) sorted = false; prev = d; } }
        CHECK (! r.empty() && sorted && inNetherlands (list[(size_t) r[0]]), "sorted by distance from Enschede: nearest is %s (%.0f km)", list[(size_t) r[0]].location.c_str(), distanceKm (q.fromLat, q.fromLon, list[(size_t) r[0]].lat, list[(size_t) r[0]].lon));
        StationQuery t; t.text = "NETHERLANDS"; t.sort = StationSort::Name; t.hideOffline = false;
        const auto rt = queryStations (list, t);
        bool allNl = true, byName = true;
        for (size_t i = 0; i < rt.size(); ++i) { const auto& s = list[(size_t) rt[i]]; if (! containsNoCase (s.name + s.location + s.antenna + s.url, "netherlands")) allNl = false; if (i && net::toLower (list[(size_t) rt[i - 1]].name) > net::toLower (s.name)) byName = false; }
        CHECK (rt.size() >= 8 && allNl && byName, "search 'NETHERLANDS' by name: %d matches, sorted", (int) rt.size());
        StationQuery f; f.hideFull = true; f.sort = StationSort::Users; f.coversKHz = 198;
        const auto rf = queryStations (list, f);
        bool ok = true; int prevU = -1;
        for (int i : rf) { const auto& s = list[(size_t) i]; if (s.full() || ! s.covers (198) || s.users < prevU) ok = false; prevU = s.users; }
        CHECK (ok && ! rf.empty(), "hide full, covering 198 kHz, by listeners: %d receivers", (int) rf.size());
        std::set<std::string> fav { list[3].url, list[7].url };
        StationQuery fq; fq.favouritesOnly = true; fq.favourites = &fav; fq.hideOffline = false;
        CHECK (queryStations (list, fq).size() == 2, "favourites only");
        const int d = chooseDefaultStation (list);
        CHECK (d >= 0 && inNetherlands (list[(size_t) d]) && ! list[(size_t) d].full(), "default receiver: %s", d >= 0 ? (list[(size_t) d].name + " / " + list[(size_t) d].location).c_str() : "none");
        const auto near = nearestStations (list, 51.5, -0.1, 3);
        CHECK (near.size() == 3, "3 receivers nearest London: first %s", near.empty() ? "-" : list[(size_t) near[0]].location.c_str());
    }
    // Maidenhead
    {
        double la, lo;
        CHECK (locatorToLatLon ("JO32KF", la, lo) && std::abs (la - 52.229) < 0.03 && std::abs (lo - 6.875) < 0.05 && ! locatorToLatLon ("ZZ99", la, lo), "locator JO32KF -> %.3f, %.3f", la, lo);
    }
    // websdr.org: the frameset, the rendered table, the JSON objects
    {
        const auto fr = parseWebSdrPage (dataDir().getChildFile ("websdr_org_frameset.html").loadFileAsString().toStdString());
        CHECK (fr.stations.empty() && fr.followUrl == "http://websdr.ewi.utwente.nl/org/", "websdr.org frameset -> follow %s", fr.followUrl.c_str());
        const auto d = parseWebSdrPage (dataDir().getChildFile ("websdr_org_table.html").loadFileAsString().toStdString());
        bool ok = d.stations.size() == 3;
        if (ok)
        {
            const auto& a = d.stations[0]; const auto& b = d.stations[1]; const auto& c = d.stations[2];
            ok = a.url == "http://websdr.example.net:8901/" && a.description == "Example Twente-style SDR & friends" && a.locator == "JO32KF" && a.users == 123
              && a.bands.size() == 3 && a.bands[0].antenna == "mini-whip" && a.bands[1].antenna == "mini-whip" && a.bands[2].antenna == "X-50 vertical"
              && std::abs (a.bands[2].loMHz - 144.0) < 1e-9 && a.covers (7100) && ! a.covers (50000) && std::abs (a.lat - 52.23) < 0.05
              && b.users == 7 && b.bands.size() == 2 && b.bands[0].antenna == "dipole" && b.bands[1].antenna == "delta loop"
              && c.url == "http://hf.example.com/" && c.users == 0 && c.bands.size() == 1 && c.bands[0].antenna == "long wire" && c.lat < 0;
        }
        if (! ok)
            for (auto& st : d.stations)
            {
                std::printf ("    [%s] [%s] [%s] users %d lat %.2f bands:", st.url.c_str(), st.description.c_str(), st.locator.c_str(), st.users, st.lat);
                for (auto& b : st.bands) std::printf (" %.3f-%.3f '%s'", b.loMHz, b.hiMHz, b.antenna.c_str());
                std::printf ("\n");
            }
        CHECK (ok, "websdr.org table: %d stations (popup duplicate dropped), bands, antennas across rows, users, locators", (int) d.stations.size());
        const auto j = parseWebSdrPage (dataDir().getChildFile ("websdr_list_sample.json").loadFileAsString().toStdString());
        CHECK (j.stations.size() == 2 && j.stations[0].users == 41 && j.stations[1].bands.size() == 2 && std::abs (j.stations[1].lon + 0.13) < 1e-6, "websdr.org station objects (JSON): %d", (int) j.stations.size());
        // nearest KiwiSDRs to a WebSDR
        const auto near = nearestStations (list, d.stations[0].lat, d.stations[0].lon, 5, 7100);
        CHECK (near.size() == 5 && inNetherlands (list[(size_t) near[0]]), "KiwiSDRs nearest the first WebSDR: %s, ...", near.empty() ? "-" : list[(size_t) near[0]].location.c_str());
    }
    // /status
    {
        const auto s = parseStatus ("status=active\noffline=no\nname=Test | Here\nusers=3\nusers_max=8\ngps=(51.413155, 5.459469)\nbands=0-32000000\nantenna=Active Rod\n");
        CHECK (s.valid && s.users == 3 && s.usersMax == 8 && std::abs (s.lat - 51.413) < 1e-3 && s.bandHiKHz == 32000 && s.antenna == "Active Rod", "receiver /status");
    }
    // DX labels
    {
        const auto dx = parseDxJson ("[{\"t\":4,\"n\":1},{\"g\":334,\"f\":5183.250,\"lo\":-200,\"hi\":200,\"o\":0,\"s\":0,\"fl\":65042,\"b\":0,\"e\":2400,\"c\":\"\",\"l\":\"\",\"t\":\"\",\"i\":\"STANAG%204285\",\"n\":\"8PM\"}]");
        CHECK (dx.size() == 1 && dx[0].ident == "STANAG 4285" && dx[0].notes == "8PM" && std::abs (dx[0].kHz - 5183.25) < 1e-9 && dx[0].lowCut == -200, "DX labels (MSG mkr=)");
    }
    // solar
    {
        const auto s = parseSolarXml (dataDir().getChildFile ("hamqsl_solarxml.xml").loadFileAsString());
        bool ok = s.valid && s.solarFlux == 101 && s.aIndex == 22 && s.kIndex == 3 && s.xray == "B3.4" && s.sunspots == 52 && std::abs (s.heliumLine - 108.9) < 1e-9
               && s.protonFlux == 13 && s.electronFlux == 3170 && s.aurora == 3 && std::abs (s.auroraNormalization - 1.99) < 1e-9 && std::abs (s.auroraLatitude - 65.6) < 1e-9
               && std::abs (s.solarWind - 422.4) < 1e-9 && std::abs (s.bz + 3.1) < 1e-9 && s.geomagField == "UNSETTLD" && s.signalNoise == "S2-S3" && s.muf == "NoRpt"
               && s.hf.size() == 4 && s.hf[1].band == "30m-20m" && s.hf[1].day == "Good" && s.hf[0].night == "Fair" && s.vhf.size() == 5 && s.vhfAurora == "Band Closed"
               && s.esEurope6m == "Band Closed" && s.updated == "29 Nov 2026 1759 GMT" && s.kIndexNt == "No Report";
        CHECK (ok, "hamqsl solar XML: SFI %d, SN %d, A %d, K %d (%s), X-ray %s, wind %.1f, Bz %.1f, %d HF rows, %d VHF", s.solarFlux, s.sunspots, s.aIndex, s.kIndex, SolarData::kLevel (s.kIndex),
               s.xray.toRawUTF8(), s.solarWind, s.bz, (int) s.hf.size(), (int) s.vhf.size());
        CHECK (juce::String (SolarData::kAttribution) == "Solar-terrestrial data: N0NBH, hamqsl.com" && SolarData::legend().size() == 6, "attribution and legend");
        const auto kp = parseKpJson (dataDir().getChildFile ("noaa_planetary_k_index.json").loadFileAsString());
        bool kpOk = kp.value.size() >= 50;
        for (size_t i = 0; i < kp.value.size(); ++i) if (kp.value[i] < 0 || kp.value[i] > 9 || (i && kp.timeMs[i] <= kp.timeMs[i - 1])) kpOk = false;
        CHECK (kpOk, "NOAA Kp history: %d values", (int) kp.value.size());
        CHECK (parseIsoUtc ("1970-01-02T00:00:00") == 86400000 && parseIsoUtc ("2026-11-29T17:57:00Z") == juce::Time (2026, 10, 29, 17, 57, 0, 0, false).toMilliseconds(), "ISO times");
        const auto w = parseRtswJson (dataDir().getChildFile ("noaa_rtsw_wind_sample.json").loadFileAsString(), { { "proton_speed", "km/s" }, { "proton_density", "p/cm3" } }, 3, 10);
        const auto mg = parseRtswJson (dataDir().getChildFile ("noaa_rtsw_mag_sample.json").loadFileAsString(), { { "bt", "nT" }, { "bz_gsm", "nT" } }, 3, 10);
        bool wOk = w.size() == 2 && w[0].value.size() >= 5;
        for (float v : w[0].value) if (v < 200 || v > 1500) wOk = false;
        CHECK (wOk && mg.size() == 2 && mg[1].value.size() >= 5, "NOAA solar wind: %d speed bins (%.0f km/s last), %d Bz bins", (int) w[0].value.size(), w[0].value.empty() ? 0.0 : w[0].value.back(), (int) mg[1].value.size());
    }
}

//==============================================================================
static void fakeServerChecks()
{
    std::printf ("fake KiwiSDR\n");
    FakeKiwi fk;
    CHECK (fk.start(), "fake receiver listening on %d", fk.port);
    const auto dir = juce::File (juce::String (testDir ("ns_radio_test")));
    {
        Radio radio (dir);
        radio.prepare (48000, 256);
        radio.setMode (Mode::USB);
        radio.setFrequency (7100.0);
        radio.setAgc (AgcMode::Fast, 20);
        radio.setWaterfallZoom (2); radio.setWaterfallCentre (7100);
        radio.connectTo (fk.url());
        AudioThread audio (radio);
        radio.setEnabled (true);
        const bool up = waitFor ([&] { return radio.linkState() == LinkState::Connected; }, 5000);
        CHECK (up, "connects: %s", radio.statusText().toRawUTF8());
        sleepMs (3000);
        CHECK (fk.sawSnd ("SET auth t=kiwi p=") && fk.sawSnd ("SET ident_user=neurosonde") && fk.sawSnd ("SET AR OK in=12000") && fk.sawSnd ("SET compression=0")
               && fk.sawSnd ("SET agc=0") && fk.sawSnd ("SET mod=iq low_cut=-") && std::abs (fk.lastFreq() - 7100.0) < 1e-6 && fk.keepalives >= 1 && fk.statusRequests >= 1,
               "handshake and commands: auth, ident, AR OK, IQ at %.3f kHz, server AGC off, %d keepalives", fk.lastFreq(), fk.keepalives.load());
        audio.take();
        sleepMs (2000);
        const auto y = audio.take();
        double at = 0;
        const double fr = toneFraction (y, 1000, 48000, &at);
        CHECK (audio.realSamples > 48000 && fr > 0.8 && std::abs (at - 1000) < 6, "audio: the 1 kHz tone above the dial in USB at 48 kHz (%.1f %% of the power at %.1f Hz), %.1f s of radio, buffered %.2f s",
               fr * 100, at, (double) audio.realSamples / 48000, radio.bufferedSeconds());
        // wall-clock times include the OS preempting the thread, so the check is on the typical and the 99th percentile
       #if defined(NDEBUG) && ! defined(NS_SANITIZED)
        CHECK (audio.percentile (0.5) < 0.3 && audio.percentile (0.99) < 2.0, "render() of 5.3 ms of audio: median %.3f ms, 99th percentile %.3f ms (worst %.2f ms)",
               audio.percentile (0.5), audio.percentile (0.99), audio.worstMs.load());
       #else
        std::printf ("  (debug or sanitizer build: render() median %.3f ms, worst %.2f ms, not checked)\n", audio.percentile (0.5), audio.worstMs.load());
       #endif
        // waterfall
        const bool rows = waitFor ([&] { return radio.waterfallRowsWritten() > 10; }, 3000);
        WaterfallRow row;
        const bool got = radio.waterfallRow (radio.waterfallRowsWritten() - 1, row);
        int peak = 0; for (int i = 0; i < 1024; ++i) if (row.bins[(size_t) i] > row.bins[(size_t) peak]) peak = i;
        CHECK (rows && got && row.zoom == 2 && std::abs (row.spanKHz - 7500) < 1e-6 && std::abs (row.startKHz - 3350) < 0.01 && peak == 100 && row.timeMs > 0,
               "waterfall: %lld rows, zoom %d, %.1f-%.1f kHz, peak at bin %d", (long long) radio.waterfallRowsWritten(), row.zoom, row.startKHz, row.startKHz + row.spanKHz, peak);
        CHECK (fk.sawWf ("SET zoom=2 cf=7100.000") && fk.sawWf ("SET wf_speed=") && fk.sawWf ("SET wf_comp=0") && fk.wfRefused == 0, "waterfall commands on the paired socket");
        float avg[1024], pk[1024]; double st, sp;
        radio.spectrum (avg, pk, st, sp);
        CHECK (avg[100] > -40 && avg[500] < -110 && pk[100] >= avg[100], "spectrum line: peak %.0f dB, floor %.0f dB", avg[100], avg[500]);
        const bool dxOk = waitFor ([&] { return radio.dxLabels().size() == 2; }, 3000);
        const auto dx = radio.dxLabels();
        CHECK (dxOk && dx[0].ident == "Test station" && dx[0].notes == "a note" && std::abs (dx[1].kHz - 9650) < 1e-9 && fk.sawWf ("SET MARKER db=0 min="), "DX labels from the receiver: %d", (int) dx.size());
        // meters, station info
        CHECK (std::abs (radio.sMeterDbm() + 73) < 0.2 && Radio::sUnits (radio.sMeterDbm()) == "S9", "S-meter %.1f dBm = %s, peak %.1f", radio.sMeterDbm(), Radio::sUnits (radio.sMeterDbm()).toRawUTF8(), radio.sMeterPeakDbm());
        float hist[600]; radio.sMeterHistory (hist, 600);
        CHECK (std::abs (hist[599] + 73) < 0.2, "S-meter history at 10 Hz");
        const auto info = radio.stationInfo();
        CHECK (info.valid && info.name == "Fake Kiwi | Testland" && info.users == 1 && info.usersMax == 4 && info.antenna == "dummy load", "station info: %s, %d/%d, %s", info.name.toRawUTF8(), info.users, info.usersMax, info.antenna.toRawUTF8());
        // rapid retuning
        for (int i = 0; i < 300; ++i) radio.setFrequency (7000.0 + i * 0.5);
        radio.step (+1, Step::Normal);
        const double want = radio.getFrequency();
        const bool retuned = waitFor ([&] { return std::abs (fk.lastFreq() - want) < 1e-6; }, 8000);   // (a slow machine coalesces later)
        int modCmds = 0; for (auto& c : fk.snd()) modCmds += c.rfind ("SET mod=", 0) == 0;
        CHECK (retuned && radio.linkState() == LinkState::Connected && modCmds < 100, "301 quick retunes: the receiver ends on %.3f kHz (%d commands, coalesced), still connected", fk.lastFreq(), modCmds);
        // modes and passbands while playing
        for (Mode m : { Mode::AM, Mode::AMsync, Mode::LSB, Mode::CW, Mode::FM, Mode::USB }) { radio.setMode (m); radio.widenPassband(); radio.narrowPassband(); sleepMs (60); }
        radio.setFrequency (7100.0);
        sleepMs (1500); audio.take(); sleepMs (1500);
        const auto y2 = audio.take();
        CHECK (toneFraction (y2, 1000, 48000) > 0.8, "after the retunes and mode changes the tone is back (%.1f %%)", toneFraction (y2, 1000, 48000) * 100);
        // recording
        const auto rec = radio.startRecording (dir.getChildFile ("rec"));
        sleepMs (1200);
        radio.stopRecording();
        std::unique_ptr<juce::AudioFormatReader> rd (juce::WavAudioFormat().createReaderFor (rec.createInputStream().release(), true));
        CHECK (rec.existsAsFile() && rd != nullptr && rd->lengthInSamples > 40000 && rd->sampleRate == 48000, "recorded %s (%.2f s)", rec.getFileName().toRawUTF8(), rd ? (double) rd->lengthInSamples / 48000 : 0.0);
        // disconnect / reconnect
        int okCycles = 0; double worst = 0;
        for (int c = 0; c < 4; ++c)
        {
            const auto t0 = net::nowMs();
            radio.setEnabled (false);
            const bool off = waitFor ([&] { return radio.linkState() == LinkState::Off; }, 2000);
            audio.take(); sleepMs (100);
            const auto silent = audio.take();
            float mx = 0; for (float v : silent) mx = std::max (mx, std::abs (v));
            radio.setEnabled (true);
            const bool on = waitFor ([&] { return radio.linkState() == LinkState::Connected; }, 5000);
            worst = std::max (worst, (double) (net::nowMs() - t0));
            if (off && on && mx == 0.0f) ++okCycles;
        }
        CHECK (okCycles == 4, "disconnect / reconnect 4 times (silence while off; slowest cycle %.0f ms)", worst);
        std::printf ("  (sessions on the fake receiver: %d audio, %d waterfall)\n", fk.sndConnections.load(), fk.wfConnections.load());
        // memories, logbook, state
        radio.addMemory ("first"); radio.setFrequency (9650); radio.setMode (Mode::AM); radio.addMemory ("second"); radio.addMemory ({});
        radio.moveMemory (2, 0); radio.deleteMemory (1);
        auto mem = radio.getMemories();
        radio.recallMemory (1);
        CHECK (mem.size() == 2 && mem[1].name == "second" && radio.getFrequency() == 9650 && radio.getMode() == Mode::AM, "memories: add, move, delete, recall");
        radio.addLogEntry ("PA0ABC", "loud and clear"); radio.addLogEntry ("X", "delete me"); radio.deleteLogEntry (1);
        CHECK (radio.getLog().size() == 1 && radio.getLog()[0].call == "PA0ABC" && radio.getLog()[0].utc.endsWith ("Z") && radio.logToCsv().contains ("PA0ABC"), "logbook: %s %s", radio.getLog()[0].utc.toRawUTF8(), radio.getLog()[0].receiver.toRawUTF8());
        radio.setFavourite (fk.url(), true);
        radio.toggleVfo(); radio.setFrequency (14200); radio.setMode (Mode::USB); radio.toggleVfo();
        radio.setNoiseReduction (true, 0.4f); radio.setSquelch (true, 0.2f); radio.setWaterfallSpeed (2);
        const auto state = radio.getStateJson();
        Radio other (juce::File (juce::String (testDir ("ns_radio_test2"))));
        other.setState (juce::JSON::parse (state));
        CHECK (other.getStateJson() == state && other.getVfo (1).kHz == 14200 && other.getMemories().size() == 2 && other.isFavourite (fk.url()), "state round trip (VFOs, DSP, waterfall, memories, favourites)");
        other.setEnabled (false);
        Radio reread (dir);
        CHECK (reread.getLog().size() == 1 && reread.getMemories().size() == 2, "logbook and memories persist in the data folder");
        // destroy while connected (radio goes out of scope with the audio thread stopped first)
    }
    {
        // destroy while connected, and while connecting to an address where nothing answers
        auto r = std::make_unique<Radio> (dir);
        r->prepare (44100, 512);
        r->connectTo (fk.url()); r->setEnabled (true);
        waitFor ([&] { return r->linkState() == LinkState::Connected; }, 5000);
        const auto td = net::nowMs(); r.reset();
        CHECK (net::nowMs() - td < 2000, "destroying the Radio while connected takes %lld ms", (long long) (net::nowMs() - td));
        auto b = std::make_unique<Radio> (dir); b->connectTo ("http://10.255.255.1:8073"); b->setEnabled (true);
        sleepMs (300);
        const auto tb = net::nowMs(); const auto st = b->linkState(); b.reset();
        CHECK (net::nowMs() - tb < 2000, "destroying the Radio while connecting (%s) takes %lld ms", linkStateName (st), (long long) (net::nowMs() - tb));
        sleepMs (6500);     // the abandoned connect times out and its thread ends (else the leak detector reports its socket)
    }
    // a full receiver
    {
        FakeKiwi busy; busy.statusFull = true; busy.start();
        Radio r (dir);
        r.connectTo (busy.url()); r.setEnabled (true);
        const bool told = waitFor ([&] { return r.linkState() == LinkState::Waiting; }, 4000);
        CHECK (told && r.statusText().contains ("full"), "a full receiver: %s", r.statusText().toRawUTF8());
        // and one whose /status lies: too_busy arrives on the socket
        FakeKiwi liar; liar.tooBusy = true; liar.start();
        Radio r2 (dir); r2.setAutoReconnect (false);
        r2.connectTo (liar.url()); r2.setEnabled (true);
        waitFor ([&] { return r2.linkState() == LinkState::Failed; }, 4000);
        CHECK (r2.linkState() == LinkState::Failed && (r2.statusText().containsIgnoreCase ("in use")), "too_busy: %s", r2.statusText().toRawUTF8());
    }
    // the station list from the cache (no network: a fresh cache is used as is)
    {
        const auto d2 = juce::File (juce::String (testDir ("ns_radio_test3")));
        d2.createDirectory();
        dataDir().getChildFile ("kiwisdr_com_sample.js").copyFileTo (d2.getChildFile ("kiwisdr_com.js"));
        d2.getChildFile ("kiwisdr_com.js").setLastModificationTime (juce::Time::getCurrentTime());
        Radio r (d2);
        r.refreshStationList (false);
        waitFor ([&] { return r.stations() != nullptr; }, 3000);
        StationQuery q; q.sort = StationSort::Distance;
        const auto found = r.findStations (q);
        auto list = r.stations();
        CHECK (list && list->size() == 40 && ! found.empty() && inNetherlands ((*list)[(size_t) found[0]]), "receiver list from the cache: %d, nearest %s; %s", list ? (int) list->size() : 0,
               found.empty() ? "-" : (*list)[(size_t) found[0]].name.c_str(), r.stationListStatus().toRawUTF8());
    }
}

//==============================================================================
/** what the receiver view's waterfall shows over a few seconds, read the way WaterfallView reads it: rows per
    second, how much of the view each new row covers, how often the spectrum line restarts (its average resets
    when its span changes), how much of the view the spectrum line covers, and the longest gap between rows that
    cover the view */
struct WfStats { double rowsPerSec = 0, meanCover = 0, specCover = 0, longestGapS = 0; int rows = 0, specRestarts = 0, historyResets = 0; };
static WfStats measureWaterfall (Radio& radio, double seconds)
{
    WfStats st;
    int64_t seen = radio.waterfallRowsWritten();
    const uint32_t epoch0 = radio.waterfallEpoch();
    double s0 = -1, sp = -1, coverSum = 0, specSum = 0; int specN = 0;
    const int64_t t0 = net::nowMs(); int64_t lastGood = t0, worstGap = 0;
    while (net::nowMs() - t0 < (int64_t) (seconds * 1000))
    {
        sleepMs (33);
        const auto v = radio.getWaterfallView();
        const int64_t w = radio.waterfallRowsWritten();
        for (int64_t i = std::max (seen, w - 200); i < w; ++i)
        {
            WaterfallRow r; if (! radio.waterfallRow (i, r)) continue;
            const double a = std::max (v.startKHz, r.startKHz), b = std::min (v.startKHz + v.spanKHz, r.startKHz + r.spanKHz);
            const double c = std::max (0.0, b - a) / std::max (1e-9, v.spanKHz);
            ++st.rows; coverSum += c;
            if (c >= 0.9) { worstGap = std::max (worstGap, net::nowMs() - lastGood); lastGood = net::nowMs(); }
        }
        seen = w;
        float avg[1024], pk[1024]; double a0 = 0, as = 0; radio.spectrum (avg, pk, a0, as);
        if (s0 >= 0 && (std::abs (a0 - s0) > 1e-6 || std::abs (as - sp) > 1e-6)) ++st.specRestarts;
        s0 = a0; sp = as;
        const double a = std::max (v.startKHz, a0), b = std::min (v.startKHz + v.spanKHz, a0 + as);
        specSum += std::max (0.0, b - a) / std::max (1e-9, v.spanKHz); ++specN;
    }
    worstGap = std::max (worstGap, net::nowMs() - lastGood);
    st.historyResets = (int) (radio.waterfallEpoch() - epoch0);
    st.rowsPerSec = st.rows / seconds; st.meanCover = st.rows ? coverSum / st.rows : 0; st.specCover = specN ? specSum / specN : 0; st.longestGapS = worstGap / 1000.0;
    return st;
}

//==============================================================================
static void matchChecks()
{
    std::printf ("match mode (fake KiwiSDR)\n");
    FakeKiwi fk;
    fk.start();
    Radio radio (juce::File (juce::String (testDir ("ns_radio_match"))));
    radio.prepare (48000, 256);
    radio.setMode (Mode::USB); radio.setFrequency (7100.0);
    radio.setWaterfallZoom (8); radio.setWaterfallCentre (7100.0);     // the user's view: 117 kHz around the dial
    radio.connectTo (fk.url()); radio.setEnabled (true);
    double ph = 0;
    AudioThread audio (radio, 48000, [&ph] (float* x, int n) { for (int i = 0; i < n; ++i) { x[i] = 0.2f * (float) std::sin (ph); ph += 2 * dsp::kPi * 700.0 / 48000.0; } });
    waitFor ([&] { return radio.linkState() == LinkState::Connected; }, 5000);
    match::TunerOptions o; o.voices = 1; o.followSpeed = 0.8f; o.bandwidthHz = 3000;
    radio.setMatchOptions (o);
    radio.setMatchMode (true);
    const auto t0 = net::nowMs();
    const int sndBefore = fk.sndConnections.load();
    sleepMs (5000);
    audio.take(); sleepMs (1000);
    const auto y = audio.take();
    double at = 0; const double fr = toneFraction (y, 700, 48000, &at);
    match::TunerView v; radio.getMatchView (v);
    CHECK (fr > 0.5 && std::abs (at - 700) < 15, "the radio follows a 700 Hz input: it now plays %.1f Hz (%.0f %% of its power) at %.3f kHz %s, score %.2f",
           at, fr * 100, v.chosen.dialKHz, match::sideName (v.chosen.side), v.chosen.score);
    CHECK (v.localRetunes >= 1 && radio.lastRetuneLatencyMs() < 120, "local retunes: %d (last heard %.0f ms after the decision, incl. ~40 ms of filters), server retunes %d, buffer + chain %.0f ms",
           v.localRetunes, radio.lastRetuneLatencyMs(), v.serverRetunes, radio.latencyMs());
    {
        // the receiver view while match mode scans: a live waterfall and spectrum over the search range
        const auto ws = measureWaterfall (radio, 4.0);
        std::printf ("  waterfall in match mode: %.1f rows/s, each covers %.0f %% of the view on average, spectrum line covers %.0f %% of it and restarted %d times, longest gap between rows covering the view %.2f s, history reset %d times\n",
                     ws.rowsPerSec, ws.meanCover * 100, ws.specCover * 100, ws.specRestarts, ws.longestGapS, ws.historyResets);
        CHECK (ws.rowsPerSec >= 4 && ws.meanCover > 0.95 && ws.specCover > 0.95 && ws.specRestarts == 0 && ws.longestGapS < 0.6 && ws.historyResets == 0,
               "the receiver view keeps a live waterfall + spectrum over the search range in match mode");
    }
    CHECK (fk.sawWf ("SET zoom=10 cf=") && v.atlasCoverage > 0.0f && v.curve.size() == 1024 && v.input.size() == (size_t) match::kAudioCells && v.inputHistory.size() == (size_t) match::kHistory * match::kAudioCells,
           "atlas scan (zoom 10 views; %.0f %% of the range seen), score curve, spectrograms for the visual", v.atlasCoverage * 100);
    // a second voice on the same receiver (it has room)
    o.voices = 2; radio.setMatchOptions (o);
    const bool second = waitFor ([&] { return fk.sndConnections.load() > sndBefore; }, 5000);
    sleepMs (2000);
    radio.getMatchView (v);
    CHECK (second && v.voices[1].active && ! v.voices[1].status.empty() && v.fitError <= 1.0f, "two voices: %s / %s, fit error %.2f",
           v.voices[0].status.c_str(), v.voices[1].status.c_str(), v.fitError);
    // the network's spectrum as the target
    o.targetMix = 1.0f; radio.setMatchOptions (o);
    float mel[64]; for (int i = 0; i < 64; ++i) mel[i] = -40.0f - (float) i * 0.5f;
    for (int i = 0; i < 20; ++i) { radio.setTargetMel (mel, 64, 48000); sleepMs (10); }
    radio.getMatchView (v);
    float cells[match::kAudioCells]; match::melToCells (mel, 64, 48000, cells);
    CHECK (std::abs (v.target[40] - cells[40]) < 0.5f, "targetMix 1: the target is the decoded mel spectrum (%.1f dB at 1 kHz)", v.target[40]);
    radio.setMatchMode (false);
    const bool back = waitFor ([&] { return radio.getVfo (0).kHz > 0 && fk.wfc().size() > 0; }, 1000);
    CHECK (back && net::nowMs() - t0 < 30000, "match mode off");
    const bool own = waitFor ([&] { auto c = fk.wfc(); for (auto it = c.rbegin(); it != c.rend(); ++it) if (it->rfind ("SET zoom=", 0) == 0) return it->rfind ("SET zoom=8 cf=7100", 0) == 0; return false; }, 3000);
    CHECK (own && ! radio.waterfallShowsMatch() && radio.getWaterfallView().zoom == 8 && std::abs (radio.getWaterfallView().centreKHz - 7100) < 1e-6,
           "after match mode the waterfall is the user's own view again (zoom 8 at 7100 kHz)");
}

//==============================================================================
/** a receiver that answers but sends no audio, one that refuses (nothing listening), one that is busy: the radio
    moves on to the one that works within the time limit, and says what happened */
static void advanceChecks()
{
    std::printf ("moving on from receivers that do not work (fake KiwiSDRs)\n");
    FakeKiwi silent, busy, good;
    silent.noAudio = true; busy.tooBusy = true;
    silent.start(); busy.start(); good.start();
    // a port nobody listens on
    int deadPort = 0;
    { juce::StreamingSocket s; for (int t = 0; t < 50 && deadPort == 0; ++t) { const int p = 20000 + juce::Random::getSystemRandom().nextInt (30000); if (s.createListener (p, "127.0.0.1")) deadPort = p; } s.close(); }
    const std::string dead = "http://127.0.0.1:" + std::to_string (deadPort);
    const auto dir = juce::File (juce::String (testDir ("ns_radio_advance")));
    dir.createDirectory();
    auto entry = [] (const std::string& name, const std::string& url, double lat, double lon)
    {
        return "{\"status\": \"active\", \"offline\": \"no\", \"name\": \"" + name + " | Testland\", \"url\": \"" + url + "\", \"bands\": \"0-30000000\", \"users\": \"0\", \"users_max\": \"4\", \"gps\": \"("
               + std::to_string (lat) + ", " + std::to_string (lon) + ")\", \"loc\": \"Testland\", \"antenna\": \"dummy\"},\n";
    };
    // nearest first (from Enschede): the silent one, the dead one, the busy one, the good one
    const std::string js = "var kiwisdr_com =\n[\n" + entry ("Silent", silent.url(), 52.22, 6.90) + entry ("Dead", dead, 52.30, 7.00) + entry ("Busy", busy.url(), 52.40, 7.20)
                         + entry ("Good", good.url(), 52.60, 7.60) + "];\n";
    dir.getChildFile ("kiwisdr_com.js").replaceWithText (js);
    {
        Radio radio (dir);
        radio.prepare (48000, 256);
        radio.refreshStationList (false);
        waitFor ([&] { return radio.stations() != nullptr; }, 3000);
        radio.setAutoAdvance (true);
        radio.setMode (Mode::AM); radio.setFrequency (6070);
        radio.connectTo (silent.url()); radio.setEnabled (true);
        AudioThread audio (radio, 48000);
        const auto t0 = net::nowMs();
        sleepMs (3000);
        const auto r3 = radio.linkReport();
        std::printf ("  at 3 s: %s\n", r3.text.toRawUTF8());
        CHECK (r3.phase != Radio::LinkReport::Playing && r3.text.contains ("Silent") && (r3.text.contains ("no audio yet") || r3.text.contains ("connecting")) && r3.text.contains ("8 s"),
               "while it waits, the indicator says so: \"%s\"", r3.text.toRawUTF8());
        std::vector<juce::String> moves;
        const bool there = waitFor ([&] { const auto r = radio.linkReport(); if (r.moved.isNotEmpty() && (moves.empty() || moves.back() != r.moved)) moves.push_back (r.moved);
                                          return Radio::urlKey (radio.getReceiverUrl()) == Radio::urlKey (good.url()) && r.phase == Radio::LinkReport::Playing; }, 20000);
        const double secs = (double) (net::nowMs() - t0) / 1000.0;
        for (auto& m : moves) std::printf ("  moved: %s\n", m.toRawUTF8());
        const auto rp = radio.linkReport();
        CHECK (there && secs < 8 + 6, "it reached the receiver that works after %.1f s (limit 14 s: 8 s for the silent one, then the refusing and the busy one at once): \"%s\"", secs, rp.text.toRawUTF8());
        CHECK (radio.receiverFailure (silent.url()).contains ("no audio") && radio.receiverFailure (juce::String (dead)).isNotEmpty() && radio.receiverFailure (busy.url()).contains ("in use")
                   && radio.receiverFailure (good.url()).isEmpty(),
               "failures remembered: silent \"%s\", dead \"%s\", busy \"%s\"", radio.receiverFailure (silent.url()).toRawUTF8(), radio.receiverFailure (juce::String (dead)).toRawUTF8(), radio.receiverFailure (busy.url()).toRawUTF8());
        sleepMs (3000);
        CHECK (Radio::urlKey (radio.getReceiverUrl()) == Radio::urlKey (good.url()) && radio.linkReport().phase == Radio::LinkReport::Playing && rp.text.contains ("audio flowing"),
               "it stays on the working one (no bouncing back to failed ones)");
        radio.connectTo (silent.url());
        CHECK (radio.receiverFailure (silent.url()).isEmpty(), "choosing a failed receiver yourself gives it another chance");
        radio.setEnabled (false);
    }
}

//==============================================================================
static void liveChecks()
{
    std::printf ("live (a real public KiwiSDR)\n");
    const auto dir = juce::File (juce::String (testDir ("ns_radio_live")));
    Radio radio (dir);
    radio.prepare (48000, 256);
    radio.refreshStationList (true);
    waitFor ([&] { return radio.stations() != nullptr || radio.stationListStatus().contains ("could not"); }, 25000);
    auto list = radio.stations();
    CHECK (list && list->size() > 300, "public list: %s", radio.stationListStatus().toRawUTF8());
    radio.setMode (Mode::AM); radio.setFrequency (6070);   // 49 m broadcast
    radio.setWaterfallZoom (0);
    double ph1 = 0, ph2 = 0;
    AudioThread audio (radio, 48000, [&] (float* x, int n)
    {
        for (int i = 0; i < n; ++i) { x[i] = 0.1f * (float) (std::sin (ph1) + 0.5 * std::sin (ph2)); ph1 += 2 * dsp::kPi * 440 / 48000.0; ph2 += 2 * dsp::kPi * 1250 / 48000.0; }
    });
    radio.setAutoAdvance (true);
    radio.setEnabled (true);     // picks the default receiver (and moves on from ones that do not work)
    juce::String lastMove;
    const bool up = waitFor ([&] { const auto r = radio.linkReport(); if (r.moved.isNotEmpty() && r.moved != lastMove) { lastMove = r.moved; std::printf ("  moved: %s\n", r.moved.toRawUTF8()); }
                                   return r.phase == Radio::LinkReport::Playing && radio.waterfallStatus() == "waterfall on"; }, 60000);
    CHECK (up, "connected to %s: %s", radio.getReceiverUrl().toRawUTF8(), radio.linkReport().text.toRawUTF8());
    if (up)
    {
        sleepMs (6000);
        const auto info = radio.stationInfo();
        WaterfallRow row; const bool r = radio.waterfallRow (radio.waterfallRowsWritten() - 1, row);
        double e = 0; const auto y = audio.take(); for (float v : y) e += (double) v * v;
        const double rms = y.empty() ? 0 : std::sqrt (e / (double) y.size());
        CHECK (audio.realSamples > 48000 * 3 && rms > 1e-4, "audio: %.1f s, rms %.3f, %d underruns, server rate %.3f Hz, latency %.0f ms", (double) audio.realSamples / 48000, rms, radio.underruns(), radio.serverSampleRate(), radio.latencyMs());
        CHECK (r && row.spanKHz > 1000, "waterfall: %lld rows (%s), %.0f-%.0f kHz", (long long) radio.waterfallRowsWritten(), radio.waterfallStatus().c_str(), row.startKHz, row.startKHz + row.spanKHz);
        CHECK (info.valid, "station: %s | %s | %s | %d/%d listeners", info.name.toRawUTF8(), info.location.toRawUTF8(), info.antenna.toRawUTF8(), info.users, info.usersMax);
        std::printf ("  S-meter %.1f dBm (%s), DX labels %d\n", radio.sMeterDbm(), Radio::sUnits (radio.sMeterDbm()).toRawUTF8(), (int) radio.dxLabels().size());
        // match mode on the real band (one voice, so still one connection): the input is a little chord
        match::TunerOptions o; o.voices = 1; o.followSpeed = 0.7f; o.am = true;
        radio.setMatchOptions (o);
        radio.setMatchRange (5900, 6200);          // 49 m
        radio.setMatchMode (true);
        sleepMs (8000);
        match::TunerView v; radio.getMatchView (v);
        CHECK (v.atlasCoverage > 0.3f, "match mode live: atlas %.0f %% of 5900-6200 kHz, now at %.3f kHz %s (score %.2f), %d local / %d server retunes, last heard %.0f ms after deciding, buffer + chain %.0f ms",
               v.atlasCoverage * 100, v.chosen.dialKHz, match::sideName (v.chosen.side), v.chosen.score, v.localRetunes, v.serverRetunes, v.retuneLatencyMs, radio.latencyMs());
        radio.setMatchMode (false);
    }
    radio.setEnabled (false);
    waitFor ([&] { return radio.linkState() == LinkState::Off; }, 3000);
    // one fetch of each directory and feed
    radio.refreshWebSdrList (true);
    waitFor ([&] { return radio.webSdrStatus() != "not loaded"; }, 20000);
    std::printf ("  websdr.org: %s\n", radio.webSdrStatus().toRawUTF8());
    radio.solar().refresh (true, true);
    waitFor ([&] { return ! radio.solar().busy(); }, 60000);
    const auto s = radio.solar().data();
    CHECK (s.valid, "solar: SFI %d, K %d, A %d, %s, wind %.0f km/s; Kp %d values, wind %d bins %s", s.solarFlux, s.kIndex, s.aIndex, s.updated.toRawUTF8(), s.solarWind,
           (int) radio.solar().kpHistory().value.size(), (int) radio.solar().windSpeedHistory().value.size(), radio.solar().error().toRawUTF8());
}

int main()
{
    parserChecks();
    fakeServerChecks();
    matchChecks();
    advanceChecks();
    if (juce::SystemStats::getEnvironmentVariable ("NS_RADIO_LIVE", {}) == "1") liveChecks();
    std::printf (fails ? "\n%d radio check(s) FAILED\n" : "\nall radio checks passed\n", fails);
    return fails > 0;
}
