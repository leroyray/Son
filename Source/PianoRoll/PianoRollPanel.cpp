#include "PianoRollPanel.h"
#include <optional>

namespace son
{
namespace
{
struct SnapChoice { const char* name; Tick ticks; };
constexpr std::array kSnaps { SnapChoice { "Off", 1 }, SnapChoice { "1/64", 60 }, SnapChoice { "1/32", 120 }, SnapChoice { "1/16", 240 }, SnapChoice { "1/8", 480 },
                              SnapChoice { "1/4", 960 }, SnapChoice { "1/2", 1920 }, SnapChoice { "1 bar", 3840 }, SnapChoice { "1/16T", 160 }, SnapChoice { "1/8T", 320 }, SnapChoice { "1/4T", 640 } };
bool isBlackKey (int pitch) { const int n = pitch % 12; return n == 1 || n == 3 || n == 6 || n == 8 || n == 10; }
juce::String noteName (int pitch) { return juce::String (kNoteNames[static_cast<std::size_t> (pitch % 12)]) + juce::String (pitch / 12 - 1); }
}

// ---- Grid: ruler, keyboard, notes and velocity lane -----------------------

class PianoRollPanel::Grid final : public juce::Component
{
public:
    explicit Grid (PianoRollPanel& p) : panel (p)
    {
        setTitle ("Note grid");
        setOpaque (true);
        setBufferedToImage (true);                    // the playhead moves over a cached picture
        setWantsKeyboardFocus (true);
    }

    [[nodiscard]] juce::Rectangle<int> noteArea() const { return { keyboardWidth, rulerHeight, getWidth() - keyboardWidth, getHeight() - rulerHeight - panel.velocityHeight() }; }
    [[nodiscard]] int xForTick (double t) const { return keyboardWidth + juce::roundToInt ((t - panel.view.scrollTicks) * panel.view.pixelsPerTick); }
    [[nodiscard]] Tick tickForX (int x) const { return std::max<Tick> (0, static_cast<Tick> (std::floor ((x - keyboardWidth) / panel.view.pixelsPerTick + panel.view.scrollTicks))); }
    [[nodiscard]] int yForPitch (int p) const { return rulerHeight + juce::roundToInt ((panel.view.topPitch - p) * panel.view.rowHeight); }
    [[nodiscard]] int pitchForY (int y) const { return juce::jlimit (0, 127, static_cast<int> (std::ceil (panel.view.topPitch - static_cast<double> (y - rulerHeight) / panel.view.rowHeight))); }

