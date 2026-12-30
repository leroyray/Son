#include "RackPanel.h"
#include "../Mixer/MixerPanel.h"
#include "Dragging.h"
#include "../Plugins/PluginBrowser.h"

namespace son
{
namespace
{
constexpr int kRowHeight = 32, kControlsWidth = 262, kBottom = 14, kColumns = 20, kAhead = 16;       // kAhead: grey steps offered past the end
const Step kNoStep;

const Step& stepAt (const ChannelPart* part, int i)
{
    return part != nullptr && i < static_cast<int> (part->steps.size()) ? part->steps[static_cast<std::size_t> (i)] : kNoStep;
}
}

// ---- Step buttons ---------------------------------------------------------

class RackPanel::StepGrid final : public juce::Component, public juce::SettableTooltipClient
{
public:
    StepGrid (RackPanel& r, Id c) : rack (r), channel (c) { setTitle ("Steps"); }

    [[nodiscard]] const ChannelPart* part() const
    {
        const auto* p = rack.session.project().findPattern (rack.session.pattern());
        if (p == nullptr) return nullptr;
        const auto it = p->parts.find (channel);
        return it != p->parts.end() ? &it->second : nullptr;
    }
    [[nodiscard]] int count() const
    {
        const auto* p = rack.session.project().findPattern (rack.session.pattern());
        return p != nullptr ? p->stepCount : kDefaultSteps;
    }
    [[nodiscard]] juce::Rectangle<int> cell (int i) const
    {
        return { i * rack.stepWidth - rack.stepScroll, 3, rack.stepWidth, getHeight() - 6 };
    }

