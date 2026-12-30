#include "EqualizerPanel.h"
#include "EffectPresets.h"
#include "Effects.h"

namespace son
{
namespace
{
constexpr float kRange = 18.0f;                             // dB, up and down
constexpr const char* kKinds[] { "Low shelf", "Peak", "Peak", "Peak", "Peak", "Peak", "High shelf" };

float valueOf (const EffectSlot& s, int i) { return s.values[static_cast<std::size_t> (i)]; }
const ParamInfo& param (int i) { return effectInfo (EffectType::equalizer).params[static_cast<std::size_t> (i)]; }
void put (EffectSlot& s, int i, float v) { s.values[static_cast<std::size_t> (i)] = juce::jlimit (param (i).low, param (i).high, v); }
juce::String shortHz (double hz) { return hz >= 1000 ? juce::String (hz / 1000, hz < 9950 ? 1 : 0) + "k" : juce::String (juce::roundToInt (hz)); }
}

EffectSlot* findEffect (Project& p, Id track, Id slot)
{
    if (auto* t = p.editMixerTrack (track))
        for (auto& s : t->slots) if (s.id == slot && s.type != EffectType::none) return &s;
    return nullptr;
}
const EffectSlot* findEffect (const Project& p, Id track, Id slot)
{
    if (const auto* t = p.findMixerTrack (track))
        for (auto& s : t->slots) if (s.id == slot && s.type != EffectType::none) return &s;
    return nullptr;
}

void resetEqualizer (Session& session, Id track, Id slot)
{
    session.store.edit ("Reset equalizer", [&] (Project& p)
    {
        if (auto* s = findEffect (p, track, slot); s != nullptr && s->type == EffectType::equalizer) s->values = defaultValues (EffectType::equalizer);
    });
}

juce::Colour bandColour (int band)
{
    static constexpr std::array<juce::uint32, 7> colours { 0xffb48cff, 0xffeca6ce, 0xffff9b8a, 0xfff2dd8c, 0xff9fe0a4, 0xff5cc8d6, 0xff8fb8f5 };
    const juce::Colour c (colours[static_cast<std::size_t> (juce::jlimit (0, 6, band))]);
    return Theme::get().isPaper() ? c.withMultipliedBrightness (0.62f).withMultipliedSaturation (1.5f) : c;
}

// ---- The curve -----------------------------------------------------------------

EqualizerCurve::EqualizerCurve (Session& s, bool isBig) : session (s), big (isBig), work (TrackScope::size * 2)
{
    setTitle ("Equalizer curve");
    setTooltip ("Drag a number to move its band. The wheel changes its width, a double-click makes it flat.");
    startTimerHz (30);
}
EqualizerCurve::~EqualizerCurve() { watch (false); }

/** Another curve may show the same track, so only one that asked says it has seen enough; the other asks again at its next tick. */
void EqualizerCurve::watch (bool on)
{
    if (on || watching) session.watchTrackScope (trackId, on);
    watching = on;
}

void EqualizerCurve::setEffect (Id track, Id slot)
{
    if (trackId != track) { watch (false); levels.clear(); }
    trackId = track;
    slotId = slot;
    repaint();
}

// 0 dB lies in the middle of the component: the rulers above are as tall as the one below.
juce::Rectangle<int> EqualizerCurve::plot() const { return getLocalBounds().reduced (0, big ? 36 : 15).withTrimmedRight (big ? 30 : 22); }
float EqualizerCurve::xFor (double hz) const { const auto p = plot(); return static_cast<float> (p.getX()) + static_cast<float> (std::log (hz / 20.0) / std::log (1000.0)) * static_cast<float> (p.getWidth()); }
double EqualizerCurve::hzFor (float x) const { const auto p = plot(); return 20.0 * std::pow (1000.0, juce::jlimit (0.0, 1.0, static_cast<double> (x - static_cast<float> (p.getX())) / std::max (1, p.getWidth()))); }
float EqualizerCurve::yFor (float db) const { const auto p = plot().toFloat(); return p.getCentreY() - db / kRange * p.getHeight() / 2; }
float EqualizerCurve::dbFor (float y) const { const auto p = plot().toFloat(); return (p.getCentreY() - y) / std::max (1.0f, p.getHeight() / 2) * kRange; }

juce::Point<int> EqualizerCurve::handle (const EffectSlot& s, int i) const
{
    const auto area = plot().reduced (big ? 13 : 9);
    const bool cut = i >= kLowCut;
    const int hz = i == kLowCut ? static_cast<int> (eq::lowCut) : i == kHighCut ? static_cast<int> (eq::highCut) : kEqBands[static_cast<std::size_t> (i)].hz;
    const int y = cut ? area.getBottom() - area.getHeight() / 8 : juce::roundToInt (yFor (valueOf (s, kEqBands[static_cast<std::size_t> (i)].gain)));
    return { juce::jlimit (area.getX(), std::max (area.getX(), area.getRight()), juce::roundToInt (xFor (valueOf (s, hz)))), juce::jlimit (area.getY(), std::max (area.getY(), area.getBottom()), y) };
}

int EqualizerCurve::nearest (juce::Point<int> p) const
{
    const auto* s = effect();
    int best = -1, distance = big ? 20 : 15;
    for (int i = 0; s != nullptr && i < kHandles; ++i)
        if (const int d = handle (*s, i).getDistanceFrom (p); d < distance) { best = i; distance = d; }
    return best;
}

void EqualizerCurve::paintRulers (juce::Graphics& g, juce::Rectangle<int> p) const
{
    const auto& t = Theme::get();
    g.setFont (monoFont (big ? 6.6f : 5.4f));
    const auto block = [&] (double from, double to, const char* name, int y, int h, bool strong)
    {
        const int x0 = juce::roundToInt (xFor (from)), x1 = juce::roundToInt (xFor (std::min (20000.0, to)));
        const juce::Rectangle<int> r (x0 + 1, y, x1 - x0 - 2, h);
        g.setColour (strong ? t.background.interpolatedWith (t.accent, 0.34f) : t.line);
        g.fillRect (r);
        if (juce::String (name).length() * (big ? 7 : 6) > r.getWidth()) return;
        g.setColour (t.text);
        g.drawText (name, r, juce::Justification::centred, false);
    };
    if (big)
    {
        static constexpr const char* octaves[] { "C1", "C2", "C3", "C4", "C5", "C6", "C7", "C8", "C9" };
        block (20, 32.7, "", 0, 15, false);
        for (int i = 0; i < 9; ++i) block (32.7 * (1 << i), 32.7 * (2 << i), octaves[i], 0, 15, false);
    }
    struct Region { double from, to; const char* large; const char* small; };
    for (auto& r : { Region { 20, 40, "", "" }, { 40, 78, "SUB", "SUB" }, { 78, 240, "BASS", "BASS" }, { 240, 490, "LOW MID", "LOW" }, { 490, 1950, "MID", "MID" },
                     { 1950, 3900, "HIGH MID", "HI" }, { 3900, 5800, "PRES", "" }, { 5800, 20000, "TREBLE", "TREB" } })
        block (r.from, r.to, big ? r.large : r.small, big ? 17 : 0, big ? 16 : 13, r.from == 490);
    g.setColour (t.dim);
    for (double hz : { 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0 })
    {
        if (! big && (hz == 50.0 || hz == 200.0 || hz == 500.0 || hz == 2000.0 || hz == 5000.0)) continue;
        g.drawText (shortHz (hz), juce::Rectangle<int> (40, 13).withCentre ({ juce::roundToInt (xFor (hz)), p.getBottom() + 8 }), juce::Justification::centred, false);
    }
    for (int db = -18; db <= 18; db += big ? 6 : 9)
        g.drawText ((db > 0 ? "+" : "") + juce::String (db), p.getRight() + 3, juce::jlimit (p.getY(), p.getBottom() - 11, juce::roundToInt (yFor (static_cast<float> (db))) - 6), 28, 12, juce::Justification::centredLeft, false);
}

void EqualizerCurve::paint (juce::Graphics& g)
{
    const auto& t = Theme::get();
    const auto p = plot();
    const auto* s = effect();
    if (p.isEmpty()) return;
    g.setColour (t.background);
    g.fillRect (p);
    for (int decade : { 10, 100, 1000, 10000 })
        for (int k = 1; k < 10; ++k)
        {
            const int hz = decade * k;
            if (hz <= 20 || hz >= 20000) continue;
            g.setColour (t.line.withMultipliedAlpha (k == 1 || k == 2 || k == 5 ? 0.95f : 0.4f));
            g.fillRect (juce::roundToInt (xFor (hz)), p.getY(), 1, p.getHeight());
        }
    for (int db = -18; db <= 18; db += big ? 3 : 6)
    {
        g.setColour (db == 0 ? t.line.interpolatedWith (t.accent, 0.3f) : t.line.withMultipliedAlpha (db % 6 == 0 ? 0.95f : 0.4f));
        g.fillRect (p.getX(), std::min (p.getBottom() - 1, juce::roundToInt (yFor (static_cast<float> (db)))), p.getWidth(), 1);
    }
    paintRulers (g, p);
    if (s == nullptr) return;

    const juce::Graphics::ScopedSaveState saved (g);
    g.reduceClipRegion (p);
    if (lit && static_cast<int> (levels.size()) == p.getWidth())
    {
        std::vector<Column> columns;
        columns.reserve (levels.size());
        const float floor = static_cast<float> (p.getBottom()) + 6;
        for (float level : levels) columns.push_back ({ static_cast<float> (p.getBottom()) + 2 - level * static_cast<float> (p.getHeight()), floor });
        drawWave (g, p.getX(), floor, columns, { t.accent, 1.0f, 0.25f });
    }
    juce::Path line;
    const double rate = session.sampleRate();
    for (int x = 0; x <= p.getWidth(); x += 2)
    {
        const float px = static_cast<float> (p.getX() + x), y = juce::jlimit (static_cast<float> (p.getY()) - 8, static_cast<float> (p.getBottom()) + 8, yFor (equalizerGainDb (s->values, hzFor (px), rate)));
        x == 0 ? line.startNewSubPath (px, y) : line.lineTo (px, y);
    }
    drawTrace (g, line, line, { s->bypass ? t.dim : t.text, big ? 2.0f : 1.6f, 0.0f, ! s->bypass });

    const int radius = big ? 12 : 8;
    for (int pass : { 0, 1 })                               // the chosen one lies on top
        for (int i = 0; i < kHandles; ++i)
        {
            if ((i == chosen) != (pass == 1)) continue;
            const bool cut = i >= kLowCut, hot = i == held || i == hover;
            const auto colour = cut ? t.dim : bandColour (i);
            const auto circle = juce::Rectangle<int> (2 * radius, 2 * radius).withCentre (handle (*s, i)).toFloat().reduced (cut ? 2.0f : 0.0f);
            if (hot || i == chosen) for (float out : { 6.0f, 4.0f, 2.0f }) { g.setColour (colour.withAlpha (0.14f)); g.fillEllipse (circle.expanded (out)); }
            g.setColour (hot || i == chosen ? colour : t.background.interpolatedWith (colour, 0.22f));
            g.fillEllipse (circle);
            g.setColour (hot ? t.text : colour);
            g.drawEllipse (circle.reduced (0.6f), big ? 1.6f : 1.2f);
            drawBold (g, cut ? (i == kLowCut ? "<" : ">") : juce::String (i + 1), circle.expanded (4).toNearestInt(), hot || i == chosen ? t.background : colour, juce::Justification::centred, big ? 7.6f : 6.4f);
        }
}

void EqualizerCurve::timerCallback()
{
    const bool showing = isShowing() && slotId != 0;
    watch (showing);
    if (! showing || ! session.readTrackScope (trackId, latest)) return;
    const auto width = static_cast<std::size_t> (std::max (0, plot().getWidth()));
    if (levels.size() != width) levels.assign (width, 0.0f);
    if (width == 0) return;
    std::fill (work.begin(), work.end(), 0.0f);
    std::copy (latest.begin(), latest.end(), work.begin());
    window.multiplyWithWindowingTable (work.data(), TrackScope::size);
    fft.performFrequencyOnlyForwardTransform (work.data(), true);
    const double perBin = session.sampleRate() / TrackScope::size;
    const auto at = [&] (double bin) { const auto k = static_cast<std::size_t> (juce::jlimit (0.0, TrackScope::size / 2.0 - 2.0, bin)); const auto f = static_cast<float> (std::min (1.0, bin - static_cast<double> (k))); return work[k] * (1 - f) + work[k + 1] * f; };
    bool any = false;
    for (std::size_t i = 0; i < width; ++i)
    {
        const double from = 20.0 * std::pow (1000.0, static_cast<double> (i) / static_cast<double> (width)), to = 20.0 * std::pow (1000.0, static_cast<double> (i + 1) / static_cast<double> (width));
        float loudest = at (from / perBin);
        for (double bin = std::ceil (from / perBin); bin < to / perBin; bin += 1.0) loudest = std::max (loudest, at (bin));
        // Music falls off towards the top; three decibels an octave make it look level.
        const float db = juce::Decibels::gainToDecibels (loudest / (TrackScope::size * 0.25f), -100.0f) + 3.0f * static_cast<float> (std::log2 (from / 1000.0));
        const float now = juce::jlimit (0.0f, 1.0f, (db + 78.0f) / 78.0f);
        levels[i] = now > levels[i] ? levels[i] + (now - levels[i]) * 0.7f : std::max (now, levels[i] - 0.03f);
        any = any || levels[i] > 0.002f;
    }
    if (any || lit) repaint();
    lit = any;
}

void EqualizerCurve::edit (const std::function<void (EffectSlot&)>& change)
{
    session.store.edit ("Equalizer", [&] (Project& p) { if (auto* s = findEffect (p, trackId, slotId)) change (*s); });
}

void EqualizerCurve::mouseMove (const juce::MouseEvent& e) { if (const int n = nearest (e.getPosition()); n != hover) { hover = n; repaint(); } }

void EqualizerCurve::mouseDown (const juce::MouseEvent& e)
{
    held = nearest (e.getPosition());
    if (held < 0) return;
    grab = e.getPosition() - handle (*effect(), held);
    if (held < kLowCut && std::exchange (chosen, held) != held && onChoose) onChoose();
    session.store.beginGesture ("Equalizer");
    repaint();
}

void EqualizerCurve::mouseDrag (const juce::MouseEvent& e)
{
    if (held < 0 || ! e.mouseWasDraggedSinceMouseDown()) return;
    const auto at = (e.getPosition() - grab).toFloat();
    edit ([&] (EffectSlot& s)
    {
        const auto hz = static_cast<float> (hzFor (at.x));
        if (held == kLowCut) put (s, eq::lowCut, hz);
        else if (held == kHighCut) put (s, eq::highCut, hz);
        else
        {
            const auto& b = kEqBands[static_cast<std::size_t> (held)];
            put (s, b.hz, hz);
            const float db = dbFor (at.y);
            put (s, b.gain, std::abs (db) < 0.25f ? 0.0f : db);         // flat is easy to find again
        }
    });
}
void EqualizerCurve::mouseUp (const juce::MouseEvent&) { if (std::exchange (held, -1) >= 0) session.store.endGesture(); repaint(); }

void EqualizerCurve::mouseDoubleClick (const juce::MouseEvent& e)
{
    const int i = nearest (e.getPosition());
    if (i < 0) return;
    edit ([&] (EffectSlot& s)
    {
        const auto back = [&] (int k) { if (k >= 0) put (s, k, param (k).initial); };
        if (i >= kLowCut) { back (i == kLowCut ? static_cast<int> (eq::lowCut) : static_cast<int> (eq::highCut)); return; }
        const auto& b = kEqBands[static_cast<std::size_t> (i)];
        for (int k : { b.hz, b.gain, b.q }) back (k);
    });
}

void EqualizerCurve::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    const int i = nearest (e.getPosition());
    const int q = i >= 0 && i < kLowCut ? kEqBands[static_cast<std::size_t> (i)].q : -1;
    if (q < 0) { Component::mouseWheelMove (e, w); return; }
    edit ([&] (EffectSlot& s) { put (s, q, valueOf (s, q) * std::exp2 (w.deltaY)); });
}

