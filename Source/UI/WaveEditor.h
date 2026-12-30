#pragma once
#include "SynthDisplays.h"

namespace son
{
/** Draws the cycles of an oscillator's wavetable: by hand, by their harmonics, with a formula or from a recording.
    A built-in table becomes one of the user's own with the first change. */
class WaveEditor final : public juce::Component
{
public:
    WaveEditor (SynthLink, int osc, std::function<void()> close);
    ~WaveEditor() override;
    void resized() override;
    void paint (juce::Graphics&) override;
    /** Reads the table again if something else changed it, such as undo. */
    void refresh();
    /** Makes a whole table. What is wrong, if anything, also goes to the status line. */
    juce::String applyFormula (const juce::String&, int frames);

private:
    class Canvas;
    class Harmonics;
    class Strip;
    static constexpr std::size_t size = Wavetable::size;
    [[nodiscard]] int frames() const { return static_cast<int> (cycles.size() / size); }
    [[nodiscard]] float* current() { return cycles.data() + static_cast<std::size_t> (frame) * size; }
    void commit (const juce::String& what);
    void change (const juce::String& what, const std::function<void()>&);
    void select (int);
    void fillBetween (int total);
    void normalise();

    SynthLink synth;
    const int osc;
    std::vector<float> cycles;
    WaveSource known;
    int frame = 0;
    std::unique_ptr<Canvas> canvas;
    std::unique_ptr<Harmonics> harmonics;
    std::unique_ptr<Strip> strip;
    juce::TextEditor formula;
    std::vector<std::unique_ptr<CharButton>> buttons;
    std::unique_ptr<CharButton> apply, done;
    std::unique_ptr<juce::FileChooser> chooser;
};
} // namespace son
