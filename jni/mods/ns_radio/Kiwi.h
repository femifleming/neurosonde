// Neurosonde radio — the KiwiSDR client (open protocol, as kiwiclient speaks it; checked against v1.902 receivers).
// One network thread per receiver session runs both websockets: the audio socket /<ts>/SND (always IQ, a wide
// passband, the server's AGC off — demodulation is ours) and the waterfall socket /<ts>/W/F, which must carry
// the same timestamp and open after the audio one (the receiver pairs them; on its own it is refused). A second
// thread polls /status (users, name, antenna). IQ goes to the audio thread through a lock-free ring; waterfall
// rows (1024 bins, uint8, dB = byte - 255) to a ring of 1024 rows the UI reads; the receiver's DX labels
// ("SET MARKER ..." -> "MSG mkr=[json]") to a list.
#pragma once
#include "RadioDsp.h"
#include "WebSocket.h"
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>

namespace ns::radio
{
//==============================================================================
/** what a receiver's /status says (key=value lines) */
struct StationStatus
{
    std::string name, location, antenna, hardware, version, bands, grid, gpsText;
    int users = -1, usersMax = -1;
    bool offline = false, valid = false;
    double lat = std::nan (""), lon = std::nan ("");
    double bandLoKHz = 0, bandHiKHz = 30000;
    std::map<std::string, std::string> raw;
};

/** "(52.1, 6.8)" -> lat/lon */
inline bool parseGps (const std::string& s, double& lat, double& lon)
{
    double a = 0, b = 0;
    std::string t; for (char c : s) t += (c == '(' || c == ')' || c == ',') ? ' ' : c;
    if (std::sscanf (t.c_str(), "%lf %lf", &a, &b) != 2 || std::abs (a) > 90 || std::abs (b) > 180 || (a == 0 && b == 0)) return false;
    lat = a; lon = b; return true;
}
/** "0-30000000" (Hz) -> kHz range */
inline bool parseBands (const std::string& s, double& loKHz, double& hiKHz)
{
    double a = 0, b = 0;
    if (std::sscanf (s.c_str(), "%lf-%lf", &a, &b) != 2 || b <= a) return false;
    loKHz = a / 1000.0; hiKHz = b / 1000.0; return true;
}
inline StationStatus parseStatus (const std::string& text)
{
    StationStatus s;
    size_t p = 0;
    while (p < text.size())
    {
        size_t e = text.find ('\n', p); if (e == std::string::npos) e = text.size();
        const std::string line = net::trim (text.substr (p, e - p));
        p = e + 1;
        const auto eq = line.find ('=');
        if (eq == std::string::npos || eq == 0) continue;
        s.raw[line.substr (0, eq)] = line.substr (eq + 1);
    }
    auto get = [&] (const char* k) { auto it = s.raw.find (k); return it == s.raw.end() ? std::string() : it->second; };
    s.name = get ("name"); s.location = get ("loc"); s.antenna = get ("antenna"); s.hardware = get ("sdr_hw");
    s.version = get ("sw_version"); s.bands = get ("bands"); s.grid = get ("grid"); s.gpsText = get ("gps");
    if (! get ("users").empty()) s.users = std::atoi (get ("users").c_str());
    if (! get ("users_max").empty()) s.usersMax = std::atoi (get ("users_max").c_str());
    s.offline = get ("offline") == "yes" || get ("status") == "offline";
    parseGps (s.gpsText, s.lat, s.lon);
    parseBands (s.bands, s.bandLoKHz, s.bandHiKHz);
    s.valid = ! s.raw.empty() && (s.raw.count ("users") || s.raw.count ("name") || s.raw.count ("status"));
    return s;
}

/** "%2c" and "+" decoding for Kiwi message values */
inline std::string urlDecode (const std::string& s)
{
    std::string o; o.reserve (s.size());
    for (size_t i = 0; i < s.size(); ++i)
    {
        if (s[i] == '%' && i + 2 < s.size() && std::isxdigit ((unsigned char) s[i + 1]) && std::isxdigit ((unsigned char) s[i + 2]))
        { o += (char) std::strtol (s.substr (i + 1, 2).c_str(), nullptr, 16); i += 2; }
        else o += s[i];
    }
    return o;
}

//==============================================================================
struct WaterfallRow
{
    static constexpr int kBins = 1024;
    std::array<uint8_t, kBins> bins {};      // dB = byte - 255 (about -200..0 dB; the receiver's wf_cal is not applied)
    double startKHz = 0, spanKHz = 30000;    // what the row covers
    int zoom = 0;
    uint32_t seq = 0;
    int64_t timeMs = 0;                      // wall clock (ms since 1970) when it arrived
    double kHzAt (double x01) const { return startKHz + x01 * spanKHz; }
    static float dbOf (uint8_t b) { return (float) b - 255.0f; }
};

/** a label from the receiver's DX list (its own, the EiBi schedule, or the community list) */
struct DxLabel
{
    double kHz = 0;
    std::string ident, notes, params, country, language, target;
    int lowCut = 0, highCut = 0, offset = 0, flags = 0, begin = 0, end = 2400, index = -1;
};
/** parses the JSON array of "MSG mkr=" (first element is a header) */
inline std::vector<DxLabel> parseDxJson (const std::string& json)
{
    std::vector<DxLabel> out;
    const juce::var v = juce::JSON::parse (juce::String::fromUTF8 (json.c_str(), (int) json.size()));
    if (! v.isArray()) return out;
    for (const auto& e : *v.getArray())
    {
        if (! e.isObject() || ! e.hasProperty ("f") || ! e.hasProperty ("g")) continue;     // the first element is a header
        DxLabel d;
        d.kHz = (double) e["f"];
        auto str = [&] (const char* k) { return e.hasProperty (k) ? urlDecode (e[k].toString().toStdString()) : std::string(); };
        d.ident = str ("i"); d.notes = str ("n"); d.params = str ("p"); d.country = str ("c"); d.language = str ("l"); d.target = str ("t");
        d.lowCut = (int) e["lo"]; d.highCut = (int) e["hi"]; d.offset = (int) e["o"]; d.flags = (int) e["fl"];
        d.begin = (int) e["b"]; d.end = e.hasProperty ("e") ? (int) e["e"] : 2400; d.index = (int) e["g"];
        out.push_back (std::move (d));
    }
    return out;
}

/** where in the IQ stream (absolute ring position) the receiver's centre became centreKHz: the receiver flags
    the first frame at a new frequency (SND flag 0x04), so a server retune can be switched to sample-exactly */
struct CentreMarker { size_t pos = 0; double centreKHz = 0; int64_t sentMs = 0; };

enum class LinkState : int { Off = 0, Connecting, Connected, Failed, Waiting };
inline const char* linkStateName (LinkState s)
{
    switch (s)
    {
        case LinkState::Off: return "off"; case LinkState::Connecting: return "connecting"; case LinkState::Connected: return "connected";
        case LinkState::Failed: return "failed"; case LinkState::Waiting: return "waiting to retry"; default: return "";
    }
}

//==============================================================================
class KiwiClient
{
public:
    static constexpr int kRows = 1024;
    using cf = dsp::cf;

