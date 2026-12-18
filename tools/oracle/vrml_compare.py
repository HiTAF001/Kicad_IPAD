#!/usr/bin/env python3
"""Compares Netloom's VRML reader with KiCad's on random files.

Every file has cubes in nested Transform and Group nodes with fields in random order. KiCad places it
far above the corner of a board and exports the whole scene (`kicad-cli pcb export vrml`); the volume
and the outer corner of that scene must be those of Netloom's triangles plus a constant.

    python tools/oracle/vrml_compare.py --kicad-cli "C:/Program Files/KiCad/10.0/bin/kicad-cli.exe" \
        --kpcli build/kpcli --work <folder> [--count 60] [--seed 7]
"""
import argparse
import math
import pathlib
import random
import re
import subprocess
import sys

FACES = "3 2 1 0 -1 4 5 6 7 -1 0 1 5 4 -1 1 2 6 5 -1 2 3 7 6 -1 3 0 4 7 -1"
FAR = 300  # mm, beyond everything else on the board

BOARD = """(kicad_pcb (version 20240108) (generator "netloom") (general (thickness 1.6)) (paper "A4")
  (layers (0 "F.Cu" signal) (31 "B.Cu" signal) (44 "Edge.Cuts" user)) (net 0 "")
  (footprint "test:M" (layer "F.Cu") (at 100 100)
    (pad "1" smd rect (at 0 0) (size 2 2) (layers "F.Cu"))%s)
  (gr_rect (start 90 90) (end 110 110) (stroke (width 0.1) (type solid)) (fill none) (layer "Edge.Cuts")))
"""


def vector(low, high):
    return " ".join("%.3f" % random.uniform(low, high) for _ in range(3))


def turn():
    axis = [random.gauss(0, 1) for _ in range(3)]
    size = math.hypot(*axis)
    return " ".join("%.7f" % (a / size) for a in axis) + " %.4f" % random.uniform(-3, 3)


def cube():
    x, y, z = (round(random.uniform(-2, 2), 2) for _ in range(3))
    points = ["%g %g %g" % (x + a, y + b, z + c) for c in (0, 1) for a, b in ((0, 0), (1, 0), (1, 1), (0, 1))]
    return ("Shape { appearance Appearance { material Material { diffuseColor %s } } geometry IndexedFaceSet { "
            "coord Coordinate { point [ %s ] } coordIndex [ %s ] } }" % (vector(0, 1), ", ".join(points), FACES))


def transform(depth):
    fields = ["children [ %s ]" % " ".join(node(depth + 1) for _ in range(random.randint(1, 3)))]

    for chance, name, value in ((.6, "translation", lambda: vector(-5, 5)), (.5, "rotation", turn),
                                (.35, "scale", lambda: vector(.4, 2.5)), (.2, "center", lambda: vector(-2, 2)),
                                (.15, "scaleOrientation", turn)):
        if random.random() < chance:
            fields.append("%s %s" % (name, value()))

    random.shuffle(fields)  # KiCad's rule for the unit goes by the order
    return "Transform { %s }" % " ".join(fields)


def node(depth):
    r = random.random()

    if depth > 3 or r < .4:
        return cube()

    if r < .85:
        return transform(depth)

    return "Group { children [ %s ] }" % " ".join(node(depth + 1) for _ in range(2))


def measure(kpcli, path):
    """Volume and the corner with the largest coordinates."""
    out = subprocess.run([kpcli, "libpack", "checkmesh", str(path)], capture_output=True, text=True).stdout
    m = re.search(r"volume=(\S+) box=(.*)", out)
    return float(m[1]), [float(v) for v in m[2].split()[3:]]


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--kicad-cli", required=True)
    p.add_argument("--kpcli", required=True)
    p.add_argument("--work", required=True, type=pathlib.Path)
    p.add_argument("--count", type=int, default=60)
    p.add_argument("--seed", type=int, default=7)
    a = p.parse_args()
    random.seed(a.seed)
    a.work.mkdir(parents=True, exist_ok=True)

    def scene(name, model):
        board, out = a.work / (name + ".kicad_pcb"), a.work / (name + ".scene.wrl")
        board.write_text(BOARD % model, encoding="utf-8")
        subprocess.run([a.kicad_cli, "pcb", "export", "vrml", "-f", "--units", "mm", "-o", str(out), str(board)],
                       capture_output=True, check=True)
        return measure(a.kpcli, out)

    empty = scene("empty", "")[0]
    origin, bad = None, 0

    for i in range(a.count):
        name = "r%03d" % i
        path = a.work / (name + ".wrl")
        path.write_text("#VRML V2.0 utf8\n" + "\n".join(node(0) for _ in range(random.randint(1, 3))) + "\n")
        volume, corner = scene(name, '\n    (model "${KIPRJMOD}/%s.wrl" (offset (xyz %d %d %d)) (scale (xyz 1 1 1)) '
                                     '(rotate (xyz 0 0 0)))' % (name, FAR, FAR, FAR))
        ours, top = measure(a.kpcli, path)
        shift = [c - t for c, t in zip(corner, top)]
        origin = origin or shift
        off = max(abs(s - o) for s, o in zip(shift, origin))

        if off > 0.01 or abs(volume - empty - ours) > 0.02 + ours * 0.001:
            bad += 1
            print("%s: volume %.3f, KiCad %.3f; corner off by %.4f mm" % (path, ours, volume - empty, off))

    print("files %d, different %d" % (a.count, bad))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
