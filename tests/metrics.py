"""Recalculate warm and resource gates from the unrounded local CSV files."""
import argparse
import csv
import math
from collections import defaultdict
from pathlib import Path

parser = argparse.ArgumentParser()
parser.add_argument("directory", nargs="?", type=Path, default=Path(".build/bench"))
parser.add_argument("--feedback", type=Path)
parser.add_argument("--navigation", type=Path)
parser.add_argument("--fresh", type=Path)
args = parser.parse_args()
failures = []


def check(condition, reason):
    if not condition:
        failures.append(reason)


def rows(path):
    with path.open(newline="", encoding="utf-8-sig") as fp:
        return list(csv.DictReader(fp))


def percentile(values, fraction):
    return sorted(values)[math.ceil(len(values) * fraction) - 1]


def timings(path, expected, limit, minimum=30):
    groups = defaultdict(list)
    for row in rows(path):
        groups[row["sample"]].append(row)
    check(set(groups) == set(expected), f"Unexpected case list in {path.name}")
    print(f"{path.name}  n  median_ms  p95_ms  max_ms")
    for label in expected:
        sample = groups[label]
        times = [float(row["milliseconds"]) for row in sample]
        runs = {int(row["run"]) for row in sample}
        if len(times) < minimum or runs != set(range(1, len(times) + 1)):
            failures.append(f"{label} missing or duplicate runs")
            continue
        check(all(math.isfinite(v) and v >= 0 for v in times), f"{label} invalid times")
        median, upper = percentile(times, .50), percentile(times, .95)
        print(f"{label:12} {len(times):3} {median:9.3f} {upper:8.3f} {max(times):8.3f}")
        check(upper <= limit(label), f"{label} p95 exceeds {limit(label)} ms")


timings(args.directory / "startup.csv", ["empty"] + [f"o{i:02}" for i in range(1, 11)],
        lambda name: 500 if name == "empty" else 1000)
if args.feedback:
    timings(args.feedback, ["open", "render", "search", "print"], lambda _: 100)
if args.fresh:
    print("Fresh unbuffered file copies, no system cache reset or reboot")
    timings(args.fresh, ["empty"] + [f"o{i:02}" for i in range(1, 11)],
            lambda name: 1000 if name == "empty" else 2000, minimum=20)

if args.navigation:
    pairs = defaultdict(list)
    for row in rows(args.navigation):
        pairs[int(row["sidebar"]), int(row["page"])].append(row)
    print("sidebar  target_page  n  median_command_ms  p95_command_ms  p95_with_redraw_ms")
    for sidebar in [0, 1]:
        for page in range(2, 10):
            values = pairs[sidebar, page]
            calls = [float(v["command_ms"]) for v in values]
            totals = [float(v["command_ms"]) + float(v["repaint_ms"]) for v in values]
            n = len(values)
            if n < 30 or {int(v["run"]) for v in values} != set(range(1, n+1)):
                failures.append(f"Incomplete navigation sample for sidebar {sidebar}, page {page}")
                continue
            p95 = percentile(totals, .95)
            print(f"{sidebar:4} {page:12} {n:6} {percentile(calls, .5):18.3f} "
                  f"{percentile(calls, .95):15.3f} {p95:19.3f}")
            check(p95 <= 100, f"Navigation exceeds 100 ms p95 for sidebar {sidebar}, page {page}")

memory = rows(args.directory / "memory.csv")
expected = {"empty", "ordinary", "settled-reading", "with-sidebar"} | {f"s{i:02}" for i in range(1, 7)}
check({row["sample"] for row in memory} == expected and len(memory) == len(expected),
      "Missing or duplicate memory cases")
print("MiB              private  working  peak_private  peak_working  idle_pct")
for row in memory:
    name = row["sample"]
    private, working, peak, peak_working = [
        int(row[key]) / 1048576 for key in ("private", "working", "peak_private", "peak_working")
    ]
    idle = float(row["idle_percent"])
    print(f"{name:16} {private:7.2f} {working:8.2f} {peak:13.2f} {peak_working:13.2f} {idle:9.5f}")
    check(0 < private <= peak and 0 < working <= peak_working, f"{name} invalid memory sample")
    if name in ("empty", "settled-reading"):
        check(0 <= idle < .1, f"{name} idle exceeds target or is missing")
    if name == "empty":
        check(private <= 35, "Empty window exceeds 35 MiB private bytes")
    elif name.startswith("s0"):
        check(peak <= 384, f"{name} exceeds 384 MiB peak")
    else:
        check(private <= 150, f"{name} exceeds 150 MiB private bytes")
if failures:
    raise SystemExit("\n".join(failures))
print("PASS measured warm, memory and idle gates for this host. Controlled cold runs are separate.")
