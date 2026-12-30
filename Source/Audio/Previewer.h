#pragma once
#include "../Instruments/SampleData.h"
#include "../Utilities/Spsc.h"
#include <atomic>

namespace son
{
/** Plays one sound on top of everything else, for listening before using it. It is not part of the
    project, so nothing of it is recorded or exported.

    render() runs on the audio thread: it takes a sound over by swapping a pointer and hands the old
    one back through a queue, so it never allocates or frees. The rest is for the message thread. */
class Previewer
{
public:
    ~Previewer();
    void play (SamplePtr);
    void stop() { play (nullptr); }
    /** Frees what the audio thread has finished with. Call often. */
    void collect();
    /** How far it is, 0 to 1, or -1 when nothing plays. */
    [[nodiscard]] float progress() const noexcept { return where.load (std::memory_order_relaxed); }

    /** Adds to the outputs. */
    void render (float* const* outputs, int numChannels, int numSamples, double sampleRate) noexcept;

private:
    struct Item { SamplePtr sample; };
    std::atomic<Item*> pending { nullptr };
    SpscQueue<Item*, 64> retired;
    Item* current = nullptr;                    // audio thread
    double position = 0;
    float lastLeft = 0, lastRight = 0, tailLeft = 0, tailRight = 0;
    std::atomic<float> where { -1.0f };
};
} // namespace son
