#include "Theme.h"
#include "Light.h"
#include <SonAssets.h>

namespace son
{
namespace
{
int currentTheme = 0;
juce::Colour c (juce::uint32 rgb) { return juce::Colour (0xff000000u | rgb); }

juce::Typeface::Ptr typeface()
{
    static const auto face = juce::Typeface::createSystemTypefaceFor (SonAssets::JetBrainsMonoRegular_ttf, SonAssets::JetBrainsMonoRegular_ttfSize);
    return face;
}
}

const std::vector<Theme>& Theme::all()
{
    // The place in this list is saved: new themes go to the end. Koi took the place of Neon as the first.
    static const std::vector<Theme> themes {
        { "Koi", c (0x030306), c (0x08080d), c (0x111119), c (0x25232f), c (0x8d6480), c (0xf2effa), c (0xa39db3), c (0xeca6ce), c (0x5cc8d6), c (0xff6b81),
          { c (0xeca6ce), c (0xb9a5f2), c (0x8fb8f5), c (0x5cc8d6), c (0xe58fd8), c (0xa8d5e8) } },
        { "Phosphor", c (0x050a06), c (0x08110a), c (0x0f2013), c (0x1f5a2c), c (0x46d16a), c (0xb6f5c3), c (0x58a069), c (0x4dff7c), c (0xb8f04a), c (0xffb347),
          { c (0x4dff7c), c (0xb8f04a), c (0x38d9a0), c (0x8ce07a), c (0x5fd0c5), c (0xd8e868) } },
        { "Amber", c (0x0c0803), c (0x130d05), c (0x25190a), c (0x6b4614), c (0xe09a35), c (0xffdfa8), c (0xb08548), c (0xffb000), c (0xff7a3d), c (0xff5030),
          { c (0xffb000), c (0xff8a3d), c (0xe8c55a), c (0xd99058), c (0xf5d98a), c (0xe87a55) } },
        { "Paper", c (0xe9e4d8), c (0xf5f1e8), c (0xddd6c6), c (0x9d9483), c (0x5a5044), c (0x241f1a), c (0x6b6255), c (0xb3245e), c (0x1f6a94), c (0xc02a1a),
          { c (0xb3245e), c (0x6d4ab0), c (0x1f6a94), c (0x8a5a1c), c (0x2f7a4d), c (0xa84a35) } },
        { "Neon", c (0x0a0d1a), c (0x161b2e), c (0x262e4c), c (0x3b4672), c (0x5b74ff), c (0xe9edff), c (0x939dcb), c (0xff3fb4), c (0x25d4ff), c (0xff5068),
          { c (0xff3fb4), c (0x9d5cff), c (0x3f8bff), c (0x25d4ff), c (0xd94dff), c (0x7c86ff) } },
    };
    return themes;
}
const Theme& Theme::get() noexcept { return all()[static_cast<std::size_t> (currentTheme)]; }
void Theme::select (int i) noexcept { currentTheme = juce::jlimit (0, static_cast<int> (all().size()) - 1, i); }
int Theme::index() noexcept { return currentTheme; }

juce::Font monoFont (float width)
{
    return juce::Font (juce::FontOptions (typeface()).withPointHeight (width / 0.6f));   // JetBrains Mono advances 0.6 em
}

void drawText (juce::Graphics& g, const juce::String& text, juce::Rectangle<int> area, juce::Colour colour, juce::Justification j)
{
    g.setColour (colour);
    g.setFont (monoFont());
    g.drawText (text, area, j, true);
}

void drawBold (juce::Graphics& g, const juce::String& text, juce::Rectangle<int> area, juce::Colour colour, juce::Justification j, float width)
{
    g.setColour (colour);
    g.setFont (monoFont (width));
    const auto r = area.toFloat();
    for (float x : { 0.0f, width * 0.06f }) g.drawText (text, r.translated (x, 0), j, true);
}

bool isDanger (const juce::String& words) { return words.startsWithIgnoreCase ("delete") || words.startsWithIgnoreCase ("discard"); }

// ---- LookAndFeel ----------------------------------------------------------

void Look::refresh()
{
    const auto& t = Theme::get();
    setColourScheme ({ t.panel, t.raised, t.panel, t.line, t.text, t.accent, t.panel, t.accent, t.text });
    setColour (juce::PopupMenu::highlightedBackgroundColourId, t.accent);
    setColour (juce::PopupMenu::highlightedTextColourId, t.background);
    setColour (juce::PopupMenu::textColourId, t.text);
    setColour (juce::PopupMenu::backgroundColourId, t.panel);
    setColour (juce::TextEditor::backgroundColourId, t.background);
    setColour (juce::TextEditor::outlineColourId, t.line);
    setColour (juce::TextEditor::focusedOutlineColourId, t.accent);
    setColour (juce::TextEditor::highlightColourId, t.accent.withAlpha (0.4f));
    setColour (juce::TextEditor::textColourId, t.text);
    setColour (juce::CaretComponent::caretColourId, t.accent);
    setColour (juce::TextButton::textColourOffId, t.text);
    setColour (juce::ToggleButton::textColourId, t.text);
    setColour (juce::ListBox::backgroundColourId, t.background);
    setColour (juce::ListBox::textColourId, t.text);
    setColour (juce::DialogWindow::backgroundColourId, t.panel);
    setColour (juce::TooltipWindow::backgroundColourId, t.raised);
    setColour (juce::TooltipWindow::textColourId, t.text);
    setColour (juce::TooltipWindow::outlineColourId, t.line);
}

juce::Typeface::Ptr Look::getTypefaceForFont (const juce::Font&) { return typeface(); }

void Look::drawPopupMenuBackground (juce::Graphics& g, int w, int h)
{
    const auto& t = Theme::get();
    g.fillAll (t.panel);
    g.setColour (t.bright);
    g.drawRect (0, 0, w, h);
}

void Look::drawPopupMenuItem (juce::Graphics& g, const juce::Rectangle<int>& area, bool separator, bool active, bool highlighted, bool ticked, bool hasSubMenu,
                              const juce::String& text, const juce::String& shortcut, const juce::Drawable*, const juce::Colour* colour)
{
    const auto& t = Theme::get();
    if (separator) { g.setColour (t.line); g.fillRect (area.reduced (8, 0).withSizeKeepingCentre (area.getWidth() - 16, 1)); return; }
    const bool chosen = highlighted && active;
    auto r = area.reduced (4, 0);
    if (chosen) { g.setColour (t.accent); g.fillRect (r); }
    const auto ink = chosen ? t.background : ! active ? t.dim.withAlpha (0.45f) : colour != nullptr ? *colour : isDanger (text) ? t.warn : t.text;
    if (ticked) drawBold (g, "*", r.withTrimmedLeft (5).withTrimmedTop (3), chosen ? t.background : t.accent);
    r = r.withTrimmedLeft (18).withTrimmedRight (6);
    if (hasSubMenu) drawText (g, ">", r.removeFromRight (12), chosen ? t.background : t.dim, juce::Justification::centredRight);
    chosen ? drawBold (g, text, r, ink) : drawText (g, text, r, ink);
    if (shortcut.isEmpty()) return;
    g.setFont (monoFont (7.0f));
    g.setColour (chosen ? t.background : t.dim);
    g.drawText (shortcut, r, juce::Justification::centredRight, false);
}

void Look::drawPopupMenuSectionHeader (juce::Graphics& g, const juce::Rectangle<int>& area, const juce::String& text)
{
    drawText (g, text, area.reduced (10, 0), Theme::get().dim);
}

namespace
{
/** What Return does. */
bool isMain (juce::Button& b) { return b.isRegisteredForShortcut (juce::KeyPress (juce::KeyPress::returnKey)); }
}

void Look::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&, bool over, bool down)
{
    const auto& t = Theme::get();
    const auto r = b.getLocalBounds().reduced (2);
    const bool danger = isDanger (b.getButtonText()), main = isMain (b) && ! danger;
    if (main) drawGlow (g, r, t.accent, 0.4f, 2);
    g.setColour (main ? t.accent.withMultipliedBrightness (down ? 0.85f : 1.0f) : down ? t.line : t.raised.withAlpha (over ? 1.0f : 0.0f));
    g.fillRect (r);
    g.setColour (b.hasKeyboardFocus (false) || over ? t.text : main ? t.accent : danger ? t.warn.withAlpha (0.4f) : t.line);
    g.drawRect (r);
}

