// Neurosonde — the plug-in / app processor: parameters, the shared brain, file feeding and processing, the journal.
#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_utils/juce_audio_utils.h>
#ifndef NS_SPATIAL
 #define NS_SPATIAL 0
#endif
#include "Core.h"
#include "Scenes.h"
#include "words/Story.h"
#include "radio/Radio.h"
#include "weather/Weather.h"
#include "weather/WeatherRadio.h"
#include <deque>

namespace ns
{
/** one brain per process, shared by every instance (and the standalone app); other processes share it through
    ~/Library/Application Support/Neurosonde/brain.nsb */
struct BrainHolder
{
    std::shared_ptr<Brain> brain;
    BrainHolder()
    {
        // ~/Library/Application Support/Neurosonde on the Mac, %APPDATA%\Neurosonde on Windows, ~/.config/Neurosonde on Linux
       #if JUCE_MAC
        auto dir = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Application Support/Neurosonde");
       #else
        auto dir = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Neurosonde");
       #endif
        if (auto* env = std::getenv ("NEUROSONDE_BRAIN_DIR")) dir = juce::File (juce::String (env));   // tests use their own brain
        dir.createDirectory();
        brain = std::make_shared<Brain> (dir.getFullPathName().toStdString());
    }
};

/** a file being fed (learned) or processed (rendered through the network) */
struct FileJob
{
    juce::File file; bool process = false; bool train = false;   // train: offline training on `files`
    juce::Array<juce::File> files;
    std::atomic<float> progress { 0 }; std::atomic<int> state { 0 };   // 0 queued, 1 running, 2 done, 3 failed
    juce::String result;
};

static constexpr int kWxSlots = 8, kWxMaxSources = 64;
class WordsHub;   // (1.3 words) words/WordsHub.h

class Processor : public juce::AudioProcessor, private juce::Thread
{
public:
    Processor();
    ~Processor() override;

    void prepareToPlay (double sr, int block) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
#if NS_SPATIAL
    const juce::String getName() const override { return "Neurogrande"; }
#else
    const juce::String getName() const override { return "Neurosonde"; }
#endif
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 8.0; }
    int getNumPrograms() override;
    int getCurrentProgram() override { return currentProgram; }
    void setCurrentProgram (int) override;
    const juce::String getProgramName (int) override;
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    // ---- for the editor ----
    juce::AudioProcessorValueTreeState apvts;
    Instance& instance() { return *inst; }
    Brain& brain() { return *holder->brain; }
    const Brain& brain() const { return *holder->brain; }
    juce::String notes;                      // the patch notes (also saved in the session)
    void setNotes (const juce::String& t);
    /** the notes as the word engine read them (message thread), and where the reading is (word index, < 0: whole text) */
    std::shared_ptr<const words::Compiled> story() const { return storyUi; }
    double readingPosition() const { return readPos.load(); }
    void restartReading();
    float wordAxis (int a) const { return juce::isPositiveAndBelow (a, words::kAxes) ? storyAxes[(size_t) a].load() : 0.0f; }
    const std::vector<words::ParamInfo>& wordParams() const { return wordParamList; }
    /** the parameters the words leave alone right now (the gain, notes, timeline, corpus and radio pages, unless "reach every page") */
    const std::vector<bool>* wordSkipMask() const { return apvts.getRawParameterValue ("nrall")->load() < 0.5f ? &wordPageOnly : nullptr; }
    // ---- the journal: entries of notes (and the sound they were written with), shared by every instance and the app
    struct JournalEntry { juce::int64 id = 0; juce::String time, title, notes; juce::int64 steps = 0; juce::String sound; };
    std::vector<JournalEntry> journalEntries() const;          // newest first
    juce::int64 journalSave();                                 // a new entry from the notes and the knobs
    bool journalOverwrite (juce::int64 id);                    // the entry takes the current notes and knobs
    bool journalDelete (juce::int64 id);
    bool journalRecall (juce::int64 id);                       // its notes and (when it has one) its sound, gliding there
    void journalInit();                                        // a blank page: no notes, every sound parameter at its default
    void logJournal() { journalSave(); }

    // ---- presets: the factory's and the user's (files next to the brain), recall glides; a morph between two of them
    struct PresetInfo { juce::String name; bool user = false; };
    std::vector<PresetInfo> presetList() const;
    bool recallPreset (const juce::String& name);
    bool saveUserPreset (const juce::String& name);
    bool deleteUserPreset (const juce::String& name);
    juce::File presetFolder() const { return juce::File (juce::String (brain().folder())).getChildFile ("presets"); }
    juce::String morphA, morphB, currentPresetName;                               // the preset morph's two ends (names)
    void setMorphEnds (const juce::String& a, const juce::String& b);

