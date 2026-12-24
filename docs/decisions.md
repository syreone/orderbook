# Decisions

One entry per decision, newest last. Every benchmark number names the command that produced it.

<!-- Template:

## N. Title

- **Options:**
- **Numbers:** (with command, machine, compiler and flags)
- **Choice:**
- **Reason:**
-->

## 1. Numbers are int64 with 8 decimals

- **Options:** floats; 64-bit integers with one fixed scale; a scale per symbol.
- **Numbers:** none measured yet.
- **Choice:** 64-bit integers, scale 10^8, for prices and quantities.
- **Reason:** exact, and simple for a baseline. The parser never rounds: more than 8 decimals, signs,
  exponents, malformed text and overflow are errors.

## 2. Our own number parser, a library for the JSON around it

- **Options:** parse everything by hand; use a library for everything; split it.
- **Numbers:** none yet. Phase 3 compares JSON parsers.
- **Choice:** our own decimal parser, and nlohmann/json behind the `Decoder` interface.
- **Reason:** exact number parsing is core to this task. The interface lets phase 3 swap the JSON part.
  A message is decoded completely before it is applied, so a bad one can't half-update the book.

## 3. The baseline book is one std::map per side

- **Options:** std::map, sorted vector, ladder. Compared in phase 3.
- **Numbers:** none measured yet.
- **Choice:** std::map, as the baseline the others have to beat.
- **Reason:** easy to see that it is right. Removing a missing level does nothing: the Binance docs don't
  cover that case, and the level may lie outside the snapshot's depth.

## 4. The reference book for tests is an unsorted vector

- **Options:** a second std::map; an unsorted vector.
- **Numbers:** not a speed choice.
- **Choice:** an unsorted vector, searched from start to end and sorted only when compared.
- **Reason:** it shares no code or structure with the real book, so one bug is unlikely to be in both.
  Only the decimal parser is shared by all paths, so it has its own hand-written tests.

## 5. Numbers that don't fit in int64 are rejected for now

- **Options:** reject; a scale per symbol now; 128-bit quantities.
- **Numbers:** one ask level in the BTTCUSDT snapshot on 2026-12-03 held 1,205,980,169,260 coins
  (`curl "https://data-api.binance.vision/api/v3/depth?symbol=BTTCUSDT&limit=5000"`; the live value changes).
  The limit at 8 decimals is about 92.2 billion.
- **Choice:** reject the whole message in phase 1.
- **Reason:** an error is better than a silently wrong book.
- **Fixed in phase 3:** decision 10 gives each pair its own units. Decision 1's fixed scale no longer applies.

## 6. No real market data in the repo

