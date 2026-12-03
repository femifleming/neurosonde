// Neurosonde — the radio page: a shortwave receiver on the KiwiSDR network, drawn like everything else here (black,
// white, hairlines, mono numbers). Four views, chosen by the small tabs at its top:
//   receiver       the frequency, VFOs, modes, the passband, the S-meter and its plot | the waterfall + spectrum with the
//                  receiver's DX labels and a band-plan strip, a kHz scale, a seconds-ago axis and a dB legend (1.3:
//                  WaterfallModel.h) | the receiver, DSP, memories, logbook, recording
//   match          the shortwave engine: what it is doing and why, the target spectrogram against the radio's, each
//                  voice (the score of staying and of the best place, why it holds or moves), the target against the
//                  stretch voice 1 plays, its best places, the score over the search range per sideband; the rules and
//                  the latest retunes beside the controls
//   stations       every public KiwiSDR (search, sort, favourites) | the websdr.org directory (opens in the browser)
//   space weather  the N0NBH solar-terrestrial data in full, the HF / VHF conditions, Kp and the solar wind
#pragma once
#include "Widgets.h"
#include "ScenesView.h"
#include "WaterfallModel.h"
#include "../Plugin.h"

namespace ns::ui
{
/** a bar bound to a getter / setter (the radio's settings are not plug-in parameters) */
class FnBar : public juce::Component
{
public:
    FnBar (juce::String label, std::function<float()> get01, std::function<void (float)> set01, std::function<juce::String()> text)
        : name (std::move (label)), get (std::move (get01)), set (std::move (set01)), txt (std::move (text)) { setRepaintsOnMouseActivity (true); }
    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat(); auto top = r.removeFromTop (r.getHeight() * 0.5f);
        g.setFont (font (11)); g.setColour (isMouseOverOrDragging() ? C::text : C::text2); g.drawText (name, top.reduced (2, 0), juce::Justification::bottomLeft);
        g.setFont (mono (10.5f)); g.setColour (C::text); g.drawText (txt(), top.reduced (2, 0), juce::Justification::bottomRight);
        auto tr = r.reduced (2, 0).withTrimmedTop (3).withHeight (7); const float v = juce::jlimit (0.0f, 1.0f, get());
        const int n = std::max (10, (int) (tr.getWidth() / 3));
        for (int k = 0; k <= n; ++k)
        {
            const float x = tr.getX() + tr.getWidth() * k / n; const bool lit = (float) k / n <= v + 1e-4f;
            const float h = k % 10 == 0 ? 7.0f : k % 5 == 0 ? 5.0f : 3.0f;
            g.setColour (lit ? juce::Colours::white.withAlpha (0.9f) : juce::Colours::white.withAlpha (0.16f));
            g.fillRect (x, tr.getBottom() - (lit ? std::max (h, 4.0f) : h), 1.0f, lit ? std::max (h, 4.0f) : h);
        }
    }
    void mouseDown (const juce::MouseEvent& e) override { drag (e); }
    void mouseDrag (const juce::MouseEvent& e) override { drag (e); }
private:
    void drag (const juce::MouseEvent& e) { set (juce::jlimit (0.0f, 1.0f, (e.position.x - 2) / (float) std::max (1, getWidth() - 4))); repaint(); }
    juce::String name; std::function<float()> get; std::function<void (float)> set; std::function<juce::String()> txt;
};

/** a row of small text buttons, one lit (a choice that is not a parameter) */
class FnChoice : public juce::Component
{
public:
    FnChoice (juce::StringArray items, std::function<int()> get, std::function<void (int)> set, juce::String label = {})
        : it (std::move (items)), g (std::move (get)), s (std::move (set)), name (std::move (label)) { setRepaintsOnMouseActivity (true); }
    void paint (juce::Graphics& gr) override
    {
        auto r = getLocalBounds().toFloat();
        if (name.isNotEmpty()) { gr.setFont (font (11)); gr.setColour (C::text2); gr.drawText (name, r.removeFromLeft (labelW), juce::Justification::centredLeft); }
        const int cur = g(); const float w = r.getWidth() / std::max (1, it.size());
        for (int i = 0; i < it.size(); ++i)
        {
            auto c = r.withWidth (w).withX (r.getX() + i * w).reduced (1, 2);
            if (i == cur) { gr.setColour (juce::Colours::white); gr.fillRect (c); } else { gr.setColour (juce::Colours::white.withAlpha (0.14f)); gr.drawRect (c, 1.0f); }
            gr.setFont (mono (10)); gr.setColour (i == cur ? juce::Colours::black : C::text2); gr.drawText (it[i], c, juce::Justification::centred);
        }
    }
    void mouseDown (const juce::MouseEvent& e) override
    {
        auto r = getLocalBounds().toFloat(); if (name.isNotEmpty()) r.removeFromLeft (labelW);
        const int i = juce::jlimit (0, it.size() - 1, (int) ((e.position.x - r.getX()) / (r.getWidth() / std::max (1, it.size()))));
        s (i); repaint();
    }
    float labelW = 70;
private:
    juce::StringArray it; std::function<int()> g; std::function<void (int)> s; juce::String name;
};

inline juce::String khzText (double kHz) { return juce::String (kHz, kHz < 10000 ? 2 : 2); }
/** a number with exactly this many decimals (juce::String (x, 0) would print it in full) */
inline juce::String fixed (double x, int decimals) { return decimals <= 0 ? juce::String ((juce::int64) std::llround (x)) : juce::String (x, decimals); }

/** grey levels for the band plan (no colour: brightness and hatching tell the services apart) */
inline float allocationGrey (radio::Allocation a)
{
    using A = radio::Allocation;
    switch (a) { case A::Amateur: return 0.85f; case A::Broadcast: return 0.6f; case A::Time: return 1.0f; case A::Aero: return 0.35f; case A::Maritime: return 0.45f; default: return 0.25f; }
}

//==============================================================================
/** the waterfall + spectrum (1.3, rebuilt). Top to bottom: the receiver's DX labels; the spectrum (average, dotted
    peak) on a dB axis; the frequency scale with the passband, the dial, the other VFO and (match mode) the voices; the
    waterfall with a seconds-ago axis on the left and the brightness legend on the right; the band plan; a status line.
    Everything on it is received data or says what it is: rows are drawn as they arrive (one pixel row each, into a
    ring: a new row moves nothing), each pixel the strongest bin under it; where no data was received the waterfall
    shows a dot grid, not black (black is a level: the floor). Zoom: wheel / pinch about the pointer, the buttons
    about the dial; pan: drag the scale, or scroll sideways; click (or drag) anywhere else to tune; drag a passband
    edge on the scale or the spectrum to set it. */
class WaterfallView : public juce::Component, private juce::Timer
{
public:
    explicit WaterfallView (Processor& p) : proc (p) { setOpaque (true); startTimerHz (30); }
    ~WaterfallView() override { stopTimer(); }

    // ---- what the tests (and the page's buttons) use
    float plotX0() const { return (float) kGutterL; }
    float plotWidth() const { return (float) std::max (1, getWidth() - kGutterL - kGutterR); }
    double kHzAtX (float x) const { const auto v = rx().getWaterfallView(); return wf::xToKHz (x - plotX0(), v.startKHz, v.spanKHz, plotWidth()); }
    float xAtKHz (double kHz) const { const auto v = rx().getWaterfallView(); return plotX0() + (float) wf::kHzToX (kHz, v.startKHz, v.spanKHz, plotWidth()); }
    juce::Rectangle<int> waterfallArea() const { return wfR; }
    juce::Rectangle<int> scaleArea() const { return scaleR; }
    juce::Rectangle<int> spectrumArea() const { return specR; }
    const wf::Plane& dataPlane() const { return plane; }
    /** what the waterfall says instead of data ("" while rows arrive) */
    juce::String emptyText() const
    {
        auto& r = rx();
        if (! r.isEnabled()) return "not connected";
        if (r.waterfallRowsWritten() == 0 || plane.rows() == 0) return "no waterfall data yet";
        if (stalledSeconds() > 3.0) return "no new rows for " + juce::String (juce::roundToInt (stalledSeconds())) + " s";
        return {};
    }
    double stalledSeconds() const { return plane.rows() > 0 ? (double) (juce::Time::currentTimeMillis() - plane.newestTime()) / 1000.0 : 0.0; }
    struct PaintTime { double lastMs = 0, maxMs = 0, totalMs = 0; int count = 0; } paintTime;
    float stepDb = 0;                   // 0: a smooth brightness map; 10: in 10 dB steps (contours of equal level)
    bool canZoomPan() const { return ! rx().waterfallShowsMatch(); }
    /** zoom by dz steps about a frequency (it stays where it is on screen) */
    void zoomAbout (int dz, double anchorKHz)
    {
        if (! canZoomPan()) return;
        auto& r = rx(); const auto v = r.getWaterfallView();
        int z; double c; wf::zoomAbout (v.zoom, v.centreKHz, anchorKHz, dz, v.bandwidthKHz, v.zoomMax, z, c);
        r.setWaterfallView (z, c);
        repaint();
    }
    /** the buttons: about the dial when it is in view, else about the middle; zooming in brings the dial into view */
    void zoomAboutDial (int dz)
    {
        auto& r = rx(); const auto v = r.getWaterfallView(); const double f = r.getFrequency();
        const bool seen = f >= v.startKHz && f <= v.startKHz + v.spanKHz;
        if (seen || dz < 0) zoomAbout (dz, seen ? f : v.startKHz + v.spanKHz / 2);
        else if (canZoomPan()) { r.setWaterfallView (v.zoom + dz, f); repaint(); }
    }
    /** where the pointer is, as if the mouse were there (screenshots, the video manual) */
    void showPointer (juce::Point<float> p) { hover = p; repaint(); }
    /** click-to-tune: the frequency under x, to 10 Hz */
    void tuneAt (float x) { rx().setFrequency (std::round (kHzAtX (x) * 100) / 100); repaint(); }
    void pan (double dKHz) { if (! canZoomPan()) return; auto& r = rx(); const auto v = r.getWaterfallView(); r.setWaterfallView (v.zoom, v.centreKHz + dKHz); repaint(); }
    /** floor at the median level shown (the noise) less 6 dB, ceiling 6 dB over the strongest 0.1 %, at least 30 dB apart,
        both on 5 dB */
    bool autoRange()
    {
        float med, top;
        if (! plane.quantileDb (0.5, med) || ! plane.quantileDb (0.999, top)) return false;
        const float lo = 5.0f * std::floor ((med - 6.0f) / 5.0f), hi = std::max (lo + 30.0f, 5.0f * std::ceil ((top + 6.0f) / 5.0f));    // (on 5 dB)
        rx().setWaterfallRange (lo, hi);
        repaint();
        return true;
    }

    void resized() override
    {
        auto r = getLocalBounds();
        statusR = r.removeFromBottom (14);
        planR = r.removeFromBottom (14);
        dxR = r.removeFromTop (30);
        specR = r.removeFromTop (std::clamp (r.getHeight() / 5, 56, 96)).withTrimmedLeft (kGutterL).withTrimmedRight (kGutterR);
        scaleR = r.removeFromTop (30).withTrimmedLeft (kGutterL).withTrimmedRight (kGutterR);
        wfR = r.withTrimmedLeft (kGutterL).withTrimmedRight (kGutterR);
        dxR = dxR.withTrimmedLeft (kGutterL).withTrimmedRight (kGutterR);
        planR = planR.withTrimmedLeft (kGutterL).withTrimmedRight (kGutterR);
    }

    void paint (juce::Graphics& g) override
    {
        const double t0 = juce::Time::getMillisecondCounterHiRes();
        auto& r = rx();
        g.fillAll (juce::Colours::black);
        const auto v = r.getWaterfallView();
        sync (v);
        // the waterfall: newest row at the top; two blits of the ring
        if (plane.w() == img.getWidth() && img.isValid())
        {
            const int H = plane.h(), head = plane.headRow();
            g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
            g.drawImage (img, wfR.getX(), wfR.getY(), plane.w(), H - head, 0, head, plane.w(), H - head);
            if (head > 0) g.drawImage (img, wfR.getX(), wfR.getY() + H - head, plane.w(), head, 0, 0, plane.w(), head);
        }
        hoverDb = levelUnderPointer();          // (before the legend, which marks it)
        drawSpectrum (g, v);
        drawScale (g, v);
        drawTimeAxis (g);
        drawLegend (g, v);
        drawDx (g, v);
        drawPlan (g, v);
        drawMarkers (g, v);
        drawEmpty (g);
        drawHover (g, v);
        drawStatus (g, v);
        drawLink (g);
        const double ms = juce::Time::getMillisecondCounterHiRes() - t0;
        paintTime.lastMs = ms; paintTime.maxMs = std::max (paintTime.maxMs, ms); paintTime.totalMs += ms; ++paintTime.count;
    }

    // ---- the mouse
    void mouseMove (const juce::MouseEvent& e) override { hover = e.position; updateCursor(); repaint(); }
    void mouseExit (const juce::MouseEvent&) override { hover = { -1, -1 }; repaint(); }
    void mouseDown (const juce::MouseEvent& e) override
    {
        hover = e.position; drag = Drag::None;
        if (! inPlotX (e.position.x)) return;
        auto& r = rx(); const auto v = r.getWaterfallView();
        if (scaleR.toFloat().contains (e.position) && edgeAt (e.position.x) < 0)
        {
            if (! canZoomPan()) return;
            drag = Drag::Pan; panCentre = v.centreKHz; panX = e.position.x; return;
        }
        edge = edgeAt (e.position.x);
        if (edge >= 0) { drag = Drag::Edge; return; }
        drag = Drag::Tune;
        tuneAt (e.position.x);
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        hover = e.position;
        auto& r = rx(); const auto v = r.getWaterfallView();
        const double kHz = kHzAtX (e.position.x);
        if (drag == Drag::Pan) r.setWaterfallView (v.zoom, panCentre - (e.position.x - panX) / plotWidth() * v.spanKHz);
        else if (drag == Drag::Edge)
        {
            auto pb = r.getPassband(); const float hz = (float) ((kHz - r.getFrequency()) * 1000);
            if (edge == 0) pb.lo = std::min (hz, pb.hi - 50); else pb.hi = std::max (hz, pb.lo + 50);
            r.setPassband (pb.lo, pb.hi);
        }
        else if (drag == Drag::Tune) tuneAt (e.position.x);
        repaint();
    }
    void mouseUp (const juce::MouseEvent&) override { drag = Drag::None; updateCursor(); }
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        if (! canZoomPan()) return;
        const auto v = rx().getWaterfallView();
        const float dx = w.deltaX != 0 ? w.deltaX : (e.mods.isShiftDown() ? w.deltaY : 0.0f);
        if (dx != 0) { pan (-dx * 0.25 * v.spanKHz); return; }      // sideways: pan (a quarter of the view per full swipe)
        // up/down: zoom about the pointer; a trackpad's small deltas add up to a step, a wheel notch is one
        wheelAcc = w.isSmooth ? wheelAcc + w.deltaY : (w.deltaY > 0 ? 1.0f : -1.0f);
        if (std::abs (wheelAcc) >= 0.3f) { zoomAbout (wheelAcc > 0 ? 1 : -1, kHzAtX (juce::jlimit (plotX0(), plotX0() + plotWidth(), e.position.x))); wheelAcc = 0; }
    }
    void mouseMagnify (const juce::MouseEvent& e, float scale) override
    {
        pinchAcc += std::log2 (std::max (1e-3f, scale));
        if (std::abs (pinchAcc) >= 0.5f) { zoomAbout (pinchAcc > 0 ? 1 : -1, kHzAtX (juce::jlimit (plotX0(), plotX0() + plotWidth(), e.position.x))); pinchAcc = 0; }
    }

