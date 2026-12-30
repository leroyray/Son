#pragma once
#include "../Instruments/SampleData.h"
#include "../Mixer/MixerGraph.h"

/*  Audio clips as the audio thread plays them. */
namespace son
{
/** Windowed-sinc weights for reading a file at another speed than its own. */
class SincTable
{
public:
    static constexpr int taps = 32, phases = 256;
    explicit SincTable (double step);           // file frames per output sample
    [[nodiscard]] const float* row (int phase) const noexcept { return weights.data() + phase * taps; }

private:
    std::vector<float> weights;
};

struct PlanAudioClip
{
    Id id = 0;
    SamplePtr sample;
    std::shared_ptr<const SincTable> sinc;      // null when the file has the engine's rate
    Tick origin = 0, length = 0;                // the clip on the timeline, which its fades follow
    Tick from = 0, to = 0;                      // the part of it that is heard
    double offset = 0, step = 1;                // file frame at the origin, file frames per output sample
    double fadeIn = 0, fadeOut = 0;             // output samples
    float gain = 1;
    bool reversed = false;
};

/** Which device inputs a track listens to; -1 = none. */
struct InputPair { int left = -1, right = -1; };

class AudioTrackRuntime;
struct PlanAudioTrack
{
    Id id = 0;
    std::shared_ptr<AudioTrackRuntime> runtime;
    std::vector<PlanAudioClip> clips;           // sorted by `from`
    std::vector<PlanEdge> edges;
    InputPair monitor;                          // heard live
};

/** Plays the clips of one playlist track, or of one sound that has a mixer track of its own. Shared between plans, so edits do not interrupt it. */
class AudioTrackRuntime
{
public:
    /** Returns false when there is only silence. `inputs` may be null. */
    bool render (const PlanAudioTrack&, bool playing, double tick, double ticksPerSample, const float* const* inputs, int numInputs, int inputOffset,
                 double sampleRate, float* left, float* right, int n) noexcept;

private:
    struct Voice { Id clip = 0; const void* sample = nullptr; double next = 0; float gain = 0, nextLeft = 0, nextRight = 0; bool seen = false; };
    std::array<Voice, 32> voices {};            // clips of one track sounding at once
    float residualLeft = 0, residualRight = 0;  // what a cut left behind, fading out in a few milliseconds
    InputPair heard;
    float monitorGain = 0;
};
} // namespace son
