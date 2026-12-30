#pragma once
#include "../Automation/Curve.h"
#include "../Instruments/SynthModel.h"
#include "../Mixer/EffectInfo.h"
#include "../Utilities/Cow.h"
#include "../Utilities/Ticks.h"
#include <algorithm>
#include <array>
#include <map>
#include <string>
#include <utility>
#include <vector>

/*  The project model: plain values, no JUCE, no threads, no UI. */
namespace son
{
using Id = std::uint32_t;
inline constexpr int kDefaultSteps = 16, kMaxSteps = 256, kMiddleC = 60;
inline constexpr float kDefaultVelocity = 0.8f;
inline constexpr double kMinBpm = 20.0, kMaxBpm = 300.0;

struct Note
{
    Tick start = 0, length = kStepTicks;
    int pitch = kMiddleC;
    float velocity = kDefaultVelocity;
    float probability = 1.0f;
    bool muted = false;
    bool operator== (const Note&) const = default;
    [[nodiscard]] Tick end() const noexcept { return start + length; }
};

struct Step
{
    bool on = false;
    float velocity = kDefaultVelocity;
    float probability = 1.0f;
    int pitchOffset = 0;
    bool operator== (const Step&) const = default;
};

/** What one channel plays inside one pattern: steps, or piano roll notes. */
struct ChannelPart
{
    std::vector<Step> steps = std::vector<Step> (kDefaultSteps);
    std::vector<Note> notes;
    bool usesNotes = false;
    bool operator== (const ChannelPart&) const = default;
};

struct Pattern
{
    Id id = 0;
    std::string name;
    int colour = 0;                 // index into the theme's clip colours
    int stepCount = kDefaultSteps;
    std::map<Id, ChannelPart> parts; // by channel id
    bool operator== (const Pattern&) const = default;
};

struct Envelope
{
    float attack = 0.002f, decay = 0.2f, sustain = 0.7f, release = 0.15f; // seconds, sustain 0..1
    float delay = 0.0f, hold = 0.0f;                                      // seconds before the attack and at the top
    bool operator== (const Envelope&) const = default;
};

enum class Wave { sine, triangle, saw, square, noise };
enum class FilterType { lowpass, bandpass, highpass };

/** A slow oscillator that starts over with every note. */
struct Lfo
{
    Wave shape = Wave::sine;        // not noise
    float hz = 4.0f, depth = 0.0f;  // depth 0..1 of what it moves
    float delay = 0.0f, attack = 0.0f;  // seconds until it starts, and until it reaches its depth
    bool operator== (const Lfo&) const = default;
};

/** Moves a sampler setting over the course of a note. */
struct Modulation
{
    Envelope env { 0.01f, 0.3f, 0.0f, 0.1f };
    bool envOn = false;
    float amount = 0.0f;            // -1..1 of the range below
    Lfo lfo;
    bool operator== (const Modulation&) const = default;
    [[nodiscard]] bool active() const noexcept { return reach() != 0.0f || lfo.depth != 0.0f; }
    /** What the envelope moves: nothing while it is off. */
    [[nodiscard]] float reach() const noexcept { return envOn ? amount : 0.0f; }
};
inline constexpr float kPitchSpan = 24.0f, kLfoPitchSpan = 12.0f, kCutoffSpan = 5.0f;   // semitones, semitones, octaves
inline constexpr float kMinSampleTime = 0.25f, kMaxSampleTime = 4.0f;

/** How a sampler's volume runs while its envelope is off: up at once, and down without a click when the note ends. */
inline constexpr Envelope kPlainEnvelope { 0.0005f, 0.05f, 1.0f, 0.05f };

/** What a sampler's TIME does: keep the pitch, or play faster and slower like a tape. */
enum class TimeMode { stretch, resample };

struct SamplerParams
{
    std::string source;             // "builtin:kick", or a path (relative to the project when collected)
    int rootNote = kMiddleC;
    Envelope env = kPlainEnvelope;  // its sustain also marks how much carries on after the note, for the release to fade
    bool envOn = false;             // otherwise kPlainEnvelope
    bool oneShot = true;            // steps play to the end of the sound, unless it loops; notes always end when they end
    float pitch = 0.0f, cents = 0.0f;           // on top of the note
    float time = 1.0f;                          // 2 = twice as long
    TimeMode timeMode = TimeMode::stretch;
    bool removeDc = false, normalized = false, reversed = false, inverted = false, swapped = false;
    // What plays, as shares of the sample the way it is heard, so after reversing.
    float start = 0.0f, end = 1.0f;
    float fadeIn = 0.0f, fadeOut = 0.0f;        // seconds at the original pitch
    bool loop = false, pingPong = false;
    float loopStart = 0.0f, loopEnd = 1.0f;
    bool filter = false;
    FilterType filterType = FilterType::lowpass;
    float cutoffHz = 4000.0f, resonance = 0.2f;
    Lfo volumeLfo;
    Modulation panMod, pitchMod, cutoffMod;     // the cutoff moves only with the filter on
    bool operator== (const SamplerParams&) const = default;
    /** Needs a version of the sound made by the Stretcher. */
    [[nodiscard]] bool stretches() const noexcept { return time != 1.0f && timeMode == TimeMode::stretch; }
};

/** Which plugin to use, and its settings the way the plugin saves them. */
struct PluginRef
{
    std::string name, vendor;
    int uid = 0;                    // the same on every computer
    Cow<std::string> state;         // base64; empty = as the plugin starts
    std::string preset;             // the user's preset it was last loaded from or saved as
    bool operator== (const PluginRef&) const = default;
};

enum class ChannelType { sampler, synth, plugin };

struct Channel
{
    Id id = 0;
    std::string name;
    int colour = 0;
    ChannelType type = ChannelType::sampler;
    bool mute = false, solo = false;
    float volume = 0.75f;           // linear gain
    float pan = 0.0f;               // -1..1
    Id mixerTrack = 0;              // 0 = straight to the master
    SynthParams synth;
    SamplerParams sampler;
    PluginRef plugin;
    bool operator== (const Channel&) const = default;
};

inline constexpr int kEffectSlots = 10;
inline constexpr Id kMasterId = 0;
inline constexpr float kMaxFader = 2.0f;    // +6 dB
inline constexpr int kDefaultInserts = 15;   // mixer tracks of a new project

struct EffectSlot
{
    Id id = 0;                      // identifies the running instance; 0 when empty
    EffectType type = EffectType::none;
    bool bypass = false;
    float mix = 1.0f;               // 0 = dry, 1 = wet
    EffectValues values {};
    Id sidechain = 0;               // mixer track whose signal drives the effect; 0 = its own input
    PluginRef plugin;               // for EffectType::plugin
    bool operator== (const EffectSlot&) const = default;
};

struct Send
{
    Id target = 0;
    float level = 0.5f;             // linear gain
    bool preFader = false;
    bool operator== (const Send&) const = default;
};

/** The master is track 0, always first, and has no output or sends. */
struct MixerTrack
{
    Id id = kMasterId;
    std::string name = "Master";
    int colour = 0;
    float volume = 1.0f, pan = 0.0f;
    float width = 1.0f;             // 0 = mono, 1 = unchanged, 2 = twice as wide
    bool mute = false, solo = false, invertLeft = false, invertRight = false;
    Id output = kMasterId;
    std::vector<Send> sends;
    std::array<EffectSlot, kEffectSlots> slots;
    bool operator== (const MixerTrack&) const = default;
};

struct Track
{
    Id id = 0;
    std::string name;
    int colour = 0, height = 40;
    bool mute = false, solo = false;
    Id mixerTrack = kMasterId;      // where its audio clips go; patterns use their channels' routes
    bool operator== (const Track&) const = default;
};

/** Where a pass of a looped recording begins in its file, in seconds. */
struct TakeStart { double at = 0; bool operator== (const TakeStart&) const = default; };

/** The part of an audio file that a clip plays. Nothing here changes the file. Times are in
    seconds, because audio keeps its speed when the tempo changes. */
struct AudioRegion
{
    std::string source;             // a path (relative to the project when collected)
    std::string name;
    int colour = 2;
    double fileSeconds = 0;
    double offset = 0;              // where in the file it begins, counted from the end when reversed
    double seconds = 0;             // length; the clip's length in ticks follows from it
    double fadeIn = 0, fadeOut = 0;
    float gain = 1.0f;
    bool reversed = false;
    // All times above are as heard, after stretching.
    double stretch = 1.0;           // 2 = twice as long as the file
    double semitones = 0;
    double sourceBpm = 0;           // follows the song's tempo from this one; 0 = keeps its own speed
    std::vector<TakeStart> takes;   // more than one after recording in a loop
    int take = 0;                   // the one that plays
    bool operator== (const AudioRegion&) const = default;
};
inline constexpr float kMaxClipGain = 15.85f;   // +24 dB

inline constexpr double kMinStretch = 0.05, kMaxStretch = 20.0, kMaxSemitones = 24.0;

/** Plays a pattern on a track, or part of an audio file, or moves a control. A clip longer than its pattern repeats it. */
struct Clip
{
    Id id = 0, track = 0, pattern = 0;
    Tick start = 0, length = 0;
    Tick offset = 0;                // where in the pattern or curve the clip begins
    bool muted = false;
    AudioRegion audio;              // used instead of the pattern when it has a source
    Cow<AutomationCurve> automation;// used instead of the pattern when it has a target
    bool operator== (const Clip&) const = default;
    [[nodiscard]] bool isAudio() const noexcept { return ! audio.source.empty(); }
    [[nodiscard]] bool isAutomation() const noexcept { return ! automation->target.param.empty(); }
    [[nodiscard]] bool isPattern() const noexcept { return ! isAudio() && ! isAutomation(); }
    [[nodiscard]] Tick end() const noexcept { return start + length; }
};
using Clips = std::vector<Clip>;

/** An audio file that was imported or recorded. It stays listed when its clips are gone. */
struct Sound
{
    Id id = 0;
    std::string source;             // as in AudioRegion
    bool routed = false;            // all its clips go to `mixerTrack`; otherwise where their playlist tracks go
    Id mixerTrack = kMasterId;
    bool operator== (const Sound&) const = default;
};

struct Marker
{
    Tick at = 0;
    std::string name;
    bool operator== (const Marker&) const = default;
};

/** The sounds that a channel names, some of them empty. */
[[nodiscard]] inline std::array<std::string*, 2> soundsOf (Channel& c) { return { &c.sampler.source, &c.synth.sample }; }
[[nodiscard]] inline std::array<const std::string*, 2> soundsOf (const Channel& c) { return { &c.sampler.source, &c.synth.sample }; }

struct Project
{
    std::string name = "Untitled";
    double bpm = 140.0;
    TimeSignature timeSignature;
    float swing = 0.0f;             // 0..1, delays every second step by up to half a step
    std::vector<Cow<Channel>> channels;
    std::vector<Cow<MixerTrack>> mixer { MixerTrack {} };
    std::vector<Cow<Pattern>> patterns;
    std::vector<Track> tracks;
    Cow<Clips> clips;
    std::vector<Sound> sounds;      // one for every file that audio clips use, and maybe more
    std::vector<Marker> markers;    // sorted by position
    Tick loopStart = 0, loopEnd = 0; // song loop region; equal means the whole song
    Id nextId = 1;
    bool operator== (const Project&) const = default;

