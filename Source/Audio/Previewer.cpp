#include "Previewer.h"
#include <algorithm>
#include <cmath>

namespace son
{
Previewer::~Previewer()
{
    delete pending.exchange (nullptr);
    collect();
    delete current;
}

void Previewer::play (SamplePtr sample)
{
    collect();
    delete pending.exchange (new Item { std::move (sample) });      // one that was never picked up is still ours
}

void Previewer::collect()
{
    for (Item* i = nullptr; retired.pop (i);) delete i;
}

void Previewer::render (float* const* outputs, int numChannels, int n, double rate) noexcept
{
    if (retired.hasSpace())
        if (auto* next = pending.exchange (nullptr, std::memory_order_acq_rel))
        {
            if (current != nullptr) retired.push (current);
            current = next;
            position = 0;
            tailLeft += lastLeft; tailRight += lastRight;           // the old one fades out from where it was
            lastLeft = lastRight = 0;
        }
    const auto* data = current != nullptr ? current->sample.get() : nullptr;
    const bool playing = data != nullptr && position < data->size();
    if (! playing && std::abs (tailLeft) + std::abs (tailRight) < 1.0e-5f) { where.store (-1.0f, std::memory_order_relaxed); return; }

    constexpr float level = 0.7f;
    const float decay = static_cast<float> (std::exp (-6.9 / (0.01 * rate)));
    const double step = data != nullptr ? data->sampleRate / rate : 0.0;
    for (int i = 0; i < n; ++i)
    {
        float l = 0, r = 0;
        if (data != nullptr && position < data->size())
        {
            const auto at = static_cast<std::size_t> (position), next = std::min (at + 1, data->left.size() - 1);
            const auto f = static_cast<float> (position - static_cast<double> (at));
            l = level * (data->left[at] + (data->left[next] - data->left[at]) * f);
            r = level * (data->right[at] + (data->right[next] - data->right[at]) * f);
            position += step;
        }
        lastLeft = l; lastRight = r;
        l += tailLeft; r += tailRight;
        tailLeft *= decay; tailRight *= decay;
        if (numChannels == 1) outputs[0][i] += 0.5f * (l + r);
        else if (numChannels > 1) { outputs[0][i] += l; outputs[1][i] += r; }
    }
    where.store (data != nullptr && position < data->size() ? static_cast<float> (position / data->size()) : -1.0f, std::memory_order_relaxed);
}
} // namespace son