    // ---- snapshots and the timeline (kept in the session): a snapshot is every parameter (but the timeline's and the
    // preset morph's own and the bus layout) and a loop of the input it heard; the timeline holds segments in seconds
    struct SoundSnapshot
    {
        juce::String name; Sound sound; SnapAudioPtr audio;
        SnapAudioPtr playable;   // (the loop at the playing sample rate)
    };
    std::vector<SoundSnapshot> snapshots;
    std::vector<Segment> segments;
    static constexpr double kSnapLoopSeconds = 4.0, kRingSeconds = 8.0;
    int addSnapshot (const juce::String& name = {});           // the current knobs and the last seconds of the input
    void updateSnapshot (int index);                           // takes the knobs (and the input, unless it is silent) again
    void deleteSnapshot (int index);                           // and its segments
    void recallSnapshot (int index);                           // knobs to the snapshot, gliding
    void renameSnapshot (int index, const juce::String& name);
    void setSegments (std::vector<Segment> s);
    void publishScenes();
    void rewindTimeline();
    double timelineSeconds() const { return tlTime.load(); }
    double timelineLength() const { return tlLength.load(); }
    bool timelinePlaying() const { return tlRunning.load(); }
    /** the knobs follow the timeline while it plays (message thread; a timer calls it) */
    void followTimeline();
    SceneEngine& sceneEngine() { return scenes; }
    /** (tests) what the network heard in the last block: its input after the radio and the snapshot audio, and the peak */
    const float* networkInputBlock() const { return netTap.data(); }
    float networkInputPeak() const { return netPeak.load(); }
    // songs: the snapshots (with their audio) + the timeline (segments, length, new-segment mode, clock, audio) saved as
    // a file and recalled whole
    juce::File songFolder() const { return juce::File (juce::String (brain().folder())).getChildFile ("songs"); }
    juce::StringArray songList() const;
    bool saveSong (const juce::String& name);
    bool recallSong (const juce::String& name);
    bool deleteSong (const juce::String& name);
    juce::String currentSong;
    std::unique_ptr<juce::XmlElement> songToXml() const;
    void songFromXml (const juce::XmlElement&);
    static juce::String audioToBase64 (const SnapAudio&);
    static SnapAudioPtr audioFromBase64 (const juce::String&, double rate);

    // ---- the shortwave radio (an input, and the shortwave engine's source): one receiver per instance
    radio::Radio& radioRx() { return *radio; }
    /** listening to a radio makes it what the network hears (src 1 shortwave, 2 weather radio), unless another source
        was chosen: the plug-in's input becomes that radio; "input + one radio" becomes "input + this radio" */
    void radioBecomesInput (int src)
    {
        auto* p = apvts.getParameter ("rdin"); const int cur = (int) apvts.getRawParameterValue ("rdin")->load();
        const int to = cur == 0 ? src : (cur == 1 || cur == 2) ? src : (src == 1 ? 3 : 4);
        if (to != cur) { p->beginChangeGesture(); p->setValueNotifyingHost (p->convertTo0to1 ((float) to)); p->endChangeGesture(); }
    }
    std::atomic<bool> radioUserOn { false };    // switched on from the radio page (listening, tuning) even when nothing uses it yet
    bool radioWanted() const;                    // the input or a layer needs it
    bool matchWanted() const;                    // a layer plays the shortwave engine
    int radioAudioSamples() const { return radioGot.load(); }
    float radioPeakNow() const { return radioPeak.load(); }
    // (1.3) health: the audio thread's load (processing time / the block's duration, smoothed and peak), blocks
    // processed, and how many non-finite input samples the host has handed over
    std::atomic<float> cpuLoad { 0 }, cpuPeak { 0 }; std::atomic<uint64_t> blocks { 0 }, inputNonFinite { 0 };
    const float* radioLastBlock() const { return radioL.data(); }   // (tests: what the radio played in the last block)   // the radio's (shortwave or weather) last block, peak

    // ---- live weather (created when something needs it: the mapping, the weather page, the weather radio)
    weather::WeatherService* weatherService() { return wxs.get(); }
    weather::WeatherRadio* weatherRadio() { return wxr.get(); }
    std::atomic<bool> weatherPageOpen { false }, nwrUserOn { false };
    juce::String nwrUrl, nwrLabel;   // the chosen NOAA Weather Radio relay
    void setWeatherLocation (const weather::Location& l);
    weather::Location weatherLocation() const { return wxLoc; }

