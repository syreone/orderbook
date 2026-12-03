#include <gtest/gtest.h>

#include <cstdint>
#include <optional>
#include <random>
#include <utility>
#include <vector>

#include "book_levels.hpp"
#include "orderbook/ladder_book.hpp"
#include "reference_book.hpp"

namespace orderbook::test {
namespace {

// A window of 64 ticks: the best price starts at a quarter (16) and may move between 8 and 32.
using SmallLadder = LadderBook<6>;

// A book and a reference that always get the same messages.
class LadderTest : public ::testing::Test {
 protected:
  void snapshot(const Levels& bid_levels, const Levels& ask_levels) {
    book.apply(DepthSnapshot{std::nullopt, bid_levels, ask_levels});
    bids.clear();
    asks.clear();
    set_all(bid_levels, ask_levels);
  }

  void update(const Levels& bid_levels, const Levels& ask_levels) {
    book.apply(DepthUpdate{std::nullopt, std::nullopt, "X", bid_levels, ask_levels});
    set_all(bid_levels, ask_levels);
  }

  void expect_same() const {
    const Levels expected_bids = to_levels(bids.highest_first());
    const Levels expected_asks = to_levels(asks.lowest_first());
    ASSERT_EQ(bids_of(book), expected_bids);
    ASSERT_EQ(asks_of(book), expected_asks);
    ASSERT_EQ(book.bid_count(), expected_bids.size());
    ASSERT_EQ(book.ask_count(), expected_asks.size());
    ASSERT_EQ(book.best_bid(),
              expected_bids.empty() ? std::nullopt : std::optional(expected_bids.front()));
    ASSERT_EQ(book.best_ask(),
              expected_asks.empty() ? std::nullopt : std::optional(expected_asks.front()));
  }

  std::size_t bid_recentres() const { return book.bid_side().recentres(); }
  std::size_t ask_recentres() const { return book.ask_side().recentres(); }

  SmallLadder book;

 private:
  void set_all(const Levels& bid_levels, const Levels& ask_levels) {
    for (const Level& level : bid_levels) bids.set(level.price, level.quantity);
    for (const Level& level : ask_levels) asks.set(level.price, level.quantity);
  }

  static Levels to_levels(const std::vector<ReferenceSide::Entry>& entries) {
    Levels out;
    for (const auto& [price, quantity] : entries) out.push_back({price, quantity});
    return out;
  }

