#include "Plugin.h"
#include "Editor.h"
#include "words/WordsHub.h"   // (1.3 words)

namespace ns
{
using APVTS = juce::AudioProcessorValueTreeState;

static juce::StringArray modeNames() { juce::StringArray s; for (int m = 0; m < (int) Mode::Count; ++m) s.add (modeName (m)); return s; }

APVTS::ParameterLayout Processor::layout()
{
    using namespace juce;
    APVTS::ParameterLayout l;
    auto f = [&] (const String& id, const String& name, float lo, float hi, float def, float skew = 1.0f, const String& unit = {})
    {
        NormalisableRange<float> r (lo, hi); r.skew = skew;
        const int dec = hi - lo >= 20 ? 1 : 2;
        auto fmt = [dec, unit, lo, hi] (float v, int)
        {
            if (unit.isEmpty() && lo >= 0 && hi <= 2.0f) return String (v * 100.0f, 0) + "%";
            return String (v, dec) + (unit.isNotEmpty() ? " " + unit : String());
        };
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { id, 1 }, name, r, def,
            AudioParameterFloatAttributes().withLabel (unit).withStringFromValueFunction (fmt)));
    };
    auto c = [&] (const String& id, const String& name, StringArray items, int def) { l.add (std::make_unique<AudioParameterChoice> (ParameterID { id, 1 }, name, items, def)); };
    auto b = [&] (const String& id, const String& name, bool def) { l.add (std::make_unique<AudioParameterBool> (ParameterID { id, 1 }, name, def)); };
    const int defModes[4] = { 0, 3, 6, 1 };
    for (int k = 0; k < Synth::kLayers; ++k)
    {
        b (lid (k, "on"), "layer " + String (k + 1) + " on", k == 0);
        c (lid (k, "mode"), "layer " + String (k + 1) + " engine", modeNames(), defModes[k]);
        f (lid (k, "level"), "layer " + String (k + 1) + " level", 0, 1.5f, 1.0f);
        f (lid (k, "pan"), "layer " + String (k + 1) + " pan", -1, 1, 0);
        f (lid (k, "char"), "layer " + String (k + 1) + " character", 0, 1, 0.3f);
    }
    c ("combine", "combine", { "stack", "morph", "merge", "imprint" }, 1);
    f ("morph", "morph", 0, 1, 0);
    c ("morphsrc", "morph source", { "hand", "network", "stars", "lfo" }, 0);
    f ("morphrate", "morph rate", 0.005f, 2, 0.05f, 0.3f, "hz");
    f ("lucid", "lucidity", 0, 1, 0.7f);
    f ("temp", "temperature", 0, 2, 0.5f);
    f ("drift", "drift", 0, 1, 0.1f);
    // (1.3) speeds: 1 is the middle of the slider's travel, 0.001 at the bottom (a dream step every 10 s), 4 at the top
    f ("netspeed", "network speed", 0.001f, 4, 1, 0.31f, "x");
    f ("dreamspeed", "dream speed", 0.001f, 4, 1, 0.31f, "x");
    // (1.3) master drift: the whole instrument wanders slowly by itself (see Processor::applyDrift)
    f ("mdamt", "master drift", 0, 1, 0);
    f ("mdperiod", "drift period", 0.05f, 240, 10, 0.3f, "min");
    c ("mdmode", "drift behaviour", { "random walk", "brownian", "correlated" }, 1);
    c ("mdpol", "drift direction", { "both ways", "upward", "downward" }, 0);
    b ("mdfreeze", "drift frozen", false);
    f ("mdseed", "drift seed", 0, 999, 0);
    c ("dream", "dream engine", { "gru", "reservoir", "both" }, 0);
    f ("gravity", "probe gravity", 0, 1, 0);
    f ("probex", "probe x", 0, 1, 0.5f);
    f ("probey", "probe y", 0, 1, 0.5f);
    b ("route", "autopilot", false);
    f ("routespeed", "autopilot speed", 0.5f, 60, 4, 0.4f, "stars/min");
    c ("learnmode", "learning", { "online", "offline" }, 0);   // online: learns while playing; offline: frozen, trained on files
    f ("epochs", "offline epochs", 2, 200, 40, 0.5f);
    b ("listen", "listen", true);
    f ("plastic", "plasticity", 0, 2, 1);
    f ("sleep", "sleep", 0, 1, 0.25f);
    f ("betamax", "kl weight", 0.01f, 1, 0.2f, 0.4f);
    f ("gate", "gate", -90, -20, -58, 1, "db");
    // (1.3) learning gates
    f ("lgvoice", "learn: voicing", 0, 1, 0);
    f ("lgact", "learn: activity", 0, 2, 0, 1, "x");
    c ("lgtrans", "learn: transients", { "any", "onsets", "no onsets" }, 0);
    b ("lgopen", "learn gate", true);
    f ("ingain", "input gain", -24, 24, 0, 1, "db");
    f ("mix", "dry / wet", 0, 1, 1);
    f ("out", "output", -36, 12, 0, 1, "db");
    // gain staging: the limiter keeps every sample under the ceiling (clean: transparent; soft: saturates into it first)
    f ("ceiling", "ceiling", -12, 0, -1, 1, "db");
    c ("limiter", "limiter", { "clean", "soft" }, 0);   // always on: nothing leaves above the ceiling
    b ("autogain", "auto gain", false);
    b ("match", "match engine levels", true);
    f ("transpose", "transpose", -24, 24, 0, 1, "st");
    c ("pitchsrc", "pitch source", { "input", "network" }, 0);
    f ("grainsize", "grain size", 10, 1000, 120, 0.4f, "ms");
    f ("spray", "spray", 0, 1, 0.3f);
    f ("focus", "recall focus", 0.5f, 40, 6, 0.4f);
    c ("space", "similarity", { "latent", "timbre", "chroma", "loudness" }, 0);
    c ("playback", "mosaic playback", { "point", "ring", "path" }, 2);
    f ("ring", "ring size", 1, 16, 6);
    f ("pitchfollow", "pitch follow", 0, 1, 0.5f);
    f ("imprint", "imprint", 0, 1, 0);
    f ("tilt", "tilt", -1, 1, 0);
    f ("notesinf", "notes influence", 0, 1.5f, 0.6f);
    f ("width", "width", 0, 1.5f, 0.7f);
    f ("spin", "spin", 0, 1, 0);
    f ("nebula", "nebula", 0, 1, 0.25f);
    f ("decay", "nebula decay", 0, 1, 0.6f);
    f ("learnwidth", "learned width", 0, 1, 0.0f);
    // the neural convolution reverb on the master: its impulse response is written live by the network (freeze holds it)
    f ("cvmix", "neural convolution", 0, 1, 0.0f);
    f ("cvlen", "impulse length", 0.1f, 4, 2, 0.6f, "s");
    f ("cvrate", "impulse update", 0.25f, 20, 2, 0.5f, "s");
    f ("cvpre", "impulse pre-delay", 0, 150, 10, 0.6f, "ms");
    b ("cvfreeze", "freeze impulse", false);
    // the ear tones (difference tones) track the input's pitch
    c ("ettrack", "ear tones pitch", { "pitch source", "track input", "track + harmonies" }, 1);
    c ("etint", "ear tone interval", { "unison", "octave below", "octave above", "fifth", "fourth", "major third", "minor third" }, 0);
    f ("etglide", "ear tone glide", 2, 1000, 40, 0.4f, "ms");
    f ("etconf", "tracking confidence", 0, 1, 0.35f);
    b ("ethold", "hold pitch in silence", true);
    // the shortwave engine: up to four receivers tuned live so their spectra add up to the target
    c ("swvoices", "shortwave voices", { "1", "2", "3", "4" }, 0);
    f ("swtarget", "shortwave target", 0, 1, 0.6f);   // 0 the input's spectrum … 1 the network's decoded spectrum
    f ("swfollow", "shortwave follow", 0, 1, 0.5f);   // how readily the receivers jump to a better match
    f ("swjump", "shortwave jump threshold", 0, 1, 0.3f);
    // what the receivers demodulate: sidebands (matched to 3 kHz), AM on broadcast carriers (to 4.5 kHz: content above
    // 3 kHz), or both (each voice whichever matches best, to 4.5 kHz)
    c ("swdemod", "radios use", { "LSB / USB", "AM", "both" }, 0);
    // scenes: the preset morph, the recall glide, the timeline of snapshots
    b ("pmon", "preset morph on", false);
    f ("pmorph", "preset morph", 0, 1, 0);
    f ("pmglide", "recall glide", 0, 20, 1.5f, 0.45f, "s");
    b ("tlon", "timeline on", false);
    c ("tlmode", "new segments", { "glide", "cut" }, 0);          // how a newly placed segment starts (each keeps its own)
    c ("tlsync", "timeline clock", { "host", "free" }, 0);
    b ("tlplay", "timeline play", false);
    f ("tllen", "timeline length", 4, 600, 30, 0.5f, "s");
    c ("tlaudio", "snapshot audio", { "off", "as the input", "with the input" }, 1);   // the snapshots' loops while the timeline plays
    // the patch notes read as a story: the whole text at once, or read along word by word
    c ("nrmode", "notes reading", { "whole text", "read along" }, 0);
    f ("nrwpm", "reading speed", 10, 400, 90, 0.5f, "wpm");
    f ("nrwin", "reading window", 3, 60, 14, 0.6f, "words");
    b ("nrloop", "reading loops", true);
    b ("nrall", "words reach every page", false);   // off: the words leave the gain, notes, timeline, corpus and radio pages alone
    // the radio as an input (a shortwave receiver on the KiwiSDR network)
    c ("rdin", "listen to", { "input", "shortwave", "weather radio", "input + shortwave", "input + weather radio" }, 0);
    f ("rdlevel", "radio level", -24, 24, 0, 1, "db");
    f ("rddry", "radio, dry", 0, 1, 0);   // the radio as it is, straight to the output (whatever the network does with it)
    // live weather mapped to parameters: eight slots (source and target are chosen in the editor; the depth is automatable)
    b ("wxon", "weather mapping", false);
    f ("wxahead", "forecast look-ahead", 0, 168, 0, 0.5f, "h");
    f ("wxlapse", "forecast time-lapse", 0, 48, 0, 0.5f, "h/min");
    for (int k = 0; k < kWxSlots; ++k) f ("wx" + juce::String (k + 1) + "amt", "weather map " + juce::String (k + 1) + " depth", -1, 1, 0.5f);
#if NS_SPATIAL
    c ("sformat", "output", { "ambix", "binaural", "stereo", "quad", "5.1", "7.1.4" }, 1);
    c ("sorder", "ambisonic order", { "1", "2", "3", "4", "5", "6", "7" }, 2);
    f ("follow", "follow the network", 0, 1, 0.7f);
    f ("span", "azimuth span", 0, 1, 0.75f);
    f ("elev", "elevation span", 0, 1, 0.5f);
    f ("orbit", "orbit", -12, 12, 0, 1, "rpm");
    f ("distance", "distance", 0.5f, 12, 2, 0.5f, "m");
    f ("lspread", "layer spread", 0, 1, 0.35f);
    f ("room", "room size", 0.3f, 3, 1, 0.6f);
    f ("early", "early reflections", 0, 1, 0.35f);
    f ("late", "late field", 0, 1, 0.3f);
    f ("rdecay", "room decay", 0, 1, 0.6f);
    f ("yaw", "scene yaw", -180, 180, 0, 1, "deg");
    f ("stilt", "scene tilt", -90, 90, 0, 1, "deg");
    f ("roomlearn", "learn the room", 0, 1, 0.7f);     // the room follows the input's (measured, then as the network predicts it)
    f ("wander", "wander", 0, 1, 0.3f);                // the least the sources move: never quite still
    f ("wxspace", "weather drives space", 0, 1, 0.0f); // live weather as a spatial tool: wind, gusts, cloud, visibility, pressure, rain
#endif
    // (1.3 slow dreamer) how strongly the slow dreamer (phrase-level structure, on the host's beats) leads the fast
    // dreamer, and its tempo when the host is not playing
    f ("slowlead", "slow dreamer", 0, 1, 0.3f);
    f ("slowbpm", "free tempo", 20, 240, 90, 0.6f, "bpm");
    // (1.3 ecology) autonomous: plays without input, from the balance of learned, imagined and live material
    b ("eco", "autonomous", false);
    f ("ecolearn", "balance: learned", 0, 1, 0.35f);
    f ("ecoimag", "balance: imagined", 0, 1, 0.45f);
    f ("ecolive", "balance: live", 0, 1, 0.2f);
    return l;
}

