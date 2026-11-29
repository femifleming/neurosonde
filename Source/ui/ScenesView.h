// Neurosonde — the scenes page's pieces: plain lists (presets, songs, journal, snapshots), the snapshot strip you drag
// from, and the timeline you drop snapshots on. Black and white: a selected row is a white bar, markers are white
// squares (hollow while dragged), the playhead a hairline, the morph between two markers a fading ramp.
#pragma once
#include "Widgets.h"
#include "../Plugin.h"

namespace ns::ui
{
/** ask for a name (async), then call back with it */
inline void askName (const juce::String& title, const juce::String& initial, std::function<void (const juce::String&)> done)
{
    auto* w = new juce::AlertWindow (title, {}, juce::MessageBoxIconType::NoIcon);
    w->addTextEditor ("name", initial);
    w->addButton ("ok", 1, juce::KeyPress (juce::KeyPress::returnKey)); w->addButton ("cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    w->enterModalState (true, juce::ModalCallbackFunction::create ([w, done] (int r)
    {
        const auto t = w->getTextEditorContents ("name").trim();
        if (r == 1 && t.isNotEmpty()) done (t);
    }), true);
}

/** a plain list: rows of a title and a muted second line; click selects, double-click activates, wheel scrolls */
class TextList : public juce::Component
{
public:
    struct Row { juce::String title, sub; bool marked = false; };
    std::function<std::vector<Row>()> source;
    std::function<void (int)> onActivate, onSelect;
    juce::String emptyText = "empty";
    int rowH = 30, selected = -1;
    void refresh() { rows = source ? source() : std::vector<Row> {}; if (selected >= (int) rows.size()) selected = (int) rows.size() - 1; scroll = juce::jlimit (0, std::max (0, (int) rows.size() - 1), scroll); repaint(); }
    void select (int i) { selected = i; repaint(); }
    int count() const { return (int) rows.size(); }
    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds();
        if (rows.empty()) { g.setColour (C::muted); g.setFont (font (11.5f)); g.drawFittedText (emptyText, r.reduced (2), juce::Justification::topLeft, 4); return; }
        for (int i = scroll; i < (int) rows.size() && r.getHeight() >= rowH; ++i)
        {
            auto row = r.removeFromTop (rowH);
            const bool sel = i == selected;
            if (sel) { g.setColour (juce::Colours::white); g.fillRect (row); }
            else if (i == hover) { g.setColour (C::hover); g.fillRect (row); }
            auto tr = row.reduced (6, 2);
            g.setColour (sel ? juce::Colours::black : C::text); g.setFont (font (12.5f));
            const bool twoLines = rows[(size_t) i].sub.isNotEmpty() && rowH >= 28;
            g.drawText ((rows[(size_t) i].marked ? juce::String::fromUTF8 ("■ ") : juce::String()) + rows[(size_t) i].title,
                        twoLines ? tr.removeFromTop (tr.getHeight() / 2 + 1) : tr, juce::Justification::centredLeft, true);
            if (twoLines) { g.setColour (sel ? juce::Colours::black.withAlpha (0.6f) : C::muted); g.setFont (mono (9.5f)); g.drawText (rows[(size_t) i].sub, tr, juce::Justification::centredLeft, true); }
        }
        if ((int) rows.size() * rowH > getHeight())
        {
            const float h = (float) getHeight(), frac = h / (float) (rows.size() * (size_t) rowH);
            g.setColour (juce::Colours::white.withAlpha (0.35f)); g.fillRect ((float) getWidth() - 2, h * (float) scroll * rowH / (float) (rows.size() * (size_t) rowH), 2.0f, h * frac);
        }
    }
    void mouseMove (const juce::MouseEvent& e) override { hover = scroll + e.y / rowH; repaint(); }
    void mouseExit (const juce::MouseEvent&) override { hover = -1; repaint(); }
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w) override
    { scroll = juce::jlimit (0, std::max (0, (int) rows.size() - getHeight() / rowH), scroll - (w.deltaY > 0 ? 1 : -1)); repaint(); }
    void mouseDown (const juce::MouseEvent& e) override
    {
        const int i = scroll + e.y / rowH;
        if (i < (int) rows.size()) { selected = i; if (onSelect) onSelect (i); repaint(); }
    }
    void mouseDoubleClick (const juce::MouseEvent& e) override { const int i = scroll + e.y / rowH; if (i < (int) rows.size() && onActivate) onActivate (i); }
