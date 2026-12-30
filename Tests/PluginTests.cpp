#include "Export/OfflineRenderer.h"
#include "Mixer/MixerOps.h"
#include "Playlist/ClipOps.h"
#include "Plugins/PluginBrowser.h"
#include "Plugins/PluginPresets.h"
#include "Project/ProjectFile.h"
#include "UI/Controls.h"
#include "UI/MainComponent.h"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace son;

namespace
{
constexpr double kRate = 48000;
enum { gain, delay, report };                       // the test plugin's parameters

juce::File pluginFolder (const char* kind) { return juce::File (SON_TEST_PLUGINS).getChildFile (kind); }

struct Folder
{
    juce::ScopedJuceInitialiser_GUI gui;
    juce::File dir = juce::File::createTempFile ("son-plugins");
    Folder() { dir.createDirectory(); }
    ~Folder() { dir.deleteRecursively(); }
};

void finish (PluginCatalog& c)
{
    for (int i = 0; i < 3000 && c.isScanning(); ++i) juce::Thread::sleep (10);
    REQUIRE_FALSE (c.isScanning());
    c.poll();
}

/** A project without a window or audio device, with the working test plugin scanned. */
struct Host : Folder
{
    std::unique_ptr<Session> session;
    juce::PluginDescription description;
    Host() { start(); }
    ~Host() { session.reset(); }
    void start (bool withPlugins = true)
    {
        session.reset();
        session = std::make_unique<Session> (Session::Options { false, dir.getChildFile ("settings.xml"), juce::File (SON_SCANNER), juce::FileSearchPath (pluginFolder (withPlugins ? "good" : "none").getFullPathName()), 20000 });
        session->catalog.scan (false);
        finish (session->catalog);
        if (! withPlugins) return;
        REQUIRE (session->catalog.plugins (true).size() == 1);
        description = session->catalog.plugins (true).front();
    }
    [[nodiscard]] const Project& project() const { return session->project(); }
    [[nodiscard]] juce::AudioProcessorParameter& parameter (Id owner, int i) const { return *session->plugins.instance (owner)->plugin().getParameters()[i]; }
    /** What a drag inside the plugin's window does. */
    void turn (Id owner, int i, float value) const
    {
        session->plugins.instance (owner)->windowOpened = true;
        auto& p = parameter (owner, i);
        p.beginChangeGesture();
        p.setValueNotifyingHost (value);
        p.endChangeGesture();
    }
    std::vector<float> pump (int samples) const
    {
        std::vector<float> l (static_cast<std::size_t> (samples)), r (l.size());
        for (int at = 0; at < samples; at += 128)
        {
            float* out[] { l.data() + at, r.data() + at };
            session->engine.process (out, 2, std::min (128, samples - at));
        }
        return l;
    }
    /** Lets edits inside plugins become part of the project, as the timer does. */
    void settle() const
    {
        for (int i = 0; i < 8; ++i) { session->pollPlugins(); juce::Thread::sleep (100); }
    }
};

std::size_t firstSound (const std::vector<float>& x, float level = 1.0e-4f)
{
    return static_cast<std::size_t> (std::find_if (x.begin(), x.end(), [=] (float v) { return std::abs (v) > level; }) - x.begin());
}
SampleLookup impulses()
{
    auto s = std::make_shared<SampleData>();
    s->sampleRate = kRate;
    s->left = s->right = { 1.0f, 0.0f, 0.0f, 0.0f };
    return [s] (const std::string&) { return s; };
}
}

TEST_CASE ("plugins: scanning survives one that crashes and one that hangs")
{
    Folder f;
    const PluginCatalog::Options options { f.dir.getChildFile ("plugins.xml"), juce::File (SON_SCANNER), juce::FileSearchPath (juce::String (SON_TEST_PLUGINS)), 8000 };
    PluginRef ref;
    {
        PluginCatalog c (options);
        CHECK (c.isEmpty());
        c.scan (false);
        finish (c);
        REQUIRE (c.files().size() == 3);
        REQUIRE (c.plugins (true).size() == 1);
        ref = refTo (c.plugins (true).front());
        CHECK (ref.name == "Son Test");
        CHECK (c.find (ref));
        for (auto& file : c.files())
        {
            INFO (file.path << ": " << file.problem);
            if (file.path.contains ("Crash")) CHECK (file.problem.contains ("crashed"));
            if (file.path.contains ("Hang")) CHECK (file.problem.contains ("did not answer"));
        }
    }
    PluginCatalog again (options);                                     // the list is remembered,
    CHECK (again.files().size() == 3);
    CHECK (again.find (ref));
    const auto start = juce::Time::getMillisecondCounter();
    again.scan (false);                                                // and nothing unchanged is opened again
    finish (again);
    CHECK (juce::Time::getMillisecondCounter() - start < 1000);
    CHECK (again.files().size() == 3);
}

