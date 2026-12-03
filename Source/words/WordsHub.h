#pragma once
// (1.3 words) the words hub: outside text into the words, the personal lexicon, describe mode. One per processor.
//
//   message thread (a 5 Hz timer): the sources are polled, their text queued and moved into the wire at each source's
//     rate, the wire compiled and handed to the audio thread (the notes' spin-lock pattern); the telemetry is listened to
//     and described once a second; the personal lexicon is relearned from the journal and reloaded when another
//     instance wrote it.
//   background threads (a small pool): RSS fetches (weather::net::get, the same polite user agent) and the
//     speech-to-text command. Nothing here blocks the audio thread.
//   audio thread: applyAudio() — the wire's offsets and (when allowed) choices onto the values the instrument plays, no
//     allocation, no locks (a try-lock to pick up a new wire).
//
// Sources: text files (a file or a folder, watched), RSS / Atom feeds (URLs or saved files), the NWS Area Forecast
// Discussion (from the weather service), SAME headers (from the weather radio's decoder), journal entries, speech (a
// local command the user sets, e.g. whisper.cpp — nothing is built in and nothing goes to the cloud), and the decoded-
// text inbox (a folder an outside decoder writes into: WSJT-X, fldigi …; neurosonde decodes no CW / FT8 / RTTY itself).
#include "../Plugin.h"
#include "TextSources.h"
#include "Personal.h"
#include "Describe.h"
#include <map>
#include <set>

namespace ns
{
class WordsHub : private juce::Timer
{
public:
    using WireItem = words::sources::WireItem;
    static constexpr int kKinds = words::sources::kKinds;

    struct Source
    {
        // settings (kept with the session)
        bool on = false; float influence = 0.6f, rate = 2.0f; juce::String path;
        // state (message thread)
        juce::String status = "off"; int items = 0; juce::String last; bool error = false, busy = false;
        std::deque<std::string> pending; double nextDue = 0, nextPoll = 0;
        std::map<juce::String, juce::int64> offsets;   // file -> bytes taken (text files, inbox)
        std::set<std::string> seen;                    // feed items / alerts already taken
        juce::String productId;                        // the forecast discussion last taken
        int journalNext = 0; juce::String watching;    // (the path the offsets belong to)
    };

    explicit WordsHub (Processor& p) : proc (p)
    {
        reader.prepare (proc.wordParams().size());
        src[words::sources::kSpeech].rate = 0;   // (speech: only when asked, until a rate is set)
        src[words::sources::kSame].influence = 0.8f;
        loadPersonal();
        startTimerHz (5);
    }
    ~WordsHub() override
    {
        alive->store (false);
        stopTimer();
        quitting = true;
        pool.removeAllJobs (true, 20000);
    }

    // ---- settings -------------------------------------------------------------------------------------------------
    Source& source (int k) { return src[(size_t) juce::jlimit (0, kKinds - 1, k)]; }
    std::atomic<float> amount { 0.6f }, wpm { 140.0f }, window { 12.0f }, hold { 30.0f };
    std::atomic<bool> readAlong { true }, choices { false };
    std::atomic<bool> condition { false };   // the wire's text joins the notes in the network's condition vector (FiLM) and star names
    std::atomic<bool> usePersonal { true };  // the words read with the personal lexicon
    int panel = 0;                   // the notes page's view: 0 notes, 1 describe, 2 sources, 3 lexicon
    int maxWireWords = 240; double keepMinutes = 30;

    void setOn (int k, bool on)
    {
        auto& s = source (k); if (s.on == on) return;
        s.on = on; s.error = false; s.nextPoll = 0; s.nextDue = 0;
        if (! on) { s.pending.clear(); s.status = "off"; }
        else { s.watching = {}; s.offsets.clear(); }
    }
    void setPath (int k, const juce::String& path) { auto& s = source (k); s.path = path.trim(); s.watching = {}; s.offsets.clear(); s.seen.clear(); s.productId = {}; s.nextPoll = 0; s.error = false; }
    /** the inbox folder used when none is set */
    juce::File defaultInbox() const { return brainFolder().getChildFile ("inbox"); }

    // ---- the wire -----------------------------------------------------------------------------------------------------
    const std::deque<WireItem>& wireItems() const { return wire; }
    std::shared_ptr<const words::Compiled> wireStory() const { return wireUi; }
    /** the reading position in the wire's words (< 0: the whole wire), how much of it plays now (fades after the end) */
    double wirePosition() const { return wirePos.load(); }
    float wireFade() const { return wireFadeNow.load(); }
    float wireAxis (int a) const { return juce::isPositiveAndBelow (a, words::kAxes) ? wireAxes[(size_t) a].load() : 0.0f; }
    /** an item into the wire now (what every source does when its turn comes; tests use it too) */
    void pushWire (int kind, const std::string& text)
    {
        const auto t = words::sources::clean (text, false, 2000);
        if (t.empty()) return;
        auto& s = source (kind);
        WireItem it; it.source = kind; it.text = t; it.time = clock; it.weight = s.influence;
        wire.push_back (it); wireTokens.push_back ((int) words::tokenize (t).size());
        ++s.items; s.last = juce::String::fromUTF8 (t.c_str()).substring (0, 160);
        trimWire(); rebuildWire();
    }
    void clearWire() { for (int n : wireTokens) firstAbs += n; wire.clear(); wireTokens.clear(); rebuildWire(); }

    /** the notes as the network hears them: with the wire's newest 80 words when "condition the network" is on (any thread) */
    std::string networkText (const juce::String& notes) const
    {
        std::string t = notes.toStdString();
        if (! condition.load()) return t;
        const std::lock_guard<std::mutex> l (lexLock);
        return netWire.empty() ? t : t + (t.empty() ? "" : "\n") + netWire;
    }

