#include "AudioClips.h"
#include <numbers>
#include <tuple>

namespace son
{
SincTable::SincTable (double step) : weights (static_cast<std::size_t> ((phases + 1) * taps))
{
    const double cutoff = std::min (1.0, 1.0 / step) * 0.96;     // leaves out what the engine's rate cannot carry
    for (int p = 0; p <= phases; ++p)
    {
        double sum = 0;
        const auto at = [&] (int k) -> float& { return weights[static_cast<std::size_t> (p * taps + k)]; };
        for (int k = 0; k < taps; ++k)
        {
            const double x = k - (taps / 2 - 1) - static_cast<double> (p) / phases, a = std::numbers::pi * x * cutoff;
            const double w = std::abs (x) >= taps / 2 ? 0.0 : 0.42 + 0.5 * std::cos (2.0 * std::numbers::pi * x / taps) + 0.08 * std::cos (4.0 * std::numbers::pi * x / taps);
            const double v = (std::abs (a) < 1.0e-9 ? 1.0 : std::sin (a) / a) * w;
            at (k) = static_cast<float> (v);
            sum += v;
        }
        for (int k = 0; k < taps; ++k) at (k) = static_cast<float> (at (k) / sum);
    }
}

namespace
{
constexpr double kEpsilon = 1.0e-6;

std::pair<float, float> frameAt (const SampleData& s, std::int64_t i, bool reversed) noexcept
{
    const std::int64_t size = s.size();
    if (reversed) i = size - 1 - i;
    if (i < 0 || i >= size) return {};
    return { s.left[static_cast<std::size_t> (i)], s.right[static_cast<std::size_t> (i)] };
}

std::pair<float, float> interpolate (const PlanAudioClip& c, double position) noexcept
{
    const double whole = std::floor (position), phase = (position - whole) * SincTable::phases;
    const int row = std::min (SincTable::phases - 1, static_cast<int> (phase));
    const float blend = static_cast<float> (phase - row);
    const float* a = c.sinc->row (row);
    const float* b = c.sinc->row (row + 1);
    const auto first = static_cast<std::int64_t> (whole) - (SincTable::taps / 2 - 1);
    if (first + SincTable::taps <= 0 || first >= c.sample->size()) return {};
    float l = 0, r = 0;
    for (int k = 0; k < SincTable::taps; ++k)
    {
        const float w = a[k] + (b[k] - a[k]) * blend;
        const auto [x, y] = frameAt (*c.sample, first + k, c.reversed);
        l += x * w;
        r += y * w;
    }
    return { l, r };
}
}

bool AudioTrackRuntime::render (const PlanAudioTrack& t, bool playing, double tick, double tps, const float* const* inputs, int numInputs, int inputOffset,
                                double rate, float* left, float* right, int n) noexcept
{
    std::fill (left, left + n, 0.0f);
    std::fill (right, right + n, 0.0f);
    bool sounding = false;
    float endedLeft = 0, endedRight = 0, startedLeft = 0, startedRight = 0;
    bool smooth = false;
    const float glide = static_cast<float> (1.0 - std::exp (-n / (0.005 * rate)));

    for (auto& v : voices) v.seen = false;
    // The segment never crosses the start or end of a clip, so each one is heard for all of it or not at all.
    const auto due = static_cast<Tick> (std::floor (tick + kEpsilon * tps));
    if (playing)
        for (auto& c : t.clips)
        {
            if (c.from > due) break;
            if (due >= c.to || c.sample == nullptr) continue;
            auto voice = std::find_if (voices.begin(), voices.end(), [&] (auto& v) { return v.clip == c.id; });
            const bool fresh = voice == voices.end();
            if (fresh) voice = std::find_if (voices.begin(), voices.end(), [] (auto& v) { return v.clip == 0; });
            if (voice == voices.end()) continue;

            const double elapsed = (tick - static_cast<double> (c.origin)) / tps, length = static_cast<double> (c.length) / tps;
            double position = c.offset + elapsed * c.step;
            if (c.sinc == nullptr) position = std::floor (position + 0.5);
            const bool jump = ! fresh && (voice->sample != c.sample.get() || std::abs (position - voice->next) > 1.5 * c.step + 0.5);
            if (! fresh && ! jump) position = voice->next;
            if (fresh) { voice->clip = c.id; voice->gain = c.gain; }
            const float g0 = voice->gain, g1 = g0 + (c.gain - g0) * glide;
            voice->gain = std::abs (g1 - c.gain) < 1.0e-5f ? c.gain : g1;

            const auto valueAt = [&] (int i) -> std::pair<float, float>
            {
                const double at = position + i * c.step, now = elapsed + i, rest = length - now;
                const auto x = c.sinc == nullptr ? frameAt (*c.sample, static_cast<std::int64_t> (at), c.reversed) : interpolate (c, at);
                float gain = g0 + (g1 - g0) * static_cast<float> (i + 1) / static_cast<float> (n);
                if (now < c.fadeIn) gain *= static_cast<float> (std::sin (0.5 * std::numbers::pi * std::max (0.0, now) / c.fadeIn));
                if (rest < c.fadeOut) gain *= static_cast<float> (std::sin (0.5 * std::numbers::pi * std::max (0.0, rest) / c.fadeOut));
                return { x.first * gain, x.second * gain };
            };
            for (int i = 0; i < n; ++i)
            {
                const auto [l, r] = valueAt (i);
                left[i] += l;
                right[i] += r;
                if (i == 0 && (fresh || jump)) { startedLeft += l; startedRight += r; }
            }
            if (jump) { endedLeft += voice->nextLeft; endedRight += voice->nextRight; smooth = true; }
            // Only a file that starts at its own beginning may start with a step.
            if (fresh && (due > c.from || c.offset > 0 || c.from > c.origin)) smooth = true;
            std::tie (voice->nextLeft, voice->nextRight) = valueAt (n);     // what would come next if nothing cut it off
            voice->sample = c.sample.get();
            voice->next = position + n * c.step;
            voice->seen = true;
            sounding = true;
        }
    for (auto& v : voices)
        if (v.clip != 0 && ! v.seen) { endedLeft += v.nextLeft; endedRight += v.nextRight; smooth = true; v = {}; }

    // Where a cut clip ends and its other half begins these two cancel out.
    if (smooth) { residualLeft += endedLeft - startedLeft; residualRight += endedRight - startedRight; }
    if (std::abs (residualLeft) + std::abs (residualRight) > 1.0e-6f)
    {
        const auto decay = static_cast<float> (std::exp (-1.0 / (0.002 * rate)));
        for (int i = 0; i < n; ++i)
        {
            left[i] += residualLeft;
            right[i] += residualRight;
            residualLeft *= decay;
            residualRight *= decay;
        }
        sounding = true;
    }
    else residualLeft = residualRight = 0;

    const bool listening = t.monitor.left >= 0;
    if (listening) heard = t.monitor;
    if (listening || monitorGain > 1.0e-4f)
    {
        const float to = monitorGain + ((listening ? 1.0f : 0.0f) - monitorGain) * glide;
        const auto input = [&] (int channel) { return inputs != nullptr && channel >= 0 && channel < numInputs && inputs[channel] != nullptr ? inputs[channel] + inputOffset : nullptr; };
        const float* l = input (heard.left);
        const float* r = heard.right >= 0 ? input (heard.right) : l;
        for (int i = 0; i < n; ++i)
        {
            const float gain = monitorGain + (to - monitorGain) * static_cast<float> (i + 1) / static_cast<float> (n);
            if (l != nullptr) left[i] += l[i] * gain;
            if (r != nullptr) right[i] += r[i] * gain;
        }
        monitorGain = to;
        sounding = true;
    }
    return sounding;
}
} // namespace son