    void paint (juce::Graphics& g) override
    {
        const auto& t = Theme::get();
        const auto& project = panel.session.project();
        const auto sig = project.timeSignature;
        const auto area = noteArea();
        const auto length = panel.session.currentPatternLength();
        g.fillAll (t.background);

        {
            const juce::Graphics::ScopedSaveState saved (g);
            g.reduceClipRegion (area);
            for (int p = pitchForY (area.getBottom()); p <= pitchForY (area.getY()); ++p)
            {
                const juce::Rectangle<int> row (area.getX(), yForPitch (p), area.getWidth(), panel.view.rowHeight);
                const bool inside = panel.highlightScale ? panel.scale.contains (p) : ! isBlackKey (p);
                g.setColour (p % 12 == 0 && ! panel.highlightScale ? t.background.interpolatedWith (t.accent, 0.11f) : t.background.interpolatedWith (t.raised, inside ? 0.8f : 0.15f));
                g.fillRect (row.withTrimmedBottom (1));
                if (panel.highlightScale && panel.scale.isRoot (p)) { g.setColour (t.accent.withAlpha (0.11f)); g.fillRect (row.withTrimmedBottom (1)); }
            }
            // Finest grid that stays readable at this zoom.
            Tick fine = std::max<Tick> (panel.snap, 60);
            while (static_cast<double> (fine) * panel.view.pixelsPerTick < 7.0) fine *= 2;
            for (Tick at = floorTo (tickForX (area.getX()), fine); xForTick (static_cast<double> (at)) < area.getRight(); at += fine)
            {
                const bool bar = at % sig.barTicks() == 0, beat = at % sig.beatTicks() == 0;
                g.setColour (bar ? t.bright.withAlpha (0.85f) : beat ? t.line.interpolatedWith (t.bright, 0.25f) : t.line.withAlpha (0.6f));
                g.fillRect (xForTick (static_cast<double> (at)), area.getY(), 1, area.getHeight());
            }
            const int end = xForTick (static_cast<double> (length));
            if (end < area.getRight()) { g.setColour (t.background.withAlpha (0.6f)); g.fillRect (end, area.getY(), area.getRight() - end, area.getHeight()); }

            if (panel.ghosts)
                if (const auto* pattern = project.findPattern (panel.session.pattern()))
                    for (auto& [id, part] : pattern->parts)
                        if (id != panel.session.channel() && part.usesNotes)
                            for (auto& n : part.notes)
                            {
                                const auto r = boundsOf (n).reduced (0, 2);
                                if (! r.intersects (area)) continue;
                                g.setColour (t.dim.withAlpha (0.55f));
                                for (int x = r.getX(); x < r.getRight(); x += 3) { g.fillRect (x, r.getY(), 1, 1); g.fillRect (x, r.getBottom() - 1, 1, 1); }
                                for (int y = r.getY(); y < r.getBottom(); y += 3) { g.fillRect (r.getX(), y, 1, 1); g.fillRect (r.getRight() - 1, y, 1, 1); }
                            }

            const auto* channel = project.findChannel (panel.session.channel());
            const auto colour = t.clip (channel != nullptr ? channel->colour : 0);
            const auto notes = panel.notes();
            for (std::size_t i = 0; i < notes.size(); ++i)
            {
                const auto& n = notes[i];
                const auto r = boundsOf (n).reduced (0, 1);
                if (! r.intersects (area)) continue;
                const bool selected = panel.selection.contains (i);
                const auto edge = n.muted ? t.dim : selected ? t.text : colour;
                drawGlow (g, r, edge, n.muted ? 0.0f : selected ? 0.35f : 0.22f, 3);
                g.setColour (t.background.interpolatedWith (n.muted ? t.dim : colour, selected ? 0.24f : 0.14f));
                g.fillRect (r);
                const bool named = r.getWidth() > 34 && panel.view.rowHeight >= 14;
                const int from = r.getX() + (named ? 30 : 3), columns = std::min (400, (r.getRight() - 2 - from) / kCharW);
                if (columns > 0 && r.getHeight() >= kCharH)
                    drawLight (g, { from, r.getCentreY() - kCharH / 2 }, columns, 1, [&] (int x, int) { return juce::jlimit (0.06f, 0.95f, n.velocity * 0.85f + 0.1f * static_cast<float> (scramble (x, static_cast<int> (i), 1) % 100) / 100.0f - 0.1f); },
                               (n.muted ? t.dim : colour).withMultipliedAlpha (0.8f));
                g.setColour (edge);
                g.drawRect (r);
                if (named) drawBold (g, noteName (n.pitch), r.withTrimmedLeft (5).withWidth (30), n.muted ? t.dim : t.text, juce::Justification::centredLeft, 6.4f);
            }
            if (marquee) { g.setColour (t.accent.withAlpha (0.15f)); g.fillRect (*marquee); g.setColour (t.accent); g.drawRect (*marquee); }
        }
        paintVelocities (g, t);
        paintKeyboard (g, t);
        paintRuler (g, t, sig, length);
        panel.updateStatus();                         // whatever changed the notes or the selection painted them again
    }
    void mouseExit (const juce::MouseEvent&) override { panel.hovered.reset(); panel.updateStatus(); }

