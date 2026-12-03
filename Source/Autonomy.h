// Neurosonde — (1.3 slow dreamer + ecology) the audio side, for one instance.
//
// The slow dreamer (ml/SlowDreamer.h) runs on a clock: the host's beats while the host plays (its tempo, its bar), its
// own tempo otherwise ("free tempo"), with or without input. Each beat the latent the instrument played is summarised;
// the last 24 summaries go through the slow network, and the summary it predicts for the next beat (sampled at the
// temperature) becomes a slowly moving target: the fast dreamer is pulled toward it each dream step by "slow dreamer"
// (the lead), and the predicted spread scales the fast dreamer's temperature. The input's own frames of each beat go to
// the brain to train it.
//
// The ecology ("autonomous") lets the instance play without input, from four sources:
//   live      the input's latent, when there is input (its share is handed to the others in silence),
//   imagined  the dreamers: the GRU (or reservoir) from the current latent, led by the slow dreamer,
//   learned   remembered moments: modern-Hopfield recall over the corpus' units (what was heard), or the map's most
//             visited nodes when nothing is remembered, reached by walking the constellation (a SOM path) — or along
//             the user's route, when one is drawn,
// mixed by the balance. Long-term: a new destination every phrase or two (chosen by recall, steered by the slow
// dreamer's prediction, away from where it has been lately, toward regions the network decodes as audible), slow
// moods (Ornstein-Uhlenbeck over minutes) on the temperature, the balance and the walking pace, the route reversed now
// and then. Safeguards: a stall detector (40 s without leaving a region: a far destination and a hotter dream), a
// silence guard (2 s decoded under -50 dB: an audible destination), a loudness floor while there is no input, strikes on
// the beats for the engines that wait for an onset, and the corpus kept (not overwritten by silence) while there is no
// input, so the remembered moments stay playable for hours.
#pragma once
#include "ml/Brain.h"
#include "dsp/Synths.h"

namespace ns
{
using namespace ns::ml;
using namespace ns::dsp;

/** the host's transport, once per block (the plug-in wrapper sets it; tests simulate it) */
struct HostClock { bool valid = false, playing = false; double ppq = 0, bpm = 0; int beatsPerBar = 4; };

/** what the UI shows of the slow dreamer and the ecology */
struct AutoTel
{
    bool slowReady = false, synced = false; float bpm = 90, beatFrac = 0, leadEff = 0, skill = 0; uint64_t slowSteps = 0;
    int64_t beat = 0; int bpb = 4, posBeat = 0, posBar = 0, posPhrase = 0;
    int predNode = -1, lastNode = -1; float predSpread = 0, predLoud = 0, tempScale = 1;
    uint64_t beatsClosed = 0, itemsSent = 0; int run = 0;   // run: summaries in the slow dreamer's window (up to 24)
    bool eco = false; float wLive = 0, wImag = 0, wLearn = 0; int dest = -1, destUnit = -1, source = 0; float walkU = 0.5f, walkV = 0.5f, walkT = 0;
    uint32_t destinations = 0, stalls = 0, silences = 0; float moodT = 0, moodB = 0, moodS = 0, decodedDb = -100;
};

class Autonomy
{
public:
    AutoTel tel;
    Autonomy() = default;
    Autonomy (const Autonomy&) = delete; Autonomy& operator= (const Autonomy&) = delete;
    ~Autonomy() { if (brain && ring) brain->slow.removeFeeder (ring); }

    void prepare (float sampleRate, int hopSize, const std::shared_ptr<Brain>& b)
    {
        sr = sampleRate; hopSec = (float) hopSize / sampleRate;
        if (! ring) { brain = b; ring = brain->slow.addFeeder(); }
        stash.assign ((size_t) kStash * kFeat, 0.0f);
        unitW.assign (4096, 0.0f);
        histN = 0; haveBeat = false; haveTarget = false; freeBeats = 0; wasHost = false; resetAccum();
        std::fill (slowCur, slowCur + kSlowS, 0.0f); std::fill (target, target + kSlowS, 0.0f);
        ecoOn = false; std::fill (std::begin (visit), std::end (visit), 0.0f); std::fill (std::begin (nodeLoud), std::end (nodeLoud), -100.0f);
        tel = {};
    }
    void setClock (const HostClock& c) { clock = c; }
    void setSegmentEnd (int sampleInBlock) { segEnd = sampleInBlock; }

