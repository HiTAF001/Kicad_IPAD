#!/usr/bin/env python3
"""Checks the STEP output (kpcli step) with OpenCASCADE, against kicad-cli's own STEP of the board.

Bare board: both files are read, OpenCASCADE has to call ours valid and closed, and area, volume,
centre of mass and moments of inertia of the two have to agree. The moments give away a hole that is
missing, misplaced or of the wrong size.

Parts (--parts FOLDER, KiCad's 3dmodels): every part of the assembly has to stand where KiCad puts
it. The boxes around the parts are compared by reference; ours are made of triangles, so a round
part may be a little smaller. Heights are compared with those of the board's own faces.

  python step_check.py --kpcli build/kpcli --kicad-cli .../kicad-cli --work DIR board.kicad_pcb ...

Python with OpenCASCADE's bindings (the package cadquery-ocp or cadquery-ocp-novtk).
"""
import argparse
import math
import os
import re
import subprocess
import sys

for path in os.environ.get("PYTHONPATH", "").split(os.pathsep):
    libs = os.path.join(path, "cadquery_ocp_novtk.libs")

    if os.name == "nt" and os.path.isdir(libs):
        os.add_dll_directory(libs)

from OCP.Bnd import Bnd_Box
from OCP.BRepBndLib import BRepBndLib
from OCP.BRepCheck import BRepCheck_Analyzer
from OCP.BRepGProp import BRepGProp
from OCP.GProp import GProp_GProps
from OCP.IFSelect import IFSelect_ReturnStatus
from OCP.STEPCAFControl import STEPCAFControl_Reader
from OCP.STEPControl import STEPControl_Reader
from OCP.TCollection import TCollection_ExtendedString
from OCP.TDataStd import TDataStd_Name
from OCP.collections import Sequence_TDF_Label
from OCP.TDF import TDF_Label
from OCP.TDocStd import TDocStd_Document
from OCP.TopAbs import TopAbs_FACE, TopAbs_SHELL, TopAbs_SOLID
from OCP.TopExp import TopExp_Explorer
from OCP.XCAFDoc import XCAFDoc_DocumentTool, XCAFDoc_ShapeTool


def read(path):
    reader = STEPControl_Reader()

    if reader.ReadFile(path) != IFSelect_ReturnStatus.IFSelect_RetDone:
        raise RuntimeError(f"cannot read {path}")

    reader.TransferRoots()
    return reader.OneShape()


def explore(shape, kind):
    found, it = [], TopExp_Explorer(shape, kind)

    while it.More():
        found.append(it.Current())
        it.Next()

    return found


def box(shape):
    b = Bnd_Box()
    BRepBndLib.AddOptimal_s(shape, b, False, False)
    lo, hi = b.CornerMin(), b.CornerMax()
    return [lo.X(), lo.Y(), lo.Z(), hi.X(), hi.Y(), hi.Z()]


def measure(shape):
    """Volume, centre of mass, and moments of inertia about it per volume."""
    g = GProp_GProps()
    BRepGProp.VolumeProperties_s(shape, g, 1e-6)
    m, v, c = g.MatrixOfInertia(), g.Mass(), g.CentreOfMass()
    return v, (c.X(), c.Y(), c.Z()), [m.Value(r, k) / v for r, k in ((1, 1), (2, 2), (3, 3), (1, 2))]


def name_of(label):
    name = TDataStd_Name()
    return name.Get().ToExtString() if label.FindAttribute(TDataStd_Name.GetID_s(), name) else "?"


def assembly(path):
    """The parts of the file's assembly: name -> list of shapes, each where it stands."""
    doc = TDocStd_Document(TCollection_ExtendedString("step"))
    reader = STEPCAFControl_Reader()
    reader.SetNameMode(True)

    if reader.ReadFile(path) != IFSelect_ReturnStatus.IFSelect_RetDone:
        raise RuntimeError(f"cannot read {path}")

    reader.Transfer(doc)
    tool, roots, parts = XCAFDoc_DocumentTool.ShapeTool_s(doc.Main()), Sequence_TDF_Label(), {}
    tool.GetFreeShapes(roots)

    for r in range(1, roots.Length() + 1):
        inside = Sequence_TDF_Label()
        XCAFDoc_ShapeTool.GetComponents_s(roots.Value(r), inside)

        for i in range(1, inside.Length() + 1):
            label, product = inside.Value(i), TDF_Label()
            XCAFDoc_ShapeTool.GetReferredShape_s(label, product)
            text = name_of(label)

            if text.startswith("=>"):
                text = name_of(product)

            parts.setdefault(text, []).append((XCAFDoc_ShapeTool.GetShape_s(label), name_of(product), doc))

    return parts


