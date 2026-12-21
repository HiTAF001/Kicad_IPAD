#!/usr/bin/env python3
"""Oracle check for schematic group rotate and mirror against KiCad 10.

On KiCad 10 demo schematics, selects whole sheets (all rotatable/mirrorable items) and
physically connected local groups (a symbol plus every wire, junction, label, power symbol,
bus entry and no-connect attached to it), rotates and mirrors them with `kpcli schedit`, and
checks that `kicad-cli sch export netlist` before and after are identical (and that
`kpcli netlist` matches `kicad-cli`).

usage: sch_group_check.py <kpcli> [demos_dir] [--verbose N] [--max-demos N]
Work folders are always created under the system temp directory (%TEMP%).
Exit code: 0 when every checked group passes, 1 otherwise.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from sch_edit_nets import compare  # noqa: E402
from sch_net_compare import find, kicad_nets, our_nets, parse  # noqa: E402

DEFAULT_DEMOS = r"C:\Program Files\KiCad\10.0\share\kicad\demos"
KICAD_BIN = r"C:\Program Files\KiCad\10.0\bin"

ITEM_HEADER = re.compile(r"^-- (sch-[a-z-]+) #(\d+) \(net (\d+),")

SUPPORTED_NOTE_TITLES = {"Text", "No-connect flag", "Bus entry"}
TYPE_TO_CLI = {
    "sch-symbol": "symbol",
    "sch-wire": "wire",
    "sch-junction": "junction",
    "sch-label": "label",
    "sch-sheet": "sheet",
    "sch-note": "note",
}


def ensure_kicad_on_path():
    if shutil.which("kicad-cli"):
        return
    if os.path.isdir(KICAD_BIN):
        os.environ["PATH"] = KICAD_BIN + os.pathsep + os.environ.get("PATH", "")


def find_demo_roots(demos_dir):
    """Find root .kicad_sch files (matching a .kicad_pro in the same folder)."""
    roots = []
    for dirpath, dirnames, filenames in os.walk(demos_dir):
        dirnames.sort()
        fset = set(filenames)
        for fn in sorted(filenames):
            if fn.endswith(".kicad_pro"):
                sch = fn[:-10] + ".kicad_sch"
                if sch in fset:
                    roots.append(os.path.join(dirpath, sch))
    return roots


def pick_sheet_items(kpcli, root_sch, sheet=0):
    """Return list of item dicts on the given sheet via `kpcli schpickrect`."""
    r = subprocess.run(
        [kpcli, "schpickrect", root_sch, str(sheet), "-100000", "-100000", "100000", "100000", "inside"],
        capture_output=True, text=True, timeout=120,
    )
    if r.returncode != 0:
        return None
    items = []
    cur = None
    for line in r.stdout.splitlines():
        m = ITEM_HEADER.match(line)
        if m:
            if cur is not None:
                items.append(cur)
            cur = {"type": m.group(1), "index": int(m.group(2)), "net": int(m.group(3)), "title": ""}
            continue
        if cur is not None and not cur["title"]:
            cur["title"] = line.strip()
    if cur is not None:
        items.append(cur)
    return items


def is_supported(item):
    if item["type"] not in TYPE_TO_CLI:
        return False
    if item["type"] == "sch-note":
        return item["title"] in SUPPORTED_NOTE_TITLES
    return True


def _apply_sym_transform(px, py, sx, sy, angle, mirror):
    """Apply KiCad symbol transform (library Y-up -> schematic Y-down, rotate, mirror)."""
    x, y = px, -py
    a = int(round(angle)) % 360
    if a == 90:
        t = (0, 1, -1, 0)
    elif a == 180:
        t = (-1, 0, 0, -1)
    elif a == 270:
        t = (0, -1, 1, 0)
    else:
        t = (1, 0, 0, 1)
    for m in mirror:
        if m == "x":
            t = (t[0], t[1], -t[2], -t[3])
        elif m == "y":
            t = (-t[0], -t[1], t[2], t[3])
    return (sx + t[0] * x + t[1] * y, sy + t[2] * x + t[3] * y)


def extract_sheet_geometry(sch_path):
    """Parse exact connection points, segments and bounding boxes per (cli_type, index) from a
    .kicad_sch file so we can find genuinely self-contained connected groups."""
    tree = parse(open(sch_path, encoding="utf-8").read())
    # Collect library symbol pins (unit -> [(x, y), ...])
    lib_pins = {}
    lib_extends = {}
    lib_sec = find(tree, "lib_symbols")
    if lib_sec:
        for sym in lib_sec[1:]:
            if not (isinstance(sym, list) and sym and sym[0] == "symbol"):
                continue
            lid = sym[1].replace("{slash}", "/")
            pins = []
            for c in sym[2:]:
                if not (isinstance(c, list) and c):
                    continue
                if c[0] == "extends":
                    lib_extends[lid] = c[1].replace("{slash}", "/")
                elif c[0] == "pin":
                    at = find(c, "at")
                    if at:
                        pins.append((0, float(at[1]), float(at[2])))
                elif c[0] == "symbol":
                    name = c[1]
                    parts = name.rsplit("_", 2)
                    unit = int(parts[1]) if len(parts) == 3 and parts[1].isdigit() else 0
                    for d in c[2:]:
                        if isinstance(d, list) and d and d[0] == "pin":
                            at = find(d, "at")
                            if at:
                                pins.append((unit, float(at[1]), float(at[2])))
            lib_pins[lid] = pins

    for lid, parent in lib_extends.items():
        if not lib_pins.get(lid) and parent in lib_pins:
            lib_pins[lid] = lib_pins[parent]

    # Walk top-level items in exact parser order to mirror Netloom's indices.
    geom = {}  # (type, index) -> {"pts": [(x, y)], "segs": [((x1,y1),(x2,y2))], "box": (x0,y0,x1,y1)}
    sym_i = wire_i = junc_i = lbl_i = sheet_i = 0
    texts, graphics, images, ncs, entries = [], [], [], [], []

    def add_box(pts, pad=0.0):
        xs = [p[0] for p in pts]
        ys = [p[1] for p in pts]
        return (min(xs) - pad, min(ys) - pad, max(xs) + pad, max(ys) + pad)

    for node in tree[1:]:
        if not (isinstance(node, list) and node):
            continue
        k = node[0]
        if k == "symbol":
            lib_id = ""
            lib_name = ""
            sx = sy = angle = 0.0
            mirror = []
            unit = 1
            for c in node[1:]:
                if not (isinstance(c, list) and c):
                    continue
                if c[0] == "lib_id":
                    lib_id = c[1]
                elif c[0] == "lib_name":
                    lib_name = c[1]
                elif c[0] == "at":
                    sx, sy = float(c[1]), float(c[2])
                    angle = float(c[3]) if len(c) > 3 else 0.0
                elif c[0] == "mirror":
                    mirror.extend(c[1:])
                elif c[0] == "unit":
                    unit = int(float(c[1]))
            key_id = lib_name or lib_id
            pts = []
            for pu, px, py in lib_pins.get(key_id, []):
                if pu == 0 or pu == unit:
                    pts.append(_apply_sym_transform(px, py, sx, sy, angle, mirror))
            box_pts = pts + [(sx, sy)]
            geom[("sch-symbol", sym_i)] = {"pts": pts, "segs": [], "box": add_box(box_pts, 3.0)}
            sym_i += 1
        elif k in ("wire", "bus"):
            pts_n = find(node, "pts")
            xys = [(float(c[1]), float(c[2])) for c in (pts_n[1:] if pts_n else [])
                   if isinstance(c, list) and c and c[0] == "xy"]
            for i in range(len(xys) - 1):
                a, b = xys[i], xys[i + 1]
                geom[("sch-wire", wire_i)] = {"pts": [a, b], "segs": [(a, b)], "box": add_box([a, b], 0.5)}
                wire_i += 1
        elif k == "polyline":
            pts_n = find(node, "pts")
            xys = [(float(c[1]), float(c[2])) for c in (pts_n[1:] if pts_n else [])
                   if isinstance(c, list) and c and c[0] == "xy"]
            fill_n = find(node, "fill")
            fill_t = find(fill_n, "type")[1] if fill_n and find(fill_n, "type") else "none"
            if len(xys) == 2 and fill_t == "none":
                geom[("sch-wire", wire_i)] = {"pts": [], "segs": [], "box": add_box(xys, 0.5)}
                wire_i += 1
            elif len(xys) >= 2:
                graphics.append(add_box(xys, 0.5))
        elif k == "junction":
            at = find(node, "at")
            p = (float(at[1]), float(at[2]))
            geom[("sch-junction", junc_i)] = {"pts": [p], "segs": [], "box": add_box([p], 0.8)}
            junc_i += 1
        elif k in ("label", "global_label", "hierarchical_label", "netclass_flag", "directive_label"):
            at = find(node, "at")
            p = (float(at[1]), float(at[2]))
            pts = [] if k in ("netclass_flag", "directive_label") else [p]
            geom[("sch-label", lbl_i)] = {"pts": pts, "segs": [], "box": add_box([p], 2.0)}
            lbl_i += 1
        elif k == "sheet":
            at = find(node, "at")
            sz = find(node, "size")
            x, y = float(at[1]), float(at[2])
            w, h = float(sz[1]), float(sz[2])
            ppts = []
            for c in node[1:]:
                if isinstance(c, list) and c and c[0] == "pin":
                    pat = find(c, "at")
                    if pat:
                        ppts.append((float(pat[1]), float(pat[2])))
            geom[("sch-sheet", sheet_i)] = {"pts": ppts, "segs": [], "box": (x, y, x + w, y + h)}
            sheet_i += 1
        elif k == "text":
            at = find(node, "at")
            p = (float(at[1]), float(at[2]))
            texts.append({"pts": [], "segs": [], "box": add_box([p], 2.0)})
        elif k == "text_box":
            at = find(node, "at")
            sz = find(node, "size")
            if at and sz:
                x, y, w, h = float(at[1]), float(at[2]), float(sz[1]), float(sz[2])
                graphics.append((min(x, x + w), min(y, y + h), max(x, x + w), max(y, y + h)))
            else:
                graphics.append(None)
        elif k in ("rectangle", "circle", "arc", "bezier", "rule_area"):
            graphics.append(None)
        elif k == "table":
            cells = find(node, "cells")
            if cells:
                for c in cells[1:]:
                    if isinstance(c, list) and c and c[0] == "table_cell":
                        graphics.append(None)
        elif k == "image":
            images.append(None)
        elif k == "no_connect":
            at = find(node, "at")
            p = (float(at[1]), float(at[2]))
            ncs.append({"pts": [p], "segs": [], "box": add_box([p], 1.0)})
        elif k == "bus_entry":
            at = find(node, "at")
            sz = find(node, "size")
            p0 = (float(at[1]), float(at[2]))
            dx, dy = (float(sz[1]), float(sz[2])) if sz else (2.54, 2.54)
            p1 = (p0[0] + dx, p0[1] + dy)
            entries.append({"pts": [p0, p1], "segs": [(p0, p1)], "box": add_box([p0, p1], 0.5)})

    off = 0
    for g in texts:
        geom[("sch-note", off)] = g
        off += 1
    off += len(graphics) + len(images)
    for g in ncs:
        geom[("sch-note", off)] = g
        off += 1
    for g in entries:
        geom[("sch-note", off)] = g
        off += 1
    return geom


def pt_key(p):
    return (round(p[0] * 1e4), round(p[1] * 1e4))


def point_on_seg(p, a, b):
    ax, ay = pt_key(a)
    bx, by = pt_key(b)
    px, py = pt_key(p)
    dx, dy = bx - ax, by - ay
    lx, ly = px - ax, py - ay
    len2 = dx * dx + dy * dy
    if len2 <= 0:
        return px == ax and py == ay
    dot = lx * dx + ly * dy
    if dot < 0 or dot > len2:
        return False
    cross = lx * dy - ly * dx
    return cross * cross <= 4 * len2


def boxes_overlap(a, b):
    return not (a[2] < b[0] or a[0] > b[2] or a[3] < b[1] or a[1] > b[3])


def find_connected_subgroups(items, geom, limit=2):
    """Find physically connected electrical islands (symbol + all attached wires, junctions, labels,
    power symbols, bus entries, no-connects) whose rotated/mirrored bounding box does not overlap
    any other electrical item on the sheet."""
    elec = [it for it in items if is_supported(it) and (it["type"], it["index"]) in geom
            and geom[(it["type"], it["index"])]["pts"]]
    n = len(elec)
    adj = {i: set() for i in range(n)}
    pt_owners = {}
    for i, it in enumerate(elec):
        g = geom[(it["type"], it["index"])]
        for p in g["pts"]:
            pt_owners.setdefault(pt_key(p), []).append(i)
    for owners in pt_owners.values():
        for a in owners:
            for b in owners:
                if a != b:
                    adj[a].add(b)
    # Also link points lying in the interior of a wire segment.
    for i, it in enumerate(elec):
        g = geom[(it["type"], it["index"])]
        for a, b in g["segs"]:
            sb = (min(a[0], b[0]) - 0.1, min(a[1], b[1]) - 0.1, max(a[0], b[0]) + 0.1, max(a[1], b[1]) + 0.1)
            for j, jt in enumerate(elec):
                if i == j:
                    continue
                jg = geom[(jt["type"], jt["index"])]
                if not boxes_overlap(sb, jg["box"]):
                    continue
                for p in jg["pts"]:
                    if point_on_seg(p, a, b):
                        adj[i].add(j)
                        adj[j].add(i)
                        break

    seen = set()
    groups = []
    for i in range(n):
        if i in seen:
            continue
        comp = []
        stack = [i]
        seen.add(i)
        while stack:
            u = stack.pop()
            comp.append(u)
            for v in adj[u]:
                if v not in seen:
                    seen.add(v)
                    stack.append(v)
        if len(comp) < 2 or len(comp) >= n:
            continue
        types = {elec[k]["type"] for k in comp}
        if "sch-symbol" not in types or not (types & {"sch-wire", "sch-label", "sch-junction"}):
            continue
        cboxes = [geom[(elec[k]["type"], elec[k]["index"])]["box"] for k in comp]
        minx = min(b[0] for b in cboxes)
        miny = min(b[1] for b in cboxes)
        maxx = max(b[2] for b in cboxes)
        maxy = max(b[3] for b in cboxes)
        cx, cy = (minx + maxx) * 0.5, (miny + maxy) * 0.5
        half = max(maxx - minx, maxy - miny) * 0.5 + 2.0
        guard = (cx - half, cy - half, cx + half, cy + half)
        comp_set = set(comp)
        clash = any(boxes_overlap(guard, geom[(elec[k]["type"], elec[k]["index"])]["box"])
                    for k in range(n) if k not in comp_set)
        if not clash:
            groups.append([elec[k] for k in comp])
            if len(groups) >= limit:
                break
    return groups


def cli_args_for(group):
    """The items as kpcli schedit's item list: "symbol:3+wire:7+..."."""
    return "+".join("%s:%d" % (TYPE_TO_CLI[it["type"]], it["index"]) for it in group)


