#pragma once
#include "Controls.h"

namespace son
{
/** Rename, colour, clone and delete. */
juce::PopupMenu patternMenu (Session&, Id pattern);
void newPattern (Session&);

/** The patterns, beside the playlist: click to choose, drag to place, right-click for more. */
class PatternPanel final : public juce::Component, private Session::Listener, private juce::ListBoxModel
{
public:
    explicit PatternPanel (Session&);
    ~PatternPanel() override;
    void resized() override;
    std::function<void()> onOpenPattern;

private:
    void projectChanged() override;
    void selectionChanged() override { projectChanged(); }
    int getNumRows() override;
    void paintListBoxItem (int row, juce::Graphics&, int w, int h, bool selected) override;
    void listBoxItemClicked (int row, const juce::MouseEvent&) override;
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override;
    void selectedRowsChanged (int row) override;
    juce::String getNameForRow (int row) override;
    juce::var getDragSourceDescription (const juce::SparseSet<int>&) override;
    [[nodiscard]] const Pattern* at (int row) const;

    Session& session;
    juce::ListBox list { "Patterns", this };
    IconButton addButton;
};

/** One of the names above the list beside the playlist: the lit one is shown. */
class SideTab final : public juce::Button
{
public:
    SideTab (const juce::String& text, const juce::String& help, std::function<void()> action);
    void paintButton (juce::Graphics&, bool over, bool down) override;

private:
    juce::String label;
};

/** Which mixer track all clips of a sound go to. Nothing = the one of the playlist track that each clip is on. */
void routeSound (Session&, Id sound, std::optional<Id> mixerTrack);
juce::PopupMenu soundRouteMenu (Session&, Id sound);

/** The project's audio files, beside the playlist: click to hear, drag to place, click the route to choose a mixer track. */
class SoundPanel final : public juce::Component, private Session::Listener, private juce::ListBoxModel
{
public:
    explicit SoundPanel (Session&);
    ~SoundPanel() override;
    void resized() override;
    void paint (juce::Graphics&) override;
    std::function<void()> onImport;
    std::function<void (const std::string& source)> onSelectClips, onReplace;
    static constexpr int rowHeight = 42, routeLeft = 56;

private:
    void projectChanged() override;
    int getNumRows() override { return static_cast<int> (session.project().sounds.size()); }
    void paintListBoxItem (int row, juce::Graphics&, int w, int h, bool selected) override;
    void listBoxItemClicked (int row, const juce::MouseEvent&) override;
    juce::String getNameForRow (int row) override;
    juce::String getTooltipForRow (int row) override;
    juce::var getDragSourceDescription (const juce::SparseSet<int>&) override;
    [[nodiscard]] const Sound* at (int row) const;
    [[nodiscard]] juce::String routeName (const Sound&) const;

    Session& session;
    juce::ListBox list { "Audio clips", this };
    IconButton addButton;
};
} // namespace son
