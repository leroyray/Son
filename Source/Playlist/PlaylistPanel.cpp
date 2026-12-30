#include "PlaylistPanel.h"
#include "../Mixer/MixerPanel.h"
#include "../UI/Dragging.h"
#include <unordered_map>

namespace son
{
namespace
{
juce::String utf8 (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }
juce::String formatSemitones (double st)
{
    const bool whole = std::abs (st - std::round (st)) < 0.005;
    return (st > 0 ? "+" : "") + juce::String (st, whole ? 0 : 2) + " st";
}
/** What a clip is drawn on: nearly black, so that its name and its light stand out from the koi. */
void paintClipBody (juce::Graphics& g, const Theme& t, juce::Rectangle<int> r, int labelHeight, juce::Colour colour, bool silent, bool selected)
{
    drawGlow (g, r, selected ? t.text : colour, silent ? 0.0f : selected ? 0.4f : 0.2f, selected ? 5 : 2);
    g.setColour (t.background.interpolatedWith (colour, 0.03f).withAlpha (0.95f));
    g.fillRect (r);
    g.setColour (colour.withMultipliedAlpha (silent ? 0.6f : 1.0f));
    g.fillRect (r.withHeight (labelHeight));
}
void paintClipName (juce::Graphics& g, const Theme& t, const juce::String& text, juce::Rectangle<int> area) { drawBold (g, text, area, t.background, juce::Justification::centredLeft, 6.6f); }

/** The three lines of a drum pattern. */
enum class Drum { hat, other, kick };
Drum drumFor (const std::string& name)
{
    const auto n = utf8 (name).toLowerCase();
    const auto has = [&] (std::initializer_list<const char*> words) { return std::any_of (words.begin(), words.end(), [&] (auto* w) { return n.contains (w); }); };
    return has ({ "kick", "bd", "808" }) ? Drum::kick : has ({ "hat", "hh", "ride", "crash", "cymbal", "shaker" }) ? Drum::hat : Drum::other;
}
constexpr int kMinTrackHeight = 24, kMaxTrackHeight = 160;
}

// ---- Track header ---------------------------------------------------------

class PlaylistPanel::Header final : public juce::Component
{
public:
    Header (PlaylistPanel& p, Id track)
        : id (track), panel (p),
          mute ("M", "Mute track", [this] { flip ("Mute track", &Track::mute); }),
          solo ("S", "Solo track", [this] { flip ("Solo track", &Track::solo); }),
          arm ("R", "Arm for audio recording", [this] { change ([] (auto& i) { i.armed = ! i.armed; }); })
    {
        arm.onColour = [] { return Theme::get().warn; };
        addAndMakeVisible (arm);
        mute.onColour = [] { return Theme::get().warn; };
        solo.onColour = [] { return Theme::get().second; };
        addAndMakeVisible (mute);
        addAndMakeVisible (solo);
    }
    void refresh()
    {
        const auto* t = track();
        if (t == nullptr) return;
        setTitle ("Track " + utf8 (t->name));
        mute.setToggleState (t->mute, juce::dontSendNotification);
        solo.setToggleState (t->solo, juce::dontSendNotification);
        arm.setToggleState (panel.session.trackInput (id).armed, juce::dontSendNotification);
        repaint();
    }
    void resized() override
    {
        auto r = getLocalBounds().removeFromTop (std::min (getHeight(), 30)).withTrimmedRight (4);
        solo.setBounds (r.removeFromRight (28));
        mute.setBounds (r.removeFromRight (28));
        arm.setBounds (r.removeFromRight (28));
    }
    void paint (juce::Graphics& g) override
    {
        const auto& t = Theme::get();
        const auto* data = track();
        if (data == nullptr) return;
        g.setColour (t.panel.interpolatedWith (t.raised, 0.7f));
        g.fillRect (getLocalBounds().withTrimmedBottom (1));
        g.setColour (t.clip (data->colour).withMultipliedAlpha (data->mute ? 0.4f : 1.0f));
        g.fillRect (0, 0, 3, getHeight() - 1);
        drawText (g, utf8 (data->name), { 12, 0, getWidth() - 102, std::min (getHeight(), 30) }, data->mute ? t.dim : t.text);
        const auto input = panel.session.trackInput (id);
        if (! input.armed && ! input.monitor) return;
        const juce::Rectangle<int> meter (12, getHeight() - 7, getWidth() - 20, 3);
        const double db = juce::Decibels::gainToDecibels (panel.session.inputLevel (input.inputs), -60.0f);
        g.setColour (t.line);
        g.fillRect (meter);
        g.setColour (db > -1.0 ? t.warn : t.accent);
        g.fillRect (meter.withWidth (juce::roundToInt (meter.getWidth() * juce::jlimit (0.0, 1.0, (db + 60.0) / 60.0))));
        if (getHeight() < 50) return;
        g.setFont (monoFont (7.0f));
        g.setColour (t.dim);
        g.drawText (nameOf (input.inputs) + (input.monitor ? ", heard live" : ""), 12, 28, getWidth() - 20, 14, juce::Justification::centredLeft, true);
    }
    void mouseMove (const juce::MouseEvent& e) override { setMouseCursor (onEdge (e.y) ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor); }
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu()) { showMenu(); return; }
        resizing = onEdge (e.y);
        startHeight = getHeight();
        if (resizing) panel.session.store.beginGesture ("Track height");
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (resizing) panel.editProject ("Track height", [&] (Project& p) { p.editTrack (id)->height = juce::jlimit (kMinTrackHeight, kMaxTrackHeight, startHeight + e.getDistanceFromDragStartY()); });
    }
    void mouseUp (const juce::MouseEvent&) override { if (std::exchange (resizing, false)) panel.session.store.endGesture(); }
    void mouseDoubleClick (const juce::MouseEvent& e) override { if (! onEdge (e.y)) rename(); }

    void showLevel()
    {
        const auto input = panel.session.trackInput (id);
        if (input.armed || input.monitor) repaint (0, getHeight() - 8, getWidth(), 6);
    }

    const Id id;

private:
    [[nodiscard]] juce::String nameOf (InputPair p) const
    {
        const auto names = panel.session.inputNames();
        const auto one = [&] (int c) { return names[c].isNotEmpty() ? names[c] : "Input " + juce::String (c + 1); };
        return p.right >= 0 ? one (p.left) + " + " + one (p.right) : one (p.left);
    }
    void change (const std::function<void (Session::TrackInput&)>& fn)
    {
        auto input = panel.session.trackInput (id);
        fn (input);
        const auto r = panel.session.setTrackInput (id, input);
        if (r.failed()) { if (panel.onProblem) panel.onProblem (r); }
        else if (input.armed) panel.session.setStatus (utf8 (track()->name) + " is armed; press R or [REC] to record");
        refresh();
    }
    [[nodiscard]] juce::PopupMenu inputMenu()
    {
        const auto current = panel.session.trackInput (id);
        juce::PopupMenu m;
        const int count = std::max (1, panel.session.inputNames().size());
        const auto add = [&] (InputPair p) { m.addItem (nameOf (p), true, current.inputs.left == p.left && current.inputs.right == p.right, [safe = juce::Component::SafePointer<Header> (this), p] { if (safe != nullptr) safe->change ([&] (auto& i) { i.inputs = p; }); }); };
        for (int c = 0; c < count; ++c) add ({ c, -1 });
        for (int c = 0; c + 1 < count; c += 2) add ({ c, c + 1 });
        return m;
    }
    [[nodiscard]] const Track* track() const { return panel.session.project().findTrack (id); }
    [[nodiscard]] bool onEdge (int y) const { return y >= getHeight() - 5; }
    void flip (const char* name, bool Track::* member)
    {
        panel.editProject (name, [&] (Project& p) { auto* t = p.editTrack (id); t->*member = ! (t->*member); });
    }
    void rename()
    {
        askForText ("Rename track", utf8 (track()->name), [&s = panel.session, target = id] (const juce::String& text)
        {
            s.store.edit ("Rename track", [&] (Project& p) { if (auto* t = p.editTrack (target)) t->name = text.toStdString(); });
        });
    }
    void showMenu()
    {
        auto& store = panel.session.store;
        const auto& tracks = panel.session.project().tracks;
        const auto target = id;
        const int index = static_cast<int> (std::find_if (tracks.begin(), tracks.end(), [=] (auto& t) { return t.id == target; }) - tracks.begin());
        const auto action = [&store, target] (const char* name, std::function<void (Project&, Id)> fn) { return [&store, target, name, fn] { store.edit (name, [&] (Project& p) { fn (p, target); }); }; };
        juce::PopupMenu m;
        m.addItem ("Rename...", [safe = juce::Component::SafePointer<Header> (this)] { if (safe != nullptr) safe->rename(); });
        m.addSubMenu ("Colour", colourMenu (track()->colour, [&store, target] (int c) { store.edit ("Track colour", [&] (Project& p) { p.editTrack (target)->colour = c; }); }));
        const auto input = panel.session.trackInput (id);
        const auto flipInput = [safe = juce::Component::SafePointer<Header> (this)] (bool Session::TrackInput::* member) { return [safe, member] { if (safe != nullptr) safe->change ([&] (auto& i) { i.*member = ! (i.*member); }); }; };
        m.addSeparator();
        m.addItem ("Import audio...", [safe = juce::Component::SafePointer<PlaylistPanel> (&panel), target] { if (safe != nullptr) safe->browseAudio (target); });
        m.addItem ("Arm for recording", true, input.armed, flipInput (&Session::TrackInput::armed));
        m.addSubMenu ("Record from", inputMenu());
        m.addItem ("Hear the input live (use headphones)", true, input.monitor, flipInput (&Session::TrackInput::monitor));
        m.addSubMenu ("Send its audio to", mixerTrackMenu (panel.session.project(), track()->mixerTrack, [] (Id) { return true; }, [&store, target] (Id to)
        {
            store.edit ("Track route", [&] (Project& p) { if (auto* t = p.editTrack (target)) t->mixerTrack = to; });
        }));
        m.addSeparator();
        m.addItem ("Select its clips", [safe = juce::Component::SafePointer<PlaylistPanel> (&panel), target]
        {
            if (safe == nullptr) return;
            safe->selection.clear();
            for (auto& c : *safe->session.project().clips) if (c.track == target) safe->selection.insert (c.id);
            safe->projectChanged();
        });
        m.addItem ("Move up", index > 0, false, action ("Move track", [index] (Project& p, Id t) { moveTrack (p, t, index - 1); }));
        m.addItem ("Move down", index + 1 < static_cast<int> (tracks.size()), false, action ("Move track", [index] (Project& p, Id t) { moveTrack (p, t, index + 1); }));
        m.addItem ("Delete track and its clips", tracks.size() > 1, false, action ("Delete track", [] (Project& p, Id t) { removeTrack (p, t); }));
        m.showMenuAsync (juce::PopupMenu::Options().withMousePosition());
    }

    PlaylistPanel& panel;
    CharButton mute, solo, arm;
    bool resizing = false;
    int startHeight = 0;
};

// ---- Audio strip ----------------------------------------------------------

