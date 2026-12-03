// Neurosonde — synthesis. The network decodes a Control frame every 10 ms (spectral envelope, harmonic distribution,
// noise envelope, pitch, loudness, chroma ...); each engine turns it into sound in its own way, after instruments and
// techniques from the user's world:
//   harmonic  DDSP harmonic + filtered noise (Engel et al. 2020)
//   phantom   magnitude-only inverse STFT with propagated/scattered phase (the artefacts of an unfinished network)
//   partials  inharmonic additive peaks (Partials)
//   grains    granular recall of remembered moments (Cloudfin) — modern Hopfield retrieval in latent space
//   mosaic    concatenative unit selection: point / ring / path (Coalescence)
//   ear tones difference-tone primaries: the ear makes the pitch (Oneirophone, after Chechile)
//   strings   sympathetic Karplus–Strong bank with jawari (Tantri)
//   voice     glottal source through moving formants (Spreekbuis)
//   gendy     Xenakis' dynamic stochastic synthesis (GENDY)
//   table     wavetable regenerated from the decoded spectrum (disting EX)
//   tape      skipping-CD micro-loops and dust (openprocess, after Oval)
//   modal     40 resonant modes, string to bell (after Rings and modal synthesis)
//   membrane  a struck 2-D membrane, finite differences, tension modulation (after Bilbao)
//   fm        four-operator FM, ratios from the decoded harmonics (Chowning)
//   bowed     a bowed waveguide string with bow friction and a body (McIntyre, Schumacher & Woodhouse; Smith)
//   scanned   scanned synthesis: a ring of masses pushed by the decoded spectrum (Verplank, Mathews & Shaw)
//   pulsar    pulsar synthesis at the decoded formants (Roads)
//   swarm     48 partials flocking to the envelope's peaks (Reynolds, Blackwell)
#pragma once
#include "Analysis.h"

namespace ns::dsp
{
constexpr float kTwoPi = 6.283185307f;

/** what the network says, every hop, in plain units */
struct Control
{
    float mel[kMel] {};        // dB
    float chroma[kChroma] {};
    float harm[kHarm] {};      // distribution
    float noise[kNoise] {};    // dB
    float z[kZ] {};
    float f0 = 220, voicing = 0, loud = -60, centroid = 1000, flatness = 0.1f, flux = 0;
    bool onset = false;
    float gate = 1;            // MIDI / dynamics gate 0..1
    // the ear tones' own pitch tracking of the input (see EarToneEngine)
    float earF0 = 0;           // the tracked input pitch (Hz, transposed), 0 = nothing to track
    int earMode = 0;           // (the instance sets it from the parameter, default: track) 0 follow the pitch source, 1 track the input, 2 track the input + harmonies
    int earInterval = 0;       // the ear tone against the input: unison, octave below, octave above, fifth, fourth, major third, minor third
    float earGlideMs = 40;     // how fast the primaries follow
};

/** the ear tones' intervals against the tracked pitch (ratios) */
inline float earIntervalRatio (int i)
{
    static const float r[] = { 1.0f, 0.5f, 2.0f, 1.5f, 4.0f / 3.0f, 1.25f, 1.2f };
    return r[std::clamp (i, 0, 6)];
}

inline float dbToGain (float db) { return std::pow (10.0f, db / 20.0f); }


/** Chamberlin-style state-variable bandpass (stable to ~fs/6 with oversampled-free tuning) — TPT/ZDF form. */
struct SVF
{
    float g = 0, k = 1, ic1 = 0, ic2 = 0, a1 = 0, a2 = 0, a3 = 0;
    void set (float fc, float q, float sr)
    {
        g = std::tan ((float) M_PI * std::clamp (fc, 10.0f, sr * 0.45f) / sr); k = 1.0f / std::max (0.05f, q);
        a1 = 1 / (1 + g * (g + k)); a2 = g * a1; a3 = g * a2;
    }
    float bp (float x)
    {
        const float v3 = x - ic2, v1 = a1 * ic1 + a2 * v3, v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2 * v1 - ic1; ic2 = 2 * v2 - ic2;
        return v1;
    }
    float lp (float x)
    {
        const float v3 = x - ic2, v1 = a1 * ic1 + a2 * v3, v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2 * v1 - ic1; ic2 = 2 * v2 - ic2;
        return v2;
    }
    void reset() { ic1 = ic2 = 0; }
};

struct Rand
{
    uint32_t s = 22222;
    float uni() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return (float) (s & 0xffffff) / 16777216.0f; }
    float bi() { return 2 * uni() - 1; }
};

/** Mel-envelope lookup at an arbitrary frequency (dB), linear in mel. */
inline float envAt (const Control& c, float hz, float sr)
{
    const float mLo = hzToMel (30.0f), mHi = hzToMel (std::min (16000.0f, sr * 0.48f));
    const float pos = (hzToMel (std::max (30.0f, hz)) - mLo) / (mHi - mLo) * (kMel + 1) - 1;
    if (pos <= 0) return c.mel[0];
    if (pos >= kMel - 1) return c.mel[kMel - 1] - 6 * (pos - (kMel - 1));
    const int i = (int) pos; const float f = pos - i;
    return c.mel[i] * (1 - f) + c.mel[i + 1] * f;
}

/** A stored moment of sound (for grains, mosaic and tape). */
struct Unit { int64_t start = 0; int len = 0; std::array<float, kZ> z {}; std::array<float, 16> timbre {}; std::array<float, kChroma> chroma {}; float loud = -60, f0 = 0; };

/** Mono audio memory (a ring) + its units. Owned by one engine instance; written and read on the audio thread. */
struct Corpus
{
    std::vector<float> ring; int64_t written = 0; float sr = 48000;
    std::vector<Unit> units; int maxUnits = 2048;
    void prepare (float sampleRate, float seconds = 180)
    {
        sr = sampleRate; ring.assign ((size_t) (sampleRate * seconds), 0.0f); written = 0; units.clear(); units.reserve ((size_t) maxUnits);
    }
    void write (const float* x, int n)
    {
        for (int i = 0; i < n; ++i) ring[(size_t) ((written + i) % (int64_t) ring.size())] = x[i];
        written += n;
    }
    bool valid (const Unit& u) const { return u.start >= written - (int64_t) ring.size() + 4096 && u.start + u.len <= written; }
    float at (double pos) const
    {
        const int64_t i = (int64_t) std::floor (pos); const float f = (float) (pos - (double) i);
        const size_t n = ring.size();
        const float a = ring[(size_t) (((i % (int64_t) n) + (int64_t) n) % (int64_t) n)], b = ring[(size_t) ((((i + 1) % (int64_t) n) + (int64_t) n) % (int64_t) n)];
        return a + (b - a) * f;
    }
    void add (const Unit& u)
    {
        // evict invalid units first, then the oldest
        if ((int) units.size() >= maxUnits)
        {
            auto it = std::find_if (units.begin(), units.end(), [&] (const Unit& v) { return ! valid (v); });
            if (it == units.end()) it = units.begin();
            *it = u; return;
        }
        units.push_back (u);
    }
    int count() const { int n = 0; for (auto& u : units) n += valid (u) ? 1 : 0; return n; }
};

/** feature space for corpus similarity (after Coalescence's descriptor choice) */
enum class Space { Latent, Timbre, Chroma, Loudness };
inline float unitDistance (const Unit& u, const Control& c, const float* timbre, Space s)
{
    float d = 0;
    switch (s)
    {
        case Space::Latent: for (int j = 0; j < kZ; ++j) { const float e = u.z[(size_t) j] - c.z[j]; d += e * e; } break;
        case Space::Timbre: for (int j = 0; j < 16; ++j) { const float e = u.timbre[(size_t) j] - timbre[j]; d += e * e; } d *= 0.05f; break;
        case Space::Chroma: for (int j = 0; j < kChroma; ++j) { const float e = u.chroma[(size_t) j] - c.chroma[j]; d += e * e; } d *= 40.0f; break;
        case Space::Loudness: { const float e = (u.loud - c.loud) / 6.0f; d = e * e; } break;
    }
    return d;
}
/** 16 cepstral coefficients of the mel envelope (DCT-II): the timbre descriptor */
inline void melCepstrum (const float* mel, float* out)
{
    for (int k = 0; k < 16; ++k)
    {
        float s = 0; for (int i = 0; i < kMel; ++i) s += mel[i] * std::cos ((float) M_PI * k * (i + 0.5f) / kMel);
        out[k] = s / kMel;
    }
}

/** Interface: setControl() once per hop, render() adds into the output. */
struct Engine
{
    virtual ~Engine() = default;
    virtual void prepare (float sampleRate) { sr = sampleRate; }
    virtual void setControl (const Control& c, float character) = 0;
    virtual void render (float* L, float* R, int n) = 0;
    float sr = 48000;
};

// ---------------------------------------------------------------------------------------------------------------
struct HarmonicEngine : Engine
{
    double ph[kHarm] {}; float amp[kHarm] {}, tgt[kHarm] {}; float f0 = 220, f0t = 220, nGainT = 0;
    SVF bands[kNoise]; float bg[kNoise] {}, bgT[kNoise] {}; Rand rnd;
    void prepare (float s) override
    {
        Engine::prepare (s);
        for (int b = 0; b < kNoise; ++b) { const float lo = noiseBandEdge (b), hi = noiseBandEdge (b + 1); bands[b].set (std::sqrt (lo * hi), std::sqrt (lo * hi) / (hi - lo) * 1.2f, sr); }
    }
    void setControl (const Control& c, float character) override
    {
        f0t = c.f0;
        const float a = dbToGain (c.loud + 6) * c.gate;
        const float harmonic = std::clamp (c.voicing * 1.2f - 0.1f, 0.0f, 1.0f) * (1 - 0.6f * character);
        for (int k = 0; k < kHarm; ++k) tgt[k] = (c.f0 * (k + 1) < sr * 0.45f) ? a * harmonic * c.harm[k] * 1.4f : 0.0f;
        // noise: bands shaped by the decoded noise envelope, scaled to sit under the harmonics
        float mx = -200; for (int b = 0; b < kNoise; ++b) mx = std::max (mx, c.noise[b]);
        // how loud the noise really is (1.1): the analysis gives each band's power per bin, about 31 dB under the
        // frame's loudness for white noise; a tonal sound's residual sits far lower, and its noise should too
        const float noiseRel = std::min (1.0f, dbToGain (mx - c.loud + 31));
        for (int b = 0; b < kNoise; ++b) bgT[b] = dbToGain (c.noise[b] - mx) * noiseRel * a * (1 - harmonic * 0.7f) * (0.35f + character) * 1.6f;
    }
    void render (float* L, float* R, int n) override
    {
        const float sm = 1 - std::exp (-1.0f / (0.01f * sr));
        for (int i = 0; i < n; ++i)
        {
            f0 += (f0t - f0) * sm;
            float s = 0; const double w = kTwoPi * f0 / sr;
            for (int k = 0; k < kHarm; ++k)
            {
                amp[k] += (tgt[k] - amp[k]) * sm;
                if (amp[k] < 1e-6f) { ph[k] += w * (k + 1); continue; }
                ph[k] += w * (k + 1); if (ph[k] > kTwoPi) ph[k] -= kTwoPi * std::floor (ph[k] / kTwoPi);
                s += amp[k] * (float) std::sin (ph[k]);
            }
            const float wn = rnd.bi(); float nz = 0;
            for (int b = 0; b < kNoise; ++b) { bg[b] += (bgT[b] - bg[b]) * sm; if (bg[b] > 1e-6f) nz += bg[b] * bands[b].bp (wn); }
            L[i] += s + nz; R[i] += s + nz;
        }
    }
};

// ---------------------------------------------------------------------------------------------------------------
/** magnitude from the network, phase propagated (+ scattered by `character`), or imprinted on the live input */
struct PhantomEngine : Engine
{
    static constexpr int N = 2048;
    RealFFT fft; std::vector<float> win, ola, frame, inBuf; std::vector<std::complex<float>> X, Xin;
    std::vector<double> phase; int hop = 480; int64_t olaPos = 0; Rand rnd; float norm = 1;
    std::vector<float> out; int outRead = 0, outAvail = 0;
    const float* carrier = nullptr;   // live input window (N samples) when imprinting
    float imprint = 0;
    void prepare (float s) override
    {
        Engine::prepare (s); fft.init (N); hop = std::max (64, (int) std::lround (s * 0.01));
        win.resize (N); for (int i = 0; i < N; ++i) win[(size_t) i] = 0.5f - 0.5f * std::cos (kTwoPi * i / N);
        double ws = 0; for (int i = 0; i < N; ++i) ws += win[(size_t) i] * win[(size_t) i];
        norm = (float) (hop / ws);
        ola.assign ((size_t) N * 2, 0); frame.assign (N, 0); X.assign (N / 2 + 1, {}); Xin = X; phase.assign (N / 2 + 1, 0);
        // random starting phases (1.1): bins that all start at zero phase stay locked together, a click train 30 dB
        // above its own average level
        for (auto& p : phase) p = kTwoPi * rnd.uni();
        out.assign ((size_t) hop * 4, 0); outRead = outAvail = 0; inBuf.assign (N, 0);
    }
    void setControl (const Control& c, float character) override
    {
        const float a = c.gate;
        if (carrier && imprint > 0) { for (int i = 0; i < N; ++i) inBuf[(size_t) i] = carrier[i] * win[(size_t) i]; fft.forward (inBuf.data(), Xin.data()); }
        for (int k = 1; k < N / 2; ++k)
        {
            const float hz = k * sr / N;
            const float mag = dbToGain (envAt (c, hz, sr) + 58) * a;     // mel band energy → per-bin magnitude (approx.)
            phase[(size_t) k] += kTwoPi * k * hop / N + character * kTwoPi * rnd.bi() * 0.5f;
            std::complex<float> p (std::cos ((float) phase[(size_t) k]), std::sin ((float) phase[(size_t) k]));
            if (carrier && imprint > 0)
            {
                const float m = std::abs (Xin[(size_t) k]);
                if (m > 1e-9f) p = (1 - imprint) * p + imprint * Xin[(size_t) k] / m;
            }
            X[(size_t) k] = mag * p;
        }
        X[0] = 0; X[N / 2] = 0;
        fft.inverse (X.data(), frame.data());
        // overlap-add
        for (int i = 0; i < N; ++i) ola[(size_t) i] += frame[(size_t) i] * win[(size_t) i] * norm;
        // emit hop samples
        for (int i = 0; i < hop; ++i) out[(size_t) ((outRead + outAvail + i) % (int) out.size())] = ola[(size_t) i];
        outAvail = std::min ((int) out.size(), outAvail + hop);
        std::move (ola.begin() + hop, ola.end(), ola.begin()); std::fill (ola.end() - hop, ola.end(), 0.0f);
    }
    void render (float* L, float* R, int n) override
    {
        for (int i = 0; i < n && outAvail > 0; ++i)
        {
            const float s = out[(size_t) outRead]; outRead = (outRead + 1) % (int) out.size(); --outAvail;
            L[i] += s; R[i] += s;
        }
    }
};

