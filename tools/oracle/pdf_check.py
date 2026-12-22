#!/usr/bin/env python3
"""Compare Netloom's PDF output with KiCad's (kicad-cli), page by page, as pictures.

Boards: every layer, black on white, true to scale: a pixel counts as different when the other
picture has no such pixel within --tol pixels. KiCad writes texts with a font that only resembles
its strokes, so with --kicad-python the boards are compared without their texts (a copy, made by
pcbnew); that texts are right is known from the Gerbers (fab_compare.py), which the PDF is made
from. Known difference: KiCad fills mounting holes without copper on copper layers, Netloom (as
both do in Gerbers) leaves them out. Schematics: the wires' colour and the words of the text layer.
Both PDFs are drawn by PDFium (pip: pypdfium2, numpy, Pillow), so a file PDFium can't read fails.

  python pdf_check.py --kpcli build/kpcli --kicad-cli .../kicad-cli --work DIR files...
"""
import argparse, os, re, shutil, subprocess, sys

import numpy as np
import pypdfium2 as pdfium
from PIL import Image, ImageFilter

DPI = 400


def run(cmd):
    r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    return r.returncode, r.stdout.decode('utf-8', 'replace')


def picture(doc, i, dpi=DPI):
    return doc[i].render(scale=dpi / 72).to_pil().convert('RGB')


def far(a, b, tol):
    """Pixels set in a with none set in b within tol."""
    grown = np.asarray(Image.fromarray((b * 255).astype('uint8')).filter(ImageFilter.MaxFilter(2 * tol + 1))) > 0
    return a & ~grown


def same_size(a, b):
    h, w = min(a.shape[0], b.shape[0]), min(a.shape[1], b.shape[1])
    return a[:h, :w], b[:h, :w]


STRIP = '''
import sys
sys.stderr = open(sys.argv[3], 'w')
import wx
wx.Log.SetActiveTarget(wx.LogStderr())
import pcbnew
b = pcbnew.LoadBoard(sys.argv[1])
for d in list(b.GetDrawings()):
    if isinstance(d, (pcbnew.PCB_TEXT, pcbnew.PCB_TEXTBOX)) or isinstance(d, pcbnew.PCB_DIMENSION_BASE) or 'TABLE' in type(d).__name__.upper():
        b.Delete(d)
bare = []
for f in b.GetFootprints():
    for t in f.GetFields():
        t.SetVisible(False)
    for d in list(f.GraphicalItems()):
        if isinstance(d, (pcbnew.PCB_TEXT, pcbnew.PCB_TEXTBOX)) or isinstance(d, pcbnew.PCB_DIMENSION_BASE):
            f.Delete(d)
    for p in f.Pads():
        s, h = p.GetSize(pcbnew.F_Cu), p.GetDrillSize()
        if p.GetAttribute() == pcbnew.PAD_ATTRIB_NPTH and s.x <= h.x and s.y <= h.y:
            bare.append((p.GetPosition().x / 1e6, p.GetPosition().y / 1e6, max(h.x, h.y) / 1e6))
pcbnew.SaveBoard(sys.argv[2], b)
open(sys.argv[2] + '.holes', 'w').write(repr(bare))
'''


def without_texts(args, path, work):
    """A copy of the board without texts, and its holes without copper (x, y, diameter)."""
    out, script = os.path.join(work, 'bare-' + os.path.basename(path)), os.path.join(work, 'strip.py')
    open(script, 'w').write(STRIP)
    copy = os.path.join(work, 'copy-' + os.path.basename(path))
    shutil.copyfile(path, copy)     # pcbnew leaves a .kicad_prl next to what it opens
    code, log = run([args.kicad_python, script, copy, out, os.path.join(work, 'strip.log')])

    if code or not os.path.exists(out):
        raise RuntimeError('pcbnew: ' + log[-200:])

    return out, eval(open(out + '.holes').read())


def layers_of(path):
    text = open(path, encoding='utf-8', errors='replace').read()
    m = re.search(r'\(layers\s(.*?)\n\s*\)\s*\n', text, re.S)
    names = re.findall(r'\(\d+\s+"?([^"\s)]+)"?\s', m.group(0)) if m else []
    keep = [n for n in names if n.endswith('.Cu') or n in (
        'F.Mask', 'B.Mask', 'F.Paste', 'B.Paste', 'F.SilkS', 'B.SilkS', 'Edge.Cuts', 'F.Fab', 'B.Fab', 'F.CrtYd', 'B.CrtYd')]
    return keep


