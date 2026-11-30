// Neurosonde radio — match mode: the shortwave radio as a synthesis engine. The input's audio spectrum is
// compared live with the RF spectrum, and the receiver is tuned to where the band "sounds like" the input.
//   input      the incoming audio's spectrum on a fixed grid (25 Hz cells, 0..6 kHz), smoothed ~75 ms, as dB
//              shape (minus its mean, so loudness does not decide)
//   atlas      RF power at 25 Hz across a search range, built from the waterfall by stepping its view across
//              the range (zoom 10: 28.6 Hz bins) in a round-robin; each cell keeps its age
//   live       the IQ slice the receiver streams (+-~5.9 kHz around its centre), analysed here: fresh, and
//              a retune inside it needs no server round trip
//   matching   weighted normalised cross-correlation of the input's dB shape against every dial position, for
//              USB (RF f..f+B -> audio 0..B), LSB (mirrored), and AM on carriers only (both sidebands folded onto
//              the audio band, as an envelope detector hears them; carriers put on the broadcast raster); best
//              candidates, a score curve, and a choice with hysteresis (dwell, gain to jump, follow speed)
// JUCE-free; the analysers' push() is realtime-safe, everything else runs on a worker (Radio's matcher thread).
#pragma once
#include "RadioDsp.h"
#include <chrono>
#include <mutex>
#include <string>

namespace ns::radio::match
{
using dsp::cf;
constexpr double kCellHz = 25.0;
constexpr int kAudioCells = 240;            // 0..6 kHz
constexpr int kHistory = 256;               // spectrogram rows kept for the visual

enum class Side : int { USB = 0, LSB, AM };
inline const char* sideName (Side s) { return s == Side::USB ? "USB" : s == Side::LSB ? "LSB" : "AM"; }

inline float toDb (float p) { return 10.0f * std::log10 (std::max (p, 1.0e-14f)); }

//==============================================================================
/** Spectrum of a mono audio stream at any rate on the 25 Hz grid. push() from the audio thread; update() on
    the worker pulls what arrived and analyses 2048/4096-point frames with a hop of a quarter frame. */
class AudioSpectrum
{
public:
    AudioSpectrum() : ring (1 << 15) { frame.assign (4096, 0.0f); win.assign (4096, 0.0f); hist.assign ((size_t) kHistory * kAudioCells, -140.0f); db.fill (-140.0f); pw.fill (0.0f); }

    /** realtime */
    void push (const float* x, int n, double rate) noexcept { if (rate > 0) pendingRate.store (rate); ring.push (x, n); }

    /** worker: returns true if a new frame was analysed */
    bool update()
    {
        const double rate = pendingRate.load();
        if (rate != curRate) configure (rate);
        bool any = false;
        float tmp[1024];
        int got;
        while ((got = ring.pop (tmp, std::min (1024, hop - fill))) > 0)
        {
            // slide in
            std::memmove (frame.data(), frame.data() + got, sizeof (float) * (size_t) (N - got));
            std::memcpy (frame.data() + (N - got), tmp, sizeof (float) * (size_t) got);
            fill += got;
            if (fill >= hop) { fill = 0; analyse(); any = true; }
        }
        return any;
    }
    /** smoothed dB per 25 Hz cell (0..6 kHz) */
    const std::array<float, kAudioCells>& dB() const { return db; }
    /** linear power per cell (smoothed) */
    const std::array<float, kAudioCells>& power() const { return pw; }
    /** history rows, oldest first: row r at [r * kAudioCells] */
    void copyHistory (std::vector<float>& out) const
    {
        out.resize ((size_t) kHistory * kAudioCells);
        for (int r = 0; r < kHistory; ++r)
            std::memcpy (out.data() + (size_t) r * kAudioCells, hist.data() + (size_t) ((head + r) % kHistory) * kAudioCells, sizeof (float) * kAudioCells);
    }
    double frameSeconds() const { return curRate > 0 ? hop / curRate : 0.01; }
    /** enough frames for the smoothing to have settled (~100 ms) */
    bool ready() const { return frameCount >= 12; }
    int64_t frames() const { return frameCount; }
    void reset() { std::fill (frame.begin(), frame.end(), 0.0f); db.fill (-140.0f); pw.fill (0.0f); fill = 0; frameCount = 0; ring.skip (ring.size()); }

private:
    void configure (double rate)
    {
        curRate = rate;
        N = rate > 64000 ? 4096 : 2048;
        hop = N / 4;
        for (int n = 0; n < N; ++n) win[(size_t) n] = (float) (0.5 - 0.5 * std::cos (dsp::kTwoPi * n / N));
        std::fill (frame.begin(), frame.end(), 0.0f);
        fill = 0;
        alpha = (float) (1.0 - std::exp (-(hop / rate) / 0.075));
    }
    void analyse()
    {
        if (N == 2048) run (f2); else run (f4);
    }
    template <int M>
    void run (const dsp::FFT<M>& fft)
    {
        cf* X = buf.data();
        for (int n = 0; n < M; ++n) X[n] = cf (frame[(size_t) n] * win[(size_t) n], 0.0f);
        fft.forward (X);
        const double bw = curRate / M;
        const float norm = 4.0f / ((float) M * (float) M);        // a sine of amplitude A -> ~A^2 in its cell (Hann)
        for (int k = 0; k < kAudioCells; ++k)
        {
            const double lo = k * kCellHz, hi = (k + 1) * kCellHz;
            float p = 0;
            const int b0 = (int) std::ceil (lo / bw - 0.5), b1 = (int) std::floor (hi / bw - 0.5);
            if (b1 >= b0) for (int b = std::max (0, b0); b <= std::min (M / 2, b1); ++b) p += std::norm (X[(size_t) b]);
            else
            {
                const double x = (lo + hi) * 0.5 / bw;          // between two bins: interpolate
                const int i = std::min (M / 2 - 1, (int) x);
                const float t = (float) (x - i);
                p = (1 - t) * std::norm (X[(size_t) i]) + t * std::norm (X[(size_t) i + 1]);
                p *= (float) (kCellHz / bw);
            }
            p *= norm;
            pw[(size_t) k] = dsp::flushDenormal (frameCount == 0 ? p : pw[(size_t) k] + alpha * (p - pw[(size_t) k]));
            db[(size_t) k] = toDb (pw[(size_t) k]);
        }
        std::memcpy (hist.data() + (size_t) head * kAudioCells, db.data(), sizeof (float) * kAudioCells);
        head = (head + 1) % kHistory;
        ++frameCount;
    }