// ---------------------------------------------------------------------------------------------------------------
struct PartialsEngine : Engine
{
    static constexpr int P = 32;
    float freq[P] {}, ftgt[P] {}, amp[P] {}, atgt[P] {}, pan[P] {}; double ph[P] {}; Rand rnd;
    void prepare (float s) override { Engine::prepare (s); for (int p = 0; p < P; ++p) { freq[p] = ftgt[p] = 200.0f * (p + 1); pan[p] = rnd.bi() * 0.6f; } }
    void setControl (const Control& c, float character) override
    {
        // peaks of the decoded envelope over a fine grid
        struct Pk { float hz, db; };
        Pk pk[96]; int np = 0;
        float prev2 = -200, prev = -200, prevHz = 0;
        for (int i = 0; i < 400 && np < 96; ++i)
        {
            const float hz = 40.0f * std::pow (400.0f, i / 399.0f), db = envAt (c, hz, sr);
            if (i > 1 && prev > prev2 && prev >= db) pk[np++] = { prevHz, prev };
            prev2 = prev; prev = db; prevHz = hz;
        }
        std::sort (pk, pk + np, [] (const Pk& a, const Pk& b) { return a.db > b.db; });
        // plus the harmonic series of the decoded pitch, stretched by `character` (inharmonicity)
        const float stretch = 1 + 0.08f * character;
        for (int p = 0; p < P; ++p)
        {
            float hz, db;
            if (p < np && p < P / 2) { hz = pk[p].hz; db = pk[p].db; }
            else { const int k = p - std::min (np, P / 2) + 1; hz = c.f0 * k * std::pow ((float) k, stretch - 1); db = envAt (c, hz, sr) + 20 * std::log10 (std::max (1e-4f, c.harm[std::min (kHarm - 1, k - 1)] * 4)); }
            ftgt[p] = std::clamp (hz * (1 + character * 0.01f * rnd.bi()), 30.0f, sr * 0.45f);
            atgt[p] = dbToGain (db + 14) * c.gate / P * 4;
        }
    }
    void render (float* L, float* R, int n) override
    {
        const float sm = 1 - std::exp (-1.0f / (0.02f * sr));
        for (int i = 0; i < n; ++i)
        {
            float l = 0, r = 0;
            for (int p = 0; p < P; ++p)
            {
                freq[p] += (ftgt[p] - freq[p]) * sm; amp[p] += (atgt[p] - amp[p]) * sm;
                ph[p] += kTwoPi * freq[p] / sr; if (ph[p] > kTwoPi) ph[p] -= kTwoPi;
                const float s = amp[p] * (float) std::sin (ph[p]);
                l += s * (1 - pan[p]); r += s * (1 + pan[p]);
            }
            L[i] += l; R[i] += r;
        }
    }
};

// ---------------------------------------------------------------------------------------------------------------
/** grains recalled from memory: each grain picks a remembered unit by modern-Hopfield attention over latents */
struct GrainEngine : Engine
{
    Corpus* corpus = nullptr;
    struct G { double pos = 0, rate = 1; int len = 0, age = 0; float gain = 0, pan = 0; bool on = false; };
    std::array<G, 64> g {}; Rand rnd; std::mt19937 mt { 9 };
    float density = 12, sizeMs = 120, spray = 0.3f, beta = 6, pitchFollow = 0.5f, f0 = 220, amp = 0; double acc = 0;
    std::vector<std::array<float, kZ>> keys; std::vector<int> map; Control last;
    void setControl (const Control& c, float character) override
    {
        last = c; f0 = c.f0; amp = dbToGain (c.loud + 9) * c.gate;
        density = 4 + 60 * character * character + 30 * std::clamp ((c.loud + 50) / 40, 0.0f, 1.0f);
        // keys for recall (rebuilt per hop: units change)
        keys.clear(); map.clear();
        if (corpus) for (int i = 0; i < (int) corpus->units.size(); ++i) if (corpus->valid (corpus->units[(size_t) i])) { keys.push_back (corpus->units[(size_t) i].z); map.push_back (i); }
    }
    void spawn()
    {
        if (keys.empty()) return;
        for (auto& v : g) if (! v.on)
        {
            const int k = ml::hopfieldRecall (last.z, keys, beta, mt);
            // the keys are from the last hop: the corpus may have been cleared since (re-prepare)
            if (k < 0 || (size_t) k >= map.size() || (size_t) map[(size_t) k] >= corpus->units.size() || ! corpus->valid (corpus->units[(size_t) map[(size_t) k]])) { keys.clear(); map.clear(); return; }
            const Unit& u = corpus->units[(size_t) map[(size_t) k]];
            v.len = (int) (sizeMs * (0.7f + 0.6f * rnd.uni()) * sr / 1000);
            v.pos = (double) u.start + rnd.uni() * std::max (1, u.len - v.len / 2);
            v.rate = (u.f0 > 0 && f0 > 0) ? std::pow ((double) f0 / u.f0, (double) pitchFollow) : 1.0;
            v.rate = std::clamp (v.rate, 0.25, 4.0);
            v.age = 0; v.pan = spray * rnd.bi(); v.gain = amp; v.on = true;
            return;
        }
    }
    void render (float* L, float* R, int n) override
    {
        if (! corpus) return;
        for (int i = 0; i < n; ++i)
        {
            // grains per sample; never let a bad rate or density run away (an infinite accumulator would never drain)
            const double inc = sr > 0 && std::isfinite (density) ? std::clamp ((double) density / sr, 0.0, 1.0) : 0.0;
            acc += inc; if (! (acc < 4)) acc = 0;
            while (acc >= 1) { acc -= 1; spawn(); }
            float l = 0, r = 0;
            for (auto& v : g)
            {
                if (! v.on) continue;
                const float w = 0.5f - 0.5f * std::cos (kTwoPi * v.age / v.len);
                const float s = corpus->at (v.pos) * w * v.gain;
                l += s * (1 - v.pan); r += s * (1 + v.pan);
                v.pos += v.rate; if (++v.age >= v.len) v.on = false;
            }
            L[i] += l; R[i] += r;
        }
    }
};

// ---------------------------------------------------------------------------------------------------------------
/** concatenative synthesis after Coalescence: point (nearest), ring (random among the near), path (prefer the unit
    that followed the last one in time, so recordings continue unless the target moves away) */
struct MosaicEngine : Engine
{
    Corpus* corpus = nullptr; Space space = Space::Latent; int mode = 0; float ringK = 8, pitchFollow = 0.0f;
    struct V { double pos = 0, rate = 1; int idx = -1, left = 0; float gain = 0; };
    V cur, old; int xfade = 0, xlen = 960; Rand rnd; float unitMs = 160, amp = 0, f0 = 220; Control last; float timbre[16] {};
    void setControl (const Control& c, float character) override
    {
        last = c; amp = dbToGain (c.loud + 9) * c.gate; f0 = c.f0;
        unitMs = 60 + 400 * (1 - character); melCepstrum (c.mel, timbre);
    }
    int choose()
    {
        if (! corpus) return -1;
        const auto& U = corpus->units;
        int best = -1; float bd = 1e30f;
        std::array<std::pair<float, int>, 16> closest; int nn = 0;
        for (int i = 0; i < (int) U.size(); ++i)
        {
            if (! corpus->valid (U[(size_t) i])) continue;
            float d = unitDistance (U[(size_t) i], last, timbre, space);
            if (mode == 2 && cur.idx >= 0 && (size_t) cur.idx < U.size() && U[(size_t) i].start == U[(size_t) cur.idx].start + U[(size_t) cur.idx].len) d *= 0.35f;   // continuity
            if (d < bd) { bd = d; best = i; }
            if (nn < 16) closest[(size_t) nn++] = { d, i };
            else { auto w = std::max_element (closest.begin(), closest.end()); if (d < w->first) *w = { d, i }; }
        }
        if (mode == 1 && nn > 0)
        {
            std::sort (closest.begin(), closest.begin() + nn);
            return closest[(size_t) (rnd.uni() * std::min ((float) nn, ringK))].second;
        }
        return best;
    }
    void render (float* L, float* R, int n) override
    {
        if (! corpus) return;
        for (int i = 0; i < n; ++i)
        {
            if (cur.left <= 0)
            {
                const int k = choose();
                if (k >= 0)
                {
                    old = cur; xfade = xlen;
                    const Unit& u = corpus->units[(size_t) k];
                    cur.idx = k; cur.pos = (double) u.start; cur.left = (int) (unitMs * sr / 1000); cur.gain = amp;
                    cur.rate = (u.f0 > 0 && f0 > 0) ? std::clamp (std::pow ((double) f0 / u.f0, (double) pitchFollow), 0.25, 4.0) : 1.0;
                }
                else cur.left = 480;
            }
            float s = cur.idx >= 0 ? corpus->at (cur.pos) * cur.gain : 0;
            if (xfade > 0 && old.idx >= 0)
            {
                const float t = (float) xfade / xlen;
                s = s * (1 - t) + corpus->at (old.pos) * old.gain * t;
                old.pos += old.rate; --xfade;
            }
            cur.pos += cur.rate; --cur.left;
            L[i] += s; R[i] += s;
        }
    }
};

// ---------------------------------------------------------------------------------------------------------------
/** difference tones: for each target pitch (f0, and the two strongest envelope peaks) two high primaries f1, f2 with
    f2 - f1 = target (quadratic DT) or 2f1 - f2 = target (cubic DT). The ear produces the tone. */
struct EarToneEngine : Engine
{
    static constexpr int T = 3;
    double ph[T][2] {}; float f[T][2] {}, ft[T][2] {}, a[T] {}, at[T] {}; float glideMs = 30; float target0 = 0;
    void setControl (const Control& c, float character) override
    {
        // tracking the input: the difference tone sits on the input's pitch (or an interval from it); "+ harmonies"
        // replaces the two envelope peaks with a fifth and an octave above it. No confident pitch to track (yet: noise,
        // speech, the radio; or it was released with hold off): the network's f0 stands in, so the ear tones always sound.
        const bool track = c.earMode >= 1;
        const float base = (track && c.earF0 > 0 ? c.earF0 : c.f0) * (track ? earIntervalRatio (c.earInterval) : 1.0f);
        glideMs = track ? std::max (2.0f, c.earGlideMs) : 30.0f;
        target0 = base;
        float targets[T] = { base, 0, 0 };
        // the two strongest formant-ish peaks under 1.2 kHz
        float best[2] = { -200, -200 }; float bhz[2] = { c.f0 * 2, c.f0 * 3 };
        for (int i = 0; i < 120; ++i)
        {
            const float hz = 150.0f * std::pow (8.0f, i / 119.0f), d = envAt (c, hz, sr);
            if (d > best[0]) { best[1] = best[0]; bhz[1] = bhz[0]; best[0] = d; bhz[0] = hz; }
            else if (d > best[1] && std::abs (hz - bhz[0]) > 120) { best[1] = d; bhz[1] = hz; }
        }
        targets[1] = bhz[0]; targets[2] = bhz[1];
        if (c.earMode == 2) { targets[1] = base * 1.5f; targets[2] = base * 2.0f; }
        const float region = 1600 + 1800 * character;   // primaries' region
        const float amp = dbToGain (std::max (c.loud, -40.0f) + 3) * c.gate * 0.5f;
        for (int t = 0; t < T; ++t)
        {
            const float tg = std::clamp (targets[t], 40.0f, 1200.0f);
            if (t == 1) { ft[t][0] = region * 1.1f; ft[t][1] = 2 * ft[t][0] - tg; }      // cubic: 2f1 - f2
            else { ft[t][0] = region * (1 + 0.13f * t); ft[t][1] = ft[t][0] + tg; }      // quadratic: f2 - f1
            at[t] = amp * (t == 0 ? 1.0f : 0.6f);
        }
    }
    /** the difference tone the primaries make now (f2 - f1 of the first pair) — for tests and the display */
    float differenceTone() const { return f[0][1] - f[0][0]; }
    void render (float* L, float* R, int n) override
    {
        const float sm = 1 - std::exp (-1.0f / (glideMs * 0.001f * sr));
        for (int i = 0; i < n; ++i)
        {
            float l = 0, r = 0;
            for (int t = 0; t < T; ++t)
            {
                a[t] += (at[t] - a[t]) * sm;
                for (int k = 0; k < 2; ++k)
                {
                    f[t][k] += (ft[t][k] - f[t][k]) * sm;
                    ph[t][k] += kTwoPi * f[t][k] / sr; if (ph[t][k] > kTwoPi) ph[t][k] -= kTwoPi;
                }
                const float s1 = (float) std::sin (ph[t][0]), s2 = (float) std::sin (ph[t][1]);
                l += a[t] * (s1 + 0.9f * s2) * 0.5f; r += a[t] * (0.9f * s1 + s2) * 0.5f;
            }
            L[i] += l; R[i] += r;
        }
    }
};

// ---------------------------------------------------------------------------------------------------------------
/** 24 sympathetic strings tuned to the decoded chroma (two octaves above the decoded pitch class of f0),
    Karplus–Strong with a jawari bridge (a buzzing, displacement-dependent soft clip) */
struct StringsEngine : Engine
{
    static constexpr int S = 24;
    struct Str { std::vector<float> d; int w = 0, len = 100; float lp = 0, gain = 0, gt = 0, fb = 0.995f; };
    std::array<Str, S> s; Rand rnd; float exc = 0, excT = 0, jawari = 0.3f, rootHz = 110; float nz[kNoise] {}; bool onset = false;
    void prepare (float sr0) override { Engine::prepare (sr0); for (auto& x : s) { x.d.assign ((size_t) (sr0 / 30), 0); x.w = 0; } }
    void setControl (const Control& c, float character) override
    {
        jawari = character;
        if (c.f0 > 30) rootHz = c.f0;
        while (rootHz > 140) rootHz *= 0.5f; while (rootHz < 70) rootHz *= 2;
        const float rootMidi = 69 + 12 * std::log2 (rootHz / 440.0f);
        for (int i = 0; i < S; ++i)
        {
            const int pc = i % 12, oct = i / 12;
            const float midi = std::round (rootMidi) + ((pc - ((int) std::round (rootMidi) % 12) + 12) % 12) + 12 * (oct + 1);
            const float hz = 440.0f * std::pow (2.0f, (midi - 69) / 12);
            s[(size_t) i].len = std::clamp ((int) (sr / hz), 8, (int) s[(size_t) i].d.size() - 1);
            s[(size_t) i].gt = std::pow (c.chroma[pc], 1.5f) * 3;
            s[(size_t) i].fb = 0.993f + 0.006f * (1 - character * 0.5f);
        }
        excT = dbToGain (c.loud + 3) * c.gate;
        onset = c.onset;
    }
    void render (float* L, float* R, int n) override
    {
        if (onset) { for (auto& x : s) for (int k = 0; k < x.len; ++k) x.d[(size_t) ((x.w + k) % x.len)] += x.gt * excT * 0.4f * rnd.bi(); onset = false; }
        for (int i = 0; i < n; ++i)
        {
            exc += (excT - exc) * 0.001f;
            const float e = exc * rnd.bi() * 0.02f;   // a constant sympathetic stir
            float l = 0, r = 0;
            for (int k = 0; k < S; ++k)
            {
                auto& x = s[(size_t) k];
                x.gain += (x.gt - x.gain) * 0.0005f;
                const int a = x.w, b = (x.w + 1) % x.len;
                float y = 0.5f * (x.d[(size_t) a] + x.d[(size_t) b]);
                // jawari: the string grazes the curved bridge — soft clipping that grows with displacement
                y = y - jawari * 0.3f * y * std::abs (y);
                x.d[(size_t) a] = y * x.fb + e * x.gain;
                x.w = b;
                if (k % 2) l += y * x.gain; else r += y * x.gain;
            }
            L[i] += l * 1.6f; R[i] += r * 1.6f;
        }
    }
};

