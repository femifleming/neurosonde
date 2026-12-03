#pragma once
// The brain's size (small / medium / large) on the network page: the choice, and what each size costs and learns,
// measured (ml/ArchMeasured.h, written by tests/BrainBench.cpp on the machine named under the table), plus what this
// computer measures now for the size in use. Switching asks first: it changes the brain every instance and every
// program on the brain folder uses.
#include "Theme.h"
#include "../Plugin.h"
#include "../ml/ArchMeasured.h"

namespace ns::ui
{
struct BrainSizeView : juce::Component, private juce::Timer
{
    explicit BrainSizeView (Processor& p) : proc (p) { startTimerHz (4); setRepaintsOnMouseActivity (true); }
    std::function<void()> onSwitched;   // (the editor refreshes the memories and the network view)

    static constexpr int kChoiceH = 28;
    juce::Rectangle<int> choiceArea() const { return getLocalBounds().removeFromBottom (kChoiceH); }
    juce::Rectangle<int> cell (int k) const
    {
        auto r = choiceArea(); const int w = r.getWidth() / ml::kArchCount;
        return k == ml::kArchCount - 1 ? r.withTrimmedLeft (w * k) : juce::Rectangle<int> (r.getX() + w * k, r.getY(), w, r.getHeight());
    }

    void paint (juce::Graphics& g) override
    {
        auto& b = proc.brain();
        const int cur = (int) b.architecture();
        auto r = getLocalBounds();
        auto body = r.withTrimmedBottom (kChoiceH + 6);
        // the table: one row per measure, one column per size; the size in use is bright and framed (hollow), the others grey
        const int labelW = 116, colW = (body.getWidth() - labelW) / ml::kArchCount, rowH = 15;
        auto colX = [&] (int k) { return body.getX() + labelW + colW * k; };
        auto head = body.removeFromTop (16);
        g.setFont (caps (9.5f)); g.setColour (C::muted); g.drawText ("BRAIN SIZE", head, juce::Justification::centredLeft);
        auto names = body.removeFromTop (rowH);
        for (int k = 0; k < ml::kArchCount; ++k)
        {
            g.setFont (mono (10)); g.setColour (k == cur ? C::text : C::muted);
            g.drawText (ml::archName ((ml::Arch) k), juce::Rectangle<int> (colX (k), names.getY(), colW - 4, rowH), juce::Justification::centredRight);
        }
        struct Row { const char* label; std::function<juce::String (const ml::ArchMeasured&, int)> v; };
        auto num = [] (double v, int dec) { return dec <= 0 ? juce::String (juce::roundToInt (v)) : juce::String (v, dec); };   // (String (v, 0) prints every digit)
        const Row rows[] = {
            { "parameters", [] (const ml::ArchMeasured& m, int) { return m.params >= 1e6 ? juce::String (m.params / 1e6, 2) + "M" : juce::String (juce::roundToInt (m.params / 1e3)) + "k"; } },
            { "memory", [num] (const ml::ArchMeasured& m, int) { return num (m.heapMB, 0) + " MB"; } },
            { "training step", [num] (const ml::ArchMeasured& m, int) { return m.stepUs >= 1000 ? num (m.stepUs / 1000, 1) + " ms" : num (m.stepUs, 0) + juce::String::fromUTF8 (" µs"); } },
            { "trainer cpu, live", [num] (const ml::ArchMeasured& m, int) { return num (m.trainerCpu, m.trainerCpu < 10 ? 1 : 0) + " %"; } },
            { "inference / hop", [num] (const ml::ArchMeasured& m, int) { return num (m.inferUs, m.inferUs < 10 ? 1 : 0) + juce::String::fromUTF8 (" µs"); } },
            { "held-out err 30 s", [num] (const ml::ArchMeasured& m, int) { return num (m.err30s, 3); } },
            { "held-out err 2 min", [num] (const ml::ArchMeasured& m, int) { return num (m.err2min, 3); } },
            { "held-out err 10 min", [num] (const ml::ArchMeasured& m, int) { return num (m.err10min, 3); } } };
        const int tableTop = names.getY();
        for (auto& row : rows)
        {
            auto line = body.removeFromTop (rowH);
            g.setFont (mono (9.5f)); g.setColour (C::muted); g.drawText (row.label, line.withWidth (labelW), juce::Justification::centredLeft);
            for (int k = 0; k < ml::kArchCount; ++k)
            {
                g.setColour (k == cur ? C::text : C::text2.withAlpha (0.8f));
                g.drawText (row.v (ml::kArchMeasured[k], k), juce::Rectangle<int> (colX (k), line.getY(), colW - 4, rowH), juce::Justification::centredRight);
            }
            g.setColour (juce::Colours::white.withAlpha (0.06f)); g.fillRect (line.getX(), line.getBottom() - 1, line.getWidth(), 1);
        }
        // the size in use: a hollow frame round its column
        g.setColour (juce::Colours::white.withAlpha (0.45f));
        g.drawRect (juce::Rectangle<int> (colX (cur) + 2, tableTop - 1, colW - 2, body.getY() - tableTop + 2).toFloat(), 1.0f);
        body.removeFromTop (4);
        g.setFont (mono (9)); g.setColour (C::muted);
        g.drawText (juce::String ("measured: ") + ml::kArchMeasuredOn + ", " + ml::kArchMeasuredDate, body.removeFromTop (12), juce::Justification::centredLeft, true);
        g.drawText ("bigger: lower error, sooner; more cpu and memory", body.removeFromTop (12), juce::Justification::centredLeft, true);
        // what this computer measures now, for the size in use (the trainer's last step, this instance's inference)
        {
            auto live = body.removeFromTop (14);
            const int vae = b.stats.health.trainerUs.load(); const float inf = proc.instance().inferUs.load();
            g.setColour (C::text2);
            g.drawText (juce::String ("here, now: ") + ml::archName ((ml::Arch) cur) + juce::String::fromUTF8 ("  ·  vae step ") + (vae > 0 ? juce::String (vae) + juce::String::fromUTF8 (" µs") : juce::String ("--"))
                        + juce::String::fromUTF8 ("  ·  inference ") + (inf > 0 ? juce::String (inf, 1) + juce::String::fromUTF8 (" µs") : juce::String ("--")),
                        live, juce::Justification::centredLeft, true);
        }
        // the choice
        const int busyTo = switchingTo.load();
        for (int k = 0; k < ml::kArchCount; ++k)
        {
            auto c = cell (k).toFloat().reduced (1, 3);
            const bool on = k == cur, pending = k == busyTo && busyTo != cur;
            if (on) { g.setColour (juce::Colours::white); g.fillRect (c); }
            else
            {
                g.setColour (juce::Colours::white.withAlpha (isMouseOver() && cell (k).contains (getMouseXYRelative()) ? 0.45f : 0.14f));
                if (pending) { juce::Path p; p.addRectangle (c); const float d[] = { 3, 3 }; juce::Path q; juce::PathStrokeType (1.0f).createDashedStroke (q, p, d, 2); g.setColour (juce::Colours::white); g.fillPath (q); }
                else g.drawRect (c, 1.0f);
            }
            g.setFont (mono (10.5f)); g.setColour (on ? juce::Colours::black : C::text2);
            g.drawText (pending ? juce::String ("switching") : juce::String (ml::archName ((ml::Arch) k)), c, juce::Justification::centred);
        }
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        int k = -1; for (int i = 0; i < ml::kArchCount; ++i) if (cell (i).contains (e.getPosition())) k = i;
        auto& b = proc.brain(); const int cur = (int) b.architecture();
        if (k < 0 || k == cur || switchingTo.load() >= 0) return;
        if (b.offlineTrainingRunning() || b.offline.state.load() == 1 || b.offline.state.load() == 2)
        {
            juce::AlertWindow::showAsync (juce::MessageBoxOptions().withIconType (juce::MessageBoxIconType::InfoIcon).withTitle ("Offline training is running")
                                              .withMessage ("The brain's size can change when the offline training has finished (or is cancelled).").withButton ("OK", 0), nullptr);
            return;
        }
        const auto to = (ml::Arch) k, from = (ml::Arch) cur;
        const auto& M = ml::kArchMeasured[k];
        ml::Arch fa; uint64_t steps = 0;
        const std::string file = ml::Brain::brainFileName (to);
        const bool exists = ml::Brain::peekFile (b.folder() + "/" + file, fa, steps) && fa == to;
        juce::String msg;
        msg << "Every instance and every program using this brain folder switches with it.\n\n"
            << "The " << ml::archName (from) << " brain is saved first, as it is, in " << ml::Brain::brainFileName (from) << ": nothing is lost, and choosing "
            << ml::archName (from) << " again loads it.\n\n"
            << (exists ? juce::String ("The ") + ml::archName (to) + " brain is loaded from " + file + " (" + juce::String ((juce::int64) steps) + " steps learned)."
                       : juce::String ("The ") + ml::archName (to) + " brain starts new (" + file + "): it knows nothing yet and learns from what it hears next.")
            << "\nMemories are kept per size; the list will show the " << ml::archName (to) << " brain's.\n\n"
            << "Measured: " << (M.trainerCpu < 10 ? juce::String (M.trainerCpu, 1) : juce::String (juce::roundToInt (M.trainerCpu))) << "% of a core to learn live, "
            << juce::String (M.inferUs, 1) << juce::String::fromUTF8 (" µs per 10 ms hop to play, ") << juce::String (juce::roundToInt (M.heapMB)) << " MB.\n"
            << "The sound carries on while it switches; the dream's short memory (GRU, reservoir) starts again.";
        auto opts = juce::MessageBoxOptions().withIconType (juce::MessageBoxIconType::QuestionIcon).withTitle (juce::String ("Switch the brain to ") + ml::archName (to) + "?")
                      .withMessage (msg).withButton ("Switch", 1).withButton ("Cancel", 0);
        juce::Component::SafePointer<BrainSizeView> safe (this);
        juce::AlertWindow::showAsync (opts, [safe, to] (int r)
        {
            if (r != 1 || safe == nullptr) return;
            auto brain = safe->proc.instance().getBrain();
            safe->switchingTo = (int) to; safe->repaint();
            // off the message thread: saving one brain and loading the other takes a moment (the audio never waits)
            juce::Thread::launch ([brain, to, safe]
            {
                brain->setArchitecture (to);
                juce::MessageManager::callAsync ([safe] { if (safe != nullptr) { safe->switchingTo = -1; safe->repaint(); if (safe->onSwitched) safe->onSwitched(); } });
            });
        });
    }

private:
    void timerCallback() override { if (isShowing()) repaint(); }
    Processor& proc;
    std::atomic<int> switchingTo { -1 };
};
} // namespace ns::ui