/** Settings of the selected audio clips, below the grid. */
class PlaylistPanel::AudioStrip final : public juce::Component
{
public:
    static constexpr int height = 72;
    explicit AudioStrip (PlaylistPanel& p)
        : panel (p), gain ("Clip gain", -60.0, 24.0, 0.0, [] (double db) { return db <= -60.0 ? juce::String ("-inf dB") : juce::String (db, 1) + " dB"; }),
          fadeIn ("Fade in", 0.0, 30.0, 0.0, formatSeconds), fadeOut ("Fade out", 0.0, 30.0, 0.0, formatSeconds),
          pitch ("Pitch", -kMaxSemitones, kMaxSemitones, 0.0, [] (double st) { return formatSemitones (st); }), length ("Length", 25.0, 400.0, 100.0, [] (double v) { return juce::String (v, 1) + "%"; }),
          reverse ("REVERSE", "Reverse the clip", [this] { panel.editAudioClips ("Reverse clips", reverseAudio); }),
          normalize ("NORMALIZE", "Set the gain so the loudest moment reaches 0 dB", [this] { panel.normalize(); }),
          tempo ("FIT TEMPO", "Fit the clip to the tempo", [this] { panel.tempoMenu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (tempo)); }),
          take ("TAKE", "Choose a take", [this] { panel.takeMenu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (take)); })
    {
        const auto bind = [this] (LineSlider& s, const char* name, std::function<double (const AudioRegion&)> read, std::function<void (AudioRegion&, double)> write)
        {
            s.bind (panel.session, name, [this, read] { const auto* c = panel.firstAudioClip(); return c != nullptr ? read (c->audio) : 0.0; },
                    [this, write] (Project& project, double v) { editAudio (project, panel.selection, [&] (AudioRegion& a) { write (a, v); }); });
            addAndMakeVisible (s);
        };
        for (auto* s : { &fadeIn, &fadeOut }) s->setSkewFactorFromMidPoint (1.0);
        bind (gain, "Clip gain", [] (const AudioRegion& a) { return juce::Decibels::gainToDecibels (static_cast<double> (a.gain), -60.0); },
              [] (AudioRegion& a, double v) { a.gain = static_cast<float> (juce::Decibels::decibelsToGain (v, -60.0)); });
        bind (fadeIn, "Fade in", [] (const AudioRegion& a) { return a.fadeIn; }, [] (AudioRegion& a, double v) { a.fadeIn = std::min (v, std::max (0.0, a.seconds - a.fadeOut)); });
        bind (fadeOut, "Fade out", [] (const AudioRegion& a) { return a.fadeOut; }, [] (AudioRegion& a, double v) { a.fadeOut = std::min (v, std::max (0.0, a.seconds - a.fadeIn)); });
        length.setSkewFactorFromMidPoint (100.0);
        bind (pitch, "Clip pitch", [] (const AudioRegion& a) { return a.semitones; },
              [] (AudioRegion& a, double v) { a.semitones = juce::ModifierKeys::currentModifiers.isShiftDown() ? std::round (v * 100.0) / 100.0 : std::round (v); });
        bind (length, "Clip length", [] (const AudioRegion& a) { return a.stretch * 100.0; },
              [this] (AudioRegion& a, double v) { stretchBy (a, std::round (v * 10.0) / 1000.0, panel.session.project().bpm); });
        tempo.onColour = [] { return Theme::get().accent; };
        reverse.onColour = [] { return Theme::get().second; };
        for (auto* b : { &reverse, &normalize, &tempo }) addAndMakeVisible (b);
        addChildComponent (take);
    }
    void refresh()
    {
        const auto* c = panel.firstAudioClip();
        if (c == nullptr) return;
        for (auto* s : { &gain, &fadeIn, &fadeOut, &pitch, &length }) s->refresh();
        const double bpm = c->audio.sourceBpm;
        tempo.setToggleState (bpm > 0, juce::dontSendNotification);
        tempo.setText (bpm > 0 ? "FIT " + juce::String (bpm, 1) : juce::String ("FIT TEMPO"));
        reverse.setToggleState (c->audio.reversed, juce::dontSendNotification);
        const auto takes = c->audio.takes.size();
        take.setVisible (takes > 1);
        take.setText ("TAKE " + juce::String (c->audio.take + 1) + "/" + juce::String (static_cast<int> (takes)));
        resized();
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (8, 3);
        const int row = r.getHeight() / 3;
        auto top = r.removeFromTop (row), bottom = r.removeFromBottom (row);
        const int half = r.getWidth() / 2;
        gain.setBounds (top.removeFromLeft (half - 8));
        fadeIn.setBounds (r.removeFromLeft (half - 8));
        top.removeFromLeft (16);
        r.removeFromLeft (16);
        fadeOut.setBounds (r);
        pitch.setBounds (bottom.removeFromLeft (half - 8));
        bottom.removeFromLeft (16);
        length.setBounds (bottom);
        for (auto* b : { &reverse, &normalize, &tempo, &take }) b->setBounds (top.removeFromLeft (b->idealWidth()));
    }
    void paint (juce::Graphics& g) override
    {
        g.setColour (Theme::get().line);
        g.fillRect (getLocalBounds().removeFromTop (1));
    }

private:
    PlaylistPanel& panel;
    LineSlider gain, fadeIn, fadeOut, pitch, length;
    CharButton reverse, normalize, tempo, take;
};

// ---- Grid -----------------------------------------------------------------

class PlaylistPanel::Grid final : public juce::Component
{
public:
    explicit Grid (PlaylistPanel& p) : panel (p)
    {
        setTitle ("Playlist grid");
        setBufferedToImage (true);                          // the koi swim behind it, so it is not opaque
        setWantsKeyboardFocus (true);
    }

    [[nodiscard]] int xForTick (double t) const { return juce::roundToInt (juce::jlimit (-1.0e6, 1.0e6, (t - panel.view.scrollTicks) * panel.view.pixelsPerTick)); }
    [[nodiscard]] Tick tickForX (int x) const { return std::max<Tick> (0, static_cast<Tick> (std::floor (x / panel.view.pixelsPerTick + panel.view.scrollTicks))); }