    void paint (juce::Graphics& g) override
    {
        const auto& t = Theme::get();
        const auto* ch = rack.session.project().findChannel (channel);
        const auto colour = t.clip (ch != nullptr ? ch->colour : 0);
        const auto* data = part();
        if (data != nullptr && data->usesNotes) { paintNotes (g, *data, colour); return; }

        const int inside = count();
        for (int i = rack.stepScroll / rack.stepWidth; i < rack.shownSteps; ++i)
        {
            const auto& s = stepAt (data, i);
            const auto r = cell (i).reduced (rack.stepWidth > 14 ? 2 : 1, 1);
            if (r.getX() > getWidth()) break;
            if (i >= inside)                                        // past the end: a click makes the pattern longer
            {
                g.setColour (t.dim.withAlpha (i == hovered ? 0.2f : 0.035f));
                g.fillRect (r);
                g.setColour (t.dim.withAlpha (i == hovered ? 0.6f : 0.16f));
                g.drawRect (r);
                if (s.on) { g.setColour (t.dim.withAlpha (0.35f)); g.fillRect (r.reduced (5, 11)); }   // left from when the pattern was longer
                continue;
            }
            // Beats take turns between cyan and pink.
            const bool lit = i == rack.playingStep;
            const auto group = (i / 4) % 2 == 0 ? t.second : t.accent;
            const float strength = s.velocity * (0.4f + 0.6f * s.probability);
            if (s.on) drawGlow (g, r, colour, 0.16f + 0.2f * strength, 2);
            g.setColour (t.background.interpolatedWith (s.on ? colour : group, s.on ? 0.10f + (lit ? 0.14f : 0.0f) : lit ? 0.16f : 0.05f));
            g.fillRect (r);
            if (s.on)
            {
                const float level = rack.mode == StepMode::probability ? s.probability
                                  : rack.mode == StepMode::pitch       ? juce::jlimit (0.0f, 1.0f, 0.5f + static_cast<float> (s.pitchOffset) / 48.0f)
                                  : rack.mode == StepMode::velocity    ? s.velocity : 1.0f;
                const auto art = r.reduced (2, 2);
                const int columns = std::max (1, (art.getWidth() + 1) / kCharW), lines = std::max (1, art.getHeight() / kCharH);
                const juce::Point<int> corner (art.getCentreX() - (columns * kCharW - 1) / 2, art.getCentreY() - lines * kCharH / 2);
                const int height = juce::roundToInt (level * static_cast<float> (r.getHeight() - 2));
                if (rack.mode != StepMode::toggle)
                {
                    g.setColour (colour.withAlpha (0.28f));
                    g.fillRect (r.withTop (r.getBottom() - 1 - height));
                }
                drawLight (g, corner, columns, lines, [&] (int x, int y)
                {
                    if (rack.mode != StepMode::toggle && corner.y + y * kCharH + kCharH / 2 < r.getBottom() - 1 - height) return 0.0f;
                    const auto pick = scramble (x + i * 5, y, static_cast<int> (channel));
                    return (lit ? 0.75f : 0.0f) + 0.20f + 0.40f * strength + (pick % 7 == 0 && strength > 0.7f ? 0.2f : 0.0f);
                }, colour);
                if (rack.mode != StepMode::toggle) { g.setColour (t.text); g.fillRect (r.getX(), r.getBottom() - 1 - height, r.getWidth(), 1); }
            }
            g.setColour (lit ? t.text : s.on ? colour : t.background.interpolatedWith (group, 0.24f));
            g.drawRect (r);
        }
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        rack.session.selectChannel (channel);
        const auto* data = part();
        if (data != nullptr && data->usesNotes) { if (! e.mods.isPopupMenu() && rack.onOpenPianoRoll) rack.onOpenPianoRoll(); return; }
        const int index = columnAt (e.x);
        if (e.getNumberOfClicks() > 1 && index == std::exchange (justAdded, -1) && ! e.mods.isPopupMenu()) return;       // a double-click on a grey step keeps its note
        growing = index >= count();
        justAdded = growing ? index : -1;
        // Only painting adds steps: there is nothing past the end to erase or to adjust.
        if (growing && (e.mods.isPopupMenu() || rack.mode != StepMode::toggle || index >= rack.shownSteps)) return;
        dragging = true;
        lastIndex = index;
        erasing = e.mods.isPopupMenu();
        painting = growing || (! erasing && ! stepAt (data, index).on);
        rack.session.store.beginGesture (erasing ? "Erase steps" : rack.mode == StepMode::toggle ? "Paint steps" : "Adjust steps");
        apply (e);
    }
    void mouseDrag (const juce::MouseEvent& e) override { if (dragging) apply (e); }
    void mouseUp (const juce::MouseEvent&) override
    {
        if (dragging) rack.session.store.endGesture();
        dragging = false;
    }
    void mouseMove (const juce::MouseEvent& e) override
    {
        const auto* data = part();
        const int index = columnAt (e.x);
        hover ((data == nullptr || ! data->usesNotes) && rack.mode == StepMode::toggle && index >= count() && index < rack.shownSteps ? index : -1);
    }
    void mouseExit (const juce::MouseEvent&) override { hover (-1); }
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
    {
        // Sideways, or with Shift, or when there is nothing to scroll up and down.
        const bool sideways = std::abs (wheel.deltaX) > std::abs (wheel.deltaY);
        if (! sideways && ! e.mods.isShiftDown() && rack.list.getHeight() > rack.viewport.getHeight()) { Component::mouseWheelMove (e, wheel); return; }
        const float turn = (sideways ? wheel.deltaX : wheel.deltaY) * (wheel.isReversed ? -1.0f : 1.0f);
        rack.scrollSteps (rack.stepScroll - juce::roundToInt (turn * 8.0f * static_cast<float> (rack.stepWidth)));
    }
    juce::String getTooltip() override { return hovered < 0 ? juce::String() : "Click to add a note here. The pattern grows by " + juce::String (stepCountToReach (count(), hovered, rack.growth()) - count()) + " steps."; }

private:
    [[nodiscard]] int columnAt (int x) const { return std::max (0, (x + rack.stepScroll) / std::max (1, rack.stepWidth)); }
    /** A drag that began inside the pattern stays inside it; one that began past the end keeps adding steps. */
    [[nodiscard]] int indexAt (int x) const { return std::min (columnAt (x), (growing ? rack.shownSteps : count()) - 1); }
    void hover (int i) { if (i != hovered) { hovered = i; repaint(); } }

