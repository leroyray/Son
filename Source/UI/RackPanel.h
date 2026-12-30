#pragma once
#include "Controls.h"

namespace son
{
/** Channel rack: one row per channel with its light, pan, volume, mixer track, name and steps.
    Sounds dropped on a sampler replace its sound; dropped elsewhere they become a new channel. */
class RackPanel final : public Panel, public juce::DragAndDropTarget, public juce::FileDragAndDropTarget,
                        private Session::Listener, private juce::Timer, private juce::ScrollBar::Listener
{
public:
    explicit RackPanel (Session&);
    ~RackPanel() override;
    void resized() override;
    void paint (juce::Graphics&) override;
    std::function<void()> onShowPlugins, onOpenChannel, onOpenPianoRoll;
    enum class StepMode { toggle, velocity, probability, pitch };
    enum class Filter { all, samplers, synths, plugins };
    void setFilter (Filter);

    bool isInterestedInDragSource (const SourceDetails&) override;
    void itemDragEnter (const SourceDetails& d) override { itemDragMove (d); }
    void itemDragMove (const SourceDetails&) override;
    void itemDragExit (const SourceDetails&) override { showDrop (-1); }
    void itemDropped (const SourceDetails&) override;
    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void fileDragEnter (const juce::StringArray&, int x, int y) override { showDrop (rowAt ({ x, y })); }
    void fileDragMove (const juce::StringArray&, int x, int y) override { showDrop (rowAt ({ x, y })); }
    void fileDragExit (const juce::StringArray&) override { showDrop (-1); }
    void filesDropped (const juce::StringArray&, int x, int y) override;

private:
    class StepGrid;
    class Row;
    void projectChanged() override { refresh(); }
    void selectionChanged() override;
    void timerCallback() override;
    void scrollBarMoved (juce::ScrollBar*, double start) override { stepScroll = juce::roundToInt (start); list.repaint(); }
    void refresh();
    void showAddMenu();
    void showStepsMenu();
    void showFilterMenu();
    void setMode (StepMode);
    void layoutSteps();
    void scrollSteps (int to) { stepBar.setCurrentRangeStart (to); }
    /** How many steps a click past the end adds: 4, or a bar if the user prefers. */
    [[nodiscard]] int growth() const;
    void showDrop (int target);
    /** The sampler under a point: its index among the rows, or the number of rows for "a new channel". */
    [[nodiscard]] int rowAt (juce::Point<int>) const;
    void drop (const juce::StringArray& sources, int target);

    Session& session;
    StepMode mode = StepMode::toggle;
    Filter filter = Filter::all;
    juce::Viewport viewport;
    juce::Component list;
    std::vector<std::unique_ptr<Row>> rows;
    IconButton addButton;
    CharButton stepsButton, filterButton;
    std::array<std::unique_ptr<CharButton>, 4> modeButtons;
    juce::ScrollBar stepBar { false };
    int playingStep = -1, stepWidth = 24, stepScroll = 0, shownSteps = kDefaultSteps, dropTarget = -1;
};
} // namespace son
