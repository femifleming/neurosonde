// Neurosonde — one instance: analysis → brain (learning) → inference (encode / dream / probe) → decode → four engine
// layers → stargate (stereo field) → nebula (FDN reverb) → output. JUCE-free so it can be tested and run offline.
#pragma once
#include "ml/Brain.h"
#include "dsp/Synths.h"
#include "dsp/Stereo.h"
#include "dsp/Spatial.h"
#include "dsp/Limiter.h"
#include "dsp/Room.h"
#include "dsp/NeuralConv.h"
#include "Autonomy.h"   // (1.3 slow dreamer + ecology)
#include <mutex>
#include <functional>
#include <ctime>

namespace ns
{
using namespace ns::ml;
using namespace ns::dsp;

struct MidiEv { int sample = 0; int type = 0; int note = 0; int vel = 0; float bend = 0; };   // type 0 off, 1 on, 2 bend

struct Params
{
    struct L { bool on = false; int mode = 0; float level = 1, pan = 0, character = 0.3f; };
    std::array<L, Synth::kLayers> layer {};
    int combine = 1;            // stack / morph / merge / imprint
    float morph = 0.0f; int morphSource = 0;  // 0 manual, 1 network (latent), 2 constellation x, 3 lfo
    float morphRate = 0.05f;
    float lucid = 0.7f, temperature = 0.5f, drift = 0.1f; int dreamEngine = 0;   // 0 gru, 1 reservoir, 2 both
    // (1.3) speeds, separate: how fast the latent itself moves (the network's evolution: input following, drift, the
    // autopilot), and how often the dreamer takes a step. 1 = as before; down to 0.001 (a step every 10 s, the latent
    // moving a thousandth as fast: near-geological). The audio rate never changes. Learning speed is plasticity.
    float netSpeed = 1, dreamSpeed = 1;
    float gravity = 0.0f, probeX = 0.5f, probeY = 0.5f; bool route = false; float routeSpeed = 4.0f;  // stars / minute
    bool learn = true, listen = true; float gateDb = -58, inGainDb = 0;
    // (1.3) learning gates: what the network may learn from (silence, bleed, room tone kept out of the brain).
    // 0 = that gate off. Voicing 0..1; activity = spectral flux over its own 10 s average, 0..2; transients 0 any,
    // 1 only near onsets (100 ms after), 2 never near onsets (50 ms after); open = the trigger (host / MIDI-learnable)
    float learnVoicing = 0, learnActivity = 0; int learnTransient = 0; bool learnOpen = true;
    float ceilingDb = -1.0f; int limiter = 0; bool autoGain = false; bool matchLevels = true;     // gain staging: Limiter::Mode
    float mix = 1.0f, outDb = 0, transpose = 0; int pitchSource = 0; bool keysOnly = false;    // pitch: 0 input, 1 network, 2 keys
    float attack = 0.02f, release = 0.6f, glide = 0.05f;
    float grainSize = 120, spray = 0.3f, focus = 6; int space = 0, playback = 2; float ringSize = 6, pitchFollow = 0.5f;
    float imprint = 0.0f, tilt = 0.0f, notesInfluence = 0.6f;
    // the ear tones' pitch tracking of the input
    int earTrack = 1, earInterval = 0; bool earHold = true; float earGlide = 40, earConf = 0.35f;
    float width = 0.7f, spin = 0.0f, nebula = 0.25f, decay = 0.6f;
    // the neural convolution reverb (its impulse response written live by the network)
    float convMix = 0.0f, convLength = 2.0f, convRate = 2.0f, convPreDelay = 10.0f; bool convFreeze = false;
    float learnedWidth = 0.0f;      // stereo build: lets the spatial network's predicted width open the stereo field
    // spatial build (Neurogrande)
    bool spatial = false; int order = 3; int format = 1;   // OutFormat
    float follow = 0.7f, span = 0.75f, elevSpan = 0.5f, orbit = 0.0f, distance = 2.0f, layerSpread = 0.35f;
    float room = 1.0f, early = 0.35f, late = 0.3f, roomDecay = 0.6f, yaw = 0.0f, sceneTilt = 0.0f;
    float roomLearn = 0.7f;   // how much the room follows the input's measured / the network's predicted room (0 = the knobs)
    float wander = 0.3f;      // the least the sources move in space, driven by the latent's own motion: never quite still
    // live weather as a spatial tool (Neurogrande): how much, and the weather now (0..1 each; wind direction 0..1 round the compass)
    float wxSpace = 0.0f, wxWindDir = 0, wxWind = 0, wxGust = 0, wxCloud = 0, wxRain = 0, wxVis = 1, wxPressTrend = 0.5f;
    // (1.3 slow dreamer) how strongly the slow dreamer leads the fast one (0 = not at all), and its own tempo when the
    // host is not playing
    float slowLead = 0.3f, slowBpm = 90;
    // (1.3 ecology) autonomous: play without input, from the balance of learned / imagined / live (normalised)
    bool ecology = false; float ecoLearned = 0.35f, ecoImagined = 0.45f, ecoLive = 0.2f;
};

/** what the UI reads (copied under a tiny lock, once per hop) */
struct Telemetry
{
    float z[kZ] {}, zIn[kZ] {}, zDream[kZ] {};
    int bmu = -1, inputBmu = -1;
    float inLoud = -100, outLoud = -100, f0 = 0, voicing = 0, presence = 0, surprise = 0;
    float mel[kMel] {}, melIn[kMel] {}, chroma[kChroma] {};
    // the stereo image: measured from the input, and what the spatial network predicts for the current latent
    float spatIn[kSpatial] {}, spatPred[kSpatial] {}, spatSd[kSpatial] {}; bool stereoInput = false; uint64_t spatSteps = 0;
    struct Src { float az = 0, el = 0, width = 0, dist = 1, weight = 0; };
    std::array<Src, 5> sources {}; std::array<std::pair<float, float>, 6> reflections {}; int nRefl = 0;
    float fieldAz = 0, fieldEl = 0, fieldDiffuse = 1;
    // the room: measured from the input, predicted by the room network, and what the renderer is using
    float roomIn[kRoom] {}, roomPred[kRoom] {}, roomSd[kRoom] {}; bool roomValid = false; uint64_t roomSteps = 0;
    float wxYawNow = 0;   // how far live weather has turned the scene (radians)
    float orbitNow = 0;   // (1.3) the scene's orbit phase (radians, unwrapped): the orbit control and the wind's spin
    float roomSizeNow = 1, roomRt60Now = 0.6f, roomHfNow = 0.8f, roomEarlyNow = 0.35f, roomLateNow = 0.3f, roomPreDelayMs = 0, wanderNow = 0;
    std::array<float, 256> scopeL {}, scopeR {};
    float weights[Synth::kLayers] {};
    // gain staging (the gain page): peaks in dBFS since the last hop, loudness, the limiter's gain reduction
    float gInPeak = -120, gInRms = -120, gLayerPeak[Synth::kLayers] { -120, -120, -120, -120 }, gWetPeak = -120,
          gPreLimPeak = -120, gOutPeak = -120, gOutRms = -120, gReduction = 0, gAutoDb = 0, gCeilingDb = -1;
    long gOvers = 0, gOutOvers = 0; int gLatency = 0; int gLimiter = 0;
    struct Hit { int unit; float strength; float loud; float f0; };
    std::array<Hit, 8> hits {}; int nHits = 0;
    int corpusUnits = 0; float routePos = 0;
    uint64_t hop = 0;
    // the path from the latent into the synthesis (lab page): how z was made, and what the decoder told the engines
    float zPull[kZ] {}, zDrift[kZ] {};                 // the probe/route pull and the drift added to z
    float lucidMix = 0, gravMix = 0, driftMix = 0; bool havePull = false, netDrives = false;
    float synHarm[kHarm] {}, synNoise[kNoise] {};      // harmonic distribution (normalised) and noise bands (dB) sent to the engines
    float netF0 = 0, synF0 = 0, synVoicing = 0, synLoud = 0, synCentroid = 0, synFlat = 0, synFlux = 0; int pitchFrom = 0;
    uint64_t netSteps = 0;
    AutoTel autoTel;   // (1.3 slow dreamer + ecology)
};

/** stereo field: width (mid/side) and a slow rotation ("stargate") */
struct Stargate
{
    float ph = 0, sr = 48000;
    void process (float* L, float* R, int n, float width, float spin)
    {
        for (int i = 0; i < n; ++i)
        {
            const float m = 0.5f * (L[i] + R[i]), s = 0.5f * (L[i] - R[i]) * width * 1.6f;
            float l = m + s, r = m - s;
            if (spin > 0.001f)
            {
                ph += spin * 0.5f / sr; if (ph > 1) ph -= 1;
                const float a = 0.5f * (1 + std::sin (kTwoPi * ph)) * spin;
                const float c = std::cos (a * 0.7f), sn = std::sin (a * 0.7f);
                const float nl = c * l - sn * r, nr = sn * l + c * r; l = nl; r = nr;
            }
            L[i] = l; R[i] = r;
        }
    }
};

/** 8-line feedback delay network with a Householder matrix and slow modulation ("nebula") */
struct Nebula
{
    static constexpr int D = 8;
    std::array<std::vector<float>, D> line; std::array<int, D> len {}, w {}; std::array<float, D> lp {}; float sr = 48000, ph = 0;
    void prepare (float s)
    {
        sr = s; const int base[D] = { 1031, 1327, 1523, 1801, 2063, 2371, 2647, 3011 };
        for (int i = 0; i < D; ++i) { len[(size_t) i] = (int) (base[i] * s / 48000.0f * 1.7f); line[(size_t) i].assign ((size_t) len[(size_t) i] + 64, 0); w[(size_t) i] = 0; lp[(size_t) i] = 0; }
    }
    void process (float* L, float* R, int n, float mix, float decay)
    {
        if (mix <= 0.001f) return;
        const float g = 0.70f + 0.29f * std::clamp (decay, 0.0f, 1.0f);
        for (int i = 0; i < n; ++i)
        {
            ph += 0.13f / sr; if (ph > 1) ph -= 1;
            float o[D]; float sum = 0;
            for (int k = 0; k < D; ++k)
            {
                const float mod = 12 * std::sin (kTwoPi * (ph + k * 0.125f));
                const float rp = (float) w[(size_t) k] - (float) len[(size_t) k] + mod;
                const int sz = (int) line[(size_t) k].size();
                float pos = std::fmod (rp + (float) sz * 4, (float) sz); const int a = (int) pos; const float f = pos - a;
                const float v = line[(size_t) k][(size_t) a] * (1 - f) + line[(size_t) k][(size_t) ((a + 1) % sz)] * f;
                lp[(size_t) k] += (v - lp[(size_t) k]) * 0.35f;
                o[k] = lp[(size_t) k]; sum += o[k];
            }
            const float h = sum * (2.0f / D);
            const float inL = L[i], inR = R[i];
            for (int k = 0; k < D; ++k)
            {
                const float x = (o[k] - h) * g + (k % 2 ? inR : inL) * 0.35f;
                line[(size_t) k][(size_t) w[(size_t) k]] = x;
                w[(size_t) k] = (w[(size_t) k] + 1) % (int) line[(size_t) k].size();
            }
            const float wl = o[0] + o[2] + o[4] + o[6], wr = o[1] + o[3] + o[5] + o[7];
            L[i] = inL * (1 - mix * 0.5f) + wl * mix * 0.45f;
            R[i] = inR * (1 - mix * 0.5f) + wr * mix * 0.45f;
        }
    }
};

class Instance
{
public:
    explicit Instance (std::shared_ptr<Brain> b) : brain (std::move (b)) { ring = brain->addFeeder(); setNotes (""); }
    ~Instance() { brain->removeFeeder (ring); }