    void mouseMove (const juce::MouseEvent& e) override
    {
        const auto hit = noteAt (e.getPosition());
        panel.hovered = hit;
        panel.updateStatus();
        const bool edge = hit && onRightEdge (e.x, *hit) && (panel.tool == Tool::draw || panel.tool == Tool::select);
        setMouseCursor (edge ? juce::MouseCursor::LeftRightResizeCursor : panel.tool == Tool::slice && hit ? juce::MouseCursor::CrosshairCursor : juce::MouseCursor::NormalCursor);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        grabKeyboardFocus();
        const auto position = e.getPosition();
        original = panel.notes();
        lastPoint = position;
        if (e.mods.isMiddleButtonDown()) { begin (Drag::pan); panStart = panel.view; return; }
        if (position.y < rulerHeight) { begin (Drag::seek); mouseDrag (e); return; }
        if (position.x < keyboardWidth) { begin (Drag::keys); sound (pitchForY (position.y)); return; }
        if (! noteArea().contains (position)) { begin (Drag::velocity, "Note velocity"); mouseDrag (e); return; }

        const auto hit = noteAt (position);
        if (e.mods.isPopupMenu() || panel.tool == Tool::erase) { begin (Drag::erase, "Erase notes"); eraseAt (position); return; }
        if (panel.tool == Tool::mute)
        {
            begin (Drag::mute, "Mute notes");
            if (hit) { muteTo = ! original[*hit].muted; muteAt (position); }
            return;
        }
        if (panel.tool == Tool::slice)
        {
            if (hit) panel.editNotes ("Slice note", [&] (Notes& n) { sliceNote (n, *hit, snapped (tickForX (position.x))); });
            return;
        }
        if (hit)
        {
            if (e.mods.isShiftDown()) { if (! panel.selection.erase (*hit)) panel.selection.insert (*hit); }
            else if (! panel.selection.contains (*hit)) panel.selection = { *hit };
            grabbed = *hit;
            panel.lastLength = original[*hit].length;
            begin (onRightEdge (position.x, *hit) ? Drag::resize : Drag::move, onRightEdge (position.x, *hit) ? "Resize notes" : "Move notes");
            if (mode == Drag::move) sound (original[*hit].pitch);
            repaint();
            return;
        }
        if (panel.tool == Tool::select || e.mods.isCtrlDown() || e.mods.isCommandDown())
        {
            begin (Drag::marquee);
            if (! e.mods.isShiftDown()) panel.selection.clear();
            before = panel.selection;
            repaint();
            return;
        }
        int pitch = pitchForY (position.y);
        if (panel.snapToScale) pitch = panel.scale.snap (pitch);
        begin (Drag::draw, "Draw note");
        const Note made { floorTo (tickForX (position.x), panel.snap), panel.lastLength, pitch };
        panel.editNotes ("Draw note", [&] (Notes& n) { n.push_back (made); });
        original = panel.notes();
        grabbed = original.size() - 1;
        panel.selection = { grabbed };
        sound (pitch);
        repaint();
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        const auto position = e.getPosition();
        const Tick delta = static_cast<Tick> (std::llround (e.getDistanceFromDragStartX() / panel.view.pixelsPerTick));
        switch (mode)
        {
            case Drag::none: break;
            case Drag::pan:
                panel.view.scrollTicks = panStart.scrollTicks - e.getDistanceFromDragStartX() / panel.view.pixelsPerTick;
                panel.view.topPitch = panStart.topPitch + static_cast<double> (e.getDistanceFromDragStartY()) / panel.view.rowHeight;
                panel.scrolled();
                break;
            case Drag::seek: panel.session.seekInPattern (std::min (snapped (tickForX (position.x)), panel.session.currentPatternLength() - 1)); break;
            case Drag::keys: sound (pitchForY (position.y)); break;
            case Drag::velocity: along (position, [this] (auto p) { setVelocityAt (p); }); break;
            case Drag::erase: along (position, [this] (auto p) { eraseAt (p); }); break;
            case Drag::mute: along (position, [this] (auto p) { muteAt (p); }); break;
            case Drag::marquee:
                marquee = juce::Rectangle<int> (e.getMouseDownPosition(), position);
                panel.selection = before;
                for (std::size_t i = 0; i < original.size(); ++i) if (boundsOf (original[i]).intersects (*marquee)) panel.selection.insert (i);
                repaint();
                break;
            case Drag::draw:
            {
                const Tick end = std::max (original[grabbed].start + std::max (panel.snap, kMinNoteLength), snapped (tickForX (position.x)));
                if (std::abs (e.getDistanceFromDragStartX()) < 5) break;
                panel.lastLength = end - original[grabbed].start;
                panel.editNotes ("Draw note", [&] (Notes& n) { n[grabbed].length = panel.lastLength; });
                break;
            }
            case Drag::resize:
            {
                const Tick wanted = std::max (kMinNoteLength, snapped (original[grabbed].end() + delta) - original[grabbed].start);
                panel.lastLength = wanted;
                panel.editNotes ("Resize notes", [&] (Notes& n) { n = original; resizeNotes (n, panel.selection, wanted - original[grabbed].length); });
                break;
            }
            case Drag::move:
            {
                const Tick shift = snapped (original[grabbed].start + delta) - original[grabbed].start;
                const int pitches = pitchForY (position.y) - pitchForY (e.getMouseDownY());
                panel.editNotes ("Move notes", [&] (Notes& n)
                {
                    n = original;
                    moveNotes (n, panel.selection, std::abs (e.getDistanceFromDragStartX()) < 4 ? 0 : shift, pitches, panel.snapToScale ? &panel.scale : nullptr);
                });
                if (const auto now = panel.notes(); grabbed < now.size()) sound (now[grabbed].pitch);
                break;
            }
        }
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        if (gesture) panel.session.store.endGesture();
        gesture = false;
        mode = Drag::none;
        marquee.reset();
        silence();
        repaint();
    }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        const double amount = std::abs (w.deltaY) > std::abs (w.deltaX) ? w.deltaY : w.deltaX;
        if (e.mods.isCtrlDown() || e.mods.isCommandDown()) panel.zoom (std::exp2 (amount * 2.0), 0, static_cast<double> (tickForX (e.x)));
        else if (e.mods.isAltDown()) panel.zoom (1.0, amount > 0 ? 1 : -1, 0);
        else
        {
            const bool sideways = e.mods.isShiftDown() || std::abs (w.deltaX) > std::abs (w.deltaY);
            if (sideways) panel.view.scrollTicks -= amount * 300.0 / panel.view.pixelsPerTick;
            else panel.view.topPitch += amount * 12.0;
            panel.scrolled();
        }
    }

private:
    enum class Drag { none, pan, seek, keys, velocity, erase, mute, marquee, draw, resize, move };

