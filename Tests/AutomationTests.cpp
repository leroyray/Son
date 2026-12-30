#include "Automation/Automation.h"
#include "Export/OfflineRenderer.h"
#include "Mixer/MixerOps.h"
#include "Playlist/ClipOps.h"
#include "Project/ProjectFile.h"
#include "Project/ProjectStore.h"
#include "RealtimeBench.h"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace son;
using Catch::Approx;

extern thread_local int heapCalls;

namespace
{
constexpr double kRate = 48000;
constexpr Tick kBar = 3840;                         // 96000 samples at 120 BPM
constexpr std::size_t kBarSamples = 96000;

/** A constant signal on one mixer track: the output is the gain that automation gives it. */
struct Song
{
    Project p;
    Id track = 0;
    explicit Song (int bars = 4)
    {
        p.bpm = 120;
        p.editMaster().volume = 1.0f;
        addPattern (p, "A");
        for (int i = 0; i < 3; ++i) addTrack (p);
        track = addMixerTrack (p, "Tone");
        p.editMixerTrack (track)->volume = 1.0f;
        p.tracks[0].mixerTrack = track;
        AudioRegion a;
        a.source = a.name = "tone";
        a.fileSeconds = a.seconds = bars * 2.0;
        addAudioClip (p, p.tracks[0].id, 0, a);
    }
    static SamplePtr tone()
    {
        static const auto s = [] { auto x = std::make_shared<SampleData>(); x->sampleRate = kRate; x->left.assign (kBarSamples * 8, 0.5f); x->right = x->left; return x; }();
        return s;
    }
    static SampleLookup lookup() { return [] (const std::string&) { return tone(); }; }
    Id add (AutomationTarget target, Tick start, Tick length, AutomationPoints points, std::size_t row = 1, Tick loop = 0)
    {
        Clip c;
        c.id = p.nextId++;
        c.track = p.tracks[row].id;
        c.start = start;
        c.length = length;
        c.automation = AutomationCurve { std::move (target), "Test", 1, loop, std::move (points) };
        p.clips.write().push_back (c);
        return c.id;
    }
    AutomationTarget volume() const { return { track, "volume" }; }
    Clip& clip (Id id) { for (auto& c : p.clips.write()) if (c.id == id) return c; throw std::runtime_error ("no such clip"); }
    [[nodiscard]] RenderedAudio render (RenderRange range = RenderRange::song, int block = 512) const
    {
        RenderOptions o { kRate, 1, 0.1 };
        o.blockSize = block;
        return renderPlan (planForExport (p, range, p.patterns.front()->id, lookup(), kRate), o);
    }
};
/** The gain of a fader whose slider stands at this position. */
float faderGain (float position) { return 2.0f * position * position; }
constexpr float kUnity = 0.70710678f;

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
float worstStep (const std::vector<float>& x, std::size_t from, std::size_t to)
{
    float worst = 0;
    for (auto i = from + 1; i < to; ++i) worst = std::max (worst, std::abs (x[i] - x[i - 1]));
    return worst;
}
}

TEST_CASE ("automation: lines, bends, steps, jumps and repeats")
{
    AutomationCurve c;
    c.points = { { 0, 0.0f }, { 100, 1.0f }, { 200, 0.2f, 0, true }, { 300, 0.8f }, { 300, 0.4f }, { 400, 0.4f } };
    CHECK (curveValue (c, -50) == 0.0f);
    CHECK (curveValue (c, 25) == Approx (0.25f));
    CHECK (curveValue (c, 100) == 1.0f);
    CHECK (curveValue (c, 299.9) == 0.2f);
    CHECK (curveValue (c, 300) == 0.4f);                 // two points in one place: a jump
    CHECK (curveValue (c, 9000) == 0.4f);
    CHECK (curveJumps (c) == std::vector<Tick> { 300, 300 });
    c.loop = 150;
    CHECK (curveValue (c, 175) == Approx (0.25f));
    CHECK (curveValue (c, -125) == Approx (0.25f));

    CHECK (bentLine (0.5, 0.0f) == 0.5);
    for (float bend : { -1.0f, -0.4f, 0.4f, 1.0f })
    {
        CHECK (bentLine (0.0, bend) == Approx (0.0).margin (1e-12));
        CHECK (bentLine (1.0, bend) == Approx (1.0));
        CHECK (bentLine (0.3, bend) == Approx (1.0 - bentLine (0.7, -bend)));      // the same shape both ways round
        CHECK ((bentLine (0.5, bend) < 0.5) == (bend > 0));
        for (double t = 0; t < 1; t += 0.05) CHECK (bentLine (t + 0.05, bend) > bentLine (t, bend));
    }
    AutomationPoints p { { 0, 0.2f }, { 100, 0.8f } };
    bendThrough (p, 0, 0.35f);
    AutomationCurve bent;
    bent.points = p;
    CHECK (curveValue (bent, 50) == Approx (0.35f));
    bendThrough (p, 0, 5.0f);
    CHECK (std::abs (p[0].bend) <= 1.0f);
}

