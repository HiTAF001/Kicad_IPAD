"""Compare Netloom's generated footprints with KiCad 10's own library (run with KiCad's python).

    python libgen_compare.py <kpcli> <KiCad footprints dir> <work dir> [cases.json] [--report out.md]

Each case is a package described by its datasheet / JEDEC dimensions (the built-in list below,
plus the cases libgen_cases.py converts from KiCad's package data). kpcli fpgen writes the
footprint into <work dir>/Netloom.pretty; pcbnew then loads it and KiCad's footprint of the same
name, and the two are compared (the name Netloom makes up is checked against KiCad's too):
  pads       number, type, shape, layers, position, size, corner ratio, drill (exact = within 1 um)
  paste      exposed pad paste openings (position and size)
  courtyard  bounding box of F.Courtyard
  fab        bounding box of F.Fab (body outline)
  silk       bounding box of F.Silkscreen (informational: the pin 1 mark is placed differently)
pcbnew loading our file also checks that KiCad reads what Netloom writes.
"""
import fnmatch
import json
import os
import subprocess
import sys

import pcbnew

NM = 1e-6  # mm per nm
TOL = 0.001  # mm

# Built-in cases: JEDEC / datasheet dimensions [min, nom, max] in mm.
SOIC_N = {"body_x": [3.8, 3.9, 4.0], "lead_span_x": [5.8, 6.0, 6.2], "lead_length": [0.4, 0.835, 1.27],
          "lead_width": [0.31, 0.41, 0.51], "pitch": 1.27}
TSSOP = {"body_x": [4.3, 4.4, 4.5], "lead_span_x": [6.2, 6.4, 6.6], "lead_length": [0.45, 0.6, 0.75],
         "lead_width": [0.19, 0.245, 0.3], "pitch": 0.65}
QFN_05 = {"lead_width": [0.18, 0.24, 0.3], "pitch": 0.5}
BUILTIN = [
    # JEDEC MS-012 AA / AB / AC
    ("SOIC-8_3.9x4.9mm_P1.27mm", dict(SOIC_N, family="SOIC", pins=8, body_y=[4.8, 4.9, 5.0])),
    ("SOIC-14_3.9x8.7mm_P1.27mm", dict(SOIC_N, family="SOIC", pins=14, body_y=[8.55, 8.65, 8.75])),
    ("SOIC-16_3.9x9.9mm_P1.27mm", dict(SOIC_N, family="SOIC", pins=16, body_y=[9.8, 9.9, 10.0])),
    # JEDEC MO-153 AB-1 / AC / AE
    ("TSSOP-14_4.4x5mm_P0.65mm", dict(TSSOP, family="TSSOP", pins=14, body_y=[4.9, 5.0, 5.1])),
    ("TSSOP-16_4.4x5mm_P0.65mm", dict(TSSOP, family="TSSOP", pins=16, body_y=[4.9, 5.0, 5.1])),
    ("TSSOP-20_4.4x6.5mm_P0.65mm", dict(TSSOP, family="TSSOP", pins=20, body_y=[6.4, 6.5, 6.6])),
    # JEDEC TO-236 AB (SOT-23), MO-178 AA / AB (SOT-23-5 / -6)
    ("SOT-23", {"family": "SOT-23", "pins": 3, "pitch": 0.95, "body_x": [1.2, 1.3, 1.4], "body_y": [2.8, 2.9, 3.04],
                "lead_span_x": [2.1, 2.37, 2.64], "lead_length": [0.4, 0.5, 0.6], "lead_width": [0.3, 0.4, 0.5]}),
    ("SOT-23-5", {"family": "SOT-23", "pins": 5, "pitch": 0.95, "body_x": 1.6, "body_y": 2.9, "lead_span_x": 2.8,
                  "lead_length": [0.3, 0.45, 0.6], "lead_width": [0.3, 0.4, 0.5]}),
    ("SOT-23-6", {"family": "SOT-23", "pins": 6, "pitch": 0.95, "body_x": 1.6, "body_y": 2.9, "lead_span_x": 2.8,
                  "lead_length": [0.3, 0.45, 0.6], "lead_width": [0.3, 0.4, 0.5]}),
    # QFN (ST TSV521 / JEDEC MO-220 VGGD / VHHD)
    ("QFN-16-1EP_3x3mm_P0.5mm_EP1.7x1.7mm", dict(QFN_05, family="QFN", pins=16, body_x=[2.9, 3.0, 3.1],
                                                  lead_length=[0.3, 0.4, 0.5], ep_x=1.7, ep_y=1.7,
                                                  ep_paste_grid=[2, 2])),
    ("QFN-32-1EP_5x5mm_P0.5mm_EP3.45x3.45mm", dict(QFN_05, family="QFN", pins=32, body_x=[4.9, 5.0, 5.1],
                                                    lead_length=[0.3, 0.4, 0.5], ep_x=3.45, ep_y=3.45,
                                                    ep_paste_grid=[3, 3])),
    # DIP: 2.54 mm pitch, 0.8 mm holes, 1.6 mm pads (the KiCad library's standard)
    ("DIP-8_W7.62mm", {"family": "DIP", "pins": 8}),
    ("DIP-14_W7.62mm", {"family": "DIP", "pins": 14}),
    ("DIP-16_W7.62mm", {"family": "DIP", "pins": 16}),
    ("DIP-28_W15.24mm", {"family": "DIP", "pins": 28, "row_spacing": 15.24, "body_x": 14.73}),
]