    void begin (Drag d, const char* undoName = nullptr)
    {
        mode = d;
        gesture = undoName != nullptr;
        if (gesture) panel.session.store.beginGesture (undoName);
    }
    [[nodiscard]] Tick snapped (Tick t) const { return std::max<Tick> (0, roundTo (t, panel.snap)); }
    [[nodiscard]] juce::Rectangle<int> boundsOf (const Note& n) const
    {
        const int x = xForTick (static_cast<double> (n.start));
        return { x, yForPitch (n.pitch), std::max (4, xForTick (static_cast<double> (n.end())) - x), panel.view.rowHeight };
    }
    [[nodiscard]] std::optional<std::size_t> noteAt (juce::Point<int> p) const
    {
        if (! noteArea().contains (p)) return {};
        const auto notes = panel.notes();
        for (std::size_t i = notes.size(); i-- > 0;) if (boundsOf (notes[i]).contains (p)) return i;
        return {};
    }
    [[nodiscard]] bool onRightEdge (int x, std::size_t i) const
    {
        const auto r = boundsOf (panel.notes()[i]);
        return x >= r.getRight() - std::min (7, r.getWidth() / 3);
    }
    /** Visits the path since the last event, because fast drags skip pixels. */
    template <typename Fn> void along (juce::Point<int> to, Fn&& visit)
    {
        const auto from = std::exchange (lastPoint, to);
        const int steps = std::max (1, std::max (std::abs (to.x - from.x), std::abs (to.y - from.y)) / 4);
        for (int i = 1; i <= steps; ++i) visit (from + (to - from) * i / steps);
    }
    void eraseAt (juce::Point<int> p)
    {
        if (const auto hit = noteAt (p)) { panel.selection.clear(); panel.editNotes ("Erase notes", [&] (Notes& n) { eraseNotes (n, { *hit }); }); }
    }
    void muteAt (juce::Point<int> p)
    {
        if (const auto hit = noteAt (p)) panel.editNotes ("Mute notes", [&] (Notes& n) { n[*hit].muted = muteTo; });
    }
    void setVelocityAt (juce::Point<int> p)
    {
        const float v = juce::jlimit (0.02f, 1.0f, static_cast<float> (getHeight() - 4 - p.y) / static_cast<float> (panel.velocityHeight() - 10));
        const auto notes = panel.notes();
        int nearest = 9;
        for (auto& n : notes) nearest = std::min (nearest, std::abs (xForTick (static_cast<double> (n.start)) + 2 - p.x));
        if (nearest >= 9) return;
        const bool onlySelected = std::any_of (panel.selection.begin(), panel.selection.end(), [&] (auto i) { return i < notes.size() && std::abs (xForTick (static_cast<double> (notes[i].start)) + 2 - p.x) == nearest; });
        panel.editNotes ("Note velocity", [&] (Notes& n)
        {
            for (std::size_t i = 0; i < n.size(); ++i)
                if (std::abs (xForTick (static_cast<double> (n[i].start)) + 2 - p.x) == nearest && (! onlySelected || panel.selection.contains (i))) n[i].velocity = v;
        });
        panel.session.setStatus ("velocity " + formatPercent (v));
    }
    void sound (int pitch)
    {
        if (pitch == sounding) return;
        silence();
        sounding = pitch;
        panel.session.noteOn (pitch, kDefaultVelocity);
        repaint (0, 0, keyboardWidth, getHeight());
    }
    void silence()
    {
        if (sounding >= 0) panel.session.noteOff (sounding);
        sounding = -1;
        repaint (0, 0, keyboardWidth, getHeight());
    }

    void paintVelocities (juce::Graphics& g, const Theme& t) const
    {
        const juce::Rectangle<int> lane (keyboardWidth, getHeight() - panel.velocityHeight(), getWidth() - keyboardWidth, panel.velocityHeight());
        g.setColour (t.background);
        g.fillRect (lane);
        g.setColour (t.line);
        g.fillRect (0, lane.getY(), getWidth(), 1);
        const juce::Graphics::ScopedSaveState saved (g);
        g.reduceClipRegion (lane);
        const auto notes = panel.notes();
        const auto* channel = panel.session.project().findChannel (panel.session.channel());
        for (std::size_t i = 0; i < notes.size(); ++i)
        {
            const int x = xForTick (static_cast<double> (notes[i].start)), tall = panel.velocityHeight() - 8, h = juce::roundToInt (notes[i].velocity * static_cast<float> (tall));
            if (x < keyboardWidth - kCharW || x > getWidth()) continue;
            const bool selected = panel.selection.contains (i);
            const auto colour = selected ? t.text : t.clip (channel != nullptr ? channel->colour : 0);
            Characters column;
            for (int y = kCharH; y <= h; y += kCharH)
                column.add (glyphFor (0.12f + 0.6f * static_cast<float> (y) / static_cast<float> (tall), scramble (static_cast<int> (i), y, 2)), x, lane.getBottom() - 3 - y);
            column.draw (g, colour.withMultipliedAlpha (0.75f));
            g.setColour (colour);
            g.fillRect (x, lane.getBottom() - 4 - h, 7, 2);
        }
    }

