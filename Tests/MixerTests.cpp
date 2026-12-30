#include "Export/OfflineRenderer.h"
#include "Mixer/MixerOps.h"
#include "Project/ProjectFile.h"
#include "RealtimeBench.h"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <numbers>

using namespace son;

namespace
{
constexpr double kRate = 48000;
constexpr float kPi = std::numbers::pi_v<float>;

SamplePtr impulse()
{
    auto s = std::make_shared<SampleData>();
    s->sampleRate = kRate;
    s->left = s->right = { 1.0f, 0.0f, 0.0f, 0.0f };
    return s;
}
SampleLookup impulses() { return [p = impulse()] (const std::string&) { return p; }; }

/** Two channels on two mixer tracks. Each plays one impulse on step 0 unless told otherwise. */
struct Mix
{
    Project p;
    Id pattern = 0, a = 0, b = 0, trackA = 0, trackB = 0;
    Mix()
    {
        p.bpm = 120;
        p.editMaster().volume = 1.0f;
        a = add ("A");
        b = add ("B");
        trackA = addMixerTrack (p, "A");
        trackB = addMixerTrack (p, "B");
        p.editChannel (a)->mixerTrack = trackA;
        p.editChannel (b)->mixerTrack = trackB;
        pattern = addPattern (p);
        p.editPart (pattern, a)->steps[0] = { true, 1.0f, 1.0f, 0 };
    }
    Id add (const char* name)
    {
        const auto id = addChannel (p, ChannelType::sampler, name, "x");
        p.editChannel (id)->volume = 1.0f;
        p.editChannel (id)->sampler.env.attack = 0;
        p.editChannel (id)->sampler.envOn = true;
        return id;
    }
    RenderedAudio render() const { return renderPattern (p, pattern, impulses(), { kRate, 1, 1.0, 128 }); }
    MixerTrack& track (Id id) { return *p.editMixerTrack (id); }
};

/** Feeds a signal through one effect the way a track does. */
struct Rig
{
    EffectSlot slot;
    EffectRuntime runtime;
    std::vector<float> left, right;
    explicit Rig (EffectType type) : runtime (type, kRate, false) { slot.id = 1; slot.type = type; slot.values = defaultValues (type); }
    void set (int i, float v) { slot.values[static_cast<std::size_t> (i)] = v; }
    void run (const std::vector<float>& l, const std::vector<float>& r)
    {
        left = l;
        right = r;
        for (std::size_t at = 0; at < left.size(); at += kMaxSegment)
            runtime.process (slot, false, false, PlayInfo {}, left.data() + at, right.data() + at, static_cast<int> (std::min<std::size_t> (kMaxSegment, left.size() - at)));
    }
};
std::vector<float> sine (double hz, float level, std::size_t n = 48000)
{
    std::vector<float> x (n);
    for (std::size_t i = 0; i < n; ++i) x[i] = level * static_cast<float> (std::sin (2.0 * std::numbers::pi * hz * static_cast<double> (i) / kRate));
    return x;
}
std::vector<float> noise (float level, std::size_t n)
{
    std::vector<float> x (n);
    std::uint32_t s = 1;
    for (auto& v : x) { s ^= s << 13; s ^= s >> 17; s ^= s << 5; v = level * static_cast<float> (static_cast<double> (s) / 2147483648.0 - 1.0); }
    return x;
}
double rms (const std::vector<float>& x, std::size_t from, std::size_t to)
{
    double sum = 0;
    for (auto i = from; i < to; ++i) sum += static_cast<double> (x[i]) * x[i];
    return std::sqrt (sum / static_cast<double> (to - from));
}
double decibels (double ratio) { return 20.0 * std::log10 (std::max (1.0e-9, ratio)); }
float peakOf (const std::vector<float>& x) { float m = 0; for (float v : x) m = std::max (m, std::abs (v)); return m; }
/** Strength of one frequency. */
double tone (const std::vector<float>& x, double hz, std::size_t from)
{
    double re = 0, im = 0;
    for (auto i = from; i < x.size(); ++i) { const double a = 2.0 * std::numbers::pi * hz * static_cast<double> (i) / kRate; re += x[i] * std::cos (a); im += x[i] * std::sin (a); }
    return 2.0 * std::hypot (re, im) / static_cast<double> (x.size() - from);
}
}

// ---- Routing -------------------------------------------------------------------

TEST_CASE ("mixer: levels, balance, mute and polarity")
{
    Mix m;
    CHECK (m.render().left[0] == Catch::Approx (1.0f));
    m.track (m.trackA).volume = 0.5f;
    CHECK (m.render().left[0] == Catch::Approx (0.5f));
    m.track (m.trackA).pan = 1.0f;
    CHECK (m.render().left[0] == 0.0f);
    CHECK (m.render().right[0] == Catch::Approx (0.5f));
    m.track (m.trackA).pan = 0.0f;
    m.track (m.trackA).invertLeft = true;
    CHECK (m.render().left[0] == Catch::Approx (-0.5f));
    m.track (m.trackA).width = 0.0f;
    CHECK (m.render().right[0] == Catch::Approx (0.5f));
    m.track (m.trackA).mute = true;
    CHECK (m.render().peak() == 0.0f);
    m.track (m.trackA).mute = false;
    m.p.editMaster().mute = true;
    CHECK (m.render().peak() == 0.0f);
}