TEST_CASE ("automation: editing points")
{
    AutomationPoints p { { 0, 0.5f }, { 1000, 0.5f } };
    CHECK (addPoint (p, 400, 2.0f) == 1);
    CHECK (p[1].value == 1.0f);
    movePoint (p, 1, 5000, -1.0f);
    CHECK (p[1] == AutomationPoint { 1000, 0.0f });       // stops at its neighbour
    movePoint (p, 1, -50, 0.5f);
    CHECK (p[1].at == 0);
    movePoint (p, 2, 5000, 0.5f);
    CHECK (p[2].at == 5000);
    removePoint (p, 0); removePoint (p, 0); removePoint (p, 0);
    CHECK (p.size() == 1);

    // Drawn right to left, over what was there.
    AutomationPoints d { { 0, 0.1f, 0.5f, true }, { 500, 0.9f }, { 1000, 0.1f } };
    for (Tick t = 800; t > 200; t -= 10) drawLine (d, t, static_cast<float> (t) / 1000.0f, t - 10, static_cast<float> (t - 10) / 1000.0f);
    CHECK (std::is_sorted (d.begin(), d.end(), [] (auto& a, auto& b) { return a.at < b.at; }));
    simplify (d, 200, 800, 0.005f);
    REQUIRE (d.size() == 4);                              // a straight stroke needs two points
    CHECK (d[1].at == 200);
    CHECK (d[2].at == 800);
    CHECK_FALSE (d[0].hold);

    AutomationPoints wave;
    for (Tick t = 0; t <= 4000; t += 10) wave.push_back ({ t, 0.5f + 0.4f * std::sin (static_cast<float> (t) / 400.0f) });
    AutomationCurve before, after;
    before.points = after.points = wave;
    simplify (after.points, 0, 4000, 0.005f);
    CHECK (after.points.size() < 60);
    float worst = 0;
    for (Tick t = 0; t <= 4000; ++t) worst = std::max (worst, std::abs (curveValue (before, static_cast<double> (t)) - curveValue (after, static_cast<double> (t))));
    CHECK (worst <= 0.0051f);
}

TEST_CASE ("automation: which clip decides")
{
    Song s;
    const auto early = s.add (s.volume(), kBar, kBar * 2, { { 0, 0.2f } });
    s.add (s.volume(), kBar * 2, kBar / 2, { { 0, 0.6f }, { kBar / 2, 0.8f } }, 2);
    const auto lane = [&] { return automationLanes (s.p)[s.volume()]; };
    CHECK_FALSE (laneValue (lane(), 100));                // before the first: the fader itself
    CHECK (*laneValue (lane(), kBar * 1.5) == 0.2f);
    CHECK (*laneValue (lane(), kBar * 2.25) == Approx (0.7f));       // the later start wins
    CHECK (*laneValue (lane(), kBar * 2.75) == 0.2f);                // and the earlier one goes on after it
    CHECK (*laneValue (lane(), kBar * 30.0) == 0.2f);                // the last value holds
    REQUIRE (lane().size() == 3);
    s.clip (early).muted = true;
    CHECK (*laneValue (lane(), kBar * 2.75) == Approx (0.8f).margin (1e-3));
    s.p.tracks[2].mute = true;
    CHECK (lane().empty());
}

