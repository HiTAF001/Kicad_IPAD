#!/usr/bin/env python3
# Netloom - PCB design for iPad
# Copyright (C) 2026 Fatih Yenigün
# SPDX-License-Identifier: GPL-3.0-or-later
"""Length, skew and via count rules of a .kicad_dru (core/src/drc_length.h, net_length.h) against KiCad 10's DRC.

  length_check.py --kpcli build/kpcli --kicad-cli "C:/.../kicad-cli.exe" --work DIR [--fixture samples/calc/length]
  length_check.py ... --nets board.kicad_pcb ...

Without boards: a board with one net per case (kinks in pads, vias, stubs, inner layers, arcs, tees, pairs, die
lengths) under a dozen rule files. Every violation must be the same: kind, net, rule, limit and measured value (2 um).
--nets: the length of every net of real boards, as KiCad reports it for an impossible length rule. A few percent may
differ: where three tracks meet in a pad KiCad's own result depends on chance, and it counts a short piece twice where
a corner lies on one point of two layers, or an arc begins, inside a via.
"""

import argparse
import json
import math
import os
import re
import shutil
import subprocess
import sys
import uuid
from collections import Counter

KINDS = {"length_out_of_range": "length", "skew_out_of_range": "skew", "too_many_vias": "vias"}

RULES = {
    "max": '(rule m (constraint length (max 20.1mm)))',
    "min": '(rule m (constraint length (min 18mm)))',
    "min_max": '(rule m (constraint length (min 19mm) (max 21mm)))',
    "class": """(rule c (condition "A.NetClass == 'HS'") (constraint length (max 19mm)))""",
    "has_class": """(rule c (condition "A.hasNetclass('HS')") (constraint length (max 19mm)))""",
    "last_wins": """(rule a (constraint length (max 5mm)))
(rule b (condition "A.NetName == '*via*'") (constraint length (max 21mm)))""",
    "skew_all": """(rule s (condition "A.NetClass == 'HS'") (constraint skew (max 0.5mm)))""",
    "skew_pair": """(rule s (condition "A.inDiffPair('*')") (constraint skew (max 0.1mm) (within_diff_pairs)))""",
    "skew_one": """(rule s (condition "A.inDiffPair('/USB')") (constraint skew (max 0.1mm)))""",
    "skew_min": """(rule s (condition "A.NetClass == 'HS'") (constraint skew (min 0.2mm) (max 5mm)))""",
    "vias": '(rule v (constraint via_count (max 1)))',
    "vias_min": """(rule v (condition "A.NetClass == 'HS'") (constraint via_count (min 1)))""",
    "layer": '(rule l (layer "B.Cu") (constraint length (max 1mm)))',
    "layer_top": '(rule l (layer "F.Cu") (constraint length (max 1mm)))',
    "layer_outer": '(rule l (layer outer) (constraint length (max 1mm)))',
    "layer_inner": '(rule l (layer inner) (constraint length (max 1mm)))',
    "layer_vias": '(rule l (layer "F.Cu") (constraint via_count (max 0)))',
    "via_only": """(rule t (condition "A.Type == 'Via'") (constraint length (max 0.1mm)))""",
    "pad_only": """(rule t (condition "A.Type == 'Pad'") (constraint length (max 0.1mm)) (constraint skew (max 0.1mm)))""",
    "cond_layer": """(rule l (condition "A.Layer == 'B.Cu'") (constraint length (max 1mm)) (constraint via_count (max 0)))""",
    "cond_plated": '(rule l (condition "A.isPlated()") (constraint length (max 1mm)) (constraint via_count (max 1)))',
    "cond_layer_top": """(rule l (condition "A.Layer == 'F.Cu'") (constraint length (max 1mm)) (constraint via_count (max 0)))""",
    "track_only": """(rule t (condition "A.Type == 'Track'") (constraint length (max 10mm)))""",
    "both": """(rule both (condition "A.inDiffPair('*')") (constraint length (max 20mm)) (constraint skew (max 0.3mm)))""",
    "warning": '(rule w (severity warning) (constraint length (max 21mm)))',
}