Processor::Processor()
    : AudioProcessor (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                       .withOutput ("Output", juce::AudioChannelSet::stereo(), true)   // spatial: binaural by default; up to 64 (7th-order AmbiX)
                                       .withInput ("Sidechain", juce::AudioChannelSet::stereo(), false)),
      juce::Thread ("Neurosonde files"),
      apvts (*this, nullptr, "NEUROSONDE", layout())
{
    formats.registerBasicFormats();
    inst = std::make_unique<Instance> (holder->brain);
    buildParamTable();
    radio = std::make_unique<radio::Radio> (juce::File (juce::String (brain().folder())).getChildFile ("radio"));
    // the network's decoded spectrum, every hop, is what the radios search for in match mode (non-blocking copy)
    inst->controlTap = [this] (const Control& c) { if (radioMatchOn.load (std::memory_order_relaxed)) radio->setTargetMel (c.mel, kMel); };
    housekeeping.startTimerHz (10);
    follow.startTimerHz (30);
    startThread();
    hub13 = std::make_unique<WordsHub> (*this);   // (1.3 words)
}

Processor::~Processor()
{
    hub13.reset();   // (1.3 words: its threads stop before anything they read goes)
    housekeeping.stopTimer(); follow.stopTimer();
    inst->controlTap = nullptr;
    wxrAudio.store (nullptr);
    if (capturing()) toggleCapture();
    captureThread.stopThread (2000);
    signalThreadShouldExit(); notify();
    if (trainingHere) brain().offline.cancel = true;   // closing during offline training: stop it at the next batch
    stopThread (-1);                                   // and wait for it: the brain must not go away under it
    // chunks still in the instance's queues
    while (auto* c = inst->takeDone()) delete c;
}

bool Processor::isBusesLayoutSupported (const BusesLayout& l) const
{
    const auto out = l.getMainOutputChannelSet();
#if NS_SPATIAL
    // stereo (binaural / stereo), quad, 5.1, 7.1.4, or any AmbiX order 1..7 (4..64 channels), or discrete channels
    const int nOut = out.size();
    if (nOut < 2 || nOut > 64) return false;
#else
    if (out != juce::AudioChannelSet::stereo() && out != juce::AudioChannelSet::mono()) return false;
#endif
    const auto in = l.getMainInputChannelSet();
    if (! (in.isDisabled() || in == juce::AudioChannelSet::stereo() || in == juce::AudioChannelSet::mono())) return false;
    if (l.inputBuses.size() > 1)
    {
        const auto sc = l.getChannelSet (true, 1);
        if (! (sc.isDisabled() || sc == juce::AudioChannelSet::stereo() || sc == juce::AudioChannelSet::mono())) return false;
    }
    return true;
}

void Processor::prepareToPlay (double sr, int block)
{
    sampleRate = sr;
    inst->prepare (sr, std::max (block, 512));
    setLatencySamples (inst->latencySamples());   // the output limiter's look-ahead
    silentIn.setSize (2, std::max (block, 8192)); spareSc.setSize (2, std::max (block, 8192));
    silentZero.setSize (1, std::max (block, 8192)); silentZero.clear();
    const int rb = std::max (block, 8192);
    radio->prepare (sr, rb);
    radioL.assign ((size_t) rb, 0.0f); radioR.assign ((size_t) rb, 0.0f); inMixL.assign ((size_t) rb, 0.0f); inMixR.assign ((size_t) rb, 0.0f); monoIn.assign ((size_t) rb, 0.0f);
    loopL.assign ((size_t) rb, 0.0f); loopR.assign ((size_t) rb, 0.0f); netTap.assign ((size_t) rb, 0.0f);
    inRing.prepare (sr, kRingSeconds);   // (the snapshots' loops are brought to this rate by the follow timer)

}

void Processor::readParams (Params& p) const
{
    auto v = [&] (const char* id) { return val (id); };
    for (int k = 0; k < Synth::kLayers; ++k)
    {
        auto& L = p.layer[(size_t) k]; const auto& ix = layerIdx[(size_t) k];
        L.on = valAt (ix[0]) > 0.5f; L.mode = (int) valAt (ix[1]); L.level = valAt (ix[2]);
        L.pan = valAt (ix[3]); L.character = valAt (ix[4]);
    }
    p.combine = (int) v ("combine"); p.morph = v ("morph"); p.morphSource = (int) v ("morphsrc"); p.morphRate = v ("morphrate");
    p.lucid = v ("lucid"); p.temperature = v ("temp"); p.drift = v ("drift"); p.dreamEngine = (int) v ("dream");
    p.netSpeed = v ("netspeed"); p.dreamSpeed = v ("dreamspeed");
    p.gravity = v ("gravity"); p.probeX = v ("probex"); p.probeY = v ("probey"); p.route = v ("route") > 0.5f; p.routeSpeed = v ("routespeed");
    p.learn = (int) v ("learnmode") == 0; p.listen = v ("listen") > 0.5f; p.gateDb = v ("gate"); p.inGainDb = v ("ingain");
    p.learnVoicing = v ("lgvoice"); p.learnActivity = v ("lgact"); p.learnTransient = (int) v ("lgtrans"); p.learnOpen = v ("lgopen") > 0.5f;
    p.mix = v ("mix"); p.outDb = v ("out"); p.ceilingDb = v ("ceiling"); p.limiter = (int) v ("limiter"); p.autoGain = v ("autogain") > 0.5f; p.matchLevels = v ("match") > 0.5f; p.transpose = v ("transpose"); p.pitchSource = (int) v ("pitchsrc"); p.keysOnly = false;
    p.grainSize = v ("grainsize"); p.spray = v ("spray"); p.focus = v ("focus"); p.space = (int) v ("space"); p.playback = (int) v ("playback");
    p.ringSize = v ("ring"); p.pitchFollow = v ("pitchfollow"); p.imprint = v ("imprint"); p.tilt = v ("tilt"); p.notesInfluence = v ("notesinf");
    p.width = v ("width"); p.spin = v ("spin"); p.nebula = v ("nebula"); p.decay = v ("decay");
    p.learnedWidth = v ("learnwidth");
    p.convMix = v ("cvmix"); p.convLength = v ("cvlen"); p.convRate = v ("cvrate"); p.convPreDelay = v ("cvpre"); p.convFreeze = v ("cvfreeze") > 0.5f;
    p.earTrack = (int) v ("ettrack"); p.earInterval = (int) v ("etint"); p.earGlide = v ("etglide"); p.earConf = v ("etconf"); p.earHold = v ("ethold") > 0.5f;
    p.slowLead = v ("slowlead"); p.slowBpm = v ("slowbpm");   // (1.3 slow dreamer)
    p.ecology = v ("eco") > 0.5f; p.ecoLearned = v ("ecolearn"); p.ecoImagined = v ("ecoimag"); p.ecoLive = v ("ecolive");   // (1.3 ecology)
#if NS_SPATIAL
    p.spatial = true; p.format = (int) v ("sformat"); p.order = (int) v ("sorder") + 1;
    p.follow = v ("follow"); p.span = v ("span"); p.elevSpan = v ("elev"); p.orbit = v ("orbit"); p.distance = v ("distance");
    p.layerSpread = v ("lspread"); p.room = v ("room"); p.early = v ("early"); p.late = v ("late"); p.roomDecay = v ("rdecay");
    p.yaw = v ("yaw") * (float) M_PI / 180; p.sceneTilt = v ("stilt") * (float) M_PI / 180;
    p.roomLearn = v ("roomlearn"); p.wander = v ("wander");
    p.wxSpace = v ("wxspace");
    {
        auto w = [this] (int i) { return wxValue[(size_t) i].load (std::memory_order_relaxed); };
        p.wxWindDir = w (weather::kWindDir); p.wxWind = w (weather::kWind); p.wxGust = w (weather::kGust); p.wxCloud = w (weather::kCloud);
        p.wxRain = std::max (w (weather::kPrecip), 0.5f * w (weather::kPrecipProb)); p.wxVis = w (weather::kVisibility); p.wxPressTrend = w (weather::kPressureTrend);
    }
#endif
}

/** A DAW bounce runs faster than real time: the trainer would fall behind and frames would be dropped from the full
    feed ring. When the host renders offline, wait (bounded) until the brain has taken what this block fed it, so a
    bounce learns what playing it live would have learned. */
void Processor::paceOfflineRender (bool offlineLearning)
{
    if (! isNonRealtime() || offlineLearning || apvts.getRawParameterValue ("listen")->load() < 0.5f) return;
    brain().wake();
    for (int k = 0; k < 400 && brain().backlog() > 1.5; ++k) std::this_thread::sleep_for (std::chrono::microseconds (250));
}

