#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

namespace son
{
/** The character cell every layout is built from. */
inline constexpr int kCellW = 8, kCellH = 18;

struct Theme
{
    const char* name;
    juce::Colour background, panel, raised, line, bright, text, dim, accent, second, warn;
    std::array<juce::Colour, 6> clips;

    static const Theme& get() noexcept;
    static void select (int index) noexcept;
    static int index() noexcept;
    static const std::vector<Theme>& all();
    [[nodiscard]] bool isPaper() const noexcept { return background.getPerceivedBrightness() > 0.5f; }   // dark on light: there is nothing to glow in
    [[nodiscard]] juce::Colour clip (int i) const noexcept { return clips[static_cast<std::size_t> (i) % clips.size()]; }
};

/** Bundled monospace font sized so one character is `width` pixels wide. */
juce::Font monoFont (float width = static_cast<float> (kCellW));

void drawText (juce::Graphics&, const juce::String&, juce::Rectangle<int>, juce::Colour, juce::Justification = juce::Justification::centredLeft);

/** The same in a heavier hand, `width` pixels to a character. */
void drawBold (juce::Graphics&, const juce::String&, juce::Rectangle<int>, juce::Colour, juce::Justification = juce::Justification::centredLeft, float width = static_cast<float> (kCellW));
/** True for buttons and menu items that take something away for good. */
[[nodiscard]] bool isDanger (const juce::String& words);

class Look final : public juce::LookAndFeel_V4
{
public:
    Look() { refresh(); }
    void refresh();

    juce::Typeface::Ptr getTypefaceForFont (const juce::Font&) override;
    juce::Font getPopupMenuFont() override { return monoFont(); }
    juce::Font getTextButtonFont (juce::TextButton&, int) override { return monoFont(); }
    juce::Font getComboBoxFont (juce::ComboBox&) override { return monoFont(); }
    juce::Font getLabelFont (juce::Label&) override { return monoFont(); }
    juce::Font getAlertWindowTitleFont() override { return monoFont (9.0f); }
    juce::Font getAlertWindowMessageFont() override { return monoFont(); }
    juce::Font getAlertWindowFont() override { return monoFont(); }
    void drawPopupMenuBackground (juce::Graphics&, int, int) override;
    void drawPopupMenuItem (juce::Graphics&, const juce::Rectangle<int>&, bool isSeparator, bool isActive, bool isHighlighted, bool isTicked, bool hasSubMenu,
                            const juce::String& text, const juce::String& shortcut, const juce::Drawable*, const juce::Colour*) override;
    void drawPopupMenuSectionHeader (juce::Graphics&, const juce::Rectangle<int>&, const juce::String&) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool, bool) override;
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool, bool) override;
    void drawComboBox (juce::Graphics&, int, int, bool, int, int, int, int, juce::ComboBox&) override;
    void drawTickBox (juce::Graphics&, juce::Component&, float, float, float, float, bool, bool, bool, bool) override;
    void drawScrollbar (juce::Graphics&, juce::ScrollBar&, int, int, int, int, bool, int, int, bool, bool) override;
    void drawAlertBox (juce::Graphics&, juce::AlertWindow&, const juce::Rectangle<int>&, juce::TextLayout&) override;
    void drawDocumentWindowTitleBar (juce::DocumentWindow&, juce::Graphics&, int, int, int, int, const juce::Image*, bool) override;
    juce::Button* createDocumentWindowButton (int) override;
};
} // namespace son
