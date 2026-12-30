#include "InstrumentPanel.h"
#include "../Mixer/MixerPanel.h"
#include "Dragging.h"
#include "EnvelopeGraph.h"
#include "SynthView.h"

namespace son
{
namespace
{
juce::String utf8 (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }
juce::String formatHz (double v) { return v >= 1000 ? juce::String (v / 1000, 2) + "kHz" : juce::String (v, v < 20 ? 1 : 0) + "Hz"; }
juce::String formatSemis (double v) { return (v > 0 ? "+" : "") + juce::String (v, std::abs (v - std::round (v)) < 0.005 ? 0 : 1) + "st"; }
juce::String formatCents (double v) { return (v > 0 ? "+" : "") + juce::String (v, 0) + "ct"; }
juce::String formatAmount (double v) { return (v > 0 ? "+" : "") + juce::String (juce::roundToInt (v * 100)) + "%"; }

/** One wave of an oscillator, -1 to 1, for a phase of 0 to 1. */
float shapeAt (Wave shape, float phase)
{
    switch (shape)
    {
        case Wave::sine: return std::sin (phase * juce::MathConstants<float>::twoPi);
        case Wave::triangle: return phase < 0.25f ? phase * 4 : phase < 0.75f ? 2 - phase * 4 : phase * 4 - 4;
        case Wave::saw: return phase * 2 - 1;
        case Wave::square: return phase < 0.5f ? 1.0f : -1.0f;
        case Wave::noise: return static_cast<float> (scramble (juce::roundToInt (phase * 97.0f), 7, 3) % 2001) / 1000.0f - 1.0f;
    }
    return 0;
}

/** A light and a few words that switch something on or off. */
class Switch final : public juce::Button
{
public:
    Switch (const juce::String& words, std::function<void()> action) : juce::Button (words) { setTitle (words); onClick = std::move (action); }
    void paintButton (juce::Graphics& g, bool over, bool) override
    {
        const auto& t = Theme::get();
        const auto light = getLocalBounds().withWidth (16).withSizeKeepingCentre (8, 8).toFloat();
        const bool on = getToggleState();
        drawLamp (g, light, on, t.accent);
        if (hasKeyboardFocus (false)) { g.setColour (t.text); g.drawEllipse (light.expanded (2.0f), 1.0f); }
        drawText (g, getName(), getLocalBounds().withTrimmedLeft (21), on || over ? t.text : t.dim);
    }
};
}

// ---- Shared by the pages -----------------------------------------------------------

/** Controls for one channel. They look the channel up each time, so they survive undo and redo. */
class InstrumentPanel::Controls : public juce::Component
{
public:
    Controls (InstrumentPanel& p) : panel (p), session (p.session), id (p.session.channel()) {}
    virtual void layout (int width) { setSize (width, getHeight()); }
    virtual void refresh() { if (channel() != nullptr) for (auto& u : updaters) u(); repaint(); }

protected:
    using Field = std::function<float& (Channel&)>;
    [[nodiscard]] const Channel* channel() const { return session.project().findChannel (id); }
    [[nodiscard]] float read (const Field& f) const { if (const auto* c = channel()) { auto copy = *c; return f (copy); } return 0.0f; }
    void edit (const juce::String& what, const std::function<void (Channel&)>& change)
    {
        session.store.edit (what.toStdString(), [&] (Project& p) { if (auto* c = p.editChannel (id)) change (*c); });
    }

    void bind (BoundSlider& s, const juce::String& name, double middle, Field field, const char* key, std::function<void (Channel&)> touched)
    {
        if (middle > s.getMinimum()) s.setSkewFactorFromMidPoint (middle);
        s.bind (session, name, [this, field] { return static_cast<double> (read (field)); },
                [channelId = id, field, touched = std::move (touched)] (Project& p, double v)
                {
                    auto* c = p.editChannel (channelId);
                    if (c == nullptr) return;
                    field (*c) = static_cast<float> (v);
                    if (touched) touched (*c);
                });
        if (key != nullptr) s.setTarget (session, { id, key });
        updaters.push_back ([&s] { s.refresh(); });
    }
    /** `touched` runs in the same edit as every change of the value. */
    Knob& knob (const juce::String& label, const juce::String& name, double low, double high, double reset, double middle, std::function<juce::String (double)> format, Field field, const char* key = nullptr, std::function<void (Channel&)> touched = {})
    {
        auto& k = own (std::make_unique<Knob> (name, low, high, reset, std::move (format), label));
        bind (k, name, middle, std::move (field), key, std::move (touched));
        return k;
    }
    Switch& toggle (const juce::String& words, std::function<bool& (Channel&)> field)
    {
        auto& b = own (std::make_unique<Switch> (words, [this, words, field] { edit (words, [&] (Channel& c) { field (c) = ! field (c); }); }));
        updaters.push_back ([this, &b, field] { auto copy = *channel(); b.setToggleState (field (copy), juce::dontSendNotification); });
        return b;
    }
    CharButton& choice (const juce::String& name, std::vector<juce::String> names, std::function<int (const Channel&)> get, std::function<void (Channel&, int)> set)
    {
        auto& b = own (std::make_unique<CharButton> ("", name));
        b.onClick = [this, &b, names, get, set, name]
        {
            juce::PopupMenu m;
            const int now = get (*channel());
            for (int i = 0; i < static_cast<int> (names.size()); ++i)
                m.addItem (names[static_cast<std::size_t> (i)], true, i == now, [safe = juce::Component::SafePointer<Controls> (this), set, i, name] { if (safe != nullptr) safe->edit (name, [&] (Channel& c) { set (c, i); }); });
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (b));
        };
        updaters.push_back ([this, &b, names, get] { b.setText (names[static_cast<std::size_t> (get (*channel()))]); });
        return b;
    }
    static void quiet (Knob& k) { k.colour = [] { return Theme::get().second; }; }
    template <typename T> T& own (std::unique_ptr<T> c)
    {
        auto& ref = *c;
        addAndMakeVisible (ref);
        owned.push_back (std::move (c));
        return ref;
    }
    /** A framed area with a heading. The result is what is left inside. */
    static juce::Rectangle<int> inside (juce::Rectangle<int> r) { return r.reduced (8, 4).withTrimmedTop (20); }
    static void paintGroup (juce::Graphics& g, juce::Rectangle<int> r, const juce::String& heading)
    {
        const auto& t = Theme::get();
        g.setColour (t.panel.interpolatedWith (t.raised, 0.5f));
        g.fillRect (r);
        g.setColour (t.line);
        g.drawRect (r);
        drawText (g, heading, r.reduced (9, 0).withHeight (24), t.text);
    }
    static void row (juce::Rectangle<int> r, std::initializer_list<juce::Component*> list)
    {
        const int width = r.getWidth() / static_cast<int> (list.size());
        for (auto* c : list) c->setBounds (r.removeFromLeft (width).withSizeKeepingCentre (std::min (width, 46), std::min (r.getHeight(), 48)));
    }

