"""Direct current in the copper of a net (kpcli flow, core/src/copper_flow.*) against a second
calculation that shares nothing with it: KiCad's pcbnew gives the copper, the pads and the holes,
and linear triangles (scipy's Delaunay and sparse solver) take the place of the square cells.

  python flow_check.py --kpcli <kpcli> [--count N] [--seed N] [--boards FILE ...]

Needs numpy, scipy and shapely; KiCad's own python is started for the copper. Nets, the pad the
current comes from and the pads it goes to are drawn at random. Pads with a current are one piece
of metal through the board, walls of holes are resistors between the layers, as in kpcli.
"""

import argparse
import json
import math
import pathlib
import random
import re
import subprocess
import sys
import tempfile

import numpy as np
import scipy.sparse as sp
import scipy.sparse.csgraph as csgraph
import scipy.sparse.linalg as spl
import shapely
from scipy.spatial import Delaunay

KICAD = pathlib.Path("C:/Program Files/KiCad/10.0")
SAMPLES = pathlib.Path(__file__).resolve().parents[2] / "samples"
RHO, PLATING = 1.72e-5, 0.02

DUMP = r"""
import json, sys, wx
wx.Log.SetActiveTarget(wx.LogStderr())
import pcbnew
b = pcbnew.LoadBoard(sys.argv[1])
layers = [l for l in b.GetEnabledLayers().CuStack()]
mm = lambda v: [v.x / 1e6, v.y / 1e6]
def polys(s):
    out = []
    for i in range(s.OutlineCount()):
        o = s.Outline(i)
        out.append([[mm(o.CPoint(k)) for k in range(o.PointCount())]]
                   + [[mm(s.Hole(i, h).CPoint(k)) for k in range(s.Hole(i, h).PointCount())] for h in range(s.HoleCount(i))])
    return out
nets = {}
def net(item):
    n = nets.setdefault(item.GetNetname(), {"copper": {}, "pads": [], "holes": []})
    return n
name = {l: pcbnew.BOARD.GetStandardLayerName(l) for l in layers}
def add(item, n):
    for l in layers:
        if item.IsOnLayer(l):
            s = n["copper"].setdefault(name[l], pcbnew.SHAPE_POLY_SET())
            item.TransformShapeToPolygon(s, l, 0, 2000, pcbnew.ERROR_INSIDE)
for t in b.GetTracks():
    if not t.GetNetname(): continue
    n = net(t)
    if t.Type() == pcbnew.PCB_VIA_T:
        for l in layers:
            if t.FlashLayer(l):
                s = n["copper"].setdefault(name[l], pcbnew.SHAPE_POLY_SET())
                t.TransformShapeToPolygon(s, l, 0, 2000, pcbnew.ERROR_INSIDE)
        n["holes"].append([mm(t.GetPosition()), t.GetDrillValue() / 1e6, name[t.TopLayer()], name[t.BottomLayer()], -1])
    else:
        add(t, n)
for f in b.GetFootprints():
    for p in f.Pads():
        if not p.GetNetname(): continue
        n = net(p)
        shapes = {}
        for l in layers:
            if p.FlashLayer(l):
                s = pcbnew.SHAPE_POLY_SET()
                p.TransformShapeToPolygon(s, l, 0, 2000, pcbnew.ERROR_INSIDE)
                shapes[name[l]] = polys(s)
                n["copper"].setdefault(name[l], pcbnew.SHAPE_POLY_SET()).Append(s)
        d = p.GetDrillSize()
        n["pads"].append([f.GetReference() + "." + p.GetNumber(), shapes])
        if p.GetAttribute() == pcbnew.PAD_ATTRIB_PTH and d.x > 0:
            n["holes"].append([mm(p.GetPosition()), (d.x + d.y) / 2e6, "F.Cu", "B.Cu", len(n["pads"]) - 1])
for z in b.Zones():
    if z.GetIsRuleArea() or not z.GetNetname(): continue
    for l in layers:
        if z.IsOnLayer(l) and z.HasFilledPolysForLayer(l):
            net(z)["copper"].setdefault(name[l], pcbnew.SHAPE_POLY_SET()).Append(z.GetFilledPolysList(l))
for n in nets.values():
    for l, s in list(n["copper"].items()):
        s.Simplify()
        n["copper"][l] = polys(s)
json.dump({"layers": [name[l] for l in layers], "nets": nets}, open(sys.argv[2], "w"))
"""


def shape(polygons):
    return shapely.union_all([shapely.make_valid(shapely.Polygon(p[0], p[1:])) for p in polygons if len(p[0]) > 2])


