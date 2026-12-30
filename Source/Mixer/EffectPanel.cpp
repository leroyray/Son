#include "EffectPanel.h"
#include "Effects.h"
#include "EqualizerPanel.h"
#include "MixerOps.h"
#include <numbers>

namespace son
{
namespace
{
constexpr float kPi = std::numbers::pi_v<float>;
float valueOf (const EffectSlot& s, int i) { return s.values[static_cast<std::size_t> (i)]; }
int choiceOf (const EffectSlot& s, int i) { return juce::roundToInt (valueOf (s, i)); }
const ParamInfo& infoOf (EffectType type, int i)
{
    static const ParamInfo mix { "mix", "Mix", Unit::percent, 0, 1, 1 };
    return i < 0 ? mix : effectInfo (type).params[static_cast<std::size_t> (i)];
}
bool isSwitch (const ParamInfo& p) { return p.choices.size() == 2 && juce::String (p.choices[0]) == "off"; }
bool hasWindow (const EffectSlot& s) { return s.type != EffectType::none && s.type != EffectType::plugin && s.type != EffectType::equalizer; }
const char* moduleName (RackModule m)
{
    constexpr std::array names { "EMPTY", "DISTORTION", "FILTER", "CHORUS", "SPEAKER" };
    return names[static_cast<std::size_t> (m)];
}
juce::Colour moduleColour (RackModule m)
{
    const auto& t = Theme::get();
    return m == RackModule::distortion ? t.warn.interpolatedWith (t.clip (0), 0.35f) : m == RackModule::filter ? t.clip (3) : m == RackModule::chorus ? t.clip (2) : t.clip (1);
}
RackModule moduleAt (const EffectSlot& s, int place) { return static_cast<RackModule> (juce::jlimit (0, 4, choiceOf (s, rack::place1 + place))); }

/** A round cap in a ring that fills up from where the setting rests. */
void drawDial (juce::Graphics& g, juce::Rectangle<float> r, float value, float from, juce::Colour lit, bool active)
{
    constexpr float sweep = 2.4f;
    const auto& t = Theme::get();
    const float size = std::min (r.getWidth(), r.getHeight()), ring = std::max (2.5f, size * 0.075f), radius = size / 2 - ring / 2 - 1;
    const auto centre = r.getCentre();
    const auto angle = [] (float share) { return (share * 2.0f - 1.0f) * sweep; };
    const auto arc = [&] (float a, float b, juce::Colour c)
    {
        juce::Path p;
        p.addCentredArc (centre.x, centre.y, radius, radius, 0, angle (a), angle (b), true);
        g.setColour (c);
        g.strokePath (p, juce::PathStrokeType (ring));
    };
    arc (0, 1, t.background.interpolatedWith (t.line, 0.75f));
    if (std::abs (value - from) > 0.002f) arc (std::min (value, from), std::max (value, from), lit);
    const float inner = radius - ring / 2 - 2;
    const auto cap = juce::Rectangle<float> (inner * 2, inner * 2).withCentre (centre);
    const auto body = t.raised.interpolatedWith (t.dim, 0.16f);
    g.setGradientFill (juce::ColourGradient (body.brighter (0.22f), centre.x, cap.getY(), body.darker (0.35f), centre.x, cap.getBottom(), false));
    g.fillEllipse (cap);
    g.setColour (active ? lit : t.line);
    g.drawEllipse (cap, 1.0f);
    g.setColour (lit);
    g.drawLine ({ centre.getPointOnCircumference (inner * 0.4f, angle (value)), centre.getPointOnCircumference (inner - 1, angle (value)) }, std::max (2.0f, size * 0.045f));
}

/** The plate behind a setting: its name on top, its value below, room for a dial on the left. */
void drawPlate (juce::Graphics& g, juce::Rectangle<int> r, int left, const juce::String& name, const juce::String& value, juce::Colour lit, bool active)
{
    const auto& t = Theme::get();
    g.setColour (t.raised.withMultipliedAlpha (0.75f));
    g.fillRect (r);
    auto text = r.withTrimmedLeft (left);
    const auto head = text.removeFromTop (18);
    g.setColour (t.line.withMultipliedAlpha (active ? 0.9f : 0.55f));
    g.fillRect (head);
    const auto fit = [] (const juce::String& s, int width, float most) { return std::min (most, static_cast<float> (width) / static_cast<float> (std::max (1, s.length()))); };
    g.setColour (active ? t.text : t.dim);
    g.setFont (monoFont (fit (name, head.getWidth() - 6, 6.8f)));
    g.drawText (name, head, juce::Justification::centred, false);
    g.setColour (lit);
    g.setFont (monoFont (fit (value, text.getWidth() - 8, 8.0f)));
    g.drawText (value, text.withTrimmedLeft (4), juce::Justification::centredLeft, false);
}
}

// ---- Controls ------------------------------------------------------------------------

/** A dial with its name and value beside it, or, upright, above and below it. */
class EffectPanel::Dial final : public BoundSlider
{
public:
    Dial (const ParamInfo& p, const juce::String& name, juce::String shortName, Tint c, bool stands)
        : BoundSlider (juce::Slider::RotaryVerticalDrag), caption (std::move (shortName)), tint (std::move (c)), upright (stands)
    {
        setTitle (name);
        setRange (p.low, p.high);
        if (! p.isLinear()) setSkewFactorFromMidPoint (p.middle);
        setDoubleClickReturnValue (true, p.initial);
        textFromValueFunction = [p] (double v) { return formatValue (p, v); };
        setMouseDragSensitivity (180);
        setVelocityModeParameters (0.4, 1, 0.0, true, juce::ModifierKeys::shiftModifier);
        setScrollWheelEnabled (false);
        setWantsKeyboardFocus (true);
        // Fills up from nothing, or from the middle where that means nothing.
        rest = p.low < 0 && p.high > 0 ? 0.0 : p.unit == Unit::percent && p.low >= 0 && p.high > 1.5f ? 1.0 : p.low;
    }
    juce::String getTooltip() override { return getTitle() + ": " + getTextFromValue (getValue()); }
    void paint (juce::Graphics& g) override
    {
        const auto colour = tint();
        const auto share = [this] (double v) { return static_cast<float> (valueToProportionOfLength (v)); };
        const bool lively = isMouseOverOrDragging() || hasKeyboardFocus (false);
        auto r = getLocalBounds();
        if (! upright)
        {
            r = r.reduced (2);
            const int size = std::min (r.getHeight() - 4, 50);
            drawPlate (g, r, size + 8, caption, getTextFromValue (getValue()), colour, lively);
            drawDial (g, juce::Rectangle<int> (r.getX() + 4, r.getCentreY() - size / 2, size, size).toFloat(), share (getValue()), share (rest), colour, lively);
            return;
        }
        const auto& t = Theme::get();
        const auto top = r.removeFromTop (14).expanded (8, 0), bottom = r.removeFromBottom (13).expanded (8, 0);
        g.setFont (monoFont (std::min (6.6f, static_cast<float> (getWidth()) / static_cast<float> (std::max (1, caption.length())))));
        g.setColour (lively ? t.text : t.dim);
        g.drawText (caption, top, juce::Justification::centred, false);
        const auto value = getTextFromValue (getValue());
        g.setFont (monoFont (std::min (6.4f, static_cast<float> (getWidth()) / static_cast<float> (std::max (1, value.length())))));
        g.setColour (colour);
        g.drawText (value, bottom, juce::Justification::centred, false);
        const int size = std::min (r.getWidth(), r.getHeight()) - 2;
        drawDial (g, r.withSizeKeepingCentre (size, size).toFloat(), share (getValue()), share (rest), colour, lively);
    }

private:
    juce::String caption;
    Tint tint;
    bool upright;
    double rest = 0;
};

/** A setting with a few choices: a click opens the list, or flips a switch. */
class EffectPanel::Selector final : public juce::Button
{
public:
    Selector (const ParamInfo& p, const juce::String& name, juce::String shortName, Tint c, bool stands)
        : juce::Button (name), info (p), caption (std::move (shortName)), tint (std::move (c)), upright (stands)
    {
        setTitle (name);
        setTooltip (name);
        onClick = [this] { open(); };
    }
    std::function<int()> read;
    std::function<void (int)> write;
    void refresh() { if (const int v = read(); v != value) { value = v; repaint(); } }
    void paintButton (juce::Graphics& g, bool over, bool) override
    {
        const auto colour = tint();
        const auto& t = Theme::get();
        const bool lively = over || hasKeyboardFocus (false), flips = isSwitch (info);
        const auto chosen = juce::String (info.choices[static_cast<std::size_t> (juce::jlimit (0, static_cast<int> (info.choices.size()) - 1, value))]);
        if (upright)
        {
            const auto r = getLocalBounds().reduced (1);
            g.setColour (t.background);
            g.fillRect (r);
            g.setColour (lively ? colour : t.line);
            g.drawRect (r);
            g.setFont (monoFont (7.0f));
            g.setColour (colour);
            g.drawText (chosen, r.withTrimmedRight (12), juce::Justification::centred, false);
            drawIcon (g, Icon::down, r.withTrimmedLeft (r.getWidth() - 16).withSizeKeepingCentre (8, 8), t.dim);
            return;
        }
        const auto r = getLocalBounds().reduced (2);
        const int size = std::min (r.getHeight() - 4, 50);
        drawPlate (g, r, size + 8, caption, chosen, flips && value == 0 ? t.dim : colour, lively);
        const juce::Rectangle<int> left (r.getX() + 4, r.getCentreY() - size / 2, size, size);
        if (flips) { drawLamp (g, left.withSizeKeepingCentre (12, 12).toFloat(), value != 0, colour); return; }
        // A lever: one notch for every choice.
        const int count = static_cast<int> (info.choices.size()), height = size - 10;
        for (int i = 0; i < count; ++i)
        {
            const auto notch = juce::Rectangle<int> (18, std::max (2, height / count - 2)).withCentre ({ left.getCentreX(), left.getY() + 5 + (2 * i + 1) * height / (2 * count) });
            g.setColour (i == value ? colour : t.background.interpolatedWith (t.line, 0.75f));
            g.fillRect (notch);
        }
    }

private:
    void open()
    {
        if (isSwitch (info)) { write (1 - value); return; }
        juce::PopupMenu m;
        for (int i = 0; i < static_cast<int> (info.choices.size()); ++i)
            m.addItem (info.choices[static_cast<std::size_t> (i)], true, i == value, [safe = juce::Component::SafePointer<Selector> (this), i] { if (safe != nullptr) safe->write (i); });
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (*this));
    }
    const ParamInfo info;
    juce::String caption;
    Tint tint;
    bool upright;
    int value = 0;
};