TEST_CASE ("automation: the sound follows the curve, whatever the block size")
{
    Song s;
    s.add (s.volume(), 0, kBar * 4, { { 0, 0.0f }, { kBar, 1.0f, 0.5f }, { kBar * 2, 0.3f, 0, true }, { kBar * 3, 0.8f }, { kBar * 4, 0.1f } });
    const auto x = s.render(), y = s.render (RenderRange::song, 77);
    const auto& curve = *s.p.clips->back().automation;
    float worst = 0;
    for (std::size_t i = 2000; i < kBarSamples * 4 - 500; ++i)
    {
        const double tick = static_cast<double> (i) * kBar / kBarSamples;
        if (i > kBarSamples * 3 - 10 && i < kBarSamples * 3 + 1000) continue;        // the jump glides for a moment
        worst = std::max (worst, std::abs (x.left[i] - 0.5f * faderGain (curveValue (curve, tick))));
    }
    CHECK (worst < 0.004f);
    // The jump lands on its beat: nothing before it, nearly all of it 7 ms later, and no click.
    const auto jump = kBarSamples * 3;
    CHECK (x.left[jump - 2] == Approx (0.5f * faderGain (0.3f)).margin (1e-4));
    CHECK (x.left[jump + 336] == Approx (0.5f * faderGain (0.8f)).margin (0.01));
    CHECK (worstStep (x.left, 2000, kBarSamples * 4 - 500) < 0.02f);
    float apart = 0, atJump = 0;
    for (std::size_t i = 0; i < std::min (x.left.size(), y.left.size()); ++i)
        if (auto& w = i > jump && i < jump + 480 ? atJump : apart; true) w = std::max (w, std::abs (x.left[i] - y.left[i]));
    CHECK (apart < 0.003f);
    CHECK (atJump < 0.02f);                               // a glide of 1.5 ms in steps of one segment
}

TEST_CASE ("automation: pan, width, sends, effects and the master")
{
    Song s;
    SECTION ("pan")
    {
        s.add ({ s.track, "pan" }, kBar, kBar, { { 0, 1.0f } });
        const auto x = s.render();
        CHECK (x.left[kBarSamples / 2] == Approx (0.5f));
        CHECK (x.right[kBarSamples / 2] == Approx (0.5f));
        CHECK (x.left[kBarSamples * 3] == Approx (0.0f).margin (1e-4));              // still holding
        CHECK (x.right[kBarSamples * 3] == Approx (0.5f));
    }
    SECTION ("a send opens and closes")
    {
        const auto bus = addMixerTrack (s.p, "Bus");
        s.p.editMixerTrack (bus)->volume = 1.0f;
        REQUIRE (addSend (s.p, s.track, bus, 0.0f));                                 // all the way down, yet it can be opened
        s.add ({ s.track, "send:" + std::to_string (bus) }, kBar, kBar, { { 0, kUnity, 0, true }, { kBar, 0.0f } });
        s.add ({ s.track, "send:" + std::to_string (bus) }, kBar * 2, kBar, { { 0, 0.0f } });
        const auto x = s.render();
        CHECK (x.left[kBarSamples / 2] == Approx (0.5f));
        CHECK (x.left[kBarSamples * 3 / 2] == Approx (1.0f));
        CHECK (x.left[kBarSamples * 5 / 2] == Approx (0.5f).margin (1e-3));
    }
    SECTION ("an effect and its mix")
    {
        setEffect (s.p, s.track, 0, EffectType::limiter);
        auto& slot = s.p.editMixerTrack (s.track)->slots[0];
        s.add ({ slot.id, "ceiling" }, kBar, kBar, { { 0, 0.5f } });                 // -12 dB
        s.add ({ slot.id, "mix" }, kBar * 2, kBar, { { 0, 0.0f } }, 2);
        const auto x = s.render();
        CHECK (x.left[kBarSamples / 2] == Approx (0.5f));
        CHECK (x.left[kBarSamples * 3 / 2] == Approx (std::pow (10.0f, -0.6f)).margin (0.004));
        CHECK (x.left[kBarSamples * 5 / 2] == Approx (0.5f).margin (0.002));
    }
    SECTION ("the master")
    {
        s.add ({ kMasterId, "volume" }, 0, kBar, { { 0, 0.5f } });
        CHECK (s.render().left[kBarSamples] == Approx (0.25f));
    }
    SECTION ("a target that is gone changes nothing")
    {
        s.add ({ 9999, "volume" }, 0, kBar, { { 0, 0.0f } });
        s.add ({ s.track, "nonsense" }, 0, kBar, { { 0, 0.0f } });
        CHECK (s.render().left[kBarSamples] == Approx (0.5f));
    }
}

