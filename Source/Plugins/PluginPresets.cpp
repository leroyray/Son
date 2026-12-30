#include "PluginPresets.h"
#include "../Project/ProjectFile.h"

namespace son::pluginPresets
{
namespace
{
constexpr int version = 1;
constexpr const char* format = "son-plugin-preset";
juce::String utf8 (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }
}

juce::File folder (const juce::File& root, const PluginRef& p)
{
    return root.getChildFile ((juce::File::createLegalFileName (utf8 (p.name)).trim() + " " + juce::String::toHexString (p.uid)).trim());
}

juce::Array<juce::File> list (const juce::File& root, const PluginRef& p)
{
    auto files = folder (root, p).findChildFiles (juce::File::findFiles, false, juce::String ("*") + extension);
    files.sort();
    return files;
}

juce::File fileFor (const juce::File& root, const PluginRef& p, const juce::String& name)
{
    const auto legal = juce::File::createLegalFileName (name).trim();
    return legal.isEmpty() ? juce::File() : folder (root, p).getChildFile (legal + extension);
}

juce::Result save (const PluginRef& p, const juce::File& file)
{
    if (p.state->empty()) return juce::Result::fail (utf8 (p.name) + " has no settings to save.");
    if (const auto r = file.getParentDirectory().createDirectory(); r.failed()) return r;
    auto* o = new juce::DynamicObject();
    const juce::var root (o);
    o->setProperty ("format", format);
    o->setProperty ("version", version);
    o->setProperty ("plugin", utf8 (p.name));
    o->setProperty ("vendor", utf8 (p.vendor));
    o->setProperty ("uid", p.uid);
    o->setProperty ("state", utf8 (*p.state));
    return projectFile::replaceFile (file, juce::JSON::toString (root));
}

juce::Result load (const juce::File& file, PluginRef& p)
{
    juce::var root;
    if (juce::JSON::parse (file.loadFileAsString(), root).failed() || root["format"].toString() != format || ! root["uid"].isInt())
        return juce::Result::fail (file.getFileName() + " is not a Son plugin preset.");
    if (static_cast<int> (root["version"]) > version) return juce::Result::fail ("This preset was made with a newer version of Son.");
    if (static_cast<int> (root["uid"]) != p.uid) return juce::Result::fail ("This preset belongs to " + root["plugin"].toString() + ", not to " + utf8 (p.name) + ".");
    const auto state = root["state"].toString();
    juce::MemoryOutputStream data;
    if (! juce::Base64::convertFromBase64 (data, state) || data.getDataSize() == 0) return juce::Result::fail (file.getFileName() + " is damaged.");
    p.state = state.toStdString();
    p.preset = file.getFileNameWithoutExtension().toStdString();
    return juce::Result::ok();
}
} // namespace son::pluginPresets