// ---- The window --------------------------------------------------------------------

/** A band's level: up and down from the middle. */
class EqualizerPanel::Level final : public BoundSlider
{
public:
    Level (const juce::String& name, int bandIndex) : BoundSlider (juce::Slider::LinearVertical), band (bandIndex)
    {
        setTitle (name);
        setRange (-kRange, kRange);
        setDoubleClickReturnValue (true, 0.0);
        textFromValueFunction = [] (double v) { return formatValue (param (eq::aGain), v); };
        setSliderSnapsToMousePosition (false);
        setVelocityModeParameters (0.4, 1, 0.0, true, juce::ModifierKeys::shiftModifier);
        setWantsKeyboardFocus (true);
    }
    void paint (juce::Graphics& g) override
    {
        const auto& t = Theme::get();
        const auto r = getLocalBounds();
        const int at = juce::roundToInt (getPositionOfValue (getValue())), zero = juce::roundToInt (getPositionOfValue (0.0));
        const auto colour = band < 7 ? bandColour (band) : t.text;
        g.setColour (t.line);
        g.fillRect (r.withSizeKeepingCentre (2, r.getHeight() - 8));
        g.setColour (t.dim);
        g.fillRect (r.getCentreX() - 8, zero, 16, 1);
        g.setColour (colour.withAlpha (0.8f));
        g.fillRect (r.getCentreX() - 1, std::min (at, zero), 2, std::abs (at - zero));
        const auto thumb = juce::Rectangle<int> (22, 10).withCentre ({ r.getCentreX(), juce::jlimit (6, std::max (6, r.getHeight() - 6), at) });
        drawThumb (g, thumb, colour);
        if (hasKeyboardFocus (false) || isMouseOverOrDragging()) { g.setColour (t.text); g.drawRect (thumb); }
    }

private:
    const int band;
};

