#include "MixerPanel.h"
#include "EqualizerPanel.h"
#include "../Plugins/PluginBrowser.h"
#include "../Project/ProjectFile.h"
#include "../UI/Dragging.h"

namespace son
{
namespace
{
juce::String utf8 (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }

EffectSlot* slotById (Project& p, Id track, Id slot) { return findEffect (p, track, slot); }
juce::String effectName (const EffectSlot& s) { return s.type == EffectType::plugin ? utf8 (s.plugin.name) : juce::String (effectInfo (s.type).name); }

/** Vertical fader. */
class Fader final : public BoundSlider
{
public:
    explicit Fader (const juce::String& name) : BoundSlider (juce::Slider::LinearVertical)
    {
        setTitle (name);
        setRange (0.0, kMaxFader);
        setSkewFactor (0.5);
        setDoubleClickReturnValue (true, 1.0);
        textFromValueFunction = formatDb;
        setSliderSnapsToMousePosition (false);
        setScrollWheelEnabled (false);
        setVelocityModeParameters (0.4, 1, 0.0, true, juce::ModifierKeys::shiftModifier);
        setWantsKeyboardFocus (true);
    }
    std::function<bool()> selected;                         // its track is
    void paint (juce::Graphics& g) override
    {
        const auto& t = Theme::get();
        const auto r = getLocalBounds();
        const int at = juce::jlimit (8, std::max (8, r.getHeight() - 8), juce::roundToInt (getPositionOfValue (getValue())));
        const bool chosen = selected && selected();
        const auto colour = chosen ? t.accent : t.text;
        // A plain groove, quieter than the meter, so that only the meter looks like sound.
        const auto groove = r.withSizeKeepingCentre (4, std::max (0, r.getHeight() - 8));
        g.setColour (t.raised);
        g.fillRect (groove);
        g.setColour ((chosen ? t.accent : t.dim).withMultipliedAlpha (isEnabled() ? 0.7f : 0.3f));
        g.fillRect (groove.withTop (std::min (at, groove.getBottom())));
        const int unity = juce::roundToInt (getPositionOfValue (1.0));
        g.setColour (t.dim);
        g.fillRect (r.getX() + 1, unity, 5, 1);
        g.fillRect (r.getRight() - 6, unity, 5, 1);
        drawThumb (g, juce::Rectangle<int> (std::min (22, r.getWidth() - 4), 12).withCentre ({ r.getCentreX(), at }), isMouseOverOrDragging() || hasKeyboardFocus (false) ? t.text : colour);
    }
};
}

juce::PopupMenu mixerTrackMenu (const Project& p, Id current, const std::function<bool (Id)>& allowed, std::function<void (Id)> choose)
{
    juce::PopupMenu m;
    int number = 0;
    for (auto& t : p.mixer)
    {
        const auto label = number == 0 ? utf8 (t->name) : juce::String (number) + "  " + utf8 (t->name);
        m.addItem (label, allowed (t->id), t->id == current, [choose, id = t->id] { choose (id); });
        ++number;
    }
    return m;
}

// ---- Channel strip -----------------------------------------------------------

class MixerPanel::Strip final : public juce::Component, public juce::SettableTooltipClient
{
public:
    Strip (MixerPanel& p, Id trackId)
        : id (trackId), panel (p), fader ("Volume"), pan ("Pan", -1.0, 1.0, 0.0, formatPan),
          light ("Mute", [this] { juce::ModifierKeys::currentModifiers.isCtrlDown() && id != kMasterId ? flip ("Solo", &MixerTrack::solo) : flip ("Mute", &MixerTrack::mute); })
    {
        auto& s = panel.session;
        light.setTooltip (id == kMasterId ? "On or off" : "On or off. Hold Ctrl to hear only this track.");
        light.onColour = [this] { return track() != nullptr && track()->solo ? Theme::get().accent : Theme::get().second; };
        fader.bind (s, "Mixer volume", [this] { const auto* t = track(); return t != nullptr ? static_cast<double> (t->volume) : 0.0; },
                    [this] (Project& x, double v) { if (auto* t = x.editMixerTrack (id)) t->volume = static_cast<float> (v); });
        pan.bind (s, "Mixer pan", [this] { const auto* t = track(); return t != nullptr ? static_cast<double> (t->pan) : 0.0; },
                  [this] (Project& x, double v) { if (auto* t = x.editMixerTrack (id)) t->pan = static_cast<float> (v); });
        fader.setTarget (s, { id, "volume" });
        pan.setTarget (s, { id, "pan" });
        fader.selected = [this] { return panel.session.mixerTrack() == id; };
        for (auto* c : std::initializer_list<juce::Component*> { &fader, &pan, &light }) { addAndMakeVisible (c); c->addMouseListener (this, false); }
    }

    void refresh (int position)
    {
        number = position;
        const auto* t = track();
        if (t == nullptr) return;
        setTitle ("Mixer track " + utf8 (t->name));
        setTooltip (utf8 (t->name) + (id == kMasterId ? juce::String() : " > " + utf8 (panel.session.project().findMixerTrack (t->output)->name)) + "\nThe number on top is the loudest peak in dB. Click it to start again.");
        fader.setTitle (utf8 (t->name) + " volume");
        light.setToggleState (! t->mute, juce::dontSendNotification);
        fader.refresh();
        pan.refresh();
        repaint();
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (3, 0).withTrimmedTop (headHeight + 4).withTrimmedBottom (30);
        auto top = r.removeFromTop (std::max (40, (r.getHeight() - 48) * 9 / 20));
        peakText = top.getHeight() >= 110 ? top.removeFromTop (16).withTrimmedBottom (3) : juce::Rectangle<int>();   // a low window has only a light
        meters = top.removeFromRight (id == kMasterId ? 38 : 25);
        nameArea = top;
        light.setBounds (r.removeFromTop (18).withSizeKeepingCentre (20, 18));
        pan.setBounds (r.removeFromTop (28).withSizeKeepingCentre (28, 28));
        fader.setBounds (r.withSizeKeepingCentre (std::min (30, r.getWidth()), r.getHeight()));
    }