// ---------------------------------------------------------------------------------------------------------------
/** glottal pulse + aspiration through five formants found in the decoded envelope */
struct VoiceEngine : Engine
{
    static constexpr int F = 5;
    SVF fm[F][2]; float fhz[F] { 500, 1500, 2500, 3500, 4500 }, ft[F] { 500, 1500, 2500, 3500, 4500 }, fg[F] {}, fgt[F] {};
    double ph = 0; float f0 = 120, f0t = 120, voiced = 1, amp = 0, ampT = 0, shift = 1; Rand rnd; SVF tilt;
    // (1.3) a leveller on the output: a decoded formant landing on a strong harmonic made the formant filters ring
    // up 12-15 dB within 100 ms (GainCheck: the "weird gain staging"); power follower 3 ms up / 150 ms down, the gain
    // held to the decoded loudness (x1/16..x2), itself smoothed 2 ms down / 50 ms up
    float lvPow = 0, lvGain = 1, lvTgt = 0;
    void prepare (float s) override { Engine::prepare (s); tilt.set (2500, 0.5f, s); }
    void setControl (const Control& c, float character) override
    {
        f0t = c.f0; voiced = std::clamp (c.voicing * 1.3f - 0.2f, 0.0f, 1.0f); ampT = dbToGain (c.loud + 10) * c.gate; lvTgt = c.loud > -70 ? dbToGain (c.loud) * c.gate : 0.0f;
        shift = 0.7f + 0.6f * character;
        // find peaks of the envelope between 200 Hz and 5 kHz
        float pk[F] {}; float pd[F]; for (auto& v : pd) v = -300; int found = 0;
        float prev2 = -300, prev = -300, prevHz = 0;
        for (int i = 0; i < 200; ++i)
        {
            const float hz = 200.0f * std::pow (25.0f, i / 199.0f), d = envAt (c, hz, sr);
            if (i > 1 && prev > prev2 && prev >= d && found < F) { pk[found] = prevHz; pd[found] = prev; ++found; }
            prev2 = prev; prev = d; prevHz = hz;
        }
        const float def[F] = { 500, 1500, 2500, 3500, 4500 };
        float mx = -300; for (int k = 0; k < found; ++k) mx = std::max (mx, pd[k]);
        for (int k = 0; k < F; ++k) { ft[k] = (k < found ? pk[k] : def[k]) * shift; fgt[k] = k < found ? dbToGain ((pd[k] - mx) * 0.7f) : 0.15f; }
    }
    void render (float* L, float* R, int n) override
    {
        const float sm = 1 - std::exp (-1.0f / (0.015f * sr));
        const float aUp = 1 - std::exp (-1.0f / (0.003f * sr)), aDn = 1 - std::exp (-1.0f / (0.15f * sr));
        const float gDn = 1 - std::exp (-1.0f / (0.002f * sr)), gUp = 1 - std::exp (-1.0f / (0.05f * sr));
        for (int i = 0; i < n; ++i)
        {
            f0 += (f0t - f0) * sm; amp += (ampT - amp) * sm;
            if (i % 32 == 0) for (int k = 0; k < F; ++k) { fhz[k] += (ft[k] - fhz[k]) * 0.2f; fg[k] += (fgt[k] - fg[k]) * 0.2f; fm[k][0].set (fhz[k], 8 + k * 2, sr); fm[k][1].set (fhz[k] * 1.01f, 8 + k * 2, sr); }
            ph += f0 / sr; if (ph >= 1) ph -= 1;
            // Rosenberg-like glottal pulse: rising cosine, sharp closure
            const float t = (float) ph; const float glottal = t < 0.6f ? 0.5f - 0.5f * std::cos ((float) M_PI * t / 0.6f) : std::cos ((float) M_PI * (t - 0.6f) / 0.8f);
            const float src = voiced * (glottal - 0.5f) + (1.2f - voiced) * 0.6f * rnd.bi();
            const float x = tilt.lp (src);
            float l = 0, r = 0;
            for (int k = 0; k < F; ++k) { l += fg[k] * fm[k][0].bp (x); r += fg[k] * fm[k][1].bp (x); }
            l *= amp * 0.64f; r *= amp * 0.64f;     // (1.1: +12 dB, it sat far under the others)
            {
                const float p = 0.5f * (l * l + r * r);
                lvPow += (p - lvPow) * (p > lvPow ? aUp : aDn);
                if (lvTgt > 0 && lvPow > 1e-14f)
                {
                    const float want = std::clamp (lvTgt / std::sqrt (lvPow), 0.0625f, 2.0f);
                    lvGain += (want - lvGain) * (want < lvGain ? gDn : gUp);
                }
                if (! std::isfinite (lvGain) || ! std::isfinite (lvPow)) { lvGain = 1; lvPow = 0; }
                l *= lvGain; r *= lvGain;
            }
            L[i] += l; R[i] += r;
        }
    }
};

// ---------------------------------------------------------------------------------------------------------------
/** GENDY: a polygon wave whose breakpoints random-walk in amplitude and duration, between mirrors (Xenakis) */
struct GendyEngine : Engine
{
    static constexpr int M = 12;
    float amp[M] {}, dur[M] {}; int seg = 0; float t = 0, a0 = 0, a1 = 0, f0 = 110, rough = 0.2f, level = 0; Rand rnd; SVF lp;
    void prepare (float s) override { Engine::prepare (s); for (int i = 0; i < M; ++i) { amp[i] = rnd.bi() * 0.5f; dur[i] = 1; } lp.set (4000, 0.7f, s); }
    void setControl (const Control& c, float character) override
    {
        f0 = std::clamp (c.f0 > 30 ? c.f0 : f0, 30.0f, 2000.0f);
        rough = 0.05f + 0.6f * character + 0.5f * std::clamp (c.flatness * 3, 0.0f, 1.0f);
        level = dbToGain (c.loud + 6) * c.gate;
        lp.set (std::clamp (c.centroid * 2.5f, 300.0f, sr * 0.4f), 0.7f, sr);
    }
    static float mirror (float x, float lo, float hi) { while (x < lo || x > hi) x = x < lo ? 2 * lo - x : 2 * hi - x; return x; }
    void render (float* L, float* R, int n) override
    {
        for (int i = 0; i < n; ++i)
        {
            float total = 0; for (float d : dur) total += d;
            const float segLen = dur[seg] / total * sr / f0;
            t += 1; if (t >= segLen)
            {
                t -= segLen; a0 = a1; seg = (seg + 1) % M;
                amp[seg] = mirror (amp[seg] + rough * 0.3f * rnd.bi(), -1, 1);
                dur[seg] = mirror (dur[seg] + rough * 0.4f * rnd.bi(), 0.2f, 3);
                a1 = amp[seg];
            }
            const float y = lp.lp (a0 + (a1 - a0) * (t / std::max (1.0f, segLen))) * level * 0.7f;
            L[i] += y; R[i] += y;
        }
    }
};

// ---------------------------------------------------------------------------------------------------------------
/** a single-cycle table rebuilt each hop from the decoded harmonics, crossfaded, wavefolded by character */
struct TableEngine : Engine
{
    static constexpr int TN = 2048;
    std::vector<float> tab[2]; int curT = 0; float xf = 1; double ph = 0; float f0 = 220, f0t = 220, amp = 0, ampT = 0, fold = 0;
    void prepare (float s) override { Engine::prepare (s); tab[0].assign (TN + 1, 0); tab[1].assign (TN + 1, 0); }
    void setControl (const Control& c, float character) override
    {
        f0t = c.f0; ampT = dbToGain (c.loud + 6) * c.gate; fold = character;
        auto& t = tab[1 - curT];
        std::fill (t.begin(), t.end(), 0.0f);
        const int K = std::min (kHarm, (int) (sr * 0.45f / std::max (30.0f, c.f0)));
        for (int k = 0; k < K; ++k)
        {
            const float a = c.harm[k] * dbToGain ((envAt (c, c.f0 * (k + 1), sr) - envAt (c, c.f0, sr)) * 0.3f);
            if (a < 1e-4f) continue;
            for (int i = 0; i < TN; ++i) t[(size_t) i] += a * std::sin (kTwoPi * (k + 1) * i / TN + 0.3f * k * k);
        }
        float mx = 1e-6f; for (float v : t) mx = std::max (mx, std::abs (v));
        for (auto& v : t) v /= mx; t[TN] = t[0];
        curT = 1 - curT; xf = 0;
    }
    float read (const std::vector<float>& t, double p) const { const double x = p * TN; const int i = (int) x; const float f = (float) (x - i); return t[(size_t) i] + (t[(size_t) i + 1] - t[(size_t) i]) * f; }
    void render (float* L, float* R, int n) override
    {
        const float sm = 1 - std::exp (-1.0f / (0.01f * sr)), xs = 1.0f / (0.01f * sr);
        for (int i = 0; i < n; ++i)
        {
            f0 += (f0t - f0) * sm; amp += (ampT - amp) * sm; xf = std::min (1.0f, xf + xs);
            ph += f0 / sr; if (ph >= 1) ph -= 1;
            float y = read (tab[curT], ph) * xf + read (tab[1 - curT], ph) * (1 - xf);
            if (fold > 0.01f) { const float g = 1 + 4 * fold; y = std::sin (y * g * (float) M_PI * 0.5f); }
            y *= amp * 0.5f;
            L[i] += y; R[i] += y;
        }
    }
};

// ---------------------------------------------------------------------------------------------------------------
/** openprocess / Oval: corpus fragments stuck in micro-loops like a skipping CD, plus dust */
struct TapeEngine : Engine
{
    Corpus* corpus = nullptr; Rand rnd; double pos = 0, loopStart = 0; int loopLen = 2400, loopLeft = 0, repeats = 0; float amp = 0, skip = 0.5f, dust = 0, gain = 0;
    Control last; float timbre[16] {};
    void setControl (const Control& c, float character) override { last = c; amp = dbToGain (c.loud + 9) * c.gate; skip = character; dust = std::clamp (c.flux / 6, 0.0f, 1.0f); melCepstrum (c.mel, timbre); }
    void render (float* L, float* R, int n) override
    {
        if (! corpus || corpus->units.empty()) return;
        for (int i = 0; i < n; ++i)
        {
            if (loopLeft <= 0)
            {
                if (repeats > 0) { --repeats; pos = loopStart; loopLeft = loopLen; }
                else
                {
                    // pick a unit near the current timbre
                    int best = -1; float bd = 1e30f;
                    for (int k = 0; k < 64 && ! corpus->units.empty(); ++k)
                    {
                        const int u = std::min ((int) corpus->units.size() - 1, (int) (rnd.uni() * corpus->units.size()));
                        if (! corpus->valid (corpus->units[(size_t) u])) continue;
                        const float d = unitDistance (corpus->units[(size_t) u], last, timbre, Space::Timbre);
                        if (d < bd) { bd = d; best = u; }
                    }
                    if (best < 0) { loopLeft = 480; continue; }
                    const Unit& un = corpus->units[(size_t) best];
                    loopStart = (double) un.start + rnd.uni() * un.len * 0.5;
                    loopLen = (int) ((0.01f + 0.07f * rnd.uni()) * sr);
                    repeats = rnd.uni() < skip ? 1 + (int) (rnd.uni() * 12 * skip) : 0;
                    pos = loopStart; loopLeft = loopLen * (repeats > 0 ? 1 : 4);
                    gain = amp;
                }
            }
            const float edge = std::min (1.0f, std::min ((float) (loopLen - loopLeft), (float) loopLeft) / 48.0f);
            float s = corpus->at (pos) * gain * (repeats > 0 ? std::max (0.3f, edge) : 1.0f);
            if (rnd.uni() < dust * 0.0008f) s += (rnd.uni() < 0.5f ? 0.3f : -0.3f) * amp;
            pos += 1; --loopLeft;
            L[i] += s; R[i] += s;
        }
    }
};

// ===============================================================================================================
// 1.1: seven more engines, each a whole model of its own, still driven by the network's decoded Control every hop.

/** a sine table for the engines that run many oscillators (4096 points, linear interpolation: −100 dB) */
struct SineTable
{
    static constexpr int N = 4096;
    std::array<float, N + 1> t {};
    SineTable() { for (int i = 0; i <= N; ++i) t[(size_t) i] = (float) std::sin (2.0 * M_PI * i / N); }
    float operator() (double phase01) const
    {
        const double x = (phase01 - std::floor (phase01)) * N; const int i = (int) x; const float f = (float) (x - i);
        return t[(size_t) i] + (t[(size_t) i + 1] - t[(size_t) i]) * f;
    }
    static const SineTable& get() { static const SineTable s; return s; }
};

/** the strongest peaks of the decoded envelope between lo and hi (Hz), strongest first */
inline int envelopePeaks (const Control& c, float sr, float lo, float hi, float* hz, float* db, int maxN)
{
    struct Pk { float hz, db; };
    Pk pk[128]; int np = 0;
    float prev2 = -300, prev = -300, prevHz = 0;
    const int steps = 360;
    for (int i = 0; i < steps && np < 128; ++i)
    {
        const float f = lo * std::pow (hi / lo, i / (float) (steps - 1)), d = envAt (c, f, sr);
        if (i > 1 && prev > prev2 && prev >= d) pk[np++] = { prevHz, prev };
        prev2 = prev; prev = d; prevHz = f;
    }
    std::sort (pk, pk + np, [] (const Pk& a, const Pk& b) { return a.db > b.db; });
    const int n = std::min (np, maxN);
    for (int k = 0; k < n; ++k) { hz[k] = pk[k].hz; db[k] = pk[k].db; }
    return n;
}

// ---------------------------------------------------------------------------------------------------------------
/** modal synthesis (after Mutable Instruments' Rings and the modal tradition): 40 resonant modes, each a complex
    one-pole (a decaying phasor), tuned to the decoded spectral peaks plus a partial series that `character` bends
    from a string's (k) to a free bar's / bell's (inharmonic). Struck by onsets, stirred by the decoded noise. */