def run_case(kpcli, root_sch, before_nets, label, op_args, work_dir, verbose):
    edited_dir = os.path.join(work_dir, "edited")
    if os.path.exists(edited_dir):
        shutil.rmtree(edited_dir)
    cmd = [kpcli, "schedit", root_sch, edited_dir, "--all"] + op_args
    r = subprocess.run(cmd, capture_output=True, text=True, timeout=300)
    if r.returncode != 0:
        print(f"FAIL {label}: kpcli schedit returned {r.returncode}: {r.stdout.strip()} {r.stderr.strip()}")
        return False
    edited_root = os.path.join(edited_dir, os.path.basename(root_sch))
    after_nets = kicad_nets(edited_root, work_dir)
    ours = our_nets(kpcli, edited_root)
    if after_nets is None or ours is None:
        print(f"FAIL {label}: netlist failed (kicad={after_nets is not None}, kpcli={ours is not None})")
        return False
    kept = compare(f"{label} kicad before/after", before_nets, after_nets, "before", "after", verbose)
    agree = compare(f"{label} edited kicad/kpcli", after_nets, ours, "kicad", "kpcli", verbose)
    if not (kept and agree):
        print(f"FAIL {label}")
        return False
    return True


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    ensure_kicad_on_path()
    kpcli = os.path.abspath(sys.argv[1])
    demos_dir = DEFAULT_DEMOS
    verbose = 3
    max_demos = None
    i = 2
    while i < len(sys.argv):
        if sys.argv[i] == "--verbose" and i + 1 < len(sys.argv):
            verbose = int(sys.argv[i + 1])
            i += 2
        elif sys.argv[i] == "--max-demos" and i + 1 < len(sys.argv):
            max_demos = int(sys.argv[i + 1])
            i += 2
        else:
            demos_dir = sys.argv[i]
            i += 1

    roots = find_demo_roots(demos_dir)
    if max_demos is not None:
        roots = roots[:max_demos]

    checked = 0
    passed = 0
    skipped = 0

    with tempfile.TemporaryDirectory(prefix="netloom_sch_group_") as tmp:
        for idx, root_sch in enumerate(roots):
            rel = os.path.relpath(root_sch, demos_dir)
            case_tmp = os.path.join(tmp, f"d{idx}")
            os.makedirs(case_tmp, exist_ok=True)

            before = kicad_nets(root_sch, case_tmp)
            if not before:
                skipped += 1
                continue

            items = pick_sheet_items(kpcli, root_sch, 0)
            if not items:
                skipped += 1
                continue

            geom = extract_sheet_geometry(root_sch)
            whole = [it for it in items if is_supported(it)]
            groups = []
            if len(whole) >= 2:
                groups.append(("whole-sheet", whole))
            for gi, sub in enumerate(find_connected_subgroups(items, geom, limit=2)):
                groups.append((f"subgroup-{gi}", sub))

            for gname, grp in groups:
                args = cli_args_for(grp)
                for op_name, op_cmd in (
                    ("rotate", ["rotateitems", args]),
                    ("mirror-x", ["mirroritems", args, "x"]),
                    ("mirror-y", ["mirroritems", args, "y"]),
                ):
                    checked += 1
                    tag = f"{rel} [{gname} {len(grp)} items] {op_name}"
                    op_tmp = os.path.join(case_tmp, f"{gname}_{op_name}")
                    os.makedirs(op_tmp, exist_ok=True)
                    if run_case(kpcli, root_sch, before, tag, op_cmd, op_tmp, verbose):
                        passed += 1

    print(f"\nSummary: checked {checked} group ops, passed {passed}, failed {checked - passed} (skipped {skipped} demos)")
    return 0 if checked > 0 and passed == checked else 1


if __name__ == "__main__":
    sys.exit(main())
