#include "MainComponent.h"
#include "RecoveryList.h"
#include "SessionList.h"
#include "../Plugins/PluginBrowser.h"
#include "../Project/ProjectFile.h"
#include "../Utilities/Platform.h"
#include <juce_audio_utils/juce_audio_utils.h>

namespace son
{
namespace
{
/** Computer-keyboard piano, by physical position: two octaves on the letter rows. */
struct TypedKey { int row, column, semitone; };
constexpr std::array kTypedKeys {
    TypedKey { 0, 0, 0 }, TypedKey { 1, 1, 1 }, TypedKey { 0, 1, 2 }, TypedKey { 1, 2, 3 }, TypedKey { 0, 2, 4 }, TypedKey { 0, 3, 5 }, TypedKey { 1, 4, 6 },
    TypedKey { 0, 4, 7 }, TypedKey { 1, 5, 8 }, TypedKey { 0, 5, 9 }, TypedKey { 1, 6, 10 }, TypedKey { 0, 6, 11 },
    TypedKey { 2, 0, 12 }, TypedKey { 3, 1, 13 }, TypedKey { 2, 1, 14 }, TypedKey { 3, 2, 15 }, TypedKey { 2, 2, 16 }, TypedKey { 2, 3, 17 }, TypedKey { 3, 4, 18 },
    TypedKey { 2, 4, 19 }, TypedKey { 3, 5, 20 }, TypedKey { 2, 5, 21 }, TypedKey { 3, 6, 22 }, TypedKey { 2, 6, 23 }, TypedKey { 2, 7, 24 } };
}

class MainComponent::Scanlines final : public juce::Component
{
public:
    Scanlines() { setInterceptsMouseClicks (false, false); setAccessible (false); }
    void paint (juce::Graphics& g) override
    {
        g.setColour (juce::Colours::black.withAlpha (0.22f));
        for (int y = g.getClipBounds().getY() / 3 * 3; y < g.getClipBounds().getBottom(); y += 3) g.fillRect (0, y, getWidth(), 1);
    }
};

/** What an export has rendered so far, filling up as it goes. */
class MainComponent::ExportBox final : public juce::Component, private juce::Timer
{
public:
    explicit ExportBox (Session& s) : session (s), cancel ("CANCEL", "Cancel the export", [this] { session.cancelExport(); })
    {
        setTitle ("Export");
        cancel.edged = true;
        addAndMakeVisible (cancel);
        startTimerHz (15);
    }
    void resized() override { cancel.setBounds (getLocalBounds().reduced (20, 16).removeFromBottom (28).removeFromRight (cancel.idealWidth())); }
    void paint (juce::Graphics& g) override
    {
        const auto& t = Theme::get();
        g.setColour (t.panel);
        const auto box = getLocalBounds().reduced (margin);
        g.fillRect (box);
        drawGlow (g, box, t.accent, 0.2f, margin);
        g.setColour (t.bright);
        g.drawRect (box);
        auto r = getLocalBounds().reduced (20, 16);
        auto head = r.removeFromTop (22);
        drawBold (g, juce::String (juce::roundToInt (session.exportShare() * 100.0f)) + "%", head, t.accent, juce::Justification::centredRight, 9.0f);
        drawBold (g, "Exporting", head, t.text, juce::Justification::centredLeft, 9.0f);
        drawText (g, session.exportFile().getFileName(), r.removeFromBottom (28).withTrimmedRight (90), t.dim);
        const auto well = r.reduced (0, 8);
        g.setColour (t.background);
        g.fillRect (well);
        g.setColour (t.line);
        g.drawRect (well);
        const auto wave = well.reduced (1);
        const auto peaks = session.exportedPeaks();
        const int done = juce::roundToInt (session.exportShare() * static_cast<float> (wave.getWidth()));
        const float middle = static_cast<float> (wave.getCentreY()), reach = static_cast<float> (wave.getHeight()) / 2 - 5;
        std::vector<Column> columns;
        for (int x = 0; x < done; ++x)
        {
            const float peak = std::min (1.0f, peaks[static_cast<std::size_t> (x) * peaks.size() / static_cast<std::size_t> (wave.getWidth())]);
            columns.push_back ({ middle - peak * reach, middle + peak * reach });
        }
        const juce::Graphics::ScopedSaveState saved (g);
        g.reduceClipRegion (wave);
        drawWave (g, wave.getX(), middle, columns, {});
        g.setColour (t.text);
        g.fillRect (wave.getX() + done, wave.getY(), 2, wave.getHeight());
    }
    static constexpr int margin = 10;

private:
    void timerCallback() override
    {
        const bool on = session.isExporting();
        if (on && ! isVisible()) toFront (false);
        setVisible (on);
        if (on) repaint();
    }
    Session& session;
    CharButton cancel;
};

/** Shortcut list. Any key or click closes it. */
class MainComponent::Overlay final : public juce::Component
{
public:
    explicit Overlay (MainComponent& m) : owner (m) { setTitle ("Keyboard shortcuts"); setWantsKeyboardFocus (true); }
    void mouseDown (const juce::MouseEvent&) override { owner.toggleShortcuts(); }
    bool keyPressed (const juce::KeyPress&) override { owner.toggleShortcuts(); return true; }
    void paint (juce::Graphics& g) override
    {
        const auto& t = Theme::get();
        g.fillAll (t.background.withAlpha (0.8f));
        std::vector<std::pair<juce::String, juce::String>> rows;
        for (auto& a : owner.actions) if (a.key.isValid()) rows.emplace_back (a.key.getTextDescription(), a.name);
        const auto command = juce::KeyPress ('x', juce::ModifierKeys::commandModifier, 0).getTextDescription().upToLastOccurrenceOf ("X", false, true).trim();
        for (auto [k, v] : std::initializer_list<std::pair<juce::String, juce::String>> {
                 { "P E C D T", "Draw, select, slice, erase, mute tool" }, { command + " A C X V D", "Select all, copy, cut, paste, duplicate" },
                 { command + " Q", "Quantize notes" }, { "Arrows", "Move notes or clips; shift for octaves" }, { "Delete", "Delete notes or clips" },
                 { "Wheel", "Scroll; shift sideways" }, { "Wheel in playlist", "Scroll sideways; shift up and down" }, { command + " wheel", "Zoom time" }, { "alt + wheel", "Zoom pitch" }, { "Right-click", "Delete a clip or note; elsewhere a menu" }, { "Arrow on a clip", "Make unique, edit pattern and more" },
                 { "Double-click name", "Open a channel's sampler or plugin" }, { "Drag from browser", "Sounds to the rack, sampler or playlist" },
                 { "Right-drag ruler", "Set the song loop region" }, { "Clip corners", "Fade a selected audio clip" }, { "Alt-drag clip end", "Stretch an audio clip" },
                 { "Right-click slider", "Automate it in the playlist" }, { "Curve", "Click adds points; right-click: shapes" },
                 { "Shift-drag", "Fine adjustment" }, { "Double-click", "Reset a slider, rename, type the tempo" } })
            rows.emplace_back (k, v);
        const int perColumn = (static_cast<int> (rows.size()) + 1) / 2;
        const auto box = getLocalBounds().withSizeKeepingCentre (std::min (getWidth() - 20, 1040), perColumn * 24 + 84);
        g.setColour (t.panel);
        g.fillRect (box);
        g.setColour (t.bright);
        g.drawRect (box);
        drawGlow (g, box, t.accent, 0.2f, 10);
        drawBold (g, "Keyboard and mouse", box.reduced (24, 14).removeFromTop (24), t.accent, juce::Justification::centredLeft, 9.0f);
        const auto area = box.reduced (24, 0).withTrimmedTop (50);
        for (int i = 0; i < static_cast<int> (rows.size()); ++i)
        {
            const auto row = juce::Rectangle<int> (area.getX() + (i / perColumn) * area.getWidth() / 2, area.getY() + (i % perColumn) * 24, area.getWidth() / 2 - 12, 24);
            drawText (g, rows[static_cast<std::size_t> (i)].first, row.withWidth (150), t.second);
            drawText (g, rows[static_cast<std::size_t> (i)].second, row.withTrimmedLeft (156), t.text);
        }
        drawText (g, "press any key", box.reduced (24, 8).removeFromBottom (20), t.dim);
    }

private:
    MainComponent& owner;
};

TopBar::Actions MainComponent::toolbarActions()
{
    const auto window = [this] (Icon icon, const char* name, Panel& panel) { return TopBar::Window { icon, name, [this, &panel] { workspace.toggle (panel); }, [&panel] { return panel.isVisible(); } }; };
    return { [this] (int i) { return menu (i); }, [this] (bool on) { setTypingKeys (on); }, [this] { save (false); },
             [this] { exportDialog (24, session.songMode() ? RenderRange::song : RenderRange::pattern, 1); }, [this] { toggleShortcuts(); },
             { window (Icon::playlist, "Playlist (F9)", playlist), window (Icon::pianoRoll, "Piano roll (F7)", pianoRoll), window (Icon::rack, "Channel rack (F6)", rack),
               window (Icon::sampler, "Sampler (F8)", instrument), window (Icon::mixer, "Mixer (F11)", mixer),
               { Icon::browser, "Browser (F3)", [this] { showBrowser (! browser.isVisible()); }, [this] { return browser.isVisible(); } } } };
}

MainComponent::MainComponent (Session& s)
    : playlist (s), pianoRoll (s), rack (s), instrument (s), mixer (s), equalizer (s), effect (s), browser (s), workspace (*s.settings), topBar (s, toolbarActions()), pluginWindows (s, *this), session (s)
{
    typed.fill (-1);
    auto& settings = *session.settings;
    browserWidth = juce::jlimit (180, 520, settings.getIntValue ("browserWidth", browserWidth));
    createActions();
    setWantsKeyboardFocus (true);
    for (auto* c : std::initializer_list<juce::Component*> { &topBar, &browser, &browserDivider, &workspace }) addAndMakeVisible (c);
    browser.setVisible (settings.getBoolValue ("showBrowser", true));
    workspace.add (playlist, "playlist", { 0, 0, 1, 1 }, true);
    workspace.add (rack, "rack", { 0, 0.55, 0.46, 0.45 }, false);
    workspace.add (mixer, "mixer", { 0.46, 0.55, 0.54, 0.45 }, false);
    workspace.add (pianoRoll, "pianoRoll", { 0.04, 0.05, 0.9, 0.72 }, false);
    workspace.add (instrument, "sampler", { 0.12, 0.03, 0.80, 0.84 }, false);
    workspace.add (equalizer, "equalizer", { 0.12, 0.08, 0.76, 0.68 }, false);
    workspace.add (effect, "effect", { 0.16, 0.1, 0.6, 0.5 }, false);
    mixer.onOpenEffect = [this] (Id track, Id slot)
    {
        const auto* s = findEffect (session.project(), track, slot);
        if (s == nullptr) return;
        if (s->type == EffectType::equalizer) { workspace.show (equalizer, true); equalizer.edit (track, slot); }
        else { workspace.show (effect, true); effect.edit (track, slot); }
    };
    workspace.onChange = [this] { topBar.refreshWindows(); };
    topBar.refreshWindows();

    rack.onShowPlugins = mixer.onShowPlugins = browser.onFindPlugins = [this] { showPlugins(); };
    rack.onOpenChannel = browser.onOpenChannel = [this] { openChannel(); };
    rack.onOpenPianoRoll = playlist.onOpenPattern = [this] { workspace.show (pianoRoll, true); };
    playlist.onProblem = browser.onProblem = [this] (const juce::Result& r) { report (r); };
    browser.onOpenProject = [this] (const juce::File& f) { whenSafeToDiscard ([this, f] { open (f); }); };
    browser.onClose = [this] { showBrowser (false); };
    browserDivider.onDrag = [this] (juce::Point<int> p)
    {
        browserWidth = juce::jlimit (180, std::max (180, std::min (520, getWidth() / 2)), p.x);
        session.settings->setValue ("browserWidth", browserWidth);
        resized();
    };
    session.showAutomation = [this] (Id clip) { workspace.show (playlist, true); playlist.showClip (clip); };
    session.viewState = [this] { return viewState(); };
    session.restoreView = [this] (const juce::var& v) { restoreView (v); };
    session.onExportFailed = [this] (const juce::String& message) { report (juce::Result::fail (message)); };

    scanlines = std::make_unique<Scanlines>();
    addChildComponent (*scanlines);
    scanlines->setVisible (settings.getBoolValue ("scanlines", false));
    overlay = std::make_unique<Overlay> (*this);
    addChildComponent (*overlay);
    exportBox = std::make_unique<ExportBox> (session);
    addChildComponent (*exportBox);
    session.addListener (this);
    setSize (1480, 880);
}
MainComponent::~MainComponent() { session.viewState = {}; session.restoreView = {}; session.onExportFailed = {}; session.showAutomation = {}; session.removeListener (this); }

void MainComponent::resized()
{
    auto r = getLocalBounds();
    scanlines->setBounds (r);
    overlay->setBounds (r);
    exportBox->setBounds (r.withSizeKeepingCentre (std::min (r.getWidth() - 20, 580), 180));
    topBar.setBounds (r.removeFromTop (TopBar::height));
    browserDivider.setVisible (browser.isVisible());
    if (browser.isVisible())
    {
        browser.setBounds (r.removeFromLeft (browserWidth));
        browserDivider.setBounds (r.withX (r.getX() - 3).withWidth (6));
    }
    workspace.setBounds (r);
}

void MainComponent::showBrowser (bool on)
{
    browser.setVisible (on);
    session.settings->setValue ("showBrowser", on);
    resized();
    topBar.refreshWindows();
}

void MainComponent::openChannel()
{
    const auto id = session.channel();
    if (session.plugins.instance (id) != nullptr && session.openPluginWindow) session.openPluginWindow (id);
    else workspace.show (instrument, true);
}

// ---- actions, menus, keys -------------------------------------------------

void MainComponent::createActions()
{
    const auto command = juce::ModifierKeys::commandModifier, shift = juce::ModifierKeys::shiftModifier;
    const auto key = [] (int code, int mods = 0) { return juce::KeyPress (code, juce::ModifierKeys (mods), 0); };
    actions = {
        { "FILE", "New project", key ('n', command), [this] { whenSafeToDiscard ([this] { session.newProject(); }); } },
        { "FILE", "Open session...", key ('o', command), [this] { showSessions(); } },
        { "FILE", "Save", key ('s', command), [this] { save (false); } },
        { "FILE", "Save as...", key ('s', command | shift), [this] { save (true); } },
        { "EDIT", "Undo", key ('z', command), [this] { session.store.undo(); } },
        { "EDIT", "Redo", key ('y', command), [this] { session.store.redo(); } },
        { "", "Play or pause", key (juce::KeyPress::spaceKey), [this] { session.togglePlay(); } },
        { "", "Stop", key (juce::KeyPress::escapeKey), [this] { session.stop(); } },
        { "", "Record notes, and audio on armed tracks", key ('r'), [this] { session.toggleRecord(); } },
        { "", "Song mode on or off", key ('l'), [this] { session.setSongMode (! session.songMode()); } },
        { "", "Return to start", key (juce::KeyPress::homeKey), [this] { session.seek (0); } },
        { "VIEW", "Playlist", key (juce::KeyPress::F9Key), [this] { workspace.toggle (playlist); } },
        { "VIEW", "Piano roll", key (juce::KeyPress::F7Key), [this] { workspace.toggle (pianoRoll); } },
        { "VIEW", "Channel rack", key (juce::KeyPress::F6Key), [this] { workspace.toggle (rack); } },
        { "VIEW", "Sampler", key (juce::KeyPress::F8Key), [this] { workspace.toggle (instrument); } },
        { "VIEW", "Mixer", key (juce::KeyPress::F11Key), [this] { workspace.toggle (mixer); } },
        { "VIEW", "Browser", key (juce::KeyPress::F3Key), [this] { showBrowser (! browser.isVisible()); } },
        { "VIEW", "Patterns beside the playlist", key (juce::KeyPress::F5Key), [this] { playlist.showPatterns (! playlist.patterns.isVisible()); } },
        { "VIEW", "Audio clips beside the playlist", key (juce::KeyPress::F2Key), [this] { playlist.showSounds (! playlist.sounds.isVisible()); } },
        { "OPTIONS", "Audio and MIDI...", key (juce::KeyPress::F10Key), [this] { showAudioSettings(); } },
        { "OPTIONS", "Plugins...", key (juce::KeyPress::F4Key), [this] { showPlugins(); } },
        { "HELP", "Keyboard shortcuts ( ? )", key (juce::KeyPress::F1Key), [this] { toggleShortcuts(); } },
    };
}

juce::PopupMenu MainComponent::menu (int index)
{
    const juce::String name (TopBar::menuNames[static_cast<std::size_t> (index)]);
    juce::PopupMenu m;
    for (auto& a : actions)
    {
        if (name != a.menu) continue;
        juce::PopupMenu::Item item (a.name);
        item.shortcutKeyDescription = a.key.getTextDescription();
        item.action = a.run;
        if (a.name == "Undo") { item.isEnabled = session.store.canUndo(); item.text += item.isEnabled ? " " + juce::String (session.store.undoName()).toLowerCase() : juce::String(); }
        if (a.name == "Redo") { item.isEnabled = session.store.canRedo(); item.text += item.isEnabled ? " " + juce::String (session.store.redoName()).toLowerCase() : juce::String(); }
        if (a.name == "Patterns beside the playlist") item.isTicked = playlist.patterns.isVisible();
        if (a.name == "Audio clips beside the playlist") item.isTicked = playlist.sounds.isVisible();
        if (a.name == "Browser") item.isTicked = browser.isVisible();
        if (a.name == "Channel rack") item.isTicked = rack.isVisible();
        if (a.name == "Playlist") item.isTicked = playlist.isVisible();
        if (a.name == "Piano roll") item.isTicked = pianoRoll.isVisible();
        if (a.name == "Mixer") item.isTicked = mixer.isVisible();
        if (a.name == "Sampler") item.isTicked = instrument.isVisible();
        m.addItem (std::move (item));
    }
    if (name == "FILE")
    {
        juce::PopupMenu recent, render, song, loopRegion;
        m.addItem ("Open project file...", [this] { whenSafeToDiscard ([this] { openDialog(); }); });
        m.addItem ("Export project folder...", [this] { exportProject(); });
        m.addItem ("Import audio...", [this] { workspace.show (playlist, true); playlist.browseAudio(); });
        const bool idle = ! session.isExporting();
        for (auto& path : session.recentFiles.getAllFilenames())
            recent.addItem (juce::File (path).getFileNameWithoutExtension(), [this, path] { whenSafeToDiscard ([this, path] { open (juce::File (path)); }); });
        m.addSubMenu ("Open recent", recent, recent.getNumItems() > 0);
        m.addItem ("Recover unsaved work...", ! session.recovery.left().empty(), false, [this] { offerRecovery(); });
        for (auto [label, bits] : std::initializer_list<std::pair<const char*, int>> { { "16-bit", 16 }, { "24-bit", 24 }, { "32-bit float", 32 } })
        {
            juce::PopupMenu times;
            for (int n : { 1, 2, 4, 8 }) times.addItem (n == 1 ? juce::String ("Once") : juce::String (n) + " times", [this, bits, n] { exportDialog (bits, RenderRange::pattern, n); });
            render.addSubMenu (label, times);
            song.addItem (label, [this, bits] { exportDialog (bits, RenderRange::song, 1); });
            loopRegion.addItem (label, [this, bits] { exportDialog (bits, RenderRange::loop, 1); });
        }
        m.addSeparator();
        m.addSubMenu ("Export song as WAV", song, idle && ! session.project().clips->empty());
        m.addSubMenu ("Export loop region as WAV", loopRegion, idle && session.project().hasLoop());
        m.addSubMenu ("Export pattern as WAV", render, idle);
        if (! idle) m.addItem ("Cancel export", [this] { session.cancelExport(); });
        m.addSeparator();
        m.addItem ("Quit", [this] { if (onQuit) onQuit(); });
    }
    if (name == "OPTIONS")
        m.addItem ("Recording offset (" + juce::String (session.recordingOffsetMs(), 1) + " ms)...", [this]
        {
            askForText ("Move recordings earlier by (ms)", juce::String (session.recordingOffsetMs(), 1), [this] (const juce::String& text) { session.setRecordingOffsetMs (text.getDoubleValue()); });
        });
    if (name == "VIEW")
    {
        juce::PopupMenu themes, scale;
        for (int i = 0; i < static_cast<int> (Theme::all().size()); ++i) themes.addItem (Theme::all()[static_cast<std::size_t> (i)].name, true, i == Theme::index(), [this, i] { applyTheme (i); });
        for (int percent : { 80, 90, 100, 110, 125, 150, 175, 200 })
            scale.addItem (juce::String (percent) + "%", true, juce::roundToInt (juce::Desktop::getInstance().getGlobalScaleFactor() * 100) == percent, [this, percent]
            {
                juce::Desktop::getInstance().setGlobalScaleFactor (static_cast<float> (percent) / 100.0f);
                session.settings->setValue ("uiScale", percent);
            });
        m.addItem ("Put the windows back in place", [this] { workspace.reset(); });
        m.addSeparator();
        m.addItem ("Koi in the playlist", true, playlist.koiShown(), [this] { playlist.showKoi (! playlist.koiShown()); });
        m.addSubMenu ("Theme", themes);
        m.addSubMenu ("Interface size", scale);
        m.addItem ("Scanlines", true, scanlines->isVisible(), [this] { scanlines->setVisible (! scanlines->isVisible()); session.settings->setValue ("scanlines", scanlines->isVisible()); });
    }
    return m;
}

bool MainComponent::keyPressed (const juce::KeyPress& key)
{
    if (typingKeys && ! key.getModifiers().isAnyModifierKeyDown())
    {
        for (auto& k : kTypedKeys)
            if (const int code = platform::keyCodeAt (k.row, k.column); code != 0 && juce::CharacterFunctions::toUpperCase (static_cast<juce::juce_wchar> (key.getKeyCode())) == static_cast<juce::juce_wchar> (code)) return true;
        if (key.isKeyCode (juce::KeyPress::pageUpKey) || key.isKeyCode (juce::KeyPress::pageDownKey))
        {
            releaseTypedNotes();
            octave = juce::jlimit (1, 8, octave + (key.isKeyCode (juce::KeyPress::pageUpKey) ? 1 : -1));
            session.setStatus ("keyboard octave " + juce::String (octave - 1));
            return true;
        }
    }
    if (key.getTextCharacter() == '?') { toggleShortcuts(); return true; }
    if (key == juce::KeyPress ('z', juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier, 0)) { session.store.redo(); return true; }
    for (auto& a : actions) if (a.key == key) { a.run(); return true; }
    // Editing keys go to whichever editor was used last.
    auto* editor = workspace.lastUsed ({ &playlist, &pianoRoll });
    return editor != nullptr && editor->keyPressed (key);
}

bool MainComponent::keyStateChanged (bool)
{
    if (! typingKeys) return false;
    const bool shortcut = juce::ModifierKeys::currentModifiers.isAnyModifierKeyDown();
    for (std::size_t i = 0; i < kTypedKeys.size(); ++i)
    {
        const bool down = platform::isPhysicalKeyDown (kTypedKeys[i].row, kTypedKeys[i].column);
        if (down && typed[i] < 0 && ! shortcut)
        {
            typed[i] = juce::jlimit (0, 127, octave * 12 + kTypedKeys[i].semitone);
            session.noteOn (typed[i], kDefaultVelocity);
        }
        else if (! down && typed[i] >= 0) { session.noteOff (typed[i]); typed[i] = -1; }
    }
    return false;
}

void MainComponent::setTypingKeys (bool on)
{
    typingKeys = on;
    releaseTypedNotes();
    session.setStatus (on ? "computer keyboard plays notes; Page Up and Page Down change octave" : "computer keyboard back to shortcuts");
    grabKeyboardFocus();
}

void MainComponent::releaseTypedNotes()
{
    for (auto& t : typed) if (t >= 0) { session.noteOff (t); t = -1; }
}

void MainComponent::toggleShortcuts()
{
    overlay->setVisible (! overlay->isVisible());
    if (overlay->isVisible()) { overlay->toFront (false); overlay->grabKeyboardFocus(); }
    else grabKeyboardFocus();
}

void MainComponent::applyTheme (int i)
{
    Theme::select (i);
    session.settings->setValue ("theme", i);
    if (auto* look = dynamic_cast<Look*> (&juce::LookAndFeel::getDefaultLookAndFeel())) look->refresh();
    juce::Component::SafePointer<juce::Component> top (getTopLevelComponent());
    top->sendLookAndFeelChange();
    const std::function<void (juce::Component&)> repaintAll = [&] (juce::Component& c) { c.repaint(); for (auto* child : c.getChildren()) repaintAll (*child); };
    repaintAll (*top);
}

// ---- files ----------------------------------------------------------------

void MainComponent::report (const juce::Result& r)
{
    if (r.wasOk()) return;
    session.setStatus (r.getErrorMessage());
    juce::AlertWindow::showAsync (juce::MessageBoxOptions().withTitle ("That didn't work").withMessage (r.getErrorMessage()).withButton ("OK"), nullptr);
}

void MainComponent::open (const juce::File& file) { report (session.open (file)); }

void MainComponent::showSessions()
{
    auto list = std::make_unique<SessionList> (session);
    list->onOpen = [this] (const juce::File& f) { whenSafeToDiscard ([this, f] { open (f); }); };
    list->onBrowse = [this] { whenSafeToDiscard ([this] { openDialog(); }); };
    showDialog ("Sessions", std::move (list), false);
}

void MainComponent::openDialog()
{
    chooser = std::make_unique<juce::FileChooser> ("Open a project or session", session.projectFile().getParentDirectory(), juce::String ("*") + projectFile::extension + ";*" + sessionFile::extension);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& c)
    {
        if (c.getResult() != juce::File()) open (c.getResult());
    });
}

