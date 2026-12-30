#include "App.h"
#include "Playlist/ClipOps.h"
#include "Project/ProjectFile.h"
#include "UI/SessionList.h"
#include <catch2/catch_approx.hpp>

using namespace son;

namespace
{
void setTempo (Session& s, double bpm) { s.store.edit ("Tempo " + std::to_string (static_cast<int> (bpm)), [bpm] (Project& p) { p.bpm = bpm; }); }

/** What the user does in the dialog that is open: types, and presses a button. */
void answer (App& app, int button, const juce::String& text = {})
{
    juce::Component::SafePointer window (dynamic_cast<juce::AlertWindow*> (juce::ModalComponentManager::getInstance()->getModalComponent (0)));
    REQUIRE (window != nullptr);
    if (text.isNotEmpty()) window->getTextEditor ("text")->setText (text);
    window->exitModalState (button);
    REQUIRE (app.waitFor ([&] { return window == nullptr; }));    // deleted after it has done its work
}
const int kCommand = juce::ModifierKeys::commandModifier;
}

TEST_CASE ("sessions: everything comes back, and the history goes on where it was")
{
    App app;
    app.main->setSize (1480, 880);
    auto& s = *app.session;
    const auto first = s.pattern();
    Id second = 0;
    s.store.edit ("Add pattern", [&] (Project& p) { second = addPattern (p, "Pont \xc3\xa9t\xc3\xa9"); });
    s.store.edit ("Kick", [&] (Project& p) { p.editPart (first, p.channels[0]->id)->steps[0].on = true; });
    s.store.edit ("Clip", [&] (Project& p) { p.clips.write().push_back ({ p.nextId++, p.tracks[1].id, second, 0, 3840 * 4 }); });
    s.store.edit ("Remove channel", [&] (Project& p) { removeChannel (p, p.channels[3]->id); });
    setTempo (s, 101);
    setTempo (s, 102);
    REQUIRE (s.store.undo());
    const auto before = s.store.timeline();
    REQUIRE (before.states.size() == 7);

    s.selectPattern (second);
    s.selectChannel (s.project().channels[2]->id);
    s.selectMixerTrack (s.project().mixer[4]->id);
    s.setSongMode (true);
    s.engine.metronome = true;
    s.seek (3840 * 2 + 17);
    app.pump (1);
    const auto track = s.project().tracks[2].id;
    REQUIRE (s.setTrackInput (track, { { 1, -1 }, true, true }).wasOk());
    const auto channel = s.channel(), mixerTrack = s.mixerTrack();
    app.main->workspace.show (app.main->pianoRoll, true);
    app.main->workspace.show (app.main->mixer, false);
    app.main->pianoRoll.zoom (2.0, 3, 0);
    app.main->playlist.showSounds (true);
    const auto zoomed = app.main->pianoRoll.view.pixelsPerTick;
    const auto file = sessionFile::fileFor (s.sessionsFolder, "Night");
    CHECK (file == app.dir.getChildFile ("Sessions/Night/Night.sonsession"));
    REQUIRE (s.save (file).wasOk());
    CHECK_FALSE (s.store.isDirty());
    CHECK (file.getParentDirectory().getNumberOfChildFiles (juce::File::findFilesAndDirectories) == 1);

    // Another start of Son.
    app.main.reset();
    app.session.reset();
    Session::Options options { false, app.dir.getChildFile ("settings.xml") };
    app.session = std::make_unique<Session> (options);
    app.main = std::make_unique<MainComponent> (*app.session);
    app.main->setSize (1480, 880);
    auto& n = *app.session;
    REQUIRE (n.open (file).wasOk());
    const auto after = n.store.timeline();
    CHECK (after.now == before.now);
    CHECK (after.names == before.names);
    REQUIRE (after.states.size() == before.states.size());
    for (std::size_t i = 0; i < after.states.size(); ++i)
    {
        auto expected = before.states[i];
        expected.nextId = after.states[i].nextId;               // the highest of all states, see below
        CHECK (after.states[i] == expected);
        CHECK (after.states[i].nextId >= before.states.back().nextId);
        if (i > 0) CHECK (after.states[i].mixer[0].sharesStorageWith (after.states[0].mixer[0]));
    }
    CHECK_FALSE (n.store.isDirty());
    CHECK (n.title() == "Night");
    CHECK (n.pattern() == second);
    CHECK (n.channel() == channel);
    CHECK (n.mixerTrack() == mixerTrack);
    CHECK (n.songMode());
    CHECK (n.engine.metronome);
    app.pump (1);
    CHECK (n.engine.positionTicks() == Catch::Approx (3840 * 2 + 17).margin (1));
    CHECK (n.trackInput (track).inputs.left == 1);
    CHECK_FALSE (n.trackInput (track).armed);                   // opening a session does not switch the microphone on
    CHECK_FALSE (n.trackInput (track).monitor);
    CHECK (app.main->pianoRoll.isVisible());
    CHECK (app.main->workspace.isFront (app.main->pianoRoll));
    CHECK (app.main->rack.isVisible());
    CHECK_FALSE (app.main->mixer.isVisible());
    CHECK (app.main->playlist.sounds.isVisible());
    CHECK (app.main->pianoRoll.view.pixelsPerTick == Catch::Approx (zoomed));
    CHECK (app.main->pianoRoll.view.rowHeight == 17);

    REQUIRE (n.store.redo());
    CHECK (n.project().bpm == 102);
    CHECK (n.store.isDirty());
    REQUIRE (n.store.undo());
    CHECK_FALSE (n.store.isDirty());
    while (n.store.canUndo()) REQUIRE (n.store.undo());
    CHECK (n.project().patterns.size() == 1);
    CHECK (n.project().channels.size() == before.states[0].channels.size());
}

