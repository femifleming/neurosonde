// Neurosonde — (1.3 slow dreamer): a slower recurrent network over summaries of the latent, one per beat.
//
// The GRU dreamer (Models.h) predicts the next latent 10 ms ahead: texture. The slow dreamer works a level up. Every beat
// (the host's when it plays, its own tempo otherwise) the latent activity of that beat is summarised —
//     s = [ mean latent (16) | log spread | map x | map y | loudness ]
// (spread = the latent's standard deviation over the beat, map x / y = where the mean sits on the constellation, loudness
// = the standardised loudness feature) — and a GRU over those summaries, told where the next beat falls (beat in the bar,
// bar in the 4-bar phrase, phrase in the 4-phrase form: sin / cos of each), predicts the next summary as a diagonal
// Gaussian: mean = s_t + Δ (it starts out as "the same again", the baseline it has to beat), and a variance.
//
// Training (trainer thread, under the brain's model lock, bounded): each instance sends one SlowItem per beat — kSlowK
// raw feature frames spread over the beat, the patch notes, the beat's index — through its own lock-free ring. Runs of
// consecutive learnable beats are cut into 25-beat windows (stride 8); every 10th window is held out (never trained on)
// to measure the network against the "repeat the last summary" baseline honestly. The frames are kept raw and re-encoded
// by the current encoder, a window at a time, so the summaries follow the latent space as it learns.
//
// Inference (audio thread, Autonomy.h): at every beat the last 24 summaries of what the instrument played are run through
// the GRU from rest (as in training), and the predicted next summary becomes a slowly moving target for the fast dreamer.
#pragma once
#include "Models.h"
#include <atomic>
#include <memory>
#include <mutex>

