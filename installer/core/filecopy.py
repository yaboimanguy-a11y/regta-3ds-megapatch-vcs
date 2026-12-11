"""A small `rsync -a --exclude=...`-equivalent, so the installer needs no
external rsync binary (there is no native one on Windows).

Only the behaviour scripts/setup-game.sh actually relies on is reproduced:
copy files/directories from source into destination, skip anything matching
one of the exclude patterns, create missing directories, and never delete
anything already present at the destination (so existing `userfiles/` saves
are left alone, same as plain `rsync -a` without --delete).
"""

import fnmatch
import os
import shutil
from pathlib import Path


def _anchored_match(relative_posix: str, pattern: str) -> bool:
    # rsync's "*" never crosses a "/" (unlike fnmatch's, which does), so an
    # anchored pattern like "AUDIO/MUSIC/*.VB" must match component-by-
    # component, not as one fnmatch over the whole relative path.
    pattern_parts = pattern.split("/")
    path_parts = relative_posix.split("/")
    if len(pattern_parts) != len(path_parts):
        return False
    return all(fnmatch.fnmatch(path, part) for path, part in zip(path_parts, pattern_parts))


def _pattern_matches(relative_posix: str, name: str, is_dir: bool, pattern: str) -> bool:
    dir_only = pattern.endswith("/")
    clean = pattern.rstrip("/")
    if dir_only and not is_dir:
        return False
    if "/" in clean:
        return _anchored_match(relative_posix, clean)
    return fnmatch.fnmatch(name, clean)


def _is_excluded(relative: Path, is_dir: bool, exclude_patterns) -> bool:
    relative_posix = relative.as_posix()
    name = relative.name
    return any(
        _pattern_matches(relative_posix, name, is_dir, pattern)
        for pattern in exclude_patterns
    )


def count_files(source_dir, exclude_patterns=()):
    """Count files that copy_tree would actually copy, for a progress total."""
    source = Path(source_dir)
    total = 0
    for dirpath, dirnames, filenames in os.walk(source):
        current = Path(dirpath)
        dirnames[:] = [
            d for d in dirnames
            if not _is_excluded(current.relative_to(source) / d, True, exclude_patterns)
        ]
        for name in filenames:
            relative = current.relative_to(source) / name
            if not _is_excluded(relative, False, exclude_patterns):
                total += 1
    return total


def copy_tree(source_dir, dest_dir, exclude_patterns=(), on_file=None):
    """Copy source_dir's contents into dest_dir, honouring exclude_patterns.

    on_file(relative_path_str) is called after each file is copied, so the
    GUI can drive a progress bar.
    """
    source = Path(source_dir)
    dest = Path(dest_dir)
    dest.mkdir(parents=True, exist_ok=True)

    for dirpath, dirnames, filenames in os.walk(source):
        current = Path(dirpath)
        rel_dir = current.relative_to(source)
        dirnames[:] = [
            d for d in dirnames
            if not _is_excluded(rel_dir / d, True, exclude_patterns)
        ]
        (dest / rel_dir).mkdir(parents=True, exist_ok=True)
        for name in filenames:
            relative = rel_dir / name
            if _is_excluded(relative, False, exclude_patterns):
                continue
            target_path = dest / relative
            target_path.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(current / name, target_path)
            if on_file is not None:
                on_file(relative.as_posix())


def copy_path(source_path, dest_path, on_file=None):
    """Copy a single file or directory tree (used for gamefiles overrides)."""
    source = Path(source_path)
    dest = Path(dest_path)
    if source.is_dir():
        copy_tree(source, dest, on_file=on_file)
    else:
        dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source, dest)
        if on_file is not None:
            on_file(dest.name)


# Exclude lists mirroring scripts/setup-game.sh exactly.
COMMON_EXCLUDES = (".DS_Store", "._*", "*.exe", "*.dll", "*.dmp", "*.log",
                   "userfiles/", "userfiles_*/")
RELCS_EXCLUDES = (".DS_Store", "._*", "*.exe", "*.dll",
                   "AUDIO/MUSIC/*.VB", "AUDIO/NEWS/*.VB", "AUDIO/CUTSCENE/*.VB",
                   "AUDIO/SET*/", "userfiles/", "userfiles_*/")