EqualizerPanel::EqualizerPanel (Session& s)
    : Panel ("Equalizer", Icon::mixer), session (s), curve (s, true),
      presets ("PRESETS", "Choose or save a preset", [this]
      {
          if (effect() != nullptr) effectPresetFiles::menu (session, trackId, slotId, presets).showMenuAsync (juce::PopupMenu::Options().withTargetComponent (presets));
      }),
      bypass ("BYPASS", "Bypass the equalizer", [this] { session.store.edit ("Bypass effect", [this] (Project& p) { if (auto* x = findEffect (p, trackId, slotId)) x->bypass = ! x->bypass; }); }),
      reset ("RESET", "Make every band flat", [this] { resetEqualizer (session, trackId, slotId); })
{
    minimumWidth = 720;
    minimumHeight = 460;
    const auto add = [this] (std::unique_ptr<BoundSlider> c, const juce::String& name, int index)
    {
        c->bind (session, name, [this, index] { const auto* x = effect(); return x == nullptr ? 0.0 : static_cast<double> (index < 0 ? x->mix : valueOf (*x, index)); },
                 [this, index] (Project& p, double v) { if (auto* x = findEffect (p, trackId, slotId)) { if (index < 0) x->mix = static_cast<float> (v); else put (*x, index, static_cast<float> (v)); } });
        addAndMakeVisible (*c);
        controls.emplace_back (std::move (c), index);
    };
    for (int i = 0; i < 7; ++i)
    {
        const auto n = static_cast<std::size_t> (i);
        const auto& b = kEqBands[n];
        const auto name = [] (int k) { return "Equalizer " + juce::String (param (k).label).toLowerCase(); };
        auto level = std::make_unique<Level> (name (b.gain), i);
        levels[n] = level.get();
        add (std::move (level), name (b.gain), b.gain);
        const auto knob = [&] (int k)
        {
            auto made = std::make_unique<Knob> (name (k), param (k).low, param (k).high, param (k).initial, [k] (double v) { return formatValue (param (k), v); });
            made->setSkewFactorFromMidPoint (param (k).middle);
            made->colour = [i] { return bandColour (i); };
            auto* raw = made.get();
            add (std::move (made), name (k), k);
            return raw;
        };
        frequencies[n] = knob (b.hz);
        if (b.q >= 0) widths[n] = knob (b.q);
    }
    auto level = std::make_unique<Level> ("Equalizer main level", 7);
    levels[7] = level.get();
    add (std::move (level), "Equalizer main level", eq::output);
    int n = 0;
    for (int k : { static_cast<int> (eq::lowCut), static_cast<int> (eq::highCut), -1 })
    {
        const auto label = k < 0 ? juce::String ("Mix") : juce::String (param (k).label);
        auto made = k < 0 ? std::make_unique<LineSlider> (label, 0.0, 1.0, 1.0, formatPercent)
                          : std::make_unique<LineSlider> (label, param (k).low, param (k).high, param (k).initial, [k] (double v) { return formatValue (param (k), v); });
        if (k >= 0) made->setSkewFactorFromMidPoint (param (k).middle);
        lines[static_cast<std::size_t> (n++)] = made.get();
        add (std::move (made), k < 0 ? "Effect mix" : "Equalizer " + label.toLowerCase(), k);
    }
    for (auto* b : { &presets, &bypass, &reset }) { b->edged = true; addAndMakeVisible (b); }
    curve.onChoose = [this] { repaint(); };
    addAndMakeVisible (curve);
    session.addListener (this);
    projectChanged();
}
EqualizerPanel::~EqualizerPanel() { session.removeListener (this); }