class Board:
    def __init__(self):
        self.nets, self.items, self.count, self.y = [], [], 0, 3

    def uid(self):
        self.count += 1
        return f'(uuid "{uuid.uuid5(uuid.NAMESPACE_OID, str(self.count))}")'

    def net(self, name):
        if name not in self.nets:
            self.nets.append(name)

        return self.nets.index(name) + 1

    def track(self, net, *points, layer="F.Cu", width=.2):
        for (x1, y1), (x2, y2) in zip(points, points[1:]):
            self.items.append(f'(segment (start {x1:.6g} {y1:.6g}) (end {x2:.6g} {y2:.6g}) (width {width})'
                              f' (layer "{layer}") (net {self.net(net)}) {self.uid()})')

    def arc(self, net, start, mid, end, layer="F.Cu"):
        self.items.append(f'(arc (start {start[0]} {start[1]}) (mid {mid[0]} {mid[1]}) (end {end[0]} {end[1]})'
                          f' (width 0.2) (layer "{layer}") (net {self.net(net)}) {self.uid()})')

    def via(self, net, x, y, layers='"F.Cu" "B.Cu"', kind=""):
        self.items.append(f'(via {kind}(at {x} {y}) (size 0.6) (drill 0.3) (layers {layers}) (net {self.net(net)})'
                          f' {self.uid()})')

    def pad(self, net, x, y, w=1.2, h=1.2, shape="rect", layer="F.Cu", hole=False, die=0):
        kind, drill, layers = ("thru_hole", " (drill 0.5)", '"*.Cu"') if hole else ("smd", "", f'"{layer}"')
        extra = f" (die_length {die})" if die else ""
        self.items.append(f'(footprint "t:P" (layer "{layer}") {self.uid()} (at {x} {y}) (pad "1" {kind} {shape}'
                          f' (at 0 0) (size {w} {h}){drill} (layers {layers}) (net {self.net(net)} "{net}"){extra}'
                          f' {self.uid()}))')

    def row(self):
        self.y += 4
        return self.y

    def text(self, width=45):
        stack = [("F.Cu", "copper", .035), ("dielectric 1", "prepreg", .1), ("In1.Cu", "copper", .0175),
                 ("dielectric 2", "core", 1.24), ("In2.Cu", "copper", .0175), ("dielectric 3", "prepreg", .1),
                 ("B.Cu", "copper", .035)]
        diel = ' (material "FR4") (epsilon_r 4.5) (loss_tangent 0.02)'
        layers = " ".join(f'(layer "{n}" (type "{t}") (thickness {h}){"" if t == "copper" else diel})'
                          for n, t, h in stack)
        head = ['(kicad_pcb (version 20241229) (generator "netloom_test") (generator_version "9.0")',
                '(general (thickness 1.6) (legacy_teardrops no)) (paper "A3")',
                '(layers (0 "F.Cu" signal) (4 "In1.Cu" signal) (6 "In2.Cu" signal) (2 "B.Cu" signal)'
                ' (5 "F.SilkS" user) (7 "B.SilkS" user) (1 "F.Mask" user) (3 "B.Mask" user) (25 "Edge.Cuts" user))',
                f'(setup (stackup {layers} (copper_finish "None") (dielectric_constraints no))) (net 0 "")']
        head += [f'(net {i + 1} "{n}")' for i, n in enumerate(self.nets)]
        edge = f'(gr_rect (start 0 0) (end {width} {self.y + 6}) (stroke (width 0.1) (type default)) (fill no)' \
               f' (layer "Edge.Cuts") {self.uid()})'
        return "\n ".join(head + self.items + [edge]) + ")\n"


