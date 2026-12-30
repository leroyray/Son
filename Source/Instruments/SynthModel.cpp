#include "SynthModel.h"
#include "../Automation/Automation.h"
#include <algorithm>
#include <cmath>
#include <deque>
#include <unordered_map>

namespace son
{
namespace
{
const std::vector<const char*> kOffOn { "off", "on" };

const std::vector<ParamInfo>& hyperParams()
{
    static const std::vector<ParamInfo> list {
        { "rate", "Rate", Unit::percent, 0, 1, 0.4f }, { "detune", "Detune", Unit::percent, 0, 1, 0.25f }, { "voices", "Unison", Unit::choice, 0, 6, 3, 0, { "1", "2", "3", "4", "5", "6", "7" } },
        { "size", "Size", Unit::percent, 0, 1, 0.5f }, { "dimension", "Dimension", Unit::percent, 0, 1, 0 } };
    return list;
}
const std::vector<ParamInfo>& driveParams()
{
    static const std::vector<ParamInfo> list {
        { "type", "Type", Unit::choice, 0, 13, 0, 0, { "tube", "tape", "soft clip", "hard clip", "diode 1", "diode 2", "linear fold", "sine fold", "zero-square", "downsample", "asymmetric", "rectify", "sine shaper", "overdrive" } },
        { "amount", "Drive", Unit::percent, 0, 1, 0.25f }, { "filter", "Filter", Unit::choice, 0, 2, 0, 0, { "off", "pre", "post" } },
        { "cutoff", "Frequency", Unit::hertz, 20, 20000, 2000, 900 }, { "resonance", "Resonance", Unit::percent, 0, 1, 0.1f }, { "output", "Output", Unit::decibels, -24, 12, 0 } };
    return list;
}
const std::vector<ParamInfo>& multiParams()
{
    static const std::vector<ParamInfo> list {
        { "threshold", "Threshold", Unit::decibels, -60, 0, -18 }, { "ratio", "Ratio", Unit::ratio, 1, 20, 4, 4 }, { "attack", "Attack", Unit::milliseconds, 0.1f, 200, 10, 15 },
        { "release", "Release", Unit::milliseconds, 5, 1000, 100, 120 }, { "makeup", "Gain", Unit::decibels, 0, 24, 0 }, { "multiband", "Multiband", Unit::choice, 0, 1, 0, 0, kOffOn },
        { "low", "Low", Unit::percent, 0, 2, 1 }, { "mid", "Mid", Unit::percent, 0, 2, 1 }, { "high", "High", Unit::percent, 0, 2, 1 } };
    return list;
}

struct FxSource { const std::vector<ParamInfo>* params; std::vector<int> offered; float mix; EffectType type; };
FxSource fxSource (Fx f)
{
    const auto shared = [] (EffectType t, std::vector<int> offered) { return FxSource { &effectInfo (t).params, std::move (offered), effectInfo (t).mix, t }; };
    switch (f)
    {
        case Fx::hyper:      return { &hyperParams(), { 0, 1, 2, 3, 4 }, 0.5f, EffectType::none };
        case Fx::distortion: return { &driveParams(), { 0, 1, 2, 3, 4, 5 }, 1.0f, EffectType::none };
        case Fx::flanger:    return shared (EffectType::flanger, { mod::rate, mod::depth, mod::delay, mod::stereo, flang::feedback, flang::damping });
        case Fx::phaser:     return shared (EffectType::phaser, { phase::rate, phase::depth, phase::centre, phase::feedback, phase::stereo, phase::stages });
        case Fx::chorus:     return shared (EffectType::chorus, { mod::rate, mod::depth, mod::delay, mod::stereo, chor::voices, chor::cross });
        case Fx::delay:      return shared (EffectType::delay, { echo::sync, echo::time, echo::feedback, echo::lowCut, echo::highCut, echo::pingPong, echo::offset, echo::modDepth, echo::drive });
        case Fx::compressor: return { &multiParams(), { 0, 1, 2, 3, 4, 5, 6, 7, 8 }, 1.0f, EffectType::none };
        case Fx::reverb:     return shared (EffectType::reverb, { verb::size, verb::decay, verb::preDelay, verb::damping, verb::lowCut, verb::highCut, verb::width, verb::modDepth, verb::early });
        case Fx::equalizer:  return shared (EffectType::equalizer, { eq::lowHz, eq::lowGain, eq::aHz, eq::aGain, eq::aQ, eq::bHz, eq::bGain, eq::bQ, eq::highHz, eq::highGain });
        case Fx::filter:     return shared (EffectType::filter, { filt::mode, filt::cutoff, filt::resonance, filt::lfoRate, filt::lfoDepth });
    }
    return shared (EffectType::filter, {});
}

struct Table
{
    std::deque<std::string> words;                          // a deque keeps them in place
    std::vector<SynthParamInfo> list;
    std::array<FxLayout, kNumFx> fx;
    SynthValues defaults {};
    std::unordered_map<std::string, int> places;

