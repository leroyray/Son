#pragma once
#include "Dragging.h"
#include "Controls.h"
#include <complex>
#include <juce_dsp/juce_dsp.h>

namespace son
{
/** One synth channel as its window sees it. Looks the channel up each time, so it survives undo and redo. */
struct SynthLink
{
    Session& session;
    const Id id;
    [[nodiscard]] const SynthParams& params() const;
    void edit (const juce::String& what, const std::function<void (SynthParams&)>& change) const;
    void begin (const juce::String& what) const { session.store.beginGesture (what.toStdString()); }
    void end() const { session.store.endGesture(); }
    [[nodiscard]] const SynthMonitor* monitor() const { const auto* e = session.synthEngine (id); return e != nullptr ? &e->monitor : nullptr; }
    [[nodiscard]] bool sounding() const { const auto* m = monitor(); return m != nullptr && m->sounding.load (std::memory_order_relaxed); }
    /** Where a control stands this moment: where modulation has it while a note sounds, otherwise where it is set. */
    [[nodiscard]] float now (int param) const { return sounding() ? monitor()->values[static_cast<std::size_t> (param)].load (std::memory_order_relaxed) : params()[param]; }
};

/** Samples dropped on a wavetable become its cycles. */
juce::Result importWavetable (const SynthLink&, int osc, const juce::File&);

/** The wave of an oscillator as it sounds, or its whole table in perspective. A click changes between the two. */
class WaveDisplay final : public juce::Component, public juce::SettableTooltipClient, public juce::FileDragAndDropTarget
{
public:
    WaveDisplay (SynthLink, int osc);
    void paint (juce::Graphics&) override;
    void mouseUp (const juce::MouseEvent& e) override { if (e.mouseWasClicked()) { deep = ! deep; repaint(); } }
    void animate();                                     // redraws if anything moved
    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int, int) override;

private:
    struct Look { WavetablePtr table; float position = 0, warp = 0, on = 0; int mode = 0; bool operator== (const Look&) const = default; };
    [[nodiscard]] Look current() const;
    SynthLink synth;
    const int osc;
    bool deep = false;
    Look shown;
};

/** Gives osc C a sound to play, all of it, and makes it play that. */
void loadSample (const SynthLink&, const std::string& source);

/** The sample of osc C with where it starts, ends and loops. Drag the lines to move them. Takes sounds from the browser and files. */
class SampleDisplay final : public juce::Component, public juce::SettableTooltipClient, public juce::FileDragAndDropTarget, public juce::DragAndDropTarget
{
public:
    explicit SampleDisplay (SynthLink);
    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override { hot = -1; repaint(); }
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void animate();
    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int, int) override;
    bool isInterestedInDragSource (const SourceDetails&) override;
    void itemDropped (const SourceDetails&) override;

private:
    [[nodiscard]] int lineAt (juce::Point<float>) const;        // the control it stands for, -1 if none is near
    [[nodiscard]] float xOf (float share) const { return 2 + share * static_cast<float> (getWidth() - 4); }
    [[nodiscard]] SamplePtr sample() const { return synth.params().sample.empty() ? nullptr : synth.session.samples.get (synth.params().sample); }
    SynthLink synth;
    int hot = -1, held = -1;
    float dot = -1;
    const SampleData* drawn = nullptr;
};

/** Draws a shape with lines: LFOs, and the curves of velocity and note.
    A double-click adds or takes away a point, dragging between points bends the line, alt leaves the grid. */
class ShapeEditor final : public juce::Component, public juce::SettableTooltipClient
{
public:
    ShapeEditor (SynthLink, std::function<int()> which);
    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override { hot = {}; repaint(); }
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    std::function<std::optional<float>()> live;         // where along the shape a dot stands
    void animate();

private:
    struct Spot { int point = -1, line = -1; bool operator== (const Spot&) const = default; };
    [[nodiscard]] const SynthShape& shape() const { return (*synth.params().shapes)[static_cast<std::size_t> (which())]; }
    void change (const juce::String& what, const std::function<void (SynthShape&)>&);
    [[nodiscard]] juce::Rectangle<float> area() const { return getLocalBounds().toFloat().reduced (6); }
    [[nodiscard]] juce::Point<float> at (float x, float y) const { const auto a = area(); return { a.getX() + x * a.getWidth(), a.getBottom() - y * a.getHeight() }; }
    [[nodiscard]] Spot spotAt (juce::Point<float>) const;
    [[nodiscard]] ShapePoint pointFor (const juce::MouseEvent&) const;
    void showMenu (Spot);
    SynthLink synth;
    std::function<int()> which;
    Spot hot, held;
    float bendFrom = 0;
    std::optional<float> dot;
};

/** What the filter lets through, measured on the filter itself. Drag to move the cutoff and the resonance. */
class FilterDisplay final : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit FilterDisplay (SynthLink);
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override { synth.end(); }
    void animate();

private:
    static constexpr int order = 12;
    using Look = std::array<float, 7>;
    [[nodiscard]] Look current() const;
    void measure();
    SynthLink synth;
    std::unique_ptr<SynthEngine> engine;                // only for this
    juce::dsp::FFT fft { order };
    Look shown {};
    std::vector<float> decibels;                        // a column each
    float cutoffFrom = 0, resonanceFrom = 0;
};

/** Six octaves to play on. */
class SynthKeyboard final : public juce::Component
{
public:
    explicit SynthKeyboard (SynthLink);
    ~SynthKeyboard() override { press (-1, 0); }
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent& e) override { press (keyAt (e.position), velocityAt (e)); }
    void mouseDrag (const juce::MouseEvent& e) override { if (const int k = keyAt (e.position); k != pressed) press (k, velocityAt (e)); }
    void mouseUp (const juce::MouseEvent&) override { press (-1, 0); }
    void animate();

private:
    static constexpr int lowest = 24, octaves = 6;
    [[nodiscard]] juce::Rectangle<float> keyArea (int pitch) const;
    [[nodiscard]] int keyAt (juce::Point<float>) const;
    [[nodiscard]] float velocityAt (const juce::MouseEvent& e) const { return juce::jlimit (0.15f, 1.0f, 0.3f + 0.8f * e.position.y / static_cast<float> (getHeight())); }
    void press (int pitch, float velocity);
    SynthLink synth;
    int pressed = -1, sounding = -1;
};

/** The pitch wheel, which springs back, or the modulation wheel. */
class SynthWheel final : public juce::Component, public juce::SettableTooltipClient
{
public:
    SynthWheel (SynthLink, bool bends);
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent& e) override { mouseDrag (e); }
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void animate();

private:
    void set (float);
    SynthLink synth;
    const bool bends;
    float shown = 0;
};
} // namespace son
