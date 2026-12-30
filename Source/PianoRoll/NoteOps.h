#pragma once
#include "../Project/Model.h"
#include "Scales.h"
#include <set>

/*  Pure note-editing functions. A Selection holds indices into the note vector.
    Functions that add or remove notes return the selection to use afterwards. */
namespace son
{
using Notes = std::vector<Note>;
using Selection = std::set<std::size_t>;

inline constexpr Tick kMinNoteLength = kPPQ / 32;

/** Moves the selection as a block, clamped so no note leaves the grid. */
void moveNotes (Notes&, const Selection&, Tick deltaTicks, int deltaPitch, const Scale* snapTo = nullptr);
void resizeNotes (Notes&, const Selection&, Tick deltaLength);
void quantizeNotes (Notes&, const Selection&, Tick grid);      // empty selection = all notes
void humanizeNotes (Notes&, const Selection&, Tick maxTicks, float maxVelocity, std::uint32_t seed);
Selection duplicateNotes (Notes&, const Selection&, Tick grid); // placed directly after the block
Selection pasteNotes (Notes&, const Notes& clipboard, Tick at);
void eraseNotes (Notes&, const Selection&);
bool sliceNote (Notes&, std::size_t index, Tick at);            // false if the cut is outside the note
} // namespace son
