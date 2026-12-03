// Neurosonde — the neural convolution reverb, on the master next to the nebula. Its impulse response is not a file
// someone recorded: the network writes it, live, from what it decodes as it trains —
//   the spectrum of the tail   the decoded mel envelope (what the network thinks the sound is)
//   how each band decays       a length, darkened or brightened by the decoded brightness, bent band by band by z
//   rings in the tail          the decoded pitch and harmonic distribution (a tonal room, when the sound is voiced)
//   early reflections          six taps placed and signed by the latent z
// A background thread writes a new response every `rate` seconds (unless frozen); the convolver crossfades to it.
// Stereo (Neurosonde: two decorrelated responses) or four channels (Neurogrande: first-order ambisonics, W Y Z X,
// a diffuse field). Uniformly partitioned overlap-save convolution, 256-sample blocks (latency 256 samples, wet only).
// JUCE-free; the audio path never allocates or blocks.
#pragma once
#include "Synths.h"
#include <thread>
#include <condition_variable>
#include <mutex>
#include <atomic>
#include <random>

namespace ns::dsp
{
class NeuralConvolver
{
public:
    static constexpr int B = 256, N = 2 * B, K = N / 2 + 1, kMaxCh = 4;

    ~NeuralConvolver() { stop(); }

    /** allocates (call with audio stopped) */
    void prepare (float sampleRate, float maxSeconds = 4.0f)
    {
        stop();
        sr = sampleRate;
        maxParts = (int) std::ceil (maxSeconds * sr / B) + 1;
        fft.init (N);
        for (auto& set : H) for (auto& ch : set) { ch.re.assign ((size_t) maxParts * K, 0.0f); ch.im.assign ((size_t) maxParts * K, 0.0f); }
        parts.fill (0);
        fdlRe.assign ((size_t) maxParts * K, 0.0f); fdlIm.assign ((size_t) maxParts * K, 0.0f); fdlPos = 0;
        inBuf.assign (N, 0.0f); inFill = 0;
        for (auto& o : outBuf) o.assign (B, 0.0f); outPos = 0;
        X.assign (K, {}); Y.assign (K, {}); y.assign (N, 0.0f); yOld.assign (N, 0.0f); accRe.assign (K, 0.0f); accIm.assign (K, 0.0f); accRe2 = accRe; accIm2 = accIm;
        for (auto& c : irView) c.assign (1024, 0.0f);
        active.store (0); fading = false; fadePos = 0; pending.store (-1); free_[0].store (false); free_[1].store (true);
        generation.store (0);
        quit = false;
        worker = std::thread ([this] { run(); });
    }
    void stop()
    {
        { std::lock_guard<std::mutex> l (m); quit = true; }
        cv.notify_all();
        if (worker.joinable()) worker.join();
    }

    // ---- settings (any thread)
    std::atomic<float> lengthSec { 2.0f }, rateSec { 2.0f }, preDelayMs { 10.0f };
    std::atomic<bool> frozen { false };
    std::atomic<int> channels { 2 };          // 2 stereo, 4 first-order ambisonics
    void regenerate() { forceNew.store (true); cv.notify_all(); }

    /** the network's latest output (audio thread, every hop: a try-lock copy, never blocks) */
    void setSeed (const Control& c)
    {
        std::unique_lock<std::mutex> l (seedLock, std::try_to_lock);
        if (! l.owns_lock()) return;
        std::copy (c.mel, c.mel + kMel, seed.mel.begin()); std::copy (c.harm, c.harm + kHarm, seed.harm.begin()); std::copy (c.z, c.z + kZ, seed.z.begin());
        seed.f0 = c.f0; seed.voicing = c.voicing; seed.centroid = c.centroid; seed.flatness = c.flatness; seed.loud = c.loud; seed.valid = true;
    }

