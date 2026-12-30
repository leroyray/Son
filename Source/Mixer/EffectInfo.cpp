#include "EffectInfo.h"

namespace son
{
const EffectInfo& effectInfo (EffectType type) noexcept
{
    static const std::vector<const char*> modules { "empty", "distortion", "filter", "chorus", "speaker" };
    static const std::array<EffectInfo, kNumEffectTypes + 1> table { {
        { "none", "", 1.0f, {} },
        { "equalizer", "Equalizer", 1.0f, {
            { "lowCut", "Low cut", Unit::hertz, 20, 1000, 20, 140 },
            { "lowHz", "Band 1", Unit::hertz, 30, 1000, 120, 170 }, { "lowGain", "Band 1 gain", Unit::decibels, -18, 18, 0 },
            { "aHz", "Band 3", Unit::hertz, 40, 16000, 500, 800 }, { "aGain", "Band 3 gain", Unit::decibels, -18, 18, 0 }, { "aQ", "Band 3 Q", Unit::number, 0.2f, 12, 1, 1.5f },
            { "bHz", "Band 5", Unit::hertz, 40, 16000, 2500, 800 }, { "bGain", "Band 5 gain", Unit::decibels, -18, 18, 0 }, { "bQ", "Band 5 Q", Unit::number, 0.2f, 12, 1, 1.5f },
            { "highHz", "Band 7", Unit::hertz, 1000, 18000, 8000, 4500 }, { "highGain", "Band 7 gain", Unit::decibels, -18, 18, 0 },
            { "highCut", "High cut", Unit::hertz, 1000, 20000, 20000, 5000 },
            // Later than the ones above, so the rest keep their places. Flat until used.
            { "cHz", "Band 2", Unit::hertz, 40, 16000, 240, 800 }, { "cGain", "Band 2 gain", Unit::decibels, -18, 18, 0 }, { "cQ", "Band 2 Q", Unit::number, 0.2f, 12, 1, 1.5f },
            { "dHz", "Band 4", Unit::hertz, 40, 16000, 1100, 800 }, { "dGain", "Band 4 gain", Unit::decibels, -18, 18, 0 }, { "dQ", "Band 4 Q", Unit::number, 0.2f, 12, 1, 1.5f },
            { "eHz", "Band 6", Unit::hertz, 40, 16000, 4800, 800 }, { "eGain", "Band 6 gain", Unit::decibels, -18, 18, 0 }, { "eQ", "Band 6 Q", Unit::number, 0.2f, 12, 1, 1.5f },
            { "output", "Main level", Unit::decibels, -18, 18, 0 } } },
        { "compressor", "Compressor", 1.0f, {
            { "threshold", "Threshold", Unit::decibels, -60, 0, -18 }, { "ratio", "Ratio", Unit::ratio, 1, 20, 4, 4 },
            { "attack", "Attack", Unit::milliseconds, 0.1f, 200, 10, 15 }, { "release", "Release", Unit::milliseconds, 5, 2000, 120, 150 },
            { "knee", "Knee", Unit::decibels, 0, 24, 6 }, { "makeup", "Make-up", Unit::decibels, 0, 24, 0 },
            { "detector", "Detector", Unit::choice, 0, 1, 0, 0, { "peak", "average" } } } },
        { "limiter", "Limiter", 1.0f, {
            { "gain", "Input gain", Unit::decibels, 0, 24, 0 }, { "ceiling", "Ceiling", Unit::decibels, -24, 0, -0.3f },
            { "release", "Release", Unit::milliseconds, 5, 1000, 80, 100 } } },
        { "filter", "Filter", 1.0f, {
            { "mode", "Mode", Unit::choice, 0, 2, 0, 0, { "low-pass", "band-pass", "high-pass" } },
            { "cutoff", "Cutoff", Unit::hertz, 20, 20000, 2000, 900 }, { "resonance", "Resonance", Unit::percent, 0, 1, 0.2f },
            { "lfoRate", "LFO rate", Unit::hertz, 0.02f, 20, 1, 1.5f }, { "lfoDepth", "LFO depth", Unit::percent, 0, 1, 0 } } },
        { "distortion", "Distortion", 1.0f, {
            { "shape", "Shape", Unit::choice, 0, 2, 0, 0, { "soft", "hard", "fold" } },
            { "drive", "Drive", Unit::decibels, 0, 48, 18 }, { "tone", "Tone", Unit::hertz, 200, 20000, 8000, 2500 },
            { "output", "Output", Unit::decibels, -36, 6, -9 },
            { "asymmetry", "Asymmetry", Unit::percent, -1, 1, 0 } } },
        { "saturation", "Saturation", 1.0f, {
            { "drive", "Drive", Unit::decibels, 0, 24, 6 }, { "warmth", "Warmth", Unit::percent, 0, 1, 0.3f },
            { "output", "Output", Unit::decibels, -24, 6, -3 } } },
        { "bitcrusher", "Bitcrusher", 1.0f, {
            { "bits", "Bits", Unit::number, 1, 16, 8 }, { "rate", "Sample rate", Unit::hertz, 200, 48000, 12000, 6000 } } },
        { "chorus", "Chorus", 0.5f, {
            { "rate", "Rate", Unit::hertz, 0.02f, 10, 0.6f, 1 }, { "depth", "Depth", Unit::milliseconds, 0, 10, 3 },
            { "delay", "Delay", Unit::milliseconds, 5, 40, 15 }, { "stereo", "Stereo", Unit::percent, 0, 1, 0.5f },
            { "voices", "Voices", Unit::choice, 0, 2, 0, 0, { "1", "2", "3" } },
            { "rate2", "LFO 2 rate", Unit::hertz, 0.02f, 10, 0.85f, 1 }, { "rate3", "LFO 3 rate", Unit::hertz, 0.02f, 10, 1.3f, 1 },
            { "wave", "LFO wave", Unit::choice, 0, 1, 0, 0, { "sine", "triangle" } }, { "cross", "Dry below", Unit::hertz, 20, 2000, 20, 250 } } },
        { "flanger", "Flanger", 0.5f, {
            { "rate", "Rate", Unit::hertz, 0.02f, 10, 0.25f, 1 }, { "depth", "Depth", Unit::milliseconds, 0, 6, 2.5f },
            { "delay", "Delay", Unit::milliseconds, 0.1f, 10, 0.6f, 2 }, { "stereo", "Stereo", Unit::percent, 0, 1, 0.25f },
            { "feedback", "Feedback", Unit::percent, -0.95f, 0.95f, 0.5f },
            { "damping", "Damping", Unit::percent, 0, 1, 0 }, { "shape", "LFO shape", Unit::percent, 0, 1, 0 },
            { "invert", "Invert wet", Unit::choice, 0, 1, 0, 0, { "off", "on" } }, { "cross", "Dry below", Unit::hertz, 20, 2000, 20, 250 } } },
        { "phaser", "Phaser", 0.5f, {
            { "rate", "Rate", Unit::hertz, 0.02f, 10, 0.4f, 1 }, { "depth", "Depth", Unit::percent, 0, 1, 0.6f },
            { "centre", "Centre", Unit::hertz, 100, 6000, 900, 900 }, { "feedback", "Feedback", Unit::percent, 0, 0.95f, 0.4f },
            { "stereo", "Stereo", Unit::percent, 0, 1, 0.25f },
            { "stages", "Stages", Unit::choice, 0, 5, 2, 0, { "2", "4", "6", "8", "10", "12" } }, { "output", "Output", Unit::decibels, -12, 12, 0 } } },
        { "delay", "Delay", 0.3f, {
            { "sync", "Tempo sync", Unit::choice, 0, 11, 7, 0, { "off", "1/32", "1/16 trip", "1/16", "1/8 trip", "1/16 dot", "1/8", "1/8 dot", "1/4 trip", "1/4", "1/4 dot", "1/2" } },
            { "time", "Free time", Unit::milliseconds, 1, 2000, 350, 350 }, { "feedback", "Feedback", Unit::percent, 0, 0.95f, 0.4f },
            { "lowCut", "Low cut", Unit::hertz, 20, 2000, 150, 200 }, { "highCut", "High cut", Unit::hertz, 500, 20000, 6000, 4000 },
            { "pingPong", "Ping-pong", Unit::choice, 0, 1, 1, 0, { "off", "on" } },
            { "input", "Input", Unit::choice, 0, 1, 0, 0, { "stereo", "mono" } }, { "offset", "Right offset", Unit::percent, -0.5f, 0.5f, 0 },
            { "smoothing", "Smoothing", Unit::milliseconds, 5, 1000, 80, 150 }, { "keepPitch", "Keep pitch", Unit::choice, 0, 1, 0, 0, { "off", "on" } },
            { "modRate", "Mod rate", Unit::hertz, 0.02f, 10, 0.5f, 1 }, { "modDepth", "Mod depth", Unit::milliseconds, 0, 10, 0 },
            { "diffusion", "Diffusion", Unit::percent, 0, 1, 0 }, { "spread", "Spread", Unit::percent, 0, 1, 0.5f },
            { "drive", "Drive", Unit::decibels, 0, 36, 0 }, { "clip", "Clip", Unit::choice, 0, 1, 0, 0, { "saturate", "limit" } }, { "symmetry", "Symmetry", Unit::percent, -1, 1, 0 },
            { "bits", "Bits", Unit::number, 2, 16, 16 }, { "rate", "Sample rate", Unit::hertz, 500, 48000, 48000, 8000 },
            { "tone", "Tone", Unit::percent, -1, 1, 0 }, { "width", "Width", Unit::percent, 0, 1, 1 } } },
        { "reverb", "Reverb", 0.25f, {
            { "size", "Size", Unit::percent, 0, 1, 0.6f }, { "decay", "Decay", Unit::seconds, 0.2f, 12, 2, 2.5f },
            { "preDelay", "Pre-delay", Unit::milliseconds, 0, 200, 15, 40 }, { "damping", "Damping", Unit::hertz, 500, 20000, 6000, 4500 },
            { "lowCut", "Low cut", Unit::hertz, 20, 1000, 150, 170 }, { "width", "Width", Unit::percent, 0, 1, 1 },
            { "source", "Input", Unit::choice, 0, 2, 0, 0, { "stereo", "mid", "side" } }, { "highCut", "High cut", Unit::hertz, 500, 20000, 20000, 5000 },
            { "diffusion", "Diffusion", Unit::percent, 0, 1, 1 }, { "bass", "Bass decay", Unit::percent, 0.25f, 2.5f, 1 }, { "cross", "Bass below", Unit::hertz, 50, 1000, 250, 250 },
            { "modRate", "Mod speed", Unit::hertz, 0.05f, 5, 0.7f, 0.7f }, { "modDepth", "Mod depth", Unit::percent, 0, 1, 0.25f }, { "early", "Early echoes", Unit::percent, 0, 1, 0 } } },
        { "stereo", "Stereo", 1.0f, {
            { "width", "Width", Unit::percent, 0, 2, 1 }, { "monoBelow", "Mono below", Unit::hertz, 20, 500, 20, 110 } } },
        { "clipper", "Soft clipper", 1.0f, {
            { "threshold", "Threshold", Unit::decibels, -24, 0, -4 }, { "post", "Post gain", Unit::decibels, -24, 12, 0 } } },
        { "rack", "Distortion rack", 1.0f, {
            { "place1", "Place 1", Unit::choice, 0, 4, 1, 0, modules }, { "place2", "Place 2", Unit::choice, 0, 4, 2, 0, modules },
            { "place3", "Place 3", Unit::choice, 0, 4, 0, 0, modules }, { "place4", "Place 4", Unit::choice, 0, 4, 0, 0, modules },
            { "clip", "Soft clip output", Unit::choice, 0, 1, 1, 0, { "off", "on" } },
            { "distOn", "Distortion on", Unit::choice, 0, 1, 1, 0, { "off", "on" } }, { "distIn", "Distortion in", Unit::decibels, -24, 24, 0 }, { "distMix", "Distortion mix", Unit::percent, 0, 1, 1 }, { "distOut", "Distortion out", Unit::decibels, -24, 24, -9 },
            { "filterOn", "Filter on", Unit::choice, 0, 1, 1, 0, { "off", "on" } }, { "filterIn", "Filter in", Unit::decibels, -24, 24, 0 }, { "filterMix", "Filter mix", Unit::percent, 0, 1, 1 }, { "filterOut", "Filter out", Unit::decibels, -24, 24, 0 },
            { "chorusOn", "Chorus on", Unit::choice, 0, 1, 1, 0, { "off", "on" } }, { "chorusIn", "Chorus in", Unit::decibels, -24, 24, 0 }, { "chorusMix", "Chorus mix", Unit::percent, 0, 1, 0.5f }, { "chorusOut", "Chorus out", Unit::decibels, -24, 24, 0 },
            { "speakerOn", "Speaker on", Unit::choice, 0, 1, 1, 0, { "off", "on" } }, { "speakerIn", "Speaker in", Unit::decibels, -24, 24, 0 }, { "speakerMix", "Speaker mix", Unit::percent, 0, 1, 1 }, { "speakerOut", "Speaker out", Unit::decibels, -24, 24, 0 },
            { "distType", "Distortion type", Unit::choice, 0, 4, 0, 0, { "soft", "hard", "fold", "tube", "fuzz" } }, { "distDrive", "Distortion pre amp", Unit::decibels, 0, 48, 18 },
            { "distAsymmetry", "Distortion asymmetry", Unit::percent, -1, 1, 0 }, { "distTone", "Distortion filter cut", Unit::hertz, 200, 20000, 9000, 2500 },
            { "filterType", "Filter type", Unit::choice, 0, 3, 0, 0, { "low pass 12", "low pass 24", "band pass", "high pass 12" } }, { "filterCutoff", "Filter cutoff", Unit::hertz, 20, 20000, 6000, 900 }, { "filterResonance", "Filter resonance", Unit::percent, 0, 1, 0.25f },
            { "chorusDelay", "Chorus delay", Unit::milliseconds, 1, 40, 12, 12 }, { "chorusDepth", "Chorus depth", Unit::milliseconds, 0, 10, 3 }, { "chorusSpeed", "Chorus speed", Unit::hertz, 0.02f, 10, 0.6f, 1 },
            { "chorusFeedback", "Chorus feedback", Unit::percent, 0, 0.9f, 0.1f }, { "chorusColour", "Chorus colour", Unit::hertz, 500, 20000, 12000, 5000 },
            { "speakerType", "Speaker type", Unit::choice, 0, 4, 0, 0, { "combo", "stack", "bass cab", "radio", "telephone" } }, { "speakerWidthIn", "Speaker width in", Unit::percent, 0, 2, 1 }, { "speakerWidthOut", "Speaker width out", Unit::percent, 0, 2, 1 } } },
        { "plugin", "Plugin", 1.0f, {} },
    } };
    return table[static_cast<std::size_t> (type)];
}

EffectValues defaultValues (EffectType type) noexcept
{
    EffectValues values {};
    std::size_t i = 0;
    for (auto& p : effectInfo (type).params) values[i++] = p.initial;
    return values;
}

const std::vector<EffectPreset>& effectPresets (EffectType type)
{
    using enum EffectType;
    static const std::vector<EffectPreset> empty;
    static const std::vector<std::pair<EffectType, std::vector<EffectPreset>>> table {
        { reverb, { { "Small room", { { verb::size, 0.18f }, { verb::decay, 0.6f }, { verb::preDelay, 4 }, { verb::early, 0.7f } }, 0.2f },
                    { "Drum plate", { { verb::size, 0.35f }, { verb::decay, 1.4f }, { verb::preDelay, 0 }, { verb::damping, 11000 }, { verb::lowCut, 250 } }, 0.25f },
                    { "Concert hall", { { verb::size, 0.8f }, { verb::decay, 3.2f }, { verb::preDelay, 28 }, { verb::bass, 1.3f }, { verb::early, 0.4f } }, 0.3f },
                    { "Endless cloud", { { verb::size, 1 }, { verb::decay, 11 }, { verb::modDepth, 0.8f }, { verb::modRate, 0.4f }, { verb::damping, 5000 }, { verb::lowCut, 300 } }, 0.5f } } },
        { delay, { { "Quarter ping-pong", { { echo::sync, 9 }, { echo::feedback, 0.45f } }, 0.3f },
                   { "Slapback", { { echo::sync, 0 }, { echo::time, 95 }, { echo::feedback, 0.05f }, { echo::pingPong, 0 }, { echo::input, 1 } }, 0.35f },
                   { "Worn tape", { { echo::sync, 7 }, { echo::pingPong, 0 }, { echo::feedback, 0.6f }, { echo::modRate, 0.8f }, { echo::modDepth, 0.6f }, { echo::drive, 9 }, { echo::symmetry, 0.3f }, { echo::highCut, 3200 } }, 0.35f },
                   { "Broken sampler", { { echo::sync, 5 }, { echo::feedback, 0.65f }, { echo::bits, 5 }, { echo::rate, 5000 } }, 0.35f },
                   { "Diffuse wash", { { echo::sync, 9 }, { echo::feedback, 0.7f }, { echo::diffusion, 1 }, { echo::spread, 0.8f }, { echo::modDepth, 1 } }, 0.4f } } },
        { compressor, { { "Gentle glue", { { comp::threshold, -20 }, { comp::ratio, 2 }, { comp::attack, 30 }, { comp::release, 200 }, { comp::knee, 12 }, { comp::detector, 1 } } },
                        { "Drum punch", { { comp::threshold, -22 }, { comp::ratio, 5 }, { comp::attack, 25 }, { comp::release, 90 }, { comp::knee, 3 }, { comp::makeup, 4 } } },
                        { "Pump", { { comp::threshold, -34 }, { comp::ratio, 12 }, { comp::attack, 1 }, { comp::release, 260 }, { comp::knee, 0 }, { comp::makeup, 6 } } } } },
        { chorus, { { "Three voices", { { chor::voices, 2 }, { mod::depth, 2.5f }, { mod::stereo, 1 } } },
                    { "Bass safe", { { chor::voices, 1 }, { chor::cross, 250 }, { mod::stereo, 0.8f } } },
                    { "Seasick", { { mod::rate, 3.5f }, { mod::depth, 4 }, { chor::wave, 1 } }, 1 } } },
        { flanger, { { "Slow jet", { { mod::rate, 0.08f }, { mod::depth, 5 }, { flang::feedback, 0.8f } } },
                     { "Hollow", { { mod::rate, 0.2f }, { flang::feedback, -0.75f }, { flang::invert, 1 } } },
                     { "Soft metal", { { mod::rate, 0.6f }, { mod::depth, 1.2f }, { flang::feedback, 0.7f }, { flang::damping, 0.6f } } } } },
        { phaser, { { "Four-stage classic", { { phase::stages, 1 }, { phase::rate, 0.5f }, { phase::feedback, 0.2f } } },
                    { "Deep twelve", { { phase::stages, 5 }, { phase::rate, 0.12f }, { phase::depth, 0.9f }, { phase::feedback, 0.6f } } } } },
        { clipper, { { "Master safety", { { clipp::threshold, -1.5f } } }, { "Fat drums", { { clipp::threshold, -12 }, { clipp::post, 1 } } } } },
        { rack, { { "Guitar amp", { { rack::place1, 1 }, { rack::place2, 4 }, { rack::distType, 3 }, { rack::distDrive, 28 }, { rack::common (RackModule::distortion, rack::out), -12 }, { rack::speakType, 1 } } },
                  { "Four modules", { { rack::place1, 1 }, { rack::place2, 2 }, { rack::place3, 3 }, { rack::place4, 4 }, { rack::distDrive, 14 } } },
                  { "Fuzz box", { { rack::place1, 1 }, { rack::place2, 2 }, { rack::distType, 4 }, { rack::distDrive, 30 }, { rack::common (RackModule::distortion, rack::out), -14 }, { rack::distAsymmetry, 0.3f }, { rack::filtCutoff, 3500 } } },
                  { "Old radio", { { rack::place1, 4 }, { rack::place2, 1 }, { rack::speakType, 3 }, { rack::distDrive, 16 }, { rack::speakIn, 0 } } } } },
    };
    for (auto& [t, list] : table) if (t == type) return list;
    return empty;
}
} // namespace son
