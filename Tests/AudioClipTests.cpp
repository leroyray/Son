#include "Application/Session.h"
#include "RealtimeBench.h"
#include "Export/OfflineRenderer.h"
#include "Mixer/MixerOps.h"
#include "Playlist/ClipOps.h"
#include "Project/ProjectFile.h"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <numbers>
#include <thread>

using namespace son;
using Catch::Approx;

extern thread_local int heapCalls;

namespace
{
constexpr double kRate = 48000;
constexpr Tick kBar = 3840;                         // 96000 samples at 120 BPM

SamplePtr make (double seconds, const std::function<float (double)>& wave, double rate = kRate)
{
    auto s = std::make_shared<SampleData>();
    s->sampleRate = rate;
    for (int i = 0; i < static_cast<int> (seconds * rate); ++i) s->left.push_back (wave (i / rate));
    s->right = s->left;
    return s;
}
/** Each sample tells its own position, so a wrong offset shows. */
SamplePtr ramp (double seconds, double rate = kRate) { return make (seconds, [=] (double t) { return static_cast<float> (0.1 + 0.8 * t / seconds); }, rate); }
SamplePtr sine (double hz, double seconds, double rate) { return make (seconds, [=] (double t) { return static_cast<float> (0.5 * std::sin (2.0 * std::numbers::pi * hz * t)); }, rate); }

struct Song
{
    Project p;
    std::map<std::string, SamplePtr> files;
    Song()
    {
        p.bpm = 120;
        p.editMaster().volume = 1.0f;
        addPattern (p, "A");
        addTrack (p);
        addTrack (p);
    }
    Id add (const std::string& name, SamplePtr s, Tick start, std::size_t track = 0)
    {
        files[name] = s;
        AudioRegion a;
        a.source = a.name = name;
        a.fileSeconds = a.seconds = static_cast<double> (s->size()) / s->sampleRate;
        return addAudioClip (p, p.tracks[track].id, start, a);
    }
    Clip& clip (Id id) { for (auto& c : p.clips.write()) if (c.id == id) return c; throw std::runtime_error ("no such clip"); }
    [[nodiscard]] SampleLookup lookup() const { return [this] (const std::string& n) { const auto it = files.find (n); return it != files.end() ? it->second : nullptr; }; }
    [[nodiscard]] std::vector<float> render (RenderRange range = RenderRange::song, double rate = kRate) const
    {
        return renderPlan (planForExport (p, range, p.patterns.front()->id, lookup(), rate), { rate, 1, 0.1 }).left;
    }
};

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
float worstStep (const std::vector<float>& x, std::size_t from = 1)
{
    float worst = 0;
    for (auto i = std::max<std::size_t> (1, from); i < x.size(); ++i) worst = std::max (worst, std::abs (x[i] - x[i - 1]));
    return worst;
}
float difference (const std::vector<float>& a, const std::vector<float>& b)
{
    float worst = 0;
    for (std::size_t i = 0; i < std::min (a.size(), b.size()); ++i) worst = std::max (worst, std::abs (a[i] - b[i]));
    return worst;
}

struct Folder
{
    juce::File dir = juce::File::createTempFile ("son-audio");
    Folder() { dir.createDirectory(); }
    ~Folder() { dir.deleteRecursively(); }
    juce::File wav (const juce::String& name, const SampleData& s, int bits = 32) const
    {
        const auto f = dir.getChildFile (name);
        REQUIRE (writeWav ({ s.left, s.right, s.sampleRate }, f, bits).wasOk());
        return f;
    }
};

/** A session without a device; the test plays the part of the device. */
struct Studio
{
    juce::ScopedJuceInitialiser_GUI gui;
    Folder folder;
    std::unique_ptr<Session> session;
    std::int64_t clock = 0;
    std::vector<float> heard;
    std::function<float (std::int64_t)> input = [] (std::int64_t) { return 0.0f; };
    Studio()
    {
        Session::Options o { false, folder.dir.getChildFile ("settings.xml") };
        o.recordings = folder.dir.getChildFile ("Recordings");
        session = std::make_unique<Session> (o);
        session->store.edit ("Empty", [] (Project& p) { p.clips = Clips {}; p.bpm = 120; p.editMaster().volume = 1.0f; for (auto& t : p.mixer) for (auto& s : t.write().slots) s = {}; });
        session->engine.countInEnabled = false;
    }
    void run (int samples)
    {
        std::array<float, 128> l, r, in;
        for (int done = 0; done < samples; done += 128)
        {
            const int n = std::min (128, samples - done);
            for (int i = 0; i < n; ++i) in[static_cast<std::size_t> (i)] = input (clock + i);
            float* out[] { l.data(), r.data() };
            const float* ins[] { in.data() };
            session->engine.process (out, 2, n, ins, 1);
            heard.insert (heard.end(), l.begin(), l.begin() + n);
            clock += n;
            while (session->audioRecorder().backlog() > 65536) std::this_thread::sleep_for (std::chrono::milliseconds (1));     // much faster than a device, so the disk needs a chance
        }
        session->pollRecording();
    }
    void waitForSamples()
    {
        for (auto& c : *session->project().clips) if (c.isAudio()) session->samples.get (c.audio.source);
        session->samples.waitUntilLoaded();
        for (auto& c : *session->project().clips) if (c.isAudio()) REQUIRE (session->samples.get (c.audio.source) != nullptr);
    }
    Id track (std::size_t i = 0) const { return session->project().tracks[i].id; }
};
}

TEST_CASE ("audio clips play their file at the exact position")
{
    Song s;
    const auto file = ramp (1.0);
    s.add ("a", file, 480);                                              // 12000 samples in
    const auto out = s.render();
    CHECK (out[11999] == 0.0f);
    float worst = 0;
    for (std::size_t i = 0; i < 47000; ++i) worst = std::max (worst, std::abs (out[12000 + i] - file->left[i]));
    CHECK (worst < 1.0e-5f);
    s.clip (s.p.clips->front().id).muted = true;
    CHECK (s.render() == std::vector<float> (s.render().size(), 0.0f));
}

