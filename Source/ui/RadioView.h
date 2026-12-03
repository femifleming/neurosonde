// Neurosonde — the radio page: a shortwave receiver on the KiwiSDR network, drawn like everything else here (black,
// white, hairlines, mono numbers). Four views, chosen by the small tabs at its top:
//   receiver       the frequency, VFOs, modes, the passband, the S-meter and its plot | the waterfall + spectrum with the
//                  receiver's DX labels and a band-plan strip | the receiver, DSP, memories, logbook, recording
//   match          the shortwave engine: the target spectrogram against the radio's, the score over the search range,
//                  each voice, how fast it retunes
//   stations       every public KiwiSDR (search, sort, favourites) | the websdr.org directory (opens in the browser)
//   space weather  the N0NBH solar-terrestrial data in full, the HF / VHF conditions, Kp and the solar wind
#pragma once
#include "Widgets.h"
#include "ScenesView.h"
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

/** grey levels for the band plan (no colour: brightness and hatching tell the services apart) */
inline float allocationGrey (radio::Allocation a)
{
    using A = radio::Allocation;
    switch (a) { case A::Amateur: return 0.85f; case A::Broadcast: return 0.6f; case A::Time: return 1.0f; case A::Aero: return 0.35f; case A::Maritime: return 0.45f; default: return 0.25f; }
}

