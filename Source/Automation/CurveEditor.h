#pragma once
#include "../UI/Controls.h"
#include "Automation.h"

namespace son
{
/** Everything in the project that can be automated, by owner. */
juce::PopupMenu automationMenu (const Session&, const AutomationTarget& current, std::function<void (const AutomationTarget&)> choose);
/** What a control shows at this position. */
juce::String formatPosition (const TargetInfo&, float position);

/** Draws and edits the curve of one automation clip. It shares its time axis with the playlist above it. */
class CurveEditor final : public juce::Component
{
public:
    struct Axis
    {
        std::function<double (int)> tickAt;          // x to song position
        std::function<int (double)> xAt;
        std::function<Tick()> snap;
    };
    CurveEditor (Session&, Axis);
    /** 0 = none. */
    void setClip (Id);
    [[nodiscard]] const Clip* clip() const;
    std::function<void (const juce::String&)> onHover;   // the value under the mouse, or empty
    bool drawing = false;                                // drags draw freehand

    void paint (juce::Graphics&) override;
    bool keyPressed (const juce::KeyPress&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override { if (onHover) onHover ({}); hot = {}; repaint(); }
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void focusGained (FocusChangeType) override { repaint(); }
    void focusLost (FocusChangeType) override { repaint(); }

private:
    enum class Part { none, point, bend };
    /** `origin` is where the pass of the curve that was hit begins in the song. */
    struct Spot { Part part = Part::none; std::size_t index = 0; Tick origin = 0; bool operator== (const Spot&) const = default; };
    void change (const char* name, const std::function<void (AutomationPoints&)>&);
    void eachPass (const Clip&, const std::function<void (Tick origin, Tick from, Tick to)>&) const;   // those that can be seen; from and to in the song
    [[nodiscard]] juce::Point<int> pointAt (Tick origin, const AutomationPoint&) const;
    [[nodiscard]] std::optional<juce::Point<int>> handleAt (Tick origin, const AutomationPoints&, std::size_t) const;
    [[nodiscard]] Spot spotAt (juce::Point<int>) const;
    [[nodiscard]] float valueAt (int y) const;
    [[nodiscard]] int yFor (float value) const;
    [[nodiscard]] Tick snapped (Tick songTick, const juce::ModifierKeys&) const;
    [[nodiscard]] Tick originAt (const Clip&, double songTick) const;
    void hover (juce::Point<int>);
    void showMenu (Spot);

    Session& session;
    Axis axis;
    Id id = 0;
    Spot held, hot;
    std::optional<std::size_t> active;                   // the point that keys act on
    AutomationPoints original;
    juce::Point<int> grab;
    enum class Drag { none, edit, stroke } drag = Drag::none;
    Tick strokeAt = 0, strokeFrom = 0, strokeTo = 0;
    float strokeValue = 0;
};

/** Below the playlist's grid while an automation clip is selected: what it moves, how it repeats, and its curve. */
class AutomationStrip final : public juce::Component
{
public:
    static constexpr int height = 132;
    AutomationStrip (Session&, CurveEditor::Axis, int labelWidth, int rightMargin);
    void setClip (Id);
    void refresh();
    [[nodiscard]] juce::PopupMenu loopMenu();
    void retarget (const AutomationTarget&);
    void resized() override;
    void paint (juce::Graphics&) override;

private:
    Session& session;
    int left, right;
    juce::String hovered;
    CharButton target, loop, pen;
    CurveEditor editor;
};
} // namespace son
