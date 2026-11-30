#!/usr/bin/env python3
"""Assemble the reVCS SD folder (sdmc:/3ds/revcs) from converted VCS data.

Inputs (all produced locally, never committed):
  --level DIR:PREFIX   world level from vcsworld.wasm `convert`
                       (<prefix>_NNNN.dff, <prefix>_sNNN.txd, <prefix>.ide/.ipl,
                       <prefix>_bounds.col), repeatable, in priority order
  --col-dir DIR        VCS collision areas (*.col) from vcsdump.wasm `col`
  --col-defs FILE      collision-only IDE+IPL from vcsdump.wasm `colinst`
  --models DIR         optional: VCS shared models (vcsdump.wasm `img`)
  --props DUMPDIR      VCS placed props (lamps, palms, benches...): the
                       dummy-pool rows of `vcsdump ipl` (ipl.txt), their IDE
                       entries from `vcsdump ide` (ide.txt) and their
                       collision from `vcsdump objcol` (objcol.col).  Needs
                       --prop-models, the `vcsdump img` output; only the
                       props' own models and TXDs are packed, so the LCS
                       peds and cars still stand in.
  --splash DIR         VCS loading screens, SPLASH/LOADSCn.XTX converted with
                       vcsconv.wasm to LOADSCn.TXD (copied to TXD/)
  --lcs DIR            optional bootstrap: a converted LCS data folder
                       (/3ds/relcs).  Its engine-support files (DATA, anim,
                       TEXT, neo, fonts/frontend TXDs, generic models, sound
                       effects) and its non-map models stand in for the VCS
                       ones that are not converted yet; its map is left out.
                       When the folder has the console-built models/txd.img,
                       the LCS textures are taken from it (already in 3DS
                       format) instead of from its gta3.img.
  --paths FILE         the VCS road/ped path graph from `vcsdump pathgraph`
                       (paths.bin), copied to DATA/PATHS.BIN, which reVCS
                       loads instead of building paths from the IDE files
  --timecyc FILE       VCS timecycle (vcsdump timecyc); written as
                       DATA/TIMECYC.DAT, with the columns VCS lacks (bottom
                       clouds, blur, water) and the 3DS-tuned far clip and
                       fog start taken from the LCS file
  --radar DIR          the 64 VCS RADARnn.txd tiles; replace LCS's radar
                       tiles (in-game radar and touch map) and give the
                       pause-menu map image (DATA/menu_map.png)
  --volatile REGEX     TXD names (without .txd) that vcstex puts in
                       models/txdx.img instead of txd.img: texture sets that
                       still change between test builds, so the 76 MB
                       txd.img stays the same (default: the radar tiles)
  --compare DIR        the previous SD folder: list in changed_files.txt
                       what differs, i.e. what to copy to the 3DS
  --vcstex PATH        optional: run the vcstex host tool on the result, so
                       the SD folder ships a ready txd.img (ETC1) and its
                       gta3.img carries no PC-format textures.

BEACH and MAINLA both carry the buildings along their common strip.  A
building is dropped when an earlier level already has one at the same
position whose DFF is byte-identical apart from its texture names (which
carry the level prefix and per-level resource ids).  World buildings are
renumbered from --first-id.

Output (--out): models/gta3.img + .dir (IMG v1), DATA/MAPS/VCS/*.ide/.ipl,
DATA/gta_vcs.dat and, with --lcs, the copied support files; plus
pack_report.txt.  Standard library only; run with `python3 -I`.
"""
import argparse
import hashlib
import os
import re
import shutil
import struct
import subprocess
import sys

SECTOR = 2048
LOD_COL = re.compile(r"^(lod|islandlod)|_far\d*$", re.I)
MAX_BASENAME = 20


def read_lines(path):
    with open(path, encoding="latin-1") as f:
        return [l.rstrip("\r\n") for l in f]


def ide_sections(lines):
    """{section: [fields...]} for an IDE/IPL file (comments stripped)."""
    out, sec = {}, None
    for line in lines:
        s = line.split("#", 1)[0].strip()
        if not s:
            continue
        if "," not in s:
            sec = None if s.lower() == "end" else s.lower()
            continue
        if sec:
            out.setdefault(sec, []).append([x.strip() for x in s.split(",")])
    return out


def content_key(path, prefix):
    data = open(path, "rb").read()
    data = re.sub(re.escape(prefix.encode()) + rb"_t[0-9A-F]{4}", b"##_t####", data)
    return hashlib.sha1(data).hexdigest()


def read_img(dir_path):
    """[(name, offset_sectors, size_sectors)] of an IMG v1 directory."""
    raw = open(dir_path, "rb").read()
    out = []
    for i in range(0, len(raw) - 31, 32):
        off, size, name = struct.unpack("<II24s", raw[i:i + 32])
        out.append((name.split(b"\0")[0].decode("latin-1"), off, size))
    return out


