#pragma once
#include "../Project/Model.h"
#include <juce_core/juce_core.h>

/*  A plugin's settings under a name of the user's own, for any project. Each plugin has a folder
    below `root`, named after it and its id, because two makers can give plugins the same name. */
namespace son::pluginPresets
{
inline constexpr const char* extension = ".sonplugin";

[[nodiscard]] juce::File folder (const juce::File& root, const PluginRef&);
/** By name. */
[[nodiscard]] juce::Array<juce::File> list (const juce::File& root, const PluginRef&);
/** Where a preset of this name belongs. No file if nothing of the name can be used. */
[[nodiscard]] juce::File fileFor (const juce::File& root, const PluginRef&, const juce::String& name);

/** Writes the plugin's name, id and settings. */
juce::Result save (const PluginRef&, const juce::File&);
/** Puts the settings and the preset's name into `plugin`. Refuses the settings of any other plugin. */
juce::Result load (const juce::File&, PluginRef& plugin);
} // namespace son::pluginPresets
