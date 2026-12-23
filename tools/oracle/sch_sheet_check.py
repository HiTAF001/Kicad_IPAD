#!/usr/bin/env python3
"""Sub-sheets and buses made with kpcli, judged by KiCad.

Random projects: an empty root gets sub-sheets (new files, and files used again), each file hierarchical
labels and a bus with resistors on them, the boxes get their pins (`sheetpins`), and resistors go to the
pins outside, for a bus through `unfold`. Then
  * kicad-cli's netlist and kpcli's are the same, and every label joins its resistors inside and outside;
  * KiCad's ERC has nothing to say about labels, sheet pins, buses and wire ends;
  * KiCad loads and saves the project and the nets stay;
  * undo takes everything out again: the root is the same to the byte and the new files are gone.

    python sch_sheet_check.py --kpcli build/kpcli --kicad-cli .../kicad-cli.exe \
        --device .../symbols/Device.kicad_sym [--count 12] [--seed 1] [--keep DIR]
"""
import argparse
import json
import os
import random
import re
import shutil
import subprocess
import sys
import tempfile
import uuid
import xml.etree.ElementTree as ET
from concurrent.futures import ThreadPoolExecutor

G = 1.27
BLANK = """(kicad_sch
\t(version %d)
\t(generator "eeschema")
\t(generator_version "10.0")
\t(uuid "%s")
\t(paper "A3")
\t(lib_symbols)
\t(sheet_instances
\t\t(path "/"
\t\t\t(page "1")
\t\t)
\t)
)
"""
# what KiCad says about a sheet with one resistor on every label
WANTED = {"lib_symbol_issues", "lib_symbol_mismatch", "footprint_link_issues", "isolated_pin_label", "endpoint_off_grid"}


def run(cmd, **more):
    r = subprocess.run([str(c) for c in cmd], capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=300, **more)
    return r.returncode, r.stdout + r.stderr


def resistor(args, x, y):
    """A resistor lying with its left pin at (x, y); its other pin is left open on purpose."""
    return ["symbol", args.device, "R", x + 3 * G, y, 90, "noconnect", x + 6 * G, y]


def take_out(args, x, y, names, upright, sx, sy, together):
    """The nets of a bus from (x, y) on (rightwards, or downwards when `upright`), each with a resistor."""
    ops = []
    run = (max(2, max(len(n) for n in names)) + 1) * G

    if together:
        ops += ["unfold", f"wire@{x},{y}", x, y, ",".join(names), sx, sy]

    for k, name in enumerate(names):
        px, py = (x, y + 2 * G * k) if upright else (x + 2 * G * k, y)

        if not together:
            ops += ["unfold", f"wire@{px},{py}", px, py, name, sx, sy]

        if upright:
            ex, ey = px + sx * (2 * G + run), py + sy * 2 * G
            ops += ["symbol", args.device, "R", ex + sx * 3 * G, ey, 90, "noconnect", ex + sx * 6 * G, ey]
        else:
            ex, ey = px + sx * 2 * G, py + sy * (2 * G + run)
            ops += ["symbol", args.device, "R", ex, ey + sy * 3 * G, 0, "noconnect", ex, ey + sy * 6 * G]

    return ops


def nets_of_kicad(args, root, out):
    code, text = run([args.kicad_cli, "sch", "export", "netlist", "--format", "kicadxml", "-o", out, root])

    if code != 0:
        raise RuntimeError("KiCad's netlist: " + text)

    nets = {}

    for net in ET.parse(out).getroot().iter("net"):
        nodes = frozenset(f"{n.get('ref')}:{n.get('pin')}" for n in net.iter("node"))

        if nodes:
            nets[nodes] = net.get("name")

    return nets


def nets_of_kpcli(args, root):
    code, text = run([args.kpcli, "netlist", root])

    if code != 0:
        raise RuntimeError("kpcli's netlist: " + text)

    nets = {}

    for line in text.splitlines():
        if "\t" in line:
            name, nodes = line.split("\t", 1)
            nets[frozenset(nodes.split())] = name

    return nets