    void paint (juce::Graphics& g) override
    {
        const auto& t = Theme::get();
        const auto* data = track();
        if (data == nullptr) return;
        const bool selected = panel.session.mixerTrack() == id;
        const auto box = getLocalBounds().reduced (1, 0);
        const auto colour = id == kMasterId ? t.accent : t.clip (data->colour);
        g.setColour (selected ? t.background.interpolatedWith (t.accent, 0.1f) : t.background);
        g.fillRect (box);
        g.setColour (selected ? t.accent : t.line.withMultipliedAlpha (0.75f));
        g.drawRect (box);
        if (selected) { g.setColour (t.accent.withAlpha (0.16f)); g.drawRect (box.reduced (1), 2); }
        g.setFont (monoFont (7.0f));
        const auto label = id == kMasterId ? juce::String ("M") : juce::String (number);
        if (selected) drawBold (g, label, box.withHeight (headHeight), t.text, juce::Justification::centred, 7.0f);
        else { g.setColour (t.dim); g.drawText (label, box.withHeight (headHeight), juce::Justification::centred, false); }
        g.setColour (colour);
        g.fillRect (box.reduced (6, 0).withY (headHeight - 1).withHeight (2));

        // The name runs upwards beside the meter.
        {
            const juce::Graphics::ScopedSaveState saved (g);
            g.addTransform (juce::AffineTransform::rotation (-juce::MathConstants<float>::halfPi).translated (static_cast<float> (nameArea.getX()), static_cast<float> (nameArea.getBottom())));
            g.setFont (monoFont());
            g.setColour (data->mute ? t.dim.withAlpha (0.6f) : selected ? t.text : t.text.withAlpha (0.75f));
            g.drawText (utf8 (data->name), 2, 0, nameArea.getHeight() - 2, nameArea.getWidth(), juce::Justification::centredLeft, true);
        }

        g.setFont (monoFont (7.0f));
        g.setColour (t.text.withAlpha (0.85f));
        g.drawText (formatDb (fader.getValue()).upToFirstOccurrenceOf (" ", false, false), volumeText(), juce::Justification::centred, false);
        g.setFont (monoFont (6.4f));
        if (id != kMasterId)
        {
            const auto& p = panel.session.project();
            const auto to = std::find_if (p.mixer.begin(), p.mixer.end(), [&] (auto& x) { return x->id == data->output; });
            const bool direct = data->output == kMasterId;
            const auto area = getLocalBounds().removeFromBottom (15);
            if (direct && data->sends.empty()) drawIcon (g, Icon::down, area.withSizeKeepingCentre (8, 8), t.dim);
            else
            {
                g.setColour (t.accent);
                g.drawText (">" + (direct ? juce::String ("M") : juce::String (static_cast<int> (to - p.mixer.begin()))) + (data->sends.empty() ? juce::String() : "+" + juce::String (data->sends.size())), area, juce::Justification::centred, false);
            }
        }

        // The loudest peak so far, then decibels beside a bar for each side.
        const bool clipped = loudest > 1.0f;
        auto area = meters;
        if (peakText.isEmpty())
        {
            g.setColour (clipped ? t.warn : t.line);
            g.fillRect (area.removeFromTop (5).withHeight (3));
        }
        else
        {
            g.setColour (clipped ? t.warn : t.raised);
            g.fillRect (peakText);
            const auto text = loudest > 0 ? peakWords() : juce::String ("-");
            if (clipped) drawBold (g, text, peakText, t.background, juce::Justification::centred, 7.0f);
            else { g.setFont (monoFont (7.0f)); g.setColour (loudest > 0 ? t.text : t.dim); g.drawText (text, peakText, juce::Justification::centred, false); }
        }
        const int gap = id == kMasterId ? 2 : 1, width = id == kMasterId ? 11 : 6;
        auto bars = area.removeFromRight (2 * width + gap);
        drawLevelScale (g, area.withTrimmedRight (gap));
        drawLevelBar (g, bars.removeFromLeft (width), level[0], held[0]);
        drawLevelBar (g, bars.removeFromRight (width), level[1], held[1]);
    }

    void setLevel (std::pair<float, float> peaks)
    {
        const std::array now { peaks.first, peaks.second };
        bool changed = false;
        for (std::size_t i = 0; i < 2; ++i)
        {
            const float next = std::max (now[i], level[i] * 0.82f) < 0.0005f ? 0.0f : std::max (now[i], level[i] * 0.82f);
            changed = changed || next != level[i];
            level[i] = next;
            if (next >= held[i]) { held[i] = next; holding[i] = holdFrames; }
            else if (holding[i] > 0) --holding[i];
            else { held[i] = std::max (next, held[i] * 0.82f) < 0.0005f ? 0.0f : std::max (next, held[i] * 0.82f); changed = true; }
        }
        if (changed) repaint (meters);
        if (const float most = std::max (now[0], now[1]); most > loudest && most >= 0.0005f) setLoudest (most);
        if (std::exchange (shownVolume, fader.getValue()) != shownVolume) repaint (volumeText());   // automation moves it
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        panel.session.selectMixerTrack (id);
        if (e.mods.isPopupMenu()) { if (e.eventComponent == this) showMenu(); return; }
        if (e.eventComponent == this && (meters.contains (e.getPosition()) || peakText.contains (e.getPosition()))) setLoudest (0);
    }
    void mouseDoubleClick (const juce::MouseEvent& e) override { if (e.eventComponent == this && (e.y < headHeight || nameArea.contains (e.getPosition()))) rename(); }

