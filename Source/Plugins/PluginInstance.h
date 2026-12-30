#pragma once
#include "../Utilities/Ticks.h"
#include <atomic>
#include <functional>
#include <map>
#include <juce_audio_processors/juce_audio_processors.h>
#include <memory>
#include <string>

namespace son
{
/** One loaded plugin with stereo in and out. Created, configured and destroyed on the
    message thread; the first group of functions belongs to the audio thread. */
class PluginInstance final : private juce::AudioPlayHead, private juce::AudioProcessorListener
{
public:
    /** Null when the plugin cannot be loaded, with the reason in `error`. */
    static std::shared_ptr<PluginInstance> create (const juce::PluginDescription&, double sampleRate, bool offline, juce::String& error);
    ~PluginInstance() override;

    // Audio thread. Notes take effect at the start of the next process().
    void noteOn (int pitch, float velocity) noexcept;
    void noteOff (int pitch) noexcept;
    [[nodiscard]] float parameter (int index) const noexcept { return parameters.getUnchecked (index)->getValue(); }
    void setParameter (int index, float value) noexcept { parameters.getUnchecked (index)->setValue (value); }
    /** Replaces up to kMaxSegment samples with the plugin's output. */
    void process (const PlayInfo&, const float* keyLeft, const float* keyRight, float* left, float* right, int n) noexcept;

    // Any thread
    [[nodiscard]] int latency() const noexcept { return latencySamples.load (std::memory_order_relaxed); }

    // Message thread
    /** By the id that the plugin gives it; -1 if there is none. */
    [[nodiscard]] int parameterIndex (const std::string& id) const;
    [[nodiscard]] std::string parameterName (int index) const { return parameters[index]->getName (64).toStdString(); }
    [[nodiscard]] juce::String parameterText (int index, float value) const;
    /** The ids of all parameters that a song may move. */
    [[nodiscard]] const std::vector<std::string>& automatable() const noexcept { return automatableIds; }
    void prepare (double sampleRate);
    [[nodiscard]] bool hasSidechain() const noexcept { return sideChannels > 0; }
    /** Everything the plugin saves about itself, as base64. */
    [[nodiscard]] std::string state() const;
    /** An empty state means as it was when created. */
    void setState (const std::string&);
    [[nodiscard]] juce::AudioPluginInstance& plugin() const noexcept { return *instance; }
    [[nodiscard]] std::uint32_t edits() const noexcept { return editCount; }      // grows whenever the plugin reports a change
    /** Its window has been open, so the user may have changed something. Until then, every change is the plugin's own. */
    bool windowOpened = false;
    [[nodiscard]] bool beingDragged() const noexcept { return gestures > 0; }

private:
    explicit PluginInstance (std::unique_ptr<juce::AudioPluginInstance>);
    void chooseLayout();
    juce::Optional<PositionInfo> getPosition() const override;
    void audioProcessorParameterChanged (juce::AudioProcessor*, int, float) override;
    void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails&) override;
    void audioProcessorParameterChangeGestureBegin (juce::AudioProcessor*, int) override;
    void audioProcessorParameterChangeGestureEnd (juce::AudioProcessor*, int) override;

    std::unique_ptr<juce::AudioPluginInstance> instance;
    std::atomic<bool> ready { false };
    std::atomic<int> latencySamples { 0 };
    juce::AudioBuffer<float> buffer;
    juce::MidiBuffer midi;
    PlayInfo now;
    int channels = 0, mainInputs = 0, sideStart = 0, sideChannels = 0, mainOutputs = 0;
    std::string initialState;
    juce::Array<juce::AudioProcessorParameter*> parameters;
    std::map<std::string, int> parameterIds;
    std::vector<std::string> automatableIds;
    std::uint32_t editCount = 0;
    int gestures = 0;
};

/** Finds the running plugin of a channel or effect slot; null when there is none. */
using PluginLookup = std::function<std::shared_ptr<PluginInstance> (std::uint32_t owner)>;
} // namespace son