    /** realtime: mono in, the wet response into outs[0..nOut) (written, not added) */
    void process (const float* in, float* const* outs, int nOut, int n)
    {
        nOut = std::min (nOut, kMaxCh);
        for (int i = 0; i < n; ++i)
        {
            inBuf[(size_t) (B + inFill)] = in[i];
            for (int c = 0; c < nOut; ++c) outs[c][i] = outBuf[(size_t) c][(size_t) outPos];
            ++outPos;
            if (++inFill == B) { block (nOut); inFill = 0; outPos = 0; }
        }
    }

    // ---- for the editor (message thread)
    uint64_t generationCount() const { return generation.load(); }
    uint64_t rejectedCount() const { return rejected.load(); }
    double lastSeconds() const { return lastGenSeconds.load(); }
    /** the current response's envelope per channel (1024 points over its length, dB), and its length in seconds */
    void view (std::array<std::vector<float>, kMaxCh>& env, float& seconds, int& nCh) const
    {
        std::lock_guard<std::mutex> l (viewLock);
        env = irView; seconds = viewSeconds; nCh = viewCh;
    }
    /** the current response itself (for saving it as a file) */
    void current (std::vector<std::vector<float>>& ir) const { std::lock_guard<std::mutex> l (viewLock); ir = lastIr; }

private:
    struct Spectra { std::vector<float> re, im; };
    struct Seed
    {
        std::array<float, kMel> mel {}; std::array<float, kHarm> harm {}; std::array<float, kZ> z {};
        float f0 = 220, voicing = 0, centroid = 1000, flatness = 0.1f, loud = -60; bool valid = false;
    };

    // ---- the convolution (overlap-save, uniform partitions)
    void block (int nOut)
    {
        // [previous block | this block] -> spectrum -> into the frequency-domain delay line
        fft.forward (inBuf.data(), X.data());
        std::copy (inBuf.begin() + B, inBuf.end(), inBuf.begin());
        fdlPos = (fdlPos + 1) % maxParts;
        float* fr = fdlRe.data() + (size_t) fdlPos * K; float* fi = fdlIm.data() + (size_t) fdlPos * K;
        for (int j = 0; j < K; ++j) { fr[j] = X[(size_t) j].real(); fi[j] = X[(size_t) j].imag(); }
        // a new response waiting: crossfade to it
        if (! fading) if (const int p = pending.load(); p >= 0) { fadeFrom = active.load(); active.store (p); pending.store (-1); fading = true; fadePos = 0; }
        const int fadeBlocks = std::max (1, (int) (0.4f * sr / B));
        for (int c = 0; c < nOut; ++c)
        {
            convolve (active.load(), c, accRe, accIm);
            if (fading) convolve (fadeFrom, c, accRe2, accIm2);
            for (int j = 0; j < K; ++j) Y[(size_t) j] = { accRe[(size_t) j], accIm[(size_t) j] };
            fft.inverse (Y.data(), y.data());
            float* o = outBuf[(size_t) c].data();
            if (fading)
            {
                std::vector<float>& y2 = yOld;   // (sized by prepare)
                for (int j = 0; j < K; ++j) Y[(size_t) j] = { accRe2[(size_t) j], accIm2[(size_t) j] };
                fft.inverse (Y.data(), y2.data());
                for (int i = 0; i < B; ++i)
                {
                    const float g = std::clamp ((fadePos * B + i) / (float) (fadeBlocks * B), 0.0f, 1.0f), e = 0.5f - 0.5f * std::cos ((float) M_PI * g);
                    o[i] = y[(size_t) (B + i)] * e + y2[(size_t) (B + i)] * (1 - e);
                }
            }
            else std::copy (y.begin() + B, y.end(), o);
        }
        if (fading && ++fadePos >= fadeBlocks) { fading = false; free_[(size_t) fadeFrom].store (true); cv.notify_all(); }
    }
    void convolve (int set, int c, std::vector<float>& aRe, std::vector<float>& aIm) const
    {
        std::fill (aRe.begin(), aRe.end(), 0.0f); std::fill (aIm.begin(), aIm.end(), 0.0f);
        const int np = parts[(size_t) set];
        const auto& h = H[(size_t) set][(size_t) c];
        float* __restrict ar = aRe.data(); float* __restrict ai = aIm.data();
        for (int k = 0; k < np; ++k)
        {
            const int d = (fdlPos - k + maxParts) % maxParts;
            const float* __restrict xr = fdlRe.data() + (size_t) d * K; const float* __restrict xi = fdlIm.data() + (size_t) d * K;
            const float* __restrict hr = h.re.data() + (size_t) k * K; const float* __restrict hi = h.im.data() + (size_t) k * K;
            for (int j = 0; j < K; ++j) { ar[j] += hr[j] * xr[j] - hi[j] * xi[j]; ai[j] += hr[j] * xi[j] + hi[j] * xr[j]; }
        }
    }

