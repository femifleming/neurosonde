#pragma once
#include "Plugin.h"
#include "ui/MapView.h"
#include "ui/SpaceViews.h"
#include "ui/LabView.h"
#include "ui/ScenesView.h"
#include "ui/StoryView.h"
#include "ui/RoomView.h"
#include "ui/RadioView.h"
#include "ui/WeatherView.h"
#include "ui/HealthView.h"
#include "ui/BrainSizeView.h"
#include "ui/WordsView.h"   // (1.3 words)

namespace ns
{
class Editor : public juce::AudioProcessorEditor, private juce::Timer, public juce::FileDragAndDropTarget, public juce::DragAndDropContainer
{
public:
    explicit Editor (Processor&);
    ~Editor() override;
    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    void paintPanels (juce::Graphics&);
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    bool isInterestedInFileDrag (const juce::StringArray&) override { return true; }
    void fileDragEnter (const juce::StringArray&, int, int) override { dragOver = true; repaint(); }
    void fileDragExit (const juce::StringArray&) override { dragOver = false; repaint(); }
    void filesDropped (const juce::StringArray& files, int x, int y) override;
    void setPage (int p);
    void notesChangedExternally() { if (notesEd) notesEd->setText (proc.notes, false); }
    /** render the window into a PNG (tests / docs) */
    static bool snapshot (Processor&, int page, const juce::File& png, int radioView = -1, int w = 0, int h = 0);
    static float shotScale();

private:
    void timerCallback() override;
    juce::RangedAudioParameter& P (const juce::String& id) { return *proc.apvts.getParameter (id); }
    template <typename T, typename... A> T* make (std::vector<juce::Component*>& page, A&&... a)
    {
        auto c = std::make_unique<T> (std::forward<A> (a)...); auto* raw = c.get();
        addChildComponent (*raw); page.push_back (raw); owned.push_back (std::move (c)); return raw;
    }

    Processor& proc;
    int page = 0;
    // the layout is drawn on a virtual canvas (1280 x 800 at least on one side) and scaled to the window
    float uiScale = 1; int vw = 1280, vh = 800; bool sizeKnown = false;   // (the window size is only stored once it is set)
    int vWidth() const { return vw; } int vHeight() const { return vh; }
    juce::Rectangle<int> vBounds() const { return { 0, 0, vw, vh }; }
    void repaintV (juce::Rectangle<int> r) { repaint (r.toFloat().transformedBy (juce::AffineTransform::scale (uiScale)).getSmallestIntegerContainer().expanded (1)); }
    bool keyPressed (const juce::KeyPress&) override;
    void toggleFullScreen();
    std::unique_ptr<juce::Component> fullButton;
    static constexpr int kPages = 11;
    static constexpr int kLab = 6;   // the lab page (the training, measured)
    static constexpr int kGain = 7;  // gain staging: meters at every stage, the limiter
    static constexpr int kTime = 8;  // presets, the preset morph, snapshots, the timeline, songs
    static constexpr int kRadio = 9; // the shortwave receiver (an input)
public:
    static constexpr int kWeather = 10; // live weather: data, the weather radio, the weather → parameter maps
    void refreshBadges();
    /** (1.3) the network health panel open or closed (as clicking the footer's health word does) */
    void showHealth (bool on) { if (healthView) { healthView->setVisible (on); if (on) healthView->toFront (false); repaint(); } }
private:
    /** the tabs, in order: gain after synthesis; the space page only in Neurogrande */
    static std::vector<int> tabOrder() { std::vector<int> t { 0, 1, 2, kGain, 3, kTime, 4, kRadio, kWeather }; if (NS_SPATIAL) t.push_back (5); t.push_back (kLab); return t; }
    void presetMenu (juce::Component* target);
    void refreshScenes();
    std::vector<juce::Component*> pages[kPages];
    std::vector<std::unique_ptr<juce::Component>> owned;
    juce::Rectangle<int> tabArea[kPages];
    std::unique_ptr<ui::HealthView> healthView; juce::Rectangle<int> healthArea;   // (1.3) the health panel and the header word that opens it
    juce::Rectangle<int> panels[kPages][8];
    juce::String panelTitle[kPages][8];
    // constellation page
    std::unique_ptr<ui::MapView> space; ui::MapView* map = nullptr;
    struct LayerRow; std::vector<LayerRow*> layerRows;
    struct ScanList; ScanList* scan = nullptr;
    juce::Component* latent = nullptr;
    // network page
    struct NetView; NetView* net = nullptr;
    struct MemoryList; MemoryList* memories = nullptr;
    ui::BrainSizeView* brainSize = nullptr; uint64_t seenArchEpoch = 0;   // the brain's size: the choice and its measured cost
    // notes page
    juce::TextEditor* notesEd = nullptr;
    struct AxesView; AxesView* axes = nullptr;
    ui::TextList* journalList = nullptr; std::vector<Processor::JournalEntry> journalCache;
    juce::Component* storyView = nullptr;
    ui::WordsView* wordsView = nullptr;   // (1.3 words) describe / sources / lexicon over the centre panel
    // scenes page
    ui::TextList* presetList = nullptr; ui::TextList* songList = nullptr; ui::SnapshotStrip* snapStrip = nullptr; ui::TimelineView* timeline = nullptr;
    juce::Component* morphEnds = nullptr;
    // radio page
    juce::Component* radioView = nullptr;
    juce::Component* weatherView = nullptr;
    juce::Component* impulseView = nullptr;
    // every control bound to a parameter, with its index: the ghost marks (what actually plays)
    struct Ghost { juce::Component* c; int index; int kind; };
    std::vector<Ghost> ghosts;
    // corpus page
    struct JobList; JobList* jobList = nullptr; juce::Component* offlineView = nullptr;
    // gain page
    struct GainView; GainView* gainView = nullptr;
    float outHold = -120; int outHoldAge = 0;
    // space page (Neurogrande)
    ui::TextList* spaceList = nullptr; juce::Component* roomView = nullptr;
    ui::SphereView* sphere = nullptr; ui::Goniometer* gonio = nullptr; ui::SpatialFeatures* spatFeat = nullptr;
    bool dragOver = false, built = false;
    std::unique_ptr<juce::Component> captureButton, presetButton;
    int tick = 0;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Editor)
};
} // namespace ns