    const Id id;

private:
    static constexpr int headHeight = 17, holdFrames = 40;   // a peak stays for 1.3 seconds
    [[nodiscard]] juce::String peakWords() const
    {
        const float decibels = juce::Decibels::gainToDecibels (loudest);
        return (loudest > 1.0f ? "+" : "") + juce::String (decibels, 1);
    }
    void setLoudest (float gain)
    {
        loudest = gain;
        setDescription (gain > 0 ? "Peak " + peakWords() + " dB" : juce::String());
        repaint (meters);
        repaint (peakText);
    }
    [[nodiscard]] juce::Rectangle<int> volumeText() const { return { 0, getHeight() - 30, getWidth(), 14 }; }
    [[nodiscard]] const MixerTrack* track() const { return panel.session.project().findMixerTrack (id); }
    void flip (const char* what, bool MixerTrack::* member)
    {
        panel.session.store.edit (what, [&] (Project& p) { if (auto* t = p.editMixerTrack (id)) t->*member = ! (t->*member); });
    }
    void rename()
    {
        askForText ("Rename mixer track", utf8 (track()->name), [&s = panel.session, target = id] (const juce::String& text)
        {
            s.store.edit ("Rename mixer track", [&] (Project& p) { if (auto* t = p.editMixerTrack (target)) t->name = text.toStdString(); });
        });
    }
    void showMenu()
    {
        auto& s = panel.session;
        const auto target = id;
        juce::PopupMenu m;
        m.addSectionHeader (utf8 (track()->name));
        m.addItem ("Rename...", [safe = juce::Component::SafePointer<Strip> (this)] { if (safe != nullptr) safe->rename(); });
        m.addItem ("Mute", true, track()->mute, [safe = juce::Component::SafePointer<Strip> (this)] { if (safe != nullptr) safe->flip ("Mute", &MixerTrack::mute); });
        if (id != kMasterId)
        {
            m.addItem ("Solo", true, track()->solo, [safe = juce::Component::SafePointer<Strip> (this)] { if (safe != nullptr) safe->flip ("Solo", &MixerTrack::solo); });
            m.addSubMenu ("Colour", colourMenu (track()->colour, [&s, target] (int c) { s.store.edit ("Mixer track colour", [&] (Project& p) { if (auto* t = p.editMixerTrack (target)) t->colour = c; }); }));
            m.addSubMenu ("Output", mixerTrackMenu (s.project(), track()->output, [&] (Id to) { return canRoute (s.project(), target, to); },
                                                    [&s, target] (Id to) { s.store.edit ("Mixer output", [&] (Project& p) { setOutput (p, target, to); }); }));
            if (const auto* c = s.project().findChannel (s.channel()))
                m.addItem ("Send " + utf8 (c->name) + " here", c->mixerTrack != id, false, [&s, target, channel = c->id]
                {
                    s.store.edit ("Channel route", [&] (Project& p) { if (auto* x = p.editChannel (channel)) x->mixerTrack = target; });
                });
        }
        m.addSeparator();
        m.addItem ("Save effect chain...", [&p = panel, target] { p.saveChain (target); });
        m.addItem ("Load effect chain...", [&p = panel, target] { p.loadChain (target); });
        if (id != kMasterId)
        {
            m.addSeparator();
            m.addItem ("Duplicate", [&s, target] { Id made = 0; s.settlePlugins(); s.store.edit ("Duplicate mixer track", [&] (Project& p) { made = cloneMixerTrack (p, target); }); s.selectMixerTrack (made); });
            m.addItem ("Move left", number > 1, false, [&s, target, n = number] { s.store.edit ("Move mixer track", [&] (Project& p) { moveMixerTrack (p, target, n - 1); }); });
            m.addItem ("Move right", number + 1 < static_cast<int> (s.project().mixer.size()), false, [&s, target, n = number] { s.store.edit ("Move mixer track", [&] (Project& p) { moveMixerTrack (p, target, n + 1); }); });
            m.addItem ("Delete", [&s, target] { s.store.edit ("Delete mixer track", [&] (Project& p) { removeMixerTrack (p, target); }); });
        }
        m.showMenuAsync (juce::PopupMenu::Options().withMousePosition());
    }

    MixerPanel& panel;
    int number = 0;
    Fader fader;
    Knob pan;
    Led light;
    juce::Rectangle<int> meters, nameArea, peakText;
    std::array<float, 2> level {}, held {};
    std::array<int, 2> holding {};
    float loudest = 0;                                      // since the last click on it
    double shownVolume = -1;
};

// ---- Effect slots ----------------------------------------------------------------

class MixerPanel::SlotList final : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit SlotList (MixerPanel& p) : panel (p)
    {
        setTitle ("Effect slots");
        setTooltip ("Click an empty slot to add an effect. Drag to reorder, right-click for more.");
        setWantsKeyboardFocus (true);
    }
    [[nodiscard]] int rowSize() const { return juce::jlimit (12, rowHeight, getHeight() / (kEffectSlots + 1)); }

    void paint (juce::Graphics& g) override
    {
        const auto& t = Theme::get();
        const auto& track = panel.track();
        const int h = rowSize();
        for (int i = 0; i <= kEffectSlots; ++i)
        {
            const juce::Rectangle<int> r (0, i * h, getWidth(), h - 1);
            const bool chosen = i == panel.row, target = dragging && i == dropRow && dropRow != dragRow;
            const auto* s = i > 0 ? &track.slots[static_cast<std::size_t> (i - 1)] : nullptr;
            const bool used = s != nullptr && s->type != EffectType::none;
            g.setColour (chosen ? t.raised.interpolatedWith (t.accent, 0.1f) : used ? t.raised : t.panel.interpolatedWith (t.raised, 0.45f));
            g.fillRect (r);
            if (chosen || target) { g.setColour ((target ? t.second : t.accent).withAlpha (0.18f)); g.drawRect (r.reduced (1), 2); g.setColour (target ? t.second : t.accent); g.drawRect (r); }
            auto text = r.reduced (4, 0);
            if (i == 0) drawIcon (g, Icon::mixer, text.removeFromLeft (20).withSizeKeepingCentre (10, 10), t.accent);
            else drawText (g, juce::String (i), text.removeFromLeft (20), used ? t.second : t.dim.withAlpha (0.45f));
            if (i == 0)
            {
                drawText (g, "Routing", text, chosen ? t.text : t.dim);
                if (track.id != kMasterId)
                {
                    const auto& p = panel.session.project();
                    drawText (g, "> " + utf8 (p.findMixerTrack (track.output)->name).substring (0, 12) + (track.sends.empty() ? juce::String() : " +" + juce::String (track.sends.size())),
                              text.withTrimmedLeft (8 * kCellW), t.dim, juce::Justification::centredRight);
                }
                continue;
            }
            if (! used) { drawText (g, isMouseOver() && i == hoverRow ? "+ add effect" : "", text, t.dim); continue; }
            drawLamp (g, lightArea (i).withSizeKeepingCentre (8, 8).toFloat(), ! s->bypass, t.second);
            const auto knob = mixArea (i).withSizeKeepingCentre (h - 4, h - 4).toFloat();
            const float radius = knob.getWidth() / 2 - 1;
            for (auto [to, colour] : { std::pair { 1.0f, t.line.interpolatedWith (t.dim, 0.25f) }, { s->mix, s->bypass ? t.dim : t.accent } })
            {
                juce::Path arc;
                arc.addCentredArc (knob.getCentreX(), knob.getCentreY(), radius, radius, 0, -2.4f, -2.4f + 4.8f * to, true);
                g.setColour (colour);
                g.strokePath (arc, juce::PathStrokeType (2.0f));
            }
            const auto centre = knob.getCentre();
            g.setColour (t.text);
            g.drawLine ({ centre, centre.getPointOnCircumference (radius - 1.5f, -2.4f + 4.8f * s->mix) }, 1.3f);
            const bool missing = s->type == EffectType::plugin && panel.session.plugins.instance (s->id) == nullptr;
            drawText (g, (missing ? "! " : "") + effectName (*s), text.withRight (mixArea (i).getX()), missing ? t.warn : s->bypass ? t.dim : t.text);
        }
        if (hasKeyboardFocus (false)) { g.setColour (t.dim); g.drawRect (getLocalBounds().withHeight (h * (kEffectSlots + 1))); }
    }