    InstrumentPanel& panel;
    Session& session;
    const Id id;
    std::vector<std::function<void()>> updaters;

private:
    std::vector<std::unique_ptr<juce::Component>> owned;
};

// ---- The sound itself --------------------------------------------------------------------

/** The waveform the way it is heard, with what plays of it and its loop. Drag a marker to move it. */
class InstrumentPanel::Wave final : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    Wave (Session& s, Id channelId) : session (s), id (channelId)
    {
        setTitle ("Sample waveform");
        setTooltip ("Drag the markers to choose what plays. Click to hear the sound.");
        startTimerHz (30);
    }
    void paint (juce::Graphics& g) override
    {
        const auto& t = Theme::get();
        const auto* c = session.project().findChannel (id);
        drawWell (g, getLocalBounds());
        if (c == nullptr) return;
        const auto& p = c->sampler;
        const auto sample = session.samples.get (p.source);
        const auto name = Session::soundName (p.source);
        if (sample == nullptr || sample->size() == 0)
        {
            const bool loading = session.samples.status (p.source) == SampleLibrary::Status::loading;
            drawText (g, p.source.empty() ? juce::String ("Drop a sound here") : loading ? "Loading " + name + "..." : "Missing or unreadable: " + name,
                      getLocalBounds(), p.source.empty() || loading ? t.dim : t.warn, juce::Justification::centred);
            return;
        }
        if (sample != shown || static_cast<int> (columns.size()) != getWidth()) measure (*sample);
        shown = sample;
        const int width = getWidth(), middle = getHeight() / 2, reach = std::max (4, middle - 9);
        const float gain = p.normalized && sample->loudest > 0 ? 1.0f / sample->loudest : 1.0f;
        drawGrid (g, getLocalBounds().reduced (1), 8, 1);
        g.setColour (t.line);
        for (int side : { -1, 1 }) for (float level : { 1.0f, 0.5012f }) g.fillRect (1, middle + side * juce::roundToInt (level * static_cast<float> (reach)), width - 2, 1);
        g.setColour (t.accent.withAlpha (0.28f));
        g.fillRect (1, middle, width - 2, 1);
        // Drawn in stretches: what plays is bright, its loop cyan, the rest grey.
        const auto share = [&] (float v) { return juce::jlimit (0, width, juce::roundToInt (v * static_cast<float> (width))); };
        std::vector<int> ends { 0, share (p.start), share (p.end), width };
        if (p.loop) { ends.push_back (juce::jlimit (share (p.start), share (p.end), share (p.loopStart))); ends.push_back (juce::jlimit (share (p.start), share (p.end), share (p.loopEnd))); }
        std::sort (ends.begin(), ends.end());
        std::vector<Column> part;
        for (std::size_t k = 1; k < ends.size(); ++k)
        {
            const int from = ends[k - 1], to = ends[k];
            if (to <= from) continue;
            part.clear();
            for (int x = from; x < to; ++x)
            {
                const auto& peak = columns[static_cast<std::size_t> (p.reversed ? width - 1 - x : x)];
                const float high = std::min (1.0f, (p.inverted ? -peak.low : peak.high) * gain), low = std::max (-1.0f, (p.inverted ? -peak.high : peak.low) * gain);
                part.push_back ({ static_cast<float> (middle) - high * static_cast<float> (reach), static_cast<float> (middle) - low * static_cast<float> (reach) });
            }
            const bool plays = from >= share (p.start) && from < share (p.end), loops = p.loop && from >= share (p.loopStart) && from < share (p.loopEnd);
            drawWave (g, from, static_cast<float> (middle), part, { ! plays ? t.dim.withAlpha (0.45f) : loops ? t.second : t.accent, 1.1f, plays ? 0.26f : 0.12f, plays });
        }
        const float seconds = static_cast<float> (sample->size() / sample->sampleRate);
        g.setColour (t.text.withAlpha (0.7f));
        if (p.fadeIn > 0) g.drawLine (xFor (p.start), static_cast<float> (getHeight()), xFor (std::min (p.end, p.start + p.fadeIn / seconds)), 0.0f);
        if (p.fadeOut > 0) g.drawLine (xFor (std::max (p.start, p.end - p.fadeOut / seconds)), 0.0f, xFor (p.end), static_cast<float> (getHeight()));
        for (int i = 0; i < 4; ++i)
        {
            if (i >= 2 && ! p.loop) continue;
            const float x = xFor (value (p, i));
            g.setColour (i < 2 ? t.text : t.second);
            g.fillRect (juce::Rectangle<float> (x - 1, 0, 2, static_cast<float> (getHeight())));
            const bool opens = i % 2 == 0;
            juce::Path flag;
            const float tip = opens ? x + 10 : x - 10, y = i < 2 ? 0.0f : static_cast<float> (getHeight()), down = i < 2 ? 10.0f : -10.0f;
            flag.addTriangle (x, y, tip, y, x, y + down);
            g.fillPath (flag);
        }
        if (progress >= 0 && ! p.reversed) { g.setColour (t.text); g.fillRect (juce::roundToInt (progress * static_cast<float> (width)), 0, 1, getHeight()); }
        g.setFont (monoFont (6.0f));
        g.setColour (t.dim);
        const auto label = [&] (const juce::String& text, int x, int y, juce::Justification j) { g.drawText (text, x, y, 60, 11, j, false); };
        label ("0 dB", 5, middle - reach - 1, juce::Justification::centredLeft);
        if (reach > 44) label ("-6", 5, middle - reach / 2 - 12, juce::Justification::centredLeft);
        for (int i = 2; i < 8; i += 2) label (juce::String (seconds * static_cast<float> (i) / 8.0f, seconds < 1 ? 2 : 1) + "s", i * width / 8 + 3, getHeight() - 12, juce::Justification::centredLeft);
    }
    void mouseMove (const juce::MouseEvent& e) override { setMouseCursor (nearest (e.x) >= 0 ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::NormalCursor); }
    void mouseDown (const juce::MouseEvent& e) override
    {
        held = nearest (e.x);
        if (held >= 0) { session.store.beginGesture ("Sample markers"); return; }
        if (const auto* c = session.project().findChannel (id)) playing ? session.stopPreview() : session.preview (c->sampler.source);
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (held < 0) return;
        const float at = juce::jlimit (0.0f, 1.0f, static_cast<float> (e.x) / static_cast<float> (std::max (1, getWidth())));
        session.store.edit ("Sample markers", [&] (Project& p)
        {
            auto* c = p.editChannel (id);
            if (c == nullptr) return;
            auto& s = c->sampler;
            constexpr float least = 0.005f;
            if (held == 0) s.start = std::min (at, s.end - least);
            if (held == 1) s.end = std::max (at, s.start + least);
            if (held == 2) s.loopStart = std::min (at, s.loopEnd - least);
            if (held == 3) s.loopEnd = std::max (at, s.loopStart + least);
        });
    }
    void mouseUp (const juce::MouseEvent&) override { if (std::exchange (held, -1) >= 0) session.store.endGesture(); }