# limits of the net classes: class, shortest, longest, difference, only within pairs, vias
WRITTEN = {
    "limits_length": ["HS 30 35 0 1 -1", "Default 11 0 0 1 -1"],
    "limits_pairs": ["HS 0 0 0.05 1 -1", "Default 0 0 0.05 1 -1"],
    "limits_group": ["HS 0 0 0.5 0 -1", "Default 0 0 0.5 0 -1"],
    "limits_vias": ["HS 0 0 0 1 0", "Default 0 0 0 1 1"],
    "limits_all": ["HS 25 40 0.2 1 1", "Default 10 12.5 0.3 0 0"],
}


def cases():
    b = Board()

    def pads(net, y, *xs, **kw):
        for x in xs:
            b.pad(net, x, y, **kw)

    y = b.row(); pads("straight", y, 5, 25); b.track("straight", (5, y), (25, y))
    y = b.row(); pads("kinks", y, 5, 25); b.track("kinks", (5, y), (5.3, y + .3), (5.9, y + .3), (24.7, y + .3), (25, y))
    y = b.row(); pads("off_middle", y, 5, 25); b.track("off_middle", (5.2, y + .2), (25, y + .2))
    y = b.row(); pads("through_pad", y, 5, 15, 25)
    b.track("through_pad", (5, y), (14.4, y), (14.7, y + .3), (15, y), (15.3, y + .3), (24.7, y + .3), (25, y))
    y = b.row(); b.pad("oval", 5, y, 2.4, .8, "oval"); b.pad("oval", 25, y, 1, 1, "circle")
    b.track("oval", (5, y), (5.3, y + .3), (24.7, y + .3), (25, y))
    y = b.row(); pads("hole", y, 5, 25, hole=True); b.track("hole", (5, y), (5.4, y + .4), (25, y))
    y = b.row(); pads("hole_back", y, 5, 25, hole=True)
    b.track("hole_back", (5, y), (5.4, y + .4), (25, y), layer="B.Cu")
    y = b.row(); pads("pad_back", y, 5, 25, layer="B.Cu")
    b.track("pad_back", (5, y), (5.4, y + .4), (25, y), layer="B.Cu")
    y = b.row(); b.pad("a_via", 5, y); b.pad("a_via", 25, y, layer="B.Cu"); b.via("a_via", 15, y)
    b.track("a_via", (5, y), (15, y)); b.track("a_via", (15, y), (25, y), layer="B.Cu")
    y = b.row(); b.track("stub_via", (5, y), (15, y)); b.via("stub_via", 15, y)
    y = b.row(); b.pad("via_in_pad", 5, y); b.via("via_in_pad", 5, y); b.pad("via_in_pad", 20, y, layer="B.Cu")
    b.track("via_in_pad", (5, y), (20, y), layer="B.Cu")
    y = b.row(); b.track("inner_via", (5, y), (15, y)); b.via("inner_via", 15, y)
    b.track("inner_via", (15, y), (25, y), layer="In1.Cu")
    y = b.row(); b.track("two_inner_vias", (15, y), (25, y), layer="In2.Cu"); b.via("two_inner_vias", 15, y)
    b.track("two_inner_vias", (5, y), (15, y), layer="In1.Cu"); b.via("two_inner_vias", 25, y)
    b.track("two_inner_vias", (25, y), (30, y))
    y = b.row(); b.track("passed_via", (5, y), (25, y)); b.via("passed_via", 15, y)
    b.track("passed_via", (15, y), (25, y + 1), layer="B.Cu")
    y = b.row(); b.track("near_via", (5, y), (15.1, y)); b.via("near_via", 15, y)
    b.track("near_via", (14.9, y), (25, y), layer="B.Cu")
    y = b.row(); b.track("loose_via", (5, y), (10, y)); b.via("loose_via", 15, y)
    y = b.row(); b.track("blind_vias", (5, y), (15, y)); b.via("blind_vias", 15, y, '"F.Cu" "In1.Cu"', "blind ")
    b.track("blind_vias", (15, y), (25, y), layer="In1.Cu"); b.via("blind_vias", 25, y, '"In1.Cu" "B.Cu"', "blind ")
    b.track("blind_vias", (25, y), (35, y), layer="B.Cu")
    y = b.row(); b.track("arcs", (2, y), (5, y)); b.arc("arcs", (5, y), (6, y + 1), (7, y)); b.track("arcs", (7, y), (20, y))
    y = b.row(); b.track("tee", (5, y), (25, y)); b.track("tee", (15, y), (15, y + 1.5))
    y = b.row(); b.track("overlap", (5, y), (15, y)); b.track("overlap", (10, y), (25, y))
    y = b.row(); b.pad("die", 5, y, die=1.234); b.pad("die", 25, y, die=.5); b.track("die", (5, y), (25, y))
    y = b.row(); pads("die_only", y, 5, 25, die=9.75)

    # pairs: in class HS, one with equal lengths
    for name, more in (("/USB", 1.0), ("/HDMI", 0.0), ("/CLK", 0.25)):
        for mark, off, bump in (("_P", 0, more), ("_N", 1.2, 0)):
            y = b.row() if mark == "_P" else y
            b.pad(name + mark, 5, y + off, .6, .6); b.pad(name + mark, 25, y + off, .6, .6)
            b.track(name + mark, (5, y + off), (12, y + off), (12, y + off - bump / 2), (18, y + off - bump / 2),
                    (18, y + off), (25, y + off)) if bump else b.track(name + mark, (5, y + off), (25, y + off))

    return b


