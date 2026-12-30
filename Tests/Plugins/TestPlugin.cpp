#include <juce_audio_processors/juce_audio_processors.h>

/*  A small, predictable VST3 for the host tests: the input times a gain, plus a square
    wave per held note at the exact sample it starts, plus the sidechain. */
class TestPlugin final : public juce::AudioProcessor
{
public:
    TestPlugin() : AudioProcessor (BusesProperties().withInput ("In", juce::AudioChannelSet::stereo()).withInput ("Side", juce::AudioChannelSet::stereo(), false)
                                       .withOutput ("Out", juce::AudioChannelSet::stereo()).withOutput ("Extra", juce::AudioChannelSet::stereo(), false))
    {
        addParameter (gain = new juce::AudioParameterFloat ({ "gain", 1 }, "Gain", 0.0f, 4.0f, 1.0f));
        addParameter (delay = new juce::AudioParameterInt ({ "delay", 1 }, "Delay", 0, 8000, 0));
        addParameter (report = new juce::AudioParameterInt ({ "report", 1 }, "Report", 0, 2, 0));   // 1 outputs the tempo, 2 makes every saved state different
    }
    const juce::String getName() const override { return "Son Test"; }
    void prepareToPlay (double, int) override { std::fill (held.begin(), held.end(), 0.0f); line.assign (16384, 0.0f); write = 0; setLatencySamples (*delay); }
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& l) const override { return l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo(); }
    void processBlock (juce::AudioBuffer<float>& b, juce::MidiBuffer& midi) override
    {
        if (getLatencySamples() != *delay) setLatencySamples (*delay);
        auto main = getBusBuffer (b, true, 0), out = getBusBuffer (b, false, 0);
        auto side = getBusCount (true) > 1 ? getBusBuffer (b, true, 1) : juce::AudioBuffer<float>();
        auto next = midi.begin();
        double bpm = 0;
        if (auto* head = getPlayHead()) if (const auto p = head->getPosition()) bpm = p->getBpm().orFallback (0.0);
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            for (; next != midi.end() && (*next).samplePosition <= i; ++next)
            {
                const auto m = (*next).getMessage();
                if (m.isNoteOn()) held[static_cast<std::size_t> (m.getNoteNumber())] = m.getFloatVelocity();
                if (m.isNoteOff()) held[static_cast<std::size_t> (m.getNoteNumber())] = 0;
            }
            float notes = 0;
            for (float v : held) notes += v;
            const float key = side.getNumChannels() > 0 ? side.getSample (0, i) : 0.0f;
            const float in = main.getNumChannels() > 0 ? main.getSample (0, i) : 0.0f;
            line[write % line.size()] = in * *gain + notes * 0.25f + key;
            const float v = line[(write - static_cast<std::size_t> (delay->get())) % line.size()];
            ++write;
            for (int c = 0; c < out.getNumChannels(); ++c) out.setSample (c, i, *report == 1 ? static_cast<float> (bpm / 1000.0) : v);
        }
        midi.clear();
    }
    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override { return new juce::GenericAudioProcessorEditor (*this); }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock& m) override { juce::MemoryOutputStream s (m, false); s.writeFloat (*gain); s.writeInt (*delay); s.writeInt (*report); s.writeInt (*report == 2 ? ++saves : 0); }
    void setStateInformation (const void* d, int n) override { juce::MemoryInputStream s (d, static_cast<std::size_t> (n), false); *gain = s.readFloat(); *delay = s.readInt(); *report = s.readInt(); }

private:
    juce::AudioParameterFloat* gain;
    juce::AudioParameterInt* delay;
    juce::AudioParameterInt* report;
    std::array<float, 128> held {};
    std::vector<float> line;
    std::size_t write = 0;
    int saves = 0;
};
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new TestPlugin(); }