TEST_CASE ("plugins: one that took Son down while loading is blocked on the next start")
{
    Folder f;
    const PluginCatalog::Options options { f.dir.getChildFile ("plugins.xml"), juce::File (SON_SCANNER), juce::FileSearchPath (pluginFolder ("good").getFullPathName()), 20000 };
    PluginRef ref;
    juce::String path;
    {
        PluginCatalog c (options);
        c.scan (false);
        finish (c);
        path = c.files().front().path;
        ref = refTo (c.plugins (true).front());
        { const PluginCatalog::LoadGuard fine (c, path); }
    }
    { PluginCatalog c (options); CHECK (c.culprit().isEmpty()); CHECK (c.find (ref)); }
    REQUIRE (f.dir.getChildFile ("plugin-loading.txt").replaceWithText (path));   // as a crash would leave it
    PluginCatalog c (options);
    CHECK (c.culprit() == "Son Test");
    CHECK_FALSE (c.find (ref));
    CHECK (c.problemWith (ref).contains ("blocked"));
    c.unblock (path);
    finish (c);
    CHECK (c.find (ref));
}

TEST_CASE ("plugins: notes reach an instrument on their exact sample and never hang")
{
    Host h;
    auto& s = *h.session;
    const auto id = s.addPluginChannel (h.description);
    REQUIRE (s.plugins.instance (id) != nullptr);
    s.store.edit ("Notes", [&] (Project& p)
    {
        p.bpm = 120;
        p.editMaster().volume = 1;
        p.editChannel (id)->volume = 1;
        auto* part = p.editPart (s.pattern(), id);
        part->usesNotes = true;
        part->notes = { { 960, 480, 60, 1.0f }, { 1200, 480, 60, 1.0f } };   // the second one takes the key over
    });
    s.engine.looping = false;
    s.togglePlay();
    const auto out = h.pump (96000);
    CHECK (firstSound (out) == 24000);
    CHECK (out[24000 + 6100] == Catch::Approx (0.25f).margin (0.01));
    CHECK (std::abs (out[41000]) > 0.2f);                                      // held until the second note ends at 42000
    CHECK (std::abs (out[42001]) < 1.0e-4f);

    s.noteOn (64, 1.0f);                                                       // live, then stopped from the transport
    CHECK (std::abs (h.pump (4800).back()) > 0.2f);
    CHECK (s.engine.voiceCount() == 1);
    s.stop();
    CHECK (std::abs (h.pump (4800).back()) < 1.0e-4f);
    CHECK (s.engine.voiceCount() == 0);
}