// ---- Pictures --------------------------------------------------------------------------

/** What an effect does, drawn from its settings. */
class EffectPanel::Picture final : public juce::Component, private juce::Timer
{
public:
    explicit Picture (EffectPanel& p) : panel (p)
    {
        setTitle ("Effect picture");
        setInterceptsMouseClicks (false, false);
        startTimerHz (25);
    }
    [[nodiscard]] static bool exists (EffectType t) { return t != EffectType::none && t != EffectType::plugin && t != EffectType::equalizer && t != EffectType::rack; }

    void paint (juce::Graphics& g) override
    {
        const auto& t = Theme::get();
        g.setColour (t.background);
        g.fillRect (getLocalBounds());
        g.setColour (t.line);
        g.drawRect (getLocalBounds());
        const auto* s = panel.effect();
        if (s == nullptr) return;
        const juce::Graphics::ScopedSaveState saved (g);
        g.reduceClipRegion (getLocalBounds().reduced (1));
        const auto r = getLocalBounds().reduced (10);
        const auto colour = s->bypass ? t.dim : colourOf (s->type);
        switch (s->type)
        {
            case EffectType::reverb:     drawRoom (g, r, *s, colour); break;
            case EffectType::delay:      drawEchoes (g, r, *s, colour); break;
            case EffectType::compressor:
            case EffectType::limiter:    drawDynamics (g, r, *s, colour); break;
            case EffectType::saturation:
            case EffectType::distortion:
            case EffectType::clipper:    drawShape (g, r, *s, colour); break;
            case EffectType::filter:     drawFilter (g, r, *s, colour); break;
            case EffectType::bitcrusher: drawSteps (g, r, *s, colour); break;
            case EffectType::chorus:
            case EffectType::flanger:
            case EffectType::phaser:     drawSweep (g, r, *s, colour); break;
            case EffectType::stereo:     drawWidth (g, r, *s, colour); break;
            case EffectType::none: case EffectType::equalizer: case EffectType::rack: case EffectType::plugin: break;
        }
    }

private:
    void timerCallback() override
    {
        const auto* s = panel.effect();
        if (s == nullptr || ! isShowing()) return;
        bool moved = false;
        if (s->type == EffectType::reverb)
        {
            const float target = valueOf (*s, verb::size);
            size = size < 0 || std::abs (target - size) < 0.002f ? target : size + (target - size) * 0.25f;
            turn += 0.006f + 0.03f * valueOf (*s, verb::modRate) * valueOf (*s, verb::modDepth);
            moved = true;
        }
        else if (s->type == EffectType::chorus || s->type == EffectType::flanger || s->type == EffectType::phaser)
        {
            turn += valueOf (*s, mod::rate) / 25.0f;                    // the rate comes first in all three
            moved = true;
        }
        else if (s->type == EffectType::compressor || s->type == EffectType::limiter)
        {
            const float now = panel.session.gainReduction (s->id), next = std::max (now, taken * 0.85f);
            if ((moved = std::abs (next - taken) > 0.04f)) taken = next;
        }
        if (moved && ! s->bypass) repaint();
    }

