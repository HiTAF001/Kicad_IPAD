#!/usr/bin/env python3
"""Drag every symbol of a schematic project in a few directions and check, with kicad-cli's
netlist, that no connection is lost (pins connected before stay connected). Pins landing on
something new may join nets; those are counted apart. kpcli's netlist of each edited project is
compared with kicad-cli's as well.

usage: sch_drag_sweep.py <kpcli> <root.kicad_sch> <workdir> [--jobs N] [--refs R1,R2] [--verbose]
Needs kicad-cli on PATH. Exit code: 0 when nothing was lost and kpcli agrees with KiCad everywhere.
"""
import concurrent.futures as cf
import os, re, subprocess, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from sch_net_compare import kicad_nets, our_nets  # noqa: E402

DELTAS = [(2.54, 0), (0, 2.54), (2.54, 2.54), (-5.08, 7.62)]


def sheets(kpcli, root):
    """(sheet index, file) pairs from `kpcli sheets`."""
    out = subprocess.run([kpcli, "sheets", root], capture_output=True, text=True, check=True).stdout
    rows = [l.split("\t") for l in out.splitlines() if l.count("\t") >= 3]
    return [(int(r[0]), r[3]) for r in rows]


def refs_of(path):
    """References of the placed symbols of a file as kpcli shows them: "U2A" for unit 1 of a
    symbol placed more than once (not the library defaults like "R")."""
    text = open(path, encoding="utf-8").read().replace("\r\n", "\n")
    placed = []
    for block in re.split(r"\n\t\(symbol\b", text)[1:]:
        ref = re.search(r'\(property "Reference" "([^"]+)"', block)
        unit = re.search(r"\(unit (\d+)\)", block)
        if ref and re.search(r"\d", ref.group(1)) and "?" not in ref.group(1):
            placed.append((ref.group(1), int(unit.group(1)) if unit else 1))
    count = {}
    for r, _ in placed:
        count[r] = count.get(r, 0) + 1
    return sorted({r + chr(64 + u) if count[r] > 1 else r for r, u in placed})


def groups(nets):
    """pin -> net id."""
    out = {}
    for i, s in enumerate(nets):
        for p in s:
            out[p] = i
    return out


def lost_links(before, after):
    """Nets of `before` whose pins are no longer all on one net of `after`."""
    where = groups(after)
    lost = []
    for s, name in before.items():
        ids = {where.get(p) for p in s}
        if len(ids) > 1 or None in ids:
            lost.append((name, s))
    return lost


def run(kpcli, root, work, sheet, ref, dx, dy):
    tag = f"s{sheet}_{ref.replace('#', 'H')}_{dx}_{dy}"
    out = os.path.join(work, tag)
    args = [kpcli, "schedit", root, out, "--all", "--sheet", str(sheet), "drag", ref, str(dx), str(dy)]
    r = subprocess.run(args, capture_output=True, text=True, timeout=300)
    if r.returncode != 0:
        return tag, "kpcli failed: " + (r.stdout + r.stderr).strip().splitlines()[-1], None, None
    edited = os.path.join(out, os.path.basename(root))
    tmp = os.path.join(out, "_k")
    os.makedirs(tmp, exist_ok=True)
    return tag, None, kicad_nets(edited, tmp), our_nets(kpcli, edited)


def main():
    kpcli, root, work = sys.argv[1], os.path.abspath(sys.argv[2]), os.path.abspath(sys.argv[3])
    jobs = int(sys.argv[sys.argv.index("--jobs") + 1]) if "--jobs" in sys.argv else 6
    only = set(sys.argv[sys.argv.index("--refs") + 1].split(",")) if "--refs" in sys.argv else None
    verbose = "--verbose" in sys.argv
    os.makedirs(work, exist_ok=True)
    tmp = os.path.join(work, "_before")
    os.makedirs(tmp, exist_ok=True)
    before = kicad_nets(root, tmp)
    if before is None:
        print("kicad-cli failed on the original")
        return 1

    tasks = []
    base = os.path.dirname(root)
    for sheet, f in sheets(kpcli, root):
        for ref in refs_of(os.path.join(base, f)):
            if only and ref not in only:
                continue
            for dx, dy in DELTAS:
                tasks.append((sheet, ref, dx, dy))

    tot = dict(runs=0, ok=0, joined=0, lost=0, disagree=0, failed=0)
    with cf.ThreadPoolExecutor(jobs) as ex:
        for tag, err, after, ours in ex.map(lambda t: run(kpcli, root, work, *t), tasks):
            tot["runs"] += 1
            if err or after is None or ours is None:
                tot["failed"] += 1
                print(f"FAIL {tag}: {err or 'netlist failed'}")
                continue
            lost = lost_links(before, after)
            joined = not lost and set(before) != set(after)
            disagree = set(after) != set(ours) or any(after[s] != ours[s] for s in after if s in ours)
            tot["lost"] += bool(lost)
            tot["joined"] += joined
            tot["disagree"] += disagree
            tot["ok"] += not lost and not joined and not disagree
            if lost:
                print(f"LOST {tag}: " + "; ".join(f"{n} ({len(s)} pins)" for n, s in lost[:4]))
            if disagree:
                print(f"DISAGREE {tag}: kicad {len(after)} nets, kpcli {len(ours)}")
            if joined and verbose:
                print(f"joined {tag}")
    print(f"\nruns {tot['runs']}: unchanged {tot['ok']}, nets joined (new contact) {tot['joined']}, "
          f"lost {tot['lost']}, kpcli/kicad disagree {tot['disagree']}, failed {tot['failed']}")
    return 0 if not tot["lost"] and not tot["disagree"] and not tot["failed"] else 1


if __name__ == "__main__":
    sys.exit(main())