TEST_CASE ("plugins: an effect processes, listens to a sidechain and is delay compensated")
{
    Host h;
    auto& s = *h.session;
    Id a = 0, b = 0, trackA = 0, trackB = 0;
    s.store.edit ("Set up", [&] (Project& p)
    {
        p.bpm = 120;
        p.editMaster().volume = 1;
        a = addChannel (p, ChannelType::sampler, "A", "x");
        b = addChannel (p, ChannelType::sampler, "B", "x");
        trackA = addMixerTrack (p, "A");
        trackB = addMixerTrack (p, "B");
        for (auto [c, t] : { std::pair (a, trackA), std::pair (b, trackB) })
        {
            p.editChannel (c)->volume = 1;
            p.editChannel (c)->sampler.env.attack = 0;
            p.editChannel (c)->sampler.envOn = true;
            p.editChannel (c)->mixerTrack = t;
            p.editPart (s.pattern(), c)->steps[4] = { true, 1.0f, 1.0f, 0 };
        }
    });
    s.addPluginEffect (trackA, 0, h.description);
    const auto slot = [&] { return h.project().findMixerTrack (trackA)->slots[0]; };
    const auto plugin = s.plugins.instance (slot().id);
    REQUIRE (plugin != nullptr);
    CHECK (plugin->hasSidechain());
    const auto render = [&]
    {
        return renderPlan (planForExport (h.project(), RenderRange::pattern, s.pattern(), impulses(), kRate, [&] (Id owner) { return s.plugins.instance (owner); }), { kRate, 1, 1.0, 128 });
    };
    CHECK (render().left[24000] == Catch::Approx (2.0f).margin (0.01));
    h.turn (slot().id, gain, 0.5f);                                            // gain 2
    CHECK (render().left[24000] == Catch::Approx (3.0f).margin (0.01));

    s.store.edit ("Mute B", [&] (Project& p) { p.editMixerTrack (trackB)->volume = 0; });
    CHECK (render().left[24000] == Catch::Approx (2.0f).margin (0.01));
    s.store.edit ("Sidechain", [&] (Project& p) { REQUIRE (setSidechain (p, trackA, 0, trackB)); });
    CHECK (render().left[24000] == Catch::Approx (3.0f).margin (0.01));        // B arrives through the plugin's second input
    s.store.edit ("Back", [&] (Project& p) { setSidechain (p, trackA, 0, 0); p.editMixerTrack (trackB)->volume = 1; });

    h.turn (slot().id, delay, 0.625f);                                         // 5000 samples
    plugin->prepare (kRate);
    REQUIRE (plugin->latency() == 5000);
    const auto late = render();
    CHECK (firstSound (late.left) == 24000);                                   // both still arrive together, on time
    CHECK (late.left[24000] == Catch::Approx (3.0f).margin (0.01));
    s.store.edit ("Bypass", [&] (Project& p) { p.editMixerTrack (trackA)->slots[0].bypass = true; });
    CHECK (render().left[24000] == Catch::Approx (2.0f).margin (0.01));

    h.turn (slot().id, delay, 0);
    h.turn (slot().id, report, 0.5f);
    s.store.edit ("On", [&] (Project& p) { p.editMixerTrack (trackA)->slots[0].bypass = false; p.bpm = 90; });
    plugin->prepare (kRate);
    CHECK (render().left[10] == Catch::Approx (0.09f).margin (0.001));         // it is told the tempo
}

TEST_CASE ("plugins: settings changed in the plugin are undone, saved and loaded")
{
    Host h;
    auto& s = *h.session;
    const auto id = s.addPluginChannel (h.description);
    const auto value = [&] { return h.parameter (id, gain).getValue(); };
    const float start = value();
    juce::Thread::sleep (1600);                                                // what happens right after loading is not the user's doing
    h.turn (id, gain, 0.5f);
    h.settle();
    CHECK (s.store.undoName() == "Change Son Test");
    h.turn (id, gain, 0.75f);
    h.settle();
    s.store.undo();
    CHECK (value() == Catch::Approx (0.5f));
    s.store.undo();
    CHECK (value() == Catch::Approx (start));
    CHECK (s.store.undoName() == "Add Son Test");
    s.store.redo();
    CHECK (value() == Catch::Approx (0.5f));

    // Undoing something else leaves the plugin alone, also when its change was only noticed on saving.
    s.store.edit ("Tempo", [] (Project& p) { p.bpm = 99; });
    h.turn (id, gain, 0.25f);
    const auto file = h.dir.getChildFile ("Song/Song.sonproj");
    REQUIRE (s.save (file).wasOk());
    CHECK_FALSE (s.store.isDirty());
    s.store.undo();
    CHECK (h.project().bpm != 99);
    CHECK (value() == Catch::Approx (0.25f));
    s.store.redo();

    // A copy has the same settings and a life of its own.
    s.settlePlugins();
    Id copy = 0;
    s.store.edit ("Clone", [&] (Project& p) { copy = cloneChannel (p, id); });
    CHECK (h.parameter (copy, gain).getValue() == Catch::Approx (0.25f));
    CHECK (s.plugins.instance (copy) != s.plugins.instance (id));

    s.newProject();
    CHECK (s.plugins.instance (id) == nullptr);
    REQUIRE (s.open (file).wasOk());
    CHECK (value() == Catch::Approx (0.25f));
    s.settlePlugins();
    CHECK_FALSE (s.store.isDirty());

    // Without the plugin the project still opens, says so, and keeps the settings.
    const auto before = h.project().findChannel (id)->plugin;
    h.start (false);
    REQUIRE (h.session->open (file).wasOk());
    CHECK (h.session->status().contains ("without Son Test"));
    CHECK (h.session->plugins.problem (id).contains ("not found"));
    h.pump (1000);
    REQUIRE (h.session->save (file).wasOk());
    CHECK (h.project().findChannel (id)->plugin == before);
    h.start();
    REQUIRE (h.session->open (file).wasOk());
    CHECK (value() == Catch::Approx (0.25f));
}

