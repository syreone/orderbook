// Times one book on one recorded pair. Messages are decoded beforehand.
//   replay_bench <folder> <book> latency|cold|throughput|load|pipeline <passes>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace {

using namespace orderbook;
using namespace orderbook::bench;

// Reading this much pushes the book out of every cache. The L3 here has 24 MiB.
class CacheFlusher {
 public:
  void flush() {
    for (std::size_t i = 0; i < memory_.size(); i += 64) ++memory_[i];
    keep(memory_);
  }

 private:
  std::vector<std::uint8_t> memory_ = std::vector<std::uint8_t>(std::size_t{64} * 1024 * 1024);
};

// Live, the decoder has just written the message, so only the book may be cold.
void warm(const DepthUpdate& update) {
  std::int64_t sum = 0;
  for (const Level& level : update.bids) sum += level.price + level.quantity;
  for (const Level& level : update.asks) sum += level.price + level.quantity;
  keep(sum);
}

template <Book B>
void latency(const Recording& recording, const Collector& todo, std::size_t passes) {
  B book;
  Samples samples;
  samples.reserve(passes * todo.updates.size());
  // Pass 0 is a warm-up and is not counted.
  for (std::size_t pass = 0; pass <= passes; ++pass) {
    book.apply(recording.snapshot);
    for (const DepthUpdate* update : todo.updates) {
      const std::uint64_t start = now_ns();
      book.apply(*update);
      const std::uint64_t end = now_ns();
      keep(book);
      if (pass > 0) samples.add(end - start);
    }
  }
  samples.print("apply");
  print("checksum", checksum(book));
}

// Empties the caches before 1000 messages spread over the recording.
template <Book B>
void cold(const Recording& recording, const Collector& todo) {
  B book;
  CacheFlusher flusher;
  Samples samples;
  const std::size_t every = todo.updates.size() / 1000 + 1;
  book.apply(recording.snapshot);
  for (std::size_t i = 0; i < todo.updates.size(); ++i) {
    const DepthUpdate& update = *todo.updates[i];
    if (i % every != 0) {
      book.apply(update);
      continue;
    }
    flusher.flush();
    warm(update);
    now_ns();  // the clock's own code and data are warm in practice too
    const std::uint64_t start = now_ns();
    book.apply(update);
    const std::uint64_t end = now_ns();
    samples.add(end - start);
  }
  samples.print("apply");
  print("checksum", checksum(book));
}

template <Book B>
void throughput(const Recording& recording, const Collector& todo, std::size_t passes) {
  B book;
  std::uint64_t total = 0;
  for (std::size_t pass = 0; pass < passes; ++pass) {
    book.apply(recording.snapshot);
    const std::uint64_t start = now_ns();
    for (const DepthUpdate* update : todo.updates) {
      book.apply(*update);
      keep(book);
    }
    total += now_ns() - start;
  }
  const double seconds = static_cast<double>(total) / 1e9;
  const auto count = static_cast<double>(passes);
  print("messages_per_s", count * static_cast<double>(todo.updates.size()) / seconds);
  print("changes_per_s", count * static_cast<double>(todo.changes) / seconds);
  print("ns_per_change", seconds * 1e9 / count / static_cast<double>(todo.changes));
  print("changes", std::uint64_t{todo.changes});
  print("checksum", checksum(book));
}

// From JSON text to an updated book: simdjson decodes each message into the same object,
// then the book applies it. This is the work of a live client without the network.
template <Book B>
void pipeline(const Loaded& loaded, const Collector& todo, std::size_t passes) {
  const SimdjsonDecoder decoder(loaded.spec);
  B book;
  DepthUpdate update;
  Samples decode;
  Samples apply;
  Samples both;
  for (Samples* samples : {&decode, &apply, &both}) samples->reserve(passes * todo.updates.size());
  const DepthUpdate* const first = loaded.recording.updates.data();
  // Pass 0 is a warm-up and is not counted.
  for (std::size_t pass = 0; pass <= passes; ++pass) {
    book.apply(loaded.recording.snapshot);
    for (const DepthUpdate* known : todo.updates) {
      const std::string& text = loaded.raw.updates[static_cast<std::size_t>(known - first)];
      const std::uint64_t start = now_ns();
      const bool good = static_cast<bool>(decoder.decode(text, update));
      const std::uint64_t middle = now_ns();
      if (good) book.apply(update);
      const std::uint64_t end = now_ns();
      keep(book);
      if (pass == 0) continue;
      decode.add(middle - start);
      apply.add(end - middle);
      both.add(end - start);
    }
  }
  decode.print("decode");
  apply.print("apply");
  both.print("both");
  print("checksum", checksum(book));
}

// Time to load a real snapshot. "new" also builds the empty book; "again" replaces the levels
// of a used book, as a resync does.
template <Book B>
void load_snapshot(const Recording& recording, const Collector& todo, std::size_t passes) {
  Samples fresh;
  fresh.reserve(passes);
  for (std::size_t pass = 0; pass < passes; ++pass) {
    const std::uint64_t start = now_ns();
    B book;
    book.apply(recording.snapshot);
    const std::uint64_t end = now_ns();
    keep(book);
    fresh.add(end - start);
  }
  fresh.print("load_new");

  // The whole recording first, so the book has the memory of a book that was in use.
  B book;
  book.apply(recording.snapshot);
  for (const DepthUpdate* update : todo.updates) book.apply(*update);
  std::vector<const DepthSnapshot*> snapshots{&recording.snapshot};
  for (const DepthSnapshot& check : recording.checks) snapshots.push_back(&check);
  Samples again;
  again.reserve(passes);
  for (std::size_t pass = 0; pass < passes; ++pass) {
    const DepthSnapshot& snapshot = *snapshots[pass % snapshots.size()];
    const std::uint64_t start = now_ns();
    book.apply(snapshot);
    const std::uint64_t end = now_ns();
    keep(book);
    again.add(end - start);
  }
  again.print("load_again");
  print("snapshot_levels",
        std::uint64_t{recording.snapshot.bids.size() + recording.snapshot.asks.size()});
  book.apply(recording.snapshot);
  print("checksum", checksum(book));
}

}  // namespace

int main(int argc, char** argv) {
  const std::string_view mode = argc == 5 ? argv[3] : "";
  const std::size_t passes = argc == 5 ? positive(argv[4]) : 0;
  const bool known = mode == "latency" || mode == "cold" || mode == "throughput" ||
                     mode == "load" || mode == "pipeline";
  if (passes == 0 || !known) {
    std::printf(
        "usage: replay_bench <folder> <book> latency|cold|throughput|load|pipeline <passes>\n");
    return 2;
  }
  Loaded loaded;
  Collector todo;
  if (!load(argv[1], loaded) || !collect(loaded.recording, todo)) return 1;
  return with_book(argv[2], [&]<Book B>() {
    if (mode == "throughput") {
      throughput<B>(loaded.recording, todo, passes);
      return 0;
    }
    print_timer_overhead();
    if (mode == "latency") latency<B>(loaded.recording, todo, passes);
    if (mode == "pipeline") pipeline<B>(loaded, todo, passes);
    if (mode == "load") load_snapshot<B>(loaded.recording, todo, passes);
    if (mode == "cold") cold<B>(loaded.recording, todo);
    return 0;
  });
}