# Pause-menu map window; keep in step with VCS_MENU_MAP_* in vcs/src/core/Radar.h.
MENU_MAP_CX, MENU_MAP_CY, MENU_MAP_SCALE = -450.0, -110.0, 0.061
MENU_MAP_W, MENU_MAP_H = 320, 220


def radar_tile_pixels(path):
    """RGBA rows of a 128x128 D3D8 C8888 radar tile (first texture of the TXD)."""
    b = open(path, "rb").read()
    s = 28 + 24
    platform, = struct.unpack_from("<I", b, s)
    w, h = struct.unpack_from("<HH", b, s + 80)
    fmt, = struct.unpack_from("<I", b, s + 72)
    if platform != 8 or (fmt & 0xF00) not in (0x500, 0x600) or b[s + 87] != 0 or (w, h) != (128, 128):
        sys.exit(f"{path}: expected a 128x128 32-bit D3D8 radar tile")
    px = b[s + 92:s + 92 + w * h * 4]
    return [bytes((px[i + 2], px[i + 1], px[i], 255)) for i in range(0, len(px), 4)]


def write_png(path, w, h, rgba_rows):
    import zlib
    raw = b"".join(b"\0" + row for row in rgba_rows)
    def chunk(tag, data):
        c = struct.pack(">I", len(data)) + tag + data
        return c + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")
    os.makedirs(os.path.dirname(path), exist_ok=True)
    open(path, "wb").write(png)


