// queue_shootout.cpp — the same hand-off, lock-free vs. a mutex queue.
//
// One producer streams integers to one consumer and we measure the per-item
// hand-off latency two ways: the lock-free SPSC ring, and a std::mutex +
// std::queue. Same work, same threads; the only difference is the hand-off.
// The medians are often close. The tail is not, and the tail is what a venue
// sees on a busy open.
//
// Zahava Levy — low-latency C++ examples.
#include "spsc_ring.hpp"
#include "latency_stats.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <queue>
#include <thread>

using Clock = std::chrono::steady_clock;

namespace {
inline std::uint64_t now_ns() {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            Clock::now().time_since_epoch()).count());
}
inline void busy_until(std::uint64_t target) {
    while (now_ns() < target) {
#if defined(__x86_64__)
        __builtin_ia32_pause();
#endif
    }
}
struct Msg { std::uint64_t t_in; std::uint64_t payload; };
constexpr std::size_t kMsgs = 1'000'000;
constexpr std::size_t kWarmup = kMsgs / 20;
constexpr std::uint64_t kGap = 500;  // ns between arrivals (~2 M msg/s, paced)
}  // namespace

static void run_lockfree(llx::LatencyStats& stats) {
    static llx::SpscRing<Msg, 1u << 12> ring;
    std::atomic<bool> done{false};
    std::thread cons([&] {
        Msg m; std::size_t seen = 0; volatile std::uint64_t sink = 0;
        while (true) {
            if (!ring.pop(m)) { if (done.load(std::memory_order_acquire) && ring.size()==0) break; continue; }
            sink += m.payload;
            const std::uint64_t lat = now_ns() - m.t_in;
            if (seen++ >= kWarmup) stats.record(lat);
        }
        (void)sink;
    });
    std::thread prod([&] {
        std::uint64_t next = now_ns();
        for (std::size_t i = 0; i < kMsgs; ++i) {
            next += kGap; busy_until(next);
            Msg m{now_ns(), i};
            while (!ring.push(m)) {}
        }
        done.store(true, std::memory_order_release);
    });
    prod.join(); cons.join();
}

static void run_mutex(llx::LatencyStats& stats) {
    std::queue<Msg> q;
    std::mutex mtx;
    std::atomic<bool> done{false};
    std::thread cons([&] {
        std::size_t seen = 0; volatile std::uint64_t sink = 0;
        while (true) {
            Msg m; bool got = false;
            {
                std::lock_guard<std::mutex> lk(mtx);
                if (!q.empty()) { m = q.front(); q.pop(); got = true; }
            }
            if (!got) { if (done.load(std::memory_order_acquire)) { std::lock_guard<std::mutex> lk(mtx); if (q.empty()) break; } continue; }
            sink += m.payload;
            const std::uint64_t lat = now_ns() - m.t_in;
            if (seen++ >= kWarmup) stats.record(lat);
        }
        (void)sink;
    });
    std::thread prod([&] {
        std::uint64_t next = now_ns();
        for (std::size_t i = 0; i < kMsgs; ++i) {
            next += kGap; busy_until(next);
            Msg m{now_ns(), i};
            { std::lock_guard<std::mutex> lk(mtx); q.push(m); }
        }
        done.store(true, std::memory_order_release);
    });
    prod.join(); cons.join();
}

int main() {
    std::printf("queue shoot-out: %zu messages, one producer, one consumer\n", kMsgs);
    llx::LatencyStats lf(kMsgs), mx(kMsgs);
    run_lockfree(lf);
    run_mutex(mx);
    lf.report("lock-free SPSC ring — hand-off latency");
    mx.report("std::mutex + std::queue — hand-off latency");

    std::printf("\ntail comparison (lower is better):\n");
    std::printf("  p99.9   lock-free %llu ns   vs   mutex %llu ns   (%.1fx)\n",
                (unsigned long long)lf.percentile(0.999),
                (unsigned long long)mx.percentile(0.999),
                (double)mx.percentile(0.999) / (double)(lf.percentile(0.999) ? lf.percentile(0.999) : 1));
    std::printf("  max     lock-free %llu ns   vs   mutex %llu ns\n",
                (unsigned long long)lf.max(), (unsigned long long)mx.max());
    return 0;
}
