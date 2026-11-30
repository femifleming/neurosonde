// Neurosonde's radio + weather on the tablet: the hub between the user's desktop code (ns_radio/, ns_weather/, synced
// unchanged by tools/sync_ns_radio.sh) and the Tafel module / screen.
//
//   * the KiwiSDR receiver (ns::radio::Radio): created only when something wants it (listening, the radio as an input,
//     hearing it dry, the shortwave engine); its own threads do the network, its render() is realtime-safe.
//   * NOAA Weather Radio (ns::weather::WeatherRadio) as an input, SAME / EAS decoding included.
//   * the weather service (ns::weather::WeatherService): place, now, forecast, alerts and the 45 modulation sources,
//     mapped onto Neurosonde's controls in 8 slots, live / ahead / time-lapse.
//   * housekeeping (a thread, every 250 ms): the desktop plug-in's Processor::housekeep, as is - enable / disable,
//     move to the nearest other receiver with room when one doesn't answer, match options, weather time control and
//     sources - plus EngineApi::quality(): under CPU pressure the shortwave engine uses fewer voices.
//   * the screen talks to it through call(op, json) -> json (any thread but the audio thread) and waterfall().
// The audio thread only touches the atomics and the two render paths.
#pragma once
#include "ns_radio/Radio.h"
#include "ns_weather/Weather.h"
#include "ns_weather/WeatherRadio.h"
#include "ns_weather/WeatherMod.h"
#include "Module.h"
#include <atomic>
#include <memory>
#include <mutex>
#include <set>
#include <thread>

namespace tf
{
class NeuroRadio
{
public:
    static constexpr int kSlots = 8;
    static NeuroRadio& get() { static NeuroRadio* h = new NeuroRadio(); return *h; }

    // ---- set by the module every block (audio thread) -----------------------------------------------------------
    std::atomic<int> src { 0 };              // listen to: 0 the input, 1 shortwave, 2 weather radio, 3 input + shortwave, 4 input + weather radio
    std::atomic<float> dry { 0 };            // the radio as it is, to the output
    std::atomic<bool> match { false };       // a layer plays the shortwave engine
    std::atomic<bool> wxOn { false };        // weather mapping
    std::atomic<float> ahead { 0 }, lapse { 0 };
    std::atomic<int> swVoices { 1 };
    std::atomic<float> swTarget { 0.5f }, swFollow { 0.5f }, swJump { 0.3f };
    // ---- set by the screen ----------------------------------------------------------------------------------------
    std::atomic<bool> userOn { false };      // "listen" on the radio page
    std::atomic<bool> nwrUserOn { false };   // the weather radio page's "listen"
    std::atomic<int> pageOpen { 0 };         // 1 radio, 2 weather (keeps the services fed while looked at)

    // ---- audio thread ----------------------------------------------------------------------------------------------
    /** the receiver's audio (0 when off / buffering: the buffers are left untouched) */
    int renderRadio (float* L, float* R, int n)
    {
        auto* r = radioRt.load (std::memory_order_acquire);
        if (r == nullptr || ! enabledRt.load (std::memory_order_relaxed)) return 0;
        return r->render (L, R, n);
    }
    int renderWeatherRadio (float* L, float* R, int n)
    {
        auto* w = wxrRt.load (std::memory_order_acquire);
        return w != nullptr ? w->render (L, R, n) : 0;
    }
    /** match mode: what the network hears (the input), and its decoded spectrum (the target) */
    void pushMatchInput (const float* mono, int n) { if (auto* r = radioRt.load()) if (matchRt.load (std::memory_order_relaxed)) r->pushInput (mono, n, 44100.0); }
    void targetMel (const float* melDb, int nMel) { if (auto* r = radioRt.load()) if (matchRt.load (std::memory_order_relaxed)) r->setTargetMel (melDb, nMel, 44100.0); }
    bool matchActive() const { return matchRt.load (std::memory_order_relaxed); }
    /** the receiver or the weather radio is running (its audio must be drained even when nothing listens yet) */
    bool streaming() const { return enabledRt.load (std::memory_order_relaxed) || nwrUserOn.load (std::memory_order_relaxed); }
    float weatherValue (int source) const { return source >= 0 && source < ns::weather::kNumModSources ? wxValue[source].load (std::memory_order_relaxed) : 0.0f; }
    int slotSource (int k) const { return wxSrc[k].load (std::memory_order_relaxed); }
    int slotTarget (int k) const { return wxTgt[k].load (std::memory_order_relaxed); }

