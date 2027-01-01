"""Summarize a saved RR7 diagnostic log without printing device paths or names."""
import re
import sys
from collections import Counter
from pathlib import Path
from statistics import median


COURSES = {1: "Laketop Parkway", 2: "Midtown Parkway", 3: "Mist Falls",
           4: "Old Central", 5: "Seaside Route 765"}


def av_runs(log):
    """Keep visits separate. Never extrapolate a short visit to a minute."""
    pattern = (r"AV timing course=(\d+) visit=(\d+) complete=([01]) intervals=(\d+) "
               r"elapsedMs=([\d.]+) fps=([\d.]+) p50=(\d+) p95=(\d+) p99=(\d+) "
               r"worst=([\d.]+) over20=(\d+) over40=(\d+) dropped=(\d+) unordered=(\d+)\b")
    for row in re.finditer(pattern, log):
        course, visit, complete, count = map(int, row.group(1, 2, 3, 4))
        ms = float(row[5])
        if course not in COURSES or not count or not ms:
            continue
        yield dict(course=COURSES[course], visit=visit, complete=bool(complete) and ms >= 60000,
                   count=count, seconds=ms/1000, fps=1000*count/ms,
                   percentiles=tuple(map(int, row.group(7, 8, 9))), worst=float(row[10]),
                   over20=int(row[11]), over40=int(row[12]), dropped=int(row[13]), unordered=int(row[14]))


def print_courses(log):
    runs = list(av_runs(log))
    if runs:
        print("AV Player by visit, measured from displayed frames")
        print("course | visit | status | seconds | FPS | p50/95/99 ms | worst ms | >20/40 ms | dropped | unordered")
    for r in runs:
        status = "complete" if r["complete"] else "partial"
        tail = "/".join("250+" if x == 250 else str(x) for x in r["percentiles"])
        print(f"{r['course']} | {r['visit']} | {status} | {r['seconds']:.2f} | {r['fps']:.2f} | "
              f"{tail} | {r['worst']:.2f} | {r['over20']}/{r['over40']} | {r['dropped']} | {r['unordered']}")
    samples = {}
    for row in re.finditer(r"body frame=\d+ course=(\d+) submitted=(\d+) visible=(\d+) "
                           r"transforms=(\d+) seen=(\d+) cube=(\d+) live=(\d+) skipped=(\d+)", log):
        course, submitted, visible, transforms, seen, cube, live, skipped = map(int, row.groups())
        if course not in COURSES:
            continue
        stats = samples.setdefault(course, Counter())
        stats.update(samples=1, blank=int(submitted > 0 and visible == 0), cubes=cube, live=live, skipped=skipped)
        stats["peak"] = max(stats["peak"], transforms)
        stats["seen"] = max(stats["seen"], seen)
    for course, s in sorted(samples.items()):
        print(f"{COURSES[course]} | {s['samples']} GPU samples | peak body transforms {s['peak']} "
              f"| peak visible transforms {s['seen']} | no visible parts {s['blank']} "
              f"| live reflection draws {s['live']}/{s['cubes']} | skipped draws {s['skipped']}")


def diagnostic_windows(log):
    """Match timing to a course visit and exclude audio samples spanning its edges."""
    clock = re.compile(r"^\s*(\d+\.\d+)\s+(AV timing|submit|bank|ticks|audio|effects)\b(.*)$")
    samples, visits = [], []
    for line in log.splitlines():
        m = clock.match(line)
        if not m:
            continue
        t, kind = float(m[1]), m[2]
        values = {k: float(x) for k, x in re.findall(r"([a-zA-Z]+)=(\d+(?:\.\d+)?)", m[3])}
        if kind == "AV timing":
            if values.get("course") in COURSES and values.get("elapsedMs") and "visit" in values:
                visits.append((t - values["elapsedMs"]/1000, t, int(values["course"]), int(values["visit"])))
        else:
            samples.append((t, kind, values))
    for start, end, course, visit in visits:
        cpu, gpu, audio, effects, thermals = Counter(), Counter(), Counter(), Counter(), []
        previous = last = None
        for t, kind, row in samples:
            if t < start or t > end:
                continue
            if kind == "ticks" and "thermal" in row:
                thermals.append(int(row["thermal"]))
            if kind in ("bank", "submit") and row.get("visit") == visit and row.get("n"):
                if kind == "bank" and row.get("stream") in ((5, 6) if course == 5 else (course,)):
                    agg, fields, late = cpu, ("guest", "wait"), "overCPU"
                elif kind == "submit" and row.get("course") == course and row.get("phase") in (3, 9):
                    agg, fields, late = gpu, ("sync", "encode", "drawable", "final", "queue", "gpu"), "overGPU"
                else:
                    continue
                if not all(k in row for k in (*fields, late)):
                    continue
                n = int(row["n"])
                if (kind == "bank" and row.get("cpuSamples") == n and
                        "threadMs" in row and 0 <= row["threadMs"] <= row["guest"] + .1):
                    # Only include complete samples. Older devices/logs may
                    # have no per-thread CPU clock, so keep their prior output.
                    agg["runTotal"] += min(row["threadMs"], row["guest"])*n
                    agg["wallTotal"] += row["guest"]*n
                    agg["samples"] += n
                agg["frames"] += n
                agg["over"] += int(row[late])
                for k in fields:
                    agg[k] += row[k]*n
            if kind == "audio" and all(k in row for k in ("blocks", "gaps", "queueFull")):
                last = None
                if previous and row["blocks"] > previous["blocks"]:
                    delta = {k: int(row[k]-previous[k]) for k in ("blocks", "gaps", "queueFull")}
                    if min(delta.values()) >= 0:
                        audio.update(delta)
                        last = t
                previous = row
            elif kind == "effects" and last is not None and 0 <= t-last < .5:
                last = None
                if not all(k in row for k in ("jobs", "mixUs", "over", "worstUs", "longest")):
                    continue
                effects["jobs"] += int(row["jobs"])
                effects["mix"] += row["mixUs"]*row["jobs"]
                effects["slow"] += int(row["over"])
                effects["worst"] = max(effects["worst"], row["worstUs"])
                effects["longest"] = max(effects["longest"], int(row["longest"]))
        yield COURSES[course], visit, cpu, gpu, audio, effects, thermals


