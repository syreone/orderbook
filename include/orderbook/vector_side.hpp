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

// One side as a sorted vector, worst key first and best key last. Adding or deleting moves
// every better level one place, so changes near the best price are cheap.
class VectorSide {
 public:
  void clear() { levels_.clear(); }
  std::size_t size() const { return levels_.size(); }
  bool empty() const { return levels_.empty(); }
  const KeyLevel& best() const { return levels_.back(); }  // only if not empty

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

  // Replaces everything. Sorting once is much cheaper than inserting a snapshot level by
  // level: snapshots come best first, so every insert would move the whole vector.
  template <class Keys>
  void assign(const std::vector<Level>& levels) {
    levels_.clear();
    levels_.reserve(levels.size());
    for (const Level& level : levels) {
      levels_.push_back({Keys::key(level.price), level.quantity});
    }
    // Stable keeps repeated prices in message order, so that the last one can win.
    std::stable_sort(levels_.begin(), levels_.end(), worse_first);
    std::size_t kept = 0;
    for (std::size_t i = 0; i < levels_.size(); ++i) {
      const bool last_of_its_price =
          i + 1 == levels_.size() || levels_[i + 1].key != levels_[i].key;
      if (last_of_its_price && levels_[i].quantity != 0) levels_[kept++] = levels_[i];
    }
    levels_.resize(kept);
  }

  // Moves the levels with first <= key <= last out of the vector, in one block.
  template <class F>
  void take(Price first, Price last, F sink) {
    const auto begin = find(last);
    auto end = begin;
    while (end != levels_.end() && end->key >= first) ++end;
    for (auto level = begin; level != end; ++level) sink(level->key, level->quantity);
    levels_.erase(begin, end);
  }

  // Adds levels, worst key first, in one block. No existing key may lie between them.
  void insert_block(const std::vector<KeyLevel>& block) {
    if (block.empty()) return;
    levels_.insert(find(block.front().key), block.begin(), block.end());
  }

  template <class F>
  void for_each(F visit) const {
    for (const KeyLevel& level : std::views::reverse(levels_)) visit(level.key, level.quantity);
  }

 private:
  static bool worse_first(const KeyLevel& left, const KeyLevel& right) {
    return left.key > right.key;
  }

  // The first level that is not worse than `key`: the level itself, or where it belongs.
  std::vector<KeyLevel>::iterator find(Price key) {
    return std::lower_bound(levels_.begin(), levels_.end(), KeyLevel{key, 0}, worse_first);
  }

  std::vector<KeyLevel> levels_;
};

}  // namespace orderbook