    void paint (juce::Graphics& g) override
    {
        const auto& t = Theme::get();
        const auto& project = panel.session.project();
        const auto sig = project.timeSignature;
        const juce::Rectangle<int> area (0, topHeight, getWidth(), getHeight() - topHeight);

        {
            const juce::Graphics::ScopedSaveState saved (g);
            g.reduceClipRegion (area);
            for (std::size_t i = 0; i < project.tracks.size(); ++i)
            {
                juce::Rectangle<int> row (0, panel.trackTop (i), getWidth(), project.tracks[i].height);
                g.setColour (i % 2 == 0 ? t.raised.withAlpha (0.16f) : t.background.withAlpha (0.25f));
                g.fillRect (row);
                g.setColour (t.line.withAlpha (0.8f));
                g.fillRect (row.removeFromBottom (1));
            }
            // Steps where there is room for them, whatever the snap; then beats, then bars.
            const auto fits = [&] (Tick t) { return static_cast<double> (t) * panel.view.pixelsPerTick >= 9.0; };
            Tick fine = fits (kStepTicks) ? kStepTicks : fits (sig.beatTicks()) ? sig.beatTicks() : sig.barTicks();
            while (! fits (fine)) fine *= 2;
            for (Tick at = floorTo (tickForX (0), fine); xForTick (static_cast<double> (at)) < getWidth(); at += fine)
            {
                g.setColour (at % (sig.barTicks() * 4) == 0 ? t.bright.withAlpha (0.68f) : at % sig.barTicks() == 0 ? t.dim.withAlpha (0.68f) : t.dim.withAlpha (at % sig.beatTicks() == 0 ? 0.42f : 0.27f));
                g.fillRect (xForTick (static_cast<double> (at)), area.getY(), 1, area.getHeight());
            }
            paintClips (g, t, project, area);
            paintRecording (g, t, project);
            if (project.hasLoop())
                for (auto edge : { project.loopStart, project.loopEnd }) { g.setColour (t.second.withAlpha (0.6f)); g.fillRect (xForTick (static_cast<double> (edge)), area.getY(), 1, area.getHeight()); }
            if (project.clips->empty())
                if (const auto* pattern = project.findPattern (panel.session.pattern()))
                {
                    const auto& picked = panel.session.pickedClip();
                    const auto hint = "Click to place \"" + utf8 (picked ? picked->audio.name : pattern->name) + "\". Drop audio files here to import them.";
                    g.setColour (t.background.withAlpha (0.8f));                // koi may swim behind it
                    g.fillRect (area.withSizeKeepingCentre (std::min (area.getWidth(), (hint.length() + 4) * kCellW), kCellH + 10));
                    drawText (g, hint, area, t.text, juce::Justification::centred);
                }
            if (panel.dropAt)
            {
                const auto row = trackAt (panel.dropAt->y);
                const auto& tracks = project.tracks;
                const int y = row ? panel.trackTop (*row) : panel.trackTop (tracks.size()), x = xForTick (static_cast<double> (dropTick (panel.dropAt->x)));
                const juce::Rectangle<int> place (x, y, juce::roundToInt (static_cast<double> (sig.barTicks()) * panel.view.pixelsPerTick), row ? tracks[*row].height - 1 : 40);
                g.setColour (t.accent.withAlpha (0.25f));
                g.fillRect (place);
                g.setColour (t.accent);
                g.drawRect (place);
            }
            if (marquee) { g.setColour (t.accent.withAlpha (0.15f)); g.fillRect (*marquee); g.setColour (t.accent); g.drawRect (*marquee); }
        }
        paintRuler (g, t, project, sig);
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        const auto hit = clipAt (e.getPosition());
        const bool edges = hit && (panel.tool == Tool::draw || panel.tool == Tool::select) && (fadeAt (e.getPosition(), *hit) != 0 || edgeAt (e.x, *hit) != 0);
        if (hit && menuButton (*hit).contains (e.getPosition())) { setMouseCursor (juce::MouseCursor::PointingHandCursor); return; }
        if (hit && ! edges && picksUp (e.getPosition(), *hit)) { setMouseCursor (juce::MouseCursor::CopyingCursor); return; }
        setMouseCursor (edges ? juce::MouseCursor::LeftRightResizeCursor : hit && panel.tool == Tool::slice ? juce::MouseCursor::CrosshairCursor : juce::MouseCursor::NormalCursor);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        grabKeyboardFocus();
        const auto p = e.getPosition();
        lastPoint = p;
        pressedName = 0;
        original = *panel.session.project().clips;
        if (e.mods.isMiddleButtonDown()) { begin (Drag::pan); panStart = panel.view; return; }
        if (p.y < topHeight)
        {
            if (e.mods.isPopupMenu()) { begin (Drag::loop, "Loop region"); loopFrom = snapped (tickForX (p.x)); }
            else { begin (Drag::seek); mouseDrag (e); }
            return;
        }
        const auto hit = clipAt (p);
        if (panel.tool == Tool::erase || e.mods.isPopupMenu()) { begin (Drag::erase, "Erase clips"); eraseAt (p); return; }
        if (hit && menuButton (*hit).contains (p))
        {
            if (! panel.selection.contains (hit->id)) { panel.selection = { hit->id }; panel.selectionMoved(); }
            repaint();
            panel.showClipMenu (localAreaToGlobal (menuButton (*hit)));
            return;
        }
        if (panel.tool == Tool::mute)
        {
            begin (Drag::mute, "Mute clips");
            if (hit) { muteTo = ! hit->muted; muteAt (p); }
            return;
        }
        if (hit && ! e.mods.isShiftDown() && picksUp (p, *hit)) pressedName = hit->id;       // unless this becomes a drag
        if (panel.tool == Tool::slice)
        {
            if (pressedName != 0) return;
            if (hit) panel.editProject ("Slice clip", [&] (Project& x) { splitClip (x, hit->id, snapped (tickForX (p.x))); });
            return;
        }
        if (hit)
        {
            if (e.mods.isShiftDown()) { if (panel.selection.erase (hit->id) == 0) panel.selection.insert (hit->id); }
            else if (! panel.selection.contains (hit->id)) panel.selection = { hit->id };
            grabbed = *hit;
            if (const int fade = fadeAt (p, *hit); fade != 0) { begin (fade < 0 ? Drag::fadeIn : Drag::fadeOut, fade < 0 ? "Fade in" : "Fade out"); return; }
            const int edge = edgeAt (p.x, *hit);
            if (edge > 0 && e.mods.isAltDown() && hit->isAudio()) { begin (Drag::stretch, "Stretch clips"); repaint(); return; }
            begin (edge > 0 ? Drag::end : edge < 0 ? Drag::start : Drag::move, edge == 0 ? "Move clips" : "Resize clips");
            if (hit->isPattern()) panel.session.selectPattern (hit->pattern);
            panel.selectionMoved();
            repaint();
            return;
        }
        if (panel.tool == Tool::select || e.mods.isCtrlDown() || e.mods.isCommandDown())
        {
            begin (Drag::marquee);
            if (! e.mods.isShiftDown()) panel.selection.clear();
            before = panel.selection;
            panel.selectionMoved();
            repaint();
            return;
        }
        const auto row = trackAt (p.y);
        if (! row) return;
        if (const auto& picked = panel.session.pickedClip())
        {
            begin (Drag::move, "Draw clip");
            ClipSelection made;
            panel.editProject ("Draw clip", [&] (Project& x)
            {
                auto copy = *picked;
                copy.track = x.tracks[*row].id;
                made = pasteClips (x, { copy }, floorTo (tickForX (p.x), panel.snapTicks()));
            });
            original = *panel.session.project().clips;
            grabbed = original.back();
            panel.selection = made;
            panel.selectionMoved();
            repaint();
            return;
        }
        const bool first = original.empty() && ! panel.session.songMode();
        begin (Drag::move, "Add clip");
        Clip made;
        panel.editProject ("Add clip", [&] (Project& x)
        {
            made = { x.nextId++, x.tracks[*row].id, panel.session.pattern(), floorTo (tickForX (p.x), panel.snapTicks()), panel.session.currentPatternLength() };
            x.clips.write().push_back (made);
        });
        grabbed = made;
        original = *panel.session.project().clips;
        panel.selection = { made.id };
        if (first) panel.session.setStatus ("clip added; press L or SONG to play the playlist");
        repaint();
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        const auto p = e.getPosition();
        const bool moved = std::abs (e.getDistanceFromDragStartX()) >= 4;
        const auto delta = static_cast<Tick> (std::llround (e.getDistanceFromDragStartX() / panel.view.pixelsPerTick));
        switch (mode)
        {
            case Drag::none: break;
            case Drag::pan:
                panel.view.scrollTicks = panStart.scrollTicks - e.getDistanceFromDragStartX() / panel.view.pixelsPerTick;
                panel.view.scrollY = panStart.scrollY - e.getDistanceFromDragStartY();
                panel.scrolled();
                break;
            case Drag::seek: panel.session.seek (std::min (snapped (tickForX (p.x)), songLength (panel.session.project()) - 1)); break;
            case Drag::loop:
                if (moved)
                {
                    const Tick to = snapped (tickForX (p.x));
                    if (std::abs (to - loopFrom) >= kMinClipLength)
                        panel.editProject ("Loop region", [&] (Project& x) { x.loopStart = std::min (loopFrom, to); x.loopEnd = std::max (loopFrom, to); });
                }
                break;
            case Drag::erase: along (p, [this] (auto q) { eraseAt (q); }); break;
            case Drag::mute: along (p, [this] (auto q) { muteAt (q); }); break;
            case Drag::marquee:
                marquee = juce::Rectangle<int> (e.getMouseDownPosition(), p);
                panel.selection = before;
                for (auto& c : original) if (boundsOf (c).intersects (*marquee)) panel.selection.insert (c.id);
                panel.selectionMoved();
                repaint();
                break;
            case Drag::move:
            {
                const Tick shift = moved ? snapped (grabbed.start + delta) - grabbed.start : 0;
                const auto from = trackAt (e.getMouseDownY()), to = trackAt (juce::jlimit (topHeight, std::max (topHeight, getHeight() - 1), p.y), true);
                const int rows = from && to ? static_cast<int> (*to) - static_cast<int> (*from) : 0;
                panel.editClips ("Move clips", [&] (Clips& c) { c = original; moveClips (c, panel.selection, shift, rows, panel.session.project().tracks); });
                break;
            }
            case Drag::end:
                if (! moved) break;
                panel.editProject ("Resize clips", [&] (Project& x) { x.clips = original; resizeClipEnds (x, panel.selection, snapped (grabbed.end() + delta) - grabbed.end()); });
                break;
            case Drag::stretch:
                if (! moved) break;
                panel.editProject ("Stretch clips", [&] (Project& x) { x.clips = original; stretchClipEnds (x, panel.selection, snapped (grabbed.end() + delta) - grabbed.end()); });
                break;
            case Drag::start:
                if (! moved) break;
                panel.editProject ("Resize clips", [&] (Project& x) { x.clips = original; resizeClipStarts (x, panel.selection, snapped (grabbed.start + delta) - grabbed.start); });
                break;
            case Drag::fadeIn:
            case Drag::fadeOut:
            {
                const double by = ticksToSeconds (static_cast<double> (delta), panel.session.project().bpm);
                panel.editProject (mode == Drag::fadeIn ? "Fade in" : "Fade out", [&] (Project& x)
                {
                    x.clips = original;
                    editAudio (x, panel.selection, [&] (AudioRegion& a)
                    {
                        if (mode == Drag::fadeIn) a.fadeIn = std::clamp (a.fadeIn + by, 0.0, std::max (0.0, a.seconds - a.fadeOut));
                        else a.fadeOut = std::clamp (a.fadeOut - by, 0.0, std::max (0.0, a.seconds - a.fadeIn));
                    });
                });
                break;
            }
        }
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        const auto was = std::exchange (mode, Drag::none);
        if (std::exchange (gesture, false)) panel.session.store.endGesture();
        marquee.reset();
        repaint();
        if (const auto id = std::exchange (pressedName, 0); id != 0 && e.getDistanceFromDragStart() < 4) panel.pickClip (id);
        if (was == Drag::loop && std::abs (e.getDistanceFromDragStartX()) < 4) showRulerMenu (e.getPosition());
    }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (e.y >= rulerHeight && e.y < topHeight) panel.addMarker (snapped (tickForX (e.x)));
        else if (panel.tool == Tool::draw || panel.tool == Tool::select)
            if (const auto hit = clipAt (e.getPosition()); hit && ! menuButton (*hit).contains (e.getPosition())) { if (hit->isAudio()) panel.renameClips(); else if (hit->isPattern()) panel.openPattern (hit->pattern); }
    }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        const double amount = std::abs (w.deltaY) > std::abs (w.deltaX) ? w.deltaY : w.deltaX;
        if (e.mods.isCtrlDown() || e.mods.isCommandDown()) { panel.zoom (std::exp2 (amount * 2.0), static_cast<double> (tickForX (e.x))); return; }
        if (e.mods.isShiftDown()) panel.view.scrollY -= juce::roundToInt (amount * 160.0);
        else panel.view.scrollTicks -= amount * 300.0 / panel.view.pixelsPerTick;      // the wheel follows the song
        panel.scrolled();
    }

    [[nodiscard]] Tick dropTick (int x) const { return floorTo (tickForX (std::max (0, x)), panel.snapTicks()); }
    [[nodiscard]] Id trackIdAt (int y) const { const auto row = trackAt (y); return row ? panel.session.project().tracks[*row].id : 0; }
    [[nodiscard]] bool dragging() const noexcept { return mode != Drag::none; }

