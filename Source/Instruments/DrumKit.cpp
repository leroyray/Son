#include "DrumKit.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <numbers>

namespace son
{
namespace
{
constexpr double kRate = 48000.0, kTau = 2.0 * std::numbers::pi;

struct Noise
{
    std::uint32_t state = 0x9e3779b9u;
    double next() noexcept
    {
        state ^= state << 13; state ^= state >> 17; state ^= state << 5;
        return static_cast<double> (state) / 2147483648.0 - 1.0;
    }
};
struct HighPass
{
    double cutoff, x1 = 0, y1 = 0;
    double operator() (double x) noexcept
    {
        const double a = std::exp (-kTau * cutoff / kRate);
        y1 = a * (y1 + x - x1);
        x1 = x;
        return y1;
    }
};

SamplePtr render (double seconds, const std::function<double (double)>& fn, double peak)
{
    auto s = std::make_shared<SampleData>();
    s->sampleRate = kRate;
    const auto n = static_cast<std::size_t> (seconds * kRate);
    s->left.resize (n);
    double loudest = 1.0e-9;
    for (std::size_t i = 0; i < n; ++i)
    {
        const double fadeOut = std::min (1.0, static_cast<double> (n - 1 - i) / (0.005 * kRate));
        const double v = fn (static_cast<double> (i) / kRate) * fadeOut;
        s->left[i] = static_cast<float> (v);
        loudest = std::max (loudest, std::abs (v));
    }
    for (auto& v : s->left) v *= static_cast<float> (peak / loudest);
    s->right = s->left;
    findPeaks (*s);                                 // normalize, remove DC and the pictures need these
    return s;
}

/** Sine whose pitch falls exponentially from f0 + drop to f0. */
std::function<double (double)> sweep (double f0, double drop, double fall)
{
    return [=] (double t) { return std::sin (kTau * (f0 * t + drop * fall * (1.0 - std::exp (-t / fall)))); };
}

SamplePtr hat (double length, double decay)
{
    HighPass hp { 7000.0 }, hp2 { 7000.0 };
    Noise noise;
    return render (length, [=] (double t) mutable
    {
        double metal = 0;
        for (double f : { 2053.0, 3071.0, 4157.0, 5431.0, 6173.0, 8219.0 }) metal += std::sin (kTau * f * t) > 0 ? 1.0 : -1.0;
        return hp2 (hp (metal * 0.12 + noise.next() * 0.6)) * std::exp (-t / decay);
    }, 0.6);
}
}

SamplePtr makeDrum (std::string_view name)
{
    if (name == "kick")
        return render (0.45, [s = sweep (48.0, 190.0, 0.028)] (double t)
            { return std::tanh (1.8 * s (t) * std::exp (-t / 0.13)) + 0.25 * std::exp (-t / 0.002) * std::sin (kTau * 1800.0 * t); }, 0.95);
    if (name == "808")
        return render (1.6, [s = sweep (43.65, 110.0, 0.03)] (double t) { return std::tanh (1.5 * s (t)) * std::exp (-t / 0.5); }, 0.9);
    if (name == "snare")
        return render (0.32, [s = sweep (178.0, 90.0, 0.015), n = Noise {}, hp = HighPass { 1400.0 }] (double t) mutable
            { return 0.7 * s (t) * std::exp (-t / 0.05) + 0.8 * hp (n.next()) * std::exp (-t / 0.075); }, 0.85);
    if (name == "clap")
        return render (0.35, [n = Noise {}, hp = HighPass { 1100.0 }] (double t) mutable
        {
            double e = 0;
            for (double start : { 0.0, 0.011, 0.022 }) if (t >= start) e = std::max (e, std::exp (-(t - start) / 0.004));
            if (t >= 0.031) e = std::max (e, 0.9 * std::exp (-(t - 0.031) / 0.06));
            return hp (n.next()) * e;
        }, 0.8);
    if (name == "hat") return hat (0.12, 0.022);
    if (name == "openhat") return hat (0.55, 0.14);
    return nullptr;
}
} // namespace son
