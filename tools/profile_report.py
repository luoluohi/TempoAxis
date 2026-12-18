"""Summarize a TempoAxis numeric trace. Standard library only, no host calls."""
import argparse
from collections import Counter
import csv
from pathlib import Path
from statistics import mean, median


def read_trace(path):
    with path.open("r", encoding="utf-8", newline="") as stream:
        reader = csv.DictReader(stream)
        if reader.fieldnames != ["us", "event", "value", "extra"]:
            raise ValueError("Expected an unmodified TempoAxis profile CSV")
        rows = [(int(r["us"]), r["event"], int(r["value"]), int(r["extra"])) for r in reader]
    if any(x[0] > y[0] for x, y in zip(rows, rows[1:])):
        raise ValueError("Out-of-order timestamps")
    return rows


def describe(samples):
    d = sorted(samples)
    if not d:
        return "n=0"
    return (f"n={len(d)} mean={mean(d):.3f} median={median(d):.3f} "
            f"p95={d[len(d)*95//100]:.3f} p99={d[len(d)*99//100]:.3f} "
            f"max={d[-1]:.3f}")


def summarize(rows, start, end):
    frames = [r for r in rows if r[1] == "frame" and start <= r[0] <= end]
    if len(frames) < 2:
        raise ValueError("Choose an interval covering at least two frame notifications")
    elapsed = (frames[-1][0]-frames[0][0])/1e6
    if elapsed <= 0:
        raise ValueError("Empty range")
    gaps = [(y[0]-x[0])/1000 for x, y in zip(frames, frames[1:])]
    events = [r for r in rows if start <= r[0] <= end]
    distance = frames[-1][2]-frames[0][2]
    if any(y[2] < x[2] for x, y in zip(frames, frames[1:])) or any(r[1] == "input" for r in events):
        print("Warning: Includes a reversal or pointer input. Select a continuous playback interval.")
    print(f"Range {frames[0][2]}..{frames[-1][2]}, elapsed {elapsed:.3f} s")
    print(f"Timeline progression {distance/elapsed:.2f} frames/s, notifications {(len(frames)-1)/elapsed:.2f}/s")
    print("Notification gaps (ms)", describe(gaps))
    print("Gaps > 50 ms", sum(x > 50 for x in gaps), "Gaps > 200 ms", sum(x > 200 for x in gaps))
    counts = Counter(r[1] for r in events)
    for name in ("paint-ns", "sync-ns", "header-ns", "forward-ns"):
        times = [r[2]/1000 for r in events if r[1] == name]
        if times:
            print(name.replace("-ns", "")+" (us)", describe(times), f"total={sum(times)/1000:.3f} ms")
    print("Scale rebuilds", counts["rebuild"], "failed requests", counts["failed"])
    print("Bridge commands", dict(Counter(chr(r[3]) for r in events if r[1] == "request")))
    print("This measures timecode notifications, not screen presentation or audio output.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path)
    parser.add_argument("--start-us", type=int, default=0, help="Inclusive elapsed timestamp in the CSV")
    parser.add_argument("--end-us", type=int, default=2**63-1, help="Inclusive elapsed timestamp in the CSV")
    args = parser.parse_args()
    try:
        summarize(read_trace(args.trace), args.start_us, args.end_us)
    except (OSError, TypeError, ValueError, csv.Error) as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    main()