void EqualizerPanel::edit (Id track, Id slot)
{
    trackId = track;
    slotId = slot;
    aim();
    projectChanged();
}

void EqualizerPanel::aim()
{
    curve.setEffect (trackId, slotId);
    for (auto& [c, index] : controls) c->setTarget (session, { slotId, index < 0 ? "mix" : param (index).key });
}

/** Opened without one, or its own was removed: takes one of the selected track, then any other. */
void EqualizerPanel::findOne()
{
    const auto& mixer = session.project().mixer;
    for (bool selected : { true, false })
        for (auto& t : mixer)
            if (! selected || t->id == session.mixerTrack())
                for (auto& s : t->slots) if (s.type == EffectType::equalizer) { trackId = t->id; slotId = s.id; aim(); return; }
    if (slotId != 0) { trackId = slotId = 0; aim(); }
}

void EqualizerPanel::projectChanged()
{
    if (! isVisible()) return;
    if (const auto* s = effect(); s == nullptr || s->type != EffectType::equalizer) findOne();
    const auto* s = effect();
    const auto* t = session.project().findMixerTrack (trackId);
    setPanelTitle (t != nullptr && s != nullptr ? "Equalizer - " + juce::String::fromUTF8 (t->name.c_str()) : juce::String ("Equalizer"));
    for (auto& [c, index] : controls) { c->setVisible (s != nullptr); c->refresh(); }
    for (auto* c : std::initializer_list<juce::Component*> { &curve, &presets, &bypass, &reset }) c->setVisible (s != nullptr);
    if (s != nullptr) bypass.setToggleState (s->bypass, juce::dontSendNotification);
    repaint();
}

