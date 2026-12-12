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
executable — no .py files ship) and published on the reVCS releases;
this repository's CI bundles that released binary. When it isn't bundled
with a build of the installer, reVCS simply isn't offered as an option.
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
    # Streamed line by line: the conversion takes an hour or more, and its
    # "== step" lines are the only sign it's still working.
    tail = []
    kwargs = {}
    if hasattr(subprocess, "CREATE_NO_WINDOW"):
        kwargs["creationflags"] = subprocess.CREATE_NO_WINDOW  # no console window on Windows
    proc = subprocess.Popen(
        [converter, str(vcs_iso_path), relcs_target, vcs_target],
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace", bufsize=1, **kwargs,
    )
    for line in proc.stdout:
        line = line.rstrip()
        if not line:
            continue
        tail = (tail + [line])[-40:]
        if line.startswith("== "):
            progress.stage(line[3:])
        progress.log(line)
    if proc.wait() != 0:
        raise InstallError("reVCS conversion failed:\n" + "\n".join(tail))
    progress.stage("Done")
    return vcs_target