TEST_CASE ("mixer: groups, sends and pre-fader sends add up")
{
    Mix m;
    REQUIRE (setOutput (m.p, m.trackA, m.trackB));
    m.track (m.trackB).volume = 0.5f;
    CHECK (m.render().left[0] == Catch::Approx (0.5f));
    REQUIRE (setOutput (m.p, m.trackA, kMasterId));
    REQUIRE (addSend (m.p, m.trackA, m.trackB, 0.5f));
    CHECK (m.render().left[0] == Catch::Approx (1.25f));
    m.track (m.trackA).volume = 0.0f;
    CHECK (m.render().left[0] == Catch::Approx (0.0f));
    m.track (m.trackA).sends[0].preFader = true;
    CHECK (m.render().left[0] == Catch::Approx (0.25f));
    m.track (m.trackA).mute = true;                    // mute silences sends as well
    CHECK (m.render().peak() == 0.0f);
}

TEST_CASE ("mixer: solo keeps what feeds the track and the way out")
{
    Mix m;
    m.p.editPart (m.pattern, m.b)->steps[4] = { true, 1.0f, 1.0f, 0 };
    const auto bus = addMixerTrack (m.p, "Bus"), direct = m.add ("Direct");
    m.p.editPart (m.pattern, direct)->steps[8] = { true, 1.0f, 1.0f, 0 };
    setOutput (m.p, m.trackA, bus);
    const auto hit = [&] (const RenderedAudio& r, int step) { return r.left[static_cast<std::size_t> (step * 6000)] > 0.5f; };
    auto all = m.render();
    CHECK ((hit (all, 0) && hit (all, 4) && hit (all, 8)));
    m.track (bus).solo = true;
    all = m.render();
    CHECK ((hit (all, 0) && ! hit (all, 4) && ! hit (all, 8)));
    m.track (bus).solo = false;
    m.track (m.trackA).solo = true;
    all = m.render();
    CHECK ((hit (all, 0) && ! hit (all, 4) && ! hit (all, 8)));
}

TEST_CASE ("mixer: feedback loops are refused")
{
    Mix m;
    const auto c = addMixerTrack (m.p, "C");
    CHECK (setOutput (m.p, m.trackA, m.trackB));
    CHECK (setOutput (m.p, m.trackB, c));
    CHECK_FALSE (setOutput (m.p, c, m.trackA));
    CHECK_FALSE (addSend (m.p, c, m.trackA));
    CHECK_FALSE (setOutput (m.p, c, c));
    CHECK_FALSE (addSend (m.p, kMasterId, c));
    CHECK_FALSE (addSend (m.p, m.trackA, m.trackB));   // already its output
    setEffect (m.p, m.trackA, 0, EffectType::compressor);
    CHECK_FALSE (setSidechain (m.p, m.trackA, 0, c));
    setEffect (m.p, c, 3, EffectType::compressor);
    CHECK (setSidechain (m.p, c, 3, m.trackA));

    // The same rules repair a hand-edited file.
    m.track (c).output = m.trackA;
    m.track (c).sends.push_back ({ m.trackB, 1.0f, false });
    m.track (m.trackB).sends.push_back ({ 999, 1.0f, false });
    sanitiseRoutes (m.p);
    CHECK (m.track (c).output == kMasterId);
    CHECK (m.track (c).sends.empty());
    CHECK (m.track (m.trackB).sends.empty());
    CHECK (m.track (c).slots[3].sidechain == m.trackA);
}

TEST_CASE ("mixer: removing a track hands its inputs to its output")
{
    Mix m;
    setOutput (m.p, m.trackA, m.trackB);
    const auto c = addMixerTrack (m.p, "C");
    addSend (m.p, c, m.trackA);
    setEffect (m.p, m.trackB, 0, EffectType::compressor);
    setSidechain (m.p, m.trackB, 0, m.trackA);
    removeMixerTrack (m.p, m.trackA);
    CHECK (m.p.findChannel (m.a)->mixerTrack == m.trackB);
    CHECK (m.track (c).sends.empty());
    CHECK (m.track (m.trackB).slots[0].sidechain == 0);
    removeMixerTrack (m.p, kMasterId);
    CHECK (m.p.mixer.size() == 3);
}

