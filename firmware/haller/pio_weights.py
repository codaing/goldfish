# PlatformIO pre-script of the envs haller_selftest, sim_haller and rp2350_haller: makes the board weights
# (haller/weights.py: download from the haller-2 release, hash checks, conversion) and gives their paths to weights.S
# (HW8_WEIGHTS_FILE, the 8-bit networks; HALLER_MODEL_FILE, the release's blob); for the self test and both 3.5-inch builds, puts the hot
# kernels in SRAM.
# weights.py needs numpy: run by the first of PlatformIO's Python, python3 or `uv run --with numpy` that has it.
import shutil
import subprocess
import sys
from pathlib import Path

Import("env")  # noqa: F821  (SCons)

firmware = Path(env.subst("$PROJECT_DIR"))  # noqa: F821
script, out = firmware / "haller" / "weights.py", firmware / ".pio" / "haller"
candidates = [[sys.executable], ["python3"]] + ([["uv", "run", "--quiet", "--with", "numpy", "python"]]
                                                 if shutil.which("uv") else [])
for py in candidates:
    if subprocess.run(py + ["-c", "import numpy"], capture_output=True).returncode == 0:
        r = subprocess.run(py + [str(script), "--out", str(out)], capture_output=True, text=True)
        if r.returncode:
            sys.exit(r.stderr.strip() or "haller/weights.py failed")
        board = r.stdout.strip().splitlines()[-1]
        break
else:
    sys.exit("haller/weights.py needs numpy (python3 with numpy, or uv)")

env.Append(CPPDEFINES=[("HW8_WEIGHTS_FILE", '\\"%s\\"' % board)])  # noqa: F821
env.Append(CPPDEFINES=[("HALLER_MODEL_FILE", '\\"%s\\"' % (out / "haller-2.bin"))])  # noqa: F821
# Let GCC inline the small DSP helpers normally. Move every out-of-line HW8_HOT
# kernel, not just wide_2xg, to SRAM on the 3.5-inch target and its profiler.
if env.subst("$PIOENV") in ("haller_selftest", "rp2350_touch_lcd_3_5",  # noqa: F821
                            "rp2350_touch_lcd_3_5_profile"):
    env.Append(CCFLAGS=["'-DHW8_HOT=__attribute__((section(\".time_critical.hw8\")))'"])  # noqa: F821
