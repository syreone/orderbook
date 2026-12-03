# /// script
# requires-python = ">=3.12"
# dependencies = ["websockets==15.0.1"]
# ///
"""Record Binance spot depth updates and snapshots, exactly as received.

    uv run --locked --script tools/record.py --seconds 1800 BTCUSDT LTCBTC

Each pair gets its own connection and its own folder in data/<start time>/<PAIR>/:
    updates.jsonl       one raw depthUpdate message per line
    snapshot.json       the snapshot the book starts from
    check_<n>.json      later snapshots, to compare the replayed book with
    exchange_info.json  the pair's rules, for the price step (tick size)
    info.json           times, addresses, counts and whether the recording is complete

Uses public market data only, without an API key. It does not reconnect.
"""

import argparse
import asyncio
import datetime
import json
import pathlib
import signal
import sys
import time
import urllib.request

from websockets.asyncio.client import connect

# Binance faqs/market_data_only.md: these addresses serve public market data only.
REST = "https://data-api.binance.vision/api/v3"
STREAM = "wss://data-stream.binance.vision/ws"
SNAPSHOT_LEVELS = 5000  # rest-api.md, "Order book": weight 250 for 1001-5000 levels
SNAPSHOT_TRIES = 10
CHECK_SNAPSHOTS = 5


class RecordingError(Exception):
    pass


async def get(path):
    """Fetch raw bytes. An HTTP error is never retried: rest-api.md, "IP Limits", says
    that not backing off after a 429 leads to a ban (418)."""

    def fetch():
        with urllib.request.urlopen(f"{REST}/{path}", timeout=20) as response:
            return response.read()

    return await asyncio.to_thread(fetch)


class PairRecorder:
    def __init__(self, symbol, folder, seconds, stop):
        self.symbol = symbol
        self.folder = folder
        self.seconds = seconds
        self.stop = stop  # shared by all pairs
        self.first_message = asyncio.Event()
        self.first_id = None
        self.last_id = None
        self.messages = 0
        self.checks = 0

    async def run(self):
        self.folder.mkdir(parents=True)
        # web-socket-streams.md: "All symbols for streams are lowercase".
        url = f"{STREAM}/{self.symbol.lower()}@depth@100ms"
        started = datetime.datetime.now(datetime.UTC)
        reason = "finished"
        try:
            self.save("exchange_info.json", await get(f"exchangeInfo?symbol={self.symbol}"))
            # The library answers the server's pings.
            async with connect(url) as socket:
                await self.run_tasks(socket)
        except Exception as error:
            reason = f"{type(error).__name__}: {error}"
        finally:
            complete = reason == "finished"
            if not complete:
                self.stop.set()  # one failure, such as a rate limit, stops every pair
            info = {
                "symbol": self.symbol,
                "stream": url,
                "rest": REST,
                "started_utc": started.isoformat(),
                "ended_utc": datetime.datetime.now(datetime.UTC).isoformat(),
                "messages": self.messages,
                "check_snapshots": self.checks,
                "complete": complete,
                "reason": reason,
            }
            self.save("info.json", (json.dumps(info, indent=2) + "\n").encode())
            print(f"{self.symbol}: {self.messages} messages, {reason}", flush=True)
        return complete

    async def run_tasks(self, socket):
        """Run until the snapshots and the time are done. Any task that ends early with
        an error ends the recording."""
        reader = asyncio.create_task(self.read(socket))
        snapshots = asyncio.create_task(self.take_snapshots())
        stopper = asyncio.create_task(self.stop.wait())
        tasks = {reader, snapshots, stopper}
        try:
            done, _ = await asyncio.wait(tasks, return_when=asyncio.FIRST_COMPLETED)
            for task in done:
                task.result()  # raises the task's error, if it had one
            if snapshots not in done:
                raise RecordingError("stopped early")
        finally:
            for task in tasks:
                task.cancel()
            await asyncio.gather(*tasks, return_exceptions=True)

    async def read(self, socket):
        with open(self.folder / "updates.jsonl", "w", encoding="utf-8", newline="") as file:
            async for text in socket:
                message = json.loads(text)
                if message.get("e") == "serverShutdown":
                    raise RecordingError("the server is shutting down")
                if message.get("e") != "depthUpdate" or "\n" in text:
                    raise RecordingError("unexpected message")
                # "Normally, U of the next event is equal to u + 1 of the previous event."
                if self.last_id is not None and message["U"] != self.last_id + 1:
                    raise RecordingError(f"gap after update {self.last_id}")
                file.write(text + "\n")
                self.messages += 1
                self.last_id = message["u"]
                if self.first_id is None:
                    self.first_id = message["U"]
                    self.first_message.set()
        raise RecordingError("the connection closed")

    async def take_snapshots(self):
        # "Buffer the events received from the stream. Note the U of the first event you
        # received." Only then is the snapshot requested.
        start = time.monotonic()
        await self.first_message.wait()
        for _ in range(SNAPSHOT_TRIES):
            raw = await self.snapshot()
            # "If the lastUpdateId from the snapshot is strictly less than the U from
            # step 2, go back to step 3."
            if json.loads(raw)["lastUpdateId"] >= self.first_id:
                break
            await asyncio.sleep(1)
        else:
            raise RecordingError("every snapshot was older than the first update")
        self.save("snapshot.json", raw)

        for number in range(1, CHECK_SNAPSHOTS + 1):
            await sleep_until(start + self.seconds * number / (CHECK_SNAPSHOTS + 1))
            self.save(f"check_{number}.json", await self.snapshot())
            self.checks = number
        await sleep_until(start + self.seconds)

    async def snapshot(self):
        return await get(f"depth?symbol={self.symbol}&limit={SNAPSHOT_LEVELS}")

    def save(self, name, raw):
        (self.folder / name).write_bytes(raw)


async def sleep_until(moment):
    await asyncio.sleep(max(0, moment - time.monotonic()))


async def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("symbols", nargs="+", metavar="PAIR")
    parser.add_argument("--seconds", type=float, default=1800)
    parser.add_argument("--out", type=pathlib.Path, default=pathlib.Path("data"))
    options = parser.parse_args()

    stop = asyncio.Event()
    for number in (signal.SIGINT, signal.SIGTERM):
        asyncio.get_running_loop().add_signal_handler(number, stop.set)

    folder = options.out / datetime.datetime.now(datetime.UTC).strftime("%Y%m%dT%H%M%SZ")
    print(f"Recording to {folder}", flush=True)
    recorders = [PairRecorder(s, folder / s, options.seconds, stop) for s in options.symbols]
    results = await asyncio.gather(*(recorder.run() for recorder in recorders))
    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(asyncio.run(main()))