namespace { constexpr int kLevelHeight = 136; }

void EqualizerPanel::resized()
{
    auto bar = titleArea();
    reset.setBounds (bar.removeFromRight (reset.idealWidth()));
    bypass.setBounds (bar.removeFromRight (bypass.idealWidth()).translated (-4, 0));
    presets.setBounds (bar.removeFromRight (presets.idealWidth()).translated (-8, 0));
    auto r = content();
    auto right = side();
    r.removeFromRight (right.getWidth() + 12);
    curve.setBounds (r);
    auto columns = right.removeFromTop (18 + kLevelHeight + 18 + 2 * 36).withTrimmedTop (18);
    for (int i = 0; i < 8; ++i)
    {
        const auto n = static_cast<std::size_t> (i);
        auto c = columns.removeFromLeft (45);
        levels[n]->setBounds (c.removeFromTop (kLevelHeight).reduced (8, 0));
        c.removeFromTop (18);
        auto top = c.removeFromTop (36);
        if (i == 7) break;
        frequencies[n]->setBounds (top.withSizeKeepingCentre (32, 32));
        if (widths[n] != nullptr) widths[n]->setBounds (c.removeFromTop (36).withSizeKeepingCentre (32, 32));
    }
    auto bottom = right.removeFromBottom (3 * 22);
    for (auto* l : lines) l->setBounds (bottom.removeFromTop (22));
}