namespace ns::ml
{
constexpr int kSlowS = kZ + 4;               // a beat's summary
constexpr int kSlowPh = 6;                   // where a beat falls: beat in bar, bar in phrase, phrase in form (sin, cos)
constexpr int kSlowIn = kSlowS + kSlowPh;
constexpr int kSlowH = 64;
constexpr int kSlowK = 4;                    // feature frames kept per beat (re-encoded as the encoder learns)
constexpr int kSlowT = 24;                   // truncated BPTT over 24 beats (six bars of four)
constexpr int kBarsPerPhrase = 4, kPhrasesPerForm = 4;
enum SlowSlot { kSlSpread = kZ, kSlMapX, kSlMapY, kSlLoud };

inline int64_t slowFloorDiv (int64_t a, int64_t b) { const int64_t q = a / b; return (a % b != 0 && ((a < 0) != (b < 0))) ? q - 1 : q; }
inline int slowMod (int64_t a, int64_t b) { return (int) (a - slowFloorDiv (a, b) * b); }

/** where beat number `beat` (counted from the host's or the slow clock's zero) falls in its bar, phrase and form */
struct SlowPos { int beat = 0, bar = 0, phrase = 0; };
inline SlowPos slowPos (int64_t beat, int beatsPerBar)
{
    const int bpb = std::clamp (beatsPerBar, 1, 16);
    const int64_t bar = slowFloorDiv (beat, bpb);
    return { slowMod (beat, bpb), slowMod (bar, kBarsPerPhrase), slowMod (slowFloorDiv (bar, kBarsPerPhrase), kPhrasesPerForm) };
}
inline void slowPhase (int64_t beat, int beatsPerBar, float* ph)
{
    const auto p = slowPos (beat, beatsPerBar);
    const float tp = 6.28318530718f, bpb = (float) std::clamp (beatsPerBar, 1, 16);
    ph[0] = std::sin (tp * p.beat / bpb);              ph[1] = std::cos (tp * p.beat / bpb);
    ph[2] = std::sin (tp * p.bar / kBarsPerPhrase);    ph[3] = std::cos (tp * p.bar / kBarsPerPhrase);
    ph[4] = std::sin (tp * p.phrase / kPhrasesPerForm); ph[5] = std::cos (tp * p.phrase / kPhrasesPerForm);
}

/** where a latent sits on the constellation, continuously: a soft best-matching position over the three nearest nodes */
inline void slowMapPos (const SOM& som, const float* z, float& u, float& v)
{
    float best[3] = { 1e30f, 1e30f, 1e30f }; int bi[3] = { 0, 0, 0 };
    for (int n = 0; n < kSom * kSom; ++n)
    {
        float d = 0; const float* w = som.w.data() + (size_t) n * kZ;
        for (int j = 0; j < kZ; ++j) { const float e = w[j] - z[j]; d += e * e; }
        for (int k = 0; k < 3; ++k) if (d < best[k]) { for (int q = 2; q > k; --q) { best[q] = best[q - 1]; bi[q] = bi[q - 1]; } best[k] = d; bi[k] = n; break; }
    }
    float su = 0, sv = 0, ws = 0;
    for (int k = 0; k < 3; ++k) { const float w = std::exp (-(best[k] - best[0]) * 2); su += w * (bi[k] % kSom) / (kSom - 1.0f); sv += w * (bi[k] / kSom) / (kSom - 1.0f); ws += w; }
    u = ws > 0 ? su / ws : 0.5f; v = ws > 0 ? sv / ws : 0.5f;
}

/** a summary from running sums over a beat: n latents (sum, sum of squares) and their standardised loudness */
inline void slowSummary (const double* sumZ, const double* sumZ2, double sumLoud, int n, const SOM& som, float* s)
{
    const double k = 1.0 / std::max (1, n);
    double var = 0;
    for (int j = 0; j < kZ; ++j) { const double m = sumZ[j] * k; s[j] = (float) m; var += std::max (0.0, sumZ2[j] * k - m * m); }
    s[kSlSpread] = (float) std::log (std::sqrt (var / kZ) + 0.05);
    float u = 0.5f, v = 0.5f; slowMapPos (som, s, u, v);
    s[kSlMapX] = (u - 0.5f) * 4.0f; s[kSlMapY] = (v - 0.5f) * 4.0f;
    s[kSlLoud] = (float) std::clamp (sumLoud * k, -6.0, 6.0);
    for (int j = 0; j < kSlowS; ++j) if (! std::isfinite (s[j])) s[j] = 0;
}

// ---- the network ------------------------------------------------------------------------------------------------------
struct SlowNet
{
    GRU gru; Dense head; ParamSet ps;
    void init (uint32_t seed)
    {
        std::mt19937 rng (seed);
        gru.init (kSlowIn, kSlowH, rng); head.init (kSlowH, 2 * kSlowS, Act::Linear, rng, 0.1f);
        ps = {}; gru.reg (ps); head.reg (ps);
    }
    using Seq = std::vector<std::array<float, kSlowS>>;
    using PhSeq = std::vector<std::array<float, kSlowPh>>;
    struct Result { double nll = 0, mse = 0, base = 0; };   // mse and base: the mean latent only (what region comes next)
    /** s: [B][T+1] summaries, ph: [B][T+1] their phases. Step t sees s_t and the phase of t+1 and predicts s_{t+1}.
        Returns the mean Gaussian NLL per dimension, and the squared error of the predicted mean latent next to the
        "repeat the last summary" baseline's. Gradients are accumulated only when learn is true. */
    Result trainBatch (const std::vector<Seq>& s, const std::vector<PhSeq>& ph, bool learn = true)
    {
        const int B = (int) s.size(), T = (int) s[0].size() - 1;
        std::vector<Vec> x ((size_t) T, Vec ((size_t) B * kSlowIn));
        for (int t = 0; t < T; ++t)
            for (int r = 0; r < B; ++r)
            {
                float* row = x[(size_t) t].data() + (size_t) r * kSlowIn;
                std::copy (s[(size_t) r][(size_t) t].begin(), s[(size_t) r][(size_t) t].end(), row);
                std::copy (ph[(size_t) r][(size_t) t + 1].begin(), ph[(size_t) r][(size_t) t + 1].end(), row + kSlowS);
            }
        gru.forward (x, Vec ((size_t) B * kSlowH, 0.0f), B);
        std::vector<Vec> dH ((size_t) T, Vec ((size_t) B * kSlowH, 0.0f));
        Result R;
        const float k = 1.0f / (float) (B * T);
        for (int t = 0; t < T; ++t)
        {
            const float* o = head.forward (gru.hs[(size_t) t + 1].data(), B);
            Vec dO ((size_t) B * 2 * kSlowS);
            for (int r = 0; r < B; ++r)
                for (int j = 0; j < kSlowS; ++j)
                {
                    const float last = s[(size_t) r][(size_t) t][(size_t) j], y = s[(size_t) r][(size_t) t + 1][(size_t) j];
                    const float m = last + o[(size_t) r * 2 * kSlowS + j];
                    const float raw = o[(size_t) r * 2 * kSlowS + kSlowS + j], l = std::clamp (raw, -6.0f, 3.0f);
                    const float iv = std::exp (-l), e = y - m;
                    R.nll += 0.5 * (l + e * e * iv) / kSlowS;
                    if (j < kZ) { R.mse += (double) e * e / kZ; R.base += (double) (y - last) * (y - last) / kZ; }
                    dO[(size_t) r * 2 * kSlowS + j] = -e * iv * k / kSlowS;
                    dO[(size_t) r * 2 * kSlowS + kSlowS + j] = (raw > -6.0f && raw < 3.0f) ? 0.5f * (1 - e * e * iv) * k / kSlowS : 0.0f;
                }
            if (learn) head.backward (dO.data(), dH[(size_t) t].data());
        }
        if (learn) gru.backward (dH);
        R.nll /= (double) (B * T); R.mse /= (double) (B * T); R.base /= (double) (B * T);
        return R;
    }
    /** one step (audio thread): h updated; the predicted next summary's mean and log variance */
    void step (const float* s, const float* phNext, float* h, float* mean, float* logvar) const
    {
        float in[kSlowIn]; std::copy (s, s + kSlowS, in); std::copy (phNext, phNext + kSlowPh, in + kSlowS);
        gru.step (in, h);
        float o[2 * kSlowS]; head.infer (h, o);
        for (int j = 0; j < kSlowS; ++j) { mean[j] = s[j] + o[j]; logvar[j] = std::clamp (o[kSlowS + j], -6.0f, 3.0f); }
    }
    bool finite() const { return ps.list.empty() ? true : ps.finite(); }
    /** an inference copy: no training caches, no parameter list (it points into the trainer's copy) */
    void stripInto (SlowNet& d) const
    {
        d.gru = gru; d.head = head;
        for (auto* v : { &d.gru.xs, &d.gru.hs, &d.gru.zs, &d.gru.rs, &d.gru.ns, &d.gru.uhn }) v->clear();
        d.head.X.clear(); d.head.Y.clear(); d.ps = {};
    }
};

/** what the audio side runs: the network and how far it has come */
struct SlowSnap
{
    SlowNet net; uint64_t steps = 0; float skill = 0; bool valid = false;
    bool ready() const { return valid && steps >= 40; }
};

// ---- what an instance sends once a beat ---------------------------------------------------------------------------------
struct SlowItem
{
    float x[kSlowK][kFeat] {};   // raw (unstandardised) features of kSlowK frames spread over the beat
    float cond[kCond] {};
    int64_t beat = 0; int bpb = 4;
    bool learn = false;          // the whole beat was heard and may be learned from (otherwise: a break in the run)
};

/** single-producer single-consumer ring (as the brain's own; kept here so this header stands alone) */
template <typename T, size_t Cap>
struct SlowSpsc
{
    std::array<T, Cap> buf {};
    std::atomic<size_t> head { 0 }, tail { 0 };
    bool push (const T& v)
    {
        const size_t h = head.load (std::memory_order_relaxed), n = (h + 1) % Cap;
        if (n == tail.load (std::memory_order_acquire)) return false;
        buf[h] = v; head.store (n, std::memory_order_release); return true;
    }
    bool pop (T& v)
    {
        const size_t t = tail.load (std::memory_order_relaxed);
        if (t == head.load (std::memory_order_acquire)) return false;
        v = buf[t]; tail.store ((t + 1) % Cap, std::memory_order_release); return true;
    }
};

// ---- the trainer's side ---------------------------------------------------------------------------------------------------
class SlowTrainer
{
public:
    using Ring = SlowSpsc<SlowItem, 64>;
    struct Entry { SlowItem it; std::array<float, kSlowS> s {}; std::array<float, kSlowPh> ph {}; };
    struct Window { std::array<Entry, kSlowT + 1> e; };

