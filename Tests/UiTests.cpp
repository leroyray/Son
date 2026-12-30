#include "Mixer/EffectPresets.h"
#include "App.h"
#include "Mixer/MixerOps.h"
#include "Playlist/ClipOps.h"
#include "Project/ProjectFile.h"

using namespace son;

TEST_CASE ("ui: painting steps makes sound, and undo takes back the whole drag")
{
    App app;
    auto* steps = findTitled (app.main->rack, "Steps");
    REQUIRE (steps != nullptr);
    const auto area = app.main->getLocalArea (steps, steps->getLocalBounds());
    app.drag ({ area.getX() + 3, area.getCentreY() }, { area.getRight() - 3, area.getCentreY() });
    int on = 0;
    for (auto& s : app.part (0).steps) on += s.on ? 1 : 0;
    CHECK (on == 16);
    app.key (juce::KeyPress::spaceKey);
    CHECK (app.pump (400) > 0.2f);
    CHECK (app.session->isPlaying());
    app.key (juce::KeyPress::escapeKey);
    app.pump (400);
    CHECK_FALSE (app.session->isPlaying());
    app.key ('z', juce::ModifierKeys::commandModifier);
    CHECK_FALSE (app.session->store.isDirty());
    CHECK_FALSE (app.session->store.canUndo());
}

TEST_CASE ("ui: grey steps past the end make the pattern longer")
{
    CHECK (stepCountToReach (16, 15, 4) == 16);
    CHECK (stepCountToReach (16, 16, 4) == 20);
    CHECK (stepCountToReach (16, 21, 4) == 24);
    CHECK (stepCountToReach (16, 21, 16) == 32);
    CHECK (stepCountToReach (kMaxSteps - 2, kMaxSteps - 1, 4) == kMaxSteps);

    App app;
    app.main->rack.setBounds (0, 0, 1200, 500);
    auto* steps = findTitled (app.main->rack, "Steps");
    REQUIRE (steps != nullptr);
    const auto area = app.main->getLocalArea (steps, steps->getLocalBounds());
    const int width = 30;                                       // the widest a step gets
    REQUIRE (area.getWidth() > 26 * width);
    const auto at = [&] (int i) { return juce::Point<int> (area.getX() + i * width + width / 2, area.getCentreY()); };
    const auto length = [&] { return app.session->project().findPattern (app.session->pattern())->stepCount; };
    const auto lit = [&] { int n = 0; for (auto& s : app.part (0).steps) n += s.on ? 1 : 0; return n; };

    app.drag (at (17), at (17), juce::ModifierKeys::rightButtonModifier);       // nothing there to erase
    CHECK (length() == 16);
    CHECK_FALSE (app.session->store.canUndo());
    app.drag (at (14), at (22));                                // begun inside, stays inside
    CHECK (length() == 16);
    CHECK (lit() == 2);
    app.session->store.undo();

    app.drag (at (17), at (17));
    CHECK (length() == 20);
    CHECK (app.part (0).steps[17].on);
    CHECK (lit() == 1);
    app.snapshot ("rack-longer");
    app.session->store.undo();                                  // the note and the length go together
    CHECK (length() == 16);

    app.drag (at (17), at (17));                                // a double-click arrives as two presses
    app.drag (at (17), at (17), juce::ModifierKeys::leftButtonModifier, 2);
    CHECK (length() == 20);
    CHECK (app.part (0).steps[17].on);
    app.drag (at (17), at (17));                                // later a click removes it as usual
    CHECK_FALSE (app.part (0).steps[17].on);
    app.session->store.undo();
    app.session->store.undo();
    CHECK (length() == 16);

    app.drag (at (16), at (21));                                // painting on past the end
    CHECK (length() == 24);
    CHECK (lit() == 6);
    app.session->store.undo();

    app.session->settings->setValue ("rackGrowsByBar", true);
    app.drag (at (18), at (18));
    CHECK (length() == 32);
    app.session->settings->setValue ("rackGrowsByBar", false);

    // A shorter pattern keeps what it had; a click there adds a note and never removes one.
    app.session->store.edit ("Pattern length", [&] (Project& p) { setStepCount (*p.editPattern (app.session->pattern()), 16); });
    app.drag (at (18), at (18));
    CHECK (length() == 20);
    CHECK (app.part (0).steps[18].on);

    // The wheel moves the steps sideways when all channels fit, and what is clicked is what is under the mouse.
    app.session->store.edit ("Pattern length", [&] (Project& p) { setStepCount (*p.editPattern (app.session->pattern()), 16); });
    app.main->rack.setBounds (0, 0, 560, 500);
    const auto view = app.main->getLocalArea (steps, steps->getLocalBounds());
    const auto now = juce::Time::getCurrentTime();
    juce::MouseWheelDetails wheel {};
    wheel.deltaY = -10.0f;                                      // as far as it goes: one bar past the end
    steps->mouseWheelMove (juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), { 40.0f, 10.0f }, {}, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, steps, steps, now, { 40.0f, 10.0f }, now, 1, false), wheel);
    app.waitFor ([] { return false; }, 5);
    app.drag ({ view.getRight() - 4, view.getCentreY() }, { view.getRight() - 4, view.getCentreY() });
    CHECK (length() == 32);
    CHECK (app.part (0).steps[31].on);
}

TEST_CASE ("ui: drawing, moving and erasing notes in the piano roll")
{
    App app;
    app.key (juce::KeyPress::F7Key);
    app.session->selectChannel (app.session->project().channels[7]->id);
    auto* grid = findTitled (app.main->pianoRoll, "Note grid");
    REQUIRE (grid != nullptr);
    const auto area = app.main->getLocalArea (grid, grid->getLocalBounds());
    const juce::Point<int> spot (area.getX() + 312, area.getY() + 120);
    app.drag (spot, spot);
    REQUIRE (app.part (7).notes.size() == 1);
    const auto first = app.part (7).notes[0];
    CHECK (first.start % 240 == 0);
    app.drag (spot, spot + juce::Point<int> (0, 28));
    CHECK (app.part (7).notes[0].pitch == first.pitch - 2);
    CHECK (app.part (7).notes[0].start == first.start);
    app.key ('d', juce::ModifierKeys::commandModifier);
    CHECK (app.part (7).notes.size() == 2);
    app.key (juce::KeyPress::deleteKey);
    CHECK (app.part (7).notes.size() == 1);
    app.drag (spot + juce::Point<int> (0, 28), spot + juce::Point<int> (0, 28), juce::ModifierKeys::rightButtonModifier);
    CHECK (app.part (7).notes.empty());
    for (int i = 0; i < 5; ++i) app.session->store.undo();
    CHECK_FALSE (app.session->store.isDirty());
    app.pump (2000);
    CHECK (app.session->engine.voiceCount() == 0);        // previews were released
}