private:
    enum class Drag { none, pan, seek, loop, erase, mute, marquee, move, start, end, stretch, fadeIn, fadeOut };

    void begin (Drag d, const char* undoName = nullptr)
    {
        mode = d;
        gesture = undoName != nullptr;
        if (gesture) panel.session.store.beginGesture (undoName);
    }
    [[nodiscard]] Tick snapped (Tick t) const { return std::max<Tick> (0, roundTo (t, panel.snapTicks())); }

    /** Track under y. With `clampToEnds`, positions past the list give the first or last track. */
    [[nodiscard]] std::optional<std::size_t> trackAt (int y, bool clampToEnds = false) const
    {
        const auto& tracks = panel.session.project().tracks;
        for (std::size_t i = 0; i < tracks.size(); ++i)
            if (y >= panel.trackTop (i) && y < panel.trackTop (i) + tracks[i].height) return i;
        if (! clampToEnds || tracks.empty()) return {};
        return y < panel.trackTop (0) ? 0 : tracks.size() - 1;
    }
    [[nodiscard]] juce::Rectangle<int> boundsOf (const Clip& c) const
    {
        const auto& tracks = panel.session.project().tracks;
        for (std::size_t i = 0; i < tracks.size(); ++i)
            if (tracks[i].id == c.track)
            {
                const int x = xForTick (static_cast<double> (c.start));
                return { x, panel.trackTop (i), std::max (4, xForTick (static_cast<double> (c.end())) - x), tracks[i].height - 1 };
            }
        return {};
    }
    [[nodiscard]] std::optional<Clip> clipAt (juce::Point<int> p) const
    {
        if (p.y < topHeight) return {};
        const auto& clips = *panel.session.project().clips;
        for (auto it = clips.rbegin(); it != clips.rend(); ++it) if (boundsOf (*it).contains (p)) return *it;
        return {};
    }
    /** Opens the clip's menu. Beside the fade grip on audio clips; not there when the clip is too small. */
    [[nodiscard]] juce::Rectangle<int> menuButton (const Clip& c) const { return menuButton (boundsOf (c), c.isAudio()); }
    [[nodiscard]] juce::Rectangle<int> menuButton (juce::Rectangle<int> r, bool audio) const
    {
        r = r.withRight (std::max (r.getX(), std::min (r.getRight(), getWidth())));         // in reach when the clip runs off the screen
        return r.getWidth() < 48 || r.getHeight() < 20 ? juce::Rectangle<int>() : juce::Rectangle<int> (r.getRight() - (audio ? 27 : 22), r.getY() + 2, 14, 13);
    }
    /** The strip with the name, on top of an audio clip. Clicking it with the draw or slice tool picks the clip up. */
    [[nodiscard]] bool picksUp (juce::Point<int> p, const Clip& c) const
    {
        const auto r = boundsOf (c);
        return c.isAudio() && (panel.tool == Tool::draw || panel.tool == Tool::slice) && r.getHeight() >= 34 && r.withHeight (14).contains (p);
    }
    void paintMenuButton (juce::Graphics& g, const Theme& t, const Clip& c, juce::Rectangle<int> r, juce::Colour colour) const
    {
        const auto b = menuButton (r, c.isAudio());
        if (b.isEmpty()) return;
        g.setColour (r.getHeight() >= 34 ? t.background : colour);
        for (int k = 0; k < 3; ++k) g.fillRect (b.getCentreX() - 3 + k, b.getCentreY() - 1 + k, 6 - 2 * k, 1);     // as rows, since paths are slow with hundreds of clips
    }
    /** What is left of a clip for its label. */
    [[nodiscard]] juce::Rectangle<int> labelArea (juce::Rectangle<int> r, const Clip& c) const
    {
        const auto b = menuButton (r, c.isAudio());
        return b.isEmpty() ? r : r.withRight (b.getX());
    }
    [[nodiscard]] int edgeAt (int x, const Clip& c) const
    {
        const auto r = boundsOf (c);
        const int grip = std::min (7, r.getWidth() / 4);
        return x >= r.getRight() - grip ? 1 : x < r.getX() + grip ? -1 : 0;
    }
    /** The squares in the upper corners of a selected audio clip: -1 fade in, 1 fade out. */
    [[nodiscard]] std::pair<juce::Rectangle<int>, juce::Rectangle<int>> fadeGrips (const Clip& c) const
    {
        const auto r = boundsOf (c);
        if (! c.isAudio() || r.getWidth() < 28 || r.getHeight() < 23) return {};
        const auto x = [&] (double seconds) { return juce::roundToInt (secondsToTicks (seconds, panel.session.project().bpm) * panel.view.pixelsPerTick); };
        const int in = juce::jlimit (r.getX(), r.getRight() - 8, r.getX() + x (c.audio.fadeIn) - 4), out = juce::jlimit (r.getX(), r.getRight() - 8, r.getRight() - x (c.audio.fadeOut) - 4);
        return { { in, r.getY(), 8, 8 }, { out, r.getY(), 8, 8 } };
    }
    [[nodiscard]] int fadeAt (juce::Point<int> p, const Clip& c) const
    {
        if (! panel.selection.contains (c.id)) return 0;
        const auto [in, out] = fadeGrips (c);
        return in.expanded (2).contains (p) ? -1 : out.expanded (2).contains (p) ? 1 : 0;
    }
    template <typename Fn> void along (juce::Point<int> to, Fn&& visit)
    {
        const auto from = std::exchange (lastPoint, to);
        const int steps = std::max (1, std::max (std::abs (to.x - from.x), std::abs (to.y - from.y)) / 4);
        for (int i = 1; i <= steps; ++i) visit (from + (to - from) * i / steps);
    }
    void eraseAt (juce::Point<int> p) { if (const auto hit = clipAt (p)) panel.editClips ("Erase clips", [&] (Clips& c) { eraseClips (c, { hit->id }); }); }
    void muteAt (juce::Point<int> p)
    {
        if (const auto hit = clipAt (p)) panel.editClips ("Mute clips", [&] (Clips& c) { for (auto& x : c) if (x.id == hit->id) x.muted = muteTo; });
    }

    void paintAudio (juce::Graphics& g, const Theme& t, const Clip& c, juce::Rectangle<int> r, juce::Rectangle<int> area, bool silent, bool selected) const
    {
        const auto& a = c.audio;
        auto& samples = panel.session.samples;
        const auto playing = panel.session.clipAudio (a);
        const auto& sample = playing.sample;
        const bool missing = sample == nullptr && samples.status (a.source) == SampleLibrary::Status::missing;
        const auto colour = missing ? t.warn : silent ? t.dim : t.clip (a.colour);
        const int labelHeight = r.getHeight() >= 34 ? 14 : 0;
        paintClipBody (g, t, r, labelHeight, colour, silent, selected);
        const auto inside = r.reduced (1, 3).withTrimmedTop (labelHeight);
        const auto visible = inside.getIntersection (area);
        const double secondsPerPixel = ticksToSeconds (1.0, panel.session.project().bpm) / panel.view.pixelsPerTick;
        if (sample != nullptr && ! visible.isEmpty() && inside.getHeight() > 4)
        {
            const double left = (static_cast<double> (c.start) - panel.view.scrollTicks) * panel.view.pixelsPerTick, framesPerPixel = secondsPerPixel * playing.framesPerSecond;
            const auto size = static_cast<double> (sample->size());
            const float middle = static_cast<float> (inside.getCentreY()), half = static_cast<float> (inside.getHeight()) * 0.5f;
            std::vector<Column> bars;
            bars.reserve (static_cast<std::size_t> (visible.getWidth()));
            int first = visible.getX();
            for (int x = visible.getX(); x < visible.getRight(); ++x)
            {
                const double at = (x - left) * secondsPerPixel;
                double from = (a.offset + at) * playing.framesPerSecond;
                if (a.reversed) from = size - from - framesPerPixel;
                const double to = std::min (size, from + std::max (1.0, framesPerPixel));
                from = std::max (0.0, from);
                if (from >= to || at > a.seconds) continue;
                float low = 1.0f, high = -1.0f;
                if (framesPerPixel >= SampleData::peakFrames)
                    for (auto k = static_cast<std::size_t> (from / SampleData::peakFrames), end = std::min (sample->peaks.size(), static_cast<std::size_t> (std::ceil (to / SampleData::peakFrames))); k < end; ++k)
                    {
                        low = std::min (low, sample->peaks[k].low);
                        high = std::max (high, sample->peaks[k].high);
                    }
                else
                    for (auto k = static_cast<std::size_t> (from), end = std::max (k + 1, static_cast<std::size_t> (to)); k < end && k < sample->left.size(); ++k)
                    {
                        low = std::min ({ low, sample->left[k], sample->right[k] });
                        high = std::max ({ high, sample->left[k], sample->right[k] });
                    }
                double gain = a.gain;
                if (at < a.fadeIn) gain *= std::sin (juce::MathConstants<double>::halfPi * std::max (0.0, at) / a.fadeIn);
                if (a.seconds - at < a.fadeOut) gain *= std::sin (juce::MathConstants<double>::halfPi * std::max (0.0, a.seconds - at) / a.fadeOut);
                const auto y = [&] (float v) { return middle - juce::jlimit (-1.0f, 1.0f, v * static_cast<float> (gain)) * half; };
                if (bars.empty()) first = x;
                bars.push_back ({ y (high), y (low) });
            }
            const juce::Graphics::ScopedSaveState saved (g);
            g.reduceClipRegion (r.withTrimmedTop (labelHeight));
            drawWave (g, first, middle, bars, { colour.withMultipliedAlpha (silent ? 0.5f : 1.0f), 1.0f, 0.4f, ! silent });
        }
        g.setColour (t.text.withAlpha (0.7f));
        const auto fade = [&] (double seconds, bool in)
        {
            const float w = static_cast<float> (seconds / secondsPerPixel);
            if (w < 2.0f) return;
            const auto b = r.toFloat();
            if (in) g.drawLine (b.getX(), b.getBottom(), b.getX() + w, b.getY());
            else g.drawLine (b.getRight() - w, b.getY(), b.getRight(), b.getBottom());
        };
        fade (a.fadeIn, true);
        fade (a.fadeOut, false);
        if ((labelHeight > 0 || sample == nullptr) && r.getWidth() > 30)
        {
            const auto file = juce::File::createFileWithoutCheckingPath (utf8 (a.source)).getFileName();
            auto text = missing ? "missing: " + file : sample == nullptr ? "loading " + file : utf8 (a.name);
            if (a.takes.size() > 1) text += "  take " + juce::String (a.take + 1) + "/" + juce::String (static_cast<int> (a.takes.size()));
            if (const auto work = panel.session.stretchProgress (a); work.isNotEmpty()) text += "  " + work;
            if (a.sourceBpm > 0) text += "  fits tempo";
            else if (a.stretch != 1.0) text += "  " + juce::String (a.stretch * 100.0, 1) + "%";
            if (a.semitones != 0.0) text += "  " + formatSemitones (a.semitones);
            if (a.reversed) text += "  reversed";
            if (std::abs (a.gain - 1.0f) > 0.005f) text += "  " + formatDb (a.gain);
            const auto place = labelArea (r, c).withHeight (std::min (r.getHeight(), 14)).withLeft (std::max (r.getX(), 0)).reduced (selected ? 12 : 5, 0);
            labelHeight > 0 ? paintClipName (g, t, text, place) : drawText (g, text, place, missing ? t.warn : t.text);
        }
        g.setColour (selected ? t.text : colour);
        g.drawRect (r);
        paintMenuButton (g, t, c, r, colour);
        if (selected)
        {
            const auto [in, out] = fadeGrips (c);
            for (auto grip : { in, out }) { g.setColour (t.text); g.fillRect (grip); g.setColour (t.background); g.drawRect (grip); }
        }
    }

    void paintAutomation (juce::Graphics& g, const Theme& t, const Clip& c, juce::Rectangle<int> r, juce::Rectangle<int> area, bool silent, bool selected) const
    {
        const auto& curve = *c.automation;
        const auto info = panel.session.findTarget (curve.target);
        const auto colour = ! info ? t.warn : silent ? t.dim : t.clip (curve.colour);
        const int labelHeight = r.getHeight() >= 34 ? 14 : 0;
        paintClipBody (g, t, r, labelHeight, colour, silent, selected);
        const auto inside = r.reduced (1, 3).withTrimmedTop (labelHeight);
        const auto visible = inside.getIntersection (area);
        if (inside.getHeight() > 4 && ! visible.isEmpty())
        {
            Runs line;
            juce::Path under;                         // one shape: tall columns would be slow
            const auto floor = static_cast<float> (r.getBottom());
            under.preallocateSpace (visible.getWidth() * 3 + 12);
            under.startNewSubPath (static_cast<float> (visible.getX()), floor);
            const double origin = static_cast<double> (c.start - c.offset);
            int previous = -1;
            for (int x = visible.getX(); x < visible.getRight(); ++x)
            {
                const int y = inside.getBottom() - 2 - juce::roundToInt (curveValue (curve, x / panel.view.pixelsPerTick + panel.view.scrollTicks - origin) * static_cast<float> (inside.getHeight() - 2));
                const int from = previous < 0 ? y : std::min (y, previous), to = previous < 0 ? y : std::max (y, previous);
                line.add (x, from, to - from + 2);
                under.lineTo (static_cast<float> (x), static_cast<float> (y));
                previous = y;
            }
            under.lineTo (static_cast<float> (visible.getRight()), static_cast<float> (previous));
            under.lineTo (static_cast<float> (visible.getRight()), floor);
            g.setColour (glowOf (colour).withAlpha (0.24f));
            g.fillPath (under);
            line.fill (g, colour.withAlpha (silent ? 0.5f : 1.0f));
        }
        if (labelHeight > 0 && r.getWidth() > 30)
        {
            auto text = info ? utf8 (info->owner + " " + info->label) : "missing: " + utf8 (curve.name);
            if (curve.loop > 0) text += "  loop";
            paintClipName (g, t, text, labelArea (r, c).withHeight (labelHeight).withLeft (std::max (r.getX(), 0)).reduced (5, 0));
        }
        g.setColour (selected ? t.text : colour);
        g.drawRect (r);
        paintMenuButton (g, t, c, r, colour);
    }

    /** What is being recorded right now. */
    void paintRecording (juce::Graphics& g, const Theme& t, const Project& project) const
    {
        const auto& recorder = panel.session.audioRecorder();
        const auto section = recorder.section();
        if (! recorder.active() || ! section) return;
        const double tickPerLevel = secondsToTicks (AudioRecorder::levelFrames / recorder.sampleRate(), project.bpm);
        for (std::size_t s = 0; s < recorder.sources().size(); ++s)
            for (std::size_t i = 0; i < project.tracks.size(); ++i)
            {
                if (project.tracks[i].id != recorder.sources()[s].track) continue;
                const auto& levels = recorder.levels (s);
                const int x = xForTick (section->tick), right = xForTick (std::max (section->tick, panel.session.engine.positionTicks()));
                const juce::Rectangle<int> r (x, panel.trackTop (i), std::max (2, right - x), project.tracks[i].height - 1);
                g.setColour (t.background.interpolatedWith (t.warn, 0.25f));
                g.fillRect (r);
                g.setColour (t.warn);
                g.drawRect (r);
                for (int px = std::max (0, r.getX()); px < std::min (getWidth(), r.getRight()); ++px)
                {
                    const double from = ((px - x) / panel.view.pixelsPerTick) / tickPerLevel, to = from + 1.0 / (panel.view.pixelsPerTick * tickPerLevel);
                    float peak = 0;
                    for (auto k = static_cast<std::size_t> (from); k < std::min (levels.size(), std::max (static_cast<std::size_t> (from) + 1, static_cast<std::size_t> (to))); ++k) peak = std::max (peak, levels[k]);
                    const int h = juce::roundToInt (std::min (1.0f, peak) * static_cast<float> (r.getHeight() - 4) * 0.5f);
                    if (h > 0) g.fillRect (px, r.getCentreY() - h, 1, h * 2);
                }
            }
    }

    void paintClips (juce::Graphics& g, const Theme& t, const Project& project, juce::Rectangle<int> area) const
    {
        // Each visible pattern is taken apart once: drums into three lines of characters, notes into bars of "=".
        struct Hit { Tick at; Drum drum; };
        struct Shape { std::vector<Hit> hits; std::vector<PlanEvent> notes; Tick length = 1; int low = 127, high = 0; };
        std::unordered_map<Id, Shape> shapes;
        std::unordered_map<Id, std::pair<int, const Track*>> rows;
        for (std::size_t i = 0; i < project.tracks.size(); ++i) rows[project.tracks[i].id] = { panel.trackTop (i), &project.tracks[i] };
        const bool anySolo = std::any_of (project.tracks.begin(), project.tracks.end(), [] (auto& x) { return x.solo; });

        for (auto& c : *project.clips)
        {
            const auto row = rows.find (c.track);
            const auto* pattern = project.findPattern (c.pattern);
            if (row == rows.end() || (pattern == nullptr && c.isPattern())) continue;
            const auto* track = row->second.second;
            const int x0 = xForTick (static_cast<double> (c.start)), x1 = std::max (x0 + 4, xForTick (static_cast<double> (c.end())));
            const juce::Rectangle<int> r (x0, row->second.first, x1 - x0, track->height - 1);
            if (! r.intersects (area)) continue;

            const bool silent = c.muted || track->mute || (anySolo && ! track->solo), selected = panel.selection.contains (c.id);
            if (c.isAudio()) { paintAudio (g, t, c, r, area, silent, selected); continue; }
            if (c.isAutomation()) { paintAutomation (g, t, c, r, area, silent, selected); continue; }
            const auto colour = silent ? t.dim : t.clip (pattern->colour);
            const int labelHeight = r.getHeight() >= 34 ? 14 : 0;
            paintClipBody (g, t, r, labelHeight, colour, silent, selected);

            auto [it, fresh] = shapes.try_emplace (c.pattern);
            auto& shape = it->second;
            if (fresh)
            {
                shape.length = patternLength (*pattern, project.timeSignature);
                std::vector<std::optional<Drum>> drums;             // by channel; nothing for those that play notes
                for (auto& channel : project.channels)
                {
                    const auto part = pattern->parts.find (channel->id);
                    drums.push_back (part != pattern->parts.end() && part->second.usesNotes ? std::nullopt : std::optional (drumFor (channel->name)));
                }
                for (auto& e : patternEvents (project, *pattern))
                    if (const auto drum = drums[static_cast<std::size_t> (e.channel)]) shape.hits.push_back ({ e.start, *drum });
                    else { shape.notes.push_back (e); shape.low = std::min (shape.low, e.pitch); shape.high = std::max (shape.high, e.pitch); }
                std::sort (shape.hits.begin(), shape.hits.end(), [] (auto& x, auto& y) { return x.at < y.at; });
            }
            const auto inside = r.reduced (1, 1).withTrimmedTop (labelHeight);
            const auto visible = inside.getIntersection (area);
            if (r.getWidth() > 10 && inside.getHeight() > 8 && ! visible.isEmpty())
            {
                const double ppt = panel.view.pixelsPerTick;
                const Tick from = tickForX (visible.getX() - kCharW), to = tickForX (visible.getRight());
                // With both in one pattern the notes are above, and a low clip puts the hats on the line of the snare.
                const int lines = std::max (1, inside.getHeight() / 8);
                const int drumLines = shape.hits.empty() ? 0 : std::min (3, shape.notes.empty() ? lines : lines > 4 ? 3 : std::max (1, lines - 1 - lines / 4));
                const auto drumArea = inside.withTop (shape.notes.empty() ? inside.getCentreY() - drumLines * inside.getHeight() / std::max (1, drumLines) / 2 : inside.getBottom() - drumLines * 8);
                const auto noteArea = inside.withBottom (shape.hits.empty() ? inside.getBottom() : drumArea.getY());
                const auto lineOf = [&] (Drum d) { return d == Drum::kick ? drumLines - 1 : d == Drum::other ? std::max (0, drumLines - 2) : 0; };
                const auto drumY = [&] (Drum d) { return drumArea.getY() + (2 * lineOf (d) + 1) * drumArea.getHeight() / (2 * std::max (1, drumLines)) - kCharH / 2; };
                const int span = std::max (1, shape.high - shape.low), room = noteArea.getHeight() - 7;
                std::array<Characters, 3> drums;
                std::array<int, 3> last { -1000, -1000, -1000 };
                juce::RectangleList<float> bars, repeats;
                for (Tick origin = c.start - c.offset % shape.length; origin < std::min (c.end(), to); origin += shape.length)
                {
                    if (origin + shape.length < from) continue;
                    if (origin > c.start) repeats.addWithoutMerging (juce::Rectangle<int> (xForTick (static_cast<double> (origin)), inside.getY(), 1, inside.getHeight()).toFloat());
                    for (auto& h : shape.hits)
                    {
                        const Tick at = origin + h.at;
                        const int x = xForTick (static_cast<double> (at)) + 1;
                        auto& previous = last[static_cast<std::size_t> (h.drum)];
                        if (at < c.start || at >= c.end() || at > to || at < from || x < previous + kCharW || x + 5 > r.getRight()) continue;
                        drums[static_cast<std::size_t> (h.drum)].add (h.drum == Drum::hat ? Glyph::dash : h.drum == Drum::kick ? Glyph::eight : Glyph::cross, x, drumY (h.drum));
                        previous = x;
                    }
                    for (auto& e : shape.notes)
                    {
                        const Tick at = origin + e.start;
                        if (at < c.start || at >= c.end() || at > to || at + e.length < from) continue;
                        const int y = shape.high == shape.low ? noteArea.getCentreY() - 3 : noteArea.getBottom() - 6 - (e.pitch - shape.low) * room / span;
                        const int start = xForTick (static_cast<double> (at)) + 1, end = std::min (start + std::max (5, juce::roundToInt (static_cast<double> (std::min (e.length, c.end() - at)) * ppt) - 2), r.getRight() - 1);
                        for (int x = std::max (start, start + (visible.getX() - start) / kCharW * kCharW); x < std::min (end, visible.getRight()); x += kCharW)
                            for (int k : { 1, 3 }) bars.addWithoutMerging (juce::Rectangle<int> (x, y + k, std::min (5, end - x), 1).toFloat());      // "="
                    }
                }
                const float strength = silent ? 0.5f : 1.0f;
                g.setColour (t.line.interpolatedWith (t.dim, 0.12f));
                g.fillRectList (repeats);
                drums[0].draw (g, (silent ? t.dim : t.second).withMultipliedAlpha (strength));
                drums[1].draw (g, colour.withMultipliedAlpha (strength));
                drums[2].draw (g, (silent ? t.dim : t.text).withMultipliedAlpha (strength));
                g.setColour (colour.withMultipliedAlpha (strength));
                g.fillRectList (bars);
            }
            if (labelHeight > 0 && r.getWidth() > 30) paintClipName (g, t, utf8 (pattern->name), labelArea (r, c).withHeight (labelHeight).withLeft (std::max (r.getX(), 0)).reduced (5, 0));
            g.setColour (selected ? t.text : colour);
            g.drawRect (r);
            paintMenuButton (g, t, c, r, colour);
        }
    }

    void paintRuler (juce::Graphics& g, const Theme& t, const Project& project, TimeSignature sig) const
    {
        g.setColour (t.background);
        g.fillRect (0, 0, getWidth(), topHeight);
        if (project.hasLoop())
        {
            const int x = xForTick (static_cast<double> (project.loopStart));
            g.setColour (t.second.withAlpha (panel.session.engine.looping ? 0.3f : 0.13f));
            g.fillRect (x, 0, xForTick (static_cast<double> (project.loopEnd)) - x, rulerHeight - 1);
        }
        Tick unit = sig.barTicks();
        while (static_cast<double> (unit) * panel.view.pixelsPerTick < 36.0) unit *= 2;
        for (Tick at = floorTo (tickForX (0), unit); xForTick (static_cast<double> (at)) < getWidth(); at += unit)
        {
            g.setColour (t.line);
            g.fillRect (xForTick (static_cast<double> (at)), 0, 1, rulerHeight);
            drawText (g, juce::String (at / sig.barTicks() + 1), { xForTick (static_cast<double> (at)) + 4, 0, 48, rulerHeight }, t.text);
        }
        g.setFont (monoFont (7.0f));
        for (auto& m : project.markers)
        {
            const int x = xForTick (static_cast<double> (m.at));
            g.setColour (t.accent);
            g.fillRect (x, rulerHeight, 2, markerHeight);
            juce::Path flag;
            flag.addTriangle (static_cast<float> (x), rulerHeight + 2.0f, static_cast<float> (x) + 7, rulerHeight + 6.0f, static_cast<float> (x), rulerHeight + 10.0f);
            g.fillPath (flag);
            g.drawText (utf8 (m.name), x + 10, rulerHeight, 160, markerHeight, juce::Justification::centredLeft, true);
        }
        g.setColour (t.line);
        g.fillRect (0, rulerHeight - 1, getWidth(), 1);
        g.fillRect (0, topHeight - 1, getWidth(), 1);
    }

    void showRulerMenu (juce::Point<int> p)
    {
        const Tick at = snapped (tickForX (p.x));
        auto& s = panel.session;
        juce::PopupMenu m;
        m.addItem ("Add marker here...", [safe = juce::Component::SafePointer<PlaylistPanel> (&panel), at] { if (safe != nullptr) safe->addMarker (at); });
        for (auto& marker : s.project().markers)
            if (std::abs (xForTick (static_cast<double> (marker.at)) - p.x) < 40 || (marker.at <= at && xForTick (static_cast<double> (marker.at)) + 100 > p.x))
                m.addItem ("Delete marker \"" + utf8 (marker.name) + "\"", [&s, marker] { s.store.edit ("Delete marker", [&] (Project& x) { std::erase (x.markers, marker); }); });
        m.addSeparator();
        m.addItem ("Clear loop region", s.project().hasLoop(), false, [&s] { s.store.edit ("Clear loop region", [] (Project& x) { x.loopStart = x.loopEnd = 0; }); });
        m.addSectionHeader ("right-drag here sets the loop region");
        m.showMenuAsync (juce::PopupMenu::Options().withMousePosition());
    }

    PlaylistPanel& panel;
    Drag mode = Drag::none;
    bool gesture = false, muteTo = false;
    Clips original;
    Clip grabbed;
    Id pressedName = 0;                                     // the clip whose name was clicked
    Tick loopFrom = 0;
    ClipSelection before;
    View panStart;
    juce::Point<int> lastPoint;
    std::optional<juce::Rectangle<int>> marquee;
};