    /** The light that turns an effect on or off, and the knob that mixes it in. */
    [[nodiscard]] juce::Rectangle<int> lightArea (int r) const { return { getWidth() - 20, r * rowSize(), 20, rowSize() - 1 }; }
    [[nodiscard]] juce::Rectangle<int> mixArea (int r) const { return lightArea (r).translated (-24, 0).withWidth (24); }

    void mouseMove (const juce::MouseEvent& e) override { if (const int r = rowAt (e.y); r != hoverRow) { hoverRow = r; repaint(); } }
    void mouseExit (const juce::MouseEvent&) override { hoverRow = -1; repaint(); }
    void mouseDown (const juce::MouseEvent& e) override
    {
        dragRow = rowAt (e.y);
        dragging = false;
        if (dragRow == 0) { panel.selectRow (0); return; }
        const auto& s = slot (dragRow);
        if (s.type == EffectType::none) { panel.selectRow (dragRow); panel.showEffectMenu (dragRow - 1); return; }
        if (e.mods.isPopupMenu()) { panel.selectRow (dragRow); showMenu (dragRow - 1); return; }
        if (lightArea (dragRow).contains (e.getPosition())) { bypass (dragRow - 1); dragRow = 0; return; }
        panel.selectRow (dragRow);
        if (! mixArea (dragRow).contains (e.getPosition())) return;
        mixing = slot (dragRow).id;
        mixFrom = slot (dragRow).mix;
        dragRow = 0;
        panel.session.store.beginGesture ("Effect mix");
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (mixing != 0)
        {
            const float mix = juce::jlimit (0.0f, 1.0f, mixFrom - static_cast<float> (e.getDistanceFromDragStartY()) / (e.mods.isShiftDown() ? 800.0f : 120.0f));
            panel.session.store.edit ("Effect mix", [&, id = panel.track().id] (Project& p) { if (auto* s = slotById (p, id, mixing)) s->mix = mix; });
            panel.session.setStatus ("effect mix  " + formatPercent (mix));
            return;
        }
        if (dragRow < 1 || slot (dragRow).type == EffectType::none || ! e.mouseWasDraggedSinceMouseDown()) return;
        dragging = true;
        dropRow = std::max (1, rowAt (e.y));
        repaint();
    }
    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        const int at = rowAt (e.y);
        if (at > 0 && e.x < mixArea (at).getX() && slot (at).type != EffectType::none && slot (at).type != EffectType::plugin && panel.onOpenEffect) { panel.onOpenEffect (panel.track().id, slot (at).id); return; }
        if (const int r = at; r > 0 && e.x < mixArea (r).getX() && slot (r).type == EffectType::plugin && panel.session.openPluginWindow) panel.session.openPluginWindow (slot (r).id);
    }
    void mouseUp (const juce::MouseEvent&) override
    {
        if (std::exchange (mixing, 0) != 0) { panel.session.store.endGesture(); return; }
        if (dragging && dropRow != dragRow) move (dragRow - 1, dropRow - 1);
        dragging = false;
        repaint();
    }
    bool keyPressed (const juce::KeyPress& k) override
    {
        const int at = panel.row;
        if (k == juce::KeyPress::upKey) panel.selectRow (std::max (0, at - 1));
        else if (k == juce::KeyPress::downKey) panel.selectRow (std::min (kEffectSlots, at + 1));
        else if (at > 0 && k == juce::KeyPress::returnKey) { if (slot (at).type == EffectType::none) panel.showEffectMenu (at - 1); else bypass (at - 1); }
        else if (at > 0 && (k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey)) clear (at - 1);
        else return false;
        return true;
    }
    void focusGained (FocusChangeType) override { repaint(); }
    void focusLost (FocusChangeType) override { repaint(); }

private:
    [[nodiscard]] int rowAt (int y) const { return juce::jlimit (0, kEffectSlots, y / rowSize()); }
    [[nodiscard]] const EffectSlot& slot (int r) const { return panel.track().slots[static_cast<std::size_t> (r - 1)]; }
    void bypass (int i)
    {
        panel.session.store.edit ("Bypass effect", [&, id = panel.track().id] (Project& p) { auto& s = p.editMixerTrack (id)->slots[static_cast<std::size_t> (i)]; s.bypass = ! s.bypass; });
    }
    void clear (int i) { panel.session.store.edit ("Remove effect", [&, id = panel.track().id] (Project& p) { setEffect (p, id, i, EffectType::none); }); }
    void move (int from, int to)
    {
        panel.row = to + 1;
        panel.session.store.edit ("Move effect", [&, id = panel.track().id] (Project& p) { moveEffect (p, id, from, to); });
    }
    void showMenu (int i)
    {
        juce::PopupMenu m;
        const auto safe = juce::Component::SafePointer<SlotList> (this);
        const auto run = [safe] (auto action) { return [safe, action] { if (safe != nullptr) action (*safe); }; };
        const bool off = slot (i + 1).bypass;
        m.addSectionHeader (effectName (slot (i + 1)));
        if (panel.session.plugins.instance (slot (i + 1).id) != nullptr)
            m.addItem ("Open plugin window", run ([i] (SlotList& s) { if (s.panel.session.openPluginWindow) s.panel.session.openPluginWindow (s.slot (i + 1).id); }));
        if (slot (i + 1).type != EffectType::plugin && panel.onOpenEffect)
            m.addItem ("Open its window", run ([i] (SlotList& s) { s.panel.onOpenEffect (s.panel.track().id, s.slot (i + 1).id); }));
        if (slot (i + 1).type == EffectType::equalizer)
            m.addItem ("Reset equalizer", run ([i] (SlotList& s) { resetEqualizer (s.panel.session, s.panel.track().id, s.slot (i + 1).id); }));
        m.addItem (off ? "Turn on" : "Bypass", run ([i] (SlotList& s) { s.bypass (i); }));
        m.addItem ("Replace...", run ([i] (SlotList& s) { s.panel.showEffectMenu (i); }));
        m.addItem ("Move up", i > 0, false, run ([i] (SlotList& s) { s.move (i, i - 1); }));
        m.addItem ("Move down", i + 1 < kEffectSlots, false, run ([i] (SlotList& s) { s.move (i, i + 1); }));
        m.addItem ("Remove", run ([i] (SlotList& s) { s.clear (i); }));
        m.showMenuAsync (juce::PopupMenu::Options().withMousePosition());
    }

    MixerPanel& panel;
    int dragRow = 0, dropRow = 0, hoverRow = -1;
    bool dragging = false;
    Id mixing = 0;
    float mixFrom = 0;
};

