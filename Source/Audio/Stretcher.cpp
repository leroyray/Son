#include "Stretcher.h"
#include <numbers>
#include <optional>
#if defined (_MSC_VER)
 #pragma warning (push, 0)
#endif
#include <signalsmith-stretch/signalsmith-stretch.h>
#if defined (_MSC_VER)
 #pragma warning (pop)
#endif

namespace son
{
namespace
{
/** The file from some frame on, with silence around it. */
struct Input
{
    const SampleData& sample;
    std::int64_t from;
    struct Channel
    {
        const std::vector<float>& data;
        std::int64_t from;
        float operator[] (int i) const noexcept
        {
            const auto at = from + i;
            return at >= 0 && at < static_cast<std::int64_t> (data.size()) ? data[static_cast<std::size_t> (at)] : 0.0f;
        }
    };
    Channel operator[] (int c) const noexcept { return { c == 0 ? sample.left : sample.right, from }; }
};
}

namespace
{
/** Reads audio that is still being made at another speed, without aliasing. */
class Resampler
{
public:
    explicit Resampler (double stepToUse) : step (stepToUse), cutoff (std::min (1.0, 1.0 / step) * 0.96), half (static_cast<int> (std::ceil (24.0 * std::max (1.0, step)))),
                                            table (static_cast<std::size_t> (half * phases + 2))
    {
        for (std::size_t i = 0; i < table.size(); ++i)
        {
            const double x = static_cast<double> (i) / phases, a = std::numbers::pi * x * cutoff, edge = std::min (1.0, x / half);
            const double window = 0.42 + 0.5 * std::cos (std::numbers::pi * edge) + 0.08 * std::cos (2.0 * std::numbers::pi * edge);
            table[i] = static_cast<float> ((i == 0 ? 1.0 : std::sin (a) / a) * window * cutoff);
        }
    }
    /** Frames of the source that must exist before output frame n can be made. */
    [[nodiscard]] std::int64_t needed (std::int64_t n) const noexcept { return static_cast<std::int64_t> (static_cast<double> (n) * step) + half + 1; }
    [[nodiscard]] std::int64_t firstUsed (std::int64_t n) const noexcept { return static_cast<std::int64_t> (static_cast<double> (n) * step) - half; }
    /** `source` starts at source frame `base`; what lies outside it is silent. */
    [[nodiscard]] float read (const std::vector<float>& source, std::int64_t base, std::int64_t n) const noexcept
    {
        const double at = static_cast<double> (n) * step;
        const auto centre = static_cast<std::int64_t> (at);
        const auto from = std::max (centre - half + 1, base), to = std::min (centre + half, base + static_cast<std::int64_t> (source.size()) - 1);
        float sum = 0;
        for (auto i = from; i <= to; ++i)
        {
            const double x = std::abs (at - static_cast<double> (i)) * phases;
            const auto k = static_cast<std::size_t> (x);
            const float blend = static_cast<float> (x - static_cast<double> (k));
            sum += source[static_cast<std::size_t> (i - base)] * (table[k] + (table[k + 1] - table[k]) * blend);
        }
        return sum;
    }

private:
    static constexpr int phases = 512;
    double step, cutoff;
    int half;
    std::vector<float> table;
};

/*  The library can shift pitch by itself, but measured on sine waves it was up to 30 cents off and wavered.
    Stretching by more and then reading faster is exact. */
SamplePtr onePass (const SampleData& in, double stretch, double semitones, std::int64_t length, const std::function<bool (float)>& progress)
{
    const double pitch = std::pow (2.0, semitones / 12.0), ratio = stretch * pitch;
    auto out = std::make_shared<SampleData>();
    out->sampleRate = in.sampleRate;
    out->left.resize (static_cast<std::size_t> (length));
    out->right.resize (static_cast<std::size_t> (length));

    signalsmith::stretch::SignalsmithStretch<float> engine (1);         // a fixed seed: the same clip always sounds the same
    engine.presetDefault (2, static_cast<float> (in.sampleRate));
    const int lead = engine.outputSeekLength (static_cast<float> (1.0 / ratio));
    engine.outputSeek (Input { in, 0 }, lead);                          // so that the first sample out belongs to the first one in
    std::int64_t read = lead, made = 0;
    const auto make = [&] (float* left, float* right, std::int64_t n)
    {
        const auto to = lead + std::llround (static_cast<double> (made + n) / ratio);
        float* channels[] { left, right };
        engine.process (Input { in, read }, static_cast<int> (to - read), channels, static_cast<int> (n));
        read = to;
        made += n;
    };

    constexpr std::int64_t chunk = 4096;
    const std::optional<Resampler> resampler = semitones != 0.0 ? std::optional<Resampler> (pitch) : std::nullopt;
    std::vector<float> left, right;                                     // stretched, not yet resampled, from frame `base` on
    std::int64_t base = 0;
    for (std::int64_t at = 0; at < length;)
    {
        const auto n = std::min (chunk, length - at);
        if (resampler)
        {
            const auto unused = std::clamp<std::int64_t> (resampler->firstUsed (at) - base, 0, static_cast<std::int64_t> (left.size()));
            for (auto* side : { &left, &right }) side->erase (side->begin(), side->begin() + unused);
            base += unused;
            while (made < resampler->needed (at + n))
            {
                const auto old = left.size();
                left.resize (old + chunk);
                right.resize (old + chunk);
                make (left.data() + old, right.data() + old, chunk);
            }
            for (auto i = at; i < at + n; ++i)
            {
                out->left[static_cast<std::size_t> (i)] = resampler->read (left, base, i);
                out->right[static_cast<std::size_t> (i)] = resampler->read (right, base, i);
            }
        }
        else make (out->left.data() + at, out->right.data() + at, n);
        at += n;
        if (! progress (static_cast<float> (at) / static_cast<float> (length))) return nullptr;
    }
    findPeaks (*out);
    return out;
}
}

/*  Past twice the length the library blurs the sound on purpose. Several gentle passes keep tones steady and clicks sharp. */
SamplePtr stretchSample (const SampleData& in, double stretch, double semitones, const std::function<bool (float)>& progress)
{
    const double ratio = stretch * std::pow (2.0, semitones / 12.0), size = static_cast<double> (in.size());
    const int passes = std::max (1, static_cast<int> (std::ceil (std::log (ratio) / std::log (1.75) - 1.0e-9)));
    const double each = passes > 1 ? std::pow (ratio, 1.0 / passes) : ratio;
    double work = 0, done = 0, before = 1;                              // passes take as long as what they make is
    for (int i = 1; i <= passes; ++i) work += std::pow (each, i);
    SamplePtr made;
    for (int i = 1; i <= passes; ++i)
    {
        const double share = std::pow (each, i);
        const auto report = [&] (float p) { return progress == nullptr || progress (static_cast<float> ((done + share * p) / work)); };
        const bool last = i == passes;
        const double by = last ? stretch / before : each;
        const auto length = std::max<std::int64_t> (1, std::llround (size * before * by));
        made = onePass (made != nullptr ? *made : in, by, last ? semitones : 0.0, length, report);
        if (made == nullptr) return nullptr;
        done += share;
        before *= by;
    }
    return made;
}

Stretcher::~Stretcher()
{
    for (auto& [key, e] : entries) if (e.job != nullptr) e.job->cancel = true;
    pool.removeAllJobs (true, 10000);
}

void Stretcher::want (const std::set<Key>& keys)
{
    for (auto& [key, e] : entries) e.wanted = false;
    for (auto& key : keys)
    {
        auto [it, fresh] = entries.try_emplace (key);
        auto& e = it->second;
        e.wanted = true;
        e.used = ++uses;
        if (! fresh) continue;
        e.since = juce::Time::getMillisecondCounter();
        if (static_cast<double> (key.sample->size()) / key.sample->sampleRate * key.stretch > maxSeconds) e.status = Status::failed;
    }
    std::size_t spare = 0;
    for (auto it = entries.begin(); it != entries.end();)
    {
        auto& e = it->second;
        if (! e.wanted && e.status != Status::ready)
        {
            if (e.job != nullptr) e.job->cancel = true;
            it = entries.erase (it);
            continue;
        }
        if (! e.wanted) spare += e.result->left.size() * 2 * sizeof (float);
        ++it;
    }
    while (spare > spareBytes)
    {
        auto oldest = entries.end();
        for (auto it = entries.begin(); it != entries.end(); ++it) if (! it->second.wanted && (oldest == entries.end() || it->second.used < oldest->second.used)) oldest = it;
        spare -= oldest->second.result->left.size() * 2 * sizeof (float);
        entries.erase (oldest);
    }
}

SamplePtr Stretcher::get (const Key& key) const { const auto it = entries.find (key); return it != entries.end() ? it->second.result : nullptr; }
Stretcher::Status Stretcher::status (const Key& key) const { const auto it = entries.find (key); return it != entries.end() ? it->second.status : Status::working; }
float Stretcher::progress (const Key& key) const
{
    const auto it = entries.find (key);
    return it == entries.end() || it->second.job == nullptr ? 0.0f : it->second.job->progress.load();
}
bool Stretcher::busy() const { return std::any_of (entries.begin(), entries.end(), [] (auto& e) { return e.second.status == Status::working; }); }

void Stretcher::poll (bool atOnce)
{
    bool news = false;
    const auto now = juce::Time::getMillisecondCounter();
    for (auto& [key, e] : entries)
    {
        if (e.status != Status::working) continue;
        if (e.job == nullptr)
        {
            if (! atOnce && now - e.since < 150) continue;
            e.job = std::make_shared<Job>();
            pool.addJob ([job = e.job, k = key]
            {
                try { if (! job->cancel) job->result = stretchSample (*k.sample, k.stretch, k.semitones, [&] (float p) { job->progress = p; return ! job->cancel; }); }
                catch (const std::bad_alloc&) {}            // no result: reported as failed
                job->done = true;
            });
        }
        else if (e.job->done)
        {
            e.result = std::move (e.job->result);
            e.status = e.result != nullptr ? Status::ready : Status::failed;
            e.job.reset();
            news = true;
        }
    }
    if (news && onReady) onReady();
}

void Stretcher::waitUntilReady() { for (poll (true); busy(); poll (true)) juce::Thread::sleep (1); }

void Stretcher::clear()
{
    want ({});
    entries.clear();
}
} // namespace son
