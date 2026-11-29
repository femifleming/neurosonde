// Neurosonde 1.2's neural convolution reverb, tablet-sized. The impulse response is written by the network:
// the brain thread builds each partition's spectrum straight from the decoded spectral envelope (random phase,
// magnitude = the envelope, decaying per bin: low bins ring longer, voiced sound rings longer), a different phase
// per side for width. The audio thread runs a uniformly partitioned convolution (overlap-save, B = 512, N = 1024,
// up to 48 partitions = 0.56 s) on the mid of the synthesis and crossfades for one block when a new IR arrives.
#pragma once
#include "Dsp.h"
#include <atomic>
#include <cstring>
#include <vector>

namespace tf
{
struct NeuroConv
{
    static constexpr int B = 512, N = 1024, K = N / 2 + 1, P = 48;
    RealFFT fft;
    std::vector<float> H[2][2];          // [buffer][side]: P partitions x K complex
    std::atomic<int> cur { 0 };          // the buffer the audio thread uses
    std::atomic<bool> fresh { false };   // the other buffer holds a new IR
    std::vector<float> X;                // input spectra history: P x K complex
    int xpos = 0, used = 24;             // ring position, partitions in use
    float inBuf[N] = {}, outL[B] = {}, outR[B] = {};
    int fill = 0, outPos = 0;
    float spec[N + 2], acc[2][N + 2], tmp[N], prevOut[2][B] = {};
    Rng rng { 0x51ce };

    void init()
    {
        fft.init(N);
        for (auto& b : H) for (auto& s : b) s.assign((size_t)P * K * 2, 0.0f);
        X.assign((size_t)P * K * 2, 0.0f);
    }

    /** brain thread: write the next IR from an envelope in dB at K bins (relative), a decay (s) and how many partitions */
    void write(const float* envDb, float decaySec, float voicing, int parts)
    {
        const int nb = 1 - cur.load();
        parts = clampi(parts, 2, P);
        for (int side = 0; side < 2; ++side)
        {
            std::vector<float>& h = H[nb][side];
            double energy = 0;
            for (int p = 0; p < P; ++p)
            {
                float* hp = &h[(size_t)p * K * 2];
                if (p >= parts) { std::memset(hp, 0, sizeof(float) * K * 2); continue; }
                const float t = (p + 0.5f) * B / 44100.0f;
                for (int k = 0; k < K; ++k)
                {
                    const float f = k * 44100.0f / N;
                    const float tau = decaySec * (0.5f + 0.5f * voicing) / (1.0f + f / 3000.0f);   // highs die first
                    const float mag = dbToGain(0.5f * envDb[k]) * std::exp(-t / std::max(0.02f, tau));
                    const float ph = rng.uni() * kTwoPi;
                    hp[2 * k] = mag * std::cos(ph);
                    hp[2 * k + 1] = mag * std::sin(ph);
                    energy += (double)mag * mag;
                }
            }
            // normalise: a unit impulse in gives a tail of about -6 dB energy
            const float g = (float)(0.5 / std::sqrt(std::max(1e-12, energy / K)));
            for (auto& v : h) v *= g;
        }
        used = parts;
        fresh.store(true, std::memory_order_release);
    }

    void accumulate(const std::vector<float>& h, float* out)
    {
        std::memset(out, 0, sizeof(float) * (N + 2));
        for (int p = 0; p < used; ++p)
        {
            const float* x = &X[(size_t)(((xpos - p) % P + P) % P) * K * 2];
            const float* hp = &h[(size_t)p * K * 2];
            for (int k = 0; k < K; ++k)
            {
                const float a = x[2 * k], b = x[2 * k + 1], c = hp[2 * k], d = hp[2 * k + 1];
                out[2 * k] += a * c - b * d;
                out[2 * k + 1] += a * d + b * c;
            }
        }
    }

    void block()
    {
        // overlap-save: the last N inputs -> spectrum into the history
        fft.forward(inBuf, spec);
        xpos = (xpos + 1) % P;
        std::memcpy(&X[(size_t)xpos * K * 2], spec, sizeof(float) * K * 2);
        const bool swap = fresh.exchange(false, std::memory_order_acquire);
        const int c = cur.load();
        for (int side = 0; side < 2; ++side)
        {
            accumulate(H[c][side], acc[side]);
            fft.inverse(acc[side], tmp);
            float* o = side == 0 ? outL : outR;
            std::memcpy(o, tmp + B, sizeof(float) * B);
        }
        if (swap)
        {
            const int nc = 1 - c;
            for (int side = 0; side < 2; ++side)
            {
                accumulate(H[nc][side], acc[side]);
                fft.inverse(acc[side], tmp);
                float* o = side == 0 ? outL : outR;
                for (int i = 0; i < B; ++i) { const float t = (float)i / B; o[i] = o[i] * (1 - t) + tmp[B + i] * t; }
            }
            cur.store(nc);
        }
        std::memmove(inBuf, inBuf + B, sizeof(float) * B);
    }

    /** audio thread: mono in, stereo wet out (latency B) */
    void process(const float* in, float* l, float* r, int n)
    {
        for (int i = 0; i < n; ++i)
        {
            inBuf[B + fill] = in[i];
            l[i] = outL[fill];
            r[i] = outR[fill];
            if (++fill == B) { fill = 0; block(); }
        }
    }

    void clear() { std::fill(X.begin(), X.end(), 0.0f); std::memset(inBuf, 0, sizeof(inBuf)); std::memset(outL, 0, sizeof(outL)); std::memset(outR, 0, sizeof(outR)); }
};
}
