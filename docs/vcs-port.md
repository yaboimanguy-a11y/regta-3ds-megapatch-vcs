# Vice City Stories (reVCS) port: status

Built on the Liberty City Stories tree (`stories/`), since VCS uses the same
Rockstar Leeds engine. Like the LCS port, it reads PC-format data: IMG v1 +
`.dir`, DFF, TXD, COL, IDE/IPL, IFP and GXT. The PS2 data is therefore
converted on the host first. Never commit game data or converted files.

## Converter
```sh
brew install llvm lld wasi-libc wasi-runtimes
./scripts/tools/build-vcs-converter.sh
```
This fetches aap's librwgta (`tools/storiesconv`, built with `-DVCS`) and
librw at pinned commits into `~/.cache/regta-vcs-converter`. storiesconv only
works as a 32-bit program, so both tools are built for `wasm32-wasip1` and run
with Node's built-in WASI:

```sh
B=~/.cache/regta-vcs-converter/bin
WASI_DATA=/path/to/dir node --no-warnings $B/runwasi.mjs $B/vcsdump.wasm /data/game.dat ide > vcs.ide
```

The sandbox sees only the current directory, plus `$WASI_DATA` as `/data` and
`$WASI_OUT` as `/out`.

- **`vcsdump.wasm`** (`tools/vcs/vcsdump.cpp`) takes `game.dat` (GAME.DTZ,
  zlib-inflated) plus a mode:
  - `ide`, `ipl`, `2dfx`, `zones`, `cull`, `pedstats`, `paths`, `vehicles`,
    `markers` and `txd` write the game's tables in reVC text formats;
  - `img GTA3PS2.IMG [first id]` converts every streamed model and texture
    list. Restart after the id in `img.progress` if the tool stops on a bad
    resource.
- **`vcsconv.wasm`** is storiesconv itself:
  - converts a single MDL to DFF or TEX to TXD;
  - `x.lvl` (an inflated `X.LVZ`), with `x.limg` beside it (a copy of
    `X.IMG`), splits that level into `x.\worldNNNN.wrld` sector files.

## Spike results (US disc SLUS-21590)

| Input | Result |
| --- | --- |
| `game.dat` tables | IDE 4,941 lines, IPL 10,265 instances, 2dfx 688, zones 250, cull 631, ped stats, path node coordinates, vehicle data. Some names are `null` or wrong, because VCS stores names as hashes. |
| `GTA3PS2.IMG` | 652 DFF + 823 TXD, all of which librw reads back, plus 103 raw collision/animation chunks. Two models (`ShpKpr3`, `fingers`) crash storiesconv's `convertStripPS2`. |
| `BEACH.LVZ` + `.IMG` | 5,414 world sectors split out. Sector contents (building geometry as VU1/VIF packets, instances, textures) are **not converted**; storiesconv's `dumpSector` is a stub. |

## Next steps (Phase 1: free roam in the VCS map)
1. **World converter** (`tools/vcs`): turn each sector's building geometry
   (`sBuildingGeometry`, VIF unpacks) into DFF, and its textures into TXD.
   Merge with the `game.dat` building/treadable/dummy placements into IPL.
   References: aap's `storiesview` sector renderer, and gta-vcs-recomp's
   RSL/XTX notes (GPL: read them, don't copy code).
2. **Collision**: convert the Leeds `col` chunks to COL1.
3. **Paths**: build IDE/IPL `path` sections from the path node data.
4. **Pack the output**: IMG v1 + `.dir` and `DATA/gta_vcs.DAT`, via a
   `convert-vcs.sh` hooked into `setup-game.sh revcs`.
5. **Fork the game tree**: `stories/` to `vcs/` (`revcs`, `sdmc:/3ds/revcs/`),
   with world bounds and pools as planned in the megapatch plan.
