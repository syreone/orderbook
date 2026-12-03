#!/usr/bin/env python3
"""Runs every benchmark and writes results/.

    python3 bench/run_all.py data/<start time>

Build first: cmake --preset gcc-release && cmake --build --preset gcc-release, and the same
with gcc-native. Needs the pairs BTCUSDT and LTCBTC in the folder. Uses perf if it is allowed.
"""
import argparse
import collections
import csv
import datetime
import os
import pathlib
import random
import shlex
import statistics
import subprocess
import sys
import time

CORE = 4  # a fast core. Its sibling shares its caches, so it must stay idle.
SIBLING = 5
COOL_C = 65  # degrees Celsius. Every run starts below this if it can.
PAIRS = ["BTCUSDT", "LTCBTC"]
BOOKS = ["map", "pool", "vector", "ladder"]
EXTRA = [*BOOKS, "vector_front"]  # vector_front only shows what the other order costs
WINDOWS = ["ladder13", "ladder15", "ladder17", "ladder18", "ladder19", "ladder20"]
EVENTS = ["cycles", "instructions", "branch-misses", "L1-dcache-load-misses", "l2_rqsts.miss",
          "mem_load_retired.l3_miss"]
SYSTEM_CPU = pathlib.Path("/sys/devices/system/cpu")

Job = collections.namedtuple("Job", "suite build pair book param command")


def read(path):
    try:
        return pathlib.Path(path).read_text().strip()
    except OSError:
        return "unknown"


def jobs_for(folder, perf_works):
    jobs = []

    def add(suite, build, pair, book, param, program, *arguments, prefix=()):
        path = f"build/{build}/bench/{program}"
        where = f"{folder}/{pair}"
        jobs.append(Job(suite, build, pair, book, str(param),
                        [*prefix, path, where, book, *map(str, arguments)]))

    for pair in PAIRS:
        passes = {"latency": 5, "throughput": 10, "cold": 1, "load": 2000}
        if pair == "LTCBTC":  # 180 times fewer changes
            passes |= {"latency": 50, "throughput": 500}
        for book in EXTRA:
            for mode, count in passes.items():
                add("replay", "gcc-release", pair, book, mode, "replay_bench", mode, count)
            for mode in ["latency", "throughput"]:
                add("replay", "gcc-native", pair, book, mode, "replay_bench", mode, passes[mode])
            add("memory", "gcc-release", pair, book, "", "memory_bench")
        # The default setup from JSON text to updated book. Both steps are timed.
        add("pipeline", "gcc-release", pair, "ladder18", "pipeline", "replay_bench", "pipeline",
            passes["latency"])
        # The old way to load a snapshot, to show what the one pass saves.
        add("replay", "gcc-release", pair, "vector_sort_load", "load", "replay_bench", "load",
            passes["load"])
        for book in WINDOWS:
            for mode, count in passes.items():
                add("replay", "gcc-release", pair, book, mode, "replay_bench", mode, count)
            add("memory", "gcc-release", pair, book, "", "memory_bench")
        for size in [100, 1000, 10_000, 100_000]:
            for book in BOOKS:
                add("synthetic", "gcc-release", pair, book, size, "synthetic_bench", size,
                    1_000_000)
        for decoder in ["nlohmann", "simdjson"]:
            for build in ["gcc-release", "gcc-native"]:
                count = 2 if pair == "BTCUSDT" else 20
                add("decode", build, pair, decoder, "", "decode_bench", count)
        if perf_works:
            # Loading and decoding happen once, so the difference of these two is the replay.
            for book in [*EXTRA, "ladder18"]:
                base = 5 if pair == "BTCUSDT" else 100
                for count in [base, base * 5]:
                    add("perf", "gcc-release", pair, book, count, "replay_bench", "throughput",
                        count, prefix=["perf", "stat", "-x;", "-e",
                                       ",".join(f"cpu_core/{event}/u" for event in EVENTS)])
    for book in EXTRA:
        add("micro", "gcc-release", "BTCUSDT", book, "", "micro_bench", "--benchmark_format=csv")
    return jobs


def cpu_busy(core):
    """(busy, total) clock ticks since boot."""
    for line in read("/proc/stat").splitlines():
        fields = line.split()
        if fields[0] == f"cpu{core}":
            ticks = [int(x) for x in fields[1:9]]
            return sum(ticks) - ticks[3] - ticks[4], sum(ticks)
    return 0, 0


def temperature():
    for zone in pathlib.Path("/sys/class/thermal").glob("thermal_zone*"):
        if read(zone / "type") == "x86_pkg_temp":
            return int(read(zone / "temp")) / 1000
    return 0.0