struct ModalEngine : Engine
{
    static constexpr int M = 40;
    float fr[M] {}, frT[M] {}, g[M] {}, gT[M] {}, pan[M] {}; float re[M] {}, im[M] {}, cr[M] {}, ci[M] {}, rad[M] {};
    float t60 = 1.5f, strike = 0, stir = 0, stirT = 0; bool onset = false; Rand rnd; SVF exLp;
    void prepare (float s) override
    {
        Engine::prepare (s); exLp.set (3000, 0.7f, s);
        for (int m = 0; m < M; ++m) { fr[m] = frT[m] = 100.0f * (m + 1); pan[m] = (m % 2 ? 1 : -1) * (0.2f + 0.6f * rnd.uni()); re[m] = im[m] = 0; }
    }
    void setControl (const Control& c, float character) override
    {
        float phz[16], pdb[16];
        const int np = envelopePeaks (c, sr, 60, std::min (12000.0f, sr * 0.42f), phz, pdb, 16);
        float mx = -300; for (int k = 0; k < np; ++k) mx = std::max (mx, pdb[k]);
        // free-free bar ratios (Rayleigh): the inharmonic end of the knob
        static const float bar[] = { 1.0f, 2.756f, 5.404f, 8.933f, 13.34f, 18.64f, 24.81f, 31.87f, 39.81f, 48.63f, 58.33f, 68.91f };
        const float base = std::clamp (c.f0 > 30 ? c.f0 : 110.0f, 40.0f, 1500.0f);
        for (int m = 0; m < M; ++m)
        {
            float hz, db;
            if (m < np && m < 16) { hz = phz[m]; db = pdb[m] - mx; }
            else
            {
                const int k = m - std::min (np, 16);
                const float harm = (float) (k + 1), inh = k < 12 ? bar[k] : bar[11] + (k - 11) * 10.7f;
                hz = base * (harm + (inh - harm) * character);
                db = envAt (c, hz, sr) - std::max (mx, envAt (c, base, sr)) - 3.0f * k * (1 - character * 0.5f);
            }
            frT[m] = std::clamp (hz, 30.0f, sr * 0.45f);
            gT[m] = dbToGain (std::max (-80.0f, db)) * (m < np ? 1.0f : 0.6f);
        }
        // decay: longer for tonal, steady sound; character rings longer (bells)
        t60 = std::clamp (0.25f + 3.5f * c.voicing * (1 - c.flatness) + 4.0f * character, 0.15f, 8.0f);
        if (c.onset) { onset = true; strike = dbToGain (c.loud + 12) * c.gate; }
        stirT = dbToGain (c.loud - 2) * c.gate * (0.15f + 0.6f * std::clamp (c.flatness * 2, 0.0f, 1.0f));
    }
    void render (float* L, float* R, int n) override
    {
        const float sm = 1 - std::exp (-1.0f / (0.02f * sr));
        for (int m = 0; m < M; ++m)
        {
            fr[m] += (frT[m] - fr[m]) * std::min (1.0f, sm * n);
            const float w = kTwoPi * fr[m] / sr;
            // higher modes die faster (as in real bodies): T60 falls with frequency
            const float t = t60 / (1 + fr[m] / 2500.0f);
            rad[m] = std::exp (-6.9078f / (t * sr));
            cr[m] = rad[m] * std::cos (w); ci[m] = rad[m] * std::sin (w);
        }
        float nrm[M]; for (int m = 0; m < M; ++m) nrm[m] = std::sqrt (std::max (1e-6f, 1 - rad[m] * rad[m]));
        for (int i = 0; i < n; ++i)
        {
            stir += (stirT - stir) * sm;
            // two excitations: a strike (an impulse, full strength into every mode) and a stir of filtered noise
            // (normalised per mode by its bandwidth, so long-ringing modes don't pile up)
            const float nz = exLp.lp (rnd.bi()) * stir * 0.5f;
            float imp = 0; if (onset) { imp = strike * 0.35f; onset = false; }
            float l = 0, r = 0;
            for (int m = 0; m < M; ++m)
            {
                g[m] += (gT[m] - g[m]) * sm;
                // y = r e^{iw} y + x  (a stable decaying phasor)
                const float x = (imp + nz * nrm[m]) * g[m];
                const float nr = re[m] * cr[m] - im[m] * ci[m] + x;
                const float ni = re[m] * ci[m] + im[m] * cr[m];
                re[m] = nr; im[m] = ni;
                l += ni * (1 - pan[m]); r += ni * (1 + pan[m]);
            }
            L[i] += l * 0.5f; R[i] += r * 0.5f;
        }
        for (int m = 0; m < M; ++m) if (! std::isfinite (re[m]) || ! std::isfinite (im[m])) re[m] = im[m] = 0;
    }
};

// ---------------------------------------------------------------------------------------------------------------
/** a struck membrane: a 2-D finite-difference wave equation on a 14 x 14 grid with clamped edges (after Bilbao),
    run at the rate that puts its fundamental (1,1) mode on the decoded pitch (the scheme's own dispersion, so it is
    exact), with tension modulation (a hard strike bends the pitch up from there and it glides back, like a tom),
    struck on onsets at a point the latent chooses and kept stirred (brushed) by the loudness between strikes. Two
    pickups each sum a pair of points on the nodal lines of the (1,5) / (5,1) modes and opposite in every mode with
    m + n odd, so the fundamental leads; the inharmonic overtones (2.2, 3.1 x ...) colour the attack and, with a
    frequency-dependent loss, die first. */
struct MembraneEngine : Engine
{
    static constexpr int G = 14;
    static constexpr float kBaseC2 = 0.3f;   // the skin's resting tension (Courant number squared; 0.5 is the stability limit)
    float u0[G + 2][G + 2] {}, u1[G + 2][G + 2] {}, u2[G + 2][G + 2] {};
    double sub = 0; float c2 = kBaseC2, loss = 0.0005f, hfLoss = 0, fundLoss = 0.0005f, f0 = 110, strikeX = 0.3f, strikeY = 0.4f, bend = 0;
    float prevOutL = 0, prevOutR = 0, curOutL = 0, curOutR = 0, meshRate = 3000; bool hit = false; float hitAmp = 0;
    Rand rnd; SVF lpL, lpR; float stir = 0, stirT = 0, rub = 0, rubT = 0, brushK = 0.1f, brushHK = 0.03f, brush1 = 0, brush2 = 0, brush3 = 0, bendK = 0.999f, rubW = 0.2f; double rubPh = 0;
    void prepare (float s) override { Engine::prepare (s); lpL.set (s * 0.2f, 0.7f, s); lpR.set (s * 0.2f, 0.7f, s); }
    /** the (1,1) mode's frequency per mesh step (radians) at Courant number squared cc: the scheme's dispersion,
        sin² (ω/2) = cc (sin² (πx/2(G+1)) + sin² (πy/2(G+1))) */
    static float mode11 (float cc) { static const float s = std::sin ((float) M_PI / (2 * (G + 1))); return 2 * std::asin (std::min (1.0f, std::sqrt (2 * cc) * s)); }
    void setControl (const Control& c, float character) override
    {
        f0 = std::clamp (c.f0 > 30 ? c.f0 : f0, 40.0f, 1600.0f);
        // the mesh rate that tunes the (1,1) mode to f0 at the resting tension; past the sample rate the tension rises instead
        const float want = kTwoPi * f0 / mode11 (kBaseC2);
        meshRate = std::min (want, sr);
        if (want <= sr) c2 = kBaseC2;
        else { static const float s = std::sin ((float) M_PI / (2 * (G + 1))); const float h = std::sin ((float) M_PI * f0 / sr) / s; c2 = std::min (0.49f, 0.5f * h * h); }
        // sustain: T60 from a quarter second (character 0) to two and a half; voiced input rings longer
        const float t60 = (0.25f + 2.25f * character) * (0.7f + 0.6f * std::clamp (c.voicing, 0.0f, 1.0f));
        // frequency-dependent loss (Bilbao's sigma1 term): the first overtone (1,3) dies four times faster than the
        // fundamental, so a strike opens bright and settles onto f0. Per-mode damping is loss + hfLoss * kappa / 2,
        // kappa the mode's Laplacian eigenvalue; kept inside the scheme's stability bound c2 + 2 sigma1 <= 1/2
        {
            static const float k11 = 8 * std::pow (std::sin ((float) M_PI / (2 * (G + 1))), 2.0f);
            static const float k13 = 4 * (std::pow (std::sin ((float) M_PI / (2 * (G + 1))), 2.0f) + std::pow (std::sin (3 * (float) M_PI / (2 * (G + 1))), 2.0f));
            const float sf = 6.91f / (t60 * meshRate), sB = 3 * sf / (k13 - k11);
            hfLoss = std::min (2 * sB, 0.45f * (0.5f - std::min (0.49f, c2 * 1.12f)));
            loss = std::clamp (sf - 0.5f * hfLoss * k11, 1e-6f, 0.05f);
            fundLoss = loss + 0.5f * hfLoss * k11;   // what the fundamental loses per step
        }
        bendK = std::exp (-1.0f / (0.06f * meshRate));   // the bend glides back to f0 over about 60 ms, whatever the sustain
        brushK = 1 - std::exp (-1.3f * mode11 (c2));        // the brush noise: band-passed around the fundamental
        brushHK = 1 - std::exp (-0.4f * mode11 (c2));       // (no slow push: a quasi-static bulge would blur the pitch)
        strikeX = 0.2f + 0.6f * (0.5f + 0.5f * std::tanh (c.z[0])); strikeY = 0.2f + 0.6f * (0.5f + 0.5f * std::tanh (c.z[1]));
        if (c.onset) { hit = true; hitAmp = dbToGain (c.loud + 10) * c.gate; }
        // between strikes the skin is rubbed (a friction drum, like a cuica: stick-slip at its own fundamental) under
        // tonal input and brushed (band-passed noise) under noisy input, by the loudness, at two points on the (1,3) /
        // (3,1) nodal lines and opposite in every m + n odd mode (so the overtones the pickups hear are not fed); scaled
        // so the ringing level does not depend on the sustain or the mesh rate (a drive at resonance rings ~ 1 / loss,
        // noise ~ 1 / sqrt (loss))
        // (noisy: flat and unvoiced; a voiced input with some breath in it is still rubbed)
        const float noisy = std::clamp (c.flatness * 3, 0.0f, 1.0f) * (1 - 0.8f * std::clamp (c.voicing, 0.0f, 1.0f)), drive = dbToGain (c.loud - 6) * c.gate;
        rubW = kTwoPi * f0 / meshRate;
        rubT = drive * (1 - noisy) * 2 * fundLoss * mode11 (c2) * 1.5f;
        stirT = drive * (0.15f + 0.85f * noisy) * std::sqrt (fundLoss) * 2.5f;
        const float cut = std::min ({ meshRate * 0.45f, sr * 0.45f, f0 * 8 });
        lpL.set (cut, 0.7f, sr); lpR.set (cut, 0.7f, sr);
    }
    void step()
    {
        // tension modulation: a hard strike stretches the skin and raises the wave speed (up to about a semitone on the
        // hardest hit), gliding back to f0
        const float cc = std::min (0.49f, c2 * (1 + 0.12f * bend));
        bend *= bendK;
        const float a = 1 - loss, b = 1 / (1 + loss), s1 = hfLoss;
        for (int x = 1; x <= G; ++x)
            for (int y = 1; y <= G; ++y)
            {
                const float lap = u1[x + 1][y] + u1[x - 1][y] + u1[x][y + 1] + u1[x][y - 1] - 4 * u1[x][y];
                const float lap2 = u2[x + 1][y] + u2[x - 1][y] + u2[x][y + 1] + u2[x][y - 1] - 4 * u2[x][y];
                float v = (2 * u1[x][y] - a * u2[x][y] + cc * lap + s1 * (lap - lap2)) * b;
                if (! std::isfinite (v)) v = 0;
                u0[x][y] = v;
            }
        std::memcpy (u2, u1, sizeof (u1)); std::memcpy (u1, u0, sizeof (u0));
    }
    void render (float* L, float* R, int n) override
    {
        const double inc = meshRate / sr;
        const int cx = 1 + (int) (strikeX * (G - 1)), cy = 1 + (int) (strikeY * (G - 1));
        for (int i = 0; i < n; ++i)
        {
            stir += (stirT - stir) * 0.001f; rub += (rubT - rub) * 0.001f;
            sub += inc;
            while (sub >= 1)
            {
                sub -= 1;
                if (hit)
                {
                    // a raised-cosine strike (a felt mallet), 5 x 5 cells around the latent's point
                    static const float wt[5] = { 0.25f, 0.75f, 1.0f, 0.75f, 0.25f };
                    for (int dx = -2; dx <= 2; ++dx) for (int dy = -2; dy <= 2; ++dy)
                    {
                        const int x = cx + dx, y = cy + dy;
                        if (x >= 1 && x <= G && y >= 1 && y <= G) u1[x][y] += hitAmp * wt[dx + 2] * wt[dy + 2] * 0.4f;
                    }
                    bend = std::min (1.0f, std::max (bend, hitAmp));
                    hit = false;
                }
                brush1 += brushK * (rnd.bi() - brush1); brush2 += brushK * (brush1 - brush2); brush3 += brushHK * (brush2 - brush3);
                float drv = 0;
                if (stir > 1e-7f) drv += stir * (brush2 - brush3);
                if (rub > 1e-9f) { rubPh += rubW; if (rubPh > kTwoPi) rubPh -= kTwoPi; drv += rub * (float) std::sin (rubPh); }
                if (drv != 0) { u1[5][5] += 0.5f * drv; u1[10][10] += 0.5f * drv; }
                step();
                prevOutL = curOutL; prevOutR = curOutR;
                curOutL = u1[6][6] + u1[9][9];
                curOutR = u1[6][9] + u1[9][6];
            }
            const float f = (float) sub;
            const float l = lpL.lp (prevOutL + (curOutL - prevOutL) * f), r = lpR.lp (prevOutR + (curOutR - prevOutR) * f);
            L[i] += l * 1.2f; R[i] += r * 1.2f;
        }
    }
};

// ---------------------------------------------------------------------------------------------------------------
/** four-operator FM (Chowning): the modulators' ratios are the decoded harmonic distribution's strongest
    harmonics, their indices follow brightness and noisiness, op 4 feeds back on itself. `character` moves the
    algorithm from a stack (4→3→2→1) to two parallel pairs and opens the feedback. Indices are held under
    Carson's rule so the sidebands stay below Nyquist. */
