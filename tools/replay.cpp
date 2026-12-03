// Replays one recorded pair through every book and checks the results.
//   replay data/<start time>/<PAIR>
#include "orderbook/replay.hpp"

#include <cstddef>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "ladder_stats.hpp"
#include "orderbook/ladder_book.hpp"
#include "orderbook/map_book.hpp"
#include "orderbook/pool_map_book.hpp"
#include "orderbook/simdjson_decoder.hpp"
#include "orderbook/vector_book.hpp"

namespace {

using namespace orderbook;

struct Checker {
  explicit Checker(const Recording& source) : recording(source) {}

  template <Book B>
  void before(const B&, const DepthUpdate&) {}

  template <Book B>
  void after(const B& book, const DepthUpdate& update) {
    const auto bid = book.best_bid();
    const auto ask = book.best_ask();
    if (bid && ask && bid->price >= ask->price) ++crossed;
    for (std::size_t i = 0; i < recording.checks.size(); ++i) {
      const DepthSnapshot& check = recording.checks[i];
      // Only equal ids describe the same moment.
      if (!check.last_update_id || check.last_update_id != update.final_update_id) continue;
      ++compared;
      if (matches_snapshot(book, recording.snapshot, check)) continue;
      ++different;
      std::printf("check_%zu.json differs from the book\n", i + 1);
    }
  }

  const Recording& recording;
  std::size_t crossed = 0;
  std::size_t compared = 0;
  std::size_t different = 0;
};

// The final book.
struct Levels {
  std::vector<Level> bids;
  std::vector<Level> asks;
};

template <Book B>
bool check_book(const char* name, const Recording& recording, Levels& out) {
  std::printf("%s\n", name);
  B book;
  Checker checker(recording);
  const ReplayResult result = replay(recording, book, checker);
  std::printf("  updates: %zu applied, %zu skipped, %zu in the file\n", result.applied,
              result.skipped, recording.updates.size());
  switch (result.status) {
    case ReplayStatus::Finished:
      break;
    case ReplayStatus::SnapshotRejected:
      std::printf("  error: the snapshot does not fit the first update\n");
      return false;
    case ReplayStatus::Gap:
      std::printf("  error: gap at updates.jsonl line %zu\n", result.line);
      return false;
    case ReplayStatus::InvalidIds:
      std::printf("  error: invalid ids at updates.jsonl line %zu\n", result.line);
      return false;
  }
  std::printf("  final depth: %zu bids, %zu asks\n", book.bid_count(), book.ask_count());
  std::printf("  moments with best bid >= best ask: %zu\n", checker.crossed);
  if (checker.compared == 0) {
    std::printf("  later snapshots: NOT CHECKED, no id matched (%zu recorded)\n",
                recording.checks.size());
  } else {
    std::printf("  later snapshots: %zu of %zu had a matching id, %zu differed\n", checker.compared,
                recording.checks.size(), checker.different);
  }
  book.for_each_bid([&](const Level& level) { out.bids.push_back(level); });
  book.for_each_ask([&](const Level& level) { out.asks.push_back(level); });
  return checker.different == 0 && checker.crossed == 0;
}

void print_ladder(const Recording& recording) {
  LadderBook<> book;
  LadderStats stats;
  replay(recording, book, stats);
  const auto& bids = book.bid_side();
  const auto& asks = book.ask_side();
  std::printf("ladder, bids / asks\n");
  std::printf("  recentres: %zu / %zu\n", bids.recentres(), asks.recentres());
  std::printf("  updates handled by the fallback: %.1f%% / %.1f%%\n", stats.bid_fallback_percent(),
              stats.ask_fallback_percent());
  std::printf("  fallback levels at the end: %zu of %zu / %zu of %zu\n", bids.fallback_size(),
              bids.size(), asks.fallback_size(), asks.size());
}

int run(const char* folder) {
  RawRecording raw;
  Recording recording;
  SymbolSpec spec;
  auto error = read_recording(folder, raw);
  if (!error) error = read_symbol_spec(folder, spec);
  if (!error) error = decode_recording(SimdjsonDecoder(spec), raw, recording);
  if (error) {
    std::printf("error: %s\n", error->c_str());
    return 1;
  }

  Levels map_levels;
  bool good = check_book<MapBook>("MapBook", recording, map_levels);
  for (const auto& [name, check] : {std::pair{"PoolMapBook", &check_book<PoolMapBook>},
                                    std::pair{"VectorBook", &check_book<VectorBook>},
                                    std::pair{"LadderBook", &check_book<LadderBook<>>}}) {
    Levels levels;
    if (!check(name, recording, levels)) good = false;
    const bool same = levels.bids == map_levels.bids && levels.asks == map_levels.asks;
    std::printf("  final levels equal to MapBook's: %s\n", same ? "yes" : "NO");
    if (!same) good = false;
  }
  if (good) print_ladder(recording);
  return good ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 2) {
    std::printf("usage: replay <folder of one recorded pair>\n");
    return 2;
  }
  return run(argv[1]);
}
