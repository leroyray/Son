#include "Audio/SampleLibrary.h"
#include "Export/OfflineRenderer.h"
#include "Project/ProjectFile.h"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <complex>
#include <juce_dsp/juce_dsp.h>
#include <numbers>

using namespace son;

extern thread_local int heapCalls;
using Catch::Approx;

namespace
{
/** A synth on its own, without a project around it. */
struct Rig
{
    SynthParams p;
    SynthEngine engine;
    SynthTables tables;
    SynthFx fx;
    PlayInfo play;
    std::vector<float> left, right;
    double rate;

    explicit Rig (SynthParams params = {}, double sampleRate = 48000, SamplePtr sample = {}) : p (std::move (params)), engine (sampleRate), tables { {}, subWaves(), builtInNoise (p.noise), ShapeTables (*p.shapes), std::move (sample) }, rate (sampleRate) { refresh(); }
    void refresh()
    {
        for (std::size_t i = 0; i < p.waves.size(); ++i) tables.waves[i] = loadWavetable (p.waves[i]);
        tables.noise = builtInNoise (p.noise);
        tables.shapes = ShapeTables (*p.shapes);
        for (std::size_t i = 0; i < fx.size(); ++i) if (p.on (fxLayout (static_cast<Fx> (i)).on()) && fx[i] == nullptr) fx[i] = makeSynthEffect (static_cast<Fx> (i), rate);
    }
    void on (int pitch, float velocity = 1, std::uint32_t id = 1) { engine.noteOn (p, pitch, velocity, id); }
    void off (std::uint32_t id = 1) { engine.noteOff (p, id); }
    /** Plays on and keeps only this stretch. */
    Rig& run (double seconds)
    {
        const auto n = static_cast<std::size_t> (seconds * rate) / 64 * 64;
        left.assign (n, 0);
        right.assign (n, 0);
        for (std::size_t i = 0; i < n; i += 64) engine.render (p, tables, fx, play, false, left.data() + i, right.data() + i, 64);
        return *this;
    }
    [[nodiscard]] float peak() const { float m = 0; for (std::size_t i = 0; i < left.size(); ++i) m = std::max ({ m, std::abs (left[i]), std::abs (right[i]) }); return m; }
    [[nodiscard]] double rms() const { double s = 0; for (float v : left) s += static_cast<double> (v) * static_cast<double> (v); return std::sqrt (s / static_cast<double> (left.size())); }
    [[nodiscard]] bool finite() const { return std::all_of (left.begin(), left.end(), [] (float v) { return std::isfinite (v); }) && std::all_of (right.begin(), right.end(), [] (float v) { return std::isfinite (v); }); }
    /** How strong one frequency is, as the amplitude of a sine. */
    [[nodiscard]] double tone (double hz) const
    {
        std::complex<double> sum;
        double weight = 0;
        for (std::size_t i = 0; i < left.size(); ++i)
        {
            const double t = static_cast<double> (i), w = 0.5 - 0.5 * std::cos (2 * std::numbers::pi * t / static_cast<double> (left.size()));
            sum += static_cast<double> (left[i]) * w * std::polar (1.0, -2 * std::numbers::pi * hz * t / rate);
            weight += w;
        }
        return 2 * std::abs (sum) / weight;
    }
    /** The strongest frequency, to a fraction of a bin. */
    [[nodiscard]] double pitch() const
    {
        constexpr int order = 15, size = 1 << order;
        juce::dsp::FFT fft (order);
        std::vector<float> data (size * 2, 0.0f);
        for (std::size_t i = 0; i < std::min<std::size_t> (size, left.size()); ++i) data[i] = left[i] * static_cast<float> (0.5 - 0.5 * std::cos (2 * std::numbers::pi * static_cast<double> (i) / size));
        fft.performFrequencyOnlyForwardTransform (data.data(), true);
        const auto best = static_cast<std::size_t> (std::max_element (data.begin() + 2, data.begin() + size / 2) - data.begin());
        const double a = std::log (static_cast<double> (data[best - 1]) + 1e-12), b = std::log (static_cast<double> (data[best]) + 1e-12), c = std::log (static_cast<double> (data[best + 1]) + 1e-12);
        return (static_cast<double> (best) + 0.5 * (a - c) / (a - 2 * b + c)) * rate / size;
    }
};

/** Frame 1 of Basic Shapes, a third of the way through each, is saw, square, triangle and sine. */
SynthParams sine() { SynthParams p; p.osc (0, syn::osc::position) = 1; p.osc (0, syn::osc::random) = 0; p.osc (0, syn::osc::phase) = 0; return p; }
double hertz (double pitch) { return 440 * std::exp2 ((pitch - 69) / 12); }
}

TEST_CASE ("synth: pitch, octaves, fine tuning and the wheel")
{
    Rig r (sine());
    r.on (69);
    CHECK (r.run (0.8).pitch() == Approx (440).margin (0.1));
    CHECK (r.tone (440) == Approx (0.75 * 0.5).margin (0.01));       // level by the gain every synth of Son has had
    r.p.osc (0, syn::osc::octave) = -1; r.p.osc (0, syn::osc::semi) = 7; r.p.osc (0, syn::osc::fine) = 50; r.p.osc (0, syn::osc::coarse) = 0.5f;
    r.run (0.2);
    CHECK (r.run (0.8).pitch() == Approx (hertz (69 - 12 + 7 + 1)).margin (0.15));
    r.p = sine();
    r.p[syn::bendUp] = 12;
    r.engine.setBend (1);
    r.run (0.3);
    CHECK (r.run (0.8).pitch() == Approx (880).margin (0.2));
}

