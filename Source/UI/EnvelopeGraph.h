#pragma once
#include "Controls.h"

namespace son
{
/** Delay, attack, hold, decay, sustain and release as a line whose corners can be dragged. */
class EnvelopeGraph final : public juce::Component, public juce::SettableTooltipClient
{
public:
    std::function<Envelope()> get;
    std::function<void (const std::function<void (Envelope&)>&)> change;
    std::function<void (bool)> gesture;

    std::function<bool()> isOn;                                     // drawn grey while off; empty = always on
    bool noDelay = false;                                           // starts with the attack
    bool marksEnd = false;                                          // shows where the note ends

    std::function<std::pair<int, float>()> live;                    // the stage (as EnvelopeState counts them) and the level of what sounds

    EnvelopeGraph() { setTitle ("Envelope"); setTooltip ("Drag a corner to shape the envelope."); }
    void paint (juce::Graphics& g) override
    {
        const auto& t = Theme::get();
        drawWell (g, getLocalBounds());
        drawGrid (g, getLocalBounds().reduced (1), 8, getHeight() > 100 ? 8 : 4);
        const auto p = corners (get());
        juce::Path line;
        line.startNewSubPath (left(), bottom());
        for (auto& c : p) line.lineTo (c);
        auto area = line;
        area.closeSubPath();
        const bool on = isOn == nullptr || isOn();
        if (marksEnd)
        {
            const float x = p[3].x;
            g.setColour (t.dim);
            g.drawDashedLine ({ x, top(), x, bottom() }, std::array<float, 2> { 3.0f, 3.0f }.data(), 2, 1.0f);
            g.setFont (monoFont (6.0f));
            g.drawText ("note ends", juce::roundToInt (x) + 4, 3, 60, 11, juce::Justification::centredLeft, false);
        }
        drawTrace (g, line, area, { on ? t.accent : t.dim, 1.8f, on ? 0.26f : 0.0f, on });
        for (int i = noDelay ? 1 : 0; i < static_cast<int> (p.size()); ++i)
        {
            const bool lit = i == held || i == hover;
            const auto box = juce::Rectangle<int> (lit ? 9 : 7, lit ? 9 : 7).withCentre (p[static_cast<std::size_t> (i)].roundToInt());
            if (lit) drawGlow (g, box, t.text, 0.35f, 3);
            g.setColour (on || lit ? t.text : t.dim);
            g.fillRect (box);
        }
        if (live == nullptr) return;
        const auto [phase, level] = live();
        if (phase < 2) return;
        const float y = bottom() - level * (bottom() - top());
        const auto between = [&] (juce::Point<float> a, juce::Point<float> b) { return std::abs (b.y - a.y) < 0.5f ? b.x : a.x + (b.x - a.x) * juce::jlimit (0.0f, 1.0f, (y - a.y) / (b.y - a.y)); };
        const float x = phase == 2 ? between (p[0], p[1]) : phase == 3 ? p[2].x : phase == 4 ? between (p[2], p[3]) : between (p[3], p[4]);
        const auto dot = juce::Rectangle<float> (7, 7).withCentre ({ x, y });
        drawGlow (g, dot.toNearestInt(), t.second, 0.5f, 4);
        g.setColour (t.second);
        g.fillEllipse (dot);
    }
    void mouseMove (const juce::MouseEvent& e) override { if (const int n = nearest (e.position); n != hover) { hover = n; repaint(); } }
    void mouseExit (const juce::MouseEvent&) override { hover = -1; repaint(); }
    void mouseDown (const juce::MouseEvent& e) override { held = nearest (e.position); if (held >= 0) gesture (true); }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (held < 0) return;
        const auto p = corners (get());
        const float from = held == 0 ? left() : p[static_cast<std::size_t> (held) - 1].x;
        const float time = timeFor (e.position.x - from);
        change ([&] (Envelope& x)
        {
            if (held == 0) x.delay = time;
            if (held == 1) x.attack = time;
            if (held == 2) x.hold = time;
            if (held == 3) { x.decay = std::max (0.001f, time); x.sustain = juce::jlimit (0.0f, 1.0f, (bottom() - e.position.y) / (bottom() - top())); }
            if (held == 4) x.release = std::max (0.001f, time);
        });
    }
    void mouseUp (const juce::MouseEvent&) override { if (std::exchange (held, -1) >= 0) gesture (false); repaint(); }

private:
    static constexpr float longest = 5.0f, bend = 0.4f;             // short times get most of the room
    [[nodiscard]] float left() const { return 7; }
    [[nodiscard]] float top() const { return 8; }
    [[nodiscard]] float bottom() const { return static_cast<float> (getHeight()) - 8; }
    [[nodiscard]] float stage() const { return (static_cast<float> (getWidth()) - 14) / (noDelay ? 4.0f : 5.0f); }
    [[nodiscard]] float widthFor (float t) const { return stage() * std::pow (juce::jlimit (0.0f, 1.0f, t / longest), bend); }
    [[nodiscard]] float timeFor (float w) const { return longest * std::pow (juce::jlimit (0.0f, 1.0f, w / stage()), 1.0f / bend); }
    [[nodiscard]] std::array<juce::Point<float>, 5> corners (const Envelope& e) const
    {
        const float a = left() + (noDelay ? 0.0f : widthFor (e.delay)), b = a + widthFor (e.attack), c = b + widthFor (e.hold), d = c + widthFor (e.decay);
        const float level = bottom() - e.sustain * (bottom() - top());
        return { { { a, bottom() }, { b, top() }, { c, top() }, { d, level }, { d + widthFor (e.release), bottom() } } };
    }
    [[nodiscard]] int nearest (juce::Point<float> at) const
    {
        // Corners may lie on top of each other: the last one wins, so a time of nothing can still be pulled out.
        const auto p = corners (get());
        int best = -1;
        float distance = 11;
        for (int i = noDelay ? 1 : 0; i < 5; ++i) if (const float d = p[static_cast<std::size_t> (i)].getDistanceFrom (at); d <= distance) { best = i; distance = d; }
        return best;
    }
    int held = -1, hover = -1;
};
} // namespace son
