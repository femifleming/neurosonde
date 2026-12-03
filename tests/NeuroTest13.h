// (1.3 words) NeuroTest, continued: the text sources through the hub (fixtures, a fake transcriber, a watched inbox),
// the wire on the audio thread, the personal lexicon from the journal (export / import / reset), describe mode, and the
// screenshots of the three new views. Included by tests/NeuroTest.cpp.
#pragma once
#ifndef NS_TEST_DATA_DIR
 #define NS_TEST_DATA_DIR "tests/data"
#endif

static void words13Test (const std::function<void (bool, const juce::String&)>& check, const juce::File& shots)
{
    namespace S = ns::words::sources;
    std::cout << "1.3 words: text sources, the wire, the personal lexicon, describe\n" << std::flush;
    auto P = std::make_unique<ns::Processor>(); P->setPlayConfigDetails (2, 2, 48000, 512); P->prepareToPlay (48000, 512);
    auto& H = P->wordsHub();
    auto setReal = [&] (const char* id, float v) { auto* r = P->apvts.getParameter (id); r->setValueNotifyingHost (r->convertTo0to1 (v)); };
    auto effN = [&] (const char* id) { return P->effectiveValue (P->paramIndex (id)); };
    auto knobN = [&] (const char* id) { return P->apvts.getParameter (id)->getValue(); };
    juce::MidiBuffer midi; juce::AudioBuffer<float> b (2, 512); int64_t pos = 0;
    // sound: a tone (w > 0), noise (w < 0) or silence (amp 0)
    juce::Random rnd (11);
    auto play = [&] (double secs, float amp = 0.0f, float w = 0.03f)
    {
        for (int k = 0; k < (int) (secs * 48000 / 512); ++k)
        {
            for (int i = 0; i < 512; ++i) { const float x = amp * (w > 0 ? std::sin ((float) (pos + i) * w) : rnd.nextFloat() * 2 - 1); b.setSample (0, i, x); b.setSample (1, i, x); }
            pos += 512; P->processBlock (b, midi);
        }
    };
    double t = 1000;   // the hub's clock, driven by hand
    auto tick = [&] (double secs, double step = 0.25) { for (double e = 0; e < secs; e += step) { t += step; H.tick (t); } };
    auto wireHas = [&] (int kind, const char* what)
    {
        for (auto& it : H.wireItems()) if ((kind < 0 || it.source == kind) && juce::String::fromUTF8 (it.text.c_str()).containsIgnoreCase (what)) return true;
        return false;
    };
    auto wait = [&] (const std::function<bool()>& done, double seconds)
    {
        for (int k = 0; k < (int) (seconds * 20) && ! done(); ++k) { juce::Thread::sleep (50); tick (0.05, 0.05); }
        return done();
    };
    const juce::File data (NS_TEST_DATA_DIR);
    setReal ("notesinf", 0); setReal ("tlon", 0); setReal ("pmon", 0); setReal ("mdamt", 0); setReal ("wxon", 0); P->setNotes ("");
    auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ns_words13_test_" + juce::String (juce::Time::currentTimeMillis()) + "_" + juce::String (juce::Random::getSystemRandom().nextInt (1 << 30)));   // (unique: two runs at once deleted each other's files)
    dir.deleteRecursively(); dir.createDirectory();

    // ---- text files: read whole, then what is appended
    {
        auto txt = dir.getChildFile ("story.txt"); txt.replaceWithText ("A dark, slow, vast cathedral in the fog. Bells far away.");
        H.source (S::kFile).rate = 30; H.setPath (S::kFile, txt.getFullPathName()); H.setOn (S::kFile, true);
        tick (3);
        check (wireHas (S::kFile, "cathedral") && wireHas (S::kFile, "bells"), "text file: read into the wire at its rate (" + juce::String ((int) H.wireItems().size()) + " items)");
        txt.appendText (" Then a bright glass sparkle.");
        tick (3);
        check (wireHas (S::kFile, "sparkle"), "text file: what is added to it is taken too");
        H.setOn (S::kFile, false);
    }
    // ---- the wire moves the sound (the audio thread), under the notes' own words
    {
        H.clearWire(); H.readAlong = false; H.amount = 1.0f;
        H.pushWire (S::kFile, "a dark, slow, vast cathedral in the fog");
        play (0.2);
        check (effN ("tilt") < knobN ("tilt") - 0.05f && effN ("width") > knobN ("width") + 0.05f,
               "the wire moves the sound: tilt " + juce::String (effN ("tilt") - knobN ("tilt"), 2) + ", width +" + juce::String (effN ("width") - knobN ("width"), 2) + " (the notes' influence at 0)");
        check (effN ("out") == knobN ("out") && effN ("nebula") == knobN ("nebula") && effN ("mix") == knobN ("mix"), "the wire leaves the gain page and the effects alone, as the notes do");
        H.amount = 0; play (0.1);
        bool none = true; for (int i = 0; i < (int) P->wordParams().size(); ++i) if (std::abs (P->effectiveValue (i) - P->getParameters()[i]->getValue()) > 1e-6f && P->sceneEngine().params()[(size_t) i].morphable) none = false;
        check (none, "'sources steer' at 0: the wire moves nothing");
        H.amount = 1; H.readAlong = true; H.wpm = 240;
        play (0.05); const double p0 = H.wirePosition(); play (1.0); const double p1 = H.wirePosition();
        check (p0 >= 0 && p1 > p0 + 2, "read along: the wire's cursor moves (" + juce::String (p0, 2) + " -> " + juce::String (p1, 2) + ")");
    }
    // ---- RSS (a saved feed file: the same parser as a fetched one, on the pool thread)
    {
        H.clearWire(); H.source (S::kRss).rate = 30;
        H.setPath (S::kRss, data.getChildFile ("words/rss_sample.xml").getFullPathName()); H.setOn (S::kRss, true);
        const bool got = wait ([&] { return wireHas (S::kRss, "storm") && H.wireItems().size() >= 3; }, 8.0);
        check (got && ! wireHas (S::kRss, "https") && ! wireHas (S::kRss, "never read"), "rss: the sample feed's three items reach the wire (" + juce::String (H.source (S::kRss).status) + ")");
        const int n = H.source (S::kRss).items; H.source (S::kRss).nextPoll = 0; tick (1); wait ([&] { return ! H.source (S::kRss).busy; }, 5); tick (2);
        check (H.source (S::kRss).items == n, "rss: items already taken are not taken again");
        H.setOn (S::kRss, false);
    }
    // ---- the NWS forecast discussion (the fixture through the weather service's own parser) and SAME
    {
        H.clearWire();
        const auto json = data.getChildFile ("weather/nws_afd.json").loadFileAsString().toStdString();
        const auto product = ns::weather::parseNwsProduct (json);
        auto& nws = H.source (S::kNws); nws.on = true; nws.nextPoll = 1e12; nws.rate = 30;   // (no live fetch in the test)
        H.takeAfd (product.text);
        tick (4);
        check (product.valid && wireHas (S::kNws, "low pressure") && ! wireHas (S::kNws, "mdz"), "nws: the forecast discussion's sections reach the wire (" + juce::String ((int) nws.pending.size()) + " still queued)");
        nws.on = false; nws.pending.clear();
        S::SameInfo h; h.originator = "WXR"; h.event = "TOR"; h.eventName = "Tornado Warning"; h.level = "warning"; h.purgeMinutes = 30;
        H.takeSame (h);
        check (wireHas (S::kSame, "tornado: a violent turning storm"), "same: a decoded header reaches the wire at once");
    }
    // ---- journal entries
    {
        H.clearWire();
        P->setNotes ("rain on a tin roof, slow and heavy"); P->journalSave(); P->setNotes ("");
        H.source (S::kJournal).rate = 30; H.setOn (S::kJournal, true);
        tick (1);
        check (wireHas (S::kJournal, "tin roof"), "journal: an entry reaches the wire");
        H.setOn (S::kJournal, false);
    }
    // ---- speech to text: a command the user sets (a stand-in transcriber here), off the audio thread
    {
        H.clearWire();
       #if JUCE_WINDOWS
        auto fake = dir.getChildFile ("transcribe.cmd");
        fake.replaceWithText ("@echo off\r\nping -n 2 127.0.0.1 >nul\r\nif not exist %1 exit /b 3\r\necho [00:00:00.000 --^> 00:00:02.000]  a choir of voices under the bridge\r\n", false, false, "\r\n");
        H.setPath (S::kSpeech, "cmd /c \"" + fake.getFullPathName() + "\" {wav}");
       #else
        auto fake = dir.getChildFile ("transcribe.sh");
        fake.replaceWithText ("#!/bin/sh\nsleep 1\ntest -s \"$1\" || exit 3\necho '[00:00:00.000 --> 00:00:02.000]  a choir of voices under the bridge'\n", false, false, "\n");
        fake.setExecutePermission (true);
        H.setPath (S::kSpeech, fake.getFullPathName() + " {wav}");
       #endif
        H.setOn (S::kSpeech, true);
        play (2.0, 0.3f, 0.05f);
        H.listenSpeech();
        // while it transcribes, the audio thread is never held up
        double worst = 0;
        for (int k = 0; k < 40; ++k)
        {
            const auto t0 = juce::Time::getMillisecondCounterHiRes();
            play (512.0 / 48000.0, 0.3f, 0.05f);
            worst = std::max (worst, juce::Time::getMillisecondCounterHiRes() - t0);
            if (k % 4 == 0) tick (0.1, 0.1);
            juce::Thread::sleep (10);
        }
        const bool got = wait ([&] { return wireHas (S::kSpeech, "choir of voices"); }, 8.0);
        check (got && ! wireHas (S::kSpeech, "-->"), "speech: the command's transcript reaches the wire (" + H.source (S::kSpeech).status + ")");
        check (worst < 50, "speech: processing blocks never waited for it (slowest block " + juce::String (worst, 1) + " ms while it ran)");
        H.setPath (S::kSpeech, ""); H.listenSpeech();
        check (H.source (S::kSpeech).error && H.source (S::kSpeech).status.contains ("no command"), "speech: without a command it says so");
        // a real local recogniser, when the machine has one: NS_STT_COMMAND (e.g. "whisper-cli -m model.bin -nt -np -f {wav}", or
        // tools/words/transcribe.py) and NS_STT_WAV (a recording of speech) — played into the input, then transcribed
        if (auto* cmd = std::getenv ("NS_STT_COMMAND"); cmd != nullptr && std::getenv ("NS_STT_WAV") != nullptr)
        {
            juce::AudioFormatManager fm; fm.registerBasicFormats();
            if (auto rd = std::unique_ptr<juce::AudioFormatReader> (fm.createReaderFor (juce::File (std::getenv ("NS_STT_WAV")))))
            {
                juce::AudioBuffer<float> sp (1, (int) rd->lengthInSamples); rd->read (&sp, 0, sp.getNumSamples(), 0, true, false);
                const double ratio = 48000.0 / rd->sampleRate;
                const int n = std::min ((int) (sp.getNumSamples() * ratio), (int) (7.5 * 48000));
                for (int k = 0; k + 512 <= n; k += 512)
                {
                    for (int i = 0; i < 512; ++i) { const float x = sp.getSample (0, std::min (sp.getNumSamples() - 1, (int) ((k + i) / ratio))); b.setSample (0, i, x); b.setSample (1, i, x); }
                    P->processBlock (b, midi);
                }
                H.clearWire(); H.setPath (S::kSpeech, juce::String (cmd)); H.setOn (S::kSpeech, true); H.listenSpeech();
                wait ([&] { return ! H.source (S::kSpeech).busy; }, 120.0);
                std::cout << "         a local recogniser heard: '" << (H.wireItems().empty() ? std::string ("(nothing)") : H.wireItems().back().text) << "' (" << H.source (S::kSpeech).status << ")\n";
                check (! H.wireItems().empty() && H.wireItems().back().source == S::kSpeech, "speech: a real local recogniser's words reach the wire");
                H.setPath (S::kSpeech, "");
            }
        }
        else std::cout << "         (a real recogniser: set NS_STT_COMMAND and NS_STT_WAV)\n";
        H.setOn (S::kSpeech, false);
    }
    // ---- the decoded-text inbox: an outside decoder appends, the hub takes the new lines
    {
        H.clearWire();
        auto inbox = dir.getChildFile ("inbox"); inbox.createDirectory();
        auto all = inbox.getChildFile ("ALL.TXT"); all.replaceWithText ("261203_115945    14.074 Rx FT8    -10  0.1  900 CQ OLD1 AA00\n");
        H.source (S::kInbox).rate = 30; H.setPath (S::kInbox, inbox.getFullPathName()); H.setOn (S::kInbox, true);
        tick (2);
        check (H.wireItems().empty(), "inbox: what was there before it was watched is left alone");
        all.appendText (data.getChildFile ("words/inbox_sample.txt").loadFileAsString());
        tick (3);
        check (wireHas (S::kInbox, "calling distant faint") && wireHas (S::kInbox, "rough seas") && ! wireHas (S::kInbox, "k1abc"), "inbox: new lines reach the wire (ft8 as words, cw / rtty as text, no call signs)");
        H.setOn (S::kInbox, false);
    }
    // ---- the session keeps the sources
    {
        H.source (S::kRss).influence = 0.37f; H.setPath (S::kRss, "https://example.org/feed.xml"); H.amount = 0.9f; H.condition = true; H.panel = 2;
        juce::MemoryBlock mb; P->getStateInformation (mb);
        auto Q = std::make_unique<ns::Processor>(); Q->setStateInformation (mb.getData(), (int) mb.getSize());
        auto& G = Q->wordsHub();
        check (std::abs (G.source (S::kRss).influence - 0.37f) < 1e-4f && G.source (S::kRss).path == "https://example.org/feed.xml" && std::abs (G.amount.load() - 0.9f) < 1e-4f && G.condition && G.panel == 2,
               "the session keeps the sources, their settings and the view");
        H.condition = false; H.panel = 0; H.setPath (S::kRss, "");
    }
    // ---- the personal lexicon from the journal: a sound, an entry, the words move toward it
    {
        H.clearWire();
        // a bright noisy sound for a few seconds, listened to
        for (int k = 0; k < 24; ++k) { play (0.25, 0.25f, -1.0f); tick (0.25); }
        const auto heard = H.heardNow();
        check (heard.valid && heard.mask[ns::words::Bright] && heard.presence > 0.2f, "describe: the sound is measured (" + juce::String (heard.toSpec()) + ")");
        P->setNotes ("zorblax glass shimmer");
        const auto id = P->journalSave();
        tick (0.5);
        const auto pl = H.personal();
        const auto file = juce::File (juce::String (P->brain().folder())).getChildFile ("lexicon-personal.txt");
        check (pl && pl->find ("zorblax") && pl->find ("glass") && file.existsAsFile(), "personal: an entry saved with its sound teaches its words (" + H.lexiconStatus + ")");
        auto xml = juce::XmlDocument::parse (juce::File (juce::String (P->brain().folder())).getChildFile ("journal.xml"));
        bool heardKept = false; juce::String audio;
        if (xml) for (auto* e : xml->getChildWithTagNameIterator ("ENTRY")) if (e->getStringAttribute ("id").getLargeIntValue() == id) if (auto* h = e->getChildByName ("HEARD")) { heardKept = h->getIntAttribute ("valid") == 1 && h->getStringAttribute ("spec").contains ("bright"); audio = h->getStringAttribute ("audio"); }
        check (heardKept && audio.isNotEmpty() && juce::File (juce::String (P->brain().folder())).getChildFile (audio).existsAsFile(),
               "journal: the entry keeps the sound it was written with and a recording of the input (" + audio + ")");
        // the words read with it: 'glass' as learned
        const auto* g = pl ? pl->find ("glass") : nullptr;
        bool bounded = true; if (pl) for (auto& l : pl->words()) { for (float x : l.dAxes) bounded = bounded && std::abs (x) <= 0.5f + 1e-6f; for (float x : l.dEng) bounded = bounded && std::abs (x) <= 0.3f + 1e-6f; }
        check (g && bounded, "personal: the changes stay inside the rule's bounds");
        auto withP = ns::words::compile ("glass", P->wordParams(), H.overlay()), without = ns::words::compile ("glass", P->wordParams());
        check (withP->vec != without->vec && P->story() != nullptr, "personal: the notes and the wire read with the learned meaning");
        // export, reset, import
        auto ex = dir.getChildFile ("my lexicon.txt");
        check (H.exportPersonal (ex) && ex.loadFileAsString().contains ("zorblax"), "personal: exported");
        if (shots != juce::File())
        {
            shots.createDirectory();
            // (the screenshots: a few more entries and sounds, a history of descriptions)
            const char* notes[] = { "a dark drone under the floor, slow", "glass bells, bright and cold", "static hiss and a machine humming" };
            const float w[] = { 0.004f, 0.12f, -1.0f };
            for (int e = 0; e < 3; ++e) { for (int k = 0; k < 12; ++k) { play (0.25, 0.25f, w[e]); tick (0.25); } P->setNotes (notes[e]); P->journalSave(); }
            tick (0.5);
            for (int k = 0; k < 90; ++k) { play (0.25, 0.25f, k < 30 ? 0.01f : k < 60 ? 0.09f : -1.0f); tick (0.25); }
            H.pushWire (S::kRss, "Storm over the harbour & the bells ring. A dark storm rolled in: thunder, rain on the glass.");
            H.pushWire (S::kNws, "another potent area of low pressure brings precipitation and gusty winds tonight into monday.");
            H.pushWire (S::kSame, "tornado: a violent turning storm, roaring wind, debris, danger. an alarm, danger, now, a machine voice, brief.");
            H.pushWire (S::kInbox, "calling distant faint. heard, parting clear, strong. cq cq test wind and rain tonight k");
            H.source (S::kRss).on = true; H.source (S::kRss).status = "3 new items"; H.source (S::kNws).on = true; H.source (S::kNws).status = "nws lwx discussion";
            H.source (S::kSame).on = true; H.source (S::kSame).status = "listening to the weather radio   1 decoded";
            H.source (S::kInbox).on = true; H.source (S::kInbox).status = "watching inbox/ (1 files)";
            H.readAlong = true; H.wpm = 90; play (2.0, 0.25f, 0.05f); tick (0.5);
            for (int m = 1; m <= 3; ++m)
            {
                H.panel = m;
                static const char* names[] = { "", "page3-describe.png", "page3-sources.png", "page3-lexicon.png" };
                const auto f = shots.getChildFile (names[m]);
                check (ns::Editor::snapshot (*P, 3, f), "screenshot " + f.getFileName());
            }
            H.panel = 0;
            for (auto k : { S::kRss, S::kNws, S::kSame, S::kInbox }) H.source (k).on = false;
        }
        H.resetPersonal();
        check (H.personal()->empty() && ! file.existsAsFile() && H.overlay() == nullptr
                   && ns::words::compile ("glass", P->wordParams(), H.overlay())->vec == without->vec, "personal: reset: back to the built-in vocabulary, the file gone");
        P->setNotes ("glass, a new entry after the reset"); P->journalSave();
        // (the relearn runs on a background thread: wait for it, with a deadline, instead of a fixed half second —
        //  under load it took longer and the check read the lexicon too early)
        const bool learned = wait ([&] { return H.personal() && H.personal()->find ("glass"); }, 8.0);
        check (learned && ! H.personal()->find ("zorblax"), "personal: after a reset only newer entries teach (glass learned: " + juce::String (learned ? "yes" : "no")
               + ", zorblax kept: " + juce::String (H.personal() && H.personal()->find ("zorblax") ? "yes" : "no") + "; " + H.lexiconStatus + ")");
        juce::String err;
        check (H.importPersonal (ex, err) && H.personal()->find ("zorblax") && ! H.learning(), "personal: imported back (learning pauses so the journal does not replace it)");
        H.learnFromWholeJournal();
        check (H.learning() && H.personal()->find ("zorblax"), "personal: learning from the whole journal again");
        H.resetPersonal(); H.learnFromWholeJournal(); H.resetPersonal();
    }
    // ---- describe
    {
        for (int k = 0; k < 12; ++k) { play (0.25, 0.25f, 0.02f); tick (0.25); }
        const auto& d = H.description();
        check (d.valid && d.words.size() == 8 && d.confidence > 0 && d.bmu >= 0 && H.history().items.size() >= 3,
               "describe: '" + juce::String (d.line) + "' (confidence " + juce::String (d.confidence, 2) + ", node " + juce::String (d.bmu) + ", " + juce::String ((int) H.history().items.size()) + " in the history)");
    }
    dir.deleteRecursively();
}
