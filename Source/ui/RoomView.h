// Neurogrande — the room: what the input's room measures (blind, from its decays, onsets and reflections), what the
// room network predicts for the current sound (mean ± σ), and what the renderer is using now. Black and white: the
// measurement hollow, the prediction solid, σ as a hairline span.
#pragma once
#include "Widgets.h"
#include "../Plugin.h"

namespace ns::ui
{
class RoomView : public juce::Component
{
public:
    explicit RoomView (Processor& p) : proc (p) {}
    void paint (juce::Graphics& g) override
    {
        const auto t = proc.instance().telemetry();
        auto r = getLocalBounds();
        struct Row { const char* name; const char* unit; float lo, hi; int dec; };
        static const Row rows[kRoom] = {
            { "rt60", "s", 0, 4, 2 }, { "rt60 low", "s", 0, 4, 2 }, { "rt60 high", "s", 0, 4, 2 }, { "edt", "s", 0, 4, 2 },
            { "direct / reverb", "db", -20, 30, 1 }, { "c50 clarity", "db", -15, 30, 1 }, { "first reflection", "ms", 0, 60, 1 },
            { "reflection strength", "", 0, 1, 2 }, { "reflection density", "", 0, 1, 2 }, { "tail diffuseness", "", 0, 1, 2 },
            { "tail roughness", "db", 0, 6, 2 }, { "room size", "m", 0, 40, 1 } };
        g.setFont (mono (9.5f)); g.setColour (C::muted);
        auto head = r.removeFromTop (14);
        const int cName = 118, cIn = 64, cNet = 92;
        g.drawText ("feature", head.withWidth (cName), juce::Justification::centredLeft);
        g.drawText ("measured", head.withTrimmedLeft (cName).withWidth (cIn), juce::Justification::centredLeft);
        g.drawText (t.roomSteps > 100 ? "network" : "network (learning)", head.withTrimmedLeft (cName + cIn).withWidth (cNet + 40), juce::Justification::centredLeft);
        r.removeFromTop (2);
        const int rowH = std::max (12, std::min (15, (r.getHeight() - 34) / kRoom));
        for (int k = 0; k < kRoom; ++k)
        {
            auto row = r.removeFromTop (rowH);
            const auto& R = rows[k];
            g.setFont (font (10.5f)); g.setColour (C::text2); g.drawText (R.name, row.withWidth (cName), juce::Justification::centredLeft);
            g.setFont (mono (10)); g.setColour (t.roomValid ? C::text : C::muted);
            g.drawText (juce::String (t.roomIn[k], R.dec) + " " + R.unit, row.withTrimmedLeft (cName).withWidth (cIn), juce::Justification::centredLeft);
            g.setColour (C::text);
            g.drawText (juce::String (t.roomPred[k], R.dec) + juce::String::fromUTF8 (" ±") + juce::String (t.roomSd[k], R.dec), row.withTrimmedLeft (cName + cIn).withWidth (cNet), juce::Justification::centredLeft);
            // the bar: measured (hollow), predicted (solid), σ (hairline)
            auto bar = row.withTrimmedLeft (cName + cIn + cNet + 6).toFloat().reduced (0, (float) rowH * 0.3f);
            auto X = [&] (float v) { return bar.getX() + bar.getWidth() * juce::jlimit (0.0f, 1.0f, (v - R.lo) / (R.hi - R.lo)); };
            g.setColour (juce::Colours::white.withAlpha (0.12f)); g.fillRect (bar.getX(), bar.getCentreY(), bar.getWidth(), 1.0f);
            g.setColour (juce::Colours::white.withAlpha (0.5f)); g.fillRect (X (t.roomPred[k] - t.roomSd[k]), bar.getCentreY() - 0.5f, std::max (1.0f, X (t.roomPred[k] + t.roomSd[k]) - X (t.roomPred[k] - t.roomSd[k])), 1.5f);
            g.setColour (juce::Colours::white); g.fillRect (X (t.roomPred[k]) - 2, bar.getY(), 4.0f, bar.getHeight());
            g.drawRect (juce::Rectangle<float> (X (t.roomIn[k]) - 3, bar.getY() - 1, 6.0f, bar.getHeight() + 2), 1.0f);
        }
        r.removeFromTop (6);
        g.setFont (mono (9.5f)); g.setColour (C::text2);
        g.drawText ("renderer: size x" + juce::String (t.roomSizeNow, 2) + "  rt60 " + juce::String (t.roomRt60Now, 2) + " s  highs x" + juce::String (t.roomHfNow, 2)
                    + "  early " + juce::String ((int) (t.roomEarlyNow * 100)) + "%  late " + juce::String ((int) (t.roomLateNow * 100)) + "%  pre-delay " + juce::String (t.roomPreDelayMs, 1) + " ms",
                    r.removeFromTop (13), juce::Justification::centredLeft, true);
        g.setColour (C::muted);
        g.drawText ("wander " + juce::String ((int) (t.wanderNow * 100)) + "%   room network " + juce::String ((juce::int64) t.roomSteps) + " steps"
                    + (t.roomSteps > 100 ? juce::String::fromUTF8 ("   (the room follows the network's prediction)") : juce::String::fromUTF8 ("   (the room follows the measurement until it has learned)")),
                    r.removeFromTop (13), juce::Justification::centredLeft, true);
    }
private:
    Processor& proc;
};
} // namespace ns::ui