private:
    static constexpr int kGutterL = 46, kGutterR = 52;
    enum class Drag { None, Tune, Edge, Pan };
    radio::Radio& rx() const { return proc.radioRx(); }
    bool inPlotX (float x) const { return x >= plotX0() && x <= plotX0() + plotWidth(); }
    /** a passband edge under x (on the scale or the spectrum): 0 low, 1 high, -1 none */
    int edgeAt (float x) const
    {
        if (! (scaleR.toFloat().contains (hover) || specR.toFloat().contains (hover))) return -1;
        auto& r = rx(); const auto pb = r.getPassband(); const double f = r.getFrequency();
        const float xa = xAtKHz (f + pb.lo / 1000.0), xb = xAtKHz (f + pb.hi / 1000.0);
        return std::abs (x - xa) < 5 ? 0 : std::abs (x - xb) < 5 ? 1 : -1;
    }
    void updateCursor()
    {
        if (! inPlotX (hover.x)) { setMouseCursor (juce::MouseCursor::NormalCursor); return; }
        if (edgeAt (hover.x) >= 0) setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
        else if (scaleR.toFloat().contains (hover)) setMouseCursor (canZoomPan() ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);
        else if (wfR.toFloat().contains (hover) || specR.toFloat().contains (hover)) setMouseCursor (juce::MouseCursor::CrosshairCursor);
        else setMouseCursor (juce::MouseCursor::NormalCursor);
    }

    // ---- rows -> plane -> image
    void sync (const radio::Radio::WaterfallView& v)
    {
        auto& r = rx();
        const int W = std::max (1, (int) plotWidth()), H = std::max (1, wfR.getHeight());
        bool rebuild = false, remap = false;
        if (plane.w() != W || plane.h() != H) { plane.resize (W, H); img = juce::Image (juce::Image::RGB, W, H, true); rebuild = true; }
        if (r.waterfallEpoch() != epoch) { epoch = r.waterfallEpoch(); rebuild = true; }
        if (std::abs (v.startKHz - viewStart) > 1e-9 || std::abs (v.spanKHz - viewSpan) > 1e-9) { viewStart = v.startKHz; viewSpan = v.spanKHz; rebuild = true; }
        if (v.minDb != lutFloor || v.maxDb != lutCeil || stepDb != lutStep) { lutFloor = v.minDb; lutCeil = v.maxDb; lutStep = stepDb; wf::buildLut (lutFloor, lutCeil, lutStep, lut); remap = true; }
        const int64_t written = r.waterfallRowsWritten();
        // a new view (zoom, pan, size, source): the rows already received, again, at it (the old ones as coarse as they came)
        if (rebuild || written < lastRow) { plane.clear(); lastRow = std::max<int64_t> (0, written - H); remap = true; }
        radio::WaterfallRow row;
        for (int64_t i = std::max (lastRow, written - (int64_t) H); i < written; ++i)
        {
            if (! r.waterfallRow (i, row)) continue;
            const int ring = plane.push (row.bins.data(), radio::WaterfallRow::kBins, row.startKHz, row.spanKHz, viewStart, viewSpan, row.timeMs);
            if (! remap) drawRing (ring);
        }
        lastRow = written;
        if (remap) for (int k = 0; k < H; ++k) drawRing (k);
    }
    /** a ring row into the image: grey by the brightness map; no data as a sparse dot grid */
    void drawRing (int ring)
    {
        if (! img.isValid() || ring < 0 || ring >= img.getHeight()) return;
        juce::Image::BitmapData bd (img, 0, ring, img.getWidth(), 1, juce::Image::BitmapData::writeOnly);
        const uint8_t* src = plane.row (ring);
        uint8_t* p = bd.getLinePointer (0);
        const int stride = bd.pixelStride;
        for (int x = 0; x < img.getWidth(); ++x, p += stride)
        {
            const uint8_t b = src[x];
            const uint8_t c = b ? lut[b] : ((x & 3) == 0 && (ring & 3) == 0 ? (uint8_t) 70 : (uint8_t) 0);
            p[0] = p[1] = p[2] = c;
            if (stride == 4) p[3] = 255;
        }
    }

    // ---- the parts
    float specY (float db, const radio::Radio::WaterfallView& v) const
    {
        return (float) specR.getBottom() - 1 - (float) (specR.getHeight() - 2) * (float) juce::jlimit (0.0, 1.0, (double) (db - v.minDb) / std::max (1.0f, v.maxDb - v.minDb));
    }
    void drawSpectrum (juce::Graphics& g, const radio::Radio::WaterfallView& v)
    {
        // its dB axis: the legend's ticks, as faint dotted lines
        const float step = dbTickStep (v, (float) specR.getHeight());
        g.setFont (mono (8.5f));
        for (float d = std::ceil (v.minDb / step) * step; d <= v.maxDb + 1e-3f; d += step)
        {
            const float y = specY (d, v);
            for (float x = (float) specR.getX(); x < specR.getRight(); x += 4) { g.setColour (juce::Colours::white.withAlpha (0.12f)); g.fillRect (x, y, 1.0f, 1.0f); }
            g.setColour (C::muted); g.drawText (juce::String (juce::roundToInt (d)), juce::Rectangle<float> (2, y - 5, (float) kGutterL - 6, 10), juce::Justification::centredRight);
        }
        g.setColour (C::muted); g.drawText ("db", juce::Rectangle<float> (2, (float) specR.getY() - 12, (float) kGutterL - 6, 10), juce::Justification::centredRight);
        g.setColour (juce::Colours::white.withAlpha (0.14f)); g.drawRect (specR, 1);
        if (rx().waterfallRowsWritten() == 0) return;
        std::array<float, radio::WaterfallRow::kBins> avg {}, pk {}; double s0 = 0, sp = 0;
        rx().spectrum (avg.data(), pk.data(), s0, sp);
        if (sp <= 0) return;
        // per pixel the strongest bin under it (as the waterfall), gaps where the line has no data
        juce::Path pa, pp; bool on = false;
        const int W = (int) plotWidth(); const double bin = sp / radio::WaterfallRow::kBins;
        for (int x = 0; x < W; ++x)
        {
            const double f0 = wf::xToKHz (x, v.startKHz, v.spanKHz, W), f1 = wf::xToKHz (x + 1, v.startKHz, v.spanKHz, W);
            if (f1 <= s0 || f0 >= s0 + sp) { on = false; continue; }
            const int b0 = juce::jlimit (0, radio::WaterfallRow::kBins - 1, (int) std::floor ((f0 - s0) / bin)), b1 = juce::jlimit (b0, radio::WaterfallRow::kBins - 1, (int) std::ceil ((f1 - s0) / bin) - 1);
            float a = -300, q = -300; for (int b = b0; b <= b1; ++b) { a = std::max (a, avg[(size_t) b]); q = std::max (q, pk[(size_t) b]); }
            if (a <= -199) { on = false; continue; }
            const float px = plotX0() + x + 0.5f;
            if (! on) { pa.startNewSubPath (px, specY (a, v)); pp.startNewSubPath (px, specY (q, v)); on = true; }
            else { pa.lineTo (px, specY (a, v)); pp.lineTo (px, specY (q, v)); }
        }
        g.saveState(); g.reduceClipRegion (specR);
        { juce::Path d; const float da[] = { 1, 3 }; dashedStroke (juce::PathStrokeType (1), d, pp, da, 2); g.setColour (juce::Colours::white.withAlpha (0.4f)); g.fillPath (d); }
        g.setColour (juce::Colours::white.withAlpha (0.92f)); g.strokePath (pa, juce::PathStrokeType (1));
        g.restoreState();
    }
    float dbTickStep (const radio::Radio::WaterfallView& v, float heightPx) const
    {
        const float range = std::max (1.0f, v.maxDb - v.minDb);
        for (float s : { 5.0f, 10.0f, 20.0f, 30.0f, 50.0f }) if (s / range * heightPx >= 26) return s;
        return 100.0f;
    }
    void drawScale (juce::Graphics& g, const radio::Radio::WaterfallView& v)
    {
        const auto t = wf::freqTicks (v.startKHz, v.spanKHz, plotWidth(), 86);
        const float yb = (float) scaleR.getY() + 21;                       // the ticks hang from here; the passband lane is under them
        g.setColour (juce::Colours::white.withAlpha (0.35f)); g.fillRect ((float) scaleR.getX(), yb, (float) scaleR.getWidth(), 1.0f);
        for (double f : t.minor) { const float x = xAtKHz (f); g.setColour (juce::Colours::white.withAlpha (0.3f)); g.fillRect (x, yb - 3, 1.0f, 3.0f); }
        g.setFont (mono (9.5f));
        for (double f : t.major)
        {
            const float x = xAtKHz (f);
            g.setColour (juce::Colours::white.withAlpha (0.75f)); g.fillRect (x, yb - 7, 1.0f, 7.0f);
            const auto s = fixed (f, t.decimals); const float w = textWidth (mono (9.5f), s) + 4;
            if (x - w / 2 < scaleR.getX() - 2 || x + w / 2 > scaleR.getRight() + 2) continue;
            g.setColour (C::text2); g.drawText (s, juce::Rectangle<float> (x - w / 2, (float) scaleR.getY() + 1, w, 11), juce::Justification::centred);
        }
        g.setColour (C::muted); g.setFont (mono (8.5f));
        g.drawText ("khz", juce::Rectangle<float> ((float) scaleR.getRight() + 6, (float) scaleR.getY() + 1, (float) kGutterR - 8, 11), juce::Justification::centredLeft);
    }
    void drawTimeAxis (juce::Graphics& g)
    {
        const float x1 = (float) wfR.getX() - 1;
        g.setColour (juce::Colours::white.withAlpha (0.35f)); g.fillRect (x1, (float) wfR.getY(), 1.0f, (float) wfR.getHeight());
        g.setFont (mono (8.5f)); g.setColour (C::muted);
        g.drawText ("s ago", juce::Rectangle<float> (2, (float) scaleR.getY() + 12, (float) kGutterL - 6, 10), juce::Justification::centredRight);
        const double rps = plane.rowsPerSecond();
        if (rps <= 0) return;
        const double step = wf::timeStep (rps);
        for (int k = 0; ; ++k)
        {
            const int y = plane.yForAge ((int64_t) std::llround (k * step * 1000.0));
            if (y < 0) break;
            const float yy = (float) wfR.getY() + y;
            g.setColour (juce::Colours::white.withAlpha (0.6f)); g.fillRect (x1 - 5, yy, 5.0f, 1.0f);
            const auto s = step < 1 ? juce::String (k * step, 1) : step >= 60 && std::fmod (k * step, 60.0) == 0 ? juce::String ((int) (k * step / 60)) + " m" : juce::String ((int) (k * step));
            g.setColour (C::text2); g.drawText (s, juce::Rectangle<float> (2, yy - 5, x1 - 9, 10), juce::Justification::centredRight);
        }
    }
    void drawLegend (juce::Graphics& g, const radio::Radio::WaterfallView& v)
    {
        auto bar = juce::Rectangle<float> ((float) wfR.getRight() + 8, (float) wfR.getY(), 7, (float) wfR.getHeight());
        if (bar.getHeight() < 20) return;
        const int H = (int) bar.getHeight();
        // the ramp, drawn again only when the range, the steps or the height change
        if (legendImg.getHeight() != H || legendFloor != v.minDb || legendCeil != v.maxDb || legendStep != stepDb)
        {
            legendImg = juce::Image (juce::Image::RGB, 1, H, false, juce::SoftwareImageType());
            legendFloor = v.minDb; legendCeil = v.maxDb; legendStep = stepDb;
            for (int y = 0; y < H; ++y)
            {
                const float db = v.maxDb - (v.maxDb - v.minDb) * (y + 0.5f) / H;
                const auto c = (juce::uint8) std::lround (255.0 * wf::lstarToSrgb01 (100.0 * wf::levelOf (db, v.minDb, v.maxDb, stepDb)));
                legendImg.setPixelAt (0, y, juce::Colour (c, c, c));
            }
        }
        g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
        g.drawImage (legendImg, bar, juce::RectanglePlacement::stretchToFit);
        g.setColour (juce::Colours::white.withAlpha (0.35f)); g.drawRect (bar.expanded (1), 1.0f);
        const float step = stepDb > 0 ? stepDb * std::max (1.0f, std::ceil (dbTickStep (v, (float) H) / stepDb)) : dbTickStep (v, (float) H);
        g.setFont (mono (8.5f));
        for (float d = stepDb > 0 ? v.minDb : std::ceil (v.minDb / step) * step; d <= v.maxDb + 1e-3f; d += step)
        {
            const float y = bar.getBottom() - (d - v.minDb) / std::max (1.0f, v.maxDb - v.minDb) * bar.getHeight();
            g.setColour (juce::Colours::white.withAlpha (0.6f)); g.fillRect (bar.getRight() + 1, y, 4.0f, 1.0f);
            g.setColour (C::text2); g.drawText (juce::String (juce::roundToInt (d)), juce::Rectangle<float> (bar.getRight() + 6, y - 5, 34, 10), juce::Justification::centredLeft);
        }
        g.setColour (C::muted);
        g.drawText ("db", juce::Rectangle<float> (bar.getX() - 2, (float) scaleR.getY() + 12, (float) kGutterR, 10), juce::Justification::centredLeft, true);
        if (stepDb > 0) g.drawText (juce::String ((int) stepDb) + " db", juce::Rectangle<float> (bar.getX() - 2, (float) planR.getY() + 1, (float) kGutterR, 10), juce::Justification::centredLeft, true);
        // the level under the pointer, on the legend
        if (hoverDb > -250)
        {
            const float y = bar.getBottom() - juce::jlimit (0.0f, 1.0f, (hoverDb - v.minDb) / std::max (1.0f, v.maxDb - v.minDb)) * bar.getHeight();
            g.setColour (juce::Colours::white); g.fillRect (bar.getX() - 5, y - 1, bar.getWidth() + 5, 3.0f);
            g.setColour (juce::Colours::black); g.fillRect (bar.getX() - 5, y, bar.getWidth() + 5, 1.0f);
        }
    }
    void drawDx (juce::Graphics& g, const radio::Radio::WaterfallView& v)
    {
        const auto dx = rx().dxLabels(); g.setFont (mono (9)); float lastX[2] = { -1e9f, -1e9f };
        for (auto& d : dx)
        {
            const float x = xAtKHz (d.kHz); if (x < dxR.getX() || x > dxR.getRight()) continue;
            const juce::String t = juce::String::fromUTF8 (d.ident.c_str());
            const float w = textWidth (mono (9), t) + 6;
            const int lane = x > lastX[0] ? 0 : x > lastX[1] ? 1 : -1; if (lane < 0) continue;
            lastX[lane] = x + w;
            const float y = (float) dxR.getY() + 2 + lane * 13;
            g.setColour (juce::Colours::white.withAlpha (0.25f)); g.fillRect (x, y + 10, 1.0f, (float) dxR.getBottom() - y - 10);
            g.setColour (C::text2); g.drawText (t, juce::Rectangle<float> (x + 2, y, std::min (w, (float) dxR.getRight() - x - 2), 11), juce::Justification::centredLeft, true);
        }
        (void) v;
    }
    void drawPlan (juce::Graphics& g, const radio::Radio::WaterfallView& v)
    {
        for (int i : radio::Radio::bandPlanSegments (v.startKHz, v.startKHz + v.spanKHz))
        {
            const auto& b = radio::bandPlan()[(size_t) i];
            const float x0 = std::max ((float) planR.getX(), xAtKHz (b.loKHz)), x1 = std::min ((float) planR.getRight(), xAtKHz (b.hiKHz));
            g.setColour (juce::Colours::white.withAlpha (0.15f + 0.6f * allocationGrey (b.kind) * 0.6f)); g.fillRect (x0, (float) planR.getY() + 2, std::max (1.0f, x1 - x0), 3.0f);
            if (x1 - x0 > 40) { g.setColour (C::muted); g.setFont (mono (8.5f)); g.drawText (b.label, juce::Rectangle<float> (x0 + 2, (float) planR.getY() + 4, x1 - x0 - 4, 10), juce::Justification::centredLeft, true); }
        }
    }
    /** the dial, the passband, the other VFO and the voices: on the scale's lane and in the spectrum; in the waterfall
        only the passband's edges, as a sparse black-and-white ruler that stays put while the data scrolls past */
    void drawMarkers (juce::Graphics& g, const radio::Radio::WaterfallView& v)
    {
        auto& r = rx();
        const float lane = (float) scaleR.getY() + 23, laneH = 5;
        auto clampX = [&] (float x) { return juce::jlimit ((float) scaleR.getX(), (float) scaleR.getRight(), x); };
        auto band = [&] (double f, radio::Passband pb, bool filled, float alphaSpec, const juce::String& label)
        {
            const float xf = xAtKHz (f), xa = xAtKHz (f + pb.lo / 1000.0), xb = xAtKHz (f + pb.hi / 1000.0);
            const float a = clampX (std::min (xa, xb)), b = clampX (std::max (xa, xb));
            if (b - a >= 0.5f)
            {
                g.setColour (juce::Colours::white.withAlpha (alphaSpec)); g.fillRect (a, (float) specR.getY() + 1, std::max (1.0f, b - a), (float) specR.getHeight() - 2);
                g.setColour (juce::Colours::white);
                if (filled) g.fillRect (a, lane, std::max (1.0f, b - a), laneH); else g.drawRect (juce::Rectangle<float> (a, lane, std::max (1.0f, b - a), laneH), 1.0f);
            }
            if (xf >= scaleR.getX() && xf <= scaleR.getRight())
            {
                g.setColour (juce::Colours::white); g.fillRect (xf - 0.5f, (float) specR.getY() + 1, filled ? 1.5f : 1.0f, (float) specR.getHeight() - 2);
                g.fillRect (xf - 1.5f, lane - 3, 3.0f, laneH + 3);
                if (label.isNotEmpty()) { g.setFont (mono (9)); g.drawText (label, juce::Rectangle<float> (xf + 3, (float) specR.getY() + 2, 40, 10), juce::Justification::centredLeft); }
            }
        };
        // match mode: every voice (1 is the dial)
        if (r.isMatchMode())
        {
            const auto vt = r.voiceTunings();
            for (int k = 1; k < 4; ++k) if (vt[(size_t) k].active) band (vt[(size_t) k].kHz, vt[(size_t) k].pb, false, 0.06f, juce::String (k + 1));
        }
        const auto other = r.getVfo (1 - r.activeVfo());
        {
            const float xo = xAtKHz (other.kHz);
            if (xo >= specR.getX() && xo <= specR.getRight())
            {
                for (float y = (float) specR.getY() + 1; y < specR.getBottom(); y += 6) { g.setColour (juce::Colours::white.withAlpha (0.5f)); g.fillRect (xo, y, 1.0f, 3.0f); }
                g.setColour (juce::Colours::white.withAlpha (0.6f)); g.drawRect (juce::Rectangle<float> (xo - 1.5f, lane - 3, 3.0f, laneH + 3), 1.0f);
            }
        }
        const double f = r.getFrequency(); const auto pb = r.getPassband();
        band (f, pb, true, 0.11f, r.isMatchMode() ? juce::String ("1") : juce::String());
        // the passband's edges in the waterfall: a ruler (2 px white, 2 px black, every 8 px)
        for (double e : { f + pb.lo / 1000.0, f + pb.hi / 1000.0 })
        {
            const float x = xAtKHz (e); if (x < wfR.getX() || x >= wfR.getRight()) continue;
            for (int y = wfR.getY(); y < wfR.getBottom(); y += 8) { g.setColour (juce::Colours::white.withAlpha (0.7f)); g.fillRect (x, (float) y, 1.0f, 2.0f); g.setColour (juce::Colours::black); g.fillRect (x, (float) y + 2, 1.0f, 2.0f); }
        }
        // the dial out of view: where it is
        const float xf = xAtKHz (f);
        if (xf < scaleR.getX() || xf > scaleR.getRight())
        {
            const bool left = xf < scaleR.getX();
            const juce::String s = (left ? juce::String::fromUTF8 ("◂ ") : juce::String()) + khzText (f) + " khz" + (left ? juce::String() : juce::String::fromUTF8 (" ▸"));
            g.setFont (mono (9.5f)); const float w = textWidth (mono (9.5f), s) + 10;
            auto box = juce::Rectangle<float> (left ? (float) scaleR.getX() : (float) scaleR.getRight() - w, lane - 6, w, 12);
            g.setColour (juce::Colours::white); g.fillRect (box); g.setColour (juce::Colours::black); g.drawText (s, box, juce::Justification::centred);
        }
        (void) v;
    }
    void drawEmpty (juce::Graphics& g)
    {
        const auto t = emptyText();
        if (t.isEmpty()) return;
        auto& r = rx();
        juce::String sub;
        if (! r.isEnabled()) sub = "press listen, choose the radio as what the network hears, or put the shortwave engine on a layer";
        else if (plane.rows() == 0) sub = juce::String (r.waterfallStatus()).isNotEmpty() ? "the receiver: " + juce::String (r.waterfallStatus()) : r.linkReport().text;
        else sub = "the waterfall: " + juce::String (r.waterfallStatus()) + "   (the rows below are as they arrived)";
        const bool overData = plane.rows() > 0;
        auto box = overData ? wfR.toFloat().removeFromTop (40).reduced (8, 6) : wfR.toFloat().withSizeKeepingCentre (std::min ((float) wfR.getWidth() - 16, 560.0f), 46);
        g.setColour (juce::Colours::black.withAlpha (0.9f)); g.fillRect (box);
        g.setColour (juce::Colours::white.withAlpha (0.5f)); g.drawRect (box, 1.0f);
        g.setColour (juce::Colours::white); g.setFont (monoMed (12)); g.drawText (t, box.reduced (10, 4).removeFromTop (16), juce::Justification::centred, true);
        g.setColour (C::text2); g.setFont (mono (9.5f)); g.drawText (sub, box.reduced (10, 4).withTrimmedTop (18), juce::Justification::centred, true);
    }
    /** the level received under the pointer: the waterfall's pixel there, or the spectrum's average; -300 if none */
    float levelUnderPointer() const
    {
        if (hover.x < 0 || ! inPlotX (hover.x)) return -300;
        if (wfR.toFloat().contains (hover)) { const auto b = plane.at ((int) (hover.x - plotX0()), (int) (hover.y - wfR.getY())); return b ? (float) b - 255.0f : -300.0f; }
        if (specR.toFloat().contains (hover) && rx().waterfallRowsWritten() > 0)
        {
            std::array<float, radio::WaterfallRow::kBins> avg {}; double s0 = 0, sp = 0; rx().spectrum (avg.data(), nullptr, s0, sp);
            const int b = sp > 0 ? (int) std::floor ((kHzAtX (hover.x) - s0) / sp * radio::WaterfallRow::kBins) : -1;
            if (b >= 0 && b < radio::WaterfallRow::kBins && avg[(size_t) b] > -199) return avg[(size_t) b];
        }
        return -300;
    }
    void drawHover (juce::Graphics& g, const radio::Radio::WaterfallView& v)
    {
        if (hover.x < 0 || ! inPlotX (hover.x)) return;
        const bool inWf = wfR.toFloat().contains (hover), inSpec = specR.toFloat().contains (hover), inScale = scaleR.toFloat().contains (hover);
        if (! (inWf || inSpec || inScale)) return;
        auto& r = rx();
        const double f = kHzAtX (hover.x);
        // the crosshair: dashed, only while pointing
        for (float y = (float) specR.getY(); y < wfR.getBottom(); y += 5) { g.setColour (juce::Colours::white.withAlpha (0.55f)); g.fillRect (hover.x, y, 1.0f, 2.0f); }
        juce::StringArray lines;
        const double pxKHz = v.spanKHz / plotWidth();
        lines.add (juce::String (f, pxKHz < 0.01 ? 3 : 2) + " khz");
        if (inWf)
        {
            const int x = (int) (hover.x - plotX0()), y = (int) (hover.y - wfR.getY());
            const auto b = plane.at (x, y);
            const int64_t t = plane.timeAt (y);
            const juce::String ago = t > 0 ? juce::String ((double) (plane.newestTime() - t) / 1000.0, 1) + " s before the newest row" : juce::String();
            if (b) lines.add (juce::String (juce::roundToInt ((float) b - 255.0f)) + " db   " + ago);
            else lines.add (t > 0 ? "no data here (" + ago + ")" : juce::String ("no data here"));
            g.setColour (juce::Colours::white); g.fillRect ((float) wfR.getX() - 6, hover.y, 6.0f, 1.0f);
        }
        else if (inSpec && r.waterfallRowsWritten() > 0)
        {
            std::array<float, radio::WaterfallRow::kBins> avg {}, pk {}; double s0 = 0, sp = 0; r.spectrum (avg.data(), pk.data(), s0, sp);
            const int b = sp > 0 ? (int) std::floor ((f - s0) / sp * radio::WaterfallRow::kBins) : -1;
            if (b >= 0 && b < radio::WaterfallRow::kBins && avg[(size_t) b] > -199) { lines.add ("average " + juce::String (juce::roundToInt (avg[(size_t) b])) + " db   peak " + juce::String (juce::roundToInt (pk[(size_t) b])) + " db"); }
        }
        const int e = edgeAt (hover.x);
        const auto pb = r.getPassband();
        if (drag == Drag::Pan || (inScale && e < 0)) lines.add (canZoomPan() ? "drag: move the view   wheel: zoom" : "the view is match mode's search range");
        else if (e >= 0) lines.add ("drag: the passband's " + juce::String (e == 0 ? "low" : "high") + " edge (" + juce::String ((e == 0 ? pb.lo : pb.hi) / 1000.0f, 2) + " khz)");
        else
        {
            lines.add (juce::String (drag == Drag::Tune ? "tuned to " : "click: tune to ") + khzText (std::round (f * 100) / 100) + " khz " + radio::dsp::modeName (r.getMode()));
            // where the passband would be
            const float xa = xAtKHz (f + pb.lo / 1000.0), xb = xAtKHz (f + pb.hi / 1000.0);
            juce::Path p; p.addRectangle (std::min (xa, xb), (float) scaleR.getY() + 23, std::max (1.0f, std::abs (xb - xa)), 5.0f);
            juce::Path d; const float da[] = { 2, 2 }; dashedStroke (juce::PathStrokeType (1), d, p, da, 2); g.setColour (juce::Colours::white.withAlpha (0.8f)); g.fillPath (d);
        }
        g.setFont (mono (10));
        float w = 0; for (auto& s : lines) w = std::max (w, textWidth (mono (10), s));
        w += 16; const float h = 6.0f + 13.0f * lines.size();
        float bx = hover.x + 14, by = hover.y + 14;
        if (bx + w > getWidth() - 4) bx = hover.x - 14 - w;
        if (by + h > wfR.getBottom()) by = hover.y - 14 - h;
        auto box = juce::Rectangle<float> (bx, by, w, h);
        g.setColour (juce::Colours::black.withAlpha (0.88f)); g.fillRect (box);
        g.setColour (juce::Colours::white.withAlpha (0.45f)); g.drawRect (box, 1.0f);
        for (int i = 0; i < lines.size(); ++i) { g.setColour (i == 0 ? juce::Colours::white : C::text2); g.drawText (lines[i], juce::Rectangle<float> (bx + 8, by + 3 + 13.0f * i, w - 12, 13), juce::Justification::centredLeft); }
    }
    void drawStatus (juce::Graphics& g, const radio::Radio::WaterfallView& v)
    {
        auto& r = rx();
        g.setFont (mono (9)); g.setColour (C::muted);
        auto s = statusR.toFloat().reduced (4, 0);
        juce::String left;
        const double hzPx = v.spanKHz * 1000.0 / plotWidth();
        auto hz = [] (double x) { return x >= 1000 ? juce::String (x / 1000.0, 2) + " khz" : juce::String (juce::roundToInt (x)) + " hz"; };
        if (r.waterfallShowsMatch()) left = "match mode's search range " + khzText (v.startKHz) + " - " + khzText (v.startKHz + v.spanKHz) + " khz (zoom and pan come back when it stops)";
        else left = "zoom " + juce::String (v.zoom) + " of " + juce::String (v.zoomMax) + (v.zoom == 0 ? " (widest)" : v.zoom >= v.zoomMax ? " (finest)" : "") + "   "
                    + fixed (v.spanKHz, v.spanKHz < 10 ? 2 : v.spanKHz < 100 ? 1 : 0) + " khz across   " + hz (hzPx) + " a pixel, " + hz (v.spanKHz * 1000.0 / radio::WaterfallRow::kBins) + " a bin";
        g.drawText (left, s, juce::Justification::centredLeft, true);
        juce::String right;
        const double rps = plane.rowsPerSecond();
        if (! r.isEnabled()) right = "off";
        else if (plane.rows() == 0) right = juce::String (r.waterfallStatus());
        else right = (rps > 0 ? juce::String (rps, 1) + " rows a second (a row " + juce::String (juce::roundToInt (1000.0 / rps)) + " ms)   " : juce::String())
                     + "newest " + juce::String (stalledSeconds(), 1) + " s ago";
        g.drawText (right, s, juce::Justification::centredRight, true);
    }
    /** the link, over the waterfall, whenever it is not simply playing (connecting and for how long, no audio yet,
        moving on from a receiver that does not work and why, nothing left to try) */
    void drawLink (juce::Graphics& g)
    {
        auto& rx_ = rx();
        if (! rx_.isEnabled()) return;
        const auto lr = rx_.linkReport();
        if (lr.phase == radio::Radio::LinkReport::Playing && ! lr.problem && lr.moved.isEmpty()) return;
        juce::StringArray lines;
        if (lr.moved.isNotEmpty()) lines.add (lr.moved);
        lines.add (lr.text);
        const auto f = mono (11);
        float w = 0; for (auto& t : lines) w = std::max (w, textWidth (f, t));
        auto box = juce::Rectangle<float> ((float) wfR.getX() + 8, (float) wfR.getBottom() - 8 - (10.0f + 16.0f * lines.size() + 5.0f), std::min ((float) wfR.getWidth() - 16, w + 20), 10.0f + 16.0f * lines.size() + 5.0f);
        g.setColour (juce::Colours::black.withAlpha (0.88f)); g.fillRect (box);
        g.setColour (juce::Colours::white.withAlpha (lr.problem ? 0.9f : 0.4f)); g.drawRect (box, 1.0f);
        g.setFont (f);
        auto tr = box.reduced (10, 5);
        for (int i = 0; i < lines.size(); ++i) { g.setColour (i == lines.size() - 1 ? juce::Colours::white : C::text2); g.drawText (lines[i], tr.removeFromTop (16), juce::Justification::centredLeft, true); }
        if (lr.phase == radio::Radio::LinkReport::Connecting || lr.phase == radio::Radio::LinkReport::NoAudio)
        {
            const float t = juce::jlimit (0.0f, 1.0f, lr.seconds * 1000.0f / (float) radio::Radio::kGiveUpMs);
            g.setColour (juce::Colours::white); g.fillRect (box.getX(), box.getBottom() - 2, box.getWidth() * t, 2.0f);
        }
    }

    /** 30 a second: repaint when rows arrive (the scroll follows the data, not this timer), the view or the settings
        change, and at least 5 times a second (the dial, the link, "newest ... ago") */
    void timerCallback() override
    {
        if (! isShowing()) return;
        auto& r = rx();
        const auto v = r.getWaterfallView();
        const int64_t w = r.waterfallRowsWritten();
        const double now = juce::Time::getMillisecondCounterHiRes();
        if (w != seenRows || r.waterfallEpoch() != epoch || v.startKHz != viewStart || v.spanKHz != viewSpan || v.minDb != lutFloor || v.maxDb != lutCeil || stepDb != lutStep || now - lastRepaint > 200)
        { seenRows = w; lastRepaint = now; repaint(); }
    }

    Processor& proc;
    wf::Plane plane;
    juce::Image img, legendImg;
    float legendFloor = 0, legendCeil = 0, legendStep = -1;
    std::array<uint8_t, 256> lut {};
    float lutFloor = 1e9f, lutCeil = 1e9f, lutStep = -1, hoverDb = -300;
    double viewStart = -1, viewSpan = -1, panCentre = 0, lastRepaint = 0;
    int64_t lastRow = 0, seenRows = -1;
    uint32_t epoch = 0xffffffffu;
    juce::Point<float> hover { -1, -1 };
    float panX = 0, wheelAcc = 0, pinchAcc = 0;
    int edge = -1;
    Drag drag = Drag::None;
    juce::Rectangle<int> dxR, specR, scaleR, wfR, planR, statusR;
};