TEST_CASE ("synth: high notes do not alias, also when synced")
{
    for (int quality : { 0, 1 })
    {
        Rig r;                                                      // a saw
        r.p[syn::quality] = static_cast<float> (quality);
        r.on (100);                                                 // 2637 Hz
        r.run (0.1).run (0.7);
        const double first = r.tone (hertz (100));
        double wrong = 0;
        for (int k = 10; k <= 24; ++k)                              // harmonics above half the sample rate, folded back
        {
            const double folded = std::abs (k * hertz (100) - 48000);
            if (folded < 20000) wrong = std::max (wrong, r.tone (folded));
        }
        CAPTURE (quality, juce::Decibels::gainToDecibels (wrong / first));
        CHECK (wrong / first < 0.002);
    }
}

TEST_CASE ("synth: every warp mode is steady, and does nothing at its start")
{
    Rig plain;
    plain.p.osc (0, syn::osc::random) = 0;
    plain.on (57);
    plain.run (0.2);
    for (int mode = 1; mode < static_cast<int> (warpNames().size()); ++mode)
    {
        INFO (warpNames()[static_cast<std::size_t> (mode)]);
        const auto kind = static_cast<Warp> (mode);
        const bool both = kind == Warp::bendBoth || kind == Warp::asymBoth;
        Rig r;
        r.p.osc (0, syn::osc::random) = 0;
        r.p.osc (0, syn::osc::warpMode) = static_cast<float> (mode);
        r.p.osc (0, syn::osc::warp) = both ? 0.5f : 0.0f;
        r.on (57);
        r.run (0.2);
        if (kind != Warp::mirror && kind != Warp::quantize)          // these two have no neutral place
        {
            float most = 0;
            for (std::size_t i = 0; i < r.left.size(); ++i) most = std::max (most, std::abs (r.left[i] - plain.left[i]));
            CHECK (most < 0.02f);
        }
        for (float w : { 0.3f, 0.7f, 1.0f })
        {
            r.p.osc (0, syn::osc::warp) = w;
            r.p.osc (1, syn::osc::position) = 1;
            r.run (0.1).run (0.2);
            CHECK (r.finite());
            CHECK (r.peak() < 0.6f);
            if (kind != Warp::mirror || w < 1) CHECK (r.rms() > 0.005);
        }
    }
}

TEST_CASE ("synth: every filter stays in bounds and lets something through")
{
    for (int type = 0; type < static_cast<int> (filterNames().size()); ++type)
        for (float reso : { 0.0f, 1.0f })
            for (float fat : { 0.0f, 1.0f })
            {
                INFO (filterNames()[static_cast<std::size_t> (type)] << ", resonance " << reso << ", fat " << fat);
                Rig r;
                r.p[syn::filterOn] = 1;
                r.p[syn::filterType] = static_cast<float> (type);
                r.p[syn::cutoff] = 700; r.p[syn::resonance] = reso; r.p[syn::filterFat] = fat; r.p[syn::filterDrive] = reso * 0.7f;
                r.on (45);
                r.run (0.2);
                CHECK (r.rms() > 0.002);
                float most = r.peak();
                for (float hz : { 20.0f, 20000.0f, 90.0f }) { r.p[syn::cutoff] = hz; r.run (0.05); most = std::max (most, r.peak()); REQUIRE (r.finite()); }
                CHECK (most < 8.0f);
            }
}

TEST_CASE ("synth: low-pass filters fall off as steeply as they say")
{
    const auto drop = [] (SynthFilter type)                         // from an octave to three octaves above the cutoff
    {
        SynthParams p = sine();
        p[syn::filterOn] = 1; p[syn::filterType] = static_cast<float> (type); p[syn::cutoff] = 220; p[syn::resonance] = 0;
        Rig a (p), b (p);
        a.on (69); b.on (93);
        return 20 * std::log10 (a.run (0.1).run (0.4).tone (440) / b.run (0.1).run (0.4).tone (1760)) / 2;
    };
    CHECK (drop (SynthFilter::low6) == Approx (6).margin (1.5));
    CHECK (drop (SynthFilter::low12) == Approx (12).margin (2));
    CHECK (drop (SynthFilter::low24) == Approx (24).margin (3.5));
    CHECK (drop (SynthFilter::mgLow24) == Approx (24).margin (5));
}

TEST_CASE ("synth: a tuned comb rings at the note")
{
    SynthParams p;
    p.osc (0, syn::osc::on) = 0;
    p[syn::noiseOn] = p[syn::noiseFiltered] = p[syn::filterOn] = p[syn::filterTrack] = 1;
    p[syn::noiseLevel] = 0.2f;
    p[syn::filterType] = static_cast<float> (static_cast<int> (SynthFilter::combPlus));
    p[syn::cutoff] = 261.626f; p[syn::resonance] = 1;
    Rig r (p);
    r.on (57);
    r.run (0.5).run (0.8);
    CHECK (r.tone (220) > 10 * r.tone (330));
}

