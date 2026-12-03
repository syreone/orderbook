// Replays one recorded pair through the baseline book and checks the result.
//   replay data/<start time>/<PAIR>
#include "orderbook/replay.hpp"

#include <cstddef>
#include <cstdio>
#include <string>

#include "orderbook/map_book.hpp"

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

int run(const char* folder) {
  RawRecording raw;
  Recording recording;
  auto error = read_recording(folder, raw);
  if (!error) error = decode_recording(JsonDecoder{}, raw, recording);
  if (error) {
    std::printf("error: %s\n", error->c_str());
    return 1;
  }

  MapBook book;
  Checker checker(recording);
  const ReplayResult result = replay(recording, book, checker);
  std::printf("updates: %zu applied, %zu skipped, %zu in the file\n", result.applied,
              result.skipped, recording.updates.size());
  switch (result.status) {
    case ReplayStatus::Finished:
      break;
    case ReplayStatus::SnapshotRejected:
      std::printf("error: the snapshot does not fit the first update\n");
      return 1;
    case ReplayStatus::Gap:
      std::printf("error: gap at updates.jsonl line %zu\n", result.line);
      return 1;
    case ReplayStatus::InvalidIds:
      std::printf("error: invalid ids at updates.jsonl line %zu\n", result.line);
      return 1;
  }
  std::printf("final depth: %zu bids, %zu asks\n", book.bid_count(), book.ask_count());
  std::printf("moments with best bid >= best ask: %zu\n", checker.crossed);
  if (checker.compared == 0) {
    std::printf("later snapshots: NOT CHECKED, no id matched (%zu recorded)\n",
                recording.checks.size());
  } else {
    std::printf("later snapshots: %zu of %zu had a matching id, %zu differed\n", checker.compared,
                recording.checks.size(), checker.different);
  }
  return checker.different == 0 && checker.crossed == 0 ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 2) {
    std::printf("usage: replay <folder of one recorded pair>\n");
    return 2;
  }
  return run(argv[1]);
}
