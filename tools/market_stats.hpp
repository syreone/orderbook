#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <vector>

#include "orderbook/book.hpp"

namespace orderbook {

// Exact counts of whole numbers.
class Counts {
 public:
  void add(std::int64_t value) {
    ++counts_[value];
    ++total_;
  }
  std::size_t total() const { return total_; }

  // Nearest rank: the smallest value that at least `percent` of the values don't exceed.
  std::int64_t percentile(double percent) const {
    const double wanted = percent / 100.0 * static_cast<double>(total_);
    std::size_t seen = 0;
    for (const auto& [value, count] : counts_) {
      seen += count;
      if (static_cast<double>(seen) >= wanted) return value;
    }
    return 0;
  }

  // The share of values below `limit`, in percent.
  double percent_below(std::int64_t limit) const {
    if (total_ == 0) return 0;
    std::size_t below = 0;
    for (const auto& [value, count] : counts_) {
      if (value < limit) below += count;
    }
    return 100.0 * static_cast<double>(below) / static_cast<double>(total_);
  }

 private:
  std::map<std::int64_t, std::size_t> counts_;
  std::size_t total_ = 0;
};

struct SideStats {
  std::size_t added = 0;            // a price the book did not have
  std::size_t changed = 0;          // a new quantity at a price it had
  std::size_t deleted = 0;          // a price it had
  std::size_t deleted_missing = 0;  // a price it did not have
  Counts levels_away;               // how many levels were better than this one
  std::size_t new_best = 0;         // added at a price better than the best
  std::size_t missing_better = 0;   // of deleted_missing: better than the best
  Counts ticks_away;                // price steps from the best; below 0 is better than the best
  Counts depth;                     // levels on the side, before each message
};

// Watches a replay. Every level is compared with the book as it was before its message.
class MarketStats {
 public:
  explicit MarketStats(Price tick) : tick_(tick) {}

  template <Book B>
  void before(const B& book, const DepthUpdate& update) {
    levels_per_message.add(static_cast<std::int64_t>(update.bids.size() + update.asks.size()));
    std::vector<Price> prices;
    book.for_each_bid([&](const Level& level) { prices.push_back(-level.price); });
    add(bids, prices, update.bids, -1);
    prices.clear();
    book.for_each_ask([&](const Level& level) { prices.push_back(level.price); });
    add(asks, prices, update.asks, 1);
  }

  template <Book B>
  void after(const B&, const DepthUpdate&) {}

  SideStats bids;
  SideStats asks;
  Counts levels_per_message;
  std::size_t off_tick = 0;  // prices that are not a whole number of ticks from the best

 private:
  // Bid prices are negated, so on both sides smaller is better and `prices` is sorted.
  void add(SideStats& side, const std::vector<Price>& prices, const std::vector<Level>& levels,
           Price sign) {
    side.depth.add(static_cast<std::int64_t>(prices.size()));
    for (const Level& level : levels) {
      const Price price = sign * level.price;
      const auto place = std::lower_bound(prices.begin(), prices.end(), price);
      const bool known = place != prices.end() && *place == price;
      if (level.quantity == 0) {
        ++(known ? side.deleted : side.deleted_missing);
      } else {
        ++(known ? side.changed : side.added);
      }
      side.levels_away.add(place - prices.begin());
      if (prices.empty()) continue;  // no best price to measure from
      const Price distance = price - prices.front();
      if (distance % tick_ != 0) ++off_tick;
      side.ticks_away.add(distance / tick_);
      if (distance < 0) ++(level.quantity == 0 ? side.missing_better : side.new_best);
    }
  }

  Price tick_;
};

}  // namespace orderbook
