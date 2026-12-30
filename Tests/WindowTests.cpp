#include "App.h"
#include "Project/ProjectFile.h"
#include "UI/SynthView.h"
#include "Mixer/MixerOps.h"
#include "Playlist/ClipOps.h"
#include "UI/Dragging.h"
#include <catch2/catch_approx.hpp>

using namespace son;

namespace
{
juce::Rectangle<int> areaOf (App& app, juce::Component& c) { return app.main->getLocalArea (&c, c.getLocalBounds()); }
int rowOf (const BrowserPanel& b, const juce::String& name)
{
    for (std::size_t i = 0; i < b.shown().size(); ++i) if (b.shown()[i].name == name) return static_cast<int> (i);
    return -1;
}
template <typename Panel_> void drop (App& app, Panel_& target, const Dragged& what, juce::Point<int> inside)
{
    const juce::DragAndDropTarget::SourceDetails d (what.description(), &app.main->browser, inside);
    REQUIRE (target.isInterestedInDragSource (d));
    target.itemDragEnter (d);
    target.itemDropped (d);
}
}

TEST_CASE ("windows: time reads as minutes, seconds and hundredths")
{
    CHECK (formatTime (0) == "0:00:00");
    CHECK (formatTime (61.0) == "1:01:00");
    CHECK (formatTime (9.876) == "0:09:87");
    CHECK (formatTime (3725.5) == "62:05:50");
}

TEST_CASE ("windows: a new project has fifteen free mixer tracks")
{
    App app;
    const auto& p = app.session->project();
    REQUIRE (p.mixer.size() == 16);
    for (std::size_t i = 1; i < p.mixer.size(); ++i) CHECK (p.mixer[i]->name == "Insert " + std::to_string (i));
    for (auto& c : p.channels) CHECK (c->mixerTrack == kMasterId);
}

TEST_CASE ("windows: they move, resize, fill, close, come back and are remembered")
{
    App app;
    app.main->setSize (1480, 880);
    app.snapshot ("start");
    auto& rack = app.main->rack;
    const auto home = rack.getBounds();
    CHECK (app.main->playlist.isVisible());
    CHECK (app.main->mixer.isVisible());
    CHECK_FALSE (app.main->pianoRoll.isVisible());
    app.main->workspace.show (rack, true);                    // as a real click would
    auto at = areaOf (app, rack);
    app.drag ({ at.getX() + 60, at.getY() + 14 }, { at.getX() + 160, at.getY() - 46 });
    CHECK (rack.getPosition() == home.getPosition() + juce::Point<int> (100, -60));
    CHECK (rack.getWidth() == home.getWidth());
    at = areaOf (app, rack);
    app.drag ({ at.getRight() - 2, at.getBottom() - 2 }, { at.getRight() + 78, at.getBottom() - 42 });
    CHECK (rack.getWidth() == home.getWidth() + 80);
    CHECK (rack.getHeight() == home.getHeight() - 40);
    const auto placed = rack.getBounds();
    CHECK (app.main->workspace.isFront (rack));

    app.main->workspace.show (app.main->instrument, true);
    CHECK (app.main->workspace.isFront (app.main->instrument));
    app.main->mixer.onMaximise();
    CHECK (app.main->mixer.getBounds() == app.main->workspace.getLocalBounds());
    app.snapshot ("mixer-full");
    app.main->mixer.onMaximise();
    app.main->playlist.onClose();
    CHECK_FALSE (app.main->playlist.isVisible());

    app.main = std::make_unique<MainComponent> (*app.session);         // the next start
    app.main->setSize (1480, 880);
    CHECK (std::abs (app.main->rack.getX() - placed.getX()) <= 1);
    CHECK (std::abs (app.main->rack.getWidth() - placed.getWidth()) <= 1);
    CHECK (app.main->playlist.isVisible());                   // only the playlist, whatever was open before
    CHECK_FALSE (app.main->rack.isVisible());
    CHECK_FALSE (app.main->mixer.isVisible());
    CHECK_FALSE (app.main->instrument.isVisible());
    app.main->workspace.reset();
    CHECK (app.main->rack.getBounds() == home);
    CHECK (app.main->playlist.isVisible());
    CHECK_FALSE (app.main->rack.isVisible());
    CHECK_FALSE (app.main->instrument.isVisible());
}

TEST_CASE ("windows: a start opens only the playlist, down to the bottom")
{
    App app;
    const auto start = [&] (const char* playlist)
    {
        app.main.reset();
        app.session->settings->setValue ("window.playlist", playlist);
        app.session->settings->setValue ("window.rack", "0.2 0.2 0.5 0.5 1 1");
        app.main = std::make_unique<MainComponent> (*app.session);
        app.main->setSize (1480, 880);
        CHECK (app.main->playlist.isVisible());
        for (Panel* p : std::initializer_list<Panel*> { &app.main->rack, &app.main->mixer, &app.main->pianoRoll, &app.main->instrument, &app.main->equalizer }) CHECK_FALSE (p->isVisible());
        CHECK (app.main->playlist.getBottom() == app.main->workspace.getHeight());
        return app.main->playlist.getY() / static_cast<double> (app.main->workspace.getHeight());
    };
    CHECK (std::abs (start ("0.1 0.1 0.7 0.7 1 0") - 0.1) < 0.01);   // its top, left and width are kept
    CHECK (std::abs (app.main->playlist.getWidth() / static_cast<double> (app.main->workspace.getWidth()) - 0.7) < 0.01);
    CHECK (start ("0 0 1 0.55 1 1") == 0.0);
    CHECK (start ("0 0 1 0.975 0 0") == 0.0);
    app.snapshot ("start-playlist");
}