TEST_CASE ("files of another sample rate keep their pitch and length")
{
    for (const double rate : { 44100.0, 96000.0, 22050.0 })
    {
        Song s;
        s.add ("a", sine (1000, 1.0, rate), 0);
        const auto out = s.render();
        double error = 0, power = 0;
        for (std::size_t i = 4000; i < 44000; ++i)
        {
            const double want = 0.5 * std::sin (2.0 * std::numbers::pi * 1000 * static_cast<double> (i) / kRate);
            error += (out[i] - want) * (out[i] - want);
            power += want * want;
        }
        INFO (rate);
        CHECK (10.0 * std::log10 (error / power) < -70.0);
    }
    // What the lower rate cannot carry is removed instead of folding back as a wrong tone.
    Song high;
    high.add ("a", sine (30000, 1.0, 96000), 0);
    const auto out = high.render();
    float peak = 0;
    for (std::size_t i = 4000; i < 44000; ++i) peak = std::max (peak, std::abs (out[i]));
    CHECK (peak < 0.005f);
}

TEST_CASE ("trimming, cutting, joining and reversing audio")
{
    Song s;
    const auto file = make (1.0, [] (double t) { return static_cast<float> (0.5 * std::sin (2.0 * std::numbers::pi * 4970 * t)); });
    const auto id = s.add ("a", file, 0);
    const auto whole = s.render();

    const auto right = splitClip (s.p, id, 777);
    REQUIRE (right != 0);
    CHECK (difference (s.render(), whole) < 1.0e-5f);                    // a cut is not heard
    CHECK (joinClips (s.p, { id, right }).size() == 1);
    CHECK (s.p.clips->size() == 1);
    CHECK (difference (s.render(), whole) < 1.0e-5f);
    CHECK (s.clip (id).length == audioTicks (1.0, 120));

    resizeClipStarts (s.p, { id }, 480);                                 // the audio stays where it was
    CHECK (s.clip (id).audio.offset == Approx (0.25));
    const auto trimmed = s.render();
    CHECK (difference ({ trimmed.begin() + 13000, trimmed.end() }, { whole.begin() + 13000, whole.end() }) < 1.0e-3f);
    resizeClipStarts (s.p, { id }, -10 * kBar);                          // back to the beginning of the file and no further
    CHECK (s.clip (id).start == 0);
    CHECK (s.clip (id).audio.offset == Approx (0.0).margin (1.0e-9));
    resizeClipEnds (s.p, { id }, 10 * kBar);
    CHECK (s.clip (id).length == audioTicks (1.0, 120));

    s.clip (id).audio.reversed = false;
    editAudio (s.p, { id }, reverseAudio);
    const auto back = s.render();
    float worst = 0;
    for (std::size_t i = 100; i < 47000; ++i) worst = std::max (worst, std::abs (back[i] - file->left[47999 - i]));
    CHECK (worst < 1.0e-3f);
    resizeClipEnds (s.p, { id }, -960);                                  // now the last half second of the file, backwards
    editAudio (s.p, { id }, reverseAudio);
    CHECK (s.clip (id).audio.offset == Approx (0.5));
}

TEST_CASE ("gain, fades, peaks and crossfades")
{
    Song s;
    const auto ones = make (1.0, [] (double) { return 0.5f; });
    const auto id = s.add ("a", ones, 0);
    editAudio (s.p, { id }, [] (AudioRegion& a) { a.gain = 0.5f; a.fadeIn = 0.5; a.fadeOut = 0.25; });
    const auto out = s.render();
    CHECK (out[0] == Approx (0.0f).margin (1e-4));
    CHECK (out[12000] == Approx (0.25 * std::sqrt (0.5)).margin (1e-3));
    CHECK (out[30000] == Approx (0.25f).margin (1e-4));
    CHECK (out[42000] == Approx (0.25 * std::sqrt (0.5)).margin (1e-3));
    CHECK (std::abs (out[47999]) < 1e-3f);
    editAudio (s.p, { id }, [] (AudioRegion& a) { a.fadeIn = 5; a.gain = 1000; });
    CHECK (s.clip (id).audio.fadeIn == Approx (1.0));
    CHECK (s.clip (id).audio.fadeOut == 0.0);
    CHECK (s.clip (id).audio.gain == kMaxClipGain);

    const auto r = ramp (1.0);
    CHECK (peakOf ({ .source = "r", .fileSeconds = 1, .offset = 0, .seconds = 0.5 }, *r) == Approx (0.5).margin (1e-3));
    AudioRegion reversed { .source = "r", .fileSeconds = 1, .offset = 0, .seconds = 0.5, .reversed = true };
    CHECK (peakOf (reversed, *r) == Approx (0.9).margin (1e-3));

    Song x;
    const auto a = x.add ("a", ones, 0), b = x.add ("a", ones, 960);     // half a second of overlap
    CHECK (crossfadeClips (x.p, { a, b }) == 1);
    CHECK (x.clip (a).audio.fadeOut == Approx (0.5));
    CHECK (x.clip (b).audio.fadeIn == Approx (0.5));
}

TEST_CASE ("audio keeps its speed when the tempo changes")
{
    Song s;
    const auto id = s.add ("a", ramp (1.0), kBar);
    setTempo (s.p, 60);
    CHECK (s.clip (id).length == 960);
    CHECK (s.clip (id).start == kBar);
    setTempo (s.p, 137.3);
    setTempo (s.p, 120);
    CHECK (s.clip (id).length == 1920);
    CHECK (s.clip (id).audio.seconds == 1.0);
}