TEST_CASE ("mixer: parallel paths stay aligned behind a look-ahead limiter")
{
    Mix m;
    m.p.editPart (m.pattern, m.b)->steps[0] = { true, 1.0f, 1.0f, 0 };
    setEffect (m.p, m.trackA, 0, EffectType::limiter);
    m.track (m.trackA).slots[0].values[lim::ceiling] = 0.0f;
    PlanBuilder builder;
    CHECK (builder.build (m.p, m.pattern, impulses())->mixer.latency == kLimiterLookahead);
    auto r = m.render();
    CHECK (r.left[0] == Catch::Approx (2.0f));          // both impulses on the very first sample
    CHECK (std::abs (r.left[kLimiterLookahead]) < 1.0e-6f);
    m.track (m.trackA).slots[0].bypass = true;          // bypassing does not shift anything
    r = m.render();
    CHECK (r.left[0] == Catch::Approx (2.0f));
}

TEST_CASE ("mixer: ten effects run in order")
{
    Mix m;
    for (int i = 0; i < kEffectSlots; ++i)
    {
        setEffect (m.p, m.trackA, i, EffectType::stereo);
        m.track (m.trackA).slots[static_cast<std::size_t> (i)].values[image::width] = 1.0f;
    }
    CHECK (m.render().left[0] == Catch::Approx (1.0f));
    const auto third = m.track (m.trackA).slots[2], fourth = m.track (m.trackA).slots[3];
    m.track (m.trackA).slots[2].bypass = true;
    moveEffect (m.p, m.trackA, 2, 5);
    CHECK (m.track (m.trackA).slots[5].bypass);
    CHECK (m.track (m.trackA).slots[5].id != third.id);
    CHECK (m.track (m.trackA).slots[2].id == fourth.id);
}

// ---- Clicks ---------------------------------------------------------------------

TEST_CASE ("mixer: changing anything while it plays does not click")
{
    Project p;
    p.bpm = 60;
    p.editMaster().volume = 1.0f;
    const auto channel = addChannel (p, ChannelType::synth, "Tone");
    auto& synth = p.editChannel (channel)->synth;
    synth.osc (0, syn::osc::position) = 1;
    const auto a = addMixerTrack (p, "A"), b = addMixerTrack (p, "B"), c = addMixerTrack (p, "C");
    p.editChannel (channel)->mixerTrack = a;
    const auto pattern = addPattern (p);
    auto* part = p.editPart (pattern, channel);
    part->usesNotes = true;
    // Where in its cycle the tone is when something changes decides how loud a click would be.
    part->notes = { { GENERATE (0, 9, 12, 15, 21), 3840 * 4, 45, 1.0f } };     // 110 Hz
    PlanBuilder builder;
    Engine e;
    e.setSampleRate (kRate);
    std::vector<float> l (4800), r (4800);
    float last = 0;
    const auto play = [&]
    {
        e.publish (builder.build (p, pattern, {}));
        for (std::size_t at = 0; at < l.size(); at += 128)
        {
            float* out[] { l.data() + at, r.data() + at };
            e.process (out, 2, static_cast<int> (std::min<std::size_t> (128, l.size() - at)));
        }
        float jump = 0;
        for (float v : l) { jump = std::max (jump, std::abs (v - last)); last = v; }
        return jump;
    };
    e.send ({ EngineCommand::Type::play });
    play();
    const float normal = play();
    REQUIRE (normal > 0.001f);
    const float limit = normal * 2.5f;
    const auto step = [&] (const char* what, auto&& change)
    {
        INFO (what);
        change();
        CHECK (play() < limit);
        CHECK (play() < limit);
    };
    step ("mute", [&] { p.editMixerTrack (a)->mute = true; });
    step ("unmute", [&] { p.editMixerTrack (a)->mute = false; });
    step ("invert", [&] { p.editMixerTrack (a)->invertLeft = true; });
    step ("add limiter", [&] { setEffect (p, a, 0, EffectType::limiter); });
    step ("bypass", [&] { p.editMixerTrack (a)->slots[0].bypass = true; });
    step ("undo bypass", [&] { p.editMixerTrack (a)->slots[0].bypass = false; });
    step ("add filter", [&] { setEffect (p, a, 1, EffectType::filter); });
    step ("filter mode", [&] { p.editMixerTrack (a)->slots[1].values[filt::mode] = 2; });
    step ("reorder", [&] { moveEffect (p, a, 0, 1); });
    step ("replace", [&] { setEffect (p, a, 0, EffectType::equalizer); });
    step ("add distortion", [&] { setEffect (p, a, 2, EffectType::distortion); p.editMixerTrack (a)->slots[2].values[dist::drive] = 0; });
    step ("distortion shape", [&] { p.editMixerTrack (a)->slots[2].values[dist::shape] = 2; });
    step ("remove", [&] { setEffect (p, a, 1, EffectType::none); });
    step ("send", [&] { addSend (p, a, b, 0.5f); });
    step ("pre-fader", [&] { p.editMixerTrack (a)->sends[0].preFader = true; });
    step ("no send", [&] { removeSend (p, a, b); });
    step ("output", [&] { setOutput (p, a, b); });
    step ("turn a route round", [&] { setOutput (p, a, kMasterId); setOutput (p, b, a); });
    step ("limiter on another path", [&] { setEffect (p, c, 0, EffectType::limiter); });
    step ("move the channel", [&] { p.editChannel (channel)->mixerTrack = c; });
    step ("remove its track", [&] { removeMixerTrack (p, c); });
}

