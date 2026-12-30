#include "Light.h"
#include <juce_audio_basics/juce_audio_basics.h>

namespace son
{
std::size_t glyphFor (float light, unsigned pick) noexcept
{
    if (light < 0.30f) return static_cast<std::size_t> (juce::jlimit (0, 3, static_cast<int> ((light - 0.04f) / 0.065f)));
    if (light < 0.68f) return 4 + pick % 6;
    return 10 + pick % 5;
}

unsigned scramble (int x, int y, int z) noexcept
{
    auto h = static_cast<unsigned> (x) * 374761393u + static_cast<unsigned> (y) * 668265263u + static_cast<unsigned> (z) * 2147483647u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

void Characters::add (std::size_t glyph, int x, int y)
{
    const auto& shape = kGlyphs[glyph];
    for (int row = 0; row < 7; ++row)
        for (int bit = 0; bit < 5;)
        {
            const auto lit = [&] (int b) { return b < 5 && ((shape[static_cast<std::size_t> (row)] >> (4 - b)) & 1) != 0; };
            if (! lit (bit)) { ++bit; continue; }
            const int from = bit;
            while (lit (bit)) ++bit;
            pixels.addWithoutMerging (juce::Rectangle<int> (x + from, y + 1 + row, bit - from, 1).toFloat());
        }
}

void Characters::draw (juce::Graphics& g, juce::Colour colour) const
{
    if (pixels.isEmpty()) return;
    g.setColour (colour);
    g.fillRectList (pixels);
}

void drawLight (juce::Graphics& g, juce::Point<int> corner, int columns, int rows, const std::function<float (int, int)>& light, juce::Colour tint)
{
    Characters quiet, middling, loud;
    for (int y = 0; y < rows; ++y)
        for (int x = 0; x < columns; ++x)
        {
            const float v = light (x, y);
            if (v < 0.05f) continue;
            (v < 0.30f ? quiet : v < 0.68f ? middling : loud).add (glyphFor (v, scramble (x, y, 3)), corner.x + x * kCharW, corner.y + y * kCharH);
        }
    const auto& t = Theme::get();
    quiet.draw (g, t.second);
    middling.draw (g, tint);
    loud.draw (g, t.text);
}

void drawMeter (juce::Graphics& g, juce::Rectangle<int> r, float level, bool clipped)
{
    const int columns = std::max (1, r.getWidth() / kCharW), rows = r.getHeight() / kCharH;
    if (rows < 1) return;
    const juce::Point<int> corner (r.getX() + (r.getWidth() - columns * kCharW + 1) / 2, r.getBottom() - rows * kCharH);
    const auto& t = Theme::get();
    Characters off, low, middle, top;
    for (int y = 0; y < rows; ++y)
        for (int x = 0; x < columns; ++x)
        {
            const float height = 1.0f - (static_cast<float> (y) + 0.5f) / static_cast<float> (rows);
            const juce::Point<int> at (corner.x + x * kCharW, corner.y + y * kCharH);
            const auto pick = scramble (x, y, 3);
            if (height > level) off.add (Glyph::dot, at.x, at.y);
            else if (height > 0.72f) top.add (glyphFor (0.8f, pick), at.x, at.y);
            else if (height > 0.30f) middle.add (glyphFor (0.5f, pick), at.x, at.y);
            else low.add (glyphFor (0.2f + 0.08f * static_cast<float> (pick % 2), pick), at.x, at.y);
        }
    off.draw (g, t.second.withAlpha (0.45f));
    low.draw (g, t.second);
    middle.draw (g, t.accent);
    top.draw (g, clipped ? t.warn : t.text);
}

namespace
{
constexpr std::array kMeterMarks { 0, -6, -12, -24, -36, -48 };
int meterY (juce::Rectangle<int> r, float decibels) { return r.getBottom() - juce::roundToInt (meterShare (decibels) * static_cast<float> (r.getHeight())); }
}

float meterShare (float decibels) noexcept { return juce::jlimit (0.0f, 1.0f, (decibels + 60.0f) / 66.0f); }

void drawLevelBar (juce::Graphics& g, juce::Rectangle<int> r, float level, float held)
{
    const auto& t = Theme::get();
    const auto decibels = [] (float gain) { return juce::Decibels::gainToDecibels (gain, -60.0f); };
    g.setColour (t.raised);
    g.fillRect (r);
    const int top = meterY (r, decibels (level));
    struct Zone { float from, to; juce::Colour colour; };
    const std::array zones { Zone { -60, -18, t.second }, Zone { -18, -6, t.accent }, Zone { -6, 0, t.text }, Zone { 0, 6, t.warn } };
    for (auto& z : zones)
    {
        const int bottom = meterY (r, z.from), y = std::max (top, meterY (r, z.to));
        if (y >= bottom) break;
        g.setColour (z.colour);
        g.fillRect (r.withTop (y).withBottom (bottom));
    }
    for (int mark : kMeterMarks)                    // notches in the lit part, lines in the dark one
    {
        const int y = meterY (r, static_cast<float> (mark));
        g.setColour (y >= top ? t.background.withAlpha (0.7f) : mark == 0 ? t.dim : t.line);
        g.fillRect (r.getX(), y, r.getWidth(), 1);
    }
    if (const float peak = decibels (held); peak > -60.0f)
    {
        g.setColour (peak > 0 ? t.warn : t.text);
        g.fillRect (r.getX(), std::min (meterY (r, peak), r.getBottom() - 2), r.getWidth(), 2);
    }
}

void drawLevelScale (juce::Graphics& g, juce::Rectangle<int> r)
{
    constexpr int lineHeight = 9;
    const auto& t = Theme::get();
    g.setFont (monoFont (5.5f));
    int free = r.getY() - lineHeight;
    for (int mark : kMeterMarks)
    {
        const int y = meterY (r, static_cast<float> (mark)) - lineHeight / 2;
        if (y < free || y + lineHeight > r.getBottom()) continue;
        g.setColour (mark == 0 ? t.text : t.dim);
        g.drawText (juce::String (std::abs (mark)), r.withY (y).withHeight (lineHeight), juce::Justification::centredRight, false);
        free = y + lineHeight;
    }
}

void drawGlow (juce::Graphics& g, juce::Rectangle<int> r, juce::Colour colour, float strength, int reach)
{
    if (Theme::get().isPaper()) strength *= 0.4f;
    for (int i = 1; i <= reach; ++i)
    {
        const float far = 1.0f - static_cast<float> (i - 1) / static_cast<float> (reach);
        g.setColour (colour.withMultipliedAlpha (strength * far * far));
        g.drawRect (r.expanded (i), 1);
    }
}

juce::Colour glowOf (juce::Colour c) { return c.withMultipliedSaturation (1.45f); }

void drawTrace (juce::Graphics& g, const juce::Path& line, const juce::Path& area, const Trace& style)
{
    const auto soft = glowOf (style.colour);
    if (style.glow)
    {
        const float strength = Theme::get().isPaper() ? 0.35f : 1.0f;
        for (auto [width, alpha] : { std::pair { 11.0f, 0.05f }, { 8.0f, 0.08f }, { 5.5f, 0.13f }, { 3.5f, 0.20f } })
        {
            g.setColour (soft.withMultipliedAlpha (alpha * strength));
            g.strokePath (line, juce::PathStrokeType (width, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
    }
    if (style.fill > 0) { g.setColour (soft.withMultipliedAlpha (style.fill)); g.fillPath (area); }
    g.setColour (style.colour);
    g.strokePath (line, juce::PathStrokeType (style.width, juce::PathStrokeType::curved));
}

void drawWave (juce::Graphics& g, int x, float middle, const std::vector<Column>& columns, const Trace& style)
{
    if (columns.empty()) return;
    // Rectangles, not paths: hundreds of clips may be on the screen, and paths would be slow.
    Runs fill, line, inner, farAbove, nearAbove, nearBelow, farBelow;
    const int centre = juce::roundToInt (middle);
    int lastTop = juce::roundToInt (columns[0].top), lastBottom = juce::roundToInt (columns[0].bottom);
    for (std::size_t i = 0; i < columns.size(); ++i)
    {
        const int at = x + static_cast<int> (i), top = juce::roundToInt (columns[i].top), bottom = std::max (top, juce::roundToInt (columns[i].bottom));
        const int upper = std::min (top, centre), lower = std::max (bottom, centre);
        if (lower > upper) fill.add (at, upper, lower - upper);
        // Each outline joins up with the one before it. A thin wave has only one.
        const int a0 = std::min (top, lastTop), a1 = std::max (top, std::min (lastTop, bottom)) + 1, b0 = std::min (bottom, std::max (lastBottom, top)), b1 = std::max (bottom, lastBottom) + 1;
        if (a1 >= b0) line.add (at, a0, std::max (a1, b1) - a0);
        else { line.add (at, a0, a1 - a0); inner.add (at, b0, b1 - b0); }
        if (style.glow)
        {
            farAbove.add (at, a0 - 3, 2); nearAbove.add (at, a0 - 1, 1);
            nearBelow.add (at, b1, 1); farBelow.add (at, b1 + 1, 2);
        }
        lastTop = top; lastBottom = bottom;
    }
    const auto soft = glowOf (style.colour);
    fill.fill (g, soft.withMultipliedAlpha (style.fill));
    for (auto* r : { &farAbove, &farBelow }) r->fill (g, soft.withMultipliedAlpha (0.16f));
    for (auto* r : { &nearAbove, &nearBelow }) r->fill (g, soft.withMultipliedAlpha (0.38f));
    for (auto* r : { &line, &inner }) r->fill (g, style.colour);
}

void drawWell (juce::Graphics& g, juce::Rectangle<int> r)
{
    g.setColour (Theme::get().background);
    g.fillRect (r);
    g.setColour (Theme::get().line);
    g.drawRect (r);
}

void drawGrid (juce::Graphics& g, juce::Rectangle<int> r, int across, int down)
{
    g.setColour (Theme::get().line.withMultipliedAlpha (0.8f));
    for (int i = 1; i < across; ++i) g.fillRect (r.getX() + i * r.getWidth() / across, r.getY(), 1, r.getHeight());
    for (int i = 1; i < down; ++i) g.fillRect (r.getX(), r.getY() + i * r.getHeight() / down, r.getWidth(), 1);
}

void drawKnob (juce::Graphics& g, juce::Rectangle<float> r, float value, float from, juce::Colour lit, bool enabled, bool active)
{
    constexpr float sweep = 2.4f;                                       // radians either side of the top
    const auto& t = Theme::get();
    const float size = std::min (r.getWidth(), r.getHeight()), radius = size / 2 - 1.8f;
    const auto centre = r.getCentre();
    const auto angle = [] (float share) { return (share * 2.0f - 1.0f) * sweep; };
    const int points = size < 22 ? 9 : size < 31 ? 13 : size < 46 ? 17 : 21;
    const float low = std::min (value, from) - 0.001f, high = std::max (value, from) + 0.001f;
    const auto unlit = t.dim.interpolatedWith (t.background, 0.58f);
    for (int i = 0; i < points; ++i)
    {
        const float share = static_cast<float> (i) / static_cast<float> (points - 1);
        const bool on = enabled && share >= low && share <= high;
        g.setColour (on ? lit : unlit);
        g.fillEllipse (juce::Rectangle<float> (on ? 3.0f : 2.0f, on ? 3.0f : 2.0f).withCentre (centre.getPointOnCircumference (radius, angle (share))));
    }
    const float inner = radius - 3.4f;
    const auto cap = juce::Rectangle<float> (inner * 2, inner * 2).withCentre (centre);
    g.setColour (t.raised.interpolatedWith (t.line, 0.2f));
    g.fillEllipse (cap);
    g.setColour (active ? t.accent : t.line.interpolatedWith (t.dim, 0.18f));
    g.drawEllipse (cap, 1.0f);
    g.setColour (enabled ? t.text : t.dim);
    g.drawLine ({ centre.getPointOnCircumference (inner * 0.25f, angle (value)), centre.getPointOnCircumference (inner - 0.5f, angle (value)) }, size > 26 ? 2.0f : 1.6f);
}

void drawLamp (juce::Graphics& g, juce::Rectangle<float> r, bool on, juce::Colour colour)
{
    const auto& t = Theme::get();
    if (on)
    {
        for (float out : { 4.0f, 2.5f, 1.2f }) { g.setColour (colour.withMultipliedAlpha (0.16f)); g.fillEllipse (r.expanded (out)); }
        g.setColour (colour);
        g.fillEllipse (r);
        return;
    }
    g.setColour (t.dim.interpolatedWith (t.background, 0.4f));
    g.drawEllipse (r.reduced (0.5f), 1.0f);
}

void drawThumb (juce::Graphics& g, juce::Rectangle<int> r, juce::Colour colour)
{
    drawGlow (g, r, colour, 0.28f, 4);
    g.setColour (colour);
    g.fillRect (r);
    g.setColour (Theme::get().background);
    g.fillRect (r.withSizeKeepingCentre (r.getWidth(), 2));
}
} // namespace son
