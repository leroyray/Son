#pragma once
#include "../Automation/Automation.h"
#include "../Mixer/Effects.h"
#include "EnvelopeState.h"
#include "SampleData.h"
#include "SynthEffects.h"
#include "Wavetables.h"
#include <atomic>

namespace son
{
/** Drawn shapes as tables, so the audio thread need not search for points. */
struct ShapeTables
{
    static constexpr int size = 1024;
    std::array<std::array<float, size + 1>, kSynthShapes> value;
    explicit ShapeTables (const SynthShapes&);
    [[nodiscard]] float at (int shape, float x) const noexcept
    {
        const float p = std::clamp (x, 0.0f, 1.0f) * size;
        const int i = std::min (size - 1, static_cast<int> (p));
        const auto& v = value[static_cast<std::size_t> (shape)];
        return v[static_cast<std::size_t> (i)] + (v[static_cast<std::size_t> (i) + 1] - v[static_cast<std::size_t> (i)]) * (p - static_cast<float> (i));
    }
};

/** What the synth reads while it plays. Never changes once made. */
struct SynthTables
{
    std::array<WavetablePtr, kSynthOscs> waves;
    WavetablePtr sub;
    NoisePtr noise;
    ShapeTables shapes;
    SamplePtr sample;                                               // null if there is none, or not yet
};

/** For the window: what the newest voice is doing. Written by the audio thread, read whenever. */
struct SynthMonitor
{
    std::atomic<bool> sounding { false };
    std::array<std::atomic<float>, kSynthValues> values {};     // where modulation has taken each control
    std::array<std::atomic<float>, kSynthLfos> lfoPhase {}, lfoValue {};
    std::array<std::atomic<float>, kSynthEnvs> envelope {};
    std::array<std::atomic<int>, kSynthEnvs> stage {};
    std::atomic<float> samplePlace { -1 };                      // 0 to 1 through the whole sample, -1 when it is not playing
    std::atomic<float> velocity { 0 }, note { 0 }, wheel { 0 }, bend { 0 };
};

/** One wave of an oscillator as it sounds, for drawing. For the FM modes a sine stands in for what modulates. */
[[nodiscard]] float warpedWave (const Wavetable&, float position, Warp, float warp, float phase) noexcept;

using SynthFx = std::array<std::shared_ptr<EffectProcessor>, kNumFx>;

/** The voices of one synth channel, with everything between a key and the channel's fader. Outlives plans.
    Everything but the constructor and the monitor belongs to the audio thread. */
class SynthEngine
{
public:
    explicit SynthEngine (double sampleRate);
    void noteOn (const SynthParams&, int pitch, float velocity, std::uint32_t noteId) noexcept;
    void noteOff (const SynthParams&, std::uint32_t noteId) noexcept;
    void releaseAll() noexcept;                                     // quick fade, used by stop and seek
    void setBend (float v) noexcept { bend = v; }                   // -1 to 1
    void setWheel (float v) noexcept { wheel = v; }                 // 0 to 1
    /** Writes up to kMaxSegment samples. False when there was nothing to write. */
    bool render (const SynthParams&, const SynthTables&, const SynthFx&, const PlayInfo&, bool automated, float* left, float* right, int n) noexcept;
    [[nodiscard]] int activeVoices() const noexcept;
    [[nodiscard]] double sampleRate() const noexcept { return rate; }
    /** Sends a click through the filter of these settings. For drawing, on an engine of its own. */
    void filterClick (const SynthParams&, float* out, int n) noexcept;
    SynthMonitor monitor;

private:
    static constexpr int controlPeriod = 16, mostInner = controlPeriod * 2, combSize = 8192;

