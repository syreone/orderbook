#include <gtest/gtest.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <optional>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include "orderbook/ladder_book.hpp"
#include "orderbook/live/backoff.hpp"
#include "orderbook/live/latency.hpp"
#include "orderbook/live/live_client.hpp"
#include "orderbook/recording.hpp"
#include "orderbook/replay.hpp"
#include "orderbook/simdjson_decoder.hpp"

// The live client against a fake network and a fake clock. Every test replays the made-up
// sample in tests/sample_recording and injects one fault. Nothing here connects to Binance.
namespace orderbook::live {
namespace {

using std::chrono::milliseconds;
using std::chrono::seconds;

const std::filesystem::path kSample = SAMPLE_RECORDING;

class FakeClock final : public Clock {
 public:
  // With `tick` set, every call moves time on by it, so that work between two calls has a length.
  SteadyTime now() const override {
    const SteadyTime current = now_;
    now_ += tick;
    return current;
  }
  void advance(std::chrono::nanoseconds by) { now_ += by; }

  std::chrono::nanoseconds tick{0};

 private:
  mutable SteadyTime now_{seconds(1'000)};
};

// Frames are delivered by the test itself, on the test's thread.
class FakeTransport final : public Transport {
 public:
  void set_handler(Handler handler) override { handler_ = std::move(handler); }
  void start(const std::string& address) override {
    ++starts;
    url = address;
    running = true;
  }
  // Like a real socket, stopping an open connection reports a Close. The client must not
  // take that for a new failure.
  void stop() override {
    ++stops;
    if (running) deliver({FrameType::Close, "stopped by the client"});
    running = false;
  }

  void deliver(const Frame& frame) { handler_(frame); }
  void message(const std::string& text) { deliver({FrameType::Message, text}); }
  void open() { deliver({FrameType::Open, {}}); }
  void ping() { deliver({FrameType::Ping, {}}); }

  int starts = 0;
  int stops = 0;
  bool running = false;
  std::string url;

 private:
  Handler handler_;
};

class FakeHttp final : public Http {
 public:
  HttpResult get(const std::string& url) override {
    urls.push_back(url);
    if (answers.empty()) return {0, {}, "no answer queued", {}, {}};
    HttpResult answer = std::move(answers.front());
    answers.pop_front();
    return answer;
  }
  void ok(const std::string& body) { answers.push_back({200, body, {}, {}, 1234}); }

  std::deque<HttpResult> answers;
  std::vector<std::string> urls;
};

constexpr std::uint64_t kSeed = 7;

Options test_options() {
  Options options;
  options.symbol = "MADEUP";
  options.seed = kSeed;
  return options;
}

struct Sample {
  RawRecording raw;
  Recording decoded;
  SymbolSpec spec;

  Sample() {
    EXPECT_EQ(read_recording(kSample, raw), std::nullopt);
    EXPECT_EQ(read_symbol_spec(kSample, spec), std::nullopt);
    EXPECT_EQ(decode_recording(JsonDecoder(spec), raw, decoded), std::nullopt);
  }

  // The 0-based index of the first update whose final id is at least `id`.
  std::size_t first_update_reaching(std::uint64_t id) const {
    for (std::size_t i = 0; i < decoded.updates.size(); ++i) {
      if (decoded.updates[i].final_update_id.value_or(0) >= id) return i;
    }
    return decoded.updates.size();
  }
};

const Sample& sample() {
  static const Sample loaded;
  return loaded;
}

using TestBook = LadderBook<>;

struct Harness {
  explicit Harness(Options options = test_options())
      : decoder(sample().spec), client(std::move(options), decoder, transport, http, clock) {}

  // Connects, delivers the first update and the first snapshot, and checks it is synced.
  void sync() {
    client.step();
    ASSERT_EQ(transport.starts, 1);
    transport.open();
    transport.message(sample().raw.updates[0]);
    http.ok(sample().raw.snapshot);
    client.step();
    transport.ping();  // the snapshot is taken on the next frame of any kind
    ASSERT_EQ(client.phase(), Phase::Synced);
  }

  void deliver_updates(std::size_t from, std::size_t to) {
    for (std::size_t i = from; i < to; ++i) transport.message(sample().raw.updates[i]);
  }

  bool matches(const DepthSnapshot& initial, const DepthSnapshot& later) const {
    return matches_snapshot(client.book_for_test(), initial, later);
  }

  FakeClock clock;
  FakeTransport transport;
  FakeHttp http;
  SimdjsonDecoder decoder;
  LiveClient<TestBook> client;
};

// What the client's first backoff draw will be, with the same seed.
milliseconds first_backoff() {
  std::mt19937_64 random(kSeed);
  Backoff backoff(milliseconds(250), milliseconds(30'000));
  return backoff.next(random);
}

TEST(LiveClientTest, SyncsAndFollowsTheSample) {
  Harness h;
  h.sync();
  EXPECT_EQ(h.transport.url, "wss://data-stream.binance.vision/ws/madeup@depth@100ms");
  ASSERT_EQ(h.http.urls.size(), 1U);
  EXPECT_EQ(h.http.urls[0],
            "https://data-api.binance.vision/api/v3/depth?symbol=MADEUP&limit=5000");

  h.deliver_updates(1, sample().raw.updates.size());
  EXPECT_TRUE(h.matches(sample().decoded.snapshot, sample().decoded.checks[1]));
  const Counters& c = h.client.counters();
  EXPECT_EQ(c.messages, sample().raw.updates.size());
  EXPECT_EQ(c.applied + c.skipped, sample().raw.updates.size());
  EXPECT_GT(c.skipped, 0U);  // updates before the snapshot's id
  EXPECT_EQ(c.gaps, 0U);
  EXPECT_EQ(c.resyncs, 0U);
  EXPECT_EQ(c.reconnects, 0U);
  EXPECT_EQ(c.used_weight, 1234);
  // Only updates applied as they arrive are timed, not the buffered ones.
  EXPECT_GT(h.client.latency().count(), 0U);
  EXPECT_LE(h.client.latency().count(), c.applied);
  const auto best_bid = h.client.book_for_test().best_bid();
  ASSERT_TRUE(best_bid.has_value());
  EXPECT_EQ(h.client.top().bid_price, best_bid.value_or(Level{}).price);
}

TEST(LiveClientTest, SkipsDuplicates) {
  Harness h;
  h.sync();
  const std::size_t middle = sample().raw.updates.size() / 2;
  h.deliver_updates(1, middle);
  const std::uint64_t skipped = h.client.counters().skipped;
  const std::uint64_t applied = h.client.counters().applied;
  h.deliver_updates(middle - 4, middle - 1);  // three old ones again
  EXPECT_EQ(h.client.counters().skipped, skipped + 3);
  // The last one again: its u equals the book's id, and Binance's rule ignores only u below
  // it, so it is applied a second time. That changes nothing, because quantities are absolute.
  h.transport.message(sample().raw.updates[middle - 1]);
  EXPECT_EQ(h.client.counters().applied, applied + 1);
  h.deliver_updates(middle, sample().raw.updates.size());
  EXPECT_EQ(h.client.counters().gaps, 0U);
  EXPECT_TRUE(h.matches(sample().decoded.snapshot, sample().decoded.checks[1]));
}

// A dropped update, as with --drop-message: the gap is found, the connection is kept, and a
// new snapshot (check_1.json, id 1587) brings the book back.
TEST(LiveClientTest, GapKeepsTheConnectionAndResyncs) {
  const std::size_t dropped = sample().first_update_reaching(1'400);
  Options options = test_options();
  options.drop_message = dropped + 1;  // counted from 1
  Harness h(options);
  h.sync();

  h.deliver_updates(1, dropped + 2);  // the dropped one and the one after it, which shows the gap
  EXPECT_EQ(h.client.counters().dropped, 1U);
  EXPECT_EQ(h.client.counters().gaps, 1U);
  EXPECT_EQ(h.client.phase(), Phase::WaitingForSnapshot);

  // Snapshots are spaced out to respect the weight limit.
  h.http.ok(sample().raw.checks[0]);
  h.client.step();
  EXPECT_EQ(h.http.urls.size(), 1U);
  h.clock.advance(test_options().snapshot_interval);
  h.client.step();
  EXPECT_EQ(h.http.urls.size(), 2U);

  h.deliver_updates(dropped + 2, sample().raw.updates.size());
  EXPECT_EQ(h.client.phase(), Phase::Synced);
  EXPECT_TRUE(h.matches(sample().decoded.checks[0], sample().decoded.checks[1]));
  EXPECT_EQ(h.client.counters().resyncs, 1U);
  EXPECT_EQ(h.client.counters().reconnects, 0U);
  EXPECT_EQ(h.transport.starts, 1);
}

// Step 4: a snapshot older than the first buffered update is fetched again.
TEST(LiveClientTest, StaleSnapshotIsFetchedAgain) {
  const std::size_t dropped = sample().first_update_reaching(1'400);
  Options options = test_options();
  options.drop_message = dropped + 1;
  Harness h(options);
  h.sync();
  h.deliver_updates(1, dropped + 2);

  h.http.ok(sample().raw.snapshot);  // id 1013: older than the buffer
  h.http.ok(sample().raw.checks[0]);
  h.clock.advance(test_options().snapshot_interval);
  h.client.step();
  h.transport.ping();
  EXPECT_EQ(h.client.counters().stale_snapshots, 1U);
  EXPECT_EQ(h.client.phase(), Phase::WaitingForSnapshot);

  h.clock.advance(test_options().snapshot_interval);
  h.client.step();
  h.deliver_updates(dropped + 2, sample().raw.updates.size());
  EXPECT_EQ(h.client.phase(), Phase::Synced);
  EXPECT_TRUE(h.matches(sample().decoded.checks[0], sample().decoded.checks[1]));
}

// A snapshot that arrives while the market is quiet is applied on the next ping.
TEST(LiveClientTest, SnapshotIsTakenOnAPing) {
  Harness h;
  h.client.step();
  h.transport.open();
  h.transport.message(sample().raw.updates[0]);
  h.http.ok(sample().raw.snapshot);
  h.client.step();
  EXPECT_EQ(h.client.phase(), Phase::WaitingForSnapshot);
  h.clock.advance(seconds(20));
  h.transport.ping();
  EXPECT_EQ(h.client.phase(), Phase::Synced);
}

TEST(LiveClientTest, DisconnectReconnectsAfterBackoffAndResyncs) {
  Harness h;
  h.sync();
  const std::size_t cut = sample().first_update_reaching(1'300);
  h.deliver_updates(1, cut);

  h.transport.deliver({FrameType::Close, "server went away"});
  EXPECT_EQ(h.client.phase(), Phase::Connecting);
  h.client.step();
  EXPECT_EQ(h.transport.stops, 1);
  EXPECT_EQ(h.client.counters().reconnects, 1U);
  EXPECT_EQ(h.client.last_reconnect_reason(), ReconnectReason::Closed);

  const milliseconds wait = first_backoff();
  h.clock.advance(wait - milliseconds(1));
  h.client.step();
  EXPECT_EQ(h.transport.starts, 1);  // still waiting
  h.clock.advance(milliseconds(1));
  h.client.step();
  ASSERT_EQ(h.transport.starts, 2);

  // The new connection starts a full resync. Some updates were lost while away.
  h.transport.open();
  const std::size_t back = cut + 5;
  h.transport.message(sample().raw.updates[back]);
  h.http.ok(sample().raw.checks[0]);
  h.clock.advance(test_options().snapshot_interval);
  h.client.step();
  h.deliver_updates(back + 1, sample().raw.updates.size());
  EXPECT_EQ(h.client.phase(), Phase::Synced);
  EXPECT_TRUE(h.matches(sample().decoded.checks[0], sample().decoded.checks[1]));
  EXPECT_EQ(h.client.counters().resyncs, 1U);
  EXPECT_EQ(h.client.counters().reconnects, 1U);  // the Close from our own stop() was not counted
}

TEST(LiveClientTest, BackoffGrowsWhileConnectingFails) {
  Harness h;
  h.client.step();
  std::mt19937_64 random(kSeed);
  Backoff expected(milliseconds(250), milliseconds(30'000));
  for (int attempt = 0; attempt < 10; ++attempt) {
    h.transport.deliver({FrameType::Error, "connection refused"});
    h.client.step();
    const milliseconds wait = expected.next(random);
    h.clock.advance(wait - milliseconds(1));
    h.client.step();
    ASSERT_EQ(h.transport.starts, attempt + 1);
    h.clock.advance(milliseconds(1));
    h.client.step();
    ASSERT_EQ(h.transport.starts, attempt + 2);
  }
  EXPECT_EQ(h.client.counters().reconnects, 10U);
}

TEST(LiveClientTest, BadNumberStopsThePairWithoutLooping) {
  Harness h;
  h.sync();
  // The sample's tick is 0.01, so 99.995 is not a whole number of ticks.
  h.transport.message(
      R"({"e":"depthUpdate","E":1,"s":"MADEUP","U":1014,"u":1014,"b":[["99.995","1"]],"a":[]})");
  EXPECT_EQ(h.client.phase(), Phase::Stopped);
  EXPECT_EQ(h.client.data_error(), DecodeStatus::NotAMultiple);
  EXPECT_EQ(h.client.counters().data_errors, 1U);

  for (int i = 0; i < 100; ++i) {
    h.client.step();
    h.clock.advance(seconds(60));
  }
  EXPECT_TRUE(h.client.stopped());
  EXPECT_EQ(h.transport.stops, 1);
  EXPECT_EQ(h.transport.starts, 1);
  EXPECT_EQ(h.http.urls.size(), 1U);
  EXPECT_EQ(h.client.counters().reconnects, 0U);
}

TEST(LiveClientTest, BadNumberInTheSnapshotStopsThePair) {
  Harness h;
  h.client.step();
  h.transport.open();
  h.transport.message(sample().raw.updates[0]);
  h.http.ok(R"({"lastUpdateId":1013,"bids":[["99.99","0.0000000001"]],"asks":[]})");
  h.client.step();
  h.transport.ping();
  EXPECT_EQ(h.client.phase(), Phase::Stopped);
  EXPECT_EQ(h.client.data_error(), DecodeStatus::TooManyDecimals);
  h.clock.advance(seconds(60));
  h.client.step();
  EXPECT_EQ(h.http.urls.size(), 1U);
}

TEST(LiveClientTest, FailedSnapshotFetchIsRetriedWithBackoff) {
  Harness h;
  h.client.step();
  h.transport.open();
  h.transport.message(sample().raw.updates[0]);
  h.http.answers.push_back({503, "busy", {}, {}, {}});
  h.client.step();
  EXPECT_EQ(h.client.counters().snapshot_failures, 1U);

  h.http.ok(sample().raw.snapshot);
  h.clock.advance(first_backoff() - milliseconds(1));
  h.client.step();
  EXPECT_EQ(h.http.urls.size(), 1U);
  h.clock.advance(milliseconds(1));
  h.client.step();
  EXPECT_EQ(h.http.urls.size(), 2U);
  h.transport.ping();
  EXPECT_EQ(h.client.phase(), Phase::Synced);
  EXPECT_EQ(h.client.counters().reconnects, 0U);
}

TEST(LiveClientTest, RateLimitWaitsForRetryAfter) {
  Harness h;
  h.client.step();
  h.transport.open();
  h.transport.message(sample().raw.updates[0]);
  h.http.answers.push_back({429, {}, {}, seconds(7), {}});
  h.client.step();
  h.http.ok(sample().raw.snapshot);
  h.clock.advance(milliseconds(6'999));
  h.client.step();
  EXPECT_EQ(h.http.urls.size(), 1U);
  h.clock.advance(milliseconds(1));
  h.client.step();
  EXPECT_EQ(h.http.urls.size(), 2U);
}

// A quiet pair: no depth updates for minutes, but the server's pings keep coming.
TEST(LiveClientTest, PingsKeepTheWatchdogQuiet) {
  Harness h;
  h.sync();
  for (int i = 0; i < 30; ++i) {  // 10 minutes
    h.clock.advance(seconds(20));
    h.transport.ping();
    h.client.step();
  }
  EXPECT_EQ(h.client.counters().reconnects, 0U);
  EXPECT_EQ(h.client.phase(), Phase::Synced);
}

TEST(LiveClientTest, NoFramesAtAllTriggerTheWatchdog) {
  Harness h;
  h.sync();
  h.clock.advance(test_options().watchdog - milliseconds(1));
  h.client.step();
  EXPECT_EQ(h.client.counters().reconnects, 0U);
  h.clock.advance(milliseconds(1));
  h.client.step();
  EXPECT_EQ(h.client.counters().reconnects, 1U);
  EXPECT_EQ(h.client.last_reconnect_reason(), ReconnectReason::Watchdog);
}

TEST(LiveClientTest, ServerShutdownReconnectsAtOnce) {
  Harness h;
  h.sync();
  h.transport.message(R"({"e":"serverShutdown","E":1700000000000,"T":1700000060000})");
  h.client.step();
  EXPECT_EQ(h.client.last_reconnect_reason(), ReconnectReason::ServerShutdown);
  EXPECT_EQ(h.transport.starts, 2);  // no backoff
  EXPECT_EQ(h.client.counters().data_errors, 0U);
}

TEST(LiveClientTest, PlannedReconnectBeforeTheDailyLimit) {
  Harness h;
  h.sync();
  const auto limit = test_options().planned_reconnect;
  for (auto waited = seconds(0); waited + seconds(20) < limit; waited += seconds(20)) {
    h.clock.advance(seconds(20));
    h.transport.ping();
    h.client.step();
  }
  EXPECT_EQ(h.client.counters().reconnects, 0U);
  h.clock.advance(seconds(20));
  h.client.step();
  EXPECT_EQ(h.client.last_reconnect_reason(), ReconnectReason::Planned);
  EXPECT_EQ(h.transport.starts, 2);
}

TEST(LiveClientTest, FullBufferReconnects) {
  Options options = test_options();
  options.max_buffered = 5;
  Harness h(options);
  h.client.step();
  h.transport.open();
  h.deliver_updates(0, 6);  // no snapshot ever comes
  h.client.step();
  EXPECT_EQ(h.client.last_reconnect_reason(), ReconnectReason::BufferFull);
}

TEST(LiveClientTest, OtherEventsAreCountedAndIgnored) {
  Harness h;
  h.sync();
  h.transport.message(R"({"e":"trade","s":"MADEUP"})");
  h.client.step();
  EXPECT_EQ(h.client.counters().other_events, 1U);
  EXPECT_EQ(h.client.counters().reconnects, 0U);
  EXPECT_EQ(h.client.phase(), Phase::Synced);
}

// The update that arrives together with a snapshot is not charged for loading it.
TEST(LiveClientTest, SnapshotTimeIsKeptApartFromUpdateLatency) {
  Harness h;
  h.client.step();
  h.transport.open();
  h.deliver_updates(0, 20);
  h.http.ok(sample().raw.snapshot);
  h.client.step();

  h.clock.tick = milliseconds(1);                 // each clock read now moves time by 1 ms
  h.transport.message(sample().raw.updates[20]);  // takes the snapshot, then applies itself
  h.clock.tick = milliseconds(0);
  ASSERT_EQ(h.client.phase(), Phase::Synced);
  EXPECT_EQ(h.client.snapshot_latency().count(), 1U);
  EXPECT_EQ(h.client.snapshot_latency().max_ns(), 1'000'000);
  EXPECT_EQ(h.client.latency().count(), 1U);
  EXPECT_EQ(h.client.latency().max_ns(), 1'000'000);  // one clock step, not three
}

TEST(LiveClientTest, ForcedReconnectHappensOnceWithBackoff) {
  Options options = test_options();
  options.force_reconnect_after = seconds(30);
  Harness h(options);
  h.sync();
  h.clock.advance(seconds(29));
  h.transport.ping();
  h.client.step();
  EXPECT_EQ(h.client.counters().reconnects, 0U);
  h.clock.advance(seconds(1));
  h.client.step();
  EXPECT_EQ(h.client.counters().reconnects, 1U);
  EXPECT_EQ(h.client.last_reconnect_reason(), ReconnectReason::Forced);

  h.clock.advance(first_backoff());
  h.client.step();
  ASSERT_EQ(h.transport.starts, 2);
  h.transport.open();
  h.transport.message(sample().raw.updates[0]);
  h.http.ok(sample().raw.snapshot);
  h.clock.advance(test_options().snapshot_interval);
  h.client.step();
  h.deliver_updates(1, sample().raw.updates.size());
  EXPECT_EQ(h.client.phase(), Phase::Synced);
  EXPECT_EQ(h.client.counters().resyncs, 1U);
  EXPECT_EQ(h.client.snapshot_latency().count(), 2U);
  EXPECT_TRUE(h.matches(sample().decoded.snapshot, sample().decoded.checks[1]));

  for (int i = 0; i < 10; ++i) {  // only once
    h.clock.advance(seconds(20));
    h.transport.ping();
    h.client.step();
  }
  EXPECT_EQ(h.client.counters().reconnects, 1U);
}

TEST(LatencyHistogramTest, CoarserSteps) {
  LatencyHistogram histogram(10'000);
  histogram.add(3'000'000);  // 3 ms
  EXPECT_EQ(histogram.percentile_ns(0.5), 3'000'000);
  histogram.add(150'000'000);  // 150 ms, still inside the 200 ms range
  EXPECT_EQ(histogram.percentile_ns(1.0), 150'000'000);
}

TEST(BackoffTest, DoublesUpToTheCapWithJitter) {
  std::mt19937_64 random(1);
  Backoff backoff(milliseconds(250), milliseconds(30'000));
  for (int attempt = 0; attempt < 20; ++attempt) {
    const milliseconds ceiling = std::min<milliseconds>(
        milliseconds(250) * (1LL << std::min(attempt, 20)), milliseconds(30'000));
    const milliseconds wait = backoff.next(random);
    EXPECT_GE(wait, ceiling / 2) << attempt;
    EXPECT_LE(wait, ceiling) << attempt;
  }
  backoff.reset();
  const milliseconds wait = backoff.next(random);
  EXPECT_GE(wait, milliseconds(125));
  EXPECT_LE(wait, milliseconds(250));
}

TEST(BackoffTest, SameSeedSameWaits) {
  std::mt19937_64 a(5);
  std::mt19937_64 b(5);
  Backoff first(milliseconds(250), milliseconds(30'000));
  Backoff second(milliseconds(250), milliseconds(30'000));
  for (int i = 0; i < 10; ++i) EXPECT_EQ(first.next(a), second.next(b));
}

TEST(SnapshotIntervalTest, UsesHalfTheWeightLimit) {
  EXPECT_EQ(snapshot_interval_for(6'000, 250), milliseconds(5'000));
  EXPECT_EQ(snapshot_interval_for(1'200, 250), milliseconds(25'000));
  EXPECT_EQ(snapshot_interval_for(1'000'000, 250), milliseconds(1'000));
  EXPECT_EQ(snapshot_interval_for(0, 250), milliseconds(60'000));
}

TEST(LatencyHistogramTest, Percentiles) {
  LatencyHistogram histogram;
  EXPECT_EQ(histogram.percentile_ns(0.5), 0);
  for (std::int64_t i = 1; i <= 100; ++i) histogram.add(i * 1'000);  // 1 to 100 µs
  EXPECT_EQ(histogram.count(), 100U);
  EXPECT_EQ(histogram.percentile_ns(0.5), 50'100);  // the upper edge of 50 µs's bucket
  EXPECT_EQ(histogram.percentile_ns(0.99), 99'100);
  EXPECT_EQ(histogram.max_ns(), 100'000);
  histogram.add(1'000'000'000);  // 1 s: above the last bucket, but the max is exact
  EXPECT_EQ(histogram.max_ns(), 1'000'000'000);
  EXPECT_EQ(histogram.percentile_ns(1.0), 1'000'000'000);
}

TEST(ExchangeInfoTest, ReadsTheWeightLimit) {
  EXPECT_EQ(
      parse_weight_per_minute(
          R"({"rateLimits":[{"rateLimitType":"RAW_REQUESTS","interval":"MINUTE","intervalNum":5,"limit":61000},
                {"rateLimitType":"REQUEST_WEIGHT","interval":"MINUTE","intervalNum":1,"limit":6000}]})"),
      6000);
  EXPECT_EQ(parse_weight_per_minute(R"({"rateLimits":[]})"), std::nullopt);
  EXPECT_EQ(parse_weight_per_minute("{"), std::nullopt);
  SymbolSpec spec;
  EXPECT_EQ(parse_symbol_spec("{}", spec),
            "can't read the price and quantity steps from exchange_info.json");
}

}  // namespace
}  // namespace orderbook::live