TEST_CASE ("track mute, solo and mixer routes reach audio clips")
{
    Song s;
    const auto first = addMixerTrack (s.p);
    s.add ("a", make (1.0, [] (double) { return 0.25f; }), 0, 0);
    s.add ("b", make (1.0, [] (double) { return 0.5f; }), 0, 1);
    const auto level = [&] { return s.render()[24000]; };
    CHECK (level() == Approx (0.75f).margin (1e-4));
    s.p.tracks[0].mute = true;
    CHECK (level() == Approx (0.5f).margin (1e-4));
    s.p.tracks[0].mute = false;
    s.p.tracks[0].solo = true;
    CHECK (level() == Approx (0.25f).margin (1e-4));
    s.p.tracks[0].solo = false;
    s.p.tracks[0].mixerTrack = first;
    s.p.editMixerTrack (first)->volume = 0.5f;
    CHECK (level() == Approx (0.625f).margin (1e-3));
    s.p.editMixerTrack (first)->solo = true;                             // also silences what goes straight to the master
    CHECK (level() == Approx (0.125f).margin (1e-3));
    removeMixerTrack (s.p, first);
    CHECK (s.p.tracks[0].mixerTrack == kMasterId);
    CHECK (level() == Approx (0.75f).margin (1e-3));
}

TEST_CASE ("a sound with a mixer track of its own takes all its clips there")
{
    Song s;
    const auto first = addMixerTrack (s.p), second = addMixerTrack (s.p);
    s.add ("a", make (1.0, [] (double) { return 0.25f; }), 0, 0);
    s.add ("a", s.files["a"], 0, 1);
    s.add ("b", make (1.0, [] (double) { return 0.125f; }), 0, 0);
    REQUIRE (s.p.sounds.size() == 2);
    const auto level = [&] { return s.render()[24000]; };
    CHECK (level() == Approx (0.625f).margin (1e-3));
    auto& a = *s.p.editSound (s.p.findSound ("a")->id);
    a.routed = true;
    a.mixerTrack = first;
    CHECK (level() == Approx (0.625f).margin (1e-3));
    s.p.editMixerTrack (first)->volume = 0.5f;                           // both clips of a, on two playlist tracks, but not b
    CHECK (level() == Approx (0.375f).margin (1e-3));
    s.p.tracks[0].mixerTrack = second;                                   // the sound's own route wins
    s.p.editMixerTrack (second)->volume = 0.0f;
    CHECK (level() == Approx (0.25f).margin (1e-3));
    s.p.tracks[1].mute = true;                                           // the playlist's mute still counts
    CHECK (level() == Approx (0.125f).margin (1e-3));
    s.p.tracks[1].mute = false;
    s.p.editMixerTrack (second)->solo = true;
    CHECK (level() == Approx (0.0f).margin (1e-3));
    s.p.editMixerTrack (second)->solo = false;

    Project loaded;
    REQUIRE (projectFile::fromJson (projectFile::toJson (s.p), loaded).wasOk());
    CHECK (loaded.sounds == s.p.sounds);
    auto old = juce::JSON::parse (projectFile::toJson (s.p));             // from before there was a list
    old.getDynamicObject()->removeProperty ("sounds");
    old.getDynamicObject()->setProperty ("schemaVersion", 9);
    REQUIRE (projectFile::fromJson (juce::JSON::toString (old), loaded).wasOk());
    REQUIRE (loaded.sounds.size() == 2);
    CHECK_FALSE (loaded.sounds[0].routed);

    removeMixerTrack (s.p, first);
    CHECK (a.mixerTrack == kMasterId);
    CHECK (level() == Approx (0.5f).margin (1e-3));
    removeSound (s.p, a.id);
    CHECK (s.p.sounds.size() == 1);
    CHECK (s.p.clips->size() == 1);
}

TEST_CASE ("routing a sound while it plays does not click")
{
    Song s;
    const auto track = addMixerTrack (s.p);
    s.add ("a", sine (110, 6.0, kRate), 0);
    PlanBuilder builder;
    builder.setSampleRate (kRate);
    Engine e;
    e.setSampleRate (kRate);
    e.publish (builder.buildSong (s.p, s.lookup()));
    e.send ({ EngineCommand::Type::play });
    auto all = run (e, 9600, 97);
    for (int i = 0; i < 6; ++i)
    {
        auto& a = s.p.sounds.front();
        a.routed = i % 3 != 2;                                           // own track, master, back to the playlist track
        a.mixerTrack = i % 3 == 0 ? track : kMasterId;
        e.publish (builder.buildSong (s.p, s.lookup()));
        const auto more = run (e, 9600 + i * 31, 97);
        all.insert (all.end(), more.begin(), more.end());
    }
    float step = 0;
    for (std::size_t i = 1; i < all.size(); ++i) step = std::max (step, std::abs (all[i] - all[i - 1]));
    CHECK (step < 0.03f);                                                // the wave itself moves by 0.0072 a sample
}

