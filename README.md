Luka Apostolov
apostolovluka@gmail.com

# Raven order book

A C++20 order book for the Binance spot diff-depth stream.

> Status: four books behind one interface, compared with benchmarks. The live client comes next.

## Build and test

Needs CMake 3.28+, Ninja, and GCC or Clang with C++20. The first configure
downloads GoogleTest, Google Benchmark, nlohmann/json and simdjson, so it needs internet.

On Ubuntu 26.04:

```bash
sudo apt install g++ clang clang-format clang-tidy cmake ninja-build
```

```bash
cmake --preset gcc-release
cmake --build --preset gcc-release
ctest --preset gcc-release
```

Other presets: `gcc-debug-san`, `clang-release`, `clang-debug-san`. The `san`
ones run the tests under ASan and UBSan.

## Record and replay real data

Needs [uv](https://docs.astral.sh/uv/) for recording only. It installs the one Python
library from a lock file with hashes. No API key is used. Raw recordings stay in `data/`,
which git ignores.

```bash
uv run --locked --script tools/record.py --seconds 1800 BTCUSDT LTCBTC
```

It prints the folder it records to. Replay one pair through every book and check it against
later snapshots, then describe how the market moved and how ladder windows would do:

```bash
build/gcc-release/replay data/<start time>/BTCUSDT
build/gcc-release/measure data/<start time>/BTCUSDT
```

No real data is in the repo. The tests use a made-up recording, written by:

```bash
python3 tools/make_sample.py tests/sample_recording
```

## Run the benchmarks

They need a recording of BTCUSDT and LTCBTC (see above). Build, then run everything:

```bash
cmake --preset gcc-release && cmake --build --preset gcc-release
cmake --preset gcc-native && cmake --build --preset gcc-native
python3 bench/run_all.py data/<start time>
```

It took 44 minutes here and overwrites `results/`. Add `--repeats 1 --out /tmp/try` for a first try.
Cache-miss counts need `perf`, which Ubuntu blocks by default. `sudo sysctl kernel.perf_event_paranoid=2`
allows it until the next reboot. The script is written for this laptop: it pins to CPU 4.

Single programs, without any recording, on the made-up sample (its speed means nothing):

```bash
build/gcc-release/bench/replay_bench tests/sample_recording ladder18 latency 5
build/gcc-release/bench/memory_bench tests/sample_recording ladder18
build/gcc-release/bench/decode_bench tests/sample_recording simdjson 5
```

## Results

Intel i7-13620H laptop, GCC 15.2.0, `-O3 -DNDEBUG`, pinned to one fast core, median of 5 rounds
(`python3 bench/run_all.py data/20261203T121213Z`). All numbers, spreads and the machine are in
[results/](results) and [docs/decisions.md](docs/decisions.md) (14 to 19). "Ladder 18" is the default book.

| | Map | PoolMap | Vector | Ladder 16 | **Ladder 18** |
|---|---|---|---|---|---|
| BTCUSDT, p50 per message, µs | 7.2 | 8.8 | 7.0 | 2.6 | **1.1** |
| BTCUSDT, p99, µs | 29.9 | 35.8 | 32.9 | 15.9 | **6.0** |
| BTCUSDT, p99.9, µs | 44 | 54 | 58 | 32 | **13** |
| BTCUSDT, million level changes per second | 16.6 | 14.0 | 16.4 | 43.9 | **96.8** |
| BTCUSDT, empty caches, p50, µs | 26.9 | 20.0 | 14.3 | 8.5 | **4.3** |
| LTCBTC, p50 per message, ns | 39 | 40 | 35 | 21 | 22 |
| BTCUSDT, bytes per level | 64 | 67 | **22** | 94 | 302 |
| BTCUSDT, peak book memory, MB | 0.96 | 0.99 | **0.40** | 1.48 | 4.49 |
| Allocations per 1M changes, BTCUSDT | 361,589 | 0.4 | 0.8 | 8 | 9 |

The whole path from JSON text to updated book (simdjson, then ladder 18) takes 7.3 µs per BTCUSDT message on
average: 5.9 µs decoding and 1.4 µs applying
(`python3 bench/run_all.py data/20261203T121213Z --only pipeline --out results/pipeline`).
**So decoding is now the bigger cost, not the book.**

The laptop got hot: half of the runs slowed down for moments. Round speeds still agreed within 2%. p99.9 is noisy.

## How I compared and chose

1. I measured the market first: where updates land, and how deep the books are.
2. I built four books behind one interface, with the same tests, and fixed the rule for the default before timing.
3. The ladder won. It finds a level without searching, so it guesses few branches wrongly. Its weak spot is levels
   far from the best price. Those are in a sorted vector that moves in memory.
4. A bigger window moves less memory, but uses more of it. 18 is a judgment for a single busy pair: L2 is
   1.25 MiB per core, so with many pairs on a core a big window should lose more (not measured).
5. simdjson decodes 6 to 8 times faster than nlohmann/json and passes the same tests, so it is the default.

Every choice with its options, numbers and commands is in [docs/decisions.md](docs/decisions.md).

## Assumptions

TODO

## Limitations

- A quantity finer than a thousandth of the pair's step, or a price that is not a whole tick, is
  rejected with an error. The thousandth is a heuristic. See decision 10 in
  [docs/decisions.md](docs/decisions.md).
- A snapshot holds at most 7500 levels per side. Binance: "you won't learn the quantities for
  the levels outside of the initial snapshot unless they change."
- Only raw streams are read, not combined streams (`{"stream":...,"data":...}`).
- Replay stops at a gap. Reconnecting and resyncing come with the live client.

## With more time

- Make decoding faster: it is now the biggest cost.
- A ladder window per pair, small for thin pairs.
- Touch the ladder's memory when it is built, so that the first snapshot load is not slow (decision 17).
- Measure many pairs on one core.

## Libraries and sources

- [GoogleTest 1.18.0](https://github.com/google/googletest/releases/tag/v1.18.0): test framework.
- [Google Benchmark 1.10.0](https://github.com/google/benchmark/releases/tag/v1.10.0): the micro benchmarks.
- [simdjson 5.3.0](https://github.com/simdjson/simdjson/releases/tag/v5.3.0): finds the fields in the JSON (default).
- [nlohmann/json 3.12.0](https://github.com/nlohmann/json/releases/tag/v3.12.0): the other decoder, for comparison.
  Our own code turns the decimal strings into integers and checks every type. These releases
  list no checksum, so the pinned hashes were computed from our own downloads.
- [Binance spot API docs](https://developers.binance.com/docs/binance-spot-api-docs): diff-depth
  stream, "How to manage a local order book correctly", and REST "Order book". Read in
  [their GitHub copy](https://github.com/binance/binance-spot-api-docs/tree/95ee7ad7cb206007aa11ff0326258ae2c2315cd8).
- [websockets 15.0.1](https://github.com/python-websockets/websockets/releases/tag/15.0.1): the
  recorder's connection. Not needed to build or test.
- Binance public market data (source of the measured numbers): recorded for the measurements, not included in this repo.

## Time spent

03.12.2026 ~5 hours
