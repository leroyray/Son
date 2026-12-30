#pragma once
#include "../Instruments/SampleData.h"
#include <functional>
#include <juce_core/juce_core.h>
#include <map>
#include <set>
#include <tuple>

namespace son
{
/** Changes length and pitch independently. `progress` receives 0..1 and may return false to give up, which returns null. */
SamplePtr stretchSample (const SampleData&, double stretch, double semitones, const std::function<bool (float)>& progress = {});

/** Makes stretched versions of samples in the background and remembers them. Message thread. */
class Stretcher
{
public:
    struct Key
    {
        SamplePtr sample;
        double stretch = 1, semitones = 0;
        bool operator< (const Key& o) const noexcept { return std::tie (sample, stretch, semitones) < std::tie (o.sample, o.stretch, o.semitones); }
    };
    static constexpr double maxSeconds = 1800.0;            // of the result
    static constexpr std::size_t spareBytes = 256u << 20;   // kept for undo after nothing uses them

    Stretcher() = default;
    ~Stretcher();

    /** Everything that is needed from now on. Work on anything else stops. */
    void want (const std::set<Key>&);
    /** Null until it is finished. */
    [[nodiscard]] SamplePtr get (const Key&) const;
    enum class Status { working, ready, failed };
    [[nodiscard]] Status status (const Key&) const;
    [[nodiscard]] float progress (const Key&) const;        // 0..1
    [[nodiscard]] bool busy() const;
    /** Starts what has been wanted for a moment (a slider may still be moving) and collects results. Call often. */
    void poll (bool atOnce = false);
    void waitUntilReady();
    void clear();
    std::function<void()> onReady;

private:
    struct Job { std::atomic<float> progress { 0 }; std::atomic<bool> cancel { false }, done { false }; SamplePtr result; };
    struct Entry
    {
        Status status = Status::working;
        SamplePtr result;
        std::shared_ptr<Job> job;                           // null while it waits
        std::uint32_t since = 0;                            // milliseconds
        std::uint64_t used = 0;
        bool wanted = true;
    };
    std::map<Key, Entry> entries;
    std::uint64_t uses = 0;
    // Two threads leave the audio thread and the window a core each on a small computer.
    juce::ThreadPool pool { juce::ThreadPoolOptions {}.withThreadName ("Stretcher").withNumberOfThreads (2).withDesiredThreadPriority (juce::Thread::Priority::low) };
};
} // namespace son