//==============================================================================
/** the S-meter (bar + S units) and its plot */
class SMeterView : public juce::Component
{
public:
    explicit SMeterView (Processor& p) : proc (p) {}
    void paint (juce::Graphics& g) override
    {
        auto& rx = proc.radioRx(); auto r = getLocalBounds().toFloat();
        const float dbm = rx.sMeterDbm(), pk = rx.sMeterPeakDbm();
        auto bar = r.removeFromTop (22);
        auto X = [&] (float d) { return bar.getX() + bar.getWidth() * juce::jlimit (0.0f, 1.0f, (d + 127) / 100); };   // S0 (-127) .. S9+40 (-33)
        for (int s = 0; s <= 9; ++s) { const float x = X (-127 + 6 * s); g.setColour (juce::Colours::white.withAlpha (0.4f)); g.fillRect (x, bar.getY(), 1.0f, 5.0f); g.setFont (mono (8.5f)); g.setColour (C::muted); g.drawText (juce::String (s), juce::Rectangle<float> (x - 6, bar.getY() + 4, 12, 9), juce::Justification::centred); }
        for (int p = 10; p <= 40; p += 10) { const float x = X (-73 + p); g.setColour (juce::Colours::white.withAlpha (0.4f)); g.fillRect (x, bar.getY(), 1.0f, 5.0f); g.setColour (C::muted); g.drawText ("+" + juce::String (p), juce::Rectangle<float> (x - 10, bar.getY() + 4, 20, 9), juce::Justification::centred); }
        g.setColour (juce::Colours::white); g.fillRect (bar.getX(), bar.getBottom() - 6, X (dbm) - bar.getX(), 5.0f);
        g.drawRect (juce::Rectangle<float> (X (pk) - 1, bar.getBottom() - 8, 2.0f, 8.0f));
        g.setFont (monoMed (12)); g.drawText (radio::Radio::sUnits (dbm), r.removeFromTop (16), juce::Justification::centredLeft);
        g.setFont (mono (9.5f)); g.setColour (C::text2);
        g.drawText (juce::String (dbm, 1) + " dbm   peak " + juce::String (pk, 1) + "   passband " + juce::String (rx.passbandDbm(), 1) + (rx.adcOverload() ? "   ADC OVERLOAD" : "")
                    + (rx.squelchOpen() ? "" : "   squelched"), r.removeFromTop (13), juce::Justification::centredLeft, true);
        r.removeFromTop (4);
        float hist[600]; rx.sMeterHistory (hist, 600);
        g.setColour (juce::Colours::white.withAlpha (0.1f)); g.drawRect (r, 1.0f);
        juce::Path p; for (int i = 0; i < 600; ++i) { const float x = r.getX() + r.getWidth() * i / 599.0f, y = r.getBottom() - r.getHeight() * juce::jlimit (0.0f, 1.0f, (hist[i] + 127) / 100); if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y); }
        g.setColour (juce::Colours::white.withAlpha (0.85f)); g.strokePath (p, juce::PathStrokeType (1));
        g.setColour (C::muted); g.drawText ("s-meter, last 60 s", r.reduced (4, 2), juce::Justification::topLeft);
    }
