"""Entry point for `python -m installer` and for PyInstaller.

PyInstaller runs this file directly (as __main__, with no package context),
so a plain `from .gui import main` fails with "attempted relative import
with no known parent package". Fall back to an absolute import in that case.
"""

import sys

if __package__ in (None, ""):
    from pathlib import Path

    sys.path.insert(0, str(Path(__file__).resolve().parent.parent))


def run():
    # `--self-check REPORT` is for CI: it tests the packaged app without a
    # window. The report is a file because a windowed Windows build has no
    # stdout.
    if len(sys.argv) == 3 and sys.argv[1] == "--self-check":
        from installer.core.selfcheck import main as self_check

        return self_check(sys.argv[2])

    from installer.gui import main

    return main()


if __name__ == "__main__":
    sys.exit(run())