TEST_CASE ("ui: a busy project fits every theme and window size")
{
    App app;
    auto& store = app.session->store;
    const auto pattern = app.session->pattern();
    store.edit ("Beat", [&] (Project& p)
    {
        const auto id = [&] (int i) { return p.channels[static_cast<std::size_t> (i)]->id; };
        setStepCount (*p.editPattern (pattern), 32);
        p.editPattern (pattern)->name = "Night drive";
        for (int i = 0; i < 32; i += 8) { p.editPart (pattern, id (0))->steps[static_cast<std::size_t> (i)].on = true; p.editPart (pattern, id (2))->steps[static_cast<std::size_t> (i + 4)].on = true; }
        fillSteps (*p.editPart (pattern, id (3)), 32, 2);
        for (int i = 0; i < 32; i += 4) p.editPart (pattern, id (3))->steps[static_cast<std::size_t> (i + 2)].velocity = 0.4f;
        p.editPart (pattern, id (5))->steps[0].on = p.editPart (pattern, id (5))->steps[11].on = true;
        auto* bass = p.editPart (pattern, id (6));
        bass->usesNotes = true;
        for (int i = 0; i < 16; ++i) bass->notes.push_back ({ i * 480, 360, 45 + (i / 4 % 2) * 3, i % 2 ? 0.6f : 0.95f });
        auto* lead = p.editPart (pattern, id (7));
        lead->usesNotes = true;
        const int tune[] { 69, 72, 76, 74, 72, 69, 67, 72, 76, 79, 77, 76 };
        for (int i = 0; i < 12; ++i) lead->notes.push_back ({ i * 600, 480 + (i % 3) * 120, tune[i], 0.5f + 0.04f * static_cast<float> (i) });
        addPattern (p, "Break");
        addPattern (p, "Outro");
    });
    store.edit ("Arrange", [&] (Project& p)
    {
        const auto t = [&] (int i) { return p.tracks[static_cast<std::size_t> (i)].id; };
        p.clips.write() = { { p.nextId++, t (0), pattern, 0, 7680 * 2 }, { p.nextId++, t (1), pattern, 7680, 7680 }, { p.nextId++, t (2), p.patterns[1]->id, 15360, 7680 },
                            { p.nextId++, t (0), pattern, 23040, 11520, 1920 }, { p.nextId++, t (1), pattern, 23040, 7680, 0, true } };
        p.markers = { { 0, "Intro" }, { 15360, "Break" } };
        p.loopStart = 15360; p.loopEnd = 23040;
        p.tracks[0].name = "Main";
    });
    app.key (juce::KeyPress::F7Key);
    app.session->selectChannel (app.session->project().channels[7]->id);
    app.session->togglePlay();
    CHECK (app.pump (700) > 0.1f);
    for (int i = 0; i < 4; ++i)
    {
        Theme::select (i);
        app.look.refresh();
        app.main->setSize (1480 + i, 880);                 // a new size redraws everything
        app.snapshot (Theme::get().name);
    }
    Theme::select (0);
    app.look.refresh();
    app.main->setSize (1160, 612);
    app.snapshot ("small");
    app.main->setSize (1920, 1040);
    app.key (juce::KeyPress::F1Key);
    app.snapshot ("shortcuts");
    app.key (juce::KeyPress::F1Key);
    app.key (juce::KeyPress::F6Key);                       // comes to the front first, then closes, then opens again
    CHECK (app.main->rack.isVisible());
    app.key (juce::KeyPress::F6Key);
    CHECK_FALSE (app.main->rack.isVisible());
    app.key (juce::KeyPress::F6Key);
    CHECK (app.main->rack.isVisible());

    const auto file = app.dir.getChildFile ("Night/Night.sonproj");
    REQUIRE (app.session->save (file).wasOk());
    CHECK_FALSE (store.isDirty());
    app.session->newProject();
    REQUIRE (app.session->open (file).wasOk());
    CHECK (app.session->project().patterns.size() == 3);
    CHECK (app.session->project().findPattern (app.session->pattern())->name == "Night drive");
    app.session->startExport (app.dir.getChildFile ("mix.wav"), 24, RenderRange::pattern, 2);
    app.finishExport();
    CHECK (app.dir.getChildFile ("mix.wav").getSize() > 1000000);
}

