"""Check Netloom's symbol generator (kpcli symgen) against KiCad 10.

    python symgen_check.py <kpcli> <kicad-cli> <KiCad symbols dir> <work dir>
                           [--libs 74xx,MCU_ST_STM32F1,...] [--max N] [--report out.md]

For every single-unit symbol of the chosen KiCad libraries (default: a mix of logic, interface,
regulator, MCU and sensor libraries) the pin list (number, name, electrical type, shape, hidden)
is handed to `kpcli symgen` twice: once without sides (Netloom picks them from the types) and once
with the sides KiCad's own symbol uses. All results go into one library, which `kicad-cli sym
upgrade` reads and writes again: the checks run on KiCad's own output, so a symbol KiCad cannot
read fails. Checked:

- the pins KiCad wrote are the pins asked for (number, name, type, shape, hidden);
- every pin end is on the 100 mil (2.54 mm) grid and the pin reaches the body rectangle;
- no two pins share an end point unless they are stacked power pins of the same name;
- with sides given, every pin is on its side.

Only the KiCad library's pin lists are used as input; no KiCad drawing is copied. Uses the
system python (no packages).
"""
import json
import os
import re
import subprocess
import sys

DEFAULT_LIBS = ["74xx", "4xxx", "Interface_UART", "Interface_CAN_LIN", "Regulator_Linear", "Regulator_Switching",
                "Amplifier_Operational", "Comparator", "Sensor_Temperature", "Memory_EEPROM", "Timer",
                "MCU_Microchip_ATtiny", "MCU_Microchip_ATmega", "MCU_ST_STM32F0", "Driver_Motor", "Logic_LevelTranslator"]
GRID = 2.54
EPS = 1e-6


def tokenize(text):
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if c in " \t\r\n":
            i += 1
        elif c in "()":
            yield c
            i += 1
        elif c == '"':
            j, out = i + 1, []
            while text[j] != '"':
                if text[j] == "\\":
                    j += 1
                    out.append({"n": "\n", "t": "\t"}.get(text[j], text[j]))
                else:
                    out.append(text[j])
                j += 1
            yield ("s", "".join(out))
            i = j + 1
        else:
            j = i
            while j < n and text[j] not in " \t\r\n()":
                j += 1
            yield ("a", text[i:j])
            i = j


def parse(text):
    stack, top = [[]], None
    for tok in tokenize(text):
        if tok == "(":
            stack.append([])
        elif tok == ")":
            top = stack.pop()
            stack[-1].append(top)
        else:
            stack[-1].append(tok[1])
    return stack[0][0]


def kids(node, head):
    return [c for c in node if isinstance(c, list) and c and c[0] == head]


def first(node, head):
    k = kids(node, head)
    return k[0] if k else None


def flag(node, head):
    k = first(node, head)
    return k is not None and (len(k) < 2 or k[1] == "yes")


def pin_of(p):
    at = first(p, "at")
    hidden = "hide" in p[1:] or flag(p, "hide")
    return {"type": p[1], "shape": p[2], "x": float(at[1]), "y": float(at[2]), "angle": int(float(at[3])) % 360,
            "length": float(first(p, "length")[1]), "name": first(p, "name")[1], "number": first(p, "number")[1],
            "hidden": hidden}


def symbols_of(lib):
    """name -> (pins, rectangles) for top-level symbols; None for ones that are not plain single-unit parts."""
    out = {}
    for s in kids(lib, "symbol"):
        name = s[1]
        if first(s, "extends") is not None or first(s, "power") is not None:
            continue
        pins, rects, units = [], [], set()
        for u in kids(s, "symbol"):
            m = re.match(r"^.*_(\d+)_(\d+)$", u[1])
            if not m:
                continue
            unit, style = int(m.group(1)), int(m.group(2))
            if style > 1:
                continue
            if unit:
                units.add(unit)
            pins += [pin_of(p) for p in kids(u, "pin")]
            rects += kids(u, "rectangle")
        out[name] = (pins, rects, len(units) <= 1)
    return out


