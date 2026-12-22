#!/usr/bin/env python3
"""Check kpcli cross (both ways) across every KiCad 10 demo that has a PCB and schematic.

With --kicad-cli, which footprints are linked to a symbol is also compared with KiCad: the sheet
path + uuid of each component in kicad-cli's netlist against each footprint's (path ...) as pcbnew
reads it, else the same reference. Last run (2026-12-22, KiCad 10.0.4): 17 demos, 3907 of 4105
footprints linked, 0 differences from KiCad, every link the same both ways.
"""

import argparse
import os
import re
import shutil
import subprocess
import xml.etree.ElementTree as ET
import sys
import tempfile
from pathlib import Path

DEFAULT_DEMOS = Path(r"C:\Program Files\KiCad\10.0\share\kicad\demos")
DEFAULT_KPCLI = Path(r"C:\Users\fatih\.netloom-build\build-cross\kpcli.exe")


def same_ref(fp_ref: str, sym_ref: str) -> bool:
    """True when sym_ref is fp_ref or fp_ref plus a KiCad multi-unit suffix (A, B, ..., AA)."""
    if sym_ref == fp_ref:
        return True

    if not fp_ref or not sym_ref.startswith(fp_ref):
        return False

    suffix = sym_ref[len(fp_ref):]
    return bool(re.fullmatch(r"[A-Z]+", suffix))


def find_demos(demos_root: Path):
    """Yield (label, pcb_path, sch_path) for every project folder with both .kicad_pcb and .kicad_sch."""
    for dirpath, dirnames, filenames in os.walk(demos_root):
        dirnames.sort()
        folder = Path(dirpath)
        pcbs = sorted(f for f in filenames if f.endswith(".kicad_pcb"))
        schs = sorted(f for f in filenames if f.endswith(".kicad_sch"))

        if not pcbs or not schs:
            continue

        sch_set = set(schs)

        for pcb_name in pcbs:
            stem = pcb_name[:-len(".kicad_pcb")]
            cand = stem + ".kicad_sch"

            if cand in sch_set:
                sch_name = cand
            elif len(schs) == 1:
                sch_name = schs[0]
            elif (folder.name + ".kicad_sch") in sch_set:
                sch_name = folder.name + ".kicad_sch"
            else:
                continue

            rel = folder.relative_to(demos_root).as_posix()
            label = f"{rel}/{stem}" if len(pcbs) > 1 else rel
            yield label, folder / pcb_name, folder / sch_name


def parse_forward(text: str):
    """Parse `kpcli cross PCB SCHROOT` output -> {fp_idx: (fp_ref, [(sheet, sym, sym_ref), ...])}."""
    out = {}

    for line in text.splitlines():
        if not line.startswith("fp "):
            continue

        parts = line.split("\t")
        fp_idx = int(parts[0][3:])
        fp_ref = parts[1]
        rhs = parts[2] if len(parts) > 2 else "-"
        syms = []

        if rhs != "-":
            for tok in rhs.split(" "):
                if not tok:
                    continue

                s_str, i_str, ref = tok.split(":", 2)
                syms.append((int(s_str), int(i_str), ref))

        out[fp_idx] = (fp_ref, syms)

    return out


def parse_reverse(text: str):
    """Parse `kpcli cross PCB SCHROOT --symbols` output -> {(sheet, sym): (sym_ref, fp_idx, fp_ref)}."""
    out = {}

    for line in text.splitlines():
        if not line.startswith("sym "):
            continue

        parts = line.split("\t")
        s_str, i_str = parts[0][4:].split(":", 1)
        sym_ref = parts[1]
        rhs = parts[2] if len(parts) > 2 else "-"

        if rhs == "-":
            out[(int(s_str), int(i_str))] = (sym_ref, -1, "")
        else:
            fp_str, fp_ref = rhs.split(":", 1)
            out[(int(s_str), int(i_str))] = (sym_ref, int(fp_str), fp_ref)

    return out


PCBNEW_LIST = r"""
import sys
try:
    # pcbnew's missing-font warning waits in an invisible window otherwise (LoadBoard hangs)
    import wx
    _app = wx.App(False) if not wx.GetApp() else None
    wx.Log.SetActiveTarget(wx.LogStderr())
except Exception:
    pass
import pcbnew
board = pcbnew.LoadBoard(sys.argv[1])
for fp in board.GetFootprints():
    print(fp.GetPath().AsString() + "\t" + fp.GetReference())
"""


