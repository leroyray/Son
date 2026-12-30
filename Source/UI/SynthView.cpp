#include "SynthView.h"
#include "../Project/ProjectFile.h"
#include "EnvelopeGraph.h"

namespace son
{
namespace
{
juce::String utf8 (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }
const SynthParamInfo& infoOf (int param) { return synthTable()[static_cast<std::size_t> (param)]; }
juce::String nameOf (int param) { return utf8 (infoOf (param).group) + " " + juce::String (infoOf (param).info.label).toLowerCase(); }
juce::String nameOf (ModSource s, const SynthParams& p)
{
    const int macro = static_cast<int> (s) - static_cast<int> (ModSource::macro1);
    return macro >= 0 && macro < kSynthMacros ? utf8 (p.macroNames[static_cast<std::size_t> (macro)]) : juce::String (modSources()[static_cast<std::size_t> (s)].second);
}
void small (juce::Graphics& g, const juce::String& text, juce::Rectangle<int> r, juce::Colour c, juce::Justification j = juce::Justification::centredLeft, float size = 6.4f)
{
    g.setFont (monoFont (size));
    g.setColour (c);
    g.drawText (text, r, j, false);
}
const juce::String kDragPrefix = "modulator:";

/** The menu of controls that can be modulated or automated, a group each. */
juce::PopupMenu targetMenu (int current, const std::function<void (int)>& choose)
{
    juce::PopupMenu m, part;
    std::string group;
    const auto close = [&] { if (part.getNumItems() > 0) m.addSubMenu (utf8 (group), part); part.clear(); };
    for (int i = 0; i < static_cast<int> (synthTable().size()); ++i)
    {
        const auto& s = infoOf (i);
        if (! s.modulates() || (i >= syn::amounts && i < syn::fx) || (i >= syn::macros && i < syn::macros + kSynthMacros)) continue;
        if (s.group != group) { close(); group = s.group; }
        part.addItem (s.info.label, true, i == current, [choose, i] { choose (i); });
    }
    close();
    return m;
}
juce::PopupMenu sourceMenu (const SynthParams& p, ModSource current, const std::function<void (ModSource)>& choose)
{
    juce::PopupMenu m;
    for (int i = 0; i < kModSources; ++i) m.addItem (i == 0 ? juce::String ("none") : nameOf (static_cast<ModSource> (i), p), true, static_cast<int> (current) == i, [choose, i] { choose (static_cast<ModSource> (i)); });
    return m;
}
}

// ---- Controls that can be modulated -----------------------------------------------------------------

/** What knobs and number fields share: lines of the matrix that lead here, and a light while a modulator is held over it. */
struct SynthView::Modulated
{
    Modulated (SynthLink s, int p) : synth (s), param (p) {}
    virtual ~Modulated() = default;
    [[nodiscard]] std::vector<int> lines() const
    {
        std::vector<int> list;
        const auto& p = synth.params();
        for (int i = 0; i < kModSlots; ++i) if (p.matrix[static_cast<std::size_t> (i)].active() && p.matrix[static_cast<std::size_t> (i)].target == param) list.push_back (i);
        return list;
    }
    void addTo (juce::PopupMenu& m) const
    {
        if (! infoOf (param).modulates()) return;
        const auto& p = synth.params();
        m.addSubMenu ("Modulate by", sourceMenu (p, ModSource::none, [s = synth, param = param] (ModSource source) { if (source != ModSource::none) join (s, source, param); }));
        for (int i : lines())
            m.addItem ("Remove " + nameOf (p.matrix[static_cast<std::size_t> (i)].source, p) + " (" + formatPercent (p[syn::amounts + i]) + ")", [s = synth, i] { s.edit ("Remove modulation", [i] (SynthParams& x) { x.disconnect (i); }); });
    }
    static void join (const SynthLink& s, ModSource source, int param)
    {
        bool room = true;
        const auto& range = infoOf (param).info;
        s.edit ("Modulate " + nameOf (param), [&] (SynthParams& p) { room = p.connect (source, param, 0.25f, range.low < 0 && range.high > 0); });
        s.session.setStatus (room ? nameOf (source, s.params()) + " moves " + nameOf (param) + "; alt-drag the knob to set how far" : juce::String ("the matrix is full"));
    }
    const SynthLink synth;
    const int param;
    bool aimed = false;
};

namespace
{
/** A knob for one control. Modulation shows as an arc around it with a dot where it is now. Alt-drag sets how far the last modulator reaches. */
class SynthKnob final : public Knob, public SynthView::Modulated
{
public:
    SynthKnob (SynthLink s, int p, const juce::String& words)
        : Knob (nameOf (p), infoOf (p).info.low, infoOf (p).info.high, infoOf (p).info.initial, [p] (double v) { return formatValue (infoOf (p).info, v); }, words), Modulated (s, p)
    {
        const auto& i = infoOf (p).info;
        if (i.middle > 0) setSkewFactorFromMidPoint (i.middle);
        if (i.unit == Unit::octaves || i.unit == Unit::choice) setRange (i.low, i.high, 1);
        bind (s.session, nameOf (p), [s, p] { return static_cast<double> (s.params()[p]); }, [id = s.id, p] (Project& project, double v) { if (auto* c = project.editChannel (id)) c->synth[p] = static_cast<float> (v); });
        setTarget (s.session, { s.id, i.key });
    }
    void paint (juce::Graphics& g) override
    {
        Knob::paint (g);
        const auto& t = Theme::get();
        const auto& p = synth.params();
        const auto r = cap();
        const auto angle = [] (float share) { return (share * 2 - 1) * 2.4f; };
        const float from = static_cast<float> (valueToProportionOfLength (static_cast<double> (p[param])));
        const auto mine = lines();
        for (int i : mine)
        {
            const float reach = p[syn::amounts + i], start = p.matrix[static_cast<std::size_t> (i)].bipolar ? from - reach : from;
            juce::Path arc;
            arc.addCentredArc (r.getCentreX(), r.getCentreY(), r.getWidth() / 2 + 0.3f, r.getHeight() / 2 + 0.3f, 0, angle (juce::jlimit (0.0f, 1.0f, start)), angle (juce::jlimit (0.0f, 1.0f, from + reach)), true);
            g.setColour (t.second);
            g.strokePath (arc, juce::PathStrokeType (1.6f));
        }
        if (! mine.empty() && live >= 0) { g.setColour (t.text); g.fillEllipse (juce::Rectangle<float> (4.5f, 4.5f).withCentre (r.getCentre().getPointOnCircumference (r.getWidth() / 2 + 0.3f, angle (live)))); }
        if (aimed) { drawGlow (g, r.toNearestInt().reduced (4), t.second, 0.7f, 5); g.setColour (t.second); g.drawEllipse (r, 1.5f); }
    }
    void animate()
    {
        float next = -1;
        if (synth.sounding() && ! lines().empty()) next = static_cast<float> (valueToProportionOfLength (juce::jlimit (getMinimum(), getMaximum(), static_cast<double> (synth.now (param)))));
        if (std::abs (next - live) > 0.002f) { live = next; repaint(); }
    }
    void mouseDown (const juce::MouseEvent& e) override
    {
        const auto mine = lines();
        reaching = e.mods.isAltDown() && ! e.mods.isPopupMenu() && ! mine.empty() ? mine.back() : -1;
        if (reaching < 0) { Knob::mouseDown (e); return; }
        reachFrom = synth.params()[syn::amounts + reaching];
        synth.begin ("Modulation amount");
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (reaching < 0) { Knob::mouseDrag (e); return; }
        const float to = juce::jlimit (-1.0f, 1.0f, reachFrom - static_cast<float> (e.getDistanceFromDragStartY()) / 160.0f);
        synth.edit ("Modulation amount", [&] (SynthParams& p) { p[syn::amounts + reaching] = to; });
        synth.session.setStatus (nameOf (synth.params().matrix[static_cast<std::size_t> (reaching)].source, synth.params()) + " to " + nameOf (param) + "  " + formatPercent (to));
        repaint();
    }
    void mouseUp (const juce::MouseEvent& e) override { if (std::exchange (reaching, -1) < 0) Knob::mouseUp (e); else synth.end(); }

private:
    void fillMenu (juce::PopupMenu& m) override { addTo (m); }
    float live = -1, reachFrom = 0;
    int reaching = -1;
};

/** A number to drag up and down, with its name before or below it. */
class NumberField final : public BoundSlider, public SynthView::Modulated
{
public:
    NumberField (SynthLink s, int p, const juce::String& words) : BoundSlider (juce::Slider::RotaryVerticalDrag), Modulated (s, p), label (words)
    {
        const auto& i = infoOf (p).info;
        const bool whole = i.unit == Unit::octaves || i.unit == Unit::choice || (i.unit == Unit::semitones && p != syn::tune && p != syn::oscAt (0, syn::osc::coarse) && p != syn::oscAt (1, syn::osc::coarse) && p != syn::oscAt (2, syn::osc::coarse)) || i.unit == Unit::cents;
        setTitle (nameOf (p));
        setTooltip (nameOf (p));
        setRange (i.low, i.high, whole ? 1.0 : 0.0);
        setDoubleClickReturnValue (true, i.initial);
        setMouseDragSensitivity (juce::jlimit (100, 300, juce::roundToInt ((i.high - i.low) * (whole ? 6.0f : 2.0f))));
        setScrollWheelEnabled (false);
        setWantsKeyboardFocus (true);
        textFromValueFunction = [p, whole] (double v)
        {
            const auto& info = infoOf (p).info;
            return info.unit == Unit::choice ? formatValue (info, v) : juce::String (v, whole ? 0 : 1);
        };
        bind (s.session, nameOf (p), [s, p] { return static_cast<double> (s.params()[p]); }, [id = s.id, p] (Project& project, double v) { if (auto* c = project.editChannel (id)) c->synth[p] = static_cast<float> (v); });
        setTarget (s.session, { s.id, i.key });
    }
    void paint (juce::Graphics& g) override
    {
        const auto& t = Theme::get();
        auto r = getLocalBounds();
        const bool active = isMouseOverOrDragging() || hasKeyboardFocus (false);
        small (g, label, getHeight() > 30 ? r.removeFromBottom (13) : r.removeFromLeft (label.length() * 7 + 2), active ? t.text : t.dim, getHeight() > 30 ? juce::Justification::centred : juce::Justification::centredLeft);
        r = r.withSizeKeepingCentre (std::min (r.getWidth() - 2, 40), 17);
        g.setColour (t.background);
        g.fillRect (r);
        g.setColour (aimed || ! lines().empty() ? t.second : active ? t.accent : t.line);
        g.drawRect (r);
        small (g, getTextFromValue (getValue()), r, t.text, juce::Justification::centred, 6.8f);
    }

private:
    void fillMenu (juce::PopupMenu& m) override { addTo (m); }
    juce::String label;
};

/** The name of a modulator: a click shows it, dragging it onto a knob connects the two. */
class SourceTab final : public juce::Component, public juce::SettableTooltipClient
{
public:
    SourceTab (SynthLink s, ModSource m, std::function<void()> chosen = {}) : synth (s), source (m), choose (std::move (chosen))
    {
        setTitle (nameOf (m, s.params()));
        setTooltip ("Drag onto a knob to modulate it.");
        setMouseCursor (juce::MouseCursor::DraggingHandCursor);
    }
    std::function<bool()> isShown;
    std::function<void()> onDouble;
    void paint (juce::Graphics& g) override
    {
        const auto& t = Theme::get();
        const auto& p = synth.params();
        const bool on = isShown != nullptr && isShown();
        const auto r = getLocalBounds().reduced (1);
        g.setColour (on ? t.second : t.raised);
        g.fillRect (r);
        g.setColour (isMouseOver() ? t.second : t.line);
        g.drawRect (r);
        const auto uses = std::count_if (p.matrix.begin(), p.matrix.end(), [&] (auto& m) { return m.active() && (m.source == source || m.scaledBy == source); });
        const auto ink = on ? t.background : t.text;
        // There is little room for the longer names.
        const juce::String words = source == ModSource::wheel ? juce::String ("MOD W") : source == ModSource::bend ? juce::String ("PITCH W") : source == ModSource::alternate ? juce::String ("ALT") : source == ModSource::random ? juce::String ("RAND") : nameOf (source, p);
        small (g, words, r.withTrimmedRight (uses > 0 ? 10 : 0), ink, juce::Justification::centred, getWidth() < 48 ? 5.6f : 6.4f);
        if (uses > 0) small (g, juce::String (uses), r.withTrimmedLeft (r.getWidth() - 11), on ? t.background : t.second, juce::Justification::centred, 5.6f);
    }
    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }
    void mouseDown (const juce::MouseEvent&) override { if (choose != nullptr) choose(); }
    void mouseDoubleClick (const juce::MouseEvent&) override { if (onDouble != nullptr) onDouble(); }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        auto* container = juce::DragAndDropContainer::findParentDragContainerFor (this);
        if (container != nullptr && e.getDistanceFromDragStart() > 5 && ! container->isDragAndDropActive())
            container->startDragging (kDragPrefix + modSources()[static_cast<std::size_t> (source)].first, this);
    }

private:
    const SynthLink synth;
    const ModSource source;
    std::function<void()> choose;
};

