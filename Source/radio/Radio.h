// Neurosonde radio — the receiver the plug-in uses as an optional input: a shortwave receiver with the
// WebSDR feature set, backed by the public KiwiSDR network (the WebSDR protocol itself is not used).
//
// Threads:
//   message thread  everything except render(); settings are atomics or behind a mutex the audio thread never takes
//   audio thread    prepare() (with audio stopped) and render() (realtime: no locks but try-locks, no allocation)
//   own threads     per receiver channel the KiwiSDR session + /status poller (Kiwi.h); list / directory / solar
//                   fetches (Jobs); a housekeeping thread (default receiver, re-centring after local tuning, solar
//                   refresh); the matcher thread (match mode: atlas scan, matching, voices); the WAV writer
// Tuning inside the received IQ slice is local and heard the next block; further away the receiver is retuned
// and the switch happens on the exact sample its first new frame arrives (Channel.h).
// Files in the data folder: kiwisdr_com.js (receiver list cache), websdr_org.html (directory cache),
// radio-memories.json (memories + favourites, also in the session state), radio-logbook.json, solar.xml and
// noaa-*.json (Solar.h). Recordings go to the folder passed to startRecording().
#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include "Bands.h"
#include "Channel.h"
#include "Kiwi.h"
#include "RadioDsp.h"
#include "Solar.h"
#include "SpectralTuner.h"
#include "Stations.h"

namespace ns::radio
{
using dsp::AgcMode;
using dsp::Mode;
using dsp::Passband;

struct Vfo
{
    double kHz = 7100.0;
    Mode mode = Mode::LSB;
    Passband pb = dsp::defaultPassband (Mode::LSB);
};
struct Memory
{
    juce::String name;
    double kHz = 0;
    Mode mode = Mode::AM;
    Passband pb;
};
struct LogEntry
{
    juce::String utc;          // "2026-11-29 18:03:12Z"
    double kHz = 0;
    Mode mode = Mode::AM;
    juce::String call, comment, receiver;
};
struct StationInfo
{
    juce::String name, location, antenna, url, hardware, version, bands, grid;
    int users = -1, usersMax = -1;
    double lat = std::nan (""), lon = std::nan ("");
    bool valid = false;
};
struct DspSettings
{
    AgcMode agc = AgcMode::Fast;
    float manualGainDb = 20.0f;
    bool squelch = false;  float squelchLevel = 0.3f;     // 0..1 (dsp::squelchThresholdDbm for AM/SSB/CW)
    bool nr = false;       float nrAmount = 0.6f;
    bool notch = false;
    bool nb = false;       float nbThreshold = 8.0f;
    float cwPitch = 700.0f;
    float volume = 0.8f;   bool mute = false;
};
enum class WaterfallFollow : int { Off = 0, KeepVisible, Centre };

class Radio
{
public:
    explicit Radio (juce::File dataFolderToUse)
        : folder (dataFolderToUse), ch (makeChannels()), kiwi (ch[0]->kiwi), solarFeed (dataFolderToUse), stationShared (std::make_shared<ListState>()),
          webShared (std::make_shared<WebState>())
    {
        folder.createDirectory();
        loadMemoriesFile();
        loadLogbook();
        applyVfo();
        pushWaterfall();
        recorderThread.startThread();
        housekeeping.start ([this] (const std::atomic<bool>& cancel) { while (! cancel) { housekeep(); for (int i = 0; i < 4 && ! cancel; ++i) std::this_thread::sleep_for (std::chrono::milliseconds (50)); } });
        matcher.start ([this] (const std::atomic<bool>& cancel) { while (! cancel) { const bool on = matchStep(); std::this_thread::sleep_for (std::chrono::milliseconds (on ? 10 : 50)); } });
    }
    /** never blocks for long: background work is cancelled and given ~1.2 s in all; anything still stuck in a
        DNS lookup or a TCP connect finishes on its own later (it only holds shared state) */
    ~Radio()
    {
        housekeeping.stop (2000);       // never blocks (no network)
        matcher.stop (2000);            // nor does this
        listJob.requestStop(); webJob.requestStop(); solarFeed.requestStop();
        for (auto& c : ch) c->kiwi.requestQuit();
        const int64_t end = net::nowMs() + 1200;
        auto left = [end] { return (int) std::max<int64_t> (0, end - net::nowMs()); };
        listJob.stop (left()); webJob.stop (left()); solarFeed.stop (left());
        for (auto& c : ch) c->kiwi.shutdown (left());
        stopRecording();
        recorderThread.stopThread (2000);
    }

    //==============================================================================
    // audio

    /** call with audio stopped (allocates) */
    void prepare (double hostSampleRate, int maximumBlock)
    {
        hostRate = hostSampleRate > 0 ? hostSampleRate : 48000.0;
        maxBlock = std::max (16, maximumBlock);
        mono.assign ((size_t) maxBlock, 0.0f);
        for (auto& v : voiceBuf) v.assign ((size_t) maxBlock, 0.0f);
        for (auto& c : ch) c->prepare (hostRate, maxBlock);
        for (auto& e : tuner.eq) e.prepare (hostRate);
        prepared = true;
    }

    /** realtime: fills L and R (either may be null) with the radio; returns the number of samples that are radio
        (0 when disconnected or buffering: the rest is silence). In match mode: the summed, shaped voices. */
    int render (float* L, float* R, int n)
    {
        if (n <= 0) return 0;
        if (! prepared) { clear (L, R, 0, n); return 0; }
        int done = 0, real = 0;
        while (done < n)
        {
            const int m = std::min (n - done, maxBlock);
            real += renderBlock (L ? L + done : nullptr, R ? R + done : nullptr, m);
            done += m;
        }
        return real;
    }
    /** how much audio is buffered from the receiver, in seconds (a hint) */
    float bufferedSeconds() const { return ch[0]->bufferedSeconds(); }
    /** what you hear lags the receiver by this much: the IQ buffer plus the chain's fixed delays (ms) */
    float latencyMs() const { return ch[0]->latencyMs(); }
    int underruns() const { return ch[0]->underruns(); }
    /** every voice's events, summed (diagnostics: what could be heard as a click) */
    struct VoiceEvents { int underruns = 0, trims = 0, local = 0, server = 0; };
    VoiceEvents voiceEvents() const
    {
        VoiceEvents e;
        for (auto& c : ch) if (c) { e.underruns += c->underruns(); e.trims += c->trims(); e.local += c->localRetuneCount(); e.server += c->serverRetuneCount(); }
        return e;
    }
    /** tuning inside the received slice is local (heard the next block); further away the receiver is retuned */
    float lastRetuneLatencyMs() const { return ch[0]->lastRetuneLatencyMs(); }
    int localRetunes() const { return ch[0]->localRetuneCount(); }
    int serverRetunes() const { return ch[0]->serverRetuneCount(); }
    /** the server's part of the last server retune (command to the first frame at the new frequency), ms */
    float serverRetuneMs() const { return kiwi.serverRetuneMs(); }

    //==============================================================================
    // connection

    /** on: connect to the chosen receiver (or pick a default from the list); off: disconnect */
    void setEnabled (bool on)
    {
        std::lock_guard<std::mutex> l (lock);
        enabled = on;
        if (! on) { kiwi.disconnect(); return; }
        if (receiverUrl.isNotEmpty()) kiwi.connect (receiverUrl.toStdString(), password.toStdString());
        else { wantDefault = true; refreshStationListLocked (false); }
    }
    bool isEnabled() const { std::lock_guard<std::mutex> l (lock); return enabled; }
    /** switch receiver (keeps frequency, mode, passband); "http://host:port" or "host:port" */
    void connectTo (const juce::String& url, const juce::String& pw = {})
    {
        { std::lock_guard<std::mutex> w (watchLock); failedRx.erase (urlKey (url)); pickedByUser = true; lw.key.clear(); }      // a new attempt, yours
        std::lock_guard<std::mutex> l (lock);
        receiverUrl = url.trim(); password = pw; wantDefault = false;
        if (enabled && receiverUrl.isNotEmpty()) kiwi.connect (receiverUrl.toStdString(), password.toStdString());
    }
    /** index into stations() */
    void connectToStation (int index)
    {
        auto list = stations();
        if (list && index >= 0 && index < (int) list->size()) connectTo ((*list)[(size_t) index].url);
    }
    void disconnect() { setEnabled (false); }
    /** retry now after a failure */
    void reconnect() { std::lock_guard<std::mutex> l (lock); if (enabled && receiverUrl.isNotEmpty()) kiwi.connect (receiverUrl.toStdString(), password.toStdString()); }
    void setAutoReconnect (bool on) { kiwi.setAutoReconnect (on); }

