// Neurosonde 1.2's neural convolution reverb, tablet-sized. The impulse response is written by the network:
// the brain thread builds each partition's spectrum straight from the decoded spectral envelope (random phase,
// magnitude = the envelope, decaying per bin: low bins ring longer, voiced sound rings longer), a different phase
// per side for width. The audio thread runs a uniformly partitioned convolution (overlap-save, B = 1024, N = 2048,
// up to 24 partitions = 0.56 s) on the mid of the synthesis and crossfades for one partition when a new IR arrives.
// Cost: the older partitions (they only need spectra already in the history) are summed halfway through each
// partition, the newest one at its end, so no block carries the whole convolution; both sides in one pass.
#pragma once
#include "Dsp.h"
#include <atomic>
#include <cstring>
#include <vector>

namespace tf
{
struct NeuroConv
{
    static constexpr int B = 1024, N = 2 * B, K = N / 2 + 1, P = 24;
    // spectra are kept split (K real parts, then K imaginary, padded to KP): the multiply-adds run 4 bins at a time
    static constexpr int KP = (K + 3) & ~3;
    RealFFT fft, wfft;                   // the audio thread's, the brain thread's (write)
    float wt[N], wbuf[N + 2];
    std::vector<float> H[2][2];         // [buffer][side]: P partitions x (KP re, KP im)
    std::atomic<int> cur { 0 };          // the buffer the audio thread uses
    // the other buffer: 0 free for the brain thread, 1 holds a new IR, 2 the audio thread is reading it (swapping)
    std::atomic<int> next { 0 };
    std::vector<float> X;                // input spectra history: P x (KP re, KP im)
    int xpos = 0, used = 12;             // ring position, partitions in use
    float inBuf[N] = {}, outL[B] = {}, outR[B] = {};
    int fill = 0;
    float spec[N + 2], acc[2][2 * KP] = {}, accN[2][2 * KP] = {}, tmp[N], wspec[N + 2];
    static void split2(const float* inter, float* soa) { for (int k = 0; k < K; ++k) { soa[k] = inter[2 * k]; soa[KP + k] = inter[2 * k + 1]; } }
    static void join2(const float* soa, float* inter) { for (int k = 0; k < K; ++k) { inter[2 * k] = soa[k]; inter[2 * k + 1] = soa[KP + k]; } }
    Rng rng { 0x51ce };

    void init()
    {
        fft.init(N);
        wfft.init(N);
        for (auto& b : H) for (auto& s : b) s.assign((size_t)P * KP * 2, 0.0f);
        X.assign((size_t)P * KP * 2, 0.0f);
    }

    /** brain thread: write the next IR from an envelope in dB at K bins (relative), a decay (s) and how many
        partitions; skipped (false) while the audio thread still has the last one pending */
    bool write(const float* envDb, float decaySec, float voicing, int parts)
    {
        if (next.load(std::memory_order_acquire) != 0) return false;
        const int nb = 1 - cur.load();
        parts = clampi(parts, 2, P);
        for (int side = 0; side < 2; ++side)
        {
            std::vector<float>& h = H[nb][side];
            double energy = 0;
            for (int p = 0; p < P; ++p)
            {
                float* hs = &h[(size_t)p * KP * 2];
                if (p >= parts) { std::memset(hs, 0, sizeof(float) * KP * 2); continue; }
                float* hp = wbuf; // the brain thread's own (wspec is the audio thread's)
                const float t = (p + 0.5f) * B / 44100.0f;
                for (int k = 0; k < K; ++k)
                {
                    const float f = k * 44100.0f / N;
                    const float tau = decaySec * (0.5f + 0.5f * voicing) / (1.0f + f / 3000.0f);   // highs die first
                    const float mag = dbToGain(0.5f * envDb[k]) * std::exp(-t / std::max(0.02f, tau));
                    const float ph = rng.uni() * kTwoPi;
                    hp[2 * k] = mag * std::cos(ph);
                    hp[2 * k + 1] = mag * std::sin(ph);
                }
                // a partition is B samples of the IR: random phase spreads it over all N, which overlap-save would fold
                // back (sound ahead of time, a texture that moves with the block). Keep its own B samples.
                wfft.inverse(hp, wt);
                std::memset(wt + B, 0, sizeof(float) * (N - B));
                wfft.forward(wt, hp);
                for (int k = 0; k < K; ++k) energy += (double)hp[2 * k] * hp[2 * k] + (double)hp[2 * k + 1] * hp[2 * k + 1];
                split2(hp, hs);
            }
            // normalise: a unit impulse in gives a tail of about -6 dB energy
            const float g = (float)(0.5 / std::sqrt(std::max(1e-12, energy / K)));
            for (auto& v : h) v *= g;
        }
        usedNext = parts;
        next.store(1, std::memory_order_release);
        return true;
    }
    int usedNext = 12;