    /** A round room of staves, seen from above. It grows with the size; sharper staves are less diffuse,
        and how far they reach down to the floor's glow tells how long it rings. */
    void drawRoom (juce::Graphics& g, juce::Rectangle<int> area, const EffectSlot& s, juce::Colour colour) const
    {
        const auto& t = Theme::get();
        auto r = area.toFloat();
        const auto words = r.removeFromBottom (14);
        const float share = size < 0 ? valueOf (s, verb::size) : size, scale = 0.34f + 0.66f * share;
        const float rx = std::min (r.getWidth() * 0.48f, r.getHeight() * 0.62f) * scale, ry = rx * 0.3f, height = std::min (r.getHeight() * 0.6f, rx * 1.25f), narrow = 0.78f;
        const juce::Point<float> top (r.getCentreX(), r.getCentreY() - height * 0.5f), floor (r.getCentreX(), r.getCentreY() + height * 0.5f);
        const auto on = [&] (juce::Point<float> c, float k, float a) { return juce::Point<float> (c.x + rx * k * std::cos (a), c.y + ry * k * std::sin (a)); };
        const auto ring = [&] (juce::Point<float> c, float k, float alpha, float width)
        {
            const auto e = juce::Rectangle<float> (rx * k * 2, ry * k * 2).withCentre (c);
            for (auto [more, soft] : { std::pair { 5.0f, 0.10f }, { 2.5f, 0.20f }, { 0.0f, 1.0f } }) { g.setColour (colour.withAlpha (alpha * soft)); g.drawEllipse (e, width + more); }
        };
        const float ringing = juce::jlimit (0.0f, 1.0f, std::log2 (valueOf (s, verb::decay) / 0.2f) / 5.9f);
        g.setGradientFill (juce::ColourGradient (colour.withAlpha (0.12f + 0.4f * ringing), floor, colour.withAlpha (0.0f), floor.translated (rx * narrow, 0), true));
        g.fillEllipse (juce::Rectangle<float> (rx * narrow * 2, ry * narrow * 2).withCentre (floor));
        for (int i = 1; i <= 3; ++i)                        // sound spreading over the floor
        {
            const float out = std::fmod (turn * 1.3f + static_cast<float> (i) / 3.0f, 1.0f);
            ring (floor, narrow * out, (1 - out) * ringing * 0.7f, 1.0f);
        }
        constexpr int staves = 30;
        const float crisp = 1.0f - 0.55f * valueOf (s, verb::diffusion);
        for (int i = 0; i < staves; ++i)
        {
            const float a = turn + static_cast<float> (i) * 2.0f * kPi / staves, front = 0.5f + 0.5f * std::sin (a);
            const juce::Line<float> stave (on (top, 1.0f, a), on (floor, narrow, a));
            g.setColour (colour.withAlpha (0.10f + 0.10f * front));
            g.drawLine (stave, 4.0f);
            g.setColour (colour.interpolatedWith (t.text, 0.6f * front).withAlpha ((0.25f + 0.65f * front) * (0.45f + 0.55f * crisp)));
            g.drawLine (stave, 0.9f + 0.9f * front * crisp);
        }
        ring (floor, narrow, 0.7f, 1.2f);
        ring (top, 1.0f, 1.0f, 1.8f);
        label (g, words.toNearestInt(), "SIZE " + formatPercent (valueOf (s, verb::size)) + "  " + juce::String (valueOf (s, verb::decay), 1) + "s", t.dim);
    }

    /** One bar for every echo: left goes up from the middle, right goes down. */
    void drawEchoes (juce::Graphics& g, juce::Rectangle<int> r, const EffectSlot& s, juce::Colour colour) const
    {
        const auto& t = Theme::get();
        const auto words = r.removeFromBottom (14);
        const double time = delaySeconds (s.values, panel.session.project().bpm), span = std::max (time * 6.5, 0.05);
        const auto middle = r.getCentreY();
        drawGrid (g, r, 4, 4);
        const float offset = 1.0f + valueOf (s, echo::offset), feedback = valueOf (s, echo::feedback);
        const bool cross = choiceOf (s, echo::pingPong) == 1;
        const auto bar = [&] (double at, float level, bool up, juce::Colour c)
        {
            const int x = r.getX() + 6 + juce::roundToInt (at / span * (r.getWidth() - 12)), h = juce::roundToInt (level * static_cast<float> (r.getHeight() / 2 - 4));
            if (x > r.getRight() - 3 || h < 1) return;
            const int soft = juce::roundToInt (valueOf (s, echo::diffusion) * 5);
            const auto box = juce::Rectangle<int> (x - 1, up ? middle - h : middle + 1, 3, h);
            if (soft > 0) { g.setColour (c.withMultipliedAlpha (0.25f)); g.fillRect (box.expanded (soft, 0)); }
            g.setColour (c);
            g.fillRect (box);
        };
        bar (0, 1.0f, true, t.dim);
        bar (0, 1.0f, false, t.dim);
        double left = 0, right = 0;
        float level = 0.85f;
        for (int i = 0; i < 40 && level > 0.02f; ++i, level *= std::max (0.0f, feedback))
        {
            if (! cross) { left += time; right += time * offset; bar (left, level, true, colour); bar (right, level, false, colour); continue; }
            left += i % 2 == 0 ? time : time * offset;
            bar (left, level, i % 2 == 0, colour);
        }
        g.setColour (t.line);
        g.fillRect (r.getX(), middle, r.getWidth(), 1);
        label (g, words, juce::String (juce::roundToInt (time * 1000.0)) + "ms  L up, R down", t.dim);
    }

    void drawShape (juce::Graphics& g, juce::Rectangle<int> area, const EffectSlot& s, juce::Colour colour) const
    {
        const auto r = square (area);
        drawGrid (g, r, 4, 4);
        const auto f = r.toFloat();
        juce::Path line, fill;
        for (int i = 0; i <= r.getWidth(); ++i)
        {
            const float x = static_cast<float> (i) / f.getWidth() * 2 - 1, y = juce::jlimit (-1.0f, 1.0f, transferCurve (s.type, s.values, x));
            const juce::Point<float> at (f.getX() + static_cast<float> (i), f.getCentreY() - y * f.getHeight() / 2);
            i == 0 ? line.startNewSubPath (at) : line.lineTo (at);
        }
        fill = line;
        fill.lineTo (f.getRight(), f.getCentreY());
        fill.lineTo (f.getX(), f.getCentreY());
        fill.closeSubPath();
        drawTrace (g, line, fill, { colour, 2.0f, 0.14f, ! s.bypass });
    }