def side_of(angle):
    return {0: "left", 180: "right", 270: "top", 90: "bottom"}[angle]


def on_grid(v):
    return abs(v / GRID - round(v / GRID)) < EPS


def check(name, want, got, with_sides):
    problems = []
    pins, rects, _ = got
    key = lambda p: (p["number"], p["name"], p["type"], p["shape"], p["hidden"])
    at = lambda p: (round(p["x"], 4), round(p["y"], 4))
    by_number = {p["number"]: p for p in pins}

    def stacked(asked, wrote):
        """A power pin stacked under a visible one of the same name: hidden and passive (KiCad's rule)."""
        return (asked["type"] in ("power_in", "power_out") and wrote["type"] == "passive" and wrote["hidden"]
                and asked["name"] == wrote["name"] and asked["shape"] == wrote["shape"]
                and any(o is not wrote and at(o) == at(wrote) and not o["hidden"] and o["name"] == wrote["name"]
                        and o["type"] == asked["type"] for o in pins))

    missing = [w for w in want if w["number"] not in by_number
               or key(w) != key(by_number[w["number"]]) and not stacked(w, by_number[w["number"]])]
    extra = [p for p in pins if p["number"] not in {w["number"] for w in want}]
    if missing or extra:
        problems.append("pins differ: asked %s, KiCad wrote %s" % (
            [key(w) for w in missing[:2]], [key(by_number[w["number"]]) for w in missing[:2] if w["number"] in by_number]
            + [key(p) for p in extra[:2]]))
    if len(rects) != 1:
        return problems + ["%d body rectangles" % len(rects)]
    r = rects[0]
    x0, y0 = float(first(r, "start")[1]), float(first(r, "start")[2])
    x1, y1 = float(first(r, "end")[1]), float(first(r, "end")[2])
    lx, hx, ly, hy = min(x0, x1), max(x0, x1), min(y0, y1), max(y0, y1)
    ends = {}
    sides = {p["number"]: p.get("side") for p in want}
    for p in pins:
        if not (on_grid(p["x"]) and on_grid(p["y"])):
            problems.append("pin %s end off grid (%g, %g)" % (p["number"], p["x"], p["y"]))
        dx, dy = {0: (1, 0), 180: (-1, 0), 90: (0, 1), 270: (0, -1)}[p["angle"]]
        ix, iy = p["x"] + dx * p["length"], p["y"] + dy * p["length"]
        on_edge = (abs(ix - lx) < EPS or abs(ix - hx) < EPS) and ly - EPS <= iy <= hy + EPS or \
                  (abs(iy - ly) < EPS or abs(iy - hy) < EPS) and lx - EPS <= ix <= hx + EPS
        if not on_edge:
            problems.append("pin %s does not reach the body" % p["number"])
        ends.setdefault((round(p["x"], 4), round(p["y"], 4)), []).append(p)
        if with_sides and sides.get(p["number"]) and side_of(p["angle"]) != sides[p["number"]]:
            problems.append("pin %s on the %s side, asked %s" % (p["number"], side_of(p["angle"]), sides[p["number"]]))
    for at, group in ends.items():
        if len(group) > 1:
            names = {g["name"] for g in group}
            visible = [g for g in group if not g["hidden"]]
            if len(names) > 1 or len(visible) > 1 or not all(g["type"] in ("power_in", "power_out", "passive")
                                                              for g in group):
                problems.append("pins %s share an end point" % ",".join(g["number"] for g in group))
    return problems


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    opts = dict(zip(sys.argv[1:], sys.argv[2:]))
    kpcli, kicad_cli, symdir, work = args[:4]
    libs = opts.get("--libs", ",".join(DEFAULT_LIBS)).split(",")
    limit = int(opts.get("--max", "100000"))
    os.makedirs(work, exist_ok=True)
    cases = []
    for lib in libs:
        path = os.path.join(symdir, lib + ".kicad_sym")
        if not os.path.exists(path):
            print("missing", path)
            continue
        with open(path, encoding="utf-8") as fh:
            syms = symbols_of(parse(fh.read()))
        for name, (pins, _, single) in sorted(syms.items()):
            numbers = [p["number"] for p in pins]
            if not single or len(pins) < 2 or len(set(numbers)) != len(numbers) or len(cases) >= limit:
                continue
            safe = re.sub(r"[^A-Za-z0-9_.+-]", "_", lib + "__" + name)
            for with_sides in (False, True):
                want = [{"number": p["number"], "name": p["name"], "type": p["type"], "shape": p["shape"],
                         "hidden": p["hidden"], **({"side": side_of(p["angle"])} if with_sides else {})} for p in pins]
                cases.append({"lib": lib, "symbol": name, "name": safe + ("__sides" if with_sides else ""),
                              "with_sides": with_sides, "pins": want})
    # one library per KiCad library keeps each `kpcli symlib` step small
    failed = []
    for lib in libs:
        combined = os.path.join(work, "Netloom_%s.kicad_sym" % lib)
        if os.path.exists(combined):
            os.remove(combined)
    for c in cases:
        combined = os.path.join(work, "Netloom_%s.kicad_sym" % c["lib"])
        spec_path, one = os.path.join(work, "spec.json"), os.path.join(work, "one.kicad_sym")
        with open(spec_path, "w", encoding="utf-8") as fh:
            json.dump({"name": c["name"], "value": c["symbol"], "pins": c["pins"]}, fh)
        r = subprocess.run([kpcli, "symgen", spec_path, one], capture_output=True, text=True)
        if r.returncode != 0:
            failed.append((c["name"], (r.stdout + r.stderr).strip()))
            continue
        r = subprocess.run([kpcli, "symlib", combined if os.path.exists(combined) else "-new", one, combined],
                           capture_output=True, text=True)
        if r.returncode != 0:
            failed.append((c["name"], "symlib: " + (r.stdout + r.stderr).strip()))
    got = {}
    for lib in sorted({c["lib"] for c in cases}):
        combined = os.path.join(work, "Netloom_%s.kicad_sym" % lib)
        upgraded = os.path.join(work, "upgraded_%s.kicad_sym" % lib)
        if os.path.exists(upgraded):
            os.remove(upgraded)
        r = subprocess.run([kicad_cli, "sym", "upgrade", combined, "--output", upgraded, "--force"],
                           capture_output=True, text=True)
        if r.returncode != 0 or not os.path.exists(upgraded):
            print("kicad-cli could not read %s:" % combined, r.stdout, r.stderr)
            sys.exit(1)
        with open(upgraded, encoding="utf-8") as fh:
            got.update(symbols_of(parse(fh.read())))
    results = []
    for c in cases:
        if any(f[0] == c["name"] for f in failed):
            continue
        if c["name"] not in got:
            results.append((c, ["missing in KiCad's output"]))
            continue
        results.append((c, check(c["name"], c["pins"], got[c["name"]], c["with_sides"])))
    bad = [(c, p) for c, p in results if p]
    pins = sum(len(c["pins"]) for c, _ in results)
    lines = ["# Netloom symgen vs KiCad 10", "",
             "%d symbols from %d KiCad libraries, each without and with KiCad's sides: %d generated, %d pins; "
             "KiCad read and rewrote the library (kicad-cli sym upgrade)." % (
                 len(cases) // 2, len(libs), len(results), pins), "",
             "- symbols without problems: %d / %d" % (len(results) - len(bad), len(results)),
             "- generator errors: %d" % len(failed), ""]
    for name, msg in failed[:40]:
        lines.append("- FAILED %s: %s" % (name, msg))
    for c, p in bad[:80]:
        lines.append("- %s / %s%s: %s" % (c["lib"], c["symbol"], " (sides)" if c["with_sides"] else "", "; ".join(p[:3])))
    report = "\n".join(lines) + "\n"
    print(report)
    if "--report" in opts:
        with open(opts["--report"], "w", encoding="utf-8") as fh:
            fh.write(report)
    sys.exit(1 if bad or failed else 0)


if __name__ == "__main__":
    main()