def write_menu_map(radar_dir, out_path):
    """Render the pause-menu map from the radar tiles (radar00 is the north-west
    tile at (-2000, 2000); 500 world units per 128-pixel tile)."""
    tiles = {}
    names = {f.lower(): f for f in os.listdir(radar_dir)}
    def sample(x, y):
        tx, ty = int((x + 2000) // 500), int((2000 - y) // 500)
        if not (0 <= tx < 8 and 0 <= ty < 8):
            return None
        i = ty * 8 + tx
        if i not in tiles:
            tiles[i] = radar_tile_pixels(os.path.join(radar_dir, names["radar%02d.txd" % i]))
        px = min(127, int((x + 2000 - tx * 500) * 128 / 500))
        py = min(127, int((2000 - y - ty * 500) * 128 / 500))
        return tiles[i][py * 128 + px]
    water = sample(-1990.0, 1990.0)
    rows = []
    for sy in range(MENU_MAP_H):
        row = []
        for sx in range(MENU_MAP_W):
            x = MENU_MAP_CX + (sx + 0.5 - MENU_MAP_W / 2) / MENU_MAP_SCALE
            y = MENU_MAP_CY - (sy + 0.5 - MENU_MAP_H / 2) / MENU_MAP_SCALE
            row.append(sample(x, y) or water)
        rows.append(b"".join(row))
    write_png(out_path, MENU_MAP_W, MENU_MAP_H, rows)


TIMECYC_KEEP_LCS = (33, 34)	# far clip, fog start: keep the 3DS-tuned LCS values


def timecyc_rows(path):
    rows = []
    for line in open(path, errors="replace"):
        s = line.strip()
        if not s or s.startswith("/"):
            continue
        rows.append(s.split())
    return rows


def merge_timecyc(vcs_path, lcs_path, out_path):
    """VCS timecycle rows in the reLCS layout; -1 columns and TIMECYC_KEEP_LCS
    come from the matching LCS row."""
    vcs, lcs = timecyc_rows(vcs_path), timecyc_rows(lcs_path)
    if len(vcs) != 192 or len(lcs) != 192 or any(len(r) != 52 for r in vcs + lcs):
        sys.exit("timecycle: expected 192 rows of 52 columns in both files")
    out = ["// Vice City Stories timecycle (pack_vcs.py: VCS values, LCS for missing columns)"]
    for i, (v, l) in enumerate(zip(vcs, lcs)):
        if i % 24 == 0:
            out.append(f"// weather {i // 24}")
        row = [l[c] if (v[c] in ("-1", "-1.0") or c in TIMECYC_KEEP_LCS) else v[c] for c in range(52)]
        out.append(" ".join(row))
    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    with open(out_path, "w") as f:
        f.write("\n".join(out) + "\n")
    return len(vcs)


def file_digest(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def compare_folders(old, new):
    """Files to copy to the SD card: 'changed'/'new' paths, plus 'removed'."""
    ignore = ("pack_report.txt", "changed_files.txt")
    def listing(root):
        out = {}
        for d, _dirs, files in os.walk(root):
            for f in files:
                if junk(f) or f in ignore:
                    continue
                p = os.path.join(d, f)
                out[os.path.relpath(p, root)] = p
        return out
    a, b = listing(old), listing(new)
    lines = []
    for rel in sorted(b):
        if rel not in a:
            lines.append(f"new      {rel}  ({os.path.getsize(b[rel]):,} bytes)")
        elif os.path.getsize(a[rel]) != os.path.getsize(b[rel]) or file_digest(a[rel]) != file_digest(b[rel]):
            lines.append(f"changed  {rel}  ({os.path.getsize(b[rel]):,} bytes)")
    lines += [f"removed  {rel}" for rel in sorted(set(a) - set(b))]
    return lines


def col_records(path):
    """[(lower-case model name, raw COL record bytes)] of a COL1 file."""
    data, out, i = open(path, "rb").read(), [], 0
    while i + 8 <= len(data) and data[i:i + 4] in (b"COLL", b"COL2", b"COL3"):
        size = struct.unpack_from("<I", data, i + 4)[0]
        name = data[i + 8:i + 30].split(b"\0")[0].decode("latin-1").lower()
        out.append((name, data[i:i + 8 + size]))
        i += 8 + size
    return out


def find_ci(root, rel):
    """Case-insensitive path lookup under root (the 3DS SD card ignores case)."""
    path = root
    for part in rel.replace("\\", "/").split("/"):
        names = {n.lower(): n for n in os.listdir(path)} if os.path.isdir(path) else {}
        if part.lower() not in names:
            return None
        path = os.path.join(path, names[part.lower()])
    return path


def check_level(out, dat_lines, archive_cols):
    """Load-time invariants the engine does not check (each broke a 3DS boot):
    one definition per model name, 2dfx rows on defined models, and
    collision for every placed model. Exits on a violation."""
    defs, fx, placed, cols, errors = {}, [], set(), set(), []
    for line in dat_lines:
        word, _, rest = line.partition(" ")
        rest = rest.strip()
        if word.upper() == "COLFILE":
            p = find_ci(out, rest.split(None, 1)[1])
            if p:
                cols |= {n for n, _ in col_records(p)}
            continue
        if word.upper() not in ("IDE", "IPL"):
            continue
        p = find_ci(out, rest)
        if p is None:
            errors.append(f"{line}: file missing")
            continue
        sec = None
        for l in read_lines(p):
            f = [x.strip() for x in l.split("#", 1)[0].split(",")]
            if len(f) == 1:
                if f[0]:
                    sec = None if f[0].lower() == "end" else f[0].lower()
                continue
            if word.upper() == "IDE" and sec in ("objs", "tobj", "peds", "cars", "weap", "hier"):
                name = f[1].lower()
                if name in defs and defs[name] != f[0]:
                    errors.append(f"model {f[1]} defined twice (ids {defs[name]} and {f[0]})")
                defs[name] = f[0]
            elif word.upper() == "IDE" and sec == "2dfx":
                fx.append(f[0])
            elif word.upper() == "IPL" and sec == "inst":
                placed.add(f[1].lower())
    for src in archive_cols:
        path = src if isinstance(src, str) else None
        if path:
            cols |= {n for n, _ in col_records(path)}
        else:
            with open(src[0], "rb") as fh:
                fh.seek(src[1] * SECTOR)
                tmp = fh.read(src[2] * SECTOR)
            i = 0
            while i + 8 <= len(tmp) and tmp[i:i + 4] in (b"COLL", b"COL2", b"COL3"):
                cols.add(tmp[i + 8:i + 30].split(b"\0")[0].decode("latin-1").lower())
                i += 8 + struct.unpack_from("<I", tmp, i + 4)[0]
    ids = set(defs.values())
    bad_fx = sorted({i for i in fx if i not in ids}, key=int)
    if bad_fx:
        errors.append(f"2dfx rows for undefined ids: {', '.join(bad_fx[:20])}")
    no_col = sorted(n for n in placed if n not in cols)
    if no_col:
        errors.append(f"{len(no_col)} placed models without collision: {', '.join(no_col[:20])}")
    if errors:
        sys.exit("level check failed:\n  " + "\n  ".join(errors))
    return [f"level check: {len(defs)} models, {len(placed)} placed, {len(fx)} 2dfx rows, all consistent"]


def write_renamed_splash(src, dst, name):
    """Copy a one-texture TXD, renaming its texture (LoadSplash looks it up by name)."""
    data = bytearray(open(src, "rb").read())
    count, = struct.unpack_from("<H", data, 24)
    if struct.unpack_from("<I", data, 0)[0] != 0x16 or count != 1 or struct.unpack_from("<I", data, 28)[0] != 0x15:
        sys.exit(f"{src}: expected a one-texture TXD")
    name_off = 28 + 12 + 12 + 8	# TEXTURENATIVE, STRUCT, platform, filter flags
    data[name_off:name_off + 32] = name.encode("latin-1").ljust(32, b"\0")
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    open(dst, "wb").write(data)


def copy_file(src, dst):
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    shutil.copyfile(src, dst)


def junk(name):
    return name.startswith("._") or name == ".DS_Store" or name.endswith(".menu3ds-v1")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--level", action="append", required=True, metavar="DIR:PREFIX")
    ap.add_argument("--col-dir")
    ap.add_argument("--col-defs")
    ap.add_argument("--models")
    ap.add_argument("--props", help="vcsdump output folder with ide.txt, ipl.txt, objcol.col")
    ap.add_argument("--paths", help="vcsdump pathgraph output (paths.bin), copied to DATA/PATHS.BIN")
    ap.add_argument("--prop-models", help="vcsdump img output (the props' DFF/TXD files)")
    ap.add_argument("--lcs")
    ap.add_argument("--splash", help="VCS loading screens converted to LOADSC*.TXD (copied to TXD/)")
    ap.add_argument("--out", required=True)
    ap.add_argument("--first-id", type=int, default=7941)
    ap.add_argument("--timecyc", help="vcsdump timecyc output; merged with the LCS TIMECYC.DAT (needs --lcs)")
    ap.add_argument("--radar", help="directory with the VCS RADARnn.txd tiles (vcsdump img output)")
    ap.add_argument("--vcstex")
    ap.add_argument("--etc-quality", default="medium", choices=("low", "medium", "high"))
    ap.add_argument("--volatile", default=r"^radar\d\d$",
                    help="regex of TXD names that go to txdx.img (texture sets still changing)")
    ap.add_argument("--compare", help="previous SD folder; writes changed_files.txt")
    args = ap.parse_args()

    report = []
    import tempfile
    build_tmp = tempfile.mkdtemp(prefix="pack_vcs_")
    img_files = []		# (archive name, source path) or (archive name, (img path, off, size))
    taken = set()

    def add_img(name, src):
        if name.lower() in taken:
            report.append(f"skipped {name} (name clash)")
            return
        if len(os.path.splitext(name)[0]) > MAX_BASENAME:
            sys.exit(f"name too long for IMG v1: {name}")
        taken.add(name.lower())
        img_files.append((name, src))

    # ---- VCS world, deduplicated across levels ----
    kept_ide, kept_ipl, used_txds, seen_pos = [], [], set(), {}
    kept_ide_by_name = {}
    dropped, clashes = 0, []
    for spec in args.level:
        directory, prefix = spec.rsplit(":", 1)
        ide = {r[1]: r for r in ide_sections(read_lines(os.path.join(directory, prefix + ".ide")))["objs"]}
        ipl = ide_sections(read_lines(os.path.join(directory, prefix + ".ipl")))["inst"]
        kept = level_dropped = 0
        for row in ipl:
            name = row[1]
            pos = tuple(round(float(v), 2) for v in row[3:6])
            key = content_key(os.path.join(directory, name + ".dff"), prefix)
            if key in seen_pos.get(pos, []):
                level_dropped += 1
                continue
            if pos in seen_pos:
                clashes.append(f"{name} at {pos} differs from an earlier copy (kept both)")
            seen_pos.setdefault(pos, []).append(key)
            kept_ide.append(ide[name])
            kept_ide_by_name[name] = ide[name]
            kept_ipl.append(row)
            add_img(name + ".dff", os.path.join(directory, name + ".dff"))
            used_txds.add((ide[name][2], directory))
            kept += 1
        bounds = os.path.join(directory, prefix + "_bounds.col")
        if os.path.exists(bounds):
            add_img(prefix + "_bounds.col", bounds)
        dropped += level_dropped
        report.append(f"level {prefix}: kept {kept}, dropped {level_dropped} duplicates")
    for txd, directory in sorted(used_txds):
        add_img(txd + ".txd", os.path.join(directory, txd + ".txd"))
    # Guard: every material texture of a kept building must be in its sector TXD
    # (vcsworld drops textures it cannot convert; the engine would then draw
    # the bare vertex colour).
    tex_re = re.compile(rb"v[a-z]_t[0-9A-F]{4}")
    txd_tex, tex_total, tex_missing = {}, 0, 0
    for row in kept_ipl:
        name = row[1]
        directory = next(d for t, d in used_txds if t == kept_ide_by_name[name][2])
        txd = kept_ide_by_name[name][2]
        if txd not in txd_tex:
            with open(os.path.join(directory, txd + ".txd"), "rb") as f:
                txd_tex[txd] = set(tex_re.findall(f.read()))
        with open(os.path.join(directory, name + ".dff"), "rb") as f:
            names = set(tex_re.findall(f.read()))
        tex_total += len(names)
        tex_missing += len(names - txd_tex[txd])
    report.append(f"world textures: {tex_total} material textures, {tex_missing} missing from their TXD")
    report.append(f"dropped {dropped} duplicate buildings; same position but different content: {len(clashes)}")

    # ---- VCS collision layer ----
    col_ide, col_ipl = [], []
    if args.col_dir:
        for f in sorted(os.listdir(args.col_dir)):
            if f.lower().endswith(".col") and not junk(f):
                add_img(f, os.path.join(args.col_dir, f))
    if args.col_defs:
        secs = ide_sections(read_lines(args.col_defs))
        col_ide, col_ipl = secs.get("objs", []), secs.get("inst", [])
        # Low-detail stand-ins (lod*, islandlod*, pm_far*) duplicate the full
        # collision and span hundreds of world sectors each (one list node per
        # sector), so they are left out.
        lod = {r[0] for r in col_ide if LOD_COL.search(r[1])}
        col_ide = [r for r in col_ide if r[0] not in lod]
        dropped_lod = sum(1 for r in col_ipl if r[0] in lod)
        col_ipl = [r for r in col_ipl if r[0] not in lod]
        report.append(f"collision layer: {len(col_ide)} models, {len(col_ipl)} placements "
                      f"({len(lod)} low-detail models, {dropped_lod} placements left out)")

    # ---- optional VCS shared models ----
    if args.models:
        for f in sorted(os.listdir(args.models)):
            if os.path.splitext(f)[1].lower() in (".dff", ".txd") and not junk(f):
                add_img(f, os.path.join(args.models, f))

    # ---- VCS path graph ----
    if args.paths:
        with open(args.paths, "rb") as f:
            hdr = struct.unpack("<8i", f.read(32))
        if hdr[0] != 0x48545056 or hdr[1] != 1:
            sys.exit(f"{args.paths}: not a vcsdump pathgraph file")
        os.makedirs(os.path.join(args.out, "DATA"), exist_ok=True)
        shutil.copyfile(args.paths, os.path.join(args.out, "DATA", "PATHS.BIN"))
        report.append(f"paths: {hdr[3]} car + {hdr[4]} ped nodes, {hdr[5]} connections, {hdr[7]} car links")

    # ---- VCS placed props (dummy pool) ----
    prop_ide, prop_ipl, prop_txds, tobj_ids = [], [], set(), set()
    if args.props:
        if not args.prop_models:
            sys.exit("--props needs --prop-models")
        files = {f.lower(): f for f in os.listdir(args.prop_models)}
        ide = ide_sections(read_lines(os.path.join(args.props, "ide.txt")))
        defs = {r[0]: r for sec in ("objs", "tobj") for r in ide.get(sec, [])}
        tobj_ids = {r[0] for r in ide.get("tobj", [])}
        rows = ide_sections(read_lines(os.path.join(args.props, "ipl.txt")))["inst"]
        no_def = no_model = lod = 0
        used = {}
        for r in rows:
            d = defs.get(r[0])
            if d is None:
                no_def += 1
                continue
            name, txd = d[1], d[2]
            # Building-pool rows have no streamed model: they are the world
            # sector geometry that vcsworld already exports.
            if name.lower() + ".dff" not in files or name.lower() == "null":
                no_model += 1
                continue
            if LOD_COL.search(name):
                lod += 1
                continue
            used[r[0]] = d
            prop_ipl.append(r)
        for vid, d in used.items():
            name, txd = d[1], d[2]
            if name.lower() + ".dff" in taken:
                sys.exit(f"prop model {name} clashes with an earlier archive entry")
            add_img(name + ".dff", os.path.join(args.prop_models, files[name.lower() + ".dff"]))
            if txd.lower() != "generic" and txd.lower() + ".txd" in files and txd.lower() + ".txd" not in taken:
                add_img(txd + ".txd", os.path.join(args.prop_models, files[txd.lower() + ".txd"]))
                prop_txds.add(txd.lower())
            prop_ide.append(d)
        # A model must be defined once and get its collision from one file:
        # the engine attaches collision by name to the first match, so a prop
        # also listed in the collision layer (shop and garage doors...) would
        # be left without any and crash when placed.
        prop_names = {d[1].lower() for d in prop_ide}
        clash_ids = {r[0] for r in col_ide if r[1].lower() in prop_names}
        if clash_ids:
            dropped_col = sum(1 for r in col_ipl if r[0] in clash_ids)
            col_ide = [r for r in col_ide if r[0] not in clash_ids]
            col_ipl = [r for r in col_ipl if r[0] not in clash_ids]
            report.append(f"collision layer: {len(clash_ids)} models are props, left to the props "
                          f"({dropped_col} placements dropped)")
        area_col = set()
        if args.col_dir:
            for f in os.listdir(args.col_dir):
                if f.lower().endswith(".col") and not junk(f):
                    area_col |= {n for n, _ in col_records(os.path.join(args.col_dir, f))}
        recs = [(n, b) for n, b in col_records(os.path.join(args.props, "objcol.col")) if n not in area_col]
        prop_col = os.path.join(build_tmp, "vcsprops.col")
        with open(prop_col, "wb") as f:
            f.write(b"".join(b for _, b in recs))
        missing_col = sorted(prop_names - area_col - {n for n, _ in recs})
        if missing_col:
            sys.exit(f"props without collision: {', '.join(missing_col)}")
        add_img("vcsprops.col", prop_col)
        report.append(f"props: collision for {len(recs)} from game.dat, "
                      f"{len(prop_names) - len(recs)} from the area files")
        report.append(f"props: {len(prop_ide)} models, {len(prop_ipl)} placements, {len(prop_txds)} TXDs "
                      f"({no_model} world-building rows, {no_def} without IDE, {lod} low-detail left out)")

    prop_model_names = {d[1].lower() for d in prop_ide}

    # ---- VCS radar tiles (added before LCS, so LCS's radarNN.txd are skipped) ----
    if args.radar:
        write_menu_map(args.radar, os.path.join(args.out, "DATA", "menu_map.png"))
        tiles = [f for f in os.listdir(args.radar) if re.fullmatch(r"radar\d\d\.txd", f, re.I)]
        if len(tiles) != 64:
            sys.exit(f"{args.radar}: expected 64 RADARnn.txd tiles, found {len(tiles)}")
        for f in sorted(tiles):
            add_img(f.lower(), os.path.join(args.radar, f))

    # ---- optional LCS bootstrap ----
    lcs_dat = []
    if args.lcs:
        maps = os.path.join(args.lcs, "DATA", "Maps")
        keep_ides = {"generic.ide"}
        map_models, map_txds, keep_txds = set(), set(), set()
        for f in os.listdir(maps):
            if not f.lower().endswith(".ide") or junk(f):
                continue
            secs = ide_sections(read_lines(os.path.join(maps, f)))
            for sec in ("objs", "tobj"):
                for r in secs.get(sec, []):
                    if len(r) > 2:
                        if f.lower() in keep_ides:
                            keep_txds.add(r[2].lower())
                        else:
                            map_txds.add(r[2].lower())
                            map_models.add(r[1].lower())
        for sec in ide_sections(read_lines(os.path.join(args.lcs, "DATA", "DEFAULT.IDE"))).values():
            for r in sec:
                if len(r) > 2:
                    keep_txds.add(r[2].lower())
        map_txds -= keep_txds
        lcs_img = os.path.join(args.lcs, "models", "gta3.img")
        # Prefer the console-built txd.img: its TXDs are already PLATFORM_3DS.
        lcs_txd_img = os.path.join(args.lcs, "models", "txd.img")
        lcs_txd_dir = os.path.join(args.lcs, "models", "txd.dir")
        native = {}
        if os.path.exists(lcs_txd_img) and os.path.exists(lcs_txd_dir):
            for name, off, size in read_img(lcs_txd_dir):
                native[name.lower()] = (name, (lcs_txd_img, off, size))
        skipped_map = from_native = 0
        for name, off, size in read_img(os.path.join(args.lcs, "models", "gta3.dir")):
            base, ext = os.path.splitext(name.lower())
            if (ext == ".dff" and (base in map_models or base in prop_model_names)) \
                    or (ext == ".txd" and base in map_txds) or ext == ".col":
                skipped_map += 1
                continue
            if ext == ".txd" and name.lower() in native:
                add_img(*native[name.lower()])
                from_native += 1
                continue
            add_img(name, (lcs_img, off, size))
        report.append(f"LCS bootstrap: {skipped_map} LCS map entries left out, "
                      f"{from_native} LCS TXDs taken from its txd.img")

        def copy_tree(rel):
            src = os.path.join(args.lcs, rel)
            if not os.path.isdir(src):
                return
            for root, _dirs, files in os.walk(src):
                for f in files:
                    if not junk(f):
                        s = os.path.join(root, f)
                        copy_file(s, os.path.join(args.out, os.path.relpath(s, args.lcs)))
        for f in os.listdir(os.path.join(args.lcs, "DATA")):
            p = os.path.join(args.lcs, "DATA", f)
            if os.path.isfile(p) and not junk(f) and f.lower() not in ("gta_lcs.dat", "main.scm", "caps.dat"):
                copy_file(p, os.path.join(args.out, "DATA", f))
        copy_tree(os.path.join("DATA", "PATHS"))
        # VCS props reuse a few LCS generic names (Streetlamp1, wastebin...):
        # the VCS definitions win, so drop those rows from LCS's generic.ide.
        generic_out = os.path.join(args.out, "DATA", "MAPS", "generic.ide")
        os.makedirs(os.path.dirname(generic_out), exist_ok=True)
        # Their 2dfx (lights) and path rows refer to the same ids and go too:
        # a 2dfx row for an undefined id crashes Load2dEffect.
        generic_lines = read_lines(os.path.join(maps, "generic.ide"))
        dropped_generic, dropped_ids, sec = [], set(), None
        for line in generic_lines:
            fields = [x.strip() for x in line.split("#", 1)[0].split(",")]
            if len(fields) == 1 and fields[0]:
                sec = None if fields[0].lower() == "end" else fields[0].lower()
            elif sec in ("objs", "tobj") and len(fields) > 2 and fields[1].lower() in prop_model_names:
                dropped_generic.append(fields[1])
                dropped_ids.add(fields[0])
        dropped_rows = 0
        with open(generic_out, "w", encoding="latin-1") as f:
            for line in generic_lines:
                first = line.split("#", 1)[0].split(",")[0].strip()
                if "," in line.split("#", 1)[0] and first in dropped_ids:
                    dropped_rows += 1
                    continue
                f.write(line + "\n")
        if dropped_generic:
            report.append(f"generic.ide: {len(dropped_generic)} LCS models replaced by VCS props, "
                          f"{dropped_rows} rows dropped with their 2dfx/path rows "
                          f"({', '.join(sorted(dropped_generic))})")
        for rel in ("anim", "TEXT", "neo", os.path.join("models", "generic"), os.path.join("models", "coll")):
            copy_tree(rel)
        for f in os.listdir(os.path.join(args.lcs, "models")):
            if f.lower().endswith(".txd") and not junk(f):
                copy_file(os.path.join(args.lcs, "models", f), os.path.join(args.out, "models", f))
        audio = os.path.join(args.lcs, "AUDIO")
        for f in os.listdir(audio) if os.path.isdir(audio) else []:
            if f.lower() in ("sfx.raw", "sfx.sdt"):
                copy_file(os.path.join(audio, f), os.path.join(args.out, "AUDIO", f))
        lcs_dat = read_lines(os.path.join(args.lcs, "DATA", "gta_lcs.DAT"))
        if args.timecyc:
            n = merge_timecyc(args.timecyc, os.path.join(args.lcs, "DATA", "TIMECYC.DAT"),
                              os.path.join(args.out, "DATA", "TIMECYC.DAT"))
            report.append(f"timecycle: {n} VCS rows (far clip and fog start from LCS)")

    if args.splash:
        for f in sorted(os.listdir(args.splash)):
            if f.upper().startswith("LOADSC") and f.upper().endswith(".TXD") and not junk(f):
                copy_file(os.path.join(args.splash, f), os.path.join(args.out, "TXD", f.upper()))
        # The engine also asks for splash textures VCS does not have: "sceelee"
        # (front end) and "splash1".."splash3" (level changes). Without them it
        # retries the missing file on every call. Write renamed copies of a
        # VCS loading screen.
        src = os.path.join(args.out, "TXD", "LOADSC0.TXD")
        if os.path.exists(src):
            for alias in ("sceelee", "splash1", "splash2", "splash3"):
                write_renamed_splash(src, os.path.join(args.out, "TXD", alias.upper() + ".TXD"), alias)

    # ---- write archive ----
    models_out = os.path.join(args.out, "models")
    maps_out = os.path.join(args.out, "DATA", "MAPS", "VCS")
    os.makedirs(models_out, exist_ok=True)
    os.makedirs(maps_out, exist_ok=True)
    # Check archive sources before writing anything (an interrupted FTP copy of
    # the LCS gta3.img leaves its directory pointing past the end of the file).
    short = {}
    for name, src in img_files:
        # the last entry may end part-way into its final sector (unpadded file)
        if isinstance(src, tuple) and src[2] and (src[1] + src[2] - 1) * SECTOR >= os.path.getsize(src[0]):
            short.setdefault(src[0], []).append(name)
    for path, names in short.items():
        print(f"{path} is incomplete ({os.path.getsize(path) / 1e6:.1f} MB): {len(names)} entries "
              f"such as {', '.join(names[:3])} lie past its end. Copy it again.", file=sys.stderr)
    if short:
        sys.exit(1)
    entries, offset = [], 0
    with open(os.path.join(models_out, "gta3.img"), "wb") as img:
        for name, src in img_files:
            if isinstance(src, tuple):
                with open(src[0], "rb") as f:
                    f.seek(src[1] * SECTOR)
                    data = f.read(src[2] * SECTOR)
                if len(data) <= (src[2] - 1) * SECTOR:
                    sys.exit(f"{src[0]} is incomplete: {name} needs sectors {src[1]}..{src[1] + src[2]}, "
                             f"but the file has {os.path.getsize(src[0]) // SECTOR}. Copy it again.")
            else:
                data = open(src, "rb").read()
            sectors = (len(data) + SECTOR - 1) // SECTOR
            img.write(data)
            img.write(b"\0" * (sectors * SECTOR - len(data)))
            entries.append(struct.pack("<II24s", offset, sectors, name.encode("latin-1")))
            offset += sectors
    with open(os.path.join(models_out, "gta3.dir"), "wb") as d:
        d.write(b"".join(entries))

    # ---- world and collision definitions ----
    new_id = {}
    for r in sorted(kept_ide, key=lambda r: int(r[0])):
        new_id[r[0]] = str(args.first_id + len(new_id))

    def write_defs(path, header, objs, inst):
        with open(path, "w") as f:
            f.write(f"# {header}\n")
            if objs is not None:
                f.write("objs\n" + "".join(", ".join(r) + "\n" for r in objs) + "end\n")
            if inst is not None:
                f.write("inst\n" + "".join(", ".join(r) + "\n" for r in inst) + "end\n")
    write_defs(os.path.join(maps_out, "vcsworld.ide"), "Vice City Stories world buildings (pack_vcs.py)",
               [[new_id[r[0]]] + r[1:] for r in sorted(kept_ide, key=lambda r: int(r[0]))], None)
    write_defs(os.path.join(maps_out, "vcsworld.ipl"), "Vice City Stories world placements (pack_vcs.py)",
               None, [[new_id[r[0]]] + r[1:] for r in kept_ipl])
    if col_ide:
        last_world = args.first_id + len(new_id) - 1
        if int(col_ide[0][0]) <= last_world:
            sys.exit(f"collision ids start at {col_ide[0][0]}, inside the world range ..{last_world}")
        write_defs(os.path.join(maps_out, "vcscol.ide"), "VCS world collision (vcsdump colinst)", col_ide, None)
        write_defs(os.path.join(maps_out, "vcscol.ipl"), "VCS world collision placements", None, col_ipl)

    if prop_ide:
        first = max([int(new_id[k]) for k in new_id] + [int(r[0]) for r in col_ide]) + 1
        prop_id = {}
        for d in sorted(prop_ide, key=lambda r: int(r[0])):
            prop_id[d[0]] = str(first + len(prop_id))
        objs = [[prop_id[d[0]]] + d[1:] for d in sorted(prop_ide, key=lambda r: int(r[0])) if d[0] not in tobj_ids]
        tobj = [[prop_id[d[0]]] + d[1:] for d in sorted(prop_ide, key=lambda r: int(r[0])) if d[0] in tobj_ids]
        with open(os.path.join(maps_out, "vcsprops.ide"), "w") as f:
            f.write("# Vice City Stories props (pack_vcs.py)\n")
            f.write("objs\n" + "".join(", ".join(r) + "\n" for r in objs) + "end\n")
            f.write("tobj\n" + "".join(", ".join(r) + "\n" for r in tobj) + "end\n")
        write_defs(os.path.join(maps_out, "vcsprops.ipl"), "Vice City Stories prop placements (pack_vcs.py)",
                   None, [[prop_id[r[0]]] + r[1:] for r in prop_ipl])
        report.append(f"props: ids {first}..{first + len(prop_id) - 1}")

    # ---- level file: LCS support lines (with --lcs), VCS world instead of the LCS map ----
    vcs_ides = ["IDE DATA/MAPS/VCS/vcsworld.ide"] + (["IDE DATA/MAPS/VCS/vcscol.ide"] if col_ide else []) \
        + (["IDE DATA/MAPS/VCS/vcsprops.ide"] if prop_ide else [])
    vcs_ipls = ["IPL DATA/MAPS/VCS/vcsworld.ipl"] + (["IPL DATA/MAPS/VCS/vcscol.ipl"] if col_ide else []) \
        + (["IPL DATA/MAPS/VCS/vcsprops.ipl"] if prop_ide else [])
    out_lines = ["# reVCS level file (pack_vcs.py)"]
    ides_done = False
    for line in lcs_dat:
        s = line.split("#", 1)[0].strip()
        if not s:
            continue
        word = s.split(None, 1)[0].upper()
        low = s.lower()
        if word == "IDE":
            if low.endswith("default.ide"):
                out_lines.append(s)
            elif low.endswith("maps/generic.ide"):
                out_lines.append("IDE DATA/MAPS/generic.ide")
            continue
        if not ides_done and word != "IDE":
            out_lines += vcs_ides
            ides_done = True
        if word == "IPL":
            if low.endswith("gta3.zon"):
                out_lines.append(s)
            continue
        out_lines.append(s)
    if not ides_done:
        out_lines += vcs_ides
    out_lines += vcs_ipls
    with open(os.path.join(args.out, "DATA", "gta_vcs.dat"), "w") as f:
        f.write("\n".join(out_lines) + "\n")
    report += check_level(args.out, out_lines, [src for name, src in img_files if name.lower().endswith(".col")])

    n = {e: sum(1 for nm, _ in img_files if nm.lower().endswith(e)) for e in (".dff", ".txd", ".col", ".ifp")}
    report.append(f"world: {len(kept_ipl)} buildings, ids {args.first_id}..{args.first_id + len(new_id) - 1}")
    report.append(f"archive: {len(img_files)} files ({n['.dff']} dff, {n['.txd']} txd, {n['.col']} col, "
                  f"{n['.ifp']} ifp), {offset * SECTOR / 1048576:.1f} MB")
    if args.vcstex:
        r = subprocess.run([args.vcstex, models_out, "--quality", args.etc_quality,
                            "--extra", args.volatile + (
                                "|^(" + "|".join(sorted(re.escape(t) for t in prop_txds)) + ")$"
                                if prop_txds else "")],
                           capture_output=True, text=True)
        if r.returncode:
            sys.stderr.write(r.stderr)
            sys.exit("vcstex failed")
        report += [l for l in r.stderr.splitlines() if not l.startswith("  ")]
    if args.compare:
        changed = compare_folders(args.compare, args.out)
        with open(os.path.join(args.out, "changed_files.txt"), "w") as f:
            f.write("".join(line + "\n" for line in changed))
        report.append(f"compared with {args.compare}: {len(changed)} changes (changed_files.txt)")
    report += clashes
    with open(os.path.join(args.out, "pack_report.txt"), "w") as f:
        f.write("\n".join(report) + "\n")
    print("\n".join(r for r in report if not r.endswith("(kept both)")))


if __name__ == "__main__":
    main()