    void drawDynamics (juce::Graphics& g, juce::Rectangle<int> area, const EffectSlot& s, juce::Colour colour) const
    {
        const auto& t = Theme::get();
        const auto strip = area.removeFromRight (20);
        area.removeFromRight (8);
        const auto r = square (area);
        drawGrid (g, r, 5, 5);
        const auto f = r.toFloat();
        const auto y = [&] (float db) { return juce::jmap (juce::jlimit (-60.0f, 0.0f, db), -60.0f, 0.0f, f.getBottom(), f.getY()); };
        g.setColour (t.line);
        g.drawLine ({ f.getBottomLeft(), f.getTopRight() }, 1.0f);
        juce::Path line;
        for (int i = 0; i <= r.getWidth(); ++i)
        {
            const juce::Point<float> at (f.getX() + static_cast<float> (i), y (transferCurve (s.type, s.values, static_cast<float> (i) / f.getWidth() * 60 - 60)));
            i == 0 ? line.startNewSubPath (at) : line.lineTo (at);
        }
        auto fill = line;
        fill.lineTo (f.getBottomRight());
        fill.lineTo (f.getBottomLeft());
        fill.closeSubPath();
        drawTrace (g, line, fill, { colour, 2.0f, 0.12f, ! s.bypass });
        // How much is taken away right now, from the top down.
        const auto bar = strip.withY (r.getY()).withHeight (r.getHeight() - 16);
        g.setColour (t.raised);
        g.fillRect (bar.reduced (4, 0));
        g.setColour (t.warn);
        g.fillRect (bar.reduced (4, 0).withHeight (juce::roundToInt (juce::jlimit (0.0f, 1.0f, taken / 24.0f) * static_cast<float> (bar.getHeight()))));
        label (g, strip.withY (bar.getBottom() + 2).withHeight (14).expanded (6, 0), juce::String (taken, taken < 10 ? 1 : 0), t.text);
    }

    void drawFilter (juce::Graphics& g, juce::Rectangle<int> r, const EffectSlot& s, juce::Colour colour) const
    {
        drawGrid (g, r, 3, 4);
        const auto f = r.toFloat();
        const double q = 0.5 * std::pow (30.0, valueOf (s, filt::resonance));
        const auto curve = [&] (double cutoff)
        {
            juce::Path p;
            for (int i = 0; i <= r.getWidth(); ++i)
            {
                const double w = 20.0 * std::pow (1000.0, static_cast<double> (i) / r.getWidth()) / cutoff, below = std::hypot (1 - w * w, w / q);
                const int mode = choiceOf (s, filt::mode);
                const double db = 20.0 * std::log10 (std::max (1.0e-4, (mode == 0 ? 1.0 : mode == 1 ? w / q : w * w) / below));
                const juce::Point<float> at (f.getX() + static_cast<float> (i), juce::jmap (static_cast<float> (juce::jlimit (-36.0, 26.0, db)), -36.0f, 26.0f, f.getBottom(), f.getY()));
                i == 0 ? p.startNewSubPath (at) : p.lineTo (at);
            }
            return p;
        };
        const double cutoff = valueOf (s, filt::cutoff), reach = std::exp2 (valueOf (s, filt::lfoDepth) * 4.0);
        if (reach > 1.02) for (double x : { cutoff / reach, cutoff * reach }) { g.setColour (colour.withAlpha (0.35f)); g.strokePath (curve (juce::jlimit (20.0, 20000.0, x)), juce::PathStrokeType (1.0f)); }
        const auto line = curve (cutoff);
        auto fill = line;
        fill.lineTo (f.getBottomRight());
        fill.lineTo (f.getBottomLeft());
        fill.closeSubPath();
        drawTrace (g, line, fill, { colour, 2.0f, 0.14f, ! s.bypass });
    }

    void drawSteps (juce::Graphics& g, juce::Rectangle<int> r, const EffectSlot& s, juce::Colour colour) const
    {
        drawGrid (g, r, 4, 4);
        const auto f = r.toFloat();
        const float levels = std::exp2 (std::min (12.0f, valueOf (s, crush::bits)) - 1), hold = juce::jlimit (1.0f, 40.0f, 16000.0f / valueOf (s, crush::rate) * 2.0f);
        juce::Path pure, line;
        for (int i = 0; i <= r.getWidth(); ++i)
        {
            const auto x = static_cast<float> (i);
            const auto wave = [&] (float at) { return 0.9f * std::sin (at / f.getWidth() * 2 * kPi); };
            const float y = juce::jlimit (-1.0f, 1.0f, std::round (wave (std::floor (x / hold) * hold) * levels) / levels);
            const auto place = [&] (float v) { return juce::Point<float> (f.getX() + x, f.getCentreY() - v * f.getHeight() / 2); };
            i == 0 ? pure.startNewSubPath (place (wave (x))) : pure.lineTo (place (wave (x)));
            i == 0 ? line.startNewSubPath (place (y)) : line.lineTo (place (y));
        }
        g.setColour (Theme::get().dim.withAlpha (0.6f));
        g.strokePath (pure, juce::PathStrokeType (1.0f));
        drawTrace (g, line, line, { colour, 1.8f, 0.0f, ! s.bypass });
    }

    /** How the left and right side move apart and together. */
    void drawSweep (juce::Graphics& g, juce::Rectangle<int> r, const EffectSlot& s, juce::Colour colour) const
    {
        const auto& t = Theme::get();
        const auto words = r.removeFromBottom (14);
        drawGrid (g, r, 4, 4);
        const auto f = r.toFloat();
        const bool isPhaser = s.type == EffectType::phaser;
        const float apart = valueOf (s, isPhaser ? static_cast<int> (phase::stereo) : static_cast<int> (mod::stereo)) * 0.5f;
        const float most = isPhaser ? 1.0f : s.type == EffectType::chorus ? 10.0f : 6.0f, depth = 0.08f + 0.86f * valueOf (s, mod::depth) / most;
        const float bend = s.type == EffectType::chorus ? valueOf (s, chor::wave) : s.type == EffectType::flanger ? valueOf (s, flang::shape) : 0.0f;
        const auto trace = [&] (float ahead, juce::Colour c, float width)
        {
            const auto y = [&] (float at)
            {
                const float p = at - std::floor (at), quarter = p + 0.25f - std::floor (p + 0.25f), sine = std::sin (p * 2 * kPi), triangle = 1 - 4 * std::abs (quarter - 0.5f);
                return f.getCentreY() - (sine + (triangle - sine) * bend) * depth * f.getHeight() / 2;
            };
            juce::Path p;
            for (int i = 0; i <= r.getWidth(); i += 2)
            {
                const juce::Point<float> at (f.getX() + static_cast<float> (i), y (turn + ahead + static_cast<float> (i) / f.getWidth() * 1.5f - 1.5f));
                i == 0 ? p.startNewSubPath (at) : p.lineTo (at);
            }
            drawTrace (g, p, p, { c, width, 0.0f, ! s.bypass });
            g.setColour (c);
            g.fillEllipse (juce::Rectangle<float> (7, 7).withCentre ({ f.getRight() - 4, y (turn + ahead) }));
        };
        trace (apart, s.bypass ? t.dim : t.text.withAlpha (0.55f), 1.2f);
        trace (0, colour, 2.0f);
        label (g, words, "L bright, R pale", t.dim);
    }

