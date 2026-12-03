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
- **Must be fixed in phase 3:** in the live client (phase 4), every BTTCUSDT snapshot with such a level
  would be rejected, so the client would resync forever. Phase 3 has to fix the scaling, with a separate
  quantity scale or per-symbol scales.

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