    // measured, for the UI and the tests (written by the trainer thread)
    std::atomic<uint64_t> steps { 0 }, items { 0 }, windows { 0 }, resets { 0 };
    std::atomic<float> nll { 0 }, trainSkill { 0 }, heldSkill { 0 }, heldMse { 0 }, heldBase { 0 }, heldNll { 0 };
    std::atomic<int> heldN { 0 };

    void init (uint32_t seed)
    {
        net.init (seed); opt = {}; opt.lr = 1e-3f;
        seqs.init (160); held.clear(); held.reserve (kHeld); heldPos = 0; refreshPos = 0; seen = 0;
        steps = 0; items = 0; windows = 0; nll = 0; trainSkill = 0; heldSkill = 0; heldMse = 0; heldBase = 0; heldNll = 0; heldN = 0;
        std::lock_guard<std::mutex> l (feedLock);
        for (auto& r : runs) r.run.clear();
    }
    std::shared_ptr<Ring> addFeeder()
    {
        auto r = std::make_shared<Ring>();
        std::lock_guard<std::mutex> l (feedLock); runs.push_back ({ r, {}, 0 }); runs.back().run.reserve (kSlowT + 1); return r;
    }
    void removeFeeder (const std::shared_ptr<Ring>& r)
    {
        std::lock_guard<std::mutex> l (feedLock);
        runs.erase (std::remove_if (runs.begin(), runs.end(), [&] (const Run& x) { return x.ring == r; }), runs.end());
    }

