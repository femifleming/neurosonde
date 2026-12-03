#include "Editor.h"

namespace ns
{
using namespace ns::ui;
static const char* kPageNames[] = { "constellation", "network", "synthesis", "notes", "corpus", "space", "lab", "gain", "timeline", "radio", "weather" };

static juce::String noteName (float hz)
{
    if (hz <= 0) return "--";
    static const char* n[] = { "c", "c#", "d", "d#", "e", "f", "f#", "g", "g#", "a", "a#", "b" };
    const int m = (int) std::lround (69 + 12 * std::log2 (hz / 440.0f));
    return juce::String (n[(m % 12 + 12) % 12]) + juce::String (m / 12 - 1);
}

// ---- layers: engine selector + level / character -----------------------------------------------------------------
struct EngineSelect : juce::Component, private juce::AudioProcessorParameter::Listener, private juce::AsyncUpdater
{
    EngineSelect (juce::RangedAudioParameter& p, int layer) : param (p), k (layer) { param.addListener (this); setRepaintsOnMouseActivity (true); }
    ~EngineSelect() override { param.removeListener (this); }
    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();
        g.setColour (juce::Colours::white.withAlpha (isMouseOver() ? 0.08f : 0.0f)); g.fillRect (r);
        g.setColour (juce::Colours::white.withAlpha (0.18f)); g.drawRect (r, 1.0f);
        const int m = (int) std::lround (param.getValue() * ((int) Mode::Count - 1));
        g.setColour (C::text); g.setFont (mono (11)); g.drawText (juce::String (modeName (m)), r.reduced (6, 1).removeFromTop (r.getHeight() * 0.55f), juce::Justification::bottomLeft);
        g.setColour (C::muted); g.setFont (font (9.5f)); g.drawText (juce::String::fromUTF8 (modeLineage (m)).toLowerCase(), r.reduced (6, 1).removeFromBottom (r.getHeight() * 0.45f), juce::Justification::topLeft, true);
        // morph weight
        g.setColour (juce::Colours::white.withAlpha (0.15f)); g.fillRect (r.getRight() - 5, r.getY() + 3, 2.0f, r.getHeight() - 6);
        g.setColour (C::accent); const float h = (r.getHeight() - 6) * weight; g.fillRect (r.getRight() - 5, r.getBottom() - 3 - h, 2.0f, h);
    }
    void mouseDown (const juce::MouseEvent&) override
    {
        // (1.3: 34 engines, grouped by family; the item ids are still the engine indices + 1)
        juce::PopupMenu menu;
        const int cur = (int) std::lround (param.getValue() * ((int) Mode::Count - 1));
        struct Family { const char* name; std::initializer_list<Mode> modes; };
        static const Family fams[] = {
            { "spectral and additive", { Mode::Harmonic, Mode::Phantom, Mode::Partials, Mode::Table, Mode::Scanned, Mode::Dictionary, Mode::EarTones } },
            { "physical models", { Mode::Strings, Mode::Voice, Mode::Tract, Mode::Modal, Mode::Membrane, Mode::Bowed, Mode::Reed, Mode::Flute, Mode::Resonators } },
            { "microsound and granular", { Mode::Grains, Mode::Mosaic, Mode::Tape, Mode::Psola, Mode::Pulsar, Mode::Fof, Mode::Glissons, Mode::Trainlets,
                                           Mode::Grainlets, Mode::Swarm } },
            { "stochastic, chaotic, modulation", { Mode::Gendy, Mode::Lorenz, Mode::Chua, Mode::Rossler, Mode::FM } },
            { "the live input, transformed", { Mode::Wavesets, Mode::ReverseQuell, Mode::Shortwave } } };
        for (auto& f : fams)
        {
            menu.addSectionHeader (f.name);
            for (Mode md : f.modes)
            { const int m = (int) md; menu.addItem (m + 1, juce::String (modeName (m)) + juce::String::fromUTF8 ("   ·   ") + juce::String::fromUTF8 (modeLineage (m)), true, m == cur); }
        }
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this), [this] (int r)
        {
            if (r <= 0) return;
            param.beginChangeGesture(); param.setValueNotifyingHost ((float) (r - 1) / ((int) Mode::Count - 1)); param.endChangeGesture();
        });
    }
    void parameterValueChanged (int, float) override { triggerAsyncUpdate(); }
    void parameterGestureChanged (int, bool) override {}
    void handleAsyncUpdate() override { repaint(); }
    juce::RangedAudioParameter& param; int k; float weight = 0;
};

struct Editor::LayerRow : juce::Component
{
    LayerRow (Processor& p, int layer)
        : on (*p.apvts.getParameter (Processor::lid (layer, "on")), juce::String (layer + 1)),
          sel (*p.apvts.getParameter (Processor::lid (layer, "mode")), layer),
          level (*p.apvts.getParameter (Processor::lid (layer, "level")), "level"),
          character (*p.apvts.getParameter (Processor::lid (layer, "char")), "character", C::star)
    { addAndMakeVisible (on); addAndMakeVisible (sel); addAndMakeVisible (level); addAndMakeVisible (character); }
    void resized() override
    {
        auto r = getLocalBounds(); auto top = r.removeFromTop (28);
        on.setBounds (top.removeFromLeft (30).reduced (0, 3)); top.removeFromLeft (5); sel.setBounds (top);
        r.removeFromTop (2);
        level.setBounds (r.removeFromLeft (r.getWidth() / 2).reduced (0, 0)); character.setBounds (r);
    }
    ParamToggle on; EngineSelect sel; ParamBar level, character;
};

// ---- probe scan results: the nearest remembered moments ------------------------------------------------------------
struct Editor::ScanList : juce::Component
{
    explicit ScanList (Processor& p) : proc (p) {}
    void paint (juce::Graphics& g) override
    {
        const auto t = proc.instance().telemetry();
        auto r = getLocalBounds();
        const int c1 = 44, c2 = 128, c3 = 168;   // signal | moment | note | db
        auto head = r.removeFromTop (16);
        g.setFont (mono (9.5f)); g.setColour (C::muted);
        g.drawText ("signal", head.withWidth (c1), juce::Justification::centredLeft);
        g.drawText ("moment", head.withTrimmedLeft (c1).withWidth (c2 - c1), juce::Justification::centredLeft);
        g.drawText ("note", head.withTrimmedLeft (c2).withWidth (c3 - c2), juce::Justification::centredLeft);
        g.drawText ("db", head.withTrimmedLeft (c3), juce::Justification::centredLeft);
        g.setColour (juce::Colours::white.withAlpha (0.12f));
        for (int x : { c1 - 4, c2 - 4, c3 - 4 }) g.fillRect (x, head.getY(), 1, getHeight() - 16);
        g.fillRect (0, head.getBottom(), getWidth(), 1);
        for (int i = 0; i < t.nHits; ++i)
        {
            auto row = r.removeFromTop (15);
            const auto& h = t.hits[(size_t) i];
            const float s = juce::jlimit (0.0f, 1.0f, h.strength);
            if (i == 0) { g.setColour (juce::Colours::white.withAlpha (0.10f)); g.fillRect (row); g.setColour (juce::Colours::white); g.fillRect (row.getX(), row.getY(), 2, row.getHeight()); }
            g.setFont (mono (10));
            g.setColour (signalColour (s)); g.drawText (juce::String ((int) (s * 100)).paddedLeft (' ', 3) + "%", row.withWidth (c1).withTrimmedLeft (4), juce::Justification::centredLeft);
            g.setColour (i == 0 ? C::text : C::text2);
            g.drawText (juce::String::toHexString (h.unit).paddedLeft ('0', 4), row.withTrimmedLeft (c1).withWidth (c2 - c1), juce::Justification::centredLeft);
            g.drawText (noteName (h.f0), row.withTrimmedLeft (c2).withWidth (c3 - c2), juce::Justification::centredLeft);
            g.drawText (juce::String ((int) h.loud), row.withTrimmedLeft (c3), juce::Justification::centredLeft);
        }
        if (t.nHits == 0) { g.setColour (C::muted); g.setFont (font (10.5f)); g.drawText ("no signatures. play, or feed files", r.reduced (2), juce::Justification::topLeft, true); }
        g.setColour (C::muted); g.setFont (mono (9.5f));
        g.drawText (juce::String (t.corpusUnits) + " moments in memory", getLocalBounds().removeFromBottom (12), juce::Justification::centredLeft);
    }
    Processor& proc;
};

// ---- the latent space, live: where the input is (amber) and where the sound is (cyan) ------------------------------
struct LatentView : juce::Component
{
    explicit LatentView (Processor& p) : proc (p) {}
    void paint (juce::Graphics& g) override
    {
        const auto t = proc.instance().telemetry();
        auto r = getLocalBounds().toFloat();
        auto meters = r.removeFromBottom (30);
        const float rh = juce::jmin (13.0f, r.getHeight() / kZ);
        for (int j = 0; j < kZ; ++j)
        {
            auto row = r.removeFromTop (rh);
            g.setFont (mono (9.5f)); g.setColour (C::muted);
            g.drawText ("z" + juce::String (j + 1).paddedLeft ('0', 2), row.withWidth (26), juce::Justification::centredLeft);
            const float v = t.z[j];
            g.setColour (C::text); g.drawText ((v >= 0 ? "+" : "") + juce::String (v, 3), row.withTrimmedLeft (28).withWidth (50), juce::Justification::centredLeft);
            // 8-bit pattern of the value
            const int q = juce::jlimit (0, 255, (int) ((v + 4.0f) / 8.0f * 255.0f));
            for (int b = 0; b < 8; ++b)
            {
                const bool on = (q >> (7 - b)) & 1;
                juce::Rectangle<float> cell (row.getX() + 82 + b * 8.0f, row.getY() + 2, 6, rh - 4);
                g.setColour (on ? juce::Colours::white : juce::Colours::white.withAlpha (0.10f)); g.fillRect (cell);
            }
            // a mini ruler: where the input is (red) vs the sound (white)
            auto ru = row.withTrimmedLeft (154).reduced (0, rh * 0.3f);
            g.setColour (juce::Colours::white.withAlpha (0.14f)); g.fillRect (ru.getX(), ru.getCentreY(), ru.getWidth(), 1.0f);
            auto xAt = [&] (float x) { return ru.getX() + ru.getWidth() * juce::jlimit (0.0f, 1.0f, (x + 3) / 6); };
            g.setColour (C::red); g.fillRect (xAt (t.zIn[j]) - 0.5f, ru.getY(), 1.5f, ru.getHeight());
            g.setColour (juce::Colours::white); g.fillRect (xAt (v) - 0.5f, ru.getY() - 1, 1.5f, ru.getHeight() + 2);
        }
        auto line = [&] (juce::Rectangle<float> m, const juce::String& k, float v, Colour c)
        {
            g.setFont (mono (9.5f)); g.setColour (C::muted); g.drawText (k, m.withWidth (60), juce::Justification::centredLeft);
            g.setColour (C::text); g.drawText (juce::String ((int) (v * 100)) + "%", m.removeFromRight (36), juce::Justification::centredRight);
            ruler (g, m.withTrimmedLeft (60).reduced (0, 3), 3, juce::Colours::white.withAlpha (0.15f));
            g.setColour (c); g.fillRect (m.getX() + 60, m.getCentreY() - 1, (m.getWidth() - 60) * juce::jlimit (0.0f, 1.0f, v), 2.0f);
        };
        line (meters.removeFromTop (15), "presence", t.presence, juce::Colours::white);
        line (meters, "surprise", t.surprise, C::red);
    }
    Processor& proc;
};

// ---- (1.3 ecology) the balance of the autonomous ecology: learned | imagined | live, one bar in three parts ---------------
/** Three parameters (each 0..1, used normalised) drawn as one bar: learned (solid), imagined (hatched), live (hollow).
    Drag a divider to move the share between its neighbours; double-click resets. Under the bar, while autonomous, the
    shares as they play (in silence the live share is handed to the other two). */
struct BalanceBar : juce::Component, private juce::Timer
{
    explicit BalanceBar (Processor& p) : proc (p)
    {
        for (int k = 0; k < 3; ++k) prm[k] = proc.apvts.getParameter (ids[k]);
        setRepaintsOnMouseActivity (true); startTimerHz (10);
    }
    void timerCallback() override { repaint(); }
    std::array<float, 3> shares() const
    {
        std::array<float, 3> w { prm[0]->getValue(), prm[1]->getValue(), prm[2]->getValue() };
        float s = w[0] + w[1] + w[2]; if (s < 1e-4f) { w = { 0, 1, 0 }; s = 1; }
        for (auto& v : w) v /= s;
        return w;
    }
    juce::Rectangle<float> barRect() const { return getLocalBounds().toFloat().reduced (2, 0).withTrimmedTop (14).withHeight (8); }
    void paint (juce::Graphics& g) override
    {
        const auto w = shares(); const auto r = barRect();
        const bool on = proc.apvts.getRawParameterValue ("eco")->load() > 0.5f;
        g.setFont (mono (9.5f));
        const char* nm[3] = { "learned", "imagined", "live" };
        auto top = getLocalBounds().toFloat().reduced (2, 0).withHeight (13);
        float x = r.getX();
        for (int k = 0; k < 3; ++k)
        {
            const float wpx = r.getWidth() * w[(size_t) k];
            auto seg = juce::Rectangle<float> (x, r.getY(), wpx, r.getHeight());
            if (k == 0) { g.setColour (juce::Colours::white.withAlpha (on ? 0.92f : 0.5f)); g.fillRect (seg.reduced (0.5f, 0)); }
            else if (k == 1) { g.setColour (juce::Colours::white.withAlpha (on ? 0.8f : 0.4f)); for (float hx = seg.getX() + 1; hx < seg.getRight() - 0.5f; hx += 3) g.fillRect (hx, seg.getY(), 1.0f, seg.getHeight()); }
            else { g.setColour (juce::Colours::white.withAlpha (on ? 0.8f : 0.4f)); g.drawRect (seg.reduced (0.5f, 0), 1.0f); }
            x += wpx;
        }
        // the dividers
        g.setColour (juce::Colours::white);
        for (float d : { w[0], w[0] + w[1] }) g.fillRect (r.getX() + r.getWidth() * d - 0.5f, r.getY() - 3, 1.5f, r.getHeight() + 6);
        // the labels with their shares, left / centre / right
        const juce::Justification js[3] = { juce::Justification::centredLeft, juce::Justification::centred, juce::Justification::centredRight };
        for (int k = 0; k < 3; ++k)
        {
            g.setColour (isMouseOverOrDragging() ? C::text : C::text2);
            g.drawText (juce::String (nm[k]) + " " + juce::String ((int) std::lround (100 * w[(size_t) k])), top, js[k]);
        }
        // as it plays (autonomous): three ticks under the bar at the shares in effect
        if (on)
        {
            const auto t = proc.instance().telemetry().autoTel;
            if (t.eco)
            {
                const float e[2] = { t.wLearn, t.wLearn + t.wImag };
                g.setColour (juce::Colours::white.withAlpha (0.9f));
                for (float d : e) g.fillEllipse (r.getX() + r.getWidth() * d - 1.25f, r.getBottom() + 2, 2.5f, 2.5f);
            }
        }
    }
    void mouseDown (const juce::MouseEvent& e) override
    {
        const auto w = shares(); const auto r = barRect();
        const float x0 = r.getX() + r.getWidth() * w[0], x1 = r.getX() + r.getWidth() * (w[0] + w[1]);
        drag = std::abs (e.position.x - x0) <= std::abs (e.position.x - x1) ? 0 : 1;
        if (std::abs (x0 - x1) < 2 && e.position.x > x1) drag = 1;
        for (auto* q : prm) q->beginChangeGesture();
        mouseDrag (e);
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        auto w = shares(); const auto r = barRect();
        const float f = juce::jlimit (0.0f, 1.0f, (e.position.x - r.getX()) / juce::jmax (1.0f, r.getWidth()));
        if (drag == 0) { const float d1 = w[0] + w[1]; w[0] = juce::jmin (f, d1); w[1] = d1 - w[0]; }
        else { const float d1 = juce::jmax (f, w[0]); w[1] = d1 - w[0]; w[2] = 1 - d1; }
        for (int k = 0; k < 3; ++k) prm[k]->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, w[(size_t) k]));
    }
    void mouseUp (const juce::MouseEvent&) override { for (auto* q : prm) q->endChangeGesture(); }
    void mouseDoubleClick (const juce::MouseEvent&) override
    { for (auto* q : prm) { q->beginChangeGesture(); q->setValueNotifyingHost (q->getDefaultValue()); q->endChangeGesture(); } }
    Processor& proc; juce::RangedAudioParameter* prm[3] {}; int drag = 0;
    static constexpr const char* ids[3] = { "ecolearn", "ecoimag", "ecolive" };
};