// ---- Effects ----------------------------------------------------------------------

TEST_CASE ("effects: every one is finite, bounded and leaves silence silent")
{
    for (int i = 1; i < kNumEffectTypes; ++i)
    {
        const auto type = static_cast<EffectType> (i);
        const auto& info = effectInfo (type);
        INFO (info.name);
        for (int extreme = 0; extreme < 3; ++extreme)
        {
            Rig rig (type);
            for (std::size_t k = 0; k < info.params.size(); ++k)
                if (extreme > 0) rig.set (static_cast<int> (k), extreme == 1 ? info.params[k].low : info.params[k].high);
            rig.run (std::vector<float> (4800), std::vector<float> (4800));
            CHECK (peakOf (rig.left) < 1.0e-6f);
            const auto x = noise (0.5f, 96000);
            rig.run (x, sine (220, 0.5f, 96000));
            bool finite = true;
            for (float v : rig.left) finite = finite && std::isfinite (v);
            CHECK (finite);
            // Every band of an equalizer turned up at one place adds up to what its curve shows, and a little for the ringing.
            float limit = 60.0f;
            if (type == EffectType::equalizer)
                for (double hz = 20; hz < 20000; hz *= 1.02) limit = std::max (limit, 1.5f * juce::Decibels::decibelsToGain (equalizerGainDb (rig.slot.values, hz, kRate)));
            CHECK (peakOf (rig.left) < limit);
        }
        // Dry means untouched, whatever the effect.
        Rig dry (type);
        dry.slot.mix = 0;
        const auto x = noise (0.5f, 4800);
        dry.run (x, x);
        const auto lag = static_cast<std::size_t> (dry.runtime.latency());
        float error = 0;
        for (std::size_t k = lag; k < x.size(); ++k) error = std::max (error, std::abs (dry.left[k] - x[k - lag]));
        CHECK (error < 1.0e-6f);
    }
}

TEST_CASE ("effects: the equalizer does what its curve shows")
{
    Rig flat (EffectType::equalizer);
    const auto x = noise (0.5f, 9600);
    flat.run (x, x);
    float error = 0;
    for (std::size_t i = 0; i < x.size(); ++i) error = std::max (error, std::abs (flat.left[i] - x[i]));
    CHECK (error < 1.0e-5f);

    for (double hz : { 60.0, 200.0, 1000.0, 3000.0, 9000.0 })
    {
        Rig rig (EffectType::equalizer);
        rig.set (eq::lowCut, 100); rig.set (eq::lowGain, 6); rig.set (eq::aHz, 1000); rig.set (eq::aGain, -12);
        rig.set (eq::bHz, 3000); rig.set (eq::bGain, 9); rig.set (eq::bQ, 3); rig.set (eq::highGain, -6); rig.set (eq::highCut, 12000);
        rig.set (eq::cGain, 5); rig.set (eq::dHz, 1500); rig.set (eq::dGain, -4); rig.set (eq::eHz, 8000); rig.set (eq::eGain, 7); rig.set (eq::eQ, 2); rig.set (eq::output, -3);
        const auto in = sine (hz, 0.1f);
        rig.run (in, in);
        CHECK (decibels (rms (rig.left, 24000, 48000) / rms (in, 24000, 48000)) == Catch::Approx (equalizerGainDb (rig.slot.values, hz, kRate)).margin (0.15));
    }
}

TEST_CASE ("effects: an equalizer from before it had seven bands sounds the same")
{
    // The bands that are new start flat, and a flat one changes nothing at all.
    Rig rig (EffectType::equalizer);
    for (int i : { static_cast<int> (eq::cGain), static_cast<int> (eq::dGain), static_cast<int> (eq::eGain), static_cast<int> (eq::output) }) CHECK (rig.slot.values[static_cast<std::size_t> (i)] == 0.0f);
    rig.set (eq::aGain, 9);
    Rig moved (EffectType::equalizer);
    moved.set (eq::aGain, 9); moved.set (eq::cHz, 900); moved.set (eq::dQ, 6); moved.set (eq::eHz, 3000);
    const auto x = noise (0.5f, 9600);
    rig.run (x, x);
    moved.run (x, x);
    CHECK (rig.left == moved.left);
    CHECK (rig.left != x);
}

