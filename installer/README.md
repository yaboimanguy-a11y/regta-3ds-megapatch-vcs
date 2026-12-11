# REGTA Installer

A small GUI wizard that does what `scripts/setup-game.sh` does — prepare
your own `re3`/`revc`/`relcs` game data for the SD card — without a
terminal. Built for people who aren't comfortable with the command line;
developers and CI keep using `scripts/setup-game.sh` directly.

## Running it

- **Packaged**: download `REGTA-Installer-macOS`/`-Windows.exe`/`-Linux`
  from the [latest release](../../../releases/latest) and run it. Nothing
  else needs installing — ffmpeg and the LCS audio decoder are bundled.
- **From a checkout** (development/testing): `python3 -m installer` opens
  the GUI; `python3 -m installer.cli re3 "/path/to/GTA III" "/Volumes/SD/3ds"`
  runs the same pipeline headlessly, with the same arguments as
  `scripts/setup-game.sh`. Needs Python 3.9+ with Tk (ships with most
  Python installs); ffmpeg and a C++ compiler on `PATH` as a fallback when
  nothing is bundled (see `installer/core/bundled.py`).

## How it's built

- `installer/core/` is a from-scratch Python port of `scripts/setup-game.sh`
  and the audio-conversion tools it calls (`stories/tools/convert_lcs_*.sh`,
  `miami/tools/convert_vc_radio_3ds.py`), so the installer needs no POSIX
  shell, `rsync`, or compiler at runtime. The shell script itself is
  untouched and still the source of truth for the CLI/CI path.
- `installer/gui.py` is the Tkinter wizard; `installer/cli.py` is a
  headless equivalent for testing/scripting.
- `installer/bundled/` holds the per-OS `ffmpeg`/`lcs_vb_decode` binaries
  CI fetches/builds at package time (see `installer/bundled/README.md`);
  it's empty in a plain checkout.
- `installer/packaging/` has the PyInstaller spec and the scripts that
  fill in `bundled/` before packaging. The CI job is `package-installer`
  in `.github/workflows/build-3ds.yml`.

## reVCS

`installer/core/vcs_pipeline.py` can drive the full Liberty City Stories →
Vice City Stories pipeline, but only by shelling out to a prebuilt
`revcs-converter` binary — it never imports or bundles any `vcs/` source.
That binary is built and distributed separately, from the private `vcs/`
checkout's own release pipeline; a build of this installer from the public
repository simply doesn't include it, so reVCS won't appear as an option.
