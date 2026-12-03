// Neurosonde (1.3 words) — the notes page's other three views, over its centre panel: describe (the network says what it
// plays, in the lexicon's words), sources (outside text into the words: files, feeds, the forecast discussion, SAME
// headers, the journal, speech, the decoded-text inbox) and lexicon (the personal lexicon: what the journal taught the
// words, compared with the built-in one). Four tabs in the panel's title row; "notes" leaves the notes editor as it was.
// Black and white only: things are told apart by brightness, solid vs hollow and dashes; Inter and IBM Plex Mono Light.
#pragma once
#include "Widgets.h"
#include "ScenesView.h"
#include "../Plugin.h"
#include "../words/WordsHub.h"
#include <optional>

namespace ns::ui
{
/** a value bar like ParamBar, bound to a getter / setter instead of a parameter */
class ValueBar : public juce::Component
{
public:
    ValueBar (juce::String label, float low, float high, std::function<float()> get, std::function<void (float)> set, std::function<juce::String (float)> fmt = {})
        : name (std::move (label)), lo (low), hi (high), getter (std::move (get)), setter (std::move (set)), format (std::move (fmt)) { setRepaintsOnMouseActivity (true); }
    juce::String name;
    std::optional<float> resetTo;
    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();
        auto top = r.removeFromTop (r.getHeight() * 0.5f);
        const float val = getter ? getter() : lo, v = juce::jlimit (0.0f, 1.0f, (val - lo) / (hi - lo));
        g.setFont (font (11)); g.setColour (isMouseOverOrDragging() ? C::text : C::text2);
        g.drawText (name, top.reduced (2, 0), juce::Justification::bottomLeft);
        g.setFont (mono (10.5f)); g.setColour (C::text);
        g.drawText (format ? format (val) : juce::String (val, 2), top.reduced (2, 0), juce::Justification::bottomRight);
        auto tr = r.reduced (2, 0).withTrimmedTop (4).withHeight (7);
        const int n = juce::jmax (10, (int) (tr.getWidth() / 3));
        for (int k = 0; k <= n; ++k)
        {
            const float x = tr.getX() + tr.getWidth() * k / n, f = (float) k / n; const bool lit = f <= v + 1e-4f;
            const float h = k % 10 == 0 ? 7.0f : k % 5 == 0 ? 4.5f : 2.5f;
            g.setColour (lit ? juce::Colours::white.withAlpha (0.92f) : juce::Colours::white.withAlpha (0.16f));
            g.fillRect (x, tr.getBottom() - (lit ? juce::jmax (h, 4.5f) : h), 1.0f, lit ? juce::jmax (h, 4.5f) : h);
        }
        g.setColour (juce::Colours::white); g.fillRect (tr.getX() + tr.getWidth() * v - 0.5f, tr.getY() - 3, 1.5f, tr.getHeight() + 3);
    }
    void mouseDown (const juce::MouseEvent& e) override { set (e); }
    void mouseDrag (const juce::MouseEvent& e) override { set (e); }
    void mouseDoubleClick (const juce::MouseEvent&) override { if (setter && resetTo) setter (*resetTo); repaint(); }
private:
    void set (const juce::MouseEvent& e) { if (setter) setter (lo + (hi - lo) * juce::jlimit (0.0f, 1.0f, (e.position.x - 2) / (float) juce::jmax (1, getWidth() - 4))); repaint(); }
    float lo, hi; std::function<float()> getter; std::function<void (float)> setter; std::function<juce::String (float)> format;
};

/** one line of text in a prompt (may be left empty) */
inline void askText (const juce::String& title, const juce::String& message, const juce::String& initial, std::function<void (const juce::String&)> done)
{
    auto* w = new juce::AlertWindow (title, message, juce::MessageBoxIconType::NoIcon);
    w->addTextEditor ("text", initial);
    if (auto* te = w->getTextEditor ("text")) te->setSize (520, te->getHeight());
    w->addButton ("ok", 1, juce::KeyPress (juce::KeyPress::returnKey)); w->addButton ("cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    w->enterModalState (true, juce::ModalCallbackFunction::create ([w, done] (int r) { if (r == 1) done (w->getTextEditorContents ("text").trim()); }), true);
}

//==============================================================================
class WordsView : public juce::Component, private juce::Timer
{
public:
    static constexpr int kTitle = 22;
    WordsView (Processor& p, juce::Component* notesEditor) : proc (p), hub (p.wordsHub()), notes (notesEditor)
    {
        setInterceptsMouseClicks (true, true);
        buildSources(); buildLexicon();
        setMode (hub.panel);
        startTimerHz (8);
    }
    ~WordsView() override { stopTimer(); }

    int mode() const { return modeNow; }
    /** where a tab is (tests click it): 0 notes, 1 describe, 2 sources, 3 lexicon */
    juce::Point<float> tabCentre (int k) const { return tabRect (juce::jlimit (0, 3, k)).getCentre().toFloat(); }
    void setMode (int m)
    {
        modeNow = juce::jlimit (0, 3, m); hub.panel = modeNow;
        for (auto* c : srcComps) c->setVisible (modeNow == 2);
        for (auto* c : lexComps) c->setVisible (modeNow == 3);
        if (notes) notes->setEnabled (modeNow == 0);
        setOpaque (false);
        resized(); repaint();
        if (modeNow == 3) refreshLearned();
    }
    /** in the notes view only the tabs take the mouse (the editor underneath gets the rest) */
    bool hitTest (int x, int y) override { return modeNow != 0 || (y < kTitle && tabsArea().contains (x, y)); }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds();
        if (modeNow != 0)
        {
            g.setColour (juce::Colours::black); g.fillRect (r);
            static const char* titles[] = { "patch notes", "the network describes", "text sources", "your lexicon" };
            drawWindow (g, r, titles[modeNow], true, {}, 0x31);
        }
        paintTabs (g);
        auto body = r.withTrimmedTop (kTitle + 8).reduced (12, 0).withTrimmedBottom (8);
        if (modeNow == 1) paintDescribe (g, body);
        if (modeNow == 2) paintSources (g, body);
        if (modeNow == 3) paintLexicon (g, body);
    }
    void resized() override
    {
        auto body = getLocalBounds().withTrimmedTop (kTitle + 8).reduced (12, 0).withTrimmedBottom (8);
        if (modeNow == 2) layoutSources (body);
        if (modeNow == 3) layoutLexicon (body);
    }
    void mouseDown (const juce::MouseEvent& e) override
    {
        const auto p = e.getPosition();
        for (int k = 0; k < 4; ++k) if (tabRect (k).contains (p)) { setMode (k); return; }
        if (modeNow == 3)
        {
            for (auto& [r, key] : learnedRows) if (r.contains (p)) { select (key); return; }
            if (mapArea.contains (p)) { pickOnMap (p.toFloat()); return; }
        }
    }
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        if (modeNow == 3 && listArea.contains (e.getPosition())) { listScroll = juce::jlimit (0, std::max (0, (int) learned.size() - 4), listScroll - (w.deltaY > 0 ? 1 : -1)); repaint(); }
    }

