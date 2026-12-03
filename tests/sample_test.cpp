#include <gtest/gtest.h>

#include "book_levels.hpp"
#include "books.hpp"
#include "orderbook/decoder.hpp"

namespace orderbook::test {
namespace {

template <class B>
class RavenSampleTest : public ::testing::Test {};
TYPED_TEST_SUITE(RavenSampleTest, Books);

// The two sample messages from section 05 of Raven's brief.
TYPED_TEST(RavenSampleTest, SnapshotThenUpdate) {
  // The brief has no exchangeInfo. These are BTCUSDT's real steps: 0.01 and 0.00001, so
  // a price counts 0.01 and a quantity counts 0.00000001.
  const JsonDecoder decoder(SymbolSpec{1'000'000, 1000});
  TypeParam book;

  DepthSnapshot snapshot;
  ASSERT_TRUE(decoder.decode(R"({
  "bids": [["100000.0", "3.14"], ["99990.0", "1.0"]],
  "asks": [["100010.0", "5.0"], ["100020.0", "15.0"]]
})",
                             snapshot));
  book.apply(snapshot);
  EXPECT_EQ(bids_of(book), (Levels{{10'000'000, 314'000'000}, {9'999'000, 100'000'000}}));
  EXPECT_EQ(asks_of(book), (Levels{{10'001'000, 500'000'000}, {10'002'000, 1'500'000'000}}));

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
  EXPECT_EQ(bids_of(book), (Levels{{10'000'000, 520'000'000}, {9'999'000, 100'000'000}}));
  EXPECT_EQ(asks_of(book), (Levels{{10'002'000, 1'500'000'000}}));
  EXPECT_EQ(book.best_bid(), (Level{10'000'000, 520'000'000}));
  EXPECT_EQ(book.best_ask(), (Level{10'002'000, 1'500'000'000}));
  EXPECT_EQ(book.bid_count(), 2U);
  EXPECT_EQ(book.ask_count(), 1U);
}

}  // namespace
}  // namespace orderbook::test
