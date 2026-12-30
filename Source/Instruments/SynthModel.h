#pragma once
#include "../Mixer/EffectInfo.h"
#include "../Utilities/Cow.h"
#include <functional>
#include <string>

/*  What a synthesizer channel consists of. Plain data: every control is one float in one table, which
    drives files, automation, the modulation matrix and the window alike. */
namespace son
{
inline constexpr int kSynthOscs = 3, kSynthEnvs = 3, kSynthLfos = 8, kSynthMacros = 4, kModSlots = 16, kSynthVoices = 16, kMaxUnison = 16;

/** The modules of the synth's own effects rack. Files store the names in kFxKeys. */
enum class Fx { hyper, distortion, flanger, phaser, chorus, delay, compressor, reverb, equalizer, filter };
inline constexpr int kNumFx = 10;
inline constexpr std::array<const char*, kNumFx> kFxKeys { "hyper", "distortion", "flanger", "phaser", "chorus", "delay", "compressor", "reverb", "equalizer", "filter" };
inline constexpr std::array<const char*, kNumFx> kFxNames { "Hyper / Dimension", "Distortion", "Flanger", "Phaser", "Chorus", "Delay", "Compressor", "Reverb", "Equalizer", "Filter" };

/** Positions in SynthParams::values. Files store the keys in the table, not these numbers. */
namespace syn
{
    namespace osc { enum { on, octave, semi, fine, coarse, position, unison, detune, blend, phase, random, warpMode, warp, pan, level, stack, width, spread, filtered, partner, count }; }
    /** The last oscillator plays a wavetable like the others, or a sample. */
    namespace smp { enum { mode, root, track, reverse, loop, start, end, loopStart, loopEnd, fade, random, count }; }
    namespace env { enum { attack, hold, decay, sustain, release, count }; }
    namespace lfo { enum { rate, beats, sync, mode, triplet, dotted, rise, delay, smooth, kind, count }; }
    enum
    {
        oscs = 0,
        sample = oscs + kSynthOscs * osc::count,
        subOn = sample + static_cast<int> (smp::count), subShape, subOctave, subPan, subLevel, subFiltered, subDirect,
        noiseOn, noiseTrack, noiseOneShot, noisePhase, noiseRandom, noisePitch, noisePan, noiseLevel, noiseFiltered, noiseDirect,
        filterOn, filterType, cutoff, resonance, filterPan, filterDrive, filterFat, filterMix, filterTrack,
        envs,
        lfos = envs + kSynthEnvs * env::count,
        macros = lfos + kSynthLfos * lfo::count,
        mono = macros + kSynthMacros, legato, poly, glide, glideCurve, glideAlways, glideScaled, bendUp, bendDown,
        tune, velocityAmount, master, quality,
        voiceCount,                                 // all above are worked out for every voice, all below once
        amounts = voiceCount,                       // of the matrix
        fx = amounts + kModSlots
    };
    [[nodiscard]] constexpr int oscAt (int which, int p) noexcept { return oscs + which * osc::count + p; }
    [[nodiscard]] constexpr int smpAt (int p) noexcept { return sample + p; }
    [[nodiscard]] constexpr int envAt (int which, int p) noexcept { return envs + which * env::count + p; }
    [[nodiscard]] constexpr int lfoAt (int which, int p) noexcept { return lfos + which * lfo::count + p; }
}
inline constexpr int kSynthValues = 320;            // room for all; the table says how many there are
using SynthValues = std::array<float, kSynthValues>;

enum class Warp { off, sync, syncSoft, bendUp, bendDown, bendBoth, pwm, asymUp, asymDown, asymBoth, flip, mirror, quantize, fmOsc, amOsc, rmOsc, fmSub, fmNoise };
inline constexpr int kSampleOsc = kSynthOscs - 1;
enum class SampleLoop { off, forward, pingPong };
/** The oscillator that the FM, AM and RM warps of `osc` listen to; each has two to choose from. */
[[nodiscard]] constexpr int warpPartner (int osc, int choice) noexcept { return choice == 0 ? (osc == 0 ? 1 : 0) : (osc == 2 ? 1 : 2); }
enum class LfoMode { trigger, once, free };
enum class LfoKind { drawn, sine, random, lorenz, rossler };
enum class SynthFilter { mgLow6, mgLow12, mgLow18, mgLow24, low6, low12, low18, low24, high6, high12, high24, band12, band24, peak12, peak24, notch12, notch24,
                         lowHigh, lowBand, lowPeak, lowNotch, highBand, highPeak, bandPeak, morphLbh, morphLnh,
                         combPlus, combMinus, flangePlus, flangeMinus, phaser12, phaser24, phaser48, formant, ringMod, sampleHold };

struct SynthParamInfo
{
    ParamInfo info;
    std::string group;                              // "Osc A", "LFO 3", "Reverb"
    [[nodiscard]] bool modulates() const noexcept { return info.unit != Unit::choice; }
};
/** Every control, in the order of the numbers above; then for each effect its switch, its mix and its settings. */
[[nodiscard]] const std::vector<SynthParamInfo>& synthTable();
[[nodiscard]] const SynthValues& synthDefaults();
/** -1 if there is none. */
[[nodiscard]] int synthIndex (const std::string& key);

struct FxLayout
{
    int first = 0;                                  // the switch; the mix is next, then the settings
    std::vector<int> settings;                      // which setting of the processor each one is
    EffectValues rest {};                           // what the settings that are not offered stand at
    [[nodiscard]] int on() const noexcept { return first; }
    [[nodiscard]] int mix() const noexcept { return first + 1; }
    [[nodiscard]] int setting (int i) const noexcept { return first + 2 + i; }
};
[[nodiscard]] const FxLayout& fxLayout (Fx);
namespace hyper { enum { rate, detune, voices, size, dimension }; }
namespace drive { enum { type, amount, filter, cutoff, resonance, output }; }
namespace multi { enum { threshold, ratio, attack, release, makeup, multiband, low, mid, high }; }
[[nodiscard]] const std::vector<const char*>& warpNames();
[[nodiscard]] const std::vector<const char*>& filterNames();
/** What the FAT knob does for this filter. */
[[nodiscard]] const char* filterFatName (SynthFilter) noexcept;

/** A line of a drawn shape, 0 to 1 both ways. The bend is that of automation curves. */
struct ShapePoint { float x = 0, y = 0, bend = 0; bool operator== (const ShapePoint&) const = default; };
struct SynthShape
{
    std::vector<ShapePoint> points;                 // sorted by x, the first at 0 and the last at 1
    int grid = 8;
    bool operator== (const SynthShape&) const = default;
    [[nodiscard]] float at (float x) const noexcept;
};
[[nodiscard]] SynthShape triangleShape();
[[nodiscard]] SynthShape rampShape();
inline constexpr int kVelocityShape = kSynthLfos, kNoteShape = kSynthLfos + 1, kSynthShapes = kSynthLfos + 2;
using SynthShapes = std::array<SynthShape, kSynthShapes>;
[[nodiscard]] const SynthShapes& defaultShapes();

enum class ModSource { none, env1, env2, env3, lfo1, lfo2, lfo3, lfo4, lfo5, lfo6, lfo7, lfo8, velocity, note, macro1, macro2, macro3, macro4, wheel, bend, random, alternate };
inline constexpr int kModSources = 22;
/** Key in files, and the name. */
[[nodiscard]] const std::array<std::pair<const char*, const char*>, kModSources>& modSources();

/** One line of the matrix. Its amount is a control: values[syn::amounts + its number]. */
struct ModSlot
{
    ModSource source = ModSource::none, scaledBy = ModSource::none;
    int target = -1;                                // position in the table
    bool bipolar = false;                           // the source runs from -1 to 1 instead of 0 to 1
    float curve = 0;                                // bends the source, -1 to 1
    bool operator== (const ModSlot&) const = default;
    [[nodiscard]] bool active() const noexcept { return source != ModSource::none && target >= 0; }
};

/** A built-in table by name, or with data one of the user's own: frames of 2048 samples, 16 bit, as base64. */
struct WaveSource
{
    std::string name = "Basic Shapes";
    Cow<std::string> data;
    bool operator== (const WaveSource&) const = default;
};

struct SynthParams
{
    SynthValues values = synthDefaults();
    std::array<WaveSource, kSynthOscs> waves;
    std::string noise = "White";
    std::string sample;                             // what osc C plays as a sample: a file or a built-in drum
    Cow<SynthShapes> shapes { defaultShapes() };
    std::array<ModSlot, kModSlots> matrix;
    std::array<Fx, kNumFx> fxOrder { Fx::hyper, Fx::distortion, Fx::flanger, Fx::phaser, Fx::chorus, Fx::delay, Fx::compressor, Fx::reverb, Fx::equalizer, Fx::filter };
    std::array<std::string, kSynthMacros> macroNames { "MACRO 1", "MACRO 2", "MACRO 3", "MACRO 4" };
    std::string preset = "Init";
    bool operator== (const SynthParams&) const = default;

