// Neurosonde — the grains and pulsar engines, refined after Curtis Roads, "Microsound" (MIT Press 2001).
//   GrainsEngine2  replaces GrainEngine in the grains slot   (granular recall: fill factor, grain duration, envelopes,
//                  selection order and per-grain filters from ch. 3 and 5)
//   PulsarEngine2  replaces PulsarEngine in the pulsar slot  (advanced pulsar synthesis from ch. 4)
// Both keep what the old engines follow and what `character` does, and the parameters the instance sets
// (grains: corpus, sizeMs, spray, beta, pitchFollow, and density, which the instance scales after setControl).
//
// This header is a fragment: Synths.h includes it INSIDE its `namespace ns::dsp { ... }`, after the existing engines
// and helpers (Control, Engine, Corpus, Unit, SVF, Rand, SineTable, envAt, envelopePeaks, dbToGain, ml::hopfield...)
// and before `enum class Mode`. It opens no namespace and includes nothing: Synths.h's include chain (ml/NN.h) has
// brought every standard header it uses. Used on its own (a test), wrap it:
//     #include "dsp/Synths.h"
//     namespace ns::dsp {
//     #include "dsp/engines/Granular2.h"
//     }
#pragma once

/** (guard: this fragment must sit inside namespace ns::dsp) */
struct Granular2ScopeProbe {};
static_assert (std::is_same_v<Granular2ScopeProbe, ::ns::dsp::Granular2ScopeProbe>,
               "Granular2.h is a fragment: include it inside namespace ns::dsp (Synths.h, before enum class Mode)");

/** grain and pulsaret envelopes over a normalised 0..1, tabulated once (Microsound fig. 3.2 and 4.12) */
struct MicroEnvelopes
{
    static constexpr int N = 1024;
    enum Shape { Gaussian, Tukey, Hann, Sinc, Decay, Expodec, Edge, Count };
    // Gaussian   Gabor's bell, sigma 0.16 of the length, lifted so it starts and ends at 0 (the smoothest, p. 99)
    // Tukey      the quasi-Gaussian / cosine taper, half of it flat: louder, a wider spectrum (p. 88, 99)
    // Hann       the old engines' window
    // Sinc       a band-limited pulse, three lobes a side, Hann-tapered: the "frying" grain (p. 100)
    // Decay      exp (-4.6 v), -40 dB at the end, tapered to 0 over the last 4 %: the tail of an expodec
    // Expodec    10 % raised-cosine attack, then Decay (a pulsaret envelope: the attack stays well under 10 ms)
    // Edge       a rectangle with 15 % cosine edges: the rectangular pulsaret, its edge factor kept above a few
    //            samples even for the shortest pulsarets (p. 141, 146)
    std::array<std::array<float, N + 2>, Count> t {};
    std::array<float, Count> ms {};   // mean square over 0..1
    MicroEnvelopes()
    {
        const double pi = 3.14159265358979323846;
        auto hann = [&] (double u) { return 0.5 - 0.5 * std::cos (2 * pi * u); };
        auto decay = [&] (double v) { double e = std::exp (-4.6 * v); if (v > 0.96) e *= 0.5 + 0.5 * std::cos (pi * (v - 0.96) / 0.04); return e; };
        const double g0 = std::exp (-0.5 * (0.5 / 0.16) * (0.5 / 0.16));
        for (int i = 0; i <= N; ++i)
        {
            const double u = (double) i / N;
            const double x = (u - 0.5) * 6;
            double v[Count];
            v[Gaussian] = (std::exp (-0.5 * ((u - 0.5) / 0.16) * ((u - 0.5) / 0.16)) - g0) / (1 - g0);
            v[Tukey] = u < 0.25 ? 0.5 - 0.5 * std::cos (pi * u / 0.25) : u > 0.75 ? 0.5 - 0.5 * std::cos (pi * (1 - u) / 0.25) : 1.0;
            v[Hann] = hann (u);
            v[Sinc] = (std::abs (x) < 1e-9 ? 1.0 : std::sin (pi * x) / (pi * x)) * hann (u);
            v[Decay] = decay (u);
            v[Expodec] = u < 0.1 ? 0.5 - 0.5 * std::cos (pi * u / 0.1) : decay ((u - 0.1) / 0.9);
            v[Edge] = u < 0.15 ? 0.5 - 0.5 * std::cos (pi * u / 0.15) : u > 0.85 ? 0.5 - 0.5 * std::cos (pi * (1 - u) / 0.15) : 1.0;
            for (int s = 0; s < Count; ++s) t[(size_t) s][(size_t) i] = (float) v[s];
        }
        for (int s = 0; s < Count; ++s)
        {
            t[(size_t) s][N + 1] = t[(size_t) s][N];
            double a = 0; for (int i = 0; i < N; ++i) a += (double) t[(size_t) s][(size_t) i] * t[(size_t) s][(size_t) i];
            ms[(size_t) s] = (float) (a / N);
        }
    }
    float operator() (int s, float u) const
    {
        const float x = (u <= 0 ? 0.0f : u >= 1 ? 1.0f : u) * N; const int i = (int) x; const float f = x - (float) i;
        const auto& a = t[(size_t) s]; return a[(size_t) i] + (a[(size_t) i + 1] - a[(size_t) i]) * f;
    }
    static const MicroEnvelopes& get() { static const MicroEnvelopes e; return e; }
};