    dsp::SpscRing<float> ring;
    std::atomic<double> pendingRate { 48000.0 };
    double curRate = 0;
    int N = 2048, hop = 512, fill = 0, head = 0;
    int64_t frameCount = 0;
    float alpha = 0.1f;
    std::vector<float> frame, win, hist;
    std::vector<cf> buf = std::vector<cf> (4096);
    std::array<float, kAudioCells> db {}, pw {};
    dsp::FFT<2048> f2;
    dsp::FFT<4096> f4;
};

//==============================================================================
/** Spectrum of the live IQ slice on the 25 Hz grid, as RF offsets from the slice's centre. */
class IqSpectrum
{
public:
    static constexpr int kHalf = 236;                // +-5.9 kHz
    static constexpr int kCells = 2 * kHalf;         // cell c covers offsets [(c - kHalf) * 25, +25) Hz
    IqSpectrum() : ring (1 << 14) { db.fill (-140.0f); pw.fill (0.0f); }

    /** realtime (the audio thread passes the IQ it consumes and the centre it is tuned to) */
    void push (const cf* iq, int n, double rate, double centreKHz) noexcept
    {
        if (rate > 0) pendingRate.store (rate);
        pendingCentre.store (centreKHz);
        ring.push (iq, n);
    }
    bool update()
    {
        const double rate = pendingRate.load();
        if (rate != curRate) { curRate = rate; N = rate > 16000 ? 1024 : 512; hop = N / 4; fill = 0; alpha = (float) (1.0 - std::exp (-(hop / rate) / 0.075));
                               for (int n = 0; n < N; ++n) win[(size_t) n] = (float) (0.5 - 0.5 * std::cos (dsp::kTwoPi * n / N)); }
        const double c = pendingCentre.load();
        if (c != centre) { centre = c; pw.fill (0.0f); primed = 0; }      // a new centre: start the average over
        bool any = false;
        cf tmp[256];
        int got;
        while ((got = ring.pop (tmp, std::min (256, hop - fill))) > 0)
        {
            std::memmove (frame.data(), frame.data() + got, sizeof (cf) * (size_t) (N - got));
            std::memcpy (frame.data() + (N - got), tmp, sizeof (cf) * (size_t) got);
            fill += got;
            if (fill >= hop) { fill = 0; analyse(); any = true; }
        }
        return any;
    }
    const std::array<float, kCells>& dB() const { return db; }
    double centreKHz() const { return centre; }
    bool ready() const { return primed >= 4; }
    double halfWidthKHz() const { return kHalf * kCellHz / 1000.0; }

private:
    void analyse()
    {
        if (N == 512) run (f5); else run (f10);
    }
    template <int M>
    void run (const dsp::FFT<M>& fft)
    {
        for (int n = 0; n < M; ++n) X[(size_t) n] = frame[(size_t) n] * win[(size_t) n];
        fft.forward (X.data());
        const double bw = curRate / M;
        const float norm = 4.0f / ((float) M * (float) M);
        for (int c = 0; c < kCells; ++c)
        {
            const double f = ((c - kHalf) + 0.5) * kCellHz;       // cell centre offset, Hz
            const double x = f / bw;
            const int i = (int) std::floor (x);
            const float t = (float) (x - i);
            auto bin = [&] (int b) { b = ((b % M) + M) % M; return std::norm (X[(size_t) b]); };
            const float p = ((1 - t) * bin (i) + t * bin (i + 1)) * (float) (kCellHz / bw) * norm;
            pw[(size_t) c] = dsp::flushDenormal (primed == 0 ? p : pw[(size_t) c] + alpha * (p - pw[(size_t) c]));
            db[(size_t) c] = toDb (pw[(size_t) c]);
        }
        ++primed;
    }
    dsp::SpscRing<cf> ring;
    std::atomic<double> pendingRate { 12000.0 }, pendingCentre { 0.0 };
    double curRate = 0, centre = -1;
    int N = 512, hop = 128, fill = 0, primed = 0;
    float alpha = 0.1f;
    std::vector<cf> frame = std::vector<cf> (1024), X = std::vector<cf> (1024);
    std::vector<float> win = std::vector<float> (1024);
    std::array<float, kCells> db {}, pw {};
    dsp::FFT<512> f5;
    dsp::FFT<1024> f10;
};

//==============================================================================
/** RF power on the 25 Hz grid across the search range, from waterfall rows (dB = byte - 255). */
class Atlas
{
public:
    void setRange (double loKHz, double hiKHz)
    {
        lo = std::max (0.0, std::min (loKHz, hiKHz)); hi = std::max (lo + 1.0, std::max (loKHz, hiKHz));
        const int n = (int) std::ceil ((hi - lo) * 1000.0 / kCellHz);
        db.assign ((size_t) n, -140.0f); timeMs.assign ((size_t) n, 0);
        viewIndex = 0;
    }
    double loKHz() const { return lo; }
    double hiKHz() const { return hi; }
    int cells() const { return (int) db.size(); }
    double kHzAt (int cell) const { return lo + cell * kCellHz / 1000.0; }
    int cellAt (double kHz) const { return (int) std::floor ((kHz - lo) * 1000.0 / kCellHz); }