    // ---- writing responses (the worker thread)
    void run()
    {
        std::vector<std::vector<float>> ir;
        RealFFT gfft; gfft.init (N);
        std::vector<float> seg (N); std::vector<std::complex<float>> S (K);
        double last = -1e9;
        while (true)
        {
            std::unique_lock<std::mutex> l (m);
            cv.wait_for (l, std::chrono::milliseconds (50), [this] { return quit || forceNew.load(); });
            if (quit) return;
            l.unlock();
            const double now = std::chrono::duration<double> (std::chrono::steady_clock::now().time_since_epoch()).count();
            const bool force = forceNew.exchange (false);
            if (! force && (frozen.load() || now - last < rateSec.load())) continue;
            Seed s; { std::lock_guard<std::mutex> sl (seedLock); s = seed; }
            if (! s.valid && ! force) continue;
            // a free set to write into (the one not playing and not fading out)
            int target = -1; for (int k = 0; k < 2; ++k) if (free_[(size_t) k].load() && k != active.load() && pending.load() < 0) target = k;
            if (target < 0) continue;
            const int nCh = std::clamp (channels.load(), 1, kMaxCh);
            write (s, nCh, ir);
            {   // (1.3) a response with a non-finite sample is never installed (nor drawn: it crashed the view in 1.2)
                bool ok = true;
                for (int c = 0; c < nCh && ok; ++c) for (float x : ir[(size_t) c]) if (! std::isfinite (x)) { ok = false; break; }
                if (! ok) { rejected.fetch_add (1); continue; }
            }
            free_[(size_t) target].store (false);
            int np = 0;
            for (int c = 0; c < kMaxCh; ++c)
            {
                auto& h = H[(size_t) target][(size_t) c];
                const auto& src = ir[(size_t) std::min (c, nCh - 1)];
                np = std::min (maxParts, (int) ((src.size() + B - 1) / B));
                for (int k = 0; k < np; ++k)
                {
                    std::fill (seg.begin(), seg.end(), 0.0f);
                    for (int i = 0; i < B && k * B + i < (int) src.size(); ++i) seg[(size_t) i] = src[(size_t) (k * B + i)] * (c < nCh ? 1.0f : 0.0f);
                    gfft.forward (seg.data(), S.data());
                    for (int j = 0; j < K; ++j) { h.re[(size_t) k * K + j] = S[(size_t) j].real(); h.im[(size_t) k * K + j] = S[(size_t) j].imag(); }
                }
            }
            parts[(size_t) target] = np;
            pending.store (target);
            generation.fetch_add (1); lastGenSeconds.store (now); last = now;
            // the view
            {
                std::lock_guard<std::mutex> vl (viewLock);
                viewCh = nCh; viewSeconds = (float) ir[0].size() / sr;
                for (int c = 0; c < nCh; ++c)
                {
                    auto& v = irView[(size_t) c]; const auto& src = ir[(size_t) c]; const size_t per = std::max<size_t> (1, src.size() / v.size());
                    for (size_t p = 0; p < v.size(); ++p) { double e = 0; for (size_t q = p * per; q < std::min (src.size(), (p + 1) * per); ++q) e += src[q] * src[q]; v[p] = (float) (10 * std::log10 (e / per + 1e-14)); }
                }
                lastIr = ir; lastIr.resize ((size_t) nCh);
            }
        }
    }

