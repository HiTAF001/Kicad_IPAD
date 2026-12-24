#!/usr/bin/env python3
# Netloom - PCB design for iPad
# Copyright (C) 2026 Fatih Yenigün
# SPDX-License-Identifier: GPL-3.0-or-later
"""Differential pair routing (core/src/pair_route.h) against KiCad's DRC.

Random boards with 12 pairs each: two pads per end, 0.5 to 2.54 mm apart, in all eight directions; some begin on
tracks of the back layer (two vias), some end in free space, some have another net's track beside them, and some
have P and N swapped at the far end: those are refused unless there is a way round. "kpcli edit ... pair" draws them all; KiCad 10 checks
the board before and after with a net class per pair (its width, gap and clearance).

A pair the router called clean (close=0 shorts=0) must not have a new clearance, short, crossing, hole, width or
pair gap violation, must connect its pads, and its two tracks must keep the gap everywhere.

  python tools/oracle/pair_route_check.py --kpcli build/kpcli --kicad-cli "C:/.../kicad-cli.exe" --work DIR
         [--boards 6] [--seed 1] [--only BOARD CELL]
"""

import argparse
import json
import math
import os
import random
import re
import subprocess
import sys
import uuid

BAD = {"clearance", "shorting_items", "tracks_crossing", "hole_clearance", "hole_to_hole",
       "diff_pair_gap_out_of_range", "track_width", "drill_out_of_range", "annular_width"}
CELL = 34.0


def turned(v, degrees):
    a = math.radians(degrees)
    return (v[0] * math.cos(a) - v[1] * math.sin(a), v[0] * math.sin(a) + v[1] * math.cos(a))


