#include "Icons.h"

namespace son
{
namespace
{
/** Lines are stroked, solids are filled. */
struct Shape
{
    juce::Path lines, solids;
    void line (std::initializer_list<juce::Point<float>> points, bool closed = false)
    {
        bool first = true;
        for (auto p : points) { first ? lines.startNewSubPath (p) : lines.lineTo (p); first = false; }
        if (closed) lines.closeSubPath();
    }
    void box (float x, float y, float w, float h) { lines.addRoundedRectangle (x, y, w, h, 1.2f); }
    void solid (float x, float y, float w, float h) { solids.addRectangle (x, y, w, h); }
    void arc (float cx, float cy, float r, float from, float to) { lines.addCentredArc (cx, cy, r, r, 0, from, to, true); }
};

Shape shapeOf (Icon icon)
{
    constexpr float pi = juce::MathConstants<float>::pi;
    Shape s;
    switch (icon)
    {
        case Icon::none: break;
        case Icon::play: s.solids.addTriangle (7, 4.5f, 7, 19.5f, 19.5f, 12); break;
        case Icon::pause: s.solid (6.5f, 5, 4, 14); s.solid (13.5f, 5, 4, 14); break;
        case Icon::stop: s.solid (6, 6, 12, 12); break;
        case Icon::record: s.solids.addEllipse (5.5f, 5.5f, 13, 13); break;
        case Icon::metronome: s.line ({ { 8.5f, 3.5f }, { 15.5f, 3.5f }, { 19, 20 }, { 5, 20 } }, true); s.line ({ { 12, 16 }, { 19.5f, 6 } }); s.line ({ { 6, 15.5f }, { 18, 15.5f } }); break;
        case Icon::countIn: for (int i = 0; i < 4; ++i) s.solid (4.0f + 4.5f * static_cast<float> (i), 17.0f - 3.0f * static_cast<float> (i), 2.6f, 3.0f + 3.0f * static_cast<float> (i)); break;
        case Icon::loop: s.line ({ { 7, 7 }, { 17, 7 } }); s.arc (17, 12, 5, 0, pi); s.line ({ { 17, 17 }, { 7, 17 } }); s.arc (7, 12, 5, pi, pi * 1.7f); s.solids.addTriangle (12.5f, 13.4f, 12.5f, 20.6f, 7.5f, 17); break;
        case Icon::keys: s.box (3, 6, 18, 12); for (float x : { 6.0f, 9.6f, 13.2f, 16.8f }) s.solid (x, 8.5f, 1.8f, 1.8f); s.solid (7, 13.4f, 10, 1.8f); break;
        case Icon::undo: s.line ({ { 6, 9 }, { 14, 9 } }); s.arc (14, 13.5f, 4.5f, 0, pi); s.line ({ { 14, 18 }, { 8, 18 } }); s.solids.addTriangle (8, 4.6f, 8, 13.4f, 2.8f, 9); break;
        case Icon::redo: s.line ({ { 18, 9 }, { 10, 9 } }); s.arc (10, 13.5f, 4.5f, 0, -pi); s.line ({ { 10, 18 }, { 16, 18 } }); s.solids.addTriangle (16, 4.6f, 16, 13.4f, 21.2f, 9); break;
        case Icon::save: s.line ({ { 4, 4 }, { 17, 4 }, { 20, 7 }, { 20, 20 }, { 4, 20 } }, true); s.box (8, 13, 8, 7); s.solid (8, 4, 7, 5); break;
        case Icon::bounce: s.line ({ { 4, 14 }, { 4, 20 }, { 20, 20 }, { 20, 14 } }); s.line ({ { 12, 3 }, { 12, 11 } }); s.solids.addTriangle (7.5f, 10, 16.5f, 10, 12, 16); break;
        case Icon::help: s.arc (12, 8.8f, 4.3f, -pi * 0.55f, pi * 0.75f); s.line ({ { 13.8f, 12.6f }, { 12, 14.4f }, { 12, 16 } }); s.solids.addEllipse (10.8f, 18.2f, 2.5f, 2.5f); break;
        case Icon::playlist: s.box (3, 4, 18, 16); s.solid (5.5f, 7, 7, 2.6f); s.solid (10, 11, 8.5f, 2.6f); s.solid (5.5f, 15, 5, 2.6f); break;
        case Icon::pianoRoll: s.line ({ { 4, 4 }, { 4, 20 } }); s.solid (7, 15, 5, 3); s.solid (11, 10.5f, 5, 3); s.solid (15.5f, 6, 5, 3); break;
        case Icon::rack: for (float y : { 4.5f, 10.4f, 16.3f }) { s.solids.addEllipse (3, y, 3.2f, 3.2f); for (float x : { 8.5f, 12.8f, 17.1f }) s.solid (x, y, 3, 3.2f); } break;
        case Icon::mixer: for (float x : { 6.0f, 12.0f, 18.0f }) s.line ({ { x, 4 }, { x, 20 } }); s.solid (3.8f, 13, 4.4f, 3.4f); s.solid (9.8f, 6.5f, 4.4f, 3.4f); s.solid (15.8f, 10.5f, 4.4f, 3.4f); break;
        case Icon::browser: s.line ({ { 5, 4 }, { 5, 18 }, { 10, 18 } }); s.line ({ { 5, 10.5f }, { 10, 10.5f } }); s.solid (3, 3, 7, 3); s.solid (11, 9, 9, 3); s.solid (11, 16.5f, 9, 3); break;
        case Icon::sampler: s.box (3, 4, 18, 16); s.line ({ { 5.5f, 12 }, { 8, 8 }, { 10.5f, 16 }, { 13, 7 }, { 15.5f, 15 }, { 18.5f, 12 } }); break;
        case Icon::plugin: s.line ({ { 9, 3 }, { 9, 8 } }); s.line ({ { 15, 3 }, { 15, 8 } }); s.box (6, 8, 12, 6.5f); s.line ({ { 12, 14.5f }, { 12, 21 } }); break;
        case Icon::plus: s.solid (11, 5, 2, 14); s.solid (5, 11, 14, 2); break;
        case Icon::left: s.solids.addTriangle (16, 5, 16, 19, 7, 12); break;
        case Icon::right: s.solids.addTriangle (8, 5, 8, 19, 17, 12); break;
        case Icon::down: s.solids.addTriangle (5, 8, 19, 8, 12, 17); break;
        case Icon::close: s.line ({ { 6, 6 }, { 18, 18 } }); s.line ({ { 18, 6 }, { 6, 18 } }); break;
        case Icon::maximise: s.box (5, 5, 14, 14); s.solid (5, 5, 14, 3); break;
        case Icon::folder: s.line ({ { 3, 6 }, { 10, 6 }, { 12, 8.5f }, { 21, 8.5f }, { 21, 19 }, { 3, 19 } }, true); break;
        case Icon::file: s.line ({ { 6, 3 }, { 14, 3 }, { 18, 7 }, { 18, 21 }, { 6, 21 } }, true); break;
        case Icon::sound: { int i = 0; for (float h : { 5.0f, 12.0f, 17.0f, 9.0f, 14.0f, 6.0f }) s.solid (3.5f + 3.0f * static_cast<float> (i++), 12 - h / 2, 1.7f, h); break; }
        case Icon::pattern: s.box (3, 6, 18, 12); s.solid (6, 9, 3, 6); s.solid (11, 9, 3, 2.6f); s.solid (15.5f, 12.4f, 3, 2.6f); break;
        case Icon::star: s.solids.addStar ({ 12, 12.5f }, 5, 4.2f, 9.2f); break;
        case Icon::search: s.lines.addEllipse (4, 4, 11, 11); s.line ({ { 13.5f, 13.5f }, { 20, 20 } }); break;
        case Icon::speaker: s.solids.addQuadrilateral (4, 9, 8, 9, 8, 15, 4, 15); s.solids.addTriangle (7, 12, 13, 5, 13, 19); s.arc (12.5f, 12, 4.5f, pi * 0.2f, pi * 0.8f); s.arc (12.5f, 12, 8, pi * 0.2f, pi * 0.8f); break;
        case Icon::refresh: s.arc (12, 12, 7, pi * 0.3f, pi * 1.85f); s.solids.addTriangle (9, 1.8f, 9, 9.2f, 14.8f, 5.4f); break;
        case Icon::wave: s.line ({ { 3, 12 }, { 6, 6 }, { 10, 18 }, { 14, 4 }, { 18, 17 }, { 21, 12 } }); break;
        case Icon::envelope: s.line ({ { 3, 20 }, { 7, 5 }, { 11, 11 }, { 16, 11 }, { 21, 20 } }); for (auto p : { juce::Point<float> { 7, 5 }, { 11, 11 }, { 16, 11 } }) s.solids.addEllipse (p.x - 1.8f, p.y - 1.8f, 3.6f, 3.6f); break;
        case Icon::drive: s.box (3, 7, 18, 10); s.solids.addEllipse (15.5f, 11.5f, 2.6f, 2.6f); s.line ({ { 6, 12.5f }, { 11, 12.5f } }); break;
        case Icon::midi: s.box (3, 5, 18, 14); s.solid (7.6f, 5, 2.4f, 8); s.solid (13.6f, 5, 2.4f, 8); break;
    }
    return s;
}
}

void drawIcon (juce::Graphics& g, Icon icon, juce::Rectangle<int> area, juce::Colour colour)
{
    static std::map<Icon, Shape> shapes;                        // message thread only
    auto it = shapes.find (icon);
    if (it == shapes.end()) it = shapes.emplace (icon, shapeOf (icon)).first;
    const float size = static_cast<float> (std::min (area.getWidth(), area.getHeight()));
    const auto to = juce::AffineTransform::scale (size / 24.0f).translated (static_cast<float> (area.getX()) + (static_cast<float> (area.getWidth()) - size) / 2,
                                                                          static_cast<float> (area.getY()) + (static_cast<float> (area.getHeight()) - size) / 2);
    g.setColour (colour);
    g.fillPath (it->second.solids, to);
    g.strokePath (it->second.lines, juce::PathStrokeType (1.7f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded), to);
}
} // namespace son
