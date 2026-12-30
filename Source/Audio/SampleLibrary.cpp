#include "SampleLibrary.h"
#include "../Instruments/DrumKit.h"

namespace son
{
SampleLibrary::SampleLibrary() { formats.registerBasicFormats(); }
SampleLibrary::~SampleLibrary() { pool.removeAllJobs (true, 10000); }

SamplePtr SampleLibrary::load (const std::string& source, double longest)
{
    try { return decode (source, longest); }
    catch (const std::bad_alloc&) { return nullptr; }                   // reported as missing; there is no room for it
}

std::optional<SampleLibrary::Info> SampleLibrary::info (const juce::File& file)
{
    const std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    if (reader == nullptr || reader->sampleRate <= 0 || reader->lengthInSamples <= 0) return {};
    return Info { static_cast<double> (reader->lengthInSamples) / reader->sampleRate, reader->sampleRate, static_cast<int> (reader->numChannels) };
}

void SampleLibrary::moved (const std::string& from, const std::string& to)
{
    if (const auto it = cache.find (from); it != cache.end() && it->second.status == Status::ready && from != to) cache[to] = it->second;
}

void SampleLibrary::keepOnly (const std::set<std::string>& sources)
{
    std::erase_if (cache, [&] (auto& e) { return e.second.status != Status::loading && ! e.first.starts_with ("builtin:") && ! sources.contains (e.first); });
}

SamplePtr SampleLibrary::decode (const std::string& source, double longest)
{
    if (source.starts_with ("builtin:")) return makeDrum (std::string_view (source).substr (8));
    const auto path = juce::String::fromUTF8 (source.c_str());
    if (! juce::File::isAbsolutePath (path)) return nullptr;
    const std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (juce::File (path)));
    if (reader == nullptr || reader->sampleRate <= 0 || reader->lengthInSamples <= 0) return nullptr;

    const auto length = static_cast<int> (std::min (static_cast<double> (reader->lengthInSamples), longest * reader->sampleRate));
    auto data = std::make_shared<SampleData>();
    data->sampleRate = reader->sampleRate;
    data->left.resize (static_cast<std::size_t> (length));
    data->right.resize (static_cast<std::size_t> (length));
    constexpr int chunk = 1 << 16;                                      // decodes in place, so a long file never needs twice its size
    for (int at = 0; at < length; at += chunk)
    {
        float* channels[] { data->left.data() + at, data->right.data() + at };
        juce::AudioBuffer<float> part (channels, 2, std::min (chunk, length - at));
        if (! reader->read (&part, 0, part.getNumSamples(), at, true, true)) return nullptr;
    }
    findPeaks (*data);
    return data;
}

void findPeaks (SampleData& data)
{
    const int length = static_cast<int> (data.size());
    data.peaks.resize (static_cast<std::size_t> ((length + SampleData::peakFrames - 1) / SampleData::peakFrames));
    for (std::size_t p = 0; p < data.peaks.size(); ++p)
    {
        const int from = static_cast<int> (p) * SampleData::peakFrames, n = std::min (SampleData::peakFrames, length - from);
        const auto a = juce::FloatVectorOperations::findMinAndMax (data.left.data() + from, n), b = juce::FloatVectorOperations::findMinAndMax (data.right.data() + from, n);
        data.peaks[p] = { std::min (a.getStart(), b.getStart()), std::max (a.getEnd(), b.getEnd()) };
    }
    const auto average = [] (const std::vector<float>& x) { double sum = 0; for (float v : x) sum += v; return x.empty() ? 0.0f : static_cast<float> (sum / static_cast<double> (x.size())); };
    data.dcLeft = average (data.left);
    data.dcRight = average (data.right);
    const auto l = juce::FloatVectorOperations::findMinAndMax (data.left.data(), length), r = juce::FloatVectorOperations::findMinAndMax (data.right.data(), length);
    const auto peak = [] (juce::Range<float> x, float dc) { return std::max (std::abs (x.getStart() - dc), std::abs (x.getEnd() - dc)); };
    data.loudest = std::max (peak (l, 0), peak (r, 0));
    data.loudestWithoutDc = std::max (peak (l, data.dcLeft), peak (r, data.dcRight));
}

SamplePtr SampleLibrary::get (const std::string& source)
{
    if (source.empty()) return nullptr;
    if (const auto it = cache.find (source); it != cache.end()) return it->second.sample;
    if (source.starts_with ("builtin:"))
    {
        auto drum = load (source);
        cache[source] = { drum, drum != nullptr ? Status::ready : Status::missing };
        return drum;
    }
    cache[source] = { nullptr, Status::loading };
    pool.addJob ([this, source, weak = std::weak_ptr<bool> (alive)]
    {
        auto sample = load (source);
        { const std::scoped_lock lock (arrivals); arrived[source] = std::move (sample); }
        juce::MessageManager::callAsync ([this, weak] { if (! weak.expired()) deliver(); });
    });
    return nullptr;
}

void SampleLibrary::deliver()
{
    std::map<std::string, SamplePtr> ready;
    { const std::scoped_lock lock (arrivals); ready.swap (arrived); }
    if (ready.empty()) return;
    for (auto& [source, sample] : ready) cache[source] = { sample, sample != nullptr ? Status::ready : Status::missing };
    if (onLoaded) onLoaded();
}

void SampleLibrary::waitUntilLoaded()
{
    while (pool.getNumJobs() > 0) juce::Thread::sleep (1);
    deliver();
}

SampleLibrary::Status SampleLibrary::status (const std::string& source)
{
    const auto it = cache.find (source);
    return it != cache.end() ? it->second.status : Status::missing;
}

void SampleLibrary::forgetMissing()
{
    std::erase_if (cache, [] (auto& e) { return e.second.status == Status::missing; });
}
} // namespace son
