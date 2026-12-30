#include "Bars.h"
#include "../Utilities/Platform.h"
#include "SidePanels.h"

namespace son
{
juce::String formatTime (double seconds)
{
    const auto hundredths = static_cast<juce::int64> (std::max (0.0, seconds) * 100.0 + 1.0e-6);
    return juce::String (hundredths / 6000) + ":" + juce::String (hundredths / 100 % 60).paddedLeft ('0', 2) + ":" + juce::String (hundredths % 100).paddedLeft ('0', 2);
}

/** BPM: drag up or down, shift for fine steps, double-click to type. */
class TopBar::Tempo final : public juce::Slider
{
public:
    explicit Tempo (Session& s) : juce::Slider (juce::Slider::LinearBarVertical, juce::Slider::NoTextBox), session (s)
    {
        setTitle ("Tempo");
        setTooltip ("Tempo in BPM. Drag to change, shift for fine steps, double-click to type.");
        setRange (kMinBpm, kMaxBpm, 0.001);
        setSliderSnapsToMousePosition (false);
        setScrollWheelEnabled (false);
        onDragStart = [this] { session.store.beginGesture ("Tempo"); start = getValue(); };
        onDragEnd = [this] { session.store.endGesture(); };
        onValueChange = [this] { apply (getValue()); };
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        const bool fine = e.mods.isShiftDown();
        setValue (juce::roundToInt ((start - e.getDistanceFromDragStartY() * (fine ? 0.01 : 0.5)) * (fine ? 100 : 1)) / (fine ? 100.0 : 1.0));
    }
    void mouseDoubleClick (const juce::MouseEvent&) override
    {
        askForText ("Tempo (20 to 300 BPM)", juce::String (getValue(), 3), [this] (const juce::String& text)
        {
            if (const double v = text.replaceCharacter (',', '.').getDoubleValue(); v > 0) apply (juce::jlimit (kMinBpm, kMaxBpm, v));
        });
    }
    void paint (juce::Graphics& g) override
    {
        const auto& t = Theme::get();
        g.setColour (t.background);
        g.fillRect (getLocalBounds());
        g.setColour (isMouseOverOrDragging() || hasKeyboardFocus (false) ? t.accent : t.line);
        g.drawRect (getLocalBounds());
        g.setColour (t.text);
        g.setFont (monoFont (9.6f));
        g.drawText (juce::String (getValue(), 3), getLocalBounds(), juce::Justification::centred, false);
    }

private:
    void apply (double v) { session.store.edit ("Tempo", [=] (Project& p) { setTempo (p, v); }); }
    Session& session;
    double start = 140;
};

/** The pattern being edited. Click for all of them, right-click for what can be done with this one. */
class TopBar::PatternName final : public juce::Button
{
public:
    explicit PatternName (Session& s) : juce::Button ("Pattern"), session (s)
    {
        setTitle ("Pattern");
        setTooltip ("The pattern being edited. Click to choose, right-click to rename, colour, clone or delete it.");
        setTriggeredOnMouseDown (true);
    }
    void clicked (const juce::ModifierKeys& mods) override
    {
        if (mods.isPopupMenu()) { patternMenu (session, session.pattern()).showMenuAsync (juce::PopupMenu::Options().withTargetComponent (*this)); return; }
        juce::PopupMenu m;
        for (auto& p : session.project().patterns)
        {
            juce::PopupMenu::Item item (juce::String::fromUTF8 (p->name.c_str()));
            item.itemID = m.getNumItems() + 1;
            item.isTicked = p->id == session.pattern();
            item.action = [&s = session, id = p->id] { s.selectPattern (id); };
            m.addItem (std::move (item));
        }
        m.addSeparator();
        m.addSubMenu ("This pattern", patternMenu (session, session.pattern()));
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (*this).withMinimumWidth (getWidth()));
    }
    void paintButton (juce::Graphics& g, bool over, bool) override
    {
        const auto& t = Theme::get();
        const auto* p = session.project().findPattern (session.pattern());
        auto r = getLocalBounds();
        g.setColour (over ? t.raised : t.background);
        g.fillRect (r);
        g.setColour (hasKeyboardFocus (false) ? t.accent : t.line);
        g.drawRect (r);
        if (p == nullptr) return;
        const auto strip = r.removeFromLeft (9).withTrimmedLeft (5).reduced (0, 5);
        drawGlow (g, strip, t.clip (p->colour), 0.3f, 3);
        g.setColour (t.clip (p->colour));
        g.fillRect (strip);
        drawIcon (g, Icon::down, r.removeFromRight (20).withSizeKeepingCentre (9, 9), t.dim);
        drawText (g, juce::String::fromUTF8 (p->name.c_str()), r.withTrimmedLeft (8), t.text);
    }

private:
    Session& session;
};