    KiwiClient() : core (std::make_shared<Core>())
    {
        auto c = core;
        sessionThread = ns::BgThread ([c] { c->run(); });
        statusThread = ns::BgThread ([c] { c->statusLoop(); });
    }
    ~KiwiClient() { shutdown (1000); }

    /** stops the threads: asks them to quit and waits up to waitMs. They poll in <= 50 ms slices; only a DNS
        lookup or a TCP connect can hold one longer, and then it is left to finish on its own (it holds its
        own reference to the shared state), so this never blocks for more than waitMs. */
    void shutdown (int waitMs)
    {
        requestQuit();
        const int64_t end = net::nowMs() + waitMs;
        for (auto* t : { &sessionThread, &statusThread })
        {
            if (! t->joinable()) continue;
            const bool session = t == &sessionThread;
            while (! core->threadDone (session) && net::nowMs() < end) std::this_thread::sleep_for (std::chrono::milliseconds (5));
            if (core->threadDone (session)) t->join(); else t->detach();
        }
    }
    void requestQuit() { core->quit = true; core->cv.notify_all(); }

    /** connect (or switch) to a receiver: "http://host:port" or "host:port" */
    void connect (const std::string& url, const std::string& password = {})
    {
        std::lock_guard<std::mutex> l (core->m);
        core->target = { url, password, true };
        ++core->desiredGen;
        core->cv.notify_all();
    }
    void disconnect()
    {
        std::lock_guard<std::mutex> l (core->m);
        core->target.enabled = false;
        ++core->desiredGen;
        core->cv.notify_all();
    }
    void setAutoReconnect (bool on) { core->autoReconnect = on; }

    /** the dial frequency; the server is asked for IQ centred on it */
    void setFrequency (double kHz)
    {
        std::lock_guard<std::mutex> l (core->m);
        if (kHz != core->freqKHz) { core->freqKHz = kHz; core->tuneDirty = true; core->lastTuneMs = net::nowMs(); }
    }
    /** zoom 0..14, centre kHz, speed 1..4 (off = no waterfall socket) */
    void setWaterfall (bool on, int zoom, double centreKHz, int speed)
    {
        std::lock_guard<std::mutex> l (core->m);
        core->wfWanted = on;
        if (zoom != core->wfZoom || centreKHz != core->wfCentre) { core->wfZoom = zoom; core->wfCentre = centreKHz; core->wfZoomDirty = true; core->dxDueMs = net::nowMs() + 600; }
        if (speed != core->wfSpeed) { core->wfSpeed = speed; core->wfSpeedDirty = true; }
    }
    /** 0 = the receiver's own list, 1 = EiBi broadcast schedule, 2 = community list; todOnly = on air now */
    void setDxDatabase (int db, bool todOnly)
    {
        std::lock_guard<std::mutex> l (core->m);
        core->dxDb = std::clamp (db, 0, 2); core->dxTod = todOnly; core->dxDueMs = net::nowMs();
    }

