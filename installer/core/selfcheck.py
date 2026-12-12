"""Checks that a packaged installer contains everything it needs at runtime.

CI runs this inside the packaged app (`REGTA-Installer --self-check REPORT`)
on every OS, so a file left out of installer.spec fails the build instead of
failing on a player's machine part-way through setup.
"""

import subprocess
import tempfile
from pathlib import Path

from . import audio_vc, bundled, filecopy
from .games import GAMES
from .pipeline import override_path


def find_problems():
    problems = []
    for name in ("ffmpeg", "lcs_vb_decode", "revcs-converter"):
        if bundled.find_tool(name) is None:
            problems.append(f"Tool isn't bundled: {name}")
    converter = bundled.find_tool("revcs-converter")
    if converter is not None:
        # it unpacks its own files and starts every tool the conversion uses
        check = subprocess.run([str(converter), "--self-check"], stdin=subprocess.DEVNULL,
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
        if check.returncode != 0:
            problems.append(f"reVCS converter: {check.stdout.strip()}")

    with tempfile.TemporaryDirectory() as temporary:
        for game, info in GAMES.items():
            for relative in info.overrides:
                source = override_path(game, relative)
                target = Path(temporary) / game / relative
                if not source.exists():
                    problems.append(f"Override is missing: {source}")
                    continue
                filecopy.copy_path(source, target)
                copied = [target] if target.is_file() else [p for p in target.rglob("*") if p.is_file()]
                if not copied or any(p.stat().st_size == 0 for p in copied):
                    problems.append(f"Override is empty: {source}")

    try:
        audio_vc._load_converter()
    except Exception as error:
        problems.append(f"Vice City radio converter doesn't load: {error!r}")
    return problems


def main(report_path) -> int:
    problems = find_problems()
    lines = problems or ["self-check passed"]
    Path(report_path).write_text("\n".join(lines) + "\n", encoding="utf-8")
    return 1 if problems else 0