    // ---- the screen (any thread except the audio thread) --------------------------------------------------------------
    std::string call (const std::string& op, const std::string& argsJson);
    /** waterfall rows newest-last from row index `from` (bins 1024 each, dB = byte - 255); returns rows copied, view in v[] */
    int waterfall (int64_t from, uint8_t* out, int maxRows, double* view);

    void start()
    {
        std::lock_guard<std::mutex> l (m);
        if (hub.joinable()) return;
        loadSlots();
        hub = std::thread ([this] { tf::threadBackground(); juce::Thread::setCurrentThreadName ("ns radio hub"); while (! quit) { housekeep(); std::this_thread::sleep_for (std::chrono::milliseconds (250)); } });
    }

private:
    NeuroRadio()
    {
        for (auto& v : wxValue) v.store (0);
        for (auto& s : wxSrc) s.store (-1);
        for (auto& t : wxTgt) t.store (-1);
    }

    juce::File folder() const { return juce::File (juce::String (juce::appDataRoot())).getChildFile ("Neuro"); }

    ns::radio::Radio& radioObj()
    {
        // (m held) created on first use: its constructor starts its own threads and loads memories / logbook
        if (! radio)
        {
            radio = std::make_unique<ns::radio::Radio> (folder().getChildFile ("radio"));
            radio->prepare (44100.0, kMaxBlock);
            radio->setUserLocation (loc.lat, loc.lon);
            if (! savedUrl.empty()) radio->connectTo (savedUrl);
            radioRt.store (radio.get(), std::memory_order_release);
        }
        return *radio;
    }
    ns::weather::WeatherService& wxsObj()
    {
        if (! wxs) { wxs = std::make_unique<ns::weather::WeatherService> (folder().getChildFile ("weather")); if (loc.valid()) wxs->setLocation (loc); }
        return *wxs;
    }
    ns::weather::WeatherRadio& wxrObj()
    {
        if (! wxr)
        {
            wxr = std::make_unique<ns::weather::WeatherRadio> (folder().getChildFile ("weather"));
            wxr->prepare (44100.0, 8192);
            wxr->refreshStations();
            wxrRt.store (wxr.get(), std::memory_order_release);
        }
        return *wxr;
    }

