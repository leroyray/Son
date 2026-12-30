#include "Export/OfflineRenderer.h"
#include "Instruments/DrumKit.h"
#include "Mixer/MixerOps.h"
#include "RealtimeBench.h"
#include <atomic>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cstdlib>
#include <new>
#include <thread>

using namespace son;

// Counts heap use on the current thread, to prove the audio callback makes none.
extern thread_local int heapCalls;
thread_local int heapCalls = 0;
#if ! defined(__SANITIZE_ADDRESS__)
void* operator new (std::size_t n) { ++heapCalls; if (auto* p = std::malloc (n)) return p; throw std::bad_alloc(); }
void operator delete (void* p) noexcept { ++heapCalls; std::free (p); }
void operator delete (void* p, std::size_t) noexcept { ++heapCalls; std::free (p); }
#endif

namespace
{
/** A one-sample impulse, so output positions show exactly when notes start. */
SamplePtr impulse()
{
    auto s = std::make_shared<SampleData>();
    s->sampleRate = 48000;
    s->left = s->right = { 1.0f, 0.0f, 0.0f, 0.0f };
    return s;
}
SampleLookup impulses() { return [p = impulse()] (const std::string&) { return p; }; }
SampleLookup drums()
{
    static const auto kit = [] { std::map<std::string, SamplePtr> m; for (auto* n : kDrumNames) m[std::string ("builtin:") + n] = makeDrum (n); return m; }();
    return [] (const std::string& s) { return kit.at (s); };
}

struct Fixture
{
    Project project;
    Id pattern = 0, channel = 0;
    explicit Fixture (double bpm = 120.0, ChannelType type = ChannelType::sampler)
    {
        project.bpm = bpm;
        project.editMaster().volume = 1.0f;
        channel = addChannel (project, type, "Test", "builtin:kick");
        auto* c = project.editChannel (channel);
        c->volume = 1.0f;
        c->sampler.env.attack = 0.0f;
        c->sampler.envOn = true;
        pattern = addPattern (project);
    }
    ChannelPart& part() { return *project.editPart (pattern, channel); }
};

std::vector<std::int64_t> onsets (const std::vector<float>& x, float threshold = 0.3f)
{
    std::vector<std::int64_t> result;
    for (std::size_t i = 0; i < x.size(); ++i) if (std::abs (x[i]) > threshold) result.push_back (static_cast<std::int64_t> (i));
    return result;
}

std::vector<float> run (Engine& e, int samples, int block = 128)
{
    std::vector<float> l (static_cast<std::size_t> (samples)), r (l);
    for (int at = 0; at < samples; at += block)
    {
        float* out[] { l.data() + at, r.data() + at };
        e.process (out, 2, std::min (block, samples - at));
    }
    return l;
}
}

TEST_CASE ("steps land on the exact sample at any block size")
{
    for (double bpm : { 120.0, 97.3, 174.0 })
    {
        Fixture f (bpm);
        for (auto& s : f.part().steps) { s.on = true; s.velocity = 1.0f; }
        std::vector<std::int64_t> expected;
        for (int i = 0; i < 32; ++i)
            expected.push_back (static_cast<std::int64_t> (std::ceil (i * 240 / ticksPerSample (bpm, 48000) - 1e-6)));
        for (int block : { 1, 37, 128, 512, 2048 })
        {
            const auto audio = renderPattern (f.project, f.pattern, impulses(), { 48000, 2, 0.1, block });
            CHECK (onsets (audio.left) == expected);
        }
    }
}

TEST_CASE ("live looping does not drift")
{
    Fixture f (133.7);
    f.part().steps[0] = { true, 1.0f, 1.0f, 0 };
    PlanBuilder builder;
    Engine e;
    e.setSampleRate (44100);
    e.publish (builder.build (f.project, f.pattern, impulses()));
    e.send ({ EngineCommand::Type::play });
    const auto hits = onsets (run (e, 44100 * 60));
    const double loop = 3840 / ticksPerSample (133.7, 44100);
    REQUIRE (hits.size() > 30);
    for (std::size_t i = 0; i < hits.size(); ++i)
        CHECK (std::abs (static_cast<double> (hits[i]) - loop * static_cast<double> (i)) <= 1.01);
}

TEST_CASE ("swing delays every second step")
{
    Fixture f;
    f.project.swing = 1.0f;
    f.part().steps[0].on = f.part().steps[1].on = f.part().steps[2].on = true;
    f.part().steps[0].velocity = f.part().steps[1].velocity = f.part().steps[2].velocity = 1.0f;
    const auto audio = renderPattern (f.project, f.pattern, impulses(), { 48000, 1, 0.1, 128 });
    CHECK (onsets (audio.left) == std::vector<std::int64_t> { 0, 9000, 12000 });
}