    void apply (const juce::MouseEvent& e)
    {
        // Fast drags skip pixels, so cover every step since the last event.
        const int here = indexAt (e.x), from = std::min (here, lastIndex), to = std::max (here, lastIndex);
        lastIndex = here;
        const float level = juce::jlimit (0.0f, 1.0f, 1.0f - static_cast<float> (e.y - 4) / static_cast<float> (getHeight() - 8));
        const int before = count(), needed = growing ? stepCountToReach (before, to, rack.growth()) : before;
        rack.session.store.edit ("Steps", [&] (Project& p)
        {
            if (needed != before) if (auto* pattern = p.editPattern (rack.session.pattern())) setStepCount (*pattern, needed);
            auto* data = p.editPart (rack.session.pattern(), channel);
            if (data == nullptr) return;
            for (int i = from; i <= to; ++i)
            {
                auto& s = data->steps[static_cast<std::size_t> (i)];
                if (erasing) { s.on = false; continue; }
                switch (rack.mode)
                {
                    case StepMode::toggle:      s.on = painting; break;
                    case StepMode::velocity:    if (s.on) s.velocity = std::max (0.05f, level); break;
                    case StepMode::probability: if (s.on) s.probability = level; break;
                    case StepMode::pitch:       if (s.on) s.pitchOffset = juce::roundToInt ((level - 0.5f) * 48.0f); break;
                }
            }
        });
        if (needed != before) { hover (-1); rack.session.setStatus ("pattern is now " + juce::String (needed) + " steps long"); }
        const auto& s = stepAt (part(), here);
        if (rack.mode != StepMode::toggle && s.on)
            rack.session.setStatus ("step " + juce::String (here + 1) + ": velocity " + formatPercent (s.velocity)
                                    + ", probability " + formatPercent (s.probability) + ", pitch " + (s.pitchOffset > 0 ? "+" : "") + juce::String (s.pitchOffset));
    }

    void paintNotes (juce::Graphics& g, const ChannelPart& data, juce::Colour colour) const
    {
        const auto length = static_cast<float> (rack.session.currentPatternLength());
        const auto pixelsPerTick = static_cast<float> (rack.stepWidth) / static_cast<float> (kStepTicks);
        const auto r = getLocalBounds().withX (-rack.stepScroll).withWidth (juce::roundToInt (length * pixelsPerTick)).reduced (2, 4);
        g.setColour (Theme::get().background);
        g.fillRect (r);
        g.setColour (Theme::get().line);
        g.drawRect (r);
        int low = 127, high = 0;
        for (auto& n : data.notes) { low = std::min (low, n.pitch); high = std::max (high, n.pitch); }
        juce::RectangleList<float> bars, light;
        for (auto& n : data.notes)
        {
            const int y = high == low ? r.getCentreY() - 1 : r.getY() + 3 + (high - n.pitch) * (r.getHeight() - 9) / (high - low);
            const int x = r.getX() + juce::roundToInt (static_cast<float> (n.start) * pixelsPerTick);
            const juce::Rectangle<int> bar (x, y, std::max (2, juce::roundToInt (static_cast<float> (n.length) * pixelsPerTick) - 1), 3);
            if (bar.getRight() < 0 || x > getWidth()) continue;
            bars.addWithoutMerging (bar.toFloat());
            light.addWithoutMerging (bar.expanded (1).toFloat());
            light.addWithoutMerging (bar.expanded (2).toFloat());
        }
        g.setColour (colour.withAlpha (0.16f));
        g.fillRectList (light);
        g.setColour (colour);
        g.fillRectList (bars);
    }

    RackPanel& rack;
    Id channel;
    int lastIndex = 0, hovered = -1, justAdded = -1;
    bool dragging = false, erasing = false, painting = true, growing = false;
};

// ---- One channel ----------------------------------------------------------

class RackPanel::Row final : public juce::Component
{
public:
    Row (RackPanel& r, Id channelId)
        : id (channelId), rack (r), steps (r, channelId),
          light ("Mute", [this] { juce::ModifierKeys::currentModifiers.isCtrlDown() ? toggle ("Solo", &Channel::solo) : toggle ("Mute", &Channel::mute); }),
          route ("M", "Mixer track", [this] { routeMenu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (route)); }),
          name ("", "Channel"),
          volume ("Channel volume", 0.0, 1.25, 0.75, formatDb),
          pan ("Channel pan", -1.0, 1.0, 0.0, formatPan)
    {
        auto& s = rack.session;
        light.setTooltip ("On or off. Hold Ctrl to hear only this channel.");
        light.onColour = [this] { return channel() != nullptr && channel()->solo ? Theme::get().accent : Theme::get().second; };
        light.addMouseListener (this, false);
        volume.setSkewFactor (0.5);
        volume.bind (s, "Channel volume", [this] { return static_cast<double> (channel()->volume); }, [this] (Project& p, double v) { p.editChannel (id)->volume = static_cast<float> (v); });
        pan.bind (s, "Channel pan", [this] { return static_cast<double> (channel()->pan); }, [this] (Project& p, double v) { p.editChannel (id)->pan = static_cast<float> (v); });
        volume.setTarget (s, { id, "volume" });
        pan.setTarget (s, { id, "pan" });
        for (auto* c : std::initializer_list<juce::Component*> { &light, &route, &name, &volume, &pan, &steps }) addAndMakeVisible (c);
        name.addMouseListener (this, false);
        name.onClick = [this] { rack.session.selectChannel (id); };
        name.setWantsKeyboardFocus (true);
    }

