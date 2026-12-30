#include <juce_audio_processors/juce_audio_processors.h>
#if JUCE_WINDOWS
 #include <windows.h>
#endif

/*  Looks inside one plugin file and writes what it finds to an XML file. It runs as a
    process of its own, so a plugin that crashes or hangs takes only this down. */
static int scan (const juce::String& plugin, const juce::File& output)
{
    const juce::ScopedJuceInitialiser_GUI gui;
    juce::OwnedArray<juce::PluginDescription> found;
    juce::VST3PluginFormat().findAllTypesForFile (found, plugin);
    juce::XmlElement xml ("SCAN");
    for (auto* d : found) xml.addChildElement (d->createXml().release());
    // Leave without unloading: some plugins hang there, and the result is already safe.
    std::_Exit (xml.writeTo (output) ? 0 : 1);
}

#if JUCE_WINDOWS
int wmain (int count, wchar_t** arguments)
{
    SetErrorMode (SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    _set_abort_behavior (0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#else
int main (int count, char** arguments)
{
#endif
    if (count != 3) return 2;
    return scan (arguments[1], juce::File (juce::String (arguments[2])));
}
