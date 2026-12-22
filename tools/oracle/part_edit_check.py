#!/usr/bin/env python3
# Netloom - footprint editor against KiCad: the same edit, once with kpcli part and once with pcbnew
#
# This program is free software: you can redistribute it and/or modify it under the terms of the
# GNU General Public License as published by the Free Software Foundation, either version 3 of the
# License, or (at your option) any later version.
#
#   "C:/Program Files/KiCad/10.0/bin/python.exe" tools/oracle/part_edit_check.py KPCLI WORK [--every N] [--lib GLOB]
#
# Every edit is applied to a footprint of KiCad's own library by both programs; pcbnew then reads and
# writes both results, and the two files must say the same. --symbols: every symbol after an edit is
# read and written by kicad-cli, which must not change what it means.

import argparse
import glob
import json
import os
import re
import shutil
import subprocess
import sys

try:   # KiCad's messages would open a window on the user's screen and stop the script
    import wx

    _app = wx.App(False) if not wx.GetApp() else None
    wx.Log.SetActiveTarget(wx.LogStderr())
except ImportError:
    pass

import pcbnew

SHARE = os.environ.get('KICAD_SHARE', 'C:/Program Files/KiCad/10.0/share/kicad')
CLI = os.environ.get('KICAD_CLI', 'C:/Program Files/KiCad/10.0/bin/kicad-cli.exe')


def mm(v):
    return pcbnew.FromMM(v)


def point(x, y):
    return pcbnew.VECTOR2I(mm(x), mm(y))


def tokens(text):
    out, stack = None, []

    for t in re.findall(r'"(?:\\.|[^"\\])*"|[()]|[^\s()"]+', text):
        if t == '(':
            stack.append([])
        elif t == ')':
            top = stack.pop()

            if stack:
                stack[-1].append(top)
            else:
                out = top
        else:
            stack[-1].append(t)

    return out


NOISE = {'uuid', 'tstamp', 'generator', 'generator_version', 'render_cache'}


def number(t):
    try:
        v = round(float(t), 5)
        return 0.0 if v == 0 else v
    except ValueError:
        return t


def plain(node):
    """Comparable form: numbers rounded to 10 nm, angles of a turn, unordered lists sorted."""
    if isinstance(node, str):
        return number(node) if not node.startswith('"') else node

    kids = [plain(k) for k in node if not (isinstance(k, list) and k and k[0] in NOISE)]

    if kids and kids[0] == 'at' and len(kids) > 3:
        kids[3] = kids[3] % 360.0

        if kids[3] == 0.0:
            kids.pop(3)

    if kids and kids[0] in ('layers', 'footprint'):
        kids = kids[:1] + sorted(kids[1:], key=repr)

    return kids


def differences(a, b, path=''):
    if type(a) is not type(b) or not isinstance(a, list):
        same = a == b or (isinstance(a, float) and isinstance(b, float) and abs(a - b) < 1.5e-5)
        return [] if same else ['%s: %r / %r' % (path, a, b)]

    if len(a) != len(b):
        extra = [k for k in a if k not in b][:2] + ['/'] + [k for k in b if k not in a][:2]
        return ['%s: %s' % (path, repr(extra)[:600])]

    out = []

    for x, y in zip(a, b):
        out += differences(x, y, path + '/' + (str(a[0]) if a and isinstance(a[0], str) else ''))

    return out


class Kicad:
    def __init__(self, work):
        self.io = pcbnew.PCB_IO_KICAD_SEXPR()
        self.work = work

    def load(self, folder, name):
        return self.io.FootprintLoad(folder, name)

    def text(self, fp, where):
        folder = os.path.join(self.work, where + '.pretty')
        os.makedirs(folder, exist_ok=True)
        name = str(fp.GetFPID().GetLibItemName())
        self.io.FootprintSave(folder, fp)
        path = os.path.join(folder, name.replace('/', '{slash}') + '.kicad_mod')

        with open(path, encoding='utf-8') as f:
            return f.read()


def pads(fp):
    return list(fp.Pads())


def numbered(fp):
    # KiCad drops the number of a pad without copper when it reads the file
    return [p for p in fp.Pads() if p.CanHaveNumber()]


def everything(fp):
    # KiCad adds the fields that a file leaves out
    return list(fp.Pads()) + list(fp.GraphicalItems()) + [f for f in fp.GetFields() if f.GetName() in fp.in_file]


def move(items, dx, dy):
    for i in items:
        i.Move(point(dx, dy))


