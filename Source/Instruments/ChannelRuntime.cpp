#include "ChannelRuntime.h"
#include <numbers>

namespace son
{
namespace
{

float decayCoefficient (float seconds, double rate) noexcept
{
    return static_cast<float> (std::exp (-6.9 / std::max (1.0, static_cast<double> (seconds) * rate)));
}

}

EnvelopeCoefficients::EnvelopeCoefficients (const Envelope& e, double rate) noexcept
    : attackStep (static_cast<float> (1.0 / std::max (1.0, static_cast<double> (e.attack) * rate))),
      decay (decayCoefficient (e.decay, rate)), sustain (e.sustain),
      release (decayCoefficient (e.release, rate)), fastRelease (decayCoefficient (0.012f, rate)),
      delay (static_cast<int> (static_cast<double> (e.delay) * rate)), hold (static_cast<int> (static_cast<double> (e.hold) * rate)) {}

float LfoState::next (const Lfo& l, double seconds) noexcept
{
    age += seconds;
    depth = 0.0f;
    if (l.depth == 0.0f || age <= l.delay) return 0.0f;
    phase += static_cast<double> (l.hz) * std::min (seconds, age - l.delay);
    phase -= std::floor (phase);
    depth = l.attack > 0.0f ? l.depth * static_cast<float> (std::min (1.0, (age - l.delay) / l.attack)) : l.depth;
    switch (l.shape)                                // all rise from the middle, except the square
    {
        case Wave::sine:     return depth * static_cast<float> (std::sin (phase * 2.0 * std::numbers::pi));
        case Wave::triangle: return depth * static_cast<float> (1.0 - 4.0 * std::abs (std::fmod (phase + 0.25, 1.0) - 0.5));
        case Wave::saw:      return depth * static_cast<float> (2.0 * std::fmod (phase + 0.5, 1.0) - 1.0);
        case Wave::square:
        case Wave::noise:    return phase < 0.5 ? depth : -depth;
    }
    return 0.0f;
}

void ChannelRuntime::kill (Voice& v) noexcept
{
    if (v.amp.active()) { residualLeft += v.lastLeft; residualRight += v.lastRight; }
    v = Voice {};
}

void ChannelRuntime::follow (const PluginInstance* plugin) noexcept
{
    if (plugin != playing) pluginNotes.fill (0);        // a new plugin has no keys down
    playing = plugin;
}

void ChannelRuntime::follow (const SynthEngine* engine) noexcept
{
    if (engine == singing) return;
    residualLeft += std::exchange (singingLeft, 0.0f);  // the one that is gone was cut off here
    residualRight += std::exchange (singingRight, 0.0f);
    singingVoices = 0;
    singing = engine;
}

void ChannelRuntime::wheels (const ChannelSettings& s, float bend, float modulation) noexcept
{
    if (s.type != ChannelType::synth || s.engine == nullptr) return;
    s.engine->setBend (bend);
    s.engine->setWheel (modulation);
}

void ChannelRuntime::noteOn (const ChannelSettings& s, int pitch, float velocity, std::uint32_t noteId, bool step) noexcept
{
    if (s.type == ChannelType::plugin)
    {
        follow (s.plugin.get());
        if (s.plugin == nullptr || pitch < 0 || pitch > 127) return;
        auto& holder = pluginNotes[static_cast<std::size_t> (pitch)];
        if (holder != 0) s.plugin->noteOff (pitch);     // the newest note takes the key over
        holder = noteId;
        s.plugin->noteOn (pitch, velocity);
        return;
    }
    if (s.type == ChannelType::synth)
    {
        if (s.engine == nullptr) return;
        follow (s.engine.get());
        s.engine->noteOn (s.synth, pitch, velocity, noteId);
        singingVoices = s.engine->activeVoices();
        return;
    }
    if (s.sample == nullptr) return;

    auto* chosen = &voices[0];
    for (auto& v : voices)
    {
        if (! v.amp.active()) { chosen = &v; break; }
        if (v.age < chosen->age) chosen = &v;
    }
    kill (*chosen);
    auto& v = *chosen;
    v.noteId = noteId;
    v.age = ++ageCounter;
    v.velocity = velocity;
    v.oneShot = step && s.sampler.oneShot && ! s.sampler.loop;
    v.position = std::floor (static_cast<double> (std::clamp (s.sampler.start, 0.0f, 1.0f)) * s.sample->size());
    v.sample = s.sample.get();
    v.pitch = v.targetPitch = static_cast<float> (pitch);
    v.amp.start();
    v.filter.start();
    v.panEnv.start();
    v.pitchEnv.start();
}

void ChannelRuntime::noteOff (const ChannelSettings& s, std::uint32_t noteId) noexcept
{
    if (s.type == ChannelType::plugin)
    {
        follow (s.plugin.get());
        for (std::size_t i = 0; i < pluginNotes.size(); ++i)
            if (pluginNotes[i] == noteId && s.plugin != nullptr) { pluginNotes[i] = 0; s.plugin->noteOff (static_cast<int> (i)); }
        return;
    }
    if (s.type == ChannelType::synth) { if (s.engine != nullptr) s.engine->noteOff (s.synth, noteId); return; }
    for (auto& v : voices)
        if (v.noteId == noteId && v.amp.active() && ! v.oneShot)
        {
            v.amp.release (false, ! s.sampler.envOn ? 1.0f : s.sampler.env.sustain);
            for (auto* e : { &v.filter, &v.panEnv, &v.pitchEnv }) e->release (false);
        }
}

void ChannelRuntime::releaseAll (const ChannelSettings& s) noexcept
{
    if (s.type == ChannelType::plugin)
    {
        follow (s.plugin.get());
        for (std::size_t i = 0; i < pluginNotes.size(); ++i)
            if (pluginNotes[i] != 0 && s.plugin != nullptr) { pluginNotes[i] = 0; s.plugin->noteOff (static_cast<int> (i)); }
    }
    if (s.type == ChannelType::synth && s.engine != nullptr) s.engine->releaseAll();
    for (auto& v : voices) v.amp.release (true);
}

int ChannelRuntime::activeVoices() const noexcept
{
    int n = singingVoices;
    for (auto& v : voices) n += v.amp.active() ? 1 : 0;
    for (auto holder : pluginNotes) n += holder != 0 ? 1 : 0;
    return n;
}

bool ChannelRuntime::render (const ChannelSettings& s, const PlayInfo& play, double rate, float* outLeft, float* outRight, int n) noexcept
{
    // Voices that no longer match the settings (sample or type changed) are cut without a click.
    const bool synth = s.type == ChannelType::synth && s.engine != nullptr && s.tables != nullptr, plugin = s.type == ChannelType::plugin && s.plugin != nullptr;
    // Constant-power pan law, 0 dB in the centre.
    const float angle = (s.pan + 1.0f) * std::numbers::pi_v<float> * 0.25f, level = s.open ? s.volume * std::numbers::sqrt2_v<float> : 0.0f;
    const float wantLeft = level * std::cos (angle), wantRight = level * std::sin (angle);
    const float wantCutoff = std::log2 (s.sampler.cutoffHz), wantResonance = s.sampler.resonance;
    follow (synth ? s.engine.get() : nullptr);
    bool anyActive = false;
    for (auto& v : voices)
    {
        if (v.amp.active() && (plugin || s.type != ChannelType::sampler || v.sample != s.sample.get())) kill (v);
        anyActive = anyActive || v.amp.active();
    }
    if (! primed)
    {
        gainLeft = wantLeft; gainRight = wantRight;
        cutoffLog = wantCutoff; resonance = wantResonance;
        primed = true;
    }
    std::array<float, kMaxSegment> left {}, right {};
    if (synth)
    {
        const bool sang = s.engine->render (s.synth, *s.tables, s.fx, play, s.automated, left.data(), right.data(), n);
        singingVoices = s.engine->activeVoices();
        singingLeft = sang ? left[static_cast<std::size_t> (n - 1)] : 0.0f;
        singingRight = sang ? right[static_cast<std::size_t> (n - 1)] : 0.0f;
        anyActive = sang;
    }
    if (! plugin && ! anyActive && std::abs (residualLeft) + std::abs (residualRight) < 1.0e-6f)
    {
        gainLeft = wantLeft; gainRight = wantRight;
        cutoffLog = wantCutoff; resonance = wantResonance;
        residualLeft = residualRight = 0;
        return false;
    }

    if (plugin) { follow (s.plugin.get()); s.plugin->process (play, nullptr, nullptr, left.data(), right.data(), n); }
    else if (! synth) renderSampler (s, rate, left.data(), right.data(), n);

    const float smoothing = 1.0f - decayCoefficient (s.automated ? kAutomationGlide : 0.03f, rate);
    const float residualDecay = decayCoefficient (0.006f, rate);
    float loudest = 0;
    for (int i = 0; i < n; ++i)
    {
        gainLeft += (wantLeft - gainLeft) * smoothing;
        gainRight += (wantRight - gainRight) * smoothing;
        const float l = (left[static_cast<std::size_t> (i)] + residualLeft) * gainLeft;
        const float r = (right[static_cast<std::size_t> (i)] + residualRight) * gainRight;
        residualLeft *= residualDecay;
        residualRight *= residualDecay;
        outLeft[i] += l;
        outRight[i] += r;
        loudest = std::max ({ loudest, std::abs (l), std::abs (r) });
    }
    if (loudest > peak.load (std::memory_order_relaxed)) peak.store (loudest, std::memory_order_relaxed);
    return ! plugin || loudest > 1.0e-7f;
}

void ChannelRuntime::renderSampler (const ChannelSettings& s, double rate, float* left, float* right, int n) noexcept
{
    if (s.sample == nullptr) return;
    constexpr int controlPeriod = 16;
    const auto& p = s.sampler;
    const auto& data = *s.sample;
    const int size = data.size();
    const EnvelopeCoefficients amp (p.envOn ? p.env : kPlainEnvelope, rate), panEnv (p.panMod.env, rate), pitchEnv (p.pitchMod.env, rate), cutoffEnv (p.cutoffMod.env, rate);
    const auto nyquistLimit = static_cast<float> (rate * 0.45);
    const double speed = data.sampleRate / rate / (p.timeMode == TimeMode::resample ? static_cast<double> (p.time) : 1.0);

    // The part that plays, in frames as heard.
    const double from = std::floor (static_cast<double> (std::clamp (p.start, 0.0f, 1.0f)) * size);
    const double to = std::max (from + 1.0, std::ceil (static_cast<double> (std::clamp (p.end, 0.0f, 1.0f)) * size));
    const double loopFrom = std::max (from, std::floor (static_cast<double> (p.loopStart) * size)), loopTo = std::min (to, std::ceil (static_cast<double> (p.loopEnd) * size));
    const bool loops = p.loop && loopTo - loopFrom >= 32.0;
    // A cut in the middle of a sound gets a fade too short to hear, so it does not click.
    const double fadeIn = std::max (static_cast<double> (p.fadeIn), from > 0 ? 0.001 : 0.0) * data.sampleRate;
    const double fadeOut = std::max (static_cast<double> (p.fadeOut), to < size ? 0.003 : 0.0) * data.sampleRate;

    const auto& dataLeft = p.swapped ? data.right : data.left;
    const auto& dataRight = p.swapped ? data.left : data.right;
    const float dcLeft = ! p.removeDc ? 0.0f : p.swapped ? data.dcRight : data.dcLeft, dcRight = ! p.removeDc ? 0.0f : p.swapped ? data.dcLeft : data.dcRight;
    const float loudest = p.removeDc ? data.loudestWithoutDc : data.loudest;
    const float scale = (p.inverted ? -1.0f : 1.0f) * (p.normalized && loudest > 1.0e-5f ? 1.0f / loudest : 1.0f);

    const auto read = [size, reversed = p.reversed] (const std::vector<float>& x, float dc, int i, float f) noexcept
    {
        const auto at = [&] (int k) { return k >= 0 && k < size ? x[static_cast<std::size_t> (reversed ? size - 1 - k : k)] - dc : 0.0f; };
        const float y0 = at (i - 1), y1 = at (i), y2 = at (i + 1), y3 = at (i + 2);
        const float c1 = 0.5f * (y2 - y0), c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3, c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
        return ((c3 * f + c2) * f + c1) * f + y1;
    };

    for (int start = 0; start < n; start += controlPeriod)
    {
        const int count = std::min (controlPeriod, n - start);
        const double seconds = count / rate;
        const float k = 1.0f - static_cast<float> (std::exp (-seconds / (s.automated ? static_cast<double> (kAutomationGlide) : 0.01)));
        cutoffLog += (std::log2 (p.cutoffHz) - cutoffLog) * k;
        resonance += (p.resonance - resonance) * k;

        for (auto& v : voices)
        {
            if (! v.amp.active()) continue;
            const auto follow = [count] (EnvelopeState& e, const EnvelopeCoefficients& c) { float x = 0; for (int i = 0; i < count; ++i) x = e.next (c); return x; };

            float semitones = v.targetPitch - static_cast<float> (p.rootNote) + p.pitch + p.cents * 0.01f;
            if (p.pitchMod.active()) semitones += follow (v.pitchEnv, pitchEnv) * p.pitchMod.reach() * kPitchSpan + v.pitchLfo.next (p.pitchMod.lfo, seconds) * kLfoPitchSpan;
            const double step = std::exp2 (semitones / 12.0) * speed;

            float wantLeft = 1.0f, wantRight = 1.0f;
            if (p.panMod.active())
            {
                const float pan = std::clamp (follow (v.panEnv, panEnv) * p.panMod.reach() + v.panLfo.next (p.panMod.lfo, seconds), -1.0f, 1.0f);
                const float angle = (pan + 1.0f) * std::numbers::pi_v<float> * 0.25f;
                wantLeft = std::numbers::sqrt2_v<float> * std::cos (angle);
                wantRight = std::numbers::sqrt2_v<float> * std::sin (angle);
            }
            if (p.volumeLfo.depth != 0.0f)
            {
                const float swing = v.volumeLfo.next (p.volumeLfo, seconds), dip = 1.0f - 0.5f * (v.volumeLfo.reach() - swing);
                wantLeft *= dip; wantRight *= dip;
            }
            if (! std::exchange (v.primed, true)) { v.gainLeft = wantLeft; v.gainRight = wantRight; }
            const float stepLeft = (wantLeft - v.gainLeft) / static_cast<float> (count), stepRight = (wantRight - v.gainRight) / static_cast<float> (count);

            float damping = 0, a1 = 0, a2 = 0, a3 = 0;
            if (p.filter)
            {
                float octaves = cutoffLog;
                if (p.cutoffMod.active()) octaves += (follow (v.filter, cutoffEnv) * p.cutoffMod.reach() + v.cutoffLfo.next (p.cutoffMod.lfo, seconds)) * kCutoffSpan;
                const float g = static_cast<float> (std::tan (std::numbers::pi * std::clamp (std::exp2 (octaves), 20.0f, nyquistLimit) / rate));
                damping = 2.0f - 1.9f * std::clamp (resonance, 0.0f, 1.0f);
                a1 = 1.0f / (1.0f + g * (g + damping)); a2 = g * a1; a3 = g * a2;
            }
            const auto filtered = [&] (float in, float& ic1, float& ic2)
            {
                const float v3 = in - ic2, band = a1 * ic1 + a2 * v3, low = ic2 + a2 * ic1 + a3 * v3;
                ic1 = 2.0f * band - ic1;
                ic2 = 2.0f * low - ic2;
                return p.filterType == FilterType::lowpass ? low : p.filterType == FilterType::bandpass ? band * damping : in - damping * band - low;
            };

            for (int i = 0; i < count; ++i)
            {
                if (loops && ! v.oneShot)
                {
                    if (v.position >= loopTo)
                    {
                        if (p.pingPong) { v.position = std::max (loopFrom, 2.0 * loopTo - v.position - 1.0); v.backwards = true; }
                        else v.position = loopFrom + std::fmod (v.position - loopFrom, loopTo - loopFrom);
                    }
                    else if (v.backwards && v.position <= loopFrom) { v.position = std::min (loopTo - 1.0, 2.0 * loopFrom - v.position); v.backwards = false; }
                }
                else v.backwards = false;
                if (v.position >= to) { v = Voice {}; break; }
                const int index = static_cast<int> (v.position);
                const auto fraction = static_cast<float> (v.position - index);
                const bool waiting = v.amp.waiting();
                float gain = v.amp.next (amp) * v.velocity;
                if (v.position - from < fadeIn) gain *= static_cast<float> (std::max (0.0, v.position - from) / fadeIn);
                if (to - v.position < fadeOut && (! loops || v.oneShot)) gain *= static_cast<float> ((to - v.position) / fadeOut);
                v.gainLeft += stepLeft;
                v.gainRight += stepRight;
                float l = read (dataLeft, dcLeft, index, fraction) * scale, r = read (dataRight, dcRight, index, fraction) * scale;
                if (p.filter) { l = filtered (l, v.ic1, v.ic2); r = filtered (r, v.ic1Right, v.ic2Right); }
                v.lastLeft = l * gain * v.gainLeft;
                v.lastRight = r * gain * v.gainRight;
                left[start + i] += v.lastLeft;
                right[start + i] += v.lastRight;
                if (! waiting || ! v.amp.waiting()) v.position += v.backwards ? -step : step;
            }
        }
    }
}
} // namespace son