    LinkState state() const { return core->state.load(); }
    std::string reason() const { std::lock_guard<std::mutex> l (core->infoLock); return core->reasonText; }
    /** the receiver actually connected to (after redirects) */
    std::string connectedUrl() const { std::lock_guard<std::mutex> l (core->infoLock); return core->actualUrl; }
    std::string targetUrl() const { std::lock_guard<std::mutex> l (core->m); return core->target.url; }
    double sampleRate() const { return core->rate.load(); }
    /** changes whenever a new audio stream starts (the audio thread then flushes its state) */
    uint32_t audioSession() const { return core->audioGen.load(); }
    dsp::SpscRing<cf>& iq() { return core->fifo; }
    dsp::SpscRing<CentreMarker>& markers() { return core->markers; }
    /** the last server retune: command to first frame at the new frequency, ms (network + receiver) */
    float serverRetuneMs() const { return core->retuneMs.load(); }
    float rssi() const { return core->rssi.load(); }
    bool adcOverload() const { return net::nowMs() - core->lastOverloadMs.load() < 500; }
    double freqOffsetKHz() const { return core->freqOffset.load(); }
    int64_t framesReceived() const { return core->frames.load(); }
    int serverGainDb() const { return core->serverGain.load(); }

    /** S-meter (net thread writes, readers copy under a lock) */
    void sMeter (float& value, float& peak) const { std::lock_guard<std::mutex> l (core->meterLock); value = core->meter.value; peak = core->meter.peak; }
    void sMeterHistory (float* dst, int n) const { std::lock_guard<std::mutex> l (core->meterLock); core->meter.copyHistory (dst, n); }

    StationStatus status() const { std::lock_guard<std::mutex> l (core->infoLock); return core->status; }
    int64_t statusTimeMs() const { return core->statusTime.load(); }

    // waterfall
    std::string waterfallState() const { std::lock_guard<std::mutex> l (core->infoLock); return core->wfStateText; }
    int64_t rowsWritten() const { return core->rowsWritten.load(); }
    /** row by absolute index (rowsWritten()-1 is the newest); false if it has been overwritten */
    bool row (int64_t index, WaterfallRow& out) const
    {
        std::lock_guard<std::mutex> l (core->wfLock);
        if (index < 0 || index >= core->rowsWritten.load() || index < core->rowsWritten.load() - kRows) return false;
        out = core->rows[(size_t) (index % kRows)];
        return true;
    }
    /** spectrum line: an average of recent rows in dB (and a slowly falling peak) */
    void spectrum (float* avgDb, float* peakDb, double& startKHz, double& spanKHz) const
    {
        std::lock_guard<std::mutex> l (core->wfLock);
        for (int i = 0; i < WaterfallRow::kBins; ++i) { if (avgDb) avgDb[i] = core->specAvg[(size_t) i]; if (peakDb) peakDb[i] = core->specPeak[(size_t) i]; }
        startKHz = core->specStart; spanKHz = core->specSpan;
    }
    double bandwidthKHz() const { return core->bandwidthKHz.load(); }
    int zoomMax() const { return core->zoomMax.load(); }

    std::vector<DxLabel> dxLabels() const { std::lock_guard<std::mutex> l (core->infoLock); return core->dx; }
    uint32_t dxVersion() const { return core->dxVersion.load(); }

    /** what the fake-server tests look at */
    std::string lastSentCommand() const { std::lock_guard<std::mutex> l (core->infoLock); return core->lastCommand; }

private:
    struct Target { std::string url, password; bool enabled = false; };
    struct Outcome { std::string reason; bool retry = true; std::string redirect; };

    struct Core
    {
        // control (m)
        mutable std::mutex m;
        std::condition_variable cv;
        Target target;
        std::atomic<uint64_t> desiredGen { 0 };
        std::atomic<bool> quit { false }, autoReconnect { true };
        double freqKHz = 7100.0;
        bool tuneDirty = true, wfWanted = true, wfZoomDirty = true, wfSpeedDirty = true, dxTod = false;
        int wfZoom = 0, wfSpeed = 3, dxDb = 0;
        double wfCentre = 15000.0;
        int64_t lastTuneMs = 0, dxDueMs = 0;