def run(*args, env=None):
    r = subprocess.run([str(a) for a in args], capture_output=True, text=True, encoding="utf-8", errors="replace",
                       env=env)

    if r.returncode:
        raise RuntimeError(f"{os.path.basename(str(args[0]))}: {(r.stderr or r.stdout).strip()[-300:]}")

    return r.stdout


def check_board(args, board, vias):
    name = os.path.splitext(os.path.basename(board))[0] + ("-vias" if vias else "")
    ours, theirs = (os.path.join(args.work, f"{name}-{who}.step") for who in ("netloom", "kicad"))
    log = run(args.kpcli, "step", board, ours, "--parts", "none", "--origin", "page", *(["--vias"] if vias else []))
    run(args.kicad_cli, "pcb", "export", "step", "-f", "--board-only", "--user-origin", "0x0mm", "-o", theirs,
        *(["--cut-vias-in-body"] if vias else []), board)
    a, b = read(ours), read(theirs)
    solids = len(explore(a, TopAbs_SOLID))
    problems = []

    if not BRepCheck_Analyzer(a).IsValid():
        problems.append("OpenCASCADE: not valid")

    if len(explore(a, TopAbs_SHELL)) != solids:
        problems.append("a shell is not a solid")

    (va, ca, ia), (vb, cb, ib) = measure(a), measure(b)
    ba, bb = box(a), box(b)
    ta, tb = ba[5] - ba[2], bb[5] - bb[2]
    # KiCad leaves the copper out of the thickness when the board has a stackup: compare areas
    sa, sb = va / ta, vb / tb
    shift = math.dist(ca[:2], cb[:2])
    # about the vertical axis the thickness does not matter
    turn = abs(ia[2] / ib[2] - 1)
    edge = max(abs(ba[i] - bb[i]) for i in (0, 1, 3, 4))

    if abs(sa / sb - 1) > args.tolerance or shift > 0.01 or turn > args.tolerance or edge > 0.01:
        problems.append("differs")

    faces = len(explore(a, TopAbs_FACE)), len(explore(b, TopAbs_FACE))
    notes = "; ".join(re.findall(r"note: (.*)", log))
    print(f"{'ok  ' if not problems else 'FAIL'} {name}: area {sa:.3f} / {sb:.3f} mm2, centre {shift:.4f} mm, "
          f"moment {turn:.1e}, box {edge:.4f} mm, thickness {ta:.3f} / {tb:.3f}, bodies {solids}, "
          f"faces {faces[0]} / {faces[1]} {' | '.join(problems)} {('[' + notes + ']') if notes else ''}", flush=True)
    return not problems


