#pragma once
#include "Controls.h"

namespace son
{
/** The selected channel's instrument: the sampler with its sound, envelopes and LFOs, the synth, or a
    plugin's details. A sound dropped here becomes the sampler's sound. */
class InstrumentPanel final : public Panel, public juce::DragAndDropTarget, public juce::FileDragAndDropTarget, private Session::Listener
{
public:
    explicit InstrumentPanel (Session&);
    ~InstrumentPanel() override;
    void resized() override;
    void paint (juce::Graphics&) override;

    enum class Page { sound, shape };
    enum class Shaped { volume, panning, pitch, cutoff };       // what the second page's envelope and LFO move
    void showPage (Page);
    void showShaped (Shaped);

    bool isInterestedInDragSource (const SourceDetails&) override;
    void itemDragEnter (const SourceDetails&) override { setDropping (true); }
    void itemDragExit (const SourceDetails&) override { setDropping (false); }
    void itemDropped (const SourceDetails&) override;
    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void fileDragEnter (const juce::StringArray&, int, int) override { setDropping (true); }
    void fileDragExit (const juce::StringArray&) override { setDropping (false); }
    void filesDropped (const juce::StringArray&, int, int) override;

private:
    class Controls;
    class SoundPage;
    class ShapePage;
    class SynthPage;
    class Wave;
    class LfoGraph;
    class RootKeys;
    void projectChanged() override;
    void selectionChanged() override { projectChanged(); }
    void build();
    void browse();
    void setDropping (bool on) { if (std::exchange (dropping, on) != on) repaint(); }
    [[nodiscard]] const Channel* channel() const { return session.project().findChannel (session.channel()); }
    [[nodiscard]] juce::Rectangle<int> body() const { return content().withTrimmedTop (58); }

    Session& session;
    Page page = Page::sound;
    Shaped shaped = Shaped::volume;
    Id builtFor = 0;
    ChannelType builtType = ChannelType::sampler;
    IconButton soundTab, shapeTab;
    CharButton openButton, route;
    std::unique_ptr<Controls> header, controls;
    juce::Viewport viewport;
    std::unique_ptr<juce::FileChooser> chooser;
    bool dropping = false;
};
} // namespace son