// ---- Editor -------------------------------------------------------------------------

/** Parameters of the selected effect, or the track's routing. */
class MixerPanel::Editor final : public juce::Component
{
public:
    explicit Editor (MixerPanel& p) : panel (p), curve (p.session, false)
    {
        setTitle ("Effect settings");
        curve.onChoose = [this] { refresh(); };             // its sliders are shown below
        addChildComponent (curve);
    }

    void refresh()
    {
        const auto wanted = describeContents();
        if (wanted != contents) { contents = wanted; build(); layout (getWidth()); }
        for (auto& u : updaters) u();
        repaint();
    }

    void layout (int width)
    {
        const int columns = headHeight == 0 && routing ? 1 : std::max (1, width / 264), columnWidth = width / columns;
        const int rows = (static_cast<int> (order.size()) + columns - 1) / columns;
        setSize (width, hint.isNotEmpty() ? 7 * lineHeight : headHeight + std::max (1, rows) * lineHeight);
        curve.setBounds (0, 0, width - 2, headHeight - 6);
        for (int i = 0; i < static_cast<int> (order.size()); ++i)
            order[static_cast<std::size_t> (i)]->setBounds ((i / rows) * columnWidth, headHeight + (i % rows) * lineHeight, columnWidth - 2 * kCellW, lineHeight);
    }

    void paint (juce::Graphics& g) override
    {
        const auto& t = Theme::get();
        if (hint.isNotEmpty()) { g.setColour (t.dim); g.setFont (monoFont()); g.drawMultiLineText (hint, 0, 15, getWidth()); return; }
        if (! showsReduction) return;
        const juce::Rectangle<int> bar (13 * kCellW, 6, getWidth() - 23 * kCellW, 8);
        drawText (g, "Reduction", { 0, 0, 13 * kCellW, 20 }, t.dim);
        const int columns = bar.getWidth() / kCharW;
        const float reach = juce::jlimit (0.0f, 1.0f, reduction / 24.0f) * static_cast<float> (columns);
        drawLight (g, bar.getPosition(), columns, 1, [&] (int x, int) { return static_cast<float> (x) < reach ? 0.5f : 0.06f; }, t.warn);
        drawText (g, "-" + juce::String (reduction, 1) + "dB", { bar.getRight(), 0, 8 * kCellW, 20 }, t.text, juce::Justification::centredRight);
    }

    void tick()
    {
        if (! showsReduction) return;
        const float now = panel.session.gainReduction (slotId), next = std::max (now, reduction * 0.85f);
        if (std::abs (next - reduction) > 0.04f) { reduction = next; repaint (0, 0, getWidth(), 20); }
    }

private:
    class SendRow;
    static constexpr int lineHeight = 22;

    /** Changes whenever the controls themselves have to be rebuilt. */
    [[nodiscard]] std::vector<Id> describeContents() const
    {
        const auto& t = panel.track();
        if (panel.row == 0)
        {
            std::vector<Id> list { 1, t.id };
            for (auto& s : t.sends) list.push_back (s.target);
            return list;
        }
        const auto& s = t.slots[static_cast<std::size_t> (panel.row - 1)];
        return { 2, t.id, s.id, static_cast<Id> (s.type), panel.session.plugins.instance (s.id) != nullptr, static_cast<Id> (s.type == EffectType::equalizer ? curve.chosen : 0) };
    }

    void build();
    void buildRouting();
    void own (std::unique_ptr<juce::Component> c) { addAndMakeVisible (*c); order.push_back (c.get()); owned.push_back (std::move (c)); }
    void addSlider (const ParamInfo& info, const juce::String& editName, std::function<float (const EffectSlot&)> read, std::function<void (EffectSlot&, float)> write);
    void addToggle (const char* caption, const char* name, bool MixerTrack::* member);
    CharButton& addButton (const juce::String& caption, std::function<juce::String()> text, std::function<juce::PopupMenu()> menu);
    [[nodiscard]] const EffectSlot* slot() const
    {
        if (const auto* t = panel.session.project().findMixerTrack (trackId))
            for (auto& s : t->slots) if (s.id == slotId && s.type != EffectType::none) return &s;
        return nullptr;
    }

    MixerPanel& panel;
    std::vector<Id> contents;
    std::vector<std::unique_ptr<juce::Component>> owned;
    std::vector<juce::Component*> order;
    std::vector<std::function<void()>> updaters;
    EqualizerCurve curve;
    juce::String hint;
    Id trackId = 0, slotId = 0;
    int headHeight = 0;
    bool showsReduction = false, routing = false;
    float reduction = 0;
};

/** One send: level, pre or post fader, remove. */
class MixerPanel::Editor::SendRow final : public juce::Component
{
public:
    SendRow (Session& s, Id from, Id to)
        : level ("> " + utf8 (s.project().findMixerTrack (to)->name).substring (0, 10), 0.0, kMaxFader, 0.5, formatDb),
          pre ("PRE", "Send before the fader"), remove ("X", "Remove send")
    {
        const auto find = [from, to] (const Project& p) -> const Send*
        {
            if (const auto* t = p.findMixerTrack (from)) for (auto& x : t->sends) if (x.target == to) return &x;
            return nullptr;
        };
        const auto change = [from, to] (Project& p, const std::function<void (Send&)>& f) { if (auto* t = p.editMixerTrack (from)) for (auto& x : t->sends) if (x.target == to) f (x); };
        level.setSkewFactor (0.5);
        level.bind (s, "Send level", [&s, find] { const auto* x = find (s.project()); return x != nullptr ? static_cast<double> (x->level) : 0.0; },
                    [change] (Project& p, double v) { change (p, [v] (Send& x) { x.level = static_cast<float> (v); }); });
        level.setTarget (s, { from, "send:" + std::to_string (to) });
        pre.onClick = [&s, change] { s.store.edit ("Pre-fader send", [&] (Project& p) { change (p, [] (Send& x) { x.preFader = ! x.preFader; }); }); };
        // The row goes away with the send, so let this click finish first.
        remove.onClick = [&s, from, to] { juce::MessageManager::callAsync ([&s, weak = juce::WeakReference<Session> (&s), from, to]
            { if (weak != nullptr) s.store.edit ("Remove send", [&] (Project& p) { removeSend (p, from, to); }); }); };
        refresh = [this, &s, find] { level.refresh(); if (const auto* x = find (s.project())) pre.setToggleState (x->preFader, juce::dontSendNotification); };
        for (auto* c : std::initializer_list<juce::Component*> { &level, &pre, &remove }) addAndMakeVisible (c);
    }
    void resized() override
    {
        auto r = getLocalBounds();
        remove.setBounds (r.removeFromRight (remove.idealWidth()));
        pre.setBounds (r.removeFromRight (pre.idealWidth()));
        level.setBounds (r.withTrimmedRight (kCellW));
    }
    std::function<void()> refresh;

private:
    LineSlider level;
    CharButton pre, remove;
};

