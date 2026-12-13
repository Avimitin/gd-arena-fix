"""Exercise the real logger in two processes without touching the shared test log."""

import shutil
import subprocess
import sys
import tempfile
from pathlib import Path


with tempfile.TemporaryDirectory() as directory:
    root = Path(directory)
    exe = shutil.copy2(Path(sys.argv[1]), root)
    log = root / "gd-arena-fix.log"
    log.write_bytes(b"old session\n" * 1024)

    subprocess.run([exe, "--test-policy"], cwd=root, check=True)
    first = log.read_bytes()
    assert b"old session" not in first
    assert b"Plugin disabled:" in first and b"Output route main:" in first

    subprocess.run([exe, "--test-parse"], cwd=root, check=True)
    second = log.read_bytes()
    assert b"Output route main:" not in second
    assert b"Output managed by Spice2x" in second
    assert b"ERROR: output routing configuration rejected" in second
