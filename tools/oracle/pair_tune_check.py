#!/usr/bin/env python3
# Netloom - PCB design for iPad
# Copyright (C) 2026 Fatih Yenigün
# SPDX-License-Identifier: GPL-3.0-or-later
"""Length tuning of differential pairs (core/src/tune.h, YH2) against KiCad 10. Run with KiCad's python.exe.

  pair_tune_check.py --kpcli build/kpcli.exe --work DIR [--boards 6] [--seed 1]
  pair_tune_check.py --kpcli build/kpcli.exe --work DIR --patterns board.kicad_pcb ... [--count 25] [--net TEXT]

Random boards with a pair per cell (straight, with corners, turned by 45 degrees, with vias at the ends, obstacles
beside it, unequal tracks). `kpcli edit ... tuneskew` makes both tracks equally long, `tunepair` makes both longer
together, one after the other in some cells. KiCad's DRC with length and skew rules for exactly the wanted values must
then find nothing: neither these rules (2 um) nor clearance, crossing, gap of the pair, loose ends or new items of any
other kind. pcbnew reads every pattern with all its tracks and keeps it when it saves the board. At the end the
patterns are taken out: every net is as long as before.

--patterns: the pair patterns that KiCad made (jetson, cm5): each is tuned to its own length again, and taken out.
"""

import argparse
import json
import math
import os
import random
import re
import shutil
import subprocess
import sys
import uuid
from collections import Counter
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from tune_check import CLI, items, patterns, run, pcbnew  # noqa: E402

CELL = 26.0


class Board:
    def __init__(self, rng):
        self.rng, self.nets, self.items, self.count = rng, [], [], rng.randrange(1 << 30)

    def uid(self):
        self.count += 1
        return f'(uuid "{uuid.uuid5(uuid.NAMESPACE_OID, str(self.count))}")'

    def net(self, name):
        if name not in self.nets:
            self.nets.append(name)

        return self.nets.index(name) + 1

    def track(self, net, points, width, layer="F.Cu"):
        for (x1, y1), (x2, y2) in zip(points, points[1:]):
            self.items.append(f'(segment (start {x1:.6f} {y1:.6f}) (end {x2:.6f} {y2:.6f}) (width {width})'
                              f' (layer "{layer}") (net {self.net(net)}) {self.uid()})')

    def via(self, net, p, size=.5):
        self.items.append(f'(via (at {p[0]:.6f} {p[1]:.6f}) (size {size}) (drill 0.25) (layers "F.Cu" "B.Cu")'
                          f' (net {self.net(net)}) {self.uid()})')

    def pad(self, net, p, size=.3):
        self.items.append(f'(footprint "t:P" (layer "F.Cu") {self.uid()} (at {p[0]:.6f} {p[1]:.6f}) (pad "1" smd circle'
                          f' (at 0 0) (size {size} {size}) (layers "F.Cu") (net {self.net(net)} "{net}") {self.uid()}))')

    def text(self, size):
        head = ['(kicad_pcb (version 20241229) (generator "netloom_test") (generator_version "9.0")',
                '(general (thickness 1.6) (legacy_teardrops no)) (paper "A2")',
                '(layers (0 "F.Cu" signal) (2 "B.Cu" signal) (5 "F.SilkS" user) (7 "B.SilkS" user) (1 "F.Mask" user)'
                ' (3 "B.Mask" user) (25 "Edge.Cuts" user))', '(setup) (net 0 "")']
        head += [f'(net {i + 1} "{n}")' for i, n in enumerate(self.nets)]
        edge = f'(gr_rect (start 0 0) (end {size[0]} {size[1]}) (stroke (width 0.1) (type default)) (fill no)' \
               f' (layer "Edge.Cuts") {self.uid()})'
        return "\n\t".join(head + self.items + [edge]) + ")\n"