def check_board(args, path, work):
    name = os.path.splitext(os.path.basename(path))[0]
    ours, theirs = os.path.join(work, name + '-n.pdf'), os.path.join(work, name + '-k.pdf')
    layers, bare = layers_of(path), []

    if args.kicad_python:
        path, bare = without_texts(args, path, work)

    code, out = run([args.kpcli, 'pdf', path, ours, '--bw', '--no-frame-lines', '--layers', ';'.join(layers)])

    if code:
        return f'FAIL {name}: kpcli: {out.strip()[-200:]}', False

    code, out = run([args.kicad_cli, 'pcb', 'export', 'pdf', '--mode-multipage', '--black-and-white', '-l', ','.join(layers),
                     '-o', theirs, path])

    if code or not os.path.exists(theirs):
        return f'skip {name}: kicad-cli: {out.strip()[-120:]}', True

    a, b = pdfium.PdfDocument(ours), pdfium.PdfDocument(theirs)

    if len(a) != len(b):
        return f'FAIL {name}: {len(a)} pages, KiCad {len(b)}', False

    ok, lines = True, []

    for i, layer in enumerate(layers):
        ia, ib = picture(a, i), picture(b, i)
        na, nb = same_size(np.asarray(ia.convert('L')) < 128, np.asarray(ib.convert('L')) < 128)
        more, less = far(na, nb, args.tol), far(nb, na, args.tol)

        if layer.endswith('.Cu') and less.any():
            yy, xx = np.nonzero(less)

            for x, y, d in bare:
                k = DPI / 25.4
                inside = (xx - x * k) ** 2 + (yy - y * k) ** 2 <= ((d / 2 + 0.1) * k) ** 2
                less[yy[inside], xx[inside]] = False

        n, d = int(nb.sum()), int(more.sum()) + int(less.sum())
        good = d <= max(20, n * args.limit)
        ok &= good

        if not good or args.verbose:
            lines.append(f'    {layer:10} ink {n:9} extra {int(more.sum()):7} missing {int(less.sum()):7}'
                         + ('' if good else '  <<<'))

        if not good:
            pic = np.full(na.shape + (3,), 255, 'uint8')
            pic[na & nb] = (200, 200, 200)
            pic[more] = (255, 0, 0)
            pic[less] = (0, 0, 255)
            ys, xs = np.nonzero(more | less)
            Image.fromarray(pic[max(0, ys.min() - 100):ys.max() + 100, max(0, xs.min() - 100):xs.max() + 100]).save(
                os.path.join(work, f'{name}-{layer}.png'))

    return f'{"ok  " if ok else "FAIL"} {name}: {len(layers)} layers' + ''.join('\n' + l for l in lines), ok


def text_of(doc, i):
    # PDFium takes a '-' at the end of a text for a hyphenated line and marks it with U+FFFE
    return doc[i].get_textpage().get_text_range().replace('\ufffe', '- ')


def words(doc, i):
    return set(w for w in re.split(r'\s+', text_of(doc, i)) if len(w) > 2)


def made_of(word, known):
    """PDFium glues texts that touch ("GND" + "V-"): can the word be cut into words of ours?"""
    ends = [True] + [False] * len(word)

    for i in range(1, len(word) + 1):
        ends[i] = any(ends[k] and word[k:i] in known for k in range(i))

    return ends[-1]


def check_schematic(args, path, work):
    name = os.path.splitext(os.path.basename(path))[0]
    ours, theirs = os.path.join(work, name + '-ns.pdf'), os.path.join(work, name + '-ks.pdf')
    code, out = run([args.kpcli, 'pdf', path, ours])

    if code:
        return f'FAIL {name}: kpcli: {out.strip()[-200:]}', False

    code, out = run([args.kicad_cli, 'sch', 'export', 'pdf', '--no-background-color', '-t', '', '-o', theirs, path])

    if code or not os.path.exists(theirs):
        return f'skip {name}: kicad-cli: {out.strip()[-120:]}', True

    a, b = pdfium.PdfDocument(ours), pdfium.PdfDocument(theirs)

    if len(a) != len(b):
        return f'FAIL {name}: {len(a)} pages, KiCad {len(b)}', False

    ok, lines = True, []

    # pages may come in another order: pair them by their words
    left = list(range(len(b)))

    for i in range(len(a)):
        wa = words(a, i)
        j = max(left, key=lambda k: len(wa & words(b, k)) / (1 + len(wa | words(b, k))))
        left.remove(j)
        wb = words(b, j)
        # PDFium joins neighbours into words differently
        text = text_of(a, i)
        joined, known = ''.join(text.split()), set(re.split(r'\s+', text))
        missing = sorted(w for w in wb if w not in joined and not made_of(w, known) and not re.search(r'10\.0\.\d|:$', w))
        pa, pb = same_size(np.asarray(picture(a, i, 200)).astype(int), np.asarray(picture(b, j, 200)).astype(int))
        green = [(p[..., 1] > p[..., 0] + 60) & (p[..., 1] > p[..., 2] + 60) for p in (pa, pb)]
        wires = int(far(green[0], green[1], 2).sum()) + int(far(green[1], green[0], 2).sum())
        n = int(green[1].sum())
        good = wires <= max(20, n * 0.01) and len(missing) <= 0.05 * len(wb) + 3
        ok &= good

        if not good or args.verbose:
            lines.append(f'    page {i + 1}: wire pixels {n}, different {wires}; words {len(wb)}, missing {len(missing)} '
                         f'{missing[:8]}' + ('' if good else '  <<<'))

    return f'{"ok  " if ok else "FAIL"} {name}: {len(a)} sheets' + ''.join('\n' + l for l in lines), ok


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--kpcli', required=True)
    p.add_argument('--kicad-cli', required=True)
    p.add_argument('--kicad-python', help="KiCad's python.exe: compare boards without texts")
    p.add_argument('--work', required=True)
    p.add_argument('--tol', type=int, default=1, help='pixels at 400 dpi (one is 0.06 mm)')
    p.add_argument('--limit', type=float, default=0.0005, help='share of the ink that may differ')
    p.add_argument('--verbose', action='store_true')
    p.add_argument('files', nargs='+')
    args = p.parse_args()
    sys.stdout.reconfigure(encoding='utf-8', errors='replace')
    os.makedirs(args.work, exist_ok=True)
    good = 0

    for f in args.files:
        try:
            line, ok = (check_board if f.endswith('.kicad_pcb') else check_schematic)(args, f, args.work)
        except Exception as e:
            line, ok = f'FAIL {os.path.basename(f)}: {type(e).__name__}: {e}', False

        good += ok
        print(line, flush=True)

    print(f'{good}/{len(args.files)} files agree')
    return good != len(args.files)


if __name__ == '__main__':
    sys.exit(main())