    void refresh()
    {
        const auto* c = channel();
        if (c == nullptr) return;
        light.setToggleState (! c->mute, juce::dontSendNotification);
        light.repaint();
        int number = 0;
        const auto& mixer = rack.session.project().mixer;
        while (number + 1 < static_cast<int> (mixer.size()) && mixer[static_cast<std::size_t> (number)]->id != c->mixerTrack) ++number;
        route.setText (number == 0 ? juce::String ("--") : juce::String (number));
        route.setTooltip (number == 0 ? juce::String ("Mixer track: none, straight to the master") : "Mixer track: " + juce::String::fromUTF8 (mixer[static_cast<std::size_t> (number)]->name.c_str()));
        name.setTitle ("Channel " + juce::String::fromUTF8 (c->name.c_str()));
        volume.refresh();
        pan.refresh();
        steps.setDescription (juce::String::fromUTF8 (c->name.c_str()) + " steps");
        repaint();
        steps.repaint();
    }

    void resized() override
    {
        auto r = getLocalBounds().withTrimmedLeft (2);
        light.setBounds (r.removeFromLeft (20));
        pan.setBounds (r.removeFromLeft (29).withSizeKeepingCentre (28, 28));
        volume.setBounds (r.removeFromLeft (29).withSizeKeepingCentre (28, 28));
        route.setBounds (r.removeFromLeft (36).reduced (2, 1));
        name.setBounds (r.removeFromLeft (132).reduced (2, 2));
        r.setLeft (kControlsWidth);
        steps.setBounds (r);
    }

    void paint (juce::Graphics& g) override
    {
        const auto& t = Theme::get();
        const auto* c = channel();
        if (c == nullptr) return;
        const bool selected = rack.session.channel() == id;
        if (dropping) { g.setColour (t.accent.withAlpha (0.25f)); g.fillRect (getLocalBounds()); }
        const auto box = name.getBounds().reduced (0, 1);
        if (selected) drawGlow (g, box, t.accent, 0.35f, 3);
        g.setColour (selected ? t.raised.interpolatedWith (t.accent, 0.13f) : t.raised);
        g.fillRect (box);
        g.setColour (selected ? t.text : t.line.interpolatedWith (t.dim, 0.14f));
        g.drawRect (box);
        g.setColour (t.clip (c->colour).withMultipliedAlpha (c->mute ? 0.4f : 1.0f));
        g.fillRect (box.withWidth (3));
        const auto words = juce::String::fromUTF8 (c->name.c_str());
        selected ? drawBold (g, words, box.reduced (8, 0), c->mute ? t.dim : t.text) : drawText (g, words, box.reduced (8, 0), c->mute ? t.dim : t.text);
        drawMeter (g, levelArea(), level);
    }

    void mouseDown (const juce::MouseEvent& e) override { if (e.mods.isPopupMenu()) showMenu(); }
    void mouseDoubleClick (const juce::MouseEvent& e) override { if (e.eventComponent == &name && rack.onOpenChannel) { rack.session.selectChannel (id); rack.onOpenChannel(); } }

    void setLevel (float peak)
    {
        const float next = std::max (std::min (1.0f, peak), level * 0.8f);
        if (std::abs (next - level) > 0.02f) { level = next; repaint (levelArea().expanded (1)); }
    }

    void setDropping (bool now) { if (std::exchange (dropping, now) != now) repaint(); }
    void moveSteps() { steps.repaint(); }