    void drawWidth (juce::Graphics& g, juce::Rectangle<int> r, const EffectSlot& s, juce::Colour colour) const
    {
        const auto& t = Theme::get();
        const auto foot = juce::Point<float> (r.toFloat().getCentreX(), r.toFloat().getBottom() - 6);
        const float radius = std::min (r.toFloat().getWidth() / 2, r.toFloat().getHeight() - 12), angle = juce::jlimit (0.01f, kPi / 2, valueOf (s, image::width) * kPi / 4);
        juce::Path fan;
        fan.addPieSegment (juce::Rectangle<float> (radius * 2, radius * 2).withCentre (foot), -angle, angle, 0);
        drawTrace (g, fan, fan, { colour, 1.8f, 0.2f, ! s.bypass });
        g.setColour (t.dim);
        for (float a : { -kPi / 4, 0.0f, kPi / 4 }) g.drawLine ({ foot, foot.getPointOnCircumference (radius, a) }, 1.0f);
    }

    static juce::Rectangle<int> square (juce::Rectangle<int> r) { const int side = std::min (r.getWidth(), r.getHeight()); return r.withSizeKeepingCentre (side, side); }
    static void label (juce::Graphics& g, juce::Rectangle<int> r, const juce::String& text, juce::Colour c)
    {
        g.setFont (monoFont (6.4f));
        g.setColour (c);
        g.drawText (text, r, juce::Justification::centred, false);
    }

    EffectPanel& panel;
    float size = -1, turn = 0, taken = 0;
};

// ---- What is where ------------------------------------------------------------------------

std::vector<EffectPanel::Row> EffectPanel::design (EffectType type)
{
    switch (type)
    {
        case EffectType::reverb: return {
            { { "INPUT", 1, { verb::source } }, { "CUT", 2, { verb::lowCut, verb::highCut } }, { "OUTPUT", 2, { verb::width, verb::early } } },
            { { "ROOM", 3, { verb::size, verb::decay, verb::preDelay, verb::diffusion, verb::modRate, verb::modDepth } }, { "TONE", 2, { verb::damping, verb::bass, verb::cross, kMix } } } };
        case EffectType::delay: return {
            { { "DELAY TIME", 3, { echo::sync, echo::time, echo::smoothing, echo::keepPitch, echo::offset } }, { "DELAY MODEL", 2, { echo::input, echo::pingPong, echo::width } } },
            { { "FEEDBACK", 5, { echo::feedback, echo::lowCut, echo::highCut, echo::rate, echo::bits } } },
            { { "FEEDBACK DISTORTION", 3, { echo::drive, echo::clip, echo::symmetry } }, { "MODULATION", 2, { echo::modRate, echo::modDepth } } },
            { { "DIFFUSION", 2, { echo::diffusion, echo::spread } }, { "OUTPUT", 3, { echo::tone, kMix } } } };
        case EffectType::compressor: return { { { "LEVEL", 3, { comp::threshold, comp::ratio, comp::makeup } } }, { { "TIMING", 3, { comp::attack, comp::release, comp::knee, comp::detector, kMix } } } };
        case EffectType::limiter:    return { { { "LIMITER", 2, { lim::gain, lim::ceiling, lim::release, kMix } } } };
        case EffectType::filter:     return { { { "FILTER", 2, { filt::mode, filt::cutoff, filt::resonance, kMix } } }, { { "LFO", 2, { filt::lfoRate, filt::lfoDepth } } } };
        case EffectType::distortion: return { { { "DISTORTION", 3, { dist::shape, dist::drive, dist::asymmetry, dist::tone, dist::output, kMix } } } };
        case EffectType::saturation: return { { { "SATURATION", 2, { sat::drive, sat::warmth, sat::output, kMix } } } };
        case EffectType::bitcrusher: return { { { "BITCRUSHER", 1, { crush::bits, crush::rate, kMix } } } };
        case EffectType::chorus:     return { { { "CHORUS", 3, { mod::delay, mod::depth, mod::stereo } } }, { { "LFO", 3, { mod::rate, chor::rate2, chor::rate3, chor::voices, chor::wave } } }, { { "OUTPUT", 3, { chor::cross, kMix } } } };
        case EffectType::flanger:    return { { { "FLANGER", 3, { mod::delay, mod::depth, mod::rate, mod::stereo, flang::shape } } }, { { "FEEDBACK", 2, { flang::feedback, flang::damping } }, { "PHASE", 1, { flang::invert } } }, { { "OUTPUT", 3, { flang::cross, kMix } } } };
        case EffectType::phaser:     return { { { "PHASER", 3, { phase::rate, phase::depth, phase::centre, phase::stages, phase::feedback, phase::stereo } } }, { { "OUTPUT", 3, { phase::output, kMix } } } };
        case EffectType::stereo:     return { { { "STEREO", 1, { image::width, image::monoBelow, kMix } } } };
        case EffectType::clipper:    return { { { "SOFT CLIPPER", 1, { clipp::threshold, clipp::post, kMix } } } };
        case EffectType::none: case EffectType::equalizer: case EffectType::rack: case EffectType::plugin: break;
    }
    return {};
}

juce::Colour EffectPanel::colourOf (EffectType type)
{
    const auto& t = Theme::get();
    switch (type)
    {
        case EffectType::delay: case EffectType::filter: case EffectType::phaser:       return t.second;
        case EffectType::chorus: case EffectType::stereo: case EffectType::limiter:     return t.clip (2);
        case EffectType::flanger: case EffectType::bitcrusher:                         return t.clip (1);
        default:                                                                       return t.accent;
    }
}

// ---- The window -----------------------------------------------------------------------------

EffectPanel::EffectPanel (Session& s)
    : Panel ("Effect", Icon::mixer), session (s),
      presets ("PRESETS", "Choose a starting point", [this] { showPresets(); }),
      reset ("RESET", "Put every setting back", [this] { change ("Reset effect", [] (EffectSlot& x) { x.values = defaultValues (x.type); x.mix = effectInfo (x.type).mix; }); }),
      bypass ("BYPASS", "Bypass the effect", [this] { change ("Bypass effect", [] (EffectSlot& x) { x.bypass = ! x.bypass; }); })
{
    for (auto* b : { &presets, &reset, &bypass }) { b->edged = true; addAndMakeVisible (b); }
    picture = std::make_unique<Picture> (*this);
    addChildComponent (*picture);
    session.addListener (this);
}
EffectPanel::~EffectPanel() { session.removeListener (this); }