void Look::drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool)
{
    const auto& t = Theme::get();
    const auto r = b.getLocalBounds();
    if (isDanger (b.getButtonText())) drawText (g, b.getButtonText(), r, t.warn, juce::Justification::centred);
    else if (isMain (b)) drawBold (g, b.getButtonText(), r, t.background, juce::Justification::centred);
    else drawText (g, b.getButtonText(), r, b.isEnabled() ? t.text : t.dim, juce::Justification::centred);
}

void Look::drawComboBox (juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox& box)
{
    const auto& t = Theme::get();
    g.fillAll (t.background);
    g.setColour (box.hasKeyboardFocus (true) ? t.accent : t.line);
    g.drawRect (0, 0, w, h);
    drawText (g, juce::String::charToString (0x25bc), { w - 22, 0, 16, h }, t.accent, juce::Justification::centred);
}

void Look::drawTickBox (juce::Graphics& g, juce::Component&, float x, float y, float w, float h, bool ticked, bool, bool, bool)
{
    const auto& t = Theme::get();
    const auto box = juce::Rectangle<float> (x, y, w, h).toNearestInt().reduced (1);
    g.setColour (t.line);
    g.drawRect (box);
    if (ticked) { g.setColour (t.accent); g.fillRect (box.reduced (3)); }
}

