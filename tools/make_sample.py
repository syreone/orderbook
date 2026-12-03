"""Write the made-up recording used by the tests. It contains no market data.

    python3 tools/make_sample.py tests/sample_recording

The same seed always gives the same files.
"""

import json
import pathlib
import random
import sys

UPDATES = 400
START_ID = 1000
MID = 10000  # prices are in cents
rng = random.Random(2026)


def below(limit):
    # random() gives the same numbers in every Python version. randrange() may not.
    return int(rng.random() * limit)


def price(cents):
    return f"{cents // 100}.{cents % 100:02d}000000"


def quantity(milli):
    return f"{milli // 1000}.{milli % 1000:03d}00000"


def snapshot(bids, asks, update_id):
    return {
        "lastUpdateId": update_id,
        "bids": [[price(p), quantity(q)] for p, q in sorted(bids.items(), reverse=True)],
        "asks": [[price(p), quantity(q)] for p, q in sorted(asks.items())],
    }


def change(side, direction):
    """Change up to 4 prices. Bids stay below MID and asks above, so they never cross."""
    out = {}
    for _ in range(below(5)):
        cents = MID + direction * (1 + below(150))
        # 35% deletes. Some hit prices that are not there.
        amount = 0 if below(100) < 35 else 1 + below(5000)
        out[cents] = amount
        if amount == 0:
            side.pop(cents, None)
        else:
            side[cents] = amount
    return [[price(p), quantity(q)] for p, q in out.items()]


def main():
    folder = pathlib.Path(sys.argv[1])
    folder.mkdir(parents=True, exist_ok=True)

    def save(name, text):
        (folder / name).write_text(text + "\n", encoding="utf-8")

    bids = {MID - 1 - 2 * i: 1 + below(5000) for i in range(50)}
    asks = {MID + 1 + 2 * i: 1 + below(5000) for i in range(50)}
    lines = []
    last = START_ID
    for number in range(1, UPDATES + 1):
        first = last + 1
        last = first + below(5)
        update = {"e": "depthUpdate", "E": 1700000000000 + 100 * number, "s": "MADEUP"}
        update |= {"U": first, "u": last, "b": change(bids, -1), "a": change(asks, 1)}
        lines.append(json.dumps(update, separators=(",", ":")))
        # The snapshot ends exactly on an update, which is the edge case of step 5.
        if number == 5:
            save("snapshot.json", json.dumps(snapshot(bids, asks, last)))
        if number in (200, UPDATES):
            save(f"check_{number // 200}.json", json.dumps(snapshot(bids, asks, last)))
    save("updates.jsonl", "\n".join(lines))
    tick = {"filterType": "PRICE_FILTER", "tickSize": "0.01000000"}
    step = {"filterType": "LOT_SIZE", "stepSize": "0.00100000"}
    save("exchange_info.json", json.dumps({"symbols": [{"filters": [tick, step]}]}))


main()