TEST_CASE ("ui: arranging clips in the playlist and playing the song")
{
    App app;
    app.main->setSize (1480, 880);
    auto* grid = findTitled (app.main->playlist, "Playlist grid");
    REQUIRE (grid != nullptr);
    app.session->store.edit ("Kick", [&] (Project& p) { p.editPart (app.session->pattern(), p.channels[0]->id)->steps[0].on = true; });
    const auto area = app.main->getLocalArea (grid, grid->getLocalBounds());
    const int top = area.getY() + PlaylistPanel::topHeight, bar = juce::roundToInt (3840 * 0.02);
    const auto spot = [&] (int bars, int track) { return juce::Point<int> (area.getX() + bars * bar + bar / 2, top + track * 40 + 20); };
    const auto clips = [&]() -> const Clips& { return *app.session->project().clips; };
    const auto trackId = [&] (std::size_t i) { return app.session->project().tracks[i].id; };

    app.drag (spot (1, 0), spot (1, 0));                                    // draw
    REQUIRE (clips().size() == 1);
    CHECK (clips()[0].start == 3840);
    CHECK (clips()[0].length == 3840);
    CHECK (clips()[0].track == trackId (0));
    app.drag (spot (1, 0), spot (3, 2));                                    // move in both directions
    CHECK (clips()[0].start == 3840 * 3);
    CHECK (clips()[0].track == trackId (2));
    app.session->store.undo();                                              // the whole drag is one step
    CHECK (clips()[0].start == 3840);
    CHECK (clips()[0].track == trackId (0));
    const juce::Point<int> edge (area.getX() + 2 * bar - 2, top + 20);
    app.drag (edge, edge + juce::Point<int> (bar, 0));                      // stretch over a repeat
    CHECK (clips()[0].length == 7680);
    app.main->playlist.keyPressed (juce::KeyPress ('d', juce::ModifierKeys::commandModifier, 0));
    REQUIRE (clips().size() == 2);
    CHECK (clips()[1].start == 3840 * 3);

    app.key ('l');
    CHECK (app.session->songMode());
    app.key (juce::KeyPress::spaceKey);
    CHECK (app.pump (600) < 1.0e-4f);                                       // the first bar is empty (642 blocks at 140 BPM)
    CHECK (app.pump (200) > 0.2f);
    CHECK (app.session->patternPosition() >= 0);
    CHECK (app.session->patternPosition() < 3840);
    app.key (juce::KeyPress::escapeKey);
    app.pump (10);

    const juce::Point<int> ruler (area.getX() + bar, area.getY() + 5);
    app.drag (ruler, ruler + juce::Point<int> (2 * bar, 0), juce::ModifierKeys::rightButtonModifier);
    CHECK (app.session->project().loopStart == 3840);
    CHECK (app.session->project().loopEnd == 3840 * 3);

    const auto song = app.dir.getChildFile ("song.wav");
    app.session->startExport (song, 16, RenderRange::song, 1);
    CHECK (app.session->isExporting());
    app.finishExport();
    CHECK (song.getSize() > 10 * 48000 / 2 * 4);
    song.deleteFile();
    app.session->startExport (song, 16, RenderRange::song, 1);
    app.session->cancelExport();
    app.finishExport();
    CHECK_FALSE (song.exists());

    app.drag (spot (1, 0), spot (1, 0), juce::ModifierKeys::leftButtonModifier);
    app.main->playlist.setTool (PlaylistPanel::Tool::erase);
    app.drag (spot (0, 0), spot (5, 0));                                    // one stroke erases both
    CHECK (clips().empty());
    app.session->store.undo();
    CHECK (clips().size() == 2);
}

