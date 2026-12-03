// Oneirophone listening: the routed input's pitch, for the ear tone to follow (tablet addition, not in the
// desktop Model.h). YIN (de Cheveigne & Kawahara 2002) on a 4x decimated mono window; the lag search of one
// analysis is spread over the hop, so every audio block costs about the same (no every-other-block spike).
// Allocation free, no locks: runs on the audio thread. Inner loops use 4-lane vectors (NEON on the tablet).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstring>

namespace oneiro
{
struct PitchTracker
{
    static constexpr int D = 4;                     // decimation: analysis at 11025 Hz
    static constexpr float SRD = 44100.0f / D;
    static constexpr int TAPS = 32;                 // anti-alias FIR (evaluated only at the kept samples)
    static constexpr int MAXIN = 1024;              // longest push() handled in one piece (longer ones are split)
    static constexpr int W = 192;                   // integration window (17 ms), multiple of 8
    static constexpr int MINLAG = 10, MAXLAG = 160; // 1100 Hz .. 69 Hz
    static constexpr int FRAME = W + MAXLAG;        // decimated samples one analysis reads (32 ms)
    static constexpr int HOP = 256;                 // decimated samples between analyses (23 ms)
    static constexpr int RING = 512;                // power of two >= FRAME
    static constexpr float DIP = 0.15f;             // YIN absolute threshold (first dip below it wins)
    static constexpr float SILENT_MS = 3.2e-6f;     // mean square of the window below this (-55 dBFS) = no pitch

    // the last finished analysis
    float hz = 0, conf = 0;
    unsigned seq = 0;

    PitchTracker() { design(); reset(); }

    void reset()
    {
        phase = 0; rw = 0; fill = 0; since = 0; busy = false; lag = 0; carry = 0;
        hz = 0; conf = 0;
        std::memset(ring, 0, sizeof ring);
        std::memset(buf, 0, sizeof buf);
    }

    // x: n mono samples at 44.1 kHz, finite and bounded (the caller sanitises). True when an analysis finished.
    bool push(const float* x, int n)
    {
        bool done = false;
        while (n > MAXIN) { done |= push(x, MAXIN); x += MAXIN; n -= MAXIN; }
        // [the last TAPS-1 input samples | x]: the FIR runs on it at every D-th position only
        std::memcpy(buf + (TAPS - 1), x, sizeof(float) * (size_t)n);
        int i = (D - 1 - phase); // first kept position in x
        for (; i < n; i += D)
        {
            const float* w = buf + i; // window buf[i .. i + TAPS - 1] ends at x[i]
            f4 s0 = 0, s1 = 0;
            for (int k = 0; k < TAPS; k += 8)
            {
                f4 a0, a1;
                std::memcpy(&a0, w + k, 16); std::memcpy(&a1, w + k + 4, 16);
                s0 += a0 * h4[k / 4]; s1 += a1 * h4[k / 4 + 1];
            }
            const f4 s = s0 + s1;
            ring[rw] = s.x + s.y + s.z + s.w;
            rw = (rw + 1) & (RING - 1);
            if (fill < FRAME) ++fill;
            ++since;
        }
        phase = (phase + n) % D;
        std::memmove(buf, buf + n, sizeof(float) * (TAPS - 1));

        if (!busy && since >= HOP && fill >= FRAME) done |= begin();
        if (busy)
        {
            // MAXLAG lags per HOP*D input samples, carried over between calls
            carry += (float)MAXLAG * (float)n / (float)(HOP * D);
            int k = (int)carry + 1;
            carry -= (float)(k - 1);
            for (; k > 0 && lag <= MAXLAG; --k, ++lag) d[lag] = diff(lag);
            if (lag > MAXLAG) { finish(); done = true; }
        }
        return done;
    }

private:
    typedef float f4 __attribute__((ext_vector_type(4)));