//==============================================================================
/** the waterfall + spectrum: click to tune, drag the passband edges, wheel to zoom, the DX labels and the band plan */
class WaterfallView : public juce::Component
{
public:
    explicit WaterfallView (Processor& p) : proc (p) { setOpaque (true); }
    void paint (juce::Graphics& g) override
    {
        auto& rx = proc.radioRx();
        g.fillAll (juce::Colours::black);
        const auto v = rx.getWaterfallView();
        auto r = getLocalBounds();
        auto scale = r.removeFromTop (18), labels = r.removeFromTop (34), spec = r.removeFromTop (90), plan = r.removeFromBottom (14);
        auto wf = r;
        const double lo = v.startKHz, span = std::max (1e-3, v.spanKHz);
        auto X = [&] (double kHz) { return (float) ((kHz - lo) / span * getWidth()); };
        // the waterfall: newest row at the top, grey levels between min and max dB
        const int64_t written = rx.waterfallRowsWritten();
        if (rx.waterfallEpoch() != epoch) { epoch = rx.waterfallEpoch(); img = {}; }     // the rows' source changed (match mode's range view <-> the receiver's own)
        if (img.getWidth() != std::max (1, wf.getWidth()) || img.getHeight() != std::max (1, wf.getHeight())) { img = juce::Image (juce::Image::RGB, std::max (1, wf.getWidth()), std::max (1, wf.getHeight()), true); lastRow = std::max<int64_t> (0, written - img.getHeight()); }   // (draw the history already received)
        if (written > lastRow)
        {
            const int add = (int) std::min<int64_t> (written - lastRow, img.getHeight());
            img.moveImageSection (0, add, 0, 0, img.getWidth(), img.getHeight() - add);
            radio::WaterfallRow row;
            for (int k = 0; k < add; ++k)
            {
                if (! rx.waterfallRow (written - 1 - k, row)) continue;
                const float mn = v.minDb, mx = v.maxDb;
                for (int x = 0; x < img.getWidth(); ++x)
                {
                    // the row's own position may differ from the view (zoom just changed): map by frequency
                    const double kHz = lo + (x + 0.5) / img.getWidth() * span;
                    const double u = (kHz - row.startKHz) / row.spanKHz;
                    float db = -200;
                    if (u >= 0 && u < 1) db = radio::WaterfallRow::dbOf (row.bins[(size_t) std::min (1023, (int) (u * 1024))]);
                    const float t = juce::jlimit (0.0f, 1.0f, (db - mn) / std::max (1.0f, mx - mn));
                    const auto c = (juce::uint8) (255 * std::pow (t, 1.3f));
                    img.setPixelAt (x, add - 1 - k, juce::Colour (c, c, c));
                }
            }
            lastRow = written;
        }
        g.drawImageAt (img, wf.getX(), wf.getY());
        // the spectrum: average (solid) and peak (dotted)
        {
            float avg[1024], pk[1024]; double s0 = 0, sp = 0; rx.spectrum (avg, pk, s0, sp);
            juce::Path pa, pp; bool started = false;
            auto Y = [&] (float db) { return spec.getBottom() - 4 - (spec.getHeight() - 8) * juce::jlimit (0.0f, 1.0f, (db - v.minDb) / std::max (1.0f, v.maxDb - v.minDb)); };
            for (int i = 0; i < 1024; ++i)
            {
                const double kHz = s0 + (i + 0.5) / 1024 * sp; const float x = X (kHz);
                if (x < 0 || x > getWidth()) continue;
                if (! started) { pa.startNewSubPath (x, Y (avg[i])); pp.startNewSubPath (x, Y (pk[i])); started = true; } else { pa.lineTo (x, Y (avg[i])); pp.lineTo (x, Y (pk[i])); }
            }
            g.setColour (juce::Colours::white.withAlpha (0.1f)); g.drawRect (spec, 1);
            g.setColour (juce::Colours::white.withAlpha (0.35f)); { juce::Path d; const float da[] = { 1, 3 }; dashedStroke (juce::PathStrokeType (1), d, pp, da, 2); g.fillPath (d); }
            g.setColour (juce::Colours::white.withAlpha (0.9f)); g.strokePath (pa, juce::PathStrokeType (1));
        }
        // the frequency scale
        {
            g.setColour (C::muted); g.setFont (mono (9));
            const double steps[] = { 0.1, 0.5, 1, 5, 10, 50, 100, 500, 1000, 5000 };
            double st = 1000; for (double s : steps) if (span / s <= 12) { st = s; break; }
            for (double f = std::ceil (lo / st) * st; f <= lo + span; f += st)
            {
                const float x = X (f); g.setColour (juce::Colours::white.withAlpha (0.4f)); g.fillRect (x, (float) scale.getBottom() - 5, 1.0f, 5.0f);
                g.setColour (C::text2); g.drawText (juce::String (f, st < 1 ? 1 : 0), juce::Rectangle<float> (x + 2, (float) scale.getY(), 60, 12), juce::Justification::centredLeft);
            }
        }
        // the DX labels (the receiver's own list, EiBi or the community's), staggered over two rows
        {
            const auto dx = rx.dxLabels(); g.setFont (mono (9)); int lane = 0; float lastX[2] = { -1e9f, -1e9f };
            for (auto& d : dx)
            {
                const float x = X (d.kHz); if (x < 0 || x > getWidth()) continue;
                const juce::String t = juce::String::fromUTF8 (d.ident.c_str());
                const float w = textWidth (mono (9), t) + 6;
                lane = x > lastX[0] ? 0 : x > lastX[1] ? 1 : -1; if (lane < 0) continue;
                lastX[lane] = x + w;
                const float y = (float) labels.getY() + 2 + lane * 15;
                g.setColour (juce::Colours::white.withAlpha (0.25f)); g.fillRect (x, y + 12, 1.0f, (float) labels.getBottom() - y - 12);
                g.setColour (C::text2); g.drawText (t, juce::Rectangle<float> (x + 2, y, w, 12), juce::Justification::centredLeft);
            }
        }
        // the band plan strip
        for (int i : radio::Radio::bandPlanSegments (lo, lo + span))
        {
            const auto& b = radio::bandPlan()[(size_t) i];
            const float x0 = std::max (0.0f, X (b.loKHz)), x1 = std::min ((float) getWidth(), X (b.hiKHz));
            g.setColour (juce::Colours::white.withAlpha (0.15f + 0.6f * allocationGrey (b.kind) * 0.6f)); g.fillRect (x0, (float) plan.getY() + 2, std::max (1.0f, x1 - x0), 4.0f);
            if (x1 - x0 > 40) { g.setColour (C::muted); g.setFont (mono (8.5f)); g.drawText (b.label, juce::Rectangle<float> (x0 + 2, (float) plan.getY() + 5, x1 - x0 - 4, 9), juce::Justification::centredLeft, true); }
        }
        // match mode: every voice where it is tuned, numbered, its passband shaded
        if (rx.isMatchMode())
        {
            const auto vt = rx.voiceTunings();
            g.setFont (mono (9));
            for (int k = 1; k < 4; ++k)
            {
                const auto& t = vt[(size_t) k]; if (! t.active) continue;
                const float xf = X (t.kHz), xa = X (t.kHz + t.pb.lo / 1000.0), xb = X (t.kHz + t.pb.hi / 1000.0);
                if (xb < 0 || xa > getWidth()) continue;
                g.setColour (juce::Colours::white.withAlpha (0.08f)); g.fillRect (std::min (xa, xb), (float) spec.getY(), std::max (1.0f, std::abs (xb - xa)), (float) spec.getHeight());
                g.setColour (juce::Colours::white.withAlpha (0.7f)); g.fillRect (xf - 0.5f, (float) spec.getY(), 1.0f, (float) (getHeight() - spec.getY()));
                g.drawText (juce::String (k + 1), juce::Rectangle<float> (xf + 2, (float) spec.getY() + 2, 12, 10), juce::Justification::centredLeft);
            }
            g.setColour (juce::Colours::white); g.drawText ("1", juce::Rectangle<float> (X (rx.getFrequency()) + 2, (float) spec.getY() + 2, 12, 10), juce::Justification::centredLeft);
        }
        // the tuned frequency and its passband (brackets), the second VFO (dashed)
        {
            const double f = rx.getFrequency(); const auto pb = rx.getPassband();
            const float xf = X (f), xa = X (f + pb.lo / 1000.0), xb = X (f + pb.hi / 1000.0);
            g.setColour (juce::Colours::white.withAlpha (0.12f)); g.fillRect (std::min (xa, xb), (float) spec.getY(), std::abs (xb - xa), (float) spec.getHeight());
            g.setColour (juce::Colours::white); g.fillRect (xf - 0.5f, (float) scale.getY(), 1.5f, (float) getHeight());
            for (float xe : { xa, xb }) { g.fillRect (xe - 0.5f, (float) spec.getY(), 1.0f, (float) spec.getHeight()); }
            const auto other = rx.getVfo (1 - rx.activeVfo());
            const float xo = X (other.kHz);
            if (xo >= 0 && xo <= getWidth()) for (float y = (float) spec.getY(); y < getHeight(); y += 6) { g.setColour (juce::Colours::white.withAlpha (0.5f)); g.fillRect (xo, y, 1.0f, 3.0f); }
        }
        if (hoverX >= 0) { g.setColour (C::text); g.setFont (mono (10)); g.drawText (khzText (lo + hoverX / getWidth() * span) + " khz", juce::Rectangle<float> (std::min ((float) getWidth() - 90, hoverX + 6), (float) spec.getY() + 2, 86, 12), juce::Justification::centredLeft); }
        g.setColour (C::muted); g.setFont (mono (9));
        g.drawText (rx.waterfallShowsMatch() ? "match mode scans " + khzText (lo) + " - " + khzText (lo + span) + " khz with this waterfall: the whole range, each part as last seen; 1-4 the voices"
                                             : juce::String (rx.waterfallStatus()), getLocalBounds().removeFromBottom (28).removeFromTop (12).reduced (4, 0), juce::Justification::centredRight);
        // the link, over the waterfall, whenever it is not simply playing: connecting (and for how long), no audio
        // yet, moving on from a receiver that does not work (and why), nothing left to try
        if (rx.isEnabled())
        {
            const auto lr = rx.linkReport();
            if (lr.phase != radio::Radio::LinkReport::Playing || lr.problem || lr.moved.isNotEmpty())
            {
                juce::StringArray lines;
                if (lr.moved.isNotEmpty()) lines.add (lr.moved);
                lines.add (lr.text);
                const auto f = mono (11);
                float w = 0; for (auto& t : lines) w = std::max (w, textWidth (f, t));
                auto box = juce::Rectangle<float> ((float) wf.getX() + 8, (float) wf.getY() + 8, std::min ((float) getWidth() - 16, w + 20), 10.0f + 16.0f * lines.size() + 5.0f);
                g.setColour (juce::Colours::black.withAlpha (0.88f)); g.fillRect (box);
                g.setColour (juce::Colours::white.withAlpha (lr.problem ? 0.9f : 0.4f)); g.drawRect (box, 1.0f);
                g.setFont (f);
                auto tr = box.reduced (10, 5);
                for (int i = 0; i < lines.size(); ++i) { g.setColour (i == lines.size() - 1 ? juce::Colours::white : C::text2); g.drawText (lines[i], tr.removeFromTop (16), juce::Justification::centredLeft, true); }
                // how far into the wait before another receiver is tried
                if (lr.phase == radio::Radio::LinkReport::Connecting || lr.phase == radio::Radio::LinkReport::NoAudio)
                {
                    const float t = juce::jlimit (0.0f, 1.0f, lr.seconds * 1000.0f / (float) radio::Radio::kGiveUpMs);
                    g.setColour (juce::Colours::white); g.fillRect (box.getX(), box.getBottom() - 2, box.getWidth() * t, 2.0f);
                }
            }
        }
    }
    void mouseMove (const juce::MouseEvent& e) override { hoverX = e.position.x; repaint(); }
    void mouseExit (const juce::MouseEvent&) override { hoverX = -1; repaint(); }
    void mouseDown (const juce::MouseEvent& e) override
    {
        auto& rx = proc.radioRx(); const auto v = rx.getWaterfallView();
        const double kHz = v.startKHz + e.position.x / getWidth() * v.spanKHz;
        const auto pb = rx.getPassband(); const double f = rx.getFrequency();
        const float xa = (float) ((f + pb.lo / 1000.0 - v.startKHz) / v.spanKHz * getWidth()), xb = (float) ((f + pb.hi / 1000.0 - v.startKHz) / v.spanKHz * getWidth());
        edge = std::abs (e.position.x - xa) < 5 ? 0 : std::abs (e.position.x - xb) < 5 ? 1 : -1;
        if (edge < 0) rx.setFrequency (std::round (kHz * 100) / 100);
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        auto& rx = proc.radioRx(); const auto v = rx.getWaterfallView();
        const double kHz = v.startKHz + e.position.x / getWidth() * v.spanKHz;
        if (edge >= 0) { auto pb = rx.getPassband(); const float hz = (float) ((kHz - rx.getFrequency()) * 1000); if (edge == 0) pb.lo = std::min (hz, pb.hi - 50); else pb.hi = std::max (hz, pb.lo + 50); rx.setPassband (pb.lo, pb.hi); }
        else rx.setFrequency (std::round (kHz * 100) / 100);
        hoverX = e.position.x;
    }
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        auto& rx = proc.radioRx(); const auto v = rx.getWaterfallView();
        const double kHz = v.startKHz + e.position.x / getWidth() * v.spanKHz;
        rx.setWaterfallZoom (v.zoom + (w.deltaY > 0 ? 1 : -1)); rx.setWaterfallCentre (kHz);
    }
