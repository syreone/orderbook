#include <gtest/gtest.h>

#include <cstdint>
#include <optional>
#include <random>
#include <utility>
#include <vector>

#include "book_levels.hpp"
#include "orderbook/map_book.hpp"
#include "reference_book.hpp"

namespace orderbook::test {
namespace {

using Books = ::testing::Types<MapBook>;

constexpr int kSteps = 5'000;
constexpr int kSnapshotEvery = 300;
constexpr std::int64_t kMid = 1'000'000;

class Generator {
 public:
  explicit Generator(std::uint64_t seed) : rng_(seed) {}

  // Not std::uniform_int_distribution: its output differs between standard
  // libraries, and a failing seed should fail everywhere.
  std::int64_t below(std::int64_t limit) {
    return static_cast<std::int64_t>(rng_() % static_cast<std::uint64_t>(limit));
  }

  Levels levels(std::int64_t max_count, std::int64_t delete_percent) {
    Levels out;
    const auto count = below(max_count + 1);
    for (std::int64_t i = 0; i < count; ++i) {
      const std::int64_t quantity = below(100) < delete_percent ? 0 : 1 + below(1'000'000);
      out.push_back({price(), quantity});
    }
    return out;
  }

 private:
  // 95% within 100 of the mid. The rest from 40 far prices, so they get hit again.
  std::int64_t price() {
    if (below(100) < 95) return kMid - 100 + below(201);
    return kMid / 2 + below(40) * (kMid / 40);
  }

  std::mt19937_64 rng_;
};

Levels to_levels(const std::vector<ReferenceSide::Entry>& entries) {
  Levels out;
  for (const auto& [price, quantity] : entries) out.push_back({price, quantity});
  return out;
}

void set_all(ReferenceSide& side, const Levels& levels) {
  for (const Level& level : levels) side.set(level.price, level.quantity);
}

template <Book B>
void expect_same(const B& book, const ReferenceSide& bids, const ReferenceSide& asks) {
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

template <class B>
class RandomTest : public ::testing::Test {};
TYPED_TEST_SUITE(RandomTest, Books);

TYPED_TEST(RandomTest, MatchesTheReferenceAfterEveryStep) {
  for (const std::uint64_t seed : {1U, 2U, 3U, 42U, 20261207U}) {
    Generator random(seed);
    TypeParam book;
    ReferenceSide bids;
    ReferenceSide asks;

    for (int step = 0; step < kSteps; ++step) {
      SCOPED_TRACE(::testing::Message() << "seed " << seed << ", step " << step);
      if (step % kSnapshotEvery == 0) {
        // 5% zero quantities, because a snapshot has to skip those.
        const DepthSnapshot snapshot{std::nullopt, random.levels(200, 5), random.levels(200, 5)};
        book.apply(snapshot);
        bids.clear();
        asks.clear();
        set_all(bids, snapshot.bids);
        set_all(asks, snapshot.asks);
      } else {
        const DepthUpdate update{std::nullopt, std::nullopt, "X", random.levels(6, 30),
                                 random.levels(6, 30)};
        book.apply(update);
        set_all(bids, update.bids);
        set_all(asks, update.asks);
      }
      ASSERT_NO_FATAL_FAILURE(expect_same(book, bids, asks));
    }
  }
}

}  // namespace
}  // namespace orderbook::test