    /** the fast dreamer's temperature, scaled by the slow dreamer's predicted spread (and the ecology's mood) */
    float tempScale() const { return tScale; }
    /** each fast dream step: pulled toward the slow dreamer's (gliding) target by the lead */
    void steer (float* zNext) const
    {
        if (! haveTarget || leadEff < 0.001f) return;
        const float k = 0.6f * std::pow (leadEff, 1.5f);
        for (int j = 0; j < kZ; ++j) zNext[j] += k * (slowCur[j] - zNext[j]);
    }
    /** the corpus is not written while the ecology plays without input (the remembered moments would be overwritten
        by silence after three minutes) */
    bool holdCorpus (bool eco, float presence) const { return eco && presence < 0.05f; }

    struct EcoIn
    {
        float wLearn = 0.35f, wImag = 0.45f, wLive = 0.2f, presence = 0, routeSpeed = 4, focus = 6;
        const std::vector<int>* route = nullptr; const Corpus* corpus = nullptr;
    };
    /** the ecology's mix of live / imagined / learned into z; returns the live share (it stands for lucidity) */
    float ecoMix (float* z, const float* zIn, const float* zD, const EcoIn& in, const Snapshot& S, std::mt19937& rng)
    {
        if (! ecoOn) startEco (z, in, S, rng);
        float wl = std::max (0.0f, in.wLearn), wi = std::max (0.0f, in.wImag), wv = std::max (0.0f, in.wLive);
        const float tilt = 0.35f * std::tanh (moodB);
        wi *= 1 + tilt; wl *= 1 - tilt;
        float sum = wl + wi + wv; if (sum < 1e-4f) { wi = 1; sum = 1; }
        wl /= sum; wi /= sum; wv /= sum;
        const float live = wv * std::clamp (in.presence, 0.0f, 1.0f);
        const float rest = 1 - live, li = wl + wi;
        float learned = li > 1e-6f ? rest * wl / li : 0.0f;
        if (rescueFor > 0) learned = std::max (learned, 0.85f * rest);   // a rescue (stall, silence): the walk takes the lead for a while
        const float imag = rest - learned;
        walk (in, S);
        for (int j = 0; j < kZ; ++j)
        {
            const float v = live * zIn[j] + imag * zD[j] + learned * zL[j];
            z[j] = std::isfinite (v) ? v : zD[j];
        }
        tel.eco = true; tel.wLive = live; tel.wImag = imag; tel.wLearn = learned;
        return live;
    }
    /** during a rescue the dream itself is carried along (a still dream would fall back to where it stalled) */
    void ecoCarryDream (float* zDCur, float* zDNext, const float* z) const
    {
        if (rescueFor <= 0) return;
        const float a = std::min (1.0f, hopSec / 1.5f);
        for (int j = 0; j < kZ; ++j) { zDCur[j] += a * (z[j] - zDCur[j]); zDNext[j] += a * (z[j] - zDNext[j]); }
    }
    /** a strike on the beat for the engines that wait for an onset (only while there is no input) */
    bool ecoOnset (float presence) { const bool o = pendingOnset && presence < 0.5f; pendingOnset = false; return o; }
    /** a floor under the decoded loudness while there is no input (never silence) */
    float ecoLoud (float loud, float presence)
    {
        decodedDb = loud;
        return presence < 0.5f ? std::max (loud, kFloorDb) : loud;
    }

