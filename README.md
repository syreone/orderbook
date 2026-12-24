# Raven order book

[![Raven Trading | Award for Exceptional Engineering | Software Engineering Challenge | December 2026](awards/raven-sw-2026-12/badges/raven-sw-2026-12-github.png)](awards/raven-sw-2026-12/)

By Luka Apostolov · apostolovluka@gmail.com

A C++20 order book for the Binance spot diff-depth stream.

Built for Raven Trading's software engineering challenge (December 2026), where it received the
[Award for Exceptional Engineering](awards/raven-sw-2026-12/).

> Status: four books behind one interface, compared with benchmarks, and a live client for Binance.

## Build and test

Needs CMake 3.28+, Ninja, and GCC or Clang with C++20. The first configure
downloads GoogleTest, Google Benchmark, nlohmann/json, simdjson and IXWebSocket, so it needs internet.

On Ubuntu 26.04:

```bash
sudo apt install g++ clang clang-format clang-tidy cmake ninja-build libssl-dev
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

## Live client

Follows one pair live from Binance's public market data endpoints. No API key.
`data-stream.binance.vision` for the stream, `data-api.binance.vision` for the snapshot and `exchangeInfo`.

```bash
cmake --preset gcc-release && cmake --build --preset gcc-release
build/gcc-release/live BTCUSDT                                     # until Ctrl+C
build/gcc-release/live BTCUSDT --duration 600 --drop-message 3000  # 10 minutes, one forced gap
```

- `--drop-message N` skips the N-th depth message on purpose. The next one shows the gap, and the client
  fetches a new snapshot without dropping the connection.
- `--force-reconnect-after S` drops the connection once, S seconds after the start. The client reconnects
  after a backoff and syncs from scratch.
- `--duration S` stops after S seconds. Ctrl+C stops it too, cleanly: the connection is closed and a
  summary is printed.
- The exit code is 2 if the pair was stopped by a data error (decision 22).

Once a second it prints the best bid and ask with their quantities, the spread, the counters, and two timings.

**What the two timings measure.** Neither includes the network, the kernel, TLS or the library's own work
before our callback.

- **Update latency:** from the moment IXWebSocket hands a frame to our callback until the update is applied
  to the book. It includes decoding, the sequence check, applying and publishing the best prices. Only
  updates applied as they arrive are timed, not buffered ones. If the same callback first loaded a
  snapshot, the timer starts after that load.
- **Snapshot apply:** from taking a snapshot out of the slot until the book is synced. That is decoding the
  snapshot (5000 levels a side), loading it and applying the buffered updates. One sample per sync.

An excerpt of the 3-minute unpinned powersave run below, with message 900 dropped. Prices and quantities
are masked, because real market data stays out of the repo (decision 6).

```text
BTCUSDT: tick 0.01, quantity unit 0.00000001, weight limit 6000/min, a snapshot at most every 5000 ms
[    3s] syncing  | msgs 22 gaps 0 resyncs 0 reconnects 0 data errors 0 | update p50 0.0 p99 0.0 max 0.0 us | snapshot max 0.00 ms
[    4s] synced   bid xxxxx.xx (x.xxxxxxxx) ask xxxxx.xx (x.xxxxxxxx) spread 0.01 | msgs 33 gaps 0 resyncs 0 reconnects 0 data errors 0 | update p50 32.9 p99 49.4 max 52.9 us | snapshot max 3.51 ms
...
[   89s] synced   bid xxxxx.xx (x.xxxxxxxx) ask xxxxx.xx (x.xxxxxxxx) spread 0.01 | msgs 883 gaps 0 resyncs 0 reconnects 0 data errors 0 | update p50 41.8 p99 235.8 max 765.1 us | snapshot max 3.51 ms
[   90s] synced   bid xxxxx.xx (x.xxxxxxxx) ask xxxxx.xx (x.xxxxxxxx) spread 0.01 | msgs 893 gaps 0 resyncs 0 reconnects 0 data errors 0 | update p50 42.1 p99 235.8 max 765.1 us | snapshot max 3.51 ms
[   93s] syncing  bid xxxxx.xx (x.xxxxxxxx) ask xxxxx.xx (x.xxxxxxxx) spread 0.01 | msgs 922 gaps 1 resyncs 0 reconnects 0 data errors 0 | update p50 42.1 p99 235.8 max 765.1 us | snapshot max 3.51 ms
[   94s] synced   bid xxxxx.xx (x.xxxxxxxx) ask xxxxx.xx (x.xxxxxxxx) spread 0.01 | msgs 932 gaps 1 resyncs 1 reconnects 0 data errors 0 | update p50 42.1 p99 235.8 max 765.1 us | snapshot max 3.64 ms
[   95s] synced   bid xxxxx.xx (x.xxxxxxxx) ask xxxxx.xx (x.xxxxxxxx) spread 0.01 | msgs 942 gaps 1 resyncs 1 reconnects 0 data errors 0 | update p50 42.3 p99 238.2 max 765.1 us | snapshot max 3.64 ms
[   96s] synced   bid xxxxx.xx (x.xxxxxxxx) ask xxxxx.xx (x.xxxxxxxx) spread 0.01 | msgs 952 gaps 1 resyncs 1 reconnects 0 data errors 0 | update p50 42.4 p99 235.8 max 765.1 us | snapshot max 3.64 ms
...
connection closed: 1000 Normal closure
summary: messages 1788 applied 1763 skipped 24 pings 9 dropped 1 gaps 1 resyncs 1 reconnects 0 data errors 0 other events 0 snapshots 2 stale snapshots 0 snapshot failures 0 used weight 250
update latency (callback entry to after apply, 1743 updates): p50 46.2 p99 265.8 max 765.1 us
snapshot apply (decode, load, buffered updates; 2 syncs): p50 3.51 max 3.64 ms
```

At 90 s the client is synced. Message 900 is skipped, and the next one shows the gap (`gaps 1`).
The connection stays up, a new snapshot is fetched, and at 94 s the book is synced again (`resyncs 1`,
`reconnects 0`). The lines for 91 and 92 s are missing because the snapshot fetch blocks the thread that
prints (see Limitations).

**Longer runs, earlier build** (commit 2e2e310 plus the first version of this branch, gcc-release,
i7-13620H, governor `powersave`, not pinned, home internet). In that build an update's latency also included
a snapshot load done in the same callback. So the max here is a snapshot load (about 3 ms), but p50 and p99
are update times. Raw output in `data/live/` (git ignores it):

| Pair | Length | Messages | Pings | Dropped | Gaps | Resyncs | Reconnects | Data errors | Snapshots | Latency p50 / p99 / max |
|---|---|---|---|---|---|---|---|---|---|---|
| BTCUSDT | 620 s | 6,188 | 31 | 1 | 1 | 1 | 0 | 0 | 2 | 28.1 / 147.5 / 3,210.6 µs |
| LTCBTC | 180 s | 283 | 9 | 1 | 1 | 1 | 0 | 0 | 2 | 9.1 / 54.4 / 875.3 µs |

```bash
build/gcc-release/live BTCUSDT --duration 620 --drop-message 3000
build/gcc-release/live LTCBTC --duration 180 --drop-message 40
```

LTCBTC is quiet: 283 messages in 3 minutes. So it is the pings (every 20 s) that keep the watchdog from
firing.

**Why live is slower than the benchmark.** The benchmark's full path (decode + apply, decision 19) on BTCUSDT
has a **p50 of 6.01 µs** and a p99 of 25.4 µs (its mean is 7.33 µs). It replays messages back to back on a
pinned core with the governor at `performance`. The live client keeps p50, p99 and max but no mean, so the
comparison below is p50 to p50 and p99 to p99. Live runs are slower. Three BTCUSDT runs of the same build, 3 minutes each, with message 900 dropped, change one
thing at a time:

| Run | Governor | Pinned | Update p50 / p99 / max | Snapshot apply p50 / max | Messages | Gaps | Resyncs | Reconnects |
|---|---|---|---|---|---|---|---|---|
| 1 | `powersave` | no | 46.2 / 265.8 / 765.1 µs | 3.51 / 3.64 ms | 1,788 | 1 | 1 | 0 |
| 2 | `powersave` | core 4 | 35.7 / 157.8 / 331.8 µs | 3.59 / 3.62 ms | 1,788 | 1 | 1 | 0 |
| 3 | `performance` | core 4 | **7.7** / 27.9 / 54.5 µs | 0.70 / 0.81 ms | 1,788 | 1 | 1 | 0 |

```bash
build/gcc-release/live BTCUSDT --duration 180 --drop-message 900               # run 1
taskset -c 4 build/gcc-release/live BTCUSDT --duration 180 --drop-message 900  # runs 2 and 3
```

Run 3 had the governor set to `performance` for its duration only. `taskset -c 4` puts every thread of the
program on core 4. Each run is one sample, back to back within 10 minutes on the same build. They are not
the same messages, because the market moves.

- **The governor explains most of it.** Pinned, going from `powersave` to `performance` takes the p50 from
  35.7 to 7.7 µs. With `powersave` the core slows down in the 100 ms between messages.
- **Pinning helps less:** 46.2 to 35.7 µs for the p50, and the p99 almost halves. It is one sample each, so
  the size of this step is less certain than the governor's.
- **What is left: about 1.7 µs (28%) at the median.** At `performance` and pinned, the live p50 is 7.7 µs
  against the benchmark's 6.01 µs. The p99 is 27.9 against 25.4 µs (10%).
  - The likely cause is cold caches. Messages come 100 ms apart, so the book's and the decoder's memory has
    left the caches by the next one. The benchmark sends them back to back.
  - A small part is work the benchmark doesn't time: the sequence check, publishing the best prices, and one
    more clock read.
  - **This is not proven.** It is one 3-minute sample, and we did not count cache misses or split the time.
    Decision 17's empty-cache test points the same way: emptying the caches before each message made applying
    alone about 4 times slower on BTCUSDT (window 18: p50 1.13 → 4.3 µs).
- **Snapshot apply** also drops about 5 times, from 3.6 to 0.7 ms.

A terminal recording of a 60-second run with a forced gap is made with
`asciinema rec -c "build/gcc-release/live BTCUSDT --duration 60 --drop-message 250" docs/live.cast`.
It is not in the repo, because it shows real prices (decision 6).

How it works, in [docs/decisions.md](docs/decisions.md):

- decision 20: why IXWebSocket;
- decision 21: one thread writes the book, with no locks;
- decision 22: what happens on a gap, a disconnect, a rate limit or a bad number.

`tests/live_test.cpp` checks all of it against the made-up sample, with a fake network and a fake clock.

## How I compared and chose

1. I measured the market first: where updates land, and how deep the books are.
2. I built four books behind one interface, with the same tests, and fixed the rule for the default before timing.
3. The ladder won. It finds a level without searching, so it guesses few branches wrongly. Its weak spot is levels
   far from the best price. Those are in a sorted vector that moves in memory.
4. A bigger window moves less memory, but uses more of it. 18 is a judgment for a single busy pair: L2 is
   1.25 MiB per core, so with many pairs on a core a big window should lose more (not measured).
5. simdjson decodes 6 to 8 times faster than nlohmann/json and passes the same tests, so it is the default.

Every choice with its options, numbers and commands is in [docs/decisions.md](docs/decisions.md).

## Limitations

- A quantity finer than a thousandth of the pair's step, or a price that is not a whole tick, is
  rejected with an error. The thousandth is a heuristic. See decision 10 in
  [docs/decisions.md](docs/decisions.md).
- A snapshot holds at most 7500 levels per side. Binance: "you won't learn the quantities for
  the levels outside of the initial snapshot unless they change."
- Only raw streams are read, not combined streams (`{"stream":...,"data":...}`).
- Replay stops at a gap. The live client resyncs instead (decision 22).
- The live client follows one pair per process.
- The live client's status line pauses for one to a few seconds while a snapshot is fetched, because the
  same thread fetches and prints (decision 21). Updates are not held up: they are read on the socket thread.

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
- [IXWebSocket 13.0.0](https://github.com/machinezone/IXWebSocket/releases/tag/v13.0.0): the live
  client's WebSocket and HTTPS connections (decision 20). [OpenSSL](https://www.openssl.org/) from the
  system does the TLS.
- [websockets 15.0.1](https://github.com/python-websockets/websockets/releases/tag/15.0.1): the
  recorder's connection. Not needed to build or test.
- Binance public market data (source of the measured numbers): recorded for the measurements, not included in this repo.

## Time spent

03.12.2026 ~5 hours
04.12.2026 ~3 hours
05.12.2026 ~3 hours
06.12.2026 ~5 hours 

16 hours in total, most spent on reading and understanding the code.