    /** a receiver that does not answer, is full or offline, sends no audio within kGiveUpMs, whose audio stops, or
        (match mode) gives no waterfall: move on to the nearest other one likely to work (in the list, covering the
        frequency, not full, not offline, not one that failed this session). Failures are remembered for the
        session; choosing a receiver yourself gives it another chance. */
    void setAutoAdvance (bool on) { autoAdvance = on; }
    static constexpr int kGiveUpMs = 8000;
    /** what the link is doing, in words, for an indicator (never stare at a frozen-looking receiver) */
    struct LinkReport
    {
        enum Phase { Off = 0, Connecting, NoAudio, Playing, Stalled, Failed } phase = Off;
        juce::String text;             // "connecting to X · 3 s", "X did not answer in 8 s - trying Y", "connected · audio flowing"
        juce::String moved;            // the last move, for a few seconds after it: "X: full - trying Y"
        bool problem = false;          // something is wrong or slow (draw it prominently)
        float seconds = 0;             // in this phase
    };
    LinkReport linkReport() const
    {
        bool en; juce::String url;
        { std::lock_guard<std::mutex> l (lock); en = enabled; url = receiverUrl; }
        const auto st = kiwi.state();
        const int64_t now = net::nowMs();
        std::lock_guard<std::mutex> l (watchLock);
        LinkReport r;
        if (now - lw.movedMs < 10000) r.moved = lw.moved;
        if (! en) { r.text = "not connected"; return r; }
        if (url.isEmpty()) { r.phase = LinkReport::Connecting; r.text = "choosing a receiver..."; return r; }
        const juce::String name = lw.key == urlKey (url) ? lw.name : receiverName (url);
        const float t = (float) (now - lw.startMs) / 1000.0f;
        const bool advance = autoAdvance.load();
        auto secs = [] (float x) { return juce::String (juce::roundToInt (std::max (0.0f, x))) + " s"; };
        if (st == LinkState::Failed || st == LinkState::Waiting)
        {
            r.phase = LinkReport::Failed; r.problem = true; r.seconds = t;
            r.text = name + ": " + juce::String (kiwi.reason()) + (advance && lw.gaveUp ? " (no other receiver left to try)" : juce::String());
        }
        else if (! lw.audio)
        {
            r.phase = st == LinkState::Connected || lw.answered ? LinkReport::NoAudio : LinkReport::Connecting; r.seconds = t;
            r.problem = t > 3.0f;
            r.text = (lw.answered ? name + " answered, no audio yet · " : "connecting to " + name + " · ") + secs (t)
                   + (advance ? (lw.gaveUp ? "   (no other receiver left to try)" : "   (another one is tried at " + secs (kGiveUpMs / 1000.0f) + ")") : juce::String());
        }
        else if (now - lw.lastFrameMs > 1500)
        {
            r.phase = LinkReport::Stalled; r.problem = true; r.seconds = (float) (now - lw.lastFrameMs) / 1000.0f;
            r.text = name + ": no audio for " + secs (r.seconds) + (advance ? "   (another one is tried at 6 s)" : juce::String());
        }
        else
        {
            r.phase = LinkReport::Playing; r.seconds = (float) (now - lw.audioSinceMs) / 1000.0f;
            r.text = "connected to " + name + " · audio flowing";
            bool wfOn; { std::lock_guard<std::mutex> l2 (lock); wfOn = wf.on; }
            if ((matchOn.load() || wfOn) && waterfallStatus() != "waterfall on")
            {
                const bool moves = advance && (matchOn.load() || ! lw.byUser);
                r.problem = r.seconds > 3.0f;
                r.text << " · no waterfall yet (" << juce::String (waterfallStatus()) << ")" << (moves ? ", another receiver is tried at 10 s" : "");
            }
        }
        return r;
    }
    /** why a receiver failed this session ("" if it has not) */
    juce::String receiverFailure (const juce::String& url) const { std::lock_guard<std::mutex> l (watchLock); auto it = failedRx.find (urlKey (url)); return it == failedRx.end() ? juce::String() : it->second; }
    int failedReceiverCount() const { std::lock_guard<std::mutex> l (watchLock); return (int) failedRx.size(); }
    /** the list's name for a receiver (or its host:port) */
    juce::String receiverName (const juce::String& url) const
    {
        const auto key = urlKey (url);
        if (auto list = stations()) for (auto& s : *list) if (urlKey (s.url) == key) { const auto n = juce::String::fromUTF8 (s.name.c_str()); return n.upToFirstOccurrenceOf (" | ", false, false).trim(); }
        return juce::String (key);
    }
    static std::string urlKey (const juce::String& url) { const auto u = net::parseUrl (url.trim().toStdString()); return u.valid ? net::toLower (u.hostPort()) : net::toLower (url.trim().toStdString()); }

    LinkState linkState() const { return kiwi.state(); }
    /** "connected", "the receiver is full (4/4 listeners) - trying again in 5 s", ... */
    juce::String statusText() const { return juce::String (kiwi.reason()); }
    juce::String getReceiverUrl() const { std::lock_guard<std::mutex> l (lock); return receiverUrl; }
    StationInfo stationInfo() const
    {
        const auto s = kiwi.status();
        StationInfo i;
        i.name = s.name; i.location = s.location; i.antenna = s.antenna; i.hardware = s.hardware; i.version = s.version;
        i.bands = s.bands; i.grid = s.grid; i.users = s.users; i.usersMax = s.usersMax; i.lat = s.lat; i.lon = s.lon; i.valid = s.valid;
        i.url = kiwi.connectedUrl().empty() ? juce::String (kiwi.targetUrl()) : juce::String (kiwi.connectedUrl());
        return i;
    }

    //==============================================================================
    // the KiwiSDR receiver list

    /** fetch the public list in the background (cached; refetched when older than 6 h, or when forced) */
    void refreshStationList (bool force = false) { std::lock_guard<std::mutex> l (lock); refreshStationListLocked (force); }
    /** the list (null until loaded); immutable, safe to keep */
    std::shared_ptr<const std::vector<KiwiStation>> stations() const { std::lock_guard<std::mutex> l (stationShared->m); return stationShared->list; }
    juce::String stationListStatus() const { std::lock_guard<std::mutex> l (stationShared->m); return stationShared->status; }
    uint32_t stationListVersion() const { std::lock_guard<std::mutex> l (stationShared->m); return stationShared->version; }
    /** filter + sort (distance from the user's location, favourites filled in) */
    std::vector<int> findStations (StationQuery q) const
    {
        auto list = stations();
        if (! list) return {};
        std::set<std::string> fav;
        {
            std::lock_guard<std::mutex> l (lock);
            for (auto& f : favourites) fav.insert (f.toStdString());
            if (std::isnan (q.fromLat)) { q.fromLat = userLat; q.fromLon = userLon; }
        }
        q.favourites = &fav;
        return queryStations (*list, q);
    }
    /** the user's location for distances (default: Enschede, near the Twente WebSDR) */
    void setUserLocation (double lat, double lon) { std::lock_guard<std::mutex> l (lock); userLat = lat; userLon = lon; }
    bool setUserLocator (const juce::String& loc) { double a, b; if (! locatorToLatLon (loc.toStdString(), a, b)) return false; setUserLocation (a, b); return true; }
    void getUserLocation (double& lat, double& lon) const { std::lock_guard<std::mutex> l (lock); lat = userLat; lon = userLon; }

    void setFavourite (const juce::String& url, bool on)
    {
        std::lock_guard<std::mutex> l (lock);
        favourites.removeString (url);
        if (on) favourites.add (url);
        saveMemoriesFile();
    }
    bool isFavourite (const juce::String& url) const { std::lock_guard<std::mutex> l (lock); return favourites.contains (url); }
    juce::StringArray getFavourites() const { std::lock_guard<std::mutex> l (lock); return favourites; }

    //==============================================================================
    // websdr.org (browse only: open in the browser, or listen to a nearby KiwiSDR here)

    void refreshWebSdrList (bool force = false)
    {
        auto w = webShared; auto f = folder;
        if (! force && webJob.running()) return;
        webJob.start ([w, f, force] (const std::atomic<bool>& cancel)
        {
            const auto cache = f.getChildFile ("websdr_org.html");
            if (cache.existsAsFile())
            {
                auto d = parseWebSdrPage (cache.loadFileAsString().toStdString());
                std::lock_guard<std::mutex> l (w->m); w->stations = d.stations; w->status = juce::String ((int) d.stations.size()) + " stations (cached)"; ++w->version;
                if (! force && juce::Time::getCurrentTime().toMilliseconds() - cache.getLastModificationTime().toMilliseconds() < 6 * 3600 * 1000 && ! d.stations.empty()) return;
            }
            std::string url = "http://websdr.org/", page;
            WebSdrDirectory d;
            for (int hop = 0; hop < 3 && ! cancel; ++hop)
            {
                auto r = net::httpGet (url, 15000, [&cancel] { return cancel.load(); }, 8 << 20);
                if (! r.ok()) { std::lock_guard<std::mutex> l (w->m); w->status = "websdr.org: " + juce::String (r.error.empty() ? "HTTP " + std::to_string (r.status) : r.error); return; }
                page = r.body;
                d = parseWebSdrPage (page);
                if (d.followUrl.empty()) break;
                url = net::resolve (r.finalUrl, d.followUrl).str();
            }
            std::lock_guard<std::mutex> l (w->m);
            if (! d.stations.empty())
            {
                f.getChildFile ("websdr_org.html").replaceWithText (juce::String::fromUTF8 (page.data(), (int) page.size()));
                w->stations = d.stations; w->status = juce::String ((int) d.stations.size()) + " stations";
            }
            else if (w->stations.empty())
                w->status = "websdr.org builds its station table in the browser; open it there, or load a saved copy of the page";
            ++w->version;
        });
    }
    /** a saved copy of the websdr.org list page (File > Save Page As in a browser) */
    bool loadWebSdrPage (const juce::File& savedPage)
    {
        auto d = parseWebSdrPage (savedPage.loadFileAsString().toStdString());
        if (d.stations.empty()) return false;
        savedPage.copyFileTo (folder.getChildFile ("websdr_org.html"));
        std::lock_guard<std::mutex> l (webShared->m);
        webShared->stations = d.stations; webShared->status = juce::String ((int) d.stations.size()) + " stations (from " + savedPage.getFileName() + ")"; ++webShared->version;
        return true;
    }
    std::vector<WebSdrStation> webSdrStations() const { std::lock_guard<std::mutex> l (webShared->m); return webShared->stations; }
    juce::String webSdrStatus() const { std::lock_guard<std::mutex> l (webShared->m); return webShared->status; }
    uint32_t webSdrVersion() const { std::lock_guard<std::mutex> l (webShared->m); return webShared->version; }
    bool openWebSdrInBrowser (int index) const
    {
        const auto st = webSdrStations();
        if (index < 0 || index >= (int) st.size()) return false;
        return juce::URL (juce::String (st[(size_t) index].url)).launchInDefaultBrowser();
    }
    /** the KiwiSDRs nearest a WebSDR (indices into stations()), preferring ones covering kHz if >= 0 */
    std::vector<int> kiwisNearWebSdr (int index, int k = 5, double kHz = -1) const
    {
        const auto st = webSdrStations();
        auto list = stations();
        if (! list || index < 0 || index >= (int) st.size() || std::isnan (st[(size_t) index].lat)) return {};
        return nearestStations (*list, st[(size_t) index].lat, st[(size_t) index].lon, k, kHz);
    }