    /** out[side] (+)= sum over partitions p0..p1-1 of history[xp - p] x H[p], both sides in one pass */
    void accumulate(const std::vector<float>* h, float (*out)[2 * KP], int xp, int p0, int p1, bool add)
    {
        if (!add) { std::memset(out[0], 0, sizeof(float) * 2 * KP); std::memset(out[1], 0, sizeof(float) * 2 * KP); }
        float* __restrict o0r = out[0]; float* __restrict o0i = out[0] + KP;
        float* __restrict o1r = out[1]; float* __restrict o1i = out[1] + KP;
        for (int p = p0; p < p1; ++p)
        {
            const float* __restrict xr = &X[(size_t)(((xp - p) % P + P) % P) * KP * 2];
            const float* __restrict xi = xr + KP;
            const float* __restrict ar = &h[0][(size_t)p * KP * 2];
            const float* __restrict ai = ar + KP;
            const float* __restrict br = &h[1][(size_t)p * KP * 2];
            const float* __restrict bi = br + KP;
            for (int k = 0; k < KP; ++k)
            {
                const float a = xr[k], b = xi[k];
                o0r[k] += a * ar[k] - b * ai[k];
                o0i[k] += a * ai[k] + b * ar[k];
                o1r[k] += a * br[k] - b * bi[k];
                o1i[k] += a * bi[k] + b * br[k];
            }
        }
    }

    bool swapping = false;
    int usedSwap = 12;
    // the older partitions (p >= 1) of the NEXT output only read spectra already in the history (the next spectrum
    // goes to xpos + 1, partition p reads history[xpos + 1 - p]), so they are summed early, in two halves: right after
    // an output (1 .. split) and halfway through the partition (split + 1 .. used - 1); the end adds partition 0.
    // With the FFTs as they are, the balance is best with none after the output.
    static int split(int) { return 0; } // the end already carries three FFTs: every older partition goes to the midpoint

    void startTail()
    {
        swapping = next.load(std::memory_order_acquire) == 1;
        if (swapping) { next.store(2, std::memory_order_release); usedSwap = usedNext; }
        const int c = cur.load();
        accumulate(H[c], acc, xpos + 1, 1, 1 + split(used), false);
        if (swapping) accumulate(H[1 - c], accN, xpos + 1, 1, 1 + split(usedSwap), false);
    }

    void midway()
    {
        const int c = cur.load();
        accumulate(H[c], acc, xpos + 1, 1 + split(used), used, true);
        if (swapping) accumulate(H[1 - c], accN, xpos + 1, 1 + split(usedSwap), usedSwap, true);
    }

    /** a partition's end: its spectrum, the newest partition, the output; then the next output's first half */
    void boundary()
    {
        fft.forward(inBuf, spec);
        xpos = (xpos + 1) % P;
        split2(spec, &X[(size_t)xpos * KP * 2]);
        const int c = cur.load();
        accumulate(H[c], acc, xpos, 0, 1, true);
        for (int side = 0; side < 2; ++side)
        {
            join2(acc[side], wspec);
            fft.inverse(wspec, tmp);
            std::memcpy(side == 0 ? outL : outR, tmp + B, sizeof(float) * B);
        }
        if (swapping)
        {
            const int nc = 1 - c;
            accumulate(H[nc], accN, xpos, 0, 1, true);
            for (int side = 0; side < 2; ++side)
            {
                join2(accN[side], wspec);
                fft.inverse(wspec, tmp);
                float* o = side == 0 ? outL : outR;
                for (int i = 0; i < B; ++i) { const float t = (float)i / B; o[i] = o[i] * (1 - t) + tmp[B + i] * t; }
            }
            cur.store(nc);
            used = usedSwap;
            swapping = false;
            next.store(0, std::memory_order_release);
        }
        std::memmove(inBuf, inBuf + B, sizeof(float) * B);
        startTail();
    }

    /** audio thread: mono in, stereo wet out (latency B) */
    void process(const float* in, float* l, float* r, int n)
    {
        for (int i = 0; i < n; ++i)
        {
            inBuf[B + fill] = in[i];
            l[i] = outL[fill];
            r[i] = outR[fill];
            ++fill;
            if (fill == B / 2) midway();
            else if (fill == B) { fill = 0; boundary(); }
        }
    }

    void clear() { std::fill(X.begin(), X.end(), 0.0f); std::memset(acc, 0, sizeof(acc)); std::memset(accN, 0, sizeof(accN)); std::memset(inBuf, 0, sizeof(inBuf)); std::memset(outL, 0, sizeof(outL)); std::memset(outR, 0, sizeof(outR)); }
};
}