struct FMEngine : Engine
{
    double ph[4] {}; float ratio[4] { 1, 1, 2, 3 }, ratioT[4] { 1, 1, 2, 3 }, idx[4] {}, idxT[4] {}, f0 = 220, f0T = 220;
    float amp = 0, ampT = 0, fb = 0, fbT = 0, algo = 0, prev4 = 0, prev4b = 0, detune = 1.003f;
    void setControl (const Control& c, float character) override
    {
        f0T = std::clamp (c.f0 > 30 ? c.f0 : f0T, 30.0f, 4000.0f);
        int best[3] = { 1, 2, 3 }; float bv[3] = { -1, -1, -1 };
        for (int k = 1; k < 16; ++k)
        {
            const float v = c.harm[k];
            if (v > bv[0]) { bv[2] = bv[1]; best[2] = best[1]; bv[1] = bv[0]; best[1] = best[0]; bv[0] = v; best[0] = k; }
            else if (v > bv[1]) { bv[2] = bv[1]; best[2] = best[1]; bv[1] = v; best[1] = k; }
            else if (v > bv[2]) { bv[2] = v; best[2] = k; }
        }
        ratioT[0] = 1; ratioT[1] = (float) (best[0] + 1) * 0.5f; ratioT[2] = (float) (best[1] + 1); ratioT[3] = (float) (best[2] + 1) * 0.5f;
        const float bright = std::clamp ((c.centroid / std::max (60.0f, f0T)) / 8.0f, 0.0f, 1.0f);
        const float noisy = std::clamp (c.flatness * 3, 0.0f, 1.0f);
        const float carson = std::max (0.0f, (sr * 0.45f) / (2 * f0T * std::max (1.0f, ratioT[1])) - 1);   // B = 2(I+1)fm < Nyquist
        idxT[1] = std::min (carson, 0.5f + 4.0f * bright);
        idxT[2] = std::min (carson, 0.3f + 3.0f * bright * (1 - character * 0.5f));
        idxT[3] = std::min (carson, 0.2f + 2.5f * noisy + 2 * character);
        fbT = 0.1f + 0.9f * character * (0.4f + 0.6f * noisy);
        algo = character;
        ampT = dbToGain (c.loud + 6) * c.gate;
    }
    void render (float* L, float* R, int n) override
    {
        const auto& S = SineTable::get();
        const float sm = 1 - std::exp (-1.0f / (0.01f * sr));
        for (int i = 0; i < n; ++i)
        {
            f0 += (f0T - f0) * sm; amp += (ampT - amp) * sm; fb += (fbT - fb) * sm;
            for (int k = 0; k < 4; ++k) { ratio[k] += (ratioT[k] - ratio[k]) * sm * 0.2f; idx[k] += (idxT[k] - idx[k]) * sm; }
            for (int k = 0; k < 4; ++k) { ph[k] += f0 * ratio[k] / sr; if (ph[k] >= 1) ph[k] -= std::floor (ph[k]); }
            // op 4 with feedback (averaged over two samples: the Yamaha anti-hunting trick)
            const float o4 = S (ph[3] + fb * 0.5f * (prev4 + prev4b) * 0.25f);
            prev4b = prev4; prev4 = o4;
            const float o3 = S (ph[2] + idx[3] * o4 * (1 - algo) * 0.159f);
            const float o2 = S (ph[1] + idx[2] * o3 * 0.159f);
            // stack: 4→3→2→1; pair: (2→1) + (4→3 as a second carrier)
            const float c1 = S (ph[0] + idx[1] * o2 * 0.159f + idx[3] * o4 * algo * 0.159f);
            const float c2 = S (ph[2] * detune + idx[3] * o4 * 0.159f);
            const float y = (c1 * (1 - 0.4f * algo) + c2 * 0.4f * algo) * amp * 0.5f;
            L[i] += y * (1 - 0.15f * algo); R[i] += y * (1 + 0.15f * algo) * (1 - 0.3f * algo) + c2 * 0.3f * algo * amp * 0.5f;
        }
    }
};

// ---------------------------------------------------------------------------------------------------------------
/** a bowed string: two digital waveguides either side of the bow, joined by a friction (bow) table, after
    McIntyre, Schumacher & Woodhouse and Smith (as in the STK's Bowed), into three body resonances. Bow velocity is
    the decoded loudness, bow pressure the noisiness and `character`, bow position the latent. */
struct BowedEngine : Engine
{
    struct Delay { std::vector<float> b; int w = 0; float len = 100;
        void prepare (int n) { b.assign ((size_t) n, 0); w = 0; }
        float read() const { const float p = (float) w - len; float fp = std::floor (p); const float f = p - fp; int i = (int) fp; const int N = (int) b.size(); i = ((i % N) + N) % N; return b[(size_t) i] * (1 - f) + b[(size_t) ((i + 1) % N)] * f; }
        void write (float x) { b[(size_t) w] = x; w = (w + 1) % (int) b.size(); } };
    static constexpr float kMaxBow = 0.2f;
    Delay neck, bridge; float lp = 0, f0 = 220, f0T = 220, vel = 0, velT = 0, gain = 1, gainT = 1, slope = 3, beta = 0.13f, out = 0, dc = 0;
    SVF body[3]; float bodyG[3] { 1.0f, 0.7f, 0.45f };
    void prepare (float s) override
    {
        Engine::prepare (s); neck.prepare ((int) (s / 20) + 8); bridge.prepare ((int) (s / 20) + 8);
        const float bf[3] = { 280, 460, 1100 }; for (int k = 0; k < 3; ++k) body[k].set (bf[k], 2.5f, s);
    }
    void setControl (const Control& c, float character) override
    {
        f0T = std::clamp (c.f0 > 30 ? c.f0 : f0T, 40.0f, 2000.0f);
        // the bow's speed follows the loudness only up to what keeps the string in Helmholtz motion on its fundamental
        // (a faster bow at the same pressure breaks into the octave or the twelfth); louder than that is output gain
        const float drive = std::clamp (dbToGain (c.loud + 14) * c.gate, 0.0f, 0.95f) * (c.voicing > 0.2f || c.loud > -40 ? 1.0f : 0.3f);
        velT = std::min (drive, kMaxBow); gainT = velT > 1e-6f ? drive / velT : 1.0f;
        slope = 5.0f - 3.0f * std::clamp (c.flatness * 2 + character * 0.5f, 0.0f, 1.0f);      // lower = more pressure, more scratch
        beta = 0.08f + 0.12f * (0.5f + 0.5f * std::tanh (c.z[2]));
    }
    static float bowTable (float x, float slope) { float s = std::abs ((x + 0.001f) * slope) + 0.75f; s = std::pow (s, -4.0f); return std::min (1.0f, s); }
    void render (float* L, float* R, int n) override
    {
        const float sm = 1 - std::exp (-1.0f / (0.02f * sr));
        for (int i = 0; i < n; ++i)
        {
            f0 += (f0T - f0) * sm; vel += (velT - vel) * sm; gain += (gainT - gain) * sm;
            // string losses lighter for higher notes (a short string still has to sustain the Helmholtz motion);
            // the loop is shortened by the loss filter's delay at low frequencies, a / (1 - a)
            const float la = std::clamp (0.75f - 0.22f * std::log2 (std::max (1.0f, f0 / 220.0f)), 0.12f, 0.75f);
            const float total = std::max (6.0f, sr / f0 - la / (1 - la) + 0.1f);   // (+0.1: measured, tests/EngineCheck)
            bridge.len = std::max (2.0f, total * beta); neck.len = std::max (2.0f, total - bridge.len);
            const float nutRefl = -neck.read();
            lp = la * lp + (1 - la) * bridge.read();                  // string losses
            const float bridgeRefl = -lp * 0.995f;
            const float stringVel = bridgeRefl + nutRefl;
            const float dv = vel * 0.5f - stringVel;
            const float newVel = dv * bowTable (dv, slope);
            neck.write (bridgeRefl + newVel);
            bridge.write (nutRefl + newVel);
            float y = 0; const float x = bridge.read();
            for (int k = 0; k < 3; ++k) y += bodyG[k] * body[k].bp (x);
            y += 0.3f * x;
            dc += 0.0005f * (y - dc); y -= dc;
            if (! std::isfinite (y)) { y = 0; neck.prepare ((int) neck.b.size()); bridge.prepare ((int) bridge.b.size()); lp = 0; }
            L[i] += y * 0.8f * gain; R[i] += y * 0.8f * gain;
        }
    }
};

// ---------------------------------------------------------------------------------------------------------------
/** scanned synthesis (Verplank, Mathews & Shaw): a ring of 64 masses on springs, each pushed by one band of the
    decoded mel envelope, moving at haptic rates; the ring's shape is read as a wavetable at the decoded pitch. The
    network's spectrum shapes a physical object, and the object's slow motion is the timbre. `character` softens
    the springs and lowers the damping (more motion, more ringing). */
struct ScannedEngine : Engine
{
    static constexpr int K = kMel, TN = 1024;
    float x[K] {}, v[K] {}, force[K] {}; std::vector<float> tbl[2]; int cur = 0; float xf = 1; double ph = 0;
    float f0 = 220, f0T = 220, amp = 0, ampT = 0, k1 = 0.2f, k0 = 0.02f, damp = 0.05f, dc = 0;
    void prepare (float s) override
    {
        Engine::prepare (s); for (int i = 0; i < K; ++i) { x[i] = 0.3f * std::sin (kTwoPi * i / K); v[i] = 0; }
        tbl[0].assign (TN + 1, 0.0f); tbl[1].assign (TN + 1, 0.0f);
    }
    void setControl (const Control& c, float character) override
    {
        f0T = std::clamp (c.f0 > 30 ? c.f0 : f0T, 30.0f, 3000.0f);
        ampT = dbToGain (c.loud + 6) * c.gate;
        float mx = -300; for (int i = 0; i < K; ++i) mx = std::max (mx, c.mel[i]);
        for (int i = 0; i < K; ++i) force[i] = dbToGain ((c.mel[i] - mx) * 0.5f) * (i % 2 ? -1.0f : 1.0f);
        k1 = 0.35f - 0.27f * character; k0 = 0.03f; damp = 0.08f - 0.06f * character;
        // advance the ring: 10 haptic steps per hop (1 kHz)
        for (int s = 0; s < 10; ++s)
        {
            float nx[K];
            for (int i = 0; i < K; ++i)
            {
                const float l = x[(i + K - 1) % K], r = x[(i + 1) % K];
                const float a = k1 * (l + r - 2 * x[i]) - k0 * x[i] - damp * v[i] + 0.02f * force[i];
                v[i] += a; nx[i] = x[i] + v[i];
            }
            for (int i = 0; i < K; ++i) x[i] = std::isfinite (nx[i]) ? std::clamp (nx[i], -4.0f, 4.0f) : 0.0f;
        }
        // its shape as a band-limited table: the ring's harmonics (a 64-point DFT), only those under 0.45 fs at the
        // pitch it will play (no aliasing), summed into 1024 points
        const int kmax = std::clamp ((int) (0.45f * sr / std::max (f0T, 1.0f)), 1, K / 2);
        float ca[K / 2 + 1] {}, cb[K / 2 + 1] {};
        for (int k = 1; k <= kmax; ++k)
            for (int i = 0; i < K; ++i) { const float w = kTwoPi * k * i / K; ca[k] += x[i] * std::cos (w); cb[k] += x[i] * std::sin (w); }
        auto& t = tbl[1 - cur];
        const auto& S = SineTable::get();
        float pk = 1e-6f;
        for (int j = 0; j < TN; ++j)
        {
            float y = 0;
            for (int k = 1; k <= kmax; ++k) { const double p = (double) k * j / TN; y += ca[k] * S (p + 0.25) + cb[k] * S (p); }
            t[(size_t) j] = y; pk = std::max (pk, std::abs (y));
        }
        for (int j = 0; j < TN; ++j) t[(size_t) j] /= pk;
        t[TN] = t[0];
        cur = 1 - cur; xf = 0;
    }
    float read (const std::vector<float>& t, double p) const { const double q = p * TN; const int i = (int) q; const float f = (float) (q - i); return t[(size_t) i] + (t[(size_t) i + 1] - t[(size_t) i]) * f; }
    void render (float* L, float* R, int n) override
    {
        const float sm = 1 - std::exp (-1.0f / (0.01f * sr)), xs = 1.0f / (0.01f * sr);
        for (int i = 0; i < n; ++i)
        {
            f0 += (f0T - f0) * sm; amp += (ampT - amp) * sm; xf = std::min (1.0f, xf + xs);
            ph += f0 / sr; if (ph >= 1) ph -= 1;
            const float y = read (tbl[cur], ph) * xf + read (tbl[1 - cur], ph) * (1 - xf);
            dc += 0.001f * (y - dc);
            const float o = (y - dc) * amp * 0.45f;
            L[i] += o; R[i] += o;
        }
    }
};

// ---------------------------------------------------------------------------------------------------------------
/** pulsar synthesis (Curtis Roads): a train of pulsarets at the decoded pitch, each a Hann-windowed sinusoid at a
    formant of the decoded envelope, lasting a duty fraction of the period; two formant channels, left and right.
    Noisiness masks pulsars at random (stochastic masking); `character` shortens the duty and spreads the formants. */
struct PulsarEngine : Engine
{
    double ph = 0; float f0 = 110, f0T = 110, fmt[2] { 600, 1400 }, fmtT[2] { 600, 1400 }, duty = 0.5f, amp = 0, ampT = 0, mask = 0;
    bool on = true; Rand rnd;
    void setControl (const Control& c, float character) override
    {
        f0T = std::clamp (c.f0 > 30 ? c.f0 : f0T, 8.0f, 1200.0f);
        float hz[2], db[2];
        const int np = envelopePeaks (c, sr, 250, std::min (8000.0f, sr * 0.4f), hz, db, 2);
        fmtT[0] = np > 0 ? hz[0] : 700; fmtT[1] = np > 1 ? hz[1] * (1 + 0.5f * character) : 1500;
        for (auto& f : fmtT) f = std::clamp (f, f0T * 1.0f, sr * 0.4f);
        duty = std::clamp (0.9f - 0.75f * character, 0.08f, 0.95f);
        mask = std::clamp (c.flatness * 2.5f, 0.0f, 0.85f);
        ampT = dbToGain (c.loud + 8) * c.gate;
    }
    void render (float* L, float* R, int n) override
    {
        const auto& S = SineTable::get();
        const float sm = 1 - std::exp (-1.0f / (0.01f * sr));
        for (int i = 0; i < n; ++i)
        {
            f0 += (f0T - f0) * sm; amp += (ampT - amp) * sm; for (int k = 0; k < 2; ++k) fmt[k] += (fmtT[k] - fmt[k]) * sm;
            const double prev = ph; ph += f0 / sr;
            if (ph >= 1) { ph -= 1; on = rnd.uni() >= mask; }
            (void) prev;
            float l = 0, r = 0;
            if (on && ph < duty)
            {
                const float u = (float) (ph / duty);                         // 0..1 through the pulsaret
                const float w = 0.5f - 0.5f * std::cos (kTwoPi * u);
                // the pulsaret's own phase: formant cycles since it began (so every pulsaret starts at zero phase)
                const double t = ph / f0;                                    // seconds into the period
                l = w * S (t * fmt[0]); r = w * S (t * fmt[1]);
            }
            L[i] += (0.8f * l + 0.2f * r) * amp * 0.6f; R[i] += (0.2f * l + 0.8f * r) * amp * 0.6f;
        }
    }
};

// ---------------------------------------------------------------------------------------------------------------
/** a swarm (after Reynolds' boids and Blackwell's swarm music): 48 partials fly in log-frequency, each drawn up the
    slope of the decoded spectral envelope toward its peaks, kept apart from its neighbours, aligning with their
    motion; loudness = the envelope where they are. `character` is the turbulence (how freely they wander). */