    // windowed sinc (Blackman), cut-off 2.4 kHz, unity DC gain; reversed so the window's last tap meets the newest sample
    void design()
    {
        float h[TAPS], sum = 0;
        const float fc = 2400.0f / 44100.0f, mid = 0.5f * (TAPS - 1);
        for (int k = 0; k < TAPS; ++k)
        {
            const float t = (float)k - mid, x = 6.2831853f * fc * t;
            const float sinc = std::fabs(t) < 1e-6f ? 6.2831853f * fc : std::sin(x) / t;
            const float win = 0.42f - 0.5f * std::cos(6.2831853f * k / (TAPS - 1)) + 0.08f * std::cos(12.566371f * k / (TAPS - 1));
            h[k] = sinc * win;
            sum += h[k];
        }
        for (int k = 0; k < TAPS; ++k) { const float v = h[TAPS - 1 - k] / sum; h4[k / 4][k % 4] = v; }
    }

    // snapshot the newest FRAME samples; a silent window finishes at once (no lag search)
    bool begin()
    {
        since = std::min(since - HOP, HOP);
        const int start = rw - FRAME;
        float e = 0;
        for (int j = 0; j < FRAME; ++j)
        {
            const float v = ring[(start + j) & (RING - 1)];
            frame[j] = v;
            e += v * v;
        }
        if (!(e / FRAME >= SILENT_MS)) { hz = 0; conf = 0; ++seq; return true; }
        busy = true; lag = 1; carry = 0; d[0] = 0;
        return false;
    }

    // d(tau) = sum over the window of (x[j] - x[j + tau])^2, four lanes at a time
    float diff(int tau) const
    {
        f4 s0 = 0, s1 = 0;
        const float* a = frame;
        const float* b = frame + tau;
        for (int j = 0; j < W; j += 8)
        {
            f4 x0, x1, y0, y1;
            std::memcpy(&x0, a + j, 16); std::memcpy(&x1, a + j + 4, 16);
            std::memcpy(&y0, b + j, 16); std::memcpy(&y1, b + j + 4, 16);
            const f4 e0 = x0 - y0, e1 = x1 - y1;
            s0 += e0 * e0; s1 += e1 * e1;
        }
        const f4 s = s0 + s1;
        return s.x + s.y + s.z + s.w;
    }

    void finish()
    {
        busy = false;
        ++seq;
        float dp[MAXLAG + 1];
        dp[0] = 1;
        float sum = 0;
        for (int t = 1; t <= MAXLAG; ++t) { sum += d[t]; dp[t] = sum > 1e-20f ? d[t] * (float)t / sum : 1.0f; }
        int best = -1;
        for (int t = MINLAG; t <= MAXLAG; ++t)
            if (dp[t] < DIP)
            {
                while (t < MAXLAG && dp[t + 1] < dp[t]) ++t;
                best = t;
                break;
            }
        if (best < 0)
        {
            best = MINLAG;
            for (int t = MINLAG + 1; t <= MAXLAG; ++t) if (dp[t] < dp[best]) best = t;
        }
        float shift = 0;
        if (best > 1 && best < MAXLAG)
        {
            const float a = d[best - 1], b = d[best], c = d[best + 1], den = a - 2.0f * b + c;
            if (den > 1e-20f) shift = std::max(-1.0f, std::min(1.0f, 0.5f * (a - c) / den));
        }
        const float c = 1.0f - dp[best];
        conf = std::isfinite(c) ? std::max(0.0f, std::min(1.0f, c)) : 0.0f;
        const float h = SRD / ((float)best + shift);
        hz = std::isfinite(h) ? h : 0.0f;
        if (hz <= 0) conf = 0;
        // a dip still falling at the longest lag is a period beyond the range (bass, a mix): not a pitch
        if (best >= MAXLAG - 1) conf = 0;
    }

    f4 h4[TAPS / 4] = {};
    float buf[TAPS - 1 + MAXIN + 8] = {};
    int phase = 0, rw = 0, fill = 0, since = 0;
    float ring[RING];
    alignas(16) float frame[FRAME + 8] = {};
    float d[MAXLAG + 1] = {};
    int lag = 0;
    bool busy = false;
    float carry = 0;
};
} // namespace oneiro