TEST_CASE ("windows: a double-click on a channel's name opens its sampler")
{
    App app;
    app.main->setSize (1480, 880);
    auto* name = findTitled (app.main->rack, "Channel Snare");
    REQUIRE (name != nullptr);
    const auto spot = areaOf (app, *name).getCentre();
    app.drag (spot, spot, juce::ModifierKeys::leftButtonModifier, 2);
    CHECK (app.main->instrument.isVisible());
    CHECK (app.session->project().findChannel (app.session->channel())->name == "Snare");
    app.session->samples.waitUntilLoaded();
    app.snapshot ("sampler");

    auto* wave = findTitled (app.main->instrument, "Sample waveform");
    REQUIRE (wave != nullptr);
    const auto area = areaOf (app, *wave);
    app.drag ({ area.getX() + 1, area.getCentreY() }, { area.getX() + area.getWidth() / 4, area.getCentreY() });
    const auto now = [&]() -> const SamplerParams& { return app.session->project().findChannel (app.session->channel())->sampler; };
    CHECK (std::abs (now().start - 0.25f) < 0.01f);
    app.session->store.undo();
    CHECK (now().start == 0.0f);

    for (auto what : { InstrumentPanel::Shaped::volume, InstrumentPanel::Shaped::panning, InstrumentPanel::Shaped::pitch, InstrumentPanel::Shaped::cutoff })
    {
        app.main->instrument.showShaped (what);
        auto* graph = findTitled (app.main->instrument, "Envelope");
        REQUIRE (graph != nullptr);
        CHECK (graph->getHeight() > 60);
        CHECK (findTitled (app.main->instrument, "LFO")->getHeight() > 50);
    }
    app.snapshot ("sampler-shape");
    auto* keys = findTitled (app.main->instrument, "Root note");
    REQUIRE (keys != nullptr);
    const auto keyboard = areaOf (app, *keys);
    app.drag ({ keyboard.getX() + 2, keyboard.getBottom() - 3 }, { keyboard.getX() + 2, keyboard.getBottom() - 3 });
    CHECK (now().rootNote == 24);
    app.pump (4);
    CHECK (app.session->engine.voiceCount() == 0);               // setting the root makes no sound
}

TEST_CASE ("windows: the sampler's keys play with the right button for as long as it is held")
{
    App app;
    app.main->setSize (1480, 880);
    app.session->samples.waitUntilLoaded();
    const auto id = app.session->addSampler ("builtin:openhat");
    app.session->samples.waitUntilLoaded();
    app.key (juce::KeyPress::F8Key);
    app.main->instrument.showPage (InstrumentPanel::Page::shape);
    REQUIRE (app.waitFor ([&] { return app.session->samples.get ("builtin:openhat") != nullptr; }));
    app.pump (4);
    auto* keys = findTitled (app.main->instrument, "Root note");
    REQUIRE (keys != nullptr);
    const auto event = [&] (float x)
    {
        const juce::Point<float> at (x, static_cast<float> (keys->getHeight()) - 3);
        const auto now = juce::Time::getCurrentTime();
        return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), at, juce::ModifierKeys (juce::ModifierKeys::rightButtonModifier), 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, keys, keys, now, at, now, 1, false);
    };
    const float middle = static_cast<float> (keys->getWidth()) / 2;
    keys->mouseDown (event (middle));
    CHECK (app.pump (8) > 0.01f);
    CHECK (app.session->engine.voiceCount() == 1);
    app.snapshot ("sampler-keys");
    keys->mouseDrag (event (middle + static_cast<float> (keys->getWidth()) / 10));   // on to another key
    app.pump (30);
    CHECK (app.session->engine.voiceCount() == 1);
    keys->mouseUp (event (middle));
    app.pump (30);                                               // 80 ms
    CHECK (app.session->engine.voiceCount() == 0);
    CHECK (app.session->project().findChannel (id)->sampler.rootNote == kMiddleC);
    keys->mouseDown (event (middle));
    app.pump (4);
    app.main->instrument.showPage (InstrumentPanel::Page::sound);   // the keys go away while one is held
    app.pump (30);
    CHECK (app.session->engine.voiceCount() == 0);
    CHECK (findTitled (app.main->instrument, "Time mode") != nullptr);
    app.snapshot ("sampler-sound");
}

TEST_CASE ("windows: changing a sampler envelope turns it on, and its switch turns it off")
{
    App app;
    app.main->setSize (1480, 880);
    const auto id = app.session->addSampler ("builtin:snare");
    app.key (juce::KeyPress::F8Key);
    const auto now = [&]() -> const SamplerParams& { return app.session->project().findChannel (id)->sampler; };
    const auto turn = [&] (const char* title)
    {
        auto* s = dynamic_cast<juce::Slider*> (findTitled (app.main->instrument, title));
        REQUIRE (s != nullptr);
        s->setValue (0.4, juce::sendNotificationSync);
    };
    app.main->instrument.showShaped (InstrumentPanel::Shaped::volume);
    CHECK_FALSE (now().envOn);
    turn ("Volume LFO speed");
    CHECK_FALSE (now().envOn);
    turn ("Volume release");
    CHECK (now().envOn);
    app.session->store.undo();                                   // one step, both changes
    CHECK_FALSE (now().envOn);
    CHECK (now().env == kPlainEnvelope);
    turn ("Volume sustain");
    auto* power = dynamic_cast<juce::Button*> (findTitled (app.main->instrument, "Volume envelope on"));
    REQUIRE (power != nullptr);
    CHECK (power->getToggleState());
    app.snapshot ("sampler-envelope-on");
    power->onClick();
    CHECK_FALSE (now().envOn);
    CHECK (now().env.sustain == 0.4f);                           // the settings stay
    CHECK_FALSE (power->getToggleState());

    auto* graph = findTitled (app.main->instrument, "Envelope");
    const auto area = areaOf (app, *graph);
    const int stage = (area.getWidth() - 14) / 5;
    int x = area.getX() + 7;
    for (; x < area.getRight() && ! now().envOn; x += stage / 6) app.drag ({ x, area.getBottom() - 8 }, { x + 12, area.getBottom() - 8 });
    CHECK (now().envOn);
    app.main->instrument.showShaped (InstrumentPanel::Shaped::pitch);
    CHECK_FALSE (now().pitchMod.envOn);
    turn ("Pitch envelope amount");
    CHECK (now().pitchMod.envOn);
    CHECK_FALSE (now().panMod.envOn);
}