    void paintKeyboard (juce::Graphics& g, const Theme& t) const
    {
        const juce::Graphics::ScopedSaveState saved (g);
        const auto area = noteArea();
        g.reduceClipRegion (0, area.getY(), keyboardWidth, area.getHeight());
        for (int p = pitchForY (area.getBottom()); p <= pitchForY (area.getY()); ++p)
        {
            const juce::Rectangle<int> key (0, yForPitch (p), keyboardWidth - 1, panel.view.rowHeight);
            const bool black = isBlackKey (p);
            const auto ivory = t.isPaper() ? t.panel : t.text.withMultipliedBrightness (0.88f);
            g.setColour (p == sounding ? t.accent : ivory);
            g.fillRect (key.withTrimmedBottom (1));
            if (black) { g.setColour (p == sounding ? t.accent : t.isPaper() ? t.text : t.background); g.fillRect (key.withWidth (key.getWidth() * 62 / 100)); }
            if (p == sounding) drawGlow (g, black ? key.withWidth (key.getWidth() * 62 / 100) : key, t.accent, 0.45f, 5);
            if (p % 12 == 0)
            {
                g.setFont (monoFont (7.0f));
                g.setColour (t.isPaper() ? t.text : t.background);
                g.drawText (noteName (p), key.withTrimmedRight (4), juce::Justification::centredRight, false);
            }
        }
        g.setColour (t.line);
        g.fillRect (keyboardWidth - 1, area.getY(), 1, area.getHeight());
    }

    void paintRuler (juce::Graphics& g, const Theme& t, TimeSignature sig, Tick length) const
    {
        g.setColour (t.background);
        g.fillRect (0, 0, getWidth(), rulerHeight);
        const juce::Graphics::ScopedSaveState saved (g);
        g.reduceClipRegion (keyboardWidth, 0, getWidth() - keyboardWidth, rulerHeight);
        const bool beats = static_cast<double> (sig.beatTicks()) * panel.view.pixelsPerTick > 44.0;
        const Tick unit = beats ? sig.beatTicks() : sig.barTicks();
        for (Tick at = floorTo (tickForX (keyboardWidth), unit); xForTick (static_cast<double> (at)) < getWidth(); at += unit)
        {
            const auto p = toBarBeatTick (at, sig);
            const auto text = p.beat == 1 ? juce::String (p.bar) : juce::String (p.bar) + "." + juce::String (p.beat);
            drawText (g, text, { xForTick (static_cast<double> (at)) + 3, 0, 48, rulerHeight }, at >= length ? t.line : p.beat == 1 ? t.text : t.dim);
        }
        g.setColour (t.line);
        g.fillRect (0, rulerHeight - 1, getWidth(), 1);
    }

    PianoRollPanel& panel;
    Drag mode = Drag::none;
    bool gesture = false, muteTo = false;
    Notes original;
    std::size_t grabbed = 0;
    int sounding = -1;
    Selection before;
    View panStart;
    juce::Point<int> lastPoint;
    std::optional<juce::Rectangle<int>> marquee;
};

// ---- Panel ----------------------------------------------------------------

PianoRollPanel::PianoRollPanel (Session& s)
    : Panel ("Piano Roll", Icon::pianoRoll), session (s),
      snapButton ("SNAP 1/16", "Snap", [this] { showSnapMenu(); }),
      scaleButton ("SCALE", "Scale highlighting", [this] { showScaleMenu(); }),
      editButton ("EDIT", "Note editing commands", [this] { showEditMenu(); })
{
    scale.root = juce::jlimit (0, 11, s.settings->getIntValue ("scaleRoot", 0));
    scale.mask = static_cast<std::uint16_t> (s.settings->getIntValue ("scaleMask", kScales[0].mask) & 0xfff);
    highlightScale = s.settings->getBoolValue ("scaleOn", true);
    snapToScale = s.settings->getBoolValue ("scaleSnap", false);

    const std::array<std::pair<const char*, const char*>, 5> tools { { { "DRAW", "Draw tool (P)" }, { "SEL", "Select tool (E)" }, { "CUT", "Slice tool (C)" }, { "ERASE", "Erase tool (D)" }, { "MUTE", "Mute tool (T)" } } };
    for (std::size_t i = 0; i < tools.size(); ++i)
    {
        toolButtons[i] = std::make_unique<CharButton> (tools[i].first, tools[i].second, [this, i] { setTool (static_cast<Tool> (i)); });
        addAndMakeVisible (*toolButtons[i]);
    }
    for (auto* b : { &snapButton, &scaleButton, &editButton }) addAndMakeVisible (b);
    grid = std::make_unique<Grid> (*this);
    playhead = std::make_unique<Playhead> ([this]
    {
        const double at = session.patternPosition();
        const int x = at < 0 ? -1 : grid->xForTick (at);
        return x >= keyboardWidth && x < grid->getWidth() ? x : -1;
    });
    addAndMakeVisible (*grid);
    addAndMakeVisible (*playhead);
    for (auto* bar : { &horizontal, &vertical }) { addAndMakeVisible (bar); bar->setAutoHide (false); bar->addListener (this); }
    vertical.setRangeLimits (0, 128);
    setTool (Tool::draw);
    session.addListener (this);
    projectChanged();
}

PianoRollPanel::~PianoRollPanel() { session.removeListener (this); }

void PianoRollPanel::setTool (Tool t)
{
    tool = t;
    for (std::size_t i = 0; i < toolButtons.size(); ++i) toolButtons[i]->setToggleState (i == static_cast<std::size_t> (t), juce::dontSendNotification);
}

