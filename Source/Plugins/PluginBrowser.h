#pragma once
#include "../UI/Controls.h"

namespace son
{
/** Scanned plugins of one kind as a menu, grouped by maker when there are many. */
juce::PopupMenu pluginMenu (const Session&, bool instruments, std::function<void (juce::PluginDescription)> choose);

/** Instruments become a new channel. Effects go into the first free slot of the selected mixer track. */
void usePlugin (Session&, const juce::PluginDescription&);

/** Every plugin found, with search, scanning, and the reason why one is blocked. */
class PluginBrowser final : public juce::Component, private Session::Listener, private juce::ListBoxModel, private juce::Timer
{
public:
    explicit PluginBrowser (Session&);
    ~PluginBrowser() override;
    void resized() override;
    void paint (juce::Graphics&) override;
    void use (int row);
    [[nodiscard]] int rowCount() const { return static_cast<int> (rows.size()); }

private:
    struct Row { juce::String name, maker, kind, problem, path; std::optional<juce::PluginDescription> plugin; };
    void projectChanged() override { refresh(); }
    void timerCallback() override;
    int getNumRows() override { return rowCount(); }
    void paintListBoxItem (int, juce::Graphics&, int w, int h, bool selected) override;
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override { use (row); }
    void returnKeyPressed (int row) override { use (row); }
    void selectedRowsChanged (int) override { updateButtons(); }
    juce::String getNameForRow (int) override;
    juce::String getTooltipForRow (int) override;
    void refresh();
    void updateButtons();
    void addFolder();

    Session& session;
    std::vector<Row> rows;
    juce::TextEditor search;
    juce::ListBox list { "Plugins", this };
    CharButton addButton, scanButton, rescanButton, folderButton;
    std::unique_ptr<juce::FileChooser> chooser;
};
} // namespace son