    const Id id;

private:
    [[nodiscard]] juce::Rectangle<int> levelArea() const { return { kControlsWidth - 11, 2, kCharW, 27 }; }
    [[nodiscard]] const Channel* channel() const { return rack.session.project().findChannel (id); }
    void toggle (const char* what, bool Channel::* member)
    {
        rack.session.store.edit (what, [&] (Project& p) { auto* c = p.editChannel (id); c->*member = ! (c->*member); });
    }
    juce::PopupMenu routeMenu()
    {
        auto& s = rack.session;
        const auto send = [&s, target = id] (Id to) { s.store.edit ("Channel route", [&] (Project& p) { if (auto* c = p.editChannel (target)) c->mixerTrack = to; }); s.selectMixerTrack (to); };
        auto m = mixerTrackMenu (s.project(), channel()->mixerTrack, [] (Id) { return true; }, send);
        m.addSeparator();
        m.addItem ("New mixer track", [&s, target = id]
        {
            Id made = 0;
            s.store.edit ("Channel route", [&] (Project& p)
            {
                const auto* c = p.findChannel (target);
                if (c == nullptr) return;
                made = addMixerTrack (p, c->name);
                p.editMixerTrack (made)->colour = c->colour;
                p.editChannel (target)->mixerTrack = made;
            });
            s.selectMixerTrack (made);
        });
        return m;
    }
    void rename()
    {
        askForText ("Rename channel", juce::String::fromUTF8 (channel()->name.c_str()), [&s = rack.session, target = id] (const juce::String& text)
        {
            s.store.edit ("Rename channel", [&] (Project& p) { if (auto* c = p.editChannel (target)) c->name = text.toStdString(); });
        });
    }

    void showMenu()
    {
        auto& s = rack.session;
        s.selectChannel (id);
        const auto target = id;
        const auto* data = steps.part();
        const bool notes = data != nullptr && data->usesNotes;
        const auto edit = [&s, target] (const char* what, std::function<void (Project&, ChannelPart&, int)> fn)
        {
            return [&s, target, what, fn]
            {
                s.store.edit (what, [&] (Project& p)
                {
                    if (auto* part = p.editPart (s.pattern(), target)) fn (p, *part, p.findPattern (s.pattern())->stepCount);
                });
            };
        };
        const auto position = static_cast<int> (std::find_if (s.project().channels.begin(), s.project().channels.end(), [&] (auto& c) { return c->id == target; }) - s.project().channels.begin());
        juce::PopupMenu m;
        m.addSectionHeader (juce::String::fromUTF8 (channel()->name.c_str()));
        for (int every : { 2, 4, 8 })
            m.addItem ("Fill every " + juce::String (every) + " steps", ! notes, false, edit ("Fill steps", [every] (Project&, ChannelPart& p, int n) { fillSteps (p, n, every); }));
        m.addItem ("Clear", edit ("Clear channel", [] (Project&, ChannelPart& p, int) { for (auto& x : p.steps) x.on = false; p.notes.clear(); }));
        m.addSeparator();
        m.addItem (notes ? "Use steps again" : "Convert steps to notes", notes
            ? edit ("Use steps", [] (Project&, ChannelPart& p, int) { p.usesNotes = false; })
            : edit ("Convert to notes", [] (Project&, ChannelPart& p, int n) { convertStepsToNotes (p, n); }));
        m.addSeparator();
        m.addItem (channel()->type == ChannelType::plugin ? "Open plugin" : channel()->type == ChannelType::synth ? "Open synth" : "Open sampler", [&r = rack] { if (r.onOpenChannel) r.onOpenChannel(); });
        m.addItem ("Edit in the piano roll", [&r = rack] { if (r.onOpenPianoRoll) r.onOpenPianoRoll(); });
        m.addItem ("Mute", true, channel()->mute, [safe = juce::Component::SafePointer<Row> (this)] { if (safe != nullptr) safe->toggle ("Mute", &Channel::mute); });
        m.addItem ("Solo", true, channel()->solo, [safe = juce::Component::SafePointer<Row> (this)] { if (safe != nullptr) safe->toggle ("Solo", &Channel::solo); });
        m.addSeparator();
        m.addItem ("Rename...", [safe = juce::Component::SafePointer<Row> (this)] { if (safe != nullptr) safe->rename(); });
        m.addSubMenu ("Colour", colourMenu (channel()->colour, [&s, target] (int c) { s.store.edit ("Channel colour", [&] (Project& p) { p.editChannel (target)->colour = c; }); }));
        m.addSubMenu ("Mixer track", routeMenu());
        m.addItem ("Clone", [&s, target] { Id made = 0; s.settlePlugins(); s.store.edit ("Clone channel", [&] (Project& p) { made = cloneChannel (p, target); }); s.selectChannel (made); });
        m.addItem ("Move up", position > 0, false, [&s, target, position] { s.store.edit ("Move channel", [&] (Project& p) { moveChannel (p, target, position - 1); }); });
        m.addItem ("Move down", position + 1 < static_cast<int> (s.project().channels.size()), false, [&s, target, position] { s.store.edit ("Move channel", [&] (Project& p) { moveChannel (p, target, position + 1); }); });
        m.addItem ("Delete", [&s, target] { s.store.edit ("Delete channel", [&] (Project& p) { removeChannel (p, target); }); });
        m.showMenuAsync (juce::PopupMenu::Options().withMousePosition());
    }

