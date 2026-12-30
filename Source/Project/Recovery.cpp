#include "Recovery.h"
#include "ProjectFile.h"

namespace son
{
namespace
{
using juce::var;

var describe (const Recovery::Recording& r)
{
    juce::Array<var> takes, sections;
    for (auto& t : r.result.takes)
    {
        auto o = std::make_unique<juce::DynamicObject>();
        o->setProperty ("track", static_cast<juce::int64> (t.track));
        o->setProperty ("file", t.file.getFullPathName());
        takes.add (o.release());
    }
    for (auto& s : r.result.sections)
    {
        auto o = std::make_unique<juce::DynamicObject>();
        o->setProperty ("frame", static_cast<juce::int64> (s.frame));
        o->setProperty ("tick", s.tick);
        sections.add (o.release());
    }
    auto o = std::make_unique<juce::DynamicObject>();
    o->setProperty ("rate", r.result.rate);
    o->setProperty ("lag", r.lag);
    o->setProperty ("takes", takes);
    o->setProperty ("sections", sections);
    return o.release();
}

/** Its length is that of the shortest file that can be read. */
std::optional<Recovery::Recording> findRecording (const var& v)
{
    Recovery::Recording r;
    r.lag = v["lag"];
    if (const auto* sections = v["sections"].getArray()) for (auto& s : *sections) r.result.sections.push_back ({ static_cast<juce::int64> (s["frame"]), s["tick"] });
    if (const auto* takes = v["takes"].getArray())
        for (auto& t : *takes)
        {
            if (! juce::File::isAbsolutePath (t["file"].toString())) continue;
            const juce::File file (t["file"].toString());
            std::unique_ptr<juce::AudioFormatReader> reader (juce::WavAudioFormat().createReaderFor (file.createInputStream().release(), true));
            if (reader == nullptr || reader->lengthInSamples <= 0 || reader->sampleRate <= 0) continue;
            r.result.rate = reader->sampleRate;
            r.result.frames = r.result.takes.empty() ? reader->lengthInSamples : std::min<std::int64_t> (r.result.frames, reader->lengthInSamples);
            r.result.takes.push_back ({ static_cast<Id> (static_cast<juce::int64> (t["track"])), file, 1.0f });
        }
    std::erase_if (r.result.sections, [&] (auto& s) { return s.frame < 0 || s.frame >= r.result.frames; });
    if (r.result.takes.empty() || r.result.sections.empty()) return {};
    return r;
}

std::optional<Recovery::Copy> parseHeader (const juce::File& file, const juce::String& line, var& header)
{
    if (juce::JSON::parse (line, header).failed() || header["format"].toString() != "son-recovery") return {};
    const auto path = header["project"].toString();
    return Recovery::Copy { file.getFileNameWithoutExtension(), header["title"].toString(), juce::File::isAbsolutePath (path) ? juce::File (path) : juce::File(), juce::Time (static_cast<juce::int64> (header["saved"])) };
}
}

Recovery::Recovery (juce::File f) : folder (std::move (f)), writer ([this] { run(); }) {}
Recovery::~Recovery()
{
    { const std::scoped_lock lock (mutex); quitting = true; }
    changed.notify_all();
    writer.join();
}

bool Recovery::reserve (const juce::String& id)
{
    if (locks.contains (id)) return true;
    auto lock = std::make_unique<juce::InterProcessLock> ("SonRecovery-" + id);
    if (! lock->enter (0)) return false;
    locks[id] = std::move (lock);
    return true;
}

void Recovery::keep (const juce::File& project, const juce::String& title, Project content, std::optional<Recording> recording)
{
    if (mine.isEmpty()) { mine = juce::Uuid().toString(); reserve (mine); }
    exists = true;
    {
        const std::scoped_lock lock (mutex);
        next = Job { fileFor (mine), project, title, std::move (content), std::move (recording) };
    }
    changed.notify_all();
}

void Recovery::clear()
{
    if (! std::exchange (exists, false)) return;
    std::unique_lock lock (mutex);
    next.reset();
    changed.wait (lock, [this] { return ! busy; });
    fileFor (mine).deleteFile();
}

void Recovery::waitUntilWritten()
{
    std::unique_lock lock (mutex);
    changed.wait (lock, [this] { return ! busy && ! next; });
}

juce::String Recovery::takeError() { const std::scoped_lock lock (mutex); return std::exchange (error, {}); }

void Recovery::run()
{
    juce::Thread::setCurrentThreadName ("Son recovery");
    std::unique_lock lock (mutex);
    for (;;)
    {
        changed.wait (lock, [this] { return next || quitting; });
        if (! next) return;
        {
            const auto job = std::move (*next);
            next.reset();
            busy = true;
            lock.unlock();
            juce::Result result = juce::Result::ok();
            try { result = write (job); }
            catch (const std::exception&) { result = juce::Result::fail ("There is not enough memory."); }
            lock.lock();
            if (result.failed()) error = result.getErrorMessage();
        }
        busy = false;
        changed.notify_all();
    }
}

juce::Result Recovery::write (const Job& job)
{
    auto header = std::make_unique<juce::DynamicObject>();
    header->setProperty ("format", "son-recovery");
    header->setProperty ("version", version);
    header->setProperty ("title", job.title);
    header->setProperty ("project", job.project == juce::File() ? juce::String() : job.project.getFullPathName());
    header->setProperty ("saved", juce::Time::currentTimeMillis());
    if (job.recording) header->setProperty ("recording", describe (*job.recording));
    return projectFile::replaceFile (job.file, juce::JSON::toString (var (header.release()), true) + "\n" + projectFile::toJson (job.content));
}

std::vector<Recovery::Copy> Recovery::left()
{
    std::vector<Copy> copies;
    for (auto& file : folder.findChildFiles (juce::File::findFiles, false, "*.recovery"))
    {
        const auto id = file.getFileNameWithoutExtension();
        // Not a finished copy: what a crash in the middle of writing leaves.
        if (id.contains ("_temp")) { if (juce::Time::getCurrentTime() - file.getLastModificationTime() > juce::RelativeTime::days (1)) file.deleteFile(); continue; }
        if (id == mine || ! reserve (id)) continue;
        juce::FileInputStream stream (file);
        var header;
        if (! stream.openedOk()) continue;
        const auto copy = parseHeader (file, stream.readNextLine(), header);
        copies.push_back (copy ? *copy : Copy { id, "A copy that cannot be read", {}, file.getLastModificationTime() });
    }
    std::sort (copies.begin(), copies.end(), [] (auto& a, auto& b) { return a.saved > b.saved; });
    return copies;
}

juce::Result Recovery::read (const juce::String& id, Copy& copy, Project& project, std::optional<Recording>& recording) const
{
    const auto file = fileFor (id);
    if (! file.existsAsFile()) return juce::Result::fail ("This recovery copy is no longer there.");
    const auto all = file.loadFileAsString();
    var header;
    const auto found = parseHeader (file, all.upToFirstOccurrenceOf ("\n", false, false), header);
    if (! found) return juce::Result::fail ("This recovery copy is damaged.");
    if (static_cast<int> (header["version"]) > version) return juce::Result::fail ("This recovery copy was made by a newer version of Son.");
    if (const auto r = projectFile::fromJson (all.fromFirstOccurrenceOf ("\n", false, false), project); r.failed()) return r;
    copy = *found;
    recording = findRecording (header["recording"]);
    return juce::Result::ok();
}

void Recovery::adopt (const juce::String& id)
{
    clear();
    if (mine.isNotEmpty()) locks.erase (mine);
    mine = id;
    exists = true;
}

void Recovery::remove (const juce::String& id)
{
    if (id == mine) { clear(); return; }
    if (! reserve (id)) return;
    fileFor (id).deleteFile();
    locks.erase (id);
}
} // namespace son
