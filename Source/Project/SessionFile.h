#pragma once
#include "../Sequencer/AudioClips.h"
#include "ProjectStore.h"
#include <juce_core/juce_core.h>

/*  A session is a project together with everything around it: the undo history, what was selected, where
    the song was, and which windows were open. It is a folder like a project: <Name>/<Name>.sonsession and
    <Name>/Audio/. The file has one line of JSON about it, then the session as compressed JSON. */
namespace son::sessionFile
{
inline constexpr int version = 1;
inline constexpr const char* extension = ".sonsession";

struct Content
{
    ProjectStore::Timeline timeline;
    Id pattern = 0, channel = 0, mixerTrack = kMasterId;
    bool songMode = false, metronome = false, countIn = true;
    Tick position = 0;
    std::map<Id, InputPair> inputs;                 // by playlist track; arming and monitoring are never saved, so opening a session leaves the microphone alone
    juce::var view;                                 // belongs to the windows, which may leave it out
};

/** Copies samples into Audio/, then replaces the file atomically. For `collected` see projectFile::save. */
juce::Result save (const Content&, const juce::File&, std::map<std::string, std::string>* collected = nullptr);
juce::Result load (const juce::File&, Content&);

struct Entry { juce::File file; juce::Time saved; };
/** The sessions in a folder, the one saved last first. */
[[nodiscard]] std::vector<Entry> list (const juce::File& folder);
/** Where a session of this name goes. No file if nothing of the name can be used. */
[[nodiscard]] juce::File fileFor (const juce::File& folder, const juce::String& name);
} // namespace son::sessionFile