void Processor::processBlock (juce::AudioBuffer<float>& buf, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals nd;
    // what plays: the knobs, through the scenes (preset morph, timeline, recall glide), then the words
    for (int i = 0; i < nParams; ++i) work[(size_t) i] = plist[(size_t) i]->getValue();
    {
        updateTimeline (buf.getNumSamples());
        // the timeline plays while it is on and running (the host's transport, or play); stopped, the knobs play
        TimelinePos tp; tp.active = apvts.getRawParameterValue ("tlon")->load() > 0.5f && tlRunning.load();
        tp.t = tlTime.load(); tp.length = tlLength.load();
        scenes.process (work.data(), buf.getNumSamples() / std::max (1.0, sampleRate), apvts.getRawParameterValue ("pmon")->load() > 0.5f,
                        apvts.getRawParameterValue ("pmorph")->load(), tp);
        for (int i = 0; i < nParams; ++i) tlVals[(size_t) i].store (work[(size_t) i], std::memory_order_relaxed);
        applyWords (buf.getNumSamples());
        applyWeather (buf.getNumSamples());
        applyDrift (buf.getNumSamples());
    }
    for (int i = 0; i < nParams; ++i) eff[(size_t) i].store (work[(size_t) i]);
    readParams (inst->params);
    auto& s = brain().settings;
    s.plasticity = val ("plastic");
    s.sleepRate = val ("sleep");
    s.betaMax = val ("betamax");
    // offline learning: the shared brain is frozen while playing (it is trained on files instead)
    const bool offline = (int) std::lround (val ("learnmode")) == 1;
    s.frozen = offline;
    const int n = buf.getNumSamples();
    // (1.3 slow dreamer) the host's transport: the slow dreamer keeps its beats while it plays
    {
        HostClock hc;
        if (auto* ph = getPlayHead())
            if (auto pos = ph->getPosition())
            {
                hc.playing = pos->getIsPlaying();
                if (auto q = pos->getPpqPosition()) { hc.ppq = *q; hc.valid = true; }
                if (auto b = pos->getBpm()) hc.bpm = *b; else hc.valid = false;
                if (auto ts = pos->getTimeSignature()) hc.beatsPerBar = juce::jlimit (1, 16, ts->numerator);
            }
        inst->setHostClock (hc);
    }
    // (1.3) the host's input: a non-finite sample (an upstream plug-in blowing up) is silenced before anything here
    // hears it — one used to stay in the analysis, the corpus and the filters' states for good
    {
        for (int c = 0; c < buf.getNumChannels(); ++c)
        {
            float* d = buf.getWritePointer (c); int bad = 0;
            for (int k = 0; k < n; ++k) if (! std::isfinite (d[k]) || std::abs (d[k]) > 1.0e4f) { d[k] = 0; ++bad; }
            if (bad > 0) inputNonFinite.fetch_add ((uint64_t) bad, std::memory_order_relaxed);
        }
    }
    const auto blockStart = std::chrono::steady_clock::now();
    struct LoadMeter { Processor& p; std::chrono::steady_clock::time_point t0; int n; ~LoadMeter() {
        const double us = std::chrono::duration<double, std::micro> (std::chrono::steady_clock::now() - t0).count();
        const double budget = 1.0e6 * n / std::max (1.0, p.sampleRate);
        const float l = (float) (us / std::max (1.0, budget));
        p.cpuLoad.store (0.9f * p.cpuLoad.load (std::memory_order_relaxed) + 0.1f * l, std::memory_order_relaxed);
        // the peak holds and decays over about 10 s (a one-off slow block, the first after prepare, does not stay)
        const float pk = p.cpuPeak.load (std::memory_order_relaxed) * (float) std::exp (-(double) n / (10.0 * std::max (1.0, p.sampleRate)));
        p.cpuPeak.store (std::max (pk, l), std::memory_order_relaxed);
        p.blocks.fetch_add (1, std::memory_order_relaxed); } } loadMeter { *this, blockStart, n };
    auto mainIn = getBusBuffer (buf, true, 0);
    const int nIn = getBus (true, 0) != nullptr && getBus (true, 0)->isEnabled() ? mainIn.getNumChannels() : 0;
    const float* inL = nIn > 0 ? mainIn.getReadPointer (0) : silentIn.getReadPointer (0);
    const float* inR = nIn > 1 ? mainIn.getReadPointer (1) : inL;
    if (nIn == 0) silentIn.clear();
    // the radio: what it hears (for match mode), what it plays (the shortwave engine, and the input when chosen)
    {
        const int nb = std::min (n, (int) radioL.size());
        if (radioMatchOn.load()) { for (int i = 0; i < nb; ++i) monoIn[(size_t) i] = 0.5f * (inL[i] + inR[i]); radio->pushInput (monoIn.data(), nb, sampleRate); }
        const int got = radio->isEnabled() ? radio->render (radioL.data(), radioR.data(), nb) : 0;
        if (got == 0) { std::fill (radioL.begin(), radioL.begin() + nb, 0.0f); std::fill (radioR.begin(), radioR.begin() + nb, 0.0f); }
        radioGot.store (got);
        inst->setExternalSource (radioMatchOn.load() ? radioL.data() : nullptr, radioR.data(), radioMatchOn.load() ? nb : 0);
        const int src = (int) std::lround (val ("rdin"));
        if (src == 2 || src == 4)
        {
            // NOAA Weather Radio (an internet relay of the transmitter), decoded and resampled by the weather radio
            if (auto* w = wxrAudio.load()) { if (w->render (radioL.data(), radioR.data(), nb) == 0) { std::fill (radioL.begin(), radioL.begin() + nb, 0.0f); std::fill (radioR.begin(), radioR.begin() + nb, 0.0f); } }
            else { std::fill (radioL.begin(), radioL.begin() + nb, 0.0f); std::fill (radioR.begin(), radioR.begin() + nb, 0.0f); }
        }
        if (src >= 1)
        {
            const float g = juce::Decibels::decibelsToGain (val ("rdlevel"));
            const float keep = src >= 3 ? 1.0f : 0.0f;
            for (int i = 0; i < nb; ++i) { inMixL[(size_t) i] = inL[i] * keep + radioL[(size_t) i] * g; inMixR[(size_t) i] = inR[i] * keep + radioR[(size_t) i] * g; }
            inL = inMixL.data(); inR = inMixR.data();
        }
        const float dryG = val ("rddry");
        inst->setDryAdd (dryG > 0.0005f ? radioL.data() : nullptr, radioR.data(), dryG);
        { const auto mm = juce::FloatVectorOperations::findMinAndMax (radioL.data(), nb); radioPeak.store (std::max (mm.getEnd(), -mm.getStart())); }
    }
    // the snapshots' audio: the last seconds of what the network hears are kept for a snapshot to take; while the
    // timeline plays, the segments' loops are what it hears (or are added to it)
    if (n <= (int) loopL.size())
    {
        inRing.push (inL, inR, n);
        if (scenes.renderInput (inL, inR, loopL.data(), loopR.data(), n, (int) apvts.getRawParameterValue ("tlaudio")->load(), sampleRate))
        { inL = loopL.data(); inR = loopR.data(); }
        float pk = 0;
        for (int i = 0; i < n; ++i) { netTap[(size_t) i] = inL[i]; pk = std::max (pk, std::max (std::abs (inL[i]), std::abs (inR[i]))); }
        netPeak.store (pk);
    }
    // sidechain: when enabled, it is what Neurosonde listens to (learns from, follows)
    const float* scL = nullptr; const float* scR = nullptr;
    if (auto* sc = getBus (true, 1); sc != nullptr && sc->isEnabled() && sc->getNumberOfChannels() > 0)
    {
        auto scBuf = getBusBuffer (buf, true, 1);
        scL = scBuf.getReadPointer (0); scR = scBuf.getNumChannels() > 1 ? scBuf.getReadPointer (1) : scL;
    }
    // the instance writes the output in place; it reads each input sample before writing that sample's output
    float* outL = buf.getWritePointer (0);
    float* outR = buf.getNumChannels() > 1 ? buf.getWritePointer (1) : outL;
    // the instance reads each input sample before writing that sample's output; a sidechain may share memory with
    // the output in some hosts, so copy it first
    if (scL) { silentIn.copyFrom (0, 0, scL, n); silentIn.copyFrom (1, 0, scR, n); scL = silentIn.getReadPointer (0); scR = silentIn.getReadPointer (1); }
#if NS_SPATIAL
    {
        // the input is read before the output is written, segment by segment; with more outputs than inputs the
        // extra channels are free to write. Keep a copy of the input anyway (hosts may alias buffers).
        silentIn.copyFrom (0, 0, inL, n); silentIn.copyFrom (1, 0, inR, n);
        inL = silentIn.getReadPointer (0); inR = silentIn.getReadPointer (1);
        if (scL) { spareSc.copyFrom (0, 0, scL, n); spareSc.copyFrom (1, 0, scR, n); scL = spareSc.getReadPointer (0); scR = spareSc.getReadPointer (1); }
        // never trust the bus alone: some hosts (and auval) hand over fewer channels than the bus reports
        const int nOut = std::min (getBus (false, 0)->getNumberOfChannels(), buf.getNumChannels());
        if (nOut < 2) { buf.clear(); midi.clear(); return; }
        float* outs[64]; for (int c = 0; c < std::min (nOut, 64); ++c) outs[c] = buf.getWritePointer (c);
        // AmbiX: the order follows the bus when it is smaller than the chosen one
        if ((int) apvts.getRawParameterValue ("sformat")->load() == 0) inst->params.order = std::min (inst->params.order, std::max (1, (int) std::floor (std::sqrt ((double) nOut)) - 1));
        inst->setSpatialOutput (outs, std::min (nOut, 64));
        inst->process (inL, inR, outs[0], outs[1], n, {}, scL, scR);
        paceOfflineRender (offline);
        inst->setSpatialOutput (nullptr, 0);
        if (auto* w = writer.load())
        {
            const float* ch[64];
            for (int c = 0; c < captureCh; ++c) ch[c] = c < std::min (nOut, 64) ? outs[c] : silentZero.getReadPointer (0);
            if (n <= silentZero.getNumSamples()) w->write (ch, n);
        }
        for (int c = std::min (nOut, 64); c < buf.getNumChannels(); ++c) buf.clear (c, 0, n);
        midi.clear();
        return;
    }
#endif
    inst->process (inL, inR, outL, outR, n, {}, scL, scR);
    paceOfflineRender (offline);
    if (auto* w = writer.load()) { const float* ch[2] = { outL, outR }; w->write (ch, n); }
    for (int c = 2; c < buf.getNumChannels(); ++c) buf.clear (c, 0, n);
    midi.clear();
}

// ---- factory presets ---------------------------------------------------------------------------------------------
namespace
{
struct Preset
{
    const char* name; const char* notes;
    std::vector<std::pair<const char*, float>> values;   // real (unnormalised) values; choice = index
};
const std::vector<Preset>& presets()
{
    static const std::vector<Preset> p = {
        { "first light", "first light. warm, golden, slow drift over a quiet room.",
          { { "l1on", 1 }, { "l1mode", 0 }, { "l2on", 1 }, { "l2mode", 3 }, { "l3on", 0 }, { "l4on", 0 }, { "combine", 1 }, { "morphsrc", 1 },
            { "lucid", 0.75f }, { "temp", 0.4f }, { "drift", 0.12f }, { "nebula", 0.35f } } },
        { "hydrophone", "underwater, a deep room, wet and slow. pressure.",
          { { "l1on", 1 }, { "l1mode", 1 }, { "l2on", 1 }, { "l2mode", 0 }, { "l3on", 0 }, { "l4on", 0 }, { "combine", 2 }, { "morph", 0.5f },
            { "lucid", 0.5f }, { "temp", 0.6f }, { "drift", 0.2f }, { "nebula", 0.6f }, { "decay", 0.85f }, { "tilt", -0.4f } } },
        { "glass folding", "glass, bright, metal ticks folding over each other. sparse.",
          { { "l1on", 1 }, { "l1mode", 2 }, { "l2on", 1 }, { "l2mode", 4 }, { "l3on", 0 }, { "l4on", 0 }, { "combine", 0 },
            { "playback", 1 }, { "lucid", 0.8f }, { "temp", 0.5f }, { "tilt", 0.4f } } },
        { "tungsten room", "tungsten, sepia, dust on the windows. a memory of a warehouse.",
          { { "l1on", 1 }, { "l1mode", 10 }, { "l2on", 1 }, { "l2mode", 3 }, { "l3on", 1 }, { "l3mode", 0 }, { "l4on", 0 }, { "combine", 1 }, { "morphsrc", 3 },
            { "morphrate", 0.03f }, { "lucid", 0.6f }, { "temp", 0.7f }, { "drift", 0.25f } } },
        { "probe sweep", "probe the stars. signal, wide, a gate somewhere.",
          { { "l1on", 1 }, { "l1mode", 4 }, { "l2on", 1 }, { "l2mode", 1 }, { "l3on", 0 }, { "l4on", 0 }, { "combine", 1 }, { "morphsrc", 2 },
            { "gravity", 0.6f }, { "lucid", 0.3f }, { "temp", 0.6f }, { "width", 1.1f } } },
        { "ear in the dark", "night. the pitch is made in the ear. still.",
          { { "l1on", 1 }, { "l1mode", 5 }, { "l2on", 1 }, { "l2mode", 0 }, { "l3on", 0 }, { "l4on", 0 }, { "combine", 0 },
            { "l2level", 0.35f }, { "lucid", 0.7f }, { "temp", 0.3f }, { "nebula", 0.2f } } },
        { "tanpura memory", "strings, sympathetic, a drone held for a long time. warm.",
          { { "l1on", 1 }, { "l1mode", 6 }, { "l2on", 1 }, { "l2mode", 3 }, { "l3on", 1 }, { "l3mode", 7 }, { "l4on", 0 }, { "combine", 1 }, { "morphsrc", 1 },
            { "lucid", 0.65f }, { "temp", 0.5f }, { "l1char", 0.5f } } },
        { "skipping archive", "an old cd, skipping. broken machine, rough, fast.",
          { { "l1on", 1 }, { "l1mode", 10 }, { "l2on", 1 }, { "l2mode", 8 }, { "l3on", 0 }, { "l4on", 0 }, { "combine", 3 },
            { "l1char", 0.8f }, { "lucid", 0.55f }, { "temp", 0.9f }, { "drift", 0.3f } } },
        { "wormhole", "a wormhole: dense, dark, swirling, vast.",
          { { "l1on", 1 }, { "l1mode", 1 }, { "l2on", 1 }, { "l2mode", 3 }, { "l3on", 1 }, { "l3mode", 8 }, { "l4on", 0 }, { "combine", 2 }, { "morphsrc", 3 },
            { "morphrate", 0.12f }, { "imprint", 0.5f }, { "lucid", 0.2f }, { "temp", 1.2f }, { "drift", 0.5f }, { "spin", 0.4f }, { "nebula", 0.55f } } },
        { "uncanny valley", "half learned. the network's own voice, semi-congealed, failing to mimic.",
          { { "l1on", 1 }, { "l1mode", 1 }, { "l2on", 1 }, { "l2mode", 9 }, { "l3on", 0 }, { "l4on", 0 }, { "combine", 1 }, { "morphsrc", 1 },
            { "lucid", 0.45f }, { "temp", 1.5f }, { "drift", 0.35f }, { "plastic", 0.3f }, { "l1char", 0.9f } } },
    };
    return p;
}
}
int Processor::getNumPrograms() { return (int) presets().size(); }
const juce::String Processor::getProgramName (int i) { return juce::isPositiveAndBelow (i, (int) presets().size()) ? juce::String (presets()[(size_t) i].name) : juce::String(); }
void Processor::setCurrentProgram (int i)
{
    if (! juce::isPositiveAndBelow (i, (int) presets().size())) return;
    currentProgram = i;
    recallPreset (presets()[(size_t) i].name);
}

