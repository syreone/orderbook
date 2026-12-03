Luka Apostolov
apostolovluka@gmail.com

# Raven order book

A C++20 order book for the Binance spot diff-depth stream.

> Status: scaffold only. The order book comes in the next PR.

## Build and test

Needs CMake 3.28+, Ninja, and GCC or Clang with C++20. The first configure
downloads GoogleTest, so it needs internet.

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

## Run the benchmarks

TODO

## Results

TODO

## How I compared and chose

TODO. See [docs/decisions.md](docs/decisions.md).

## Assumptions

TODO

## Limitations

TODO

## With more time

TODO

## Libraries and sources

- [GoogleTest 1.18.0](https://github.com/google/googletest/releases/tag/v1.18.0): test framework.
- [Binance spot API docs](https://developers.binance.com/docs/binance-spot-api-docs)

## Time spent

TODO(Luka)