def project():
    classes = [{"name": n, "clearance": .15, "track_width": .2, "via_diameter": .6, "via_drill": .3,
                "diff_pair_gap": .25, "diff_pair_width": .2, "priority": p} for n, p in (("Default", 2147483647), ("HS", 0))]
    patterns = [{"netclass": "HS", "pattern": p} for p in ("/USB*", "/HDMI*", "/CLK*", "inner_via")]
    return json.dumps({"board": {"design_settings": {"rules": {"min_clearance": 0.0}}}, "meta": {"version": 3},
                       "net_settings": {"classes": classes, "netclass_patterns": patterns, "meta": {"version": 4}}}, indent=1)


def kicad(cli, board):
    """(kind, net, rule, severity, numbers of the message) of each violation. The message is in KiCad's language."""
    report = board[:-10] + ".json"

    if os.path.exists(report):
        os.remove(report)

    p = subprocess.run([cli, "pcb", "drc", "--format", "json", "--severity-all", "--output", report, board],
                       capture_output=True, text=True, encoding="utf-8", errors="replace")

    if not os.path.exists(report):
        sys.exit(f"KiCad wrote no report for {board}: {p.stdout}{p.stderr}")

    with open(report, encoding="utf-8") as f:
        found = json.load(f)["violations"]

    out = []

    for v in found:
        if v["type"] in KINDS:
            net = re.search(r"\[(.*?)\]", v["items"][0]["description"]).group(1)
            text = v["description"][v["description"].rindex("(") if "'" not in v["description"] else 0:]
            rule = re.search(r"'([^']*)'", text)
            numbers = [float(n) for n in re.findall(r"(-?\d+(?:\.\d+)?)(?= mm|[;)]|$)", text)]
            out.append((KINDS[v["type"]], net, rule.group(1) if rule else "", v["severity"], numbers, v["description"]))

    return out


def netloom(kpcli, board):
    p = subprocess.run([kpcli, "drc", board, "--pro", board[:-10] + ".kicad_pro", "--lengths"], capture_output=True,
                       text=True, encoding="utf-8", errors="replace")
    out = []

    for line in p.stdout.splitlines():
        if line.startswith("LEN\t"):
            _, kind, net, rule, severity, actual, required, other = line.split("\t")
            out.append((kind, net, rule, severity, float(actual), float(required), other))

    return out