def offset(line, d):
    """The polyline beside a line, with mitred corners."""
    def move(a, b):
        l = math.dist(a, b)
        n = (-(b[1] - a[1]) / l * d, (b[0] - a[0]) / l * d)
        return (a[0] + n[0], a[1] + n[1]), (b[0] + n[0], b[1] + n[1])

    segs = [move(a, b) for a, b in zip(line, line[1:])]
    out = [segs[0][0]]

    for (a, b), (c, e) in zip(segs, segs[1:]):
        r, s = (b[0] - a[0], b[1] - a[1]), (e[0] - c[0], e[1] - c[1])
        t = ((c[0] - a[0]) * s[1] - (c[1] - a[1]) * s[0]) / (r[0] * s[1] - r[1] * s[0])
        out.append((a[0] + r[0] * t, a[1] + r[1] * t))

    return out + [segs[-1][1]]


def make(rng, path):
    """A board of 12 cells; per cell (nets, what to do, the wanted lengths)."""
    b, jobs = Board(rng), []

    for cell in range(12):
        ox, oy = (cell % 4) * CELL + 3, (cell // 4) * CELL + 3
        width, gap = rng.choice([.1, .15, .2]), rng.choice([.15, .2, .25])
        half = (width + gap) / 2
        kind = rng.choice(["straight", "corners", "slanted", "zigzag"])
        line = {"straight": [(1, 10), (19, 10)],
                "corners": [(1, 6), (8, 6), (12, 10), (19, 10)],
                "slanted": [(3, 3), (17, 17)],
                "zigzag": [(1, 4), (10, 4), (14, 8), (14, 19)]}[kind]
        turn = rng.randrange(4)

        for _ in range(turn):
            line = [(20 - y, x) for x, y in line]

        line = [(x + ox, y + oy) for x, y in line]
        name = f"/P{cell}"
        sides = [offset(line, -half), offset(line, half)]

        # unequal: one track ends in a dog-leg away from the other
        uneven = rng.choice([0, 0, .3, 1.1])

        for mark, pts, sign in (("_P", sides[0], -1), ("_N", sides[1], 1)):
            pts = list(pts)

            if uneven and mark == "_P":
                a, z = pts[-2], pts[-1]
                l = math.dist(a, z)
                u = ((z[0] - a[0]) / l, (z[1] - a[1]) / l)
                n = (-u[1] * sign, u[0] * sign)
                p1 = (z[0] + u[0] * .3, z[1] + u[1] * .3)
                pts += [p1, (p1[0] + n[0] * uneven, p1[1] + n[1] * uneven)]

            b.track(name + mark, pts, width)

            b.pad(name + mark, pts[0], width)
            b.pad(name + mark, pts[-1], width)

        for _ in range(rng.randrange(4)):
            # copper of other nets near the pair, but not on it
            for _ in range(50):
                p = (ox + rng.uniform(1, 19), oy + rng.uniform(1, 19))
                room = min(segment(p, q, r) for s in sides for q, r in zip(s, s[1:]))

                if room > width / 2 + .25 + .35 and math.dist(p, line[-1]) > 2.5:
                    b.via(f"OTHER{cell}", p)
                    break

        jobs.append({"net": name, "kind": kind, "uneven": uneven,
                     "do": rng.choice(["skew", "pair", "both"]) if uneven else "pair",
                     "more": round(rng.uniform(1.2, 9), 4)})

    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write(b.text((4 * CELL + 2, 3 * CELL + 2)))

    return jobs


def segment(p, a, b):
    l2 = (b[0] - a[0]) ** 2 + (b[1] - a[1]) ** 2
    t = max(0, min(1, ((p[0] - a[0]) * (b[0] - a[0]) + (p[1] - a[1]) * (b[1] - a[1])) / l2)) if l2 else 0
    return math.dist(p, (a[0] + t * (b[0] - a[0]), a[1] + t * (b[1] - a[1])))


def project():
    cls = [{"name": "Default", "clearance": .15, "track_width": .2, "via_diameter": .5, "via_drill": .25,
            "diff_pair_gap": .15, "diff_pair_width": .2, "priority": 2147483647}]
    return json.dumps({"board": {"design_settings": {"rules": {"min_clearance": 0.0, "min_track_width": 0.05,
                                                               "min_through_hole_diameter": 0.2, "min_via_diameter": 0.4,
                                                               "min_via_annular_width": 0.05}}},
                       "meta": {"version": 3}, "net_settings": {"classes": cls, "meta": {"version": 4}}})


def lengths(kpcli, path):
    out = run(kpcli, "lengths", path).stdout
    return {l.split("\t")[1]: float(l.split(" ")[0]) for l in out.splitlines() if "\t" in l}


def longest(path, net):
    own = [i for i in items(path) if i[2] == net and i[0] == "segment"]
    return max(own, key=lambda i: i[4])[1]


def violations(path):
    report = path[:-10] + ".json"
    run(CLI, "pcb", "drc", "--format", "json", "--severity-all", "--output", report, path)

    with open(report, encoding="utf-8") as f:
        d = json.load(f)

    out = [(v["type"], v["description"], " | ".join(i["description"] for i in v["items"])) for v in d["violations"]]
    return out + [("unconnected", "", " | ".join(i["description"] for i in v["items"])) for v in d["unconnected_items"]]


def board(args, number):
    rng = random.Random(args.seed * 1000 + number)
    work = os.path.join(args.work, f"b{number}")
    os.makedirs(work, exist_ok=True)
    cur, before = os.path.join(work, "after.kicad_pcb"), os.path.join(work, "before.kicad_pcb")
    jobs = make(rng, before)
    shutil.copy(before, cur)

    for p in (before, cur):
        with open(p[:-10] + ".kicad_pro", "w") as f:
            f.write(project())

    old, rules, wrong, count = lengths(args.kpcli, cur), ["(version 1)"], [], Counter()

    for j in jobs:
        n, wanted = j["net"], None

        def edit(op, value):
            net = n + rng.choice(["_P", "_N"])
            r = run(args.kpcli, "edit", cur, cur + ".new", op, str(longest(cur, net)), value)
            said = re.search(r"reached=(\d) .*msg='(.*)'", r.stdout)

            if ": ok" in r.stdout:
                os.replace(cur + ".new", cur)

            return bool(said and said.group(1) == "1" and ": ok" in r.stdout), r.stdout.strip()

        if j["do"] in ("skew", "both"):
            ok, said = edit("tuneskew", "0")
            count["skew" if ok else "skew refused"] += 1

            if ok:
                rules.append(f"(rule s{n[1:]} (condition \"A.NetName == '{n}_*'\") (constraint skew (max 0.002mm)))")
            elif "no room" not in said and "room for" not in said:
                wrong.append(f"{n} {j}: {said}")

        if j["do"] in ("pair", "both"):
            now = lengths(args.kpcli, cur)
            wanted = max(now[n + "_P"], now[n + "_N"]) + j["more"]
            ok, said = edit("tunepair", f"{wanted:.4f}")
            count["pair" if ok else "pair refused"] += 1

            if ok:
                new = lengths(args.kpcli, cur)
                gained = [new[n + m] - now[n + m] for m in ("_P", "_N")]

                if abs(gained[0] - gained[1]) > .001:
                    wrong.append(f"{n} {j}: gained {gained}")

                longer = n + ("_P" if new[n + "_P"] >= new[n + "_N"] else "_N")
                rules.append(f"(rule l{n[1:]} (condition \"A.NetName == '{longer}'\") (constraint length"
                             f" (min {wanted - .002:.4f}mm) (max {wanted + .002:.4f}mm)))")
            elif "no room" not in said and "room for" not in said:
                wrong.append(f"{n} {j}: {said}")

    with open(cur[:-10] + ".kicad_dru", "w") as f:
        f.write("\n".join(rules) + "\n")

    strip = lambda v: (v[0], re.sub(r", [^,|]* [\d.]+ mm", "", v[2]))
    known = Counter(map(strip, violations(before)))

    for v in violations(cur):
        if known[strip(v)] > 0:
            known[strip(v)] -= 1
        else:
            wrong.append(f"new in KiCad's DRC: {v}")

    # KiCad reads the patterns and keeps them
    made = patterns(cur)
    b = pcbnew.LoadBoard(cur)
    ids = {t.m_Uuid.AsString() for t in b.GetTracks()}
    again = os.path.join(work, "again.kicad_pcb")
    pcbnew.SaveBoard(again, b)

    if any(not set(p["members"]) <= ids for p in made) \
            or sorted((p["mode"], sorted(p["members"])) for p in made) != sorted((p["mode"], sorted(p["members"])) for p in patterns(again)):
        wrong.append("KiCad does not keep the patterns")

    # and out again
    for _ in range(40):
        left = patterns(cur)

        if not left:
            break

        hit = next(i for i in items(cur) if i[3] in left[0]["members"])
        r = run(args.kpcli, "edit", cur, cur + ".new", "untune", ("a" if hit[0] == "arc" else "") + str(hit[1]))

        if ": ok" not in r.stdout:
            wrong.append("cannot take out a pattern: " + r.stdout.strip())
            break

        os.replace(cur + ".new", cur)

    for net, l in lengths(args.kpcli, cur).items():
        if abs(l - old[net]) > .001:
            wrong.append(f"{net}: {l} mm after taking the pattern out, was {old[net]}")

    return number, count, len(made), wrong


def own_patterns(args, source):
    """The pair patterns of a board that KiCad made."""
    index = {i[3]: i for i in items(source)}
    mine = [p for p in patterns(source) if p["mode"] != "single" and p["members"][0] in index and args.net in p["net"]]
    random.Random(args.seed).shuffle(mine)
    out = os.path.join(args.work, os.path.basename(source))

    def one(a):
        i, p = a
        hit = index[p["members"][0]]
        ref = ("a" if hit[0] == "arc" else "") + str(hit[1])
        name = f"{out}.{i}"
        plain = run(args.kpcli, "edit", source, name, "untune", ref).stdout
        m = re.search(r": ([\d.]+) -> ([\d.]+) mm .*\n?.*?mode=(\d) .+?: ([\d.]+) -> ([\d.]+) mm, diff", plain)

        os.path.exists(name) and os.remove(name)

        if not m or ": ok" not in plain:
            return p, False, plain.strip()

        longer = max(float(m.group(1)), float(m.group(4)))
        what = ["tunepair", ref, str(longer)] if p["mode"] == "diff_pair" else ["tune", ref, m.group(1)]
        r = run(args.kpcli, "edit", source, name, *what).stdout
        os.path.exists(name) and os.remove(name)
        return p, "reached=1" in r and ": ok" in r, r.strip()

    with ThreadPoolExecutor(3) as pool:
        done = list(pool.map(one, enumerate(mine[:args.count])))

    for mode in ("diff_pair_skew", "diff_pair"):
        some = [d for d in done if d[0]["mode"] == mode]
        print("%-24s %-15s %d of %d of KiCad's patterns tuned to the same length again"
              % (os.path.basename(source), mode, sum(d[1] for d in some), len(some)))

    for p, ok, said in done:
        if not ok:
            print("   ", p["net"], said.replace("\n", " / ")[:260])

    return all(d[1] for d in done)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--kpcli", required=True)
    ap.add_argument("--work", required=True)
    ap.add_argument("--boards", type=int, default=6)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--count", type=int, default=25)
    ap.add_argument("--net", default="", help="only patterns of nets with this in the name")
    ap.add_argument("--patterns", nargs="+", metavar="BOARD")
    args = ap.parse_args()
    args.kpcli = os.path.abspath(args.kpcli)
    os.makedirs(args.work, exist_ok=True)

    if args.patterns:
        return 0 if all([own_patterns(args, p) for p in args.patterns]) else 1

    total, bad = Counter(), 0

    for n in range(args.boards):
        number, count, made, wrong = board(args, n)
        total.update(count)
        bad += len(wrong)
        print(f"board {number}: {dict(count)}, {made} patterns: {'OK' if not wrong else str(len(wrong)) + ' WRONG'}")

        for w in wrong[:8]:
            print("   ", w[:420])

    print(dict(total), "problems:", bad)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
