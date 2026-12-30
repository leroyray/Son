#include "Export/OfflineRenderer.h"
#include "Playlist/ClipOps.h"
#include "Project/ProjectStore.h"
#include <catch2/catch_test_macros.hpp>
#include <map>

using namespace son;

namespace
{
constexpr Tick kBar = 3840;

/** One channel that plays an impulse, two one-bar patterns, 120 BPM: a bar is 96000 samples at 48 kHz. */
struct Song
{
    Project p;
    Id a = 0, b = 0, channel = 0;
    Song()
    {
        p.editMaster().volume = 1.0f;
        p.bpm = 120;
        channel = addChannel (p, ChannelType::sampler, "Test", "x");
        auto* c = p.editChannel (channel);
        c->volume = 1.0f;
        c->sampler.env.attack = 0.0f;
        c->sampler.envOn = true;
        a = addPattern (p, "A");
        b = addPattern (p, "B");
        p.editPart (a, channel)->steps[0] = { true, 1.0f, 1.0f, 0 };
        p.editPart (b, channel)->steps[8] = { true, 1.0f, 1.0f, 0 };
        addTrack (p);
        addTrack (p);
    }
    Id add (std::size_t track, Id pattern, Tick start, Tick length = kBar, Tick offset = 0)
    {
        p.clips.write().push_back ({ p.nextId++, p.tracks[track].id, pattern, start, length, offset });
        return p.clips->back().id;
    }
    [[nodiscard]] static SampleLookup sample()
    {
        auto s = std::make_shared<SampleData>();
        s->sampleRate = 48000;
        s->left = s->right = { 1.0f, 0.0f, 0.0f, 0.0f };
        return [s] (const std::string&) { return s; };
    }
    /** Ticks at which something is heard. */
    [[nodiscard]] std::vector<Tick> heard (RenderRange range = RenderRange::song) const
    {
        return ticksOf (renderPlan (planForExport (p, range, a, sample()), { 48000, 1, 0.1 }).left);
    }
    [[nodiscard]] static std::vector<Tick> ticksOf (const std::vector<float>& x)
    {
        std::vector<Tick> r;
        for (std::size_t i = 0; i < x.size(); ++i) if (std::abs (x[i]) > 0.3f) { CHECK (i % 25 == 0); r.push_back (static_cast<Tick> (i / 25)); }
        return r;
    }
};
using Ticks = std::vector<Tick>;

std::vector<float> run (Engine& e, int samples)
{
    std::vector<float> l (static_cast<std::size_t> (samples)), r (l);
    for (int at = 0; at < samples; at += 128)
    {
        float* out[] { l.data() + at, r.data() + at };
        e.process (out, 2, std::min (128, samples - at));
    }
    return l;
}
}

TEST_CASE ("clips play their patterns at the exact position")
{
    Song s;
    s.add (0, s.a, kBar);
    s.add (1, s.b, 0);
    s.add (0, s.b, 2 * kBar + 240);
    CHECK (s.heard() == Ticks { 1920, kBar, 2 * kBar + 240 + 1920 });
}

TEST_CASE ("long clips repeat, short clips cut, offsets shift")
{
    Song s;
    s.add (0, s.a, 0, kBar * 5 / 2);
    CHECK (s.heard() == Ticks { 0, kBar, 2 * kBar });
    Song cut;
    cut.add (0, cut.b, 0, 1920);                       // ends on the very tick the step starts
    CHECK (cut.heard().empty());
    Song shifted;
    shifted.add (0, shifted.b, kBar, kBar, 960);
    CHECK (shifted.heard() == Ticks { kBar + 960 });
}

TEST_CASE ("held notes end with their clip")
{
    Song s;
    auto* part = s.p.editPart (s.a, s.channel);
    part->usesNotes = true;
    part->notes = { { 0, kBar, 60 } };
    s.add (0, s.a, 0, 960);
    PlanBuilder builder;
    const auto plan = builder.buildSong (s.p, Song::sample());
    REQUIRE (plan->events.size() == 1);
    CHECK (plan->events[0].length == 960);
}