// ---- Panel ----------------------------------------------------------------

PlaylistPanel::PlaylistPanel (Session& s)
    : Panel ("Playlist", Icon::playlist), patterns (s), sounds (s), session (s),
      patternTab ("PATTERNS", "Show patterns (F5)", [this] { showPatterns (true); }), audioTab ("AUDIO", "Show audio clips (F2)", [this] { showSounds (true); }),
      snapButton ("SNAP BAR", "Snap", [this] { showSnapMenu(); }),
      editButton ("EDIT", "Clip editing commands", [this] { showEditMenu(); }),
      trackButton ("+TRACK", "Add track", [this] { editProject ("Add track", [] (Project& p) { addTrack (p); }); view.scrollY = 1 << 20; scrolled(); })
{
    const std::array<std::pair<const char*, const char*>, 5> tools { { { "DRAW", "Draw tool (P)" }, { "SEL", "Select tool (E)" }, { "CUT", "Slice tool (C)" }, { "ERASE", "Erase tool (D)" }, { "MUTE", "Mute tool (T)" } } };
    for (std::size_t i = 0; i < tools.size(); ++i)
    {
        toolButtons[i] = std::make_unique<CharButton> (tools[i].first, tools[i].second, [this, i] { setTool (static_cast<Tool> (i)); });
        addAndMakeVisible (*toolButtons[i]);
    }
    for (auto* b : { &snapButton, &editButton, &trackButton }) addAndMakeVisible (b);
    minimumWidth = 700;
    minimumHeight = 220;
    addChildComponent (patterns);
    patterns.onOpenPattern = [this] { if (onOpenPattern) onOpenPattern(); };
    addChildComponent (sounds);
    for (auto* tab : { &patternTab, &audioTab }) addChildComponent (tab);
    const bool patternsFirst = s.settings->getBoolValue ("showPatterns", true);
    patterns.setVisible (patternsFirst);
    sounds.setVisible (! patternsFirst && s.settings->getBoolValue ("showSounds", false));
    sounds.onImport = [this] { browseAudio(); };
    sounds.onReplace = [this] (const std::string& source) { replaceFile (source); };
    sounds.onSelectClips = [this] (const std::string& source)
    {
        selection.clear();
        for (auto& c : *session.project().clips) if (c.audio.source == source) selection.insert (c.id);
        selectionMoved();
        grid->repaint();
    };
    pond.setSwimming (s.settings->getBoolValue ("koi", true));
    addAndMakeVisible (pond);
    grid = std::make_unique<Grid> (*this);
    playhead = std::make_unique<Playhead> ([this]
    {
        const int x = session.songMode() ? grid->xForTick (session.engine.positionTicks()) : -1;
        return x >= 0 && x < grid->getWidth() ? x : -1;
    });
    playhead->headed = true;
    strip = std::make_unique<AudioStrip> (*this);
    addChildComponent (*strip);
    const CurveEditor::Axis axis { [this] (int x) { return x / view.pixelsPerTick + view.scrollTicks; }, [this] (double t) { return grid->xForTick (t); }, [this] { return snapTicks(); } };
    automation = std::make_unique<AutomationStrip> (session, axis, headerWidth, 11);
    addChildComponent (*automation);
    curvePlayhead = std::make_unique<Playhead> ([this]
    {
        const int x = session.songMode() && automation->isVisible() ? grid->xForTick (session.engine.positionTicks()) : -1;
        return x >= 0 && x < grid->getWidth() ? x : -1;
    });
    addAndMakeVisible (headerArea);
    addAndMakeVisible (*grid);
    addAndMakeVisible (*playhead);
    addAndMakeVisible (*curvePlayhead);
    for (auto* bar : { &horizontal, &vertical }) { addAndMakeVisible (bar); bar->setAutoHide (false); bar->addListener (this); }
    setTool (Tool::draw);
    session.addListener (this);
    projectChanged();
    startTimerHz (15);
}
PlaylistPanel::~PlaylistPanel() { session.removeListener (this); }

