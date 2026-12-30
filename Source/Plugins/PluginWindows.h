#pragma once
#include "../Application/Session.h"

namespace son
{
/** The plugins' own editors, one window each. */
class PluginWindows
{
public:
    /** Windows stay in front of `main`. */
    PluginWindows (Session&, juce::Component& main);
    ~PluginWindows();
    void open (Id owner);
    void close (Id owner);
    [[nodiscard]] juce::Component* find (Id owner) const;

private:
    class Window;
    Session& session;
    juce::Component& main;
    std::map<Id, std::unique_ptr<Window>> windows;
    std::map<Id, juce::Point<int>> places;          // where each one was last closed
    JUCE_DECLARE_WEAK_REFERENCEABLE (PluginWindows)
};
} // namespace son