void MainComponent::write (const juce::File& file, const std::function<void()>& next)
{
    const auto r = session.save (file);
    report (r);
    if (onTitleChanged) onTitleChanged();
    if (r.wasOk() && next) next();
}

/** Everything is saved as a session. A project that was opened from its own file becomes one, and its file stays as it is. */
void MainComponent::save (bool as, std::function<void()> next)
{
    const auto current = session.projectFile();
    if (! as && current.hasFileExtension (sessionFile::extension)) { write (current, next); return; }
    askForText ("Save session as", current == juce::File() ? juce::String ("Untitled") : current.getFileNameWithoutExtension(), [this, next] (const juce::String& name)
    {
        const auto file = sessionFile::fileFor (session.sessionsFolder, name);
        if (file == juce::File()) { report (juce::Result::fail ("A session cannot be called \"" + name + "\".")); return; }
        if (! file.existsAsFile() || file == session.projectFile()) { write (file, next); return; }
        juce::AlertWindow::showAsync (juce::MessageBoxOptions().withTitle ("Replace this session?").withMessage ("There is a session called " + file.getFileNameWithoutExtension() + " already.")
                                          .withButton ("Replace").withButton ("Cancel"), [this, file, next] (int choice) { if (choice == 1) write (file, next); });
    });
}

