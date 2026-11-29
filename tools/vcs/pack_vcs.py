#!/usr/bin/env python3
"""Pack converted Vice City Stories data into the layout the reVCS port reads.

Inputs are the outputs of the VCS converters (never committed):
  * world levels from vcsworld.wasm `convert` (<prefix>_NNNN.dff,
    <prefix>_sNNN.txd, <prefix>.ide, <prefix>.ipl), given in priority order
    as DIR:PREFIX;
  * shared models from vcsdump.wasm `img` (GTA3PS2.IMG -> *.dff / *.txd).

BEACH and MAINLA both carry the buildings along their common strip.  A
building is dropped when an earlier level already has one at the same
position whose DFF is byte-identical apart from its texture names (which
carry the level prefix and per-level resource ids).

Output (under --out):
  models/gta3.img, models/gta3.dir   IMG v1 (2048-byte sectors, 32-byte dir
                                     entries, names <= 20 chars + extension)
  DATA/MAPS/VCS/vcsworld.ide/.ipl    combined world definitions/placements
  DATA/gta_vcs.dat                   level file listing the above (stub)
  pack_report.txt                    what was kept, dropped and skipped

Standard library only.  Run with `python3 -I`.
"""
import argparse
import hashlib
import os
import re
import struct
import sys

SECTOR = 2048
MAX_BASENAME = 20


def read_lines(path):
    with open(path, encoding="ascii", errors="replace") as f:
        return [l.rstrip("\n") for l in f]


def parse_section(lines, section):
    """Rows of an IDE/IPL section as lists of stripped fields."""
    rows, inside = [], False
    for line in lines:
        s = line.strip()
        if not s or s.startswith("#"):
            continue
        if not inside:
            inside = s == section
            continue
        if s == "end":
            break
        rows.append([x.strip() for x in s.split(",")])
    return rows


def content_key(path, prefix):
    data = open(path, "rb").read()
    # Texture names embed the level prefix and that level's resource id
    # (vb_t1234), and each level numbers its resources separately, so mask
    # the whole name: two copies match when their geometry, UVs, colours and
    # material layout are identical.
    data = re.sub(re.escape(prefix.encode()) + rb"_t[0-9A-F]{4}", b"##_t####", data)
    return hashlib.sha1(data).hexdigest()


