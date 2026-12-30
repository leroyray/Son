#include "SynthEngine.h"
#include <cmath>
#include <numbers>

namespace son
{
namespace
{
constexpr double kPi = std::numbers::pi;
constexpr float kRoot2 = std::numbers::sqrt2_v<float>, kTurnFraction = 1.0f / 4294967296.0f;

std::uint32_t turns (double t) noexcept { return static_cast<std::uint32_t> (static_cast<std::uint64_t> ((t - std::floor (t)) * 4294967296.0)); }
float glideFor (double samples, double seconds, double rate) noexcept { return static_cast<float> (1.0 - std::exp (-samples / (seconds * rate))); }
/** Close to tanh, and never beyond 1. */
float soft (float x) noexcept { x = std::clamp (x, -3.0f, 3.0f); const float s = x * x; return x * (27.0f + s) / (27.0f + 9.0f * s); }

/** For small numbers; the library's rounding is a call. */
double whole (float x) noexcept { return static_cast<double> (static_cast<int> (x + 100.5f) - 100); }

struct Bent { float phase, level; };
float wrap (float p) noexcept { p -= std::floor (p); return p < 1.0f ? p : 0.0f; }
/** Squeezes the middle of a cycle together (c > 0), and the reverse. Both leave the ends and the middle where they are. */
float squeeze (float p, float c) noexcept { const float x = 2 * p - 1; return 0.5f + 0.5f * x / (1 + c * (1 - std::abs (x))); }
float widen (float p, float c) noexcept { const float x = 2 * p - 1; return 0.5f + 0.5f * x * (1 + c) / (1 + c * std::abs (x)); }
float lean (float p, float at) noexcept { return p < at ? 0.5f * p / at : 0.5f + 0.5f * (p - at) / (1 - at); }

Bent bendPhase (Warp mode, float p, float w, float modulator) noexcept
{
    switch (mode)
    {
        case Warp::off:       return { p, 1 };
        case Warp::sync:      return { wrap (p * (1 + 15 * w)), 1 };
        case Warp::syncSoft:  return { wrap (p * (1 + 15 * w)), 1 - w + w * std::min (1.0f, 4 * (1 - p)) * (1 - 0.5f * p) };
        case Warp::bendUp:    return { squeeze (p, 9 * w * w), 1 };
        case Warp::bendDown:  return { widen (p, 9 * w * w), 1 };
        case Warp::bendBoth:  { const float x = 2 * w - 1; return { x >= 0 ? squeeze (p, 9 * x * x) : widen (p, 9 * x * x), 1 }; }
        case Warp::pwm:       return { std::min (0.99999f, p / (1 - 0.95f * w)), 1 };
        case Warp::asymUp:    return { lean (p, 0.5f + 0.48f * w), 1 };
        case Warp::asymDown:  return { lean (p, 0.5f - 0.48f * w), 1 };
        case Warp::asymBoth:  return { lean (p, 0.02f + 0.96f * w), 1 };
        case Warp::flip:      return { p, p > 1 - w ? -1.0f : 1.0f };
        case Warp::mirror:    { const float at = 0.02f + 0.96f * w; return { std::min (0.99999f, p < at ? p / at : (1 - p) / (1 - at)), 1 }; }
        case Warp::quantize:  { const float steps = std::exp2 (9 - 8 * w); return { std::floor (p * steps) / steps, 1 }; }
        case Warp::fmOsc: case Warp::fmSub: case Warp::fmNoise: return { wrap (p + w * w * 4 * modulator), 1 };
        case Warp::amOsc:     return { p, 1 - w + w * (0.5f + 0.5f * modulator) };
        case Warp::rmOsc:     return { p, 1 - w + w * modulator };
    }
    return { p, 1 };
}
/** How much faster than plain the phase runs at its fastest, to leave out harmonics that would alias. */
float steepness (Warp mode, float w) noexcept
{
    switch (mode)
    {
        case Warp::sync: case Warp::syncSoft: return 1 + 15 * w;
        case Warp::bendUp: case Warp::bendDown: return std::min (6.0f, 1 + 9 * w * w);
        case Warp::bendBoth:  { const float x = 2 * w - 1; return std::min (6.0f, 1 + 9 * x * x); }
        case Warp::pwm:       return 1 / (1 - 0.95f * w);
        case Warp::asymUp: case Warp::asymDown: return std::min (12.0f, 0.5f / (0.5f - 0.48f * w));
        case Warp::asymBoth:  { const float at = 0.02f + 0.96f * w; return std::min (12.0f, 0.5f / std::min (at, 1 - at)); }
        case Warp::mirror:    { const float at = 0.02f + 0.96f * w; return std::min (12.0f, 1 / std::min (at, 1 - at)); }
        case Warp::fmOsc: case Warp::fmSub: case Warp::fmNoise: return 1 + 6 * w * w;
        case Warp::off: case Warp::flip: case Warp::quantize: case Warp::amOsc: case Warp::rmOsc: break;
    }
    return 1;
}

int stackOffset (int stack, int voice, bool centre) noexcept
{
    constexpr std::array<int, 3> fifth { 0, 7, 12 };
    constexpr std::array<int, 5> wide { 0, 7, 12, 19, 24 };
    constexpr std::array<int, 4> major { 0, 4, 7, 12 }, minor { 0, 3, 7, 12 };
    const auto i = static_cast<std::size_t> (voice);
    switch (stack)
    {
        case 1: return voice % 2 * 12;
        case 2: return voice % 3 * 12;
        case 3: return fifth[i % 3];
        case 4: return wide[i % 5];
        case 5: return centre ? -12 : 0;
        case 6: return centre ? -24 : 0;
        case 7: return major[i % 4];
        case 8: return minor[i % 4];
        default: return 0;
    }
}

std::array<float, 2> panned (float level, float pan) noexcept
{
    if (pan == 0) return { level, level };
    const float angle = (std::clamp (pan, -1.0f, 1.0f) + 1) * std::numbers::pi_v<float> * 0.25f;
    return { level * kRoot2 * std::cos (angle), level * kRoot2 * std::sin (angle) };
}
}

float warpedWave (const Wavetable& w, float position, Warp mode, float amount, float phase) noexcept
{
    const auto bent = bendPhase (mode, phase, amount, std::sin (phase * 2 * std::numbers::pi_v<float>));
    return w.at (position, bent.phase) * bent.level;
}

ShapeTables::ShapeTables (const SynthShapes& shapes)
{
    for (std::size_t s = 0; s < shapes.size(); ++s)
        for (int i = 0; i <= size; ++i) value[s][static_cast<std::size_t> (i)] = std::clamp (shapes[s].at (static_cast<float> (i) / size), 0.0f, 1.0f);
}

SynthEngine::SynthEngine (double sampleRate) : rate (sampleRate), comb (static_cast<std::size_t> (kSynthVoices * 2 * combSize))
{
    const auto& table = synthTable();
    for (std::size_t i = 0; i < table.size(); ++i)
    {
        scales.emplace_back (table[i].info);
        logarithmic[i] = table[i].info.unit == Unit::hertz;
        const auto& r = scales[i];
        lowest[i] = logarithmic[i] ? std::log2 (r.low) : r.low;
        highest[i] = logarithmic[i] ? std::log2 (r.high) : r.high;
        reach[i] = logarithmic[i] ? std::log2 (r.high / r.low) : r.high - r.low;
        if (i < steps.size()) steps[i] = ! table[i].modulates();
    }
    for (int o = 0; o < kSynthOscs; ++o) for (int p : { static_cast<int> (syn::osc::octave), static_cast<int> (syn::osc::semi) }) steps[static_cast<std::size_t> (syn::oscAt (o, p))] = true;
    steps[syn::subOctave] = true;
    lastSources.fade.fill (1.0f);
}

float SynthEngine::noise() noexcept
{
    noiseState ^= noiseState << 13; noiseState ^= noiseState >> 17; noiseState ^= noiseState << 5;
    return static_cast<float> (static_cast<double> (noiseState) / 2147483648.0 - 1.0);
}

// ---- Notes ---------------------------------------------------------------------------------------

void SynthEngine::kill (Voice& v) noexcept
{
    if (v.active()) { residualLeft += v.lastLeft; residualRight += v.lastRight; residualDirectLeft += v.lastDirectLeft; residualDirectRight += v.lastDirectRight; }
    v = Voice {};
}

void SynthEngine::startVoice (const SynthParams& p, Voice& v, int pitch, float velocity, std::uint32_t id, bool restart, bool slide) noexcept
{
    v.noteId = id;
    v.held = true;
    v.age = ++ageCounter;
    const float before = v.active() ? v.pitch : lastPitch;
    v.target = lastPitch = static_cast<float> (pitch);
    const bool glides = slide && p[syn::glide] > 0.001f && before >= 0;
    v.from = glides ? before : v.target;
    v.pitch = v.from;
    v.glided = glides ? 0.0f : 1.0f;
    if (! restart) return;
    v.velocity = velocity;
    v.randomValue = 0.5f + 0.5f * noise();
    alternating = ! alternating;
    v.alternate = alternating ? 1.0f : 0.0f;
    if (! v.active())
    {
        for (int o = 0; o < kSynthOscs; ++o)
            if (o < kSampleOsc || p.on (syn::oscAt (o, syn::osc::on)))
                for (auto& phase : v.osc[static_cast<std::size_t> (o)].phase)
                phase = turns (static_cast<double> (p[syn::oscAt (o, syn::osc::phase)] + p[syn::oscAt (o, syn::osc::random)] * (0.5f + 0.5f * noise())));
        v.subPhase = 0;
    }
    v.noisePosition = static_cast<double> (std::fmod (p[syn::noisePhase] + p[syn::noiseRandom] * (0.5f + 0.5f * noise()), 1.0f));
    v.noiseDone = false;
    v.sample.playing = nullptr;
    for (auto& e : v.env) e.start();
    for (auto& l : v.lfo) l = {};
}

void SynthEngine::noteOn (const SynthParams& p, int pitch, float velocity, std::uint32_t id) noexcept
{
    const bool others = numKeys > 0;
    if (numKeys == static_cast<int> (keys.size())) { std::move (keys.begin() + 1, keys.end(), keys.begin()); --numKeys; }
    keys[static_cast<std::size_t> (numKeys++)] = { id, pitch, velocity };
    running = true;
    quiet = 0;
    const bool slide = others || p.on (syn::glideAlways);
    if (p.on (syn::mono))
        for (auto& v : voices)
            if (v.active() && ! v.env[0].fading())
            {
                // Only one voice may go on; more are left if mono has just been switched on.
                for (auto& w : voices) if (&w != &v && w.active()) for (auto& e : w.env) e.release (true);
                startVoice (p, v, pitch, velocity, id, ! (others && p.on (syn::legato)), slide);
                return;
            }

    const int limit = p.on (syn::mono) ? 1 : p.choice (syn::poly) + 1;
    int sounding = 0;
    Voice* oldest = nullptr;
    for (auto& v : voices)
    {
        if (! v.active() || v.env[0].fading()) continue;
        ++sounding;
        if (oldest == nullptr || (v.held ? 1 : 0) < (oldest->held ? 1 : 0) || (v.held == oldest->held && v.age < oldest->age)) oldest = &v;
    }
    if (sounding >= limit && oldest != nullptr) for (auto& e : oldest->env) e.release (true);

    Voice* chosen = nullptr;
    for (auto& v : voices)
    {
        if (! v.active()) { chosen = &v; break; }
        if (chosen == nullptr || (v.env[0].fading() ? 0 : 1) < (chosen->env[0].fading() ? 0 : 1) || (v.env[0].fading() == chosen->env[0].fading() && v.age < chosen->age)) chosen = &v;
    }
    kill (*chosen);
    startVoice (p, *chosen, pitch, velocity, id, true, slide);
}

void SynthEngine::noteOff (const SynthParams& p, std::uint32_t id) noexcept
{
    const auto end = keys.begin() + numKeys;
    const auto key = std::find_if (keys.begin(), end, [id] (auto& k) { return k.id == id; });
    if (key != end) { std::move (key + 1, end, key); --numKeys; }
    for (auto& v : voices)
    {
        if (v.noteId != id || ! v.active() || ! v.held) continue;
        if (p.on (syn::mono) && numKeys > 0)                        // back to the key that is still down
        {
            const auto& k = keys[static_cast<std::size_t> (numKeys - 1)];
            startVoice (p, v, k.pitch, k.velocity, k.id, ! p.on (syn::legato), true);
            continue;
        }
        v.held = false;
        for (auto& e : v.env) e.release (false);
    }
}

void SynthEngine::releaseAll() noexcept
{
    numKeys = 0;
    for (auto& v : voices) { v.held = false; for (auto& e : v.env) e.release (true); }
}

int SynthEngine::activeVoices() const noexcept
{
    int n = 0;
    for (auto& v : voices) n += v.active() ? 1 : 0;
    return n;
}

// ---- Modulation ----------------------------------------------------------------------------------

void SynthEngine::findRoutes (const SynthParams& p) noexcept
{
    numTiming = numMoving = numGlobal = 0;
    lfoUsed.fill (false);
    envUsed.fill (false);
    for (int i = 0; i < kModSlots; ++i)
    {
        const auto& m = p.matrix[static_cast<std::size_t> (i)];
        if (! m.active() || p[syn::amounts + i] == 0.0f) continue;
        if (m.target >= syn::fx) global[static_cast<std::size_t> (numGlobal++)] = i;
        else if (m.target >= syn::envs && m.target < syn::macros) timing[static_cast<std::size_t> (numTiming++)] = i;
        else if (m.target < syn::voiceCount) moving[static_cast<std::size_t> (numMoving++)] = i;
        for (auto s : { m.source, m.scaledBy })
            if (s >= ModSource::env1 && s <= ModSource::env3) envUsed[static_cast<std::size_t> (s) - static_cast<std::size_t> (ModSource::env1)] = true;
            else if (s >= ModSource::lfo1 && s <= ModSource::lfo8) lfoUsed[static_cast<std::size_t> (s) - static_cast<std::size_t> (ModSource::lfo1)] = true;
    }
}

float SynthEngine::matrixValue (const SynthParams& p, const Sources& s, int slot) const noexcept
{
    const auto& m = p.matrix[static_cast<std::size_t> (slot)];
    const auto source = static_cast<std::size_t> (m.source);
    float x = m.bipolar ? s.value[source] * 2 - 1 : s.value[source];
    if (m.curve != 0) x = std::copysign (std::pow (std::abs (x), std::exp2 (m.curve * 3)), x);
    x *= s.fade[source];
    if (m.scaledBy != ModSource::none) { const auto by = static_cast<std::size_t> (m.scaledBy); x *= s.value[by] * s.fade[by]; }
    return x * p[syn::amounts + slot];
}

/** `by` is a share of the control's whole range, the way its knob turns. */
float SynthEngine::moved (int target, float value, float by) const noexcept
{
    const auto i = static_cast<std::size_t> (target);
    const auto& s = scales[i];
    if (logarithmic[i] || s.exponent == 1.0f) return value + by * reach[i];
    return s.value (s.position (value) + by);
}

void SynthEngine::globalSources (Sources& s, const SynthTables&) const noexcept
{
    const auto set = [&s] (ModSource which, float v) { s.value[static_cast<std::size_t> (which)] = v; };
    for (int i = 0; i < kSynthMacros; ++i) set (static_cast<ModSource> (static_cast<int> (ModSource::macro1) + i), smooth[static_cast<std::size_t> (syn::macros + i)]);
    set (ModSource::wheel, wheelNow);
    set (ModSource::bend, 0.5f + 0.5f * bendNow);
}

void SynthEngine::runLfo (LfoRun& run, int which, const SynthTables& tables, const Values& v, const PlayInfo& play, float rateFactor, double seconds) noexcept
{
    constexpr std::array<double, 11> lengths { 32, 16, 8, 4, 2, 1, 0.5, 0.25, 0.125, 0.0625, 0.03125 };     // in quarter notes
    const auto x = [&] (int p) { return v[static_cast<std::size_t> (syn::lfoAt (which, p))]; };
    const auto yes = [&] (int p) { return x (p) > 0.5f; };
    const auto mode = static_cast<LfoMode> (static_cast<int> (x (syn::lfo::mode) + 0.5f));
    const auto kind = static_cast<LfoKind> (static_cast<int> (x (syn::lfo::kind) + 0.5f));
    const bool synced = yes (syn::lfo::sync);
    const double beats = lengths[static_cast<std::size_t> (std::clamp (static_cast<int> (x (syn::lfo::beats) + 0.5f), 0, 10))] / (yes (syn::lfo::triplet) ? 1.5 : 1.0) * (yes (syn::lfo::dotted) ? 1.5 : 1.0);
    const double hz = (synced ? play.bpm / 60.0 / beats : static_cast<double> (std::exp2 (x (syn::lfo::rate)))) * static_cast<double> (rateFactor);
    const bool first = ! std::exchange (run.primed, true);
    const double waited = mode == LfoMode::free ? 0.0 : static_cast<double> (x (syn::lfo::delay));
    const double rise = mode == LfoMode::free ? 0.0 : static_cast<double> (x (syn::lfo::rise));
    const double running_ = std::clamp (run.age + seconds - waited, 0.0, seconds);
    run.age += seconds;
    double phase = run.phase + hz * (first ? 0.0 : running_);
    // Left to itself it keeps to the bars of the song.
    if (mode == LfoMode::free && synced && play.playing && rateFactor == 1.0f) phase = play.ticks / static_cast<double> (kPPQ) / beats;
    bool turned = first;
    if (mode == LfoMode::once) phase = std::min (phase, 1.0);
    else if (phase >= 1.0 || phase < 0) { turned = turned || std::floor (phase) != std::floor (run.phase); phase -= std::floor (phase); }
    if (phase < run.phase) turned = true;
    run.phase = phase;
    run.fade = rise > 0 ? static_cast<float> (std::clamp ((run.age - waited) / rise, 0.0, 1.0)) : run.age >= waited ? 1.0f : 0.0f;

    float value = 0;
    switch (kind)
    {
        case LfoKind::drawn: value = tables.shapes.at (which, static_cast<float> (phase)); break;
        case LfoKind::sine:  value = 0.5f + 0.5f * static_cast<float> (std::sin (phase * 2 * kPi)); break;
        case LfoKind::random: if (turned) run.held = 0.5f + 0.5f * noise(); value = run.held; break;
        case LfoKind::lorenz:
        case LfoKind::rossler:
        {
            double left = std::min (0.4, hz * running_ * (kind == LfoKind::lorenz ? 0.8 : 6.0));
            while (left > 0)
            {
                const float d = static_cast<float> (std::min (left, 0.01));
                left -= 0.01;
                const float a = run.x, b = run.y, c = run.z;
                if (kind == LfoKind::lorenz) { run.x += d * 10 * (b - a); run.y += d * (a * (28 - c) - b); run.z += d * (a * b - 2.6667f * c); }
                else { run.x += d * (-b - c); run.y += d * (a + 0.2f * b); run.z += d * (0.2f + c * (a - 5.7f)); }
            }
            if (! std::isfinite (run.x + run.y + run.z) || std::abs (run.x) > 100) { run.x = 0.1f; run.y = 0; run.z = 1; }
            value = std::clamp (0.5f + run.x / (kind == LfoKind::lorenz ? 40.0f : 25.0f), 0.0f, 1.0f);
            break;
        }
    }
    const float smoothing = x (syn::lfo::smooth);
    run.value = first || smoothing < 0.001f ? value : run.value + (value - run.value) * glideFor (seconds, 0.4 * static_cast<double> (smoothing * smoothing), 1.0);
}

SynthEngine::Envelopes SynthEngine::envelopes (const Values& v, double innerRate) const noexcept
{
    const auto make = [&] (int which)
    {
        const auto x = [&] (int p) { return v[static_cast<std::size_t> (syn::envAt (which, p))]; };
        return EnvelopeCoefficients ({ x (syn::env::attack), x (syn::env::decay), x (syn::env::sustain), x (syn::env::release), 0, x (syn::env::hold) }, innerRate);
    };
    return { make (0), make (1), make (2) };
}

// ---- One oscillator ------------------------------------------------------------------------------

void SynthEngine::oscillator (Voice& voice, int which, const Values& val, const Wavetable& table, const float* modulator, double pitch, double innerRate, int inner, float* left, float* right, bool wantsMono) noexcept
{
    const auto o = static_cast<std::size_t> (which);
    const auto x = [&] (int p) { return val[static_cast<std::size_t> (syn::oscAt (which, p))]; };
    const int count = std::clamp (static_cast<int> (x (syn::osc::unison) + 0.5f) + 1, 1, kMaxUnison), stack = static_cast<int> (x (syn::osc::stack) + 0.5f);
    const auto mode = static_cast<Warp> (static_cast<int> (x (syn::osc::warpMode) + 0.5f));
    const float detune = x (syn::osc::detune), blend = x (syn::osc::blend), width = x (syn::osc::width), spread = count > 1 ? x (syn::osc::spread) : 0.0f;
    const bool on = x (syn::osc::on) > 0.5f;
    const auto want = panned (on ? x (syn::osc::level) : 0.0f, x (syn::osc::pan));
    auto& gain = voice.gain[o];
    auto& position = voice.position[o];
    auto& warp = voice.warp[o];
    if (! voice.primed) { gain = want; position = x (syn::osc::position); warp = x (syn::osc::warp); }
    const auto wasGain = std::exchange (gain, want);
    const float positionFrom = std::exchange (position, x (syn::osc::position)), warpFrom = std::exchange (warp, x (syn::osc::warp));
    const float share = 1.0f / static_cast<float> (inner), warpStep = (warp - warpFrom) * share;

    const double semis = pitch + whole (x (syn::osc::octave)) * 12.0 + whole (x (syn::osc::semi)) + static_cast<double> (x (syn::osc::coarse)) + static_cast<double> (x (syn::osc::fine)) * 0.01;
    auto& run_ = voice.osc[o];
    if (semis != run_.semis) { run_.semis = semis; run_.base = 440.0 * std::exp2 ((semis - 69.0) / 12.0); }
    const double base = run_.base / innerRate;
    const bool heard = std::abs (wasGain[0]) + std::abs (wasGain[1]) + std::abs (want[0]) + std::abs (want[1]) > 1.0e-6f;
    const float middle = blend <= 0.75f ? 1.0f : (1 - blend) * 4, sides = blend >= 0.75f ? 1.0f : blend / 0.75f;

    const bool single = count == 1;                             // in the middle, the same on both sides
    std::array<float, mostInner> sumLeft {}, sumRight {};
    float power = 0;
    for (int u = 0; u < count; ++u)
    {
        const float away = count == 1 ? 0.0f : 2.0f * static_cast<float> (u) / static_cast<float> (count - 1) - 1.0f;      // -1 to 1
        const bool centre = count == 1 || u == count / 2 || (count % 2 == 0 && u == count / 2 - 1);
        const double interval = static_cast<double> (away * detune * detune) + stackOffset (stack, u, centre);
        const double step = std::min (0.49, count == 1 && stack == 0 ? base : base * std::exp2 (interval / 12.0));
        auto& phase = voice.osc[o].phase[static_cast<std::size_t> (u)];
        const auto advance = static_cast<std::uint32_t> (step * 4294967296.0);
        const float level = count == 1 ? 1.0f : centre ? middle : sides;
        power += level * level;
        if ((! heard && ! wantsMono) || level <= 0) { phase += advance * static_cast<std::uint32_t> (inner); continue; }
        const auto place = panned (level, (u % 2 == 0 ? 1.0f : -1.0f) * std::abs (away) * width);

        const float frames = static_cast<float> (table.frames() - 1), off = spread * 0.5f * away;
        const float from = std::clamp (positionFrom + off, 0.0f, 1.0f) * frames, to = std::clamp (position + off, 0.0f, 1.0f) * frames, frameStep = (to - from) * share;
        const double fastest = step * static_cast<double> (steepness (mode, std::max (warp, warpFrom)));
        if (fastest != run_.step) { run_.step = fastest; run_.level = Wavetable::levelFor (fastest); }
        const int which_ = run_.level;
        const int size = table.level (which_).size, stride = size + 2, lastFrame = table.frames() - 1;
        const float* data = table.data (which_, 0);
        const float scale = static_cast<float> (size);

        const auto play = [&] (auto&& shape)
        {
            const auto run = [&] (auto&& frameAt)
            {
                std::uint32_t p = phase;
                for (int i = 0; i < inner; ++i, p += advance)
                {
                    const Bent bent = shape (std::min (0.9999999f, static_cast<float> (p) * kTurnFraction), i);
                    const float at = bent.phase * scale;
                    const int k = static_cast<int> (at);
                    const float t = at - static_cast<float> (k);
                    const float y = frameAt (i, k, t) * bent.level;
                    if (single) { sumLeft[static_cast<std::size_t> (i)] = y; continue; }
                    sumLeft[static_cast<std::size_t> (i)] += y * place[0];
                    sumRight[static_cast<std::size_t> (i)] += y * place[1];
                }
            };
            const auto read = [] (const float* d, int k, float t) { return d[k] + (d[k + 1] - d[k]) * t; };
            if (from != to)
                run ([&] (int i, int k, float t)
                {
                    const float f = from + frameStep * static_cast<float> (i + 1);
                    const int a = std::min (lastFrame, static_cast<int> (f)), b = std::min (lastFrame, a + 1);
                    const float ya = read (data + a * stride, k, t), yb = read (data + b * stride, k, t);
                    return ya + (yb - ya) * (f - static_cast<float> (a));
                });
            else
            {
                const int a = std::min (lastFrame, static_cast<int> (from)), b = std::min (lastFrame, a + 1);
                const float mix = from - static_cast<float> (a);
                const float *da = data + a * stride, *db = data + b * stride;
                if (mix < 1.0e-4f) run ([&] (int, int k, float t) { return read (da, k, t); });
                else run ([&] (int, int k, float t) { const float ya = read (da, k, t); return ya + (read (db, k, t) - ya) * mix; });
            }
        };
        if (mode == Warp::off) play ([] (float p, int) { return Bent { p, 1.0f }; });
        else play ([&] (float p, int i) { return bendPhase (mode, p, warpFrom + warpStep * static_cast<float> (i + 1), modulator != nullptr ? modulator[i] : 0.0f); });
        phase += advance * static_cast<std::uint32_t> (inner);
    }
    if (single) sumRight = sumLeft;
    const float norm = single ? 1.0f : 1.0f / std::sqrt (std::max (0.01f, power));
    auto& mono = voice.mono[o];
    if (wantsMono) for (std::size_t i = 0; i < static_cast<std::size_t> (inner); ++i) mono[i] = (sumLeft[i] + sumRight[i]) * 0.5f * norm;
    if (! heard) return;
    const float stepLeft = (want[0] - wasGain[0]) * share, stepRight = (want[1] - wasGain[1]) * share;
    for (int i = 0; i < inner; ++i)
    {
        const auto k = static_cast<std::size_t> (i);
        left[i] += sumLeft[k] * norm * (wasGain[0] + stepLeft * static_cast<float> (i + 1));
        right[i] += sumRight[k] * norm * (wasGain[1] + stepRight * static_cast<float> (i + 1));
    }
}

// ---- Osc C as a sample ----------------------------------------------------------------------------

void SynthEngine::sampler (Voice& voice, const Values& val, const SampleData* sample, double pitch, double innerRate, int inner, float* left, float* right, bool wantsMono) noexcept
{
    constexpr auto o = static_cast<std::size_t> (kSampleOsc);
    const auto x = [&] (int p) { return val[static_cast<std::size_t> (syn::oscAt (kSampleOsc, p))]; };
    const auto s = [&] (int p) { return val[static_cast<std::size_t> (syn::smpAt (p))]; };
    auto& run = voice.sample;
    auto& mono = voice.mono[o];
    const auto want = panned (x (syn::osc::on) > 0.5f ? x (syn::osc::level) : 0.0f, x (syn::osc::pan));
    if (! voice.primed) voice.gain[o] = want;
    const auto wasGain = std::exchange (voice.gain[o], want);
    if (sample == nullptr || sample->size() < 8) { run = {}; if (wantsMono) mono.fill (0); return; }

    const int count = std::clamp (static_cast<int> (x (syn::osc::unison) + 0.5f) + 1, 1, kMaxUnison), stack = static_cast<int> (x (syn::osc::stack) + 0.5f);
    const float detune = x (syn::osc::detune), blend = x (syn::osc::blend), width = x (syn::osc::width);
    const float middle = blend <= 0.75f ? 1.0f : (1 - blend) * 4, sides = blend >= 0.75f ? 1.0f : blend / 0.75f;
    const double root = static_cast<double> (static_cast<int> (s (syn::smp::root) + 0.5f));
    const double semis = (s (syn::smp::track) > 0.5f ? pitch - root : 0.0) + whole (x (syn::osc::octave)) * 12.0 + whole (x (syn::osc::semi)) + static_cast<double> (x (syn::osc::coarse)) + static_cast<double> (x (syn::osc::fine)) * 0.01;
    const double base = sample->sampleRate / innerRate * std::exp2 (semis / 12.0);

    // Reversed, everything is mirrored within the part that plays, so that the loop stays the one that is marked.
    const int size = sample->size();
    const auto place = [&] (int p) { return static_cast<int> (std::clamp (s (p), 0.0f, 1.0f) * static_cast<float> (size) + 0.5f); };
    const int low = std::min ({ place (syn::smp::start), place (syn::smp::end), size - 8 }), high = std::max ({ place (syn::smp::start), place (syn::smp::end), low + 8 });
    int from = std::clamp (std::min (place (syn::smp::loopStart), place (syn::smp::loopEnd)), low, high), to = std::clamp (std::max (place (syn::smp::loopStart), place (syn::smp::loopEnd)), low, high);
    const bool reversed = s (syn::smp::reverse) > 0.5f;
    if (reversed) { const int a = low + high - to; to = low + high - from; from = a; }
    const auto kind = static_cast<SampleLoop> (static_cast<int> (s (syn::smp::loop) + 0.5f));
    const bool loops = kind != SampleLoop::off && to - from >= 8, turns = loops && kind == SampleLoop::pingPong;
    // The crossfade takes its sound from inside the loop, which gets shorter by as much.
    const int fade = loops && ! turns ? static_cast<int> (std::clamp (s (syn::smp::fade), 0.0f, 1.0f) * static_cast<float> (to - from) * 0.5f) : 0, period = to - from - fade;
    const float* dataLeft = sample->left.data();
    const float* dataRight = sample->right.empty() ? dataLeft : sample->right.data();

    const bool begins = run.playing != sample;
    if (begins)
    {
        const auto before = run.last;
        run = {};
        run.playing = sample;
        run.jump = before;
        const float random = s (syn::smp::random) * static_cast<float> (high - low);
        for (auto& at : run.at) at = low + (random > 0 ? static_cast<double> (random * (0.5f + 0.5f * noise())) : 0.0);
    }

    struct Pair { float left, right; };
    const auto read = [&] (double at, bool looped) noexcept
    {
        const int k = static_cast<int> (at);
        const float f = static_cast<float> (at - static_cast<double> (k));
        std::array<int, 4> place_;
        for (int j = 0; j < 4; ++j)
        {
            int i = k - 1 + j;
            if (loops && i >= to) i = turns ? 2 * to - 1 - i : i - period;
            else if (looped && i < from) i = turns ? 2 * from - 1 - i : fade > 0 ? i : i + period;
            i = i < low || i >= high ? -1 : reversed ? low + high - 1 - i : i;
            place_[static_cast<std::size_t> (j)] = i;
        }
        const auto curve = [&] (const float* d) noexcept
        {
            const auto y = [&] (std::size_t j) { return place_[j] < 0 ? 0.0f : d[place_[j]]; };
            const float y0 = y (0), y1 = y (1), y2 = y (2), y3 = y (3);
            const float c1 = 0.5f * (y2 - y0), c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3, c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
            return ((c3 * f + c2) * f + c1) * f + y1;
        };
        const float l = curve (dataLeft);
        return Pair { l, dataRight == dataLeft ? l : curve (dataRight) };
    };

    std::array<float, mostInner> sumLeft {}, sumRight {};
    float power = 0;
    for (int u = 0; u < count; ++u)
    {
        const auto n = static_cast<std::size_t> (u);
        const float away = count == 1 ? 0.0f : 2.0f * static_cast<float> (u) / static_cast<float> (count - 1) - 1.0f;
        const bool centre = count == 1 || u == count / 2 || (count % 2 == 0 && u == count / 2 - 1);
        const double interval = static_cast<double> (away * detune * detune) + stackOffset (stack, u, centre);
        const double step = interval == 0 ? base : base * std::exp2 (interval / 12.0);
        const float level = count == 1 ? 1.0f : centre ? middle : sides;
        power += level * level;
        const auto side = panned (level, (u % 2 == 0 ? 1.0f : -1.0f) * std::abs (away) * width);
        const double tail = std::max (1.0, 0.002 * innerRate * step);
        double at = run.at[n];
        for (int i = 0; i < inner && ! run.ended[n]; ++i)
        {
            if (loops)
            {
                if (turns)
                {
                    if (! run.back[n] && at >= to) { at = 2.0 * to - 1 - at; run.back[n] = run.looped[n] = true; }
                    else if (run.back[n] && at <= from - 1) { at = 2.0 * from - 1 - at; run.back[n] = false; }
                    at = std::clamp (at, static_cast<double> (low), static_cast<double> (to));
                }
                else if (at >= to) { at = to - period + std::fmod (at - to, static_cast<double> (period)); run.looped[n] = true; }
            }
            else
            {
                if (at < low || at >= high) { run.ended[n] = true; break; }
                run.back[n] = false;
            }
            auto y = read (at, run.looped[n]);
            if (fade > 0 && at >= to - fade)
            {
                const float share = static_cast<float> (at - (to - fade)) / static_cast<float> (fade), a = std::sqrt (1 - share), b = std::sqrt (share);
                const auto next = read (at - period, false);
                y = { y.left * a + next.left * b, y.right * a + next.right * b };
            }
            // Cut before the file ends, it still ends softly.
            const float gain = loops || at < high - tail ? 1.0f : static_cast<float> ((high - at) / tail);
            sumLeft[static_cast<std::size_t> (i)] += y.left * side[0] * gain;
            sumRight[static_cast<std::size_t> (i)] += y.right * side[1] * gain;
            at += run.back[n] ? -step : step;
        }
        run.at[n] = at;
    }
    run.shown = static_cast<float> ((reversed ? low + high - 1 - run.at[0] : run.at[0]) / size);

    const float norm = 1.0f / std::sqrt (std::max (0.01f, power)), share = 1.0f / static_cast<float> (inner), decay = 1.0f - glideFor (1, 0.002, innerRate);
    if (begins) run.jump = { run.jump[0] - sumLeft[0] * norm, run.jump[1] - sumRight[0] * norm };
    if (begins && ! voice.primed) run.jump = {};
    for (int i = 0; i < inner; ++i)
    {
        const auto k = static_cast<std::size_t> (i);
        const float t = static_cast<float> (i + 1) * share;
        run.last = { sumLeft[k] * norm + run.jump[0], sumRight[k] * norm + run.jump[1] };
        run.jump[0] *= decay;
        run.jump[1] *= decay;
        mono[k] = 0.5f * (run.last[0] + run.last[1]);
        left[i] += run.last[0] * (wasGain[0] + (want[0] - wasGain[0]) * t);
        right[i] += run.last[1] * (wasGain[1] + (want[1] - wasGain[1]) * t);
    }
}

// ---- The filter ----------------------------------------------------------------------------------

void SynthEngine::filter (Voice& voice, std::size_t index, const Values& val, double innerRate, int inner, float* left, float* right) noexcept
{
    auto& run = voice.filter;
    const int kind = static_cast<int> (val[syn::filterType] + 0.5f);
    const auto type = static_cast<SynthFilter> (kind);
    if (run.type != kind)
    {
        const bool delays = type >= SynthFilter::combPlus && type <= SynthFilter::flangeMinus;
        run = {};
        run.type = kind;
        if (delays) std::fill_n (comb.begin() + static_cast<std::ptrdiff_t> (index * 2 * combSize), 2 * combSize, 0.0f);
    }
    const float reso = std::clamp (val[syn::resonance], 0.0f, 1.0f), fat = std::clamp (val[syn::filterFat], 0.0f, 1.0f), pan = val[syn::filterPan];
    const float mix = std::clamp (val[syn::filterMix], 0.0f, 1.0f), amount = std::clamp (val[syn::filterDrive], 0.0f, 1.0f);
    if (! voice.primed) { voice.mix = mix; voice.drive = amount; }
    const float mixFrom = std::exchange (voice.mix, mix), driveFrom = std::exchange (voice.drive, amount), share = 1.0f / static_cast<float> (inner);
    const float track = val[syn::filterTrack] > 0.5f ? (voice.pitch - 60.0f) / 12.0f : 0.0f;
    const float limit = static_cast<float> (innerRate * 0.45);
    const float damping = 2.0f - 1.9f * reso;
    const float phaseFrom = run.phase;
    // Without panning or unison both sides are the same, and one calculation does for both.
    const bool same = run.same && pan == 0 && std::equal (left, left + inner, right);
    if (run.same && ! same && type >= SynthFilter::combPlus && type <= SynthFilter::flangeMinus)
        std::copy_n (comb.begin() + static_cast<std::ptrdiff_t> (index * 2 * combSize), combSize, comb.begin() + static_cast<std::ptrdiff_t> ((index * 2 + 1) * combSize));
    run.same = same;

    for (std::size_t c = 0; c < (same ? 1u : 2u); ++c)
    {
        auto& s = run.side[c];
        float* x = c == 0 ? left : right;
        const float octaves = val[syn::cutoff] + track + (c == 0 ? -2.0f : 2.0f) * pan;
        const auto hertz = [&] (float o) { return std::clamp (std::exp2 (o), 20.0f, limit); };
        const auto gainFor = [&] (float hz) { return static_cast<float> (std::tan (kPi * static_cast<double> (hz) / innerRate)); };
        const float hz = hertz (octaves), g = gainFor (hz);

        struct Taps { float low, band, high; };
        // The usual case, with what does not change worked out once.
        const float c1 = 1.0f / (1.0f + g * (g + damping)), c2 = g * c1, c3 = g * g * c1;
        const auto plain = [&s, c1, c2, c3, damping] (float in) noexcept
        {
            const float v3 = in - s.ic2[0], band = c1 * s.ic1[0] + c2 * v3, low = s.ic2[0] + c2 * s.ic1[0] + c3 * v3;
            s.ic1[0] = 2.0f * band - s.ic1[0];
            s.ic2[0] = 2.0f * low - s.ic2[0];
            return Taps { low, band, in - damping * band - low };
        };
        const auto svf = [&s] (std::size_t k, float in, float gg, float d) noexcept
        {
            const float a1 = 1.0f / (1.0f + gg * (gg + d)), v3 = in - s.ic2[k];
            const float band = a1 * s.ic1[k] + gg * a1 * v3, low = s.ic2[k] + gg * a1 * s.ic1[k] + gg * gg * a1 * v3;
            s.ic1[k] = 2.0f * band - s.ic1[k];
            s.ic2[k] = 2.0f * low - s.ic2[k];
            return Taps { low, band, in - d * band - low };
        };
        const auto pole = [&s] (std::size_t k, float in, float G) noexcept { const float v = (in - s.pole[k]) * G, y = v + s.pole[k]; s.pole[k] = y + v; return y; };
        const auto each = [&] (auto&& process)
        {
            for (int i = 0; i < inner; ++i)
            {
                const float t = static_cast<float> (i + 1) * share, d = driveFrom + (amount - driveFrom) * t, in = x[i];
                float driven = in;
                if (d > 0.0001f) { const float push = 1 + 15 * d * d; driven += (soft (in * push) * std::pow (push, -0.4f) * 1.1f - in) * std::min (1.0f, d * 8); }
                x[i] = in + (process (driven, i) - in) * (mixFrom + (mix - mixFrom) * t);
            }
        };
        const float G = g / (1 + g);
        switch (type)
        {
            case SynthFilter::mgLow6: case SynthFilter::mgLow12: case SynthFilter::mgLow18: case SynthFilter::mgLow24:
            {
                const float k = reso * 3.95f, open = 1 / (1 + g), all = 1 / (1 + k * G * G * G * G), makeup = 1 + (0.3f + 0.7f * fat) * k * 0.5f;
                each ([&] (float in, int)
                {
                    const float held = open * (G * G * G * s.pole[0] + G * G * s.pole[1] + G * s.pole[2] + s.pole[3]);
                    const float a = pole (0, soft ((in * makeup - k * held) * all), G), b = pole (1, a, G), d = pole (2, b, G), e = pole (3, d, G);
                    return type == SynthFilter::mgLow6 ? a : type == SynthFilter::mgLow12 ? b : type == SynthFilter::mgLow18 ? d : e;
                });
                break;
            }
            // FAT lets the bass past the resonance that would thin it out.
            case SynthFilter::low6:    each ([&] (float in, int) { return pole (0, in, G) + svf (0, in, g, damping).band * reso * (1 + fat); }); break;
            case SynthFilter::low12:   if (fat == 0) each ([&] (float in, int) { return plain (in).low; }); else each ([&] (float in, int) { const auto y = plain (in); return y.low + fat * 0.5f * soft (y.low * 2); }); break;
            case SynthFilter::low18:   each ([&] (float in, int) { const float y = svf (0, pole (0, in, G), g, damping * 0.6f).low; return y + fat * 0.5f * soft (y * 2); }); break;
            case SynthFilter::low24:   each ([&] (float in, int) { const float y = svf (1, svf (0, in, g, damping).low, g, 1.2f).low; return y + fat * 0.5f * soft (y * 2); }); break;
            case SynthFilter::high6:   each ([&] (float in, int) { return in - pole (0, in, G) + svf (0, in, g, damping).band * reso * (1 + fat); }); break;
            case SynthFilter::high12:  if (fat == 0) each ([&] (float in, int) { return plain (in).high; }); else each ([&] (float in, int) { const auto y = plain (in); return y.high + fat * 0.5f * soft (y.band * 2); }); break;
            case SynthFilter::high24:  each ([&] (float in, int) { const auto y = svf (1, svf (0, in, g, damping).high, g, 1.2f); return y.high + fat * 0.5f * soft (y.band * 2); }); break;
            case SynthFilter::band12:  if (fat == 0) each ([&] (float in, int) { return plain (in).band * damping; }); else each ([&] (float in, int) { const float y = plain (in).band * damping; return y + fat * 0.5f * soft (y * 2); }); break;
            case SynthFilter::band24:  each ([&] (float in, int) { const float y = svf (1, svf (0, in, g, damping).band * damping, g, 1.2f).band * 1.2f; return y + fat * 0.5f * soft (y * 2); }); break;
            case SynthFilter::peak12:  each ([&] (float in, int) { return in + svf (0, in, g, 0.6f).band * 0.6f * (reso * 6 + fat * 2); }); break;
            case SynthFilter::peak24:  each ([&] (float in, int) { return in + svf (1, svf (0, in, g, 0.4f).band * 0.4f, g, 0.4f).band * 0.4f * (reso * 9 + fat * 2); }); break;
            case SynthFilter::notch12: each ([&] (float in, int) { const float d = damping * (1 + fat); return in - svf (0, in, g, d).band * d; }); break;
            case SynthFilter::notch24: each ([&] (float in, int) { const float d = damping * (1 + fat); const float y = in - svf (0, in, g, d).band * d; return y - svf (1, y, g * 1.3f, d).band * d; }); break;
            case SynthFilter::lowHigh: case SynthFilter::lowBand: case SynthFilter::lowPeak: case SynthFilter::lowNotch:
            case SynthFilter::highBand: case SynthFilter::highPeak: case SynthFilter::bandPeak:
            {
                const float g2 = gainFor (hertz (octaves + (fat - 0.5f) * 8));
                each ([&] (float in, int)
                {
                    const auto a = svf (0, in, g, damping), b = svf (1, in, g2, damping);
                    const float peak = b.band * damping * reso * 4;
                    switch (type)
                    {
                        case SynthFilter::lowHigh:  return a.low + b.high;
                        case SynthFilter::lowBand:  return a.low + b.band * damping;
                        case SynthFilter::lowPeak:  return svf (2, in + peak, g, 1.4f).low;
                        case SynthFilter::lowNotch: return svf (2, in - b.band * damping, g, damping).low;
                        case SynthFilter::highBand: return a.high + b.band * damping;
                        case SynthFilter::highPeak: return svf (2, in + peak, g, 1.4f).high;
                        default:                    return a.band * damping + peak * 0.5f;
                    }
                });
                break;
            }
            case SynthFilter::morphLbh: case SynthFilter::morphLnh:
                each ([&] (float in, int)
                {
                    const auto y = svf (0, in, g, damping);
                    const float half = type == SynthFilter::morphLbh ? y.band * damping : y.low + y.high, t = fat * 2;
                    return t < 1 ? y.low + (half - y.low) * t : half + (y.high - half) * (t - 1);
                });
                break;
            case SynthFilter::combPlus: case SynthFilter::combMinus: case SynthFilter::flangePlus: case SynthFilter::flangeMinus:
            {
                float* line = comb.data() + (index * 2 + c) * combSize;
                const bool echoes = type == SynthFilter::combPlus || type == SynthFilter::combMinus, minus = type == SynthFilter::combMinus || type == SynthFilter::flangeMinus;
                const float hold = fat * fat * 0.9f, lag = hold / (1 - hold);
                const float delay = std::clamp (static_cast<float> (innerRate) / hz - lag * 0.8f, 1.0f, static_cast<float> (combSize - 4)), back = (minus ? -1.0f : 1.0f) * reso * (echoes ? 0.985f : 0.85f);
                const auto whole = static_cast<std::uint32_t> (delay);
                const float part = delay - static_cast<float> (whole);
                std::uint32_t w = run.write;
                each ([&] (float in, int)
                {
                    const float a = line[(w - whole) & (combSize - 1)], b = line[(w - whole - 1) & (combSize - 1)], heard = a + (b - a) * part;
                    s.held = heard + (s.held - heard) * hold;
                    const float y = in + back * s.held;
                    line[w++ & (combSize - 1)] = std::abs (y) > 4 ? soft (y * 0.25f) * 4 : y;
                    return echoes ? y * (1 - 0.55f * reso) : 0.6f * (y + (minus ? -s.held : s.held));
                });
                if (c == 1 || same) run.write = w;
                break;
            }
            case SynthFilter::phaser12: case SynthFilter::phaser24: case SynthFilter::phaser48:
            {
                const std::size_t stages = type == SynthFilter::phaser12 ? 2 : type == SynthFilter::phaser24 ? 4 : 8;
                std::array<float, 8> each_ {};
                for (std::size_t k = 0; k < stages; ++k) { const float gg = gainFor (hertz (octaves + (static_cast<float> (k) / static_cast<float> (stages - 1) - 0.5f) * 5 * fat)); each_[k] = gg / (1 + gg); }
                each ([&] (float in, int)
                {
                    float y = in - soft (s.feedback * reso * 0.9f);
                    for (std::size_t k = 0; k < stages; ++k) y = 2 * pole (k, y, each_[k]) - y;
                    s.feedback = y;
                    return 0.5f * (in + y) * (1 + 0.4f * reso);
                });
                break;
            }
            case SynthFilter::formant:
            {
                static constexpr std::array<std::array<float, 3>, 5> vowels { { { 800, 1150, 2900 }, { 400, 1700, 2600 }, { 280, 2250, 3000 }, { 450, 800, 2830 }, { 325, 700, 2700 } } };
                const float at = std::clamp ((octaves - std::log2 (20.0f)) / std::log2 (1000.0f), 0.0f, 1.0f) * 4;
                const auto a = static_cast<std::size_t> (std::min (3.0f, at));
                const float t = at - static_cast<float> (a), up = std::exp2 (fat), d = 0.32f - 0.27f * reso;
                std::array<float, 3> gains {};
                for (std::size_t k = 0; k < 3; ++k) gains[k] = gainFor (std::min (limit, (vowels[a][k] + (vowels[a + 1][k] - vowels[a][k]) * t) * up));
                each ([&] (float in, int) { return (svf (0, in, gains[0], d).band + 0.7f * svf (1, in, gains[1], d).band + 0.45f * svf (2, in, gains[2], d).band) * (0.35f + d); });
                break;
            }
            case SynthFilter::ringMod:
            {
                float p = phaseFrom;
                const float step = hz / static_cast<float> (innerRate);
                each ([&] (float in, int) { p += step; p -= std::floor (p); const float m = std::sin (p * 2 * std::numbers::pi_v<float>), am = 0.5f + 0.5f * m; return in * (am + (m - am) * fat) * (1 + reso); });
                run.phase = p;
                break;
            }
            case SynthFilter::sampleHold:
            {
                float p = phaseFrom;
                const float step = std::min (1.0f, 2 * hz / static_cast<float> (innerRate)), levels = std::exp2 (12 - 10 * reso);
                each ([&] (float in, int) { p += step; if (p >= 1) { p -= 1; s.held = reso > 0.001f ? std::round (in * levels) / levels : in; } const float smooth_ = 1 - 0.95f * fat; s.feedback += (s.held - s.feedback) * smooth_; return s.feedback; });
                run.phase = p;
                break;
            }
        }
    }
    if (same) { std::copy_n (left, inner, right); run.side[1] = run.side[0]; }
}

void SynthEngine::filterClick (const SynthParams& p, float* out, int n) noexcept
{
    constexpr float size = 0.001f;                              // too small for the drive and the ladder to bend
    auto& v = voices[0];
    v = {};
    v.pitch = 60;
    for (std::size_t i = 0; i < smooth.size(); ++i) smooth[i] = logarithmic[i] ? std::log2 (std::max (0.001f, p.values[i])) : p.values[i];
    std::array<float, controlPeriod> left {}, right {};
    left[0] = right[0] = size;
    for (int start = 0; start < n; start += controlPeriod)
    {
        filter (v, 0, smooth, rate, controlPeriod, left.data(), right.data());
        v.primed = true;
        for (int i = 0; i < std::min (controlPeriod, n - start); ++i) out[start + i] = left[static_cast<std::size_t> (i)] / size;
        left.fill (0);
        right.fill (0);
    }
}

// ---- A voice ---------------------------------------------------------------------------------------

void SynthEngine::renderVoice (Voice& v, std::size_t index, const SynthParams& p, const SynthTables& tables, const Envelopes& shared, const Envelopes& coarse, const PlayInfo& play, int count, int inner, Buses& out, bool watched) noexcept
{
    const double seconds = count / rate, innerRate = rate * inner / count;
    auto& s = v.sources;
    const auto set = [&s] (ModSource which, float x) { s.value[static_cast<std::size_t> (which)] = x; };
    if (! v.primed) s.fade.fill (1.0f);
    globalSources (s, tables);
    set (ModSource::velocity, tables.shapes.at (kVelocityShape, v.velocity));
    set (ModSource::note, tables.shapes.at (kNoteShape, v.pitch / 127.0f));
    set (ModSource::random, v.randomValue);
    set (ModSource::alternate, v.alternate);

    Values val = smooth;
    const auto apply = [&] (const std::array<int, kModSlots>& routes, int number)
    {
        for (int i = 0; i < number; ++i)
        {
            const int slot = routes[static_cast<std::size_t> (i)], target = p.matrix[static_cast<std::size_t> (slot)].target;
            auto& x = val[static_cast<std::size_t> (target)];
            x = moved (target, x, matrixValue (p, s, slot));
        }
        for (int i = 0; i < number; ++i)
        {
            const auto target = static_cast<std::size_t> (p.matrix[static_cast<std::size_t> (routes[static_cast<std::size_t> (i)])].target);
            val[target] = std::clamp (val[target], lowest[target], highest[target]);
        }
    };
    // Envelopes and LFOs follow the values that the sources had a moment ago.
    apply (timing, numTiming);
    for (int i = 0; i < kSynthLfos; ++i)
    {
        const auto k = static_cast<std::size_t> (i);
        if (! lfoUsed[k] && ! watched) continue;
        const bool free = p.choice (syn::lfoAt (i, syn::lfo::mode)) == static_cast<int> (LfoMode::free);
        const auto rateAt = static_cast<std::size_t> (syn::lfoAt (i, syn::lfo::rate));
        const float faster = val[rateAt] == smooth[rateAt] ? 1.0f : std::exp2 (val[rateAt] - smooth[rateAt]);
        if (! free || faster != 1.0f)
        {
            const float keep = std::exchange (val[rateAt], smooth[rateAt]);
            runLfo (v.lfo[k], i, tables, val, play, faster, seconds);
            val[rateAt] = keep;
        }
        const auto& run = free && faster == 1.0f ? freeLfos[k] : v.lfo[k];
        const auto source = static_cast<std::size_t> (ModSource::lfo1) + k;
        s.value[source] = run.value;
        s.fade[source] = run.fade;
        if (watched) { monitor.lfoPhase[k].store (static_cast<float> (run.phase), std::memory_order_relaxed); monitor.lfoValue[k].store (run.value, std::memory_order_relaxed); }
    }
    std::optional<Envelopes> own;
    for (int i = 0; i < numTiming && ! own; ++i) if (p.matrix[static_cast<std::size_t> (timing[static_cast<std::size_t> (i)])].target < syn::lfos) own = envelopes (val, innerRate);
    const auto& env = own ? *own : shared;
    for (std::size_t e = 1; e < v.env.size(); ++e)
    {
        // One that nothing listens to only keeps up roughly, for the window and for whatever is joined to it next.
        float x = 0;
        if (envUsed[e]) for (int i = 0; i < inner; ++i) x = v.env[e].next (env[e]);
        else x = v.env[e].next (coarse[e]);
        s.value[static_cast<std::size_t> (ModSource::env1) + e] = x;
    }
    set (ModSource::env1, v.env[0].value());
    apply (moving, numMoving);

    if (v.glided < 1.0f)
    {
        const float time = p[syn::glide] * (p.on (syn::glideScaled) ? std::abs (v.target - v.from) / 12.0f : 1.0f);
        v.glided = time > 0.0005f ? std::min (1.0f, v.glided + static_cast<float> (seconds) / time) : 1.0f;
        v.pitch = v.glided >= 1.0f ? v.target : v.from + (v.target - v.from) * static_cast<float> (bentLine (v.glided, val[syn::glideCurve]));
    }
    const double pitch = static_cast<double> (v.pitch + val[syn::tune] + (bendNow >= 0 ? bendNow * val[syn::bendUp] : bendNow * val[syn::bendDown]));

    std::array<std::array<float, mostInner>, 2> wet {}, dry {}, direct {};
    std::array<float, mostInner> noiseMono {}, subMono {};
    const auto warpOf = [&] (int o) { return static_cast<Warp> (static_cast<int> (val[static_cast<std::size_t> (syn::oscAt (o, syn::osc::warpMode))] + 0.5f)); };
    const auto isOn = [&] (int i) { return val[static_cast<std::size_t> (i)] > 0.5f; };
    bool wantsNoise = false, wantsSub = false;
    std::array<bool, kSynthOscs> wantsOther {};
    std::array<int, kSynthOscs> partners;
    partners.fill (-1);
    const auto samples = [&] (int o) { return o == kSampleOsc && isOn (syn::smpAt (syn::smp::mode)); };
    for (int o = 0; o < kSynthOscs; ++o)
    {
        if (! isOn (syn::oscAt (o, syn::osc::on))) continue;
        const auto w = warpOf (o);
        wantsNoise = wantsNoise || w == Warp::fmNoise;
        wantsSub = wantsSub || w == Warp::fmSub;
        if ((w != Warp::fmOsc && w != Warp::amOsc && w != Warp::rmOsc) || samples (o)) continue;
        partners[static_cast<std::size_t> (o)] = warpPartner (o, static_cast<int> (val[static_cast<std::size_t> (syn::oscAt (o, syn::osc::partner))] + 0.5f));
        wantsOther[static_cast<std::size_t> (partners[static_cast<std::size_t> (o)])] = true;
    }
    const float share = 1.0f / static_cast<float> (inner);
    const bool filtering = isOn (syn::filterOn);
    const auto ramp = [&] (std::size_t which, std::array<float, 2> want) { if (! v.primed) v.gain[which] = want; return std::exchange (v.gain[which], want); };

    // Noise
    {
        const auto want = panned (isOn (syn::noiseOn) ? val[syn::noiseLevel] : 0.0f, val[syn::noisePan]), was = ramp (kSynthOscs, want);
        if ((wantsNoise || want[0] + want[1] + was[0] + was[1] > 1.0e-6f) && ! v.noiseDone)
        {
            const auto& n = *tables.noise;
            const double size = n.size(), step = NoiseTable::sampleRate / innerRate * std::exp2 ((static_cast<double> (val[syn::noisePitch]) + (isOn (syn::noiseTrack) ? pitch - 60.0 : 0.0)) / 12.0);
            double at = v.noisePosition * size;
            auto& bus = isOn (syn::noiseDirect) ? direct : isOn (syn::noiseFiltered) && filtering ? wet : dry;
            for (int i = 0; i < inner; ++i)
            {
                if (at >= size) { if (isOn (syn::noiseOneShot)) { v.noiseDone = true; break; } at = std::fmod (at, size); }
                const auto k = static_cast<std::size_t> (at);
                const float f = static_cast<float> (at - static_cast<double> (k)), t = static_cast<float> (i + 1) * share;
                const float l = n.left[k] + (n.left[k + 1] - n.left[k]) * f, r = n.right[k] + (n.right[k + 1] - n.right[k]) * f;
                noiseMono[static_cast<std::size_t> (i)] = l;
                bus[0][static_cast<std::size_t> (i)] += l * (was[0] + (want[0] - was[0]) * t);
                bus[1][static_cast<std::size_t> (i)] += r * (was[1] + (want[1] - was[1]) * t);
                at += step;
            }
            v.noisePosition = at / size;
        }
    }
    // Sub
    {
        const auto want = panned (isOn (syn::subOn) ? val[syn::subLevel] : 0.0f, val[syn::subPan]), was = ramp (kSynthOscs + 1, want);
        if (wantsSub || want[0] + want[1] + was[0] + was[1] > 1.0e-6f)
        {
            const double step = std::min (0.49, 440.0 * std::exp2 ((pitch + whole (val[syn::subOctave]) * 12.0 - 69.0) / 12.0) / innerRate);
            const int level = Wavetable::levelFor (step), size = tables.sub->level (level).size;
            const float* data = tables.sub->data (level, std::clamp (static_cast<int> (val[syn::subShape] + 0.5f), 0, 5));
            const auto advance = static_cast<std::uint32_t> (step * 4294967296.0);
            auto& bus = isOn (syn::subDirect) ? direct : isOn (syn::subFiltered) && filtering ? wet : dry;
            for (int i = 0; i < inner; ++i, v.subPhase += advance)
            {
                const float x = std::min (0.9999999f, static_cast<float> (v.subPhase) * kTurnFraction) * static_cast<float> (size), t = static_cast<float> (i + 1) * share;
                const int k = static_cast<int> (x);
                const float y = data[k] + (data[k + 1] - data[k]) * (x - static_cast<float> (k));
                subMono[static_cast<std::size_t> (i)] = y;
                bus[0][static_cast<std::size_t> (i)] += y * (was[0] + (want[0] - was[0]) * t);
                bus[1][static_cast<std::size_t> (i)] += y * (was[1] + (want[1] - was[1]) * t);
            }
        }
    }
    // An oscillator comes after the one it listens to. Where they go round in a circle, one hears a moment ago.
    std::array<bool, kSynthOscs> done {};
    for (int turn = 0; turn < kSynthOscs; ++turn)
    {
        int o = -1;
        for (int i = 0; i < kSynthOscs && o < 0; ++i)
            if (const auto n = static_cast<std::size_t> (i); ! done[n] && (partners[n] < 0 || done[static_cast<std::size_t> (partners[n])])) o = i;
        for (int i = kSynthOscs - 1; i >= 0 && o < 0; --i) if (! done[static_cast<std::size_t> (i)]) o = i;
        const auto k = static_cast<std::size_t> (o);
        done[k] = true;
        const bool on = isOn (syn::oscAt (o, syn::osc::on));
        if (! on && ! wantsOther[k] && v.gain[k][0] + v.gain[k][1] < 1.0e-6f && v.primed) continue;
        if (samples (o))
        {
            auto& to = isOn (syn::oscAt (o, syn::osc::filtered)) && filtering ? wet : dry;
            sampler (v, val, tables.sample.get(), pitch, innerRate, inner, to[0].data(), to[1].data(), wantsOther[k]);
            continue;
        }
        const auto w = warpOf (o);
        const float* modulator = w == Warp::fmNoise ? noiseMono.data() : w == Warp::fmSub ? subMono.data() : v.mono[static_cast<std::size_t> (std::max (0, partners[k]))].data();
        auto& bus = isOn (syn::oscAt (o, syn::osc::filtered)) && filtering ? wet : dry;
        oscillator (v, o, val, *tables.waves[k], modulator, pitch, innerRate, inner, bus[0].data(), bus[1].data(), wantsOther[k]);
    }
    if (filtering) filter (v, index, val, innerRate, inner, wet[0].data(), wet[1].data());

    const float amount = val[syn::velocityAmount], loud = 0.5f * (1 - amount + amount * v.velocity);
    for (int i = 0; i < inner; ++i)
    {
        const auto k = static_cast<std::size_t> (i);
        const float level = v.env[0].next (env[0]) * loud;
        v.lastLeft = (wet[0][k] + dry[0][k]) * level;
        v.lastRight = (wet[1][k] + dry[1][k]) * level;
        v.lastDirectLeft = direct[0][k] * level;
        v.lastDirectRight = direct[1][k] * level;
        out.left[k] += v.lastLeft;
        out.right[k] += v.lastRight;
        out.directLeft[k] += v.lastDirectLeft;
        out.directRight[k] += v.lastDirectRight;
    }
    v.primed = true;
    if (! watched) return;
    lastSources = s;
    for (std::size_t i = 0; i < val.size(); ++i) monitor.values[i].store (logarithmic[i] ? std::exp2 (val[i]) : val[i], std::memory_order_relaxed);
    for (std::size_t e = 0; e < v.env.size(); ++e) { monitor.envelope[e].store (v.env[e].value(), std::memory_order_relaxed); monitor.stage[e].store (v.env[e].phase(), std::memory_order_relaxed); }
    {
        const auto& run = v.sample;
        const float at = run.playing == nullptr || run.ended[0] || ! samples (kSampleOsc) || ! isOn (syn::oscAt (kSampleOsc, syn::osc::on)) ? -1.0f : run.shown;
        monitor.samplePlace.store (at, std::memory_order_relaxed);
    }
    monitor.velocity.store (v.velocity, std::memory_order_relaxed);
    monitor.note.store (v.pitch / 127.0f, std::memory_order_relaxed);
}

// ---- Everything -------------------------------------------------------------------------------------

bool SynthEngine::render (const SynthParams& p, const SynthTables& tables, const SynthFx& fx, const PlayInfo& play, bool automated, float* left, float* right, int n) noexcept
{
    bool any = false;
    for (auto& v : voices) any = any || v.active();
    Values wanted;
    for (std::size_t i = 0; i < wanted.size(); ++i) wanted[i] = logarithmic[i] ? std::log2 (std::max (0.001f, p.values[i])) : p.values[i];
    if (! primed || ! any) { smooth = wanted; primed = true; if (! running) master = p[syn::master]; }
    monitor.wheel.store (wheel, std::memory_order_relaxed);
    monitor.bend.store (bend, std::memory_order_relaxed);
    monitor.sounding.store (any, std::memory_order_relaxed);
    if (! running) { bendNow = bend; wheelNow = wheel; return false; }

    findRoutes (p);
    const int over = p.choice (syn::quality) == 1 ? 2 : 1;
    std::array<float, kMaxSegment> directLeft {}, directRight {};
    const auto shared = envelopes (wanted, rate * over), coarse = envelopes (wanted, rate / controlPeriod);
    const float residualDecay = static_cast<float> (std::exp (-6.9 / (0.006 * rate * over)));
    for (int start = 0; start < n; start += controlPeriod)
    {
        const int count = std::min (controlPeriod, n - start), inner = count * over;
        const float k = glideFor (count, automated ? static_cast<double> (kAutomationGlide) : 0.01, rate), slow = glideFor (count, 0.01, rate);
        for (std::size_t i = 0; i < smooth.size(); ++i) smooth[i] = steps[i] ? wanted[i] : smooth[i] + (wanted[i] - smooth[i]) * k;
        bendNow += (bend - bendNow) * slow;
        wheelNow += (wheel - wheelNow) * slow;
        PlayInfo here = play;
        here.ticks += start * ticksPerSample (play.bpm, rate);
        globalSources (lastSources, tables);
        for (int i = 0; i < kSynthLfos; ++i)
        {
            const auto l = static_cast<std::size_t> (i);
            if (p.choice (syn::lfoAt (i, syn::lfo::mode)) != static_cast<int> (LfoMode::free)) continue;
            runLfo (freeLfos[l], i, tables, smooth, here, 1.0f, count / rate);
            lastSources.value[static_cast<std::size_t> (ModSource::lfo1) + l] = freeLfos[l].value;
        }
        Buses buses;
        const Voice* newest = nullptr;
        if (start + count >= n) for (auto& v : voices) if (v.active() && (newest == nullptr || v.age > newest->age)) newest = &v;
        for (std::size_t i = 0; i < voices.size(); ++i) if (voices[i].active()) renderVoice (voices[i], i, p, tables, shared, coarse, here, count, inner, buses, &voices[i] == newest);
        const auto add = [&] (std::array<float, mostInner>& bus, float& residual)
        {
            if (std::abs (residual) < 1.0e-6f) { residual = 0; return; }
            for (int i = 0; i < inner; ++i) { bus[static_cast<std::size_t> (i)] += residual; residual *= residualDecay; }
        };
        add (buses.left, residualLeft); add (buses.right, residualRight); add (buses.directLeft, residualDirectLeft); add (buses.directRight, residualDirectRight);
        const auto lower = [&] (HalfBand& h, const std::array<float, mostInner>& bus, float* to)
        {
            for (int i = 0; i < count; ++i) to[i] = over == 1 ? bus[static_cast<std::size_t> (i)] : h.down (bus[static_cast<std::size_t> (i * 2)], bus[static_cast<std::size_t> (i * 2 + 1)]);
        };
        lower (halves[0], buses.left, left + start); lower (halves[1], buses.right, right + start);
        lower (halves[2], buses.directLeft, directLeft.data() + start); lower (halves[3], buses.directRight, directRight.data() + start);
    }
    renderFx (p, fx, play, automated, left, right, n);

    float loudest = 0;
    const float masterStep = (p[syn::master] - master) * glideFor (n, 0.01, rate) / static_cast<float> (n);
    for (int i = 0; i < n; ++i)
    {
        master += masterStep;
        left[i] = (left[i] + directLeft[static_cast<std::size_t> (i)]) * master;
        right[i] = (right[i] + directRight[static_cast<std::size_t> (i)]) * master;
        loudest = std::max ({ loudest, std::abs (left[i]), std::abs (right[i]) });
    }
    if (any || loudest > 1.0e-5f) quiet = 0;
    else quiet += n / rate;
    // An echo may be far behind the last one.
    bool echoes = false, effects = false;
    for (std::size_t i = 0; i < fxOn.size(); ++i) { effects = effects || fxOn[i] > 0; echoes = echoes || (fxOn[i] > 0 && static_cast<Fx> (i) == Fx::delay); }
    if (quiet > (echoes ? kMaxDelaySeconds + 0.2 : effects ? 0.5 : 0.01)) running = false;
    return true;
}

void SynthEngine::renderFx (const SynthParams& p, const SynthFx& fx, const PlayInfo& play, bool automated, float* left, float* right, int n) noexcept
{
    const float k = glideFor (n, automated ? static_cast<double> (kAutomationGlide) : 0.01, rate);
    const bool first = ! std::exchange (fxPrimed, true);
    for (const auto module : p.fxOrder)
    {
        const auto m = static_cast<std::size_t> (module);
        const auto& layout = fxLayout (module);
        const float target = p.on (layout.on()) && fx[m] != nullptr ? 1.0f : 0.0f;
        const bool starts = fxOn[m] <= 0;
        if (target == 0 && starts) continue;
        const auto value = [&] (int i)
        {
            float v = p[i];
            for (int g = 0; g < numGlobal; ++g)
            {
                const int slot = global[static_cast<std::size_t> (g)];
                if (p.matrix[static_cast<std::size_t> (slot)].target != i) continue;
                const float w = moved (i, work (i, v), matrixValue (p, lastSources, slot));
                v = logarithmic[static_cast<std::size_t> (i)] ? std::exp2 (w) : w;
            }
            const auto& r = scales[static_cast<std::size_t> (i)];
            v = std::clamp (v, r.low, r.high);
            monitor.values[static_cast<std::size_t> (i)].store (v, std::memory_order_relaxed);
            return v;
        };
        auto& now = fxValues[m];
        const float mix = value (layout.mix());
        if (starts || first) { now.to = layout.rest; fxMix[m] = mix; }
        const auto before = fxOn[m] * fxMix[m];
        now.from = now.to;
        for (std::size_t i = 0; i < layout.settings.size(); ++i)
        {
            const int index = layout.setting (static_cast<int> (i));
            const auto to = static_cast<std::size_t> (layout.settings[i]);
            const float want = value (index);
            if (starts || first) now.from[to] = now.to[to] = want;
            else if (scales[static_cast<std::size_t> (index)].steps) now.from[to] = now.to[to] = want;
            else now.to[to] += (want - now.to[to]) * k;
        }
        fxMix[m] += (mix - fxMix[m]) * k;
        fxOn[m] += (target - fxOn[m]) * glideFor (n, 0.005, rate);
        if (std::abs (target - fxOn[m]) < 1.0e-3f) fxOn[m] = target;
        if (fx[m] == nullptr) { fxOn[m] = 0; continue; }
        const float after = fxOn[m] * fxMix[m];
        std::array<float, kMaxSegment> wetLeft, wetRight;
        std::copy_n (left, n, wetLeft.begin());
        std::copy_n (right, n, wetRight.begin());
        fx[m]->process (now, play, nullptr, nullptr, wetLeft.data(), wetRight.data(), n);
        for (int i = 0; i < n; ++i)
        {
            const float wet = before + (after - before) * static_cast<float> (i + 1) / static_cast<float> (n);
            left[i] += (wetLeft[static_cast<std::size_t> (i)] - left[i]) * wet;
            right[i] += (wetRight[static_cast<std::size_t> (i)] - right[i]) * wet;
        }
    }
}
} // namespace son
