#pragma once
#include "../Application/Session.h"

namespace son
{
/** What travels when something is dragged from the browser or the pattern list to another window. */
struct Dragged
{
    enum class Kind { nothing, sound, pattern, plugin };
    Kind kind = Kind::nothing;
    juce::String value;                 // a sound's source, a pattern's id, or a plugin's identifier

    static Dragged from (const juce::var& description)
    {
        const auto text = description.toString();
        for (auto [prefix, kind] : { std::pair { "sound:", Kind::sound }, { "pattern:", Kind::pattern }, { "plugin:", Kind::plugin } })
            if (text.startsWith (prefix)) return { kind, text.fromFirstOccurrenceOf (":", false, false) };
        return {};
    }
    [[nodiscard]] juce::String description() const { return (kind == Kind::sound ? "sound:" : kind == Kind::pattern ? "pattern:" : "plugin:") + value; }
    [[nodiscard]] Id pattern() const { return static_cast<Id> (value.getLargeIntValue()); }
    [[nodiscard]] std::optional<juce::PluginDescription> plugin (const Session& s) const
    {
        for (bool instruments : { true, false }) for (auto& d : s.catalog.plugins (instruments)) if (d.createIdentifierString() == value) return d;
        return {};
    }
};
} // namespace son
