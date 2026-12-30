#pragma once
#include "../Application/Session.h"
#include "../Project/SessionFile.h"
#include "Controls.h"

namespace son
{
/** The saved sessions, to open one. */
class SessionList final : public juce::Component, private juce::ListBoxModel
{
public:
    explicit SessionList (Session&);
    void resized() override;
    void paint (juce::Graphics&) override;
    [[nodiscard]] int rowCount() const { return static_cast<int> (entries.size()); }
    void open (int row);
    std::function<void (const juce::File&)> onOpen;
    std::function<void()> onBrowse;                 // for files that are somewhere else

private:
    int getNumRows() override { return rowCount(); }
    void paintListBoxItem (int, juce::Graphics&, int w, int h, bool selected) override;
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override { open (row); }
    void returnKeyPressed (int row) override { open (row); }
    juce::String getNameForRow (int) override;
    void close();

    const juce::File folder;
    std::vector<sessionFile::Entry> entries;
    juce::ListBox list { "Sessions", this };
    CharButton folderButton, browseButton, openButton;
};
} // namespace son