    void prepare (double sampleRate, int maxBlock)
    {
        sinceHop = 0;   // the hop size depends on the rate: a stale counter would make negative segments
        sr = (float) sampleRate;
        analyser.prepare (sampleRate);
        corpus.prepare (sr);
        synth.prepare (sr, std::max (maxBlock, 2048), &corpus);
        synth.phantom.carrier = carrierWin.data();
        nebula.prepare (sr); gate.sr = sr;
        stereo.prepare (sampleRate); spatNow.fill (0);
        roomAna.prepare (sampleRate); roomNow = RoomAnalyser::defaults(); roomPredNow = roomNow; roomSdNow.fill (0); roomValid = false;
        nconv.prepare ((float) sampleRate, 4.0f);
        convMono.assign ((size_t) std::max (maxBlock, 4096), 0.0f); for (auto& c : convOut) c.assign ((size_t) std::max (maxBlock, 4096), 0.0f);
        scene.prepare (sr, std::max (maxBlock, 2048));
        for (auto& b : layL) b.assign ((size_t) std::max (maxBlock, 2048), 0.0f);
        for (auto& b : layR) b.assign ((size_t) std::max (maxBlock, 2048), 0.0f);
        dryL.assign ((size_t) std::max (maxBlock, 2048), 0.0f); dryR = dryL;
        wetL.assign ((size_t) std::max (maxBlock, 2048), 0); wetR = wetL; mono = wetL;
        for (auto& b : safeIn) b.assign ((size_t) std::max (maxBlock, 2048), 0.0f);
        std::fill (gruH, gruH + kMaxGruH, 0.0f); esnS.assign ((size_t) EchoState::kMaxN, 0.0f);   // (the largest brain's: a size switch never allocates here)
        std::fill (zPrev, zPrev + kZ, 0.0f); std::fill (driftV, driftV + kZ, 0.0f); std::fill (zDNext, zDNext + kZ, 0.0f); std::fill (zDCur, zDCur + kZ, 0.0f); std::fill (zEvo, zEvo + kZ, 0.0f); dreamPhase = 0;
        stargate.sr = sr; hopCount = 0; presence = 0; held.reserve (128);
        limiter.prepare (sr, ambi::kCh); meters.reset(); autoGainDb = 0; inPowSlow = wetPowSlow = 0;
        synth.setControl (ctl);
        autonomy.prepare (sr, analyser.hopSize(), brain);   // (1.3 slow dreamer + ecology)
    }
    /** (1.3 slow dreamer) the host's transport for this block (before process; the slow dreamer keeps its beats) */
    void setHostClock (const HostClock& c) { autonomy.setClock (c); }

    /** the shortwave engine's source for the next process() call (n samples, may be null) */
    void setExternalSource (const float* L, const float* R, int n) { synth.shortwave.setSource (L, R, n); }
    /** something to add to the output as it is, before the limiter, for the next process() call (the radio, dry) */
    void setDryAdd (const float* L, const float* R, float gain) { dryAddL = L; dryAddR = R ? R : L; dryAddGain = L ? gain : 0.0f; }
    /** called on the audio thread every hop with the control the engines get (must not block or allocate) */
    std::function<void (const Control&)> controlTap;
    /** patch notes → conditioning vector, lexicon axes, words for star names */
    void setNotes (const std::string& text)
    {
        std::vector<std::string> words;
        auto c = TextEmbed::embed (text, &words);
        std::lock_guard<std::mutex> l (notesLock);
        pendingCond = c; notesChanged = true;
        noteWords = words;
        brain->setNoteWords (words);
    }
    std::vector<std::string> recognisedWords() { std::lock_guard<std::mutex> l (notesLock); return noteWords; }

    /** audio + units analysed off the audio thread (files): the audio thread copies one chunk per block into the
        corpus. Unit starts are relative to the chunk. */
    struct Chunk { std::vector<float> audio; std::vector<Unit> units; };
    bool offerChunk (Chunk* c) { return inbox.push (c); }
    Chunk* takeDone() { Chunk* c = nullptr; return done.pop (c) ? c : nullptr; }

    void setRoute (const std::vector<int>& stars) { std::lock_guard<std::mutex> l (routeLock); pendingRoute = stars; routeChanged = true; }

    Params params;
    /** Neurogrande: where process() writes the spatial output (nOut channels); nullptr = stereo */
    void setSpatialOutput (float* const* outs, int nOut) { spatialOut = outs; spatialN = nOut; }

