#include "SynthEffects.h"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace son
{
namespace
{
constexpr double kTau = 2.0 * std::numbers::pi;
float gainOf (float db) noexcept { return std::pow (10.0f, db * 0.05f); }

class DelayLine
{
public:
    explicit DelayLine (double samples)
    {
        std::size_t size = 16;
        while (static_cast<double> (size) < samples + 8) size *= 2;
        data.resize (size);
    }
    void push (float v) noexcept { data[write++ & (data.size() - 1)] = v; }
    [[nodiscard]] float read (float delay) const noexcept
    {
        delay = std::clamp (delay, 1.0f, static_cast<float> (data.size() - 4));
        const auto i = static_cast<std::size_t> (delay);
        const float f = delay - static_cast<float> (i);
        return data[(write - i) & (data.size() - 1)] * (1 - f) + data[(write - i - 1) & (data.size() - 1)] * f;
    }

private:
    std::vector<float> data;
    std::size_t write = 0;
};

/** Many slightly detuned copies, and four short echoes that swap sides. */
class Hyper final : public EffectProcessor
{
public:
    explicit Hyper (double r) : rate (r), left (r * 0.05), right (r * 0.05), wide (r * 0.05) {}
    void process (const GlidingValues& v, const PlayInfo&, const float*, const float*, float* l, float* r, int n) noexcept override
    {
        const int voices = v.choice (hyper::voices) + 1;
        const float norm = 1.0f / std::sqrt (static_cast<float> (voices));
        for (int i = 0; i < n; ++i)
        {
            // Each copy reads through a moving window: two heads half a window apart, each silent while it jumps.
            const float detune = v.at (hyper::detune, i, n), speed = v.at (hyper::rate, i, n);
            const double window = rate * 0.030, base = (0.0004 + 0.011 * static_cast<double> (detune) * detune) * (0.25 + 1.5 * static_cast<double> (speed));
            left.push (l[i]);
            right.push (r[i]);
            float outLeft = 0, outRight = 0;
            for (int k = 0; k < voices; ++k)
            {
                const auto at = static_cast<std::size_t> (k);
                const double way = (k % 2 == 0 ? 1.0 : -1.0) * (0.55 + 0.45 * (k / 2) / 3.0);
                phases[at] += way * base * 2 / window;
                phases[at] -= std::floor (phases[at]);
                const float p = static_cast<float> (phases[at]), q = p < 0.5f ? p + 0.5f : p - 0.5f;
                const float a = 1 - std::abs (2 * p - 1), b = 1 - a, span = static_cast<float> (window);
                const float x = left.read (2 + p * span) * a + left.read (2 + q * span) * b, y = right.read (2 + p * span) * a + right.read (2 + q * span) * b;
                const float side = k % 2 == 0 ? 0.35f : 1.0f;
                outLeft += x * side;
                outRight += y * (1.35f - side);
            }
            outLeft *= norm * 1.2f;
            outRight *= norm * 1.2f;
            const float amount = v.at (hyper::dimension, i, n);
            wide.push (0.5f * (outLeft + outRight));
            if (amount > 0.0001f)
            {
                const float size = (0.004f + 0.02f * v.at (hyper::size, i, n)) * static_cast<float> (rate);
                const float a = wide.read (size) - wide.read (size * 1.37f), b = wide.read (size * 1.19f) - wide.read (size * 1.61f);
                outLeft += amount * 0.6f * (a - 0.4f * b);
                outRight += amount * 0.6f * (b - 0.4f * a);
            }
            l[i] = outLeft;
            r[i] = outRight;
        }
    }

private:
    const double rate;
    DelayLine left, right, wide;
    std::array<double, 7> phases { 0.0, 0.13, 0.31, 0.47, 0.59, 0.71, 0.89 };
};

/** Fourteen ways to bend a wave, at twice the sample rate, with a filter before or behind. */
class Drive final : public EffectProcessor
{
public:
    explicit Drive (double r) : rate (r), block (static_cast<float> (1 - std::exp (-kTau * 8 / r))) {}
    void process (const GlidingValues& v, const PlayInfo&, const float*, const float*, float* l, float* r, int n) noexcept override
    {
        const int type = v.choice (drive::type), place = v.choice (drive::filter);
        const float hz = std::min (v[drive::cutoff], static_cast<float> (rate * 0.45)), g = static_cast<float> (std::tan (std::numbers::pi * hz / rate));
        const float k = 2 - 1.9f * v[drive::resonance], a1 = 1 / (1 + g * (g + k)), a2 = g * a1, a3 = g * a2;
        for (int side = 0; side < 2; ++side)
        {
            auto& s = sides[static_cast<std::size_t> (side)];
            auto* x = side == 0 ? l : r;
            const auto low = [&] (float in) { const float v3 = in - s.ic2, b = a1 * s.ic1 + a2 * v3, y = s.ic2 + a2 * s.ic1 + a3 * v3; s.ic1 = 2 * b - s.ic1; s.ic2 = 2 * y - s.ic2; return y; };
            for (int i = 0; i < n; ++i)
            {
                const float amount = v.at (drive::amount, i, n), out = gainOf (v.at (drive::output, i, n));
                float in = x[i];
                if (place == 1) in = low (in);
                float y;
                if (type == 9)                          // downsampling is all about aliasing
                {
                    s.hold += std::exp2 (-6.5f * amount);
                    if (s.hold >= 1) { s.hold -= 1; const float steps = std::exp2 (15 - 11 * amount); s.held = std::round (in * steps) / steps; }
                    y = s.held;
                }
                else
                {
                    const auto [a, b] = s.up.up (in);
                    y = s.down.down (driveCurve (type, amount, a), driveCurve (type, amount, b));
                    s.offset += (y - s.offset) * block;                     // lopsided curves leave an offset
                    y -= s.offset;
                }
                if (place == 2) y = low (y);
                x[i] = y * out;
            }
        }
    }

private:
    struct Side { HalfBand up, down; float ic1 = 0, ic2 = 0, offset = 0, hold = 1, held = 0; };
    const double rate;
    const float block;
    std::array<Side, 2> sides;
};

/** An ordinary compressor, or three bands that are pushed down when loud and pulled up when quiet. */
class Squeeze final : public EffectProcessor
{
public:
    explicit Squeeze (double r) : rate (r)
    {
        low = static_cast<float> (std::tan (std::numbers::pi * 120 / r));
        high = static_cast<float> (std::tan (std::numbers::pi * 2500 / r));
    }
    void process (const GlidingValues& v, const PlayInfo&, const float*, const float*, float* l, float* r, int n) noexcept override
    {
        const auto glide = [this] (float ms) { return static_cast<float> (1 - std::exp (-1 / (0.001 * static_cast<double> (ms) * rate))); };
        const float attack = glide (v[multi::attack]), release = glide (v[multi::release]);
        const bool bands = v.choice (multi::multiband) == 1;
        float most = 0;
        for (int i = 0; i < n; ++i)
        {
            const float threshold = v.at (multi::threshold, i, n), ratio = v.at (multi::ratio, i, n), makeup = gainOf (v.at (multi::makeup, i, n));
            if (! bands)
            {
                const float in = 20 * std::log10 (std::max (1.0e-6f, std::max (std::abs (l[i]), std::abs (r[i]))));
                auto& e = levels[3];
                const float want = std::max (0.0f, in - threshold) * (1 - 1 / ratio);
                e += (want - e) * (want > e ? attack : release);
                const float gain = gainOf (-e) * makeup;
                most = std::max (most, e);
                l[i] *= gain;
                r[i] *= gain;
                continue;
            }
            std::array<std::array<float, 3>, 2> part;
            for (std::size_t side = 0; side < 2; ++side)
            {
                const float in = side == 0 ? l[i] : r[i];
                const auto [bass, rest] = splits[side][0].cut (in, low);
                const auto [middle, top] = splits[side][1].cut (rest, high);
                part[side] = { splits[side][2].flat (bass, high), middle, top };
            }
            float outLeft = 0, outRight = 0;
            for (std::size_t b = 0; b < 3; ++b)
            {
                const float peak = std::max (std::abs (part[0][b]), std::abs (part[1][b]));
                auto& e = levels[b];
                e += (peak - e) * (peak > e ? attack : release);
                const float db = 20 * std::log10 (std::max (1.0e-6f, e)), strength = 1 - 1 / ratio;
                // Down above the threshold, up below it, but noise in a pause stays where it is.
                float change = db > threshold ? (threshold - db) * strength : std::min (24.0f, (threshold - db) * strength * 0.6f);
                if (db < -60) change *= std::max (0.0f, 1 - (-60 - db) / 18);
                gains[b] += (change - gains[b]) * std::max (attack, release);
                most = std::max (most, -gains[b]);
                const float gain = gainOf (gains[b]) * v.at (multi::low + static_cast<int> (b), i, n);
                outLeft += part[0][b] * gain;
                outRight += part[1][b] * gain;
            }
            l[i] = outLeft * makeup;
            r[i] = outRight * makeup;
        }
        reduction.store (most, std::memory_order_relaxed);
    }

private:
    /** Fourth-order crossover: both sides add up to an all-pass. */
    struct Split
    {
        std::array<float, 8> s {};
        static constexpr float k = 1.41421356f;
        static std::array<float, 3> svf (float in, float g, float& ic1, float& ic2) noexcept
        {
            const float a1 = 1 / (1 + g * (g + k)), v3 = in - ic2, b = a1 * ic1 + g * a1 * v3, y = ic2 + g * b;
            ic1 = 2 * b - ic1;
            ic2 = 2 * y - ic2;
            return { y, b, in - k * b - y };
        }
        std::pair<float, float> cut (float in, float g) noexcept
        {
            const auto x = svf (in, g, s[0], s[1]);
            return { svf (x[0], g, s[2], s[3])[0], svf (x[2], g, s[4], s[5])[2] };
        }
        float flat (float in, float g) noexcept { const auto x = svf (in, g, s[6], s[7]); return x[0] + x[2] - k * x[1]; }
    };
    const double rate;
    float low = 0, high = 0;
    std::array<std::array<Split, 3>, 2> splits;
    std::array<float, 4> levels {};
    std::array<float, 3> gains {};
};
}

float driveCurve (int type, float amount, float in) noexcept
{
    const float gain = std::pow (10.0f, amount * 2.0f), x = in * gain;                 // up to 40 dB
    const float level = 1.0f / std::pow (gain, 0.35f);
    switch (type)
    {
        case 0:  return level * (x >= 0 ? std::tanh (x) : std::tanh (x * 0.7f) / 0.85f) * 1.2f;                                 // tube
        case 1:  return level * 1.3f * x / std::sqrt (1 + x * x * 0.9f);                                                         // tape
        case 2:  { const float c = std::clamp (x, -1.5f, 1.5f); return level * (c - c * c * c * 0.148148f) * 1.1f; }              // soft
        case 3:  return level * std::clamp (x, -1.0f, 1.0f);                                                                     // hard
        case 4:  return level * (x > 0 ? 1 - std::exp (-x) : x / (1 - x * 0.4f)) * 1.2f;                                          // diodes
        case 5:  return level * std::copysign (1 - std::exp (-std::abs (x) * std::abs (x) * 0.8f - std::abs (x) * 0.2f), x) * 1.2f;
        case 6:  { float p = x * 0.25f + 0.25f; p -= std::floor (p); return level * (std::abs (4 * p - 2) - 1); }                // folds
        case 7:  return level * std::sin (x * 1.5707963f);
        case 8:  return level * (std::abs (x) < amount * 0.6f ? 0.0f : std::copysign (std::min (1.0f, std::sqrt (std::abs (x))), x));
        case 9:  { const float steps = std::exp2 (6 - 4 * amount); return std::round (in * steps) / steps; }                     // only for the picture
        case 10: return level * (std::tanh (x + 0.6f * amount) - std::tanh (0.6f * amount)) * 1.1f;
        case 11: return in + (std::abs (in) - in) * std::min (1.0f, amount * 1.5f);
        case 12: return level * std::sin (x * (1 + amount)) * (0.7f + 0.3f * std::cos (x));
        default: return level * std::copysign (std::pow (std::tanh (std::abs (x) * 1.3f), 0.8f), x) * 1.1f;                      // overdrive
    }
}

std::unique_ptr<EffectProcessor> makeSynthEffect (Fx f, double rate)
{
    switch (f)
    {
        case Fx::hyper:      return std::make_unique<Hyper> (rate);
        case Fx::distortion: return std::make_unique<Drive> (rate);
        case Fx::compressor: return std::make_unique<Squeeze> (rate);
        case Fx::flanger:    return makeEffect (EffectType::flanger, rate);
        case Fx::phaser:     return makeEffect (EffectType::phaser, rate);
        case Fx::chorus:     return makeEffect (EffectType::chorus, rate);
        case Fx::delay:      return makeEffect (EffectType::delay, rate);
        case Fx::reverb:     return makeEffect (EffectType::reverb, rate);
        case Fx::equalizer:  return makeEffect (EffectType::equalizer, rate);
        case Fx::filter:     return makeEffect (EffectType::filter, rate);
    }
    return nullptr;
}
} // namespace son
