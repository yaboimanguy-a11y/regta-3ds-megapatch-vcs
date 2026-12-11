"""A headless entry point for scripting/testing the installer core without
Tkinter, with the exact same argument order as scripts/setup-game.sh.

    python3 -m installer.cli re3 "/path/to/GTA III" "/Volumes/SD/3ds"
"""

import sys

from .core.pipeline import InstallError, Progress, install


class PrintProgress(Progress):
    def stage(self, name):
        print(f"== {name}")

    def file_done(self, relative_path):
        pass

    def log(self, message):
        if message:
            print(message)


def main(argv=None):
    argv = sys.argv[1:] if argv is None else argv
    if len(argv) != 3:
        print("usage: python3 -m installer.cli [re3|revc|relcs] ORIGINAL_GAME_DIR SD_3DS_DIR",
              file=sys.stderr)
        return 2
    game, source_dir, sd_3ds_dir = argv
    try:
        target = install(game, source_dir, sd_3ds_dir, PrintProgress())
    except InstallError as error:
        print(str(error), file=sys.stderr)
        return 1
    print(f"Prepared {game} data: {target}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
