#pragma once

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <vector>

#include "orderbook/book.hpp"
#include "orderbook/vector_side.hpp"

namespace orderbook {

// One side of the ladder. The window is an array with one slot per key, for the 2^WindowBits
// keys from base_ on. Levels outside the window live in the fallback, a sorted vector.
//
// After every message, the best level is inside the window. So every fallback level is worse
// than every window level, and the best price is found without looking at the fallback.
template <class Keys, int WindowBits>
class LadderSide {
  static_assert(WindowBits >= 6 && WindowBits <= 24);

 public:
  static constexpr std::size_t kSize = std::size_t{1} << WindowBits;

  LadderSide() : quantities_(kSize), bitmap_(kWords), summary_(kSummaryWords) {}

  void load(const std::vector<Level>& levels) {
    clear_window();
    // Put everything in the fallback. Moving the window then takes out what belongs in it.
    fallback_.assign<Keys>(levels);
    if (!fallback_.empty()) move_window(window_for(fallback_.best().key));
  }

  void update(const std::vector<Level>& levels) {
    for (const Level& level : levels) {
      const Price key = Keys::key(level.price);
      if (in_window(key)) {
        set_in_window(key, level.quantity);
      } else {
        fallback_.set(key, level.quantity);
      }
    }
    // Once per message and not per level: inside one message the best price can jump away
    // and come back.
    recentre_if_needed();
  }

  std::optional<Level> best() const {
    if (count_ == 0) return std::nullopt;
    return Level{Keys::price(best_), quantities_[slot(best_)]};
  }

  std::size_t size() const { return count_ + fallback_.size(); }

  template <class F>
  void for_each(F visit) const {
    Price key = best_;
    for (std::size_t seen = 0; seen < count_; ++seen) {
      if (seen > 0) key = next_key(key + 1);
      visit(Level{Keys::price(key), quantities_[slot(key)]});
    }
    fallback_.for_each(
        [&](Price far, Quantity quantity) { visit(Level{Keys::price(far), quantity}); });
  }

  // For reports and tests.
  bool price_in_window(Price price) const { return in_window(Keys::key(price)); }
  std::size_t fallback_size() const { return fallback_.size(); }
  std::size_t recentres() const { return recentres_; }

 private:
  static constexpr std::size_t kMask = kSize - 1;
  static constexpr std::size_t kWords = kSize / 64;
  static constexpr std::size_t kSummaryWords = (kWords + 63) / 64;
  static constexpr Price kLastStart =
      std::numeric_limits<Price>::max() - static_cast<Price>(kSize) + 1;

  // The array is a ring: a key has the same slot wherever the window is, so moving the
  // window never moves the levels that stay inside it.
  static std::size_t slot(Price key) { return static_cast<std::size_t>(key) & kMask; }

  // Keys below base_ wrap around to huge unsigned numbers, so one comparison checks both ends.
  std::size_t offset(Price key) const {
    return static_cast<std::size_t>(key) - static_cast<std::size_t>(base_);
  }
  bool in_window(Price key) const { return offset(key) < kSize; }

  void set_in_window(Price key, Quantity quantity) {
    const std::size_t at = slot(key);
    const Quantity old = quantities_[at];
    quantities_[at] = quantity;
    if (quantity != 0 && old == 0) {
      bitmap_[at / 64] |= bit(at);
      summary_[at / 64 / 64] |= bit(at / 64);
      ++count_;
      if (count_ == 1 || key < best_) best_ = key;
    } else if (quantity == 0 && old != 0) {
      bitmap_[at / 64] &= ~bit(at);
      if (bitmap_[at / 64] == 0) summary_[at / 64 / 64] &= ~bit(at / 64);
      --count_;
      if (key == best_ && count_ > 0) best_ = next_key(key + 1);
    }
  }

  static std::uint64_t bit(std::size_t index) { return std::uint64_t{1} << (index % 64); }
  // All bits from `index` upwards in its word.
  static std::uint64_t from_bit(std::size_t index) { return ~std::uint64_t{0} << (index % 64); }

  // The best key in the window that is not better than `key`. It goes around the ring, so
  // the window must not be empty. If every key is better, it returns the best one instead.
  Price next_key(Price key) const {
    const std::size_t found = next_slot(slot(key));
    return base_ + static_cast<Price>((found - slot(base_)) & kMask);
  }

