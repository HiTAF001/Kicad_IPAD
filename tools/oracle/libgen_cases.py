"""Turn KiCad's package data (kicad-library-tools, data/package) into Netloom package specs.

    python libgen_cases.py <generator>/data/package cases.json [--chips <generator>/data/SMD_2terminal_chip_molded]
                           [--dpak <generator>/data/package/TO_SOT/SMD/DPAK_config.yaml]

The KiCad footprint library is generated from YAML files of datasheet / JEDEC dimensions
(https://gitlab.com/kicad/libraries/kicad-library-tools). This reads the gull-wing (SOIC, SSOP,
TSSOP, SOT, QFP) and no-lead (QFN, DFN) files and writes, for every package Netloom's generator
can describe, the spec `kpcli fpgen` takes plus the names the KiCad footprint may have. The
dimensions are only test input for tools/oracle/libgen_compare.py; nothing of KiCad's is copied
into Netloom. Packages with options Netloom has no counterpart for (custom pad sizes, pull-back
terminals, chamfered corner pins, ...) are listed as skipped with the reason.
--chips adds the two-terminal R / C / L chips (normal and _HandSolder), --dpak the TO-252 style
packages (TO-252, TO-263, TO-268, ATPAK; tab numbered on its own, linked to the centre lead, and
centre lead cut).
Needs PyYAML (system python, not KiCad's).
"""
import json
import os
import re
import sys

import yaml

GULLWING = ["soic.yaml", "ssop.yaml", "lssop_tssop_vssop_wssop.yaml", "sot.yaml", "qfp_lqfp_tqfp_vqfp_wqfp.yaml"]
NO_LEAD_PATTERNS = [r"^qfn.*\.yaml$", r"^dfn_.*\.yaml$"]

# options that change the land pattern in ways the spec cannot express
UNSUPPORTED = ["pad_overrides", "EP_size_x_overwrite", "EP_mask_x", "chamfer_edge_pins", "lead_to_edge",
               "hidden_pins", "pad_size_y_overwrite", "pad_to_pad_min_x_overwrite", "pad_to_pad_max_x_overwrite",
               "pad_width", "pad_length", "pad_center_to_center_x", "pad_center_to_center_y", "lead_len_V",
               "lead_len_H", "top_slug", "EP_center_x", "EP_center_y", "body_to_inside_lead_edge",
               "edge_heel_reduction", "EP_size_x_min", "paste_margin", "lead_center_to_center_x",
               "lead_center_to_center_y", "lead_width_min", "lead_len_min", "force_small_pitch_ipc_definition",
               "EP_pin_number"]


def dim(v):
    """KiCad's dimension notations -> [min, nom, max], or None."""
    if v is None:
        return None
    if isinstance(v, (int, float)):
        return [float(v)] * 3
    if isinstance(v, str):
        s = v.strip()
        m = re.match(r"^([\d.]+)\s*\+/-\s*([\d.]+)$", s)
        if m:
            n, t = float(m.group(1)), float(m.group(2))
            return [n - t, n, n + t]
        parts = [p.strip() for p in s.split("..")]
        try:
            nums = [float(p) for p in parts]
        except ValueError:
            return None
        if len(nums) == 1:
            return nums * 3
        if len(nums) == 2:
            return [nums[0], (nums[0] + nums[1]) / 2, nums[1]]
        if len(nums) == 3:
            return nums
        return None
    if isinstance(v, dict):
        nom, lo, hi, tol = v.get("nominal"), v.get("minimum"), v.get("maximum"), v.get("tolerance")
        if nom is not None and tol is not None:
            if isinstance(tol, (int, float)):
                return [nom - tol, nom, nom + tol]
            a, b = tol
            if a < 0:
                return [nom + a, nom, nom + b]
            if b < 0:
                return [nom + b, nom, nom + a]
            return [nom - a, nom, nom + b]
        if lo is not None and hi is not None:
            return [lo, nom if nom is not None else (lo + hi) / 2, hi]
        if nom is not None:
            return [float(nom)] * 3
    return None


def resolve(entries, key, seen=()):
    e = dict(entries[key])
    parent = e.pop("inherit", None)
    if parent and parent in entries and parent not in seen:
        base = resolve(entries, parent, seen + (key,))
        base.update(e)
        e = base
    return e