    /** take what the instances sent (trainer thread, model lock held): encode, extend each instance's run, cut windows */
    int drain (const VAE& vae, const RunningNorm& feat, const SOM& som)
    {
        std::lock_guard<std::mutex> l (feedLock);
        int got = 0; SlowItem it;
        for (auto& R : runs)
            while (R.ring->pop (it))
            {
                ++got; ++items;
                if (! finiteItem (it)) { R.run.clear(); continue; }
                if (! it.learn || (! R.run.empty() && it.beat != R.last + 1)) R.run.clear();
                R.last = it.beat;
                if (! it.learn) continue;
                Entry e; e.it = it; encode (e, vae, feat, som);
                R.run.push_back (e);
                if ((int) R.run.size() == kSlowT + 1)
                {
                    Window w; std::copy (R.run.begin(), R.run.end(), w.e.begin());
                    ++windows;
                    if (++seen % 10 == 0) { if ((int) held.size() < kHeld) held.push_back (w); else held[(size_t) (heldPos++ % kHeld)] = w; heldN = (int) held.size(); }
                    else seqs.add (w);
                    R.run.erase (R.run.begin(), R.run.begin() + 8);   // stride 8
                }
            }
        return got;
    }

    /** one optimiser step on 8 windows (trainer thread, model lock held). Re-encodes one stored window first. */
    bool trainStep (const VAE& vae, const RunningNorm& feat, const SOM& som, float plasticity, std::mt19937& rng)
    {
        if (seqs.items.size() < 8 || plasticity <= 0) return false;
        refresh (seqs.items[(size_t) (refreshPos++ % seqs.items.size())], vae, feat, som);
        if (! held.empty() && refreshPos % 4 == 0) refresh (held[(size_t) ((refreshPos / 4) % held.size())], vae, feat, som);
        std::vector<SlowNet::Seq> s (8, SlowNet::Seq (kSlowT + 1)); std::vector<SlowNet::PhSeq> ph (8, SlowNet::PhSeq (kSlowT + 1));
        for (int b = 0; b < 8; ++b)
        {
            const auto& w = seqs.items[(size_t) (rng() % seqs.items.size())];
            for (int t = 0; t <= kSlowT; ++t) { s[(size_t) b][(size_t) t] = w.e[(size_t) t].s; ph[(size_t) b][(size_t) t] = w.e[(size_t) t].ph; }
        }
        opt.lr = 1e-3f * std::clamp (plasticity, 0.0f, 4.0f);
        net.ps.zeroGrad();
        const auto R = net.trainBatch (s, ph, true);
        opt.step (net.ps);
        if (! net.ps.finite() || ! std::isfinite (R.nll)) { net.init ((uint32_t) (rng() | 1)); opt = {}; opt.lr = 1e-3f; ++resets; return false; }
        ++steps;
        const float a = steps < 20 ? 0.3f : 0.03f;
        nll = (float) ((1 - a) * nll.load() + a * R.nll);
        if (R.base > 1e-9) trainSkill = (float) ((1 - a) * trainSkill.load() + a * (1.0 - R.mse / R.base));
        if (steps % 25 == 0) evaluate();
        return true;
    }

