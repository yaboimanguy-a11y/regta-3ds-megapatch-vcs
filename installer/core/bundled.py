"""Finds the per-OS helper binaries the packaged installer ships with
(ffmpeg, the LCS audio decoder, and — if present — the private reVCS
converter), and falls back to the system PATH for local development.

installer/bundled/<platform>/ is filled in by CI at package time (see
installer/packaging/); nothing under it is committed to the repository.
"""

import platform
import shutil
import subprocess
import sys
from pathlib import Path

_INSTALLER_ROOT = Path(__file__).resolve().parent.parent


def _platform_dir_name() -> str:
    system = platform.system().lower()
    if system == "darwin":
        return "macos"
    if system == "windows":
        return "windows"
    return "linux"


def _bundled_dir() -> Path:
    # When PyInstaller packages this app, bundled files live next to the
    # frozen executable (sys._MEIPASS for a onefile build); otherwise next
    # to the source tree, under installer/bundled/<platform>/.
    base = Path(getattr(sys, "_MEIPASS", _INSTALLER_ROOT))
    return base / "bundled" / _platform_dir_name()


def _exe_name(name: str) -> str:
    return f"{name}.exe" if platform.system().lower() == "windows" else name


def find_tool(name: str):
    """Return a Path to a bundled copy of `name`, or None if not bundled."""
    candidate = _bundled_dir() / _exe_name(name)
    return candidate if candidate.is_file() else None


def resolve_ffmpeg() -> str:
    """Bundled ffmpeg if shipped, otherwise whatever is on PATH."""
    bundled = find_tool("ffmpeg")
    if bundled is not None:
        return str(bundled)
    on_path = shutil.which("ffmpeg")
    if on_path is None:
        raise RuntimeError(
            "ffmpeg is required and wasn't found. A packaged installer "
            "should ship it; a development checkout needs it on PATH."
        )
    return on_path


def resolve_lcs_decoder() -> str:
    """Bundled lcs_vb_decode if shipped; otherwise compile it once from
    stories/tools/lcs_vb_decode.cpp for local development/testing."""
    bundled = find_tool("lcs_vb_decode")
    if bundled is not None:
        return str(bundled)

    project_root = _INSTALLER_ROOT.parent
    source = project_root / "stories" / "tools" / "lcs_vb_decode.cpp"
    if not source.is_file():
        raise RuntimeError("lcs_vb_decode isn't bundled and its source isn't available to build.")
    compiler = shutil.which("c++") or shutil.which("clang++") or shutil.which("g++")
    if compiler is None:
        raise RuntimeError(
            "lcs_vb_decode isn't bundled and no C++ compiler is available "
            "to build it from source."
        )
    cache_dir = Path.home() / ".cache" / "regta-installer"
    cache_dir.mkdir(parents=True, exist_ok=True)
    built = cache_dir / _exe_name("lcs_vb_decode")
    if not built.is_file() or built.stat().st_mtime < source.stat().st_mtime:
        subprocess.run(
            [compiler, "-O3", "-std=c++11", str(source), "-o", str(built)],
            check=True,
        )
    return str(built)


def resolve_revcs_converter():
    """Path to the private reVCS converter binary, if one is bundled.

    Returns None when it isn't present, so the public installer build
    (which never ships vcs/ source or a converter built from it) simply
    hides the reVCS option. See installer/core/vcs_pipeline.py.
    """
    bundled = find_tool("revcs-converter")
    return str(bundled) if bundled is not None else None