TEST_CASE ("mute, solo, muted notes and zero probability are silent")
{
    Fixture f;
    f.part().steps[0].on = true;
    const auto peak = [&] { return renderPattern (f.project, f.pattern, impulses(), {}).peak(); };
    CHECK (peak() > 0.5f);
    f.project.editChannel (f.channel)->mute = true;
    CHECK (peak() == 0.0f);
    f.project.editChannel (f.channel)->mute = false;
    const auto other = addChannel (f.project, ChannelType::synth, "Other");
    f.project.editChannel (other)->solo = true;
    CHECK (peak() == 0.0f);
    f.project.editChannel (other)->solo = false;
    f.part().steps[0].probability = 0.0f;
    CHECK (peak() == 0.0f);
    f.part().steps[0].probability = 1.0f;
    convertStepsToNotes (f.part(), 16);
    CHECK (peak() > 0.5f);
    f.part().notes[0].muted = true;
    CHECK (peak() == 0.0f);
}

TEST_CASE ("step probability matches its setting")
{
    Fixture f (300);
    for (auto& s : f.part().steps) s = { true, 1.0f, 0.25f, 0 };
    const auto audio = renderPattern (f.project, f.pattern, impulses(), { 48000, 60, 0.1, 512 });
    CHECK (static_cast<double> (onsets (audio.left).size()) / 960.0 == Catch::Approx (0.25).margin (0.05));
}

TEST_CASE ("synth plays the right pitch and stops when the note ends")
{
    Fixture f (120, ChannelType::synth);
    auto& s = f.project.editChannel (f.channel)->synth;
    s.osc (0, syn::osc::position) = 1;                          // the sine of the basic shapes
    f.part().usesNotes = true;
    f.part().notes = { { 0, 1920, 69, 1.0f } };                 // A4 for one second
    const auto audio = renderPattern (f.project, f.pattern, {}, { 48000, 1, 1.0, 256 });
    int crossings = 0;
    for (std::size_t i = 4800; i < 43200; ++i) crossings += audio.left[i - 1] < 0 && audio.left[i] >= 0 ? 1 : 0;
    CHECK (crossings / 0.8 == Catch::Approx (440).margin (2.0));
    float late = 0;
    for (std::size_t i = 62400; i < audio.left.size(); ++i) late = std::max (late, std::abs (audio.left[i]));
    CHECK (late < 1.0e-3f);
}

TEST_CASE ("no stuck notes after stop, seek, loop or edits")
{
    Fixture f (120, ChannelType::synth);
    f.part().usesNotes = true;
    f.part().notes = { { 0, 3840, 60 }, { 960, 9000, 64 }, { 3000, 840, 67 } };
    f.project.editChannel (f.channel)->synth.env (0, syn::env::release) = 0.05f;
    PlanBuilder builder;
    const auto start = [&] (Engine& e)
    {
        e.setSampleRate (48000);
        e.publish (builder.build (f.project, f.pattern, {}));
        e.send ({ EngineCommand::Type::play });
        run (e, 60000);
        REQUIRE (e.voiceCount() > 0);
    };
    SECTION ("stop")
    {
        Engine e; start (e);
        e.send ({ EngineCommand::Type::stop });
        run (e, 4800);
        CHECK (e.voiceCount() == 0);
        CHECK (e.positionTicks() == 0.0);
    }
    SECTION ("pause keeps the position")
    {
        Engine e; start (e);
        e.send ({ EngineCommand::Type::pause });
        run (e, 4800);
        CHECK (e.voiceCount() == 0);
        CHECK (e.positionTicks() == Catch::Approx (2400));
    }
    SECTION ("notes deleted while sounding still end")
    {
        Engine e; start (e);
        f.part().notes.clear();
        e.publish (builder.build (f.project, f.pattern, {}));
        run (e, 48000 * 6);
        CHECK (e.voiceCount() == 0);
    }
    SECTION ("removed channel and a tempo change")
    {
        Engine e; start (e);
        f.project.bpm = 60;
        removeChannel (f.project, f.channel);
        e.publish (builder.build (f.project, f.pattern, {}));
        run (e, 4800);
        CHECK (e.voiceCount() == 0);
    }
    SECTION ("held live note")
    {
        Engine e; start (e);
        e.send ({ EngineCommand::Type::stop });
        e.send ({ EngineCommand::Type::noteOn, f.channel, 72, 1.0f });
        run (e, 9600);
        CHECK (e.voiceCount() == 1);
        e.send ({ EngineCommand::Type::noteOff, f.channel, 72 });
        run (e, 9600);
        CHECK (e.voiceCount() == 0);
    }
}

