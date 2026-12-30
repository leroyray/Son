#include "WaveEditor.h"

namespace son
{
/** One frame, to draw on. Shift draws a straight line from where the drag began. */
class WaveEditor::Canvas final : public juce::Component
{
public:
    explicit Canvas (WaveEditor& e) : editor (e) { setTitle ("Wave drawing"); setMouseCursor (juce::MouseCursor::CrosshairCursor); }
    void paint (juce::Graphics& g) override
    {
        drawWell (g, getLocalBounds());
        drawGrid (g, getLocalBounds().reduced (1), 16, 8);
        const float middle = static_cast<float> (getHeight()) / 2;
        juce::Path line;
        for (int x = 0; x < getWidth(); ++x)
        {
            const juce::Point<float> p (static_cast<float> (x), yFor (editor.current()[indexAt (static_cast<float> (x))]));
            x == 0 ? line.startNewSubPath (p) : line.lineTo (p);
        }
        auto area = line;
        area.lineTo (static_cast<float> (getWidth()), middle);
        area.lineTo (0, middle);
        area.closeSubPath();
        drawTrace (g, line, area);
    }
    void mouseDown (const juce::MouseEvent& e) override
    {
        before.assign (editor.current(), editor.current() + size);
        first = last = e.position;
        mouseDrag (e);
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (before.empty()) return;
        auto from = last;
        if (e.mods.isShiftDown()) { std::copy (before.begin(), before.end(), editor.current()); from = first; }
        auto a = from, b = e.position;
        if (b.x < a.x) std::swap (a, b);
        const auto left = indexAt (a.x), right = indexAt (b.x);
        const float width = static_cast<float> (getWidth());
        for (auto i = left; i <= std::min (size - 1, right + size / static_cast<std::size_t> (std::max (1, getWidth()))); ++i)
        {
            const float x = static_cast<float> (i) / static_cast<float> (size) * width, share = b.x - a.x < 0.5f ? 1.0f : juce::jlimit (0.0f, 1.0f, (x - a.x) / (b.x - a.x));
            editor.current()[i] = valueAt (a.y + (b.y - a.y) * share);
        }
        last = e.position;
        repaint();
    }
    void mouseUp (const juce::MouseEvent&) override { if (! before.empty()) { before.clear(); editor.commit ("Draw wave"); } }

private:
    [[nodiscard]] std::size_t indexAt (float x) const { return static_cast<std::size_t> (juce::jlimit (0.0f, static_cast<float> (size - 1), x / static_cast<float> (std::max (1, getWidth())) * static_cast<float> (size))); }
    [[nodiscard]] float yFor (float v) const { return static_cast<float> (getHeight()) * (0.5f - 0.47f * v); }
    [[nodiscard]] float valueAt (float y) const { return juce::jlimit (-1.0f, 1.0f, (0.5f - y / static_cast<float> (getHeight())) / 0.47f); }
    WaveEditor& editor;
    std::vector<float> before;
    juce::Point<float> first, last;
};

/** The first 64 harmonics of the frame. Drag to set how strong they are; a right-drag takes them away. */
class WaveEditor::Harmonics final : public juce::Component
{
public:
    explicit Harmonics (WaveEditor& e) : editor (e) { setTitle ("Harmonics"); }
    void paint (juce::Graphics& g) override
    {
        const auto& t = Theme::get();
        drawWell (g, getLocalBounds());
        analyse();
        const float width = static_cast<float> (getWidth()) / count, h = static_cast<float> (getHeight()) - 4;
        for (int i = 0; i < count; ++i)
        {
            const float share = shareFor (std::abs (bins[static_cast<std::size_t> (i) + 1]) * 2.0f / static_cast<float> (size));
            g.setColour (t.second.withAlpha (0.35f + 0.65f * share));
            g.fillRect (juce::Rectangle<float> (static_cast<float> (i) * width + 1, 2 + h * (1 - share), width - 2, h * share));
        }
    }
    void mouseDown (const juce::MouseEvent& e) override { analyse(); changed = true; mouseDrag (e); }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        const auto i = static_cast<std::size_t> (juce::jlimit (0, count - 1, static_cast<int> (e.position.x * count / static_cast<float> (getWidth())))) + 1;
        const float share = e.mods.isRightButtonDown() ? 0.0f : juce::jlimit (0.0f, 1.0f, 1 - e.position.y / static_cast<float> (getHeight()));
        const float level = share <= 0.01f ? 0.0f : juce::Decibels::decibelsToGain (share * 60 - 60) * static_cast<float> (size) / 2;
        // A harmonic that was silent starts like a sine.
        bins[i] = std::abs (bins[i]) > 1.0e-3f ? bins[i] * (level / std::abs (bins[i])) : std::complex<float> (0, -level);
        std::vector<float> data (size * 2, 0.0f);
        for (std::size_t k = 0; k <= size / 2; ++k) { data[k * 2] = bins[k].real(); data[k * 2 + 1] = bins[k].imag(); }
        fft.performRealOnlyInverseTransform (data.data());
        std::copy_n (data.begin(), size, editor.current());
        editor.canvas->repaint();
        repaint();
    }
    void mouseUp (const juce::MouseEvent&) override { if (std::exchange (changed, false)) { editor.normalise(); editor.commit ("Harmonics"); } }

private:
    static constexpr int count = 64;
    [[nodiscard]] static float shareFor (float level) { return juce::jlimit (0.0f, 1.0f, (juce::Decibels::gainToDecibels (level, -60.0f) + 60) / 60); }
    void analyse()
    {
        std::vector<float> data (size * 2, 0.0f);
        std::copy_n (editor.current(), size, data.begin());
        fft.performRealOnlyForwardTransform (data.data());
        bins.resize (size / 2 + 1);
        for (std::size_t k = 0; k < bins.size(); ++k) bins[k] = { data[k * 2], data[k * 2 + 1] };
    }
    WaveEditor& editor;
    juce::dsp::FFT fft { 11 };
    std::vector<std::complex<float>> bins;
    bool changed = false;
};