    RackPanel& rack;
    StepGrid steps;
    Led light;
    CharButton route;
    // Clickable area over the name; the row paints the text itself.
    struct NameArea final : juce::Button
    {
        NameArea (const juce::String&, const juce::String& n) : juce::Button (n) {}
        void paintButton (juce::Graphics& g, bool, bool) override
        {
            if (hasKeyboardFocus (false)) { g.setColour (Theme::get().text); g.drawRect (getLocalBounds().reduced (1)); }
        }
    } name;
    Knob volume, pan;
    float level = 0;
    bool dropping = false;
};

// ---- Panel ----------------------------------------------------------------

RackPanel::RackPanel (Session& s)
    : Panel ("Channel Rack", Icon::rack), session (s),
      addButton (Icon::plus, "Add channel", [this] { showAddMenu(); }),
      stepsButton ("16 STEPS", "Pattern length", [this] { showStepsMenu(); }),
      filterButton ("ALL", "Which channels to show", [this] { showFilterMenu(); })
{
    const std::array<std::pair<const char*, const char*>, 4> names { { { "STEP", "Click or drag to paint steps, right-click to erase" }, { "VEL", "Drag to set step velocity" },
                                                                     { "PROB", "Drag to set step probability" }, { "PITCH", "Drag to set step pitch, up to two octaves either way" } } };
    for (std::size_t i = 0; i < modeButtons.size(); ++i)
    {
        modeButtons[i] = std::make_unique<CharButton> (names[i].first, names[i].second, [this, i] { setMode (static_cast<StepMode> (i)); });
        addAndMakeVisible (*modeButtons[i]);
    }
    minimumWidth = 560;
    minimumHeight = 150;
    list.addAndMakeVisible (addButton);
    addAndMakeVisible (stepsButton);
    addAndMakeVisible (filterButton);
    addChildComponent (stepBar);
    stepBar.setAutoHide (false);
    stepBar.addListener (this);
    addAndMakeVisible (viewport);
    viewport.setViewedComponent (&list, false);
    viewport.setScrollBarsShown (true, false);
    viewport.setScrollBarThickness (10);
    session.addListener (this);
    setMode (StepMode::toggle);
    refresh();
    startTimerHz (30);
}

RackPanel::~RackPanel() { session.removeListener (this); }

void RackPanel::setMode (StepMode m)
{
    mode = m;
    for (std::size_t i = 0; i < modeButtons.size(); ++i) modeButtons[i]->setToggleState (i == static_cast<std::size_t> (m), juce::dontSendNotification);
    list.repaint();
}

void RackPanel::refresh()
{
    std::vector<Cow<Channel>> channels;
    for (auto& c : session.project().channels)
        if (filter == Filter::all || c->type == (filter == Filter::samplers ? ChannelType::sampler : filter == Filter::synths ? ChannelType::synth : ChannelType::plugin)) channels.push_back (c);
    const bool same = rows.size() == channels.size()
                   && std::equal (rows.begin(), rows.end(), channels.begin(), [] (auto& r, auto& c) { return r->id == c->id; });
    if (! same)
    {
        rows.clear();
        for (auto& c : channels)
        {
            rows.push_back (std::make_unique<Row> (*this, c->id));
            list.addAndMakeVisible (*rows.back());
        }
        dropTarget = -1;
        resized();
    }
    for (auto& r : rows) r->refresh();
    if (const auto* p = session.project().findPattern (session.pattern()))
    {
        stepsButton.setText (juce::String (p->stepCount) + " STEPS");
        layoutSteps();
    }
}

void RackPanel::selectionChanged()
{
    refresh();
    for (auto& r : rows)                             // a new channel may be out of sight
        if (r->id == session.channel())
            if (const auto view = viewport.getViewArea(); r->getY() < view.getY() || r->getBottom() > view.getBottom())
                viewport.setViewPosition (0, r->getY() < view.getY() ? r->getY() : r->getBottom() - view.getHeight());
}

