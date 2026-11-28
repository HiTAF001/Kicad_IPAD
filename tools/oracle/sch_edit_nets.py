#!/usr/bin/env python3
"""Check a schematic edit against KiCad: kicad-cli's netlist of the edited project must match the
original one (or differ, with --expect-diff), and kpcli's netlist of the edited project must match
kicad-cli's.

usage: sch_edit_nets.py <kpcli> <root.kicad_sch> <workdir> [--expect-diff] [--verbose N] -- ops...
The ops are passed to `kpcli schedit <root> <workdir>/edited --all`. Needs kicad-cli on PATH.
Exit code: 0 when every check holds, 1 otherwise.
"""
import os, subprocess, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from sch_net_compare import kicad_nets, our_nets  # noqa: E402


def show(nodes):
    return " ".join(sorted(r + ":" + p for r, p in nodes))[:300]


def compare(title, a, b, a_name, b_name, verbose):
    """Print the differences between two {pin set: net name} maps; True when equal."""
    renamed = [(a[s], b[s]) for s in a if s in b and a[s] != b[s]]
    a_only = [s for s in a if s not in b]
    b_only = [s for s in b if s not in a]
    same = sum(1 for s in a if s in b and a[s] == b[s])
    print(f"{title}: equal {same}, renamed {len(renamed)}, {a_name}-only {len(a_only)}, {b_name}-only {len(b_only)}")
    for x, y in renamed[:verbose]:
        print(f"    name  {a_name} {x!r}  {b_name} {y!r}")
    for s in a_only[:verbose]:
        print(f"    {a_name} {a[s]!r}: {show(s)}")
    for s in b_only[:verbose]:
        print(f"    {b_name} {b[s]!r}: {show(s)}")
    return not renamed and not a_only and not b_only


def main():
    if "--" not in sys.argv or len(sys.argv) < 5:
        print(__doc__)
        return 2
    sep = sys.argv.index("--")
    head, ops = sys.argv[1:sep], sys.argv[sep + 1:]
    kpcli, root, work = head[0], os.path.abspath(head[1]), os.path.abspath(head[2])
    expect_diff = "--expect-diff" in head
    verbose = int(head[head.index("--verbose") + 1]) if "--verbose" in head else 5
    edited_dir = os.path.join(work, "edited")
    os.makedirs(work, exist_ok=True)

    r = subprocess.run([kpcli, "schedit", root, edited_dir, "--all"] + ops, capture_output=True, text=True,
                       timeout=300)
    print(r.stdout.strip())
    if r.returncode != 0:
        print(f"kpcli schedit failed ({r.returncode}): {r.stderr.strip()}")
        return 1

    edited = os.path.join(edited_dir, os.path.basename(root))
    before = kicad_nets(root, work)
    after = kicad_nets(edited, work)
    ours = our_nets(kpcli, edited)
    if before is None or after is None or ours is None:
        print("netlist failed: " + ", ".join(n for n, v in (("kicad before", before), ("kicad after", after),
                                                            ("kpcli after", ours)) if v is None))
        return 1

    kept = compare("kicad before/after", before, after, "before", "after", verbose)
    agree = compare("edited: kicad/kpcli", after, ours, "kicad", "kpcli", verbose)
    ok = agree and (not kept if expect_diff else kept)
    print("OK" if ok else "FAILED" + (" (a change was expected)" if expect_diff and kept else ""))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