/** A button with one of the sub oscillator's waves on it. */
class ShapeButton final : public juce::Button
{
public:
    ShapeButton (int s, const juce::String& name, std::function<void()> f) : juce::Button (name), shape (s) { setTitle (name); setTooltip (name); onClick = std::move (f); }
    void paintButton (juce::Graphics& g, bool over, bool) override
    {
        const auto& t = Theme::get();
        const auto r = getLocalBounds().toFloat().reduced (3, 6);
        juce::Path line;
        static const auto waves = subWaves();
        const int frames = waves->frames();
        for (int i = 0; i <= 24; ++i)
        {
            const float x = static_cast<float> (i) / 24;
            const float y = waves->at (static_cast<float> (shape) / static_cast<float> (frames - 1), std::min (x, 0.999f));
            const juce::Point<float> p (r.getX() + x * r.getWidth(), r.getCentreY() - juce::jlimit (-1.0f, 1.0f, y) * r.getHeight() / 2);
            i == 0 ? line.startNewSubPath (p) : line.lineTo (p);
        }
        g.setColour (getToggleState() ? t.accent : over ? t.text : t.dim);
        g.strokePath (line, juce::PathStrokeType (getToggleState() ? 1.8f : 1.1f));
    }

private:
    const int shape;
};
}

// ---- What every part has ---------------------------------------------------------------------------------

class SynthView::Part : public juce::Component
{
public:
    explicit Part (SynthLink s) : synth (s) {}
    virtual void refresh() { for (auto& u : updaters) u(); for (auto& c : children) c->refresh(); repaint(); }
    virtual void animate()
    {
        if (! isVisible()) return;
        for (auto* k : knobs) k->animate();
        for (auto& a : animators) a();
        for (auto& c : children) c->animate();
    }
    void paint (juce::Graphics& g) override
    {
        const auto& t = Theme::get();
        for (auto& [r, heading] : groups)
        {
            g.setColour (t.panel.interpolatedWith (t.raised, 0.5f));
            g.fillRect (r);
            g.setColour (t.line);
            g.drawRect (r);
            small (g, heading, r.reduced (24, 0).withHeight (24), t.text, juce::Justification::centredLeft, 7.2f);
        }
    }

protected:
    template <typename T> T& own (std::unique_ptr<T> c)
    {
        auto& ref = *c;
        addAndMakeVisible (ref);
        owned.push_back (std::move (c));
        return ref;
    }
    SynthKnob& knob (int param, const juce::String& words)
    {
        auto& k = own (std::make_unique<SynthKnob> (synth, param, words));
        knobs.push_back (&k);
        updaters.push_back ([&k] { k.refresh(); k.repaint(); });
        return k;
    }
    NumberField& number (int param, const juce::String& words)
    {
        auto& k = own (std::make_unique<NumberField> (synth, param, words));
        updaters.push_back ([&k] { k.refresh(); k.repaint(); });
        return k;
    }
    void flip (int param) { synth.edit (nameOf (param), [param] (SynthParams& p) { p[param] = p.on (param) ? 0.0f : 1.0f; }); }
    CharButton& flag (int param, const juce::String& words)
    {
        auto& b = own (std::make_unique<CharButton> (words, nameOf (param), [this, param] { flip (param); }));
        b.edged = true;
        b.setTooltip (nameOf (param));
        updaters.push_back ([this, &b, param] { b.setToggleState (synth.params().on (param), juce::dontSendNotification); });
        return b;
    }
    Led& lamp (int param, const juce::String& name = {})
    {
        auto& b = own (std::make_unique<Led> (name.isEmpty() ? nameOf (param) : name, [this, param] { flip (param); }));
        updaters.push_back ([this, &b, param] { b.setToggleState (synth.params().on (param), juce::dontSendNotification); });
        return b;
    }
    /** A button with a menu, and arrows to step through it. */
    struct Chooser { CharButton* button; IconButton* back; IconButton* on; void place (juce::Rectangle<int> r) const { back->setBounds (r.removeFromLeft (18)); on->setBounds (r.removeFromRight (18)); button->setBounds (r); } };
    Chooser chooser (const juce::String& name, int count, std::function<int()> get, std::function<void (int)> set, std::function<juce::String()> shown, std::function<juce::PopupMenu()> menu)
    {
        auto& b = own (std::make_unique<CharButton> ("", name));
        b.edged = true;
        b.setTooltip (name);
        b.onClick = [&b, menu] { menu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (b)); };
        updaters.push_back ([&b, shown] { b.setText (shown()); });
        const auto step = [count, get, set] (int by) { set ((std::max (0, get()) + by + count) % count); };
        auto& back = own (std::make_unique<IconButton> (Icon::left, name + ": previous", [step] { step (-1); }));
        auto& on = own (std::make_unique<IconButton> (Icon::right, name + ": next", [step] { step (1); }));
        back.framed = on.framed = false;
        return { &b, &back, &on };
    }
    /** For a control with named choices. */
    Chooser choice (int param, std::function<void (SynthParams&, int)> also = {})
    {
        const auto names = infoOf (param).info.choices;
        const auto set = [this, param, also] (int i) { synth.edit (nameOf (param), [&] (SynthParams& p) { p[param] = static_cast<float> (i); if (also) also (p, i); }); };
        return chooser (nameOf (param), static_cast<int> (names.size()), [this, param] { return synth.params().choice (param); }, set,
                        [this, param, names] { return juce::String (names[static_cast<std::size_t> (synth.params().choice (param))]); },
                        [this, param, names, set]
                        {
                            juce::PopupMenu m;
                            for (int i = 0; i < static_cast<int> (names.size()); ++i) m.addItem (names[static_cast<std::size_t> (i)], true, i == synth.params().choice (param), [set, i] { set (i); });
                            return m;
                        });
    }
    /** Built-in tables or noises by group. */
    Chooser library (const juce::String& name, const std::vector<std::pair<const char*, const char*>>& list, std::function<std::string()> get, std::function<void (const std::string&)> set)
    {
        const auto find = [&list, get] { for (std::size_t i = 0; i < list.size(); ++i) if (get() == list[i].first) return static_cast<int> (i); return -1; };
        const auto put = [&list, set] (int i) { set (list[static_cast<std::size_t> (i)].first); };
        return chooser (name, static_cast<int> (list.size()), find, put, [get] { return utf8 (get()); }, [&list, find, put]
        {
            juce::PopupMenu m;
            std::vector<std::pair<juce::String, juce::PopupMenu>> parts;
            const int now = find();
            for (int i = 0; i < static_cast<int> (list.size()); ++i)
            {
                const auto& [item, group] = list[static_cast<std::size_t> (i)];
                auto at = std::find_if (parts.begin(), parts.end(), [g = juce::String (group)] (auto& x) { return x.first == g; });
                if (at == parts.end()) at = parts.insert (parts.end(), { juce::String (group), {} });
                at->second.addItem (item, true, i == now, [put, i] { put (i); });
            }
            for (auto& [group, menu] : parts) m.addSubMenu (group, menu);
            return m;
        });
    }
    static void row (juce::Rectangle<int> r, std::initializer_list<juce::Component*> list, int tall = 50)
    {
        int left = static_cast<int> (list.size());
        for (auto* c : list) { auto cell = r.removeFromLeft (r.getWidth() / left--); if (c != nullptr) c->setBounds (cell.withSizeKeepingCentre (std::min (cell.getWidth(), 58), std::min (cell.getHeight(), tall))); }
    }

    SynthLink synth;
    std::vector<std::pair<juce::Rectangle<int>, juce::String>> groups;
    std::vector<std::function<void()>> updaters, animators;
    std::vector<std::unique_ptr<Part>> children;
    std::vector<SynthKnob*> knobs;