    /** the response the network describes */
    void write (const Seed& s, int nCh, std::vector<std::vector<float>>& ir)
    {
        const float len = std::clamp (lengthSec.load(), 0.1f, std::min (4.0f, (maxParts - 1) * B / sr));
        const int L = (int) (len * sr), pre = (int) (std::clamp (preDelayMs.load(), 0.0f, 200.0f) * 0.001f * sr);
        const int total = std::min ((maxParts - 1) * B, L + pre);
        ir.assign ((size_t) nCh, std::vector<float> ((size_t) total, 0.0f));
        const uint64_t gen = generation.load();
        // the spectral envelope of the tail: the decoded mel bands, made relative (its shape, not its loudness)
        float melMax = -200; for (float v : s.mel) melMax = std::max (melMax, v);
        auto envAt = [&] (float hz)
        {
            const float mel = 2595.0f * std::log10 (1 + hz / 700.0f), melTop = 2595.0f * std::log10 (1 + (sr * 0.5f) / 700.0f);
            const float pos = std::clamp (mel / melTop * (kMel - 1), 0.0f, (float) (kMel - 1)); const int a = (int) pos; const float f = pos - a;
            const float db = s.mel[(size_t) a] * (1 - f) + s.mel[(size_t) std::min (kMel - 1, a + 1)] * f - melMax;
            return std::pow (10.0f, std::max (-60.0f, db) / 20.0f);
        };
        // decay per frequency: -60 dB at ~85% of the length; highs die sooner, less so when the sound is bright; z bends it
        const float rt = len * 0.85f, bright = std::clamp (std::log2 (std::max (100.0f, s.centroid) / 1000.0f) * 0.25f + 0.5f, 0.0f, 1.0f);
        auto rtAt = [&] (float hz)
        {
            const float oct = std::log2 (std::max (40.0f, hz) / 250.0f);
            const float zb = s.z[(size_t) std::clamp ((int) (oct * 2) + 4, 0, kZ - 1)];
            return std::clamp (rt * (1.0f - std::max (0.0f, oct) * (0.12f - 0.08f * bright)) * std::exp (0.18f * zb), 0.05f, 8.0f);
        };
        // rings: the decoded harmonics at the decoded pitch, when voiced (a fine frame: 4096 points, 12 Hz bins at 48 kHz)
        constexpr int NG = 4096, KG = NG / 2 + 1;
        const float ringAmt = std::clamp (s.voicing, 0.0f, 1.0f) * 0.6f;
        const int hop = NG / 4, frames = total / hop + 6;
        std::vector<float> win (NG); for (int i = 0; i < NG; ++i) win[(size_t) i] = 0.5f - 0.5f * std::cos (2 * (float) M_PI * i / NG);
        std::vector<float> frame (NG); std::vector<std::complex<float>> S (KG);
        std::vector<float> mag (KG), decay (KG);
        for (int j = 0; j < KG; ++j)
        {
            const float hz = (float) j * sr / NG;
            float a = envAt (hz);
            if (ringAmt > 0 && s.f0 > 30)
                for (int h = 0; h < kHarm; ++h) { const float fh = s.f0 * (h + 1); if (fh > sr * 0.45f) break; const float d = (hz - fh) / (sr / NG); a += ringAmt * s.harm[(size_t) h] * 12 * std::exp (-0.5f * d * d); }
            mag[(size_t) j] = a; decay[(size_t) j] = std::pow (10.0f, -3.0f * (hop / sr) / rtAt (hz));   // per hop
        }
        RealFFT g; g.init (NG);
        for (int c = 0; c < nCh; ++c)
        {
            std::mt19937 rng ((uint32_t) (gen * 7919u + (uint64_t) c * 104729u + 17u)); std::uniform_real_distribution<float> ph (0, 2 * (float) M_PI);
            auto& out = ir[(size_t) c];
            std::vector<float> m2 = mag;
            for (int t = 0; t < frames; ++t)
            {
                for (int j = 0; j < KG; ++j) { S[(size_t) j] = std::polar (m2[(size_t) j], ph (rng)); m2[(size_t) j] *= decay[(size_t) j]; }
                S[0] = { S[0].real(), 0 }; S[(size_t) KG - 1] = { S[(size_t) KG - 1].real(), 0 };
                g.inverse (S.data(), frame.data());
                const int at = pre + t * hop - NG / 2;
                for (int i = 0; i < NG; ++i) { const int k = at + i; if (k >= pre && k < total) out[(size_t) k] += frame[(size_t) i] * win[(size_t) i]; }
            }
            // a soft onset (no click at the start of the tail)
            for (int i = 0; i < std::min (total - pre, (int) (0.004f * sr)); ++i) out[(size_t) (pre + i)] *= (float) i / (0.004f * sr);
            // early reflections: six taps placed by z (5..70 ms), each channel a little apart, scaled to the tail (a
            // tap stands out of it in time, but carries little of its energy: the tail keeps its colour)
            double te = 0; const int tn = std::min (total - pre, (int) (0.1f * sr));
            for (int i = 0; i < tn; ++i) te += (double) out[(size_t) (pre + i)] * out[(size_t) (pre + i)];
            const float tailRms = (float) std::sqrt (te / std::max (1, tn));
            for (int k = 0; k < 6; ++k)
            {
                const float zz = s.z[(size_t) k], ms = 5 + 65 * (0.5f + 0.5f * std::tanh (zz * 0.7f)) + 1.3f * c * (k + 1);
                const int at = pre + (int) (ms * 0.001f * sr);
                if (at < total) out[(size_t) at] += (zz >= 0 ? 1.0f : -1.0f) * 4.0f * tailRms * std::exp (-ms / 45.0f);
            }
        }
        // ambisonic first order: X Y Z carry the diffuse field at 1/sqrt(3) of W (SN3D)
        if (nCh == 4) for (int c = 1; c < 4; ++c) for (auto& v : ir[(size_t) c]) v *= 0.577f;
        // the same energy whatever the network says (the mix sets the level)
        double e = 0; for (auto& v : ir[0]) e += (double) v * v;
        const float k = (float) (0.35 / std::sqrt (e + 1e-12));
        for (auto& ch : ir) for (auto& v : ch) v *= k;
    }

    float sr = 48000; int maxParts = 1;
    RealFFT fft;
    std::array<std::array<Spectra, kMaxCh>, 2> H; std::array<int, 2> parts {};
    std::vector<float> fdlRe, fdlIm; int fdlPos = 0;
    std::vector<float> inBuf, y, yOld, accRe, accIm, accRe2, accIm2; int inFill = 0, outPos = 0;
    std::array<std::vector<float>, kMaxCh> outBuf;
    std::vector<std::complex<float>> X, Y;
    std::atomic<int> active { 0 }; int fadeFrom = 1, fadePos = 0; bool fading = false;
    std::atomic<int> pending { -1 }; std::array<std::atomic<bool>, 2> free_ {};
    std::thread worker; std::mutex m; std::condition_variable cv; bool quit = false; std::atomic<bool> forceNew { false };
    std::mutex seedLock; Seed seed;
    mutable std::mutex viewLock; std::array<std::vector<float>, kMaxCh> irView; float viewSeconds = 0; int viewCh = 2; std::vector<std::vector<float>> lastIr;
    std::atomic<uint64_t> generation { 0 }; std::atomic<uint64_t> rejected { 0 }; std::atomic<double> lastGenSeconds { 0 };
};
} // namespace ns::dsp