    // ---- weather → parameters: eight slots, each a weather source (index into the weather sources) onto a parameter
    void setWeatherMap (int slot, int source, const juce::String& targetId);
    int weatherMapSource (int slot) const { return juce::isPositiveAndBelow (slot, kWxSlots) ? wxSource[(size_t) slot].load() : -1; }
    juce::String weatherMapTarget (int slot) const { return juce::isPositiveAndBelow (slot, kWxSlots) ? wxTargetId[(size_t) slot] : juce::String(); }
    int weatherMapFor (const juce::String& targetId) const;   // the slot mapped onto a parameter, or -1
    juce::StringArray weatherSourceNames() const;             // the sources, in order (names with units)
    /** the latest normalised weather values (written by the weather thread, read by the audio thread) */
    std::array<std::atomic<float>, kWxMaxSources> wxValue {};

    // ---- spatial snapshots (Neurogrande): only the spatial controls; recall glides there and the network keeps it moving
    struct SpaceSnapshot { juce::String name; std::vector<std::pair<juce::String, float>> values; };   // id, real value
    std::vector<SpaceSnapshot> spaceSnaps;
    static const juce::StringArray& spatialIds();
    int addSpaceSnapshot (const juce::String& name = {});
    void recallSpaceSnapshot (int index);
    void deleteSpaceSnapshot (int index);

    // ---- what the instrument plays: every parameter, normalised, after scenes and words (for the ghost marks)
    // (1.3) master drift: which controls it may move, the user's exclusions (kept with the session), its offset now
    bool driftEligible (const juce::String& id) const; bool driftExcluded (const juce::String& id) const;
    void setDriftExcluded (const juce::String& id, bool excluded); float driftOffset (int paramIndex) const;
    float effectiveValue (int paramIndex) const { return juce::isPositiveAndBelow (paramIndex, nParams) ? eff[(size_t) paramIndex].load() : 0.0f; }
    int paramIndex (const juce::String& id) const { auto it = pindex.find (id.toStdString()); return it == pindex.end() ? -1 : it->second; }
    int paramIndex (const char* id) const { return paramIndex (std::string_view (id)); }
    int paramIndex (std::string_view id) const { auto it = pindex.find (id); return it == pindex.end() ? -1 : it->second; }   // no allocation
    Sound knobs() const;                                       // the knobs now
    /** knobs to a sound (message thread): the preset parameters, or (`all`) every one a snapshot keeps */
    void applySound (const Sound&, double glideSeconds, bool all = false);
    Sound soundFromXml (const juce::XmlElement&, const Sound* base = nullptr) const;   // by id, real values; missing ids: base (or defaults)
    std::unique_ptr<juce::XmlElement> soundToXml (const Sound&, bool all = false) const;
    std::vector<int> route;                  // constellation route (star indices)
    void setRoute (const std::vector<int>& r) { route = r; inst->setRoute (r); }

    void addFiles (const juce::StringArray& paths, bool process);
    /** offline training: one job over all the files (folders are searched) */
    void trainOnFiles (const juce::StringArray& paths);
    std::vector<std::shared_ptr<FileJob>> jobs() { const juce::ScopedLock l (jobLock); return jobList; }
    juce::File outputFolder() const { return juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("Neurosonde"); }

    // ---- capture: record the output to ~/Music/Neurosonde
    bool capturing() const { return writer.load() != nullptr; }
    void toggleCapture();
    juce::File lastCapture;

    /** layer / engine parameter ids */
    static juce::String lid (int layer, const char* what) { return "l" + juce::String (layer + 1) + what; }