Notes PianoRollPanel::notes() const
{
    const auto* pattern = session.project().findPattern (session.pattern());
    if (pattern == nullptr) return {};
    const auto it = pattern->parts.find (session.channel());
    if (it == pattern->parts.end()) return {};
    if (it->second.usesNotes) return it->second.notes;
    auto part = it->second;
    convertStepsToNotes (part, pattern->stepCount);
    return part.notes;
}

void PianoRollPanel::editNotes (const juce::String& name, const std::function<void (Notes&)>& change)
{
    session.store.edit (name.toStdString(), [&] (Project& p)
    {
        if (p.findChannel (session.channel()) == nullptr) return;
        auto* part = p.editPart (session.pattern(), session.channel());
        if (part == nullptr) return;
        convertStepsToNotes (*part, p.findPattern (session.pattern())->stepCount);
        change (part->notes);
    });
}

void PianoRollPanel::projectChanged()
{
    if (shownPattern != session.pattern() || shownChannel != session.channel()) { selectionChanged(); return; }
    if (! juce::ModifierKeys::currentModifiers.isAnyMouseButtonDown()) fitIfNeeded();   // never rescale under a drag
    const auto count = notes().size();
    std::erase_if (selection, [=] (auto i) { return i >= count; });
    const auto* channel = session.project().findChannel (session.channel());
    setPanelTitle ("Piano Roll - " + (channel != nullptr ? juce::String::fromUTF8 (channel->name.c_str()) : juce::String ("no channel")));
    scrolled();
}

void PianoRollPanel::selectionChanged()
{
    if (shownPattern != session.pattern()) autoFit = true;
    shownPattern = session.pattern();
    shownChannel = session.channel();
    selection.clear();
    fitIfNeeded();
    // Bring this channel's notes into view.
    if (const auto shown = notes(); ! shown.empty() && grid->getHeight() > 0)
    {
        int low = 127, high = 0;
        for (auto& n : shown) { low = std::min (low, n.pitch); high = std::max (high, n.pitch); }
        const double rows = static_cast<double> (grid->noteArea().getHeight()) / view.rowHeight;
        if (high > view.topPitch || low < view.topPitch - rows + 1) view.topPitch = (low + high) * 0.5 + rows * 0.5;
    }
    projectChanged();
}

void PianoRollPanel::fit()
{
    if (grid->getWidth() <= keyboardWidth) return;
    view.pixelsPerTick = static_cast<double> (grid->getWidth() - keyboardWidth - 8) / static_cast<double> (session.currentPatternLength());
    view.scrollTicks = 0;
    fittedLength = session.currentPatternLength();
    autoFit = true;
}

void PianoRollPanel::fitIfNeeded()
{
    if (autoFit && fittedLength != session.currentPatternLength()) fit();
}

void PianoRollPanel::zoom (double factor, int rows, double anchor)
{
    const double before = view.pixelsPerTick;
    autoFit = autoFit && factor == 1.0;
    view.pixelsPerTick = juce::jlimit (0.005, 4.0, before * factor);
    view.scrollTicks = anchor - (anchor - view.scrollTicks) * before / view.pixelsPerTick;
    view.rowHeight = juce::jlimit (7, 30, view.rowHeight + rows);
    scrolled();
}

void PianoRollPanel::scrolled()
{
    updateStatus();
    const auto area = grid->noteArea();
    if (area.getHeight() > 0 && area.getWidth() > 0)
    {
        const double rows = static_cast<double> (area.getHeight()) / view.rowHeight;
        view.topPitch = juce::jlimit (std::min (127.0, rows - 1.0), 127.0, view.topPitch);
        const double visible = area.getWidth() / view.pixelsPerTick;
        const double total = std::max (static_cast<double> (session.currentPatternLength() * 2), visible);
        view.scrollTicks = juce::jlimit (0.0, total - visible, view.scrollTicks);
        horizontal.setRangeLimits (0, total, juce::dontSendNotification);
        horizontal.setCurrentRange (view.scrollTicks, visible, juce::dontSendNotification);
        vertical.setCurrentRange (127.0 - view.topPitch, rows, juce::dontSendNotification);
    }
    grid->repaint();
}

void PianoRollPanel::scrollBarMoved (juce::ScrollBar* bar, double start)
{
    if (bar == &horizontal) view.scrollTicks = start;
    else view.topPitch = 127.0 - start;
    grid->repaint();
}

void PianoRollPanel::resized()
{
    auto bar = titleArea();
    for (auto* b : { &editButton, &scaleButton, &snapButton }) b->setBounds (bar.removeFromRight (b->idealWidth()));
    bar.removeFromRight (kCellW);
    for (auto it = toolButtons.rbegin(); it != toolButtons.rend(); ++it) (*it)->setBounds (bar.removeFromRight ((*it)->idealWidth()));
    auto r = content();
    statusArea = r.getHeight() < 190 ? juce::Rectangle<int>() : r.removeFromBottom (18);
    vertical.setBounds (r.removeFromRight (11).withTrimmedBottom (11 + velocityHeight()).withTrimmedTop (rulerHeight));
    horizontal.setBounds (r.removeFromBottom (11).withTrimmedLeft (keyboardWidth));
    grid->setBounds (r);
    playhead->setBounds (r);
    fittedLength = 0;
    fitIfNeeded();
    scrolled();
}