// ---------------------------------------------------------------------------------------------------------------
/** grains recalled from memory (GrainEngine refined after Microsound ch. 3 and 5). Each grain still picks a
    remembered unit by modern-Hopfield attention over the latents (the softmax is built once per hop, so a grain costs
    a binary search, and nothing is allocated). What is new:
    - fill factor (p. 105-106): the density is FF / D, FF chosen from the decoded features: sustained sound gets a
      solid cloud (FF >= 2, the book's 2/D rule; gaps under 50 ms are heard as amplitude flutter, not silence),
      percussive sound (mean flux over ~200 ms, or unvoiced onsets more than one a second) a pointillist one (FF <= 0.5
      below character 0.5: every grain an event); louder and `character` pack it, as before (character 0 / 0.3 / 1 on
      sustained sound at -18 dB: FF ~3 / ~4 / ~12, the old engine's 3.4 / 4 / 10.5 grains sounding at once).
      Grain start times are asynchronous (jittered 0.25..1.75 x the mean gap), as the 2/D rule assumes; the old engine
      emitted on a fixed clock (an audible flutter at the density rate). The level is the old one's at FF ~4 for any
      fill down to 0.5; sparser clouds are quieter by their gaps.
    - grain duration (p. 189, 101): the grain size parameter, longer for voiced steady sound (x1.3), shorter at onsets
      (x0.5) and in percussion (x0.7), but never crossing the 40 ms identity threshold it started on (>= 40 ms keeps
      the source recognisable, < 40 ms stays a particle); and never shorter than two periods of what it plays (a grain
      under a period is lopsided: DC), with a 5 Hz DC blocker behind.
    - envelope per grain (p. 88-100): expodec (attack <= 5 ms, exponential decay) at onsets and in percussive sound,
      where its attack articulates the rhythm (a grain also starts at the onset itself); Gaussian (smooth, narrow
      spectrum) for voiced sustained sound; Tukey (louder, wider) for unvoiced sustained sound; sinc ("frying", over
      character 0.6 on noisy sound) and rexpodec (sounds reversed: over character 0.5, while the loudness falls).
      Each shape is energy-matched to the old Hann (the sinc only partly) so the level holds when the choice changes.
    - selection order (p. 199): "statistical evolution" — a probability window (Gaussian, its width from character:
      near-sequential at 0, near-random at 1) drifts left to right through the recalled moment at half speed, and
      starts again at the beginning when the recall settles on another memory (hysteresis: twice as likely).
    - GranQ (p. 203-204): from character 0.5 up, grains pass through their own constant-Q band-pass (Q 1..10, inside
      the book's 0.1..20; every grain at 1) on one of the four strongest peaks of the decoded envelope, snapped to a
      partial of what the grain plays; energy-preserving, so a band where the memory has nothing leaves the grain
      mostly dry instead of silent.
    Not done: Lent / Gibson formant-preserving pitch shift (p. 200-202) — it would change what pitch follow does to
    the timbre (the formants would stop moving with the pitch); per-grain reverb sends (p. 224) — the instance has its
    own space and convolution stages. */
struct GrainsEngine2 : Engine
{
    // set by the instance (same names and meaning as GrainEngine's)
    Corpus* corpus = nullptr;
    float density = 12, sizeMs = 120, spray = 0.3f, beta = 6, pitchFollow = 0.5f;

    static constexpr int kMaxGrains = 64, kMaxKeys = 4096, kPeaks = 4;
    enum EnvKind { EGauss, ETukey, EExpodec, ERexpodec, ESinc };
    struct G
    {
        double pos = 0, rate = 1; int len = 0, age = 0; float inv = 0, gain = 0, gl = 0, gr = 0, af = 0.1f, invAf = 10, invDec = 1;
        int env = 0; bool on = false; SVF bp; float k = 1, wet = 0, dry = 1, ed = 0, ew = 0;
    };
    std::array<G, kMaxGrains> g {};
    std::vector<float> cdf; std::vector<int> cdfUnit; int nKeys = 0;
    int leader = -1; double scan = 0, scanInc = 0;         // the drifting selection window (0..1 through the unit)
    Rand rnd;
    // per hop
    float f0 = 220, voicing = 0, amp = 0, ff = 3, meanLenS = 0.12f, durMul = 1, sigma = 0.2f;
    float onsetHold = 0, perc = 0, onsetRate = 0, fluxAvg = 0, voicAvg = 0.5f, loudSm = -60, fall = 0, noisy = 0, ch = 0.3f;
    float pExpo = 0, pRexpo = 0, pSinc = 0, pTukey = 0, qAmt = 0;
    float pkHz[kPeaks] {}, pkW[kPeaks] {}; int nPk = 0;
    double nextIn = 0; bool spawnNow = false;
    float dcxL = 0, dcyL = 0, dcxR = 0, dcyR = 0, dcR = 0.9993f, agcA = 0.005f;

    void prepare (float s) override
    {
        Engine::prepare (s);
        (void) MicroEnvelopes::get();
        cdf.assign ((size_t) kMaxKeys, 0.0f); cdfUnit.assign ((size_t) kMaxKeys, 0);   // (the same size again: no allocation)
        nKeys = 0; leader = -1; scan = 0; scanInc = 0;
        for (auto& v : g) v = G {};
        nextIn = 0; spawnNow = false; onsetHold = 0; perc = 0; onsetRate = 0; fluxAvg = 0; voicAvg = 0.5f; loudSm = -60; fall = 0;
        dcxL = dcyL = dcxR = dcyR = 0; dcR = 1.0f - kTwoPi * 5.0f / std::max (1000.0f, sr);
        agcA = 1 - std::exp (-1.0f / (0.004f * std::max (1000.0f, sr)));
    }

