#!/usr/bin/env python3
# Netloom - PCB design for iPad
# Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
"""Length tuning against KiCad 10 (run with KiCad's python.exe).

  tune_check.py --kpcli build/kpcli.exe [--count 25] [--seed 1] [--side 0] board.kicad_pcb ...
  tune_check.py --kpcli build/kpcli.exe --patterns board.kicad_pcb ...

Random tracks of a board (one per net) are tuned with `kpcli edit ... tune`; then pcbnew reads the board:
the net has the wanted length (1 um), nothing has come loose, every pattern is one of KiCad's own with its
tracks and arcs in it, and it is still there after pcbnew saved the board. `kicad-cli pcb drc` (zones filled anew) must find
no violation that was not there before. At the end every pattern is taken out again: all nets are as long as
they were.

--patterns: the single-track patterns that KiCad made (vme-wren): each is taken out and tuned to the same
length again.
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
from collections import Counter
from concurrent.futures import ThreadPoolExecutor

import pcbnew
import wx

wx.Log.SetActiveTarget(wx.LogStderr())
CLI = os.path.join(os.path.dirname(sys.executable), "kicad-cli.exe")
CLI = CLI if os.path.exists(CLI) else "kicad-cli"
UM = 1000


def run(*args):
    return subprocess.run(args, capture_output=True, text=True, encoding="utf-8", errors="replace")


def items(path):
    """(kind, index of its kind, net, uuid, length of a segment) of the tracks and arcs in file order."""
    text = open(path, encoding="utf-8").read()
    names = dict(re.findall(r'\n\s*\(net (\d+) "((?:[^"\\]|\\.)*)"\)', text))
    out, count = [], Counter()

    for m in re.finditer(r"\n[ \t]+\((segment|arc)[\s]", text):
        kind = m.group(1)
        end = text.index("(net ", m.end())
        body = text[m.end():text.index("\n", text.find("(uuid" if "(uuid" in text else "(tstamp", end))]
        net = re.search(r'\(net (?:(\d+)|"((?:[^"\\]|\\.)*)")\)', body)
        xy = [tuple(map(float, p)) for p in re.findall(r"\((?:start|end) ([-\d.]+) ([-\d.]+)\)", body)]
        uid = re.search(r'\((?:uuid|tstamp) "?([0-9a-f-]{36})', body)
        name = names.get(net.group(1)) if net and net.group(1) else net.group(2) if net else ""
        length = ((xy[0][0] - xy[1][0]) ** 2 + (xy[0][1] - xy[1][1]) ** 2) ** 0.5
        out.append((kind, count[kind], name, uid.group(1) if uid else "", length))
        count[kind] += 1

    return out


def measure(path):
    """Per net the length of its tracks and arcs (nm), loose ends, and the tuning patterns."""
    board = pcbnew.LoadBoard(path)
    lengths, loose = Counter(), 0

    for t in board.GetTracks():
        if t.GetClass() in ("PCB_TRACK", "PCB_ARC"):
            lengths[t.GetNetname()] += t.GetLength()

    board.BuildConnectivity()
    loose = board.GetConnectivity().GetUnconnectedCount(False)
    return board, lengths, loose


def patterns(path):
    text = open(path, encoding="utf-8").read()
    out = []

    for m in re.finditer(r"\n\t\(generated\n(.*?)\n\t\)", text, re.S):
        body = m.group(1)
        out.append({
            "mode": re.search(r'\(tuning_mode "(\w+)"', body).group(1),
            "members": re.findall(r'"([0-9a-f-]{36})"', body.split("(members")[1]),
            "net": re.search(r'\(last_netname "((?:[^"\\]|\\.)*)"', body).group(1),
        })

    return out


def drc(path):
    report = path + ".drc.json"
    run(CLI, "pcb", "drc", "--format", "json", "--severity-all", "--refill-zones", "-o", report, path)
    found = Counter()

    for v in json.load(open(report, encoding="utf-8"))["violations"]:
        # tracks have new uuids: the kind and the texts of the items without their lengths
        texts = sorted(re.sub(r", [^,]* [\d.]+ mm$", "", i["description"]) for i in v["items"])
        found[(v["type"],) + tuple(texts)] += 1

    return found


def random_tracks(args, source, work):
    rng = random.Random(args.seed)
    name = os.path.splitext(os.path.basename(source))[0]
    cur = os.path.join(work, name + ".kicad_pcb")
    shutil.copy(source, cur)
    pro = os.path.splitext(source)[0] + ".kicad_pro"

    if os.path.exists(pro):
        shutil.copy(pro, os.path.join(work, name + ".kicad_pro"))

    before = os.path.join(work, name + "_before.kicad_pcb")
    shutil.copy(cur, before)

    if os.path.exists(pro):
        shutil.copy(pro, os.path.join(work, name + "_before.kicad_pro"))

    _, length0, loose0 = measure(before)
    names = sorted({i[2] for i in items(cur) if i[2] and i[0] == "segment"})
    rng.shuffle(names)
    wanted, none, wrong = {}, 0, []

    for net in names:
        if len(wanted) >= args.count:
            break

        own = [i for i in items(cur) if i[2] == net and i[0] == "segment"]
        track = max(rng.sample(own, min(3, len(own))), key=lambda i: i[4])
        more = round(rng.choice([0.05, 0.4, 1.3, 3.7, 8.0, 20.0]) * rng.uniform(0.8, 1.2), 4)
        extra = ["tuneopt", "0.3", "1.2", "0.7", str(rng.choice([80, 100, 50, 0])), str(args.side)] if args.side else []
        r = run(args.kpcli, "edit", cur, cur + ".new", *extra, "tune", str(track[1]), "+%g" % more)
        said = re.search(r": ([\d.]+) -> ([\d.]+) mm .* reached=(\d)", r.stdout)

        if not said or ": ok" not in r.stdout:
            none += 1
            continue

        os.replace(cur + ".new", cur)
        # kpcli counts as KiCad's length rules do (pads, vias), so compare what was added
        wanted[net] = length0[net] + (more if said.group(3) == "1" else float(said.group(2)) - float(said.group(1))) * 1e6

    board, length1, loose1 = measure(cur)

    for net in set(length0) | set(length1):
        if abs(length1[net] - wanted.get(net, length0[net])) > UM:
            wrong.append("%s: %.6f mm instead of %.6f" % (net, length1[net] / 1e6, wanted.get(net, length0[net]) / 1e6))

    if loose0 != loose1:
        wrong.append("loose ends %d -> %d" % (loose0, loose1))

    made = [p for p in patterns(cur)]
    ids = {t.m_Uuid.AsString() for t in board.GetTracks()}
    again = os.path.join(work, name + "_again.kicad_pcb")
    pcbnew.SaveBoard(again, board)
    kept = patterns(again)

    for p in made:
        if not set(p["members"]) <= ids:
            wrong.append("%s: members that are not on the board" % p["net"])

    if sorted(sorted(p["members"]) for p in made) != sorted(sorted(p["members"]) for p in kept):
        wrong.append("KiCad keeps %d of %d patterns" % (len(kept), len(made)))

    with ThreadPoolExecutor(2) as pool:
        v0, v1 = pool.map(drc, [before, cur])

    for k, n in (v1 - v0).items():
        # meanders may cut a piece off a fill, as KiCad's do
        if k[0] == "isolated_copper":
            continue

        wrong.append("new in KiCad's DRC: %d x %s" % (n, " | ".join(k)))

    # and back to the plain lines
    old = {m for p in patterns(before) for m in p["members"]} # those that KiCad made stay

    for net in wanted:
        members = {m for p in patterns(cur) if p["net"] == net for m in p["members"]} - old
        hit = next((i for i in items(cur) if i[3] in members), None)

        if hit:
            r = run(args.kpcli, "edit", cur, cur + ".new", "untune", ("a" if hit[0] == "arc" else "") + str(hit[1]))

            if ": ok" in r.stdout:
                os.replace(cur + ".new", cur)

    _, length2, loose2 = measure(cur)
    left = [p["net"] for p in patterns(cur) if p["net"] in wanted and not set(p["members"]) & old]

    for net in set(length0) | set(length2):
        if made and abs(length2[net] - length0[net]) > UM:
            wrong.append("%s: %.6f mm after taking the pattern out, was %.6f" % (net, length2[net] / 1e6, length0[net] / 1e6))

    if made and (loose2 != loose0 or left):
        wrong.append("after taking the patterns out: loose ends %d -> %d, %d patterns left" % (loose0, loose2, len(left)))

    print("%-28s %3d nets tuned, %d without room, %d patterns, DRC %d -> %d: %s"
          % (name, len(wanted), none, len(made), sum(v0.values()), sum(v1.values()), "OK" if not wrong else "%d WRONG" % len(wrong)))

    for w in wrong[:12]:
        print("   ", w)

    return not wrong


def own_patterns(args, source, work):
    name = os.path.splitext(os.path.basename(source))[0]
    pro = os.path.splitext(source)[0] + ".kicad_pro"
    cur = os.path.join(work, name + ".kicad_pcb")

    if os.path.exists(pro):
        shutil.copy(pro, os.path.join(work, name + ".kicad_pro"))

    index = {i[3]: i for i in items(source)}
    single = [p for p in patterns(source) if p["mode"] == "single" and p["members"][0] in index][:args.count]

    def one(i, p):
        hit = index[p["members"][0]]
        ref = ("a" if hit[0] == "arc" else "") + str(hit[1])
        out = "%s.%d" % (cur, i)
        now = run(args.kpcli, "edit", source, out, "tune", ref, "0.001")
        os.remove(out) if os.path.exists(out) else None
        m = re.search(r": ([\d.]+) -> .* mm \(straight ([\d.]+)", now.stdout)

        if not m:
            return p["net"], None, now.stdout.strip().splitlines()[0][:150]

        r = run(args.kpcli, "edit", source, out, "tune", ref, m.group(1))
        os.remove(out) if os.path.exists(out) else None
        return p["net"], re.search(r"reached=(\d) bumps=(\d+)", r.stdout), r.stdout.splitlines()[0]

    with ThreadPoolExecutor(3) as pool:
        done = list(pool.map(lambda a: one(*a), enumerate(single)))

    good = sum(1 for _, m, _ in done if m and m.group(1) == "1")
    print("%-28s %d of %d of KiCad's patterns tuned to the same length again" % (name, good, len(done)))

    for net, m, line in done:
        if not m or m.group(1) != "1":
            print("   ", line)

    return good == len(done)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("boards", nargs="+")
    p.add_argument("--kpcli", required=True)
    p.add_argument("--count", type=int, default=25)
    p.add_argument("--seed", type=int, default=1)
    p.add_argument("--side", type=int, default=0)
    p.add_argument("--patterns", action="store_true")
    p.add_argument("--keep", help="folder for the boards instead of a temporary one")
    args = p.parse_args()
    args.kpcli = os.path.abspath(args.kpcli)
    ok = True

    for b in args.boards:
        with tempfile.TemporaryDirectory() as tmp:
            work = args.keep or tmp
            os.makedirs(work, exist_ok=True)
            ok &= (own_patterns if args.patterns else random_tracks)(args, os.path.abspath(b), work)

    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