    /** anaL/anaR: an optional separate signal to listen to (a sidechain); the dry mix always uses inL/inR */
    void process (const float* inL, const float* inR, float* outL, float* outR, int n, const std::vector<MidiEv>& midi = {},
                  const float* anaL = nullptr, const float* anaR = nullptr)
    {
        // (1.3) a non-finite input sample is silenced before the analysis, the corpus or any filter hears it (it used
        // to stay in their states for good); the input is only copied when there is one
        {
            auto bad = [n] (const float* p) { if (! p) return false; for (int k = 0; k < n; ++k) if (! std::isfinite (p[k])) return true; return false; };
            const float* src[4] = { inL, inR, anaL, anaR };
            for (int c = 0; c < 4; ++c) if (bad (src[c]) && n <= (int) safeIn[(size_t) c].size())
            {
                float* d = safeIn[(size_t) c].data();
                for (int k = 0; k < n; ++k) d[k] = std::isfinite (src[c][k]) ? src[c][k] : 0.0f;
                ++recoveries;
                if (c == 0) inL = d; else if (c == 1) inR = d; else if (c == 2) anaL = d; else anaR = d;
            }
        }
        if (notesChanged.load()) { std::unique_lock<std::mutex> l (notesLock, std::try_to_lock); if (l.owns_lock()) { cond = pendingCond; notesChanged = false; } }
        if (routeChanged.load()) { std::unique_lock<std::mutex> l (routeLock, std::try_to_lock); if (l.owns_lock()) { route = pendingRoute; routeChanged = false; } }
        for (int l = 0; l < Synth::kLayers; ++l)
        {
            auto& L = synth.layers[(size_t) l]; const auto& P = params.layer[(size_t) l];
            if (L.mode != P.mode && P.on) { /* engines keep their state; nothing to reset */ }
            L.on = P.on; L.mode = std::clamp (P.mode, 0, (int) Mode::Count - 1); L.level = P.level; L.pan = P.pan; L.character = P.character;
        }
        synth.matchLevels = params.matchLevels;
        applyEngineParams();
        if (Chunk* ch = nullptr; inbox.pop (ch) && ch)
        {
            const int64_t base = corpus.written;
            corpus.write (ch->audio.data(), (int) ch->audio.size());
            for (auto u : ch->units) { u.start += base; corpus.add (u); }
            done.push (ch);   // returned to the feeder for deletion (no free on the audio thread)
        }
        const float inGain = dbToGain (params.inGainDb);
        size_t mi = 0;
        int i = 0;
        while (i < n)
        {
            if (sinceHop >= analyser.hopSize()) sinceHop = 0;
            const int seg = std::min (n - i, analyser.hopSize() - sinceHop);
            // MIDI events inside this segment
            while (mi < midi.size() && midi[mi].sample < i + seg) handleMidi (midi[mi++]);
            const float* aL = anaL ? anaL : inL; const float* aR = anaR ? anaR : (anaL ? anaL : inR);
            for (int k = 0; k < seg; ++k) mono[(size_t) k] = 0.5f * (aL[i + k] + aR[i + k]) * inGain;
            for (int k = 0; k < seg; ++k)
            {
                const float a = std::max (std::abs (aL[i + k]), std::abs (aR[i + k])) * inGain;
                meters.inPeak = std::max (meters.inPeak, a); meters.inSq += mono[(size_t) k] * mono[(size_t) k];
            }
            if (params.listen && ! autonomy.holdCorpus (params.ecology, presence)) corpus.write (mono.data(), seg);   // ((1.3 ecology) kept while autonomous without input)
            // a stereo image to learn from: two different channels (a bit-identical pair is a mono source duplicated)
            stereoIn = aL != aR && ! std::equal (aL + i, aL + i + seg, aR + i);
            stereo.push (aL + i, aR + i, seg, [this] (const std::array<float, kSpatial>& f) { spatNow = f; });
            if (params.spatial) roomAna.push (aL + i, aR + i, seg, [this] (const std::array<float, kRoomF>& f, bool v) { roomNow = f; roomValid = v; });
            for (int k = 0; k < seg; k += 4) { scope[(size_t) scopePos].first = aL[i + k]; scope[(size_t) scopePos].second = aR[i + k]; scopePos = (scopePos + 1) % 256; }
            autonomy.setSegmentEnd (i + seg);   // (1.3 slow dreamer) where in the block this segment's hop falls
            analyser.push (mono.data(), seg, [this] (const RawFrame& f) { hop (f); });
            sinceHop = (sinceHop + seg) % analyser.hopSize();
            if (params.spatial && spatialOut)
            {
                renderSpatial (inL + i, inR + i, i, seg);
                i += seg;
                continue;
            }
            std::fill (wetL.begin(), wetL.begin() + seg, 0.0f); std::fill (wetR.begin(), wetR.begin() + seg, 0.0f);
            synth.render (wetL.data(), wetR.data(), seg, (Combine) std::clamp (params.combine, 0, 3), morphNow);
            // gate envelope (keys)
            for (int k = 0; k < seg; ++k) { const float g = gate.next(); if (params.keysOnly) { wetL[(size_t) k] *= g; wetR[(size_t) k] *= g; } }
            const float learnedW = params.learnedWidth * juce_clamp01 (spatPredNow[16] * 2.5f);
            stargate.process (wetL.data(), wetR.data(), seg, params.width * (1 + 0.5f * axis (TextEmbed::Wide)) * (1 + learnedW), params.spin);
            nebula.process (wetL.data(), wetR.data(), seg, std::clamp (params.nebula, 0.0f, 1.0f), params.decay);   // (the notes do not move the effects after the synthesis)
            // next to the nebula: the neural convolution, on the whole synthesis
            if (convSettings (2))
            {
                for (int k = 0; k < seg; ++k) convMono[(size_t) k] = 0.5f * (wetL[(size_t) k] + wetR[(size_t) k]);
                float* co[2] = { convOut[0].data(), convOut[1].data() };
                nconv.process (convMono.data(), co, 2, seg);
                for (int k = 0; k < seg; ++k) { wetL[(size_t) k] += params.convMix * co[0][k]; wetR[(size_t) k] += params.convMix * co[1][k]; }
            }
            // ---- gain staging: auto gain, output gain, the mix, then the limiter at the ceiling
            autoGainStep (inL + i, inR + i, wetL.data(), wetR.data(), seg);
            const float og = dbToGain (params.outDb + autoGainDb), mx = params.mix;
            for (int k = 0; k < seg; ++k)
            {
                float l = wetL[(size_t) k] * og, r = wetR[(size_t) k] * og;
                // (1.3) checked before the DC filter: a single NaN used to make its state NaN, after which every sample
                // was zeroed — the output fell silent for good
                if (! std::isfinite (l)) l = 0; if (! std::isfinite (r)) r = 0;
                if (! std::isfinite (dcL) || ! std::isfinite (dcR)) { dcL = dcR = 0; ++recoveries; }
                dcL += 0.0005f * (l - dcL); dcR += 0.0005f * (r - dcR); l -= dcL; r -= dcR;
                meters.wetPeak = std::max (meters.wetPeak, std::max (std::abs (l), std::abs (r)));
                const float dl = inL[i + k], dr = inR[i + k];
                outL[i + k] = dl * (1 - mx) + l * mx + (dryAddGain > 0 ? dryAddGain * dryAddL[i + k] : 0.0f);
                outR[i + k] = dr * (1 - mx) + r * mx + (dryAddGain > 0 ? dryAddGain * dryAddR[i + k] : 0.0f);
                meters.preLimPeak = std::max (meters.preLimPeak, std::max (std::abs (outL[i + k]), std::abs (outR[i + k])));
            }
            float* chans[2] = { outL + i, outR + i };
            limiter.process (chans, 2, seg, dbToGain (params.ceilingDb), params.limiter);
            double e = 0;
            for (int k = 0; k < seg; ++k) e += outL[i + k] * outL[i + k] + outR[i + k] * outR[i + k];
            meters.outSq += (float) e * 0.5f; meters.n += seg;
            outLoud = 0.9f * outLoud + 0.1f * (float) (10 * std::log10 (e / (2 * seg) + 1e-12));
            i += seg;
        }
        while (mi < midi.size()) handleMidi (midi[mi++]);
    }

    /** copy of the telemetry for the UI */
    Telemetry telemetry() { std::lock_guard<std::mutex> l (telLock); return tel; }
    const Corpus& getCorpus() const { return corpus; }
    std::shared_ptr<Brain> getBrain() const { return brain; }
    float sampleRate() const { return sr; }

private:
    float axis (int a) const { return cond[(size_t) (TextEmbed::kHash + a)] * params.notesInfluence; }
    static float juce_clamp01 (float x) { return std::clamp (x, 0.0f, 1.0f); }

    /** rotate a direction by the scene's yaw (about z) and tilt (about the left-right axis) */
    void rotateDir (float& az, float& el) const
    {
        float x = std::cos (el) * std::cos (az), y = std::cos (el) * std::sin (az), zz = std::sin (el);
        const float ct = std::cos (params.sceneTilt), st = std::sin (params.sceneTilt);
        const float x2 = x * ct - zz * st, z2 = x * st + zz * ct; x = x2; zz = z2;
        az = std::atan2 (y, x) + params.yaw; el = std::atan2 (zz, std::sqrt (x * x + y * y));
    }

    /** where each layer sits: the constellation gives the base direction, the spatial network's prediction (how the
        input's stereo image went with this timbre) gives balance, width, diffuseness and motion — blended by `follow` */
    void placeSources (float dt)
    {
        const float f = spatTrained ? params.follow : 0.0f;
        const float predAz = std::clamp (spatPredNow[19], -1.0f, 1.0f);               // −1 right .. +1 left
        const float predW = std::clamp (spatPredNow[16], 0.0f, 1.0f);                  // side / (mid + side)
        const float predDiff = std::clamp (spatPredNow[20], 0.0f, 1.0f);
        const float predMotion = std::clamp (spatPredNow[21], 0.0f, 1.0f);
        const float sdAz = std::clamp (spatSdNow[19], 0.0f, 1.0f);
        orbitPhase += (params.orbit / 60.0f + f * predMotion * 0.15f) * dt * 2 * (float) M_PI;
        const float baseAz = (0.5f - mapU) * 2 * (float) M_PI * params.span + f * predAz * (float) M_PI * 0.5f + orbitPhase;
        const float baseEl = (0.5f - mapV) * (float) M_PI * 0.5f * params.elevSpan + std::clamp (params.wxSpace, 0.0f, 1.0f) * (params.wxPressTrend - 0.5f) * 0.9f;
        // the wander: each layer drifts on a smooth random walk (a damped spring driven by noise) whose strength follows
        // how fast the latent moves, with a floor — after a snapshot recall, or with a static input, it never stands still
        wanderLevel = std::max (0.04f, std::clamp (params.wander, 0.0f, 1.0f)) * (0.25f + std::min (1.0f, zSpeed * 6.0f));   // (a floor: never still)
        // live weather: gusts stir the sources, the wind turns the scene so the sound comes from where the wind comes from,
        // and its speed spins it; a rising glass lifts it, a falling one lowers it
        const float ws = std::clamp (params.wxSpace, 0.0f, 1.0f);
        wanderLevel += ws * params.wxGust * 0.6f;
        { float d = std::remainder (-params.wxWindDir * 2 * (float) M_PI - wxYaw, 2 * (float) M_PI); wxYaw += std::min (1.0f, dt * 0.5f) * d; }   // (slowly: a wind shift turns the scene over seconds)
        orbitPhase += ws * params.wxWind * 0.1f * dt * 2 * (float) M_PI;
        for (int k = 0; k < Synth::kLayers; ++k)
        {
            auto nrand = [this] { wSeed ^= wSeed << 13; wSeed ^= wSeed >> 17; wSeed ^= wSeed << 5; return ((float) (wSeed & 0xffffff) / 8388608.0f) - 1.0f; };
            const float drive = wanderLevel * 2.2f * std::sqrt (std::max (1e-4f, dt));
            wAzV[(size_t) k] += -1.2f * wAz[(size_t) k] * dt - 0.8f * wAzV[(size_t) k] * dt + drive * nrand();
            wElV[(size_t) k] += -1.2f * wEl[(size_t) k] * dt - 0.8f * wElV[(size_t) k] * dt + drive * 0.5f * nrand();
            wAz[(size_t) k] = std::clamp (wAz[(size_t) k] + wAzV[(size_t) k] * dt, -2.0f, 2.0f);
            wEl[(size_t) k] = std::clamp (wEl[(size_t) k] + wElV[(size_t) k] * dt, -0.8f, 0.8f);
        }
        for (int k = 0; k < Synth::kLayers; ++k)
        {
            auto& c = srcCtl[(size_t) k];
            float az = baseAz + (k - 1.5f) * params.layerSpread * (float) M_PI * 0.5f + 0.25f * zNow[std::min (kZ - 1, 5 + k)] * params.layerSpread + wAz[(size_t) k];
            float el = std::clamp (baseEl + 0.12f * zNow[std::min (kZ - 1, 9 + k)] * params.elevSpan + wEl[(size_t) k] * std::max (0.2f, params.elevSpan), -1.4f, 1.4f);
            az += std::clamp (params.wxSpace, 0.0f, 1.0f) * wxYaw;
            rotateDir (az, el);
            const float tAz = az, tEl = el;
            // smooth toward the target (no zipper), the uncertain the slower
            const float k1 = std::clamp (dt * (8.0f - 6.0f * sdAz), 0.01f, 1.0f);
            float d = std::remainder (tAz - c.az, 2 * (float) M_PI);
            c.az += k1 * d; c.el += k1 * (tEl - c.el);
            c.width = std::clamp (0.25f + f * predW * 2.6f + (1 - f) * 0.5f, 0.0f, (float) M_PI);
            c.diffuse = std::clamp (f * predDiff * 0.7f, 0.0f, 0.9f);
            c.dist = params.distance * (1 + f * predDiff * 1.5f) * (1 + std::clamp (params.wxSpace, 0.0f, 1.0f) * (0.8f * params.wxCloud + 1.2f * (1 - params.wxVis)));
            c.diffuse = std::clamp (c.diffuse + std::clamp (params.wxSpace, 0.0f, 1.0f) * 0.4f * params.wxCloud, 0.0f, 0.9f);
            c.send = 0.2f + 0.6f * (f * predDiff + (1 - f) * 0.4f);
        }
        // the dry input: not rendered by the scene (renderSpatial adds it as it is, or plainly encoded at the front for
        // AmbiX: the stereo pair at ±30°); shown at the front
        auto& dry = srcCtl[4]; dry.az = 0; dry.el = 0; dry.width = (float) M_PI / 3; dry.dist = 1; dry.diffuse = 0; dry.send = 0;
    }