    void setControl (const Control& c, float character) override
    {
        ch = std::clamp (std::isfinite (character) ? character : 0.3f, 0.0f, 1.0f);
        f0 = std::clamp (std::isfinite (c.f0) && c.f0 > 0 ? c.f0 : 220.0f, 20.0f, 4000.0f);
        voicing = std::clamp (std::isfinite (c.voicing) ? c.voicing : 0.0f, 0.0f, 1.0f);
        const float loud = std::clamp (std::isfinite (c.loud) ? c.loud : -60.0f, -120.0f, 6.0f);
        const float gate = std::clamp (std::isfinite (c.gate) ? c.gate : 1.0f, 0.0f, 1.0f);
        const float flux = std::isfinite (c.flux) ? std::max (0.0f, c.flux) : 0.0f, flat = std::isfinite (c.flatness) ? c.flatness : 0.1f;
        amp = dbToGain (loud + 11) * gate;

        // what kind of sound: percussive or sustained (the mean flux over ~200 ms; unvoiced onsets more often than
        // one a second, over ~1 s), voiced, noisy, decaying (one setControl per 10 ms hop)
        onsetHold = c.onset ? 1.0f : onsetHold * 0.55f;                 // ~ 20 ms after an onset
        if (c.onset) spawnNow = true;                                   // a grain starts at the onset itself
        onsetRate += 0.01f * ((c.onset ? 100.0f : 0.0f) - onsetRate);   // onsets per second
        fluxAvg += 0.05f * (flux - fluxAvg); voicAvg += 0.05f * (voicing - voicAvg);
        const float pNow = std::max (std::clamp ((fluxAvg - 0.8f) / 2.2f, 0.0f, 1.0f), std::clamp ((onsetRate - 1) / 3, 0.0f, 1.0f) * (1 - voicAvg));
        perc += 0.1f * (pNow - perc);
        const float stat = 1 - perc;
        noisy = std::clamp ((flat - 0.12f) / 0.3f, 0.0f, 1.0f);
        fall = std::clamp ((loudSm - loud - 1.0f) / 4.0f, 0.0f, 1.0f); loudSm += 0.3f * (loud - loudSm);
        const float loud01 = std::clamp ((loud + 50) / 40, 0.0f, 1.0f);

        // grain duration: the user's size, longer for voiced steady sound, shorter at onsets and in percussion,
        // never across the 40 ms identity threshold, at least two periods of the decoded pitch when voiced
        durMul = (1 + 0.3f * voicing * stat) * (1 - 0.5f * onsetHold) * (1 - 0.3f * perc);
        const float size = std::clamp (std::isfinite (sizeMs) ? sizeMs : 120.0f, 1.0f, 2000.0f) * 0.001f;
        float D = size * durMul;
        if (size >= 0.04f) D = std::max (D, 0.04f);
        if (voicing > 0.3f) D = std::max (D, 2.0f / f0);
        meanLenS = std::clamp (D, 0.002f, 2.0f);

        // fill factor: solid for sustained sound, pointillist for percussive; louder and character pack it
        ff = (0.35f + 2.15f * stat) * (0.6f + 0.8f * loud01) * (1 + 3 * ch * ch);
        if (stat > 0.7f) ff = std::max (ff, 2.0f);                      // >= 2/D: a solid cloud
        if (stat < 0.3f && ch < 0.5f) ff = std::min (ff, 0.5f);         // < 0.5/D: each grain heard on its own
        ff = std::clamp (ff, 0.05f, 16.0f);
        density = ff / meanLenS;                                        // (the instance may scale this: Dense)

        // envelopes
        pExpo = std::max (onsetHold, 0.7f * perc);
        pRexpo = std::clamp ((ch - 0.5f) * 2, 0.0f, 1.0f) * fall * 0.4f;
        pSinc = std::clamp ((ch - 0.6f) / 0.4f, 0.0f, 1.0f) * noisy * 0.5f;
        pTukey = 1 - voicing;
        // selection: the window's width (deterministic progression .. statistical evolution .. random)
        sigma = 0.06f + 0.5f * ch;
        // GranQ: constant-Q band-passes on the strongest peaks, from character 0.5 up
        qAmt = std::clamp ((ch - 0.5f) * 2, 0.0f, 1.0f);
        if (qAmt > 0)
        {
            float hz[kPeaks], db[kPeaks];
            nPk = envelopePeaks (c, sr, 150, std::min (8000.0f, sr * 0.4f), hz, db, kPeaks);
            for (int k = 0; k < nPk; ++k) { pkHz[k] = hz[k]; pkW[k] = dbToGain (db[k] - db[0]); }
            if (nPk == 0) { nPk = 1; pkHz[0] = std::clamp (std::isfinite (c.centroid) ? c.centroid : 1000.0f, 100.0f, sr * 0.4f); pkW[0] = 1; }
        }

        // the Hopfield recall, once per hop: softmax over -beta/2 |z - key|^2, as a cumulative table
        nKeys = 0;
        if (corpus)
        {
            const float b = std::clamp (std::isfinite (beta) ? beta : 6.0f, 0.01f, 200.0f);
            const auto& U = corpus->units;
            float mx = -1e30f; int best = -1; float leadE = -1e30f;
            for (int i = 0; i < (int) U.size() && nKeys < kMaxKeys; ++i)
            {
                if (! corpus->valid (U[(size_t) i])) continue;
                float d = 0; for (int j = 0; j < kZ; ++j) { const float e = (std::isfinite (c.z[j]) ? c.z[j] : 0.0f) - U[(size_t) i].z[(size_t) j]; d += e * e; }
                const float e = std::isfinite (d) ? -0.5f * b * d : -1e30f;
                cdf[(size_t) nKeys] = e; cdfUnit[(size_t) nKeys] = i; ++nKeys;
                if (e > mx) { mx = e; best = i; }
                if (i == leader) leadE = e;
            }
            double s = 0;
            for (int k = 0; k < nKeys; ++k) { s += std::exp ((double) (cdf[(size_t) k] - mx)); cdf[(size_t) k] = (float) s; }
            if (nKeys > 0 && ! (s > 0 && std::isfinite (s))) nKeys = 0;
            // the window starts again when the recall settles on another memory (twice as likely as the old one)
            if (best >= 0 && best != leader && (leadE < mx - 0.69f))
            {
                leader = best; scan = 0;
                const Unit& u = U[(size_t) best];
                scanInc = 0.5 / std::max (1.0, (double) u.len);   // half speed: the moment, stretched twice
            }
            if (nKeys == 0) leader = -1;
        }
    }