TEST_CASE ("ui: mixing with strips, slots, the curve and routing")
{
    App app;
    app.main->setSize (1480, 880);
    auto& mixer = app.main->mixer;
    REQUIRE (mixer.isVisible());
    CHECK (app.main->rack.isVisible());
    mixer.setBounds (0, 40, 1200, 720);
    const auto project = [&]() -> const Project& { return app.session->project(); };
    const auto drums = project().mixer[1]->id;
    app.session->store.edit ("Route", [&] (Project& p) { p.editMixerTrack (drums)->name = "Drums"; for (int i = 0; i < 6; ++i) p.editChannel (p.channels[static_cast<std::size_t> (i)]->id)->mixerTrack = drums; });
    const auto area = [&] (const char* title) { auto* c = findTitled (mixer, title); REQUIRE (c != nullptr); return app.main->getLocalArea (c, c->getLocalBounds()); };
    const auto click = [&] (juce::Point<int> p) { app.drag (p, p); };
    const auto track = [&]() -> const MixerTrack& { return *project().findMixerTrack (drums); };

    const auto strip = area ("Mixer track Drums");
    click ({ strip.getX() + 20, strip.getY() + 8 });
    CHECK (app.session->mixerTrack() == drums);
    app.session->store.edit ("Fill", [&] (Project& p)
    {
        fillSteps (*p.editPart (app.session->pattern(), p.channels[0]->id), 16, 4);
        fillSteps (*p.editPart (app.session->pattern(), p.channels[3]->id), 16, 2);
        const EffectType chain[] { EffectType::equalizer, EffectType::compressor, EffectType::saturation, EffectType::delay, EffectType::reverb };
        for (int i = 0; i < 5; ++i) setEffect (p, drums, i, chain[i]);
        const auto space = addMixerTrack (p, "Space");
        addSend (p, drums, space, 0.4f);
        addSend (p, p.mixer[3]->id, space, 0.4f);
        setEffect (p, space, 0, EffectType::reverb);
        for (int i = 0; i < 4; ++i) addMixerTrack (p);
    });
    const auto slots = area ("Effect slots");
    const auto row = [&] (int i, int x) { return juce::Point<int> (slots.getX() + x, slots.getY() + i * MixerPanel::rowHeight + 10); };
    REQUIRE (slots.getHeight() >= 11 * MixerPanel::rowHeight);
    click (row (2, 100));
    auto* threshold = dynamic_cast<juce::Slider*> (findTitled (mixer, "Threshold"));
    REQUIRE (threshold != nullptr);
    CHECK (std::abs (threshold->valueToProportionOfLength (-30.0) - 0.5) < 1e-6);
    click (row (3, slots.getWidth() - 8));                                               // the light bypasses
    CHECK (track().slots[2].bypass);
    app.drag (row (2, 100), row (5, 100));                             // drag to reorder
    CHECK (track().slots[4].type == EffectType::compressor);
    CHECK (track().slots[1].type == EffectType::saturation);
    click (row (1, 100));
    const auto curve = area ("Equalizer curve");
    const auto before = track().slots[0].values;
    const juce::Point<int> bandA (curve.getX() + juce::roundToInt (std::log (500.0 / 20.0) / std::log (1000.0) * curve.getWidth()), curve.getCentreY());
    app.drag (bandA, bandA + juce::Point<int> (40, -30));
    CHECK (track().slots[0].values[eq::aHz] > 600);
    CHECK (track().slots[0].values[eq::aGain] > 6);
    app.session->store.undo();
    CHECK (track().slots[0].values == before);
    app.session->store.redo();

    // The mixer's RESET makes every band flat, leaves the mix alone, and is one undo step.
    app.session->store.edit ("Shape", [&] (Project& p) { auto& s = p.editMixerTrack (drums)->slots[0]; s.values[eq::eGain] = 5.0f; s.values[eq::lowCut] = 200.0f; s.mix = 0.5f; });
    const auto shaped = track().slots[0].values;
    const auto reset = area ("Make every band flat");
    click ({ reset.getRight() - 20, reset.getCentreY() });
    CHECK (track().slots[0].values == defaultValues (EffectType::equalizer));
    CHECK (track().slots[0].mix == 0.5f);
    app.session->store.undo();
    CHECK (track().slots[0].values == shaped);
    app.session->store.undo();

    app.key (juce::KeyPress::spaceKey);
    CHECK (app.pump (800) > 0.1f);
    CHECK (app.session->takeTrackPeaks (drums).first > 0.1f);
    CHECK (app.session->takeTrackPeaks (project().mixer[16]->id).first > 0.001f);
    app.snapshot ("mixer");

    // The meters keep the loudest peak until it is clicked.
    app.pump (40);
    mixer.takeLevels();
    auto* metered = findTitled (mixer, "Mixer track Drums");
    REQUIRE (metered != nullptr);
    CHECK (metered->getDescription().startsWith ("Peak "));
    app.snapshot ("mixer-levels");
    {
        const int now = Theme::index();
        for (int i = 0; i < static_cast<int> (Theme::all().size()); ++i) { Theme::select (i); app.snapshot (("mixer-levels-" + juce::String (i)).toRawUTF8()); }
        Theme::select (now);
    }
    click ({ strip.getCentreX(), strip.getY() + 26 });
    CHECK (metered->getDescription().isEmpty());
    app.session->store.edit ("Loud", [&] (Project& p) { p.editMixerTrack (drums)->volume = kMaxFader; p.editMaster().volume = kMaxFader; });
    app.pump (400);
    mixer.takeLevels();
    CHECK (findTitled (mixer, "Mixer track Master")->getDescription().startsWith ("Peak +"));
    app.snapshot ("mixer-clipped");
    app.session->store.undo();
    CHECK (meterShare (-60.0f) == 0.0f);
    CHECK (std::abs (meterShare (0.0f) - 60.0f / 66.0f) < 1e-6f);
    CHECK (meterShare (20.0f) == 1.0f);

    // The equalizer's own window works on the same effect, and sees what the track plays.
    std::array<float, TrackScope::size> heard {};
    app.session->watchTrackScope (drums, true);
    app.pump (200);
    REQUIRE (app.session->readTrackScope (drums, heard));
    CHECK (std::any_of (heard.begin(), heard.end(), [] (float v) { return std::abs (v) > 0.01f; }));
    app.drag (row (1, 100), row (1, 100), juce::ModifierKeys::leftButtonModifier, 2);
    auto& window = app.main->equalizer;
    REQUIRE (window.isVisible());
    window.setVisible (false);
    juce::Component* open = nullptr;
    const std::function<void (juce::Component&)> look = [&] (juce::Component& c)
    {
        if (auto* b = dynamic_cast<CharButton*> (&c); b != nullptr && b->getTooltip() == "Open the equalizer's window") open = b;
        for (int i = 0; i < c.getNumChildComponents(); ++i) look (*c.getChildComponent (i));
    };
    look (mixer);
    REQUIRE (open != nullptr);
    click (app.main->getLocalPoint (open, juce::Point<int> (open->getWidth() - 20, open->getHeight() / 2)));
    REQUIRE (window.isVisible());
    auto* fifth = dynamic_cast<juce::Slider*> (findTitled (window, "Equalizer band 5 gain"));
    auto* main = dynamic_cast<juce::Slider*> (findTitled (window, "Equalizer main level"));
    REQUIRE (fifth != nullptr);
    REQUIRE (main != nullptr);
    fifth->setValue (-6.0, juce::sendNotificationSync);
    main->setValue (3.0, juce::sendNotificationSync);
    CHECK (track().slots[0].values[eq::bGain] == -6.0f);
    CHECK (track().slots[0].values[eq::output] == 3.0f);
    auto* big = findTitled (window, "Equalizer curve");
    REQUIRE (big != nullptr);
    CHECK (app.pump (300) > 0.01f);
    app.snapshot ("equalizer");
    window.setVisible (false);
    window.setVisible (true);
    app.session->store.undo();
    app.session->store.undo();
    window.setVisible (false);
    click (row (0, 100));
    app.snapshot ("mixer-routing");
    app.main->setSize (1160, 612);
    app.pump (40);
    mixer.takeLevels();
    app.snapshot ("mixer-small");
    app.main->setSize (1480, 880);

    app.session->store.edit ("Gone", [&] (Project& p) { removeMixerTrack (p, drums); });
    CHECK (app.session->mixerTrack() == kMasterId);
    CHECK (project().channels[0]->mixerTrack == kMasterId);
    app.session->store.undo();
    app.session->selectMixerTrack (drums);
    const auto mix = track().slots[0].mix;
    mixer.setBounds (0, 40, 1200, 720);
    const auto knob = row (1, slots.getWidth() - 32);                  // beside the light
    app.drag (knob, knob + juce::Point<int> (0, 60));
    CHECK (track().slots[0].mix < mix - 0.3f);
    app.session->store.undo();
    CHECK (track().slots[0].mix == mix);
    CHECK (findTitled (app.main->rack, "Mixer track") != nullptr);
}