    struct HopIn
    {
        const float* z = nullptr; float loudStd = 0;               // the latent played this hop, its decoded loudness (standardised)
        const float* rawX = nullptr; bool learn = false;            // the input's raw features, and whether they may be learned
        const float* cond = nullptr; float presence = 0;
        float lead = 0.3f, freeBpm = 90, temperature = 0.5f; bool eco = false;
        const EcoIn* ecoIn = nullptr;
    };
    /** after the latent of this hop is known: the clock, the beat's summary, the slow dreamer's step, the ecology's care */
    void endHop (const HopIn& in, const Snapshot& S, std::mt19937& rng)
    {
        // ---- the clock: the host's beats while it plays, the slow dreamer's own tempo otherwise
        const bool host = clock.valid && clock.playing && clock.bpm > 1;
        int64_t B; double frac, bpm; int bpb;
        if (host)
        {
            bpm = clock.bpm; bpb = std::clamp (clock.beatsPerBar, 1, 16);
            const double ppq = clock.ppq + (double) segEnd / sr * bpm / 60.0;
            B = (int64_t) std::floor (ppq + 1e-9); frac = ppq - (double) B;
        }
        else
        {
            bpm = std::clamp ((double) in.freeBpm, 10.0, 300.0); bpb = 4;
            if (wasHost && haveBeat) freeBeats = (double) curBeat + 1.0;   // carry on counting from the host's last beat
            freeBeats += hopSec * bpm / 60.0;
            B = (int64_t) std::floor (freeBeats); frac = freeBeats - (double) B;
        }
        if (host != wasHost) histN = 0;   // a change of clock: the run of summaries starts again
        wasHost = host;
        beatSec = (float) (60.0 / bpm); curBpb = bpb;
        leadEff = std::clamp (in.lead, 0.0f, 1.0f) * std::clamp (((float) S.slow.steps - 40.0f) / 200.0f, 0.0f, 1.0f) * (S.slow.ready() ? 1.0f : 0.0f);
        if (! haveBeat) { curBeat = B; haveBeat = true; resetAccum(); }
        else if (B != curBeat)
        {
            closeBeat (in, S, rng);
            if (B != curBeat + 1) histN = 0;   // the host jumped (a loop, a relocation): no continuity
            curBeat = B; resetAccum();
            const auto pos = slowPos (B, bpb);
            if (in.eco) { pendingOnset = pos.beat == 0 || std::uniform_real_distribution<float> (0, 1) (rng) < 0.6f; if (pos.beat == 0 && pos.bar == 0) phraseBoundary = true; }
        }
        // ---- this hop into the beat's sums
        bool zok = true; for (int j = 0; j < kZ; ++j) zok = zok && std::isfinite (in.z[j]);
        if (zok)
        {
            for (int j = 0; j < kZ; ++j) { sumZ[j] += in.z[j]; sumZ2[j] += (double) in.z[j] * in.z[j]; }
            sumLoud += std::isfinite (in.loudStd) ? std::clamp (in.loudStd, -6.0f, 6.0f) : 0.0f; ++nHop;
        }
        ++nAll;
        if (in.learn && in.rawX && nStash < kStash) { std::copy (in.rawX, in.rawX + kFeat, stash.data() + (size_t) nStash * kFeat); ++nStash; }
        if (in.cond) std::copy (in.cond, in.cond + kCond, lastCond);
        // ---- the target glides toward the newest prediction over about two thirds of a beat
        if (haveTarget)
        {
            const float a = std::clamp (1.5f * hopSec / std::max (0.05f, beatSec), 0.0f, 1.0f);
            for (int j = 0; j < kSlowS; ++j) slowCur[j] += a * (target[j] - slowCur[j]);
            bool ok = true; for (int j = 0; j < kSlowS; ++j) ok = ok && std::isfinite (slowCur[j]);
            if (! ok) { haveTarget = false; std::fill (slowCur, slowCur + kSlowS, 0.0f); }
        }
        float ts = 1;
        if (haveTarget && leadEff > 0.001f) ts = std::pow (std::clamp (std::exp (target[kSlSpread] - avgSpread), 0.5f, 2.0f), leadEff);
        // ---- the ecology's long-term care
        if (in.eco && ecoOn && in.ecoIn) ecoCare (in, S, rng);
        else if (! in.eco && ecoOn) { ecoOn = false; tel.eco = false; }
        if (in.eco) ts *= std::clamp (std::exp (0.25f * moodT) * (stallHeat > 0 ? 1.5f : 1.0f), 0.5f, 1.8f);
        tScale = std::isfinite (ts) ? ts : 1.0f;
        // ---- telemetry
        const auto pos = slowPos (curBeat, bpb);
        tel.synced = host; tel.bpm = (float) bpm; tel.beatFrac = (float) frac; tel.beat = curBeat; tel.bpb = bpb;
        tel.posBeat = pos.beat; tel.posBar = pos.bar; tel.posPhrase = pos.phrase;
        tel.slowReady = S.slow.ready(); tel.slowSteps = S.slow.steps; tel.skill = S.slow.skill; tel.leadEff = leadEff; tel.tempScale = tScale;
        tel.decodedDb = decodedDb; tel.run = histN;
    }

private:
    static constexpr int kStash = 400;          // input frames kept per beat (4 s at 100 frames a second)
    static constexpr float kFloorDb = -40.0f;
    std::shared_ptr<Brain> brain; std::shared_ptr<SlowTrainer::Ring> ring;
    HostClock clock; int segEnd = 0; float sr = 48000, hopSec = 0.01f, beatSec = 0.667f; int curBpb = 4;
    double freeBeats = 0; bool wasHost = false, haveBeat = false; int64_t curBeat = 0;
    // the beat being summarised
    double sumZ[kZ] {}, sumZ2[kZ] {}, sumLoud = 0; int nHop = 0, nAll = 0, nStash = 0; std::vector<float> stash; float lastCond[kCond] {};
    // the summaries played (the slow network's input) and its prediction
    std::array<std::array<float, kSlowS>, kSlowT> hist {}; std::array<int64_t, kSlowT> histBeat {}; int histN = 0;
    float target[kSlowS] {}, slowCur[kSlowS] {}; bool haveTarget = false; float leadEff = 0, tScale = 1, avgSpread = -1.0f; bool avgInit = false;
    // the ecology
    bool ecoOn = false, pendingOnset = false, phraseBoundary = false;
    float zL[kZ] {}, zRecall[kZ] {}, fromU = 0.5f, fromV = 0.5f, destU = 0.5f, destV = 0.5f, walkU = 0.5f, walkV = 0.5f, walkT = 1, walkDur = 10;
    int destNode = -1, destUnit = -1, source = 0, phrasesAtDest = 0, outBmu = -1, anchor = -1, nodeScan = 0, routeDir = 1;
    float routePosE = 0, sinceMove = 0, silentFor = 0, stallHeat = 0, decodedDb = -100;
    float moodT = 0, moodB = 0, moodS = 0, rescueFor = 0;
    float walkDurFor() const { return std::clamp (beatSec * 16 * std::exp (0.4f * moodS), 2.0f, 90.0f) * 1.5f; }
    float visit[kSom * kSom] {}, nodeLoud[kSom * kSom] {};
    std::vector<float> unitW;

