#pragma once
#include "../Automation/CurveEditor.h"
#include "../UI/Controls.h"
#include "../UI/Playhead.h"
#include "../UI/Pond.h"
#include "../UI/SidePanels.h"
#include "ClipOps.h"
#include <optional>

namespace son
{
/** The song: pattern, audio and automation clips arranged on tracks. */
class PlaylistPanel final : public Panel, public juce::DragAndDropTarget, public juce::FileDragAndDropTarget, private Session::Listener, private juce::ScrollBar::Listener, private juce::Timer
{
public:
    explicit PlaylistPanel (Session&);
    ~PlaylistPanel() override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;

    enum class Tool { draw, select, slice, erase, mute };
    void setTool (Tool);
    /** Asks for audio files and places them. Track 0 = wherever there is room. */
    void browseAudio (Id track = 0);
    /** Selects a clip and scrolls to it. */
    void showClip (Id);
    std::function<void (const juce::Result&)> onProblem;
    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void fileDragEnter (const juce::StringArray& files, int x, int y) override { fileDragMove (files, x, y); }
    void fileDragMove (const juce::StringArray&, int x, int y) override;
    void fileDragExit (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int x, int y) override;
    bool isInterestedInDragSource (const SourceDetails&) override;
    void itemDragEnter (const SourceDetails& d) override { itemDragMove (d); }
    void itemDragMove (const SourceDetails& d) override { fileDragMove ({}, d.localPosition.x, d.localPosition.y); }
    void itemDragExit (const SourceDetails&) override { fileDragExit ({}); }
    void itemDropped (const SourceDetails&) override;
    /** The column on the left has room for one list: showing patterns hides the audio clips, and the other way round. */
    void showPatterns (bool);
    void showSounds (bool);
    void showKoi (bool);
    /** For sessions: what is seen, and how it is edited. */
    [[nodiscard]] juce::var viewState() const;
    void restoreView (const juce::var&);
    [[nodiscard]] bool koiShown() const noexcept { return pond.swimming(); }
    PatternPanel patterns;
    SoundPanel sounds;
    std::function<void()> onOpenPattern;              // after a clip's pattern was selected for editing

    static constexpr int headerWidth = 196, rulerHeight = 20, markerHeight = 16, topHeight = rulerHeight + markerHeight;

private:
    void showSide (bool patternList, bool audioList);
    class Grid;
    class Header;
    class AudioStrip;
    struct View { double pixelsPerTick = 0.02, scrollTicks = 0; int scrollY = 0; };
    enum class Snap { bar, half, beat, step, off };

    void projectChanged() override;
    void selectionChanged() override { projectChanged(); }
    void scrollBarMoved (juce::ScrollBar*, double) override;
    void timerCallback() override;
    void editClips (const juce::String& name, const std::function<void (Clips&)>&);
    void editProject (const juce::String& name, const std::function<void (Project&)>& change) { session.store.edit (name.toStdString(), change); }
    void scrolled();
    void zoom (double factor, double anchorTick);
    void fit();
    void showSnapMenu();
    void setSnap (Snap);
    void showEditMenu();
    void showClipMenu (juce::Rectangle<int> below);            // of the selected clips; on the screen
    void openPattern (Id);
    void pickClip (Id);                                        // the draw tool makes copies of this audio clip from now on
    [[nodiscard]] Id trackForDrop (juce::Point<int> inGrid);    // adds a track if dropped below the last one
    void importFiles (const juce::Array<juce::File>&, Id track, Tick at);
    void replaceFile (const std::string& source);
    void renameClips();
    void editAudioClips (const juce::String& name, const std::function<void (AudioRegion&)>& change) { editProject (name, [&] (Project& p) { editAudio (p, selection, change); }); }
    void normalize();
    void selectionMoved();                                     // shows the settings of audio clips or the curve of an automation clip
    [[nodiscard]] juce::PopupMenu takeMenu() const;
    [[nodiscard]] juce::PopupMenu tempoMenu();
    [[nodiscard]] const Clip* firstAudioClip() const;          // of the selection
    [[nodiscard]] const Clip* firstAutomationClip() const;
    void addMarker (Tick);
    [[nodiscard]] Tick snapTicks() const;
    [[nodiscard]] int trackTop (std::size_t index) const;      // in grid coordinates
    [[nodiscard]] int contentHeight() const;

    Session& session;
    View view;
    Tool tool = Tool::draw;
    Snap snap = Snap::bar;
    bool follow = true, recordingShown = false;
    ClipSelection selection;
    Clips clipboard;
    juce::Component headerArea;
    std::vector<std::unique_ptr<Header>> headers;
    Pond pond;
    std::unique_ptr<Grid> grid;
    std::unique_ptr<Playhead> playhead, curvePlayhead;
    std::unique_ptr<AudioStrip> strip;
    std::unique_ptr<AutomationStrip> automation;
    std::unique_ptr<juce::FileChooser> chooser;
    std::optional<juce::Point<int>> dropAt;           // in grid coordinates
    std::array<std::unique_ptr<CharButton>, 5> toolButtons;
    SideTab patternTab, audioTab;
    CharButton snapButton, editButton, trackButton;
    juce::ScrollBar horizontal { false }, vertical { true };
};
} // namespace son