TEST_CASE ("live playback of audio clips matches the export, loops and jumps without clicks")
{
    Song s;
    const auto wave = [] (double t) { return static_cast<float> (0.5 * std::sin (2.0 * std::numbers::pi * 110 * t)); };
    s.add ("a", make (6.0, wave), 0);
    s.add ("b", sine (220, 3.0, 44100), 1000, 1);
    PlanBuilder builder;
    builder.setSampleRate (kRate);
    Engine e;
    e.setSampleRate (kRate);
    e.publish (builder.buildSong (s.p, s.lookup()));
    e.send ({ EngineCommand::Type::play });
    const auto exported = s.render();
    CHECK (difference (run (e, 96000, 97), exported) < 1.0e-5f);

    s.p.loopStart = 1111;                                                // cuts both waves at some arbitrary point
    s.p.loopEnd = 3333;
    e.publish (builder.buildSong (s.p, s.lookup()));
    e.send ({ EngineCommand::Type::seek, 0, 0, 0, 1500 });
    auto live = run (e, 300000, 128);
    for (int i = 0; i < 20; ++i)
    {
        e.send ({ EngineCommand::Type::seek, 0, 0, 0, 1200 + i * 97 });
        if (i == 7) e.send ({ EngineCommand::Type::pause });
        if (i == 9) e.send ({ EngineCommand::Type::play });
        if (i == 12) { eraseClips (s.p.clips.write(), { s.p.clips->back().id }); e.publish (builder.buildSong (s.p, s.lookup())); }
        if (i == 15) { moveClips (s.p.clips.write(), { s.p.clips->front().id }, 33, 1, s.p.tracks); e.publish (builder.buildSong (s.p, s.lookup())); }
        const auto more = run (e, 5000, 111);
        live.insert (live.end(), more.begin(), more.end());
    }
    CHECK (worstStep (live) < 0.05f);

    const auto loop = s.render (RenderRange::loop);                      // the region alone, from its own beginning
    CHECK (loop.size() >= static_cast<std::size_t> ((3333 - 1111) * 25));
    s.p.loopStart = s.p.loopEnd = 0;
    const auto all = s.render();
    CHECK (difference ({ loop.begin() + 2000, loop.begin() + 50000 }, { all.begin() + 1111 * 25 + 2000, all.begin() + 1111 * 25 + 50000 }) < 1.0e-3f);
}

TEST_CASE ("audio clips and recording use no heap on the audio thread")
{
    Studio st;
    auto& s = *st.session;
    const auto f = st.folder.wav ("a.wav", *sine (220, 3.0, 44100));
    std::set<Id> made;
    REQUIRE (s.importAudio ({ f }, st.track (0), 0, made).wasOk());
    st.waitForSamples();
    REQUIRE (s.setTrackInput (st.track (1), { { 0, -1 }, true, true }).wasOk());
    s.toggleRecord();
    std::array<float, 128> l, r, in {};
    float* out[] { l.data(), r.data() };
    const float* ins[] { in.data() };
    s.engine.process (out, 2, 128, ins, 1);
    const int before = heapCalls;
    for (int i = 0; i < 400; ++i) s.engine.process (out, 2, 128, ins, 1);
    CHECK (heapCalls == before);
    s.stop();
}

TEST_CASE ("projects keep audio clips, collect their files and report missing ones")
{
    Studio st;
    auto& s = *st.session;
    const auto f = st.folder.wav ("My loop.wav", *ramp (1.0));
    std::set<Id> made;
    REQUIRE (s.importAudio ({ f, f }, 0, 960, made).wasOk());
    REQUIRE (made.size() == 2);
    CHECK (s.project().clips->at (0).track != s.project().clips->at (1).track);
    CHECK (s.importAudio ({ st.folder.dir.getChildFile ("settings.xml") }, 0, 0, made).failed());
    s.store.edit ("Edit", [&] (Project& p)
    {
        p.editTrack (p.tracks[0].id)->mixerTrack = p.mixer.back()->id;
        editAudio (p, { *made.begin() }, [] (AudioRegion& a) { a.gain = 1.7f; a.fadeIn = 0.1; a.fadeOut = 0.2; a.offset = 0.25; a.seconds = 0.5; a.reversed = true; a.takes = { { 0.0 }, { 0.5 } }; a.take = 1; a.name = "Caf\xc3\xa9"; a.colour = 4; });
        p.clips.write().front().length = 960;
    });
    const auto project = st.folder.dir.getChildFile ("Song/Song.sonproj");
    const auto before = s.project();
    REQUIRE (s.save (project).wasOk());
    CHECK_FALSE (s.store.isDirty());
    const auto copy = project.getSiblingFile ("Audio").getChildFile ("My loop.wav");
    CHECK (copy.hasIdenticalContentTo (f));
    CHECK (project.getSiblingFile ("Audio").getNumberOfChildFiles (juce::File::findFiles) == 1);
    CHECK (juce::String (s.project().clips->front().audio.source) == copy.getFullPathName());     // from now on the copy is used

    Project loaded;
    REQUIRE (projectFile::load (project, loaded).wasOk());
    CHECK (*loaded.clips == *s.project().clips);
    CHECK (loaded.tracks == before.tracks);
    s.store.undo();
    CHECK (juce::String (s.project().clips->front().audio.source) == copy.getFullPathName());     // also in what undo brings back

    // The folder can move; a file that is gone is reported and can be replaced.
    const auto elsewhere = st.folder.dir.getChildFile ("Moved");
    REQUIRE (project.getParentDirectory().moveFileTo (elsewhere));
    REQUIRE (s.open (elsewhere.getChildFile ("Song.sonproj")).wasOk());
    st.waitForSamples();
    REQUIRE (elsewhere.getChildFile ("Audio/My loop.wav").deleteFile());
    REQUIRE (s.open (elsewhere.getChildFile ("Song.sonproj")).wasOk());
    CHECK (s.status().contains ("without My loop.wav"));
    s.samples.keepOnly ({});
    const auto source = s.project().clips->front().audio.source;
    s.samples.get (source);
    s.samples.waitUntilLoaded();
    CHECK (s.samples.status (source) == SampleLibrary::Status::missing);
    CHECK (s.project().clips->size() == 2);
    REQUIRE (s.replaceAudioFile (source, f).wasOk());
    st.waitForSamples();
}

TEST_CASE ("damaged audio clips in a file are repaired")
{
    Project p = makeDefaultProject();
    AudioRegion a { .source = "x.wav", .fileSeconds = 1, .seconds = 1 };
    addAudioClip (p, p.tracks[0].id, 0, a);
    auto json = projectFile::toJson (p);
    json = json.replace ("\"gain\": 1.0", "\"gain\": 1e30").replace ("\"fadeIn\": 0.0", "\"fadeIn\": -4");
    Project q;
    REQUIRE (projectFile::fromJson (json, q).wasOk());
    REQUIRE (q.clips->back().isAudio());
    CHECK (q.clips->back().audio.gain <= kMaxClipGain);
    CHECK (q.clips->back().audio.fadeIn == 0.0);
}