// ---- the parameter table: every parameter in order, its steps, whether scenes move it ---------------------------------
void Processor::buildParamTable()
{
    std::vector<ParamMeta> meta;
    for (auto* prm : getParameters())
        if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (prm))
        {
            ParamMeta m; m.id = r->getParameterID();
            if (auto* c = dynamic_cast<juce::AudioParameterChoice*> (r)) m.steps = c->choices.size();
            else if (dynamic_cast<juce::AudioParameterBool*> (r)) m.steps = 2;
            static const juce::StringArray fixed { "learnmode", "epochs", "listen", "plastic", "sleep", "betamax", "sformat", "sorder" };
            m.morphable = ! fixed.contains (m.id) && ! m.id.startsWith ("pm") && ! m.id.startsWith ("tl") && ! m.id.startsWith ("nr") && ! m.id.startsWith ("rd")
                       && ! m.id.startsWith ("wx");
            // a snapshot keeps every parameter but the timeline's and the preset morph's own, the bus layout, and the
            // words' own controls (influence, reading): the words are a layer on top of the timeline, never switched by it
            m.captured = ! m.id.startsWith ("tl") && ! m.id.startsWith ("pm") && m.id != "sformat" && m.id != "sorder"
                      && ! m.id.startsWith ("nr") && m.id != "notesinf";
            pindex[m.id.toStdString()] = (int) plist.size();
            plist.push_back (r); meta.push_back (m);
        }
    nParams = (int) plist.size();
    eff.reset (new std::atomic<float>[(size_t) nParams]);
    for (int i = 0; i < nParams; ++i) eff[(size_t) i].store (plist[(size_t) i]->getValue());
    work.assign ((size_t) nParams, 0.0f);
    tlVals.reset (new std::atomic<float>[(size_t) nParams]);
    for (int i = 0; i < nParams; ++i) tlVals[(size_t) i].store (plist[(size_t) i]->getValue());
    scenes.init (std::move (meta));
    initDrift(); idxTemp = paramIndex ("temp");
    for (int k = 0; k < Synth::kLayers && k < 4; ++k)
    {
        int q = 0;
        for (auto* w : { "on", "mode", "level", "pan", "char" }) layerIdx[(size_t) k][(size_t) q++] = paramIndex (lid (k, w));
    }
    for (int k = 0; k < kWxSlots; ++k) { wxSource[(size_t) k].store (-1); wxTarget[(size_t) k].store (-1); wxAmt[(size_t) k] = apvts.getRawParameterValue ("wx" + juce::String (k + 1) + "amt"); }
    for (auto& v : wxValue) v.store (0.0f);
    // the word engine's view of the parameters
    for (int i = 0; i < nParams; ++i)
    {
        words::ParamInfo pi; pi.id = plist[(size_t) i]->getParameterID().toStdString();
        // the effects after the synthesis (the nebula, the neural convolution) are not the words' to move
        if (pi.id == "nebula" || pi.id == "decay" || pi.id.rfind ("cv", 0) == 0) pi.id = "(not steered) " + pi.id;
        // the pages that are not the sound's colour (gain, notes, timeline, corpus, radio): only with "words reach every page"
        {
            const auto& id = pi.id; auto pre = [&] (const char* p) { return id.rfind (p, 0) == 0; };
            wordPageOnly.push_back (pre ("nr") || id == "notesinf" || pre ("pm") || pre ("tl") || pre ("rd") || pre ("sw") || pre ("wx")
                                    || id == "epochs" || id == "playback" || id == "space"
                                    || id == "ingain" || id == "out" || id == "mix" || id == "match" || id == "autogain" || id == "limiter" || id == "ceiling");
        }
        const auto& m = scenes.params()[(size_t) i];
        pi.kind = m.steps == 2 && dynamic_cast<juce::AudioParameterBool*> (plist[(size_t) i]) ? words::kBoolParam : m.steps > 1 ? words::kChoiceParam : words::kFloatParam;
        pi.nChoices = std::max (0, m.steps); pi.defaultNorm = plist[(size_t) i]->getDefaultValue();
        wordParamList.push_back (pi);
    }
    wordOffsets.assign ((size_t) nParams, 0.0f); wordChoice.assign ((size_t) nParams, -1);
}

Sound Processor::knobs() const
{
    Sound s ((size_t) nParams);
    for (int i = 0; i < nParams; ++i) s[(size_t) i] = plist[(size_t) i]->getValue();
    return s;
}

void Processor::applySound (const Sound& s, double glideSeconds, bool all)
{
    if ((int) s.size() != nParams) return;
    scenes.requestGlide (glideSeconds);   // first: the glide starts from what is playing now
    const auto& meta = scenes.params();
    for (int i = 0; i < nParams; ++i)
        if ((all ? meta[(size_t) i].captured : meta[(size_t) i].morphable) && std::abs (plist[(size_t) i]->getValue() - s[(size_t) i]) > 1e-7f)
        {
            plist[(size_t) i]->beginChangeGesture(); plist[(size_t) i]->setValueNotifyingHost (s[(size_t) i]); plist[(size_t) i]->endChangeGesture();
        }
}

std::unique_ptr<juce::XmlElement> Processor::soundToXml (const Sound& s, bool all) const
{
    auto x = std::make_unique<juce::XmlElement> ("SOUND");
    const auto& meta = scenes.params();
    for (int i = 0; i < nParams && i < (int) s.size(); ++i)
        if (all ? meta[(size_t) i].captured : meta[(size_t) i].morphable)
        {
            auto* p = x->createNewChildElement ("P");
            p->setAttribute ("id", meta[(size_t) i].id);
            p->setAttribute ("v", (double) plist[(size_t) i]->convertFrom0to1 (s[(size_t) i]));
        }
    return x;
}

Sound Processor::soundFromXml (const juce::XmlElement& x, const Sound* base) const
{
    Sound s ((size_t) nParams);
    for (int i = 0; i < nParams; ++i) s[(size_t) i] = base != nullptr && (int) base->size() == nParams ? (*base)[(size_t) i] : plist[(size_t) i]->getDefaultValue();
    for (auto* p : x.getChildWithTagNameIterator ("P"))
    {
        const int i = paramIndex (p->getStringAttribute ("id"));
        if (i >= 0) s[(size_t) i] = juce::jlimit (0.0f, 1.0f, plist[(size_t) i]->convertTo0to1 ((float) p->getDoubleAttribute ("v")));
    }
    return s;
}

// ---- presets: the factory's (in the code) and the user's (files) ------------------------------------------------------
Sound Processor::factorySound (int index) const
{
    Sound s ((size_t) nParams);
    for (int i = 0; i < nParams; ++i) s[(size_t) i] = plist[(size_t) i]->getDefaultValue();
    if (juce::isPositiveAndBelow (index, (int) presets().size()))
        for (auto& [id, v] : presets()[(size_t) index].values)
            if (const int i = paramIndex (id); i >= 0) s[(size_t) i] = plist[(size_t) i]->convertTo0to1 (v);
    return s;
}

std::vector<Processor::PresetInfo> Processor::presetList() const
{
    std::vector<PresetInfo> v;
    for (auto& p : presets()) v.push_back ({ p.name, false });
    auto files = presetFolder().findChildFiles (juce::File::findFiles, false, "*.nspreset");
    files.sort();
    for (auto& f : files) v.push_back ({ f.getFileNameWithoutExtension(), true });
    return v;
}

Sound Processor::presetSound (const juce::String& name) const
{
    for (size_t i = 0; i < presets().size(); ++i) if (name == presets()[i].name) return factorySound ((int) i);
    if (auto x = juce::XmlDocument::parse (presetFolder().getChildFile (juce::File::createLegalFileName (name) + ".nspreset")))
        if (auto* snd = x->getChildByName ("SOUND")) return soundFromXml (*snd);
    return {};
}

bool Processor::recallPreset (const juce::String& name)
{
    juce::String text; bool found = false;
    std::unique_ptr<juce::XmlElement> song;
    for (size_t i = 0; i < presets().size(); ++i)
        if (name == presets()[i].name) { text = presets()[i].notes; currentProgram = (int) i; found = true; }
    if (! found)
    {
        auto x = juce::XmlDocument::parse (presetFolder().getChildFile (juce::File::createLegalFileName (name) + ".nspreset"));
        if (! x) return false;
        text = x->getStringAttribute ("notes"); found = true;
        if (auto* e = x->getChildByName ("NSSONG")) song = std::make_unique<juce::XmlElement> (*e);
    }
    const auto s = presetSound (name);
    if (s.empty()) return false;
    if (song) { songFromXml (*song); currentSong = {}; }   // a preset saved with snapshots brings them (and its timeline) back
    applySound (s, apvts.getRawParameterValue ("pmglide")->load());
    setNotes (text);
    currentPresetName = name;
    if (auto* ed = dynamic_cast<Editor*> (getActiveEditor())) ed->notesChangedExternally();
    updateHostDisplay (ChangeDetails().withProgramChanged (true));
    return true;
}

bool Processor::saveUserPreset (const juce::String& name)
{
    const auto clean = juce::File::createLegalFileName (name.trim());
    if (clean.isEmpty()) return false;
    presetFolder().createDirectory();
    juce::XmlElement x ("NSPRESET");
    x.setAttribute ("name", name.trim()); x.setAttribute ("notes", notes); x.setAttribute ("version", 1);
    x.addChildElement (soundToXml (knobs()).release());
    if (! snapshots.empty()) x.addChildElement (songToXml().release());   // the snapshots (with their audio) and the timeline
    const bool ok = x.writeTo (presetFolder().getChildFile (clean + ".nspreset"));
    if (ok) currentPresetName = name.trim();
    return ok;
}

bool Processor::deleteUserPreset (const juce::String& name)
{
    auto f = presetFolder().getChildFile (juce::File::createLegalFileName (name) + ".nspreset");
    return f.existsAsFile() && f.deleteFile();
}

void Processor::setMorphEnds (const juce::String& a, const juce::String& b)
{
    morphA = a; morphB = b;
    scenes.publishAB (presetSound (a), presetSound (b));
}

// ---- snapshots, the timeline, songs -------------------------------------------------------------------------------------
int Processor::addSnapshot (const juce::String& name)
{
    if ((int) snapshots.size() >= SceneEngine::kMaxSnaps) return -1;
    SoundSnapshot sn; sn.name = name.isNotEmpty() ? name : "snapshot " + juce::String ((int) snapshots.size() + 1);
    sn.sound = knobs();
    sn.audio = inRing.takeLoop (kSnapLoopSeconds);   // (none when the input was silent)
    snapshots.push_back (sn);
    publishScenes();
    return (int) snapshots.size() - 1;
}
void Processor::updateSnapshot (int index)
{
    if (! juce::isPositiveAndBelow (index, (int) snapshots.size())) return;
    auto& sn = snapshots[(size_t) index];
    sn.sound = knobs();
    if (auto a = inRing.takeLoop (kSnapLoopSeconds)) { sn.audio = a; sn.playable = nullptr; }
    publishScenes();
}
void Processor::deleteSnapshot (int index)
{
    if (! juce::isPositiveAndBelow (index, (int) snapshots.size())) return;
    snapshots.erase (snapshots.begin() + index);
    std::vector<Segment> keep;
    for (auto g : segments) { if (g.snap == index) continue; if (g.snap > index) --g.snap; keep.push_back (g); }
    segments = keep;
    publishScenes();
}
void Processor::recallSnapshot (int index)
{
    if (juce::isPositiveAndBelow (index, (int) snapshots.size())) applySound (snapshots[(size_t) index].sound, apvts.getRawParameterValue ("pmglide")->load(), true);
}
void Processor::renameSnapshot (int index, const juce::String& name) { if (juce::isPositiveAndBelow (index, (int) snapshots.size())) snapshots[(size_t) index].name = name; }
void Processor::setSegments (std::vector<Segment> s)
{
    if ((int) s.size() > SceneEngine::kMaxSegs) s.resize ((size_t) SceneEngine::kMaxSegs);
    segments = std::move (s); publishScenes();
}
void Processor::publishScenes()
{
    std::vector<Sound> s; std::vector<const SnapAudio*> loops;
    const double sr = sampleRate;
    for (auto& sn : snapshots)
    {
        s.push_back (sn.sound);
        if (sn.audio != nullptr && (sn.playable == nullptr || std::abs (sn.playable->rate - sr) > 1e-6)) sn.playable = resampleLoop (*sn.audio, sr);
        if (sn.audio == nullptr) sn.playable = nullptr;
        loops.push_back (sn.playable.get());
        // kept alive until the audio thread has let go of it
        if (sn.playable != nullptr && std::find (loopKeep.begin(), loopKeep.end(), sn.playable) == loopKeep.end()) loopKeep.push_back (sn.playable);
    }
    publishedRate = sr;
    scenes.publishSnapshots (s, loops);
    scenes.publishSegments (TimelineMap::build (segments, std::max (1.0, (double) apvts.getRawParameterValue ("tllen")->load()), (int) snapshots.size()));
    publishedLength = apvts.getRawParameterValue ("tllen")->load();
}

/** the knobs follow the timeline while it plays: every parameter a snapshot keeps is set to what the timeline plays
    (before the words), so the controls move with it; stopped, nothing is written. Also: a new sample rate or timeline
    length republishes, and loops the audio thread no longer holds are let go. */
void Processor::followTimeline()
{
    if (std::abs (publishedRate - sampleRate) > 1e-6 || std::abs (publishedLength - apvts.getRawParameterValue ("tllen")->load()) > 1e-6) publishScenes();
    if (scenes.audioHasSeenLatest() && loopKeep.size() > snapshots.size())
    {
        std::vector<SnapAudioPtr> keep;
        for (auto& sn : snapshots) if (sn.playable != nullptr) keep.push_back (sn.playable);
        loopKeep = keep;
    }
    if (! scenes.timelineIsActive()) return;
    const auto& meta = scenes.params();
    for (int i = 0; i < nParams; ++i)
    {
        if (! meta[(size_t) i].captured) continue;
        const float v = tlVals[(size_t) i].load (std::memory_order_relaxed);
        if (std::abs (plist[(size_t) i]->getValue() - v) > 1e-6f) plist[(size_t) i]->setValueNotifyingHost (v);
    }
}

/** the timeline's clock, in seconds: the host's (its time position is the timeline's, coming round past the end) or
    its own (play / rewind) */