        // outputs
        std::atomic<LinkState> state { LinkState::Off };
        mutable std::mutex infoLock;
        std::string reasonText = "not connected", actualUrl, wfStateText = "off", lastCommand;
        StationStatus status;
        std::atomic<int64_t> statusTime { 0 };
        std::vector<DxLabel> dx;
        std::atomic<uint32_t> dxVersion { 0 }, audioGen { 0 };
        std::atomic<double> rate { 12000.0 }, freqOffset { 0.0 }, bandwidthKHz { 30000.0 };
        std::atomic<int> zoomMax { 14 }, serverGain { 50 };
        std::atomic<float> rssi { -127.0f };
        std::atomic<int64_t> frames { 0 }, lastOverloadMs { 0 }, rowsWritten { 0 };
        dsp::SpscRing<cf> fifo { 1 << 17 };
        dsp::SpscRing<CentreMarker> markers { 256 };
        std::atomic<float> retuneMs { 0.0f };
        mutable std::mutex meterLock;
        dsp::SMeter meter;
        mutable std::mutex wfLock;
        std::vector<WaterfallRow> rows = std::vector<WaterfallRow> (kRows);
        std::array<float, WaterfallRow::kBins> specAvg {}, specPeak {};
        double specStart = 0, specSpan = 30000;
        std::atomic<bool> sessionDone { false }, statusDone { false };
        std::string statusBase;     // http://host:port to poll (infoLock)
        std::atomic<int> inactivityMins { 0 };

        bool threadDone (bool session) const { return session ? sessionDone.load() : statusDone.load(); }
        CentreMarker markerScratch;
        CentreMarker& tmpMarker (size_t pos, double kHz, int64_t sent) { markerScratch = { pos, kHz, sent }; return markerScratch; }
        void setState (LinkState s, const std::string& why)
        {
            { std::lock_guard<std::mutex> l (infoLock); reasonText = why; }
            state = s;
        }
        void setWfState (const std::string& s) { std::lock_guard<std::mutex> l (infoLock); wfStateText = s; }

        void run()
        {
            uint64_t seen = ~0ull;
            while (! quit)
            {
                Target t; uint64_t gen;
                {
                    std::unique_lock<std::mutex> l (m);
                    cv.wait_for (l, std::chrono::milliseconds (200), [&] { return quit.load() || desiredGen.load() != seen; });
                    if (quit) break;
                    if (desiredGen.load() == seen) continue;
                    t = target; gen = desiredGen.load(); seen = gen;
                }
                if (! t.enabled) { setState (LinkState::Off, "not connected"); continue; }
                int attempt = 0;
                while (! quit && desiredGen.load() == gen)
                {
                    const Outcome o = session (t, gen);
                    if (quit || desiredGen.load() != gen) break;
                    if (! o.redirect.empty()) { t.url = o.redirect; continue; }
                    if (! o.retry || ! autoReconnect) { setState (LinkState::Failed, o.reason); break; }
                    const int delay = std::min (60, 5 << std::min (attempt++, 3));
                    setState (LinkState::Waiting, o.reason + " - trying again in " + std::to_string (delay) + " s");
                    std::unique_lock<std::mutex> l (m);
                    cv.wait_for (l, std::chrono::seconds (delay), [&] { return quit.load() || desiredGen.load() != gen; });
                }
            }
            { std::lock_guard<std::mutex> l (infoLock); statusBase.clear(); }
            sessionDone = true;
        }

        /** polls /status every 60 s while connected (users, name, antenna) */
        void statusLoop()
        {
            int64_t next = 0; std::string lastBase;
            while (! quit)
            {
                std::string base;
                { std::lock_guard<std::mutex> l (infoLock); base = statusBase; }
                if (base != lastBase) { lastBase = base; next = net::nowMs() + 15000; }     // the session just fetched it
                if (! base.empty() && net::nowMs() >= next)
                {
                    next = net::nowMs() + 60000;
                    auto r = net::httpGet (base + "/status", 6000, [this] { return quit.load(); }, 1 << 20);
                    if (r.ok())
                    {
                        auto s = parseStatus (r.body);
                        if (s.valid) { std::lock_guard<std::mutex> l (infoLock); status = s; statusTime = juce::Time::currentTimeMillis(); }
                    }
                }
                std::unique_lock<std::mutex> l (m);
                cv.wait_for (l, std::chrono::milliseconds (250), [&] { return quit.load(); });
            }
            statusDone = true;
        }

        void noteCommand (const std::string& c) { std::lock_guard<std::mutex> l (infoLock); lastCommand = c; }
        bool send (net::WebSocket& ws, const std::string& c) { noteCommand (c); return ws.sendText (c); }

