"""Offline GD Arena gameplay report and Chrome Trace export. Python 3.10+, standard library only."""

import argparse
import csv
import html
import json
import math
import statistics
from bisect import bisect_right
from collections import defaultdict
from pathlib import Path
from typing import NamedTuple


CLOCKS = ("Drum clock", "Guitar P1 clock", "Guitar P2 clock")
GUITAR_PLAYERS = ("Guitar P1", "Guitar P2")
ALPHA_BANKS = {"standard": " alpha", "alternate": " alternate alpha",
               "family 0": " family 0 alpha", "family 1": " family 1 alpha"}
ALPHA_EVENTS = {p+suffix for p in GUITAR_PLAYERS for suffix in ALPHA_BANKS.values()}


class Event(NamedTuple):
    start: int
    end: int
    tid: int
    name: str
    a: int
    b: int


def load(path):
    with path.open(encoding="utf-8-sig", newline="") as stream:
        reader = csv.reader(stream)
        if next(reader, []) != ["start_us", "end_us", "tid", "event", "a", "b"]:
            raise ValueError("Not a GD Arena capture")
        rows = [Event(int(s), int(e), int(t), name, int(a), int(b)) for s, e, t, name, a, b in reader]
    if len(rows) < 2 or rows[0].name != "Session" or rows[-1].name != "End":
        raise ValueError("Capture incomplete. Wait until gameplay recording finishes.")
    session, footer = rows[0], rows[-1]
    meta = [r for r in rows[1:-1] if r.tid == 0]
    events = sorted((r for r in rows[1:-1] if r.tid), key=lambda r: (r.start, -r.end))
    if session.b <= 0 or len(events) != footer.a:
        raise ValueError("Invalid refresh rate or event count")
    return session, meta, events, footer.b


def percentile(data, q):
    return sorted(data)[max(0, math.ceil(len(data) * q) - 1)]


def alpha_sample(row):
    return {"upcoming": row.a & 0xffffffff, "faded": row.a >> 32, "min alpha": row.b & 255,
            "max alpha": (row.b >> 8) & 255, "crossed judgment": row.b >> 16}


def note_style(row):
    style = {"machine": row.a >> 32}
    if row.a & (1 << 24):
        style.update({"fade 1": row.a & 255, "fade 2": (row.a >> 8) & 255, "skin": (row.a >> 16) & 255})
    if row.b & 0xffffffff != 0xffffffff:
        style.update({"min speed": (row.b & 0xffffffff)/1000, "max speed": (row.b >> 32)/1000})
    return style


def appearance_summary(groups):
    lines = []
    for player in GUITAR_PLAYERS:
        for label, suffix in ALPHA_BANKS.items():
            alpha = [alpha_sample(r) for r in groups[player+suffix]]
            if not alpha:
                continue
            upcoming = sum(a["upcoming"] for a in alpha)
            faded = sum(a["faded"] for a in alpha)
            crossed = sum(a["crossed judgment"] for a in alpha)
            lines.append(f"{player} {label} · {upcoming} upcoming draws · {faded} faded · "
                         f"{crossed} crossed the judgment line after smoothing")
            visible = [a for a in alpha if a["upcoming"]]
            if not visible:
                continue
            low = min(a["min alpha"] for a in visible)
            high = max(a["max alpha"] for a in visible)
            lines.append(f"Submitted alpha {low}–{high} of 255 · " +
                         ("some draws use transparency" if faded else "all sampled draws are opaque"))
        styles = [note_style(r) for r in groups[player+" style"]]
        speeds = [(s["min speed"], s["max speed"]) for s in styles if "min speed" in s]
        if speeds:
            lines.append(f"Speed scalar {min(a for a, _ in speeds):.3f}–{max(b for _, b in speeds):.3f}")
        for machine, skin, f1, f2 in sorted({(s["machine"], s["skin"], s["fade 1"], s["fade 2"])
                                             for s in styles if "skin" in s}):
            lines.append(f"Machine {machine} · skin {skin} · fade flags {f1}/{f2}")
    if lines:
        lines.append("Draw counts include repeated passes. Alpha does not measure texture or display brightness.")
    return lines


