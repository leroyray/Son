#include "OfflineRenderer.h"
#include <juce_audio_formats/juce_audio_formats.h>

namespace son
{
float RenderedAudio::peak() const noexcept
{
    float p = 0;
    for (auto* side : { &left, &right }) for (float v : *side) p = std::max (p, std::abs (v));
    return p;
}

std::unique_ptr<RenderPlan> planForExport (const Project& project, RenderRange range, Id pattern, const SampleLookup& lookup, double sampleRate, PluginLookup plugins, StretchLookup stretched)
{
    PlanBuilder builder;
    builder.setSampleRate (sampleRate);
    builder.setPlugins (std::move (plugins));
    builder.setStretch (std::move (stretched));
    if (range == RenderRange::pattern) return builder.build (project, pattern, lookup);
    auto plan = builder.buildSong (project, lookup);
    if (range == RenderRange::loop)
    {
        std::erase_if (plan->events, [&] (auto& e) { return e.start < plan->loopStart || e.start >= plan->loopEnd; });
        for (auto& e : plan->events) e.start -= plan->loopStart;
        plan->length = plan->loopEnd - plan->loopStart;
        for (auto& t : plan->audio)
        {
            for (auto& c : t.clips)
            {
                c.origin -= plan->loopStart;
                c.from = std::max<Tick> (0, c.from - plan->loopStart);
                c.to = std::min (plan->length, c.to - plan->loopStart);
            }
            std::erase_if (t.clips, [] (auto& c) { return c.from >= c.to; });
        }
        for (auto& a : plan->automation)
            for (auto& s : a.lane) for (auto* t : { &s.from, &s.to, &s.origin }) *t -= plan->loopStart;     // what came before the region still decides
        finishPlan (*plan);
    }
    else plan->length = songLength (project);
    plan->loopStart = 0;
    plan->loopEnd = plan->length;
    return plan;
}

RenderedAudio renderPattern (const Project& project, Id pattern, const SampleLookup& lookup, const RenderOptions& options)
{
    return renderPlan (planForExport (project, RenderRange::pattern, pattern, lookup, options.sampleRate), options);
}

RenderedAudio renderPlan (std::unique_ptr<RenderPlan> plan, const RenderOptions& options)
{
    const auto once = plan->events;
    for (int i = 1; i < options.repeats; ++i)
        for (auto e : once) { e.start += plan->length * i; plan->events.push_back (e); }      // only patterns repeat, and they hold no audio clips
    plan->length *= std::max (1, options.repeats);
    const double musicSamples = std::ceil (static_cast<double> (plan->length) / ticksPerSample (plan->bpm, options.sampleRate));

    const auto latency = static_cast<std::size_t> (plan->mixer.latency);   // rendered, then cut off the front

    const auto engine = std::make_unique<Engine>();
    engine->setSampleRate (options.sampleRate);
    engine->looping = false;
    engine->publish (std::move (plan));
    engine->send ({ EngineCommand::Type::play });

    // Silence counts as the end only once it has outlasted the longest echo.
    const auto patience = static_cast<std::size_t> ((kMaxDelaySeconds + 0.5) * options.sampleRate);
    const auto music = static_cast<std::size_t> (musicSamples) + latency;
    const auto total = music + static_cast<std::size_t> (options.maxTailSeconds * options.sampleRate);
    RenderedAudio out;
    out.sampleRate = options.sampleRate;
    out.left.resize (total);
    out.right.resize (total);
    std::size_t lastSound = 0;
    for (std::size_t at = 0; at < total && (at < music + 1 || at < std::max (music, lastSound) + patience);)
    {
        const auto n = std::min (static_cast<std::size_t> (options.blockSize), total - at);
        float* channels[] { out.left.data() + at, out.right.data() + at };
        engine->process (channels, 2, static_cast<int> (n));
        float peak = 0;
        for (std::size_t i = at; i < at + n; ++i)
        {
            const float level = std::max (std::abs (out.left[i]), std::abs (out.right[i]));
            peak = std::max (peak, level);
            if (level >= 1.0e-5f) lastSound = i;
        }
        at += n;
        if (options.heard) options.heard (std::min (1.0f, static_cast<float> (at) / static_cast<float> (music + patience)), peak);
        if (options.progress && ! options.progress (std::min (1.0f, static_cast<float> (at) / static_cast<float> (music + patience)))) return {};
    }
    const std::size_t end = std::max (music, std::min (total, lastSound + 1));
    const auto fade = std::min (total - music, static_cast<std::size_t> (0.05 * options.sampleRate));
    for (auto* side : { &out.left, &out.right })
    {
        side->resize (end);
        if (end == total)                                  // still ringing at the limit
            for (std::size_t i = 0; i < fade; ++i) (*side)[end - 1 - i] *= static_cast<float> (i) / static_cast<float> (fade);
        side->erase (side->begin(), side->begin() + static_cast<std::ptrdiff_t> (std::min (latency, end)));
    }
    return out;
}

juce::Result writeWav (const RenderedAudio& audio, const juce::File& file, int bits)
{
    juce::TemporaryFile temporary (file);
    {
        std::unique_ptr<juce::OutputStream> stream = temporary.getFile().createOutputStream();
        if (stream == nullptr) return juce::Result::fail ("Could not write to " + file.getFullPathName());
        juce::WavAudioFormat wav;
        const auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions {}
            .withSampleRate (audio.sampleRate).withNumChannels (2).withBitsPerSample (bits)
            .withSampleFormat (bits == 32 ? juce::AudioFormatWriterOptions::SampleFormat::floatingPoint
                                          : juce::AudioFormatWriterOptions::SampleFormat::integral));
        const float* channels[] { audio.left.data(), audio.right.data() };
        if (writer == nullptr || ! writer->writeFromFloatArrays (channels, 2, static_cast<int> (audio.left.size())))
            return juce::Result::fail ("Writing the WAV file failed.");
    }
    return temporary.overwriteTargetFileWithTemporary() ? juce::Result::ok() : juce::Result::fail ("Could not replace " + file.getFullPathName());
}
} // namespace son