TopBar::TopBar (Session& s, Actions a)
    : session (s), actions (std::move (a)),
      patternMode ("PAT", "Pattern mode: play the selected pattern (L switches)", [this] { session.setSongMode (false); }),
      songMode ("SONG", "Song mode: play the playlist (L switches)", [this] { session.setSongMode (true); }),
      signature ("4/4", "Time signature", [this] { showSignatureMenu(); }),
      play (Icon::play, "Play or pause (Space)", [this] { session.togglePlay(); }),
      stop (Icon::stop, "Stop (Esc)", [this] { session.stop(); }),
      record (Icon::record, "Record notes, and audio on armed tracks (R)", [this] { session.toggleRecord(); }),
      metronome (Icon::metronome, "Metronome", [this] { session.engine.metronome = ! session.engine.metronome; }),
      countIn (Icon::countIn, "Count in one bar before recording", [this] { session.engine.countInEnabled = ! session.engine.countInEnabled; }),
      loop (Icon::loop, "Loop the pattern, or the song's loop region", [this] { session.engine.looping = ! session.engine.looping; }),
      keys (Icon::keys, "Play notes with the computer keyboard", [this] { keys.setToggleState (! keys.getToggleState(), juce::dontSendNotification); actions.typingKeysChanged (keys.getToggleState()); }),
      undo (Icon::undo, "Undo", [this] { session.store.undo(); }), redo (Icon::redo, "Redo", [this] { session.store.redo(); }),
      save (Icon::save, "Save the project", [this] { actions.save(); }), bounce (Icon::bounce, "Export as WAV", [this] { actions.bounce(); }),
      help (Icon::help, "Keyboard shortcuts (F1)", [this] { actions.help(); }),
      previous (Icon::left, "Previous pattern", [this] { stepPattern (-1); }), next (Icon::right, "Next pattern", [this] { stepPattern (1); }),
      addPattern (Icon::plus, "New pattern", [this] { newPattern (session); }),
      master ("Master volume", 0, kMaxFader, 1.0, formatDb, "VOL"), swing ("Swing", 0, 1, 0, formatPercent, "SWING")
{
    for (std::size_t i = 0; i < menus.size(); ++i)
    {
        menus[i] = std::make_unique<CharButton> (menuNames[i], juce::String (menuNames[i]) + " menu");
        menus[i]->onClick = [this, i] { actions.menuFor (static_cast<int> (i)).showMenuAsync (juce::PopupMenu::Options().withTargetComponent (*menus[i])); };
        addAndMakeVisible (*menus[i]);
    }
    for (auto& w : actions.windows)
    {
        windows.push_back (std::make_unique<IconButton> (w.icon, w.name, w.toggle));
        windows.back()->solid = true;
        addAndMakeVisible (*windows.back());
    }
    tempo = std::make_unique<Tempo> (session);
    patternName = std::make_unique<PatternName> (session);
    record.onColour = record.restColour = [] { return Theme::get().warn; };
    record.solid = play.prominent = signature.edged = true;
    for (auto* b : { &metronome, &countIn, &loop, &keys, &undo, &redo, &save, &bounce, &help }) b->framed = false;
    play.onColour = metronome.onColour = countIn.onColour = loop.onColour = keys.onColour = [] { return Theme::get().second; };
    master.setSkewFactor (0.5);
    swing.bind (session, "Swing", [this] { return static_cast<double> (session.project().swing); }, [] (Project& p, double v) { p.swing = static_cast<float> (v); });
    master.bind (session, "Master volume", [this] { return static_cast<double> (session.project().master().volume); }, [] (Project& p, double v) { p.editMaster().volume = static_cast<float> (v); });
    master.setTarget (session, { kMasterId, "volume" });
    for (auto* c : std::initializer_list<juce::Component*> { &patternMode, &songMode, &signature, &play, &stop, &record, &metronome, &countIn, &loop, &keys, &undo, &redo, &save, &bounce, &help,
                                                             &previous, &next, &addPattern, patternName.get(), tempo.get(), &swing, &master }) addAndMakeVisible (c);
    inBars = session.settings->getBoolValue ("timeInBars", false);
    session.addListener (this);
    projectChanged();
    timerCallback();
    startTimerHz (30);
}
TopBar::~TopBar() { session.removeListener (this); }