private:
    Processor& proc; juce::Image img; int64_t lastRow = 0; float hoverX = -1; int edge = -1; uint32_t epoch = 0;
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
/** match mode: the two spectrograms side by side, the score over the RF range, the voices */
class MatchView : public juce::Component
{
public:
    explicit MatchView (Processor& p) : proc (p) {}
    void paint (juce::Graphics& g) override
    {
        proc.radioRx().getMatchView (v);
        auto r = getLocalBounds();
        auto head = r.removeFromTop (16);
        g.setFont (mono (9.5f)); g.setColour (C::text2);
        g.drawText (juce::String (proc.matchWanted() ? "match mode on" : "match mode off: choose the shortwave engine on a layer") + "   voices " + juce::String (v.voiceCount)
                    + "   fit error " + juce::String ((int) (v.fitError * 100)) + "%   atlas " + juce::String ((int) (v.atlasCoverage * 100)) + "% of the range seen   retunes local "
                    + juce::String (v.localRetunes) + " / server " + juce::String (v.serverRetunes) + "   retune heard after " + juce::String (juce::roundToInt (v.retuneLatencyMs)) + " ms   buffer " + juce::String (juce::roundToInt (v.bufferMs)) + " ms",
                    head, juce::Justification::centredLeft, true);
        r.removeFromTop (6);
        auto curveR = r.removeFromBottom (120); r.removeFromBottom (8);
        auto voicesR = r.removeFromRight (250); r.removeFromRight (10);
        const int w = (r.getWidth() - 10) / 2;
        auto a = r.removeFromLeft (w); r.removeFromLeft (10); auto b = r;
        spectrogram (g, a, v.inputHistory, v.target, "what it searches for (" + juce::String (juce::roundToInt (proc.apvts.getRawParameterValue ("swtarget")->load() * 100)) + "% the network's spectrum)", imgA);
        spectrogram (g, b, v.radioHistory, v.radio, "what the radios make", imgB);
        // the score curve over the RF search range, the candidates, the chosen one
        {
            g.setColour (juce::Colours::white.withAlpha (0.1f)); g.drawRect (curveR, 1);
            g.setFont (mono (9)); g.setColour (C::muted);
            g.drawText ("match score over " + khzText (v.curveLoKHz) + " - " + khzText (v.curveHiKHz) + " khz", curveR.reduced (4, 2), juce::Justification::topLeft);
            if (! v.curve.empty())
            {
                juce::Path p; auto cr = curveR.toFloat().reduced (4, 14);
                for (size_t i = 0; i < v.curve.size(); ++i)
                {
                    const float x = cr.getX() + cr.getWidth() * (float) i / (float) (v.curve.size() - 1), y = cr.getBottom() - cr.getHeight() * juce::jlimit (0.0f, 1.0f, v.curve[i]);
                    if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
                }
                g.setColour (juce::Colours::white.withAlpha (0.8f)); g.strokePath (p, juce::PathStrokeType (1));
                auto Xk = [&] (double kHz) { return cr.getX() + cr.getWidth() * (float) ((kHz - v.curveLoKHz) / std::max (1e-6, v.curveHiKHz - v.curveLoKHz)); };
                for (auto& c : v.candidates) { const float x = Xk (c.dialKHz); g.setColour (juce::Colours::white.withAlpha (0.5f)); g.drawRect (x - 2, cr.getBottom() - cr.getHeight() * c.score - 2, 4.0f, 4.0f); }
                for (int k = 0; k < v.voiceCount; ++k)
                {
                    const auto& vc = v.voices[(size_t) k]; if (! vc.active) continue;
                    const float x = Xk (vc.chosen.dialKHz);
                    g.setColour (juce::Colours::white); g.fillRect (x - 0.5f, cr.getY(), 1.5f, cr.getHeight());
                    g.setFont (mono (9)); g.drawText (juce::String (k + 1), juce::Rectangle<float> (x + 2, cr.getY(), 12, 10), juce::Justification::centredLeft);
                }
            }
        }
        // the voices
        {
            g.setFont (mono (9.5f));
            for (int k = 0; k < 4; ++k)
            {
                auto row = voicesR.removeFromTop (voicesR.getHeight() / (4 - k));
                const auto& vc = v.voices[(size_t) k];
                g.setColour (juce::Colours::white.withAlpha (0.1f)); g.drawRect (row.reduced (0, 2), 1);
                auto t = row.reduced (6, 6);
                g.setColour (k < v.voiceCount ? C::text : C::muted);
                static const char* sides[] = { "usb", "lsb", "am" };
                g.drawText ("voice " + juce::String (k + 1) + (k < v.voiceCount ? "" : "  (off)"), t.removeFromTop (13), juce::Justification::centredLeft);
                if (k >= v.voiceCount) continue;
                g.setColour (C::text2);
                g.drawText (khzText (vc.chosen.dialKHz) + " khz " + sides[std::clamp ((int) vc.chosen.side, 0, 2)] + "   score " + juce::String (std::min (1.0f, vc.chosen.score), 2) + (vc.chosen.live ? "   live" : "   atlas"), t.removeFromTop (13), juce::Justification::centredLeft, true);
                g.drawText ("gain " + juce::String (10 * std::log10 (vc.gain + 1e-9f), 1) + " db", t.removeFromTop (13), juce::Justification::centredLeft);
                g.setColour (C::muted); g.drawText (juce::String::fromUTF8 (vc.status.c_str()), t.removeFromTop (13), juce::Justification::centredLeft, true);
                // its shaped spectrum
                if (! vc.shaped.empty())
                {
                    juce::Path p; auto sr2 = t.toFloat();
                    for (size_t i = 0; i < vc.shaped.size(); ++i) { const float x = sr2.getX() + sr2.getWidth() * i / (float) vc.shaped.size(), y = sr2.getBottom() - sr2.getHeight() * juce::jlimit (0.0f, 1.0f, (vc.shaped[i] + 120) / 100); if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y); }
                    g.setColour (juce::Colours::white.withAlpha (0.7f)); g.strokePath (p, juce::PathStrokeType (1));
                }
            }
        }
    }
