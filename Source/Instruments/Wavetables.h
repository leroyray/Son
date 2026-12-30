#pragma once
#include "SynthModel.h"
#include <memory>
#include <vector>

namespace son
{
/** Single cycles that a wavetable oscillator moves through. Each is kept in versions with fewer and fewer
    harmonics, half an octave apart, so that high notes do not alias. */
class Wavetable
{
public:
    static constexpr int size = 2048, levels = 21, maxFrames = 256;
    /** `cycles` holds frames of `size` samples. */
    explicit Wavetable (const std::vector<float>& cycles);

    struct Level { int size = 0, harmonics = 0; std::size_t offset = 0; };
    [[nodiscard]] int frames() const noexcept { return count; }
    [[nodiscard]] const Level& level (int i) const noexcept { return table[static_cast<std::size_t> (i)]; }
    /** One frame, with two samples more than its size, so reading between samples needs no wrapping. */
    [[nodiscard]] const float* data (int whichLevel, int frame) const noexcept { return samples[static_cast<std::size_t> (whichLevel)].data() + frame * (level (whichLevel).size + 2); }
    /** The richest level that stays clean when a cycle advances by `step` a sample. */
    [[nodiscard]] static int levelFor (double step) noexcept;
    /** For drawing. */
    [[nodiscard]] float at (float position, float phase) const noexcept;

private:
    int count = 0;
    std::array<Level, levels> table;
    std::array<std::vector<float>, levels> samples;
};
using WavetablePtr = std::shared_ptr<const Wavetable>;

struct NoiseTable
{
    static constexpr double sampleRate = 44100.0;
    std::vector<float> left, right;                 // one sample more than its size
    [[nodiscard]] int size() const noexcept { return static_cast<int> (left.size()) - 1; }
};
using NoisePtr = std::shared_ptr<const NoiseTable>;

/** Name and group of what is built in. */
[[nodiscard]] const std::vector<std::pair<const char*, const char*>>& wavetableNames();
[[nodiscard]] const std::vector<std::pair<const char*, const char*>>& noiseNames();
/** Made when first asked for, then shared for as long as somebody uses it. Any thread but the audio thread.
    An unknown name gives the first one. */
[[nodiscard]] WavetablePtr builtInWavetable (const std::string& name);
[[nodiscard]] WavetablePtr subWaves();
[[nodiscard]] NoisePtr builtInNoise (const std::string& name);
[[nodiscard]] WavetablePtr loadWavetable (const WaveSource&);

// The user's own tables.
[[nodiscard]] std::vector<float> builtInCycles (const std::string& name);
[[nodiscard]] std::vector<float> cyclesOf (const WaveSource&);
[[nodiscard]] std::string packCycles (const std::vector<float>&);
/** Empty if the text is damaged. */
[[nodiscard]] std::vector<float> unpackCycles (const std::string&);
/** Cuts a recording into cycles. `cycle` is the length of one in samples; 0 looks for a pitch, or
    takes 2048 when the length of the file suggests a wavetable. */
[[nodiscard]] std::vector<float> cyclesFromAudio (const std::vector<float>& audio, int cycle = 0);
/** x runs from -1 to 1 along a cycle, w from 0 to 1, and y from 0 to 1 along the table. Fills `cycles`, or tells
    what is wrong. Example: sin(w*2*pi + y*4*sin(w*6*pi)). */
[[nodiscard]] std::string cyclesFromFormula (const std::string& formula, int frames, std::vector<float>& cycles);
} // namespace son
