#include "Controls.h"

namespace son
{
CharButton::CharButton (const juce::String& text, const juce::String& accessibleName, std::function<void()> action)
    : juce::Button (accessibleName), label (text)
{
    setTitle (accessibleName);
    setTooltip (accessibleName);
    onClick = std::move (action);
    onColour = [] { return Theme::get().accent; };
}

void CharButton::paintButton (juce::Graphics& g, bool over, bool down)
{
    const auto& t = Theme::get();
    const bool on = getToggleState();
    auto r = getLocalBounds();
    if (caption.isNotEmpty())
    {
        drawText (g, caption, r, over ? t.text : t.dim);
        r = r.removeFromRight (idealWidth());
    }
    if (r.getHeight() > 34) r = r.withSizeKeepingCentre (r.getWidth(), 26);
    const auto box = r.reduced (1, 2);
    if (on)
    {
        drawGlow (g, box, onColour(), 0.35f, 2);
        g.setColour (onColour().withMultipliedBrightness (down ? 0.85f : 1.0f));
        g.fillRect (box);
    }
    else if (down || over) { g.setColour (down ? t.line : t.raised); g.fillRect (box); }
    const bool frame = edged || caption.isNotEmpty();
    if (hasKeyboardFocus (false) || (over && isEnabled())) { g.setColour (hasKeyboardFocus (false) ? t.accent : frame ? t.text : t.line); g.drawRect (box); }
    else if (frame && ! on) { g.setColour (t.line); g.drawRect (box); }
    if (on) drawBold (g, label, r, t.background, juce::Justification::centred);
    else drawText (g, label, r, isEnabled() ? t.text : t.dim.withAlpha (0.5f), juce::Justification::centred);
}

IconButton::IconButton (Icon i, const juce::String& accessibleName, std::function<void()> action) : juce::Button (accessibleName), icon (i)
{
    setTitle (accessibleName);
    setTooltip (accessibleName);
    onClick = std::move (action);
    onColour = [] { return Theme::get().accent; };
}

void IconButton::paintButton (juce::Graphics& g, bool over, bool down)
{
    const auto& t = Theme::get();
    const auto r = getLocalBounds().reduced (2);
    const bool on = getToggleState(), filled = on && solid;
    if (filled || prominent) drawGlow (g, r, filled ? onColour() : t.accent, 0.35f, 2);
    if (filled) { g.setColour (onColour()); g.fillRect (r); }
    else if (over || down) { g.setColour (down ? t.line : t.raised); g.fillRect (r); }
    if (hasKeyboardFocus (false) || prominent) { g.setColour (t.accent); g.drawRect (r); }
    else if (framed && ! filled) { g.setColour (over ? t.dim : on ? onColour().withMultipliedAlpha (0.6f) : t.line); g.drawRect (r); }
    const auto rest = restColour ? restColour() : t.text;
    drawIcon (g, icon, r.withSizeKeepingCentre (std::min (18, r.getWidth() - 2), std::min (18, r.getHeight() - 2)),
              filled ? t.background : on ? onColour() : isEnabled() ? rest : t.dim.withAlpha (0.4f));
}

Led::Led (const juce::String& accessibleName, std::function<void()> action) : juce::Button (accessibleName)
{
    setTitle (accessibleName);
    setTooltip (accessibleName);
    onClick = std::move (action);
    onColour = [] { return Theme::get().second; };
}

void Led::paintButton (juce::Graphics& g, bool over, bool)
{
    const auto r = getLocalBounds().withSizeKeepingCentre (8, 8).toFloat();
    drawLamp (g, r, getToggleState(), onColour());
    if (over || hasKeyboardFocus (false)) { g.setColour (Theme::get().text); g.drawEllipse (r.expanded (1.5f), 1.0f); }
}

Knob::Knob (const juce::String& name, double low, double high, double reset, std::function<juce::String (double)> format, const juce::String& shortLabel)
    : BoundSlider (juce::Slider::RotaryVerticalDrag), label (shortLabel)
{
    setTitle (name);
    setRange (low, high);
    setDoubleClickReturnValue (true, reset);
    textFromValueFunction = std::move (format);
    setMouseDragSensitivity (160);
    setVelocityModeParameters (0.4, 1, 0.0, true, juce::ModifierKeys::shiftModifier);
    setScrollWheelEnabled (false);
    setWantsKeyboardFocus (true);
    colour = [centred = low < 0 && high > 0] { return centred ? Theme::get().second : Theme::get().accent; };
}

juce::Rectangle<float> Knob::cap() const
{
    const auto area = getLocalBounds().withTrimmedBottom (label.isNotEmpty() ? 13 : 0);
    const float size = static_cast<float> (std::min (area.getWidth(), area.getHeight())) - 1.0f;
    return area.toFloat().withSizeKeepingCentre (size, size);
}

void Knob::paint (juce::Graphics& g)
{
    const auto& t = Theme::get();
    auto area = getLocalBounds();
    const bool active = isMouseOverOrDragging() || hasKeyboardFocus (false);
    const auto round = cap();
    if (label.isNotEmpty())
    {
        g.setFont (monoFont (6.4f));
        g.setColour (active ? t.text : t.dim);
        g.drawText (isMouseButtonDown() ? getTextFromValue (getValue()) : label, area.removeFromBottom (13).expanded (4, 0), juce::Justification::centred, false);
    }
    const auto share = [&] (double v) { return static_cast<float> (valueToProportionOfLength (v)); };
    drawKnob (g, round, share (getValue()), getMinimum() < 0 && getMaximum() > 0 ? share (0.0) : 0.0f, colour(), isEnabled(), active);
}

LineSlider::LineSlider (const juce::String& name, double low, double high, double reset, std::function<juce::String (double)> format, bool small)
    : BoundSlider (juce::Slider::LinearHorizontal), label (name), compact (small)
{
    setTitle (name);
    setTooltip (name);
    setRange (low, high);
    setDoubleClickReturnValue (true, reset);
    textFromValueFunction = std::move (format);
    setVelocityModeParameters (0.4, 1, 0.0, true, juce::ModifierKeys::shiftModifier);
    setSliderSnapsToMousePosition (false);
    setScrollWheelEnabled (false);                  // panels scroll; values change only on purpose
    setWantsKeyboardFocus (true);
}

void BoundSlider::bind (Session& s, const juce::String& editName, std::function<double()> reader, std::function<void (Project&, double)> write)
{
    read = std::move (reader);
    const auto name = editName.toStdString();
    onDragStart = [&s, name] { s.store.beginGesture (name); };
    onDragEnd = [&s] { s.store.endGesture(); };
    onValueChange = [this, &s, name, write = std::move (write)]
    {
        s.store.edit (name, [&] (Project& p) { write (p, getValue()); });
        s.setStatus (getTitle() + "  " + getTextFromValue (getValue()));
    };
    refresh();
}

void BoundSlider::setTarget (Session& s, AutomationTarget t)
{
    session = &s;
    target = std::move (t);
    refresh();
}

void BoundSlider::refresh()
{
    if (session != nullptr && session->automationClip (target) != 0) startTimerHz (25);
    else stopTimer();
    show();
}

void BoundSlider::show()
{
    if (! read || isMouseButtonDown()) return;
    if (session != nullptr && isTimerRunning())
        if (const auto position = session->automatedPosition (target))
            if (const auto info = session->findTarget (target)) { setValue (ParamScale (info->range).value (*position), juce::dontSendNotification); return; }
    setValue (read(), juce::dontSendNotification);
}

void BoundSlider::mouseDown (const juce::MouseEvent& e)
{
    menuClick = e.mods.isPopupMenu();
    if (! menuClick)
    {
        if (session != nullptr && session->automatedPosition (target)) session->setStatus ("automation is moving this control; change its curve in the playlist");
        juce::Slider::mouseDown (e);
        return;
    }
    if (session == nullptr) return;
    juce::PopupMenu m;
    m.addItem (session->automationClip (target) != 0 ? "Show its automation" : "Automate in the playlist", [&s = *session, t = target] { s.automate (t); });
    fillMenu (m);
    m.showMenuAsync (juce::PopupMenu::Options().withMousePosition());
}

void LineSlider::paint (juce::Graphics& g)
{
    const auto& t = Theme::get();
    auto r = getLocalBounds();
    const bool active = isMouseOverOrDragging() || hasKeyboardFocus (false);
    const bool narrow = ! compact && getWidth() < 260;          // then the line runs underneath, all the way across
    if (narrow)
    {
        drawText (g, label, r.withTrimmedBottom (5), active ? t.text : t.dim);
        drawText (g, getTextFromValue (getValue()), r.withTrimmedBottom (5), t.text, juce::Justification::centredRight);
        r = r.removeFromBottom (8);
    }
    else if (! compact)
    {
        drawText (g, label, r.removeFromLeft (13 * kCellW), active ? t.text : t.dim);
        drawText (g, getTextFromValue (getValue()), r.removeFromRight (8 * kCellW), t.text, juce::Justification::centredRight);
        r.removeFromRight (kCellW);
    }
    const auto track = r.withSizeKeepingCentre (r.getWidth() - 4, narrow ? 2 : kCharH);
    const auto x = [&] (double v) { return track.getX() + juce::roundToInt (valueToProportionOfLength (v) * track.getWidth()); };
    const bool centred = getMinimum() < 0 && getMaximum() > 0;
    const int origin = centred ? x (0.0) : track.getX(), here = x (getValue()), from = std::min (origin, here), to = std::max (origin, here);
    const auto lit = centred ? t.second : t.accent;
    if (narrow)
    {
        g.setColour (t.line);
        g.fillRect (track);
        g.setColour (lit);
        g.fillRect (from, track.getY(), to - from, 2);
    }
    else drawLight (g, track.getPosition(), track.getWidth() / kCharW, 1, [&] (int column, int)
    {
        const int middle = track.getX() + column * kCharW + 3;
        return middle >= from && middle < to ? 0.5f : 0.06f;
    }, lit);
    const auto thumb = juce::Rectangle<int> (narrow ? 5 : 3, narrow ? 7 : 13).withCentre ({ here, r.getCentreY() });
    if (active) drawGlow (g, thumb, t.text, 0.3f, 3);
    g.setColour (t.text);
    g.fillRect (thumb);
}

juce::String formatDb (double gain) { return gain < 0.0011 ? juce::String ("-inf dB") : juce::String (juce::Decibels::gainToDecibels (gain), 1) + " dB"; }
juce::String formatPan (double p) { const int v = juce::roundToInt (p * 100); return v == 0 ? juce::String ("C") : juce::String (std::abs (v)) + (v < 0 ? "L" : "R"); }
juce::String formatPercent (double v) { return juce::String (juce::roundToInt (v * 100)) + "%"; }
juce::String formatSeconds (double v) { return v < 1.0 ? juce::String (v * 1000.0, v < 0.01 ? 1 : 0) + "ms" : juce::String (v, 2) + "s"; }

juce::String formatValue (const ParamInfo& p, double v)
{
    switch (p.unit)
    {
        case Unit::hertz:        return v >= 1000 ? juce::String (v / 1000, 2) + "kHz" : juce::String (v, v < 20 ? 2 : 0) + "Hz";
        case Unit::decibels:     return (v > 0.05 ? "+" : "") + juce::String (v, 1) + "dB";
        case Unit::milliseconds: return juce::String (v, v < 100 ? 1 : 0) + "ms";
        case Unit::seconds:      return juce::String (v, 2) + "s";
        case Unit::percent:      return formatPercent (v);
        case Unit::ratio:        return juce::String (v, 1) + ":1";
        case Unit::number:       return juce::String (v, 1);
        case Unit::gain:         return formatDb (v);
        case Unit::pan:          return formatPan (v);
        case Unit::semitones:    return (v > 0 ? "+" : "") + juce::String (v, 1) + "st";
        case Unit::cents:        return juce::String (v, 0) + "ct";
        case Unit::octaves:      return juce::String (v, 1) + "oct";
        case Unit::choice:       break;
    }
    return p.choices[static_cast<std::size_t> (juce::jlimit (0, static_cast<int> (p.choices.size()) - 1, juce::roundToInt (v)))];
}

void askForText (const juce::String& title, const juce::String& initial, std::function<void (juce::String)> done)
{
    auto* window = new juce::AlertWindow (title, {}, juce::MessageBoxIconType::NoIcon);
    window->addTextEditor ("text", initial);
    window->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
    window->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    window->enterModalState (true, juce::ModalCallbackFunction::create ([window, done = std::move (done)] (int result)
    {
        const auto text = window->getTextEditorContents ("text").trim();
        if (result == 1 && text.isNotEmpty()) done (text);
    }), true);
}

void askForPresetName (const juce::String& initial, std::function<bool (const juce::String&)> exists, std::function<void (const juce::String&)> save)
{
    askForText ("Save the preset as", initial, [exists = std::move (exists), save = std::move (save)] (const juce::String& name)
    {
        if (! exists (name)) { save (name); return; }
        juce::AlertWindow::showAsync (juce::MessageBoxOptions().withTitle ("Replace the preset \"" + name + "\"?").withMessage ("It has been saved before.").withButton ("Replace").withButton ("Cancel"), [save, name] (int button) { if (button == 1) save (name); });
    });
}

juce::PopupMenu colourMenu (int current, std::function<void (int)> choose)
{
    juce::PopupMenu m;
    for (int i = 0; i < 6; ++i)
    {
        juce::PopupMenu::Item item (juce::String::repeatedString (juce::String::charToString (0x2588), 5));
        item.itemID = i + 1;
        item.colour = Theme::get().clip (i);
        item.isTicked = i == current;
        item.action = [choose, i] { choose (i); };
        m.addItem (std::move (item));
    }
    return m;
}
} // namespace son