TEST_CASE ("recording puts what came in exactly where it was played")
{
    Studio st;
    auto& s = *st.session;
    st.input = [] (std::int64_t t) { return t == 30000 ? 0.9f : t == 60000 ? -0.8f : 0.0f; };
    s.setRecordingOffsetMs (10);                                         // 480 samples earlier
    REQUIRE (s.setTrackInput (st.track (1), { { 0, -1 }, true, false }).wasOk());
    s.toggleRecord();
    CHECK (s.songMode());
    CHECK (s.audioRecorder().active());
    st.run (90000);
    CHECK (s.audioRecorder().section().has_value());
    CHECK (s.audioRecorder().levels (0).size() > 80);
    s.stop();
    CHECK_FALSE (s.audioRecorder().active());
    REQUIRE (s.project().clips->size() == 1);
    const auto& c = s.project().clips->front();
    CHECK (c.track == st.track (1));
    CHECK (c.start == 0);
    CHECK (c.audio.offset == Approx (0.01));
    CHECK (juce::File (c.audio.source).getParentDirectory() == st.folder.dir.getChildFile ("Recordings"));
    st.waitForSamples();
    st.run (128);
    st.heard.clear();
    st.input = [] (std::int64_t) { return 0.0f; };
    s.togglePlay();
    st.run (90000);
    CHECK (st.heard[30000 - 480] == Approx (0.9f).margin (0.01));
    CHECK (st.heard[60000 - 480] == Approx (-0.8f).margin (0.01));
    s.stop();
    s.store.undo();
    CHECK (s.project().clips->empty());                                  // one step
}

TEST_CASE ("recording in a loop makes takes of one clip")
{
    Studio st;
    auto& s = *st.session;
    s.setSongMode (true);
    s.store.edit ("Loop", [] (Project& p) { p.loopStart = 0; p.loopEnd = 960; });      // 24000 samples
    REQUIRE (s.setTrackInput (st.track(), { { 0, -1 }, true, false }).wasOk());
    st.input = [] (std::int64_t t) { return 0.1f + 0.2f * static_cast<float> (t / 24000); };      // each pass has its own level
    s.toggleRecord();
    st.run (24000 * 3 + 6016);                                           // three passes and a bit
    s.stop();
    REQUIRE (s.project().clips->size() == 1);
    const auto id = s.project().clips->front().id;
    CHECK (s.project().clips->front().audio.takes.size() == 4);
    CHECK (s.project().clips->front().audio.take == 2);                  // the last whole one
    CHECK (s.project().clips->front().length == 960);
    st.waitForSamples();
    st.run (128);
    const auto level = [&] { st.heard.clear(); s.seek (0); s.togglePlay(); st.run (12800); s.stop(); const float x = st.heard[12000]; st.run (128); return x; };
    CHECK (level() == Approx (0.5f).margin (0.01));
    s.store.edit ("Take", [&] (Project& p) { editAudio (p, { id }, [] (AudioRegion& a) { chooseTake (a, 0); }); });
    CHECK (level() == Approx (0.1f).margin (0.01));
    s.store.edit ("Reverse", [&] (Project& p) { editAudio (p, { id }, [] (AudioRegion& a) { reverseAudio (a); chooseTake (a, 1); }); });
    CHECK (level() == Approx (0.3f).margin (0.01));
}

TEST_CASE ("recording runs past the end of the song, joins in while playing and survives the edges")
{
    Studio st;
    auto& s = *st.session;
    REQUIRE (s.setTrackInput (st.track(), { { 0, -1 }, true, false }).wasOk());
    st.input = [] (std::int64_t) { return 0.25f; };
    s.setSongMode (true);
    s.togglePlay();
    st.run (24064);
    s.toggleRecord();                                                    // punch in
    CHECK (s.setTrackInput (st.track (1), { { 0, -1 }, true, false }).failed());
    st.run (96000 * 5);
    s.togglePlay();                                                      // a pause leaves no gap in the take
    st.run (5000);
    s.togglePlay();
    st.run (9600);
    CHECK (s.isPlaying());
    s.toggleRecord();                                                    // punch out; the song goes on
    REQUIRE (s.project().clips->size() == 1);
    const auto c = s.project().clips->front();
    CHECK (std::abs (c.start * 25 - 24064) <= 25);
    CHECK (c.audio.seconds == Approx ((96000 * 5 + 9600) / kRate).margin (0.01));
    st.run (1280);
    CHECK (s.isPlaying());
    s.stop();

    s.engine.countInEnabled = true;                                      // stopped during the count-in: nothing is left behind
    const auto files = st.folder.dir.getChildFile ("Recordings").getNumberOfChildFiles (juce::File::findFiles);
    s.toggleRecord();
    st.run (12800);
    s.stop();
    CHECK (s.project().clips->size() == 1);
    CHECK (st.folder.dir.getChildFile ("Recordings").getNumberOfChildFiles (juce::File::findFiles) == files);
}

TEST_CASE ("a recording is on disk before it is stopped")
{
    Studio st;
    auto& s = *st.session;
    REQUIRE (s.setTrackInput (st.track(), { { 0, -1 }, true, false }).wasOk());
    st.input = [] (std::int64_t t) { return static_cast<float> (0.5 * std::sin (static_cast<double> (t) * 0.05)); };
    s.toggleRecord();
    st.run (96000);
    juce::Thread::sleep (1300);                                          // the writer completes the header every second
    const auto copy = st.folder.dir.getChildFile ("crash.wav");
    REQUIRE (s.audioRecorder().sources().front().file.copyFileTo (copy)); // what a crash would leave
    const auto info = s.samples.info (copy);
    REQUIRE (info.has_value());
    CHECK (info->seconds > 1.9);
    s.stop();
}

