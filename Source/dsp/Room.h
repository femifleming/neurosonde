// Neurosonde — what room the input was in, measured blind from the signal every 10 ms (12 room features):
//   0  RT60 (s), broadband        1  RT60 below 500 Hz        2  RT60 above 2 kHz       (free decays: after a peak,
//   3  EDT (s): the first 10 dB of the decays, as RT60           a run of falling frames, a line fitted to the dB)
//   4  direct-to-reverberant ratio (dB): the onset's first 10 ms against what follows over 300 ms
//   5  C50 clarity (dB): the first 50 ms of an onset against the rest
//   6  first reflection delay (ms) and 7 its strength: the first autocorrelation peak of the signal between 2 and 60 ms
//   8  reflection density: how many autocorrelation peaks stand out between 2 and 80 ms (0..1)
//   9  diffuseness of the tails: 1 - |L/R correlation| while the sound decays
//   10 tail roughness: how grainy the decays are (deviation from the fitted line, dB)
//   11 room size estimate (m): from the reflection delay and the reverb time (Sabine, a shoebox)
// Values are held between measurements (a room does not change between two decays), and each estimate is the median
// of the last few, so one odd decay does not move it. JUCE-free.
#pragma once
#include "Analysis.h"

namespace ns::dsp
{
constexpr int kRoomF = 12;

class RoomAnalyser
{
public:
    void prepare (double sampleRate)
    {
        sr = (float) sampleRate; hop = std::max (64, (int) std::lround (sampleRate * 0.01));
        // the autocorrelation: the last N samples, zero-padded to 2N (no wrap-around), power spectrum, inverse
        fft.init (2 * N); inv.init (4 * N);   // (inv's complex FFT has 2N points)
        win.assign (N, 0); for (int i = 0; i < N; ++i) win[(size_t) i] = 0.5f - 0.5f * std::cos (2 * (float) M_PI * i / (N - 1));
        buf.assign (N, 0); x.assign (2 * N, 0); X.assign (N + 1, {}); C.assign (2 * N, {});
        kLow = 1 - std::exp (-2 * (float) M_PI * 500.0f / sr); kHigh = 1 - std::exp (-2 * (float) M_PI * 2000.0f / sr);
        lowLp = highHp = highLp = 0; pos = sinceHop = 0; hops = 0;
        for (auto& d : dec) { d = {}; d.e.reserve (320); }
        f = defaults(); have = false;
        for (auto& h : hist) h = {};
        onsetAge = -1; prevE = -120; eL = eR = eLR = 0;
    }
    static std::array<float, kRoomF> defaults() { return { 0.6f, 0.7f, 0.5f, 0.55f, 6, 3, 12, 0.2f, 0.2f, 0.5f, 1.5f, 6 }; }
    /** stereo in (either may be the same pointer); calls onFrame (features, valid) every hop */
    template <typename Cb> void push (const float* l, const float* r, int n, Cb&& onFrame)
    {
        for (int i = 0; i < n; ++i)
        {
            const float m = 0.5f * (l[i] + r[i]);
            buf[(size_t) pos] = m; pos = (pos + 1) % N;
            // band energies: a one-pole split at ~500 Hz / ~2 kHz
            lowLp += kLow * (m - lowLp);
            highLp += kHigh * (m - highLp); const float hi = m - highLp;
            accE += m * m; accLo += lowLp * lowLp; accHi += hi * hi;
            accL += l[i] * l[i]; accR += r[i] * r[i]; accLR += l[i] * r[i];
            if (++sinceHop >= hop) { sinceHop = 0; frame(); onFrame (f, have); }
        }
    }
    const std::array<float, kRoomF>& features() const { return f; }
    bool valid() const { return have; }

private:
    static constexpr int N = 4096;
    struct Decay { std::vector<float> e; bool on = false; float peak = -120, runMin = 0, sm = -120; };   // (e reserved once: no allocation while running)
    struct Hist { std::array<float, 9> v {}; int n = 0, w = 0; bool empty() const { return n == 0; } };
    void frame()
    {
        ++hops;
        const float h = (float) hop;
        const float E = 10 * std::log10 (accE / h + 1e-14f), Elo = 10 * std::log10 (accLo / h + 1e-14f), Ehi = 10 * std::log10 (accHi / h + 1e-14f);
        const double c = accLR / std::sqrt (accL * accR + 1e-24);
        accE = accLo = accHi = 0; const double sL = accL, sR = accR; accL = accR = accLR = 0;
        const float bandE[3] = { E, Elo, Ehi };
        // free decays per band
        for (int b = 0; b < 3; ++b)
        {
            auto& d = dec[(size_t) b];
            // the level, lightly smoothed in dB (frame-to-frame fluctuation of a noisy tail must not end a decay)
            const float raw = bandE[b];
            d.sm = raw > d.sm + 6 ? raw : 0.6f * d.sm + 0.4f * raw;
            const float e = d.sm;
            if (! d.on)
            {
                if (e > d.peak) d.peak = e; else d.peak -= 0.05f;   // a slowly falling peak tracker (slower than any decay worth measuring)
                if (e < d.peak - 1.0f && e > -80) { d.on = true; d.e.clear(); d.e.push_back (d.peak); d.e.push_back (e); d.runMin = e; }
            }
            else
            {
                // a decay goes on while the level stays near its lowest so far: a new onset (a jump of 3 dB above it),
                // the noise floor or 3 s end it
                // (the lower envelope is kept: tonal tails beat by several dB, the envelope under them decays at the room's rate)
                // a decay ends at a new event: the level back up near where the decay began, or a jump of 15 dB
                const bool newEvent = (raw > d.e.front() - 3.0f && raw > d.runMin + 6.0f) || raw > d.runMin + 15.0f;
                if (! newEvent && e > -95 && d.e.size() < 310) { d.runMin = std::min (d.runMin, e); d.e.push_back (d.runMin); if (b == 0) tailCorr (c, sL, sR); }
                else { finishDecay (b); d.on = false; d.peak = raw; d.sm = raw; }
            }
        }
        // onsets: direct-to-reverberant and clarity from what follows a jump of 9 dB
        if (E > prevE + 9 && E > -60) { onsetAge = 0; eDirect = 0; e50 = 0; eLate = 0; }
        if (onsetAge >= 0)
        {
            const double lin = std::pow (10.0, E / 10.0);
            if (onsetAge < 1) eDirect += lin;
            if (onsetAge < 5) e50 += lin; else eLate += lin;
            if (++onsetAge >= 30)
            {
                if (eLate > 1e-12) { push (4, (float) std::clamp (10 * std::log10 (eDirect / (e50 - eDirect + eLate + 1e-12)), -20.0, 30.0));
                                     push (5, (float) std::clamp (10 * std::log10 (e50 / eLate), -15.0, 30.0)); }
                onsetAge = -1;
            }
        }
        prevE = E;
        // reflections: autocorrelation of the last 4096 samples, every 4th hop, when there is sound
        if (hops % 4 == 0 && E > -65) reflections();
        for (int k = 0; k < kRoomF; ++k) if (! hist[(size_t) k].empty()) f[(size_t) k] = median (hist[(size_t) k]);
        // size: Sabine for a shoebox of proportions 1 : 0.78 : 0.39 — V/S from RT60 = 0.161 V / (S a), a ≈ 0.25;
        // blended with the first reflection's path (a wall at c·t/2)
        {
            const float rt = f[0], refl = f[6] * 0.001f * 343.0f * 0.5f;
            const float sabine = std::clamp (rt * 0.25f / 0.161f * 6.0f / 1.0f * 0.33f, 1.0f, 60.0f);   // ≈ 6 V/S for this shape
            f[11] = std::clamp (0.5f * sabine + 0.5f * std::clamp (refl * 2, 1.0f, 60.0f), 1.0f, 60.0f);
        }
        have = have || ! hist[0].empty() || ! hist[6].empty();
    }
    void tailCorr (double c, double sL, double sR)
    {
        if (sL < 1e-12 || sR < 1e-12) return;
        tailC = 0.9 * tailC + 0.1 * std::abs (c);
        if (hops % 10 == 0) push (9, (float) std::clamp (1.0 - tailC, 0.0, 1.0));
    }
    void finishDecay (int b)
    {
        auto& e = dec[(size_t) b].e;
        if (e.size() < 8) return;
        float lowest = e.front(); for (float v : e) lowest = std::min (lowest, v);
        if (e.front() - lowest < 10) return;   // too shallow to say anything
        // fit a line from 10 dB below the peak (past the direct sound) to the end (or -40 dB), least squares
        const float top = e.front();
        int i0 = 0; while (i0 < (int) e.size() && e[(size_t) i0] > top - 10) ++i0;
        int i1 = (int) e.size(); for (int i = i0; i < (int) e.size(); ++i) if (e[(size_t) i] < top - 40) { i1 = i; break; }
        if (i1 - i0 < 5 || e[(size_t) i0] - e[(size_t) (i1 - 1)] < 8) return;   // at least 8 dB of decay in the fitted part
        double sx = 0, sy = 0, sxx = 0, sxy = 0; const int n = i1 - i0;
        for (int i = i0; i < i1; ++i) { const double t = i * 0.01, y = e[(size_t) i]; sx += t; sy += y; sxx += t * t; sxy += t * y; }
        const double slope = (n * sxy - sx * sy) / (n * sxx - sx * sx + 1e-12);   // dB / s
        if (slope > -2) return;
        const float rt = (float) std::clamp (-60.0 / slope, 0.08, 12.0);
        push (b, rt);
        if (b == 0)
        {
            // EDT from the first 10 dB, and the roughness of the decay around its line
            int j = 1; while (j < (int) e.size() && e[(size_t) j] > top - 10) ++j;
            if (j >= 2) push (3, (float) std::clamp (6.0 * j * 0.01, 0.05, 12.0));
            const double icpt = (sy - slope * sx) / n; double dev = 0;
            for (int i = i0; i < i1; ++i) dev += std::abs (e[(size_t) i] - (icpt + slope * i * 0.01));
            push (10, (float) std::clamp (dev / n, 0.0, 12.0));
        }
    }
    void reflections()
    {
        for (int i = 0; i < N; ++i) x[(size_t) i] = buf[(size_t) ((pos + i) % N)] * win[(size_t) i];
        std::fill (x.begin() + N, x.end(), 0.0f);
        fft.forward (x.data(), X.data());
        // the power spectrum, mirrored into a full 2N-point complex spectrum, inverse-transformed: the autocorrelation
        for (int k = 0; k <= N; ++k) C[(size_t) k] = { std::norm (X[(size_t) k]), 0.0f };
        for (int k = N + 1; k < 2 * N; ++k) C[(size_t) k] = C[(size_t) (2 * N - k)];
        inv.cfft (C.data(), true);
        const float r0 = C[0].real();
        if (! (r0 > 1e-12f)) return;
        const int k0 = std::max (2, (int) (0.002f * sr)), kMax = std::min (N - 1, (int) (0.08f * sr));
        float best = 0; int bestLag = -1, peaks = 0;
        for (int k = k0 + 1; k < kMax; ++k)
        {
            const float a = C[(size_t) (k - 1)].real() / r0, b = C[(size_t) k].real() / r0, c = C[(size_t) (k + 1)].real() / r0;
            if (b > a && b >= c && b > 0.12f)
            {
                ++peaks;
                if (bestLag < 0 && k * 1000.0f / sr < 60) { best = b; bestLag = k; }
            }
        }
        if (bestLag > 0) { push (6, bestLag * 1000.0f / sr); push (7, std::clamp (best, 0.0f, 1.0f)); }
        push (8, std::clamp (peaks / 40.0f, 0.0f, 1.0f));
    }
    void push (int k, float v)
    {
        auto& h = hist[(size_t) k];
        h.v[(size_t) h.w] = v; h.w = (h.w + 1) % 9; h.n = std::min (9, h.n + 1);
    }
    static float median (const Hist& h)
    {
        std::array<float, 9> t = h.v; std::sort (t.begin(), t.begin() + h.n); return t[(size_t) (h.n / 2)];
    }

    float sr = 48000; int hop = 480, pos = 0, sinceHop = 0; uint64_t hops = 0;
    float kLow = 0.065f, kHigh = 0.23f;   // one-pole coefficients for ~500 Hz and ~2 kHz (the split only needs to be rough)
    float lowLp = 0, highHp = 0, highLp = 0;
    double accE = 0, accLo = 0, accHi = 0, accL = 0, accR = 0, accLR = 0, tailC = 0, eL = 0, eR = 0, eLR = 0;
    std::array<Decay, 3> dec {};
    int onsetAge = -1; float prevE = -120; double eDirect = 0, e50 = 0, eLate = 0;
    RealFFT fft; RealFFTPortable inv; std::vector<float> win, buf, x; std::vector<std::complex<float>> X, C;
    std::array<Hist, kRoomF> hist {};
    std::array<float, kRoomF> f {}; bool have = false;
};
} // namespace ns::dsp