TEST_CASE ("ui: every built-in effect keeps presets of the user's own")
{
    App app;
    auto& s = *app.session;
    const auto track = s.project().mixer[1]->id;
    const auto slot = [&]() -> const EffectSlot& { return s.project().mixer[1]->slots[0]; };
    const auto items = [&] (juce::Component& button)
    {
        std::vector<juce::PopupMenu::Item> found;
        const auto menu = effectPresetFiles::menu (s, track, slot().id, button);
        for (juce::PopupMenu::MenuItemIterator i (menu); i.next();) found.push_back (i.getItem());
        return found;
    };
    const auto choose = [&] (juce::Component& button, const juce::String& text)
    {
        for (auto& i : items (button)) if (i.text == text) { REQUIRE (i.action); i.action(); return; }
        FAIL ("not in the menu: " << text);
    };
    juce::File compressor;
    for (int type = 1; type < kNumEffectTypes; ++type)
    {
        const auto kind = static_cast<EffectType> (type);
        const auto& info = effectInfo (kind);
        INFO (info.name);
        s.store.edit ("Effect", [&] (Project& p) { setEffect (p, track, 0, kind); });
        app.main->mixer.onOpenEffect (track, slot().id);
        juce::Component& window = kind == EffectType::equalizer ? static_cast<juce::Component&> (app.main->equalizer) : app.main->effect;
        auto* button = findTitled (window, "Choose or save a preset");
        REQUIRE (button != nullptr);
        CHECK (button->isShowing() == window.isShowing());
        CHECK (window.getLocalBounds().contains (button->getBounds()));
        CHECK (effectPresetFiles::list (s, kind).isEmpty());

        s.store.edit ("Turn", [&] (Project& p)
        {
            auto& x = p.editMixerTrack (track)->slots[0];
            for (std::size_t i = 0; i < info.params.size(); ++i) x.values[i] = info.params[i].unit == Unit::choice ? info.params[i].high : 0.25f * info.params[i].low + 0.75f * info.params[i].high;
            x.mix = 0.375f;
        });
        const auto mine = slot();
        REQUIRE (effectPresetFiles::save (s, track, slot().id, "Mine").wasOk());
        choose (*button, "Default");
        CHECK (slot().values == defaultValues (kind));
        for (auto& p : effectPresets (kind)) choose (*button, p.name);
        s.store.edit ("Bypass", [&] (Project& p) { p.editMixerTrack (track)->slots[0].bypass = true; });
        const auto before = slot();
        choose (*button, "Mine");
        CHECK (slot().values == mine.values);
        CHECK (slot().mix == mine.mix);
        CHECK (slot().id == before.id);
        CHECK (slot().bypass);                                                 // not part of a preset
        s.store.undo();
        CHECK (slot() == before);
        if (kind == EffectType::equalizer) app.snapshot ("equalizer-presets");

        const auto file = effectPresetFiles::list (s, kind)[0];
        if (kind == EffectType::compressor) compressor = file;
        else if (compressor != juce::File()) CHECK (effectPresetFiles::load (s, track, slot().id, compressor).failed());   // another effect's
        CHECK (slot() == before);
    }
    const auto id = slot().id;
    const auto before = slot();
    REQUIRE (effectPresetFiles::save (s, track, id, "Mine").wasOk());          // replaces the first
    CHECK (effectPresetFiles::list (s, slot().type).size() == 1);
    CHECK (effectPresetFiles::save (s, track, id, "///").failed());
    CHECK (effectPresetFiles::save (s, track, 999999, "Nobody").failed());
    const auto broken = app.dir.getChildFile ("Broken.soneffect");
    for (const char* text : { "", "{}", "not json", "{\"format\": \"son-effect\", \"schemaVersion\": 9999, \"effect\": {}}" })
    {
        REQUIRE (broken.replaceWithText (text));
        CHECK (effectPresetFiles::load (s, track, id, broken).failed());
    }
    CHECK (slot() == before);
}

TEST_CASE ("ui: every effect has a window that shows and changes its settings")
{
    App app;
    app.main->setSize (1480, 880);
    auto& window = app.main->effect;
    const auto track = app.session->project().mixer[1]->id;
    const auto slot = [&]() -> const EffectSlot& { return app.session->project().mixer[1]->slots[0]; };
    CHECK (app.session->project().master().volume == 1.0f);
    for (int type = 1; type < kNumEffectTypes; ++type)
    {
        const auto kind = static_cast<EffectType> (type);
        if (kind == EffectType::equalizer) continue;
        const auto& info = effectInfo (kind);
        INFO (info.name);
        app.session->store.edit ("Effect", [&] (Project& p) { setEffect (p, track, 0, kind); if (kind == EffectType::rack) { setRackModule (p.editMixerTrack (track)->slots[0], 2, RackModule::chorus); setRackModule (p.editMixerTrack (track)->slots[0], 3, RackModule::speaker); } });
        app.main->mixer.onOpenEffect (track, slot().id);
        REQUIRE (window.isVisible());
        const auto check = [&]
        {
            auto* first = findTitled (window, "Choose or save a preset");
            REQUIRE (first != nullptr);
            CHECK (34 + window.getTitle().length() * kCellW <= first->getX());      // the title ends before the buttons
            // Every setting has a control, inside the window, with none on top of another.
            std::vector<juce::Rectangle<int>> taken;
            for (std::size_t i = 0; i < info.params.size(); ++i)
            {
                if (kind == EffectType::rack && (i < 4 || juce::String (info.params[i].key).endsWith ("On"))) continue;
                INFO (info.params[i].label);
                auto* c = findTitled (window, juce::String (info.name) + " " + juce::String (info.params[i].label).toLowerCase());
                REQUIRE (c != nullptr);
                CHECK (window.getLocalBounds().contains (c->getBounds()));
                CHECK (c->getWidth() >= 40);
                CHECK (c->getHeight() >= 24);
                for (auto& other : taken) CHECK_FALSE (other.intersects (c->getBounds()));
                taken.push_back (c->getBounds());
            }
        };
        check();
        app.snapshot (("effect-" + juce::String (info.key)).toRawUTF8());
        if (kind == EffectType::reverb || kind == EffectType::rack)
        {
            const int now = Theme::index(), last = static_cast<int> (Theme::all().size()) - 1;
            for (int i = last; i >= 0; --i) if (Theme::all()[static_cast<std::size_t> (i)].isPaper()) { Theme::select (i); break; }
            app.session->store.edit ("Again", [&] (Project& p) { p.editMixerTrack (track)->slots[0].bypass = false; });
            app.snapshot (("effect-" + juce::String (info.key) + "-paper").toRawUTF8());
            Theme::select (now);
        }
        window.setSize (window.minimumWidth, window.minimumHeight);
        check();
        if (kind == EffectType::rack || kind == EffectType::delay) app.snapshot (("effect-" + juce::String (info.key) + "-small").toRawUTF8());
        for (std::size_t i = 0; i < info.params.size(); ++i)
        {
            auto* dial = dynamic_cast<juce::Slider*> (findTitled (window, juce::String (info.name) + " " + juce::String (info.params[i].label).toLowerCase()));
            if (dial == nullptr) continue;
            dial->setValue (info.params[i].high, juce::sendNotificationSync);
            CHECK (slot().values[i] == info.params[i].high);
        }
        auto* reset = dynamic_cast<juce::Button*> (findTitled (window, "Put every setting back"));
        REQUIRE (reset != nullptr);
        reset->onClick();
        CHECK (slot().values == defaultValues (kind));
    }

    // The rack: take a module out, and move another.
    app.session->store.edit ("Effect", [&] (Project& p) { setEffect (p, track, 0, EffectType::rack); });
    app.main->mixer.onOpenEffect (track, slot().id);
    app.snapshot ("effect-rack-places");
    REQUIRE (findTitled (window, "Add a module at place 3") != nullptr);
    dynamic_cast<juce::Button*> (findTitled (window, "Move the module at place 2 to the right"))->onClick();
    CHECK (app.waitFor ([&] { return slot().values[rack::place3] == 2.0f && slot().values[rack::place2] == 0.0f; }));
    dynamic_cast<juce::Button*> (findTitled (window, "Remove the module at place 1"))->onClick();
    CHECK (app.waitFor ([&] { return slot().values[rack::place1] == 0.0f; }));
    CHECK (findTitled (window, "Distortion rack distortion pre amp") == nullptr);
    app.session->store.undo();
    CHECK (findTitled (window, "Distortion rack distortion pre amp") != nullptr);
    app.session->store.edit ("Gone", [&] (Project& p) { setEffect (p, track, 0, EffectType::none); });
    CHECK (findTitled (window, "Distortion rack distortion pre amp") == nullptr);
}

