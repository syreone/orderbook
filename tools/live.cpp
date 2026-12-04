// Follows one pair's book live from Binance and prints its state once a second.
//
//   live <SYMBOL> [--drop-message N] [--force-reconnect-after S] [--duration S]
//
// --drop-message N skips the N-th depth message on purpose, so that a run shows a gap being
// found and repaired. --force-reconnect-after S drops the connection once after S seconds, to
// show a reconnect and its full resync. --duration S stops after S seconds; without it, Ctrl+C
// stops.
// Only public market data: no API key. docs/decisions.md, decisions 20 to 22.

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <random>
#include <string>
#include <string_view>
#include <thread>

#include "orderbook/ladder_book.hpp"
#include "orderbook/live/ix_transport.hpp"
#include "orderbook/live/live_client.hpp"
#include "orderbook/recording.hpp"
#include "orderbook/simdjson_decoder.hpp"

namespace {

using namespace orderbook;
using namespace orderbook::live;

volatile std::sig_atomic_t g_stop = 0;

extern "C" void on_signal(int /*signal*/) { g_stop = 1; }

int usage() {
  std::fprintf(stderr,
               "usage: live <SYMBOL> [--drop-message N] [--force-reconnect-after S] "
               "[--duration S]\n");
  return 1;
}

bool parse_count(const char* text, std::uint64_t& out) {
  char* end = nullptr;
  const unsigned long long value = std::strtoull(text, &end, 10);
  if (end == text || *end != '\0') return false;
  out = value;
  return true;
}

// A number of units of `unit` (in 10^-8), printed with as many decimals as the unit needs.
std::string format_units(std::int64_t count, std::int64_t unit) {
  const std::int64_t value = count * unit;  // fits: the decoder checked count * unit
  int decimals = 8;
  for (std::int64_t u = unit; decimals > 0 && u % 10 == 0; u /= 10) --decimals;
  std::string digits = std::to_string(value < 0 ? -value : value);
  if (digits.size() <= 8) digits.insert(0, 9 - digits.size(), '0');
  std::string whole = digits.substr(0, digits.size() - 8);
  std::string fraction = digits.substr(digits.size() - 8, static_cast<std::size_t>(decimals));
  return (value < 0 ? "-" : "") + whole + (decimals > 0 ? "." + fraction : "");
}

double micros(std::int64_t ns) { return static_cast<double>(ns) / 1000.0; }

template <class Client>
void print_status(const Client& client, const SymbolSpec& spec, double elapsed) {
  const Counters& c = client.counters();
  const Top& top = client.top();
  const LatencyHistogram& latency = client.latency();
  std::printf("[%5.0fs] %-8s", elapsed, client.phase() == Phase::Synced ? "synced" : "syncing");
  if (top.has_bid.load() && top.has_ask.load()) {
    const std::int64_t bid = top.bid_price.load();
    const std::int64_t ask = top.ask_price.load();
    std::printf(" bid %s (%s) ask %s (%s) spread %s", format_units(bid, spec.tick_size).c_str(),
                format_units(top.bid_quantity.load(), spec.quantity_unit()).c_str(),
                format_units(ask, spec.tick_size).c_str(),
                format_units(top.ask_quantity.load(), spec.quantity_unit()).c_str(),
                format_units(ask - bid, spec.tick_size).c_str());
  }
  std::printf(
      " | msgs %llu gaps %llu resyncs %llu reconnects %llu data errors %llu"
      " | update p50 %.1f p99 %.1f max %.1f us | snapshot max %.2f ms\n",
      static_cast<unsigned long long>(c.messages.load()),
      static_cast<unsigned long long>(c.gaps.load()),
      static_cast<unsigned long long>(c.resyncs.load()),
      static_cast<unsigned long long>(c.reconnects.load()),
      static_cast<unsigned long long>(c.data_errors.load()), micros(latency.percentile_ns(0.50)),
      micros(latency.percentile_ns(0.99)), micros(latency.max_ns()),
      micros(client.snapshot_latency().max_ns()) / 1000.0);
  std::fflush(stdout);
}

template <class Client>
void print_summary(const Client& client) {
  const Counters& c = client.counters();
  const LatencyHistogram& latency = client.latency();
  std::printf(
      "summary: messages %llu applied %llu skipped %llu pings %llu dropped %llu gaps %llu "
      "resyncs %llu reconnects %llu data errors %llu other events %llu snapshots %llu "
      "stale snapshots %llu snapshot failures %llu used weight %lld\n",
      static_cast<unsigned long long>(c.messages.load()),
      static_cast<unsigned long long>(c.applied.load()),
      static_cast<unsigned long long>(c.skipped.load()),
      static_cast<unsigned long long>(c.pings.load()),
      static_cast<unsigned long long>(c.dropped.load()),
      static_cast<unsigned long long>(c.gaps.load()),
      static_cast<unsigned long long>(c.resyncs.load()),
      static_cast<unsigned long long>(c.reconnects.load()),
      static_cast<unsigned long long>(c.data_errors.load()),
      static_cast<unsigned long long>(c.other_events.load()),
      static_cast<unsigned long long>(c.snapshots.load()),
      static_cast<unsigned long long>(c.stale_snapshots.load()),
      static_cast<unsigned long long>(c.snapshot_failures.load()),
      static_cast<long long>(c.used_weight.load()));
  std::printf(
      "update latency (callback entry to after apply, %llu updates): p50 %.1f p99 %.1f max %.1f "
      "us\n",
      static_cast<unsigned long long>(latency.count()), micros(latency.percentile_ns(0.50)),
      micros(latency.percentile_ns(0.99)), micros(latency.max_ns()));
  const LatencyHistogram& snapshot = client.snapshot_latency();
  std::printf("snapshot apply (decode, load, buffered updates; %llu syncs): p50 %.2f max %.2f ms\n",
              static_cast<unsigned long long>(snapshot.count()),
              micros(snapshot.percentile_ns(0.50)) / 1000.0, micros(snapshot.max_ns()) / 1000.0);
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) return usage();
  Options options;
  options.symbol = argv[1];
  std::uint64_t duration_s = 0;
  for (int i = 2; i < argc; ++i) {
    const std::string_view flag = argv[i];
    if (i + 1 >= argc) return usage();
    std::uint64_t value = 0;
    if (!parse_count(argv[++i], value)) return usage();
    if (flag == "--drop-message") {
      options.drop_message = value;
    } else if (flag == "--force-reconnect-after") {
      options.force_reconnect_after = std::chrono::seconds(value);
    } else if (flag == "--duration") {
      duration_s = value;
    } else {
      return usage();
    }
  }
  options.seed = std::random_device{}();

