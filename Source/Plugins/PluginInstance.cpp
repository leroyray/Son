#include "PluginInstance.h"

namespace son
{
namespace { bool onMessageThread() noexcept { return juce::MessageManager::existsAndIsCurrentThread(); } }

std::shared_ptr<PluginInstance> PluginInstance::create (const juce::PluginDescription& description, double rate, bool offline, juce::String& error)
{
    juce::VST3PluginFormat format;
    auto loaded = format.createInstanceFromDescription (description, rate, kMaxSegment, error);
    if (loaded == nullptr)
    {
        if (error.isEmpty()) error = "it could not be loaded";
        return nullptr;
    }
    loaded->setNonRealtime (offline);
    std::shared_ptr<PluginInstance> made (new PluginInstance (std::move (loaded)));
    made->prepare (rate);
    made->initialState = made->state();
    return made;
}

PluginInstance::PluginInstance (std::unique_ptr<juce::AudioPluginInstance> loaded) : instance (std::move (loaded))
{
    chooseLayout();
    parameters = instance->getParameters();
    for (int i = 0; i < parameters.size(); ++i)
        if (const auto* p = dynamic_cast<juce::HostedAudioProcessorParameter*> (parameters[i]))
        {
            const auto id = p->getParameterID().toStdString();
            parameterIds.emplace (id, i);
            if (p->isAutomatable()) automatableIds.push_back (id);
        }
    instance->setPlayHead (this);
    instance->addListener (this);
    midi.ensureSize (8192);                          // more notes than one segment can hold
    channels = std::max (instance->getTotalNumInputChannels(), instance->getTotalNumOutputChannels());
    buffer.setSize (std::max (2, channels), kMaxSegment);
}

PluginInstance::~PluginInstance()
{
    instance->removeListener (this);
    instance->setPlayHead (nullptr);
    instance->releaseResources();
}

void PluginInstance::chooseLayout()
{
    // Stereo with a sidechain if the plugin has one, then simpler arrangements, then whatever it starts with.
    using Set = juce::AudioChannelSet;
    const auto stereo = Set::stereo(), mono = Set::mono(), off = Set::disabled();
    const int inputs = instance->getBusCount (true), outputs = instance->getBusCount (false);
    for (const auto& [in, side, out] : std::initializer_list<std::tuple<Set, Set, Set>> { { stereo, stereo, stereo }, { stereo, mono, stereo }, { stereo, off, stereo },
                                                                                          { off, off, stereo }, { mono, off, stereo }, { mono, off, mono }, { off, off, mono } })
    {
        juce::AudioProcessor::BusesLayout layout;
        for (int i = 0; i < inputs; ++i)  layout.inputBuses.add (i == 0 ? in : i == 1 ? side : off);
        for (int i = 0; i < outputs; ++i) layout.outputBuses.add (i == 0 ? out : off);
        if (instance->setBusesLayout (layout)) break;
    }
    if (inputs > 0)  mainInputs = instance->getChannelCountOfBus (true, 0);
    if (outputs > 0) mainOutputs = instance->getChannelCountOfBus (false, 0);
    if (inputs > 1 && instance->getChannelCountOfBus (true, 1) > 0)
    {
        sideChannels = instance->getChannelCountOfBus (true, 1);
        sideStart = instance->getChannelIndexInProcessBlockBuffer (true, 1, 0);
    }
}

void PluginInstance::prepare (double rate)
{
    ready.store (false, std::memory_order_release);
    instance->releaseResources();                    // or an unchanged rate would be ignored
    instance->setRateAndBufferSizeDetails (rate, kMaxSegment);
    instance->prepareToPlay (rate, kMaxSegment);
    latencySamples = instance->getLatencySamples();
    ready.store (true, std::memory_order_release);
}

void PluginInstance::noteOn (int pitch, float velocity) noexcept  { midi.addEvent (juce::MidiMessage::noteOn (1, pitch, std::max (0.008f, velocity)), 0); }
void PluginInstance::noteOff (int pitch) noexcept                 { midi.addEvent (juce::MidiMessage::noteOff (1, pitch), 0); }

void PluginInstance::process (const PlayInfo& info, const float* keyLeft, const float* keyRight, float* left, float* right, int n) noexcept
{
    const auto silence = [&] { std::fill (left, left + n, 0.0f); std::fill (right, right + n, 0.0f); };
    if (! ready.load (std::memory_order_acquire)) { midi.clear(); silence(); return; }
    now = info;
    buffer.setSize (buffer.getNumChannels(), n, false, false, true);     // never grows, so never allocates
    buffer.clear();
    if (mainInputs == 1) for (int i = 0; i < n; ++i) buffer.setSample (0, i, 0.5f * (left[i] + right[i]));
    if (mainInputs >= 2) { buffer.copyFrom (0, 0, left, n); buffer.copyFrom (1, 0, right, n); }
    if (keyLeft != nullptr && sideChannels == 1) for (int i = 0; i < n; ++i) buffer.setSample (sideStart, i, 0.5f * (keyLeft[i] + keyRight[i]));
    if (keyLeft != nullptr && sideChannels >= 2) { buffer.copyFrom (sideStart, 0, keyLeft, n); buffer.copyFrom (sideStart + 1, 0, keyRight, n); }

    instance->processBlock (buffer, midi);
    midi.clear();                                    // what the plugin plays itself is not used

    if (mainOutputs == 0) { silence(); return; }
    const float* l = buffer.getReadPointer (0);
    const float* r = buffer.getReadPointer (mainOutputs > 1 ? 1 : 0);
    float check = 0;
    for (int i = 0; i < n; ++i) { left[i] = l[i]; right[i] = r[i]; check += std::abs (l[i]) + std::abs (r[i]); }
    if (! std::isfinite (check)) silence();          // a broken plugin must not poison what comes after it
}

juce::Optional<juce::AudioPlayHead::PositionInfo> PluginInstance::getPosition() const
{
    const auto quarters = [] (Tick t) { return static_cast<double> (t) / static_cast<double> (kPPQ); };
    PositionInfo p;
    p.setBpm (now.bpm);
    p.setTimeSignature (juce::AudioPlayHead::TimeSignature { now.timeSignature.numerator, now.timeSignature.denominator });
    p.setTimeInSamples (now.samples);
    p.setTimeInSeconds (ticksToSeconds (now.ticks, now.bpm));
    p.setPpqPosition (now.ticks / static_cast<double> (kPPQ));
    p.setPpqPositionOfLastBarStart (quarters (floorTo (static_cast<Tick> (now.ticks), now.timeSignature.barTicks())));
    p.setIsPlaying (now.playing);
    p.setIsRecording (now.recording);
    p.setIsLooping (now.looping);
    p.setLoopPoints (juce::AudioPlayHead::LoopPoints { quarters (now.loopStart), quarters (now.loopEnd) });
    return p;
}

int PluginInstance::parameterIndex (const std::string& id) const { const auto it = parameterIds.find (id); return it != parameterIds.end() ? it->second : -1; }

juce::String PluginInstance::parameterText (int index, float value) const
{
    const auto* p = parameters[index];
    const auto text = p->getText (value, 32), unit = p->getLabel();
    return unit.isEmpty() || text.endsWith (unit) ? text : text + " " + unit;
}

std::string PluginInstance::state() const
{
    juce::MemoryBlock data;
    instance->getStateInformation (data);
    return data.isEmpty() ? std::string() : juce::Base64::toBase64 (data.getData(), data.getSize()).toStdString();
}

void PluginInstance::setState (const std::string& text)
{
    juce::MemoryOutputStream data;
    if (juce::Base64::convertFromBase64 (data, juce::String (text.empty() ? initialState : text)) && data.getDataSize() > 0)
        instance->setStateInformation (data.getData(), static_cast<int> (data.getDataSize()));
}

// Meters and other values a plugin sends out arrive on the audio thread. Only what the user does counts as an edit.
void PluginInstance::audioProcessorParameterChanged (juce::AudioProcessor*, int, float) { if (onMessageThread()) ++editCount; }
void PluginInstance::audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails& d)
{
    if (d.latencyChanged) latencySamples = instance->getLatencySamples();
    if (onMessageThread() && (d.nonParameterStateChanged || d.programChanged)) ++editCount;
}
void PluginInstance::audioProcessorParameterChangeGestureBegin (juce::AudioProcessor*, int) { if (onMessageThread()) ++gestures; }
void PluginInstance::audioProcessorParameterChangeGestureEnd (juce::AudioProcessor*, int) { if (onMessageThread()) { gestures = std::max (0, gestures - 1); ++editCount; } }
} // namespace son