private:
    std::vector<std::unique_ptr<juce::Component>> owned;
};

namespace
{
using Part = SynthView::Part;
constexpr int kGap = 6;

// ---- Oscillators ------------------------------------------------------------------------------------------

/** An oscillator. The last one can play a sample instead of its wavetable, and then has other controls below. */
class OscPart final : public Part
{
public:
    OscPart (SynthLink s, int which, std::function<void (int)> edit)
        : Part (s), osc (which), title ("Osc " + juce::String::charToString (static_cast<juce::juce_wchar> ('A' + which))), display (own (std::make_unique<WaveDisplay> (s, which))),
          pencil (own (std::make_unique<CharButton> ("EDIT", title + ": edit wavetable", [edit, which] { edit (which); })))
    {
        const auto at = [which] (int p) { return syn::oscAt (which, p); };
        const auto w = static_cast<std::size_t> (which);
        on = &lamp (at (syn::osc::on));
        table = library (title + " wavetable", wavetableNames(), [this, w] { return synth.params().waves[w].name; },
                         [this, w] (const std::string& name) { synth.edit ("Wavetable", [&] (SynthParams& p) { p.waves[w] = { name, {} }; }); });
        pencil.edged = true;
        numbers = { &number (at (syn::osc::octave), "OCT"), &number (at (syn::osc::semi), "SEM"), &number (at (syn::osc::fine), "FIN"), &number (at (syn::osc::coarse), "CRS") };
        upper = { &number (at (syn::osc::unison), "UNISON"), &knob (at (syn::osc::detune), "DETUNE"), &knob (at (syn::osc::blend), "BLEND"), &knob (at (syn::osc::phase), "PHASE"), &knob (at (syn::osc::random), "RAND") };
        position = &knob (at (syn::osc::position), "WT POS");
        warp = &knob (at (syn::osc::warp), "WARP");
        warpMode = warps();
        pan = &knob (at (syn::osc::pan), "PAN");
        level = &knob (at (syn::osc::level), "LEVEL");
        waveOnly = { &display, &pencil, table.button, table.back, table.on, upper[3], upper[4], position, warp, warpMode.button, warpMode.back, warpMode.on };
        if (which == kSampleOsc) addSample();
        animators.push_back ([this] { if (sampler()) view->animate(); else display.animate(); });
        updaters.push_back ([this]
        {
            for (auto* c : waveOnly) c->setVisible (! sampler());
            for (auto* c : sampleOnly) c->setVisible (sampler());
            if (sampler()) view->repaint(); else display.animate();
        });
    }
    void resized() override
    {
        groups = { { getLocalBounds(), title.toUpperCase() } };
        auto r = getLocalBounds().reduced (6, 3);
        auto head = r.removeFromTop (22);
        on->setBounds (head.removeFromLeft (16));
        head.removeFromLeft (44);
        pencil.setBounds (head.removeFromRight (38).reduced (0, 1));
        if (load != nullptr) load->setBounds (pencil.getBounds());
        table.place (head.reduced (2, 1));
        if (view != nullptr) sound.place (head.reduced (2, 1));
        r.removeFromTop (3);
        auto line = r.removeFromTop (20);
        for (std::size_t i = 0; i < 4; ++i) numbers[i]->setBounds (line.removeFromLeft (line.getWidth() / static_cast<int> (4 - i)));
        r.removeFromTop (3);
        if (view != nullptr)
        {
            auto tabs = r.removeFromTop (18).withTrimmedBottom (2);
            for (std::size_t i = 0; i < 2; ++i) modes[i]->setBounds (tabs.removeFromLeft (tabs.getWidth() / static_cast<int> (2 - i)));
        }
        const auto bottom = r.removeFromBottom (68);
        auto x = bottom;
        row (x.removeFromLeft (54), { position });
        warp->setBounds (x.removeFromLeft (92).withHeight (46).withSizeKeepingCentre (46, 46));
        warpMode.place ({ warp->getBounds().getCentreX() - 46, bottom.getBottom() - 19, 92, 18 });
        row (x, { pan, level });
        const auto middle = r.removeFromBottom (56);
        row (middle, { upper[0], upper[1], upper[2], upper[3], upper[4] });
        display.setBounds (r.withTrimmedBottom (2));
        if (view == nullptr) return;
        view->setBounds (display.getBounds());
        start->setBounds (upper[3]->getBounds());
        random->setBounds (upper[4]->getBounds());
        x = bottom.withWidth (146);
        row (x.removeFromRight (46), { fade });
        auto keys = x.removeFromTop (22).withTrimmedBottom (3);
        root->setBounds (keys);
        keys = x.removeFromTop (22).withTrimmedBottom (3);
        follow->setBounds (keys.removeFromLeft (keys.getWidth() / 2).reduced (1, 0));
        reverse->setBounds (keys.reduced (1, 0));
        loop.place (x.removeFromTop (20));
    }

private:
    [[nodiscard]] bool sampler() const { return synth.params().samples (osc); }

    /** The warps, with those that listen to another oscillator once for each it can be. */
    Chooser warps()
    {
        struct Choice { int mode, partner; juce::String name; };
        auto list = std::make_shared<std::vector<Choice>>();
        for (int i = 0; i < static_cast<int> (warpNames().size()); ++i)
        {
            const auto mode = static_cast<Warp> (i);
            const juce::String name (warpNames()[static_cast<std::size_t> (i)]);
            if (mode != Warp::fmOsc && mode != Warp::amOsc && mode != Warp::rmOsc) { list->push_back ({ i, -1, name }); continue; }
            for (int k = 0; k < 2; ++k) list->push_back ({ i, k, name + " " + juce::String::charToString (static_cast<juce::juce_wchar> ('A' + warpPartner (osc, k))) });
        }
        const auto now = [this, list]
        {
            const auto& p = synth.params();
            for (std::size_t i = 0; i < list->size(); ++i)
                if (const auto& c = (*list)[i]; c.mode == p.choice (syn::oscAt (osc, syn::osc::warpMode)) && (c.partner < 0 || c.partner == p.choice (syn::oscAt (osc, syn::osc::partner)))) return static_cast<int> (i);
            return 0;
        };
        const auto set = [this, list] (int i)
        {
            const auto& c = (*list)[static_cast<std::size_t> (i)];
            synth.edit (title + " warp mode", [&] (SynthParams& p)
            {
                const auto mode = static_cast<Warp> (c.mode);
                p.osc (osc, syn::osc::warpMode) = static_cast<float> (c.mode);
                if (c.partner >= 0) p.osc (osc, syn::osc::partner) = static_cast<float> (c.partner);
                // These two run from one way to the other, with nothing in the middle.
                p.osc (osc, syn::osc::warp) = mode == Warp::bendBoth || mode == Warp::asymBoth ? 0.5f : mode == Warp::off ? 0.0f : p.osc (osc, syn::osc::warp);
            });
        };
        return chooser (title + " warp mode", static_cast<int> (list->size()), now, set, [list, now] { return (*list)[static_cast<std::size_t> (now())].name; }, [list, now, set]
        {
            juce::PopupMenu m;
            for (int i = 0; i < static_cast<int> (list->size()); ++i) m.addItem ((*list)[static_cast<std::size_t> (i)].name, true, i == now(), [set, i] { set (i); });
            return m;
        });
    }

    void addSample()
    {
        const auto at = [] (int p) { return syn::smpAt (p); };
        view = &own (std::make_unique<SampleDisplay> (synth));
        for (int i = 0; i < 2; ++i)
        {
            auto& b = own (std::make_unique<CharButton> (i == 0 ? "WAVE" : "SAMPLE", title + (i == 0 ? " plays its wavetable" : " plays a sample"), [this, at, i] { synth.edit (title + " plays", [&] (SynthParams& p) { p[at (syn::smp::mode)] = static_cast<float> (i); }); }));
            b.edged = true;
            modes[static_cast<std::size_t> (i)] = &b;
            updaters.push_back ([this, &b, i] { b.setToggleState (sampler() == (i == 1), juce::dontSendNotification); });
        }
        load = &own (std::make_unique<CharButton> ("LOAD", title + ": load a sample", [this] { browse(); }));
        load->edged = true;
        sound = chooser (title + " sample", 1, [] { return 0; }, [] (int) {},
                         [this] { return synth.params().sample.empty() ? juce::String ("no sound") : Session::soundName (synth.params().sample); }, [this]
                         {
                             juce::PopupMenu m;
                             m.addItem ("Load a sound...", [this] { browse(); });
                             m.addItem ("Remove the sound", ! synth.params().sample.empty(), false, [link = synth] { link.edit ("Remove sample", [] (SynthParams& p) { p.sample.clear(); }); });
                             return m;
                         });
        sound.back->onClick = [this] { step (-1); };
        sound.on->onClick = [this] { step (1); };
        root = &number (at (syn::smp::root), "ROOT");
        follow = &flag (at (syn::smp::track), "KEY");
        reverse = &flag (at (syn::smp::reverse), "REV");
        loop = choice (at (syn::smp::loop));
        fade = &knob (at (syn::smp::fade), "X-FADE");
        start = &knob (at (syn::smp::start), "START");
        random = &knob (at (syn::smp::random), "RAND");
        sampleOnly = { view, load, sound.button, sound.back, sound.on, root, follow, reverse, loop.button, loop.back, loop.on, fade, start, random };
    }
    void browse()
    {
        files = std::make_unique<juce::FileChooser> ("Load a sample", juce::File::isAbsolutePath (utf8 (synth.params().sample)) ? juce::File (utf8 (synth.params().sample)) : juce::File(), synth.session.samples.wildcard());
        files->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [link = synth] (const juce::FileChooser& f)
        {
            if (f.getResult().existsAsFile()) loadSample (link, f.getResult().getFullPathName().toStdString());
        });
    }
    /** To the next sound in the same folder. */
    void step (int by)
    {
        const auto now = utf8 (synth.params().sample);
        if (! juce::File::isAbsolutePath (now)) return;
        auto list = juce::File (now).getParentDirectory().findChildFiles (juce::File::findFiles, false, synth.session.samples.wildcard());
        list.sort();
        if (list.isEmpty()) return;
        const int from = list.indexOf (juce::File (now));
        loadSample (synth, list[(std::max (0, from) + by + list.size()) % list.size()].getFullPathName().toStdString());
    }