void MixerPanel::Editor::addSlider (const ParamInfo& info, const juce::String& editName, std::function<float (const EffectSlot&)> read, std::function<void (EffectSlot&, float)> write)
{
    auto s = std::make_unique<LineSlider> (info.label, info.low, info.high, info.initial, [info] (double v) { return formatValue (info, v); });
    if (! info.isLinear()) s->setSkewFactorFromMidPoint (info.middle);
    auto* raw = s.get();
    s->bind (panel.session, editName, [this, read, low = info.low] { const auto* x = slot(); return static_cast<double> (x != nullptr ? read (*x) : low); },
             [write, track = trackId, id = slotId] (Project& p, double v) { if (auto* x = slotById (p, track, id)) write (*x, static_cast<float> (v)); });
    s->setTarget (panel.session, { slotId, info.key });
    updaters.push_back ([raw] { raw->refresh(); });
    own (std::move (s));
}

CharButton& MixerPanel::Editor::addButton (const juce::String& caption, std::function<juce::String()> text, std::function<juce::PopupMenu()> menu)
{
    auto b = std::make_unique<CharButton> ("", caption);
    auto* raw = b.get();
    b->setCaption (caption);
    b->onClick = [raw, menu] { menu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (*raw)); };
    updaters.push_back ([raw, text] { raw->setText (text()); });
    own (std::move (b));
    return *raw;
}

void MixerPanel::Editor::addToggle (const char* caption, const char* name, bool MixerTrack::* member)
{
    auto b = std::make_unique<CharButton> ("INVERT", name);
    auto* raw = b.get();
    auto& s = panel.session;
    const auto id = trackId;
    b->setCaption (caption);
    b->onClick = [&s, id, member, name] { s.store.edit (name, [&] (Project& p) { if (auto* t = p.editMixerTrack (id)) t->*member = ! (t->*member); }); };
    updaters.push_back ([raw, &s, id, member] { if (const auto* t = s.project().findMixerTrack (id)) raw->setToggleState (t->*member, juce::dontSendNotification); });
    own (std::move (b));
}

void MixerPanel::Editor::build()
{
    updaters.clear();
    order.clear();
    owned.clear();
    curve.setVisible (false);
    hint.clear();
    headHeight = 0;
    showsReduction = routing = false;
    reduction = 0;
    trackId = panel.track().id;
    slotId = 0;
    if (panel.row == 0) { buildRouting(); return; }

    const auto& s = panel.track().slots[static_cast<std::size_t> (panel.row - 1)];
    slotId = s.id;
    if (s.type == EffectType::none) { hint = "Empty slot. Click it to add an effect."; return; }
    const auto plugin = panel.session.plugins.instance (s.id);
    if (s.type == EffectType::plugin && plugin == nullptr) { hint = panel.session.plugins.problem (s.id) + "\nIts settings are kept, and the sound passes unchanged."; return; }
    const auto& info = effectInfo (s.type);
    showsReduction = s.type == EffectType::compressor || s.type == EffectType::limiter;
    if (showsReduction) headHeight = 24;
    if (s.type == EffectType::equalizer)
    {
        headHeight = 196;
        curve.setEffect (trackId, slotId);
        curve.setVisible (true);
        updaters.push_back ([this] { curve.repaint(); });
        const auto& band = kEqBands[static_cast<std::size_t> (curve.chosen)];
        for (int i : { band.hz, band.gain, band.q, static_cast<int> (eq::lowCut), static_cast<int> (eq::highCut), static_cast<int> (eq::output) })
        {
            if (i < 0) continue;
            const auto k = static_cast<std::size_t> (i);
            addSlider (info.params[k], juce::String ("Equalizer ") + juce::String (info.params[k].label).toLowerCase(), [k] (const EffectSlot& x) { return x.values[k]; }, [k] (EffectSlot& x, float v) { x.values[k] = v; });
        }
    }
    addSlider ({ "mix", "Mix", Unit::percent, 0, 1, info.mix }, "Effect mix", [] (const EffectSlot& x) { return x.mix; }, [] (EffectSlot& x, float v) { x.mix = v; });
    if (s.type == EffectType::equalizer)
    {
        auto reset = std::make_unique<CharButton> ("RESET", "Make every band flat", [this] { resetEqualizer (panel.session, trackId, slotId); });
        reset->setCaption ("Back to flat");
        own (std::move (reset));
        if (! panel.onOpenEffect) return;
        auto open = std::make_unique<CharButton> ("OPEN", "Open the equalizer's window", [this] { panel.onOpenEffect (trackId, slotId); });
        open->setCaption ("All seven bands");
        own (std::move (open));
        return;
    }
    // Here only the main settings; the effect's window has them all.
    if (s.type != EffectType::plugin && panel.onOpenEffect)
    {
        auto open = std::make_unique<CharButton> ("OPEN", "Open the effect's window", [this] { panel.onOpenEffect (trackId, slotId); });
        open->setCaption ("All settings");
        own (std::move (open));
    }
    const std::size_t shown = s.type == EffectType::rack ? 0 : std::min<std::size_t> (6, info.params.size());
    for (std::size_t i = 0; i < shown; ++i)
    {
        const auto& p = info.params[i];
        const auto name = juce::String (info.name) + " " + juce::String (p.label).toLowerCase();
        if (p.unit != Unit::choice) { addSlider (p, name, [i] (const EffectSlot& x) { return x.values[i]; }, [i] (EffectSlot& x, float v) { x.values[i] = v; }); continue; }
        addButton (p.label, [this, &p, i] { const auto* x = slot(); return x != nullptr ? formatValue (p, x->values[i]) : juce::String(); }, [this, &p, i, name]
        {
            juce::PopupMenu m;
            const auto* x = slot();
            for (int k = 0; k < static_cast<int> (p.choices.size()); ++k)
                m.addItem (p.choices[static_cast<std::size_t> (k)], true, x != nullptr && juce::roundToInt (x->values[i]) == k, [&owner = panel.session, track = trackId, id = slotId, i, k, name]
                {
                    owner.store.edit (name.toStdString(), [&] (Project& project) { if (auto* y = slotById (project, track, id)) y->values[i] = static_cast<float> (k); });
                });
            return m;
        });
    }
    if (plugin != nullptr)
    {
        auto open = std::make_unique<CharButton> ("OPEN", "Open plugin window", [&owner = panel.session, id = s.id] { if (owner.openPluginWindow) owner.openPluginWindow (id); });
        open->setCaption (effectName (s));
        own (std::move (open));
    }
    if (s.type == EffectType::compressor || (plugin != nullptr && plugin->hasSidechain()))
        addButton ("Listen to", [this]
        {
            const auto* x = slot();
            const auto* key = x != nullptr && x->sidechain != 0 ? panel.session.project().findMixerTrack (x->sidechain) : nullptr;
            return key != nullptr ? utf8 (key->name) : juce::String (x != nullptr && x->type == EffectType::plugin ? "nothing" : "this track");
        }, [this]
        {
            auto& owner = panel.session;
            const int index = panel.row - 1;
            const auto* x = slot();
            const auto choose = [&owner, track = trackId, index] (Id key) { owner.store.edit ("Sidechain", [&] (Project& p) { setSidechain (p, track, index, key); }); };
            juce::PopupMenu m;
            m.addItem (x != nullptr && x->type == EffectType::plugin ? "Nothing" : "This track", true, x != nullptr && x->sidechain == 0, [choose] { choose (0); });
            m.addSeparator();
            for (auto& t : owner.project().mixer)
                if (t->id != kMasterId && t->id != trackId)
                    m.addItem (utf8 (t->name), canRoute (owner.project(), t->id, trackId), x != nullptr && x->sidechain == t->id, [choose, id = t->id] { choose (id); });
            return m;
        });
}

