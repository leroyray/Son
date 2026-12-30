#include "Pond.h"
#include "Light.h"
#include "Panel.h"
#include <array>
#include <cmath>

namespace son
{
namespace
{
constexpr int kFrameRate = 18, kSpine = 18;
constexpr float kPi = juce::MathConstants<float>::pi;
using Point = juce::Point<float>;

float chance (int x, int y, int z) noexcept { return static_cast<float> (scramble (x, y, z) & 0xffffu) / 65535.0f; }
float unit (float v) noexcept { return juce::jlimit (0.0f, 1.0f, v); }
float smooth (float from, float to, float v) noexcept { const float t = unit ((v - from) / (to - from)); return t * t * (3 - 2 * t); }
Point towards (Point p, float angle, float distance) { return { p.x + std::cos (angle) * distance, p.y + std::sin (angle) * distance }; }

struct Rgb
{
    float r = 0, g = 0, b = 0;
    Rgb operator* (float k) const noexcept { return { r * k, g * k, b * k }; }
    Rgb operator+ (Rgb o) const noexcept { return { r + o.r, g + o.g, b + o.b }; }
    [[nodiscard]] Rgb mix (Rgb o, float k) const noexcept { return { r + (o.r - r) * k, g + (o.g - g) * k, b + (o.b - b) * k }; }
};
Rgb rgb (juce::Colour c) { return { c.getFloatRed() * 255, c.getFloatGreen() * 255, c.getFloatBlue() * 255 }; }

/** A tapered line: a body, a fin or half a tail. */
struct Stroke
{
    std::array<Point, kSpine> points {};
    std::array<float, kSpine> widths {};
    int count = 0;
    void add (Point p, float w) { points[static_cast<std::size_t> (count)] = p; widths[static_cast<std::size_t> (count)] = w; ++count; }
};

/** For every character near some strokes: how far inside it is, and where along and across the stroke. */
struct Field
{
    struct Spot { float room = -1000, along = 0, side = 0; };       // room: pixels to the rim, negative outside; side: -1..1
    juce::Rectangle<int> area;                                      // in characters
    std::vector<Spot> spots;
    void begin (juce::Rectangle<int> r)
    {
        area = r;
        spots.assign (static_cast<std::size_t> (r.getWidth() * r.getHeight()), {});
    }
    [[nodiscard]] Spot& at (int x, int y) { return spots[static_cast<std::size_t> ((y - area.getY()) * area.getWidth() + x - area.getX())]; }
    void add (const Stroke& s, float margin)
    {
        const auto cell = [] (float v, int size) { return static_cast<int> (std::floor (v / static_cast<float> (size))); };
        for (int i = 0; i + 1 < s.count; ++i)
        {
            const auto k = static_cast<std::size_t> (i);
            const auto a = s.points[k], ab = s.points[k + 1] - a;
            const float reach = std::max (s.widths[k], s.widths[k + 1]) + margin, square = std::max (0.0001f, ab.x * ab.x + ab.y * ab.y);
            const int x0 = std::max (area.getX(), cell (std::min (a.x, a.x + ab.x) - reach, kCharW)), x1 = std::min (area.getRight() - 1, cell (std::max (a.x, a.x + ab.x) + reach, kCharW));
            const int y0 = std::max (area.getY(), cell (std::min (a.y, a.y + ab.y) - reach, kCharH)), y1 = std::min (area.getBottom() - 1, cell (std::max (a.y, a.y + ab.y) + reach, kCharH));
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x)
                {
                    const Point ap ((static_cast<float> (x) + 0.5f) * kCharW - a.x, (static_cast<float> (y) + 0.5f) * kCharH - a.y);
                    const float t = unit ((ap.x * ab.x + ap.y * ab.y) / square), w = s.widths[k] * (1 - t) + s.widths[k + 1] * t;
                    const float ox = ap.x - ab.x * t, oy = ap.y - ab.y * t, off = ox * ox + oy * oy;
                    auto& spot = at (x, y);
                    if (const float better = w - spot.room; better <= 0 || off >= better * better) continue;
                    const float d = std::sqrt (off);
                    spot = { w - d, (static_cast<float> (i) + t) / static_cast<float> (s.count - 1), (ab.x * ap.y - ab.y * ap.x > 0 ? d : -d) / std::max (1.0f, w) };
                }
        }
    }
};

/** How brightly a koi shines at a place on its back: u runs from nose to tail, v from side to side. */
float bodyLight (float u, float v, float seed)
{
    const float across = std::abs (v);
    const float marks = std::sin (u * 12.0f + seed * 4.0f + v * 1.2f) + 0.8f * std::sin (v * 2.7f + seed * 7.0f + u * 6.0f) + 0.4f * std::sin (u * 27.0f - v * 4.0f + seed);
    float light = 0.50f + 0.34f * smooth (0.15f, 1.1f, marks) - 0.06f * smooth (0.3f, 1.4f, -marks);
    if (across < 0.2f && u > 0.3f && u < 0.7f) light = std::max (light, 0.86f);                       // the fin on its back
    if (std::abs (u - 0.25f - 0.05f * (1 - v * v)) < 0.014f && across > 0.25f) light = 0.24f;         // gills
    if (u > 0.09f && u < 0.145f && across > 0.5f && across < 0.88f) light = 0.10f;                    // eyes
    light -= 0.26f * smooth (0.76f, 0.94f, u);
    if (across > 0.84f && u > 0.05f && u < 0.9f) light = std::min (light, 0.25f);                     // a thin rim sets it off from its fins
    return light;
}
}