    float gauss() { return (rnd.uni() + rnd.uni() + rnd.uni() - 1.5f) * 2.0f; }   // ~N(0, 1)

    void spawn()
    {
        if (! corpus || nKeys <= 0 || corpus->ring.empty()) return;
        G* v = nullptr; for (auto& x : g) if (! x.on) { v = &x; break; }
        if (! v) return;
        // a unit from the recall
        const float r = rnd.uni() * cdf[(size_t) nKeys - 1];
        int lo = 0, hi = nKeys - 1; while (lo < hi) { const int m = (lo + hi) / 2; if (cdf[(size_t) m] < r) lo = m + 1; else hi = m; }
        const int ui = cdfUnit[(size_t) lo];
        if (ui < 0 || (size_t) ui >= corpus->units.size() || ! corpus->valid (corpus->units[(size_t) ui])) return;
        const Unit& u = corpus->units[(size_t) ui];
        // pitch (as before: toward the decoded f0 by pitchFollow)
        const float pf = std::clamp (std::isfinite (pitchFollow) ? pitchFollow : 0.5f, 0.0f, 1.0f);
        double rate = (u.f0 > 0 && f0 > 0) ? std::pow ((double) f0 / u.f0, (double) pf) : 1.0;
        rate = std::clamp (std::isfinite (rate) ? rate : 1.0, 0.25, 4.0);
        // duration: the hop's mean, jittered as before (0.7..1.3), the identity and period rules kept per grain
        const float size = std::clamp (std::isfinite (sizeMs) ? sizeMs : 120.0f, 1.0f, 2000.0f) * 0.001f;
        float D = meanLenS * (0.7f + 0.6f * rnd.uni());
        if (size >= 0.04f) D = std::max (D, 0.04f);
        const float played = u.f0 > 0 ? (float) (u.f0 * rate) : (voicing > 0.3f ? f0 : 0.0f);
        if (played > 0) D = std::max (D, 2.0f / played);
        D = std::clamp (D, 0.002f, 2.0f);
        const int len = std::max (8, (int) (D * sr));
        const double readLen = len * rate;
        // position: statistical evolution around the recalled moment
        float x = (float) scan + sigma * gauss();
        x -= std::floor (x);                                             // (the window wraps through the unit)
        double pos = (double) u.start + x * std::max (1.0, (double) u.len - readLen * 0.5);
        const double newest = (double) corpus->written - readLen - 2, oldest = (double) (corpus->written - (int64_t) corpus->ring.size() + 4096);
        if (newest < std::max (0.0, oldest)) return;                    // not enough remembered sound yet
        pos = std::clamp (pos, std::max (0.0, oldest), newest);
        // envelope
        const float e = rnd.uni();
        int env = EGauss;
        if (e < pExpo) env = EExpodec;
        else if (e < pExpo + pRexpo) env = ERexpodec;
        else if (e < pExpo + pRexpo + pSinc) env = ESinc;
        else env = rnd.uni() < pTukey ? ETukey : EGauss;
        const auto& E = MicroEnvelopes::get();
        float msEnv = 0.375f;
        v->af = 0.1f;
        if (env == EExpodec || env == ERexpodec)
        {
            v->af = std::clamp (0.005f / D, 0.01f, 0.25f);                // attack (or release) <= 5 ms
            msEnv = v->af * 0.375f + (1 - v->af) * E.ms[MicroEnvelopes::Decay];
        }
        else msEnv = E.ms[env == ETukey ? MicroEnvelopes::Tukey : env == ESinc ? MicroEnvelopes::Sinc : MicroEnvelopes::Gaussian];
        v->invAf = 1.0f / v->af; v->invDec = 1.0f / (1 - v->af);
        // (energy-matched to the Hann; the sinc only partly: its energy sits in a narrow main lobe, a full match
        // would make every "frying" grain a spike)
        const float shapeNorm = std::clamp (std::sqrt (0.375f / std::max (1e-4f, msEnv)), 0.6f, env == ESinc ? 1.2f : 2.0f);
        // GranQ: its own constant-Q band-pass
        v->wet = 0; v->dry = 1; v->k = 1; v->ed = v->ew = 0;
        if (qAmt > 0 && nPk > 0 && rnd.uni() < qAmt)
        {
            float wsum = 0; for (int k = 0; k < nPk; ++k) wsum += pkW[k];
            float pick = rnd.uni() * wsum; int k = 0; while (k < nPk - 1 && pick > pkW[k]) { pick -= pkW[k]; ++k; }
            float fc = pkHz[k] * std::exp2 (0.25f * rnd.bi());
            if (played > 0) fc = played * std::max (1.0f, std::round (fc / played));   // (on a partial of what the grain plays)
            fc = std::clamp (fc, 60.0f, sr * 0.42f);
            const float Q = 1 + 9 * qAmt * rnd.uni();
            v->bp.set (fc, Q, sr); v->bp.reset(); v->k = v->bp.k;
            v->wet = 1.3f; v->dry = 0.5f;                                 // (energy-preserving: see render)
        }
        // the cloud's level: as loud as the old engine's at its usual fill (FF ~ 4) whatever the fill down to 0.5;
        // sparser clouds are quieter by their gaps (a pointillist grain is not made louder than a dense one's)
        const float ffNow = std::max (0.05f, density * meanLenS);
        const float ffNorm = std::sqrt (4.0f / std::max (0.5f, ffNow));
        const float sp = std::clamp (std::isfinite (spray) ? spray : 0.3f, 0.0f, 1.0f) * rnd.bi();
        const float gain = amp * shapeNorm * ffNorm;
        v->pos = pos; v->rate = rate; v->len = len; v->inv = 1.0f / (float) len; v->age = 0; v->env = env;
        v->gl = gain * (1 - sp); v->gr = gain * (1 + sp); v->gain = gain;
        v->on = gain > 0 && std::isfinite (gain);
    }