private:
    [[nodiscard]] static float value (const SamplerParams& p, int i) { return i == 0 ? p.start : i == 1 ? p.end : i == 2 ? p.loopStart : p.loopEnd; }
    [[nodiscard]] float xFor (float share) const { return juce::jlimit (1.0f, static_cast<float> (getWidth()) - 1.0f, share * static_cast<float> (getWidth())); }
    [[nodiscard]] int nearest (int x) const
    {
        const auto* c = session.project().findChannel (id);
        int best = -1;
        float distance = 8;
        for (int i = 0; c != nullptr && ! c->sampler.source.empty() && i < (c->sampler.loop ? 4 : 2); ++i)
            if (const float d = std::abs (xFor (value (c->sampler, i)) - static_cast<float> (x)); d < distance) { best = i; distance = d; }
        return best;
    }
    void measure (const SampleData& s)
    {
        columns.assign (static_cast<std::size_t> (std::max (1, getWidth())), {});
        const auto count = static_cast<std::int64_t> (columns.size()), size = static_cast<std::int64_t> (s.size());
        const bool coarse = size / count > 2 * SampleData::peakFrames && ! s.peaks.empty();
        const auto cells = coarse ? static_cast<std::int64_t> (s.peaks.size()) : size;
        for (std::int64_t x = 0; x < count; ++x)
        {
            auto& out = columns[static_cast<std::size_t> (x)];
            const auto from = x * cells / count, to = std::min (cells, std::max (from + 1, (x + 1) * cells / count));
            for (auto k = from; k < to; ++k)
            {
                const auto i = static_cast<std::size_t> (k);
                out.low = std::min (out.low, coarse ? s.peaks[i].low : std::min (s.left[i], s.right.empty() ? s.left[i] : s.right[i]));
                out.high = std::max (out.high, coarse ? s.peaks[i].high : std::max (s.left[i], s.right.empty() ? s.left[i] : s.right[i]));
            }
        }
    }
    void timerCallback() override
    {
        const auto* c = session.project().findChannel (id);
        if (c == nullptr) return;
        // The preview may be of another sound, started in the browser.
        const float now = session.previewSource() == c->sampler.source ? session.previewProgress() : -1.0f;
        playing = now >= 0;
        if (now != progress) { progress = now; repaint(); }
        if (shown == nullptr && session.samples.get (c->sampler.source) != nullptr) repaint();
    }
    Session& session;
    const Id id;
    SamplePtr shown;
    std::vector<SampleData::Peak> columns;
    int held = -1;
    float progress = -1;
    bool playing = false;
};

