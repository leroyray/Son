#pragma once
#include "../UI/Controls.h"

namespace son
{
/** The window of a built-in effect other than the equalizer: a picture of what it does, and a dial for every
    setting, in groups. The distortion rack has a column for each of its four places instead. */
class EffectPanel final : public Panel, private Session::Listener
{
public:
    explicit EffectPanel (Session&);
    ~EffectPanel() override;
    void edit (Id track, Id slot);
    void resized() override;
    void paint (juce::Graphics&) override;
    void visibilityChanged() override { projectChanged(); }

private:
    class Dial;
    class Selector;
    class Picture;
    struct Group { const char* title; int columns; std::vector<int> settings; };        // kMix stands for the mix
    using Row = std::vector<Group>;
    struct Placed { juce::String title; juce::Rectangle<int> area; };
    using Tint = std::function<juce::Colour()>;             // asked for at every drawing, as the theme can change
    static constexpr int kMix = -1, pictureWidth = 210, headHeight = 20, dialHeight = 58;

    static std::vector<Row> design (EffectType);
    void projectChanged() override;
    void selectionChanged() override {}
    void findOne();
    void build();
    void buildRack();
    void layoutRack (juce::Rectangle<int>);
    void paintRack (juce::Graphics&);
    void fitWindow();
    void nameWindow();
    void change (const char* name, const std::function<void (EffectSlot&)>&);
    void later (const char* name, std::function<void (EffectSlot&)>);
    juce::Component& addControl (int setting, Tint, bool upright, const juce::String& caption = {});
    void showPresets();
    void showModules (int place);
    [[nodiscard]] const EffectSlot* effect() const;
    [[nodiscard]] juce::Rectangle<int> rackPlace (int) const;
    [[nodiscard]] static juce::Colour colourOf (EffectType);

    Session& session;
    Id trackId = 0, slotId = 0;
    std::vector<Id> built;                                  // what the controls were made for
    std::vector<Row> rows;
    std::vector<Placed> heads;
    std::vector<std::pair<int, std::unique_ptr<juce::Component>>> controls;     // and the setting each one holds
    std::vector<std::unique_ptr<juce::Component>> buttons;
    std::vector<std::function<void()>> updaters;
    std::unique_ptr<Picture> picture;
    CharButton presets, reset, bypass;
};
} // namespace son
