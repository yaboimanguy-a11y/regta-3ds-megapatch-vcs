"""Entry point for `python -m installer` and for PyInstaller.

PyInstaller runs this file directly (as __main__, with no package context),
so a plain `from .gui import main` fails with "attempted relative import
with no known parent package". Fall back to an absolute import in that case.
"""

if __package__ in (None, ""):
    import sys
    from pathlib import Path

    sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
    from installer.gui import main
else:
    from .gui import main

if __name__ == "__main__":
    main()