class InstrumentPanel::SoundPage final : public Controls
{
public:
    explicit SoundPage (InstrumentPanel& p)
        : Controls (p), load (own (std::make_unique<IconButton> (Icon::folder, "Load a sample", [this] { panel.browse(); }))),
          hear (own (std::make_unique<IconButton> (Icon::speaker, "Hear the sound", [this] { if (channel() != nullptr) session.preview (channel()->sampler.source); }))),
          wave (own (std::make_unique<Wave> (p.session, id)))
    {
        const auto share = [] (double v) { return juce::String (v * 100.0, 1) + "%"; };
        playback = { &knob ("START", "Sample start", 0, 0.995, 0, 0, share, [] (Channel& c) -> float& { return c.sampler.start; }),
                     &knob ("END", "Sample end", 0.005, 1, 1, 0, share, [] (Channel& c) -> float& { return c.sampler.end; }),
                     &knob ("L START", "Loop start", 0, 0.995, 0, 0, share, [] (Channel& c) -> float& { return c.sampler.loopStart; }),
                     &knob ("L END", "Loop end", 0.005, 1, 1, 0, share, [] (Channel& c) -> float& { return c.sampler.loopEnd; }) };
        auto& oneShot = toggle ("One-shot steps", [] (Channel& c) -> bool& { return c.sampler.oneShot; });
        oneShot.setTooltip ("Steps in the rack play the whole sound. Notes in the piano roll always stop when they end.");
        playSwitches = { &oneShot, &toggle ("Use loop points", [] (Channel& c) -> bool& { return c.sampler.loop; }),
                         &toggle ("Ping-pong loop", [] (Channel& c) -> bool& { return c.sampler.pingPong; }) };
        stretch = { &knob ("PITCH", "Sample pitch", -kPitchSpan, kPitchSpan, 0, 0, formatSemis, [] (Channel& c) -> float& { return c.sampler.pitch; }, "pitch"),
                    &knob ("FINE", "Sample fine tune", -100, 100, 0, 0, formatCents, [] (Channel& c) -> float& { return c.sampler.cents; }),
                    &knob ("TIME", "Sample time", kMinSampleTime, kMaxSampleTime, 1, 1, formatPercent, [] (Channel& c) -> float& { return c.sampler.time; }) };
        timeMode = &choice ("Time mode", { "STRETCH", "RESAMPLE" }, [] (const Channel& c) { return static_cast<int> (c.sampler.timeMode); }, [] (Channel& c, int i) { c.sampler.timeMode = static_cast<TimeMode> (i); });
        timeMode->edged = true;
        timeMode->setTooltip ("What TIME does. Stretch keeps the pitch. Resample plays slower and lower, or faster and higher, like a tape.");
        effects = { &toggle ("Remove DC offset", [] (Channel& c) -> bool& { return c.sampler.removeDc; }), &toggle ("Normalize", [] (Channel& c) -> bool& { return c.sampler.normalized; }),
                    &toggle ("Reverse", [] (Channel& c) -> bool& { return c.sampler.reversed; }), &toggle ("Reverse polarity", [] (Channel& c) -> bool& { return c.sampler.inverted; }),
                    &toggle ("Swap stereo", [] (Channel& c) -> bool& { return c.sampler.swapped; }) };
        fades = { &knob ("FADE IN", "Sample fade in", 0, 5, 0, 0.3, formatSeconds, [] (Channel& c) -> float& { return c.sampler.fadeIn; }),
                  &knob ("FADE OUT", "Sample fade out", 0, 5, 0, 0.3, formatSeconds, [] (Channel& c) -> float& { return c.sampler.fadeOut; }) };
    }
    void layout (int width) override
    {
        const int height = std::max (366, panel.body().getHeight());
        setSize (width, height);
        auto r = getLocalBounds();
        file = r.removeFromTop (30);
        load.setBounds (file.withTrimmedLeft (file.getWidth() - 34).reduced (3));
        hear.setBounds (load.getBounds().translated (-32, 0));
        r.removeFromTop (6);
        auto groups = r.removeFromTop (222);
        left = groups.removeFromLeft (width / 2 - 4);
        auto rest = groups.withTrimmedLeft (8);
        timing = rest.removeFromTop (82);
        treatment = rest.withTrimmedTop (6);

        auto a = inside (left);
        row (a.removeFromTop (54), { playback[0], playback[1], playback[2], playback[3] });
        a.removeFromTop (8);
        for (auto* s : playSwitches) s->setBounds (a.removeFromTop (26));
        row (inside (timing), { stretch[0], stretch[1], stretch[2] });
        timeMode->setBounds (timing.withHeight (24).removeFromRight (92).reduced (4, 2));
        auto b = inside (treatment);
        auto knobs = b.removeFromRight (54);
        fades[0]->setBounds (knobs.removeFromTop (knobs.getHeight() / 2).withSizeKeepingCentre (54, 46));
        fades[1]->setBounds (knobs.withSizeKeepingCentre (54, 46));
        for (auto* s : effects) s->setBounds (b.removeFromTop (20));
        wave.setBounds (r.withTrimmedTop (8));
    }
    void paint (juce::Graphics& g) override
    {
        const auto& t = Theme::get();
        drawWell (g, file);
        if (const auto* c = channel())
        {
            if (const auto sample = session.samples.get (c->sampler.source); sample != nullptr && sample->size() > 0)
                drawText (g, juce::String (static_cast<double> (sample->size()) / sample->sampleRate, 2) + " s", file.withTrimmedRight (76), t.dim, juce::Justification::centredRight);
            drawText (g, "File", file.withTrimmedLeft (10), t.dim);
            drawText (g, c->sampler.source.empty() ? juce::String ("no sound yet") : Session::soundName (c->sampler.source), file.withTrimmedLeft (52).withTrimmedRight (140), c->sampler.source.empty() ? t.dim : t.text);
        }
        paintGroup (g, left, "Playback");
        paintGroup (g, timing, "Pitch and time");
        paintGroup (g, treatment, "Treatment");
    }

private:
    IconButton& load;
    IconButton& hear;
    Wave& wave;
    std::array<Knob*, 4> playback {};
    std::array<Knob*, 3> stretch {};
    CharButton* timeMode = nullptr;
    std::array<Knob*, 2> fades {};
    std::array<juce::Component*, 3> playSwitches {};
    std::array<juce::Component*, 5> effects {};
    juce::Rectangle<int> file, left, timing, treatment;
};

// ---- Envelope, LFO and filter -----------------------------------------------------------------

class InstrumentPanel::LfoGraph final : public juce::Component
{
public:
    std::function<Lfo()> get;
    LfoGraph() { setTitle ("LFO"); setInterceptsMouseClicks (false, false); }
    void paint (juce::Graphics& g) override
    {
        const auto& t = Theme::get();
        const auto lfo = get();
        drawWell (g, getLocalBounds());
        drawGrid (g, getLocalBounds().reduced (1), 8, 4);
        const float middle = static_cast<float> (getHeight()) / 2;
        juce::Path line;
        for (int x = 4; x < getWidth() - 4; ++x)
        {
            const float at = static_cast<float> (x - 4) / static_cast<float> (getWidth() - 8) * 2.0f - lfo.delay;           // two seconds
            const float reach = at <= 0 ? 0.0f : lfo.attack > 0 ? std::min (1.0f, at / lfo.attack) : 1.0f;
            const float wave = shapeAt (lfo.shape, at > 0 ? std::fmod (at * lfo.hz, 1.0f) : 0.0f);
            const juce::Point<float> p (static_cast<float> (x), middle - wave * reach * lfo.depth * (middle - 8));
            x == 4 ? line.startNewSubPath (p) : line.lineTo (p);
        }
        auto area = line;
        area.lineTo (static_cast<float> (getWidth() - 5), middle);
        area.lineTo (4.0f, middle);
        area.closeSubPath();
        const bool on = lfo.depth > 0;
        drawTrace (g, line, area, { on ? t.accent : t.dim, 1.8f, on ? 0.26f : 0.0f, on });
    }
};