    // ---- polling (the timer; tests call tick() directly) ----------------------------------------------------------------
    void tick (double now)
    {
        clock = now;
        takeResults();
        for (int k = 0; k < kKinds; ++k) if (src[(size_t) k].on && now >= src[(size_t) k].nextPoll) poll (k, now);
        feed (now);
        // old items leave the wire
        bool changed = false;
        while (! wire.empty() && now - wire.front().time > keepMinutes * 60.0) { firstAbs += wireTokens.front(); wire.pop_front(); wireTokens.pop_front(); changed = true; }
        if (changed) rebuildWire();
        if (condition && conditionDirty && now - conditionSent > 5.0) { proc.instance().setNotes (networkText (proc.notes)); conditionDirty = false; conditionSent = now; }
        if (now - lastListen >= 0.2) { listen (now - lastListen); lastListen = now; }
        if (now - lastDescribe >= 1.0) { describeNow (now); lastDescribe = now; }
        if (relearnPending.exchange (false)) relearnNow();
        if (now - lastLexCheck >= 2.0) { lastLexCheck = now; checkPersonalFile(); }
    }
    double now() const { return juce::Time::getMillisecondCounterHiRes() * 0.001; }

    // ---- speech --------------------------------------------------------------------------------------------------------
    double speechSeconds = 8.0;   // (the input ring holds the last 8 s)
    void listenSpeech()
    {
        auto& S = source (words::sources::kSpeech);
        if (S.busy) return;
        const juce::String cmd = S.path.trim();
        if (cmd.isEmpty()) { S.status = "no command set: 'set...' a local speech-to-text command (see the readme)"; S.error = true; return; }
        juce::AudioBuffer<float> buf;
        const double rate = proc.inRing.sampleRate();
        const int got = proc.inRing.copyLast ((int) (speechSeconds * rate), buf);
        if (got < (int) (0.5 * rate)) { S.status = "nothing heard yet"; return; }
        float peak = 0; for (int c = 0; c < buf.getNumChannels(); ++c) peak = std::max (peak, buf.getMagnitude (c, 0, got));
        if (peak < 0.003f) { S.status = "silence: nothing to transcribe"; return; }
        // mono at 16 kHz (what speech models take), 16 bit, to a temporary file that is deleted after
        const int outN = (int) std::floor (got * 16000.0 / rate);
        juce::AudioBuffer<float> mono (1, std::max (1, outN));
        {
            std::vector<float> m ((size_t) got);
            for (int i = 0; i < got; ++i) m[(size_t) i] = 0.5f * (buf.getSample (0, i) + buf.getSample (buf.getNumChannels() > 1 ? 1 : 0, i));
            // (a gentle low-pass before taking every rate/16000th sample: a 4-tap moving average at 48 kHz)
            const double ratio = rate / 16000.0; const int taps = std::max (1, (int) std::round (ratio));
            for (int i = 0; i < outN; ++i)
            {
                const int c0 = (int) (i * ratio); float s = 0; int n = 0;
                for (int t = 0; t < taps && c0 + t < got; ++t) { s += m[(size_t) (c0 + t)]; ++n; }
                mono.setSample (0, i, juce::jlimit (-1.0f, 1.0f, n ? s / (float) n : 0.0f));
            }
        }
        auto wav = juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("neurosonde-listen", ".wav");
        {
            std::unique_ptr<juce::OutputStream> os = std::make_unique<juce::FileOutputStream> (wav);
            juce::WavAudioFormat fmt;
            auto w = fmt.createWriterFor (os, juce::AudioFormatWriterOptions().withSampleRate (16000).withNumChannels (1).withBitsPerSample (16));
            if (! w) { S.status = "could not write the recording"; S.error = true; return; }
            w->writeFromAudioSampleBuffer (mono, 0, mono.getNumSamples());
        }
        S.busy = true; S.status = "transcribing " + juce::String (got / rate, 1) + " s ..."; S.error = false;
        pool.addJob ([this, cmd, wav]
        {
            juce::String err; const auto text = runCommand (cmd, wav, err);
            wav.deleteFile();
            post (words::sources::kSpeech, text.isEmpty() ? std::vector<std::string> {} : std::vector<std::string> { text.toStdString() },
                  err.isNotEmpty() ? err : text.isEmpty() ? juce::String ("heard no words") : juce::String ("transcribed"), err.isNotEmpty(), true);
        });
    }
    /** run a speech-to-text command on a WAV: {wav} in the command is the file (else it goes last); its standard output
        is the transcript (whisper.cpp's "[00:00.000 --> 00:02.000]" timings are taken out) */
    static juce::String runCommand (const juce::String& command, const juce::File& wav, juce::String& err, int timeoutMs = 120000, const std::atomic<bool>* quit = nullptr)
    {
        juce::StringArray args; args.addTokens (command, " ", "\"'"); args.removeEmptyStrings();
        for (auto& a : args) { a = a.unquoted(); if (a.startsWith ("~/")) a = juce::File::getSpecialLocation (juce::File::userHomeDirectory).getFullPathName() + a.substring (1); }
        bool placed = false;
        for (auto& a : args) if (a.contains ("{wav}")) { a = a.replace ("{wav}", wav.getFullPathName()); placed = true; }
        if (! placed) args.add (wav.getFullPathName());
        if (args.isEmpty()) { err = "empty command"; return {}; }
        juce::ChildProcess cp;
        if (! cp.start (args, juce::ChildProcess::wantStdOut)) { err = "could not start '" + args[0] + "'"; return {}; }
        juce::String out;
        const auto t0 = juce::Time::getMillisecondCounter();
        while (cp.isRunning())
        {
            if ((quit && quit->load()) || (int) (juce::Time::getMillisecondCounter() - t0) > timeoutMs) { cp.kill(); err = quit && quit->load() ? "stopped" : "timed out"; return {}; }
            char b[4096]; const int n = cp.readProcessOutput (b, sizeof b);
            if (n > 0) out += juce::String::fromUTF8 (b, n); else juce::Thread::sleep (20);
        }
        out += cp.readAllProcessOutput();
        if (cp.getExitCode() != 0 && out.trim().isEmpty()) { err = "the command failed (exit " + juce::String ((int) cp.getExitCode()) + ")"; return {}; }
        juce::StringArray lines; lines.addLines (out);
        juce::String text;
        for (auto l : lines)
        {
            l = l.trim();
            if (l.startsWithChar ('[') && l.contains ("-->")) l = l.fromFirstOccurrenceOf ("]", false, false).trim();
            if (l.isEmpty() || l.startsWith ("whisper_") || l.startsWith ("main:") || l.startsWith ("system_info")) continue;
            text << (text.isEmpty() ? "" : " ") << l;
        }
        return text.trim();
    }