TEST_CASE ("windows: the synth's knobs and envelopes change its sound settings")
{
    App app;
    app.main->setSize (1480, 880);
    const auto& channels = app.session->project().channels;
    const auto lead = std::find_if (channels.begin(), channels.end(), [] (auto& c) { return c->type == ChannelType::synth; });
    REQUIRE (lead != channels.end());
    const Id id = (*lead)->id;
    app.session->selectChannel (id);
    app.key (juce::KeyPress::F8Key);
    REQUIRE (app.main->instrument.isVisible());
    const auto now = [&]() -> const SynthParams& { return app.session->project().findChannel (id)->synth; };
    const auto before = now();
    auto* graph = findTitled (app.main->instrument, "Amp envelope");
    REQUIRE (graph != nullptr);
    CHECK (graph->getHeight() > 50);
    int sliders = 0;
    const std::function<void (juce::Component&)> turn = [&] (juce::Component& c)
    {
        if (auto* s = dynamic_cast<juce::Slider*> (&c); s != nullptr && c.isShowing() == app.main->isShowing())
        {
            const auto undos = app.session->store.canUndo();
            const double old = s->getValue(), target = s->proportionOfLengthToValue (s->valueToProportionOfLength (old) > 0.5 ? 0.2 : 0.8);
            s->setValue (target, juce::sendNotificationSync);
            CHECK (app.session->store.canUndo());
            app.session->store.undo();
            CHECK (app.session->store.canUndo() == undos);
            ++sliders;
        }
        for (int i = 0; i < c.getNumChildComponents(); ++i) turn (*c.getChildComponent (i));
    };
    turn (app.main->instrument);
    CHECK (sliders > 60);
    CHECK (now() == before);
    app.snapshot ("synth");
}