LIBRARIES = ("Package_", "Resistor_SMD", "Capacitor_SMD", "Inductor_SMD")


def find_library_footprint(fpdir, names):
    # the _ThermalVias variants add via pads Netloom does not make; compare the plain one.
    # A name with * (hand-soldering chips carry their pad size) matches the library's file names.
    for name in names:
        if name.endswith("_ThermalVias"):
            continue
        for lib in sorted(os.listdir(fpdir)):
            if not lib.startswith(LIBRARIES):
                continue
            if "*" in name:
                hits = sorted(f[:-10] for f in os.listdir(os.path.join(fpdir, lib))
                              if f.endswith(".kicad_mod") and fnmatch.fnmatchcase(f[:-10], name))
                if hits:
                    return os.path.join(fpdir, lib), hits[0]
            elif os.path.exists(os.path.join(fpdir, lib, name + ".kicad_mod")):
                return os.path.join(fpdir, lib), name
    return None, None


def describe(fp):
    pads = []
    for p in fp.Pads():
        pos, size = p.GetPosition(), p.GetSize(pcbnew.F_Cu)
        shape = p.GetShape(pcbnew.F_Cu)
        pads.append({
            "number": p.GetNumber(),
            "attr": int(p.GetAttribute()),
            "shape": int(shape),
            "x": pos.x * NM, "y": pos.y * NM, "w": size.x * NM, "h": size.y * NM,
            "rratio": p.GetRoundRectRadiusRatio(pcbnew.F_Cu) if shape == pcbnew.PAD_SHAPE_ROUNDRECT else 0.0,
            "drill": p.GetDrillSize().x * NM,
            "layers": sorted(pcbnew.BOARD.GetStandardLayerName(l) for l in p.GetLayerSet().Seq()),
        })
    boxes = {}
    for g in fp.GraphicalItems():
        if not isinstance(g, pcbnew.PCB_SHAPE):
            continue
        bb = g.GetBoundingBox()
        w = g.GetWidth() / 2
        box = [(bb.GetLeft() + w) * NM, (bb.GetTop() + w) * NM, (bb.GetRight() - w) * NM, (bb.GetBottom() - w) * NM]
        layer = g.GetLayerName()
        old = boxes.get(layer)
        boxes[layer] = box if old is None else [min(old[0], box[0]), min(old[1], box[1]),
                                                max(old[2], box[2]), max(old[3], box[3])]
    return {"pads": pads, "boxes": boxes, "attributes": fp.GetAttributes()}


