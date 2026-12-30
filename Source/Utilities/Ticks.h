#pragma once
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

namespace son
{
inline constexpr int kMaxSegment = 64;  // longest run of samples rendered in one go
inline constexpr float kAutomationGlide = 0.0015f;   // seconds; just enough to keep a jump from clicking
using Tick = std::int64_t;
inline constexpr Tick kPPQ = 960;          // ticks per quarter note
inline constexpr Tick kStepTicks = kPPQ / 4; // one step is a sixteenth

struct TimeSignature
{
    int numerator = 4, denominator = 4;
    [[nodiscard]] Tick beatTicks() const noexcept { return kPPQ * 4 / denominator; }
    [[nodiscard]] Tick barTicks() const noexcept { return beatTicks() * numerator; }
    bool operator== (const TimeSignature&) const = default;
};

[[nodiscard]] inline double ticksPerSample (double bpm, double sampleRate) noexcept
{
    return bpm * static_cast<double> (kPPQ) / (60.0 * sampleRate);
}
[[nodiscard]] inline double ticksToSeconds (double ticks, double bpm) noexcept { return ticks * 60.0 / (bpm * static_cast<double> (kPPQ)); }
[[nodiscard]] inline double secondsToTicks (double secs, double bpm) noexcept { return secs * bpm * static_cast<double> (kPPQ) / 60.0; }

[[nodiscard]] inline Tick floorTo (Tick t, Tick grid) noexcept
{
    if (grid <= 1) return t;
    const Tick r = ((t % grid) + grid) % grid;
    return t - r;
}
[[nodiscard]] inline Tick ceilTo (Tick t, Tick grid) noexcept { return grid <= 1 ? t : floorTo (t + grid - 1, grid); }
[[nodiscard]] inline Tick roundTo (Tick t, Tick grid) noexcept { return grid <= 1 ? t : floorTo (t + grid / 2, grid); }

/** Where playback is, for effects and plugins that follow the song. */
struct PlayInfo
{
    double bpm = 120.0, ticks = 0;
    std::int64_t samples = 0;
    bool playing = false, recording = false, looping = false;
    TimeSignature timeSignature;
    Tick loopStart = 0, loopEnd = 0;
};

struct BarBeatTick { int bar, beat, tick; };   // bar and beat count from 1

[[nodiscard]] inline BarBeatTick toBarBeatTick (Tick t, TimeSignature sig) noexcept
{
    const Tick bar = floorTo (t, sig.barTicks()) / sig.barTicks();
    const Tick inBar = t - bar * sig.barTicks();
    return { static_cast<int> (bar) + 1, static_cast<int> (inBar / sig.beatTicks()) + 1, static_cast<int> (inBar % sig.beatTicks()) };
}
[[nodiscard]] inline std::string formatPosition (Tick t, TimeSignature sig)
{
    const auto p = toBarBeatTick (t, sig);
    char buffer[48];
    std::snprintf (buffer, sizeof buffer, "%03d:%d:%03d", p.bar, p.beat, p.tick);
    return buffer;
}
} // namespace son
