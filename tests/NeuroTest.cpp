// NeuroTest: instantiate the processor like a host would, play into it, check the output, and screenshot every page.
//   NeuroTest [--shots dir]
#include "../Source/Editor.h"
#include "TestDir.h"
#include <iostream>
int main (int argc, char** argv)
{
    setEnv ("NEUROSONDE_BRAIN_DIR", testDir ("neurosonde_test_brain"));   // never train the user's real brain
    juce::ScopedJuceInitialiser_GUI gui;
    juce::File shots, radioLive;
    for (int i = 1; i < argc; ++i) if (juce::String (argv[i]) == "--shots" && i + 1 < argc) shots = juce::File::getCurrentWorkingDirectory().getChildFile (argv[++i]);
    for (int i = 1; i < argc; ++i) if (juce::String (argv[i]) == "--radio-live" && i + 1 < argc) radioLive = juce::File::getCurrentWorkingDirectory().getChildFile (argv[++i]);
    juce::File radioSoak;
    for (int i = 1; i < argc; ++i) if (juce::String (argv[i]) == "--radio-soak" && i + 1 < argc) radioSoak = juce::File::getCurrentWorkingDirectory().getChildFile (argv[++i]);
    if (radioSoak != juce::File())
    {
        // a long live run, paced in real time like a host: listening, station changes, a retune storm, match mode with four
        // receivers, the weather radio; counting what a listener would hear go wrong (gaps, clicks, underruns, drops)
        radioSoak.createDirectory();
        int fails3 = 0;
        auto check3 = [&] (bool ok, const juce::String& what) { std::cout << (ok ? "  ok   " : "  FAIL ") << what << "\n" << std::flush; if (! ok) ++fails3; };
        ns::Processor P; P.setPlayConfigDetails (2, 2, 48000, 512); P.prepareToPlay (48000, 512);
        juce::AudioBuffer<float> b (2, 512); juce::MidiBuffer m; double ph = 0;
        double next = juce::Time::getMillisecondCounterHiRes(); int64_t blk = 0;
        struct Stat { int64_t blocks = 0, live = 0, gaps = 0, clicks = 0; double connectedS = 0; std::vector<float> tail; };
        auto measure = [&] (Stat& st, const float* r)
        {
            // gaps: 32+ samples of exact silence inside audio; clicks: second-difference spikes 12x their neighbourhood
            st.tail.insert (st.tail.end(), r, r + 512);
            if (st.tail.size() > 512 * 6) st.tail.erase (st.tail.begin(), st.tail.begin() + 512);
        };
        auto analyse = [] (const std::vector<float>& x, int64_t& gaps, int64_t& clicks)
        {
            size_t run0 = 0; bool heard = false;
            for (size_t i = 0; i < x.size(); ++i) { if (x[i] == 0.0f) { if (heard && ++run0 == 32) ++gaps; } else { run0 = 0; heard = true; } }
            const size_t N = x.size(); if (N < 3000) return; std::vector<float> d (N, 0.0f); for (size_t i = 2; i < N; ++i) d[i] = std::abs (x[i] - 2 * x[i - 1] + x[i - 2]);
            const int W = 480; double acc = 0; for (size_t i = 0; i < (size_t) (2 * W); ++i) acc += d[i] * d[i];
            int64_t last = -100000;
            for (size_t i = W; i + W < N; ++i) { const double local = std::sqrt (acc / (2 * W)) + 1e-5; if (d[i] > 12 * local && d[i] > 0.02f && (int64_t) i - last > 480) { ++clicks; last = (int64_t) i; } acc += d[i + W] * d[i + W] - d[i - W] * d[i - W]; if (acc < 0) acc = 0; }
        };
        std::vector<float> rec;
        auto run = [&] (double seconds, const std::function<void (int64_t)>& each = {})
        {
            const int nb = (int) (seconds * 48000 / 512);
            for (int k = 0; k < nb; ++k)
            {
                for (int i = 0; i < 512; ++i) { ph += 2 * M_PI * 220.0 * (1 + ((blk / 60) % 4) * 0.25) / 48000; const float x = 0.2f * (float) std::sin (ph); b.setSample (0, i, x); b.setSample (1, i, x); }
                P.processBlock (b, m); ++blk;
                if (each) each (k);
                next += 512.0 / 48.0;
                const double wait = next - juce::Time::getMillisecondCounterHiRes();
                if (wait > 1) juce::MessageManager::getInstance()->runDispatchLoopUntil ((int) wait);
                else if (wait < -200) next = juce::Time::getMillisecondCounterHiRes();   // (never let a slow moment snowball)
            }
        };
        auto record = [&] (double seconds, const std::function<void (int64_t)>& each = {}) -> std::vector<float>
        {
            std::vector<float> r;
            run (seconds, [&] (int64_t k) { const float* x = P.radioLastBlock(); r.insert (r.end(), x, x + 512); if (each) each (k); });
            return r;
        };
        auto& rx = P.radioRx();
        P.radioUserOn.store (true); rx.refreshStationList();
        P.apvts.getParameter ("rdin")->setValueNotifyingHost (P.apvts.getParameter ("rdin")->convertTo0to1 (1.0f));
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        for (int k = 0; k < 90 && rx.linkState() != ns::radio::LinkState::Connected; ++k) run (1.0);
        std::cout << "connected to " << rx.stationInfo().name << " after " << juce::String ((juce::Time::getMillisecondCounterHiRes() - t0) / 1000, 1) << " s\n";
        run (5.0);
        // 1. listening, 60 s
        {
            const auto u0 = rx.underruns(); int disconnects = 0; auto prev = rx.linkState();
            const auto r = record (60.0, [&] (int64_t) { const auto s2 = rx.linkState(); if (s2 != prev && prev == ns::radio::LinkState::Connected) ++disconnects; prev = s2; });
            int64_t gaps = 0, clicks = 0; analyse (r, gaps, clicks);
            int64_t silentBlocks = 0; for (size_t i = 0; i + 512 <= r.size(); i += 512) { bool z = true; for (size_t j = i; j < i + 512 && z; ++j) z = r[j] == 0.0f; silentBlocks += z; }
            check3 (disconnects == 0 && gaps == 0 && rx.underruns() - u0 <= 1 && silentBlocks < 10,
                    "listening 60 s on " + rx.stationInfo().name + ": " + juce::String (disconnects) + " disconnects, " + juce::String ((juce::int64) gaps) + " gaps, "
                    + juce::String ((juce::int64) (rx.underruns() - u0)) + " underruns, " + juce::String ((juce::int64) silentBlocks) + " silent blocks, " + juce::String ((juce::int64) clicks) + " clicks (the band's own included)");
            rec = r;
        }
        // 2. station changes: the next three receivers (sorted by distance); time until audio flows again
        {
            auto st = rx.stations(); juce::String times; int ok = 0, tried = 0;
            for (int i = 1; st && i < (int) st->size() && tried < 3; ++i)
            {
                ++tried; const auto before = rx.stationInfo().name; rx.connectToStation (i);
                const auto ts = juce::Time::getMillisecondCounterHiRes(); double heardAfter = -1; bool left = false;
                run (25.0, [&] (int64_t)
                {
                    if (rx.linkState() != ns::radio::LinkState::Connected || rx.stationInfo().name != before) left = true;   // (the old connection is gone)
                    if (heardAfter < 0 && left && rx.linkState() == ns::radio::LinkState::Connected && P.radioAudioSamples() > 0) heardAfter = (juce::Time::getMillisecondCounterHiRes() - ts) / 1000;
                });
                times << (times.isEmpty() ? "" : ", ") << (heardAfter < 0 ? juce::String ("none") : juce::String (heardAfter, 1) + " s");
                if (heardAfter >= 0) ++ok;
            }
            // (a public receiver may be full or down: the plug-in moves on; at least two of three should play)
            check3 (ok >= 2, "station changes: audio again after " + times + " (" + juce::String (ok) + " of " + juce::String (tried) + ")");
        }
        // 3. a retune storm: a new frequency every half second for 20 s (across the 41 m and 31 m bands)
        {
            int64_t gaps = 0, clicks = 0; int retunes = 0; const auto u0 = rx.underruns();
            for (int k = 0; k < 90 && rx.linkState() != ns::radio::LinkState::Connected; ++k) run (1.0);
            const auto r = record (20.0, [&] (int64_t k) { if (k % 47 == 0) { rx.setFrequency ((retunes % 2 ? 9400.0 : 7200.0) + (retunes * 37) % 300); ++retunes; } });
            analyse (r, gaps, clicks);
            check3 (rx.linkState() == ns::radio::LinkState::Connected && gaps <= 2 && rx.underruns() - u0 <= 2,
                    "retune storm: " + juce::String (retunes) + " retunes in 20 s: still connected, " + juce::String ((juce::int64) gaps) + " gaps, " + juce::String ((juce::int64) (rx.underruns() - u0)) + " underruns, " + juce::String ((juce::int64) clicks) + " clicks");
        }
        // 4. match mode, four receivers, 60 s
        {
            P.apvts.getParameter ("l1mode")->setValueNotifyingHost (P.apvts.getParameter ("l1mode")->convertTo0to1 ((float) ns::Mode::Shortwave));
            P.apvts.getParameter ("l1on")->setValueNotifyingHost (1.0f);
            P.apvts.getParameter ("swvoices")->setValueNotifyingHost (P.apvts.getParameter ("swvoices")->convertTo0to1 (3.0f));
            for (int i = 0; i < (int) ns::radio::bandPresets().size(); ++i) if (juce::String (ns::radio::bandPresets()[(size_t) i].name) == "49 m") rx.setMatchRangeToBand (i);
            run (30.0);
            const auto e0 = rx.voiceEvents();
            int afterRetune = 0, lastServerBlock = -100000, lastU = e0.underruns, lastS = e0.server;
            const auto r = record (60.0, [&] (int64_t k)
            {
                const auto e = rx.voiceEvents();
                if (e.server != lastS) { lastS = e.server; lastServerBlock = (int) k; }
                if (e.underruns != lastU) { if (k - lastServerBlock < 190) afterRetune += e.underruns - lastU; lastU = e.underruns; }
            });
            const auto e1 = rx.voiceEvents();
            std::cout << "         (match: " << afterRetune << " of " << (e1.underruns - e0.underruns) << " underruns within 2 s of a server retune)\n";
            int64_t gaps = 0, clicks = 0; analyse (r, gaps, clicks);
            check3 (rx.isMatchMode() && gaps <= 2 && clicks <= 3 && e1.underruns - e0.underruns <= 4,
                    "match mode, 4 receivers, 60 s: " + juce::String ((juce::int64) gaps) + " gaps, " + juce::String ((juce::int64) clicks) + " clicks, underruns " + juce::String (e1.underruns - e0.underruns)
                    + ", skips " + juce::String (e1.trims - e0.trims) + ", retunes " + juce::String (e1.local - e0.local) + " local / " + juce::String (e1.server - e0.server) + " server");
            rx.setMatchMode (false); P.apvts.getParameter ("l1mode")->setValueNotifyingHost (0.0f);
        }
        P.radioUserOn.store (false);
        // 5. NOAA Weather Radio, 60 s
        {
            P.weatherPageOpen.store (true);
            P.apvts.getParameter ("rdin")->setValueNotifyingHost (P.apvts.getParameter ("rdin")->convertTo0to1 (2.0f));
            run (10.0);
            if (auto* wr = P.weatherRadio())
            {
                const auto near = wr->nearest (P.weatherLocation().lat, P.weatherLocation().lon, 5);
                for (auto& st2 : near) if (st2.kind == ns::weather::NwrStation::Kind::Stream) { P.nwrUrl = juce::String (st2.url); P.nwrUserOn.store (true); wr->connect (st2); break; }
                run (15.0);
                const auto s0 = wr->status();
                const auto r = record (60.0);
                const auto s1 = wr->status();
                int64_t gaps = 0, clicks = 0; analyse (r, gaps, clicks);
                int64_t silentBlocks = 0; for (size_t i = 0; i + 512 <= r.size(); i += 512) { bool z = true; for (size_t j = i; j < i + 512 && z; ++j) z = r[j] == 0.0f; silentBlocks += z; }
                check3 (s1.state == ns::weather::RadioState::Playing && s1.underruns - s0.underruns <= 1 && s1.reconnects == s0.reconnects && silentBlocks < 10,
                        "weather radio 60 s (" + juce::String (s1.stationLabel.empty() ? P.nwrUrl.toStdString() : s1.stationLabel) + "): playing, underruns " + juce::String ((juce::int64) (s1.underruns - s0.underruns)) + ", reconnects "
                        + juce::String ((juce::int64) (s1.reconnects - s0.reconnects)) + ", " + juce::String ((juce::int64) gaps) + " gaps, " + juce::String ((juce::int64) silentBlocks) + " silent blocks, buffer "
                        + juce::String (s1.bufferSeconds, 2) + " s");
            }
            else check3 (false, "weather radio: not created");
        }
        juce::WavAudioFormat wav; auto os = radioSoak.getChildFile ("listening.wav").createOutputStream();
        if (os) { os->setPosition (0); if (auto w = std::unique_ptr<juce::AudioFormatWriter> (wav.createWriterFor (os.get(), 48000, 1, 24, {}, 0))) { os.release(); const float* ch[1] = { rec.data() }; w->writeFromFloatArrays (ch, 1, (int) rec.size()); } }
        std::cout << (fails3 ? juce::String (fails3) + " FAILED" : juce::String ("all passed")) << "\n";
        return fails3 ? 1 : 0;
    }
    juce::File matchClicks;
    for (int i = 1; i < argc; ++i) if (juce::String (argv[i]) == "--match-clicks" && i + 1 < argc) matchClicks = juce::File::getCurrentWorkingDirectory().getChildFile (argv[++i]);
    if (matchClicks != juce::File())
    {
        // match mode, live, paced in real time: record what the radio plays, find the clicks, and what happened when they did
        matchClicks.createDirectory();
        ns::Processor P; P.setPlayConfigDetails (2, 2, 48000, 512); P.prepareToPlay (48000, 512);
        juce::AudioBuffer<float> b (2, 512); juce::MidiBuffer m; double ph = 0;
        std::vector<float> rec, out; struct Ev { int64_t block; int u, t, l, s; }; std::vector<Ev> evs;
        double next = juce::Time::getMillisecondCounterHiRes(); int64_t blk = 0;
        auto run = [&] (double seconds, bool record)
        {
            const int nb = (int) (seconds * 48000 / 512);
            for (int k = 0; k < nb; ++k)
            {
                for (int i = 0; i < 512; ++i) { ph += 2 * M_PI * 220.0 * (1 + ((blk / 60) % 4) * 0.25) / 48000; const float x = 0.2f * (float) std::sin (ph) + 0.05f * (float) std::sin (2.7 * ph); b.setSample (0, i, x); b.setSample (1, i, x); }
                P.processBlock (b, m); ++blk;
                if (record)
                {
                    const float* r = P.radioLastBlock(); rec.insert (rec.end(), r, r + 512);
                    out.insert (out.end(), b.getReadPointer (0), b.getReadPointer (0) + 512);
                    const auto e = P.radioRx().voiceEvents(); evs.push_back ({ (int64_t) (rec.size() / 512 - 1), e.underruns, e.trims, e.local, e.server });
                }
                next += 512.0 / 48.0;
                const double wait = next - juce::Time::getMillisecondCounterHiRes();
                if (wait > 1) juce::MessageManager::getInstance()->runDispatchLoopUntil ((int) wait);
            }
        };
        P.radioUserOn.store (true); P.radioRx().refreshStationList();
        auto& rx = P.radioRx();
        for (int k = 0; k < 60 && rx.linkState() != ns::radio::LinkState::Connected; ++k) run (1.0, false);
        const int voices = std::getenv ("NS_VOICES") ? std::atoi (std::getenv ("NS_VOICES")) : 4;
        P.apvts.getParameter ("l1mode")->setValueNotifyingHost (P.apvts.getParameter ("l1mode")->convertTo0to1 ((float) ns::Mode::Shortwave));
        P.apvts.getParameter ("l1on")->setValueNotifyingHost (1.0f);
        P.apvts.getParameter ("swvoices")->setValueNotifyingHost (P.apvts.getParameter ("swvoices")->convertTo0to1 ((float) (voices - 1)));
        for (int i = 0; i < (int) ns::radio::bandPresets().size(); ++i) if (juce::String (ns::radio::bandPresets()[(size_t) i].name) == "49 m") rx.setMatchRangeToBand (i);
        run (35.0, false);
        std::cout << "connected to " << rx.stationInfo().name << ", match " << (rx.isMatchMode() ? "on" : "off") << ", " << voices << " voices; recording 30 s\n";
        run (30.0, true);
        auto analyse = [&] (const std::vector<float>& rec, const char* what)
        {
        std::cout << "  -- " << what << "\n";
        // clicks: the second difference against its local level (a step or a corner the signal around it does not have)
        const size_t N = rec.size(); std::vector<float> d (N, 0.0f);
        for (size_t i = 2; i < N; ++i) d[i] = std::abs (rec[i] - 2 * rec[i - 1] + rec[i - 2]);
        std::vector<int64_t> clicks; const int W = 480;
        double acc = 0; for (size_t i = 0; i < N && i < (size_t) (2 * W); ++i) acc += d[i] * d[i];
        for (size_t i = W; i + W < N; ++i)
        {
            const double local = std::sqrt (acc / (2 * W)) + 1e-5;
            if (d[i] > 10 * local && d[i] > 0.01f && (clicks.empty() || (int64_t) i - clicks.back() > 480)) clicks.push_back ((int64_t) i);
            acc += d[i + W] * d[i + W] - d[i - W] * d[i - W]; if (acc < 0) acc = 0;
        }
        // gaps: 64+ samples of exact silence
        int gaps = 0; for (size_t i = 0, run0 = 0; i < N; ++i) { if (rec[i] == 0.0f) { if (++run0 == 64) ++gaps; } else run0 = 0; }
        // what changed in the block of each click (or the one before)
        int byU = 0, byT = 0, byL = 0, byS = 0, none = 0;
        for (auto c : clicks)
        {
            const int64_t bl = c / 512; bool any = false;
            for (int64_t q = std::max<int64_t> (1, bl - 1); q <= bl && q < (int64_t) evs.size(); ++q)
            {
                const auto& e = evs[(size_t) q]; const auto& p = evs[(size_t) q - 1];
                if (e.u != p.u) { ++byU; any = true; } if (e.t != p.t) { ++byT; any = true; }
                if (e.l != p.l) { ++byL; any = true; } if (e.s != p.s) { ++byS; any = true; }
            }
            if (! any) ++none;
        }
        const auto& e0 = evs.front(); const auto& e1 = evs.back();
        std::cout << "  " << clicks.size() << " clicks in 30 s, " << gaps << " gaps of silence\n"
                  << "  events in 30 s: underruns " << (e1.u - e0.u) << ", buffer skips " << (e1.t - e0.t) << ", local retunes " << (e1.l - e0.l) << ", server retunes " << (e1.s - e0.s) << "\n"
                  << "  clicks with an event in their block: underrun " << byU << ", skip " << byT << ", local retune " << byL << ", server retune " << byS << ", none " << none << "\n";
        juce::WavAudioFormat wav; auto os = matchClicks.getChildFile (juce::String (what).replace (" ", "-") + ".wav").createOutputStream();
        if (os) { os->setPosition (0); if (auto w = std::unique_ptr<juce::AudioFormatWriter> (wav.createWriterFor (os.get(), 48000, 1, 24, {}, 0))) { os.release(); const float* ch[1] = { rec.data() }; w->writeFromFloatArrays (ch, 1, (int) N); } }
        return clicks;
        };
        analyse (rec, "the radio");
        const auto oc = analyse (out, "the shortwave engine output");
        std::cout << "  output clicks, sample in the block:"; for (size_t k = 0; k < oc.size() && k < 30; ++k) std::cout << " " << (oc[k] % 512); std::cout << "\n";
        return 0;
    }
    if (radioLive != juce::File())
    {
        // a live run on the KiwiSDR network (not part of the regular tests): one receiver, briefly, then the match mode
        int fails2 = 0;
        auto check2 = [&] (bool ok, const juce::String& what) { std::cout << (ok ? "  ok   " : "  FAIL ") << what << "\n"; if (! ok) ++fails2; };
        radioLive.createDirectory();
        ns::Processor P; P.setPlayConfigDetails (2, 2, 48000, 512); P.prepareToPlay (48000, 512);
        juce::AudioBuffer<float> b (2, 512); juce::MidiBuffer m; double ph = 0; int64_t got = 0;
        auto run = [&] (double seconds, bool music)
        {
            const auto end = juce::Time::getMillisecondCounterHiRes() + seconds * 1000;
            while (juce::Time::getMillisecondCounterHiRes() < end)
            {
                for (int i = 0; i < 512; ++i) { ph += 2 * M_PI * (music ? 220.0 * (1 + ((int) (ph / 300) % 3) * 0.25) : 0.0) / 48000; const float x = music ? 0.2f * (float) std::sin (ph) : 0.0f; b.setSample (0, i, x); b.setSample (1, i, x); }
                P.processBlock (b, m); got += P.radioAudioSamples();
                juce::MessageManager::getInstance()->runDispatchLoopUntil (10);
            }
        };
        P.radioUserOn.store (true);
        P.radioRx().refreshStationList();
        auto& rx = P.radioRx();
        // until a receiver answers (a public one may be down: the plug-in moves on after 15 s), then 12 s of listening
        for (int k = 0; k < 90 && rx.linkState() != ns::radio::LinkState::Connected; ++k) run (1.0, false);
        got = 0; const auto rows0 = rx.waterfallRowsWritten();
        run (12.0, false);
        auto st = rx.stations();
        check2 (st && st->size() > 100, "live: the public receiver list has " + juce::String (st ? (int) st->size() : 0) + " receivers");
        check2 (rx.linkState() == ns::radio::LinkState::Connected, "live: connected to " + rx.stationInfo().name + " (" + rx.statusText() + ")");
        check2 (got > 48000 * 6, "live: radio audio reached the plug-in (" + juce::String (got / 48000.0, 1) + " s)");
        // (some receivers have fewer waterfall channels than audio ones: then it says so, and audio carries on)
        check2 (rx.waterfallRowsWritten() - rows0 > 20 || juce::String (rx.waterfallStatus()) != "waterfall on",
                "live: waterfall rows " + juce::String ((juce::int64) (rx.waterfallRowsWritten() - rows0)) + " in 12 s (" + juce::String (rx.waterfallStatus()) + ")");
        // the radio as the input: the network hears it (its input level), learns from it, and the layers sound from it,
        // with the plug-in's own input silent
        auto asInput = [&] (int src, double seconds)
        {
            P.apvts.getParameter ("rdin")->setValueNotifyingHost (P.apvts.getParameter ("rdin")->convertTo0to1 ((float) src));
            P.apvts.getParameter ("mix")->setValueNotifyingHost (1.0f); P.apvts.getParameter ("rddry")->setValueNotifyingHost (0.0f);
            run (1.0, false);   // (settle)
            float inMax = -120; double outE = 0; int blocks = 0;
            const auto f0 = P.brain().stats.framesSeen.load();
            const auto end = juce::Time::getMillisecondCounterHiRes() + seconds * 1000;
            while (juce::Time::getMillisecondCounterHiRes() < end)
            {
                b.clear(); P.processBlock (b, m);
                inMax = std::max (inMax, P.instance().telemetry().inLoud);
                for (int i = 0; i < 512; ++i) outE += b.getSample (0, i) * b.getSample (0, i); ++blocks;
                juce::MessageManager::getInstance()->runDispatchLoopUntil (10);
            }
            struct R { float inDb; long long learned; double outDb; };
            return R { inMax, (long long) (P.brain().stats.framesSeen.load() - f0), 10 * std::log10 (outE / std::max (1, blocks * 512) + 1e-20) };
        };
        {
            const auto off = asInput (0, 4.0), sw = asInput (1, 8.0);
            check2 (off.inDb < -90, "live: with the input silent and the radio not chosen, the network hears nothing (" + juce::String (off.inDb, 1) + " db)");
            check2 (sw.inDb > -60 && sw.learned > 20 && sw.outDb > -60 && sw.outDb > off.outDb + 10,
                    "live: shortwave as the input: the network hears it (" + juce::String (sw.inDb, 1) + " db), learns from it (" + juce::String (sw.learned)
                    + " frames in 8 s), the layers sound from it (" + juce::String (sw.outDb, 1) + " dbfs rms, against " + juce::String (off.outDb, 1) + " without)");
            // grains alone, from the radio: the memory fills from what the radio plays, and the grains play it back
            {
                auto* mode = dynamic_cast<juce::AudioParameterChoice*> (P.apvts.getParameter ("l1mode"));
                for (auto* id : { "l2on", "l3on", "l4on" }) P.apvts.getParameter (id)->setValueNotifyingHost (0.0f);
                P.apvts.getParameter ("l1on")->setValueNotifyingHost (1.0f);
                mode->setValueNotifyingHost (mode->convertTo0to1 ((float) mode->choices.indexOf ("grains")));
                const auto gr = asInput (1, 8.0);
                check2 (gr.outDb > -50 && P.instance().telemetry().corpusUnits > 5,
                        "live: grains alone, from the shortwave: " + juce::String (gr.outDb, 1) + " dbfs rms, " + juce::String (P.instance().telemetry().corpusUnits) + " moments in memory");
                mode->setValueNotifyingHost (0.0f); for (auto* id : { "l2on" }) P.apvts.getParameter (id)->setValueNotifyingHost (1.0f);
            }
            P.apvts.getParameter ("rdin")->setValueNotifyingHost (0.0f);
        }
        // the shortwave heard dry: the receiver's audio straight to the output (mix 0: nothing of the synthesis)
        {
            P.apvts.getParameter ("rddry")->setValueNotifyingHost (1.0f); P.apvts.getParameter ("mix")->setValueNotifyingHost (0.0f);
            double outE = 0; int blocks = 0; const auto end = juce::Time::getMillisecondCounterHiRes() + 4000;
            while (juce::Time::getMillisecondCounterHiRes() < end)
            { b.clear(); P.processBlock (b, m); for (int i = 0; i < 512; ++i) outE += b.getSample (0, i) * b.getSample (0, i); ++blocks; juce::MessageManager::getInstance()->runDispatchLoopUntil (10); }
            const double outDb = 10 * std::log10 (outE / std::max (1, blocks * 512) + 1e-20);
            check2 (outDb > -60, "live: the shortwave heard dry at the output (" + juce::String (outDb, 1) + " dbfs rms, the synthesis off)");
            P.apvts.getParameter ("rddry")->setValueNotifyingHost (0.0f); P.apvts.getParameter ("mix")->setValueNotifyingHost (1.0f);
        }
        rx.setSolarEnabled (true); rx.solar().refresh (true, true); run (6.0, false);
        check2 (rx.solar().data().valid, "live: solar data (sfi " + juce::String (rx.solar().data().solarFlux) + ", k " + juce::String (rx.solar().data().kIndex) + ")");
        ns::Editor::snapshot (P, 9, radioLive.getChildFile ("radio-receiver.png"), 0);
        ns::Editor::snapshot (P, 9, radioLive.getChildFile ("radio-stations.png"), 2);
        ns::Editor::snapshot (P, 9, radioLive.getChildFile ("radio-space-weather.png"), 3);
        // match mode: layer 1 on the shortwave engine, two voices, the 49 m band
        P.apvts.getParameter ("l1mode")->setValueNotifyingHost (P.apvts.getParameter ("l1mode")->convertTo0to1 ((float) ns::Mode::Shortwave));
        P.apvts.getParameter ("l1on")->setValueNotifyingHost (1.0f);
        P.apvts.getParameter ("swvoices")->setValueNotifyingHost (P.apvts.getParameter ("swvoices")->convertTo0to1 (1.0f));
        for (int i = 0; i < (int) ns::radio::bandPresets().size(); ++i) if (juce::String (ns::radio::bandPresets()[(size_t) i].name) == "49 m") rx.setMatchRangeToBand (i);
        run (25.0, true);
        ns::radio::match::TunerView tv; rx.getMatchView (tv);
        for (int k = 0; k < 90 && tv.atlasCoverage < 0.5f; ++k) { run (1.0, true); rx.getMatchView (tv); }   // (a receiver without a waterfall is left after 20 s)
        check2 (rx.isMatchMode() && tv.voices[0].active && tv.voices[0].chosen.score > 0 && tv.atlasCoverage > 0.5f, "live: match mode found " + juce::String (tv.voices[0].chosen.dialKHz, 2) + " khz (score " + juce::String (tv.voices[0].chosen.score, 2)
                + "), atlas " + juce::String ((int) (tv.atlasCoverage * 100)) + "%, retunes " + juce::String (tv.localRetunes) + " local / " + juce::String (tv.serverRetunes) + " server");
        ns::Editor::snapshot (P, 9, radioLive.getChildFile ("radio-match.png"), 1);
        // the receiver view again, on the receiver match mode ended on (one whose waterfall runs), back on the dial
        rx.setMatchMode (false); P.apvts.getParameter ("l1mode")->setValueNotifyingHost (0.0f); rx.setWaterfallZoom (0);
        run (8.0, false);
        if (juce::String (rx.waterfallStatus()) == "waterfall on") ns::Editor::snapshot (P, 9, radioLive.getChildFile ("radio-receiver.png"), 0);
        P.radioUserOn.store (false);
        P.apvts.getParameter ("l1mode")->setValueNotifyingHost (0.0f);
        // live weather: the service, the sources into the map slots, the weather radio as the input
        P.weatherPageOpen.store (true);
        P.apvts.getParameter ("wxon")->setValueNotifyingHost (1.0f);
        P.setWeatherMap (0, (int) ns::weather::kPressure, "nebula");
        run (20.0, false);
        auto* ws = P.weatherService(); auto snap = ws ? ws->snapshot() : nullptr;
        check2 (snap && snap->om.valid, "live: open-meteo forecast (" + juce::String (snap ? (int) snap->om.hourly.size() : 0) + " hourly fields)");
        check2 (snap && (! snap->us || (snap->nws.point.valid && snap->nws.latest.valid)), "live: nws point " + juce::String (snap ? snap->nws.point.office : std::string()) + " and observation "
                + juce::String (snap ? snap->nws.latest.stationId : std::string()) + " (" + juce::String (snap ? snap->nws.latest.rawMessage : std::string()) + ")");
        check2 (ws && ws->mods().valid (ns::weather::kPressure) && P.wxValue[(size_t) ns::weather::kPressure].load() > 0, "live: pressure reaches map slot 1 (" + juce::String (P.wxValue[(size_t) ns::weather::kPressure].load(), 3) + ")");
        // the weather radio: the nearest relay, as the input
        P.apvts.getParameter ("rdin")->setValueNotifyingHost (P.apvts.getParameter ("rdin")->convertTo0to1 (2.0f));
        run (8.0, false);
        if (auto* wr = P.weatherRadio())
        {
            const auto near = wr->nearest (P.weatherLocation().lat, P.weatherLocation().lon, 5);
            for (auto& st2 : near) if (st2.kind == ns::weather::NwrStation::Kind::Stream) { P.nwrUrl = juce::String (st2.url); P.nwrUserOn.store (true); wr->connect (st2); break; }
            run (20.0, false);
            // the weather radio comes through: its audio into the plug-in, and (dry) out of it
            P.apvts.getParameter ("rddry")->setValueNotifyingHost (1.0f); P.apvts.getParameter ("mix")->setValueNotifyingHost (0.0f);
            float inPk = 0; double outE = 0; int blocks = 0;
            const auto end = juce::Time::getMillisecondCounterHiRes() + 8000;
            while (juce::Time::getMillisecondCounterHiRes() < end)
            {
                b.clear(); P.processBlock (b, m); inPk = std::max (inPk, P.radioPeakNow());
                for (int i = 0; i < 512; ++i) outE += b.getSample (0, i) * b.getSample (0, i); ++blocks;
                juce::MessageManager::getInstance()->runDispatchLoopUntil (10);
            }
            const double outDb = 10 * std::log10 (outE / std::max (1, blocks * 512) + 1e-20);
            check2 (inPk > 0.02f && outDb > -50, "live: the weather radio comes through (peak in " + juce::String (juce::Decibels::gainToDecibels (inPk), 1) + " dbfs, dry out " + juce::String (outDb, 1) + " dbfs rms)");
            P.apvts.getParameter ("rddry")->setValueNotifyingHost (0.0f); P.apvts.getParameter ("mix")->setValueNotifyingHost (1.0f);
            const auto rs = wr->status();
            check2 (rs.state == ns::weather::RadioState::Playing && rs.mp3Frames > 100, "live: noaa weather radio " + juce::String (rs.stationLabel) + " playing (" + juce::String (rs.mp3Bitrate) + " kbps, buffer " + juce::String (rs.bufferSeconds, 2) + " s)");
        }
        else check2 (false, "live: the weather radio started");
        ns::Editor::snapshot (P, 10, radioLive.getChildFile ("weather.png"));
        P.nwrUserOn.store (false); P.weatherPageOpen.store (false); P.apvts.getParameter ("rdin")->setValueNotifyingHost (0.0f);
        run (1.0, false);
        std::cout << (fails2 ? juce::String (fails2) + " FAILED" : juce::String ("all passed")) << "\n";
        return fails2 ? 1 : 0;
    }
    int fails = 0;
    auto check = [&] (bool ok, const juce::String& what) { std::cout << (ok ? "  ok   " : "  FAIL ") << what << "\n"; if (! ok) ++fails; };
    auto proc = std::make_unique<ns::Processor>();
    proc->setPlayConfigDetails (2, 2, 48000, 512);
    proc->prepareToPlay (48000, 512);
    proc->setNotes ("warm tungsten room, dust on the windows, golden light, a slow drift");
    juce::AudioBuffer<float> buf (2, 512); juce::MidiBuffer midi;
    double e = 0; bool finite = true; int64_t pos = 0;
    for (int b = 0; b < 48000 * 12 / 512; ++b)
    {
        for (int i = 0; i < 512; ++i)
        {
            const double t = (pos + i) / 48000.0; const double f = 196.0 * std::pow (2.0, ((int) (t * 1.5) % 4) * 3 / 12.0);
            const float x = (float) (0.25 * std::exp (-std::fmod (t, 0.66) * 2) * (std::sin (2 * M_PI * f * t) + 0.4 * std::sin (6 * M_PI * f * t)));
            buf.setSample (0, i, x); buf.setSample (1, i, x);
        }
        pos += 512;
        proc->processBlock (buf, midi);
        for (int i = 0; i < 512; ++i) { const float v = buf.getSample (0, i); if (! std::isfinite (v)) finite = false; e += v * v; }
        if (b % 20 == 0) juce::Thread::sleep (2);
    }
    const double rms = std::sqrt (e / (48000 * 12));
    check (finite && rms > 1e-4, "12 s through the processor: finite, rms " + juce::String (rms, 4));
    check (proc->brain().stats.vaeSteps > 50, "the shared brain learned: " + juce::String ((juce::int64) proc->brain().stats.vaeSteps.load()) + " steps");
    // state round trip
    juce::MemoryBlock mb; proc->getStateInformation (mb);
    auto p2 = std::make_unique<ns::Processor>(); p2->setStateInformation (mb.getData(), (int) mb.getSize());
    check (p2->notes == proc->notes, "session keeps the patch notes");
#if NS_SPATIAL
    // 7th-order AmbiX on a 64-channel bus, then binaural
    {
        juce::AudioProcessor::BusesLayout lay; lay.inputBuses.add (juce::AudioChannelSet::stereo()); lay.inputBuses.add (juce::AudioChannelSet::disabled());
        lay.outputBuses.add (juce::AudioChannelSet::ambisonic (7));
        check (proc->setBusesLayout (lay), "accepts a 7th-order ambisonic bus (64 channels)");
        proc->apvts.getParameter ("sformat")->setValueNotifyingHost (0.0f); proc->apvts.getParameter ("sorder")->setValueNotifyingHost (1.0f);
        proc->prepareToPlay (48000, 512);
        juce::AudioBuffer<float> big (64, 512); double e64 = 0; bool fin = true;
        for (int b = 0; b < 200; ++b)
        {
            big.clear(); for (int i = 0; i < 512; ++i) { big.setSample (0, i, 0.2f * std::sin ((b * 512 + i) * 0.03f)); big.setSample (1, i, 0.2f * std::sin ((b * 512 + i) * 0.031f)); }
            proc->processBlock (big, midi);
            for (int c = 0; c < 64; ++c) for (int i = 0; i < 512; ++i) { const float v = big.getSample (c, i); if (! std::isfinite (v)) fin = false; if (c >= 49) e64 += v * v; }
        }
        check (fin && e64 > 1e-6, "7th order: finite, energy in the 7th-order channels " + juce::String (e64, 3));
        // record 64 channels for a moment, check the file
        proc->toggleCapture();
        for (int b = 0; b < 40; ++b) { for (int i = 0; i < 512; ++i) { big.setSample (0, i, 0.2f * std::sin ((b * 512 + i) * 0.03f)); big.setSample (1, i, 0.1f * std::sin ((b * 512 + i) * 0.05f)); } proc->processBlock (big, midi); }
        proc->toggleCapture();
        {
            juce::AudioFormatManager fm; fm.registerBasicFormats();
            std::unique_ptr<juce::AudioFormatReader> rd (fm.createReaderFor (proc->lastCapture));
            check (rd != nullptr && rd->numChannels == 64 && rd->lengthInSamples > 10000 && proc->lastCapture.getFileName().contains ("ambix o7"),
                   "records all 64 channels: " + proc->lastCapture.getFileName() + " (" + juce::String (rd ? (int) rd->numChannels : 0) + " ch)");
            rd.reset(); proc->lastCapture.deleteFile();   // a test render: remove it
        }
        lay.outputBuses.set (0, juce::AudioChannelSet::stereo()); proc->setBusesLayout (lay);
        proc->apvts.getParameter ("sformat")->setValueNotifyingHost (proc->apvts.getParameter ("sformat")->convertTo0to1 (1));
        proc->apvts.getParameter ("sorder")->setValueNotifyingHost (proc->apvts.getParameter ("sorder")->convertTo0to1 (2));
        proc->prepareToPlay (48000, 512);
    }
#endif
    // fuzz: like auval — sample rates, block sizes, every parameter at random, MIDI
    if (std::getenv ("NS_FUZZ"))
    {
        std::mt19937 rng (7); std::uniform_real_distribution<float> u (0, 1);
        for (double sr : { 44100.0, 22050.0, 96000.0, 11025.0, 192000.0 })
        {
            proc->prepareToPlay (sr, 4096);
            juce::AudioBuffer<float> fb (2, 4096); juce::MidiBuffer mm;
            for (int k = 0; k < 120; ++k)
            {
                for (auto* prm : proc->getParameters()) if (u (rng) < 0.3f) prm->setValueNotifyingHost (u (rng));
                const int n = 1 + (int) (u (rng) * 4095);
                for (int c = 0; c < 2; ++c) for (int i = 0; i < n; ++i) fb.setSample (c, i, 0.3f * (u (rng) - 0.5f));
                mm.clear(); mm.addEvent (juce::MidiMessage::noteOn (1, 40 + (int) (u (rng) * 40), (juce::uint8) 100), 0); mm.addEvent (juce::MidiMessage::noteOff (1, 50), n / 2);
                juce::AudioBuffer<float> view (fb.getArrayOfWritePointers(), 2, n);
                proc->processBlock (view, mm);
            }
        }
        check (true, "fuzz survived");
        proc->prepareToPlay (48000, 512);
    }

    // ---- a DAW bounce (non-realtime): every frame reaches the brain, none dropped
    {
        auto& st = proc->brain().stats;
        proc->apvts.getParameter ("learnmode")->setValueNotifyingHost (0.0f);
        proc->setNonRealtime (true);
        const auto seen0 = st.framesSeen.load();
        juce::AudioBuffer<float> bb (2, 2048); const auto t0 = juce::Time::getMillisecondCounterHiRes();
        for (int k = 0; k < 48000 * 30 / 2048; ++k)
        {
            for (int i = 0; i < 2048; ++i) { const double t = (k * 2048 + i) / 48000.0; const float x = (float) (0.2 * std::sin (2 * M_PI * (220 + 40 * std::sin (t)) * t)); bb.setSample (0, i, x); bb.setSample (1, i, 0.7f * x); }
            proc->processBlock (bb, midi);
        }
        proc->setNonRealtime (false);
        const double secs = (juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0;
        for (int k = 0; k < 100 && proc->brain().backlog() > 1.5; ++k) juce::Thread::sleep (10);
        const double got = (double) (st.framesSeen.load() - seen0), want = 30.0 * 100;
        check (got > 0.97 * want, "offline bounce: 30 s rendered in " + juce::String (secs, 1) + " s, the brain saw " + juce::String ((int) got) + " of ~" + juce::String ((int) want) + " frames");
    }
    // ---- offline learning: train on files in epochs, frozen while playing
    {
        auto dir = juce::File (juce::String (testDir ("neurosonde_test_files"))); dir.deleteRecursively(); dir.createDirectory();
        juce::WavAudioFormat wav;
        for (int f = 0; f < 3; ++f)
        {
            auto file = dir.getChildFile ("take" + juce::String (f) + ".wav");
            std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (file.createOutputStream().release(), 48000, 2, 24, {}, 0));
            juce::AudioBuffer<float> fb (2, 48000 * 15); juce::Random rr (f);
            for (int i = 0; i < fb.getNumSamples(); ++i)
            {
                const double t = i / 48000.0; float l = 0, r = 0;
                if (f == 0) { l = (float) (0.3 * std::sin (2 * M_PI * 196 * std::pow (2.0, ((int) (t * 2) % 5) / 12.0) * t)); r = 0.3f * l; }
                else if (f == 1) { l = 0.15f * (rr.nextFloat() - 0.5f); r = 0.15f * (rr.nextFloat() - 0.5f); }
                else { l = r = (float) (0.2 * std::sin (2 * M_PI * 82.4 * t) * (0.6 + 0.4 * std::sin (t * 0.7))); }
                fb.setSample (0, i, l); fb.setSample (1, i, r);
            }
            w->writeFromAudioSampleBuffer (fb, 0, fb.getNumSamples());
        }
        proc->apvts.getParameter ("learnmode")->setValueNotifyingHost (1.0f);   // offline
        proc->apvts.getParameter ("epochs")->setValueNotifyingHost (proc->apvts.getParameter ("epochs")->convertTo0to1 (30));
        juce::AudioBuffer<float> one (2, 512); one.clear(); proc->processBlock (one, midi);   // the mode takes effect
        proc->trainOnFiles ({ dir.getFullPathName() });
        auto& off = proc->brain().offline;
        for (int k = 0; k < 360000 && ! (off.state >= 3); ++k)
        {
            for (int i = 0; i < 512; ++i) { one.setSample (0, i, 0.1f * std::sin (i * 0.1f)); one.setSample (1, i, 0.1f * std::sin (i * 0.1f)); }
            proc->processBlock (one, midi);   // playing while it trains offline
            juce::Thread::sleep (5);
        }
        check (off.state == 3 && off.epoch >= 6 && off.bestVal < off.valCurve[0], "trained offline on 3 files: " + juce::String (off.epoch.load()) + " epochs, best " + juce::String (off.bestEpoch.load())
               + ", validation " + juce::String (off.valCurve[0], 4) + " -> " + juce::String (off.bestVal.load(), 4) + ", " + juce::String (off.spatFrames.load()) + " stereo frames");
        const auto steps = proc->brain().stats.vaeSteps.load();
        for (int k = 0; k < 200; ++k) { for (int i = 0; i < 512; ++i) one.setSample (0, i, 0.2f * std::sin ((k * 512 + i) * 0.02f)); proc->processBlock (one, midi); }
        juce::Thread::sleep (300);
        check (proc->brain().stats.vaeSteps == steps, "offline mode: playing does not train the network");
        proc->apvts.getParameter ("learnmode")->setValueNotifyingHost (0.0f);
        dir.deleteRecursively();
    }
    // ---- threads: several instances on their own audio threads + a UI reader + offline training, all at once
    if (std::getenv ("NS_STRESS"))
    {
        std::vector<std::unique_ptr<ns::Processor>> many;
        for (int k = 0; k < 3; ++k) { auto q = std::make_unique<ns::Processor>(); q->setPlayConfigDetails (2, 2, 48000, 256); q->prepareToPlay (48000, 256); many.push_back (std::move (q)); }
        std::atomic<bool> stop { false }, finite { true };
        std::vector<std::thread> th;
        for (size_t k = 0; k < many.size(); ++k)
            th.emplace_back ([&, k]
            {
                juce::AudioBuffer<float> b (2, 256); juce::MidiBuffer m; juce::Random r ((int) k); int64_t pos = 0;
                while (! stop)
                {
                    for (int i = 0; i < 256; ++i) { const float x = 0.2f * std::sin ((pos + i) * (0.01f + 0.01f * k)) + 0.02f * (r.nextFloat() - 0.5f); b.setSample (0, i, x); b.setSample (1, i, 0.8f * x); }
                    pos += 256;
                    if (r.nextFloat() < 0.05f) for (auto* prm : many[k]->getParameters()) if (r.nextFloat() < 0.1f && prm != many[k]->apvts.getParameter ("learnmode")) prm->setValueNotifyingHost (r.nextFloat());
                    many[k]->processBlock (b, m);
                    for (int i = 0; i < 256; ++i) if (! std::isfinite (b.getSample (0, i))) finite = false;
                }
            });
        th.emplace_back ([&]   // the UI: telemetry, snapshots, journal, memories
        {
            while (! stop)
            {
                for (auto& q : many) { auto t = q->instance().telemetry(); (void) t; }
                const auto& S = many[0]->brain().acquireUi(); volatile float z = S.som.w.empty() ? 0 : S.som.w[0]; (void) z; many[0]->brain().releaseUi();
                (void) many[0]->brain().memories(); (void) many[1]->journalEntries();
                std::this_thread::sleep_for (std::chrono::milliseconds (10));
            }
        });
        // meanwhile: notes changing, a memory saved, files fed and an offline training run
        auto dir = juce::File (juce::String (testDir ("neurosonde_stress_files"))); dir.deleteRecursively(); dir.createDirectory();
        { juce::WavAudioFormat wav; auto file = dir.getChildFile ("a.wav"); std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (file.createOutputStream().release(), 48000, 2, 24, {}, 0));
          juce::AudioBuffer<float> fb (2, 48000 * 8); for (int i = 0; i < fb.getNumSamples(); ++i) { const float x = 0.3f * std::sin (i * 0.02f); fb.setSample (0, i, x); fb.setSample (1, i, 0.5f * x); } w->writeFromAudioSampleBuffer (fb, 0, fb.getNumSamples()); }
        many[1]->setNotes ("rain on glass, slow"); many[2]->addFiles ({ dir.getChildFile ("a.wav").getFullPathName() }, false);
        many[0]->trainOnFiles ({ dir.getFullPathName() });
        many[0]->brain().remember ("stress");
        for (int k = 0; k < 80 && many[0]->brain().offline.state < 3; ++k) { many[2]->setNotes (k % 2 ? "dark" : "bright wide"); juce::Thread::sleep (100); }
        juce::Thread::sleep (500);
        stop = true; for (auto& t : th) t.join();
        check (finite, "3 instances on 3 audio threads + a UI reader + feeding + offline training + memories, concurrently: finite");
        many.clear(); dir.deleteRecursively();
    }
    // ---- the lab: the trainer's instrumentation is filled with real, finite numbers
    {
        auto& L = proc->brain().lab;
        std::lock_guard<std::mutex> l (L.m);
        bool fin = std::isfinite (L.last.total) && std::isfinite (L.last.gnorm) && L.last.lr > 0;
        int named = 0; bool layersOk = true;
        for (auto& st : L.layers) if (! st.name.empty()) { ++named; layersOk = layersOk && std::isfinite (st.wRms) && st.wRms > 0 && std::isfinite (st.gRms); }
        double kl = 0; for (float v : L.klDim) kl += v;
        check (L.count > 50 && fin, "lab: " + juce::String ((juce::int64) L.count) + " optimiser steps recorded, last L " + juce::String (L.last.total, 4) + ", |g| " + juce::String (L.last.gnorm, 3));
        check (named >= 8 && layersOk, "lab: " + juce::String (named) + " layers with finite weight / gradient statistics");
        check (L.W[0].rows == 128 && L.W[0].cols == ns::ml::kFeat && L.W[0].v.size() == (size_t) 128 * ns::ml::kFeat && L.A[0].rows > 0, "lab: weight matrices and batch activations captured");
        check (L.exValid && std::isfinite (L.exErr) && std::isfinite (kl), "lab: held-out reconstruction (mse " + juce::String (L.exErr, 4) + ") and per-dimension KL");
        check (L.log.size() > 20, "lab: training log has " + juce::String ((int) L.log.size()) + " lines");
    }
    // ---- the path from the latent into the synthesis is reported
    {
        const auto t = proc->instance().telemetry();
        double hs = 0; for (float v : t.synHarm) hs += v;
        bool fin = std::isfinite (t.synF0) && std::isfinite (t.synLoud) && std::isfinite (t.lucidMix);
        check (fin && std::abs (hs - 1.0) < 0.05 && t.netSteps > 0, "telemetry: decoder -> engines (harmonics sum " + juce::String (hs, 3) + ", f0 " + juce::String (t.synF0, 1) + " hz, network drives: " + (t.netDrives ? "yes" : "no") + ")");
    }
    // ---- scenes: presets (factory + user), the recall glide, the preset morph, snapshots, the timeline, songs, the journal
    {
        auto& P = *proc;
        auto idx = [&] (const char* id) { return P.paramIndex (id); };
        auto setReal = [&] (const char* id, float v) { auto* r = P.apvts.getParameter (id); r->setValueNotifyingHost (r->convertTo0to1 (v)); };
        auto realEff = [&] (const char* id) { return P.apvts.getParameter (id)->convertFrom0to1 (P.effectiveValue (idx (id))); };
        juce::AudioBuffer<float> sb (2, 512);
        auto play = [&] (double seconds) { for (int b = 0; b < (int) (seconds * 48000 / 512); ++b) { for (int i = 0; i < 512; ++i) { const float x = 0.2f * std::sin ((float) (b * 512 + i) * 0.02f); sb.setSample (0, i, x); sb.setSample (1, i, x); } P.processBlock (sb, midi); } };
        setReal ("pmglide", 0.0f); setReal ("notesinf", 0.0f); setReal ("tlon", 0); setReal ("pmon", 0);
        // user presets: save, list, recall, delete
        P.presetFolder().deleteRecursively();
        setReal ("lucid", 0.21f); setReal ("tilt", -0.5f); P.setNotes ("a test preset");
        check (P.saveUserPreset ("my test sound"), "preset saved");
        bool listed = false; for (auto& pi : P.presetList()) listed = listed || (pi.user && pi.name == "my test sound");
        check (listed && P.presetFolder().getChildFile ("my test sound.nspreset").existsAsFile(), "the user preset is listed and on disk");
        check (P.recallPreset ("first light") && std::abs (P.apvts.getParameter ("lucid")->convertFrom0to1 (P.apvts.getParameter ("lucid")->getValue()) - 0.75f) < 0.01f && P.notes.startsWith ("first light"), "a factory preset recalls its knobs and notes");
        play (0.1);
        check (P.recallPreset ("my test sound") && std::abs (P.apvts.getParameter ("lucid")->convertFrom0to1 (P.apvts.getParameter ("lucid")->getValue()) - 0.21f) < 0.01f && P.notes == "a test preset", "the user preset recalls its knobs and notes");
        // the recall glide: from 0.75 to 0.21 over 1 s, the effective value moves through the middle
        setReal ("pmglide", 1.0f); P.recallPreset ("first light"); play (0.02);
        P.recallPreset ("my test sound");
        play (0.5); const float mid = realEff ("lucid");
        play (0.7); const float end = realEff ("lucid");
        check (mid > 0.3f && mid < 0.7f && std::abs (end - 0.21f) < 0.01f, "recall glides: lucidity " + juce::String (mid, 3) + " half way, " + juce::String (end, 3) + " at the end");
        setReal ("pmglide", 0.0f);
        // the preset morph: half way between the two
        P.setMorphEnds ("first light", "my test sound"); setReal ("pmon", 1); setReal ("pmorph", 0.5f); play (0.05);
        check (std::abs (realEff ("lucid") - 0.48f) < 0.02f, "preset morph at 50%: lucidity " + juce::String (realEff ("lucid"), 3) + " (between 0.75 and 0.21)");
        setReal ("pmorph", 1.0f); play (0.05);
        check (std::abs (realEff ("lucid") - 0.21f) < 0.01f, "preset morph at 100% plays b");
        setReal ("pmon", 0); play (0.05);
        check (P.deleteUserPreset ("my test sound") && ! P.presetFolder().getChildFile ("my test sound.nspreset").exists(), "a user preset is deleted");
        // snapshots on the timeline: morph and cut, on the free clock
        P.snapshots.clear(); P.setMarkers ({});
        setReal ("lucid", 0.1f); setReal ("l1mode", 0); const int s0 = P.addSnapshot ("low");
        setReal ("lucid", 0.9f); setReal ("l1mode", 11); const int s1 = P.addSnapshot ("high");
        check (s0 == 0 && s1 == 1 && P.snapshots.size() == 2, "two snapshots captured");
        setReal ("lucid", 0.5f);
        setReal ("tllen", 1); setReal ("tlbpm", 120); setReal ("tlsync", 1); setReal ("tlmode", 0);
        P.setMarkers ({ { 0.0, 0 }, { 2.0, 1 } });   // one bar of 4 beats: low at 1, high at 3
        setReal ("tlon", 1); setReal ("tlplay", 0); P.rewindTimeline(); play (0.02);
        check (std::abs (realEff ("lucid") - 0.1f) < 0.02f, "timeline holding at the start plays the first snapshot");
        setReal ("tlplay", 1); play (0.5);   // 1 beat at 120 bpm: half way from low to high
        const float tmid = realEff ("lucid"), tl1 = P.apvts.getParameter ("l1mode")->convertFrom0to1 (P.effectiveValue (idx ("l1mode")));
        check (tmid > 0.4f && tmid < 0.6f, "timeline morph: lucidity " + juce::String (tmid, 3) + " half way between the markers (beat " + juce::String (P.timelineBeat(), 2) + ")");
        check (tl1 == 0.0f || tl1 == 11.0f, "timeline morph: an engine choice is one of the two, never in between");
        setReal ("tlmode", 1); play (0.02);
        check (std::abs (realEff ("lucid") - 0.1f) < 0.02f, "timeline cut: the first snapshot holds until the next marker");
        play (0.55);   // (whole blocks: a little past the marker on beat 2)
        check (std::abs (realEff ("lucid") - 0.9f) < 0.02f && P.apvts.getParameter ("l1mode")->convertFrom0to1 (P.effectiveValue (idx ("l1mode"))) == 11.0f,
               "timeline cut: hard cut to the second snapshot at its marker (beat " + juce::String (P.timelineBeat(), 2) + ", lucidity " + juce::String (realEff ("lucid"), 3)
               + ", engine " + juce::String (P.apvts.getParameter ("l1mode")->convertFrom0to1 (P.effectiveValue (idx ("l1mode")))) + ")");
        play (1.2);   // past the end of the bar: round the loop, back to the first
        check (std::abs (realEff ("lucid") - 0.1f) < 0.02f, "the timeline loops (beat " + juce::String (P.timelineBeat(), 2) + ")");
        setReal ("tlon", 0); play (0.05);
        check (std::abs (realEff ("lucid") - 0.5f) < 0.01f, "timeline off: the knobs play again");
        // snapshot recall, delete (markers follow)
        P.recallSnapshot (1); play (0.05);
        check (std::abs (P.apvts.getParameter ("lucid")->convertFrom0to1 (P.apvts.getParameter ("lucid")->getValue()) - 0.9f) < 0.01f, "a snapshot recalls its knobs");
        // songs: save, change, recall, delete
        P.songFolder().deleteRecursively();
        check (P.saveSong ("test song") && P.songList().contains ("test song"), "a song is saved and listed");
        P.deleteSnapshot (0);
        check (P.snapshots.size() == 1 && P.markers.size() == 1 && P.markers[0].snap == 0, "deleting a snapshot takes its markers and renumbers the rest");
        check (P.recallSong ("test song") && P.snapshots.size() == 2 && P.markers.size() == 2 && P.snapshots[1].name == "high", "a song recalls every snapshot and marker");
        // the session keeps snapshots, markers, the morph ends
        { juce::MemoryBlock m2; P.getStateInformation (m2); ns::Processor q; q.setStateInformation (m2.getData(), (int) m2.getSize());
          check (q.snapshots.size() == 2 && q.markers.size() == 2 && q.morphA == "first light" && q.currentSong == "test song", "the session keeps the snapshots, the timeline and the morph ends"); }
        check (P.deleteSong ("test song") && P.songList().isEmpty(), "a song is deleted");
        // the journal: legacy import, save, overwrite, recall, delete, init
        {
            auto jdir = juce::File (juce::String (P.brain().folder()));
            jdir.getChildFile ("journal.xml").deleteFile();
            jdir.getChildFile ("journal.txt").replaceWithText ("2026-01-01 10:00\t12\tan old entry\n");
            auto e0 = P.journalEntries();
            check (e0.size() == 1 && e0[0].notes == "an old entry" && e0[0].steps == 12, "the old journal.txt is read in");
            setReal ("lucid", 0.33f); P.setNotes ("first page\nsecond line");
            const auto id = P.journalSave();
            auto e1 = P.journalEntries();
            check (id != 0 && e1.size() == 2 && e1[0].id == id && e1[0].title == "first page" && e1[0].sound.isNotEmpty(), "a journal entry is saved with its sound (newest first)");
            setReal ("lucid", 0.77f); P.setNotes ("changed");
            check (P.journalRecall (id) && P.notes == "first page\nsecond line" && std::abs (P.apvts.getParameter ("lucid")->convertFrom0to1 (P.apvts.getParameter ("lucid")->getValue()) - 0.33f) < 0.01f,
                   "a journal entry recalls its notes and its sound");
            P.setNotes ("rewritten"); setReal ("lucid", 0.6f);
            check (P.journalOverwrite (id) && P.journalEntries()[0].notes == "rewritten", "a journal entry is overwritten");
            P.journalInit();
            check (P.notes.isEmpty() && std::abs (P.apvts.getParameter ("lucid")->getValue() - P.apvts.getParameter ("lucid")->getDefaultValue()) < 1e-6f, "init: a blank page and every knob at its default");
            check (P.journalDelete (id) && P.journalEntries().size() == 1, "a journal entry is deleted");
            auto p3 = std::make_unique<ns::Processor>();
            check (p3->journalEntries().size() == 1, "the journal is shared by every instance");
        }
        P.snapshots.clear(); P.setMarkers ({}); setReal ("tlon", 0); setReal ("pmon", 0); setReal ("notesinf", 0.6f);
    }
    // ---- the neural convolution: the network writes responses, and they ring in the output after the input stops
    {
        auto& P = *proc;
        auto setReal = [&] (const char* id, float v) { auto* r = P.apvts.getParameter (id); r->setValueNotifyingHost (r->convertTo0to1 (v)); };
        juce::AudioBuffer<float> sb (2, 512);
        auto tailAfter = [&] (float mixv)
        {
            setReal ("cvmix", mixv); setReal ("cvlen", 2.0f); setReal ("cvrate", 0.5f); setReal ("nebula", 0.0f); setReal ("mix", 1.0f);
            for (int k = 0; k < 48000 * 3 / 512; ++k) { for (int i = 0; i < 512; ++i) { const float x = 0.3f * std::sin ((float) (k * 512 + i) * 0.04f); sb.setSample (0, i, x); sb.setSample (1, i, x); } P.processBlock (sb, midi); juce::Thread::sleep (1); }
            double e = 0;   // the input stops: what is left 0.3 .. 0.8 s later
            for (int k = 0; k < 48000 * 8 / 10 / 512; ++k) { sb.clear(); P.processBlock (sb, midi); if (k > 48000 * 3 / 10 / 512) for (int i = 0; i < 512; ++i) e += sb.getSample (0, i) * sb.getSample (0, i); }
            return e;
        };
        // (Neurogrande: the room's own late field, which the room network keeps reshaping, would mask the measurement)
        if (P.apvts.getParameter ("late") != nullptr) { setReal ("late", 0.0f); setReal ("roomlearn", 0.0f); setReal ("early", 0.0f); }
        const auto g0 = P.instance().convolution().generationCount();
        const double dry = tailAfter (0.0f), wet = tailAfter (0.8f);
        check (P.instance().convolution().generationCount() > g0, "neural convolution: the network wrote " + juce::String ((juce::int64) (P.instance().convolution().generationCount() - g0)) + " responses while playing");
        check (wet > dry * 2 && wet > 1e-6, "neural convolution: it rings after the input stops (" + juce::String (10 * std::log10 ((wet + 1e-20) / (dry + 1e-20)), 1) + " db more tail than without)");
        setReal ("cvmix", 0.0f); setReal ("nebula", 0.25f);
    }
    // ---- the words: a story moves almost every parameter; read along walks through it
    {
        auto& P = *proc;
        auto setReal = [&] (const char* id, float v) { auto* r = P.apvts.getParameter (id); r->setValueNotifyingHost (r->convertTo0to1 (v)); };
        auto effN = [&] (const char* id) { return P.effectiveValue (P.paramIndex (id)); };
        auto knobN = [&] (const char* id) { return P.apvts.getParameter (id)->getValue(); };
        juce::AudioBuffer<float> sb (2, 512);
        auto play = [&] (double seconds) { for (int b = 0; b < (int) (seconds * 48000 / 512); ++b) { sb.clear(); P.processBlock (sb, midi); } };
        setReal ("tlon", 0); setReal ("pmon", 0); setReal ("nrmode", 0); setReal ("notesinf", 1.0f);
        P.setNotes ("a dark, slow, vast cathedral in the fog");
        play (0.1);
        check (effN ("tilt") < knobN ("tilt") - 0.05f && effN ("width") > knobN ("width") + 0.05f && effN ("drift") < knobN ("drift") + 1e-4f,
               "words: 'a dark, slow, vast cathedral in the fog' -> tilt " + juce::String (effN ("tilt") - knobN ("tilt"), 2) + ", width +" + juce::String (effN ("width") - knobN ("width"), 2));
        check (effN ("nebula") == knobN ("nebula") && effN ("decay") == knobN ("decay") && effN ("cvmix") == knobN ("cvmix") && effN ("cvlen") == knobN ("cvlen"),
               "words: the effects after the synthesis (nebula, convolution) stay where the knobs are");
        {   // the gain, notes, timeline, corpus and radio pages: left alone unless "reach every page"
            const char* ids[] = { "ingain", "out", "mix", "ceiling", "notesinf", "nrwpm", "tllen", "pmorph", "epochs", "playback", "rdlevel", "swvoices" };
            bool same = true; for (auto* id : ids) same = same && effN (id) == knobN (id);
            check (same, "words: the gain, notes, timeline, corpus and radio pages stay where the knobs are (by default)");
        }
        int moved = 0, total = 0;
        P.setNotes ("static hiss over the radio, a storm of glass and metal machines rushing through dark water, bells ringing in a vast stone cathedral, "
                    "a choir of voices, slow drones, sleep, then fast pulses, swirling smoke rising to the stars, wooden strings plucked, a skipping cd, dust");
        play (0.1);
        for (auto& pi : P.wordParams()) { const int i = P.paramIndex (pi.id.c_str()); if (i < 0 || ! P.sceneEngine().params()[(size_t) i].morphable) continue;
            ++total; if (std::abs (P.effectiveValue (i) - P.apvts.getParameter (juce::String (pi.id))->getValue()) > 0.005f) ++moved; }
        check (moved >= total * 0.6, "words: a dense paragraph moves " + juce::String (moved) + " of " + juce::String (total) + " sound parameters");
        setReal ("notesinf", 0.0f); play (0.05);
        bool none = true; for (int i = 0; i < (int) P.wordParams().size(); ++i) if (P.sceneEngine().params()[(size_t) i].morphable && std::abs (P.effectiveValue (i) - P.getParameters()[i]->getValue()) > 1e-6f) none = false;
        check (none, "words: influence 0 leaves every knob as it is");
        setReal ("notesinf", 1.0f);
        // read along: the position advances at the reading speed and moves the sound word by word
        P.setNotes ("bright glass shimmer in the sun. then darkness, a heavy slow drone under the ground.");
        setReal ("nrmode", 1); setReal ("nrwpm", 120); setReal ("nrloop", 0); P.restartReading(); play (0.05);
        const double p0 = P.readingPosition(); play (2.0); const double p1 = P.readingPosition();
        check (p0 >= 0 && std::abs ((p1 - p0) - 4.0) < 0.3, "read along: 2 s at 120 wpm advance " + juce::String (p1 - p0, 2) + " words");
        P.restartReading(); play (2.0); const float early = effN ("tilt");
        play (5.0); const float late = effN ("tilt");
        check (early > late + 0.05f, "read along: bright then dark -> tilt " + juce::String (early, 2) + " then " + juce::String (late, 2));
        play (10.0);
        check (P.readingPosition() < (double) P.story()->size() && P.readingPosition() > P.story()->size() - 1.0, "read along without loop stops at the end");
        setReal ("nrloop", 1); play (3.0);
        check (P.readingPosition() < 8, "read along loops back to the start (" + juce::String (P.readingPosition(), 1) + ")");
        setReal ("nrmode", 0); P.setNotes ("warm tungsten room, dust on the windows, golden light, a slow drift"); setReal ("notesinf", 0.6f);
    }
    // ---- the editor: every page builds, and clicks on the tab bar reach the editor (not the map underneath)
    {
        ns::Editor ed (*proc);
        ed.setVisible (true);   // (hit tests only answer for visible components)
        bool ok = true;
        for (int pg : { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 })
        {
            if (pg == 5 && ! NS_SPATIAL) continue;
            ed.setPage (pg);
            int vis = 0; for (auto* c : ed.getChildren()) vis += c->isVisible();
            ok = ok && vis >= 3;
        }
        check (ok, "editor: every page shows its controls");
        bool tabs = true;
        for (int x = 0; x < ed.getWidth(); x += 40) tabs = tabs && ed.getComponentAt (x, 15) != nullptr && ed.getComponentAt (x, 15)->findParentComponentOfClass<ns::ui::MapView>() == nullptr && dynamic_cast<ns::ui::MapView*> (ed.getComponentAt (x, 15)) == nullptr;
        for (int x = 0; x < ed.getWidth(); x += 40)
            if (auto* c = ed.getComponentAt (x, 15); c == nullptr || dynamic_cast<ns::ui::MapView*> (c) != nullptr || c->findParentComponentOfClass<ns::ui::MapView>() != nullptr)
                std::cout << "    header x " << x << ": " << (c ? typeid (*c).name() : "null") << "\n";
        check (tabs, "editor: the header strip (tabs, presets, rec) is not covered by the map");
    }
    // ---- listening to a radio makes it what the network hears
    {
        auto& P = *proc; auto* r = P.apvts.getParameter ("rdin");
        auto setSrc = [&] (int v) { r->setValueNotifyingHost (r->convertTo0to1 ((float) v)); };
        auto cur = [&] { return (int) P.apvts.getRawParameterValue ("rdin")->load(); };
        bool ok = true;
        setSrc (0); P.radioBecomesInput (1); ok = ok && cur() == 1;   // input -> shortwave
        P.radioBecomesInput (2); ok = ok && cur() == 2;               // shortwave -> weather radio
        setSrc (3); P.radioBecomesInput (2); ok = ok && cur() == 4;   // input + shortwave -> input + weather radio
        P.radioBecomesInput (1); ok = ok && cur() == 3;
        check (ok, "listening to a radio makes it what the network hears (input -> that radio; input + a radio keeps the input)");
        setSrc (0);
    }
    // ---- every engine alone on layer 1 sounds from a played input (grains and mosaic need the memory it records)
    {
        auto& P = *proc;
        auto* mode = dynamic_cast<juce::AudioParameterChoice*> (P.apvts.getParameter ("l1mode"));
        auto setN = [&] (const char* id, float v) { P.apvts.getParameter (id)->setValueNotifyingHost (v); };
        juce::String quiet; juce::String levels;
        for (int e = 0; e < mode->choices.size(); ++e)
        {
            setN ("l1on", 1); setN ("l2on", 0); setN ("l3on", 0); setN ("l4on", 0); setN ("mix", 1.0f); setN ("rdin", 0.0f);
            mode->setValueNotifyingHost (mode->convertTo0to1 ((float) e));
            juce::AudioBuffer<float> sb (2, 512); juce::MidiBuffer mm; double ph = 0, outE = 0; int blocks = 0;
            for (int k = 0; k < 48000 * 4 / 512; ++k)
            {
                for (int i = 0; i < 512; ++i) { ph += 2 * M_PI * 220 * (1 + ((k / 40) % 3) * 0.25) / 48000; const float x = 0.25f * (float) std::sin (ph) + 0.05f * (float) std::sin (3 * ph); sb.setSample (0, i, x); sb.setSample (1, i, x); }
                P.processBlock (sb, mm);
                if (k > 48000 * 2 / 512) { for (int i = 0; i < 512; ++i) outE += sb.getSample (0, i) * sb.getSample (0, i); ++blocks; }
            }
            const double db = 10 * std::log10 (outE / std::max (1, blocks * 512) + 1e-20);
            levels << mode->choices[e] << " " << juce::String (db, 0) << "  ";
            if (! (db > -50)) quiet << " " << mode->choices[e] << " (" << juce::String (db, 1) << " dbfs)";
        }
        std::cout << "         " << levels << "\n";
        check (quiet.isEmpty(), "every engine alone on layer 1 sounds from a played input" + (quiet.isEmpty() ? juce::String() : ": silent:" + quiet));
        mode->setValueNotifyingHost (0.0f); setN ("l2on", 1);
    }
    // ---- the preset (program) comes back with the session
    {
        proc->setCurrentProgram (1);
        juce::MemoryBlock mb; proc->getStateInformation (mb);
        auto q = std::make_unique<ns::Processor>(); q->setStateInformation (mb.getData(), (int) mb.getSize());
        check (proc->getCurrentProgram() == 1 && q->getCurrentProgram() == 1, "the preset comes back with the session (" + juce::String (proc->getCurrentProgram()) + " -> " + juce::String (q->getCurrentProgram()) + ")");
        proc->setCurrentProgram (0);
    }
    // ---- resizing: the window scales to any size (and fullscreen); every control stays inside
    {
        const auto dir = shots != juce::File() ? shots.getChildFile ("sizes") : juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ns_sizes");
        dir.createDirectory();
        bool ok = true; juce::String got;
        for (auto [w, h] : { std::pair { 1920, 1080 }, std::pair { 2560, 1600 }, std::pair { 900, 560 }, std::pair { 1280, 1024 } })
            for (int pg : { 0, 2, 3, 9 })
            {
                const auto f = dir.getChildFile ("p" + juce::String (pg) + "-" + juce::String (w) + "x" + juce::String (h) + ".png");
                const bool r = ns::Editor::snapshot (*proc, pg, f, -1, w, h);
                const auto img = juce::ImageFileFormat::loadFrom (f);
                const int sc = juce::roundToInt (ns::Editor::shotScale());
                ok = ok && r && img.getWidth() == w * sc && img.getHeight() == h * sc;
                if (! r) got << " page " << pg << " at " << w << "x" << h;
            }
        proc->editorW = 1280; proc->editorH = 800;
        check (ok, "resizing: pages 0 2 3 9 at 1920x1080, 2560x1600, 900x560, 1280x1024, every control inside" + got);
    }
    if (shots != juce::File())
    {
        shots.createDirectory();
        // a state that shows the pages in use: a story read along, a journal, snapshots on a timeline, a song, a weather map
        {
            auto& P = *proc;
            auto setReal = [&] (const char* id, float v) { if (auto* r = P.apvts.getParameter (id)) r->setValueNotifyingHost (r->convertTo0to1 (v)); };
            P.setNotes ("I was on a space expedition, an abandoned ship humming in the dark. Long corridors, a cold draft, water bursting from an ancient shower head. "
                        "Static and fog, a slow drone under the floor, then the elevator shot into the night sky through trees lit by flashlights.");
            P.journalSave();
            setReal ("nrmode", 1); setReal ("nrwpm", 90); setReal ("notesinf", 1.0f);
            P.snapshots.clear();
            setReal ("lucid", 0.8f); setReal ("nebula", 0.2f); P.addSnapshot ("corridor");
            setReal ("lucid", 0.3f); setReal ("nebula", 0.7f); setReal ("temp", 1.2f); P.addSnapshot ("night sky");
            setReal ("drift", 0.6f); setReal ("tilt", -0.5f); P.addSnapshot ("static, fog");
            P.setMarkers ({ { 0.0, 0 }, { 8.0, 1 }, { 16.0, 2 }, { 26.0, 1 } });
            setReal ("tlon", 1); setReal ("tllen", 8); setReal ("tlsync", 1); setReal ("tlplay", 1); setReal ("tlmode", 0); setReal ("pmglide", 1.5f);
            P.saveSong ("expedition"); P.saveUserPreset ("dream ship");
            P.setMorphEnds ("first light", "wormhole"); setReal ("pmorph", 0.35f);
            P.setWeatherMap (0, 6, "nebula"); P.setWeatherMap (1, 8, "drift"); P.setWeatherMap (2, 15, "tilt");
            P.setWeatherMap (3, 10, "yaw"); P.setWeatherMap (4, 21, "late");
            setReal ("cvmix", 0.35f);
            P.addSpaceSnapshot ("wide hall"); setReal ("span", 1.0f); setReal ("room", 2.2f); P.addSpaceSnapshot ("close, dry"); setReal ("wxspace", 0.5f);
            juce::AudioBuffer<float> sb (2, 512);
            for (int k = 0; k < 48000 * 6 / 512; ++k) { for (int i = 0; i < 512; ++i) { const float x = 0.2f * std::sin ((float) (k * 512 + i) * 0.03f); sb.setSample (0, i, x); sb.setSample (1, i, x * 0.6f); } P.processBlock (sb, midi); }
        }
        for (int pg : { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 })
        {
            if (pg == 5 && ! NS_SPATIAL) continue;
            const auto f = shots.getChildFile ("page" + juce::String (pg) + ".png");
            check (ns::Editor::snapshot (*proc, pg, f), "screenshot " + f.getFileName());
        }
        // (for the video manual) the editor as it runs: its timer has drawn the dots under the controls (where they
        // really play) and the lists are filled; 'full' is the app's header (standalone), 'wide' a 1920 x 1080 window
        auto live = [&] (ns::Processor& P, int pg, const juce::String& name, int w, int h)
        {
            ns::Editor ed (P); ed.setSize (w, h); ed.setPage (pg);
            for (auto* c : ed.getChildren())
                if (auto* tl = dynamic_cast<ns::ui::TextList*> (c)) { tl->refresh(); if (tl->count() > 0 && tl->emptyText.startsWith ("no spatial")) tl->select (0); }
            juce::MessageManager::getInstance()->runDispatchLoopUntil (600);
            const auto img = ed.createComponentSnapshot (ed.getLocalBounds(), true, ns::Editor::shotScale());
            const auto f = shots.getChildFile (name + ".png"); f.deleteFile();
            juce::FileOutputStream os (f);
            check (os.openedOk() && juce::PNGImageFormat().writeImageToStream (img, os), "screenshot " + f.getFileName());
        };
        live (*proc, 2, "live-page2", 1280, 800);
        if (NS_SPATIAL) live (*proc, 5, "live-page5", 1280, 800);
        {
            juce::MemoryBlock st; proc->getStateInformation (st);
            juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Standalone);
            auto app = std::make_unique<ns::Processor>();
            juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Undefined);
            app->setPlayConfigDetails (2, 2, 48000, 512); app->prepareToPlay (48000, 512);
            app->setStateInformation (st.getData(), (int) st.getSize());
            juce::AudioBuffer<float> sb (2, 512);
            for (int k = 0; k < 48000 * 3 / 512; ++k) { for (int i = 0; i < 512; ++i) { const float x = 0.2f * std::sin ((float) (k * 512 + i) * 0.03f); sb.setSample (0, i, x); sb.setSample (1, i, x * 0.6f); } app->processBlock (sb, midi); }
            live (*app, 0, "app-full", 1280, 800);
            live (*app, 2, "app-wide", 1920, 1080);
        }
    }
    std::cout << (fails ? juce::String (fails) + " FAILED" : juce::String ("all passed")) << "\n";
    p2.reset(); proc.reset();
    return fails ? 1 : 0;
}
