#!/bin/sh
# Compiles stories/tools/lcs_vb_decode.cpp once for this host, into
# installer/bundled/<platform>/lcs_vb_decode[.exe]. Run on each CI runner
# (macOS, Linux; Windows uses build_lcs_decoder.ps1 instead) before
# PyInstaller packages the installer for that OS.
set -eu

script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
project_root=$(CDPATH= cd -- "$script_dir/../.." && pwd)
source="$project_root/stories/tools/lcs_vb_decode.cpp"

case "$(uname -s)" in
	Darwin) platform=macos ;;
	Linux) platform=linux ;;
	*) echo "build_lcs_decoder.sh: unexpected host $(uname -s); use build_lcs_decoder.ps1 on Windows" >&2; exit 2 ;;
esac

out_dir="$project_root/installer/bundled/$platform"
mkdir -p "$out_dir"

compiler=${CXX:-c++}
command -v "$compiler" >/dev/null 2>&1 || { echo "No C++ compiler ($compiler) found." >&2; exit 3; }

"$compiler" -O3 -std=c++11 "$source" -o "$out_dir/lcs_vb_decode"
echo "Built $out_dir/lcs_vb_decode"
