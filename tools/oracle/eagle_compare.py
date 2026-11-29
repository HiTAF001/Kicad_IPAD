"""Compare Netloom's Eagle board reader with KiCad's own Eagle importer (run with KiCad's python).

    python eagle_compare.py <kpcli> <work dir> <board.brd>... [--details N]

For every Eagle board, kicad-cli imports it (`kicad-cli pcb import --format eagle`) and
`kpcli convert` writes Netloom's conversion; pcbnew then loads both files and the items are
compared one by one: footprints (position, side, angle, library name), their pads (position,
angle, size, shape, corner ratios, drill, offset, layers, net, mask / paste margins), fields
and texts (text, position, angle, size, thickness, justification, mirroring, visibility),
graphics and keepout zones; tracks, arcs, vias, zones (outline, net, layers, priority,
clearances, keepout rules) and board graphics and texts.

Lengths must agree to 1 nm, arc mid points to 5 nm, angles to 0.001 degree. Prints, per board,
how many items of each kind match and the first differences. Exit status 1 if anything differs.
"""
import os
import subprocess
import sys

import pcbnew

args = [a for a in sys.argv[1:]]
DETAILS = 6
if "--details" in args:
    i = args.index("--details")
    DETAILS = int(args[i + 1])
    del args[i:i + 2]
KPCLI, WORK, BOARDS = args[0], args[1], args[2:]
KICAD_CLI = os.path.join(os.path.dirname(sys.executable), "kicad-cli.exe" if os.name == "nt" else "kicad-cli")
os.makedirs(WORK, exist_ok=True)

TOL = 1        # nm
TOL_MID = 5    # nm, arc mid points (computed from the centre in both programs)
TOL_ANG = 1e-3


def pt(v):
    return ("P", v.x, v.y)


def ang(a):
    return ("A", round(a.AsDegrees() % 360.0, 6) % 360.0)


def close(a, b, tol):
    """Equal facts, numbers within tolerance (points marked 'P', angles 'A', mids 'M')."""
    if isinstance(a, tuple) and isinstance(b, tuple):
        if len(a) != len(b):
            return False
        if a and a[0] == "P":
            return all(abs(p - q) <= tol for p, q in zip(a[1:], b[1:]))
        if a and a[0] == "M":
            return all(abs(p - q) <= TOL_MID for p, q in zip(a[1:], b[1:]))
        if a and a[0] == "A":
            d = abs(a[1] - b[1]) % 360.0
            return min(d, 360.0 - d) <= TOL_ANG
        return all(close(x, y, tol) for x, y in zip(a, b))
    if isinstance(a, float) or isinstance(b, float):
        return abs(a - b) <= 1e-4
    return a == b


def coarse(f):
    """A key for bucketing facts before the tolerant comparison (no numbers)."""
    if isinstance(f, tuple):
        if f and f[0] in ("P", "M", "A"):
            return f[0]
        return tuple(coarse(x) for x in f)
    if isinstance(f, float):
        return "f"
    return f


def match(ours, theirs, tol=TOL):
    """Pair equal facts. Returns (matched, only ours, only KiCad)."""
    buckets = {}
    for f in theirs:
        buckets.setdefault(coarse(f), []).append(f)
    matched, mine = 0, []
    for f in ours:
        cands = buckets.get(coarse(f), [])
        for i, g in enumerate(cands):
            if close(f, g, tol):
                del cands[i]
                matched += 1
                break
        else:
            mine.append(f)
    rest = [g for c in buckets.values() for g in c]
    return matched, mine, rest


def layers(item):
    return tuple(sorted(item.GetLayerSet().CuStack() + [l for l in item.GetLayerSet().Seq() if not pcbnew.IsCopperLayer(l)]))


def net(item):
    n = item.GetNetname()
    return n


def text_facts(t):
    return ("text", t.GetText(), t.GetLayer(), pt(t.GetPosition()), ang(t.GetTextAngle()),
            pt(t.GetTextSize()), t.GetTextThickness(), t.IsVisible(), int(t.GetHorizJustify()),
            int(t.GetVertJustify()), t.IsMirrored(), t.IsKeepUpright())


def poly_points(sp):
    out = []
    for o in range(sp.OutlineCount()):
        ln = sp.COutline(o)
        out.append(tuple(pt(ln.CPoint(i)) for i in range(ln.PointCount())))
    return tuple(out)


def shape_facts(s):
    t = s.GetShape()
    base = ("shape", int(t), s.GetLayer(), s.GetWidth(), bool(s.IsSolidFill()))
    if t == pcbnew.SHAPE_T_ARC:
        a, b = pt(s.GetStart()), pt(s.GetEnd())
        m = s.GetArcMid()
        ends = tuple(sorted([a, b]))
        return base + (ends, ("M", m.x, m.y))
    if t == pcbnew.SHAPE_T_CIRCLE:
        return base + (pt(s.GetCenter()), s.GetRadius())
    if t == pcbnew.SHAPE_T_POLY:
        return base + (rotate_min(poly_points(s.GetPolyShape())),)
    if t == pcbnew.SHAPE_T_SEGMENT:
        return base + (tuple(sorted([pt(s.GetStart()), pt(s.GetEnd())])),)
    return base + (pt(s.GetStart()), pt(s.GetEnd()))


