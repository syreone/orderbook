Luka Apostolov
apostolovluka@gmail.com

# Raven order book

A C++20 order book for the Binance spot diff-depth stream.

> Status: four books behind one interface, all with the same tests. Benchmarks come next.

## Build and test

Needs CMake 3.28+, Ninja, and GCC or Clang with C++20. The first configure
downloads GoogleTest and nlohmann/json, so it needs internet.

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

TODO

## Results

TODO

## How I compared and chose

TODO. See [docs/decisions.md](docs/decisions.md).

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

TODO

## Libraries and sources

- [GoogleTest 1.18.0](https://github.com/google/googletest/releases/tag/v1.18.0): test framework.
- [nlohmann/json 3.12.0](https://github.com/nlohmann/json/releases/tag/v3.12.0): reads the JSON.
  Our own code turns the decimal strings into integers and checks every type. The release lists
  no checksum, so the pinned hash was computed from our own download.
- [Binance spot API docs](https://developers.binance.com/docs/binance-spot-api-docs): diff-depth
  stream, "How to manage a local order book correctly", and REST "Order book". Read in
  [their GitHub copy](https://github.com/binance/binance-spot-api-docs/tree/95ee7ad7cb206007aa11ff0326258ae2c2315cd8).
- [websockets 15.0.1](https://github.com/python-websockets/websockets/releases/tag/15.0.1): the
  recorder's connection. Not needed to build or test.
- Binance public market data (source of the measured numbers): recorded for the measurements, not included in this repo.

## Time spent

TODO(Luka)