    // ---- the personal lexicon -----------------------------------------------------------------------------------------
    std::shared_ptr<const words::personal::PersonalLexicon> personal() const { const std::lock_guard<std::mutex> l (lexLock); return lex; }
    /** the personal lexicon as the words should read it (null: the built-in vocabulary); any thread (a host may restore a
        session off the message thread), kept alive by the caller while it compiles */
    std::shared_ptr<const words::MeaningOverlay> overlayRef() const
    {
        const std::lock_guard<std::mutex> l (lexLock);
        return usePersonal.load() && lex && ! lex->empty() ? std::static_pointer_cast<const words::MeaningOverlay> (lex) : nullptr;
    }
    /** (message thread) the same, as a plain pointer */
    const words::MeaningOverlay* overlay() const { return overlayRef().get(); }
    bool learning() const { return learnOn; }
    juce::String lexiconStatus;
    juce::File personalFile() const { return brainFolder().getChildFile ("lexicon-personal.txt"); }
    juce::File personalCfg() const { return brainFolder().getChildFile ("lexicon-personal.cfg"); }
    /** relearn from the journal (entries newer than the last reset), write the file, read the words again */
    void relearnNow()
    {
        if (! learnOn) { lexiconStatus = "learning paused: the vocabulary is kept as it is"; return; }
        std::vector<words::personal::Use> uses;
        for (auto& e : readJournal()) if (e.id >= resetAfter) uses.push_back (std::move (e));   // (resetAfter: the first id that counts)
        auto P = std::make_shared<words::personal::PersonalLexicon> (words::personal::PersonalLexicon::learn (uses));
        {
            juce::InterProcessLock ipl ("neurosonde-lexicon"); const juce::InterProcessLock::ScopedLockType l (ipl);
            if (P->empty()) personalFile().deleteFile(); else personalFile().replaceWithText (juce::String::fromUTF8 (P->toText().c_str()), false, false, "\n");
        }
        lexiconStatus = juce::String (P->size()) + " words learned from " + juce::String (P->entriesUsed) + " entries"
                      + (P->entriesWithout > 0 ? " (" + juce::String (P->entriesWithout) + " without a sound)" : juce::String());
        setPersonal (P);
    }
    /** back to the built-in vocabulary: what was learned is forgotten; entries written after this teach again */
    void resetPersonal()
    {
        // the first id that counts: past every entry there is now (a new entry's id is always past the newest one, and is
        // its save time in ms otherwise: one saved in the same millisecond as the reset used to be taken for older)
        juce::int64 newest = 0; for (auto& e : readJournal()) newest = std::max (newest, (juce::int64) e.id);
        resetAfter = std::max (newest + 1, (juce::int64) juce::Time::currentTimeMillis());
        { juce::InterProcessLock ipl ("neurosonde-lexicon"); const juce::InterProcessLock::ScopedLockType l (ipl); personalFile().deleteFile(); }
        saveCfg();
        lexiconStatus = "reset: the built-in vocabulary (entries written from now on teach it again)";
        setPersonal (std::make_shared<words::personal::PersonalLexicon>());
    }
    /** learn from the whole journal again (undoes a reset) */
    void learnFromWholeJournal() { resetAfter = 0; learnOn = true; saveCfg(); relearnNow(); }
    void setLearning (bool on) { learnOn = on; saveCfg(); if (on) relearnNow(); else lexiconStatus = "learning paused: the vocabulary is kept as it is"; }
    bool exportPersonal (const juce::File& f) const { const auto P = personal(); return P && f.replaceWithText (juce::String::fromUTF8 (P->toText().c_str()), false, false, "\n"); }
    /** an exported lexicon becomes this one; learning pauses (so the journal does not replace it at the next save) */
    bool importPersonal (const juce::File& f, juce::String& err)
    {
        words::personal::PersonalLexicon P; std::string e;
        if (! words::personal::PersonalLexicon::fromText (f.loadFileAsString().toStdString(), P, &e)) { err = juce::String (e); return false; }
        err = juce::String (e);
        { juce::InterProcessLock ipl ("neurosonde-lexicon"); const juce::InterProcessLock::ScopedLockType l (ipl); personalFile().replaceWithText (juce::String::fromUTF8 (P.toText().c_str()), false, false, "\n"); }
        learnOn = false; saveCfg();
        lexiconStatus = "imported " + juce::String (P.size()) + " words: learning paused ('keep learning' learns from the journal again, replacing them)";
        setPersonal (std::make_shared<words::personal::PersonalLexicon> (std::move (P)));
        return true;
    }
    /** the journal changed (an entry saved, overwritten or deleted): relearn at the next tick */
    void journalChanged() { relearnPending = true; }