void RackPanel::resized()
{
    auto bar = titleArea();
    stepsButton.setBounds (bar.removeFromRight (10 * kCellW + 2));
    bar.removeFromRight (6);
    for (auto it = modeButtons.rbegin(); it != modeButtons.rend(); ++it) (*it)->setBounds (bar.removeFromRight ((*it)->idealWidth()));
    bar.removeFromRight (6);
    filterButton.setBounds (bar.removeFromRight (10 * kCellW));

    auto r = content();
    stepBar.setBounds (r.removeFromBottom (kBottom).withTrimmedLeft (kControlsWidth).withTrimmedTop (3));
    viewport.setBounds (r);
    const int height = (static_cast<int> (rows.size()) + 1) * kRowHeight;
    list.setSize (r.getWidth() - (height > r.getHeight() ? viewport.getScrollBarThickness() + 2 : 0), height);
    int y = 0;
    for (auto& x : rows) { x->setBounds (0, y, list.getWidth(), kRowHeight); y += kRowHeight; }
    addButton.setBounds (118, y + 3, 128, kRowHeight - 8);
    layoutSteps();
}

void RackPanel::layoutSteps()
{
    const auto* p = session.project().findPattern (session.pattern());
    const int room = std::max (1, list.getWidth() - kControlsWidth), steps = p != nullptr ? p->stepCount : kDefaultSteps;
    stepWidth = juce::jlimit (16, 30, room / kColumns);             // the same for every length, so growing moves nothing
    const int written = static_cast<int> ((session.currentPatternLength() + kStepTicks - 1) / kStepTicks);      // piano roll notes can reach further than the steps
    shownSteps = std::max (written, std::min (kMaxSteps, std::max (steps + kAhead, (room + stepWidth - 1) / stepWidth)));
    const int all = shownSteps * stepWidth;
    stepScroll = juce::jlimit (0, std::max (0, all - room), stepScroll);
    stepBar.setVisible (all > room);
    stepBar.setRangeLimits (0, std::max (all, room), juce::dontSendNotification);
    stepBar.setCurrentRange (stepScroll, room, juce::dontSendNotification);
    list.repaint();
}

void RackPanel::paint (juce::Graphics& g)
{
    Panel::paint (g);
    const auto& t = Theme::get();
    if (dropTarget >= static_cast<int> (rows.size())) { g.setColour (t.accent); g.drawRect (viewport.getBounds(), 2); }
}

// ---- Dropping sounds and plugins -------------------------------------------------

int RackPanel::rowAt (juce::Point<int> p) const
{
    const int y = p.y - viewport.getY() + viewport.getViewPositionY(), i = y >= 0 ? y / kRowHeight : -1;
    if (! viewport.getBounds().contains (p) || i < 0 || i >= static_cast<int> (rows.size())) return static_cast<int> (rows.size());
    const auto* c = session.project().findChannel (rows[static_cast<std::size_t> (i)]->id);
    return c != nullptr && c->type == ChannelType::sampler ? i : static_cast<int> (rows.size());
}

void RackPanel::showDrop (int target)
{
    if (target == dropTarget) return;
    dropTarget = target;
    for (std::size_t i = 0; i < rows.size(); ++i) rows[i]->setDropping (static_cast<int> (i) == target);
    repaint();
}

void RackPanel::drop (const juce::StringArray& sources, int target)
{
    showDrop (-1);
    for (auto& source : sources)
    {
        if (! session.isSound (source)) continue;
        if (target >= 0 && target < static_cast<int> (rows.size())) { session.loadSample (rows[static_cast<std::size_t> (target)]->id, source.toStdString()); target = -1; }
        else session.addSampler (source.toStdString());
    }
}

bool RackPanel::isInterestedInDragSource (const SourceDetails& d)
{
    const auto x = Dragged::from (d.description);
    if (x.kind == Dragged::Kind::sound) return session.isSound (x.value);
    const auto plugin = x.kind == Dragged::Kind::plugin ? x.plugin (session) : std::nullopt;
    return plugin && plugin->isInstrument;
}
void RackPanel::itemDragMove (const SourceDetails& d) { showDrop (Dragged::from (d.description).kind == Dragged::Kind::sound ? rowAt (d.localPosition.toInt()) : static_cast<int> (rows.size())); }
void RackPanel::itemDropped (const SourceDetails& d)
{
    const auto x = Dragged::from (d.description);
    if (x.kind == Dragged::Kind::sound) { drop ({ x.value }, rowAt (d.localPosition.toInt())); return; }
    showDrop (-1);
    if (const auto plugin = x.plugin (session)) session.addPluginChannel (*plugin);
}
bool RackPanel::isInterestedInFileDrag (const juce::StringArray& files) { return std::any_of (files.begin(), files.end(), [this] (auto& f) { return session.isSound (f); }); }
void RackPanel::filesDropped (const juce::StringArray& files, int x, int y) { drop (files, rowAt ({ x, y })); }