TEST_CASE ("track and clip mute, and track solo, silence clips")
{
    Song s;
    s.add (0, s.a, 0);
    const auto second = s.add (1, s.b, 0);
    s.p.tracks[0].mute = true;
    CHECK (s.heard() == Ticks { 1920 });
    s.p.tracks[0].mute = false;
    s.p.tracks[0].solo = true;
    CHECK (s.heard() == Ticks { 0 });
    s.p.tracks[0].solo = false;
    for (auto& c : s.p.clips.write()) if (c.id == second) c.muted = true;
    CHECK (s.heard() == Ticks { 0 });
}

TEST_CASE ("loop region: export and live playback")
{
    Song s;
    for (int i = 0; i < 4; ++i) s.add (0, s.a, i * kBar);
    s.p.loopStart = kBar;
    s.p.loopEnd = 3 * kBar;
    CHECK (s.heard (RenderRange::loop) == Ticks { 0, kBar });
    CHECK (s.heard() == Ticks { 0, kBar, 2 * kBar, 3 * kBar });     // song export ignores the region

    PlanBuilder builder;
    Engine e;
    e.setSampleRate (48000);
    e.publish (builder.buildSong (s.p, Song::sample()));
    e.send ({ EngineCommand::Type::play });
    const auto live = Song::ticksOf (run (e, 96000 * 6));
    CHECK (live == Ticks { 0, kBar, 2 * kBar, 3 * kBar, 4 * kBar, 5 * kBar });
    CHECK (e.positionTicks() >= static_cast<double> (kBar));
    CHECK (e.positionTicks() < 3.0 * kBar);

    // Starting beyond the region plays to the end of the song, then joins the loop.
    e.send ({ EngineCommand::Type::seek, 0, 0, 0, 3 * kBar + 1920 });
    run (e, 48000 + 4800);
    CHECK (e.positionTicks() >= static_cast<double> (kBar));
    CHECK (e.positionTicks() < 1.2 * kBar);
}

TEST_CASE ("a song that is not looping stops at its end")
{
    Song s;
    s.add (0, s.a, 0);
    PlanBuilder builder;
    Engine e;
    e.setSampleRate (48000);
    e.looping = false;
    e.publish (builder.buildSong (s.p, Song::sample()));
    e.send ({ EngineCommand::Type::play });
    run (e, 90000);
    CHECK (e.state() == TransportState::playing);
    run (e, 12800);
    CHECK (e.state() == TransportState::stopped);
}

TEST_CASE ("clip editing operations")
{
    Song s;
    const auto x = s.add (0, s.a, kBar), y = s.add (1, s.b, 2 * kBar);
    const auto find = [&] (Id id) { for (auto& c : *s.p.clips) if (c.id == id) return c; return Clip {}; };

    moveClips (s.p.clips.write(), { x, y }, -5 * kBar, 7, s.p.tracks);   // clamped as a block
    CHECK (find (x).start == 0);
    CHECK (find (y).start == kBar);
    CHECK (find (x).track == s.p.tracks[0].id);
    CHECK (find (y).track == s.p.tracks[1].id);

    const auto before = s.heard();
    const auto right = splitClip (s.p, y, kBar + 960);
    REQUIRE (right != 0);
    CHECK (find (right).offset == 960);
    CHECK (s.heard() == before);                                         // a cut changes nothing audible
    CHECK (splitClip (s.p, y, kBar) == 0);

    resizeClipStarts (s.p, { right }, 480);
    CHECK (find (right).start == kBar + 1440);
    CHECK (find (right).offset == 1440);
    CHECK (s.heard() == before);
    resizeClipStarts (s.p, { x }, -960);                                 // already at the start of the song
    CHECK (find (x).start == 0);
    resizeClipEnds (s.p, { x }, -10 * kBar);
    CHECK (find (x).length == kMinClipLength);

    const auto copies = duplicateClips (s.p, { y, right }, kBar);
    CHECK (copies.size() == 2);
    CHECK (s.p.clips->size() == 5);
    const auto made = makeUnique (s.p, { x });
    CHECK (made != 0);
    CHECK (find (x).pattern == made);
    CHECK (find (y).pattern == s.b);

    const auto clipboard = *s.p.clips;
    removePattern (s.p, s.b);
    CHECK (s.p.clips->size() == 1);
    CHECK (pasteClips (s.p, clipboard, 0).size() == 1);                  // clips of the deleted pattern stay out
    removeTrack (s.p, s.p.tracks[0].id);
    CHECK (s.p.clips->empty());
    CHECK (s.p.tracks.size() == 1);
}