TEST_CASE ("synth: unison widens without getting louder")
{
    Rig one, seven;
    seven.p.osc (0, syn::osc::unison) = 6; seven.p.osc (0, syn::osc::detune) = 0.5f;
    one.on (45); seven.on (45);
    one.run (1); seven.run (1);
    CHECK (seven.rms() == Approx (one.rms()).epsilon (0.35));
    float difference = 0;
    for (std::size_t i = 0; i < seven.left.size(); ++i) difference = std::max (difference, std::abs (seven.left[i] - seven.right[i]));
    CHECK (difference > 0.1f);
    CHECK (one.left == one.right);
    SynthParams p = sine();
    p.osc (0, syn::osc::unison) = 1; p.osc (0, syn::osc::detune) = 0; p.osc (0, syn::osc::stack) = 1; p.osc (0, syn::osc::width) = 0;
    Rig octave (p);
    octave.on (57);
    octave.run (0.6);
    CHECK (octave.tone (220) == Approx (octave.tone (440)).epsilon (0.05));
}

TEST_CASE ("synth: the matrix moves controls")
{
    SynthParams p = sine();
    SECTION ("a macro sweeps a level, a wheel scales it")
    {
        p.osc (0, syn::osc::level) = 0;
        REQUIRE (p.connect (ModSource::macro1, syn::oscAt (0, syn::osc::level), 0.5f));
        p.matrix[0].scaledBy = ModSource::wheel;
        p[syn::macros] = 1;
        Rig r (p);
        r.on (69);
        CHECK (r.run (0.2).peak() < 1e-4f);
        r.engine.setWheel (1);
        r.run (0.2);
        CHECK (r.run (0.4).tone (440) == Approx (0.25).margin (0.01));
    }
    SECTION ("an octave of vibrato by a drawn LFO")
    {
        p.connect (ModSource::lfo1, syn::tune, 0.25f);              // a quarter of 48 semitones
        p.lfo (0, syn::lfo::mode) = 1;                              // once, then it stays at the end
        p.lfo (0, syn::lfo::sync) = 0; p.lfo (0, syn::lfo::rate) = 20;
        p.shapes.write()[0] = rampShape();
        Rig r (p);
        r.on (69);
        r.run (0.2);
        CHECK (r.run (0.8).pitch() == Approx (880).margin (0.3));
    }
    SECTION ("an envelope moves the time of another")
    {
        p.connect (ModSource::macro1, syn::envAt (0, syn::env::release), 1);
        Rig r (p);
        r.on (69); r.run (0.1); r.off(); r.run (0.1);
        CHECK (r.engine.activeVoices() == 0);
        r.p[syn::macros] = 1;
        r.on (69); r.run (0.1); r.off(); r.run (0.3);
        CHECK (r.engine.activeVoices() == 1);
    }
    SECTION ("an effect")
    {
        const auto& l = fxLayout (Fx::equalizer);
        p[l.on()] = 1; p[l.mix()] = 0;
        p.connect (ModSource::env2, l.mix(), 1);
        p.env (1, syn::env::sustain) = 1;
        Rig r (p);
        r.on (69); r.run (0.2);
        CHECK (r.engine.monitor.values[static_cast<std::size_t> (l.mix())].load() == Approx (1).margin (0.01));
    }
    SECTION ("full, and emptied again")
    {
        for (int i = 0; i < kModSlots; ++i) CHECK (p.connect (ModSource::lfo1, syn::oscAt (0, syn::osc::pan) + 0 * i, 0.1f));
        CHECK (std::count_if (p.matrix.begin(), p.matrix.end(), [] (auto& m) { return m.active(); }) == 1);
        p.disconnect (0);
        CHECK (p == sine());
    }
}

TEST_CASE ("synth: LFO rates, delay and song position")
{
    SynthParams p = sine();
    p.connect (ModSource::lfo1, syn::oscAt (0, syn::osc::level), -1);
    Rig r (p);
    r.play.bpm = 120; r.play.playing = true; r.play.ticks = 0;
    r.on (69);
    r.run (0.02);
    CHECK (r.engine.monitor.lfoPhase[0].load() < 0.05f);
    r.play.ticks = 240;                                             // a quarter of the way through a beat
    r.run (0.02);
    CHECK (r.engine.monitor.lfoPhase[0].load() == Approx (0.25).margin (0.03));
    r.p.lfo (0, syn::lfo::mode) = 0;
    r.p.lfo (0, syn::lfo::delay) = 0.2f;
    r.on (69, 1, 2);
    r.run (0.15);
    CHECK (r.engine.monitor.lfoPhase[0].load() == 0.0f);
    r.run (0.3);                                                    // a beat takes half a second
    CHECK (r.engine.monitor.lfoPhase[0].load() == Approx (0.5).margin (0.03));
    for (int kind = 1; kind < 5; ++kind)
    {
        r.p.lfo (0, syn::lfo::kind) = static_cast<float> (kind);
        float low = 1, high = 0;
        for (int i = 0; i < 300; ++i) { r.run (0.02); const float v = r.engine.monitor.lfoValue[0].load(); REQUIRE (v >= 0); REQUIRE (v <= 1); low = std::min (low, v); high = std::max (high, v); }
        CAPTURE (kind);
        CHECK (high - low > 0.5f);
    }
}