  // The pair's tick and step, and the weight limit, from exchangeInfo (weight 20).
  IxHttp http;
  const HttpResult info = http.get(options.rest_base + "exchangeInfo?symbol=" + options.symbol);
  if (info.status != 200) {
    std::fprintf(stderr, "error: exchangeInfo failed: HTTP %d %s %s\n", info.status,
                 info.error.c_str(), info.body.c_str());
    return 1;
  }
  SymbolSpec spec;
  if (const auto error = parse_symbol_spec(info.body, spec)) {
    std::fprintf(stderr, "error: %s\n", error->c_str());
    return 1;
  }
  const auto weight = parse_weight_per_minute(info.body);
  // Without a listed limit, one snapshot a minute: slow, but it can't break a limit.
  options.snapshot_interval = snapshot_interval_for(weight.value_or(0), options.snapshot_weight);
  std::printf(
      "%s: tick %s, quantity unit %s, weight limit %lld/min, a snapshot at most every %lld ms\n",
      options.symbol.c_str(), format_units(1, spec.tick_size).c_str(),
      format_units(1, spec.quantity_unit()).c_str(), static_cast<long long>(weight.value_or(-1)),
      static_cast<long long>(options.snapshot_interval.count()));

  std::signal(SIGINT, on_signal);
  std::signal(SIGTERM, on_signal);

  const SimdjsonDecoder decoder(spec);
  IxTransport transport;
  SteadyClock clock;
  // The default book and decoder (decisions 17 and 18). On the heap: the ladder is 4.5 MB.
  const auto owned =
      std::make_unique<LiveClient<LadderBook<18>>>(options, decoder, transport, http, clock);
  auto& client = *owned;

  const auto start = std::chrono::steady_clock::now();
  auto next_print = start + std::chrono::seconds(1);
  ReconnectReason last_reason = ReconnectReason::None;
  std::uint64_t last_reconnects = 0;
  while (g_stop == 0 && !client.stopped()) {
    client.step();
    const auto now = std::chrono::steady_clock::now();
    const double elapsed = std::chrono::duration<double>(now - start).count();
    if (client.counters().reconnects.load() != last_reconnects) {
      last_reconnects = client.counters().reconnects.load();
      last_reason = client.last_reconnect_reason();
      std::printf("reconnecting: %s\n", to_string(last_reason));
    }
    if (now >= next_print) {
      print_status(client, spec, elapsed);
      // A snapshot fetch blocks this thread for a second or two. The lines it missed are
      // skipped, not printed in a burst.
      next_print += std::chrono::seconds(1);
      if (next_print <= now) next_print = now + std::chrono::seconds(1);
    }
    if (duration_s != 0 && elapsed >= static_cast<double>(duration_s)) break;
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }

  const bool data_error = client.phase() == Phase::Stopped;
  client.shutdown();
  print_summary(client);
  if (data_error) {
    std::fprintf(stderr,
                 "error: %s stopped: %s. A new snapshot would bring the same number, "
                 "so the pair is not followed any further.\n",
                 options.symbol.c_str(), to_string(client.data_error()));
    return 2;
  }
  return 0;
}
