#pragma once
#include "../Utilities/Ticks.h"
#include "EffectInfo.h"
#include <atomic>
#include <memory>

namespace son
{
inline constexpr int kLimiterLookahead = 64;    // samples, at any rate
inline constexpr double kMaxDelaySeconds = 6.1; // half a note at 20 BPM

/** Parameters across one segment. They glide from `from` to `to`, so nothing steps audibly. */
struct GlidingValues
{
    EffectValues from {}, to {};
    float operator[] (int i) const noexcept { return to[static_cast<std::size_t> (i)]; }
    [[nodiscard]] int choice (int i) const noexcept { return static_cast<int> ((*this)[i] + 0.5f); }
    [[nodiscard]] float at (int i, int sample, int count) const noexcept
    {
        const auto k = static_cast<std::size_t> (i);
        return from[k] + (to[k] - from[k]) * static_cast<float> (sample + 1) / static_cast<float> (count);
    }
};

/** One effect's signal processing, fully wet. Everything is allocated on construction;
    process() is safe on the audio thread. */
class EffectProcessor
{
public:
    virtual ~EffectProcessor() = default;
    /** Processes up to kMaxSegment samples in place. The key is what a sidechain listens to. */
    virtual void process (const GlidingValues&, const PlayInfo&, const float* keyLeft, const float* keyRight, float* left, float* right, int n) noexcept = 0;
    [[nodiscard]] virtual int latency() const noexcept { return 0; }
    std::atomic<float> reduction { 0 };         // dB of gain taken away, for the display
};

[[nodiscard]] std::unique_ptr<EffectProcessor> makeEffect (EffectType, double sampleRate);
/** The time between two echoes of a delay with these settings. */
[[nodiscard]] double delaySeconds (const EffectValues&, double bpm) noexcept;
/** Where a level comes out of a distortion, saturation or soft clipper. For a compressor or limiter both are in dB, at rest. */
[[nodiscard]] float transferCurve (EffectType, const EffectValues&, float in) noexcept;
/** What an equalizer with these settings does to one frequency. */
[[nodiscard]] float equalizerGainDb (const EffectValues&, double hz, double sampleRate) noexcept;
} // namespace son