TEST_CASE ("sessions: audio is kept with them, also what only the history uses")
{
    App app;
    auto& s = *app.session;
    const auto outside = app.dir.getChildFile ("outside");
    outside.createDirectory();
    const auto kept = toneFile (outside, "kept.wav", 0.5), removed = toneFile (outside, "removed.wav", 0.7), sample = toneFile (outside, "sample.wav", 0.3);
    std::set<Id> made;
    REQUIRE (s.importAudio ({ kept }, 0, 0, made).wasOk());
    made.clear();
    REQUIRE (s.importAudio ({ removed }, 0, 0, made).wasOk());
    s.addSampler (sample.getFullPathName().toStdString());
    const auto sound = s.project().findSound (removed.getFullPathName().toStdString());
    REQUIRE (sound != nullptr);
    s.store.edit ("Remove audio", [id = sound->id] (Project& p) { removeSound (p, id); });
    REQUIRE (s.project().clips->size() == 1);

    const auto file = sessionFile::fileFor (s.sessionsFolder, "Audio");
    REQUIRE (s.save (file).wasOk());
    REQUIRE (s.save (file).wasOk());                            // again, from its own copies
    CHECK (file.getSiblingFile ("Audio").getNumberOfChildFiles (juce::File::findFiles) == 3);
    REQUIRE (outside.deleteRecursively());
    s.newProject();
    REQUIRE (file.getParentDirectory().moveFileTo (app.dir.getChildFile ("elsewhere")));    // paths are relative
    REQUIRE (s.open (app.dir.getChildFile ("elsewhere/Audio.sonsession")).wasOk());
    CHECK_FALSE (s.status().contains ("without"));
    REQUIRE (s.store.undo());
    REQUIRE (s.project().clips->size() == 2);
    for (auto& c : *s.project().clips) CHECK (juce::File (juce::String::fromUTF8 (c.audio.source.c_str())).existsAsFile());
    CHECK (juce::File (juce::String::fromUTF8 (s.project().channels.back()->sampler.source.c_str())).existsAsFile());
}

TEST_CASE ("sessions: big plugin settings are written once, however long the history")
{
    const juce::ScopedJuceInitialiser_GUI gui;
    const auto dir = juce::File::createTempFile ("son-session");
    ProjectStore store;
    juce::Random random (1);
    std::string settings;
    for (int i = 0; i < 300000; ++i) settings += static_cast<char> ('A' + random.nextInt (26));
    Id id = 0;
    store.edit ("Plugin", [&] (Project& p) { id = addChannel (p, ChannelType::plugin, "Big"); p.editChannel (id)->plugin = { "Big", "Someone", 7, settings }; });
    for (int i = 0; i < 100; ++i) store.edit ("Volume", [&] (Project& p) { p.editChannel (id)->volume = 0.001f * static_cast<float> (i); });
    sessionFile::Content c, back;
    c.timeline = store.timeline();
    const auto file = dir.getChildFile ("S/S.sonsession");
    REQUIRE (sessionFile::save (c, file).wasOk());
    CHECK (file.getSize() < 400000);
    REQUIRE (sessionFile::load (file, back).wasOk());
    REQUIRE (back.timeline.states.size() == 102);
    const auto& a = back.timeline.states[50].findChannel (id)->plugin, &b = back.timeline.states[51].findChannel (id)->plugin;
    CHECK (*a.state == settings);
    CHECK (a.state.sharesStorageWith (b.state));
    CHECK (back.timeline.states[51].findChannel (id)->volume == c.timeline.states[51].findChannel (id)->volume);
    dir.deleteRecursively();
}

TEST_CASE ("sessions: damaged, foreign and newer files are refused and change nothing")
{
    App app;
    auto& s = *app.session;
    setTempo (s, 111);
    const auto good = sessionFile::fileFor (s.sessionsFolder, "Good"), bad = sessionFile::fileFor (s.sessionsFolder, "Bad");
    REQUIRE (s.save (good).wasOk());
    setTempo (s, 112);
    const auto before = s.project();
    juce::MemoryBlock all;
    REQUIRE (good.loadFileAsData (all));
    bad.getParentDirectory().createDirectory();
    const auto refused = [&] { CHECK (s.open (bad).failed()); CHECK (s.project() == before); CHECK (s.projectFile() == good); CHECK (s.store.canUndo()); };
    SECTION ("cut off") { bad.replaceWithData (all.getData(), all.getSize() / 2); refused(); }
    SECTION ("only the first line") { bad.replaceWithText (all.toString().upToFirstOccurrenceOf ("\n", true, false)); refused(); }
    SECTION ("something else") { bad.replaceWithText ("hello"); refused(); }
    SECTION ("not there") { refused(); }
    SECTION ("newer")
    {
        const juce::String line ("{\"format\": \"son-session\", \"version\": 99}\n");
        bad.replaceWithText (line);
        refused();
        CHECK (s.open (bad).getErrorMessage().contains ("newer"));
    }
}

