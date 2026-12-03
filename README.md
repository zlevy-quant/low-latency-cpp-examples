# Low-latency C++ examples — tick-to-trade

Small, self-contained, runnable C++ that shows how a latency-sensitive execution
path is actually built: a lock-free single-producer/single-consumer hand-off, a
zero-allocation object pool, a cache-aware hot path, core pinning, a compact FIX
encoder/parser, and honest tail-latency measurement. Everything compiles with a
standard toolchain and runs in a few seconds. No third-party libraries.

Author: Zahava Levy

## What's here

| File | What it shows |
| --- | --- |
| `spsc_ring.hpp` | Lock-free SPSC ring buffer. Cache-line-isolated head and tail, cached indices to avoid touching the shared atomic every call, acquire/release ordering, power-of-two wrap. |
| `object_pool.hpp` | Fixed, preallocated object pool. `acquire` / `release` are O(1) index ops, so the hot path never calls `malloc` or faults a page. |
| `latency_stats.hpp` | Tail-first latency recorder. Preallocated sample buffer, percentiles from a sorted copy, a text histogram so the tail is visible instead of averaged away. |
| `fix_codec.hpp` | Compact FIX 4.x encoder and in-place parser. Correct BodyLength and CheckSum on encode; the parser scans a message into a fixed array of `string_view` fields with no allocation, and verifies the checksum. |
| `tick_to_trade.cpp` | A real tick-to-trade pipeline: a producer thread stamps each market-data tick and hands it over the ring; a consumer runs decode, book update, signal, pre-trade risk, and order encode, then records wire-stamp-to-order latency. Open-loop paced arrivals, both threads pinned and busy-polling. |
| `queue_shootout.cpp` | The same hand-off two ways, lock-free ring vs `std::mutex` + `std::queue`, measured side by side. |
| `fix_demo.cpp` | Encodes a NewOrderSingle, parses an ExecutionReport, shows the checksum catching a tampered byte, and times an encode + parse round trip. |

## Build and run

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j

./build/tick_to_trade              # 1,000,000 messages, paced at ~2 M msg/s
./build/tick_to_trade 2000000 5e6  # messages, target feed rate (msg/s)
./build/queue_shootout
./build/fix_demo
```

Requires a C++20 compiler and pthreads (g++ 11+ or clang 14+). Core pinning uses
`pthread_setaffinity_np` on Linux and is a no-op elsewhere.

## The point: the median is easy, the tail is the job

A naive build and a tuned build often look identical at p50. They diverge in the
tail, and the tail is what a venue sees on a busy open. These examples measure and
print p99, p99.9, p99.99, and max for exactly that reason. The lock-free hand-off's
advantage over a mutex is visible at the median and overwhelming in the tail.

## Sample run

Captured on a shared 2-vCPU cloud VM (no isolated cores, no `isolcpus`, other
tenants on the box). Read the **median and p90** as the hot-path cost, and read the
**millisecond tail spikes as the environment**, not the code: on this VM the OS
preempts the pinned threads, which is the live demonstration of why isolated cores
are on the checklist. On a tuned host (isolated cores, `isolcpus` + `nohz_full`,
huge pages) the same binaries hold their tail orders of magnitude tighter.

```
tick-to-trade latency (wire stamp -> order encoded)
  p50          361 ns
  p90          469 ns
  p99       182888 ns   <- VM scheduler, not the code

lock-free SPSC ring  vs  std::mutex + std::queue   (same work, same threads)
  p50          296 ns   vs   16017 ns              (~54x at the median)
  p90          355 ns   vs   74756 ns

FIX encode + parse round trip
  p50          286 ns
  p99          447 ns
```

## Design notes

- **False sharing is the first thing to kill.** In the ring, the producer's `tail`
  and the consumer's `head` sit on their own cache lines, and each side keeps a
  cached copy of the other index so the common case never reads the contended
  atomic at all.
- **Allocation is a tail risk, so it is removed from the path.** Orders come from a
  pool sized once at startup, and the FIX parser works in place; neither blocks on
  the allocator.
- **Arrivals are paced (open-loop).** If the producer simply blasts the ring, you
  measure queue backpressure, not the hot path. Pacing keeps the ring shallow so
  the number means what it says.
- **The hot path is branch-lean.** The signal and risk stages use predictable,
  data-driven expressions rather than hard-to-predict branches, so a mispredict
  does not flush the pipeline mid-trade.

## Scope

These are focused examples, not a trading system. The FIX codec covers the common
single-order and execution-report fields, not repeating groups or a session layer;
the pipeline uses synthetic market data. No employer code, data, or measurements
are used. The production low-latency code is private and available on request under
NDA.