def compare(name, theirs, ours):
    """KiCad's message holds the limit, the measured value and, for skew, the lengths of both nets."""
    problems = []
    left = list(ours)

    for kind, net, rule, severity, numbers, text in theirs:
        for o in left:
            if o[:4] == (kind, net, rule, severity) and any(abs(abs(n) - o[4]) < .0021 for n in numbers) \
                    and any(abs(n - o[5]) < 1e-4 for n in numbers):
                left.remove(o)
                break
        else:
            problems.append(f"{name}: only KiCad: {net}: {text}")

    return problems + [f"{name}: only Netloom: {o}" for o in left]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--kpcli", required=True)
    ap.add_argument("--kicad-cli", required=True)
    ap.add_argument("--work", required=True)
    ap.add_argument("--fixture", help="write the board and its files here for ctest")
    ap.add_argument("--only", nargs="+", metavar="RULES", help="only these rule files")
    ap.add_argument("--nets", nargs="+", metavar="BOARD")
    ap.add_argument("--written", action="store_true", help="the rules Netloom writes for limits of the net classes")
    a = ap.parse_args()
    os.makedirs(a.work, exist_ok=True)
    problems = []

    if a.nets:
        for source in a.nets:
            board = os.path.join(a.work, os.path.basename(source))
            shutil.copy(source, board)

            if os.path.exists(source[:-10] + ".kicad_pro"):
                shutil.copy(source[:-10] + ".kicad_pro", board[:-10] + ".kicad_pro")

            with open(board[:-10] + ".kicad_dru", "w", encoding="utf-8") as f:
                f.write("(version 1)\n(rule all (constraint length (max 0.0001mm)))\n")

            theirs = {n: max(v) for k, n, r, s, v, t in kicad(a.kicad_cli, board)}
            lines = subprocess.run([a.kpcli, "lengths", board], capture_output=True, text=True, encoding="utf-8").stdout
            ours = {l.split("\t")[1]: float(l.split(" ")[0]) for l in lines.splitlines()}
            off = {n: abs(v - ours.get(n, 0)) for n, v in theirs.items()}
            same = sum(d < .0021 for d in off.values())
            worst = max(off, key=off.get)
            print(f"{os.path.basename(board)}: {len(theirs)} nets, {same} the same, worst {worst} {off[worst]:.3f} mm")

            if set(ours) != set(theirs) or same < .75 * len(theirs):
                problems.append(f"{board}: {sorted(set(ours) ^ set(theirs))[:5]}")
    else:
        text = cases().text()
        count = Counter()
        files = WRITTEN if a.written else RULES

        for name, rules in files.items():
            if a.only and name not in a.only:
                continue

            board = os.path.join(a.work, name + ".kicad_pcb")

            for ending, content in ((".kicad_pcb", text), (".kicad_pro", project()),
                                    (".kicad_dru", "(version 1)\n" + ("" if a.written else rules + "\n"))):
                with open(board[:-10] + ending, "w", encoding="utf-8", newline="\n") as f:
                    f.write(content)

            if a.written:
                args = [a.kpcli, "zrules", board, "--pro", board[:-10] + ".kicad_pro", "--out", board[:-10] + ".kicad_dru"]
                subprocess.run(args + [x for limits in rules for x in ("--limits", limits)], check=True, capture_output=True)

            theirs, ours = kicad(a.kicad_cli, board), netloom(a.kpcli, board)
            found = compare(name, theirs, ours)
            problems += found
            count.update(k for k, *_ in theirs)
            print(f"{name}: KiCad {len(theirs)}, Netloom {len(ours)}{'' if not found else ', DIFFERENT'}")

        print(f"{len(files)} rule files, violations: " + ", ".join(f"{v} {k}" for k, v in count.items()))

        if a.fixture:
            os.makedirs(a.fixture, exist_ok=True)

            for ending, content in ((".kicad_pcb", text), (".kicad_pro", project())):
                with open(os.path.join(a.fixture, "length" + ending), "w", encoding="utf-8", newline="\n") as f:
                    f.write(content)

    for p in problems:
        print(p)

    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