    /** the convolution's settings for this block; false when it is off (mix 0) */
    bool convSettings (int channels)
    {
        nconv.channels.store (channels); nconv.lengthSec.store (params.convLength); nconv.rateSec.store (params.convRate);
        nconv.preDelayMs.store (params.convPreDelay); nconv.frozen.store (params.convFreeze);
        return params.convMix > 0.0005f;
    }
public:
    dsp::NeuralConvolver& convolution() { return nconv; }
private:
    /** the room: the knobs, moved toward the input's room (measured, or as the room network predicts it for the
        current latent) by roomLearn — size, reverb time, its high-frequency part, early reflections, the late field */
    void applyRoom (float dt)
    {
        const float k = std::clamp (params.roomLearn, 0.0f, 1.0f);
        const auto& q = roomPredNow;   // (= measured until the room network has learned)
        // the knobs in physical units: room 0.3..3 (x a 9 x 7 x 3.5 m box), decay 0..1 -> 0.2..8 s
        const float knobRt = 0.2f * std::pow (40.0f, std::clamp (params.roomDecay, 0.0f, 1.0f));
        const float learnedSize = std::clamp (q[11] / 6.0f, 0.3f, 3.0f);                       // estimated size (m) over the 6 m box scale
        const float learnedRt = std::clamp (q[0], 0.1f, 8.0f);
        const float learnedHf = std::clamp (q[2] / std::max (0.05f, q[1]), 0.15f, 1.3f);       // RT60 high / low
        const float learnedEarly = std::clamp (0.15f + 1.2f * q[7], 0.0f, 1.0f);              // reflection strength
        const float lateFrac = 1.0f / (1.0f + std::pow (10.0f, std::clamp (q[5], -15.0f, 30.0f) / 10.0f));   // from C50
        const float learnedLate = std::clamp (0.1f + 1.4f * lateFrac, 0.0f, 1.0f);
        const float learnedPre = std::clamp (q[6], 0.0f, 60.0f);
        const float tSize = params.room + (learnedSize - params.room) * k;
        const float tRt = std::exp (std::log (knobRt) + (std::log (learnedRt) - std::log (knobRt)) * k);
        const float tHf = 0.8f + (learnedHf - 0.8f) * k;
        const float tEarly = params.early + (learnedEarly - params.early) * k, tLate = params.late + (learnedLate - params.late) * k;
        const float tPre = 8 * (1 - k) + learnedPre * k;
        // rain: wet surfaces, a longer and louder late field
        const float rainK = std::clamp (params.wxSpace, 0.0f, 1.0f) * params.wxRain;
        const float a = 1 - std::exp (-dt / 0.6f);   // ~0.6 s glide: the room breathes, it does not jump
        rSize += (tSize - rSize) * a; rRt += (tRt * (1 + 0.8f * rainK) - rRt) * a; rHf += (tHf - rHf) * a; rEarly += (tEarly - rEarly) * a; rLate += (std::clamp (tLate + 0.4f * rainK, 0.0f, 1.0f) - rLate) * a; rPre += (tPre - rPre) * a;
        scene.roomSize = rSize; scene.rt60 = rRt; scene.hfRatio = rHf; scene.early = rEarly; scene.late = rLate; scene.preDelayMs = rPre;
        scene.decay = params.roomDecay;
    }

    void renderSpatial (const float* inL, const float* inR, int offset, int seg)
    {
        scene.setOrder (params.order, (OutFormat) std::clamp (params.format, 0, 5));
        applyRoom ((float) seg / sr);
        placeSources ((float) seg / sr);
        float* Ls[4]; float* Rs[4]; for (int k = 0; k < 4; ++k) { Ls[k] = layL[(size_t) k].data(); Rs[k] = layR[(size_t) k].data(); }
        synth.renderLayers (Ls, Rs, seg, (Combine) std::clamp (params.combine, 0, 3), morphNow);
        // the layers' sum: what the neural convolution hears
        for (int s2 = 0; s2 < seg; ++s2) { float a = 0, b = 0; for (int k = 0; k < 4; ++k) { a += Ls[k][s2]; b += Rs[k][s2]; } wetL[(size_t) s2] = a; wetR[(size_t) s2] = b; }
        const float og = dbToGain (params.outDb + autoGainDb) * params.mix;
        // the neural convolution in first-order ambisonics (W Y Z X): a diffuse field written by the network
        scene.extFoaGain = 0;
        if (convSettings (4))
        {
            for (int s2 = 0; s2 < seg; ++s2) convMono[(size_t) s2] = 0.5f * (wetL[(size_t) s2] + wetR[(size_t) s2]) * og;
            float* co[4] = { convOut[0].data(), convOut[1].data(), convOut[2].data(), convOut[3].data() };
            nconv.process (convMono.data(), co, 4, seg);
            for (int c = 0; c < 4; ++c) scene.extFoa[(size_t) c] = co[c];
            scene.extFoaGain = params.convMix;
        }
        for (int k = 0; k < 4; ++k) for (int s2 = 0; s2 < seg; ++s2) { Ls[k][s2] *= og; Rs[k][s2] *= og; if (params.keysOnly) { const float g = gate.next(); Ls[k][s2] *= g; Rs[k][s2] *= g; } }
        for (int k = 0; k < 4; ++k) for (int s2 = 0; s2 < seg; ++s2) meters.wetPeak = std::max (meters.wetPeak, std::max (std::abs (Ls[k][s2]), std::abs (Rs[k][s2])));
        std::array<const float*, SpatialScene::kSources> l {}, r {};
        for (int k = 0; k < 4; ++k) { const bool live = synth.layerLive (k) || (k == 0 && (params.combine >= 2)); l[(size_t) k] = live ? Ls[k] : nullptr; r[(size_t) k] = live ? Rs[k] : nullptr; }
        float* outs[ambi::kCh]; const int nOut = std::min (spatialN, ambi::kCh);
        for (int c = 0; c < nOut; ++c) outs[c] = spatialOut[c] + offset;
        scene.process (l, r, srcCtl, outs, nOut, seg);
        for (int c = 0; c < nOut; ++c) for (int s2 = 0; s2 < seg; ++s2) if (! std::isfinite (outs[c][s2])) outs[c][s2] = 0;
        const auto fmt = (OutFormat) std::clamp (params.format, 0, 5);
        const bool ambix = fmt == OutFormat::Ambix;
        // auto gain: the loudness of what the scene makes of the synthesis (room, distance and decoder included), at
        // unity output gain — W for AmbiX, the pair for stereo and binaural, half the total power over speakers
        // (a front source has the stereo pair's power there); held while the mix is 0
        if (! params.autoGain) autoGainStep (inL, inR, wetL.data(), wetR.data(), seg);
        else if (og > 1e-4f)
        {
            const float inv = 1.0f / og;
            for (int s2 = 0; s2 < seg; ++s2)
            {
                float p = 0;
                if (ambix) p = outs[0][s2] * outs[0][s2];
                else if (fmt == OutFormat::Stereo || fmt == OutFormat::Binaural) p = 0.5f * (outs[0][s2] * outs[0][s2] + outs[1][s2] * outs[1][s2]);
                else { for (int c = 0; c < nOut; ++c) p += outs[c][s2] * outs[c][s2]; p *= 0.5f; }
                wetL[(size_t) s2] = wetR[(size_t) s2] = std::sqrt (p) * inv;
            }
            autoGainStep (inL, inR, wetL.data(), wetR.data(), seg);
        }
        // the dry input, as it is: on the first pair (stereo, binaural, the speakers' front left / right) — at mix 0 the
        // output is the input, delayed only by the limiter — or, for AmbiX, plainly encoded as a stereo pair at ±30°
        // in front (each side at half: W = the input's mid), with no distance, room or air
        if (const float dw = 1 - params.mix; dw > 0)
        {
            if (ambix)
            {
                const int nc = std::min (nOut, scene.channels());
                const auto yl = ambi::sh ((float) M_PI / 6, 0, scene.ord()), yr = ambi::sh (-(float) M_PI / 6, 0, scene.ord());
                for (int c = 0; c < nc; ++c)
                {
                    const float gl = 0.5f * dw * yl[(size_t) c], gr = 0.5f * dw * yr[(size_t) c];
                    for (int s2 = 0; s2 < seg; ++s2) outs[c][s2] += gl * inL[s2] + gr * inR[s2];
                }
            }
            else for (int s2 = 0; s2 < seg; ++s2) { outs[0][s2] += dw * inL[s2]; outs[1][s2] += dw * inR[s2]; }
        }
        // the radio, dry: on the first pair (stereo, binaural, speakers), or into W (ambix)
        if (dryAddGain > 0)
        {
            for (int s2 = 0; s2 < seg; ++s2)
            {
                if (ambix) outs[0][s2] += dryAddGain * 0.5f * (dryAddL[offset + s2] + dryAddR[offset + s2]);
                else { outs[0][s2] += dryAddGain * dryAddL[offset + s2]; if (nOut > 1) outs[1][s2] += dryAddGain * dryAddR[offset + s2]; }
            }
        }
        // every output channel through the linked limiter at the ceiling
        for (int c = 0; c < nOut; ++c) for (int s2 = 0; s2 < seg; ++s2) { float& x = outs[c][s2]; if (! std::isfinite (x)) x = 0; meters.preLimPeak = std::max (meters.preLimPeak, std::abs (x)); }
        limiter.process (outs, nOut, seg, dbToGain (params.ceilingDb), params.limiter);
        double e = 0; for (int c = 0; c < std::min (2, nOut); ++c) for (int s2 = 0; s2 < seg; ++s2) e += outs[c][s2] * outs[c][s2];
        meters.outSq += (float) e * 0.5f; meters.n += seg;
        outLoud = 0.9f * outLoud + 0.1f * (float) (10 * std::log10 (e / (2 * seg) + 1e-12));
    }

