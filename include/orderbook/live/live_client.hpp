#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "orderbook/book.hpp"
#include "orderbook/decoder.hpp"
#include "orderbook/live/backoff.hpp"
#include "orderbook/live/interfaces.hpp"
#include "orderbook/live/latency.hpp"
#include "orderbook/messages.hpp"
#include "orderbook/sequencer.hpp"

namespace orderbook::live {

// Keeps one pair's book in sync with Binance. Docs: web-socket-streams.md, "How to manage a
// local order book correctly", and docs/decisions.md, decisions 20 to 22.
//
// Two threads, and only one of them writes the book:
// - The transport's thread calls on_frame for every frame. It alone touches the decoder, the
//   Sequencer, the buffer and the book. No locks there.
// - The owner's thread calls step about every 50 ms. It connects and reconnects, fetches
//   snapshots over HTTPS and runs the watchdog. It never touches the book.
// They talk through atomics only: requests one way, one snapshot slot the other way.
struct Options {
  std::string symbol;  // as Binance writes it, for example "BTCUSDT"
  std::string stream_base = "wss://data-stream.binance.vision/ws/";
  std::string rest_base = "https://data-api.binance.vision/api/v3/";
  // rest-api.md, "Order book": weight 250 for a limit of 1001-5000.
  int snapshot_levels = 5000;
  std::int64_t snapshot_weight = 250;
  // Updates kept while waiting for a snapshot. Beyond this the connection is restarted, so
  // that a snapshot that never comes can't use up memory. 10,000 is about 17 minutes of
  // BTCUSDT at 100 ms.
  std::size_t max_buffered = 10'000;
  // Reconnect if no frame at all, pings included, came for this long. The server pings every
  // 20 s (web-socket-streams.md, "General WSS information"), so 50 s is two missed pings plus
  // some room. Quiet pairs can go much longer without a depth update, so updates alone can't
  // be the test.
  std::chrono::seconds watchdog{50};
  // "A single connection to stream.binance.com is only valid for 24 hours; expect to be
  // disconnected at the 24 hour mark." We leave on our own terms half an hour earlier.
  std::chrono::minutes planned_reconnect{23 * 60 + 30};
  // The shortest time between two snapshot requests. Set from the weight limit, see
  // snapshot_interval_for.
  std::chrono::milliseconds snapshot_interval{5'000};
  Backoff::Duration backoff_base{250};
  Backoff::Duration backoff_cap{30'000};
  // When 429 or 418 comes without Retry-After.
  std::chrono::seconds default_retry_after{60};
  // Skip the n-th depth message, counted from 1, to show a gap and its recovery. 0: never.
  std::uint64_t drop_message = 0;
  // Drop the connection once, this long after the first step, to show a reconnect and its
  // full resync. It counts as a failure, so the backoff applies. 0: never.
  std::chrono::seconds force_reconnect_after{0};
  std::uint64_t seed = 0;  // for the backoff jitter
};

// Snapshots may use at most half of the IP's weight per minute, so that the other half is left
// for anything else on the same IP. With 6,000 per minute and 250 per snapshot that is one
// snapshot every 5 s. Never more often than once a second.
inline std::chrono::milliseconds snapshot_interval_for(std::int64_t weight_per_minute,
                                                       std::int64_t snapshot_weight) {
  const std::int64_t budget = weight_per_minute / 2;
  if (budget <= 0) return std::chrono::milliseconds(60'000);
  return std::max(std::chrono::milliseconds(1'000),
                  std::chrono::milliseconds(60'000 * snapshot_weight / budget));
}

enum class Phase : std::uint8_t {
  Connecting,       // waiting for the connection
  WaitingForFirst,  // connected, no update yet
  WaitingForSnapshot,
  Synced,
  Stopped,  // a data error: this pair can't be followed (decision 10)
};

enum class ReconnectReason : std::uint8_t {
  None,
  Closed,
  Error,
  ServerShutdown,
  BufferFull,
  Watchdog,
  Planned,
  Forced,  // --force-reconnect-after
};

const char* to_string(Phase phase);
const char* to_string(ReconnectReason reason);

// Written by one thread, read by another for display. A single writer, so each counter is
// a plain atomic store of the old value plus one: no locked instruction on the hot path.
struct Counters {
  std::atomic<std::uint64_t> messages{0};  // depth messages received, dropped ones included
  std::atomic<std::uint64_t> applied{0};
  std::atomic<std::uint64_t> skipped{0};  // already in the book (Sequencer::SkipStale)
  std::atomic<std::uint64_t> pings{0};
  std::atomic<std::uint64_t> dropped{0};  // by --drop-message
  std::atomic<std::uint64_t> gaps{0};
  std::atomic<std::uint64_t> resyncs{0};  // syncs after the first one
  std::atomic<std::uint64_t> reconnects{0};
  std::atomic<std::uint64_t> data_errors{0};
  std::atomic<std::uint64_t> other_events{0};
  std::atomic<std::uint64_t> snapshots{0};          // fetched with status 200
  std::atomic<std::uint64_t> stale_snapshots{0};    // older than the first buffered update
  std::atomic<std::uint64_t> snapshot_failures{0};  // no answer, an error status or bad body
  std::atomic<std::int64_t> used_weight{-1};        // the last X-MBX-USED-WEIGHT-1M, or -1

  static void bump(std::atomic<std::uint64_t>& counter) {
    counter.store(counter.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
  }
};

// The best prices, published after every applied update for display. The four values are
// separate atomics, so a reader can see a bid from one update and an ask from the next.
struct Top {
  std::atomic<Price> bid_price{0};
  std::atomic<Quantity> bid_quantity{0};
  std::atomic<Price> ask_price{0};
  std::atomic<Quantity> ask_quantity{0};
  std::atomic<bool> has_bid{false};
  std::atomic<bool> has_ask{false};
};

template <Book B>
class LiveClient {
 public:
  LiveClient(Options options, const Decoder& decoder, Transport& transport, Http& http,
             const Clock& clock)
      : options_(std::move(options)),
        decoder_(decoder),
        transport_(transport),
        http_(http),
        clock_(clock),
        random_(options_.seed),
        reconnect_backoff_(options_.backoff_base, options_.backoff_cap),
        snapshot_backoff_(options_.backoff_base, options_.backoff_cap) {
    transport_.set_handler([this](const Frame& frame) { on_frame(frame); });
    last_frame_ns_.store(ns(clock_.now()));
    reconnect_at_ = clock_.now();  // the first connect is due at once
    started_at_ = reconnect_at_;
  }

  LiveClient(const LiveClient&) = delete;
  LiveClient& operator=(const LiveClient&) = delete;
  LiveClient(LiveClient&&) = delete;
  LiveClient& operator=(LiveClient&&) = delete;
  ~LiveClient() = default;

  // ---- The owner's thread ----

  // Does what is due now and returns. Blocks only while it fetches a snapshot.
  void step() {
    if (stopped_) return;
    SteadyTime now = clock_.now();

    if (phase_.load(std::memory_order_acquire) == Phase::Stopped) {
      transport_.stop();
      connected_ = false;
      stopped_ = true;
      return;
    }

    if (connected_) {
      // Once synced, the next failure starts the backoff from the beginning again.
      if (synced_.load(std::memory_order_relaxed)) {
        reconnect_backoff_.reset();
        snapshot_backoff_.reset();
      }
      ReconnectReason reason = reconnect_reason_.exchange(ReconnectReason::None);
      if (reason == ReconnectReason::None &&
          now - from_ns(last_frame_ns_.load()) >= options_.watchdog) {
        reason = ReconnectReason::Watchdog;
      }
      if (reason == ReconnectReason::None && now - connected_at_ >= options_.planned_reconnect) {
        reason = ReconnectReason::Planned;
      }
      if (reason == ReconnectReason::None && !forced_ &&
          options_.force_reconnect_after.count() > 0 &&
          now - started_at_ >= options_.force_reconnect_after) {
        forced_ = true;
        reason = ReconnectReason::Forced;
      }
      if (reason != ReconnectReason::None) begin_reconnect(now, reason);
    }

    if (!connected_ && now >= reconnect_at_) {
      connected_ = true;
      connected_at_ = now;
      // The watchdog counts from the connection attempt, so a connect that hangs is caught too.
      last_frame_ns_.store(ns(now));
      transport_.start(stream_url());
    }

    // A snapshot is fetched only when the frame thread asked for one and the last one has
    // been taken out of the slot.
    if (connected_ && now >= next_snapshot_at_ &&
        !snapshot_ready_.load(std::memory_order_acquire) && want_snapshot_.exchange(false)) {
      fetch_snapshot();
    }
  }

  // Stops the connection for good. Call it from the owner's thread, as with step.
  void shutdown() {
    if (connected_) transport_.stop();
    connected_ = false;
    stopped_ = true;
  }

  // True after a data error: the pair can't be followed and the program should end.
  bool stopped() const { return stopped_; }

  // Readable from any thread.
  const Counters& counters() const { return counters_; }
  // Update latency: from the callback (or the end of a snapshot load in it) to after the apply.
  const LatencyHistogram& latency() const { return latency_; }
  // Snapshot apply: from taking the snapshot out of the slot to synced. That is decoding it,
  // loading it and applying the buffered updates.
  const LatencyHistogram& snapshot_latency() const { return snapshot_latency_; }
  const Top& top() const { return top_; }
  Phase phase() const { return phase_.load(std::memory_order_acquire); }
  DecodeStatus data_error() const { return data_error_.load(std::memory_order_acquire); }
  ReconnectReason last_reconnect_reason() const { return last_reason_.load(); }

  // Only for tests, and only while no frame can arrive: the book belongs to the frame thread.
  const B& book_for_test() const { return book_; }

  // ---- The transport's thread ----

  void on_frame(const Frame& frame) {
    SteadyTime received = clock_.now();
    last_frame_ns_.store(ns(received), std::memory_order_relaxed);
    if (phase_.load(std::memory_order_relaxed) == Phase::Stopped) return;

    // Checked on every frame, pings included, so that on a quiet pair a snapshot waits at
    // most until the next ping (20 s), not until the next depth update. Its time goes into
    // snapshot_latency, so the update in this frame is timed from after it.
    if (take_snapshot()) received = clock_.now();

    switch (frame.type) {
      case FrameType::Open:
        // A new connection: everything from the old one is thrown away.
        sequencer_.reset();
        buffered_ = 0;
        synced_.store(false, std::memory_order_relaxed);
        set_phase(Phase::WaitingForFirst);
        break;
      case FrameType::Message:
        on_message(frame.text, received);
        break;
      case FrameType::Ping:
        Counters::bump(counters_.pings);
        break;
      case FrameType::Pong:
        break;
      case FrameType::Close:
        request_reconnect(ReconnectReason::Closed);
        break;
      case FrameType::Error:
        request_reconnect(ReconnectReason::Error);
        break;
    }
  }

 private:
  static SteadyTime from_ns(std::int64_t count) {
    return SteadyTime(
        std::chrono::duration_cast<SteadyTime::duration>(std::chrono::nanoseconds(count)));
  }

  static std::int64_t ns(SteadyTime time) {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(time.time_since_epoch()).count();
  }

  std::string stream_url() const {
    // web-socket-streams.md: "All symbols for streams are lowercase". 100 ms is the faster of
    // the two speeds ("Update Speed: 1000ms or 100ms").
    std::string lower = options_.symbol;
    for (char& c : lower) {
      if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return options_.stream_base + lower + "@depth@100ms";
  }

  std::string snapshot_url() const {
    return options_.rest_base + "depth?symbol=" + options_.symbol +
           "&limit=" + std::to_string(options_.snapshot_levels);
  }

  // ---- Owner's thread helpers ----

  void begin_reconnect(SteadyTime now, ReconnectReason reason) {
    // stop() waits for the frame thread. Any Close frame it causes is cleared below.
    transport_.stop();
    connected_ = false;
    reconnect_reason_.store(ReconnectReason::None);
    want_snapshot_.store(false);
    Counters::bump(counters_.reconnects);
    last_reason_.store(reason);
    // A planned reconnect or a server shutdown is not a failure, so it doesn't wait.
    const bool failure =
        reason != ReconnectReason::Planned && reason != ReconnectReason::ServerShutdown;
    reconnect_at_ = failure ? now + reconnect_backoff_.next(random_) : now;
  }

  void fetch_snapshot() {
    HttpResult result = http_.get(snapshot_url());
    const SteadyTime now = clock_.now();
    if (result.used_weight) counters_.used_weight.store(*result.used_weight);
    if (result.status == 200) {
      Counters::bump(counters_.snapshots);
      next_snapshot_at_ = now + options_.snapshot_interval;
      // The slot is empty (checked in step), so the frame thread is not reading it.
      snapshot_body_ = std::move(result.body);
      snapshot_ready_.store(true, std::memory_order_release);
      return;
    }
    Counters::bump(counters_.snapshot_failures);
    // rest-api.md, "HTTP Return Codes": 429 is "breaking a request rate limit", 418 "an IP
    // has been auto-banned for continuing to send requests after receiving 429 codes".
    if (result.status == 429 || result.status == 418) {
      next_snapshot_at_ = now + result.retry_after.value_or(options_.default_retry_after);
    } else {
      next_snapshot_at_ = now + snapshot_backoff_.next(random_);
    }
    want_snapshot_.store(true);  // still needed
  }

  // ---- Frame thread helpers ----

  void set_phase(Phase phase) { phase_.store(phase, std::memory_order_release); }

  void request_reconnect(ReconnectReason reason) {
    synced_.store(false, std::memory_order_relaxed);
    set_phase(Phase::Connecting);
    reconnect_reason_.store(reason);
  }

  void stop_with(DecodeStatus status) {
    Counters::bump(counters_.data_errors);
    data_error_.store(status, std::memory_order_release);
    synced_.store(false, std::memory_order_relaxed);
    set_phase(Phase::Stopped);
  }

  void on_message(std::string_view text, SteadyTime received) {
    Counters::bump(counters_.messages);
    if (options_.drop_message != 0 &&
        counters_.messages.load(std::memory_order_relaxed) == options_.drop_message) {
      Counters::bump(counters_.dropped);
      return;
    }

    const DecodeResult result = decoder_.decode(text, update_);
    if (result.status == DecodeStatus::OtherEvent) {
      Counters::bump(counters_.other_events);
      // web-socket-streams.md, "Server Shutdown": "Please establish a new connection as soon
      // as possible to prevent interruption."
      if (text.find("\"serverShutdown\"") != std::string_view::npos) {
        request_reconnect(ReconnectReason::ServerShutdown);
      }
      return;
    }
    // A bad number is in the data: a new snapshot would bring the same number, so resyncing
    // can't help (decision 10). A malformed message means the format changed; that is not
    // fixed by resyncing either.
    if (!result) {
      stop_with(result.status);
      return;
    }

    switch (phase_.load(std::memory_order_relaxed)) {
      case Phase::Connecting:  // a message after Close: ignored, a new connection is coming
      case Phase::Stopped:
        return;
      case Phase::WaitingForFirst:
        // Step 2: "Buffer the events received from the stream. Note the U of the first event
        // you received."
        if (!sequencer_.first_event(update_)) {
          stop_with(DecodeStatus::Malformed);
          return;
        }
        buffer(update_);
        set_phase(Phase::WaitingForSnapshot);
        // Step 3: "Get a depth snapshot".
        want_snapshot_.store(true);
        return;
      case Phase::WaitingForSnapshot:
        buffer(update_);
        return;
      case Phase::Synced:
        apply_live(received);
        return;
    }
  }

  void buffer(const DepthUpdate& update) {
    if (buffered_ == options_.max_buffered) {
      request_reconnect(ReconnectReason::BufferFull);
      return;
    }
    // Old entries are overwritten in place, so their vectors keep their memory.
    if (buffered_ == buffer_.size()) buffer_.emplace_back();
    DepthUpdate& slot = buffer_[buffered_++];
    slot.first_update_id = update.first_update_id;
    slot.final_update_id = update.final_update_id;
    slot.bids.assign(update.bids.begin(), update.bids.end());
    slot.asks.assign(update.asks.begin(), update.asks.end());
  }

  void apply_live(SteadyTime received) {
    switch (sequencer_.on_update(update_)) {
      case UpdateDecision::Apply:
        book_.apply(update_);
        Counters::bump(counters_.applied);
        publish_top();
        // Update latency: from the moment the frame reached on_frame (or a snapshot load in it
        // ended) to now. Network and library time are not in it.
        latency_.add(
            std::chrono::duration_cast<std::chrono::nanoseconds>(clock_.now() - received).count());
        return;
      case UpdateDecision::SkipStale:
        Counters::bump(counters_.skipped);
        return;
      case UpdateDecision::ResyncNeeded:
        // A gap. The connection is fine, so it is kept: the update that showed the gap is the
        // first one of a new buffer, and a new snapshot is fetched.
        start_resync();
        if (!sequencer_.first_event(update_)) {
          stop_with(DecodeStatus::Malformed);
          return;
        }
        buffer(update_);
        return;
      case UpdateDecision::InvalidIds:
      case UpdateDecision::NotReady:  // not possible once synced
        stop_with(DecodeStatus::Malformed);
        return;
    }
  }

  // "Discard your local order book and restart the process from the beginning."
  void start_resync() {
    Counters::bump(counters_.gaps);
    synced_.store(false, std::memory_order_relaxed);
    sequencer_.reset();
    buffered_ = 0;
    set_phase(Phase::WaitingForSnapshot);
    want_snapshot_.store(true);
  }

  // Returns true if it did any work, so the caller can restart its update timer.
  bool take_snapshot() {
    if (!snapshot_ready_.load(std::memory_order_acquire)) return false;
    const SteadyTime started = clock_.now();
    load_snapshot(started);
    return true;
  }

  void load_snapshot(SteadyTime started) {
    if (phase_.load(std::memory_order_relaxed) != Phase::WaitingForSnapshot) {
      snapshot_ready_.store(false, std::memory_order_release);  // not needed any more
      return;
    }
    // Decoded before the slot is released, because the owner may refill it after that.
    const DecodeResult result = decoder_.decode(snapshot_body_, snapshot_);
    snapshot_ready_.store(false, std::memory_order_release);

    if (result.status == DecodeStatus::Malformed) {
      Counters::bump(counters_.snapshot_failures);
      want_snapshot_.store(true);
      return;
    }
    if (!result) {
      stop_with(result.status);
      return;
    }
    switch (sequencer_.on_snapshot(snapshot_)) {
      case SnapshotDecision::Use:
        break;
      case SnapshotDecision::TooOld:
        // Step 4: "If the lastUpdateId from the snapshot is strictly less than the U from
        // step 2, go back to step 3."
        Counters::bump(counters_.stale_snapshots);
        want_snapshot_.store(true);
        return;
      case SnapshotDecision::MissingId:
      case SnapshotDecision::NotReady:  // not possible: an update is buffered
        Counters::bump(counters_.snapshot_failures);
        want_snapshot_.store(true);
        return;
    }
    // Step 6: "Set your local order book to the snapshot."
    book_.apply(snapshot_);
    // Step 7: "Apply the update procedure below to all buffered events".
    for (std::size_t i = 0; i < buffered_; ++i) {
      switch (sequencer_.on_update(buffer_[i])) {
        case UpdateDecision::Apply:
          book_.apply(buffer_[i]);
          Counters::bump(counters_.applied);
          break;
        case UpdateDecision::SkipStale:
          Counters::bump(counters_.skipped);
          break;
        case UpdateDecision::ResyncNeeded:
          restart_from_buffer(i);
          return;
        case UpdateDecision::InvalidIds:
        case UpdateDecision::NotReady:
          stop_with(DecodeStatus::Malformed);
          return;
      }
    }
    buffered_ = 0;
    if (ever_synced_) Counters::bump(counters_.resyncs);
    ever_synced_ = true;
    synced_.store(true, std::memory_order_relaxed);
    set_phase(Phase::Synced);
    snapshot_latency_.add(
        std::chrono::duration_cast<std::chrono::nanoseconds>(clock_.now() - started).count());
    publish_top();
  }

  // A gap inside the buffer: the updates from `first` on become the new buffer.
  void restart_from_buffer(std::size_t first) {
    Counters::bump(counters_.gaps);
    sequencer_.reset();
    for (std::size_t i = first; i < buffered_; ++i) std::swap(buffer_[i - first], buffer_[i]);
    buffered_ -= first;
    if (!sequencer_.first_event(buffer_[0])) {
      stop_with(DecodeStatus::Malformed);
      return;
    }
    want_snapshot_.store(true);
  }

  void publish_top() {
    const auto bid = book_.best_bid();
    const auto ask = book_.best_ask();
    top_.has_bid.store(bid.has_value(), std::memory_order_relaxed);
    top_.has_ask.store(ask.has_value(), std::memory_order_relaxed);
    if (bid) {
      top_.bid_price.store(bid->price, std::memory_order_relaxed);
      top_.bid_quantity.store(bid->quantity, std::memory_order_relaxed);
    }
    if (ask) {
      top_.ask_price.store(ask->price, std::memory_order_relaxed);
      top_.ask_quantity.store(ask->quantity, std::memory_order_relaxed);
    }
  }

  const Options options_;
  const Decoder& decoder_;
  Transport& transport_;
  Http& http_;
  const Clock& clock_;

  // Owner's thread only.
  std::mt19937_64 random_;
  Backoff reconnect_backoff_;
  Backoff snapshot_backoff_;
  bool connected_ = false;
  bool stopped_ = false;
  bool forced_ = false;
  SteadyTime started_at_;
  SteadyTime connected_at_;
  SteadyTime reconnect_at_;
  SteadyTime next_snapshot_at_;

  // Frame thread only.
  B book_;
  Sequencer sequencer_;
  DepthUpdate update_;  // reused for every message, so decoding allocates nothing once warm
  DepthSnapshot snapshot_;
  std::vector<DepthUpdate> buffer_;
  std::size_t buffered_ = 0;
  bool ever_synced_ = false;

  // Between the two threads.
  std::atomic<Phase> phase_{Phase::Connecting};
  std::atomic<bool> synced_{false};
  std::atomic<bool> want_snapshot_{false};
  std::atomic<ReconnectReason> reconnect_reason_{ReconnectReason::None};
  std::atomic<ReconnectReason> last_reason_{ReconnectReason::None};
  std::atomic<std::int64_t> last_frame_ns_{0};
  std::atomic<DecodeStatus> data_error_{DecodeStatus::Ok};
  // The snapshot slot. The owner fills snapshot_body_ only while snapshot_ready_ is false and
  // then sets it with release. The frame thread reads it only after seeing true with acquire,
  // and sets it back to false when done. So the string is never used by both at once.
  std::string snapshot_body_;
  std::atomic<bool> snapshot_ready_{false};

  Counters counters_;
  LatencyHistogram latency_;
  LatencyHistogram snapshot_latency_{10'000};  // 10 µs steps, up to 200 ms
  Top top_;
};

inline const char* to_string(Phase phase) {
  switch (phase) {
    case Phase::Connecting:
      return "connecting";
    case Phase::WaitingForFirst:
      return "waiting for the first update";
    case Phase::WaitingForSnapshot:
      return "waiting for a snapshot";
    case Phase::Synced:
      return "synced";
    case Phase::Stopped:
      return "stopped";
  }
  return "unknown";
}

inline const char* to_string(ReconnectReason reason) {
  switch (reason) {
    case ReconnectReason::None:
      return "none";
    case ReconnectReason::Closed:
      return "connection closed";
    case ReconnectReason::Error:
      return "connection error";
    case ReconnectReason::ServerShutdown:
      return "server shutdown";
    case ReconnectReason::BufferFull:
      return "buffer full";
    case ReconnectReason::Watchdog:
      return "no frames (watchdog)";
    case ReconnectReason::Planned:
      return "planned (24 h limit)";
    case ReconnectReason::Forced:
      return "forced (--force-reconnect-after)";
  }
  return "unknown";
}

}  // namespace orderbook::live