private:
    Processor& proc; WordsHub& hub; juce::Component* notes; int modeNow = 0;
    std::vector<juce::Component*> srcComps, lexComps;
    std::vector<std::unique_ptr<juce::Component>> owned;
    template <typename T, typename... A> T* add (std::vector<juce::Component*>& list, A&&... a)
    {
        auto c = std::make_unique<T> (std::forward<A> (a)...); auto* raw = c.get();
        addChildComponent (*raw); list.push_back (raw); owned.push_back (std::move (c)); return raw;
    }
    void timerCallback() override
    {
        if (! isShowing() || modeNow == 0) return;
        if (modeNow == 3 && hub.personal().get() != shownLex) refreshLearned();
        repaint();
    }

    // ---- tabs ---------------------------------------------------------------------------------------------------------
    static const char* tabName (int k) { static const char* n[] = { "notes", "describe", "sources", "lexicon" }; return n[k]; }
    juce::Rectangle<int> tabsArea() const
    {
        int w = 0; for (int k = 0; k < 4; ++k) w += (int) textWidth (mono (10), tabName (k)) + 14 + (k ? 4 : 0);
        return { (getWidth() - w) / 2, 0, w, kTitle };
    }
    juce::Rectangle<int> tabRect (int k) const
    {
        int x = tabsArea().getX();
        for (int i = 0; i < k; ++i) x += (int) textWidth (mono (10), tabName (i)) + 14 + 4;
        return { x, 3, (int) textWidth (mono (10), tabName (k)) + 14, kTitle - 6 };
    }
    void paintTabs (juce::Graphics& g)
    {
        for (int k = 0; k < 4; ++k)
        {
            const auto r = tabRect (k).toFloat();
            if (k == modeNow) { g.setColour (juce::Colours::white); g.fillRect (r); }
            else { g.setColour (juce::Colours::white.withAlpha (0.25f)); g.drawRect (r, 1.0f); }
            g.setFont (mono (10)); g.setColour (k == modeNow ? juce::Colours::black : C::text2);
            g.drawText (tabName (k), r, juce::Justification::centred);
        }
    }

    // ---- shared drawing -----------------------------------------------------------------------------------------------
    static void caption (juce::Graphics& g, juce::Rectangle<int>& r, const juce::String& t)
    {
        auto c = r.removeFromTop (14);
        g.setFont (mono (9.5f)); g.setColour (C::muted); g.drawText (t, c, juce::Justification::centredLeft);
        g.setColour (juce::Colours::white.withAlpha (0.12f)); g.fillRect (c.getX(), c.getBottom() - 1, c.getWidth(), 1);
        r.removeFromTop (4);
    }
    /** a bipolar bar: solid to the right of the centre for +, hollow to the left for - */
    static void bipolar (juce::Graphics& g, juce::Rectangle<float> bar, float v, bool dim = false)
    {
        g.setColour (juce::Colours::white.withAlpha (0.12f)); g.fillRect (bar.getCentreX(), bar.getY() - 2, 1.0f, bar.getHeight() + 4);
        g.fillRect (bar.getX(), bar.getCentreY(), bar.getWidth(), 0.5f);
        v = juce::jlimit (-1.0f, 1.0f, v); const float w = bar.getWidth() * 0.5f * std::abs (v);
        g.setColour (juce::Colours::white.withAlpha (dim ? 0.45f : 1.0f));
        if (v >= 0) g.fillRect (bar.getCentreX(), bar.getY(), w, bar.getHeight());
        else g.drawRect (bar.getCentreX() - w, bar.getY(), w, bar.getHeight(), 1.0f);
    }
    static juce::String u8 (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }

    // ===================================================================================================================
    // describe
    void paintDescribe (juce::Graphics& g, juce::Rectangle<int> r)
    {
        const auto& d = hub.description();
        g.setFont (font (11)); g.setColour (C::text2);
        g.drawFittedText ("an approximate interpretation: what the network decodes, read through the lexicon's words. it is not an objective account of the sound.",
                          r.removeFromTop (28), juce::Justification::topLeft, 2);
        r.removeFromTop (4);
        // the line
        g.setFont (font (16, 1)); g.setColour (d.valid ? C::text : C::muted);
        g.drawText (d.valid ? u8 (d.line) : juce::String ("silence: nothing to describe"), r.removeFromTop (24), juce::Justification::centred);
        r.removeFromTop (8);
        const int half = (r.getWidth() - 20) / 2;
        // row 1: closest words | measured axes
        {
            auto row = r.removeFromTop (204); r.removeFromTop (10);
            auto L = row.removeFromLeft (half); row.removeFromLeft (20); auto R = row;
            caption (g, L, "closest words  (cosine similarity)");
            for (size_t i = 0; i < 8; ++i)
            {
                auto line = L.removeFromTop (22);
                if (i >= d.words.size()) continue;
                const auto& [w, s] = d.words[i];
                g.setFont (font (i == 0 ? 15.0f : 13.0f, i == 0 ? 1 : 0)); g.setColour (i == 0 ? C::text : C::text2);
                g.drawText (u8 (w), line.removeFromLeft (line.getWidth() / 2), juce::Justification::centredLeft);
                g.setFont (mono (10)); g.setColour (C::text); g.drawText (juce::String (s, 2), line.removeFromRight (34), juce::Justification::centredRight);
                auto bar = line.reduced (4, 8).toFloat();
                g.setColour (juce::Colours::white.withAlpha (0.14f)); g.fillRect (bar.withHeight (1.0f).withY (bar.getCentreY()));
                g.setColour (juce::Colours::white.withAlpha (i == 0 ? 1.0f : 0.7f)); g.fillRect (bar.withWidth (bar.getWidth() * juce::jlimit (0.0f, 1.0f, s)));
            }
            caption (g, R, "measured axes  (13 of 35: the rest are not guessed)");
            for (int a = 0; a < words::kAxes; ++a)
            {
                if (! words::describe::measurable (a)) continue;
                auto line = R.removeFromTop (14);
                g.setFont (mono (9.5f)); g.setColour (d.heard.mask[(size_t) a] ? C::text2 : C::muted);
                g.drawText (words::axisName (a), line.removeFromLeft (60), juce::Justification::centredLeft);
                g.setColour (C::muted); g.drawText (words::describe::measuredFrom (a), line.removeFromRight (150), juce::Justification::centredRight, true);
                bipolar (g, line.toFloat().reduced (4, 3), d.heard.mask[(size_t) a] ? d.heard.axes[(size_t) a] : 0.0f);
            }
        }
        // row 2: latent | map
        {
            auto row = r.removeFromTop (150); r.removeFromTop (10);
            auto L = row.removeFromLeft (half); row.removeFromLeft (20); auto R = row;
            caption (g, L, "latent z  (16 dimensions; the four furthest from 0 named)");
            const auto t = proc.instance().telemetry();
            auto cells = L.removeFromTop (96);
            const float cw = cells.getWidth() / 16.0f;
            for (int j = 0; j < kZ; ++j)
            {
                auto col = juce::Rectangle<float> (cells.getX() + j * cw + 2, (float) cells.getY(), cw - 4, (float) cells.getHeight());
                g.setColour (juce::Colours::white.withAlpha (0.1f)); g.fillRect (col.getX(), col.getCentreY(), col.getWidth(), 1.0f);
                const float v = juce::jlimit (-2.5f, 2.5f, t.z[j]) / 2.5f, h = col.getHeight() * 0.5f * std::abs (v);
                bool named = false; for (auto& [k, val] : d.latent) if (k == j) named = true;
                g.setColour (juce::Colours::white.withAlpha (named ? 1.0f : 0.5f));
                if (v >= 0) g.fillRect (col.getX(), col.getCentreY() - h, col.getWidth(), h); else g.drawRect (col.getX(), col.getCentreY(), col.getWidth(), h, 1.0f);
                g.setFont (mono (8.5f)); g.setColour (named ? C::text : C::muted);
                g.drawText (juce::String (j), juce::Rectangle<float> (col.getX() - 2, (float) cells.getBottom() + 1, col.getWidth() + 4, 10), juce::Justification::centred);
            }
            L.removeFromTop (14);
            juce::String lz; for (auto& [k, val] : d.latent) lz << "z" << k << " " << (val >= 0 ? "+" : "") << juce::String (val, 2) << "   ";
            g.setFont (mono (9.5f)); g.setColour (C::text2); g.drawText (lz, L.removeFromTop (14), juce::Justification::centredLeft);
            caption (g, R, "the map  (16 x 16; the output's node solid, the input's hollow)");
            auto m = R.removeFromLeft (std::min (R.getHeight(), 128)).toFloat();
            const float c = m.getWidth() / kSom;
            for (int n = 0; n < kSom * kSom; ++n)
            {
                const auto cell = juce::Rectangle<float> (m.getX() + (n % kSom) * c, m.getY() + (n / kSom) * c, c - 1, c - 1);
                const bool out = n == d.bmu, in = n == d.inputBmu;
                const bool word = std::find (hub.wordNodes.begin(), hub.wordNodes.end(), n) != hub.wordNodes.end();
                g.setColour (juce::Colours::white.withAlpha (0.07f)); g.fillRect (cell);
                if (word) { g.setColour (juce::Colours::white.withAlpha (0.55f)); g.fillEllipse (cell.reduced (c * 0.3f)); }
                if (in) { g.setColour (juce::Colours::white); g.drawRect (cell.expanded (1.0f), 1.0f); }
                if (out) { g.setColour (juce::Colours::white); g.fillRect (cell); }
            }
            R.removeFromLeft (12);
            auto kv = [&] (const juce::String& k, const juce::String& v)
            { auto rr = R.removeFromTop (14); g.setFont (mono (9.5f)); g.setColour (C::muted); g.drawText (k, rr.removeFromLeft (70), juce::Justification::centredLeft); g.setColour (C::text); g.drawText (v, rr, juce::Justification::centredLeft, true); };
            auto nodeName = [] (int n) { return n >= 0 ? juce::String::toHexString (n).paddedLeft ('0', 3) + " (r" + juce::String (n / kSom) + " c" + juce::String (n % kSom) + ")" : juce::String ("-"); };
            kv ("output", nodeName (d.bmu)); kv ("input", nodeName (d.inputBmu)); kv ("map error", juce::String (d.qErr, 3));
            juce::String here; for (auto& [w, s] : hub.nodeWords (d.bmu, 3)) here << (here.isEmpty() ? "" : ", ") << u8 (w);
            kv ("written here", here.isNotEmpty() ? here : juce::String ("(no words yet)"));
            juce::String near;
            if (d.bmu >= 0)
                for (int dn : { -kSom, kSom, -1, 1 })
                {
                    const int nb = d.bmu + dn;
                    if (nb < 0 || nb >= kSom * kSom || ((dn == -1 || dn == 1) && nb / kSom != d.bmu / kSom)) continue;
                    for (auto& [w, s] : hub.nodeWords (nb, 1)) if (! near.contains (u8 (w))) near << (near.isEmpty() ? "" : ", ") << u8 (w);
                }
            kv ("next to it", near.isNotEmpty() ? near : juce::String ("-"));
            kv ("these words", hub.wordNodes.empty() ? juce::String ("written nowhere on the map yet") : "written at " + juce::String ((int) hub.wordNodes.size()) + " nodes (dots)");
        }
        // row 3: confidence, engines
        {
            auto row = r.removeFromTop (34); r.removeFromTop (8);
            caption (g, row, "confidence  =  presence x best similarity / (1 + map error)");
            auto bar = row.removeFromLeft (half).toFloat().reduced (0, 4);
            g.setColour (juce::Colours::white.withAlpha (0.14f)); g.drawRect (bar, 1.0f);
            g.setColour (juce::Colours::white); g.fillRect (bar.withWidth (bar.getWidth() * juce::jlimit (0.0f, 1.0f, d.confidence)).reduced (1));
            row.removeFromLeft (20);
            juce::String eng; for (auto& [e, s] : d.engines) eng << (eng.isEmpty() ? "" : ",  ") << words::engineName (e) << " " << juce::roundToInt (s * 100) << "%";
            g.setFont (mono (9.5f)); g.setColour (C::text2);
            g.drawText (juce::String (d.confidence, 2) + "   heard: " + (eng.isNotEmpty() ? eng : juce::String ("-")), row, juce::Justification::centredLeft, true);
        }
        // row 4: over time
        {
            caption (g, r, "over time  (one column a second; solid +, hollow -; the line: how much the description changed)");
            const auto& H = hub.history().items;
            auto lab = r.removeFromBottom (14);
            auto plot = r.withTrimmedLeft (60);
            std::vector<int> axesShown; for (int a = 0; a < words::kAxes; ++a) if (words::describe::measurable (a)) axesShown.push_back (a);
            const int rows = (int) axesShown.size();
            auto change = plot.removeFromTop (28); plot.removeFromTop (4);
            const float rh = (float) plot.getHeight() / rows;
            const int cols = std::max (1, plot.getWidth() / 5);
            const int n0 = std::max (0, (int) H.size() - cols);
            for (int i = 0; i < rows; ++i)
            {
                g.setFont (mono (8.5f)); g.setColour (C::muted);
                g.drawText (words::axisName (axesShown[(size_t) i]), juce::Rectangle<float> ((float) r.getX(), plot.getY() + i * rh, 58, rh), juce::Justification::centredLeft);
            }
            juce::Path curve; bool started = false; std::string lastTop; float lastLabelX = -1000;
            for (int k = n0; k < (int) H.size(); ++k)
            {
                const auto& it = H[(size_t) k];
                const float x = (float) plot.getX() + (k - n0) * 5.0f;
                for (int i = 0; i < rows && it.valid; ++i)
                {
                    const int a = axesShown[(size_t) i]; if (! it.mask[(size_t) a]) continue;
                    const float v = it.axes[(size_t) a];
                    const auto cell = juce::Rectangle<float> (x, plot.getY() + i * rh + 1, 4, rh - 2);
                    g.setColour (juce::Colours::white.withAlpha (0.15f + 0.85f * std::min (1.0f, std::abs (v))));
                    if (v >= 0) g.fillRect (cell); else g.drawRect (cell, 1.0f);
                }
                const float y = change.getBottom() - juce::jlimit (0.0f, 1.0f, it.change) * change.getHeight();
                if (! started) { curve.startNewSubPath (x + 2, y); started = true; } else curve.lineTo (x + 2, y);
                if (it.valid && it.top != lastTop && x - lastLabelX > 70)
                {
                    g.setColour (juce::Colours::white.withAlpha (0.35f)); g.fillRect (x, (float) change.getY(), 1.0f, (float) (plot.getBottom() - change.getY()));
                    g.setFont (mono (8.5f)); g.setColour (C::text2); g.drawText (u8 (it.top), juce::Rectangle<float> (x + 2, (float) lab.getY(), 80, 12), juce::Justification::centredLeft);
                    lastTop = it.top; lastLabelX = x;
                }
            }
            g.setColour (juce::Colours::white.withAlpha (0.12f)); g.drawRect (change.toFloat(), 1.0f);
            g.setColour (juce::Colours::white.withAlpha (0.9f)); g.strokePath (curve, juce::PathStrokeType (1.0f));
            g.setFont (mono (8.5f)); g.setColour (C::muted); g.drawText ("change", juce::Rectangle<int> (r.getX(), change.getY(), 58, change.getHeight()), juce::Justification::centredLeft);
        }
    }

    // ===================================================================================================================
    // sources
    struct SrcRow { CutButton* on = nullptr; ValueBar* influence = nullptr; ValueBar* rate = nullptr; CutButton* set = nullptr; CutButton* extra = nullptr; juce::Rectangle<int> text; };
    std::array<SrcRow, words::sources::kKinds> rows;
    ValueBar* amountBar = nullptr; ValueBar* wpmBar = nullptr; ValueBar* windowBar = nullptr; ValueBar* holdBar = nullptr;
    CutButton* alongBtn = nullptr; CutButton* condBtn = nullptr; CutButton* choiceBtn = nullptr; CutButton* clearBtn = nullptr;
    juce::Rectangle<int> wireArea;

    void buildSources()
    {
        amountBar = add<ValueBar> (srcComps, "sources steer", 0.0f, 1.5f, [this] { return hub.amount.load(); }, [this] (float v) { hub.amount = v; }, [] (float v) { return juce::String (juce::roundToInt (v * 100)) + "%"; });
        amountBar->resetTo = 0.6f;
        wpmBar = add<ValueBar> (srcComps, "reading speed", 30.0f, 400.0f, [this] { return hub.wpm.load(); }, [this] (float v) { hub.wpm = v; }, [] (float v) { return juce::String (juce::roundToInt (v)) + " wpm"; });
        windowBar = add<ValueBar> (srcComps, "attention", 1.0f, 64.0f, [this] { return hub.window.load(); }, [this] (float v) { hub.window = v; }, [] (float v) { return juce::String (juce::roundToInt (v)) + " words"; });
        holdBar = add<ValueBar> (srcComps, "fade after the last word", 0.0f, 300.0f, [this] { return hub.hold.load(); }, [this] (float v) { hub.hold = v; }, [] (float v) { return juce::String (juce::roundToInt (v)) + " s"; });
        alongBtn = add<CutButton> (srcComps, "read along"); alongBtn->setClickingTogglesState (true);
        alongBtn->onClick = [this] { hub.readAlong = alongBtn->getToggleState(); };
        condBtn = add<CutButton> (srcComps, "condition the network"); condBtn->setClickingTogglesState (true);
        condBtn->onClick = [this] { hub.condition = condBtn->getToggleState(); proc.setNotes (proc.notes); };
        choiceBtn = add<CutButton> (srcComps, "may switch engines"); choiceBtn->setClickingTogglesState (true);
        choiceBtn->onClick = [this] { hub.choices = choiceBtn->getToggleState(); };
        clearBtn = add<CutButton> (srcComps, "clear the wire"); clearBtn->onClick = [this] { hub.clearWire(); };
        for (int k = 0; k < words::sources::kKinds; ++k)
        {
            auto& r = rows[(size_t) k];
            r.on = add<CutButton> (srcComps, words::sources::kindName (k)); r.on->setClickingTogglesState (true);
            r.on->onClick = [this, k] { hub.setOn (k, rows[(size_t) k].on->getToggleState()); };
            r.influence = add<ValueBar> (srcComps, "influence", 0.0f, 1.0f, [this, k] { return hub.source (k).influence; }, [this, k] (float v) { hub.source (k).influence = v; },
                                         [] (float v) { return juce::String (juce::roundToInt (v * 100)) + "%"; });
            const bool speech = k == words::sources::kSpeech, same = k == words::sources::kSame;
            r.rate = add<ValueBar> (srcComps, speech ? "listens" : same ? "rate (at once)" : "rate", speech ? 0.0f : 0.1f, speech ? 6.0f : 12.0f,
                                    [this, k] { return hub.source (k).rate; }, [this, k] (float v) { hub.source (k).rate = v; hub.source (k).nextDue = 0; hub.source (k).nextPoll = 0; },
                                    [speech] (float v) { return speech && v < 0.05f ? juce::String ("asked") : juce::String (v, v < 1 ? 1 : 0) + "/min"; });
            if (k != words::sources::kNws && k != words::sources::kSame && k != words::sources::kJournal)
            { r.set = add<CutButton> (srcComps, "set..."); r.set->onClick = [this, k] { choosePath (k); }; }
            if (speech) { r.extra = add<CutButton> (srcComps, "listen"); r.extra->onClick = [this] { hub.listenSpeech(); }; }
            if (k == words::sources::kInbox) { r.extra = add<CutButton> (srcComps, "open"); r.extra->onClick = [this] { auto f = hub.source (words::sources::kInbox).path.isNotEmpty() ? juce::File (hub.source (words::sources::kInbox).path) : hub.defaultInbox(); f.createDirectory(); f.revealToUser(); }; }
        }
    }
    void syncSourceButtons()
    {
        alongBtn->setToggleState (hub.readAlong.load(), juce::dontSendNotification);
        condBtn->setToggleState (hub.condition, juce::dontSendNotification);
        choiceBtn->setToggleState (hub.choices.load(), juce::dontSendNotification);
        for (int k = 0; k < words::sources::kKinds; ++k) rows[(size_t) k].on->setToggleState (hub.source (k).on, juce::dontSendNotification);
    }
    void layoutSources (juce::Rectangle<int> r)
    {
        syncSourceButtons();
        r.removeFromTop (20);   // (the caption)
        const int half = (r.getWidth() - 20) / 2;
        {
            auto top = r.removeFromTop (36); r.removeFromTop (6);
            auto L = top.removeFromLeft (half); top.removeFromLeft (20); auto R = top;
            amountBar->setBounds (L.removeFromLeft ((L.getWidth() - 10) / 2)); L.removeFromLeft (10); holdBar->setBounds (L);
            wpmBar->setBounds (R.removeFromLeft ((R.getWidth() - 10) / 2)); R.removeFromLeft (10); windowBar->setBounds (R);
            auto b = r.removeFromTop (24); r.removeFromTop (14);
            auto bl = b.removeFromLeft (half); b.removeFromLeft (20); auto br = b;
            alongBtn->setBounds (bl.removeFromLeft ((bl.getWidth() - 8) / 2)); bl.removeFromLeft (8); clearBtn->setBounds (bl);
            condBtn->setBounds (br.removeFromLeft ((br.getWidth() - 8) / 2)); br.removeFromLeft (8); choiceBtn->setBounds (br);
        }
        r.removeFromTop (16);   // (the rows' caption)
        for (int k = 0; k < words::sources::kKinds; ++k)
        {
            auto& row = rows[(size_t) k];
            auto line = r.removeFromTop (46); r.removeFromTop (4);
            auto L = line.removeFromLeft (half); line.removeFromLeft (20); auto R = line;
            row.on->setBounds (L.removeFromLeft (128).withHeight (24));
            L.removeFromLeft (8); row.text = L;
            auto btns = R.removeFromRight (70);
            if (row.set) row.set->setBounds (btns.removeFromTop (21));
            btns.removeFromTop (4);
            if (row.extra) row.extra->setBounds (btns.removeFromTop (21));
            R.removeFromRight (10);
            row.influence->setBounds (R.removeFromLeft ((R.getWidth() - 10) / 2).withHeight (34)); R.removeFromLeft (10);
            row.rate->setBounds (R.withHeight (34));
        }
        r.removeFromTop (6);
        wireArea = r;
    }
    void paintSources (juce::Graphics& g, juce::Rectangle<int> r)
    {
        g.setFont (font (11)); g.setColour (C::text2);
        g.drawText ("outside text read by the same words as the notes, a second layer under them. nothing here runs on the audio thread.", r.removeFromTop (20), juce::Justification::topLeft, true);
        r.removeFromTop (80);
        caption (g, r, "source                       status, the last it gave                         influence  |  rate                       ");
        for (int k = 0; k < words::sources::kKinds; ++k)
        {
            const auto& s = hub.source (k); const auto& row = rows[(size_t) k];
            auto t = row.text;
            g.setFont (mono (9.5f)); g.setColour (s.error ? C::text : s.on ? C::text2 : C::muted);
            g.drawText ((s.error ? "! " : "") + s.status, t.removeFromTop (14), juce::Justification::centredLeft, true);
            g.setFont (font (10.5f)); g.setColour (s.on ? C::text : C::muted);
            g.drawFittedText (s.items > 0 ? juce::String (s.items) + "  " + s.last : juce::String (sourceHelp (k)), t.withHeight (30), juce::Justification::topLeft, 2);
            if (s.error) { g.setColour (juce::Colours::white); g.fillRect (row.on->getX() - 6, row.on->getY(), 2, row.on->getHeight()); }
        }
        // the wire
        auto w = wireArea;
        const auto c = hub.wireStory();
        const double pos = hub.wirePosition();
        juce::String head = "the wire  " + juce::String ((int) hub.wireItems().size()) + " items, " + juce::String (c ? c->size() : 0) + " words";
        if (c && c->size() > 0) head << (pos >= 0 ? "   reading " + juce::String (juce::jmin (c->size(), (int) pos + 1)) + " / " + juce::String (c->size()) : juce::String ("   whole"))
                                      << "   plays " << juce::roundToInt (hub.wireFade() * 100) << "%";
        caption (g, w, head);
        float axes[words::kAxes]; for (int a = 0; a < words::kAxes; ++a) axes[a] = hub.wireAxis (a);
        const auto desc = words::describeAxes (axes, 4);
        auto foot = w.removeFromBottom (16);
        g.setFont (font (11.5f, 1)); g.setColour (C::text2); g.drawText (desc.empty() ? juce::String ("(the wire is quiet)") : u8 (desc), foot, juce::Justification::centredLeft);
        if (! c || c->size() == 0) { g.setFont (font (11)); g.setColour (C::muted); g.drawFittedText ("turn a source on: its text arrives here at its rate, and is read along (or whole) like the notes.", w, juce::Justification::topLeft, 3); return; }
        // the words, the reading cursor inverted, each item starting on its own line with its source
        const int cur = pos >= 0 ? c->wordAt (pos) : -1;
        float x = (float) w.getX() + 54, y = (float) w.getY();
        const auto f = font (11.5f);
        const auto spans = words::sources::joinWire (hub.wireItems());
        size_t item = (size_t) -1;
        // show the end of the wire when it does not fit: start from the item that holds the cursor (or the last few)
        int firstWord = 0;
        {
            const int lines = std::max (1, (int) ((w.getHeight()) / 15));
            const int approxPerLine = std::max (4, (int) ((w.getWidth() - 54) / 52));
            const int visible = lines * approxPerLine;
            const int anchor = cur >= 0 ? cur : c->size() - 1;
            firstWord = std::max (0, anchor - visible / 2);
        }
        for (int i = firstWord; i < c->size(); ++i)
        {
            const auto& wd = c->words[(size_t) i];
            size_t s = 0; while (s + 1 < spans.spans.size() && wd.byteBegin >= spans.spans[s].end) ++s;
            if (s != item)
            {
                if (item != (size_t) -1 || i > firstWord) { x = (float) w.getX() + 54; y += 15; }
                item = s;
                if (y + 14 > w.getBottom()) break;
                g.setFont (mono (9)); g.setColour (C::muted);
                g.drawText (spans.spans.empty() ? "" : words::sources::kindTag (spans.spans[s].source), juce::Rectangle<float> ((float) w.getX(), y, 50, 14), juce::Justification::centredLeft);
            }
            const juce::String t = u8 (wd.text);
            const float tw = textWidth (f, t) + 5;
            if (x + tw > w.getRight()) { x = (float) w.getX() + 54; y += 15; }
            if (y + 14 > w.getBottom()) break;
            const auto cell = juce::Rectangle<float> (x - 1, y, tw - 2, 14);
            if (i == cur) { g.setColour (juce::Colours::white); g.fillRect (cell); }
            using K = words::WordKind;
            g.setColour (i == cur ? juce::Colours::black : wd.kind == K::Known ? C::text : wd.kind == K::Unknown ? C::text2 : C::muted);
            g.setFont (f); g.drawText (t, cell.withTrimmedLeft (1), juce::Justification::centredLeft);
            if (wd.negated) { g.setColour (i == cur ? juce::Colours::black : C::text2); g.fillRect (cell.getX(), cell.getCentreY(), cell.getWidth() - 2, 1.0f); }
            x += tw;
        }
    }
    static const char* sourceHelp (int k)
    {
        switch (k)
        {
            case words::sources::kFile:    return "a text file or a folder of them: read whole, then whatever is added";
            case words::sources::kRss:     return "rss or atom feeds (addresses or saved files): new items, fetched every 15 minutes";
            case words::sources::kNws:     return "the forecasters' discussion for the weather page's place (us only), section by section";
            case words::sources::kSame:    return "same headers decoded from a noaa weather radio relay (weather page): the event in words, at once";
            case words::sources::kJournal: return "your journal entries, one at a time, newest first";
            case words::sources::kSpeech:  return "speech to text by a local command you set (e.g. whisper.cpp): the last 8 s of the input";
            case words::sources::kInbox:   return "a folder an outside decoder writes into (wsjt-x all.txt, fldigi, 'cw: ...'): cw, ft8, rtty are not decoded here";
            default: return "";
        }
    }
    void choosePath (int k)
    {
        auto& s = hub.source (k);
        if (k == words::sources::kRss)
        {
            askText ("rss / atom feeds", "one or more feed addresses (or saved .xml files), separated by spaces", s.path, [this, k] (const juce::String& t) { hub.setPath (k, t); repaint(); });
            return;
        }
        if (k == words::sources::kSpeech)
        {
            askText ("speech to text", "a local command that prints the words of a wav file; {wav} is the file. e.g.  whisper-cli -m ~/models/ggml-base.en.bin -nt -np -f {wav}",
                     s.path, [this, k] (const juce::String& t) { hub.setPath (k, t); hub.source (k).error = false; repaint(); });
            return;
        }
        auto fc = std::make_shared<juce::FileChooser> (k == words::sources::kInbox ? "The decoded-text inbox: a folder (or one file) an outside decoder writes into" : "A text file, or a folder of them",
                                                       juce::File (s.path), "*.txt;*.md;*.log");
        fc->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::canSelectDirectories,
                         [this, fc, k] (const juce::FileChooser& c) { if (c.getResult() != juce::File()) { hub.setPath (k, c.getResult().getFullPathName()); repaint(); } });
    }

    // ===================================================================================================================
    // lexicon
    CutButton* keepBtn = nullptr; CutButton* useBtn = nullptr; CutButton* learnBtn = nullptr; CutButton* wholeBtn = nullptr;
    CutButton* exportBtn = nullptr; CutButton* importBtn = nullptr; CutButton* resetBtn = nullptr;
    juce::TextEditor* inspect = nullptr;
    struct Row { std::string key; int entry = -1; int uses = 0; float size = 0; };
    std::vector<Row> learned; int listScroll = 0; std::string selected; int selectedEntry = -1;
    std::vector<std::pair<juce::Rectangle<int>, std::string>> learnedRows;
    juce::Rectangle<int> listArea, detailArea, mapArea;
    const words::personal::PersonalLexicon* shownLex = nullptr;
    std::vector<juce::Point<float>> cloud; juce::Rectangle<float> cloudBounds;

    void buildLexicon()
    {
        keepBtn = add<CutButton> (lexComps, "keep learning"); keepBtn->setClickingTogglesState (true);
        keepBtn->onClick = [this] { hub.setLearning (keepBtn->getToggleState()); refreshLearned(); };
        useBtn = add<CutButton> (lexComps, "use my words"); useBtn->setClickingTogglesState (true);
        useBtn->onClick = [this] { hub.usePersonal = useBtn->getToggleState(); proc.setNotes (proc.notes); hub.rebuildWire(); };
        learnBtn = add<CutButton> (lexComps, "learn now"); learnBtn->onClick = [this] { hub.relearnNow(); refreshLearned(); };
        wholeBtn = add<CutButton> (lexComps, "whole journal"); wholeBtn->onClick = [this] { hub.learnFromWholeJournal(); refreshLearned(); };
        exportBtn = add<CutButton> (lexComps, "export...");
        exportBtn->onClick = [this]
        {
            auto fc = std::make_shared<juce::FileChooser> ("Export your lexicon", juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("neurosonde lexicon.txt"), "*.txt");
            fc->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::warnAboutOverwriting,
                             [this, fc] (const juce::FileChooser& c) { if (c.getResult() != juce::File()) hub.lexiconStatus = hub.exportPersonal (c.getResult()) ? "exported to " + c.getResult().getFileName() : juce::String ("could not export"); });
        };
        importBtn = add<CutButton> (lexComps, "import...");
        importBtn->onClick = [this]
        {
            auto fc = std::make_shared<juce::FileChooser> ("Import a lexicon (exported from neurosonde)", juce::File::getSpecialLocation (juce::File::userDocumentsDirectory), "*.txt");
            fc->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                             [this, fc] (const juce::FileChooser& c) { juce::String err; if (c.getResult() != juce::File() && ! hub.importPersonal (c.getResult(), err)) hub.lexiconStatus = "could not import: " + err; refreshLearned(); });
        };
        resetBtn = add<CutButton> (lexComps, "reset");
        resetBtn->onClick = [this]
        {
            auto opts = juce::MessageBoxOptions().withIconType (juce::MessageBoxIconType::WarningIcon).withTitle ("Back to the built-in vocabulary?")
                          .withMessage ("What the journal taught the words is forgotten (export it first to keep it). Entries written from now on teach them again.")
                          .withButton ("Reset", 1).withButton ("Cancel", 0);
            juce::AlertWindow::showAsync (opts, [this] (int r) { if (r == 1) { hub.resetPersonal(); refreshLearned(); } });
        };
        inspect = add<juce::TextEditor> (lexComps);
        inspect->setFont (font (13)); inspect->setColour (juce::TextEditor::backgroundColourId, juce::Colours::black);
        inspect->setColour (juce::TextEditor::textColourId, C::text); inspect->setColour (juce::TextEditor::outlineColourId, juce::Colours::white.withAlpha (0.3f));
        inspect->setColour (juce::TextEditor::focusedOutlineColourId, juce::Colours::white);
        inspect->setTextToShowWhenEmpty ("inspect a word...", C::muted);
        inspect->onReturnKey = [this] { int e = -1; const auto k = words::personal::keyFor (inspect->getText().trim().toLowerCase().toStdString(), &e); if (! k.empty()) { selected = k; selectedEntry = e; repaint(); } };
    }
    void refreshLearned()
    {
        auto P = hub.personal(); shownLex = P.get();
        learned.clear();
        if (P) for (auto& l : P->words()) learned.push_back ({ l.key, l.entry, l.uses, l.size() });
        std::stable_sort (learned.begin(), learned.end(), [] (const Row& a, const Row& b) { return a.size > b.size || (a.size == b.size && a.key < b.key); });
        if (selected.empty() && ! learned.empty()) { selected = learned[0].key; selectedEntry = learned[0].entry; }
        keepBtn->setToggleState (hub.learning(), juce::dontSendNotification);
        useBtn->setToggleState (hub.usePersonal, juce::dontSendNotification);
        repaint();
    }
