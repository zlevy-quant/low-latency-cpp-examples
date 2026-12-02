// spsc_ring.hpp — lock-free single-producer / single-consumer ring buffer.
//
// One writer thread, one reader thread, no mutex, no kernel. The only
// synchronization is a release store paired with an acquire load. Head and
// tail live on separate cache lines so the producer and consumer never fight
// over the same line (false sharing), and each side caches the other index to
// avoid touching the shared atomic on every operation.
//
// Zahava Levy — low-latency C++ examples.
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <new>
#include <type_traits>

namespace llx {

#if defined(__cpp_lib_hardware_interference_size)
inline constexpr std::size_t kCacheLine = std::hardware_destructive_interference_size;
#else
inline constexpr std::size_t kCacheLine = 64;
#endif

// Capacity N must be a power of two so index wrap is a single AND.
template <typename T, std::size_t N>
class SpscRing {
    static_assert(N >= 2 && (N & (N - 1)) == 0, "N must be a power of two");
    static_assert(std::is_trivially_copyable_v<T>, "T should be trivially copyable on the hot path");

public:
    SpscRing() = default;
    SpscRing(const SpscRing&) = delete;
    SpscRing& operator=(const SpscRing&) = delete;

    // Producer side. Returns false if full; never blocks.
    bool push(const T& v) noexcept {
        const std::uint64_t tail = tail_.load(std::memory_order_relaxed);
        // Fast path: trust the cached head, only reload the real one if it looks full.
        if (tail - cached_head_ >= N) {
            cached_head_ = head_.load(std::memory_order_acquire);
            if (tail - cached_head_ >= N) return false;   // genuinely full
        }
        buf_[tail & (N - 1)] = v;
        tail_.store(tail + 1, std::memory_order_release); // publishes the slot
        return true;
    }

    // Consumer side. Returns false if empty; never blocks.
    bool pop(T& out) noexcept {
        const std::uint64_t head = head_.load(std::memory_order_relaxed);
        if (head == cached_tail_) {
            cached_tail_ = tail_.load(std::memory_order_acquire);
            if (head == cached_tail_) return false;        // genuinely empty
        }
        out = buf_[head & (N - 1)];
        head_.store(head + 1, std::memory_order_release);
        return true;
    }

    std::size_t size() const noexcept {
        return static_cast<std::size_t>(tail_.load(std::memory_order_acquire) -
                                        head_.load(std::memory_order_acquire));
    }

private:
    // Each index and its owner's cached copy of the other index share one line,
    // isolated from the other side's line.
    alignas(kCacheLine) std::atomic<std::uint64_t> tail_{0};
    std::uint64_t cached_head_{0};
    alignas(kCacheLine) std::atomic<std::uint64_t> head_{0};
    std::uint64_t cached_tail_{0};
    alignas(kCacheLine) T buf_[N];
};

}  // namespace llx
