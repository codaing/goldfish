"""PlatformIO pre-build hook; no download or extra Python dependencies."""
from pathlib import Path
import sys

Import("env")  # noqa: F821
firmware = Path(env.subst("$PROJECT_DIR"))  # noqa: F821
sys.path.insert(0, str(firmware / "haller"))
from embed_weights import embed

out = firmware / ".pio" / "haller"
embed(out / "reader_weights.h")
env.Append(CPPPATH=[str(out)])  # noqa: F821