TEST_CASE ("windows: the synth's pages, modulation, presets and wavetable editor")
{
    App app;
    app.main->setSize (1480, 880);
    const auto& channels = app.session->project().channels;
    const auto lead = std::find_if (channels.begin(), channels.end(), [] (auto& c) { return c->type == ChannelType::synth; });
    REQUIRE (lead != channels.end());
    const Id id = (*lead)->id;
    app.session->selectChannel (id);
    app.key (juce::KeyPress::F8Key);
    const auto now = [&]() -> const SynthParams& { return app.session->project().findChannel (id)->synth; };
    auto* view = dynamic_cast<SynthView*> (findTitled (app.main->instrument, "Synth"));
    REQUIRE (view != nullptr);
    const auto press = [&] (const char* title) { auto* b = dynamic_cast<juce::Button*> (findTitled (*view, title)); INFO (title); REQUIRE (b != nullptr); b->onClick(); };

    SECTION ("presets step both ways, and undo brings the old sound back")
    {
        const auto before = now();
        press ("Next preset");
        CHECK_FALSE (now() == before);
        const auto name = now().preset;
        press ("Next preset"); press ("Previous preset");
        CHECK (now().preset == name);
        for (int i = 0; i < 3; ++i) app.session->store.undo();
        CHECK (now() == before);
        SynthParams own = synthPresets()[3].make();
        own.preset = "Mine";
        REQUIRE (app.session->presetsFolder.createDirectory());
        REQUIRE (projectFile::saveSynth (own, app.session->presetsFolder.getChildFile ("Mine.sonsynth")).wasOk());
        for (std::size_t i = 0; i <= synthPresets().size() && now().preset != "Mine"; ++i) press ("Previous preset");
        CHECK (now() == own);
    }
    SECTION ("a modulator joined to a control sounds, shows and goes")
    {
        app.session->store.edit ("Init", [&] (Project& p) { p.editChannel (id)->synth = {}; });
        view->connect (ModSource::lfo1, syn::oscAt (0, syn::osc::position));
        REQUIRE (now().matrix[0].active());
        view->connect (ModSource::lfo1, syn::oscAt (0, syn::osc::unison));       // choices cannot be modulated
        CHECK_FALSE (now().matrix[1].active());
        app.session->noteOn (60, 1);
        float low = 1, high = 0;
        for (int i = 0; i < 100; ++i)
        {
            app.pump (4);
            const float v = app.session->synthEngine (id)->monitor.values[static_cast<std::size_t> (syn::oscAt (0, syn::osc::position))];
            low = std::min (low, v); high = std::max (high, v);
        }
        CHECK (high - low > 0.2f);
        app.snapshot ("synth-modulated");
        app.session->noteOff (60);
        press ("Matrix page");
        app.snapshot ("synth-matrix");
        press ("Line 1 clear");
        CHECK (now().matrix[0] == ModSlot {});
    }
    SECTION ("dropping a modulator on a knob joins them")
    {
        app.session->store.edit ("Init", [&] (Project& p) { p.editChannel (id)->synth = {}; });
        const auto drop = [&] (const char* from, const char* onto)
        {
            auto *source = findTitled (*view, from), *target = findTitled (*view, onto);
            INFO (from << " on " << onto);
            REQUIRE (source != nullptr);
            REQUIRE (target != nullptr);
            const juce::DragAndDropTarget::SourceDetails d ("modulator:lfo1", source, view->getLocalPoint (target, target->getLocalBounds().getCentre()));
            CHECK (view->isInterestedInDragSource (d));
            view->itemDragMove (d);
            view->itemDropped (d);
        };
        drop ("LFO 1", "Filter cutoff");
        CHECK (now().matrix[0].source == ModSource::lfo1);
        CHECK (now().matrix[0].target == syn::cutoff);
        drop ("LFO 1", "Osc A unison");                      // a choice, which cannot be modulated
        CHECK_FALSE (now().matrix[1].active());
        app.session->store.undo();
        CHECK_FALSE (now().matrix[0].active());
    }
    SECTION ("osc C plays its wavetable or a sample")
    {
        app.session->store.edit ("Init", [&] (Project& p) { p.editChannel (id)->synth = {}; });
        const auto shown = [&] (const char* title) { auto* c = findTitled (*view, title); REQUIRE (c != nullptr); return c->isVisible(); };
        CHECK_FALSE (shown ("Osc C sample"));
        CHECK_FALSE (shown ("Osc C sample root note"));
        CHECK (shown ("Osc C wt position"));
        // With the mouse, so that nothing may lie on top of it.
        const auto click = [&] (const char* title)
        {
            auto* c = findTitled (*view, title);
            INFO (title);
            REQUIRE (c != nullptr);
            const auto at = app.main->getLocalArea (c, c->getLocalBounds()).getCentre();
            auto* hit = app.main->getComponentAt (at);
            INFO ((hit != nullptr ? hit->getTitle().toStdString() + " " + typeid (*hit).name() + " " + hit->getBounds().toString().toStdString() : "nothing"));
            CHECK (hit == c);
            app.drag (at, at);
        };
        click ("Osc C plays a sample");
        CHECK (now().samples (2));
        app.snapshot ("synth-sample-empty");
        auto* display = dynamic_cast<SampleDisplay*> (findTitled (*view, "Osc C sample"));
        REQUIRE (display != nullptr);
        CHECK (shown ("Osc C sample root note"));
        CHECK_FALSE (shown ("Osc C wt position"));
        const juce::DragAndDropTarget::SourceDetails d ("sound:builtin:808", app.main.get(), {});
        REQUIRE (display->isInterestedInDragSource (d));
        display->itemDropped (d);
        CHECK (now().sample == "builtin:808");
        CHECK (now().on (syn::oscAt (2, syn::osc::on)));
        app.session->store.edit ("Loop", [&] (Project& p) { p.editChannel (id)->synth[syn::smpAt (syn::smp::loop)] = 1; });
        // The lines can be dragged: the start above, the loop below.
        const auto area = app.main->getLocalArea (display, display->getLocalBounds());
        app.drag ({ area.getX() + 2, area.getY() + 8 }, { area.getX() + area.getWidth() / 5, area.getY() + 8 });
        CHECK (now()[syn::smpAt (syn::smp::start)] == Catch::Approx (0.2).margin (0.03));
        CHECK (now()[syn::smpAt (syn::smp::loopStart)] == 0);
        app.drag ({ area.getX() + 2, area.getBottom() - 8 }, { area.getCentreX(), area.getBottom() - 8 });
        CHECK (now()[syn::smpAt (syn::smp::loopStart)] == Catch::Approx (0.5).margin (0.03));
        app.session->noteOn (60, 1);
        CHECK (app.waitFor ([&] { app.pump (4); return app.session->synthEngine (id)->monitor.samplePlace.load() > 0.2f; }));
        app.pump (4);
        app.snapshot ("synth-sample");
        app.session->noteOff (60);
        for (int i = 0; i < 2; ++i) app.session->store.undo();
        CHECK (now()[syn::smpAt (syn::smp::start)] == 0);
        press ("Osc C plays its wavetable");
        CHECK_FALSE (now().samples (2));
    }
    SECTION ("the window draws fast enough to move")
    {
        const auto start = juce::Time::getMillisecondCounterHiRes();
        for (int i = 0; i < 10; ++i) view->createComponentSnapshot (view->getLocalBounds());
        const auto each = (juce::Time::getMillisecondCounterHiRes() - start) / 10;
        std::cout << "synth window: " << each << " ms for all of it\n";
        CHECK (each < 100);
    }
    SECTION ("effects appear when they are switched on, in their order")
    {
        press ("Effects page");
        CHECK (findTitled (*view, "Reverb size") == nullptr);
        app.session->store.edit ("Effects", [&] (Project& p) { auto& s = p.editChannel (id)->synth; for (auto f : { Fx::reverb, Fx::hyper, Fx::compressor }) s[fxLayout (f).on()] = 1; std::swap (s.fxOrder[0], s.fxOrder[7]); });
        auto *reverb = findTitled (*view, "Reverb size"), *hyper = findTitled (*view, "Hyper / Dimension rate");
        REQUIRE (reverb != nullptr);
        REQUIRE (hyper != nullptr);
        CHECK (reverb->getScreenY() < hyper->getScreenY());
        app.snapshot ("synth-fx");
        press ("Global page");
        app.snapshot ("synth-global");
    }
    SECTION ("the wavetable editor draws, takes formulas and undoes")
    {
        view->editWave (0);
        REQUIRE (app.waitFor ([&] { return findTitled (*view, "Wavetable editor") != nullptr; }));
        auto* editor = dynamic_cast<WaveEditor*> (findTitled (*view, "Wavetable editor"));
        const auto before = now().waves[0];
        CHECK (editor->applyFormula ("sin(w*2*pi", 1).isNotEmpty());
        CHECK (now().waves[0] == before);
        CHECK (editor->applyFormula ("sin(w*2*pi + y*4*sin(w*6*pi))", 16).isEmpty());
        CHECK (cyclesOf (now().waves[0]).size() == 16u * Wavetable::size);
        auto* canvas = findTitled (*editor, "Wave drawing");
        const auto area = app.main->getLocalArea (canvas, canvas->getLocalBounds());
        const auto formula = now().waves[0];
        app.drag (area.getCentre().translated (-60, -20), area.getCentre().translated (60, 30));
        CHECK_FALSE (now().waves[0] == formula);
        app.snapshot ("synth-wavetable");
        app.session->store.undo();
        CHECK (now().waves[0] == formula);
        view->editWave (-1);
        CHECK (app.waitFor ([&] { return findTitled (*view, "Wavetable editor") == nullptr; }));
    }
    SECTION ("shapes: a point is added, moved and taken away")
    {
        auto* shape = findTitled (*view, "LFO 1 shape");
        REQUIRE (shape != nullptr);
        const auto points = [&] { return (*now().shapes)[0].points; };
        const auto area = app.main->getLocalArea (shape, shape->getLocalBounds());
        const auto start = points();
        const auto at = area.getRelativePoint (0.25f, 0.2f);
        app.drag (at, at, juce::ModifierKeys::leftButtonModifier, 2);
        REQUIRE (points().size() == start.size() + 1);
        const auto spot = area.getRelativePoint (0.25f, 0.25f);
        app.drag (spot, spot.translated (0, area.getHeight() / 3));
        CHECK (points()[1].y < 0.6f);
        for (int i = 0; i < 2; ++i) app.session->store.undo();
        CHECK (points() == start);
    }
}

