#include "PluginCatalog.h"

namespace son
{
PluginRef refTo (const juce::PluginDescription& d) { return { d.name.toStdString(), d.manufacturerName.toStdString(), d.uniqueId, {}, {} }; }

PluginCatalog::PluginCatalog (Options o) : options (std::move (o))
{
    load();
    if (const auto mark = markFile(); mark.existsAsFile())
    {
        const auto path = mark.loadFileAsString();
        for (auto& f : list)
            if (f.path == path)
            {
                f.problem = "Son stopped while loading it";
                blamed = f.types.isEmpty() ? juce::File (path).getFileNameWithoutExtension() : f.types.getReference (0).name;
            }
        mark.deleteFile();
        save();
    }
}

PluginCatalog::~PluginCatalog()
{
    cancelled = true;
    if (worker.joinable()) worker.join();
}

// ---- Scanning --------------------------------------------------------------

void PluginCatalog::scan (bool everything)
{
    if (scanning) return;
    if (worker.joinable()) worker.join();
    poll();
    cancelled = false;
    scanning = true;
    auto folders = options.folders;
    folders.addPath (extra);
    worker = std::thread ([this, known = list, folders, everything]() mutable { run (std::move (known), folders, everything); scanning = false; });
}

void PluginCatalog::cancelScan() { cancelled = true; }

void PluginCatalog::run (std::vector<File> known, juce::FileSearchPath folders, bool everything)
{
    juce::VST3PluginFormat format;
    const auto paths = format.searchPathsForPlugins (folders, true, false);
    int number = 0;
    for (auto& path : paths)
    {
        ++number;
        if (cancelled) return;
        const auto old = std::find_if (known.begin(), known.end(), [&] (auto& f) { return f.path == path; });
        const auto modified = juce::File (path).getLastModificationTime().toMilliseconds();
        if (! everything && old != known.end() && old->modified == modified) continue;
        {
            const std::scoped_lock lock (mutex);
            current = "checking " + juce::File (path).getFileNameWithoutExtension() + " (" + juce::String (number) + " of " + juce::String (paths.size()) + ")";
        }
        auto result = examine (path);
        if (cancelled) return;
        result.modified = modified;
        const std::scoped_lock lock (mutex);
        found.push_back (std::move (result));
    }
    const std::scoped_lock lock (mutex);
    present.assign (paths.begin(), paths.end());
    finished = true;
}

PluginCatalog::File PluginCatalog::examine (const juce::String& path)
{
    File result;
    result.path = path;
    if (! options.scanner.existsAsFile()) { result.problem = "the scanner is missing: " + options.scanner.getFileName(); return result; }
    const juce::TemporaryFile output (".xml");
    juce::ChildProcess child;
    if (! child.start (juce::StringArray { options.scanner.getFullPathName(), path, output.getFile().getFullPathName() }, 0)) { result.problem = "the scanner could not start"; return result; }
    const auto deadline = juce::Time::getMillisecondCounterHiRes() + options.timeoutMs;
    while (child.isRunning() && ! cancelled && juce::Time::getMillisecondCounterHiRes() < deadline) juce::Thread::sleep (20);
    if (child.isRunning())
    {
        child.kill();
        result.problem = "it did not answer within " + juce::String (options.timeoutMs / 1000) + " seconds";
        return result;
    }
    const auto xml = juce::parseXML (output.getFile());
    if (xml == nullptr) { result.problem = "it crashed while being checked"; return result; }
    for (auto* e : xml->getChildIterator())
        if (juce::PluginDescription d; d.loadFromXml (*e)) result.types.add (d);
    if (result.types.isEmpty()) result.problem = "it holds no plugin that can run here";
    return result;
}

bool PluginCatalog::poll()
{
    const std::scoped_lock lock (mutex);
    if (found.empty() && ! finished) return false;
    for (auto& f : found)
    {
        const auto old = std::find_if (list.begin(), list.end(), [&] (auto& x) { return x.path == f.path; });
        if (old != list.end()) *old = std::move (f);
        else list.push_back (std::move (f));
    }
    found.clear();
    if (finished) std::erase_if (list, [&] (auto& f) { return std::find (present.begin(), present.end(), f.path) == present.end(); });
    finished = false;
    save();
    return true;
}

juce::String PluginCatalog::progress() const { const std::scoped_lock lock (mutex); return current; }

// ---- The list -----------------------------------------------------------------

std::vector<juce::PluginDescription> PluginCatalog::plugins (bool instruments) const
{
    std::vector<juce::PluginDescription> result;
    for (auto& f : list)
        if (f.problem.isEmpty()) for (auto& d : f.types) if (d.isInstrument == instruments) result.push_back (d);
    std::sort (result.begin(), result.end(), [] (auto& a, auto& b) { return a.name.compareNatural (b.name) < 0; });
    return result;
}

std::optional<juce::PluginDescription> PluginCatalog::find (const PluginRef& ref) const
{
    for (auto& f : list)
        if (f.problem.isEmpty()) for (auto& d : f.types) if (d.uniqueId == ref.uid) return d;
    return {};
}

juce::String PluginCatalog::problemWith (const PluginRef& ref) const
{
    const auto name = juce::String::fromUTF8 (ref.name.c_str());
    for (auto& f : list)
        for (auto& d : f.types) if (d.uniqueId == ref.uid && f.problem.isNotEmpty()) return name + " is blocked: " + f.problem;
    return name + " was not found. Install it, or scan for plugins again.";
}

void PluginCatalog::unblock (const juce::String& path)
{
    // Forgetting the date makes the next scan open the file again.
    for (auto& f : list) if (f.path == path) f.modified = 0;
    scan (false);
}

void PluginCatalog::addFolder (const juce::File& folder)
{
    extra.addIfNotAlreadyThere (folder);
    save();
    scan (false);
}

void PluginCatalog::load()
{
    const auto xml = juce::parseXML (options.store);
    if (xml == nullptr || ! xml->hasTagName ("PLUGINS")) return;
    extra = juce::FileSearchPath (xml->getStringAttribute ("folders"));
    for (auto* e : xml->getChildWithTagNameIterator ("FILE"))
    {
        File f;
        f.path = e->getStringAttribute ("path");
        f.modified = e->getStringAttribute ("modified").getLargeIntValue();
        f.problem = e->getStringAttribute ("problem");
        for (auto* t : e->getChildIterator()) if (juce::PluginDescription d; d.loadFromXml (*t)) f.types.add (d);
        list.push_back (std::move (f));
    }
}

void PluginCatalog::save() const
{
    juce::XmlElement xml ("PLUGINS");
    xml.setAttribute ("folders", extra.toString());
    for (auto& f : list)
    {
        auto* e = xml.createNewChildElement ("FILE");
        e->setAttribute ("path", f.path);
        e->setAttribute ("modified", juce::String (f.modified));
        if (f.problem.isNotEmpty()) e->setAttribute ("problem", f.problem);
        for (auto& d : f.types) e->addChildElement (d.createXml().release());
    }
    options.store.getParentDirectory().createDirectory();
    juce::TemporaryFile temporary (options.store);
    if (xml.writeTo (temporary.getFile())) temporary.overwriteTargetFileWithTemporary();
}
} // namespace son