private:
    std::vector<Row> rows; int scroll = 0, hover = -1;
};

/** the snapshots as numbered chips: click selects, double-click recalls, drag one onto the timeline */
class SnapshotStrip : public juce::Component
{
public:
    explicit SnapshotStrip (Processor& p) : proc (p) {}
    int selected = -1;
    std::function<void()> onChange;
    juce::Rectangle<int> chip (int i) const
    {
        const int cw = 132, ch = 34, cols = std::max (1, getWidth() / (cw + 6));
        return { (i % cols) * (cw + 6), (i / cols) * (ch + 6), cw, ch };
    }
    void paint (juce::Graphics& g) override
    {
        if (proc.snapshots.empty())
        { g.setColour (C::muted); g.setFont (font (11.5f)); g.drawFittedText ("no snapshots: 'capture' keeps what the knobs say now. drag a snapshot onto the timeline above to place it.", getLocalBounds(), juce::Justification::topLeft, 3); return; }
        for (int i = 0; i < (int) proc.snapshots.size(); ++i)
        {
            auto r = chip (i).toFloat();
            const bool sel = i == selected, playing = proc.sceneEngine().timelineIsActive() && currentSnap() == i;
            if (sel) { g.setColour (juce::Colours::white); g.fillRect (r); }
            else { g.setColour (juce::Colours::white.withAlpha (playing ? 0.8f : 0.25f)); g.drawRect (r, 1.0f); }
            g.setColour (sel ? juce::Colours::black : C::text2); g.setFont (mono (10));
            g.drawText (juce::String (i + 1).paddedLeft ('0', 2), r.reduced (6, 3).removeFromTop (12), juce::Justification::topLeft);
            g.setColour (sel ? juce::Colours::black : C::text); g.setFont (font (12));
            g.drawText (proc.snapshots[(size_t) i].name, r.reduced (6, 3).withTrimmedTop (12), juce::Justification::centredLeft, true);
        }
    }
    int at (juce::Point<int> p) const { for (int i = 0; i < (int) proc.snapshots.size(); ++i) if (chip (i).contains (p)) return i; return -1; }
    void mouseDown (const juce::MouseEvent& e) override { selected = at (e.getPosition()); dragFrom = selected; repaint(); if (onChange) onChange(); }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (dragFrom < 0 || e.getDistanceFromDragStart() < 6) return;
        if (auto* dc = juce::DragAndDropContainer::findParentDragContainerFor (this))
            if (! dc->isDragAndDropActive()) dc->startDragging ("snapshot:" + juce::String (dragFrom), this);
    }
    void mouseDoubleClick (const juce::MouseEvent& e) override { const int i = at (e.getPosition()); if (i >= 0) proc.recallSnapshot (i); }
private:
    int currentSnap() const
    {
        const int m = proc.sceneEngine().marker();
        std::vector<Marker> mk = proc.markers;
        return juce::isPositiveAndBelow (m, (int) mk.size()) ? mk[(size_t) m].snap : -1;
    }
    Processor& proc; int dragFrom = -1;
};

