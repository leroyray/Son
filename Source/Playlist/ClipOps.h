#pragma once
#include "../Instruments/SampleData.h"
#include "../Project/Model.h"
#include <functional>
#include <set>

/*  Pure clip-editing functions. Selections hold clip ids. */
namespace son
{
using ClipSelection = std::set<Id>;
inline constexpr Tick kMinClipLength = kPPQ / 16;

/** Moves clips as a block, clamped to the start of the song and the first and last track. */
void moveClips (Clips&, const ClipSelection&, Tick deltaTicks, int deltaTracks, const std::vector<Track>&);
/** Audio clips cannot grow beyond their file. */
void resizeClipEnds (Project&, const ClipSelection&, Tick delta);
/** Trims or extends the front. The music stays where it is on the timeline. */
void resizeClipStarts (Project&, const ClipSelection&, Tick delta);
/** Cuts a clip in two and returns the id of the right half, or 0 if the cut is not inside it. */
Id splitClip (Project&, Id clip, Tick at);
ClipSelection duplicateClips (Project&, const ClipSelection&, Tick grid);   // directly after the block
ClipSelection pasteClips (Project&, const Clips& clipboard, Tick at);       // skips clips whose pattern is gone
void eraseClips (Clips&, const ClipSelection&);
/** Adds a clip that plays all of a file. */
Id addAudioClip (Project&, Id track, Tick start, AudioRegion);
/** Changes how audio clips sound; the others are left alone. Keeps fades inside their clip. */
void editAudio (Project&, const ClipSelection&, const std::function<void (AudioRegion&)>&);
/** Plays the same part of the file backwards, or forwards again. */
void reverseAudio (AudioRegion&);
/** Changes the length by hand. A clip that follows the tempo goes on following it from there. */
void stretchBy (AudioRegion&, double stretch, double bpm);
/** Drags the end so that the same audio fills the new length. Pattern clips are left alone. */
void stretchClipEnds (Project&, const ClipSelection&, Tick delta);
/** Follows the tempo, from the one the audio was made in. */
void fitToTempo (AudioRegion&, double sourceBpm, double bpm);
void freeFromTempo (AudioRegion&);                         // back to its own speed
/** The tempo at which the region would be this many beats long. */
[[nodiscard]] double tempoForBeats (const AudioRegion&, double beats);
/** The most likely length in beats: a power of two that gives a tempo close to the song's. */
[[nodiscard]] double guessBeats (const AudioRegion&, double bpm);
/** A tempo written in a name, such as "Break 174bpm"; 0 if there is none. */
[[nodiscard]] double tempoInName (const std::string&);
/** Plays another pass of a looped recording in the same place. */
void chooseTake (AudioRegion&, int take);
/** The loudest sample between the ends of the region, before gain and fades. */
[[nodiscard]] float peakOf (const AudioRegion&, const SampleData&);
/** Joins neighbouring audio clips that continue each other, such as the halves of a cut. Returns how many are left of the selection. */
ClipSelection joinClips (Project&, const ClipSelection&);
/** Fades audio clips that overlap on one track into each other. Returns the number of crossfades. */
int crossfadeClips (Project&, const ClipSelection&);
/** Gives the clips their own copy of the pattern. Returns the new pattern, or 0. */
Id makeUnique (Project&, const ClipSelection&);
} // namespace son