    const int osc;
    const juce::String title;
    WaveDisplay& display;
    CharButton& pencil;
    Led* on = nullptr;
    Chooser table {}, warpMode {}, sound {}, loop {};
    std::array<NumberField*, 4> numbers {};
    std::array<juce::Component*, 5> upper {};
    SynthKnob *position = nullptr, *warp = nullptr, *pan = nullptr, *level = nullptr, *fade = nullptr, *start = nullptr, *random = nullptr;
    SampleDisplay* view = nullptr;
    NumberField* root = nullptr;
    CharButton *load = nullptr, *follow = nullptr, *reverse = nullptr;
    std::array<CharButton*, 2> modes {};
    std::vector<juce::Component*> waveOnly, sampleOnly;
    std::unique_ptr<juce::FileChooser> files;
};

class SubNoisePart final : public Part
{
public:
    explicit SubNoisePart (SynthLink s) : Part (s)
    {
        subOn = &lamp (syn::subOn);
        const auto& names = infoOf (syn::subShape).info.choices;
        for (int i = 0; i < 6; ++i)
        {
            auto& b = own (std::make_unique<ShapeButton> (i, "Sub: " + juce::String (names[static_cast<std::size_t> (i)]), [this, i] { synth.edit ("Sub shape", [i] (SynthParams& p) { p[syn::subShape] = static_cast<float> (i); }); }));
            shapes[static_cast<std::size_t> (i)] = &b;
            updaters.push_back ([this, &b, i] { b.setToggleState (synth.params().choice (syn::subShape) == i, juce::dontSendNotification); });
        }
        sub = { &number (syn::subOctave, "OCT"), &knob (syn::subPan, "PAN"), &knob (syn::subLevel, "LEVEL") };
        subDirect = &flag (syn::subDirect, "DIRECT OUT");
        noiseOn = &lamp (syn::noiseOn);
        noise = library ("Noise", noiseNames(), [this] { return synth.params().noise; }, [this] (const std::string& n) { synth.edit ("Noise", [&] (SynthParams& p) { p.noise = n; }); });
        flags = { &flag (syn::noiseOneShot, "ONE-SHOT"), &flag (syn::noiseTrack, "KEY") };
        first = { &knob (syn::noisePhase, "PHASE"), &knob (syn::noiseRandom, "RAND"), &knob (syn::noisePitch, "PITCH") };
        second = { &knob (syn::noisePan, "PAN"), &knob (syn::noiseLevel, "LEVEL") };
        noiseDirect = &flag (syn::noiseDirect, "DIRECT");
    }
    void resized() override
    {
        auto r = getLocalBounds();
        auto a = r.removeFromTop (118);
        r.removeFromTop (kGap);
        groups = { { a, "SUB" }, { r, "NOISE" } };
        subOn->setBounds (a.getX() + 6, a.getY() + 3, 16, 18);
        subDirect->setBounds (a.getRight() - 90, a.getY() + 3, 86, 18);
        auto x = a.reduced (4, 3).withTrimmedTop (22);
        auto waves = x.removeFromTop (30);
        for (auto* b : shapes) b->setBounds (waves.removeFromLeft (waves.getWidth() / static_cast<int> (shapes.end() - std::find (shapes.begin(), shapes.end(), b))));
        row (x, { sub[0], sub[1], sub[2] });
        noiseOn->setBounds (r.getX() + 6, r.getY() + 3, 16, 18);
        noiseDirect->setBounds (r.getRight() - 62, r.getY() + 3, 58, 18);
        x = r.reduced (4, 3).withTrimmedTop (21);
        noise.place (x.removeFromTop (20));
        auto f = x.removeFromTop (20).withTrimmedTop (2);
        flags[0]->setBounds (f.removeFromLeft (92).reduced (1, 0));
        flags[1]->setBounds (f.reduced (1, 0));
        row (x.removeFromTop (x.getHeight() / 2), { first[0], first[1], first[2] }, 48);
        row (x, { second[0], second[1] }, 48);
    }

private:
    Led *subOn = nullptr, *noiseOn = nullptr;
    std::array<ShapeButton*, 6> shapes {};
    std::array<juce::Component*, 3> sub {}, first {};
    std::array<juce::Component*, 2> second {};
    std::array<CharButton*, 2> flags {};
    CharButton *subDirect = nullptr, *noiseDirect = nullptr;
    Chooser noise {};
};

class FilterPart final : public Part
{
public:
    explicit FilterPart (SynthLink s) : Part (s), display (own (std::make_unique<FilterDisplay> (s)))
    {
        on = &lamp (syn::filterOn);
        type = choice (syn::filterType);
        // The menu shows the filters by kind.
        type.button->onClick = [this]
        {
            juce::PopupMenu m;
            const auto add = [&] (const char* name, SynthFilter from, SynthFilter to)
            {
                juce::PopupMenu part;
                for (int i = static_cast<int> (from); i <= static_cast<int> (to); ++i)
                    part.addItem (filterNames()[static_cast<std::size_t> (i)], true, synth.params().choice (syn::filterType) == i, [this, i] { synth.edit ("Filter type", [i] (SynthParams& p) { p[syn::filterType] = static_cast<float> (i); }); });
                m.addSubMenu (name, part);
            };
            add ("Normal", SynthFilter::mgLow6, SynthFilter::notch24);
            add ("Multi", SynthFilter::lowHigh, SynthFilter::morphLnh);
            add ("Flanges and combs", SynthFilter::combPlus, SynthFilter::phaser48);
            add ("Misc", SynthFilter::formant, SynthFilter::sampleHold);
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (*type.button));
        };
        routes = { &flag (syn::oscAt (0, syn::osc::filtered), "A"), &flag (syn::oscAt (1, syn::osc::filtered), "B"), &flag (syn::oscAt (2, syn::osc::filtered), "C"), &flag (syn::noiseFiltered, "N"), &flag (syn::subFiltered, "S"), &flag (syn::filterTrack, "KEY") };
        upper = { &knob (syn::cutoff, "CUTOFF"), &knob (syn::resonance, "RES"), &knob (syn::filterPan, "PAN") };
        lower = { &knob (syn::filterDrive, "DRIVE"), &knob (syn::filterFat, "FAT"), &knob (syn::filterMix, "MIX") };
        animators.push_back ([this] { display.animate(); });
        updaters.push_back ([this] { display.animate(); lower[1]->setLabel (filterFatName (static_cast<SynthFilter> (synth.params().choice (syn::filterType)))); });
    }
    void resized() override
    {
        groups = { { getLocalBounds(), "FILTER" } };
        auto r = getLocalBounds().reduced (6, 3);
        auto head = r.removeFromTop (22);
        on->setBounds (head.removeFromLeft (16));
        type.place (head.withTrimmedLeft (56).reduced (0, 1));
        r.removeFromTop (3);
        auto bottom = r.removeFromBottom (116);
        row (bottom.removeFromTop (58), { upper[0], upper[1], upper[2] }, 54);
        row (bottom, { lower[0], lower[1], lower[2] }, 54);
        auto lights = r.removeFromBottom (24).reduced (0, 3);
        for (std::size_t i = 0; i < routes.size(); ++i) routes[i]->setBounds (lights.removeFromLeft (lights.getWidth() / static_cast<int> (routes.size() - i)).reduced (1, 0));
        display.setBounds (r.withTrimmedBottom (2));
    }

private:
    FilterDisplay& display;
    Led* on = nullptr;
    Chooser type {};
    std::array<CharButton*, 6> routes {};
    std::array<SynthKnob*, 3> upper {}, lower {};
};

class OscPage final : public Part
{
public:
    OscPage (SynthLink s, const std::function<void (int)>& edit) : Part (s)
    {
        children.push_back (std::make_unique<SubNoisePart> (s));
        for (int o = 0; o < kSynthOscs; ++o) children.push_back (std::make_unique<OscPart> (s, o, edit));
        children.push_back (std::make_unique<FilterPart> (s));
        for (auto& c : children) addAndMakeVisible (*c);
    }
    void resized() override
    {
        auto r = getLocalBounds();
        children[0]->setBounds (r.removeFromLeft (150));
        for (std::size_t i = 1; i < children.size(); ++i) { r.removeFromLeft (kGap); children[i]->setBounds (r.removeFromLeft (i + 1 == children.size() ? r.getWidth() : 250)); }
    }
};

// ---- Effects ------------------------------------------------------------------------------------------------

/** One effect with all of its controls in a row. */
class FxModule final : public Part
{
public:
    FxModule (SynthLink s, Fx f) : Part (s), fx (f)
    {
        const auto& l = fxLayout (f);
        const auto add = [&] (int param)
        {
            const auto& info = infoOf (param).info;
            if (info.unit == Unit::choice && info.choices.size() == 2 && juce::String (info.choices[0]) == "off") cells.push_back ({ &flag (param, juce::String (info.label).toUpperCase()), {} });
            else if (info.unit == Unit::choice) { const auto c = choice (param); cells.push_back ({ c.button, c }); names.push_back ({ cells.size() - 1, juce::String (info.label).toUpperCase() }); }
            else cells.push_back ({ &knob (param, juce::String (info.label).toUpperCase().substring (0, 10)), {} });
        };
        for (int i = 0; i < static_cast<int> (l.settings.size()); ++i) add (l.setting (i));
        add (l.mix());
    }
    void resized() override
    {
        groups = { { getLocalBounds().withTrimmedBottom (4), kFxNames[static_cast<std::size_t> (fx)] } };
        auto r = getLocalBounds().withTrimmedBottom (4).reduced (8, 3).withTrimmedTop (22);
        int left = static_cast<int> (cells.size());
        for (auto& [c, arrows] : cells)
        {
            auto cell = r.removeFromLeft (r.getWidth() / left--);
            if (arrows.button != nullptr) arrows.place (cell.withSizeKeepingCentre (std::min (cell.getWidth() - 2, 130), 20));
            else if (dynamic_cast<CharButton*> (c) != nullptr) c->setBounds (cell.withSizeKeepingCentre (cell.getWidth() - 4, 20));
            else c->setBounds (cell.withSizeKeepingCentre (std::min (cell.getWidth(), 68), 52));
        }
    }
    void paint (juce::Graphics& g) override
    {
        Part::paint (g);
        for (auto& [i, name] : names) small (g, name, cells[i].first->getBounds().expanded (20, 0).translated (0, 19).withHeight (13), Theme::get().dim, juce::Justification::centred);
    }

private:
    const Fx fx;
    std::vector<std::pair<juce::Component*, Chooser>> cells;
    std::vector<std::pair<std::size_t, juce::String>> names;
};