    // the desktop plug-in's housekeeping, on the tablet's parameters
    void housekeep()
    {
        // the place: looked up without the lock (a 6 s http request must never hold up the screen's calls)
        bool needLoc = false;
        { std::lock_guard<std::mutex> l (m); needLoc = ! locTried; locTried = true; }
        if (needLoc)
        {
            bool ip = false;
            const auto found = lookupPlace (ip);
            std::lock_guard<std::mutex> l (m);
            if (found.valid()) { setPlace (found, false); fromIp = ip; }
        }
        std::lock_guard<std::mutex> l (m);
        const int s = src.load();
        // weather: the service while the mapping, the page or the weather radio needs it; its sources into the slots
        const bool wantNwr = s == 2 || s == 4 || nwrUserOn.load();
        const bool wantWx = wxOn.load() || pageOpen.load() == 2 || wantNwr;
        if (wantWx) wxsObj();
        if (wantNwr) { auto& w = wxrObj(); if (! nwrUrl.empty() && ! w.isActive()) w.connectUrl (nwrUrl, nwrLabel); }
        else if (wxr && wxr->isActive()) wxr->disconnect();
        if (wxs)
        {
            ns::weather::TimeControl tc;
            const float a = ahead.load(), lp = lapse.load();
            if (lp > 0.01f) { tc.mode = ns::weather::TimeControl::Mode::Lapse; tc.lapseHours = 48; tc.lapseSeconds = 48.0 / lp * 60.0; }
            else if (a > 0.01f) { tc.mode = ns::weather::TimeControl::Mode::Offset; tc.offsetHours = a; }
            const auto cur = wxs->getTimeControl();
            if (cur.mode != tc.mode || std::abs (cur.offsetHours - tc.offsetHours) > 1e-3 || std::abs (cur.lapseSeconds - tc.lapseSeconds) > 1e-3) wxs->setTimeControl (tc);
            const auto& bank = wxs->mods();
            for (int i = 0; i < ns::weather::kNumModSources; ++i) wxValue[i].store (bank.valid (i) ? bank.get (i) : ns::weather::modSources()[(size_t) i].neutral);
        }
        // the radio
        const bool wantMatch = match.load();
        const bool dryOn = dry.load() > 0.0005f && (s == 0 || s == 1 || s == 3);
        const bool on = userOn.load() || s == 1 || s == 3 || dryOn || wantMatch;
        if (! on && ! radio) { enabledRt.store (false); matchRt.store (false); return; }
        auto& r = radioObj();
        if (enabled != on) { r.setEnabled (on); enabled = on; enabledRt.store (on); badSinceMs = 0; tried.clear(); }
        if (on)
        {
            const auto st = r.linkState();
            const auto now = juce::Time::currentTimeMillis();
            // the receiver list (cached 6 h) is what failover moves along; fetched in the background, at most once a minute
            if (! r.stations() && now - listAskedMs > 60000) { r.refreshStationList (false); listAskedMs = now; }
            const bool noWf = wantMatch && st == ns::radio::LinkState::Connected && juce::String (r.waterfallStatus()) != "waterfall on";
            if (noWf) { if (wfBadSinceMs == 0) wfBadSinceMs = now; } else wfBadSinceMs = 0;
            if (st == ns::radio::LinkState::Connected && ! (noWf && now - wfBadSinceMs > 20000)) { badSinceMs = 0; if (! noWf) tried.clear(); }
            else if (noWf) { moveOn (r); wfBadSinceMs = 0; }
            else
            {
                if (badSinceMs == 0) badSinceMs = now;
                if (now - badSinceMs > 15000) { moveOn (r); badSinceMs = now; }
            }
        }
        if (r.isMatchMode() != wantMatch) r.setMatchMode (wantMatch);
        matchRt.store (wantMatch && on);
        if (wantMatch)
        {
            auto o = r.getMatchOptions();
            // under CPU pressure the shortwave engine keeps fewer receivers going (each is a whole signal chain)
            const float q = EngineApi::quality();
            const int cap = q >= 0.95f ? 4 : (q >= 0.75f ? 2 : 1);
            o.voices = std::min (cap, swVoices.load());
            o.targetMix = swTarget.load();
            o.followSpeed = swFollow.load();
            o.minScore = 0.15f + 0.5f * swJump.load();
            const auto cur = r.getMatchOptions();
            if (cur.voices != o.voices || std::abs (cur.targetMix - o.targetMix) > 1e-3f || std::abs (cur.followSpeed - o.followSpeed) > 1e-3f || std::abs (cur.minScore - o.minScore) > 1e-3f)
                r.setMatchOptions (o);
        }
        r.setSolarEnabled (pageOpen.load() == 1);
    }
    /** the nearest other receiver with room that covers the frequency, never one already tried this time */
    void moveOn (ns::radio::Radio& r)
    {
        tried.insert (r.getReceiverUrl().toStdString());
        if (auto list = r.stations())
        {
            ns::radio::StationQuery q; q.sort = ns::radio::StationSort::Distance; q.hideFull = true; q.coversKHz = r.getFrequency();
            for (int i : r.findStations (q)) if (! tried.count ((*list)[(size_t) i].url)) { r.connectToStation (i); break; }
        }
    }