/** Which key plays the sound as it was recorded. */
class InstrumentPanel::RootKeys final : public juce::Component, public juce::SettableTooltipClient
{
public:
    std::function<int()> get;
    std::function<void (int)> choose, press, release;
    RootKeys() { setTitle ("Root note"); setTooltip ("Left-click sets the key that plays the sound at its own pitch. Hold the right button to hear a key."); }
    ~RootKeys() override { sound (-1); }
    void paint (juce::Graphics& g) override
    {
        const auto& t = Theme::get();
        const int root = get();
        const auto ivory = t.isPaper() ? t.panel : t.text.withMultipliedBrightness (0.88f), ebony = t.isPaper() ? t.text : t.background;
        for (bool black : { false, true })
            for (int p = lowest; p <= highest; ++p)
            {
                if (isBlack (p) != black) continue;
                const auto k = key (p);
                if (p == root) drawGlow (g, k.getSmallestIntegerContainer(), t.accent, 0.4f, 5);
                g.setColour (p == sounding ? t.second : p == root ? t.accent : black ? ebony : ivory);
                g.fillRect (k.reduced (0.5f, 0));
                if (p % 12 != 0) continue;
                g.setFont (monoFont (6.0f));
                g.setColour (t.isPaper() ? t.text : t.background);
                g.drawText ("C" + juce::String (p / 12 - 1), k.withTrimmedLeft (2).withWidth (24).withTop (k.getBottom() - 12), juce::Justification::centredLeft, false);
            }
    }
    void mouseDown (const juce::MouseEvent& e) override
    {
        const int p = keyAt (e.position);
        if (e.mods.isPopupMenu()) sound (p);
        else if (p >= 0) choose (p);
    }
    void mouseDrag (const juce::MouseEvent& e) override { if (e.mods.isPopupMenu()) sound (keyAt (e.position)); }
    void mouseUp (const juce::MouseEvent&) override { sound (-1); }

private:
    [[nodiscard]] int keyAt (juce::Point<float> at) const
    {
        for (bool black : { true, false })
            for (int p = lowest; p <= highest; ++p) if (isBlack (p) == black && key (p).contains (at)) return p;
        return -1;
    }
    /** Holds this key and lets go of the last one; -1 = none. */
    void sound (int pitch)
    {
        const int last = std::exchange (sounding, pitch);
        if (last == pitch) return;
        if (last >= 0) release (last);
        if (pitch >= 0) press (pitch);
        repaint();
    }
    int sounding = -1;
    static constexpr int lowest = 24, highest = 108;                // C1 to C8
    static bool isBlack (int p) { return ((1 << (p % 12)) & 0b010101001010) != 0; }
    static int whites (int p) { int n = 0; for (int i = lowest; i < p; ++i) n += isBlack (i) ? 0 : 1; return n; }
    [[nodiscard]] juce::Rectangle<float> key (int p) const
    {
        static const int all = whites (highest + 1);
        const float w = static_cast<float> (getWidth()) / static_cast<float> (all), h = static_cast<float> (getHeight()), x = static_cast<float> (whites (p)) * w;
        return isBlack (p) ? juce::Rectangle<float> (x - w * 0.32f, 0, w * 0.64f, h * 0.6f) : juce::Rectangle<float> (x, 0, w, h);
    }
};