  ReferenceSide bids;
  ReferenceSide asks;
};

// The market walks up by 2000 ticks and back down, about 30 windows each way. Levels behind
// the market are deleted only sometimes, so many leave the window and come back later.
TEST_F(LadderTest, FollowsADriftUpAndDown) {
  std::mt19937_64 rng(7);
  const auto below = [&rng](std::uint64_t limit) { return static_cast<Price>(rng() % limit); };
  constexpr Price kStart = 10'000;
  snapshot({{kStart - 1, 1}}, {{kStart + 1, 1}});

  Price mid = kStart;
  for (int step = 0; step < 4000; ++step) {
    SCOPED_TRACE(::testing::Message() << "step " << step);
    const Price moved = step < 2000 ? 1 : -1;
    Levels bid_levels;
    Levels ask_levels;
    // A market that moves up consumes the asks it reaches, and the same for bids.
    if (moved > 0) ask_levels.push_back({mid + 1, 0});
    if (moved < 0) bid_levels.push_back({mid - 1, 0});
    mid += moved;
    for (int i = 0; i < 3; ++i) {
      bid_levels.push_back({mid - 1 - below(150), below(4)});
      ask_levels.push_back({mid + 1 + below(150), below(4)});
    }
    update(bid_levels, ask_levels);
    ASSERT_NO_FATAL_FAILURE(expect_same());
  }
  EXPECT_GE(bid_recentres(), 5U);
  EXPECT_GE(ask_recentres(), 5U);
}

TEST_F(LadderTest, DoesNotMoveWhileTheBestStaysNear) {
  snapshot({{1000, 1}, {990, 1}}, {{1100, 1}, {1110, 1}});
  for (int i = 0; i < 50; ++i) {
    update({{1008, i % 2}, {1000, 5}}, {{1092, i % 2}, {1100, 5}});
    ASSERT_NO_FATAL_FAILURE(expect_same());
  }
  EXPECT_EQ(bid_recentres(), 0U);
  EXPECT_EQ(ask_recentres(), 0U);
}

TEST_F(LadderTest, MovesExactlyAtTheEdgesOfTheBand) {
  // The best ask 1000 is at place 16, so the window starts at 984 and the band is 992 to 1015.
  snapshot({}, {{1000, 1}, {1015, 1}, {1016, 1}});
  update({}, {{992, 1}});
  EXPECT_EQ(ask_recentres(), 0U);
  update({}, {{992, 0}, {1000, 0}});  // best 1015, the last place in the band
  EXPECT_EQ(ask_recentres(), 0U);
  update({}, {{1015, 0}});  // best 1016, one too far
  EXPECT_EQ(ask_recentres(), 1U);
  update({}, {{1007, 1}});  // best 1007, now at place 7, one too near
  EXPECT_EQ(ask_recentres(), 2U);
  expect_same();
}

TEST_F(LadderTest, JumpsFurtherThanAWindow) {
  snapshot({{5000, 1}, {4999, 2}}, {{5001, 3}, {5002, 4}});
  update({{5000, 0}, {4999, 0}, {100, 5}}, {{5001, 0}, {5002, 0}, {90'000, 6}});
  expect_same();
  update({{70'000, 7}}, {{70'001, 8}});
  expect_same();
  EXPECT_EQ(bid_recentres(), 2U);
  EXPECT_EQ(ask_recentres(), 2U);
}

TEST_F(LadderTest, SideIsEmptiedAndFilledAgain) {
  snapshot({{1000, 1}, {500, 1}}, {{1001, 1}, {1500, 1}});
  update({{1000, 0}, {500, 0}}, {{1001, 0}, {1500, 0}});
  expect_same();
  update({{3000, 2}}, {{3001, 3}});
  expect_same();
  snapshot({}, {});
  expect_same();
  update({{10, 2}}, {{11, 3}});
  expect_same();
}

TEST_F(LadderTest, TakesTheBestFromTheFallbackWhenTheWindowIsEmpty) {
  snapshot({{1000, 1}, {500, 2}, {400, 3}}, {{2000, 1}, {2500, 2}, {2600, 3}});
  EXPECT_EQ(book.bid_side().fallback_size(), 2U);
  EXPECT_EQ(book.ask_side().fallback_size(), 2U);
  update({{1000, 0}}, {{2000, 0}});
  expect_same();
  EXPECT_EQ(book.best_bid(), (Level{500, 2}));
  EXPECT_EQ(book.best_ask(), (Level{2500, 2}));
}

TEST_F(LadderTest, LevelKeepsItsQuantityWhenItLeavesAndReturns) {
  snapshot({{1000, 77}}, {{1000, 88}});
  update({{1500, 1}}, {{500, 1}});  // the old levels are now far from the best
  EXPECT_EQ(book.bid_side().fallback_size(), 1U);
  EXPECT_EQ(book.ask_side().fallback_size(), 1U);
  update({{1500, 0}}, {{500, 0}});
  EXPECT_EQ(book.bid_side().fallback_size(), 0U);
  EXPECT_EQ(book.best_bid(), (Level{1000, 77}));
  EXPECT_EQ(book.best_ask(), (Level{1000, 88}));
}

TEST_F(LadderTest, ChangesAndDeletesInTheFallback) {
  snapshot({{1000, 1}, {500, 2}, {400, 3}}, {});
  update({{500, 9}, {400, 0}, {300, 4}, {200, 0}}, {});
  expect_same();
  EXPECT_EQ(bid_recentres(), 0U);
}

TEST_F(LadderTest, PricesAtBothEnds) {
  snapshot({{0, 1}, {INT64_MAX, 2}}, {{0, 3}, {INT64_MAX, 4}});
  expect_same();
  update({{INT64_MAX, 0}, {1, 5}}, {{0, 0}, {INT64_MAX - 1, 6}});
  expect_same();
  update({{INT64_MAX - 1, 5}}, {{1, 6}});
  expect_same();
  update({{0, 0}, {1, 0}, {INT64_MAX - 1, 0}}, {{1, 0}, {INT64_MAX, 0}, {INT64_MAX - 1, 0}});
  expect_same();
}

TEST_F(LadderTest, CountsWhatIsInTheWindow) {
  snapshot({{1000, 1}}, {{1000, 1}});
  // Asks: 984 to 1047. Bids are the mirror image: 953 to 1016.
  EXPECT_FALSE(book.ask_side().price_in_window(983));
  EXPECT_TRUE(book.ask_side().price_in_window(984));
  EXPECT_TRUE(book.ask_side().price_in_window(1047));
  EXPECT_FALSE(book.ask_side().price_in_window(1048));
  EXPECT_FALSE(book.bid_side().price_in_window(952));
  EXPECT_TRUE(book.bid_side().price_in_window(953));
  EXPECT_TRUE(book.bid_side().price_in_window(1016));
  EXPECT_FALSE(book.bid_side().price_in_window(1017));
}

}  // namespace
}  // namespace orderbook::test