void Processor::updateTimeline (int numSamples)
{
    const double len = std::max (1.0, (double) apvts.getRawParameterValue ("tllen")->load());
    tlLength.store (len);
    double hostT = 0; bool hostPlaying = false, haveHost = false;
    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
        {
            if (auto t = pos->getTimeInSeconds()) { hostT = *t; haveHost = true; }
            else if (auto q = pos->getPpqPosition()) { if (auto b = pos->getBpm(); b && *b > 1) { hostT = *q * 60.0 / *b; haveHost = true; } }
            hostPlaying = pos->getIsPlaying();
        }
    const bool hostSync = (int) apvts.getRawParameterValue ("tlsync")->load() == 0 && haveHost;
    if (hostSync)
    {
        double t = std::fmod (hostT, len); if (t < 0) t += len;
        tlTime.store (t); tlRunning.store (hostPlaying);
    }
    else
    {
        const bool run = apvts.getRawParameterValue ("tlplay")->load() > 0.5f;
        if (rewindReq.exchange (false)) freeTime = 0;
        if (run) freeTime += numSamples / std::max (1.0, sampleRate);
        freeTime = std::fmod (freeTime, len);
        tlTime.store (freeTime); tlRunning.store (run);
    }
}
void Processor::rewindTimeline() { rewindReq.store (true); }

juce::String Processor::audioToBase64 (const SnapAudio& a)
{
    { const juce::SpinLock::ScopedLockType l (a.saved.lock); if (a.saved.text.isNotEmpty()) return a.saved.text; }
    juce::MemoryBlock mb;
    {
        std::unique_ptr<juce::OutputStream> os = std::make_unique<juce::MemoryOutputStream> (mb, false);
        juce::FlacAudioFormat flac;
        auto w = flac.createWriterFor (os, juce::AudioFormatWriterOptions().withSampleRate (a.rate).withNumChannels (2).withBitsPerSample (24));
        if (! w) return {};
        juce::AudioBuffer<float> clipped (a.buf);   // (FLAC is integer: keep inside full scale)
        for (int c = 0; c < clipped.getNumChannels(); ++c) juce::FloatVectorOperations::clip (clipped.getWritePointer (c), clipped.getReadPointer (c), -1.0f, 1.0f, clipped.getNumSamples());
        w->writeFromAudioSampleBuffer (clipped, 0, clipped.getNumSamples());
    }
    auto text = mb.toBase64Encoding();
    { const juce::SpinLock::ScopedLockType l (a.saved.lock); a.saved.text = text; }
    return text;
}
SnapAudioPtr Processor::audioFromBase64 (const juce::String& b64, double rate)
{
    juce::MemoryBlock mb;
    if (! mb.fromBase64Encoding (b64) || mb.getSize() == 0) return nullptr;
    juce::FlacAudioFormat flac;
    std::unique_ptr<juce::AudioFormatReader> r (flac.createReaderFor (new juce::MemoryInputStream (mb, false), true));
    if (! r || r->lengthInSamples <= 0 || r->lengthInSamples > (juce::int64) (600 * std::max (8000.0, r->sampleRate))) return nullptr;
    auto a = std::make_shared<SnapAudio>();
    a->rate = r->sampleRate > 0 ? r->sampleRate : rate;
    a->buf.setSize (2, (int) r->lengthInSamples);
    r->read (&a->buf, 0, (int) r->lengthInSamples, 0, true, true);
    if (r->numChannels == 1) a->buf.copyFrom (1, 0, a->buf, 0, 0, a->buf.getNumSamples());
    a->makeOverview();
    a->saved.text = b64;   // (saved again as it came)
    return a;
}

std::unique_ptr<juce::XmlElement> Processor::songToXml() const
{
    auto x = std::make_unique<juce::XmlElement> ("NSSONG");
    x->setAttribute ("version", 2);   // 2: segments in seconds, snapshots with every parameter and their audio
    for (auto* id : { "tllen", "tlmode", "tlsync", "tlaudio" }) x->setAttribute (id, (double) apvts.getRawParameterValue (id)->load());
    for (auto& s : snapshots)
    {
        auto* e = x->createNewChildElement ("SNAP"); e->setAttribute ("name", s.name); e->addChildElement (soundToXml (s.sound, true).release());
        if (s.audio != nullptr)
        {
            auto* au = e->createNewChildElement ("AUDIO");
            au->setAttribute ("rate", s.audio->rate); au->setAttribute ("length", s.audio->length()); au->setAttribute ("format", "flac24");
            au->addTextElement (audioToBase64 (*s.audio));
        }
    }
    for (auto& g : segments)
    {
        auto* e = x->createNewChildElement ("SEG");
        e->setAttribute ("start", g.start); e->setAttribute ("len", g.len); e->setAttribute ("snap", g.snap);
        e->setAttribute ("cut", g.cut ? 1 : 0); e->setAttribute ("glide", g.glide);
    }
    for (auto& sp : spaceSnaps)
    {
        auto* e = x->createNewChildElement ("SPACE"); e->setAttribute ("name", sp.name);
        for (auto& [id, v] : sp.values) { auto* p = e->createNewChildElement ("P"); p->setAttribute ("id", id); p->setAttribute ("v", (double) v); }
    }
    return x;
}
void Processor::songFromXml (const juce::XmlElement& x)
{
    snapshots.clear(); segments.clear();
    const auto base = knobs();   // (an old song's snapshots kept fewer parameters: the rest stay where they are)
    for (auto* e : x.getChildWithTagNameIterator ("SNAP"))
        if (auto* snd = e->getChildByName ("SOUND"))
        {
            SoundSnapshot sn; sn.name = e->getStringAttribute ("name"); sn.sound = soundFromXml (*snd, &base);
            if (auto* au = e->getChildByName ("AUDIO")) sn.audio = audioFromBase64 (au->getAllSubText().trim(), au->getDoubleAttribute ("rate", 48000));
            snapshots.push_back (sn);
        }
    auto setP = [this] (const char* id, double v) { if (auto* r = apvts.getParameter (id)) r->setValueNotifyingHost (r->convertTo0to1 ((float) v)); };
    if (x.getIntAttribute ("version", 1) >= 2)
    {
        for (auto* id : { "tllen", "tlmode", "tlsync", "tlaudio" }) if (x.hasAttribute (id)) setP (id, x.getDoubleAttribute (id));
        for (auto* e : x.getChildWithTagNameIterator ("SEG"))
        {
            Segment g; g.start = std::max (0.0, e->getDoubleAttribute ("start")); g.len = std::max (0.05, e->getDoubleAttribute ("len", 4));
            g.snap = e->getIntAttribute ("snap"); g.cut = e->getIntAttribute ("cut") != 0; g.glide = std::max (0.0, e->getDoubleAttribute ("glide", 2));
            segments.push_back (g);
        }
    }
    else
    {
        // an old song: markers on beats (4/4 bars at the old tempo) become segments in seconds, each lasting until the
        // next marker; "morph" glides over the first half of each, "cut" cuts
        const double bpm = x.hasAttribute ("tlbpm") ? juce::jlimit (20.0, 300.0, x.getDoubleAttribute ("tlbpm")) : 120.0, spb = 60.0 / bpm;
        const double lenS = juce::jlimit (4.0, 600.0, (x.hasAttribute ("tllen") ? x.getDoubleAttribute ("tllen") : 8.0) * 4.0 * spb);
        const bool cut = x.getIntAttribute ("tlmode") == 1;
        setP ("tllen", lenS);
        if (x.hasAttribute ("tlmode")) setP ("tlmode", cut ? 1 : 0);
        if (x.hasAttribute ("tlsync")) setP ("tlsync", x.getDoubleAttribute ("tlsync"));
        std::vector<std::pair<double, int>> mk;
        for (auto* e : x.getChildWithTagNameIterator ("MARK")) mk.push_back ({ e->getDoubleAttribute ("beat") * spb, e->getIntAttribute ("snap") });
        std::sort (mk.begin(), mk.end());
        for (size_t k = 0; k < mk.size(); ++k)
        {
            if (mk[k].first >= lenS) continue;
            const double end = k + 1 < mk.size() ? std::min (lenS, mk[k + 1].first) : lenS;
            if (end - mk[k].first < 0.01) continue;
            Segment g; g.start = mk[k].first; g.len = end - g.start; g.snap = mk[k].second; g.cut = cut; g.glide = cut ? 0.0 : 0.5 * g.len;
            segments.push_back (g);
        }
    }
    spaceSnaps.clear();
    for (auto* e : x.getChildWithTagNameIterator ("SPACE"))
    {
        SpaceSnapshot sp; sp.name = e->getStringAttribute ("name");
        for (auto* p : e->getChildWithTagNameIterator ("P")) sp.values.push_back ({ p->getStringAttribute ("id"), (float) p->getDoubleAttribute ("v") });
        spaceSnaps.push_back (sp);
    }
    setSegments (segments);
}
juce::StringArray Processor::songList() const
{
    juce::StringArray s;
    for (auto& f : songFolder().findChildFiles (juce::File::findFiles, false, "*.nssong")) s.add (f.getFileNameWithoutExtension());
    s.sort (true);
    return s;
}
bool Processor::saveSong (const juce::String& name)
{
    const auto clean = juce::File::createLegalFileName (name.trim());
    if (clean.isEmpty()) return false;
    songFolder().createDirectory();
    auto x = songToXml(); x->setAttribute ("name", name.trim());
    const bool ok = x->writeTo (songFolder().getChildFile (clean + ".nssong"));
    if (ok) currentSong = name.trim();
    return ok;
}
bool Processor::recallSong (const juce::String& name)
{
    auto x = juce::XmlDocument::parse (songFolder().getChildFile (juce::File::createLegalFileName (name) + ".nssong"));
    if (! x || ! x->hasTagName ("NSSONG")) return false;
    songFromXml (*x); currentSong = name;
    return true;
}
bool Processor::deleteSong (const juce::String& name)
{
    auto f = songFolder().getChildFile (juce::File::createLegalFileName (name) + ".nssong");
    if (! f.existsAsFile()) return false;
    if (currentSong == name) currentSong = {};
    return f.deleteFile();
}