TEST_CASE ("effects: dynamics")
{
    Rig c (EffectType::compressor);
    c.set (comp::threshold, -20); c.set (comp::ratio, 4); c.set (comp::knee, 0); c.set (comp::attack, 1); c.set (comp::release, 500);
    const std::vector<float> loud (48000, 1.0f), quiet (48000, 0.05f);
    c.run (loud, loud);
    CHECK (decibels (c.left.back()) == Catch::Approx (-15).margin (0.1));      // 20 dB over becomes 5
    CHECK (c.runtime.takeReduction() == Catch::Approx (15).margin (0.1));
    Rig q (EffectType::compressor);
    q.set (comp::threshold, -20);
    q.run (quiet, quiet);
    CHECK (q.left.back() == Catch::Approx (0.05f));

    for (int shape = 0; shape < 3; ++shape)
    {
        Rig l (EffectType::limiter);
        l.set (lim::gain, 18); l.set (lim::ceiling, -1); l.set (lim::release, 20);
        auto x = shape == 0 ? noise (0.9f, 96000) : sine (shape == 1 ? 50 : 5000, 0.9f, 96000);
        if (shape == 1) for (std::size_t i = 0; i < x.size(); ++i) x[i] *= static_cast<float> (i % 12000) / 12000.0f;
        l.run (x, x);
        CHECK (peakOf (l.left) <= std::pow (10.0f, -0.05f) + 1.0e-5f);
        CHECK (rms (l.left, 48000, 96000) > 0.25);
    }
}

TEST_CASE ("effects: a sidechain ducks one track with another")
{
    Mix m;
    auto& synth = *m.p.editChannel (m.b);
    synth.type = ChannelType::synth;
    synth.synth.env (0, syn::env::attack) = 0.001f;
    synth.synth.env (0, syn::env::release) = 0.1f;
    synth.synth.osc (0, syn::osc::position) = 1;
    auto* part = m.p.editPart (m.pattern, m.b);
    part->usesNotes = true;
    part->notes = { { 0, 3840, 60, 0.5f } };
    m.p.editPart (m.pattern, m.a)->steps[0].on = false;
    m.p.editPart (m.pattern, m.a)->steps[8] = { true, 1.0f, 1.0f, 0 };
    m.track (m.trackA).volume = 0;                       // the key is taken before the fader
    setEffect (m.p, m.trackB, 2, EffectType::compressor);
    auto& values = m.track (m.trackB).slots[2].values;
    values[comp::threshold] = -40; values[comp::ratio] = 20; values[comp::attack] = 0.1f; values[comp::release] = 200;
    REQUIRE (setSidechain (m.p, m.trackB, 2, m.trackA));
    const auto r = m.render();
    const double before = rms (r.left, 43200, 48000), after = rms (r.left, 48100, 50500);
    CHECK (before > 0.02);
    CHECK (after < before * 0.85);
    m.track (m.trackB).slots[2].sidechain = 0;
    m.p.editPart (m.pattern, m.a)->steps[8].on = false;
    const auto same = m.render();
    CHECK (rms (same.left, 48100, 50500) == Catch::Approx (rms (same.left, 43200, 48000)).epsilon (0.1));
}

TEST_CASE ("effects: delay echoes on the beat")
{
    Mix m;
    setEffect (m.p, m.trackA, 0, EffectType::delay);
    auto& s = m.track (m.trackA).slots[0];
    for (auto [k, value] : { std::pair { echo::sync, 9.0f }, { echo::feedback, 0.5f }, { echo::lowCut, 20.0f }, { echo::highCut, 20000.0f }, { echo::pingPong, 0.0f } }) s.values[static_cast<std::size_t> (k)] = value;   // a quarter note at 120 BPM is 24000 samples
    s.mix = 0.5f;
    const auto r = m.render();
    const auto strongest = [&] (std::size_t from, std::size_t to) { return std::max_element (r.left.begin() + static_cast<std::ptrdiff_t> (from), r.left.begin() + static_cast<std::ptrdiff_t> (to)) - r.left.begin(); };
    CHECK (std::abs (strongest (12000, 36000) - 24000) <= 1);
    CHECK (std::abs (strongest (36000, 60000) - 48000) <= 2);
    CHECK (r.left[0] == Catch::Approx (0.5f));
    s.values[echo::pingPong] = 1;
    const auto p = m.render();
    CHECK (rms (p.left, 23900, 24100) > 10 * rms (p.right, 23900, 24100));
    CHECK (rms (p.right, 47900, 48100) > 10 * rms (p.left, 47900, 48100));
}

TEST_CASE ("effects: reverb decays in the time it says, at a steady level")
{
    for (float decay : { 0.5f, 2.0f, 8.0f })
    {
        Rig r (EffectType::reverb);
        r.set (verb::decay, decay); r.set (verb::damping, 20000); r.set (verb::lowCut, 20);
        r.slot.mix = 1.0f;
        auto x = noise (1.0f, 48000 * 4);
        float smooth = 0;                                   // highs die sooner by design, so measure the mids
        for (auto& s : x) s = smooth += (s - smooth) * 0.1f;
        std::fill (x.begin() + 48000 * 2, x.end(), 0.0f);
        r.run (x, x);
        const auto stop = static_cast<std::size_t> (48000 * 2 + 9600);
        const auto later = stop + static_cast<std::size_t> (decay * 0.2f * 48000);
        const double fell = decibels (rms (r.left, stop, stop + 4800) / rms (r.left, later, later + 4800));
        CHECK (fell == Catch::Approx (12).margin (3));       // 60 dB per decay time
        CHECK (std::abs (decibels (rms (r.left, 72000, 96000) / rms (x, 72000, 96000))) < 7);
        const double balance = decibels (rms (r.left, 48000, 96000) / rms (r.right, 48000, 96000));
        CHECK (std::abs (balance) < 3);
    }
}

