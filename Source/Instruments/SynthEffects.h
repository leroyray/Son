#pragma once
#include "../Mixer/Effects.h"
#include "SynthModel.h"

namespace son
{
/** Doubles the sample rate, and halves it again: two chains of all-passes that cancel each other above
    half the lower rate. Both ways take no lookahead. */
class HalfBand
{
public:
    /** Two samples at the high rate for one at the low rate. */
    float down (float first, float second) noexcept { return 0.5f * (pass (a, kA, second) + pass (b, kB, first)); }
    std::pair<float, float> up (float x) noexcept { return { pass (a, kA, x), pass (b, kB, x) }; }

private:
    static constexpr std::array<float, 6> kA { 0.036681502f, 0.274631759f, 0.561098970f, 0.769741834f, 0.892260818f, 0.962094548f },
                                          kB { 0.136547625f, 0.423138617f, 0.677540050f, 0.839889625f, 0.931541960f, 0.987816371f };
    struct Chain { std::array<float, 6> in {}, out {}; };
    static float pass (Chain& c, const std::array<float, 6>& k, float x) noexcept
    {
        for (std::size_t i = 0; i < k.size(); ++i)
        {
            const float y = c.in[i] + k[i] * (x - c.out[i]);
            c.in[i] = x;
            c.out[i] = y;
            x = y;
        }
        return x;
    }
    Chain a, b;
};

/** One of the modules in the synth's rack: its own ones, and the mixer's effects for the rest. */
[[nodiscard]] std::unique_ptr<EffectProcessor> makeSynthEffect (Fx, double sampleRate);
/** The distortion's curve, for drawing. */
[[nodiscard]] float driveCurve (int type, float amount, float in) noexcept;
} // namespace son