    /** a waterfall row: n bins of spanKHz from startKHz */
    void addRow (double startKHz, double spanKHz, const uint8_t* bins, int n, int64_t t)
    {
        if (db.empty() || n <= 0 || spanKHz <= 0) return;
        const double binKHz = spanKHz / n;
        if (binKHz * 1000.0 > 4 * kCellHz) return;                  // too coarse to be useful here
        const int c0 = std::max (0, cellAt (startKHz)), c1 = std::min (cells() - 1, cellAt (startKHz + spanKHz));
        for (int c = c0; c <= c1; ++c)
        {
            const double f = kHzAt (c) + kCellHz / 2000.0;
            const int b = (int) ((f - startKHz) / binKHz);
            if (b < 0 || b >= n) continue;
            db[(size_t) c] = (float) bins[b] - 255.0f;
            timeMs[(size_t) c] = t;
        }
    }
    /** synthetic / test: set cells directly */
    void setCells (int from, const float* v, int n, int64_t t)
    {
        for (int i = 0; i < n; ++i) if (from + i >= 0 && from + i < cells()) { db[(size_t) (from + i)] = v[i]; timeMs[(size_t) (from + i)] = t; }
    }
    const std::vector<float>& dB() const { return db; }
    const std::vector<int64_t>& times() const { return timeMs; }
    /** fraction of cells seen within maxAgeMs */
    float coverage (int64_t now, int64_t maxAgeMs) const
    {
        if (db.empty()) return 0;
        int n = 0; for (auto t : timeMs) n += (t > 0 && now - t <= maxAgeMs);
        return (float) n / (float) db.size();
    }
    /** the next waterfall view of the round-robin over the range (zoom chosen for ~25 Hz bins) */
    void nextView (double bandwidthKHz, int zoomMax, int& zoom, double& centreKHz)
    {
        zoom = std::clamp ((int) std::lround (std::log2 (bandwidthKHz * 1000.0 / (1024 * kCellHz))), 0, std::max (0, zoomMax));
        const double span = bandwidthKHz / std::pow (2.0, zoom);
        const int views = std::max (1, (int) std::ceil ((hi - lo) / (span * 0.95)));
        viewIndex %= views;
        centreKHz = std::min (lo + span / 2 + viewIndex * span * 0.95, std::max (lo + span / 2, hi - span / 2));
        ++viewIndex;
    }
    int viewCount (double bandwidthKHz, int zoom) const { const double span = bandwidthKHz / std::pow (2.0, zoom); return std::max (1, (int) std::ceil ((hi - lo) / (span * 0.95))); }

private:
    double lo = 0, hi = 1;
    std::vector<float> db;
    std::vector<int64_t> timeMs;
    int viewIndex = 0;
};

//==============================================================================
struct Candidate
{
    double dialKHz = 0;
    Side side = Side::USB;
    float score = -1;
    bool live = false;           // from the live slice (retune without the server)
    int64_t ageMs = 0;           // age of the RF data it was judged on
};

/** AM: what an envelope detector makes of a carrier in cell c, as audio cells 0..K (dB): both sidebands folded
    onto the audio band, their powers averaged (|X(fc+f)|^2 + |X(fc-f)|^2; a sideband the other lacks is heard
    too), and the lowest cells, which are the carrier itself (the detector takes it out as DC), as the next one.
    False if the carrier is too near the edge for K cells on both sides. */
inline bool amFold (const float* rf, int n, int c, int K, float* out)
{
    if (c - K < 0 || c + K >= n || K < 4) return false;
    for (int k = 3; k < K; ++k) out[k] = toDb (0.5f * (std::pow (10.0f, rf[c + k] / 10.0f) + std::pow (10.0f, rf[c - k] / 10.0f)));
    out[0] = out[1] = out[2] = out[3];
    return true;
}

/** cells that look like AM carriers: the highest point within +-200 Hz, standing at least minProm dB above the
    median of the +-2.5 kHz around it (outside +-100 Hz), with K cells free on both sides */
inline void findCarriers (const float* rf, int n, int K, std::vector<int>& out, float minProm = 10.0f)
{
    out.clear();
    std::vector<float> win;
    for (int c = std::max (K, 8); c < n - std::max (K, 8); ++c)
    {
        const float v = rf[c];
        if (v < -135.0f) continue;
        bool peak = true;
        for (int d = 1; d <= 8 && peak; ++d) peak = v > rf[c - d] && v >= rf[c + d];
        if (! peak) continue;
        win.clear();
        for (int d = 4; d <= 100; ++d) { if (c - d >= 0) win.push_back (rf[c - d]); if (c + d < n) win.push_back (rf[c + d]); }
        if (win.empty()) continue;
        std::nth_element (win.begin(), win.begin() + (long) win.size() / 2, win.end());
        if (v - win[win.size() / 2] >= minProm) out.push_back (c);
    }
}
/** a carrier's frequency (kHz) from its cell (base = the kHz of cell 0's lower edge): the peak refined between the
    cells around it, then put on the broadcast raster (5 kHz on shortwave, 9 or 10 kHz below 1.8 MHz) when it is
    within 60 Hz of it */
inline double carrierKHz (const float* rf, int n, int c, double baseKHz)
{
    double d = 0;
    if (c > 0 && c + 1 < n)
    {
        const double l = rf[c - 1], m = rf[c], r = rf[c + 1], den = l - 2 * m + r;
        if (den < -1e-6) d = std::clamp (0.5 * (l - r) / den, -0.5, 0.5);
    }
    const double f = baseKHz + (c + 0.5 + d) * kCellHz / 1000.0;
    auto snap = [f] (double step) { return std::round (f / step) * step; };
    double best = snap (5.0);
    if (f < 1800.0) { const double a = snap (9.0), b = snap (10.0); best = std::abs (a - f) < std::abs (b - f) ? a : b; }
    return std::abs (best - f) <= 0.060 ? best : f;
}

/** Weighted normalised cross-correlation of the input shape a[0..K) against an RF dB array at dial cell c.
    USB: r[k] = rf[c + k]; LSB: r[k] = rf[c - 1 - k]; AM (c the carrier's cell): amFold. Returns -1 if out of range. */
inline float nccAt (const float* a, const float* w, int K, const float* rf, int n, int c, Side side)
{
    if (side == Side::USB && (c < 0 || c + K > n)) return -1;
    if (side == Side::LSB && (c - K < 0 || c > n)) return -1;
    std::array<float, kAudioCells> fold {};
    if (side == Side::AM && (K > kAudioCells || ! amFold (rf, n, c, K, fold.data()))) return -1;
    double sw = 0, sa = 0, sr = 0;
    auto r = [&] (int k) -> float
    {
        if (side == Side::USB) return rf[c + k];
        if (side == Side::LSB) return rf[c - 1 - k];
        return fold[(size_t) k];
    };
    for (int k = 0; k < K; ++k) { sw += w[k]; sa += w[k] * a[k]; sr += w[k] * r (k); }
    if (sw <= 0) return -1;
    const double ma = sa / sw, mr = sr / sw;
    double num = 0, da = 0, dr = 0;
    for (int k = 0; k < K; ++k)
    {
        const double x = a[k] - ma, y = r (k) - mr;
        num += w[k] * x * y; da += w[k] * x * x; dr += w[k] * y * y;
    }
    if (da <= 1e-9 || dr <= 1e-9) return 0;
    return (float) (num / std::sqrt (da * dr));
}

//==============================================================================
struct TunerOptions
{
    int voices = 1;                    // 1..4 receivers searching together (matching pursuit)
    float bandwidthHz = 3000.0f;       // how much of the target spectrum is matched (<= 6000); also the voices' passband
    bool usb = true, lsb = true, am = false;   // what the voices may use: sidebands, and AM (on carriers only)
    bool energyWeighted = true;        // weight cells by the target's energy (quiet cells matter less)
    float followSpeed = 0.5f;          // 0 = sticky, 1 = jumps as soon as something matches better
    float minScore = 0.35f;            // below this a voice holds where it is
    bool useAtlas = true, useLive = true;
    float liveBonus = 0.03f;           // prefer what can be reached without the server
    float targetMix = 0.0f;            // 0 = the input's spectrum, 1 = the network's decoded mel spectrum
    bool shaping = true;               // EQ each voice so the sum follows the target envelope
    float minContrastDb = 3.0f;        // a target flatter than this (std of its dB shape) is not matched
};

/** the "radios use" choice (parameter swdemod): sidebands matched to 3 kHz (as always); AM on broadcast carriers,
    matched to 4.5 kHz (an AM broadcast carries audio to 4.5 kHz, and a +-4.5 kHz passband keeps the next channel's
    carrier, 5 kHz away, out); or both, each voice whichever matches best, sidebands then also to 4.5 kHz (the
    receiver's IQ, 12 kS/s, is +-5.85 kHz wide: room for 4.5 kHz on either side of the dial) */
enum class RadiosUse : int { Sidebands = 0, AM, Both };
inline void setRadiosUse (TunerOptions& o, RadiosUse u)
{
    o.usb = o.lsb = u != RadiosUse::AM;
    o.am = u != RadiosUse::Sidebands;
    o.bandwidthHz = u == RadiosUse::Sidebands ? 3000.0f : 4500.0f;
}

struct Decision
{
    int voice = 0;
    bool retune = false;
    Candidate target;
    bool local = false;                // inside that voice's live slice
};

/** maps the plug-in's 64 mel bands (dB; Source/dsp/Analysis.h: triangular, 30 Hz .. min (16 kHz, 0.48 sr),
    centres equally spaced in mel, energy = sum of FFT power under the triangle, 2048-point frames) onto the
    25 Hz grid, as power per cell on AudioSpectrum's scale */
inline void melToCells (const float* melDb, int nMel, double sampleRate, float* cellsDb, int nCells = kAudioCells)
{
    if (nMel < 2) { for (int k = 0; k < nCells; ++k) cellsDb[k] = -140.0f; return; }
    auto hzToMel = [] (double f) { return 2595.0 * std::log10 (1.0 + f / 700.0); };
    auto melToHz = [] (double m) { return 700.0 * (std::pow (10.0, m / 2595.0) - 1.0); };
    const double mLo = hzToMel (30.0), mHi = hzToMel (std::min (16000.0, sampleRate * 0.48));
    std::vector<double> c ((size_t) nMel + 2);
    for (int i = 0; i < nMel + 2; ++i) c[(size_t) i] = melToHz (mLo + (mHi - mLo) * i / (nMel + 1));
    // each band as a density (dB per 25 Hz) at its centre frequency
    std::vector<double> fc ((size_t) nMel), d ((size_t) nMel);
    for (int b = 0; b < nMel; ++b)
    {
        const double bw = std::max (1.0, 0.5 * (c[(size_t) b + 2] - c[(size_t) b]));
        fc[(size_t) b] = c[(size_t) b + 1];
        d[(size_t) b] = melDb[b] + 10.0 * std::log10 (kCellHz / bw);     // both use 4|X|^2/N^2 per bin; only the bandwidth differs
    }
    for (int k = 0; k < nCells; ++k)
    {
        const double f = (k + 0.5) * kCellHz;
        if (f <= fc[0]) { cellsDb[k] = (float) d[0]; continue; }
        if (f >= fc[(size_t) nMel - 1]) { cellsDb[k] = (float) d[(size_t) nMel - 1]; continue; }
        int b = 0; while (b + 1 < nMel && fc[(size_t) b + 1] < f) ++b;
        const double t = (hzToMel (f) - hzToMel (fc[(size_t) b])) / (hzToMel (fc[(size_t) b + 1]) - hzToMel (fc[(size_t) b]));
        cellsDb[k] = (float) (d[(size_t) b] + t * (d[(size_t) b + 1] - d[(size_t) b]));
    }
}

/** Non-negative least squares for a few columns: min |t - sum g_v r_v|^2, g >= 0 (projected coordinate descent). */
inline void nnls (const std::vector<const float*>& r, const float* t, int K, float* g, int iterations = 200)
{
    const int V = (int) r.size();
    std::vector<double> rr ((size_t) V, 0.0);
    for (int v = 0; v < V; ++v) for (int k = 0; k < K; ++k) rr[(size_t) v] += (double) r[(size_t) v][k] * r[(size_t) v][k];
    std::vector<double> fit ((size_t) K, 0.0);
    for (int v = 0; v < V; ++v) for (int k = 0; k < K; ++k) fit[(size_t) k] += (double) g[v] * r[(size_t) v][k];
    for (int it = 0; it < iterations; ++it)
        for (int v = 0; v < V; ++v)
        {
            if (rr[(size_t) v] <= 0) { g[v] = 0; continue; }
            double num = 0;
            for (int k = 0; k < K; ++k) num += (double) r[(size_t) v][k] * (t[k] - (fit[(size_t) k] - (double) g[v] * r[(size_t) v][k]));
            const double ng = std::max (0.0, num / rr[(size_t) v]);
            for (int k = 0; k < K; ++k) fit[(size_t) k] += (ng - g[v]) * r[(size_t) v][k];
            g[v] = (float) ng;
        }
}

//==============================================================================
/** Realtime spectral shaping: a short STFT (~5 ms frames, 75 % overlap, sqrt-Hann) whose bin gains come from
    25 Hz cell gains set by the worker (handed over through a lock-free triple buffer, smoothed per frame).
    Latency: one frame (256 samples at 48 kHz). */
class ShapingEq
{
public:
    static constexpr int kMaxN = 512, kBins = kMaxN / 2 + 1;
    void prepare (double rate)
    {
        sr = rate; N = rate > 64000 ? 512 : 256; H = N / 4;
        for (int n = 0; n < N; ++n) win[(size_t) n] = (float) std::sqrt (0.5 - 0.5 * std::cos (dsp::kTwoPi * n / N));
        frame.fill (0); ola.fill (0); outBlock.fill (0); inBlock.fill (0); cnt = 0;
        for (auto& b : gainBuf) b.fill (1.0f);
        cur.fill (1.0f);
    }
    /** worker: gains in dB per 25 Hz cell (nCells from 0 Hz); above the last cell the last value holds */
    void setCellGainsDb (const float* db, int nCells)
    {
        auto& g = gainBuf[(size_t) writeIdx];
        const double bw = sr / N;
        for (int b = 0; b <= N / 2; ++b)
        {
            const double lo = std::max (0.0, (b - 0.5) * bw), hi = (b + 0.5) * bw;
            const int c0 = std::min (nCells - 1, (int) (lo / kCellHz)), c1 = std::min (nCells - 1, (int) (hi / kCellHz));
            double sum = 0; for (int c = c0; c <= c1; ++c) sum += std::pow (10.0, db[c] / 20.0);
            g[(size_t) b] = (float) (sum / (c1 - c0 + 1));
        }
        writeIdx = latest.exchange (writeIdx | 4) & 3;
    }
    /** realtime, in place */
    void process (float* x, int n) noexcept
    {
        for (int i = 0; i < n; ++i)
        {
            const float y = outBlock[(size_t) cnt];
            inBlock[(size_t) cnt] = x[i];
            x[i] = y;
            if (++cnt == H) { cnt = 0; runFrame(); }
        }
    }
    int latencySamples() const { return N; }

private:
    void runFrame() noexcept
    {
        if (latest.load() & 4) readIdx = latest.exchange (readIdx) & 3;
        const auto& tgt = gainBuf[(size_t) readIdx];
        std::memmove (frame.data(), frame.data() + H, sizeof (float) * (size_t) (N - H));
        std::memcpy (frame.data() + (N - H), inBlock.data(), sizeof (float) * (size_t) H);
        if (N == 256) apply (f256, tgt); else apply (f512, tgt);
        for (int i = 0; i < H; ++i) outBlock[(size_t) i] = ola[(size_t) i];
        std::memmove (ola.data(), ola.data() + H, sizeof (float) * (size_t) (N - H));
        std::fill (ola.begin() + (N - H), ola.begin() + N, 0.0f);
    }
    template <int M>
    void apply (const dsp::FFT<M>& fft, const std::array<float, kBins>& tgt) noexcept
    {
        for (int n = 0; n < M; ++n) X[(size_t) n] = cf (frame[(size_t) n] * win[(size_t) n], 0.0f);
        fft.forward (X.data());
        for (int b = 0; b <= M / 2; ++b)
        {
            cur[(size_t) b] += 0.3f * (tgt[(size_t) b] - cur[(size_t) b]);
            X[(size_t) b] *= cur[(size_t) b];
            if (b > 0 && b < M / 2) X[(size_t) (M - b)] = std::conj (X[(size_t) b]);
        }
        fft.inverse (X.data());
        for (int n = 0; n < M; ++n) ola[(size_t) n] += 0.5f * X[(size_t) n].real() * win[(size_t) n];    // sqrt-Hann^2 at 75 % overlap sums to 2
    }
    double sr = 48000;
    int N = 256, H = 64, cnt = 0, writeIdx = 1, readIdx = 2;
    std::atomic<int> latest { 0 };
    std::array<std::array<float, kBins>, 3> gainBuf {};
    std::array<float, kBins> cur {};
    std::array<float, kMaxN> win {}, frame {}, ola {}, inBlock {}, outBlock {};
    std::array<cf, kMaxN> X {};
    dsp::FFT<256> f256;
    dsp::FFT<512> f512;
};

//==============================================================================
/** one voice, for the visual */
struct VoiceView
{
    bool active = false;
    Candidate chosen;
    float gain = 0;                      // its weight in the fit (linear power)
    std::vector<float> shaped;           // its contribution after shaping (dB, kAudioCells)
    std::vector<float> eqDb;             // the shaping EQ (dB, kAudioCells)
    std::string status;                  // set by Radio: receiver and link state
};

/** what the visual shows (copied out under a lock) */
struct TunerView
{
    std::vector<float> input, target, radio;          // current dB, kAudioCells each (target = what is matched)
    std::vector<float> inputHistory, radioHistory;    // kHistory rows x kAudioCells, oldest first
    std::vector<float> curve;                         // voice 1's score over the search range (max over sides), pooled
    double curveLoKHz = 0, curveHiKHz = 0;
    std::vector<Candidate> candidates;                // voice 1's best candidates, best first
    Candidate chosen;                                 // voice 1
    int64_t chosenSinceMs = 0;
    std::vector<float> chosenSegment;                 // the RF dB voice 1 was matched on, as audio cells
    std::vector<float> live;                          // voice 1's live slice dB (IqSpectrum::kCells), centred on liveCentreKHz
    double liveCentreKHz = 0;
    std::array<VoiceView, 4> voices;
    int voiceCount = 1;
    float fitError = 1;                               // |target - fit| / |target| (linear power) with all voices
    float atlasCoverage = 0;                          // fraction of the range seen in the last 30 s
    int localRetunes = 0, serverRetunes = 0, matchCells = 0;
    float retuneLatencyMs = 0, bufferMs = 0;
    bool targetActive = false;
};

class SpectralTuner
{
public:
    static constexpr int kVoices = 4;
    SpectralTuner() { setRange (7000, 7300); for (auto& v : vs) { v.eqDb.fill (0.0f); v.R.fill (0.0f); } }