TEST_CASE ("effects: distortion adds harmonics and keeps aliases low")
{
    const double hz = 4100;
    for (int shape = 0; shape < 3; ++shape)
    {
        Rig d (EffectType::distortion);
        d.set (dist::shape, static_cast<float> (shape)); d.set (dist::drive, 12); d.set (dist::tone, 20000); d.set (dist::output, 0);
        const auto x = sine (hz, 0.5f);
        d.run (x, x);
        CHECK (tone (d.left, hz * 3, 9600) > 0.02);
        CHECK (tone (d.left, 48000 - hz * 11, 9600) < 0.02);     // the 11th harmonic folded back
    }
    Rig s (EffectType::saturation);
    s.set (sat::warmth, 1);
    const auto x = sine (200, 0.5f);
    s.run (x, x);
    CHECK (tone (s.left, 400, 9600) > 0.01);                     // uneven shaping gives even harmonics
    double mean = 0;
    for (std::size_t i = 24000; i < 48000; ++i) mean += s.left[i] / 24000.0;
    CHECK (std::abs (mean) < 1.0e-3);
}

TEST_CASE ("effects: stereo tools")
{
    Rig s (EffectType::stereo);
    s.set (image::width, 0);
    s.run (sine (300, 0.5f), std::vector<float> (48000));
    CHECK (s.left == s.right);
    Rig bass (EffectType::stereo);
    bass.set (image::monoBelow, 200);
    bass.run (sine (40, 0.5f), std::vector<float> (48000));
    CHECK (rms (bass.right, 24000, 48000) == Catch::Approx (rms (bass.left, 24000, 48000)).epsilon (0.12));
}

TEST_CASE ("effects: settings added later change nothing until used")
{
    // As in a file from before version 12: what is missing gets its default.
    Mix m;
    for (int i = 1; i < kNumEffectTypes; ++i) setEffect (m.p, i <= 10 ? m.trackA : m.trackB, (i - 1) % 10, static_cast<EffectType> (i));
    auto root = juce::JSON::parse (projectFile::toJson (m.p));
    int removed = 0;
    for (auto& track : *root["mixer"].getArray())
        for (auto& slot : *track["slots"].getArray())
            for (auto* key : { "detector", "asymmetry", "voices", "cross", "damping", "stages", "input", "bits", "tone", "diffusion", "bass", "early", "modDepth" })
                if (auto* o = slot.getDynamicObject(); slot["type"].toString() != "bitcrusher" && slot["type"].toString() != "distortion" && slot["type"].toString() != "reverb" && o->hasProperty (key)) { o->removeProperty (key); ++removed; }
    CHECK (removed > 8);
    root.getDynamicObject()->setProperty ("schemaVersion", 11);
    Project back;
    REQUIRE (projectFile::fromJson (juce::JSON::toString (root), back).wasOk());
    CHECK (back.mixer == m.p.mixer);
    CHECK (makeDefaultProject().master().volume == 1.0f);
}

TEST_CASE ("effects: presets stay inside the ranges")
{
    for (int i = 1; i < kNumEffectTypes; ++i)
        for (auto& preset : effectPresets (static_cast<EffectType> (i)))
        {
            INFO (preset.name);
            const auto& params = effectInfo (static_cast<EffectType> (i)).params;
            Rig rig (static_cast<EffectType> (i));
            for (auto& [index, value] : preset.values)
            {
                REQUIRE (index < static_cast<int> (params.size()));
                CHECK (value >= params[static_cast<std::size_t> (index)].low);
                CHECK (value <= params[static_cast<std::size_t> (index)].high);
                rig.set (index, value);
            }
            const auto x = noise (0.4f, 48000);
            rig.run (x, x);
            CHECK (peakOf (rig.left) < 4.0f);
            CHECK (rms (rig.left, 24000, 48000) > 0.005);
        }
}

