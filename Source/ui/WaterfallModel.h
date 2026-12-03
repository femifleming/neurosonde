// Neurosonde radio — what the receiver view's waterfall is made of, JUCE-free (tests/RadioDspCheck checks it):
//   the frequency <-> pixel mapping and the zoom / pan rules (zoom about a point, the view kept inside the receiver's
//   band), the axes (kHz ticks that follow the zoom, seconds-ago ticks from the rows' own arrival times), the brightness
//   map (dB -> grey, even steps of perceived lightness, CIE L*; optionally in 10 dB steps), and the data plane: one
//   pixel row per received row, newest first, in a ring (a new row moves nothing; drawing it is two blits), each pixel
//   the strongest bin under it (a carrier narrower than a pixel stays visible), 0 where the row did not cover it.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace ns::ui::wf
{
//==============================================================================
// the view: kHz <-> x (pixels from the left edge of the plot, width px)

inline double xToKHz (double x, double startKHz, double spanKHz, double width) { return startKHz + x / std::max (1.0, width) * spanKHz; }
inline double kHzToX (double kHz, double startKHz, double spanKHz, double width) { return (kHz - startKHz) / std::max (1e-9, spanKHz) * width; }

/** the centre of a view of span kHz, kept inside 0..bw (as the receiver keeps it) */
inline double clampCentre (double centreKHz, double spanKHz, double bwKHz) { return std::clamp (centreKHz, spanKHz / 2, std::max (spanKHz / 2, bwKHz - spanKHz / 2)); }
inline double spanAt (int zoom, double bwKHz) { return bwKHz / std::pow (2.0, zoom); }
inline double startOf (double centreKHz, double spanKHz, double bwKHz) { return std::clamp (centreKHz - spanKHz / 2, 0.0, std::max (0.0, bwKHz - spanKHz)); }

/** zoom by dz steps (each halves or doubles the span) about anchorKHz: the frequency under the anchor stays where it
    is on screen (unless the band's edge stops the view), the zoom stays in 0..zoomMax */
inline void zoomAbout (int zoom, double centreKHz, double anchorKHz, int dz, double bwKHz, int zoomMax, int& newZoom, double& newCentre)
{
    newZoom = std::clamp (zoom + dz, 0, std::max (0, zoomMax));
    const double span = spanAt (zoom, bwKHz), start = startOf (centreKHz, span, bwKHz);
    const double u = std::clamp ((anchorKHz - start) / span, 0.0, 1.0);            // where the anchor is, 0..1 across
    const double ns = spanAt (newZoom, bwKHz);
    newCentre = clampCentre (anchorKHz - u * ns + ns / 2, ns, bwKHz);
}

//==============================================================================
// axes

struct FreqTicks
{
    double step = 1, minorStep = 0;   // kHz
    int decimals = 0;                 // for the labels
    std::vector<double> major, minor; // kHz, inside the view
};
/** labelled ticks at 1 / 2 / 5 x 10^n kHz, at least minLabelPx apart, minor ticks between them when there is room */
inline FreqTicks freqTicks (double startKHz, double spanKHz, double width, double minLabelPx = 80)
{
    FreqTicks t;
    static const double steps[] = { 0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1, 2, 5, 10, 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000 };
    const double pxPerKHz = width / std::max (1e-9, spanKHz);
    t.step = steps[sizeof steps / sizeof steps[0] - 1];
    for (double s : steps) if (s * pxPerKHz >= minLabelPx) { t.step = s; break; }
    t.decimals = t.step >= 1 ? 0 : t.step >= 0.1 ? 1 : 2;
    const double lead = std::round (t.step / std::pow (10.0, std::floor (std::log10 (t.step) + 1e-9)));   // 1, 2 or 5
    const double minor = t.step / (lead == 2 ? 4 : 5);
    t.minorStep = minor * pxPerKHz >= 6 ? minor : (t.step / 2) * pxPerKHz >= 6 ? t.step / 2 : 0;
    const double end = startKHz + spanKHz;
    for (double k = std::ceil (startKHz / t.step - 1e-9); k * t.step <= end + 1e-9; k += 1) t.major.push_back (k * t.step);
    if (t.minorStep > 0)
        for (double k = std::ceil (startKHz / t.minorStep - 1e-9); k * t.minorStep <= end + 1e-9; k += 1)
        {
            const double f = k * t.minorStep;
            if (std::abs (f / t.step - std::round (f / t.step)) > 1e-6) t.minor.push_back (f);
        }
    return t;
}
/** a step for the seconds-ago ticks: the smallest of 0.5 / 1 / 2 / 5 / 10 / 15 / 30 s, 1 / 2 / 5 / 10 min that is at
    least minPx apart at pxPerSecond */
inline double timeStep (double pxPerSecond, double minPx = 36)
{
    static const double steps[] = { 0.5, 1, 2, 5, 10, 15, 30, 60, 120, 300, 600, 1800 };
    for (double s : steps) if (s * pxPerSecond >= minPx) return s;
    return 3600;
}

//==============================================================================
// the brightness map: dB -> grey. Lightness (CIE L*) rises evenly with dB between the floor (black) and the ceiling
// (white), so equal dB differences look equally different anywhere on the scale; stepDb > 0 puts it in bands
// (each band the lightness of its lower edge) whose edges are contours of equal level, read off the legend.

inline double lstarToSrgb01 (double L)
{
    L = std::clamp (L, 0.0, 100.0);
    const double Y = L > 8.0 ? std::pow ((L + 16.0) / 116.0, 3.0) : L / 903.2963;
    const double s = Y <= 0.0031308 ? 12.92 * Y : 1.055 * std::pow (Y, 1.0 / 2.4) - 0.055;
    return std::clamp (s, 0.0, 1.0);
}
inline double srgb01ToLstar (double s)
{
    const double Y = s <= 0.04045 ? s / 12.92 : std::pow ((s + 0.055) / 1.055, 2.4);
    return Y > 0.008856 ? 116.0 * std::cbrt (Y) - 16.0 : 903.2963 * Y;
}
/** the lightness 0..1 of a level */
inline double levelOf (float db, float floorDb, float ceilDb, float stepDb = 0)
{
    const double range = std::max (1.0f, ceilDb - floorDb);
    double t = (db - floorDb) / range;
    if (stepDb > 0) t = std::floor (t * range / stepDb + 1e-9) * stepDb / range;
    return std::clamp (t, 0.0, 1.0);
}
/** grey byte for every waterfall byte (dB = byte - 255); [0] is unused (0 = no data) */
inline void buildLut (float floorDb, float ceilDb, float stepDb, std::array<uint8_t, 256>& lut)
{
    for (int b = 0; b < 256; ++b) lut[(size_t) b] = (uint8_t) std::lround (255.0 * lstarToSrgb01 (100.0 * levelOf ((float) b - 255.0f, floorDb, ceilDb, stepDb)));
}

//==============================================================================
/** one received row onto the view's pixels: each pixel the strongest bin under it (bins are dB bytes; 0 never occurs
    in data here: it is kept for "no data"), 0 where the row does not reach */
inline void resampleRow (const uint8_t* bins, int n, double rowStartKHz, double rowSpanKHz, double viewStartKHz, double viewSpanKHz, int width, uint8_t* out)
{
    const double bin = rowSpanKHz / std::max (1, n);
    for (int x = 0; x < width; ++x)
    {
        const double f0 = viewStartKHz + viewSpanKHz * x / width, f1 = viewStartKHz + viewSpanKHz * (x + 1) / width;
        if (f1 <= rowStartKHz || f0 >= rowStartKHz + rowSpanKHz || n <= 0) { out[x] = 0; continue; }
        int b0 = (int) std::floor ((f0 - rowStartKHz) / bin), b1 = (int) std::ceil ((f1 - rowStartKHz) / bin) - 1;
        b0 = std::clamp (b0, 0, n - 1); b1 = std::clamp (b1, b0, n - 1);
        uint8_t m = 1;
        for (int b = b0; b <= b1; ++b) m = std::max (m, bins[b]);
        out[x] = m;
    }
}

/** the waterfall's pixels: height rows of width bytes, newest first (y = 0), in a ring */
class Plane
{
public:
    void resize (int w, int h) { width = std::max (1, w); height = std::max (1, h); px.assign ((size_t) width * height, 0); times.assign ((size_t) height, 0); head = 0; count = 0; }
    void clear() { std::fill (px.begin(), px.end(), (uint8_t) 0); std::fill (times.begin(), times.end(), (int64_t) 0); head = 0; count = 0; }
    int w() const { return width; }
    int h() const { return height; }
    int rows() const { return count; }
    /** a new row: returns its ring index (where to draw it) */
    int push (const uint8_t* bins, int n, double rowStartKHz, double rowSpanKHz, double viewStartKHz, double viewSpanKHz, int64_t timeMs)
    {
        head = (head + height - 1) % height;
        resampleRow (bins, n, rowStartKHz, rowSpanKHz, viewStartKHz, viewSpanKHz, width, px.data() + (size_t) head * width);
        times[(size_t) head] = timeMs;
        count = std::min (count + 1, height);
        return head;
    }
    /** ring index of the row y rows below the newest (y = 0 newest), or -1 */
    int ringRow (int y) const { return y >= 0 && y < count ? (head + y) % height : -1; }
    int headRow() const { return head; }
    const uint8_t* row (int ring) const { return px.data() + (size_t) ring * width; }
    uint8_t at (int x, int y) const { const int r = ringRow (y); return r < 0 || x < 0 || x >= width ? (uint8_t) 0 : px[(size_t) r * width + (size_t) x]; }
    int64_t timeAt (int y) const { const int r = ringRow (y); return r < 0 ? 0 : times[(size_t) r]; }
    int64_t newestTime() const { return count > 0 ? times[(size_t) head] : 0; }
    /** the first row (from the top) that arrived at least ageMs before the newest one, or -1 if the history is shorter */
    int yForAge (int64_t ageMs) const
    {
        const int64_t t0 = newestTime();
        for (int y = 0; y < count; ++y) if (t0 - timeAt (y) >= ageMs) return y;
        return -1;
    }
    /** rows a second, from the arrival times of the newest rows (up to the last 64), 0 if not known */
    double rowsPerSecond() const
    {
        const int k = std::min (count, 64) - 1;
        if (k < 2) return 0;
        const double dt = (double) (timeAt (0) - timeAt (k)) / 1000.0;
        return dt > 0 ? k / dt : 0;
    }
    /** level statistics of what is shown: the p-quantile of the received dB (no-data pixels left out); false if none */
    bool quantileDb (double p, float& db) const
    {
        std::array<int64_t, 256> hist {};
        int64_t n = 0;
        for (int y = 0; y < count; ++y) { const auto* r = row (ringRow (y)); for (int x = 0; x < width; ++x) if (r[x]) { ++hist[r[x]]; ++n; } }
        if (n == 0) return false;
        const int64_t want = (int64_t) std::llround (std::clamp (p, 0.0, 1.0) * (double) (n - 1));
        int64_t acc = 0;
        for (int b = 1; b < 256; ++b) { acc += hist[(size_t) b]; if (acc > want) { db = (float) b - 255.0f; return true; } }
        db = 0; return true;
    }
private:
    int width = 1, height = 1, head = 0, count = 0;
    std::vector<uint8_t> px;
    std::vector<int64_t> times;
};
} // namespace ns::ui::wf