struct Pond::Scene
{
    struct Fish
    {
        Point at;                                           // the middle of its body, in pixels
        float heading = 0, bend = 0, phase = 0, speed = 1, size = 1, seed = 0;
    };
    struct Glow { Rgb colour; float amount = 0; };          // the colour is already multiplied by the amount

    int width = 0, height = 0, columns = 0, lines = 0;
    double clock = 0;
    std::vector<Fish> fish;
    std::vector<float> aim, light;                          // where the light of a character is going, and where it is
    std::vector<Glow> glow, spare;
    std::vector<juce::uint8> inked;                         // drawn in the last frame, so it has to be cleaned
    juce::Image image;
    Field bodyField, finField;
    Rgb ground, faint, middle, bright;
    bool paper = false;

    [[nodiscard]] float across() const noexcept { return static_cast<float> (width); }
    [[nodiscard]] float down() const noexcept { return static_cast<float> (height); }
    [[nodiscard]] std::size_t index (int x, int y) const noexcept { return static_cast<std::size_t> (y * columns + x); }
    [[nodiscard]] float bodyLength() const { return std::max (12.0f, std::min ({ 340.0f, down() * 0.6f, across() * 0.36f })); }
    /** Pixels to the nearest edge; negative outside. */
    [[nodiscard]] float depth (Point p) const noexcept { return std::min ({ p.x, p.y, across() - p.x, down() - p.y }); }

    void setSize (int w, int h)
    {
        const float oldWidth = across(), oldHeight = down();
        width = w; height = h;
        columns = (w + kCharW - 1) / kCharW;
        lines = (h + kCharH - 1) / kCharH;
        const auto count = static_cast<std::size_t> (columns * lines);
        aim.assign (count, 0);
        light.assign (count, 0);
        glow.assign (count, {});
        spare.assign (count, {});
        image = juce::Image (juce::Image::ARGB, w, h, false, juce::SoftwareImageType());
        const auto wanted = static_cast<std::size_t> (juce::jlimit (1, 3, juce::roundToInt (0.5f + 0.7f * across() / down())));
        if (fish.size() == wanted) for (auto& f : fish) f.at = { f.at.x * across() / oldWidth, f.at.y * down() / oldHeight };
        else
        {
            fish.clear();
            for (std::size_t i = 0; i < wanted; ++i)
            {
                Fish f;
                const float n = static_cast<float> (i);
                f.at = { across() * (n + 0.5f) / static_cast<float> (wanted), down() * (i % 2 == 0 ? 0.42f : 0.6f) };
                f.heading = i % 2 == 0 ? kPi - 0.3f : 0.35f;
                f.seed = n * 2.3f + 0.7f;
                f.phase = n * 1.9f;
                f.size = 1.0f - 0.14f * static_cast<float> (i % 3);
                f.speed = 0.9f + 0.14f * static_cast<float> ((i * 2) % 3);
                fish.push_back (f);
            }
        }
        chooseColours();
    }

