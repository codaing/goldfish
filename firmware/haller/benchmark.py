"""Repeat the synthetic-word comparison. Needs Pillow, gcc and g++.

Supply the five Google Fonts files listed below in a local directory.
No real seed photos or model training; no network access by this script.
"""
import argparse
from collections import Counter
import hashlib
from pathlib import Path
import random
import re
import subprocess
import tempfile

from PIL import Image, ImageDraw, ImageFont
from embed_weights import embed

HERE = Path(__file__).resolve().parent
FW = HERE.parent
FONTS = {
    "Caveat[wght].ttf": "0bdb6b660482d31531b3945849fba5916b3ef8695da7024a9e6b9ee3c4157988",
    "DancingScript[wght].ttf": "21808625578fe8d8cd10cb684be546dca077b27cd03a53a2f1ec11dc743c924c",
    "IndieFlower-Regular.ttf": "ccc94b22b156e9c5dfe50fd051f01b097600b252c24473e624bb43a143140a94",
    "Pacifico-Regular.ttf": "5b6c0d5334a7bf77dea52b975c5a0c408878c0f7115ed5b6fb151f634b7bf701",
    "ShadowsIntoLight.ttf": "1347863151acdc00fa281daaba1a3543dbce5870b55f9cf7479a15bb84007681",
}

def run(cmd):
    return subprocess.check_output([str(x) for x in cmd], text=True, cwd=FW)

def build(out):
    embed(out / "reader_weights.h")
    native = FW / "lib/haller/src"
    objects = []
    for source in sorted(native.glob("*.c")) + [native / "int8/hw8.c"]:
        obj = out / (source.name + ".o")
        run(["gcc", "-O2", "-ffp-contract=off", "-DHW_LEAN_WORD", "-DHW_PARALLEL", "-DHW8_GROUP=2",
             "-ffunction-sections", "-fdata-sections", "-c", source, "-o", obj])
        objects.append(obj)
    common = ["g++", "-std=c++17", "-O2", "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
              "-I", FW / "src/app", HERE / "bench_words.cpp", FW / "src/app/word_reader.cpp",
              FW / "src/app/bip39_english.cpp"]
    run(common + ["-o", out / "legacy"])
    run(common + ["-DGOLDFISH_HALLER_READER", "-I", native, "-I", out,
                  FW / "src/app/haller_word.cpp", *objects, "-o", out / "hybrid"])

def strips(fonts, out):
    words = random.Random(36).sample(re.findall(r'"([a-z]+)"', (FW / "src/app/bip39_english.cpp").read_text()), 50)
    for name, digest in FONTS.items():
        path = fonts / name
        if hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError(f"Unexpected font file: {path}")
        font = ImageFont.truetype(str(path), 48)
        for word in words:
            x0, y0, x1, y1 = font.getbbox(word)
            w, h = x1 - x0, y1 - y0
            image = Image.new("L", (w + 16, h + 16), 230)
            ImageDraw.Draw(image).text((8-x0, 8-y0), word, fill=50, font=font)
            scale = 21 / max(1, h)
            image = image.resize((max(1, round(image.width*scale)), max(1, round(image.height*scale))),
                                 Image.Resampling.LANCZOS)
            if image.width > 192:
                image = image.resize((192, image.height), Image.Resampling.BILINEAR)
            strip = Image.new("L", (192, 32), 230)
            strip.paste(image, (0, (32-image.height)//2))
            strip.save(out / f"{Path(name).stem}__{word}.pgm")

def main(fonts):
    with tempfile.TemporaryDirectory() as tmp:
        out = Path(tmp)
        build(out)
        strips(fonts, out)
        for model in ("legacy", "hybrid"):
            stats = Counter()
            for line in run([out / model, *sorted(out.glob("*.pgm"))]).splitlines():
                path, word, ok = line.split("\t")
                expected = Path(path).stem.split("__")[-1]
                stats["total"] += 1
                stats["right_guess"] += word == expected
                stats["right_offered"] += ok == "1" and word == expected
                stats["wrong_offered"] += ok == "1" and word != expected
            print(model, dict(stats))

if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("fonts", type=Path)
    main(ap.parse_args().fonts.resolve())