TEST_CASE ("editing during playback neither drops nor repeats events")
{
    Fixture f;
    for (auto& s : f.part().steps) s = { true, 1.0f, 1.0f, 0 };
    PlanBuilder builder;
    Engine e;
    e.setSampleRate (48000);
    std::vector<float> all;
    e.publish (builder.build (f.project, f.pattern, impulses()));
    e.send ({ EngineCommand::Type::play });
    for (int i = 0; i < 1500; ++i)                              // a new plan and tempo every block
    {
        f.project.bpm = 120.0 + (i % 7) * 25.0;
        e.publish (builder.build (f.project, f.pattern, impulses()));
        const auto block = run (e, 64, 64);
        all.insert (all.end(), block.begin(), block.end());
    }
    const auto expected = static_cast<double> (e.loopCount()) * 16.0 + std::floor (e.positionTicks() / 240.0) + 1.0;
    CHECK (std::abs (static_cast<double> (onsets (all).size()) - expected) <= 1.0);
}

TEST_CASE ("metronome and count-in click on the beat")
{
    Fixture f;
    PlanBuilder builder;
    Engine e;
    e.setSampleRate (48000);
    e.metronome = true;
    e.recording = true;
    e.publish (builder.build (f.project, f.pattern, {}));
    e.send ({ EngineCommand::Type::play });
    const auto audio = run (e, 24000 * 6);
    for (int beat = 0; beat < 6; ++beat)
    {
        CHECK (std::abs (audio[static_cast<std::size_t> (beat * 24000 + 5)]) > 0.1f);
        if (beat > 0) CHECK (std::abs (audio[static_cast<std::size_t> (beat * 24000 - 1)]) < 0.01f);
    }
    CHECK (e.positionTicks() == Catch::Approx (1920));          // four beats of count-in, two of music
}

TEST_CASE ("live notes are recorded with position, length and velocity")
{
    Fixture f (120, ChannelType::synth);
    PlanBuilder builder;
    Engine e;
    e.setSampleRate (48000);
    e.recording = true;
    e.countInEnabled = false;
    e.publish (builder.build (f.project, f.pattern, {}));
    e.send ({ EngineCommand::Type::play });
    run (e, 24000, 100);
    e.send ({ EngineCommand::Type::noteOn, f.channel, 62, 0.6f });
    run (e, 12000, 100);
    e.send ({ EngineCommand::Type::noteOff, f.channel, 62 });
    run (e, 100, 100);
    RecordedNote n;
    REQUIRE (e.popRecorded (n));
    CHECK (n.channel == f.channel);
    CHECK (n.note == Note { 960, 480, 62, 0.6f, 1.0f, false });
}

TEST_CASE ("starter kit renders cleanly without clipping")
{
    for (auto* name : kDrumNames)
    {
        const auto d = makeDrum (name);
        REQUIRE (d != nullptr);
        float peak = 0;
        for (float v : d->left) { REQUIRE (std::isfinite (v)); peak = std::max (peak, std::abs (v)); }
        CHECK (peak > 0.5f);
        CHECK (peak <= 0.96f);
        CHECK (std::abs (d->left.back()) < 0.01f);
    }
    Project p = makeDefaultProject();
    const auto pattern = p.patterns[0]->id;
    fillSteps (*p.editPart (pattern, p.channels[0]->id), 16, 4);
    p.editPart (pattern, p.channels[1]->id)->steps[4].on = true;
    fillSteps (*p.editPart (pattern, p.channels[3]->id), 16, 2);
    const auto audio = renderPattern (p, pattern, drums(), {});
    CHECK (audio.peak() > 0.3f);
    CHECK (audio.peak() < 1.0f);
}

TEST_CASE ("volume changes are smoothed")
{
    Fixture f (120, ChannelType::synth);
    auto* c = f.project.editChannel (f.channel);
    c->synth.osc (0, syn::osc::position) = 1;
    f.part().usesNotes = true;
    f.part().notes = { { 0, 3840, 45, 1.0f } };
    PlanBuilder builder;
    Engine e;
    e.setSampleRate (48000);
    e.publish (builder.build (f.project, f.pattern, {}));
    e.send ({ EngineCommand::Type::play });
    const auto largestJump = [] (const std::vector<float>& x) { float m = 0; for (std::size_t i = 1; i < x.size(); ++i) m = std::max (m, std::abs (x[i] - x[i - 1])); return m; };
    run (e, 9600);
    const float normal = largestJump (run (e, 9600));
    f.project.editChannel (f.channel)->mute = true;
    e.publish (builder.build (f.project, f.pattern, {}));
    const auto muted = run (e, 9600);
    CHECK (largestJump (muted) < normal * 1.5f);
    CHECK (std::abs (muted.back()) < 1.0e-3f);
}