void EqualizerPanel::paint (juce::Graphics& g)
{
    Panel::paint (g);
    const auto& t = Theme::get();
    const auto* s = effect();
    if (s == nullptr) { drawText (g, "Add an equalizer to a mixer track to see it here.", content(), t.dim, juce::Justification::centred); return; }
    auto r = side();
    const auto small = [&] (const juce::String& text, juce::Rectangle<int> at, juce::Colour c) { g.setFont (monoFont (6.4f)); g.setColour (c); g.drawText (text, at, juce::Justification::centred, false); };
    for (int i = 0; i < 8; ++i)
    {
        const juce::Rectangle<int> c (r.getX() + i * 45, r.getY(), 45, r.getHeight());
        if (i < 7) drawBold (g, juce::String (i + 1), c.withHeight (18), bandColour (i), juce::Justification::centred);
        else small ("MAIN", c.withHeight (18), t.text);
        const float db = valueOf (*s, i < 7 ? kEqBands[static_cast<std::size_t> (i)].gain : static_cast<int> (eq::output));
        small ((db > 0.05f ? "+" : "") + juce::String (db, 1), c.withY (r.getY() + 18 + kLevelHeight).withHeight (18), t.text);
        if (i < 7) continue;
        small ("FREQ", c.withY (r.getY() + 36 + kLevelHeight).withHeight (36), t.dim);
        small ("WIDTH", c.withY (r.getY() + 72 + kLevelHeight).withHeight (36), t.dim);
    }
    r.removeFromTop (36 + kLevelHeight + 72 + 6);
    r.removeFromBottom (3 * 22 + 6);
    g.setColour (t.line);
    g.fillRect (r.getX(), r.getY(), r.getWidth(), 1);
    g.fillRect (r.getX(), r.getBottom(), r.getWidth(), 1);
    r.reduce (0, 5);
    const int height = std::min (21, r.getHeight() / 7);
    if (height < 14) return;
    for (int i = 0; i < 7; ++i)
    {
        auto row = r.removeFromTop (height);
        const auto& b = kEqBands[static_cast<std::size_t> (i)];
        if (i == curve.chosen) { g.setColour (t.raised.interpolatedWith (t.accent, 0.09f)); g.fillRect (row); }
        drawBold (g, juce::String (i + 1), row.removeFromLeft (22).withTrimmedLeft (6), bandColour (i));
        drawText (g, formatValue (param (b.gain), valueOf (*s, b.gain)), row.removeFromRight (74).withTrimmedRight (6), t.dim, juce::Justification::centredRight);
        drawText (g, formatValue (param (b.hz), valueOf (*s, b.hz)), row.removeFromRight (80), t.dim, juce::Justification::centredRight);
        drawText (g, kKinds[i], row, t.text);
    }
}
} // namespace son
