#!/usr/bin/env python3
"""
Compares Netloom's copper zone fills with KiCad's own zone filler.

Run it with KiCad's Python (it needs pcbnew):

  "C:/Program Files/KiCad/10.0/bin/python.exe" tools/oracle/zone_fill_compare.py \\
      --kpcli build/kpcli --work <empty folder> board.kicad_pcb [more boards ...]

For each board a copy (with its project and rule files) is filled by KiCad and another one by
`kpcli zonefill`. Both results are read back with pcbnew and compared zone by zone and layer by
layer: copper area, the area that only one of them has, and the number of islands. Exit code 1
when a layer differs by more than --limit percent (and by more than --min-area mm2).

--variants changes the zones of each board first, one setting at a time (VARIANTS below), to
reach what the boards at hand do not use: hatched zones, smoothed corners, all pad connections,
island rules, priorities, copper removed from unused layers.
"""

import argparse
import concurrent.futures
import os
import shutil
import subprocess
import sys
import time

import pcbnew
import wx

_app = wx.App(False) if not wx.GetApp() else None
wx.Log.SetActiveTarget(wx.LogStderr())  # else a warning waits in a window nobody sees

IU2 = 1e12  # nm2 per mm2


def fills(board):
    """(zone, layer name) -> (filled polygons, zone); a zone is known by its outline, net and
    priority: old files have zones without an id, which get a new one each time they are read"""
    out = {}
    seen = {}

    for zone in board.Zones():
        if zone.GetIsRuleArea():
            continue

        box = zone.Outline().BBox()
        name = (zone.GetNetname(), zone.GetAssignedPriority(), box.GetX(), box.GetY(), box.GetWidth(), box.GetHeight(),
                zone.Outline().TotalVertices(), zone.GetLayerSet().FmtHex())
        seen[name] = seen.get(name, 0) + 1
        name = "%s #%d" % (name, seen[name])

        for layer in zone.GetLayerSet().Seq():
            if not pcbnew.IsCopperLayer(layer):
                continue

            poly = pcbnew.SHAPE_POLY_SET(zone.GetFilledPolysList(layer)) if zone.HasFilledPolysForLayer(layer) \
                else pcbnew.SHAPE_POLY_SET()
            out[(name, board.GetLayerName(layer))] = (poly, zone)

    return out


def copy_board(path, folder):
    """The board with its project files in a folder of its own; returns the copy's path."""
    os.makedirs(folder, exist_ok=True)
    base = os.path.splitext(path)[0]

    for ext in (".kicad_pcb", ".kicad_pro", ".kicad_dru"):
        if os.path.exists(base + ext):
            shutil.copyfile(base + ext, os.path.join(folder, "board" + ext))

    return os.path.join(folder, "board.kicad_pcb")


def each_zone(change):
    """A variant that does the same to every copper zone (teardrops stay as they are)."""
    def run(board):
        for zone in board.Zones():
            if not zone.GetIsRuleArea() and not zone.IsTeardropArea():
                change(zone)
    return run


def hatch(angle, smoothing, level, border=0):
    def change(zone):
        zone.SetFillMode(pcbnew.ZONE_FILL_MODE_HATCH_PATTERN)
        zone.SetHatchThickness(pcbnew.FromMM(0.8))
        zone.SetHatchGap(pcbnew.FromMM(1.2))
        zone.SetHatchOrientation(pcbnew.EDA_ANGLE(angle, pcbnew.DEGREES_T))
        zone.SetHatchSmoothingValue(smoothing)
        zone.SetHatchSmoothingLevel(level)
        zone.SetHatchBorderAlgorithm(border)
    return each_zone(change)


def corners(kind, radius):
    def change(zone):
        zone.SetCornerSmoothingType(kind)
        zone.SetCornerRadius(pcbnew.FromMM(radius))
    return each_zone(change)


def islands(mode, area=0):
    def change(zone):
        zone.SetIslandRemovalMode(mode)
        zone.SetMinIslandArea(int(area * IU2))
    return each_zone(change)


def unused_layers(keep_ends):
    """Copper of vias and plated holes only where something connects to it."""
    def run(board):
        pads = [p for p in board.GetPads() if p.GetAttribute() == pcbnew.PAD_ATTRIB_PTH]

        for item in pads + [t for t in board.GetTracks() if t.Type() == pcbnew.PCB_VIA_T]:
            item.SetRemoveUnconnected(True)
            (item.SetKeepTopBottom if hasattr(item, "SetKeepTopBottom") else item.SetKeepStartEnd)(keep_ends)
    return run