    /** the held-out windows (never trained on): the network's next-region error next to "repeat the last summary" */
    void evaluate()
    {
        if (held.size() < 2) return;
        std::vector<SlowNet::Seq> s; std::vector<SlowNet::PhSeq> ph;
        for (auto& w : held)
        {
            s.emplace_back (kSlowT + 1); ph.emplace_back (kSlowT + 1);
            for (int t = 0; t <= kSlowT; ++t) { s.back()[(size_t) t] = w.e[(size_t) t].s; ph.back()[(size_t) t] = w.e[(size_t) t].ph; }
        }
        const auto R = net.trainBatch (s, ph, false);
        heldMse = (float) R.mse; heldBase = (float) R.base; heldNll = (float) R.nll;
        heldSkill = R.base > 1e-9 ? (float) (1.0 - R.mse / R.base) : 0.0f;
    }

    void publish (SlowSnap& d) const { net.stripInto (d.net); d.steps = steps; d.skill = heldN.load() >= 2 ? heldSkill.load() : trainSkill.load(); d.valid = true; }
    bool finite() const { return net.ps.finite(); }
    void repair (uint32_t seed) { net.init (seed); opt = {}; opt.lr = 1e-3f; ++resets; }

    // persistence: the weights only (the windows are rebuilt from what is heard)
    void weightsTo (Vec& v) const { net.ps.copyWeightsTo (v); }
    bool weightsFrom (const Vec& v, uint64_t st) { if (v.size() != net.ps.count()) return false; net.ps.setWeightsFrom (v); steps = st; return true; }
    size_t paramCount() const { return net.ps.count(); }
    size_t bytes() const { return (seqs.items.capacity() + held.capacity()) * sizeof (Window) + net.ps.count() * sizeof (float) * 4; }

    /** a summary per entry from its frames, with the encoder, statistics and map as they are now */
    static void encode (Entry& e, const VAE& vae, const RunningNorm& feat, const SOM& som)
    {
        double sz[kZ] {}, sz2[kZ] {}, sl = 0;
        for (int k = 0; k < kSlowK; ++k)
        {
            float xs[kFeat]; feat.apply (e.it.x[k], xs); for (auto& v : xs) v = std::clamp (v, -6.0f, 6.0f);
            float mu[kZ]; vae.encode (xs, e.it.cond, mu);
            for (int j = 0; j < kZ; ++j) { sz[j] += mu[j]; sz2[j] += (double) mu[j] * mu[j]; }
            sl += xs[kLoud];
        }
        slowSummary (sz, sz2, sl, kSlowK, som, e.s.data());
        slowPhase (e.it.beat, e.it.bpb, e.ph.data());
    }

    SlowNet net;   // (the trainer's own: training caches and Adam moments)

private:
    static constexpr int kHeld = 32;
    struct Run { std::shared_ptr<Ring> ring; std::vector<Entry> run; int64_t last = 0; };
    static bool finiteItem (const SlowItem& it)
    {
        for (int k = 0; k < kSlowK; ++k) for (int i = 0; i < kFeat; ++i) if (! std::isfinite (it.x[k][i])) return false;
        for (float c : it.cond) if (! std::isfinite (c)) return false;
        return true;
    }
    static void refresh (Window& w, const VAE& vae, const RunningNorm& feat, const SOM& som) { for (auto& e : w.e) encode (e, vae, feat, som); }
    Adam opt;
    Reservoir<Window> seqs; std::vector<Window> held; size_t heldPos = 0, refreshPos = 0; uint64_t seen = 0;
    std::vector<Run> runs; std::mutex feedLock;
};
} // namespace ns::ml
