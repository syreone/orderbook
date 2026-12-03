// One operation at a time, over and over on a 10,000 level book, so everything is in cache.
// That is the best case for every book.
//   micro_bench <folder> <book> [Google Benchmark options]
#include <benchmark/benchmark.h>

#include <cstddef>
#include <random>
#include <string>

#include "synthetic.hpp"

namespace {

using namespace orderbook;
using namespace orderbook::bench;

constexpr std::size_t kLevels = 10'000;

template <Book B>
void best_price(benchmark::State& state, const SyntheticBook* data) {
  B book;
  book.apply(data->snapshot);
  for (auto step : state) {
    benchmark::DoNotOptimize(book);  // the book may have changed
    benchmark::DoNotOptimize(book.best_bid());
    benchmark::DoNotOptimize(book.best_ask());
  }
}

template <Book B>
void update_top(benchmark::State& state, const SyntheticBook* data) {
  B book;
  book.apply(data->snapshot);
  DepthUpdate update;
  update.asks.push_back(data->snapshot.asks.front());
  for (auto step : state) {
    ++update.asks[0].quantity;
    book.apply(update);
    benchmark::ClobberMemory();
  }
}

// One step adds a new ask with `depth` better ones, then deletes it.
template <Book B>
void add_delete(benchmark::State& state, const SyntheticBook* data) {
  B book;
  book.apply(data->snapshot);
  const auto depth = static_cast<std::size_t>(state.range(0));
  // Even places are used and odd ones free, so place 2d - 1 has d better levels.
  DepthUpdate add;
  add.asks.push_back({data->sides[0].prices[depth * 2 - 1], 5});
  DepthUpdate remove = add;
  remove.asks[0].quantity = 0;
  for (auto step : state) {
    book.apply(add);
    benchmark::ClobberMemory();
    book.apply(remove);
    benchmark::ClobberMemory();
  }
}

}  // namespace

int main(int argc, char** argv) {
  benchmark::Initialize(&argc, argv);
  if (argc != 3) {
    std::printf("usage: micro_bench <folder> <book> [Google Benchmark options]\n");
    return 2;
  }
  Loaded loaded;
  Market market;
  if (!load(argv[1], loaded) || !learn(loaded.recording, market)) return 1;
  std::mt19937_64 random(20261203);
  const SyntheticBook data = make_book(market, kLevels, random);
  return with_book(argv[2], [&]<Book B>() {
    benchmark::RegisterBenchmark("best_price", best_price<B>, &data);
    benchmark::RegisterBenchmark("update_top", update_top<B>, &data);
    benchmark::RegisterBenchmark("add_delete", add_delete<B>, &data)->Arg(1)->Arg(50)->Arg(7000);
    benchmark::RunSpecifiedBenchmarks();
    return 0;
  });
}