def analyze(path):
    session, meta, rows, lost = load(path)
    groups = defaultdict(list)
    traces = []
    lines = []
    for _, _, _, name, a, b in meta:
        if name.startswith("CPU "):
            lines.append(f"{name} · {a} logical processors · {b:,} MiB RAM")
        elif name.startswith("GPU "):
            driver = ".".join(str((b >> shift) & 65535) for shift in (48, 32, 16, 0))
            lines.append(f"{name} · {a:,} MiB dedicated · driver {driver if b else 'unknown'}")
        elif name == "Output":
            lines.append(f"Configured output {a}×{b} @ {session.b} Hz")
        elif name == "Animation and smoothing":
            lines.append(f"Animation timing {a} · Note smoothing {'on' if b else 'off'}")
        else:
            lines.append(name)
    for r in rows:
        groups[r.name].append(r)
        event = dict(pid=session.a, tid=r.tid, ts=r.start - session.start, name=r.name)
        if r.name in ("Presented", "UTC"):
            event.update(ph="i", s="t", args={"cycles" if r.name == "Presented" else "filetime": str(r.a)})
        elif r.name in ("Guitar P1 frame entry", "Guitar P2 frame entry"):
            event.update(ph="i", s="t")
        elif r.name in ALPHA_EVENTS:
            event.update(ph="C", args=alpha_sample(r))
        elif r.name in ("Guitar P1 style", "Guitar P2 style"):
            event.update(ph="C", args=note_style(r))
        elif r.name in CLOCKS:
            event.update(ph="C", args={"visual minus raw (ms)": (r.b-r.a)/1000})
        elif r.name == "Memory":
            event.update(ph="C", args={"working set MiB": r.a/2**20, "private MiB": r.b/2**20})
        elif r.name in ("GPU busy", "GPU video decode"):
            event.update(ph="C", args={"peak engine %": r.a/100})
        elif r.name == "GPU dedicated":
            event.update(ph="C", args={"MiB": r.a/2**20})
        elif r.name in ("Process CPU", "Render CPU", "Process IO"):
            if len(groups[r.name]) == 1:
                continue
            last = groups[r.name][-2]
            dt = r.start-last.start
            if dt <= 0:
                continue
            if r.name == "Process IO":
                event.update(ph="C", args={"read MiB/s": (r.a-last.a)*1e6/dt/2**20,
                                           "write MiB/s": (r.b-last.b)*1e6/dt/2**20})
            else:
                event.update(ph="C", args={"cores": (r.a+r.b-last.a-last.b)/(10*dt)})
        else:
            event.update(ph="X", dur=r.end-r.start)
        traces.append(event)
    presentations = [e for e in groups["Presented"] if e.tid == session.tid]
    if len(presentations) < 2:
        raise ValueError("Capture has fewer than two Present callbacks")
    ends = [r.start for r in presentations]
    dt = [(b-a)/1000 for a, b in zip(ends, ends[1:])]
    threshold = 1500/session.b
    late = [gap > threshold for gap in dt]
    lines += ["", f"{len(dt)} intervals · {1000/statistics.mean(dt):.2f} callbacks/s · "
              f"{sum(late)} gaps above {threshold:.2f} ms",
              f"Median {statistics.median(dt):.2f} ms · p95 {percentile(dt,.95):.2f} ms · "
              f"p99 {percentile(dt,.99):.2f} ms · max {max(dt):.2f} ms",
              f"Render thread {session.tid} · {lost} events dropped"]
    clocks = [name for name in CLOCKS if groups[name]]
    if not clocks:
        lines.append("Note clock unavailable")
    for name in clocks:
        notes = groups[name]
        steps = [(b.b-a.b)/1000 for a, b in zip(notes, notes[1:])]
        lines.append(f"{name} · {len(notes)} samples · {steps.count(0)} held · "
                     f"{sum(v>threshold for v in steps)} long steps · {sum(v<0 for v in steps)} backward")
        if name.startswith("Guitar"):
            fallback = groups[name.removesuffix("clock")+"frame entry"]
            lines.append(f"Frame-entry timing used for {len(fallback)} samples")
        # A player can enter late, leave early or skip an update. Only
        # compare adjacent callbacks with a single sample from this player.
        slots = defaultdict(list)
        for note in notes:
            if note.tid == session.tid:
                slots[bisect_right(ends, note.start)-1].append(note)
        visual = {i: values[0].b for i, values in slots.items() if i >= 0 and len(values) == 1}
        aligned = {i: (visual[i+1]-visual[i])/1000 for i in visual
                   if i+1 in visual and ends[i+1]-session.start >= 2_000_000}
        if aligned:
            large = [i for i, step in aligned.items() if step > threshold]
            same = sum(late[i] for i in large)
            following = sum(late[i-1] for i in large if i)
            error = math.sqrt(statistics.mean((dt[i]-step)**2 for i, step in aligned.items()))
            lines += [f"After 2 s · {len(aligned)} paired intervals · {sum(late[i] for i in aligned)} late intervals"
                      f" · {len(large)} large steps · {same} coincided with a late interval"
                      f" · {following} followed a late interval",
                      f"Visual step vs callback interval · RMS difference {error:.3f} ms"]
    lines.extend(appearance_summary(groups))
    lines += ["", "Resource samples (one CPU core equals 1.00)"]
    for key in ("Process CPU", "Render CPU", "Process IO", "Memory", "GPU busy", "GPU video decode", "GPU dedicated"):
        values = defaultdict(list)
        for e in traces:
            if e["name"] == key:
                for label, val in e["args"].items():
                    values[label].append(val)
        if not values:
            lines.append(f"{key} · unavailable")
        for label, vals in values.items():
            lines.append(f"{key} · {label} · mean {statistics.mean(vals):.2f} · max {max(vals):.2f}")
    lines += ["", "Mean per interval, including zeros. Share is the fraction of wall time covered.",
              "Phase                        On time ms   Late ms    On time      Late"]

    def compare(name, values, show_share=True):
        parts = []
        shares = []
        for flag in (False, True):
            bucket = [v for v, slow in zip(values, late) if slow == flag]
            parts.append(f"{statistics.mean(bucket):10.3f}" if bucket else "       n/a")
            total = sum(t for t, slow in zip(dt, late) if slow == flag)
            if show_share:
                shares.append(f"{sum(bucket)/total:10.1%}" if total else "       n/a")
        lines.append(f"{name:29}" + "".join(parts + shares))

    cycles = [(b.a-a.a)/1e6 for a, b in zip(presentations, presentations[1:])]
    if all(r.a for r in presentations) and min(cycles) >= 0:
        compare("Render million cycles", cycles, False)
    for name, data in sorted(groups.items()):
        if not any(r.end > r.start for r in data):
            continue
        times = [0.] * len(dt)
        for r in data:
            i = max(0, bisect_right(ends, r.start)-1)
            while i < len(times) and ends[i] < r.end:
                times[i] += max(0, min(ends[i+1], r.end)-max(ends[i], r.start))/1000
                i += 1
        compare(name, times)
    if groups["Wait for GPU copy"]:
        completions = {bisect_right(ends, r.end-1)-1 for r in groups["Wait for GPU copy"]}
        lines.append(f"\nGPU copy wait ended in {sum(flag and i in completions for i, flag in enumerate(late))}"
                     f" of {sum(late)} late intervals.")
    lines += ["", "Nested phases and work on different threads overlap. Do not add the rows.",
              "Elapsed times include waits. Correlation with a late callback does not prove causation.",
              "GPU busy is the busiest sampled engine for this process. Present callbacks do not measure scanout."]
    summary = "\n".join(lines)
    path.with_suffix(".trace.json").write_text(json.dumps({"traceEvents": traces}, separators=(",",":")), encoding="utf8")
    bars = []
    scale = 160/max(max(dt),threshold)
    for i, gap in enumerate(dt):
        color = "#c53820" if late[i] else "#087872"
        bar = gap*scale
        stamp = (ends[i]-session.start)/1e6
        bars.append(f'<rect x="{i}" y="{160-bar:.2f}" width="1" height="{bar:.2f}" fill="{color}">'
                    f'<title>{stamp:.3f} s · {gap:.3f} ms</title></rect>')
    chart = f'<svg width="{len(dt)}" height="164" role="img" aria-label="Callback gaps in milliseconds">'
    chart += "".join(bars) + f'<path d="M0 {160-threshold*scale:.2f}h{len(dt)}" stroke="#172748" stroke-dasharray="3 4"/></svg>'
    page = """<!doctype html><html lang="en"><meta charset="utf-8"><title>GD Arena · Gameplay profile</title>
<style>body{margin:4% auto;padding:0 24px;max-width:940px;color:#172748;background:#f5f8fb;font:16px system-ui}
pre,div{padding:20px;background:white;border:1px solid #cedae5;border-radius:8px;overflow:auto}
pre{font:15px/1.6 Consolas,monospace}h1{font-size:28px}b{color:#b4311c}</style>
<h1>GD Arena · Gameplay profile</h1><p>Each bar is a callback interval.
<b>Red</b> marks gaps longer than 1.5 refresh intervals. Scroll and hover for timing.</p>"""
    path.with_suffix(".html").write_text(page+"<div>"+chart+"</div><pre>"+html.escape(summary)+"</pre></html>", encoding="utf8")
    return summary


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture", type=Path)
    args = parser.parse_args()
    try:
        if args.capture.suffix.lower() != ".csv":
            parser.error("Expected a .csv capture")
        print(analyze(args.capture))
    except (OSError, ValueError, csv.Error) as exc:
        parser.error(str(exc))