// ---- the network, drawn from its real weights ---------------------------------------------------------------------
struct Editor::NetView : juce::Component
{
    explicit NetView (Processor& p) : proc (p) {}
    void refresh()
    {
        auto& b = proc.brain();
        const Snapshot& S = b.acquireUi();
        auto take = [&] (const Dense& d, Mat& m) { m.in = d.in; m.out = d.out; m.w = d.W.w; };
        take (S.vae.e1, mats[0]); take (S.vae.e2, mats[1]); take (S.vae.eh, mats[2]); take (S.vae.d1, mats[3]); take (S.vae.d2, mats[4]); take (S.vae.dout, mats[5]);
        arch = S.arch; gruH = S.gru.gru.H; esnN = S.esn.N;
        b.releaseUi();
    }
    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();
        auto curves = r.removeFromBottom (150);
        // layers as columns of neurons (sampled), connections coloured by the weights' sign and size; the widths are the
        // brain's own (small / medium / large)
        const int e1 = mats[0].out > 0 ? mats[0].out : 128, e2 = mats[1].out > 0 ? mats[1].out : 64, d1 = mats[3].out > 0 ? mats[3].out : 128, d2 = mats[4].out > 0 ? mats[4].out : 128;
        const juce::String names[] = { "features " + juce::String (kFeat), juce::String (e1) + juce::String::fromUTF8 (" · film"), juce::String (e2), juce::String::fromUTF8 ("μ,σ ") + juce::String (kZ),
                                       "z " + juce::String (kZ), juce::String (d1) + juce::String::fromUTF8 (" · film"), juce::String (d2), "out " + juce::String (kOut) };
        const int sizes[] = { kFeat, e1, e2, 2 * kZ, kZ, d1, d2, kOut };
        const int cols = 8; const float cw = r.getWidth() / cols;
        auto ny = [&] (int col, int i, int shown) { return r.getY() + 26 + (r.getHeight() - 50) * (i + 0.5f) / shown; };
        auto shownN = [] (int n) { return std::min (n, 22); };
        const int mapCol[6][2] = { { 0, 1 }, { 1, 2 }, { 2, 3 }, { 4, 5 }, { 5, 6 }, { 6, 7 } };
        for (int m = 0; m < 6; ++m)
        {
            const auto& M = mats[m]; if (M.w.empty()) continue;
            const int c0 = mapCol[m][0], c1 = mapCol[m][1];
            const int s0 = shownN (sizes[c0]), s1 = shownN (sizes[c1]);
            float mx = 1e-6f; for (float w : M.w) mx = std::max (mx, std::abs (w));
            for (int o = 0; o < s1; ++o)
                for (int i = 0; i < s0; ++i)
                {
                    const int oi = o * M.out / s1, ii = i * M.in / s0;
                    if (oi >= M.out || ii >= M.in) continue;
                    const float w = M.w[(size_t) oi * M.in + ii] / mx;
                    if (std::abs (w) < 0.25f) continue;
                    g.setColour (juce::Colours::white.withAlpha (std::abs (w) * (w > 0 ? 0.42f : 0.16f)));   // positive bright, negative faint
                    g.drawLine (r.getX() + cw * (c0 + 0.5f), ny (c0, i, s0), r.getX() + cw * (c1 + 0.5f), ny (c1, o, s1), 0.7f);
                }
        }
        // reparameterisation: μ,σ → z
        for (int i = 0; i < shownN (kZ); ++i) { g.setColour (C::star.withAlpha (0.5f)); g.drawLine (r.getX() + cw * 3.5f, ny (3, i, shownN (2 * kZ)), r.getX() + cw * 4.5f, ny (4, i, shownN (kZ)), 0.8f); }
        const auto t = proc.instance().telemetry();
        for (int c = 0; c < cols; ++c)
        {
            const int s = shownN (sizes[c]);
            for (int i = 0; i < s; ++i)
            {
                float act = 0.3f;
                if (c == 4) act = juce::jlimit (0.0f, 1.0f, 0.5f + 0.25f * t.z[std::min (kZ - 1, i)]);
                if (c == 0) act = juce::jlimit (0.0f, 1.0f, (t.melIn[std::min (kMel - 1, i * kMel / s)] + 90) / 80);
                if (c == 7) act = juce::jlimit (0.0f, 1.0f, (t.mel[std::min (kMel - 1, i * kMel / s)] + 90) / 80);
                const float x = r.getX() + cw * (c + 0.5f), y = ny (c, i, s);
                g.setColour (C::bg); g.fillRect (x - 3.5f, y - 3.5f, 7.0f, 7.0f);
                if (c == 4) { g.setColour (juce::Colours::white); g.drawRect (x - 3.5f, y - 3.5f, 7.0f, 7.0f, 1.0f); }   // the latent code: hollow squares
                g.setColour (juce::Colours::white.withAlpha (0.25f + 0.75f * act)); g.fillRect (x - 2.0f, y - 2.0f, 4.0f, 4.0f);
            }
            g.setColour (C::muted); g.setFont (caps (9.5f));
            g.drawText (names[c].toUpperCase(), juce::Rectangle<float> (cw, 16).withPosition (r.getX() + cw * c, r.getY() + 2), juce::Justification::centred);
        }
        {   // which brain this is
            const auto P = archParams (arch);
            g.setFont (mono (9.5f)); g.setColour (C::text2);
            g.drawText (juce::String (archName (arch)) + " brain  /  " + juce::String ((juce::int64) P.total()) + " learned parameters  /  dream: gru " + juce::String (gruH)
                        + ", reservoir " + juce::String (esnN), juce::Rectangle<float> (r.getWidth(), 14).withPosition (r.getX(), r.getBottom() - 32), juce::Justification::centred);
        }
        g.setFont (font (11)); g.setColour (C::muted);
        g.drawText ("encoder  q(z | x, notes)", juce::Rectangle<float> (cw * 3, 14).withPosition (r.getX(), r.getBottom() - 16), juce::Justification::centred);
        g.drawText (juce::String::fromUTF8 ("decoder  p(x | z, notes)  →  features · harmonics · noise"), juce::Rectangle<float> (cw * 4, 14).withPosition (r.getX() + cw * 4, r.getBottom() - 16), juce::Justification::centred);
        // loss curves
        auto& st = proc.brain().stats;
        g.setColour (C::header); g.fillRect (curves);
        g.setColour (C::edge); g.drawRect (curves, 1);
        auto plot = [&] (const float* h, Colour c, float scale, const juce::String& label, int row)
        {
            juce::Path p; const int n = std::min (Stats::kHist, st.histPos.load()); if (n < 2) return;
            const int start = st.histPos.load() - n;
            for (int i = 0; i < n; ++i)
            {
                const float v = h[(start + i) % Stats::kHist];
                const float x = curves.getX() + 6 + (curves.getWidth() - 12) * i / (Stats::kHist - 1);
                const float y = curves.getBottom() - 8 - juce::jlimit (0.0f, 1.0f, v / scale) * (curves.getHeight() - 30);
                if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
            }
            g.setColour (c); g.strokePath (p, juce::PathStrokeType (1.3f));
            g.setFont (mono (10.5f)); g.drawText (label, curves.reduced (8, 4).withHeight (14).translated (0, (float) row * 14), juce::Justification::topRight);
        };
        plot (st.reconHist, C::accent, 0.6f, "reconstruction " + juce::String (st.recon.load(), 4), 0);
        float gh[Stats::kHist]; for (int i = 0; i < Stats::kHist; ++i) gh[i] = st.gruHist[i] + 3.0f;
        plot (gh, C::text2, 4.0f, "dream nll " + juce::String (st.gruNll.load(), 3), 1);
        // generalisation: the same eval-mode loss on frames it trains on and on frames it never sees
        {
            const int en = std::min (128, st.evalPos.load()), e0 = st.evalPos.load() - en;
            auto evplot = [&] (const float* h, Colour c, bool dashed)
            {
                if (en < 2) return;
                juce::Path p;
                for (int i = 0; i < en; ++i)
                {
                    const float x = curves.getX() + 6 + (curves.getWidth() - 12) * (float) i / 127;
                    const float y = curves.getBottom() - 8 - juce::jlimit (0.0f, 1.0f, h[(e0 + i) % 128] / 0.6f) * (curves.getHeight() - 30);
                    if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
                }
                if (dashed) { const float d[] = { 3, 3 }; juce::Path q; dashedStroke (juce::PathStrokeType (1.0f), q, p, d, 2); g.setColour (c); g.fillPath (q); }
                else { g.setColour (c.withAlpha (0.6f)); g.strokePath (p, juce::PathStrokeType (1.0f)); }
            };
            evplot (st.evTrainHist, juce::Colours::white, false);
            evplot (st.evValHist, C::red, true);
            g.setFont (mono (10.5f)); g.setColour (C::red);
            g.drawText ("held out " + juce::String (st.valRecon.load(), 4) + "  /  train " + juce::String (st.trainRecon.load(), 4) + "  (" + juce::String (st.holdout.load()) + " frames)",
                        curves.reduced (8, 4).withHeight (14).translated (0, 28.0f), juce::Justification::topRight);
            // active units: one bar per latent dimension, height = log variance of its posterior mean over the data
            auto au = curves.reduced (8, 4).withHeight (40).translated (0, 46.0f).withWidth (16 * 7);
            au.setX (curves.getRight() - 8 - au.getWidth());
            for (int j = 0; j < kZ; ++j)
            {
                const float v = st.unitVar[(size_t) j].load(), h = juce::jlimit (0.0f, 1.0f, (std::log10 (v + 1e-6f) + 4) / 5) * au.getHeight();
                g.setColour (v > 0.01f ? C::accent : C::muted); g.fillRect (au.getX() + j * 7.0f, au.getBottom() - h, 5.0f, h);
            }
            g.setColour (juce::Colours::white.withAlpha (0.3f)); g.fillRect (au.getX(), au.getBottom() - (2.0f / 5) * au.getHeight(), au.getWidth(), 1.0f);   // the 0.01 line
            g.setFont (mono (9.5f)); g.setColour (C::text2);
            g.drawText (juce::String (st.activeUnits.load()) + " / 16 active units", au.translated (-au.getWidth() - 8, 0).withWidth (au.getWidth()), juce::Justification::bottomRight);
        }
        g.setColour (C::muted); g.setFont (caps (9.5f)); g.drawText ("TRAINING", curves.reduced (8, 4), juce::Justification::topLeft);
    }
    struct Mat { int in = 0, out = 0; std::vector<float> w; };
    Mat mats[6]; Processor& proc; Arch arch = Arch::Medium; int gruH = kGruH, esnN = 256;
};

// ---- memories (brain snapshots) -----------------------------------------------------------------------------------
struct Editor::MemoryList : juce::Component
{
    explicit MemoryList (Processor& p) : proc (p) { refresh(); }
    void refresh() { items = proc.brain().memories(); std::reverse (items.begin(), items.end()); repaint(); }
    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds();
        if (items.empty()) { g.setColour (C::muted); g.setFont (font (12)); g.drawText ("no memories yet: 'remember' keeps this brain as it is now", r, juce::Justification::topLeft, true); return; }
        for (int i = scroll; i < (int) items.size() && r.getHeight() >= 22; ++i)
        {
            auto row = r.removeFromTop (22);
            if (i == sel) { g.setColour (C::selected); g.fillRect (row); g.setColour (C::accent); g.fillRect (row.removeFromLeft (2)); }
            const auto& m = items[(size_t) i];
            g.setColour (i == sel ? juce::Colours::white : C::text2); g.setFont (font (12.5f));
            g.drawText (m.label.empty() ? juce::String ("(untitled)") : juce::String (m.label), row.withTrimmedLeft (8).withTrimmedRight (150), juce::Justification::centredLeft, true);
            g.setFont (mono (10.5f)); g.setColour (C::muted);
            g.drawText (juce::Time ((juce::int64) m.time * 1000).formatted ("%d %b %H:%M") + "  " + juce::String ((juce::int64) m.steps) + " st", row.removeFromRight (150), juce::Justification::centredRight);
        }
    }
    void mouseDown (const juce::MouseEvent& e) override { sel = scroll + e.y / 22; repaint(); }
    void mouseDoubleClick (const juce::MouseEvent&) override { recallSelected(); }
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w) override { scroll = juce::jlimit (0, std::max (0, (int) items.size() - 3), scroll - (w.deltaY > 0 ? 1 : -1)); repaint(); }
    void recallSelected() { if (sel >= 0 && sel < (int) items.size()) { proc.brain().recall (items[(size_t) sel].file); jumped = 1.0f; } }
    Processor& proc; std::vector<Brain::Memory> items; int sel = -1, scroll = 0; float jumped = 0;
};

// ---- notes: the lexicon axes and recognised words -------------------------------------------------------------------
struct Editor::AxesView : juce::Component
{
    explicit AxesView (Processor& p) : proc (p) {}
    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds();
        const auto v = TextEmbed::embed (proc.notes.toStdString());
        for (int a = 0; a < TextEmbed::kAxes; ++a)
        {
            auto row = r.removeFromTop (24);
            g.setFont (font (12.5f)); g.setColour (C::text2); g.drawText (TextEmbed::axisName (a), row.removeFromLeft (70), juce::Justification::centredLeft);
            auto bar = row.reduced (4, 9).toFloat();
            g.setColour (juce::Colours::white.withAlpha (0.15f)); g.fillRect (bar.getX(), bar.getCentreY(), bar.getWidth(), 1.0f);
            g.fillRect (bar.getCentreX(), bar.getY() - 2, 1.0f, bar.getHeight() + 4);
            const float x = v[(size_t) (TextEmbed::kHash + a)];
            g.setColour (x >= 0 ? C::accent : C::amber);
            if (x >= 0) g.fillRect (bar.getCentreX(), bar.getY(), bar.getWidth() / 2 * x, bar.getHeight());
            else g.fillRect (bar.getCentreX() + bar.getWidth() / 2 * x, bar.getY(), -bar.getWidth() / 2 * x, bar.getHeight());
        }
        r.removeFromTop (8);
        g.setColour (C::muted); g.setFont (caps (9.5f)); g.drawText ("RECOGNISED", r.removeFromTop (16), juce::Justification::centredLeft);
        auto words = proc.instance().recognisedWords();
        int x = r.getX(), y = r.getY();
        g.setFont (font (12.5f));
        for (auto& w : words)
        {
            const int tw = (int) textWidth (font (12.5f), w) + 16;
            if (x + tw > r.getRight()) { x = r.getX(); y += 24; }
            if (y + 20 > r.getBottom()) break;
            juce::Rectangle<float> chip ((float) x, (float) y, (float) tw, 20);
            g.setColour (C::accent.withAlpha (0.15f)); g.fillPath (cutRect (chip, 4));
            g.setColour (C::accent.withAlpha (0.7f)); g.strokePath (cutRect (chip.reduced (0.5f), 4), juce::PathStrokeType (1));
            g.setColour (C::text); g.drawText (w, chip, juce::Justification::centred);
            x += tw + 6;
        }
    }
    Processor& proc;
};