def load_level(directory, prefix):
    ide = {r[1]: r for r in parse_section(read_lines(os.path.join(directory, prefix + ".ide")), "objs")}
    ipl = parse_section(read_lines(os.path.join(directory, prefix + ".ipl")), "inst")
    return ide, ipl


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--level", action="append", required=True, metavar="DIR:PREFIX",
                    help="converted world level, in priority order (repeatable)")
    ap.add_argument("--models", required=True, help="directory with converted GTA3PS2.IMG files")
    ap.add_argument("--out", required=True, help="output directory")
    ap.add_argument("--first-id", type=int, default=7941,
                    help="first model id for world buildings (after VCS's own 0..7940)")
    args = ap.parse_args()

    report = []
    kept_ide, kept_ipl, files = [], [], []	# files: (archive name, source path)
    seen_pos = {}	# rounded position -> list of content keys
    used_txds = set()
    dropped = 0
    clashes = []

    for spec in args.level:
        directory, prefix = spec.rsplit(":", 1)
        ide, ipl = load_level(directory, prefix)
        level_kept = level_dropped = 0
        for row in ipl:
            name = row[1]
            pos = tuple(round(float(v), 2) for v in row[3:6])
            dff = os.path.join(directory, name + ".dff")
            key = content_key(dff, prefix)
            if key in seen_pos.get(pos, []):
                level_dropped += 1
                continue
            if pos in seen_pos:
                clashes.append(f"{name} at {pos} differs from an earlier copy (kept both)")
            seen_pos.setdefault(pos, []).append(key)
            obj = ide[name]
            kept_ide.append(obj)
            kept_ipl.append(row)
            files.append((name + ".dff", dff))
            used_txds.add((obj[2], directory))
            level_kept += 1
        dropped += level_dropped
        report.append(f"level {prefix}: kept {level_kept}, dropped {level_dropped} duplicates")

    for txd, directory in sorted(used_txds):
        files.append((txd + ".txd", os.path.join(directory, txd + ".txd")))

    # shared models; world names take priority on a (case-insensitive) clash
    taken = {n.lower() for n, _ in files}
    skipped = []
    for entry in sorted(os.listdir(args.models)):
        base, ext = os.path.splitext(entry)
        if ext.lower() not in (".dff", ".txd"):
            continue
        if entry.lower() in taken:
            skipped.append(f"{entry} (name clash)")
            continue
        taken.add(entry.lower())
        files.append((entry, os.path.join(args.models, entry)))

    too_long = [n for n, _ in files if len(os.path.splitext(n)[0]) > MAX_BASENAME]
    if too_long:
        sys.exit("names too long for IMG v1: " + ", ".join(too_long[:10]))

    models_out = os.path.join(args.out, "models")
    maps_out = os.path.join(args.out, "DATA", "MAPS", "VCS")
    os.makedirs(models_out, exist_ok=True)
    os.makedirs(maps_out, exist_ok=True)

    img_path = os.path.join(models_out, "gta3.img")
    dir_entries = []
    offset = 0
    with open(img_path, "wb") as img:
        for name, src in files:
            data = open(src, "rb").read()
            sectors = (len(data) + SECTOR - 1) // SECTOR
            img.write(data)
            img.write(b"\0" * (sectors * SECTOR - len(data)))
            dir_entries.append(struct.pack("<II24s", offset, sectors, name.encode("ascii")))
            offset += sectors
    with open(os.path.join(models_out, "gta3.dir"), "wb") as d:
        d.write(b"".join(dir_entries))

    # Renumber the kept buildings compactly from --first-id so the model table
    # stays small (the converter numbers each level from its own base).
    new_id = {}
    for r in sorted(kept_ide, key=lambda r: int(r[0])):
        new_id[r[0]] = str(args.first_id + len(new_id))
    with open(os.path.join(maps_out, "vcsworld.ide"), "w") as f:
        f.write("# Vice City Stories world buildings (vcsworld, pack_vcs.py)\nobjs\n")
        for r in sorted(kept_ide, key=lambda r: int(r[0])):
            f.write(", ".join([new_id[r[0]]] + r[1:]) + "\n")
        f.write("end\n")
    with open(os.path.join(maps_out, "vcsworld.ipl"), "w") as f:
        f.write("# Vice City Stories world placements (vcsworld, pack_vcs.py)\ninst\n")
        for r in kept_ipl:
            f.write(", ".join([new_id[r[0]]] + r[1:]) + "\n")
        f.write("end\n")
    report.append(f"world model ids {args.first_id}..{args.first_id + len(new_id) - 1}")
    with open(os.path.join(args.out, "DATA", "gta_vcs.dat"), "w") as f:
        f.write("# reVCS level file (stub: world buildings only)\n")
        f.write("IDE DATA\\MAPS\\VCS\\VCSWORLD.IDE\n")
        f.write("IPL DATA\\MAPS\\VCS\\VCSWORLD.IPL\n")

    n_dff = sum(1 for n, _ in files if n.lower().endswith(".dff"))
    n_txd = len(files) - n_dff
    report.append(f"dropped {dropped} duplicate buildings in total")
    report.append(f"world: {len(kept_ipl)} buildings, {len(used_txds)} sector TXDs")
    report.append(f"archive: {len(files)} files ({n_dff} dff, {n_txd} txd), {offset} sectors "
                  f"({offset * SECTOR / 1048576:.1f} MB)")
    report.append(f"same position but different content: {len(clashes)}")
    report += clashes
    report += [f"skipped {s}" for s in skipped]
    with open(os.path.join(args.out, "pack_report.txt"), "w") as f:
        f.write("\n".join(report) + "\n")
    print("\n".join(report[:7]))


if __name__ == "__main__":
    main()