    struct Sources { std::array<float, kModSources> value {}, fade {}; };      // 0 to 1, and how far an LFO has risen
    using Envelopes = std::array<EnvelopeCoefficients, kSynthEnvs>;
    struct Unison
    {
        std::array<std::uint32_t, kMaxUnison> phase {};
        double semis = -1000, base = 0, step = -1;                  // the last pitch, and what followed from it
        int level = 0;
    };
    struct SampleRun
    {
        std::array<double, kMaxUnison> at {};                       // in samples of the file, forwards even when it is reversed
        std::array<bool, kMaxUnison> back {}, looped {}, ended {};
        const SampleData* playing = nullptr;
        float shown = 0;                                            // where the first of them is, for the window
        std::array<float, 2> last {}, jump {};                      // evens out the step when it starts over in the middle of a note
    };
    struct LfoRun { double phase = 0, age = 0; float value = 0, fade = 1, x = 0.1f, y = 0, z = 20, held = 0; bool primed = false; };
    struct FilterRun
    {
        struct Side { std::array<float, 4> ic1 {}, ic2 {}; std::array<float, 8> pole {}; float feedback = 0, held = 0; };
        std::array<Side, 2> side;
        float phase = 0;                                            // of the ring modulator and of sample & hold
        std::uint32_t write = 0;
        int type = -1;
        bool same = true;                                           // both sides have heard the same so far
    };
    struct Voice
    {
        std::uint32_t noteId = 0, age = 0;
        bool held = false, primed = false, noiseDone = false;
        float velocity = 0, pitch = 0, from = 0, target = 0, glided = 1;    // how far the glide has come
        Sources sources;
        float randomValue = 0, alternate = 0;
        std::array<Unison, kSynthOscs> osc;
        SampleRun sample;
        std::uint32_t subPhase = 0;
        double noisePosition = 0;
        std::array<EnvelopeState, kSynthEnvs> env;
        std::array<LfoRun, kSynthLfos> lfo;
        FilterRun filter;
        // What the last stretch ended at, so the next can glide on from there.
        std::array<float, kSynthOscs> position {}, warp {};
        std::array<std::array<float, 2>, kSynthOscs + 2> gain {};
        std::array<std::array<float, mostInner>, kSynthOscs> mono {};       // for the other oscillator to use
        float mix = 1, drive = 0;
        float lastLeft = 0, lastRight = 0, lastDirectLeft = 0, lastDirectRight = 0;
        [[nodiscard]] bool active() const noexcept { return env[0].active(); }
    };
    struct Held { std::uint32_t id = 0; int pitch = 0; float velocity = 0; };
    using Values = std::array<float, syn::voiceCount>;
    struct Buses { std::array<float, mostInner> left {}, right {}, directLeft {}, directRight {}; };

    void startVoice (const SynthParams&, Voice&, int pitch, float velocity, std::uint32_t id, bool restart, bool slide) noexcept;
    void kill (Voice&) noexcept;
    void renderVoice (Voice&, std::size_t index, const SynthParams&, const SynthTables&, const Envelopes&, const Envelopes& coarse, const PlayInfo&, int count, int inner, Buses&, bool watched) noexcept;
    void runLfo (LfoRun&, int which, const SynthTables&, const Values&, const PlayInfo&, float rateFactor, double seconds) noexcept;
    [[nodiscard]] Envelopes envelopes (const Values&, double innerRate) const noexcept;
    void findRoutes (const SynthParams&) noexcept;
    void oscillator (Voice&, int which, const Values&, const Wavetable&, const float* modulator, double pitch, double innerRate, int inner, float* left, float* right, bool wantsMono) noexcept;
    void sampler (Voice&, const Values&, const SampleData*, double pitch, double innerRate, int inner, float* left, float* right, bool wantsMono) noexcept;
    void filter (Voice&, std::size_t index, const Values&, double innerRate, int inner, float* left, float* right) noexcept;
    void renderFx (const SynthParams&, const SynthFx&, const PlayInfo&, bool automated, float* left, float* right, int n) noexcept;
    [[nodiscard]] float work (int i, float value) const noexcept { return logarithmic[static_cast<std::size_t> (i)] ? std::log2 (value) : value; }
    [[nodiscard]] float moved (int target, float workValue, float by) const noexcept;
    [[nodiscard]] float matrixValue (const SynthParams&, const Sources&, int slot) const noexcept;
    void globalSources (Sources&, const SynthTables&) const noexcept;
    float noise() noexcept;

    const double rate;
    std::vector<ParamScale> scales;
    std::array<bool, kSynthValues> logarithmic {};
    std::array<int, kModSlots> timing {}, moving {}, global {};     // lines of the matrix that move envelopes and LFOs, the voice, and the effects
    int numTiming = 0, numMoving = 0, numGlobal = 0;
    std::array<bool, kSynthLfos> lfoUsed {};
    std::array<bool, kSynthEnvs> envUsed {};
    std::array<float, kSynthValues> lowest {}, highest {}, reach {};    // of the scales, in octaves where they are logarithmic
    std::array<bool, syn::voiceCount> steps {};
    std::array<Voice, kSynthVoices> voices;
    std::vector<float> comb;                                        // for every voice and side
    std::array<Held, 32> keys {};
    int numKeys = 0;
    Values smooth {};                                               // what the controls stand at, gliding
    bool primed = false;
    std::array<LfoRun, kSynthLfos> freeLfos;
    bool alternating = false;
    std::uint32_t ageCounter = 0, noiseState = 0x12345678u;
    float lastPitch = -1, bend = 0, wheel = 0, bendNow = 0, wheelNow = 0;
    std::array<HalfBand, 4> halves;
    float residualLeft = 0, residualRight = 0, residualDirectLeft = 0, residualDirectRight = 0;
    std::array<float, kNumFx> fxOn {};
    std::array<GlidingValues, kNumFx> fxValues {};
    std::array<float, kNumFx> fxMix {};
    bool fxPrimed = false;
    Sources lastSources {};
    double quiet = 0;                                               // seconds without a voice or an echo
    bool running = false;
    float master = 1;
};
} // namespace son