    AudioSpectrum input, radio;                       // radio = the final (summed) output
    std::array<IqSpectrum, kVoices> live;             // each voice's IQ slice
    std::array<AudioSpectrum, kVoices> pre;           // each voice's audio before shaping
    std::array<ShapingEq, kVoices> eq;                // each voice's shaping (realtime)

    void setOptions (const TunerOptions& o)
    {
        std::lock_guard<std::mutex> l (m);
        opt = o; opt.bandwidthHz = std::clamp (opt.bandwidthHz, 200.0f, 6000.0f); opt.voices = std::clamp (opt.voices, 1, kVoices);
        opt.targetMix = std::clamp (opt.targetMix, 0.0f, 1.0f);
    }
    TunerOptions options() const { std::lock_guard<std::mutex> l (m); return opt; }
    void setRange (double loKHz, double hiKHz) { std::lock_guard<std::mutex> l (m); atlas.setRange (loKHz, hiKHz); scores.assign ((size_t) atlas.cells(), -1.0f); lastAtlas = -1000000; }
    void rangeOf (double& lo, double& hi) const { std::lock_guard<std::mutex> l (m); lo = atlas.loKHz(); hi = atlas.hiKHz(); }
    void addRow (double startKHz, double spanKHz, const uint8_t* bins, int n, int64_t t) { std::lock_guard<std::mutex> l (m); atlas.addRow (startKHz, spanKHz, bins, n, t); }
    void setAtlasCells (int from, const float* v, int n, int64_t t) { std::lock_guard<std::mutex> l (m); atlas.setCells (from, v, n, t); }
    void nextView (double bandwidthKHz, int zoomMax, int& zoom, double& centreKHz) { std::lock_guard<std::mutex> l (m); atlas.nextView (bandwidthKHz, zoomMax, zoom, centreKHz); }
    int atlasCells() const { std::lock_guard<std::mutex> l (m); return atlas.cells(); }
    double atlasKHzAt (int c) const { std::lock_guard<std::mutex> l (m); return atlas.kHzAt (c); }

