#!/bin/sh
# Downloads a static ffmpeg build for this host and verifies it against
# installer/packaging/ffmpeg-hashes.txt before placing it at
# installer/bundled/<platform>/ffmpeg. See installer/bundled/README.md.
set -eu

script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
project_root=$(CDPATH= cd -- "$script_dir/../.." && pwd)
hashes="$script_dir/ffmpeg-hashes.txt"

case "$(uname -s)" in
	Darwin) platform=macos ;;
	Linux) platform=linux ;;
	*) echo "fetch_ffmpeg.sh: unexpected host $(uname -s); use fetch_ffmpeg.ps1 on Windows" >&2; exit 2 ;;
esac

line=$(grep -E "^$platform[[:space:]]" "$hashes" | head -1)
[ -n "$line" ] || { echo "No pin for $platform in $hashes" >&2; exit 3; }
url=$(printf '%s\n' "$line" | awk '{print $3}')
sha256=$(printf '%s\n' "$line" | awk '{print $4}')

if [ "$url" = "UNVERIFIED" ] || [ "$sha256" = "UNVERIFIED" ]; then
	echo "ffmpeg-hashes.txt still has a placeholder for $platform." >&2
	echo "Pin a real version/url/sha256 before running this in CI." >&2
	exit 4
fi

out_dir="$project_root/installer/bundled/$platform"
mkdir -p "$out_dir"
work_dir=$(mktemp -d)
trap 'rm -rf "$work_dir"' EXIT

archive="$work_dir/ffmpeg-download"
curl -fsSL "$url" -o "$archive"
if command -v sha256sum >/dev/null 2>&1; then
	echo "$sha256  $archive" | sha256sum -c -
else
	echo "$sha256  $archive" | shasum -a 256 -c -
fi

case "$url" in
	*.zip)
		if ! unzip -p "$archive" '*/ffmpeg' > "$out_dir/ffmpeg" 2>/dev/null || [ ! -s "$out_dir/ffmpeg" ]; then
			unzip -p "$archive" 'ffmpeg' > "$out_dir/ffmpeg"
		fi
		;;
	*.tar.xz|*.tar.gz) tar -xf "$archive" -O --wildcards '*/bin/ffmpeg' > "$out_dir/ffmpeg" ;;
	*) echo "Don't know how to extract $url" >&2; exit 5 ;;
esac

chmod +x "$out_dir/ffmpeg"
echo "Installed $out_dir/ffmpeg"
