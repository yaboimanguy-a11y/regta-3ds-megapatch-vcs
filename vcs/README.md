# reVCS: Grand Theft Auto: Vice City Stories (work in progress)

This tree started as a copy of `stories/` (reLCS), because Vice City Stories
runs on the same Rockstar Leeds engine. It is **not playable yet**. Status,
data conversion and next steps are in [../docs/vcs-port.md](../docs/vcs-port.md).

| | |
| --- | --- |
| Build | `./scripts/build.sh revcs` (output `vcs/build/revcs.3dsx`) |
| SD data | `sdmc:/3ds/revcs/` (`DATA/gta_vcs.dat`, `models/gta3.img/.dir`, ...) |
| Settings / ini | `gta_vcs.set`, `reVCS.ini` |
| Saves | magic `VCS1`; LCS saves are rejected |
| Defines | `REVCS_3DS_BUILD`, plus `RESTORIES_3DS_BUILD` for the shared Leeds code paths |

Changed from the LCS tree so far:
- identity (above);
- Vice City world sectors (80x80 of 50 units, x -2400..1600);
- touch-map bounds;
- model, simple-model, ped, vehicle, weapon, TXD and building pools sized
  for VCS models (ids 0..7940) plus about 5,400 converted world buildings
  (ids 7941 and up).

Still LCS: game logic, levels and zones, model-index tables, scripts,
audio and the LCS-specific render and mission hooks.

Game data comes from your own US PS2 disc, run through the converters in
`tools/vcs`. Never commit game data or converted files.