    /** the network's decoded spectrum: 64 mel bands in dB (any thread, cheap, never blocks) */
    void setTargetMel (const float* melDb, int nMel, double sampleRate = 0)
    {
        nMel = std::clamp (nMel, 0, 64);
        melSeq.fetch_add (1, std::memory_order_acq_rel);
        for (int i = 0; i < nMel; ++i) mel[(size_t) i].store (melDb[i], std::memory_order_relaxed);
        melCount.store (nMel, std::memory_order_relaxed);
        if (sampleRate > 0) melRate.store (sampleRate, std::memory_order_relaxed);
        melSeq.fetch_add (1, std::memory_order_acq_rel);
        melTime.store (wallMs(), std::memory_order_relaxed);
    }

    /** where a voice is now (the radio tells it: "same place" and the score of staying) */
    void setCurrent (int voice, double dialKHz, Side side) { std::lock_guard<std::mutex> l (m); auto& v = vs[(size_t) std::clamp (voice, 0, kVoices - 1)]; v.dial = dialKHz; v.side = side; }
    void noteRetune (bool local, float latencyMs) { std::lock_guard<std::mutex> l (m); (local ? localCount : serverCount)++; if (latencyMs >= 0) lastLatency = latencyMs; }
    void setRetuneStats (int local, int server, float latencyMs, float bufMs) { std::lock_guard<std::mutex> l (m); localCount = local; serverCount = server; lastLatency = latencyMs; bufferMs = bufMs; }
    void setVoiceStatus (int voice, const std::string& s) { std::lock_guard<std::mutex> l (m); vs[(size_t) std::clamp (voice, 0, kVoices - 1)].status = s; }

