#pragma once
#include "PluginCatalog.h"
#include "PluginInstance.h"

namespace son
{
/** Keeps one running plugin for every plugin channel and effect slot of the project.

    The project holds each plugin's settings as a snapshot. sync() pushes a snapshot into the
    plugin when undo or loading changed it; collect() reports what the user changed inside the
    plugin, to be written back. Message thread. */
class PluginHost
{
public:
    explicit PluginHost (PluginCatalog& c) : catalog (c) {}

    /** Loads, updates and drops plugins to match the project. */
    void sync (const Project&, double sampleRate);
    [[nodiscard]] std::shared_ptr<PluginInstance> instance (Id owner) const;
    /** Why a plugin is not running; empty when it is. */
    [[nodiscard]] juce::String problem (Id owner) const;
    /** From now on the user can change this plugin. What it changes by itself while its window opens does not count. */
    void windowOpened (Id owner);
    /** Call before another project replaces this one: closes the windows and forgets what the user touched. */
    void beginProject();
    /** Tries plugins that failed once more, after a scan. */
    void retryFailed();

    struct Change
    {
        Id owner = 0;
        std::string plugin;
        Cow<std::string> before, after;
        bool byUser = true;                          // false when the plugin only tidied up what it was given
    };
    /** Settings changed since the last call. Waits until the user has let go, unless `everything` is wanted now. */
    std::vector<Change> collect (bool everything);
    /** True once after any plugin's latency changed. */
    bool latencyChanged();

    std::function<void (Id)> onRemoved;              // before a plugin goes away, so that its window can close

private:
    struct Entry
    {
        PluginRef ref;                               // `state` is the snapshot the plugin was last in step with
        std::shared_ptr<PluginInstance> plugin;
        juce::String error;
        std::string actual;                          // what the plugin itself said right then
        std::uint32_t seenEdits = 0;
        double changedAt = 0, appliedAt = 0;
        int latency = 0;
    };
    void apply (Entry&);

    PluginCatalog& catalog;
    std::map<Id, Entry> entries;
    double rate = 0;
};

/** Every plugin the project uses, with the channel or effect slot it belongs to. */
[[nodiscard]] std::vector<std::pair<Id, const PluginRef*>> pluginsOf (const Project&);
/** One of them, for writing; null when it is not there. */
[[nodiscard]] PluginRef* pluginOf (Project&, Id owner);
/** Its settings alone. */
[[nodiscard]] Cow<std::string>* pluginState (Project&, Id owner);
} // namespace son