    // (1.3 words) outside text into the words, the personal lexicon, describe mode (words/WordsHub.h)
    WordsHub& wordsHub() { return *hub13; }

private:
    friend class WordsHub; std::unique_ptr<WordsHub> hub13;   // (1.3 words)
    void run() override;   // file jobs
    void feedFile (FileJob&);
    void processFile (FileJob&);
    void trainOfflineJob (FileJob&);
    void paceOfflineRender (bool offlineLearning);
    /** analyse a file: feed items (with the stereo image when it is stereo) to `sink`, audio + units to the corpus */
    bool analyseFile (FileJob&, const juce::File&, const std::function<void (const FeedItem&)>& sink, float p0, float p1);
    void readParams (Params& p) const;
    /** a parameter's effective (played) value in real units; audio thread: no allocation */
    float val (const char* id) const { const int i = paramIndex (std::string_view (id)); return i < 0 ? 0.0f : valAt (i); }
    float valAt (int i) const { return plist[(size_t) i]->convertFrom0to1 (eff[(size_t) i].load()); }
    std::array<std::array<int, 5>, 4> layerIdx {};   // on, mode, level, pan, char
    std::array<std::atomic<float>*, kWxSlots> wxAmt {};
    void buildParamTable();
    void updateTimeline (int numSamples);
    void applyWords (int numSamples);
    std::unique_ptr<radio::Radio> radio; std::vector<float> radioL, radioR, inMixL, inMixR, monoIn; std::atomic<int> radioGot { 0 }; std::atomic<float> radioPeak { 0 };
public:
    std::atomic<int> editorW { 1280 }, editorH { 800 };   // the window's size, kept in the session
private:
    std::atomic<bool> radioMatchOn { false };
    std::unique_ptr<weather::WeatherService> wxs; std::unique_ptr<weather::WeatherRadio> wxr; std::atomic<weather::WeatherRadio*> wxrAudio { nullptr };
    weather::Location wxLoc = weather::defaultLocation();
    struct Housekeeping : juce::Timer { Processor& p; explicit Housekeeping (Processor& q) : p (q) {} void timerCallback() override { p.housekeep(); } } housekeeping { *this };
    void housekeep();
    juce::int64 radioBadSinceMs = 0, wfBadSinceMs = 0; juce::StringArray radioTried;   // the receiver fallback                            // message thread, 10 Hz: the radio on / off, match mode and its options
    void applyWeather (int numSamples);
    void applyDrift (int numSamples); void initDrift();
    std::vector<int> mdEligible; std::vector<float> mdOff, mdShown, mdW; std::array<float, 3> mdLat {}; std::mt19937 mdRng; int mdSeedNow = -1, idxTemp = -1;
    std::unique_ptr<std::atomic<bool>[]> mdExcluded; std::unique_ptr<std::atomic<float>[]> mdOffAll;
    std::array<std::atomic<int>, kWxSlots> wxSource {}, wxTarget {}; std::array<juce::String, kWxSlots> wxTargetId;
    // the word engine: compiled on the message thread, handed over under a spin lock; the message thread keeps the last
    // few alive so the audio thread never frees one
    std::vector<words::ParamInfo> wordParamList;
    std::shared_ptr<const words::Compiled> storyUi, storyLive; std::deque<std::shared_ptr<const words::Compiled>> storyKeep;
    juce::SpinLock storyLock; std::atomic<int> storyVersion { 0 }; int storySeen = -1; std::atomic<const words::Compiled*> storyInUse { nullptr };
    words::EvalState storyState; std::vector<float> wordOffsets; std::vector<int> wordChoice; std::vector<bool> wordPageOnly;
    std::array<std::atomic<float>, words::kAxes> storyAxes {}; float axesTmp[words::kAxes] {};
    std::atomic<double> readPos { -1.0 }; double readAcc = 0; std::atomic<bool> readRestart { false };
    juce::XmlElement radioStateXml() const;
    void setRadioStateXml (const juce::XmlElement&);   // the patch notes' words, added to the effective values
    Sound factorySound (int index) const;
    Sound presetSound (const juce::String& name) const;
    static juce::AudioProcessorValueTreeState::ParameterLayout layout();

    juce::SharedResourcePointer<BrainHolder> holder;
    std::unique_ptr<Instance> inst;
    juce::AudioFormatManager formats;
    juce::CriticalSection jobLock;
    std::vector<std::shared_ptr<FileJob>> jobList;
    juce::AudioBuffer<float> silentIn, spareSc, silentZero; int captureCh = 2;
    std::atomic<bool> trainingHere { false };
    int currentProgram = 0;
    juce::TimeSliceThread captureThread { "Neurosonde capture" };
    std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> threaded;
    std::atomic<juce::AudioFormatWriter::ThreadedWriter*> writer { nullptr };
    juce::CriticalSection captureLock;
    double sampleRate = 48000;
    // scenes
    SceneEngine scenes;
    std::vector<juce::RangedAudioParameter*> plist; std::map<std::string, int, std::less<>> pindex; int nParams = 0;
    std::unique_ptr<std::atomic<float>[]> eff; std::vector<float> work;
    std::unique_ptr<std::atomic<float>[]> tlVals;   // what the scenes play (before the words), for the knobs to follow
    std::atomic<double> tlTime { 0 }, tlLength { 30 }; std::atomic<bool> tlRunning { false }, rewindReq { false }; double freeTime = 0;
    InputRing inRing; std::vector<float> loopL, loopR, netTap; std::atomic<float> netPeak { 0 };
    std::vector<SnapAudioPtr> loopKeep;            // every loop the audio thread may still hold
    double publishedRate = -1; float publishedLength = -1;
    struct Follow : juce::Timer { Processor& p; explicit Follow (Processor& q) : p (q) {} void timerCallback() override { p.followTimeline(); } } follow { *this };
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Processor)
};
} // namespace ns