class InstrumentPanel::ShapePage final : public Controls
{
public:
    explicit ShapePage (InstrumentPanel& p)
        : Controls (p), what (p.shaped), graph (own (std::make_unique<EnvelopeGraph>())), lfoGraph (own (std::make_unique<LfoGraph>())), keys (own (std::make_unique<RootKeys>()))
    {
        const std::array<const char*, 4> names { "VOLUME", "PANNING", "PITCH", "CUTOFF" };
        for (std::size_t i = 0; i < names.size(); ++i)
        {
            tabs[i] = &own (std::make_unique<CharButton> (names[i], juce::String (names[i]).toLowerCase() + " envelope and LFO", [this, i] { juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<InstrumentPanel> (&panel), i] { if (safe != nullptr) safe->showShaped (static_cast<Shaped> (i)); }); }));
            tabs[i]->edged = true;
            tabs[i]->setToggleState (i == static_cast<std::size_t> (what), juce::dontSendNotification);
        }
        const auto env = [w = what] (Channel& c) -> Envelope& { return envelopeOf (c.sampler, w); };
        const auto lfo = [w = what] (Channel& c) -> Lfo& { return lfoOf (c.sampler, w); };
        const auto turnOn = [w = what] (Channel& c) { envelopeOn (c.sampler, w) = true; };          // changing an envelope means wanting to hear it
        const juce::String name (names[static_cast<std::size_t> (what)]);
        const auto label = [&] (const char* x) { return name.substring (0, 1) + name.substring (1).toLowerCase() + " " + x; };
        const SamplerParams d;
        auto copy = d;
        const auto& e = envelopeOf (copy, what);
        times = { &knob ("DELAY", label ("delay"), 0, 5, 0, 0.3, formatSeconds, [env] (Channel& c) -> float& { return env (c).delay; }, nullptr, turnOn),
                  &knob ("ATT", label ("attack"), 0, 5, e.attack, 0.2, formatSeconds, [env] (Channel& c) -> float& { return env (c).attack; }, nullptr, turnOn),
                  &knob ("HOLD", label ("hold"), 0, 5, 0, 0.3, formatSeconds, [env] (Channel& c) -> float& { return env (c).hold; }, nullptr, turnOn),
                  &knob ("DEC", label ("decay"), 0.001, 5, e.decay, 0.3, formatSeconds, [env] (Channel& c) -> float& { return env (c).decay; }, nullptr, turnOn),
                  &knob ("SUS", label ("sustain"), 0, 1, e.sustain, 0, formatPercent, [env] (Channel& c) -> float& { return env (c).sustain; }, nullptr, turnOn),
                  &knob ("REL", label ("release"), 0.001, 5, e.release, 0.3, formatSeconds, [env] (Channel& c) -> float& { return env (c).release; }, nullptr, turnOn) };
        if (what != Shaped::volume)
            amount = &knob ("AMOUNT", label ("envelope amount"), -1, 1, 0, 0, formatAmount, [w = what] (Channel& c) -> float& { return modulationOf (c.sampler, w)->amount; }, nullptr, turnOn);
        envelopeSwitch = &toggle ("Envelope", [w = what] (Channel& c) -> bool& { return envelopeOn (c.sampler, w); });
        envelopeSwitch->setTitle (label ("envelope on"));
        envelopeSwitch->setTooltip ("Turns the envelope on or off. Changing the envelope turns it on.");
        lfoKnobs = { &knob ("DELAY", label ("LFO delay"), 0, 5, 0, 0.3, formatSeconds, [lfo] (Channel& c) -> float& { return lfo (c).delay; }),
                     &knob ("ATT", label ("LFO attack"), 0, 5, 0, 0.3, formatSeconds, [lfo] (Channel& c) -> float& { return lfo (c).attack; }),
                     &knob ("AMT", label ("LFO amount"), 0, 1, 0, 0, formatPercent, [lfo] (Channel& c) -> float& { return lfo (c).depth; }),
                     &knob ("SPEED", label ("LFO speed"), 0.05, 20, 4, 4, formatHz, [lfo] (Channel& c) -> float& { return lfo (c).hz; }) };
        for (auto* k : lfoKnobs) quiet (*k);
        const std::array<std::pair<const char*, son::Wave>, 4> shapes { { { "SIN", son::Wave::sine }, { "TRI", son::Wave::triangle }, { "SAW", son::Wave::saw }, { "SQR", son::Wave::square } } };
        for (std::size_t i = 0; i < shapes.size(); ++i)
        {
            auto& b = own (std::make_unique<CharButton> (shapes[i].first, juce::String ("LFO shape ") + shapes[i].first, [this, lfo, w = shapes[i].second] { edit ("LFO shape", [&] (Channel& c) { lfo (c).shape = w; }); }));
            waves[i] = &b;
            updaters.push_back ([this, &b, lfo, w = shapes[i].second] { auto now = *channel(); b.setToggleState (lfo (now).shape == w, juce::dontSendNotification); });
        }
        filterOn = &toggle ("Filter", [] (Channel& c) -> bool& { return c.sampler.filter; });
        filterType = &choice ("Filter type", { "LOW-PASS", "BAND-PASS", "HIGH-PASS" }, [] (const Channel& c) { return static_cast<int> (c.sampler.filterType); }, [] (Channel& c, int i) { c.sampler.filterType = static_cast<FilterType> (i); c.sampler.filter = true; });
        cutoff = &knob ("CUTOFF", "Filter cutoff", 20, 20000, d.cutoffHz, 900, formatHz, [] (Channel& c) -> float& { return c.sampler.cutoffHz; }, "cutoffHz");
        resonance = &knob ("RESO", "Filter resonance", 0, 1, d.resonance, 0, formatPercent, [] (Channel& c) -> float& { return c.sampler.resonance; }, "resonance");
        filterType->edged = true;
        reset = &own (std::make_unique<CharButton> ("RESET", "Root note back to C4", [this] { edit ("Root note", [] (Channel& c) { c.sampler.rootNote = kMiddleC; }); }));

        graph.get = [this, w = what] { auto now = channel() != nullptr ? channel()->sampler : SamplerParams {}; return envelopeOf (now, w); };
        graph.change = [this, w = what] (const std::function<void (Envelope&)>& f) { edit ("Envelope", [&] (Channel& c) { f (envelopeOf (c.sampler, w)); envelopeOn (c.sampler, w) = true; }); };
        graph.gesture = [this] (bool begins) { begins ? session.store.beginGesture ("Envelope") : session.store.endGesture(); };
        graph.isOn = [this, w = what] { auto now = channel() != nullptr ? channel()->sampler : SamplerParams {}; return envelopeOn (now, w); };
        if (what == Shaped::volume)
        {
            graph.marksEnd = true;
            graph.setTooltip ("Drag a corner to shape the envelope. The sustain corner marks how much of the sound carries on after the note ends; the release fades it out.");
        }
        lfoGraph.get = [this, w = what] { auto now = channel() != nullptr ? channel()->sampler : SamplerParams {}; return lfoOf (now, w); };
        keys.get = [this] { return channel() != nullptr ? channel()->sampler.rootNote : kMiddleC; };
        keys.press = [&s = session] (int pitch) { s.noteOn (pitch, kDefaultVelocity); };
        keys.release = [&s = session] (int pitch) { s.noteOff (pitch); };
        keys.choose = [this] (int pitch) { edit ("Root note", [=] (Channel& c) { c.sampler.rootNote = pitch; }); };
    }
    void refresh() override { Controls::refresh(); graph.repaint(); lfoGraph.repaint(); keys.repaint(); }

    void layout (int width) override
    {
        const int height = std::max (366, panel.body().getHeight());
        setSize (width, height);
        auto r = getLocalBounds();
        auto line = r.removeFromTop (28);
        for (auto* b : tabs) { b->setBounds (line.removeFromLeft (b->idealWidth() + 10).reduced (2, 2)); }
        r.removeFromTop (4);
        root = r.removeFromBottom (92);
        r.removeFromBottom (6);
        filter = r.removeFromRight (124);
        r.removeFromRight (6);
        lfoArea = r.removeFromRight (r.getWidth() * 2 / 5);
        r.removeFromRight (6);
        envelope = r;

        envelopeSwitch->setBounds (envelope.withHeight (24).withTrimmedLeft (8).withWidth (90));
        auto a = inside (envelope);
        auto knobs = a.removeFromBottom (54);
        if (amount != nullptr) amount->setBounds (envelope.withHeight (46).removeFromRight (56).withTrimmedTop (2).withTrimmedRight (6));
        row (knobs, { times[0], times[1], times[2], times[3], times[4], times[5] });
        graph.setBounds (a.withTrimmedTop (amount != nullptr ? 22 : 2).withTrimmedBottom (6));
        auto b = inside (lfoArea);
        row (b.removeFromBottom (54), { lfoKnobs[0], lfoKnobs[1], lfoKnobs[2], lfoKnobs[3] });
        auto shapes = b.removeFromTop (24);
        for (auto* w : waves) w->setBounds (shapes.removeFromLeft (lfoArea.getWidth() / 4 - 4).reduced (1, 1));
        lfoGraph.setBounds (b.withTrimmedTop (4).withTrimmedBottom (6));
        auto c = filter.reduced (8, 4);
        filterOn->setBounds (c.removeFromTop (22));
        filterType->setBounds (c.removeFromTop (28).reduced (0, 2));
        cutoff->setBounds (c.removeFromTop (c.getHeight() / 2).withSizeKeepingCentre (64, 58));
        resonance->setBounds (c.withSizeKeepingCentre (64, 58));
        reset->setBounds (root.withHeight (24).removeFromRight (70).reduced (4, 2));
        keys.setBounds (root.reduced (8, 6).withTrimmedTop (20));
    }
    void paint (juce::Graphics& g) override
    {
        const int now = keys.get();
        paintGroup (g, envelope, {});
        paintGroup (g, lfoArea, "LFO");
        paintGroup (g, filter, {});
        paintGroup (g, root, "Root note: " + juce::String (kNoteNames[static_cast<std::size_t> (now % 12)]) + juce::String (now / 12 - 1) + "   left-click sets it, right-click plays");
        if (what == Shaped::cutoff && channel() != nullptr && ! channel()->sampler.filter) drawText (g, "Turn on the filter to hear this", tabs[3]->getBounds().withX (tabs[3]->getRight() + 12).withWidth (260), Theme::get().dim);
    }

