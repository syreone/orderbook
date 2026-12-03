#pragma once

#include <algorithm>
#include <chrono>
#include <cinttypes>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <numeric>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "orderbook/ladder_book.hpp"
#include "orderbook/map_book.hpp"
#include "orderbook/pool_map_book.hpp"
#include "orderbook/recording.hpp"
#include "orderbook/replay.hpp"
#include "orderbook/simdjson_decoder.hpp"
#include "orderbook/vector_book.hpp"
#include "sort_load_book.hpp"

namespace orderbook::bench {

// Every program prints "name,value" lines. run_all.py turns them into CSV files.
inline void print(const char* name, double value) { std::printf("%s,%.3f\n", name, value); }
inline void print(const char* name, std::uint64_t value) {
  std::printf("%s,%" PRIu64 "\n", name, value);
}

// steady_clock on Linux reads the CPU's time counter without a system call.
inline std::uint64_t now_ns() {
  const auto time = std::chrono::steady_clock::now().time_since_epoch();
  return static_cast<std::uint64_t>(
      std::chrono::duration_cast<std::chrono::nanoseconds>(time).count());
}

// Keeps the compiler from dropping work whose result nobody reads.
template <class T>
void keep(const T& value) {
  asm volatile("" : : "r"(&value) : "memory");
}

// Nearest rank, the same rule as tools/market_stats.hpp.
class Samples {
 public:
  void reserve(std::size_t count) { values_.reserve(count); }
  void add(std::uint64_t value) { values_.push_back(value); }

  void print(const std::string& name) {
    std::sort(values_.begin(), values_.end());
    if (values_.empty()) return;
    for (const auto& [suffix, percent] :
         {std::pair{"_p50_ns", 50.0}, {"_p99_ns", 99.0}, {"_p999_ns", 99.9}, {"_max_ns", 100.0}}) {
      const double wanted = percent / 100.0 * static_cast<double>(values_.size());
      auto rank = static_cast<std::size_t>(wanted);
      if (static_cast<double>(rank) < wanted) ++rank;
      bench::print((name + suffix).c_str(), values_[std::max<std::size_t>(rank, 1) - 1]);
    }
    const auto sum = static_cast<double>(std::accumulate(values_.begin(), values_.end(), 0ULL));
    bench::print((name + "_mean_ns").c_str(), sum / static_cast<double>(values_.size()));
    bench::print((name + "_samples").c_str(), std::uint64_t{values_.size()});
  }

 private:
  std::vector<std::uint64_t> values_;
};

// The cost of reading the clock twice, which is inside every latency sample.
inline void print_timer_overhead() {
  Samples samples;
  constexpr int kCount = 200'000;
  samples.reserve(kCount);
  for (int i = 0; i < kCount; ++i) {
    const std::uint64_t start = now_ns();
    samples.add(now_ns() - start);
  }
  samples.print("timer");
}

struct Loaded {
  RawRecording raw;
  Recording recording;
  SymbolSpec spec;
};

inline bool load(const char* folder, Loaded& out) {
  auto error = read_recording(folder, out.raw);
  if (!error) error = read_symbol_spec(folder, out.spec);
  if (!error) error = decode_recording(JsonDecoder(out.spec), out.raw, out.recording);
  if (error) std::fprintf(stderr, "error: %s\n", error->c_str());
  return !error;
}

// The updates that belong after the snapshot, so timed loops need no sequence checks.
struct Collector {
  template <Book B>
  void before(const B&, const DepthUpdate&) {}
  template <Book B>
  void after(const B&, const DepthUpdate& update) {
    updates.push_back(&update);
    changes += update.bids.size() + update.asks.size();
  }
  std::vector<const DepthUpdate*> updates;
  std::size_t changes = 0;
};

inline bool collect(const Recording& recording, Collector& out) {
  MapBook book;
  const bool good = replay(recording, book, out).status == ReplayStatus::Finished;
  if (!good) std::fprintf(stderr, "error: the replay stopped early\n");
  return good && !out.updates.empty();
}

// The same for equal books. run_all.py checks that all books end the same.
template <Book B>
std::uint64_t checksum(const B& book) {
  std::uint64_t hash = 14695981039346656037U;  // FNV-1a, 64 bits
  const auto mix = [&](const Level& level) {
    for (const std::int64_t value : {level.price, level.quantity}) {
      hash = (hash ^ static_cast<std::uint64_t>(value)) * 1099511628211U;
    }
  };
  book.for_each_bid(mix);
  book.for_each_ask(mix);
  return hash >> 16;  // fits exactly in a double, so spreadsheets keep it
}

// Calls run.operator()<Book>() for the named book. Returns 2 for an unknown name.
template <class Run>
int with_book(std::string_view name, Run run) {
  if (name == "map") return run.template operator()<MapBook>();
  if (name == "pool") return run.template operator()<PoolMapBook>();
  if (name == "vector") return run.template operator()<VectorBook>();
  if (name == "vector_front") return run.template operator()<VectorFrontBook>();
  if (name == "vector_sort_load") return run.template operator()<SortLoadBook>();
  if (name == "ladder") return run.template operator()<LadderBook<16>>();  // as in results/
  if (name == "ladder13") return run.template operator()<LadderBook<13>>();
  if (name == "ladder15") return run.template operator()<LadderBook<15>>();
  if (name == "ladder17") return run.template operator()<LadderBook<17>>();
  if (name == "ladder18") return run.template operator()<LadderBook<18>>();
  if (name == "ladder19") return run.template operator()<LadderBook<19>>();
  if (name == "ladder20") return run.template operator()<LadderBook<20>>();
  std::fprintf(stderr, "unknown book\n");
  return 2;
}

// A whole number above 0, or 0 if the text is something else.
inline std::size_t positive(const char* text) {
  std::size_t value = 0;
  for (const char* c = text; *c != '\0'; ++c) {
    if (*c < '0' || *c > '9' || value > 100'000'000) return 0;
    value = value * 10 + static_cast<std::size_t>(*c - '0');
  }
  return value;
}

}  // namespace orderbook::bench