void PianoRollPanel::updateStatus()
{
    if (statusArea.isEmpty()) return;
    const auto shown = notes();
    juce::String text (static_cast<int> (shown.size())), names;
    text << (shown.size() == 1 ? " note" : " notes");
    if (! selection.empty()) text = juce::String (static_cast<int> (selection.size())) + (selection.size() == 1 ? " note selected" : " notes selected");
    if (hovered && *hovered < shown.size())
    {
        const auto& n = shown[*hovered];
        text << "   " << noteName (n.pitch) << " at " << juce::String (formatPosition (n.start, session.project().timeSignature))
             << ", " << juce::String (static_cast<double> (n.length) / kStepTicks, 2).trimCharactersAtEnd ("0").trimCharactersAtEnd (".") << " steps, velocity " << juce::roundToInt (n.velocity * 100.0f) << "%";
    }
    if (const auto* pattern = session.project().findPattern (session.pattern()); pattern != nullptr && ghosts)
        for (auto& [id, part] : pattern->parts)
            if (const auto* channel = session.project().findChannel (id); channel != nullptr && id != session.channel() && part.usesNotes && ! part.notes.empty())
                names << (names.isEmpty() ? "dotted: notes of " : ", ") << juce::String::fromUTF8 (channel->name.c_str());
    if (text == status && names == others) return;
    status = text;
    others = names;
    repaint (statusArea);
}

void PianoRollPanel::paint (juce::Graphics& g)
{
    Panel::paint (g);
    if (statusArea.isEmpty()) return;
    const auto& t = Theme::get();
    auto r = statusArea.reduced (6, 0).withTrimmedTop (3);
    drawText (g, others, r.removeFromRight (r.getWidth() / 2), t.dim, juce::Justification::centredRight);
    drawText (g, status, r, t.dim);
}

bool PianoRollPanel::keyPressed (const juce::KeyPress& key)
{
    const auto command = juce::ModifierKeys::commandModifier;
    const auto is = [&] (int code, int mods = 0) { return key == juce::KeyPress (code, juce::ModifierKeys (mods), 0); };
    const bool any = ! selection.empty();

    if (is ('p')) { setTool (Tool::draw); return true; }
    if (is ('e')) { setTool (Tool::select); return true; }
    if (is ('c')) { setTool (Tool::slice); return true; }
    if (is ('d')) { setTool (Tool::erase); return true; }
    if (is ('t')) { setTool (Tool::mute); return true; }
    if (is ('a', command)) { for (std::size_t i = 0; i < notes().size(); ++i) selection.insert (i); grid->repaint(); return true; }
    if (is ('q', command)) { editNotes ("Quantize", [this] (Notes& n) { quantizeNotes (n, selection, snap); }); return true; }
    if (is ('v', command))
    {
        if (clipboard.empty()) return true;
        editNotes ("Paste notes", [this] (Notes& n) { selection = pasteNotes (n, clipboard, floorTo (std::max<Tick> (0, static_cast<Tick> (session.patternPosition())), snap)); });
        grid->repaint();
        return true;
    }
    if (! any) return false;
    if (is ('c', command) || is ('x', command))
    {
        clipboard.clear();
        const auto all = notes();
        for (auto i : selection) clipboard.push_back (all[i]);
        if (is ('c', command)) return true;
    }
    if (is ('x', command) || is (juce::KeyPress::deleteKey) || is (juce::KeyPress::backspaceKey))
    {
        const auto gone = std::exchange (selection, {});
        editNotes ("Delete notes", [&] (Notes& n) { eraseNotes (n, gone); });
        return true;
    }
    if (is ('d', command)) { editNotes ("Duplicate notes", [this] (Notes& n) { selection = duplicateNotes (n, selection, snap); }); grid->repaint(); return true; }

    const auto move = [&] (Tick ticks, int pitch) { editNotes ("Move notes", [&] (Notes& n) { moveNotes (n, selection, ticks, pitch, snapToScale && std::abs (pitch) != 12 ? &scale : nullptr); }); return true; };
    const int step = [&]                              // with snap to scale on, one press moves one scale degree
    {
        if (! snapToScale) return 1;
        const auto all = notes();
        const int from = all[*selection.begin()].pitch, direction = is (juce::KeyPress::downKey) ? -1 : 1;
        for (int d = 1; d <= 12; ++d) if (scale.contains (from + d * direction)) return d;
        return 1;
    }();
    if (is (juce::KeyPress::upKey)) return move (0, step);
    if (is (juce::KeyPress::downKey)) return move (0, -step);
    if (is (juce::KeyPress::upKey, juce::ModifierKeys::shiftModifier)) return move (0, 12);
    if (is (juce::KeyPress::downKey, juce::ModifierKeys::shiftModifier)) return move (0, -12);
    if (is (juce::KeyPress::leftKey)) return move (-snap, 0);
    if (is (juce::KeyPress::rightKey)) return move (snap, 0);
    return false;
}