def print_diagnostics(log):
    for name, visit, cpu, gpu, audio, effects, thermals in diagnostic_windows(log):
        prefix = f"{name} visit {visit}"
        for tag, agg in (("CPU", cpu), ("Metal", gpu)):
            n = agg["frames"]
            if n:
                means = " ".join(f"{k}={v/n:.2f}" for k, v in agg.items() if k not in ("frames", "over", "samples", "runTotal", "wallTotal"))
                print(f"{prefix} | {tag} mean ms {means} | over 16.67 ms on "
                      f"{'CPU' if tag == 'CPU' else 'GPU'} {agg['over']}/{n}")
        if cpu["samples"]:
            active = cpu["runTotal"]/cpu["samples"]
            waiting = cpu["wallTotal"]/cpu["samples"] - active
            print(f"{prefix} | guest thread running {active:.2f} ms | "
                  f"off CPU {waiting:.2f} ms | sampled {cpu['samples']} frames")
        if audio["blocks"]:
            print(f"{prefix} | audio gaps {audio['gaps']}/{audio['blocks']} | "
                  f"missed notifications {audio['queueFull']}")
        if effects["jobs"]:
            print(f"{prefix} | effects mix {effects['mix']/effects['jobs']/1000:.2f} ms | "
                  f"jobs over 5.33 ms {effects['slow']}/{effects['jobs']} | "
                  f"worst {effects['worst']/1000:.2f} ms | longest gap {effects['longest']} blocks")
        if thermals:
            print(f"{prefix} | thermal state {thermals[0]} to {thermals[-1]} | peak {max(thermals)}")


def displayed(log):
    """Use the compositor's presentation intervals, keeping phases separate."""
    phases = {}
    rows = re.findall(
        r"screen phase=(\w+) intervals=(\d+) elapsedMs=([\d.]+) p95=(\d+) p99=(\d+) "
        r"worst=([\d.]+) over20=(\d+) over40=(\d+) dropped=(\d+) unordered=(\d+)", log)
    for phase, count, elapsed, p95, p99, worst, late, slow, dropped, unordered in rows:
        stats = phases.setdefault(phase, Counter())
        stats.update(intervals=int(count), ms=float(elapsed), late=int(late), slow=int(slow),
                     dropped=int(dropped), unordered=int(unordered))
        stats['worst'] = max(stats['worst'], float(worst))
        stats['max_p95'] = max(stats['max_p95'], int(p95))
        stats['max_p99'] = max(stats['max_p99'], int(p99))
    return phases


def print_displayed(log):
    phases = displayed(log)
    if phases:
        print("Compositor timings by scene (includes held pictures)")
        print("scene | intervals | FPS | >20ms | >40ms | max window p95/p99 (ms) | worst (ms) | dropped | unordered")
        for phase, s in phases.items():
            fps = f"{1000*s['intervals']/s['ms']:.2f}" if s['ms'] else "-"
            def tail(p):
                return '250+' if p == 250 else str(p)
            print(f"{phase} | {s['intervals']} | {fps} | {s['late']} | {s['slow']} | "
                  f"{tail(s['max_p95'])}/{tail(s['max_p99'])} | {s['worst']:.2f} | "
                  f"{s['dropped']} | {s['unordered']}")
    holds = re.findall(r" held=\d+ total=\d+ dark=(\d+) light=(\d+)", log)
    if holds:
        print("Black / white holds through last sample",
              max(int(d) for d, _ in holds), "/", max(int(l) for _, l in holds))
    visible = re.findall(r"worldTexture=(\d+) worldVisible=([01])\b", log)
    if visible:
        print("World composites with visible pixels", sum(int(v) for _, v in visible), "/", len(visible))
    waits = re.findall(r" waitMs=([\d.]+) peakWaitMs=([\d.]+)", log)
    if waits:
        print("Command bank wait, median window mean / peak ms",
              round(median(float(m) for m, _ in waits), 2), max(float(p) for _, p in waits))


def summary(log):
    build = re.search(r"Ridge Racer 7 build (\d+)", log)
    if build:
        print("Build", build[1])
    print_courses(log)
    print_displayed(log)
    print_diagnostics(log)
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
    labels = ["machine", "race-a", "race-b", "movie", "av", "pause", "resume"]
    labels.extend(f"{course} {when}" for when in ("early", "late") for course in COURSES.values())
    for slot, label in enumerate(labels, 1):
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
