"""LCS audio conversion, reimplementing stories/tools/convert_lcs_music_adpcm_3ds.sh
and convert_lcs_streams_3ds.sh directly in Python so the GUI needs no POSIX
shell. Uses the bundled (or locally-built, for development) lcs_vb_decode
binary and the bundled ffmpeg.
"""

import subprocess
from pathlib import Path

from . import bundled


def _convert_one(decoder, ffmpeg, source_file: Path, dest_file: Path, ffmpeg_args):
    dest_file.parent.mkdir(parents=True, exist_ok=True)
    decode = subprocess.Popen([decoder, str(source_file)], stdout=subprocess.PIPE)
    try:
        command = [ffmpeg, "-hide_banner", "-loglevel", "error", "-y",
                   "-f", "s16le", "-ar", "32000", "-ac", "1", "-i", "pipe:0"]
        command += ffmpeg_args
        command += ["-map_metadata", "-1", str(dest_file)]
        result = subprocess.run(command, stdin=decode.stdout, check=False)
    finally:
        decode.stdout.close()
        decode.wait()
    if decode.returncode != 0:
        raise RuntimeError(f"lcs_vb_decode failed on {source_file}")
    if result.returncode != 0:
        raise RuntimeError(f"ffmpeg failed on {source_file}")


def convert_music(source_audio_dir, dest_audio_dir, sample_rate=24000, on_file=None):
    """MUSIC/*.VB -> 3DS mono IMA ADPCM WAV."""
    decoder = bundled.resolve_lcs_decoder()
    ffmpeg = bundled.resolve_ffmpeg()
    source = Path(source_audio_dir)
    dest = Path(dest_audio_dir)
    for input_file in sorted((source / "MUSIC").rglob("*")):
        if not input_file.is_file() or input_file.suffix.lower() != ".vb":
            continue
        relative = input_file.relative_to(source)
        output = dest / relative.with_suffix(".WAV")
        _convert_one(decoder, ffmpeg, input_file, output,
                     ["-ar", str(sample_rate), "-ac", "1", "-c:a", "adpcm_ima_wav"])
        if on_file is not None:
            on_file(relative.as_posix())


def convert_streams(source_audio_dir, dest_audio_dir, bitrate="64k", on_file=None):
    """NEWS and CUTSCENE *.VB -> 3DS mono MP3."""
    decoder = bundled.resolve_lcs_decoder()
    ffmpeg = bundled.resolve_ffmpeg()
    source = Path(source_audio_dir)
    dest = Path(dest_audio_dir)
    for stream_dir in ("NEWS", "CUTSCENE"):
        for input_file in sorted((source / stream_dir).rglob("*")):
            if not input_file.is_file() or input_file.suffix.lower() != ".vb":
                continue
            relative = input_file.relative_to(source)
            output = dest / relative.with_suffix(".MP3")
            _convert_one(decoder, ffmpeg, input_file, output,
                         ["-ar", "24000", "-ac", "1", "-c:a", "libmp3lame", "-b:a", bitrate])
            if on_file is not None:
                on_file(relative.as_posix())


def clean_stale_fallbacks(dest_audio_dir):
    """Remove leftover .VB/.MP3 fallbacks and split SET* banks from an
    earlier installation; mirrors the `find ... -delete` cleanup at the
    end of scripts/setup-game.sh's relcs branch. Saves live elsewhere and
    are never touched."""
    dest = Path(dest_audio_dir)
    for name, suffixes in (("MUSIC", (".vb", ".mp3")), ("NEWS", (".vb",)), ("CUTSCENE", (".vb",))):
        folder = dest / name
        if not folder.is_dir():
            continue
        for entry in folder.iterdir():
            if entry.is_file() and entry.suffix.lower() in suffixes:
                entry.unlink()
    for index in range(7):
        set_dir = dest / f"SET{index}"
        if set_dir.is_dir():
            for entry in sorted(set_dir.rglob("*"), reverse=True):
                if entry.is_file():
                    entry.unlink()
                else:
                    entry.rmdir()
            set_dir.rmdir()
