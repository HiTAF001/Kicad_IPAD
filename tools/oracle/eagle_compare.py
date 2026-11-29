"""Compare Netloom's Eagle board reader with KiCad's own Eagle importer (run with KiCad's python).

    python eagle_compare.py <kpcli> <work dir> <board.brd>... [--details N]

For every Eagle board, kicad-cli imports it (`kicad-cli pcb import --format eagle`) and
`kpcli convert` writes Netloom's conversion; pcbnew then loads both files and the items are
compared one by one: footprints (position, side, angle, library name), their pads (position,
angle, size, shape, corner ratios, drill, offset, layers, net, mask / paste margins), fields
and texts (text, position, angle, size, thickness, justification, mirroring, visibility),
graphics and keepout zones; tracks, arcs, vias, zones (outline, net, layers, priority,
clearances, keepout rules) and board graphics and texts.

Lengths must agree to 1 nm, arc mid points to 20 nm, corners of filled package polygons to
25 nm, text boxes to 1 um, angles to 0.001 degree. Prints, per board,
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
TOL_MID = 20   # nm, arc mid points and ends: KiCad rounds the centre and the end to whole nm
               # in several steps (centre, end from the angle, footprint rotation)
TOL_ANG = 1e-3
TOL_BOX = 1000  # nm, boxes of texts
TOL_POLY = 25   # nm, corners of filled package polygons: KiCad grows them by half the pen with
                # integer Clipper offsets and flattens their arcs on whole nm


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
        if a and a[0] == "Q":
            return all(abs(p - q) <= TOL_POLY for p, q in zip(a[1:], b[1:]))
        if a and a[0] == "B":
            return all(abs(p - q) <= TOL_BOX for p, q in zip(a[1:], b[1:]))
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
        if f and f[0] in ("P", "M", "A", "B", "Q"):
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
    return tuple(sorted(int(l) for l in item.GetLayerSet().Seq()))


def net(item):
    n = item.GetNetname()
    return n


def text_facts(t):
    # KiCad saves an imported text with another anchor and justification that draw it at the
    # same place, so texts are compared by the box their strokes cover
    b = t.GetBoundingBox()
    return ("text", t.GetText(), t.GetLayer(), ("B", b.GetX(), b.GetY(), b.GetWidth(), b.GetHeight()),
            ang(t.GetTextAngle()), pt(t.GetTextSize()), t.GetTextThickness(), t.IsVisible(), t.IsMirrored(),
            t.IsKeepUpright())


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
        a, b = ("M",) + pt(s.GetStart())[1:], ("M",) + pt(s.GetEnd())[1:]
        m = s.GetArcMid()
        ends = tuple(sorted([a, b], key=lambda q: (round(q[1], -3), round(q[2], -3))))
        return base + (ends, ("M", m.x, m.y))
    if t == pcbnew.SHAPE_T_CIRCLE:
        return base + (pt(s.GetCenter()), s.GetRadius())
    if t == pcbnew.SHAPE_T_POLY:
        outlines = rotate_min(poly_points(s.GetPolyShape()))
        return base + (tuple(tuple(("Q",) + q[1:] for q in ln) for ln in outlines),)
    if t == pcbnew.SHAPE_T_SEGMENT:
        return base + (tuple(sorted([pt(s.GetStart()), pt(s.GetEnd())])),)
    return base + (pt(s.GetStart()), pt(s.GetEnd()))


def rotate_min(outlines):
    """Outlines with the same corners compare equal whatever corner they start at, whichever way
    they run and with points on a straight edge left out (KiCad's polygon code drops them)."""
    res = []
    for ln in outlines:
        pts = [q for i, q in enumerate(ln) if q != ln[i - 1]] if len(ln) > 1 else list(ln)
        changed = True
        while changed and len(pts) > 3:
            changed = False
            for i in range(len(pts)):
                a, b, c = pts[i - 1], pts[i], pts[(i + 1) % len(pts)]
                if (b[1] - a[1]) * (c[2] - a[2]) - (b[2] - a[2]) * (c[1] - a[1]) == 0:
                    del pts[i]
                    changed = True
                    break
        if not pts:
            res.append(())
            continue
        area = sum(pts[i - 1][1] * pts[i][2] - pts[i][1] * pts[i - 1][2] for i in range(len(pts)))
        if area < 0:
            pts.reverse()
        k = min(range(len(pts)), key=lambda i: (pts[i][1], pts[i][2]))
        res.append(tuple(pts[k:] + pts[:k]))
    return tuple(sorted(res))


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
                             "via", "zone", "shape", "text", "hidden", "hidden field")}
    for fp in b.GetFootprints():
        items["footprint"].append(footprint_facts(fp))
        tag = fp.GetReference()
        for p in fp.Pads():
            items["pad"].append((tag,) + pad_facts(p))
        for f in (fp.Reference(), fp.Value()):
            if f.IsVisible():
                items["field"].append((tag, f.GetName()) + text_facts(f))
            else:
                items["hidden field"].append((tag, f.GetName(), f.GetText(), f.GetLayer()))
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