def patches(same_net, priority):
    """New zones over the middle of each zone: of its own net or of another one."""
    def run(board):
        nets = [n for n in board.GetNetsByNetcode().values() if n.GetNetCode() > 0 and
                sum(1 for p in board.GetPads() if p.GetNetCode() == n.GetNetCode()) > 2]

        for k, zone in enumerate([z for z in board.Zones() if not z.GetIsRuleArea() and not z.IsTeardropArea()][:6]):
            box = zone.GetBoundingBox()
            new = pcbnew.ZONE(board)
            new.SetLayerSet(zone.GetLayerSet())
            new.SetNet(zone.GetNet() if same_net else nets[k % len(nets)])
            new.SetAssignedPriority(priority)
            new.SetMinThickness(zone.GetMinThickness())
            new.SetLocalClearance(pcbnew.FromMM(0.3))
            new.SetIslandRemovalMode(zone.GetIslandRemovalMode())
            x, y, w, h = box.GetX(), box.GetY(), box.GetWidth(), box.GetHeight()
            outline = new.Outline()
            outline.NewOutline()

            for fx, fy in ((0.2, 0.25), (0.55, 0.2), (0.8, 0.5), (0.5, 0.85), (0.3, 0.6)):
                outline.Append(int(x + fx * w), int(y + fy * h))

            board.Add(new)
    return run


VARIANTS = {
    "hatch": hatch(0, 0, 0),
    "hatch45": hatch(45, 0.5, 2),
    "hatch_chamfer": hatch(30, 0.4, 1, 1),
    "chamfer": corners(pcbnew.ZONE_SETTINGS.SMOOTHING_CHAMFER, 3),
    "fillet": corners(pcbnew.ZONE_SETTINGS.SMOOTHING_FILLET, 4),
    "solid": each_zone(lambda z: z.SetPadConnection(pcbnew.ZONE_CONNECTION_FULL)),
    "none": each_zone(lambda z: z.SetPadConnection(pcbnew.ZONE_CONNECTION_NONE)),
    "tht_thermal": each_zone(lambda z: z.SetPadConnection(pcbnew.ZONE_CONNECTION_THT_THERMAL)),
    "islands_stay": islands(1),
    "islands_area": islands(2, 8),
    "wide": each_zone(lambda z: z.SetMinThickness(pcbnew.FromMM(0.6))),
    "unused": unused_layers(False),
    "unused_ends": unused_layers(True),
    "over": patches(False, 200),
    "under": patches(False, 0),
    "same_over": patches(True, 200),
    "same_equal": patches(True, 0),
}


def variant_of(path, name, args):
    """Writes the board with a variant's settings; returns its path."""
    folder = os.path.join(args.work, "variants", os.path.splitext(os.path.basename(path))[0])
    out = os.path.join(folder, name + ".kicad_pcb")
    os.replace(copy_board(path, os.path.join(folder, name)), out)

    for ext in (".kicad_pro", ".kicad_dru"):
        if os.path.exists(os.path.join(folder, name, "board" + ext)):
            os.replace(os.path.join(folder, name, "board" + ext), os.path.join(folder, name + ext))

    board = pcbnew.LoadBoard(out)
    VARIANTS[name](board)
    pcbnew.SaveBoard(out, board)
    return out