public:
    /** (tests / screenshots) inspect a word */
    void select (const std::string& key) { selected = key; selectedEntry = words::Lexicon::get().find (key); repaint(); }
private:
    void layoutLexicon (juce::Rectangle<int> r)
    {
        refreshLearned();
        r.removeFromTop (20);
        auto top = r.removeFromTop (24); r.removeFromTop (6);
        const int bw = (top.getWidth() - 6 * 6) / 7;
        for (auto* b : { keepBtn, useBtn, learnBtn, wholeBtn, exportBtn, importBtn, resetBtn }) { b->setBounds (top.removeFromLeft (bw)); top.removeFromLeft (6); }
        r.removeFromTop (18);   // (the status line)
        const int half = (r.getWidth() - 20) / 2;
        auto mid = r.removeFromTop (std::min (360, r.getHeight() / 2 + 40)); r.removeFromTop (10);
        listArea = mid.removeFromLeft (half); mid.removeFromLeft (20); detailArea = mid;
        inspect->setBounds (listArea.getX(), listArea.getY() + 18, listArea.getWidth(), 22);
        mapArea = r;
    }
    void pickOnMap (juce::Point<float> p)
    {
        auto P = hub.personal(); if (! P) return;
        float best = 14 * 14; std::string pick; int entry = -1;
        for (auto& l : P->words())
        {
            const auto q = toMap (words::personal::Projection::get().at (P->learned (l.key, l.entry)));
            const float d = q.getDistanceSquaredFrom (p); if (d < best) { best = d; pick = l.key; entry = l.entry; }
        }
        if (! pick.empty()) { selected = pick; selectedEntry = entry; repaint(); }
    }
    juce::Point<float> toMap (std::pair<float, float> xy) const
    {
        const auto m = mapPlot();
        return { m.getX() + (xy.first - cloudBounds.getX()) / cloudBounds.getWidth() * m.getWidth(), m.getBottom() - (xy.second - cloudBounds.getY()) / cloudBounds.getHeight() * m.getHeight() };
    }
    juce::Rectangle<float> mapPlot() const { return mapArea.toFloat().withTrimmedTop (18).reduced (60, 8).withTrimmedBottom (12); }
    void buildCloud()
    {
        if (! cloud.empty()) return;
        const auto& L = words::Lexicon::get(); const auto& Pj = words::personal::Projection::get();
        std::vector<float> xs, ys;
        for (int e = 0; e < L.size(); ++e) { auto q = Pj.at (L.vec (e)); xs.push_back (q.first); ys.push_back (q.second); cloud.push_back ({ q.first, q.second }); }
        // the plane between the 2nd and 98th percentiles (a few far-out words would squeeze the rest into a dot)
        auto pct = [] (std::vector<float> v, float p) { if (v.empty()) return 0.0f; std::sort (v.begin(), v.end()); return v[(size_t) std::clamp ((int) (p * (float) (v.size() - 1)), 0, (int) v.size() - 1)]; };
        const float x0 = pct (xs, 0.02f), x1 = pct (xs, 0.98f), y0 = pct (ys, 0.02f), y1 = pct (ys, 0.98f);
        const float mx = 0.08f * (x1 - x0), my = 0.08f * (y1 - y0);
        cloudBounds = { x0 - mx, y0 - my, std::max (1e-3f, x1 - x0 + 2 * mx), std::max (1e-3f, y1 - y0 + 2 * my) };
    }
    void paintLexicon (juce::Graphics& g, juce::Rectangle<int> r)
    {
        auto P = hub.personal();
        g.setFont (font (11)); g.setColour (C::text2);
        g.drawText ("each word nudged toward the sounds it was written with: at most half way, 0.5 per axis, only on measured axes. the built-in lexicon is unchanged.",
                    r.removeFromTop (20), juce::Justification::topLeft, true);
        r.removeFromTop (30);
        g.setFont (mono (9.5f)); g.setColour (C::text2);
        g.drawText (hub.lexiconStatus + (hub.usePersonal ? juce::String() : juce::String ("   (the words read the built-in vocabulary now)")), r.removeFromTop (18), juce::Justification::centredLeft, true);
        // the learned words
        {
            auto L = listArea;
            caption (g, L, "learned words  " + juce::String ((int) learned.size()) + "  (largest change first; click to inspect)");
            L.removeFromTop (26);   // (the inspect box)
            learnedRows.clear();
            float maxSize = 1e-3f; for (auto& w : learned) maxSize = std::max (maxSize, w.size);
            if (learned.empty()) { g.setFont (font (11)); g.setColour (C::muted); g.drawFittedText ("nothing learned yet. save journal entries while the instrument plays: each keeps the sound it was written with, and its words learn from it.", L.removeFromTop (60), juce::Justification::topLeft, 4); }
            for (int i = listScroll; i < (int) learned.size() && L.getHeight() >= 18; ++i)
            {
                const auto& w = learned[(size_t) i];
                auto line = L.removeFromTop (18);
                learnedRows.push_back ({ line, w.key });
                const bool sel = w.key == selected;
                if (sel) { g.setColour (juce::Colours::white); g.fillRect (line); }
                g.setFont (font (12)); g.setColour (sel ? juce::Colours::black : w.entry >= 0 ? C::text : C::text2);
                g.drawText (u8 (w.key) + (w.entry < 0 ? "  *" : ""), line.removeFromLeft (line.getWidth() / 2).reduced (4, 0), juce::Justification::centredLeft);
                g.setFont (mono (9.5f)); g.drawText (juce::String (w.uses) + "x", line.removeFromLeft (30), juce::Justification::centredLeft);
                auto bar = line.reduced (4, 6).toFloat();
                g.setColour (sel ? juce::Colours::black : juce::Colours::white.withAlpha (0.8f)); g.fillRect (bar.withWidth (bar.getWidth() * w.size / maxSize));
            }
        }
        // the selected word: original vs learned
        {
            auto D = detailArea;
            int entry = selectedEntry; const std::string key = selected;
            const auto* l = P ? P->find (key) : nullptr;
            caption (g, D, key.empty() ? juce::String ("inspect a word") : "\"" + u8 (key) + "\"  " + (l ? juce::String (l->uses) + " entries" : juce::String ("not learned (built-in)")) + "   hollow tick: built-in   bar: learned");
            if (key.empty()) return;
            const words::Vec v0 = words::personal::builtinVec (entry, key);
            const words::Vec v1 = P ? P->learned (key, entry) : v0;
            auto axes = D.removeFromTop (18 * 11); D.removeFromTop (6);
            const int colW = (axes.getWidth() - 12) / 2;
            for (int a = 0; a < words::kAxes; ++a)
            {
                const int col = a / 18, row = a % 18;
                auto rr = juce::Rectangle<int> (axes.getX() + col * (colW + 12), axes.getY() + row * 11, colW, 10);
                g.setFont (mono (8.5f)); g.setColour (std::abs (v1[(size_t) a] - v0[(size_t) a]) > 1e-4f ? C::text : C::muted);
                g.drawText (words::axisName (a), rr.removeFromLeft (52), juce::Justification::centredLeft);
                auto bar = rr.toFloat().reduced (0, 2);
                bipolar (g, bar, v1[(size_t) a] / 1.25f, false);
                // the built-in value, where the word moved: a hollow tick
                if (std::abs (v1[(size_t) a] - v0[(size_t) a]) > 1e-4f)
                {
                    const float x0 = bar.getCentreX() + bar.getWidth() * 0.5f * juce::jlimit (-1.0f, 1.0f, v0[(size_t) a] / 1.25f);
                    g.setColour (juce::Colours::black); g.fillRect (x0 - 1.5f, bar.getY() - 2, 3.0f, bar.getHeight() + 4);
                    g.setColour (juce::Colours::white); g.drawRect (x0 - 1.5f, bar.getY() - 2, 3.0f, bar.getHeight() + 4, 1.0f);
                }
            }
            // engines that changed
            if (l)
            {
                std::vector<std::pair<float, int>> ev; for (int e = 0; e < words::kEngines; ++e) if (std::abs (l->dEng[(size_t) e]) > 1e-3f) ev.push_back ({ l->dEng[(size_t) e], e });
                std::sort (ev.begin(), ev.end(), [] (auto& x, auto& y) { return std::abs (x.first) > std::abs (y.first); });
                juce::String es; for (size_t i = 0; i < ev.size() && i < 5; ++i) es << (es.isEmpty() ? "" : ",  ") << words::engineName (ev[i].second) << " " << (ev[i].first >= 0 ? "+" : "") << juce::String (ev[i].first, 2);
                g.setFont (mono (9.5f)); g.setColour (C::text2); g.drawText ("engines  " + (es.isNotEmpty() ? es : juce::String ("unchanged")), D.removeFromTop (14), juce::Justification::centredLeft, true);
            }
            // nearest words, before and after
            D.removeFromTop (4);
            const auto before = words::personal::nearest (v0, 6, nullptr, key);
            const auto after = words::personal::nearest (v1, 6, P.get(), key);
            auto nb = D.removeFromTop (14 * 7);
            auto nl = nb.removeFromLeft (nb.getWidth() / 2), nr = nb;
            g.setFont (mono (9)); g.setColour (C::muted); g.drawText ("nearest, built-in", nl.removeFromTop (14), juce::Justification::centredLeft); g.drawText ("nearest, learned", nr.removeFromTop (14), juce::Justification::centredLeft);
            for (size_t i = 0; i < 6; ++i)
            {
                g.setFont (font (11));
                if (i < before.size()) { const bool kept = std::any_of (after.begin(), after.end(), [&] (auto& x) { return x.first == before[i].first; }); g.setColour (kept ? C::text2 : C::muted); g.drawText (u8 (before[i].first) + "  " + juce::String (before[i].second, 2), nl.removeFromTop (14), juce::Justification::centredLeft); }
                if (i < after.size()) { const bool fresh = ! std::any_of (before.begin(), before.end(), [&] (auto& x) { return x.first == after[i].first; }); g.setColour (fresh ? C::text : C::text2); g.drawText ((fresh ? "+ " : "") + u8 (after[i].first) + "  " + juce::String (after[i].second, 2), nr.removeFromTop (14), juce::Justification::centredLeft); }
            }
            if (l) { g.setFont (mono (9)); g.setColour (C::muted); g.drawText ("moved " + juce::String (l->size(), 3) + "  ·  cosine to its built-in meaning " + juce::String (words::personal::cosineAxes (v0, v1), 3), D.removeFromTop (14), juce::Justification::centredLeft); }
        }
        // how meanings moved: the lexicon on its two principal axes, each learned word an arrow from built-in to learned
        {
            buildCloud();
            auto M = mapArea;
            const auto& Pj = words::personal::Projection::get();
            caption (g, M, "how meanings moved  (the lexicon on its two main axes; hollow: built-in, solid: learned)");
            const auto plot = mapPlot();
            g.setColour (juce::Colours::white.withAlpha (0.12f)); g.drawRect (plot, 1.0f);
            g.setColour (juce::Colours::white.withAlpha (0.13f));
            for (auto& q : cloud) { const auto s = toMap ({ q.x, q.y }); if (plot.contains (s)) g.fillRect (s.x, s.y, 1.0f, 1.0f); }
            g.setFont (mono (8.5f)); g.setColour (C::muted);
            g.drawText (u8 (Pj.poles (0, false)) + "  <", juce::Rectangle<float> (plot.getX() - 58, plot.getCentreY() - 6, 56, 12), juce::Justification::centredRight);
            g.drawText (">  " + u8 (Pj.poles (0, true)), juce::Rectangle<float> (plot.getRight() + 2, plot.getCentreY() - 6, 58, 12), juce::Justification::centredLeft);
            g.drawText (u8 (Pj.poles (1, true)), juce::Rectangle<float> (plot.getCentreX() - 80, plot.getY() - 13, 160, 12), juce::Justification::centred);
            g.drawText (u8 (Pj.poles (1, false)), juce::Rectangle<float> (plot.getCentreX() - 80, plot.getBottom() + 1, 160, 12), juce::Justification::centred);
            if (! P) return;
            juce::Graphics::ScopedSaveState clip (g); g.reduceClipRegion (plot.toNearestInt().expanded (40, 0));
            std::vector<juce::Rectangle<float>> placed;
            int labels = 0;
            for (size_t i = 0; i < learned.size(); ++i)
            {
                const auto& w = learned[i];
                const auto a = toMap (Pj.at (words::personal::builtinVec (w.entry, w.key))), b = toMap (Pj.at (P->learned (w.key, w.entry)));
                const bool sel = w.key == selected;
                g.setColour (juce::Colours::white.withAlpha (sel ? 1.0f : 0.55f));
                g.drawLine ({ a, b }, sel ? 1.2f : 0.8f);
                g.drawEllipse (juce::Rectangle<float> (5, 5).withCentre (a), 1.0f);
                g.fillEllipse (juce::Rectangle<float> (sel ? 5.0f : 3.5f, sel ? 5.0f : 3.5f).withCentre (b));
                if (sel || (labels < 10 && i < 24))
                {
                    const auto box = juce::Rectangle<float> (textWidth (font (10.5f), u8 (w.key)) + 4, 12).withPosition (b.x + 5, b.y - 6);
                    bool clash = false; for (auto& q : placed) if (q.intersects (box)) clash = true;
                    if (clash && ! sel) continue;
                    placed.push_back (box); ++labels;
                    g.setColour (juce::Colours::black.withAlpha (0.75f)); g.fillRect (box);
                    g.setFont (font (10.5f, sel ? 1 : 0)); g.setColour (sel ? C::text : C::text2); g.drawText (u8 (w.key), box, juce::Justification::centredLeft);
                }
            }
        }
    }
};
} // namespace ns::ui
