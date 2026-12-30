#pragma once
#include <atomic>
#include <memory>

namespace son
{
/** Copy-on-write value. Copies share storage until one is written, so keeping a
    whole Project per undo step costs only what that step changed.
    Not thread-safe for writers: Projects are edited on the message thread only. */
template <typename T>
class Cow
{
public:
    Cow() : ptr (std::make_shared<T>()) {}
    Cow (T value) : ptr (std::make_shared<T> (std::move (value))) {}   // NOLINT: implicit by design
    const T& operator*() const noexcept { return *ptr; }
    const T* operator->() const noexcept { return ptr.get(); }
    T& write()
    {
        if (ptr.use_count() > 1) ptr = std::make_shared<T> (*ptr);
        else std::atomic_thread_fence (std::memory_order_acquire);    // another thread may just have finished reading it
        return *ptr;
    }
    [[nodiscard]] bool sharesStorageWith (const Cow& other) const noexcept { return ptr == other.ptr; }
    bool operator== (const Cow& other) const { return ptr == other.ptr || *ptr == *other.ptr; }

private:
    std::shared_ptr<T> ptr;
};
} // namespace son
