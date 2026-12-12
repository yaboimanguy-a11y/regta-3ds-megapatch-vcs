"""Orchestrates one game's data setup, mirroring scripts/setup-game.sh's
overall sequence: validate -> copy -> convert audio -> copy overrides ->
bake vegetation -> done. Used by both the GUI and installer/cli.py.
"""

from pathlib import Path

from . import audio_lcs, audio_vc, filecopy, vegetation
from .games import GAMES
from .validate import validate_placement, validate_source


class InstallError(Exception):
    pass


class Progress:
    """A tiny progress sink the GUI/CLI can subclass or replace."""

    def stage(self, name: str):
        pass

    def file_done(self, relative_path: str):
        pass

    def log(self, message: str):
        pass


def override_path(game: str, relative: str) -> Path:
    """Where a curated override lives, in a checkout or a packaged build
    (installer.spec keeps the repository layout)."""
    project_root = Path(__file__).resolve().parent.parent.parent
    return project_root / "gamefiles" / game / relative


def check(game: str, source_dir: str, sd_3ds_dir: str):
    """Returns the target folder and any problems found, without copying
    anything. Lets the GUI show errors before starting real work."""
    info = GAMES[game]
    target = str(Path(sd_3ds_dir) / info.runtime_dir)
    problems = validate_source(game, source_dir)
    problems += validate_placement(source_dir, target)
    return target, problems


def install(game: str, source_dir: str, sd_3ds_dir: str, progress: Progress = Progress()):
    info = GAMES[game]
    target, problems = check(game, source_dir, sd_3ds_dir)
    if problems:
        raise InstallError("\n".join(problems))

    Path(target).mkdir(parents=True, exist_ok=True)

    progress.stage(f"Copying {info.label} data")
    exclude = filecopy.RELCS_EXCLUDES if game == "relcs" else filecopy.COMMON_EXCLUDES
    filecopy.copy_tree(source_dir, target, exclude, on_file=progress.file_done)

    if game == "relcs":
        progress.stage("Converting Liberty City Stories music")
        audio_lcs.convert_music(Path(source_dir) / "AUDIO", Path(target) / "AUDIO",
                                 on_file=progress.file_done)
        progress.stage("Converting Liberty City Stories news and cutscene audio")
        audio_lcs.convert_streams(Path(source_dir) / "AUDIO", Path(target) / "AUDIO",
                                   on_file=progress.file_done)
        audio_lcs.clean_stale_fallbacks(Path(target) / "AUDIO")

    if game == "revc":
        progress.stage("Converting Vice City radio stations")
        vc_audio_dir = _find_audio_dir(source_dir)
        if vc_audio_dir is None:
            raise InstallError("Vice City Audio directory is missing.")
        audio_vc.convert_vc_radio(vc_audio_dir, Path(target) / "Audio")

    progress.stage("Applying the hardware-tested REGTA 3DS runtime overrides")
    for relative in info.overrides:
        source_path = override_path(game, relative)
        if not source_path.exists():
            raise InstallError(f"Required runtime override is missing: {source_path}")
        filecopy.copy_path(source_path, Path(target) / relative, on_file=progress.file_done)

    progress.stage("Baking optional vegetation cache")
    vegetation.bake(target, log=progress.log)

    progress.stage("Done")
    return target


def _find_audio_dir(source_dir):
    for entry in Path(source_dir).iterdir():
        if entry.is_dir() and entry.name.lower() == "audio":
            return entry
    return None
