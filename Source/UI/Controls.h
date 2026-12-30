#pragma once
#include "../Application/Session.h"
#include "Light.h"
#include "Panel.h"

namespace son
{
/** A flat button with a word on it. Fills with its colour while on. With `edged` it has a thin frame at rest. */
class CharButton final : public juce::Button
{
public:
    CharButton (const juce::String& text, const juce::String& accessibleName, std::function<void()> action = {});
    void setText (const juce::String& t) { if (t != label) { label = t; repaint(); } }
    /** Form style: a caption on the left, the button on the right. */
    void setCaption (const juce::String& c) { caption = c; }
    std::function<juce::Colour()> onColour;
    bool edged = false;
    [[nodiscard]] int idealWidth() const { return (label.length() + 2) * kCellW + 2; }
    void paintButton (juce::Graphics&, bool over, bool down) override;

private:
    juce::String label, caption;
};

/** A flat button with an icon. While on its icon takes the colour, or with `solid` the whole button does. */
class IconButton final : public juce::Button
{
public:
    IconButton (Icon, const juce::String& accessibleName, std::function<void()> action = {});
    void setIcon (Icon i) { if (i != icon) { icon = i; repaint(); } }
    std::function<juce::Colour()> onColour;
    std::function<juce::Colour()> restColour;                 // of the icon while off
    bool framed = true, solid = false, prominent = false;     // prominent: the frame shines
    void paintButton (juce::Graphics&, bool over, bool down) override;

private:
    Icon icon;
};

/** A small light that is also a switch. */
class Led final : public juce::Button
{
public:
    explicit Led (const juce::String& accessibleName, std::function<void()> action = {});
    std::function<juce::Colour()> onColour;
    void paintButton (juce::Graphics&, bool over, bool down) override;
};

/** A slider tied to a value in the project. Each drag is one undo step. With a target, a right-click
    automates it, and it shows where automation holds it. */
class BoundSlider : public juce::Slider, private juce::Timer
{
public:
    explicit BoundSlider (SliderStyle style) : juce::Slider (style, juce::Slider::NoTextBox) {}
    void bind (Session&, const juce::String& editName, std::function<double()> read, std::function<void (Project&, double)> write);
    void setTarget (Session&, AutomationTarget);
    void refresh();
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent& e) override { if (! menuClick) juce::Slider::mouseDrag (e); }
    void mouseUp (const juce::MouseEvent& e) override { if (! std::exchange (menuClick, false)) juce::Slider::mouseUp (e); }
    void focusGained (FocusChangeType) override { repaint(); }
    void focusLost (FocusChangeType) override { repaint(); }

protected:
    /** More for the menu of a right-click. */
    virtual void fillMenu (juce::PopupMenu&) {}

private:
    void timerCallback() override { show(); }
    void show();
    std::function<double()> read;
    Session* session = nullptr;                      // set along with a target
    AutomationTarget target;
    bool menuClick = false;
};

/** A rotary knob. Drag up or down; shift is fine, double-click resets. The label goes below if there is room. */
class Knob : public BoundSlider
{
public:
    Knob (const juce::String& name, double low, double high, double reset, std::function<juce::String (double)> format, const juce::String& shortLabel = {});
    void paint (juce::Graphics&) override;
    std::function<juce::Colour()> colour;                     // of what is lit: pink, or cyan when it starts from the centre
    void setLabel (const juce::String& l) { if (l != label) { label = l; repaint(); } }
    [[nodiscard]] juce::Rectangle<float> cap() const;         // the round part
    juce::String getTooltip() override { return getTitle() + ": " + getTextFromValue (getValue()); }

private:
    juce::String label;
};

/** One line of the form: Label ----#------ value. Double-click resets, shift-drag is fine. */
class LineSlider final : public BoundSlider
{
public:
    LineSlider (const juce::String& label, double low, double high, double reset, std::function<juce::String (double)> format, bool compact = false);
    void paint (juce::Graphics&) override;

private:
    juce::String label;
    bool compact;
};

juce::String formatDb (double gain);
juce::String formatPan (double pan);
juce::String formatPercent (double v);
juce::String formatSeconds (double v);
juce::String formatValue (const ParamInfo&, double v);

/** Asks for a line of text; `done` runs only if the user confirms. */
void askForText (const juce::String& title, const juce::String& initial, std::function<void (juce::String)> done);
/** The same for saving a preset. Asks once more if there is one of that name already. */
void askForPresetName (const juce::String& initial, std::function<bool (const juce::String&)> exists, std::function<void (const juce::String&)> save);
juce::PopupMenu colourMenu (int current, std::function<void (int)> choose);

/** Draggable gap between two panels. */
class Divider final : public juce::Component
{
public:
    explicit Divider (bool verticalLine) : vertical (verticalLine)
    {
        setMouseCursor (vertical ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::UpDownResizeCursor);
        setTitle ("Resize panels");
    }
    std::function<void (juce::Point<int>)> onDrag;  // position in the parent
    void mouseDrag (const juce::MouseEvent& e) override { if (onDrag) onDrag (e.getEventRelativeTo (getParentComponent()).getPosition()); }
    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }
    void paint (juce::Graphics& g) override
    {
        if (! isMouseOverOrDragging()) return;
        g.setColour (Theme::get().accent);
        g.fillRect (vertical ? getLocalBounds().withSizeKeepingCentre (2, 40) : getLocalBounds().withSizeKeepingCentre (40, 2));
    }

private:
    bool vertical;
};
} // namespace son