        Outcome session (Target t, uint64_t gen)
        {
            auto cancel = [this, gen] { return quit.load() || desiredGen.load() != gen; };
            net::Url u = net::parseUrl (t.url);
            if (! u.valid) return { "that is not a receiver address: " + t.url, false, {} };
            setState (LinkState::Connecting, "connecting to " + u.hostPort());
            { std::lock_guard<std::mutex> l (infoLock); actualUrl.clear(); dx.clear(); wfStateText = "off"; }
            ++dxVersion;

            // 1. /status: is it up, is there room (it also follows the proxy's redirects)
            auto st = net::httpGet (u.base() + "/status", 6000, cancel, 1 << 20);
            if (cancel()) return {};
            if (st.ok())
            {
                auto s = parseStatus (st.body);
                if (s.valid)
                {
                    { std::lock_guard<std::mutex> l (infoLock); status = s; statusTime = juce::Time::currentTimeMillis(); }
                    if (s.offline) return { "the receiver is offline", true, {} };
                    if (s.usersMax > 0 && s.users >= s.usersMax) return { "the receiver is full (" + std::to_string (s.users) + "/" + std::to_string (s.usersMax) + " listeners)", true, {} };
                    if (st.finalUrl.valid && st.finalUrl.scheme == "http") { u.host = st.finalUrl.host; u.port = st.finalUrl.port; }
                }
            }
            // 2. the audio socket
            const std::string ts = std::to_string (juce::Time::currentTimeMillis());
            net::Url su = u; su.path = "/" + ts + "/SND";
            net::WebSocket snd, wf;
            std::string err;
            if (! snd.connect (su, 8000, cancel, err)) return { cancel() ? std::string() : err, true, {} };
            const net::Url real = snd.connectedUrl();
            { std::lock_guard<std::mutex> l (infoLock); actualUrl = real.base(); statusBase = real.base(); }
            send (snd, "SET auth t=kiwi p=" + t.password);

            bool setupSent = false, arSent = false, streaming = false, wfSetup = false, wfFailed = false;
            int64_t lastSnd = net::nowMs(), lastKeep = 0, wfRetryAt = 0, lastTick = net::nowMs(), sessionStart = net::nowMs();
            int quietFrames = 0, gain = 50;
            uint32_t lastSeq = 0;
            std::vector<cf> buf;
            Outcome fail;
            serverGain = gain;

            bool freqPending = false;
            double pendingKHz = 0;
            int64_t pendingSent = 0;
            auto sendTuning = [&] (net::WebSocket& s)
            {
                double kHz; { std::lock_guard<std::mutex> l (m); kHz = freqKHz; tuneDirty = false; }
                freqPending = true; pendingKHz = kHz; pendingSent = net::nowMs();
                const double half = std::floor (std::min (rate.load() * 0.5 - 150.0, 10000.0));
                char c[160];
                std::snprintf (c, sizeof c, "SET mod=iq low_cut=%d high_cut=%d freq=%.3f", (int) -half, (int) half, std::max (0.0, kHz - freqOffset.load()));
                send (s, c);
            };
            auto sendGain = [&] (net::WebSocket& s)
            {
                send (s, "SET agc=0 hang=0 thresh=-100 slope=6 decay=1000 manGain=" + std::to_string (gain));
            };
            auto sendWfView = [&]
            {
                int z; double cfk;
                { std::lock_guard<std::mutex> l (m); z = wfZoom; cfk = wfCentre; wfZoomDirty = false; }
                z = std::clamp (z, 0, zoomMax.load());
                char c[96]; std::snprintf (c, sizeof c, "SET zoom=%d cf=%.3f", z, std::max (0.0, cfk - freqOffset.load()));
                send (wf, c);
            };
            auto sendDx = [&]
            {
                int db, z; double cfk; bool tod;
                { std::lock_guard<std::mutex> l (m); db = dxDb; z = wfZoom; cfk = wfCentre; tod = dxTod; dxDueMs = net::nowMs() + 5 * 60 * 1000; }
                const double span = bandwidthKHz.load() / std::pow (2.0, std::clamp (z, 0, 14));
                const double lo = std::max (0.0, cfk - span / 2), hi = lo + span;
                char c[200];
                std::snprintf (c, sizeof c, "SET MARKER db=%d min=%.3f max=%.3f zoom=%d width=1024 eibi_types_mask=0xffffffff filter_tod=%d anti_clutter=1",
                               db, lo - freqOffset.load(), hi - freqOffset.load(), z, tod ? 1 : 0);
                send (wf, c);
            };
            auto handleMsg = [&] (const std::string& text, bool fromWf) -> bool     // false = the session is over
            {
                // "MSG k=v k2=v2 ..." (values are url-encoded where they could contain spaces)
                size_t p = 4;
                while (p < text.size())
                {
                    size_t e = text.find (' ', p); if (e == std::string::npos) e = text.size();
                    const std::string kv = text.substr (p, e - p);
                    p = e + 1;
                    const auto eq = kv.find ('=');
                    const std::string k = kv.substr (0, eq), v = eq == std::string::npos ? std::string() : kv.substr (eq + 1);
                    if (k == "too_busy")
                    {
                        if (fromWf) { wfFailed = true; setWfState ("no waterfall: all " + v + " waterfall channels are busy"); return true; }
                        fail = { "all " + v + " channels of the receiver are in use", true, {} }; return false;
                    }
                    if (k == "badp")
                    {
                        const int b = std::atoi (v.c_str());
                        if (b == 0) continue;
                        if (fromWf) { wfFailed = true; setWfState ("no waterfall (refused, code " + v + ")"); return true; }
                        if (b == 1) fail = { "the receiver needs a password", false, {} };
                        else if (b == 5) fail = { "the receiver allows one connection per address (an earlier one may still be open)", true, {} };
                        else if (b == 3) fail = { "the receiver does not accept connections from this address", false, {} };
                        else fail = { "the receiver is not ready (code " + v + ")", true, {} };
                        return false;
                    }
                    if (k == "down") { fail = { "the receiver is down (being updated or restarted)", true, {} }; return false; }
                    if (k == "redirect") { fail = { "redirected", true, urlDecode (v) }; return false; }
                    if (k == "inactivity_timeout") { fail = { "the receiver disconnected after " + v + " minutes without tuning (its inactivity limit)", false, {} }; return false; }
                    if (k == "ip_limit")
                    {
                        const auto d = urlDecode (v);
                        fail = { "this address has used the receiver's daily time limit (" + d.substr (0, d.find (',')) + " min)", false, {} };
                        return false;
                    }
                    if (k == "sample_rate" && ! fromWf)
                    {
                        const double r = std::atof (v.c_str());
                        if (r > 1000 && r < 200000) rate = r;
                        if (! setupSent)
                        {
                            setupSent = true;
                            send (snd, "SET squelch=0 max=0"); send (snd, "SET genattn=0"); send (snd, "SET gen=0 mix=-1");
                            send (snd, "SET ident_user=neurosonde"); send (snd, "SET compression=0");
                            sendTuning (snd); sendGain (snd); send (snd, "SET keepalive");
                        }
                    }
                    else if (k == "audio_rate" && ! fromWf && ! arSent)
                    {
                        arSent = true;
                        const int ar = std::atoi (v.c_str());
                        send (snd, "SET AR OK in=" + std::to_string (ar > 0 ? ar : 12000) + " out=48000");
                        if (! setupSent && ar > 0) rate = ar;
                    }
                    else if (k == "version_maj")
                    {
                        const auto fo = text.find ("freq_offset=");
                        if (fo != std::string::npos) freqOffset = std::atof (text.c_str() + fo + 12);
                    }
                    else if (k == "bandwidth") { const double b = std::atof (v.c_str()); if (b > 1000) bandwidthKHz = b / 1000.0; }
                    else if (k == "zoom_max") { const int z = std::atoi (v.c_str()); if (z > 0 && z < 20) zoomMax = z; }
                    else if (k == "wf_setup" && fromWf && ! wfSetup)
                    {
                        wfSetup = true;
                        sendWfView (); send (wf, "SET maxdb=0 mindb=-100");
                        int sp; { std::lock_guard<std::mutex> l (m); sp = wfSpeed; wfSpeedDirty = false; }
                        send (wf, "SET wf_speed=" + std::to_string (std::clamp (sp, 1, 4)));
                        send (wf, "SET wf_comp=0"); send (wf, "SET keepalive");
                        setWfState ("waterfall on");
                    }
                    else if (k == "request_dx_update" && fromWf) { std::lock_guard<std::mutex> l (m); dxDueMs = net::nowMs() + 200; }
                    else if (k == "mkr" && fromWf)
                    {
                        auto labels = parseDxJson (text.substr (text.find ("mkr=") + 4));
                        { std::lock_guard<std::mutex> l (infoLock); dx = std::move (labels); }
                        ++dxVersion;
                        return true;          // the json may contain spaces: the rest of the message is consumed
                    }
                    else if (k == "load_cfg")
                    {
                        const auto j = juce::JSON::parse (juce::String (urlDecode (v)));
                        if (j.isObject() && j.hasProperty ("inactivity_timeout_mins")) inactivityMins = (int) j["inactivity_timeout_mins"];
                    }
                }
                return true;
            };
            auto handleSnd = [&] (const std::vector<uint8_t>& d)
            {
                if (d.size() < 10) return;
                const uint8_t flags = d[3];
                const uint32_t seq = (uint32_t) d[4] | (uint32_t) d[5] << 8 | (uint32_t) d[6] << 16 | (uint32_t) d[7] << 24;
                const int sm = d[8] << 8 | d[9];
                const float dbm = 0.1f * (float) sm - 127.0f;
                rssi = dbm;
                const int64_t now = net::nowMs();
                { std::lock_guard<std::mutex> l (meterLock); meter.push (dbm, (double) (now - lastTick) / 1000.0); }
                lastTick = now;
                if (flags & 0x02) lastOverloadMs = now;
                if ((flags & 0x04) && freqPending)
                {
                    markers.push (&tmpMarker (fifo.writePos(), pendingKHz, pendingSent), 1);
                    retuneMs = (float) (now - pendingSent);
                    freqPending = false;
                }
                ++frames;
                if (streaming && seq != lastSeq + 1 && seq != 0) {}   // a gap (the ring absorbs it)
                lastSeq = seq;
                if (! (flags & 0x08) || (flags & 0x10)) return;      // not IQ, or compressed: ignore
                size_t off = 10 + 10;                                 // header + GPS
                if (d.size() <= off) return;
                const size_t n = (d.size() - off) / 4;
                buf.resize (n);
                const bool le = (flags & 0x80) != 0;
                const float comp = std::pow (10.0f, (float) (50 - gain) / 20.0f) / 32768.0f;   // undo our manGain
                int peak = 0;
                for (size_t i = 0; i < n; ++i)
                {
                    const uint8_t* q = &d[off + i * 4];
                    const int16_t I = (int16_t) (le ? (q[1] << 8 | q[0]) : (q[0] << 8 | q[1]));
                    const int16_t Q = (int16_t) (le ? (q[3] << 8 | q[2]) : (q[2] << 8 | q[3]));
                    peak = std::max (peak, std::max (std::abs ((int) I), std::abs ((int) Q)));
                    buf[i] = cf ((float) I * comp, (float) Q * comp);
                }
                if (! streaming) { streaming = true; ++audioGen; setState (LinkState::Connected, "connected"); }
                fifo.push (buf.data(), (int) n);
                lastSnd = now;
                // keep the 16-bit samples in range: the server gain steps down when near clipping, up when very quiet
                if (peak > 22000 && gain > 0) { gain = std::max (0, gain - 10); sendGain (snd); serverGain = gain; quietFrames = 0; }
                else if (peak < 250 && gain < 90) { if (++quietFrames > 60) { gain = std::min (90, gain + 10); sendGain (snd); serverGain = gain; quietFrames = 0; } }
                else quietFrames = 0;
            };
            auto handleWf = [&] (const std::vector<uint8_t>& d)
            {
                if (d.size() < 16 + 64) return;
                const auto le32 = [&] (size_t o) { return (uint32_t) d[o] | (uint32_t) d[o + 1] << 8 | (uint32_t) d[o + 2] << 16 | (uint32_t) d[o + 3] << 24; };
                const uint32_t xBin = le32 (4), fz = le32 (8), seq = le32 (12);
                const int zoom = (int) (fz & 0xffff);
                const size_t n = d.size() - 16;
                WaterfallRow r;
                if (n >= (size_t) WaterfallRow::kBins) std::memcpy (r.bins.data(), &d[16], WaterfallRow::kBins);
                else imaAdpcmDecode (&d[16], n, r.bins.data());           // compressed (we ask for wf_comp=0)
                const double bw = bandwidthKHz.load();
                const double fullBins = (double) WaterfallRow::kBins * std::pow (2.0, zoomMax.load());
                r.zoom = zoom; r.seq = seq; r.timeMs = juce::Time::currentTimeMillis();
                r.spanKHz = bw / std::pow (2.0, zoom);
                r.startKHz = (double) xBin * bw / fullBins + freqOffset.load();
                std::lock_guard<std::mutex> l (wfLock);
                const int64_t idx = rowsWritten.load();
                rows[(size_t) (idx % kRows)] = r;
                const bool same = std::abs (specStart - r.startKHz) < 1e-6 && std::abs (specSpan - r.spanKHz) < 1e-6;
                for (int i = 0; i < WaterfallRow::kBins; ++i)
                {
                    const float v = WaterfallRow::dbOf (r.bins[(size_t) i]);
                    specAvg[(size_t) i] = same ? specAvg[(size_t) i] + 0.25f * (v - specAvg[(size_t) i]) : v;
                    specPeak[(size_t) i] = same ? std::max (v, specPeak[(size_t) i] - 0.3f) : v;
                }
                specStart = r.startKHz; specSpan = r.spanKHz;
                rowsWritten = idx + 1;
            };

            while (! cancel())
            {
                net::WebSocket::Message msg;
                const int r = snd.receive (msg, 20);
                if (r == net::WebSocket::kClosed)
                {
                    if (! fail.reason.empty()) break;
                    const int lim = inactivityMins.load();
                    int64_t sinceTune; { std::lock_guard<std::mutex> l (m); sinceTune = net::nowMs() - std::max (lastTuneMs, sessionStart); }
                    if (lim > 0 && sinceTune >= (int64_t) lim * 60000 - 30000)
                        fail = { "the receiver disconnected after " + std::to_string (lim) + " minutes without tuning (its inactivity limit)", false, {} };
                    else fail = { "the receiver closed the connection" + (snd.closeReason.empty() ? std::string() : " (" + snd.closeReason + ")"), true, {} };
                    break;
                }
                if (r == net::WebSocket::kMessage && msg.data.size() >= 3)
                {
                    const std::string tag (msg.data.begin(), msg.data.begin() + 3);
                    if (tag == "MSG") { if (! handleMsg (msg.text(), false)) break; }
                    else if (tag == "SND") handleSnd (msg.data);
                }
                // the waterfall: opened once the audio streams, with the same timestamp
                bool want; { std::lock_guard<std::mutex> l (m); want = wfWanted; }
                if (want && streaming && ! wf.isOpen() && ! wfFailed && net::nowMs() >= wfRetryAt)
                {
                    net::Url wu = real; wu.path = "/" + ts + "/W/F";
                    std::string werr;
                    setWfState ("opening the waterfall");
                    if (wf.connect (wu, 4000, cancel, werr)) { send (wf, "SET auth t=kiwi p=" + t.password); wfSetup = false; }
                    else { wfRetryAt = net::nowMs() + 15000; setWfState ("no waterfall: " + werr); }
                }
                if (! want && wf.isOpen()) { wf.close(); setWfState ("off"); }
                if (wf.isOpen())
                {
                    int wr;
                    while ((wr = wf.receive (msg, 0)) == net::WebSocket::kMessage)
                    {
                        if (msg.data.size() < 3) continue;
                        const std::string tag (msg.data.begin(), msg.data.begin() + 3);
                        if (tag == "MSG") handleMsg (msg.text(), true);
                        else if (tag == "W/F") handleWf (msg.data);
                    }
                    if (wr == net::WebSocket::kClosed)
                    {
                        if (! wfFailed) { setWfState ("waterfall closed by the receiver"); wfRetryAt = net::nowMs() + 15000; }
                    }
                }
                // queued commands
                bool tune, zoom, speed, dxNow;
                { std::lock_guard<std::mutex> l (m); tune = tuneDirty; zoom = wfZoomDirty; speed = wfSpeedDirty; dxNow = dxDueMs != 0 && net::nowMs() >= dxDueMs; }
                // one retune in flight at a time (its first frame is flagged); give up waiting after 1.5 s
                if (freqPending && net::nowMs() - pendingSent > 1500)
                {
                    markers.push (&tmpMarker (fifo.writePos(), pendingKHz, pendingSent), 1);
                    freqPending = false;
                }
                if (setupSent && tune && ! freqPending) sendTuning (snd);
                if (wf.isOpen() && wfSetup)
                {
                    if (zoom) sendWfView();
                    if (speed) { int sp; { std::lock_guard<std::mutex> l (m); sp = wfSpeed; wfSpeedDirty = false; } send (wf, "SET wf_speed=" + std::to_string (std::clamp (sp, 1, 4))); }
                    if (dxNow) sendDx();
                }
                const int64_t now = net::nowMs();
                if (now - lastKeep > 2000)
                {
                    lastKeep = now;
                    send (snd, "SET keepalive");
                    if (wf.isOpen()) send (wf, "SET keepalive");
                }
                if (now - lastSnd > (streaming ? 8000 : 15000))
                {
                    fail = { streaming ? "no audio from the receiver for 8 s" : "the receiver did not start streaming", true, {} };
                    break;
                }
            }
            wf.close(); snd.close();
            { std::lock_guard<std::mutex> l (infoLock); statusBase.clear(); }
            if (cancel()) return {};
            if (fail.reason.empty()) fail = { "disconnected", true, {} };
            return fail;
        }

