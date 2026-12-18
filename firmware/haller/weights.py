"""Full Haller-2 weights for the RP2350: downloaded from the pinned release, checked, converted.

    python haller/weights.py [--out DIR] [--source FILE]      (run from firmware/; needs numpy)

1. Downloads SHA256SUMS and haller-2.bin from the haller-2 release of haller-project/haller (weights are published
   only as release assets, never committed). --source FILE takes a local copy of haller-2.bin instead.
2. Checks SHA256SUMS against the hash pinned below, then haller-2.bin against its line in SHA256SUMS.
3. Converts with the vendored lib/haller/src/int8/hw8_ref.py: `pack` (int16 weights of the engine to int8,
   w8 = clip(round_half_even(w16 / 16), +-127)), then `widen --group 2` (the int16 pairs read by the board kernels,
   which keep the int8 weights for the portable path). The generated HWB1 blobs are checked for the detector, reader, dictionary and channel metadata required by the full engine.

Outputs in DIR (default .pio/haller): haller-2-int8.bin and haller-2-board.bin. The latter is read in place from flash; its
weights, BIP39 trie, channel mapping and calibration metadata are all kept in one aligned HWB1 blob.
"""
import argparse
import hashlib
import subprocess
import struct
import sys
import urllib.request
from pathlib import Path

RELEASE = "https://github.com/haller-project/haller/releases/download/haller-2/"
SUMS_SHA256 = "132f2d26cecae168ccf52801a19e69f84040ec3d908b7de7a11b912d024578ca"
SOURCE_NAME = "haller-2.bin"
FIRMWARE = Path(__file__).resolve().parent.parent
HW8_REF = FIRMWARE / "lib" / "haller" / "src" / "int8" / "hw8_ref.py"


class WeightsError(Exception):
    pass


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def expected_from_sums(sums, name):
    """Hash of `name` in a SHA256SUMS file (bytes, already checked)."""
    for line in sums.decode("ascii").splitlines():
        parts = line.split()
        if len(parts) == 2 and parts[1].lstrip("*") == name:
            return parts[0]
    raise WeightsError(f"{name} not listed in SHA256SUMS")


def check_source(sums, blob):
    """Raises WeightsError unless SHA256SUMS has the pinned hash and the blob its line in SHA256SUMS."""
    if sha256(sums) != SUMS_SHA256:
        raise WeightsError(f"SHA256SUMS has hash {sha256(sums)}, expected {SUMS_SHA256}")
    want = expected_from_sums(sums, SOURCE_NAME)
    if sha256(blob) != want:
        raise WeightsError(f"{SOURCE_NAME} has hash {sha256(blob)}, SHA256SUMS says {want}")


def fetch(name):
    with urllib.request.urlopen(RELEASE + name, timeout=120) as r:
        return r.read()


def entries(path):
    data = Path(path).read_bytes()
    if len(data) < 8 or data[:4] != b"HWB1":
        raise WeightsError(f"{path}: not an HWB1 weights blob")
    count = struct.unpack_from("<I", data, 4)[0]
    if count > (len(data) - 8) // 48:
        raise WeightsError(f"{path}: malformed entry table")
    found = {}
    for i in range(count):
        at = 8 + 48 * i
        name = data[at:at + 40].split(b"\0", 1)[0].decode("ascii")
        offset, size = struct.unpack_from("<II", data, at + 40)
        if offset % 16 or offset > len(data) or size > len(data) - offset or name in found:
            raise WeightsError(f"{path}: malformed or duplicate entry {name}")
        found[name] = data[offset:offset + size]
    return found


def validate_blob(path, board=False):
    found = entries(path)
    required = {"D8.e1.weight", "D8.head.weight", "R8.b1.weight", "R8.out.weight",
                "trie_parent", "trie_letter", "trie_word_end", "abbrev", "channels"}
    missing = sorted(required - found.keys())
    if missing:
        raise WeightsError(f"{path}: missing Haller engine data: {', '.join(missing)}")
    if board and not any(name.endswith(".wide2") for name in found):
        raise WeightsError(f"{path}: missing widened RP2350 kernels")
    return found


def convert(source_path, out):
    int8, board = out / "haller-2-int8.bin", out / "haller-2-board.bin"
    py = [sys.executable, "-I", str(HW8_REF)]
    subprocess.run(py + ["pack", str(source_path), str(int8)], check=True, stdout=subprocess.DEVNULL)
    validate_blob(int8)
    subprocess.run(py + ["widen", str(int8), str(board), "--group", "2"], check=True, stdout=subprocess.DEVNULL)
    validate_blob(board, board=True)
    return board


def build(out, source=None):
    """Returns the path of the board weights, made if needed."""
    out.mkdir(parents=True, exist_ok=True)
    board = out / "haller-2-board.bin"
    int8 = out / "haller-2-int8.bin"
    if board.exists() and int8.exists():
        try:
            validate_blob(int8)
            validate_blob(board, board=True)
            return board
        except WeightsError:
            board.unlink(missing_ok=True)
            int8.unlink(missing_ok=True)
    sums = fetch("SHA256SUMS")
    blob = Path(source).read_bytes() if source else fetch(SOURCE_NAME)
    check_source(sums, blob)
    src = out / SOURCE_NAME
    src.write_bytes(blob)
    return convert(src, out)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--out", default=str(FIRMWARE / ".pio" / "haller"))
    ap.add_argument("--source", help="local copy of haller-2.bin (still checked against SHA256SUMS)")
    a = ap.parse_args()
    try:
        print(build(Path(a.out), a.source))
    except WeightsError as e:
        sys.exit(f"weights: {e}")


if __name__ == "__main__":
    main()