/** All frames side by side. */
class WaveEditor::Strip final : public juce::Component
{
public:
    explicit Strip (WaveEditor& e) : editor (e) { setTitle ("Frames"); }
    void paint (juce::Graphics& g) override
    {
        const auto& t = Theme::get();
        drawWell (g, getLocalBounds());
        const int n = editor.frames(), step = std::max (1, n / 32);
        const float width = static_cast<float> (getWidth()) / static_cast<float> (n), h = static_cast<float> (getHeight());
        g.setColour (t.accent.withAlpha (0.25f));
        g.fillRect (juce::Rectangle<float> (static_cast<float> (editor.frame) * width, 1, std::max (2.0f, width), h - 2));
        for (int f = 0; f < n; f += step)
        {
            juce::Path line;
            const float w = width * static_cast<float> (step);
            const auto* data = editor.cycles.data() + static_cast<std::size_t> (f) * size;
            for (int i = 0; i <= 24; ++i)
            {
                const juce::Point<float> p (static_cast<float> (f) * width + 2 + (w - 4) * static_cast<float> (i) / 24, h * (0.5f - 0.4f * data[std::min (size - 1, static_cast<std::size_t> (i) * size / 24)]));
                i == 0 ? line.startNewSubPath (p) : line.lineTo (p);
            }
            g.setColour (editor.frame >= f && editor.frame < f + step ? t.text : t.dim);
            g.strokePath (line, juce::PathStrokeType (1.0f));
        }
    }
    void mouseDown (const juce::MouseEvent& e) override { mouseDrag (e); }
    void mouseDrag (const juce::MouseEvent& e) override { editor.select (e.x * editor.frames() / std::max (1, getWidth())); }

private:
    WaveEditor& editor;
};

