#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace orderbook::live {

// A histogram of durations in fixed steps: 20,000 buckets, so 100 ns steps reach 2 ms and
// 10 µs steps reach 200 ms. Anything above lands in the last bucket; the max stays exact.
// One thread writes and another
// reads, so every count is an atomic. The writer uses plain loads and stores, not
// read-modify-write: it is the only writer, and a store is cheaper than a locked add.
//
// The reader may see a count from one message and the max from the next. That is fine for a
// once-a-second display.
class LatencyHistogram {
 public:
  static constexpr std::size_t kBuckets = 20'000;  // the last one also holds everything above

  explicit LatencyHistogram(std::int64_t step_ns = 100) : step_ns_(step_ns) {}

  void add(std::int64_t ns) {
    const auto clamped = std::max<std::int64_t>(ns, 0);
    const auto index = std::min(static_cast<std::size_t>(clamped / step_ns_), kBuckets - 1);
    bump(counts_[index]);
    bump(total_);
    if (clamped > max_.load(std::memory_order_relaxed)) {
      max_.store(clamped, std::memory_order_relaxed);
    }
  }

  std::uint64_t count() const { return total_.load(std::memory_order_relaxed); }
  std::int64_t max_ns() const { return max_.load(std::memory_order_relaxed); }

  // The upper edge of the bucket that holds the given share of samples, so the true value is
  // at most one step lower. 0 if there are no samples.
  std::int64_t percentile_ns(double share) const {
    const std::uint64_t total = count();
    if (total == 0) return 0;
    const auto wanted = static_cast<std::uint64_t>(share * static_cast<double>(total - 1)) + 1;
    std::uint64_t seen = 0;
    for (std::size_t i = 0; i < kBuckets; ++i) {
      seen += counts_[i].load(std::memory_order_relaxed);
      if (seen >= wanted) {
        if (i == kBuckets - 1) return max_ns();  // the open-ended last bucket
        return std::min(static_cast<std::int64_t>(i + 1) * step_ns_, max_ns());
      }
    }
    return max_ns();
  }

 private:
  static void bump(std::atomic<std::uint64_t>& counter) {
    counter.store(counter.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
  }

  std::int64_t step_ns_;
  std::array<std::atomic<std::uint64_t>, kBuckets> counts_{};
  std::atomic<std::uint64_t> total_{0};
  std::atomic<std::int64_t> max_{0};
};

}  // namespace orderbook::live