    /** worker: analyse what arrived, match (voice 1 the target, each next voice the residual), fit the gains,
        compute the shaping, decide retunes. atlasEveryMs throttles the (larger) atlas search. */
    std::vector<Decision> update (int64_t nowMs, int64_t atlasEveryMs = 250)
    {
        {
            std::lock_guard<std::mutex> sl (specLock);          // view() copies these
            input.update(); radio.update();
        }
        for (int v = 0; v < kVoices; ++v) { live[(size_t) v].update(); pre[(size_t) v].update(); }
        std::lock_guard<std::mutex> l (m);
        std::vector<Decision> out;
        const int K = std::clamp ((int) std::lround (opt.bandwidthHz / kCellHz), 8, kAudioCells);
        const int V = opt.voices;
        matchCells = K;
        buildTarget();
        float mx = -200; double mean = 0, var = 0;
        for (int k = 0; k < K; ++k) { mx = std::max (mx, tgtDb[(size_t) k]); mean += tgtDb[(size_t) k]; }
        mean /= K;
        for (int k = 0; k < K; ++k) var += (tgtDb[(size_t) k] - mean) * (tgtDb[(size_t) k] - mean);
        contrast = (float) std::sqrt (var / K);
        // silence, or no spectral structure (white-ish noise): nothing to match, hold still
        targetActive = mx > -90.0f && contrast >= opt.minContrastDb && (useOverride || input.ready() || opt.targetMix > 0);
        if (! targetActive) { cands.clear(); return out; }
        std::array<float, kAudioCells> T {}, res {};
        for (int k = 0; k < K; ++k) T[(size_t) k] = res[(size_t) k] = std::pow (10.0f, tgtDb[(size_t) k] / 10.0f);
        const bool atlasPass = opt.useAtlas && atlas.cells() > 0 && nowMs - lastAtlas >= atlasEveryMs * V;
        if (atlasPass) lastAtlas = nowMs;
        std::vector<const float*> cols;
        for (int v = 0; v < V; ++v)
        {
            auto& vs_ = vs[(size_t) v];
            vs_.active = true;
            // the residual's shape and weights
            float rmx = -200;
            for (int k = 0; k < K; ++k) { a[(size_t) k] = toDb (std::max (res[(size_t) k], T[(size_t) k] * 0.01f)); rmx = std::max (rmx, a[(size_t) k]); }
            for (int k = 0; k < K; ++k)
            {
                a[(size_t) k] = std::max (a[(size_t) k], rmx - 60.0f);
                w[(size_t) k] = opt.energyWeighted ? std::clamp ((a[(size_t) k] - (rmx - 40.0f)) / 40.0f, 0.05f, 1.0f) : 1.0f;
            }
            std::vector<Candidate> found;
            searchLive (v, K, found);
            if (atlasPass) { vs_.atlasCands.clear(); searchAtlas (v, K, nowMs, vs_.atlasCands); }
            for (auto& c : vs_.atlasCands) found.push_back (c);
            // other voices' places are taken (the earlier ones' as just decided, the later ones' as they stand)
            found.erase (std::remove_if (found.begin(), found.end(), [&] (const Candidate& c)
            {
                for (int u = 0; u < V; ++u) if (u != v && std::abs (vs[(size_t) u].dial - c.dialKHz) * 1000.0 < K * kCellHz * 0.5) return true;
                return false;
            }), found.end());
            std::sort (found.begin(), found.end(), [] (const Candidate& x, const Candidate& y) { return x.score > y.score; });
            std::vector<Candidate> kept;
            for (auto& c : found)
            {
                bool near = false;
                for (auto& k : kept) if (std::abs (k.dialKHz - c.dialKHz) * 1000.0 < K * kCellHz * 0.5) { near = true; break; }
                if (! near) kept.push_back (c);
                if (kept.size() >= 6) break;
            }
            // the score of staying
            float stay = -1;
            for (auto& c : found) if (c.side == vs_.side && std::abs (c.dialKHz - vs_.dial) * 1000.0 < 1.5 * kCellHz) stay = std::max (stay, c.score);
            if (v == 0) cands = kept;
            if (! kept.empty())
            {
                const auto& best = kept.front();
                const float f = std::clamp (opt.followSpeed, 0.0f, 1.0f);
                const int64_t dwell = (int64_t) (1000.0 * (1 - f) * (1 - f) + 20.0);
                const float gain = 0.15f * (1 - f) + 0.01f;
                const bool same = best.side == vs_.side && std::abs (best.dialKHz - vs_.dial) * 1000.0 < 1.5 * kCellHz;
                if (best.score >= opt.minScore && ! same && nowMs - vs_.lastJump >= dwell && best.score > stay + gain)
                {
                    out.push_back ({ v, true, best, best.live });
                    vs_.lastJump = nowMs; vs_.chosen = best; vs_.since = nowMs; vs_.dial = best.dialKHz; vs_.side = best.side;
                }
                else if (same) vs_.chosen = best;
            }
            // its contribution and the residual for the next voice
            segment (v, vs_.dial, vs_.side, K, vs_.R.data());
            double num = 0, den = 0;
            for (int k = 0; k < K; ++k) { num += (double) res[(size_t) k] * vs_.R[(size_t) k]; den += (double) vs_.R[(size_t) k] * vs_.R[(size_t) k]; }
            vs_.gain = den > 0 ? (float) std::max (0.0, num / den) : 0.0f;
            for (int k = 0; k < K; ++k) res[(size_t) k] = std::max (res[(size_t) k] - vs_.gain * vs_.R[(size_t) k], 0.0f);
            cols.push_back (vs_.R.data());
        }
        for (int v = V; v < kVoices; ++v) vs[(size_t) v].active = false;
        // fit all gains together, then shape each voice towards its share of the target
        std::array<float, kVoices> g {};
        for (int v = 0; v < V; ++v) g[(size_t) v] = vs[(size_t) v].gain;
        nnls (cols, T.data(), K, g.data());
        double e = 0, t2 = 0;
        for (int k = 0; k < K; ++k)
        {
            double fit = 0; for (int v = 0; v < V; ++v) fit += (double) g[(size_t) v] * vs[(size_t) v].R[(size_t) k];
            e += (T[(size_t) k] - fit) * (T[(size_t) k] - fit); t2 += (double) T[(size_t) k] * T[(size_t) k];
        }
        fitError = t2 > 0 ? (float) std::sqrt (e / t2) : 1.0f;
        for (int v = 0; v < V; ++v)
        {
            auto& vs_ = vs[(size_t) v];
            vs_.gain = g[(size_t) v];
            const auto& P = pre[(size_t) v].power();
            float pmx = -200; for (int k = 0; k < K; ++k) pmx = std::max (pmx, toDb (P[(size_t) k]));
            for (int k = 0; k < kAudioCells; ++k)
            {
                float want = 0.0f;
                if (opt.shaping && pmx > -100.0f)
                {
                    const int kk = std::min (k, K - 1);
                    double sum = 0; for (int u = 0; u < V; ++u) sum += (double) g[(size_t) u] * vs[(size_t) u].R[(size_t) kk];
                    const double share = sum > 1e-20 ? g[(size_t) v] * vs_.R[(size_t) kk] / sum : 1.0 / V;
                    const double desired = T[(size_t) kk] * share;
                    want = std::clamp ((float) (10.0 * std::log10 (std::max (desired, 1e-14) / std::max ((double) P[(size_t) kk], 1e-14))), -30.0f, 24.0f);
                    if (k >= K) want = std::min (want, 0.0f) - 12.0f;      // beyond the matched band: quieter
                }
                vs_.eqDb[(size_t) k] += 0.3f * (want - vs_.eqDb[(size_t) k]);
                vs_.shaped[(size_t) k] = toDb (P[(size_t) k]) + vs_.eqDb[(size_t) k];
            }
            eq[(size_t) v].setCellGainsDb (vs_.eqDb.data(), kAudioCells);
        }
        return out;
    }