    float envAtAge (const G& v) const
    {
        const auto& E = MicroEnvelopes::get();
        const float u = (float) v.age * v.inv;
        switch (v.env)
        {
            case EGauss:  return E (MicroEnvelopes::Gaussian, u);
            case ETukey:  return E (MicroEnvelopes::Tukey, u);
            case ESinc:   return E (MicroEnvelopes::Sinc, u);
            case EExpodec: return u < v.af ? E (MicroEnvelopes::Hann, 0.5f * u * v.invAf) : E (MicroEnvelopes::Decay, (u - v.af) * v.invDec);
            case ERexpodec: { const float w = 1 - u; return w < v.af ? E (MicroEnvelopes::Hann, 0.5f * w * v.invAf) : E (MicroEnvelopes::Decay, (w - v.af) * v.invDec); }
            default: return 0;
        }
    }

    void render (float* L, float* R, int n) override
    {
        if (! corpus || corpus->ring.empty()) return;
        if (! std::isfinite (nextIn) || ! std::isfinite (scan) || ! std::isfinite (density)) { nextIn = 0; scan = 0; }
        if (! std::isfinite (dcyL) || ! std::isfinite (dcyR) || ! std::isfinite (dcxL) || ! std::isfinite (dcxR)) dcxL = dcyL = dcxR = dcyR = 0;
        const double dens = std::isfinite (density) ? std::clamp ((double) density, 0.0, (double) sr * 0.25) : 0.0;
        const double mean = dens > 0 ? sr / dens : 1e9;
        const size_t rn = corpus->ring.size(); const float* ring = corpus->ring.data();
        for (int i = 0; i < n; ++i)
        {
            if (spawnNow) { spawnNow = false; spawn(); }
            nextIn -= 1;
            for (int guard = 0; nextIn <= 0 && guard < 8; ++guard) { if (dens > 0) spawn(); nextIn += mean * (0.25 + 1.5 * rnd.uni()); }
            if (nextIn <= 0) nextIn = 1;
            scan += scanInc; if (scan >= 1) scan -= std::floor (scan);
            float l = 0, r = 0;
            for (auto& v : g)
            {
                if (! v.on) continue;
                const int64_t ip = (int64_t) v.pos; const float fr = (float) (v.pos - (double) ip);
                size_t k0 = (size_t) (((ip % (int64_t) rn) + (int64_t) rn) % (int64_t) rn), k1 = k0 + 1 == rn ? 0 : k0 + 1;
                float x = ring[k0] + (ring[k1] - ring[k0]) * fr;
                if (v.wet > 0)
                {   // the band-pass, energy-preserving (over 4 ms): the filtered part carries 3/4 of the grain's energy
                    // (at most +9 dB of make-up), the dry part the rest, so a band where the remembered sound has
                    // little energy leaves the grain mostly as it was instead of silencing it
                    const float y = v.k * v.bp.bp (x);
                    v.ed += agcA * (x * x - v.ed); v.ew += agcA * (y * y - v.ew);
                    if ((v.age & 7) == 0)
                    {
                        const float ratio = (v.ed + 1e-10f) / (v.ew + 1e-10f);
                        const float b = std::min (std::sqrt (0.75f * ratio), 2.6f), a = std::sqrt (std::max (0.0625f, 1 - b * b / ratio));
                        v.wet += 0.3f * (b - v.wet); v.dry += 0.3f * (a - v.dry);
                    }
                    x = v.dry * x + v.wet * y;
                }
                const float s = x * envAtAge (v);
                l += s * v.gl; r += s * v.gr;
                v.pos += v.rate; if (++v.age >= v.len) v.on = false;
            }
            // DC blocker (5 Hz): what grains shorter than their period would leave
            dcyL = l - dcxL + dcR * dcyL; dcxL = l; dcyR = r - dcxR + dcR * dcyR; dcxR = r;
            L[i] += dcyL; R[i] += dcyR;
        }
        if (std::abs (dcyL) < 1e-20f) dcyL = 0; if (std::abs (dcyR) < 1e-20f) dcyR = 0;   // (no denormals ringing out)
    }
};