TEST_CASE ("plugins: one that never saves the same way twice does not look like unsaved work")
{
    Host h;
    auto& s = *h.session;
    const auto id = s.addPluginChannel (h.description);
    juce::Thread::sleep (1600);
    h.turn (id, report, 1);
    h.settle();
    const auto file = h.dir.getChildFile ("Song/Song.sonproj");
    REQUIRE (s.save (file).wasOk());
    s.settlePlugins();
    CHECK_FALSE (s.store.isDirty());
    REQUIRE (s.open (file).wasOk());
    s.settlePlugins();
    CHECK_FALSE (s.store.isDirty());
    juce::Thread::sleep (1600);
    h.parameter (id, delay).setValueNotifyingHost (0.5f);                      // the plugin did this itself: its window was never open
    h.settle();
    CHECK_FALSE (s.store.isDirty());
    CHECK (s.store.undoName().empty());
    h.turn (id, gain, 0.5f);                                                   // a real change still counts
    s.settlePlugins();
    CHECK (s.store.isDirty());
}

TEST_CASE ("plugins: an export uses copies with the same settings")
{
    Host h;
    auto& s = *h.session;
    const auto id = s.addPluginChannel (h.description);
    s.store.edit ("Note", [&] (Project& p) { p.editMaster().volume = 1; p.editChannel (id)->volume = 1; p.editPart (s.pattern(), id)->steps[0] = { true, 1.0f, 1.0f, 0 }; });
    h.turn (id, delay, 0.125f);                                                // 1000 samples late, which the export has to cut
    const auto file = h.dir.getChildFile ("out.wav");
    s.startExport (file, 32, RenderRange::pattern, 1);
    for (int i = 0; i < 1000 && s.isExporting(); ++i) { s.pollExport(); juce::Thread::sleep (10); }
    REQUIRE_FALSE (s.isExporting());
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    const std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    REQUIRE (reader != nullptr);
    juce::AudioBuffer<float> audio (2, 4000);
    reader->read (&audio, 0, 4000, 0, true, true);
    CHECK (std::abs (audio.getSample (0, 40)) == Catch::Approx (0.25f).margin (0.01));
}

TEST_CASE ("plugins: automation moves the plugin's own settings and gives them back")
{
    Host h;
    auto& s = *h.session;
    const auto id = s.addPluginChannel (h.description);
    h.turn (id, gain, 0.6f);
    s.store.edit ("Tempo", [] (Project& p) { p.bpm = 120; });
    s.setSongMode (true);
    const auto targets = s.targetsOf (id);
    const auto target = std::find_if (targets.begin(), targets.end(), [&] (auto& t) { const auto info = s.findTarget (t); return info && info->label == "Gain"; });
    REQUIRE (target != targets.end());
    CHECK (target->param.starts_with ("plugin:"));
    CHECK_FALSE (findTarget (h.project(), *target));                       // the plugin has to be there
    Id clip = 0;
    s.store.edit ("Automate", [&] (Project& p)
    {
        clip = addAutomationClip (p, *target, "Gain", 0.0f);
        for (auto& c : p.clips.write()) if (c.id == clip) { c.start = 1920; c.length = 1920; c.automation.write().points = { { 0, 0.0f }, { 1920, 1.0f } }; }
    });
    s.togglePlay();
    (void) h.pump (24000);
    CHECK (h.parameter (id, gain).getValue() == 0.6f);                     // before the clip
    (void) h.pump (48000);
    CHECK (std::abs (h.parameter (id, gain).getValue() - 0.5f) < 0.01f);   // halfway through it
    s.store.edit ("Delete", [&] (Project& p) { eraseClips (p.clips.write(), { clip }); });
    (void) h.pump (1024);
    CHECK (h.parameter (id, gain).getValue() == 0.6f);                     // let go again
}