private:
    Processor& proc;
};

//==============================================================================
inline juce::String sideText (radio::match::Side s) { return juce::String (radio::match::sideName (s)).toLowerCase(); }
/** the match view's words for a voice's state: why it is where it is, with the numbers the rule used */
inline juce::String whyLine (const radio::match::TunerView& v, const radio::match::VoiceView& vc)
{
    using radio::match::Why;
    const auto sc = [] (float s) { return juce::String (s, 2); };
    switch (vc.why)
    {
        case Why::Here: return "on the best place";
        case Why::Jumped: return "retuned just now: " + sc (vc.best.score) + " beat staying by more than " + sc (v.jumpGain);
        case Why::NotClearlyBetter:
        {
            const double dHz = (vc.best.dialKHz - vc.chosen.dialKHz) * 1000.0;
            const juce::String where = std::abs (dHz) < 1000 && vc.best.side == vc.chosen.side ? (dHz > 0 ? "+" : "") + juce::String (juce::roundToInt (dHz)) + " hz away"
                                                                                                : "at " + khzText (vc.best.dialKHz) + " " + sideText (vc.best.side);
            return "holds: " + sc (vc.best.score) + " " + where + " does not beat staying (" + sc (vc.stay) + ") by " + sc (v.jumpGain);
        }
        case Why::BelowMin: return "holds: the best place scores " + sc (vc.best.score) + ", under the lowest score to move (" + sc (v.minScore) + ")";
        case Why::Dwell: return "holds: it moved " + juce::String ((int) (v.nowMs - vc.sinceMs)) + " ms ago and waits " + juce::String ((int) v.dwellMs) + " ms";
        default: return radio::match::whyText (vc.why);
    }
}

/** match mode, made legible. Top: its state in a word, what it is doing, what it matches (width, sidebands / AM, the
    target). Left: the two spectrograms the request asked for (what it searches for | what the radios make). Right: each
    voice (where, for how long, the score of staying and of the best place, and why it holds or moves). Then the target
    against the stretch voice 1 plays, as the shapes the score compares, over the width matched; voice 1's best places
    now; and the score over the whole search range, per sideband, with the minimum, the candidates, the voices and the
    parts not seen yet. Everything is the tuner's own state (SpectralTuner::view). */