TEST_CASE ("inputs are heard live only when asked for")
{
    Studio st;
    auto& s = *st.session;
    st.input = [] (std::int64_t) { return 0.3f; };
    REQUIRE (s.setTrackInput (st.track(), { { 0, -1 }, true, false }).wasOk());
    st.run (4800);
    CHECK (std::abs (st.heard.back()) < 1e-6f);
    CHECK (s.inputLevel ({ 0, -1 }) == Approx (0.3f));
    REQUIRE (s.setTrackInput (st.track(), { { 0, -1 }, false, true }).wasOk());
    st.run (9600);
    CHECK (st.heard.back() == Approx (0.3f).margin (1e-3));
    CHECK (worstStep (st.heard) < 0.02f);
    REQUIRE (s.setTrackInput (st.track(), {}).wasOk());
    st.run (9600);
    CHECK (std::abs (st.heard.back()) < 1e-4f);
    CHECK (worstStep (st.heard) < 0.02f);
}

TEST_CASE ("a disk that is too slow leaves silence, not a shift")
{
    Folder folder;
    AudioRecorder recorder;
    const auto file = folder.dir.getChildFile ("take.wav");
    REQUIRE (recorder.start ({ { 1, { 0, -1 }, file } }, kRate).wasOk());
    std::array<float, 64> in;
    const float* ins[] { in.data() };
    const auto feed = [&] (int blocks, float v) { in.fill (v); for (int i = 0; i < blocks; ++i) recorder.capture (ins, 1, 0, 64, 0, 0); };
    recorder.stallWriting = true;
    feed (3000, 0.25f);                                                  // four seconds; the buffer holds 2.7
    recorder.stallWriting = false;
    juce::Thread::sleep (300);
    for (int i = 0; i < 20; ++i) { feed (50, 0.5f); juce::Thread::sleep (10); }
    feed (1, 0.75f);
    const auto r = recorder.finish();
    CHECK (r.lost > 40000);
    CHECK (r.frames == 4001 * 64);
    SampleLibrary library;
    const auto data = library.load (file.getFullPathName().toStdString());
    REQUIRE (data != nullptr);
    CHECK (data->size() == r.frames);
    CHECK (data->left.back() == Approx (0.75f));                         // still where it belongs
    CHECK (data->left[static_cast<std::size_t> (r.frames) - 65] == Approx (0.5f));
}

TEST_CASE ("edits, saving and recording at once keep every sample")
{
    Studio st;
    auto& s = *st.session;
    const auto f = st.folder.wav ("a.wav", *sine (220, 2.0, 44100));
    std::set<Id> made;
    REQUIRE (s.importAudio ({ f }, st.track (1), 0, made).wasOk());
    st.waitForSamples();
    REQUIRE (s.setTrackInput (st.track(), { { 0, -1 }, true, true }).wasOk());
    s.toggleRecord();
    std::atomic<bool> done { false };
    std::int64_t sent = 0;
    std::thread audio ([&]
    {
        std::array<float, 128> l, r, in;
        float* out[] { l.data(), r.data() };
        const float* ins[] { in.data() };
        while (! done)
        {
            in.fill (static_cast<float> (1 + (sent / 128) % 100) / 128.0f);
            s.engine.process (out, 2, 128, ins, 1);
            sent += 128;
            if (sent % 2560 == 0) std::this_thread::sleep_for (std::chrono::milliseconds (1));
            while (! done && s.audioRecorder().backlog() > 65536) std::this_thread::sleep_for (std::chrono::milliseconds (1));
        }
    });
    for (int i = 0; i < 100; ++i)
    {
        s.store.edit ("Move", [&] (Project& p) { editAudio (p, made, [&] (AudioRegion& a) { a.gain = 0.5f + static_cast<float> (i % 5) * 0.1f; }); if (i % 10 == 0) splitClip (p, *made.begin(), 200 + i); });
        if (i == 50) REQUIRE (s.save (st.folder.dir.getChildFile ("P/P.sonproj")).wasOk());
        s.engine.collectGarbage();
        s.pollRecording();
        juce::Thread::sleep (5);
    }
    done = true;
    audio.join();
    s.stop();
    CHECK (s.status().startsWith ("recorded"));
    CHECK_FALSE (s.status().contains ("missing"));
    const auto take = std::find_if (s.project().clips->begin(), s.project().clips->end(), [&] (auto& c) { return c.track == st.track(); });
    REQUIRE (take != s.project().clips->end());
    const auto data = s.samples.load (take->audio.source);
    REQUIRE (data != nullptr);
    CHECK (std::abs (static_cast<std::int64_t> (data->size()) - sent) <= 256);
    bool intact = true;                                                  // every block follows the one before
    for (std::size_t i = 128; i < data->left.size(); ++i)
    {
        const int now = juce::roundToInt (data->left[i] * 128), then = juce::roundToInt (data->left[i - 128] * 128);
        if (now != then % 100 + 1) intact = false;
    }
    CHECK (intact);
}

namespace
{
/** How strongly a frequency is present, as the amplitude of a sine. */
double amplitudeAt (const std::vector<float>& x, double hz, double rate, std::size_t from, std::size_t n)
{
    double re = 0, im = 0, sum = 0;
    for (std::size_t i = 0; i < n; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos (2.0 * std::numbers::pi * static_cast<double> (i) / static_cast<double> (n)), a = 2.0 * std::numbers::pi * hz * static_cast<double> (i) / rate;
        re += w * x[from + i] * std::cos (a);
        im += w * x[from + i] * std::sin (a);
        sum += w;
    }
    return 2.0 * std::hypot (re, im) / sum;
}
}

