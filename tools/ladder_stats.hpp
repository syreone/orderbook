#pragma once

#include <algorithm>
#include <cstddef>
#include <vector>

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

// How many levels a sorted vector has to move for the adds and deletes of a recording: the
// levels better than the changed one if the best is at the back, the others if it is in front.
// With a ladder, only changes outside its window count, and only fallback levels move.
// Compared with the book before each message, so it is a close estimate.
struct MoveStats {
  template <class B>
  void before(const B& book, const DepthUpdate& update) {
    prices_.clear();
    book.for_each_bid([this](const Level& level) { prices_.push_back(-level.price); });
    for (const Level& level : update.bids) add(book, level, true);
    prices_.clear();
    book.for_each_ask([this](const Level& level) { prices_.push_back(level.price); });
    for (const Level& level : update.asks) add(book, level, false);
  }

  template <class B>
  void after(const B&, const DepthUpdate&) {}

  // Per level change, also counting the changes that move nothing.
  double back_per_change() const { return static_cast<double>(back) / static_cast<double>(all); }
  double front_per_change() const { return static_cast<double>(front) / static_cast<double>(all); }

  std::size_t all = 0;
  std::size_t back = 0;
  std::size_t front = 0;

 private:
  template <class B>
  void add(const B& book, const Level& level, bool bid) {
    ++all;
    const Price price = bid ? -level.price : level.price;
    const auto place = std::lower_bound(prices_.begin(), prices_.end(), price);
    const bool known = place != prices_.end() && *place == price;
    if (known != (level.quantity == 0)) return;  // a new quantity, or a missing delete
    const auto better = static_cast<std::size_t>(place - prices_.begin());
    std::size_t in_window = 0;
    if constexpr (requires { book.bid_side(); }) {
      const bool inside = bid ? book.bid_side().price_in_window(level.price)
                              : book.ask_side().price_in_window(level.price);
      if (inside) return;
      const std::size_t far =
          bid ? book.bid_side().fallback_size() : book.ask_side().fallback_size();
      in_window = prices_.size() - far;
    }
    if (better > in_window) back += better - in_window;
    front += prices_.size() - better;
  }

  std::vector<Price> prices_;  // best first; bids negated
};

}  // namespace orderbook
