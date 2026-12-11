"""Static facts about the three supported games.

Kept separate from the step modules so the GUI, the pipeline and the
validators all agree on names, folders and labels in one place.
"""

from dataclasses import dataclass


@dataclass(frozen=True)
class GameInfo:
    id: str  # re3 / revc / relcs — matches scripts/setup-game.sh and gamefiles/<id>
    label: str  # shown in the GUI
    runtime_dir: str  # folder name under sdmc:/3ds/
    overrides: tuple  # relative paths copied from gamefiles/<id>/


GAMES = {
    "re3": GameInfo(
        id="re3",
        label="Grand Theft Auto III",
        runtime_dir="re3",
        overrides=(
            "TEXT/american.gxt",
            "audio/music",
            "data/PARTICLE.CFG",
            "data/main_d.scm",
            "data/main_freeroam.scm",
            "movies",
        ),
    ),
    "revc": GameInfo(
        id="revc",
        label="Grand Theft Auto: Vice City",
        runtime_dir="miami",
        overrides=(
            "Audio/music",
            "TEXT/american.gxt",
            "data/particle.cfg",
            "movies",
        ),
    ),
    "relcs": GameInfo(
        id="relcs",
        label="Grand Theft Auto: Liberty City Stories",
        runtime_dir="relcs",
        overrides=(
            "AUDIO/MUSIC",
            "movies",
            "txd/LOADSC0.TXD",
        ),
    ),
}

ORDER = ("re3", "revc", "relcs")
