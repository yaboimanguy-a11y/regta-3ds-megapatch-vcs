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

a = Analysis(
    [str(project_root / "installer" / "__main__.py")],
    pathex=[str(project_root)],
    datas=datas,
    hiddenimports=["tkinter"],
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