// ---- capture -------------------------------------------------------------------------------------------------------
void Processor::toggleCapture()
{
    const juce::ScopedLock l (captureLock);
    if (auto* w = writer.exchange (nullptr))
    {
        juce::Thread::sleep (30);   // let the audio thread finish a block that may still hold it
        threaded.reset(); (void) w;
        return;
    }
    auto dir = outputFolder(); dir.createDirectory();
    // Space records every output channel (AmbiX keeps ACN order, SN3D: the file name says the order)
    captureCh = NS_SPATIAL ? juce::jlimit (2, 64, getTotalNumOutputChannels()) : 2;
    juce::String tag;
#if NS_SPATIAL
    {
        const int fmt = (int) apvts.getRawParameterValue ("sformat")->load();
        static const char* names[] = { "ambix", "binaural", "stereo", "quad", "5.1", "7.1.4" };
        tag = juce::String (" ") + names[juce::jlimit (0, 5, fmt)];
        if (fmt == 0) tag << " o" << (int) std::floor (std::sqrt ((double) captureCh) - 1) << " acn sn3d";
    }
#endif
    lastCapture = dir.getNonexistentChildFile ("capture " + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H.%M.%S") + tag, ".wav");
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::OutputStream> os (lastCapture.createOutputStream());
    if (! os) return;
    auto* w = wav.createWriterFor (os.release(), sampleRate, (unsigned int) captureCh, 24, {}, 0);
    if (! w) return;
    if (! captureThread.isThreadRunning()) captureThread.startThread();
    threaded = std::make_unique<juce::AudioFormatWriter::ThreadedWriter> (w, captureThread, 1 << 17);
    writer.store (threaded.get());
}

// ---- state ------------------------------------------------------------------------------------------------------
void Processor::getStateInformation (juce::MemoryBlock& dest)
{
    auto st = apvts.copyState();
    st.setProperty ("notes", notes, nullptr);
    juce::StringArray r; for (int x : route) r.add (juce::String (x));
    st.setProperty ("route", r.joinIntoString (","), nullptr);
    st.setProperty ("program", currentProgram, nullptr);   // the preset's name comes back with the session
    st.setProperty ("presetName", currentPresetName, nullptr);
    st.setProperty ("uiW", editorW.load(), nullptr); st.setProperty ("uiH", editorH.load(), nullptr);
    st.setProperty ("morphA", morphA, nullptr); st.setProperty ("morphB", morphB, nullptr);
    st.setProperty ("song", currentSong, nullptr);
    { juce::StringArray ex; for (int i = 0; i < nParams; ++i) if (mdExcluded[(size_t) i].load()) ex.add (plist[(size_t) i]->getParameterID()); st.setProperty ("mdexcl", ex.joinIntoString (","), nullptr); }
    auto xml = st.createXml();
    if (! xml) return;
    xml->addChildElement (songToXml().release());          // the snapshots and the timeline live in the session
    xml->addChildElement (new juce::XmlElement (radioStateXml()));
    {
        auto* wm = xml->createNewChildElement ("WXMAP");
        for (int k = 0; k < kWxSlots; ++k)
        { auto* e = wm->createNewChildElement ("SLOT"); e->setAttribute ("source", wxSource[(size_t) k].load()); e->setAttribute ("target", wxTargetId[(size_t) k]); }
    }
    if (hub13) xml->addChildElement (hub13->toXml().release());   // (1.3 words: the text sources, the wire's reading, describe / lexicon view)
    copyXmlToBinary (*xml, dest);
}
void Processor::setStateInformation (const void* d, int size)
{
    if (auto xml = getXmlFromBinary (d, size))
    {
        std::unique_ptr<juce::XmlElement> song, radioXml;
        if (auto* e = xml->getChildByName ("NSSONG")) { song = std::make_unique<juce::XmlElement> (*e); xml->removeChildElement (e, true); }
        if (auto* e = xml->getChildByName ("RADIO")) { radioXml = std::make_unique<juce::XmlElement> (*e); xml->removeChildElement (e, true); }
        std::unique_ptr<juce::XmlElement> words13;   // (1.3 words)
        if (auto* e = xml->getChildByName ("WORDS13")) { words13 = std::make_unique<juce::XmlElement> (*e); xml->removeChildElement (e, true); }
        for (int k = 0; k < kWxSlots; ++k) setWeatherMap (k, -1, {});
        if (auto* e = xml->getChildByName ("WXMAP"))
        {
            int k = 0;
            for (auto* sl : e->getChildWithTagNameIterator ("SLOT")) { if (k < kWxSlots) setWeatherMap (k, sl->getIntAttribute ("source", -1), sl->getStringAttribute ("target")); ++k; }
            xml->removeChildElement (e, true);
        }
        auto st = juce::ValueTree::fromXml (*xml);
        if (! st.isValid()) return;
        setNotes (st.getProperty ("notes").toString());
        std::vector<int> r; for (auto& t : juce::StringArray::fromTokens (st.getProperty ("route").toString(), ",", "")) if (t.isNotEmpty()) r.push_back (t.getIntValue());
        setRoute (r);
        // only the index: the parameters in the state already hold the sound (applying the preset would undo edits)
        currentProgram = juce::jlimit (0, std::max (0, getNumPrograms() - 1), (int) st.getProperty ("program", 0));
        currentPresetName = st.getProperty ("presetName").toString();
        if ((int) st.getProperty ("uiW", 0) >= 640 && (int) st.getProperty ("uiH", 0) >= 400) { editorW = (int) st.getProperty ("uiW"); editorH = (int) st.getProperty ("uiH"); }
        const juce::String a = st.getProperty ("morphA").toString(), b = st.getProperty ("morphB").toString();
        currentSong = st.getProperty ("song").toString();
        for (int i = 0; i < nParams; ++i) mdExcluded[(size_t) i] = false;
        for (auto& t : juce::StringArray::fromTokens (st.getProperty ("mdexcl").toString(), ",", "")) setDriftExcluded (t, true);
        for (auto* id : { "notes", "route", "program", "presetName", "morphA", "morphB", "song" }) st.removeProperty (id, nullptr);
        apvts.replaceState (st);
        if (song) songFromXml (*song); else { snapshots.clear(); segments.clear(); publishScenes(); }
        if (radioXml) setRadioStateXml (*radioXml);
        if (words13 && hub13) hub13->fromXml (*words13);   // (1.3 words)
        setMorphEnds (a, b);
        if (auto* ed = dynamic_cast<Editor*> (getActiveEditor())) ed->notesChangedExternally();
        updateHostDisplay (ChangeDetails().withProgramChanged (true));
    }
}

// ---- journal: journal.xml next to the brain (the old journal.txt is taken in once) ----------------------------------
namespace
{
struct JournalFile
{
    juce::File file;
    juce::InterProcessLock ipl { "neurosonde-journal" };
    std::unique_ptr<juce::XmlElement> load (const juce::File& legacy)
    {
        if (auto x = juce::XmlDocument::parse (file); x && x->hasTagName ("JOURNAL")) return x;
        auto x = std::make_unique<juce::XmlElement> ("JOURNAL");
        if (legacy.existsAsFile())
        {
            juce::StringArray lines; legacy.readLines (lines); lines.removeEmptyStrings();
            juce::int64 id = 1;
            for (auto& l : lines)
            {
                auto p = juce::StringArray::fromTokens (l, "\t", "");
                auto* e = x->createNewChildElement ("ENTRY");
                e->setAttribute ("id", juce::String (id++)); e->setAttribute ("time", p[0]); e->setAttribute ("steps", p[1]);
                e->createNewChildElement ("NOTES")->addTextElement (p[2]);
            }
        }
        return x;
    }
};
}

std::vector<Processor::JournalEntry> Processor::journalEntries() const
{
    JournalFile jf; jf.file = juce::File (juce::String (brain().folder())).getChildFile ("journal.xml");
    const juce::InterProcessLock::ScopedLockType l (jf.ipl);
    auto x = jf.load (jf.file.getSiblingFile ("journal.txt"));
    std::vector<JournalEntry> v;
    for (auto* e : x->getChildWithTagNameIterator ("ENTRY"))
    {
        JournalEntry j; j.id = e->getStringAttribute ("id").getLargeIntValue(); j.time = e->getStringAttribute ("time");
        j.steps = e->getStringAttribute ("steps").getLargeIntValue();
        if (auto* nn = e->getChildByName ("NOTES")) j.notes = nn->getAllSubText();
        j.title = j.notes.upToFirstOccurrenceOf ("\n", false, false).trim().substring (0, 80);
        if (auto* snd = e->getChildByName ("SOUND")) j.sound = snd->toString (juce::XmlElement::TextFormat().singleLine().withoutHeader());
        v.push_back (j);
    }
    std::reverse (v.begin(), v.end());
    return v;
}

juce::int64 Processor::journalSave()
{
    JournalFile jf; jf.file = juce::File (juce::String (brain().folder())).getChildFile ("journal.xml");
    juce::int64 id = 0;
    {
        const juce::InterProcessLock::ScopedLockType l (jf.ipl);
        auto x = jf.load (jf.file.getSiblingFile ("journal.txt"));
        id = juce::Time::currentTimeMillis();
        for (auto* e : x->getChildWithTagNameIterator ("ENTRY")) id = std::max (id, e->getStringAttribute ("id").getLargeIntValue() + 1);
        auto* e = x->createNewChildElement ("ENTRY");
        e->setAttribute ("id", juce::String (id)); e->setAttribute ("time", juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H:%M"));
        e->setAttribute ("steps", juce::String ((juce::int64) brain().stats.vaeSteps.load()));
        e->createNewChildElement ("NOTES")->addTextElement (notes);
        e->addChildElement (soundToXml (knobs()).release());
        if (hub13) e->addChildElement (hub13->heardXml (id).release());   // (1.3 words: the sound it was written with, for the personal lexicon)
        if (! x->writeTo (jf.file)) return 0;
    }
    if (hub13) hub13->journalChanged();   // (1.3 words)
    if (notes.trim().isNotEmpty()) brain().remember (notes.upToFirstOccurrenceOf ("\n", false, false).substring (0, 60).toStdString());
    return id;
}

bool Processor::journalOverwrite (juce::int64 id)
{
    JournalFile jf; jf.file = juce::File (juce::String (brain().folder())).getChildFile ("journal.xml");
    const juce::InterProcessLock::ScopedLockType l (jf.ipl);
    auto x = jf.load (jf.file.getSiblingFile ("journal.txt"));
    for (auto* e : x->getChildWithTagNameIterator ("ENTRY"))
        if (e->getStringAttribute ("id").getLargeIntValue() == id)
        {
            e->deleteAllChildElements();
            e->setAttribute ("time", juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H:%M"));
            e->setAttribute ("steps", juce::String ((juce::int64) brain().stats.vaeSteps.load()));
            e->createNewChildElement ("NOTES")->addTextElement (notes);
            e->addChildElement (soundToXml (knobs()).release());
            if (hub13) { e->addChildElement (hub13->heardXml (id).release()); hub13->journalChanged(); }   // (1.3 words)
            return x->writeTo (jf.file);
        }
    return false;
}

bool Processor::journalDelete (juce::int64 id)
{
    JournalFile jf; jf.file = juce::File (juce::String (brain().folder())).getChildFile ("journal.xml");
    const juce::InterProcessLock::ScopedLockType l (jf.ipl);
    auto x = jf.load (jf.file.getSiblingFile ("journal.txt"));
    for (auto* e : x->getChildWithTagNameIterator ("ENTRY"))
        if (e->getStringAttribute ("id").getLargeIntValue() == id)
        {
            if (hub13) { juce::File (juce::String (brain().folder())).getChildFile ("journal").getChildFile (juce::String (id) + ".flac").deleteFile(); hub13->journalChanged(); }   // (1.3 words)
            x->removeChildElement (e, true); return x->writeTo (jf.file);
        }
    return false;
}

bool Processor::journalRecall (juce::int64 id)
{
    for (auto& j : journalEntries())
        if (j.id == id)
        {
            if (j.sound.isNotEmpty())
                if (auto snd = juce::XmlDocument::parse (j.sound)) applySound (soundFromXml (*snd), apvts.getRawParameterValue ("pmglide")->load());
            setNotes (j.notes);
            if (auto* ed = dynamic_cast<Editor*> (getActiveEditor())) ed->notesChangedExternally();
            return true;
        }
    return false;
}

void Processor::journalInit()
{
    Sound s ((size_t) nParams);
    for (int i = 0; i < nParams; ++i) s[(size_t) i] = plist[(size_t) i]->getDefaultValue();
    applySound (s, apvts.getRawParameterValue ("pmglide")->load());
    setNotes ({});
    if (auto* ed = dynamic_cast<Editor*> (getActiveEditor())) ed->notesChangedExternally();
}

// ---- files ------------------------------------------------------------------------------------------------------
void Processor::addFiles (const juce::StringArray& paths, bool process)
{
    {
        const juce::ScopedLock l (jobLock);
        for (auto& p : paths)
        {
            juce::File f (p);
            if (f.isDirectory())
            {
                for (auto& c : f.findChildFiles (juce::File::findFiles, true, formats.getWildcardForAllFormats()))
                { auto j = std::make_shared<FileJob>(); j->file = c; j->process = process; jobList.push_back (j); }
            }
            else if (formats.findFormatForFileExtension (f.getFileExtension()) != nullptr)
            { auto j = std::make_shared<FileJob>(); j->file = f; j->process = process; jobList.push_back (j); }
        }
    }
    notify();
}

void Processor::run()
{
    while (! threadShouldExit())
    {
        while (auto* c = inst->takeDone()) delete c;
        std::shared_ptr<FileJob> next;
        {
            const juce::ScopedLock l (jobLock);
            for (auto& j : jobList) if (j->state == 0) { next = j; break; }
        }
        if (! next) { wait (200); continue; }
        next->state = 1;
        if (next->train) trainOfflineJob (*next); else if (next->process) processFile (*next); else feedFile (*next);
    }
}

bool Processor::analyseFile (FileJob& job, const juce::File& file, const std::function<void (const FeedItem&)>& sink, float p0, float p1)
{
    std::unique_ptr<juce::AudioFormatReader> r (formats.createReaderFor (file));
    if (! r) return false;
    const double fsr = r->sampleRate; const auto len = r->lengthInSamples;
    Analyser an; an.prepare (fsr);
    StereoAnalyser st; st.prepare (fsr);
    const bool stereo = r->numChannels >= 2;
    std::array<float, kSpatial> spatNow {};
    const auto cond = TextEmbed::embed (notes.toStdString());
    const int block = (int) std::lround (fsr * 2);   // 2 s chunks
    juce::AudioBuffer<float> b ((int) std::max (1u, r->numChannels), block);
    const double targetSr = inst->sampleRate();
    juce::LagrangeInterpolator li;
    int64_t pos = 0; int hopIdx = 0;
    while (pos < len && ! threadShouldExit() && ! brain().offline.cancel)
    {
        const int n = (int) std::min<juce::int64> (block, len - pos);
        r->read (&b, 0, n, pos, true, true);
        std::vector<float> mono ((size_t) n);
        for (int i = 0; i < n; ++i) { float s2 = 0; for (int c = 0; c < b.getNumChannels(); ++c) s2 += b.getSample (c, i); mono[(size_t) i] = s2 / (float) b.getNumChannels(); }
        auto* chunk = new Instance::Chunk();
        // resample the chunk to the session rate for the corpus
        const double ratio = fsr / targetSr; const int outN = (int) (n / ratio);
        chunk->audio.resize ((size_t) outN); li.process (ratio, mono.data(), chunk->audio.data(), outN);
        const Snapshot& S = brain().acquire();
        // the stereo analyser runs ahead in small steps alongside the mono analysis (both hop every 10 ms)
        int stPos = 0;
        an.push (mono.data(), n, [&] (const RawFrame& raw)
        {
            const int upto = std::min (n, (hopIdx + 1) * an.hopSize() - (int) pos);
            if (stereo && upto > stPos) { st.push (b.getReadPointer (0) + stPos, b.getReadPointer (1) + stPos, upto - stPos, [&] (const std::array<float, kSpatial>& f) { spatNow = f; }); stPos = upto; }
            FeedItem it; toFeatures (raw, it.x);
            std::copy (raw.harm, raw.harm + kHarm, it.harm); std::copy (raw.noise, raw.noise + kNoise, it.noise);
            std::copy (cond.begin(), cond.end(), it.cond); it.voiced = raw.voicing; it.learn = raw.loud > -60;
            // a stereo image to learn from, unless the file is a mono source in two identical channels
            it.hasSpat = stereo && raw.loud > -60 && spatNow[16] > 1e-7f;   // width 0 exactly: identical channels
            std::copy (spatNow.begin(), spatNow.end(), it.spat);
            sink (it);
            ++hopIdx;
            if (raw.loud > -60 && (raw.onset || hopIdx % 25 == 0))
            {
                Unit u; u.len = (int) (0.3 * targetSr);
                const int64_t endInChunk = (int64_t) (((double) (hopIdx * an.hopSize()) - (double) pos) / ratio);
                u.start = std::clamp<int64_t> (endInChunk - u.len, 0, std::max<int64_t> (0, outN - u.len));
                float xs[kFeat]; S.feat.apply (it.x, xs); S.vae.encode (xs, it.cond, u.z.data());
                melCepstrum (raw.mel, u.timbre.data()); std::copy (raw.chroma, raw.chroma + kChroma, u.chroma.begin());
                u.loud = raw.loud; u.f0 = raw.f0;
                chunk->units.push_back (u);
            }
        });
        if (stereo && n > stPos) st.push (b.getReadPointer (0) + stPos, b.getReadPointer (1) + stPos, n - stPos, [&] (const std::array<float, kSpatial>& f) { spatNow = f; });
        brain().release();
        while (! inst->offerChunk (chunk) && ! threadShouldExit()) juce::Thread::sleep (20);
        pos += n;
        job.progress = p0 + (p1 - p0) * (float) pos / (float) std::max<juce::int64> (1, len);
    }
    return true;
}

/** analyse a file into the brain (as fast as the trainer takes it) and hand its audio + units to the corpus */
void Processor::feedFile (FileJob& job)
{
    auto ring = brain().addFeeder();
    brain().settings.intensive = true;
    const bool ok = analyseFile (job, job.file, [&] (const FeedItem& it) { while (! ring->push (it) && ! threadShouldExit()) juce::Thread::sleep (2); }, 0, 1);
    // let the trainer drain the queue
    for (int i = 0; i < 400 && ! threadShouldExit() && brain().backlog() > 1.5; ++i) juce::Thread::sleep (10);
    brain().removeFeeder (ring);
    brain().settings.intensive = false;
    if (! ok) { job.state = 3; job.result = "unreadable"; return; }
    job.state = 2; job.result = brain().settings.frozen ? "remembered (offline: not learned)" : "learned";
}

/** offline training: analyse every file, then train in epochs with a held-out split (Brain::trainOffline) */
void Processor::trainOfflineJob (FileJob& job)
{
    auto& off = brain().offline;
    off.cancel = false; off.state = 1; off.epoch = 0;
    std::vector<std::vector<FeedItem>> data;
    int k = 0;
    for (auto& f : job.files)
    {
        std::vector<FeedItem> items;
        const float p0 = 0.25f * (float) k / (float) job.files.size(), p1 = 0.25f * (float) (k + 1) / (float) job.files.size();
        if (analyseFile (job, f, [&] (const FeedItem& it) { items.push_back (it); }, p0, p1)) data.push_back (std::move (items));
        ++k;
        if (threadShouldExit() || off.cancel) break;
    }
    if (off.cancel || threadShouldExit()) { off.state = 4; job.state = 3; job.result = "cancelled"; return; }
    trainingHere = true;
    std::atomic<bool> done { false };
    std::thread watch ([&] { while (! done) { job.progress = 0.25f + 0.75f * off.progress.load(); std::this_thread::sleep_for (std::chrono::milliseconds (50)); } });
    brain().trainOffline (data, (int) std::lround (apvts.getRawParameterValue ("epochs")->load()), 5);
    done = true; watch.join();
    trainingHere = false;
    job.progress = 1;
    if (off.state == 5) { job.state = 3; job.result = "too little audio to train (needs a few seconds)"; return; }
    job.state = off.state == 4 ? 3 : 2;
    job.result = juce::String (off.state == 4 ? "cancelled at epoch " : "trained: best epoch ") + juce::String (off.bestEpoch.load()) + " of " + juce::String (off.epoch.load())
               + juce::String::fromUTF8 (" · validation ") + juce::String (off.bestVal.load(), 4);
}

void Processor::trainOnFiles (const juce::StringArray& paths)
{
    auto j = std::make_shared<FileJob>(); j->train = true;
    for (auto& p : paths)
    {
        juce::File f (p);
        if (f.isDirectory()) for (auto& c : f.findChildFiles (juce::File::findFiles, true, formats.getWildcardForAllFormats())) j->files.add (c);
        else if (formats.findFormatForFileExtension (f.getFileExtension()) != nullptr) j->files.add (f);
    }
    if (j->files.isEmpty()) return;
    j->file = j->files.size() == 1 ? j->files[0] : j->files[0].getParentDirectory();
    { const juce::ScopedLock l (jobLock); jobList.push_back (j); }
    notify();
}

/** render a file through the network (a separate instance on the same brain) into ~/Music/Neurosonde */
void Processor::processFile (FileJob& job)
{
    std::unique_ptr<juce::AudioFormatReader> r (formats.createReaderFor (job.file));
    if (! r) { job.state = 3; job.result = "unreadable"; return; }
    const double sr = r->sampleRate; const auto len = r->lengthInSamples;
    Instance off (holder->brain);
    off.prepare (sr, 1024);
    readParams (off.params);
    off.params.learn = false;     // processing doesn't teach (feed does)
    off.setNotes (notes.toStdString());
    off.setRoute (route);
    auto outDir = outputFolder(); outDir.createDirectory();
    auto outFile = outDir.getNonexistentChildFile (job.file.getFileNameWithoutExtension() + " neurosonde", ".wav");
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (new juce::FileOutputStream (outFile), sr, 2, 24, {}, 0));
    if (! w) { job.state = 3; job.result = "cannot write"; return; }
    const int B = 1024; const auto total = len + (juce::int64) (sr * 6);
    juce::AudioBuffer<float> in (2, B), out (2, B);
    for (juce::int64 pos = 0; pos < total && ! threadShouldExit(); pos += B)
    {
        in.clear();
        const int n = (int) std::min<juce::int64> (B, std::max<juce::int64> (0, len - pos));
        if (n > 0) { juce::AudioBuffer<float> t ((int) r->numChannels, n); r->read (&t, 0, n, pos, true, true);
                     in.copyFrom (0, 0, t, 0, 0, n); in.copyFrom (1, 0, t, std::min (1, t.getNumChannels() - 1), 0, n); }
        off.process (in.getReadPointer (0), in.getReadPointer (1), out.getWritePointer (0), out.getWritePointer (1), B);
        w->writeFromAudioSampleBuffer (out, 0, B);
        job.progress = (float) pos / (float) total;
    }
    w.reset();
    job.state = 2; job.result = outFile.getFileName();
}
} // namespace ns

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new ns::Processor(); }