TEST_CASE ("windows: an export shows how far it has come, and can be cancelled")
{
    App app;
    app.main->setSize (1480, 880);
    app.session->samples.waitUntilLoaded();
    app.session->store.edit ("Fill", [&] (Project& p) { fillSteps (*p.editPart (app.session->pattern(), p.channels[0]->id), 16, 4); });
    juce::TemporaryFile file (".wav");
    app.session->startExport (file.getFile(), 16, RenderRange::pattern, 200);
    REQUIRE (app.session->isExporting());
    CHECK (app.waitFor ([&] { return app.session->exportShare() > 0.12f || ! app.session->isExporting(); }, 3000));
    REQUIRE (app.session->isExporting());
    auto* box = findTitled (*app.main, "Export");
    REQUIRE (box != nullptr);
    CHECK (box->isVisible());
    const auto peaks = app.session->exportedPeaks();
    CHECK (peaks[10] > 0.1f);
    CHECK (peaks[250] == 0.0f);
    app.snapshot ("export");
    app.session->cancelExport();
    CHECK (app.waitFor ([&] { return ! app.session->isExporting() && ! box->isVisible(); }));
    CHECK_FALSE (file.getFile().existsAsFile());
}

TEST_CASE ("browser: folders, search, preview and what a double-click does")
{
    App app;
    app.main->setSize (1480, 880);
    auto& browser = app.main->browser;
    const auto folder = app.dir.getChildFile ("My Sounds");
    folder.getChildFile ("Deep").createDirectory();
    toneFile (folder, "zz-tone-a.wav", 0.4);
    toneFile (folder.getChildFile ("Deep"), "zz-tone-b.wav", 0.4);
    folder.getChildFile ("notes.txt").replaceWithText ("not a sound");
    browser.addFolder (folder);
    REQUIRE (app.waitFor ([&] { return rowOf (browser, "zz-tone-a.wav") >= 0; }));
    CHECK (rowOf (browser, "Deep") >= 0);
    CHECK (rowOf (browser, "notes.txt") < 0);
    CHECK (rowOf (browser, "zz-tone-b.wav") < 0);
    browser.showFolder (folder.getChildFile ("Deep"), true);
    CHECK (app.waitFor ([&] { return rowOf (browser, "zz-tone-b.wav") >= 0; }));

    const auto channels = app.session->project().channels.size();
    browser.use (rowOf (browser, "zz-tone-a.wav"));
    REQUIRE (app.session->project().channels.size() == channels + 1);
    CHECK (app.session->project().channels.back()->name == "zz-tone-a");
    CHECK (app.session->channel() == app.session->project().channels.back()->id);
    CHECK (app.session->project().channels.back()->sampler.source == folder.getChildFile ("zz-tone-a.wav").getFullPathName().toStdString());

    app.session->preview (folder.getChildFile ("zz-tone-a.wav").getFullPathName().toStdString());
    CHECK (app.waitFor ([&] { return app.session->previewSource().find ("zz-tone-a") != std::string::npos; }));

    browser.search ("zz-TONE");
    app.waitFor ([&] { return rowOf (browser, "zz-tone-a.wav") >= 0 && rowOf (browser, "zz-tone-b.wav") >= 0; });    // the rest of the disk may take longer
    CHECK (rowOf (browser, "zz-tone-b.wav") >= 0);
    CHECK (rowOf (browser, "zz-tone-a.wav") >= 0);
    browser.search ("snare");
    CHECK (rowOf (browser, "Snare") >= 0);
    app.snapshot ("browser-search");
    browser.search ({});
    for (auto tab : { BrowserPanel::Tab::project, BrowserPanel::Tab::plugins, BrowserPanel::Tab::sounds, BrowserPanel::Tab::starred, BrowserPanel::Tab::all }) { browser.showTab (tab); CHECK_FALSE (browser.shown().empty()); }
    app.session->store.edit ("Pattern", [] (Project& p) { addPattern (p, "Chorus"); });
    REQUIRE (rowOf (browser, "Chorus") >= 0);
    browser.use (rowOf (browser, "Chorus"));
    CHECK (app.session->project().findPattern (app.session->pattern())->name == "Chorus");
}

