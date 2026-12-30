#pragma once
#include "../Application/Session.h"

/*  The user's own presets for built-in effects: one file each, in a folder for every kind of effect.
    They hold the settings and the mix, and leave bypass and sidechain as they are. */
namespace son::effectPresetFiles
{
inline constexpr const char* extension = ".soneffect";

/** By name. */
[[nodiscard]] juce::Array<juce::File> list (const Session&, EffectType);
/** Where a preset of this name belongs. No file if nothing of the name can be used. */
[[nodiscard]] juce::File fileFor (const Session&, EffectType, const juce::String& name);
/** Keeps the effect's settings, in place of a preset with the same name. */
juce::Result save (Session&, Id track, Id slot, const juce::String& name);
/** Gives the effect a preset's settings, as one undo step. */
juce::Result load (Session&, Id track, Id slot, const juce::File&);

/** The presets that come with Son, then the user's own, and saving. For the button `target` of an effect's window. */
[[nodiscard]] juce::PopupMenu menu (Session&, Id track, Id slot, juce::Component& target);
} // namespace son::effectPresetFiles
