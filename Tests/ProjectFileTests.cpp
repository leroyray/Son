#include "Audio/SampleLibrary.h"
#include "Export/OfflineRenderer.h"
#include "Project/ProjectFile.h"
#include <catch2/catch_test_macros.hpp>

using namespace son;

namespace
{
struct TempFolder
{
    juce::File dir = juce::File::createTempFile ("son-test");
    TempFolder() { dir.createDirectory(); }
    ~TempFolder() { dir.deleteRecursively(); }
};

Project busyProject()
{
    Project p = makeDefaultProject();
    p.bpm = 97.35;
    p.swing = 0.37f;
    p.timeSignature = { 7, 8 };
    const auto first = p.patterns[0]->id, second = addPattern (p, "Pont \xc3\xa9t\xc3\xa9");
    setStepCount (*p.editPattern (second), 48);
    p.editPart (second, p.channels[2]->id)->steps[40] = { true, 0.123456f, 0.7f, -5 };
    auto* part = p.editPart (first, p.channels[7]->id);
    part->usesNotes = true;
    part->notes = { { 13, 777, 61, 0.333333f, 0.9f, true }, { 5000, 240, 72 } };
    auto* c = p.editChannel (p.channels[7]->id);
    p.tracks[1].mute = true; p.tracks[2].height = 77; p.tracks[2].name = "Voix \xc3\xa0 part";
    p.clips.write() = { { p.nextId++, p.tracks[1].id, second, 3840, 7777, 240, true }, { p.nextId++, p.tracks[0].id, first, 0, 960 } };
    p.markers = { { 0, "Intro" }, { 7680, "Drop" } };
    p.loopStart = 960; p.loopEnd = 4800;
    c->pan = -0.4f; c->solo = true; c->synth[syn::cutoff] = 1234.567f; c->synth.noise = noiseNames()[2].first; c->synth.connect (ModSource::lfo2, syn::tune, 0.1f, true);
    return p;
}
}

TEST_CASE ("projects survive a save and load round trip")
{
    TempFolder t;
    const auto file = t.dir.getChildFile ("Song/Song.sonproj");
    auto p = busyProject();
    p.name = "Song";
    REQUIRE (projectFile::save (p, file).wasOk());
    Project loaded;
    REQUIRE (projectFile::load (file, loaded).wasOk());
    CHECK (loaded == p);
    CHECK (file.getParentDirectory().getNumberOfChildFiles (juce::File::findFiles) == 1);   // no temporary left behind
}

TEST_CASE ("damaged, foreign and newer files are refused and leave the target alone")
{
    Project p = makeDefaultProject();
    const auto before = p;
    const auto good = projectFile::toJson (p);
    CHECK (projectFile::fromJson (good.substring (0, good.length() / 2), p).failed());
    CHECK (projectFile::fromJson ("{\"a\":1}", p).failed());
    CHECK (projectFile::fromJson (good.replace ("\"schemaVersion\": 14", "\"schemaVersion\": 99"), p).failed());
    CHECK (projectFile::fromJson (good.replace ("\"id\": 2", "\"id\": 1"), p).failed());
    CHECK (p == before);
}

TEST_CASE ("version 1 projects open with an empty playlist")
{
    auto root = juce::JSON::parse (projectFile::toJson (makeDefaultProject()));
    auto* o = root.getDynamicObject();
    o->setProperty ("schemaVersion", 1);
    for (auto* name : { "tracks", "clips", "markers", "loopStart", "loopEnd" }) o->removeProperty (name);
    Project loaded;
    REQUIRE (projectFile::fromJson (juce::JSON::toString (root), loaded).wasOk());
    CHECK (loaded.tracks.size() == 8);
    CHECK (loaded.clips->empty());
}

TEST_CASE ("clips that point at nothing are dropped on load")
{
    Project p = makeDefaultProject();
    p.clips.write() = { { p.nextId++, p.tracks[0].id, p.patterns[0]->id, 0, 960 }, { p.nextId++, p.tracks[0].id, 9999, 0, 960 }, { p.nextId++, 9999, p.patterns[0]->id, 0, 960 } };
    Project loaded;
    REQUIRE (projectFile::fromJson (projectFile::toJson (p), loaded).wasOk());
    CHECK (loaded.clips->size() == 1);
}

TEST_CASE ("out of range values are clamped on load")
{
    Project p = makeDefaultProject();
    p.bpm = 140;
    Project loaded;
    REQUIRE (projectFile::fromJson (projectFile::toJson (p).replace ("\"bpm\": 140.0", "\"bpm\": 99999.0"), loaded).wasOk());
    CHECK (loaded.bpm == kMaxBpm);
}

TEST_CASE ("exported WAVs reload, and samples are collected into the project")
{
    TempFolder t;
    SampleLibrary library;
    Project p = makeDefaultProject();
    const auto pattern = p.patterns[0]->id;
    p.editPart (pattern, p.channels[0]->id)->steps[0].on = true;
    const auto audio = renderPattern (p, pattern, [&] (const std::string& s) { return library.load (s); }, {});
    const auto wav = t.dir.getChildFile ("outside/loop.wav");
    REQUIRE (wav.getParentDirectory().createDirectory().wasOk());
    for (int bits : { 16, 24, 32 })
    {
        REQUIRE (writeWav (audio, wav, bits).wasOk());
        const auto back = library.load (wav.getFullPathName().toStdString());
        REQUIRE (back != nullptr);
        REQUIRE (back->left.size() == audio.left.size());
        float error = 0;
        for (std::size_t i = 0; i < audio.left.size(); ++i) error = std::max (error, std::abs (back->left[i] - audio.left[i]));
        CHECK (error < 1.0f / 16384.0f);
    }

    p.editChannel (p.channels[0]->id)->sampler.source = wav.getFullPathName().toStdString();
    const auto file = t.dir.getChildFile ("Song/Song.sonproj");
    REQUIRE (projectFile::save (p, file).wasOk());
    CHECK (file.loadFileAsString().contains ("Audio/loop.wav"));
    REQUIRE (wav.deleteFile());
    Project loaded;
    REQUIRE (projectFile::load (file, loaded).wasOk());
    CHECK (library.load (loaded.channels[0]->sampler.source) != nullptr);
}

TEST_CASE ("the demo song opens and renders without clipping")
{
    Project p;
    REQUIRE (projectFile::load (juce::File (juce::String::fromUTF8 (SON_EXAMPLES)).getChildFile ("Night Drive/Night Drive.sonproj"), p).wasOk());
    CHECK (songLength (p) == 32 * p.timeSignature.barTicks());
    SampleLibrary library;
    const auto audio = renderPlan (planForExport (p, RenderRange::song, 0, [&] (const std::string& s) { return library.load (s); }), {});
    CHECK (audio.peak() > 0.2f);
    CHECK (audio.peak() < 0.9f);                                  // its limiter holds -1 dB
    CHECK (p.mixer.size() == 6);
}