const EffectSlot* EffectPanel::effect() const
{
    const auto* s = findEffect (session.project(), trackId, slotId);
    return s != nullptr && hasWindow (*s) ? s : nullptr;
}

void EffectPanel::change (const char* name, const std::function<void (EffectSlot&)>& f)
{
    session.store.edit (name, [&] (Project& p) { if (auto* s = findEffect (p, trackId, slotId)) f (*s); });
}

/** For buttons that go away with the change: lets their click finish first. */
void EffectPanel::later (const char* name, std::function<void (EffectSlot&)> f)
{
    juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<EffectPanel> (this), name, f = std::move (f)] { if (safe != nullptr) safe->change (name, f); });
}

void EffectPanel::edit (Id track, Id slot)
{
    trackId = track;
    slotId = slot;
    projectChanged();
    fitWindow();
}

/** Its effect was moved, which makes a new one, or removed: takes the same type on that track, then any other. */
void EffectPanel::findOne()
{
    const auto type = built.size() > 1 ? static_cast<EffectType> (built[1]) : EffectType::none;
    const auto& mixer = session.project().mixer;
    for (int pass = 0; pass < 3; ++pass)
        for (auto& t : mixer)
            if (pass == 2 || t->id == (pass == 0 ? trackId : session.mixerTrack()))
                for (auto& s : t->slots) if (hasWindow (s) && (pass > 0 || s.type == type)) { trackId = t->id; slotId = s.id; return; }
    slotId = 0;
}

void EffectPanel::projectChanged()
{
    if (! isVisible()) return;
    if (effect() == nullptr) findOne();
    const auto* s = effect();
    nameWindow();
    std::vector<Id> wanted;
    if (s != nullptr)
    {
        wanted = { s->id, static_cast<Id> (s->type) };
        if (s->type == EffectType::rack) for (int i = 0; i < kRackPlaces; ++i) wanted.push_back (static_cast<Id> (moduleAt (*s, i)));
    }
    if (wanted != built) { built = wanted; build(); }
    for (auto& u : updaters) u();
    for (auto* b : { &presets, &reset, &bypass }) b->setVisible (s != nullptr);
    if (s != nullptr) bypass.setToggleState (s->bypass, juce::dontSendNotification);
    repaint();
}

juce::Component& EffectPanel::addControl (int setting, Tint colour, bool upright, const juce::String& shortName)
{
    const auto type = effect()->type;
    auto info = infoOf (type, setting);
    if (setting == kMix) info.initial = effectInfo (type).mix;
    const auto name = setting == kMix ? juce::String ("Effect mix") : juce::String (effectInfo (type).name) + " " + juce::String (info.label).toLowerCase();
    const auto caption = shortName.isNotEmpty() ? shortName : juce::String (info.label).toUpperCase();
    const auto read = [this, setting] { const auto* s = effect(); return s == nullptr ? 0.0f : setting == kMix ? s->mix : valueOf (*s, setting); };
    const auto write = [setting, track = trackId, id = slotId] (Project& p, float v)
    {
        if (auto* s = findEffect (p, track, id)) (setting == kMix ? s->mix : s->values[static_cast<std::size_t> (setting)]) = v;
    };
    std::unique_ptr<juce::Component> made;
    if (info.unit == Unit::choice)
    {
        auto c = std::make_unique<Selector> (info, name, caption, colour, upright);
        c->read = [read] { return juce::roundToInt (read()); };
        c->write = [this, name, write] (int v) { session.store.edit (name.toStdString(), [&] (Project& p) { write (p, static_cast<float> (v)); }); };
        updaters.push_back ([raw = c.get()] { raw->refresh(); });
        made = std::move (c);
    }
    else
    {
        auto d = std::make_unique<Dial> (info, name, caption, colour, upright);
        d->bind (session, name, [read] { return static_cast<double> (read()); }, [write] (Project& p, double v) { write (p, static_cast<float> (v)); });
        d->setTarget (session, { slotId, info.key });
        updaters.push_back ([raw = d.get()] { raw->refresh(); });
        made = std::move (d);
    }
    addAndMakeVisible (*made);
    controls.emplace_back (setting, std::move (made));
    return *controls.back().second;
}

void EffectPanel::build()
{
    updaters.clear();
    controls.clear();
    buttons.clear();
    rows.clear();
    const auto* s = effect();
    picture->setVisible (s != nullptr && Picture::exists (s->type));
    if (s != nullptr)
    {
        rows = design (s->type);
        if (s->type == EffectType::rack) buildRack();
        for (auto& row : rows) for (auto& group : row) for (int i : group.settings) addControl (i, [type = s->type] { return colourOf (type); }, false);
    }
    resized();
}

/** The effect and its track, as far as there is room beside the buttons. */
void EffectPanel::nameWindow()
{
    const auto* s = effect();
    const auto* t = session.project().findMixerTrack (trackId);
    if (s == nullptr || t == nullptr) { setPanelTitle ("Effect"); return; }
    const auto name = juce::String (effectInfo (s->type).name) + " - " + juce::String::fromUTF8 (t->name.c_str());
    const int room = std::max (0, (presets.getX() - 40) / kCellW);
    setPanelTitle (name.length() <= room ? name : name.substring (0, std::max (0, room - 2)).trimEnd() + "..");
}

/** As big as its settings need, where it is. */
void EffectPanel::fitWindow()
{
    const auto* s = effect();
    if (s == nullptr || getParentComponent() == nullptr) return;
    int columns = 0, height = 0;
    for (auto& row : rows)
    {
        int across = 0, down = 0;
        for (auto& group : row) { across += group.columns; down = std::max (down, (static_cast<int> (group.settings.size()) + group.columns - 1) / group.columns); }
        columns = std::max (columns, across);
        height += headHeight + 6 + down * dialHeight;
    }
    const bool isRack = s->type == EffectType::rack;
    const int wide = isRack ? 860 : std::max (520, pictureWidth + 12 + columns * 148 + 16), high = isRack ? 430 : std::max (height, 210) + titleHeight + 14;
    minimumWidth = isRack ? 780 : std::max (480, pictureWidth + 12 + columns * 112 + 16);
    minimumHeight = isRack ? 400 : std::max (height * 3 / 4, 170) + titleHeight + 14;
    const auto room = getParentComponent()->getLocalBounds();
    auto r = getBounds().withSize (std::min (wide, room.getWidth()), std::min (high, room.getHeight()));
    setBounds (r.constrainedWithin (room));
    if (onPlaced) onPlaced (true);
}

