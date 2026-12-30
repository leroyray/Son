#pragma once
#include <array>
#include <atomic>
#include <cstddef>

namespace son
{
/** Wait-free single-producer single-consumer queue with fixed storage. */
template <typename T, std::size_t Capacity>
class SpscQueue
{
    static_assert ((Capacity & (Capacity - 1)) == 0, "Capacity must be a power of two");

public:
    bool push (const T& item) noexcept
    {
        const auto w = writeIndex.load (std::memory_order_relaxed);
        if (w - readIndex.load (std::memory_order_acquire) == Capacity) return false;
        items[w & (Capacity - 1)] = item;
        writeIndex.store (w + 1, std::memory_order_release);
        return true;
    }
    bool pop (T& item) noexcept
    {
        const auto r = readIndex.load (std::memory_order_relaxed);
        if (r == writeIndex.load (std::memory_order_acquire)) return false;
        item = items[r & (Capacity - 1)];
        readIndex.store (r + 1, std::memory_order_release);
        return true;
    }
    [[nodiscard]] bool hasSpace() const noexcept
    {
        return writeIndex.load (std::memory_order_relaxed) - readIndex.load (std::memory_order_acquire) < Capacity;
    }

private:
    std::array<T, Capacity> items {};
    alignas (64) std::atomic<std::size_t> writeIndex { 0 };
    alignas (64) std::atomic<std::size_t> readIndex { 0 };
};
} // namespace son
