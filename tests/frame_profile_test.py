"""Check one-shot native capture and the standalone report in a disposable directory."""

import importlib.util
import json
from pathlib import Path
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
spec = importlib.util.spec_from_file_location("frame_report", Path(__file__).parents[1] / "tools/frame_report.py")
report = importlib.util.module_from_spec(spec)
spec.loader.exec_module(report)

with tempfile.TemporaryDirectory() as folder:
    root = Path(folder)
    subprocess.run([sys.argv[1], folder], check=True, timeout=20)
    capture, = root.glob("gd-arena-fix.profile-*.csv")
    session, metadata, rows, lost = report.load(capture)
    assert not lost and session.b == 144
    assert any(m.name.startswith("CPU ") for m in metadata)
    assert {"Process CPU", "Render CPU", "Memory", "Presented", "Video read", "Drum clock"} <= {r.name for r in rows}
    assert len({r.tid for r in rows}) >= 3
    assert all(r.end >= r.start for r in rows)
    for player in (1, 2):
        name = f"Guitar P{player}"
        samples = [r for r in rows if r.name == name+" clock"]
        assert samples[0].a == samples[0].b == player*1_000_000
        assert len(samples) > 1 and all(a.a < b.a for a, b in zip(samples, samples[1:]))
        assert sum(r.name == name+" frame entry" for r in rows) == 1
    summary = report.analyze(capture)
    assert "Drum clock" in summary and "Video read" in summary
    assert "Submitted alpha 255\u2013255" in summary and "Submitted alpha 96\u201396" in summary
    assert "Guitar P1 family 0" in summary and "Guitar P2 family 1" in summary
    assert "Guitar P1 alternate" in summary and "Submitted alpha 50\u201350" in summary
    assert "Machine 3" in summary and "skin 5" in summary and "fade flags 0/1" in summary
    assert "all sampled draws are opaque" in summary and "some draws use transparency" in summary
    for player in (1, 2):
        alpha = [report.alpha_sample(r) for r in rows if r.name == f"Guitar P{player} alpha"]
        assert alpha and all(a["upcoming"] == 1 and a["faded"] == player - 1 for a in alpha)
        assert all(a["crossed judgment"] == 0 for a in alpha)
        for suffix in (" alternate alpha", " family 0 alpha", " family 1 alpha"):
            samples = [report.alpha_sample(r) for r in rows if r.name == f"Guitar P{player}"+suffix]
            assert samples and all(a["upcoming"] == a["faded"] == 1 for a in samples)
    assert report.alpha_sample(report.Event(0, 0, 1, "", 0, 2 << 16))["crossed judgment"] == 2
    assert "Guitar P1 clock" in summary and "Guitar P2 clock" in summary
    assert "callback interval" in capture.with_suffix(".html").read_text(encoding="utf8")
    events = json.loads(capture.with_suffix(".trace.json").read_text(encoding="utf8"))["traceEvents"]
    assert {"i", "X", "C"} <= {event["ph"] for event in events}
    # The late interval immediately before the cutoff still explains the
    # first large step after it. The last gap has no subsequent sample.
    synthetic = root / "alternating.csv"
    records = ["start_us,end_us,tid,event,a,b", "0,2020000,1,Session,0,144"]
    for end, visual in [(1980000, 0), (1994000, 6000), (2000000, 20000), (2014000, 26000)]:
        records.extend([f"{end},{end},1,Presented,0,0", f"{end+1},{end+1},1,Drum clock,0,{visual}"])
    records.extend(["2001000,2014000,2,Wait for GPU copy,0,0", "0,0,0,End,9,0"])
    synthetic.write_text("\n".join(records), encoding="utf8")
    summary = report.analyze(synthetic)
    assert "0 coincided with a late interval" in summary and "1 followed a late interval" in summary
    assert "RMS difference 8.000 ms" in summary and "GPU copy wait ended in 1 of 2" in summary
    # P1 joins after the first callback. P2 skips a callback. Never merge
    # players or treat a gap in a player's data as a single-frame step.
    records = [line.replace("Drum clock", "Guitar P1 clock") for line in records[:-1]
               if not line.startswith("1980001,")]
    records += ["1994002,1994002,1,Guitar P2 clock,0,60000", "2014002,2014002,1,Guitar P2 clock,0,80000",
                "0,0,0,End,10,0"]
    synthetic.write_text("\n".join(records), encoding="utf8")
    summary = report.analyze(synthetic)
    assert "Drum clock" not in summary and "2 paired intervals" in summary
    assert "Guitar P1 clock" in summary and "Guitar P2 clock" in summary
    assert summary.count("RMS difference") == 1 and "RMS difference 8.000 ms" in summary
    partial = root / "partial.csv"
    partial.write_bytes(capture.read_bytes().split(b"0,0,0,End,")[0])
    try:
        report.load(partial)
    except ValueError:
        pass
    else:
        raise AssertionError("Accepted a truncated trace")