namespace
{
struct Case { double stretch, semitones; };
void checkStretches (std::initializer_list<Case> cases)
{
    const auto in = sine (440, 2.0, 44100);
    for (const auto [stretch, semitones] : cases)
    {
        INFO (stretch << " " << semitones);
        const auto out = stretchSample (*in, stretch, semitones);
        REQUIRE (out != nullptr);
        CHECK (out->size() == std::llround (in->size() * stretch));
        CHECK (out->sampleRate == in->sampleRate);
        const auto n = static_cast<std::size_t> (out->size()) / 2, from = n / 2;
        const double want = 440.0 * std::pow (2.0, semitones / 12.0);
        CHECK (amplitudeAt (out->left, want, 44100, from, n) == Approx (0.5).margin (0.02));
        if (semitones != 0) CHECK (amplitudeAt (out->left, 440, 44100, from, n) < 0.02);
        for (float v : out->left) if (! std::isfinite (v) || std::abs (v) > 1.0f) { FAIL ("bad sample"); }
        CHECK (out->left == stretchSample (*in, stretch, semitones)->left);      // the same every time
    }
}
}

TEST_CASE ("stretching changes length without pitch, and pitch without length") { checkStretches ({ { 1.5, 0 }, { 0.75, 0 }, { 1.0, 7 }, { 1.0, -12 }, { 1.25, 3.5 }, { 0.25, 0 }, { 0.5, 12 } }); }
TEST_CASE ("stretching far keeps tones steady") { checkStretches ({ { 3.0, 0 } }); }
TEST_CASE ("stretching and shifting far together keeps tones steady") { checkStretches ({ { 2.0, 24 } }); }

TEST_CASE ("stretching keeps events where they belong")
{
    // Events land where they should.
    auto hit = make (2.0, [] (double t) { return t >= 1.0 && t < 1.05 ? static_cast<float> (0.8 * std::sin (2.0 * std::numbers::pi * 900 * t)) : 0.0f; });
    for (const double stretch : { 0.7, 1.0001, 1.6 })
    {
        const auto out = stretchSample (*hit, stretch, 0);
        double weight = 0, centre = 0;
        for (int i = 0; i < out->size(); ++i) { const double e = std::pow (out->left[static_cast<std::size_t> (i)], 2.0); weight += e; centre += e * i; }
        CHECK (centre / weight / kRate == Approx (1.025 * stretch).margin (0.012));
    }
    const auto tiny = stretchSample (*make (0.002, [] (double) { return 0.5f; }), 2.0, 5);
    CHECK (tiny->size() == 192);
}

TEST_CASE ("clips that fit the tempo keep their bars")
{
    Project p = makeDefaultProject();
    p.clips = Clips {};
    p.bpm = 120;
    AudioRegion a { .source = "x", .name = "x", .fileSeconds = 4.0, .seconds = 4.0 };       // two bars at 120
    const auto fitted = addAudioClip (p, p.tracks[0].id, 0, a), free = addAudioClip (p, p.tracks[1].id, 0, a);
    const auto at = [&] (Id id) -> Clip& { for (auto& c : p.clips.write()) if (c.id == id) return c; throw std::runtime_error ("none"); };
    CHECK (guessBeats (at (fitted).audio, 130) == 8);
    editAudio (p, { fitted }, [&] (AudioRegion& r) { fitToTempo (r, tempoForBeats (r, 8), p.bpm); });
    CHECK (at (fitted).audio.stretch == Approx (1.0));
    CHECK (at (fitted).length == 2 * kBar);
    for (const double bpm : { 60.0, 143.7, 300.0, 20.0, 97.31, 150.0 })
    {
        setTempo (p, bpm);
        CHECK (at (fitted).length == 2 * kBar);
        CHECK (at (fitted).audio.stretch == Approx (120.0 / bpm));
        CHECK (at (free).length == audioTicks (4.0, bpm));
    }
    // Cutting, copying and stretching by hand work in song time.
    const auto right = splitClip (p, fitted, kBar);
    REQUIRE (right != 0);
    CHECK (at (right).audio.offset == Approx (1.6));
    const auto clipboard = Clips { at (right) };
    setTempo (p, 75);
    const auto pasted = pasteClips (p, clipboard, 0);
    CHECK (at (*pasted.begin()).length == kBar);
    CHECK (at (*pasted.begin()).audio.stretch == Approx (1.6));
    CHECK (joinClips (p, { fitted, right }).size() == 1);
    CHECK (at (fitted).length == 2 * kBar);
    stretchClipEnds (p, { fitted }, 2 * kBar);
    CHECK (at (fitted).length == 4 * kBar);
    CHECK (at (fitted).audio.sourceBpm == Approx (240));
    setTempo (p, 120);
    CHECK (at (fitted).length == 4 * kBar);                               // still follows
    editAudio (p, { fitted }, freeFromTempo);
    CHECK (at (fitted).audio.seconds == Approx (4.0));
    CHECK (at (fitted).length == 2 * kBar);
    stretchClipEnds (p, { free }, 100 * kBar);
    CHECK (at (free).audio.stretch == Approx (4.0));

    CHECK (tempoInName ("Funky break 174bpm") == 174);
    CHECK (tempoInName ("loop_128_BPM_dry") == 128);
    CHECK (tempoInName ("bpm") == 0);
    CHECK (tempoInName ("Take 9 bpm") == 0);
}

TEST_CASE ("stretched samples are made in the background, once, and only when wanted")
{
    Stretcher s;
    int news = 0;
    s.onReady = [&] { ++news; };
    const auto file = sine (440, 5.0, 44100);
    const Stretcher::Key a { file, 1.5, 0 }, b { file, 1.6, 0 }, endless { file, 1000, 0 };
    s.want ({ a });
    s.poll();
    CHECK (s.progress (a) == 0.0f);                                      // a slider may still be moving
    s.want ({ b });
    CHECK (s.get (a) == nullptr);
    s.waitUntilReady();
    CHECK (s.status (b) == Stretcher::Status::ready);
    CHECK (news == 1);
    const auto made = s.get (b);
    s.want ({});
    s.want ({ b });
    CHECK (s.get (b) == made);                                           // undo finds it again
    s.want ({ endless });
    CHECK (s.status (endless) == Stretcher::Status::failed);
    CHECK_FALSE (s.busy());
    s.want ({ a });
    s.poll (true);
    s.clear();                                                           // while it works
}