    const char* word (std::string s) { return words.emplace_back (std::move (s)).c_str(); }
    void add (const std::string& group, const std::string& key, const std::string& label, Unit unit, float low, float high, float initial, float middle = 0, std::vector<const char*> choices = {})
    {
        list.push_back ({ { word (key), word (label), unit, low, high, initial, middle, std::move (choices) }, group });
    }
    void toggle (const std::string& group, const std::string& key, const std::string& label, bool initial) { add (group, key, label, Unit::choice, 0, 1, initial ? 1.0f : 0.0f, 0, kOffOn); }

    Table()
    {
        std::vector<const char*> upTo16;
        for (int i = 1; i <= 16; ++i) upTo16.push_back (word (std::to_string (i)));
        for (int i = 0; i < kSynthOscs; ++i)
        {
            const std::string letter (1, static_cast<char> ('A' + i)), g = "Osc " + letter, k = "osc" + letter;
            toggle (g, k + "On", "On", i == 0);
            add (g, k + "Octave", "Octave", Unit::octaves, -4, 4, 0);
            add (g, k + "Semi", "Semitones", Unit::semitones, -12, 12, 0);
            add (g, k + "Fine", "Fine", Unit::cents, -100, 100, 0);
            add (g, k + "Coarse", "Coarse pitch", Unit::semitones, -64, 64, 0);
            add (g, k + "Position", "WT position", Unit::percent, 0, 1, 0);
            add (g, k + "Unison", "Unison", Unit::choice, 0, 15, 0, 0, upTo16);
            add (g, k + "Detune", "Detune", Unit::percent, 0, 1, 0.25f);
            add (g, k + "Blend", "Blend", Unit::percent, 0, 1, 0.75f);
            add (g, k + "Phase", "Phase", Unit::percent, 0, 1, 0.5f);
            add (g, k + "Random", "Random phase", Unit::percent, 0, 1, 1);
            add (g, k + "WarpMode", "Warp mode", Unit::choice, 0, static_cast<float> (warpNames().size() - 1), 0, 0, warpNames());
            add (g, k + "Warp", "Warp", Unit::percent, 0, 1, 0);
            add (g, k + "Pan", "Pan", Unit::pan, -1, 1, 0);
            add (g, k + "Level", "Level", Unit::percent, 0, 1, 0.75f);
            add (g, k + "Stack", "Unison stack", Unit::choice, 0, 8, 0, 0, { "off", "12 (1x)", "12 (2x)", "12+7 (1x)", "12+7 (2x)", "centre -12", "centre -24", "major", "minor" });
            add (g, k + "Width", "Unison width", Unit::percent, 0, 1, 1);
            add (g, k + "Spread", "Unison WT spread", Unit::percent, 0, 1, 0);
            toggle (g, k + "Filtered", "To filter", true);
            add (g, k + "Partner", "Warp source", Unit::choice, 0, 1, 0, 0, i == 0 ? std::vector<const char*> { "osc B", "osc C" } : i == 1 ? std::vector<const char*> { "osc A", "osc C" } : std::vector<const char*> { "osc A", "osc B" });
        }
        {
            const std::string g = std::string ("Osc ") + static_cast<char> ('A' + kSampleOsc);
            constexpr std::array<const char*, 12> tones { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
            std::vector<const char*> notes;
            for (int i = 0; i < 128; ++i) notes.push_back (word (tones[static_cast<std::size_t> (i % 12)] + std::to_string (i / 12 - 1)));
            add (g, "sampleMode", "Plays", Unit::choice, 0, 1, 0, 0, { "wavetable", "sample" });
            add (g, "sampleRoot", "Sample root note", Unit::choice, 0, 127, 60, 0, notes);
            toggle (g, "sampleTrack", "Sample follows keys", true);
            toggle (g, "sampleReverse", "Sample reversed", false);
            add (g, "sampleLoop", "Sample loop", Unit::choice, 0, 2, 0, 0, { "no loop", "loop", "ping-pong" });
            add (g, "sampleStart", "Sample start", Unit::percent, 0, 1, 0);
            add (g, "sampleEnd", "Sample end", Unit::percent, 0, 1, 1);
            add (g, "sampleLoopStart", "Loop start", Unit::percent, 0, 1, 0);
            add (g, "sampleLoopEnd", "Loop end", Unit::percent, 0, 1, 1);
            add (g, "sampleFade", "Loop crossfade", Unit::percent, 0, 1, 0);
            add (g, "sampleRandom", "Sample random start", Unit::percent, 0, 1, 0);
        }
        toggle ("Sub", "subOn", "On", false);
        add ("Sub", "subShape", "Shape", Unit::choice, 0, 5, 0, 0, { "sine", "rounded", "triangle", "saw", "square", "pulse" });
        add ("Sub", "subOctave", "Octave", Unit::octaves, -4, 4, 0);
        add ("Sub", "subPan", "Pan", Unit::pan, -1, 1, 0);
        add ("Sub", "subLevel", "Level", Unit::percent, 0, 1, 0.75f);
        toggle ("Sub", "subFiltered", "To filter", false);
        toggle ("Sub", "subDirect", "Direct out", false);
        toggle ("Noise", "noiseOn", "On", false);
        toggle ("Noise", "noiseTrack", "Key tracking", false);
        toggle ("Noise", "noiseOneShot", "One-shot", false);
        add ("Noise", "noisePhase", "Start", Unit::percent, 0, 1, 0);
        add ("Noise", "noiseRandom", "Random start", Unit::percent, 0, 1, 1);
        add ("Noise", "noisePitch", "Pitch", Unit::semitones, -48, 48, 0);
        add ("Noise", "noisePan", "Pan", Unit::pan, -1, 1, 0);
        add ("Noise", "noiseLevel", "Level", Unit::percent, 0, 1, 0.25f);
        toggle ("Noise", "noiseFiltered", "To filter", false);
        toggle ("Noise", "noiseDirect", "Direct out", false);
        toggle ("Filter", "filterOn", "On", false);
        add ("Filter", "filterType", "Type", Unit::choice, 0, static_cast<float> (filterNames().size() - 1), 1, 0, filterNames());
        add ("Filter", "cutoffHz", "Cutoff", Unit::hertz, 20, 20000, 2400, 900);
        add ("Filter", "resonance", "Resonance", Unit::percent, 0, 1, 0.1f);
        add ("Filter", "filterPan", "Left/right offset", Unit::pan, -1, 1, 0);
        add ("Filter", "filterDrive", "Drive", Unit::percent, 0, 1, 0);
        add ("Filter", "filterFat", "Fat", Unit::percent, 0, 1, 0);
        add ("Filter", "filterMix", "Mix", Unit::percent, 0, 1, 1);
        toggle ("Filter", "filterTrack", "Key tracking", false);
        const std::array<const char*, kSynthEnvs> envKeys { "amp", "filter", "env3" };
        for (std::size_t i = 0; i < envKeys.size(); ++i)
        {
            const std::string g = "Env " + std::to_string (i + 1), k = envKeys[i];
            add (g, k + "Attack", "Attack", Unit::seconds, 0, 5, 0.0005f, 0.2f);
            add (g, k + "Hold", "Hold", Unit::seconds, 0, 5, 0, 0.2f);
            add (g, k + "Decay", "Decay", Unit::seconds, 0.001f, 5, 1, 0.3f);
            add (g, k + "Sustain", "Sustain", Unit::percent, 0, 1, i == 0 ? 1.0f : 0.0f);
            add (g, k + "Release", "Release", Unit::seconds, 0.001f, 5, 0.015f, 0.3f);
        }
        for (int i = 1; i <= kSynthLfos; ++i)
        {
            const std::string g = "LFO " + std::to_string (i), k = "lfo" + std::to_string (i);
            add (g, k + "Rate", "Rate", Unit::hertz, 0.01f, 100, 4, 4);
            add (g, k + "Beats", "Rate in beats", Unit::choice, 0, 10, 5, 0, { "8 bar", "4 bar", "2 bar", "1 bar", "1/2", "1/4", "1/8", "1/16", "1/32", "1/64", "1/128" });
            toggle (g, k + "Sync", "BPM", true);
            add (g, k + "Mode", "Mode", Unit::choice, 0, 2, 2, 0, { "trigger", "envelope", "off" });
            toggle (g, k + "Triplet", "Triplet", false);
            toggle (g, k + "Dotted", "Dotted", false);
            add (g, k + "Rise", "Rise", Unit::seconds, 0, 5, 0, 0.3f);
            add (g, k + "Delay", "Delay", Unit::seconds, 0, 5, 0, 0.3f);
            add (g, k + "Smooth", "Smooth", Unit::percent, 0, 1, 0);
            add (g, k + "Kind", "Source", Unit::choice, 0, 4, 0, 0, { "drawn", "sine", "sample & hold", "chaos: Lorenz", "chaos: Rossler" });
        }
        for (int i = 1; i <= kSynthMacros; ++i) add ("Macro", "macro" + std::to_string (i), "Macro " + std::to_string (i), Unit::percent, 0, 1, 0);
        toggle ("Voicing", "mono", "Mono", false);
        toggle ("Voicing", "legato", "Legato", false);
        add ("Voicing", "poly", "Voices", Unit::choice, 0, 15, 7, 0, upTo16);
        add ("Voicing", "glide", "Glide", Unit::seconds, 0, 1, 0, 0.15f);
        add ("Voicing", "glideCurve", "Glide curve", Unit::percent, -1, 1, 0);
        toggle ("Voicing", "glideAlways", "Glide always", false);
        toggle ("Voicing", "glideScaled", "Glide scaled", false);
        add ("Voicing", "bendUp", "Bend up", Unit::semitones, 0, 24, 2);
        add ("Voicing", "bendDown", "Bend down", Unit::semitones, 0, 24, 2);
        add ("Global", "tune", "Master tune", Unit::semitones, -24, 24, 0);
        add ("Global", "velocityAmount", "Velocity to volume", Unit::percent, 0, 1, 1);
        add ("Global", "master", "Master", Unit::gain, 0, 2, 1);
        add ("Global", "quality", "Oversampling", Unit::choice, 0, 1, 0, 0, { "1x", "2x" });
        jassert (static_cast<int> (list.size()) == syn::voiceCount);
        for (int i = 1; i <= kModSlots; ++i) add ("Matrix", "amount" + std::to_string (i), "Amount " + std::to_string (i), Unit::percent, -1, 1, 0);
        for (int i = 0; i < kNumFx; ++i)
        {
            const auto n = static_cast<std::size_t> (i);
            const auto source = fxSource (static_cast<Fx> (i));
            auto& layout = fx[n];
            const std::string g = kFxNames[n], k = std::string (kFxKeys[n]) + ".";
            layout.first = static_cast<int> (list.size());
            layout.settings = source.offered;
            for (std::size_t p = 0; p < source.params->size(); ++p) layout.rest[p] = (*source.params)[p].initial;
            toggle (g, k + "on", "On", false);
            add (g, k + "mix", "Mix", Unit::percent, 0, 1, source.mix);
            for (int p : source.offered)
            {
                const auto& x = (*source.params)[static_cast<std::size_t> (p)];
                add (g, k + x.key, x.label, x.unit, x.low, x.high, x.initial, x.middle, x.choices);
            }
        }
        jassert (list.size() <= defaults.size());
        for (std::size_t i = 0; i < list.size(); ++i) { defaults[i] = list[i].info.initial; places[list[i].info.key] = static_cast<int> (i); }
    }
};
const Table& table() { static const Table t; return t; }
}

const std::vector<const char*>& warpNames()
{
    static const std::vector<const char*> names { "OFF", "SYNC", "SYNC SOFT", "BEND +", "BEND -", "BEND +/-", "PWM", "ASYM +", "ASYM -", "ASYM +/-", "FLIP", "MIRROR", "QUANTIZE", "FM OSC", "AM OSC", "RM OSC", "FM SUB", "FM NOISE" };
    return names;
}
const std::vector<const char*>& filterNames()
{
    static const std::vector<const char*> names { "MG Low 6", "MG Low 12", "MG Low 18", "MG Low 24", "Low 6", "Low 12", "Low 18", "Low 24", "High 6", "High 12", "High 24", "Band 12", "Band 24", "Peak 12", "Peak 24", "Notch 12", "Notch 24",
        "Low + High", "Low + Band", "Low + Peak", "Low + Notch", "High + Band", "High + Peak", "Band + Peak", "Morph L-B-H", "Morph L-N-H", "Comb +", "Comb -", "Flange +", "Flange -", "Phaser 12", "Phaser 24", "Phaser 48", "Formant", "Ring mod", "Sample & hold" };
    return names;
}
const char* filterFatName (SynthFilter f) noexcept
{
    if (f >= SynthFilter::lowHigh && f <= SynthFilter::bandPeak) return "FREQ 2";
    if (f == SynthFilter::morphLbh || f == SynthFilter::morphLnh) return "MORPH";
    if (f >= SynthFilter::combPlus && f <= SynthFilter::flangeMinus) return "DAMP";
    if (f >= SynthFilter::phaser12 && f <= SynthFilter::phaser48) return "SPREAD";
    if (f == SynthFilter::formant) return "FORMANT";
    if (f == SynthFilter::ringMod) return "AM-RM";
    return "FAT";
}

const std::vector<SynthParamInfo>& synthTable() { return table().list; }
const SynthValues& synthDefaults() { return table().defaults; }
int synthIndex (const std::string& key) { const auto it = table().places.find (key); return it == table().places.end() ? -1 : it->second; }
const FxLayout& fxLayout (Fx f) { return table().fx[static_cast<std::size_t> (f)]; }

// ---- Shapes ------------------------------------------------------------------------------------

float SynthShape::at (float x) const noexcept
{
    if (points.empty()) return 0;
    const auto next = std::upper_bound (points.begin(), points.end(), x, [] (float t, const ShapePoint& p) { return t < p.x; });
    if (next == points.begin()) return points.front().y;
    if (next == points.end()) return points.back().y;
    const auto& a = *std::prev (next);
    const float width = next->x - a.x;
    return width <= 0 ? next->y : a.y + (next->y - a.y) * static_cast<float> (bentLine (static_cast<double> ((x - a.x) / width), a.bend));
}
SynthShape triangleShape() { return { { { 0, 0 }, { 0.5f, 1 }, { 1, 0 } }, 8 }; }
SynthShape rampShape() { return { { { 0, 0 }, { 1, 1 } }, 4 }; }
const SynthShapes& defaultShapes()
{
    static const SynthShapes shapes = [] { SynthShapes s; s.fill (triangleShape()); s[kVelocityShape] = s[kNoteShape] = rampShape(); return s; }();
    return shapes;
}

const std::array<std::pair<const char*, const char*>, kModSources>& modSources()
{
    static const std::array<std::pair<const char*, const char*>, kModSources> list { { { "none", "-" }, { "env1", "ENV 1" }, { "env2", "ENV 2" }, { "env3", "ENV 3" },
        { "lfo1", "LFO 1" }, { "lfo2", "LFO 2" }, { "lfo3", "LFO 3" }, { "lfo4", "LFO 4" }, { "lfo5", "LFO 5" }, { "lfo6", "LFO 6" }, { "lfo7", "LFO 7" }, { "lfo8", "LFO 8" },
        { "velocity", "VELO" }, { "note", "NOTE" }, { "macro1", "MACRO 1" }, { "macro2", "MACRO 2" }, { "macro3", "MACRO 3" }, { "macro4", "MACRO 4" },
        { "wheel", "MOD WHEEL" }, { "bend", "PITCH WHEEL" }, { "random", "RANDOM" }, { "alternate", "ALTERNATE" } } };
    return list;
}

bool SynthParams::connect (ModSource source, int target, float amount, bool bipolar)
{
    int slot = -1;
    for (int i = 0; i < kModSlots; ++i)
    {
        const auto& m = matrix[static_cast<std::size_t> (i)];
        if (m.active() && m.source == source && m.target == target) { slot = i; break; }
        if (! m.active() && slot < 0) slot = i;
    }
    if (slot < 0) return false;
    auto& m = matrix[static_cast<std::size_t> (slot)];
    if (! m.active()) m = {};
    m.source = source;
    m.target = target;
    m.bipolar = bipolar;
    (*this)[syn::amounts + slot] = std::clamp (amount, -1.0f, 1.0f);
    return true;
}
void SynthParams::disconnect (int slot)
{
    matrix[static_cast<std::size_t> (slot)] = {};
    (*this)[syn::amounts + slot] = 0;
}

// ---- The synth of older projects ----------------------------------------------------------------

namespace
{
const float kCutoffOctaves = std::log2 (1000.0f);           // what an amount of 1 moves the cutoff by
constexpr std::array<float, 4> kBasicPlace { 1.0f, 2.0f / 3.0f, 0.0f, 1.0f / 3.0f };    // of sine, triangle, saw and square in Basic Shapes
}

SynthParams ClassicSynth::upgrade() const
{
    SynthParams s;
    const std::array<int, 2> waves { wave1, wave2 };
    for (int i = 0; i < 2; ++i)
    {
        const int wave = waves[static_cast<std::size_t> (i)];
        const bool noisy = wave > 3;
        s.osc (i, syn::osc::on) = noisy ? 0.0f : 1.0f;
        if (noisy) s[syn::noiseOn] = s[syn::noiseFiltered] = 1;
        else s.osc (i, syn::osc::position) = kBasicPlace[static_cast<std::size_t> (std::clamp (wave, 0, 3))];
        s.osc (i, syn::osc::random) = 0;
        s.osc (i, syn::osc::phase) = wave == 0 ? 0.0f : 0.25f;
        // The mix: from all of osc 1 to all of osc 2.
        const int level = noisy ? static_cast<int> (syn::noiseLevel) : syn::oscAt (i, syn::osc::level);
        const bool both = wave1 > 3 && wave2 > 3;
        s[level] = i == 0 || both ? 1.0f : 0.0f;
        if (! both) s.connect (ModSource::macro1, level, i == 0 ? -1.0f : 1.0f);
    }
    s[syn::macros] = oscMix;
    s.macroNames[0] = "OSC MIX";
    s.osc (1, syn::osc::coarse) = osc2Semitones;
    s.osc (1, syn::osc::fine) = osc2Cents;
    s[syn::filterOn] = 1;
    s[syn::filterType] = static_cast<float> (filterType == 0 ? SynthFilter::low12 : filterType == 1 ? SynthFilter::band12 : SynthFilter::high12);
    s[syn::cutoff] = cutoffHz;
    s[syn::resonance] = resonance;
    for (int i = 0; i < 2; ++i)
    {
        const auto& e = i == 0 ? amp : filter;
        s.env (i, syn::env::attack) = e[0];
        s.env (i, syn::env::decay) = e[1];
        s.env (i, syn::env::sustain) = e[2];
        s.env (i, syn::env::release) = e[3];
    }
    // Always in the same lines of the matrix, because automation has to find the envelope's amount.
    s.matrix[2] = { ModSource::env2, ModSource::none, syn::cutoff };
    s[syn::amounts + 2] = filterEnvOctaves / kCutoffOctaves;
    s.matrix[3] = { ModSource::lfo1, ModSource::macro2, lfoToPitch ? static_cast<int> (syn::tune) : static_cast<int> (syn::cutoff), true };
    s[syn::amounts + 3] = lfoToPitch ? 2.0f / 48.0f : 3.0f / kCutoffOctaves;
    s[syn::macros + 1] = lfoDepth;
    s.macroNames[1] = "LFO DEPTH";
    s.lfo (0, syn::lfo::sync) = 0;
    s.lfo (0, syn::lfo::rate) = lfoHz;
    s.lfo (0, syn::lfo::kind) = static_cast<float> (LfoKind::sine);
    s[syn::glide] = glide;
    s[syn::glideCurve] = -4.0f / static_cast<float> (kBendRange);
    s[syn::glideAlways] = 1;
    s[syn::poly] = 15;
    s.preset = "Classic";
    for (std::size_t i = 0; i < synthTable().size(); ++i) s.values[i] = std::clamp (s.values[i], synthTable()[i].info.low, synthTable()[i].info.high);
    return s;
}

bool ClassicSynth::moveTarget (std::string& key, std::function<float (float)>& convert)
{
    const auto move = [&] (const char* to, ParamInfo from, float scale)
    {
        const ParamScale before (from), after (synthTable()[static_cast<std::size_t> (synthIndex (to))].info);
        convert = [=] (float p) { return after.position (before.value (p) * scale); };
        key = to;
        return true;
    };
    if (key == "oscMix")           return move ("macro1", { "", "", Unit::percent, 0, 1, 0 }, 1);
    if (key == "lfoDepth")         return move ("macro2", { "", "", Unit::percent, 0, 1, 0 }, 1);
    if (key == "osc2Semitones")    return move ("oscBCoarse", { "", "", Unit::semitones, -24, 24, 0 }, 1);
    if (key == "osc2Cents")        return move ("oscBFine", { "", "", Unit::cents, -100, 100, 0 }, 1);
    if (key == "filterEnvOctaves") return move ("amount3", { "", "", Unit::octaves, -6, 6, 0 }, 1 / kCutoffOctaves);
    if (key == "lfoHz")            return move ("lfo1Rate", { "", "", Unit::hertz, 0.05f, 20, 4, 4 }, 1);
    return false;
}

// ---- Presets --------------------------------------------------------------------------------------

namespace
{
using namespace syn;
void wave (SynthParams& s, int which, const char* name, float position = 0, float level = 0.75f)
{
    s.waves[static_cast<std::size_t> (which)].name = name;
    s.osc (which, osc::on) = 1;
    s.osc (which, osc::position) = position;
    s.osc (which, osc::level) = level;
}
void unison (SynthParams& s, int which, int voices, float detune, float blend = 0.75f)
{
    s.osc (which, osc::unison) = static_cast<float> (voices - 1);
    s.osc (which, osc::detune) = detune;
    s.osc (which, osc::blend) = blend;
}
void bend (SynthParams& s, int which, Warp w, float amount)
{
    s.osc (which, osc::warpMode) = static_cast<float> (w);
    s.osc (which, osc::warp) = amount;
}
void envelope (SynthParams& s, int which, float attack, float decay, float sustain, float release)
{
    s.env (which, env::attack) = attack; s.env (which, env::decay) = decay; s.env (which, env::sustain) = sustain; s.env (which, env::release) = release;
}
void filter (SynthParams& s, SynthFilter type, float hz, float reso, float drive = 0)
{
    s[filterOn] = 1; s[filterType] = static_cast<float> (type); s[cutoff] = hz; s[resonance] = reso; s[filterDrive] = drive;
}
void beats (SynthParams& s, int which, int choice, LfoMode mode = LfoMode::trigger)
{
    s.lfo (which, lfo::beats) = static_cast<float> (choice); s.lfo (which, lfo::mode) = static_cast<float> (mode);
}
struct Setting { int index; float value; };
void effect (SynthParams& s, Fx f, float mix, std::initializer_list<Setting> settings = {})
{
    const auto& l = fxLayout (f);
    s[l.on()] = 1; s[l.mix()] = mix;
    for (auto [i, v] : settings) for (std::size_t k = 0; k < l.settings.size(); ++k) if (l.settings[k] == i) s[l.setting (static_cast<int> (k))] = v;
}
int at (int which, int p) { return syn::oscAt (which, p); }
void solo (SynthParams& s, float porta) { s[mono] = 1; s[legato] = 1; s[glide] = porta; }
}

const std::vector<SynthPreset>& synthPresets()
{
    static const std::vector<SynthPreset> list {
        { "", "Init", [] { return SynthParams {}; } },
        { "Bass", "Reese", [] { SynthParams s; wave (s, 0, "Basic Shapes"); unison (s, 0, 5, 0.42f); s.osc (0, osc::octave) = -1; s[subOn] = 1; s[subOctave] = -1; s[subDirect] = 1; s[subLevel] = 0.6f;
            filter (s, SynthFilter::mgLow24, 420, 0.15f, 0.3f); s.connect (ModSource::lfo1, cutoff, 0.18f); beats (s, 0, 3, LfoMode::free); effect (s, Fx::phaser, 0.35f, { { phase::rate, 0.15f } }); solo (s, 0.06f); return s; } },
        { "Bass", "Wobble", [] { SynthParams s; wave (s, 0, "Reso Sweep", 0.1f); wave (s, 1, "Basic Shapes", 0.33f, 0.4f); s.osc (0, osc::octave) = s.osc (1, osc::octave) = -1; unison (s, 0, 3, 0.25f);
            filter (s, SynthFilter::mgLow24, 140, 0.35f, 0.4f); s.connect (ModSource::lfo1, cutoff, 0.62f); s.connect (ModSource::lfo1, at (0, osc::position), 0.5f); beats (s, 0, 6);
            effect (s, Fx::distortion, 0.7f, { { drive::type, 0 }, { drive::amount, 0.4f } }); effect (s, Fx::compressor, 0.5f, { { multi::multiband, 1 } }); solo (s, 0.04f); return s; } },
        { "Bass", "FM Growl", [] { SynthParams s; wave (s, 0, "FM Growl", 0.2f); wave (s, 1, "Basic Shapes", 1, 0); s.osc (0, osc::octave) = -1; s.osc (1, osc::octave) = -1; bend (s, 0, Warp::fmOsc, 0.25f);
            s.connect (ModSource::lfo1, at (0, osc::position), 0.7f); s.connect (ModSource::lfo1, at (0, osc::warp), 0.35f); beats (s, 0, 6);
            filter (s, SynthFilter::formant, 500, 0.5f, 0.2f); s[filterMix] = 0.6f; s.connect (ModSource::lfo2, cutoff, 0.4f); beats (s, 1, 5);
            effect (s, Fx::distortion, 1, { { drive::type, 6 }, { drive::amount, 0.3f } }); effect (s, Fx::compressor, 0.7f, { { multi::multiband, 1 } }); effect (s, Fx::hyper, 0.3f); solo (s, 0.05f); return s; } },
        { "Bass", "Acid", [] { SynthParams s; filter (s, SynthFilter::mgLow18, 260, 0.82f, 0.45f); s.osc (0, osc::octave) = -1; envelope (s, 1, 0.0005f, 0.22f, 0, 0.1f); s.connect (ModSource::env2, cutoff, 0.42f);
            s.connect (ModSource::velocity, cutoff, 0.12f); effect (s, Fx::distortion, 0.6f, { { drive::type, 13 }, { drive::amount, 0.3f } }); solo (s, 0.07f); return s; } },
        { "Bass", "Clean Sub", [] { SynthParams s; s.osc (0, osc::on) = 0; s[subOn] = 1; s[subOctave] = -1; s[subLevel] = 1; envelope (s, 0, 0.003f, 0.5f, 0.85f, 0.06f); s[mono] = 1; return s; } },
        { "Lead", "Supersaw", [] { SynthParams s; wave (s, 0, "Basic Shapes"); unison (s, 0, 7, 0.45f, 0.8f); wave (s, 1, "Basic Shapes", 0, 0.45f); unison (s, 1, 7, 0.5f, 0.8f); s.osc (1, osc::octave) = 1;
            filter (s, SynthFilter::low12, 9000, 0.05f); envelope (s, 0, 0.004f, 0.6f, 0.8f, 0.25f); effect (s, Fx::hyper, 0.3f); effect (s, Fx::reverb, 0.25f); effect (s, Fx::delay, 0.18f); return s; } },
        { "Lead", "Sync Lead", [] { SynthParams s; bend (s, 0, Warp::sync, 0.2f); s.connect (ModSource::env2, at (0, osc::warp), 0.55f); envelope (s, 1, 0.001f, 0.8f, 0.2f, 0.2f); unison (s, 0, 2, 0.2f);
            effect (s, Fx::delay, 0.25f); solo (s, 0.05f); s.connect (ModSource::lfo2, tune, 0.006f, true); s.lfo (1, lfo::sync) = 0; s.lfo (1, lfo::rate) = 5.5f; s.lfo (1, lfo::kind) = 1; s.lfo (1, lfo::rise) = 0.6f; s.lfo (1, lfo::mode) = 0; return s; } },
        { "Lead", "Chip", [] { SynthParams s; wave (s, 0, "Pulse Width", 0.5f, 0.6f); bend (s, 0, Warp::quantize, 0.35f); s.connect (ModSource::lfo1, at (0, osc::position), 0.3f); beats (s, 0, 5); envelope (s, 0, 0.0005f, 0.3f, 0.5f, 0.05f); return s; } },
        { "Lead", "Screamer", [] { SynthParams s; wave (s, 0, "Screech", 0.3f); wave (s, 1, "Sync Saw", 0.4f, 0.4f); s.osc (1, osc::fine) = 9; s.connect (ModSource::macro1, at (0, osc::position), 0.7f); s.macroNames[0] = "SCREAM"; s[macros] = 0.3f;
            filter (s, SynthFilter::lowPeak, 4200, 0.4f, 0.3f); effect (s, Fx::distortion, 0.6f, { { drive::type, 2 }, { drive::amount, 0.45f } }); effect (s, Fx::delay, 0.22f); solo (s, 0.08f); return s; } },
        { "Pluck", "Crisp Pluck", [] { SynthParams s; unison (s, 0, 5, 0.3f); filter (s, SynthFilter::mgLow12, 300, 0.2f); envelope (s, 0, 0.0005f, 0.45f, 0, 0.25f); envelope (s, 1, 0.0005f, 0.18f, 0, 0.15f); s.connect (ModSource::env2, cutoff, 0.52f);
            effect (s, Fx::reverb, 0.25f); effect (s, Fx::delay, 0.2f); return s; } },
        { "Pluck", "Glass Bell", [] { SynthParams s; wave (s, 0, "Glass Bell", 0.6f); wave (s, 1, "Basic Shapes", 1, 0.5f); envelope (s, 0, 0.0005f, 1.8f, 0, 1.2f); envelope (s, 1, 0.0005f, 0.7f, 0, 0.5f); s.osc (0, osc::position) = 0.1f; s.connect (ModSource::env2, at (0, osc::position), 0.6f);
            effect (s, Fx::chorus, 0.35f); effect (s, Fx::reverb, 0.35f); return s; } },
        { "Pluck", "Karplus", [] { SynthParams s; s.osc (0, osc::on) = 0; s[noiseOn] = s[noiseFiltered] = 1; s[noiseLevel] = 0.9f; envelope (s, 2, 0.0005f, 0.02f, 0, 0.02f); s[noiseLevel] = 0; s.connect (ModSource::env3, noiseLevel, 1);
            filter (s, SynthFilter::combPlus, 261.63f, 0.97f); s[filterFat] = 0.35f; s[filterTrack] = 1; envelope (s, 0, 0.0005f, 2.5f, 0, 0.4f); return s; } },
        { "Keys", "Electric Piano", [] { SynthParams s; wave (s, 0, "Basic Shapes", 1); wave (s, 1, "Basic Shapes", 1, 0); s.osc (1, osc::octave) = 3; s.osc (1, osc::semi) = 10; s.osc (0, osc::random) = s.osc (1, osc::random) = 0; bend (s, 0, Warp::fmOsc, 0.05f);
            envelope (s, 0, 0.001f, 2.2f, 0, 0.3f); envelope (s, 1, 0.0005f, 0.25f, 0, 0.1f); s.connect (ModSource::env2, at (0, osc::warp), 0.22f); s.matrix[0].scaledBy = ModSource::velocity; effect (s, Fx::chorus, 0.4f); effect (s, Fx::reverb, 0.18f); return s; } },
        { "Keys", "Drawbars", [] { SynthParams s; wave (s, 0, "Drawbars", 0.45f); s.connect (ModSource::macro1, at (0, osc::position), 1); s.osc (0, osc::position) = 0; s[macros] = 0.45f; s.macroNames[0] = "DRAWBARS"; envelope (s, 0, 0.003f, 1, 1, 0.05f); effect (s, Fx::chorus, 0.5f, { { mod::rate, 5.5f }, { mod::depth, 1.2f } }); effect (s, Fx::distortion, 0.4f); return s; } },
        { "Pad", "Slow Vowels", [] { SynthParams s; wave (s, 0, "Vowels", 0.2f); unison (s, 0, 4, 0.3f); s.osc (0, osc::spread) = 0.2f; s.connect (ModSource::lfo1, at (0, osc::position), 0.7f); beats (s, 0, 1, LfoMode::free);
            envelope (s, 0, 0.7f, 1, 0.9f, 1.4f); effect (s, Fx::chorus, 0.5f); effect (s, Fx::reverb, 0.45f, { { verb::decay, 5 }, { verb::size, 0.9f } }); return s; } },
        { "Pad", "Drifting", [] { SynthParams s; wave (s, 0, "Harmonic Rise", 0.3f); wave (s, 1, "Comb Sweep", 0.3f, 0.5f); unison (s, 0, 5, 0.35f); unison (s, 1, 3, 0.4f); s.osc (1, osc::fine) = 6; filter (s, SynthFilter::low24, 1800, 0.1f);
            for (int i = 0; i < 2; ++i) { s.lfo (i, lfo::kind) = i == 0 ? 3.0f : 4.0f; s.lfo (i, lfo::sync) = 0; s.lfo (i, lfo::rate) = 0.25f; } s.connect (ModSource::lfo1, at (0, osc::position), 0.4f, true); s.connect (ModSource::lfo2, cutoff, 0.15f, true); s.connect (ModSource::lfo1, at (1, osc::position), 0.5f, true);
            envelope (s, 0, 1.2f, 1, 1, 2); effect (s, Fx::reverb, 0.5f, { { verb::decay, 7 }, { verb::size, 1 } }); return s; } },
        { "Pad", "Ensemble Strings", [] { SynthParams s; unison (s, 0, 6, 0.32f); wave (s, 1, "Pulse Width", 0.3f, 0.35f); s.osc (1, osc::octave) = 1; unison (s, 1, 4, 0.35f); filter (s, SynthFilter::low12, 3200, 0); s.connect (ModSource::note, cutoff, 0.15f);
            envelope (s, 0, 0.28f, 1, 0.9f, 0.6f); effect (s, Fx::chorus, 0.45f, { { chor::voices, 2 } }); effect (s, Fx::reverb, 0.3f); return s; } },
        { "FX", "Riser", [] { SynthParams s; unison (s, 0, 7, 0.5f); s[noiseOn] = s[noiseFiltered] = 1; s[noiseLevel] = 0.35f; filter (s, SynthFilter::band12, 300, 0.4f); beats (s, 0, 1, LfoMode::once); auto shapes = defaultShapes(); shapes[0] = rampShape(); s.shapes = shapes;
            s.connect (ModSource::lfo1, cutoff, 0.6f); s.connect (ModSource::lfo1, tune, 0.5f); effect (s, Fx::reverb, 0.4f); effect (s, Fx::phaser, 0.4f); return s; } },
        { "FX", "Robot", [] { SynthParams s; wave (s, 0, "Digital", 0.5f); s.lfo (0, lfo::kind) = 2; beats (s, 0, 7); s.connect (ModSource::lfo1, at (0, osc::position), 1); s.connect (ModSource::lfo1, cutoff, 0.5f); filter (s, SynthFilter::sampleHold, 3000, 0.2f); effect (s, Fx::delay, 0.3f); return s; } },
    };
    return list;
}
} // namespace son