    void chooseColours()
    {
        const auto& t = Theme::get();
        paper = t.background.getPerceivedBrightness() > 0.5f;
        ground = paper ? rgb (t.background) : rgb (t.background) * 0.25f;
        faint = paper ? rgb (t.second) : Rgb { 92, 200, 214 };
        middle = paper ? rgb (t.accent) : Rgb { 236, 166, 206 };
        bright = paper ? rgb (t.text) : Rgb { 244, 242, 255 };
        inked.assign (light.size(), 1);
    }
    [[nodiscard]] Rgb colourOf (float v) const noexcept { return v < 0.5f ? faint.mix (middle, smooth (0.24f, 0.36f, v)) : middle.mix (bright, smooth (0.58f, 0.80f, v)); }

    void advance (double seconds)
    {
        clock += seconds;
        const auto step = static_cast<float> (seconds);
        const Point centre (across() / 2, down() / 2);
        const float length = bodyLength();
        const auto wave = [&] (double rate, float offset) { return static_cast<float> (std::sin (std::fmod (clock * rate, 2.0 * juce::MathConstants<double>::pi) + offset)); };
        for (auto& f : fish)
        {
            // They wander, turn back at the edges and keep out of each other's way.
            float turn = 0.26f * wave (0.31, f.seed * 3.1f) + 0.16f * wave (0.83, f.seed * 5.7f);
            const auto steer = [&] (Point to, float strength)
            {
                const float wanted = std::atan2 (to.y - f.at.y, to.x - f.at.x);
                turn += strength * std::sin (wanted - f.heading) + (std::cos (wanted - f.heading) < -0.95f ? strength * 0.3f : 0.0f);
            };
            // All follow the same slow round, as far from each other as they can.
            const float share = 2 * kPi * static_cast<float> (&f - fish.data()) / static_cast<float> (fish.size());
            steer ({ centre.x * (1 + 0.62f * wave (0.071, share)), centre.y * (1 + 0.40f * wave (0.071, share + kPi / 2)) }, 0.6f);
            const float room = length * 0.4f, ahead = std::min (depth (f.at), depth (towards (f.at, f.heading, length * 0.5f)));
            if (ahead < room) steer ({ centre.x + (f.at.x - centre.x) * 0.5f, centre.y }, 0.3f + 0.9f * unit (1 - ahead / room));
            for (auto& other : fish)
                if (const float gap = other.at.getDistanceFrom (f.at); &other != &f && gap < length * 1.3f) steer (f.at * 2.0f - other.at, 1.3f * (1 - gap / (length * 1.3f)));
            f.bend += (turn - f.bend) * std::min (1.0f, step * 2.0f);
            f.heading = std::remainder (f.heading + f.bend * step, 2 * kPi);
            const float pace = f.speed * (0.13f + 0.04f * wave (0.5, f.seed));         // lengths a second
            f.phase = std::fmod (f.phase + step * (1.3f + pace * 8.0f), 20 * kPi);
            f.at = towards (f.at, f.heading, pace * length * step);
        }
    }

    // ---- Drawing ---------------------------------------------------------

    void shine (int x, int y, float value, bool covers)
    {
        if (x < 0 || y < 0 || x >= columns || y >= lines) return;
        auto& v = aim[index (x, y)];
        v = covers ? value : std::max (v, value);
    }

