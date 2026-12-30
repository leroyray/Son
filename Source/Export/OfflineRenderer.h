#pragma once
#include "../Audio/Engine.h"
#include <juce_core/juce_core.h>

namespace son
{
struct RenderOptions
{
    double sampleRate = 44100.0;
    int repeats = 1;
    double maxTailSeconds = 30.0;      // the tail ends early once it falls silent, and fades if it never does
    int blockSize = 512;
    std::function<bool (float)> progress; // called with 0..1; return false to cancel
    std::function<void (float share, float peak)> heard; // called with the same share and how loud the part before it was
};

enum class RenderRange { pattern, song, loop };
struct RenderedAudio
{
    std::vector<float> left, right;
    double sampleRate = 44100.0;
    [[nodiscard]] float peak() const noexcept;
};

/** Compiles what will be exported. The result owns everything it needs, so it can be rendered on any thread. */
std::unique_ptr<RenderPlan> planForExport (const Project&, RenderRange, Id pattern, const SampleLookup&, double sampleRate = 44100.0, PluginLookup = {}, StretchLookup = {});
/** The options must ask for the sample rate the plan was made for. */
RenderedAudio renderPlan (std::unique_ptr<RenderPlan>, const RenderOptions&);
/** Renders a pattern through the same Engine that plays it live. */
RenderedAudio renderPattern (const Project&, Id pattern, const SampleLookup&, const RenderOptions&);
/** bits: 16 or 24 for PCM, 32 for float. */
juce::Result writeWav (const RenderedAudio&, const juce::File&, int bits);
} // namespace son