/** gain staging: the signal's level at every stage, left to right (input, the four layers, the synthesis after the
    output gain, what reaches the limiter, the output), each a vertical meter from -60 to +6 dBFS with its peak
    held, the 0 dBFS line and the ceiling (dashed); the limiter's gain reduction hangs from the top. Click: reset the
    overs and the held peaks. */
struct Editor::GainView : juce::Component
{
    explicit GainView (Processor& p) : proc (p) {}
    static constexpr int kM = 8;
    float hold[kM] { -120, -120, -120, -120, -120, -120, -120, -120 }; int age[kM] {};
    float grHold = 0; int grAge = 0;
    void mouseDown (const juce::MouseEvent&) override
    {
        proc.instance().resetOvers();
        for (auto& h : hold) h = -120; grHold = 0; repaint();
    }
    static float yOf (float db, juce::Rectangle<float> r) { const float u = juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 66.0f); return r.getBottom() - u * r.getHeight(); }
    void paint (juce::Graphics& g) override
    {
        const auto t = proc.instance().telemetry();
        const float now[kM] = { t.gInPeak, t.gLayerPeak[0], t.gLayerPeak[1], t.gLayerPeak[2], t.gLayerPeak[3], t.gWetPeak, t.gPreLimPeak, t.gOutPeak };
        const char* names[kM] = { "input", "layer 1", "layer 2", "layer 3", "layer 4", "synthesis", "to limiter", "output" };
        for (int k = 0; k < kM; ++k) { if (now[k] >= hold[k]) { hold[k] = now[k]; age[k] = 0; } else if (++age[k] > 30) hold[k] = std::max (-120.0f, hold[k] - 0.6f); }
        if (t.gReduction >= grHold) { grHold = t.gReduction; grAge = 0; } else if (++grAge > 30) grHold = std::max (0.0f, grHold - 0.3f);

        auto r = getLocalBounds().toFloat();
        auto info = r.removeFromBottom (92);
        auto labels = r.removeFromBottom (44);
        auto scale = r.removeFromLeft (44);
        r.removeFromRight (44);
        const auto m = r.reduced (0, 10);
        // the scale: every 6 dB, 0 dBFS and the ceiling across every meter
        g.setFont (mono (10));
        for (int db = 6; db >= -60; db -= 6)
        {
            const float y = yOf ((float) db, m);
            g.setColour (juce::Colours::white.withAlpha (db == 0 ? 0.55f : 0.12f));
            g.fillRect (m.getX(), y, m.getWidth(), db == 0 ? 1.0f : 0.5f);
            g.setColour (db == 0 ? C::text : C::muted);
            g.drawText (juce::String (db), scale.withY (y - 7).withHeight (14).reduced (2, 0), juce::Justification::centredRight);
        }
        {
            const float y = yOf (t.gCeilingDb, m);
            for (float x = m.getX(); x < m.getRight(); x += 8) { g.setColour (juce::Colours::white.withAlpha (0.8f)); g.fillRect (x, y, 4.0f, 1.0f); }
            g.setColour (C::text2); g.drawText ("ceiling " + juce::String (t.gCeilingDb, 1) + " dbfs", juce::Rectangle<float> (m.getRight() - 160, y - 17, 160, 14), juce::Justification::centredRight);
        }
        const float cw = m.getWidth() / kM;
        for (int k = 0; k < kM; ++k)
        {
            auto col = juce::Rectangle<float> (m.getX() + k * cw, m.getY(), cw, m.getHeight());
            auto bar = col.withSizeKeepingCentre (std::min (22.0f, cw * 0.4f), col.getHeight());
            const bool live = k < 1 || k > 4 || now[k] > -119;
            g.setColour (juce::Colours::white.withAlpha (0.08f)); g.fillRect (bar);
            g.setColour (juce::Colours::white.withAlpha (0.25f)); g.drawRect (bar, 0.5f);
            if (live && now[k] > -60)
            {
                // cells of 1.5 dB, lit up to the peak: brighter above -18, full white above -6
                for (float db = -60; db < now[k] && db < 6; db += 1.5f)
                {
                    const float y0 = yOf (db + 1.5f, m), y1 = yOf (db, m);
                    g.setColour (juce::Colours::white.withAlpha (db >= -6 ? 1.0f : db >= -18 ? 0.75f : 0.45f));
                    g.fillRect (bar.getX() + 2, y0 + 1, bar.getWidth() - 4, std::max (1.0f, y1 - y0 - 1));
                }
            }
            if (live && hold[k] > -60) { g.setColour (juce::Colours::white); g.fillRect (bar.getX() - 3, yOf (hold[k], m) - 1, bar.getWidth() + 6, 2.0f); }
            // labels: name, held peak
            auto lb = labels.withX (col.getX()).withWidth (cw);
            g.setFont (font (11.5f)); g.setColour (k == kM - 1 ? C::text : C::text2);
            g.drawText (names[k], lb.removeFromTop (20), juce::Justification::centred);
            g.setFont (mono (11)); g.setColour (hold[k] > 0 ? juce::Colours::white : C::text);
            g.drawText (live ? (hold[k] > -100 ? juce::String (hold[k], 1) : juce::String ("-inf")) : juce::String ("off"), lb, juce::Justification::centredTop);
            if (k == 0 || k == 4 || k == 6) { g.setColour (juce::Colours::white.withAlpha (0.18f)); g.fillRect (col.getRight(), m.getY(), 1.0f, m.getHeight()); }
        }
        // gain reduction: hangs from the top of the output meter, 0 to 24 dB
        {
            auto col = juce::Rectangle<float> (m.getX() + (kM - 1) * cw, m.getY(), cw, m.getHeight());
            auto gr = col.withTrimmedLeft (col.getWidth() * 0.78f).withWidth (6);
            const float h = juce::jlimit (0.0f, 1.0f, t.gReduction / 24.0f) * m.getHeight() * 0.5f;
            g.setColour (juce::Colours::white.withAlpha (0.2f)); g.drawRect (gr.withHeight (m.getHeight() * 0.5f), 0.5f);
            g.setColour (juce::Colours::white); g.fillRect (gr.withHeight (h));
        }
        // the read-out
        static const char* modes[] = { "clean", "soft" };
        const float headroom = t.gCeilingDb - hold[kM - 1];
        const double ms = 1000.0 * t.gLatency / std::max (1.0, proc.getSampleRate());
        g.setFont (mono (11.5f));
        auto line = [&] (const juce::String& s, bool bright = false) { g.setColour (bright ? juce::Colours::white : C::text2); g.drawText (s, info.removeFromTop (20).reduced (8, 0), juce::Justification::centredLeft); };
        line ("limiter " + juce::String (modes[juce::jlimit (0, 1, t.gLimiter)]) + "   ceiling " + juce::String (t.gCeilingDb, 1) + " dbfs   look-ahead "
              + juce::String (t.gLatency) + " samples (" + juce::String (ms, 2) + " ms)   gain reduction " + juce::String (std::max (0.0f, grHold) + 0.0f, 1) + " db");
        line ("output peak " + (hold[kM - 1] > -100 ? juce::String (hold[kM - 1], 1) : juce::String ("-inf")) + " dbfs   headroom "
              + (hold[kM - 1] > -100 ? juce::String (headroom, 1) : juce::String ("-")) + " db   output rms " + juce::String (t.gOutRms, 1)
              + " dbfs   input rms " + juce::String (t.gInRms, 1) + " dbfs   auto gain " + juce::String (t.gAutoDb, 1) + " db");
        line ("overs before the limiter " + juce::String ((juce::int64) t.gOvers) + "   overs at the output (above 0 dbfs) " + juce::String ((juce::int64) t.gOutOvers)
              + (t.gOutOvers == 0 ? juce::String ("   -   not clipping") : juce::String ("   -   CLIPPING")), true);
        line ("click to reset the held peaks and the overs");
    }
    Processor& proc;
};

/** the neural convolution's impulse response, as the network wrote it: its decay (dB) over its length, per channel */
struct ImpulseView : juce::Component
{
    explicit ImpulseView (Processor& p) : proc (p) {}
    void paint (juce::Graphics& g) override
    {
        auto& cv = proc.instance().convolution();
        std::array<std::vector<float>, dsp::NeuralConvolver::kMaxCh> env; float secs = 0; int nCh = 0;
        cv.view (env, secs, nCh);
        auto r = getLocalBounds().toFloat();
        auto head = r.removeFromTop (13);
        const bool frozen = proc.apvts.getRawParameterValue ("cvfreeze")->load() > 0.5f;
        g.setFont (mono (9)); g.setColour (C::text2);
        g.drawText (juce::String ((juce::int64) cv.generationCount()) + " responses written   " + juce::String (secs, 2) + " s   " + juce::String (nCh) + (nCh == 4 ? " ch (w y z x)" : " ch")
                    + (frozen ? "   FROZEN" : ""), head, juce::Justification::centredLeft, true);
        g.setColour (juce::Colours::white.withAlpha (0.1f)); g.drawRect (r, 1.0f);
        if (nCh == 0 || env[0].empty()) { g.setColour (C::muted); g.drawText ("the network has not written one yet", r, juce::Justification::centred); return; }
        // (1.3) a non-finite value is drawn at the floor: jlimit passes NaN through, and a dashed stroke through NaN
        // points crashed the app in 1.2
        auto Y = [&] (float db) { return r.getBottom() - 2 - (r.getHeight() - 4) * (std::isfinite (db) ? juce::jlimit (0.0f, 1.0f, (db + 90) / 90) : 0.0f); };
        nCh = std::min (nCh, (int) env.size());
        for (int c = nCh; --c >= 0;)
        {
            juce::Path p; const auto& e = env[(size_t) c];
            if (e.size() < 2) continue;
            for (size_t i = 0; i < e.size(); ++i) { const float x = r.getX() + r.getWidth() * (float) i / (float) (e.size() - 1); if (i == 0) p.startNewSubPath (x, Y (e[i])); else p.lineTo (x, Y (e[i])); }
            g.setColour (juce::Colours::white.withAlpha (c == 0 ? 0.95f : 0.45f));
            if (c == 0) g.strokePath (p, juce::PathStrokeType (1)); else { juce::Path d; const float da[] = { 2, 3 }; dashedStroke (juce::PathStrokeType (1), d, p, da, 2); g.fillPath (d); }
        }
    }
    Processor& proc;
};

/** the preset morph's two ends: click either to choose its preset */
struct MorphEnds : juce::Component
{
    explicit MorphEnds (Processor& p) : proc (p) {}
    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds();
        for (int k = 0; k < 2; ++k)
        {
            auto c = (k == 0 ? r.removeFromLeft (r.getWidth() / 2 - 4) : r.withTrimmedLeft (4)).toFloat();
            g.setColour (juce::Colours::white.withAlpha (isMouseOver() ? 0.4f : 0.25f)); g.drawRect (c, 1.0f);
            g.setFont (mono (10)); g.setColour (C::muted); g.drawText (k == 0 ? "a" : "b", c.reduced (6, 0), juce::Justification::centredLeft);
            const auto& n = k == 0 ? proc.morphA : proc.morphB;
            g.setFont (font (12)); g.setColour (n.isEmpty() ? C::muted : C::text);
            g.drawText (n.isEmpty() ? "choose a preset" : n, c.reduced (18, 0), juce::Justification::centredLeft, true);
        }
    }
    void mouseDown (const juce::MouseEvent& e) override
    {
        const bool b = e.x > getWidth() / 2;
        juce::PopupMenu m; const auto list = proc.presetList();
        for (int i = 0; i < (int) list.size(); ++i) m.addItem (i + 1, list[(size_t) i].name + (list[(size_t) i].user ? "  (yours)" : ""));
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this), [this, b, list] (int r)
        {
            if (r <= 0) return;
            const auto n = list[(size_t) r - 1].name;
            if (b) proc.setMorphEnds (proc.morphA, n); else proc.setMorphEnds (n, proc.morphB);
            repaint();
        });
    }
    Processor& proc;
};

/** offline training: train / validation loss per epoch, the best epoch, early stopping */
struct OfflineView : juce::Component
{
    explicit OfflineView (Processor& p) : proc (p) {}
    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();
        auto& o = proc.brain().offline;
        const int st = o.state.load(), ne = std::min (256, o.epoch.load());
        g.setFont (mono (10)); g.setColour (C::text2);
        const char* states[] = { "no offline training yet: 'train offline...' trains on a set of files in epochs, with a validation split and early stopping",
                                 "analysing files", "training", "done", "cancelled", "too little audio" };
        auto top = r.removeFromTop (16);
        juce::String head = states[juce::jlimit (0, 5, st)];
        if (st >= 2 && st != 5)
            head << "   epoch " << o.epoch.load() << " / " << o.epochs.load() << "   train " << juce::String (o.trainLoss.load(), 4) << "   validation " << juce::String (o.valLoss.load(), 4)
                 << "   best " << juce::String (o.bestVal.load(), 4) << " @ " << o.bestEpoch.load() << "   " << o.trainFrames.load() << " / " << o.valFrames.load() << " frames"
                 << (o.spatFrames.load() > 0 ? juce::String ("   stereo ") + juce::String (o.spatFrames.load()) : juce::String());
        g.drawText (head, top, juce::Justification::centredLeft, true);
        r.removeFromTop (4);
        g.setColour (juce::Colours::white.withAlpha (0.08f)); g.drawRect (r, 1.0f);
        if (ne < 1) return;
        float hi = 1e-6f; for (int i = 0; i < ne; ++i) hi = std::max ({ hi, o.trainCurve[i], o.valCurve[i] });
        auto X = [&] (int i) { return r.getX() + 8 + (r.getWidth() - 16) * (float) i / (float) std::max (1, std::max (ne, o.epochs.load()) - 1); };
        auto Y = [&] (float v) { return r.getBottom() - 6 - (r.getHeight() - 12) * v / hi; };
        for (int pass = 0; pass < 2; ++pass)
        {
            juce::Path p; const float* c = pass == 0 ? o.trainCurve : o.valCurve;
            for (int i = 0; i < ne; ++i) { if (i == 0) p.startNewSubPath (X (i), Y (c[i])); else p.lineTo (X (i), Y (c[i])); }
            if (pass == 0) { g.setColour (juce::Colours::white.withAlpha (0.7f)); g.strokePath (p, juce::PathStrokeType (1.0f)); }
            else { const float d[] = { 3, 3 }; juce::Path q; dashedStroke (juce::PathStrokeType (1.2f), q, p, d, 2); g.setColour (C::red); g.fillPath (q); }
            for (int i = 0; i < ne; ++i) { g.setColour (pass == 0 ? juce::Colours::white : C::red); g.fillRect (X (i) - 1, Y (c[i]) - 1, 2.0f, 2.0f); }
        }
        const int be = o.bestEpoch.load() - 1;
        if (be >= 0) { g.setColour (C::accent); g.drawLine (X (be), r.getY() + 4, X (be), r.getBottom() - 4, 1.0f); g.setFont (mono (9)); g.drawText ("best", juce::Rectangle<float> (X (be) + 3, r.getY() + 3, 40, 12), juce::Justification::centredLeft); }
    }
    Processor& proc;
};

struct Editor::JobList : juce::Component
{
    explicit JobList (Processor& p) : proc (p) {}
    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds();
        const auto jobs = proc.jobs();
        if (jobs.empty()) { g.setColour (C::muted); g.setFont (font (12.5f)); g.drawText ("no files yet", r, juce::Justification::topLeft); return; }
        for (int i = (int) jobs.size(); --i >= 0 && r.getHeight() >= 24;)
        {
            const auto& j = *jobs[(size_t) i];
            auto row = r.removeFromTop (24);
            g.setColour (j.train ? C::red : j.process ? C::star : C::accent); g.setFont (caps (9.5f));
            g.drawText (j.train ? "TRAIN" : j.process ? "PROCESS" : "FEED", row.removeFromLeft (64).withTrimmedLeft (4), juce::Justification::centredLeft);
            g.setColour (C::text2); g.setFont (font (12.5f));
            const juce::String name = j.train ? j.file.getFileName() + "  (" + juce::String (j.files.size()) + " files)" : j.file.getFileName();
            g.drawText (name, row.removeFromLeft (row.getWidth() - 330), juce::Justification::centredLeft, true);
            const float p = j.state == 2 ? 1.0f : j.progress.load();
            auto bar = row.removeFromLeft (100).reduced (4, 9);
            g.setColour (juce::Colours::white.withAlpha (0.12f)); g.fillRect (bar);
            g.setColour (j.state == 3 ? C::danger : signalColour (p)); g.fillRect (bar.withWidth ((int) (bar.getWidth() * p)));
            g.setFont (mono (10.5f)); g.setColour (C::muted);
            g.drawText (j.state == 0 ? "queued" : j.state == 1 ? juce::String ((int) (p * 100)) + "%" : j.result, row, juce::Justification::centredLeft, true);
        }
    }
    Processor& proc;
};

