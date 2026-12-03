#include <gtest/gtest.h>

#include "book_levels.hpp"
#include "orderbook/decoder.hpp"
#include "orderbook/map_book.hpp"

namespace orderbook::test {
namespace {

// The two sample messages from section 05 of Raven's brief.
TEST(RavenSample, SnapshotThenUpdate) {
  const JsonDecoder decoder;
  MapBook book;

  DepthSnapshot snapshot;
  ASSERT_TRUE(decoder.decode(R"({
  "bids": [["100000.0", "3.14"], ["99990.0", "1.0"]],
  "asks": [["100010.0", "5.0"], ["100020.0", "15.0"]]
})",
                             snapshot));
  book.apply(snapshot);
  EXPECT_EQ(bids_of(book),
            (Levels{{10'000'000'000'000, 314'000'000}, {9'999'000'000'000, 100'000'000}}));
  EXPECT_EQ(asks_of(book),
            (Levels{{10'001'000'000'000, 500'000'000}, {10'002'000'000'000, 1'500'000'000}}));

  DepthUpdate update;
  ASSERT_TRUE(decoder.decode(R"({
  "e": "depthUpdate",
  "s": "BTCUSDT",
  "b": [["100000.0", "5.2"]],
  "a": [["100010.0", "0"]]
})",
                             update));
  EXPECT_EQ(update.symbol, "BTCUSDT");
  book.apply(update);
  EXPECT_EQ(bids_of(book),
            (Levels{{10'000'000'000'000, 520'000'000}, {9'999'000'000'000, 100'000'000}}));
  EXPECT_EQ(asks_of(book), (Levels{{10'002'000'000'000, 1'500'000'000}}));
  EXPECT_EQ(book.best_bid(), (Level{10'000'000'000'000, 520'000'000}));
  EXPECT_EQ(book.best_ask(), (Level{10'002'000'000'000, 1'500'000'000}));
  EXPECT_EQ(book.bid_count(), 2U);
  EXPECT_EQ(book.ask_count(), 1U);
}

}  // namespace
}  // namespace orderbook::test
