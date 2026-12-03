#pragma once

#include <algorithm>
#include <cstddef>
#include <optional>
#include <ranges>
#include <vector>

#include "orderbook/book.hpp"
#include "orderbook/vector_side.hpp"

namespace orderbook::bench {

// VectorBook as it was before it loaded snapshots in one pass: copy all levels, then sort.
// Only here to measure what the one pass saves. Its load() must stay as it was.
class SortLoadBook {
 public:
  void apply(const DepthSnapshot& snapshot) {
    load<BidKey>(bids_, snapshot.bids);
    load<AskKey>(asks_, snapshot.asks);
  }

  void apply(const DepthUpdate& update) {
    for (const Level& level : update.bids) set(bids_, BidKey::key(level.price), level.quantity);
    for (const Level& level : update.asks) set(asks_, AskKey::key(level.price), level.quantity);
  }

  std::optional<Level> best_bid() const { return best<BidKey>(bids_); }
  std::optional<Level> best_ask() const { return best<AskKey>(asks_); }
  std::size_t bid_count() const { return bids_.size(); }
  std::size_t ask_count() const { return asks_.size(); }

  template <class F>
  void for_each_bid(F visit) const {
    for (const KeyLevel& level : std::views::reverse(bids_)) {
      visit(Level{BidKey::price(level.key), level.quantity});
    }
  }

  template <class F>
  void for_each_ask(F visit) const {
    for (const KeyLevel& level : std::views::reverse(asks_)) {
      visit(Level{AskKey::price(level.key), level.quantity});
    }
  }

 private:
  using Side = std::vector<KeyLevel>;  // worst key first

  static bool worse_first(const KeyLevel& left, const KeyLevel& right) {
    return left.key > right.key;
  }

  template <class Keys>
  static void load(Side& side, const std::vector<Level>& levels) {
    side.clear();
    side.reserve(levels.size());
    for (const Level& level : levels) {
      side.push_back({Keys::key(level.price), level.quantity});
    }
    std::stable_sort(side.begin(), side.end(), worse_first);
    std::size_t kept = 0;
    for (std::size_t i = 0; i < side.size(); ++i) {
      const bool last_of_its_price = i + 1 == side.size() || side[i + 1].key != side[i].key;
      if (last_of_its_price && side[i].quantity != 0) side[kept++] = side[i];
    }
    side.resize(kept);
  }

  static void set(Side& side, Price key, Quantity quantity) {
    const auto place = std::lower_bound(side.begin(), side.end(), KeyLevel{key, 0}, worse_first);
    const bool known = place != side.end() && place->key == key;
    if (quantity == 0) {
      if (known) side.erase(place);
    } else if (known) {
      place->quantity = quantity;
    } else {
      side.insert(place, KeyLevel{key, quantity});
    }
  }

  template <class Keys>
  static std::optional<Level> best(const Side& side) {
    if (side.empty()) return std::nullopt;
    return Level{Keys::price(side.back().key), side.back().quantity};
  }

  Side bids_;
  Side asks_;
};

static_assert(Book<SortLoadBook>);

}  // namespace orderbook::bench