def box_error(a, b):
    if a is None or b is None:
        return None if a is None and b is None else float("inf")
    return max(abs(x - y) for x, y in zip(a, b))


def compare(ref, ours):
    out = {"problems": []}
    ref_num = [p for p in ref["pads"] if p["number"]]
    our_num = [p for p in ours["pads"] if p["number"]]
    # pads may share a number (a TO-252 tab linked to the centre lead): match each one to the
    # nearest still unmatched pad of ours with that number
    by_number = {}
    for p in our_num:
        by_number.setdefault(p["number"], []).append(p)
    pos_err = size_err = ratio_err = drill_err = 0.0
    if len(ref_num) != len(our_num):
        out["problems"].append("pad count %d vs %d" % (len(ref_num), len(our_num)))
    for rp in ref_num:
        candidates = by_number.get(rp["number"])
        if not candidates:
            out["problems"].append("pad %s missing" % rp["number"])
            continue
        op = min(candidates, key=lambda o: abs(o["x"] - rp["x"]) + abs(o["y"] - rp["y"]))
        candidates.remove(op)
        pos_err = max(pos_err, abs(rp["x"] - op["x"]), abs(rp["y"] - op["y"]))
        size_err = max(size_err, abs(rp["w"] - op["w"]), abs(rp["h"] - op["h"]))
        ratio_err = max(ratio_err, abs(rp["rratio"] - op["rratio"]))
        drill_err = max(drill_err, abs(rp["drill"] - op["drill"]))
        for k in ("attr", "shape", "layers"):
            if rp[k] != op[k]:
                out["problems"].append("pad %s %s %s vs %s" % (rp["number"], k, rp[k], op[k]))
    ref_paste = [p for p in ref["pads"] if not p["number"]]
    our_paste = [p for p in ours["pads"] if not p["number"]]
    paste_err = 0.0
    if len(ref_paste) != len(our_paste):
        out["problems"].append("paste openings %d vs %d" % (len(ref_paste), len(our_paste)))
    else:
        for rp in ref_paste:
            op = min(our_paste, key=lambda o: abs(o["x"] - rp["x"]) + abs(o["y"] - rp["y"]))
            paste_err = max(paste_err, abs(rp["x"] - op["x"]), abs(rp["y"] - op["y"]), abs(rp["w"] - op["w"]),
                            abs(rp["h"] - op["h"]))
    out.update(pos=pos_err, size=size_err, rratio=ratio_err, drill=drill_err, paste=paste_err)
    for key, layer in (("courtyard", "F.Courtyard"), ("fab", "F.Fab"), ("silk", "F.Silkscreen")):
        out[key] = box_error(ref["boxes"].get(layer), ours["boxes"].get(layer))
    out["pads_exact"] = not out["problems"] and max(pos_err, size_err, drill_err, paste_err) <= TOL and ratio_err <= 1e-4
    return out


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    report = sys.argv[sys.argv.index("--report") + 1] if "--report" in sys.argv else None
    if report in args:
        args.remove(report)
    kpcli, fpdir, work = args[0], args[1], args[2]
    # KiCad's own package data first; the built-in cases fill in what it does not cover (DIP)
    cases, skipped_input = [], 0
    if len(args) > 3:
        with open(args[3], encoding="utf-8") as fh:
            data = json.load(fh)
        cases = list(data["cases"])
        skipped_input = len(data.get("skipped", []))
    covered = {n for c in cases for n in c["names"]}
    cases += [{"key": n, "names": [n], "spec": s, "note": "built-in", "builtin": True}
              for n, s in BUILTIN if n not in covered]
    lib = os.path.join(work, "Netloom.pretty")
    os.makedirs(lib, exist_ok=True)
    results, no_reference, failed = [], [], []
    for case in cases:
        ref_dir, ref_name = find_library_footprint(fpdir, case["names"])
        if not ref_dir:
            no_reference.append(case["key"])
            continue
        spec = dict(case["spec"])
        spec_path = os.path.join(work, "spec.json")
        with open(spec_path, "w", encoding="utf-8") as fh:
            json.dump(spec, fh)
        r = subprocess.run([kpcli, "fpgen", spec_path, os.path.join(lib, ref_name + ".kicad_mod")], capture_output=True,
                           text=True)
        if r.returncode != 0:
            failed.append((ref_name, r.stderr.strip()))
            continue
        ours = pcbnew.FootprintLoad(lib, ref_name)
        ref = pcbnew.FootprintLoad(ref_dir, ref_name)
        if ours is None:
            failed.append((ref_name, "pcbnew cannot load the generated file"))
            continue
        res = compare(describe(ref), describe(ours))
        our_name = r.stdout.split(" -> ")[0].strip()
        res.update(name=ref_name, library=os.path.basename(ref_dir), builtin=case.get("builtin", False),
                   note=case.get("note", ""), warnings=r.stderr.strip(), our_name=our_name,
                   name_ok=our_name == ref_name)
        results.append(res)

    def fmt(v):
        return "-" if v is None else ("inf" if v == float("inf") else "%.3f" % v)

    exact = [r for r in results if r["pads_exact"]]
    court = [r for r in results if r["courtyard"] is not None and r["courtyard"] <= 0.011]
    fab = [r for r in results if r["fab"] is not None and r["fab"] <= TOL]
    named = [r for r in results if r["name_ok"]]
    lines = ["# Netloom fpgen vs KiCad 10 library", "",
             "%d footprints compared (%d built-in), %d without a KiCad footprint of that name, %d failed, "
             "%d KiCad data entries not convertible." % (len(results), sum(r["builtin"] for r in results),
                                                         len(no_reference), len(failed), skipped_input), "",
             "- pads identical (number, type, shape, layers; position, size, drill, paste within 1 um): %d / %d"
             % (len(exact), len(results)),
             "- courtyard box within 0.01 mm: %d / %d" % (len(court), len(results)),
             "- fab (body) box identical: %d / %d" % (len(fab), len(results)),
             "- name Netloom makes up = KiCad's: %d / %d" % (len(named), len(results)), "",
             "| footprint | pads | pos | size | ratio | paste | courtyard | fab | silk | notes |",
             "|---|---|---|---|---|---|---|---|---|---|"]
    for r in sorted(results, key=lambda r: (not r["builtin"], r["pads_exact"], r["name"])):
        notes = "; ".join(r["problems"][:3] + ([r["note"]] if r["note"] and r["note"] != "built-in" else [])
                          + ([] if r["name_ok"] else ["name " + r["our_name"]]))
        lines.append("| %s%s | %s | %s | %s | %s | %s | %s | %s | %s | %s |" % (
            r["name"], " *" if r["builtin"] else "", "ok" if r["pads_exact"] else "DIFF", fmt(r["pos"]), fmt(r["size"]),
            "%.4f" % r["rratio"], fmt(r["paste"]), fmt(r["courtyard"]), fmt(r["fab"]), fmt(r["silk"]), notes))
    if failed:
        lines += ["", "Failed:"] + ["- %s: %s" % f for f in failed]
    text = "\n".join(lines) + "\n"
    if report:
        with open(report, "w", encoding="utf-8") as fh:
            fh.write(text)
    with open(os.path.join(work, "results.json"), "w", encoding="utf-8") as fh:
        json.dump({"results": results, "no_reference": no_reference, "failed": failed}, fh, indent=1)
    print("\n".join(lines[:9]))
    bad = [r for r in results if not r["pads_exact"]]
    for r in bad[:25]:
        print("DIFF %-55s pos %s size %s ratio %.4f paste %s cy %s %s" % (
            r["name"], fmt(r["pos"]), fmt(r["size"]), r["rratio"], fmt(r["paste"]), fmt(r["courtyard"]),
            "; ".join(r["problems"][:2])))
    for f in failed[:10]:
        print("FAILED", f)


if __name__ == "__main__":
    main()
