#pragma once
#include "../Instruments/ChannelRuntime.h"
#include "../Automation/Automation.h"
#include "AudioClips.h"
#include <functional>
#include <unordered_map>

namespace son
{
struct PlanEvent
{
    Tick start = 0, length = 0;
    int channel = 0;                 // index into RenderPlan::channels
    int pitch = kMiddleC;
    float velocity = 0, probability = 1;
    bool step = false;               // from the rack, not a note with a length
};

struct PlanChannel
{
    ChannelSettings settings;
    std::shared_ptr<ChannelRuntime> runtime;
};

/** What a plugin's setting was before automation took over, to be put back afterwards. Audio thread. */
struct PluginHold { std::atomic<bool> active { false }; float own = 0; };

/** A control that automation clips move. The audio thread writes its value into the plan before every segment. */
struct PlanAutomation
{
    AutomationLane lane;
    ParamScale scale;
    float own = 0;                   // the value before the first clip
    float* to = nullptr;             // in this same plan; null for a plugin's setting
    int delay = 0;                   // how many samples late the sound arrives where the control acts
    Tick delayTicks = 0;
    std::shared_ptr<PluginInstance> plugin;
    int parameter = -1;
    std::shared_ptr<PluginHold> hold;
};

/** Everything the audio thread needs to play a pattern or the song. Built on the message
    thread and swapped in atomically; from then on only the audio thread touches it. */
struct RenderPlan
{
    std::vector<PlanChannel> channels;
    std::vector<PlanEvent> events;   // sorted by start
    std::vector<PlanAudioTrack> audio;
    std::vector<PlanAutomation> automation;
    std::vector<Tick> edges;         // where audio clips start and end and automation jumps, sorted
    Tick length = kPPQ * 4;
    Tick loopStart = 0, loopEnd = kPPQ * 4;
    bool hasLoopRegion = false;
    double bpm = 140.0;
    TimeSignature timeSignature;
    MixerPlan mixer;
};

using SampleLookup = std::function<SamplePtr (const std::string& source)>;
/** Finds the stretched version of a sample; null while it is being made. */
using StretchLookup = std::function<SamplePtr (const SamplePtr&, double stretch, double semitones)>;

/** What an audio clip plays right now. Until its stretched version is ready that is the file itself,
    at a speed that keeps it in time, so only the pitch is not right yet. */
struct ClipAudio
{
    SamplePtr sample;
    double framesPerSecond = 0;      // of the region's time
    bool ready = false;
};
[[nodiscard]] ClipAudio audioOf (const AudioRegion&, const SampleLookup&, const StretchLookup&);

/** Compiles projects into plans and keeps each channel's runtime alive between them. */
class PlanBuilder
{
public:
    std::unique_ptr<RenderPlan> build (const Project&, Id patternId, const SampleLookup&);
    std::unique_ptr<RenderPlan> buildSong (const Project&, const SampleLookup&);
    [[nodiscard]] float takePeak (Id channel);
    /** What a synth channel is doing; null if it has not been built yet. */
    [[nodiscard]] const SynthEngine* synth (Id channel) const { const auto it = synths.find (channel); return it == synths.end() ? nullptr : it->second.engine.get(); }
    [[nodiscard]] std::shared_ptr<const SynthTables> synthTables (Id channel) const { const auto it = synths.find (channel); return it == synths.end() ? nullptr : it->second.tables; }
    /** Effects are built for one rate; changing it starts them afresh. */
    void setSampleRate (double r) noexcept { sampleRate = r; }
    void setPlugins (PluginLookup lookup) { mixer.plugins = std::move (lookup); }
    /** Inputs heard live, by playlist track. */
    void setMonitors (std::map<Id, InputPair>);
    void setStretch (StretchLookup s) { stretched = std::move (s); }
    MixerBuilder mixer;
    /** The automation of the song that was built last; empty after a pattern. */
    [[nodiscard]] const std::map<AutomationTarget, AutomationLane>& automation() const noexcept { return lanes; }

private:
    std::unique_ptr<RenderPlan> prepare (const Project&, const SampleLookup&);  // channels and settings, no events
    /** Everything about a synth that has to be made outside the audio thread. */
    struct SynthParts
    {
        std::shared_ptr<SynthEngine> engine;
        std::shared_ptr<const SynthTables> tables;
        SynthFx fx;
        // What the tables were made from.
        std::array<WaveSource, kSynthOscs> waves;
        std::string noise;
        Cow<SynthShapes> shapes;
    };
    void prepareSynth (SynthParts&, const SynthParams&, const SampleLookup&);
    std::unordered_map<Id, SynthParts> synths;
    double sampleRate = 48000.0;
    std::unordered_map<Id, std::shared_ptr<ChannelRuntime>> runtimes;
    std::unordered_map<Id, std::shared_ptr<AudioTrackRuntime>> audioRuntimes;
    std::map<double, std::shared_ptr<const SincTable>> sincs;
    std::map<Id, InputPair> monitors;
    StretchLookup stretched;
    void automate (const Project&, RenderPlan&);
    struct HoldMemory { std::weak_ptr<PluginInstance> plugin; int parameter = -1; std::shared_ptr<PluginHold> hold; bool leaving = false; };
    std::map<AutomationTarget, AutomationLane> lanes;
    std::map<AutomationTarget, HoldMemory> holds;
};

/** Sorts events and clips and finds the edges after they were changed. */
void finishPlan (RenderPlan&);
/** Everything a pattern plays, from tick zero, in no particular order. `channel` is the channel's position in the project. */
[[nodiscard]] std::vector<PlanEvent> patternEvents (const Project&, const Pattern&);
/** Where a step sounds once swing is applied. */
[[nodiscard]] Tick swungStepStart (int step, float swing) noexcept;
} // namespace son