TEST_CASE ("synth: mono, legato, voices and glide")
{
    SynthParams p = sine();
    p[syn::mono] = 1; p[syn::legato] = 1;
    Rig r (p);
    r.on (57, 1, 1); r.run (0.1);
    r.on (69, 1, 2); r.run (0.05);
    CHECK (r.engine.activeVoices() == 1);
    CHECK (r.run (0.7).pitch() == Approx (440).margin (0.2));
    r.off (2); r.run (0.05);                                        // back to the key still held
    CHECK (r.run (0.7).pitch() == Approx (220).margin (0.2));
    r.off (1); r.run (0.3);
    CHECK (r.engine.activeVoices() == 0);

    r.p[syn::mono] = 0; r.p[syn::poly] = 2;                          // three voices
    for (std::uint32_t i = 0; i < 6; ++i) r.on (60 + static_cast<int> (i), 1, 10 + i);
    r.run (0.1);
    CHECK (r.engine.activeVoices() == 3);
    r.engine.releaseAll(); r.run (0.1);
    CHECK (r.engine.activeVoices() == 0);

    r.p[syn::glide] = 1; r.p[syn::glideAlways] = 1;
    r.on (45, 1, 30); r.run (1.1); r.off (30); r.run (0.1);
    r.on (57, 1, 31); r.run (0.5);
    CHECK (r.engine.monitor.note.load() * 127 == Approx (51).margin (0.3));
}

TEST_CASE ("synth: a one-shot noise ends, direct outs miss the filter")
{
    SynthParams p;
    p.osc (0, syn::osc::on) = 0;
    p[syn::noiseOn] = p[syn::noiseOneShot] = 1; p[syn::noiseRandom] = 0; p[syn::noisePitch] = 24;     // two seconds in half a second
    Rig r (p);
    r.on (60);
    CHECK (r.run (0.3).peak() > 0.01f);
    r.run (0.4);
    CHECK (r.run (0.2).peak() == 0.0f);

    p = {};
    p.osc (0, syn::osc::on) = 0;
    p[syn::subOn] = 1; p[syn::filterOn] = 1; p[syn::filterMix] = 1; p[syn::cutoff] = 20;
    p[syn::subFiltered] = 1;
    Rig filtered (p);
    p[syn::subDirect] = 1;
    Rig direct (p);
    filtered.on (69); direct.on (69);
    CHECK (filtered.run (0.1).run (0.3).tone (440) < 0.01);
    CHECK (direct.run (0.1).run (0.3).tone (440) > 0.3);
}

TEST_CASE ("synth: effects ring on after the note and then rest")
{
    SynthParams p;
    p[fxLayout (Fx::delay).on()] = 1;
    Rig r (p);
    r.on (60); r.run (0.1); r.off();
    r.run (0.2);
    CHECK (r.engine.activeVoices() == 0);
    CHECK (r.run (1).peak() > 0.001f);
    r.run (40);
    std::array<float, 64> l {}, x {};
    CHECK_FALSE (r.engine.render (r.p, r.tables, r.fx, r.play, false, l.data(), x.data(), 64));
}

TEST_CASE ("synth: each effect alone, in any order, switched on and off without a jump")
{
    const auto jump = [] (const std::vector<float>& x) { float m = 0; for (std::size_t i = 1; i < x.size(); ++i) m = std::max (m, std::abs (x[i] - x[i - 1])); return m; };
    for (int i = 0; i < kNumFx; ++i)
    {
        INFO (kFxNames[static_cast<std::size_t> (i)]);
        SynthParams p = sine();
        Rig r (p);
        const int on = fxLayout (static_cast<Fx> (i)).on();
        r.on (45);
        r.run (0.2).run (0.2);
        const float before = jump (r.left);
        std::reverse (r.p.fxOrder.begin(), r.p.fxOrder.end());
        r.p[on] = 1; r.refresh(); r.run (0.3);
        CHECK (r.finite());
        CHECK (r.peak() < 1.5f);
        CHECK (jump (r.left) < before * 6 + 0.01f);
        r.p[on] = 0; r.run (0.3); r.run (0.1);
        CHECK (jump (r.left) == Approx (before).epsilon (0.05));
    }
}

TEST_CASE ("synth: every preset sounds, stays below full scale and ends")
{
    for (auto& preset : synthPresets())
    {
        INFO (preset.name);
        Rig r (preset.make());
        r.play.bpm = 128;
        r.engine.setWheel (0.5f);
        float most = 0;
        for (std::uint32_t i = 0; i < 3; ++i) r.on (48 + static_cast<int> (i) * 4, 0.9f, i + 1);
        for (int i = 0; i < 4; ++i) { r.run (0.5); REQUIRE (r.finite()); most = std::max (most, r.peak()); }
        CAPTURE (most);
        CHECK (most > 0.05f);
        CHECK (most < 1.6f);                                        // three notes at once, before the channel's fader
        for (std::uint32_t i = 0; i < 3; ++i) r.off (i + 1);
        r.run (12);
        CHECK (r.engine.activeVoices() == 0);
    }
}

TEST_CASE ("synth: every built-in table and noise is sound")
{
    for (auto& [name, group] : wavetableNames())
    {
        INFO (name);
        const auto cycles = builtInCycles (name);
        REQUIRE (cycles.size() % Wavetable::size == 0);
        REQUIRE (! cycles.empty());
        for (std::size_t f = 0; f < cycles.size(); f += Wavetable::size)
        {
            float peak = 0;
            for (std::size_t i = 0; i < Wavetable::size; ++i) { REQUIRE (std::isfinite (cycles[f + i])); peak = std::max (peak, std::abs (cycles[f + i])); }
            CHECK (peak > 0.05f);
            CHECK (peak < 1.35f);
        }
    }
    for (auto& [name, group] : noiseNames())
    {
        INFO (name);
        const auto n = builtInNoise (name);
        float peak = 0;
        for (float v : n->left) { REQUIRE (std::isfinite (v)); peak = std::max (peak, std::abs (v)); }
        CHECK (peak > 0.2f);
        CHECK (peak <= 1.01f);
    }
}