    void resetAccum() { std::fill (sumZ, sumZ + kZ, 0.0); std::fill (sumZ2, sumZ2 + kZ, 0.0); sumLoud = 0; nHop = nAll = nStash = 0; }

    /** the beat just ended: its summary into the run, its input frames to the trainer, the slow dreamer's next step */
    void closeBeat (const HopIn& in, const Snapshot& S, std::mt19937& rng)
    {
        ++tel.beatsClosed;
        if (nHop >= 2 && S.som.w.size() == (size_t) kSom * kSom * kZ)
        {
            std::array<float, kSlowS> s {}; slowSummary (sumZ, sumZ2, sumLoud, nHop, S.som, s.data());
            if (histN == kSlowT) { std::rotate (hist.begin(), hist.begin() + 1, hist.end()); std::rotate (histBeat.begin(), histBeat.begin() + 1, histBeat.end()); --histN; }
            hist[(size_t) histN] = s; histBeat[(size_t) histN] = curBeat; ++histN;
            avgSpread = avgInit ? 0.9f * avgSpread + 0.1f * s[kSlSpread] : s[kSlSpread]; avgInit = true;
            tel.lastNode = S.som.bmu (s.data());
        }
        // the input's frames of this beat, for training (a beat with too little heard is a break in the run)
        if (ring)
        {
            SlowItem it; it.beat = curBeat; it.bpb = curBpb; std::copy (lastCond, lastCond + kCond, it.cond);
            it.learn = nStash >= kSlowK && nStash >= (int) (0.6f * (float) std::max (1, nAll));
            if (it.learn) for (int k = 0; k < kSlowK; ++k) { const int idx = std::min (nStash - 1, (int) ((k + 0.5f) * (float) nStash / kSlowK)); std::copy (stash.data() + (size_t) idx * kFeat, stash.data() + (size_t) (idx + 1) * kFeat, it.x[k]); }
            if (ring->push (it)) ++tel.itemsSent;
        }
        // the slow dreamer: the run so far from rest, as in training; the last step predicts the next beat
        if (S.slow.ready() && histN > 0)
        {
            float h[kSlowH] {}, mean[kSlowS], lv[kSlowS], ph[kSlowPh];
            for (int t = 0; t < histN; ++t)
            {
                slowPhase (histBeat[(size_t) t] + 1, curBpb, ph);
                S.slow.net.step (hist[(size_t) t].data(), ph, h, mean, lv);
            }
            std::normal_distribution<float> nd;
            const float tau = 0.5f * std::clamp (in.temperature, 0.0f, 1.5f);
            bool ok = true;
            for (int j = 0; j < kSlowS; ++j) { const float v = mean[j] + tau * std::exp (0.5f * lv[j]) * nd (rng); ok = ok && std::isfinite (v); target[j] = v; }
            if (ok)
            {
                if (! haveTarget) std::copy (target, target + kSlowS, slowCur);
                haveTarget = true;
                tel.predNode = S.som.bmu (target); tel.predSpread = target[kSlSpread]; tel.predLoud = target[kSlLoud];
            }
            else haveTarget = false;
        }
        else if (! S.slow.ready()) { haveTarget = false; tel.predNode = -1; }
    }

