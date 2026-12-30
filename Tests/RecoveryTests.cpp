#include "Playlist/ClipOps.h"
#include "Project/ProjectFile.h"
#include "UI/RecoveryList.h"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cstdlib>
#if JUCE_WINDOWS
 #define NOMINMAX
 #define WIN32_LEAN_AND_MEAN
 #include <windows.h>
#endif

using namespace son;
using Catch::Approx;

namespace
{
struct Desk
{
    juce::ScopedJuceInitialiser_GUI gui;
    juce::File dir;
    bool ownsFolder;
    std::unique_ptr<Session> session;
    explicit Desk (juce::File folder = {}) : dir (folder == juce::File() ? juce::File::createTempFile ("son-recovery") : folder), ownsFolder (folder == juce::File()) { dir.createDirectory(); start(); }
    ~Desk() { session.reset(); if (ownsFolder) dir.deleteRecursively(); }
    [[nodiscard]] std::unique_ptr<Session> another (int interval = 0) const
    {
        Session::Options o { false, dir.getChildFile ("settings.xml") };
        o.recordings = dir.getChildFile ("Recordings");
        o.recoveryIntervalMs = interval;
        return std::make_unique<Session> (o);
    }
    void start() { session.reset(); session = another(); }
    /** What the timer does, and then waits for the disk. */
    void tick() const { session->pollRecovery(); session->recovery.waitUntilWritten(); }
    [[nodiscard]] juce::Array<juce::File> files() const { return dir.getChildFile ("Recovery").findChildFiles (juce::File::findFiles, false); }
    [[nodiscard]] juce::File project() const { return dir.getChildFile ("Tune").getChildFile ("Tune.sonproj"); }
};
void setTempo (Session& s, double bpm) { s.store.edit ("Tempo", [bpm] (Project& p) { p.bpm = bpm; }); }

/** Starts this program again to do something in `folder` that ends badly. */
struct Victim
{
    juce::ChildProcess process;
    juce::File folder;
    Victim (const juce::File& f, const char* what) : folder (f)
    {
       #if JUCE_WINDOWS
        _putenv_s ("SON_VICTIM_FOLDER", folder.getFullPathName().toRawUTF8());
       #else
        setenv ("SON_VICTIM_FOLDER", folder.getFullPathName().toRawUTF8(), 1);
       #endif
        REQUIRE (process.start (juce::StringArray { juce::File::getSpecialLocation (juce::File::currentExecutableFile).getFullPathName(), what }));
    }
    ~Victim() { process.kill(); }
    void waitUntilReady() const
    {
        for (int i = 0; i < 600 && ! folder.getChildFile ("ready").exists(); ++i) juce::Thread::sleep (50);
        REQUIRE (folder.getChildFile ("ready").exists());
    }
    void crash()
    {
        folder.getChildFile ("go").create();
        REQUIRE (process.waitForProcessToFinish (30000));
        CHECK (process.getExitCode() != 0);
    }
};
/** Tells the test that everything is on disk, waits for its word, and crashes for real. */
void crashWhenTold (const juce::File& folder)
{
   #if JUCE_WINDOWS
    SetErrorMode (SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
   #endif
    folder.getChildFile ("ready").create();
    for (int i = 0; i < 600 && ! folder.getChildFile ("go").exists(); ++i) juce::Thread::sleep (50);
    volatile int* volatile nowhere = nullptr;
    *nowhere = 1;
}
juce::File victimFolder() { return juce::File (juce::SystemStats::getEnvironmentVariable ("SON_VICTIM_FOLDER", {})); }
}

// Run by the tests below in a process of their own, never by themselves.
TEST_CASE ("victim: editing", "[.victim]")
{
    if (! victimFolder().isDirectory()) return;
    Desk d (victimFolder());
    REQUIRE (d.session->save (d.project()).wasOk());
    setTempo (*d.session, 101);
    d.tick();
    setTempo (*d.session, 173);
    d.tick();
    crashWhenTold (d.dir);
}

TEST_CASE ("victim: recording", "[.victim]")
{
    if (! victimFolder().isDirectory()) return;
    Desk d (victimFolder());
    auto& s = *d.session;
    s.store.edit ("Empty", [] (Project& p) { p.clips = Clips {}; p.bpm = 120; });
    s.engine.countInEnabled = false;
    s.setSongMode (true);
    REQUIRE (s.setTrackInput (s.project().tracks[1].id, { { 0, -1 }, true, false }).wasOk());
    s.seek (1920);                                                       // one second in
    s.toggleRecord();
    std::array<float, 128> l, r, in;
    std::int64_t clock = 0;
    const auto run = [&] (int blocks)
    {
        for (int b = 0; b < blocks; ++b, clock += 128)
        {
            for (int i = 0; i < 128; ++i) in[static_cast<std::size_t> (i)] = static_cast<float> ((clock + i) % 4800) / 9600.0f;
            float* out[] { l.data(), r.data() };
            const float* ins[] { in.data() };
            s.engine.process (out, 2, 128, ins, 1);
        }
    };
    run (8);
    s.pollRecording();
    d.tick();                                                            // at the start of the take, and not again
    run (742);                                                           // 96000 samples in all
    juce::Thread::sleep (1500);                                          // the recorder completes the file every second
    crashWhenTold (d.dir);
}

TEST_CASE ("work that a crash cut off comes back, and the saved project was never touched")
{
    Desk d;
    Victim victim (d.dir, "victim: editing");
    victim.waitUntilReady();
    const auto onDisk = d.project().loadFileAsString();
    CHECK (d.session->recovery.left().empty());                          // the other Son is still running
    CHECK (d.files().size() == 1);
    victim.crash();

    CHECK (d.project().loadFileAsString() == onDisk);
    const auto left = d.session->recovery.left();
    REQUIRE (left.size() == 1);
    CHECK (left[0].title == "Tune");
    CHECK (left[0].project == d.project());
    CHECK_FALSE (Session::savedSince (left[0]));
    REQUIRE (d.session->recover (left[0].id).wasOk());
    CHECK (d.session->project().bpm == 173);
    CHECK (d.session->projectFile() == d.project());
    CHECK (d.session->store.isDirty());
    CHECK (d.project().loadFileAsString() == onDisk);
    CHECK (d.files().size() == 1);                                       // still safe if this one crashes as well
    CHECK (d.session->recovery.left().empty());
    d.tick();
    CHECK (d.files().size() == 1);

    REQUIRE (d.session->save (d.project()).wasOk());
    CHECK (d.files().isEmpty());
    Project saved;
    REQUIRE (projectFile::load (d.project(), saved).wasOk());
    CHECK (saved.bpm == 173);
}

TEST_CASE ("a recording that a crash cut off comes back in its place")
{
    Desk d;
    Victim victim (d.dir, "victim: recording");
    victim.waitUntilReady();
    victim.crash();
    const auto left = d.session->recovery.left();
    REQUIRE (left.size() == 1);
    CHECK (left[0].title == "Untitled");
    REQUIRE (d.session->recover (left[0].id).wasOk());
    const auto& p = d.session->project();
    REQUIRE (p.clips->size() == 1);
    const auto& clip = p.clips->front();
    CHECK (clip.track == p.tracks[1].id);
    CHECK (std::abs (static_cast<double> (clip.start) - 1920.0) < 2.0);
    CHECK (clip.audio.seconds == Approx (2.0).margin (0.02));
    const auto audio = d.session->samples.load (clip.audio.source);
    REQUIRE (audio != nullptr);
    CHECK (audio->size() == 96000);
    float worst = 0;
    for (std::size_t i = 0; i < 96000; ++i) worst = std::max (worst, std::abs (audio->left[i] - static_cast<float> (i % 4800) / 9600.0f));
    CHECK (worst < 1.0e-4f);
}

TEST_CASE ("a recovery copy exists only while something is not saved")
{
    Desk d;
    auto& s = *d.session;
    d.tick();
    CHECK (d.files().isEmpty());
    setTempo (s, 90);
    d.tick();
    CHECK (d.files().size() == 1);
    SECTION ("undone") { s.store.undo(); d.tick(); CHECK (d.files().isEmpty()); }
    SECTION ("discarded for a new project") { s.newProject(); CHECK (d.files().isEmpty()); }
    SECTION ("left on purpose") { d.session.reset(); CHECK (d.files().isEmpty()); }
    SECTION ("saved")
    {
        REQUIRE (s.save (d.project()).wasOk());
        CHECK (d.files().isEmpty());
        d.tick();
        CHECK (d.files().isEmpty());
        setTempo (s, 91);
        d.tick();
        CHECK (d.files().size() == 1);
        SECTION ("discarded for another project") { REQUIRE (s.open (d.project()).wasOk()); CHECK (d.files().isEmpty()); }
        SECTION ("a project that does not open changes nothing") { CHECK (s.open (d.dir.getChildFile ("none.sonproj")).failed()); CHECK (d.files().size() == 1); }
    }
}

TEST_CASE ("changes are written again after a while, not every time")
{
    Desk d;
    const auto s = d.another (400);
    const auto kept = [&]
    {
        s->pollRecovery();
        s->recovery.waitUntilWritten();
        REQUIRE (d.files().size() == 1);
        Project p;
        REQUIRE (projectFile::fromJson (d.files()[0].loadFileAsString().fromFirstOccurrenceOf ("\n", false, false), p).wasOk());
        return p.bpm;
    };
    setTempo (*s, 90);
    CHECK (kept() == 90);
    setTempo (*s, 91);
    CHECK (kept() == 90);
    juce::Thread::sleep (450);
    CHECK (kept() == 91);
    const auto time = d.files()[0].getLastModificationTime();
    juce::Thread::sleep (450);
    kept();
    CHECK (d.files()[0].getLastModificationTime() == time);              // nothing changed, so nothing is written
}

TEST_CASE ("a copy older than the saved project opens as a new project")
{
    Desk d;
    REQUIRE (d.session->save (d.project()).wasOk());
    setTempo (*d.session, 99);
    d.tick();
    const auto text = d.files()[0].loadFileAsString();
    d.session->store.undo();
    d.tick();
    d.dir.getChildFile ("Recovery").getChildFile ("old.recovery").replaceWithText (text);
    d.project().setLastModificationTime (juce::Time::getCurrentTime() + juce::RelativeTime::minutes (1));
    const auto left = d.session->recovery.left();
    REQUIRE (left.size() == 1);
    CHECK (Session::savedSince (left[0]));
    REQUIRE (d.session->recover ("old").wasOk());
    CHECK (d.session->projectFile() == juce::File());
    CHECK (d.session->project().bpm == 99);
}

TEST_CASE ("damaged copies are shown, refused and never in the way")
{
    Desk d;
    setTempo (*d.session, 99);
    d.tick();
    const auto good = d.files()[0].loadFileAsString();
    const auto folder = d.dir.getChildFile ("Recovery");
    folder.getChildFile ("empty.recovery").create();
    folder.getChildFile ("half.recovery").replaceWithText (good.substring (0, good.length() / 2));
    folder.getChildFile ("noise.recovery").replaceWithText ("\x01\x02 nonsense");
    folder.getChildFile ("newer.recovery").replaceWithText (good.replace ("\"version\": 1", "\"version\": 2", false));
    folder.getChildFile ("x_temp1234.recovery").replaceWithText (good.substring (0, 50));
    CHECK (d.session->recovery.left().size() == 4);
    for (auto* id : { "empty", "half", "noise", "newer", "missing" }) { INFO (id); CHECK (d.session->recover (id).failed()); }
    CHECK (d.session->recover ("newer").getErrorMessage().contains ("newer version"));
    CHECK (d.session->project().bpm == 99);                              // the open project stays
    CHECK (d.files().size() == 6);                                       // and nothing was deleted
}

TEST_CASE ("a copy that cannot be written is reported once, and tried again")
{
    Desk d;
    const auto folder = d.dir.getChildFile ("Recovery");
    REQUIRE (folder.replaceWithText ("a file where the folder should be"));
    setTempo (*d.session, 99);
    d.tick();
    d.session->pollRecovery();
    CHECK (d.session->status().contains ("no recovery copy"));
    d.session->setStatus ("fine");
    setTempo (*d.session, 98);
    d.tick();
    d.session->pollRecovery();
    CHECK (d.session->status() == "fine");
    folder.deleteFile();
    setTempo (*d.session, 97);
    d.tick();
    CHECK (d.files().size() == 1);
}

TEST_CASE ("ui: unsaved work is listed, recovered and discarded")
{
    Desk d;
    Look look;
    juce::LookAndFeel::setDefaultLookAndFeel (&look);
    {
        REQUIRE (d.session->save (d.project()).wasOk());
        setTempo (*d.session, 99);
        d.tick();
        const auto text = d.files()[0].loadFileAsString();
        d.session->store.undo();
        d.tick();
        const auto folder = d.dir.getChildFile ("Recovery");
        folder.getChildFile ("a.recovery").replaceWithText (text);
        folder.getChildFile ("b.recovery").replaceWithText (text);
        RecoveryList list (*d.session);
        REQUIRE (list.rowCount() == 2);
        if (const auto pictures = juce::SystemStats::getEnvironmentVariable ("SON_SNAPSHOTS", {}); pictures.isNotEmpty())
        {
            const auto file = juce::File (pictures).getChildFile ("recovery.png");
            file.deleteFile();
            juce::FileOutputStream stream (file);
            juce::PNGImageFormat().writeImageToStream (list.createComponentSnapshot (list.getLocalBounds()), stream);
        }
        list.discardNow ("a");
        CHECK (list.rowCount() == 1);
        CHECK_FALSE (folder.getChildFile ("a.recovery").exists());
        juce::String chosen;
        list.onRecover = [&] (const juce::String& id) { chosen = id; };
        list.recover (0);
        CHECK (chosen == "b");
        CHECK (folder.getChildFile ("b.recovery").exists());
    }
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}

TEST_CASE ("bench: keeping a copy of a large project", "[.][bench]")
{
    Desk d;
    d.session->store.edit ("Large", [] (Project& p)
    {
        const auto pattern = p.patterns[0].write().id;
        for (int i = 0; i < 5000; ++i) 
        {
            Clip c;
            c.id = p.nextId++;
            c.track = p.tracks[static_cast<std::size_t> (i) % p.tracks.size()].id;
            c.pattern = pattern;
            c.start = i * 3840;
            c.length = 3840;
            p.clips.write().push_back (c);
        }
    });
    double worst = 0, disk = 0;
    for (int i = 0; i < 20; ++i)
    {
        setTempo (*d.session, 100 + i);
        const auto start = juce::Time::getMillisecondCounterHiRes();
        d.session->pollRecovery();
        const auto kept = juce::Time::getMillisecondCounterHiRes();
        d.session->recovery.waitUntilWritten();
        worst = std::max (worst, kept - start);
        disk = std::max (disk, juce::Time::getMillisecondCounterHiRes() - kept);
    }
    WARN ("5000 clips, " << d.files()[0].getSize() / 1024 << " KB: at most " << worst << " ms in the window, " << disk << " ms in the background");
}