class MatchView : public juce::Component
{
public:
    explicit MatchView (Processor& p) : proc (p) {}
    const radio::match::TunerView& lastView() const { return v; }
    juce::String stateWord() const { return state; }
    void paint (juce::Graphics& g) override
    {
        proc.radioRx().getMatchView (v);
        auto r = getLocalBounds();
        header (g, r.removeFromTop (36));
        r.removeFromTop (6);
        const int half = (r.getWidth() - 10) / 2;
        auto rowB = r.removeFromTop (juce::jlimit (180, 300, (int) (r.getHeight() * 0.40f))); r.removeFromTop (8);
        auto rowC = r.removeFromTop (juce::jlimit (110, 190, (int) (r.getHeight() * 0.45f))); r.removeFromTop (8);
        {
            auto a = rowB.removeFromLeft (half); rowB.removeFromLeft (10);
            const int w2 = (a.getWidth() - 8) / 2;
            spectrogram (g, a.removeFromLeft (w2), v.inputHistory, v.target, "what it searches for: " + juce::String (juce::roundToInt (proc.apvts.getRawParameterValue ("swtarget")->load() * 100)) + " % the network", imgA);
            a.removeFromLeft (8);
            spectrogram (g, a, v.radioHistory, v.radio, "what the radios make", imgB);
            voices (g, rowB);
        }
        { auto a = rowC.removeFromLeft (half); rowC.removeFromLeft (10); compare (g, a); candidates (g, rowC); }
        curveR = r;
        curve (g, r);
    }
    void mouseMove (const juce::MouseEvent& e) override { hover = e.position; repaint(); }
    void mouseExit (const juce::MouseEvent&) override { hover = { -1, -1 }; repaint(); }

private:
    static juce::Rectangle<float> box (juce::Graphics& g, juce::Rectangle<int> r, const juce::String& title, const juce::String& right = {})
    {
        g.setColour (juce::Colours::white.withAlpha (0.12f)); g.drawRect (r, 1);
        g.setFont (mono (9.5f)); g.setColour (C::text2); g.drawText (title, r.reduced (6, 0).removeFromTop (15), juce::Justification::centredLeft, true);
        if (right.isNotEmpty() && textWidth (mono (9.5f), title) + textWidth (mono (9.5f), right) + 24 < r.getWidth())    // (only where both fit)
        { g.setColour (C::muted); g.drawText (right, r.reduced (6, 0).removeFromTop (15), juce::Justification::centredRight, true); }
        return r.toFloat().reduced (6, 0).withTrimmedTop (16).withTrimmedBottom (4);
    }
    void header (juce::Graphics& g, juce::Rectangle<int> r)
    {
        auto& rx = proc.radioRx();
        const bool wanted = proc.matchWanted();
        juce::String line1;
        if (! wanted) { state = "off"; line1 = "put the shortwave engine on a layer (synthesis page) to start match mode"; }
        else if (! rx.isEnabled() || rx.linkState() != radio::LinkState::Connected) { state = "no receiver"; line1 = rx.linkReport().text; }
        else if (! v.targetActive)
        {
            state = "holding";
            float mx = -300; for (int k = 0; k < v.modeCells && k < (int) v.target.size(); ++k) mx = std::max (mx, v.target[(size_t) k]);
            line1 = mx <= -90.0f ? "the target is silent (its loudest part " + juce::String (juce::roundToInt (mx)) + " db, matching starts at -90 db): the voices stay where they are"
                                 : "the target is flat (its contrast " + juce::String (v.contrastDb, 1) + " db, matching needs " + juce::String (v.minContrastDb, 1) + " db): the voices stay where they are";
        }
        else if (v.candidates.empty()) { state = "scanning"; line1 = juce::String (juce::roundToInt (v.atlasCoverage * 100)) + " % of the search range seen: nothing to compare yet"; }
        else
        {
            state = "matching";
            const auto& v1 = v.voices[0];
            line1 = "voice 1 on " + khzText (v1.chosen.dialKHz) + " khz " + sideText (v1.chosen.side) + ", scoring " + (v1.stay > -1 ? juce::String (v1.stay, 2) : juce::String ("-")) + " now   ·   "
                    + juce::String (v.voiceCount) + (v.voiceCount == 1 ? " voice" : " voices") + "   ·   fit error " + juce::String (juce::roundToInt (v.fitError * 100)) + " % (what the voices together miss of the target)";
        }
        const double cell = radio::match::kCellHz / 1000.0;
        juce::String sides = v.am && (v.usb || v.lsb) ? "usb, lsb and am on carriers, each voice whichever scores best" : v.am ? "am on carriers (5 / 9 / 10 khz raster)" : "sidebands (usb, lsb)";
        juce::String width = "matched over 0 - " + juce::String (v.matchCells * cell, 2) + " khz";
        if (v.modeCells > 120 && v.targetActive) width << " of " << juce::String (v.modeCells * cell, 2) << ": the target reaches " << juce::String (v.contentCells * cell, 2) << " khz now (the width follows it, at least 3 khz)";
        const auto line2 = width + "   ·   " + sides + "   ·   atlas " + juce::String (juce::roundToInt (v.atlasCoverage * 100)) + " % of " + khzText (v.curveLoKHz) + " - " + khzText (v.curveHiKHz) + " khz seen in the last 30 s";
        // the state word, inverted, then the two lines
        g.setFont (monoMed (12)); const float ww = textWidth (monoMed (12), state) + 18;
        auto wr = r.removeFromLeft ((int) ww).toFloat().reduced (0, 4);
        if (state == "matching") { g.setColour (juce::Colours::white); g.fillRect (wr); g.setColour (juce::Colours::black); }
        else { g.setColour (juce::Colours::white.withAlpha (0.7f)); g.drawRect (wr, 1.0f); g.setColour (juce::Colours::white); }
        g.drawText (state, wr, juce::Justification::centred);
        r.removeFromLeft (10);
        g.setFont (mono (10)); g.setColour (C::text); g.drawText (line1, r.removeFromTop (r.getHeight() / 2), juce::Justification::centredLeft, true);
        g.setFont (mono (9.5f)); g.setColour (C::text2); g.drawText (line2, r, juce::Justification::centredLeft, true);
    }
    void spectrogram (juce::Graphics& g, juce::Rectangle<int> r, const std::vector<float>& hist, const std::vector<float>& now, const juce::String& title, juce::Image& img)
    {
        auto in = box (g, r, title, juce::String (radio::match::kHistory * 512 / 48000.0, 1) + " s, newest on top");
        constexpr float lo = -110, hi = -20;
        const int cells = radio::match::kAudioCells, rows = radio::match::kHistory;
        auto axis = in.removeFromBottom (11);
        auto line = in.removeFromTop (juce::jlimit (36.0f, 70.0f, in.getHeight() * 0.3f));
        in.removeFromTop (2);
        auto xOf = [&] (const juce::Rectangle<float>& a, double hz) { return a.getX() + a.getWidth() * (float) (hz / (cells * radio::match::kCellHz)); };
        if ((int) hist.size() >= cells * rows)
        {
            if (! img.isValid()) img = juce::Image (juce::Image::RGB, cells, rows, true, juce::SoftwareImageType());
            std::array<uint8_t, 256> lut {}; wf::buildLut (lo, hi, 0, lut);
            juce::Image::BitmapData bd (img, juce::Image::BitmapData::writeOnly);
            for (int y = 0; y < rows; ++y)
            {
                uint8_t* p = bd.getLinePointer (y);
                for (int x = 0; x < cells; ++x, p += bd.pixelStride)
                {
                    const float db = hist[(size_t) ((rows - 1 - y) * cells + x)];
                    const uint8_t c = lut[(size_t) juce::jlimit (1, 255, (int) std::lround (db + 255.0f))];
                    p[0] = p[1] = p[2] = c; if (bd.pixelStride == 4) p[3] = 255;
                }
            }
            g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
            g.drawImage (img, in, juce::RectanglePlacement::stretchToFit);
        }
        if ((int) now.size() >= cells)
        {
            juce::Path p;
            for (int i = 0; i < cells; ++i)
            {
                const float x = line.getX() + line.getWidth() * (i + 0.5f) / cells, y = line.getBottom() - line.getHeight() * juce::jlimit (0.0f, 1.0f, (now[(size_t) i] - lo) / (hi - lo));
                if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
            }
            g.setColour (juce::Colours::white); g.strokePath (p, juce::PathStrokeType (1));
        }
        // the width matched, on both
        if (v.matchCells > 0)
        {
            const float xm = xOf (line, v.matchCells * radio::match::kCellHz);
            for (float y = line.getY(); y < in.getBottom(); y += 4) { g.setColour (juce::Colours::white.withAlpha (0.6f)); g.fillRect (xm, y, 1.0f, 2.0f); }
        }
        g.setFont (mono (8.5f)); g.setColour (C::muted);
        for (int k = 0; k <= 6; ++k) { const float x = xOf (axis, k * 1000.0); g.fillRect (x, axis.getY(), 1.0f, 3.0f); g.drawText (juce::String (k) + (k == 6 ? " khz" : ""), juce::Rectangle<float> (x - (k == 6 ? 30 : 8), axis.getY() + 1, k == 6 ? 32.0f : 16.0f, 10), k == 6 ? juce::Justification::centredRight : juce::Justification::centred); }
    }
    void voices (juce::Graphics& g, juce::Rectangle<int> r)
    {
        for (int k = 0; k < 4; ++k)
        {
            auto row = r.removeFromTop (r.getHeight() / (4 - k)).withTrimmedBottom (k < 3 ? 4 : 0);
            const auto& vc = v.voices[(size_t) k];
            g.setColour (juce::Colours::white.withAlpha (0.12f)); g.drawRect (row, 1);
            auto t = row.reduced (7, 3).toFloat();
            const bool on = k < v.voiceCount && vc.active;
            g.setFont (monoMed (10.5f)); g.setColour (on ? C::text : C::muted);
            if (! on) { g.drawText ("voice " + juce::String (k + 1) + "   off (voices: " + juce::String (v.voiceCount) + ")", t.removeFromTop (14), juce::Justification::centredLeft); continue; }
            auto spec = t.removeFromRight (juce::jlimit (60.0f, 130.0f, t.getWidth() * 0.28f)); t.removeFromRight (6);
            const double here = (double) (v.nowMs - vc.sinceMs) / 1000.0;
            g.drawText ("voice " + juce::String (k + 1) + "   " + khzText (vc.chosen.dialKHz) + " khz " + sideText (vc.chosen.side), t.removeFromTop (14), juce::Justification::centredLeft, true);
            g.setFont (mono (9.5f)); g.setColour (C::text2);
            juce::String l2 = "staying " + (vc.stay > -1 ? juce::String (vc.stay, 2) + (vc.stayRemembered ? " (as last judged: no data there now)" : "") : juce::String ("not judged (no data there)"));
            const bool bestHere = std::abs (vc.best.dialKHz - vc.chosen.dialKHz) * 1000.0 < 1.5 * radio::match::kCellHz && vc.best.side == vc.chosen.side;
            if (vc.best.score > -1) l2 << "   best " << (bestHere ? juce::String ("here") : juce::String (vc.best.score, 2) + " at " + khzText (vc.best.dialKHz) + " " + sideText (vc.best.side));
            l2 << "   here " << (vc.jumps > 0 ? juce::String (here, 1) + " s" : juce::String ("since the start")) << ", moved " << vc.jumps << (vc.jumps == 1 ? " time" : " times");
            g.drawText (l2, t.removeFromTop (13), juce::Justification::centredLeft, true);
            g.setColour (vc.why == radio::match::Why::Here ? C::text2 : C::text);
            g.drawText (whyLine (v, vc), t.removeFromTop (13), juce::Justification::centredLeft, true);
            g.setColour (C::muted);
            g.drawText ("gain " + juce::String (10 * std::log10 (vc.gain + 1e-9f), 1) + " db   " + juce::String::fromUTF8 (vc.status.c_str()), t.removeFromTop (13), juce::Justification::centredLeft, true);
            // what it plays: the RF stretch (dashed) and after its shaping (solid), 0 .. the mode's width
            if (! vc.shaped.empty() && spec.getHeight() > 12)
            {
                g.setColour (juce::Colours::white.withAlpha (0.1f)); g.drawRect (spec, 1.0f);
                const int n = std::max (1, v.modeCells);
                auto Y = [&] (float db) { return spec.getBottom() - 1 - (spec.getHeight() - 2) * juce::jlimit (0.0f, 1.0f, (db + 120) / 100); };
                juce::Path a, b;
                for (int i = 0; i < n && i < (int) vc.shaped.size(); ++i) { const float x = spec.getX() + spec.getWidth() * (i + 0.5f) / n; if (i == 0) a.startNewSubPath (x, Y (vc.shaped[(size_t) i])); else a.lineTo (x, Y (vc.shaped[(size_t) i])); }
                for (int i = 0; i < n && i < (int) vc.segment.size(); ++i) { const float x = spec.getX() + spec.getWidth() * (i + 0.5f) / n; if (i == 0) b.startNewSubPath (x, Y (vc.segment[(size_t) i])); else b.lineTo (x, Y (vc.segment[(size_t) i])); }
                g.setColour (juce::Colours::white.withAlpha (0.8f)); g.strokePath (a, juce::PathStrokeType (1));
                juce::Path d; const float da[] = { 2, 2 }; dashedStroke (juce::PathStrokeType (1), d, b, da, 2); g.setColour (juce::Colours::white.withAlpha (0.45f)); g.fillPath (d);
            }
        }
    }
    /** the shapes the score compares: the target's (solid) and voice 1's stretch's (dashed), each less its weighted mean,
        over the width matched; the weights as bars under them; beyond the width, not matched */
    void compare (juce::Graphics& g, juce::Rectangle<int> r)
    {
        const auto& v1 = v.voices[0];
        auto in = box (g, r, "the target (solid) against voice 1's stretch (dashed)", v1.stay > -1 ? "score " + juce::String (v1.stay, 2) : juce::String());
        auto axis = in.removeFromBottom (11);
        auto wbar = in.removeFromBottom (8); in.removeFromBottom (3);
        const int K = (int) v.matchShape.size(), M = std::max (K, v.modeCells);
        if (K < 8 || (int) v.chosenSegment.size() < K || ! v.targetActive)
        {
            g.setFont (mono (9.5f)); g.setColour (C::muted);
            g.drawText (v.targetActive ? "nothing matched yet" : "nothing to compare: the target is silent or flat", in, juce::Justification::centred, true);
            return;
        }
        double sw = 0, sa = 0, sr = 0;
        for (int k = 0; k < K; ++k) { sw += v.matchWeights[(size_t) k]; sa += v.matchWeights[(size_t) k] * v.matchShape[(size_t) k]; sr += v.matchWeights[(size_t) k] * v.chosenSegment[(size_t) k]; }
        const float ma = (float) (sa / std::max (1e-9, sw)), mr = (float) (sr / std::max (1e-9, sw));
        float span = 10; for (int k = 0; k < K; ++k) span = std::max ({ span, std::abs (v.matchShape[(size_t) k] - ma), std::abs (v.chosenSegment[(size_t) k] - mr) });
        span = std::min (span, 60.0f);
        auto X = [&] (int k) { return in.getX() + in.getWidth() * (k + 0.5f) / M; };
        auto Y = [&] (float d) { return in.getCentreY() - in.getHeight() * 0.48f * juce::jlimit (-1.0f, 1.0f, d / span); };
        g.setColour (juce::Colours::white.withAlpha (0.15f)); g.fillRect (in.getX(), in.getCentreY(), in.getWidth(), 1.0f);
        juce::Path a, b;
        for (int k = 0; k < K; ++k) { if (k == 0) { a.startNewSubPath (X (k), Y (v.matchShape[0] - ma)); b.startNewSubPath (X (k), Y (v.chosenSegment[0] - mr)); } else { a.lineTo (X (k), Y (v.matchShape[(size_t) k] - ma)); b.lineTo (X (k), Y (v.chosenSegment[(size_t) k] - mr)); } }
        g.setColour (juce::Colours::white); g.strokePath (a, juce::PathStrokeType (1.2f));
        { juce::Path d; const float da[] = { 3, 2 }; dashedStroke (juce::PathStrokeType (1), d, b, da, 2); g.setColour (juce::Colours::white.withAlpha (0.7f)); g.fillPath (d); }
        for (int k = 0; k < K; ++k) { const float h = wbar.getHeight() * v.matchWeights[(size_t) k]; g.setColour (juce::Colours::white.withAlpha (0.55f)); g.fillRect (X (k) - in.getWidth() / M * 0.5f, wbar.getBottom() - h, std::max (1.0f, in.getWidth() / M), h); }
        // beyond the width matched: the dot grid (not part of the score)
        if (M > K)
        {
            const float x0 = in.getX() + in.getWidth() * (float) K / M;
            for (float y = in.getY(); y < wbar.getBottom(); y += 4) for (float x = x0 + 2; x < in.getRight(); x += 4) { g.setColour (juce::Colours::white.withAlpha (0.2f)); g.fillRect (x, y, 1.0f, 1.0f); }
            g.setFont (mono (8.5f)); g.setColour (C::muted); g.drawText ("not matched", juce::Rectangle<float> (x0 + 4, in.getY(), in.getRight() - x0 - 4, 10), juce::Justification::centredLeft, true);
        }
        g.setFont (mono (8.5f)); g.setColour (C::muted);
        g.drawText ("+-" + juce::String (juce::roundToInt (span)) + " db", in.reduced (2), juce::Justification::topLeft);
        g.drawText ("weight", juce::Rectangle<float> (in.getX(), wbar.getY() - 1, 40, 9), juce::Justification::centredLeft);
        const double khz = M * radio::match::kCellHz / 1000.0;
        for (double f = 0; f <= khz + 1e-6; f += khz > 3.5 ? 1.0 : 0.5)
        {
            const float x = in.getX() + in.getWidth() * (float) (f / khz);
            g.fillRect (x, axis.getY(), 1.0f, 3.0f);
            g.drawText (fixed (f, f == std::floor (f) ? 0 : 1) + (f + (khz > 3.5 ? 1.0 : 0.5) > khz + 1e-6 ? " khz" : ""), juce::Rectangle<float> (x - 22, axis.getY() + 1, 44, 10), juce::Justification::centred);
        }
    }
    void candidates (juce::Graphics& g, juce::Rectangle<int> r)
    {
        auto in = box (g, r, "voice 1's best places now", "lowest score to move " + juce::String (v.minScore, 2));
        g.setFont (mono (9.5f));
        const float rh = 13;
        auto col = [&] (juce::Rectangle<float> row, const std::array<juce::String, 5>& c, juce::Colour colour)
        {
            const float w[5] = { 18, 92, 34, 44, 0 };
            g.setColour (colour);
            for (int i = 0; i < 5; ++i) { auto cell = i < 4 ? row.removeFromLeft (w[i]) : row; g.drawText (c[(size_t) i], cell, i == 1 || i == 3 ? juce::Justification::centredRight : juce::Justification::centredLeft, true); if (i < 4) row.removeFromLeft (8); }
        };
        col (in.removeFromTop (rh), { "#", "khz", "side", "score", "seen in" }, C::muted);
        if (v.candidates.empty()) { g.setColour (C::muted); g.drawText (v.targetActive ? "none yet (the search range not seen)" : "none: nothing to match", in.removeFromTop (rh), juce::Justification::centredLeft); return; }
        for (size_t i = 0; i < v.candidates.size() && in.getHeight() >= rh; ++i)
        {
            const auto& c = v.candidates[i];
            juce::String who;
            for (int k = 0; k < v.voiceCount; ++k)
                if (std::abs (v.voices[(size_t) k].chosen.dialKHz - c.dialKHz) * 1000.0 < 1.5 * radio::match::kCellHz && v.voices[(size_t) k].chosen.side == c.side) who = "   voice " + juce::String (k + 1) + " is here";
            const juce::String src = c.live ? "its live slice (no server)" : "the atlas, " + juce::String (c.ageMs / 1000.0, 1) + " s old";
            col (in.removeFromTop (rh), { juce::String ((int) i + 1), khzText (c.dialKHz), sideText (c.side), juce::String (c.score, 2), src + who }, i == 0 ? C::text : C::text2);
        }
    }
    /** the score over the search range, mirrored: usb above the centre line, lsb below it, am (both sidebands) as bars
        across it on the carriers; the lowest score to move as dashed lines either side; not seen yet as a dot grid */
    void curve (juce::Graphics& g, juce::Rectangle<int> r)
    {
        auto in = box (g, r, juce::String ("the score over the search range: usb above the line, lsb below it, am on carriers across it") + (v.targetActive ? "" : "   (as last matched)"),
                       khzText (v.curveLoKHz) + " - " + khzText (v.curveHiKHz) + " khz");
        auto axis = in.removeFromBottom (12);
        in.removeFromLeft (34);
        const double lo = v.curveLoKHz, hi = std::max (lo + 1e-6, v.curveHiKHz);
        const float y0 = in.getCentreY(), hh = in.getHeight() * 0.5f - 6;
        auto X = [&] (double kHz) { return in.getX() + in.getWidth() * (float) ((kHz - lo) / (hi - lo)); };
        auto Yu = [&] (float s) { return y0 - hh * juce::jlimit (0.0f, 1.0f, s); };
        auto Yl = [&] (float s) { return y0 + hh * juce::jlimit (0.0f, 1.0f, s); };
        g.setFont (mono (8.5f));
        for (float s : { 0.5f, 1.0f })
            for (int side = 0; side < 2; ++side)
            {
                const float y = side == 0 ? Yu (s) : Yl (s);
                for (float x = in.getX(); x < in.getRight(); x += 4) { g.setColour (juce::Colours::white.withAlpha (0.1f)); g.fillRect (x, y, 1.0f, 1.0f); }
                g.setColour (C::muted); g.drawText (juce::String (s, 1), juce::Rectangle<float> (in.getX() - 34, y - 5, 30, 10), juce::Justification::centredRight);
            }
        g.setColour (C::text2);
        g.drawText ("usb", juce::Rectangle<float> (in.getX() - 34, in.getY() - 1, 30, 10), juce::Justification::centredRight);
        g.drawText ("lsb", juce::Rectangle<float> (in.getX() - 34, in.getBottom() - 9, 30, 10), juce::Justification::centredRight);
        g.setColour (juce::Colours::white.withAlpha (0.4f)); g.fillRect (in.getX(), y0, in.getWidth(), 1.0f);
        const auto t = wf::freqTicks (lo, hi - lo, in.getWidth(), 80);
        for (double f : t.major) { const float x = X (f); g.setColour (juce::Colours::white.withAlpha (0.5f)); g.fillRect (x, axis.getY(), 1.0f, 3.0f); g.setColour (C::muted); g.drawText (fixed (f, t.decimals), juce::Rectangle<float> (x - 30, axis.getY() + 2, 60, 10), juce::Justification::centred); }
        // not seen (no score at all there): the dot grid about the centre line
        const auto& all = v.curve;
        const int n = (int) all.size();
        for (int i = 0; i < n; ++i)
            if (all[(size_t) i] <= -1)
            {
                const float x0 = in.getX() + in.getWidth() * i / n, x1 = in.getX() + in.getWidth() * (i + 1) / n;
                for (float x = std::ceil (x0 / 4) * 4; x < x1; x += 4) for (float y = y0 - 8; y <= y0 + 8; y += 4) { g.setColour (juce::Colours::white.withAlpha (0.35f)); g.fillRect (x, y, 1.0f, 1.0f); }
            }
        auto side = [&] (const std::vector<float>& c, bool upper)
        {
            juce::Path line, fill; bool on = false; const int m = (int) c.size(); float lastX = 0;
            for (int i = 0; i < m; ++i)
            {
                const float x = in.getX() + in.getWidth() * (i + 0.5f) / m;
                if (c[(size_t) i] <= -1) { if (on) { fill.lineTo (lastX, y0); fill.closeSubPath(); } on = false; continue; }
                const float y = upper ? Yu (c[(size_t) i]) : Yl (c[(size_t) i]);
                if (! on) { line.startNewSubPath (x, y); fill.startNewSubPath (x, y0); fill.lineTo (x, y); on = true; } else { line.lineTo (x, y); fill.lineTo (x, y); }
                lastX = x;
            }
            if (on) { fill.lineTo (lastX, y0); fill.closeSubPath(); }
            g.setColour (juce::Colours::white.withAlpha (0.14f)); g.fillPath (fill);
            g.setColour (juce::Colours::white.withAlpha (0.85f)); g.strokePath (line, juce::PathStrokeType (1));
        };
        g.saveState(); g.reduceClipRegion (in.toNearestInt().expanded (1, 0));
        if (v.usb) side (v.curveUsb, true);
        if (v.lsb) side (v.curveLsb, false);
        for (auto& [k, s] : v.amPoints)
        {
            const float x = X (k);
            g.setColour (juce::Colours::white); g.fillRect (x - 0.5f, Yu (s), 1.0f, Yl (s) - Yu (s));
            g.drawRect (juce::Rectangle<float> (x - 2.5f, Yu (s) - 2.5f, 5, 5), 1.0f); g.drawRect (juce::Rectangle<float> (x - 2.5f, Yl (s) - 2.5f, 5, 5), 1.0f);
        }
        // the lowest score to move, either side
        for (float y : { Yu (v.minScore), Yl (v.minScore) })
        { juce::Path p; p.startNewSubPath (in.getX(), y); p.lineTo (in.getRight(), y); juce::Path d; const float da[] = { 6, 4 }; dashedStroke (juce::PathStrokeType (1), d, p, da, 2); g.setColour (juce::Colours::white.withAlpha (0.55f)); g.fillPath (d); }
        g.setColour (C::text2); g.drawText ("lowest score to move " + juce::String (v.minScore, 2), juce::Rectangle<float> (in.getRight() - 170, Yu (v.minScore) - 11, 168, 10), juce::Justification::centredRight);
        // voice 1's live slice: on the centre line
        if (v.liveCentreKHz > 0)
        {
            const double h = radio::match::IqSpectrum::kHalf * radio::match::kCellHz / 1000.0;
            const float a = juce::jmax (in.getX(), X (v.liveCentreKHz - h)), b = juce::jmin (in.getRight(), X (v.liveCentreKHz + h));
            if (b > a) { g.setColour (juce::Colours::white); g.fillRect (a, y0 - 1, b - a, 3.0f); }
        }
        // the voices: a line over their side (both for am), labelled; the candidates numbered as in the table
        for (int k = 0; k < v.voiceCount; ++k)
        {
            const auto& vc = v.voices[(size_t) k]; if (! vc.active) continue;
            const float x = X (vc.chosen.dialKHz);
            const bool up = vc.chosen.side != radio::match::Side::LSB, down = vc.chosen.side != radio::match::Side::USB;
            g.setColour (juce::Colours::white);
            g.fillRect (x - 0.5f, up ? in.getY() : y0, k == 0 ? 1.5f : 1.0f, (up ? y0 - in.getY() : 0.0f) + (down ? in.getBottom() - y0 : 0.0f));
            g.setFont (monoMed (9.5f));
            g.drawText (juce::String (k + 1) + " " + sideText (vc.chosen.side), juce::Rectangle<float> (x + 3, up ? in.getY() : in.getBottom() - 11, 52, 11), juce::Justification::centredLeft);
        }
        g.setFont (mono (8.5f));
        for (size_t i = 0; i < v.candidates.size(); ++i)
        {
            const auto& c = v.candidates[i]; const float x = X (c.dialKHz);
            const bool lower = c.side == radio::match::Side::LSB;
            const float y = lower ? Yl (c.score) : Yu (c.score);
            g.setColour (juce::Colours::white); g.fillRect (x - 2, y - 2, 4.0f, 4.0f);
            g.drawText (juce::String ((int) i + 1), juce::Rectangle<float> (x - 6, lower ? y + 3 : y - 13, 12, 10), juce::Justification::centred);
        }
        g.restoreState();
        // the pointer: the frequency and both sidebands' scores there
        if (in.contains (hover) && n > 0)
        {
            const int i = juce::jlimit (0, n - 1, (int) ((hover.x - in.getX()) / in.getWidth() * n));
            const double f = lo + (hi - lo) * (hover.x - in.getX()) / in.getWidth();
            auto s = [&] (const std::vector<float>& c) { return i < (int) c.size() && c[(size_t) i] > -1 ? juce::String (c[(size_t) i], 2) : juce::String ("-"); };
            const juce::String t2 = khzText (f) + " khz   usb " + s (v.curveUsb) + "   lsb " + s (v.curveLsb) + (all[(size_t) i] <= -1 ? "   not seen yet" : "");
            for (float y = in.getY(); y < in.getBottom(); y += 4) { g.setColour (juce::Colours::white.withAlpha (0.5f)); g.fillRect (hover.x, y, 1.0f, 2.0f); }
            g.setFont (mono (9.5f)); const float w = textWidth (mono (9.5f), t2) + 12;
            auto b = juce::Rectangle<float> (juce::jlimit (in.getX(), in.getRight() - w, hover.x + 8), in.getY() + 2, w, 14);
            g.setColour (juce::Colours::black.withAlpha (0.88f)); g.fillRect (b); g.setColour (juce::Colours::white.withAlpha (0.5f)); g.drawRect (b, 1.0f);
            g.setColour (C::text); g.drawText (t2, b, juce::Justification::centred);
        }
    }
    Processor& proc; radio::match::TunerView v; juce::Image imgA, imgB; juce::String state; juce::Point<float> hover { -1, -1 }; juce::Rectangle<int> curveR;
};

