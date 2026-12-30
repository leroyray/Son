#pragma once
#include "WaveEditor.h"

namespace son
{
/** The synth's window: pages for the oscillators, the effects, the matrix and the rest above, the modulators
    and the keyboard below. Modulators are dragged onto knobs. Always this size; whoever shows it scales it. */
class SynthView final : public juce::Component, public juce::DragAndDropTarget, private juce::Timer
{
public:
    static constexpr int width = 1140, height = 654;
    enum class Page { oscillators, effects, matrix, global };

    SynthView (Session&, Id channel);
    ~SynthView() override;
    void refresh();
    void showPage (Page);
    void editWave (int osc);                            // -1 closes the editor
    /** Joins a modulator and a control, as dropping one on the other does. */
    void connect (ModSource, int param);
    /** Puts another sound in place of this one: a step through the built-in and the user's own. */
    void stepPreset (int by);
    void resized() override;
    void paint (juce::Graphics&) override;

    bool isInterestedInDragSource (const SourceDetails&) override;
    void itemDragMove (const SourceDetails&) override;
    void itemDragExit (const SourceDetails&) override;
    void itemDropped (const SourceDetails&) override;

    class Part;
    struct Modulated;

private:
    void timerCallback() override;
    void presetMenu();
    void savePreset();
    void load (const juce::String& name, const SynthParams&);
    [[nodiscard]] juce::Array<juce::File> userPresets() const;
    void aim (Modulated*);

    SynthLink synth;
    Page page = Page::oscillators;
    std::vector<std::unique_ptr<Part>> parts;           // the pages first, then what stays
    std::unique_ptr<WaveEditor> editor;
    juce::Component::SafePointer<juce::Component> aimed;
};
} // namespace son