void MainComponent::exportProject()
{
    const auto name = session.projectFile() == juce::File() ? juce::String ("Untitled") : session.projectFile().getFileNameWithoutExtension();
    chooser = std::make_unique<juce::FileChooser> ("Export project as a folder named", juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile (name));
    chooser->launchAsync (juce::FileBrowserComponent::saveMode, [this] (const juce::FileChooser& c)
    {
        auto folder = c.getResult();
        if (folder == juce::File()) return;
        if (folder.hasFileExtension (projectFile::extension)) folder = folder.withFileExtension ({});
        const auto file = folder.getChildFile (folder.getFileName() + projectFile::extension);
        if (! file.existsAsFile()) { report (session.exportFolder (file)); return; }
        juce::AlertWindow::showAsync (juce::MessageBoxOptions().withTitle ("Replace this project?").withMessage (file.getFullPathName() + " already exists.")
                                          .withButton ("Replace").withButton ("Cancel"), [this, file] (int choice) { if (choice == 1) report (session.exportFolder (file)); });
    });
}

juce::var MainComponent::viewState() const
{
    auto o = std::make_unique<juce::DynamicObject>();
    o->setProperty ("windows", workspace.arrangement().joinIntoString ("\n"));
    o->setProperty ("browser", browser.isVisible());
    o->setProperty ("playlist", playlist.viewState());
    o->setProperty ("pianoRoll", pianoRoll.viewState());
    return o.release();
}