    // ---- describe -----------------------------------------------------------------------------------------------------
    const words::describe::Description& description() const { return desc; }
    const words::describe::History& history() const { return hist; }
    words::personal::Heard heardNow() const { return listener.heard(); }
    /** the words written while the map node was active (the star names), its neighbours' too */
    std::vector<std::pair<std::string, float>> nodeWords (int node, int n = 3) { return node >= 0 ? proc.brain().starWords (node, n) : std::vector<std::pair<std::string, float>> {}; }
    std::vector<int> wordNodes;   // the map nodes whose star names include one of the closest words
    /** one look at the telemetry (the timer does it 5 times a second; tests call it) */
    void listen (double dt)
    {
        const auto t = proc.instance().telemetry();
        words::describe::Frame f;
        static_assert (words::describe::kLatent == kZ && words::describe::kMelBands == kMel, "describe: the latent / mel sizes");
        std::copy (t.z, t.z + kZ, f.z); std::copy (t.mel, t.mel + kMel, f.mel);
        f.centroidHz = t.synCentroid; f.loudDb = t.synLoud; f.flatness = t.synFlat; f.flux = t.synFlux; f.voicing = t.synVoicing; f.f0 = t.synF0;
        f.presence = juce::jlimit (0.0f, 1.0f, (t.synLoud + 60.0f) / 30.0f) * (t.hop > 0 ? 1.0f : 0.0f);
        f.surprise = t.surprise; f.bmu = t.bmu; f.inputBmu = t.inputBmu;
        for (int k = 0; k < Synth::kLayers && k < 4; ++k)
        {
            const int on = proc.paramIndex (Processor::lid (k, "on")), md = proc.paramIndex (Processor::lid (k, "mode")), lv = proc.paramIndex (Processor::lid (k, "level"));
            if (on < 0 || md < 0 || lv < 0 || proc.effectiveValue (on) < 0.5f) continue;
            const int steps = std::max (2, proc.sceneEngine().params()[(size_t) md].steps);
            const int e = words::modeEngine ((int) std::lround (proc.effectiveValue (md) * (steps - 1)));
            if (e < 0) continue;
            auto* lp = proc.apvts.getParameter (Processor::lid (k, "level"));
            const float level = lp != nullptr ? lp->convertFrom0to1 (proc.effectiveValue (lv)) : 1.0f;
            f.engines[(size_t) e] += std::max (0.0f, level) * std::max (0.05f, t.weights[k]);
        }
        if (t.bmu >= 0)
        {
            const Snapshot& S = proc.brain().acquireUi();
            if ((size_t) (t.bmu + 1) * kZ <= S.som.w.size()) { double d = 0; for (int j = 0; j < kZ; ++j) { const double e = t.z[j] - S.som.w[(size_t) t.bmu * kZ + j]; d += e * e; } f.qErr = (float) std::sqrt (d); }
            proc.brain().releaseUi();
        }
        listener.push (f, dt);
    }
    void describeNow (double now)
    {
        const auto h = listener.heard();
        auto P = usePersonal ? personal() : nullptr;
        desc = words::describe::describe (h, listener.z, listener.bmu, listener.inputBmu, listener.qErr, P.get());
        hist.add (desc, now);
        // where on the map the user wrote these words
        wordNodes.clear();
        if (desc.valid && ! desc.words.empty())
            for (int n = 0; n < kSom * kSom && wordNodes.size() < 12; ++n)
                for (auto& [w, s] : proc.brain().starWords (n, 4))
                {
                    auto it = keyCache.find (w);
                    if (it == keyCache.end()) { if (keyCache.size() > 4096) keyCache.clear(); it = keyCache.emplace (w, words::personal::keyFor (w)).first; }
                    bool hit = false;
                    for (size_t i = 0; i < desc.words.size() && i < 4; ++i) if (it->second == desc.words[i].first) hit = true;
                    if (hit) { wordNodes.push_back (n); break; }
                }
    }
    /** the sound now, for a journal entry (and a 4 s recording of the input beside the journal, when there is sound) */
    std::unique_ptr<juce::XmlElement> heardXml (juce::int64 entryId)
    {
        auto x = std::make_unique<juce::XmlElement> ("HEARD");
        const auto h = listener.heard();
        x->setAttribute ("v", 1); x->setAttribute ("presence", (double) h.presence); x->setAttribute ("bmu", h.bmu);
        x->setAttribute ("valid", h.valid ? 1 : 0);
        x->setAttribute ("spec", juce::String (h.toSpec()));
        auto f = brainFolder().getChildFile ("journal").getChildFile (juce::String (entryId) + ".flac");
        f.deleteFile();   // (an overwritten entry takes the sound of now, or none)
        if (auto loop = proc.inRing.takeLoop (Processor::kSnapLoopSeconds))
        {
            f.getParentDirectory().createDirectory();
            if (writeFlac (*loop, f)) x->setAttribute ("audio", "journal/" + f.getFileName());
        }
        if (proc.lastCapture.existsAsFile() && juce::Time::getCurrentTime() - proc.lastCapture.getLastModificationTime() < juce::RelativeTime::minutes (30))
            x->setAttribute ("capture", proc.lastCapture.getFullPathName());
        return x;
    }

    // ---- the audio thread ---------------------------------------------------------------------------------------------
    void applyAudio (float* work, int nParams, int numSamples, double sampleRate)
    {
        if (const int v = wireVersion.load(); v != wireSeen)
        {
            const juce::SpinLock::ScopedTryLockType l (wireLock);
            if (l.isLocked() && ! wireKeep.empty()) { wireLive = wireKeep.back(); wireInUse.store (wireLive.get()); wireSeen = v; }
        }
        words::sources::WireSettings s;
        s.amount = amount.load(); s.readAlong = readAlong.load(); s.wpm = wpm.load(); s.window = window.load(); s.choices = choices.load(); s.holdSeconds = hold.load();
        const auto* w = wireLive.get();
        reader.process (w ? w->c.get() : nullptr, w ? w->firstAbs : 0, numSamples / std::max (1.0, sampleRate), s);
        for (int a = 0; a < words::kAxes; ++a) wireAxes[(size_t) a].store (reader.axes[a]);
        wirePos.store (reader.position); wireFadeNow.store (reader.fade);
        if (reader.fade <= 0.0f || w == nullptr) return;
        const auto* skip = proc.wordSkipMask();
        const auto& meta = proc.sceneEngine().params();
        const int n = std::min ({ nParams, (int) reader.off.size(), (int) meta.size() });
        for (int i = 0; i < n; ++i)
        {
            if (skip && (size_t) i < skip->size() && (*skip)[(size_t) i]) continue;
            if (reader.choice[(size_t) i] >= 0 && meta[(size_t) i].steps > 1) work[i] = juce::jlimit (0.0f, 1.0f, (float) reader.choice[(size_t) i] / (float) (meta[(size_t) i].steps - 1));
            else if (reader.off[(size_t) i] != 0.0f) work[i] = juce::jlimit (0.0f, 1.0f, work[i] + reader.off[(size_t) i]);
        }
    }