    float fitErrorNow() const { std::lock_guard<std::mutex> l (m); return fitError; }
    /** the target's spectral contrast (std of its dB over the matched cells) */
    float targetContrastDb() const { std::lock_guard<std::mutex> l (m); return contrast; }
    /** tests / offline use: match this target (dB per cell) instead of the input */
    void overrideTarget (const float* dbCells) { std::lock_guard<std::mutex> l (m); useOverride = dbCells != nullptr; if (dbCells) std::copy (dbCells, dbCells + kAudioCells, overrideDb.begin()); }
    std::vector<Candidate> candidates() const { std::lock_guard<std::mutex> l (m); return cands; }
    Candidate chosenCandidate (int voice = 0) const { std::lock_guard<std::mutex> l (m); return vs[(size_t) std::clamp (voice, 0, kVoices - 1)].chosen; }
    float voiceGain (int voice) const { std::lock_guard<std::mutex> l (m); return vs[(size_t) std::clamp (voice, 0, kVoices - 1)].gain; }
    /** the target that is being matched (dB per cell) */
    std::array<float, kAudioCells> targetDb() const { std::lock_guard<std::mutex> l (m); return tgtDb; }

    /** the full picture for the visual */
    void view (TunerView& v, int curvePoints = 1024) const
    {
        {
            std::lock_guard<std::mutex> sl (specLock);
            v.input.assign (input.dB().begin(), input.dB().end());
            v.radio.assign (radio.dB().begin(), radio.dB().end());
            input.copyHistory (v.inputHistory); radio.copyHistory (v.radioHistory);
        }
        std::lock_guard<std::mutex> l (m);
        v.target.assign (tgtDb.begin(), tgtDb.end());
        v.curveLoKHz = atlas.loKHz(); v.curveHiKHz = atlas.hiKHz();
        v.curve.assign ((size_t) curvePoints, -1.0f);
        const int n = (int) scores.size();
        for (int c = 0; c < n; ++c)
        {
            const int p = (int) ((int64_t) c * curvePoints / std::max (1, n));
            v.curve[(size_t) p] = std::max (v.curve[(size_t) p], scores[(size_t) c]);
        }
        v.candidates = cands; v.chosen = vs[0].chosen; v.chosenSinceMs = vs[0].since;
        v.live = liveDb; v.liveCentreKHz = liveCentre;
        v.localRetunes = localCount; v.serverRetunes = serverCount; v.retuneLatencyMs = lastLatency; v.bufferMs = bufferMs;
        v.matchCells = matchCells; v.targetActive = targetActive; v.fitError = fitError; v.voiceCount = opt.voices;
        v.atlasCoverage = atlas.coverage (lastAtlas, 30000);
        for (int i = 0; i < kVoices; ++i)
        {
            auto& o = v.voices[(size_t) i]; const auto& s = vs[(size_t) i];
            o.active = s.active; o.chosen = s.chosen; o.gain = s.gain; o.status = s.status;
            o.eqDb.assign (s.eqDb.begin(), s.eqDb.end()); o.shaped.assign (s.shaped.begin(), s.shaped.end());
        }
        v.chosenSegment.assign ((size_t) matchCells, -140.0f);
        for (int k = 0; k < matchCells; ++k) v.chosenSegment[(size_t) k] = toDb (vs[0].R[(size_t) k]);
    }

private:
    struct VoiceState
    {
        bool active = false;
        Candidate chosen;
        int64_t lastJump = -1000000, since = 0;
        double dial = 0;
        Side side = Side::USB;
        float gain = 0;
        std::array<float, kAudioCells> R {}, eqDb {}, shaped {};
        std::vector<Candidate> atlasCands;
        std::string status;
    };
    static int64_t wallMs() { return (int64_t) std::chrono::duration_cast<std::chrono::milliseconds> (std::chrono::steady_clock::now().time_since_epoch()).count(); }
    bool sideOn (Side s) const { return s == Side::USB ? opt.usb : s == Side::LSB ? opt.lsb : opt.am; }