struct SwarmEngine : Engine
{
    static constexpr int B = 48;
    float pos[B] {}, vel[B] {}, amp[B] {}, ampT[B] {}, pan[B] {}; double ph[B] {}; Rand rnd; float level = 0, levelT = 0;
    float lo = 0, hi = 0;
    void prepare (float s) override
    {
        Engine::prepare (s); lo = std::log2 (60.0f); hi = std::log2 (std::min (12000.0f, s * 0.42f));
        for (int b = 0; b < B; ++b) { pos[b] = lo + (hi - lo) * (b + 0.5f) / B; vel[b] = 0; pan[b] = rnd.bi() * 0.8f; }
    }
    void setControl (const Control& c, float character) override
    {
        levelT = dbToGain (c.loud + 6) * c.gate;
        float mx = -300; for (int i = 0; i < kMel; ++i) mx = std::max (mx, c.mel[i]);
        std::array<float, B> order; for (int b = 0; b < B; ++b) order[(size_t) b] = pos[b];
        for (int b = 0; b < B; ++b)
        {
            const float hz = std::exp2 (pos[b]);
            // cohesion: up the envelope's slope (a finite difference over a third of an octave)
            const float d = (envAt (c, std::exp2 (pos[b] + 0.15f), sr) - envAt (c, std::exp2 (pos[b] - 0.15f), sr)) / 0.3f;
            float acc = 0.0025f * std::clamp (d, -30.0f, 30.0f);
            // separation and alignment with the nearest neighbours
            for (int o = 0; o < B; ++o)
            {
                if (o == b) continue;
                const float dx = pos[b] - pos[o];
                if (std::abs (dx) < 0.12f) { acc += 0.004f * (dx > 0 ? 1 : -1) * (0.12f - std::abs (dx)) / 0.12f; acc += 0.02f * (vel[o] - vel[b]) / B; }
            }
            acc += character * 0.03f * rnd.bi();
            vel[b] = std::clamp ((vel[b] + acc) * 0.9f, -0.2f, 0.2f);
            pos[b] = std::clamp (pos[b] + vel[b], lo, hi);
            ampT[b] = dbToGain ((envAt (c, hz, sr) - mx) * 0.8f) / B * 6;
        }
    }
    void render (float* L, float* R, int n) override
    {
        const auto& S = SineTable::get();
        const float sm = 1 - std::exp (-1.0f / (0.02f * sr));
        float hz[B]; for (int b = 0; b < B; ++b) hz[b] = std::exp2 (pos[b]);
        for (int i = 0; i < n; ++i)
        {
            level += (levelT - level) * sm;
            float l = 0, r = 0;
            for (int b = 0; b < B; ++b)
            {
                amp[b] += (ampT[b] - amp[b]) * sm;
                ph[b] += hz[b] / sr; if (ph[b] >= 1) ph[b] -= 1;
                const float y = amp[b] * S (ph[b]);
                l += y * (1 - pan[b]); r += y * (1 + pan[b]);
            }
            L[i] += l * level; R[i] += r * level;
        }
    }
};

// ---------------------------------------------------------------------------------------------------------------
/** an outside source as an engine: the shortwave receiver, tuned live so its spectrum matches the input's (the plug-in
    hands each block's radio audio in with setSource). character = how much it follows the decoded loudness. */
struct ExternalEngine : Engine
{
    const float* srcL = nullptr; const float* srcR = nullptr; int srcN = 0, base = 0; float g = 0, gT = 0;
    void setSource (const float* L, const float* R, int n) { srcL = L; srcR = R ? R : L; srcN = srcL ? n : 0; base = 0; }
    void advance (int n) { base += n; }
    void setControl (const Control& c, float character) override
    {
        const float follow = std::clamp (character, 0.0f, 1.0f);
        gT = ((1 - follow) + follow * std::min (2.0f, dbToGain (std::max (c.loud, -60.0f) + 20))) * c.gate;
    }
    void render (float* L, float* R, int n) override
    {
        const float sm = 1 - std::exp (-1.0f / (0.02f * sr));
        for (int i = 0; i < n; ++i)
        {
            g += (gT - g) * sm;
            const int k = base + i;
            if (k < srcN) { L[i] += g * srcL[k]; R[i] += g * srcR[k]; }
        }
    }
};