    [[nodiscard]] const Channel* findChannel (Id id) const noexcept
    {
        for (auto& c : channels) if (c->id == id) return &*c;
        return nullptr;
    }
    [[nodiscard]] const Pattern* findPattern (Id id) const noexcept
    {
        for (auto& p : patterns) if (p->id == id) return &*p;
        return nullptr;
    }
    [[nodiscard]] const Track* findTrack (Id id) const noexcept
    {
        for (auto& t : tracks) if (t.id == id) return &t;
        return nullptr;
    }
    [[nodiscard]] const Sound* findSound (Id id) const noexcept
    {
        for (auto& s : sounds) if (s.id == id) return &s;
        return nullptr;
    }
    [[nodiscard]] const Sound* findSound (const std::string& source) const noexcept
    {
        for (auto& s : sounds) if (s.source == source) return &s;
        return nullptr;
    }
    Sound* editSound (Id id) { return const_cast<Sound*> (std::as_const (*this).findSound (id)); }
    [[nodiscard]] const MixerTrack* findMixerTrack (Id id) const noexcept
    {
        for (auto& t : mixer) if (t->id == id) return &*t;
        return nullptr;
    }
    [[nodiscard]] const MixerTrack& master() const noexcept { return *mixer.front(); }
    MixerTrack& editMaster() { return mixer.front().write(); }
    MixerTrack* editMixerTrack (Id id)
    {
        for (auto& t : mixer) if (t->id == id) return &t.write();
        return nullptr;
    }
    Track* editTrack (Id id) { return const_cast<Track*> (std::as_const (*this).findTrack (id)); }
    [[nodiscard]] bool hasLoop() const noexcept { return loopEnd > loopStart; }
    // Writable access copies shared storage, so only ask for it when changing something.
    Channel* editChannel (Id id)
    {
        for (auto& c : channels) if (c->id == id) return &c.write();
        return nullptr;
    }
    Pattern* editPattern (Id id)
    {
        for (auto& p : patterns) if (p->id == id) return &p.write();
        return nullptr;
    }
    ChannelPart* editPart (Id patternId, Id channelId)
    {
        auto* p = editPattern (patternId);
        if (p == nullptr) return nullptr;
        auto& part = p->parts[channelId];
        if (static_cast<int> (part.steps.size()) < p->stepCount) part.steps.resize (static_cast<std::size_t> (p->stepCount));
        return &part;
    }
};

inline constexpr int kDefaultTracks = 30;            // playlist tracks of a new project
Project makeDefaultProject();                       // drum kit, a bass and a lead, one empty pattern
Id addChannel (Project&, ChannelType, std::string name, std::string builtinSource = {});
Id addPattern (Project&, std::string name = {});
Id clonePattern (Project&, Id source);
void addSound (Project&, const std::string& source);                            // once per file
void moveSound (Project&, const std::string& from, const std::string& to);      // joins the one that is there already
void removeSound (Project&, Id);                                                // takes its clips along
Id cloneChannel (Project&, Id source);
void removeChannel (Project&, Id);
void removePattern (Project&, Id);                  // takes its clips along; always leaves at least one pattern
Id addTrack (Project&, std::string name = {});
void removeTrack (Project&, Id);                    // takes its clips along; always leaves at least one track
void moveTrack (Project&, Id, int newIndex);
void setTempo (Project&, double bpm);               // audio clips keep their length in seconds, or follow the tempo
/** Makes an audio clip fit a tempo: its stretch if it follows, then its length in ticks. */
void applyTempo (Clip&, double bpm);
/** Stretches everything about the region, so that it plays the same part of the file. */
void setStretch (AudioRegion&, double stretch);
[[nodiscard]] Tick audioTicks (double seconds, double bpm);
[[nodiscard]] Tick songLength (const Project&);     // whole bars, at least one
void moveChannel (Project&, Id, int newIndex);
void setStepCount (Pattern&, int count);
/** The length a pattern needs to reach a step past its end, growing in whole units (4 steps or a bar). */
[[nodiscard]] int stepCountToReach (int count, int step, int unit) noexcept;
void fillSteps (ChannelPart&, int stepCount, int every);
void convertStepsToNotes (ChannelPart&, int stepCount);
[[nodiscard]] Tick patternLength (const Pattern&, TimeSignature);
} // namespace son
