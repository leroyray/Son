#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

namespace son
{
/** Our own line icons, drawn on a 24 by 24 grid. */
enum class Icon
{
    none, play, pause, stop, record, metronome, countIn, loop, keys, undo, redo, save, bounce, help,
    playlist, pianoRoll, rack, mixer, browser, sampler, plugin, plus, left, right, down, close, maximise,
    folder, file, sound, pattern, star, search, speaker, refresh, wave, envelope, drive, midi
};
void drawIcon (juce::Graphics&, Icon, juce::Rectangle<int> area, juce::Colour);
} // namespace son
