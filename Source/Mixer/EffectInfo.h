#pragma once
#include <array>
#include <vector>

/*  What each built-in effect is called and which parameters it has. Plain data,
    shared by the model, the project file, the audio code and the editor. */
namespace son
{
inline constexpr int kMaxEffectParams = 40;

// New types go at the end of the list in EffectInfo.cpp too. Files store the key, not the number.
enum class EffectType { none, equalizer, compressor, limiter, filter, distortion, saturation, bitcrusher,
                        chorus, flanger, phaser, delay, reverb, stereo, clipper, rack, plugin };
inline constexpr int kNumEffectTypes = 16;   // none and the built-in ones

enum class Unit { hertz, decibels, milliseconds, seconds, percent, ratio, number, gain, pan, semitones, cents, octaves, choice };

struct ParamInfo
{
    const char* key;
    const char* label;
    Unit unit;
    float low, high, initial;
    float middle = 0;                       // value at the slider's centre; 0 = linear
    std::vector<const char*> choices {};    // for Unit::choice: value is the index
    [[nodiscard]] bool isLinear() const noexcept { return middle == 0; }
};

struct EffectInfo
{
    const char* key;
    const char* name;
    float mix;                              // dry/wet of a new instance
    std::vector<ParamInfo> params;
};

[[nodiscard]] const EffectInfo& effectInfo (EffectType) noexcept;
using EffectValues = std::array<float, kMaxEffectParams>;
[[nodiscard]] EffectValues defaultValues (EffectType) noexcept;

struct EffectSetting { int index; float value; };
/** A starting point for one effect: what it does not name keeps its default. */
struct EffectPreset
{
    const char* name;
    std::vector<EffectSetting> values;
    float mix = -1;                         // below 0: the effect's usual one
};
[[nodiscard]] const std::vector<EffectPreset>& effectPresets (EffectType);

// Parameter positions, in the order of the tables. Later ones were added at the end of a table with a default that
// changes nothing, and ranges never change: projects store the values by key and automation as a share of the range.
namespace eq    { enum { lowCut, lowHz, lowGain, aHz, aGain, aQ, bHz, bGain, bQ, highHz, highGain, highCut, cHz, cGain, cQ, dHz, dGain, dQ, eHz, eGain, eQ, output }; }
/** The equalizer's bands from low to high, as they are numbered on screen. The two at the ends are shelves and have no width. */
struct EqBand { int hz, gain, q; };
inline constexpr std::array<EqBand, 7> kEqBands { { { eq::lowHz, eq::lowGain, -1 }, { eq::cHz, eq::cGain, eq::cQ }, { eq::aHz, eq::aGain, eq::aQ }, { eq::dHz, eq::dGain, eq::dQ },
                                                    { eq::bHz, eq::bGain, eq::bQ }, { eq::eHz, eq::eGain, eq::eQ }, { eq::highHz, eq::highGain, -1 } } };
namespace comp  { enum { threshold, ratio, attack, release, knee, makeup, detector }; }
namespace lim   { enum { gain, ceiling, release }; }
namespace filt  { enum { mode, cutoff, resonance, lfoRate, lfoDepth }; }
namespace dist  { enum { shape, drive, tone, output, asymmetry }; }
namespace sat   { enum { drive, warmth, output }; }
namespace crush { enum { bits, rate }; }
namespace mod   { enum { rate, depth, delay, stereo }; }                    // what chorus and flanger share
namespace chor  { enum { voices = 4, rate2, rate3, wave, cross }; }
namespace flang { enum { feedback = 4, damping, shape, invert, cross }; }
namespace phase { enum { rate, depth, centre, feedback, stereo, stages, output }; }
namespace echo  { enum { sync, time, feedback, lowCut, highCut, pingPong, input, offset, smoothing, keepPitch, modRate, modDepth, diffusion, spread, drive, clip, symmetry, bits, rate, tone, width }; }
namespace verb  { enum { size, decay, preDelay, damping, lowCut, width, source, highCut, diffusion, bass, cross, modRate, modDepth, early }; }
namespace image { enum { width, monoBelow }; }
namespace clipp { enum { threshold, post }; }

/** The distortion rack: four places, each empty or holding one of four modules. A module is there at most once. */
enum class RackModule { none, distortion, filter, chorus, speaker };
inline constexpr int kRackPlaces = 4;
namespace rack
{
    enum { place1, place2, place3, place4, clip,
           switches,                                                        // on, in, mix, out of each module in turn
           distType = switches + 16, distDrive, distAsymmetry, distTone,
           filtType, filtCutoff, filtResonance,
           chorDelay, chorDepth, chorSpeed, chorFeedback, chorColour,
           speakType, speakIn, speakOut };
    enum Common { on, in, mix, out };
    [[nodiscard]] constexpr int common (RackModule m, Common c) noexcept { return switches + (static_cast<int> (m) - 1) * 4 + c; }
}
} // namespace son