    // ---- the session --------------------------------------------------------------------------------------------------
    std::unique_ptr<juce::XmlElement> toXml() const
    {
        auto x = std::make_unique<juce::XmlElement> ("WORDS13");
        x->setAttribute ("amount", (double) amount.load()); x->setAttribute ("along", readAlong.load() ? 1 : 0); x->setAttribute ("wpm", (double) wpm.load());
        x->setAttribute ("window", (double) window.load()); x->setAttribute ("hold", (double) hold.load()); x->setAttribute ("choices", choices.load() ? 1 : 0);
        x->setAttribute ("condition", condition ? 1 : 0); x->setAttribute ("personal", usePersonal ? 1 : 0); x->setAttribute ("panel", panel);
        for (int k = 0; k < kKinds; ++k)
        {
            auto* e = x->createNewChildElement ("SOURCE"); const auto& s = src[(size_t) k];
            e->setAttribute ("kind", words::sources::kindTag (k)); e->setAttribute ("on", s.on ? 1 : 0);
            e->setAttribute ("influence", (double) s.influence); e->setAttribute ("rate", (double) s.rate); e->setAttribute ("path", s.path);
        }
        return x;
    }
    void fromXml (const juce::XmlElement& x)
    {
        // (a host may restore a session off the message thread: the sources' state belongs to the message thread)
        if (auto* mm = juce::MessageManager::getInstanceWithoutCreating(); mm != nullptr && ! mm->isThisTheMessageThread())
        {
            auto copy = std::make_shared<juce::XmlElement> (x); auto flag = alive;
            juce::MessageManager::callAsync ([this, copy, flag] { if (flag->load()) fromXml (*copy); });
            return;
        }
        amount = (float) x.getDoubleAttribute ("amount", 0.6); readAlong = x.getIntAttribute ("along", 1) != 0; wpm = (float) x.getDoubleAttribute ("wpm", 140);
        window = (float) x.getDoubleAttribute ("window", 12); hold = (float) x.getDoubleAttribute ("hold", 30); choices = x.getIntAttribute ("choices", 0) != 0;
        condition = x.getIntAttribute ("condition", 0) != 0; usePersonal = x.getIntAttribute ("personal", 1) != 0; panel = juce::jlimit (0, 3, x.getIntAttribute ("panel", 0));
        for (auto* e : x.getChildWithTagNameIterator ("SOURCE"))
            for (int k = 0; k < kKinds; ++k)
                if (e->getStringAttribute ("kind") == words::sources::kindTag (k))
                {
                    auto& s = src[(size_t) k];
                    s.influence = (float) juce::jlimit (0.0, 1.0, e->getDoubleAttribute ("influence", s.influence));
                    s.rate = (float) juce::jlimit (0.0, 30.0, e->getDoubleAttribute ("rate", s.rate));
                    setPath (k, e->getStringAttribute ("path"));
                    setOn (k, e->getIntAttribute ("on") != 0);
                }
        proc.setNotes (proc.notes);   // (the personal lexicon on or off, the network's text)
    }

    /** rebuild the wire's story (message thread) — also when the personal lexicon changed */
    void rebuildWire()
    {
        auto story = std::make_shared<WireStory>();
        story->c = words::sources::compileWire (words::sources::joinWire (wire), proc.wordParams(), overlay());
        story->firstAbs = firstAbs;
        wireUi = story->c;
        {
            const juce::SpinLock::ScopedLockType l (wireLock);
            wireKeep.push_back (story);
            while (wireKeep.size() > 6 && wireKeep.front().get() != wireInUse.load()) wireKeep.pop_front();
        }
        wireVersion.fetch_add (1);
        conditionDirty = true;
        {   // the newest 80 words, for the network's condition (read from any thread by networkText)
            std::string w; int words = 0;
            for (auto it = wire.rbegin(); it != wire.rend() && words < 80; ++it) { w = it->text + (w.empty() ? "" : "\n") + w; words += (int) std::count (it->text.begin(), it->text.end(), ' ') + 1; }
            const std::lock_guard<std::mutex> l (lexLock); netWire = std::move (w);
        }
    }

private:
    friend class Processor;
    Processor& proc;
    std::array<Source, kKinds> src;
    double clock = 0, lastListen = 0, lastDescribe = 0, lastLexCheck = 0, conditionSent = -100;
    bool conditionDirty = false;
    std::atomic<bool> quitting { false }, relearnPending { false };
    juce::ThreadPool pool { juce::ThreadPoolOptions().withNumberOfThreads (2).withThreadName ("Neurosonde words") };

    // the wire (message thread) and its handover
    std::deque<WireItem> wire; std::deque<int> wireTokens; int64_t firstAbs = 0;
    struct WireStory { std::shared_ptr<const words::Compiled> c; int64_t firstAbs = 0; };
    std::shared_ptr<const words::Compiled> wireUi;
    juce::SpinLock wireLock; std::deque<std::shared_ptr<const WireStory>> wireKeep; std::atomic<int> wireVersion { 0 }; int wireSeen = -1;
    std::atomic<const WireStory*> wireInUse { nullptr }; std::shared_ptr<const WireStory> wireLive;   // (audio thread)
    words::sources::WireReader reader;                                                                // (audio thread)
    std::array<std::atomic<float>, words::kAxes> wireAxes {}; std::atomic<double> wirePos { -1.0 }; std::atomic<float> wireFadeNow { 0.0f };