void TopBar::projectChanged()
{
    const auto& p = session.project();
    tempo->setValue (p.bpm, juce::dontSendNotification);
    signature.setText (juce::String (p.timeSignature.numerator) + "/" + juce::String (p.timeSignature.denominator));
    swing.refresh();
    master.refresh();
    undo.setEnabled (session.store.canUndo());
    redo.setEnabled (session.store.canRedo());
    patternName->repaint();
}

void TopBar::stepPattern (int by)
{
    const auto& all = session.project().patterns;
    const auto n = static_cast<int> (all.size());
    for (int i = 0; i < n; ++i)
        if (all[static_cast<std::size_t> (i)]->id == session.pattern()) { session.selectPattern (all[static_cast<std::size_t> ((i + by + n) % n)]->id); return; }
}

void TopBar::refreshWindows()
{
    for (std::size_t i = 0; i < windows.size(); ++i) windows[i]->setToggleState (actions.windows[i].isOpen(), juce::dontSendNotification);
}

void TopBar::showSignatureMenu()
{
    juce::PopupMenu m;
    for (auto sig : { TimeSignature { 2, 4 }, { 3, 4 }, { 4, 4 }, { 5, 4 }, { 6, 4 }, { 7, 4 }, { 5, 8 }, { 6, 8 }, { 7, 8 }, { 9, 8 }, { 12, 8 } })
        m.addItem (juce::String (sig.numerator) + "/" + juce::String (sig.denominator), true, session.project().timeSignature == sig,
                   [this, sig] { session.store.edit ("Time signature", [=] (Project& p) { p.timeSignature = sig; }); });
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (signature));
}