TEST_CASE ("ui: importing, shaping and recording audio in the playlist")
{
    App app;
    app.main->setSize (1480, 880);
    auto& playlist = app.main->playlist;
    auto& s = *app.session;
    auto* grid = findTitled (playlist, "Playlist grid");
    REQUIRE (grid != nullptr);
    const auto file = toneFile (app.dir, "Tone.wav", 6.0);                  // 13440 ticks at 140 BPM, about 269 pixels
    const auto clips = [&]() -> const Clips& { return *s.project().clips; };
    const int bar = juce::roundToInt (3840 * 0.02);
    const auto area = [&] { return app.main->getLocalArea (grid, grid->getLocalBounds()); };
    const auto rowTop = [&] (int track) { return area().getY() + PlaylistPanel::topHeight + track * 40; };

    CHECK (playlist.isInterestedInFileDrag ({ file.getFullPathName() }));
    CHECK_FALSE (playlist.isInterestedInFileDrag ({ "C:/letter.docx" }));
    const auto drop = playlist.getLocalPoint (app.main.get(), juce::Point<int> (area().getX() + bar + 20, rowTop (1) + 20));
    playlist.fileDragEnter ({ file.getFullPathName() }, drop.x, drop.y);
    app.snapshot ("audio-drop");
    playlist.filesDropped ({ file.getFullPathName() }, drop.x, drop.y);
    REQUIRE (clips().size() == 1);
    CHECK (clips()[0].start == 3840);
    CHECK (clips()[0].track == s.project().tracks[1].id);
    s.samples.waitUntilLoaded();

    // The dropped clip is selected, so its corners make fades.
    const juce::Point<int> corner (area().getX() + bar + 3, rowTop (1) + 3);
    app.drag (corner, corner + juce::Point<int> (60, 0));
    CHECK (clips()[0].audio.fadeIn > 1.2);
    CHECK (clips()[0].audio.fadeIn < 1.5);
    CHECK (clips()[0].start == 3840);
    const juce::Point<int> end (area().getX() + juce::roundToInt (static_cast<double> (clips()[0].end()) * 0.02) - 3, rowTop (1) + 3);
    app.drag (end, end - juce::Point<int> (40, 0));
    CHECK (clips()[0].audio.fadeOut > 0.7);
    const auto low = end + juce::Point<int> (0, 30);                        // below the corner the edge trims
    app.drag (low, low - juce::Point<int> (bar, 0));
    CHECK (clips()[0].audio.seconds < 5.0);
    auto* normalize = dynamic_cast<juce::Button*> (findTitled (playlist, "Set the gain so the loudest moment reaches 0 dB"));
    REQUIRE (normalize != nullptr);
    CHECK (normalize->isShowing() == app.main->isShowing());
    normalize->onClick();
    CHECK (clips()[0].audio.gain > 1.9f);
    auto* reverse = dynamic_cast<juce::Button*> (findTitled (playlist, "Reverse the clip"));
    REQUIRE (reverse != nullptr);
    reverse->onClick();
    CHECK (clips()[0].audio.reversed);
    reverse->onClick();
    auto* gain = dynamic_cast<juce::Slider*> (findTitled (playlist, "Clip gain"));
    REQUIRE (gain != nullptr);
    CHECK (gain->getValue() > 5.5);
    // Stretching by dragging the end with Alt, and by slider and menu.
    const auto before = clips()[0];
    const juce::Point<int> last (area().getX() + juce::roundToInt (static_cast<double> (before.end()) * 0.02) - 3, rowTop (1) + 30);
    app.drag (last, last + juce::Point<int> (bar, 0), juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::altModifier);
    CHECK (clips()[0].audio.stretch > 1.3);
    CHECK (clips()[0].length > before.length);
    CHECK (clips()[0].audio.offset == before.audio.offset * clips()[0].audio.stretch);
    auto* pitch = dynamic_cast<juce::Slider*> (findTitled (playlist, "Pitch"));
    REQUIRE (pitch != nullptr);
    pitch->setValue (3.2, juce::sendNotificationSync);
    CHECK (clips()[0].audio.semitones == 3.0);
    CHECK (s.stretcher.busy());
    app.snapshot ("audio-stretching");
    s.stretcher.waitUntilReady();
    app.snapshot ("audio-stretched");
    s.store.undo();
    s.store.undo();
    CHECK (clips()[0].audio == before.audio);
    app.key ('c');
    const juce::Point<int> cut (area().getX() + 2 * bar, rowTop (1) + 20);
    app.drag (cut, cut);
    REQUIRE (clips().size() == 2);
    app.key ('p');

    // Arming a track shows its level; recording draws the take and leaves a clip.
    auto* header = findTitled (playlist, "Track Track 3");
    REQUIRE (header != nullptr);
    auto* arm = dynamic_cast<juce::Button*> (findTitled (*header, "Arm for audio recording"));
    REQUIRE (arm != nullptr);
    arm->onClick();
    CHECK (arm->getToggleState());
    s.engine.countInEnabled = false;
    app.key ('r');
    std::array<float, 128> l {}, r {}, in {};
    float* out[] { l.data(), r.data() };
    const float* ins[] { in.data() };
    for (int i = 0; i < 1500; ++i)
    {
        for (int k = 0; k < 128; ++k) in[static_cast<std::size_t> (k)] = static_cast<float> (0.6 * std::sin ((i * 128 + k) * 0.03) * (0.3 + 0.7 * std::abs (std::sin (i * 0.02))));
        s.engine.process (out, 2, 128, ins, 1);
        if (i % 20 == 0) juce::Thread::sleep (1);
    }
    s.pollRecording();
    app.snapshot ("audio-recording");
    app.key ('r');
    REQUIRE (clips().size() == 3);
    CHECK (clips()[2].track == s.project().tracks[2].id);
    CHECK (juce::File (clips()[2].audio.source).existsAsFile());
    s.samples.waitUntilLoaded();
    app.key (juce::KeyPress::escapeKey);
    app.pump (4);
    s.store.edit ("Missing", [&] (Project& p)
    {
        AudioRegion a { .source = app.dir.getChildFile ("gone.wav").getFullPathName().toStdString(), .name = "gone", .fileSeconds = 3, .seconds = 3 };
        addAudioClip (p, p.tracks[3].id, 0, a);
    });
    s.samples.get (clips().back().audio.source);
    s.samples.waitUntilLoaded();
    app.drag ({ area().getX() + bar + 40, rowTop (1) + 25 }, { area().getX() + bar + 40, rowTop (1) + 25 });
    app.snapshot ("audio-clips");
    app.main->setSize (1160, 612);
    app.snapshot ("audio-small");
}

