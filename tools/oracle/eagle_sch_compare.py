"""Compare the nets of Netloom's Eagle schematic reader with KiCad's import of the board.

    python eagle_sch_compare.py <kpcli> <work dir> <design.sch>... [--details N]

Run with KiCad's python. kicad-cli cannot read Eagle schematics, so the reference is the board
of the same design: kicad-cli imports `<design>.brd` (`pcb import --format eagle`) and pcbnew
gives the net of every pad. `kpcli netlist <design>.sch` gives Netloom's schematic nets
(REF:PIN). An Eagle board and its schematic are kept in step by Eagle itself, so for every pad
of the board the set of pads on its net must be the set of pins on its schematic net (limited
to the parts on the board). Prints per design how many board nets match, how many net names
agree, and the first differences. Exit status 1 if anything differs.
"""
import os
import subprocess
import sys

import pcbnew

from eagle_strip import strip_undefined

args = [a for a in sys.argv[1:]]
DETAILS = 6
if "--details" in args:
    i = args.index("--details")
    DETAILS = int(args[i + 1])
    del args[i:i + 2]
KPCLI, WORK, DESIGNS = args[0], args[1], args[2:]
KICAD_CLI = os.path.join(os.path.dirname(sys.executable), "kicad-cli.exe" if os.name == "nt" else "kicad-cli")
os.makedirs(WORK, exist_ok=True)


def run(cmd):
    r = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8")
    if r.returncode != 0:
        raise RuntimeError("%s failed (%d): %s" % (os.path.basename(cmd[0]), r.returncode, (r.stderr or r.stdout)[-500:]))
    return r


def plain(name):
    """Net names as shown: KiCad keeps '/' and some other characters escaped."""
    for k, v in (("{slash}", "/"), ("{backslash}", "\\"), ("{lt}", "<"), ("{gt}", ">"), ("{colon}", ":"),
                 ("{dblquote}", '"'), ("{space}", " ")):
        name = name.replace(k, v)
    return name


def board_nets(path):
    """pad -> net name of the KiCad import ('' = no net), pad = (reference, pad name)."""
    b = pcbnew.LoadBoard(path)
    pads = {}
    for fp in b.GetFootprints():
        for p in fp.Pads():
            if not p.GetNumber():
                continue
            pads[(fp.GetReference(), p.GetNumber())] = plain(p.GetNetname())
    return pads


def sch_nets(sch):
    """pin -> net name of `kpcli netlist`."""
    out = run([KPCLI, "netlist", sch]).stdout
    pins = {}
    for line in out.splitlines():
        if "\t" not in line:
            continue
        name, members = line.split("\t", 1)
        for m in members.split():
            ref, _, pin = m.rpartition(":")
            pins[(ref, pin)] = plain(name)
    return pins


def sch_ref(ref, known):
    """The schematic reference of a board reference (KiCad's schematic importer adds 'UNK' in
    front of references that start with a digit and '0' to those without a final digit)."""
    for r in (ref, ref + "0", "UNK" + ref, "UNK" + ref + "0"):
        if r in known:
            return r
    return None


failures = 0
totals = {"nets": 0, "same": 0, "names": 0, "pads": 0, "missing": 0}
for sch in DESIGNS:
    stem = os.path.splitext(os.path.basename(sch))[0]
    brd = os.path.splitext(sch)[0] + ".brd"
    ref = os.path.join(WORK, stem + ".kicad-import.kicad_pcb")
    try:
        run([KICAD_CLI, "pcb", "import", "--format", "eagle", "-o", ref, brd])
        strip_undefined(ref)
        bpads = board_nets(ref)
        spins = sch_nets(sch)
    except RuntimeError as e:
        print("%s: %s" % (stem, e))
        failures += 1
        continue

    sch_refs = {r for r, _ in spins}
    # every footprint of the board needs its part in the schematic (parts with pins on nets)
    bmap = {}
    missing = []
    for (r, pad), n in bpads.items():
        s = sch_ref(r, sch_refs)
        if s is None:
            if n:
                missing.append("%s:%s (%s)" % (r, pad, n))
            continue
        bmap[(r, pad)] = (s, pad)
    on_board = set(bmap.values())

    # groups of the board nets and of the schematic nets, limited to the pads on the board
    bgroups = {}
    for k, n in bpads.items():
        if n and k in bmap:
            bgroups.setdefault(n, set()).add(bmap[k])
    sgroups = {}
    for k, n in spins.items():
        if k in on_board:
            sgroups.setdefault(n, set()).add(k)
    snet = {}
    for n, g in sgroups.items():
        for k in g:
            snet[k] = n

    same = names = 0
    diffs = []
    for n, g in sorted(bgroups.items()):
        cand = {snet.get(k) for k in g}
        if len(cand) == 1 and None not in cand and sgroups[next(iter(cand))] == g:
            same += 1
            sn = next(iter(cand))
            if sn == n:
                names += 1
            elif len(diffs) < DETAILS:
                diffs.append("name: board %r, schematic %r" % (n, sn))
        elif len(diffs) < DETAILS:
            parts = []
            for c in sorted(cand, key=lambda x: (x is None, x or "")):
                inner = sorted(k for k in g if snet.get(k) == c)
                extra = sorted(sgroups.get(c, set()) - g) if c else []
                parts.append("%s: %s%s" % (c or "(no net)", " ".join("%s:%s" % k for k in inner[:6]),
                                           ("  +sch only " + " ".join("%s:%s" % k for k in extra[:6])) if extra else ""))
            diffs.append("net %r (%d pads) -> %s" % (n, len(g), "; ".join(parts)))

    # schematic connections between pads the board leaves without a net
    bnet = {bmap[k]: n for k, n in bpads.items() if k in bmap}
    stray = 0
    for n, g in sgroups.items():
        if len(g) > 1 and not any(bnet.get(k) for k in g):
            stray += 1
            if len(diffs) < DETAILS:
                diffs.append("schematic net %r joins pads without a board net: %s"
                             % (n, " ".join("%s:%s" % k for k in sorted(g)[:6])))

    bad = len(bgroups) - same + stray + len(missing)
    print("%s: board nets %d, same pads %d, same name %d, pads %d, board pads without a schematic part %d%s"
          % (stem, len(bgroups), same, names, len(bmap), len(missing),
             (", schematic-only nets %d" % stray) if stray else ""))
    for d in diffs + missing[:DETAILS]:
        print("    " + d)
    totals["nets"] += len(bgroups)
    totals["same"] += same
    totals["names"] += names
    totals["pads"] += len(bmap)
    totals["missing"] += len(missing)
    if bad:
        failures += 1

print("total: board nets %(nets)d, same pads %(same)d, same name %(names)d, pads %(pads)d, "
      "board pads without a schematic part %(missing)d" % totals)
sys.exit(1 if failures else 0)