void TopBar::resized()
{
    auto r = getLocalBounds().reduced (8, 4);
    auto top = r.removeFromTop (35).reduced (0, 2), low = r.withTrimmedTop (2).reduced (0, 1);
    const auto gap = [] (juce::Rectangle<int>& row, int by) { row.removeFromLeft (by); };

    for (auto& m : menus) m->setBounds (top.removeFromLeft (m->idealWidth()).reduced (0, 2));
    gap (top, 8);
    patternMode.setBounds (top.removeFromLeft (40));
    songMode.setBounds (top.removeFromLeft (46));
    gap (top, 6);
    for (auto* b : { &play, &stop, &record }) b->setBounds (top.removeFromLeft (33));
    gap (top, 6);
    tempo->setBounds (top.removeFromLeft (84).reduced (0, 2));
    gap (top, 6);
    for (auto* b : { &metronome, &countIn, &loop, &keys }) b->setBounds (top.removeFromLeft (29));
    gap (top, 8);
    positionArea = top.removeFromLeft (136);
    for (auto* b : { &help, &bounce, &save, &redo, &undo }) b->setBounds (top.removeFromRight (29));
    gap (top, 8);
    top.removeFromRight (8);
    monitorArea = top;
    auto monitor = monitorArea.reduced (6, 3);
    statsArea = monitor.removeFromRight (15 * 7);
    meterArea = monitor.removeFromRight (18).withTrimmedRight (6);
    scopeArea = monitor.withTrimmedRight (6);

    master.setBounds (low.removeFromLeft (38));
    swing.setBounds (low.removeFromLeft (38));
    gap (low, 6);
    auto buttons = low.removeFromRight (static_cast<int> (windows.size()) * 33).withSizeKeepingCentre (static_cast<int> (windows.size()) * 33, 31);
    for (auto& w : windows) w->setBounds (buttons.removeFromLeft (33));
    low.removeFromRight (10);
    auto picker = low.removeFromRight (236).withSizeKeepingCentre (236, 27);
    previous.setBounds (picker.removeFromLeft (22));
    addPattern.setBounds (picker.removeFromRight (26));
    next.setBounds (picker.removeFromRight (22));
    patternName->setBounds (picker.reduced (2, 1));
    low.removeFromRight (8);
    signature.setBounds (low.removeFromRight (48).withSizeKeepingCentre (48, 29));
    low.removeFromRight (8);
    hintArea = low.withSizeKeepingCentre (low.getWidth(), 27);
}

void TopBar::mouseDown (const juce::MouseEvent& e)
{
    if (! positionArea.contains (e.getPosition())) return;
    inBars = ! inBars;
    session.settings->setValue ("timeInBars", inBars);
    timerCallback();
}

void TopBar::timerCallback()
{
    const auto state = session.engine.state();
    play.setToggleState (state == TransportState::playing || state == TransportState::countIn, juce::dontSendNotification);
    play.setIcon (state == TransportState::playing ? Icon::pause : Icon::play);
    record.setToggleState (session.engine.recording, juce::dontSendNotification);
    loop.setToggleState (session.engine.looping, juce::dontSendNotification);
    songMode.setToggleState (session.songMode(), juce::dontSendNotification);
    patternMode.setToggleState (! session.songMode(), juce::dontSendNotification);
    metronome.setToggleState (session.engine.metronome, juce::dontSendNotification);
    countIn.setToggleState (session.engine.countInEnabled, juce::dontSendNotification);

    const double at = session.engine.positionTicks();
    const auto text = state == TransportState::countIn ? juce::String ("COUNT")
                    : inBars ? juce::String (formatPosition (static_cast<Tick> (at), session.project().timeSignature))
                             : formatTime (ticksToSeconds (at, session.project().bpm));
    if (text != position) { position = text; repaint (positionArea); }

    if (++ticks % 8 == 1)
    {
        auto* device = session.devices.getCurrentAudioDevice();
        const int dropouts = device != nullptr ? device->getXRunCount() : 0;
        const auto now = "CPU " + juce::String (session.devices.getCpuUsage() * 100.0, 1) + "%\n" + juce::String (static_cast<int> (platform::memoryUsed() / (1024 * 1024))) + "MB "
                       + (dropouts > 0 ? juce::String (dropouts) + " DROP" : juce::String (session.engine.voiceCount()) + " VOX");
        if (now != stats) { stats = now; repaint (statsArea); }
    }

    const auto fall = [] (float now, float next) { return std::max (next, now * 0.82f); };
    const float l = fall (left, session.engine.peakLeft.exchange (0)), r = fall (right, session.engine.peakRight.exchange (0));
    if (l > 1.0f || r > 1.0f) clipHold = 45; else if (clipHold > 0) --clipHold;
    if (std::abs (l - left) + std::abs (r - right) > 1.0e-4f || clipHold == 1) repaint (meterArea);
    left = l; right = r;

    session.engine.readScope (scope.data());
    const bool heard = std::any_of (scope.begin(), scope.end(), [] (float v) { return std::abs (v) > 0.0005f; });
    if (heard || sounding) repaint (scopeArea);
    sounding = heard;
}

