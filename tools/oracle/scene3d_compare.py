#!/usr/bin/env python3
"""Compares the placement of 3D models in Netloom's 3D view with KiCad's own 3D export.

For every board: `kicad-cli pcb export glb` writes KiCad's parts, `kpcli render3d --list` prints the
exact box of every part Netloom draws. The boxes of the parts with the same reference must agree.
KiCad lifts the parts of each side by its copper and mask thickness, Netloom puts them on the face:
one height difference per side is allowed and printed.

    "C:/Program Files/KiCad/10.0/bin/python.exe" tools/oracle/scene3d_compare.py \
        --kpcli build/kpcli --models models.nlpack --work <folder> board.kicad_pcb ...

Parts whose model is not in KiCad's library (Netloom shows a box) are counted, not compared.
"""
import argparse
import hashlib
import json
import pathlib
import re
import struct
import subprocess
import sys

import numpy as np


def kicad_boxes(path):
    """Reference -> (min, max) in mm, in Netloom's world frame but with KiCad's height origin."""
    data = path.read_bytes()
    length = struct.unpack_from("<I", data, 12)[0]
    doc = json.loads(data[20:20 + length].decode("utf-8", "replace"), strict=False)
    blob = 20 + length + 8
    boxes = {}

    def positions(index):
        acc = doc["accessors"][index]
        view = doc["bufferViews"][acc["bufferView"]]
        start = blob + view.get("byteOffset", 0) + acc.get("byteOffset", 0)
        stride = view.get("byteStride", 12)
        raw = np.frombuffer(data, np.uint8, stride * (acc["count"] - 1) + 12, start)
        rows = np.lib.stride_tricks.as_strided(raw, (acc["count"], 12), (stride, 1))
        return np.ascontiguousarray(rows).view("<f4").reshape(-1, 3).astype(float)

    def local(node):
        if "matrix" in node:
            return np.array(node["matrix"], float).reshape(4, 4).T
        m = np.eye(4)
        x, y, z, w = node.get("rotation", [0, 0, 0, 1])
        m[:3, :3] = [[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]]
        m[:3, :3] *= np.array(node.get("scale", [1, 1, 1]), float)
        m[:3, 3] = node.get("translation", [0, 0, 0])
        return m

    def walk(index, parent, name):
        node = doc["nodes"][index]
        m = parent @ local(node)
        if "mesh" in node:
            for prim in doc["meshes"][node["mesh"]]["primitives"]:
                if prim.get("mode", 4) < 4:
                    continue
                p = positions(prim["attributes"]["POSITION"]) @ m[:3, :3].T + m[:3, 3]
                q = np.column_stack([p[:, 0], -p[:, 2], p[:, 1]]) * 1000
                lo, hi = q.min(0), q.max(0)
                if name in boxes:
                    lo, hi = np.minimum(lo, boxes[name][0]), np.maximum(hi, boxes[name][1])
                boxes[name] = (lo, hi)
        for child in node.get("children", []):
            walk(child, m, name)

    for root in doc["scenes"][doc.get("scene", 0)]["nodes"]:
        for child in doc["nodes"][root].get("children", []):
            walk(child, local(doc["nodes"][root]), doc["nodes"][child].get("name", ""))
    return boxes


def netloom_boxes(args, board, png):
    out = subprocess.run([args.kpcli, "render3d", str(board), str(png), "64", "--models", args.models, "--list"],
                         capture_output=True, text=True, encoding="utf-8")
    if out.returncode:
        raise RuntimeError(out.stderr.strip())
    boxes, glass, back = {}, set(), set()
    for line in out.stdout.splitlines():
        f = line.split("\t")
        if f[0] == "instance" and f[1] != "-1":
            ref, box = f[10], np.array([float(v) for v in f[4:10]])
            if f[3] == "1":
                back.add(ref)
            if f[2] == "1":
                glass.add(ref)
                continue
            lo, hi = box[:3], box[3:]
            if ref in boxes:
                lo, hi = np.minimum(lo, boxes[ref][0]), np.maximum(hi, boxes[ref][1])
            boxes[ref] = (lo, hi)
    return boxes, glass, back


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--kpcli", required=True)
    ap.add_argument("--models", required=True)
    ap.add_argument("--work", required=True, type=pathlib.Path)
    ap.add_argument("--kicad-cli", default="C:/Program Files/KiCad/10.0/bin/kicad-cli.exe")
    ap.add_argument("--tolerance", type=float, default=0.02, help="mm, for every side of the box")
    ap.add_argument("--show", type=int, default=12)
    ap.add_argument("boards", nargs="+", type=pathlib.Path)
    args = ap.parse_args()
    args.work.mkdir(parents=True, exist_ok=True)
    bad = 0

    for board in args.boards:
        glb = args.work / (board.stem + "-" + hashlib.sha1(str(board).encode()).hexdigest()[:8] + ".glb")
        if not glb.exists():
            # older boards name VRML files of older libraries: give KiCad 10 its STEP files instead
            text = board.read_text(encoding="utf-8")
            text = re.sub(r"\$\{(KISYS3DMOD|KICAD\d*_3DMODEL_DIR)\}", "${KICAD10_3DMODEL_DIR}", text)
            text = re.sub(r"(\(model\s+\"[^\"]*)\.wrl\"", r'\1.step"', text)
            copy = glb.with_suffix(".kicad_pcb")
            copy.write_text(text, encoding="utf-8", newline="\n")
            run = subprocess.run([args.kicad_cli, "pcb", "export", "glb", "--subst-models", "--no-board-body", "--force",
                                  "--user-origin", "0x0mm", "-o", str(glb), str(copy)], capture_output=True, text=True)
            if not glb.exists():
                print(f"{board.name}: KiCad wrote nothing: {run.stderr.strip()[-200:]}")
                bad += 1
                continue
        theirs = kicad_boxes(glb)
        ours, glass, back = netloom_boxes(args, board, args.work / "view.png")
        common = sorted(set(theirs) & set(ours))
        if not common:
            print(f"{board.name}: no common parts (KiCad {len(theirs)}, Netloom {len(ours)}, boxes {len(glass)})")
            continue
        shift = {}
        for side in (False, True):
            lows = [ours[r][0][2] - theirs[r][0][2] for r in common if (r in back) == side]
            shift[side] = np.array([0, 0, np.median(lows) if lows else 0])
        worst, wrong = 0.0, []
        for r in common:
            z = shift[r in back]
            d = max(np.abs(ours[r][0] - theirs[r][0] - z).max(), np.abs(ours[r][1] - theirs[r][1] - z).max())
            if d > args.tolerance:
                wrong.append((d, r))
            else:
                worst = max(worst, d)
        only_kicad = sorted(set(theirs) - set(ours) - glass)
        only_ours = sorted(set(ours) - set(theirs))
        print(f"{board.name}: {len(common) - len(wrong)}/{len(common)} parts agree (worst {worst:.3f} mm), height "
              f"{shift[False][2]:.3f} front {shift[True][2]:.3f} back; boxes {len(glass)}, only KiCad {len(only_kicad)}, "
              f"only Netloom {len(only_ours)}")
        for d, r in sorted(wrong, reverse=True)[:args.show]:
            print(f"    {r}: {d:.3f} mm  KiCad {np.round(theirs[r], 2).tolist()}  Netloom {np.round(ours[r], 2).tolist()}")
        if only_kicad or only_ours:
            print(f"    only KiCad: {only_kicad[:args.show]}  only Netloom: {only_ours[:args.show]}")
        bad += len(wrong)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