// ---------------------------------------------------------------------------------------------------------------
Editor::Editor (Processor& p) : juce::AudioProcessorEditor (p), proc (p)
{
    space = std::make_unique<MapView> (proc);
    addAndMakeVisible (*space);
    space->overlay = [this] (juce::Graphics& g) { paintPanels (g); };
    map = space.get();
    // ---- constellation
    {
        auto& pg = pages[0];
        for (int k = 0; k < Synth::kLayers; ++k) layerRows.push_back (make<LayerRow> (pg, proc, k));
        make<ChoiceRow> (pg, P ("combine"), "combine");
        make<ParamBar> (pg, P ("morph"), "morph");
        make<ChoiceRow> (pg, P ("morphsrc"), "morph by");
        make<ChoiceRow> (pg, P ("dream"), "dream with");
        make<ParamToggle> (pg, P ("route"), "autopilot", C::good);
        make<ParamBar> (pg, P ("routespeed"), "speed", C::good);
        latent = make<LatentView> (pg, proc);
        // the hud (1.3: three by four, mirror-symmetric; network speed and master drift in the middle column)
        make<ParamBar> (pg, P ("lucid"), "lucidity");
        make<ParamBar> (pg, P ("netspeed"), "network speed");
        make<ParamBar> (pg, P ("temp"), "temperature");
        make<ParamBar> (pg, P ("drift"), "drift");
        make<ParamBar> (pg, P ("mdamt"), "master drift");
        make<ParamBar> (pg, P ("gravity"), "gravity");
        make<ParamBar> (pg, P ("dreamspeed"), "dream speed");
        make<ParamBar> (pg, P ("mdperiod"), "drift period");
        make<ChoiceRow> (pg, P ("mdmode"), "");
        make<ChoiceRow> (pg, P ("mdpol"), "");
        make<ParamToggle> (pg, P ("mdfreeze"), "freeze drift");
        make<ParamBar> (pg, P ("mdseed"), "seed");
        scan = make<ScanList> (pg, proc);
        // (1.3 slow dreamer + ecology) in the dream panel, under the autopilot: the slow dreamer's lead | its free tempo,
        // then autonomous | the balance of learned, imagined and live
        make<ParamBar> (pg, P ("slowlead"), "slow dreamer");
        make<ParamBar> (pg, P ("slowbpm"), "free tempo");
        make<ParamToggle> (pg, P ("eco"), "autonomous", C::good);
        make<BalanceBar> (pg, proc);
    }
    // ---- network
    {
        auto& pg = pages[1];
        net = make<NetView> (pg, proc);
        make<ChoiceRow> (pg, P ("learnmode"), "learning");
        make<ParamToggle> (pg, P ("listen"), "listen");
        make<ParamBar> (pg, P ("plastic"), "plasticity");
        make<ParamBar> (pg, P ("sleep"), "sleep (replay when quiet)");
        make<ParamBar> (pg, P ("betamax"), juce::String::fromUTF8 ("kl weight β"));
        make<ParamBar> (pg, P ("gate"), "listen above");
        // (1.3) learning gates
        make<ParamBar> (pg, P ("lgvoice"), "learn only voiced above");
        make<ParamBar> (pg, P ("lgact"), "learn only moving above");
        make<ChoiceRow> (pg, P ("lgtrans"), "transients");
        make<ParamToggle> (pg, P ("lgopen"), "learn gate open (trigger)");
        brainSize = make<ui::BrainSizeView> (pg, proc);
        brainSize->onSwitched = [this] { memories->refresh(); net->refresh(); };
        memories = make<MemoryList> (pg, proc);
        auto* rem = make<CutButton> (pg, "remember"); rem->onClick = [this] { proc.brain().remember (proc.notes.upToFirstOccurrenceOf ("\n", false, false).substring (0, 60).toStdString()); memories->refresh(); };
        auto* rec = make<CutButton> (pg, "recall"); rec->onClick = [this] { memories->recallSelected(); };
        auto* fgt = make<CutButton> (pg, "forget all", C::danger);
        fgt->onClick = [this]
        {
            auto opts = juce::MessageBoxOptions().withIconType (juce::MessageBoxIconType::WarningIcon).withTitle ("Forget everything?")
                          .withMessage ("The shared brain goes back to random weights. Memories you saved stay.").withButton ("Forget", 1).withButton ("Cancel", 0);
            juce::AlertWindow::showAsync (opts, [this] (int r) { if (r == 1) proc.brain().reset(); });
        };
    }
    // ---- synthesis
    {
        auto& pg = pages[2];
        for (int k = 0; k < Synth::kLayers; ++k)
        {
            make<ParamToggle> (pg, P (Processor::lid (k, "on")), "layer " + juce::String (k + 1));
            make<ParamBar> (pg, P (Processor::lid (k, "level")), "level");
            make<ParamBar> (pg, P (Processor::lid (k, "pan")), "pan");
            make<ParamBar> (pg, P (Processor::lid (k, "char")), "character", C::star);
        }
        for (auto* id : { "lucid", "temp", "drift", "gravity", "morphrate" }) make<ParamBar> (pg, P (id));
        make<ChoiceRow> (pg, P ("pitchsrc"), "pitch from");
        for (auto* id : { "transpose", "pitchfollow" }) make<ParamBar> (pg, P (id));
        make<ChoiceRow> (pg, P ("ettrack"), "ear tones");
        make<ChoiceMenu> (pg, P ("etint"), "ear interval");
        make<ParamBar> (pg, P ("etglide"), "ear glide");
        make<ParamBar> (pg, P ("etconf"), "tracking confidence");
        make<ParamToggle> (pg, P ("ethold"), "hold in silence");
        for (auto* id : { "grainsize", "spray", "focus", "ring" }) make<ParamBar> (pg, P (id), juce::String(), C::star);
        make<ChoiceRow> (pg, P ("space"), "similarity");
        make<ChoiceRow> (pg, P ("playback"), "mosaic");
        for (auto* id : { "imprint", "tilt", "width", "learnwidth", "spin", "nebula", "decay" }) make<ParamBar> (pg, P (id));   // (1.3: learned width had no control)
        // the neural convolution (on the master, next to the nebula): its response written live by the network
        impulseView = make<ImpulseView> (pg, proc);
        for (auto* id : { "cvmix", "cvlen", "cvrate", "cvpre" }) make<ParamBar> (pg, P (id));
        make<ParamToggle> (pg, P ("cvfreeze"), "freeze");
        auto* cvNow = make<CutButton> (pg, "write one now"); cvNow->onClick = [this] { proc.instance().convolution().regenerate(); };
        auto* cvSave = make<CutButton> (pg, "save as wav");
        cvSave->onClick = [this]
        {
            std::vector<std::vector<float>> ir; proc.instance().convolution().current (ir);
            if (ir.empty() || ir[0].empty()) return;
            proc.outputFolder().createDirectory();
            auto f = proc.outputFolder().getNonexistentChildFile ("neural impulse " + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H.%M.%S"), ".wav");
            juce::AudioBuffer<float> b ((int) ir.size(), (int) ir[0].size());
            for (int c = 0; c < (int) ir.size(); ++c) b.copyFrom (c, 0, ir[(size_t) c].data(), (int) ir[(size_t) c].size());
            juce::WavAudioFormat wav;
            if (auto os = std::unique_ptr<juce::OutputStream> (f.createOutputStream()))
                if (auto w = std::unique_ptr<juce::AudioFormatWriter> (wav.createWriterFor (os.get(), proc.getSampleRate() > 0 ? proc.getSampleRate() : 48000, (unsigned) b.getNumChannels(), 24, {}, 0)))
                { os.release(); w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples()); w.reset(); f.revealToUser(); }
        };
    }
    // ---- notes: what the words do | the notes (a story, read whole or along) | the journal
    {
        auto& pg = pages[3];
        notesEd = make<juce::TextEditor> (pg);
        notesEd->setMultiLine (true, true); notesEd->setReturnKeyStartsNewLine (true);
        notesEd->setFont (font (17)); notesEd->setColour (juce::TextEditor::backgroundColourId, C::bg.brighter (0.03f));
        notesEd->setColour (juce::TextEditor::textColourId, C::text); notesEd->setColour (juce::TextEditor::outlineColourId, C::edge);
        notesEd->setColour (juce::TextEditor::focusedOutlineColourId, C::topLine); notesEd->setColour (juce::CaretComponent::caretColourId, C::accent);
        notesEd->setColour (juce::TextEditor::highlightColourId, C::accent.withAlpha (0.3f));
        notesEd->setBorder ({ 14, 16, 14, 16 });
        notesEd->setTextToShowWhenEmpty ("patch notes: write a story, a dream, a room. almost every word moves the sound (the panel on the left shows how); "
                                         "read along walks through it word by word.", C::muted);
        notesEd->setText (proc.notes, false);
        notesEd->onTextChange = [this] { proc.setNotes (notesEd->getText()); if (storyView) storyView->repaint(); };
        storyView = make<ui::StoryView> (pg, proc);
        make<ChoiceRow> (pg, P ("nrmode"), "reading");
        make<ParamBar> (pg, P ("nrwpm"), "speed");
        make<ParamBar> (pg, P ("nrwin"), "attention");
        make<ParamToggle> (pg, P ("nrloop"), "loop");
        auto* rs = make<CutButton> (pg, "from the start"); rs->onClick = [this] { proc.restartReading(); };
        make<ParamBar> (pg, P ("notesinf"), "words steer");
        make<ParamToggle> (pg, P ("nrall"), "reach every page");
        journalList = make<ui::TextList> (pg);
        journalList->rowH = 40;
        journalList->emptyText = "the journal is empty: 'save' writes the notes and the sound here (shared by every instance and the app)";
        journalList->source = [this]
        {
            journalCache = proc.journalEntries();
            std::vector<ui::TextList::Row> v;
            for (auto& j : journalCache) v.push_back ({ j.title.isNotEmpty() ? j.title : juce::String ("(blank page)"), j.time + "   " + juce::String (j.steps) + " steps" + (j.sound.isNotEmpty() ? "   + sound" : "") });
            return v;
        };
        auto sel = [this]() -> juce::int64 { return juce::isPositiveAndBelow (journalList->selected, (int) journalCache.size()) ? journalCache[(size_t) journalList->selected].id : 0; };
        journalList->onActivate = [this, sel] (int) { if (auto id = sel()) { proc.journalRecall (id); notesChangedExternally(); } };
        auto* save = make<CutButton> (pg, "save"); save->onClick = [this] { proc.journalSave(); journalList->refresh(); journalList->select (0); memories->refresh(); };
        auto* recall = make<CutButton> (pg, "recall"); recall->onClick = [this, sel] { if (auto id = sel()) { proc.journalRecall (id); notesChangedExternally(); } };
        auto* over = make<CutButton> (pg, "overwrite"); over->onClick = [this, sel] { if (auto id = sel()) { proc.journalOverwrite (id); journalList->refresh(); } };
        auto* del = make<CutButton> (pg, "delete", C::danger);
        del->onClick = [this, sel]
        {
            const auto id = sel(); if (! id) return;
            auto opts = juce::MessageBoxOptions().withIconType (juce::MessageBoxIconType::WarningIcon).withTitle ("Delete this journal entry?")
                          .withMessage (journalCache[(size_t) journalList->selected].title).withButton ("Delete", 1).withButton ("Cancel", 0);
            juce::AlertWindow::showAsync (opts, [this, id] (int r) { if (r == 1) { proc.journalDelete (id); journalList->refresh(); } });
        };
        auto* init = make<CutButton> (pg, "init"); init->onClick = [this] { proc.journalInit(); notesChangedExternally(); journalList->select (-1); };
        wordsView = make<ui::WordsView> (pg, proc, notesEd);   // (1.3 words)
    }
    // ---- corpus
    {
        auto& pg = pages[4];
        auto* feed = make<CutButton> (pg, "feed files..."); auto* proc_ = make<CutButton> (pg, "process files...", C::star);
        auto pick = [this] (bool process)
        {
            auto fc = std::make_shared<juce::FileChooser> (process ? "Process through the network" : "Feed to the network", juce::File(), "*.wav;*.aif;*.aiff;*.flac;*.mp3;*.ogg");
            fc->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::canSelectDirectories | juce::FileBrowserComponent::canSelectMultipleItems,
                             [this, fc, process] (const juce::FileChooser& c) { juce::StringArray s; for (auto& f : c.getResults()) s.add (f.getFullPathName()); proc.addFiles (s, process); });
        };
        feed->onClick = [pick] { pick (false); }; proc_->onClick = [pick] { pick (true); };
        auto* train = make<CutButton> (pg, "train offline...", C::red);
        train->onClick = [this]
        {
            auto& off = proc.brain().offline;
            if (off.state == 1 || off.state == 2) { off.cancel = true; return; }   // a second press cancels
            auto fc = std::make_shared<juce::FileChooser> ("Train offline on these files (folders are searched)", juce::File(), "*.wav;*.aif;*.aiff;*.flac;*.mp3;*.ogg");
            fc->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::canSelectDirectories | juce::FileBrowserComponent::canSelectMultipleItems,
                             [this, fc] (const juce::FileChooser& c) { juce::StringArray s; for (auto& f : c.getResults()) s.add (f.getFullPathName()); if (! s.isEmpty()) proc.trainOnFiles (s); });
        };
        auto* reveal = make<CutButton> (pg, "open output folder"); reveal->onClick = [this] { proc.outputFolder().createDirectory(); proc.outputFolder().revealToUser(); };
        jobList = make<JobList> (pg, proc);
        offlineView = make<OfflineView> (pg, proc);
        make<ParamBar> (pg, P ("epochs"), "offline epochs (max)", C::red);
        make<ChoiceRow> (pg, P ("space"), "similarity");
        make<ChoiceRow> (pg, P ("playback"), "playback");
        for (auto* id : { "ring", "grainsize", "spray", "focus", "pitchfollow" }) make<ParamBar> (pg, P (id), juce::String(), C::star);
    }
#if NS_SPATIAL
    // ---- space
    {
        auto& pg = pages[5];
        make<ChoiceRow> (pg, P ("sformat"), "output");
        make<ChoiceRow> (pg, P ("sorder"), "order");
        make<ParamBar> (pg, P ("follow"), "follow the network", C::accent);
        for (auto* id : { "span", "elev", "lspread", "orbit", "distance", "yaw", "stilt" }) make<ParamBar> (pg, P (id));
        for (auto* id : { "room", "early", "late", "rdecay" }) make<ParamBar> (pg, P (id), juce::String(), C::star);
        make<ParamBar> (pg, P ("roomlearn"), "learn the room (input -> network)", C::accent);
        make<ParamBar> (pg, P ("wander"), "wander (never still)", C::accent);
        make<ParamBar> (pg, P ("wxspace"), "weather drives space (wind, cloud, rain)", C::accent);
        sphere = make<ui::SphereView> (pg, proc);
        gonio = make<ui::Goniometer> (pg, proc);
        spatFeat = make<ui::SpatialFeatures> (pg, proc);
        roomView = make<ui::RoomView> (pg, proc);
        spaceList = make<ui::TextList> (pg);
        spaceList->rowH = 22;
        spaceList->emptyText = "no spatial snapshots: 'capture' keeps the spatial controls; recall glides there and the network keeps it moving";
        spaceList->source = [this] { std::vector<ui::TextList::Row> v; for (auto& sp : proc.spaceSnaps) v.push_back ({ sp.name }); return v; };
        spaceList->onActivate = [this] (int i) { proc.recallSpaceSnapshot (i); };
        auto* c1 = make<CutButton> (pg, "capture"); c1->onClick = [this] { proc.addSpaceSnapshot(); spaceList->refresh(); spaceList->select ((int) proc.spaceSnaps.size() - 1); };
        auto* c2 = make<CutButton> (pg, "recall"); c2->onClick = [this] { proc.recallSpaceSnapshot (spaceList->selected); };
        auto* c3 = make<CutButton> (pg, "delete", C::danger); c3->onClick = [this] { proc.deleteSpaceSnapshot (spaceList->selected); spaceList->selected = -1; spaceList->refresh(); };
    }