TEST_CASE ("effects: the soft clipper leaves quiet sound alone and holds loud sound")
{
    Rig quiet (EffectType::clipper);
    const auto soft = noise (0.6f, 9600);                          // the threshold is at 0.63
    quiet.run (soft, soft);
    CHECK (quiet.left == soft);
    Rig loud (EffectType::clipper);
    const auto x = sine (100, 4.0f);
    loud.run (x, x);
    CHECK (peakOf (loud.left) <= 1.0f);
    CHECK (peakOf (loud.left) > 0.95f);
    for (float in : { 0.3f, 0.8f, 1.5f }) CHECK (transferCurve (EffectType::clipper, loud.slot.values, in) <= std::min (in, 1.0f));
    Rig steady (EffectType::clipper);
    const std::vector<float> level (4800, 0.8f);
    steady.run (level, level);
    CHECK (steady.left.back() == Catch::Approx (transferCurve (EffectType::clipper, steady.slot.values, 0.8f)).margin (1e-4));
}

TEST_CASE ("effects: the distortion rack's modules can be added, moved and removed")
{
    Rig bare (EffectType::rack);
    for (int p = 0; p < kRackPlaces; ++p) setRackModule (bare.slot, p, RackModule::none);
    bare.set (rack::clip, 0);
    const auto x = noise (0.5f, 9600);
    bare.run (x, x);
    CHECK (bare.left == x);                                        // empty means untouched

    const auto at = [] (const EffectSlot& s, int p) { return static_cast<RackModule> (static_cast<int> (s.values[static_cast<std::size_t> (p)])); };
    setRackModule (bare.slot, 0, RackModule::filter);
    setRackModule (bare.slot, 2, RackModule::speaker);
    setRackModule (bare.slot, 2, RackModule::filter);              // changes places with the one that was there
    CHECK (at (bare.slot, 0) == RackModule::speaker);
    CHECK (at (bare.slot, 2) == RackModule::filter);
    swapRackModules (bare.slot, 2, 3);
    CHECK (at (bare.slot, 2) == RackModule::none);
    CHECK (at (bare.slot, 3) == RackModule::filter);

    // Each module does its own thing.
    const auto only = [] (Rig& r, RackModule m) { for (int p = 0; p < kRackPlaces; ++p) setRackModule (r.slot, p, p == 0 ? m : RackModule::none); };
    Rig dist (EffectType::rack);
    only (dist, RackModule::distortion);
    const auto low = sine (300, 0.5f), high = sine (12000, 0.5f);
    dist.run (low, low);
    CHECK (tone (dist.left, 900, 9600) > 0.02);
    Rig filter (EffectType::rack);
    only (filter, RackModule::filter);
    filter.set (rack::filtCutoff, 1000);
    filter.run (high, high);
    CHECK (decibels (rms (filter.left, 24000, 48000) / rms (high, 24000, 48000)) < -35);
    Rig speaker (EffectType::rack);
    only (speaker, RackModule::speaker);
    speaker.run (high, high);
    CHECK (decibels (rms (speaker.left, 24000, 48000) / rms (high, 24000, 48000)) < -20);
    Rig chorus (EffectType::rack);
    only (chorus, RackModule::chorus);
    chorus.run (low, low);
    CHECK (rms (chorus.left, 24000, 48000) > 0.05);
    CHECK (chorus.left != chorus.right);

    // A change of order while a tone plays dips, but does not click.
    Rig r (EffectType::rack);
    only (r, RackModule::filter);
    setRackModule (r.slot, 1, RackModule::speaker);
    const auto tone300 = sine (300, 0.3f, 24000);
    r.run (tone300, tone300);
    float usual = 0, during = 0;
    for (std::size_t i = 12000; i < 24000; ++i) usual = std::max (usual, std::abs (r.left[i] - r.left[i - 1]));
    float before = r.left.back();
    swapRackModules (r.slot, 0, 1);
    r.set (rack::speakType, 3);
    auto more = sine (300, 0.3f, 36000);
    more.erase (more.begin(), more.begin() + 24000);
    r.run (more, more);
    for (float v : r.left) { during = std::max (during, std::abs (v - before)); before = v; }
    CHECK (during < usual * 3.0f);
}

TEST_CASE ("effects: the delay's feedback stays under control")
{
    for (auto [index, value] : { std::pair { echo::bits, 3.0f }, { echo::rate, 2000.0f }, { echo::drive, 36.0f }, { echo::diffusion, 1.0f }, { echo::modDepth, 10.0f }, { echo::keepPitch, 1.0f } })
    {
        INFO (index);
        Rig d (EffectType::delay);
        d.set (echo::sync, 0); d.set (echo::time, 50); d.set (echo::feedback, 0.8f); d.set (index, value); d.set (echo::symmetry, 0.5f);
        auto x = noise (0.5f, 48000 * 3);
        std::fill (x.begin() + 24000, x.end(), 0.0f);
        d.run (x, x);
        CHECK (peakOf (d.left) < 3.0f);
        CHECK (rms (d.left, 48000 * 3 - 4800, 48000 * 3) < 0.005);   // and dies away
    }
    // Keeping the pitch: a new time leaves a tone at its frequency.
    Rig d (EffectType::delay);
    d.set (echo::sync, 0); d.set (echo::time, 100); d.set (echo::feedback, 0); d.set (echo::keepPitch, 1); d.set (echo::pingPong, 0);
    const auto x = sine (1000, 0.5f, 24000);
    d.run (x, x);
    d.set (echo::time, 180);
    d.run (x, x);
    CHECK (tone (d.left, 1000, 14400) > 0.4);
}

