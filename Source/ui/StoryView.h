// Neurosonde — "what the words do": the notes as the word engine reads them. The sentence under the reading cursor
// (the current word inverted, negated words struck through, unknown words grey), the 35 axes of meaning as bipolar
// bars, and the parameters the text pushes hardest, with the words responsible. Black and white only.
#pragma once
#include "Widgets.h"
#include "../Plugin.h"

namespace ns::ui
{
class StoryView : public juce::Component
{
public:
    explicit StoryView (Processor& p) : proc (p) {}
    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds();
        const auto c = proc.story();
        const double pos = proc.readingPosition();
        const float inf = proc.apvts.getRawParameterValue ("notesinf")->load();
        if (! c || c->size() == 0)
        {
            g.setColour (C::muted); g.setFont (font (11.5f));
            g.drawFittedText ("write anything: almost every word moves the sound. this panel shows how the words are read, the meaning they add up to, "
                              "and which controls they push (the small dots under the controls).", r.removeFromTop (80), juce::Justification::topLeft, 5);
            return;
        }
        // the head line
        g.setFont (mono (9.5f)); g.setColour (C::muted);
        const int cur = pos >= 0 ? c->wordAt (pos) : -1;
        g.drawText (juce::String (c->size()) + " words   " + juce::String (c->nContent) + " that count   " + juce::String (juce::roundToInt (100 * c->knownFraction())) + "% known"
                    + (cur >= 0 ? "   reading " + juce::String (cur + 1) + " / " + juce::String (c->size()) : juce::String ("   whole text")), r.removeFromTop (14), juce::Justification::centredLeft);
        r.removeFromTop (4);
        // the sentence being read (or the start of the text)
        {
            auto box = r.removeFromTop (58);
            const int sIdx = cur >= 0 ? c->sentenceOf (cur) : 0;
            const auto se = juce::isPositiveAndBelow (sIdx, (int) c->sentences.size()) ? c->sentences[(size_t) sIdx] : std::array<int, 2> { 0, std::min (c->size(), 24) };
            float x = (float) box.getX(), y = (float) box.getY();
            const auto f = font (12);
            for (int w = se[0]; w < se[1] && w < c->size(); ++w)
            {
                const auto& wd = c->words[(size_t) w];
                const juce::String t = juce::String::fromUTF8 (wd.text.c_str());
                const float tw = textWidth (f, t) + 5;
                if (x + tw > box.getRight()) { x = (float) box.getX(); y += 16; if (y + 14 > box.getBottom()) break; }
                const auto cell = juce::Rectangle<float> (x - 1, y, tw - 2, 15);
                if (w == cur) { g.setColour (juce::Colours::white); g.fillRect (cell); }
                using K = words::WordKind;
                g.setColour (w == cur ? juce::Colours::black : wd.kind == K::Known ? C::text : wd.kind == K::Unknown ? C::text2 : C::muted);
                g.setFont (f); g.drawText (t, cell.withTrimmedLeft (1), juce::Justification::centredLeft);
                if (wd.negated) { g.setColour (w == cur ? juce::Colours::black : C::text2); g.fillRect (cell.getX(), cell.getCentreY(), cell.getWidth() - 2, 1.0f); }
                x += tw;
            }
        }
        r.removeFromTop (6);
        // the 35 axes, two columns of bipolar bars
        {
            auto box = r.removeFromTop (18 * 13);
            const int colW = box.getWidth() / 2 - 6;
            for (int a = 0; a < words::kAxes; ++a)
            {
                const int col = a / 18, row = a % 18;
                auto rr = juce::Rectangle<int> (box.getX() + col * (colW + 12), box.getY() + row * 13, colW, 12);
                g.setFont (mono (9)); g.setColour (C::text2);
                g.drawText (words::axisName (a), rr.removeFromLeft (56), juce::Justification::centredLeft);
                auto bar = rr.toFloat().reduced (0, 4);
                g.setColour (juce::Colours::white.withAlpha (0.12f)); g.fillRect (bar.getCentreX(), bar.getY() - 2, 1.0f, bar.getHeight() + 4);
                g.fillRect (bar.getX(), bar.getCentreY(), bar.getWidth(), 0.5f);
                const float v = juce::jlimit (-1.0f, 1.0f, proc.wordAxis (a));
                const float w = bar.getWidth() * 0.5f * std::abs (v);
                g.setColour (v >= 0 ? juce::Colours::white : C::amber);
                if (v >= 0) g.fillRect (bar.getCentreX(), bar.getY(), w, bar.getHeight());
                else g.drawRect (bar.getCentreX() - w, bar.getY(), w, bar.getHeight(), 1.0f);
            }
        }
        r.removeFromTop (8);
        // what the words push, and why
        g.setFont (mono (9.5f)); g.setColour (C::muted); g.drawText ("pushes", r.removeFromTop (13), juce::Justification::centredLeft);
        float axes[words::kAxes]; for (int a = 0; a < words::kAxes; ++a) axes[a] = proc.wordAxis (a);
        const auto pushes = words::topPushes (*c, pos, proc.apvts.getRawParameterValue ("nrwin")->load(), inf, std::max (1, r.getHeight() / 14 - 1), proc.wordSkipMask());
        g.setFont (font (11));
        for (auto& p : pushes)
        {
            if (r.getHeight() < 14) break;
            g.setColour (C::text); g.drawText (juce::String::fromUTF8 (p.text.c_str()), r.removeFromTop (14), juce::Justification::centredLeft, true);
        }
        if (pushes.empty()) { g.setColour (C::muted); g.drawText (inf <= 0.001f ? "words steer: 0% (off)" : "nothing pushed yet", r.removeFromTop (14), juce::Justification::centredLeft); }
        const auto desc = words::describeAxes (axes, 3);
        if (! desc.empty()) { g.setColour (C::text2); g.setFont (font (11.5f, 1)); g.drawText (juce::String::fromUTF8 (desc.c_str()), getLocalBounds().removeFromBottom (14), juce::Justification::centredLeft); }
    }
private:
    Processor& proc;
};
} // namespace ns::ui