def board_footprints(pcb: Path, kicad_python: Path):
    """(path, reference) of each footprint as KiCad's own parser reads the board, in board order."""
    res = subprocess.run([str(kicad_python), "-c", PCBNEW_LIST, str(pcb)], capture_output=True, text=True,
                         encoding="utf-8", errors="replace")

    if res.returncode != 0:
        raise RuntimeError("pcbnew could not read %s (exit %d): %s" % (pcb, res.returncode, res.stderr[-300:]))
    out = []

    for line in res.stdout.splitlines():
        if "\t" in line:
            path, ref = line.split("\t", 1)
            out.append((path, ref))

    return out


def kicad_links(kicad_cli: Path, kicad_python: Path, pcb: Path, sch: Path, work_dir: Path):
    """KiCad's own answer: {footprint index: symbol references it belongs to}. A footprint belongs to
    the schematic component whose sheet path + uuid is its (path ...), as kicad-cli's netlist gives
    them; a footprint without such a path matches a component of the same reference (KiCad's
    Update PCB from Schematic). Footprint indexes are the board file's order."""
    xml_path = work_dir / "kicad_netlist.xml"
    subprocess.run([str(kicad_cli), "sch", "export", "netlist", "--format", "kicadxml", "-o", str(xml_path), str(sch)],
                   capture_output=True, check=True)
    by_path = {}
    by_ref = {}

    for comp in ET.parse(xml_path).getroot().iter("comp"):
        ref = comp.get("ref", "")
        sheet = comp.find("sheetpath")
        tstamps = (sheet.get("tstamps", "/") if sheet is not None else "/").rstrip("/")
        for ts in (comp.find("tstamps").text or "").split() if comp.find("tstamps") is not None else [comp.findtext("tstamp", "")]:
            by_path[f"{tstamps}/{ts}"] = ref
        by_ref[ref] = ref

    links = {}

    footprints = board_footprints(pcb, kicad_python)

    for idx, (path, ref) in enumerate(footprints):

        if path and path in by_path:
            links[idx] = by_path[path]
        elif ref in by_ref:
            links[idx] = ref

    return links, [ref for _, ref in footprints]


