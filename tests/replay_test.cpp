#include "orderbook/replay.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include "book_levels.hpp"
#include "books.hpp"
#include "market_stats.hpp"
#include "orderbook/map_book.hpp"
#include "reference_book.hpp"

namespace orderbook::test {
namespace {

const std::filesystem::path kSample = SAMPLE_RECORDING;
constexpr SymbolSpec kSampleSpec{1'000'000, 100'000};  // steps of 0.01 and 0.001

Recording load_sample() {
  RawRecording raw;
  Recording recording;
  SymbolSpec spec;
  EXPECT_EQ(read_recording(kSample, raw), std::nullopt);
  EXPECT_EQ(read_symbol_spec(kSample, spec), std::nullopt);
  EXPECT_EQ(decode_recording(JsonDecoder(spec), raw, recording), std::nullopt);
  return recording;
}

Levels to_levels(const std::vector<ReferenceSide::Entry>& entries) {
  Levels out;
  for (const auto& [price, quantity] : entries) out.push_back({price, quantity});
  return out;
}

// Compares with the reference book after every update.
struct CompareWithReference {
  template <Book B>
  void before(const B&, const DepthUpdate&) {}

  template <Book B>
  void after(const B& book, const DepthUpdate& update) {
    for (const Level& level : update.bids) bids.set(level.price, level.quantity);
    for (const Level& level : update.asks) asks.set(level.price, level.quantity);
    ASSERT_EQ(bids_of(book), to_levels(bids.highest_first()));
    ASSERT_EQ(asks_of(book), to_levels(asks.lowest_first()));
  }

  ReferenceSide bids;
  ReferenceSide asks;
};

template <class B>
class BookReplayTest : public ::testing::Test {};
TYPED_TEST_SUITE(BookReplayTest, Books);

TYPED_TEST(BookReplayTest, SampleMatchesTheReferenceBook) {
  const Recording recording = load_sample();
  CompareWithReference reference;
  for (const Level& level : recording.snapshot.bids)
    reference.bids.set(level.price, level.quantity);
  for (const Level& level : recording.snapshot.asks)
    reference.asks.set(level.price, level.quantity);

  TypeParam book;
  const ReplayResult result = replay(recording, book, reference);
  EXPECT_EQ(result.status, ReplayStatus::Finished);
  // The snapshot is taken right after update 5.
  EXPECT_EQ(result.skipped, 5U);
  EXPECT_EQ(result.applied, 395U);
}

TYPED_TEST(BookReplayTest, SampleEndsOnItsLastCheckSnapshot) {
  const Recording recording = load_sample();
  TypeParam book;
  ASSERT_EQ(replay(recording, book).status, ReplayStatus::Finished);
  ASSERT_EQ(recording.checks.size(), 2U);
  EXPECT_TRUE(matches_snapshot(book, recording.snapshot, recording.checks[1]));
  EXPECT_FALSE(matches_snapshot(book, recording.snapshot, recording.checks[0]));
}

TEST(Replay, StopsAtAGap) {
  Recording recording = load_sample();
  recording.updates.erase(recording.updates.begin() + 100);
  MapBook book;
  const ReplayResult result = replay(recording, book);
  EXPECT_EQ(result.status, ReplayStatus::Gap);
  EXPECT_EQ(result.line, 101U);
  EXPECT_EQ(result.applied, 95U);
}

TEST(Replay, StopsAtMissingIds) {
  Recording recording = load_sample();
  recording.updates[50].final_update_id.reset();
  MapBook book;
  const ReplayResult result = replay(recording, book);
  EXPECT_EQ(result.status, ReplayStatus::InvalidIds);
  EXPECT_EQ(result.line, 51U);
}

TEST(Replay, RejectsABadStart) {
  MapBook book;
  Recording old_snapshot = load_sample();
  old_snapshot.snapshot.last_update_id = 1;
  EXPECT_EQ(replay(old_snapshot, book).status, ReplayStatus::SnapshotRejected);
  Recording no_updates = load_sample();
  no_updates.updates.clear();
  EXPECT_EQ(replay(no_updates, book).status, ReplayStatus::SnapshotRejected);
  EXPECT_EQ(book.bid_count(), 0U);
}

TEST(DecodeRecording, ReportsTheBadLine) {
  RawRecording good;
  ASSERT_EQ(read_recording(kSample, good), std::nullopt);
  Recording out;

  RawRecording bad = good;
  bad.updates[6] = "{}";
  EXPECT_EQ(decode_recording(JsonDecoder(kSampleSpec), bad, out),
            "updates.jsonl line 7 is not valid");

  bad = good;
  bad.updates[2].replace(bad.updates[2].find("MADEUP"), 6, "OTHERS");
  EXPECT_EQ(decode_recording(JsonDecoder(kSampleSpec), bad, out),
            "updates.jsonl line 3 is for another pair");

  bad = good;
  bad.snapshot = "[]";
  EXPECT_EQ(decode_recording(JsonDecoder(kSampleSpec), bad, out), "snapshot.json is not valid");

  bad = good;
  bad.checks[1] = "[]";
  EXPECT_EQ(decode_recording(JsonDecoder(kSampleSpec), bad, out), "check_2.json is not valid");
}

TEST(ReadRecording, ReportsMissingFiles) {
  RawRecording raw;
  SymbolSpec spec;
  EXPECT_EQ(read_recording(kSample / "missing", raw), "can't read snapshot.json");
  EXPECT_TRUE(read_symbol_spec(kSample / "missing", spec));
  EXPECT_EQ(read_symbol_spec(kSample, spec), std::nullopt);
  EXPECT_EQ(spec, kSampleSpec);
}

TEST(ReadSymbolSpec, RejectsBrokenFiles) {
  const auto folder = std::filesystem::path(::testing::TempDir()) / "orderbook_broken_spec";
  std::filesystem::create_directories(folder);
  const std::string price = R"({"filterType":"PRICE_FILTER","tickSize":"0.01"})";
  const std::string lot = R"({"filterType":"LOT_SIZE","stepSize":"0.001"})";
  const auto wrap = [](const std::string& filters) {
    return R"({"symbols":[{"filters":)" + filters + "}]}";
  };
  const auto read = [&](const std::string& text, SymbolSpec& spec) {
    std::ofstream(folder / "exchange_info.json", std::ios::binary) << text;
    return read_symbol_spec(folder, spec);
  };

  SymbolSpec spec;
  EXPECT_EQ(read(wrap("[" + price + "," + lot + "]"), spec), std::nullopt);
  EXPECT_EQ(spec, kSampleSpec);

  const std::vector<std::string> broken = {
      "",
      "[]",
      "{}",
      R"({"symbols":[]})",
      wrap("1"),
      wrap("[1]"),
      wrap("[" + price + "]"),
      wrap("[" + lot + "]"),
      wrap("[" + price + R"(,{"filterType":"LOT_SIZE"}])"),
      wrap("[" + price + R"(,{"filterType":"LOT_SIZE","stepSize":0.001}])"),
      wrap("[" + price + R"(,{"filterType":"LOT_SIZE","stepSize":"0.00000000"}])"),
      wrap("[" + price + R"(,{"filterType":"LOT_SIZE","stepSize":"x"}])"),
      wrap("[" + lot + R"(,{"filterType":"PRICE_FILTER","tickSize":"-1"}])"),
  };
  for (const std::string& text : broken) {
    EXPECT_TRUE(read(text, spec)) << text;
    EXPECT_EQ(spec, kSampleSpec) << text;  // left as it was
  }
  std::filesystem::remove_all(folder);
}

// A side with kSnapshotLevels levels was cut off, so prices past its end are unknown.
TEST(MatchesSnapshot, IgnoresOnlyPricesPastACutOffSide) {
  DepthSnapshot cut;
  for (Price price = 1; price <= static_cast<Price>(kSnapshotLevels); ++price) {
    cut.asks.push_back({price, 1});
  }
  const auto last = static_cast<Price>(kSnapshotLevels);

  MapBook book;
  book.apply(cut);
  DepthUpdate update;
  update.asks = {{last + 1, 1}};
  book.apply(update);
  EXPECT_TRUE(matches_snapshot(book, cut, cut));
  update.asks = {{last, 2}};
  book.apply(update);
  EXPECT_FALSE(matches_snapshot(book, cut, cut));

  DepthSnapshot whole;
  whole.bids = {{10, 1}};
  MapBook small;
  small.apply(whole);
  EXPECT_TRUE(matches_snapshot(small, whole, whole));
  update.asks.clear();
  update.bids = {{9, 1}};
  small.apply(update);
  EXPECT_FALSE(matches_snapshot(small, whole, whole));
}

TEST(MarketStats, CountsASmallExample) {
  MapBook book;
  DepthSnapshot snapshot;
  snapshot.bids = {{100, 1}, {98, 1}, {90, 1}};
  snapshot.asks = {{110, 1}};
  book.apply(snapshot);

  DepthUpdate update;
  // A new best, a change, a delete, a delete of a missing level.
  update.bids = {{102, 5}, {98, 7}, {90, 0}, {80, 0}};
  update.asks = {{110, 2}};
  MarketStats stats;
  stats.before(book, update);

  EXPECT_EQ(stats.bids.added, 1U);
  EXPECT_EQ(stats.bids.changed, 1U);
  EXPECT_EQ(stats.bids.deleted, 1U);
  EXPECT_EQ(stats.bids.deleted_missing, 1U);
  // Levels better: 0, 1, 2, 3. Ticks from 100: -2, 2, 10, 20.
  EXPECT_EQ(stats.bids.levels_away.percentile(50), 1);
  EXPECT_EQ(stats.bids.levels_away.percentile(100), 3);
  EXPECT_EQ(stats.bids.ticks_away.percentile(0), -2);
  EXPECT_EQ(stats.bids.ticks_away.percentile(100), 20);
  EXPECT_DOUBLE_EQ(stats.bids.ticks_away.percent_below(0), 25.0);
  EXPECT_DOUBLE_EQ(stats.bids.ticks_away.percent_below(2), 25.0);  // 2 itself is not below 2
  EXPECT_EQ(stats.bids.new_best, 1U);
  EXPECT_EQ(stats.bids.missing_better, 0U);
  EXPECT_EQ(stats.bids.depth.percentile(50), 3);
  EXPECT_EQ(stats.asks.changed, 1U);
  EXPECT_EQ(stats.asks.ticks_away.percentile(50), 0);
  EXPECT_EQ(stats.levels_per_message.percentile(50), 5);

  // A delete better than the best is not a new best.
  update.bids = {{104, 0}};
  stats.before(book, update);
  EXPECT_EQ(stats.bids.new_best, 1U);
  EXPECT_EQ(stats.bids.missing_better, 1U);
}

}  // namespace
}  // namespace orderbook::test