TEST_CASE ("plugins: windows, slots and the browser")
{
    Host h;
    Look look;
    juce::LookAndFeel::setDefaultLookAndFeel (&look);
    {
        MainComponent main (*h.session);
        main.setVisible (true);
        auto& s = *h.session;
        const auto id = s.addPluginChannel (h.description);
        REQUIRE (main.pluginWindows.find (id) != nullptr);
        CHECK (main.pluginWindows.find (id)->getName() == "Son Test");
        main.pluginWindows.open (id);
        s.store.undo();                                                        // the window goes with its plugin
        CHECK (main.pluginWindows.find (id) == nullptr);
        s.store.redo();
        CHECK (s.plugins.instance (id) != nullptr);

        const auto track = h.project().mixer[1]->id;
        s.selectMixerTrack (track);
        s.addPluginEffect (track, 0, h.description);
        const auto slot = h.project().mixer[1]->slots[0].id;
        CHECK (main.pluginWindows.find (slot) != nullptr);
        s.store.edit ("Move", [&] (Project& p) { moveEffect (p, track, 0, 3); });
        CHECK (h.project().mixer[1]->slots[3].id == slot);                     // a moved plugin stays loaded
        CHECK (main.pluginWindows.find (slot) != nullptr);

        PluginBrowser browser (s);
        REQUIRE (browser.rowCount() == 1);
        const auto channels = h.project().channels.size();
        browser.use (0);
        CHECK (h.project().channels.size() == channels + 1);

        const auto folder = juce::SystemStats::getEnvironmentVariable ("SON_SNAPSHOTS", {});
        const auto picture = [&] (juce::Component& c, const char* name)
        {
            if (folder.isEmpty()) return;
            const auto file = juce::File (folder).getChildFile (juce::String (name) + ".png");
            file.deleteFile();
            juce::FileOutputStream stream (file);
            juce::PNGImageFormat().writeImageToStream (c.createComponentSnapshot (c.getLocalBounds()), stream);
        };
        picture (browser, "plugin-browser");
        picture (main, "plugin-instrument");
        main.mixer.selectRow (4);
        picture (main, "plugin-effect");
        main.keyPressed (juce::KeyPress (juce::KeyPress::F11Key));             // to the front, or closed if it was there
        if (main.mixer.isVisible()) main.keyPressed (juce::KeyPress (juce::KeyPress::F11Key));
        CHECK_FALSE (main.mixer.isVisible());
    }
    {
        MainComponent again (*h.session);                                      // starts without the mixer, as it was left
        CHECK_FALSE (again.mixer.isVisible());
        h.session->newProject();
        h.session->store.markSaved();
    }
    h.session.reset();
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}

TEST_CASE ("plugins: presets keep settings for other projects, and undo takes them back")
{
    Host h;
    auto& s = *h.session;
    auto id = s.addPluginChannel (h.description);
    const auto value = [&] { return h.parameter (id, gain).getValue(); };
    CHECK (s.pluginPresets (id).isEmpty());
    REQUIRE (s.stepPluginPreset (id, 1).wasOk());                              // nothing to step to, nothing happens
    CHECK (s.store.undoName() == "Add Son Test");

    h.turn (id, gain, 0.75f);
    REQUIRE (s.savePluginPreset (id, "Loud").wasOk());                         // without waiting for the change to settle
    h.turn (id, gain, 0.125f);
    REQUIRE (s.savePluginPreset (id, "A/quiet: one").wasOk());                 // what a file cannot be called is left out
    CHECK (s.savePluginPreset (id, "///").failed());
    REQUIRE (s.pluginPresets (id).size() == 2);
    CHECK (s.pluginRef (id)->preset == s.pluginPresets (id)[0].getFileNameWithoutExtension().toStdString());

    h.turn (id, gain, 0.5f);                                                   // not saved anywhere, so undo has to bring it back
    const auto loud = s.pluginPresets (id)[1];
    REQUIRE (s.loadPluginPreset (id, loud).wasOk());
    CHECK (value() == Catch::Approx (0.75f));
    CHECK (s.pluginRef (id)->preset == "Loud");
    s.store.undo();
    CHECK (value() == Catch::Approx (0.5f));
    CHECK (s.pluginRef (id)->preset != "Loud");
    s.store.redo();
    CHECK (value() == Catch::Approx (0.75f));
    REQUIRE (s.stepPluginPreset (id, 1).wasOk());                              // round to the first one
    CHECK (value() == Catch::Approx (0.125f));
    REQUIRE (s.stepPluginPreset (id, -1).wasOk());
    CHECK (value() == Catch::Approx (0.75f));
    h.turn (id, gain, 0.25f);
    REQUIRE (s.savePluginPreset (id, "Loud").wasOk());                         // replaced
    CHECK (s.pluginPresets (id).size() == 2);

    // The project remembers the name, and an effect in another project finds the same presets.
    const auto file = h.dir.getChildFile ("Song/Song.sonproj");
    REQUIRE (s.save (file).wasOk());
    s.newProject();
    REQUIRE (s.open (file).wasOk());
    CHECK (s.pluginRef (id)->preset == "Loud");
    s.newProject();
    s.addPluginEffect (h.project().mixer[1]->id, 0, h.description);
    id = h.project().mixer[1]->slots[0].id;
    REQUIRE (s.pluginPresets (id).size() == 2);
    REQUIRE (s.loadPluginPreset (id, loud).wasOk());
    CHECK (value() == Catch::Approx (0.25f));

    // Files that are something else change nothing.
    const auto before = *s.pluginRef (id);
    auto other = before;
    other.uid += 1;
    other.name = "Another";
    const auto wrong = h.dir.getChildFile ("Wrong.sonplugin");
    REQUIRE (pluginPresets::save (other, wrong).wasOk());
    CHECK (s.loadPluginPreset (id, wrong).getErrorMessage().contains ("belongs to Another"));
    CHECK (pluginPresets::folder (h.dir, other) != pluginPresets::folder (h.dir, before));
    for (const char* text : { "", "{}", "not json" })
    {
        REQUIRE (wrong.replaceWithText (text));
        CHECK (s.loadPluginPreset (id, wrong).failed());
    }
    REQUIRE (wrong.replaceWithText (loud.loadFileAsString().replace ("\"state\": \"", "\"state\": \"!")));
    CHECK (s.loadPluginPreset (id, wrong).getErrorMessage().contains ("damaged"));
    CHECK (s.loadPluginPreset (id, h.dir.getChildFile ("missing.sonplugin")).failed());
    CHECK (*s.pluginRef (id) == before);
    CHECK (s.savePluginPreset (999999, "Nobody").failed());
}

