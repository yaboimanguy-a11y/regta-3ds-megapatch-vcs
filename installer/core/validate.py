"""Plain-language source/target checks, ported from scripts/setup-game.sh.

Each function returns a list of problem strings (empty means "looks fine").
Nothing here modifies the filesystem; it only looks.
"""

from pathlib import Path


class ProblemList(list):
    """A list of human-readable problems. Truthy only when non-empty."""


def _exists_either_case(base: Path, *relatives: str) -> bool:
    return any((base / relative).is_file() for relative in relatives)


def validate_source(game: str, source_dir: str) -> ProblemList:
    """Check that source_dir looks like the right original game install."""
    problems = ProblemList()
    base = Path(source_dir)

    if not base.is_dir():
        problems.append(f"That folder doesn't exist: {source_dir}")
        return problems

    if game in ("re3", "revc"):
        if not _exists_either_case(base, "models/gta3.img", "MODELS/GTA3.IMG"):
            problems.append(
                "This doesn't look like a GTA III or Vice City PC install "
                "— I couldn't find models/gta3.img in that folder."
            )
    if game == "revc":
        if not _exists_either_case(base, "data/gta_vc.dat", "DATA/GTA_VC.DAT"):
            problems.append(
                "This doesn't look like a Vice City install "
                "— I couldn't find data/gta_vc.dat."
            )
    if game == "relcs":
        if not _exists_either_case(base, "DATA/gta_lcs.DAT", "data/gta_lcs.dat"):
            problems.append(
                "This doesn't look like converted Liberty City Stories PS2 data "
                "— I couldn't find DATA/gta_lcs.DAT. Use the reLCS Asset "
                "Converter first (see stories/README.md)."
            )
        if not (base / "AUDIO" / "sfx.RAW").is_file():
            problems.append("LCS audio is missing: AUDIO/sfx.RAW wasn't found.")
        for stream_dir in ("MUSIC", "NEWS", "CUTSCENE"):
            if not (base / "AUDIO" / stream_dir).is_dir():
                problems.append(f"LCS audio is missing: the AUDIO/{stream_dir} folder wasn't found.")

    return problems


def sd_3ds_folder(chosen: str, game_folders) -> str:
    """The SD card's 3ds folder, from whichever folder the player picked: the
    card itself, the 3ds folder (some cards show it as 3DS) or a game's
    folder in it. Data one folder too deep is a black screen on the console."""
    path = Path(chosen)
    if path.name.lower() in game_folders and path.parent.name.lower() == "3ds":
        path = path.parent
    return str(path if path.name.lower() == "3ds" else path / "3ds")


def validate_placement(source_dir: str, target_dir: str) -> ProblemList:
    """Refuse to place the SD output inside the original game folder."""
    problems = ProblemList()
    try:
        source = Path(source_dir).resolve()
        target = Path(target_dir).resolve()
    except OSError:
        return problems
    if target == source or source in target.parents:
        problems.append(
            "The SD card folder can't be inside your original game folder. "
            "Pick a different SD destination."
        )
    return problems