WaveEditor::WaveEditor (SynthLink s, int which, std::function<void()> close)
    : synth (s), osc (which), canvas (std::make_unique<Canvas> (*this)), harmonics (std::make_unique<Harmonics> (*this)), strip (std::make_unique<Strip> (*this))
{
    setTitle ("Wavetable editor");
    refresh();
    for (auto* c : std::initializer_list<juce::Component*> { canvas.get(), harmonics.get(), strip.get(), &formula }) addAndMakeVisible (c);
    const auto add = [this] (const char* text, const char* name, std::function<void()> f)
    {
        addAndMakeVisible (*buttons.emplace_back (std::make_unique<CharButton> (text, name, std::move (f))));
        buttons.back()->edged = true;
        buttons.back()->setTooltip (name);
    };
    add ("+ FRAME", "Add a copy of this frame", [this]
    {
        if (frames() >= Wavetable::maxFrames) return;
        change ("Add frame", [this] { const std::vector<float> copy (current(), current() + size); cycles.insert (cycles.begin() + static_cast<std::ptrdiff_t> (static_cast<std::size_t> (frame + 1) * size), copy.begin(), copy.end()); ++frame; });
    });
    add ("- FRAME", "Remove this frame", [this]
    {
        if (frames() < 2) return;
        change ("Remove frame", [this] { const auto at = cycles.begin() + static_cast<std::ptrdiff_t> (static_cast<std::size_t> (frame) * size); cycles.erase (at, at + static_cast<std::ptrdiff_t> (size)); frame = std::min (frame, frames() - 1); });
    });
    add ("MORPH", "Fill in steps between the frames", [this]
    {
        juce::PopupMenu m;
        for (int n : { 8, 16, 32, 64, 128, 256 }) m.addItem ("To " + juce::String (n) + " frames", n > frames() && frames() > 1, false, [safe = juce::Component::SafePointer<WaveEditor> (this), n] { if (safe != nullptr) safe->fillBetween (n); });
        m.showMenuAsync (juce::PopupMenu::Options());
    });
    add ("ONLY THIS", "Keep only this frame", [this] { change ("Keep one frame", [this] { cycles = std::vector<float> (current(), current() + size); frame = 0; }); });
    add ("SMOOTH", "Soften this frame", [this]
    {
        change ("Smooth wave", [this]
        {
            for (int pass = 0; pass < 24; ++pass)
            {
                const std::vector<float> x (current(), current() + size);
                for (std::size_t i = 0; i < size; ++i) current()[i] = 0.25f * x[(i + size - 1) % size] + 0.5f * x[i] + 0.25f * x[(i + 1) % size];
            }
        });
    });
    add ("NORMALIZE", "Make every frame as loud as it can be", [this] { change ("Normalize wavetable", [this] { const int keep = frame; for (frame = 0; frame < frames(); ++frame) normalise(); frame = keep; }); });
    add ("REVERSE", "Turn the order of the frames round", [this]
    {
        change ("Reverse wavetable", [this] { for (int a = 0, b = frames() - 1; a < b; ++a, --b) std::swap_ranges (cycles.begin() + static_cast<std::ptrdiff_t> (static_cast<std::size_t> (a) * size), cycles.begin() + static_cast<std::ptrdiff_t> (static_cast<std::size_t> (a + 1) * size), cycles.begin() + static_cast<std::ptrdiff_t> (static_cast<std::size_t> (b) * size)); });
    });
    add ("IMPORT", "Make a wavetable from an audio file", [this]
    {
        chooser = std::make_unique<juce::FileChooser> ("Import audio as a wavetable", juce::File(), synth.session.samples.wildcard());
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [safe = juce::Component::SafePointer<WaveEditor> (this)] (const juce::FileChooser& f)
        {
            if (safe == nullptr || ! f.getResult().existsAsFile()) return;
            if (const auto r = importWavetable (safe->synth, safe->osc, f.getResult()); r.failed()) safe->synth.session.setStatus (r.getErrorMessage());
        });
    });
    formula.setTitle ("Formula");
    formula.setFont (monoFont());
    formula.setTextToShowWhenEmpty ("sin(w*2*pi + y*4*sin(w*6*pi))   w: 0 to 1 along the wave, x: -1 to 1, y: 0 to 1 along the table", Theme::get().dim);
    const auto run = [this] { applyFormula (formula.getText(), std::max (1, frames())); };
    formula.onReturnKey = run;
    apply = std::make_unique<CharButton> ("APPLY", "Make the table from the formula", run);
    done = std::make_unique<CharButton> ("DONE", "Close the wavetable editor", std::move (close));
    apply->edged = done->edged = true;
    addAndMakeVisible (*apply);
    addAndMakeVisible (*done);
}
WaveEditor::~WaveEditor() = default;