TEST_CASE ("plugins: the window steps through presets and follows undo")
{
    Host h;
    Look look;
    juce::LookAndFeel::setDefaultLookAndFeel (&look);
    {
        MainComponent main (*h.session);
        main.setVisible (true);
        auto& s = *h.session;
        const auto id = s.addPluginChannel (h.description);
        auto* window = main.pluginWindows.find (id);
        REQUIRE (window != nullptr);
        const std::function<juce::Component* (juce::Component&, const juce::String&)> titled = [&] (juce::Component& c, const juce::String& t) -> juce::Component*
        {
            if (c.getTitle() == t) return &c;
            for (auto* child : c.getChildren()) if (auto* hit = titled (*child, t)) return hit;
            return nullptr;
        };
        const auto press = [&] (const char* title)
        {
            auto* b = dynamic_cast<juce::Button*> (titled (*window, title));
            REQUIRE (b != nullptr);
            CHECK (b->getWidth() > 10);
            b->onClick();
        };
        for (const auto& [name, v] : { std::pair ("One", 0.25f), std::pair ("Two", 0.5f) }) { h.turn (id, gain, v); REQUIRE (s.savePluginPreset (id, name).wasOk()); }
        press ("Next plugin preset");
        CHECK (h.parameter (id, gain).getValue() == Catch::Approx (0.25f));
        press ("Previous plugin preset");
        CHECK (h.parameter (id, gain).getValue() == Catch::Approx (0.5f));
        REQUIRE (titled (*window, "Plugin presets") != nullptr);

        // The line of presets sits above the editor, which keeps its own size.
        auto* frame = dynamic_cast<juce::DocumentWindow*> (window)->getContentComponent();
        juce::AudioProcessorEditor* editor = nullptr;
        for (auto* c : frame->getChildren()) if (auto* e = dynamic_cast<juce::AudioProcessorEditor*> (c)) editor = e;
        REQUIRE (editor != nullptr);
        CHECK (editor->getY() >= titled (*window, "Plugin presets")->getBottom());
        CHECK (frame->getHeight() == editor->getBottom());
        editor->setSize (500, 333);                                            // plugins change their size when they like
        CHECK (editor->getHeight() == 333);
        CHECK (frame->getHeight() == editor->getBottom());
        CHECK (frame->getWidth() == 500);
        editor->setSize (100, 120);                                            // narrower than the buttons need
        CHECK (editor->getWidth() == 100);
        CHECK (frame->getWidth() > 200);

        const auto folder = juce::SystemStats::getEnvironmentVariable ("SON_SNAPSHOTS", {});
        if (folder.isNotEmpty())
        {
            editor->setSize (500, 333);
            const auto file = juce::File (folder).getChildFile ("plugin-presets.png");
            file.deleteFile();
            juce::FileOutputStream stream (file);
            juce::PNGImageFormat().writeImageToStream (window->createComponentSnapshot (window->getLocalBounds()), stream);
        }
        s.store.undo(); s.store.undo(); s.store.undo(); s.store.undo(); s.store.undo();   // the window goes with its plugin, and nothing is left listening
        CHECK (main.pluginWindows.find (id) == nullptr);
        s.newProject();
        h.session->store.markSaved();
    }
    h.session.reset();
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}

