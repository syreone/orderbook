// Describes how the market behaved in one recorded pair. It measures no speed.
//   measure data/<start time>/<PAIR>
#include <cinttypes>
#include <cstdio>
#include <string>

#include "ladder_stats.hpp"
#include "market_stats.hpp"
#include "orderbook/ladder_book.hpp"
#include "orderbook/map_book.hpp"
#include "orderbook/replay.hpp"
#include "orderbook/simdjson_decoder.hpp"

namespace {

using namespace orderbook;

double percent(std::size_t part, std::size_t whole) {
  return whole == 0 ? 0 : 100.0 * static_cast<double>(part) / static_cast<double>(whole);
}

void print(const char* name, const Counts& counts) {
  std::printf("  %-18s p50 %" PRId64 "  p90 %" PRId64 "  p99 %" PRId64 "  max %" PRId64 "\n", name,
              counts.percentile(50), counts.percentile(90), counts.percentile(99),
              counts.percentile(100));
}

void print(const char* name, const SideStats& side) {
  const std::size_t total = side.added + side.changed + side.deleted + side.deleted_missing;
  std::printf("%s: %zu level changes\n", name, total);
  std::printf("  added %.1f%%  changed %.1f%%  deleted %.1f%%  deleted but missing %.1f%%\n",
              percent(side.added, total), percent(side.changed, total),
              percent(side.deleted, total), percent(side.deleted_missing, total));
  std::printf("  new best price %.1f%%\n", percent(side.new_best, total));
  std::printf("  deleted but missing, better than the best %.1f%%\n",
              percent(side.missing_better, total));
  std::printf("  levels better than it: none %.1f%%  <10 %.1f%%  <100 %.1f%%  <1000 %.1f%%\n",
              side.levels_away.percent_below(1), side.levels_away.percent_below(10),
              side.levels_away.percent_below(100), side.levels_away.percent_below(1000));
  print("levels away", side.levels_away);
  print("ticks away", side.ticks_away);
  std::printf("  depth              min %" PRId64 "  p50 %" PRId64 "  max %" PRId64 "\n",
              side.depth.percentile(0), side.depth.percentile(50), side.depth.percentile(100));
}

// Replays one ladder with 2^WindowBits ticks per side.
template <int WindowBits>
void print_window(const Recording& recording) {
  LadderBook<WindowBits> book;
  LadderStats stats;
  replay(recording, book, stats);
  LadderBook<WindowBits> again;
  MoveStats moves;
  replay(recording, again, moves);
  std::printf("  %8zu  %13.1f%% %13.1f%%  %9zu %9zu  %12.1f\n", std::size_t{1} << WindowBits,
              100 - stats.bid_fallback_percent(), 100 - stats.ask_fallback_percent(),
              book.bid_side().recentres(), book.ask_side().recentres(), moves.back_per_change());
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

  MapBook book;
  MarketStats stats;
  const ReplayResult result = replay(recording, book, stats);
  if (result.status != ReplayStatus::Finished) {
    std::printf("error: the replay stopped early, run the replay tool for details\n");
    return 1;
  }
  std::printf("messages applied: %zu\n", result.applied);
  std::printf("levels per message   p50 %" PRId64 "  p99 %" PRId64 "  max %" PRId64 "\n",
              stats.levels_per_message.percentile(50), stats.levels_per_message.percentile(99),
              stats.levels_per_message.percentile(100));
  print("bids", stats.bids);
  print("asks", stats.asks);
  std::printf("ladder windows, bids / asks\n");
  std::printf(
      "     ticks  updates inside the window      recentres  fallback levels moved per change\n");
  print_window<10>(recording);
  print_window<13>(recording);
  print_window<15>(recording);
  print_window<16>(recording);
  print_window<17>(recording);
  print_window<18>(recording);
  print_window<19>(recording);
  print_window<20>(recording);

  MapBook vector_like;
  MoveStats moves;
  replay(recording, vector_like, moves);
  std::printf("levels a sorted vector moves per change: best at back %.1f, best in front %.1f\n",
              moves.back_per_change(), moves.front_per_change());
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 2) {
    std::printf("usage: measure <folder of one recorded pair>\n");
    return 2;
  }
  return run(argv[1]);
}