void PlaylistPanel::setTool (Tool t)
{
    tool = t;
    for (std::size_t i = 0; i < toolButtons.size(); ++i) toolButtons[i]->setToggleState (i == static_cast<std::size_t> (t), juce::dontSendNotification);
}

Tick PlaylistPanel::snapTicks() const
{
    const auto sig = session.project().timeSignature;
    switch (snap)
    {
        case Snap::bar:  return sig.barTicks();
        case Snap::half: return std::max (sig.beatTicks(), sig.barTicks() / 2);
        case Snap::beat: return sig.beatTicks();
        case Snap::step: return kStepTicks;
        case Snap::off:  break;
    }
    return 1;
}

int PlaylistPanel::trackTop (std::size_t index) const
{
    int y = topHeight - view.scrollY;
    const auto& tracks = session.project().tracks;
    for (std::size_t i = 0; i < index; ++i) y += tracks[i].height;
    return y;
}
int PlaylistPanel::contentHeight() const
{
    int h = 0;
    for (auto& t : session.project().tracks) h += t.height;
    return h;
}

void PlaylistPanel::editClips (const juce::String& name, const std::function<void (Clips&)>& change)
{
    editProject (name, [&] (Project& p) { change (p.clips.write()); });
}

void PlaylistPanel::projectChanged()
{
    const auto& p = session.project();
    ClipSelection present;
    for (auto& c : *p.clips) if (selection.contains (c.id)) present.insert (c.id);
    selection = std::move (present);

    const bool same = headers.size() == p.tracks.size() && std::equal (headers.begin(), headers.end(), p.tracks.begin(), [] (auto& h, auto& t) { return h->id == t.id; });
    if (! same)
    {
        headers.clear();
        for (auto& t : p.tracks) { headers.push_back (std::make_unique<Header> (*this, t.id)); headerArea.addAndMakeVisible (*headers.back()); }
    }
    for (auto& h : headers) h->refresh();
    selectionMoved();
    const auto* pattern = p.findPattern (session.pattern());
    const auto& picked = session.pickedClip();
    setPanelTitle ("Playlist" + (picked ? " - drawing " + utf8 (picked->audio.name) : pattern != nullptr ? " - placing " + utf8 (pattern->name) : juce::String()));
    scrolled();
}

void PlaylistPanel::scrolled()
{
    const int width = grid->getWidth(), height = grid->getHeight() - topHeight;
    if (width > 0 && height > 0)
    {
        const double visible = width / view.pixelsPerTick;
        const double total = std::max (static_cast<double> (songLength (session.project()) + session.project().timeSignature.barTicks() * 32), visible);
        view.scrollTicks = juce::jlimit (0.0, total - visible, view.scrollTicks);
        view.scrollY = juce::jlimit (0, std::max (0, contentHeight() - height), view.scrollY);
        horizontal.setRangeLimits (0, total, juce::dontSendNotification);
        horizontal.setCurrentRange (view.scrollTicks, visible, juce::dontSendNotification);
        vertical.setRangeLimits (0, std::max (height, contentHeight()), juce::dontSendNotification);
        vertical.setCurrentRange (view.scrollY, height, juce::dontSendNotification);
    }
    const auto& tracks = session.project().tracks;
    for (std::size_t i = 0; i < std::min (headers.size(), tracks.size()); ++i)
        headers[i]->setBounds (0, trackTop (i) - topHeight, headerWidth - 2, tracks[i].height);
    grid->repaint();
    if (automation->isVisible()) automation->repaint();
}

void PlaylistPanel::scrollBarMoved (juce::ScrollBar* bar, double start)
{
    if (bar == &horizontal) view.scrollTicks = start;
    else view.scrollY = juce::roundToInt (start);
    scrolled();
}

void PlaylistPanel::zoom (double factor, double anchor)
{
    const double before = view.pixelsPerTick;
    view.pixelsPerTick = juce::jlimit (0.0004, 1.0, before * factor);
    view.scrollTicks = anchor - (anchor - view.scrollTicks) * before / view.pixelsPerTick;
    scrolled();
}

void PlaylistPanel::fit()
{
    view.pixelsPerTick = juce::jlimit (0.0004, 1.0, static_cast<double> (grid->getWidth() - 20) / static_cast<double> (songLength (session.project())));
    view.scrollTicks = 0;
    scrolled();
}

void PlaylistPanel::timerCallback()
{
    for (auto& h : headers) h->showLevel();
    if (session.audioRecorder().active() || session.stretcher.busy()) { recordingShown = true; grid->repaint(); }
    else if (std::exchange (recordingShown, false)) grid->repaint();
    // Turn the page when the playhead leaves the view.
    if (! follow || ! session.songMode() || session.engine.state() != TransportState::playing || grid->dragging() || grid->getWidth() == 0) return;
    const double at = session.engine.positionTicks(), visible = grid->getWidth() / view.pixelsPerTick;
    if (at < view.scrollTicks || at >= view.scrollTicks + visible) { view.scrollTicks = at; scrolled(); }
}

void PlaylistPanel::resized()
{
    auto bar = titleArea();
    for (auto* b : { &trackButton, &editButton, &snapButton }) b->setBounds (bar.removeFromRight (b->idealWidth()));
    bar.removeFromRight (kCellW);
    for (auto it = toolButtons.rbegin(); it != toolButtons.rend(); ++it) (*it)->setBounds (bar.removeFromRight ((*it)->idealWidth()));
    auto r = content();
    const bool side = patterns.isVisible() || sounds.isVisible();
    for (auto* tab : { &patternTab, &audioTab }) tab->setVisible (side);
    patternTab.setToggleState (patterns.isVisible(), juce::dontSendNotification);
    audioTab.setToggleState (sounds.isVisible(), juce::dontSendNotification);
    if (side)
    {
        const auto column = r.removeFromLeft (150);
        patterns.setBounds (column);
        sounds.setBounds (column);
        auto line = column.withHeight (22);                                     // the list's own button is at its end
        patternTab.setBounds (line.removeFromLeft (66));
        audioTab.setBounds (line.removeFromLeft (48));
    }
    if (strip->isVisible()) strip->setBounds (r.removeFromBottom (AudioStrip::height));
    if (automation->isVisible())
    {
        automation->setBounds (r.removeFromBottom (std::min (AutomationStrip::height, r.getHeight() / 2)));
        curvePlayhead->setBounds (automation->getBounds().withTrimmedLeft (headerWidth).withTrimmedRight (11));
    }
    vertical.setBounds (r.removeFromRight (11).withTrimmedBottom (11).withTrimmedTop (topHeight));
    horizontal.setBounds (r.removeFromBottom (11).withTrimmedLeft (headerWidth));
    headerArea.setBounds (r.removeFromLeft (headerWidth).withTrimmedTop (topHeight));
    grid->setBounds (r);
    pond.setBounds (r.withTrimmedTop (topHeight));
    playhead->setBounds (r);
    scrolled();
}

