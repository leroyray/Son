#pragma once
#include "../Plugins/PluginInstance.h"
#include "../Project/Model.h"
#include "SampleData.h"
#include "SynthEngine.h"
#include <atomic>

namespace son
{
/** What a channel should sound like. Lives in the immutable RenderPlan. */
struct ChannelSettings
{
    Id id = 0;
    ChannelType type = ChannelType::sampler;
    SynthParams synth;
    std::shared_ptr<SynthEngine> engine;      // these are there for a synth
    std::shared_ptr<const SynthTables> tables;
    SynthFx fx;
    SamplerParams sampler;
    SamplePtr sample;
    std::shared_ptr<PluginInstance> plugin;   // null when it is missing
    float volume = 0.0f, pan = 0.0f;
    bool open = false;                        // neither muted nor silenced by a solo
    bool automated = false;                   // changes come from a curve and should be followed closely
};

/** A sampler voice's own oscillator. */
class LfoState
{
public:
    /** Its value -1..1, times its depth, after `seconds` more. */
    float next (const Lfo&, double seconds) noexcept;
    /** The depth it has reached. */
    [[nodiscard]] float reach() const noexcept { return depth; }

private:
    double age = 0, phase = 0;
    float depth = 0;
};

/** Voices and smoothing state of one channel. Outlives individual plans, so
    editing the project never interrupts sounding notes. Audio thread only,
    except for the peak meter. */
class ChannelRuntime
{
public:
    /** A step has no length of its own, so a one-shot sampler plays it to the end. */
    void noteOn (const ChannelSettings&, int pitch, float velocity, std::uint32_t noteId, bool step = false) noexcept;
    void noteOff (const ChannelSettings&, std::uint32_t noteId) noexcept;
    void releaseAll (const ChannelSettings&) noexcept;             // quick fade, used by stop and seek
    /** Adds up to kMaxSegment samples to left and right. False when it had nothing to add. */
    bool render (const ChannelSettings&, const PlayInfo&, double sampleRate, float* left, float* right, int numSamples) noexcept;
    /** The wheels of a keyboard: -1 to 1, and 0 to 1. Only synths listen. */
    void wheels (const ChannelSettings&, float bend, float modulation) noexcept;
    [[nodiscard]] int activeVoices() const noexcept;

    std::atomic<float> peak { 0.0f };              // UI takes it with exchange(0)

private:
    struct Voice
    {
        std::uint32_t noteId = 0, age = 0;
        EnvelopeState amp, filter;
        float velocity = 0.0f, pitch = 0.0f, targetPitch = 0.0f;
        float ic1 = 0, ic2 = 0;
        double position = 0;
        const SampleData* sample = nullptr;
        bool oneShot = false;
        bool backwards = false, primed = false;
        EnvelopeState panEnv, pitchEnv;       // the cutoff uses `filter`
        LfoState volumeLfo, panLfo, pitchLfo, cutoffLfo;
        float gainLeft = 1, gainRight = 1;    // of the oscillator and panning
        float ic1Right = 0, ic2Right = 0;
        float lastLeft = 0, lastRight = 0;
    };

    void kill (Voice&) noexcept;
    void renderSampler (const ChannelSettings&, double sampleRate, float* left, float* right, int n) noexcept;
    void follow (const PluginInstance*) noexcept;
    void follow (const SynthEngine*) noexcept;

    std::array<Voice, 16> voices {};
    std::array<std::uint32_t, 128> pluginNotes {};  // which note holds each key of the plugin; 0 = none
    const PluginInstance* playing = nullptr;       // the plugin those keys belong to; only ever compared
    const SynthEngine* singing = nullptr;          // the same for a synth
    int singingVoices = 0;
    float singingLeft = 0, singingRight = 0;       // what it gave last
    std::uint32_t ageCounter = 0;
    float gainLeft = 0, gainRight = 0;
    float cutoffLog = 0, resonance = 0;
    float residualLeft = 0, residualRight = 0;     // fades out the last value of cut-off voices
    bool primed = false;
};
} // namespace son