    void drawFish (const Fish& f)
    {
        const float length = bodyLength() * f.size;

        // The body follows its nose; the wave grows towards the tail.
        Stroke body;
        std::array<float, kSpine> angles {};
        auto p = towards (f.at, f.heading, length * 0.42f);
        for (int i = 0; i < kSpine; ++i)
        {
            const float u = static_cast<float> (i) / static_cast<float> (kSpine - 1);
            const float back = f.heading + kPi - f.bend * u * 1.5f + 0.45f * u * u * std::sin (f.phase * 2.0f - u * 4.0f);
            angles[static_cast<std::size_t> (i)] = back;
            // A blunt head, a deep body, slim before the tail.
            const float w = u < 0.36f ? 0.092f + 0.073f * std::sin (u / 0.36f * kPi / 2) : 0.165f - 0.127f * std::pow ((u - 0.36f) / 0.64f, 1.15f);
            body.add (p, length * w);
            p = towards (p, back, length / static_cast<float> (kSpine - 1));
        }
        const float reach = length * 1.2f + 12;
        const juce::Rectangle<int> area (static_cast<int> (std::floor ((f.at.x - reach) / kCharW)), static_cast<int> (std::floor ((f.at.y - reach) / kCharH)),
                                         static_cast<int> (reach * 2) / kCharW + 1, static_cast<int> (reach * 2) / kCharH + 1);
        const auto each = [&] (Field& field, auto&& fn)
        {
            for (int y = std::max (0, area.getY()); y < std::min (lines, area.getBottom()); ++y)
                for (int x = std::max (0, area.getX()); x < std::min (columns, area.getRight()); ++x)
                    if (const auto s = field.at (x, y); s.room > -3) fn (x, y, s);
        };

        finField.begin (area);
        const auto fin = [&] (float u, float side, float angle, float size, float spread, float curl)
        {
            const auto i = static_cast<std::size_t> (juce::roundToInt (u * static_cast<float> (kSpine - 1)));
            Stroke s;
            float a = angles[i] - side * angle;
            auto q = towards (body.points[i], angles[i] - side * kPi / 2, body.widths[i] * 0.7f);
            for (int k = 0; k < 7; ++k)
            {
                const float v = static_cast<float> (k) / 6.0f;
                s.add (q, length * spread * (0.45f + 0.55f * std::sin (std::min (1.0f, v * 1.1f) * kPi * 0.88f)));
                q = towards (q, a, length * size / 6.0f);
                a += side * curl / 6.0f;
            }
            finField.add (s, 3);
        };
        const float paddle = 0.24f * std::sin (f.phase * 1.3f);
        fin (0.27f, 1, 1.15f + paddle, 0.36f, 0.056f, 0.75f);
        fin (0.27f, -1, 1.15f - paddle, 0.36f, 0.056f, 0.75f);
        fin (0.62f, 1, 0.85f - paddle * 0.7f, 0.19f, 0.036f, 0.4f);
        fin (0.62f, -1, 0.85f + paddle * 0.7f, 0.19f, 0.036f, 0.4f);
        const auto thin = [&] (int x, int y, const Field::Spot& s)
        {
            const float rays = 0.09f * std::cos (s.side * 8.0f), edge = unit (s.room / 5.0f + 0.5f);
            shine (x, y, (0.56f - 0.32f * s.along * s.along + rays) * (0.35f + 0.65f * edge) + 0.10f * (chance (x, y, 31) - 0.5f), false);
        };
        each (finField, thin);

        // Two long lobes and a short veil between them; they lag behind the body.
        finField.begin (area);
        for (const float side : { 1.0f, -1.0f, 0.0f })
        {
            Stroke s;
            float a = angles[kSpine - 1] + side * 0.62f;
            auto q = body.points[kSpine - 2];
            for (int j = 0; j < 9; ++j)
            {
                const float v = static_cast<float> (j) / 8.0f;
                s.add (q, length * (side == 0.0f ? 0.03f + 0.03f * v : 0.022f + 0.052f * std::sin (std::min (1.0f, v * 1.05f) * kPi * 0.92f)));
                q = towards (q, a, length * (side == 0.0f ? 0.22f : 0.5f) / 8.0f);
                a += 0.12f * std::sin (f.phase * 2.0f - 4.4f - v * 3.2f) - side * 0.06f - f.bend * 0.06f;
            }
            finField.add (s, 3);
        }
        each (finField, thin);

        bodyField.begin (area);
        bodyField.add (body, 3);
        each (bodyField, [&] (int x, int y, const Field::Spot& s)
        {
            const float edge = unit (s.room / 6.0f + 0.5f);
            const float value = bodyLight (s.along, s.side, f.seed) + 0.20f * (chance (x, y, 32) - 0.5f);
            shine (x, y, std::max (0.08f, value * (0.3f + 0.7f * edge)), edge > 0.45f);
        });
    }