TEST_CASE ("browser: sounds and patterns dropped on the rack, sampler and playlist")
{
    App app;
    app.main->setSize (1480, 880);
    auto& s = *app.session;
    const auto file = toneFile (app.dir, "Drop.wav", 0.5).getFullPathName();
    const Dragged sound { Dragged::Kind::sound, file };
    auto& rack = app.main->rack;
    auto* name = findTitled (rack, "Channel Snare");
    REQUIRE (name != nullptr);
    const auto channels = s.project().channels.size();
    drop (app, rack, sound, rack.getLocalPoint (name, name->getLocalBounds().getCentre()));      // on a sampler: its new sound
    CHECK (s.project().channels.size() == channels);
    CHECK (s.project().channels[1]->sampler.source == file.toStdString());
    CHECK (s.project().channels[0]->sampler.source == "builtin:kick");
    s.store.undo();
    CHECK (s.project().channels[1]->sampler.source == "builtin:snare");
    drop (app, rack, sound, { rack.getWidth() / 2, rack.getHeight() - 12 });                     // elsewhere: a new channel
    REQUIRE (s.project().channels.size() == channels + 1);
    CHECK (s.project().channels.back()->type == ChannelType::sampler);
    CHECK (s.project().channels.back()->sampler.source == file.toStdString());
    drop (app, rack, { Dragged::Kind::sound, "builtin:clap" }, { rack.getWidth() / 2, rack.getHeight() - 12 });
    CHECK (s.project().channels.size() == channels + 2);

    drop (app, app.main->instrument, sound, { 50, 50 });
    CHECK (s.project().findChannel (s.channel())->sampler.source == file.toStdString());

    auto& playlist = app.main->playlist;
    auto* grid = findTitled (playlist, "Playlist grid");
    REQUIRE (grid != nullptr);
    const auto at = playlist.getLocalPoint (grid, juce::Point<int> (200, PlaylistPanel::topHeight + 60));
    drop (app, playlist, { Dragged::Kind::pattern, juce::String (s.pattern()) }, at);
    REQUIRE (s.project().clips->size() == 1);
    CHECK (s.project().clips->front().start == 2 * 3840);
    CHECK (s.project().clips->front().track == s.project().tracks[1].id);
    drop (app, playlist, sound, at);
    CHECK (s.project().clips->size() == 2);
    CHECK (s.project().clips->back().isAudio());
    CHECK_FALSE (rack.isInterestedInDragSource ({ juce::var ("something else"), &rack, {} }));
}

TEST_CASE ("playlist: a right-click deletes, and the corner button opens the menu")
{
    App app;
    app.main->setSize (1480, 880);
    auto& s = *app.session;
    auto* grid = findTitled (app.main->playlist, "Playlist grid");
    REQUIRE (grid != nullptr);
    const auto file = toneFile (app.dir, "Tone.wav", 3.0);
    s.store.edit ("Clips", [&] (Project& p)
    {
        for (int i = 0; i < 3; ++i) p.clips.write().push_back ({ p.nextId++, p.tracks[0].id, s.pattern(), i * 7680, 7680 });
        AudioRegion a { .source = file.getFullPathName().toStdString(), .name = "Tone", .fileSeconds = 3, .seconds = 3 };
        addAudioClip (p, p.tracks[1].id, 0, a);
    });
    const auto clips = [&] { return s.project().clips->size(); };
    const auto area = areaOf (app, *grid);
    const int top = area.getY() + PlaylistPanel::topHeight, clip = juce::roundToInt (7680 * 0.02);
    const auto spot = [&] (int i, int row) { return juce::Point<int> (area.getX() + i * clip + 60, top + row * 40 + 25); };
    app.drag (spot (1, 0), spot (1, 0), juce::ModifierKeys::rightButtonModifier);
    CHECK (clips() == 3);
    CHECK_FALSE (juce::PopupMenu::dismissAllActiveMenus());
    app.drag (spot (0, 1), spot (0, 1), juce::ModifierKeys::rightButtonModifier);                 // audio too
    CHECK (clips() == 2);
    s.store.undo();
    s.store.undo();
    REQUIRE (clips() == 4);
    app.drag (spot (0, 0), spot (2, 0), juce::ModifierKeys::rightButtonModifier);                 // a stroke is one step
    CHECK (clips() == 1);
    s.store.undo();
    CHECK (clips() == 4);

    const juce::Point<int> corner (area.getX() + clip - 15, top + 8);
    app.drag (corner, corner);
    CHECK (juce::PopupMenu::dismissAllActiveMenus());
    CHECK (clips() == 4);
    app.snapshot ("playlist");
}

TEST_CASE ("playlist: clicking the name of a cut audio clip lets the draw tool make copies of it")
{
    App app;
    app.main->setSize (1480, 880);
    auto& s = *app.session;
    auto* grid = findTitled (app.main->playlist, "Playlist grid");
    REQUIRE (grid != nullptr);
    const auto file = toneFile (app.dir, "Tone.wav", 6.0);
    s.store.edit ("Clips", [&] (Project& p)
    {
        AudioRegion a { .source = file.getFullPathName().toStdString(), .name = "Tone", .fileSeconds = 6, .seconds = 6 };
        addAudioClip (p, p.tracks[0].id, 0, a);
        p.clips.write().push_back ({ p.nextId++, p.tracks[3].id, s.pattern(), 0, 7680 });
    });
    s.samples.get (file.getFullPathName().toStdString());
    s.samples.waitUntilLoaded();
    const auto clips = [&]() -> const Clips& { return *s.project().clips; };
    const auto find = [&] (Id id) { for (auto& c : clips()) if (c.id == id) return c; return Clip(); };
    const auto area = areaOf (app, *grid);
    const int top = area.getY() + PlaylistPanel::topHeight;
    const auto spot = [&] (double bar, int row, int y) { return juce::Point<int> (area.getX() + juce::roundToInt (bar * 3840 * 0.02), top + row * 40 + y); };
    const auto click = [&] (juce::Point<int> p) { app.drag (p, p); };

    app.key ('c');
    click (spot (1, 0, 25));
    REQUIRE (clips().size() == 3);
    const auto slice = clips().back();
    CHECK (slice.start == 3840);
    CHECK (slice.audio.offset > 1.0);
    const auto undoName = s.store.undoName();
    click (spot (1.5, 0, 7));                                               // on the name: picked up, not cut again
    CHECK (clips().size() == 3);
    CHECK (s.store.undoName() == undoName);
    REQUIRE (s.pickedClip().has_value());
    CHECK (*s.pickedClip() == slice);
    app.snapshot ("picked-clip");

    click (spot (4.2, 1, 25));                                              // the draw tool is on now
    REQUIRE (clips().size() == 4);
    auto drawn = clips().back();
    CHECK (drawn.id != slice.id);
    CHECK (drawn.start == 4 * 3840);
    CHECK (drawn.length == slice.length);
    CHECK (drawn.track == s.project().tracks[1].id);
    CHECK (drawn.audio == slice.audio);
    app.drag (spot (8.2, 1, 25), spot (9.2, 2, 25));                        // drawing and moving is one step
    REQUIRE (clips().size() == 5);
    CHECK (clips().back().start == 9 * 3840);
    CHECK (clips().back().track == s.project().tracks[2].id);
    app.snapshot ("drawn-copies");
    s.store.undo();
    CHECK (clips().size() == 4);

    // Copies are clips of their own, and the picked one outlives where it came from.
    s.store.edit ("Reverse", [&] (Project& p) { editAudio (p, { drawn.id }, reverseAudio); });
    CHECK (find (drawn.id).audio.reversed);
    CHECK_FALSE (find (slice.id).audio.reversed);
    s.store.edit ("Delete", [&] (Project& p) { eraseClips (p.clips.write(), { slice.id }); });
    click (spot (6.2, 2, 25));
    CHECK (clips().back().audio == slice.audio);

    // Dragging a clip by its name moves it and picks nothing up.
    const auto last = clips().back().id;
    app.drag (spot (6.5, 2, 7), spot (8.5, 2, 7));
    CHECK (find (last).start == 8 * 3840);
    CHECK (*s.pickedClip() == slice);

    // It follows its file when saving copies that into the project, so the original may go away.
    REQUIRE (s.save (app.dir.getChildFile ("Project/Song.sonproj")).wasOk());
    CHECK (s.pickedClip()->audio.source != slice.audio.source);
    CHECK (s.pickedClip()->audio.source == find (last).audio.source);

    // Choosing a pattern puts it down, even the one that is selected already.
    click (spot (0.5, 3, 25));
    CHECK_FALSE (s.pickedClip().has_value());
    click (spot (8.2, 1, 25));
    CHECK (clips().back().isPattern());
    s.pickClip (find (last));
    REQUIRE (s.pickedClip().has_value());
    s.newProject();
    CHECK_FALSE (s.pickedClip().has_value());
}