void RackPanel::timerCallback()
{
    for (auto& r : rows) r->setLevel (session.takeChannelPeak (r->id));
    const int step = session.engine.state() == TransportState::playing ? static_cast<int> (std::floor (session.patternPosition() / static_cast<double> (kStepTicks))) : -1;
    if (step != playingStep) { playingStep = step; for (auto& r : rows) r->moveSteps(); }
}

void RackPanel::showAddMenu()
{
    const auto add = [this] (ChannelType type, const char* name, const char* source)
    {
        return [this, type, name, source]
        {
            Id made = 0;
            session.store.edit ("Add channel", [&] (Project& p) { made = addChannel (p, type, name, source); });
            session.selectChannel (made);
        };
    };
    juce::PopupMenu m, drums;
    m.addItem ("Synth", add (ChannelType::synth, "Synth", ""));
    m.addItem ("Sampler (drop a sample on it)", add (ChannelType::sampler, "Sampler", ""));
    drums.addItem ("Kick", add (ChannelType::sampler, "Kick", "builtin:kick"));
    drums.addItem ("Snare", add (ChannelType::sampler, "Snare", "builtin:snare"));
    drums.addItem ("Clap", add (ChannelType::sampler, "Clap", "builtin:clap"));
    drums.addItem ("Hat", add (ChannelType::sampler, "Hat", "builtin:hat"));
    drums.addItem ("Open hat", add (ChannelType::sampler, "Open Hat", "builtin:openhat"));
    drums.addItem ("808", add (ChannelType::sampler, "808", "builtin:808"));
    m.addSubMenu ("Drum", drums);
    m.addSeparator();
    const auto plugins = pluginMenu (session, true, [this] (const juce::PluginDescription& d) { session.addPluginChannel (d); });
    if (plugins.getNumItems() > 0) m.addSubMenu ("Plugin", plugins);
    m.addItem (plugins.getNumItems() > 0 ? "All plugins..." : "Find plugins...", [this] { if (onShowPlugins) onShowPlugins(); });
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (addButton));
}

void RackPanel::setFilter (Filter f)
{
    filter = f;
    refresh();
    filterButton.setText (f == Filter::all ? "ALL" : f == Filter::samplers ? "SAMPLERS" : f == Filter::synths ? "SYNTHS" : "PLUGINS");
}

void RackPanel::showFilterMenu()
{
    juce::PopupMenu m;
    for (auto [name, f] : { std::pair { "All", Filter::all }, { "Samplers", Filter::samplers }, { "Synths", Filter::synths }, { "Plugins", Filter::plugins } })
        m.addItem (name, true, filter == f, [this, f] { setFilter (f); });
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (filterButton));
}

void RackPanel::showStepsMenu()
{
    const auto* pattern = session.project().findPattern (session.pattern());
    juce::PopupMenu m;
    for (int n : { 8, 12, 16, 24, 32, 48, 64, 96, 128, 256 })
        m.addItem (juce::String (n) + " steps", true, pattern != nullptr && pattern->stepCount == n, [this, n]
        {
            session.store.edit ("Pattern length", [&] (Project& p) { setStepCount (*p.editPattern (session.pattern()), n); });
        });
    m.addSeparator();
    m.addSectionHeader ("Clicking a grey step adds");
    const bool bar = session.settings->getBoolValue ("rackGrowsByBar", false);
    m.addItem ("4 steps", true, ! bar, [this] { session.settings->setValue ("rackGrowsByBar", false); });
    m.addItem ("One bar", true, bar, [this] { session.settings->setValue ("rackGrowsByBar", true); });
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (stepsButton));
}

int RackPanel::growth() const
{
    return session.settings->getBoolValue ("rackGrowsByBar", false) ? std::max (1, static_cast<int> (session.project().timeSignature.barTicks() / kStepTicks)) : 4;
}
} // namespace son
