# PlatformIO pre-script of the env haller_selftest: makes the board weights (haller/weights.py: download from the
# haller-2 release, hash checks, conversion) and gives their path to weights.S; puts the hot kernels in SRAM.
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
# The standalone self-test is allowed to place hot kernels in SRAM. The signer
# keeps those kernels in flash so the existing application heap reserve remains intact.
if str(env.get("PIOENV", "")).startswith("haller_selftest"):  # noqa: F821
    env.Append(CCFLAGS=["'-DHW8_HOT=__attribute__((section(\".time_critical.hw8\")))'"])  # noqa: F821
