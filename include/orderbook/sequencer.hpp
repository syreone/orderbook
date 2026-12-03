#pragma once

#include <cstdint>
#include <optional>

#include "orderbook/messages.hpp"

namespace orderbook {

enum class SnapshotDecision : std::uint8_t {
  Use,        // load it into the book
  TooOld,     // fetch a newer one
  NotReady,   // no update seen yet, so the snapshot can't be judged
  MissingId,  // no lastUpdateId, so it can't be lined up with the updates
};

enum class UpdateDecision : std::uint8_t {
  Apply,         // apply it to the book
  SkipStale,     // the book already includes it
  ResyncNeeded,  // updates were missed: throw the book away and start again
  NotReady,      // no snapshot yet: the caller keeps the update for later
  InvalidIds,    // U or u is missing, or U is greater than u
};

// Decides what to do with each snapshot and update. It holds only update ids: no
// book, no buffer and no network, so replay and the live client can both use it.
//
// Binance web-socket-streams.md, "How to manage a local order book correctly".
// Order of calls: first_event, then on_snapshot until it says Use, then on_update for
// the buffered updates and every later one. After ResyncNeeded, call reset and repeat.
class Sequencer {
 public:
  // Step 2: "Note the U of the first event you received." Later calls change nothing.
  // Returns false if the update's ids are invalid.
  bool first_event(const DepthUpdate& update) {
    const auto ids = ids_of(update);
    if (!ids) return false;
    if (!first_event_id_) first_event_id_ = ids->first;
    return true;
  }

  SnapshotDecision on_snapshot(const DepthSnapshot& snapshot) {
    if (!snapshot.last_update_id) return SnapshotDecision::MissingId;
    if (!first_event_id_) return SnapshotDecision::NotReady;
    // Step 4: "If the lastUpdateId from the snapshot is strictly less than the U from
    // step 2, go back to step 3."
    if (*snapshot.last_update_id < *first_event_id_) return SnapshotDecision::TooOld;
    // Step 6: "Set your local order book to the snapshot. Its update ID is lastUpdateId."
    book_id_ = snapshot.last_update_id;
    waiting_for_first_ = true;
    return SnapshotDecision::Use;
  }

  UpdateDecision on_update(const DepthUpdate& update) {
    const auto ids = ids_of(update);
    if (!ids) return UpdateDecision::InvalidIds;
    if (!book_id_) return UpdateDecision::NotReady;
    const auto [first, last] = *ids;

    // Step 5: "discard any event where u is <= lastUpdateId of the snapshot."
    // Update procedure, step 1: "If the event last update ID (u) is less than the update
    // ID of your local order book, ignore the event." The two differ when u is equal:
    // <= holds only until the first update is applied, < afterwards.
    if (last < *book_id_ || (waiting_for_first_ && last == *book_id_)) {
      return UpdateDecision::SkipStale;
    }
    // "If the event first update ID (U) is greater than the update ID of your local order
    // book + 1, you have missed some events."
    //
    // Step 5 also says that the first event left "should now have lastUpdateId within its
    // [U;u] range". If an update ended exactly on lastUpdateId, it was discarded and the
    // next one starts at lastUpdateId + 1, just outside that range. Nothing was missed,
    // so this rule, which allows it, decides.
    //
    // Written as a subtraction because book_id_ + 1 could overflow.
    if (first > *book_id_ && first - *book_id_ > 1) return UpdateDecision::ResyncNeeded;

    // "Set the order book update ID to the last update ID (u) in the processed event."
    book_id_ = last;
    waiting_for_first_ = false;
    return UpdateDecision::Apply;
  }

  // "Discard your local order book and restart the process from the beginning."
  void reset() { *this = Sequencer{}; }

  // The update id of the book, once there is a snapshot.
  std::optional<std::uint64_t> book_id() const { return book_id_; }

 private:
  struct Ids {
    std::uint64_t first;  // U
    std::uint64_t last;   // u
  };

  // Nothing if U or u is missing, or if U is greater than u.
  static std::optional<Ids> ids_of(const DepthUpdate& update) {
    if (!update.first_update_id || !update.final_update_id) return std::nullopt;
    if (*update.first_update_id > *update.final_update_id) return std::nullopt;
    return Ids{*update.first_update_id, *update.final_update_id};
  }

  std::optional<std::uint64_t> first_event_id_;
  std::optional<std::uint64_t> book_id_;
  bool waiting_for_first_ = false;
};

}  // namespace orderbook