    /** where the tablet is: its public IP's place (plain http; no TLS needed), unless one was chosen */
    /** where the tablet is: the chosen place, else its public IP's place (plain http; no TLS needed). No lock held. */
    ns::weather::Location lookupPlace (bool& fromIpOut) const
    {
        fromIpOut = false;
        const juce::var saved = juce::JSON::parse (folder().getChildFile ("place.json").loadFileAsString());
        if (saved.isObject()) { auto l = ns::weather::Location::fromVar (saved); if (l.valid()) return l; }
        ns::weather::Location l;
        auto res = ns::radio::net::httpGet ("http://ip-api.com/json/?fields=status,lat,lon,city,regionName,country,countryCode,timezone", 6000);
        if (! res.ok()) return l;
        const auto v = juce::JSON::parse (res.body);
        if (! v.isObject() || v["status"].toString() != "success") return l;
        l.lat = (double) v["lat"]; l.lon = (double) v["lon"];
        l.name = v["city"].toString().toStdString(); l.admin1 = v["regionName"].toString().toStdString();
        l.country = v["country"].toString().toStdString(); l.countryCode = v["countryCode"].toString().toStdString();
        l.timezone = v["timezone"].toString().toStdString();
        fromIpOut = l.valid();
        return l;
    }

    void setPlace (const ns::weather::Location& l, bool save)
    {
        if (! l.valid()) return;
        loc = l; fromIp = false;
        if (wxs) wxs->setLocation (l);
        if (radio) radio->setUserLocation (l.lat, l.lon);
        if (save) folder().getChildFile ("place.json").replaceWithText (juce::JSON::toString (l.toVar(), true));
    }

    void saveSlots()
    {
        juce::Array<juce::var> a;
        for (int k = 0; k < kSlots; ++k) { auto* o = new juce::DynamicObject(); o->setProperty ("src", wxSrc[k].load()); o->setProperty ("tgt", wxTgt[k].load()); a.add (juce::var (o)); }
        auto* o = new juce::DynamicObject(); o->setProperty ("slots", juce::var (a)); o->setProperty ("nwr", juce::String (nwrUrl)); o->setProperty ("nwrLabel", juce::String (nwrLabel));
        o->setProperty ("rx", juce::String (radio ? radio->getReceiverUrl().toStdString() : savedUrl));
        folder().getChildFile ("radio-tablet.json").replaceWithText (juce::JSON::toString (juce::var (o), true));
    }
    void loadSlots()
    {
        const auto v = juce::JSON::parse (folder().getChildFile ("radio-tablet.json").loadFileAsString());
        if (! v.isObject()) return;
        for (int k = 0; k < kSlots && k < v["slots"].size(); ++k) { wxSrc[k].store ((int) v["slots"][k]["src"]); wxTgt[k].store ((int) v["slots"][k]["tgt"]); }
        nwrUrl = v["nwr"].toString().toStdString(); nwrLabel = v["nwrLabel"].toString().toStdString();
        savedUrl = v["rx"].toString().toStdString();
    }

    std::mutex m;
    std::thread hub;
    std::atomic<bool> quit { false };
    std::unique_ptr<ns::radio::Radio> radio;
    std::unique_ptr<ns::weather::WeatherService> wxs;
    std::unique_ptr<ns::weather::WeatherRadio> wxr;
    std::atomic<ns::radio::Radio*> radioRt { nullptr };
    std::atomic<ns::weather::WeatherRadio*> wxrRt { nullptr };
    std::atomic<bool> enabledRt { false }, matchRt { false };
    std::atomic<float> wxValue[ns::weather::kNumModSources];
    std::atomic<int> wxSrc[kSlots], wxTgt[kSlots];
    bool enabled = false, locTried = false, fromIp = false;
    int64_t badSinceMs = 0, wfBadSinceMs = 0;
    std::set<std::string> tried;
    ns::weather::Location loc = ns::weather::defaultLocation();
    std::string nwrUrl, nwrLabel, savedUrl;
    std::vector<ns::weather::Location> geoResults;
    std::string geoStatus;
    std::thread geoThread;
    int64_t listAskedMs = -1000000;
};
}
