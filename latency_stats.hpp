// latency_stats.hpp — collect per-message latencies and report the tail.
//
// Samples are stored in a preallocated vector (reserved before timing starts),
// so recording a sample never allocates. Percentiles come from a sorted copy
// after the run. The point of the whole exercise is the tail, so p99 / p99.9 /
// p99.99 / max get first billing, not the mean.
//
// Zahava Levy — low-latency C++ examples.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace llx {

class LatencyStats {
public:
    explicit LatencyStats(std::size_t expected) { ns_.reserve(expected); }

    inline void record(std::uint64_t ns) { ns_.push_back(ns); }
    std::size_t count() const { return ns_.size(); }

    std::uint64_t percentile(double p) {
        if (ns_.empty()) return 0;
        ensure_sorted();
        std::size_t idx = static_cast<std::size_t>(p * (sorted_.size() - 1));
        return sorted_[idx];
    }
    std::uint64_t min() { ensure_sorted(); return sorted_.front(); }
    std::uint64_t max() { ensure_sorted(); return sorted_.back(); }

    double mean() const {
        if (ns_.empty()) return 0;
        unsigned long long s = 0;
        for (auto v : ns_) s += v;
        return static_cast<double>(s) / ns_.size();
    }

    void report(const std::string& title) {
        std::printf("\n%s  (%zu samples)\n", title.c_str(), ns_.size());
        std::printf("  mean    %8.0f ns\n", mean());
        std::printf("  p50     %8llu ns\n", (unsigned long long)percentile(0.50));
        std::printf("  p90     %8llu ns\n", (unsigned long long)percentile(0.90));
        std::printf("  p99     %8llu ns\n", (unsigned long long)percentile(0.99));
        std::printf("  p99.9   %8llu ns\n", (unsigned long long)percentile(0.999));
        std::printf("  p99.99  %8llu ns\n", (unsigned long long)percentile(0.9999));
        std::printf("  max     %8llu ns\n", (unsigned long long)max());
        histogram();
    }

    // Compact log-ish text histogram so the tail is visible, not averaged away.
    void histogram() {
        ensure_sorted();
        const std::uint64_t p50 = percentile(0.50);
        const std::uint64_t hi = percentile(0.999);
        if (hi == 0) return;
        constexpr int kBins = 16;
        const double lo = static_cast<double>(p50) * 0.5;
        const double span = (static_cast<double>(hi) * 1.2 - lo);
        std::vector<std::size_t> bins(kBins, 0);
        std::size_t overflow = 0;
        for (auto v : sorted_) {
            if (v < lo) { bins[0]++; continue; }
            int b = static_cast<int>((v - lo) / span * kBins);
            if (b >= kBins) { overflow++; continue; }
            bins[b]++;
        }
        std::size_t peak = overflow;
        for (auto c : bins) peak = std::max(peak, c);
        std::printf("  distribution (ns):\n");
        for (int i = 0; i < kBins; ++i) {
            std::uint64_t edge = static_cast<std::uint64_t>(lo + span * i / kBins);
            int w = peak ? static_cast<int>(40.0 * bins[i] / peak) : 0;
            std::printf("  %8llu |%s %zu\n", (unsigned long long)edge,
                        std::string(w, '#').c_str(), bins[i]);
        }
        if (overflow) {
            int w = peak ? static_cast<int>(40.0 * overflow / peak) : 0;
            std::printf("  %7llu+ |%s %zu  (tail beyond p99.9)\n",
                        (unsigned long long)(lo + span), std::string(w, '#').c_str(), overflow);
        }
    }

private:
    void ensure_sorted() {
        if (sorted_.size() != ns_.size()) {
            sorted_ = ns_;
            std::sort(sorted_.begin(), sorted_.end());
        }
    }
    std::vector<std::uint64_t> ns_;
    std::vector<std::uint64_t> sorted_;
};

}  // namespace llx
