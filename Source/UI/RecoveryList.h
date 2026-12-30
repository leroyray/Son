#pragma once
#include "../Application/Session.h"
#include "Controls.h"

namespace son
{
/** Unsaved work that was left behind when Son did not close normally. Nothing is deleted without asking. */
class RecoveryList final : public juce::Component, private juce::ListBoxModel
{
public:
    explicit RecoveryList (Session&);
    void resized() override;
    void paint (juce::Graphics&) override;
    [[nodiscard]] int rowCount() const { return static_cast<int> (copies.size()); }
    void recover (int row);
    /** Deletes a copy for good, after the question whether to. */
    void discard (int row);
    void discardNow (const juce::String& id);
    std::function<void (const juce::String& id)> onRecover;

private:
    int getNumRows() override { return rowCount(); }
    void paintListBoxItem (int, juce::Graphics&, int w, int h, bool selected) override;
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override { recover (row); }
    void returnKeyPressed (int row) override { recover (row); }
    void selectedRowsChanged (int) override { repaint(); }
    juce::String getNameForRow (int) override;
    void refresh();
    void close();

    Session& session;
    std::vector<Recovery::Copy> copies;
    juce::ListBox list { "Unsaved work", this };
    CharButton laterButton, discardButton, recoverButton;
};
} // namespace son