def check(args, number):
    rng = random.Random(args.seed * 1000 + number)
    work = os.path.join(args.keep or tempfile.mkdtemp(prefix="sheets_"), f"case{number}")
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(os.path.join(work, "in"))
    root = os.path.join(work, "in", "root.kicad_sch")
    version = rng.choice([20231120, 20250114, 20260306])

    with open(root, "w", encoding="utf-8", newline="\n") as f:
        f.write(BLANK % (version, uuid.UUID(int=rng.getrandbits(128), version=4)))

    # --- the sheets and what is in them
    files = []  # (file, single labels, members of the bus)
    boxes = []  # index into files, per box
    ops = []
    steps = 0

    for i in range(rng.randint(1, 4)):
        again = files and rng.random() < 0.4
        name = f"Block {i + 1}" if rng.random() < 0.7 else f"In/out: {i + 1}"
        which = rng.randrange(len(files)) if again else len(files)
        ops += ["addsheet", 152.4, 25.4 + 63.5 * i, 25.4, rng.choice([5.08, 10.16, 20.32]), name, files[which][0] if again else "-"]
        steps += 1
        boxes.append(which)

        if again:
            continue

        singles = [f"{rng.choice(['IN', 'OUT', 'CLK', 'EN'])}{k}" for k in range(rng.randint(1, 5))]
        bus = rng.randint(2, 4) if rng.random() < 0.7 else 0
        files.append((name.replace("/", "_").replace(":", "_") + ".kicad_sch", singles, bus))
        inner = ["sheet", len(boxes)]
        y = 50.8

        for s in singles:
            inner += ["label", 50.8, y, s, "hier", 180, "wire", 50.8, y, 63.5, y] + resistor(args, 63.5, y)

            if s.startswith("OUT"):
                inner += ["labelshape", f"label@{50.8},{y}", 1]

            y += 10.16

        if bus:
            y += 25.4
            upright = rng.random() < 0.5
            end = (50.8, y + 2 * G * (bus + 1)) if upright else (50.8 + 2 * G * (bus + 1), y)
            inner += ["label", 50.8, y, f"D[0..{bus - 1}]", "hier", 180, "bus", 50.8, y, *end]
            inner += take_out(args, 50.8 + (0 if upright else 2 * G), y + (2 * G if upright else 0), [f"D{k}" for k in range(bus)],
                              upright, rng.choice([1, -1]) if not upright else 1, rng.choice([1, -1]), rng.random() < 0.5)

        ops += inner + ["sheet", 0]

    first = os.path.join(work, "first")
    code, text = run([args.kpcli, "schedit", root, first, "--all"] + ops)

    if code != 0 or "FAILED" in text:
        return number, "kpcli: " + text[-1500:]

    # --- pins on the boxes, and resistors on the pins
    ops = []

    for i in range(len(boxes)):
        ops += ["sheetpins", f"sheet:{i}"]

    second = os.path.join(work, "second")
    code, text = run([args.kpcli, "schedit", os.path.join(first, "root.kicad_sch"), second, "--all"] + ops)

    if code != 0 or "FAILED" in text:
        return number, "sheetpins: " + text[-1500:]

    body = open(os.path.join(second, "root.kicad_sch"), encoding="utf-8").read()
    pins = [(m.group(1), m.group(2), float(m.group(3)), float(m.group(4)), int(m.group(5)))
            for m in re.finditer(r'\(pin "([^"]+)" (\w+)\s*\(at ([-\d.]+) ([-\d.]+) (\d+)\)', body)]
    wanted = sum(len(files[b][1]) + (1 if files[b][2] else 0) for b in boxes)

    if len(pins) != wanted:
        return number, f"{len(pins)} sheet pins, {wanted} wanted"

    ops = []

    buses = {}  # name outside -> size

    for name, shape, x, y, angle in pins:
        if (shape == "output") != name.startswith("OUT"):
            return number, f"pin {name} is {shape}"

        if "[" in name:
            # a single bus goes by the name of its pin; several need names of their own outside: KiCad 10
            # does not lead two buses with the same members into their sheets
            bus = int(name[-2]) + 1
            single = sum(1 for q in pins if "[" in q[0]) == 1
            member = "D" if single else "B%s_" % chr(65 + len(buses))
            buses[member] = bus
            away = -1 if angle == 180 else 1
            far = x + away * 12 * G * (bus + 2)
            ops += ["bus", x, y, far, y]

            if not single:
                ops += ["label", x + away * 2 * G, y, f"{member}[0..{bus - 1}]", 180 if angle == 180 else 0]

            ops += take_out(args, min(far, x + 5 * G) + (G if away < 0 else 0), y, [f"{member}{k}" for k in range(bus)],
                            False, 1, 1, rng.random() < 0.5)
        elif angle == 180:
            ops += ["wire", x, y, x - 10 * G, y] + ["symbol", args.device, "R", x - 13 * G, y, 90, "noconnect", x - 16 * G, y]
        else:
            ops += ["wire", x, y, x + 10 * G, y] + resistor(args, x + 10 * G, y)

    third = os.path.join(work, "third")
    code, text = run([args.kpcli, "schedit", os.path.join(second, "root.kicad_sch"), third, "--all"] + ops)

    if code != 0 or "FAILED" in text:
        return number, "outside: " + text[-1500:]

    # --- KiCad's view
    made = os.path.join(third, "root.kicad_sch")
    kicad, ours = nets_of_kicad(args, made, os.path.join(work, "a.xml")), nets_of_kpcli(args, made)

    if kicad != ours:
        return number, f"nets differ:\n  KiCad only {[(kicad[n], sorted(n)) for n in kicad if ours.get(n) != kicad[n]][:6]}\n" \
                       f"  ours only {[(ours[n], sorted(n)) for n in ours if kicad.get(n) != ours[n]][:6]}"

    joined = sum(1 for n in kicad if len(n) == 2)
    want = sum(len(files[b][1]) + files[b][2] for b in boxes)

    if joined != want:
        return number, f"{joined} labels join two resistors, {want} wanted"

    report = os.path.join(work, "erc.json")
    code, text = run([args.kicad_cli, "sch", "erc", "--severity-all", "--format", "json", "-o", report, made])
    said = [v for s in json.load(open(report, encoding="utf-8"))["sheets"] for v in s["violations"] if v["type"] not in WANTED]

    if said:
        return number, "ERC: " + "; ".join(sorted({v["type"] + " " + v["description"] for v in said}))

    # --- saved by KiCad, and undone
    saved = os.path.join(work, "saved")
    shutil.copytree(third, saved)

    for f in os.listdir(saved):
        if f.endswith(".kicad_sch"):
            run([args.kicad_cli, "sch", "upgrade", "--force", os.path.join(saved, f)])

    if nets_of_kicad(args, os.path.join(saved, "root.kicad_sch"), os.path.join(work, "b.xml")) != kicad:
        return number, "other nets after KiCad has saved the files"

    back = os.path.join(work, "back")
    ops = ["addsheet", 152.4, 25.4, 25.4, 20.32, "Gone", "-", "sheet", 1, "label", 50.8, 50.8, "A", "hier", 180, "sheet", 0,
           "sheetpins", "sheet:0", "undo", "undo", "undo", "redo", "redo", "redo", "undo", "undo", "undo"]
    code, text = run([args.kpcli, "schedit", root, back, "--all"] + ops)

    if code != 0 or "FAILED" in text or sorted(os.listdir(back)) != ["root.kicad_sch"]:
        return number, f"undo: {sorted(os.listdir(back)) if os.path.isdir(back) else ''} {text[-600:]}"

    if open(root, "rb").read() != open(os.path.join(back, "root.kicad_sch"), "rb").read():
        return number, "undo leaves another root"

    if not args.keep:
        shutil.rmtree(os.path.dirname(work), ignore_errors=True)

    return number, ""


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--kpcli", required=True)
    p.add_argument("--kicad-cli", required=True)
    p.add_argument("--device", required=True)
    p.add_argument("--count", type=int, default=12)
    p.add_argument("--seed", type=int, default=1)
    p.add_argument("--keep")
    args = p.parse_args()
    bad = 0

    with ThreadPoolExecutor(3) as pool:
        for number, trouble in pool.map(lambda n: check(args, n), range(args.count)):
            print(f"case {number}: {trouble or 'ok'}", flush=True)
            bad += bool(trouble)

    print(f"{args.count - bad} of {args.count} ok")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