void PlaylistPanel::showPatterns (bool on) { showSide (on, ! on && sounds.isVisible()); }
void PlaylistPanel::showSounds (bool on) { showSide (! on && patterns.isVisible(), on); }
void PlaylistPanel::showSide (bool patternList, bool audioList)
{
    patterns.setVisible (patternList);
    sounds.setVisible (audioList);
    session.settings->setValue ("showPatterns", patternList);
    session.settings->setValue ("showSounds", audioList);
    resized();
}
void PlaylistPanel::showKoi (bool on) { pond.setSwimming (on); session.settings->setValue ("koi", on); }

void PlaylistPanel::openPattern (Id id)
{
    session.selectPattern (id);
    if (onOpenPattern) onOpenPattern();
}

void PlaylistPanel::pickClip (Id id)
{
    const auto& clips = *session.project().clips;
    const auto it = std::find_if (clips.begin(), clips.end(), [=] (auto& c) { return c.id == id; });
    if (it == clips.end() || ! it->isAudio()) return;
    selection = { id };
    setTool (Tool::draw);
    session.pickClip (*it);                         // shows the selection too
    session.setStatus ("click an empty place to draw copies of \"" + utf8 (it->audio.name) + "\"; choose a pattern to stop");
}

void PlaylistPanel::addMarker (Tick at)
{
    askForText ("Marker name", "Section " + juce::String (session.project().markers.size() + 1), [&s = session, at] (const juce::String& text)
    {
        s.store.edit ("Add marker", [&] (Project& p)
        {
            p.markers.push_back ({ at, text.toStdString() });
            std::stable_sort (p.markers.begin(), p.markers.end(), [] (auto& a, auto& b) { return a.at < b.at; });
        });
    });
}

bool PlaylistPanel::keyPressed (const juce::KeyPress& key)
{
    const auto command = juce::ModifierKeys::commandModifier;
    const auto is = [&] (int code, int mods = 0) { return key == juce::KeyPress (code, juce::ModifierKeys (mods), 0); };
    if (is ('p')) { setTool (Tool::draw); return true; }
    if (is ('e')) { setTool (Tool::select); return true; }
    if (is ('c')) { setTool (Tool::slice); return true; }
    if (is ('d')) { setTool (Tool::erase); return true; }
    if (is ('t')) { setTool (Tool::mute); return true; }
    if (is ('a', command)) { for (auto& c : *session.project().clips) selection.insert (c.id); selectionMoved(); grid->repaint(); return true; }
    if (is ('v', command))
    {
        const Tick at = session.songMode() ? floorTo (static_cast<Tick> (session.engine.positionTicks()), snapTicks()) : songLength (session.project());
        ClipSelection made;
        if (! clipboard.empty()) editProject ("Paste clips", [&] (Project& p) { made = pasteClips (p, clipboard, at); });
        if (! made.empty()) { selection = made; selectionMoved(); grid->repaint(); }
        return true;
    }
    if (selection.empty()) return false;
    if (is ('c', command) || is ('x', command))
    {
        clipboard.clear();
        for (auto& c : *session.project().clips) if (selection.contains (c.id)) clipboard.push_back (c);
        if (is ('c', command)) return true;
    }
    if (is ('x', command) || is (juce::KeyPress::deleteKey) || is (juce::KeyPress::backspaceKey))
    {
        const auto gone = std::exchange (selection, {});
        editClips ("Delete clips", [&] (Clips& c) { eraseClips (c, gone); });
        return true;
    }
    if (is ('d', command))
    {
        ClipSelection made;
        editProject ("Duplicate clips", [&] (Project& p) { made = duplicateClips (p, selection, snapTicks()); });
        selection = made;
        selectionMoved();
        grid->repaint();
        return true;
    }
    const auto move = [&] (Tick ticks, int rows) { editClips ("Move clips", [&] (Clips& c) { moveClips (c, selection, ticks, rows, session.project().tracks); }); return true; };
    if (is (juce::KeyPress::leftKey)) return move (-snapTicks(), 0);
    if (is (juce::KeyPress::rightKey)) return move (snapTicks(), 0);
    if (is (juce::KeyPress::upKey)) return move (0, -1);
    if (is (juce::KeyPress::downKey)) return move (0, 1);
    return false;
}

const Clip* PlaylistPanel::firstAudioClip() const
{
    for (auto& c : *session.project().clips) if (c.isAudio() && selection.contains (c.id)) return &c;
    return nullptr;
}

const Clip* PlaylistPanel::firstAutomationClip() const
{
    for (auto& c : *session.project().clips) if (c.isAutomation() && selection.contains (c.id)) return &c;
    return nullptr;
}

void PlaylistPanel::showClip (Id id)
{
    const auto& p = session.project();
    for (auto& c : *p.clips)
    {
        if (c.id != id) continue;
        selection = { id };
        selectionMoved();
        const double visible = grid->getWidth() / view.pixelsPerTick;
        if (static_cast<double> (c.start) >= view.scrollTicks + visible || static_cast<double> (c.end()) <= view.scrollTicks) view.scrollTicks = static_cast<double> (c.start);
        for (std::size_t i = 0; i < p.tracks.size(); ++i)
        {
            if (p.tracks[i].id != c.track) continue;
            if (trackTop (i) < topHeight) view.scrollY -= topHeight - trackTop (i);
            else if (const int over = trackTop (i) + p.tracks[i].height - grid->getHeight(); over > 0) view.scrollY += over;
        }
        scrolled();
        return;
    }
}

void PlaylistPanel::selectionMoved()
{
    const auto* curve = firstAutomationClip();
    const bool audio = firstAudioClip() != nullptr, automated = curve != nullptr && ! audio;
    if (audio != strip->isVisible() || automated != automation->isVisible()) { strip->setVisible (audio); automation->setVisible (automated); resized(); }
    strip->refresh();
    automation->setClip (automated ? curve->id : 0);
}

void PlaylistPanel::browseAudio (Id track)
{
    chooser = std::make_unique<juce::FileChooser> ("Import audio", juce::File(), session.samples.wildcard());
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::canSelectMultipleItems, [this, track] (const juce::FileChooser& f)
    {
        importFiles (f.getResults(), track, session.songMode() ? floorTo (static_cast<Tick> (session.engine.positionTicks()), snapTicks()) : 0);
    });
}

void PlaylistPanel::importFiles (const juce::Array<juce::File>& files, Id track, Tick at)
{
    if (files.isEmpty()) return;
    ClipSelection made;
    const auto r = session.importAudio (files, track, at, made);
    if (! made.empty()) { selection = made; selectionMoved(); grid->repaint(); }
    if (r.failed() && onProblem) onProblem (r);
}

void PlaylistPanel::replaceFile (const std::string& source)
{
    chooser = std::make_unique<juce::FileChooser> ("Use another audio file", juce::File::createFileWithoutCheckingPath (utf8 (source)), session.samples.wildcard());
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this, source] (const juce::FileChooser& f)
    {
        if (! f.getResult().existsAsFile()) return;
        if (const auto r = session.replaceAudioFile (source, f.getResult()); r.failed() && onProblem) onProblem (r);
    });
}

void PlaylistPanel::renameClips()
{
    const auto* first = firstAudioClip();
    if (first == nullptr) return;
    askForText ("Rename clip", utf8 (first->audio.name), [&s = session, chosen = selection] (const juce::String& text)
    {
        s.store.edit ("Rename clip", [&] (Project& p) { editAudio (p, chosen, [&] (AudioRegion& a) { a.name = text.toStdString(); }); });
    });
}

void PlaylistPanel::normalize()
{
    bool ready = true;
    editAudioClips ("Normalize clips", [&] (AudioRegion& a)
    {
        const auto audio = session.clipAudio (a);
        ready = ready && audio.ready;
        const float peak = audio.ready ? peakOf (a, *audio.sample) : 0.0f;
        if (peak > 1.0e-5f) a.gain = 1.0f / peak;
    });
    if (! ready) session.setStatus ("not every clip could be normalized: its audio is still being prepared, or missing");
}

juce::PopupMenu PlaylistPanel::tempoMenu()
{
    juce::PopupMenu m;
    const auto* first = firstAudioClip();
    if (first == nullptr) return m;
    const auto a = first->audio;
    const double bpm = session.project().bpm, named = tempoInName (a.name), likely = guessBeats (a, bpm);
    const auto fit = [this] (std::function<double (const AudioRegion&)> tempo)
    {
        return [this, tempo] { editAudioClips ("Fit to tempo", [&] (AudioRegion& r) { fitToTempo (r, tempo (r), session.project().bpm); }); };
    };
    m.addSectionHeader ("the clip follows the song's tempo, now " + juce::String (bpm, 1));
    if (named > 0) m.addItem ("It was made at " + juce::String (named, 1) + " BPM, as its name says", fit ([named] (const AudioRegion&) { return named; }));
    const double perBar = static_cast<double> (session.project().timeSignature.barTicks()) / static_cast<double> (kPPQ);
    for (double beats = std::max (1.0, likely / 4.0); beats <= likely * 4.0; beats *= 2.0)
    {
        const double tempo = tempoForBeats (a, beats);
        if (tempo < 20.0 || tempo > 400.0) continue;
        const bool whole = std::fmod (beats, perBar) == 0.0;
        const auto size = whole ? juce::String (beats / perBar, 0) + (beats == perBar ? " bar" : " bars") : juce::String (beats, 0) + (beats == 1.0 ? " beat" : " beats");
        m.addItem ("It is " + size + " long (" + juce::String (tempo, 1) + " BPM)" + (beats == likely ? "  likely" : ""), true, a.sourceBpm > 0 && std::abs (a.sourceBpm - tempo) < 0.05,
                   fit ([beats] (const AudioRegion& r) { return tempoForBeats (r, beats); }));
    }
    m.addItem ("Its tempo is...", [this, now = a.sourceBpm > 0 ? a.sourceBpm : named > 0 ? named : tempoForBeats (a, likely)]
    {
        askForText ("Tempo the audio was made in (20 to 400 BPM)", juce::String (now, 2), [this] (const juce::String& text)
        {
            const double tempo = text.getDoubleValue();
            if (tempo < 20.0 || tempo > 400.0) { session.setStatus ("that is not a tempo between 20 and 400 BPM"); return; }
            editAudioClips ("Fit to tempo", [&] (AudioRegion& r) { fitToTempo (r, tempo, session.project().bpm); });
        });
    });
    m.addSeparator();
    m.addItem ("Stop following the tempo", a.sourceBpm > 0, false, [this] { editAudioClips ("Original speed", freeFromTempo); });
    return m;
}

juce::PopupMenu PlaylistPanel::takeMenu() const
{
    juce::PopupMenu m;
    const auto* first = firstAudioClip();
    if (first == nullptr) return m;
    for (int i = 0; i < static_cast<int> (first->audio.takes.size()); ++i)
        m.addItem ("Take " + juce::String (i + 1), true, i == first->audio.take, [&s = session, chosen = selection, i]
        {
            s.store.edit ("Choose take", [&] (Project& p) { editAudio (p, chosen, [=] (AudioRegion& a) { chooseTake (a, i); }); });
        });
    return m;
}