private:
    void spectrogram (juce::Graphics& g, juce::Rectangle<int> r, const std::vector<float>& hist, const std::vector<float>& now, const juce::String& title, juce::Image& img)
    {
        g.setColour (juce::Colours::white.withAlpha (0.1f)); g.drawRect (r, 1);
        g.setFont (mono (9.5f)); g.setColour (C::text2); g.drawText (title, r.removeFromTop (14).reduced (4, 0), juce::Justification::centredLeft, true);
        auto line = r.removeFromTop (70);
        const int cells = radio::match::kAudioCells, rows = radio::match::kHistory;
        if ((int) hist.size() >= cells * rows)
        {
            if (! img.isValid()) img = juce::Image (juce::Image::RGB, cells, rows, true);
            for (int y = 0; y < rows; ++y) for (int x = 0; x < cells; ++x)
            {
                const float db = hist[(size_t) ((rows - 1 - y) * cells + x)];
                const float t = juce::jlimit (0.0f, 1.0f, (db + 110) / 90.0f); const auto c = (juce::uint8) (255 * std::pow (t, 1.4f));
                img.setPixelAt (x, y, juce::Colour (c, c, c));
            }
            g.drawImage (img, r.toFloat().reduced (1), juce::RectanglePlacement::stretchToFit);
        }
        if ((int) now.size() >= cells)
        {
            juce::Path p; auto lr = line.toFloat().reduced (2, 4);
            for (int i = 0; i < cells; ++i) { const float x = lr.getX() + lr.getWidth() * i / (float) (cells - 1), y = lr.getBottom() - lr.getHeight() * juce::jlimit (0.0f, 1.0f, (now[(size_t) i] + 110) / 90.0f); if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y); }
            g.setColour (juce::Colours::white); g.strokePath (p, juce::PathStrokeType (1));
        }
        g.setFont (mono (8.5f)); g.setColour (C::muted);
        for (int k = 0; k <= 6; ++k) g.drawText (juce::String (k) + "k", juce::Rectangle<float> (line.getX() + line.getWidth() * k / 6.0f - 8, (float) line.getBottom() - 10, 16, 9), juce::Justification::centred);
    }
    Processor& proc; radio::match::TunerView v; juce::Image imgA, imgB;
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
    explicit RadioView (Processor& p) : proc (p), waterfall (p), smeter (p), match (p), solar (p)
    {
        auto& rx = proc.radioRx();
        for (auto* c : std::initializer_list<juce::Component*> { &waterfall, &smeter, &match, &solar }) addChildComponent (c);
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
        zoomOut = mk ("zoom -", [this] { auto& r2 = proc.radioRx(); r2.setWaterfallZoom (r2.getWaterfallView().zoom - 1); });
        zoomIn = mk ("zoom +", [this] { auto& r2 = proc.radioRx(); r2.setWaterfallZoom (r2.getWaterfallView().zoom + 1); r2.setWaterfallCentre (r2.getFrequency()); });
        centre = mk ("centre", [this] { proc.radioRx().setWaterfallCentre (proc.radioRx().getFrequency()); });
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
            for (int i = 0; i < (int) bp.size(); ++i) if (bp[(size_t) i].hiKHz > bp[(size_t) i].loKHz) m.addItem (i + 1, juce::String (bp[(size_t) i].name) + "   " + khzText (bp[(size_t) i].loKHz) + " - " + khzText (bp[(size_t) i].hiKHz));
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (rangeBtn), [this] (int r) { if (r > 0) proc.radioRx().setMatchRangeToBand (r - 1); });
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
        addM (std::make_unique<ParamBar> (P ("swfollow"), "follow speed"));
        addM (std::make_unique<ParamBar> (P ("swjump"), "lowest score to move"));   // (what it is: the score a place needs before a voice moves there)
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
        show ({ &waterfall, &smeter, &freqEd, modes.get(), vfos.get(), vfoEq, bandBtn, pbW, pbN, pbR, zoomOut, zoomIn, centre, wfSpeed.get(), dxDb.get(), contrastLo.get(), contrastHi.get(),
                agc.get(), gain.get(), sq.get(), nr.get(), nb.get(), vol.get(), dryBar.get(), notch, mute, rec, &memList, memAdd, memDel, memUp, &logList, logAdd, logCsv }, rcv);
        for (auto* b : stepBtns) b->setVisible (rcv);
        show ({ &match, rangeBtn }, mt); for (auto* c : matchControls) c->setVisible (mt);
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
            { auto row = ctl.withTrimmedTop (2); contrastLo->setBounds (row.removeFromLeft (row.getWidth() / 2 - 6)); row.removeFromLeft (12); contrastHi->setBounds (row); }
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
        if (isShowing()) { repaint (0, 0, getWidth(), 24); if (view == 0) { waterfall.repaint(); smeter.repaint(); for (auto* c : std::initializer_list<juce::Component*> { gain.get(), sq.get(), nr.get(), nb.get(), vol.get(), agc.get(), modes.get(), vfos.get() }) c->repaint(); repaint (pbInfo); repaint (vfoInfo); }
                           if (view == 1) match.repaint(); if (view == 3 && ++solarTick % 15 == 0) solar.repaint(); }
    }
    Processor& proc;
    WaterfallView waterfall; SMeterView smeter; MatchView match; SolarView solar;
    juce::TextEditor freqEd, search;
    std::vector<std::unique_ptr<CutButton>> buttons; std::vector<CutButton*> stepBtns;
    std::unique_ptr<FnChoice> modes, vfos, wfSpeed, dxDb, agc, sortBy, filt;
    std::unique_ptr<FnBar> contrastLo, contrastHi, gain, sq, nr, nb, vol; std::unique_ptr<ParamBar> dryBar;
    std::unique_ptr<ChoiceMenu> hears;
    CutButton *vfoEq = nullptr, *bandBtn = nullptr, *pbW = nullptr, *pbN = nullptr, *pbR = nullptr, *zoomOut = nullptr, *zoomIn = nullptr, *centre = nullptr, *connect = nullptr,
              *notch = nullptr, *mute = nullptr, *rec = nullptr, *memAdd = nullptr, *memDel = nullptr, *memUp = nullptr, *logAdd = nullptr, *logCsv = nullptr,
              *stConnect = nullptr, *stFav = nullptr, *stRefresh = nullptr, *webOpen = nullptr, *webNear = nullptr, *rangeBtn = nullptr;
    TextList memList, logList, stationList, webList; std::vector<int> stationIdx;
    std::vector<Pane> panels; std::vector<std::unique_ptr<juce::Component>> owned; juce::Rectangle<int> pbInfo, vfoInfo, infoBox, statusLine, linkLine;
    int view = 0, sortIndex = 2, filterIndex = 0, solarTick = 0; uint32_t seenList = 0, seenWeb = 0; int seenFailed = 0; juce::String seenRx;
};
} // namespace ns::ui
