#!/usr/bin/env python3
# Netloom - PCB design for iPad
# Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
"""Turns KiCad's STEP models into triangles, step 1 of 2 (see README.md).

kicad-cli does the conversion: each batch of models is placed on an empty board, which is
exported as GLB. Run with KiCad's own python.exe (it has numpy):

    python -I -X utf8 export_models.py <3dmodels folder> <work folder> [--jobs 8] [--limit N]

Writes <work>/glb/<batch>/m.glb with list.json (the models of the batch, "Library/Name" in the
order of the footprints M0, M1, ...). Finished batches are kept, so a stopped run continues.
A batch that fails is repeated with one model per board; models that fail alone are listed in
<work>/failed.txt.
"""
import argparse
import json
import os
import random
import subprocess
import sys
import time
import uuid
from concurrent.futures import ThreadPoolExecutor

BATCH = 25


def board_text(models):
    """A board with one footprint per model, 170 mm apart."""
    def uid():
        return str(uuid.uuid4())

    out = ['(kicad_pcb (version 20241229) (generator "netloom") (general (thickness 1.6)) (paper "A0") '
           '(layers (0 "F.Cu" signal) (2 "B.Cu" signal) (25 "Edge.Cuts" user) (35 "F.Fab" user)) (net 0 "")',
           f'(gr_rect (start 0 0) (end 900 900) (stroke (width 0.1) (type solid)) (fill no) '
           f'(layer "Edge.Cuts") (uuid "{uid()}"))']

    for i, path in enumerate(models):
        path = path.replace("\\", "/")
        out.append(f'(footprint "x:m{i}" (layer "F.Cu") (uuid "{uid()}") (at {60 + (i % 5) * 170} {60 + (i // 5) * 170}) '
                   f'(property "Reference" "M{i}" (at 0 0 0) (layer "F.Fab") (uuid "{uid()}")) (attr smd) '
                   f'(model "{path}" (offset (xyz 0 0 0)) (scale (xyz 1 1 1)) (rotate (xyz 0 0 0))))')

    return "\n".join(out + [")"])


def export(cli, root, work, names, folder):
    """Exports one board; parallel runs need a temporary folder each."""
    os.makedirs(folder, exist_ok=True)
    board = os.path.join(folder, "m.kicad_pcb")
    target = os.path.join(folder, "m.glb")
    part = os.path.join(folder, "part.glb")

    with open(board, "w", encoding="utf-8") as f:
        f.write(board_text([os.path.join(root, *n.split("/")) + ".step" for n in names]))

    flags = subprocess.BELOW_NORMAL_PRIORITY_CLASS if os.name == "nt" else 0
    run = subprocess.run([cli, "pcb", "export", "glb", "--no-board-body", "-f", "-o", part, board],
                         capture_output=True, cwd=folder, env=dict(os.environ, TMP=folder, TEMP=folder),
                         creationflags=flags)

    if run.returncode or not os.path.exists(part):
        return False

    with open(os.path.join(folder, "list.json"), "w", encoding="utf-8") as f:
        json.dump(names, f)

    os.replace(part, target)
    return True


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("models")
    ap.add_argument("work")
    ap.add_argument("--jobs", type=int, default=8)
    ap.add_argument("--limit", type=int, default=0, help="a random sample of this many models")
    ap.add_argument("--kicad-cli", default=r"C:\Program Files\KiCad\10.0\bin\kicad-cli.exe")
    args = ap.parse_args()

    root = os.path.abspath(args.models)
    names = []

    for lib in sorted(os.listdir(root)):
        folder = os.path.join(root, lib)

        if os.path.isdir(folder):
            names += [f"{lib}/{f[:-5]}" for f in sorted(os.listdir(folder)) if f.lower().endswith(".step")]

    if args.limit:
        random.seed(11)
        names = sorted(random.sample(names, args.limit))

    batches = [names[i:i + BATCH] for i in range(0, len(names), BATCH)]
    started = time.time()
    failed, done = [], 0

    def run(i):
        folder = os.path.join(args.work, "glb", f"{i:04d}")

        if os.path.exists(os.path.join(folder, "m.glb")):
            with open(os.path.join(folder, "list.json"), encoding="utf-8") as f:
                if json.load(f) == batches[i]:
                    return []

        if export(args.kicad_cli, root, args.work, batches[i], folder):
            return []

        bad = []

        for k, name in enumerate(batches[i]):
            single = os.path.join(args.work, "glb", f"{i:04d}-{k:02d}")

            if not export(args.kicad_cli, root, args.work, [name], single):
                bad.append(name)

        return bad

    with ThreadPoolExecutor(args.jobs) as pool:
        for bad in pool.map(run, range(len(batches))):
            failed += bad
            done += 1

            if done % 10 == 0 or done == len(batches):
                print(f"{done}/{len(batches)} batches, {len(failed)} failed, {time.time() - started:.0f} s", flush=True)

    with open(os.path.join(args.work, "failed.txt"), "w", encoding="utf-8") as f:
        f.write("\n".join(failed))

    print(f"{len(names)} models, {len(failed)} failed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