TEST_CASE ("sessions: names become folders that Windows accepts")
{
    const juce::File folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Sessions");
    CHECK (sessionFile::fileFor (folder, "  My: song?. ") == folder.getChildFile ("My song/My song.sonsession"));
    CHECK (sessionFile::fileFor (folder, "..\\up") .isAChildOf (folder));
    for (auto* name : { "", "..", " . ", "???" }) CHECK (sessionFile::fileFor (folder, name) == juce::File());
}

TEST_CASE ("ui: saving asks for a name once, and the list opens the session again")
{
    App app;
    app.main->setSize (1480, 880);
    auto& s = *app.session;
    setTempo (s, 123);
    app.key ('s', kCommand);
    answer (app, 1, "First");
    const auto first = sessionFile::fileFor (s.sessionsFolder, "First");
    CHECK (first.existsAsFile());
    CHECK (s.projectFile() == first);
    CHECK_FALSE (s.store.isDirty());

    setTempo (s, 124);
    app.key ('s', kCommand);                                    // no question this time
    CHECK (juce::ModalComponentManager::getInstance()->getNumModalComponents() == 0);
    CHECK_FALSE (s.store.isDirty());

    // Cancelling saves nothing; another session is replaced only after asking.
    app.key ('s', kCommand | juce::ModifierKeys::shiftModifier);
    answer (app, 0, "Second");
    CHECK (sessionFile::list (s.sessionsFolder).size() == 1);
    app.key ('s', kCommand | juce::ModifierKeys::shiftModifier);
    answer (app, 1, "Second");
    REQUIRE (sessionFile::list (s.sessionsFolder).size() == 2);
    CHECK (s.title() == "Second");

    // A project from its own file becomes a session, and the file stays as it was.
    const auto project = app.dir.getChildFile ("Old/Old.sonproj");
    REQUIRE (s.exportFolder (project).wasOk());
    CHECK (s.title() == "Second");
    const auto text = project.loadFileAsString();
    REQUIRE (s.open (project).wasOk());
    setTempo (s, 99);
    app.key ('s', kCommand);
    answer (app, 1);                                            // its own name is there already
    CHECK (s.projectFile() == sessionFile::fileFor (s.sessionsFolder, "Old"));
    CHECK (project.loadFileAsString() == text);

    SessionList list (s);
    REQUIRE (list.rowCount() == 3);
    if (const auto pictures = juce::SystemStats::getEnvironmentVariable ("SON_SNAPSHOTS", {}); pictures.isNotEmpty())
    {
        const auto file = juce::File (pictures).getChildFile ("sessions.png");
        file.deleteFile();
        juce::FileOutputStream stream (file);
        juce::PNGImageFormat().writeImageToStream (list.createComponentSnapshot (list.getLocalBounds()), stream);
    }
    list.onOpen = [&] (const juce::File& f) { REQUIRE (s.open (f).wasOk()); };
    const auto all = sessionFile::list (s.sessionsFolder);
    for (int i = 0; i < 3; ++i) if (all[static_cast<std::size_t> (i)].file == first) list.open (i);
    CHECK (s.title() == "First");
    CHECK (s.project().bpm == 124);
    CHECK (s.store.undoName() == "Tempo 124");
}

TEST_CASE ("bench: saving and opening a large session", "[.][bench]")
{
    const juce::ScopedJuceInitialiser_GUI gui;
    const auto dir = juce::File::createTempFile ("son-session");
    ProjectStore store;
    store.edit ("Clips", [] (Project& p) { for (int i = 0; i < 5000; ++i) p.clips.write().push_back ({ p.nextId++, p.tracks[static_cast<std::size_t> (i % 30)].id, p.patterns[0]->id, i * 960, 960 }); });
    for (int i = 0; i < 498; ++i) store.edit ("Move", [i] (Project& p) { p.clips.write()[static_cast<std::size_t> (i * 7)].start += 240; });
    sessionFile::Content c, back;
    c.timeline = store.timeline();
    const auto file = dir.getChildFile ("S/S.sonsession");
    const auto start = juce::Time::getMillisecondCounterHiRes();
    REQUIRE (sessionFile::save (c, file).wasOk());
    const auto saved = juce::Time::getMillisecondCounterHiRes();
    REQUIRE (sessionFile::load (file, back).wasOk());
    const auto loaded = juce::Time::getMillisecondCounterHiRes();
    WARN ("500 states of 5000 clips: save " << saved - start << " ms, open " << loaded - saved << " ms, " << file.getSize() / 1024 << " KB");
    CHECK (back.timeline.states.back() == c.timeline.states.back());
    dir.deleteRecursively();
}