TEST_CASE ("playlist: the list of audio clips shows every import and routes it to the mixer")
{
    App app;
    app.main->setSize (1480, 880);
    auto& s = *app.session;
    auto& playlist = app.main->playlist;
    auto& panel = playlist.sounds;
    CHECK (playlist.patterns.isVisible());
    CHECK_FALSE (panel.isVisible());
    app.snapshot ("side-patterns");
    const auto press = [&] (const char* title)
    {
        auto* tab = findTitled (playlist, title);
        REQUIRE (tab != nullptr);
        const auto at = areaOf (app, *tab).getCentre();
        CHECK (app.main->getComponentAt (at) == tab);                                           // not covered by the list
        dynamic_cast<juce::Button*> (tab)->onClick();
    };
    const auto place = playlist.patterns.getBounds();
    press ("Show audio clips (F2)");
    CHECK (panel.isVisible());
    CHECK_FALSE (playlist.patterns.isVisible());
    CHECK (panel.getBounds() == place);                                                         // the same column
    press ("Show patterns (F5)");
    CHECK (playlist.patterns.isVisible());
    CHECK_FALSE (panel.isVisible());
    app.key (juce::KeyPress::F2Key);
    REQUIRE (panel.isVisible());
    std::set<Id> made;
    const auto tone = toneFile (app.dir, "Tone.wav", 3.0), loop = toneFile (app.dir, "Drum loop.wav", 2.0);
    REQUIRE (s.importAudio ({ tone, loop, tone }, 0, 0, made).wasOk());
    s.samples.waitUntilLoaded();
    REQUIRE (s.project().sounds.size() == 2);                                                   // once per file
    const auto sound = s.project().sounds[1].id;

    s.store.edit ("Delete", [&] (Project& p) { std::erase_if (p.clips.write(), [&] (auto& c) { return c.audio.source == p.sounds[0].source; }); });
    CHECK (s.project().sounds.size() == 2);                                                     // still there to use again

    const auto area = areaOf (app, panel);
    const juce::Point<int> route (area.getX() + SoundPanel::routeLeft + 20, area.getY() + 22 + SoundPanel::rowHeight + 28);
    app.drag (route, route);
    CHECK (juce::PopupMenu::dismissAllActiveMenus());
    const auto choose = [&] (const juce::String& text)
    {
        const auto menu = soundRouteMenu (s, sound);
        for (juce::PopupMenu::MenuItemIterator i (menu); i.next();) if (i.getItem().text == text) { i.getItem().action(); return true; }
        return false;
    };
    const auto third = s.project().mixer[3]->id;
    REQUIRE (choose ("3  " + juce::String (s.project().mixer[3]->name)));
    CHECK (s.project().findSound (sound)->routed);
    CHECK (s.project().findSound (sound)->mixerTrack == third);
    CHECK (s.mixerTrack() == third);
    app.snapshot ("audio-list");
    s.store.undo();
    CHECK_FALSE (s.project().findSound (sound)->routed);
    REQUIRE (choose ("New mixer track"));
    CHECK (s.project().mixer.back()->name == "Drum loop");
    CHECK (s.project().findSound (sound)->mixerTrack == s.project().mixer.back()->id);
    REQUIRE (choose ("By playlist track"));
    CHECK_FALSE (s.project().findSound (sound)->routed);

    // Routes and unused sounds survive saving, which copies the files.
    routeSound (s, sound, third);
    const auto file = app.dir.getChildFile ("Project/Song.sonproj");
    REQUIRE (s.save (file).wasOk());
    CHECK (s.project().findSound (sound)->source == s.project().clips->front().audio.source);
    REQUIRE (s.open (file).wasOk());
    REQUIRE (s.project().sounds.size() == 2);
    CHECK (s.project().sounds[1].mixerTrack == third);
    CHECK (juce::File (juce::String (s.project().sounds[0].source)).existsAsFile());

    // The key of the list that is shown hides the column, and the next start remembers the choice.
    CHECK (PlaylistPanel (s).sounds.isVisible());
    app.key (juce::KeyPress::F2Key);
    CHECK_FALSE (panel.isVisible());
    CHECK_FALSE (playlist.patterns.isVisible());
    CHECK_FALSE (findTitled (playlist, "Show patterns (F5)")->isVisible());
    app.key (juce::KeyPress::F5Key);
    CHECK (playlist.patterns.isVisible());
}

