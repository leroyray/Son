#pragma once
#include "Theme.h"

/*  Light is value. How bright something is picks the character it is written with and the colour of that
    character: thin and quiet, letters while it sounds, dense and white when it is loud or chosen. The koi,
    the meters and the clips are all drawn from the same characters. */
namespace son
{
inline constexpr int kCharW = 6, kCharH = 9;

/** Characters of 5 by 7 pixels, a row in every number, from the faintest to the brightest: . : - + * X Z A E 0 8 @ % # and a box; then =. */
inline constexpr std::array<std::array<juce::uint8, 7>, 16> kGlyphs { { { 0, 0, 0, 0, 0, 6, 6 }, { 0, 4, 4, 0, 4, 4, 0 }, { 0, 0, 0, 31, 0, 0, 0 }, { 0, 4, 4, 31, 4, 4, 0 },
    { 0, 21, 14, 31, 14, 21, 0 }, { 17, 17, 10, 4, 10, 17, 17 }, { 31, 1, 2, 4, 8, 16, 31 }, { 14, 17, 17, 31, 17, 17, 17 }, { 31, 16, 16, 30, 16, 16, 31 }, { 14, 17, 19, 21, 25, 17, 14 },
    { 14, 17, 17, 14, 17, 17, 14 }, { 14, 17, 23, 21, 23, 16, 15 }, { 24, 25, 2, 4, 8, 19, 3 }, { 10, 10, 31, 10, 31, 10, 10 }, { 31, 17, 21, 21, 21, 17, 31 }, { 0, 0, 31, 0, 31, 0, 0 } } };
enum class Glyph { dot = 0, dash = 2, cross = 5, eight = 10, equals = 15 };

/** A thin character for a faint light, letters for a middling one, dense signs for a bright one. */
[[nodiscard]] std::size_t glyphFor (float light, unsigned pick) noexcept;
[[nodiscard]] unsigned scramble (int x, int y, int z) noexcept;

/** Collects characters and draws all of one colour at once. */
class Characters
{
public:
    void add (std::size_t glyph, int x, int y);
    void add (Glyph g, int x, int y) { add (static_cast<std::size_t> (g), x, y); }
    void draw (juce::Graphics&, juce::Colour) const;
    [[nodiscard]] bool isEmpty() const { return pixels.isEmpty(); }

private:
    juce::RectangleList<float> pixels;
};

/** A field of characters. `light` gives the brightness of a cell, 0 to 1; `tint` is the colour of the middling ones. */
void drawLight (juce::Graphics&, juce::Point<int> corner, int columns, int rows, const std::function<float (int, int)>& light, juce::Colour tint);
/** A column of characters that fills up with level: 0 to 1. */
void drawMeter (juce::Graphics&, juce::Rectangle<int>, float level, bool clipped = false);

/** Where a level stands on a mixer meter, 0 to 1: even steps of decibels from -60 to +6. */
[[nodiscard]] float meterShare (float decibels) noexcept;
/** A solid bar for levels that have to be read exactly, coloured by loudness, with a line at the peak it held. Levels are gains. */
void drawLevelBar (juce::Graphics&, juce::Rectangle<int>, float level, float held);
/** The decibels beside level bars of the same height. Leaves out numbers that would touch. */
void drawLevelScale (juce::Graphics&, juce::Rectangle<int>);

/** Light falling around a box. */
void drawGlow (juce::Graphics&, juce::Rectangle<int>, juce::Colour, float strength = 0.4f, int reach = 6);

struct Trace
{
    juce::Colour colour = Theme::get().accent;
    float width = 1.6f, fill = 0.26f;
    bool glow = true;
};
/** A thin bright line on a soft blurred copy of itself, with a see-through fill. */
void drawTrace (juce::Graphics&, const juce::Path& line, const juce::Path& area, const Trace& = {});
/** The colour of the blur and of the fill: the same hue, but richer. */
[[nodiscard]] juce::Colour glowOf (juce::Colour);

/** Columns of pixels, given from left to right. Neighbours that look the same become one rectangle.
    (Lists of whole numbers would be slow: JUCE compares each rectangle with all others to convert them.) */
struct Runs
{
    juce::RectangleList<float> list;
    void add (int x, int y, int height)
    {
        if (y == run.getY() && height == run.getHeight() && x == run.getRight()) { run.setWidth (run.getWidth() + 1); return; }
        flush();
        run = { x, y, 1, height };
    }
    void fill (juce::Graphics& g, juce::Colour c) { flush(); g.setColour (c); g.fillRectList (list); }

private:
    void flush() { if (! run.isEmpty()) list.addWithoutMerging (run.toFloat()); run = {}; }
    juce::Rectangle<int> run;
};

/** A recorded sound, a column for every pixel: where it reaches to above and below. Drawn like a trace, filled to the middle. */
struct Column { float top = 0, bottom = 0; };
void drawWave (juce::Graphics&, int x, float middle, const std::vector<Column>&, const Trace& = {});

/** A well for something drawn with light: a wave, an envelope, a name. */
void drawWell (juce::Graphics&, juce::Rectangle<int>);
/** The faint lines behind a trace. */
void drawGrid (juce::Graphics&, juce::Rectangle<int>, int across, int down);

/** A dark cap with a white pointer in a ring of points, lit between two shares of its way round. */
void drawKnob (juce::Graphics&, juce::Rectangle<float>, float value, float from, juce::Colour lit, bool enabled = true, bool active = false);
void drawLamp (juce::Graphics&, juce::Rectangle<float>, bool on, juce::Colour);

/** A cap that slides up and down. */
void drawThumb (juce::Graphics&, juce::Rectangle<int>, juce::Colour);
} // namespace son