// ---------------------------------------------------------------------------------------------------------------
/** advanced pulsar synthesis (PulsarEngine refined after Microsound ch. 4, p. 137-157). One fundamental fp = the
    decoded f0 drives three pulsaret generators (p. 147-149), each at its own formant fd from the strongest peaks of
    the decoded envelope (matched to the generators by nearness, so a formant glides instead of jumping when two
    peaks trade places), its own level (the peak's) and its own wandering pan path. Each pulsaret is a sinusoid at
    fd starting at zero phase, lasting d = max (duty x period, n cycles of fd): `character` shortens the duty and
    spreads the upper formants, as before; n (1.5..4.5 cycles) and the pulsaret envelope come from how peaked the
    envelope is at that formant (p. 146-147): a sharp resonance -> Gaussian (energy focused at fd), a moderate one ->
    Hann (the old shape), a broad one -> expodec (smooths peaks and valleys), a flat one -> rectangular with an edge
    (the sinc spectrum, -13 dB lobes). Each pulsaret's level is set so the train's power does not depend on the
    duty or the overlap (the old engine lost up to 8 dB at character 1 and 16 dB on noisy input); the three formant
    levels are normalised together. With no peak in the envelope the formants sit around the decoded centroid
    (x 0.5 / 1 / 1.8). When d is longer than the period (fd under fp, high pitches):
    OPulWM for voiced sound — the pulsarets complete and overlap, at most four (de Campo's method, p. 142);
    PulWM for unvoiced sound — the next period cuts the pulsaret off, with an edge-factor crossfade (0.25..1 ms).
    Masking (p. 149-151) engages only for rough sound: rough = (flatness over 0.15) x (voicing under 0.6), so a
    voiced or clean decoded frame (the pitch tests' tonal input, a sung or played note) is never masked and the train
    stays exactly periodic at f0. When rough: stochastic masking with an emission probability 0.9 .. 0.8 (the book's
    "analog-like intermittency", lower with character); above rough 0.55 (and character 0.2) burst masking too, b:r
    from the latent (b 2..4, r 1..2, e.g. 4:2 = 111100), changed only at a pattern's end, which divides fp by b + r
    (subharmonics); and above character 0.6 channel masking: alternate pulsars go left only / right only (the mono
    sum keeps every pulsar). A pitch jump of a semitone or more snaps the rate and fires the next pulsar at once
    (p. 144); smaller changes glide over 10 ms as before. */
struct PulsarEngine2 : Engine
{
    static constexpr int kGen = 3, kSlots = 6, kCap = 4;
    struct Slot { bool on = false; double ph = 0, inc = 0; float t = 0, invLen = 1, gain = 0, shMix = 0; int len = 1, shA = 0, shB = 0, cutLeft = 0, cutLen = 0, side = 0; };
    struct Gen
    {
        float fd = 700, fdT = 700, a = 0, aT = 0, shape = 1, shapeT = 1, cyc = 2, cycT = 2, panBase = 0, lfoHz = 0.1f, gl = 0.7f, gr = 0.7f;
        double lfoPh = 0; std::array<Slot, kSlots> s {};
    };
    std::array<Gen, kGen> gen {};
    double ph = 0; float f0 = 110, f0T = 110, duty = 0.7f, amp = 0, ampT = 0, ch = 0.3f;
    float rough = 0, emitP = 1, panDepth = 0.2f, edgeS = 0.0005f;
    bool overlap = true, burstOn = false, chanMask = false, fireNow = false, snap = false;
    int burstB = 4, burstR = 2, burstBT = 4, burstRT = 2, burstPos = 0; unsigned chanCount = 0;
    Rand rnd;

    void prepare (float s) override
    {
        Engine::prepare (s);
        (void) MicroEnvelopes::get(); (void) SineTable::get();
        ph = 0; f0 = f0T = 110; amp = ampT = 0; duty = 0.7f; rough = 0; emitP = 1; overlap = true; burstOn = chanMask = fireNow = snap = false;
        burstPos = 0; chanCount = 0;
        static const float base[kGen] = { -0.6f, 0.6f, 0.0f }, rate[kGen] = { 0.071f, 0.113f, 0.157f }, fd0[kGen] = { 700, 1500, 2600 };
        for (int k = 0; k < kGen; ++k)
        {
            gen[(size_t) k] = Gen {};
            gen[(size_t) k].panBase = base[k]; gen[(size_t) k].lfoHz = rate[k]; gen[(size_t) k].lfoPh = 0.33 * k;
            gen[(size_t) k].fd = gen[(size_t) k].fdT = fd0[k];
        }
    }

