#!/bin/sh
# Build the VCS (PS2) data converter used by the reVCS port.
#
# aap's storiesconv (librwgta, no licence: fetched here, never committed)
# only works as a 32-bit program, so it is compiled for wasm32-wasip1 and run
# with Node's built-in WASI (tools/vcs/runwasi.mjs).
#
# Needs: Homebrew llvm + lld (wasm32 target), wasi-libc and wasi-runtimes
# (brew install llvm lld wasi-libc wasi-runtimes), git, node.
# Output: $OUT/vcsconv.wasm (per-file MDL->DFF / TEX->TXD / level split),
#         $OUT/vcsdump.wasm (tools/vcs/vcsdump.cpp: IDE/IPL/... dumps and
#         GTA3PS2.IMG conversion), $OUT/vcsworld.wasm
#         (tools/vcs/vcsworld.cpp: world sectors -> DFF/TXD/IDE/IPL) and
#         $OUT/vcstex (native host tool: prebuilds the 3DS txd.img).
set -eu

script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=$(CDPATH= cd -- "$script_dir/../.." && pwd)
work=${VCS_CONVERTER_DIR:-"$HOME/.cache/regta-vcs-converter"}
OUT=${OUT:-"$work/bin"}
LIBRWGTA_COMMIT=eb06ee545af46298696532b6f394cf83ac1337c3
LIBRW_COMMIT=18532c2e13efbc1aa43f0b00b4459831f9414de0
CXX=${WASM_CXX:-/opt/homebrew/opt/llvm/bin/clang++}
SYSROOT=${WASI_SYSROOT:-/opt/homebrew/share/wasi-sysroot}

[ -x "$CXX" ] || { echo "clang++ with the wasm32 target not found: $CXX" >&2; exit 2; }
[ -f "$SYSROOT/lib/wasm32-wasip1/libc++.a" ] || {
	echo "WASI sysroot not found at $SYSROOT (brew install wasi-libc wasi-runtimes)" >&2; exit 2; }

mkdir -p "$work" "$OUT"
fetch() { # repo dir commit
	if [ ! -d "$work/$2/.git" ]; then
		git clone -q "https://github.com/aap/$1.git" "$work/$2"
	fi
	git -C "$work/$2" fetch -q --depth 1 origin "$3" 2>/dev/null || true
	git -C "$work/$2" checkout -q "$3"
}
fetch librwgta librwgta "$LIBRWGTA_COMMIT"
fetch librw librw "$LIBRW_COMMIT"

cd "$work"
ls librw/src/*.cpp librw/src/*/*.cpp librwgta/src/*.cpp librwgta/tools/storiesconv/*.cpp > srcs.txt
grep -v "storiesconv/storiesconv.cpp" srcs.txt > srcs-lib.txt
FLAGS="--target=wasm32-wasip1 --sysroot=$SYSROOT -std=c++14 -O2 -w -fno-exceptions
 -DRW_NULL -DVCS -DNDEBUG -D_WASI_EMULATED_MMAN -D_WASI_EMULATED_SIGNAL
 -Ilibrw -Ilibrw/src -Ilibrwgta/src -Ilibrwgta/tools/storiesconv"
LDFLAGS="-lwasi-emulated-mman -lwasi-emulated-signal -Wl,--stack-first
 -Wl,-z,stack-size=8388608 -Wl,--initial-memory=268435456 -Wl,--max-memory=2147483648"

echo "building vcsconv.wasm"
# shellcheck disable=SC2086
"$CXX" $FLAGS @srcs.txt $LDFLAGS -o "$OUT/vcsconv.wasm"
echo "building vcsdump.wasm"
# shellcheck disable=SC2086
"$CXX" $FLAGS -Dmain=storiesconv_main -c librwgta/tools/storiesconv/storiesconv.cpp -o storiesconv_nomain.o
# shellcheck disable=SC2086
"$CXX" $FLAGS @srcs-lib.txt storiesconv_nomain.o "$root/tools/vcs/vcsdump.cpp" $LDFLAGS -o "$OUT/vcsdump.wasm"
echo "building vcsworld.wasm"
# shellcheck disable=SC2086
"$CXX" $FLAGS @srcs-lib.txt storiesconv_nomain.o "$root/tools/vcs/vcsworld.cpp" $LDFLAGS -o "$OUT/vcsworld.wasm"
cp "$root/tools/vcs/runwasi.mjs" "$OUT/"
# vcstex is a plain host program (64-bit is fine; no librwgta involved)
echo "building vcstex"
"${HOST_CXX:-c++}" -O2 -std=c++17 -pthread "$root/tools/vcs/vcstex.cpp" \
    "$root/common/librw/src/3ds/tex/rg_etc1.cpp" -o "$OUT/vcstex"
echo "ok: $OUT/vcsconv.wasm $OUT/vcsdump.wasm $OUT/vcsworld.wasm $OUT/vcstex"