def convert(key, e, no_lead):
    for opt in UNSUPPORTED:
        if opt in e:
            return None, opt
    if e.get("ipc_class", "qfn") != "qfn":
        return None, "ipc_class " + str(e.get("ipc_class"))
    px, py = int(e.get("num_pins_x", 0) or 0), int(e.get("num_pins_y", 0) or 0)
    quad = px > 0
    if py == 0:
        return None, "pins only on top and bottom"
    spec = {
        "family": ("QFN" if quad else "DFN") if no_lead else ("QFP" if quad else "SOIC"),
        "pins_x": px,
        "pins_y": py,
        "pitch": float(e["pitch"]),
        "body_x": dim(e.get("body_size_x")),
        "body_y": dim(e.get("body_size_y")),
        "lead_length": dim(e.get("lead_len")),
        "lead_width": dim(e.get("lead_width")),
    }
    if not no_lead:
        spec["lead_span_x"] = dim(e.get("overall_size_x"))
        if quad:
            spec["lead_span_y"] = dim(e.get("overall_size_y", e.get("overall_size_x")))
    if e.get("deleted_pins"):
        spec["deleted_pins"] = [int(p) for p in e["deleted_pins"]]
    if "EP_size_x" in e:
        spec["ep_x"] = dim(e["EP_size_x"])[1]
        spec["ep_y"] = dim(e.get("EP_size_y", e["EP_size_x"]))[1]
        grid = e.get("EP_num_paste_pads", 1)
        spec["ep_paste_grid"] = [grid, grid] if isinstance(grid, int) else [int(grid[0]), int(grid[1])]
        spec["paste_coverage"] = float(e.get("EP_paste_coverage", 0.65))
    density = str(e.get("ipc_density", "nominal")).lower()
    spec["density"] = {"least": "C", "most": "A"}.get(density, "B")
    for k in ("body_x", "body_y", "lead_length", "lead_width", "lead_span_x", "lead_span_y"):
        if k in spec and spec[k] is None:
            return None, "missing " + k
    names = []
    if e.get("custom_name_format"):
        names.append(str(e["custom_name_format"]))
    names.append(key)
    # the plain variant of a _ThermalVias entry is the one to compare (no via pads)
    names = list(dict.fromkeys(n[: -len("_ThermalVias")] if n.endswith("_ThermalVias") else n for n in names))
    note = "kicad heel_reduction %s" % e["heel_reduction"] if "heel_reduction" in e else ""
    return {"key": key, "names": names, "spec": spec, "note": note}, None


# KiCad's chip groups (SMD_2terminal_chip_molded/part_definitions.yaml): size files, later ones
# overriding earlier entries; the smallest sizes (01005, 0201) form their own group
CHIP_GROUPS = [("R", ["resistor_chip.yaml", "resistor_chip_smaller_0603.yaml"]), ("R", ["default_chip_smaller_0402.yaml"]),
               ("C", ["capacitor_chip.yaml", "capacitor_chip_smaller_0603.yaml"]), ("C", ["default_chip_smaller_0402.yaml"]),
               ("L", ["default_chip.yaml", "default_chip_smaller_0603.yaml", "inductor.yaml"]),
               ("L", ["default_chip_smaller_0402.yaml"])]
DPAK_SERIES = ["TO-252", "TO-263", "TO-268", "ATPAK"]


def chip_cases(folder):
    cases = []
    for prefix, files in CHIP_GROUPS:
        sizes = {}
        for f in files:
            with open(os.path.join(folder, f), encoding="utf-8") as fh:
                sizes.update(yaml.safe_load(fh))
        for key, e in sizes.items():
            imperial, metric = str(e["code_imperial"]), str(e["code_metric"])
            spec = {"family": prefix, "size": imperial, "body_x": dim(e.get("body_length")),
                    "body_y": dim(e.get("body_width"))}
            for theirs, ours in (("body_length", "body_x"), ("body_width", "body_y"),
                                 ("terminal_length", "lead_length"), ("terminator_spacing", "terminal_spacing")):
                v = dim(e.get(theirs))
                if v is None:
                    v = dim({k[len(theirs) + 1:]: x for k, x in e.items() if k.startswith(theirs + "_")} or None)
                if v is not None:
                    spec[ours] = v
            if "terminal_spacing" in spec:
                spec.pop("lead_length", None)
            base = "%s_%s_%sMetric" % (prefix, imperial, metric)
            cases.append({"key": base, "names": [base], "spec": spec, "note": "chip", "file": "chip"})
            cases.append({"key": base + "_HandSolder", "names": [base + "_Pad*_HandSolder"],
                          "spec": dict(spec, hand_solder=True), "note": "chip, hand soldering", "file": "chip"})
    return cases