TEST_CASE ("automation: channels and the synthesizer")
{
    Song s;
    s.p.clips.write().clear();
    const auto id = addChannel (s.p, ChannelType::synth, "Synth");
    const auto pattern = s.p.patterns.front()->id;
    auto* part = s.p.editPart (pattern, id);
    part->usesNotes = true;
    part->notes.push_back ({ 0, kBar, 60 });
    s.p.clips.write().push_back ({ .id = s.p.nextId++, .track = s.p.tracks[0].id, .pattern = pattern, .start = 0, .length = kBar * 3 });
    const auto level = [] (const RenderedAudio& x, std::size_t bar) { double sum = 0; for (std::size_t i = bar * kBarSamples + 20000; i < bar * kBarSamples + 60000; ++i) sum += x.left[i] * x.left[i]; return std::sqrt (sum / 40000); };
    const auto plain = level (s.render(), 1);
    REQUIRE (plain > 0.01);
    s.add ({ id, "volume" }, kBar, kBar, { { 0, 0.0f } });
    CHECK (level (s.render(), 0) > 0.01);
    CHECK (level (s.render(), 1) < 1e-5);
    s.p.clips.write().pop_back();
    s.add ({ id, "pan" }, kBar, kBar, { { 0, 1.0f } });
    CHECK (level (s.render(), 1) < 1e-5);
    s.p.clips.write().pop_back();
    s.p.editChannel (id)->synth[syn::filterOn] = 1;
    s.add ({ id, "cutoffHz" }, kBar, kBar, { { 0, 0.0f } });
    CHECK (level (s.render(), 1) < plain * 0.2);
    // Every setting that is offered can be found and moved over its whole range.
    const auto covers = [&] (const AutomationTarget& t)
    {
        INFO (t.param);
        const auto info = findTarget (s.p, t);
        REQUIRE (info);
        const ParamScale scale (info->range);
        CHECK (scale.value (0) == Approx (info->range.low));
        CHECK (scale.value (1) == Approx (info->range.high));
        CHECK (scale.value (scale.position (info->value)) == Approx (info->value).epsilon (1e-3).margin (1e-3));
    };
    for (auto& t : targetsOf (s.p, id)) covers (t);
    for (auto& t : targetsOf (s.p, s.track)) covers (t);
    for (int type = 1; type < kNumEffectTypes; ++type)
    {
        setEffect (s.p, s.track, 1, static_cast<EffectType> (type));
        const auto targets = targetsOf (s.p, s.p.findMixerTrack (s.track)->slots[1].id);
        CHECK (targets.size() == effectInfo (static_cast<EffectType> (type)).params.size() + 1);
        for (auto& t : targets) covers (t);
    }
}

TEST_CASE ("automation: a delayed track gets its automation later")
{
    Song s;
    s.add (s.volume(), kBar, kBar, { { 0, 0.0f } });
    const auto dry = s.render();
    setEffect (s.p, s.track, 0, EffectType::limiter);          // looks ahead, so its sound arrives late
    const auto late = s.render();
    // Exports take the latency off again, so the fader closes at the same moment.
    const auto closes = [] (const RenderedAudio& x) { for (std::size_t i = 1000; i < x.left.size(); ++i) if (x.left[i] < 0.49f) return i; return std::size_t { 0 }; };
    CHECK (std::abs (static_cast<int> (closes (dry)) - static_cast<int> (kBarSamples)) < 8);
    CHECK (std::abs (static_cast<int> (closes (dry)) - static_cast<int> (closes (late))) < 8);
}