def compare(path, args):
    name = os.path.splitext(os.path.basename(path))[0]

    if os.path.basename(os.path.dirname(os.path.dirname(path))) == "variants":
        name = os.path.basename(os.path.dirname(path)) + " " + name

    work = os.path.join(args.work, "".join(c if c.isalnum() else "_" for c in name))
    kicad_file = copy_board(path, os.path.join(work, "kicad"))
    ours_file = copy_board(path, os.path.join(work, "netloom"))

    board = pcbnew.LoadBoard(kicad_file)
    start = time.time()
    pcbnew.ZONE_FILLER(board).Fill(board.Zones())
    kicad_s = time.time() - start
    pcbnew.SaveBoard(kicad_file, board)

    start = time.time()
    run = subprocess.run([args.kpcli, "zonefill", ours_file, ours_file], capture_output=True, text=True,
                         encoding="utf-8", errors="replace")
    ours_s = time.time() - start

    if run.returncode != 0:
        print("%s: kpcli failed: %s" % (name, (run.stdout + run.stderr).strip()[-300:]))
        return False

    kb, nb = pcbnew.LoadBoard(kicad_file), pcbnew.LoadBoard(ours_file)
    a, b = fills(kb), fills(nb)
    rows = []
    total_k = total_only_k = total_only_n = 0.0

    for key, (pk, zone) in a.items():
        pn = b[key][0] if key in b else pcbnew.SHAPE_POLY_SET()
        only_k = pcbnew.SHAPE_POLY_SET(pk)
        only_k.BooleanSubtract(pn)
        only_n = pcbnew.SHAPE_POLY_SET(pn)
        only_n.BooleanSubtract(pk)
        ak, an = pk.Area() / IU2, pn.Area() / IU2
        ok_, on_ = only_k.Area() / IU2, only_n.Area() / IU2
        total_k += ak
        total_only_k += ok_
        total_only_n += on_
        biggest = ""

        for poly, label in ((only_k, "KiCad"), (only_n, "ours")):
            best = max(range(poly.OutlineCount()), key=lambda i: poly.Outline(i).Area(), default=None)

            if best is not None and poly.Outline(best).Area() / IU2 > 0.01:
                c = poly.Outline(best).BBox().Centre()
                biggest += " %s+%.3f@(%.2f,%.2f)" % (label, poly.Outline(best).Area() / IU2, c.x / 1e6, c.y / 1e6)

        rows.append((ok_ + on_, ak, an, ok_, on_, pk.OutlineCount(), pn.OutlineCount(), key, zone.GetNetname(), biggest))

    # layers on which pads and vias without unused copper are joined to a zone
    joined = [{(i.GetClass(), i.m_Uuid.AsString(), layer) for i in list(b.GetTracks()) + list(b.GetPads())
               if i.GetClass() in ("PCB_VIA", "PAD") and i.GetRemoveUnconnected() for layer in b.GetEnabledLayers().CuStack()
               if i.GetZoneLayerOverride(layer) == pcbnew.ZLO_FORCE_FLASHED} for b in (kb, nb)]
    rows.sort(key=lambda r: -r[0])
    diff = 100.0 * (total_only_k + total_only_n) / total_k if total_k else 0.0
    bad = [r for r in rows if r[0] > args.min_area and r[0] > args.limit / 100.0 * max(r[1], r[2], 1e-9)]
    islands = sum(1 for r in rows if r[5] != r[6])
    print("%-34s layers %4d  area %10.1f mm2  only KiCad %8.3f  only ours %8.3f  diff %.4f %%  islands differ %d  "
          "bad %d  flashed %d differ %d  time KiCad %.2f s ours %.2f s" % (
              name[:34], len(rows), total_k, total_only_k, total_only_n, diff, islands, len(bad),
              len(joined[0]), len(joined[0] ^ joined[1]), kicad_s, ours_s))

    for r in (rows if args.all else bad)[:args.show]:
        print("    %-9s %-18s KiCad %9.3f ours %9.3f  only KiCad %8.4f only ours %8.4f  islands %d/%d %s" % (
            r[7][1], r[8][:18], r[1], r[2], r[3], r[4], r[5], r[6], r[9]))

    return not bad


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--kpcli", required=True)
    ap.add_argument("--work", required=True)
    ap.add_argument("--limit", type=float, default=0.5, help="percent of a layer's copper")
    ap.add_argument("--min-area", type=float, default=0.02, help="mm2")
    ap.add_argument("--show", type=int, default=12)
    ap.add_argument("--variants", metavar="all|NAME,NAME...", help=", ".join(VARIANTS))
    ap.add_argument("--jobs", type=int, default=4, help="boards at the same time")
    ap.add_argument("--all", action="store_true", help="list good layers too")
    ap.add_argument("boards", nargs="+")
    args = ap.parse_args()
    names = [n for n in VARIANTS if args.variants == "all" or n in (args.variants or "").split(",")]
    work = [(b, n) for b in args.boards for n in (names or [None])]

    if len(work) == 1:
        board, name = work[0]
        return 0 if compare(variant_of(board, name, args) if name else board, args) else 1

    # each one in a process of its own: pcbnew keeps rules of the first project it has loaded
    def run(item):
        command = [sys.executable, os.path.abspath(__file__), "--kpcli", args.kpcli, "--work", args.work, "--limit",
                   str(args.limit), "--min-area", str(args.min_area), "--show", str(args.show), item[0]]
        command += ["--all"] if args.all else []
        command += ["--variants", item[1]] if item[1] else []
        done = subprocess.run(command, capture_output=True, text=True, encoding="utf-8", errors="replace")
        print("\n".join(l for l in (done.stdout + done.stderr).splitlines()
                        if "duplicate image handler" not in l and "substituting" not in l), flush=True)
        return done.returncode == 0

    with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
        good = list(pool.map(run, work))

    print("%d of %d boards within %.2f %%" % (sum(good), len(good), args.limit))
    return 0 if all(good) else 1


if __name__ == "__main__":
    sys.exit(main())
