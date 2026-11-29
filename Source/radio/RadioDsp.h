// Neurosonde radio — the receiver's signal chain, JUCE-free and realtime-safe (nothing allocates after prepare).
// Complex IQ at the server rate (KiwiSDR: ~12 kHz) goes through: noise blanker -> passband (complex FIR with
// free lo/hi edges, crossfaded when they move) -> demodulator (AM, AM sync, LSB, USB, CW, FM) -> autonotch
// (LMS line enhancer) -> noise reduction (STFT Wiener with a minimum-statistics noise floor) -> AGC ->
// squelch -> volume. Then an adaptive-ratio windowed-sinc resampler takes it to the host rate, steered by a
// clock-recovery loop on the FIFO fill so the stream never drifts or glitches. Also the S-meter and S-units.
#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace ns::radio::dsp
{
using cf = std::complex<float>;
constexpr double kPi = 3.14159265358979323846;
constexpr double kTwoPi = 2.0 * kPi;

inline float flushDenormal (float x) noexcept { return (x > -1.0e-20f && x < 1.0e-20f) ? 0.0f : x; }
inline float finiteOr0 (float x) noexcept { return std::isfinite (x) ? x : 0.0f; }
inline float dbToGain (float db) noexcept { return std::pow (10.0f, db * 0.05f); }
inline float powerToDb (float p) noexcept { return 10.0f * std::log10 (std::max (p, 1.0e-20f)); }
/** one-pole smoothing coefficient for a time constant in seconds */
inline float onePole (double seconds, double rate) noexcept
{
    return seconds <= 0 ? 1.0f : (float) (1.0 - std::exp (-1.0 / (seconds * rate)));
}

//==============================================================================
enum class Mode : int { AM = 0, AMsync, LSB, USB, CW, FM, Count };
inline const char* modeName (Mode m) noexcept
{
    static const char* n[] = { "AM", "AMsync", "LSB", "USB", "CW", "FM" };
    const int i = (int) m;
    return (i >= 0 && i < (int) Mode::Count) ? n[i] : "AM";
}
inline Mode modeFromName (const char* s) noexcept
{
    for (int i = 0; i < (int) Mode::Count; ++i)
    {
        const char* a = modeName ((Mode) i); const char* b = s; bool eq = true;
        for (; *a || *b; ++a, ++b)
            if (std::tolower ((unsigned char) *a) != std::tolower ((unsigned char) *b)) { eq = false; break; }
        if (eq) return (Mode) i;
    }
    return Mode::AM;
}

/** passband edges in Hz relative to the dial frequency (CW: relative to the carrier, heard at the BFO pitch) */
struct Passband { float lo = -4500, hi = 4500; };
inline Passband defaultPassband (Mode m) noexcept
{
    switch (m)
    {
        case Mode::AM:     return { -4500.0f, 4500.0f };
        case Mode::AMsync: return { -4500.0f, 4500.0f };
        case Mode::LSB:    return { -2700.0f, -300.0f };
        case Mode::USB:    return { 300.0f, 2700.0f };
        case Mode::CW:     return { -250.0f, 250.0f };
        case Mode::FM:     return { -5500.0f, 5500.0f };
        default:           return {};
    }
}

enum class AgcMode : int { Off = 0, Fast, Slow, Manual, Count };
inline const char* agcName (AgcMode a) noexcept
{
    static const char* n[] = { "off", "fast", "slow", "manual" };
    const int i = (int) a;
    return (i >= 0 && i < (int) AgcMode::Count) ? n[i] : "off";
}

//==============================================================================
/** S-units: S9 = -73 dBm, 6 dB per unit (HF convention). "S0".."S9", then "S9+NN". */
inline float sUnitsOf (float dBm) noexcept { return 9.0f + (dBm + 73.0f) / 6.0f; }
inline void sUnitsText (float dBm, char* out, size_t size) noexcept
{
    if (size == 0) return;
    if (! std::isfinite (dBm)) { std::snprintf (out, size, "--"); return; }
    if (dBm > -73.0f + 0.5f) std::snprintf (out, size, "S9+%d", (int) std::lround (dBm + 73.0f));
    else std::snprintf (out, size, "S%d", (int) std::clamp (std::floor (sUnitsOf (dBm) + 0.5f), 0.0f, 9.0f));
}

/** S-meter: a value, a peak that holds then falls, and a ring of history at a fixed rate (10 Hz). Single writer. */
struct SMeter
{
    static constexpr int kHistory = 600;
    float value = -127.0f, peak = -127.0f;
    std::array<float, kHistory> history {};
    int head = 0, filled = 0;
    double holdLeft = 0, sinceTick = 0;
    float tickMax = -200.0f;

    SMeter() { history.fill (-127.0f); }
    void push (float dBm, double dtSeconds) noexcept
    {
        if (! std::isfinite (dBm)) return;
        value = dBm;
        if (dBm >= peak) { peak = dBm; holdLeft = 1.5; }
        else if ((holdLeft -= dtSeconds) <= 0) peak = std::max (dBm, peak - (float) (10.0 * dtSeconds));   // 10 dB/s fall
        tickMax = std::max (tickMax, dBm);
        sinceTick += dtSeconds;
        while (sinceTick >= 0.1)
        {
            sinceTick -= 0.1;
            history[(size_t) head] = tickMax > -199.0f ? tickMax : dBm;
            head = (head + 1) % kHistory; filled = std::min (filled + 1, kHistory);
            tickMax = -200.0f;
        }
    }
    /** oldest first, n <= kHistory */
    void copyHistory (float* dst, int n) const noexcept
    {
        n = std::clamp (n, 0, kHistory);
        for (int i = 0; i < n; ++i) dst[i] = history[(size_t) ((head - n + i + 2 * kHistory) % kHistory)];
    }
};

//==============================================================================
/** Impulse noise blanker on |IQ|: blanks a short window around samples far above the running average. */
struct NoiseBlanker
{
    static constexpr int kDelay = 8;
    std::array<cf, kDelay> line {};
    int w = 0, blank = 0, run = 0;
    float avg = 0.0f, threshold = 8.0f;     // times the average magnitude
    bool on = false;

    void reset() noexcept { line.fill ({}); w = blank = run = 0; avg = 0; }
    cf process (cf x) noexcept
    {
        const float m = std::abs (x);
        bool impulse = on && avg > 1.0e-9f && m > threshold * avg;
        if (impulse)
        {
            if (++run > 64) { avg = m; impulse = false; run = 0; }     // a sustained jump is a signal, not an impulse
            else blank = 2 * kDelay + 2;
        }
        else
        {
            run = 0;
            avg += 0.002f * (m - avg);
            avg = flushDenormal (avg);
        }
        const cf out = line[(size_t) w];
        line[(size_t) w] = x; w = (w + 1) % kDelay;
        if (blank > 0) { --blank; return {}; }
        return out;
    }
};

//==============================================================================
inline double besselI0 (double x) noexcept
{
    double sum = 1, term = 1; const double q = x * x / 4;
    for (int k = 1; k < 50; ++k) { term *= q / (double (k) * k); sum += term; if (term < sum * 1e-12) break; }
    return sum;
}
inline double kaiser (double t /* -1..1 */, double beta) noexcept
{
    const double a = 1 - t * t;
    return a <= 0 ? 0.0 : besselI0 (beta * std::sqrt (a)) / besselI0 (beta);
}

/** Complex FIR bandpass with arbitrary edges: a Kaiser-windowed lowpass shifted to the passband centre.
    When the edges move, a new set is designed and the two outputs are crossfaded, so nothing clicks. */
struct PassbandFilter
{
    static constexpr int N = 255, M = N / 2, kFade = 256;
    std::array<std::array<cf, N>, 2> h {};
    std::array<cf, 2 * N> hist {};
    int pos = 0, cur = 0, fadePos = -1;
    double rate = 12000;
    float lo = 0, hi = 0, wantLo = 0, wantHi = 0;
    bool pending = false;

    void prepare (double r, Passband pb) noexcept
    {
        rate = r; hist.fill ({}); pos = 0; fadePos = -1; pending = false;
        lo = wantLo = pb.lo; hi = wantHi = pb.hi;
        design (h[(size_t) cur], lo, hi);
    }
    void clampEdges (float& l, float& u) const noexcept
    {
        const float ny = (float) (rate * 0.5 * 0.98);
        l = std::clamp (l, -ny, ny); u = std::clamp (u, -ny, ny);
        if (u - l < 50.0f) { const float c = 0.5f * (u + l); l = c - 25.0f; u = c + 25.0f; }
    }
    void design (std::array<cf, N>& c, float l, float u) const noexcept
    {
        const double bw = 0.5 * (u - l) / rate, fc = 0.5 * (u + l) / rate;   // half-width and centre, cycles/sample
        double sum = 0;
        for (int n = 0; n < N; ++n)
        {
            const double t = n - M;
            const double s = t == 0 ? 2 * bw : std::sin (kTwoPi * bw * t) / (kPi * t);
            const double v = s * kaiser (t / (M + 1), 7.5);
            sum += v;
            // stored time-reversed (process() runs oldest-first), so the shift uses -t
            c[(size_t) n] = cf ((float) (v * std::cos (kTwoPi * fc * t)), (float) (-v * std::sin (kTwoPi * fc * t)));
        }
        const float g = sum > 1e-12 ? (float) (1.0 / sum) : 1.0f;     // unity gain at the passband centre
        for (auto& v : c) v *= g;
    }
    void setEdges (Passband pb) noexcept
    {
        clampEdges (pb.lo, pb.hi);
        if (pb.lo != wantLo || pb.hi != wantHi) { wantLo = pb.lo; wantHi = pb.hi; pending = true; }
    }
    static cf dot (const std::array<cf, N>& c, const cf* x) noexcept
    {
        float re = 0, im = 0;
        for (int k = 0; k < N; ++k)
        {
            const cf a = c[(size_t) k], b = x[k];
            re += a.real() * b.real() - a.imag() * b.imag();
            im += a.real() * b.imag() + a.imag() * b.real();
        }
        return { re, im };
    }
    cf process (cf x) noexcept
    {
        if (pending && fadePos < 0)
        {
            pending = false; lo = wantLo; hi = wantHi;
            design (h[(size_t) (1 - cur)], lo, hi);
            fadePos = 0;
        }
        hist[(size_t) pos] = hist[(size_t) (pos + N)] = x;
        // the last N samples, oldest first, are hist[pos + 1 .. pos + N]; the taps are stored reversed to match
        const cf* xs = &hist[(size_t) (pos + 1)];
        pos = (pos + 1) % N;
        cf y = dot (h[(size_t) cur], xs);
        if (fadePos >= 0)
        {
            const cf y2 = dot (h[(size_t) (1 - cur)], xs);
            const float a = (float) fadePos / kFade;
            y = y * (1.0f - a) + y2 * a;
            if (++fadePos >= kFade) { cur = 1 - cur; fadePos = -1; }
        }
        return y;
    }
};

//==============================================================================
/** Radix-2 complex FFT of fixed size (tables built in the constructor). */
template <int N>
struct FFT
{
    std::array<cf, N / 2> tw {};
    std::array<int, N> rev {};
    FFT()
    {
        int bits = 0; while ((1 << bits) < N) ++bits;
        for (int i = 0; i < N; ++i) { int r = 0; for (int b = 0; b < bits; ++b) if (i & (1 << b)) r |= 1 << (bits - 1 - b); rev[(size_t) i] = r; }
        for (int k = 0; k < N / 2; ++k) tw[(size_t) k] = cf ((float) std::cos (-kTwoPi * k / N), (float) std::sin (-kTwoPi * k / N));
    }
    void forward (cf* x) const noexcept
    {
        for (int i = 0; i < N; ++i) if (rev[(size_t) i] > i) std::swap (x[i], x[rev[(size_t) i]]);
        for (int len = 2; len <= N; len <<= 1)
        {
            const int half = len / 2, step = N / len;
            for (int i = 0; i < N; i += len)
                for (int j = 0; j < half; ++j)
                {
                    const cf u = x[i + j], v = x[i + j + half] * tw[(size_t) (j * step)];
                    x[i + j] = u + v; x[i + j + half] = u - v;
                }
        }
    }
    void inverse (cf* x) const noexcept
    {
        for (int i = 0; i < N; ++i) x[i] = std::conj (x[i]);
        forward (x);
        const float s = 1.0f / N;
        for (int i = 0; i < N; ++i) x[i] = std::conj (x[i]) * s;
    }
};

/** Noise reduction: 256-point STFT (sqrt-Hann, 50 % overlap), decision-directed Wiener gain against a
    minimum-statistics noise floor (minimum of the smoothed power over ~1 s in 8 sub-windows). amount 0..1;
    at 0 the frame is passed through unchanged (it always runs, so the latency never jumps). */
struct SpectralNR
{
    static constexpr int N = 256, H = N / 2, K = N / 2 + 1, U = 12, V = 8;
    FFT<N> fft;
    std::array<float, N> win {}, frame {}, ola {};
    std::array<float, H> inBlock {}, outBlock {};
    std::array<cf, N> X {};
    std::array<float, K> P {}, curMin {}, raw {}, noise {}, gPrev {}, gammaPrev {}, g {};
    std::array<std::array<float, K>, V> mins {};
    int inCount = 0, sub = 0, minIdx = 0, frames = 0;
    float amount = 0.0f, amountSm = 0.0f;

    SpectralNR()
    {
        for (int n = 0; n < N; ++n) win[(size_t) n] = (float) std::sqrt (0.5 - 0.5 * std::cos (kTwoPi * n / N));
        reset();
    }
    void reset() noexcept
    {
        frame.fill (0); ola.fill (0); inBlock.fill (0); outBlock.fill (0);
        P.fill (0); curMin.fill (1e30f); noise.fill (1e-12f); gPrev.fill (1); gammaPrev.fill (1); g.fill (1);
        for (auto& m : mins) m.fill (1e30f);
        inCount = sub = minIdx = frames = 0;
    }
    float process (float x) noexcept
    {
        const float y = outBlock[(size_t) inCount];
        inBlock[(size_t) inCount] = x;
        if (++inCount == H) { inCount = 0; runFrame(); }
        return y;
    }
    void runFrame() noexcept
    {
        std::memmove (frame.data(), frame.data() + H, sizeof (float) * (N - H));
        std::memcpy (frame.data() + (N - H), inBlock.data(), sizeof (float) * H);
        for (int n = 0; n < N; ++n) X[(size_t) n] = cf (frame[(size_t) n] * win[(size_t) n], 0.0f);
        fft.forward (X.data());
        amountSm += 0.3f * (amount - amountSm);
        if (amountSm < 1e-4f) amountSm = 0;
        ++frames;
        for (int k = 0; k < K; ++k)
        {
            const float pw = std::norm (X[(size_t) k]);
            float& p = P[(size_t) k];
            p = frames == 1 ? pw : flushDenormal (0.8f * p + 0.2f * pw);
            curMin[(size_t) k] = std::min (curMin[(size_t) k], p);
        }
        if (++sub == U)
        {
            sub = 0;
            mins[(size_t) minIdx] = curMin; minIdx = (minIdx + 1) % V;
            curMin = P;
        }
        constexpr float bias = 2.0f;
        for (int k = 0; k < K; ++k)
        {
            float mn = curMin[(size_t) k];
            for (int v = 0; v < V; ++v) mn = std::min (mn, mins[(size_t) v][(size_t) k]);
            raw[(size_t) k] = std::max (mn * bias, 1e-12f);
        }
        // a steady tone looks like stationary noise to minimum statistics; a narrow peak is held to its
        // neighbourhood's floor (bins 3-8 away on each side) so carriers and harmonics are kept
        for (int k = 0; k < K; ++k)
        {
            float lo = 0, hi = 0; int nl = 0, nh = 0;
            for (int d = 3; d <= 8; ++d)
            {
                if (k - d >= 0) { lo += raw[(size_t) (k - d)]; ++nl; }
                if (k + d < K)  { hi += raw[(size_t) (k + d)]; ++nh; }
            }
            const float side = nl && nh ? std::min (lo / (float) nl, hi / (float) nh) : (nl ? lo / (float) nl : (nh ? hi / (float) nh : raw[(size_t) k]));
            noise[(size_t) k] = std::min (raw[(size_t) k], 2.0f * side);
        }
        for (int k = 0; k < K; ++k)
        {
            const float gamma = std::min (std::norm (X[(size_t) k]) / noise[(size_t) k], 1e6f);
            const float xi = 0.98f * gPrev[(size_t) k] * gPrev[(size_t) k] * gammaPrev[(size_t) k] + 0.02f * std::max (gamma - 1.0f, 0.0f);
            const float gk = xi / (1.0f + xi);
            gPrev[(size_t) k] = gk; gammaPrev[(size_t) k] = gamma;
        }
        constexpr float floorGain = 0.1f;   // -20 dB at full amount
        for (int k = 0; k < K; ++k)
        {
            const float a = gPrev[(size_t) std::max (0, k - 1)], b = gPrev[(size_t) k], c = gPrev[(size_t) std::min (K - 1, k + 1)];
            const float gs = std::max (std::max (b, 0.5f * (a + c) * 0.9f), floorGain);   // fill the skirts of strong bins
            g[(size_t) k] = (1.0f - amountSm) + amountSm * gs;
        }
        for (int k = 0; k < K; ++k) X[(size_t) k] *= g[(size_t) k];
        for (int k = 1; k < N / 2; ++k) X[(size_t) (N - k)] = std::conj (X[(size_t) k]);
        fft.inverse (X.data());
        for (int n = 0; n < N; ++n) ola[(size_t) n] += X[(size_t) n].real() * win[(size_t) n];
        for (int n = 0; n < H; ++n) outBlock[(size_t) n] = finiteOr0 (ola[(size_t) n]);
        std::memmove (ola.data(), ola.data() + H, sizeof (float) * (N - H));
        std::fill (ola.begin() + (N - H), ola.end(), 0.0f);
    }
};

//==============================================================================
/** Autonotch: an NLMS adaptive line enhancer. It predicts the input from its own past (delayed past the
    correlation time of speech/noise); only steady tones are predictable, so the prediction error is the input
    without its carriers and whistles. */
struct AutoNotch
{
    static constexpr int L = 32, D = 24, R = 128;      // taps, decorrelation delay, ring
    std::array<float, 2 * R> ring {};
    std::array<float, L> w {};
    int pos = 0;
    float mu = 0.01f;

    void reset() noexcept { ring.fill (0); w.fill (0); pos = 0; }
    float process (float x) noexcept
    {
        ring[(size_t) pos] = ring[(size_t) (pos + R)] = x;
        // ref[k] = x[n - D - k]
        const float* ref = &ring[(size_t) (pos + R - D)];
        float pred = 0, energy = 1e-6f;
        for (int k = 0; k < L; ++k) { const float r = *(ref - k); pred += w[(size_t) k] * r; energy += r * r; }
        const float e = x - pred;
        const float step = mu * e / energy;
        for (int k = 0; k < L; ++k) w[(size_t) k] = flushDenormal (0.99995f * w[(size_t) k] + step * *(ref - k));
        pos = (pos + 1) % R;
        if (! std::isfinite (e)) { reset(); return 0.0f; }
        return e;
    }
};

//==============================================================================
/** AGC with a 6 ms look-ahead: the envelope attacks at once, holds (hang), then decays; the gain follows it
    smoothly and reaches its new value before the peak leaves the delay line. Off = unity, Manual = fixed gain. */
struct Agc
{
    static constexpr int kMaxLook = 256;
    std::array<float, kMaxLook> line {};
    int look = 72, pos = 0, hangLeft = 0;
    double rate = 12000;
    float env = 0, gain = 1, target = 0.25f, maxGainDb = 70.0f, manualGainDb = 20.0f;
    float atk = 0, rel = 0, decay = 0, manualLin = -1.0f, maxLin = 3162.3f;
    int hangSamples = 0;
    AgcMode mode = AgcMode::Fast, preparedMode = AgcMode::Count;

    void prepare (double r) noexcept
    {
        rate = r; look = std::clamp ((int) std::lround (0.006 * r), 1, kMaxLook);
        line.fill (0); pos = 0; env = 0; gain = 1; hangLeft = 0; preparedMode = AgcMode::Count;
        atk = onePole (0.0012, rate); rel = onePole (0.004, rate);
    }
    void setManualGain (float db) noexcept
    {
        if (db != manualGainDb || manualLin < 0) { manualGainDb = db; manualLin = dbToGain (db); maxLin = dbToGain (maxGainDb); }
    }
    void setMode (AgcMode m) noexcept
    {
        mode = m;
        if (m == preparedMode) return;
        preparedMode = m;
        const double hang = m == AgcMode::Slow ? 0.8 : 0.1, dec = m == AgcMode::Slow ? 0.6 : 0.12;
        hangSamples = (int) (hang * rate);
        decay = (float) std::exp (-1.0 / (dec * rate));
    }
    float process (float x) noexcept
    {
        const float a = std::abs (x);
        const float out = line[(size_t) pos];
        line[(size_t) pos] = x; pos = (pos + 1) % look;
        float want;
        if (mode == AgcMode::Off) want = 1.0f;
        else if (mode == AgcMode::Manual) want = manualLin;
        else
        {
            if (a >= env) { env = a; hangLeft = hangSamples; }
            else if (hangLeft > 0) --hangLeft;
            else env = flushDenormal (env * decay);
            want = std::min (target / std::max (env, 1.0e-9f), maxLin);
        }
        gain += (want < gain ? atk : rel) * (want - gain);
        float y = out * gain;
        if (! std::isfinite (y)) { prepare (rate); return 0.0f; }
        if (std::abs (y) > 0.9f) y = std::copysign (0.9f + 0.1f * std::tanh ((std::abs (y) - 0.9f) * 10.0f), y);   // soft ceiling
        return y;
    }
};

//==============================================================================
/** The receiver chain at the server rate. Settings are plain values copied in at the top of each block. */
struct Settings
{
    Mode mode = Mode::AM;
    Passband pb = defaultPassband (Mode::AM);
    float cwPitch = 700.0f;
    AgcMode agc = AgcMode::Fast;
    float manualGainDb = 20.0f;
    bool squelch = false;
    float squelchLevel = 0.3f;      // 0..1: AM/SSB/CW threshold -127..-33 dBm (S0..S9+40); FM: noise quieting
    bool nr = false;
    float nrAmount = 0.6f;
    bool notch = false;
    bool nb = false;
    float nbThreshold = 8.0f;
    float volume = 0.8f;            // linear
    bool mute = false;
};

/** squelch level (0..1) as dBm, for AM/SSB/CW */
inline float squelchThresholdDbm (float level) noexcept { return -127.0f + std::clamp (level, 0.0f, 1.0f) * 94.0f; }

class Receiver
{
public:
    void prepare (double serverRate) noexcept
    {
        rate = serverRate;
        fir.prepare (rate, s.pb);
        nb.reset(); notch.reset(); nr.reset(); agc.prepare (rate); agc.setMode (s.agc);
        resetDemod();
        kTot = onePole (0.5, rate); kPb = onePole (0.02, rate); kFmNoise = onePole (0.03, rate);
        kVol = onePole (0.01, rate); kGate = onePole (0.005, rate); kMix = onePole (0.02, rate);
        totalPow = pbPow = 0; calOffset = 0; gate = s.squelch ? 0.0f : 1.0f; gateOpen = ! s.squelch; hang = 0;
        volSm = s.mute ? 0.0f : s.volume; notchMix = s.notch ? 1.0f : 0.0f;
        prepared = true;
    }
    void set (const Settings& n) noexcept
    {
        if (n.mode != s.mode) { s.mode = n.mode; resetDemod(); }
        s = n;
        fir.setEdges (s.pb);
        nb.on = s.nb; nb.threshold = std::clamp (s.nbThreshold, 2.0f, 50.0f);
        nr.amount = s.nr ? std::clamp (s.nrAmount, 0.0f, 1.0f) : 0.0f;
        agc.setMode (s.agc); agc.setManualGain (s.manualGainDb);
    }
    /** the dial's offset from the centre of the IQ (Hz): applied at once, phase-continuously */
    void setShiftHz (double hz) noexcept { shiftHz = hz; }
    double getShiftHz() const noexcept { return shiftHz; }
    /** the server's S-meter for the frames being processed: calibrates the passband level to dBm */
    void setRssi (float dBm) noexcept { rssi = dBm; rssiValid = std::isfinite (dBm); }

    void process (const cf* in, float* out, int n) noexcept
    {
        if (! prepared) { std::fill (out, out + n, 0.0f); return; }
        const float vT = s.mute ? 0.0f : std::clamp (s.volume, 0.0f, 4.0f);
        const float thrDbm = squelchThresholdDbm (s.squelchLevel);
        const float fmThr = std::pow (10.0f, 0.5f - 1.5f * std::clamp (s.squelchLevel, 0.0f, 1.0f));
        for (int i = 0; i < n; ++i)
        {
            cf x = in[i];
            if (! std::isfinite (x.real()) || ! std::isfinite (x.imag())) x = {};
            const float mag = std::abs (x);
            if (mag > 1000.0f) x *= 1000.0f / mag;
            totalPow = flushDenormal (totalPow + kTot * (std::norm (x) - totalPow));
            x = nb.process (x);
            if (shiftHz != 0.0)
            {
                // local retune: move the dial inside the received slice (phase-continuous, so it cannot click)
                shiftPh -= kTwoPi * shiftHz / rate;
                if (shiftPh < -kPi) shiftPh += kTwoPi; else if (shiftPh > kPi) shiftPh -= kTwoPi;
                x *= cf ((float) std::cos (shiftPh), (float) std::sin (shiftPh));
            }
            const cf z = fir.process (x);
            pbPow = flushDenormal (pbPow + kPb * (std::norm (z) - pbPow));
            float a = demod (z);
            notchMix += kMix * ((s.notch ? 1.0f : 0.0f) - notchMix);
            const float e = notch.process (a);
            a = a + notchMix * (e - a);
            a = nr.process (a);
            a = agc.process (a);
            // squelch
            if (s.squelch)
            {
                bool open;
                if (s.mode == Mode::FM) open = gateOpen ? fmNoise < 2.0f * fmThr : fmNoise < fmThr;
                else { const float lv = passbandDbm(); open = gateOpen ? lv > thrDbm - 3.0f : lv > thrDbm; }
                if (open) { gateOpen = true; hang = (int) (0.25 * rate); }
                else if (hang > 0) --hang;
                else gateOpen = false;
            }
            else gateOpen = true;
            gate += kGate * ((gateOpen ? 1.0f : 0.0f) - gate);
            volSm += kVol * (vT - volSm);
            float y = a * gate * volSm;
            if (! std::isfinite (y)) { prepare (rate); y = 0; }
            out[i] = y;
        }
        gate = flushDenormal (gate); volSm = flushDenormal (volSm);
        if (rssiValid && totalPow > 1e-14f) calOffset += 0.05f * ((rssi - powerToDb (totalPow)) - calOffset);
    }

    // telemetry (audio thread values; read them from elsewhere only as hints)
    float passbandDbm() const noexcept { return powerToDb (pbPow) + calOffset; }
    bool squelchOpen() const noexcept { return gateOpen; }
    float syncOffsetHz() const noexcept { return (float) (pllW * rate / kTwoPi); }
    bool syncLocked() const noexcept { return s.mode == Mode::AMsync && lockMetric > 0.7f; }
    float fmNoiseLevel() const noexcept { return fmNoise; }
    double sampleRate() const noexcept { return rate; }
    const Settings& settings() const noexcept { return s; }

private:
    void resetDemod() noexcept
    {
        dcX = dcY = 0; prevZ = cf (1, 0); pllPh = pllW = 0; carrier = {}; prevCarrier = {}; bfoPh = 0;
        deemph = 0; hpX = hpY = 0; d1 = d2 = 0; fmNoise = 10; lockMetric = 0; amAvg = 0;
    }
    float dcBlock (float x, float hz) noexcept
    {
        const float r = 1.0f - (float) (kTwoPi * hz / rate);
        const float y = x - dcX + r * dcY;
        dcX = x; dcY = flushDenormal (y);
        return y;
    }
    float demod (cf z) noexcept
    {
        switch (s.mode)
        {
            case Mode::AM:
                return dcBlock (std::abs (z), 30.0f);
            case Mode::AMsync:
            {
                // NCO -> mix down; FLL on the low-passed carrier pulls in, then the PLL locks on its phase
                const cf lo ((float) std::cos (pllPh), (float) -std::sin (pllPh));
                const cf zz = z * lo;
                carrier += 0.02f * (zz - carrier);                       // ~40 Hz at 12 kHz
                const float mag = std::abs (zz);
                const double perr = mag > 1e-12f ? std::atan2 (zz.imag(), zz.real()) : 0.0;
                const cf dc = carrier * std::conj (prevCarrier);
                prevCarrier = carrier;
                const double ferr = std::abs (dc) > 1e-20f ? std::atan2 (dc.imag(), dc.real()) : 0.0;
                const double wn = kTwoPi * 25.0 / rate;                    // loop natural frequency 25 Hz
                pllW += 0.002 * ferr + wn * wn * perr;
                const double lim = kTwoPi * 1000.0 / rate;
                pllW = std::clamp (pllW, -lim, lim);
                pllPh += pllW + 1.414 * wn * perr;
                if (pllPh > kPi) pllPh -= kTwoPi; else if (pllPh < -kPi) pllPh += kTwoPi;
                const float cm = std::abs (carrier);
                amAvg += 0.001f * (mag - amAvg);
                lockMetric += 0.001f * ((cm > 1e-9f ? std::max (0.0f, carrier.real() / cm) : 0.0f) - lockMetric);
                if (! std::isfinite (pllW) || ! std::isfinite (pllPh)) { pllW = pllPh = 0; carrier = prevCarrier = {}; }
                return dcBlock (zz.real(), 30.0f);
            }
            case Mode::LSB:
            case Mode::USB:
                return z.real();
            case Mode::CW:
            {
                bfoPh += kTwoPi * s.cwPitch / rate;
                if (bfoPh > kPi) bfoPh -= kTwoPi;
                const cf b ((float) std::cos (bfoPh), (float) std::sin (bfoPh));
                return (z * b).real();
            }
            case Mode::FM:
            {
                const cf p = z * std::conj (prevZ);
                prevZ = z;
                const float d = std::norm (p) > 1e-30f ? std::atan2 (p.imag(), p.real()) : 0.0f;   // rad/sample
                // noise for the squelch: second difference of the discriminator (high-passed)
                const float hp = d - 2.0f * d1 + d2; d2 = d1; d1 = d;
                fmNoise = flushDenormal (fmNoise + kFmNoise * (hp * hp - fmNoise));
                const float audio = d * (float) (rate / (kTwoPi * 3000.0));    // 3 kHz deviation = 1.0
                deemph += (float) (kTwoPi * 600.0 / rate) * (audio - deemph);   // 6 dB/oct above ~600 Hz
                deemph = flushDenormal (deemph);
                return dcBlock (deemph * 3.0f, 120.0f);
            }
            default: return 0.0f;
        }
    }

    Settings s;
    double rate = 12000;
    bool prepared = false;
    NoiseBlanker nb;
    PassbandFilter fir;
    AutoNotch notch;
    SpectralNR nr;
    Agc agc;
    float kTot = 0, kPb = 0, kFmNoise = 0, kVol = 0, kGate = 0, kMix = 0;
    float totalPow = 0, pbPow = 0, calOffset = 0, rssi = 0;
    bool rssiValid = false, gateOpen = true;
    int hang = 0;
    float gate = 1, volSm = 0, notchMix = 0;
    float dcX = 0, dcY = 0, deemph = 0, hpX = 0, hpY = 0, d1 = 0, d2 = 0, fmNoise = 10, lockMetric = 0, amAvg = 0;
    cf prevZ { 1, 0 }, carrier {}, prevCarrier {};
    double pllPh = 0, pllW = 0, bfoPh = 0, shiftHz = 0, shiftPh = 0;
};

//==============================================================================
/** Windowed-sinc (Kaiser) polyphase resampler with a ratio that can change every sample. ratio = input
    samples per output sample. Input is pulled on demand: pull(float* dst, int maxCount) -> count (0 = none). */
class Resampler
{
public:
    static double cutoffFor (double inRate, double outRate) { return 0.92 * std::min (1.0, outRate / inRate); }   // x input Nyquist
    static int tapsFor (double inRate, double outRate)
    {
        int t = std::clamp ((int) std::ceil (32.0 / std::min (1.0, outRate / inRate)), 32, 256);
        return t + (t % 2);
    }
    /** true if prepare() for these rates would build the same kernel (then a server-rate change needs no prepare) */
    bool sameKernel (double inRate, double outRate) const noexcept
    {
        return ! table.empty() && tapsFor (inRate, outRate) == T && std::abs (cutoffFor (inRate, outRate) - fc) < 1e-9;
    }
    void prepare (double inRate, double outRate)
    {
        fc = cutoffFor (inRate, outRate);
        T = tapsFor (inRate, outRate);
        half = T / 2;
        std::vector<float> lin ((size_t) (T * P + 2), 0.0f);
        for (int m = 0; m <= T * P; ++m)
        {
            const double t = (double) m / P - half;
            const double x = fc * t;
            const double s = std::abs (x) < 1e-12 ? 1.0 : std::sin (kPi * x) / (kPi * x);
            lin[(size_t) m] = (float) (fc * s * kaiser (t / half, 9.0));
        }
        // polyphase layout: row p holds the T taps for fractional phase p / P, contiguous (a stride of P floats
        // through one long table would land every tap in the same cache sets)
        table.assign ((size_t) ((P + 1) * T), 0.0f);
        for (int p = 0; p <= P; ++p)
            for (int k = 0; k < T; ++k)
                table[(size_t) (p * T + k)] = lin[(size_t) (p + (T - 1 - k) * P)];
        buf.assign ((size_t) kCap, 0.0f);
        reset();
    }
    void reset() noexcept
    {
        std::fill (buf.begin(), buf.end(), 0.0f);
        count = T; pos = (double) (half - 1);       // primed with zeros
    }
    /** input samples held (not yet consumed) */
    double buffered() const noexcept { return count - pos - half; }

    template <class Pull>
    int process (float* out, int n, double ratio, Pull&& pull) noexcept
    {
        ratio = std::clamp (ratio, 1e-4, 64.0);
        for (int i = 0; i < n; ++i)
        {
            while ((int) pos + half >= count)
            {
                if (count > kCap - kChunk) compact();
                const int got = pull (buf.data() + count, kChunk);
                if (got <= 0) return i;
                count += got;
            }
            const int i0 = (int) pos;
            const double u = (pos - i0) * P;
            const int m0 = std::min ((int) u, P - 1);
            const float f = (float) (u - m0);
            const float* x = buf.data() + (i0 - half + 1);
            const float* h0 = table.data() + (size_t) m0 * (size_t) T;
            const float* h1 = h0 + T;
            float y0 = 0, y1 = 0;
            for (int k = 0; k < T; ++k) { y0 += x[k] * h0[k]; y1 += x[k] * h1[k]; }
            out[i] = y0 + f * (y1 - y0);
            pos += ratio;
        }
        if (pos > kCap / 2) compact();
        return n;
    }

private:
    void compact() noexcept
    {
        const int drop = std::max (0, (int) pos - half - 1);
        if (drop <= 0) return;
        std::memmove (buf.data(), buf.data() + drop, sizeof (float) * (size_t) (count - drop));
        count -= drop; pos -= drop;
    }
    static constexpr int P = 512, kCap = 16384, kChunk = 64;
    int T = 32, half = 16, count = 0;
    double fc = 0.92;
    double pos = 0;
    std::vector<float> table, buf;
};

/** Clock recovery: steers the resampling ratio so the FIFO hovers at its target fill. A PI loop on the
    smoothed fill error, limited to +-2 %; nominal = serverRate / hostRate. */
struct DriftLoop
{
    double nominal = 0.25, target = 3600, inRate = 12000;
    double smoothed = -1, integ = 0;
    double kp = 0.1, ki = 0.0025, limit = 0.02;     // critically damped, ~20 s time constant

    void prepare (double serverRate, double hostRate, double targetSeconds) noexcept
    {
        inRate = serverRate; nominal = serverRate / hostRate; target = targetSeconds * serverRate;
        smoothed = -1; integ = 0;
    }
    /** fill in input samples, dt = seconds since the last call; returns the ratio to use */
    double update (double fill, double dt) noexcept
    {
        if (smoothed < 0) smoothed = fill;
        const double a = 1.0 - std::exp (-dt / 0.8);
        smoothed += a * (fill - smoothed);
        const double err = (smoothed - target) / inRate;     // seconds of excess buffering
        integ = std::clamp (integ + err * dt, -limit / ki, limit / ki);
        const double corr = std::clamp (kp * err + ki * integ, -limit, limit);
        return nominal * (1.0 + corr);
    }
};

//==============================================================================
/** Single-producer single-consumer lock-free ring (power-of-two capacity, allocated up front). */
template <typename T>
class SpscRing
{
public:
    explicit SpscRing (int capacityPow2 = 1 << 16) : data ((size_t) capacityPow2), mask ((size_t) capacityPow2 - 1) {}
    int size() const noexcept { return (int) (w.load (std::memory_order_acquire) - r.load (std::memory_order_acquire)); }
    /** absolute positions (count of everything ever written / read) */
    size_t writePos() const noexcept { return w.load (std::memory_order_acquire); }
    size_t readPos() const noexcept { return r.load (std::memory_order_acquire); }
    /** consumer: the oldest element without removing it */
    bool peek (T& out) const noexcept
    {
        const size_t ri = r.load (std::memory_order_relaxed), wi = w.load (std::memory_order_acquire);
        if (wi == ri) return false;
        out = data[ri & mask];
        return true;
    }
    int capacity() const noexcept { return (int) data.size(); }
    /** producer; returns the number written (drops what does not fit) */
    int push (const T* src, int n) noexcept
    {
        const size_t wi = w.load (std::memory_order_relaxed), ri = r.load (std::memory_order_acquire);
        const int space = (int) (data.size() - (wi - ri));
        n = std::min (n, space);
        for (int i = 0; i < n; ++i) data[(wi + (size_t) i) & mask] = src[i];
        w.store (wi + (size_t) n, std::memory_order_release);
        return n;
    }
    /** consumer */
    int pop (T* dst, int n) noexcept
    {
        const size_t ri = r.load (std::memory_order_relaxed), wi = w.load (std::memory_order_acquire);
        n = std::min (n, (int) (wi - ri));
        for (int i = 0; i < n; ++i) dst[i] = data[(ri + (size_t) i) & mask];
        r.store (ri + (size_t) n, std::memory_order_release);
        return n;
    }
    /** consumer: throw away up to n */
    int skip (int n) noexcept
    {
        const size_t ri = r.load (std::memory_order_relaxed), wi = w.load (std::memory_order_acquire);
        n = std::min (n, (int) (wi - ri));
        r.store (ri + (size_t) n, std::memory_order_release);
        return n;
    }

private:
    std::vector<T> data;
    size_t mask;
    std::atomic<size_t> w { 0 }, r { 0 };
};
} // namespace ns::radio::dsp