def dpak_cases(path):
    cases = []
    with open(path, encoding="utf-8") as fh:
        docs = list(yaml.safe_load_all(fh))
    for d in docs:
        b = d["base"]
        if b["series"] not in DPAK_SERIES:
            continue
        fp, dev = b["footprint"], b["device"]
        for v in d["variants"]:
            n = v["pins"]
            centre = 1 + n // 2
            spec = {"family": b["series"], "pins": n, "pitch": v["pitch_mm"],
                    "lead_pad": [v["pad"]["x_mm"], v["pad"]["y_mm"]], "tab_pad": [fp["tab"]["x_mm"], fp["tab"]["y_mm"]],
                    "land_length": fp["x_mm"], "paste_gutter": fp.get("paste_gutter_mm", 0.3),
                    "lead_span_x": dev["x_mm"], "body_x": dev["body"]["x_mm"], "body_y": dev["body"]["y_mm"],
                    "tab_length": dev["tab"]["x_mm"], "tab_width": dev["tab"]["y_mm"],
                    "tab_project": dev["tab"]["project_x_mm"], "lead_length": v["pin"]["x_mm"],
                    "lead_width": v["pin"]["y_mm"]}
            variants = []
            if "uncut" in v["centre_pin"]:
                variants += [("%s-%d_TabPin%d" % (b["series"], n, n + 1), dict(spec, tab_pin=n + 1)),
                             ("%s-%d_TabPin%d" % (b["series"], n, centre), dict(spec, tab_pin=centre))]
            if "cut" in v["centre_pin"]:
                variants.append(("%s-%d" % (b["series"], n - 1), dict(spec, cut_centre=True)))
            for name, s in variants:
                cases.append({"key": name, "names": [name], "spec": s, "note": "DPAK", "file": os.path.basename(path)})
    return cases


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    flags = {}
    for flag in ("--chips", "--dpak"):
        if flag in sys.argv:
            flags[flag] = sys.argv[sys.argv.index(flag) + 1]
            args.remove(flags[flag])
    data, out = args[0], args[1]
    cases, skipped = [], []
    files = [os.path.join(data, "gullwing", f) for f in GULLWING]
    nl_dir = os.path.join(data, "no_lead")
    files += [os.path.join(nl_dir, f) for f in sorted(os.listdir(nl_dir))
              if any(re.match(p, f) for p in NO_LEAD_PATTERNS)]
    for path in files:
        if not os.path.exists(path):
            print("missing", path)
            continue
        with open(path, encoding="utf-8") as fh:
            entries = yaml.safe_load(fh)
        no_lead = os.sep + "no_lead" + os.sep in path
        defaults = entries.get("default_parameters", {})
        for key in entries:
            if key == "default_parameters" or not isinstance(entries[key], dict):
                continue
            e = dict(defaults)
            e.update(resolve(entries, key))
            try:
                case, why = convert(key, e, no_lead)
            except (KeyError, TypeError, ValueError, IndexError) as exc:
                case, why = None, "unreadable: %r" % exc
            if case:
                case["file"] = os.path.basename(path)
                cases.append(case)
            else:
                skipped.append({"key": key, "file": os.path.basename(path), "why": why})
    if "--chips" in flags:
        cases += chip_cases(flags["--chips"])
    if "--dpak" in flags:
        cases += dpak_cases(flags["--dpak"])
    with open(out, "w", encoding="utf-8") as fh:
        json.dump({"cases": cases, "skipped": skipped}, fh, indent=1)
    print("%d cases, %d skipped -> %s" % (len(cases), len(skipped), out))


if __name__ == "__main__":
    main()