/** beside the match controls: the rules a voice follows, with the numbers in force, and the latest retunes (from the
    match view's copy of the tuner's state: one copy a frame) */
class MatchLogView : public juce::Component
{
public:
    explicit MatchLogView (const MatchView& m) : mv (m) {}
    void paint (juce::Graphics& g) override
    {
        const auto& v = mv.lastView();
        auto r = getLocalBounds().toFloat();
        g.setFont (mono (9.5f)); g.setColour (C::muted);
        g.drawText ("how a voice decides (every 10 ms)", r.removeFromTop (14), juce::Justification::centredLeft);
        g.setColour (C::text2);
        const juce::String rules[] = {
            "it moves to the best place when that place",
            "  scores at least " + juce::String (v.minScore, 2) + "   (lowest score to move)",
            "  beats staying by more than " + juce::String (v.jumpGain, 2) + "   (follow speed)",
            "  and it last moved " + juce::String ((int) v.dwellMs) + " ms ago or more   (follow speed)",
            "places in its live slice (+-5.9 khz) count +" + juce::String (v.liveBonus, 2) + ": no server round trip" };
        for (auto& s : rules) g.drawText (s, r.removeFromTop (13), juce::Justification::centredLeft, true);
        r.removeFromTop (8);
        g.setColour (C::muted); g.drawText ("retunes, newest first", r.removeFromTop (14), juce::Justification::centredLeft);
        if (v.retunes.empty()) { g.setColour (C::muted); g.drawText ("none yet", r.removeFromTop (13), juce::Justification::centredLeft); return; }
        for (int i = (int) v.retunes.size(); --i >= 0 && r.getHeight() >= 26;)
        {
            const auto& e = v.retunes[(size_t) i];
            g.setColour (i == (int) v.retunes.size() - 1 ? C::text : C::text2);
            g.drawText (juce::String ((double) (v.nowMs - e.atMs) / 1000.0, 1) + " s ago   voice " + juce::String (e.voice + 1) + "   " + (e.to.live ? "in its slice" : "server retune"), r.removeFromTop (13), juce::Justification::centredLeft, true);
            g.setColour (C::muted);
            g.drawText ("  " + khzText (e.fromKHz) + " " + sideText (e.fromSide) + "  >  " + khzText (e.to.dialKHz) + " " + sideText (e.to.side) + "   " + juce::String (e.to.score, 2)
                        + " vs staying " + (e.stayScore > -1 ? juce::String (e.stayScore, 2) : juce::String ("-")), r.removeFromTop (13), juce::Justification::centredLeft, true);
        }
    }
private:
    const MatchView& mv;
};

//==============================================================================
/** space weather: N0NBH's solar-terrestrial data in full, Kp and the solar wind */
class SolarView : public juce::Component
{
public:
    explicit SolarView (Processor& p) : proc (p) {}
    void paint (juce::Graphics& g) override
    {
        auto& sf = proc.radioRx().solar(); const auto d = sf.data();
        auto r = getLocalBounds();
        g.setFont (mono (9.5f)); g.setColour (C::muted);
        g.drawText (juce::String (radio::SolarData::kAttribution) + "   ·   " + radio::SolarData::kNoaaAttribution + (sf.busy() ? "   fetching" : "") + (sf.error().isNotEmpty() ? "   " + sf.error() : ""),
                    r.removeFromBottom (14), juce::Justification::centredLeft, true);
        if (! d.valid) { g.setColour (C::text2); g.setFont (font (12)); g.drawText ("no solar data yet (fetched every 30 minutes while this view is open)", r, juce::Justification::centred); return; }
        const int cw = (r.getWidth() - 30) / 4;
        auto c0 = r.removeFromLeft (cw); r.removeFromLeft (10); auto c1 = r.removeFromLeft (cw); r.removeFromLeft (10); auto c2 = r.removeFromLeft (cw); r.removeFromLeft (10); auto c3 = r;
        auto kv = [&] (juce::Rectangle<int>& col, const juce::String& k, const juce::String& v2, bool big = false)
        {
            auto row = col.removeFromTop (big ? 22 : 17);
            g.setFont (mono (big ? 12.0f : 10.5f)); g.setColour (C::text2); g.drawText (k, row, juce::Justification::centredLeft);
            g.setFont (big ? monoMed (14) : mono (11)); g.setColour (C::text); g.drawText (v2, row, juce::Justification::centredRight);
        };
        auto num = [] (double x, int dp) { return std::isfinite (x) ? juce::String (x, dp) : juce::String ("-"); };
        // the sun and the field
        g.setFont (monoMed (12)); g.setColour (C::text); g.drawText (d.updated, c0.removeFromTop (18), juce::Justification::centredLeft); c0.removeFromTop (4);
        kv (c0, "solar flux (sfi)", juce::String (d.solarFlux), true); kv (c0, "sunspot number", juce::String (d.sunspots), true);
        kv (c0, "a index", juce::String (d.aIndex)); kv (c0, "k index", juce::String (d.kIndex) + "   " + radio::SolarData::kLevel (d.kIndex));
        kv (c0, "k (planetary)", d.kIndexNt); kv (c0, "x-ray", d.xray); kv (c0, juce::String::fromUTF8 ("304 Å"), num (d.heliumLine, 1));
        kv (c0, "proton flux", num (d.protonFlux, 0)); kv (c0, "electron flux", num (d.electronFlux, 0));
        kv (c0, "aurora", juce::String (d.aurora) + "   n=" + num (d.auroraNormalization, 2)); kv (c0, "aurora latitude", num (d.auroraLatitude, 1) + juce::String::fromUTF8 ("°"));
        kv (c0, "bz", num (d.bz, 1) + " nt"); kv (c0, "solar wind", num (d.solarWind, 1) + " km/s");
        kv (c0, "geomagnetic field", d.geomagField); kv (c0, "signal noise", d.signalNoise); kv (c0, "fof2", d.fof2); kv (c0, "muf factor", d.mufFactor); kv (c0, "muf", d.muf);
        // HF conditions
        g.setFont (mono (10)); g.setColour (C::muted); g.drawText ("hf conditions          day       night", c1.removeFromTop (16), juce::Justification::centredLeft);
        for (auto& b : d.hf)
        {
            auto row = c1.removeFromTop (18); g.setFont (mono (11)); g.setColour (C::text2); g.drawText (b.band, row.removeFromLeft (110), juce::Justification::centredLeft);
            for (auto* s : { &b.day, &b.night }) { auto cell = row.removeFromLeft (70); const bool good = *s == "Good"; if (good) { g.setColour (juce::Colours::white); g.fillRect (cell.reduced (2, 3)); }
                else { g.setColour (juce::Colours::white.withAlpha (*s == "Fair" ? 0.5f : 0.2f)); g.drawRect (cell.reduced (2, 3), 1); } g.setColour (good ? juce::Colours::black : C::text); g.drawText (s->toLowerCase(), cell, juce::Justification::centred); }
        }
        c1.removeFromTop (10);
        g.setFont (mono (10)); g.setColour (C::muted); g.drawText ("vhf conditions", c1.removeFromTop (16), juce::Justification::centredLeft);
        for (auto& p : d.vhf) kv (c1, (p.name + " " + p.location.replace ("_", " ")).toLowerCase(), p.value.toLowerCase());
        // the legend (the N0NBH panel's)
        g.setFont (mono (10)); g.setColour (C::muted); g.drawText ("condition          k         a", c2.removeFromTop (16), juce::Justification::centredLeft);
        for (auto& l : radio::SolarData::legend())
        {
            auto row = c2.removeFromTop (17); const bool now = juce::String (radio::SolarData::kLevel (d.kIndex)) == l.level;
            if (now) { g.setColour (juce::Colours::white); g.fillRect (row); }
            g.setColour (now ? juce::Colours::black : C::text2); g.setFont (mono (10.5f));
            g.drawText (juce::String (l.level).toLowerCase(), row.removeFromLeft (120).withTrimmedLeft (4), juce::Justification::centredLeft);
            g.drawText (l.kRange, row.removeFromLeft (50), juce::Justification::centredLeft); g.drawText (l.aRange, row, juce::Justification::centredLeft);
        }
        c2.removeFromTop (14);
        g.setFont (mono (10)); g.setColour (C::muted); g.drawText ("every field of the feed", c2.removeFromTop (16), juce::Justification::centredLeft);
        g.setFont (mono (9));
        for (auto& [k, v2] : d.raw) { if (c2.getHeight() < 12) break; auto row = c2.removeFromTop (12); g.setColour (C::muted); g.drawText (k, row, juce::Justification::centredLeft); g.setColour (C::text2); g.drawText (v2, row, juce::Justification::centredRight, true); }
        // the series: Kp, the solar wind, Bt / Bz
        const int ph = (c3.getHeight() - 20) / 4;
        plot (g, c3.removeFromTop (ph), sf.kpHistory(), "kp, planetary k index", 0, 9, true); c3.removeFromTop (6);
        plot (g, c3.removeFromTop (ph), sf.windSpeedHistory(), "solar wind speed (km/s)", 250, 900, false); c3.removeFromTop (6);
        plot (g, c3.removeFromTop (ph), sf.windDensityHistory(), "solar wind density (p/cc)", 0, 30, false); c3.removeFromTop (6);
        plot (g, c3, sf.bzHistory(), "bz (nt)", -20, 20, false);
    }
private:
    static void plot (juce::Graphics& g, juce::Rectangle<int> r, const radio::TimeSeries& s, const juce::String& title, float lo, float hi, bool bars)
    {
        g.setColour (juce::Colours::white.withAlpha (0.1f)); g.drawRect (r, 1);
        g.setFont (mono (9)); g.setColour (C::muted); g.drawText (title + (s.empty() ? "   (no data)" : "   last " + juce::String (s.value.back(), 1)), r.reduced (4, 2), juce::Justification::topLeft);
        if (s.value.size() < 2) return;
        auto p = r.toFloat().reduced (4, 14);
        const auto t0 = s.timeMs.front(), t1 = std::max (t0 + 1, s.timeMs.back());
        auto X = [&] (int64_t t) { return p.getX() + p.getWidth() * (float) (t - t0) / (float) (t1 - t0); };
        auto Y = [&] (float v) { return p.getBottom() - p.getHeight() * juce::jlimit (0.0f, 1.0f, (v - lo) / (hi - lo)); };
        if (bars) { for (size_t i = 0; i < s.value.size(); ++i) { g.setColour (juce::Colours::white.withAlpha (s.value[i] >= 5 ? 1.0f : 0.6f)); g.fillRect (X (s.timeMs[i]) - 1, Y (s.value[i]), 3.0f, p.getBottom() - Y (s.value[i])); } return; }
        juce::Path pa; for (size_t i = 0; i < s.value.size(); ++i) { if (i == 0) pa.startNewSubPath (X (s.timeMs[i]), Y (s.value[i])); else pa.lineTo (X (s.timeMs[i]), Y (s.value[i])); }
        g.setColour (juce::Colours::white.withAlpha (0.85f)); g.strokePath (pa, juce::PathStrokeType (1));
    }
    Processor& proc;
};