    /** With no time passed everything is where it should be at once; otherwise light lingers behind the koi. */
    void draw (bool koi, float seconds)
    {
        if (columns <= 0 || lines <= 0) return;
        // Nothing but the dark, and here and there a speck that comes and goes.
        for (int y = 0; y < lines; ++y)
            for (int x = 0; x < columns; ++x)
            {
                float speck = 0;
                if (scramble (x, y, 5) % 140 == 0)
                    speck = 0.13f * std::max (0.0f, static_cast<float> (std::sin (std::fmod (clock * (0.15 + 0.2 * chance (x, y, 6)), 2.0 * juce::MathConstants<double>::pi) + 6.3 * chance (x, y, 7))));
                aim[index (x, y)] = speck;
            }
        if (koi) for (auto& f : fish) drawFish (f);
        const float gain = seconds > 0 ? 1 - std::exp (-seconds * 16) : 1.0f, fade = seconds > 0 ? std::exp (-seconds * 3.6f) : 0.0f;
        for (std::size_t i = 0; i < light.size(); ++i)
            light[i] = aim[i] > 0.14f ? light[i] + (aim[i] - light[i]) * gain : std::max (aim[i], std::min (0.21f, light[i]) * fade - (seconds > 0 ? 0.004f : 0.0f));      // only thin characters stay behind
        spreadGlow();
        develop();
    }

    /** Blurs what the characters shine with, twice in each direction. */
    void spreadGlow()
    {
        for (std::size_t i = 0; i < light.size(); ++i)
        {
            const float amount = light[i] < 0.22f ? 0.0f : std::min (1.0f, 1.25f * light[i] * light[i]);
            glow[i] = { colourOf (light[i]) * amount, amount };
        }
        const auto blur = [] (const Glow* from, Glow* to, int count, int stride, int radius)
        {
            Glow sum;
            const float share = 1.0f / static_cast<float> (radius * 2 + 1);
            const auto add = [&] (int k, float sign) { if (k >= 0 && k < count) { const auto& g = from[k * stride]; sum.colour = sum.colour + g.colour * sign; sum.amount += g.amount * sign; } };
            for (int k = 0; k < radius; ++k) add (k, 1);
            for (int k = 0; k < count; ++k)
            {
                add (k + radius, 1);
                to[k * stride] = { sum.colour * share, sum.amount * share };
                add (k - radius, -1);
            }
        };
        for (int pass = 0; pass < 2; ++pass)
        {
            for (int y = 0; y < lines; ++y) blur (glow.data() + y * columns, spare.data() + y * columns, columns, 1, 3);
            for (int x = 0; x < columns; ++x) blur (spare.data() + x, glow.data() + x, lines, columns, 2);
        }
    }