TEST_CASE ("synth: wavetables from formulas, recordings and text")
{
    std::vector<float> c;
    REQUIRE (cyclesFromFormula ("sin(w*2*pi) * (1 - y)", 4, c).empty());
    REQUIRE (c.size() == 4u * Wavetable::size);
    CHECK (c[512] == Approx (1).margin (0.01));
    for (auto* bad : { "", "sin(", "2 +", "foo(x)", "x x", ")", "1..2" }) { INFO (bad); CHECK_FALSE (cyclesFromFormula (bad, 1, c).empty()); }
    REQUIRE (cyclesFromFormula (std::string (5000, '('), 1, c) != "");
    REQUIRE (cyclesFromFormula ("1/0 + x", 1, c).empty());
    CHECK (std::all_of (c.begin(), c.end(), [] (float v) { return std::isfinite (v); }));

    REQUIRE (cyclesFromFormula ("x", 3, c).empty());
    const auto back = unpackCycles (packCycles (c));
    REQUIRE (back.size() == c.size());
    for (std::size_t i = 0; i < c.size(); i += 97) CHECK (back[i] == Approx (c[i]).margin (1e-4));
    CHECK (unpackCycles ("not base64!").empty());
    CHECK (unpackCycles ("").empty());

    std::vector<float> tone (48000);
    for (std::size_t i = 0; i < tone.size(); ++i) tone[i] = static_cast<float> (std::sin (2 * std::numbers::pi * static_cast<double> (i) / 300.0));
    const auto cut = cyclesFromAudio (tone);
    REQUIRE (cut.size() >= 4u * Wavetable::size);
    Rig r (sine());
    r.p.waves[0].data = packCycles (cut);
    r.p.osc (0, syn::osc::position) = 0.5f;
    r.refresh();
    r.on (69);
    CHECK (r.run (0.8).pitch() == Approx (440).margin (0.2));
}

TEST_CASE ("synth: a preset file keeps everything")
{
    SynthParams p = synthPresets()[4].make();
    std::vector<float> c;
    REQUIRE (cyclesFromFormula ("x*y", 5, c).empty());
    p.waves[1] = { "Mine", packCycles (c) };
    p.noise = noiseNames()[3].first;
    p.shapes.write()[3].points = { { 0, 0.2f, 0.5f }, { 0.3f, 1, 0 }, { 1, 0, 0 } };
    p.matrix[7] = { ModSource::random, ModSource::wheel, syn::resonance, true, 0.25f };
    p[syn::amounts + 7] = -0.5f;
    std::swap (p.fxOrder[0], p.fxOrder[7]);
    p.macroNames[2] = "HEAT";
    const auto file = juce::File::createTempFile (".sonsynth");
    REQUIRE (projectFile::saveSynth (p, file).wasOk());
    SynthParams q;
    REQUIRE (projectFile::loadSynth (file, q).wasOk());
    CHECK (q == p);
    file.replaceWithText (R"({"format":"son-synth","schemaVersion":13,"synth":{"engine":2,"cutoffHz":1e9,"oscAUnison":-5,"fxOrder":"reverb reverb nothing","matrix":[{"number":0,"source":"lfo1","target":"oscAOn"},{"number":99,"source":"what","target":"tune"}],"shapes":[{"number":0,"points":[]}]}})");
    REQUIRE (projectFile::loadSynth (file, q).wasOk());
    CHECK (q[syn::cutoff] == 20000);
    CHECK (q.osc (0, syn::osc::unison) == 0);
    CHECK (q.fxOrder[0] == Fx::reverb);
    CHECK (std::all_of (q.matrix.begin(), q.matrix.end(), [] (auto& m) { return ! m.active(); }));
    CHECK (*q.shapes == defaultShapes());
    file.replaceWithText ("{}");
    CHECK (projectFile::loadSynth (file, q).failed());
    file.deleteFile();
}