TEST_CASE ("ui: drawing automation in the playlist")
{
    App app;
    app.main->setSize (1480, 880);
    auto& session = *app.session;
    const auto project = [&]() -> const Project& { return session.project(); };
    session.store.edit ("Song", [&] (Project& p)
    {
        for (auto& c : std::vector (p.channels)) fillSteps (*p.editPart (session.pattern(), c->id), 16, 2);
        for (int i = 0; i < 8; ++i) p.clips.write().push_back ({ .id = p.nextId++, .track = p.tracks[0].id, .pattern = session.pattern(), .start = i * 3840, .length = 3840 });
        setEffect (p, p.mixer[1]->id, 0, EffectType::filter);
        p.bpm = 120;
    });
    const auto fader = project().mixer[1]->id, slot = project().mixer[1]->slots[0].id;
    session.automate ({ fader, "volume" });                                // what a right-click on the fader offers
    REQUIRE (project().clips->size() == 9);
    const auto curve = [&]() -> const AutomationCurve& { return *project().clips->back().automation; };
    CHECK (curve().target == AutomationTarget { fader, "volume" });
    auto* editor = findTitled (app.main->playlist, "Automation curve");
    REQUIRE (editor != nullptr);
    REQUIRE (editor->isShowing() == app.main->isShowing());
    REQUIRE (editor->getHeight() > 60);
    const auto area = app.main->getLocalArea (editor, editor->getLocalBounds());
    const double ppt = [&] { auto* grid = findTitled (app.main->playlist, "Playlist grid"); REQUIRE (grid->getWidth() == editor->getWidth()); return 0.02; }();
    const auto at = [&] (double bar, float value) { return juce::Point<int> (area.getX() + juce::roundToInt (bar * 3840 * ppt), area.getY() + 7 + juce::roundToInt ((1.0f - value) * static_cast<float> (area.getHeight() - 15))); };
    const auto near = [] (float a, float b) { return std::abs (a - b) < 0.015f; };
    const float start = curve().points[0].value;

    app.drag (at (2, 0.9f), at (2, 0.9f));                                 // a click adds a point, on the grid
    REQUIRE (curve().points.size() == 3);
    CHECK (curve().points[1].at == 2 * 3840);
    CHECK (near (curve().points[1].value, 0.9f));
    app.drag (at (2, 0.9f), at (3, 0.3f));                                 // and dragging moves it
    CHECK (curve().points[1].at == 3 * 3840);
    CHECK (near (curve().points[1].value, 0.3f));
    app.key ('z', juce::ModifierKeys::commandModifier);
    CHECK (curve().points[1].at == 2 * 3840);                              // one step back per drag
    app.drag (at (2, 0.9f), at (30, 0.9f));                                // not past the next point
    CHECK (curve().points[1].at == curve().points[2].at);
    app.key ('z', juce::ModifierKeys::commandModifier);

    app.drag (at (1, (start + 0.9f) / 2), at (1, start + 0.05f));          // the middle of a line bends it
    REQUIRE (curve().points.size() == 3);
    CHECK (curve().points[0].bend > 0.1f);
    CHECK (near (curveValue (curve(), 3840), start + 0.05f));
    CHECK (editor->keyPressed (juce::KeyPress (juce::KeyPress::upKey)));
    CHECK (curve().points[0].value > start);

    app.drag (at (2, 0.9f), at (2, 0.9f));                                 // pick it, delete it
    CHECK (editor->keyPressed (juce::KeyPress (juce::KeyPress::deleteKey)));
    CHECK (curve().points.size() == 2);
    CHECK (project().clips->size() == 9);

    auto* pen = findTitled (app.main->playlist, "Draw the curve freehand");
    REQUIRE (pen != nullptr);
    dynamic_cast<juce::Button&> (*pen).onClick();
    app.drag (at (4, 0.1f), at (6, 0.8f));
    CHECK (near (curveValue (curve(), 5 * 3840), 0.45f));
    CHECK (curve().points.size() < 7);
    CHECK (session.store.undoName() == "Draw automation");
    dynamic_cast<juce::Button&> (*pen).onClick();
    app.snapshot ("automation");

    // The fader on screen moves with the song.
    session.setSongMode (true);
    session.seek (5 * 3840);
    app.pump (2);
    REQUIRE (session.automatedPosition ({ fader, "volume" }));
    CHECK (near (*session.automatedPosition ({ fader, "volume" }), 0.45f));
    app.main->mixer.selectRow (0);
    auto* strip = findTitled (app.main->mixer, "Mixer track Insert 1");
    REQUIRE (strip != nullptr);
    auto* slider = dynamic_cast<BoundSlider*> (findTitled (*strip, "Insert 1 volume"));
    REQUIRE (slider != nullptr);
    slider->refresh();
    CHECK (near (static_cast<float> (slider->valueToProportionOfLength (slider->getValue())), 0.45f));
    CHECK (project().findMixerTrack (fader)->volume != static_cast<float> (slider->getValue()));

    const auto cap = app.main->getLocalArea (slider, slider->getLocalBounds()).getCentre();
    const auto before = project();
    app.drag (cap, cap + juce::Point<int> (0, 30), juce::ModifierKeys::rightButtonModifier);   // opens the menu and moves nothing
    juce::PopupMenu::dismissAllActiveMenus();
    CHECK (project() == before);

    session.automate ({ slot, "cutoff" });
    REQUIRE (project().clips->size() == 10);
    session.store.edit ("Loop", [&] (Project& p) { auto& a = p.clips.write().back().automation.write(); a.loop = 3840; a.points = { { 0, 0.2f }, { 1920, 0.9f, 0.4f }, { 3840, 0.2f } }; });
    app.drag (at (1.5, curveValue (curve(), 1.5 * 3840)), at (1.5, 0.5f));  // any pass can be edited
    CHECK (curve().points.size() >= 3);
    app.snapshot ("automation-loop");
    session.store.edit ("Remove", [&] (Project& p) { setEffect (p, fader, 0, EffectType::none); });
    CHECK_FALSE (session.findTarget ({ slot, "cutoff" }));
    CHECK (project().clips->size() == 10);                                 // stays, marked as missing
    app.snapshot ("automation-missing");
    app.main->setSize (900, 560);
    app.snapshot ("automation-small");
}