    /** Turns light into characters on their glow. Places that were dark and stay dark are left alone. */
    void develop()
    {
        const juce::Image::BitmapData pixels (image, juce::Image::BitmapData::readWrite);
        const auto corner = [&] (int x, int y)              // between four characters
        {
            Glow g;
            for (int j = y - 1; j <= y; ++j) for (int i = x - 1; i <= x; ++i)
            {
                const auto& n = glow[index (juce::jlimit (0, columns - 1, i), juce::jlimit (0, lines - 1, j))];
                g.colour = g.colour + n.colour * 0.25f;
                g.amount += n.amount * 0.25f;
            }
            return g;
        };
        const auto pack = [] (Rgb c) { const auto b = [] (float v) { return static_cast<juce::uint8> (juce::jlimit (0.0f, 255.0f, v)); }; return juce::PixelARGB (255, b (c.r), b (c.g), b (c.b)); };
        const auto empty = pack (ground);
        const float strength = paper ? 0.30f : 0.80f;
        for (int line = 0; line < lines; ++line)
            for (int column = 0; column < columns; ++column)
            {
                const auto i = index (column, line);
                const float value = light[i];
                const std::array<Glow, 4> g { corner (column, line), corner (column + 1, line), corner (column, line + 1), corner (column + 1, line + 1) };
                const bool lit = value > 0.04f, glows = std::max ({ g[0].amount, g[1].amount, g[2].amount, g[3].amount }) > 0.004f;
                if (! lit && ! glows && inked[i] == 0) continue;
                inked[i] = lit || glows ? 1 : 0;

                const int left = column * kCharW, top = line * kCharH, wide = std::min (kCharW, width - left), high = std::min (kCharH, height - top);
                std::array<Rgb, 4> tint;
                for (std::size_t k = 0; k < 4; ++k) tint[k] = ground * (1 - g[k].amount * strength) + g[k].colour * strength;
                // Every character changes now and then, each at its own moment.
                const auto turn = static_cast<int> (std::fmod (clock * 0.9 + chance (column, line, 8), 1.0e6));
                const auto& shape = kGlyphs[glyphFor (value, scramble (column, line, turn))];
                const Rgb ink = colourOf (value);
                const float strong = unit (0.22f + value * 1.7f);
                for (int y = 0; y < high; ++y)
                {
                    auto* out = reinterpret_cast<juce::PixelARGB*> (pixels.getPixelPointer (left, top + y));
                    const float fy = (static_cast<float> (y) + 0.5f) / kCharH;
                    const Rgb from = tint[0].mix (tint[2], fy), step = (tint[1].mix (tint[3], fy) + from * -1.0f) * (1.0f / kCharW);
                    const int row = lit && y >= 1 && y <= 7 ? shape[static_cast<std::size_t> (y - 1)] : 0;
                    for (int x = 0; x < wide; ++x)
                    {
                        const Rgb behind = from + step * (static_cast<float> (x) + 0.5f);
                        out[x] = ! glows && row == 0 ? empty : pack (x < 5 && ((row >> (4 - x)) & 1) != 0 ? behind.mix (ink, strong) : behind);
                    }
                }
            }
    }
};

Pond::Pond() : scene (std::make_unique<Scene>())
{
    setOpaque (true);
    setInterceptsMouseClicks (false, false);
    setAccessible (false);
}
Pond::~Pond() = default;

void Pond::setSwimming (bool now) { on = now; scene->draw (on, 0); wake(); repaint(); }

void Pond::wake()
{
    if (on && isShowing()) { if (! isTimerRunning()) startTimerHz (kFrameRate); }
    else stopTimer();
}

void Pond::resized()
{
    if (getWidth() <= 0 || getHeight() <= 0) return;
    scene->setSize (getWidth(), getHeight());
    scene->draw (on, 0);
}

void Pond::lookAndFeelChanged()
{
    if (scene->columns > 0) { scene->chooseColours(); scene->draw (on, 0); }
    repaint();
}

void Pond::timerCallback()
{
    if (! isShowing()) { stopTimer(); return; }
    advance (1.0 / kFrameRate);
}

void Pond::advance (double seconds)
{
    if (scene->columns <= 0) return;
    scene->advance (seconds);
    scene->draw (on, static_cast<float> (seconds));
    repaintSeen();
}

/** Windows in front of the playlist would be painted again along with the koi behind them, so leaves them out. */
void Pond::repaintSeen()
{
    juce::RectangleList<int> seen (getLocalBounds());
    const juce::Component* c = this;
    for (auto* parent = getParentComponent(); parent != nullptr; c = parent, parent = parent->getParentComponent())
        for (int i = parent->getIndexOfChildComponent (c) + 1; i < parent->getNumChildComponents(); ++i)
            if (auto* other = parent->getChildComponent (i); other->isVisible() && (other->isOpaque() || dynamic_cast<Panel*> (other) != nullptr))
                seen.subtract (getLocalArea (parent, other->getBounds()));
    for (auto& r : seen) repaint (r);
}

void Pond::paint (juce::Graphics& g)
{
    if (scene->image.isValid()) g.drawImageAt (scene->image, 0, 0); else g.fillAll (Theme::get().background);
}
} // namespace son