    // ---- the ecology ----------------------------------------------------------------------------------------------------
    static int gridDist (int a, int b) { return std::max (std::abs (a % kSom - b % kSom), std::abs (a / kSom - b / kSom)); }
    static float nodeU (int n) { return (float) (n % kSom) / (kSom - 1); }
    static float nodeV (int n) { return (float) (n / kSom) / (kSom - 1); }

    void startEco (const float* z, const EcoIn& in, const Snapshot& S, std::mt19937& rng)
    {
        ecoOn = true; std::copy (z, z + kZ, zL); std::copy (z, z + kZ, zRecall);
        if (S.som.w.size() == (size_t) kSom * kSom * kZ) { slowMapPos (S.som, z, walkU, walkV); outBmu = S.som.bmu (z); }
        fromU = destU = walkU; fromV = destV = walkV; walkT = 1; anchor = outBmu; sinceMove = 0; silentFor = 0; stallHeat = 0; rescueFor = 0; phrasesAtDest = 0;
        routePosE = 0; routeDir = 1;
        choose (in, S, rng, false, false);
    }

    /** a new destination: remembered moments by recall (the slow dreamer's prediction as the query), the map's learned
        regions when nothing is remembered; away from where the sound has been lately, toward what decodes audibly */
    void choose (const EcoIn& in, const Snapshot& S, std::mt19937& rng, bool far, bool loud)
    {
        if (S.som.w.size() != (size_t) kSom * kSom * kZ) return;
        std::uniform_real_distribution<float> u01 (0, 1);
        const bool route = in.route && in.route->size() >= 2;
        ++tel.destinations;
        fromU = walkU; fromV = walkV; walkT = 0;
        walkDur = std::clamp (beatSec * 16 * std::exp (0.4f * moodS), 2.0f, 90.0f);   // about a phrase
        if (route) { source = 2; destUnit = -1; return; }   // (the route is walked in walk())
        float vmax = 1e-3f; for (float v : visit) vmax = std::max (vmax, v);
        const float* q = haveTarget ? slowCur : zL;
        auto score = [&] (int node, float unitLoud)
        {
            float sc = -1.5f * visit[(size_t) node] / vmax + 0.3f * u01 (rng);
            const float ld = unitLoud > -99 ? unitLoud : nodeLoud[(size_t) node];
            if (ld > -99 && ld < -50) sc -= loud ? 6.0f : 3.0f;
            if (far && outBmu >= 0 && gridDist (node, outBmu) < 6) sc -= 10.0f;
            if (outBmu >= 0 && node == outBmu) sc -= 1.0f;
            return sc;
        };
        const Corpus* cp = in.corpus;
        int nValid = 0;
        if (cp) for (const auto& un : cp->units) nValid += cp->valid (un) ? 1 : 0;
        if (cp && nValid >= 8 && cp->units.size() <= unitW.size())
        {
            // modern-Hopfield recall (softmax attention over the remembered moments' latents), sampled; plus a few drawn
            // at random for exploration; the best by novelty and audibility
            const float beta = std::clamp (in.focus, 0.5f, 40.0f) * 0.25f;
            const auto& U = cp->units; const size_t n = U.size();
            float mx = -1e30f;
            for (size_t i = 0; i < n; ++i)
            {
                if (! cp->valid (U[i])) { unitW[i] = -1e30f; continue; }
                float d = 0; for (int j = 0; j < kZ; ++j) { const float e = q[j] - U[i].z[(size_t) j]; d += e * e; }
                unitW[i] = -0.5f * beta * d; mx = std::max (mx, unitW[i]);
            }
            double tot = 0; for (size_t i = 0; i < n; ++i) { unitW[i] = unitW[i] > -1e29f ? std::exp (unitW[i] - mx) : 0.0f; tot += unitW[i]; }
            int best = -1; float bestSc = -1e30f;
            for (int c = 0; c < 12; ++c)
            {
                int pick = -1;
                if (c < 8 && tot > 0)
                {
                    double r = u01 (rng) * tot;
                    for (size_t i = 0; i < n; ++i) { r -= unitW[i]; if (r <= 0 && unitW[i] > 0) { pick = (int) i; break; } }
                }
                if (pick < 0) for (int t = 0; t < 8 && pick < 0; ++t) { const int i = (int) (rng() % n); if (cp->valid (U[(size_t) i])) pick = i; }
                if (pick < 0) continue;
                const int node = S.som.bmu (U[(size_t) pick].z.data());
                const float sc = score (node, U[(size_t) pick].loud);
                if (sc > bestSc) { bestSc = sc; best = pick; }
            }
            if (best >= 0)
            {
                destUnit = best; source = 0;
                std::copy (U[(size_t) best].z.begin(), U[(size_t) best].z.end(), zRecall);
                destNode = S.som.bmu (zRecall);
                destU = nodeU (destNode); destV = nodeV (destNode);
                return;
            }
        }
        // nothing remembered (yet): the map's learned regions, by how often the sound has been there
        int best = -1; float bestSc = -1e30f;
        double tot = 0; for (float h : S.som.hits) tot += std::sqrt (std::max (0.0f, h) + 0.01f);
        for (int c = 0; c < 16; ++c)
        {
            int node = (int) (rng() % (kSom * kSom));
            if (c < 10 && tot > 0)
            {
                double r = u01 (rng) * tot;
                for (int k = 0; k < kSom * kSom; ++k) { r -= std::sqrt (std::max (0.0f, S.som.hits[(size_t) k]) + 0.01f); if (r <= 0) { node = k; break; } }
            }
            const float sc = score (node, -100);
            if (sc > bestSc) { bestSc = sc; best = node; }
        }
        destUnit = -1; source = 1; destNode = std::max (0, best);
        std::copy (S.som.w.begin() + (long) destNode * kZ, S.som.w.begin() + (long) (destNode + 1) * kZ, zRecall);
        destU = nodeU (destNode); destV = nodeV (destNode);
    }