- **Options:** commit a small real sample; ask Binance first; commit only made-up data.
- **Numbers:** the made-up sample is under 500 KB (`du -sh tests/sample_recording`).
- **Choice:** only made-up data. Real recordings stay in `data/`, which git ignores.
- **Reason:** we could not load Binance's main terms, so permission is unclear. Binance's terms for its
  separate [Vision archive](https://github.com/binance/binance-public-data/blob/master/TERMS_AND_CONDITIONS.md)
  limit "host"-ing data, and may or may not cover live data we record ourselves.
  Only totals and percentages are shown here. The terms don't clearly cover those either.

## 7. The recorder is a Python script

- **Options:** Python with websockets 15.0.1; C++ with a WebSocket library.
- **Numbers:** not a speed choice.
- **Choice:** Python. The library is pinned by hash in `tools/record.py.lock`.
- **Reason:** one short script. Building, testing and CI don't need it. The live client needs C++ later.

## 8. We record BTCUSDT and LTCBTC for 30 minutes

- **Options:** LTCBTC or ZECETH as the thin pair; 10 or 30 minutes.
- **Numbers:** on 2026-12-03, trades in 24 hours: BTCUSDT 9,326,010, LTCBTC 1,865, ZECETH 2,942.
  Levels returned (bids / asks): 5000 / 5000 (the request limit), 314 / 1403, 610 / 1314.
  (`curl "https://data-api.binance.vision/api/v3/ticker/24hr?symbol=LTCBTC"` and
  `curl "https://data-api.binance.vision/api/v3/depth?symbol=LTCBTC&limit=5000"`; live values change.)
- **Choice:** BTCUSDT and LTCBTC, 30 minutes, one connection and one file per pair.
- **Reason:** LTCBTC had few trades but was still active. Raw streams need no unwrapping before decoding.

## 9. Sync rules live in one class, and replay decodes before it applies

- **Options:** rules inside replay; a separate class. Decode and apply together, or in two passes.
- **Numbers:** none.
- **Choice:** `Sequencer` holds only the rules and ids. Replay decodes everything, then applies it.
- **Reason:** the live client can reuse the class, and phase 3 can time applying alone.
- **Edge case:** step 5 of the Binance guide says the first update kept should contain the snapshot's id.
  If an update ends exactly on that id, it is discarded and the next starts at id + 1. Nothing was missed,
  so the gap rule decides and allows it.

## Measured: how the two books behaved

This is input for phase 3, not a decision. It describes the market, not the speed of our code.
One 30-minute recording, 2026-12-03 12:12 to 12:42 UTC. Other times may look different.

Commands (`gcc-release` preset; the counts don't depend on the machine):

```bash
uv run --locked --script tools/record.py --seconds 1800 BTCUSDT LTCBTC
build/gcc-release/replay data/20261203T121213Z/BTCUSDT
build/gcc-release/measure data/20261203T121213Z/BTCUSDT
```

A new recording gives different numbers. The raw files are not in the repo (decision 6).

| | BTCUSDT bids | BTCUSDT asks | LTCBTC bids | LTCBTC asks |
|---|---|---|---|---|
| Level changes | 1,382,571 | 1,216,326 | 7,615 | 6,970 |
| New level | 36.0% | 36.3% | 2.9% | 2.8% |
| Changed quantity | 10.9% | 9.9% | 93.0% | 93.3% |
| Deleted | 35.8% | 36.2% | 2.8% | 2.9% |
| Deleted, but not in our book | 17.3% | 17.6% | 1.2% | 0.9% |
| Became the new best price | 3.4% | 4.0% | 2.9% | 2.8% |
| No better level in the book | 8.0% | 9.5% | 33.0% | 43.4% |
| Fewer than 10 better levels | 19.7% | 23.5% | 87.3% | 97.5% |
| Fewer than 100 better levels | 66.6% | 71.8% | 99.0% | 99.2% |
| Fewer than 1000 better levels | 94.3% | 97.2% | 100.0% | 100.0% |
| Better levels, p50 / p99 | 52 / 6800 | 40 / 4014 | 3 / 114 | 1 / 38 |
| Price steps from best, p50 / p99 | 1808 / 1,029,507 | 1571 / 206,863 | 3 / 114 | 1 / 38 |
| Price steps from best, max | 3,086,678 | 19,806,201 | 142 | 246 |
| Depth, min / p50 / max | 4234 / 7217 / 8504 | 4515 / 5975 / 6693 | 312 / 317 / 321 | 1397 / 1401 / 1406 |

| | BTCUSDT | LTCBTC |
|---|---|---|
| Messages applied | 17,989 | 6,415 |
| Levels per message, p50 / p99 / max | 118 / 509 / 1089 | 2 / 8 / 29 |
| Gaps or rejected messages | 0 | 0 |
| Best bid at or above best ask | 0 times | 0 times |
| Later snapshots that match the book | 5 of 5 | 5 of 5 |

Each change is compared with the book as it was before its message. "Better levels" means levels closer to
the best price on the same side. The later snapshots are compared only at prices both snapshots cover.
BTCUSDT snapshots are cut at 5000 levels per side, so its real depth and some of its "not in our book"
deletes are unknown to us.

## 10. Each pair has its own units

- **Options:** whole steps; a thousandth of a step; 128-bit quantities; keep one scale for all pairs.
- **Numbers:** in recording 20261203T121213Z, 1,285 of the 1,717 levels in the LTCBTC snapshot are not whole
  steps of 0.01. They need 3 decimals. So do 215 of its update messages. BTCUSDT had none. No price was off
  its tick in either pair. The command is at the end of this entry.
- **Choice:** a price is a number of ticks. A quantity is a number of `stepSize / 1000`, but never finer than 10^-8.
  Values that are not a whole number of units are rejected. Nothing is rounded.
- **Reason:** whole steps would reject the real LTCBTC snapshot. We think the step used to be 0.001 and old
  orders stayed in the book, but that is a guess. Binance's rules in `filters.md` are written for orders, and
  the section does not say that book totals follow them.
- **The 1000 is a heuristic, not a rule from Binance.** One extra digit would have been enough for LTCBTC. Three
  leave room for steps that grew more than once. More digits would leave less room for big quantities:
  with step 1, BTTCUSDT now fits up to about 9.2 quadrillion, and decision 5's value is 1.2 trillion.
- **If 1000 is too small one day:** the message is rejected with `NotAMultiple` and the pair can't be followed.
  The book is never silently wrong. The fix is to change the number in `SymbolSpec::quantity_unit()`.
  A tick that becomes coarser could cause the same for old prices. We saw none.
- **Rejected: 128-bit quantities** with one fixed scale. They would be correct for any quantity Binance can send,
  with no heuristic. But a level would grow from 16 to 32 bytes, twice the memory, because of alignment.
  The ladder's quantity array would also double, from 8 to 16 bytes per slot.
- **For phase 4:** a number error (`NotAMultiple`, `TooManyDecimals`, `Overflow`) is a data error, not a gap.
  A new snapshot would contain the same number, so resyncing can't fix it. The live client must stop that pair
  with a clear error and must not loop. Only sequence gaps trigger a resync. Today `decode` returns only
  true or false, so phase 4 must also make it say which kind of error it was.

```bash
python3 - data/20261203T121213Z/LTCBTC <<'EOF'
import json, sys
from decimal import Decimal
folder = sys.argv[1] + "/"
rules = json.load(open(folder + "exchange_info.json"))["symbols"][0]["filters"]
sizes = {rule["filterType"]: rule for rule in rules}
tick = Decimal(sizes["PRICE_FILTER"]["tickSize"])
step = Decimal(sizes["LOT_SIZE"]["stepSize"])
snapshot = json.load(open(folder + "snapshot.json"))
updates = [json.loads(line) for line in open(folder + "updates.jsonl")]
messages = [snapshot["bids"] + snapshot["asks"]] + [u["b"] + u["a"] for u in updates]
off = [[q for _, q in m if Decimal(q) % step] for m in messages]
print("snapshot levels off the step:", len(off[0]), "of", len(messages[0]))
print("updates with such a level:", sum(map(bool, off[1:])))
print("most decimals needed:", max((len(q.rstrip("0").split(".")[1]) for m in off for q in m), default=0))
print("prices off the tick:", sum(Decimal(p) % tick != 0 for m in messages for p, _ in m))
EOF
```

## 11. Three more books to compare

- **Options:** PoolMapBook, VectorBook, LadderBook, next to the baseline MapBook.
- **Numbers:** speed is measured later, in PR 3b. Here they only have to be right. On both recordings every book
  matches 5 of 5 later snapshots and ends equal to MapBook (`build/gcc-release/replay data/20261203T121213Z/BTCUSDT`,
  and the same with LTCBTC).
- **Choice:** build all three behind the `Book` concept. The default is picked in 3b, from measurements.
- **Reason:** each one answers a question. PoolMapBook has the same tree as MapBook but its memory comes from a pool,
  so the difference between the two shows the cost of allocation. VectorBook has no tree, but adding or deleting
  moves every better level. LadderBook finds a level without searching, but needs a window and a fallback.
- **The vector and the ladder share code for both sides:** a "key" is a price turned so that smaller is better.

## 12. The ladder has 65,536 ticks per side (replaced by decision 17)

- **Options:** windows from 1,024 to 262,144 ticks.
- **Numbers:** BTCUSDT, bids / asks (`build/gcc-release/measure data/20261203T121213Z/BTCUSDT`).
  The sizes are 8 bytes per tick and side.

| Ticks | Updates inside the window | Recentres in 30 min | Quantity arrays, both sides |
|---|---|---|---|
| 1,024 | 22.5% / 26.2% | 7754 / 7804 | 16 KiB |
| 8,192 | 77.7% / 80.9% | 1702 / 1716 | 128 KiB |
| 32,768 | 92.9% / 95.6% | 217 / 233 | 512 KiB |
| 65,536 | 94.3% / 97.1% | 65 / 67 | 1 MiB |
| 131,072 | 95.3% / 97.9% | 24 / 23 | 2 MiB |
| 262,144 | 95.8% / 99.0% | 7 / 6 | 4 MiB |

- LTCBTC has all its updates inside and no recentres, for every size above.
- **Changed later:** decision 17 makes it 262,144 (window 18), from timings. The command above now also
  prints two bigger windows.
- **Choice at that time:** 65,536. Levels outside it go to a sorted vector, the same one VectorBook uses.
- **Reason:** doubling it costs 1 MiB and gains 1.0 point on bids and 0.8 on asks. It is a template parameter,
  so 3b can time other sizes. This table doesn't show that 65,536 is the fastest.
- **Cost:** 1 MiB for any pair, plus about 16 KiB for the bitmap. LTCBTC's 1,717 levels would need about 27 KiB
  in a vector.
- **Fallback, BTCUSDT bids / asks:** it handled 5.7% / 2.9% of updates. At the end it held 6783 of 8130 / 5930 of 6686
  levels (`replay`, as in decision 11). So most levels sit far away, but few updates go there.
- **Recentring:** at the end of a message, if the best price is outside the 1/8 to 1/2 part of the window, the window
  moves so that the best is at 1/4. Levels that stay inside are not moved: a price always has the same slot,
  its key modulo the window size. Tested with a drift of 2000 ticks up and down on a 64-tick window.

## 13. Quantity changes allocate nothing in any book

- **Options:** count by replacing `new`; trust the design.
- **Numbers:** `build/gcc-release/tests/allocation_tests`, calls to `new`, with GCC 15.2's standard library. The book starts
  with 2000 levels per side.

| | MapBook | PoolMapBook | VectorBook | LadderBook |
|---|---|---|---|---|
| 12,000 quantity changes | 0 | 0 | 0 | 0 |
| 1000 new levels | 1000 | 0 | 1 | 0 |
| Deleting them | 0 | 0 | 0 | 0 |
| Adding them again | 1000 | 0 | 0 | 0 |
| Loading the snapshot | 4000 | 9 | 2 | 2 |

- **Choice:** the test requires 0 for quantity changes and for deleting a missing level. The rest is a report.
- **Reason:** all memory comes from `new`, including the pool's, so nothing is missed.
- **Careful with the 0 for PoolMapBook:** its pool had spare room left from loading the snapshot.
  It takes memory in large chunks, so a bigger burst of new levels would allocate too.
  The 1 of the vector is the vector growing.
- **Updated in PR 3b:** the ladder is now window 18, and loading no longer sorts (decision 16). An empty ladder
  also allocates 6 times.

## 14. How the benchmarks are run

- **Command for every number in decisions 15 to 18, unless another one is given:**

```bash
cmake --preset gcc-release && cmake --build --preset gcc-release
cmake --preset gcc-native && cmake --build --preset gcc-native
python3 bench/run_all.py data/20261203T121213Z
```

- **Results:** [results/](../results). `summary.csv` has the median, lowest and highest of 5 rounds. "[low-high]" below
  means the lowest and highest round. `machine.txt` has the machine and flags. The run used the
  code from just before window 18 and simdjson became the defaults. The raw values are in `raw.csv.gz`.
- **Machine:** Intel i7-13620H laptop, CPUs 0-11 are fast cores, GCC 15.2.0, `-O3 -DNDEBUG`, governor
  `performance`. Runs are pinned to CPU 4. Its sibling, CPU 5, was kept free but could not be blocked.
- **Order:** all runs of a round are shuffled with a fixed seed, so a slowdown does not always hit the same book.
- **Names:** in the results "ladder" is window 16 and "ladder18" is window 18.
- **Checks:** in every round, all books must end with the same levels, or the script stops.
- **Plain -O3 is reported.** `-march=native` gave the books no clear gain (ladder 22.6 against 22.8 ns per change on
  BTCUSDT). With simdjson it was slightly slower on LTCBTC (0.215 [0.209-0.221] against 0.201 [0.193-0.205] µs).

**What was not perfect:**

- **Heat.** Each run started near 65 °C or cooler (one at 66), but half of the 1005 runs still slowed down for moments.
  Typical round speed stayed within 2% of normal. We can't prove that every book was hit alike.
- **CPU 5** was more than 10% busy in 14 of 1005 runs. Leaving them out moved 4 of the main medians by more than 5%.
  One of them is the ladder 18 p99.9 on BTCUSDT (13.2 to 12.0 µs). No ranking changed.
- **p99.9 is noisy**, most of all with empty caches, where it rests on about one message of 1,000.
  We don't rank books on it there.
- **The timer** costs 11 to 12 ns per sample and is not subtracted. It matters only for LTCBTC.
- **One 30-minute recording** of two pairs. The books run one at a time and, except in the empty-cache test, stay in cache.
- **The 100k-level books are made up.** Only their update positions are drawn from real data.

## 15. The ladder is the default book

- **Options:** MapBook, PoolMapBook, VectorBook, LadderBook.
- **Rule, fixed before the run:** best BTCUSDT p50 and p99.9 (or within the spread of the best), not clearly bad on LTCBTC
  or with empty caches, then less memory, then simpler code.
- **Numbers** (the ladder here is window 16):

| | Map | PoolMap | Vector | Ladder |
|---|---|---|---|---|
| BTCUSDT p50 per message, µs | 7.2 [7.1-9.4] | 8.8 [8.2-9.0] | 7.0 [6.9-7.1] | **2.6** [2.5-3.2] |
| BTCUSDT p99, µs | 29.9 | 35.8 | 32.9 | **15.9** |
| BTCUSDT p99.9, µs | 44 [42-60] | 54 [45-102] | 58 [54-65] | **32** [31-44] |
| BTCUSDT, ns per level change | 60 | 71 | 61 | **23** |
| LTCBTC p50 per message, ns | 39 | 40 | 35 | **21** |
| LTCBTC p99.9, ns | 385 | 397 | 221 | **78** |
| LTCBTC, ns per level change | 18.3 | 17.5 | 13.7 | **6.2** |
| Empty caches, BTCUSDT p50, µs | 26.9 | 20.0 | 14.3 | **8.5** |
| Empty caches, LTCBTC p50, ns | 924 | 777 | 261 | **207** |
| Bytes per level, BTCUSDT | 64 | 67 | **22** | 94 |
| Peak book memory, BTCUSDT, MB | 0.96 | 0.99 | **0.40** | 1.48 |
| Process growth (VmHWM), BTCUSDT, KiB | **632** | 1112 | 648 | 1652 |
| Allocations per 1M changes, BTCUSDT | 361,589 | 0.4 | 0.8 | 8 |
| Allocations, burst of 100k new levels | 100,000 | 8 | 5 | 4 |

VmHWM depends on memory that the program had already freed, so it is a rough number. The counted bytes are exact.

| Made-up books, ns per change | Map | PoolMap | Vector | Ladder |
|---|---|---|---|---|
| BTCUSDT pattern, 100 levels per side | 44 | 53 | 39 | **6.6** |
| 1,000 | 52 | 60 | 44 | **6.9** |
| 10,000 | 57 | 72 | 64 | **26** |
| 100,000 | 65 | 77 | 70 | **26** |
| LTCBTC pattern, 100 levels per side | 17 | 17 | 18 | **5.6** |
| 100,000 | 38 | 29 | 25 | **5.7** |

| One operation, 10,000 levels, ns | Map | PoolMap | Vector | Ladder | Vector, best in front |
|---|---|---|---|---|---|
| Read both best prices | 0.82 | **0.57** | 0.82 | 0.74 | 0.82 |
| Change the best level | 7.2 | 7.7 | 9.8 | **4.8** | 7.6 |
| Add and delete, 1 better level | 32 | 42 | 22 | **16** | 3300 |
| 50 better levels | 36 | 43 | 35 | **16** | 3279 |
| 7000 better levels | **37** | 46 | 2124 | 1869 | 579 |

| perf, per level change, BTCUSDT | Map | PoolMap | Vector | Ladder 16 | Ladder 18 |
|---|---|---|---|---|---|
| Cycles | 292 | 336 | 284 | 110 | **47** |
| Instructions | 249 | 361 | 471 | 177 | **74** |
| Wrong branch guesses | 6.2 | 7.0 | 4.3 | 1.1 | **0.9** |
| L1 data cache misses | 3.5 | **2.1** | 21.4 | 16.8 | **2.1** |
| L2 misses | 0.93 | 0.75 | **0.55** | 0.78 | 0.81 |

- **Choice:** LadderBook. It is the only one that passes the first step, and it is best or tied for best on LTCBTC and with
  empty caches.
- **Why the ladder wins:** it finds a level without searching. So it guesses far fewer branches wrongly.
- **Where it is weak:** levels outside its window are in a sorted vector. Changing one moves others in memory
  (decision 17). With 10,000 levels its p99.9 was 18.7 µs against 15.1 for the map, but the ranges overlap.
  At depth 7000 the map is far faster. It also uses the most memory.
- **Why the vector is not better than the map on BTCUSDT:** it moves 183 levels per change on average
  (`build/gcc-release/measure data/20261203T121213Z/BTCUSDT`). On LTCBTC it moves almost none and wins.
- **Why the best price is at the back of the vector:** with it in front, 4,384 levels move per change instead of 183,
  and BTCUSDT takes 865 ns per change instead of 61. LTCBTC: 17.4 against 13.7.
- **What the pool does:** it removes the allocations, but runs 45% more instructions than the map and is not faster on
  BTCUSDT when warm. With empty caches it is faster. We guess its levels lie closer together, but did not prove it.

## 16. Snapshots are loaded in one pass

- **Options:** copy and sort; one pass over the snapshot, which Binance sends sorted.
- **Numbers:** time to load a real snapshot into a used book, p50 in µs. `vector_sort_load` is the old way, kept in `bench/` only.

| | Map | PoolMap | Vector, old way | Vector | Ladder 16 | Ladder 18 |
|---|---|---|---|---|---|---|
| BTCUSDT (5000 levels per side) | 368 | 391 | 98.6 | **8.1** | 28.5 | 104 |
| LTCBTC (314 and 1403 levels) | 54 | 58 | 14.4 | **1.4** | 14.2 | 13.9 |

- **Choice:** one pass. If a snapshot is not sorted, or has a price twice, it is sorted as before.
- **Reason:** about 12 times faster on BTCUSDT and 11 times on LTCBTC. Every resync loads a snapshot.

## 17. The ladder has 262,144 ticks per side (window 18)

- **Options:** windows 13 to 20. 2^window ticks per side.
- **Numbers, BTCUSDT.** "Empty caches" empties the caches before a message. "Levels moved" comes from
  `build/gcc-release/measure data/20261203T121213Z/BTCUSDT`.

| Window | p50 µs | p99.9 µs | Empty caches p50 µs | Empty caches p99 µs | ns per change | Fallback levels moved per change | Memory MB | Load, new book µs | Load, used book µs |
|---|---|---|---|---|---|---|---|---|---|
| 13 | 3.94 | 48.0 | 10.9 | 39.4 | 36.7 | 127.5 | 0.5 | 10 | 11 |
| 15 | 2.88 | 36.7 | 9.5 | 30.8 | 26.4 | 100.4 | 0.9 | 16 | 18 |
| 16 | 2.61 | 31.9 | 8.5 | 27.6 | 22.8 | 86.8 | 1.4 | 28 | 29 |
| 17 | 1.99 | 24.8 | 7.0 | 22.5 | 18.0 | 62.2 | 2.4 | 61 | 52 |
| **18** | 1.13 | 13.2 | 4.3 | 14.3 | 10.3 | 20.0 | 4.5 | 800 | 104 |
| 19 | 0.90 | 7.2 | 3.6 | 11.2 | 8.0 | 5.3 | 8.7 | 1594 | 116 |
| 20 | 0.79 | 6.0 | 2.9 | 9.8 | 6.7 | 0.8 | 17.2 | 3515 | 118 |

Window 14 was not timed.

- **Choice:** 18, for a single busy pair.
- **The rule did not settle this.** It was written for four books. Read literally, window 20 wins. Windows 19 and 20 were
  added only after a practice round showed that bigger was still faster. 18 is our judgment: 2.3 times as fast as 16 for
  3.2 times the memory. Window 19 costs 1.9 times the memory for 1.3 times the speed.
- **Empty caches:** 18 is better than 16 on BTCUSDT, 4.3 [4.3-5.1] against 8.5 [8.5-8.8] µs. On LTCBTC there is no gain:
  224 [207-285] against 207 [192-215] ns.
- **LTCBTC:** speed barely depends on the window (5.9 to 7.1 ns per change for 13 to 20). Window 18 takes 4.3 MB there,
  2,501 bytes per level. Window 13 takes 0.16 MB.
- **Why bigger is faster:** the levels outside the window are in a sorted vector, and fewer of them have to move. In one profile
  per book, 42% of the samples were in memmove with window 16 and 12% with window 18. These shares include loading and decoding the
  recording. (Run with the first version of the benchmarks. The same name works in today's:
  `taskset -c 4 perf record -e cpu_core/cycles/u build/gcc-release/bench/replay_bench data/20261203T121213Z/BTCUSDT ladder throughput 30`,
  then `perf report`, and the same with `ladder18`.)
- **The cache argument against it:** each fast core here has 1.25 MiB of L2 (`lscpu -C`, also in
  `results/pipeline/machine.txt`). Window 16 takes 1.4 MB and roughly fits, window 18 takes 4.5 MB and doesn't. Our
  benchmark gives one pair the whole cache. With many pairs on a core, we expect bigger windows to lose more. We did not
  measure that. With one pair, L2 misses were about the same for both (0.78 and 0.81 per change).
- **Future work:** a window per pair, small for thin ones.
- **Why a new book takes 0.8 ms to load: page faults.** A page fault is the system handing over memory on first use. Window 18
  takes 992 page faults per new book, window 16 takes none: its memory is reused. When malloc is told to keep its
  memory, they disappear and the load drops from 1,028 to about 160 µs. It takes 1,028 and not 800 µs here because the
  governor was `powersave` for this test. Counts of the whole program:

| Page faults | 100 new books | 1100 new books | Per new book |
|---|---|---|---|
| Window 16 | 37,085 | 37,083 | 0 |
| Window 18 | 137,201 | 1,129,202 | 992 |
| Window 18, malloc keeps its memory | 37,299 | 37,299 | 0 |

```bash
taskset -c 4 perf stat -e page-faults build/gcc-release/bench/replay_bench data/20261203T121213Z/BTCUSDT ladder18 load 100
# the same with 1100, and with "ladder" for window 16. Malloc keeps its memory with:
GLIBC_TUNABLES=glibc.malloc.mmap_threshold=1073741824:glibc.malloc.trim_threshold=4294967296 \
  taskset -c 4 build/gcc-release/bench/replay_bench data/20261203T121213Z/BTCUSDT ladder18 load 1000
```

- **Future work:** touch the memory once when the book is built, so that the first load is not slow.

## 18. simdjson is the default decoder

- **Options:** nlohmann/json 3.12.0; simdjson 5.3.0 On-Demand. A hand-written parser was not tried.
- **Numbers:** mean time to decode one recorded message. Each is checked to give the same result as nlohmann.

| | nlohmann, µs | simdjson, µs | Faster by |
|---|---|---|---|
| BTCUSDT | 39.9 [38.3-48.4] | 6.2 [6.1-8.5] | 6.4x |
| LTCBTC | 1.61 [1.57-1.65] | 0.20 [0.19-0.21] | 8.0x |

- **Choice:** simdjson, in the tools and later in the live client. nlohmann stays for comparison and for exchangeInfo.
- **Reason:** speed, and it passes the same tests. Unknown fields are skipped and not fully checked, which we accept.
- **Note:** the text is copied to add the room simdjson needs after it. That is in the times above.
- **Why not `-march=native`:** it makes On-Demand use its AVX2 code ("haswell") instead of plain code ("fallback"), but
  that gave no gain here. Our own number parsing took about 40% of the time in both builds in one profile each
  (the `perf record` above with `decode_bench data/20261203T121213Z/BTCUSDT simdjson 10`). We did not prove why
  AVX2 doesn't help.

## 19. Finding: decoding now costs more than the book

Full path with the defaults (simdjson, then ladder window 18), time per message. The decode and apply columns are parts of
the same runs. Median of 5 rounds, governor `performance`, run just after these defaults were set. There was
no heat throttling: 0 events in all 10 runs.

```bash
python3 bench/run_all.py data/20261203T121213Z --only pipeline --out results/pipeline
```

| | Decode | Apply | Decode + apply |
|---|---|---|---|
| BTCUSDT mean, µs | 5.92 | 1.42 | **7.33** [7.33-7.45] |
| BTCUSDT p50 | 4.85 | 1.15 | 6.01 |
| BTCUSDT p99 | 20.4 | 5.5 | 25.4 |
| BTCUSDT p99.9 | 29.3 | 11.2 | 37.9 |
| LTCBTC mean, µs | 0.205 | 0.020 | **0.226** [0.225-0.232] |

Decode + apply is timed as one interval with 3 clock reads.

- **On BTCUSDT, decoding is 81% of the mean time,** 4.2 times the cost of applying. On LTCBTC it is 91%.
- **The separate runs agree:** decoding 6.2 µs (decision 18) and applying 1.5 µs (10.3 ns times 144.5 changes per
  message, decision 17), both means on BTCUSDT.
- **So the next thing to optimise is decoding, not the book.**

## 20. IXWebSocket for the live connection

- **Options:** IXWebSocket 13.0.0; Boost.Beast; libwebsockets; writing the WebSocket protocol ourselves.
- **Numbers:** none. Latency on the network side is not what we measure (decision 22).
- **Choice:** [IXWebSocket 13.0.0](https://github.com/machinezone/IXWebSocket/releases/tag/v13.0.0), pinned with a
  hash in `CMakeLists.txt`. TLS through OpenSSL from the system (`libssl-dev`), zlib off. Its `HttpClient`
  fetches the snapshots, so there is one library for both.
- **Reason:** small, one CMake target, WebSocket and HTTPS in one, and it answers the server's pings by itself.
  Beast would need Boost and our own TLS and HTTP plumbing, which is more code to explain for a bonus.
- **Settings that matter:**
  - Automatic reconnection is **off** (`disableAutomaticReconnection`). After any new connection the book
    must be resynced, so reconnecting is our logic (decision 22).
  - Certificates and the host name are checked: `SocketTLSOptions` defaults to `caFile = "SYSTEM"` and
    `disable_hostname_validation = false`, and we don't change them.
- **Why 13.0.0 and not 12.1.0:** it is two weeks old at the time of writing, but its release notes fix bugs a
  reconnect loop hits: `stop()` could block forever (#609), a concurrent close could reopen the connection
  (#632), and state from the old connection could leak into the next (#610/#611).
- **Risks:** the README says the maintainer has little time for it now. The callback runs on the library's
  own thread, which decides our threading model (decision 21).

## 21. One thread writes the book

- **Options:** one writer and no locks; a mutex around the book; a queue from the socket thread to a book thread.
- **Choice:** one writer. IXWebSocket calls our callback on its socket thread, one frame at a time. Only
  that callback touches the decoder, the `Sequencer`, the buffer and the book. The main thread connects,
  reconnects, fetches snapshots and prints, and never touches the book.
- **How the two threads talk:** only atomics, no locks.
  - From the callback to the main thread: "I need a snapshot", "reconnect, because ...", the phase, the
    time of the last frame, the counters, the best prices and the latency histogram.
  - From the main thread to the callback: one snapshot slot. The main thread fills the string while the
    flag is false, then sets it with release. The callback reads it after seeing true with acquire, and
    sets it back to false when done. So the string is never used by both at once.
  - Counters use a plain atomic store of the old value plus one, not `fetch_add`: there is one writer, and
    a store needs no locked instruction.
- **Why not fetch the snapshot inside the callback:** a 5000-level snapshot takes one to a few seconds. In the
  callback it would stop the socket from being read for that long.
- **Why not reconnect inside the callback:** IXWebSocket's docs say not to call `stop()` from a callback.
- **When the snapshot is picked up:** at the start of every callback, pings included. On a quiet pair the
  server's ping every 20 s is enough to apply it.
- **Cost:** the main thread is blocked while it fetches a snapshot (one to a few seconds), so the status line
  and the watchdog check pause for that long. A third thread for fetching would avoid that, but it is not
  needed for one pair. Listed under the README's limitations.
- **Two timings:** update latency runs from the callback (or from the end of a snapshot load in the same
  callback) to after the apply. Snapshot apply time, kept in its own histogram, runs from taking the snapshot
  out of the slot to synced: decoding it, loading it and applying the buffered updates. So a snapshot load
  never shows up as an update's latency.
- **Checked with ThreadSanitizer:** no reports in a 60-second live run on BTCUSDT that had one forced gap
  (message 150, at about 19 s) and one forced reconnect (at 30 s). So the first sync, a resync through the
  slot on the same connection, and a reconnect with a full resync all ran under TSan. Summary of that run:
  572 messages, gaps 1, resyncs 2, reconnects 1, data errors 0, exit 0. Its latencies are TSan's, not
  ours. 60 seconds is a sample, not a proof: TSan only sees the interleavings that happened.

```bash
cmake -S . -B build/tsan -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_CXX_COMPILER=clang++ \
  -DCMAKE_CXX_FLAGS=-fsanitize=thread -DCMAKE_EXE_LINKER_FLAGS=-fsanitize=thread -DBUILD_TESTING=OFF
cmake --build build/tsan --target live
build/tsan/live BTCUSDT --duration 60 --drop-message 150 --force-reconnect-after 30
```

- **Display only:** the best bid and ask are four separate atomics. A reader can see a bid from one update and
  an ask from the next.

## 22. What the live client does when something fails

Binance's steps from web-socket-streams.md, "How to manage a local order book correctly", run unchanged in
the `Sequencer` (decision 9). Around them:

| What happens | What the client does | Why |
|---|---|---|
| A gap: `U` is above the book's id + 1 | Keeps the connection. The update that shows the gap starts a new buffer, and a new snapshot is fetched. | Binance: "restart the process from the beginning". The connection itself is fine. |
| A gap inside the buffer, found after the snapshot | The same, starting from that update. | |
| A snapshot older than the first buffered update | Fetches again. | Step 4: "go back to step 3". |
| The connection closes, fails, or can't connect | Reconnects after a backoff, then syncs from scratch. | Updates were lost while away. |
| No frame at all for 50 s, pings included | Reconnects the same way. | The server pings every 20 s. A quiet pair can go much longer without a depth update, so only frames count. |
| `serverShutdown` | Reconnects at once, no backoff. | "Please establish a new connection as soon as possible" ("Server Shutdown"). |
| 23 h 30 min on one connection | Reconnects at once, no backoff. | "A single connection ... is only valid for 24 hours". |
| More than 10,000 buffered updates | Reconnects. | A snapshot that never comes must not use up memory. |
| The snapshot request fails, or returns a bad body | Retries with backoff and keeps buffering. | |
| HTTP 429 or 418 | Waits for `Retry-After`, or 60 s without it. | "HTTP Return Codes": 418 means the IP was banned for ignoring 429s. |
| A number error (`TooManyDecimals`, `NotAMultiple`, `Overflow`) in an update or a snapshot | **Stops that pair** with the error. No retry. | A new snapshot would bring the same number (decision 10), so it would loop. |
| A malformed update, or invalid `U`/`u` | Stops the pair the same way. | It means the format changed. Resyncing can't fix that either. |
| Another event type | Counted and ignored. | |

- **Backoff:** the n-th wait in a row is between d/2 and d, where d = min(30 s, 250 ms × 2^n). The random half
  spreads out clients that failed together. The count resets once the book is synced again. Binance allows
  300 connections per 5 minutes per IP, far above this.
- **Snapshot rate:** a snapshot of 5000 levels costs weight 250. The limit is read from `exchangeInfo`
  (`REQUEST_WEIGHT`, per minute: 6,000 when we ran it). Snapshots may use half of it, so the client waits at
  least 5 s between two of them. That leaves room for anything else on the same IP.
- **Ping and pong:** IXWebSocket answers every ping with a pong. We send no pings.
- **Tests:** `tests/live_test.cpp` replays the made-up sample through a fake transport and a fake clock, and
  injects each fault above. CI never connects to Binance.
- **Live against the benchmark (README, "Live client"):** compared p50 to p50.
  - Pinned to core 4 with the governor at `performance`, the live update p50 on BTCUSDT was 7.7 µs. The
    benchmark's decode + apply p50 is 6.01 µs (decision 19), so live is about 1.7 µs (28%) slower. The p99
    is 27.9 against 25.4 µs.
  - The remainder is plausibly cold caches, because messages come 100 ms apart, plus the sequence check
    and publishing the best prices. This is one 3-minute sample, and cache misses were not counted, so it
    is not proven.
  - With the governor at `powersave` the p50 was 35.7 µs pinned and 46.2 µs not pinned.