TEST_CASE ("playlist: thirty tracks at the start, and the wheel scrolls sideways")
{
    App app;
    app.main->setSize (1480, 880);
    auto& playlist = app.main->playlist;
    REQUIRE (app.session->project().tracks.size() == 30);
    auto* grid = findTitled (playlist, "Playlist grid");
    auto* first = findTitled (playlist, "Track Track 1");
    REQUIRE (grid != nullptr);
    REQUIRE (first != nullptr);
    REQUIRE (findTitled (playlist, "Track Track 30") != nullptr);
    const auto bar = [&] (bool upright) -> juce::ScrollBar&
    {
        juce::ScrollBar* found = nullptr;
        for (auto* c : playlist.getChildren()) if (auto* b = dynamic_cast<juce::ScrollBar*> (c); b != nullptr && b->isVertical() == upright) found = b;
        REQUIRE (found != nullptr);
        return *found;
    };
    const auto turn = [&] (float x, float y, int mods)
    {
        const auto now = juce::Time::getCurrentTime();
        grid->mouseWheelMove ({ juce::Desktop::getInstance().getMainMouseSource(), {}, juce::ModifierKeys (mods), 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, grid, grid, now, {}, now, 1, false }, { x, y, false, false, false });
    };
    const int top = first->getY();
    turn (0, -0.5f, 0);
    const double at = bar (false).getCurrentRangeStart();
    CHECK (at > 0);
    CHECK (first->getY() == top);
    turn (-0.5f, 0, 0);                                                     // a touchpad's sideways swipe
    CHECK (bar (false).getCurrentRangeStart() > at);
    turn (0, 5.0f, 0);
    CHECK (bar (false).getCurrentRangeStart() == 0);
    app.snapshot ("thirty-tracks");
    turn (0, -0.5f, juce::ModifierKeys::shiftModifier);
    CHECK (first->getY() < top);
    CHECK (bar (true).getCurrentRangeStart() > 0);
    CHECK (bar (false).getCurrentRangeStart() == 0);
}

TEST_CASE ("playlist: step lines show once zoomed in, fainter than beats, and those than bars")
{
    App app;
    app.main->setSize (1480, 880);
    auto* grid = findTitled (app.main->playlist, "Playlist grid");
    REQUIRE (grid != nullptr);
    const auto lineAt = [&] (double x)
    {
        const auto image = grid->createComponentSnapshot (grid->getLocalBounds());
        const int y = PlaylistPanel::topHeight + 20;
        const auto at = [&] (int px) { return juce::Image (image).getPixelAt (px, y).getAlpha() / 255.0f * image.getPixelAt (px, y).getBrightness(); };
        return at (juce::roundToInt (x)) - at (juce::roundToInt (x) + 3);
    };
    app.snapshot ("grid-beats");
    CHECK (lineAt (960 * 0.02) > 0.05f);                                    // beats, although it snaps to bars
    CHECK (lineAt (240 * 0.02) < 0.01f);                                    // no room for steps yet
    juce::MouseWheelDetails wheel { 0.0f, 0.75f, false, false, false };
    const auto now = juce::Time::getCurrentTime();
    grid->mouseWheelMove ({ juce::Desktop::getInstance().getMainMouseSource(), {}, juce::ModifierKeys::ctrlModifier, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, grid, grid, now, {}, now, 1, false }, wheel);
    const double ppt = 0.02 * std::exp2 (1.5);
    app.snapshot ("grid-steps");
    const float step = lineAt (240 * ppt), beat = lineAt (960 * ppt), bar = lineAt (3840 * ppt);
    CHECK (step > 0.05f);
    CHECK (beat > step);
    CHECK (bar > beat);
}

TEST_CASE ("pond: the koi swim behind the clips, and can be sent away")
{
    juce::ScopedJuceInitialiser_GUI gui;
    Look look;
    juce::LookAndFeel::setDefaultLookAndFeel (&look);
    {
        Pond pond;
        pond.setSize (900, 360);
        const auto picture = [&] { juce::Image i (juce::Image::ARGB, 900, 360, true, juce::SoftwareImageType()); juce::Graphics g (i); pond.paint (g); return i; };
        const auto different = [] (const juce::Image& a, const juce::Image& b) { int n = 0; for (int y = 0; y < 360; y += 3) for (int x = 0; x < 900; x += 3) n += a.getPixelAt (x, y) != b.getPixelAt (x, y) ? 1 : 0; return n; };
        const auto first = picture();
        for (int i = 0; i < 40; ++i) pond.advance (0.05);
        CHECK (different (first, picture()) > 500);
        for (int i = 0; i < 4000; ++i) pond.advance (0.05);          // they never leave for good
        pond.setSwimming (false);
        const auto empty = picture();
        pond.setSwimming (true);
        CHECK (different (empty, picture()) > 500);
        const auto start = juce::Time::getMillisecondCounterHiRes();
        for (int i = 0; i < 50; ++i) pond.advance (0.05);
        std::printf ("koi: %.2f ms a frame\n", (juce::Time::getMillisecondCounterHiRes() - start) / 50);
        for (auto [w, h] : { std::pair { 1, 1 }, { 5, 300 }, { 700, 7 }, { 40, 40 }, { 200, 900 }, { 900, 360 } })      // any shape will do
        {
            pond.setSize (w, h);
            for (int i = 0; i < 20; ++i) pond.advance (0.05);
        }
        CHECK (different (empty, picture()) > 500);
    }
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}
