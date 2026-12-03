#pragma once

#include <cstddef>
#include <optional>
#include <vector>

#include "orderbook/book.hpp"
#include "orderbook/vector_side.hpp"

namespace orderbook {

// One sorted vector per side, with the best price at the back.
class VectorBook {
 public:
  // A snapshot is the whole known book, so the old levels are dropped.
  void apply(const DepthSnapshot& snapshot) {
    bids_.assign<BidKey>(snapshot.bids);
    asks_.assign<AskKey>(snapshot.asks);
  }

  void apply(const DepthUpdate& update) {
    for (const Level& level : update.bids) bids_.set(BidKey::key(level.price), level.quantity);
    for (const Level& level : update.asks) asks_.set(AskKey::key(level.price), level.quantity);
  }

  std::optional<Level> best_bid() const { return best<BidKey>(bids_); }
  std::optional<Level> best_ask() const { return best<AskKey>(asks_); }

  std::size_t bid_count() const { return bids_.size(); }
  std::size_t ask_count() const { return asks_.size(); }

  template <class F>
  void for_each_bid(F visit) const {
    bids_.for_each(
        [&](Price key, Quantity quantity) { visit(Level{BidKey::price(key), quantity}); });
  }

  template <class F>
  void for_each_ask(F visit) const {
    asks_.for_each(
        [&](Price key, Quantity quantity) { visit(Level{AskKey::price(key), quantity}); });
  }

 private:
  template <class Keys>
  static std::optional<Level> best(const VectorSide& side) {
    if (side.empty()) return std::nullopt;
    return Level{Keys::price(side.best().key), side.best().quantity};
  }

  VectorSide bids_;
  VectorSide asks_;
};

static_assert(Book<VectorBook>);

}  // namespace orderbook