// ---- the 1.3 engines (each in its own header under engines/). Some open the namespace themselves, the others are
// fragments that belong inside it.
} // namespace ns::dsp
#include "engines/Chaos.h"        // lorenz, chua, rossler
#include "engines/Resonators.h"   // resonators
#include "engines/Spectral2.h"    // psola, dictionary
#include "engines/Clouds.h"       // glissons, trainlets, grainlets (Roads, Microsound)
namespace ns::dsp
{
#include "engines/Waveguides.h"   // tract, reed, flute, the 1.3 bowed string
#include "engines/Particles.h"    // fof, wavesets (Roads, Microsound)
#include "engines/ReverseQuell.h" // reverse quell
#include "engines/Granular2.h"    // the 1.3 grains and pulsar (Roads, Microsound), replacing the 1.1 ones in their slots

// the engines, in the order saved in sessions, presets and songs (plain indices): new engines are only ever appended
enum class Mode { Harmonic, Phantom, Partials, Grains, Mosaic, EarTones, Strings, Voice, Gendy, Table, Tape,
                  Modal, Membrane, FM, Bowed, Scanned, Pulsar, Swarm, Shortwave,
                  // 1.3
                  Tract, Reed, Flute, Resonators, Lorenz, Chua, Rossler, Psola, Dictionary, Fof, Glissons, Trainlets, Grainlets, Wavesets, ReverseQuell,
                  Count };
inline const char* modeName (int m)
{
    static const char* n[] = { "harmonic", "phantom", "partials", "grains", "mosaic", "ear tones", "strings", "voice", "gendy", "table", "tape",
                               "modal", "membrane", "fm", "bowed", "scanned", "pulsar", "swarm", "shortwave",
                               "tract", "reed", "flute", "resonators", "lorenz", "chua", "rossler", "psola", "dictionary", "fof", "glissons", "trainlets",
                               "grainlets", "wavesets", "reverse quell" };
    return n[m];
}
inline const char* modeLineage (int m)
{
    static const char* n[] = { "DDSP harmonic + noise", "magnitude-only resynthesis: the network's artefacts", "inharmonic additive peaks · Partials",
                               "granular recall by Hopfield attention · Cloudfin", "concatenative point / ring / path · Coalescence",
                               "difference-tone primaries · Oneirophone", "sympathetic strings + jawari · Tantri", "glottal source through formants · Spreekbuis",
                               "dynamic stochastic synthesis · Xenakis", "wavetable from the decoded spectrum · disting EX", "skipping micro-loops and dust · openprocess / Oval",
                               "40 resonant modes, string to bell · Rings", "struck 2-D membrane, tension bends the pitch · Bilbao",
                               "four operators, ratios from the harmonics · Chowning", "bowed string, hyperbolic friction, stick-slip hysteresis · McIntyre, Schumacher & Woodhouse",
                               "a ring of masses pushed by the spectrum · Verplank", "pulsarets at the formants · Roads",
                               "48 partials flocking to the peaks · Reynolds / Blackwell",
                               "a shortwave receiver tuned live to match the input's spectrum · KiwiSDR",
                               "Kelly-Lochbaum vocal tract, shaped by its formants · Kelly & Lochbaum / Story",
                               "single-reed bore waveguide · Smith / Cook", "air-jet flute, jet + bore · Cook / Fletcher",
                               "32 resonators and a tuned comb rung by the decoded noise · Karplus-Strong",
                               "Lorenz attractor at audio rate, its orbit on the pitch · Lorenz 1963",
                               "Chua's double scroll at audio rate · Chua 1983 / Matsumoto 1985",
                               "Rossler's spiral at audio rate, phase-coherent chaos · Rossler 1976",
                               "pitch-synchronous overlap-add of what it heard · Moulines & Charpentier / Roads",
                               "spectral atoms learned online by NMF, each its own drifting voice · Lee & Seung",
                               "formant particles (FOF / Vosim), tone to pops · Rodet 1984, Kaegi & Tempelaars, Roads 2001",
                               "glisson clouds: every grain a glissando · Roads, Microsound 2001",
                               "trainlet clouds: gbuzz impulse trains + formant · Roads, Microsound 2001",
                               "grainlets: durations in cycles, linked parameters · Roads, Microsound 2001",
                               "Wishart's waveset distortions of the live input · Wishart 1994, Roads 2001",
                               "what Quell would take out, the network choosing which · Quell" };
    return n[m];
}

/** Spectral combination of up to four layer signals (one channel): a power mean of the magnitudes ("merge") or the
    envelope of one layer pressed onto another's fine structure ("imprint"). STFT 1024, hop 256, Hann^2 OLA. */
struct SpectralCombiner
{
    static constexpr int N = 1024, H = 256, L = 4, K = N / 2 + 1, kSlots = 8;
    static constexpr float kInvScale = 1.0f;   // RealFFT's inverse scaling (checked: a single layer comes back at unity)
    // merge: the power mean's exponent. 2: each bin's magnitude is the layers' weighted rms, so a layer's own bands stand
    // against the shared ones as they do in a stack (1/2, as it was, softened them ~18 dB more and buried them under the
    // other three); it stays one sound: one phase per bin, the strongest layer's
    static constexpr float kMergeP = 2.0f;
    // imprint: the carrier is whitened down to kRangeDb under its envelope's peak (no further); the envelope layer asks for
    // nothing deeper than kFloorDb under its own peak (below that it is only its noise floor). Noise stands in for the
    // carrier where its detail has died away since it last sounded there (kDecayDb under what that band held, the hold
    // falling by half in ~200 ms: a struck carrier's tail), and faintly (kFillPow) where it has never had any, but only
    // where the envelope is within kFillDb of its peak. The envelope layer's envelope glides frame to frame (kEnvGlide).
    // The carrier is whitened partly (kWhitenHeld) by what each band held lately rather than by this frame alone: a
    // click or a strike, the only thing in a band for a moment, is not lifted to the envelope's level.
    static constexpr float kRangeDb = 40, kFloorDb = 60, kFillDb = 40, kDecayDb = 8;
    static constexpr float kHoldDecay = 0.982f, kEnvGlide = 0.3f, kFillPow = 0.1f, kWhitenHeld = 0.25f;
    RealFFT fft; std::vector<float> win, frame, ola, out; std::array<std::vector<float>, L> in; std::array<std::vector<std::complex<float>>, L> X;
    std::vector<std::complex<float>> Y; int fill = 0, outPos = 0; float norm = 1, noiseK = 2;
    // imprint: the two power spectra, their envelopes, and per carrier slot the gains (smoothed frame to frame)
    std::vector<float> pC, pE, envC, envE, tgC, tgN; std::vector<double> cum;
    std::array<std::vector<float>, kSlots> gC, gN, cHold, eHold; std::array<bool, kSlots> fresh {}; std::vector<std::complex<float>> Z;
    std::array<double, kSlots> slowE {}, slowC {};
    std::vector<std::complex<float>> phasors; uint32_t rng = 0x9e3779b9u;
    void prepare()
    {
        fft.init (N); win.resize (N); for (int i = 0; i < N; ++i) win[(size_t) i] = 0.5f - 0.5f * std::cos (kTwoPi * i / N);
        double ws = 0; for (float w : win) ws += w * w; norm = (float) (H / ws);
        noiseK = std::sqrt ((float) N / H);   // a spectrum written directly (no analysis window) comes back this much quieter
        frame.assign (N, 0); ola.assign (N, 0); out.assign (H, 0); for (auto& v : in) v.assign (N, 0); for (auto& v : X) v.assign (K, {});
        Y.assign (K, {}); fill = 0; outPos = 0;
        pC.assign (K, 0); pE = pC; envC = pC; envE = pC; tgC = pC; tgN = pC; cum.assign (K + 1, 0);
        for (auto& g : gC) g.assign (K, 0); for (auto& g : gN) g.assign (K, 0); for (auto& g : cHold) g.assign (K, 0); for (auto& g : eHold) g.assign (K, 0); Z.assign (K, {});
        fresh.fill (true); slowE.fill (0); slowC.fill (0);
        phasors.resize (4096); uint32_t r = 12345;
        for (auto& p : phasors) { r ^= r << 13; r ^= r >> 17; r ^= r << 5; const float a = kTwoPi * (float) (r & 0xffffff) / 16777216.0f; p = { std::cos (a), std::sin (a) }; }
    }
    /** the spectral envelope: the power spectrum averaged over about a third of an octave (never under 7 bins, wider
        than the partials of a note, so it is the envelope and not the partials) */
    void envelope (const std::vector<float>& p, std::vector<float>& env)
    {
        cum[0] = 0; for (int k = 0; k < K; ++k) cum[(size_t) k + 1] = cum[(size_t) k] + p[(size_t) k];
        for (int k = 0; k < K; ++k)
        {
            const int hw = std::max (1, (int) (0.12f * (float) k + 0.5f)), lo = std::max (0, k - hw), hi = std::min (K - 1, k + hw);
            env[(size_t) k] = (float) ((cum[(size_t) hi + 1] - cum[(size_t) lo]) / (hi - lo + 1));
        }
    }
    /** Y += w * (the carrier's detail, wearing the envelope layer's spectral envelope).
        Both envelopes are power spectra smoothed over a third of an octave. The carrier is whitened by its own envelope
        (bounded: kRangeDb) and coloured with the envelope layer's, the gain smoothed once more across frequency (in dB)
        and from frame to frame (at once down, slowly up: a carrier's onset is never met by the large gain its quiet
        tail had); where the carrier has nothing left to give, noise voices the envelope. The frame follows the
        carrier's own dynamics, at the envelope layer's level over about 150 ms (bounded: +-6 dB). */
    void imprintInto (const std::vector<std::complex<float>>& carrier, const std::vector<std::complex<float>>& envelopeLayer, float w, int slot)
    {
        double lc = 0, le = 0;
        for (int k = 0; k < K; ++k) { pC[(size_t) k] = std::norm (carrier[(size_t) k]); pE[(size_t) k] = std::norm (envelopeLayer[(size_t) k]); lc += pC[(size_t) k]; le += pE[(size_t) k]; }
        auto& sE = slowE[(size_t) slot]; auto& sC = slowC[(size_t) slot];
        if (sE <= 0 && sC <= 0) { sE = le; sC = lc; } else { sE += 0.035 * (le - sE); sC += 0.035 * (lc - sC); }
        if (lc < 1e-14 || le < 1e-14) return;   // nothing to carry, or no envelope to wear: silence
        envelope (pC, envC); envelope (pE, envE);
        double sc = 0, se = 0; float mx = 0, mxE = 0;
        for (int k = 0; k < K; ++k) { sc += envC[(size_t) k]; se += envE[(size_t) k]; mx = std::max (mx, envC[(size_t) k]); mxE = std::max (mxE, envE[(size_t) k]); }
        const float ic = (float) (1.0 / sc), ie = (float) (1.0 / se), fl = mx * ic * std::pow (10.0f, -kRangeDb / 10);
        const float flE = mxE * ie * std::pow (10.0f, -kFillDb / 10), eFl = mxE * ie * std::pow (10.0f, -kFloorDb / 10);
        const float kDecayed = std::pow (10.0f, -kDecayDb / 10);
        const float ratio = (float) std::clamp (sE / std::max (sC, 1e-20), 0.25, 4.0);   // (+-6 dB: a sparse carrier is not blown up to a dense envelope's level)
        const float toUnit = 1.0f / std::sqrt ((float) lc);
        auto& gc = gC[(size_t) slot]; auto& gn = gN[(size_t) slot]; auto& ch = cHold[(size_t) slot];
        const bool first = fresh[(size_t) slot]; fresh[(size_t) slot] = false;
        for (int k = 0; k < K; ++k)
        {
            const float c = envC[(size_t) k] * ic;
            auto& es = eHold[(size_t) slot][(size_t) k];   // (the envelope glides: a pulsed envelope layer must not flutter the carrier's partials)
            es = first ? envE[(size_t) k] * ie : es + kEnvGlide * (envE[(size_t) k] * ie - es);
            const float e = es + eFl;
            ch[(size_t) k] = first ? c : std::max (c, ch[(size_t) k] * kHoldDecay);
            // noise stands in where the carrier has nothing (more than kRangeDb down), or where its detail has died away
            // since it last sounded there (a struck carrier's ringing tail: the envelope it wears still asks for that band)
            const float gone = std::clamp (1.0f - c / (kDecayed * ch[(size_t) k] + 1e-30f), 0.0f, 1.0f);
            const float absent = fl / (c + fl), fillFrac = std::max (absent, gone);
            tgC[(size_t) k] = 0.5f * std::log (e * (1 - fillFrac) / (kWhitenHeld * ch[(size_t) k] + (1 - kWhitenHeld) * c + fl) + 1e-30f);
            tgN[(size_t) k] = std::sqrt (e * std::max (kFillPow * absent, gone) * e / (e + flE));
        }
        // the carrier's gain is smoothed across frequency once more (in dB, over the same third of an octave): a gain
        // that jumps from bin to bin is a long filter, and a long filter on a short frame folds onsets round into clicks
        cum[0] = 0; for (int k = 0; k < K; ++k) cum[(size_t) k + 1] = cum[(size_t) k] + tgC[(size_t) k];
        double ez = 0;
        for (int k = 0; k < K; ++k)
        {
            const int hw = std::max (1, (int) (0.12f * (float) k + 0.5f)), lo = std::max (0, k - hw), hi = std::min (K - 1, k + hw);
            const float tc = std::exp ((float) ((cum[(size_t) hi + 1] - cum[(size_t) lo]) / (hi - lo + 1))), tn = tgN[(size_t) k];
            if (first) { gc[(size_t) k] = tc; gn[(size_t) k] = tn; }
            else
            {
                gc[(size_t) k] += (tc < gc[(size_t) k] ? 1.0f : 0.15f) * (tc - gc[(size_t) k]);
                gn[(size_t) k] += (tn < gn[(size_t) k] ? 1.0f : 0.15f) * (tn - gn[(size_t) k]);
            }
            rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
            Z[(size_t) k] = carrier[(size_t) k] * (toUnit * gc[(size_t) k]) + phasors[(size_t) (rng & 4095u)] * (noiseK * gn[(size_t) k]);
            ez += std::norm (carrier[(size_t) k] * (toUnit * gc[(size_t) k])) + (double) gn[(size_t) k] * gn[(size_t) k];
        }
        // the frame follows the carrier's own dynamics, at the envelope layer's level over ~150 ms (the energy as it will
        // come out: the noise is written noiseK louder, since it comes back from the inverse transform that much quieter)
        // (at most +6 dB onto what the gains give: while they glide up after an onset the frame may come out a little
        // quiet, never lifted as a whole onto the few bins whose gains are still high)
        const float amp = std::sqrt ((float) (lc * ratio / std::max (ez, 0.25)));
        for (int k = 0; k < K; ++k) Y[(size_t) k] += (w * amp) * Z[(size_t) k];
    }
    /** push one sample per layer; returns the combined sample (latency N). weights: per-layer, sum to 1.
        mode 0 = merge (a weighted power mean of the magnitudes, p = 2, phase of the strongest; each frame keeps the
        layers' weighted energy),
        1 = imprint (layer 0's envelope on the others), 2 = two-way imprint of layers 0 and 1: w[0] puts 0's envelope on 1,
        w[1] puts 1's envelope on 0 */
    float process (const float* x, const float* w, int mode)
    {
        for (int l = 0; l < L; ++l) in[(size_t) l][(size_t) (N - H + fill)] = x[l];
        const float y = out[(size_t) outPos];
        if (++outPos >= H) outPos = 0;
        if (++fill >= H)
        {
            fill = 0;
            for (int l = 0; l < L; ++l)
            {
                if (w[l] <= 0 && ! (mode == 1 && l == 0) && ! (mode == 2 && l < 2)) continue;
                for (int i = 0; i < N; ++i) frame[(size_t) i] = in[(size_t) l][(size_t) i] * win[(size_t) i];
                fft.forward (frame.data(), X[(size_t) l].data());
            }
            if (mode == 0)
            {
                for (int k = 0; k < K; ++k)
                {
                    // a power mean of the magnitudes (kMergeP): what only one layer has is kept as clearly as in a stack
                    // (a geometric mean would cancel it: four different engines share little)
                    double sm = 0; float best = -1; std::complex<float> ph (1, 0);
                    for (int l = 0; l < L; ++l)
                    {
                        if (w[l] <= 0) continue;
                        const float m = std::abs (X[(size_t) l][(size_t) k]);
                        if constexpr (kMergeP == 2.0f) sm += w[l] * (double) m * m;
                        else if (m > 1e-20f) sm += w[l] * std::pow ((double) m, (double) kMergeP);
                        if (m * w[l] > best) { best = m * w[l]; ph = m > 1e-12f ? X[(size_t) l][(size_t) k] / m : std::complex<float> (1, 0); }
                    }
                    if constexpr (kMergeP == 2.0f) Y[(size_t) k] = (float) std::sqrt (sm) * ph;
                    else Y[(size_t) k] = (float) std::pow (sm, 1.0 / kMergeP) * ph;
                }
                // the mean sinks where the spectra do not overlap: keep the layers' weighted energy
                double et = 0, eo = 0;
                for (int l = 0; l < L; ++l) if (w[l] > 0) { double e = 0; for (int k = 0; k < K; ++k) e += std::norm (X[(size_t) l][(size_t) k]); et += w[l] * e; }
                for (int k = 0; k < K; ++k) eo += std::norm (Y[(size_t) k]);
                if (eo > 1e-20) { const float g = (float) std::min (8.0, std::sqrt (et / eo)); for (auto& v : Y) v *= g; }
            }
            else if (mode == 2)
            {
                std::fill (Y.begin(), Y.end(), std::complex<float> (0, 0));
                if (w[0] > 0) imprintInto (X[1], X[0], w[0], 0); else fresh[0] = true;   // the first's envelope on the second
                if (w[1] > 0) imprintInto (X[0], X[1], w[1], 1); else fresh[1] = true;   // the second's on the first
            }
            else
            {
                std::fill (Y.begin(), Y.end(), std::complex<float> (0, 0));
                double ws = 0; for (int l = 1; l < L; ++l) if (w[l] > 0) ws += (double) w[l] * w[l];
                const float wn = ws > 0 ? (float) (1.0 / std::sqrt (ws)) : 0.0f;   // (several carriers: their power sums to one)
                for (int l = 1; l < L; ++l)
                {
                    if (w[l] <= 0) { fresh[(size_t) (2 + l)] = true; continue; }
                    imprintInto (X[(size_t) l], X[0], w[l] * wn, 2 + l);
                }
            }
            fft.inverse (Y.data(), frame.data());
            for (int i = 0; i < N; ++i) ola[(size_t) i] += frame[(size_t) i] * win[(size_t) i] * norm * kInvScale;
            for (int i = 0; i < H; ++i) out[(size_t) i] = ola[(size_t) i];
            std::move (ola.begin() + H, ola.end(), ola.begin()); std::fill (ola.end() - H, ola.end(), 0.0f);
            for (auto& v : in) std::move (v.begin() + H, v.end(), v.begin());
        }
        return y;
    }
};

enum class Combine { Stack, Morph, Merge, Imprint };
inline const char* combineName (int c) { static const char* n[] = { "stack", "morph", "merge", "imprint" }; return n[c]; }

/** owns one of every engine and four layers that combine by stacking, morphing, spectral merging or imprinting.
    The same engine type can't run twice (each has one state), so a layer that repeats an engine above it is muted. */
struct Synth
{
    static constexpr int kLayers = 4;
    HarmonicEngine harmonic; PhantomEngine phantom; PartialsEngine partials; GrainsEngine2 grains; MosaicEngine mosaic;
    EarToneEngine ear; StringsEngine strings; VoiceEngine voice; GendyEngine gendy; TableEngine table; TapeEngine tape;
    ModalEngine modal; MembraneEngine membrane; FMEngine fm; BowedEngine2 bowed; ScannedEngine scanned; PulsarEngine2 pulsar; SwarmEngine swarm;
    ExternalEngine shortwave;
    // 1.3 (the 1.1 BowedEngine is replaced in its own slot by BowedEngine2: same role, better pitch, bounded)
    TractEngine tract; ReedEngine reed; FluteEngine flute; ResonatorEngine resonators; LorenzEngine lorenz; ChuaEngine chua; RosslerEngine rossler;
    PsolaEngine psola; DictionaryEngine dictionary; FofEngine fof; GlissonEngine glissons; TrainletEngine trainlets; GrainletEngine grainlets;
    WavesetEngine wavesets; ReverseQuellEngine rquell;
    Engine* all[(int) Mode::Count] { &harmonic, &phantom, &partials, &grains, &mosaic, &ear, &strings, &voice, &gendy, &table, &tape,
                                     &modal, &membrane, &fm, &bowed, &scanned, &pulsar, &swarm, &shortwave,
                                     &tract, &reed, &flute, &resonators, &lorenz, &chua, &rossler, &psola, &dictionary, &fof, &glissons, &trainlets,
                                     &grainlets, &wavesets, &rquell };
    struct Layer { int mode = 0; bool on = false; float level = 1, pan = 0, character = 0.3f; };
    std::array<Layer, kLayers> layers;
    std::array<std::vector<float>, kLayers> bufL, bufR;
    static constexpr float kMergeFloor = 0.6f;   // merge, three or four layers: the least weight a live layer has against the leading one
    SpectralCombiner specL, specR;
    float lastW[kLayers] {}, lastShown[kLayers] {};
    float layerPeak[kLayers] {};       // each layer's peak this block, after its level (the gain page)
    // level matching (gain staging): each engine has its own idea of loud; every layer's loudness is steered to the
    // loudness the network decodes, over about 300 ms, so any engine sits where the input does and follows its
    // dynamics. Only moves while there is sound to match (decays ring out on their own); never boosts near-silence.
    bool matchLevels = true;
    float targetDb = -60, layerMs[kLayers] {}, corrDb[kLayers] {}, corrGain[kLayers] {}, sampleRate = 48000;
    // (1.3) the correction is remembered per engine: switching a layer's engine used to keep the old engine's
    // correction (up to +18 dB for a quiet one) on the new one — measured: a +31 dB jump in 100 ms, then a 300 ms
    // slide back. Now a layer takes the correction it last had with that engine (or starts 12 dB down with one it has
    // not played), measures the new engine fast for its first 150 ms, and always lets an overshoot fall in 100 ms.
    int lastMode[kLayers] { -1, -1, -1, -1 }; bool wasLive[kLayers] {};
    float memoDb[kLayers][(int) Mode::Count] {}; bool memoSet[kLayers][(int) Mode::Count] {};
    int fastLeft[kLayers] {}; float layerPk[kLayers] {}; int lowLeft[kLayers] {};
    void prepare (float sr, int maxBlock, Corpus* corpus)
    {
        sampleRate = sr; for (int l = 0; l < kLayers; ++l) { layerMs[l] = 0; corrDb[l] = 0; corrGain[l] = 0; lastMode[l] = -1; wasLive[l] = false; fastLeft[l] = 0; layerPk[l] = 0; lowLeft[l] = 0; }
        for (auto* e : all) e->prepare (sr);
        grains.corpus = mosaic.corpus = tape.corpus = corpus;
        psola.corpus = wavesets.corpus = rquell.corpus = corpus;
        for (auto& b : bufL) b.assign ((size_t) maxBlock, 0); for (auto& b : bufR) b.assign ((size_t) maxBlock, 0);
        specL.prepare(); specR.prepare();
    }
    bool layerLive (int l) const
    {
        if (! layers[(size_t) l].on) return false;
        for (int k = 0; k < l; ++k) if (layers[(size_t) k].on && layers[(size_t) k].mode == layers[(size_t) l].mode) return false;
        return true;
    }
    /** (1.3) a control frame with a non-finite value is mended before any engine sees it: an engine's state that
        once took a NaN (a filter, a waveguide, a phase) kept it, and that layer was silent for the rest of the session */
    static void sanitise (Control& c)
    {
        auto fix = [] (float* v, int n, float def) { for (int i = 0; i < n; ++i) if (! std::isfinite (v[i])) v[i] = def; };
        fix (c.mel, kMel, -80); fix (c.chroma, kChroma, 0); fix (c.harm, kHarm, 0); fix (c.noise, kNoise, -80); fix (c.z, kZ, 0);
        if (! std::isfinite (c.f0) || c.f0 <= 0) c.f0 = 220;
        fix (&c.voicing, 1, 0); fix (&c.loud, 1, -60); if (! std::isfinite (c.centroid) || c.centroid <= 0) c.centroid = 1000;
        fix (&c.flatness, 1, 0.1f); fix (&c.flux, 1, 0); fix (&c.gate, 1, 1); fix (&c.earF0, 1, 0); fix (&c.earGlideMs, 1, 40);
    }
    uint64_t engineResets = 0;   // (1.3) health: engines restarted after producing a non-finite sample
    void setControl (const Control& in)
    {
        Control c = in; sanitise (c);
        targetDb = c.loud;
        for (int l = 0; l < kLayers; ++l) if (layerLive (l)) all[layers[(size_t) l].mode]->setControl (c, layers[(size_t) l].character);
    }
    /** one layer's engine into bufL / bufR[l] (cleared first), level-matched */
    void renderLayer (int l, int n)
    {
        std::fill (bufL[(size_t) l].begin(), bufL[(size_t) l].begin() + n, 0.0f); std::fill (bufR[(size_t) l].begin(), bufR[(size_t) l].begin() + n, 0.0f);
        if (! layerLive (l)) { wasLive[l] = false; return; }
        {
            const int md = std::clamp (layers[(size_t) l].mode, 0, (int) Mode::Count - 1);
            if (md != lastMode[l] || ! wasLive[l])
            {
                // (an engine's remembered correction is kept within the matcher's own range: the peak cap below can push
                //  it far lower for a moment, and a memory of -60 dB brought the engine back near silent)
                if (lastMode[l] >= 0 && wasLive[l]) { memoDb[l][lastMode[l]] = std::clamp (corrDb[l], -24.0f, 18.0f); memoSet[l][lastMode[l]] = true; }
                corrDb[l] = memoSet[l][md] ? memoDb[l][md] : (matchLevels ? -12.0f : 0.0f);
                corrGain[l] = 0;          // (no glide from the old engine's gain: the new one starts where it should)
                layerMs[l] = 0;           // its loudness is measured afresh
                layerPk[l] = 0;           // and its peaks: the old engine's held peak capped the new one (a burst of 1e4 held the
                lowLeft[l] = 0;           //  next engines 50 dB down for seconds: harmonic and partials "silent" after another engine)
                fastLeft[l] = (int) (0.15f * sampleRate);
                lastMode[l] = md;
            }
            wasLive[l] = true;
        }
        all[layers[(size_t) l].mode]->render (bufL[(size_t) l].data(), bufR[(size_t) l].data(), n);
        {   // (1.3) an engine that produced a non-finite sample starts again (prepare resets its state; the buffers it
            // keeps are already the right size, so nothing is allocated) and this segment is silent
            bool ok = true; for (int i = 0; i < n && ok; ++i) ok = std::isfinite (bufL[(size_t) l][(size_t) i]) && std::isfinite (bufR[(size_t) l][(size_t) i]);
            if (! ok)
            {
                all[layers[(size_t) l].mode]->prepare (sampleRate); ++engineResets;
                std::fill (bufL[(size_t) l].begin(), bufL[(size_t) l].begin() + n, 0.0f); std::fill (bufR[(size_t) l].begin(), bufR[(size_t) l].begin() + n, 0.0f);
            }
            if (! std::isfinite (layerMs[l]) || ! std::isfinite (corrDb[l]) || ! std::isfinite (corrGain[l])) { layerMs[l] = 0; corrDb[l] = 0; corrGain[l] = 0; }
        }
        double e = 0;
        for (int i = 0; i < n; ++i) e += 0.5 * (bufL[(size_t) l][(size_t) i] * bufL[(size_t) l][(size_t) i] + bufR[(size_t) l][(size_t) i] * bufR[(size_t) l][(size_t) i]);
        const bool fast = fastLeft[l] > 0; fastLeft[l] = std::max (0, fastLeft[l] - n);
        const float msBefore = layerMs[l];   // (the layer's own recent level, before this block)
        bool burstRamp = false;
        const float a = 1 - std::exp (-(float) n / ((fast ? 0.04f : 0.3f) * sampleRate));
        layerMs[l] += (layerMs[l] <= 0 ? 1.0f : a) * ((float) (e / std::max (1, n)) - layerMs[l]);
        if (! matchLevels) corrDb[l] = 0;
        const float levelDb = 10 * std::log10 (layerMs[l] + 1e-20f);
        if (matchLevels && targetDb > -50 && levelDb > -90)
        {
            float want = std::clamp (targetDb - levelDb, -24.0f, 18.0f);
            // (1.3) an engine more than 30 dB under the target is silent or ringing out (modal, membrane and voice wait
            // for an excitation): no boost is built up on it — measured, that boost let the next strike out up to 31 dB
            // too loud
            // (only for up to 0.5 s: a layer that stays that quiet is genuinely quiet, not ringing out, and is matched —
            // phantom under a young network sat > 30 dB under its target and was held silent; the peak cap and the
            // burst catch below still keep the next strike of a boosted struck engine down)
            if (levelDb < targetDb - 30) lowLeft[l] += n; else lowLeft[l] = 0;
            if (levelDb < targetDb - 30 && lowLeft[l] < (int) (0.5f * sampleRate)) want = std::min (want, corrDb[l]);
            const float tc = fast ? 0.05f : want < corrDb[l] ? 0.1f : 0.3f;   // down quickly, up gently
            corrDb[l] += (want - corrDb[l]) * std::min (1.0f, (float) n / (tc * sampleRate));
        }
        if (matchLevels && targetDb > -50 && e > 0 && (float) (e / std::max (1, n)) > 4.0f * msBefore)   // (the engine itself jumped 6 dB+: a strike, not a change of target)
        {
            // and a burst is caught in the block it happens: this block more than 6 dB over the target after the
            // correction takes the excess off at once
            const float blockDb = 10 * std::log10 ((float) (e / std::max (1, n)) + 1e-20f) + corrDb[l];
            // only the boost is taken back (never below 0 dB of correction): an impulsive engine (pulsar, tape's dust)
            // jumps over its own average all the time and is left as it plays; the danger was a boost built on silence
            if (blockDb > targetDb + 6 && corrDb[l] > 0) { corrDb[l] = std::max (0.0f, corrDb[l] - (blockDb - (targetDb + 6))); burstRamp = true; }   // (over 2 ms: a glide across the whole block let the strike's start through at the old gain; a step clicks)
        }
        // (1.3) the correction never lifts this layer's peaks past ~3.5 (+11 dBFS): a sparse, high-crest layer (grainlets,
        // struck engines, voice's formant bursts) is matched on its average power, and a boost for that average lifted
        // its peaks too far (CI: grainlets 4.68). Peak-aware: the RMS match yields to the peak where the crest is high.
        if (matchLevels)
        {
            float pk = 0; for (int i = 0; i < n; ++i) pk = std::max (pk, std::max (std::abs (bufL[(size_t) l][(size_t) i]), std::abs (bufR[(size_t) l][(size_t) i])));
            layerPk[l] = std::max (pk, layerPk[l] * std::exp (-(float) n / (0.5f * sampleRate)));   // held, decaying over ~0.5 s
            if (layerPk[l] > 1e-6f) { const float maxDb = 20 * std::log10 (3.5f / layerPk[l]); if (corrDb[l] > maxDb) { corrDb[l] = maxDb; burstRamp = burstRamp || pk * dbToGain (maxDb) > 3.0f; } }
        }
        // the gain glides across the segment from where the last one left it (a step per segment is a click)
        const float g1 = dbToGain (corrDb[l]), g0 = corrGain[l] > 0 ? corrGain[l] : g1;
        corrGain[l] = g1;
        if (std::abs (g1 - 1) > 1e-4f || std::abs (g0 - 1) > 1e-4f)
        {
            const int ramp = burstRamp ? std::min (n, std::max (1, (int) (0.002f * sampleRate))) : n;
            const float dg = (g1 - g0) / (float) std::max (1, ramp);
            for (int i = 0; i < n; ++i) { const float g = i < ramp ? g0 + dg * (float) (i + 1) : g1; bufL[(size_t) l][(size_t) i] *= g; bufR[(size_t) l][(size_t) i] *= g; }
        }
        {   // (1.3) a final soft safety on the layer, as each engine has inside: the gain glides into a block from the last
            // one, so a cluster at a block's very start could meet the old, higher gain (CI: grainlets 4.68 on Linux and
            // Windows). Above |3| it bends toward 3.9 and never reaches 4; normal levels never get near it.
            auto safe = [] (float x) { const float m = std::abs (x); return m <= 3.0f ? x : std::copysign (3.0f + 0.9f * std::tanh ((m - 3.0f) / 0.9f), x); };
            for (int i = 0; i < n; ++i) { bufL[(size_t) l][(size_t) i] = safe (bufL[(size_t) l][(size_t) i]); bufR[(size_t) l][(size_t) i] = safe (bufR[(size_t) l][(size_t) i]); }
        }
    }
    /** morph weights: equal-power crossfade along the live layers at position m (0..1) */
    void morphWeights (float m, float* w) const
    {
        int live[kLayers]; int n = 0; for (int l = 0; l < kLayers; ++l) { w[l] = 0; if (layerLive (l)) live[n++] = l; }
        if (n == 0) return;
        if (n == 1) { w[live[0]] = 1; return; }
        const float p = std::clamp (m, 0.0f, 1.0f) * (n - 1); const int i = std::min (n - 2, (int) p); const float f = p - i;
        w[live[i]] = std::cos (f * (float) M_PI * 0.5f); w[live[i + 1]] = std::sin (f * (float) M_PI * 0.5f);
    }
    /** merge weights (sum 1) for the live layers at morph position m: every live layer takes part, always; the morph
        tilts the balance along them (at 0.5 they count about equally; at an end that layer leads, and with three or
        four layers the farthest still counts at least kMergeFloor of the leader: clearly heard, never left out) */
    static void mergeWeights (const bool* live, float m, float* ww)
    {
        int idx[kLayers]; int nl = 0; for (int l = 0; l < kLayers; ++l) { ww[l] = 0; if (live[l]) idx[nl++] = l; }
        const float pos = std::clamp (m, 0.0f, 1.0f) * (float) std::max (0, nl - 1);
        const float sg = nl <= 2 ? 0.8f : 0.6f * (float) nl, den = 2 * sg * sg;   // (two layers: a steeper tilt, four: a gentle one)
        const float fl = kMergeFloor * (float) std::clamp (nl - 2, 0, 2) / 2;      // (two layers: the plain tilt; four: the full floor)
        float s = 0;
        for (int j = 0; j < nl; ++j) { const float d = (float) j - pos; ww[idx[j]] = fl + (1 - fl) * std::exp (-d * d / den); s += ww[idx[j]]; }
        for (int l = 0; l < kLayers; ++l) ww[l] = s > 0 ? ww[l] / s : 0;
    }
    /** render n samples into outL/outR (added). latency of the spectral modes: SpectralCombiner::N samples */
    void render (float* outL, float* outR, int n, Combine mode, float morph)
    {
        for (int l = 0; l < kLayers; ++l) renderLayer (l, n);
        shortwave.advance (n);   // (an outside source moves on once per segment, however many layers read it)
        float w[kLayers];
        if (mode == Combine::Stack) for (int l = 0; l < kLayers; ++l) w[l] = layerLive (l) ? 1.0f : 0.0f;
        else morphWeights (morph, w);
        for (int l = 0; l < kLayers; ++l)
        {
            float pk = 0; const float g = layers[(size_t) l].level;
            if (layerLive (l)) for (int i = 0; i < n; ++i) pk = std::max (pk, std::max (std::abs (bufL[(size_t) l][(size_t) i]), std::abs (bufR[(size_t) l][(size_t) i])) * g);
            layerPeak[l] = pk;
        }
        if (mode == Combine::Imprint)   // the first live layer is the envelope; the morph moves between the others
        {
            int first = -1; for (int l = 0; l < kLayers; ++l) if (layerLive (l)) { first = l; break; }
            float rest[kLayers] {}; int idx[kLayers]; int m = 0;
            for (int l = 0; l < kLayers; ++l) if (layerLive (l) && l != first) idx[m++] = l;
            if (m == 1) rest[idx[0]] = 1;
            else if (m > 1)
            {   // the envelope goes onto every other layer; the morph tilts the balance between them (as in merge)
                const float p = std::clamp (morph, 0.0f, 1.0f) * (m - 1), sg = std::max (0.9f, 0.6f * (float) m), den = 2 * sg * sg;
                float mx = 0; for (int j = 0; j < m; ++j) { const float d = (float) j - p; rest[idx[j]] = std::exp (-d * d / den); mx = std::max (mx, rest[idx[j]]); }
                for (int j = 0; j < m; ++j) rest[idx[j]] /= mx;
            }
            for (int l = 0; l < kLayers; ++l) w[l] = rest[l];
            if (first >= 0) w[first] = 0;
            float shown[kLayers] {};   // (the layer rows: every layer that takes part; the envelope layer always does)
            for (int l = 0; l < kLayers; ++l) shown[l] = m == 1 ? (layerLive (l) ? 1.0f : 0.0f) : w[l];
            if (first >= 0) shown[first] = 1;
            // reorder so the envelope layer is slot 0 of the combiner
            for (int l = 0; l < kLayers; ++l) lastShown[l] = shown[l];
            for (int i = 0; i < n; ++i)
            {
                float xl[4] {}, xr[4] {}, ww[4] {};
                int k = 1;
                if (first >= 0) { xl[0] = bufL[(size_t) first][(size_t) i] * layers[(size_t) first].level; xr[0] = bufR[(size_t) first][(size_t) i] * layers[(size_t) first].level; }
                for (int l = 0; l < kLayers && k < 4; ++l)
                    if (l != first && layerLive (l)) { xl[k] = bufL[(size_t) l][(size_t) i] * layers[(size_t) l].level; xr[k] = bufR[(size_t) l][(size_t) i] * layers[(size_t) l].level; ww[k] = w[l]; ++k; }
                if (m == 0)
                {   // one live layer (or the same engine twice): nothing to imprint on: it plays as it is (same latency)
                    const float w1[4] = { 1, 0, 0, 0 };
                    outL[i] += specL.process (xl, w1, 0); outR[i] += specR.process (xr, w1, 0);
                }
                else if (m == 1)
                {   // two layers: the morph swaps which one gives the envelope (0: the first's on the second, 1: the reverse)
                    const float a = std::cos (std::clamp (morph, 0.0f, 1.0f) * 1.5707963f), b = std::sin (std::clamp (morph, 0.0f, 1.0f) * 1.5707963f);
                    const float w2[4] = { a, b, 0, 0 };
                    outL[i] += specL.process (xl, w2, 2); outR[i] += specR.process (xr, w2, 2);
                }
                else { outL[i] += specL.process (xl, ww, 1); outR[i] += specR.process (xr, ww, 1); }
            }
        }
        else if (mode == Combine::Merge)
        {
            float ww[4] {}; { bool live[kLayers]; for (int l = 0; l < kLayers; ++l) live[l] = layerLive (l);
              mergeWeights (live, morph, ww);
              // (the layer rows show how much each layer counts: the leading one full)
              float mx = 0; for (int l = 0; l < kLayers; ++l) mx = std::max (mx, ww[l]);
              for (int l = 0; l < kLayers; ++l) w[l] = mx > 0 ? ww[l] / mx : 0; }
            for (int i = 0; i < n; ++i)
            {
                float xl[4], xr[4];
                for (int l = 0; l < kLayers; ++l) { xl[l] = bufL[(size_t) l][(size_t) i] * layers[(size_t) l].level; xr[l] = bufR[(size_t) l][(size_t) i] * layers[(size_t) l].level; }
                outL[i] += specL.process (xl, ww, 0); outR[i] += specR.process (xr, ww, 0);
            }
        }
        else
        {
            for (int l = 0; l < kLayers; ++l)
            {
                if (w[l] <= 0) continue;
                const float g = w[l] * layers[(size_t) l].level, pan = layers[(size_t) l].pan;
                const float gl = g * std::min (1.0f, 1 - pan), gr = g * std::min (1.0f, 1 + pan);
                for (int i = 0; i < n; ++i) { outL[i] += bufL[(size_t) l][(size_t) i] * gl; outR[i] += bufR[(size_t) l][(size_t) i] * gr; }
            }
        }
        for (int l = 0; l < kLayers; ++l) lastW[l] = mode == Combine::Imprint ? lastShown[l] : w[l];
    }
    /** spatial output: each live layer (weighted by stack / morph and its level) into its own stereo pair, so it can be
        placed in space on its own. Merge / imprint make one sound: it goes to the first pair. */
    void renderLayers (float* const* Ls, float* const* Rs, int n, Combine mode, float morph)
    {
        for (int l = 0; l < kLayers; ++l) { std::fill (Ls[l], Ls[l] + n, 0.0f); std::fill (Rs[l], Rs[l] + n, 0.0f); }
        if (mode == Combine::Merge || mode == Combine::Imprint) { render (Ls[0], Rs[0], n, mode, morph); return; }
        for (int l = 0; l < kLayers; ++l) renderLayer (l, n);
        shortwave.advance (n);
        float w[kLayers];
        if (mode == Combine::Stack) for (int l = 0; l < kLayers; ++l) w[l] = layerLive (l) ? 1.0f : 0.0f;
        else morphWeights (morph, w);
        for (int l = 0; l < kLayers; ++l)
        {
            // the gain page's meter: each layer's peak after its level, as render() measures it
            float pk = 0; const float lv = layers[(size_t) l].level;
            if (layerLive (l)) for (int i = 0; i < n; ++i) pk = std::max (pk, std::max (std::abs (bufL[(size_t) l][(size_t) i]), std::abs (bufR[(size_t) l][(size_t) i])) * lv);
            layerPeak[l] = pk;
            const float g = w[l] * lv;
            if (g <= 0) continue;
            for (int i = 0; i < n; ++i) { Ls[l][i] = bufL[(size_t) l][(size_t) i] * g; Rs[l][i] = bufR[(size_t) l][(size_t) i] * g; }
        }
        for (int l = 0; l < kLayers; ++l) lastW[l] = w[l];
    }
};
} // namespace ns::dsp