    //==============================================================================
    // tuning (the active VFO)

    void setFrequency (double kHz)
    {
        std::lock_guard<std::mutex> l (lock);
        vfo[(size_t) active].kHz = std::clamp (kHz, 0.0, 32000.0);
        applyVfo();
        followWaterfall();
    }
    double getFrequency() const { std::lock_guard<std::mutex> l (lock); return vfo[(size_t) active].kHz; }
    /** WebSDR-style keys: Fine (shift), Normal (j/k, arrows), Coarse (ctrl) */
    void step (int direction, Step size)
    {
        std::lock_guard<std::mutex> l (lock);
        auto& v = vfo[(size_t) active];
        v.kHz = std::clamp (stepFrom (v.kHz, direction, size, v.mode), 0.0, 32000.0);
        applyVfo(); followWaterfall();
    }
    /** also sets the mode's default passband */
    void setMode (Mode m)
    {
        std::lock_guard<std::mutex> l (lock);
        auto& v = vfo[(size_t) active];
        v.mode = m; v.pb = dsp::defaultPassband (m);
        applyVfo();
    }
    Mode getMode() const { std::lock_guard<std::mutex> l (lock); return vfo[(size_t) active].mode; }
    void setPassband (float lo, float hi)
    {
        std::lock_guard<std::mutex> l (lock);
        auto& v = vfo[(size_t) active];
        const float ny = (float) (kiwi.sampleRate() * 0.49);
        lo = std::clamp (lo, -ny, ny); hi = std::clamp (hi, -ny, ny);
        if (hi - lo < 50.0f) { const float c = 0.5f * (lo + hi); lo = c - 25.0f; hi = c + 25.0f; }
        v.pb = { lo, hi };
        applyVfo();
    }
    Passband getPassband() const { std::lock_guard<std::mutex> l (lock); return vfo[(size_t) active].pb; }
    /** x1.1 / /1.1 around the passband's inner edge for SSB, its centre otherwise (as WebSDR does) */
    void widenPassband (float factor = 1.1f) { scalePassband (factor); }
    void narrowPassband (float factor = 1.1f) { scalePassband (1.0f / factor); }
    void resetPassband() { std::lock_guard<std::mutex> l (lock); auto& v = vfo[(size_t) active]; v.pb = dsp::defaultPassband (v.mode); applyVfo(); }
    /** tune to bandPresets()[index] in its mode */
    void tunePreset (int index)
    {
        const auto& p = bandPresets();
        if (index < 0 || index >= (int) p.size()) return;
        std::lock_guard<std::mutex> l (lock);
        auto& v = vfo[(size_t) active];
        v.kHz = p[(size_t) index].tuneKHz; v.mode = p[(size_t) index].mode; v.pb = dsp::defaultPassband (v.mode);
        applyVfo(); followWaterfall (true);
    }

    // VFOs A (0) and B (1)
    int activeVfo() const { std::lock_guard<std::mutex> l (lock); return active; }
    void selectVfo (int which) { std::lock_guard<std::mutex> l (lock); active = std::clamp (which, 0, 1); applyVfo(); followWaterfall(); }
    void toggleVfo() { std::lock_guard<std::mutex> l (lock); active = 1 - active; applyVfo(); followWaterfall(); }
    /** "A=B": the other VFO takes the active one's settings */
    void equalizeVfos() { std::lock_guard<std::mutex> l (lock); vfo[(size_t) (1 - active)] = vfo[(size_t) active]; }
    Vfo getVfo (int which) const { std::lock_guard<std::mutex> l (lock); return vfo[(size_t) std::clamp (which, 0, 1)]; }

    //==============================================================================
    // receiver DSP

    void setAgc (AgcMode m, float manualGainDb) { dspa.agc = (int) m; dspa.manualGainDb = manualGainDb; }
    void setSquelch (bool on, float level01) { dspa.squelch = on; dspa.squelchLevel = std::clamp (level01, 0.0f, 1.0f); }
    void setNoiseReduction (bool on, float amount01) { dspa.nr = on; dspa.nrAmount = std::clamp (amount01, 0.0f, 1.0f); }
    void setAutoNotch (bool on) { dspa.notch = on; }
    void setNoiseBlanker (bool on, float threshold) { dspa.nb = on; dspa.nbThreshold = std::clamp (threshold, 2.0f, 50.0f); }
    void setCwPitch (float hz) { dspa.cwPitch = std::clamp (hz, 200.0f, 2000.0f); }
    /** linear gain 0..2 */
    void setVolume (float v) { dspa.volume = std::clamp (v, 0.0f, 2.0f); }
    void setMute (bool m) { dspa.mute = m; }
    DspSettings getDspSettings() const
    {
        DspSettings d;
        d.agc = (AgcMode) dspa.agc.load(); d.manualGainDb = dspa.manualGainDb; d.squelch = dspa.squelch; d.squelchLevel = dspa.squelchLevel;
        d.nr = dspa.nr; d.nrAmount = dspa.nrAmount; d.notch = dspa.notch; d.nb = dspa.nb; d.nbThreshold = dspa.nbThreshold;
        d.cwPitch = dspa.cwPitch; d.volume = dspa.volume; d.mute = dspa.mute;
        return d;
    }
    void setDspSettings (const DspSettings& d)
    {
        setAgc (d.agc, d.manualGainDb); setSquelch (d.squelch, d.squelchLevel); setNoiseReduction (d.nr, d.nrAmount);
        setAutoNotch (d.notch); setNoiseBlanker (d.nb, d.nbThreshold); setCwPitch (d.cwPitch); setVolume (d.volume); setMute (d.mute);
    }

    //==============================================================================
    // meters

    float sMeterDbm() const { float v, p; kiwi.sMeter (v, p); return v; }
    float sMeterPeakDbm() const { float v, p; kiwi.sMeter (v, p); return p; }
    static juce::String sUnits (float dBm) { char b[16]; dsp::sUnitsText (dBm, b, sizeof b); return b; }
    /** oldest first, 10 values a second, up to 600 */
    void sMeterHistory (float* dst, int n) const { kiwi.sMeterHistory (dst, n); }
    /** the local passband's level, calibrated to the receiver's S-meter (dBm) */
    float passbandDbm() const { return ch[0]->passbandDbm(); }
    bool squelchOpen() const { return ch[0]->squelchOpen(); }
    /** AM sync: the carrier offset the PLL is tracking, and whether it is locked */
    float syncOffsetHz() const { return ch[0]->syncOffsetHz(); }
    bool syncLocked() const { return ch[0]->syncLocked(); }
    bool adcOverload() const { return kiwi.adcOverload(); }
    double serverSampleRate() const { return kiwi.sampleRate(); }

    //==============================================================================
    // waterfall + spectrum (rows come from the receiver; contrast is the UI's, from the min/max dB here)