void TopBar::paint (juce::Graphics& g)
{
    const auto& t = Theme::get();
    g.fillAll (t.background);
    g.setColour (t.line);
    g.fillRect (0, getHeight() - 1, getWidth(), 1);
    for (auto& area : { positionArea, monitorArea, hintArea }) g.drawRect (area);

    const auto place = positionArea.withTrimmedBottom (inBars ? 0 : 7);
    g.setFont (monoFont (13.0f));
    for (auto [x, y] : { std::pair { -2, 0 }, { 2, 0 }, { 0, -2 }, { 0, 2 }, { -1, -1 }, { 1, 1 }, { 1, -1 }, { -1, 1 } })     // it shines
    {
        g.setColour (t.accent.withAlpha (t.isPaper() ? 0.03f : 0.09f));
        g.drawText (position, place.translated (x, y), juce::Justification::centred, false);
    }
    drawBold (g, position, place, t.text, juce::Justification::centred, 13.0f);
    if (! inBars)
    {
        g.setFont (monoFont (5.4f));
        g.setColour (t.dim);
        g.drawText ("M : S : CS", positionArea.withTrimmedTop (positionArea.getHeight() - 11), juce::Justification::centred, false);
    }
    g.setFont (monoFont (7.0f));
    g.setColour (t.dim);
    g.drawText (stats.upToFirstOccurrenceOf ("\n", false, false), statsArea.withHeight (statsArea.getHeight() / 2), juce::Justification::centredLeft, false);
    g.drawText (stats.fromFirstOccurrenceOf ("\n", false, false), statsArea.withTrimmedTop (statsArea.getHeight() / 2), juce::Justification::centredLeft, false);
    drawText (g, session.status(), hintArea.reduced (10, 0), t.dim);

    if (scopeArea.getWidth() > 40)
    {
        const juce::Graphics::ScopedSaveState saved (g);
        g.reduceClipRegion (scopeArea);
        const float middle = static_cast<float> (scopeArea.getCentreY()), reach = static_cast<float> (scopeArea.getHeight()) / 2 - 2;
        g.setColour (t.accent.withAlpha (0.28f));
        g.fillRect (scopeArea.withY (juce::roundToInt (middle)).withHeight (1));
        // From where the wave rises through the middle, so that a steady note stands still.
        constexpr std::size_t shown = Engine::scopeSize / 2;
        std::size_t from = 0;
        for (std::size_t i = 1; i < Engine::scopeSize - shown; ++i) if (scope[i - 1] <= 0 && scope[i] > 0) { from = i; break; }
        const auto width = static_cast<std::size_t> (scopeArea.getWidth());
        std::vector<Column> columns (width);
        for (std::size_t x = 0; x < width; ++x)
        {
            float low = 1, high = -1;
            for (auto i = from + x * shown / width, end = std::max (i + 1, from + (x + 1) * shown / width); i < end; ++i) { low = std::min (low, scope[i]); high = std::max (high, scope[i]); }
            columns[x] = { middle - juce::jlimit (-1.0f, 1.0f, high) * reach, middle - juce::jlimit (-1.0f, 1.0f, low) * reach };
        }
        if (sounding) drawWave (g, scopeArea.getX(), middle, columns, {});
    }
    for (int side = 0; side < 2; ++side)
    {
        const float lit = juce::jlimit (0.0f, 1.0f, (juce::Decibels::gainToDecibels (side == 0 ? left : right, -60.0f) + 60.0f) / 60.0f);
        const int count = meterArea.getHeight() / 3;
        for (int i = 0; i < count; ++i)
        {
            const float where = static_cast<float> (i) / static_cast<float> (count);
            g.setColour (where < lit ? (clipHold > 0 ? t.warn : where > 0.72f ? t.text : where > 0.3f ? t.accent : t.second) : t.line);
            g.fillRect (meterArea.getX() + side * 6, meterArea.getBottom() - 3 * (i + 1), 5, 2);
        }
    }
}
} // namespace son
