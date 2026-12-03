#pragma once

#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <vector>

#include "orderbook/book.hpp"
#include "orderbook/messages.hpp"

namespace orderbook {

// One map per side, ordered so that begin() is the best price. The map types are parameters,
// so that MapBook and PoolMapBook differ only in where their memory comes from.
template <class Bids, class Asks>
class MapSides {
 public:
  MapSides() = default;

  template <class Allocator>
  explicit MapSides(const Allocator& allocator) : bids_(allocator), asks_(allocator) {}

  // A snapshot is the whole known book, so the old levels are dropped.
  void apply(const DepthSnapshot& snapshot) {
    bids_.clear();
    asks_.clear();
    set_levels(bids_, snapshot.bids);
    set_levels(asks_, snapshot.asks);
  }

  void apply(const DepthUpdate& update) {
    set_levels(bids_, update.bids);
    set_levels(asks_, update.asks);
  }

  std::optional<Level> best_bid() const { return best(bids_); }
  std::optional<Level> best_ask() const { return best(asks_); }

  std::size_t bid_count() const { return bids_.size(); }
  std::size_t ask_count() const { return asks_.size(); }

  template <class F>
  void for_each_bid(F visit) const {
    for (const auto& [price, quantity] : bids_) visit(Level{price, quantity});
  }

  template <class F>
  void for_each_ask(F visit) const {
    for (const auto& [price, quantity] : asks_) visit(Level{price, quantity});
  }

 private:
  // Binance web-socket-streams.md, "How to manage a local order book correctly":
  // "If the price level does not exist in the order book, insert it with new quantity."
  // "If the quantity is zero, remove the price level from the order book."
  template <class Side>
  static void set_levels(Side& side, const std::vector<Level>& levels) {
    for (const Level& level : levels) {
      if (level.quantity == 0) {
        // erase by key does nothing if the level is missing. The docs don't cover
        // that case; a delete may target a level outside the snapshot's depth.
        side.erase(level.price);
      } else {
        // The quantity is the new total for the level, not a change to it.
        side[level.price] = level.quantity;
      }
    }
  }

  template <class Side>
  static std::optional<Level> best(const Side& side) {
    if (side.empty()) return std::nullopt;
    const auto& [price, quantity] = *side.begin();
    return Level{price, quantity};
  }

  Bids bids_;
  Asks asks_;
};

// The baseline: plain std::map, which asks `new` for every level.
using MapBook = MapSides<std::map<Price, Quantity, std::greater<>>, std::map<Price, Quantity>>;

static_assert(Book<MapBook>);

}  // namespace orderbook
