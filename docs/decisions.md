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

## 12. The ladder has 65,536 ticks per side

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
- **Choice:** 65,536. Levels outside it go to a sorted vector, the same one VectorBook uses.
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
| 1000 new levels | 1000 | 0 | 1 | 1 |
| Deleting them | 0 | 0 | 0 | 0 |
| Adding them again | 1000 | 0 | 0 | 0 |
| Loading the snapshot | 4000 | 9 | 4 | 4 |

- **Choice:** the test requires 0 for quantity changes and for deleting a missing level. The rest is a report.
- **Reason:** all memory comes from `new`, including the pool's, so nothing is missed.
- **Careful with the 0 for PoolMapBook:** its pool had spare room left from loading the snapshot.
  It takes memory in large chunks, so a bigger burst of new levels would allocate too.
  The 1 of the vector and the ladder is a vector growing.