        /** IMA ADPCM, as the Kiwi compresses waterfall rows (first samples are padding) */
        static void imaAdpcmDecode (const uint8_t* in, size_t n, uint8_t* out)
        {
            static const int steps[89] = { 7,8,9,10,11,12,13,14,16,17,19,21,23,25,28,31,34,37,41,45,50,55,60,66,73,80,88,97,107,118,130,143,157,173,190,209,230,253,279,307,
                338,371,408,449,494,544,598,658,724,796,876,963,1060,1166,1282,1411,1552,1707,1878,2066,2272,2499,2749,3024,3327,3660,4026,4428,4871,5358,5894,6484,7132,7845,
                8630,9493,10442,11487,12635,13899,15289,16818,18500,20350,22385,24623,27086,29794,32767 };
            static const int idxTab[16] = { -1,-1,-1,-1,2,4,6,8,-1,-1,-1,-1,2,4,6,8 };
            int pred = 0, index = 0;
            std::vector<uint8_t> all;
            all.reserve (n * 2);
            for (size_t i = 0; i < n * 2; ++i)
            {
                const int nib = (in[i / 2] >> ((i & 1) ? 4 : 0)) & 15;
                const int step = steps[index];
                int diff = step >> 3;
                if (nib & 1) diff += step >> 2;
                if (nib & 2) diff += step >> 1;
                if (nib & 4) diff += step;
                pred = std::clamp (pred + ((nib & 8) ? -diff : diff), -32768, 32767);
                index = std::clamp (index + idxTab[nib], 0, 88);
                all.push_back ((uint8_t) std::clamp (pred, 0, 255));
            }
            const size_t pad = all.size() > (size_t) WaterfallRow::kBins ? all.size() - (size_t) WaterfallRow::kBins : 0;
            for (int i = 0; i < WaterfallRow::kBins; ++i) out[i] = (size_t) i + pad < all.size() ? all[(size_t) i + pad] : 0;
        }
    };

    std::shared_ptr<Core> core;
    ns::BgThread sessionThread, statusThread;
};
} // namespace ns::radio