def heights(kpcli, board, layers):
    """Middle and thickness of the copper layers (the stackup itself is checked by stackup_compare.py)."""
    text = subprocess.run([kpcli, "stackup", board], capture_output=True, text=True, encoding="utf-8").stdout
    z, out = 0.0, {}

    for line in text.splitlines():
        row = re.search(r"^  (.+?)\s+(copper|core|prepreg)\s+([\d.]+)", line)

        if row:
            t = float(row[3])

            if row[2] == "copper":
                out[row[1].strip()] = (z + t / 2, t)

            z += t

    return out if all(l in out for l in layers) else None


def along(line, step):
    """Points on a closed line, its corners among them."""
    p = np.asarray(line.coords)
    out = []

    for a, b in zip(p[:-1], p[1:]):
        n = max(1, int(math.ceil(np.hypot(*(b - a)) / step)))
        out.append(a + (b - a) * (np.arange(n) / n)[:, None])

    return np.concatenate(out) if out else np.zeros((0, 2))


def solve(net, stack, order, source, loads, nodes):
    """Drop in volts at every load, by finite elements."""
    copper = {l: shape(net["copper"][l]) for l in order if l in net["copper"]}
    copper = {l: c for l, c in copper.items() if not c.is_empty}
    area, edge = sum(c.area for c in copper.values()), sum(c.length for c in copper.values())
    # an even grid inside, twice as fine along the outlines
    step = max(math.sqrt(area / nodes), edge / nodes, 0.02)
    terminal = {p for p in [source] + [l[0] for l in loads]}
    count, rows, cols, vals, fused = 0, [], [], [], []
    hub = {}

    def hubOf(key):
        nonlocal count

        if key not in hub:
            hub[key] = count
            count += 1

        return hub[key]

    for p in terminal:
        hubOf(("pad", p))

    for l, c in copper.items():
        pieces = [along(r, step / 2) for g in shapely.get_parts(c) if g.geom_type == "Polygon" for r in [g.exterior, *g.interiors]]
        zones = [(hubOf(("pad", p)), shape(net["pads"][p][1][l]), None) for p in terminal if l in net["pads"][p][1]]

        for k, (at, drill, first, last, pad) in enumerate(net["holes"]):
            if pad in terminal or not order.index(first) <= order.index(l) <= order.index(last):
                continue

            zones.append((hubOf(("hole", k, l)), shapely.Point(at).buffer(drill / 2, quad_segs=12), None))

        for _, z, _ in zones:
            for g in shapely.get_parts(z):
                r = along(g.exterior, min(step / 2, 0.05))
                pieces.append(r[shapely.contains_xy(c, r[:, 0], r[:, 1])])

                # rings that widen towards the plain grid
                for k in range(1, 7):
                    d = 0.02 * (1.8 ** k)

                    if d < step * 2:
                        for ring in shapely.get_parts(g.buffer(d)):
                            r = along(ring.exterior, d)
                            pieces.append(r[shapely.contains_xy(c, r[:, 0], r[:, 1])])

        x0, y0, x1, y1 = c.bounds
        gx, gy = np.meshgrid(np.arange(x0, x1, step), np.arange(y0, y1, step * 0.866))
        gx = gx + (np.arange(gx.shape[0]) % 2)[:, None] * step / 2
        inner = np.stack([gx.ravel(), gy.ravel()], 1)
        inner = inner[shapely.contains_xy(c, inner[:, 0], inner[:, 1])]
        inner = inner[shapely.distance(c.boundary, shapely.points(inner)) > step / 3]
        points = np.unique(np.round(np.concatenate(pieces + [inner]), 6), axis=0)
        tri = Delaunay(points).simplices
        middle = points[tri].mean(1)
        tri = tri[shapely.contains_xy(c, middle[:, 0], middle[:, 1])]
        p = points[tri]
        e = np.stack([p[:, 2] - p[:, 1], p[:, 0] - p[:, 2], p[:, 1] - p[:, 0]], 1)
        doubled = np.abs(e[:, 0, 0] * e[:, 1, 1] - e[:, 0, 1] * e[:, 1, 0])
        good = doubled > 1e-12
        tri, e, doubled = tri[good], e[good], doubled[good]
        sheet = stack[l][1] / RHO

        for a in range(3):
            for b in range(3):
                rows.append(count + tri[:, a])
                cols.append(count + tri[:, b])
                vals.append(sheet * (e[:, a] * e[:, b]).sum(1) / (2 * doubled))

        for h, z, _ in zones:
            inside = shapely.contains_xy(z.buffer(1e-4), points[:, 0], points[:, 1])
            fused.append((h, count + np.nonzero(inside)[0]))

        count += len(points)

    # the walls of the holes
    for k, (at, drill, first, last, pad) in enumerate(net["holes"]):
        if pad in terminal:
            continue

        on = [l for l in order if ("hole", k, l) in hub]

        for a, b in zip(on[:-1], on[1:]):
            g = math.pi * (drill + PLATING) * PLATING / (RHO * (stack[b][0] - stack[a][0]))
            i, j = hub["hole", k, a], hub["hole", k, b]
            rows.append(np.array([i, j, i, j]))
            cols.append(np.array([i, j, j, i]))
            vals.append(np.array([g, g, -g, -g]))

    join = sp.coo_matrix((np.ones(sum(len(m) for _, m in fused)),
                          (np.concatenate([np.full(len(m), h) for h, m in fused]), np.concatenate([m for _, m in fused]))),
                         shape=(count, count))
    n, group = csgraph.connected_components(join, directed=False)
    a = sp.csr_matrix((np.concatenate(vals), (group[np.concatenate(rows)], group[np.concatenate(cols)])), shape=(n, n))
    _, part = csgraph.connected_components(a, directed=False)
    root = group[hub["pad", source]]
    keep = np.nonzero((part == part[root]) & (np.arange(n) != root))[0]
    current = np.zeros(n)

    for p, amps in loads:
        if part[group[hub["pad", p]]] == part[root]:
            current[group[hub["pad", p]]] += amps

    drop = np.full(n, np.nan)
    drop[root] = 0
    drop[keep] = spl.spsolve(a[keep][:, keep].tocsc(), current[keep])
    return [float(drop[group[hub["pad", p]]]) for p, _ in loads], count


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--kpcli", required=True)
    ap.add_argument("--count", type=int, default=30)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--nodes", type=int, default=40000)
    ap.add_argument("--limit", type=float, default=0.02, help="largest difference, as a part of the largest drop")
    ap.add_argument("--boards", nargs="*", default=[str(SAMPLES / "pic_programmer.kicad_pcb"), str(SAMPLES / "ecc83-pp.kicad_pcb")])
    a = ap.parse_args()
    random.seed(a.seed)
    boards = []

    with tempfile.TemporaryDirectory(prefix="netloom-flow-") as tmp:
        tmp = pathlib.Path(tmp)
        (tmp / "dump.py").write_text(DUMP, encoding="utf-8")

        for k, path in enumerate(a.boards):
            copy, out = tmp / f"b{k}.kicad_pcb", tmp / f"b{k}.json"
            copy.write_bytes(pathlib.Path(path).read_bytes())
            subprocess.run([str(KICAD / "bin/python.exe"), str(tmp / "dump.py"), str(copy), str(out)], check=True, capture_output=True)
            data = json.loads(out.read_text())
            stack = heights(a.kpcli, str(copy), data["layers"])
            names = {}

            for net in data["nets"].values():
                for p, _ in net["pads"]:
                    names[p] = names.get(p, 0) + 1

            nets = [n for n, v in data["nets"].items() if len(v["pads"]) > 1 and all(names[p[0]] == 1 for p in v["pads"])]

            if not stack or not nets:
                print(f"{path}: left out ({'no net' if stack else 'stackup not read'})")
                continue

            boards.append((path, str(copy), data, stack, nets))

        done, bad, worst = 0, 0, 0.0

        while done < a.count and boards:
            path, copy, data, stack, nets = random.choice(boards)
            name = random.choice(nets)
            net = data["nets"][name]
            pads = random.sample(range(len(net["pads"])), min(len(net["pads"]), random.randint(2, 4)))
            loads = [(p, round(random.uniform(0.1, 3), 2)) for p in pads[1:]]
            ours = subprocess.run([a.kpcli, "flow", copy, name, "from=" + net["pads"][pads[0]][0],
                                   "to=" + ",".join(f"{net['pads'][p][0]}:{i}" for p, i in loads)],
                                  capture_output=True, text=True, encoding="utf-8")
            got = [float(m[1]) / 1e3 if m[1] else math.nan for m in re.finditer(r" A (?:drop ([\d.]+) mV|not connected)", ours.stdout)]
            want, size = solve(net, stack, data["layers"], pads[0], loads, a.nodes)
            done += 1

            if ours.stdout.startswith("refused: No copper leads"):
                got = [math.nan] * len(loads)

            most = max([w for w in want if w == w], default=0)
            wrong = len(got) != len(want) or any((g == g) != (w == w) for g, w in zip(got, want))
            off = 0.0 if wrong or most <= 0 else max(abs(g - w) for g, w in zip(got, want) if w == w) / most
            worst = max(worst, off)
            wrong |= off > a.limit
            bad += wrong
            print(f"{'WRONG ' if wrong else ''}{pathlib.Path(path).stem} {name} {off * 100:.2f}% largest {most * 1e3:.3f} mV, "
                  f"{size} points, {ours.stderr.strip()}", flush=True)

            if wrong:
                print("   ", [(net["pads"][p][0], i) for p, i in [(pads[0], 0)] + loads], got, want, ours.stdout[:200])

    print(f"{done - bad} of {done} agree, the largest difference {worst * 100:.2f}%")
    return 1 if bad or not done else 0


if __name__ == "__main__":
    sys.exit(main())