    void setWaterfall (bool on) { std::lock_guard<std::mutex> l (lock); wf.on = on; pushWaterfall(); }
    void setWaterfallZoom (int z) { std::lock_guard<std::mutex> l (lock); wf.zoom = std::clamp (z, 0, kiwi.zoomMax()); clampCentre(); pushWaterfall(); }
    void setWaterfallCentre (double kHz) { std::lock_guard<std::mutex> l (lock); wf.centre = kHz; clampCentre(); pushWaterfall(); }
    /** zoom and centre at once (one request to the receiver; the view kept inside its band) */
    void setWaterfallView (int z, double centreKHz) { std::lock_guard<std::mutex> l (lock); wf.zoom = std::clamp (z, 0, kiwi.zoomMax()); wf.centre = centreKHz; clampCentre(); pushWaterfall(); }
    /** 1 (slow) .. 4 (fast, ~23 rows a second) */
    void setWaterfallSpeed (int s) { std::lock_guard<std::mutex> l (lock); wf.speed = std::clamp (s, 1, 4); pushWaterfall(); }
    void setWaterfallFollow (WaterfallFollow f) { std::lock_guard<std::mutex> l (lock); wf.follow = f; followWaterfall(); }
    /** UI-side contrast: the dB mapped to the bottom and top of the colour scale */
    void setWaterfallRange (float minDb, float maxDb) { std::lock_guard<std::mutex> l (lock); wf.minDb = std::min (minDb, maxDb - 1); wf.maxDb = maxDb; }
    void setDxDatabase (int db, bool onAirNowOnly) { std::lock_guard<std::mutex> l (lock); wf.dxDb = db; wf.dxTod = onAirNowOnly; kiwi.setDxDatabase (db, onAirNowOnly); }
    struct WaterfallView { bool on; int zoom, speed, zoomMax, dxDb; double centreKHz, startKHz, spanKHz, bandwidthKHz; float minDb, maxDb; WaterfallFollow follow; bool dxOnAirOnly; };
    /** what the receiver view shows. While match mode scans the band, the view is the search range (see
        waterfallShowsMatch()); the zoom / centre asked for are kept and come back when it stops. */
    WaterfallView getWaterfallView() const
    {
        std::lock_guard<std::mutex> l (lock);
        const double bw = kiwi.bandwidthKHz(), span = bw / std::pow (2.0, wf.zoom);
        const double start = std::clamp (wf.centre - span / 2, 0.0, std::max (0.0, bw - span));
        if (wfScan.load())
        {
            std::lock_guard<std::mutex> m2 (mw.m);
            if (mw.hi > mw.lo) return { true, wf.zoom, wf.speed, kiwi.zoomMax(), wf.dxDb, 0.5 * (mw.lo + mw.hi), mw.lo, mw.hi - mw.lo, bw, wf.minDb, wf.maxDb, wf.follow, wf.dxTod };
        }
        return { wf.on, wf.zoom, wf.speed, kiwi.zoomMax(), wf.dxDb, wf.centre, start, span, bw, wf.minDb, wf.maxDb, wf.follow, wf.dxTod };
    }
    /** the requested view: x in 0..1 across it <-> kHz */
    double xToKHz (double x01) const { const auto v = getWaterfallView(); return v.startKHz + x01 * v.spanKHz; }
    double kHzToX (double kHz) const { const auto v = getWaterfallView(); return (kHz - v.startKHz) / v.spanKHz; }
    /** rows: index rowsWritten()-1 is the newest; each carries its own start/span and arrival time. While match mode
        scans the band (waterfallShowsMatch()) these are the search range's rows, put together from the scan's views
        (each part of the range keeps its latest view until the scan comes round again) at the speed set; the
        counter then is a different one: waterfallEpoch() changes whenever the source does. */
    int64_t waterfallRowsWritten() const { if (wfScan.load()) { std::lock_guard<std::mutex> l (mw.m); return mw.written; } return kiwi.rowsWritten(); }
    bool waterfallRow (int64_t index, WaterfallRow& row) const
    {
        if (! wfScan.load()) return kiwi.row (index, row);
        std::lock_guard<std::mutex> l (mw.m);
        if (index < 0 || index >= mw.written || index < mw.written - (int64_t) mw.rows.size()) return false;
        row = mw.rows[(size_t) (index % (int64_t) mw.rows.size())];
        return true;
    }
    static constexpr int waterfallRowCapacity() { return KiwiClient::kRows; }
    /** spectrum line (1024 values, dB): a running average and a falling peak of the latest rows (in match mode: of
        the search range, each part averaged over the scan's passes) */
    void spectrum (float* avgDb, float* peakDb, double& startKHz, double& spanKHz) const
    {
        if (! wfScan.load()) { kiwi.spectrum (avgDb, peakDb, startKHz, spanKHz); return; }
        std::lock_guard<std::mutex> l (mw.m);
        for (int i = 0; i < WaterfallRow::kBins; ++i) { if (avgDb) avgDb[i] = mw.avg[(size_t) i]; if (peakDb) peakDb[i] = mw.peak[(size_t) i]; }
        startKHz = mw.lo; spanKHz = mw.hi - mw.lo;
    }
    /** true while match mode owns the waterfall (it scans the search range): the view then shows that range */
    bool waterfallShowsMatch() const { return wfScan.load(); }
    /** changes when the rows' source changes (match mode's range view <-> the receiver's own) */
    uint32_t waterfallEpoch() const { return wfEpoch.load(); }
    /** where each voice is tuned (for markers on the waterfall); only voices in use are active */
    struct VoiceTuning { bool active = false; double kHz = 0; Mode mode = Mode::USB; Passband pb; };
    std::array<VoiceTuning, 4> voiceTunings() const
    {
        std::array<VoiceTuning, 4> t;
        const bool on = matchOn.load(); const int V = matchVoices.load();
        for (int v = 0; v < 4; ++v)
            t[(size_t) v] = { on && v < V, ch[(size_t) v]->dialKHz(), ch[(size_t) v]->mode(), ch[(size_t) v]->passband() };
        return t;
    }
    std::string waterfallStatus() const { return kiwi.waterfallState(); }
    /** the receiver's DX labels for the current view (kHz, ident, notes...) */
    std::vector<DxLabel> dxLabels() const { return kiwi.dxLabels(); }
    uint32_t dxVersion() const { return kiwi.dxVersion(); }
    /** band-plan segments (Bands.h) overlapping a range, for the strip under the waterfall */
    static std::vector<int> bandPlanSegments (double loKHz, double hiKHz) { return bandPlanIn (loKHz, hiKHz); }

    //==============================================================================
    // memories

    void addMemory (const juce::String& name)
    {
        std::lock_guard<std::mutex> l (lock);
        const auto& v = vfo[(size_t) active];
        memories.push_back ({ name.isNotEmpty() ? name : juce::String (v.kHz, 3) + " kHz " + dsp::modeName (v.mode), v.kHz, v.mode, v.pb });
        saveMemoriesFile();
    }
    void recallMemory (int i)
    {
        std::lock_guard<std::mutex> l (lock);
        if (i < 0 || i >= (int) memories.size()) return;
        auto& v = vfo[(size_t) active];
        v.kHz = memories[(size_t) i].kHz; v.mode = memories[(size_t) i].mode; v.pb = memories[(size_t) i].pb;
        applyVfo(); followWaterfall (true);
    }
    void deleteMemory (int i) { std::lock_guard<std::mutex> l (lock); if (i >= 0 && i < (int) memories.size()) { memories.erase (memories.begin() + i); saveMemoriesFile(); } }
    void renameMemory (int i, const juce::String& name) { std::lock_guard<std::mutex> l (lock); if (i >= 0 && i < (int) memories.size()) { memories[(size_t) i].name = name; saveMemoriesFile(); } }
    void moveMemory (int from, int to)
    {
        std::lock_guard<std::mutex> l (lock);
        const int n = (int) memories.size();
        if (from < 0 || from >= n || to < 0 || to >= n || from == to) return;
        auto m = memories[(size_t) from];
        memories.erase (memories.begin() + from);
        memories.insert (memories.begin() + to, m);
        saveMemoriesFile();
    }
    std::vector<Memory> getMemories() const { std::lock_guard<std::mutex> l (lock); return memories; }
    juce::String memoriesToString() const { std::lock_guard<std::mutex> l (lock); return juce::JSON::toString (memoriesVar(), true); }
    bool memoriesFromString (const juce::String& s)
    {
        const auto v = juce::JSON::parse (s);
        if (! v.isArray()) return false;
        std::lock_guard<std::mutex> l (lock);
        memories = memoriesFromVar (v);
        saveMemoriesFile();
        return true;
    }

    //==============================================================================
    // logbook (radio-logbook.json in the data folder)

    void addLogEntry (const juce::String& call, const juce::String& comment)
    {
        std::lock_guard<std::mutex> l (lock);
        const auto& v = vfo[(size_t) active];
        const auto st = kiwi.status();
        const juce::String rxName = st.name.empty() ? receiverUrl : juce::String (st.name) + " (" + receiverUrl + ")";
        logbook.push_back ({ utcNow(), v.kHz, v.mode, call, comment, rxName });
        saveLogbook();
    }
    void deleteLogEntry (int i) { std::lock_guard<std::mutex> l (lock); if (i >= 0 && i < (int) logbook.size()) { logbook.erase (logbook.begin() + i); saveLogbook(); } }
    void clearLog() { std::lock_guard<std::mutex> l (lock); logbook.clear(); saveLogbook(); }
    std::vector<LogEntry> getLog() const { std::lock_guard<std::mutex> l (lock); return logbook; }
    juce::String logToString() const { std::lock_guard<std::mutex> l (lock); return juce::JSON::toString (logVar(), true); }
    bool logFromString (const juce::String& s)
    {
        const auto v = juce::JSON::parse (s);
        if (! v.isArray()) return false;
        std::lock_guard<std::mutex> l (lock);
        logbook = logFromVar (v); saveLogbook();
        return true;
    }
    /** CSV for a spreadsheet */
    juce::String logToCsv() const
    {
        std::lock_guard<std::mutex> l (lock);
        juce::String s = "utc,kHz,mode,call,comment,receiver\n";
        auto q = [] (const juce::String& x) { return "\"" + x.replace ("\"", "\"\"") + "\""; };
        for (auto& e : logbook) s << q (e.utc) << "," << juce::String (e.kHz, 3) << "," << dsp::modeName (e.mode) << "," << q (e.call) << "," << q (e.comment) << "," << q (e.receiver) << "\n";
        return s;
    }

    //==============================================================================
    // recording the radio's audio (host rate, mono, 24-bit WAV)

    /** returns the file, or {} on failure */
    juce::File startRecording (const juce::File& outputFolder)
    {
        stopRecording();
        outputFolder.createDirectory();
        double kHz; Mode m;
        { std::lock_guard<std::mutex> l (lock); kHz = vfo[(size_t) active].kHz; m = vfo[(size_t) active].mode; }
        const auto name = "Neurosonde radio " + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H-%M-%S") + " " + juce::String (kHz, 1) + " kHz " + dsp::modeName (m) + ".wav";
        auto file = outputFolder.getNonexistentChildFile (name.upToLastOccurrenceOf (".wav", false, false), ".wav");
        std::unique_ptr<juce::OutputStream> os (file.createOutputStream().release());
        if (os == nullptr) return {};
        juce::WavAudioFormat wav;
        auto writer = wav.createWriterFor (os, juce::AudioFormatWriterOptions().withSampleRate (hostRate).withNumChannels (1).withBitsPerSample (24));
        if (writer == nullptr) return {};
        auto threaded = std::make_unique<juce::AudioFormatWriter::ThreadedWriter> (writer.release(), recorderThread, 1 << 16);
        {
            const juce::SpinLock::ScopedLockType l (writerLock);
            activeWriter = std::move (threaded);
        }
        recordedSamples = 0;
        recordingFile = file;
        return file;
    }
    void stopRecording()
    {
        std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> w;
        {
            const juce::SpinLock::ScopedLockType l (writerLock);
            w = std::move (activeWriter);
        }
        w.reset();       // flushes and closes the file
    }
    bool isRecording() const { const juce::SpinLock::ScopedLockType l (writerLock); return activeWriter != nullptr; }
    double recordedSeconds() const { return (double) recordedSamples.load() / hostRate; }
    juce::File recordingFileName() const { return recordingFile; }

    //==============================================================================
    // solar-terrestrial data (attribution: SolarData::kAttribution, SolarData::kNoaaAttribution)

    SolarFeed& solar() { return solarFeed; }
    void setSolarEnabled (bool on) { solarOn = on; }

    //==============================================================================
    // match mode: the radio as a synthesis engine (SpectralTuner.h). The input's spectrum (or the network's
    // decoded one) is matched against the band; 1-4 voices (receivers) tune themselves to where the band sounds
    // like it, each shaped so their sum follows the target. render() then plays the voices. The waterfall of
    // the main receiver is used to scan the search range while it is on.