// ---- Files --------------------------------------------------------------------------

TEST_CASE ("mixer: saves and loads completely")
{
    Mix m;
    addTrack (m.p);
    setOutput (m.p, m.trackB, m.trackA);
    addSend (m.p, m.trackB, kMasterId, 0.3f);
    m.track (m.trackB).sends[0].preFader = true;
    m.track (m.trackB).width = 1.5f;
    m.track (m.trackB).invertRight = true;
    for (int i = 1; i < kNumEffectTypes; ++i)
        setEffect (m.p, i <= 10 ? m.trackA : m.trackB, (i - 1) % 10, static_cast<EffectType> (i));
    m.track (m.trackA).slots[3].bypass = true;
    m.track (m.trackA).slots[0].values[eq::aGain] = 5.5f;
    REQUIRE (setSidechain (m.p, m.trackA, 1, m.trackB));
    Project back;
    REQUIRE (projectFile::fromJson (projectFile::toJson (m.p), back).wasOk());
    CHECK (back == m.p);

    const auto file = juce::File::createTempFile ("sonchain");
    REQUIRE (projectFile::saveChain (*m.p.findMixerTrack (m.trackA), file).wasOk());
    std::array<EffectSlot, kEffectSlots> chain;
    REQUIRE (projectFile::loadChain (file, chain).wasOk());
    setChain (m.p, m.trackB, chain);
    CHECK (m.track (m.trackB).slots[0].values == m.track (m.trackA).slots[0].values);
    CHECK (m.track (m.trackB).slots[0].id != m.track (m.trackA).slots[0].id);
    CHECK (m.track (m.trackB).slots[1].sidechain == 0);
    REQUIRE (file.replaceWithText ("nonsense"));
    CHECK (projectFile::loadChain (file, chain).failed());
    file.deleteFile();
}

TEST_CASE ("version 2 projects keep their master volume and sound")
{
    Mix m;
    auto root = juce::JSON::parse (projectFile::toJson (m.p));
    auto* o = root.getDynamicObject();
    o->setProperty ("schemaVersion", 2);
    o->removeProperty ("mixer");
    o->setProperty ("masterVolume", 0.6);
    for (auto& c : *o->getProperty ("channels").getArray()) c.getDynamicObject()->removeProperty ("mixerTrack");
    Project loaded;
    REQUIRE (projectFile::fromJson (juce::JSON::toString (root), loaded).wasOk());
    CHECK (loaded.mixer.size() == 1);
    CHECK (loaded.master().volume == Catch::Approx (0.6f));
    CHECK (renderPattern (loaded, m.pattern, impulses(), { kRate, 1, 0.1, 128 }).left[0] == Catch::Approx (0.6f));
}

// Hidden from normal runs: son_tests "[bench]"
TEST_CASE ("bench: 24 channels through 16 mixer tracks and 48 effects", "[.][bench]")
{
    Project p = makeDefaultProject();
    const auto pattern = p.patterns[0]->id;
    while (p.channels.size() < 24) p.editChannel (addChannel (p, ChannelType::synth, "Synth"))->synth = ClassicSynth {}.upgrade();
    while (p.mixer.size() < 17) addMixerTrack (p);
    int k = 0;
    for (auto& c : std::vector (p.channels))
    {
        p.editChannel (c->id)->mixerTrack = p.mixer[static_cast<std::size_t> (1 + k++ % 16)]->id;
        auto* part = p.editPart (pattern, c->id);
        part->usesNotes = true;
        for (int i = 0; i < 16; ++i) part->notes.push_back ({ i * 240, 230, 48 + i % 12 });
    }
    const EffectType rack[] { EffectType::equalizer, EffectType::compressor, EffectType::saturation, EffectType::chorus, EffectType::delay, EffectType::reverb };
    for (std::size_t i = 1; i < 17; ++i) for (std::size_t s = 0; s < 3; ++s) setEffect (p, p.mixer[i]->id, static_cast<int> (s), rack[(i * 3 + s) % 6]);
    PlanBuilder builder;
    Engine e;
    e.setSampleRate (kRate);
    e.publish (builder.build (p, pattern, impulses()));
    e.send ({ EngineCommand::Type::play });
    CHECK (benchEngine (e, "48 effects", 20) < 2.667);

    for (int t = 1; t < kNumEffectTypes; ++t)
    {
        Rig rig (static_cast<EffectType> (t));
        const auto x = noise (0.5f, 48000);
        const auto start = std::chrono::steady_clock::now();
        rig.run (x, x);
        std::printf ("  %-11s %.2f%% of one core\n", effectInfo (static_cast<EffectType> (t)).name, std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - start).count() / 10.0);
    }
}
