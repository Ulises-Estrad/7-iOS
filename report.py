"""Summarize a saved RR7 diagnostic log without printing device paths or names."""
import re
import sys
from collections import Counter
from pathlib import Path
from statistics import median


def summary(log):
    build = re.search(r"Ridge Racer 7 build (\d+)", log)
    if build:
        print("Build", build[1])
    intervals = [(float(t), int(n), int(l), int(s)) for t, n, l, s in re.findall(
        r"(\d+\.\d+) +frame intervals=(\d+) over20ms=(\d+) over40ms=(\d+)", log)]
    values = {}
    for n, w, h, lit, full in re.findall(
            r"frame=(\d+) source=(\d+)x(\d+) peak=\d+ lit=(\d+)/(\d+)", log):
        if int(full):
            values[int(n)] = (w, h, int(lit) / int(full))
    hud = {int(n): int(k) for n, k in re.findall(r"HUD frame=(\d+) kind=(\d+)", log)}
    gpu = [(int(n), float(d), int(total)) for n, d, total in re.findall(
        r"gpu frame=(\d+) ms=(\d+(?:\.\d+)?) stageKB=\d+ held=\d+ total=(\d+)", log)]
    print("Game_DJ open failures", len(re.findall(r"(?i)\[fs\] open FAIL [^\n]*game_dj\.nub", log)))
    print("Metal errors", log.count("Metal error:"))
    if hud:
        print("Sampled HUD kinds", dict(sorted(Counter(hud.values()).items())))
    if gpu:
        spans = [ms for _, ms, _ in gpu if ms > 0]
        if spans:
            print("Sampled GPU ms, median / max", round(median(spans), 2), max(spans))
        race = [ms for frame, ms, _ in gpu if hud.get(frame) == 2 and ms > 0]
        if race:
            print("Race HUD GPU samples, median / max ms", len(race), round(median(race), 2), max(race))
        print("Total held through last sample", max(x[2] for x in gpu))
    for slot, label in enumerate(("machine", "race-a", "race-b"), 1):
        sample = re.search(rf"game preview={slot} frame=(\d+) size=(\d+x\d+) stored=1", log)
        if sample:
            print(label, "frame", sample[1], sample[2])
    audio = re.findall(r"audio blocks=\d+(?: [a-zA-Z]+=[0-9.]+)*", log)
    if audio:
        print(audio[-1].strip())
    # The order of the command-buffer completion callbacks may vary. Match
    # consecutive samples by frame number.
    pairs = {}
    for i, (w, h, v) in values.items():
        if i % 300 == 0 and i + 1 in values and (w, h) == values[i + 1][:2]:
            pairs[i] = abs(v - values[i + 1][2]) * 100
    if pairs:
        print("Largest adjacent source lit-area changes in percentage points",
              [(k, round(v, 1)) for k, v in sorted(pairs.items(), key=lambda kv: -kv[1])[:5]])
    # Each time stamp ends a window. The first window has no known start.
    # Suppress rate estimates where the log omitted an interval.
    if not intervals:
        print("No complete interval windows yet.")
        return
    print("Window end (s) | scheduled FPS | >20ms | >40ms | count")
    tick = [(float(t), int(d)) for t, d in re.findall(
        r"(\d+\.\d+) +ticks=\d+ flips=\d+ presented=\d+ drawables=(\d+)", log)]
    for i, (end, n, late, slow) in enumerate(intervals):
        fps = "-"
        if i and end > intervals[i - 1][0]:
            start = intervals[i - 1][0]
            points = [d for t, d in tick if start < t < end]
            if len(points) < 2 or max(points) - min(points) <= n:
                fps = f"{n / (end - start):.2f}"
        print(f"{end:14.3f} {fps:>15} {late:7} {slow:7} {n:7}")


if __name__ == "__main__":
    if len(sys.argv) < 2:
        raise SystemExit("Run python report.py Startup.log [Previous.log ...]")
    for arg in sys.argv[1:]:
        path = Path(arg)
        print(path.name)
        summary(path.read_text(encoding="utf8", errors="replace"))
