#pragma once
#include "../Utilities/Ticks.h"
#include <compare>
#include <vector>

/*  Automation curves: plain data and the maths the audio thread, the drawing and the tests share. */
namespace son
{
/** One parameter of a channel, mixer track or effect. Their ids never clash; 0 is the master. */
struct AutomationTarget
{
    std::uint32_t owner = 0;
    std::string param;              // the key files use: "volume", "send:12", "cutoff", "plugin:<the plugin's own id>"
    auto operator<=> (const AutomationTarget&) const = default;
};

/** `value` is where the control stands between its ends, 0 to 1, so sweeps feel the way the slider does. */
struct AutomationPoint
{
    Tick at = 0;
    float value = 0;
    float bend = 0;                 // of the line to the next point: 0 = straight, -1 = changes early, 1 = changes late
    bool hold = false;              // keeps the value and jumps at the next point
    bool operator== (const AutomationPoint&) const = default;
};
using AutomationPoints = std::vector<AutomationPoint>;

struct AutomationCurve
{
    AutomationTarget target;
    std::string name;               // what the target was called, for when it is missing
    int colour = 1;
    Tick loop = 0;                  // starts again after this long; 0 = never
    AutomationPoints points;        // sorted, never empty in a clip
    bool operator== (const AutomationCurve&) const = default;
};

/** Halfway through a line it has covered 1 / (1 + e^(bend * kBendRange / 2)) of the way. */
inline constexpr double kBendRange = 12.0;
[[nodiscard]] double bentLine (double progress, float bend) noexcept;
[[nodiscard]] float curveValue (const AutomationCurve&, double at) noexcept;
/** Where the value jumps within one pass. */
[[nodiscard]] std::vector<Tick> curveJumps (const AutomationCurve&);

// Editing. Positions stay sorted; a point never passes its neighbours.
std::size_t addPoint (AutomationPoints&, Tick at, float value);
void movePoint (AutomationPoints&, std::size_t index, Tick at, float value);
void removePoint (AutomationPoints&, std::size_t index);                // the last one stays
/** Bends the line after a point so that its middle lies at `value`. */
void bendThrough (AutomationPoints&, std::size_t index, float value);
/** Part of a freehand line: replaces what lies between the two positions. */
void drawLine (AutomationPoints&, Tick from, float fromValue, Tick to, float toValue);
/** Drops points that a straight line passes within `tolerance` of. */
void simplify (AutomationPoints&, Tick from, Tick to, float tolerance);
} // namespace son
