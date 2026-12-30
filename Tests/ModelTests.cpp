#include "PianoRoll/NoteOps.h"
#include "Project/ProjectStore.h"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace son;

TEST_CASE ("ticks convert to time and back")
{
    CHECK (ticksToSeconds (960, 120.0) == Catch::Approx (0.5));
    for (double bpm : { 20.0, 97.3, 140.0, 300.0 })
        for (double t : { 0.0, 1.0, 959.0, 123456.0 })
            CHECK (secondsToTicks (ticksToSeconds (t, bpm), bpm) == Catch::Approx (t));
    CHECK (ticksPerSample (120.0, 48000.0) == Catch::Approx (0.04));
}

TEST_CASE ("positions format as bar:beat:tick")
{
    CHECK (formatPosition (0, { 4, 4 }) == "001:1:000");
    CHECK (formatPosition (3840 + 960 * 2 + 5, { 4, 4 }) == "002:3:005");
    CHECK (formatPosition (480 * 7, { 7, 8 }) == "002:1:000");
    CHECK (roundTo (119, 240) == 0);
    CHECK (roundTo (120, 240) == 240);
    CHECK (floorTo (-1, 240) == -240);
}

TEST_CASE ("scales contain and snap the right notes")
{
    const Scale cMajor;
    CHECK (cMajor.contains (60));
    CHECK_FALSE (cMajor.contains (61));
    CHECK (cMajor.snap (61) == 60);
    CHECK (cMajor.snap (64) == 64);
    const Scale aMinor { 9, kScales[1].mask };
    for (int p = 0; p < 128; ++p)
    {
        CHECK (aMinor.contains (p) == cMajor.contains (p));   // relative keys share notes
        CHECK (aMinor.contains (aMinor.snap (p)));
    }
    CHECK (aMinor.isRoot (69));
    CHECK_FALSE (aMinor.isRoot (60));
    const Scale highRoot { 11, 1 };                            // only B exists
    CHECK (highRoot.snap (127) == 119);
    CHECK (highRoot.snap (0) == 11);
}

TEST_CASE ("note operations")
{
    Notes notes { { 0, 240, 60 }, { 480, 240, 64 } };
    moveNotes (notes, { 0, 1 }, -1000, 200);
    CHECK (notes[0].start == 0);
    CHECK (notes[1].pitch == 127);
    CHECK (notes[1].pitch - notes[0].pitch == 4);              // shape kept at the edges

    notes = { { 0, 240, 60 }, { 480, 240, 64 } };
    const auto copies = duplicateNotes (notes, { 0, 1 }, 960);
    CHECK (copies == Selection { 2, 3 });
    CHECK (notes[2].start == 960);
    CHECK (sliceNote (notes, 0, 100));
    CHECK (notes[0].length == 100);
    CHECK (notes[4].start == 100);
    CHECK (notes[4].length == 140);
    CHECK_FALSE (sliceNote (notes, 1, 480));

    notes = { { 130, 240, 60 }, { 350, 240, 60 } };
    quantizeNotes (notes, {}, 240);
    CHECK (notes[0].start == 240);
    CHECK (notes[1].start == 240);
    resizeNotes (notes, { 0 }, -9999);
    CHECK (notes[0].length == kMinNoteLength);
    eraseNotes (notes, { 0, 1 });
    CHECK (notes.empty());
}

TEST_CASE ("steps convert to notes without losing data")
{
    ChannelPart part;
    fillSteps (part, 16, 4);
    part.steps[4].velocity = 0.3f;
    part.steps[4].probability = 0.5f;
    part.steps[4].pitchOffset = 7;
    convertStepsToNotes (part, 16);
    REQUIRE (part.notes.size() == 4);
    CHECK (part.notes[1] == Note { 960, 240, 67, 0.3f, 0.5f, false });
}

TEST_CASE ("pattern length follows steps, then notes in whole bars")
{
    Project p = makeDefaultProject();
    const auto pattern = p.patterns[0]->id;
    CHECK (patternLength (*p.findPattern (pattern), { 4, 4 }) == 3840);
    auto* part = p.editPart (pattern, p.channels[0]->id);
    part->usesNotes = true;
    part->notes = { { 3800, 100, 60 } };
    CHECK (patternLength (*p.findPattern (pattern), { 4, 4 }) == 7680);
}

TEST_CASE ("undo and redo restore exact states")
{
    ProjectStore store;
    const auto original = store.get();
    CHECK_FALSE (store.isDirty());
    store.edit ("Tempo", [] (Project& p) { p.bpm = 90; });
    CHECK (store.isDirty());
    const auto changed = store.get();
    CHECK (store.undoName() == "Tempo");
    REQUIRE (store.undo());
    CHECK (store.get() == original);
    CHECK_FALSE (store.isDirty());
    REQUIRE (store.redo());
    CHECK (store.get() == changed);

    store.edit ("Nothing", [] (Project&) {});
    CHECK (store.undoName() == "Tempo");
}

TEST_CASE ("one drag is one undo step")
{
    ProjectStore store;
    const auto original = store.get();
    store.beginGesture ("Volume");
    for (int i = 0; i < 50; ++i) store.edit ("x", [i] (Project& p) { p.editMaster().volume = 0.01f * static_cast<float> (i); });
    CHECK_FALSE (store.undo());                                 // not in the middle of a drag
    store.endGesture();
    REQUIRE (store.undo());
    CHECK (store.get() == original);
    CHECK_FALSE (store.canUndo());

    store.beginGesture ("There and back");
    store.edit ("x", [] (Project& p) { p.bpm = 60; });
    store.edit ("x", [] (Project& p) { p.bpm = 140; });
    store.endGesture();
    CHECK_FALSE (store.canUndo());
    CHECK_FALSE (store.isDirty());
}

TEST_CASE ("history shares unchanged data")
{
    ProjectStore store;
    const auto before = store.get();
    const auto first = before.channels[0]->id;
    store.edit ("Rename", [=] (Project& p) { p.editChannel (first)->name = "Boom"; });
    CHECK_FALSE (before.channels[0].sharesStorageWith (store.get().channels[0]));
    CHECK (before.channels[1].sharesStorageWith (store.get().channels[1]));
    CHECK (before.channels[0]->name == "Kick");
}

TEST_CASE ("cloning and removing channels keeps patterns consistent")
{
    Project p = makeDefaultProject();
    const auto pattern = p.patterns[0]->id, kick = p.channels[0]->id;
    p.editPart (pattern, kick)->steps[3].on = true;
    const auto copy = cloneChannel (p, kick);
    CHECK (p.channels[1]->id == copy);
    CHECK (p.findPattern (pattern)->parts.at (copy).steps[3].on);
    removeChannel (p, kick);
    CHECK_FALSE (p.findPattern (pattern)->parts.contains (kick));
    removePattern (p, pattern);
    CHECK (p.patterns.size() == 1);
}