    /** the learned source this hop: walking the map (a SOM path) to the destination, arriving at the remembered moment;
        or walking the user's route */
    void walk (const EcoIn& in, const Snapshot& S)
    {
        if (S.som.w.size() != (size_t) kSom * kSom * kZ) return;
        const bool route = in.route && in.route->size() >= 2;
        if (route)
        {
            const auto& R = *in.route; const int segN = (int) R.size();
            routePosE += (float) routeDir * std::max (0.1f, in.routeSpeed) / 60.0f * hopSec * std::exp (0.4f * moodS);
            float p = std::fmod (routePosE, (float) segN); if (p < 0) p += (float) segN;
            const int a = (int) p; const float f = p - (float) a;
            const int na = std::clamp (R[(size_t) a % (size_t) segN], 0, kSom * kSom - 1), nb = std::clamp (R[(size_t) ((a + 1) % segN)], 0, kSom * kSom - 1);
            for (int j = 0; j < kZ; ++j) zL[j] = S.som.w[(size_t) na * kZ + j] * (1 - f) + S.som.w[(size_t) nb * kZ + j] * f;
            walkU = nodeU (na) * (1 - f) + nodeU (nb) * f; walkV = nodeV (na) * (1 - f) + nodeV (nb) * f;
            destNode = nb; source = 2; walkT = f;
        }
        else
        {
            walkT = std::min (1.0f, walkT + hopSec / std::max (0.5f, walkDur));
            const float e = walkT * walkT * (3 - 2 * walkT);   // smoothstep
            walkU = fromU + (destU - fromU) * e; walkV = fromV + (destV - fromV) * e;
            float zp[kZ]; S.som.at (walkU, walkV, zp);
            const float arrive = e * e;                         // the remembered moment itself takes over toward the end
            for (int j = 0; j < kZ; ++j) zL[j] = (1 - arrive) * zp[j] + arrive * zRecall[j];
        }
        for (int j = 0; j < kZ; ++j) if (! std::isfinite (zL[j])) { std::fill (zL, zL + kZ, 0.0f); break; }
        tel.walkU = walkU; tel.walkV = walkV; tel.walkT = walkT; tel.dest = destNode; tel.destUnit = destUnit; tel.source = source;
    }