/** The effects in the order the sound goes through them. Drag one up or down to move it. */
class FxList final : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit FxList (SynthLink s) : synth (s) { setTitle ("Effect order"); setTooltip ("Click the light to switch an effect on. Drag a name up or down to change the order."); }
    void paint (juce::Graphics& g) override
    {
        const auto& t = Theme::get();
        const auto& p = synth.params();
        for (int i = 0; i < kNumFx; ++i)
        {
            const auto fx = p.fxOrder[static_cast<std::size_t> (i)];
            const auto r = rowArea (i).reduced (0, 1);
            const bool on = p.on (fxLayout (fx).on());
            g.setColour (i == dragged ? t.raised.interpolatedWith (t.accent, 0.25f) : t.raised);
            g.fillRect (r);
            g.setColour (t.line);
            g.drawRect (r);
            drawLamp (g, juce::Rectangle<float> (8, 8).withCentre ({ static_cast<float> (r.getX() + 13), static_cast<float> (r.getCentreY()) }), on, t.second);
            small (g, kFxNames[static_cast<std::size_t> (fx)], r.withTrimmedLeft (28), on ? t.text : t.dim, juce::Justification::centredLeft, 7.0f);
        }
    }
    void mouseDown (const juce::MouseEvent& e) override
    {
        const int i = rowAt (e.y);
        if (e.x < 26) { const int param = fxLayout (synth.params().fxOrder[static_cast<std::size_t> (i)]).on(); synth.edit (nameOf (param), [param] (SynthParams& p) { p[param] = p.on (param) ? 0.0f : 1.0f; }); return; }
        dragged = i;
        synth.begin ("Effect order");
        repaint();
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        const int to = rowAt (e.y);
        if (dragged < 0 || to == dragged) return;
        synth.edit ("Effect order", [&] (SynthParams& p)
        {
            const auto moved = p.fxOrder[static_cast<std::size_t> (dragged)];
            const int by = to > dragged ? 1 : -1;
            for (int i = dragged; i != to; i += by) p.fxOrder[static_cast<std::size_t> (i)] = p.fxOrder[static_cast<std::size_t> (i + by)];
            p.fxOrder[static_cast<std::size_t> (to)] = moved;
        });
        dragged = to;
        repaint();
    }
    void mouseUp (const juce::MouseEvent&) override { if (std::exchange (dragged, -1) >= 0) synth.end(); repaint(); }

private:
    [[nodiscard]] juce::Rectangle<int> rowArea (int i) const { return { 0, i * getHeight() / kNumFx, getWidth(), getHeight() / kNumFx }; }
    [[nodiscard]] int rowAt (int y) const { return juce::jlimit (0, kNumFx - 1, y * kNumFx / std::max (1, getHeight())); }
    const SynthLink synth;
    int dragged = -1;
};

class FxPage final : public Part
{
public:
    explicit FxPage (SynthLink s) : Part (s), list (own (std::make_unique<FxList> (s)))
    {
        addAndMakeVisible (viewport);
        viewport.setViewedComponent (&stack, false);
        viewport.setScrollBarsShown (true, false);
        viewport.setScrollBarThickness (10);
    }
    void refresh() override
    {
        // Only effects that are on have their controls here, in order.
        const auto& p = synth.params();
        std::vector<Fx> wanted;
        for (auto f : p.fxOrder) if (p.on (fxLayout (f).on())) wanted.push_back (f);
        if (wanted != shown)
        {
            shown = wanted;
            std::vector<std::unique_ptr<Part>> kept;
            for (auto f : wanted)
            {
                const auto old = std::find_if (children.begin(), children.end(), [&] (auto& c) { return c != nullptr && c->getComponentID() == kFxKeys[static_cast<std::size_t> (f)]; });
                if (old != children.end()) { kept.push_back (std::move (*old)); continue; }
                kept.push_back (std::make_unique<FxModule> (synth, f));
                kept.back()->setComponentID (kFxKeys[static_cast<std::size_t> (f)]);
                stack.addAndMakeVisible (*kept.back());
            }
            children = std::move (kept);
            resized();
        }
        Part::refresh();
        list.repaint();
    }
    void resized() override
    {
        auto r = getLocalBounds();
        list.setBounds (r.removeFromLeft (190));
        viewport.setBounds (r.withTrimmedLeft (kGap));
        const int tall = 92, inside = viewport.getWidth() - (static_cast<int> (children.size()) * tall > viewport.getHeight() ? 12 : 0);
        stack.setSize (inside, std::max (1, static_cast<int> (children.size()) * tall));
        for (std::size_t i = 0; i < children.size(); ++i) children[i]->setBounds (0, static_cast<int> (i) * tall, inside, tall);
    }
    void paint (juce::Graphics& g) override { if (children.empty()) drawText (g, "Switch an effect on in the list.", viewport.getBounds(), Theme::get().dim, juce::Justification::centred); }
    ~FxPage() override { viewport.setViewedComponent (nullptr, false); }

private:
    FxList& list;
    juce::Viewport viewport;
    juce::Component stack;
    std::vector<Fx> shown;
};

// ---- Matrix ----------------------------------------------------------------------------------------------------

class MatrixPage final : public Part
{
public:
    explicit MatrixPage (SynthLink s) : Part (s)
    {
        for (int i = 0; i < kModSlots; ++i)
        {
            const auto n = static_cast<std::size_t> (i);
            const juce::String name = "Line " + juce::String (i + 1) + " ";
            auto& l = lines[n];
            const auto slot = [this, n]() -> const ModSlot& { return synth.params().matrix[n]; };
            const auto change = [this, n] (const juce::String& what, const std::function<void (ModSlot&)>& f) { synth.edit (what, [&] (SynthParams& p) { f (p.matrix[n]); }); };
            const auto menuButton = [&] (const juce::String& what, std::function<juce::PopupMenu()> menu, std::function<juce::String()> shown) -> CharButton&
            {
                auto& b = own (std::make_unique<CharButton> ("", what));
                b.edged = true;
                b.setTooltip (what);
                b.onClick = [&b, menu] { menu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (b)); };
                updaters.push_back ([&b, shown] { b.setText (shown()); });
                return b;
            };
            l.source = &menuButton (name + "source", [this, slot, change] { return sourceMenu (synth.params(), slot().source, [change] (ModSource m) { change ("Matrix source", [m] (ModSlot& x) { x.source = m; }); }); },
                                    [this, slot] { return nameOf (slot().source, synth.params()); });
            l.target = &menuButton (name + "destination", [slot, change] { return targetMenu (slot().target, [change] (int t) { change ("Matrix destination", [t] (ModSlot& x) { x.target = t; }); }); },
                                    [slot] { return slot().target < 0 ? juce::String ("-") : utf8 (infoOf (slot().target).group) + " " + infoOf (slot().target).info.label; });
            l.scale = &menuButton (name + "scaled by", [this, slot, change] { return sourceMenu (synth.params(), slot().scaledBy, [change] (ModSource m) { change ("Matrix scaling", [m] (ModSlot& x) { x.scaledBy = m; }); }); },
                                   [this, slot] { return nameOf (slot().scaledBy, synth.params()); });
            l.amount = &own (std::make_unique<LineSlider> (name + "amount", -1.0, 1.0, 0.0, formatPercent, true));
            l.amount->bind (synth.session, "Matrix amount", [this, i] { return static_cast<double> (synth.params()[syn::amounts + i]); }, [id = synth.id, i] (Project& p, double v) { if (auto* c = p.editChannel (id)) c->synth[syn::amounts + i] = static_cast<float> (v); });
            l.amount->setTarget (synth.session, { synth.id, infoOf (syn::amounts + i).info.key });
            l.curve = &own (std::make_unique<Knob> (name + "curve", -1.0, 1.0, 0.0, formatPercent));
            l.curve->bind (synth.session, "Matrix curve", [slot] { return static_cast<double> (slot().curve); }, [id = synth.id, n] (Project& p, double v) { if (auto* c = p.editChannel (id)) c->synth.matrix[n].curve = static_cast<float> (v); });
            l.both = &own (std::make_unique<CharButton> ("+-", name + "both ways", [change] { change ("Matrix polarity", [] (ModSlot& x) { x.bipolar = ! x.bipolar; }); }));
            l.both->edged = true;
            l.both->setTooltip ("The source moves the control both ways, not only up");
            l.clear = &own (std::make_unique<CharButton> ("x", name + "clear", [this, i] { synth.edit ("Clear matrix line", [i] (SynthParams& p) { p.disconnect (i); }); }));
            updaters.push_back ([&l, slot] { l.amount->refresh(); l.curve->refresh(); l.both->setToggleState (slot().bipolar, juce::dontSendNotification); });
        }
    }
    void resized() override
    {
        groups = { { getLocalBounds(), {} } };
        for (int i = 0; i < kModSlots; ++i)
        {
            auto& l = lines[static_cast<std::size_t> (i)];
            auto r = cell (i);
            l.source->setBounds (r.removeFromLeft (84).reduced (1, 2));
            l.curve->setBounds (r.removeFromLeft (30));
            l.clear->setBounds (r.removeFromRight (20).reduced (0, 4));
            l.scale->setBounds (r.removeFromRight (84).reduced (1, 2));
            l.both->setBounds (r.removeFromRight (30).reduced (1, 2));
            l.target->setBounds (r.removeFromRight (166).reduced (1, 2));
            l.amount->setBounds (r.reduced (3, 0));
        }
    }
    void paint (juce::Graphics& g) override
    {
        Part::paint (g);
        const auto dim = Theme::get().dim;
        for (int side : { 0, 8 })
        {
            const auto r = cell (side).withY (4).withHeight (18);
            small (g, "SOURCE", r, dim); small (g, "CURVE", r.withTrimmedLeft (84), dim); small (g, "AMOUNT", r.withTrimmedLeft (134), dim);
            small (g, "DESTINATION", r.withTrimmedLeft (r.getWidth() - 296), dim); small (g, "SCALED BY", r.withTrimmedLeft (r.getWidth() - 100), dim);
        }
    }

private:
    struct Line { CharButton *source = nullptr, *target = nullptr, *scale = nullptr, *both = nullptr, *clear = nullptr; LineSlider* amount = nullptr; Knob* curve = nullptr; };
    [[nodiscard]] juce::Rectangle<int> cell (int i) const { const int w = getWidth() / 2; return juce::Rectangle<int> (i / 8 * w, 24 + i % 8 * 33, w, 32).reduced (8, 0); }
    std::array<Line, kModSlots> lines;
};