TEST_CASE ("plugins: edits while playing on another thread")
{
    Host h;
    auto& s = *h.session;
    const auto id = s.addPluginChannel (h.description);
    s.store.edit ("Notes", [&] (Project& p) { fillSteps (*p.editPart (s.pattern(), id), 16, 1); });
    std::atomic<bool> done { false }, finite { true };
    std::atomic<int> blocks { 0 };
    std::thread audio ([&]
    {
        std::array<float, 128> l {}, r {};
        float* out[] { l.data(), r.data() };
        while (! done) { s.engine.process (out, 2, 128); ++blocks; for (float v : l) if (! std::isfinite (v)) finite = false; }
    });
    s.togglePlay();
    const auto track = h.project().mixer[1]->id;
    for (int i = 0; i < 60; ++i)
    {
        if (i % 6 == 0) s.addPluginEffect (track, i / 6 % 3, h.description);
        if (i % 6 == 2) h.turn (id, gain, static_cast<float> (i % 5) * 0.2f);
        if (i % 6 == 3) s.settlePlugins();
        if (i % 6 == 4) s.store.undo();
        if (i % 6 == 5) s.store.edit ("Move", [&] (Project& p) { moveEffect (p, track, 0, 2); });
        juce::Thread::sleep (2);
    }
    done = true;
    audio.join();
    CHECK (finite);
    CHECK (blocks > 100);
}

#if ! defined(__SANITIZE_ADDRESS__)
extern thread_local int heapCalls;                  // EngineTests.cpp counts every allocation in this program
TEST_CASE ("plugins: hosting never touches the heap on the audio thread")
{
    Host h;
    auto& s = *h.session;
    const auto id = s.addPluginChannel (h.description);
    s.addPluginEffect (h.project().mixer[1]->id, 0, h.description);
    s.store.edit ("Notes", [&] (Project& p) { p.editChannel (id)->mixerTrack = p.mixer[1]->id; fillSteps (*p.editPart (s.pattern(), id), 16, 1); });
    s.togglePlay();
    std::array<float, 128> l {}, r {};
    float* out[] { l.data(), r.data() };
    int during = 0;
    for (int i = 0; i < 2000; ++i)
    {
        if (i % 50 == 0) s.noteOn (40 + i / 50 % 12, 0.8f);
        if (i % 50 == 25) s.noteOff (40 + i / 50 % 12);
        heapCalls = 0;
        s.engine.process (out, 2, 128);
        if (i > 20) during += heapCalls;             // the plugin wrapper grows its own lists once, at the first notes
    }
    CHECK (during == 0);
}
#endif

