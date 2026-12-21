#!/usr/bin/env python3
"""Writes the boards of the zone fill ctests, filled by KiCad 10 itself.

    "C:/Program Files/KiCad/10.0/bin/python.exe" tools/oracle/zone_fill_fixture.py samples/calc/zones

pour.kicad_pcb   two sides poured with ground round pads of every shape, tracks, arcs, vias, text,
                 a rule area, a cutout, holes without copper, a higher zone of another net and one
                 of the same net
planes.kicad_pcb inner layers: a hatched plane, planes with chamfered and rounded corners that make
                 room for each other, pads and vias without copper on unused layers

ctest fills them again with "kpcli zonefill <board> <out> --check 0.5" and compares the areas.
"""
import os
import sys

import pcbnew
import wx

MM = pcbnew.FromMM
GND, VCC, SIG = "GND", "+5V", "SIG"


def at(x, y):
    return pcbnew.VECTOR2I(MM(x), MM(y))


def add_net(board, name):
    net = pcbnew.NETINFO_ITEM(board, name)
    board.Add(net)
    return net


def add_outline(board, width, height, radius):
    """A board with round corners."""
    def edge(shape, *points):
        s = pcbnew.PCB_SHAPE(board, shape)
        s.SetLayer(pcbnew.Edge_Cuts)
        s.SetWidth(MM(0.1))

        if shape == pcbnew.SHAPE_T_SEGMENT:
            s.SetStart(at(*points[0]))
            s.SetEnd(at(*points[1]))
        elif shape == pcbnew.SHAPE_T_CIRCLE:
            s.SetCenter(at(*points[0]))
            s.SetEnd(at(points[0][0] + points[1], points[0][1]))
        else:
            s.SetArcGeometry(*[at(*p) for p in points])

        board.Add(s)

    w, h, r, k = width, height, radius, radius * (1 - 0.5 ** 0.5)
    edge(pcbnew.SHAPE_T_SEGMENT, (r, 0), (w - r, 0))
    edge(pcbnew.SHAPE_T_SEGMENT, (w, r), (w, h - r))
    edge(pcbnew.SHAPE_T_SEGMENT, (w - r, h), (r, h))
    edge(pcbnew.SHAPE_T_SEGMENT, (0, h - r), (0, r))
    edge(pcbnew.SHAPE_T_ARC, (0, r), (k, k), (r, 0))
    edge(pcbnew.SHAPE_T_ARC, (w - r, 0), (w - k, k), (w, r))
    edge(pcbnew.SHAPE_T_ARC, (w, h - r), (w - k, h - k), (w - r, h))
    edge(pcbnew.SHAPE_T_ARC, (r, h), (k, h - k), (0, h - r))
    return edge


def add_zone(board, net, layers, points, **options):
    zone = pcbnew.ZONE(board)
    zone.SetLayerSet(layer_set(layers))
    outline = zone.Outline()
    outline.NewOutline()

    for x, y in points:
        outline.Append(MM(x), MM(y))

    if net:
        zone.SetNet(net)

    zone.SetMinThickness(MM(0.25))
    zone.SetLocalClearance(MM(0.3))
    zone.SetThermalReliefGap(MM(0.35))
    zone.SetThermalReliefSpokeWidth(MM(0.4))

    for name, value in options.items():
        getattr(zone, "Set" + name)(value)

    board.Add(zone)
    return zone


def layer_set(layers):
    out = pcbnew.LSET()

    for layer in layers:
        out.AddLayer(layer)

    return out


def add_pad(footprint, number, x, y, shape, size, net, drill=None, angle=0, side=pcbnew.F_Cu, **options):
    pad = pcbnew.PAD(footprint)
    pad.SetNumber(str(number))
    pad.SetFrontShape(shape)
    pad.SetSize(pcbnew.F_Cu, at(*size))

    if drill:
        pad.SetAttribute(pcbnew.PAD_ATTRIB_PTH)
        pad.SetDrillSize(at(*drill))
        pad.SetDrillShape(pcbnew.PAD_DRILL_SHAPE_CIRCLE if drill[0] == drill[1] else pcbnew.PAD_DRILL_SHAPE_OBLONG)
        pad.SetLayerSet(pad.PTHMask())
    else:
        pad.SetAttribute(pcbnew.PAD_ATTRIB_SMD)
        pad.SetLayerSet(pad.SMDMask() if side == pcbnew.F_Cu else layer_set([pcbnew.B_Cu, pcbnew.B_Mask]))

    for name, value in options.items():
        setter = getattr(pad, "Set" + name)
        setter(*value) if isinstance(value, tuple) else setter(value)

    footprint.Add(pad)
    pad.SetFPRelativePosition(at(x, y))
    pad.SetFPRelativeOrientation(pcbnew.EDA_ANGLE(angle, pcbnew.DEGREES_T))

    if net:
        pad.SetNet(net)

    return pad


