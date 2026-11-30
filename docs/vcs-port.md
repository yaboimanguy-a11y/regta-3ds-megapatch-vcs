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

## World converter (`tools/vcs/vcsworld.cpp`)

```sh
B=~/.cache/regta-vcs-converter/bin
# level files: X.LVZ inflated to x.lvl; the .IMG is read in place
WASI_DATA=/path/to/iso node --no-warnings $B/runwasi.mjs $B/vcsworld.wasm \
    beach.lvl /data/BEACH.IMG convert vb 10000
```

- `stats` prints the level, sector, pass and resource counts.
- `convert <prefix> <first model id>` writes these files into the current
  directory:
  - `<prefix>_NNNN.dff`: one per building id, containing every part from the
    exported passes;
  - `<prefix>_sNNN.txd`: one per world sector;
  - `<prefix>.ide` (objs) and `<prefix>.ipl` (inst);
  - `<prefix>_top.pgm`: a top-down height image for checking placement.

### How the format works
- The level chunk holds the resource table plus one sector header per chunk
  in the `.IMG`, at `globalTab`. Only chunks whose pass lists lie inside them
  are building sectors; the rest have another layout. The 63 VCS areas
  supply extra resources.
- An instance has a building id, a resource id, a half-float bounding sphere
  and a matrix. The matrix is relative to the sector origin on a 125 x 108.25
  grid, and also carries the geometry scale (positions are int16 / 32767).
- A building's geometry is a list of meshes (texture id, uvScale, VIF
  packets). Each packet holds batches of a triangle strip: V3-16 positions,
  V2-8 UVs and V4-5 prelight. Batches after the first repeat the strip's
  last two vertices.
- Each building is exported in the frame of its first instance: an
  orthonormalised rotation plus the world position, which go into the IPL.
  Every part's vertices are transformed into that frame, so the PS2 scale and
  any part offsets end up baked into the DFF.

### Results (all files read back by librw)

| Level | Buildings | Triangles | TXDs / textures | Size |
| --- | --- | --- | --- | --- |
| BEACH (`vb`, ids 10000+) | 3,400 | 638,207 | 317 / 6,764 | 299 MB |
| MAINLA (`vm`, ids 14000+) | 3,130 | 667,520 | 347 / 7,044 | 314 MB |
| MALL (`vl`, ids 18000+) | 377 | 279,364 | 26 / 967 | 52 MB |

The combined top view shows the whole map in place: Ocean Beach, Vice
Point, the islands, Downtown, the Havana and Haiti areas, the airport and the
stadium.

### Known gaps
- **Levels overlap.** BEACH and MAINLA both carry the buildings along their
  shared strip. `pack_vcs.py` removes the duplicates.
- **Passes left out for now:** LOD and super-LOD (they need LOD linking) and
  lights (night geometry, mostly in chunks not yet parsed).
- **Some packets fail to decode:** 17 parts in BEACH and 28 in MAINLA have
  VIF layouts the decoder does not accept.
- **Size:** textures are repeated across sector TXDs (each sector carries
  its own copy). `vcstex` compresses them to ETC1 (see *Textures*), but
  sharing them across sectors still needs engine support.
- **Colour scale:** PS2 vertex colour and texture scale (0x80 = 1.0) still
  needs checking in game.
- **Not handled yet:** interiors and building swaps.

## Packing (`tools/vcs/pack_vcs.py`)

```sh
D=~/.cache/regta-vcs-converter/data
python3 -I tools/vcs/pack_vcs.py --level $D/world/beach:vb \
    --level $D/world/mainla:vm --level $D/world/mall:vl \
    --models $D/models --out $D/revcs
```

- **Duplicates across levels.** Levels are taken in priority order. A building
  is dropped when an earlier level already has one at the same position whose
  DFF is byte-identical once texture names are masked; texture names carry the
  level prefix and that level's own resource id.
- **Results:**
  - 1,492 MAINLA copies of BEACH buildings dropped, plus 27 repeats inside
    BEACH;
  - 35 buildings that share an origin with a different building are kept
    (BEACH sea-floor pieces, for example);
  - the world comes to 5,388 buildings and 557 sector TXDs.