    void setMatchMode (bool on)
    {
        if (on && ! matchOn.load())
        {
            std::lock_guard<std::mutex> l (lock);
            const auto& v = vfo[(size_t) active];
            tuner.setCurrent (0, v.kHz, v.mode == Mode::LSB ? match::Side::LSB : v.mode == Mode::USB ? match::Side::USB : match::Side::AM);
            // a range chosen (a band) is kept; otherwise the search is around the dial
            if (! matchRangeSet) { tuner.setRange (std::max (0.0, v.kHz - 150.0), v.kHz + 150.0); }
        }
        matchOn = on;
    }
    bool isMatchMode() const { return matchOn.load(); }
    void setMatchOptions (const match::TunerOptions& o) { tuner.setOptions (o); matchVoices = std::clamp (o.voices, 1, 4); matchShaping = o.shaping; }
    match::TunerOptions getMatchOptions() const { return tuner.options(); }
    /** the RF range searched (kHz; up to a few MHz: wider ranges refresh more slowly) */
    void setMatchRange (double loKHz, double hiKHz) { matchRangeSet = true; tuner.setRange (loKHz, hiKHz); }
    void getMatchRange (double& lo, double& hi) const { tuner.rangeOf (lo, hi); }
    /** the range of bandPresets()[index] (a band) */
    void setMatchRangeToBand (int index)
    {
        const auto& p = bandPresets();
        if (index < 0 || index >= (int) p.size()) return;
        const auto& b = p[(size_t) index];
        if (b.hiKHz > b.loKHz) setMatchRange (b.loKHz, b.hiKHz); else setMatchRange (b.tuneKHz - 50, b.tuneKHz + 50);
    }
    /** realtime: the audio to match (mono, any rate) */
    void pushInput (const float* monoIn, int n, double rate) { tuner.input.push (monoIn, n, rate); }
    /** the network's decoded spectrum, 64 mel bands in dB (Source/dsp/Analysis.h layout); cheap, never blocks */
    void setTargetMel (const float* melDb, int nMel, double analysisRate = 0) { tuner.setTargetMel (melDb, nMel, analysisRate); }
    /** everything the match visual shows (input / target / radio spectra and histories, score curve, candidates,
        voices, retune counts and latency) */
    void getMatchView (match::TunerView& v) const { tuner.view (v); }

    //==============================================================================
    // the session state: everything the user set, memories and favourites included

    juce::var getState() const
    {
        std::lock_guard<std::mutex> l (lock);
        auto* o = new juce::DynamicObject();
        o->setProperty ("version", 1);
        o->setProperty ("enabled", enabled);
        o->setProperty ("receiver", receiverUrl);
        o->setProperty ("activeVfo", active);
        juce::Array<juce::var> vf;
        for (auto& v : vfo) vf.add (vfoVar (v));
        o->setProperty ("vfos", vf);
        const auto d = getDspSettings();
        o->setProperty ("agc", dsp::agcName (d.agc)); o->setProperty ("manualGain", d.manualGainDb);
        o->setProperty ("squelch", d.squelch); o->setProperty ("squelchLevel", d.squelchLevel);
        o->setProperty ("nr", d.nr); o->setProperty ("nrAmount", d.nrAmount); o->setProperty ("notch", d.notch);
        o->setProperty ("nb", d.nb); o->setProperty ("nbThreshold", d.nbThreshold); o->setProperty ("cwPitch", d.cwPitch);
        o->setProperty ("volume", d.volume); o->setProperty ("mute", d.mute);
        auto* w = new juce::DynamicObject();
        w->setProperty ("on", wf.on); w->setProperty ("zoom", wf.zoom); w->setProperty ("centre", wf.centre); w->setProperty ("speed", wf.speed);
        w->setProperty ("follow", (int) wf.follow); w->setProperty ("minDb", wf.minDb); w->setProperty ("maxDb", wf.maxDb);
        w->setProperty ("dxDb", wf.dxDb); w->setProperty ("dxOnAir", wf.dxTod);
        o->setProperty ("waterfall", juce::var (w));
        o->setProperty ("memories", memoriesVar());
        juce::Array<juce::var> fav; for (auto& f : favourites) fav.add (f);
        o->setProperty ("favourites", fav);
        o->setProperty ("userLat", userLat); o->setProperty ("userLon", userLon);
        const auto mo = tuner.options();
        double mlo, mhi; tuner.rangeOf (mlo, mhi);
        auto* mt = new juce::DynamicObject();
        mt->setProperty ("on", matchOn.load()); mt->setProperty ("voices", mo.voices); mt->setProperty ("bandwidth", mo.bandwidthHz);
        mt->setProperty ("usb", mo.usb); mt->setProperty ("lsb", mo.lsb); mt->setProperty ("am", mo.am); mt->setProperty ("weighted", mo.energyWeighted);
        mt->setProperty ("follow", mo.followSpeed); mt->setProperty ("minScore", mo.minScore); mt->setProperty ("atlas", mo.useAtlas); mt->setProperty ("live", mo.useLive);
        mt->setProperty ("targetMix", mo.targetMix); mt->setProperty ("shaping", mo.shaping); mt->setProperty ("lo", mlo); mt->setProperty ("hi", mhi);
        o->setProperty ("match", juce::var (mt));
        return juce::var (o);
    }
    void setState (const juce::var& s)
    {
        if (! s.isObject()) return;
        DspSettings d = getDspSettings();
        auto num = [&] (const char* k, float def) { return s.hasProperty (k) ? (float) (double) s[k] : def; };
        auto flag = [&] (const char* k, bool def) { return s.hasProperty (k) ? (bool) s[k] : def; };
        for (int a = 0; a < (int) AgcMode::Count; ++a) if (s["agc"].toString() == dsp::agcName ((AgcMode) a)) d.agc = (AgcMode) a;
        d.manualGainDb = num ("manualGain", d.manualGainDb); d.squelch = flag ("squelch", d.squelch); d.squelchLevel = num ("squelchLevel", d.squelchLevel);
        d.nr = flag ("nr", d.nr); d.nrAmount = num ("nrAmount", d.nrAmount); d.notch = flag ("notch", d.notch);
        d.nb = flag ("nb", d.nb); d.nbThreshold = num ("nbThreshold", d.nbThreshold); d.cwPitch = num ("cwPitch", d.cwPitch);
        d.volume = num ("volume", d.volume); d.mute = flag ("mute", d.mute);
        setDspSettings (d);
        bool en;
        {
            std::lock_guard<std::mutex> l (lock);
            receiverUrl = s["receiver"].toString();
            active = std::clamp ((int) s["activeVfo"], 0, 1);
            if (auto* vf = s["vfos"].getArray()) for (int i = 0; i < std::min (2, vf->size()); ++i) vfo[(size_t) i] = vfoFromVar ((*vf)[i]);
            const auto& w = s["waterfall"];
            if (w.isObject())
            {
                wf.on = (bool) w["on"]; wf.zoom = (int) w["zoom"]; wf.centre = (double) w["centre"]; wf.speed = std::clamp ((int) w["speed"], 1, 4);
                wf.follow = (WaterfallFollow) std::clamp ((int) w["follow"], 0, 2); wf.minDb = (float) (double) w["minDb"]; wf.maxDb = (float) (double) w["maxDb"];
                wf.dxDb = std::clamp ((int) w["dxDb"], 0, 2); wf.dxTod = (bool) w["dxOnAir"];
                if (wf.maxDb <= wf.minDb) { wf.minDb = -130; wf.maxDb = -30; }
                kiwi.setDxDatabase (wf.dxDb, wf.dxTod);
            }
            if (s["memories"].isArray()) memories = memoriesFromVar (s["memories"]);
            if (auto* fav = s["favourites"].getArray()) { favourites.clear(); for (auto& f : *fav) favourites.add (f.toString()); }
            if (s.hasProperty ("userLat")) { userLat = (double) s["userLat"]; userLon = (double) s["userLon"]; }
            en = (bool) s["enabled"];
            applyVfo(); pushWaterfall(); saveMemoriesFile();
        }
        const auto& mt = s["match"];
        if (mt.isObject())
        {
            match::TunerOptions mo;
            mo.voices = (int) mt["voices"]; mo.bandwidthHz = (float) (double) mt["bandwidth"]; mo.usb = (bool) mt["usb"]; mo.lsb = (bool) mt["lsb"]; mo.am = (bool) mt["am"];
            mo.energyWeighted = (bool) mt["weighted"]; mo.followSpeed = (float) (double) mt["follow"]; mo.minScore = (float) (double) mt["minScore"];
            mo.useAtlas = (bool) mt["atlas"]; mo.useLive = (bool) mt["live"]; mo.targetMix = (float) (double) mt["targetMix"]; mo.shaping = (bool) mt["shaping"];
            setMatchOptions (mo);
            if ((double) mt["hi"] > (double) mt["lo"]) setMatchRange ((double) mt["lo"], (double) mt["hi"]);
        }
        setEnabled (en);
        if (mt.isObject()) setMatchMode ((bool) mt["on"]);
    }
    juce::String getStateJson() const { return juce::JSON::toString (getState(), true); }
    void setStateJson (const juce::String& j) { setState (juce::JSON::parse (j)); }

    /** for tests: the last command sent to the receiver */
    std::string lastCommand() const { return kiwi.lastSentCommand(); }
    juce::File dataFolder() const { return folder; }

private:

    //==============================================================================
    dsp::Settings userSettings() const
    {
        dsp::Settings s;
        s.cwPitch = dspa.cwPitch; s.agc = (AgcMode) dspa.agc.load(); s.manualGainDb = dspa.manualGainDb;
        s.squelch = dspa.squelch; s.squelchLevel = dspa.squelchLevel; s.nr = dspa.nr; s.nrAmount = dspa.nrAmount;
        s.notch = dspa.notch; s.nb = dspa.nb; s.nbThreshold = dspa.nbThreshold; s.volume = dspa.volume; s.mute = dspa.mute;
        return s;
    }
    int renderBlock (float* L, float* R, int n)
    {
        const juce::ScopedNoDenormals noDenormals;
        int got = 0;
        if (! matchOn.load())
            got = ch[0]->render (mono.data(), n, userSettings());
        else
        {
            // match mode: every voice through its own receiver chain, shaped, summed
            dsp::Settings vs = userSettings();
            vs.agc = AgcMode::Fast; vs.squelch = false; vs.nr = false; vs.volume = 1.0f; vs.mute = false;
            const int V = matchVoices.load();
            const bool shape = matchShaping.load();
            std::fill (mono.begin(), mono.begin() + n, 0.0f);
            for (int v = 0; v < V; ++v)
            {
                float* b = voiceBuf[(size_t) v].data();
                got = std::max (got, ch[(size_t) v]->render (b, n, vs, &tuner.live[(size_t) v]));
                tuner.pre[(size_t) v].push (b, n, hostRate);
                if (shape) tuner.eq[(size_t) v].process (b, n);
                const float g = shape ? 1.0f : 1.0f / std::sqrt ((float) V);
                for (int i = 0; i < n; ++i) mono[(size_t) i] += g * b[i];
            }
            const float vol = dspa.mute ? 0.0f : (float) dspa.volume;
            for (int i = 0; i < n; ++i)
            {
                float y = mono[(size_t) i] * vol;
                if (std::abs (y) > 0.9f) y = std::copysign (0.9f + 0.1f * std::tanh ((std::abs (y) - 0.9f) * 10.0f), y);
                mono[(size_t) i] = y;
            }
            tuner.radio.push (mono.data(), n, hostRate);
        }
        if (L) std::memcpy (L, mono.data(), sizeof (float) * (size_t) n);
        if (R) std::memcpy (R, mono.data(), sizeof (float) * (size_t) n);
        {
            const juce::SpinLock::ScopedTryLockType l (writerLock);
            if (l.isLocked() && activeWriter != nullptr)
            {
                const float* chans[1] = { mono.data() };
                if (activeWriter->write (chans, n)) recordedSamples += n;
            }
        }
        return got;
    }
    static void clear (float* L, float* R, int from, int n)
    {
        if (L) std::fill (L + from, L + from + n, 0.0f);
        if (R) std::fill (R + from, R + from + n, 0.0f);
    }

    //==============================================================================
    // message side (lock held)
    void applyVfo (int64_t decisionMs = 0)
    {
        const auto& v = vfo[(size_t) active];
        ch[0]->tune (v.kHz, v.mode, v.pb, true, decisionMs);
    }
    void scalePassband (float f)
    {
        std::lock_guard<std::mutex> l (lock);
        auto& v = vfo[(size_t) active];
        float lo = v.pb.lo, hi = v.pb.hi;
        if (v.mode == Mode::USB) hi = lo + (hi - lo) * f;
        else if (v.mode == Mode::LSB) lo = hi - (hi - lo) * f;
        else { const float c = 0.5f * (lo + hi), h = 0.5f * (hi - lo) * f; lo = c - h; hi = c + h; }
        const float ny = (float) (kiwi.sampleRate() * 0.49);
        lo = std::max (lo, -ny); hi = std::min (hi, ny);
        if (hi - lo >= 50.0f) v.pb = { lo, hi };
        applyVfo();
    }
    void clampCentre()
    {
        const double bw = kiwi.bandwidthKHz(), span = bw / std::pow (2.0, wf.zoom);
        wf.centre = std::clamp (wf.centre, span / 2, std::max (span / 2, bw - span / 2));
    }
    /** the receiver's waterfall as the user set it (not while match mode scans with it) */
    void pushWaterfall() { if (! wfScan.load()) kiwi.setWaterfall (wf.on, wf.zoom, wf.centre, wf.speed); }
    void followWaterfall (bool jump = false)
    {
        const double f = vfo[(size_t) active].kHz;
        const double bw = kiwi.bandwidthKHz(), span = bw / std::pow (2.0, wf.zoom);
        const double start = std::clamp (wf.centre - span / 2, 0.0, std::max (0.0, bw - span));
        if (wf.follow == WaterfallFollow::Centre || ((wf.follow == WaterfallFollow::KeepVisible || jump) && (f < start + span * 0.05 || f > start + span * 0.95)))
        { wf.centre = f; clampCentre(); pushWaterfall(); }
    }
    void refreshStationListLocked (bool force)
    {
        if (listJob.running()) return;
        auto st = stationShared; auto f = folder;
        listJob.start ([st, f, force] (const std::atomic<bool>& cancel)
        {
            const auto cache = f.getChildFile ("kiwisdr_com.js");
            bool fresh = false;
            if (cache.existsAsFile())
            {
                auto list = std::make_shared<std::vector<KiwiStation>> (parseKiwiList (cache.loadFileAsString().toStdString()));
                if (! list->empty())
                {
                    fresh = juce::Time::getCurrentTime().toMilliseconds() - cache.getLastModificationTime().toMilliseconds() < 6 * 3600 * 1000;
                    std::lock_guard<std::mutex> l (st->m);
                    st->list = list; st->status = juce::String ((int) list->size()) + " receivers (cached)"; ++st->version;
                }
            }
            if (fresh && ! force) return;
            auto r = net::httpGet ("http://rx.linkfanel.net/kiwisdr_com.js", 20000, [&cancel] { return cancel.load(); }, 16 << 20);
            if (cancel) return;
            if (r.ok())
            {
                auto list = std::make_shared<std::vector<KiwiStation>> (parseKiwiList (r.body));
                if (! list->empty())
                {
                    f.createDirectory();
                    cache.replaceWithText (juce::String::fromUTF8 (r.body.data(), (int) r.body.size()));
                    std::lock_guard<std::mutex> l (st->m);
                    st->list = list; st->status = juce::String ((int) list->size()) + " receivers"; ++st->version;
                    return;
                }
            }
            std::lock_guard<std::mutex> l (st->m);
            st->status = st->list ? juce::String ((int) st->list->size()) + " receivers (cached; the list could not be refreshed)"
                                  : "the receiver list could not be fetched: " + juce::String (r.error.empty() ? "HTTP " + std::to_string (r.status) : r.error);
            st->failed = ! st->list;
            ++st->version;
        });
    }
    /** matcher thread, every 10 ms while match mode is on: voices' receivers, the atlas scan, matching, retunes */
    bool matchStep()
    {
        bool en;
        { std::lock_guard<std::mutex> l (lock); en = enabled; }
        const bool on = matchOn.load() && en;
        if (! on)
        {
            if (ms.wasOn)
            {
                ms.wasOn = false;
                if (wfScan.exchange (false)) ++wfEpoch;
                for (size_t v = 1; v < ch.size(); ++v) { ch[v]->kiwi.disconnect(); ch[v]->setLowLatency (false); ms.voiceUrl[v] = {}; ms.tried[v].clear(); }
                ch[0]->setLowLatency (false);
                std::lock_guard<std::mutex> l (lock); pushWaterfall();
            }
            return false;
        }
        const int64_t now = net::nowMs();
        if (! ms.wasOn) { ms.wasOn = true; ch[0]->setLowLatency (true); ms.lastRow = kiwi.rowsWritten(); ms.viewZoom = -1; }
        const auto opt = tuner.options();
        matchVoices = opt.voices; matchShaping = opt.shaping;
        manageVoices (opt.voices);
        // the receiver view: while the scan moves the waterfall, it shows the search range put together from it
        if (opt.useAtlas != wfScan.load())
        {
            if (opt.useAtlas) { double lo, hi; tuner.rangeOf (lo, hi); mwReset (lo, hi); }
            wfScan = opt.useAtlas; ++wfEpoch;
            if (! opt.useAtlas) { ms.viewZoom = -1; std::lock_guard<std::mutex> l (lock); pushWaterfall(); }
        }
        if (opt.useAtlas)
        {
            double lo, hi; tuner.rangeOf (lo, hi);
            bool moved; { std::lock_guard<std::mutex> l (mw.m); moved = lo != mw.lo || hi != mw.hi; }
            if (moved) mwReset (lo, hi);
        }
        // the atlas: take the rows, and move the waterfall on once the current view has been seen
        const int64_t rows = kiwi.rowsWritten();
        for (int64_t i = std::max (ms.lastRow, rows - 64); i < rows; ++i)
        {
            WaterfallRow r;
            if (! kiwi.row (i, r)) continue;
            tuner.addRow (r.startKHz, r.spanKHz, r.bins.data(), WaterfallRow::kBins, now);
            if (opt.useAtlas) mwAddRow (r, now);
            if (r.zoom == ms.viewZoom && std::abs (r.startKHz + r.spanKHz / 2 - ms.viewCentre) < r.spanKHz * 0.6) ++ms.rowsAtView;
        }
        ms.lastRow = rows;
        if (opt.useAtlas)
        {
            int speed; { std::lock_guard<std::mutex> l (lock); speed = wf.speed; }
            mwEmit (now, speed);
        }
        if (opt.useAtlas && (ms.viewZoom < 0 || ms.rowsAtView >= 3 || now - ms.viewSetMs > 2500))
        {
            int z; double c;
            tuner.nextView (kiwi.bandwidthKHz(), std::min (kiwi.zoomMax(), 11), z, c);
            kiwi.setWaterfall (true, z, c, 4);
            ms.viewZoom = z; ms.viewCentre = c; ms.rowsAtView = 0; ms.viewSetMs = now;
        }
        // match and retune
        const auto decisions = tuner.update (now);
        const float B = opt.bandwidthHz;
        for (const auto& d : decisions)
        {
            const Mode m = d.target.side == match::Side::USB ? Mode::USB : d.target.side == match::Side::LSB ? Mode::LSB : Mode::AM;
            const Passband pb = m == Mode::USB ? Passband { 50.0f, B } : m == Mode::LSB ? Passband { -B, -50.0f } : Passband { -B, B };
            if (d.voice == 0)
            {
                std::lock_guard<std::mutex> l (lock);
                vfo[(size_t) active] = { d.target.dialKHz, m, pb };
                applyVfo (now);
            }
            else ch[(size_t) d.voice]->tune (d.target.dialKHz, m, pb, true, now);
        }
        int loc = 0, srv = 0;
        for (int v = 0; v < opt.voices; ++v) { loc += ch[(size_t) v]->localRetuneCount(); srv += ch[(size_t) v]->serverRetuneCount(); }
        tuner.setRetuneStats (loc, srv, ch[0]->lastRetuneLatencyMs(), ch[0]->latencyMs());
        for (int v = 0; v < opt.voices; ++v)
        {
            const auto& k = ch[(size_t) v]->kiwi;
            const auto st = k.status();
            std::string where = st.name.empty() ? (v == 0 ? kiwi.targetUrl() : ms.voiceUrl[(size_t) v].toStdString()) : st.name;
            tuner.setVoiceStatus (v, where + ": " + k.reason());
        }
        return true;
    }
    /** voices 2-4: the main receiver if it has room for them, else the nearest receivers with room */
    void manageVoices (int V)
    {
        juce::String mainUrl;
        { std::lock_guard<std::mutex> l (lock); mainUrl = receiverUrl; }
        const auto mainStatus = kiwi.status();
        for (size_t v = 1; v < ch.size(); ++v)
        {
            auto& c = *ch[v];
            if ((int) v >= V)
            {
                if (ms.voiceUrl[v].isNotEmpty()) { c.kiwi.disconnect(); ms.voiceUrl[v] = {}; ms.tried[v].clear(); }
                continue;
            }
            const bool failed = c.kiwi.state() == LinkState::Failed || (c.kiwi.state() == LinkState::Waiting && ms.voiceUrl[v].isNotEmpty());
            if (ms.voiceUrl[v].isNotEmpty() && ! failed) continue;
            if (ms.voiceUrl[v].isNotEmpty()) ms.tried[v].insert (ms.voiceUrl[v].toStdString());
            // how many voices already sit on the main receiver
            int onMain = 0;
            for (size_t u = 1; u < ch.size(); ++u) if (u != v && ms.voiceUrl[u] == mainUrl) ++onMain;
            juce::String pick;
            const int free = mainStatus.usersMax - mainStatus.users - onMain;
            if (mainStatus.usersMax > 0 && free >= 2 && ! ms.tried[v].count (mainUrl.toStdString())) pick = mainUrl;
            if (pick.isEmpty())
                if (auto list = stations())
                {
                    double la = mainStatus.lat, lo = mainStatus.lon;
                    if (std::isnan (la)) { std::lock_guard<std::mutex> l (lock); la = userLat; lo = userLon; }
                    for (int i : nearestStations (*list, la, lo, 12, ch[0]->dialKHz()))
                    {
                        const auto& s2 = (*list)[(size_t) i];
                        if (s2.users > s2.usersMax - 2 || ms.tried[v].count (s2.url) || juce::String (s2.url) == mainUrl) continue;
                        pick = s2.url; break;
                    }
                }
            if (pick.isEmpty()) pick = mainUrl;                // last resort (it may refuse)
            ms.voiceUrl[v] = pick;
            c.setLowLatency (true);
            const auto& mv = vfo[(size_t) active];
            c.tune (mv.kHz, mv.mode, mv.pb, false);
            c.kiwi.connect (pick.toStdString());
        }
    }

