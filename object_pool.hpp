// object_pool.hpp — fixed, preallocated object pool for the hot path.
//
// Every object the pipeline needs is allocated once, up front. acquire() and
// release() are O(1) index pops and pushes, so the trading path never calls
// malloc, never faults a page, and never pays an allocator's tail latency.
//
// Zahava Levy — low-latency C++ examples.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

namespace llx {

template <typename T, std::size_t N>
class ObjectPool {
public:
    ObjectPool() noexcept {
        for (std::size_t i = 0; i < N; ++i) free_[i] = static_cast<std::uint32_t>(i);
        top_ = N;
    }

    // Hand out a slot, or nullptr when exhausted. No allocation.
    T* acquire() noexcept {
        if (top_ == 0) return nullptr;
        return &slots_[free_[--top_]];
    }

    // Return a slot to the pool.
    void release(T* p) noexcept {
        const auto idx = static_cast<std::uint32_t>(p - slots_.data());
        free_[top_++] = idx;
    }

    std::size_t available() const noexcept { return top_; }
    static constexpr std::size_t capacity() noexcept { return N; }

private:
    std::array<T, N> slots_{};
    std::array<std::uint32_t, N> free_{};
    std::size_t top_{0};
};

}  // namespace llx