def strip_undefined(path):
    """KiCad's importer keeps the items of Eagle layers it does not map (dimensions, milling,
    measures, ...) on an undefined layer where nothing shows them, and pcbnew stops in an assert
    dialog when a script loads such a file. Those items are counted by kind and removed."""
    with open(path, encoding="utf-8") as f:
        s = f.read()
    stack, cut, counts, cut_names = [], [], {}, {}
    i, quoted = 0, False
    while i < len(s):
        c = s[i]
        if quoted:
            if c == "\\":
                i += 1
            elif c == '"':
                quoted = False
        elif c == '"':
            quoted = True
        elif c == "(":
            j = i + 1
            while j < len(s) and s[j] not in " ()\t\r\n":
                j += 1
            stack.append([s[i + 1:j], i, False])
        elif c == ")":
            name, start, undefined = stack.pop()
            if name == "layer" and s[start:i + 1].replace(" ", "") == '(layer"UNDEFINED")' and stack:
                stack[-1][2] = True
            if len(stack) in (1, 2) and (undefined or (name == "dimension" and len(stack) == 1)):
                inner = [(a, b) for a, b in cut if start <= a and b <= i + 1]
                for a, b in inner:  # a child cut before its parent
                    cut.remove((a, b))
                    counts[cut_names.pop((a, b))] -= 1
                cut.append((start, i + 1))
                cut_names[(start, i + 1)] = name
                counts[name] = counts.get(name, 0) + 1
        i += 1
    if cut:
        out, last = [], 0
        for a, b in sorted(cut):
            out.append(s[last:a])
            last = b
        out.append(s[last:])
        with open(path, "w", encoding="utf-8") as f:
            f.write("".join(out))
    return {k: n for k, n in counts.items() if n}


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

    undefined = strip_undefined(ref)
    if strip_undefined(ours):
        print("%s: Netloom wrote items on an undefined layer" % stem)
    kb = board_items(pcbnew.LoadBoard(ref))
    nb = board_items(pcbnew.LoadBoard(ours))
    print("== %s" % stem)
    bad = 0
    if undefined:
        print("  on KiCad's undefined layer (not shown, not compared): %s"
              % ", ".join("%d %s" % (n, k) for k, n in sorted(undefined.items())))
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
        shown = 0
        rest = list(theirs)
        for f in mine:
            if shown >= DETAILS:
                break
            twin = next((g for g in rest if g[:3] == f[:3]), None)
            print("      ours  %s" % (f,))
            if twin is not None:
                rest.remove(twin)
                print("      KiCad %s" % (twin,))
            shown += 1
        for g in rest[:max(0, DETAILS - shown)]:
            print("      KiCad %s" % (g,))
    failures += 1 if bad else 0

print("== all boards")
for kind in sorted(totals):
    m, a, b = totals[kind]
    print("  %-10s %6d same, %d only ours, %d only KiCad" % (kind, m, a, b))
sys.exit(1 if failures else 0)