// Hidden from normal runs: son_tests "[bench]"
TEST_CASE ("bench: 500 audio clips", "[.][bench]")
{
    App app;
    app.main->setSize (1920, 1040);
    const auto file = toneFile (app.dir, "Tone.wav", 180.0);
    app.session->store.edit ("Fill", [&] (Project& p)
    {
        while (p.tracks.size() < 50) addTrack (p);
        for (int i = 0; i < 500; ++i)
        {
            AudioRegion a { .source = file.getFullPathName().toStdString(), .name = "Tone", .fileSeconds = 180, .offset = i * 0.3, .seconds = 3.4, .fadeIn = 0.2, .fadeOut = 0.4 };
            addAudioClip (p, p.tracks[static_cast<std::size_t> (i % 50)].id, i / 50 * 7680, a);
        }
    });
    auto* grid = findTitled (app.main->playlist, "Playlist grid");
    REQUIRE (grid != nullptr);
    app.session->samples.get (file.getFullPathName().toStdString());
    app.session->samples.waitUntilLoaded();
    juce::Image image (juce::Image::RGB, grid->getWidth(), grid->getHeight(), true, juce::SoftwareImageType());
    const auto start = juce::Time::getMillisecondCounterHiRes();
    for (int i = 0; i < 40; ++i) { juce::Graphics g (image); grid->paint (g); }
    const double paint = (juce::Time::getMillisecondCounterHiRes() - start) / 40;
    std::printf ("500 audio clips: paint %dx%d in software %.2f ms\n", grid->getWidth(), grid->getHeight(), paint);
    CHECK (paint < 16.0);
}

// Hidden from normal runs: son_tests "[bench]"
TEST_CASE ("bench: 500 automation clips", "[.][bench]")
{
    App app;
    app.main->setSize (1920, 1040);
    app.session->store.edit ("Fill", [] (Project& p)
    {
        while (p.tracks.size() < 50) addTrack (p);
        for (int i = 0; i < 500; ++i)
        {
            Clip c { .id = p.nextId++, .track = p.tracks[static_cast<std::size_t> (i % 50)].id, .start = i / 50 * 7680, .length = 7680 };
            AutomationCurve a { { p.channels[static_cast<std::size_t> (i % 8)]->id, i % 2 ? "volume" : "pan" }, "x", i % 6, i % 3 ? 0 : 1920, {} };
            for (int k = 0; k < 20; ++k) a.points.push_back ({ k * 384, static_cast<float> (k * 7 % 10) / 10.0f, 0.3f });
            c.automation = std::move (a);
            p.clips.write().push_back (c);
        }
    });
    app.session->setSongMode (true);
    auto* grid = findTitled (app.main->playlist, "Playlist grid");
    REQUIRE (grid != nullptr);
    juce::Image image (juce::Image::RGB, grid->getWidth(), grid->getHeight(), true, juce::SoftwareImageType());
    const auto milliseconds = [] (int runs, auto&& fn)
    {
        const auto start = juce::Time::getMillisecondCounterHiRes();
        for (int i = 0; i < runs; ++i) fn();
        return (juce::Time::getMillisecondCounterHiRes() - start) / runs;
    };
    const double paint = milliseconds (40, [&] { juce::Graphics g (image); grid->paint (g); });
    const auto id = app.session->project().clips->front().id;
    int step = 0;
    const double edit = milliseconds (40, [&] { app.session->store.edit ("Bend", [&] (Project& p) { for (auto& c : p.clips.write()) if (c.id == id) c.automation.write().points[3].bend = ++step % 2 ? 0.1f : 0.2f; }); });
    std::printf ("500 automation clips: paint %.2f ms, one edit %.2f ms\n", paint, edit);
    CHECK (paint < 16.0);
    CHECK (edit < 16.0);
}

TEST_CASE ("bench: 50 tracks and 500 clips", "[.][bench]")
{
    App app;
    app.main->setSize (1920, 1040);
    app.session->store.edit ("Fill", [] (Project& p)
    {
        while (p.tracks.size() < 50) addTrack (p);
        for (int k = 0; k < 12; ++k)
        {
            const auto id = k == 0 ? p.patterns[0]->id : addPattern (p);
            for (auto& c : std::vector (p.channels)) fillSteps (*p.editPart (id, c->id), 16, 1 + k % 3);
        }
        for (int i = 0; i < 500; ++i) p.clips.write().push_back ({ p.nextId++, p.tracks[static_cast<std::size_t> (i % 50)].id, p.patterns[static_cast<std::size_t> (i % 12)]->id, i / 50 * 7680, 7680 });
    });
    auto* grid = findTitled (app.main->playlist, "Playlist grid");
    REQUIRE (grid != nullptr);
    const auto milliseconds = [] (int runs, auto&& fn)
    {
        const auto start = juce::Time::getMillisecondCounterHiRes();
        for (int i = 0; i < runs; ++i) fn();
        return (juce::Time::getMillisecondCounterHiRes() - start) / runs;
    };
    juce::Image image (juce::Image::RGB, grid->getWidth(), grid->getHeight(), true, juce::SoftwareImageType());
    const double paint = milliseconds (40, [&] { juce::Graphics g (image); grid->paint (g); });
    app.session->setSongMode (true);
    const auto id = app.session->project().clips->front().id;
    int step = 0;
    const double edit = milliseconds (40, [&] { app.session->store.edit ("Move", [&] (Project& p) { moveClips (p.clips.write(), { id }, ++step % 2 ? 240 : -240, 0, p.tracks); }); });
    std::printf ("50 tracks, 500 clips: paint %dx%d in software %.2f ms, one clip edit %.2f ms\n", grid->getWidth(), grid->getHeight(), paint, edit);
    CHECK (paint < 16.0);
    CHECK (edit < 16.0);
}
