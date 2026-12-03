// Neurosonde tests: a fake KiwiSDR on localhost (RadioTest, NeuroTest --radio-shots): /status over HTTP, /<ts>/SND
// streaming IQ of a tone 1 kHz above the dial, /<ts>/W/F rows. By default the rows are a noise floor with one peak at
// bin 100 of whatever view is asked for; with a band (FakeKiwi::band) they are that band's stations, where they are on
// the dial, at the zoom and centre asked for, changing in time as signals do.
#pragma once
#include <juce_core/juce_core.h>
#include "radio/Radio.h"
#include <functional>
#include <random>
#include <set>
#include <thread>

namespace ns::test
{
using namespace ns::radio;
inline void fakeSleepMs (int ms) { std::this_thread::sleep_for (std::chrono::milliseconds (ms)); }

/** a station on the fake band: where, what, how strong (dB over the -120 dB floor) */
struct FakeStation
{
    enum Kind { Carrier, Am, Usb, Lsb, Cw, Digital } kind = Am;
    double kHz = 7000;
    float levelDb = 40;
};
/** the dB the band puts into a waterfall bin covering [f0, f1) kHz at time t (ms): the strongest point of each
    station within it, over a -120 dB floor with a little noise */
inline float fakeBandDb (const std::vector<FakeStation>& band, double f0, double f1, int64_t tMs, std::mt19937& rng)
{
    double p = std::pow (10.0, (-120.0 + 4.0 * (double) (rng() % 1000) / 1000.0) / 10.0);
    const double t = (double) tMs / 1000.0;
    auto add = [&] (double dB) { p += std::pow (10.0, (-120.0 + dB) / 10.0); };
    auto nearest = [&] (double f) { return std::clamp (f, f0, f1); };          // the point of the bin nearest f
    for (const auto& s : band)
    {
        const double h = std::sin (s.kHz * 7.13) * 0.5 + 0.5;                   // each station its own pace
        switch (s.kind)
        {
            case FakeStation::Carrier: { const double d = std::abs (nearest (s.kHz) - s.kHz) * 1000.0; add (s.levelDb - std::min (60.0, d * d / 40.0)); break; }
            case FakeStation::Am:
            {
                const double d = std::abs (nearest (s.kHz) - s.kHz) * 1000.0;
                add (s.levelDb - std::min (60.0, d * d / 40.0));                                       // the carrier
                const double e = std::abs (nearest (s.kHz + (f1 + f0 < 2 * s.kHz ? -1 : 1) * 2.0) - s.kHz) * 1000.0;
                if (e < 4500) add (s.levelDb - 18 - e / 450.0 + 6 * std::sin (t * (1.3 + h) + e / 700.0)); // programme to 4.5 kHz
                break;
            }
            case FakeStation::Usb: case FakeStation::Lsb:
            {
                const double sign = s.kind == FakeStation::Usb ? 1 : -1;
                const double lo = s.kHz + sign * 0.3, hi = s.kHz + sign * 2.7;
                const double a = std::min (lo, hi), b = std::max (lo, hi);
                if (f1 >= a && f0 <= b && std::sin (t * (0.9 + h)) > -0.3)                                // speech, with pauses
                {
                    const double e = std::abs (nearest ((a + b) / 2) - s.kHz) * 1000.0;
                    add (s.levelDb - 10 - e / 300.0 + 8 * std::sin (t * 3.1 + e / 400.0));
                }
                break;
            }
            case FakeStation::Cw:
            {
                const double d = std::abs (nearest (s.kHz) - s.kHz) * 1000.0;
                const int dit = (int) (t * 8.0 + h * 10);
                if (((dit * 7) % 11) < 6) add (s.levelDb - std::min (60.0, d * d / 10.0));               // keyed
                break;
            }
            case FakeStation::Digital:
            {
                const int slot = (int) (t / 15.0);
                for (int k = 0; k < 5; ++k)                                                                // tones in 15 s slots
                {
                    const double fk = s.kHz + 0.2 + 0.5 * k + 0.05 * ((slot * 7 + k * 3) % 9);
                    const double d = std::abs (nearest (fk) - fk) * 1000.0;
                    if (((slot + k) % 3) != 0) add (s.levelDb - 6 * k - std::min (60.0, d * d / 4.0));
                }
                break;
            }
        }
    }
    return (float) (10.0 * std::log10 (p));
}
/** the IQ a receiver tuned to dialKHz gets from the band, samples [n0, n0 + n) at rate: each station within +-6.5 kHz
    as what it is (a carrier, an AM programme, a voice in a sideband, keyed CW, digital tones), over a little noise */
inline void fakeBandIq (const std::vector<FakeStation>& band, double dialKHz, int64_t n0, int n, double rate, std::mt19937& rng, std::complex<double>* out)
{
    constexpr double tau = 6.283185307179586;
    for (int i = 0; i < n; ++i) out[i] = { (double) ((int) (rng() % 61) - 30), (double) ((int) (rng() % 61) - 30) };
    for (const auto& s : band)
    {
        const double off = (s.kHz - dialKHz) * 1000.0;
        if (std::abs (off) > 6500) continue;
        const double A = 8000.0 * std::pow (10.0, (s.levelDb - 50.0) / 20.0), h = std::sin (s.kHz * 7.13) * 0.5 + 0.5;
        for (int i = 0; i < n; ++i)
        {
            const double t = (double) (n0 + i) / rate;
            const std::complex<double> c = std::polar (1.0, tau * off * t);
            switch (s.kind)
            {
                case FakeStation::Carrier: out[i] += A * c; break;
                case FakeStation::Am:
                {
                    const double f[5] = { 300 + 400 * h, 900, 1700 + 300 * h, 2900, 3800 };
                    double env = 1;
                    for (int k = 0; k < 5; ++k) env += 0.12 * (1 + std::sin (t * (1.3 + h) + k)) * std::cos (tau * f[k] * t + k);
                    out[i] += A * env * c;
                    break;
                }
                case FakeStation::Usb: case FakeStation::Lsb:
                {
                    if (std::sin (t * (0.9 + h)) <= -0.3) break;                                   // a pause
                    const double sign = s.kind == FakeStation::Usb ? 1 : -1, f[5] = { 400, 750, 1200, 1900, 2500 };
                    for (int k = 0; k < 5; ++k) out[i] += A * 0.35 * (0.6 + 0.4 * std::sin (t * 3.1 + k * 1.7)) * std::polar (1.0, tau * (off + sign * f[k] * (1 + 0.03 * h)) * t);
                    break;
                }
                case FakeStation::Cw: if ((((int) (t * 8.0 + h * 10)) * 7) % 11 < 6) out[i] += A * c; break;
                case FakeStation::Digital:
                {
                    const int slot = (int) (t / 15.0);
                    for (int k = 0; k < 5; ++k)
                        if (((slot + k) % 3) != 0) out[i] += A * std::pow (10.0, -0.3 * k) * std::polar (1.0, tau * (off + 200 + 500 * k + 50 * ((slot * 7 + k * 3) % 9)) * t);
                    break;
                }
            }
        }
    }
}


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
    std::vector<FakeStation> band;  // (under m) the waterfall's stations; empty: the floor and one peak at bin 100
    int rowMs = 50;                 // a waterfall row every rowMs (20 a second, like a real one at speed 3-4)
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
        if (tooBusy) { msg (ws, "too_busy=4"); fakeSleepMs (50); ws.close(); return; }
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
        double phase = 0, dial = 0; uint32_t seq = 0; int64_t sent = 0;
        std::mt19937 noise (5); std::complex<double> iq[512];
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
                if (t.rfind ("SET mod=", 0) == 0)
                {
                    newFreq = true; if (! streaming) { streaming = true; t0 = net::nowMs(); }
                    const auto p = t.find ("freq="); if (p != std::string::npos) dial = std::atof (t.c_str() + p + 5);
                }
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
                    std::vector<FakeStation> b; { std::lock_guard<std::mutex> l (m); b = band; }
                    if (! b.empty()) fakeBandIq (b, dial, sent, 512, rate, noise, iq);
                    for (int i = 0; i < 512; ++i)
                    {
                        int16_t I, Q;
                        if (b.empty())
                        {
                            I = (int16_t) std::lround (8000.0 * std::cos (phase)); Q = (int16_t) std::lround (8000.0 * std::sin (phase));
                            phase += 2 * ns::radio::dsp::kPi * toneHz / rate; if (phase > ns::radio::dsp::kPi) phase -= 2 * ns::radio::dsp::kPi;
                        }
                        else { I = (int16_t) std::clamp (std::lround (iq[i].real()), -32767L, 32767L); Q = (int16_t) std::clamp (std::lround (iq[i].imag()), -32767L, 32767L); }
                        frame.push_back ((uint8_t) ((uint16_t) I >> 8)); frame.push_back ((uint8_t) I);
                        frame.push_back ((uint8_t) ((uint16_t) Q >> 8)); frame.push_back ((uint8_t) Q);
                    }
                    if (! ws.sendBinary (frame.data(), frame.size())) break;
                    sent += 512; ++framesSent;
                }
            }
            fakeSleepMs (5);
        }
        { std::lock_guard<std::mutex> l (m); openSndTs.erase (ts); }
    }
    void wfSession (net::WebSocket& ws, const std::string& ts)
    {
        ++wfConnections;
        bool paired; { std::lock_guard<std::mutex> l (m); paired = openSndTs.count (ts) > 0; }
        if (! waitAuth (ws, wfCmds)) return;
        if (! paired) { ++wfRefused; msg (ws, "badp=5"); fakeSleepMs (50); ws.close(); return; }      // the real ones refuse an unpaired waterfall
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
                nextRow += rowMs;
                std::vector<uint8_t> f { 'W', '/', 'F', 0x20 };
                ++seq;
                for (uint32_t v : { xBin, (uint32_t) zoom, seq }) for (int i = 0; i < 4; ++i) f.push_back ((uint8_t) (v >> (8 * i)));
                std::vector<FakeStation> b; { std::lock_guard<std::mutex> l (m); b = band; }
                if (b.empty()) for (int i = 0; i < 1024; ++i) f.push_back ((uint8_t) (i == 100 ? 220 : 120 + (int) (rng() % 20)));
                else
                {
                    const double span = 30000.0 / std::pow (2.0, zoom), start = (double) xBin * 30000.0 / (1024.0 * 16384.0);
                    for (int i = 0; i < 1024; ++i)
                        f.push_back ((uint8_t) std::clamp ((int) std::lround (255.0f + fakeBandDb (b, start + i * span / 1024, start + (i + 1) * span / 1024, net::nowMs(), rng)), 1, 255));
                }
                ws.sendBinary (f.data(), f.size());
                ++rowsSent;
            }
            fakeSleepMs (5);
        }
    }
};
} // namespace ns::test
