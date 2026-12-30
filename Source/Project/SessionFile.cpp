#include "SessionFile.h"
#include "ProjectFile.h"

namespace son::sessionFile
{
namespace
{
using juce::var;
var number (Id id) { return static_cast<juce::int64> (id); }
Id idOf (const var& v) { return static_cast<Id> (static_cast<juce::int64> (v)); }
bool parseHeader (const juce::String& line, var& header) { return juce::JSON::parse (line, header).wasOk() && header["format"].toString() == "son-session"; }
}

juce::Result save (const Content& c, const juce::File& file, std::map<std::string, std::string>* collected)
{
    const auto folder = file.getParentDirectory();
    if (const auto r = folder.createDirectory(); r.failed()) return r;
    projectFile::AudioCollector collect (folder, collected);
    var history;
    if (const auto r = projectFile::packStates (c.timeline.states, std::ref (collect), history); r.failed()) return r;

    juce::Array<var> names, inputs;
    for (auto& n : c.timeline.names) names.add (juce::String::fromUTF8 (n.c_str()));
    for (auto& [track, pair] : c.inputs)
    {
        auto o = std::make_unique<juce::DynamicObject>();
        o->setProperty ("track", number (track));
        o->setProperty ("left", pair.left);
        o->setProperty ("right", pair.right);
        inputs.add (o.release());
    }
    auto body = std::make_unique<juce::DynamicObject>();
    body->setProperty ("schemaVersion", projectFile::schemaVersion);
    body->setProperty ("history", history);
    body->setProperty ("names", names);
    body->setProperty ("now", static_cast<int> (c.timeline.now));
    body->setProperty ("pattern", number (c.pattern));
    body->setProperty ("channel", number (c.channel));
    body->setProperty ("mixerTrack", number (c.mixerTrack));
    body->setProperty ("songMode", c.songMode);
    body->setProperty ("metronome", c.metronome);
    body->setProperty ("countIn", c.countIn);
    body->setProperty ("position", static_cast<juce::int64> (c.position));
    body->setProperty ("inputs", inputs);
    body->setProperty ("view", c.view);

    auto header = std::make_unique<juce::DynamicObject>();
    header->setProperty ("format", "son-session");
    header->setProperty ("version", version);
    header->setProperty ("saved", juce::Time::currentTimeMillis());
    juce::MemoryOutputStream out;
    out << juce::JSON::toString (var (header.release()), true) << "\n";
    {
        juce::GZIPCompressorOutputStream packed (out, 6);
        packed << juce::JSON::toString (var (body.release()), true);
        packed.flush();
    }
    return projectFile::replaceFile (file, out.getData(), out.getDataSize());
}

juce::Result load (const juce::File& file, Content& result)
{
    if (! file.existsAsFile()) return juce::Result::fail ("File not found: " + file.getFullPathName());
    juce::FileInputStream stream (file);
    if (! stream.openedOk()) return juce::Result::fail ("Could not read " + file.getFullPathName());
    var header, body;
    if (! parseHeader (stream.readNextLine(), header)) return juce::Result::fail ("This is not a Son session file.");
    if (static_cast<int> (header["version"]) > version) return juce::Result::fail ("This session was made with a newer version of Son.");
    juce::GZIPDecompressorInputStream unpacked (stream);
    if (juce::JSON::parse (unpacked.readEntireStreamAsString(), body).failed() || ! body.isObject()) return juce::Result::fail ("The session file is damaged.");
    if (static_cast<int> (body["schemaVersion"]) > projectFile::schemaVersion) return juce::Result::fail ("This session was made with a newer version of Son.");

    Content c;
    if (const auto r = projectFile::unpackStates (body["history"], file.getParentDirectory(), c.timeline.states); r.failed()) return r;
    if (const auto* names = body["names"].getArray()) for (auto& n : *names) c.timeline.names.push_back (n.toString().toStdString());
    const int now = body["now"];
    if (now < 0 || now >= static_cast<int> (c.timeline.states.size()) || c.timeline.names.size() + 1 != c.timeline.states.size()) return juce::Result::fail ("The session file is damaged: its history does not fit together.");
    c.timeline.now = static_cast<std::size_t> (now);
    c.pattern = idOf (body["pattern"]);
    c.channel = idOf (body["channel"]);
    c.mixerTrack = idOf (body["mixerTrack"]);
    c.songMode = body["songMode"];
    c.metronome = body["metronome"];
    c.countIn = body["countIn"];
    c.position = std::max<Tick> (0, static_cast<juce::int64> (body["position"]));
    if (const auto* inputs = body["inputs"].getArray())
        for (auto& i : *inputs) c.inputs[idOf (i["track"])] = { std::max (-1, static_cast<int> (i["left"])), std::max (-1, static_cast<int> (i["right"])) };
    c.view = body["view"];
    result = std::move (c);
    return juce::Result::ok();
}

std::vector<Entry> list (const juce::File& folder)
{
    std::vector<Entry> all;
    for (auto& sub : folder.findChildFiles (juce::File::findDirectories, false))
        for (auto& file : sub.findChildFiles (juce::File::findFiles, false, juce::String ("*") + extension))
        {
            juce::FileInputStream stream (file);
            var header;
            if (stream.openedOk() && parseHeader (stream.readNextLine(), header)) all.push_back ({ file, juce::Time (static_cast<juce::int64> (header["saved"])) });
        }
    std::sort (all.begin(), all.end(), [] (auto& a, auto& b) { return a.saved > b.saved; });
    return all;
}

juce::File fileFor (const juce::File& folder, const juce::String& name)
{
    // Windows drops dots and spaces from the end of a folder's name.
    const auto legal = juce::File::createLegalFileName (name.trim()).trimCharactersAtEnd (". ").trimStart();
    return legal.isEmpty() ? juce::File() : folder.getChildFile ("./" + legal).getChildFile ("./" + legal + extension);
}
} // namespace son::sessionFile
