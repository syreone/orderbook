#include "orderbook/sequencer.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <limits>

namespace orderbook::test {
namespace {

using enum UpdateDecision;

DepthUpdate update(std::uint64_t first, std::uint64_t last) {
  DepthUpdate out;
  out.first_update_id = first;
  out.final_update_id = last;
  return out;
}

DepthSnapshot snapshot(std::uint64_t id) {
  DepthSnapshot out;
  out.last_update_id = id;
  return out;
}

// First update starts at 95, snapshot is at 100.
Sequencer synced() {
  Sequencer sequencer;
  EXPECT_TRUE(sequencer.first_event(update(95, 97)));
  EXPECT_EQ(sequencer.on_snapshot(snapshot(100)), SnapshotDecision::Use);
  return sequencer;
}

TEST(Sequencer, SnapshotNeedsAFirstEvent) {
  Sequencer sequencer;
  EXPECT_EQ(sequencer.on_snapshot(snapshot(100)), SnapshotDecision::NotReady);
  EXPECT_FALSE(sequencer.book_id());
}

TEST(Sequencer, SnapshotNeedsAnId) {
  Sequencer sequencer;
  ASSERT_TRUE(sequencer.first_event(update(95, 97)));
  EXPECT_EQ(sequencer.on_snapshot(DepthSnapshot{}), SnapshotDecision::MissingId);
}

TEST(Sequencer, SnapshotOlderThanTheFirstEventIsTooOld) {
  Sequencer sequencer;
  ASSERT_TRUE(sequencer.first_event(update(95, 97)));
  EXPECT_EQ(sequencer.on_snapshot(snapshot(94)), SnapshotDecision::TooOld);
  EXPECT_FALSE(sequencer.book_id());
  // The rule is strictly less, so an equal id is new enough.
  EXPECT_EQ(sequencer.on_snapshot(snapshot(95)), SnapshotDecision::Use);
  EXPECT_EQ(sequencer.book_id(), 95U);
}

TEST(Sequencer, OnlyTheFirstEventIsNoted) {
  Sequencer sequencer;
  ASSERT_TRUE(sequencer.first_event(update(95, 97)));
  ASSERT_TRUE(sequencer.first_event(update(98, 99)));
  EXPECT_EQ(sequencer.on_snapshot(snapshot(96)), SnapshotDecision::Use);
}

TEST(Sequencer, UpdateBeforeTheSnapshotIsNotReady) {
  Sequencer sequencer;
  ASSERT_TRUE(sequencer.first_event(update(95, 97)));
  EXPECT_EQ(sequencer.on_update(update(95, 97)), NotReady);
}

TEST(Sequencer, SkipsUpdatesTheSnapshotIncludes) {
  Sequencer sequencer = synced();
  EXPECT_EQ(sequencer.on_update(update(95, 97)), SkipStale);
  EXPECT_EQ(sequencer.on_update(update(98, 100)), SkipStale);  // u equals lastUpdateId
  EXPECT_EQ(sequencer.book_id(), 100U);
}

TEST(Sequencer, FirstUpdateMayContainTheSnapshotId) {
  Sequencer sequencer = synced();
  EXPECT_EQ(sequencer.on_update(update(99, 102)), Apply);
  EXPECT_EQ(sequencer.book_id(), 102U);
}

// The edge case: one update ends exactly on the snapshot id, so the next one starts
// one after it.
TEST(Sequencer, FirstUpdateMayStartRightAfterTheSnapshotId) {
  Sequencer sequencer = synced();
  EXPECT_EQ(sequencer.on_update(update(98, 100)), SkipStale);
  EXPECT_EQ(sequencer.on_update(update(101, 103)), Apply);
  EXPECT_EQ(sequencer.book_id(), 103U);
}

TEST(Sequencer, GapRightAfterTheSnapshot) {
  Sequencer sequencer = synced();
  EXPECT_EQ(sequencer.on_update(update(102, 103)), ResyncNeeded);
  EXPECT_EQ(sequencer.book_id(), 100U);
}

TEST(Sequencer, GapLater) {
  Sequencer sequencer = synced();
  EXPECT_EQ(sequencer.on_update(update(101, 105)), Apply);
  EXPECT_EQ(sequencer.on_update(update(106, 106)), Apply);
  EXPECT_EQ(sequencer.on_update(update(108, 109)), ResyncNeeded);
  EXPECT_EQ(sequencer.book_id(), 106U);
}

TEST(Sequencer, OldUpdateLaterIsSkipped) {
  Sequencer sequencer = synced();
  EXPECT_EQ(sequencer.on_update(update(101, 105)), Apply);
  EXPECT_EQ(sequencer.on_update(update(101, 104)), SkipStale);
  EXPECT_EQ(sequencer.book_id(), 105U);
}

// The update procedure ignores only u < book id, so an equal one is applied. Levels are
// new totals, so applying an update twice changes nothing.
TEST(Sequencer, RepeatedUpdateLaterIsApplied) {
  Sequencer sequencer = synced();
  EXPECT_EQ(sequencer.on_update(update(101, 105)), Apply);
  EXPECT_EQ(sequencer.on_update(update(101, 105)), Apply);
  EXPECT_EQ(sequencer.book_id(), 105U);
}

TEST(Sequencer, OverlappingUpdateLaterIsApplied) {
  Sequencer sequencer = synced();
  EXPECT_EQ(sequencer.on_update(update(101, 105)), Apply);
  EXPECT_EQ(sequencer.on_update(update(104, 107)), Apply);
  EXPECT_EQ(sequencer.book_id(), 107U);
}

TEST(Sequencer, RejectsInvalidIds) {
  DepthUpdate no_first = update(101, 102);
  no_first.first_update_id.reset();
  DepthUpdate no_last = update(101, 102);
  no_last.final_update_id.reset();

  for (const DepthUpdate& bad : {no_first, no_last, update(102, 101)}) {
    Sequencer sequencer = synced();
    EXPECT_EQ(sequencer.on_update(bad), InvalidIds);
    EXPECT_EQ(sequencer.book_id(), 100U);
    EXPECT_FALSE(Sequencer{}.first_event(bad));
  }
}

TEST(Sequencer, LargestIdDoesNotWrapAround) {
  constexpr auto kMax = std::numeric_limits<std::uint64_t>::max();
  Sequencer sequencer;
  ASSERT_TRUE(sequencer.first_event(update(1, 1)));
  ASSERT_EQ(sequencer.on_snapshot(snapshot(kMax)), SnapshotDecision::Use);
  EXPECT_EQ(sequencer.on_update(update(kMax, kMax)), SkipStale);
}

TEST(Sequencer, ResetStartsAgain) {
  Sequencer sequencer = synced();
  EXPECT_EQ(sequencer.on_update(update(105, 106)), ResyncNeeded);
  sequencer.reset();
  EXPECT_FALSE(sequencer.book_id());
  EXPECT_EQ(sequencer.on_update(update(105, 106)), NotReady);
  EXPECT_EQ(sequencer.on_snapshot(snapshot(110)), SnapshotDecision::NotReady);
  ASSERT_TRUE(sequencer.first_event(update(105, 106)));
  EXPECT_EQ(sequencer.on_snapshot(snapshot(110)), SnapshotDecision::Use);
  EXPECT_EQ(sequencer.on_update(update(109, 112)), Apply);
}

}  // namespace
}  // namespace orderbook::test
