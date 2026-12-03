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