#endif
    // ---- gain staging: input · layers | the meters | output · limiter
    {
        auto& pg = pages[kGain];
        make<ParamBar> (pg, P ("ingain"));
        for (int k = 0; k < Synth::kLayers; ++k) make<ParamBar> (pg, P (Processor::lid (k, "level")), "layer " + juce::String (k + 1) + " level");
        make<ParamToggle> (pg, P ("match"), "match engine levels");
        gainView = make<GainView> (pg, proc);
        make<ParamBar> (pg, P ("out"));
        make<ParamBar> (pg, P ("mix"));
        make<ParamBar> (pg, P ("ceiling"));
        make<ChoiceRow> (pg, P ("limiter"), "limiter");
        make<ParamToggle> (pg, P ("autogain"), "auto gain");
    }
    // ---- timeline: presets + the preset morph | the timeline + snapshots | songs
    {
        auto& pg = pages[kTime];
        presetList = make<ui::TextList> (pg);
        presetList->rowH = 22;
        presetList->source = [this]
        {
            std::vector<ui::TextList::Row> v;
            for (auto& p : proc.presetList()) v.push_back ({ p.name, {}, p.name == proc.currentPresetName });
            return v;
        };
        auto presetName = [this]() -> juce::String { const auto l = proc.presetList(); return juce::isPositiveAndBelow (presetList->selected, (int) l.size()) ? l[(size_t) presetList->selected].name : juce::String(); };
        presetList->onActivate = [this, presetName] (int) { proc.recallPreset (presetName()); presetList->refresh(); };
        auto* pRecall = make<CutButton> (pg, "recall"); pRecall->onClick = [this, presetName] { proc.recallPreset (presetName()); presetList->refresh(); };
        auto* pSave = make<CutButton> (pg, "save as...");
        pSave->onClick = [this] { ui::askName ("Save the knobs and the notes as a preset", proc.currentPresetName, [this] (const juce::String& n) { proc.saveUserPreset (n); presetList->refresh(); }); };
        auto* pDel = make<CutButton> (pg, "delete", C::danger);
        pDel->onClick = [this, presetName]
        {
            const auto n = presetName(); bool user = false;
            for (auto& p : proc.presetList()) if (p.name == n) user = p.user;
            if (! user) return;   // the factory's stay
            auto opts = juce::MessageBoxOptions().withIconType (juce::MessageBoxIconType::WarningIcon).withTitle ("Delete the preset \"" + n + "\"?").withButton ("Delete", 1).withButton ("Cancel", 0);
            juce::AlertWindow::showAsync (opts, [this, n] (int r) { if (r == 1) { proc.deleteUserPreset (n); presetList->refresh(); } });
        };
        morphEnds = make<MorphEnds> (pg, proc);
        make<ParamToggle> (pg, P ("pmon"), "morph a - b");
        make<ParamBar> (pg, P ("pmorph"), "a  -  b");
        make<ParamBar> (pg, P ("pmglide"), "recall glide");
        // the timeline and its transport
        timeline = make<ui::TimelineView> (pg, proc);
        make<ParamToggle> (pg, P ("tlon"), "timeline");
        make<ChoiceRow> (pg, P ("tlmode"), "new segments");
        make<ChoiceRow> (pg, P ("tlsync"), "clock");
        make<ParamToggle> (pg, P ("tlplay"), "play");
        auto* rew = make<CutButton> (pg, "rewind"); rew->onClick = [this] { proc.rewindTimeline(); };
        make<ParamBar> (pg, P ("tllen"), "length");
        make<ChoiceRow> (pg, P ("tlaudio"), "snapshot audio");
        // snapshots
        snapStrip = make<ui::SnapshotStrip> (pg, proc);
        timeline->selectedSnapshot = [this] { return snapStrip->selected; };
        auto snapSel = [this] { return snapStrip->selected; };
        auto* sCap = make<CutButton> (pg, "capture"); sCap->onClick = [this] { snapStrip->selected = proc.addSnapshot(); refreshScenes(); };
        auto* sRec = make<CutButton> (pg, "recall"); sRec->onClick = [this, snapSel] { proc.recallSnapshot (snapSel()); };
        auto* sUpd = make<CutButton> (pg, "update"); sUpd->onClick = [this, snapSel] { proc.updateSnapshot (snapSel()); refreshScenes(); };
        auto* sRen = make<CutButton> (pg, "rename");
        sRen->onClick = [this, snapSel]
        {
            const int i = snapSel(); if (! juce::isPositiveAndBelow (i, (int) proc.snapshots.size())) return;
            ui::askName ("Rename the snapshot", proc.snapshots[(size_t) i].name, [this, i] (const juce::String& n) { proc.renameSnapshot (i, n); refreshScenes(); });
        };
        auto* sDel = make<CutButton> (pg, "delete", C::danger); sDel->onClick = [this, snapSel] { proc.deleteSnapshot (snapSel()); snapStrip->selected = -1; refreshScenes(); };
        // songs: the snapshots and the timeline, saved whole
        songList = make<ui::TextList> (pg);
        songList->rowH = 22;
        songList->emptyText = "no songs yet: 'save as...' keeps every snapshot and the whole timeline as a song";
        songList->source = [this] { std::vector<ui::TextList::Row> v; for (auto& n : proc.songList()) v.push_back ({ n, {}, n == proc.currentSong }); return v; };
        auto songName = [this]() -> juce::String { const auto l = proc.songList(); return juce::isPositiveAndBelow (songList->selected, l.size()) ? l[songList->selected] : juce::String(); };
        songList->onActivate = [this, songName] (int) { proc.recallSong (songName()); refreshScenes(); };
        auto* gRec = make<CutButton> (pg, "recall"); gRec->onClick = [this, songName] { proc.recallSong (songName()); refreshScenes(); };
        auto* gSave = make<CutButton> (pg, "save as...");
        gSave->onClick = [this] { ui::askName ("Save the snapshots and the timeline as a song", proc.currentSong, [this] (const juce::String& n) { proc.saveSong (n); refreshScenes(); }); };
        auto* gDel = make<CutButton> (pg, "delete", C::danger);
        gDel->onClick = [this, songName]
        {
            const auto n = songName(); if (n.isEmpty()) return;
            auto opts = juce::MessageBoxOptions().withIconType (juce::MessageBoxIconType::WarningIcon).withTitle ("Delete the song \"" + n + "\"?").withButton ("Delete", 1).withButton ("Cancel", 0);
            juce::AlertWindow::showAsync (opts, [this, n] (int r) { if (r == 1) { proc.deleteSong (n); refreshScenes(); } });
        };
        auto* gNew = make<CutButton> (pg, "new");
        gNew->onClick = [this] { proc.snapshots.clear(); proc.setSegments ({}); proc.currentSong = {}; snapStrip->selected = -1; refreshScenes(); };
    }
    // ---- radio (filled in below)
    {
        auto& pg = pages[kRadio];
        radioView = make<ui::RadioView> (pg, proc);
    }
    // ---- weather (filled in below)
    {
        auto& pg = pages[kWeather];
        weatherView = make<ui::WeatherView> (pg, proc);
    }
    // ---- lab: the training, measured
    {
        auto& pg = pages[kLab];
        using K = ui::LabPanel::Kind;
        for (auto k : { K::Objective, K::Optimiser, K::Layers, K::Inside, K::Log, K::Synth, K::Recon }) make<ui::LabPanel> (pg, proc, k);
    }
    // header buttons: presets, capture
    {
        auto pb = std::make_unique<CutButton> ("presets");
        pb->onClick = [this] { presetMenu (presetButton.get()); };
        presetButton = std::move (pb); addAndMakeVisible (*presetButton);
        auto cb = std::make_unique<CutButton> ("rec", C::danger);
        cb->setClickingTogglesState (false);
        auto* raw = cb.get();
        cb->onClick = [this, raw] { proc.toggleCapture(); raw->setToggleState (proc.capturing(), juce::dontSendNotification); if (! proc.capturing() && proc.lastCapture.existsAsFile()) proc.lastCapture.revealToUser(); };
        captureButton = std::move (cb); addAndMakeVisible (*captureButton);
        // fullscreen: the app only (in a plug-in the host owns the window); also F11 or ctrl-cmd-f
        if (proc.wrapperType == juce::AudioProcessor::wrapperType_Standalone)
        {
            auto fb = std::make_unique<CutButton> ("full"); fb->setClickingTogglesState (false);
            fb->onClick = [this] { toggleFullScreen(); };
            fullButton = std::move (fb); addAndMakeVisible (*fullButton);
        }
    }
    // the ghost marks: every control bound to a parameter learns its index
    for (int k = 0; k < kPages; ++k)
        for (auto* c : pages[k])
        {
            juce::RangedAudioParameter* prm = nullptr; int kind = 0;
            if (auto* b = dynamic_cast<ParamBar*> (c)) { prm = &b->parameter(); kind = 0; }
            else if (auto* ch = dynamic_cast<ChoiceRow*> (c)) { prm = &ch->parameter(); kind = 1; }
            else if (auto* t = dynamic_cast<ParamToggle*> (c)) { prm = &t->parameter(); kind = 2; }
            else if (auto* cm = dynamic_cast<ChoiceMenu*> (c)) { prm = &cm->parameter(); kind = 3; }
            if (prm) if (const int idx = proc.paramIndex (prm->getParameterID()); idx >= 0) ghosts.push_back ({ c, idx, kind });
        }
    for (auto* lr : layerRows) for (juce::Component* c : { (juce::Component*) &lr->on, (juce::Component*) &lr->level, (juce::Component*) &lr->character })
    {
        juce::RangedAudioParameter* prm = nullptr; int kind = 0;
        if (auto* b = dynamic_cast<ParamBar*> (c)) prm = &b->parameter(); else if (auto* t = dynamic_cast<ParamToggle*> (c)) { prm = &t->parameter(); kind = 2; }
        if (prm) if (const int idx = proc.paramIndex (prm->getParameterID()); idx >= 0) ghosts.push_back ({ c, idx, kind });
    }
    // right-click on any control: map a live weather source onto it
    ui::paramContextMenu() = [] (juce::RangedAudioParameter& prm, juce::Component& c)
    {
        auto* ed = c.findParentComponentOfClass<Editor>();
        if (ed == nullptr) return;
        auto& pr = ed->proc;
        const auto id = prm.getParameterID();
        const auto names = pr.weatherSourceNames();
        const int existing = pr.weatherMapFor (id);
        juce::PopupMenu m, src;
        for (int i = 0; i < names.size(); ++i) src.addItem (100 + i, names[i], true, existing >= 0 && pr.weatherMapSource (existing) == i);
        m.addSectionHeader (prm.getName (40).toLowerCase());
        if (names.isEmpty()) m.addItem (-1, "weather sources load with the weather page", false);
        else m.addSubMenu (existing >= 0 ? "change the weather source" : "map live weather here", src);
        if (existing >= 0) m.addItem (2, "remove the weather map (slot " + juce::String (existing + 1) + ")");
        m.addItem (3, "open the weather page");
        if (pr.driftEligible (id)) { m.addSeparator(); m.addItem (4, "master drift moves this", true, ! pr.driftExcluded (id)); }
        juce::Component::SafePointer<juce::Component> safe (&c);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&c), [ed, id, existing, safe] (int r)
        {
            if (safe == nullptr) return;
            auto& p2 = ed->proc;
            if (r >= 100)
            {
                int slot = existing;
                for (int k = 0; k < kWxSlots && slot < 0; ++k) if (p2.weatherMapSource (k) < 0) slot = k;
                if (slot < 0) slot = kWxSlots - 1;   // all taken: the last one is reused
                p2.setWeatherMap (slot, r - 100, id);
                if (auto* on = p2.apvts.getParameter ("wxon"); on && on->getValue() < 0.5f) { on->beginChangeGesture(); on->setValueNotifyingHost (1.0f); on->endChangeGesture(); }
            }
            else if (r == 2) p2.setWeatherMap (existing, -1, {});
            else if (r == 3) ed->setPage (kWeather);
            else if (r == 4) p2.setDriftExcluded (id, ! p2.driftExcluded (id));
            ed->refreshBadges();
        });
    };
    refreshBadges();
    // (1.3) the health panel: over every page, opened from the header's health word
    healthView = std::make_unique<ui::HealthView> (proc);
    healthView->onClose = [this] { healthView->setVisible (false); };
    addChildComponent (*healthView);
    // the size kept with the session: read it before anything resizes (setting the limits resizes, and resized() stores)
    const int wantW = std::clamp (proc.editorW.load(), 800, 7680), wantH = std::clamp (proc.editorH.load(), 500, 4320);
    built = true;
    setResizable (true, true);
    setResizeLimits (800, 500, 7680, 4320);
    setWantsKeyboardFocus (true);
    sizeKnown = true;
    setSize (wantW, wantH);
    setPage (0);
    startTimerHz (20);
}

Editor::~Editor() = default;

void Editor::presetMenu (juce::Component* target)
{
    juce::PopupMenu m, mine, del;
    const auto list = proc.presetList();
    for (int i = 0; i < (int) list.size(); ++i)
    {
        const auto& p = list[(size_t) i];
        if (p.user) { mine.addItem (i + 1, p.name, true, p.name == proc.currentPresetName); del.addItem (1000 + i, p.name); }
        else m.addItem (i + 1, p.name, true, p.name == proc.currentPresetName);
    }
    if (mine.getNumItems() > 0) { m.addSeparator(); m.addSectionHeader ("yours"); m.addSubMenu ("your presets", mine); }
    m.addSeparator();
    m.addItem (2000, "save the knobs and notes as...");
    if (del.getNumItems() > 0) m.addSubMenu ("delete", del);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (target), [this, list] (int r)
    {
        if (r == 2000) { ui::askName ("Save the knobs and the notes as a preset", proc.currentPresetName, [this] (const juce::String& n) { proc.saveUserPreset (n); refreshScenes(); }); return; }
        if (r >= 1000) { const auto n = list[(size_t) r - 1000].name; proc.deleteUserPreset (n); refreshScenes(); return; }
        if (r > 0) { proc.recallPreset (list[(size_t) r - 1].name); refreshScenes(); }
    });
}

void Editor::refreshBadges()
{
    for (auto& gh : ghosts)
        if (gh.kind == 0)
        {
            auto* bar = static_cast<ParamBar*> (gh.c);
            const int slot = proc.weatherMapFor (bar->parameter().getParameterID());
            const juce::String b = slot >= 0 ? "wx " + juce::String (slot + 1) : juce::String();
            if (b != bar->badge) { bar->badge = b; bar->repaint(); }
        }
}

void Editor::refreshScenes()
{
    if (presetList) presetList->refresh();
    if (songList) songList->refresh();
    if (snapStrip) snapStrip->repaint();
    if (timeline) timeline->repaint();
    if (morphEnds) morphEnds->repaint();
}