juce::String WaveEditor::applyFormula (const juce::String& text, int wanted)
{
    std::vector<float> made;
    if (const juce::String wrong (cyclesFromFormula (text.toStdString(), wanted, made)); wrong.isNotEmpty()) { synth.session.setStatus (wrong); return wrong; }
    change ("Wavetable formula", [&] { cycles = std::move (made); frame = std::min (frame, frames() - 1); });
    return {};
}
void WaveEditor::refresh()
{
    const auto& source = synth.params().waves[static_cast<std::size_t> (osc)];
    if (! cycles.empty() && source == known) return;
    known = source;
    cycles = cyclesOf (source);
    frame = juce::jlimit (0, frames() - 1, frame);
    repaint();
}
void WaveEditor::change (const juce::String& what, const std::function<void()>& f) { f(); commit (what); }
void WaveEditor::commit (const juce::String& what)
{
    auto name = known.name;
    if (known.data->empty()) name += " (edited)";
    known = { name, packCycles (cycles) };
    synth.edit (what, [&] (SynthParams& p) { p.waves[static_cast<std::size_t> (osc)] = known; });
    repaint();
}
void WaveEditor::select (int f)
{
    f = juce::jlimit (0, frames() - 1, f);
    if (f == frame) return;
    frame = f;
    // The oscillator follows, so what is drawn is what is heard.
    if (frames() > 1) synth.edit ("WT position", [&] (SynthParams& p) { p.osc (osc, syn::osc::position) = static_cast<float> (frame) / static_cast<float> (frames() - 1); });
    repaint();
}
void WaveEditor::fillBetween (int total)
{
    change ("Morph wavetable", [&]
    {
        const auto from = cycles;
        const int n = frames();
        cycles.resize (static_cast<std::size_t> (total) * size);
        for (int f = 0; f < total; ++f)
        {
            const float at = static_cast<float> (f) * static_cast<float> (n - 1) / static_cast<float> (total - 1);
            const auto a = static_cast<std::size_t> (std::min (static_cast<float> (n - 2), at));
            const float t = at - static_cast<float> (a);
            for (std::size_t i = 0; i < size; ++i) cycles[static_cast<std::size_t> (f) * size + i] = from[a * size + i] * (1 - t) + from[(a + 1) * size + i] * t;
        }
        frame = 0;
    });
}
void WaveEditor::normalise()
{
    const auto [low, high] = std::minmax_element (current(), current() + size);
    const float middle = (*low + *high) / 2, reach = (*high - *low) / 2;
    if (reach > 1.0e-4f) for (std::size_t i = 0; i < size; ++i) current()[i] = (current()[i] - middle) / reach;
}
void WaveEditor::resized()
{
    auto r = getLocalBounds().reduced (10);
    done->setBounds (r.withHeight (24).removeFromRight (70));
    r.removeFromTop (32);
    auto bottom = r.removeFromBottom (26);
    apply->setBounds (bottom.removeFromRight (70));
    formula.setBounds (bottom.withTrimmedRight (6));
    r.removeFromBottom (8);
    auto tools = r.removeFromBottom (26);
    const int width = tools.getWidth() / static_cast<int> (buttons.size());
    for (auto& b : buttons) b->setBounds (tools.removeFromLeft (width).reduced (2, 0));
    r.removeFromBottom (8);
    strip->setBounds (r.removeFromBottom (54));
    r.removeFromBottom (8);
    harmonics->setBounds (r.removeFromBottom (74));
    r.removeFromBottom (8);
    canvas->setBounds (r);
}
void WaveEditor::paint (juce::Graphics& g)
{
    const auto& t = Theme::get();
    g.fillAll (t.panel);
    g.setColour (t.line);
    g.drawRect (getLocalBounds());
    auto title = getLocalBounds().reduced (12, 10).withHeight (24);
    drawText (g, "Osc " + juce::String::charToString (static_cast<juce::juce_wchar> ('A' + osc)) + "  " + juce::String::fromUTF8 (known.name.c_str()), title, t.text);
    drawText (g, "frame " + juce::String (frame + 1) + " of " + juce::String (frames()), title.withTrimmedRight (90), t.dim, juce::Justification::centredRight);
}
} // namespace son
