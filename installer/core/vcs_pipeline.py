"""Optional reVCS (Vice City Stories) support.

This module knows nothing about vcs/ — only a CLI contract. reVCS's own
conversion pipeline (vcs/scripts/setup-vcs.sh) lives in a private checkout
that is never pushed to the public fork, and its Python orchestration
(vcs/tools/*.py) can't be shipped as source either way. So the public
installer only ever shells out to a prebuilt `revcs-converter` binary that
takes the same three arguments as setup-vcs.sh:

    revcs-converter VCS.ISO RELCS_DIR OUT_DIR

That binary is built from the private vcs/ checkout's own release pipeline
(bundling vcs/tools/*.py and its WASM converters into one compiled
executable — no .py files ship) and distributed through the private
release channel, not this repository's CI. When it isn't bundled with this
build of the installer, reVCS simply isn't offered as an option.
"""

import subprocess
from pathlib import Path

from . import bundled
from .pipeline import InstallError, Progress, install as install_game


def available() -> bool:
    return bundled.resolve_revcs_converter() is not None


def run(lcs_source_dir, vcs_iso_path, sd_3ds_dir, progress: Progress = Progress()):
    """Prepare reLCS (if not already done) then run the reVCS converter.

    lcs_source_dir is the player's own LCS data (same input setup-game.sh
    relcs takes); the LCS folder it produces under sd_3ds_dir/relcs is what
    reVCS borrows animation and sound-effect data from.
    """
    converter = bundled.resolve_revcs_converter()
    if converter is None:
        raise InstallError(
            "The reVCS converter isn't included in this build of the "
            "installer. reVCS is still work in progress; get the separate "
            "reVCS release to set it up."
        )

    progress.stage("Preparing Liberty City Stories data (reVCS needs it)")
    relcs_target = install_game("relcs", lcs_source_dir, sd_3ds_dir, progress)

    vcs_target = str(Path(sd_3ds_dir) / "revcs")
    Path(vcs_target).mkdir(parents=True, exist_ok=True)

    progress.stage("Converting Vice City Stories (this is the long step)")
    result = subprocess.run(
        [converter, str(vcs_iso_path), relcs_target, vcs_target],
        capture_output=True, text=True,
    )
    if result.returncode != 0:
        raise InstallError(f"reVCS conversion failed:\n{result.stdout}\n{result.stderr}")
    progress.log(result.stdout.strip())
    progress.stage("Done")
    return vcs_target