void EffectPanel::resized()
{
    auto bar = titleArea();
    for (auto* b : { &reset, &bypass, &presets }) b->setBounds (bar.removeFromRight (b->idealWidth() + 4).withTrimmedRight (4));
    nameWindow();
    heads.clear();
    const auto* s = effect();
    if (s == nullptr) return;
    auto r = content();
    if (s->type == EffectType::rack) { layoutRack (r); return; }
    const auto left = r.removeFromLeft (std::min (pictureWidth, r.getWidth() / 3));
    picture->setBounds (left.withHeight (std::min (left.getHeight(), left.getWidth() * 3 / 2)));
    r.removeFromLeft (12);
    int lines = 0;
    const auto down = [] (const Row& row) { int n = 0; for (auto& g : row) n = std::max (n, (static_cast<int> (g.settings.size()) + g.columns - 1) / g.columns); return n; };
    for (auto& row : rows) lines += down (row);
    const int height = juce::jlimit (30, 72, (r.getHeight() - static_cast<int> (rows.size()) * (headHeight + 6)) / std::max (1, lines));
    std::size_t next = 0;
    for (auto& row : rows)
    {
        auto band = r.removeFromTop (headHeight + down (row) * height);
        r.removeFromTop (6);
        int across = 0, x = 0;
        for (auto& g : row) across += g.columns;
        const int full = band.getWidth();
        for (auto& g : row)
        {
            auto area = juce::Rectangle<int>::leftTopRightBottom (band.getX() + x * full / across, band.getY(), band.getX() + (x + g.columns) * full / across, band.getBottom());
            x += g.columns;
            heads.push_back ({ g.title, area.removeFromTop (headHeight).reduced (2, 1) });
            for (int i = 0; i < static_cast<int> (g.settings.size()); ++i)
            {
                const int column = i % g.columns, width = area.getWidth();
                controls[next++].second->setBounds (area.getX() + column * width / g.columns, area.getY() + i / g.columns * height, (column + 1) * width / g.columns - column * width / g.columns, height);
            }
        }
    }
}

void EffectPanel::paint (juce::Graphics& g)
{
    Panel::paint (g);
    const auto& t = Theme::get();
    const auto* s = effect();
    if (s == nullptr) { drawText (g, "Add an effect to a mixer track to see it here.", content(), t.dim, juce::Justification::centred); return; }
    for (auto& h : heads)
    {
        g.setColour (t.background);
        g.fillRect (h.area);
        drawBold (g, h.title, h.area, t.text.withAlpha (0.85f), juce::Justification::centred, 7.0f);
    }
    if (s->type == EffectType::rack) paintRack (g);
}

void EffectPanel::showPresets()
{
    const auto* s = effect();
    if (s == nullptr) return;
    juce::PopupMenu m;
    const auto choose = [safe = juce::Component::SafePointer<EffectPanel> (this)] (const EffectPreset* preset)
    {
        return [safe, preset]
        {
            if (safe == nullptr) return;
            safe->change ("Effect preset", [preset] (EffectSlot& x)
            {
                x.values = defaultValues (x.type);
                x.mix = preset != nullptr && preset->mix >= 0 ? preset->mix : effectInfo (x.type).mix;
                if (preset != nullptr) for (auto& v : preset->values) x.values[static_cast<std::size_t> (v.index)] = v.value;
            });
        };
    };
    m.addItem ("Default", choose (nullptr));
    for (auto& p : effectPresets (s->type)) m.addItem (p.name, choose (&p));
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (presets));
}

// ---- The distortion rack ----------------------------------------------------------------------

juce::Rectangle<int> EffectPanel::rackPlace (int i) const
{
    const auto r = content().withTrimmedBottom (62);
    return juce::Rectangle<int>::leftTopRightBottom (r.getX() + i * r.getWidth() / kRackPlaces, r.getY(), r.getX() + (i + 1) * r.getWidth() / kRackPlaces, r.getBottom()).reduced (4, 0);
}

void EffectPanel::buildRack()
{
    const auto& s = *effect();
    const auto& params = effectInfo (EffectType::rack).params;
    const auto button = [this] (const juce::String& text, const juce::String& name, std::function<void()> action, int place, int kind)
    {
        auto b = std::make_unique<CharButton> (text, name, std::move (action));
        b->getProperties().set ("place", place);
        b->getProperties().set ("kind", kind);
        addAndMakeVisible (*b);
        buttons.push_back (std::move (b));
    };
    for (int p = 0; p < kRackPlaces; ++p)
    {
        const auto module = moduleAt (s, p);
        const auto place = juce::String (p + 1);
        if (module == RackModule::none) { button ("+ ADD MODULE", "Add a module at place " + place, [this, p] { showModules (p); }, p, 0); continue; }
        const Tint colour = [module] { return moduleColour (module); };
        button (moduleName (module), "Change the module at place " + place, [this, p] { showModules (p); }, p, 1);
        const int on = rack::common (module, rack::on);
        auto lamp = std::make_unique<Led> (params[static_cast<std::size_t> (on)].label, [this, on] { change ("Rack module on or off", [on] (EffectSlot& x) { auto& v = x.values[static_cast<std::size_t> (on)]; v = v > 0.5f ? 0.0f : 1.0f; }); });
        lamp->onColour = colour;
        lamp->getProperties().set ("place", p);
        lamp->getProperties().set ("kind", 2);
        updaters.push_back ([this, on, raw = lamp.get()] { if (const auto* x = effect()) raw->setToggleState (valueOf (*x, on) > 0.5f, juce::dontSendNotification); });
        addAndMakeVisible (*lamp);
        buttons.push_back (std::move (lamp));
        button ("<", "Move the module at place " + place + " to the left", [this, p] { later ("Move rack module", [p] (EffectSlot& x) { swapRackModules (x, p, p - 1); }); }, p, 3);
        button ("REMOVE", "Remove the module at place " + place, [this, p] { later ("Remove rack module", [p] (EffectSlot& x) { setRackModule (x, p, RackModule::none); }); }, p, 4);
        button (">", "Move the module at place " + place + " to the right", [this, p] { later ("Move rack module", [p] (EffectSlot& x) { swapRackModules (x, p, p + 1); }); }, p, 5);
        const auto word = juce::String (moduleName (module)).length() + 1;
        const auto add = [&] (int setting)
        {
            auto& c = addControl (setting, colour, true, juce::String (params[static_cast<std::size_t> (setting)].label).substring (word).toUpperCase());
            c.getProperties().set ("place", p);
        };
        const auto range = [] (RackModule m) -> std::pair<int, int>
        {
            return m == RackModule::distortion ? std::pair { static_cast<int> (rack::distType), static_cast<int> (rack::distTone) } : m == RackModule::filter ? std::pair { static_cast<int> (rack::filtType), static_cast<int> (rack::filtResonance) }
                 : m == RackModule::chorus ? std::pair { static_cast<int> (rack::chorDelay), static_cast<int> (rack::chorColour) } : std::pair { static_cast<int> (rack::speakType), static_cast<int> (rack::speakOut) };
        };
        const auto [first, last] = range (module);
        for (int i = first; i <= last; ++i) add (i);
        for (auto c : { rack::in, rack::mix, rack::out }) add (rack::common (module, c));
    }
    const Tint accent = [] { return colourOf (EffectType::rack); };
    addControl (rack::clip, accent, false);
    addControl (kMix, accent, false);
}

