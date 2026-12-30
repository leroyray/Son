#pragma once
#include <memory>
#include <vector>

namespace son
{
/** Decoded audio. Immutable once shared with the engine. */
struct SampleData
{
    struct Peak { float low = 0, high = 0; };
    static constexpr int peakFrames = 256;
    std::vector<float> left, right;
    std::vector<Peak> peaks;                    // of both channels together, one per peakFrames; for drawing
    double sampleRate = 48000.0;
    float loudest = 0;                          // of either channel; 0 until findPeaks has run
    float dcLeft = 0, dcRight = 0;              // average level
    float loudestWithoutDc = 0;
    [[nodiscard]] int size() const noexcept { return static_cast<int> (left.size()); }
};
using SamplePtr = std::shared_ptr<const SampleData>;
void findPeaks (SampleData&);                   // fills in `peaks` and what follows it
} // namespace son