  std::size_t next_slot(std::size_t start) const {
    const std::size_t word = start / 64;
    const std::uint64_t here = bitmap_[word] & from_bit(start);
    if (here != 0) return word * 64 + static_cast<std::size_t>(std::countr_zero(here));
    const std::size_t next = next_word((word + 1) % kWords);
    return next * 64 + static_cast<std::size_t>(std::countr_zero(bitmap_[next]));
  }

  // The summary has one bit per bitmap word, so empty stretches are skipped 4096 slots at a time.
  std::size_t next_word(std::size_t start) const {
    std::size_t word = start / 64;
    std::uint64_t here = summary_[word] & from_bit(start);
    while (here == 0) {
      word = (word + 1) % kSummaryWords;
      here = summary_[word];
    }
    return word * 64 + static_cast<std::size_t>(std::countr_zero(here));
  }

  // Where the window should start: the best key a quarter of the way in, because most
  // updates are worse than the best. Clamped so that no key in the window can overflow.
  static Price window_for(Price best) {
    return std::clamp(best - static_cast<Price>(kSize / 4), Price{0}, kLastStart);
  }

  void recentre_if_needed() {
    if (count_ == 0 && fallback_.empty()) return;
    Price best = best_;
    if (count_ == 0 || (!fallback_.empty() && fallback_.best().key < best)) {
      best = fallback_.best().key;
    }
    // Between 1/8 and 1/2 of the window is close enough. The wide band keeps a price that
    // moves back and forth from moving the window every time.
    const std::size_t place = offset(best);
    if (place >= kSize / 8 && place < kSize / 2) return;
    const Price start = window_for(best);
    if (start == base_) return;  // already clamped at one end
    move_window(start);
    ++recentres_;
  }

  // Moves the window so that it starts at `start` and contains the best level.
  void move_window(Price start) {
    const Price last = start + static_cast<Price>(kMask);
    const Price old_last = base_ + static_cast<Price>(kMask);
    // Only the far end can lose levels: none is better than the best, and the best stays in.
    if (old_last > last) evict(std::max(base_, last + 1), old_last);

    base_ = start;
    fallback_.take(start, last,
                   [this](Price key, Quantity quantity) { set_in_window(key, quantity); });
  }

  // Moves the window's levels with first <= key <= last to the fallback.
  void evict(Price first, Price last) {
    moving_.clear();
    Price key = first;
    while (count_ > 0) {
      key = next_key(key);
      if (key < first || key > last) break;  // below `first` means it went around the ring
      moving_.push_back({key, quantities_[slot(key)]});
      set_in_window(key, 0);
      if (key == last) break;
      ++key;
    }
    std::reverse(moving_.begin(), moving_.end());  // the fallback wants the worst first
    fallback_.insert_block(moving_);
  }

  void clear_window() {
    while (count_ > 0) set_in_window(best_, 0);
  }

  std::vector<Quantity> quantities_;    // 0 means there is no level
  std::vector<std::uint64_t> bitmap_;   // one bit per slot: is there a level?
  std::vector<std::uint64_t> summary_;  // one bit per bitmap word: is any bit set?
  Price base_ = 0;                      // the first key of the window
  Price best_ = 0;                      // the best key in the window, if count_ > 0
  std::size_t count_ = 0;               // levels in the window
  std::size_t recentres_ = 0;
  VectorSide fallback_;
  std::vector<KeyLevel> moving_;  // kept between recentres, so its memory is used again
};

// WindowBits 18 is 262,144 ticks per side. See docs/decisions.md, decision 17.
template <int WindowBits = 18>
class LadderBook {
 public:
  // A snapshot is the whole known book, so the old levels are dropped.
  void apply(const DepthSnapshot& snapshot) {
    bids_.load(snapshot.bids);
    asks_.load(snapshot.asks);
  }

  void apply(const DepthUpdate& update) {
    bids_.update(update.bids);
    asks_.update(update.asks);
  }

  std::optional<Level> best_bid() const { return bids_.best(); }
  std::optional<Level> best_ask() const { return asks_.best(); }

  std::size_t bid_count() const { return bids_.size(); }
  std::size_t ask_count() const { return asks_.size(); }

  template <class F>
  void for_each_bid(F visit) const {
    bids_.for_each(visit);
  }

  template <class F>
  void for_each_ask(F visit) const {
    asks_.for_each(visit);
  }

  // For reports and tests.
  const auto& bid_side() const { return bids_; }
  const auto& ask_side() const { return asks_; }

 private:
  LadderSide<BidKey, WindowBits> bids_;
  LadderSide<AskKey, WindowBits> asks_;
};

static_assert(Book<LadderBook<>>);

}  // namespace orderbook