def rotate_min(outlines):
    """Outlines with the same corners compare equal whatever corner they start at."""
    res = []
    for ln in outlines:
        if not ln:
            res.append(ln)
            continue
        k = min(range(len(ln)), key=lambda i: (ln[i][1], ln[i][2]))
        res.append(ln[k:] + ln[:k])
    return tuple(res)


def zone_facts(z):
    keep = ()
    if z.GetIsRuleArea():
        keep = (z.GetDoNotAllowTracks(), z.GetDoNotAllowVias(), z.GetDoNotAllowPads(),
                z.GetDoNotAllowZoneFills(), z.GetDoNotAllowFootprints())
    else:
        keep = (z.GetLocalClearance() if not hasattr(z.GetLocalClearance(), "value") else z.GetLocalClearance().value(),
                z.GetMinThickness(), z.GetAssignedPriority(), z.GetThermalReliefGap(),
                z.GetThermalReliefSpokeWidth(), int(z.GetIslandRemovalMode()), int(z.GetFillMode()),
                int(z.GetPadConnection()))
    return ("zone", z.GetIsRuleArea(), layers(z), "" if z.GetIsRuleArea() else net(z), keep,
            rotate_min(poly_points(z.Outline())))


def opt(v):
    """KiCad 10 returns std::optional values for local overrides."""
    if v is None:
        return None
    if hasattr(v, "has_value"):
        return v.value() if v.has_value() else None
    return v


def pad_facts(p):
    lay = pcbnew.F_Cu if p.IsOnLayer(pcbnew.F_Cu) else (pcbnew.B_Cu if p.IsOnLayer(pcbnew.B_Cu) else pcbnew.F_Cu)
    try:
        size, shape = pt(p.GetSize(lay)), int(p.GetShape(lay))
        rr, cr, cp = p.GetRoundRectRadiusRatio(lay), p.GetChamferRectRatio(lay), p.GetChamferPositions(lay)
        off = pt(p.GetOffset(lay))
    except TypeError:
        size, shape = pt(p.GetSize()), int(p.GetShape())
        rr, cr, cp = p.GetRoundRectRadiusRatio(), p.GetChamferRectRatio(), p.GetChamferPositions()
        off = pt(p.GetOffset())
    if shape not in (int(pcbnew.PAD_SHAPE_ROUNDRECT), int(pcbnew.PAD_SHAPE_CHAMFERED_RECT)):
        rr = 0.0
    if shape != int(pcbnew.PAD_SHAPE_CHAMFERED_RECT):
        cr, cp = 0.0, 0
    try:
        mask = opt(p.GetLocalSolderMaskMargin())
        paste = opt(p.GetLocalSolderPasteMargin())
    except Exception:  # noqa: BLE001
        mask = paste = None
    return ("pad", p.GetNumber(), pt(p.GetPosition()), ang(p.GetOrientation()), size, shape,
            round(rr, 4), round(cr, 4), cp, pt(p.GetDrillSize()), off, layers(p), int(p.GetAttribute()),
            net(p), mask, paste)


def footprint_facts(fp):
    return ("footprint", fp.GetReference(), fp.GetFPID().GetLibItemName().wx_str(), pt(fp.GetPosition()),
            ang(fp.GetOrientation()), fp.GetLayer())


def board_items(b):
    items = {k: [] for k in ("footprint", "pad", "field", "fp text", "fp shape", "fp zone", "track", "arc",
                             "via", "zone", "shape", "text", "hidden")}
    for fp in b.GetFootprints():
        items["footprint"].append(footprint_facts(fp))
        tag = fp.GetReference()
        for p in fp.Pads():
            items["pad"].append((tag,) + pad_facts(p))
        for f in (fp.Reference(), fp.Value()):
            items["field"].append((tag, f.GetName()) + text_facts(f))
        for g in fp.GraphicalItems():
            if g.GetLayer() == pcbnew.UNDEFINED_LAYER:
                items["hidden"].append((tag, g.GetClass()))
            elif g.GetClass() in ("PCB_TEXT", "MTEXT"):
                items["fp text"].append((tag,) + text_facts(g))
            elif g.GetClass() == "PCB_SHAPE":
                items["fp shape"].append((tag,) + shape_facts(g))
        for z in fp.Zones():
            items["fp zone"].append((tag,) + zone_facts(z))
    for t in b.GetTracks():
        c = t.GetClass()
        if c == "PCB_VIA":
            v = pcbnew.Cast_to_PCB_VIA(t)
            items["via"].append(("via", pt(v.GetPosition()), v.GetWidth(pcbnew.F_Cu), v.GetDrillValue(),
                                 int(v.GetViaType()), v.TopLayer(), v.BottomLayer(), net(v)))
        elif c == "PCB_ARC":
            a = pcbnew.Cast_to_PCB_ARC(t)
            m = a.GetMid()
            items["arc"].append(("arc", tuple(sorted([pt(a.GetStart()), pt(a.GetEnd())])), ("M", m.x, m.y),
                                 a.GetWidth(), a.GetLayer(), net(a)))
        else:
            items["track"].append(("track", tuple(sorted([pt(t.GetStart()), pt(t.GetEnd())])), t.GetWidth(),
                                   t.GetLayer(), net(t)))
    for z in b.Zones():
        items["zone"].append(zone_facts(z))
    for g in b.GetDrawings():
        if g.GetLayer() == pcbnew.UNDEFINED_LAYER:
            items["hidden"].append(("board", g.GetClass()))
        elif g.GetClass() == "PCB_SHAPE":
            items["shape"].append(shape_facts(g))
        elif g.GetClass() == "PCB_TEXT":
            items["text"].append(text_facts(g))
        else:
            items.setdefault("other " + g.GetClass(), []).append((g.GetClass(), g.GetLayer()))
    return items