    [[nodiscard]] float& operator[] (int i) noexcept { return values[static_cast<std::size_t> (i)]; }
    [[nodiscard]] float operator[] (int i) const noexcept { return values[static_cast<std::size_t> (i)]; }
    [[nodiscard]] bool on (int i) const noexcept { return (*this)[i] > 0.5f; }
    /** Osc C plays its sample instead of its wavetable. */
    [[nodiscard]] bool samples (int osc) const noexcept { return osc == kSampleOsc && on (syn::smpAt (syn::smp::mode)); }
    [[nodiscard]] int choice (int i) const noexcept { return static_cast<int> ((*this)[i] + 0.5f); }
    float& osc (int which, int p) noexcept { return (*this)[syn::oscAt (which, p)]; }
    float& env (int which, int p) noexcept { return (*this)[syn::envAt (which, p)]; }
    float& lfo (int which, int p) noexcept { return (*this)[syn::lfoAt (which, p)]; }
    /** Fills the first free line of the matrix, or changes the one that joins the two already. False when it is full. */
    bool connect (ModSource, int target, float amount, bool bipolar = false);
    /** Empties a line, and puts its amount back to nothing. */
    void disconnect (int slot);
};

/** The synth that projects up to version 12 had: two plain oscillators, a filter, two envelopes and a sine. */
struct ClassicSynth
{
    int wave1 = 2, wave2 = 3;                       // sine, triangle, saw, square, noise
    float oscMix = 0.35f, osc2Semitones = 0, osc2Cents = 7;
    int filterType = 0;                             // low-pass, band-pass, high-pass
    float cutoffHz = 2400, resonance = 0.25f, filterEnvOctaves = 2;
    std::array<float, 4> amp { 0.004f, 0.25f, 0.65f, 0.18f }, filter { 0.002f, 0.3f, 0.2f, 0.2f };
    float lfoHz = 4, lfoDepth = 0;
    bool lfoToPitch = false;
    float glide = 0;
    /** The same sound. The mix becomes macro 1 and the LFO's depth macro 2, so automation still has one control to move. */
    [[nodiscard]] SynthParams upgrade() const;
    /** Where automation of an old control goes. False if the key is not one of the old ones that moved.
        `position` runs from 0 to 1, as in automation curves. */
    static bool moveTarget (std::string& key, std::function<float (float position)>& convert);
};

struct SynthPreset { const char* category; const char* name; SynthParams (*make)(); };
[[nodiscard]] const std::vector<SynthPreset>& synthPresets();
} // namespace son
