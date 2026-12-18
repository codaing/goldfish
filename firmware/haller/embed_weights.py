"""Verify committed Haller-2 Lite weights and generate the reader's header."""
import hashlib
from pathlib import Path
import re
import sys

HERE = Path(__file__).resolve().parent
SHA256 = "aa185adcf5e4de7fae9b87bb75b5e41f09b818584c0032e69d8dd37281fe03ae"

def array(ctype, name, values):
    return f"static const {ctype} {name}[] = {{\n" + "".join(
        "    " + ",".join(str(b) for b in values[i:i+32]) + ",\n"
        for i in range(0, len(values), 32)) + "};\n"

def embed(out):
    data = (HERE / "reader.bin").read_bytes()
    if hashlib.sha256(data).hexdigest() != SHA256:
        raise ValueError("Haller reader weights SHA-256 mismatch")
    # Haller's C decoder requires a level-ordered prefix trie. The four-letter
    # forms already have nodes in the complete trie and use the same wordlist.
    words = re.findall(r'"([a-z]+)"', (HERE.parent / "src/app/bip39_english.cpp").read_text())
    if len(words) != 2048 or words != sorted(set(words)):
        raise ValueError("Unexpected BIP39 word list")
    prefixes = [""] + sorted({w[:i] for w in words for i in range(1, len(w)+1)}, key=lambda p: (len(p), p))
    index = {p: i for i, p in enumerate(prefixes)}
    contents = "#pragma once\n#include <stdint.h>\n"
    contents += "alignas(16) " + array("uint8_t", "haller_weights", data)
    contents += array("int32_t", "haller_parents", [-1] + [index[p[:-1]] for p in prefixes[1:]])
    contents += array("int16_t", "haller_letters", [0] + [ord(p[-1])-96 for p in prefixes[1:]])
    contents += array("int32_t", "haller_ends", [index[w] for w in words] + [index[w[:4]] for w in words])
    contents += array("uint8_t", "haller_abbreviable", [int(len(w)>4) for w in words])
    out = Path(out)
    out.parent.mkdir(parents=True, exist_ok=True)
    if not out.exists() or out.read_text() != contents:
        out.write_text(contents)

if __name__ == "__main__":
    embed(sys.argv[1])