    // the personal lexicon (shared through a file next to the brain)
    std::shared_ptr<const words::personal::PersonalLexicon> lex = std::make_shared<words::personal::PersonalLexicon>();
    mutable std::mutex lexLock; std::string netWire;   // (lex and netWire: read from any thread)
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>> (true);
    bool learnOn = true; juce::int64 resetAfter = 0; juce::Time lexTime;

    // describe
    words::describe::Listener listener; words::describe::Description desc; words::describe::History hist;
    std::unordered_map<std::string, std::string> keyCache;   // star names -> lexicon keys

    // background results
    std::mutex resultLock;
    struct Result { int kind; std::vector<std::string> texts; juce::String status; bool error = false, done = false, immediate = false; std::set<std::string> seen; };
    std::vector<Result> results;

    juce::File brainFolder() const { return juce::File (juce::String (proc.brain().folder())); }
    void timerCallback() override { tick (now()); }

    void post (int kind, std::vector<std::string> texts, const juce::String& status, bool error, bool immediate = false)
    {
        const std::lock_guard<std::mutex> l (resultLock);
        results.push_back ({ kind, std::move (texts), status, error, true, immediate });
    }
    void takeResults()
    {
        std::vector<Result> r;
        { const std::lock_guard<std::mutex> l (resultLock); r.swap (results); }
        for (auto& x : r)
        {
            auto& s = source (x.kind);
            if (x.done) s.busy = false;
            s.seen.insert (x.seen.begin(), x.seen.end());
            if (x.status.isNotEmpty()) s.status = x.status;
            s.error = x.error;
            if (! s.on && x.kind != words::sources::kSpeech) continue;
            for (auto& t : x.texts) { if (x.immediate) pushWire (x.kind, t); else enqueue (x.kind, t); }
        }
    }
    void enqueue (int kind, const std::string& text, int maxWords = 40)
    {
        auto& s = source (kind);
        for (auto& c : words::sources::chunks (text, maxWords)) { s.pending.push_back (c); while (s.pending.size() > 64) s.pending.pop_front(); }
    }
    /** each source's queue into the wire at its rate */
    void feed (double now)
    {
        for (int k = 0; k < kKinds; ++k)
        {
            auto& s = src[(size_t) k];
            if (! s.on || s.pending.empty()) continue;
            if (k == words::sources::kSame || k == words::sources::kSpeech || now >= s.nextDue)
            {
                const auto t = s.pending.front(); s.pending.pop_front();
                pushWire (k, t);
                s.nextDue = now + 60.0 / std::max (0.1f, s.rate);
            }
        }
    }
    void trimWire()
    {
        int total = 0; for (int n : wireTokens) total += n;
        while (wire.size() > 1 && total > maxWireWords) { total -= wireTokens.front(); firstAbs += wireTokens.front(); wire.pop_front(); wireTokens.pop_front(); }
    }