    //==============================================================================
    // match mode's view of the search range (matcher thread writes, the UI reads under mw.m)
    void mwReset (double lo, double hi)
    {
        std::lock_guard<std::mutex> l (mw.m);
        mw.lo = lo; mw.hi = hi;
        mw.cur.fill (-200.0f); mw.avg.fill (-200.0f); mw.peak.fill (-200.0f);
        mw.lastDataMs = 0;
    }
    /** a row of the scan: each bin of the range it covers takes the strongest of the row's bins under it */
    void mwAddRow (const WaterfallRow& r, int64_t now)
    {
        std::lock_guard<std::mutex> l (mw.m);
        const double span = mw.hi - mw.lo;
        if (span <= 0 || r.spanKHz <= 0) return;
        const int N = WaterfallRow::kBins;
        const double bw = span / N, rb = r.spanKHz / N;
        bool any = false;
        for (int j = 0; j < N; ++j)
        {
            const double f0 = mw.lo + j * bw, f1 = f0 + bw;
            if (f0 < r.startKHz || f1 > r.startKHz + r.spanKHz) continue;
            const int b0 = std::clamp ((int) ((f0 - r.startKHz) / rb), 0, N - 1), b1 = std::clamp ((int) ((f1 - r.startKHz) / rb), b0, N - 1);
            uint8_t mx = 0; for (int b = b0; b <= b1; ++b) mx = std::max (mx, r.bins[(size_t) b]);
            const float v = WaterfallRow::dbOf (mx);
            mw.cur[(size_t) j] = v;
            mw.avg[(size_t) j] = mw.avg[(size_t) j] <= -199.0f ? v : mw.avg[(size_t) j] + 0.5f * (v - mw.avg[(size_t) j]);
            mw.peak[(size_t) j] = std::max (mw.peak[(size_t) j], v);
            any = true;
        }
        if (any) mw.lastDataMs = now;
    }
    /** a row of the range view at the speed set (1: 2 rows a second .. 4: 16), while the scan delivers */
    void mwEmit (int64_t now, int speed)
    {
        std::lock_guard<std::mutex> l (mw.m);
        const int64_t every = 500 >> (std::clamp (speed, 1, 4) - 1);
        if (mw.lastDataMs == 0 || now - mw.lastDataMs > 2000 || now - mw.lastEmitMs < every) return;
        mw.lastEmitMs = now - mw.lastEmitMs > 2 * every ? now : mw.lastEmitMs + every;     // keep the cadence
        auto& r = mw.rows[(size_t) (mw.written % (int64_t) mw.rows.size())];
        for (int j = 0; j < WaterfallRow::kBins; ++j)
        {
            r.bins[(size_t) j] = (uint8_t) std::clamp ((int) std::lround (mw.cur[(size_t) j] + 255.0f), 0, 255);
            mw.peak[(size_t) j] = std::max (mw.avg[(size_t) j], mw.peak[(size_t) j] - 0.1f);
        }
        r.startKHz = mw.lo; r.spanKHz = mw.hi - mw.lo; r.zoom = -1; r.seq = (uint32_t) mw.written; r.timeMs = juce::Time::currentTimeMillis();
        ++mw.written;
    }

    /** housekeeping thread, ~5 Hz: default receiver, solar refresh */
    void housekeep()
    {
        {
            std::lock_guard<std::mutex> l (lock);
            if (enabled && wantDefault)
            {
                std::shared_ptr<const std::vector<KiwiStation>> list; bool failed;
                { std::lock_guard<std::mutex> l2 (stationShared->m); list = stationShared->list; failed = stationShared->failed; }
                juce::String pick;
                if (list && ! list->empty())
                {
                    const int i = chooseDefaultStation (*list, userLat, userLon);
                    if (i >= 0) pick = (*list)[(size_t) i].url;
                }
                if (pick.isEmpty() && (failed || (list && list->empty()))) pick = fallbackReceivers()[0];
                if (pick.isNotEmpty())
                {
                    wantDefault = false; receiverUrl = pick;
                    kiwi.connect (receiverUrl.toStdString(), password.toStdString());
                }
            }
        }
        if (solarOn) solarFeed.tick();
        if (! matchOn.load()) ch[0]->recentre (1500);      // after local tuning has rested, centre the receiver on the dial
        watchLink();
    }

    /** housekeeping: follow the current attempt; give up on it (and move on) when it fails */
    void watchLink()
    {
        const int64_t now = net::nowMs();
        bool en; juce::String url, pw;
        { std::lock_guard<std::mutex> l (lock); en = enabled; url = receiverUrl; pw = password; }
        const auto st = kiwi.state();
        const int64_t frames = kiwi.framesReceived();
        const bool answered = ! kiwi.connectedUrl().empty();
        const auto key = urlKey (url);
        juce::String why, oldName;
        std::set<std::string> skip;
        {
            std::lock_guard<std::mutex> l (watchLock);
            if (! en || url.isEmpty() || key != urlKey (juce::String (kiwi.targetUrl()))) { lw.key.clear(); return; }
            if (key != lw.key)
            {
                const auto movedMs = lw.movedMs; const auto moved = lw.moved;
                lw = {}; lw.key = key; lw.startMs = now; lw.frames = frames; lw.name = receiverName (url); lw.movedMs = movedMs; lw.moved = moved;
                lw.byUser = pickedByUser; pickedByUser = false;
                return;
            }
            if (frames != lw.frames) { lw.frames = frames; lw.lastFrameMs = now; if (! lw.audio) { lw.audio = true; lw.audioSinceMs = now; failedRx.erase (key); } }
            lw.answered = lw.answered || answered;
            if (lw.gaveUp) return;                         // nothing left to try: the receiver keeps retrying by itself
            const int64_t age = now - lw.startMs;
            if ((st == LinkState::Failed || st == LinkState::Waiting) && age > 400)
            {
                why = juce::String (kiwi.reason()).upToFirstOccurrenceOf (" - trying again", false, false);
                if (why.isEmpty()) why = "did not answer";
            }
            else if (! lw.audio && age > kGiveUpMs) why = lw.answered ? "answered but sent no audio in " + juce::String (kGiveUpMs / 1000) + " s" : "did not answer in " + juce::String (kGiveUpMs / 1000) + " s";
            else if (lw.audio && now - lw.lastFrameMs > 6000) why = "its audio stopped";
            else if (lw.audio && now - lw.audioSinceMs > 10000 && kiwi.waterfallState() != "waterfall on")
            {
                // no waterfall: match mode needs it (its atlas); listening, a receiver chosen for you is left for one
                // with a waterfall, one you chose yourself is kept (the indicator says why there is none)
                bool wfOn; { std::lock_guard<std::mutex> l2 (lock); wfOn = wf.on; }
                if ((matchOn.load() && wfScan.load()) || (wfOn && ! lw.byUser))
                    why = "no waterfall (" + juce::String (kiwi.waterfallState()) + ")";
            }
            if (why.isEmpty()) return;
            failedRx[key] = why;
            if (! autoAdvance.load()) { lw.gaveUp = true; return; }
            oldName = lw.name;
            for (auto& f : failedRx) skip.insert (f.first);
        }
        // the next receiver likely to work: the nearest covering the frequency, with room, online, not failed
        juce::String next;
        if (auto list = stations())
        {
            StationQuery q; q.sort = StationSort::Distance; q.hideFull = true; q.hideOffline = true; q.coversKHz = getFrequency();
            for (int i : findStations (q))
            {
                const auto& s2 = (*list)[(size_t) i];
                if (skip.count (urlKey (s2.url)) || urlKey (s2.url) == key) continue;
                next = s2.url; break;
            }
        }
        std::lock_guard<std::mutex> l (watchLock);
        if (next.isEmpty())
        {
            lw.gaveUp = true; lw.movedMs = now;
            lw.moved = oldName + ": " + why + " - no other receiver left to try" + (stations() ? juce::String() : juce::String (" (the receiver list is not loaded)"));
            return;
        }
        lw.moved = oldName + ": " + why + " - trying " + receiverName (next); lw.movedMs = now;
        std::lock_guard<std::mutex> l2 (lock);
        receiverUrl = next; password = {}; wantDefault = false;
        if (enabled) kiwi.connect (receiverUrl.toStdString(), password.toStdString());
    }

