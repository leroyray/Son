#pragma once
#include "Controls.h"
#include <unordered_set>

namespace son
{
/** The column on the left: this project's patterns, channels and sounds, the plugins, and the folders of
    this computer. Click a sound to hear it; drag it to the channel rack, the sampler or the playlist.

    Folders are listed and searched on background threads, so a slow disk never holds up the window. */
class BrowserPanel final : public juce::Component, private Session::Listener, private juce::ListBoxModel, private juce::Timer
{
public:
    explicit BrowserPanel (Session&);
    ~BrowserPanel() override;
    void resized() override;
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;

    enum class Tab { all, project, plugins, sounds, starred };
    void showTab (Tab);
    void addFolder (const juce::File&);                     // to the folders that are always listed
    void showFolder (const juce::File&, bool open);
    void search (const juce::String&);
    [[nodiscard]] bool busy() const { return listing > 0 || searching; }
    enum class Kind { group, folder, sound, project, plugin, pattern, channel, note };
    struct Row
    {
        Kind kind = Kind::note;
        juce::String name, key;                             // the key stays the same when the rows change
        int depth = 0;
        bool expandable = false, open = false;
        juce::String path;                                  // a file or folder, or a built-in sound's source
        Id id = 0;
        std::optional<juce::PluginDescription> plugin {};
    };
    [[nodiscard]] const std::vector<Row>& shown() const noexcept { return rows; }
    void use (int row);                                     // what a double-click does

    std::function<void (juce::File)> onOpenProject;
    std::function<void()> onOpenChannel, onFindPlugins, onClose;
    std::function<void (const juce::Result&)> onProblem;

private:
    struct Folder { bool ready = false; std::vector<juce::File> folders, files; };
    void projectChanged() override { rebuild(); }
    void selectionChanged() override { list.repaint(); }
    void timerCallback() override;
    int getNumRows() override { return static_cast<int> (rows.size()); }
    void paintListBoxItem (int, juce::Graphics&, int w, int h, bool selected) override;
    void listBoxItemClicked (int row, const juce::MouseEvent&) override;
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override { use (row); }
    void returnKeyPressed (int row) override;
    void selectedRowsChanged (int) override;
    juce::var getDragSourceDescription (const juce::SparseSet<int>&) override;
    juce::String getNameForRow (int) override;
    void rebuild();
    void addTo (std::vector<Row>&, const juce::File&, const juce::String& name, int depth);
    void request (const juce::File&);
    void startSearch();
    void toggle (const Row&);
    void hear (const Row&);
    void describe (const Row&);
    void showMenu (const Row&);
    void star (const juce::String& path);
    [[nodiscard]] const Row* row (int i) const { return i >= 0 && i < getNumRowsNow() ? &rows[static_cast<std::size_t> (i)] : nullptr; }
    [[nodiscard]] int getNumRowsNow() const { return static_cast<int> (rows.size()); }
    [[nodiscard]] std::vector<juce::File> searchedFolders() const;
    [[nodiscard]] bool usable (const juce::File&) const;

    Session& session;
    Tab tab = Tab::all;
    std::vector<Row> rows;
    std::unordered_set<juce::String> open;
    std::map<juce::String, Folder> folders;
    juce::StringArray own, starred, wildcards;
    std::vector<Row> found;
    juce::String wanted;
    std::uint32_t searchNumber = 0, heardAt = 0;
    int listing = 0;
    bool searching = false;
    juce::ListBox list { "Browser", this };
    juce::TextEditor searchBox;
    IconButton addButton, refreshButton, hearButton, closeButton;
    std::array<juce::Rectangle<int>, 5> tabs;
    juce::Rectangle<int> infoArea;
    juce::StringArray info;                                 // name, then "Label|value" lines
    SamplePtr shownSample;
    float shownProgress = -1;
    std::unique_ptr<juce::FileChooser> chooser;
    std::shared_ptr<std::atomic<std::uint32_t>> liveSearch = std::make_shared<std::atomic<std::uint32_t>> (0);
    juce::ThreadPool pool { juce::ThreadPoolOptions {}.withThreadName ("Browser").withNumberOfThreads (2) };    // last, so it stops first
    JUCE_DECLARE_WEAK_REFERENCEABLE (BrowserPanel)
};
} // namespace son