def every_shape(board, reference, x, y, angle, nets):
    """One footprint with a pad of every shape; the nets take turns."""
    f = pcbnew.FOOTPRINT(board)
    f.SetReference(reference)
    f.Reference().SetLayer(pcbnew.F_SilkS)
    board.Add(f)
    c, r, o, rr, ch, tr = (pcbnew.PAD_SHAPE_CIRCLE, pcbnew.PAD_SHAPE_RECT, pcbnew.PAD_SHAPE_OVAL, pcbnew.PAD_SHAPE_ROUNDRECT,
                           pcbnew.PAD_SHAPE_CHAMFERED_RECT, pcbnew.PAD_SHAPE_TRAPEZOID)
    pads = [(c, (1.8, 1.8), (0.9, 0.9), 0, {}), (r, (1.6, 2.4), (0.8, 0.8), 0, {}), (o, (1.5, 2.6), (0.8, 1.6), 0, {}),
            (o, (1.6, 1.6), (0.8, 0.8), 0, {}), (rr, (1.2, 2.2), None, 20, {"RoundRectRadiusRatio": (pcbnew.F_Cu, 0.3)}),
            (r, (1.0, 2.0), None, 0, {"LocalZoneConnection": pcbnew.ZONE_CONNECTION_FULL}),
            (ch, (1.8, 1.8), None, 0, {"ChamferRectRatio": (pcbnew.F_Cu, 0.3), "ChamferPositions": (pcbnew.F_Cu, 5)}),
            (tr, (1.6, 2.2), None, 0, {"Delta": (pcbnew.F_Cu, at(0, 0.6))}),
            (c, (1.6, 1.6), None, 0, {"LocalZoneConnection": pcbnew.ZONE_CONNECTION_NONE})]

    for i, (shape, size, drill, turn, options) in enumerate(pads):
        add_pad(f, i + 1, (i % 5) * 4.2, (i // 5) * 4.6, shape, size, nets[i % len(nets)], drill, turn, **options)

    f.SetPosition(at(x, y))
    f.SetOrientationDegrees(angle)


def add_hole(board, x, y, drill):
    f = pcbnew.FOOTPRINT(board)
    f.SetReference("H")
    board.Add(f)
    pad = add_pad(f, "", 0, 0, pcbnew.PAD_SHAPE_CIRCLE, (drill, drill), None, (drill, drill))
    pad.SetAttribute(pcbnew.PAD_ATTRIB_NPTH)
    pad.SetLayerSet(pad.UnplatedHoleMask())
    f.SetPosition(at(x, y))


def add_track(board, net, layer, width, *points):
    for a, b in zip(points, points[1:]):
        t = pcbnew.PCB_TRACK(board)
        t.SetStart(at(*a))
        t.SetEnd(at(*b))
        t.SetWidth(MM(width))
        t.SetLayer(layer)
        t.SetNet(net)
        board.Add(t)


def add_via(board, net, x, y, size=0.8, drill=0.4, unused=False):
    v = pcbnew.PCB_VIA(board)
    v.SetPosition(at(x, y))
    v.SetWidth(MM(size))
    v.SetDrill(MM(drill))
    v.SetNet(net)
    v.SetRemoveUnconnected(unused)
    board.Add(v)


def pour():
    board = pcbnew.BOARD()
    gnd, vcc, sig = [add_net(board, n) for n in (GND, VCC, SIG)]
    edge = add_outline(board, 70, 46, 3)
    edge(pcbnew.SHAPE_T_CIRCLE, (60, 36), 4)
    every_shape(board, "J1", 6, 6, 0, [gnd, sig, vcc])
    every_shape(board, "J2", 34, 9, -30, [sig, gnd])
    every_shape(board, "J3", 8, 36, 90, [vcc, gnd, gnd])
    add_hole(board, 64, 5, 3.2)
    add_track(board, sig, pcbnew.F_Cu, 0.3, (10.2, 6), (10.2, 14), (30, 20), (50, 20), (50, 40))
    add_track(board, sig, pcbnew.B_Cu, 0.5, (4, 41), (40, 41), (52, 29), (66, 29))
    add_track(board, gnd, pcbnew.F_Cu, 0.4, (45, 30), (45, 34))

    arc = pcbnew.PCB_ARC(board)
    arc.SetStart(at(52, 8))
    arc.SetMid(at(57, 13))
    arc.SetEnd(at(52, 18))
    arc.SetWidth(MM(0.4))
    arc.SetLayer(pcbnew.F_Cu)
    arc.SetNet(vcc)
    board.Add(arc)

    for i in range(6):
        add_via(board, (gnd, sig)[i % 2], 22 + 3.1 * i, 30 + 1.3 * (i % 3))

    text = pcbnew.PCB_TEXT(board)
    text.SetText("NETLOOM 10")
    text.SetLayer(pcbnew.F_Cu)
    text.SetTextSize(at(2, 2))
    text.SetTextThickness(MM(0.3))
    text.SetPosition(at(26, 25))
    text.SetTextAngleDegrees(10)
    board.Add(text)

    whole = [(0.5, 0.5), (69.5, 0.5), (69.5, 45.5), (0.5, 45.5)]
    add_zone(board, gnd, [pcbnew.F_Cu, pcbnew.B_Cu], whole)
    add_zone(board, vcc, [pcbnew.B_Cu], [(36, 4), (58, 4), (58, 14), (47, 24), (36, 18)], AssignedPriority=3)
    add_zone(board, gnd, [pcbnew.B_Cu], [(3, 24), (20, 24), (24, 34), (3, 34)], AssignedPriority=5,
             PadConnection=pcbnew.ZONE_CONNECTION_FULL)
    area = add_zone(board, None, [pcbnew.F_Cu], [(56, 22), (66, 22), (66, 28), (56, 28)])
    area.SetIsRuleArea(True)
    area.SetDoNotAllowZoneFills(True)
    area.SetDoNotAllowTracks(False)
    area.SetDoNotAllowVias(False)
    area.SetDoNotAllowPads(False)
    area.SetDoNotAllowFootprints(False)
    return board


def planes():
    board = pcbnew.BOARD()
    board.SetCopperLayerCount(4)
    gnd, vcc, sig = [add_net(board, n) for n in (GND, VCC, SIG)]
    add_outline(board, 60, 40, 2)
    every_shape(board, "J1", 8, 8, 0, [gnd, vcc, sig])
    every_shape(board, "J2", 30, 26, 15, [vcc, gnd])

    for pad in board.GetPads():
        if pad.GetAttribute() == pcbnew.PAD_ATTRIB_PTH:
            pad.SetRemoveUnconnected(True)
            pad.SetKeepTopBottom(True)

    for i in range(14):
        add_via(board, (gnd, vcc, sig)[i % 3], 6 + 3.6 * i, 19 + 2.2 * (i % 4), unused=i % 2 == 0)

    whole = [(0.8, 0.8), (59.2, 0.8), (59.2, 39.2), (0.8, 39.2)]
    hatched = add_zone(board, gnd, [pcbnew.In1_Cu], whole, FillMode=pcbnew.ZONE_FILL_MODE_HATCH_PATTERN,
                       HatchThickness=MM(0.8), HatchGap=MM(1.4), HatchSmoothingLevel=2, HatchSmoothingValue=0.3)
    hatched.SetHatchOrientation(pcbnew.EDA_ANGLE(45, pcbnew.DEGREES_T))
    add_zone(board, gnd, [pcbnew.In2_Cu], whole, CornerSmoothingType=pcbnew.ZONE_SETTINGS.SMOOTHING_FILLET, CornerRadius=MM(3))
    add_zone(board, vcc, [pcbnew.In2_Cu], [(5, 14), (26, 14), (30, 4), (54, 4), (54, 24), (40, 34), (5, 34)],
             AssignedPriority=2, CornerSmoothingType=pcbnew.ZONE_SETTINGS.SMOOTHING_CHAMFER, CornerRadius=MM(2))
    add_zone(board, sig, [pcbnew.In2_Cu], [(34, 8), (50, 8), (50, 18), (34, 18)], AssignedPriority=7,
             IslandRemovalMode=1)
    return board


def main():
    app = wx.App(False)  # noqa: F841  pcbnew wants one
    wx.Log.SetActiveTarget(wx.LogStderr())
    folder = sys.argv[1]
    os.makedirs(folder, exist_ok=True)

    for name, make in (("pour", pour), ("planes", planes)):
        path = os.path.join(folder, name + ".kicad_pcb")
        pcbnew.SaveBoard(path, make(), True)
        board = pcbnew.LoadBoard(path)
        pcbnew.ZONE_FILLER(board).Fill(board.Zones())
        pcbnew.SaveBoard(path, board, True)

        for extra in (".kicad_prl", ".kicad_pro"):
            if os.path.exists(os.path.join(folder, name + extra)):
                os.remove(os.path.join(folder, name + extra))

        areas = ["%s/%s %.1f" % (z.GetNetname(), board.GetLayerName(layer), z.GetFilledPolysList(layer).Area() / 1e12)
                 for z in board.Zones() if not z.GetIsRuleArea() for layer in z.GetLayerSet().CuStack()]
        print(path, os.path.getsize(path), "bytes;", ", ".join(areas), "mm2")


if __name__ == "__main__":
    main()
