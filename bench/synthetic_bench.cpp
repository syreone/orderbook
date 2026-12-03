// Times one book on a made-up book of a chosen size. The positions and kinds of the changes
// are drawn from a recording.
//   synthetic_bench <folder> <book> <levels per side> <changes>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <random>

#include "synthetic.hpp"

namespace {

using namespace orderbook;
using namespace orderbook::bench;

template <Book B>
void run(const DepthSnapshot& snapshot, const std::vector<DepthUpdate>& updates) {
  const std::size_t warm_up = updates.size() / 10;
  {
    B book;
    book.apply(snapshot);
    print("start_levels", std::uint64_t{book.bid_count() + book.ask_count()});
    for (std::size_t i = 0; i < warm_up; ++i) book.apply(updates[i]);
    std::size_t changes = 0;
    const std::uint64_t start = now_ns();
    for (std::size_t i = warm_up; i < updates.size(); ++i) {
      book.apply(updates[i]);
      keep(book);
    }
    const auto taken = static_cast<double>(now_ns() - start);
    for (std::size_t i = warm_up; i < updates.size(); ++i) {
      changes += updates[i].bids.size() + updates[i].asks.size();
    }
    print("ns_per_change", taken / static_cast<double>(changes));
    print("end_levels", std::uint64_t{book.bid_count() + book.ask_count()});
    print("checksum", checksum(book));
  }
  B book;
  book.apply(snapshot);
  Samples samples;
  samples.reserve(updates.size());
  for (std::size_t i = 0; i < updates.size(); ++i) {
    const std::uint64_t start = now_ns();
    book.apply(updates[i]);
    const std::uint64_t end = now_ns();
    keep(book);
    if (i >= warm_up) samples.add(end - start);
  }
  samples.print("apply");
}

}  // namespace

int main(int argc, char** argv) {
  const std::size_t levels = argc == 5 ? positive(argv[3]) : 0;
  const std::size_t changes = argc == 5 ? positive(argv[4]) : 0;
  if (levels == 0 || changes == 0) {
    std::printf("usage: synthetic_bench <folder> <book> <levels per side> <changes>\n");
    return 2;
  }
  Loaded loaded;
  Market market;
  if (!load(argv[1], loaded) || !learn(loaded.recording, market)) return 1;
  loaded = {};
  std::mt19937_64 random(20261203);  // fixed, so every book gets the same input
  SyntheticBook book = make_book(market, levels, random);
  const auto updates = make_updates(market, book, levels, changes, random);
  print_timer_overhead();
  return with_book(argv[2], [&]<Book B>() {
    run<B>(book.snapshot, updates);
    return 0;
  });
}