    // memories + favourites file
    juce::var memoriesVar() const
    {
        juce::Array<juce::var> a;
        for (auto& m : memories) { auto v = vfoVar ({ m.kHz, m.mode, m.pb }); v.getDynamicObject()->setProperty ("name", m.name); a.add (v); }
        return a;
    }
    static std::vector<Memory> memoriesFromVar (const juce::var& v)
    {
        std::vector<Memory> out;
        if (auto* a = v.getArray()) for (auto& e : *a) { const auto f = vfoFromVar (e); out.push_back ({ e["name"].toString(), f.kHz, f.mode, f.pb }); }
        return out;
    }
    static juce::var vfoVar (const Vfo& v)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("kHz", v.kHz); o->setProperty ("mode", dsp::modeName (v.mode)); o->setProperty ("lo", v.pb.lo); o->setProperty ("hi", v.pb.hi);
        return juce::var (o);
    }
    static Vfo vfoFromVar (const juce::var& e)
    {
        Vfo v;
        v.kHz = (double) e["kHz"]; v.mode = dsp::modeFromName (e["mode"].toString().toRawUTF8());
        v.pb = e.hasProperty ("lo") ? Passband { (float) (double) e["lo"], (float) (double) e["hi"] } : dsp::defaultPassband (v.mode);
        if (v.pb.hi - v.pb.lo < 50) v.pb = dsp::defaultPassband (v.mode);
        return v;
    }
    void saveMemoriesFile() const
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("memories", memoriesVar());
        juce::Array<juce::var> fav; for (auto& f : favourites) fav.add (f);
        o->setProperty ("favourites", fav);
        folder.getChildFile ("radio-memories.json").replaceWithText (juce::JSON::toString (juce::var (o), true));
    }
    void loadMemoriesFile()
    {
        const auto v = juce::JSON::parse (folder.getChildFile ("radio-memories.json").loadFileAsString());
        if (! v.isObject()) return;
        memories = memoriesFromVar (v["memories"]);
        if (auto* fav = v["favourites"].getArray()) for (auto& f : *fav) favourites.add (f.toString());
    }
    juce::var logVar() const
    {
        juce::Array<juce::var> a;
        for (auto& e : logbook)
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("utc", e.utc); o->setProperty ("kHz", e.kHz); o->setProperty ("mode", dsp::modeName (e.mode));
            o->setProperty ("call", e.call); o->setProperty ("comment", e.comment); o->setProperty ("receiver", e.receiver);
            a.add (juce::var (o));
        }
        return a;
    }
    static std::vector<LogEntry> logFromVar (const juce::var& v)
    {
        std::vector<LogEntry> out;
        if (auto* a = v.getArray())
            for (auto& e : *a)
                out.push_back ({ e["utc"].toString(), (double) e["kHz"], dsp::modeFromName (e["mode"].toString().toRawUTF8()), e["call"].toString(), e["comment"].toString(), e["receiver"].toString() });
        return out;
    }
    void saveLogbook() const { folder.getChildFile ("radio-logbook.json").replaceWithText (juce::JSON::toString (logVar(), true)); }
    void loadLogbook() { logbook = logFromVar (juce::JSON::parse (folder.getChildFile ("radio-logbook.json").loadFileAsString())); }
    /** "YYYY-MM-DD hh:mm:ssZ" in UTC */
    static juce::String utcNow()
    {
        const int64_t ms = juce::Time::currentTimeMillis();
        int64_t days = ms / 86400000, rem = (ms % 86400000) / 1000;
        if (rem < 0) { rem += 86400; --days; }
        // civil from days (Howard Hinnant)
        days += 719468;
        const int64_t era = (days >= 0 ? days : days - 146096) / 146097;
        const int64_t doe = days - era * 146097, yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
        const int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
        const int64_t d = doy - (153 * mp + 2) / 5 + 1, mo = mp < 10 ? mp + 3 : mp - 9, y = yoe + era * 400 + (mo <= 2);
        char b[32];
        std::snprintf (b, sizeof b, "%04d-%02d-%02d %02d:%02d:%02dZ", (int) y, (int) mo, (int) d, (int) (rem / 3600), (int) (rem / 60 % 60), (int) (rem % 60));
        return b;
    }

    //==============================================================================
    struct ListState
    {
        mutable std::mutex m;
        std::shared_ptr<const std::vector<KiwiStation>> list;
        juce::String status = "not loaded";
        uint32_t version = 0;
        bool failed = false;
    };
    struct WebState
    {
        mutable std::mutex m;
        std::vector<WebSdrStation> stations;
        juce::String status = "not loaded";
        uint32_t version = 0;
    };
    struct DspAtomics
    {
        std::atomic<int> agc { (int) AgcMode::Fast };
        std::atomic<float> manualGainDb { 20.0f }, squelchLevel { 0.3f }, nrAmount { 0.6f }, nbThreshold { 8.0f }, cwPitch { 700.0f }, volume { 0.8f };
        std::atomic<bool> squelch { false }, nr { false }, notch { false }, nb { false }, mute { false };
    };
    struct MatchState
    {
        int64_t lastRow = -1, rowsAtView = 0, viewSetMs = 0;
        int viewZoom = -1; double viewCentre = 0;
        std::array<juce::String, 4> voiceUrl;
        std::array<std::set<std::string>, 4> tried;
        bool wasOn = false;
    };
    struct WaterfallSettings
    {
        bool on = true; int zoom = 0; double centre = 15000.0; int speed = 3;
        WaterfallFollow follow = WaterfallFollow::KeepVisible;
        float minDb = -130.0f, maxDb = -30.0f;
        int dxDb = 0; bool dxTod = false;
    };

    static std::array<std::unique_ptr<Channel>, 4> makeChannels()
    {
        std::array<std::unique_ptr<Channel>, 4> c;
        for (auto& x : c) x = std::make_unique<Channel>();
        for (size_t i = 1; i < c.size(); ++i) c[i]->kiwi.setWaterfall (false, 0, 15000, 1);
        return c;
    }

    juce::File folder;
    std::array<std::unique_ptr<Channel>, 4> ch;     // ch[0] is the radio; 1..3 are match-mode voices
    KiwiClient& kiwi;                                // ch[0]'s connection
    SolarFeed solarFeed;
    std::atomic<bool> solarOn { false };     // nothing is fetched until the solar panel asks (setSolarEnabled)

    // message side
    mutable std::mutex lock;
    bool enabled = false, wantDefault = false;
    juce::String receiverUrl, password;
    std::array<Vfo, 2> vfo {};
    int active = 0;
    WaterfallSettings wf;
    std::vector<Memory> memories;
    juce::StringArray favourites;
    std::vector<LogEntry> logbook;
    double userLat = 52.2215, userLon = 6.8937;      // Enschede
    std::shared_ptr<ListState> stationShared;
    std::shared_ptr<WebState> webShared;
    net::Job listJob, webJob;

    // audio side
    DspAtomics dspa;
    std::vector<float> mono;
    std::array<std::vector<float>, 4> voiceBuf;
    double hostRate = 48000.0;
    int maxBlock = 512;
    bool prepared = false;

    // the link watch (housekeeping thread writes, the UI reads)
    struct LinkWatch
    {
        std::string key; juce::String name, moved;
        int64_t startMs = 0, frames = 0, lastFrameMs = 0, audioSinceMs = 0, movedMs = -1000000;
        bool audio = false, answered = false, gaveUp = false, byUser = false;
    };
    mutable std::mutex watchLock;                    // after `lock` never: take it alone, or before `lock`
    LinkWatch lw;
    std::map<std::string, juce::String> failedRx;   // url key -> why, for the session
    std::atomic<bool> autoAdvance { false };
    bool pickedByUser = false;                       // (watchLock) the next attempt is the user's own choice

    // match mode
    match::SpectralTuner tuner;
    std::atomic<bool> matchOn { false }, matchShaping { true };
    std::atomic<int> matchVoices { 1 };
    std::atomic<bool> matchRangeSet { false };
    MatchState ms;                                   // matcher thread
    struct MatchWaterfall
    {
        mutable std::mutex m;
        std::vector<WaterfallRow> rows = std::vector<WaterfallRow> (KiwiClient::kRows);
        int64_t written = 0, lastEmitMs = 0, lastDataMs = 0;
        double lo = 0, hi = 0;
        std::array<float, WaterfallRow::kBins> cur {}, avg {}, peak {};
    } mw;
    std::atomic<bool> wfScan { false };              // match mode owns the receiver's waterfall (it scans with it)
    std::atomic<uint32_t> wfEpoch { 0 };

    // recording
    juce::TimeSliceThread recorderThread { "radio recorder" };
    juce::SpinLock writerLock;
    std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> activeWriter;
    std::atomic<int64_t> recordedSamples { 0 };
    juce::File recordingFile;

    net::Job housekeeping, matcher;     // last: stopped first in the destructor
};
} // namespace ns::radio
