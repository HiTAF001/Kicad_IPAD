"""Check Phase 8 board creation and footprint placement against KiCad (run with KiCad's python).

    python place_check.py <kpcli> <footprints dir> <work dir> [count] [--back]

kpcli makes a new 4-layer board, draws an outline and places library footprints (random ones
plus ones with zones, groups and text boxes) at several angles. With --back, footprints are
placed on the back side (flipped left/right about their position). pcbnew then loads that board
and places the same footprints itself (FootprintLoad, SetPosition, Rotate, and Flip when --back).
Pads, graphics, fields, texts and zones must match to 1 nm, and kicad-cli must run DRC on the
board. Also checks that the board loads with 4 copper layers.
Last run (2026-11-28, KiCad 10.0.4, count 400): 417 footprints placed, 0 problems.
"""
import os
import random
import subprocess
import sys

try:   # KiCad's log messages (e.g. a missing font) would open a modal window and stall LoadBoard
    import wx

    _app = wx.App(False) if not wx.GetApp() else None
    wx.Log.SetActiveTarget(wx.LogStderr())
except ImportError:
    pass

import pcbnew

args = [a for a in sys.argv[1:] if a != "--back"]
BACK = "--back" in sys.argv[1:]
KPCLI, FPDIR, WORK = args[0], args[1], args[2]
COUNT = int(args[3]) if len(args) > 3 else 120
ANGLES = [0, 90, 180, 270, 45, 30, 135, 225, 315, 200]
os.makedirs(WORK, exist_ok=True)

files = []
for lib in sorted(os.listdir(FPDIR)):
    if lib.endswith(".pretty"):
        for f in sorted(os.listdir(os.path.join(FPDIR, lib))):
            if f.endswith(".kicad_mod"):
                files.append((lib[:-7], f[:-10]))

rng = random.Random(8)
picked = rng.sample(files, min(COUNT, len(files)))
special = {"(zone": 10, "(group": 5, "(fp_text_box": 5}
for key, want in special.items():
    for lib, name in rng.sample(files, len(files)):
        if want == 0:
            break
        with open(os.path.join(FPDIR, lib + ".pretty", name + ".kicad_mod"), encoding="utf-8") as fh:
            if key in fh.read() and (lib, name) not in picked:
                picked.append((lib, name))
                want -= 1

