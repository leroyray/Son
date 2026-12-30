#pragma once
#include "../Plugins/PluginInstance.h"
#include "../Project/Model.h"
#include "Effects.h"
#include <map>
#include <set>
#include <tuple>

/*  The mixer as the audio thread runs it. Nodes are channels and mixer tracks; every
    connection between them is an edge with its own gain ramp and delay. Runtimes hold
    the sound in progress and are shared by successive plans, so edits do not cut it.
    Anything taken away stays in the plan until it has faded out. */
namespace son
{
/** Moves a gain to its target over a few milliseconds. */
struct GainRamp
{
    float now = 0;
    float advance (float target, float amount) noexcept
    {
        now += (target - now) * amount;
        if (std::abs (target - now) < 1.0e-5f) now = target;
        return now;
    }
};

class EdgeRuntime
{
public:
    explicit EdgeRuntime (bool fade) : fadeIn (fade) {}
    void add (const float* left, const float* right, bool silent, float targetGain, int delay, double rate, float* toLeft, float* toRight, int n, bool automated = false) noexcept;
    /** For a connection that had to go at once, as its source now hears its target: the last level dies away. */
    void settle (double rate, float* toLeft, float* toRight, int n) noexcept;
    std::atomic<bool> idle { false };           // has reached zero and stayed there
    static constexpr int longestDelay = 16000;

private:
    bool fadeIn, primed = false;
    GainRamp gain;
    float lastLeft = 0, lastRight = 0;
    std::array<float, 16384> ringLeft {}, ringRight {};
    std::uint32_t write = 0;
    int delayNow = 0, delayNext = 0, fadeLeft = 0, silentFor = 0, filled = 0;
};

class EffectRuntime
{
public:
    EffectRuntime (EffectType, double sampleRate, bool fadeIn, std::shared_ptr<PluginInstance> = {});
    void process (const EffectSlot&, bool leaving, bool keyed, const PlayInfo&, float* left, float* right, int n, bool automated = false) noexcept;
    [[nodiscard]] int latency() const noexcept { return std::min (processor->latency(), static_cast<int> (mask)); }
    [[nodiscard]] const PluginInstance* plugin() const noexcept { return hosted.get(); }
    [[nodiscard]] float takeReduction() noexcept { return processor->reduction.load (std::memory_order_relaxed); }
    void clearKey() noexcept { keyLeft.fill (0); keyRight.fill (0); }

    std::array<float, kMaxSegment> keyLeft {}, keyRight {};
    std::atomic<bool> idle { false };           // passes its input through untouched, ready to be dropped

private:
    const EffectInfo& info;
    double rate;
    bool fadeIn, primed = false;
    std::shared_ptr<PluginInstance> hosted;
    std::unique_ptr<EffectProcessor> processor;
    EffectValues values {};
    GainRamp wet, delayed, direct;              // effect, input in step with the effect, input as it came
    std::uint32_t mask;                         // plugins may be thousands of samples late
    std::vector<float> ringLeft, ringRight;
    std::uint32_t write = 0;
    int filled = 0;                             // samples heard so far, until there are as many as the effect is late
};

/** The latest sound of a track for a spectrum on screen. Written only while somebody looks. */
struct TrackScope
{
    static constexpr std::uint32_t size = 4096;
    std::atomic<bool> watched { false };
    std::atomic<std::uint32_t> index { 0 };
    std::array<std::atomic<float>, size> samples {};
};

struct TrackMeter { std::atomic<float> left { 0 }, right { 0 }; };  // the UI takes peaks with exchange(0)

class TrackRuntime
{
public:
    std::array<float, kMaxSegment> inLeft {}, inRight {};           // edges add here
    std::array<float, kMaxSegment> preLeft {}, preRight {}, postLeft {}, postRight {};
    TrackMeter meter;
    TrackScope scope;
    GainRamp gainLeft, gainRight, gate, width;
    std::int64_t quietSamples = 0;
    bool primed = false, silent = true;
};

struct PlanEdge
{
    std::shared_ptr<EdgeRuntime> runtime;
    std::shared_ptr<TrackRuntime> target;       // kept alive along with the buffers below
    std::shared_ptr<EffectRuntime> targetEffect;
    float* toLeft = nullptr;
    float* toRight = nullptr;
    float gain = 0;
    int delay = 0;
    bool preFader = false;
    Id sendTo = 0;                              // the mixer track, for sends
    bool isSend = false, automated = false;
};
struct PlanSlot { EffectSlot settings; std::shared_ptr<EffectRuntime> runtime; bool leaving = false, keyed = false; int delay = 0; bool automated = false; };
struct PlanTrack
{
    Id id = 0;
    std::shared_ptr<TrackRuntime> runtime;
    std::vector<PlanSlot> slots;
    std::vector<PlanEdge> edges;
    float volume = 0, pan = 0, gate = 0, width = 1;
    bool invertLeft = false, invertRight = false, automated = false;
    int arrives = 0, leaves = 0;                // how many samples late the signal is at its input and at its fader
};
struct MixerPlan
{
    std::vector<PlanTrack> tracks;              // every track comes after the ones that feed it
    std::vector<std::vector<PlanEdge>> channelEdges;
    std::vector<std::vector<PlanEdge>> clipEdges;   // for the audio clips of each playlist track, then of each sound; empty where there are none
    std::vector<PlanEdge> cuts;                 // connections that could not stay to fade
    std::shared_ptr<TrackRuntime> master;       // its post-fader buffers are the output
    int latency = 0;                            // samples from a channel to the output
};

/** Runs one track: effects, width, fader, meter, then its outgoing edges. Audio thread. */
void processTrack (const PlanTrack&, const PlayInfo&, double sampleRate, int n) noexcept;

/** Turns the project's mixer into a MixerPlan. Message thread. */
class MixerBuilder
{
public:
    MixerPlan build (const Project&, double sampleRate);
    std::set<Id> monitored;                     // playlist tracks that need a route even without audio clips
    PluginLookup plugins;                       // without it, plugin slots are passed over
    [[nodiscard]] std::pair<float, float> takePeaks (Id track);
    [[nodiscard]] float reduction (Id slot) const;
    /** Copies what a track last sent to its fader. False when there is no such track. */
    bool readScope (Id track, std::array<float, TrackScope::size>&) const;
    void watchScope (Id track, bool);

private:
    enum class Kind { channel,                  // also playlist tracks and sounds, whose ids never clash with channels
                       output, send, preSend, sidechain };
    using Key = std::tuple<Kind, Id, Id>;       // what, from, to (an effect id for sidechains)
    struct EdgeMemory { std::shared_ptr<EdgeRuntime> runtime; int age = 0; };
    struct SlotMemory { EffectSlot settings; std::shared_ptr<EffectRuntime> runtime; bool leaving = false; int age = 0; };
    struct TrackMemory { std::shared_ptr<TrackRuntime> runtime; MixerTrack model; std::vector<SlotMemory> chain; bool leaving = false; };
    void updateChain (TrackMemory&, bool fade);

    double rate = 0;
    std::map<Id, TrackMemory> tracks;
    std::map<Key, EdgeMemory> edges;
};
} // namespace son
