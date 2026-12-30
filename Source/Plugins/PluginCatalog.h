#pragma once
#include "../Project/Model.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include <mutex>
#include <optional>
#include <thread>

namespace son
{
/** The VST3 plugins on this computer. Each file is opened by a separate program, so a plugin
    that crashes or hangs is only marked as blocked. Message thread, except for the scan itself. */
class PluginCatalog
{
public:
    struct Options
    {
        juce::File store;                            // where the list is kept between runs
        juce::File scanner;                          // the program that opens plugin files
        juce::FileSearchPath folders;                // besides the ones the user adds
        int timeoutMs = 120000;                       // for one file
    };
    struct File
    {
        juce::String path;
        juce::int64 modified = 0;
        juce::String problem;                        // why it is blocked; empty when usable
        juce::Array<juce::PluginDescription> types;
    };

    explicit PluginCatalog (Options);
    ~PluginCatalog();

    /** Looks for new, changed and removed files, or opens every one again. */
    void scan (bool everything);
    void cancelScan();
    [[nodiscard]] bool isScanning() const noexcept { return scanning; }
    [[nodiscard]] juce::String progress() const;
    /** Takes in what the scan has found. True when the list changed. */
    bool poll();

    [[nodiscard]] const std::vector<File>& files() const noexcept { return list; }
    [[nodiscard]] bool isEmpty() const noexcept { return list.empty(); }
    /** Usable plugins of one kind, by name. */
    [[nodiscard]] std::vector<juce::PluginDescription> plugins (bool instruments) const;
    /** Only scanned, unblocked plugins are ever found, so a project cannot make Son load a file. */
    [[nodiscard]] std::optional<juce::PluginDescription> find (const PluginRef&) const;
    /** Why find() has nothing. */
    [[nodiscard]] juce::String problemWith (const PluginRef&) const;
    void unblock (const juce::String& path);
    void addFolder (const juce::File&);
    [[nodiscard]] juce::FileSearchPath extraFolders() const { return extra; }

    /** Leaves a mark while a plugin loads. If Son dies meanwhile, the next start blocks that plugin. */
    class LoadGuard
    {
    public:
        LoadGuard (const PluginCatalog& c, const juce::String& path) : mark (c.markFile()) { mark.replaceWithText (path); }
        ~LoadGuard() { mark.deleteFile(); }
        LoadGuard (const LoadGuard&) = delete;
        LoadGuard& operator= (const LoadGuard&) = delete;
    private:
        juce::File mark;
    };
    /** Name of the plugin that took Son down last time, if one did. */
    [[nodiscard]] juce::String culprit() const { return blamed; }

private:
    void run (std::vector<File> known, juce::FileSearchPath, bool everything);
    [[nodiscard]] File examine (const juce::String& path);
    [[nodiscard]] juce::File markFile() const { return options.store.getSiblingFile ("plugin-loading.txt"); }
    void load();
    void save() const;

    Options options;
    juce::FileSearchPath extra;
    std::vector<File> list;
    juce::String blamed;
    std::thread worker;
    std::atomic<bool> scanning { false }, cancelled { false };
    mutable std::mutex mutex;                        // guards the four below
    std::vector<File> found;
    std::vector<juce::String> present;
    bool finished = false;
    juce::String current;
};

[[nodiscard]] PluginRef refTo (const juce::PluginDescription&);
} // namespace son