side = 1 + int((len(picked) - 1) ** 0.5)
batches = [["outline", "2", "0", "0", str(40 + side * 25), str(40 + side * 25)]]
plan = []
for i, (lib, name) in enumerate(picked):
    x, y = 20 + (i % side) * 25, 20 + (i // side) * 25
    angle = ANGLES[i % len(ANGLES)]
    ref = "X%d" % (i + 1)
    plan.append((lib, name, ref, x, y, angle))
    if len(batches[-1]) > 7 * 40:
        batches.append([])
    if BACK:
        if i % 2 == 0:
            batches[-1] += ["placeback", os.path.join(FPDIR, lib + ".pretty", name + ".kicad_mod"), lib + ":" + name,
                            ref, str(x), str(y), str(angle)]
        else:
            batches[-1] += ["place", os.path.join(FPDIR, lib + ".pretty", name + ".kicad_mod"), lib + ":" + name,
                            ref, str(x), str(y), str(angle), "--back"]
    else:
        batches[-1] += ["place", os.path.join(FPDIR, lib + ".pretty", name + ".kicad_mod"), lib + ":" + name, ref,
                        str(x), str(y), str(angle)]

out = os.path.join(WORK, "placed_back.kicad_pcb" if BACK else "placed.kicad_pcb")
subprocess.run([KPCLI, "newboard", out, "4"], check=True, capture_output=True)
for ops in batches:  # the command line has a length limit on Windows
    r = subprocess.run([KPCLI, "edit", out, out] + ops, capture_output=True, text=True)
    failed = [l for l in r.stdout.splitlines() if "FAILED" in l]
    if r.returncode != 0 or failed:
        print("kpcli failed (%d):\n%s\n%s" % (r.returncode, "\n".join(failed[:10]), r.stderr[-2000:]))
        sys.exit(1)

board = pcbnew.LoadBoard(out)
problems = []
if board.GetCopperLayerCount() != 4:
    problems.append("copper layers %d, expected 4" % board.GetCopperLayerCount())

ours = {fp.GetReference(): fp for fp in board.GetFootprints()}
ref_board = pcbnew.CreateEmptyBoard()


def pt(v):
    return (v.x, v.y)


def near(a, b, tol=1):
    return all(abs(p - q) <= tol for p, q in zip(a, b))


def angle_of(a):
    return round(a.AsDegrees() % 360.0, 4) % 360.0


def pad_facts(p):
    lay = pcbnew.F_Cu if p.IsOnLayer(pcbnew.F_Cu) else pcbnew.B_Cu
    try:
        size, shape = pt(p.GetSize(lay)), p.GetShape(lay)
    except TypeError:
        size, shape = pt(p.GetSize()), p.GetShape()
    return [p.GetNumber(), pt(p.GetPosition()), angle_of(p.GetOrientation()), size, shape,
            p.GetLayerSet().FmtHex(), pt(p.GetDrillSize()), p.GetAttribute()]


def text_facts(t):
    return [t.GetLayer(), t.GetText(), pt(t.GetPosition()), angle_of(t.GetTextAngle()), t.IsVisible(),
            t.GetHorizJustify(), t.GetVertJustify(), t.IsMirrored()]


def shape_facts(s):
    b = s.GetBoundingBox()
    return [s.GetClass(), s.GetLayer(), (b.GetX(), b.GetY()), (b.GetWidth(), b.GetHeight())]


def same(a, b):
    if len(a) != len(b):
        return False
    for x, y in zip(a, b):
        if isinstance(x, tuple):
            if not near(x, y):
                return False
        elif isinstance(x, float):
            if abs(x - y) > 1e-3 and abs(abs(x - y) - 360) > 1e-3:
                return False
        elif x != y:
            return False
    return True


for lib, name, ref, x, y, angle in plan:
    fp = ours.get(ref)
    if fp is None:
        problems.append("%s %s:%s missing on the board" % (ref, lib, name))
        continue

    kf = pcbnew.FootprintLoad(os.path.join(FPDIR, lib + ".pretty"), name)
    kf.SetReference(ref)
    ref_board.Add(kf)
    kf.SetPosition(pcbnew.VECTOR2I(pcbnew.FromMM(x), pcbnew.FromMM(y)))
    if angle:
        kf.Rotate(kf.GetPosition(), pcbnew.EDA_ANGLE(float(angle), pcbnew.DEGREES_T))
    if BACK:
        kf.Flip(kf.GetPosition(), pcbnew.FLIP_DIRECTION_LEFT_RIGHT)

    tag = "%s %s:%s @%d%s" % (ref, lib, name, angle, " back" if BACK else "")
    if fp.GetFPID().GetLibItemName().wx_str() != name or fp.GetFPID().GetLibNickname().wx_str() != lib:
        problems.append("%s: fpid %s" % (tag, fp.GetFPIDAsString()))
    if fp.GetLayer() != kf.GetLayer():
        problems.append("%s: layer %s vs %s" % (tag, fp.GetLayerName(), kf.GetLayerName()))
    if not near(pt(fp.GetPosition()), pt(kf.GetPosition())) or angle_of(fp.GetOrientation()) != angle_of(kf.GetOrientation()):
        problems.append("%s: position/orientation differ" % tag)
    if fp.GetAttributes() != kf.GetAttributes():
        problems.append("%s: attributes %d vs %d" % (tag, fp.GetAttributes(), kf.GetAttributes()))

    for what, mine, theirs in (
            ("pad", [pad_facts(p) for p in fp.Pads()], [pad_facts(p) for p in kf.Pads()]),
            ("field", sorted([[f.GetName()] + text_facts(f) for f in fp.GetFields()], key=str),
             sorted([[f.GetName()] + text_facts(f) for f in kf.GetFields()], key=str)),
            ("text", sorted([text_facts(t) for t in fp.GraphicalItems() if t.GetClass() == "PCB_TEXT"], key=str),
             sorted([text_facts(t) for t in kf.GraphicalItems() if t.GetClass() == "PCB_TEXT"], key=str)),
            ("shape", sorted([shape_facts(s) for s in fp.GraphicalItems() if s.GetClass() != "PCB_TEXT"], key=str),
             sorted([shape_facts(s) for s in kf.GraphicalItems() if s.GetClass() != "PCB_TEXT"], key=str)),
            ("zone", [(z.GetLayerSet().FmtHex(),
                       [pt(z.Outline().COutline(0).CPoint(i)) for i in range(z.Outline().COutline(0).PointCount())])
                      for z in fp.Zones()],
             [(z.GetLayerSet().FmtHex(),
               [pt(z.Outline().COutline(0).CPoint(i)) for i in range(z.Outline().COutline(0).PointCount())])
              for z in kf.Zones()])):
        if len(mine) != len(theirs):
            problems.append("%s: %d %ss, KiCad %d" % (tag, len(mine), what, len(theirs)))
            continue
        for a, b in zip(mine, theirs):
            ok = same(a, b) if what != "zone" else a[0] == b[0] and len(a[1]) == len(b[1]) and all(near(p, q) for p, q in zip(a[1], b[1]))
            if not ok:
                problems.append("%s: %s differs\n      ours  %s\n      KiCad %s" % (tag, what, a, b))
                break

drc = subprocess.run([os.path.join(os.path.dirname(sys.executable), "kicad-cli.exe"), "pcb", "drc", "-o",
                      os.path.join(WORK, "drc.rpt"), out], capture_output=True, text=True)
if drc.returncode not in (0, 5):
    problems.append("kicad-cli drc failed (%d): %s" % (drc.returncode, (drc.stderr or drc.stdout)[-300:]))

for p in problems:
    print(p)
print("%d footprints placed, %d problem(s)" % (len(plan), len(problems)))
sys.exit(1 if problems else 0)