def check_demo(kpcli: Path, label: str, pcb: Path, sch: Path, work_dir: Path, kicad_cli=None, kicad_python=None):
    fwd = subprocess.run(
        [str(kpcli), "cross", str(pcb), str(sch)],
        cwd=str(work_dir),
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
    )
    rev = subprocess.run(
        [str(kpcli), "cross", str(pcb), str(sch), "--symbols"],
        cwd=str(work_dir),
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
    )

    if fwd.returncode != 0 or rev.returncode != 0:
        err = (fwd.stderr + rev.stderr).strip()
        print(f"{label}: ERROR rc=({fwd.returncode},{rev.returncode}) {err}")
        return (0, 0, 0, 1, 1)

    fp_map = parse_forward(fwd.stdout)
    sym_map = parse_reverse(rev.stdout)

    fp_total = len(fp_map)
    fp_matched = 0
    sym_matched = 0
    ref_mismatches = 0
    rt_mismatches = 0
    details = []

    for fp_idx, (fp_ref, syms) in fp_map.items():
        if not syms:
            continue

        fp_matched += 1

        for sheet, sym, sym_ref in syms:
            if not same_ref(fp_ref, sym_ref):
                ref_mismatches += 1
                details.append(f"  ref mismatch: fp {fp_idx} ({fp_ref}) -> sym {sheet}:{sym} ({sym_ref})")

            back = sym_map.get((sheet, sym))

            if back is None or back[1] != fp_idx:
                rt_mismatches += 1
                got = "missing" if back is None else f"fp {back[1]} ({back[2]})"
                details.append(f"  roundtrip mismatch: fp {fp_idx} ({fp_ref}) -> sym {sheet}:{sym} -> {got}")

    for (sheet, sym), (sym_ref, fp_idx, fp_ref) in sym_map.items():
        if fp_idx < 0:
            continue

        sym_matched += 1
        entry = fp_map.get(fp_idx)
        listed = False

        if entry is not None:
            listed = any(s == sheet and i == sym for s, i, _ in entry[1])

        if not listed:
            rt_mismatches += 1
            details.append(f"  roundtrip mismatch: sym {sheet}:{sym} ({sym_ref}) -> fp {fp_idx} ({fp_ref}) not listed")

        if not same_ref(fp_ref, sym_ref):
            ref_mismatches += 1
            details.append(f"  rev ref mismatch: sym {sheet}:{sym} ({sym_ref}) -> fp {fp_idx} ({fp_ref})")

    kicad_err = 0

    if kicad_cli:
        want, refs = kicad_links(kicad_cli, kicad_python, pcb, sch, work_dir)
        order = [fp_map[i][0] for i in sorted(fp_map)]

        if order != refs:
            kicad_err += 1
            details.append("  kicad: footprint order differs from pcbnew's, cannot compare")
            want = {}

        for fp_idx, (fp_ref, syms) in fp_map.items():
            got = bool(syms)
            expected = fp_idx in want

            if got != expected:
                kicad_err += 1
                details.append(f"  kicad: fp {fp_idx} ({fp_ref}) linked={got}, KiCad says {expected}")

        extra = set(want) - set(fp_map)

        if extra:
            kicad_err += len(extra)
            details.append(f"  kicad: {len(extra)} footprints kpcli did not list")

        rt_mismatches += kicad_err

    status = "OK" if (ref_mismatches == 0 and rt_mismatches == 0) else "FAIL"
    print(
        f"{label:45s} {status:4s}  fp={fp_matched:4d}/{fp_total:<4d}  "
        f"sym={sym_matched:4d}/{len(sym_map):<4d}  ref_err={ref_mismatches}  rt_err={rt_mismatches}"
        + (f"  kicad_err={kicad_err}" if kicad_cli else "")
    )

    for line in details[:10]:
        print(line)

    if len(details) > 10:
        print(f"  ... ({len(details) - 10} more)")

    return (fp_total, fp_matched, sym_matched, ref_mismatches, rt_mismatches)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--kpcli", type=Path, default=DEFAULT_KPCLI)
    parser.add_argument("--demos", type=Path, default=DEFAULT_DEMOS)
    parser.add_argument("--kicad-cli", type=Path, default=shutil.which("kicad-cli"),
                        help="also compare which footprints are linked with KiCad's netlist (sheet path + uuid)")
    parser.add_argument("--kicad-python", type=Path, default=Path(r"C:\Program Files\KiCad\10.0\bin\python.exe"),
                        help="KiCad's python.exe (pcbnew reads the boards)")
    args = parser.parse_args()

    if not args.kpcli.is_file():
        print(f"kpcli not found: {args.kpcli}", file=sys.stderr)
        return 2

    if not args.demos.is_dir():
        print(f"demos folder not found: {args.demos}", file=sys.stderr)
        return 2

    demos = list(find_demos(args.demos))

    if not demos:
        print(f"no demos found under {args.demos}", file=sys.stderr)
        return 2

    tot_fp = tot_fp_m = tot_sym_m = tot_ref_err = tot_rt_err = 0

    with tempfile.TemporaryDirectory(prefix="netloom_cross_", dir=tempfile.gettempdir()) as tmp:
        work_dir = Path(tmp)

        for label, pcb, sch in demos:
            fp_t, fp_m, sym_m, ref_e, rt_e = check_demo(args.kpcli, label, pcb, sch, work_dir, args.kicad_cli, args.kicad_python)
            tot_fp += fp_t
            tot_fp_m += fp_m
            tot_sym_m += sym_m
            tot_ref_err += ref_e
            tot_rt_err += rt_e

    print("-" * 92)
    print(
        f"TOTAL ({len(demos)} demos): footprints={tot_fp_m}/{tot_fp}  "
        f"symbols_matched={tot_sym_m}  ref_err={tot_ref_err}  rt_err={tot_rt_err}"
    )
    return 0 if (tot_ref_err == 0 and tot_rt_err == 0) else 1


if __name__ == "__main__":
    sys.exit(main())