    // ---- each source's poll ---------------------------------------------------------------------------------------------
    void poll (int k, double now)
    {
        using namespace words::sources;
        auto& s = src[(size_t) k];
        switch (k)
        {
            case kFile:    s.nextPoll = now + 2.0; pollFiles (s, false); break;
            case kInbox:   s.nextPoll = now + 1.0; pollFiles (s, true); break;
            case kRss:     s.nextPoll = now + 15 * 60.0; pollFeeds (s); break;
            case kNws:     s.nextPoll = now + 10.0; pollNws (s); break;
            case kSame:    s.nextPoll = now + 1.0; pollSame (s); break;
            case kJournal: s.nextPoll = now + 60.0 / std::max (0.1f, s.rate); pollJournal (s); break;
            case kSpeech:
                s.nextPoll = now + (s.rate > 0.01f ? 60.0 / s.rate : 1e9);
                if (s.rate > 0.01f) listenSpeech();
                else if (! s.busy && ! s.error) s.status = s.path.isEmpty() ? juce::String ("set a local speech-to-text command") : juce::String ("ready: 'listen' transcribes the last 8 s");
                break;
            default: break;
        }
    }
    /** text files (whole, then what is appended) and the inbox (only what is appended, line by line) */
    void pollFiles (Source& s, bool inbox)
    {
        juce::File where = s.path.isNotEmpty() ? juce::File (s.path.startsWith ("~/") ? juce::File::getSpecialLocation (juce::File::userHomeDirectory).getFullPathName() + s.path.substring (1) : s.path)
                                               : inbox ? defaultInbox() : juce::File();
        if (where == juce::File()) { s.status = "choose a file or a folder ('set...')"; return; }
        if (inbox && ! where.exists() && s.path.isEmpty()) where.createDirectory();
        if (! where.exists()) { s.status = "not found: " + where.getFullPathName(); s.error = true; return; }
        const bool fresh = s.watching != where.getFullPathName();
        if (fresh) { s.watching = where.getFullPathName(); s.offsets.clear(); }
        juce::Array<juce::File> files;
        if (where.isDirectory()) files = where.findChildFiles (juce::File::findFiles, false, "*.txt;*.log;*.md;*.TXT");
        else files.add (where);
        files.sort();
        int newText = 0; std::string merged;
        for (auto& f : files)
        {
            const auto size = f.getSize();
            auto it = s.offsets.find (f.getFullPathName());
            if (it == s.offsets.end())
            {
                // the inbox starts at the end of what is already there (a decoder's log can be years long); text files are read whole
                it = s.offsets.emplace (f.getFullPathName(), inbox && fresh ? size : 0).first;
            }
            juce::int64 from = it->second;
            if (size < from) from = 0;   // (rewritten)
            if (size == from) continue;
            const juce::int64 maxRead = 256 * 1024;
            if (size - from > maxRead) from = size - maxRead;
            juce::FileInputStream in (f);
            if (! in.openedOk()) continue;
            in.setPosition (from);
            juce::MemoryBlock mb; in.readIntoMemoryBlock (mb, (int) (size - from));   // (at most 256 kB)
            std::string text ((const char*) mb.getData(), mb.getSize());
            // only whole lines (the rest waits for its line end)
            if (inbox) { const auto nl = text.rfind ('\n'); if (nl == std::string::npos) continue; text.resize (nl + 1); }
            it->second = from + (juce::int64) text.size();
            if (inbox)
            {
                size_t p = 0;
                while (p < text.size())
                {
                    size_t e = text.find ('\n', p); if (e == std::string::npos) e = text.size();
                    const auto line = words::sources::parseInboxLine (std::string_view (text).substr (p, e - p)); p = e + 1;
                    const auto w = words::sources::inboxText (line);
                    if (! w.empty()) { merged += (merged.empty() ? "" : ". ") + w; ++newText; }
                }
            }
            else { enqueue (words::sources::kFile, words::sources::clean (text, false, 1 << 20)); ++newText; }
        }
        if (inbox && ! merged.empty()) enqueue (words::sources::kInbox, merged, 30);
        s.error = false;
        s.status = (inbox ? "watching " : "reading ") + where.getFileName() + (where.isDirectory() ? "/ (" + juce::String (files.size()) + " files)" : juce::String())
                 + (s.pending.empty() ? juce::String() : "   " + juce::String ((int) s.pending.size()) + " waiting");
        juce::ignoreUnused (newText);
    }
    void pollFeeds (Source& s)
    {
        if (s.busy) { s.nextPoll = clock + 5.0; return; }
        juce::StringArray urls; urls.addTokens (s.path, " \n\r\t,", ""); urls.removeEmptyStrings();
        if (urls.isEmpty()) { s.status = "add a feed ('set...': one or more feed addresses, or saved .xml files)"; s.nextPoll = clock + 2.0; return; }
        s.busy = true; s.status = "fetching " + juce::String (urls.size()) + (urls.size() == 1 ? " feed" : " feeds");
        auto seen = s.seen;
        pool.addJob ([this, urls, seen]() mutable
        {
            std::vector<std::string> texts; juce::String err; int items = 0;
            for (auto& u : urls)
            {
                if (quitting) return;
                std::string body;
                if (u.startsWith ("http://") || u.startsWith ("https://"))
                {
                    const auto r = weather::net::get (u, "application/rss+xml, application/atom+xml, application/xml, text/xml", nullptr, 10000, 30.0, (size_t) 4 << 20);
                    if (! r.ok()) { err = juce::String (r.error) + " (" + juce::URL (u).getDomain() + ")"; continue; }
                    body = r.body;
                }
                else
                {
                    juce::File f (u.startsWith ("~/") ? juce::File::getSpecialLocation (juce::File::userHomeDirectory).getFullPathName() + u.substring (1) : u);
                    if (! f.existsAsFile()) { err = "not found: " + f.getFileName(); continue; }
                    body = f.loadFileAsString().toStdString();
                }
                const auto feed = words::sources::parseFeed (body);
                if (feed.empty()) { err = "no items in " + u.fromLastOccurrenceOf ("/", false, false); continue; }
                // newest first in the feed: the newest unseen items go in first, at most 12 per fetch
                for (const auto& it : feed)
                {
                    if (seen.count (it.id) || items >= 12) continue;
                    seen.insert (it.id);
                    const auto t = words::sources::feedItemText (it);
                    if (! t.empty()) { texts.push_back (t); ++items; }
                }
            }
            const std::lock_guard<std::mutex> l (resultLock);
            results.push_back ({ words::sources::kRss, std::move (texts), err.isNotEmpty() ? err : juce::String (items) + " new items", err.isNotEmpty() && items == 0, true, false, std::move (seen) });
        });
    }
    void pollNws (Source& s)
    {
        if (! proc.wxs) { proc.wxs = std::make_unique<weather::WeatherService> (brainFolder().getChildFile ("weather")); proc.wxs->setLocation (proc.wxLoc); }
        const auto snap = proc.wxs->snapshot();
        if (! snap) { s.status = "waiting for the weather service"; return; }
        const auto& afd = snap->nws.afd;
        if (! snap->us) { s.status = "the forecast discussion is only for places in the United States"; return; }
        if (! afd.valid) { s.status = "waiting for the forecast discussion"; return; }
        const juce::String id = juce::String (afd.id.empty() ? afd.wmoId + std::to_string (afd.issued) : afd.id);
        s.status = "nws " + juce::String (afd.office) + " discussion" + (s.pending.empty() ? juce::String() : "   " + juce::String ((int) s.pending.size()) + " waiting");
        if (id == s.productId) return;
        s.productId = id;
        takeAfd (afd.text);
    }
public:
    /** an Area Forecast Discussion's product text into the queue (the NWS source does this with each new issue) */
    void takeAfd (const std::string& productText)
    {
        for (auto& [title, body] : words::sources::afdSections (productText)) enqueue (words::sources::kNws, body, 40);
    }
    /** a SAME event into the wire at once (the SAME source does this with each new decode) */
    void takeSame (const words::sources::SameInfo& h)
    {
        pushWire (words::sources::kSame, words::sources::sameText (h));
    }
private:
    void pollSame (Source& s)
    {
        auto* r = proc.weatherRadio();
        if (r == nullptr) { s.status = "the weather radio is off: listen to a noaa weather radio relay (weather page) to decode same headers"; return; }
        const auto log = r->alertLog();
        int fresh = 0;
        for (const auto& a : log)
        {
            const std::string key = a.station + "|" + std::to_string (a.event.streamTime) + "|" + a.text;
            if (! s.seen.insert (key).second) continue;
            words::sources::SameInfo h;
            h.alarmTone = a.event.kind == weather::same::Event::Kind::AlarmTone;
            if (a.event.kind == weather::same::Event::Kind::EndOfMessage) continue;
            if (! h.alarmTone && ! a.event.header.valid) continue;
            h.originator = a.event.header.originator; h.event = a.event.header.event; h.eventName = a.event.header.eventName;
            h.level = a.event.header.eventLevel; h.purgeMinutes = a.event.header.purgeMinutes;
            takeSame (h); ++fresh;
        }
        s.status = "listening to " + juce::String (proc.nwrLabel.isNotEmpty() ? proc.nwrLabel : juce::String ("the weather radio")) + "   " + juce::String ((int) log.size()) + " decoded";
    }
    void pollJournal (Source& s)
    {
        auto entries = readJournal();
        if (entries.empty()) { s.status = "the journal is empty"; return; }
        std::reverse (entries.begin(), entries.end());   // newest first
        const auto& e = entries[(size_t) (s.journalNext++ % (int) entries.size())];
        // the first 60 words of the entry
        std::string t; int n = 0; bool inW = false;
        for (char c : e.notes) { const bool sp = c == ' ' || c == '\n' || c == '\t'; if (! sp && ! inW && ++n > 60) break; inW = ! sp; t += c; }
        pushWire (words::sources::kJournal, t);
        s.status = "entry " + juce::String (((s.journalNext - 1) % (int) entries.size()) + 1) + " of " + juce::String ((int) entries.size());
    }

public:
    /** the journal's entries with their notes and (from 1.3) their sound, oldest first */
    std::vector<words::personal::Use> readJournal() const
    {
        std::vector<words::personal::Use> out;
        const auto file = brainFolder().getChildFile ("journal.xml");
        juce::InterProcessLock ipl ("neurosonde-journal"); const juce::InterProcessLock::ScopedLockType l (ipl);
        auto x = juce::XmlDocument::parse (file);
        if (! x || ! x->hasTagName ("JOURNAL")) return out;
        for (auto* e : x->getChildWithTagNameIterator ("ENTRY"))
        {
            words::personal::Use u; u.id = e->getStringAttribute ("id").getLargeIntValue();
            if (auto* nn = e->getChildByName ("NOTES")) u.notes = nn->getAllSubText().toStdString();
            if (auto* h = e->getChildByName ("HEARD"); h && h->getIntAttribute ("valid", 1) != 0)
            {
                u.heard = words::personal::Heard::fromSpec (h->getStringAttribute ("spec").toStdString(), (float) h->getDoubleAttribute ("presence", 1));
                u.heard.bmu = h->getIntAttribute ("bmu", -1);
            }
            out.push_back (std::move (u));
        }
        return out;
    }
private:
    void loadPersonal()
    {
        auto cfg = personalCfg();
        if (cfg.existsAsFile())
        {
            juce::StringArray lines; cfg.readLines (lines);
            for (auto& l : lines)
            {
                if (l.startsWith ("learn=")) learnOn = l.fromFirstOccurrenceOf ("=", false, false).getIntValue() != 0;
                if (l.startsWith ("from=")) resetAfter = l.fromFirstOccurrenceOf ("=", false, false).getLargeIntValue();
            }
        }
        auto P = std::make_shared<words::personal::PersonalLexicon>();
        if (personalFile().existsAsFile())
        {
            words::personal::PersonalLexicon::fromText (personalFile().loadFileAsString().toStdString(), *P);
            lexTime = personalFile().getLastModificationTime();
            lexiconStatus = juce::String (P->size()) + " words learned";
        }
        else lexiconStatus = "nothing learned yet: journal entries saved with a sound teach the words";
        { const std::lock_guard<std::mutex> l (lexLock); lex = P; }
    }
    void saveCfg() const { personalCfg().replaceWithText ("learn=" + juce::String (learnOn ? 1 : 0) + "\nfrom=" + juce::String (resetAfter) + "\n", false, false, "\n"); }
    void checkPersonalFile()
    {
        const auto f = personalFile();
        const auto t = f.existsAsFile() ? f.getLastModificationTime() : juce::Time();
        if (t == lexTime) return;
        lexTime = t;
        auto P = std::make_shared<words::personal::PersonalLexicon>();
        if (f.existsAsFile()) words::personal::PersonalLexicon::fromText (f.loadFileAsString().toStdString(), *P);
        { const std::lock_guard<std::mutex> l (lexLock); lex = P; }
        proc.setNotes (proc.notes); rebuildWire();
    }
    void setPersonal (std::shared_ptr<const words::personal::PersonalLexicon> P)
    {
        { const std::lock_guard<std::mutex> l (lexLock); lex = std::move (P); }
        lexTime = personalFile().existsAsFile() ? personalFile().getLastModificationTime() : juce::Time();
        proc.setNotes (proc.notes);   // the notes and the wire read with it now
        rebuildWire();
    }
    static bool writeFlac (const SnapAudio& a, const juce::File& f)
    {
        f.deleteFile();
        std::unique_ptr<juce::OutputStream> os = std::make_unique<juce::FileOutputStream> (f);
        juce::FlacAudioFormat flac;
        auto w = flac.createWriterFor (os, juce::AudioFormatWriterOptions().withSampleRate (a.rate).withNumChannels (2).withBitsPerSample (24));
        if (! w) return false;
        juce::AudioBuffer<float> c (a.buf);
        for (int ch = 0; ch < c.getNumChannels(); ++ch) juce::FloatVectorOperations::clip (c.getWritePointer (ch), c.getReadPointer (ch), -1.0f, 1.0f, c.getNumSamples());
        return w->writeFromAudioSampleBuffer (c, 0, c.getNumSamples());
    }
};
} // namespace ns
