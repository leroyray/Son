#pragma once
#include "../Instruments/SampleData.h"
#include <functional>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_events/juce_events.h>
#include <map>
#include <mutex>
#include <optional>
#include <set>

namespace son
{
/** Loads and caches samples. Files decode on a background thread; drums are synthesized on demand. */
class SampleLibrary
{
public:
    enum class Status { ready, loading, missing };
    static constexpr double maxSeconds = 1800.0;

    SampleLibrary();
    ~SampleLibrary();

    /** Message thread. Returns null while loading; onLoaded fires when more is ready. */
    SamplePtr get (const std::string& source);
    /** Any thread. Decodes on the calling thread, no more than the first `longest` seconds. */
    SamplePtr load (const std::string& source, double longest = maxSeconds);
    [[nodiscard]] Status status (const std::string& source);
    struct Info { double seconds = 0, sampleRate = 0; int channels = 0; };
    /** Message thread. Looks at a file without decoding it; nothing if it is not audio. */
    std::optional<Info> info (const juce::File&);
    /** The same file can now be found elsewhere, so it need not load again. */
    void moved (const std::string& from, const std::string& to);
    /** Drops everything else from memory. */
    void keepOnly (const std::set<std::string>& sources);
    void forgetMissing();                       // lets files that reappeared load again
    [[nodiscard]] juce::String wildcard() const { return formats.getWildcardForAllFormats(); }

    /** Message thread. Blocks until everything asked for is there. */
    void waitUntilLoaded();

    std::function<void()> onLoaded;

private:
    SamplePtr decode (const std::string& source, double longest);
    void deliver();
    struct Entry { SamplePtr sample; Status status; };
    juce::AudioFormatManager formats;
    std::map<std::string, Entry> cache;         // message thread only
    std::mutex arrivals;
    std::map<std::string, SamplePtr> arrived;   // decoded, not yet in the cache
    std::shared_ptr<bool> alive = std::make_shared<bool> (true);
    juce::ThreadPool pool { juce::ThreadPoolOptions {}.withThreadName ("Sample loader").withNumberOfThreads (1) };
};
} // namespace son