    void setControl (const Control& c, float character) override
    {
        ch = std::clamp (std::isfinite (character) ? character : 0.3f, 0.0f, 1.0f);
        const float nf = std::clamp (std::isfinite (c.f0) && c.f0 >= 20 ? c.f0 : f0T, 20.0f, 4000.0f);
        if (std::abs (std::log2 (nf / std::max (1.0f, f0T))) > 1.0f / 12)
        {   // a new rate: it takes over at once and its first pulsar fires now (p. 144)
            snap = true;
            if ((1 - ph) / std::max (1.0f, f0) > 1.0 / nf) fireNow = true;
        }
        f0T = nf;
        duty = std::clamp (0.9f - 0.75f * ch, 0.08f, 0.95f);
        const float voicing = std::clamp (std::isfinite (c.voicing) ? c.voicing : 0.0f, 0.0f, 1.0f);
        const float flat = std::isfinite (c.flatness) ? c.flatness : 0.1f;

        // formants: the three strongest peaks of the envelope (250 Hz up, as before; one at or under f0 sits on the
        // fundamental: fd >= fp), matched to the generators by nearness (log frequency)
        float hz[kGen], db[kGen];
        const float top = std::min (8000.0f, sr * 0.4f);
        int np = envelopePeaks (c, sr, 250, top, hz, db, kGen);
        float tgt[kGen], lev[kGen], prom[kGen];
        if (np == 0)
        {   // no peak (a falling or flat envelope): around the centroid
            const float cen = std::clamp (std::isfinite (c.centroid) ? c.centroid : 1000.0f, 300.0f, top);
            const float mul[kGen] = { 0.5f, 1.0f, 1.8f }, lv[kGen] = { 1.0f, 0.6f, 0.35f };
            for (int k = 0; k < kGen; ++k) { tgt[k] = cen * mul[k]; lev[k] = lv[k]; prom[k] = 0; }
            np = kGen;
        }
        else
        {
            for (int k = 0; k < np; ++k)
            {
                tgt[k] = hz[k]; lev[k] = dbToGain (0.8f * std::max (-60.0f, db[k] - db[0]));
                const float side = 0.5f * (envAt (c, hz[k] * 1.41421356f, sr) + envAt (c, hz[k] * 0.70710678f, sr));
                prom[k] = std::isfinite (side) ? db[k] - side : 0.0f;
            }
            for (int k = np; k < kGen; ++k) { tgt[k] = tgt[0] * (1.6f + 0.9f * (k - np)); lev[k] = 0; prom[k] = 0; }
        }
        // spread the upper formants with character (as the old second formant)
        // (which peak goes to which generator: the cheapest of the six assignments)
        static const int perm[6][3] = { { 0, 1, 2 }, { 0, 2, 1 }, { 1, 0, 2 }, { 1, 2, 0 }, { 2, 0, 1 }, { 2, 1, 0 } };
        int bestP = 0; float bestC = 1e30f;
        for (int p = 0; p < 6; ++p)
        {
            float cost = 0;
            for (int k = 0; k < kGen; ++k) cost += std::abs (std::log2 (std::max (1.0f, tgt[perm[p][k]]) / std::max (1.0f, gen[(size_t) k].fdT))) * (lev[perm[p][k]] > 0 ? 1.0f : 0.25f);
            if (cost < bestC) { bestC = cost; bestP = p; }
        }
        float l2 = 0;
        for (int k = 0; k < kGen; ++k)
        {
            auto& G = gen[(size_t) k]; const int j = perm[bestP][k];
            const float spread = j == 0 ? 1.0f : j == 1 ? 1 + 0.5f * ch : 1 + 0.35f * ch;
            if (std::isfinite (tgt[j])) G.fdT = std::clamp (tgt[j] * spread, f0T, std::min (16000.0f, sr * 0.4f));
            G.aT = std::isfinite (lev[j]) ? lev[j] : 0.0f; l2 += G.aT * G.aT;
            // the pulsaret envelope and length from how peaked the envelope is here (dB over its half-octave sides)
            const float pr = std::isfinite (prom[j]) ? prom[j] : 0.0f;
            G.shapeT = std::clamp (3.0f - (pr - 2.0f) / 4.0f, 0.0f, 3.0f);
            G.cycT = 1.5f + 3.0f * std::clamp ((pr - 3.0f) / 12.0f, 0.0f, 1.0f);
        }
        const float norm = l2 > 0 ? 1.0f / std::sqrt (l2) : 0.0f;
        for (auto& G : gen) G.aT *= norm;
        ampT = dbToGain (std::clamp (std::isfinite (c.loud) ? c.loud : -60.0f, -120.0f, 6.0f) + 8) * std::clamp (std::isfinite (c.gate) ? c.gate : 1.0f, 0.0f, 1.0f);

        // PulWM (cut at the period, edge crossfade) or OPulWM (complete and overlap)
        overlap = voicing >= 0.5f;
        edgeS = (1.0f - 0.75f * ch) * 0.001f;
        panDepth = 0.1f + 0.3f * ch;
        // masking, only for rough sound
        rough = std::clamp ((flat - 0.15f) / 0.3f, 0.0f, 1.0f) * std::clamp ((0.6f - voicing) / 0.4f, 0.0f, 1.0f);
        emitP = 1 - rough * (0.1f + 0.1f * ch);
        if (! burstOn && rough > 0.55f && ch > 0.2f) { burstOn = true; burstPos = 0; }
        else if (burstOn && (rough < 0.4f || ch <= 0.2f)) burstOn = false;
        auto sig = [] (float x) { return std::isfinite (x) ? 1.0f / (1.0f + std::exp (-x)) : 0.5f; };
        burstBT = 2 + std::min (2, (int) (3 * sig (1.5f * c.z[0])));
        burstRT = 1 + std::min (1, (int) (2 * sig (1.5f * c.z[1])));
        chanMask = rough > 0.5f && ch > 0.6f;
    }

    void cut (Slot& s, int e)
    {
        if (! s.on || s.cutLeft > 0) return;
        s.cutLen = s.cutLeft = std::max (1, std::min (e, s.len - (int) s.t));
    }

