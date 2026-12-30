#pragma once
#include "Theme.h"

namespace son
{
/** Koi made of glowing characters, swimming in the dark behind the playlist. They find their own way, so it
    never repeats. It only moves while it can be seen. */
class Pond final : public juce::Component, private juce::Timer
{
public:
    Pond();
    ~Pond() override;
    void setSwimming (bool);                                // false leaves the dark without koi
    [[nodiscard]] bool swimming() const noexcept { return on; }
    void advance (double seconds);                          // what the timer does
    void paint (juce::Graphics&) override;
    void resized() override;
    void lookAndFeelChanged() override;
    void visibilityChanged() override { wake(); }
    void parentHierarchyChanged() override { wake(); }

private:
    struct Scene;
    void timerCallback() override;
    void wake();
    void repaintSeen();
    std::unique_ptr<Scene> scene;
    bool on = true;
};
} // namespace son