void MainComponent::restoreView (const juce::var& v)
{
    if (! v.isObject()) return;
    showBrowser (v["browser"]);
    workspace.arrange (juce::StringArray::fromLines (v["windows"].toString()));
    playlist.restoreView (v["playlist"]);           // once the windows have their sizes, which limit how far they scroll
    pianoRoll.restoreView (v["pianoRoll"]);
}

void MainComponent::whenSafeToDiscard (std::function<void()> next)
{
    if (session.audioRecorder().active()) session.stop();        // keeps the take, so it counts as a change
    session.settlePlugins();
    if (! session.store.isDirty()) { next(); return; }
    juce::AlertWindow::showAsync (juce::MessageBoxOptions().withTitle ("Save your changes?").withMessage ("This project has changes that are not saved.")
                                      .withButton ("Save").withButton ("Discard").withButton ("Cancel"),
        [this, next] (int choice)
        {
            if (choice == 1) save (false, next);
            else if (choice == 2) next();
        });
}

void MainComponent::exportDialog (int bits, RenderRange range, int repeats)
{
    const auto* pattern = session.project().findPattern (session.pattern());
    chooser = std::make_unique<juce::FileChooser> (range == RenderRange::pattern ? "Export pattern" : range == RenderRange::song ? "Export song" : "Export loop region", juce::File::getSpecialLocation (juce::File::userMusicDirectory)
        .getChildFile (juce::File::createLegalFileName (range == RenderRange::pattern ? juce::String::fromUTF8 (pattern->name.c_str()) : session.title().removeCharacters ("*").trim()) + ".wav"), "*.wav");
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting, [this, bits, range, repeats] (const juce::FileChooser& c)
    {
        if (c.getResult() != juce::File()) session.startExport (c.getResult().withFileExtension ("wav"), bits, range, repeats);
    });
}

void MainComponent::showAudioSettings()
{
    auto selector = std::make_unique<juce::AudioDeviceSelectorComponent> (session.devices, 0, 256, 1, 2, true, false, true, false);
    selector->setSize (560, 480);
    showDialog ("Audio and MIDI", std::move (selector), false);
}

void MainComponent::offerRecovery()
{
    auto list = std::make_unique<RecoveryList> (session);
    if (list->rowCount() == 0) return;
    list->onRecover = [this] (const juce::String& id) { whenSafeToDiscard ([this, id] { report (session.recover (id)); if (onTitleChanged) onTitleChanged(); }); };
    showDialog ("Unsaved work", std::move (list), false);
}

void MainComponent::showPlugins() { showDialog ("Plugins", std::make_unique<PluginBrowser> (session), true); }

void MainComponent::showDialog (const juce::String& title, std::unique_ptr<juce::Component> content, bool resizable)
{
    juce::DialogWindow::LaunchOptions o;
    o.dialogTitle = title;
    o.dialogBackgroundColour = Theme::get().panel;
    o.content.setOwned (content.release());
    o.componentToCentreAround = this;
    o.useNativeTitleBar = false;
    o.resizable = resizable;
    o.launchAsync();
}
} // namespace son