private:
    static Modulation* modulationOf (SamplerParams& s, Shaped w) { return w == Shaped::panning ? &s.panMod : w == Shaped::pitch ? &s.pitchMod : w == Shaped::cutoff ? &s.cutoffMod : nullptr; }
    static Envelope& envelopeOf (SamplerParams& s, Shaped w) { auto* m = modulationOf (s, w); return m != nullptr ? m->env : s.env; }
    static bool& envelopeOn (SamplerParams& s, Shaped w) { auto* m = modulationOf (s, w); return m != nullptr ? m->envOn : s.envOn; }
    static Lfo& lfoOf (SamplerParams& s, Shaped w) { auto* m = modulationOf (s, w); return m != nullptr ? m->lfo : s.volumeLfo; }

    const Shaped what;
    EnvelopeGraph& graph;
    LfoGraph& lfoGraph;
    RootKeys& keys;
    std::array<CharButton*, 4> tabs {}, waves {};
    std::array<Knob*, 6> times {};
    std::array<Knob*, 4> lfoKnobs {};
    Knob* amount = nullptr;
    Knob* cutoff = nullptr;
    Knob* resonance = nullptr;
    juce::Component* filterOn = nullptr;
    Switch* envelopeSwitch = nullptr;
    CharButton* filterType = nullptr;
    CharButton* reset = nullptr;
    juce::Rectangle<int> envelope, lfoArea, filter, root;
};

// ---- Synth ----------------------------------------------------------------------------------------

/** Keeps the synth's window in one proportion, as large as fits. */
class InstrumentPanel::SynthPage final : public Controls
{
public:
    explicit SynthPage (InstrumentPanel& p) : Controls (p), view (own (std::make_unique<SynthView> (p.session, id))) {}
    void layout (int width) override
    {
        const int height = panel.body().getHeight();
        const float scale = juce::jlimit (0.62f, 2.0f, std::min (static_cast<float> (width) / SynthView::width, static_cast<float> (height) / SynthView::height));
        const int w = juce::roundToInt (SynthView::width * scale), h = juce::roundToInt (SynthView::height * scale);
        setSize (std::max (width, w), std::max (height, h));
        view.setTransform (juce::AffineTransform::scale (scale).translated (static_cast<float> ((getWidth() - w) / 2), 0.0f));
    }
    void refresh() override { view.refresh(); }

private:
    SynthView& view;
};

// ---- The window --------------------------------------------------------------------------------------

InstrumentPanel::InstrumentPanel (Session& s)
    : Panel ("Sampler", Icon::sampler), session (s),
      soundTab (Icon::wave, "Sound", [this] { showPage (Page::sound); }), shapeTab (Icon::envelope, "Envelopes, LFO and filter", [this] { showPage (Page::shape); }),
      openButton ("OPEN", "Open plugin window", [this] { if (session.openPluginWindow) session.openPluginWindow (session.channel()); }),
      route ("--", "Mixer track", [this]
      {
          const auto id = session.channel();
          mixerTrackMenu (session.project(), channel() != nullptr ? channel()->mixerTrack : 0, [] (Id) { return true; }, [this, id] (Id to)
          {
              session.store.edit ("Channel route", [&] (Project& p) { if (auto* c = p.editChannel (id)) c->mixerTrack = to; });
          }).showMenuAsync (juce::PopupMenu::Options().withTargetComponent (route));
      })
{
    minimumWidth = 560;
    minimumHeight = 300;
    for (auto* c : std::initializer_list<juce::Component*> { &viewport, &soundTab, &shapeTab, &openButton, &route }) addAndMakeVisible (c);
    soundTab.solid = shapeTab.solid = true;
    openButton.edged = route.edged = true;
    viewport.setScrollBarThickness (10);
    session.addListener (this);
    build();
}
InstrumentPanel::~InstrumentPanel() { session.removeListener (this); }

void InstrumentPanel::showPage (Page p) { page = p; build(); }
void InstrumentPanel::showShaped (Shaped s) { shaped = s; page = Page::shape; build(); }

namespace { constexpr int kHeaderWidth = 176; }