// ---- Everything else ----------------------------------------------------------------------------------------------

class GlobalPage final : public Part
{
public:
    explicit GlobalPage (SynthLink s) : Part (s)
    {
        for (int o = 0; o < kSynthOscs; ++o)
        {
            const auto n = static_cast<std::size_t> (o);
            stacks[n] = choice (syn::oscAt (o, syn::osc::stack));
            unison[n] = { &knob (syn::oscAt (o, syn::osc::width), "WIDTH"), &knob (syn::oscAt (o, syn::osc::spread), "WT SPREAD") };
        }
        tuning = { &knob (syn::tune, "TUNE"), &knob (syn::velocityAmount, "VELOCITY") };
        quality = choice (syn::quality);
    }
    void resized() override
    {
        auto r = getLocalBounds();
        const int w = (r.getWidth() - kSynthOscs * kGap) / (kSynthOscs + 1);
        groups.clear();
        for (std::size_t o = 0; o < stacks.size(); ++o)
        {
            auto a = r.removeFromLeft (w).withHeight (150);
            r.removeFromLeft (kGap);
            groups.push_back ({ a, "OSC " + juce::String::charToString (static_cast<juce::juce_wchar> ('A' + o)) + " UNISON" });
            auto x = a.reduced (12, 6).withTrimmedTop (22);
            stacks[o].place (x.removeFromTop (22).withTrimmedLeft (56));
            row (x, { unison[o][0], unison[o][1] }, 58);
        }
        auto a = r.withHeight (150);
        groups.push_back ({ a, "TUNING AND QUALITY" });
        auto x = a.reduced (12, 6).withTrimmedTop (22);
        quality.place (x.removeFromTop (22).withTrimmedLeft (110));
        row (x, { tuning[0], tuning[1] }, 58);
    }
    void paint (juce::Graphics& g) override
    {
        Part::paint (g);
        const auto dim = Theme::get().dim;
        for (auto& c : stacks) small (g, "STACK", c.back->getBounds().translated (-54, 0).withWidth (50), dim);
        small (g, "OVERSAMPLING", quality.back->getBounds().translated (-108, 0).withWidth (106), dim);
        auto r = getLocalBounds().withTrimmedTop (166);
        for (auto* line : { "Drag a modulator (ENV, LFO, a macro, VELO, NOTE...) onto a knob to modulate it.", "Alt-drag a modulated knob to set how far the last modulator moves it.",
                            "Right-click a knob to automate it in the playlist, or to remove a modulation.", "Double-click a macro's name to rename it. Double-click in an LFO to add or remove a point.",
                            "Click a wave to see the whole table. Drop audio on it to import it. Osc C can also play a sample: press SAMPLE and drop a sound there." })
            drawText (g, line, r.removeFromTop (22).withTrimmedLeft (12), dim);
    }

private:
    std::array<Chooser, kSynthOscs> stacks {};
    std::array<std::array<SynthKnob*, 2>, kSynthOscs> unison {};
    std::array<SynthKnob*, 2> tuning {};
    Chooser quality {};
};

// ---- Modulators ------------------------------------------------------------------------------------------------------

class MacroPart final : public Part
{
public:
    explicit MacroPart (SynthLink s) : Part (s)
    {
        for (int i = 0; i < kSynthMacros; ++i)
        {
            const auto n = static_cast<std::size_t> (i);
            dials[n] = &knob (syn::macros + i, {});
            names[n] = &own (std::make_unique<SourceTab> (s, static_cast<ModSource> (static_cast<int> (ModSource::macro1) + i)));
            names[n]->setTooltip ("Drag onto a knob to modulate it. Double-click to rename.");
            names[n]->onDouble = [this, n]
            {
                askForText ("Name of the macro", utf8 (synth.params().macroNames[n]), [link = synth, n] (const juce::String& text) { link.edit ("Rename macro", [&] (SynthParams& p) { p.macroNames[n] = text.substring (0, 12).toStdString(); }); });
            };
        }
    }
    void resized() override
    {
        groups = { { getLocalBounds(), {} } };
        auto r = getLocalBounds().reduced (4, 4);
        for (std::size_t i = 0; i < dials.size(); ++i)
        {
            auto c = r.removeFromTop (r.getHeight() / static_cast<int> (dials.size() - i));
            names[i]->setBounds (c.removeFromBottom (15));
            dials[i]->setBounds (c.withSizeKeepingCentre (c.getHeight(), c.getHeight()));
        }
    }

private:
    std::array<SynthKnob*, kSynthMacros> dials {};
    std::array<SourceTab*, kSynthMacros> names {};
};

class EnvPart final : public Part
{
public:
    explicit EnvPart (SynthLink s) : Part (s), graph (own (std::make_unique<EnvelopeGraph>()))
    {
        for (int i = 0; i < kSynthEnvs; ++i)
        {
            const auto n = static_cast<std::size_t> (i);
            tabs[n] = &own (std::make_unique<SourceTab> (s, static_cast<ModSource> (static_cast<int> (ModSource::env1) + i), [this, i] { which = i; show(); }));
            tabs[n]->isShown = [this, i] { return which == i; };
            const auto at = [i] (int p) { return syn::envAt (i, p); };
            dials[n] = { &knob (at (syn::env::attack), "ATTACK"), &knob (at (syn::env::hold), "HOLD"), &knob (at (syn::env::decay), "DECAY"), &knob (at (syn::env::sustain), "SUSTAIN"), &knob (at (syn::env::release), "RELEASE") };
        }
        graph.noDelay = true;
        graph.setTitle ("Amp envelope");
        graph.get = [this]
        {
            const auto& p = synth.params();
            const auto x = [&] (int k) { return p[syn::envAt (which, k)]; };
            return Envelope { x (syn::env::attack), x (syn::env::decay), x (syn::env::sustain), x (syn::env::release), 0, x (syn::env::hold) };
        };
        graph.change = [this] (const std::function<void (Envelope&)>& f)
        {
            auto e = graph.get();
            f (e);
            synth.edit (graph.getTitle(), [&] (SynthParams& p) { p.env (which, syn::env::attack) = e.attack; p.env (which, syn::env::decay) = e.decay; p.env (which, syn::env::sustain) = e.sustain; p.env (which, syn::env::release) = e.release; p.env (which, syn::env::hold) = e.hold; });
        };
        graph.gesture = [this] (bool begins) { begins ? synth.begin (graph.getTitle()) : synth.end(); };
        graph.live = [this]
        {
            const auto* m = synth.monitor();
            const auto n = static_cast<std::size_t> (which);
            return synth.sounding() ? std::pair { m->stage[n].load (std::memory_order_relaxed), m->envelope[n].load (std::memory_order_relaxed) } : std::pair { 0, 0.0f };
        };
        animators.push_back ([this] { if (const auto now = graph.live(); now != last) { last = now; graph.repaint(); } });
        updaters.push_back ([this] { graph.repaint(); });
        show();
    }
    void resized() override
    {
        groups = { { getLocalBounds(), {} } };
        auto r = getLocalBounds().reduced (6, 5);
        auto top = r.removeFromTop (22);
        for (auto* t : tabs) t->setBounds (top.removeFromLeft (70));
        const auto bottom = r.removeFromBottom (54);
        for (auto& d : dials) row (bottom, { d[0], d[1], d[2], d[3], d[4] });
        graph.setBounds (r.reduced (0, 4));
    }

private:
    void show()
    {
        graph.setTitle (which == 0 ? "Amp envelope" : "Envelope " + juce::String (which + 1));
        for (std::size_t i = 0; i < dials.size(); ++i) for (auto* k : dials[i]) k->setVisible (static_cast<int> (i) == which);
        repaint();
        for (auto* t : tabs) if (t != nullptr) t->repaint();
    }
    int which = 0;
    std::pair<int, float> last {};
    EnvelopeGraph& graph;
    std::array<SourceTab*, kSynthEnvs> tabs {};
    std::array<std::array<SynthKnob*, 5>, kSynthEnvs> dials {};
};

/** The controls of one LFO. */
class LfoControls final : public Part
{
public:
    LfoControls (SynthLink s, int i) : Part (s), lfo (i)
    {
        const auto at = [i] (int p) { return syn::lfoAt (i, p); };
        const auto& names = infoOf (at (syn::lfo::mode)).info.choices;
        const std::array<const char*, 3> words { "TRIG", "ENV", "OFF" };
        for (int m = 0; m < 3; ++m)
        {
            auto& b = own (std::make_unique<CharButton> (words[static_cast<std::size_t> (m)], "LFO " + juce::String (i + 1) + ": " + names[static_cast<std::size_t> (m)], [this, m, at] { synth.edit ("LFO mode", [&] (SynthParams& p) { p[at (syn::lfo::mode)] = static_cast<float> (m); }); }));
            b.edged = true;
            b.setTooltip (m == 0 ? "Starts over with each note" : m == 1 ? "Runs once with each note, then stays" : "Runs freely, in time with the song");
            modes[static_cast<std::size_t> (m)] = &b;
            updaters.push_back ([this, &b, m, at] { b.setToggleState (synth.params().choice (at (syn::lfo::mode)) == m, juce::dontSendNotification); });
        }
        flags = { &flag (at (syn::lfo::sync), "BPM"), &flag (at (syn::lfo::triplet), "TRIP"), &flag (at (syn::lfo::dotted), "DOT") };
        rate = &knob (at (syn::lfo::rate), "RATE");
        beats = &own (std::make_unique<Knob> ("LFO " + juce::String (i + 1) + " rate in beats", 0, 10, 5, [at] (double v) { return formatValue (infoOf (at (syn::lfo::beats)).info, v); }));
        beats->setRange (0, 10, 1);
        beats->bind (s.session, "LFO rate", [s, at] { return static_cast<double> (s.params()[at (syn::lfo::beats)]); }, [id = s.id, at] (Project& p, double v) { if (auto* c = p.editChannel (id)) c->synth[at (syn::lfo::beats)] = static_cast<float> (v); });
        beats->setTarget (s.session, { s.id, infoOf (at (syn::lfo::beats)).info.key });
        updaters.push_back ([this, at] { beats->refresh(); const bool sync = synth.params().on (at (syn::lfo::sync)); beats->setVisible (sync); rate->setVisible (! sync); });
        rest = { &knob (at (syn::lfo::rise), "RISE"), &knob (at (syn::lfo::delay), "DELAY"), &knob (at (syn::lfo::smooth), "SMOOTH") };
    }
    void resized() override
    {
        auto r = getLocalBounds();
        auto left = r.removeFromLeft (178);
        auto a = left.removeFromTop (left.getHeight() / 2).reduced (0, 3), b = left.reduced (0, 3);
        for (std::size_t i = 0; i < 3; ++i) { modes[i]->setBounds (a.removeFromLeft (a.getWidth() / static_cast<int> (3 - i)).reduced (1, 0)); flags[i]->setBounds (b.removeFromLeft (b.getWidth() / static_cast<int> (3 - i)).reduced (1, 0)); }
        row (r, { rate, rest[0], rest[1], rest[2] });
        beats->setBounds (rate->getBounds().withTrimmedBottom (13));
    }
    void paint (juce::Graphics& g) override
    {
        if (beats->isVisible()) small (g, formatValue (infoOf (syn::lfoAt (lfo, syn::lfo::beats)).info, beats->getValue()), rate->getBounds().withTrimmedTop (rate->getHeight() - 13), Theme::get().text, juce::Justification::centred);
    }

private:
    const int lfo;
    std::array<CharButton*, 3> modes {}, flags {};
    SynthKnob* rate = nullptr;
    Knob* beats = nullptr;
    std::array<SynthKnob*, 3> rest {};
};