void Editor::setPage (int p)
{
    { const auto t = tabOrder(); page = std::find (t.begin(), t.end(), p) != t.end() ? p : 0; }
    for (int k = 0; k < kPages; ++k) for (auto* c : pages[k]) c->setVisible (k == page);
    space->showWorld = page == 0; space->dim = page == 0 ? 0.0f : 0.5f;
    if (page == 1) { net->refresh(); memories->refresh(); }
    if (page == 3) journalList->refresh();
    if (spaceList) spaceList->refresh();   // (saved spatial snapshots: from the session, or another editor)
    if (page == kTime) refreshScenes();
    resized(); repaint();
}

void Editor::resized()
{
    if (! built) return;
    // scale: the window's shorter fit against 1280 x 800; the other side of the canvas grows with the window's shape
    uiScale = std::max (0.25f, std::min (getWidth() / 1280.0f, getHeight() / 800.0f));
    vw = std::max (1280, juce::roundToInt (getWidth() / uiScale)); vh = std::max (800, juce::roundToInt (getHeight() / uiScale));
    if (sizeKnown && getWidth() >= 640 && getHeight() >= 400) { proc.editorW = getWidth(); proc.editorH = getHeight(); }
    auto body = vBounds().withTrimmedTop (40).withTrimmedBottom (26).reduced (10, 0);
    for (auto& pp : panels) for (auto& r : pp) r = {};
    auto place = [] (std::vector<juce::Component*>& v, size_t& i, juce::Rectangle<int>& area, int h, int gap = 4) { if (i < v.size()) v[i++]->setBounds (area.removeFromTop (h)); area.removeFromTop (gap); };
    space->setBounds (vBounds());
    // everything is laid out mirror-symmetrically about the vertical centre line
    presetButton->setBounds (210, 5, 76, 20);
    captureButton->setBounds (vWidth() - 210 - 76, 5, 76, 20);
    if (fullButton) fullButton->setBounds (vWidth() - 210 - 76 - 6 - 44, 5, 44, 20);
    // constellation: two equal columns of overlays on the space, the hud in the middle
    {
        auto& v = pages[0]; size_t i = 0;
        auto full = vBounds().withTrimmedTop (36).withTrimmedBottom (28);
        auto left = full.withWidth (262).translated (14, 0);
        auto right = full.withWidth (262).withX (vWidth() - 276);
        panels[0][0] = left.removeFromTop (346); panelTitle[0][0] = "layers";
        auto a = panels[0][0].reduced (8, 0).withTrimmedTop (26);
        for (int k = 0; k < 4; ++k) place (v, i, a, 56, 4);
        place (v, i, a, 22, 4); place (v, i, a, 26, 2); place (v, i, a, 22);
        left.removeFromTop (8);
        panels[0][1] = left; panelTitle[0][1] = "dream";
        a = panels[0][1].reduced (8, 0).withTrimmedTop (26);
        place (v, i, a, 22, 6);
        auto rowA = a.removeFromTop (26); v[i++]->setBounds (rowA.removeFromLeft (92)); rowA.removeFromLeft (8); v[i++]->setBounds (rowA);
        a.removeFromTop (8);
        auto autoRows = a.removeFromTop (60); a.removeFromTop (8);   // (1.3 slow dreamer + ecology: placed below)
        v[i++]->setBounds (a.withTrimmedBottom (6));
        auto hud = juce::Rectangle<int> (0, 0, 660, 182).withCentre ({ vWidth() / 2, vHeight() - 30 - 91 });
        if (space && std::abs (space->bottomReserve - (float) (vHeight() - hud.getY() + 10)) > 0.5f) { space->bottomReserve = (float) (vHeight() - hud.getY() + 10); space->resized(); space->repaint(); }   // the map stops above the hud
        panels[0][3] = hud; panelTitle[0][3] = "hud";
        // three by three sliders (lucidity | network speed | temperature / drift | master drift | gravity /
        // dream speed | drift period | drift behaviour), then direction | freeze | seed
        auto hr = hud.reduced (10, 0).withTrimmedTop (30);
        const int cw = (hr.getWidth() - 32) / 3;
        for (int k = 0; k < 9; ++k)
        {
            const int col = k % 3, row = k / 3;
            const int h = k == 8 ? 26 : 36, y = hr.getY() + row * 38 + (k == 8 ? 10 : 0);
            v[i++]->setBounds (hr.getX() + col * (cw + 16), y, cw, h);
        }
        for (int k = 0; k < 3; ++k) v[i++]->setBounds (hr.getX() + k * (cw + 16), hr.getY() + 3 * 38 + (k == 2 ? 0 : 6), cw, k == 2 ? 36 : 26);
        panels[0][4] = right.removeFromTop (346); panelTitle[0][4] = "overview";
        v[i++]->setBounds (panels[0][4].reduced (8, 0).withTrimmedTop (26).withTrimmedBottom (6));
        right.removeFromTop (8);
        panels[0][5] = right; panelTitle[0][5] = "learning";
        {   // (1.3 slow dreamer + ecology) slow dreamer | free tempo, then autonomous | balance
            auto r1 = autoRows.removeFromTop (26); autoRows.removeFromTop (8);
            const int half = (r1.getWidth() - 8) / 2;
            v[i++]->setBounds (r1.removeFromLeft (half)); r1.removeFromLeft (8); v[i++]->setBounds (r1);
            auto r2 = autoRows.removeFromTop (26);
            v[i++]->setBounds (r2.removeFromLeft (92)); r2.removeFromLeft (8); v[i++]->setBounds (r2);
        }
    }
    const int side = 300;   // the side columns on every full page
    // network: learning | the network | memories
    {
        auto& v = pages[1]; size_t i = 0; auto b = body;
        auto left = b.removeFromLeft (side); b.removeFromLeft (10);
        auto right = b.removeFromRight (side); b.removeFromRight (10);
        panels[1][0] = b; panelTitle[1][0] = "network";
        v[i++]->setBounds (b.reduced (10, 0).withTrimmedTop (30).withTrimmedBottom (10));
        panels[1][1] = left; panelTitle[1][1] = "learning";
        auto a = left.reduced (8, 0).withTrimmedTop (30);
        place (v, i, a, 24, 6);
        auto tg = a.removeFromTop (28); v[i++]->setBounds (tg.removeFromLeft (110)); a.removeFromTop (8);
        for (int k = 0; k < 4; ++k) place (v, i, a, 40, 2);
        a.removeFromTop (8);
        for (int k = 0; k < 2; ++k) place (v, i, a, 40, 2);
        place (v, i, a, 24, 6);
        { auto tg2 = a.removeFromTop (28); v[i++]->setBounds (tg2.removeFromLeft (220)); }
        // the brain's size, at the foot of the column: its choice row level with the memories' buttons opposite (mirror)
        v[i++]->setBounds (a.withTrimmedTop (std::max (8, a.getHeight() - 236)).withTrimmedBottom (6));
        panels[1][2] = right; panelTitle[1][2] = "memories";
        a = right.reduced (8, 0).withTrimmedTop (30);
        auto btns = a.removeFromBottom (34).withTrimmedBottom (6);
        v[i++]->setBounds (a.withTrimmedBottom (6));
        const int bw = (btns.getWidth() - 16) / 3;
        v[i++]->setBounds (btns.removeFromLeft (bw)); btns.removeFromLeft (8); v[i++]->setBounds (btns.removeFromLeft (bw)); btns.removeFromLeft (8); v[i++]->setBounds (btns);
    }
    // synthesis: four columns, each split in two at the same heights as its mirror column
    {
        auto& v = pages[2]; size_t i = 0; auto b = body;
        const int cw = (b.getWidth() - 30) / 4;
        juce::Rectangle<int> col[4]; for (int k = 0; k < 4; ++k) { col[k] = b.removeFromLeft (cw); b.removeFromLeft (10); }
        const int outerSplit = (body.getHeight() - 10) / 2, innerSplit = 240;
        // column 0: layers 1 2 / layers 3 4
        panels[2][0] = col[0].removeFromTop (outerSplit); panelTitle[2][0] = "layers 1 2";
        col[0].removeFromTop (10);
        panels[2][6] = col[0]; panelTitle[2][6] = "layers 3 4";
        juce::Rectangle<int> la;
        for (int k = 0; k < 4; ++k)
        {
            if (k % 2 == 0) la = panels[2][k == 0 ? 0 : 6].reduced (8, 0).withTrimmedTop (30);
            auto& a = la;
            auto t = a.removeFromTop (26); v[i++]->setBounds (t.removeFromLeft (100)); a.removeFromTop (4);
            for (int q = 0; q < 3; ++q) place (v, i, a, 38, 2);
            a.removeFromTop (10);
        }
        // column 1: dream / pitch
        panels[2][1] = col[1].removeFromTop (innerSplit); panelTitle[2][1] = "dream";
        auto a = panels[2][1].reduced (8, 0).withTrimmedTop (30);
        for (int k = 0; k < 5; ++k) place (v, i, a, 38, 2);
        col[1].removeFromTop (10);
        panels[2][2] = col[1]; panelTitle[2][2] = "pitch";
        a = col[1].reduced (8, 0).withTrimmedTop (30);
        place (v, i, a, 24, 8);
        for (int k = 0; k < 2; ++k) place (v, i, a, 38, 2);
        a.removeFromTop (14);   // the ear tones' tracking (drawn: what it hears)
        place (v, i, a, 24, 6); place (v, i, a, 24, 8);
        for (int k = 0; k < 2; ++k) place (v, i, a, 38, 2);
        { a.removeFromTop (4); auto tg = a.removeFromTop (26); v[i++]->setBounds (tg.removeFromLeft (170)); }
        // column 2: grains / mosaic
        panels[2][3] = col[2].removeFromTop (innerSplit); panelTitle[2][3] = juce::String::fromUTF8 ("memory · grains");
        a = panels[2][3].reduced (8, 0).withTrimmedTop (30);
        for (int k = 0; k < 4; ++k) place (v, i, a, 38, 2);
        col[2].removeFromTop (10);
        panels[2][7] = col[2]; panelTitle[2][7] = juce::String::fromUTF8 ("mosaic · tape");
        a = col[2].reduced (8, 0).withTrimmedTop (30);
        place (v, i, a, 24, 8); place (v, i, a, 24, 8);
        // column 3: spectral / input output
        panels[2][4] = col[3].removeFromTop (outerSplit); panelTitle[2][4] = juce::String::fromUTF8 ("spectral · stargate · nebula");
        a = panels[2][4].reduced (8, 0).withTrimmedTop (30);
        for (int k = 0; k < 7; ++k) place (v, i, a, 38, 2);
        col[3].removeFromTop (10);
        panels[2][5] = col[3]; panelTitle[2][5] = "neural convolution";
        a = col[3].reduced (8, 0).withTrimmedTop (30);
        place (v, i, a, 82, 6);
        for (int k = 0; k < 4; ++k) place (v, i, a, 36, 2);
        { a.removeFromTop (2); auto row = a.removeFromTop (26); const int bw = (row.getWidth() - 12) / 3;
          v[i++]->setBounds (row.removeFromLeft (bw)); row.removeFromLeft (6); v[i++]->setBounds (row.removeFromLeft (bw)); row.removeFromLeft (6); v[i++]->setBounds (row); }
    }
    // gain: input · layers | the meters | output · limiter (mirror-symmetric, the same side width as the other pages)
    {
        auto& v = pages[kGain]; size_t i = 0; auto b = body;
        auto left = b.removeFromLeft (side); b.removeFromLeft (10);
        auto right = b.removeFromRight (side); b.removeFromRight (10);
        panels[kGain][0] = left; panelTitle[kGain][0] = juce::String::fromUTF8 ("input · layers");
        auto a = left.reduced (8, 0).withTrimmedTop (30);
        for (int k = 0; k < 5; ++k) place (v, i, a, 40, 6);
        a.removeFromTop (4); { auto tg = a.removeFromTop (28); v[i++]->setBounds (tg.removeFromLeft (190)); }
        panels[kGain][1] = b; panelTitle[kGain][1] = "gain staging";
        v[i++]->setBounds (b.reduced (14, 0).withTrimmedTop (34).withTrimmedBottom (8));
        panels[kGain][2] = right; panelTitle[kGain][2] = juce::String::fromUTF8 ("output · limiter");
        a = right.reduced (8, 0).withTrimmedTop (30);
        for (int k = 0; k < 3; ++k) place (v, i, a, 40, 6);
        place (v, i, a, 24, 10);
        auto tg = a.removeFromTop (28); v[i++]->setBounds (tg.removeFromLeft (190));
    }
    // notes: what the words do (+ reading) | the notes | journal
    {
        auto& v = pages[3]; size_t i = 0; auto b = body;
        auto left = b.removeFromLeft (side); b.removeFromLeft (10);
        auto right = b.removeFromRight (side); b.removeFromRight (10);
        panels[3][0] = b; panelTitle[3][0] = "patch notes";
        v[i++]->setBounds (b.reduced (1).withTrimmedTop (22).withTrimmedBottom (24));
        const int split = body.getHeight() - 252;
        panels[3][1] = left.removeFromTop (split); panelTitle[3][1] = "what the words do";
        v[i++]->setBounds (panels[3][1].reduced (10, 0).withTrimmedTop (30).withTrimmedBottom (8));
        left.removeFromTop (10);
        panels[3][3] = left; panelTitle[3][3] = "reading";
        auto a = left.reduced (8, 0).withTrimmedTop (30);
        place (v, i, a, 24, 6);
        place (v, i, a, 38, 2); place (v, i, a, 38, 4);
        auto tg = a.removeFromTop (26); v[i++]->setBounds (tg.removeFromLeft (80)); tg.removeFromLeft (8); v[i++]->setBounds (tg.removeFromLeft (130)); a.removeFromTop (4);
        place (v, i, a, 38, 2);
        { auto t2 = a.removeFromTop (22); v[i++]->setBounds (t2.removeFromLeft (160)); }
        panels[3][2] = right.removeFromTop (split); panelTitle[3][2] = "journal";
        v[i++]->setBounds (panels[3][2].reduced (8, 0).withTrimmedTop (30).withTrimmedBottom (6));
        right.removeFromTop (10);
        panels[3][4] = right; panelTitle[3][4] = "entry";
        a = right.reduced (8, 0).withTrimmedTop (34);
        auto row1 = a.removeFromTop (28); a.removeFromTop (8); auto row2 = a.removeFromTop (28);
        const int bw = (row1.getWidth() - 8) / 2;
        v[i++]->setBounds (row1.removeFromLeft (bw)); row1.removeFromLeft (8); v[i++]->setBounds (row1);          // save | recall
        const int bw3 = (row2.getWidth() - 16) / 3;
        v[i++]->setBounds (row2.removeFromLeft (bw3)); row2.removeFromLeft (8); v[i++]->setBounds (row2.removeFromLeft (bw3)); row2.removeFromLeft (8); v[i++]->setBounds (row2);   // overwrite | delete | init
        v[i++]->setBounds (panels[3][0]);   // (1.3 words) describe / sources / lexicon, over the centre panel (in "notes" only its tabs take the mouse)
    }
    // timeline: presets + morph | the timeline + snapshots | songs
    {
        auto& v = pages[kTime]; size_t i = 0; auto b = body;
        auto left = b.removeFromLeft (side); b.removeFromLeft (10);
        auto right = b.removeFromRight (side); b.removeFromRight (10);
        const int split = body.getHeight() - 236;
        panels[kTime][0] = left.removeFromTop (split); panelTitle[kTime][0] = "presets";
        auto a = panels[kTime][0].reduced (8, 0).withTrimmedTop (30);
        auto btn = a.removeFromBottom (34).withTrimmedBottom (6);
        v[i++]->setBounds (a.withTrimmedBottom (8));
        const int bw = (btn.getWidth() - 16) / 3;
        for (int k = 0; k < 3; ++k) { v[i++]->setBounds (btn.removeFromLeft (bw)); btn.removeFromLeft (8); }
        left.removeFromTop (10);
        panels[kTime][1] = left; panelTitle[kTime][1] = "preset morph";
        a = left.reduced (8, 0).withTrimmedTop (30);
        place (v, i, a, 28, 8);
        { auto tg = a.removeFromTop (26); v[i++]->setBounds (tg.removeFromLeft (130)); a.removeFromTop (6); }
        place (v, i, a, 38, 4); place (v, i, a, 38, 2);
        // centre: the timeline on top, snapshots under it (split at the same height as the side columns)
        panels[kTime][2] = b.removeFromTop (split); panelTitle[kTime][2] = "timeline";
        a = panels[kTime][2].reduced (10, 0).withTrimmedTop (30);
        auto transport = a.removeFromBottom (92);
        v[i++]->setBounds (a.withTrimmedBottom (8));                    // the lane
        auto t1 = transport.removeFromTop (26); transport.removeFromTop (6);
        {   // timeline on | new segments glide / cut | host / own clock | play | rewind: the first three share what play and rewind leave
            const int btn = 72, flex = std::max (90, t1.getWidth() - 2 * btn - 38);
            v[i++]->setBounds (t1.removeFromLeft (flex * 105 / 600)); t1.removeFromLeft (10);
            v[i++]->setBounds (t1.removeFromLeft (flex * 265 / 600)); t1.removeFromLeft (10);
            v[i++]->setBounds (t1.removeFromLeft (flex * 230 / 600)); t1.removeFromLeft (10);
            v[i++]->setBounds (t1.removeFromLeft (btn)); t1.removeFromLeft (8);
            v[i++]->setBounds (t1.removeFromLeft (btn));
        }
        const int hw = (transport.getWidth() - 20) / 2;
        v[i++]->setBounds (transport.removeFromLeft (hw).withHeight (38)); transport.removeFromLeft (20);
        v[i++]->setBounds (transport.withHeight (38));
        b.removeFromTop (10);
        panels[kTime][3] = b; panelTitle[kTime][3] = "snapshots";
        a = b.reduced (10, 0).withTrimmedTop (30);
        auto sb = a.removeFromBottom (34).withTrimmedBottom (6);
        v[i++]->setBounds (a.withTrimmedBottom (8));
        const int sw = (sb.getWidth() - 32) / 5;
        for (int k = 0; k < 5; ++k) { v[i++]->setBounds (sb.removeFromLeft (sw)); sb.removeFromLeft (8); }
        panels[kTime][4] = right.removeFromTop (split); panelTitle[kTime][4] = "songs";
        a = panels[kTime][4].reduced (8, 0).withTrimmedTop (30);
        auto gb = a.removeFromBottom (34).withTrimmedBottom (6);
        v[i++]->setBounds (a.withTrimmedBottom (8));
        for (int k = 0; k < 3; ++k) { v[i++]->setBounds (gb.removeFromLeft (bw)); gb.removeFromLeft (8); }
        right.removeFromTop (10);
        panels[kTime][5] = right; panelTitle[kTime][5] = "song";
        a = right.reduced (8, 0).withTrimmedTop (34);
        v[i++]->setBounds (a.removeFromTop (28).withWidth (bw));       // new
    }
    // radio, weather: one view fills the page (it draws its own windows)
    for (int pg : { (int) kRadio, (int) kWeather })
    {
        auto& v = pages[pg];
        if (! v.empty()) v[0]->setBounds (body);
    }
    // space: scene / room | the field | spatial network / input image
    if (NS_SPATIAL)
    {
        auto& v = pages[5]; size_t i = 0; auto b = body;
        auto left = b.removeFromLeft (side + 40); b.removeFromLeft (10);
        auto right = b.removeFromRight (side + 40); b.removeFromRight (10);
        const int split = 410;
        panels[5][0] = left.removeFromTop (split); panelTitle[5][0] = "scene";
        left.removeFromTop (10); panels[5][4] = left; panelTitle[5][4] = "room";
        auto a = panels[5][0].reduced (8, 0).withTrimmedTop (30);
        place (v, i, a, 24, 6); place (v, i, a, 24, 10);
        for (int k = 0; k < 8; ++k) place (v, i, a, 36, 2);
        a = panels[5][4].reduced (8, 0).withTrimmedTop (30);
        for (int k = 0; k < 7; ++k) place (v, i, a, 36, 2);
        // centre: the field on top; under it the room (measured / network / used) and the spatial snapshots
        auto lower = b.removeFromBottom (276); b.removeFromBottom (10);
        panels[5][1] = b; panelTitle[5][1] = "field";
        v[i++]->setBounds (b.reduced (2).withTrimmedTop (24));
        panels[5][3] = right.removeFromTop (split); panelTitle[5][3] = "spatial network";
        right.removeFromTop (10); panels[5][2] = right; panelTitle[5][2] = "input image";
        v[i++]->setBounds (panels[5][2].reduced (8, 0).withTrimmedTop (28).withTrimmedBottom (6));
        v[i++]->setBounds (panels[5][3].reduced (10, 0).withTrimmedTop (30).withTrimmedBottom (8));
        auto snapCol = lower.removeFromRight ((lower.getWidth() - 10) / 2); lower.removeFromRight (10);   // (two equal halves: mirror-symmetric)
        panels[5][5] = lower; panelTitle[5][5] = "room acoustics";
        v[i++]->setBounds (lower.reduced (10, 0).withTrimmedTop (30).withTrimmedBottom (6));
        panels[5][6] = snapCol; panelTitle[5][6] = "spatial snapshots";
        auto sa = snapCol.reduced (8, 0).withTrimmedTop (30);
        auto sbt = sa.removeFromBottom (32).withTrimmedBottom (4);
        v[i++]->setBounds (sa.withTrimmedBottom (6));
        const int sbw = (sbt.getWidth() - 12) / 3;
        for (int k = 0; k < 3; ++k) { v[i++]->setBounds (sbt.removeFromLeft (sbw)); sbt.removeFromLeft (6); }
    }
    // lab: objective / optimiser | layers / inside / log | into the synthesis / a held-out frame
    {
        auto& v = pages[kLab]; auto b = body;
        auto left = b.removeFromLeft (side); b.removeFromLeft (10);
        auto right = b.removeFromRight (side); b.removeFromRight (10);
        const int split = 362;
        panels[kLab][0] = left.removeFromTop (split); panelTitle[kLab][0] = "objective"; left.removeFromTop (10);
        panels[kLab][1] = left; panelTitle[kLab][1] = "optimiser";
        panels[kLab][5] = right.removeFromTop (split); panelTitle[kLab][5] = juce::String::fromUTF8 ("latent → synthesis"); right.removeFromTop (10);
        panels[kLab][6] = right; panelTitle[kLab][6] = "held-out frame";
        panels[kLab][2] = b.removeFromTop (258); panelTitle[kLab][2] = "layers"; b.removeFromTop (10);
        panels[kLab][3] = b.removeFromTop (206); panelTitle[kLab][3] = "inside the network"; b.removeFromTop (10);
        panels[kLab][4] = b; panelTitle[kLab][4] = "training log";
        const int order[] = { 0, 1, 2, 3, 4, 5, 6 };
        for (size_t k = 0; k < v.size(); ++k) v[k]->setBounds (panels[kLab][order[k]].reduced (10, 0).withTrimmedTop (30).withTrimmedBottom (k == 4 ? 16 : 8));
    }
    // corpus: memory | files | offline training
    {
        auto& v = pages[4]; size_t i = 0; auto b = body;
        auto left = b.removeFromLeft (side); b.removeFromLeft (10);
        auto right = b.removeFromRight (side); b.removeFromRight (10);
        panels[4][0] = b; panelTitle[4][0] = "files";
        auto a = b.reduced (10, 0).withTrimmedTop (34);
        auto btn = a.removeFromTop (30);
        const int bw = (btn.getWidth() - 24) / 4;
        for (int k = 0; k < 4; ++k) { v[i++]->setBounds (btn.removeFromLeft (bw)); btn.removeFromLeft (8); }
        a.removeFromTop (150);   // drop zone drawn in paint
        v[i++]->setBounds (a.withTrimmedBottom (8));                        // job list
        panels[4][2] = right; panelTitle[4][2] = "offline training";
        auto r = right.reduced (8, 0).withTrimmedTop (30);
        auto off = v[i++]; auto ep = v[i++];
        ep->setBounds (r.removeFromTop (38)); r.removeFromTop (10);
        off->setBounds (r.withTrimmedBottom (8));
        panels[4][1] = left; panelTitle[4][1] = "memory";
        a = left.reduced (8, 0).withTrimmedTop (30);
        place (v, i, a, 24, 10); place (v, i, a, 24, 12);
        for (int k = 0; k < 5; ++k) place (v, i, a, 38, 2);
    }
    if (healthView) healthView->setBounds (vBounds().withTrimmedTop (31).withTrimmedBottom (23));
    const auto tf = juce::AffineTransform::scale (uiScale);
    for (auto* c : getChildren()) c->setTransform (c == resizableCorner.get() ? juce::AffineTransform() : tf);   // (JUCE places its corner in window coordinates)
}

