// tick_to_trade.cpp — a minimal but real tick-to-trade hot path, measured.
//
// A producer thread stamps each inbound market-data tick and hands it to a
// consumer thread over a lock-free SPSC ring. The consumer runs the pipeline
// stages (decode -> book update -> signal -> pre-trade risk -> order encode),
// pulling the outbound order from a preallocated pool, then records the
// wire-stamp-to-order latency. Both threads busy-poll; both are pinned to a
// core on Linux. Nothing on the hot path allocates or locks.
//
// Build:  see CMakeLists.txt  (g++ -O2 -std=c++20 -pthread)
// Run:    ./tick_to_trade [messages]
//
// Zahava Levy — low-latency C++ examples.
#include "spsc_ring.hpp"
#include "object_pool.hpp"
#include "latency_stats.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <thread>

#if defined(__linux__)
#include <pthread.h>
#include <sched.h>
#endif

using Clock = std::chrono::steady_clock;

namespace {

inline std::uint64_t now_ns() {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            Clock::now().time_since_epoch()).count());
}

// Busy-wait until the target timestamp. Open-loop paced arrivals keep the ring
// shallow, so we measure the hot path and not queue backpressure.
inline void busy_until(std::uint64_t target) {
    while (now_ns() < target) {
#if defined(__x86_64__)
        __builtin_ia32_pause();
#endif
    }
}

// Pin the calling thread to one core. Best-effort; ignored off Linux.
void pin_to_core(int core) {
#if defined(__linux__)
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(core, &set);
    pthread_setaffinity_np(pthread_self(), sizeof(set), &set);
#else
    (void)core;
#endif
}

// --- market-data tick on the wire ---
struct Tick {
    std::uint64_t t_in;    // producer stamp (ns)
    std::uint32_t symbol;  // symbol id
    std::int32_t  px;      // price in ticks
    std::uint32_t qty;
};

// --- outbound order, drawn from the pool ---
struct Order {
    std::uint32_t symbol;
    std::int32_t  px;
    std::uint32_t qty;
    char          side;
};

constexpr std::size_t kSymbols = 64;

// A tiny top-of-book the consumer keeps warm.
struct Book {
    std::int32_t last[kSymbols]{};
    std::int32_t ema[kSymbols]{};
};

}  // namespace

int main(int argc, char** argv) {
    const std::size_t kMsgs   = (argc > 1) ? std::strtoull(argv[1], nullptr, 10) : 1'000'000;
    const std::size_t kWarmup = kMsgs / 20 + 1;   // drop the cold start
    // Target feed rate (msg/s); the producer paces to it so the ring stays shallow.
    const double rate = (argc > 2) ? std::strtod(argv[2], nullptr) : 2'000'000.0;
    const std::uint64_t gap = static_cast<std::uint64_t>(1e9 / rate);

    static llx::SpscRing<Tick, 1u << 14> ring;    // 16k slots
    static llx::ObjectPool<Order, 1024> pool;
    static Book book;

    llx::LatencyStats stats(kMsgs);
    std::atomic<bool> done{false};

    // ---------------- consumer: the trading hot path ----------------
    std::thread consumer([&] {
        pin_to_core(1);
        Tick tk;
        std::size_t seen = 0;
        volatile std::int64_t sink = 0;   // keep the optimizer honest
        while (true) {
            if (!ring.pop(tk)) {
                if (done.load(std::memory_order_acquire) && ring.size() == 0) break;
                continue;                 // busy-poll, no sleep
            }
            // 1. decode (already typed here; normalize the symbol)
            const std::uint32_t s = tk.symbol & (kSymbols - 1);
            // 2. book update — branch-lean EMA, stays in L1
            book.last[s] = tk.px;
            book.ema[s] += (tk.px - book.ema[s]) >> 4;
            // 3. signal — cheap, predictable
            const std::int32_t edge = tk.px - book.ema[s];
            const bool fire = (edge > 2) | (edge < -2);
            // 4. pre-trade risk — fail-closed on a bad size
            const bool ok = fire & (tk.qty > 0) & (tk.qty <= 10'000);
            if (ok) {
                // 5. order encode — slot from the pool, never malloc
                Order* o = pool.acquire();
                if (o) {
                    o->symbol = s;
                    o->px     = tk.px;
                    o->qty    = tk.qty;
                    o->side   = (edge > 0) ? 'B' : 'S';
                    sink += o->px;         // "route"
                    pool.release(o);
                }
            }
            const std::uint64_t lat = now_ns() - tk.t_in;
            if (seen++ >= kWarmup) stats.record(lat);
        }
        (void)sink;
    });

    // ---------------- producer: the feed ----------------
    std::thread producer([&] {
        pin_to_core(0);
        std::uint32_t x = 0x9e3779b9u;    // cheap xorshift for synthetic ticks
        std::uint64_t next = now_ns();
        for (std::size_t i = 0; i < kMsgs; ++i) {
            x ^= x << 13; x ^= x >> 17; x ^= x << 5;
            next += gap;
            busy_until(next);             // paced arrival
            Tick tk;
            tk.symbol = x & (kSymbols - 1);
            tk.px     = 10'000 + static_cast<std::int32_t>(x % 200) - 100;
            tk.qty    = 1 + (x % 500);
            tk.t_in   = now_ns();
            while (!ring.push(tk)) { /* ring full: spin until the consumer drains */ }
        }
        done.store(true, std::memory_order_release);
    });

    const auto t0 = Clock::now();
    producer.join();
    consumer.join();
    const auto t1 = Clock::now();

    const double secs = std::chrono::duration<double>(t1 - t0).count();
    std::printf("tick-to-trade: %zu messages in %.3f s  =  %.2f M msg/s\n",
                kMsgs, secs, kMsgs / secs / 1e6);
    stats.report("tick-to-trade latency (wire stamp -> order encoded)");
    return 0;
}
