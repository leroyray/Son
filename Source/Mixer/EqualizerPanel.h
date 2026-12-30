#pragma once
#include "../UI/Controls.h"
#include <juce_dsp/juce_dsp.h>

namespace son
{
[[nodiscard]] EffectSlot* findEffect (Project&, Id track, Id slot);
[[nodiscard]] const EffectSlot* findEffect (const Project&, Id track, Id slot);
/** Makes every band flat again, as in a new equalizer. The mix and bypass stay. One undo step. */
void resetEqualizer (Session&, Id track, Id slot);
/** The colours of the seven bands. */
[[nodiscard]] juce::Colour bandColour (int band);

/** An equalizer's response over the live spectrum of its track, with a numbered handle for every band.
    The mixer shows a small one and the equalizer's own window a big one. */
class EqualizerCurve final : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    EqualizerCurve (Session&, bool big);
    ~EqualizerCurve() override;
    void setEffect (Id track, Id slot);
    int chosen = 2;                                         // the band last touched, from 0
    std::function<void()> onChoose;

    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override { hover = -1; repaint(); }
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    static constexpr int kLowCut = 7, kHighCut = 8, kHandles = 9;   // after the bands
    void timerCallback() override;
    void watch (bool);
    void edit (const std::function<void (EffectSlot&)>&);
    [[nodiscard]] const EffectSlot* effect() const { return findEffect (session.project(), trackId, slotId); }
    [[nodiscard]] juce::Rectangle<int> plot() const;
    [[nodiscard]] float xFor (double hz) const;
    [[nodiscard]] double hzFor (float x) const;
    [[nodiscard]] float yFor (float db) const;
    [[nodiscard]] float dbFor (float y) const;
    [[nodiscard]] juce::Point<int> handle (const EffectSlot&, int i) const;
    [[nodiscard]] int nearest (juce::Point<int>) const;
    void paintRulers (juce::Graphics&, juce::Rectangle<int>) const;

    Session& session;
    const bool big;
    Id trackId = 0, slotId = 0;
    int held = -1, hover = -1;
    juce::Point<int> grab;
    juce::dsp::FFT fft { 12 };
    juce::dsp::WindowingFunction<float> window { TrackScope::size, juce::dsp::WindowingFunction<float>::hann };
    std::array<float, TrackScope::size> latest {};
    std::vector<float> work, levels;                        // levels: 0 to 1, one for each column of the plot
    bool lit = false, watching = false;
};

/** The equalizer's own window: the big curve, a level, frequency and width for each band, and a list of them. */
class EqualizerPanel final : public Panel, private Session::Listener
{
public:
    explicit EqualizerPanel (Session&);
    ~EqualizerPanel() override;
    void edit (Id track, Id slot);
    void resized() override;
    void paint (juce::Graphics&) override;
    void visibilityChanged() override { projectChanged(); }

private:
    class Level;
    void projectChanged() override;
    void selectionChanged() override {}
    void aim();
    void findOne();
    [[nodiscard]] const EffectSlot* effect() const { return findEffect (session.project(), trackId, slotId); }
    [[nodiscard]] juce::Rectangle<int> side() const { return content().removeFromRight (360); }

    Session& session;
    Id trackId = 0, slotId = 0;
    EqualizerCurve curve;
    std::vector<std::pair<std::unique_ptr<BoundSlider>, int>> controls;     // and the parameter each one holds, -1 for the mix
    std::array<Level*, 8> levels {};                                        // the last is the main level
    std::array<Knob*, 7> frequencies {}, widths {};
    std::array<LineSlider*, 3> lines {};
    CharButton presets, bypass, reset;
};
} // namespace son