    void buildTarget()
    {
        if (useOverride) { tgtDb = overrideDb; return; }
        const auto& in = input.dB();
        std::array<float, kAudioCells> melCells {};
        bool haveMel = false;
        if (opt.targetMix > 0 && wallMs() - melTime.load() < 1000)
        {
            float tmp[64]; int n = 0;
            for (int tries = 0; tries < 4; ++tries)
            {
                const uint32_t s1 = melSeq.load (std::memory_order_acquire);
                if (s1 & 1) continue;
                n = melCount.load (std::memory_order_relaxed);
                for (int i = 0; i < n; ++i) tmp[i] = mel[(size_t) i].load (std::memory_order_relaxed);
                if (melSeq.load (std::memory_order_acquire) == s1) { haveMel = n > 1; break; }
            }
            if (haveMel) melToCells (tmp, n, melRate.load(), melCells.data());
        }
        const float mix = haveMel ? opt.targetMix : 0.0f;
        for (int k = 0; k < kAudioCells; ++k) tgtDb[(size_t) k] = (1 - mix) * in[(size_t) k] + mix * melCells[(size_t) k];
    }
    void searchLive (int v, int K, std::vector<Candidate>& found)
    {
        auto& lv = live[(size_t) v];
        if (! opt.useLive || ! lv.ready()) return;
        const auto& r = lv.dB();
        const double c0 = lv.centreKHz() - IqSpectrum::kHalf * kCellHz / 1000.0;
        if (opt.usb || opt.lsb)
            for (int c = 0; c <= IqSpectrum::kCells; ++c)
                for (Side s : { Side::USB, Side::LSB })
                {
                    if (! sideOn (s)) continue;
                    const float sc = nccAt (a.data(), w.data(), K, r.data(), IqSpectrum::kCells, c, s);
                    if (sc > -1) found.push_back ({ c0 + c * kCellHz / 1000.0, s, sc + opt.liveBonus, true, 0 });
                }
        if (opt.am)
        {
            findCarriers (r.data(), IqSpectrum::kCells, K, carriers);
            for (int c : carriers)
            {
                const float sc = nccAt (a.data(), w.data(), K, r.data(), IqSpectrum::kCells, c, Side::AM);
                if (sc > -1) found.push_back ({ carrierKHz (r.data(), IqSpectrum::kCells, c, c0), Side::AM, sc + opt.liveBonus, true, 0 });
            }
        }
        if (v == 0) { liveDb.assign (r.begin(), r.end()); liveCentre = lv.centreKHz(); }
    }
    void searchAtlas (int v, int K, int64_t nowMs, std::vector<Candidate>& found)
    {
        const int n = atlas.cells();
        const float* rf = atlas.dB().data();
        const int step = std::max (1, n / 16000);
        // sidebands: every dial position (on a coarser step for very wide ranges)
        auto bestSsb = [&] (int c, Side& bs)
        {
            float b = -2;
            for (Side s : { Side::USB, Side::LSB })
                if (sideOn (s)) { const float sc = nccAt (a.data(), w.data(), K, rf, n, c, s); if (sc > b) { b = sc; bs = s; } }
            return b;
        };
        std::vector<float> sc ((size_t) n, -1.0f);
        std::vector<uint8_t> sd ((size_t) n, (uint8_t) Side::USB);
        if (opt.usb || opt.lsb)
            for (int c = 0; c < n; c += step) { Side bs = Side::USB; sc[(size_t) c] = bestSsb (c, bs); sd[(size_t) c] = (uint8_t) bs; }
        // AM: only on carriers (anywhere else an envelope detector makes a mess of whatever is there, not this)
        if (opt.am)
        {
            findCarriers (rf, n, K, carriers);
            for (int c : carriers)
            {
                const float b = nccAt (a.data(), w.data(), K, rf, n, c, Side::AM);
                if (b > sc[(size_t) c]) { sc[(size_t) c] = b; sd[(size_t) c] = (uint8_t) Side::AM; }
            }
        }
        std::vector<int> top;
        for (int c = 0; c < n; ++c)
        {
            if (sc[(size_t) c] <= -1) continue;
            if (top.size() == 8 && sc[(size_t) c] <= sc[(size_t) top.back()]) continue;
            top.push_back (c);
            std::sort (top.begin(), top.end(), [&] (int x, int y) { return sc[(size_t) x] > sc[(size_t) y]; });
            if (top.size() > 8) top.pop_back();
        }
        auto add = [&] (int c, Side s, float b)
        {
            int64_t oldest = nowMs;
            for (int k = -K; k < K; ++k) if (c + k >= 0 && c + k < n && atlas.times()[(size_t) (c + k)] > 0) oldest = std::min (oldest, atlas.times()[(size_t) (c + k)]);
            found.push_back ({ s == Side::AM ? carrierKHz (rf, n, c, atlas.loKHz()) : atlas.kHzAt (c), s, b, false, nowMs - oldest });
        };
        for (int c0 : top)
        {
            if ((Side) sd[(size_t) c0] == Side::AM) { add (c0, Side::AM, sc[(size_t) c0]); continue; }
            for (int c = std::max (0, c0 - step); c <= std::min (n - 1, c0 + step); ++c)
            {
                Side bs = Side::USB;
                const float b = bestSsb (c, bs);
                if (b > sc[(size_t) c]) { sc[(size_t) c] = b; sd[(size_t) c] = (uint8_t) bs; }
                if (b > -1) add (c, bs, b);
            }
        }
        if (v == 0) scores.swap (sc);
    }
    /** linear power of the RF at a dial position, as audio cells: the voice's live slice if it covers it, else the atlas */
    void segment (int v, double dial, Side side, int K, float* out) const
    {
        for (int k = 0; k < K; ++k) out[k] = 0.0f;
        const auto& lv = live[(size_t) v];
        const double half = IqSpectrum::kHalf * kCellHz / 1000.0;
        const bool inLive = lv.ready() && std::abs (dial - lv.centreKHz()) * 1000.0 + K * kCellHz <= half * 1000.0;
        const float* rf = inLive ? lv.dB().data() : atlas.dB().data();
        const int n = inLive ? IqSpectrum::kCells : atlas.cells();
        const double base = inLive ? lv.centreKHz() - half : atlas.loKHz();
        if (n <= 0) return;
        if (side == Side::AM)
        {
            // the carrier: the strongest cell at the dial (+-50 Hz)
            const int cd = (int) std::floor ((dial - base) * 1000.0 / kCellHz);
            int c = cd;
            for (int d = -2; d <= 2; ++d) if (cd + d >= 0 && cd + d < n && (c < 0 || c >= n || rf[cd + d] > rf[c])) c = cd + d;
            float fold[kAudioCells];
            if (K <= kAudioCells && amFold (rf, n, c, K, fold)) for (int k = 0; k < K; ++k) out[k] = std::pow (10.0f, fold[k] / 10.0f);
            return;
        }
        const int c = (int) std::lround ((dial - base) * 1000.0 / kCellHz);
        for (int k = 0; k < K; ++k)
        {
            float d;
            const int u = c + k, l = c - 1 - k;
            if (side == Side::USB) { if (u < 0 || u >= n) continue; d = rf[u]; }
            else if (side == Side::LSB) { if (l < 0 || l >= n) continue; d = rf[l]; }
            else { if (u < 0 || u >= n || l < 0 || l >= n) continue; d = 0.5f * (rf[u] + rf[l]); }
            out[k] = std::pow (10.0f, d / 10.0f);
        }
    }

    mutable std::mutex m, specLock;
    TunerOptions opt;
    Atlas atlas;
    std::vector<float> scores, liveDb;
    std::vector<int> carriers;                        // scratch (worker)
    std::array<float, kAudioCells> a {}, w {}, tgtDb {};
    std::array<VoiceState, kVoices> vs;
    std::vector<Candidate> cands;
    double liveCentre = 0;
    int64_t lastAtlas = -1000000;
    int localCount = 0, serverCount = 0, matchCells = 0;
    float lastLatency = 0, bufferMs = 0, fitError = 1, contrast = 0;
    bool targetActive = false, useOverride = false;
    std::array<float, kAudioCells> overrideDb {};
    std::array<std::atomic<float>, 64> mel {};
    std::atomic<int> melCount { 0 };
    std::atomic<uint32_t> melSeq { 0 };
    std::atomic<double> melRate { 48000.0 };
    std::atomic<int64_t> melTime { -1000000 };
};
} // namespace ns::radio::match
