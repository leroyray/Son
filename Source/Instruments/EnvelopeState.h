#pragma once
#include "../Project/Model.h"

namespace son
{
inline constexpr float kSilence = 1.0e-4f;

struct EnvelopeCoefficients
{
    float attackStep, decay, sustain, release, fastRelease;
    int delay, hold;                          // samples
    EnvelopeCoefficients (const Envelope&, double sampleRate) noexcept;
};

class EnvelopeState
{
public:
    void start() noexcept { stage = Stage::delay; waited = 0; }
    /** What is left after the note starts at `most` at the loudest, and fades from there. */
    void release (bool fast, float most = 1.0f) noexcept
    {
        if (stage != Stage::idle) stage = fast || stage == Stage::fast ? Stage::fast : Stage::release;
        tail = std::min (level, most);
    }
    float next (const EnvelopeCoefficients&) noexcept;
    [[nodiscard]] bool active() const noexcept { return stage != Stage::idle; }
    [[nodiscard]] bool waiting() const noexcept { return stage == Stage::delay; }
    [[nodiscard]] bool releasing() const noexcept { return stage == Stage::release || stage == Stage::fast; }
    [[nodiscard]] bool fading() const noexcept { return stage == Stage::fast; }
    [[nodiscard]] float value() const noexcept { return level; }
    /** 0 = silent, then delay, attack, hold, decay and sustain, release, cut off. */
    [[nodiscard]] int phase() const noexcept { return static_cast<int> (stage); }

private:
    enum class Stage { idle, delay, attack, hold, decay, release, fast };
    Stage stage = Stage::idle;
    float level = 0.0f, tail = 0.0f;
    int waited = 0;
};

inline float EnvelopeState::next (const EnvelopeCoefficients& c) noexcept
{
    switch (stage)
    {
        case Stage::idle: return 0.0f;
        case Stage::delay:
            if (waited++ < c.delay) return level;
            stage = Stage::attack;
            [[fallthrough]];
        case Stage::attack:
            level += c.attackStep;
            if (level >= 1.0f) { level = 1.0f; waited = 0; stage = c.hold > 0 ? Stage::hold : Stage::decay; }
            break;
        case Stage::hold:
            if (++waited >= c.hold) stage = Stage::decay;
            break;
        case Stage::decay:
            level = c.sustain + (level - c.sustain) * c.decay;
            if (c.sustain < kSilence && level < kSilence) { level = 0; stage = Stage::idle; }
            break;
        case Stage::release:
        {
            const float above = level - tail;
            tail *= c.release;
            level = tail + above * std::min (c.release, c.fastRelease);
            if (level < kSilence) { level = 0; stage = Stage::idle; }
            break;
        }
        case Stage::fast:
            level *= c.fastRelease;
            if (level < kSilence) { level = 0; stage = Stage::idle; }
            break;
    }
    return level;
}
} // namespace son
