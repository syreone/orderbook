#pragma once

#include <cstddef>

#include "orderbook/book.hpp"

namespace orderbook {

// Counts where a ladder finds each level change: in its window or in its fallback. The
// window moves only between messages, so looking before each message is exact.
struct LadderStats {
  template <class Ladder>
  void before(const Ladder& book, const DepthUpdate& update) {
    for (const Level& level : update.bids) {
      ++bid_changes;
      if (!book.bid_side().price_in_window(level.price)) ++bid_fallback;
    }
    for (const Level& level : update.asks) {
      ++ask_changes;
      if (!book.ask_side().price_in_window(level.price)) ++ask_fallback;
    }
  }

  template <class Ladder>
  void after(const Ladder&, const DepthUpdate&) {}

  double bid_fallback_percent() const { return percent(bid_fallback, bid_changes); }
  double ask_fallback_percent() const { return percent(ask_fallback, ask_changes); }

  std::size_t bid_changes = 0;
  std::size_t ask_changes = 0;
  std::size_t bid_fallback = 0;
  std::size_t ask_fallback = 0;

 private:
  static double percent(std::size_t part, std::size_t whole) {
    return whole == 0 ? 0 : 100.0 * static_cast<double>(part) / static_cast<double>(whole);
  }
};

}  // namespace orderbook
