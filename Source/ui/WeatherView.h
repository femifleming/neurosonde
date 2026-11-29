// Neurosonde — the weather page: live weather as data, in black and white. The place (search) and what the NWS calls
// it, the observation now (and its METAR), what follows from it, the sun and the moon | a week of forecast as stacked
// strips (with "now" and the time the mapping reads), the sounding, the NWS forecast, alerts and the forecaster's
// discussion | NOAA Weather Radio (an input) with its decoded SAME alerts, the eight weather -> parameter maps, and
// the state of every source with its attribution.
#pragma once
#include "Widgets.h"
#include "ScenesView.h"
#include "../Plugin.h"

namespace ns::ui
{
namespace wxui
{
    inline bool ok (double x) { return std::isfinite (x); }
    inline juce::String n (double x, int dp, const char* unit = "")
    {
        if (! ok (x)) return "-";
        return (dp <= 0 ? juce::String (juce::roundToInt (x)) : juce::String (x, dp)) + (*unit ? juce::String (" ") + juce::String::fromUTF8 (unit) : juce::String());
    }
    inline juce::String timeText (double unixSeconds, bool withDate = false)
    {
        if (! ok (unixSeconds)) return "-";
        const auto t = juce::Time ((juce::int64) (unixSeconds * 1000));
        return t.formatted (withDate ? "%a %d %b %H:%M" : "%H:%M");
    }
    inline juce::String u8 (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }
}

/** one weather -> parameter map: its source, its target (menus), its depth (a parameter) */
class WeatherMapRow : public juce::Component
{
public:
    WeatherMapRow (Processor& p, int slot) : proc (p), k (slot), depth (*p.apvts.getParameter ("wx" + juce::String (slot + 1) + "amt"), "depth") { addAndMakeVisible (depth); }
    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().withTrimmedRight (getWidth() * 2 / 5 + 6);
        const int src = proc.weatherMapSource (k); const auto tgt = proc.weatherMapTarget (k);
        g.setFont (mono (10)); g.setColour (src >= 0 ? C::text : C::muted);
        juce::String s = juce::String (k + 1) + "  ";
        const auto names = proc.weatherSourceNames();
        s << (src >= 0 ? names[src] : juce::String ("(source)")) << juce::String::fromUTF8 ("  →  ");
        if (auto* pr = proc.apvts.getParameter (tgt)) s << pr->getName (30).toLowerCase(); else s << "(parameter)";
        if (src >= 0) s << "   " << juce::String ((int) (proc.wxValue[(size_t) src].load() * 100)) << "%";
        g.drawFittedText (s, r, juce::Justification::centredLeft, 2);
    }
    void resized() override { depth.setBounds (getLocalBounds().removeFromRight (getWidth() * 2 / 5)); }
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.x > getWidth() - getWidth() * 2 / 5) return;
        juce::PopupMenu m, src, tgt;
        const auto names = proc.weatherSourceNames();
        for (int i = 0; i < names.size(); ++i) src.addItem (100 + i, names[i], true, proc.weatherMapSource (k) == i);
        for (auto* prm : proc.getParameters())
            if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (prm))
                if (const int idx = proc.paramIndex (r->getParameterID()); idx >= 0 && proc.sceneEngine().params()[(size_t) idx].morphable)
                    tgt.addItem (1000 + idx, r->getName (40).toLowerCase(), true, proc.weatherMapTarget (k) == r->getParameterID());
        m.addSubMenu ("source", src); m.addSubMenu ("parameter", tgt); m.addItem (1, "clear");
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this), [this] (int r)
        {
            int src = proc.weatherMapSource (k); juce::String tgt = proc.weatherMapTarget (k);
            if (r == 1) { src = -1; tgt = {}; }
            else if (r >= 1000) { if (auto* p = dynamic_cast<juce::RangedAudioParameter*> (proc.getParameters()[r - 1000])) tgt = p->getParameterID(); }
            else if (r >= 100) src = r - 100;
            else return;
            proc.setWeatherMap (k, src, tgt);
            if (src >= 0 && tgt.isNotEmpty()) if (auto* on = proc.apvts.getParameter ("wxon"); on && on->getValue() < 0.5f) { on->beginChangeGesture(); on->setValueNotifyingHost (1); on->endChangeGesture(); }
            repaint();
        });
    }
private:
    Processor& proc; int k; ParamBar depth;
};