def rotate(items, x, y, degrees):
    for i in items:
        i.Rotate(point(x, y), pcbnew.EDA_ANGLE(degrees, pcbnew.DEGREES_T))


def mirror(items, x, y, left_right):
    for i in items:
        # KiCad mirrors pads in the editor only (a message window here): see pad_outlines
        if i.GetClass() != 'PAD':
            i.Mirror(point(x, y), pcbnew.FLIP_DIRECTION_LEFT_RIGHT if left_right else pcbnew.FLIP_DIRECTION_TOP_BOTTOM)


def outline(pad, sx, sy, layer):
    """Copper of a pad with its holes, mirrored by hand."""
    shape = pcbnew.SHAPE_POLY_SET()
    pad.TransformShapeToPolygon(shape, layer, 0, 1000, pcbnew.ERROR_INSIDE)
    out = pcbnew.SHAPE_POLY_SET()

    for k in range(shape.OutlineCount()):
        line = shape.Outline(k)
        out.NewOutline()

        for i in range(line.PointCount()):
            p = line.CPoint(i)
            out.Append(p.x * sx, p.y * sy)

    out.Simplify()
    return out


def pad_outlines(ours, theirs, left_right):
    """Pads mirrored by Netloom against the mirrored outlines of KiCad's: differences in mm2."""
    out = []
    sx, sy = (-1, 1) if left_right else (1, -1)

    for n, (a, b) in enumerate(zip(pads(ours), pads(theirs))):
        for layer in (pcbnew.F_Cu, pcbnew.B_Cu):
            if not b.IsOnLayer(layer):
                continue

            one, two = outline(a, 1, 1, layer), outline(b, sx, sy, layer)
            area = two.Area()
            one.BooleanXor(two)

            # arcs are cut into chords: a thousandth of the outline
            if one.Area() > area * 0.004 + 1e6:
                out.append('pad %d %s: %.5f of %.5f mm2' % (n, b.GetNumber(), one.Area() / 1e12, area / 1e12))

        d, e = a.GetPosition(), b.GetPosition()

        if abs(d.x - e.x * sx) > 2 or abs(d.y - e.y * sy) > 2 or a.GetNumber() != b.GetNumber():
            out.append('pad %d is elsewhere' % n)

    return out


def size(fp, x, y):
    for p in pads(fp):
        s = p.GetSize(pcbnew.F_Cu)
        p.SetSize(pcbnew.F_Cu, pcbnew.VECTOR2I(mm(x) if x else s.x, mm(y) if y else s.y))


def each(items, call):
    for i in items:
        call(i)


def layers(fp, add, drop):
    for p in pads(fp):
        s = p.GetLayerSet()

        for l in add:
            s.AddLayer(l)

        for l in drop:
            s.RemoveLayer(l)

        p.SetLayerSet(s)


def shapes(fp):
    return [g for g in fp.GraphicalItems() if g.GetClass() == 'PCB_SHAPE']