void EffectPanel::layoutRack (juce::Rectangle<int> all)
{
    auto foot = all.removeFromBottom (54);
    for (auto& [setting, c] : controls)
        if (setting == rack::clip) c->setBounds (foot.removeFromLeft (200));
        else if (setting == kMix) c->setBounds (foot.removeFromRight (170));
    for (auto& b : buttons)
    {
        const int kind = b->getProperties()["kind"];
        auto r = rackPlace (b->getProperties()["place"]);
        if (kind == 0) { b->setBounds (r.withSizeKeepingCentre (std::min (r.getWidth() - 12, 130), 28)); continue; }
        const auto head = r.removeFromTop (34);
        const auto low = r.removeFromBottom (26);
        if (kind == 1) b->setBounds (head.withTrimmedRight (34).reduced (2));
        else if (kind == 2) b->setBounds (head.withLeft (head.getRight() - 32).withSizeKeepingCentre (24, 24));
        else if (kind == 4) b->setBounds (low.withSizeKeepingCentre (80, 24));
        else b->setBounds ((kind == 3 ? low.withWidth (34) : low.withLeft (low.getRight() - 34)).reduced (0, 1));
    }
    for (int p = 0; p < kRackPlaces; ++p)
    {
        std::vector<juce::Component*> dials, common;
        juce::Component* type = nullptr;
        for (auto& [setting, c] : controls)
        {
            if (setting == kMix || setting == rack::clip || static_cast<int> (c->getProperties()["place"]) != p) continue;
            if (dynamic_cast<Selector*> (c.get()) != nullptr) type = c.get();
            else (setting < rack::switches + 16 ? common : dials).push_back (c.get());
        }
        if (common.empty()) continue;
        auto r = rackPlace (p).withTrimmedTop (38).withTrimmedBottom (28).reduced (4, 0);
        auto low = r.removeFromBottom (66);
        for (std::size_t i = 0; i < 3; ++i)
        {
            const auto third = low.removeFromLeft (low.getWidth() / (3 - static_cast<int> (i)));
            common[i]->setBounds (third.withSizeKeepingCentre (std::min (54, third.getWidth()), 62));
        }
        r.removeFromBottom (6);
        if (type != nullptr) type->setBounds (r.removeFromBottom (24).withSizeKeepingCentre (std::min (r.getWidth(), 140), 24));
        // The first one matters most in a distortion and a filter, so it is the big one. Others share the room evenly.
        const int count = static_cast<int> (dials.size());
        const auto cell = [] (juce::Rectangle<int> a, int most) { const int size = std::min ({ a.getWidth() - 4, a.getHeight() - 28, most }); return a.withSizeKeepingCentre (std::min (a.getWidth(), std::max (size, 62)), size + 28); };
        if (count == 5)
        {
            auto top = r.removeFromTop (r.getHeight() / 2);
            for (int i = 0; i < 3; ++i) dials[static_cast<std::size_t> (i)]->setBounds (cell (top.removeFromLeft (top.getWidth() / (3 - i)), 52));
            for (int i = 3; i < 5; ++i) dials[static_cast<std::size_t> (i)]->setBounds (cell (r.removeFromLeft (r.getWidth() / (5 - i)), 52));
        }
        else if (count == 2 && moduleAt (*effect(), p) == RackModule::speaker)
            for (int i = 0; i < 2; ++i) dials[static_cast<std::size_t> (i)]->setBounds (cell (r.removeFromLeft (r.getWidth() / (2 - i)), 78));
        else
        {
            dials[0]->setBounds (cell (r.removeFromLeft (r.getWidth() * 3 / 5), 104));
            for (int i = 1; i < count; ++i) dials[static_cast<std::size_t> (i)]->setBounds (cell (r.removeFromTop (r.getHeight() / (count - i)), 58));
        }
    }
}

void EffectPanel::paintRack (juce::Graphics& g)
{
    const auto& t = Theme::get();
    const auto& s = *effect();
    for (int p = 0; p < kRackPlaces; ++p)
    {
        const auto module = moduleAt (s, p);
        auto r = rackPlace (p);
        if (p > 0) drawIcon (g, Icon::right, juce::Rectangle<int> (8, 8).withCentre ({ r.getX() - 4, r.getY() + 17 }), t.dim);
        if (module == RackModule::none)
        {
            const float dashes[] { 4.0f, 4.0f };
            juce::Path box, broken;
            box.addRectangle (r.toFloat().reduced (1));
            juce::PathStrokeType (1.0f).createDashedStroke (broken, box, dashes, 2);
            g.setColour (t.line);
            g.fillPath (broken);
            continue;
        }
        const auto colour = moduleColour (module);
        const bool on = ! s.bypass && valueOf (s, rack::common (module, rack::on)) > 0.5f;
        g.setColour (t.background.interpolatedWith (t.raised, 0.6f));
        g.fillRect (r);
        g.setColour (t.raised.interpolatedWith (colour, on ? 0.22f : 0.05f));
        g.fillRect (r.withHeight (34));
        g.setColour (colour.withMultipliedAlpha (on ? 1.0f : 0.3f));
        g.fillRect (r.withY (r.getY() + 34).withHeight (2));
        g.setColour (t.line);
        g.drawRect (r);
        g.fillRect (r.getX(), r.getBottom() - 28 - 68, r.getWidth(), 1);
        g.fillRect (r.getX(), r.getBottom() - 27, r.getWidth(), 1);
    }
}

void EffectPanel::showModules (int place)
{
    const auto* s = effect();
    if (s == nullptr) return;
    juce::PopupMenu m;
    const auto now = moduleAt (*s, place);
    const auto put = [safe = juce::Component::SafePointer<EffectPanel> (this), place] (RackModule module)
    {
        return [safe, place, module] { if (safe != nullptr) safe->change (module == RackModule::none ? "Remove rack module" : "Rack module", [=] (EffectSlot& x) { setRackModule (x, place, module); }); };
    };
    for (int i = 1; i <= 4; ++i)
    {
        const auto module = static_cast<RackModule> (i);
        int there = -1;
        for (int p = 0; p < kRackPlaces; ++p) if (moduleAt (*s, p) == module) there = p;
        const auto name = juce::String (moduleName (module)).substring (0, 1) + juce::String (moduleName (module)).substring (1).toLowerCase();
        m.addItem (there >= 0 && there != place ? name + " (from place " + juce::String (there + 1) + ")" : name, true, module == now, put (module));
    }
    if (now != RackModule::none) { m.addSeparator(); m.addItem ("Remove", put (RackModule::none)); }
    for (auto& b : buttons)
        if (static_cast<int> (b->getProperties()["place"]) == place && static_cast<int> (b->getProperties()["kind"]) < 2) { m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (*b)); return; }
}
} // namespace son