TEST_CASE ("synth: projects from before version 13 keep their sound and their automation")
{
    // What version 12 wrote: a synth with a few settings, and three curves.
    const juce::String old = R"({"format":"son-project","schemaVersion":12,"name":"Old","bpm":120,"nextId":100,
        "channels":[{"id":1,"name":"S","type":"synth","synth":{"wave1":"square","wave2":"sine","oscMix":0.25,"osc2Semitones":-12.0,"osc2Cents":5.0,"cutoffHz":800.0,"resonance":0.4,"filterEnvOctaves":3.0,"lfoHz":2.0,"lfoDepth":0.5,"ampEnv":{"attack":0.1,"decay":0.2,"sustain":0.5,"release":0.3}}}],
        "patterns":[{"id":2,"name":"P","stepCount":16,"parts":[]}],"tracks":[{"id":3,"name":"T"}],
        "clips":[{"id":4,"track":3,"start":0,"length":960,"automation":{"target":1,"param":"oscMix","points":[{"at":0,"value":0.75}]}},
                 {"id":5,"track":3,"start":960,"length":960,"automation":{"target":1,"param":"cutoffHz","points":[{"at":0,"value":0.5}]}},
                 {"id":6,"track":3,"start":1920,"length":960,"automation":{"target":1,"param":"filterEnvOctaves","points":[{"at":0,"value":1.0}]}}]})";
    Project p;
    const auto r = projectFile::fromJson (old, p);
    INFO (r.getErrorMessage());
    REQUIRE (r.wasOk());
    ClassicSynth c;
    c.wave1 = 3; c.wave2 = 0; c.oscMix = 0.25f; c.osc2Semitones = -12; c.osc2Cents = 5; c.cutoffHz = 800; c.resonance = 0.4f; c.filterEnvOctaves = 3; c.lfoHz = 2; c.lfoDepth = 0.5f; c.amp = { 0.1f, 0.2f, 0.5f, 0.3f };
    CHECK (p.channels[0]->synth == c.upgrade());
    REQUIRE (p.clips->size() == 3);
    const auto& clips = *p.clips;
    CHECK (clips[0].automation->target.param == "macro1");
    CHECK (clips[0].automation->points[0].value == Approx (0.75));
    CHECK (clips[1].automation->target.param == "cutoffHz");
    CHECK (clips[2].automation->target.param == "amount3");
    // The top of the old range was six octaves.
    const auto info = findTarget (p, clips[2].automation->target);
    REQUIRE (info);
    const float amount = ParamScale (info->range).value (clips[2].automation->points[0].value);
    CHECK (amount * std::log2 (1000.0f) == Approx (6).margin (0.05));
    Project again;
    REQUIRE (projectFile::fromJson (projectFile::toJson (p), again).wasOk());
    CHECK (again == p);
}

TEST_CASE ("synth: no preset uses the heap on the audio thread")
{
    for (auto& preset : synthPresets())
    {
        INFO (preset.name);
        Project p;
        const auto id = addChannel (p, ChannelType::synth, "S");
        p.editChannel (id)->synth = preset.make();
        const auto pattern = addPattern (p);
        auto* part = p.editPart (pattern, id);
        part->usesNotes = true;
        for (int i = 0; i < 8; ++i) part->notes.push_back ({ i * 200, 300, 40 + i * 5 });
        PlanBuilder builder;
        Engine e;
        e.setSampleRate (48000);
        e.publish (builder.build (p, pattern, {}));
        e.send ({ EngineCommand::Type::play });
        std::vector<float> l (128), r (128);
        float* out[] { l.data(), r.data() };
        float peak = 0;
        int calls = 0;
        for (int i = 0; i < 400; ++i)
        {
            const int before = heapCalls;
            e.process (out, 2, 128);
            calls += heapCalls - before;
            for (float v : l) peak = std::max (peak, std::abs (v));
        }
        CHECK (calls == 0);
        CHECK (peak > 0.01f);
    }
}

// ---- Osc C ----------------------------------------------------------------------------------------

namespace
{
SamplePtr sampleOf (std::size_t length, double rate, const std::function<double (double)>& f)
{
    auto d = std::make_shared<SampleData>();
    d->sampleRate = rate;
    for (std::size_t i = 0; i < length; ++i) d->left.push_back (static_cast<float> (f (static_cast<double> (i))));
    d->right = d->left;
    findPeaks (*d);
    return d;
}
SamplePtr sineSample (double hz, double seconds, double rate = 44100) { return sampleOf (static_cast<std::size_t> (seconds * rate), rate, [=] (double i) { return 0.5 * std::sin (2 * std::numbers::pi * hz * i / rate); }); }
/** Only osc C, playing this. */
Rig playing (SamplePtr sample, const std::function<void (SynthParams&)>& change = {})
{
    SynthParams p;
    p.osc (0, syn::osc::on) = 0;
    p.osc (2, syn::osc::on) = 1;
    p[syn::smpAt (syn::smp::mode)] = 1;
    if (change) change (p);
    return Rig (p, 48000, std::move (sample));
}
float& smp (SynthParams& p, int k) { return p[syn::smpAt (k)]; }
float biggestStep (const std::vector<float>& x) { float m = 0; for (std::size_t i = 1; i < x.size(); ++i) m = std::max (m, std::abs (x[i] - x[i - 1])); return m; }
}

TEST_CASE ("synth: osc C plays a sample at the pitch of the key")
{
    const auto sine = sineSample (440, 4);
    for (auto [key, hz] : { std::pair { 69, 440.0 }, { 81, 880.0 }, { 57, 220.0 }, { 76, 659.255 } })
    {
        INFO (key);
        auto r = playing (sine, [] (auto& p) { smp (p, syn::smp::root) = 69; });
        r.on (key);
        CHECK (r.run (0.75).pitch() == Approx (hz).epsilon (0.0005));
    }
    auto fixed = playing (sine, [] (auto& p) { smp (p, syn::smp::track) = 0; p.osc (2, syn::osc::semi) = 7; });
    fixed.on (30);
    CHECK (fixed.run (0.75).pitch() == Approx (440 * std::exp2 (7 / 12.0)).epsilon (0.0005));
    // As a wavetable it is an oscillator like the others.
    auto wave = playing (sine, [] (auto& p) { smp (p, syn::smp::mode) = 0; });
    wave.on (69);
    CHECK (wave.run (0.75).pitch() == Approx (440).epsilon (0.0005));
    auto none = playing (nullptr);
    none.on (60);
    CHECK (none.run (0.2).peak() == 0);
}