# kpcli turns about the middle of what is selected; "@" is replaced by the origin
EDITS = {
    'move': (['move', 'all', '1.23', '-0.77'], lambda fp: move(everything(fp), 1.23, -0.77)),
    'rotate 90': (['turn', 'all', '90'], lambda fp: rotate(everything(fp), 0, 0, 90)),
    'rotate 180': (['turn', 'all', '180'], lambda fp: rotate(everything(fp), 0, 0, 180)),
    'rotate 270': (['turn', 'all', '270'], lambda fp: rotate(everything(fp), 0, 0, 270)),
    'mirror h': (['flip', 'all', 'h'], lambda fp: mirror(everything(fp), 0, 0, True)),
    'mirror v': (['flip', 'all', 'v'], lambda fp: mirror(everything(fp), 0, 0, False)),
    'pad width': (['set', 'pads', 'size.x', '1.1'], lambda fp: size(fp, 1.1, None)),
    'pad number': (['set', 'pads', 'number', 'A7'], lambda fp: each(numbered(fp), lambda p: p.SetNumber('A7'))),
    'pad angle': (['set', 'pads', 'angle', '30'],
                  lambda fp: each(pads(fp), lambda p: p.SetOrientation(pcbnew.EDA_ANGLE(30.0, pcbnew.DEGREES_T)))),
    'pad x': (['set', 'pads', 'at.x', '2.5'], lambda fp: each(pads(fp), lambda p: p.SetX(mm(2.5)))),
    'pad clearance': (['set', 'pads', 'clearance', '0.31'],
                      lambda fp: each(pads(fp), lambda p: p.SetLocalClearance(mm(0.31)))),
    'pad mask': (['set', 'pads', 'solder_mask_margin', '0.07'],
                 lambda fp: each(pads(fp), lambda p: p.SetLocalSolderMaskMargin(mm(0.07)))),
    'pad rect': (['set', 'pads', 'shape', 'rect'],
                 lambda fp: each(pads(fp), lambda p: p.SetShape(pcbnew.F_Cu, pcbnew.PAD_SHAPE_RECTANGLE))),
    'pad oval': (['set', 'pads', 'shape', 'oval'],
                 lambda fp: each(pads(fp), lambda p: p.SetShape(pcbnew.F_Cu, pcbnew.PAD_SHAPE_OVAL))),
    'pad paste': (['set', 'pads', 'paste.front', '1'], lambda fp: layers(fp, [pcbnew.F_Paste], [])),
    'pad no mask': (['set', 'pads', 'mask.front', '0'], lambda fp: layers(fp, [], [pcbnew.F_Mask])),
    'pad thermal': (['set', 'pads', 'zone_connect', '2'],
                    lambda fp: each(pads(fp), lambda p: p.SetLocalZoneConnection(pcbnew.ZONE_CONNECTION_FULL))),
    'line width': (['set', 'shapes', 'line_width', '0.2'],
                   lambda fp: each(shapes(fp), lambda s: s.SetWidth(mm(0.2)))),
    'line layer': (['set', 'shapes', 'layer', 'Dwgs.User'],
                   lambda fp: each(shapes(fp), lambda s: s.SetLayer(pcbnew.Dwgs_User))),
    'reference': (['set', 'reference', 'text', 'U1 "x"'], lambda fp: fp.SetReference('U1 "x"')),
    'hide': (['set', 'reference', 'visible', '0'], lambda fp: fp.Reference().SetVisible(False)),
    'text size': (['set', 'reference', 'text_height', '0.8'],
                  lambda fp: fp.Reference().SetTextHeight(mm(0.8))),
    'text left': (['set', 'reference', 'h_align', '-1'],
                  lambda fp: fp.Reference().SetHorizJustify(pcbnew.GR_TEXT_H_ALIGN_LEFT)),
    'through hole': (['set', '-', 'type', 'through_hole'],
                     lambda fp: fp.SetAttributes((fp.GetAttributes() & ~3) | pcbnew.FP_THROUGH_HOLE)),
    'no bom': (['set', '-', 'attr.exclude_from_bom', '1'], lambda fp: fp.SetExcludedFromBOM(True)),
    'descr': (['set', '-', 'descr', 'a "b"'], lambda fp: fp.SetLibDescription('a "b"')),
    'delete': (['delete', 'pads'], lambda fp: each(pads(fp), fp.Delete)),
}


def check_footprints(kpcli, work, every, pattern, only):
    files = sorted(glob.glob(os.path.join(SHARE, 'footprints', pattern, '*.kicad_mod')))[::every]
    kicad = Kicad(work)
    total, bad, refused = 0, {}, {}

    for path in files:
        folder, name = os.path.split(path)
        name = name[:-len('.kicad_mod')]

        for edit, (command, call) in EDITS.items():
            if only and edit not in only:
                continue

            out = os.path.join(work, 'netloom.pretty')
            os.makedirs(out, exist_ok=True)
            made = os.path.join(out, name + '.kicad_mod')
            run = subprocess.run([kpcli, 'part', path] + command + ['out', made], capture_output=True, encoding='utf-8')

            if 'nothing is selected' in run.stderr:
                continue

            if run.returncode:
                refused.setdefault(edit + ': ' + run.stderr.strip()[:120], []).append(name)
                continue

            total += 1
            theirs, ours = kicad.load(folder, name), kicad.load(out, name)

            with open(path, encoding='utf-8') as f:
                theirs.in_file = set(re.findall(r'\(property "([^"]*)"', f.read())) | {'Reference', 'Value'}

            outlines = pad_outlines(ours, theirs, edit == 'mirror h') if edit.startswith('mirror') else []
            call(theirs)
            a = plain(tokens(kicad.text(ours, 'a')))
            b = plain(tokens(kicad.text(theirs, 'b')))

            if edit.startswith('mirror'):
                a, b = ([k for k in side if k[0] != 'pad'] for side in (a, b))

            if edit in ('pad rect', 'pad oval'):
                for side in (a, b):   # KiCad's dialog changes the angle of the spokes, the call does not
                    for k in side:
                        if k[0] == 'pad':
                            k[:] = [m for m in k if m[0] != 'thermal_bridge_angle']

            diff = differences(a, b) + outlines
            os.remove(made)

            if diff:
                bad.setdefault(edit, []).append((name, diff))

    print('%d edits of %d footprints, %d differ' % (total, len(files), sum(len(v) for v in bad.values())))

    for edit, list_ in bad.items():
        print('  %s: %d' % (edit, len(list_)))

        for name, diff in list_[:3]:
            print('    %s: %d: %s' % (name, len(diff), ' | '.join(d[:400] for d in diff[:2])))

    for why, names in refused.items():
        print('  refused %d: %s (%s)' % (len(names), why, names[0]))

    return not bad