#if ! defined(__SANITIZE_ADDRESS__)
TEST_CASE ("the audio callback never touches the heap")
{
    Project p = makeDefaultProject();
    const auto pattern = p.patterns[0]->id;
    for (auto& c : std::vector (p.channels)) fillSteps (*p.editPart (pattern, c->id), 16, 1);
    PlanBuilder builder;
    Engine e;
    e.setSampleRate (48000);
    e.metronome = true;
    e.send ({ EngineCommand::Type::play });
    std::vector<float> l (128), r (128);
    float* out[] { l.data(), r.data() };
    int during = 0;
    for (int i = 0; i < 2000; ++i)
    {
        if (i % 40 == 0) setEffect (p, p.mixer[1]->id, i / 40 % 10, static_cast<EffectType> (i / 40 % kNumEffectTypes));
        if (i % 200 == 0) setOutput (p, p.mixer[2]->id, i % 400 == 0 ? p.mixer[1]->id : kMasterId);
        if (i % 10 == 0) { p.bpm = 100 + i % 90; e.publish (builder.build (p, pattern, drums())); }
        if (i % 33 == 0) e.send ({ EngineCommand::Type::noteOn, p.channels[6]->id, 50 + i % 12, 0.8f });
        if (i % 500 == 499) e.send ({ EngineCommand::Type::seek, 0, 0, 0, 960 });
        heapCalls = 0;
        e.process (out, 2, 128);
        during += heapCalls;
    }
    CHECK (during == 0);
}
#endif

TEST_CASE ("plans swap safely between threads")
{
    Project p = makeDefaultProject();
    const auto pattern = p.patterns[0]->id;
    for (auto& c : std::vector (p.channels)) fillSteps (*p.editPart (pattern, c->id), 16, 2);
    PlanBuilder builder;
    Engine e;
    e.setSampleRate (48000);
    std::atomic<bool> done { false }, finite { true };
    std::thread audio ([&]
    {
        std::array<float, 128> l {}, r {};
        float* out[] { l.data(), r.data() };
        while (! done) { e.process (out, 2, 128); for (float v : l) if (! std::isfinite (v)) finite = false; }
    });
    e.send ({ EngineCommand::Type::play });
    for (int i = 0; i < 1500; ++i)
    {
        p.bpm = 60 + i % 200;
        if (i % 50 == 0) addChannel (p, ChannelType::synth, "Extra");
        if (i % 30 == 0) setEffect (p, p.mixer[1 + static_cast<std::size_t> (i) % 3]->id, i % 10, static_cast<EffectType> (i / 30 % kNumEffectTypes));
        if (i % 90 == 0) p.editChannel (p.channels[0]->id)->mixerTrack = addMixerTrack (p);
        if (i % 90 == 45) removeMixerTrack (p, p.mixer.back()->id);
        if (i % 50 == 25) removeChannel (p, p.channels.back()->id);
        e.publish (builder.build (p, pattern, drums()));
    }
    done = true;
    audio.join();
    CHECK (finite);
}

// Hidden from normal runs: son_tests "[bench]"
TEST_CASE ("bench: 24 channels at a 128-sample buffer", "[.][bench]")
{
    Project p = makeDefaultProject();
    const auto pattern = p.patterns[0]->id;
    while (p.channels.size() < 24) p.editChannel (addChannel (p, ChannelType::synth, "Synth"))->synth = ClassicSynth {}.upgrade();
    for (auto& c : std::vector (p.channels))
    {
        auto* part = p.editPart (pattern, c->id);
        part->usesNotes = true;
        for (int i = 0; i < 16; ++i) for (int k = 0; k < 3; ++k) part->notes.push_back ({ i * 240, 460, 48 + k * 4 + i % 5 });
    }
    PlanBuilder builder;
    Engine e;
    e.setSampleRate (48000);
    e.publish (builder.build (p, pattern, drums()));
    e.send ({ EngineCommand::Type::play });
    CHECK (benchEngine (e, "24 channels", 20) < 2.667);
}
