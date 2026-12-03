// The radio + weather hub's screen API: call(op, json) -> json. Runs on the screen's thread (never the audio thread);
// everything here goes through the desktop code's own thread-safe calls.
#include "NeuroRadio.h"
#include <cstdio>

namespace tf
{
namespace
{
using juce::var;
using juce::DynamicObject;
using juce::Array;
namespace R = ns::radio;
namespace W = ns::weather;

struct Obj
{
    DynamicObject* o = new DynamicObject();
    Obj& set (const char* k, const var& v) { o->setProperty (k, v); return *this; }
    var done() { return var (o); }
};
var str (const std::string& s) { return var (juce::String (s)); }
double num (const var& a, const char* k, double def = 0) { const auto& v = a[k]; return v.isVoid() ? def : (double) v; }
std::string text (const var& a, const char* k) { return a[k].toString().toStdString(); }
bool flag (const var& a, const char* k) { return (bool) a[k]; }
var nanOrNum (double v) { return std::isfinite (v) ? var (v) : var(); }

var stationVar (const R::KiwiStation& s, int index, bool fav, double fromLat, double fromLon)
{
    Obj o;
    o.set ("i", index).set ("name", str (s.name)).set ("url", str (s.url)).set ("location", str (s.location)).set ("antenna", str (s.antenna))
     .set ("users", s.users).set ("max", s.usersMax).set ("snr", s.snr).set ("lo", s.loKHz).set ("hi", s.hiKHz).set ("fav", fav).set ("offline", s.offline);
    const double d = W::distanceKm (fromLat, fromLon, s.lat, s.lon);
    o.set ("km", nanOrNum (d));
    return o.done();
}

var locVar (const W::Location& l) { return Obj().set ("name", str (l.displayName())).set ("lat", nanOrNum (l.lat)).set ("lon", nanOrNum (l.lon)).set ("coords", str (l.coordinates())).set ("tz", str (l.timezone)).set ("us", l.isUS()).done(); }
}

std::string NeuroRadio::call (const std::string& op, const std::string& argsJson)
{
    const var a = juce::JSON::parse (juce::String (argsJson));
    std::lock_guard<std::mutex> lk (m);
    var out;

    // ---------------------------------------------------------------------------------------------- the receiver
    if (op == "state")
    {
        auto& r = radioObj();
        const auto si = r.stationInfo();
        const auto pb = r.getPassband();
        const auto d = r.getDspSettings();
        const auto wv = r.getWaterfallView();
        const auto va = r.getVfo (0), vb = r.getVfo (1);
        char sun[16]; R::dsp::sUnitsText (r.sMeterDbm(), sun, sizeof sun);
        Obj o;
        o.set ("on", enabled).set ("link", R::linkStateName (r.linkState())).set ("status", r.statusText())
         .set ("rx", Obj().set ("name", si.name).set ("location", si.location).set ("antenna", si.antenna).set ("url", si.url).set ("users", si.users).set ("max", si.usersMax).done())
         .set ("kHz", r.getFrequency()).set ("mode", (int) r.getMode()).set ("modeName", R::dsp::modeName (r.getMode())).set ("lo", pb.lo).set ("hi", pb.hi)
         .set ("vfo", r.activeVfo()).set ("vfoA", va.kHz).set ("vfoB", vb.kHz).set ("modeA", R::dsp::modeName (va.mode)).set ("modeB", R::dsp::modeName (vb.mode))
         .set ("agc", (int) d.agc).set ("gain", d.manualGainDb).set ("sq", d.squelch).set ("sqLevel", d.squelchLevel).set ("nr", d.nr).set ("nrAmount", d.nrAmount)
         .set ("notch", d.notch).set ("nb", d.nb).set ("nbThr", d.nbThreshold).set ("cw", d.cwPitch).set ("volume", d.volume)
         .set ("dbm", r.sMeterDbm()).set ("peak", r.sMeterPeakDbm()).set ("sunits", sun).set ("pbDbm", r.passbandDbm()).set ("sqOpen", r.squelchOpen())
         .set ("sync", r.syncLocked()).set ("syncHz", r.syncOffsetHz()).set ("overload", r.adcOverload()).set ("buffer", r.bufferedSeconds()).set ("latency", r.latencyMs())
         .set ("wfOn", wv.on).set ("zoom", wv.zoom).set ("zoomMax", wv.zoomMax).set ("centre", wv.centreKHz).set ("start", wv.startKHz).set ("span", wv.spanKHz)
         .set ("minDb", wv.minDb).set ("maxDb", wv.maxDb).set ("follow", (int) wv.follow).set ("wfStatus", str (r.waterfallStatus())).set ("rows", (juce::int64) r.waterfallRowsWritten())
         .set ("rec", r.isRecording()).set ("recSec", r.recordedSeconds()).set ("recFile", r.recordingFileName().getFileName())
         .set ("list", r.stationListStatus()).set ("match", r.isMatchMode()).set ("src", src.load()).set ("user", userOn.load())
         .set ("place", locVar (loc)).set ("placeFromIp", fromIp);
        {   // (1.2, synced) what the link is doing, in words; problem = draw it prominently
            const auto lr = r.linkReport();
            o.set ("report", lr.text).set ("moved", lr.moved).set ("problem", lr.problem).set ("phase", (int) lr.phase).set ("failed", r.failedReceiverCount())
             .set ("demod", swDemod.load());
        }
        out = o.done();
    }
    else if (op == "listen") { userOn.store (flag (a, "on")); }
    else if (op == "shist")
    {
        float h[240];
        radioObj().sMeterHistory (h, 240);
        Array<var> arr; for (float x : h) arr.add (x);
        out = var (arr);
    }
    else if (op == "tune") radioObj().setFrequency (num (a, "kHz", 7100));
    else if (op == "step") radioObj().step ((int) num (a, "dir", 1), (R::Step) (int) num (a, "size", 1));
    else if (op == "mode") radioObj().setMode ((R::Mode) juce::jlimit (0, (int) R::Mode::Count - 1, (int) num (a, "mode")));
    else if (op == "pb") radioObj().setPassband ((float) num (a, "lo", -4500), (float) num (a, "hi", 4500));
    else if (op == "pbreset") radioObj().resetPassband();
    else if (op == "vfo") radioObj().selectVfo ((int) num (a, "which"));
    else if (op == "vfoswap") radioObj().toggleVfo();
    else if (op == "vfoeq") radioObj().equalizeVfos();
    else if (op == "dsp")
    {
        auto& r = radioObj();
        auto d = r.getDspSettings();
        if (a.hasProperty ("agc")) d.agc = (R::AgcMode) (int) num (a, "agc");
        if (a.hasProperty ("gain")) d.manualGainDb = (float) num (a, "gain");
        if (a.hasProperty ("sq")) d.squelch = flag (a, "sq");
        if (a.hasProperty ("sqLevel")) d.squelchLevel = (float) num (a, "sqLevel");
        if (a.hasProperty ("nr")) d.nr = flag (a, "nr");
        if (a.hasProperty ("nrAmount")) d.nrAmount = (float) num (a, "nrAmount");
        if (a.hasProperty ("notch")) d.notch = flag (a, "notch");
        if (a.hasProperty ("nb")) d.nb = flag (a, "nb");
        if (a.hasProperty ("nbThr")) d.nbThreshold = (float) num (a, "nbThr");
        if (a.hasProperty ("cw")) d.cwPitch = (float) num (a, "cw");
        if (a.hasProperty ("volume")) d.volume = (float) num (a, "volume");
        r.setDspSettings (d);
    }
    else if (op == "wf")
    {
        auto& r = radioObj();
        if (a.hasProperty ("on")) r.setWaterfall (flag (a, "on"));
        if (a.hasProperty ("zoom")) r.setWaterfallZoom ((int) num (a, "zoom"));
        if (a.hasProperty ("centre")) r.setWaterfallCentre (num (a, "centre"));
        if (a.hasProperty ("speed")) r.setWaterfallSpeed ((int) num (a, "speed"));
        if (a.hasProperty ("follow")) r.setWaterfallFollow ((R::WaterfallFollow) (int) num (a, "follow"));
        if (a.hasProperty ("minDb")) r.setWaterfallRange ((float) num (a, "minDb"), (float) num (a, "maxDb", 0));
    }
    else if (op == "presets")
    {
        Array<var> arr;
        for (const auto& p : R::bandPresets()) arr.add (Obj().set ("name", p.name).set ("group", p.group).set ("lo", p.loKHz).set ("hi", p.hiKHz).set ("tune", p.tuneKHz).done());
        out = var (arr);
    }
    else if (op == "preset") radioObj().tunePreset ((int) num (a, "i"));
    else if (op == "bandplan")
    {
        Array<var> arr;
        const auto& segs = R::bandPlan();
        for (int i : R::bandPlanIn (num (a, "lo"), num (a, "hi")))
        {
            const auto& s = segs[(size_t) i];
            arr.add (Obj().set ("lo", s.loKHz).set ("hi", s.hiKHz).set ("kind", (int) s.kind).set ("label", s.label).done());
        }
        out = var (arr);
    }
    else if (op == "dx")
    {
        Array<var> arr;
        for (const auto& d : radioObj().dxLabels()) arr.add (Obj().set ("kHz", d.kHz).set ("text", str (d.ident)).set ("notes", str (d.notes)).set ("lang", str (d.language)).set ("target", str (d.target)).done());
        out = var (arr);
    }
    // ---------------------------------------------------------------------------------------------- receivers
    else if (op == "connect") { auto& r = radioObj(); r.connectTo (text (a, "url")); savedUrl = text (a, "url"); userOn.store (true); saveSlots(); }
    else if (op == "station") { auto& r = radioObj(); r.connectToStation ((int) num (a, "i")); userOn.store (true); if (auto l = r.stations()) { const int i = (int) num (a, "i"); if (i >= 0 && i < (int) l->size()) { savedUrl = (*l)[(size_t) i].url; saveSlots(); } } }
    else if (op == "nearest") { auto& r = radioObj(); tried.clear(); moveOn (r); userOn.store (true); }
    else if (op == "reconnect") radioObj().reconnect();
    else if (op == "refresh") radioObj().refreshStationList (true);
    else if (op == "stations")
    {
        auto& r = radioObj();
        if (! r.stations()) r.refreshStationList (false);
        R::StationQuery q;
        q.text = text (a, "text");
        q.sort = (R::StationSort) (int) num (a, "sort", (int) R::StationSort::Distance);
        q.hideFull = flag (a, "hideFull");
        q.favouritesOnly = flag (a, "fav");
        if (flag (a, "covers")) q.coversKHz = r.getFrequency();
        Array<var> arr;
        if (auto l = r.stations())
        {
            int count = 0;
            for (int i : r.findStations (q))
            {
                const auto& s = (*l)[(size_t) i];
                auto sv = stationVar (s, i, r.isFavourite (s.url), loc.lat, loc.lon);
                const auto why = r.receiverFailure (s.url);
                if (why.isNotEmpty()) if (auto* d = sv.getDynamicObject()) d->setProperty ("failed", why);
                arr.add (sv);
                if (++count >= 300) break;
            }
        }
        out = Obj().set ("status", r.stationListStatus()).set ("list", var (arr)).done();
    }
    else if (op == "fav") radioObj().setFavourite (text (a, "url"), flag (a, "on"));
    else if (op == "websdr")
    {
        auto& r = radioObj();
        if (flag (a, "refresh") || r.webSdrStations().empty()) r.refreshWebSdrList (flag (a, "refresh"));
        Array<var> arr;
        const auto st = r.webSdrStations();
        const double kHz = r.getFrequency();
        for (size_t i = 0; i < st.size() && i < 400; ++i)
        {
            const auto& s = st[i];
            std::string bands;
            for (auto& b : s.bands) { char t[48]; std::snprintf (t, sizeof t, "%s%.1f-%.1f", bands.empty() ? "" : " ", b.loMHz, b.hiMHz); bands += t; }
            arr.add (Obj().set ("i", (int) i).set ("desc", str (s.description)).set ("url", str (s.url)).set ("users", s.users).set ("bands", str (bands)).set ("covers", s.covers (kHz))
                        .set ("km", nanOrNum (W::distanceKm (loc.lat, loc.lon, s.lat, s.lon))).done());
        }
        out = Obj().set ("status", r.webSdrStatus()).set ("list", var (arr)).done();
    }
    else if (op == "websdropen") out = var (radioObj().openWebSdrInBrowser ((int) num (a, "i")));
    // ---------------------------------------------------------------------------------------------- memories, logbook, recording
    else if (op == "memories")
    {
        Array<var> arr;
        for (const auto& mm : radioObj().getMemories()) arr.add (Obj().set ("name", mm.name).set ("kHz", mm.kHz).set ("mode", R::dsp::modeName (mm.mode)).done());
        out = var (arr);
    }
    else if (op == "memadd") radioObj().addMemory (text (a, "name"));
    else if (op == "memrecall") radioObj().recallMemory ((int) num (a, "i"));
    else if (op == "memdel") radioObj().deleteMemory ((int) num (a, "i"));
    else if (op == "log")
    {
        Array<var> arr;
        for (const auto& e : radioObj().getLog()) arr.add (Obj().set ("utc", e.utc).set ("kHz", e.kHz).set ("mode", R::dsp::modeName (e.mode)).set ("call", e.call).set ("comment", e.comment).set ("rx", e.receiver).done());
        out = var (arr);
    }
    else if (op == "logadd") radioObj().addLogEntry (text (a, "call"), text (a, "comment"));
    else if (op == "logdel") radioObj().deleteLogEntry ((int) num (a, "i"));
    else if (op == "logcsv")
    {
        auto f = juce::File (juce::String (juce::appDataRoot())).getChildFile ("Recordings").getChildFile ("radio-logbook.csv");
        f.replaceWithText (radioObj().logToCsv());
        out = var (f.getFullPathName());
    }
    else if (op == "rec")
    {
        auto& r = radioObj();
        if (flag (a, "on")) out = var (r.startRecording (juce::File (juce::String (juce::appDataRoot())).getChildFile ("Recordings")).getFullPathName());
        else r.stopRecording();
    }
    // ---------------------------------------------------------------------------------------------- space weather
    else if (op == "solar")
    {
        auto& r = radioObj();
        r.setSolarEnabled (true);
        const auto d = r.solar().data();
        Obj o;
        DynamicObject* raw = new DynamicObject();
        for (auto& kv : d.raw) raw->setProperty (juce::Identifier (kv.first), kv.second);
        Array<var> bands;
        for (auto& b : d.hf) bands.add (Obj().set ("band", b.band).set ("day", b.day).set ("night", b.night).done());
        Array<var> ph;
        for (auto& p : d.vhf) ph.add (Obj().set ("name", p.name).set ("location", p.location).set ("value", p.value).done());
        Array<var> series;
        for (const auto& s : { r.solar().kpHistory(), r.solar().windSpeedHistory(), r.solar().windDensityHistory(), r.solar().btHistory(), r.solar().bzHistory() })
        {
            Array<var> v; for (size_t i = s.value.size() > 96 ? s.value.size() - 96 : 0; i < s.value.size(); ++i) v.add (s.value[i]);
            series.add (Obj().set ("name", s.name).set ("unit", s.unit).set ("v", var (v)).done());
        }
        o.set ("updated", d.updated).set ("source", d.source).set ("sfi", d.solarFlux).set ("ssn", d.sunspots).set ("a", d.aIndex).set ("k", d.kIndex).set ("xray", d.xray)
         .set ("wind", nanOrNum (d.solarWind)).set ("bz", nanOrNum (d.bz)).set ("geomag", d.geomagField).set ("noise", d.signalNoise).set ("muf", d.muf).set ("aurora", d.aurora).set ("raw", var (raw)).set ("bands", var (bands)).set ("phen", var (ph)).set ("series", var (series))
         .set ("error", r.solar().error()).set ("attribution", R::SolarData::kAttribution);
        out = o.done();
    }
    // ---------------------------------------------------------------------------------------------- match mode
    else if (op == "matchview")
    {
        auto& r = radioObj();
        R::match::TunerView v;
        r.getMatchView (v);
        Array<var> voices;
        for (int i = 0; i < v.voiceCount && i < 4; ++i)
        {
            const auto& vv = v.voices[(size_t) i];
            voices.add (Obj().set ("on", vv.active).set ("kHz", vv.chosen.dialKHz).set ("score", vv.chosen.score).set ("gain", vv.gain).set ("status", str (vv.status)).done());
        }
        auto arrOf = [] (const std::vector<float>& x) { Array<var> o; for (float f : x) o.add (f); return var (o); };
        out = Obj().set ("voices", var (voices)).set ("input", arrOf (v.input)).set ("target", arrOf (v.target)).set ("radio", arrOf (v.radio))
                   .set ("fit", v.fitError).set ("coverage", v.atlasCoverage).set ("active", v.targetActive).set ("lo", v.curveLoKHz).set ("hi", v.curveHiKHz)
                   .set ("curve", arrOf (v.curve)).done();
    }
    // ---------------------------------------------------------------------------------------------- weather
    else if (op == "wxstate")
    {
        auto& s = wxsObj();
        Obj o;
        o.set ("place", locVar (loc)).set ("fromIp", fromIp);
        if (auto snap = s.snapshot())
        {
            const auto& d = snap->derived;
            o.set ("for", str (snap->location.displayName()));
            o.set ("now", Obj().set ("source", str (d.nowSource)).set ("t", nanOrNum (d.tempC)).set ("feels", nanOrNum (d.feelsLikeC)).set ("dew", nanOrNum (d.dewC)).set ("rh", nanOrNum (d.rh))
                                .set ("wind", nanOrNum (d.windMs)).set ("gust", nanOrNum (d.gustMs)).set ("dir", nanOrNum (d.windDir)).set ("compass", str (d.compass))
                                .set ("pressure", nanOrNum (d.pressureHpa)).set ("text", str (d.weatherText)).set ("uv", nanOrNum (d.uv)).set ("aqi", nanOrNum (d.aqi))
                                .set ("beaufort", d.beaufort).set ("beaufortName", str (d.beaufortName)).set ("stability", str (d.stability)).done());
            Array<var> fc;
            for (const auto& pd : snap->nws.forecast.periods) fc.add (Obj().set ("name", str (pd.name)).set ("short", str (pd.shortForecast)).set ("t", nanOrNum (pd.tempC)).set ("pop", nanOrNum (pd.pop)).set ("wind", str (pd.windSpeed + " " + pd.windDirection)).done());
            if (fc.isEmpty() && snap->om.valid)
            {
                // outside the US: Open-Meteo's daily forecast
                const auto& dd = snap->om.daily;
                auto col = [&] (const char* k) -> const std::vector<double>* { auto it = dd.find (k); return it == dd.end() ? nullptr : &it->second; };
                const auto* hi = col ("temperature_2m_max"); const auto* lo = col ("temperature_2m_min"); const auto* pr = col ("precipitation_probability_max"); const auto* code = col ("weather_code");
                for (size_t i = 0; i < snap->om.dailyTime.size() && i < 10; ++i)
                {
                    const time_t t = (time_t) snap->om.dailyTime[i]; struct tm tmv; gmtime_r (&t, &tmv); char day[32]; std::strftime (day, sizeof day, "%a %d", &tmv);
                    std::string txt = code && i < code->size() && std::isfinite ((*code)[i]) ? W::meteo::wmoWeatherCode ((int) (*code)[i]) : "";
                    fc.add (Obj().set ("name", day).set ("short", str (txt)).set ("t", hi && i < hi->size() ? nanOrNum ((*hi)[i]) : var()).set ("lo", lo && i < lo->size() ? nanOrNum ((*lo)[i]) : var())
                                .set ("pop", pr && i < pr->size() ? nanOrNum ((*pr)[i]) : var()).done());
                }
            }
            o.set ("forecast", var (fc));
            Array<var> al;
            for (const auto& x : snap->nws.alerts) al.add (Obj().set ("event", str (x.event)).set ("severity", str (x.severity)).set ("headline", str (x.headline)).set ("area", str (x.areaDesc)).set ("desc", str (x.description.substr (0, 600))).done());
            o.set ("alerts", var (al));
            Array<var> stt;
            for (const auto& ss : snap->status) stt.add (Obj().set ("name", str (ss.name)).set ("state", str (ss.state)).set ("error", str (ss.error)).done());
            o.set ("sources", var (stt));
            Array<var> attr; for (auto& t : snap->attributions) attr.add (str (t)); o.set ("attributions", var (attr));
        }
        out = o.done();
    }
    else if (op == "wxsources")
    {
        Array<var> arr;
        const auto& src = W::modSources();
        for (int i = 0; i < W::kNumModSources; ++i)
            arr.add (Obj().set ("i", i).set ("key", src[(size_t) i].key).set ("name", src[(size_t) i].name).set ("unit", src[(size_t) i].unit).set ("group", src[(size_t) i].group)
                         .set ("about", src[(size_t) i].about).set ("v", wxValue[i].load()).done());
        Array<var> slots;
        for (int k = 0; k < kSlots; ++k) slots.add (Obj().set ("src", wxSrc[k].load()).set ("tgt", wxTgt[k].load()).done());
        out = Obj().set ("sources", var (arr)).set ("slots", var (slots)).done();
    }
    else if (op == "wxslot")
    {
        const int k = juce::jlimit (0, kSlots - 1, (int) num (a, "slot"));
        if (a.hasProperty ("src")) wxSrc[k].store ((int) num (a, "src"));
        if (a.hasProperty ("tgt")) wxTgt[k].store ((int) num (a, "tgt"));
        saveSlots();
    }
    else if (op == "geocode")
    {
        // in the background (https via Java); poll "georesults"
        const std::string q = text (a, "q");
        geoStatus = "searching…"; geoResults.clear();
        if (geoThread.joinable()) geoThread.detach();
        geoThread = std::thread ([this, q] {
            tf::threadBackground();
            std::string err;
            auto res = W::geocode (q, &err);
            std::lock_guard<std::mutex> l (m);
            geoResults = res; geoStatus = res.empty() ? (err.empty() ? "nothing found" : err) : std::to_string (res.size()) + " places";
        });
    }
    else if (op == "georesults")
    {
        Array<var> arr; for (auto& l : geoResults) arr.add (locVar (l));
        out = Obj().set ("status", str (geoStatus)).set ("list", var (arr)).done();
    }
    else if (op == "place")
    {
        const int i = (int) num (a, "i", -1);
        if (i >= 0 && i < (int) geoResults.size()) setPlace (geoResults[(size_t) i], true);
    }
    else if (op == "placeip") { folder().getChildFile ("place.json").deleteFile(); locTried = false; }
    // ---------------------------------------------------------------------------------------------- NOAA Weather Radio
    else if (op == "nwr")
    {
        auto& w = wxrObj();
        Array<var> arr;
        const auto list = loc.valid() ? w.nearest (loc.lat, loc.lon, 40) : w.stations();
        for (size_t i = 0; i < list.size(); ++i)
        {
            const auto& s = list[i];
            arr.add (Obj().set ("label", str (s.label())).set ("url", str (s.url)).set ("call", str (s.callSign)).set ("city", str (s.city)).set ("state", str (s.stateCode))
                         .set ("mhz", nanOrNum (s.frequencyMHz)).set ("km", nanOrNum (W::distanceKm (loc.lat, loc.lon, s.lat, s.lon))).done());
        }
        const auto st = w.status();
        Array<var> log;
        for (auto& e : w.alertLog()) log.add (Obj().set ("text", str (e.text)).set ("station", str (e.station)).done());
        out = Obj().set ("status", str (w.stationsStatus())).set ("list", var (arr)).set ("state", W::radioStateName (st.state)).set ("reason", str (st.reason))
                   .set ("station", str (st.stationLabel)).set ("title", str (st.streamTitle)).set ("buffer", st.bufferSeconds).set ("rms", st.rmsDb)
                   .set ("alarm", st.alarmActive).set ("same", var (log)).set ("listening", nwrUserOn.load()).set ("url", str (nwrUrl)).done();
    }
    else if (op == "nwrconnect") { nwrUrl = text (a, "url"); nwrLabel = text (a, "label"); nwrUserOn.store (true); auto& w = wxrObj(); w.connectUrl (nwrUrl, nwrLabel); saveSlots(); }
    else if (op == "nwrstop") { nwrUserOn.store (false); if (wxr) wxr->disconnect(); }

    return out.isVoid() ? std::string ("{}") : juce::JSON::toString (out, true).toStdString();
}

int NeuroRadio::waterfall (int64_t from, uint8_t* out, int maxRows, double* view)
{
    std::lock_guard<std::mutex> lk (m);
    if (! radio) return 0;
    const int64_t written = radio->waterfallRowsWritten();
    int64_t first = std::max (from, written - (int64_t) maxRows);
    first = std::max<int64_t> (first, written - ns::radio::Radio::waterfallRowCapacity() + 1);
    int n = 0;
    ns::radio::WaterfallRow row;
    for (int64_t i = std::max<int64_t> (0, first); i < written && n < maxRows; ++i)
    {
        if (! radio->waterfallRow (i, row)) continue;
        std::memcpy (out + (size_t) n * ns::radio::WaterfallRow::kBins, row.bins.data(), ns::radio::WaterfallRow::kBins);
        if (view) { view[0] = row.startKHz; view[1] = row.spanKHz; }
        ++n;
    }
    if (view) view[2] = (double) written;
    return n;
}
}
