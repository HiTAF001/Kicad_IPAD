#!/usr/bin/env python3
"""A picture as a footprint (core/src/picture.cpp) read by KiCad 10, laid over the picture it came from.

Random pictures (letters, rings, thin lines, speckled and slanted shapes, smooth and plain black and white,
dark and light side) go through `kpcli picture`; pcbnew loads the footprint and its polygons are drawn at the
size of the picture. They have to cover the same pixels: what differs may lie only on the edges. No polygon
may cross itself (but for the slits to its holes), and KiCad has to find the wanted width.

Needs KiCad's python.exe:
  "C:/Program Files/KiCad/10.0/bin/python.exe" tools/oracle/picture_check.py --kpcli build/kpcli.exe [--count 30] [--seed 1]
"""
import argparse
import math
import pathlib
import random
import subprocess
import sys
import tempfile

import numpy as np
from PIL import Image, ImageDraw, ImageFont

import wx

wx.Log.SetActiveTarget(wx.LogStderr())  # no window of its own
import pcbnew  # noqa: E402

LETTERS = "ABDOPQRabdegopq0468&@%#$€ß"
FONTS = ["arialbd.ttf", "times.ttf", "georgiab.ttf", "consola.ttf"]


def make(size):
    """Grey picture, dark on light; four times as fine first, so that the edges can be smooth."""
    w, h = size
    big = Image.new("L", (w * 4, h * 4), 255)
    d = ImageDraw.Draw(big)

    for _ in range(random.randint(2, 7)):
        x, y = random.uniform(0, w * 4), random.uniform(0, h * 4)
        r = random.uniform(0.05, 0.4) * min(w, h) * 4
        kind = random.randrange(5)
        colour = random.choice([0, 0, 0, 255])

        if kind == 0:
            font = ImageFont.truetype("C:/Windows/Fonts/" + random.choice(FONTS), int(2 * r) + 20)
            d.text((x - r, y - r), random.choice(LETTERS) + random.choice(LETTERS), colour, font=font)
        elif kind == 1:
            d.ellipse((x - r, y - r, x + r, y + r), fill=colour)
            d.ellipse((x - r * 0.6, y - r * 0.6, x + r * 0.6, y + r * 0.6), fill=255 - colour)
        elif kind == 2:
            a = random.uniform(0, math.pi)
            d.line((x - r * math.cos(a), y - r * math.sin(a), x + r * math.cos(a), y + r * math.sin(a)), fill=colour,
                   width=random.randint(6, 40))
        elif kind == 3:
            points = [(x + r * random.uniform(0.3, 1) * math.cos(k / 7 * 2 * math.pi),
                       y + r * random.uniform(0.3, 1) * math.sin(k / 7 * 2 * math.pi)) for k in range(7)]
            d.polygon(points, fill=colour)
        else:
            d.rectangle((x - r, y - r / 3, x + r, y + r / 3), fill=colour)

    if random.random() < 0.5:
        return big.resize((w, h), Image.LANCZOS)  # smooth edges

    small = big.resize((w, h), Image.NEAREST)  # plain black and white

    if random.random() < 0.4:  # specks, single pixels that meet at their corners
        pixels = small.load()

        for _ in range(w * h // 60):
            x, y = random.randrange(w), random.randrange(h)
            pixels[x, y] = 255 - pixels[x, y]

    return small


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--kpcli", required=True)
    ap.add_argument("--count", type=int, default=30)
    ap.add_argument("--seed", type=int, default=1)
    opt = ap.parse_args()
    random.seed(opt.seed)
    bad = 0
    worst = 0.0
    work = pathlib.Path(tempfile.mkdtemp(prefix="netloom-picture-"))
    lib = work / "p.pretty"
    lib.mkdir()

    for n in range(opt.count):
        w, h = random.randint(40, 500), random.randint(40, 500)
        image = make((w, h))
        threshold, invert, width = random.randint(60, 200), random.randrange(2), round(random.uniform(max(3, w * 0.02), 80), 2)
        layers = random.choice(["F.SilkS", "F.Cu", "F.Cu,F.Mask", "F.Fab"])
        image.save(work / "in.pgm")
        grey = np.asarray(image, dtype=int)
        dark = grey >= threshold if invert else grey < threshold
        done = subprocess.run([opt.kpcli, "picture", str(work / "in.pgm"), str(lib / f"P{n}.kicad_mod"), f"width={width}",
                               f"threshold={threshold}", f"invert={invert}", "speck=0", f"layer={layers}", f"name=P{n}"],
                              capture_output=True, encoding="utf-8", errors="replace")

        if done.returncode:
            if dark.any():
                bad += 1
                print(f"{n}: {done.stderr.strip()}")

            continue

        height = float(done.stdout.split()[6])
        x0, y0, x1, y1 = map(float, done.stdout.split()[-4:])
        footprint = pcbnew.FootprintLoad(str(lib), f"P{n}")
        faults = []
        shapes = {}

        for item in footprint.GraphicalItems():
            shapes.setdefault(item.GetLayerName(), []).append(item.GetPolyShape())

        if len(shapes) != len(layers.split(",")):
            faults.append(f"layers {list(shapes)}")

        first = next(iter(shapes.values()))
        xs = [p.x for poly in first for p in poly.Outline(0).CPoints()]
        ys = [p.y for poly in first for p in poly.Outline(0).CPoints()]

        if abs((max(xs) - min(xs)) / 1e6 - width) > 0.003 or abs((max(ys) - min(ys)) / 1e6 - height) > 0.003:
            faults.append(f"size {(max(xs) - min(xs)) / 1e6:.3f} x {(max(ys) - min(ys)) / 1e6:.3f}, not {width} x {height}")

        fine = 4
        drawn = Image.new("L", (w * fine, h * fine), 0)
        pen = ImageDraw.Draw(drawn)
        scale = (x1 - x0) / width

        for poly in first:
            # KiCad calls the slit to a hole a crossing: then the polygon has to come apart into one piece
            # of the same area
            outline = poly.Outline(0)
            whole = pcbnew.SHAPE_POLY_SET(poly)
            whole.Simplify()

            if whole.OutlineCount() != 1 or abs(whole.Area() - abs(outline.Area())) > 1e-6 * whole.Area() + 1e6:
                faults.append("a polygon crosses itself")
            elif whole.HoleCount(0) == 0 and poly.IsSelfIntersecting():
                faults.append("a polygon without holes crosses itself")

            line = [(((p.x / 1e6) * scale + (x0 + x1) / 2 + 0.5) * fine - 0.5, ((p.y / 1e6) * scale + (y0 + y1) / 2 + 0.5) * fine - 0.5)
                    for p in poly.Outline(0).CPoints()]
            pen.polygon(line, fill=255)

        cover = np.asarray(drawn, dtype=float).reshape(h, fine, w, fine).mean(axis=(1, 3)) / 255
        wrong = (cover > 0.5) != dark
        # a pixel is on an edge when one of its neighbours is not like it
        padded = np.pad(dark, 1, mode="constant", constant_values=False)
        same = np.ones_like(dark)

        for dy, dx in ((0, 1), (1, 0), (0, -1), (-1, 0), (1, 1), (1, -1), (-1, 1), (-1, -1)):
            same &= padded[1 + dy:h + 1 + dy, 1 + dx:w + 1 + dx] == dark

        inner = int((wrong & same).sum())
        edges = max(int((~same).sum()), 1)
        share = float(wrong.sum()) / edges
        worst = max(worst, share)

        if inner:
            faults.append(f"{inner} pixels away from the edges")

        # a pixel on an edge is dark by its middle here, by its cover there
        if share > 0.25:
            faults.append(f"{share:.1%} of the pixels on the edges")

        if faults:
            bad += 1
            print(f"{n}: {w} x {h} threshold {threshold} invert {invert} {done.stdout.strip()}: {'; '.join(sorted(set(faults)))}")
            image.save(work / f"bad{n}.png")
            drawn.save(work / f"bad{n}-drawn.png")

    print(f"{opt.count - bad} of {opt.count} the same; at most {worst:.1%} of the pixels on the edges fall on the other side ({work})")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