    void emit()
    {
        bool on = true;
        if (burstOn)
        {
            if (burstPos == 0) { burstB = burstBT; burstR = burstRT; }
            on = burstPos < burstB; burstPos = (burstPos + 1) % (burstB + burstR);
        }
        else burstPos = 0;
        if (on && rough > 0) on = rnd.uni() < emitP;
        const int side = chanMask ? 1 + (int) (chanCount++ & 1u) : 0;
        const float p = 1.0f / std::max (1.0f, f0);
        const int edge = std::max (1, std::min ((int) (edgeS * sr), (int) (0.5f * p * sr)));
        const auto& E = MicroEnvelopes::get();
        static const int shapes[4] = { MicroEnvelopes::Gaussian, MicroEnvelopes::Hann, MicroEnvelopes::Expodec, MicroEnvelopes::Edge };
        for (auto& G : gen)
        {
            int active = 0; Slot* oldest = nullptr;
            for (auto& s : G.s) if (s.on && s.cutLeft == 0) { ++active; if (! oldest || s.t > oldest->t) oldest = &s; }
            if (! overlap) { for (auto& s : G.s) cut (s, edge); }        // PulWM: the period cuts it off
            else if (active >= kCap && oldest) cut (*oldest, edge);       // OPulWM: the overlap limit
            if (! on || G.a < 1e-5f) continue;
            float d = std::max (duty * p, G.cyc / std::max (1.0f, G.fd));
            d = std::min (d, (float) kCap * p);
            Slot* f = nullptr; for (auto& s : G.s) if (! s.on) { f = &s; break; }
            if (! f) { f = &G.s[0]; for (auto& s : G.s) if (s.t > f->t) f = &s; }   // (none free: the oldest goes)
            const float sh = std::clamp (G.shape, 0.0f, 3.0f); const int a = std::min (2, (int) sh);
            f->shA = shapes[a]; f->shB = shapes[a + 1]; f->shMix = sh - (float) a;
            const float msEnv = E.ms[(size_t) f->shA] * (1 - f->shMix) + E.ms[(size_t) f->shB] * f->shMix;
            const float fill = msEnv * (overlap ? d : std::min (d, p)) / p;    // the train's power against the old one's
            const float gnorm = std::clamp (std::sqrt (0.375f * 0.9f / std::max (0.02f, fill)), 0.3f, 2.0f);
            f->on = true; f->ph = 0; f->inc = G.fd / sr; f->t = 0; f->len = std::max (2, (int) (d * sr)); f->invLen = 1.0f / (float) f->len;
            f->gain = G.a * gnorm; f->cutLeft = f->cutLen = 0; f->side = side;
        }
    }

    void render (float* L, float* R, int n) override
    {
        const auto& S = SineTable::get(); const auto& E = MicroEnvelopes::get();
        // non-finite state starts again (the Synth also restarts an engine that output one)
        if (! std::isfinite (ph) || ! std::isfinite (f0) || ! std::isfinite (amp)) { ph = 0; f0 = f0T; amp = 0; }
        for (auto& G : gen) if (! std::isfinite (G.fd) || ! std::isfinite (G.a) || ! std::isfinite (G.shape) || ! std::isfinite (G.cyc)) { G.fd = G.fdT; G.a = 0; G.shape = G.shapeT; G.cyc = G.cycT; for (auto& s : G.s) s.on = false; }
        const float sm = 1 - std::exp (-1.0f / (0.01f * sr));
        if (snap) { snap = false; f0 = f0T; }
        // the pan paths: each generator wanders around its own place; gains glide across the block
        float gl0[kGen], gr0[kGen], dgl[kGen], dgr[kGen];
        for (int k = 0; k < kGen; ++k)
        {
            auto& G = gen[(size_t) k];
            G.lfoPh += G.lfoHz * n / sr; G.lfoPh -= std::floor (G.lfoPh);
            const float pan = std::clamp (G.panBase + panDepth * S (G.lfoPh), -1.0f, 1.0f);
            const float th = (pan + 1) * 0.25f * (float) M_PI, gl = std::cos (th), gr = std::sin (th);
            gl0[k] = G.gl; gr0[k] = G.gr; dgl[k] = (gl - G.gl) / (float) std::max (1, n); dgr[k] = (gr - G.gr) / (float) std::max (1, n);
            G.gl = gl; G.gr = gr;
        }
        for (int i = 0; i < n; ++i)
        {
            f0 += (f0T - f0) * sm; amp += (ampT - amp) * sm;
            for (auto& G : gen) { G.fd += (G.fdT - G.fd) * sm; G.a += (G.aT - G.a) * sm; G.shape += (G.shapeT - G.shape) * sm; G.cyc += (G.cycT - G.cyc) * sm; }
            ph += f0 / sr;
            if (fireNow) { fireNow = false; ph = 0; emit(); }
            else if (ph >= 1) { ph -= 1; if (ph >= 1) ph = 0; emit(); }
            float l = 0, r = 0;
            for (int k = 0; k < kGen; ++k)
            {
                auto& G = gen[(size_t) k];
                const float gl = gl0[k] + dgl[k] * (float) (i + 1), gr = gr0[k] + dgr[k] * (float) (i + 1);
                for (auto& s : G.s)
                {
                    if (! s.on) continue;
                    const float u = s.t * s.invLen;
                    float w = E (s.shA, u); if (s.shMix > 0) w += (E (s.shB, u) - w) * s.shMix;
                    if (s.cutLen > 0) w *= 0.5f + 0.5f * S (0.25 + 0.5 * (1.0 - (double) s.cutLeft / s.cutLen));   // edge: cos fade
                    const float y = w * S (s.ph) * s.gain;
                    if (s.side == 0) { l += y * gl; r += y * gr; } else if (s.side == 1) l += y * (gl + gr); else r += y * (gl + gr);
                    s.ph += s.inc; if (s.ph >= 1) s.ph -= 1;
                    s.t += 1;
                    if (s.cutLen > 0 && --s.cutLeft <= 0) s.on = false;
                    if (s.t >= (float) s.len) s.on = false;
                }
            }
            L[i] += l * amp * 0.65f; R[i] += r * amp * 0.65f;
        }
        for (auto& G : gen) if (G.a < 1e-12f) G.a = 0;
        if (amp < 1e-12f) amp = 0;
    }
};