    /** per hop while autonomous: moods, the map's audibility, visits, the stall and silence guards, the next destination */
    void ecoCare (const HopIn& in, const Snapshot& S, std::mt19937& rng)
    {
        if (S.som.w.size() != (size_t) kSom * kSom * kZ) return;
        std::normal_distribution<float> nd;
        auto ou = [&] (float& m, float tauSec) { const float a = hopSec / tauSec; m += -a * m + std::sqrt (2 * a) * nd (rng); if (! std::isfinite (m)) m = 0; m = std::clamp (m, -3.0f, 3.0f); };
        ou (moodT, 300); ou (moodB, 420); ou (moodS, 240);
        tel.moodT = moodT; tel.moodB = moodB; tel.moodS = moodS;
        // how loud each node decodes (two nodes a hop: the whole map every 1.3 s)
        if (in.cond && S.feat.mean.size() == (size_t) kFeat)
            for (int k = 0; k < 2; ++k)
            {
                const int n = nodeScan++ % (kSom * kSom);
                float out[kOut], feat[kFeat]; S.vae.decode (S.som.w.data() + (size_t) n * kZ, in.cond, out); S.feat.undo (out, feat);
                nodeLoud[(size_t) n] = std::isfinite (feat[kLoud]) ? feat[kLoud] : -100.0f;
            }
        // where the sound is, and where it has been lately (visits decay over about two minutes)
        outBmu = S.som.bmu (in.z);
        const float dec = std::exp (-hopSec / 120.0f);
        for (auto& v : visit) v *= dec;
        if (outBmu >= 0) visit[(size_t) outBmu] += hopSec;
        const bool quiet = in.presence < 0.5f;
        // the stall guard: 40 s without leaving a region (two nodes either way)
        if (anchor < 0 || gridDist (outBmu, anchor) >= 2) { anchor = outBmu; sinceMove = 0; }
        else if (quiet) sinceMove += hopSec;
        stallHeat = std::max (0.0f, stallHeat - hopSec); rescueFor = std::max (0.0f, rescueFor - hopSec);
        if (sinceMove > 40.0f) { ++tel.stalls; sinceMove = 0; stallHeat = 2 * beatSec * 16; rescueFor = walkDurFor(); choose (*in.ecoIn, S, rng, true, false); phrasesAtDest = 0; return; }
        // the silence guard: 2 s decoded under -50 dB
        if (quiet && decodedDb < -50.0f) silentFor += hopSec; else silentFor = 0;
        if (silentFor > 2.0f) { ++tel.silences; silentFor = 0; rescueFor = walkDurFor(); choose (*in.ecoIn, S, rng, false, true); phrasesAtDest = 0; return; }
        // the next destination: at a phrase, once arrived (and every other phrase or so, staying a while)
        if (phraseBoundary)
        {
            phraseBoundary = false;
            const bool route = in.ecoIn->route && in.ecoIn->route->size() >= 2;
            if (route) { if (std::uniform_real_distribution<float> (0, 1) (rng) < 0.2f) routeDir = -routeDir; ++tel.destinations; }   // slow route changes
            else if (walkT >= 1.0f && (++phrasesAtDest >= 2 || std::uniform_real_distribution<float> (0, 1) (rng) < 0.5f)) { choose (*in.ecoIn, S, rng, false, false); phrasesAtDest = 0; }
        }
    }
};
} // namespace ns