void Editor::paint (juce::Graphics& g) { g.fillAll (C::bg); }

void Editor::paintPanels (juce::Graphics& g)
{
    // header and footer strips (under the header buttons)
    g.setColour (juce::Colours::black.withAlpha (0.7f)); g.fillRect (vBounds().removeFromTop (30)); g.fillRect (vBounds().removeFromBottom (22));
    // panels: translucent black under the hairline frames
    for (int k = 0; k < 8; ++k)
        if (! panels[page][k].isEmpty())
        {
            g.setColour (juce::Colours::black.withAlpha (0.88f)); g.fillRect (panels[page][k]);
            drawWindow (g, panels[page][k], panelTitle[page][k], true, {}, page * 16 + k + 1);
        }
    if (page == 0)
    {
        auto& st2 = proc.brain().stats;
        const auto star = space->currentStarName();
        auto tl = juce::Rectangle<int> (0, 0, 560, 34).withCentre ({ vWidth() / 2, 63 });
        g.setFont (font (14, 1)); g.setColour (C::text);
        g.drawText (star.isNotEmpty() ? star : "node " + juce::String (space->currentStar()).paddedLeft ('0', 3), tl.removeFromTop (17), juce::Justification::centred);
        g.setFont (mono (9.5f)); g.setColour (C::text2);
        g.drawText ("route " + juce::String ((int) proc.route.size()) + " waypoints  /  autopilot " + (proc.apvts.getRawParameterValue ("route")->load() > 0.5f ? "engaged" : "off")
                    + "  /  " + juce::String ((juce::int64) st2.framesLearned.load()) + " frames heard", tl, juce::Justification::centred);
        auto lr = panels[0][5].reduced (10, 0).withTrimmedTop (28);
        auto row = [&] (const juce::String& k, const juce::String& v2)
        { auto rr = lr.removeFromTop (15); g.setFont (mono (9.5f)); g.setColour (C::muted); g.drawText (k, rr, juce::Justification::centredLeft); g.setColour (C::text); g.drawText (v2, rr, juce::Justification::centredRight); };
        row ("steps", juce::String ((juce::int64) st2.vaeSteps.load()));
        row ("reconstruction", juce::String (st2.recon.load(), 4));
        row ("kl / beta", juce::String (st2.kl.load(), 3) + " / " + juce::String (st2.beta.load(), 3));
        row ("dream nll", juce::String (st2.gruNll.load(), 3));
        row ("replay", juce::String (st2.replaySize.load()));
        row ("state", st2.sleeping ? "sleeping / replay" : "learning");
        row ("merges", juce::String (st2.merges.load()));
        // (1.3 slow dreamer) its clock, where the beat is in the bar / phrase / form, the region it predicts next, and how
        // it does against repeating the last beat; (1.3 ecology) what the autonomous walk is doing
        {
            const auto at = proc.instance().telemetry().autoTel;
            auto& sl = proc.brain().slow;
            lr.removeFromTop (10);
            g.setFont (mono (9.5f)); g.setColour (C::text2); g.drawText ("slow dreamer", lr.removeFromTop (15), juce::Justification::centredLeft);
            row ("clock", (at.synced ? "host " : "free ") + juce::String (at.bpm, 1) + " bpm  " + juce::String (at.bpb) + "/4");
            // beat in the bar, bar in the phrase, phrase in the form: cells (filled = now, hollow = to come)
            auto cells = [&] (const juce::String& k, int n, int cur, float frac)
            {
                auto rr = lr.removeFromTop (15); g.setFont (mono (9.5f)); g.setColour (C::muted); g.drawText (k, rr, juce::Justification::centredLeft);
                const float cw = 11, gap = 4; float x = rr.getRight() - n * (cw + gap) + gap;
                for (int q = 0; q < n; ++q, x += cw + gap)
                {
                    auto c = juce::Rectangle<float> (x, rr.getY() + 3, cw, rr.getHeight() - 6);
                    if (q < cur) { g.setColour (juce::Colours::white.withAlpha (0.55f)); g.fillRect (c); }
                    else if (q == cur) { g.setColour (juce::Colours::white); g.fillRect (c.withWidth (juce::jmax (1.5f, cw * (frac >= 0 ? frac : 1.0f)))); g.drawRect (c, 1.0f); }
                    else { g.setColour (juce::Colours::white.withAlpha (0.3f)); g.drawRect (c, 1.0f); }
                }
            };
            cells ("beat", juce::jlimit (1, 8, at.bpb), at.posBeat, at.beatFrac);
            cells ("bar of phrase", kBarsPerPhrase, at.posBar, -1);
            cells ("phrase of form", kPhrasesPerForm, at.posPhrase, -1);
            auto nodeTxt = [&] (int n) { if (n < 0) return juce::String ("-"); auto w = proc.brain().starWords (n, 1); return juce::String::toHexString (n).paddedLeft ('0', 3) + (w.empty() ? juce::String() : "  " + juce::String (w[0].first)); };
            row ("next region", at.slowReady ? nodeTxt (at.predNode) : juce::String ("learning (") + juce::String ((juce::int64) at.slowSteps) + " / 40)");
            row ("lead in effect", juce::String ((int) std::lround (100 * at.leadEff)) + "%   dream x" + juce::String (at.tempScale, 2));
            row ("vs repeat-last", (sl.heldN.load() >= 2 ? "held-out " : "training ") + juce::String ((int) std::lround (100.0f * at.skill)) + "%   nll " + juce::String (sl.nll.load(), 3));
            lr.removeFromTop (10);
            g.setFont (mono (9.5f)); g.setColour (C::text2); g.drawText ("ecology", lr.removeFromTop (15), juce::Justification::centredLeft);
            if (! at.eco) row ("autonomous", "off");
            else
            {
                static const char* src[3] = { "recall (hopfield)", "map (learned regions)", "your route" };
                row ("heading to", nodeTxt (at.dest) + "  " + juce::String ((int) std::lround (100 * at.walkT)) + "%");
                row ("from", src[juce::jlimit (0, 2, at.source)]);
                row ("now", "learned " + juce::String ((int) std::lround (100 * at.wLearn)) + "  imagined " + juce::String ((int) std::lround (100 * at.wImag)) + "  live " + juce::String ((int) std::lround (100 * at.wLive)));
                row ("destinations", juce::String ((int) at.destinations) + "   rescues " + juce::String ((int) at.stalls) + " stall / " + juce::String ((int) at.silences) + " silence");
            }
        }
    }
    // corpus drop zone
    if (page == 4)
    {
        auto z = panels[4][0].reduced (10, 0).withTrimmedTop (72).withHeight (140).toFloat();
        juce::Path p; p.addRectangle (z); const float dash[] = { 6, 4 }; juce::Path d; dashedStroke (juce::PathStrokeType (1), d, p, dash, 2);
        g.setColour (dragOver ? C::accent : C::edge.brighter (0.4f)); g.fillPath (d);
        if (dragOver) { g.setColour (C::accent.withAlpha (0.08f)); g.fillRect (z); }
        g.setColour (C::text2); g.setFont (font (15, 1)); g.drawText ("drop audio files or folders here", z.withTrimmedBottom (40), juce::Justification::centred);
        g.setColour (C::muted); g.setFont (font (12.5f));
        auto zl = z.withTrimmedTop (64);
        for (auto* line : { "drop: feed (learn + remember)", "alt-drop: process (render through the network)", "shift-drop: train offline" })
            g.drawText (line, zl.removeFromTop (16), juce::Justification::centred);
        g.drawFittedText ("renders go to " + proc.outputFolder().getFullPathName(), zl.toNearestInt().reduced (10, 0), juce::Justification::centred, 1);
    }
    if (page == 2)
    {
        const float hz = proc.instance().earTracked.load();
        auto r = panels[2][2].reduced (10, 0).withTrimmedTop (30 + 24 + 8 + 80);
        g.setFont (mono (9.5f)); g.setColour (C::muted);
        g.drawText (hz > 0 ? "ear tones hear " + juce::String (hz, 1) + " hz  " + noteName (hz) : juce::String ("ear tones hear: no pitch"), r.removeFromTop (12), juce::Justification::centredLeft);
    }
    if (page == kTime)
    {
        auto r = panels[kTime][5].reduced (10, 0).withTrimmedTop (70);
        g.setFont (mono (10)); g.setColour (C::text2);
        auto line = [&] (const juce::String& k, const juce::String& v2)
        { auto rr = r.removeFromTop (16); g.setColour (C::muted); g.drawText (k, rr, juce::Justification::centredLeft); g.setColour (C::text); g.drawText (v2, rr, juce::Justification::centredRight); };
        line ("song", proc.currentSong.isNotEmpty() ? proc.currentSong : juce::String ("(unsaved)"));
        line ("snapshots", juce::String ((int) proc.snapshots.size()));
        int withAudio = 0, cuts = 0; for (auto& sn : proc.snapshots) withAudio += sn.audio != nullptr ? 1 : 0;
        for (auto& sg : proc.segments) cuts += sg.cut ? 1 : 0;
        line ("with audio", juce::String (withAudio));
        line ("segments", juce::String ((int) proc.segments.size()) + "  (" + juce::String ((int) proc.segments.size() - cuts) + " glide, " + juce::String (cuts) + " cut)");
        line ("length", ui::TimelineView::clock (proc.apvts.getRawParameterValue ("tllen")->load()) + "  (" + juce::String (juce::roundToInt (proc.apvts.getRawParameterValue ("tllen")->load())) + " s)");
        line ("snapshot audio", proc.apvts.getParameter ("tlaudio")->getCurrentValueAsText());
        r.removeFromTop (8);
        g.setColour (C::muted); g.setFont (font (11));
        g.drawFittedText ("a song is every snapshot (with its audio) and the whole timeline, kept as a file next to the brain; 'new' clears both", r.removeFromTop (40), juce::Justification::topLeft, 3);
    }
    if (page == 3)
    {
        g.setColour (C::muted); g.setFont (font (11.5f));
        g.drawFittedText ("the words condition the network (a 32-d vector into its FiLM layers) and steer the sound's parameters directly: the small dots under the controls show where they push",
                          panels[3][0].withTrimmedTop (panels[3][0].getHeight() - 24).reduced (10, 0), juce::Justification::centred, 2);
    }
}