TEST_CASE ("automation: loops, seeking and the end of the song")
{
    Song s;
    s.add (s.volume(), 0, kBar * 4, { { 0, 0.2f }, { kBar / 4, 0.8f } }, 1, kBar / 4);
    PlanBuilder builder;
    Engine e;
    e.setSampleRate (kRate);
    const auto publish = [&] { e.publish (builder.buildSong (s.p, Song::lookup())); };
    const auto expected = [&] (double tick) { return 0.5f * faderGain (*laneValue (automationLanes (s.p)[s.volume()], tick)); };
    SECTION ("a curve that repeats")
    {
        const auto x = s.render();
        for (const std::size_t i : { 12000u, 36000u, 60000u, 300000u }) CHECK (x.left[i] == Approx (0.5f * faderGain (0.5f)).margin (0.003));
    }
    SECTION ("seeking chases the value")
    {
        publish();
        e.send ({ EngineCommand::Type::seek, 0, 0, 0, kBar * 2 + 600 });
        e.send ({ EngineCommand::Type::play });
        const auto x = run (e, 4800);
        CHECK (x[4000] == Approx (expected (kBar * 2 + 600 + 160)).margin (0.004));
    }
    SECTION ("the loop region")
    {
        s.p.loopStart = 480;
        s.p.loopEnd = 480 + kBar / 2;
        publish();
        e.send ({ EngineCommand::Type::seek, 0, 0, 0, 480 });
        e.send ({ EngineCommand::Type::play });
        const auto x = run (e, 48000 * 4);
        for (const std::size_t i : { 5000u, 47000u, 53000u, 100000u, 150000u }) CHECK (x[i] == Approx (expected (480 + std::fmod (static_cast<double> (i) / 25.0, kBar / 2.0))).margin (0.006));
    }
    SECTION ("exporting the loop region")
    {
        s.p.loopStart = kBar + 480;
        s.p.loopEnd = kBar * 2;
        const auto x = s.render (RenderRange::loop);
        CHECK (x.left[20000] == Approx (expected (kBar + 480 + 800)).margin (0.003));
    }
    SECTION ("the last value holds while echoes fade")
    {
        s.p.clips.write().pop_back();
        s.p.editMixerTrack (s.track)->volume = 0.0f;
        s.add (s.volume(), 0, kBar * 4, { { 0, kUnity } });
        setEffect (s.p, s.track, 0, EffectType::reverb);
        s.p.editMixerTrack (s.track)->slots[0].mix = 1.0f;
        const auto x = s.render();                          // the fader itself is down: without holding, the tail would vanish
        float tail = 0;
        for (std::size_t i = kBarSamples * 4 + 1000; i < std::min (x.left.size(), kBarSamples * 4 + 4000); ++i) tail = std::max (tail, std::abs (x.left[i]));
        CHECK (tail > 0.001f);
    }
    SECTION ("pattern mode leaves the controls alone")
    {
        publish();
        CHECK (builder.automation().size() == 1);
        CHECK (builder.build (s.p, s.p.patterns.front()->id, Song::lookup())->automation.empty());
        CHECK (builder.automation().empty());
    }
}

TEST_CASE ("automation: live playback and export agree, without touching the heap")
{
    Song s;
    setEffect (s.p, s.track, 0, EffectType::filter);
    const auto slot = s.p.findMixerTrack (s.track)->slots[0].id;
    s.add (s.volume(), 0, kBar * 4, { { 0, 0.1f }, { kBar, 0.9f, -0.6f }, { kBar * 4, 0.2f } });
    s.add ({ slot, "cutoff" }, 0, kBar * 4, { { 0, 1.0f }, { kBar / 2, 0.2f } }, 2, kBar / 2);
    PlanBuilder builder;
    Engine e;
    e.setSampleRate (kRate);
    e.publish (builder.buildSong (s.p, Song::lookup()));
    e.send ({ EngineCommand::Type::play });
    std::vector<float> l (kBarSamples * 2), r (l);
    int during = 0;
    for (std::size_t at = 0; at < l.size(); at += 128)
    {
        if (at == 128 * 300) { s.p.name = "changed"; e.publish (builder.buildSong (s.p, Song::lookup())); }   // an edit in the middle
        float* out[] { l.data() + at, r.data() + at };
        heapCalls = 0;
        e.process (out, 2, 128);
        during += heapCalls;
    }
    CHECK (during == 0);
    const auto offline = s.render();
    float apart = 0;
    for (std::size_t i = 0; i < l.size(); ++i) apart = std::max (apart, std::abs (l[i] - offline.left[i]));
    CHECK (apart < 0.004f);
}

TEST_CASE ("automation: clips are cut, trimmed, copied and undone like others")
{
    Song s;
    const auto id = s.add (s.volume(), kBar, kBar * 2, { { 0, 0.0f }, { kBar * 2, 1.0f } });
    const auto at = [&] (double tick) { return *laneValue (automationLanes (s.p)[s.volume()], tick); };
    const auto right = splitClip (s.p, id, kBar * 2);
    REQUIRE (right != 0);
    CHECK (s.clip (right).offset == kBar);
    CHECK (at (kBar * 1.5) == Approx (0.25f));
    CHECK (at (kBar * 2.5) == Approx (0.75f));
    resizeClipStarts (s.p, { right }, 240);
    CHECK (at (kBar * 2.5) == Approx (0.75f));
    eraseClips (s.p.clips.write(), { right });
    resizeClipStarts (s.p, { id }, -960);                                // room in front: the curve stays put
    CHECK (s.clip (id).start == kBar - 960);
    CHECK (at (kBar * 1.5) == Approx (0.25f));
    CHECK (at (kBar - 500) == 0.0f);
    const auto copies = duplicateClips (s.p, { id }, kBar);
    REQUIRE (copies.size() == 1);
    CHECK (s.clip (*copies.begin()).automation == s.clip (id).automation);
    CHECK (pasteClips (s.p, { s.clip (id) }, kBar * 8).size() == 1);
    CHECK (makeUnique (s.p, { id }) == 0);
    // Deleting a pattern takes no automation with it.
    const auto count = s.p.clips->size();
    addPattern (s.p, "B");
    removePattern (s.p, s.p.patterns.front()->id);
    CHECK (s.p.clips->size() == count);

    ProjectStore store;
    store.replace (s.p);
    Id made = 0;
    store.edit ("Automate", [&] (Project& p) { made = addAutomationClip (p, { s.track, "pan" }, "Tone pan", 0.5f); });
    CHECK (made != 0);
    CHECK (store.get().clips->back().isAutomation());
    CHECK (store.undo());
    CHECK (store.get().clips->size() == count);
}

