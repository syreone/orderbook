// Memory of one book on one recorded pair. Counts only, so nothing here is timed.
//   memory_bench <folder> <book>
#include "counting_new.hpp"
// Separate, so that the replaced new comes first.
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <string>
#include <vector>

#include "common.hpp"

namespace {

using namespace orderbook;
using namespace orderbook::bench;

// One value of /proc/self/status, in KiB.
std::uint64_t status_kib(const std::string& name) {
  std::ifstream status("/proc/self/status");
  std::string word;
  std::uint64_t value = 0;
  while (status >> word) {
    if (word == name + ":" && status >> value) return value;
  }
  return 0;
}

// "Clear_refs ... 5: reset the peak resident set size (VmHWM)", proc_pid_clear_refs(5).
void reset_peak_rss() { std::ofstream("/proc/self/clear_refs") << "5"; }

template <Book B>
std::size_t levels(const B& book) {
  return book.bid_count() + book.ask_count();
}

template <Book B>
void replay_memory(const Recording& recording, const Collector& todo) {
  reset_peak_rss();
  const std::uint64_t rss_before = status_kib("VmRSS");
  const std::size_t live_before = live_bytes;
  peak_bytes = live_bytes;

  B book;
  print("empty_bytes", std::uint64_t{live_bytes - live_before + sizeof(B)});
  book.apply(recording.snapshot);
  print("snapshot_bytes", std::uint64_t{live_bytes - live_before + sizeof(B)});
  print("snapshot_levels", std::uint64_t{levels(book)});

  const std::size_t allocations_before = allocations;
  for (const DepthUpdate* update : todo.updates) book.apply(*update);
  const std::size_t made = allocations - allocations_before;

  const std::size_t bytes = live_bytes - live_before + sizeof(B);
  print("end_bytes", std::uint64_t{bytes});
  print("end_levels", std::uint64_t{levels(book)});
  print("end_bytes_per_level", static_cast<double>(bytes) / static_cast<double>(levels(book)));
  print("peak_bytes", std::uint64_t{peak_bytes - live_before + sizeof(B)});
  print("replay_allocations", std::uint64_t{made});
  print("allocations_per_1m_changes",
        static_cast<double>(made) * 1e6 / static_cast<double>(todo.changes));
  print("rss_before_kib", rss_before);
  print("vmhwm_kib", status_kib("VmHWM"));
  print("rss_growth_kib", status_kib("VmHWM") - rss_before);
}

// Adds 100,000 new asks at free prices, 100 per message, then deletes and adds them again.
template <Book B>
void burst(const Recording& recording) {
  B book;
  book.apply(recording.snapshot);
  std::vector<Price> taken;
  book.for_each_ask([&](const Level& level) { taken.push_back(level.price); });

  constexpr std::size_t kMessages = 1000;
  constexpr std::size_t kSize = 100;
  std::vector<DepthUpdate> adds(kMessages);
  std::size_t next_taken = 0;
  Price price = taken.empty() ? 1 : taken.front();
  for (DepthUpdate& update : adds) {
    while (update.asks.size() < kSize) {
      while (next_taken < taken.size() && taken[next_taken] < price) ++next_taken;
      const bool is_taken = next_taken < taken.size() && taken[next_taken] == price;
      if (!is_taken) update.asks.push_back({price, 1});
      ++price;
    }
  }
  std::vector<DepthUpdate> deletes = adds;
  for (DepthUpdate& update : deletes) {
    for (Level& level : update.asks) level.quantity = 0;
  }

  const std::size_t start = allocations;
  std::size_t first = 0;  // adds applied when the first message that allocated was done
  for (std::size_t i = 0; i < kMessages; ++i) {
    book.apply(adds[i]);
    if (first == 0 && allocations > start) first = (i + 1) * kSize;
    if (i + 1 == 10) print("burst_allocations_1k", std::uint64_t{allocations - start});
    if (i + 1 == 100) print("burst_allocations_10k", std::uint64_t{allocations - start});
  }
  print("burst_allocations_100k", std::uint64_t{allocations - start});
  print("burst_first_allocation_by", std::uint64_t{first});
  const std::size_t before_delete = allocations;
  for (const DepthUpdate& update : deletes) book.apply(update);
  print("burst_delete_allocations", std::uint64_t{allocations - before_delete});
  const std::size_t before_again = allocations;
  for (const DepthUpdate& update : adds) book.apply(update);
  print("burst_again_allocations", std::uint64_t{allocations - before_again});
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 3) {
    std::printf("usage: memory_bench <folder> <book>\n");
    return 2;
  }
  Loaded loaded;
  Collector todo;
  if (!load(argv[1], loaded) || !collect(loaded.recording, todo)) return 1;
  loaded.raw = {};
  malloc_trim(0);  // gives the freed text back, so the book's growth shows in the RSS
  return with_book(argv[2], [&]<Book B>() {
    replay_memory<B>(loaded.recording, todo);
    burst<B>(loaded.recording);
    return 0;
  });
}