- **Archive.** `models/gta3.img` + `.dir` (IMG v1) holds 7,420 files: 6,040 DFF
  and 1,380 TXD, world and shared models together, 642 MB. Every entry is in
  range with a unique name and starts with the right RW chunk, and a sample of
  300 entries parses in librw.
- **Definitions.** World ids are renumbered compactly from 7941
  (`--first-id`). `DATA/MAPS/VCS/vcsworld.ide/.ipl` are written, and
  `DATA/gta_vcs.dat` is a stub that lists only the world. Ped, vehicle and
  object definitions, handling and the rest come with the game-tree fork.

## Textures (`tools/vcs/vcstex.cpp`)

The 3DS build stores every texture as ETC1 (ETC1A4 when it has alpha).
Without help, the first boot converts each TXD in `gta3.img` on the console
(`CreateTxdImageForVideoCard`, at the lowest ETC1 quality) and writes
`models/txd.img`. `vcstex` does that on the Mac instead:

```sh
vcstex <out>/models [--quality low|medium|high] [--keep-txds] [--jobs N]
```

- It writes `models/txd.img` + `txd.dir` in librw's `PLATFORM_3DS` texture
  layout, mirroring `texCompress` and `etc1_common` in
  `common/librw/src/3ds/3dsraster.cpp` and `tex/compress.cpp` (8x8 tiles,
  bottom row first, alpha block ahead of the colour block). It also writes
  `DATA/CAPS.DAT` (version 0, platform 13), so the game mounts `txd.img`
  instead of rebuilding it.
- TXDs that are already `PLATFORM_3DS`, such as the LCS ones taken from a
  console-built `txd.img`, are copied unchanged.
- Unless you pass `--keep-txds`, `gta3.img` is rewritten without the
  converted TXDs. The game reads `txd.img` first, so they would never be used.
  `generic.txd` stays, as the console conversion skips it.
- `pack_vcs.py --vcstex PATH [--etc-quality ...]` runs it as the last
  packing step.
- **Keeping txd.img stable.** Copying over FTP to the 3DS runs at about
  0.5–1 MB/s, so a 76 MB `txd.img` takes minutes.
  - `vcstex --extra REGEX` (`pack_vcs.py --volatile REGEX`, default
    `^radar\d\d$`) puts texture sets that still change between test builds
    in `models/txdx.img`.
  - reVCS mounts `txdx.img` after `txd.img`, so its entries win.
  - The output is deterministic, so `txd.img` stays byte-identical until a
    settled texture changes. Widen `--volatile` while working on peds or
    vehicles.
- **Copy list.** `pack_vcs.py --compare OLD_FOLDER` writes
  `changed_files.txt`, the files that are new or changed (by SHA-256)
  compared with the previous SD folder.

**Results (VCS world and shared models):**
- 1,380 TXDs (15,703 textures) go from 530 MB to a 78.8 MB `txd.img`, at
  medium quality (colour PSNR 36.4 dB), in about 40 s on 10 cores. High
  quality is about 25x slower.
- `gta3.img` drops to 151 MB (models and collision only), and the VCS part of
  the SD folder to 233 MB.
- Textures decoded back from `txd.img` match the source by eye, including
  alpha cut-outs.

## Map and lighting (Phase 2, stage 1)

- **Radar and touch map.** VCS's 64 `RADARnn.txd` tiles (from `vcsdump img`)
  use the engine's own grid: -2000..2000 on both axes, 8x8 tiles of 500 units,
  `radar00` at the north-west corner. This was checked by overlaying the
  converted buildings on the tile mosaic. `pack_vcs.py --radar DIR` packs
  them ahead of LCS's tiles. The touch map draws the same tiles, and its pan
  limits are now -2000..2000.
- **Pause-menu map.** `--radar` also renders `DATA/menu_map.png` (320x220)
  from the tiles. The window is centred on (-450, -110) at 0.061 px per
  unit (`MENU_MAP_*` in the packer, `VCS_MENU_MAP_*` in
  `vcs/src/core/Radar.h`). reVCS loads it from the SD card instead of the
  built-in LCS image, so no game data is compiled in.