class WeatherView : public juce::Component, private juce::Timer
{
public:
    explicit WeatherView (Processor& p) : proc (p)
    {
        search.setTextToShowWhenEmpty ("find a place (city, town)", C::muted); style (search); search.setFont (font (13));
        search.onReturnKey = [this] { doSearch(); };
        addAndMakeVisible (search);
        for (auto* t : { &forecastText, &discussionText })
        {
            t->setMultiLine (true, true); t->setReadOnly (true); t->setScrollbarsShown (true); style (*t); t->setFont (font (12));
            addAndMakeVisible (*t);
        }
        nwrList.rowH = 30; nwrList.emptyText = "loading the NOAA Weather Radio relays (wxradio.us)...";
        nwrList.source = [this]
        {
            std::vector<TextList::Row> v; nwrIdx.clear();
            auto* r = proc.weatherRadio(); if (! r) return v;
            const auto loc = proc.weatherLocation();
            nwrCache = r->nearest (loc.lat, loc.lon, 40);
            for (auto& s : nwrCache)
                v.push_back ({ wxui::u8 (s.callSign) + "  " + juce::String (s.frequencyMHz, 3) + " mhz  " + wxui::u8 (s.city) + ", " + wxui::u8 (s.stateCode),
                               wxui::n (s.distanceKm, 0, "km") + "   " + wxui::u8 (s.provider), juce::String (wxui::u8 (s.url)) == proc.nwrUrl });
            return v;
        };
        nwrList.onActivate = [this] (int i) { listen (i); };
        addAndMakeVisible (nwrList);
        auto mk = [this] (const juce::String& t, std::function<void()> f) { auto b = std::make_unique<CutButton> (t); b->onClick = std::move (f); addAndMakeVisible (*b); btns.push_back (std::move (b)); return btns.back().get(); };
        nwrListen = mk ("listen", [this] { listen (nwrList.selected); });
        nwrStop = mk ("stop", [this] { proc.nwrUserOn.store (false); proc.nwrUrl = {}; if (auto* r = proc.weatherRadio()) r->disconnect(); nwrList.refresh(); });
        nwrDry = std::make_unique<ParamBar> (*proc.apvts.getParameter ("rddry"), "hear it dry (to the output)"); addAndMakeVisible (*nwrDry);
        nwrIn = std::make_unique<ChoiceMenu> (*proc.apvts.getParameter ("rdin"), "the network hears"); addAndMakeVisible (*nwrIn);
        refresh = mk ("refresh all", [this] { if (auto* w = proc.weatherService()) w->refreshNow(); if (auto* r = proc.weatherRadio()) r->refreshStations (true); });
        for (int k = 0; k < kWxSlots; ++k) { rows.push_back (std::make_unique<WeatherMapRow> (proc, k)); addAndMakeVisible (*rows.back()); }
        auto P = [this] (const char* id) -> juce::RangedAudioParameter& { return *proc.apvts.getParameter (id); };
        wxOn = std::make_unique<ParamToggle> (P ("wxon"), "weather mapping"); addAndMakeVisible (*wxOn);
        ahead = std::make_unique<ParamBar> (P ("wxahead"), "forecast look-ahead"); addAndMakeVisible (*ahead);
        lapse = std::make_unique<ParamBar> (P ("wxlapse"), "time-lapse (forecast hours per minute)"); addAndMakeVisible (*lapse);
        fillTexts();
        nwrList.refresh();
        startTimerHz (4);
    }
    void visibilityChanged() override { proc.weatherPageOpen.store (isVisible()); }
    void paint (juce::Graphics& g) override
    {
        for (auto& pn : panes) drawWindow (g, pn.r, pn.title, true);
        auto* ws = proc.weatherService();
        if (! ws) { g.setColour (C::muted); g.setFont (font (12)); g.drawText ("starting the weather...", getLocalBounds(), juce::Justification::centred); return; }
        const auto snap = ws->snapshot();
        if (! snap) return;
        const auto& S = *snap; const auto& D = S.derived; const auto& obs = S.nws.latest;
        // ---- place
        {
            auto r = placeBox; g.setFont (monoMed (12)); g.setColour (C::text);
            g.drawText (wxui::u8 (S.location.name) + (S.location.admin1.empty() ? juce::String() : ", " + wxui::u8 (S.location.admin1)) + "  " + wxui::u8 (S.location.countryCode), r.removeFromTop (16), juce::Justification::centredLeft, true);
            g.setFont (mono (9.5f)); g.setColour (C::text2);
            auto line = [&] (const juce::String& t) { g.drawText (t, r.removeFromTop (12), juce::Justification::centredLeft, true); };
            line (wxui::n (S.location.lat, 4) + ", " + wxui::n (S.location.lon, 4) + "   elevation " + wxui::n (S.location.elevation, 0, "m") + "   " + wxui::u8 (S.location.timezone));
            const auto& pt = S.nws.point;
            if (pt.valid) { line ("nws " + wxui::u8 (pt.office) + " grid " + juce::String (pt.gridX) + "," + juce::String (pt.gridY) + "   zone " + wxui::u8 (pt.forecastZone) + "   county " + wxui::u8 (pt.county));
                            line ("radar " + wxui::u8 (pt.radarStation) + "   fire zone " + wxui::u8 (pt.fireWeatherZone) + "   nwr " + wxui::u8 (pt.nwrTransmitter) + " same " + wxui::u8 (pt.nwrSameCode)); }
            else line (S.us ? "nws: looking up the grid..." : "outside the nws (us) coverage: open-meteo only");
        }
        // ---- now: the observation and what follows
        {
            auto r = nowBox;
            g.setFont (monoMed (30)); g.setColour (C::text);
            g.drawText (wxui::n (D.tempC, 1) + juce::String::fromUTF8 ("°c"), r.removeFromTop (34), juce::Justification::centredLeft);
            g.setFont (font (12, 1)); g.drawText (wxui::u8 (D.weatherText.empty() ? obs.text : D.weatherText) + "   " + juce::String::fromUTF8 ("feels ") + wxui::n (D.feelsLikeC, 1, "°c"), r.removeFromTop (16), juce::Justification::centredLeft, true);
            g.setFont (mono (9)); g.setColour (C::muted);
            g.drawText ("now from " + wxui::u8 (D.nowSource) + (obs.valid ? "   station " + wxui::u8 (obs.stationId) + " " + wxui::u8 (obs.stationName) + " at " + wxui::timeText (obs.time) : juce::String()), r.removeFromTop (12), juce::Justification::centredLeft, true);
            r.removeFromTop (3);
            auto kv = [&] (const juce::String& k, const juce::String& v)
            { auto row = r.removeFromTop (12); g.setFont (mono (9.5f)); g.setColour (C::text2); g.drawText (k, row, juce::Justification::centredLeft); g.setColour (C::text); g.drawText (v, row, juce::Justification::centredRight, true); };
            kv ("dew point / depression", wxui::n (D.dewC, 1, "°c") + " / " + wxui::n (D.dewDepression, 1, "k"));
            kv ("relative humidity", wxui::n (D.rh, 0, "%")); kv ("wet bulb", wxui::n (D.wetBulbC, 1, "°c"));
            kv ("wind", wxui::n (D.windDir, 0, "°") + " " + wxui::u8 (D.compass) + "  " + wxui::n (D.windMs, 1, "m/s") + "  gust " + wxui::n (D.gustMs, 1, "m/s"));
            kv ("beaufort", juce::String (D.beaufort) + " " + wxui::u8 (D.beaufortName));
            kv ("pressure msl / station", wxui::n (D.pressureHpa, 1, "hpa") + " / " + wxui::n (D.surfacePressureHpa, 1));
            kv ("tendency 3 h", wxui::n (D.pressureTendency3h, 1, "hpa") + " " + wxui::u8 (D.pressureTendencyText));
            kv ("visibility", wxui::n (D.visibilityM / 1000, 1, "km")); kv ("cloud base (spread x 125 m)", wxui::n (D.cloudBaseM, 0, "m"));
            kv ("mixing ratio / abs. humidity", wxui::n (D.mixingRatio, 1, "g/kg") + " / " + wxui::n (D.absoluteHumidity, 1, "g/m3"));
            kv ("vapour pressure deficit", wxui::n (D.vpdKpa, 2, "kpa")); kv (juce::String::fromUTF8 ("θ / θe"), wxui::n (D.thetaK, 1, "k") + " / " + wxui::n (D.thetaEK, 1, "k"));
            kv ("air density / density altitude", wxui::n (D.airDensity, 3, "kg/m3") + " / " + wxui::n (D.densityAltitudeM, 0, "m"));
            kv ("cape / li / cin", wxui::n (D.cape, 0, "j/kg") + " / " + wxui::n (D.liftedIndex, 1) + " / " + wxui::n (D.cin, 0));
            kv ("stability", wxui::u8 (D.stability)); kv ("freezing level / boundary layer", wxui::n (D.freezingLevelM, 0, "m") + " / " + wxui::n (D.boundaryLayerM, 0, "m"));
            kv ("uv / air quality", wxui::n (D.uv, 1) + " " + wxui::u8 (D.uvCategory) + " / aqi " + wxui::n (D.aqi, 0) + " " + wxui::u8 (D.aqiCategory));
            if (obs.valid)
            {
                kv ("24 h max / min", wxui::n (obs.max24C, 1, "°c") + " / " + wxui::n (obs.min24C, 1, "°c"));
                kv ("precip 1 / 3 / 6 h", wxui::n (obs.precip1h, 1) + " / " + wxui::n (obs.precip3h, 1) + " / " + wxui::n (obs.precip6h, 1, "mm"));
                juce::String clouds; for (auto& c : obs.clouds) clouds << wxui::u8 (c.amount) << " " << wxui::n (c.baseM, 0) << "  ";
                kv ("cloud layers (m)", clouds.isEmpty() ? juce::String ("clear / none reported") : clouds);
                r.removeFromTop (3); g.setFont (mono (9)); g.setColour (C::text);
                g.drawFittedText ("metar  " + wxui::u8 (obs.rawMessage), r.removeFromTop (26), juce::Justification::topLeft, 2);
            }
        }
        // ---- sun and moon
        {
            auto r = astroBox;
            auto kv = [&] (const juce::String& k, const juce::String& v)
            { auto row = r.removeFromTop (12); g.setFont (mono (9.5f)); g.setColour (C::text2); g.drawText (k, row, juce::Justification::centredLeft); g.setColour (C::text); g.drawText (v, row, juce::Justification::centredRight, true); };
            kv ("sun elevation / azimuth", wxui::n (D.sun.elevation, 2, "°") + " / " + wxui::n (D.sun.azimuth, 1, "°"));
            kv ("declination / equation of time", wxui::n (D.sun.declination, 2, "°") + " / " + wxui::n (D.sun.equationOfTime, 1, "min"));
            kv ("sunrise / noon / sunset", wxui::timeText (D.sunTimes.sunrise) + " / " + wxui::timeText (D.sunTimes.solarNoon) + " / " + wxui::timeText (D.sunTimes.sunset));
            kv ("civil / nautical / astronomical dawn", wxui::timeText (D.sunTimes.civilDawn) + " / " + wxui::timeText (D.sunTimes.nauticalDawn) + " / " + wxui::timeText (D.sunTimes.astroDawn));
            kv ("day length / noon elevation", wxui::n (D.sunTimes.dayLength / 3600, 2, "h") + " / " + wxui::n (D.sunTimes.noonElevation, 1, "°"));
            kv ("moon phase / illumination / age", wxui::n (D.moon.phase, 3) + " / " + wxui::n (D.moon.illumination * 100, 1, "%") + " / " + wxui::n (D.moon.ageDays, 1, "d"));
            kv ("next new / full moon", wxui::timeText (D.nextNewMoon, true) + " / " + wxui::timeText (D.nextFullMoon, true));
        }
        // ---- the forecast strips
        paintForecast (g, S);
        // ---- the sounding
        paintSounding (g, D.sounding);
        // ---- the weather radio
        if (auto* wr = proc.weatherRadio())
        {
            const auto st = wr->status(); auto r = radioBox;
            g.setFont (mono (9.5f)); g.setColour (C::text);
            g.drawText (juce::String (weather::radioStateName (st.state)) + "   " + wxui::u8 (st.stationLabel), r.removeFromTop (12), juce::Justification::centredLeft, true);
            g.setColour (C::text2);
            g.drawText (wxui::u8 (st.reason), r.removeFromTop (12), juce::Justification::centredLeft, true);
            g.drawText ("mp3 " + juce::String (st.mp3Bitrate) + " kbps  " + juce::String (st.sampleRate) + " hz  " + juce::String (st.channels) + " ch   buffer " + wxui::n (st.bufferSeconds, 2, "s") + " (target " + wxui::n (st.targetSeconds, 2) + ")",
                        r.removeFromTop (12), juce::Justification::centredLeft, true);
            g.drawText ("level " + wxui::n (st.rmsDb, 1, "db") + " rms  " + wxui::n (st.peakDb, 1) + " peak   drift " + wxui::n (st.ratioCorrectionPpm, 0, "ppm") + "   underruns " + juce::String ((juce::int64) st.underruns)
                        + "   reconnects " + juce::String ((juce::int64) st.reconnects), r.removeFromTop (12), juce::Justification::centredLeft, true);
            g.setColour (st.alarmActive ? juce::Colours::white : C::muted);
            g.drawText (st.alarmActive ? "1050 HZ WARNING ALARM " + wxui::n (st.alarmSeconds, 1, "s") : "same carrier " + wxui::n (st.sameCarrier, 2) + "   no alarm tone", r.removeFromTop (12), juce::Justification::centredLeft, true);
            r.removeFromTop (3);
            const auto log = wr->alertLog();
            g.setColour (C::muted); g.drawText ("decoded same / eas (" + juce::String ((int) log.size()) + ")", r.removeFromTop (12), juce::Justification::centredLeft);
            g.setColour (C::text);
            for (int i = (int) log.size(); --i >= 0 && r.getHeight() >= 12;) g.drawText (wxui::u8 (log[(size_t) i].text), r.removeFromTop (12), juce::Justification::centredLeft, true);
        }
        // ---- sources
        {
            auto r = srcBox; g.setFont (mono (8.5f));
            for (auto& s : S.status)
            {
                if (r.getHeight() < 11) break;
                auto row = r.removeFromTop (11);
                g.setColour (s.state == "ok" ? C::text2 : C::muted);
                g.drawText (wxui::u8 (s.name), row.removeFromLeft (row.getWidth() / 2), juce::Justification::centredLeft, true);
                g.drawText (wxui::u8 (s.state) + (s.http ? " " + juce::String (s.http) : juce::String()) + (s.fromCache ? " cache" : "") + "  " + juce::String ((int) s.millis) + " ms  "
                            + (wxui::ok (s.lastSuccess) ? wxui::timeText (s.lastSuccess) : juce::String ("-")), row, juce::Justification::centredRight, true);
            }
            g.setColour (C::muted); juce::String at; for (auto& a : S.attributions) at << wxui::u8 (a) << "   ";
            g.drawFittedText (at, attrBox, juce::Justification::topLeft, 3);
        }
    }
    void resized() override
    {
        panes.clear();
        auto pane = [this] (juce::Rectangle<int> b, const juce::String& t) { panes.push_back ({ b, t }); return b.reduced (8, 0).withTrimmedTop (28).withTrimmedBottom (6); };
        auto r = getLocalBounds();
        const int side = 310;
        auto left = r.removeFromLeft (side); r.removeFromLeft (10); auto right = r.removeFromRight (side); r.removeFromRight (10);
        // left
        auto a = pane (left.removeFromTop (112), "place");
        search.setBounds (a.removeFromTop (24)); a.removeFromTop (4); placeBox = a;
        left.removeFromTop (10);
        nowBox = pane (left.removeFromTop (left.getHeight() - 112), "now"); left.removeFromTop (10);
        astroBox = pane (left, "sun · moon");
        panes.back().title = juce::String::fromUTF8 ("sun · moon");
        // centre
        forecastBox = pane (r.removeFromTop (360), "forecast, the next 7 days"); r.removeFromTop (10);
        auto lower = r;
        auto sndCol = lower.removeFromLeft (lower.getWidth() / 3); lower.removeFromLeft (10);
        soundingBox = pane (sndCol, "sounding");
        auto fc = pane (lower.removeFromLeft (lower.getWidth() / 2 - 5), "nws forecast"); lower.removeFromLeft (10);
        forecastText.setBounds (fc);
        discussionText.setBounds (pane (lower, "alerts · discussion"));
        panes.back().title = juce::String::fromUTF8 ("alerts · forecast discussion");
        // right
        auto w = pane (right.removeFromTop (330), "noaa weather radio");
        { auto row = w.removeFromBottom (24); nwrListen->setBounds (row.removeFromLeft (row.getWidth() / 3).reduced (2, 0)); nwrStop->setBounds (row.removeFromLeft (row.getWidth() / 2).reduced (2, 0)); refresh->setBounds (row.reduced (2, 0)); }
        nwrDry->setBounds (w.removeFromBottom (32)); w.removeFromBottom (2);
        nwrIn->setBounds (w.removeFromBottom (24)); w.removeFromBottom (4);
        radioBox = w.removeFromBottom (96); w.removeFromBottom (4);
        nwrList.setBounds (w);
        right.removeFromTop (10);
        auto m = pane (right.removeFromTop (290), "weather -> parameters");
        panes.back().title = juce::String::fromUTF8 ("weather → parameters");
        { auto row = m.removeFromTop (24); wxOn->setBounds (row.removeFromLeft (160)); } m.removeFromTop (4);
        ahead->setBounds (m.removeFromTop (34)); lapse->setBounds (m.removeFromTop (34)); m.removeFromTop (4);
        for (auto& row : rows) { row->setBounds (m.removeFromTop (m.getHeight() / (int) (rows.end() - std::find (rows.begin(), rows.end(), row)))); }
        right.removeFromTop (10);
        auto s = pane (right, "sources");
        attrBox = s.removeFromBottom (30); srcBox = s;
    }
private:
    struct Pane { juce::Rectangle<int> r; juce::String title; };
    void style (juce::TextEditor& e)
    {
        e.setColour (juce::TextEditor::backgroundColourId, C::bg.brighter (0.03f)); e.setColour (juce::TextEditor::textColourId, C::text);
        e.setColour (juce::TextEditor::outlineColourId, C::edge); e.setColour (juce::TextEditor::focusedOutlineColourId, C::topLine);
    }
    void listen (int i)
    {
        if (! juce::isPositiveAndBelow (i, (int) nwrCache.size())) return;
        const auto& s = nwrCache[(size_t) i];
        proc.nwrUrl = wxui::u8 (s.url); proc.nwrLabel = wxui::u8 (s.label()); proc.nwrUserOn.store (true);
        proc.radioBecomesInput (2);   // listening makes the weather radio what the network hears
        if (auto* r = proc.weatherRadio()) r->connect (s);
        nwrList.refresh();
    }
    void doSearch()
    {
        const auto q = search.getText().trim().toStdString(); if (q.empty()) return;
        juce::Component::SafePointer<WeatherView> safe (this);
        std::thread ([safe, q]
        {
            std::string err; auto res = weather::geocode (q, &err, 10);
            juce::MessageManager::callAsync ([safe, res]
            {
                if (safe == nullptr) return;
                if (res.empty()) { safe->search.setText ("no place found", false); return; }
                juce::PopupMenu m;
                for (int i = 0; i < (int) res.size(); ++i) m.addItem (i + 1, wxui::u8 (res[(size_t) i].name) + ", " + wxui::u8 (res[(size_t) i].admin1) + ", " + wxui::u8 (res[(size_t) i].country));
                m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&safe->search), [safe, res] (int r)
                {
                    if (safe == nullptr || r <= 0) return;
                    safe->proc.setWeatherLocation (res[(size_t) r - 1]); safe->search.clear(); safe->nwrList.refresh(); safe->repaint();
                });
            });
        }).detach();
    }
    void timerCallback() override
    {
        if (! isShowing()) return;
        proc.weatherPageOpen.store (true);
        fillTexts();
        if (auto* r = proc.weatherRadio(); r && r->stationsVersion() != seenNwr) { seenNwr = r->stationsVersion(); nwrList.refresh(); }
        for (auto& row : rows) row->repaint();
        repaint();
    }
    void fillTexts()
    {
        auto* ws = proc.weatherService();
        if (ws && ws->snapshotVersion() != seenSnap)
        {
            seenSnap = ws->snapshotVersion();
            if (auto snap = ws->snapshot())
            {
                juce::String f;
                for (auto& p : snap->nws.forecast.periods) f << wxui::u8 (p.name).toUpperCase() << "   " << wxui::n (p.tempC, 0) << juce::String::fromUTF8 ("°c   ") << wxui::u8 (p.windDirection) << " " << wxui::u8 (p.windSpeed)
                                                             << "   pop " << wxui::n (p.pop, 0, "%") << "\n" << wxui::u8 (p.detailedForecast) << "\n\n";
                if (f.isEmpty() && ! snap->om.daily.empty()) f = "no nws forecast here (outside the us): see the strips above (open-meteo)";
                forecastText.setText (f, false);
                juce::String d;
                for (auto& al : snap->nws.alerts)
                {
                    d << "ALERT  " << wxui::u8 (al.event).toUpperCase() << "   " << wxui::u8 (al.severity) << " / " << wxui::u8 (al.urgency) << " / " << wxui::u8 (al.certainty) << "\n"
                      << wxui::u8 (al.headline) << "\n" << "onset " << wxui::timeText (al.onset, true) << "   ends " << wxui::timeText (al.ends, true) << "   same " << wxui::u8 (al.eventCodeSame) << "\n";
                    for (auto& v : al.vtec) d << "vtec " << wxui::u8 (v.raw) << "  " << wxui::u8 (v.actionName) << " " << wxui::u8 (v.phenomenaName) << " " << wxui::u8 (v.significanceName) << "\n";
                    d << wxui::u8 (al.description) << "\n" << wxui::u8 (al.instruction) << "\n\n";
                }
                if (snap->nws.alerts.empty()) d << "no active alerts for this point\n\n";
                if (snap->nws.afd.valid)
                {
                    d << "AREA FORECAST DISCUSSION  " << wxui::u8 (snap->nws.afd.office) << "  issued " << wxui::timeText (snap->nws.afd.issued, true) << "\n\n";
                    for (auto& sec : snap->nws.afd.sections) d << wxui::u8 (sec.title) << "\n" << wxui::u8 (sec.body) << "\n\n";
                }
                if (snap->nws.nwr.valid) { d << "ON THE WEATHER RADIO NOW (" << wxui::u8 (snap->nws.nwr.transmitter) << " " << wxui::u8 (snap->nws.nwr.frequency) << ")\n"; for (auto& par : snap->nws.nwr.paragraphs) d << wxui::u8 (par) << "\n"; }
                discussionText.setText (d, false);
            }
        }
    }
    void paintForecast (juce::Graphics& g, const weather::Snapshot& S)
    {
        auto r = forecastBox;
        const auto& om = S.om; const double now = juce::Time::currentTimeMillis() / 1000.0;
        const double t0 = now - 6 * 3600, t1 = now + 7 * 86400;
        auto X = [&] (double t) { return (float) (r.getX() + r.getWidth() * (t - t0) / (t1 - t0)); };
        struct Strip { const char* title; std::vector<std::pair<const char*, int>> keys; double lo, hi; bool bars; };   // style: 0 solid, 1 dashed, 2 dotted
        const Strip strips[] = {
            { "temperature, dew point, feels like (c)", { { "temperature_2m", 0 }, { "dew_point_2m", 1 }, { "apparent_temperature", 2 } }, -20, 40, false },
            { "precipitation probability (%) and amount (mm/h)", { { "precipitation_probability", 0 } }, 0, 100, true },
            { "wind, gusts (m/s)", { { "wind_speed_10m", 0 }, { "wind_gusts_10m", 1 } }, 0, 25, false },
            { "pressure msl (hpa)", { { "pressure_msl", 0 } }, 975, 1045, false },
            { "cloud low / mid / high (%)", { { "cloud_cover_low", 0 }, { "cloud_cover_mid", 1 }, { "cloud_cover_high", 2 } }, 0, 100, false },
            { "cape (j/kg)", { { "cape", 0 } }, 0, 3000, false } };
        const int n = (int) std::size (strips); const int h = (r.getHeight() - 14) / n;
        // day lines
        for (double d = std::ceil (t0 / 86400) * 86400; d < t1; d += 86400)
        {
            g.setColour (juce::Colours::white.withAlpha (0.12f)); g.fillRect (X (d), (float) r.getY(), 1.0f, (float) r.getHeight() - 14);
            g.setFont (mono (8.5f)); g.setColour (C::muted); g.drawText (wxui::timeText (d, true).substring (0, 10), juce::Rectangle<float> (X (d) + 2, (float) r.getBottom() - 12, 80, 11), juce::Justification::centredLeft);
        }
        for (int k = 0; k < n; ++k)
        {
            auto sr = juce::Rectangle<float> ((float) r.getX(), (float) (r.getY() + k * h), (float) r.getWidth(), (float) h - 4);
            g.setColour (juce::Colours::white.withAlpha (0.08f)); g.drawRect (sr, 1.0f);
            g.setFont (mono (8.5f)); g.setColour (C::muted); g.drawText (strips[k].title, sr.reduced (3, 1), juce::Justification::topLeft);
            auto Y = [&] (double v) { return sr.getBottom() - 2 - (sr.getHeight() - 12) * (float) juce::jlimit (0.0, 1.0, (v - strips[k].lo) / (strips[k].hi - strips[k].lo)); };
            for (auto& [key, style] : strips[k].keys)
            {
                const auto* s = om.h (key); if (! s || s->empty()) continue;
                if (strips[k].bars)
                {
                    for (auto& p : s->pts) if (p.t >= t0 && p.t <= t1 && std::isfinite (p.v)) { g.setColour (juce::Colours::white.withAlpha (0.25f + 0.5f * (float) (p.v / 100))); g.fillRect (X (p.t), Y (p.v), std::max (1.0f, X (p.t + 3600) - X (p.t) - 0.5f), sr.getBottom() - 2 - Y (p.v)); }
                    if (const auto* q = om.h ("precipitation")) for (auto& p : q->pts) if (p.t >= t0 && p.t <= t1 && p.v > 0) { g.setColour (juce::Colours::white); g.fillRect (X (p.t), sr.getBottom() - 2 - (float) std::min (1.0, p.v / 5) * (sr.getHeight() - 12), 1.5f, 2.0f); }
                    continue;
                }
                juce::Path path; bool started = false;
                for (auto& p : s->pts) { if (p.t < t0 || p.t > t1 || ! std::isfinite (p.v)) continue; if (! started) { path.startNewSubPath (X (p.t), Y (p.v)); started = true; } else path.lineTo (X (p.t), Y (p.v)); }
                g.setColour (juce::Colours::white.withAlpha (style == 0 ? 0.95f : 0.6f));
                if (style == 0) g.strokePath (path, juce::PathStrokeType (1.2f));
                else { juce::Path d2; const float da[] = { style == 1 ? 4.0f : 1.0f, 3 }; juce::PathStrokeType (1).createDashedStroke (d2, path, da, 2); g.fillPath (d2); }
            }
            // wind direction ticks on the wind strip
            if (k == 2) if (const auto* dir = om.h ("wind_direction_10m"))
                for (size_t i = 0; i < dir->pts.size(); i += 3)
                {
                    const auto& p = dir->pts[i]; if (p.t < t0 || p.t > t1) continue;
                    const float a = (float) ((p.v + 180) * M_PI / 180), x = X (p.t), y = sr.getY() + 14;
                    g.setColour (juce::Colours::white.withAlpha (0.6f)); g.drawLine (x, y, x + 5 * std::sin (a), y - 5 * std::cos (a), 1.0f);
                }
        }
        // now, and the time the mapping reads
        g.setColour (juce::Colours::white); g.fillRect (X (now), (float) r.getY(), 1.5f, (float) r.getHeight() - 14);
        if (auto* ws = proc.weatherService()) { const double mt = ws->modTime(); if (std::isfinite (mt) && std::abs (mt - now) > 600) for (float y = (float) r.getY(); y < r.getBottom() - 14; y += 5) g.fillRect (X (mt), y, 1.0f, 3.0f); }
    }
    void paintSounding (juce::Graphics& g, const weather::Sounding& snd)
    {
        auto r = soundingBox;
        g.setFont (mono (9)); g.setColour (C::text2);
        g.drawText ("k index " + wxui::n (snd.kIndex, 1) + "   total totals " + wxui::n (snd.totalTotals, 1) + "   shear 0-6 km " + wxui::n (snd.shear0to6kmMs, 1, "m/s"), r.removeFromTop (12), juce::Justification::centredLeft, true);
        g.drawText ("lapse 850-500 " + wxui::n (snd.lapse850to500, 1, "k/km") + "   700-500 " + wxui::n (snd.lapse700to500, 1, "k/km"), r.removeFromTop (12), juce::Justification::centredLeft, true);
        r.removeFromTop (4);
        if (snd.levels.empty()) return;
        auto plot = r.removeFromLeft (r.getWidth() * 3 / 5).toFloat().reduced (2);
        g.setColour (juce::Colours::white.withAlpha (0.08f)); g.drawRect (plot, 1.0f);
        // temperature (solid) and dew point (dashed) against height (log pressure), wind barbs at the right
        auto Y = [&] (double hpa) { return plot.getBottom() - plot.getHeight() * (float) ((std::log (1050.0) - std::log (hpa)) / (std::log (1050.0) - std::log (200.0))); };
        auto Xt = [&] (double c) { return plot.getX() + plot.getWidth() * (float) juce::jlimit (0.0, 1.0, (c + 60) / 100); };
        for (int hpa : { 1000, 850, 700, 500, 300, 250 }) { g.setColour (juce::Colours::white.withAlpha (0.1f)); g.fillRect (plot.getX(), Y (hpa), plot.getWidth(), 1.0f); g.setColour (C::muted); g.drawText (juce::String (hpa), juce::Rectangle<float> (plot.getX() + 2, Y (hpa) - 10, 30, 9), juce::Justification::centredLeft); }
        juce::Path pt, pd; bool s1 = false, s2 = false;
        for (auto& l : snd.levels)
        {
            if (wxui::ok (l.tC)) { if (! s1) { pt.startNewSubPath (Xt (l.tC), Y (l.hPa)); s1 = true; } else pt.lineTo (Xt (l.tC), Y (l.hPa)); }
            if (wxui::ok (l.tdC)) { if (! s2) { pd.startNewSubPath (Xt (l.tdC), Y (l.hPa)); s2 = true; } else pd.lineTo (Xt (l.tdC), Y (l.hPa)); }
            if (wxui::ok (l.windDir) && wxui::ok (l.windMs))
            {
                const float a = (float) (l.windDir * M_PI / 180), x = plot.getRight() - 10, y = Y (l.hPa), len = 4 + std::min (14.0f, (float) l.windMs * 0.4f);
                g.setColour (juce::Colours::white.withAlpha (0.7f)); g.drawLine (x, y, x + len * std::sin (a), y - len * std::cos (a), 1.0f);
            }
        }
        g.setColour (juce::Colours::white); g.strokePath (pt, juce::PathStrokeType (1.3f));
        { juce::Path d2; const float da[] = { 3, 3 }; juce::PathStrokeType (1).createDashedStroke (d2, pd, da, 2); g.setColour (juce::Colours::white.withAlpha (0.7f)); g.fillPath (d2); }
        // the table
        r.removeFromLeft (6); g.setFont (mono (8.5f));
        g.setColour (C::muted); g.drawText ("hpa   t    td   m/s  m", r.removeFromTop (11), juce::Justification::centredLeft);
        g.setColour (C::text2);
        for (auto& l : snd.levels) { if (r.getHeight() < 11) break; g.drawText (juce::String (l.hPa).paddedRight (' ', 5) + " " + wxui::n (l.tC, 0).paddedRight (' ', 4) + " " + wxui::n (l.tdC, 0).paddedRight (' ', 4) + " " + wxui::n (l.windMs, 0).paddedRight (' ', 4) + " " + wxui::n (l.heightM, 0), r.removeFromTop (11), juce::Justification::centredLeft); }
    }
    Processor& proc;
    juce::TextEditor search, forecastText, discussionText;
    TextList nwrList; std::vector<weather::NwrStation> nwrCache; std::vector<int> nwrIdx;
    std::vector<std::unique_ptr<CutButton>> btns; CutButton *nwrListen = nullptr, *nwrStop = nullptr, *refresh = nullptr;
    std::vector<std::unique_ptr<WeatherMapRow>> rows; std::unique_ptr<ParamToggle> wxOn; std::unique_ptr<ParamBar> ahead, lapse, nwrDry; std::unique_ptr<ChoiceMenu> nwrIn;
    std::vector<Pane> panes; juce::Rectangle<int> placeBox, nowBox, astroBox, forecastBox, soundingBox, radioBox, srcBox, attrBox;
    uint64_t seenSnap = 0; uint32_t seenNwr = 0;
};
} // namespace ns::ui
