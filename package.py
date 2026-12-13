"""Package the user distribution: DLL, default INI and configuration GUI."""
from pathlib import Path
import argparse
import hashlib
import zipfile

NAME = "gd-arena-fix"
VERSION = "0.1.21-beta.2"
root = Path(__file__).resolve().parent
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--output-dir", type=Path,
                    help="ZIP/checksum destination (defaults to the distribution root)")
parser.add_argument("--dist-dir", type=Path, default=root / "build/release/dist",
                    help="directory containing the built DLL and editor (default: build/release/dist)")
args = parser.parse_args()
dist = args.dist_dir.resolve()
output = args.output_dir.resolve() if args.output_dir else dist
output.mkdir(parents=True, exist_ok=True)

# The user archive contains these files, with no wrapper folder. Always ship
# the public default INI rather than a developer's active profile. The GUI is
# optional for play and is a standalone native executable.
payload = {
    "gd-arena.exe": dist / "gd-arena.exe",
    f"modules/{NAME}.dll": dist / "modules" / f"{NAME}.dll",
    f"modules/{NAME}.ini": root / f"{NAME}.ini",
}
dll_bytes = payload[f"modules/{NAME}.dll"].read_bytes()
if (root / "LICENSE").read_bytes() not in payload["gd-arena.exe"].read_bytes():
    raise RuntimeError("Rebuild the native editor: embedded project license missing")
for notice in (root / "LICENSE", root / "third_party/minhook/LICENSE.txt"):
    if notice.read_bytes() not in dll_bytes:
        raise RuntimeError(f"Rebuild the DLL: embedded notice missing: {notice.relative_to(root)}")
expected_hashes = {name: hashlib.sha256(path.read_bytes()).hexdigest()
                   for name, path in payload.items()}
binary_archive = output / f"{NAME}-{VERSION}-binary.zip"
with zipfile.ZipFile(binary_archive, "w", zipfile.ZIP_DEFLATED) as archive:
    for name, path in payload.items():
        archive.write(path, name)

with zipfile.ZipFile(binary_archive) as archive:
    if archive.testzip() is not None:
        raise RuntimeError(f"ZIP integrity check failed: {binary_archive.name}")
    names = set(archive.namelist())
    if names != set(payload) or len(names) != len(payload):
        raise RuntimeError(
            "Binary ZIP contents are not the expected DLL, INI and native editor: "
            + ", ".join(sorted(names)))
    for name, expected in expected_hashes.items():
        if hashlib.sha256(archive.read(name)).hexdigest() != expected:
            raise RuntimeError(f"Packaged checksum mismatch: {name}")
digest = hashlib.sha256(binary_archive.read_bytes()).hexdigest()
print(f"{binary_archive.name}: {binary_archive.stat().st_size:,} bytes, SHA256 {digest}")
(output / "SHA256SUMS.txt").write_text(
    f"{digest}  {binary_archive.name}\n", encoding="utf-8")
for name in sorted(payload):
    print(f"  {name}")
