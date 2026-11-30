// Neurosonde — the scenes page's pieces: plain lists (presets, songs, journal, snapshots), the snapshot strip you drag
// from, and the timeline you drop snapshots on (as openprocess: each placed snapshot is a segment in seconds that you
// move, resize, copy, throw away; it cuts to its scene or glides into it from the one before). Black and white: a
// segment is a hairline box, a glide a ramp, a cut a hard edge, the playhead a hairline.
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

/** the snapshots as numbered chips (with the loop of input each one keeps, drawn small): click selects, double-click
    recalls, drag one onto the timeline */
class SnapshotStrip : public juce::Component
{
public:
    explicit SnapshotStrip (Processor& p) : proc (p) {}
    int selected = -1;
    std::function<void()> onChange;
    juce::Rectangle<int> chip (int i) const
    {
        const int cw = 150, ch = 38, cols = std::max (1, (getWidth() + 6) / (cw + 6));
        return { (i % cols) * (cw + 6), (i / cols) * (ch + 6), cw, ch };
    }
    void paint (juce::Graphics& g) override
    {
        if (proc.snapshots.empty())
        { g.setColour (C::muted); g.setFont (font (11.5f)); g.drawFittedText ("no snapshots: 'capture' keeps every knob now and the last 4 s of the input. drag a snapshot onto the timeline above to place it.", getLocalBounds(), juce::Justification::topLeft, 3); return; }
        const int playingSnap = currentSnap();
        for (int i = 0; i < (int) proc.snapshots.size(); ++i)
        {
            auto r = chip (i).toFloat();
            const auto& sn = proc.snapshots[(size_t) i];
            const bool sel = i == selected, playing = proc.sceneEngine().timelineIsActive() && playingSnap == i;
            if (sel) { g.setColour (juce::Colours::white); g.fillRect (r); }
            else { g.setColour (juce::Colours::white.withAlpha (playing ? 0.8f : 0.25f)); g.drawRect (r, 1.0f); }
            const auto ink = sel ? juce::Colours::black : C::text;
            auto in = r.reduced (6, 3);
            auto top = in.removeFromTop (12);
            g.setColour (sel ? juce::Colours::black : C::text2); g.setFont (mono (10));
            g.drawText (juce::String (i + 1).paddedLeft ('0', 2), top, juce::Justification::topLeft);
            // the audio it keeps: its length, and its outline
            g.setFont (mono (9)); g.setColour (sel ? juce::Colours::black.withAlpha (0.6f) : C::muted);
            g.drawText (sn.audio != nullptr ? juce::String (sn.audio->length() / sn.audio->rate, 1) + " s audio" : juce::String ("no audio"), top, juce::Justification::topRight);
            auto wave = in.removeFromRight (46).withTrimmedTop (2);
            if (sn.audio != nullptr)
            {
                float mx = 1e-6f; for (float v : sn.audio->overview) mx = std::max (mx, v);
                g.setColour (sel ? juce::Colours::black : juce::Colours::white.withAlpha (0.75f));
                for (int k = 0; k < 46 && k < (int) sn.audio->overview.size(); k += 1)
                {
                    const float h = std::max (1.0f, wave.getHeight() * sn.audio->overview[(size_t) k] / mx);
                    if (k % 2 == 0) g.fillRect (wave.getX() + (float) k, wave.getCentreY() - h * 0.5f, 1.0f, h);
                }
            }
            else { g.setColour (sel ? juce::Colours::black.withAlpha (0.4f) : C::muted); g.fillRect (wave.getX(), wave.getCentreY(), wave.getWidth(), 1.0f); }
            g.setColour (ink); g.setFont (font (12));
            g.drawText (sn.name, in.withTrimmedRight (4), juce::Justification::centredLeft, true);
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
        const int k = proc.sceneEngine().segment();
        return juce::isPositiveAndBelow (k, (int) proc.segments.size()) ? proc.segments[(size_t) k].snap : -1;
    }
    Processor& proc; int dragFrom = -1;
};

/** the timeline, in seconds: segments (snapshots placed on it) and the playhead. As openprocess: drag a segment to move
    it, its right end to resize it, its left end to set its glide (from the scene before; none = a cut); alt-drag copies,
    dragging it off the lane throws it away; double-click toggles glide / cut; right-click for the rest. In a gap the
    knobs play (and they hold where the timeline left them, since they follow it). */
class TimelineView : public juce::Component, public juce::DragAndDropTarget
{
public:
    explicit TimelineView (Processor& p) : proc (p) {}
    std::function<int()> selectedSnapshot;
    static constexpr double kGrid = 0.5;
    double length() const { return std::max (1.0, (double) proc.apvts.getRawParameterValue ("tllen")->load()); }
    juce::Rectangle<float> lane() const { return getLocalBounds().toFloat().withTrimmedTop (24).withTrimmedBottom (36).reduced (4, 0); }
    float xOf (double t) const { auto l = lane(); return l.getX() + l.getWidth() * (float) (t / length()); }
    double timeAt (float x, bool snap) const
    {
        auto l = lane(); double t = (double) (x - l.getX()) / l.getWidth() * length();
        if (snap) t = std::round (t / kGrid) * kGrid;
        return juce::jlimit (0.0, length(), t);
    }
    static juce::String clock (double t, bool tenths = false)
    {
        const int m = (int) (t / 60); const double sec = t - m * 60;
        return juce::String (m) + ":" + (tenths ? juce::String (sec, 1).paddedLeft ('0', 4) : juce::String ((int) sec).paddedLeft ('0', 2));
    }
    /** the ruler's label step (seconds): 1 2 5 10 30 60 120, at least ~56 px apart */
    double labelStep() const
    {
        const double pps = lane().getWidth() / length();
        for (double s : { 1.0, 2.0, 5.0, 10.0, 30.0, 60.0, 120.0 }) if (s * pps >= 56) return s;
        return 300.0;
    }
    juce::Rectangle<float> segRect (const Segment& g) const
    {
        auto l = lane(); const float x0 = xOf (g.start), x1 = xOf (std::min (length(), g.start + g.len));
        return { x0, l.getY() + 6, std::max (2.0f, x1 - x0), l.getHeight() - 12 };
    }
    void paint (juce::Graphics& g) override
    {
        auto l = lane();
        const double len = length(), step = labelStep();
        const bool longLen = len > 90;
        // the ruler: seconds labelled, half seconds (or finer steps of the label) ticked
        g.setFont (mono (9.5f));
        const double minor = step <= 2 ? kGrid : step / 5;
        for (int k = 0; k * minor <= len + 1e-9; ++k)
        {
            const double t = k * minor; const float x = xOf (t);
            const bool major = std::abs (std::fmod (t + 1e-9, step)) < 1e-6;
            g.setColour (juce::Colours::white.withAlpha (major ? 0.4f : 0.14f));
            g.fillRect (x, major ? l.getY() - 8 : l.getY() - 4, 1.0f, major ? 8.0f : 4.0f);
            if (major && t < len - step * 0.4)
            { g.setColour (C::muted); g.drawText (longLen ? clock (t) : juce::String ((int) std::round (t)) + " s", juce::Rectangle<float> (x + 3, l.getY() - 22, 48, 12), juce::Justification::centredLeft); }
        }
        g.setColour (juce::Colours::white.withAlpha (0.1f)); g.drawRect (l, 1.0f);
        // the segments: a box each; a glide is a ramp up from the scene before, a cut a hard edge
        const auto& segs = proc.segments;
        {   // the gaps: there the knobs play
            std::vector<std::pair<double, double>> cov; for (auto& sg : segs) cov.push_back ({ sg.start, std::min (len, sg.start + sg.len) });
            std::sort (cov.begin(), cov.end());
            double from = 0; g.setFont (mono (9)); g.setColour (C::muted);
            auto gap = [&] (double a, double b) { const float x0 = xOf (a), x1 = xOf (b); if (x1 - x0 > 44) g.drawText ("knobs", juce::Rectangle<float> (x0, l.getCentreY() - 6, x1 - x0, 12), juce::Justification::centred); };
            for (auto& [a, b] : cov) { if (a > from) gap (from, a); from = std::max (from, b); }
            if (! segs.empty() && from < len) gap (from, len);
        }
        const int playing = proc.sceneEngine().timelineIsActive() ? proc.sceneEngine().segment() : -1;
        for (int k = 0; k < (int) segs.size(); ++k)
        {
            const auto& sg = segs[(size_t) k];
            auto r = segRect (sg);
            const bool drag = k == dragging, del = drag && throwAway, hot = k == playing;
            g.setColour (juce::Colours::white.withAlpha (del ? 0.02f : hot ? 0.16f : 0.07f)); g.fillRect (r);
            g.setColour (juce::Colours::white.withAlpha (del ? 0.3f : drag ? 1.0f : 0.55f)); g.drawRect (r, 1.0f);
            if (! sg.cut && sg.glide > 0)
            {
                const float xg = std::min (r.getRight(), xOf (sg.start + sg.glide));
                juce::Path ramp; ramp.startNewSubPath (r.getX(), r.getBottom()); ramp.lineTo (xg, r.getY()); ramp.lineTo (xg, r.getBottom()); ramp.closeSubPath();
                g.setColour (juce::Colours::white.withAlpha (del ? 0.05f : 0.18f)); g.fillPath (ramp);
                g.setColour (juce::Colours::white.withAlpha (del ? 0.3f : 0.9f)); g.drawLine (r.getX(), r.getBottom(), xg, r.getY(), 1.2f);
                g.fillRect (xg - 2.5f, r.getY() - 2.5f, 5.0f, 5.0f);   // the glide's handle
            }
            else { g.setColour (juce::Colours::white.withAlpha (del ? 0.3f : 1.0f)); g.fillRect (r.getX(), r.getY() - 3, 3.0f, r.getHeight() + 6); }
            // the right end's grip
            g.setColour (juce::Colours::white.withAlpha (del ? 0.2f : 0.7f)); g.fillRect (r.getRight() - 3, r.getCentreY() - 6, 1.0f, 12.0f);
            // the label: number, name, whether its snapshot carries audio
            if (juce::isPositiveAndBelow (sg.snap, (int) proc.snapshots.size()) && r.getWidth() > 22)
            {
                const auto& sn = proc.snapshots[(size_t) sg.snap];
                auto tr = r.reduced (6, 4).withTrimmedLeft (sg.cut ? 2.0f : 0.0f);
                g.setColour (C::text); g.setFont (mono (10));
                g.drawText (juce::String (sg.snap + 1).paddedLeft ('0', 2) + (sn.audio != nullptr ? juce::String::fromUTF8 (" \xe2\x88\xbf") : juce::String()),
                            tr.removeFromTop (12), juce::Justification::topRight, false);
                g.setColour (C::text2); g.setFont (font (10.5f));
                g.drawText (sn.name, tr.removeFromBottom (14), juce::Justification::bottomRight, true);
            }
        }
        // the playhead
        const double now = std::fmod (std::fmod (proc.timelineSeconds(), len) + len, len);
        const float px = xOf (now);
        const bool on = proc.apvts.getRawParameterValue ("tlon")->load() > 0.5f;
        g.setColour (juce::Colours::white.withAlpha (on ? 1.0f : 0.35f)); g.fillRect (px - 0.5f, l.getY() - 10, 1.5f, l.getHeight() + 10);
        juce::Path tri; tri.addTriangle (px - 5, l.getY() - 12, px + 5, l.getY() - 12, px, l.getY() - 6); g.fillPath (tri);
        // the read-out
        auto foot = getLocalBounds().removeFromBottom (32).toFloat().reduced (4, 0);
        g.setFont (mono (9.5f)); g.setColour (C::muted);
        juce::String st = juce::String (on ? (proc.timelinePlaying() ? "playing" : "stopped (the knobs play)") : "off (the knobs play)") + "   "
                        + clock (now, true) + " / " + clock (len) + "   " + juce::String ((int) segs.size()) + " segments";
        if (juce::isPositiveAndBelow (playing, (int) segs.size()))
        {
            const float w = proc.sceneEngine().segmentProgress();
            st << "   in " << juce::String (segs[(size_t) playing].snap + 1).paddedLeft ('0', 2) << (w < 1.0f ? "  gliding " + juce::String (juce::roundToInt (w * 100)) + "%" : juce::String());
        }
        else if (playing < 0 && proc.sceneEngine().timelineIsActive()) st << "   gap: the knobs";
        if (proc.sceneEngine().isGliding()) st << "   recall glide";
        g.drawText (st, foot.removeFromTop (16), juce::Justification::centredLeft);
        g.drawText (juce::String::fromUTF8 ("drop / click: place \xc2\xb7 drag: move \xc2\xb7 right end: length \xc2\xb7 left end: glide \xc2\xb7 alt: copy \xc2\xb7 drag off: delete \xc2\xb7 double-click: glide / cut \xc2\xb7 shift: off the grid"),
                    foot, juce::Justification::centredLeft, true);
    }
    enum Part { None, Body, Left, Right };
    /** the segment under p and which part: its left end (or its glide's handle), its right end, its body */
    std::pair<int, Part> hit (juce::Point<float> p) const
    {
        const auto& segs = proc.segments;
        for (int k = (int) segs.size(); --k >= 0;)
        {
            const auto& sg = segs[(size_t) k];
            auto r = segRect (sg);
            if (! r.expanded (4, 4).contains (p)) continue;
            const float xg = ! sg.cut && sg.glide > 0 ? xOf (sg.start + sg.glide) : r.getX();
            if (std::abs (p.x - r.getRight()) <= 5 && r.getWidth() > 10) return { k, Right };
            if (std::abs (p.x - r.getX()) <= 5 || (std::abs (p.x - xg) <= 5 && p.y < r.getCentreY())) return { k, Left };
            return { k, Body };
        }
        return { -1, None };
    }
    void mouseMove (const juce::MouseEvent& e) override
    {
        const auto h = hit (e.position);
        setMouseCursor (h.second == Right || h.second == Left ? juce::MouseCursor::LeftRightResizeCursor : h.second == Body ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);
    }
    Segment newSegment (double start, int snap) const
    {
        const double len = length();
        Segment g; g.snap = snap; g.len = juce::jlimit (1.0, std::max (1.0, len), std::round (len / 8 / kGrid) * kGrid);
        g.start = std::min (start, std::max (0.0, len - g.len)); g.len = std::min (g.len, len - g.start);
        g.cut = (int) proc.apvts.getRawParameterValue ("tlmode")->load() == 1;
        g.glide = g.cut ? 0.0 : std::min (2.0, g.len * 0.5);
        return g;
    }
    void place (double start, int snap)
    {
        if (! juce::isPositiveAndBelow (snap, (int) proc.snapshots.size())) return;
        auto s = proc.segments; s.push_back (newSegment (start, snap)); proc.setSegments (s); repaint();
    }
    static void toggleCut (Segment& g)
    {
        g.cut = ! g.cut;
        if (! g.cut && g.glide <= 0.0) g.glide = std::min (2.0, g.len * 0.5);
    }
    void mouseDown (const juce::MouseEvent& e) override
    {
        const auto [k, part] = hit (e.position);
        if (e.mods.isPopupMenu())
        {
            if (k < 0) return;
            const auto& sg = proc.segments[(size_t) k];
            juce::PopupMenu m;
            m.addItem (2, "glide in from the scene before", true, ! sg.cut);
            m.addItem (3, "cut", true, sg.cut);
            juce::PopupMenu to; for (int i = 0; i < (int) proc.snapshots.size(); ++i) to.addItem (100 + i, juce::String (i + 1) + "  " + proc.snapshots[(size_t) i].name, true, i == sg.snap);
            m.addSubMenu ("change snapshot", to);
            m.addSeparator();
            m.addItem (1, "delete segment");
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this), [this, k = k] (int r)
            {
                auto s = proc.segments; if (! juce::isPositiveAndBelow (k, (int) s.size())) return;
                auto& g = s[(size_t) k];
                if (r == 1) s.erase (s.begin() + k);
                else if (r == 2) { if (g.cut) toggleCut (g); }
                else if (r == 3) { if (! g.cut) toggleCut (g); }
                else if (r >= 100) g.snap = r - 100;
                else return;
                proc.setSegments (s); repaint();
            });
            return;
        }
        throwAway = false;
        if (k >= 0)
        {
            if (part == Body && e.mods.isAltDown())   // alt-drag: a copy is what moves
            { auto s = proc.segments; s.push_back (s[(size_t) k]); proc.setSegments (s); dragging = (int) s.size() - 1; }
            else dragging = k;
            mode = part; grabbed = proc.segments[(size_t) dragging];
            grabOffset = timeAt (e.position.x, false) - grabbed.start;
            return;
        }
        const int s = selectedSnapshot ? selectedSnapshot() : -1;
        if (s >= 0 && lane().contains (e.position)) place (timeAt (e.position.x, ! e.mods.isShiftDown()), s);
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (dragging < 0 || ! juce::isPositiveAndBelow (dragging, (int) proc.segments.size())) return;
        auto s = proc.segments; auto& g = s[(size_t) dragging];
        const bool snap = ! e.mods.isShiftDown(); const double len = length();
        if (mode == Body)
        {
            double t = timeAt (e.position.x, false) - grabOffset;
            if (snap) t = std::round (t / kGrid) * kGrid;
            g.start = juce::jlimit (0.0, std::max (0.0, len - g.len), t);
            // thrown off the lane (well above or below it): delete on release
            const auto l = lane();
            throwAway = e.position.y < l.getY() - 36 || e.position.y > l.getBottom() + 36;
        }
        else if (mode == Right)
        {
            const double end = juce::jlimit (g.start + 0.1, len, timeAt (e.position.x, snap));
            g.len = end - g.start; if (! g.cut) g.glide = std::min (g.glide, g.len);
        }
        else if (mode == Left)
        {
            // the glide: from the left end to here (none: a cut)
            const double gl = juce::jlimit (0.0, g.len, timeAt (e.position.x, snap) - g.start);
            if (gl < 0.05) { g.cut = true; g.glide = 0.0; } else { g.cut = false; g.glide = gl; }
        }
        proc.setSegments (s); repaint();
    }
    void mouseUp (const juce::MouseEvent&) override
    {
        if (dragging >= 0 && throwAway && juce::isPositiveAndBelow (dragging, (int) proc.segments.size()))
        { auto s = proc.segments; s.erase (s.begin() + dragging); proc.setSegments (s); }
        dragging = -1; throwAway = false; mode = None; repaint();
    }
    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        const auto [k, part] = hit (e.position); (void) part;
        if (k < 0) return;
        auto s = proc.segments; toggleCut (s[(size_t) k]); proc.setSegments (s); repaint();
    }
    bool isInterestedInDragSource (const SourceDetails& d) override { return d.description.toString().startsWith ("snapshot:"); }
    void itemDropped (const SourceDetails& d) override
    {
        const int s = d.description.toString().fromFirstOccurrenceOf (":", false, false).getIntValue();
        place (timeAt ((float) d.localPosition.x, ! juce::ModifierKeys::getCurrentModifiers().isShiftDown()), s);
    }
private:
    Processor& proc; int dragging = -1; Part mode = None; bool throwAway = false; Segment grabbed; double grabOffset = 0;
};
} // namespace ns::ui