def frequency():
    text = read(SYSTEM_CPU / f"cpu{CORE}/cpufreq/scaling_cur_freq")
    return int(text) // 1000 if text.isdigit() else 0


def throttled():
    folder = SYSTEM_CPU / f"cpu{CORE}/thermal_throttle"
    return [read(folder / name) for name in ["core_throttle_count", "package_throttle_count"]]


def cool_down():
    """A hot laptop slows itself down, so wait until it is cooler. At most 30 s."""
    waited = 0.0
    while temperature() > COOL_C and waited < 30:
        time.sleep(0.5)
        waited += 0.5
    return waited


def run(job):
    """Returns the metrics and what the CPU was doing."""
    waited, throttles = cool_down(), int(throttled()[0])
    start_temperature, busy = temperature(), cpu_busy(SIBLING)
    environment = os.environ | {"LC_ALL": "C"}
    process = subprocess.Popen(["taskset", "-c", str(CORE), *job.command], env=environment,
                               text=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    speeds = []
    while process.poll() is None and len(speeds) < 600:
        time.sleep(0.2)
        speeds.append(frequency())
    out, err = process.communicate()
    if process.returncode != 0:
        raise SystemExit(f"failed: {' '.join(job.command)}\n{err}")
    after = cpu_busy(SIBLING)
    state = {"cooled_s": waited, "temperature_c": start_temperature,
             "throttles": int(throttled()[0]) - throttles,
             "mhz_median": statistics.median(speeds),
             "sibling_busy_percent":
                 round(100 * (after[0] - busy[0]) / max(1, after[1] - busy[1]), 1)}
    metrics = {}
    for line in out.splitlines():
        fields = line.split(",")
        if job.suite == "micro":
            if len(fields) > 3 and fields[0] != "name":
                metrics[fields[0].strip('"') + "_ns"] = float(fields[3])  # CPU time
        elif len(fields) == 2 and not line.startswith("#"):
            metrics[fields[0]] = float(fields[1])
    if job.suite == "perf":
        metrics = {}
        for line in err.splitlines():
            fields = line.split(";")
            if len(fields) > 4:
                name = fields[2].removeprefix("cpu_core/").removesuffix("/u")
                metrics[name] = float(fields[0])
                if float(fields[4]) < 99:
                    print(f"  warning: perf counted {name} only {fields[4]}% of the time")
    return metrics, state


def check_same_books(rows):
    """All books must end equal, otherwise a timing means nothing."""
    seen = collections.defaultdict(set)
    for row in rows:
        if row["metric"] == "checksum":
            seen[row["suite"], row["pair"], row["param"]].add(row["value"])
    different = [key for key, values in seen.items() if len(values) != 1]
    if different:
        raise SystemExit(f"the books differ: {different}")


def per_change(rows):
    """perf counts per level change, from the difference between many and few passes."""
    changes = {row["pair"]: row["value"] for row in rows if row["metric"] == "changes"}
    groups = collections.defaultdict(dict)
    for row in rows:
        if row["suite"] == "perf":
            key = row["repeat"], row["build"], row["pair"], row["book"], row["metric"]
            groups[key][int(row["param"])] = row["value"]
    for (repeat, build, pair, book, metric), counts in groups.items():
        few, many = sorted(counts)
        yield {"repeat": repeat, "suite": "perf", "build": build, "pair": pair, "book": book,
               "param": "difference", "metric": f"{metric}_per_change",
               "value": (counts[many] - counts[few]) / (many - few) / changes[pair]}


def write(path, rows):
    with open(path, "w", newline="") as file:
        writer = csv.DictWriter(file, fieldnames=list(rows[0]), lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)


def machine():
    def output(*command):
        result = subprocess.run(command, capture_output=True, text=True,
                                env=os.environ | {"LC_ALL": "C"}, check=False)
        return result.stdout.strip() or result.stderr.strip()

    commands = read("build/gcc-release/compile_commands.json")
    lines = [f"date: {datetime.datetime.now(datetime.UTC):%Y-%m-%d %H:%M} UTC",
             f"command: python3 {shlex.join(sys.argv)}",
             f"commit: {output('git', 'rev-parse', '--short', 'HEAD')}",
             f"uncommitted files: {output('git', 'status', '--porcelain') or 'none'}",
             f"kernel: {output('uname', '-sr')}",
             f"compiler: {output('g++', '--version').splitlines()[0]}",
             "flags: gcc-release -O3 -DNDEBUG, gcc-native adds -march=native",
             f"checked in compile_commands.json: {'-O3 -DNDEBUG' in commands}",
             f"fast (P) CPUs: {read('/sys/devices/cpu_core/cpus')}",
             f"slow (E) CPUs: {read('/sys/devices/cpu_atom/cpus')}",
             f"benchmarks on CPU {CORE}, kept free: CPU {SIBLING} (same core)"]
    for cpu in sorted(SYSTEM_CPU.glob("cpu[0-9]*"), key=lambda path: int(path.name[3:])):
        lines.append(f"  {cpu.name}: core shared by CPUs "
                     f"{read(cpu / 'topology/thread_siblings_list')}, max "
                     f"{int(read(cpu / 'cpufreq/cpuinfo_max_freq') or 0) // 1000} MHz")
    cpufreq = SYSTEM_CPU / f"cpu{CORE}/cpufreq"
    lines += [f"governor: {read(cpufreq / 'scaling_governor')}",
              f"energy preference: {read(cpufreq / 'energy_performance_preference')}",
              f"turbo off: {read(SYSTEM_CPU / 'intel_pstate/no_turbo')}",
              f"perf_event_paranoid: {read('/proc/sys/kernel/perf_event_paranoid')}",
              "", output("lscpu", "--extended=CPU,CORE,SOCKET,MAXMHZ"), "",
              "\n".join(line for line in output("lscpu").splitlines() if line.startswith(
                  ("Model name", "L1", "L2", "L3"))),
              "", output("lscpu", "-C"), "caches of CPU 4, by level (size, shared with): " + ", ".join(
                  f"{read(path / 'level')} {read(path / 'type')} {read(path / 'size')} "
                  f"({read(path / 'shared_cpu_list')})"
                  for path in sorted((SYSTEM_CPU / f"cpu{CORE}/cache").glob("index*"))),
              "", output("free", "-m"), ""]
    return "\n".join(lines)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("folder")
    parser.add_argument("--repeats", type=int, default=5)
    parser.add_argument("--seed", type=int, default=20261203)
    parser.add_argument("--out", default="results")
    parser.add_argument("--only", help="run only this suite, for example pipeline")
    options = parser.parse_args()
    os.chdir(pathlib.Path(__file__).resolve().parent.parent)
    os.sched_setaffinity(0, set(range(os.cpu_count())) - {CORE, SIBLING})

    perf_works = subprocess.run(["perf", "stat", "-e", "cpu_core/cycles/u", "true"],
                                capture_output=True, check=False).returncode == 0
    if not perf_works:
        print("WARNING: perf is not allowed, so there will be no cache-miss numbers", flush=True)
    jobs = jobs_for(options.folder, perf_works)
    if options.only:
        jobs = [job for job in jobs if job.suite == options.only]
    out = pathlib.Path(options.out)
    out.mkdir(parents=True, exist_ok=True)
    (out / "machine.txt").write_text(machine())
    shuffler = random.Random(options.seed)
    rows, runs, environment = [], [], []

    def record_environment(repeat, when):
        core, package = throttled()
        environment.append({"repeat": repeat, "when": when, "temperature_c": temperature(),
                            "cpu_mhz": frequency(), "core_throttle_count": core,
                            "package_throttle_count": package,
                            "load_1min": read("/proc/loadavg").split()[0]})

    for repeat in range(1, options.repeats + 1):
        # A new order every time, so a laptop that gets slower hurts every book alike.
        order = jobs[:]
        shuffler.shuffle(order)
        record_environment(repeat, "start")
        for number, job in enumerate(order, 1):
            print(f"repeat {repeat}, {number}/{len(order)}: {' '.join(job.command[-5:])}",
                  flush=True)
            metrics, state = run(job)
            key = {"repeat": repeat, "suite": job.suite, "build": job.build, "pair": job.pair,
                   "book": job.book, "param": job.param}
            runs.append({"order": number, **key, **state})
            rows += [{**key, "metric": name, "value": value} for name, value in metrics.items()]
        record_environment(repeat, "end")
        check_same_books(rows)
        write(out / "raw.csv", rows)  # after every repeat, so a crash loses little
        write(out / "runs.csv", runs)
        write(out / "environment.csv", environment)

    rows += per_change(rows)
    groups = collections.defaultdict(list)
    for row in rows:
        groups[tuple(row[k] for k in ["suite", "build", "pair", "book", "param", "metric"])].append(
            row["value"])
    write(out / "summary.csv", [
        dict(zip(["suite", "build", "pair", "book", "param", "metric"], key)) |
        {"median": statistics.median(values), "min": min(values), "max": max(values),
         "repeats": len(values)} for key, values in sorted(groups.items())])


if __name__ == "__main__":
    main()