def make_cell(rng, i):
    """Two ends some 16 mm apart. Each leaves (or enters) within 45 degrees of the way to the other one."""
    centre = ((i % 4 + 0.5) * CELL, (i // 4 + 0.5) * CELL)
    kind = ["pads", "back", "pads", "beside", "swapped", "free"][i % 6]
    c = {"id": i, "kind": kind, "p": f"CELL{i}_P", "n": f"CELL{i}_N", "pads": [], "tracks": []}
    c["width"], c["gap"] = round(rng.uniform(.12, .3), 3), round(rng.uniform(.12, .3), 3)
    c["clearance"] = round(rng.uniform(.15, .2), 3)
    way = rng.randrange(8) * 45 + rng.uniform(-15, 15)
    ahead = turned((1, 0), way)
    ends = []

    for sign in (-1, 1):
        middle = (centre[0] + sign * 8 * ahead[0], centre[1] + sign * 8 * ahead[1])
        pitch = rng.uniform(.5, 2.54)
        travel = 45 * round(way / 45) + rng.choice([-45, 0, 0, 45])
        side = turned((0, 1), travel)
        flip = -1 if kind == "swapped" and sign > 0 else 1
        ends.append((middle, travel, pitch))

        if kind == "free" and sign > 0:
            continue

        for net, s in ((c["p"], flip), (c["n"], -flip)):
            at = (middle[0] + s * side[0] * pitch / 2, middle[1] + s * side[1] * pitch / 2)

            if kind == "back" and sign < 0:
                back = turned((-4, 0), travel)
                c["tracks"].append((at[0] + back[0], at[1] + back[1], at[0], at[1], c["width"], "B.Cu", net))
            else:
                across = min(rng.uniform(.25, 1.0), pitch - .22)
                c["pads"].append((at[0], at[1], rng.uniform(.4, 1.6), across, -travel % 360, net))

    a, b = ends[0][0], ends[1][0]
    c["stroke"] = [a]

    for k in range(rng.randint(8, 24)):
        t = (k + 1) / 25
        wave = 1.2 * math.sin(3 * t * math.pi) * rng.uniform(.6, 1.4)
        c["stroke"].append((a[0] + (b[0] - a[0]) * t - ahead[1] * wave, a[1] + (b[1] - a[1]) * t + ahead[0] * wave))

    c["stroke"].append(b)

    if kind == "beside":
        off = rng.choice([-1, 1]) * rng.uniform(.8, 2.0)
        o = (centre[0] - ahead[1] * off, centre[1] + ahead[0] * off)
        c["tracks"].append((o[0] - 4 * ahead[0], o[1] - 4 * ahead[1], o[0] + 4 * ahead[0], o[1] + 4 * ahead[1], .2,
                            "F.Cu", f"OTHER{i}"))

    return c


def write_board(path, cells):
    nets = sorted({p[5] for c in cells for p in c["pads"]} | {t[6] for c in cells for t in c["tracks"]})
    number = {n: i + 1 for i, n in enumerate(nets)}
    count = [0]

    def uid():
        count[0] += 1
        return f'(uuid "{uuid.uuid5(uuid.NAMESPACE_OID, os.path.basename(path) + str(count[0]))}")'

    out = ['(kicad_pcb (version 20241229) (generator "netloom_test") (generator_version "9.0")',
           ' (general (thickness 1.6)) (paper "A3")',
           ' (layers (0 "F.Cu" signal) (2 "B.Cu" signal) (5 "F.SilkS" user) (7 "B.SilkS" user) (1 "F.Mask" user)'
           ' (3 "B.Mask" user) (25 "Edge.Cuts" user))', ' (setup)', ' (net 0 "")']
    out += [f' (net {i} "{n}")' for n, i in number.items()]

    for c in cells:
        for x, y, w, h, rot, net in c["pads"]:
            out.append(f' (footprint "t:P" (layer "F.Cu") {uid()} (at {x:.4f} {y:.4f} {rot}) (attr smd)'
                       f' (pad "1" smd rect (at 0 0 {rot}) (size {w:.4f} {h:.4f}) (layers "F.Cu" "F.Mask")'
                       f' (net {number[net]} "{net}") {uid()}))')

        for x1, y1, x2, y2, w, layer, net in c["tracks"]:
            out.append(f' (segment (start {x1:.4f} {y1:.4f}) (end {x2:.4f} {y2:.4f}) (width {w}) (layer "{layer}")'
                       f' (net {number[net]}) {uid()})')

    out.append(f' (gr_rect (start -5 -5) (end {4 * CELL + 5} {3 * CELL + 5}) (stroke (width 0.1) (type default))'
               f' (fill no) (layer "Edge.Cuts") {uid()})')

    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(out + [")"]) + "\n")

    return {str(i): n for n, i in number.items()}


def write_project(path, cells):
    classes = [{"name": "Default", "clearance": .15, "track_width": .2, "diff_pair_gap": .2, "diff_pair_width": .2,
                "via_diameter": .6, "via_drill": .3, "priority": 2147483647}]
    patterns = []

    for c in cells:
        name = f"Pair{c['id']}"
        classes.append({"name": name, "clearance": c["clearance"], "track_width": c["width"], "priority": c["id"],
                        "diff_pair_gap": c["gap"], "diff_pair_width": c["width"], "via_diameter": .6, "via_drill": .3})
        patterns += [{"netclass": name, "pattern": c["p"]}, {"netclass": name, "pattern": c["n"]}]

    rules = {"min_clearance": 0.0, "min_track_width": 0.0, "min_via_annular_width": .1, "min_hole_to_hole": .25}
    project = {"board": {"design_settings": {"rules": rules}}, "meta": {"version": 3},
               "net_settings": {"classes": classes, "netclass_patterns": patterns, "meta": {"version": 4}}}

    with open(path, "w", encoding="utf-8") as f:
        json.dump(project, f)


def drc(cli, board):
    report = board + ".json"

    if os.path.exists(report):
        os.remove(report)

    p = subprocess.run([cli, "pcb", "drc", "--format", "json", "--severity-all", "--output", report, board],
                       capture_output=True, text=True, encoding="utf-8", errors="replace")

    if not os.path.exists(report):
        sys.exit(f"KiCad wrote no report for {board}: {p.stdout} {p.stderr}")

    with open(report, encoding="utf-8") as f:
        return json.load(f)


def distance(a, b):
    """Between two segments (x1, y1, x2, y2)."""
    def cross(o, p, q):
        return (p[0] - o[0]) * (q[1] - o[1]) - (p[1] - o[1]) * (q[0] - o[0])

    def point(p, s):
        dx, dy = s[2] - s[0], s[3] - s[1]
        l2 = dx * dx + dy * dy
        t = max(0, min(1, ((p[0] - s[0]) * dx + (p[1] - s[1]) * dy) / l2)) if l2 else 0
        return math.hypot(p[0] - s[0] - t * dx, p[1] - s[1] - t * dy)

    a0, a1, b0, b1 = a[:2], a[2:], b[:2], b[2:]

    if cross(a0, a1, b0) * cross(a0, a1, b1) < 0 and cross(b0, b1, a0) * cross(b0, b1, a1) < 0:
        return 0.0

    return min(point(a0, b), point(a1, b), point(b0, a), point(b1, a))


def tracks_of(path, names):
    """Per net and layer: the segments of a board file."""
    found = {}

    with open(path, encoding="utf-8") as f:
        text = f.read()

    for m in re.finditer(r'\(segment\b(.*?)\(uuid', text, re.S):
        s = m.group(1)
        at = [float(v) for k in ("start", "end") for v in re.search(rf'\({k} ([-\d.]+) ([-\d.]+)\)', s).groups()]
        net = re.search(r'\(net "?([^")]+)"?\)', s).group(1)
        layer = re.search(r'\(layer "([^"]+)"\)', s).group(1)
        found.setdefault((names.get(net, net), layer), []).append(at)

    return found


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--kpcli", required=True)
    ap.add_argument("--kicad-cli", required=True)
    ap.add_argument("--work", required=True)
    ap.add_argument("--boards", type=int, default=6)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--only", nargs=2, type=int, metavar=("BOARD", "CELL"))
    args = ap.parse_args()
    os.makedirs(args.work, exist_ok=True)
    total = {"drawn": 0, "clean": 0, "warned": 0, "refused": 0, "refused as expected": 0}
    problems, reasons = [], {}

    for number in range(args.boards):
        rng = random.Random(args.seed * 1000 + number)
        cells = [make_cell(rng, i) for i in range(12)]

        if args.only:
            if number != args.only[0]:
                continue

            cells = [c for c in cells if c["id"] == args.only[1]]

        before, after = (os.path.join(args.work, f"pair{number}{s}.kicad_pcb") for s in ("", "_out"))
        names = write_board(before, cells)

        for board in (before, after):
            write_project(board.replace(".kicad_pcb", ".kicad_pro"), cells)

        call = [args.kpcli, "edit", before, after]

        for c in cells:
            call += ["pair", "F.Cu", str(c["width"]), str(c["gap"]), str(c["clearance"]), str(len(c["stroke"]))]
            call += [f"{v:.5f}" for p in c["stroke"] for v in p]

        said = subprocess.run(call, capture_output=True, text=True, encoding="utf-8", errors="replace")
        answers = re.split(r"^route ", said.stdout, flags=re.M)[1:]

        if len(answers) != len(cells):
            sys.exit(f"board {number}: {len(answers)} answers for {len(cells)} pairs\n{said.stdout}{said.stderr}")

        old = {json.dumps(v, sort_keys=True) for v in drc(args.kicad_cli, before)["violations"]}
        report = drc(args.kicad_cli, after)
        tracks = tracks_of(after, names)

        for c, answer in zip(cells, answers):
            where = f"board {number} cell {c['id']} ({c['kind']}, width {c['width']}, gap {c['gap']}, " \
                    f"clearance {c['clearance']})"
            message = re.search(r"msg='(.*)'", answer).group(1)
            drawn = "commit: ok" in answer
            clean = drawn and "shorts=0 close=0" in answer

            if c["kind"] == "swapped" and not drawn:
                total["refused as expected"] += 1
                continue

            if not drawn:
                total["refused"] += 1
                reasons[message] = reasons.get(message, 0) + 1
                continue

            total["drawn"] += 1
            total["clean" if clean else "warned"] += 1

            if not clean:
                continue

            def mine(item):
                return any(f"[{n}]" in i["description"] for i in item["items"] for n in (c["p"], c["n"]))

            for v in report["violations"]:
                if v["type"] in BAD and mine(v) and json.dumps(v, sort_keys=True) not in old:
                    problems.append(f"{where}: {v['type']}: {v['description']}")

            if c["kind"] not in ("free", "back") and any(mine(u) for u in report["unconnected_items"]):
                problems.append(f"{where}: still unconnected")

            for layer in ("F.Cu", "B.Cu"):
                near = min((distance(s, t) for s in tracks.get((c["p"], layer), [])
                            for t in tracks.get((c["n"], layer), [])), default=9e9) - c["width"]

                if near < min(c["gap"], c["clearance"]) - .001:
                    problems.append(f"{where}: the tracks are {near:.4f} mm apart on {layer}")

    worked = total["drawn"] + total["refused"]

    if worked and total["refused"] > worked / 4:
        problems.append(f"{total['refused']} of {worked} pairs were refused")

    for p in problems:
        print(p)

    for text, n in sorted(reasons.items(), key=lambda r: -r[1]):
        print(f"refused {n} x: {text}")

    print(f"{args.boards} boards: " + ", ".join(f"{v} {k}" for k, v in total.items()) + f", {len(problems)} problems")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