TEST_CASE ("automation: new clips find room")
{
    Song s;
    const auto first = addAutomationClip (s.p, s.volume(), "Tone volume", 0.5f);
    CHECK (s.clip (first).track == s.p.tracks[1].id);                    // not on the audio
    CHECK (s.clip (first).length == kBar * 4);
    const auto second = addAutomationClip (s.p, { s.track, "pan" }, "Tone pan", 0.5f);
    CHECK (s.clip (second).track == s.p.tracks[2].id);
    const auto third = addAutomationClip (s.p, { kMasterId, "pan" }, "Master pan", 0.5f);
    CHECK (s.p.tracks.size() == 4);
    CHECK (s.clip (third).track == s.p.tracks[3].id);
    s.p.loopStart = kBar * 5;
    s.p.loopEnd = kBar * 6;
    const auto fourth = addAutomationClip (s.p, { kMasterId, "width" }, "Master width", 0.5f);
    CHECK (s.clip (fourth).track == s.p.tracks[1].id);                   // next to other automation
    CHECK (s.clip (fourth).start == kBar * 5);
    CHECK (s.clip (fourth).length == kBar);
}

TEST_CASE ("automation: saved, loaded and repaired")
{
    Song s;
    s.add (s.volume(), 0, kBar, { { 0, 0.25f, -0.5f }, { 960, 0.75f, 0, true }, { 1920, 0.5f } }, 1, 1920);
    const auto json = projectFile::toJson (s.p);
    Project back;
    REQUIRE (projectFile::fromJson (json, back).wasOk());
    REQUIRE (back.clips->size() == 2);
    CHECK (back.clips->back().automation == s.p.clips->back().automation);
    CHECK_FALSE (back.clips->front().isAutomation());
    CHECK (json.indexOf ("\"automation\"") == json.lastIndexOf ("\"automation\""));      // only where there is some

    Project damaged;
    REQUIRE (projectFile::fromJson (json.replace ("\"at\": 960", "\"at\": 99999999").replace ("0.25", "40.0"), damaged).wasOk());
    const auto& points = damaged.clips->back().automation->points;
    CHECK (std::is_sorted (points.begin(), points.end(), [] (auto& a, auto& b) { return a.at < b.at; }));
    CHECK (points.front().value == 1.0f);
}

// Hidden from normal runs: son_tests "[bench]"
TEST_CASE ("bench: 100 automated controls", "[.][bench]")
{
    Song s;
    for (int t = 0; t < 10; ++t)
    {
        const auto track = addMixerTrack (s.p);
        for (int i = 0; i < 3; ++i)
        {
            setEffect (s.p, track, i, i == 0 ? EffectType::equalizer : i == 1 ? EffectType::filter : EffectType::delay);
            const auto targets = targetsOf (s.p, s.p.findMixerTrack (track)->slots[static_cast<std::size_t> (i)].id);
            for (std::size_t k = 1; k < 4; ++k) s.add (targets[k], 0, kBar * 4, { { 0, 0.2f }, { kBar / 4, 0.7f } }, 1, kBar / 2);
        }
        s.add ({ track, "volume" }, 0, kBar * 4, { { 0, 0.2f }, { kBar, 0.7f } });
    }
    s.p.loopStart = 0;
    s.p.loopEnd = kBar * 4;
    PlanBuilder builder;
    Engine e;
    e.setSampleRate (kRate);
    e.publish (builder.buildSong (s.p, Song::lookup()));
    REQUIRE (builder.automation().size() == 100);
    e.send ({ EngineCommand::Type::play });
    CHECK (benchEngine (e, "100 automated controls", 15) < 2.667);
}
