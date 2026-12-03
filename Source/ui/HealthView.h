#pragma once
// (1.3) the network's health: is it learning, is it playing, is the model valid, what failed and what was done about
// it. Every value is measured where it happens (ml/Brain.h Stats::Health, the instance's own counters, the audio
// thread's timing); the one estimate (the model's memory, summed from its structures' sizes) is labelled as one.
#include "Theme.h"
#include "../Plugin.h"

namespace ns { uint64_t processResidentBytes(); }

namespace ns::ui
{
struct HealthStatus
{
    int level = 0;            // 0 working, 1 working (recovered), 2 attention, 3 not working
    juce::String word, headline, advice;
};

inline HealthStatus healthStatus (Processor& proc)
{
    auto& b = proc.brain(); auto& st = b.stats; auto& h = st.health; auto& inst = proc.instance();
    const uint64_t now = ml::Stats::nowMs();
    auto ago = [now] (uint64_t t) { return t == 0 ? 1.0e9 : (double) (now - std::min (now, t)) / 1000.0; };
    HealthStatus s;
    const bool frozen = b.settings.frozen.load() || b.settings.plasticity.load() <= 0;
    const double sinceFrame = ago (h.lastFrameMs.load()), sinceStep = ago (h.lastStepMs.load()), sinceHop = ago (inst.lastHopMs.load());
    const double sincePub = ago (h.lastPublishMs.load());
    const uint64_t rec = h.recoveries() + inst.recoveries.load() + inst.engineResetCount.load();
    if (! h.modelValid.load())
    { s.level = 3; s.word = "model invalid"; s.headline = "the trainer's model has non-finite values";
      s.advice = "it is being repaired; meanwhile the audio keeps the last good snapshot. If this stays, reset the brain on the network page."; return s; }
    if (sinceFrame < 3 && ! frozen && st.replaySize.load() >= 64 && sinceStep > 10 && st.vaeSteps.load() > 0)
    { s.level = 3; s.word = "training stalled"; s.headline = "audio arrives but the network has not taken a step for " + juce::String ((int) sinceStep) + " s";
      s.advice = "the training thread is starved: lower the host's CPU load, close other instances, or turn 'intensive' off."; return s; }
    if (sincePub > 5 && sinceHop < 2)
    { s.level = 2; s.word = "no updates"; s.headline = "the audio side has not received new weights for " + juce::String ((int) sincePub) + " s";
      s.advice = "while files train offline or the brain is frozen this is expected; otherwise the trainer is busy or blocked."; }
    if (h.loadDamaged.load())
    { s.level = std::max (s.level, 2); if (s.word.isEmpty()) s.word = "brain replaced";
      s.headline = "brain.nsb was damaged (non-finite weights) and was not loaded";
      s.advice = "it was kept as brain-damaged-*.nsb in the brain folder; a fresh brain started. Your memories are untouched."; }
    if (s.word.isEmpty())
    {
        if (rec > 0) { s.level = 1; s.word = "network ok"; s.headline = "working: recovered from " + juce::String ((juce::int64) rec) + (rec == 1 ? " fault" : " faults");
                       s.advice = "each recovery reset only the part that failed; the list below says which."; }
        else { s.level = 0; s.word = "network ok"; s.headline = "working: the model is valid, nothing has failed"; }
        if (sinceHop > 2) s.advice = (s.advice.isEmpty() ? juce::String() : s.advice + " ") + "No audio is being processed right now (host stopped or the track is bypassed).";
        else if (frozen) s.advice = (s.advice.isEmpty() ? juce::String() : s.advice + " ") + "Learning is off (offline mode or plasticity 0): the network plays what it knows.";
        else if (sinceFrame > 3) s.advice = (s.advice.isEmpty() ? juce::String() : s.advice + " ") + "Nothing is being learned: the input is under the gate, or learn / listen is off.";
    }
    return s;
}

struct HealthView : juce::Component
{
    explicit HealthView (Processor& p) : proc (p) {}
    std::function<void()> onClose;
    void mouseDown (const juce::MouseEvent& e) override { if (closeArea.contains (e.position.toInt()) || ! panel.contains (e.position.toInt())) if (onClose) onClose(); }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colours::black.withAlpha (0.72f));
        auto& b = proc.brain(); auto& st = b.stats; auto& h = st.health; auto& inst = proc.instance();
        const auto s = healthStatus (proc);
        panel = getLocalBounds().withSizeKeepingCentre (std::min (900, getWidth() - 40), std::min (560, getHeight() - 40));
        g.setColour (juce::Colours::black); g.fillRect (panel);
        auto r = drawWindow (g, panel, "network health", true, "measured, not estimated (except where marked)");
        closeArea = juce::Rectangle<int> (panel.getRight() - 64, panel.getY() + 26, 56, 16);
        g.setFont (mono (10)); g.setColour (C::text2); g.drawText ("close", closeArea, juce::Justification::centredRight);
        // the verdict
        {
            auto top = r.removeFromTop (54);
            auto mark = top.removeFromLeft (26).withSizeKeepingCentre (12, 12).toFloat();
            g.setColour (juce::Colours::white);
            if (s.level == 0) g.fillRect (mark); else if (s.level == 1) { g.fillRect (mark); g.setColour (juce::Colours::black); g.fillRect (mark.reduced (3)); }
            else { g.drawRect (mark, 1.0f); if (s.level == 3) { g.drawLine (mark.getX(), mark.getY(), mark.getRight(), mark.getBottom()); g.drawLine (mark.getRight(), mark.getY(), mark.getX(), mark.getBottom()); } }
            g.setFont (font (16, 1)); g.setColour (C::text); g.drawText (s.headline, top.removeFromTop (26), juce::Justification::centredLeft);
            g.setFont (font (11.5f)); g.setColour (C::text2); g.drawFittedText (s.advice, top, juce::Justification::centredLeft, 2);
        }
        r.removeFromTop (6);
        const uint64_t now = ml::Stats::nowMs();
        auto ago = [now] (uint64_t t) -> juce::String { if (t == 0) return "never"; const double s2 = (double) (now - std::min (now, t)) / 1000.0;
                                                         return s2 < 1 ? juce::String ((int) (s2 * 1000)) + " ms ago" : s2 < 120 ? juce::String (s2, 1) + " s ago" : juce::String ((int) (s2 / 60)) + " min ago"; };
        auto num = [] (uint64_t v) { return juce::String ((juce::int64) v); };
        auto events = r.removeFromBottom (150);
        auto left = r.removeFromLeft ((r.getWidth() - 20) / 2); r.removeFromLeft (20); auto right = r;   // two equal halves (mirror)
        auto row = [&] (juce::Rectangle<int>& col, const juce::String& k, const juce::String& v, bool hot = false)
        {
            auto line = col.removeFromTop (17);
            g.setFont (mono (10)); g.setColour (C::muted); g.drawText (k, line, juce::Justification::centredLeft);
            g.setColour (hot ? juce::Colours::white : C::text); g.drawText (v, line, juce::Justification::centredRight);
            g.setColour (juce::Colours::white.withAlpha (0.06f)); g.fillRect (line.getX(), line.getBottom() - 1, line.getWidth(), 1);
        };
        auto head = [&] (juce::Rectangle<int>& col, const juce::String& t) { g.setFont (mono (10)); g.setColour (C::text2); g.drawText (t, col.removeFromTop (20), juce::Justification::bottomLeft); col.removeFromTop (2); };
        const bool frozen = b.settings.frozen.load() || b.settings.plasticity.load() <= 0;
        head (left, "the network");
        row (left, "training", frozen ? "off (offline / plasticity 0)" : st.sleeping.load() ? "consolidating from replay (no new input)" : "learning from the input");
        row (left, "training steps (vae / gru)", num (st.vaeSteps.load()) + " / " + num (st.gruSteps.load()));
        row (left, "last training step", ago (h.lastStepMs.load()) + "  (" + juce::String (h.trainerUs.load()) + " µs)");
        row (left, "frames seen / learned", num (st.framesSeen.load()) + " / " + num (st.framesLearned.load()));
        row (left, "last frame from the input", ago (h.lastFrameMs.load()));
        row (left, "last weights to the audio", ago (h.lastPublishMs.load()));
        row (left, "last save to the brain file", ago (h.lastSyncMs.load()));
        row (left, "model valid (every weight finite)", h.modelValid.load() ? "yes" : "NO", ! h.modelValid.load());
        row (left, "replay / held-out frames", juce::String (st.replaySize.load()) + " / " + juce::String (st.holdout.load()));
        head (right, "this instance and the machine");
        const double sinceHop = (double) (now - std::min (now, inst.lastHopMs.load())) / 1000.0;
        row (right, "inference (encode, dream, decode)", inst.lastHopMs.load() == 0 ? "not started" : sinceHop < 1 ? "running, every 10 ms" : "idle: no audio for " + juce::String ((int) sinceHop) + " s");
        row (right, "audio thread load (avg / peak)", juce::String (100 * proc.cpuLoad.load(), 1) + "% / " + juce::String (juce::roundToInt (100 * proc.cpuPeak.load())) + "% of the block's time", proc.cpuPeak.load() > 0.8f);
        row (right, "audio blocks processed", num (proc.blocks.load()));
        row (right, "process memory (resident)", juce::String ((double) processResidentBytes() / 1048576.0, 1) + " MB");
        row (right, "brain size", juce::String (ml::archName (b.architecture())) + "  (" + juce::String ((juce::int64) (ml::archParams (b.architecture()).total() / 1000)) + "k learned parameters)");
        row (right, "the brain's structures (estimate)", juce::String ((double) h.modelBytes.load() / 1048576.0, 1) + " MB");
        row (right, "non-finite input samples silenced", num (proc.inputNonFinite.load()), proc.inputNonFinite.load() > 0);
        row (right, "convolution responses refused", num (inst.convolution().rejectedCount()));
        row (right, "brain file", h.loadDamaged.load() ? "damaged one set aside, fresh brain" : "loaded clean");
        // what failed, and what was done
        {
            auto ev = events;
            head (ev, "recoveries: each one reset only the part that failed");
            auto cols = ev.removeFromTop (36);
            auto c1 = cols.removeFromLeft (cols.getWidth() / 2 - 10); cols.removeFromLeft (20); auto c2 = cols;
            g.setFont (mono (9.5f)); g.setColour (C::text);
            g.drawFittedText ("vae restored " + num (h.vaeRestores.load()) + "   gru reset " + num (h.gruResets.load()) + "   reservoir reset " + num (h.esnResets.load())
                              + "\nmap nodes rebuilt " + num (h.somRepairs.load()) + "   statistics reset " + num (h.normRepairs.load()) + "   spatial / room reset " + num (h.spatResets.load() + h.roomResets.load()),
                              c1, juce::Justification::topLeft, 2);
            g.drawFittedText ("audio states reset " + num (h.audioRecoveries.load()) + "   this instance " + num (inst.recoveries.load()) + "   engines restarted " + num (inst.engineResetCount.load())
                              + "\nframes refused " + num (h.rejectedFrames.load()) + "   publishes refused " + num (h.publishSkips.load()) + "   saves refused " + num (h.syncSkips.load()),
                              c2, juce::Justification::topLeft, 2);
            ev.removeFromTop (4);
            std::vector<std::string> lines;
            { std::lock_guard<std::mutex> l (b.lab.m); for (auto it = b.lab.log.rbegin(); it != b.lab.log.rend() && lines.size() < 5; ++it) if (it->rfind ("!!", 0) == 0) lines.push_back (*it); }
            g.setFont (mono (9)); g.setColour (C::text2);
            if (lines.empty()) g.drawText ("no failures logged this session", ev.removeFromTop (14), juce::Justification::centredLeft);
            for (auto& ln : lines) g.drawText (juce::String (ln), ev.removeFromTop (14), juce::Justification::centredLeft, true);
        }
    }
    Processor& proc;
    juce::Rectangle<int> panel, closeArea;
};
}
