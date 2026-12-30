#pragma once
#include "../UI/Controls.h"
#include "../UI/Playhead.h"
#include "NoteOps.h"

namespace son
{
/** Piano roll for the selected channel in the selected pattern. */
class PianoRollPanel final : public Panel, private Session::Listener, private juce::ScrollBar::Listener
{
public:
    explicit PianoRollPanel (Session&);
    ~PianoRollPanel() override;
    void resized() override;
    void paint (juce::Graphics&) override;
    /** Handles editing shortcuts; the main window forwards keys here. */
    bool keyPressed (const juce::KeyPress&) override;

    enum class Tool { draw, select, slice, erase, mute };
    void setTool (Tool);
    /** For sessions: what is seen, and how it is edited. */
    [[nodiscard]] juce::var viewState() const;
    void restoreView (const juce::var&);

    // Shared view state
    struct View { double pixelsPerTick = 0.2; int rowHeight = 14; double scrollTicks = 0; double topPitch = 84; };
    Session& session;
    View view;
    Tool tool = Tool::draw;
    Tick snap = kStepTicks;                           // 1 = off
    Tick lastLength = kStepTicks;
    Scale scale;
    bool highlightScale = true, snapToScale = false, ghosts = true;
    Selection selection;

    [[nodiscard]] Notes notes() const;                // steps appear as notes until edited here
    void editNotes (const juce::String& name, const std::function<void (Notes&)>&);
    void scrolled();                                  // clamps the view and updates everything that follows it
    void zoom (double horizontal, int rowDelta, double anchorTick);

    static constexpr int keyboardWidth = 52, rulerHeight = 18;
    /** The velocity lane gives way to the notes when the panel is short. */
    [[nodiscard]] int velocityHeight() const { return content().getHeight() < 190 ? 0 : 56; }

private:
    class Grid;
    void projectChanged() override;
    void selectionChanged() override;
    void scrollBarMoved (juce::ScrollBar*, double) override;
    void showSnapMenu();
    void setSnap (Tick);
    void showScaleMenu();
    void showEditMenu();
    void updateStatus();
    void fit();
    void fitIfNeeded();
    void saveScale();

    Notes clipboard;
    std::unique_ptr<Grid> grid;
    std::unique_ptr<Playhead> playhead;
    std::array<std::unique_ptr<CharButton>, 5> toolButtons;
    CharButton snapButton, scaleButton, editButton;
    juce::ScrollBar horizontal { false }, vertical { true };
    juce::Rectangle<int> statusArea;                  // the line at the bottom: what is selected or under the mouse
    juce::String status, others;                      // and whose notes are dotted
    std::optional<std::size_t> hovered;
    Id shownPattern = 0, shownChannel = 0;
    Tick fittedLength = 0;                            // the view follows the pattern length until the user zooms
    bool autoFit = true;
};
} // namespace son