TEST_CASE ("synth: the sample of osc C starts, ends, loops and turns round where it is told")
{
    // Louder and louder, so its level tells where it is.
    const auto ramp = sampleOf (48000, 48000, [] (double i) { return i / 48000.0; });
    const auto level = [] (const std::unique_ptr<Rig>& r, double at) { return r->left[static_cast<std::size_t> (at * r->rate)]; };
    const auto rig = [&] (const std::function<void (SynthParams&)>& f) { auto r = std::unique_ptr<Rig> (new Rig (playing (ramp, [&] (auto& p) { p.osc (2, syn::osc::level) = 1; f (p); }))); r->on (60); r->run (2.5); return r; };
    const auto plain = rig ([] (auto&) {});
    const float scale = level (plain, 0.5) / 0.5f;
    REQUIRE (scale > 0.1f);
    CHECK (level (plain, 0.9) / scale == Approx (0.9).margin (0.01));
    CHECK (level (plain, 1.1) == 0);
    CHECK (biggestStep (plain->left) < 0.03f);              // fades at the end

    const auto part = rig ([] (auto& p) { smp (p, syn::smp::start) = 0.25f; smp (p, syn::smp::end) = 0.5f; });
    CHECK (level (part, 0.1) / scale == Approx (0.35).margin (0.01));
    CHECK (level (part, 0.3) == 0);

    const auto back = rig ([] (auto& p) { smp (p, syn::smp::reverse) = 1; });
    CHECK (level (back, 0.3) / scale == Approx (0.7).margin (0.01));

    const auto loop = [] (auto& p) { smp (p, syn::smp::loopStart) = 0.5f; smp (p, syn::smp::loopEnd) = 0.7f; };
    const auto round = rig ([&] (auto& p) { loop (p); smp (p, syn::smp::loop) = 1; });
    CHECK (level (round, 0.6) / scale == Approx (0.6).margin (0.01));
    CHECK (level (round, 0.75) / scale == Approx (0.55).margin (0.01));
    CHECK (level (round, 2.35) / scale == Approx (0.55).margin (0.01));
    const auto turning = rig ([&] (auto& p) { loop (p); smp (p, syn::smp::loop) = 2; });
    CHECK (level (turning, 0.75) / scale == Approx (0.65).margin (0.01));
    CHECK (level (turning, 0.95) / scale == Approx (0.55).margin (0.01));
    CHECK (biggestStep (turning->left) < 0.01f);
    const auto mirrored = rig ([&] (auto& p) { loop (p); smp (p, syn::smp::loop) = 1; smp (p, syn::smp::reverse) = 1; });
    CHECK (level (mirrored, 0.45) / scale == Approx (0.55).margin (0.01));
    CHECK (level (mirrored, 0.55) / scale == Approx (0.65).margin (0.01));
    // The crossfade spreads the jump at the end of the loop.
    const auto faded = rig ([&] (auto& p) { loop (p); smp (p, syn::smp::loop) = 1; smp (p, syn::smp::fade) = 0.5f; });
    CHECK (biggestStep (round->left) > 0.05f);
    CHECK (biggestStep (faded->left) < 0.02f);
}

TEST_CASE ("synth: osc C stays clean and bounded with any settings")
{
    const auto sine = sineSample (440, 1);
    // A loop of whole cycles goes on as a clean sine after the file has ended.
    auto r = playing (sine, [] (auto& p) { smp (p, syn::smp::root) = 69; smp (p, syn::smp::loop) = 1; });
    r.on (69);
    r.run (3);
    r.run (0.75);
    CHECK (r.pitch() == Approx (440).epsilon (0.0005));
    CHECK (r.tone (440) > 0.98 * std::sqrt (2.0) * r.rms());

    juce::Random random (7);
    for (int i = 0; i < 300; ++i)
    {
        INFO (i);
        auto x = playing (i % 7 == 0 ? sineSample (3000, 0.0005) : sine, [&] (SynthParams& p)
        {
            for (int k = 0; k < syn::smp::count; ++k) if (k != syn::smp::mode) { const auto& info = synthTable()[static_cast<std::size_t> (syn::smpAt (k))].info; smp (p, k) = info.low + (info.high - info.low) * (random.nextInt (4) == 0 ? static_cast<float> (random.nextInt (2)) : random.nextFloat()); }
            for (int k : { static_cast<int> (syn::osc::coarse), static_cast<int> (syn::osc::unison), static_cast<int> (syn::osc::detune), static_cast<int> (syn::osc::blend) }) { const auto& info = synthTable()[static_cast<std::size_t> (syn::oscAt (2, k))].info; p.osc (2, k) = info.low + (info.high - info.low) * random.nextFloat(); }
        });
        x.on (20 + random.nextInt (90));
        x.run (0.05);
        // It may all change under a note.
        smp (x.p, syn::smp::start) = random.nextFloat(); smp (x.p, syn::smp::end) = random.nextFloat(); smp (x.p, syn::smp::loop) = static_cast<float> (random.nextInt (3)); smp (x.p, syn::smp::reverse) = static_cast<float> (random.nextInt (2));
        x.run (0.05);
        CHECK (x.finite());
        CHECK (x.peak() < 4);
    }
    // Starting over in the middle of a note does not click.
    auto mono = playing (sine, [] (auto& p) { p[syn::mono] = 1; smp (p, syn::smp::root) = 69; smp (p, syn::smp::track) = 0; });
    mono.on (69, 1, 1);
    mono.run (0.1003);
    const float usual = biggestStep (mono.left), last = mono.left.back();
    mono.on (70, 1, 2);
    mono.run (0.05);
    CHECK (std::max (biggestStep (mono.left), std::abs (mono.left.front() - last)) < usual * 2);
}