    /** auto gain: over a few seconds, bring the synthesis to the input's loudness (held while the input is silent) */
    void autoGainStep (const float* inL, const float* inR, const float* wL, const float* wR, int seg)
    {
        if (! params.autoGain) { autoGainDb = 0; return; }
        double pi = 0, pw = 0;
        for (int k = 0; k < seg; ++k) { pi += 0.5 * (inL[k] * inL[k] + inR[k] * inR[k]); pw += 0.5 * (wL[k] * wL[k] + wR[k] * wR[k]); }
        // (1.3) a non-finite block is skipped, and a non-finite average starts again: a NaN in either used to freeze
        // the auto gain where it was for the rest of the session
        if (! std::isfinite (pi) || ! std::isfinite (pw)) return;
        if (! std::isfinite (inPowSlow) || ! std::isfinite (wetPowSlow) || ! std::isfinite (autoGainDb)) { inPowSlow = wetPowSlow = 0; autoGainDb = 0; ++recoveries; }
        const float a = 1 - std::exp (-(float) seg / (3.0f * sr));
        inPowSlow += a * ((float) (pi / seg) - inPowSlow); wetPowSlow += a * ((float) (pw / seg) - wetPowSlow);
        if (inPowSlow > 1e-5f && wetPowSlow > 1e-9f)      // input above about -50 dBFS
        {
            const float target = std::clamp (10.0f * std::log10 (inPowSlow / wetPowSlow), -24.0f, 24.0f);
            autoGainDb += (target - autoGainDb) * std::min (1.0f, (float) seg / (2.0f * sr));
        }
    }
    static float toDb (float x) { return x > 1e-6f ? 20.0f * std::log10 (x) : -120.0f; }
    /** the meters since the last hop into the telemetry (called under telLock) */
    void publishMeters()
    {
        tel.gInPeak = toDb (meters.inPeak); tel.gWetPeak = toDb (meters.wetPeak); tel.gPreLimPeak = toDb (meters.preLimPeak);
        tel.gOutPeak = toDb (limiter.outPeak); tel.gReduction = std::max (0.0f, -toDb (std::min (1.0f, limiter.minGain)));
        tel.gInRms = meters.n > 0 || meters.inSq > 0 ? toDb (std::sqrt (meters.inSq / std::max (1L, meters.n))) : -120;
        tel.gOutRms = meters.n > 0 ? toDb (std::sqrt (meters.outSq / std::max (1L, meters.n))) : -120;
        for (int k = 0; k < Synth::kLayers; ++k) tel.gLayerPeak[k] = synth.layerLive (k) ? toDb (synth.layerPeak[k]) : -120;
        tel.gOvers += limiter.overs; tel.gOutOvers += limiter.outOvers;
        tel.gAutoDb = autoGainDb; tel.gCeilingDb = params.ceilingDb; tel.gLatency = limiter.latency(); tel.gLimiter = params.limiter;
        meters.reset(); limiter.inPeak = limiter.outPeak = 0; limiter.minGain = 1; limiter.overs = limiter.outOvers = 0;
    }
public:
    /** the output limiter's delay (the host is told) */
    int latencySamples() const { return limiter.latency(); }
    /** the overs counters back to zero (the gain page's reset) */
    void resetOvers() { std::lock_guard<std::mutex> l (telLock); tel.gOvers = tel.gOutOvers = 0; }
private:

    void applyEngineParams()
    {
        synth.grains.sizeMs = params.grainSize; synth.grains.spray = params.spray; synth.grains.beta = params.focus;
        synth.grains.pitchFollow = params.pitchFollow;
        synth.mosaic.space = (Space) std::clamp (params.space, 0, 3); synth.mosaic.mode = std::clamp (params.playback, 0, 2);
        synth.mosaic.ringK = params.ringSize; synth.mosaic.pitchFollow = params.pitchFollow;
        synth.phantom.imprint = params.imprint;
    }

    struct Env
    {
        float v = 0, a = 0.01f, r = 0.5f, sr = 48000; bool on = false;
        float next() { const float t = on ? 1.0f : 0.0f; const float tc = on ? a : r; v += (t - v) * (1 - std::exp (-1.0f / (std::max (0.001f, tc) * sr))); return v; }
    } gate;

    void handleMidi (const MidiEv& e)
    {
        if (e.type == 1) { held.push_back (e.note); noteVel = e.vel / 127.0f; gate.on = true; }
        else if (e.type == 0) { held.erase (std::remove (held.begin(), held.end(), e.note), held.end()); gate.on = ! held.empty(); }
        else if (e.type == 2) bend = e.bend;
        gate.a = params.attack; gate.r = params.release;
    }