void Look::drawScrollbar (juce::Graphics& g, juce::ScrollBar&, int x, int y, int w, int h, bool vertical, int start, int size, bool over, bool down)
{
    const auto& t = Theme::get();
    const juce::Rectangle<int> area (x, y, w, h);
    g.setColour (t.background.withAlpha (0.5f));
    g.fillRect (area);
    g.setColour (over || down ? t.bright : t.line.interpolatedWith (t.dim, 0.2f));
    g.fillRect (vertical ? juce::Rectangle<int> (x + 3, start, w - 5, size) : juce::Rectangle<int> (start, y + 3, size, h - 5));
}

void Look::drawAlertBox (juce::Graphics& g, juce::AlertWindow& w, const juce::Rectangle<int>& textArea, juce::TextLayout& layout)
{
    const auto& t = Theme::get();
    g.fillAll (t.panel);
    g.setColour (t.bright);
    g.drawRect (w.getLocalBounds().reduced (1), 1);
    layout.draw (g, textArea.toFloat());
}

void Look::drawDocumentWindowTitleBar (juce::DocumentWindow& window, juce::Graphics& g, int w, int h, int, int, const juce::Image*, bool)
{
    const auto& t = Theme::get();
    g.fillAll (t.background);
    g.setColour (t.line);
    g.fillRect (0, h - 1, w, 1);
    drawText (g, window.getName(), { 14, 0, w - 160, h }, window.isActiveWindow() ? t.text : t.dim);
}

juce::Button* Look::createDocumentWindowButton (int type)
{
    struct WindowButton final : juce::Button
    {
        WindowButton (const juce::String& n, int k) : juce::Button (n), kind (k) { setWantsKeyboardFocus (false); }
        void paintButton (juce::Graphics& g, bool over, bool) override
        {
            const auto& t = Theme::get();
            if (over) g.fillAll (kind == juce::DocumentWindow::closeButton ? t.warn : t.raised);
            g.setColour (over && kind == juce::DocumentWindow::closeButton ? t.background : t.text);
            const auto r = getLocalBounds().withSizeKeepingCentre (10, 10);
            if (kind == juce::DocumentWindow::minimiseButton) g.fillRect (r.getX(), r.getCentreY(), 10, 1);
            else if (kind == juce::DocumentWindow::maximiseButton) g.drawRect (r);
            else
            {
                const auto f = r.toFloat();
                g.drawLine ({ f.getTopLeft(), f.getBottomRight() }, 1.2f);
                g.drawLine ({ f.getTopRight(), f.getBottomLeft() }, 1.2f);
            }
        }
        int kind;
    };
    return new WindowButton (type == juce::DocumentWindow::closeButton ? "Close" : type == juce::DocumentWindow::minimiseButton ? "Minimise" : "Maximise", type);
}
} // namespace son