/** the timeline: bars across, snapshot markers on it, the playhead; morph shows as a ramp between markers */
class TimelineView : public juce::Component, public juce::DragAndDropTarget
{
public:
    explicit TimelineView (Processor& p) : proc (p) {}
    std::function<int()> selectedSnapshot;
    double beatsPerBar() const { return std::max (1.0, proc.timelineLengthBeats() / std::max (1.0f, proc.apvts.getRawParameterValue ("tllen")->load())); }
    double length() const { return std::max (1.0, proc.timelineLengthBeats()); }
    juce::Rectangle<float> lane() const { return getLocalBounds().toFloat().withTrimmedTop (22).withTrimmedBottom (36).reduced (4, 0); }
    float xOf (double beat) const { auto l = lane(); return l.getX() + l.getWidth() * (float) (beat / length()); }
    double beatAt (float x, bool snap) const
    {
        auto l = lane(); double b = juce::jlimit (0.0, length() - 1e-6, (double) (x - l.getX()) / l.getWidth() * length());
        if (snap) { const double q = beatsPerBar() / 4.0; b = std::round (b / q) * q; if (b >= length()) b = 0; }
        return b;
    }
    void paint (juce::Graphics& g) override
    {
        auto l = lane();
        const double len = length(), bpb = beatsPerBar();
        const int bars = (int) std::round (len / bpb);
        // ruler: bars numbered, beats ticked
        g.setFont (mono (9.5f));
        for (int k = 0; k <= (int) std::round (len); ++k)
        {
            const float x = xOf (k);
            const bool bar = std::fmod ((double) k, bpb) < 1e-6;
            g.setColour (juce::Colours::white.withAlpha (bar ? 0.35f : 0.12f));
            g.fillRect (x, bar ? l.getY() - 8 : l.getY() - 4, 1.0f, bar ? 8.0f : 4.0f);
            if (bar && k < (int) std::round (len) && (bars <= 32 || (k / (int) bpb) % 4 == 0))
            { g.setColour (C::muted); g.drawText (juce::String (k / (int) bpb + 1), juce::Rectangle<float> (x + 3, l.getY() - 20, 30, 12), juce::Justification::centredLeft); }
        }
        g.setColour (juce::Colours::white.withAlpha (0.1f)); g.drawRect (l, 1.0f);
        auto mk = proc.markers;
        const bool cut = (int) proc.apvts.getRawParameterValue ("tlmode")->load() == 1;
        // between markers: a ramp (morph) or a step (cut), towards the next marker, wrapping round
        for (size_t k = 0; k < mk.size(); ++k)
        {
            const auto& a = mk[k]; const auto& b = mk[(k + 1) % mk.size()];
            const float xa = xOf (a.beat); float xb = xOf (b.beat); if (xb <= xa) xb = l.getRight();
            juce::Path p;
            if (cut) { p.addRectangle (xa, l.getY() + 6, xb - xa, l.getHeight() - 12); g.setColour (juce::Colours::white.withAlpha (0.05f + 0.04f * (float) (a.snap % 3))); g.fillPath (p); }
            else { p.startNewSubPath (xa, l.getBottom() - 6); p.lineTo (xb, l.getY() + 6); g.setColour (juce::Colours::white.withAlpha (0.35f)); const float d[] = { 3, 3 }; juce::Path q; juce::PathStrokeType (1).createDashedStroke (q, p, d, 2); g.fillPath (q); }
        }
        for (size_t k = 0; k < mk.size(); ++k)
        {
            const float x = xOf (mk[k].beat);
            g.setColour (juce::Colours::white); g.fillRect (x - 0.5f, l.getY(), 1.0f, l.getHeight());
            auto box = juce::Rectangle<float> (x, l.getCentreY() - 9, 26, 18);
            if ((int) k == dragging) { g.setColour (juce::Colours::white); g.drawRect (box, 1.0f); }
            else { g.setColour (juce::Colours::white); g.fillRect (box); }
            g.setColour ((int) k == dragging ? juce::Colours::white : juce::Colours::black); g.setFont (mono (10));
            g.drawText (juce::String (mk[k].snap + 1).paddedLeft ('0', 2), box, juce::Justification::centred);
            if (juce::isPositiveAndBelow (mk[k].snap, (int) proc.snapshots.size()))
            { g.setColour (C::text2); g.setFont (font (10.5f)); g.drawText (proc.snapshots[(size_t) mk[k].snap].name, juce::Rectangle<float> (x + 30, l.getCentreY() - 8, 120, 16), juce::Justification::centredLeft, true); }
        }
        // the playhead
        const float px = xOf (std::fmod (std::fmod (proc.timelineBeat(), len) + len, len));
        const bool on = proc.apvts.getRawParameterValue ("tlon")->load() > 0.5f;
        g.setColour (juce::Colours::white.withAlpha (on ? 1.0f : 0.35f)); g.fillRect (px - 0.5f, l.getY() - 10, 1.5f, l.getHeight() + 10);
        juce::Path tri; tri.addTriangle (px - 5, l.getY() - 12, px + 5, l.getY() - 12, px, l.getY() - 6); g.fillPath (tri);
        // the read-out
        auto foot = getLocalBounds().removeFromBottom (32).toFloat().reduced (4, 0);
        g.setFont (mono (9.5f)); g.setColour (C::muted);
        const double beat = std::fmod (std::fmod (proc.timelineBeat(), len) + len, len);
        juce::String st = juce::String (on ? (proc.timelinePlaying() ? "playing" : "holding") : "off (the knobs play)") + "   bar " + juce::String ((int) (beat / bpb) + 1)
                        + "." + juce::String ((int) std::fmod (beat, bpb) + 1) + "   " + juce::String ((int) mk.size()) + " markers"
                        + (proc.sceneEngine().isGliding() ? "   gliding" : "");
        g.drawText (st, foot.removeFromTop (16), juce::Justification::centredLeft);
        g.drawText (juce::String::fromUTF8 ("drop a snapshot here, or click to place the selected one  ·  drag a marker to move it  ·  right-click: delete / change  ·  shift: off the grid"),
                    foot, juce::Justification::centredLeft);
    }
    int markerAt (juce::Point<float> p) const
    {
        auto mk = proc.markers;
        for (int k = (int) mk.size(); --k >= 0;) { const float x = xOf (mk[(size_t) k].beat); if (juce::Rectangle<float> (x - 3, lane().getCentreY() - 11, 32, 22).contains (p)) return k; }
        return -1;
    }
    void mouseDown (const juce::MouseEvent& e) override
    {
        const int k = markerAt (e.position);
        if (e.mods.isPopupMenu())
        {
            if (k < 0) return;
            juce::PopupMenu m; m.addItem (1, "delete marker");
            juce::PopupMenu to; for (int i = 0; i < (int) proc.snapshots.size(); ++i) to.addItem (100 + i, juce::String (i + 1) + "  " + proc.snapshots[(size_t) i].name);
            m.addSubMenu ("change to snapshot", to);
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this), [this, k] (int r)
            {
                auto mk = proc.markers; if (! juce::isPositiveAndBelow (k, (int) mk.size())) return;
                if (r == 1) mk.erase (mk.begin() + k); else if (r >= 100) mk[(size_t) k].snap = r - 100; else return;
                proc.setMarkers (mk); repaint();
            });
            return;
        }
        if (k >= 0) { dragging = k; return; }
        const int s = selectedSnapshot ? selectedSnapshot() : -1;
        if (s >= 0 && lane().contains (e.position)) { auto mk = proc.markers; mk.push_back ({ beatAt (e.position.x, ! e.mods.isShiftDown()), s }); proc.setMarkers (mk); repaint(); }
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (dragging < 0) return;
        auto mk = proc.markers; if (! juce::isPositiveAndBelow (dragging, (int) mk.size())) return;
        mk[(size_t) dragging].beat = beatAt (e.position.x, ! e.mods.isShiftDown());
        proc.markers = mk; repaint();   // re-sorted and published on release
    }
    void mouseUp (const juce::MouseEvent&) override { if (dragging >= 0) { proc.setMarkers (proc.markers); dragging = -1; repaint(); } }
    bool isInterestedInDragSource (const SourceDetails& d) override { return d.description.toString().startsWith ("snapshot:"); }
    void itemDropped (const SourceDetails& d) override
    {
        const int s = d.description.toString().fromFirstOccurrenceOf (":", false, false).getIntValue();
        auto mk = proc.markers; mk.push_back ({ beatAt ((float) d.localPosition.x, ! juce::ModifierKeys::getCurrentModifiers().isShiftDown()), s });
        proc.setMarkers (mk); repaint();
    }
private:
    Processor& proc; int dragging = -1;
};
} // namespace ns::ui