    void hop (const RawFrame& raw)
    {
        ++hopCount;
        const bool present = raw.loud > params.gateDb;
        presence += ((present ? 1.0f : 0.0f) - presence) * (present ? 0.2f : 0.02f);
        // ---- feed the brain
        FeedItem it; toFeatures (raw, it.x);
        std::copy (raw.harm, raw.harm + kHarm, it.harm); std::copy (raw.noise, raw.noise + kNoise, it.noise);
        std::copy (cond.begin(), cond.end(), it.cond); it.voiced = raw.voicing;
        // (1.3) the learning gates, and why it is (not) learning, for the header
        fluxAvg += (raw.flux - fluxAvg) * 0.001f;   // ~10 s
        sinceOnset = raw.onset ? 0 : sinceOnset + 1;
        int why = 0;
        if (! params.learn) why = 1;
        else if (! params.listen) why = 2;
        else if (! present) why = 3;
        else if (! params.learnOpen) why = 7;
        else if (params.learnVoicing > 0.001f && raw.voicing < params.learnVoicing) why = 4;
        else if (params.learnActivity > 0.001f && raw.flux < params.learnActivity * fluxAvg) why = 5;
        else if (params.learnTransient == 1 && sinceOnset > 10) why = 6;
        else if (params.learnTransient == 2 && sinceOnset <= 5) why = 6;
        learnWhy.store (why, std::memory_order_relaxed);
        it.learn = why == 0;
        it.hasSpat = stereoIn && present;
        std::copy (spatNow.begin(), spatNow.end(), it.spat);
        it.hasRoom = params.spatial && roomValid && present;
        std::copy (roomNow.begin(), roomNow.end(), it.room);
        if (params.listen || present) ring->push (it);
        // carrier for imprinting
        analyser.window (carrierWin.data());

        // ---- inference
        const Snapshot& S = brain->acquire();
        const auto tInfer0 = std::chrono::steady_clock::now(); const double cpu0 = timeCpu.load (std::memory_order_relaxed) ? threadCpuUs() : 0.0;
        // the brain changed size (small / medium / large): the GRU's memory and the reservoir's state belong to the old
        // networks (their sizes may differ) and start again; the latent, the drift and everything else carry on
        if (S.archEpoch != seenArchEpoch) { std::fill (gruH, gruH + kMaxGruH, 0.0f); std::fill (esnS.begin(), esnS.end(), 0.0f); seenArchEpoch = S.archEpoch; archSeen.store ((int) S.arch, std::memory_order_relaxed); }
        const int gH = std::min (S.gru.gru.H, kMaxGruH);
        float xs[kFeat]; S.feat.apply (it.x, xs); for (auto& v : xs) v = std::clamp (v, -6.0f, 6.0f);
        float zIn[kZ]; S.vae.encode (xs, cond.data(), zIn);
        // (1.3) every state carried from hop to hop is checked: one non-finite value used to stay in the GRU's memory,
        // the reservoir, the drift and the previous latent for good — the network went dead (black cells, silence)
        // until the plug-in was reloaded. Now it is reset where it appears and counted on the health panel.
        auto finiteN = [] (const float* v, int n) { for (int i = 0; i < n; ++i) if (! std::isfinite (v[i])) return false; return true; };
        bool recovered = false;
        if (! finiteN (zPrev, kZ) || ! finiteN (driftV, kZ)) { std::fill (zPrev, zPrev + kZ, 0.0f); std::fill (driftV, driftV + kZ, 0.0f); recovered = true; }
        if (! finiteN (gruH, gH)) { std::fill (gruH, gruH + kMaxGruH, 0.0f); recovered = true; }
        if (! finiteN (zIn, kZ)) { std::fill (zIn, zIn + kZ, 0.0f); recovered = true; }
        // dream forward: the dreamer steps each time its phase passes 1 (dream speed; up to 4 steps a hop), each step
        // fed the last; between steps the dream glides to where it stepped (at speed 1: one step a hop, no glide, as before)
        float zG[kZ], zE[kZ], zD[kZ];
        std::normal_distribution<float> nd;
        if (! finiteN (zDNext, kZ) || ! finiteN (zDCur, kZ)) { std::copy (zPrev, zPrev + kZ, zDNext); std::copy (zPrev, zPrev + kZ, zDCur); recovered = true; }
        const float dsp = std::clamp (params.dreamSpeed, 0.0005f, 4.0f);
        const float tempNow = params.temperature * autonomy.tempScale();   // (1.3 slow dreamer) its predicted spread scales the dream's
        dreamPhase += dsp;
        for (int st = 0; dreamPhase >= 1 && st < 4; ++st)
        {
            const float* from = st == 0 ? zPrev : zDNext;
            S.gru.step (from, cond.data(), gruH, zG, tempNow, rng);   // ((1.3 slow dreamer) tempNow)
            if (! finiteN (zG, kZ) || ! finiteN (gruH, gH)) { std::fill (gruH, gruH + kMaxGruH, 0.0f); std::copy (from, from + kZ, zG); recovered = true; }
            float ein[EchoState::I]; std::copy (from, from + kZ, ein); std::copy (cond.begin(), cond.end(), ein + kZ);
            if (! S.esn.W.empty() && (int) esnS.size() >= S.esn.N) { S.esn.advance (esnS.data(), ein); S.esn.readout (esnS.data(), zE); }
            else std::copy (from, from + kZ, zE);
            if (! finiteN (zE, kZ) || ! finiteN (esnS.data(), (int) esnS.size())) { std::fill (esnS.begin(), esnS.end(), 0.0f); std::copy (zG, zG + kZ, zE); recovered = true; }
            for (int j = 0; j < kZ; ++j)
            {
                zE[j] += tempNow * 0.3f * nd (rng);   // ((1.3 slow dreamer) tempNow)
                zDNext[j] = params.dreamEngine == 0 ? zG[j] : params.dreamEngine == 1 ? zE[j] : 0.5f * (zG[j] + zE[j]);
            }
            autonomy.steer (zDNext);   // (1.3 slow dreamer) the slow dreamer's target pulls each dream step
            dreamPhase -= 1;
        }
        dreamPhase = std::min (dreamPhase, 1.0f);
        { const float g = std::min (1.0f, dsp); for (int j = 0; j < kZ; ++j) { zDCur[j] += g * (zDNext[j] - zDCur[j]); zD[j] = zDCur[j]; } }
        const float evo = std::clamp (params.netSpeed, 0.0005f, 4.0f);
        // lucidity: how much the input steers (only when there is input); the notes' "dream" axis leans away from it
        float lucid = std::clamp (params.lucid - 0.3f * axis (TextEmbed::Dream), 0.0f, 1.0f) * presence;   // ((1.3 ecology) not const)
        float z[kZ];
        for (int j = 0; j < kZ; ++j) z[j] = lucid * zIn[j] + (1 - lucid) * zD[j];
        // (1.3 ecology) autonomous: live / imagined / learned by the balance; the live share stands for lucidity
        Autonomy::EcoIn ecoIn; ecoIn.wLearn = params.ecoLearned; ecoIn.wImag = params.ecoImagined; ecoIn.wLive = params.ecoLive; ecoIn.presence = presence;
        ecoIn.routeSpeed = params.routeSpeed; ecoIn.focus = params.focus; ecoIn.route = &route; ecoIn.corpus = &corpus;
        if (params.ecology) { lucid = autonomy.ecoMix (z, zIn, zD, ecoIn, S, rng); autonomy.ecoCarryDream (zDCur, zDNext, z); }
        // probe / route gravity
        float zp[kZ]; bool havePull = false;
        if (params.route && route.size() >= 2)
        {
            routePos += evo * params.routeSpeed / 60.0f * analyser.hopSize() / sr;
            const int segN = (int) route.size();
            const float p = std::fmod (routePos, (float) segN); const int a = (int) p; const float f = p - a;
            const int na = route[(size_t) a], nb = route[(size_t) ((a + 1) % segN)];
            for (int j = 0; j < kZ; ++j) zp[j] = S.som.w[(size_t) na * kZ + j] * (1 - f) + S.som.w[(size_t) nb * kZ + j] * f;
            havePull = true;
        }
        else if (params.gravity > 0.001f) { S.som.at (params.probeX, params.probeY, zp); havePull = true; }
        const float grav = params.route ? std::max (params.gravity, 0.85f) : params.gravity;
        float zBeforePull[kZ]; std::copy (z, z + kZ, zBeforePull);
        if (havePull) for (int j = 0; j < kZ; ++j) z[j] += grav * (zp[j] - z[j]);
        for (int j = 0; j < kZ; ++j) labPull[j] = z[j] - zBeforePull[j];
        labLucid = lucid; labGrav = havePull ? grav : 0.0f; labHavePull = havePull;
        // drift: an Ornstein–Uhlenbeck walk through latent space
        const float dr = std::clamp (params.drift + 0.3f * axis (TextEmbed::Motion), 0.0f, 1.0f);
        const float dDecay = std::pow (0.97f, evo), dStep = dr * 0.12f * std::sqrt (evo);
        for (int j = 0; j < kZ; ++j) { driftV[j] = dDecay * driftV[j] + dStep * nd (rng); z[j] = std::clamp (z[j] + driftV[j], -5.0f, 5.0f); labDrift[j] = driftV[j]; }
        labDriftMix = dr;
        if (! finiteN (z, kZ)) { std::fill (z, z + kZ, 0.0f); std::fill (driftV, driftV + kZ, 0.0f); std::fill (gruH, gruH + kMaxGruH, 0.0f); recovered = true; }
        // the network's evolution speed: the latent moves toward where it is pulled by at most `evo` of the way a hop
        if (evo < 0.999f) { if (! finiteN (zEvo, kZ)) std::copy (z, z + kZ, zEvo); for (int j = 0; j < kZ; ++j) { zEvo[j] += evo * (z[j] - zEvo[j]); z[j] = zEvo[j]; } }
        else std::copy (z, z + kZ, zEvo);
        std::copy (z, z + kZ, zPrev);
        // decode
        float out[kOut]; S.vae.decode (z, cond.data(), out);
        const bool decodedOk = finiteN (out, kOut);
        if (! decodedOk) { std::fill (out, out + kOut, 0.0f); recovered = true; }   // (the analysis drives the engines this hop)
        if (recovered) { ++recoveries; brain->stats.health.audioRecoveries++; }
        lastHopMs = ml::Stats::nowMs();
        engineResetCount.store (synth.engineResets, std::memory_order_relaxed);
        float feat[kFeat]; S.feat.undo (out, feat);
        float noiseDb[kNoise]; S.noise.undo (out + kFeat + kHarm, noiseDb);
        const int bmu = S.som.bmu (z), inBmu = S.som.bmu (zIn);
        // the spatial network: what stereo image goes with this latent (mean and σ, back in plain units)
        {
            float m[kSpatial], lv[kSpatial];
            S.spatial.infer (z, cond.data(), m, lv);
            for (int j = 0; j < kSpatial; ++j)
            {
                const float sd = std::sqrt (S.spat.var[(size_t) j] + 1e-4f);
                spatPredNow[(size_t) j] = m[j] * sd + S.spat.mean[(size_t) j];
                spatSdNow[(size_t) j] = std::exp (0.5f * lv[j]) * sd;
            }
            spatTrained = S.spatSteps > 100;
            // continuous map position of the latent (softmin over the stars), for the base direction in space
            float best[3] = { 1e30f, 1e30f, 1e30f }; int bi[3] = { 0, 0, 0 };
            for (int nn = 0; nn < kSom * kSom; ++nn)
            {
                float d = 0; for (int j = 0; j < kZ; ++j) { const float e = S.som.w[(size_t) nn * kZ + j] - z[j]; d += e * e; }
                for (int k = 0; k < 3; ++k) if (d < best[k]) { for (int q = 2; q > k; --q) { best[q] = best[q - 1]; bi[q] = bi[q - 1]; } best[k] = d; bi[k] = nn; break; }
            }
            float u = 0, v = 0, ws = 0;
            for (int k = 0; k < 3; ++k) { const float w = std::exp (-(best[k] - best[0]) * 2); u += w * ((bi[k] % kSom) + 0.5f) / kSom; v += w * ((bi[k] / kSom) + 0.5f) / kSom; ws += w; }
            mapU = u / ws; mapV = v / ws;
            // latent speed (for the wander): how far z moved since the last hop
            float dz = 0; for (int j = 0; j < kZ; ++j) { const float e = z[j] - zNow[j]; dz += e * e; }
            zSpeed = 0.9f * zSpeed + 0.1f * std::sqrt (dz);
            std::copy (z, z + kZ, zNow);
        }
        // the room network: what room goes with this latent (until it has learned: the input's measured room)
        if (params.spatial)
        {
            roomTrained = S.roomSteps > 100 && S.roomN.var.size() == (size_t) kRoom;
            if (roomTrained)
            {
                float m[kRoom], lv[kRoom];
                S.room.infer (z, cond.data(), m, lv);
                for (int j = 0; j < kRoom; ++j)
                {
                    const float sd = std::sqrt (S.roomN.var[(size_t) j] + 1e-4f);
                    roomPredNow[(size_t) j] = m[j] * sd + S.roomN.mean[(size_t) j];
                    roomSdNow[(size_t) j] = std::exp (0.5f * lv[j]) * sd;
                }
                // physical ranges (a regression can step outside them)
                static const float lo[kRoom] = { 0.08f, 0.08f, 0.08f, 0.05f, -20, -15, 0, 0, 0, 0, 0, 1 };
                static const float hi[kRoom] = { 12, 12, 12, 12, 30, 30, 60, 1, 1, 1, 12, 60 };
                for (int j = 0; j < kRoom; ++j) roomPredNow[(size_t) j] = std::clamp (roomPredNow[(size_t) j], lo[j], hi[j]);
            }
            else { roomPredNow = roomNow; roomSdNow.fill (0); }
        }
        {   // (the network's own cost this hop: encode, dream, decode, the map, the spatial / room networks; for the network page)
            const float us = std::chrono::duration<float, std::micro> (std::chrono::steady_clock::now() - tInfer0).count();
            inferUs.store (0.98f * inferUs.load (std::memory_order_relaxed) + 0.02f * us, std::memory_order_relaxed);
            lastInferUs.store (us, std::memory_order_relaxed);
            if (cpu0 > 0) lastInferCpuUs.store ((float) (threadCpuUs() - cpu0), std::memory_order_relaxed);
        }
        const bool trained = S.steps > 200 && decodedOk;

        // ---- control frame
        Control c;
        const float tiltDb = (params.tilt + 0.6f * axis (TextEmbed::Bright)) * 12, warm = axis (TextEmbed::Warm);
        for (int b = 0; b < kMel; ++b)
        {
            const float octFrom1k = (float) b / kMel * 7 - 3.5f;   // rough position of the band in octaves
            c.mel[b] = (trained ? feat[b] : raw.mel[b]) + tiltDb * octFrom1k / 3.5f - warm * 6 * std::max (0.0f, octFrom1k) / 3.5f;
        }
        double cs = 0; for (int k = 0; k < kChroma; ++k) { c.chroma[k] = std::max (0.0f, trained ? feat[kMel + k] : raw.chroma[k]); cs += c.chroma[k]; }
        for (auto& v : c.chroma) v = cs > 0 ? v / (float) cs : 1.0f / kChroma;
        float mx = -1e9f; for (int k = 0; k < kHarm; ++k) mx = std::max (mx, out[kFeat + k]);
        double hs = 0; for (int k = 0; k < kHarm; ++k) { c.harm[k] = trained ? std::exp (out[kFeat + k] - mx) : raw.harm[k]; hs += c.harm[k]; }
        for (auto& v : c.harm) v = hs > 0 ? v / (float) hs : 0;
        for (int k = 0; k < kNoise; ++k) c.noise[k] = (trained ? noiseDb[k] : raw.noise[k]) + 6 * axis (TextEmbed::Rough);
        const float netF0 = 440.0f * std::pow (2.0f, std::clamp (feat[kF0], -4.0f, 3.0f));
        float f0 = netF0;
        if (params.pitchSource == 0 && raw.f0 > 0 && present) f0 = raw.f0;
        if (! held.empty()) f0 = 440.0f * std::pow (2.0f, (held.back() - 69 + bend * 2) / 12.0f);
        f0 *= std::pow (2.0f, params.transpose / 12.0f);
        c.f0 = std::clamp (f0, 25.0f, 4000.0f);
        c.voicing = std::clamp (trained ? feat[kVoicing] : raw.voicing, 0.0f, 1.0f);
        // the loudness: the decoded one, drawn to the input's own by lucidity (a lucid network follows the input's
        // dynamics, which the decoder alone squeezes; a dream keeps what it decodes). Loudness is what a listener hears
        // first, so it follows sooner than the timbre does: by the square root of the lucidity
        c.loud = std::clamp (trained ? feat[kLoud] + std::sqrt (lucid) * (raw.loud - feat[kLoud]) : raw.loud, -80.0f, 0.0f);
        if (! held.empty() && params.keysOnly) c.loud = std::max (c.loud, -24.0f) + 6 * (noteVel - 0.7f);
        if (params.ecology) c.loud = autonomy.ecoLoud (c.loud, presence);   // (1.3 ecology) never silence without input
        c.centroid = 1000.0f * std::pow (2.0f, feat[kCentroid]);
        c.flatness = std::pow (10.0f, std::clamp (feat[kFlatness], -4.0f, 0.0f)) + 0.2f * std::max (0.0f, axis (TextEmbed::Rough));
        c.flux = std::max (0.0f, feat[kFlux]);
        labNetF0 = netF0; labTrained = trained; labSteps = S.steps;
        labPitchFrom = ! held.empty() ? 2 : (params.pitchSource == 0 && raw.f0 > 0 && present) ? 1 : 0;
        c.onset = raw.onset;
        if (params.ecology) c.onset = c.onset || autonomy.ecoOnset (presence);   // (1.3 ecology) strikes on the beats without input
        // the ear tones track the input's own pitch: YIN per hop, gated by its confidence, octave errors folded back
        // towards the held pitch, a 5-frame median, held through silence (or released)
        {
            float tracked = 0;
            if (present && raw.f0 > 0 && raw.voicing >= params.earConf)
            {
                float fNew = raw.f0;
                if (earHeld > 0)
                    for (float k : { 2.0f, 0.5f, 3.0f, 1.0f / 3.0f })   // an octave (or twelfth) off the held pitch: fold it back
                        if (std::abs (std::log2 (fNew / k / earHeld)) < 0.04f && std::abs (std::log2 (fNew / earHeld)) > 0.5f) { fNew /= k; break; }
                earRing[(size_t) (earRingPos++ % 5)] = fNew; earRingN = std::min (5, earRingN + 1);
                std::array<float, 5> tmp = earRing; std::sort (tmp.begin(), tmp.begin() + earRingN);
                tracked = earHeld = tmp[(size_t) (earRingN / 2)];
            }
            else
            {
                earRingN = 0;
                tracked = params.earHold ? earHeld : 0.0f;
            }
            c.earF0 = tracked > 0 ? tracked * std::pow (2.0f, params.transpose / 12.0f) : 0.0f;
            c.earMode = params.earTrack; c.earInterval = params.earInterval; c.earGlideMs = params.earGlide;
            earTracked.store (c.earF0);
        }
        std::copy (z, z + kZ, c.z);
        c.gate = 1;
        ctl = c;
        synth.setControl (c);
        if (controlTap) controlTap (c);
        // the convolution's impulse response is written from what the network decodes, while something is heard: when the
        // input falls silent the last response stays, so a sound's reverb rings out instead of being cut by a silent one
        if (present) nconv.setSeed (c);
        synth.grains.density *= std::max (0.2f, 1 + axis (TextEmbed::Dense));

        // morph source
        switch (params.morphSource)
        {
            case 1: morphNow = 0.5f + 0.5f * std::tanh (z[0] * 0.8f); break;
            case 2: morphNow = (float) (bmu % kSom) / (kSom - 1); break;
            case 3: lfo += params.morphRate * analyser.hopSize() / sr; morphNow = 0.5f + 0.5f * std::sin (kTwoPi * lfo); break;
            default: morphNow = params.morph; break;
        }

        // ---- remember this moment (corpus unit): at onsets and every 250 ms while listening
        if (params.listen && present && (raw.onset || hopCount - lastUnitHop >= 25) && corpus.written > (int64_t) (0.35f * sr))
        {
            Unit u; u.len = (int) (0.3f * sr); u.start = corpus.written - u.len;
            std::copy (zIn, zIn + kZ, u.z.begin()); melCepstrum (raw.mel, u.timbre.data());
            std::copy (raw.chroma, raw.chroma + kChroma, u.chroma.begin()); u.loud = raw.loud; u.f0 = raw.f0;
            corpus.add (u);
            lastUnitHop = hopCount;
        }
        // keep unit latents current as the network learns (a few per hop)
        for (int k = 0; k < 6 && ! corpus.units.empty(); ++k)
        {
            refreshIdx = (refreshIdx + 1) % (int) corpus.units.size();
            // re-encode from its stored timbre is not possible; nudge toward the encoder's view via the SOM node
            // that the unit currently maps to (keeps keys on the same manifold as the dream)
            auto& u = corpus.units[(size_t) refreshIdx];
            const int b = S.som.bmu (u.z.data());
            for (int j = 0; j < kZ; ++j) { const float t = S.som.w[(size_t) b * kZ + j]; if (std::isfinite (t)) u.z[(size_t) j] += 0.02f * (t - u.z[(size_t) j]); }
        }

        // (1.3 slow dreamer + ecology) the beat's summary, the slow dreamer's step, the ecology's care
        {
            Autonomy::HopIn ah; ah.z = z; ah.loudStd = out[kLoud]; ah.rawX = it.x; ah.learn = it.learn; ah.cond = cond.data(); ah.presence = presence;
            ah.lead = params.slowLead; ah.freeBpm = params.slowBpm; ah.temperature = params.temperature; ah.eco = params.ecology; ah.ecoIn = &ecoIn;
            autonomy.endHop (ah, S, rng);
        }
        // ---- telemetry
        {
            std::lock_guard<std::mutex> l (telLock);
            tel.autoTel = autonomy.tel;   // (1.3 slow dreamer + ecology)
            std::copy (z, z + kZ, tel.z); std::copy (zIn, zIn + kZ, tel.zIn); std::copy (zD, zD + kZ, tel.zDream);
            tel.bmu = bmu; tel.inputBmu = inBmu; tel.inLoud = raw.loud; tel.outLoud = outLoud; tel.f0 = c.f0; tel.voicing = c.voicing;
            tel.presence = presence; tel.surprise = brain->stats.surprise;
            std::copy (labPull, labPull + kZ, tel.zPull); std::copy (labDrift, labDrift + kZ, tel.zDrift);
            tel.lucidMix = labLucid; tel.gravMix = labGrav; tel.driftMix = labDriftMix; tel.havePull = labHavePull; tel.netDrives = labTrained;
            std::copy (c.harm, c.harm + kHarm, tel.synHarm); std::copy (c.noise, c.noise + kNoise, tel.synNoise);
            tel.netF0 = labNetF0; tel.synF0 = c.f0; tel.synVoicing = c.voicing; tel.synLoud = c.loud; tel.synCentroid = c.centroid; tel.synFlat = c.flatness; tel.synFlux = c.flux;
            tel.pitchFrom = labPitchFrom; tel.netSteps = labSteps;
            std::copy (c.mel, c.mel + kMel, tel.mel); std::copy (raw.mel, raw.mel + kMel, tel.melIn); std::copy (c.chroma, c.chroma + kChroma, tel.chroma);
            std::copy (synth.lastW, synth.lastW + Synth::kLayers, tel.weights);
            publishMeters();
            // probe results: the nearest remembered moments ("signals") to where we are
            tel.nHits = 0;
            std::array<std::pair<float, int>, 8> best; int nb = 0;
            for (int k = 0; k < (int) corpus.units.size(); ++k)
            {
                const auto& u = corpus.units[(size_t) k];
                if (! corpus.valid (u)) continue;
                float d = 0; for (int j = 0; j < kZ; ++j) { const float e = u.z[(size_t) j] - z[j]; d += e * e; }
                if (nb < 8) best[(size_t) nb++] = { d, k };
                else { auto w = std::max_element (best.begin(), best.end()); if (d < w->first) *w = { d, k }; }
            }
            std::sort (best.begin(), best.begin() + nb);
            for (int k = 0; k < nb; ++k)
            {
                const auto& u = corpus.units[(size_t) best[(size_t) k].second];
                tel.hits[(size_t) k] = { best[(size_t) k].second, std::exp (-0.5f * best[(size_t) k].first), u.loud, u.f0 };
            }
            tel.nHits = nb; tel.corpusUnits = corpus.count(); tel.routePos = routePos; tel.hop = hopCount;
            std::copy (spatNow.begin(), spatNow.end(), tel.spatIn); std::copy (spatPredNow.begin(), spatPredNow.end(), tel.spatPred);
            std::copy (spatSdNow.begin(), spatSdNow.end(), tel.spatSd); tel.stereoInput = stereoIn; tel.spatSteps = S.spatSteps;
            for (int k = 0; k < 5; ++k) tel.sources[(size_t) k] = { srcCtl[(size_t) k].az, srcCtl[(size_t) k].el, srcCtl[(size_t) k].width, srcCtl[(size_t) k].dist, k < 4 ? synth.lastW[k] * (synth.layerLive (k) ? 1.0f : 0.0f) : 1 - params.mix };
            const auto& rd = scene.reflectionDirs(); tel.nRefl = (int) std::min<size_t> (6, rd.size());
            for (int k = 0; k < tel.nRefl; ++k) tel.reflections[(size_t) k] = rd[(size_t) k];
            tel.fieldAz = scene.fieldAz; tel.fieldEl = scene.fieldEl; tel.fieldDiffuse = scene.fieldDiffuse;
            std::copy (roomNow.begin(), roomNow.end(), tel.roomIn); std::copy (roomPredNow.begin(), roomPredNow.end(), tel.roomPred);
            std::copy (roomSdNow.begin(), roomSdNow.end(), tel.roomSd); tel.roomValid = roomValid; tel.roomSteps = S.roomSteps;
            tel.roomSizeNow = scene.roomSize; tel.roomRt60Now = scene.rt60; tel.roomHfNow = scene.hfRatio; tel.roomEarlyNow = scene.early;
            tel.roomLateNow = scene.late; tel.roomPreDelayMs = scene.preDelayMs; tel.wanderNow = wanderLevel; tel.wxYawNow = std::clamp (params.wxSpace, 0.0f, 1.0f) * wxYaw; tel.orbitNow = orbitPhase;
            for (int k = 0; k < 256; ++k) { tel.scopeL[(size_t) k] = scope[(size_t) ((scopePos + k) % 256)].first; tel.scopeR[(size_t) k] = scope[(size_t) ((scopePos + k) % 256)].second; }
        }
        brain->release();
    }

