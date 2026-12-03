#pragma once

#include <algorithm>
#include <cstddef>
#include <limits>
#include <ranges>
#include <vector>

#include "orderbook/messages.hpp"

namespace orderbook {

// A key is a price turned so that smaller is always better. Both sides of a book can then
// share one piece of code. Prices are never negative, so this can't overflow.
struct BidKey {
  static Price key(Price price) { return std::numeric_limits<Price>::max() - price; }
  static Price price(Price key) { return std::numeric_limits<Price>::max() - key; }
};
struct AskKey {
  static Price key(Price price) { return price; }
  static Price price(Price key) { return key; }
};

struct KeyLevel {
  Price key{};
  Quantity quantity{};
};

// One side as a sorted vector. Normally the best key is last. Adding or deleting then moves
// every better level one place, so changes near the best price are cheap.
// BestAtBack = false is only for the benchmarks: it shows what the other order costs.
template <bool BestAtBack = true>
class BasicVectorSide {
 public:
  void clear() { levels_.clear(); }
  std::size_t size() const { return levels_.size(); }
  bool empty() const { return levels_.empty(); }

  // Only if not empty.
  const KeyLevel& best() const { return BestAtBack ? levels_.back() : levels_.front(); }

  void set(Price key, Quantity quantity) {
    const auto place = find(key);
    const bool known = place != levels_.end() && place->key == key;
    if (quantity == 0) {
      if (known) levels_.erase(place);
    } else if (known) {
      place->quantity = quantity;
    } else {
      levels_.insert(place, KeyLevel{key, quantity});
    }
  }

  // Replaces everything. Binance sends snapshots sorted, best first, so one pass is enough
  // and nothing is moved. A snapshot in another order is sorted first.
  template <class Keys>
  void assign(const std::vector<Level>& levels) {
    levels_.clear();
    levels_.reserve(levels.size());
    const bool sorted =
        BestAtBack ? append_sorted<Keys>(std::views::reverse(levels)) : append_sorted<Keys>(levels);
    if (!sorted) assign_unsorted<Keys>(levels);
  }

  // Moves the levels with first <= key <= last out of the vector, in one block.
  template <class F>
    requires BestAtBack
  void take(Price first, Price last, F sink) {
    const auto begin = find(last);
    auto end = begin;
    while (end != levels_.end() && end->key >= first) ++end;
    for (auto level = begin; level != end; ++level) sink(level->key, level->quantity);
    levels_.erase(begin, end);
  }

  // Adds levels, worst key first, in one block. No existing key may lie between them.
  void insert_block(const std::vector<KeyLevel>& block)
    requires BestAtBack
  {
    if (block.empty()) return;
    levels_.insert(find(block.front().key), block.begin(), block.end());
  }

  template <class F>
  void for_each(F visit) const {
    const auto visit_level = [&](const KeyLevel& level) { visit(level.key, level.quantity); };
    if constexpr (BestAtBack) {
      std::ranges::for_each(std::views::reverse(levels_), visit_level);
    } else {
      std::ranges::for_each(levels_, visit_level);
    }
  }

 private:
  // The order of the vector.
  static bool before(const KeyLevel& left, const KeyLevel& right) {
    return BestAtBack ? left.key > right.key : left.key < right.key;
  }

  // Copies levels that are already in the vector's order. Returns false, with the job half
  // done, if two of them are out of order or have the same price.
  template <class Keys, class Range>
  bool append_sorted(const Range& levels) {
    KeyLevel last;
    bool first = true;
    for (const Level& level : levels) {
      const KeyLevel next{Keys::key(level.price), level.quantity};
      if (!first && !before(last, next)) return false;
      if (next.quantity != 0) levels_.push_back(next);
      last = next;
      first = false;
    }
    return true;
  }

  template <class Keys>
  void assign_unsorted(const std::vector<Level>& levels) {
    levels_.clear();
    for (const Level& level : levels) {
      levels_.push_back({Keys::key(level.price), level.quantity});
    }
    // Stable keeps repeated prices in message order, so that the last one can win.
    std::stable_sort(levels_.begin(), levels_.end(), before);
    std::size_t kept = 0;
    for (std::size_t i = 0; i < levels_.size(); ++i) {
      const bool last_of_its_price =
          i + 1 == levels_.size() || levels_[i + 1].key != levels_[i].key;
      if (last_of_its_price && levels_[i].quantity != 0) levels_[kept++] = levels_[i];
    }
    levels_.resize(kept);
  }

  // The level with this key, or where it belongs.
  std::vector<KeyLevel>::iterator find(Price key) {
    return std::lower_bound(levels_.begin(), levels_.end(), KeyLevel{key, 0}, before);
  }

  std::vector<KeyLevel> levels_;
};

using VectorSide = BasicVectorSide<>;

}  // namespace orderbook
