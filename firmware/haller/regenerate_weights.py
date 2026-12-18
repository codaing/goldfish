"""Recreate reader.bin from the Haller-2 release using upstream hw8_ref.py.

Run with numpy installed: python haller/regenerate_weights.py /path/to/haller-2.bin
The build only uses reader.bin; no download, Python packages or model training
are required for normal firmware builds.
"""
import hashlib
from pathlib import Path
import subprocess
import sys
import tempfile

from embed_weights import SHA256

HERE = Path(__file__).resolve().parent
REF = HERE.parent / "lib/haller/src/int8/hw8_ref.py"
SOURCE_SHA256 = "a073ef30ea0abab6ac7ddbe33631238f409d203fbd1790a809cd2fb6a9d08b17"
BOARD_SHA256 = "126a401455f38065ebd19fba33bda193fb518bfddc6c17f9ae2ab7faa528ab26"

def check(path, expected):
    data = path.read_bytes()
    if hashlib.sha256(data).hexdigest() != expected:
        raise ValueError(f"Unrecognized SHA-256: {path}")
    return data

def main(source):
    check(source, SOURCE_SHA256)
    sys.path.insert(0, str(REF.parent))
    from hw8_ref import unpack, pack
    with tempfile.TemporaryDirectory() as tmp:
        narrow, wide = Path(tmp) / "int8.bin", Path(tmp) / "board.bin"
        subprocess.run([sys.executable, str(REF), "pack", str(source), str(narrow)], check=True)
        subprocess.run([sys.executable, str(REF), "widen", str(narrow), str(wide), "--group", "2"], check=True)
        reader = pack([(name, data) for name, data in unpack(check(wide, BOARD_SHA256)) if name.startswith("R8.")])
    if hashlib.sha256(reader).hexdigest() != SHA256:
        raise ValueError("Reader conversion is not reproducible")
    (HERE / "reader.bin").write_bytes(reader)

if __name__ == "__main__":
    main(Path(sys.argv[1]))
