"""Optional far-canopy vegetation cache, wrapping scripts/tools/bake_vegetation.py
exactly as scripts/setup-game.sh does: skip gracefully if Pillow or the bake
itself isn't available, never treat it as a hard failure.
"""

import subprocess
import sys
from pathlib import Path

_PROJECT_ROOT = Path(__file__).resolve().parent.parent.parent
_BAKE_SCRIPT = _PROJECT_ROOT / "scripts" / "tools" / "bake_vegetation.py"


def pillow_available() -> bool:
    try:
        import PIL  # noqa: F401
    except ImportError:
        return False
    return True


def bake(target_dir, log=print) -> bool:
    """Returns True if a vegetation cache was written, False if skipped."""
    if not pillow_available():
        log("Optional far-canopy cache skipped: Pillow isn't installed.")
        return False
    output = Path(target_dir) / "models" / "vegetation.vgi"
    result = subprocess.run(
        [sys.executable, str(_BAKE_SCRIPT), str(target_dir), str(output)],
        capture_output=True, text=True,
    )
    if result.returncode != 0:
        log("Vegetation cache was not generated; the game will use original vegetation.")
        return False
    log(result.stdout.strip())
    return True