void PianoRollPanel::setSnap (Tick ticks)
{
    for (auto& s : kSnaps)
    {
        if (s.ticks != ticks) continue;
        snap = ticks;
        lastLength = std::max (ticks, kMinNoteLength);
        snapButton.setText (juce::String ("SNAP ") + s.name);
        resized();
    }
}

juce::var PianoRollPanel::viewState() const
{
    auto o = std::make_unique<juce::DynamicObject>();
    o->setProperty ("pixelsPerTick", view.pixelsPerTick);
    o->setProperty ("rowHeight", view.rowHeight);
    o->setProperty ("scrollTicks", view.scrollTicks);
    o->setProperty ("topPitch", view.topPitch);
    o->setProperty ("autoFit", autoFit);
    o->setProperty ("tool", static_cast<int> (tool));
    o->setProperty ("snap", static_cast<juce::int64> (snap));
    return o.release();
}

void PianoRollPanel::restoreView (const juce::var& v)
{
    if (! v.isObject()) return;
    setTool (static_cast<Tool> (juce::jlimit (0, 4, static_cast<int> (v["tool"]))));
    setSnap (static_cast<juce::int64> (v["snap"]));
    view.rowHeight = juce::jlimit (7, 30, static_cast<int> (v["rowHeight"]));
    view.topPitch = v["topPitch"];
    autoFit = v["autoFit"];
    if (! autoFit)
    {
        view.pixelsPerTick = juce::jlimit (0.005, 4.0, static_cast<double> (v["pixelsPerTick"]));
        view.scrollTicks = v["scrollTicks"];
    }
    else fit();
    scrolled();
}

void PianoRollPanel::showSnapMenu()
{
    juce::PopupMenu m;
    for (auto& s : kSnaps)
        m.addItem (s.name, true, s.ticks == snap, [this, s] { setSnap (s.ticks); });
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (snapButton));
}

void PianoRollPanel::saveScale()
{
    session.settings->setValue ("scaleRoot", scale.root);
    session.settings->setValue ("scaleMask", static_cast<int> (scale.mask));
    session.settings->setValue ("scaleOn", highlightScale);
    session.settings->setValue ("scaleSnap", snapToScale);
    grid->repaint();
}

void PianoRollPanel::showScaleMenu()
{
    juce::PopupMenu m, roots, custom;
    for (int i = 0; i < 12; ++i)
    {
        roots.addItem (kNoteNames[static_cast<std::size_t> (i)], true, scale.root == i, [this, i] { scale.root = i; saveScale(); });
        custom.addItem (kNoteNames[static_cast<std::size_t> ((scale.root + i) % 12)], i != 0, ((scale.mask >> i) & 1) != 0, [this, i] { scale.mask = static_cast<std::uint16_t> (scale.mask ^ (1u << i)); saveScale(); });
    }
    m.addItem ("Highlight scale", true, highlightScale, [this] { highlightScale = ! highlightScale; saveScale(); });
    m.addItem ("Snap notes to scale", true, snapToScale, [this] { snapToScale = ! snapToScale; saveScale(); });
    m.addItem ("Ghost notes from other channels", true, ghosts, [this] { ghosts = ! ghosts; grid->repaint(); });
    m.addSubMenu ("Root", roots);
    m.addSeparator();
    bool known = false;
    for (auto& s : kScales)
    {
        known = known || s.mask == scale.mask;
        m.addItem (s.name, true, s.mask == scale.mask, [this, s] { scale.mask = s.mask; saveScale(); });
    }
    m.addSubMenu ("Custom", custom, true, nullptr, ! known);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (scaleButton));
}

void PianoRollPanel::showEditMenu()
{
    const auto key = [this] (int code, int mods) { return [this, code, mods] { keyPressed (juce::KeyPress (code, juce::ModifierKeys (mods), 0)); }; };
    const auto command = juce::ModifierKeys::commandModifier;
    juce::PopupMenu m;
    const bool any = ! selection.empty();
    m.addItem ("Select all", key ('a', command));
    m.addItem ("Quantize to snap", key ('q', command));
    m.addItem ("Humanize", [this] { editNotes ("Humanize", [this] (Notes& n) { humanizeNotes (n, selection, 18, 0.08f, juce::Random::getSystemRandom().nextInt() & 0x7fffffff); }); });
    m.addSeparator();
    m.addItem ("Copy", any, false, key ('c', command));
    m.addItem ("Cut", any, false, key ('x', command));
    m.addItem ("Paste at playhead", ! clipboard.empty(), false, key ('v', command));
    m.addItem ("Duplicate", any, false, key ('d', command));
    m.addItem ("Delete", any, false, key (juce::KeyPress::deleteKey, 0));
    m.addSeparator();
    m.addItem ("Octave up", any, false, key (juce::KeyPress::upKey, juce::ModifierKeys::shiftModifier));
    m.addItem ("Octave down", any, false, key (juce::KeyPress::downKey, juce::ModifierKeys::shiftModifier));
    m.addSeparator();
    m.addItem ("Zoom to fit", [this] { fit(); scrolled(); });
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (editButton));
}
} // namespace son