TEST_CASE ("synth: warps listen to either of the other oscillators")
{
    const auto rig = [] (int partner, float amount, Warp mode = Warp::fmOsc)
    {
        SynthParams p;
        p.osc (0, syn::osc::position) = 1;
        p.osc (0, syn::osc::warpMode) = static_cast<float> (mode);
        p.osc (0, syn::osc::partner) = static_cast<float> (partner);
        p.osc (0, syn::osc::warp) = amount;
        p.osc (2, syn::osc::on) = 1;
        p.osc (2, syn::osc::level) = 0;                     // heard only through the warp
        p[syn::smpAt (syn::smp::mode)] = 1;
        auto r = std::make_unique<Rig> (p, 48000, sineSample (100, 3));
        r->on (69);
        r->run (0.2);
        r->run (1);
        return r;
    };
    // B is off but still turns, as it did when it was the only one.
    CHECK (rig (1, 0.5f)->tone (540) > 10 * rig (1, 0)->tone (540));
    CHECK (rig (1, 1, Warp::rmOsc)->tone (440) < 0.1 * rig (1, 0)->tone (440));
    CHECK (rig (0, 0.5f)->tone (540) < 0.1 * rig (1, 0.5f)->tone (540));

    SynthParams circle;
    for (int o = 0; o < 3; ++o) { circle.osc (o, syn::osc::on) = 1; circle.osc (o, syn::osc::warpMode) = static_cast<float> (Warp::fmOsc); circle.osc (o, syn::osc::warp) = 0.7f; circle.osc (o, syn::osc::partner) = o == 0 ? 0.0f : 1.0f; }
    circle.osc (2, syn::osc::partner) = 0;                  // A hears B, B hears C, C hears A
    Rig r (circle);
    r.on (50);
    r.run (0.5);
    CHECK (r.finite());
    CHECK (r.peak() > 0.05f);
    CHECK (r.peak() < 4);
}

TEST_CASE ("synth: a project takes the sample of osc C along")
{
    const auto root = juce::File::createTempFile ("son-osc-c");
    REQUIRE (root.createDirectory());
    const auto sound = root.getChildFile ("Elsewhere/Choir.wav");
    REQUIRE (sound.create());
    {
        std::unique_ptr<juce::OutputStream> out = std::make_unique<juce::FileOutputStream> (sound);
        juce::WavAudioFormat wav;
        const auto writer = wav.createWriterFor (out, juce::AudioFormatWriterOptions {}.withSampleRate (48000).withNumChannels (1).withBitsPerSample (24));
        REQUIRE (writer != nullptr);
        juce::AudioBuffer<float> audio (1, 48000);
        for (int i = 0; i < 48000; ++i) audio.setSample (0, i, 0.5f * std::sin (static_cast<float> (i) * 0.05f));
        writer->writeFromAudioSampleBuffer (audio, 0, 48000);
    }
    Project p = makeDefaultProject();
    const auto id = addChannel (p, ChannelType::synth, "S");
    auto& s = p.editChannel (id)->synth;
    s.sample = sound.getFullPathName().toStdString();
    s.osc (0, syn::osc::on) = 0;
    s.osc (2, syn::osc::on) = s[syn::smpAt (syn::smp::mode)] = 1;
    s.waves[2] = { "Mine", packCycles (std::vector<float> (Wavetable::size, 0.25f)) };
    const auto file = root.getChildFile ("Song/Song.sonproj");
    REQUIRE (projectFile::save (p, file).wasOk());
    REQUIRE (sound.deleteFile());
    REQUIRE (root.getChildFile ("Song").moveFileTo (root.getChildFile ("Moved")));
    Project loaded;
    REQUIRE (projectFile::load (root.getChildFile ("Moved/Song.sonproj"), loaded).wasOk());
    const auto& back = loaded.findChannel (id)->synth;
    CHECK (juce::File (juce::String (back.sample)) == root.getChildFile ("Moved/Audio/Choir.wav"));
    CHECK (juce::File (juce::String (back.sample)).existsAsFile());
    CHECK (back.waves[2] == s.waves[2]);
    CHECK (back.values == s.values);

    // And it is heard, without the heap.
    SampleLibrary library;
    const auto pattern = addPattern (loaded);
    auto* part = loaded.editPart (pattern, id);
    part->usesNotes = true;
    part->notes = { { 0, 1000, 60 } };
    PlanBuilder builder;
    Engine e;
    e.setSampleRate (48000);
    std::vector<float> l (128), r (128);
    float* out[] { l.data(), r.data() };
    const auto play = [&] { float peak = 0; int calls = 0; for (int i = 0; i < 50; ++i) { const int before = heapCalls; e.process (out, 2, 128); calls += heapCalls - before; for (float v : l) peak = std::max (peak, std::abs (v)); } CHECK (calls == 0); return peak; };
    e.publish (builder.build (loaded, pattern, [] (const std::string&) { return SamplePtr(); }));       // still loading
    e.send ({ EngineCommand::Type::play });
    CHECK (play() < 1.0e-4f);
    e.publish (builder.build (loaded, pattern, [&] (const std::string& x) { return library.load (x); }));
    CHECK (play() > 0.02f);
    root.deleteRecursively();
}