void InstrumentPanel::build()
{
    class Header final : public Controls
    {
    public:
        explicit Header (InstrumentPanel& p) : Controls (p), light (own (std::make_unique<Led> ("Channel on", [this] { edit ("Mute", [] (Channel& c) { c.mute = ! c.mute; }); })))
        {
            updaters.push_back ([this] { light.setToggleState (! channel()->mute, juce::dontSendNotification); });
            knobs.push_back (&knob ("PAN", "Instrument pan", -1, 1, 0, 0, formatPan, [] (Channel& c) -> float& { return c.pan; }, "pan"));
            knobs.push_back (&knob ("VOL", "Instrument volume", 0, 1.25, 0.75, 0, formatDb, [] (Channel& c) -> float& { return c.volume; }, "volume"));
            if (channel() != nullptr && channel()->type == ChannelType::sampler)
                knobs.push_back (&knob ("PITCH", "Instrument pitch", -kPitchSpan, kPitchSpan, 0, 0, formatSemis, [] (Channel& c) -> float& { return c.sampler.pitch; }, "pitch"));
        }
        void resized() override
        {
            auto r = getLocalBounds();
            light.setBounds (r.removeFromLeft (28).withHeight (36));
            for (auto* k : knobs) k->setBounds (r.removeFromLeft (48));
        }
        void paint (juce::Graphics& g) override
        {
            g.setFont (monoFont (6.4f));
            g.setColour (Theme::get().dim);
            g.drawText ("ON", 0, getHeight() - 13, 28, 13, juce::Justification::centred, false);
        }

    private:
        Led& light;
        std::vector<Knob*> knobs;
    };

    viewport.setViewedComponent (nullptr, false);
    controls = nullptr;
    header = nullptr;
    const auto* c = channel();
    builtFor = session.channel();
    if (c != nullptr)
    {
        builtType = c->type;
        header = std::make_unique<Header> (*this);
        addAndMakeVisible (*header);
        if (c->type == ChannelType::synth) controls = std::make_unique<SynthPage> (*this);
        else if (c->type == ChannelType::sampler && page == Page::sound) controls = std::make_unique<SoundPage> (*this);
        else if (c->type == ChannelType::sampler) controls = std::make_unique<ShapePage> (*this);
        if (controls != nullptr) viewport.setViewedComponent (controls.get(), false);
    }
    const bool sampler = c != nullptr && c->type == ChannelType::sampler;
    viewport.setScrollBarsShown (true, c != nullptr && c->type == ChannelType::synth);
    soundTab.setVisible (sampler);
    shapeTab.setVisible (sampler);
    route.setVisible (c != nullptr);
    soundTab.setToggleState (page == Page::sound, juce::dontSendNotification);
    shapeTab.setToggleState (page == Page::shape, juce::dontSendNotification);
    projectChanged();
    resized();
}

void InstrumentPanel::projectChanged()
{
    const auto* c = channel();
    if (session.channel() != builtFor || (c != nullptr && c->type != builtType)) { build(); return; }
    setPanelTitle (c == nullptr ? "Sampler" : (c->type == ChannelType::synth ? "Synth - " : c->type == ChannelType::plugin ? "Plugin - " : "Sampler - ") + utf8 (c->name));
    openButton.setVisible (c != nullptr && session.plugins.instance (c->id) != nullptr);
    if (c == nullptr) return;
    const auto& mixer = session.project().mixer;
    const auto at = std::find_if (mixer.begin(), mixer.end(), [&] (auto& t) { return t->id == c->mixerTrack; });
    route.setText (c->mixerTrack == 0 || at == mixer.end() ? juce::String ("--") : juce::String (static_cast<int> (at - mixer.begin())));
    route.setTooltip ("Mixer track: " + (c->mixerTrack == 0 || at == mixer.end() ? juce::String ("none, straight to the master") : utf8 ((*at)->name)));
    if (header != nullptr) header->refresh();
    if (controls != nullptr) controls->refresh();
    repaint();
}

void InstrumentPanel::resized()
{
    openButton.setBounds (titleArea().removeFromRight (openButton.idealWidth()));
    auto top = content().withHeight (52);
    soundTab.setBounds (top.removeFromLeft (44).reduced (2, 8));
    shapeTab.setBounds (top.removeFromLeft (44).reduced (2, 8));
    route.setBounds (top.removeFromRight (48).withHeight (30).reduced (2, 3));
    if (header != nullptr) header->setBounds (top.removeFromRight (kHeaderWidth).withTrimmedBottom (2));
    viewport.setBounds (body());
    if (controls != nullptr)
    {
        controls->layout (body().getWidth());
        if (controls->getHeight() > body().getHeight()) controls->layout (body().getWidth() - 12);
    }
}

void InstrumentPanel::paint (juce::Graphics& g)
{
    Panel::paint (g);
    const auto& t = Theme::get();
    const auto* c = channel();
    if (c == nullptr) { drawText (g, "Select a channel in the rack.", content(), t.dim, juce::Justification::centred); return; }
    g.setFont (monoFont (6.4f));
    g.setColour (t.dim);
    g.drawText ("TRACK", content().withHeight (50).removeFromRight (48).removeFromBottom (13), juce::Justification::centred, false);
    if (c->type == ChannelType::plugin)
    {
        const auto line = [&] (int i, const juce::String& what, const juce::String& value)
        {
            const auto row = body().withTrimmedTop (4 + i * 22).withHeight (22);
            drawText (g, what, row, t.dim);
            drawText (g, value, row.withTrimmedLeft (11 * kCellW), t.text);
        };
        line (0, "Plugin", utf8 (c->plugin.name));
        line (1, "Maker", utf8 (c->plugin.vendor));
        if (const auto running = session.plugins.instance (c->id))
        {
            line (2, "Version", running->plugin().getPluginDescription().version);
            line (3, "Delay", juce::String (running->latency()) + " samples" + (running->latency() > 0 ? ", compensated" : ""));
        }
        else
        {
            g.setColour (t.warn);
            g.setFont (monoFont());
            g.drawMultiLineText (session.plugins.problem (c->id) + "\nIts notes and settings are kept.", body().getX(), body().getY() + 70, body().getWidth());
        }
    }
    if (dropping) { g.setColour (t.accent); g.drawRect (getLocalBounds().reduced (3), 2); }
}

// ---- Dropping sounds ------------------------------------------------------------------------------------

bool InstrumentPanel::isInterestedInDragSource (const SourceDetails& d)
{
    const auto x = Dragged::from (d.description);
    return x.kind == Dragged::Kind::sound && session.isSound (x.value) && channel() != nullptr && channel()->type == ChannelType::sampler;
}
void InstrumentPanel::itemDropped (const SourceDetails& d) { setDropping (false); session.loadSample (session.channel(), Dragged::from (d.description).value.toStdString()); }

bool InstrumentPanel::isInterestedInFileDrag (const juce::StringArray& files) { return files.size() == 1 && session.isSound (files[0]) && channel() != nullptr && channel()->type == ChannelType::sampler; }
void InstrumentPanel::filesDropped (const juce::StringArray& files, int, int) { setDropping (false); session.loadSample (session.channel(), files[0].toStdString()); }

void InstrumentPanel::browse()
{
    chooser = std::make_unique<juce::FileChooser> ("Load a sample", juce::File(), session.samples.wildcard());
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this, id = session.channel()] (const juce::FileChooser& f)
    {
        if (f.getResult().existsAsFile()) session.loadSample (id, f.getResult().getFullPathName().toStdString());
    });
}
} // namespace son