void Editor::paintOverChildren (juce::Graphics& g)
{
    g.addTransform (juce::AffineTransform::scale (uiScale));

    // header: translucent, lowercase, minimal
    auto h = vBounds().removeFromTop (30);
    g.setColour (juce::Colours::white.withAlpha (0.14f)); g.fillRect (h.getX(), h.getBottom() - 1, h.getWidth(), 1);
    {
        const juce::Point<float> c (20, 15);
        // the mark: a 4 × 4 bit pattern (n, as in the icon)
        static const int bits[4] = { 0b1001, 0b1101, 0b1011, 0b1001 };
        for (int yy = 0; yy < 4; ++yy) for (int xx = 0; xx < 4; ++xx)
        { g.setColour (juce::Colours::white.withAlpha ((bits[yy] >> (3 - xx)) & 1 ? 1.0f : 0.12f)); g.fillRect (c.x - 7 + xx * 3.5f, c.y - 7 + yy * 3.5f, 2.5f, 2.5f); }
        g.setColour (C::text); g.setFont (font (13, 1)); g.drawText (NS_SPATIAL ? "neurogrande" : "neurosonde", 34, 0, 150, 30, juce::Justification::centredLeft);
    }
    const auto order = tabOrder();
    int tabsW = 0; for (size_t i = 0; i < order.size(); ++i) tabsW += (int) textWidth (mono (10.5f), kPageNames[order[i]]) + 16 + (i ? 2 : 0);
    int x = (vWidth() - tabsW) / 2;   // the tabs centred: the header mirrors about the middle
    for (int k : order)
    {
        const juce::String t (kPageNames[k]);
        const int w = (int) textWidth (mono (10.5f), t) + 16;
        tabArea[k] = { x, 0, w, 30 };
        if (k == page) { g.setColour (juce::Colours::white); g.fillRect (tabArea[k].reduced (2, 8)); }
        g.setFont (mono (10.5f)); g.setColour (k == page ? juce::Colours::black : C::text2);
        g.drawText (t, tabArea[k], juce::Justification::centred);
        x += w + 2;
    }
    auto& st = proc.brain().stats;
    g.setFont (mono (10)); g.setColour (C::text2);
    const int why = proc.instance().learnWhy.load();
    // (1.3) compact counts (19.1k, 2.3M), and the frames dropped if it still would not fit beside rec
    auto compact = [] (uint64_t v) { return v >= 1000000 ? juce::String ((double) v / 1.0e6, 1) + "M" : v >= 10000 ? juce::String ((double) v / 1.0e3, 1) + "k" : juce::String ((juce::int64) v); };
    const juce::String why1 = why != 0 ? Instance::learnWhyText (why) : st.sleeping ? "sleeping" : "learning";
    juce::String status = why1 + "  /  " + compact (st.vaeSteps.load()) + " steps  /  " + compact (st.framesLearned.load()) + " frames";
    if (textWidth (mono (10), status) > 186) status = why1 + "  /  " + compact (st.vaeSteps.load()) + " steps";
    g.drawText (status, h.reduced (14, 0), juce::Justification::centredRight);
    const float statusX = (float) vWidth() - 14 - textWidth (mono (10), status) - 12;
    g.setColour (st.sleeping || why != 0 ? C::muted : juce::Colours::white); g.fillRect (statusX, 12.0f, 5.0f, 5.0f);

    // footer: data line
    auto f = vBounds().removeFromBottom (22);
    g.setColour (juce::Colours::white.withAlpha (0.14f)); g.fillRect (f.getX(), f.getY(), f.getWidth(), 1);
    const auto t = proc.instance().telemetry();
    g.setFont (mono (9.5f)); g.setColour (C::muted);
    g.drawText ("recon " + juce::String (st.recon.load(), 4) + "   kl " + juce::String (st.kl.load(), 3) + "   lr " + juce::String (st.lr.load(), 5)
                + "   nll " + juce::String (st.gruNll.load(), 3) + "   replay " + juce::String (st.replaySize.load()) + "   surprise " + juce::String ((int) (t.surprise * 100))
                + "%   in " + juce::String ((int) t.inLoud) + " db   f0 " + juce::String ((int) t.f0) + " hz   " + noteName (t.f0), f.reduced (12, 0), juce::Justification::centredLeft);
    // on every page: the output peak (held), and whether anything clipped (the gain page has the whole chain)
    const juce::String outS = "out " + (outHold > -100 ? juce::String (outHold, 1) : juce::String ("-inf")) + " dbfs"
                            + (t.gReduction > 0.05f ? "   limiting " + juce::String (t.gReduction, 1) + " db" : juce::String())
                            + (t.gOutOvers > 0 ? juce::String ("   CLIPPED ") + juce::String ((juce::int64) t.gOutOvers) : juce::String ("   no clipping"));
    g.setColour (t.gOutOvers > 0 ? juce::Colours::white : C::text2);
    g.drawText (outS, f.reduced (12, 0), juce::Justification::centredRight);
    g.setColour (C::muted);
    g.drawText (juce::String (proc.brain().folder()).replace (juce::File::getSpecialLocation (juce::File::userHomeDirectory).getFullPathName(), "~"),
                f.reduced (12, 0).withTrimmedRight ((int) textWidth (mono (9.5f), outS) + 24), juce::Justification::centredRight);

    {   // (1.3) the network's health, centred in the footer on every page: click for the panel. A filled square:
        // working; hollow: recovered or needs attention; crossed: not working
        const auto hs = ui::healthStatus (proc);
        const juce::String w = hs.word + (hs.level == 1 ? " (recovered)" : "");
        const float ww = textWidth (mono (9.5f), w);
        healthArea = juce::Rectangle<int> ((int) ((float) vWidth() / 2 - (ww + 16) / 2), f.getY() + 2, (int) ww + 18, f.getHeight() - 3);
        g.setFont (mono (9.5f)); g.setColour (hs.level >= 2 ? juce::Colours::white : C::text2);
        g.drawText (w, healthArea.withTrimmedLeft (14), juce::Justification::centredLeft);
        const juce::Rectangle<float> m ((float) healthArea.getX() + 2, (float) healthArea.getCentreY() - 3, 6.0f, 6.0f);
        g.setColour (juce::Colours::white);
        if (hs.level == 0) g.fillRect (m); else g.drawRect (m, 1.0f);
        if (hs.level == 3) { g.drawLine (m.getX(), m.getY(), m.getRight(), m.getBottom()); g.drawLine (m.getRight(), m.getY(), m.getX(), m.getBottom()); }
        if (healthView && healthView->isVisible()) { g.setColour (juce::Colours::white.withAlpha (0.5f)); g.fillRect ((float) healthArea.getX(), (float) healthArea.getY(), (float) healthArea.getWidth(), 1.0f); }
    }
    // "stargate jump" after recalling a memory
    if (memories && memories->jumped > 0.01f)
    {
        // a strobe of horizontal scan lines, thinning out
        const float a = memories->jumped;
        juce::Random rnd ((juce::int64) (a * 997));
        for (int y = 0; y < vHeight(); y += 3) if (rnd.nextFloat() < a * 0.6f) { g.setColour (juce::Colours::white.withAlpha (a * 0.7f)); g.fillRect (0, y, vWidth(), 1 + rnd.nextInt (2)); }
    }
}

void Editor::mouseDown (const juce::MouseEvent& e)
{
    const auto pos = (e.position / uiScale).toInt();
    for (int k : tabOrder()) if (tabArea[k].contains (pos)) { setPage (k); return; }
    if (healthView && healthArea.contains (pos)) { healthView->setVisible (! healthView->isVisible()); if (healthView->isVisible()) healthView->toFront (false); repaint(); return; }
}

void Editor::filesDropped (const juce::StringArray& files, int, int)
{
    dragOver = false;
    const auto mods = juce::ModifierKeys::getCurrentModifiers();
    if (mods.isShiftDown()) proc.trainOnFiles (files);
    else proc.addFiles (files, mods.isAltDown());
    if (page != 4) setPage (4);
    repaint();
}

void Editor::timerCallback()
{
    ++tick;
    const auto t = proc.instance().telemetry();
    for (int k = 0; k < (int) layerRows.size(); ++k) { layerRows[(size_t) k]->sel.weight = t.weights[k]; layerRows[(size_t) k]->sel.repaint(); }
    if (page == 0) { scan->repaint(); latent->repaint(); }
    if (page == 1) { if (tick % 10 == 0) net->refresh(); net->repaint(); }
    if (page == 4) { jobList->repaint(); offlineView->repaint(); }
    if (page == 5 && sphere) { sphere->repaint(); gonio->repaint(); spatFeat->repaint(); if (roomView && tick % 2 == 0) roomView->repaint(); }
    if (page == kLab) for (auto* c : pages[kLab]) c->repaint();
    if (page == kGain) gainView->repaint();
    if (page == kTime) { timeline->repaint(); snapStrip->repaint(); }
    if (page == 2 && tick % 4 == 0) { repaintV (panels[2][2]); if (impulseView) impulseView->repaint(); }
    if (page == kRadio && radioView) radioView->repaint();
    if (tick % 20 == 0) refreshBadges();   // (a weather map set from anywhere shows on its control)
    if (healthView && healthView->isVisible() && tick % 4 == 0) healthView->repaint();
    if (tick % 10 == 0) repaintV (healthArea.expanded (4));
    if (page == 3 && storyView && tick % 2 == 0) storyView->repaint();
    for (auto& gh : ghosts)
    {
        if (! gh.c->isVisible()) continue;
        const float v = proc.effectiveValue (gh.index);
        float* target = gh.kind == 0 ? &static_cast<ParamBar*> (gh.c)->ghost : gh.kind == 1 ? &static_cast<ChoiceRow*> (gh.c)->ghost
                      : gh.kind == 2 ? &static_cast<ParamToggle*> (gh.c)->ghost : &static_cast<ChoiceMenu*> (gh.c)->ghost;
        if (std::abs (*target - v) > 0.002f) { *target = v; gh.c->repaint(); }
    }
    // the output peak, held, for the footer on every page
    if (t.gOutPeak >= outHold) { outHold = t.gOutPeak; outHoldAge = 0; } else if (++outHoldAge > 30) outHold = std::max (-120.0f, outHold - 0.6f);
    repaintV (vBounds().removeFromBottom (22));
    if (memories->jumped > 0) { memories->jumped = std::max (0.0f, memories->jumped - 0.05f); repaint(); }
    if (page != 0) space->repaint();
    // the brain changed size (here, or in another instance or process on the same folder): its own memories, its network
    if (const auto ep = proc.brain().architectureEpoch(); ep != seenArchEpoch) { seenArchEpoch = ep; memories->refresh(); if (page == 1) net->refresh(); }
}

bool Editor::keyPressed (const juce::KeyPress& k)
{
    if (k == juce::KeyPress (juce::KeyPress::F11Key) || k == juce::KeyPress ('f', juce::ModifierKeys::commandModifier | juce::ModifierKeys::ctrlModifier, 0))
    { toggleFullScreen(); return true; }
    return false;
}

void Editor::toggleFullScreen()
{
    if (proc.wrapperType != juce::AudioProcessor::wrapperType_Standalone) return;
    if (auto* w = dynamic_cast<juce::ResizableWindow*> (getTopLevelComponent()))
        w->setFullScreen (! w->isFullScreen());
}

float Editor::shotScale()
{
    // NS_SHOT_SCALE=3: screenshots drawn at three times the pixels (the video manual zooms in; the editor draws vectors)
    const auto s = juce::SystemStats::getEnvironmentVariable ("NS_SHOT_SCALE", "1").getFloatValue();
    return s >= 1.0f && s <= 8.0f ? s : 1.0f;
}

bool Editor::snapshot (Processor& p, int pg, const juce::File& png, int radioView, int w, int h)
{
    Editor ed (p);
    ed.setSize (w > 0 ? w : 1280, h > 0 ? h : 800);
    ed.setPage (pg);
    if (radioView >= 0) if (auto* rv = dynamic_cast<ui::RadioView*> (ed.radioView)) rv->setView (radioView);
    ed.map->refreshNow();
    auto img = ed.createComponentSnapshot (ed.getLocalBounds(), true, shotScale());
    // (every control inside the window, at any size)
    for (auto* c : ed.getChildren())
        if (c->isVisible() && ! ed.getLocalBounds().expanded (2).contains (ed.getLocalArea (c, c->getLocalBounds())))
        { std::fprintf (stderr, "outside: %s %s in %s\n", typeid (*c).name(), ed.getLocalArea (c, c->getLocalBounds()).toString().toRawUTF8(), ed.getLocalBounds().toString().toRawUTF8()); return false; }
    png.deleteFile();
    juce::FileOutputStream os (png);
    return os.openedOk() && juce::PNGImageFormat().writeImageToStream (img, os);
}

juce::AudioProcessorEditor* Processor::createEditor() { return new Editor (*this); }
} // namespace ns
