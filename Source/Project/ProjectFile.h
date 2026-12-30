#pragma once
#include "Model.h"
#include <juce_core/juce_core.h>
#include <functional>
#include <map>

/*  A project is a folder: <Name>/<Name>.sonproj (JSON) and <Name>/Audio/.
    Sample paths are absolute in memory and relative inside the file. */
namespace son::projectFile
{
inline constexpr int schemaVersion = 14;      // 2 added the playlist, 3 the mixer, 4 plugins, 5 audio clips, 6 stretching, 7 automation, 8 the sampler's envelopes and oscillators, 9 the equalizer's seven bands, 10 the list of sounds with their routes, 11 envelopes that can be off and the sampler's time modes, 12 more settings for the effects, the soft clipper and the distortion rack, 13 the wavetable synth, 14 its third oscillator
inline constexpr const char* extension = ".sonproj";

/** Copies samples into Audio/, then replaces the file atomically. `collected` receives, for each
    audio file, the path the project had for it and the path of the project's own copy. */
juce::Result save (const Project&, const juce::File& file, std::map<std::string, std::string>* collected = nullptr);
juce::Result load (const juce::File& file, Project& result);

/** A mixer track's effect slots on their own, to reuse in other projects. */
juce::Result saveChain (const MixerTrack&, const juce::File&);
juce::Result loadChain (const juce::File&, std::array<EffectSlot, kEffectSlots>& result);

/** One built-in effect's settings and mix on their own. Loading leaves the rest of `result` as it is, and refuses another kind of effect. */
juce::Result saveEffect (const EffectSlot&, const juce::File&);
juce::Result loadEffect (const juce::File&, EffectSlot& result);

/** A synth's sound on its own. */
juce::Result saveSynth (const SynthParams&, const juce::File&);
juce::Result loadSynth (const juce::File&, SynthParams& result);

/** Several states of one project, oldest first. What does not change from one to the next is written only once,
    so a long undo history takes little more room than the project. `place` turns the path of an audio file into
    the one to write. */
juce::Result packStates (const std::vector<Project>&, const std::function<juce::Result (std::string& path)>& place, juce::var& packed);
/** Checks and repairs every state like a project file. Relative paths are taken from `folder`. */
juce::Result unpackStates (const juce::var& packed, const juce::File& folder, std::vector<Project>&);

/** Copies audio files into Audio/ below a folder, each one once, and makes their paths relative to the folder. */
class AudioCollector
{
public:
    /** `collected`: see save(). */
    explicit AudioCollector (juce::File f, std::map<std::string, std::string>* c = nullptr) : folder (std::move (f)), collected (c) {}
    juce::Result operator() (std::string& path);

private:
    const juce::File folder;
    std::map<std::string, std::string>* collected;
    std::map<std::string, std::string> places;      // where each file is now -> where it is in the project
};

/** Writes the content next to the file and swaps them once it is safely on the disk, so there is always a whole one. */
juce::Result replaceFile (const juce::File&, const void* content, std::size_t size);
juce::Result replaceFile (const juce::File&, const juce::String& content);
[[nodiscard]] juce::String toJson (const Project&);
juce::Result fromJson (const juce::String&, Project& result);
} // namespace son::projectFile