def strip_dimensions(path):
    """KiCad's importer keeps Eagle dimensions (all on the undefined layer, so never shown);
    pcbnew asserts in a dialog when a script loads them, so they are counted and removed."""
    with open(path, encoding="utf-8") as f:
        s = f.read()
    out, i, removed, layers_seen = [], 0, 0, set()
    while True:
        j = s.find("(dimension", i)
        if j < 0:
            out.append(s[i:])
            break
        out.append(s[i:j])
        depth, k, quoted = 0, j, False
        while k < len(s):
            c = s[k]
            if quoted:
                if c == "\\":
                    k += 1
                elif c == '"':
                    quoted = False
            elif c == '"':
                quoted = True
            elif c == "(":
                depth += 1
            elif c == ")":
                depth -= 1
                if depth == 0:
                    break
            k += 1
        block = s[j:k + 1]
        p = block.find("(layer ")
        layers_seen.add(block[p + 7:block.find(")", p)] if p >= 0 else "?")
        removed += 1
        i = k + 1
    if removed:
        with open(path, "w", encoding="utf-8") as f:
            f.write("".join(out))
    return removed, layers_seen


def run(cmd):
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        raise RuntimeError("%s failed (%d): %s" % (os.path.basename(cmd[0]), r.returncode, (r.stderr or r.stdout)[-500:]))
    return r


failures = 0
totals = {}
for brd in BOARDS:
    stem = os.path.splitext(os.path.basename(brd))[0]
    ref = os.path.join(WORK, stem + ".kicad-import.kicad_pcb")
    ours = os.path.join(WORK, stem + ".kicad_pcb")
    try:
        run([KICAD_CLI, "pcb", "import", "--format", "eagle", "-o", ref, brd])
        run([KPCLI, "convert", brd, WORK])
    except RuntimeError as e:
        print("%s: %s" % (stem, e))
        failures += 1
        continue

    dims, dim_layers = strip_dimensions(ref)
    if strip_dimensions(ours)[0]:
        print("%s: Netloom wrote dimensions" % stem)
    kb = board_items(pcbnew.LoadBoard(ref))
    nb = board_items(pcbnew.LoadBoard(ours))
    print("== %s" % stem)
    bad = 0
    if dims:
        print("  %d dimension(s) in KiCad's import on layer(s) %s: not compared" % (dims, ", ".join(sorted(dim_layers))))
        if dim_layers != {'"UNDEFINED"'}:
            bad += 1
    # KiCad keeps items of unmapped Eagle layers on an undefined layer, where nothing shows them
    hidden = len(kb.pop("hidden", []))
    if nb.pop("hidden", []):
        print("  Netloom wrote items on an undefined layer")
        bad += 1
    if hidden:
        print("  %d item(s) on KiCad's undefined layer (not shown): not compared" % hidden)
    for kind in sorted(set(kb) | set(nb)):
        m, mine, theirs = match(nb.get(kind, []), kb.get(kind, []))
        t = totals.setdefault(kind, [0, 0, 0])
        t[0] += m
        t[1] += len(mine)
        t[2] += len(theirs)
        if not mine and not theirs:
            if m:
                print("  %-10s %5d same" % (kind, m))
            continue
        bad += 1
        print("  %-10s %5d same, %d only ours, %d only KiCad" % (kind, m, len(mine), len(theirs)))
        for f in mine[:DETAILS]:
            print("      ours  %s" % (f,))
        for f in theirs[:DETAILS]:
            print("      KiCad %s" % (f,))
    failures += 1 if bad else 0

print("== all boards")
for kind in sorted(totals):
    m, a, b = totals[kind]
    print("  %-10s %6d same, %d only ours, %d only KiCad" % (kind, m, a, b))
sys.exit(1 if failures else 0)