void MixerPanel::Editor::buildRouting()
{
    routing = true;
    auto& owner = panel.session;
    const auto id = trackId;
    const auto& t = panel.track();
    if (id != kMasterId)
        addButton ("Output", [&owner, id] { const auto* x = owner.project().findMixerTrack (id); return x != nullptr ? utf8 (owner.project().findMixerTrack (x->output)->name) : juce::String(); }, [&owner, id]
        {
            return mixerTrackMenu (owner.project(), owner.project().findMixerTrack (id)->output, [&] (Id to) { return canRoute (owner.project(), id, to); },
                                   [&owner, id] (Id to) { owner.store.edit ("Mixer output", [&] (Project& p) { setOutput (p, id, to); }); });
        });
    auto width = std::make_unique<LineSlider> ("Width", 0.0, 2.0, 1.0, formatPercent);
    auto* raw = width.get();
    width->bind (owner, "Stereo width", [&owner, id] { const auto* x = owner.project().findMixerTrack (id); return x != nullptr ? static_cast<double> (x->width) : 1.0; },
                 [id] (Project& p, double v) { if (auto* x = p.editMixerTrack (id)) x->width = static_cast<float> (v); });
    width->setTarget (owner, { id, "width" });
    updaters.push_back ([raw] { raw->refresh(); });
    own (std::move (width));
    addToggle ("Left phase", "Invert left", &MixerTrack::invertLeft);
    addToggle ("Right phase", "Invert right", &MixerTrack::invertRight);
    if (id == kMasterId) return;
    for (auto& s : t.sends)
    {
        auto line = std::make_unique<SendRow> (owner, id, s.target);
        updaters.push_back ([l = line.get()] { l->refresh(); });
        own (std::move (line));
    }
    addButton ("Send to", [] { return juce::String ("+SEND"); }, [&owner, id]
    {
        const auto& p = owner.project();
        const auto* from = p.findMixerTrack (id);
        juce::PopupMenu m = mixerTrackMenu (p, 0xffffffffu, [&] (Id to)
        {
            return canRoute (p, id, to) && from->output != to && std::none_of (from->sends.begin(), from->sends.end(), [=] (auto& s) { return s.target == to; });
        }, [&owner, id] (Id to) { owner.store.edit ("Add send", [&] (Project& x) { addSend (x, id, to); }); });
        m.addSeparator();
        m.addItem ("New track", [&owner, id] { owner.store.edit ("Add send", [&] (Project& x) { const auto made = addMixerTrack (x); addSend (x, id, made); }); });
        return m;
    });
}

// ---- Panel ------------------------------------------------------------------------------

MixerPanel::MixerPanel (Session& s)
    : Panel ("Mixer", Icon::mixer), session (s), slots (std::make_unique<SlotList> (*this)), editor (std::make_unique<Editor> (*this)),
      addButton (Icon::plus, "Add mixer track", [this] { addTrack(); })
{
    minimumWidth = 520;
    minimumHeight = 300;
    master = std::make_unique<Strip> (*this, kMasterId);
    for (auto* c : std::initializer_list<juce::Component*> { master.get(), &stripView, slots.get(), &editorView, &addButton }) addAndMakeVisible (c);
    stripView.setViewedComponent (&stripArea, false);
    stripView.setScrollBarsShown (false, true);
    stripView.setScrollBarThickness (10);
    editorView.setViewedComponent (editor.get(), false);
    editorView.setScrollBarsShown (true, false);
    editorView.setScrollBarThickness (10);
    session.addListener (this);
    refresh();
    startTimerHz (30);
}
MixerPanel::~MixerPanel() { session.removeListener (this); }

const MixerTrack& MixerPanel::track() const
{
    const auto* t = session.project().findMixerTrack (session.mixerTrack());
    return t != nullptr ? *t : session.project().master();
}

void MixerPanel::selectRow (int r)
{
    row = r;
    refresh();
}

void MixerPanel::visibilityChanged() { if (isVisible()) refresh(); }

