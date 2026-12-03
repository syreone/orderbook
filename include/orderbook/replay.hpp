#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <vector>

#include "orderbook/book.hpp"
#include "orderbook/recording.hpp"
#include "orderbook/sequencer.hpp"

namespace orderbook {

enum class ReplayStatus : std::uint8_t { Finished, SnapshotRejected, Gap, InvalidIds };

struct ReplayResult {
  ReplayStatus status = ReplayStatus::Finished;
  std::size_t line = 0;  // the update that stopped the replay, counted from 1
  std::size_t applied = 0;
  std::size_t skipped = 0;
};

// Does nothing. Other observers replace the parts they need.
struct NoObserver {
  template <Book B>
  void before(const B&, const DepthUpdate&) {}
  template <Book B>
  void after(const B&, const DepthUpdate&) {}
};

// Applies an already decoded recording to `book`. It stops at the first problem
// instead of resyncing: a recording has no second chance to fetch a snapshot.
template <Book B, class Observer>
ReplayResult replay(const Recording& recording, B& book, Observer& observer) {
  ReplayResult result;
  Sequencer sequencer;
  if (recording.updates.empty() || !sequencer.first_event(recording.updates.front()) ||
      sequencer.on_snapshot(recording.snapshot) != SnapshotDecision::Use) {
    result.status = ReplayStatus::SnapshotRejected;
    return result;
  }
  book.apply(recording.snapshot);

  for (std::size_t i = 0; i < recording.updates.size(); ++i) {
    const DepthUpdate& update = recording.updates[i];
    switch (sequencer.on_update(update)) {
      case UpdateDecision::Apply:
        observer.before(book, update);
        book.apply(update);
        observer.after(book, update);
        ++result.applied;
        break;
      case UpdateDecision::SkipStale:
        ++result.skipped;
        break;
      case UpdateDecision::ResyncNeeded:
        result.status = ReplayStatus::Gap;
        result.line = i + 1;
        return result;
      case UpdateDecision::InvalidIds:
      case UpdateDecision::NotReady:  // not possible: the snapshot was accepted above
        result.status = ReplayStatus::InvalidIds;
        result.line = i + 1;
        return result;
    }
  }
  return result;
}

template <Book B>
ReplayResult replay(const Recording& recording, B& book) {
  NoObserver observer;
  return replay(recording, book, observer);
}

// tools/record.py asks for this many levels. A side with fewer is the whole side.
inline constexpr std::size_t kSnapshotLevels = 5000;

// Whether the book agrees with a later snapshot that has the same update id. Only prices
// that both snapshots cover are compared. Further out, the book can miss levels:
// "you won't learn the quantities for the levels outside of the initial snapshot unless
// they change."
template <Book B>
bool matches_snapshot(const B& book, const DepthSnapshot& initial, const DepthSnapshot& later) {
  // `sign` is 1 for asks and -1 for bids, so that a bigger number is always further out.
  const auto same = [](const std::vector<Level>& ours, const std::vector<Level>& start,
                       const std::vector<Level>& theirs, Price sign) {
    const auto covered = [&](const Level& level) {
      for (const auto* side : {&start, &theirs}) {
        if (side->size() >= kSnapshotLevels && sign * level.price > sign * side->back().price) {
          return false;
        }
      }
      return true;
    };
    std::vector<Level> left;
    std::vector<Level> right;
    std::copy_if(ours.begin(), ours.end(), std::back_inserter(left), covered);
    std::copy_if(theirs.begin(), theirs.end(), std::back_inserter(right), covered);
    return left == right;
  };
  std::vector<Level> bids;
  std::vector<Level> asks;
  book.for_each_bid([&](const Level& level) { bids.push_back(level); });
  book.for_each_ask([&](const Level& level) { asks.push_back(level); });
  return same(bids, initial.bids, later.bids, -1) && same(asks, initial.asks, later.asks, 1);
}

}  // namespace orderbook
