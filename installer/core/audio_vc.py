"""Vice City continuous-radio conversion, reusing the project's own
pure-Python converter (miami/tools/convert_vc_radio_3ds.py) instead of
duplicating it. Only the ffmpeg binary it shells out to is swapped for the
bundled one.
"""

import importlib.util
import os
from pathlib import Path

from . import bundled

_PROJECT_ROOT = Path(__file__).resolve().parent.parent.parent
_MODULE_PATH = _PROJECT_ROOT / "miami" / "tools" / "convert_vc_radio_3ds.py"


def _load_converter():
    spec = importlib.util.spec_from_file_location("convert_vc_radio_3ds", _MODULE_PATH)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def convert_vc_radio(source_audio_dir, dest_audio_dir):
    """Convert VC's continuous music streams into dest_audio_dir."""
    ffmpeg_path = bundled.resolve_ffmpeg()
    ffmpeg_dir = str(Path(ffmpeg_path).parent)
    previous_path = os.environ.get("PATH", "")
    os.environ["PATH"] = ffmpeg_dir + os.pathsep + previous_path
    try:
        converter = _load_converter()
        converter.convert(source_audio_dir, dest_audio_dir, overwrite=True)
    finally:
        os.environ["PATH"] = previous_path
