#include <gtest/gtest.h>

#include <cstdint>
#include <optional>
#include <utility>

#include "book_levels.hpp"
#include "orderbook/map_book.hpp"

namespace orderbook::test {
namespace {

// Typed tests: every book added to this list has to pass all of them.
using Books = ::testing::Types<MapBook>;

template <class B>
class BookTest : public ::testing::Test {
 protected:
  // Checks the whole state: levels in order, counts, and both best prices.
  void expect_book(const Levels& bids, const Levels& asks) const {
    EXPECT_EQ(bids_of(book), bids);
    EXPECT_EQ(asks_of(book), asks);
    EXPECT_EQ(book.bid_count(), bids.size());
    EXPECT_EQ(book.ask_count(), asks.size());
    EXPECT_EQ(book.best_bid(), bids.empty() ? std::nullopt : std::optional(bids.front()));
    EXPECT_EQ(book.best_ask(), asks.empty() ? std::nullopt : std::optional(asks.front()));
  }

  void snapshot(Levels bids, Levels asks) {
    book.apply(DepthSnapshot{std::nullopt, std::move(bids), std::move(asks)});
  }

  void update(Levels bids, Levels asks) {
    book.apply(DepthUpdate{std::nullopt, std::nullopt, "X", std::move(bids), std::move(asks)});
  }

  B book;
};

TYPED_TEST_SUITE(BookTest, Books);

TYPED_TEST(BookTest, StartsEmpty) { this->expect_book({}, {}); }

TYPED_TEST(BookTest, SnapshotIsOrderedFromTheBestPriceOutwards) {
  this->snapshot({{98, 1}, {100, 2}, {99, 3}}, {{103, 4}, {101, 5}, {102, 6}});
  this->expect_book({{100, 2}, {99, 3}, {98, 1}}, {{101, 5}, {102, 6}, {103, 4}});
}

TYPED_TEST(BookTest, SnapshotReplacesEverything) {
  this->snapshot({{100, 1}, {99, 1}}, {{101, 1}, {102, 1}});
  this->snapshot({{50, 2}}, {{60, 3}});
  this->expect_book({{50, 2}}, {{60, 3}});
  this->snapshot({}, {});
  this->expect_book({}, {});
}

TYPED_TEST(BookTest, SnapshotSkipsZeroQuantities) {
  this->snapshot({{100, 0}, {99, 1}}, {{101, 0}});
  this->expect_book({{99, 1}}, {});
}

TYPED_TEST(BookTest, InsertsWithoutASnapshot) {
  this->update({{100, 1}}, {{101, 2}});
  this->expect_book({{100, 1}}, {{101, 2}});
}

TYPED_TEST(BookTest, InsertsAtTheFrontMiddleAndBack) {
  this->snapshot({{100, 1}, {90, 1}}, {{110, 1}, {120, 1}});
  this->update({{105, 2}, {95, 3}, {80, 4}}, {{106, 5}, {115, 6}, {130, 7}});
  this->expect_book({{105, 2}, {100, 1}, {95, 3}, {90, 1}, {80, 4}},
                    {{106, 5}, {110, 1}, {115, 6}, {120, 1}, {130, 7}});
}

TYPED_TEST(BookTest, UpdateSetsTheQuantityInsteadOfAddingToIt) {
  this->snapshot({{100, 5}}, {{101, 6}});
  this->update({{100, 2}}, {{101, 9}});
  this->expect_book({{100, 2}}, {{101, 9}});
}

TYPED_TEST(BookTest, UpdateLeavesTheOtherSideAlone) {
  this->snapshot({{100, 1}}, {{101, 1}});
  this->update({{100, 2}}, {});
  this->expect_book({{100, 2}}, {{101, 1}});
  this->update({}, {{101, 3}});
  this->expect_book({{100, 2}}, {{101, 3}});
  this->update({}, {});
  this->expect_book({{100, 2}}, {{101, 3}});
}

TYPED_TEST(BookTest, SamePriceOnBothSidesIsTwoLevels) {
  // Crossed or touching prices are stored as sent.
  this->update({{100, 1}}, {{100, 2}});
  this->expect_book({{100, 1}}, {{100, 2}});
  this->update({{100, 0}}, {});
  this->expect_book({}, {{100, 2}});
}

TYPED_TEST(BookTest, ZeroQuantityRemovesTheLevel) {
  this->snapshot({{100, 1}, {99, 1}, {98, 1}}, {{101, 1}, {102, 1}, {103, 1}});
  this->update({{99, 0}}, {{102, 0}});
  this->expect_book({{100, 1}, {98, 1}}, {{101, 1}, {103, 1}});
}

TYPED_TEST(BookTest, RemovingAMissingLevelDoesNothing) {
  this->update({{100, 0}}, {{101, 0}});
  this->expect_book({}, {});
  this->snapshot({{100, 1}}, {{101, 1}});
  this->update({{99, 0}, {200, 0}}, {{102, 0}, {1, 0}});
  this->expect_book({{100, 1}}, {{101, 1}});
}

TYPED_TEST(BookTest, BestPriceMovesWhenTheBestLevelIsRemoved) {
  this->snapshot({{100, 1}, {95, 2}, {90, 3}}, {{101, 4}, {106, 5}, {111, 6}});
  this->update({{100, 0}}, {{101, 0}});
  this->expect_book({{95, 2}, {90, 3}}, {{106, 5}, {111, 6}});
  this->update({{95, 0}}, {{106, 0}});
  this->expect_book({{90, 3}}, {{111, 6}});
  this->update({{90, 0}}, {{111, 0}});
  this->expect_book({}, {});
}

TYPED_TEST(BookTest, BestPriceMovesWhenABetterLevelArrives) {
  this->snapshot({{100, 1}}, {{110, 1}});
  this->update({{104, 2}}, {{106, 3}});
  this->expect_book({{104, 2}, {100, 1}}, {{106, 3}, {110, 1}});
}

TYPED_TEST(BookTest, LevelCanComeBackAfterRemoval) {
  this->update({{100, 1}}, {});
  this->update({{100, 0}}, {});
  this->update({{100, 7}}, {});
  this->expect_book({{100, 7}}, {});
}

TYPED_TEST(BookTest, LastEntryWinsWhenAPriceRepeatsInOneMessage) {
  this->update({{100, 1}, {100, 2}}, {{101, 1}, {101, 0}});
  this->expect_book({{100, 2}}, {});
  this->update({{100, 0}, {100, 3}}, {});
  this->expect_book({{100, 3}}, {});
}

TYPED_TEST(BookTest, KeepsExtremeValues) {
  this->update({{0, 1}, {INT64_MAX, INT64_MAX}}, {{0, 1}, {INT64_MAX, INT64_MAX}});
  this->expect_book({{INT64_MAX, INT64_MAX}, {0, 1}}, {{0, 1}, {INT64_MAX, INT64_MAX}});
}

}  // namespace
}  // namespace orderbook::test