TEST_CASE ("stretched clips play in time before and after they are ready, and exports wait for them")
{
    Studio st;
    auto& s = *st.session;
    const auto f = st.folder.wav ("Loop 100bpm.wav", *sine (440, 4.8, 44100));      // two bars at 100
    std::set<Id> made;
    REQUIRE (s.importAudio ({ f }, st.track(), 0, made).wasOk());
    st.waitForSamples();
    s.setSongMode (true);
    s.store.edit ("Fit", [&] (Project& p) { editAudio (p, made, [&] (AudioRegion& a) { fitToTempo (a, tempoInName (a.name), p.bpm); a.semitones = 12; }); });
    const auto region = [&]() -> const AudioRegion& { return s.project().clips->front().audio; };
    CHECK (s.project().clips->front().length == 2 * kBar);
    CHECK_FALSE (s.clipAudio (region()).ready);
    CHECK (s.stretchProgress (region()).startsWith ("stretching"));
    s.togglePlay();
    st.run (48000);
    CHECK (amplitudeAt (st.heard, 440 * 1.2, kRate, 12000, 24000) > 0.4);         // in time, the pitch is not right yet
    s.stretcher.waitUntilReady();
    CHECK (s.clipAudio (region()).ready);
    CHECK (s.stretchProgress (region()).isEmpty());
    st.run (96000);
    CHECK (amplitudeAt (st.heard, 880, kRate, 72000, 48000) > 0.4);
    CHECK (amplitudeAt (st.heard, 440 * 1.2, kRate, 72000, 48000) < 0.02);
    CHECK (worstStep (st.heard) < 0.09f);                                // the change itself does not click: 0.5 of 880 Hz moves 0.058 per sample
    s.stop();
    st.run (128);

    // The export is asked for while the clip is being made again.
    s.store.edit ("Pitch", [&] (Project& p) { editAudio (p, made, [] (AudioRegion& a) { a.semitones = -12; }); });
    const auto out = st.folder.dir.getChildFile ("out.wav");
    s.startExport (out, 32, RenderRange::song, 1);
    CHECK (s.isExporting());
    s.store.edit ("Later", [&] (Project& p) { editAudio (p, made, [] (AudioRegion& a) { a.semitones = 5; }); });     // not part of the export
    for (int i = 0; i < 3000 && s.isExporting(); ++i) { s.pollExport(); juce::Thread::sleep (5); }
    REQUIRE (out.existsAsFile());
    const auto song = s.samples.load (out.getFullPathName().toStdString());
    CHECK (amplitudeAt (song->left, 220, song->sampleRate, 44100, 44100) > 0.4);
    s.startExport (st.folder.dir.getChildFile ("cancelled.wav"), 32, RenderRange::song, 1);
    s.cancelExport();
    for (int i = 0; i < 1000 && s.isExporting(); ++i) { s.pollExport(); juce::Thread::sleep (5); }
    CHECK_FALSE (st.folder.dir.getChildFile ("cancelled.wav").exists());

    const auto project = st.folder.dir.getChildFile ("Fit/Fit.sonproj");
    REQUIRE (s.save (project).wasOk());
    CHECK (s.clipAudio (region()).sample != nullptr);
    Project loaded;
    REQUIRE (projectFile::load (project, loaded).wasOk());
    const auto& back = loaded.clips->front();                             // text keeps 15 digits, so not to the last bit
    CHECK (back.audio.stretch == Approx (region().stretch));
    CHECK (back.audio.semitones == 5.0);
    CHECK (back.audio.sourceBpm == 100.0);
    CHECK (back.audio.seconds == Approx (region().seconds));
    CHECK (back.length == 2 * kBar);
    s.newProject();
    REQUIRE (s.open (project).wasOk());
    st.waitForSamples();
    s.stretcher.waitUntilReady();
    CHECK (s.clipAudio (region()).ready);
}

TEST_CASE ("bench: stretching three minutes", "[.][bench]")
{
    const auto file = sine (440, 180.0, 44100);
    const auto start = juce::Time::getMillisecondCounterHiRes();
    const auto out = stretchSample (*file, 1.25, 2);
    std::printf ("stretching 3 minutes of stereo to 125%%: %.1f s on one thread\n", (juce::Time::getMillisecondCounterHiRes() - start) / 1000.0);
    CHECK (out != nullptr);
}

// Hidden from normal runs: son_tests "[bench]"

TEST_CASE ("bench: 48 audio clips at once, all at another sample rate", "[.][bench]")
{
    Song s;
    while (s.p.tracks.size() < 48) addTrack (s.p);
    const auto file = sine (220, 25.0, 44100);
    for (std::size_t i = 0; i < 48; ++i)
        editAudio (s.p, { s.add ("a", file, 0, i) }, [] (AudioRegion& a) { a.fadeIn = 2; a.gain = 0.1f; });
    PlanBuilder builder;
    builder.setSampleRate (kRate);
    Engine e;
    e.setSampleRate (kRate);
    e.publish (builder.buildSong (s.p, s.lookup()));
    e.send ({ EngineCommand::Type::play });
    CHECK (benchEngine (e, "48 audio clips", 20) < 2.667);
}

// Hidden from normal runs: set SON_AUDIO to a file, then son_tests "[file]"
TEST_CASE ("an audio file of yours can be read", "[.][file]")
{
    const auto path = juce::SystemStats::getEnvironmentVariable ("SON_AUDIO", {});
    SampleLibrary library;
    const auto info = library.info (juce::File (path));
    REQUIRE (info.has_value());
    const auto data = library.load (path.toStdString());
    REQUIRE (data != nullptr);
    std::printf ("%.2f s, %.0f Hz, %d channels\n", info->seconds, info->sampleRate, info->channels);
    CHECK (static_cast<double> (data->size()) / data->sampleRate == Approx (info->seconds).margin (0.01));
}
