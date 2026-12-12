# Bundled binaries

Nothing in this folder is committed to the repository. The CI workflow
`.github/workflows/installer.yml` fills it in at package time, right before
running PyInstaller, so a packaged installer needs nothing installed on the
end user's machine. A development checkout has this folder empty, and
`installer/core/bundled.py` falls back to whatever is on `PATH` (plus an
on-the-fly compile of `lcs_vb_decode` if a C++ compiler is available).

## Layout CI produces

```text
installer/bundled/
├── macos/    revcs-converter, ffmpeg, lcs_vb_decode
├── windows/  revcs-converter.exe, ffmpeg.exe, lcs_vb_decode.exe
└── linux/    revcs-converter, ffmpeg, lcs_vb_decode
```

All three come from the published `revcs-converter-<os>.zip` of a reVCS
release (https://github.com/yaboimanguy-a11y/revcs-3ds-release), checked
against that release's `SHA256SUMS`. The reVCS converter is closed source and
is not built here; the workflow only bundles its released binary. Its
`workflow_dispatch` input `revcs_release` picks the release (default: latest).

The sections below describe how those binaries are made on the reVCS side,
and how to fill this folder by hand for a build without reVCS.

## ffmpeg

A static build per OS, pinned by exact version and verified by SHA-256
before use — the same discipline the root `README.md` uses for the r55
toolchain bootstrap. `installer/packaging/fetch_ffmpeg.sh` (POSIX shell,
used by the macOS/Linux CI jobs) and `fetch_ffmpeg.ps1` (the Windows job)
download one release build each from the sources below and verify it
against the hash recorded in `installer/packaging/ffmpeg-hashes.txt`
before extracting just the `ffmpeg` binary here.

| Platform | Source | Licence note |
| --- | --- | --- |
| macOS | https://evermeet.cx/ffmpeg/ (static, GPL build) | GPL — fine to redistribute the binary; no source changes made |
| Linux | https://github.com/BtbN/FFmpeg-Builds (static, GPL build) | same |
| Windows | https://github.com/BtbN/FFmpeg-Builds (static, GPL build) | same |

Pin the exact version/URL/hash the first time this is actually run in CI —
`ffmpeg-hashes.txt` ships with placeholders and must be filled in and
checked once, not assumed correct from this document alone.

## lcs_vb_decode

Built once per OS from `stories/tools/lcs_vb_decode.cpp` (self-contained
C++11, no dependencies) by `installer/packaging/build_lcs_decoder.sh` /
`.ps1`, using whatever C++ compiler each CI runner already has (no need to
pin a toolchain — the source is tiny and portable). This replaces the
shell scripts' "compile fresh on every run" approach with "compile once at
package time," so the shipped installer never needs a compiler at all.