- **Timecycle.** `vcsdump timecyc` prints VCS's `CTimeCycle` (game.dat) as
  192 rows of 52 columns in the reLCS `TIMECYC.DAT` layout.
  `pack_vcs.py --timecyc FILE` (with `--lcs`) takes the columns VCS lacks
  (bottom clouds, blur, water) from LCS, and also keeps LCS's 3DS-tuned
  far clip and fog start, because VCS's PS2 far clip is about 2,000 units.
- **Not done yet:** far buildings. VCS has about 1,130 unique LOD and 84
  super-LOD buildings per level pair, but each sector lists which of them
  to draw (206,000 references in BEACH). The engine's name-paired LOD scheme
  needs an approximation of that.

## Props and paths (Phase 2, stage 1)
- **Where props live.** `vcsdump ipl` prints the building, treadable and
  dummy pools in that order. The building and treadable rows (6,858) have
  no streamed model: they are the world-sector geometry that `vcsworld`
  exports. The dummy pool (3,407 rows) holds the street props (palms,
  lamps, hydrants, benches, traffic lights), 63 models in all, every one
  streamed from `GTA3PS2.IMG` (`vcsdump streaminfo` lists stream sizes).
- **Prop collision** is not in the area collision files: each model info in
  `game.dat` points at its own. `vcsdump objcol` writes those 63 as
  `objcol.col` (COL1), packed as `vcsprops.col`.
- **Packing.** `pack_vcs.py --props DUMPDIR --prop-models DIR` reads
  `ide.txt`, `ipl.txt` and `objcol.col`, renumbers the props after the
  collision layer, writes `DATA/MAPS/VCS/vcsprops.ide/.ipl` and packs only
  the props' DFF/TXD files, so LCS peds and cars still stand in. 29 rows of
  LCS's `generic.ide` share prop names (Streetlamp1, wastebin...). They are
  dropped, so the VCS models win. LCS's `OBJECT.DAT` entries still apply,
  which makes lamps and bins knock-over objects. Prop TXDs go to `txdx.img`.
- **Paths.** `vcsdump pathgraph` writes `paths.bin`, the compiled VCS graph:
  3,079 car and 5,308 ped nodes, 17,652 connections and 3,177 car links.
  `pack_vcs.py --paths` copies it to `DATA/PATHS.BIN`. In reVCS,
  `CPathFind::LoadPathFindData` loads it instead of building paths from IDE
  sections. Details:
  - Node x/y are in 1/8 units and z is in whole units.
  - Flag 0x10 marks water (boat) nodes.
  - The connection words already match the engine: 14-bit index, plus 0x4000
    for traffic lights and 0x8000 for crosses-road.
  - VCS car links are 4 bytes: a 14-bit node index (bits 14 and 15 are
    flags, probably traffic-light related), then lane counts (left in bits
    0-2, right in bits 3-5). The
    loader places each one halfway along its connection, pointing toward
    the lower-numbered node, which is the engine's convention (`CCarCtrl`
    moves a car from node a to node b along `(a >= b ? 1 : -1) * dir`). In VCS data a
    link's node is always the lower one. The first build pointed links the
    other way: traffic only survived behind the camera and cars spun out.

  Checked on the host: the graph is symmetric, its stored distances match
  the node spacing, and drawn over the radar mosaic every road lines up.
  Traffic direction on one-way roads is not verified yet (stage 3).
- **Pools:** NUMBUILDINGS 16,000, NUMDUMMIES 4,500, NUMPTRNODES 120,000.
- **Radar arrow.** LCS's `radar_centre` is plain white, which disappears on
  the white roads of the VCS tiles, so reVCS draws a black copy under it on
  the lower screen.

## Next steps (Phase 1: free roam in the VCS map)
1. **World converter**: Phase 1 is done, and duplicates across levels are
   removed when packing. Textures are prebuilt as ETC1 by `vcstex`. Still to
   do: link LODs and add the lights pass.
2. **Collision**: convert the Leeds `col` chunks to COL1.
3. **Paths**: done. The compiled VCS graph is loaded as is (see *Props and
   paths*).