//==============================================================================
/** the whole radio page */
class RadioView : public juce::Component, private juce::Timer
{
public:
    explicit RadioView (Processor& p) : proc (p), waterfall (p), smeter (p), match (p), matchLog (match), solar (p)
    {
        auto& rx = proc.radioRx();
        for (auto* c : std::initializer_list<juce::Component*> { &waterfall, &smeter, &match, &matchLog, &solar }) addChildComponent (c);
        // ---- tuning (left)
        freqEd.setFont (monoMed (26)); freqEd.setJustification (juce::Justification::centredLeft);
        styleEditor (freqEd);
        freqEd.setText (khzText (rx.getFrequency()) + " khz", false);
        freqEd.onReturnKey = [this] { const double k = freqEd.getText().retainCharacters ("0123456789.").getDoubleValue(); if (k > 0) proc.radioRx().setFrequency (k); };
        addAndMakeVisible (freqEd);
        auto mk = [this] (const juce::String& t, std::function<void()> f) { auto b = std::make_unique<CutButton> (t); b->onClick = std::move (f); addAndMakeVisible (*b); buttons.push_back (std::move (b)); return buttons.back().get(); };
        stepBtns = { mk (juce::String::fromUTF8 ("◂◂"), [this] { proc.radioRx().step (-1, radio::Step::Coarse); }), mk (juce::String::fromUTF8 ("◂"), [this] { proc.radioRx().step (-1, radio::Step::Normal); }),
                     mk (juce::String::fromUTF8 ("▸"), [this] { proc.radioRx().step (1, radio::Step::Normal); }), mk (juce::String::fromUTF8 ("▸▸"), [this] { proc.radioRx().step (1, radio::Step::Coarse); }) };
        modes = std::make_unique<FnChoice> (juce::StringArray { "am", "sync", "lsb", "usb", "cw", "fm" }, [this] { return (int) proc.radioRx().getMode(); }, [this] (int i) { proc.radioRx().setMode ((radio::Mode) i); }, "mode");
        vfos = std::make_unique<FnChoice> (juce::StringArray { "a", "b" }, [this] { return proc.radioRx().activeVfo(); }, [this] (int i) { proc.radioRx().selectVfo (i); }, "vfo");
        for (auto* c : std::initializer_list<juce::Component*> { modes.get(), vfos.get() }) addAndMakeVisible (c);
        vfoEq = mk ("a = b", [this] { proc.radioRx().equalizeVfos(); });
        bandBtn = mk ("bands...", [this]
        {
            juce::PopupMenu m; std::map<juce::String, juce::PopupMenu> groups; const auto& bp = radio::bandPresets();
            for (int i = 0; i < (int) bp.size(); ++i) groups[bp[(size_t) i].group].addItem (i + 1, juce::String (bp[(size_t) i].name) + "   " + khzText (bp[(size_t) i].tuneKHz));
            for (auto& [gname, sub] : groups) m.addSubMenu (gname, sub);
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (bandBtn), [this] (int r) { if (r > 0) proc.radioRx().tunePreset (r - 1); });
        });
        pbW = mk ("wider", [this] { proc.radioRx().widenPassband(); }); pbN = mk ("narrower", [this] { proc.radioRx().narrowPassband(); }); pbR = mk ("reset", [this] { proc.radioRx().resetPassband(); });
        // zoom about the dial (the wheel and a pinch zoom about the pointer); centre on the dial
        zoomOut = mk ("zoom -", [this] { waterfall.zoomAboutDial (-1); });
        zoomIn = mk ("zoom +", [this] { waterfall.zoomAboutDial (1); });
        centre = mk ("centre", [this] { if (waterfall.canZoomPan()) proc.radioRx().setWaterfallCentre (proc.radioRx().getFrequency()); });
        autoLevels = mk ("auto levels", [this] { waterfall.autoRange(); });
        steps = mk ("10 db steps", [this] { waterfall.stepDb = waterfall.stepDb > 0 ? 0.0f : 10.0f; steps->setToggleState (waterfall.stepDb > 0, juce::dontSendNotification); waterfall.repaint(); });
        steps->setClickingTogglesState (false);
        wfSpeed = std::make_unique<FnChoice> (juce::StringArray { "1", "2", "3", "4" }, [this] { return proc.radioRx().getWaterfallView().speed - 1; }, [this] (int i) { proc.radioRx().setWaterfallSpeed (i + 1); }, "speed");
        dxDb = std::make_unique<FnChoice> (juce::StringArray { "receiver", "eibi", "community" }, [this] { return proc.radioRx().getWaterfallView().dxDb; }, [this] (int i) { proc.radioRx().setDxDatabase (i, true); }, "labels");
        contrastLo = std::make_unique<FnBar> ("floor", [this] { return (proc.radioRx().getWaterfallView().minDb + 160) / 120; },
                                              [this] (float x) { const auto v = proc.radioRx().getWaterfallView(); proc.radioRx().setWaterfallRange (-160 + 120 * x, v.maxDb); },
                                              [this] { return juce::String (juce::roundToInt (proc.radioRx().getWaterfallView().minDb)) + " db"; });
        contrastHi = std::make_unique<FnBar> ("ceiling", [this] { return (proc.radioRx().getWaterfallView().maxDb + 160) / 160; },
                                              [this] (float x) { const auto v = proc.radioRx().getWaterfallView(); proc.radioRx().setWaterfallRange (v.minDb, -160 + 160 * x); },
                                              [this] { return juce::String (juce::roundToInt (proc.radioRx().getWaterfallView().maxDb)) + " db"; });
        for (auto* c : std::initializer_list<juce::Component*> { wfSpeed.get(), dxDb.get(), contrastLo.get(), contrastHi.get() }) addAndMakeVisible (c);
        // ---- receiver + dsp (right)
        connect = mk ("listen", [this] { proc.radioUserOn.store (! proc.radioUserOn.load()); if (proc.radioUserOn.load()) proc.radioBecomesInput (1); });
        hears = std::make_unique<ChoiceMenu> (*proc.apvts.getParameter ("rdin"), "the network hears"); addAndMakeVisible (*hears);
        connect->setClickingTogglesState (false);
        auto d = rx.getDspSettings();
        agc = std::make_unique<FnChoice> (juce::StringArray { "off", "fast", "slow", "man" }, [this] { return (int) proc.radioRx().getDspSettings().agc; },
                                          [this] (int i) { auto s = proc.radioRx().getDspSettings(); proc.radioRx().setAgc ((radio::AgcMode) i, s.manualGainDb); }, "agc");
        gain = std::make_unique<FnBar> ("manual gain", [this] { return proc.radioRx().getDspSettings().manualGainDb / 100; },
                                        [this] (float x) { proc.radioRx().setAgc (proc.radioRx().getDspSettings().agc, x * 100); }, [this] { return juce::String (juce::roundToInt (proc.radioRx().getDspSettings().manualGainDb)) + " db"; });
        sq = std::make_unique<FnBar> ("squelch", [this] { auto s = proc.radioRx().getDspSettings(); return s.squelch ? s.squelchLevel : 0.0f; },
                                      [this] (float x) { proc.radioRx().setSquelch (x > 0.01f, x); }, [this] { auto s = proc.radioRx().getDspSettings(); return s.squelch ? juce::String ((int) (s.squelchLevel * 100)) + "%" : juce::String ("off"); });
        nr = std::make_unique<FnBar> ("noise reduction", [this] { auto s = proc.radioRx().getDspSettings(); return s.nr ? s.nrAmount : 0.0f; },
                                      [this] (float x) { proc.radioRx().setNoiseReduction (x > 0.01f, x); }, [this] { auto s = proc.radioRx().getDspSettings(); return s.nr ? juce::String ((int) (s.nrAmount * 100)) + "%" : juce::String ("off"); });
        nb = std::make_unique<FnBar> ("noise blanker", [this] { auto s = proc.radioRx().getDspSettings(); return s.nb ? (50 - s.nbThreshold) / 48 : 0.0f; },
                                      [this] (float x) { proc.radioRx().setNoiseBlanker (x > 0.01f, 50 - 48 * x); }, [this] { auto s = proc.radioRx().getDspSettings(); return s.nb ? "x" + juce::String (juce::roundToInt (s.nbThreshold)) : juce::String ("off"); });
        vol = std::make_unique<FnBar> ("volume", [this] { return proc.radioRx().getDspSettings().volume / 2; }, [this] (float x) { proc.radioRx().setVolume (x * 2); },
                                       [this] { return juce::String ((int) (proc.radioRx().getDspSettings().volume * 100)) + "%"; });
        notch = mk ("autonotch", [this] { proc.radioRx().setAutoNotch (! proc.radioRx().getDspSettings().notch); });
        mute = mk ("mute", [this] { proc.radioRx().setMute (! proc.radioRx().getDspSettings().mute); });
        dryBar = std::make_unique<ParamBar> (*proc.apvts.getParameter ("rddry"), "hear it dry (to the output)"); addAndMakeVisible (*dryBar);
        rec = mk ("record", [this] { auto& r2 = proc.radioRx(); if (r2.isRecording()) { r2.stopRecording(); r2.recordingFileName().revealToUser(); } else r2.startRecording (proc.outputFolder()); });
        for (auto* c : std::initializer_list<juce::Component*> { agc.get(), gain.get(), sq.get(), nr.get(), nb.get(), vol.get() }) addAndMakeVisible (c);
        (void) d;
        // memories + logbook
        memList.rowH = 20; memList.emptyText = "no memories: 'store' keeps the frequency, mode and passband";
        memList.source = [this] { std::vector<TextList::Row> v; for (auto& m : proc.radioRx().getMemories()) v.push_back ({ m.name + "   " + khzText (m.kHz) + " " + radio::dsp::modeName (m.mode) }); return v; };
        memList.onActivate = [this] (int i) { proc.radioRx().recallMemory (i); };
        addAndMakeVisible (memList);
        memAdd = mk ("store", [this] { askName ("Store this frequency", khzText (proc.radioRx().getFrequency()) + " khz", [this] (const juce::String& n) { proc.radioRx().addMemory (n); memList.refresh(); }); });
        memDel = mk ("delete", [this] { proc.radioRx().deleteMemory (memList.selected); memList.refresh(); });
        memUp = mk ("up", [this] { const int i = memList.selected; if (i > 0) { proc.radioRx().moveMemory (i, i - 1); memList.selected = i - 1; memList.refresh(); } });
        logList.rowH = 26; logList.emptyText = "the logbook is empty: 'log' notes the time, frequency, mode and receiver with a call sign and a comment";
        logList.source = [this] { std::vector<TextList::Row> v; auto l = proc.radioRx().getLog(); for (int i = (int) l.size(); --i >= 0;) { auto& e = l[(size_t) i]; v.push_back ({ e.call + "  " + e.comment, e.utc + "  " + khzText (e.kHz) + " " + radio::dsp::modeName (e.mode) }); } return v; };
        addAndMakeVisible (logList);
        logAdd = mk ("log...", [this] { askName ("Log: call sign, then a comment after a comma", {}, [this] (const juce::String& t) { proc.radioRx().addLogEntry (t.upToFirstOccurrenceOf (",", false, false).trim(), t.fromFirstOccurrenceOf (",", false, false).trim()); logList.refresh(); }); });
        logCsv = mk ("export csv", [this] { auto f = proc.outputFolder().getNonexistentChildFile ("radio logbook", ".csv"); proc.outputFolder().createDirectory(); f.replaceWithText (proc.radioRx().logToCsv()); f.revealToUser(); });
        // ---- stations
        search.setTextToShowWhenEmpty ("search receivers: name, place, antenna", C::muted); styleEditor (search); search.setFont (font (13));
        search.onTextChange = [this] { stationList.refresh(); };
        addChildComponent (search);
        sortBy = std::make_unique<FnChoice> (juce::StringArray { "name", "place", "distance", "users", "free", "snr" }, [this] { return sortIndex; }, [this] (int i) { sortIndex = i; stationList.refresh(); }, "sort");
        filt = std::make_unique<FnChoice> (juce::StringArray { "all", "free", "favourites" }, [this] { return filterIndex; }, [this] (int i) { filterIndex = i; stationList.refresh(); }, "show");
        addChildComponent (*sortBy); addChildComponent (*filt);
        stationList.rowH = 32; stationList.emptyText = "loading the public receiver list...";
        stationList.source = [this]
        {
            std::vector<TextList::Row> v; stationIdx.clear();
            auto st = proc.radioRx().stations(); if (! st) return v;
            radio::StationQuery q; q.text = search.getText().toStdString(); q.sort = (radio::StationSort) sortIndex; q.hideFull = filterIndex == 1; q.favouritesOnly = filterIndex == 2;
            stationIdx = proc.radioRx().findStations (q);
            const auto cur = proc.radioRx().getReceiverUrl();
            for (int i : stationIdx)
            {
                const auto& s = (*st)[(size_t) i];
                const auto why = proc.radioRx().receiverFailure (s.url);
                v.push_back ({ juce::String::fromUTF8 (s.name.c_str()) + (why.isNotEmpty() ? "   (did not work)" : juce::String()),
                               (why.isNotEmpty() ? "did not work this session: " + why + "   ·   " : juce::String())
                               + juce::String::fromUTF8 (s.location.c_str()) + "   " + juce::String (s.users) + "/" + juce::String (s.usersMax) + " listening   "
                               + juce::String::fromUTF8 (s.antenna.c_str()), juce::String (s.url) == cur || proc.radioRx().isFavourite (s.url) });
            }
            return v;
        };
        stationList.onActivate = [this] (int i) { if (juce::isPositiveAndBelow (i, (int) stationIdx.size())) { proc.radioRx().connectToStation (stationIdx[(size_t) i]); proc.radioUserOn.store (true); proc.radioBecomesInput (1); } };
        addChildComponent (stationList);
        stConnect = mkHidden ("listen here", [this] { const int i = stationList.selected; if (juce::isPositiveAndBelow (i, (int) stationIdx.size())) { proc.radioRx().connectToStation (stationIdx[(size_t) i]); proc.radioUserOn.store (true); proc.radioBecomesInput (1); } });
        stFav = mkHidden ("favourite", [this] { auto st = proc.radioRx().stations(); const int i = stationList.selected; if (st && juce::isPositiveAndBelow (i, (int) stationIdx.size())) { const auto url = juce::String ((*st)[(size_t) stationIdx[(size_t) i]].url); proc.radioRx().setFavourite (url, ! proc.radioRx().isFavourite (url)); stationList.refresh(); } });
        stRefresh = mkHidden ("refresh", [this] { proc.radioRx().refreshStationList (true); proc.radioRx().refreshWebSdrList (true); });
        webList.rowH = 32; webList.emptyText = "the websdr.org directory: these receivers use their own web player, so they open in your browser";
        webList.source = [this] { std::vector<TextList::Row> v; for (auto& w : proc.radioRx().webSdrStations()) { juce::String b; for (auto& x : w.bands) b << juce::String (x.loMHz, 1) << "-" << juce::String (x.hiMHz, 1) << " "; v.push_back ({ juce::String::fromUTF8 (w.description.c_str()), juce::String (w.locator) + "   " + b + "mhz" }); } return v; };
        webList.onActivate = [this] (int i) { proc.radioRx().openWebSdrInBrowser (i); };
        addChildComponent (webList);
        webOpen = mkHidden ("open in the browser", [this] { proc.radioRx().openWebSdrInBrowser (webList.selected); });
        webNear = mkHidden ("nearest kiwisdr", [this]
        {
            const auto near = proc.radioRx().kiwisNearWebSdr (webList.selected, 5);
            auto st = proc.radioRx().stations(); if (! st || near.empty()) return;
            juce::PopupMenu m; for (int i : near) m.addItem (i + 1, juce::String::fromUTF8 ((*st)[(size_t) i].name.c_str()));
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (webNear), [this] (int r) { if (r > 0) { proc.radioRx().connectToStation (r - 1); proc.radioUserOn.store (true); proc.radioBecomesInput (1); } });
        });
        // ---- match (its own controls are the plug-in's parameters, bound by the editor)
        rangeBtn = mkHidden ("search range...", [this]
        {
            juce::PopupMenu m; const auto& bp = radio::bandPresets();
            const double f = proc.radioRx().getFrequency();
            m.addItem (100000, "around the dial: " + khzText (std::max (0.0, f - 150)) + " - " + khzText (f + 150));
            m.addSeparator();
            for (int i = 0; i < (int) bp.size(); ++i) if (bp[(size_t) i].hiKHz > bp[(size_t) i].loKHz) m.addItem (i + 1, juce::String (bp[(size_t) i].name) + "   " + khzText (bp[(size_t) i].loKHz) + " - " + khzText (bp[(size_t) i].hiKHz));
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (rangeBtn), [this] (int r)
            {
                auto& rx = proc.radioRx();
                if (r == 100000) { const double f = rx.getFrequency(); rx.setMatchRange (std::max (0.0, f - 150), f + 150); }
                else if (r > 0) rx.setMatchRangeToBand (r - 1);
            });
        });
        // the shortwave engine's controls and the input choice are plug-in parameters
        auto P = [this] (const char* id) -> juce::RangedAudioParameter& { return *proc.apvts.getParameter (id); };
        auto addM = [this] (std::unique_ptr<juce::Component> c) { addChildComponent (*c); matchControls.push_back (c.get()); owned.push_back (std::move (c)); };
        addM (std::make_unique<ChoiceRow> (P ("rdin"), "listen to"));
        addM (std::make_unique<ParamBar> (P ("rdlevel"), "radio level"));
        addM (std::make_unique<ParamBar> (P ("rddry"), "radio, dry (to the output)"));
        addM (std::make_unique<ChoiceRow> (P ("swvoices"), "voices"));
        addM (std::make_unique<ChoiceRow> (P ("swdemod"), "radios use"));
        addM (std::make_unique<ParamBar> (P ("swtarget"), "target: input  -  network"));
        // (1.3) what these do, in their own numbers: follow speed sets how much better a place must be than staying and
        // how long a voice waits after a move; "jump threshold" was the lowest score a place needs before a voice moves to it
        {
            auto fb = std::make_unique<ParamBar> (P ("swfollow"), "follow speed");
            fb->valueText = [this] { const float f = proc.apvts.getRawParameterValue ("swfollow")->load(); return juce::String (juce::roundToInt (f * 100)) + " %   +" + juce::String (0.15f * (1 - f) + 0.01f, 2) + ", " + juce::String ((int) (1000.0 * (1 - f) * (1 - f) + 20.0)) + " ms"; };
            addM (std::move (fb));
            auto jb = std::make_unique<ParamBar> (P ("swjump"), "lowest score to move");
            jb->valueText = [this] { return juce::String (0.15f + 0.5f * proc.apvts.getRawParameterValue ("swjump")->load(), 2); };
            addM (std::move (jb));
        }
        if (auto* cr = dynamic_cast<ChoiceRow*> (matchControls[0])) cr->labelW = 70;
        setWantsKeyboardFocus (true);
        setView (0);
        startTimerHz (15);
    }
    ~RadioView() override { proc.radioRx().setSolarEnabled (false); }
    std::vector<juce::Component*> matchControls;   // the editor adds parameter widgets here (shown on the match view)
    void setView (int v)
    {
        view = v;
        auto show = [] (std::initializer_list<juce::Component*> cs, bool on) { for (auto* c : cs) if (c) c->setVisible (on); };
        const bool rcv = v == 0, mt = v == 1, st = v == 2, sw = v == 3;
        show ({ &waterfall, &smeter, &freqEd, modes.get(), vfos.get(), vfoEq, bandBtn, pbW, pbN, pbR, zoomOut, zoomIn, centre, autoLevels, steps, wfSpeed.get(), dxDb.get(), contrastLo.get(), contrastHi.get(),
                agc.get(), gain.get(), sq.get(), nr.get(), nb.get(), vol.get(), dryBar.get(), notch, mute, rec, &memList, memAdd, memDel, memUp, &logList, logAdd, logCsv }, rcv);
        for (auto* b : stepBtns) b->setVisible (rcv);
        show ({ &match, &matchLog, rangeBtn }, mt); for (auto* c : matchControls) c->setVisible (mt);
        show ({ &search, sortBy.get(), filt.get(), &stationList, stConnect, stFav, stRefresh, &webList, webOpen, webNear }, st);
        show ({ &solar }, sw);
        connect->setVisible (true);
        proc.radioRx().setSolarEnabled (sw);
        if (sw) proc.radioRx().solar().refresh (true, false);
        if (st) { proc.radioRx().refreshStationList(); proc.radioRx().refreshWebSdrList(); stationList.refresh(); webList.refresh(); }
        if (rcv) { memList.refresh(); logList.refresh(); }
        resized(); repaint();
    }
    void paint (juce::Graphics& g) override
    {
        // the view tabs + the link line
        static const char* names[] = { "receiver", "match", "stations", "space weather" };
        for (int k = 0; k < 4; ++k)
        {
            const auto r = tabRect (k); const bool on = k == view;
            if (on) { g.setColour (juce::Colours::white); g.fillRect (r); } else { g.setColour (juce::Colours::white.withAlpha (0.2f)); g.drawRect (r, 1); }
            g.setColour (on ? juce::Colours::black : C::text2); g.setFont (mono (10.5f)); g.drawText (names[k], r, juce::Justification::centred);
        }
        auto& rx = proc.radioRx();
        static const char* states[] = { "off", "connecting", "connected", "failed", "waiting" };
        const auto info = rx.stationInfo();
        g.setFont (mono (10)); g.setColour (C::text2);
        g.drawText (juce::String ("receiver ") + states[juce::jlimit (0, 4, (int) rx.linkState())] + "   " + (info.valid ? info.name + "   " + info.location + "   " + juce::String (info.users) + "/" + juce::String (info.usersMax) + " listening" : rx.getReceiverUrl())
                    + "   " + rx.linkReport().text + "   buffer " + juce::String (juce::roundToInt (rx.latencyMs())) + " ms",
                    juce::Rectangle<int> (tabRect (3).getRight() + 20, 0, getWidth() - tabRect (3).getRight() - 120 - 310, 22), juce::Justification::centredLeft, true);
        for (auto& p : panels) if (! p.r.isEmpty()) drawWindow (g, p.r, p.title, true);
        if (view == 0)
        {
            g.setFont (mono (9.5f)); g.setColour (C::muted);
            const auto pb = rx.getPassband();
            g.drawText ("passband " + juce::String (juce::roundToInt (pb.lo)) + " .. " + juce::String (juce::roundToInt (pb.hi)) + " hz  (" + juce::String ((pb.hi - pb.lo) / 1000, 2) + " khz)", pbInfo, juce::Justification::centredLeft);
            const auto o = rx.getVfo (1 - rx.activeVfo());
            g.drawText (juce::String ("other vfo ") + khzText (o.kHz) + " khz " + radio::dsp::modeName (o.mode), vfoInfo, juce::Justification::centredLeft);
            if (info.valid)
            {
                auto ir = infoBox; g.setColour (C::text2);
                for (auto line : { info.name, info.location + (std::isfinite (info.lat) ? "   " + juce::String (info.lat, 2) + ", " + juce::String (info.lon, 2) : juce::String()), "antenna: " + info.antenna,
                                   info.hardware + "  " + info.version, "bands " + info.bands + "   grid " + info.grid })
                { g.drawText (line, ir.removeFromTop (12), juce::Justification::centredLeft, true); }
            }
        }
        if (view == 2)
        {
            g.setFont (mono (9.5f)); g.setColour (C::muted); g.drawText (rx.stationListStatus() + "   ·   websdr.org: " + rx.webSdrStatus(), statusLine, juce::Justification::centredLeft, true);
            // the link, prominently: which receiver, what it is doing, what was given up on
            if (rx.isEnabled())
            {
                const auto lr = rx.linkReport();
                auto b = linkLine.toFloat();
                g.setColour (juce::Colours::black); g.fillRect (b);
                g.setColour (juce::Colours::white.withAlpha (lr.problem ? 0.9f : 0.3f)); g.drawRect (b, 1.0f);
                g.setFont (mono (11)); g.setColour (juce::Colours::white);
                g.drawText (lr.text + (lr.moved.isNotEmpty() ? "      " + lr.moved : juce::String()), b.reduced (8, 0), juce::Justification::centredLeft, true);
            }
        }
    }
    void resized() override
    {
        auto r = getLocalBounds();
        connect->setBounds (getWidth() - 96, 0, 96, 22);
        hears->setBounds (getWidth() - 96 - 8 - 300, 0, 300, 22);
        connect->setToggleState (proc.radioUserOn.load(), juce::dontSendNotification);
        r.removeFromTop (30);
        panels.clear();
        auto pane = [this] (juce::Rectangle<int> b, const juce::String& t) { panels.push_back ({ b, t }); return b.reduced (8, 0).withTrimmedTop (28).withTrimmedBottom (6); };
        const int side = 290;
        if (view == 0)
        {
            auto left = r.removeFromLeft (side); r.removeFromLeft (10); auto right = r.removeFromRight (side); r.removeFromRight (10);
            auto a = pane (left.removeFromTop (330), "tuning");
            freqEd.setBounds (a.removeFromTop (40)); a.removeFromTop (4);
            { auto row = a.removeFromTop (24); const int w = row.getWidth() / 4; for (auto* b : stepBtns) b->setBounds (row.removeFromLeft (w).reduced (2, 0)); }
            a.removeFromTop (6); modes->setBounds (a.removeFromTop (24)); a.removeFromTop (4);
            { auto row = a.removeFromTop (24); vfos->setBounds (row.removeFromLeft (170)); row.removeFromLeft (6); vfoEq->setBounds (row); }
            vfoInfo = a.removeFromTop (14); a.removeFromTop (4);
            bandBtn->setBounds (a.removeFromTop (24)); a.removeFromTop (6);
            pbInfo = a.removeFromTop (14);
            { auto row = a.removeFromTop (24); const int w = row.getWidth() / 3; pbW->setBounds (row.removeFromLeft (w).reduced (2, 0)); pbN->setBounds (row.removeFromLeft (w).reduced (2, 0)); pbR->setBounds (row.reduced (2, 0)); }
            left.removeFromTop (10);
            smeter.setBounds (pane (left, "s-meter"));
            auto c = pane (r, "waterfall");
            auto ctl = c.removeFromBottom (44);
            waterfall.setBounds (c.withTrimmedBottom (6));
            { auto row = ctl.removeFromTop (22); zoomOut->setBounds (row.removeFromLeft (70)); row.removeFromLeft (4); zoomIn->setBounds (row.removeFromLeft (70)); row.removeFromLeft (4); centre->setBounds (row.removeFromLeft (70)); row.removeFromLeft (10);
              wfSpeed->setBounds (row.removeFromLeft (200)); row.removeFromLeft (10); dxDb->setBounds (row); }
            { auto row = ctl.withTrimmedTop (2); const int bw = 96, w = (row.getWidth() - 2 * bw - 24) / 2;
              contrastLo->setBounds (row.removeFromLeft (w)); row.removeFromLeft (8); autoLevels->setBounds (row.removeFromLeft (bw).withTrimmedTop (6).withHeight (20)); row.removeFromLeft (8);
              steps->setBounds (row.removeFromLeft (bw).withTrimmedTop (6).withHeight (20)); row.removeFromLeft (8); contrastHi->setBounds (row); }
            auto d = pane (right.removeFromTop (330), juce::String::fromUTF8 ("receiver · dsp"));
            infoBox = d.removeFromTop (54); d.removeFromTop (2);
            agc->setBounds (d.removeFromTop (22)); d.removeFromTop (2);
            for (auto* b : { gain.get(), sq.get(), nr.get(), nb.get(), vol.get() }) { b->setBounds (d.removeFromTop (28)); d.removeFromTop (1); }
            dryBar->setBounds (d.removeFromTop (32)); d.removeFromTop (2);
            { auto row = d.removeFromTop (24); const int w = row.getWidth() / 3; notch->setBounds (row.removeFromLeft (w).reduced (2, 0)); mute->setBounds (row.removeFromLeft (w).reduced (2, 0)); rec->setBounds (row.reduced (2, 0)); }
            right.removeFromTop (10);
            auto m = pane (right.removeFromTop (180), "memories");
            { auto row = m.removeFromBottom (24); const int w = row.getWidth() / 3; memAdd->setBounds (row.removeFromLeft (w).reduced (2, 0)); memUp->setBounds (row.removeFromLeft (w).reduced (2, 0)); memDel->setBounds (row.reduced (2, 0)); }
            memList.setBounds (m.withTrimmedBottom (4));
            right.removeFromTop (10);
            auto l = pane (right, "logbook");
            { auto row = l.removeFromBottom (24); logAdd->setBounds (row.removeFromLeft (row.getWidth() / 2).reduced (2, 0)); logCsv->setBounds (row.reduced (2, 0)); }
            logList.setBounds (l.withTrimmedBottom (4));
        }
        else if (view == 1)
        {
            auto ctl = r.removeFromRight (side); r.removeFromRight (10);
            match.setBounds (pane (r, "match: the input against the radios"));
            auto c = pane (ctl, "shortwave engine");
            rangeBtn->setBounds (c.removeFromTop (24)); c.removeFromTop (8);
            for (auto* m : matchControls) { m->setBounds (c.removeFromTop (dynamic_cast<ChoiceRow*> (m) ? 24 : 38)); c.removeFromTop (6); }
            c.removeFromTop (6);
            matchLog.setBounds (c);
        }
        else if (view == 2)
        {
            statusLine = r.removeFromBottom (14);
            linkLine = r.removeFromTop (24); r.removeFromTop (6);
            auto webCol = r.removeFromRight (360); r.removeFromRight (10);
            auto a = pane (r, "kiwisdr receivers");
            search.setBounds (a.removeFromTop (26)); a.removeFromTop (4);
            { auto row = a.removeFromTop (22); sortBy->setBounds (row.removeFromLeft (row.getWidth() * 3 / 5)); row.removeFromLeft (10); filt->setBounds (row); }
            a.removeFromTop (6);
            { auto row = a.removeFromBottom (26); const int w = row.getWidth() / 3; stConnect->setBounds (row.removeFromLeft (w).reduced (2, 0)); stFav->setBounds (row.removeFromLeft (w).reduced (2, 0)); stRefresh->setBounds (row.reduced (2, 0)); }
            stationList.setBounds (a.withTrimmedBottom (6));
            auto w = pane (webCol, "websdr.org");
            { auto row = w.removeFromBottom (26); webOpen->setBounds (row.removeFromLeft (row.getWidth() / 2).reduced (2, 0)); webNear->setBounds (row.reduced (2, 0)); }
            webList.setBounds (w.withTrimmedBottom (6));
        }
        else solar.setBounds (pane (r, "space weather"));
    }
    void mouseDown (const juce::MouseEvent& e) override { grabKeyboardFocus(); for (int k = 0; k < 4; ++k) if (tabRect (k).contains (e.getPosition())) { setView (k); return; } }
    bool keyPressed (const juce::KeyPress& k) override
    {
        auto& rx = proc.radioRx(); const auto m = k.getModifiers();
        const auto size = m.isShiftDown() ? radio::Step::Fine : m.isCommandDown() || m.isCtrlDown() ? radio::Step::Coarse : radio::Step::Normal;
        const auto c = k.getTextCharacter();
        if (k.getKeyCode() == juce::KeyPress::leftKey || c == 'j') { rx.step (-1, size); return true; }
        if (k.getKeyCode() == juce::KeyPress::rightKey || c == 'k') { rx.step (1, size); return true; }
        if (c == 'a') { rx.setMode (radio::Mode::AM); return true; } if (c == 's') { rx.setMode (radio::Mode::AMsync); return true; }
        if (c == 'l') { rx.setMode (radio::Mode::LSB); return true; } if (c == 'u') { rx.setMode (radio::Mode::USB); return true; }
        if (c == 'c') { rx.setMode (radio::Mode::CW); return true; } if (c == 'f') { rx.setMode (radio::Mode::FM); return true; }
        if (c == 'W') { rx.widenPassband(); return true; } if (c == 'w') { rx.narrowPassband(); return true; }
        if (c == 'z') { rx.setWaterfallCentre (rx.getFrequency()); return true; } if (c == 'Z') { rx.setWaterfallZoom (rx.getWaterfallView().zoom + 1); rx.setWaterfallCentre (rx.getFrequency()); return true; }
        if (c == 't') { rx.toggleVfo(); return true; } if (c == 'T') { rx.equalizeVfos(); return true; }
        if (c == 'm') { rx.setMute (! rx.getDspSettings().mute); return true; }
        if (c == 'g') { freqEd.grabKeyboardFocus(); freqEd.selectAll(); return true; }
        return false;
    }