class LfoPart final : public Part
{
public:
    explicit LfoPart (SynthLink s) : Part (s), graph (own (std::make_unique<ShapeEditor> (s, [this] { return which; }))), grid (own (std::make_unique<CharButton> ("GRID 8", "LFO grid")))
    {
        for (int i = 0; i < kSynthLfos; ++i)
        {
            auto* tab = &own (std::make_unique<SourceTab> (s, static_cast<ModSource> (static_cast<int> (ModSource::lfo1) + i), [this, i] { which = i; show(); }));
            tab->isShown = [this, i] { return which == i; };
            tabs[static_cast<std::size_t> (i)] = tab;
            children.push_back (std::make_unique<LfoControls> (s, i));
            addChildComponent (*children.back());
        }
        kind = chooser ("LFO source", 5, [this] { return synth.params().choice (at()); }, [this] (int i) { setKind (i); },
                        [this] { return juce::String (infoOf (at()).info.choices[static_cast<std::size_t> (synth.params().choice (at()))]); },
                        [this] { juce::PopupMenu m; const auto& names = infoOf (at()).info.choices; for (int i = 0; i < 5; ++i) m.addItem (names[static_cast<std::size_t> (i)], true, synth.params().choice (at()) == i, [this, i] { setKind (i); }); return m; });
        grid.edged = true;
        grid.onClick = [this]
        {
            juce::PopupMenu m;
            for (int n : { 1, 2, 3, 4, 6, 8, 12, 16, 24, 32 }) m.addItem (juce::String (n), true, shape().grid == n, [this, n] { synth.edit ("LFO grid", [&] (SynthParams& p) { p.shapes.write()[static_cast<std::size_t> (which)].grid = n; }); });
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (grid));
        };
        updaters.push_back ([this] { grid.setText ("GRID " + juce::String (shape().grid)); graph.repaint(); showSource(); });
        graph.live = [this]() -> std::optional<float>
        {
            const auto* m = synth.monitor();
            if (! synth.sounding() || synth.params().choice (at()) != 0) return {};
            return m->lfoPhase[static_cast<std::size_t> (which)].load (std::memory_order_relaxed);
        };
        animators.push_back ([this] { graph.animate(); meter (synth.sounding() ? synth.monitor()->lfoValue[static_cast<std::size_t> (which)].load (std::memory_order_relaxed) : 0.0f); });
        show();
    }
    void resized() override
    {
        groups = { { getLocalBounds(), {} } };
        auto r = getLocalBounds().reduced (6, 5);
        auto top = r.removeFromTop (22);
        for (std::size_t i = 0; i < tabs.size(); ++i) tabs[i]->setBounds (top.removeFromLeft (top.getWidth() / static_cast<int> (tabs.size() - i)));
        const auto bottom = r.removeFromBottom (54);
        for (auto& c : children) c->setBounds (bottom);
        auto side = r.removeFromBottom (20);
        kind.place (side.removeFromLeft (180));
        grid.setBounds (side.removeFromRight (76));
        level = side.reduced (10, 7);
        graph.setBounds (r.reduced (0, 4));
    }
    void paint (juce::Graphics& g) override
    {
        Part::paint (g);
        const auto& t = Theme::get();
        g.setColour (t.background);
        g.fillRect (level);
        g.setColour (t.second);
        g.fillRect (level.withWidth (juce::roundToInt (static_cast<float> (level.getWidth()) * value)));
    }

private:
    [[nodiscard]] int at() const { return syn::lfoAt (which, syn::lfo::kind); }
    [[nodiscard]] const SynthShape& shape() const { return (*synth.params().shapes)[static_cast<std::size_t> (which)]; }
    void setKind (int i) { synth.edit ("LFO source", [&] (SynthParams& p) { p[at()] = static_cast<float> (i); }); }
    void meter (float v) { if (std::abs (v - value) > 0.004f) { value = v; repaint (level); } }
    void showSource() { graph.setAlpha (synth.params().choice (at()) == 0 ? 1.0f : 0.35f); }
    void show()
    {
        graph.setTitle ("LFO " + juce::String (which + 1) + " shape");
        for (std::size_t i = 0; i < children.size(); ++i) children[i]->setVisible (static_cast<int> (i) == which);
        for (auto* t : tabs) if (t != nullptr) t->repaint();
        for (auto& u : updaters) u();
    }
    int which = 0;
    float value = 0;
    ShapeEditor& graph;
    CharButton& grid;
    Chooser kind {};
    juce::Rectangle<int> level;
    std::array<SourceTab*, kSynthLfos> tabs {};
};

/** How velocity and pitch modulate, the other sources, and how many notes sound. */
class VoicePart final : public Part
{
public:
    explicit VoicePart (SynthLink s) : Part (s), curve (own (std::make_unique<ShapeEditor> (s, [this] { return note ? kNoteShape : kVelocityShape; })))
    {
        const auto tab = [&] (ModSource m, std::function<void()> f = {}) { return &own (std::make_unique<SourceTab> (s, m, std::move (f))); };
        curves = { tab (ModSource::velocity, [this] { note = false; show(); }), tab (ModSource::note, [this] { note = true; show(); }) };
        curves[0]->isShown = [this] { return ! note; };
        curves[1]->isShown = [this] { return note; };
        others = { tab (ModSource::wheel), tab (ModSource::bend), tab (ModSource::random), tab (ModSource::alternate) };
        curve.live = [this]() -> std::optional<float>
        {
            if (! synth.sounding()) return {};
            const auto* m = synth.monitor();
            return (note ? m->note : m->velocity).load (std::memory_order_relaxed);
        };
        mono = &flag (syn::mono, "MONO");
        legato = &flag (syn::legato, "LEGATO");
        poly = &number (syn::poly, "POLY");
        animators.push_back ([this] { curve.animate(); });
        updaters.push_back ([this] { curve.repaint(); });
        show();
    }
    void resized() override
    {
        groups = { { getLocalBounds(), {} } };
        auto r = getLocalBounds().reduced (6, 5);
        auto top = r.removeFromTop (22);
        for (std::size_t i = 0; i < 2; ++i) curves[i]->setBounds (top.removeFromLeft (top.getWidth() / static_cast<int> (2 - i)));
        auto voicing = r.removeFromBottom (24);
        mono->setBounds (voicing.removeFromLeft (52).reduced (1, 2));
        legato->setBounds (voicing.removeFromLeft (66).reduced (1, 2));
        poly->setBounds (voicing.reduced (4, 2));
        auto more = r.removeFromBottom (24);
        for (std::size_t i = 0; i < 4; ++i) others[i]->setBounds (more.removeFromLeft (more.getWidth() / static_cast<int> (4 - i)));
        curve.setBounds (r.reduced (0, 4));
    }

private:
    void show() { curve.setTitle (note ? "Note curve" : "Velocity curve"); curve.repaint(); for (auto* c : curves) c->repaint(); }
    bool note = false;
    ShapeEditor& curve;
    std::array<SourceTab*, 2> curves {};
    std::array<SourceTab*, 4> others {};
    CharButton *mono = nullptr, *legato = nullptr;
    NumberField* poly = nullptr;
};

class KeysPart final : public Part
{
public:
    explicit KeysPart (SynthLink s)
        : Part (s), keys (own (std::make_unique<SynthKeyboard> (s))), pitch (own (std::make_unique<SynthWheel> (s, true))), modulation (own (std::make_unique<SynthWheel> (s, false)))
    {
        bends = { &number (syn::bendUp, "UP"), &number (syn::bendDown, "DN") };
        porta = { &knob (syn::glide, "PORTA"), &knob (syn::glideCurve, "CURVE") };
        flags = { &flag (syn::glideAlways, "ALWAYS"), &flag (syn::glideScaled, "SCALED") };
        animators.push_back ([this] { keys.animate(); pitch.animate(); modulation.animate(); });
    }
    void resized() override
    {
        groups = { { getLocalBounds(), {} } };
        auto r = getLocalBounds().reduced (6, 6);
        auto left = r.removeFromLeft (60);
        bends[0]->setBounds (left.removeFromTop (left.getHeight() / 2).withSizeKeepingCentre (58, 20));
        bends[1]->setBounds (left.withSizeKeepingCentre (58, 20));
        r.removeFromLeft (4);
        pitch.setBounds (r.removeFromLeft (24));
        r.removeFromLeft (6);
        modulation.setBounds (r.removeFromLeft (24));
        r.removeFromLeft (8);
        auto right = r.removeFromRight (190);
        r.removeFromRight (6);
        keys.setBounds (r);
        auto buttons = right.removeFromRight (74);
        flags[0]->setBounds (buttons.removeFromTop (buttons.getHeight() / 2).withSizeKeepingCentre (72, 20));
        flags[1]->setBounds (buttons.withSizeKeepingCentre (72, 20));
        row (right, { porta[0], porta[1] }, 54);
    }

private:
    SynthKeyboard& keys;
    SynthWheel &pitch, &modulation;
    std::array<NumberField*, 2> bends {};
    std::array<SynthKnob*, 2> porta {};
    std::array<CharButton*, 2> flags {};
};