// Hidden from normal runs: son_tests "[installed]" tries every VST3 plugin on this computer,
// or only those whose name contains SON_PLUGIN.
TEST_CASE ("installed plugins load, sound, save and restore", "[.][installed]")
{
    Folder f;
    const auto store = juce::SystemStats::getEnvironmentVariable ("SON_CATALOG", {});
    juce::VST3PluginFormat format;
    PluginCatalog catalog ({ store.isEmpty() ? f.dir.getChildFile ("plugins.xml") : juce::File (store), juce::File (SON_SCANNER), format.getDefaultLocationsToSearch() });
    catalog.scan (false);
    while (catalog.isScanning()) juce::Thread::sleep (50);
    catalog.poll();
    for (auto& file : catalog.files()) if (file.problem.isNotEmpty()) std::printf ("%s: blocked, %s\n", file.path.toRawUTF8(), file.problem.toRawUTF8());
    const auto only = juce::SystemStats::getEnvironmentVariable ("SON_PLUGIN", {});
    for (const bool instrument : { true, false })
        for (auto& d : catalog.plugins (instrument))
        {
            if (only.isNotEmpty() && ! d.name.containsIgnoreCase (only)) continue;
            INFO (d.name);
            const auto clock = [] { return juce::Time::getMillisecondCounterHiRes(); };
            const auto t0 = clock();
            juce::String error;
            const auto p = PluginInstance::create (d, kRate, false, error);
            INFO (error);
            CHECK (p != nullptr);
            if (p == nullptr) continue;
            const auto t1 = clock();
            std::array<float, kMaxSegment> l {}, r {};
            float peak = 0;
            double worst = 0, total = 0;
            int worstAt = 0, late = 0;
            PlayInfo play;
            play.playing = true;
            const int segments = static_cast<int> (4 * kRate / kMaxSegment);
            for (int i = 0; i < segments; ++i)
            {
                for (std::size_t k = 0; k < l.size(); ++k) l[k] = r[k] = instrument ? 0.0f : 0.3f * static_cast<float> (std::sin (0.03 * static_cast<double> (play.samples + static_cast<std::int64_t> (k))));
                if (instrument && i == 50) p->noteOn (60, 0.9f);
                if (instrument && i == segments / 2) p->noteOff (60);
                const auto a = clock();
                p->process (play, nullptr, nullptr, l.data(), r.data(), kMaxSegment);
                const auto took = clock() - a;
                if (took > worst) { worst = took; worstAt = i; }
                if (i > 100 && took > 1.33) ++late;
                total += took;
                for (float v : l) peak = std::max (peak, std::abs (v));
                play.samples += kMaxSegment;
                play.ticks += kMaxSegment * ticksPerSample (play.bpm, kRate);
            }
            const auto saved = p->state();
            const bool repeats = p->state() == saved;
            p->setState (saved);
            const bool same = p->state() == saved;
            std::unique_ptr<juce::AudioProcessorEditor> editor (p->plugin().hasEditor() ? p->plugin().createEditorAndMakeActive() : nullptr);
            std::printf ("%s %s: load %.0f ms, peak %.3f, %.3f ms per 64 samples (worst %.2f at %d of %d, %d late after the first 100, limit 1.33), delay %d, sidechain %d, settings %zu kB, %s when read twice, %s when restored, window %dx%d\n",
                         instrument ? "instrument" : "effect", d.name.toRawUTF8(), t1 - t0, static_cast<double> (peak), total / segments, worst, worstAt, segments, late, p->latency(), p->hasSidechain(),
                         saved.size() / 1024, repeats ? "same" : "different", same ? "same" : "different", editor != nullptr ? editor->getWidth() : 0, editor != nullptr ? editor->getHeight() : 0);
            std::fflush (stdout);
            CHECK (std::isfinite (peak));
            CHECK_FALSE (saved.empty());
        }
}

// Hidden: opens the real windows of installed plugins for a few seconds each, needs SON_CATALOG. For looking at them.
TEST_CASE ("installed plugins show their windows", "[.][windows]")
{
    const juce::ScopedJuceInitialiser_GUI gui;
    const juce::File catalog (juce::SystemStats::getEnvironmentVariable ("SON_CATALOG", {}));
    const auto only = juce::SystemStats::getEnvironmentVariable ("SON_PLUGIN", {});
    REQUIRE (catalog.existsAsFile());
    Session s ({ false, catalog.getSiblingFile ("settings.xml"), juce::File (SON_SCANNER) });
    Look look;
    juce::LookAndFeel::setDefaultLookAndFeel (&look);
    {
        MainComponent main (s);
        juce::DocumentWindow window ("Son test", juce::Colours::black, 0);
        window.setUsingNativeTitleBar (true);
        window.setContentNonOwned (&main, true);
        window.setVisible (true);
        const auto wait = [] (int ms) { juce::Timer::callAfterDelay (ms, [] { juce::MessageManager::getInstance()->stopDispatchLoop(); }); juce::MessageManager::getInstance()->runDispatchLoop(); };
        for (const bool instrument : { true, false })
            for (auto& d : s.catalog.plugins (instrument))
            {
                if (only.isNotEmpty() && ! d.name.containsIgnoreCase (only)) continue;
                INFO (d.name);
                if (instrument) s.addPluginChannel (d); else s.addPluginEffect (s.project().mixer[1]->id, 0, d);
                const auto id = instrument ? s.channel() : s.project().mixer[1]->slots[0].id;
                auto* shown = main.pluginWindows.find (id);
                REQUIRE (shown != nullptr);
                wait (5000);
                std::printf ("%s: window %dx%d, delay %d\n", d.name.toRawUTF8(), shown->getWidth(), shown->getHeight(), s.plugins.instance (id)->latency());
                std::fflush (stdout);
                CHECK (shown->getHeight() > 100);
                main.pluginWindows.close (id);
                wait (300);
                main.pluginWindows.open (id);                                  // again, which some plugins get wrong
                wait (1500);
                CHECK (main.pluginWindows.find (id)->getHeight() > 100);
                std::printf ("last step: %s\n", s.store.undoName().c_str());
                while (s.store.canUndo()) s.store.undo();                      // unloads it with its window open
                CHECK (main.pluginWindows.find (id) == nullptr);
                wait (300);
            }
        window.clearContentComponent();
    }
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}