namespace ns
{
// ---- weather mapping: offset = depth × source (0..1), on top of everything else, clamped ----------------------------------
void Processor::applyWeather (int)
{
    if (apvts.getRawParameterValue ("wxon")->load() < 0.5f) return;
    for (int k = 0; k < kWxSlots; ++k)
    {
        const int src = wxSource[(size_t) k].load(), tgt = wxTarget[(size_t) k].load();
        if (src < 0 || src >= kWxMaxSources || tgt < 0 || tgt >= nParams) continue;
        const float amt = wxAmt[(size_t) k]->load();
        const float v = wxValue[(size_t) src].load();
        work[(size_t) tgt] = juce::jlimit (0.0f, 1.0f, work[(size_t) tgt] + amt * v);
    }
}
// ---- master drift (1.3) -----------------------------------------------------------------------------------------------
/** The parameters the drift may move: the musical ones the words may move (words/Story.h, its first group — never the
    gain, the mix, the learning, the timeline or the radio), minus temperature's top (capped below), minus what the
    user excluded (right-click a control). Decided once, in the constructor: nothing is allocated while playing. */
void Processor::initDrift()
{
    mdEligible.clear();
    for (const auto& d : words::detail::targetDefs())
        if (d.kind == words::kFloatParam && d.target < words::TInGain)
            if (const int i = paramIndex (d.id); i >= 0 && std::find (mdEligible.begin(), mdEligible.end(), i) == mdEligible.end()) mdEligible.push_back (i);
    mdOff.assign (mdEligible.size(), 0.0f); mdShown.assign (mdEligible.size(), 0.0f);
    mdW.assign (mdEligible.size() * 3, 0.0f);
    mdExcluded.reset (new std::atomic<bool>[(size_t) nParams]); for (int i = 0; i < nParams; ++i) mdExcluded[(size_t) i] = false;
    mdOffAll.reset (new std::atomic<float>[(size_t) nParams]); for (int i = 0; i < nParams; ++i) mdOffAll[(size_t) i] = 0;
}
bool Processor::driftEligible (const juce::String& id) const { const int i = paramIndex (id); return i >= 0 && std::find (mdEligible.begin(), mdEligible.end(), i) != mdEligible.end(); }
bool Processor::driftExcluded (const juce::String& id) const { const int i = paramIndex (id); return i >= 0 && mdExcluded[(size_t) i].load(); }
void Processor::setDriftExcluded (const juce::String& id, bool x) { if (const int i = paramIndex (id); i >= 0) mdExcluded[(size_t) i] = x; }
float Processor::driftOffset (int index) const { return juce::isPositiveAndBelow (index, nParams) ? mdOffAll[(size_t) index].load() : 0.0f; }

void Processor::applyDrift (int numSamples)
{
    const float amt = val ("mdamt");
    const int seed = (int) std::lround (val ("mdseed"));
    if (seed != mdSeedNow)
    {
        // a seed sets everything the drift does from here: the walk's random numbers and the correlated weights
        mdSeedNow = seed; mdRng.seed ((uint32_t) (seed * 2654435761u + 17));
        std::normal_distribution<float> nd;
        for (auto& w : mdW) w = nd (mdRng);
        for (size_t k = 0; k < mdOff.size(); ++k) { float n2 = 0; for (int q = 0; q < 3; ++q) n2 += mdW[k * 3 + q] * mdW[k * 3 + q]; const float inv = 1.0f / std::sqrt (std::max (1e-6f, n2)); for (int q = 0; q < 3; ++q) mdW[k * 3 + q] *= inv; }
        std::fill (mdOff.begin(), mdOff.end(), 0.0f); mdLat = {};
    }
    if (amt <= 0.0005f)
    {
        // off: the offsets fade out over a few seconds instead of stopping (no jump when the amount is turned down)
        for (size_t k = 0; k < mdOff.size(); ++k) { mdShown[k] *= 0.98f; work[(size_t) mdEligible[k]] = juce::jlimit (0.0f, 1.0f, work[(size_t) mdEligible[k]] + mdShown[k]); mdOffAll[(size_t) mdEligible[k]].store (mdShown[k], std::memory_order_relaxed); }
        return;
    }
    const double dt = numSamples / std::max (1.0, sampleRate);
    const float period = 60.0f * std::max (0.05f, val ("mdperiod"));   // seconds
    const int mode = (int) std::lround (val ("mdmode")), pol = (int) std::lround (val ("mdpol"));
    const bool frozen = val ("mdfreeze") > 0.5f;
    std::normal_distribution<float> nd;
    if (! frozen)
    {
        const float a = (float) (dt / period), sd = std::sqrt (2.0f * a);
        if (mode == 2) for (auto& u : mdLat) u += -a * u + sd * nd (mdRng);   // three shared Ornstein-Uhlenbeck walks
        for (size_t k = 0; k < mdOff.size(); ++k)
        {
            float& o = mdOff[k];
            if (mode == 0) o += sd * nd (mdRng);                                // random walk, reflected at the ends
            else if (mode == 1) o += -a * o + sd * nd (mdRng);                  // brownian with a pull home (OU)
            else o = mdW[k * 3] * mdLat[0] + mdW[k * 3 + 1] * mdLat[1] + mdW[k * 3 + 2] * mdLat[2];   // correlated: they move together
            if (o > 1) o = 2 - o; if (o < -1) o = -2 - o; o = juce::jlimit (-1.0f, 1.0f, o);
        }
    }
    const float smooth = 1 - std::exp (-(float) dt / 0.5f);   // (no steps, however fast the period)
    for (size_t k = 0; k < mdOff.size(); ++k)
    {
        const int i = mdEligible[k];
        float o = mdOff[k]; if (pol == 1) o = std::abs (o); else if (pol == 2) o = -std::abs (o);
        float target = mdExcluded[(size_t) i].load() ? 0.0f : 0.5f * amt * o;   // full amount: half the control's travel either way
        mdShown[k] += smooth * (target - mdShown[k]);
        float v = juce::jlimit (0.0f, 1.0f, work[(size_t) i] + mdShown[k]);
        if (i == idxTemp) v = std::min (v, std::max (work[(size_t) i], 0.75f));   // stability: the drift never takes temperature past 1.5
        work[(size_t) i] = v;
        mdOffAll[(size_t) i].store (mdShown[k], std::memory_order_relaxed);
    }
}

void Processor::setWeatherMap (int slot, int source, const juce::String& targetId)
{
    if (! juce::isPositiveAndBelow (slot, kWxSlots)) return;
    wxSource[(size_t) slot].store (source);
    wxTarget[(size_t) slot].store (targetId.isEmpty() ? -1 : paramIndex (targetId));
    wxTargetId[(size_t) slot] = targetId;
}
int Processor::weatherMapFor (const juce::String& targetId) const
{
    for (int k = 0; k < kWxSlots; ++k) if (wxTargetId[(size_t) k] == targetId && wxSource[(size_t) k].load() >= 0) return k;
    return -1;
}
// ---- spatial snapshots -------------------------------------------------------------------------------------------------
const juce::StringArray& Processor::spatialIds()
{
    static const juce::StringArray ids { "follow", "span", "elev", "orbit", "distance", "lspread", "room", "early", "late", "rdecay", "yaw", "stilt", "roomlearn", "wander", "width", "spin" };
    return ids;
}
int Processor::addSpaceSnapshot (const juce::String& name)
{
    SpaceSnapshot s; s.name = name.isNotEmpty() ? name : "space " + juce::String ((int) spaceSnaps.size() + 1);
    for (auto& id : spatialIds()) if (auto* r = apvts.getParameter (id)) s.values.push_back ({ id, r->convertFrom0to1 (r->getValue()) });
    if (s.values.empty()) return -1;
    spaceSnaps.push_back (s);
    return (int) spaceSnaps.size() - 1;
}
void Processor::recallSpaceSnapshot (int index)
{
    if (! juce::isPositiveAndBelow (index, (int) spaceSnaps.size())) return;
    auto s = knobs();
    for (auto& [id, v] : spaceSnaps[(size_t) index].values)
        if (const int i = paramIndex (id); i >= 0) s[(size_t) i] = plist[(size_t) i]->convertTo0to1 (v);
    applySound (s, apvts.getRawParameterValue ("pmglide")->load());   // (the wander and the network keep moving it afterwards)
}
void Processor::deleteSpaceSnapshot (int index) { if (juce::isPositiveAndBelow (index, (int) spaceSnaps.size())) spaceSnaps.erase (spaceSnaps.begin() + index); }

// ---- the words -------------------------------------------------------------------------------------------------------
void Processor::setNotes (const juce::String& t)
{
    notes = t; inst->setNotes (hub13 ? hub13->networkText (t) : t.toStdString());       // (1.3 words: + the wire, when it conditions the network)
    const auto personal = hub13 ? hub13->overlayRef() : nullptr;                                   // (1.3 words: the personal lexicon)
    auto c = words::compile (t.toStdString(), wordParamList, personal.get());
    storyUi = c;
    {
        const juce::SpinLock::ScopedLockType l (storyLock);
        storyKeep.push_back (c);
        // drop old ones, never the one the audio thread is reading (it must not be the last owner)
        while (storyKeep.size() > 6 && storyKeep.front().get() != storyInUse.load()) storyKeep.pop_front();
    }
    storyVersion.fetch_add (1);
}

/** the words' offsets and choices on top of the scenes; reading along advances at words per minute */
void Processor::applyWords (int numSamples)
{
    if (hub13) hub13->applyAudio (work.data(), nParams, numSamples, sampleRate);   // (1.3 words: the outside text's wire, under the notes)
    if (const int v = storyVersion.load(); v != storySeen)
    {
        const juce::SpinLock::ScopedTryLockType l (storyLock);
        if (l.isLocked() && ! storyKeep.empty()) { storyLive = storyKeep.back(); storyInUse.store (storyLive.get()); storySeen = v; storyState.reset(); readAcc = std::min (readAcc, (double) storyLive->size()); }
    }
    const auto* c = storyLive.get();
    if (readRestart.exchange (false)) readAcc = 0;
    const float influence = apvts.getRawParameterValue ("notesinf")->load();
    if (c == nullptr || c->size() == 0 || influence <= 0.001f) { readPos.store (-1.0); for (auto& a : storyAxes) a.store (0.0f); return; }
    double pos = -1.0;
    if ((int) apvts.getRawParameterValue ("nrmode")->load() == 1)
    {
        readAcc += numSamples / std::max (1.0, sampleRate) * apvts.getRawParameterValue ("nrwpm")->load() / 60.0;
        if (readAcc >= c->size()) readAcc = apvts.getRawParameterValue ("nrloop")->load() > 0.5f ? std::fmod (readAcc, (double) c->size()) : c->size() - 1e-3;
        pos = readAcc;
    }
    readPos.store (pos);
    words::evaluate (*c, pos, apvts.getRawParameterValue ("nrwin")->load(), influence, wordOffsets.data(), wordChoice.data(), axesTmp, nullptr, &storyState);
    for (int a = 0; a < words::kAxes; ++a) storyAxes[(size_t) a].store (axesTmp[a]);
    if (apvts.getRawParameterValue ("nrall")->load() < 0.5f)
        for (int i = 0; i < nParams; ++i) if (wordPageOnly[(size_t) i]) { wordOffsets[(size_t) i] = 0.0f; wordChoice[(size_t) i] = -1; }
    const auto& meta = scenes.params();
    for (int i = 0; i < nParams; ++i)
    {
        if (wordChoice[(size_t) i] >= 0 && meta[(size_t) i].steps > 1) work[(size_t) i] = juce::jlimit (0.0f, 1.0f, (float) wordChoice[(size_t) i] / (float) (meta[(size_t) i].steps - 1));
        else if (wordOffsets[(size_t) i] != 0.0f) work[(size_t) i] = juce::jlimit (0.0f, 1.0f, work[(size_t) i] + wordOffsets[(size_t) i]);
    }
}
void Processor::restartReading() { readRestart.store (true); }

// (filled in with the radio and the weather)
juce::StringArray Processor::weatherSourceNames() const
{
    juce::StringArray n;
    for (auto& m : weather::modSources()) n.add (juce::String::fromUTF8 (m.name) + (juce::String (m.unit).isNotEmpty() ? juce::String (" (") + juce::String::fromUTF8 (m.unit) + ")" : juce::String()));
    return n;
}
juce::XmlElement Processor::radioStateXml() const
{
    juce::XmlElement x ("RADIO");
    x.setAttribute ("on", radioUserOn.load() ? 1 : 0);
    x.setAttribute ("state", radio->getStateJson());
    x.setAttribute ("wxlat", wxLoc.lat); x.setAttribute ("wxlon", wxLoc.lon); x.setAttribute ("wxname", juce::String::fromUTF8 (wxLoc.name.c_str()));
    x.setAttribute ("wxadmin", juce::String::fromUTF8 (wxLoc.admin1.c_str())); x.setAttribute ("wxcc", juce::String (wxLoc.countryCode)); x.setAttribute ("wxtz", juce::String (wxLoc.timezone));
    x.setAttribute ("nwr", nwrUrl); x.setAttribute ("nwrlabel", nwrLabel); x.setAttribute ("nwron", nwrUserOn.load() ? 1 : 0);
    return x;
}
void Processor::setRadioStateXml (const juce::XmlElement& x)
{
    radioUserOn.store (x.getIntAttribute ("on") != 0);
    if (x.hasAttribute ("state")) radio->setStateJson (x.getStringAttribute ("state"));
    if (x.hasAttribute ("wxlat"))
    {
        weather::Location l; l.lat = x.getDoubleAttribute ("wxlat"); l.lon = x.getDoubleAttribute ("wxlon"); l.name = x.getStringAttribute ("wxname").toStdString();
        l.admin1 = x.getStringAttribute ("wxadmin").toStdString(); l.countryCode = x.getStringAttribute ("wxcc").toStdString(); l.timezone = x.getStringAttribute ("wxtz").toStdString();
        setWeatherLocation (l);
    }
    nwrUrl = x.getStringAttribute ("nwr"); nwrLabel = x.getStringAttribute ("nwrlabel"); nwrUserOn.store (x.getIntAttribute ("nwron") != 0);
}

// ---- the radio's housekeeping (message thread) ------------------------------------------------------------------------
bool Processor::matchWanted() const
{
    for (int k = 0; k < Synth::kLayers; ++k)
        if (effectiveValue (layerIdx[(size_t) k][0]) > 0.5f && (int) std::lround (valAt (layerIdx[(size_t) k][1])) == (int) Mode::Shortwave) return true;
    return false;
}
bool Processor::radioWanted() const
{
    const int src = (int) apvts.getRawParameterValue ("rdin")->load();
    const bool dry = apvts.getRawParameterValue ("rddry")->load() > 0.0005f && (src == 0 || src == 1 || src == 3);   // (hearing the shortwave dry)
    return src == 1 || src == 3 || dry || matchWanted();
}
void Processor::setWeatherLocation (const weather::Location& l)
{
    if (! l.valid()) return;
    wxLoc = l;
    if (wxs) wxs->setLocation (l);
}

void Processor::housekeep()
{
    // weather: the service while the mapping, the page or the weather radio needs it; its sources into the map slots
    {
        const int src = (int) apvts.getRawParameterValue ("rdin")->load();
        const bool wantNwr = src == 2 || src == 4 || nwrUserOn.load();
        const bool wantWx = apvts.getRawParameterValue ("wxon")->load() > 0.5f || weatherPageOpen.load() || wantNwr
                         || (NS_SPATIAL && apvts.getRawParameterValue ("wxspace") != nullptr && apvts.getRawParameterValue ("wxspace")->load() > 0.001f);
        if (wantWx && ! wxs) { wxs = std::make_unique<weather::WeatherService> (juce::File (juce::String (brain().folder())).getChildFile ("weather")); wxs->setLocation (wxLoc); }
        if (wantNwr && ! wxr)
        {
            wxr = std::make_unique<weather::WeatherRadio> (juce::File (juce::String (brain().folder())).getChildFile ("weather"));
            wxr->prepare (sampleRate, 8192);
            wxr->refreshStations();
            if (nwrUrl.isNotEmpty()) wxr->connectUrl (nwrUrl.toStdString(), nwrLabel.toStdString());
            wxrAudio.store (wxr.get());
        }
        if (wxs)
        {
            weather::TimeControl tc;
            const float ahead = apvts.getRawParameterValue ("wxahead")->load(), lapse = apvts.getRawParameterValue ("wxlapse")->load();
            if (lapse > 0.01f) { tc.mode = weather::TimeControl::Mode::Lapse; tc.lapseHours = 48; tc.lapseSeconds = 48.0 / lapse * 60.0; }
            else if (ahead > 0.01f) { tc.mode = weather::TimeControl::Mode::Offset; tc.offsetHours = ahead; }
            const auto cur = wxs->getTimeControl();
            if (cur.mode != tc.mode || std::abs (cur.offsetHours - tc.offsetHours) > 1e-3 || std::abs (cur.lapseSeconds - tc.lapseSeconds) > 1e-3) wxs->setTimeControl (tc);
            const auto& bank = wxs->mods();
            for (int i = 0; i < std::min ((int) weather::kNumModSources, kWxMaxSources); ++i) wxValue[(size_t) i].store (bank.valid (i) ? bank.get (i) : weather::modSources()[(size_t) i].neutral);
        }
    }
    const bool match = matchWanted(), on = radioUserOn.load() || radioWanted();
    if (radio->isEnabled() != on) { radio->setEnabled (on); radioBadSinceMs = 0; radioTried.clear(); }
    // a receiver that does not answer, is full or offline, sends no audio within 8 s, or (match mode) no waterfall:
    // the radio moves on to the next one likely to work by itself, remembers the failure for the session, and says
    // what happened (Radio::setAutoAdvance, Radio::linkReport)
    radio->setAutoAdvance (true);
    wfBadSinceMs = 0;
    if (radio->isMatchMode() != match) radio->setMatchMode (match);
    radioMatchOn.store (match && on);
    if (match)
    {
        auto o = radio->getMatchOptions();
        o.voices = (int) apvts.getRawParameterValue ("swvoices")->load() + 1;
        o.targetMix = apvts.getRawParameterValue ("swtarget")->load();
        o.followSpeed = apvts.getRawParameterValue ("swfollow")->load();
        o.minScore = 0.15f + 0.5f * apvts.getRawParameterValue ("swjump")->load();
        radio::match::setRadiosUse (o, (radio::match::RadiosUse) (int) apvts.getRawParameterValue ("swdemod")->load());
        const auto cur = radio->getMatchOptions();
        if (cur.voices != o.voices || std::abs (cur.targetMix - o.targetMix) > 1e-3f || std::abs (cur.followSpeed - o.followSpeed) > 1e-3f || std::abs (cur.minScore - o.minScore) > 1e-3f
            || cur.usb != o.usb || cur.lsb != o.lsb || cur.am != o.am || cur.bandwidthHz != o.bandwidthHz)
            radio->setMatchOptions (o);
    }
}
} // namespace ns