/** The pages, the sound's name and the loudness. */
class HeadPart final : public Part
{
public:
    HeadPart (SynthLink s, std::function<SynthView::Page()> page, std::function<void (SynthView::Page)> show, std::function<void (int)> step, std::function<void()> menu, std::function<void()> save)
        : Part (s), back (own (std::make_unique<IconButton> (Icon::left, "Previous preset", [step] { step (-1); }))), on (own (std::make_unique<IconButton> (Icon::right, "Next preset", [step] { step (1); }))),
          store (own (std::make_unique<IconButton> (Icon::save, "Save as a preset", std::move (save)))), preset (own (std::make_unique<CharButton> ("Init", "Preset", std::move (menu))))
    {
        const std::array<const char*, 4> words { "OSC", "FX", "MATRIX", "GLOBAL" };
        const std::array<const char*, 4> names { "Oscillators page", "Effects page", "Matrix page", "Global page" };
        for (std::size_t i = 0; i < words.size(); ++i)
        {
            auto& b = own (std::make_unique<CharButton> (words[i], names[i], [show, i] { show (static_cast<SynthView::Page> (i)); }));
            b.edged = true;
            tabs[i] = &b;
            updaters.push_back ([&b, page, i] { b.setToggleState (static_cast<std::size_t> (page()) == i, juce::dontSendNotification); });
        }
        preset.edged = true;
        updaters.push_back ([this] { preset.setText (utf8 (synth.params().preset)); });
        master = &knob (syn::master, {});
    }
    void resized() override
    {
        auto r = getLocalBounds();
        for (auto* t : tabs) t->setBounds (r.removeFromLeft (92).reduced (2, 4));
        master->setBounds (r.removeFromRight (36));
        r.removeFromRight (62);
        store.setBounds (r.removeFromRight (30).reduced (2, 4));
        on.setBounds (r.removeFromRight (28).reduced (2, 4));
        back.setBounds (r.removeFromRight (28).reduced (2, 4));
        preset.setBounds (r.removeFromRight (280).reduced (2, 4));
    }
    void paint (juce::Graphics& g) override { small (g, "MASTER", master->getBounds().translated (-54, 0).withWidth (52), Theme::get().dim); }

private:
    std::array<CharButton*, 4> tabs {};
    IconButton &back, &on, &store;
    CharButton& preset;
    SynthKnob* master = nullptr;
};
}

// ---- The window ---------------------------------------------------------------------------------------------------------

SynthView::SynthView (Session& s, Id id) : synth { s, id }
{
    setTitle ("Synth");
    parts.push_back (std::make_unique<OscPage> (synth, [this] (int osc) { editWave (osc); }));
    parts.push_back (std::make_unique<FxPage> (synth));
    parts.push_back (std::make_unique<MatrixPage> (synth));
    parts.push_back (std::make_unique<GlobalPage> (synth));
    parts.push_back (std::make_unique<HeadPart> (synth, [this] { return page; }, [this] (Page p) { showPage (p); }, [this] (int by) { stepPreset (by); }, [this] { presetMenu(); }, [this] { savePreset(); }));
    parts.push_back (std::make_unique<MacroPart> (synth));
    parts.push_back (std::make_unique<EnvPart> (synth));
    parts.push_back (std::make_unique<LfoPart> (synth));
    parts.push_back (std::make_unique<VoicePart> (synth));
    parts.push_back (std::make_unique<KeysPart> (synth));
    for (auto& p : parts) addAndMakeVisible (*p);
    showPage (page);
    setSize (width, height);
    startTimerHz (30);
}
SynthView::~SynthView() = default;

void SynthView::refresh()
{
    for (auto& p : parts) p->refresh();
    if (editor != nullptr) editor->refresh();
}
void SynthView::showPage (Page p)
{
    page = p;
    editor = nullptr;
    for (std::size_t i = 0; i < 4; ++i) parts[i]->setVisible (i == static_cast<std::size_t> (p));
    refresh();
}
void SynthView::editWave (int osc)
{
    // It may be the editor's own button that asks.
    juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<SynthView> (this), osc]
    {
        if (safe == nullptr) return;
        safe->editor = nullptr;
        if (osc < 0) return;
        safe->editor = std::make_unique<WaveEditor> (safe->synth, osc, [safe] { if (safe != nullptr) safe->editWave (-1); });
        safe->addAndMakeVisible (*safe->editor);
        safe->resized();
    });
}
void SynthView::resized()
{
    auto r = getLocalBounds();
    parts[4]->setBounds (r.removeFromTop (36));
    r.removeFromTop (2);
    const auto top = r.removeFromTop (300);
    for (std::size_t i = 0; i < 4; ++i) parts[i]->setBounds (top);
    r.removeFromTop (kGap);
    auto middle = r.removeFromTop (212);
    if (editor != nullptr) editor->setBounds (top.getUnion (middle));
    parts[5]->setBounds (middle.removeFromLeft (96));
    middle.removeFromLeft (kGap);
    parts[6]->setBounds (middle.removeFromLeft (328));
    middle.removeFromLeft (kGap);
    parts[7]->setBounds (middle.removeFromLeft (424));
    middle.removeFromLeft (kGap);
    parts[8]->setBounds (middle);
    r.removeFromTop (kGap);
    parts[9]->setBounds (r);
}
void SynthView::paint (juce::Graphics& g) { g.fillAll (Theme::get().panel); }
void SynthView::timerCallback() { if (isShowing()) for (auto& p : parts) p->animate(); }

// ---- Modulators onto knobs

void SynthView::connect (ModSource source, int param) { if (infoOf (param).modulates()) Modulated::join (synth, source, param); }
bool SynthView::isInterestedInDragSource (const SourceDetails& d) { return d.description.toString().startsWith (kDragPrefix); }
void SynthView::aim (Modulated* m)
{
    if (auto* old = dynamic_cast<Modulated*> (aimed.getComponent())) { old->aimed = false; aimed->repaint(); }
    aimed = dynamic_cast<juce::Component*> (m);
    if (m != nullptr) { m->aimed = true; aimed->repaint(); }
}
void SynthView::itemDragMove (const SourceDetails& d)
{
    auto* m = dynamic_cast<Modulated*> (getComponentAt (d.localPosition));
    aim (m != nullptr && infoOf (m->param).modulates() ? m : nullptr);
}
void SynthView::itemDragExit (const SourceDetails&) { aim (nullptr); }
void SynthView::itemDropped (const SourceDetails& d)
{
    itemDragMove (d);
    const auto* m = dynamic_cast<Modulated*> (aimed.getComponent());
    const int param = m != nullptr ? m->param : -1;
    aim (nullptr);
    const auto key = d.description.toString().substring (kDragPrefix.length());
    for (int i = 1; param >= 0 && i < kModSources; ++i) if (key == modSources()[static_cast<std::size_t> (i)].first) connect (static_cast<ModSource> (i), param);
}

// ---- Presets

juce::Array<juce::File> SynthView::userPresets() const
{
    auto files = synth.session.presetsFolder.findChildFiles (juce::File::findFiles, true, "*.sonsynth");
    files.sort();
    return files;
}
void SynthView::load (const juce::String& name, const SynthParams& sound)
{
    synth.edit ("Preset " + name, [&] (SynthParams& p) { p = sound; p.preset = name.toStdString(); });
    synth.session.setStatus ("preset " + name);
}
void SynthView::stepPreset (int by)
{
    const auto files = userPresets();
    const int own = static_cast<int> (synthPresets().size()), count = own + files.size();
    const auto now = utf8 (synth.params().preset);
    int at = 0;
    for (int i = 0; i < count; ++i) if (now == (i < own ? juce::String (synthPresets()[static_cast<std::size_t> (i)].name) : files[i - own].getFileNameWithoutExtension())) at = i;
    at = (at + by + count) % count;
    if (at < own) { load (synthPresets()[static_cast<std::size_t> (at)].name, synthPresets()[static_cast<std::size_t> (at)].make()); return; }
    SynthParams sound;
    if (const auto r = projectFile::loadSynth (files[at - own], sound); r.failed()) synth.session.setStatus (r.getErrorMessage());
    else load (files[at - own].getFileNameWithoutExtension(), sound);
}
void SynthView::presetMenu()
{
    juce::PopupMenu m, part;
    juce::String category;
    const auto now = utf8 (synth.params().preset);
    const juce::Component::SafePointer<SynthView> safe (this);
    for (auto& p : synthPresets())
    {
        if (category != p.category) { if (part.getNumItems() > 0) m.addSubMenu (category, part); part.clear(); category = p.category; }
        (category.isEmpty() ? m : part).addItem (p.name, true, now == p.name, [safe, &p] { if (safe != nullptr) safe->load (p.name, p.make()); });
    }
    if (part.getNumItems() > 0) m.addSubMenu (category, part);
    m.addSectionHeader ("yours");
    const auto files = userPresets();
    for (auto& f : files)
        m.addItem (f.getFileNameWithoutExtension(), true, now == f.getFileNameWithoutExtension(), [safe, f]
        {
            SynthParams sound;
            if (safe == nullptr) return;
            if (const auto r = projectFile::loadSynth (f, sound); r.failed()) safe->synth.session.setStatus (r.getErrorMessage());
            else safe->load (f.getFileNameWithoutExtension(), sound);
        });
    m.addItem ("Save as...", [safe] { if (safe != nullptr) safe->savePreset(); });
    m.addItem ("Show the folder", [folder = synth.session.presetsFolder] { folder.createDirectory(); folder.revealToUser(); });
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (parts[4].get()));
}
void SynthView::savePreset()
{
    askForText ("Save the preset as", utf8 (synth.params().preset), [link = synth] (const juce::String& text)
    {
        const auto name = juce::File::createLegalFileName (text).trim();
        if (name.isEmpty()) return;
        const auto file = link.session.presetsFolder.getChildFile (name + ".sonsynth");
        const auto save = [link, file, name]
        {
            auto sound = link.params();
            sound.preset = name.toStdString();
            file.getParentDirectory().createDirectory();
            const auto r = projectFile::saveSynth (sound, file);
            if (r.wasOk()) link.edit ("Preset name", [&] (SynthParams& p) { p.preset = sound.preset; });
            link.session.setStatus (r.wasOk() ? "saved preset " + name : r.getErrorMessage());
        };
        if (! file.existsAsFile()) { save(); return; }
        juce::AlertWindow::showAsync (juce::MessageBoxOptions().withTitle ("Replace the preset \"" + name + "\"?").withMessage ("It has been saved before.").withButton ("Replace").withButton ("Cancel"), [save] (int button) { if (button == 1) save(); });
    });
}
} // namespace son