void MixerPanel::refresh()
{
    const auto& mixer = session.project().mixer;
    const bool same = strips.size() + 1 == mixer.size() && std::equal (strips.begin(), strips.end(), mixer.begin() + 1, [] (auto& s, auto& t) { return s->id == t->id; });
    if (! same)
    {
        strips.clear();
        for (std::size_t i = 1; i < mixer.size(); ++i)
        {
            strips.push_back (std::make_unique<Strip> (*this, mixer[i]->id));
            stripArea.addAndMakeVisible (*strips.back());
        }
        layoutStrips();
    }
    if (! isVisible()) return;                       // caught up in visibilityChanged
    master->refresh (0);
    int number = 0;
    for (auto& s : strips) s->refresh (++number);
    slots->repaint();
    editor->refresh();
    repaint();
}

void MixerPanel::layoutStrips()
{
    const int wanted = static_cast<int> (strips.size()) * stripWidth;
    stripArea.setSize (wanted, stripView.getHeight() - (wanted > stripView.getWidth() ? stripView.getScrollBarThickness() : 0));
    int x = 0;
    for (auto& s : strips) { s->setBounds (x, 0, stripWidth, stripArea.getHeight()); x += stripWidth; }
}

void MixerPanel::resized()
{
    auto bar = titleArea();
    addButton.setBounds (bar.removeFromRight (26));
    auto r = content();
    auto side = r.removeFromRight (juce::jlimit (230, 330, r.getWidth() * 3 / 10));
    r.removeFromRight (12);
    slots->setBounds (side.removeFromTop (std::min (rowHeight * (kEffectSlots + 1), std::max (12 * (kEffectSlots + 1), side.getHeight() * 11 / 20))));
    editorView.setBounds (side.withTrimmedTop (8));
    master->setBounds (r.removeFromLeft (masterWidth));
    r.removeFromLeft (6);
    stripView.setBounds (r);
    layoutStrips();
    editor->layout (side.getWidth() - 12);
}

void MixerPanel::paint (juce::Graphics& g)
{
    Panel::paint (g);
    const auto area = editorView.getBounds();
    g.setColour (Theme::get().line);
    g.fillRect (area.getX(), area.getY() - 5, area.getWidth(), 1);
    g.fillRect (area.getX() - 7, slots->getY(), 1, area.getBottom() - slots->getY());
}

bool MixerPanel::isInterestedInDragSource (const SourceDetails& d)
{
    const auto x = Dragged::from (d.description);
    const auto plugin = x.kind == Dragged::Kind::plugin ? x.plugin (session) : std::nullopt;
    return plugin && ! plugin->isInstrument;
}

/** A plugin dropped on a strip goes to that track, elsewhere to the selected one. */
void MixerPanel::itemDropped (const SourceDetails& d)
{
    const auto plugin = Dragged::from (d.description).plugin (session);
    if (! plugin) return;
    if (master->getBounds().contains (d.localPosition.toInt())) session.selectMixerTrack (kMasterId);
    for (auto& s : strips) if (getLocalArea (s.get(), s->getLocalBounds()).contains (d.localPosition.toInt()) && stripView.getBounds().contains (d.localPosition.toInt())) { session.selectMixerTrack (s->id); break; }
    usePlugin (session, *plugin);
}

void MixerPanel::takeLevels()
{
    master->setLevel (session.takeTrackPeaks (kMasterId));
    for (auto& s : strips) s->setLevel (session.takeTrackPeaks (s->id));
}

void MixerPanel::timerCallback()
{
    if (! isShowing()) return;
    takeLevels();
    editor->tick();
}

void MixerPanel::addTrack()
{
    Id made = 0;
    session.store.edit ("Add mixer track", [&] (Project& p) { made = addMixerTrack (p); });
    session.selectMixerTrack (made);
    stripView.setViewPosition (stripArea.getWidth(), 0);
}

void MixerPanel::showEffectMenu (int index)
{
    juce::PopupMenu m;
    const auto now = track().slots[static_cast<std::size_t> (index)].type;
    for (int i = 1; i < kNumEffectTypes; ++i)
    {
        const auto type = static_cast<EffectType> (i);
        m.addItem (effectInfo (type).name, true, type == now, [this, id = track().id, index, type]
        {
            session.store.edit ("Add effect", [&] (Project& p) { setEffect (p, id, index, type); });
            if (const auto* t = session.project().findMixerTrack (id); t != nullptr && onOpenEffect) onOpenEffect (id, t->slots[static_cast<std::size_t> (index)].id);
        });
    }
    m.addSeparator();
    const auto plugins = pluginMenu (session, false, [&s = session, id = track().id, index] (const juce::PluginDescription& d) { s.addPluginEffect (id, index, d); });
    if (plugins.getNumItems() > 0) m.addSubMenu ("Plugin", plugins);
    m.addItem (plugins.getNumItems() > 0 ? "All plugins..." : "Find plugins...", [this] { if (onShowPlugins) onShowPlugins(); });
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (*slots).withMinimumWidth (160)
        .withTargetScreenArea (slots->localAreaToGlobal (juce::Rectangle<int> (0, (index + 1) * slots->rowSize(), slots->getWidth(), slots->rowSize()))));
}

void MixerPanel::saveChain (Id id)
{
    session.settlePlugins();
    const auto folder = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("Son Chains");
    chooser = std::make_unique<juce::FileChooser> ("Save effect chain", (folder.isDirectory() ? folder : folder.getParentDirectory())
        .getChildFile (juce::File::createLegalFileName (utf8 (track().name)) + ".sonchain"), "*.sonchain");
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting, [this, id] (const juce::FileChooser& c)
    {
        const auto* t = session.project().findMixerTrack (id);
        if (c.getResult() == juce::File() || t == nullptr) return;
        const auto file = c.getResult().withFileExtension ("sonchain");
        const auto r = projectFile::saveChain (*t, file);
        session.setStatus (r.wasOk() ? "saved " + file.getFullPathName() : r.getErrorMessage());
    });
}

void MixerPanel::loadChain (Id id)
{
    const auto folder = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("Son Chains");
    chooser = std::make_unique<juce::FileChooser> ("Load effect chain", folder.isDirectory() ? folder : folder.getParentDirectory(), "*.sonchain");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this, id] (const juce::FileChooser& c)
    {
        if (c.getResult() == juce::File()) return;
        std::array<EffectSlot, kEffectSlots> chain;
        const auto r = projectFile::loadChain (c.getResult(), chain);
        if (r.wasOk()) session.store.edit ("Load effect chain", [&] (Project& p) { setChain (p, id, chain); });
        session.setStatus (r.wasOk() ? "loaded " + c.getResult().getFileName() : r.getErrorMessage());
    });
}
} // namespace son
