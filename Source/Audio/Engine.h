#pragma once
#include "../Sequencer/RenderPlan.h"
#include "../Utilities/Spsc.h"

namespace son
{
struct EngineCommand
{
    enum class Type { play, pause, stop, seek, noteOn, noteOff, allNotesOff, wheels };
    Type type = Type::stop;
    Id channel = 0;
    int pitch = 0;
    float velocity = 0;             // for the wheels: the pitch wheel, -1 to 1
    Tick tick = 0;
    float modulation = 0;           // the modulation wheel, 0 to 1
};

struct RecordedNote { Id channel = 0; Note note; };

enum class TransportState { stopped, countIn, playing, paused };

/** Receives the inputs while the song records. Audio thread. */
class CaptureSink
{
public:
    virtual ~CaptureSink() = default;
    /** `tick` is where the first of the n samples plays. */
    virtual void capture (const float* const* inputs, int numInputs, int offset, int n, double tick, double ticksPerSample) noexcept = 0;
};

/** The headless audio engine, used unchanged by live playback, export and tests.

    process() is the audio thread's entry point: it never allocates, locks, logs
    or touches files. Other threads talk to it through queues and atomics. */
class Engine
{
public:
    Engine() = default;
    ~Engine();
    Engine (const Engine&) = delete;
    Engine& operator= (const Engine&) = delete;

    /** Only call while process() is not running. */
    void setSampleRate (double) noexcept;
    [[nodiscard]] double getSampleRate() const noexcept { return sampleRate; }

    /** Inputs may be null. They must not share memory with the outputs. */
    void process (float* const* outputs, int numChannels, int numSamples, const float* const* inputs = nullptr, int numInputs = 0) noexcept;
    static constexpr int maxMeteredInputs = 32;
    /** Loudest sample of an input since the last call. */
    [[nodiscard]] float takeInputPeak (int input) noexcept { return inputPeaks[static_cast<std::size_t> (input)].exchange (0.0f, std::memory_order_relaxed); }
    /** Set once, before process() runs. */
    void setCaptureSink (CaptureSink* s) noexcept { sink = s; }

    // Message thread.
    void publish (std::unique_ptr<RenderPlan>);
    void collectGarbage();                              // frees plans the audio thread has finished with
    /** One producer thread only: callers on several threads must serialise. */
    bool send (const EngineCommand& c) noexcept { return commands.push (c); }
    bool popRecorded (RecordedNote& n) noexcept { return recorded.pop (n); }

    std::atomic<bool> looping { true }, metronome { false }, recording { false }, countInEnabled { true };
    std::atomic<bool> capturing { false };              // audio is being recorded, so the song may go on past its end

    // Feedback for the UI.
    [[nodiscard]] TransportState state() const noexcept { return publicState.load (std::memory_order_relaxed); }
    [[nodiscard]] double positionTicks() const noexcept { return publicPosition.load (std::memory_order_relaxed); }
    [[nodiscard]] std::uint32_t loopCount() const noexcept { return publicLoops.load (std::memory_order_relaxed); }
    [[nodiscard]] int voiceCount() const noexcept { return publicVoices.load (std::memory_order_relaxed); }
    std::atomic<float> peakLeft { 0 }, peakRight { 0 };

    /** Copies the latest mono output for the spectrum display. */
    static constexpr int scopeSize = 2048;
    void readScope (float* destination) const noexcept;

private:
    struct ActiveNote { std::uint32_t noteId = 0; Id channelId = 0; int channel = -1; std::int64_t offSample = 0; };
    struct LiveNote { std::uint32_t noteId = 0; Id channelId = 0; bool held = false, record = false; Tick start = 0; std::int64_t onSample = 0; float velocity = 0; };
    struct Click { double phase = 0, frequency = 0; float level = 0; };

    void acceptPlan() noexcept;
    void handle (const EngineCommand&) noexcept;
    void releaseEverything() noexcept;
    void liveNoteOff (int pitch) noexcept;
    void advanceSequencer (int& segment) noexcept;
    void advanceCountIn (int& segment) noexcept;
    void trigger (const PlanEvent&) noexcept;
    void click (bool accent) noexcept;
    void renderSegment (float* left, float* right, int n, const float* const* inputs, int numInputs, int inputOffset) noexcept;
    void applyAutomation (int n) noexcept;
    void setTempo (double bpm) noexcept;
    void locate (double tick) noexcept;
    [[nodiscard]] int channelIndex (Id) const noexcept;
    [[nodiscard]] double currentTick() const noexcept { return anchorTick + static_cast<double> (samplesSinceAnchor) * tps; }
    [[nodiscard]] std::int64_t samplesUntil (Tick) const noexcept;

    std::atomic<RenderPlan*> pending { nullptr };
    RenderPlan* plan = nullptr;
    SpscQueue<RenderPlan*, 64> retired;
    SpscQueue<EngineCommand, 1024> commands;
    SpscQueue<RecordedNote, 1024> recorded;

    CaptureSink* sink = nullptr;
    std::array<std::atomic<float>, maxMeteredInputs> inputPeaks {};
    double sampleRate = 48000.0, tps = 0.0466, bpm = 140.0;
    TransportState transport = TransportState::stopped;

    // Position is an anchor plus a whole number of samples, so rounding never accumulates.
    double anchorTick = 0;
    std::int64_t samplesSinceAnchor = 0;
    Tick nextTick = 0;                                   // first tick not yet played
    bool wrapped = false;                                // playback has jumped back to the start of the loop
    // After the song has run out, automation stands still at its end while the echoes fade.
    bool atEnd = false;
    Tick endTick = 0;
    std::int64_t samplesSinceEnd = 0;
    std::int64_t clock = 0;                              // samples rendered since creation
    std::int64_t countInSamples = 0;
    int countInBeat = 0;

    std::array<ActiveNote, 512> active {};
    int numActive = 0;
    std::array<LiveNote, 128> live {};
    std::uint32_t noteCounter = 0, rng = 0x6d2b79f5u, loops = 0;
    Click clickVoice;

    std::atomic<TransportState> publicState { TransportState::stopped };
    std::atomic<double> publicPosition { 0 };
    std::atomic<std::uint32_t> publicLoops { 0 };
    std::atomic<int> publicVoices { 0 };
    std::array<std::atomic<float>, scopeSize> scope {};
    std::atomic<std::uint32_t> scopeIndex { 0 };
};
} // namespace son