    std::shared_ptr<Brain> brain; std::shared_ptr<Brain::Ring> ring;
    float sr = 48000; int sinceHop = 0; uint64_t hopCount = 0, lastUnitHop = 0;
    Analyser analyser; Corpus corpus; Synth synth; Stargate stargate; Nebula nebula;
    Limiter limiter; GainMeters meters; float autoGainDb = 0, inPowSlow = 0, wetPowSlow = 0;
    std::vector<float> wetL, wetR, mono; std::array<float, 2048> carrierWin {};
    float earHeld = 0; std::array<float, 5> earRing {}; int earRingPos = 0, earRingN = 0;
public:
    std::atomic<float> earTracked { 0 };   // the ear tones' tracked input pitch (Hz), for the display
private:
    std::array<float, kCond> cond {}, pendingCond {}; std::atomic<bool> notesChanged { false }; std::mutex notesLock; std::vector<std::string> noteWords;
    std::vector<int> route, pendingRoute; std::atomic<bool> routeChanged { false }; std::mutex routeLock; float routePos = 0;
    std::array<std::vector<float>, 4> safeIn;   // (1.3) the input with non-finite samples silenced, when needed
    float gruH[kMaxGruH] {}; std::vector<float> esnS; float zPrev[kZ] {}, driftV[kZ] {}; uint64_t seenArchEpoch = ~0ull;
    float zDNext[kZ] {}, zDCur[kZ] {}, zEvo[kZ] {}, dreamPhase = 0;
    float fluxAvg = 0; int sinceOnset = 1000;   // (1.3) the dream's step and glide; the evolving latent
public:
    std::atomic<uint64_t> recoveries { 0 }, lastHopMs { 0 };
    /** the network's inference per 10 ms hop on this instance's audio thread (µs, smoothed over ~50 hops), and the
        brain size it last ran (Arch as int; -1 before the first hop) */
    std::atomic<float> inferUs { 0 }, lastInferUs { 0 }; std::atomic<int> archSeen { -1 };
    /** benchmarks only (tests/BrainBench.cpp): also time the inference in this thread's CPU time (lastInferCpuUs), which
        other programs' load does not inflate; off in the plug-in (no clock call the audio thread does not need) */
    static inline std::atomic<bool> timeCpu { false };
    std::atomic<float> lastInferCpuUs { 0 };
    static double threadCpuUs()
    {
       #if defined(_WIN32)
        return std::chrono::duration<double, std::micro> (std::chrono::steady_clock::now().time_since_epoch()).count();   // (Windows: wall time)
       #else
        timespec ts {}; clock_gettime (CLOCK_THREAD_CPUTIME_ID, &ts); return (double) ts.tv_sec * 1e6 + (double) ts.tv_nsec * 1e-3;
       #endif
    }
    /** why the network is or is not learning from this instance now: 0 learning, 1 learning off / offline, 2 listen off,
        3 under the loudness gate, 4 voicing under its gate, 5 activity under its gate, 6 the transient rule,
        7 the learn gate closed */
    std::atomic<int> learnWhy { 0 };
    static const char* learnWhyText (int w)
    {
        static const char* t[] = { "learning", "learning off", "listen off", "under the gate", "not voiced", "too still", "transient rule", "gate closed" };
        return t[std::clamp (w, 0, 7)];
    }
    std::atomic<uint64_t> engineResetCount { 0 };   // (mirrors synth.engineResets for the UI)   // (1.3) health: this instance's own recoveries, its last hop
private:
    float presence = 0, morphNow = 0, lfo = 0, outLoud = -100, dcL = 0, dcR = 0, bend = 0, noteVel = 0.8f;
    std::vector<int> held; std::mt19937 rng { 7 };
    Control ctl; int refreshIdx = 0;
    std::mutex telLock; Telemetry tel;
    // the latent-to-synthesis path of the last hop (for the lab page)
    float labPull[kZ] {}, labDrift[kZ] {}, labLucid = 0, labGrav = 0, labDriftMix = 0, labNetF0 = 0; bool labHavePull = false, labTrained = false; int labPitchFrom = 0; uint64_t labSteps = 0;
    SpscRing<Chunk*, 64> inbox, done;
    StereoAnalyser stereo; std::array<float, kSpatial> spatNow {}, spatPredNow {}, spatSdNow {}; bool stereoIn = false, spatTrained = false;
    const float* dryAddL = nullptr; const float* dryAddR = nullptr; float dryAddGain = 0;
    dsp::NeuralConvolver nconv; std::vector<float> convMono; std::array<std::vector<float>, 4> convOut;
    RoomAnalyser roomAna; std::array<float, kRoomF> roomNow {}, roomPredNow {}, roomSdNow {}; bool roomValid = false, roomTrained = false;
    float zSpeed = 0, wanderLevel = 0, wxYaw = 0; std::array<float, Synth::kLayers> wAz {}, wEl {}, wAzV {}, wElV {}; uint32_t wSeed = 0x9e3779b9u;
    // the room the renderer uses, smoothed (a room changes slowly, never in steps)
    float rSize = 1, rRt = 0.6f, rHf = 0.8f, rEarly = 0.35f, rLate = 0.3f, rPre = 10;
    std::array<std::pair<float, float>, 256> scope {}; int scopePos = 0;
    SpatialScene scene; std::array<SourceCtl, SpatialScene::kSources> srcCtl {};
    std::array<std::vector<float>, 4> layL, layR; std::vector<float> dryL, dryR;
    float* const* spatialOut = nullptr; int spatialN = 0;
    float mapU = 0.5f, mapV = 0.5f, orbitPhase = 0, zNow[kZ] {};
    Autonomy autonomy;   // (1.3 slow dreamer + ecology; last: it lets go of its ring to the brain first)
};
} // namespace ns
