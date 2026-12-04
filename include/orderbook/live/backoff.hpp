#pragma once

#include <algorithm>
#include <chrono>
#include <random>

namespace orderbook::live {

// Exponential backoff with random jitter. The n-th wait in a row is between d/2 and d, where
// d = min(cap, base * 2^n). The random half spreads out clients that failed at the same time,
// so they don't all come back at once. The fixed half keeps a minimum wait.
class Backoff {
 public:
  using Duration = std::chrono::milliseconds;

  Backoff(Duration base, Duration cap) : base_(base), cap_(cap) {}

  template <class Random>
  Duration next(Random& random) {
    Duration ceiling = base_;
    // Doubling stops at the cap, so this can't overflow however many failures there are.
    for (int i = 0; i < attempt_ && ceiling < cap_; ++i) ceiling *= 2;
    ceiling = std::min(ceiling, cap_);
    ++attempt_;
    const Duration half = ceiling / 2;
    std::uniform_int_distribution<Duration::rep> jitter(0, (ceiling - half).count());
    return half + Duration(jitter(random));
  }

  // After a success, the next failure starts again from `base`.
  void reset() { attempt_ = 0; }
  int attempt() const { return attempt_; }

 private:
  Duration base_;
  Duration cap_;
  int attempt_ = 0;
};

}  // namespace orderbook::live
