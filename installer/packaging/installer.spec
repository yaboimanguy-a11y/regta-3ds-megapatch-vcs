# PyInstaller spec for the REGTA Installer GUI. One spec for all three OSes
# (PyInstaller's own platform detection picks the right bootloader); the
# CI workflow (.github/workflows/installer.yml) runs it once per OS, after
# installer/bundled/<platform>/ has been filled in from a reVCS release's
# converter zip (or by build_lcs_decoder.* and fetch_ffmpeg.* by hand).
#
# Usage: pyinstaller --distpath dist --workpath build installer/packaging/installer.spec

import platform
import sys
from pathlib import Path

project_root = Path(SPECPATH).resolve().parent.parent  # installer/packaging -> repo root
platform_dir = {"Darwin": "macos", "Windows": "windows"}.get(platform.system(), "linux")
bundled_dir = project_root / "installer" / "bundled" / platform_dir

datas = []
if bundled_dir.is_dir():
    datas.append((str(bundled_dir), f"bundled/{platform_dir}"))

# Repository files the installer reads at runtime. They keep their repository
# paths inside the bundle, because installer/core finds them relative to its
# own location. Only the curated overrides are taken, not all of gamefiles/.
sys.path.insert(0, str(project_root))
from installer.core.games import GAMES

runtime_files = ["miami/tools/convert_vc_radio_3ds.py"]
for info in GAMES.values():
    runtime_files += [f"gamefiles/{info.id}/{relative}" for relative in info.overrides]
for relative in runtime_files:
    source = project_root / relative
    if not source.exists():
        raise SystemExit(f"Runtime file is missing: {source}")
    destination = relative if source.is_dir() else str(Path(relative).parent)
    datas.append((str(source), destination))

a = Analysis(
    [str(project_root / "installer" / "__main__.py")],
    pathex=[str(project_root)],
    datas=datas,
    # The last three are imported by convert_vc_radio_3ds.py, which is loaded by
    # path, so PyInstaller can't see what it needs.
    hiddenimports=["tkinter", "argparse", "shutil", "tempfile"],
    hookspath=[],
    excludes=[],
    noarchive=False,
)
pyz = PYZ(a.pure)

is_macos = platform.system() == "Darwin"

if is_macos:
    # A .app bundle can't be a single file, so this is onedir + BUNDLE.
    exe = EXE(pyz, a.scripts, [], exclude_binaries=True,
              name="REGTA-Installer", console=False)
    coll = COLLECT(exe, a.binaries, a.datas, name="REGTA-Installer")
    app = BUNDLE(
        coll,
        name="REGTA Installer.app",
        icon=None,
        bundle_identifier="com.regta.installer",
    )
else:
    # Windows/Linux: onefile, so the CI artifact is one executable to
    # download and run.
    exe = EXE(pyz, a.scripts, a.binaries, a.datas, [],
              name="REGTA-Installer", console=False)
