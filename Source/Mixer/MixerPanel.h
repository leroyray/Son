#pragma once
#include "../UI/Controls.h"
#include "MixerOps.h"

namespace son
{
/** Every mixer track as a menu. Tracks that `allowed` refuses are greyed out. */
juce::PopupMenu mixerTrackMenu (const Project&, Id current, const std::function<bool (Id)>& allowed, std::function<void (Id)> choose);

/** Mixer: channel strips, the selected track's ten effect slots, and an editor for its effects and routing. */
class MixerPanel final : public Panel, public juce::DragAndDropTarget, private Session::Listener, private juce::Timer
{
public:
    explicit MixerPanel (Session&);
    ~MixerPanel() override;
    void resized() override;
    void paint (juce::Graphics&) override;
    void visibilityChanged() override;
    std::function<void()> onShowPlugins;
    std::function<void (Id track, Id slot)> onOpenEffect;           // the window of a built-in one
    bool isInterestedInDragSource (const SourceDetails&) override;
    void itemDropped (const SourceDetails&) override;

    static constexpr int stripWidth = 46, masterWidth = 60, rowHeight = 21;   // row 0 is routing, rows 1 to 10 are the slots
    void selectRow (int);
    /** Moves every meter on by a frame. The timer calls it while the mixer can be seen. */
    void takeLevels();

private:
    class Strip;
    class SlotList;
    class Editor;
    void projectChanged() override { refresh(); }
    void selectionChanged() override { refresh(); }
    void timerCallback() override;
    void refresh();
    void layoutStrips();
    void addTrack();
    void showEffectMenu (int slot);
    void saveChain (Id track);
    void loadChain (Id track);
    [[nodiscard]] const MixerTrack& track() const;

    Session& session;
    int row = 1;
    std::unique_ptr<Strip> master;
    std::vector<std::unique_ptr<Strip>> strips;
    juce::Viewport stripView, editorView;
    juce::Component stripArea;
    std::unique_ptr<SlotList> slots;
    std::unique_ptr<Editor> editor;
    IconButton addButton;
    std::unique_ptr<juce::FileChooser> chooser;
};
} // namespace son
