#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <random>
#include <vector>

#include "common.hpp"

namespace orderbook::bench {

// What the recording teaches: how each change looks, and how far apart levels are.
enum class Kind : std::uint8_t { Add, Change, Delete, DeleteMissing };

struct Event {
  bool bid;
  Kind kind;
  std::size_t better;  // how many levels were better than this one
};

struct Market {
  std::vector<Event> events;
  std::array<std::vector<Price>, 2> gaps;  // ticks between neighbours in the last book: asks, bids
  std::size_t message_size = 1;            // mean level changes per message
};

class MarketCollector {
 public:
  template <Book B>
  void before(const B& book, const DepthUpdate& update) {
    ++messages_;
    prices_.clear();
    book.for_each_bid([&](const Level& level) { prices_.push_back(-level.price); });
    add(update.bids, true);
    prices_.clear();
    book.for_each_ask([&](const Level& level) { prices_.push_back(level.price); });
    add(update.asks, false);
  }
  template <Book B>
  void after(const B&, const DepthUpdate&) {}

  Market finish(const MapBook& book) {
    Market market;
    market.events = std::move(events_);
    market.message_size = std::max<std::size_t>(1, market.events.size() / messages_);
    const auto gaps = [](std::vector<Price>& out, Price& last, Price price) {
      if (last != kNone) out.push_back(price - last);
      last = price;
    };
    Price last = kNone;
    book.for_each_ask([&](const Level& level) { gaps(market.gaps[0], last, level.price); });
    last = kNone;
    book.for_each_bid([&](const Level& level) { gaps(market.gaps[1], last, -level.price); });
    return market;
  }

 private:
  static constexpr Price kNone = INT64_MIN;

  void add(const std::vector<Level>& levels, bool bid) {
    for (const Level& level : levels) {
      const Price price = bid ? -level.price : level.price;
      const auto place = std::lower_bound(prices_.begin(), prices_.end(), price);
      const bool known = place != prices_.end() && *place == price;
      Kind kind = known ? Kind::Change : Kind::Add;
      if (level.quantity == 0) kind = known ? Kind::Delete : Kind::DeleteMissing;
      events_.push_back({bid, kind, static_cast<std::size_t>(place - prices_.begin())});
    }
  }

  std::size_t messages_ = 0;
  std::vector<Price> prices_;  // best first; bids negated
  std::vector<Event> events_;
};

inline bool learn(const Recording& recording, Market& out) {
  MapBook book;
  MarketCollector collector;
  if (replay(recording, book, collector).status != ReplayStatus::Finished) return false;
  out = collector.finish(book);
  return !out.events.empty() && !out.gaps[0].empty() && !out.gaps[1].empty();
}

// A made-up side: twice as many prices as levels, every second one in use. The free prices
// are where adds go. Adds and deletes are about equal, so the side keeps its size.
struct Side {
  std::vector<Price> prices;  // best first
  std::vector<bool> used;
  std::size_t count = 0;  // how many are used

  // The nearest price to the place `better` levels down that is used, or free.
  std::size_t nearest(std::size_t better, bool want_used) const {
    const std::size_t middle = std::min(better * 2, prices.size() - 1);
    for (std::size_t away = 0; away < prices.size(); ++away) {
      if (middle >= away && used[middle - away] == want_used) return middle - away;
      const std::size_t up = middle + away;
      if (up < prices.size() && used[up] == want_used) return up;
    }
    return prices.size();  // none
  }
};

struct SyntheticBook {
  DepthSnapshot snapshot;
  std::array<Side, 2> sides;  // asks, bids
};

// Gaps past the end of the recorded book are drawn from its last 1000 gaps. A recorded gap
// is split over two prices, so the spacing of the levels stays as recorded where it can.
inline SyntheticBook make_book(const Market& market, std::size_t levels, std::mt19937_64& random) {
  SyntheticBook book;
  constexpr Price kMiddle = Price{1} << 40;  // far from 0, so bids can go deep
  for (std::size_t s = 0; s < 2; ++s) {
    const auto& gaps = market.gaps[s];
    const std::size_t tail = std::min<std::size_t>(gaps.size(), 1000);
    Side& side = book.sides[s];
    Price distance = 1;
    for (std::size_t i = 0; i < levels; ++i) {
      const std::size_t from = i < gaps.size() ? i : gaps.size() - 1 - random() % tail;
      const Price half = std::max<Price>(gaps[from] / 2, 1);
      for (const Price step : {half, std::max<Price>(gaps[from] - half, 1)}) {
        side.prices.push_back(s == 0 ? kMiddle + distance : kMiddle - distance);
        side.used.push_back(side.prices.size() % 2 == 1);
        if (side.used.back()) {
          ++side.count;
          auto& out = s == 0 ? book.snapshot.asks : book.snapshot.bids;
          out.push_back({side.prices.back(), 1'000'000});
        }
        distance += step;
      }
    }
  }
  return book;
}

// Draws changes from the recording at random, keeping only positions inside the book.
inline std::vector<DepthUpdate> make_updates(const Market& market, SyntheticBook& book,
                                             std::size_t levels, std::size_t changes,
                                             std::mt19937_64& random) {
  std::vector<DepthUpdate> updates;
  std::size_t made = 0;
  std::size_t size = market.message_size;
  while (made < changes) {
    const Event& event = market.events[random() % market.events.size()];
    if (event.better >= levels) continue;
    if (size >= market.message_size) {
      updates.emplace_back();
      size = 0;
    }
    Side& side = book.sides[event.bid ? 1 : 0];
    // Independent draws would let the size drift, so near the limit an add becomes a delete
    // and the other way round.
    Kind kind = event.kind;
    const std::size_t spare = levels / 50 + 1;
    if (kind == Kind::Add && side.count >= levels + spare) kind = Kind::Delete;
    if (kind == Kind::Delete && side.count + spare <= levels) kind = Kind::Add;
    const bool want_used = kind == Kind::Change || kind == Kind::Delete;
    const std::size_t place = side.nearest(event.better, want_used);
    if (place == side.prices.size()) continue;
    Level level{side.prices[place], 0};
    if (kind == Kind::Add || kind == Kind::Change) {
      level.quantity = static_cast<Quantity>(random() % 1'000'000 + 1);
    }
    if (kind == Kind::Add) {
      side.used[place] = true;
      ++side.count;
    }
    if (kind == Kind::Delete) {
      side.used[place] = false;
      --side.count;
    }
    (event.bid ? updates.back().bids : updates.back().asks).push_back(level);
    ++size;
    ++made;
  }
  return updates;
}

}  // namespace orderbook::bench