bool PlaylistPanel::isInterestedInFileDrag (const juce::StringArray& files)
{
    const auto known = juce::StringArray::fromTokens (session.samples.wildcard(), ";", {});
    return std::any_of (files.begin(), files.end(), [&] (auto& f) { return std::any_of (known.begin(), known.end(), [&] (auto& w) { return f.matchesWildcard (w, true); }); });
}
void PlaylistPanel::fileDragMove (const juce::StringArray&, int x, int y) { dropAt = grid->getLocalPoint (this, juce::Point<int> (x, y)); grid->repaint(); }
void PlaylistPanel::fileDragExit (const juce::StringArray&) { dropAt.reset(); grid->repaint(); }
void PlaylistPanel::filesDropped (const juce::StringArray& names, int x, int y)
{
    dropAt.reset();
    juce::Array<juce::File> files;
    for (auto& n : names) files.add (juce::File (n));
    const auto p = grid->getLocalPoint (this, juce::Point<int> (x, y));
    importFiles (files, trackForDrop (p), grid->dropTick (p.x));
    grid->repaint();
}

Id PlaylistPanel::trackForDrop (juce::Point<int> p)
{
    if (p.y <= topHeight) return 0;
    if (const auto id = grid->trackIdAt (p.y); id != 0) return id;
    editProject ("Add track", [] (Project& project) { addTrack (project); });
    return session.project().tracks.back().id;
}

bool PlaylistPanel::isInterestedInDragSource (const SourceDetails& d)
{
    const auto x = Dragged::from (d.description);
    return (x.kind == Dragged::Kind::pattern && session.project().findPattern (x.pattern()) != nullptr)
        || (x.kind == Dragged::Kind::sound && juce::File::isAbsolutePath (x.value) && session.isSound (x.value));
}

void PlaylistPanel::itemDropped (const SourceDetails& d)
{
    const auto x = Dragged::from (d.description);
    if (x.kind == Dragged::Kind::sound) { filesDropped ({ x.value }, d.localPosition.x, d.localPosition.y); return; }
    dropAt.reset();
    const auto p = grid->getLocalPoint (this, d.localPosition.toInt());
    const auto* pattern = session.project().findPattern (x.pattern());
    if (pattern == nullptr) return;
    const auto length = patternLength (*pattern, session.project().timeSignature);
    session.store.beginGesture ("Add clip");
    auto track = trackForDrop (p);
    if (track == 0 && ! session.project().tracks.empty()) track = session.project().tracks.front().id;
    Id made = 0;
    editProject ("Add clip", [&] (Project& project) { made = project.nextId++; project.clips.write().push_back ({ made, track, x.pattern(), grid->dropTick (p.x), length }); });
    session.store.endGesture();
    session.selectPattern (x.pattern());
    selection = { made };
    selectionMoved();
    grid->repaint();
}

namespace { constexpr std::array kSnapNames { "BAR", "1/2", "BEAT", "STEP", "OFF" }; }

void PlaylistPanel::setSnap (Snap s)
{
    snap = s;
    snapButton.setText (juce::String ("SNAP ") + kSnapNames[static_cast<std::size_t> (s)]);
    resized();
}

juce::var PlaylistPanel::viewState() const
{
    auto o = std::make_unique<juce::DynamicObject>();
    o->setProperty ("pixelsPerTick", view.pixelsPerTick);
    o->setProperty ("scrollTicks", view.scrollTicks);
    o->setProperty ("scrollY", view.scrollY);
    o->setProperty ("tool", static_cast<int> (tool));
    o->setProperty ("snap", static_cast<int> (snap));
    o->setProperty ("patterns", patterns.isVisible());
    o->setProperty ("sounds", sounds.isVisible());
    return o.release();
}

void PlaylistPanel::restoreView (const juce::var& v)
{
    if (! v.isObject()) return;
    showSide (v["patterns"], v["sounds"]);
    setTool (static_cast<Tool> (juce::jlimit (0, 4, static_cast<int> (v["tool"]))));
    setSnap (static_cast<Snap> (juce::jlimit (0, 4, static_cast<int> (v["snap"]))));
    view.pixelsPerTick = juce::jlimit (0.0004, 1.0, static_cast<double> (v["pixelsPerTick"]));
    view.scrollTicks = v["scrollTicks"];
    view.scrollY = v["scrollY"];
    scrolled();
}

void PlaylistPanel::showSnapMenu()
{
    juce::PopupMenu m;
    for (std::size_t i = 0; i < kSnapNames.size(); ++i)
        m.addItem (kSnapNames[i], true, snap == static_cast<Snap> (i), [this, i] { setSnap (static_cast<Snap> (i)); });
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (snapButton));
}

void PlaylistPanel::showClipMenu (juce::Rectangle<int> below)
{
    Clips chosen;
    for (auto& c : *session.project().clips) if (selection.contains (c.id)) chosen.push_back (c);
    if (chosen.empty()) return;
    const auto key = [this] (int code, int mods) { return [this, code, mods] { keyPressed (juce::KeyPress (code, juce::ModifierKeys (mods), 0)); }; };
    const auto command = juce::ModifierKeys::commandModifier;
    const bool allMuted = std::all_of (chosen.begin(), chosen.end(), [] (auto& c) { return c.muted; });
    juce::PopupMenu m;
    const auto pattern = std::find_if (chosen.begin(), chosen.end(), [] (auto& c) { return c.isPattern(); });
    if (const auto* first = firstAutomationClip(); first != nullptr && firstAudioClip() == nullptr)
    {
        const auto weak = juce::Component::SafePointer<PlaylistPanel> (this);
        m.addSubMenu ("Automate something else", automationMenu (session, first->automation->target, [weak] (const AutomationTarget& t) { if (weak != nullptr) weak->automation->retarget (t); }));
        m.addSubMenu ("Loop the curve", automation->loopMenu());
        m.addSubMenu ("Colour", colourMenu (first->automation->colour, [this] (int colour) { editClips ("Clip colour", [&] (Clips& c) { for (auto& x : c) if (x.isAutomation() && selection.contains (x.id)) x.automation.write().colour = colour; }); }));
        m.addSeparator();
    }
    if (const auto* first = firstAudioClip())
    {
        m.addItem ("Draw copies", [this, id = first->id] { pickClip (id); });
        m.addItem ("Rename...", [this] { renameClips(); });
        m.addSubMenu ("Colour", colourMenu (first->audio.colour, [this] (int colour) { editAudioClips ("Clip colour", [=] (AudioRegion& a) { a.colour = colour; }); }));
        m.addItem ("Reverse", true, first->audio.reversed, [this] { editAudioClips ("Reverse clips", reverseAudio); });
        m.addItem ("Normalize", [this] { normalize(); });
        m.addSubMenu ("Fit to tempo", tempoMenu());
        m.addItem ("Set pitch...", [this, now = first->audio.semitones]
        {
            askForText ("Pitch in semitones, such as -5 or 0.25", juce::String (now, 2), [this] (const juce::String& text) { editAudioClips ("Clip pitch", [=] (AudioRegion& a) { a.semitones = juce::jlimit (-kMaxSemitones, kMaxSemitones, text.getDoubleValue()); }); });
        });
        m.addItem ("Set length...", [this, now = first->audio.stretch]
        {
            askForText ("Length in percent of the original", juce::String (now * 100.0, 2), [this] (const juce::String& text)
            {
                if (const double percent = text.getDoubleValue(); percent > 0) editAudioClips ("Clip length", [&] (AudioRegion& a) { stretchBy (a, juce::jlimit (0.25, 4.0, percent / 100.0), session.project().bpm); });
            });
        });
        m.addItem ("Original speed and pitch", first->audio.stretch != 1.0 || first->audio.semitones != 0.0 || first->audio.sourceBpm > 0, false,
                   [this] { editAudioClips ("Original speed and pitch", [] (AudioRegion& a) { freeFromTempo (a); a.semitones = 0; }); });
        if (first->audio.takes.size() > 1) m.addSubMenu ("Take", takeMenu());
        m.addItem ("Crossfade where clips overlap", chosen.size() > 1, false, [this]
        {
            int made = 0;
            editProject ("Crossfade clips", [&] (Project& p) { made = crossfadeClips (p, selection); });
            session.setStatus (made > 0 ? juce::String (made) + (made == 1 ? " crossfade" : " crossfades") : juce::String ("no selected clips overlap on the same track"));
        });
        m.addItem ("Join cut clips", chosen.size() > 1, false, [this]
        {
            const auto count = selection.size();
            ClipSelection left;
            editProject ("Join clips", [&] (Project& p) { left = joinClips (p, selection); });
            if (left.size() == count) session.setStatus ("only neighbours that continue the same audio can be joined");
        });
        m.addItem (session.samples.status (first->audio.source) == SampleLibrary::Status::missing ? "Find the missing file..." : "Use another file...", [this, source = first->audio.source] { replaceFile (source); });
        m.addSeparator();
    }
    if (pattern != chosen.end()) m.addItem ("Edit pattern", [this, id = pattern->pattern] { openPattern (id); });
    if (pattern != chosen.end()) m.addItem ("Make unique", [this]
    {
        Id made = 0;
        editProject ("Make unique", [&] (Project& p) { made = makeUnique (p, selection); });
        if (made != 0) session.selectPattern (made);
    });
    m.addItem (allMuted ? "Unmute" : "Mute", [this, allMuted] { editClips ("Mute clips", [&] (Clips& c) { for (auto& x : c) if (selection.contains (x.id)) x.muted = ! allMuted; }); });
    m.addItem ("Loop this section", [this, chosen]
    {
        editProject ("Loop region", [&] (Project& p)
        {
            p.loopStart = chosen.front().start; p.loopEnd = chosen.front().end();
            for (auto& c : chosen) { p.loopStart = std::min (p.loopStart, c.start); p.loopEnd = std::max (p.loopEnd, c.end()); }
        });
    });
    m.addSeparator();
    m.addItem ("Copy", key ('c', command));
    m.addItem ("Cut", key ('x', command));
    m.addItem ("Duplicate", key ('d', command));
    m.addItem ("Delete", key (juce::KeyPress::deleteKey, 0));
    m.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (below));
}

void PlaylistPanel::showEditMenu()
{
    const auto key = [this] (int code, int mods) { return [this, code, mods] { keyPressed (juce::KeyPress (code, juce::ModifierKeys (mods), 0)); }; };
    const auto command = juce::ModifierKeys::commandModifier;
    const bool any = ! selection.empty();
    juce::PopupMenu m;
    m.addItem ("Import audio...", [this] { browseAudio(); });
    if (session.pickedClip()) m.addItem ("Stop drawing clip copies", [this] { session.selectPattern (session.pattern()); });
    m.addSubMenu ("Automate", automationMenu (session, {}, [&s = session] (const AutomationTarget& t) { s.automate (t); }));
    m.addSeparator();
    m.addItem ("Select all", key ('a', command));
    m.addItem ("Copy", any, false, key ('c', command));
    m.addItem ("Cut", any, false, key ('x', command));
    m.addItem (session.songMode() ? "Paste at playhead" : "Paste at the end", ! clipboard.empty(), false, key ('v', command));
    m.addItem ("Duplicate", any, false, key ('d', command));
    m.addItem ("Delete", any, false, key (juce::KeyPress::deleteKey, 0));
    m.addSeparator();
    m.addItem ("Clear loop region", session.project().hasLoop(), false, [this] { editProject ("Clear loop region", [] (Project& p) { p.loopStart = p.loopEnd = 0; }); });
    m.addItem ("Add marker at playhead...", [this] { addMarker (session.songMode() ? floorTo (static_cast<Tick> (session.engine.positionTicks()), snapTicks()) : 0); });
    m.addSeparator();
    m.addItem ("Follow playhead", true, follow, [this] { follow = ! follow; });
    m.addItem ("Zoom to fit song", [this] { fit(); });
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (editButton));
}
} // namespace son
