#pragma once
#include "Theme.h"

namespace son
{
/** A vertical line that follows playback. Lies over an editor and only repaints thin strips.

    A strip is painted one display refresh after it is requested, by which time a
    newer position has arrived, so `line` trails one step behind and always sits
    inside a strip that is about to be painted. */
class Playhead final : public juce::Component
{
public:
    /** `position` returns the x to draw at, or -1 to hide. */
    explicit Playhead (std::function<int()> position) : xNow (std::move (position)), vblank (this, [this] { update(); })
    {
        setInterceptsMouseClicks (false, false);
        setAccessible (false);
    }
    void paint (juce::Graphics& g) override
    {
        if (line < 0) return;
        const auto white = Theme::get().text;
        for (int i = 1; i <= glow; ++i)
        {
            g.setColour (white.withAlpha (0.20f * static_cast<float> (glow + 1 - i) / static_cast<float> (glow)));
            g.fillRect (line - i, 0, 1, getHeight());
            g.fillRect (line + 1 + i, 0, 1, getHeight());
        }
        g.setColour (white);
        g.fillRect (line, 0, 2, getHeight());
        if (! headed) return;
        juce::Path head;
        const float x = static_cast<float> (line) + 1;
        head.addTriangle (x - 5, 0, x + 5, 0, x, 8);
        g.fillPath (head);
    }

    bool headed = false;                                        // with a triangle at the top

private:
    static constexpr int glow = 4;
    void update()
    {
        const int previous = std::exchange (line, upcoming);
        upcoming = xNow();
        if (previous == line && line == upcoming) return;
        for (int strip : { previous, line, upcoming })
            if (strip >= 0) repaint (strip - glow, 0, 2 + 2 * glow, getHeight());
    }
    std::function<int()> xNow;
    int line = -1, upcoming = -1;
    juce::VBlankAttachment vblank;
};
} // namespace son