private:
    struct Pane { juce::Rectangle<int> r; juce::String title; };
    juce::Rectangle<int> tabRect (int k) const { return { 4 + k * 116, 0, 112, 22 }; }
    void styleEditor (juce::TextEditor& e)
    {
        e.setColour (juce::TextEditor::backgroundColourId, C::bg.brighter (0.04f)); e.setColour (juce::TextEditor::textColourId, C::text);
        e.setColour (juce::TextEditor::outlineColourId, C::edge); e.setColour (juce::TextEditor::focusedOutlineColourId, C::topLine);
        e.setColour (juce::CaretComponent::caretColourId, C::accent);
    }
    CutButton* mkHidden (const juce::String& t, std::function<void()> f) { auto b = std::make_unique<CutButton> (t); b->onClick = std::move (f); addChildComponent (*b); buttons.push_back (std::move (b)); return buttons.back().get(); }
    void timerCallback() override
    {
        auto& rx = proc.radioRx();
        if (! freqEd.hasKeyboardFocus (true)) { const auto t = khzText (rx.getFrequency()) + " khz"; if (freqEd.getText() != t) freqEd.setText (t, false); }
        connect->setToggleState (proc.radioUserOn.load() || proc.radioWanted(), juce::dontSendNotification);
        notch->setToggleState (rx.getDspSettings().notch, juce::dontSendNotification); mute->setToggleState (rx.getDspSettings().mute, juce::dontSendNotification);
        rec->setButtonText (rx.isRecording() ? "stop " + juce::String (juce::roundToInt (rx.recordedSeconds())) + " s" : juce::String ("record"));
        if (view == 2) { if (rx.stationListVersion() != seenList || rx.failedReceiverCount() != seenFailed || rx.getReceiverUrl() != seenRx)
                         { seenList = rx.stationListVersion(); seenFailed = rx.failedReceiverCount(); seenRx = rx.getReceiverUrl(); stationList.refresh(); }
                         repaint (linkLine); if (rx.webSdrVersion() != seenWeb) { seenWeb = rx.webSdrVersion(); webList.refresh(); } }
        if (isShowing()) { repaint (0, 0, getWidth(), 24); if (view == 0) { smeter.repaint(); for (auto* c : std::initializer_list<juce::Component*> { gain.get(), sq.get(), nr.get(), nb.get(), vol.get(), agc.get(), modes.get(), vfos.get() }) c->repaint(); repaint (pbInfo); repaint (vfoInfo); }
                           if (view == 1) { match.repaint(); matchLog.repaint(); double lo, hi; rx.getMatchRange (lo, hi); rangeBtn->setButtonText ("search range " + khzText (lo) + " - " + khzText (hi)); } if (view == 3 && ++solarTick % 15 == 0) solar.repaint(); }
    }
    Processor& proc;
    WaterfallView waterfall; SMeterView smeter; MatchView match; MatchLogView matchLog; SolarView solar;
    juce::TextEditor freqEd, search;
    std::vector<std::unique_ptr<CutButton>> buttons; std::vector<CutButton*> stepBtns;
    std::unique_ptr<FnChoice> modes, vfos, wfSpeed, dxDb, agc, sortBy, filt;
    std::unique_ptr<FnBar> contrastLo, contrastHi, gain, sq, nr, nb, vol; std::unique_ptr<ParamBar> dryBar;
    std::unique_ptr<ChoiceMenu> hears;
    CutButton *autoLevels = nullptr, *steps = nullptr;
    CutButton *vfoEq = nullptr, *bandBtn = nullptr, *pbW = nullptr, *pbN = nullptr, *pbR = nullptr, *zoomOut = nullptr, *zoomIn = nullptr, *centre = nullptr, *connect = nullptr,
              *notch = nullptr, *mute = nullptr, *rec = nullptr, *memAdd = nullptr, *memDel = nullptr, *memUp = nullptr, *logAdd = nullptr, *logCsv = nullptr,
              *stConnect = nullptr, *stFav = nullptr, *stRefresh = nullptr, *webOpen = nullptr, *webNear = nullptr, *rangeBtn = nullptr;
    TextList memList, logList, stationList, webList; std::vector<int> stationIdx;
    std::vector<Pane> panels; std::vector<std::unique_ptr<juce::Component>> owned; juce::Rectangle<int> pbInfo, vfoInfo, infoBox, statusLine, linkLine;
    int view = 0, sortIndex = 2, filterIndex = 0, solarTick = 0; uint32_t seenList = 0, seenWeb = 0; int seenFailed = 0; juce::String seenRx;
};
} // namespace ns::ui