4. **Pack the output**: `pack_vcs.py` writes the archive and the world
   definitions. Still to do: a `convert-vcs.sh` that runs every step from the
   ISO, hooked into `setup-game.sh revcs`, plus the full `gta_vcs.dat`.
5. **Fork the game tree**: done. `vcs/` was copied from `stories/` and builds
   as `revcs` (see `vcs/README.md`). It has its own identity, the VC world
   grid, touch-map bounds and VCS-sized pools, and it is registered in
   `build.sh`, `install-3dsx.sh`, `verify-layout.sh` and the CI matrix.
   `pack_vcs.py` numbers world buildings from 7941 (`--first-id`).
6. **Boot to free roam**: the first hardware test build. See *Bootstrap*
   below. Still to do from the original list:
   - `gta_vcs.dat` with the VCS IDEs (peds, cars, objects from `vcsdump ide`)
     next to the world;
   - the data files the engine needs at start-up: handling, weapons, peds,
     ped stats, surface, timecycle, particles, text (GXT) and animations
     (PED.IFP);
   - collision;
   - replace the ped and vehicle index tables (`ModelIndices.h`);
   - a scripts-off start that spawns the player.

## Bootstrap (first boot into the VCS map)

The first test build pairs the VCS world with a converted LCS data folder
(the user's `/3ds/relcs`), which stands in for the support data that is not
converted from VCS yet.

- **From VCS:**
  - the world (5,388 buildings and their sector TXDs, plus a bounds-only COL
    per building);
  - the world collision: the 16 Leeds collision areas converted to COL1 by
    `vcsdump col`, and a collision-only layer from `vcsdump colinst`. That
    layer places 5,515 building/treadable entities of 3,707 models, numbered
    from 13400, with draw distance 1, which the engine hides while keeping
    their collision;
  - the loading screens (`SPLASH/LOADSCn.XTX` converted by `vcsconv` to
    `TXD/LOADSCn.TXD`).
- **From LCS** (`pack_vcs.py --lcs`): `DEFAULT.IDE` and `generic.ide`, every
  non-map model in its `gta3.img` (players, peds, vehicles, weapons, props;
  their textures come from the folder's console-built `txd.img` when present),
  the support files in `DATA` (handling, timecycle, particles, weapons, peds,
  surface, water, paths, zones), `anim`, `TEXT`, `neo`, the font, HUD and
  frontend TXDs, the generic models and collision, and the sound effects. The
  3,639 LCS map entries are left out.
- **`gta_vcs.dat`** keeps LCS's support lines and replaces its map IDE/IPL lines
  with the VCS world and collision ones.
- **Free roam.** With no `DATA/main.scm`, the reVCS build runs without scripts:
  `CTheScripts::Init` leaves the script space empty and `StartTestScript`
  calls `StartRevcsFreeRoam()`. That function creates the player at Ocean
  Beach (250, -1250), streams the scene and collision there, sets the ground
  height and fades in. The install check does not require `main.scm` for
  reVCS.
- **Pools** were raised to fit: 17,500 model infos, 10,500 simple models,
  32 collision stores.

```sh
D=~/.cache/regta-vcs-converter/data
python3 -I tools/vcs/pack_vcs.py --level $D/world/beach:vb \
    --level $D/world/mainla:vm --level $D/world/mall:vl \
    --col-dir $D/col --col-defs $D/vcscol.idepl --splash $D/splash \
    --radar $D/models --timecyc $D/dump/timecyc.txt \
    --props $D/dump --prop-models $D/models --paths $D/dump/paths.bin \
    --lcs ~/Downloads/relcs --vcstex ~/.cache/regta-vcs-converter/bin/vcstex \
    --out $D/revcs-boot --compare <previous SD folder>
```

The result is copied to `sdmc:/3ds/revcs/`. With `--vcstex` it ships a ready
`txd.img`, so the first boot does not convert textures. You start as the LCS
player model, among LCS peds and vehicles, in VCS's Vice City.

The packer checks every archive source before it writes. A partial copy of
the LCS `gta3.img` (an interrupted FTP transfer, for example) stops it with
the file name, rather than producing empty entries that would crash the game.
