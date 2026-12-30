#pragma once
#include "../Utilities/Spsc.h"
#include "Engine.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <optional>

namespace son
{
/** Writes device inputs to WAV files while the song records.

    The audio thread only copies into a ring buffer; a thread of its own writes to disk and
    completes the file's header every second, so a crash loses a second at most. */
class AudioRecorder final : public CaptureSink, private juce::Thread
{
public:
    static constexpr double maxSeconds = 1800.0;
    struct Source { Id track = 0; InputPair inputs; juce::File file; };
    /** Where in the file the song jumped to where: at the start, after each loop, and after a pause. */
    struct Section { std::int64_t frame = 0; double tick = 0; };
    struct Take { Id track = 0; juce::File file; float peak = 0; };
    struct Result
    {
        std::vector<Take> takes;
        std::vector<Section> sections;
        std::int64_t frames = 0, lost = 0;          // lost frames were replaced by silence
        double rate = 0;
        juce::String error;
    };

    AudioRecorder();
    ~AudioRecorder() override;

    // Message thread.
    juce::Result start (std::vector<Source>, double sampleRate);
    Result finish();
    [[nodiscard]] bool active() const noexcept { return running; }
    [[nodiscard]] double seconds() const noexcept { return static_cast<double> (frames.load (std::memory_order_relaxed)) / rate; }
    /** Frames waiting to be written. */
    [[nodiscard]] std::size_t backlog() const noexcept { return written.load (std::memory_order_acquire) - taken.load (std::memory_order_acquire); }
    [[nodiscard]] double sampleRate() const noexcept { return rate; }
    [[nodiscard]] bool failed() const noexcept { return writeFailed.load (std::memory_order_relaxed); }

    /** For drawing the take in progress: the current section and its loudness every levelFrames frames. */
    static constexpr int levelFrames = 1024;
    void poll();
    [[nodiscard]] std::optional<Section> section() const { return sections.empty() ? std::nullopt : std::optional (sections.back()); }
    [[nodiscard]] const std::vector<Section>& allSections() const noexcept { return sections; }
    [[nodiscard]] const std::vector<float>& levels (std::size_t source) const { return drawn[source]; }
    [[nodiscard]] const std::vector<Source>& sources() const noexcept { return list; }

    /** Behaves like a disk that does not answer. For tests. */
    std::atomic<bool> stallWriting { false };

    void capture (const float* const* inputs, int numInputs, int offset, int n, double tick, double ticksPerSample) noexcept override;

private:
    struct Level { int source = 0; float peak = 0; };
    void run() override;
    void drain();

    juce::SpinLock gate;                            // the audio thread only ever tries it
    bool open = false;                              // guarded by gate
    bool running = false;
    std::vector<Source> list;
    std::vector<std::unique_ptr<juce::AudioFormatWriter>> writers;
    std::vector<Section> sections;
    std::vector<std::vector<float>> drawn;
    double rate = 48000.0;

    static constexpr std::size_t ringFrames = 1 << 17;       // 2.7 seconds at 48 kHz
    std::vector<float> ring;                        // frames of two channels per source
    std::atomic<std::size_t> written { 0 }, taken { 0 };
    std::atomic<std::int64_t> frames { 0 }, lost { 0 };
    std::atomic<bool> writeFailed { false };
    SpscQueue<Section, 256> newSections;
    SpscQueue<Level, 4096> newLevels;

    // Audio thread, between start and finish.
    std::int64_t owed = 0;                          // silence still to be written for frames that did not fit
    double expected = -1;
    int levelCount = 0;
    std::array<float, 32> peaks {};
    std::array<float, 32> loudest {};
};

/** Puts a recording on its tracks; passes over the same place become takes of one clip. `lag` is how many
    seconds late it reached the file. Returns false if nothing in it is long enough to keep. */
bool placeRecording (Project&, const AudioRecorder::Result&, double lag);
} // namespace son