SYMBOL_EDITS = [
    [],
    ['move', 'all', '1.27', '-2.54'],
    ['turn', 'all', '90'],
    ['flip', 'all', 'h'],
    ['set', 'pads', 'length', '5.08'],
    ['set', 'pads', 'name', '~{RESET}'],
    ['set', '-', 'field.Value', 'X "1"'],
    ['set', '-', 'field_add', 'Maker'],
]


def unit_items(node):
    """What a symbol says: KiCad orders units, items and fields its own way."""
    if not isinstance(node, list):
        return node

    kids = [unit_items(k) for k in node]
    return kids[:1] + sorted(kids[1:], key=repr) if kids and kids[0] in ('symbol', 'kicad_symbol_lib') else kids


def check_symbols(kpcli, work, every, pattern):
    """Edits on many symbols of a library, one after the other; then KiCad reads and writes the library."""
    total, bad = 0, 0

    for path in sorted(glob.glob(os.path.join(SHARE, 'symbols', pattern + '.kicad_sym'))):
        listed = subprocess.run([kpcli, 'symbols', path], capture_output=True, encoding='utf-8').stdout.splitlines()
        made, again = os.path.join(work, 'a.kicad_sym'), os.path.join(work, 'b.kicad_sym')
        shutil.copyfile(path, made)
        edits = {}

        for n, line in enumerate(listed[::every]):
            name = line.split(' | ')[0]
            command = SYMBOL_EDITS[n % len(SYMBOL_EDITS)]
            run = subprocess.run([kpcli, 'part', made, '--name', name] + command + ['out', made], capture_output=True,
                                 encoding='utf-8')

            # (a derived symbol has nothing but fields)
            if run.returncode and 'nothing is selected' not in run.stderr:
                print('  refused: %s %s: %s' % (name, command, run.stderr.strip()[:200]), flush=True)
            elif not run.returncode:
                edits[json.dumps(name, ensure_ascii=False)] = command
                total += 1

        if os.path.exists(again):
            os.remove(again)

        subprocess.run([CLI, 'sym', 'upgrade', '--force', '-o', again, made], capture_output=True)

        if not os.path.exists(again):
            print('  %s: KiCad cannot read it' % path, flush=True)
            bad += 1
            continue

        sides = []

        for p in (made, again):
            with open(p, encoding='utf-8') as f:
                sides.append({k[1]: unit_items(plain(k)) for k in tokens(f.read()) if k[0] == 'symbol'})

        for name in sorted(set(sides[0]) | set(sides[1])):
            diff = differences(sides[0].get(name, []), sides[1].get(name, []))

            if diff:
                bad += 1
                print('  %s %s: %s' % (name, edits.get(name, 'not edited'), ' | '.join(d[:400] for d in diff[:2])), flush=True)

    print('%d symbols edited, %d differ' % (total, bad))
    return not bad


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('kpcli')
    parser.add_argument('work')
    parser.add_argument('--every', type=int, default=200)
    parser.add_argument('--lib', default='*')
    parser.add_argument('--symbols', action='store_true')
    parser.add_argument('--only', action='append')
    args = parser.parse_args()
    shutil.rmtree(os.path.join(args.work, 'part_edit'), ignore_errors=True)
    work = os.path.join(args.work, 'part_edit')
    os.makedirs(work)
    ok = check_symbols(args.kpcli, work, args.every, args.lib) if args.symbols \
        else check_footprints(args.kpcli, work, args.every, args.lib if args.lib == '*' else args.lib + '.pretty', args.only)
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())