def check_parts(args, board):
    name = os.path.splitext(os.path.basename(board))[0] + "-parts"
    ours, theirs = (os.path.join(args.work, f"{name}-{who}.step") for who in ("netloom", "kicad"))
    # KiCad 10's library has STEP files only and older boards ask for the VRML ones next to them, which
    # end its export with an error
    copy = os.path.join(os.path.dirname(os.path.abspath(board)), "netloom_step_check.kicad_pcb")

    with open(board, encoding="utf-8") as f:
        text = re.sub(r'(\(model\s+"[^"]*)\.wrl"', r'\1.step"', f.read())

    with open(copy, "w", encoding="utf-8") as f:
        f.write(text)

    board = copy
    log = run(args.kpcli, "step", board, ours, "--project", os.path.dirname(copy), "--project", args.parts,
              "--origin", "page")
    env = os.environ | {f"KICAD{v}_3DMODEL_DIR": args.parts for v in ("", 6, 7, 8, 9, 10)} | {"KISYS3DMOD": args.parts}
    run(args.kicad_cli, "pcb", "export", "step", "-f", "--subst-models", "--user-origin", "0x0mm", "-o", theirs, board,
        env=env)
    os.remove(copy)
    a, b = assembly(ours), assembly(theirs)

    def boxes(parts):
        out = {}

        for label, shapes in parts.items():
            each = [box(s) for s, *_ in shapes]
            out[label] = [min(x[i] for x in each) for i in range(3)] + [max(x[i] for x in each) for i in range(3, 6)]

        return out

    def by_face(shapes):
        each = [box(f) for s, *_ in shapes for f in explore(s, TopAbs_FACE)]
        return [min(x[i] for x in each) for i in range(3)] + [max(x[i] for x in each) for i in range(3, 6)]

    # a model stands in many places: look at it once
    models = {product: s for shapes in a.values() for s, product, _ in shapes}
    broken = [product for product, s in models.items() if not BRepCheck_Analyzer(s).IsValid()]
    open_ones = [product for product, s in models.items()
                 if len(explore(s, TopAbs_SHELL)) != len(explore(s, TopAbs_SOLID))]
    boxes_a, boxes_b = boxes(a), boxes(b)
    body_a = next(v for k, v in boxes_a.items() if k.endswith(" PCB"))
    body_b = next(v for k, v in boxes_b.items() if k.endswith("_PCB") or k.endswith(" PCB"))
    common = sorted(set(boxes_a) & set(boxes_b))
    far = []

    for label in common:
        x, y = list(boxes_a[label]), list(boxes_b[label])
        front = (y[2] + y[5]) / 2 > (body_b[2] + body_b[5]) / 2

        for i in (2, 5):
            x[i] -= body_a[5 if front else 2]
            y[i] -= body_b[5 if front else 2]

        worst = max(abs(p - q) for p, q in zip(x, y))

        if worst > args.near:
            # the box of a whole shape can come out larger than its faces
            x, y = by_face(a[label]), by_face(b[label])

            for i in (2, 5):
                x[i] -= body_a[5 if front else 2]
                y[i] -= body_b[5 if front else 2]

            worst = max(abs(p - q) for p, q in zip(x, y))

        if worst > args.near:
            far.append((worst, label, [round(p - q, 3) for p, q in zip(x, y)]))

    missing = sorted(set(boxes_b) - set(boxes_a) - {k for k in boxes_b if k.endswith("PCB")})
    good = not far and not missing and not broken
    print(f"{'ok  ' if good else 'FAIL'} {name}: {len(common)} parts in both, {len(far)} elsewhere, "
          f"{len(missing)} missing, {len(models)} shapes, {len(broken)} not valid, {len(open_ones)} open, "
          f"{os.path.getsize(ours) / 1e6:.1f} / {os.path.getsize(theirs) / 1e6:.1f} MB "
          f"[{'; '.join(re.findall(r'note: (.*)', log))}]", flush=True)

    for worst, label, by in sorted(far, reverse=True)[:8]:
        print(f"      {label}: {by}")

    if broken or open_ones:
        print("      not valid:", " ".join(broken[:8]), "| open:", " ".join(open_ones[:8]))

    if missing:
        print("      missing:", " ".join(missing[:20]))

    return good


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--kpcli", required=True)
    p.add_argument("--kicad-cli", required=True)
    p.add_argument("--work", required=True)
    p.add_argument("--tolerance", type=float, default=2e-5, help="relative, of area and moment")
    p.add_argument("--vias", action="store_true", help="with the holes of vias")
    p.add_argument("--parts", metavar="FOLDER", help="compare the parts, with the models of this folder")
    p.add_argument("--near", type=float, default=0.12, help="mm, between the boxes of a part")
    p.add_argument("boards", nargs="+")
    args = p.parse_args()
    os.makedirs(args.work, exist_ok=True)
    good = 0

    for board in args.boards:
        try:
            good += check_parts(args, board) if args.parts else check_board(args, board, args.vias)
        except Exception as e:  # noqa: BLE001 - go on with the next board
            print(f"FAIL {board}: {type(e).__name__} {e}", flush=True)

    print(f"{good} of {len(args.boards)} agree")
    return good != len(args.boards)


if __name__ == "__main__":
    sys.exit(main())
