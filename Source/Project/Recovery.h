#pragma once
#include "../Audio/AudioRecorder.h"
#include "Model.h"
#include <condition_variable>
#include <mutex>
#include <optional>
#include <thread>

namespace son
{
/** Keeps a copy of unsaved work on disk, for after a crash.

    Every running Son has at most one copy, `<id>.recovery`: one line about it, then the project.
    A lock that the system releases when the program ends, however it ends, tells copies in use
    from those left behind. The project's own file is never touched. */
class Recovery
{
public:
    struct Copy
    {
        juce::String id, title;
        juce::File project;                         // none if it was never saved
        juce::Time saved;
    };
    /** Audio that was being recorded. The files themselves are complete to within a second. */
    struct Recording { AudioRecorder::Result result; double lag = 0; };

    explicit Recovery (juce::File folderToUse);
    /** Finishes writing. Leaves the copy where it is. */
    ~Recovery();

    /** Writes a copy on a thread of its own, in place of the last one. */
    void keep (const juce::File& project, const juce::String& title, Project, std::optional<Recording> = {});
    /** Deletes this program's copy: the work is saved, or not wanted. */
    void clear();
    void waitUntilWritten();
    /** What went wrong while writing, once. */
    [[nodiscard]] juce::String takeError();

    /** Copies that no running Son owns, newest first. From then on they are reserved for this one. */
    [[nodiscard]] std::vector<Copy> left();
    juce::Result read (const juce::String& id, Copy&, Project&, std::optional<Recording>&) const;
    /** Goes on with a copy that was left behind, so that it stays until the next one has replaced it. */
    void adopt (const juce::String& id);
    void remove (const juce::String& id);

    static constexpr int version = 1;

private:
    struct Job { juce::File file, project; juce::String title; Project content; std::optional<Recording> recording; };
    void run();
    [[nodiscard]] static juce::Result write (const Job&);
    [[nodiscard]] juce::File fileFor (const juce::String& id) const { return folder.getChildFile (id + ".recovery"); }
    bool reserve (const juce::String& id);

    const juce::File folder;
    juce::String mine;                              // empty until the first copy
    bool exists = false;
    std::map<juce::String, std::unique_ptr<juce::InterProcessLock>> locks;

    std::mutex mutex;
    std::condition_variable changed;
    std::optional<Job> next;                        // guarded by mutex, like the rest
    bool busy = false, quitting = false;
    juce::String error;
    std::thread writer;
};
} // namespace son
