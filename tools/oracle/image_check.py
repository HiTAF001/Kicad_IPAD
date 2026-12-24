#!/usr/bin/env python3
"""Pictures in schematics and drawing sheets, against KiCad and against the pixels they were made from.

  image_check.py --kpcli KPCLI --fixture samples/calc/png
      writes small PNG files of every colour type, bit depth, filter and interlacing with the CRC of the RGBA
      pixels they stand for (ctest png_read reads them). With Pillow each file is also read by Pillow.
  image_check.py --kpcli KPCLI --kicad-cli KICAD_CLI --work DIR FILE.kicad_sch ...
      place and size of every picture, compared with the <image> elements of KiCad's own SVG
  image_check.py --kpcli KPCLI --kicad-cli KICAD_CLI --work DIR --made
      the same for schematics and .kicad_wks files made here: scales, densities, file versions, both notations;
      with Pillow also for JPEG files (jpeg_check.py looks at their pixels)
"""
import argparse, base64, os, random, re, struct, subprocess, sys, zlib

ADAM7 = [(0, 0, 8, 8), (4, 0, 8, 8), (0, 4, 4, 8), (2, 0, 4, 4), (0, 2, 2, 4), (1, 0, 2, 2), (0, 1, 1, 2)]
SAMPLES = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}
DEPTHS = {0: (1, 2, 4, 8, 16), 2: (8, 16), 3: (1, 2, 4, 8), 4: (8, 16), 6: (8, 16)}


def chunk(kind, data):
    return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))


def paeth(a, b, c):
    p = a + b - c
    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    return a if pa <= pb and pa <= pc else b if pb <= pc else c


def pack_line(samples, depth):
    if depth == 16:
        return b''.join(struct.pack('>H', s) for s in samples)
    if depth == 8:
        return bytes(samples)
    bits = ''.join(format(s, '0%db' % depth) for s in samples)
    bits += '0' * (-len(bits) % 8)
    return bytes(int(bits[i:i + 8], 2) for i in range(0, len(bits), 8))


def filtered(line, above, kind, step):
    out = bytearray([kind])
    for i, v in enumerate(line):
        a = line[i - step] if i >= step else 0
        b = above[i] if above else 0
        c = above[i - step] if above and i >= step else 0
        out.append((v - (0, a, b, (a + b) // 2, paeth(a, b, c))[kind]) & 255)
    return bytes(out)


def png(width, height, kind, depth, interlaced, pixels, extra=b'', pieces=1, rng=random):
    """pixels: height lines of width tuples of samples"""
    step = max(1, SAMPLES[kind] * depth // 8)
    raw = b''
    for x0, y0, dx, dy in (ADAM7 if interlaced else [(0, 0, 1, 1)]):
        above = None
        for y in range(y0, height, dy):
            samples = [s for x in range(x0, width, dx) for s in pixels[y][x]]
            if samples:
                line = pack_line(samples, depth)
                raw += filtered(line, above, rng.randrange(5), step)
                above = line
    packed = zlib.compress(raw, 9)
    cut = [len(packed) * i // pieces for i in range(pieces + 1)]
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, depth, kind, 0, 0, interlaced))
            + extra + b''.join(chunk(b'IDAT', packed[a:b]) for a, b in zip(cut, cut[1:])) + chunk(b'IEND', b''))


def rgba(kind, depth, sample, palette, clear):
    top = lambda v: v >> 8 if depth == 16 else v * 255 // ((1 << depth) - 1)
    if kind == 3:
        return (*palette[sample[0]], clear[sample[0]] if clear and sample[0] < len(clear) else 255)
    alpha = top(sample[-1]) if kind in (4, 6) else 0 if clear and tuple(clear) == tuple(sample) else 255
    colour = sample[:3] if kind in (2, 6) else sample[:1] * 3
    return (*map(top, colour), alpha)


def fixture(folder):
    rng = random.Random(7)
    os.makedirs(folder, exist_ok=True)
    try:
        from PIL import Image
    except ImportError:
        Image = None
    lines, checked = [], 0
    for kind, depths in DEPTHS.items():
        for depth in depths:
            for interlaced in (0, 1):
                for cleared in ((0, 1) if kind in (0, 2, 3) else (0,)):
                    w, h = rng.randrange(1, 12), rng.randrange(1, 12)
                    top = (1 << depth) - 1
                    pixels = [[tuple(rng.choice((0, top, rng.randint(0, top))) for _ in range(SAMPLES[kind]))
                               for _ in range(w)] for _ in range(h)]
                    palette = [tuple(rng.randrange(256) for _ in range(3)) for _ in range(top + 1)] if kind == 3 else None
                    extra, clear = b'', None
                    if kind == 3:
                        extra += chunk(b'PLTE', bytes(v for c in palette for v in c))
                    if cleared:
                        clear = ([rng.randrange(256) for _ in range(rng.randint(1, top + 1))] if kind == 3
                                 else list(pixels[h // 2][w // 2]))
                        extra += chunk(b'tRNS', bytes(clear) if kind == 3 else struct.pack('>%dH' % len(clear), *clear))
                    name = 'c%d_d%d%s%s.png' % (kind, depth, '_i' if interlaced else '', '_t' if cleared else '')
                    data = png(w, h, kind, depth, interlaced, pixels, extra, rng.randint(1, 3), rng)
                    want = b''.join(bytes(rgba(kind, depth, s, palette, clear)) for line in pixels for s in line)
                    path = os.path.join(folder, name)
                    with open(path, 'wb') as f:
                        f.write(data)
                    lines.append('%s %d %d %08x' % (name, w, h, zlib.crc32(want)))
                    # Pillow keeps 16 bit grey and clear greys in modes of their own: not a judge of those
                    if Image and not (kind == 0 and (depth == 16 or cleared)) and not (kind == 2 and depth == 16 and cleared):
                        got = Image.open(path).convert('RGBA').tobytes()
                        if got != want:
                            sys.exit('%s: Pillow reads it differently' % name)
                        checked += 1
    with open(os.path.join(folder, 'list.txt'), 'w', newline='\n') as f:
        f.write('\n'.join(lines) + '\n')
    print(len(lines), 'files,', checked, 'read the same by Pillow')


def ours(kpcli, path):
    out = subprocess.run([kpcli, 'pictures', path], capture_output=True, text=True)
    if out.returncode:
        sys.exit(path + ': ' + out.stderr)
    return [(tuple(float(v) for v in line.split()[:4]), line.split(' ', 4)[4]) for line in out.stdout.splitlines()]


def theirs(kicad_cli, path, work, sheet=None):
    for f in os.listdir(work):
        if f.endswith('.svg'):
            os.remove(os.path.join(work, f))
    cmd = [kicad_cli, 'sch', 'export', 'svg', '-o', work] + (['--drawing-sheet', sheet] if sheet else ['--exclude-drawing-sheet'])
    subprocess.run(cmd + [path], capture_output=True, check=True)
    stem = os.path.splitext(os.path.basename(path))[0] + '.svg'
    text = open(os.path.join(work, stem), encoding='utf-8').read()
    found = []
    for tag in re.findall(r'<image\b[^>]*?(?=xlink:href|href)|<image\b.*?/>', text, re.S):
        whole = text[text.index(tag):]
        whole = whole[:whole.index('>')]
        v = {k: float(re.search(r'\b%s="([-\d.]+)' % k, whole).group(1)) for k in ('x', 'y', 'width', 'height')}
        found.append((v['x'] + v['width'] / 2, v['y'] + v['height'] / 2, v['width'], v['height']))
        text = text[text.index(tag) + len(tag):]
    return found


def compare(name, mine, kicad):
    left, worst = list(kicad), 0.0
    for box, info in mine:
        if not left:
            break
        near = min(left, key=lambda k: max(abs(a - b) for a, b in zip(box, k)))
        off = max(abs(a - b) for a, b in zip(box, near))
        if off > 0.01:
            print('   ', name, 'Netloom', box, 'KiCad', tuple(round(v, 4) for v in near), info)
        worst = max(worst, off)
        left.remove(near)
    ok = len(mine) == len(kicad) and worst <= 0.01 and not any('UNREADABLE' in i for _, i in mine)
    print('%-5s %s: %d pictures, KiCad %d, farthest apart %.4f mm' % ('same' if ok else 'DIFF', name, len(mine), len(kicad), worst))
    return ok


def jpeg(width, height, unit, density):
    """A JPEG file with that density in its JFIF header; unit None = without the header."""
    import io
    from PIL import Image
    b = io.BytesIO()
    Image.new('RGB', (width, height), (200, 30, 30)).save(b, 'JPEG')
    data = bytearray(b.getvalue())
    if unit is None:
        return bytes(data[:2] + data[4 + struct.unpack('>H', data[4:6])[0]:])
    at = data.index(b'JFIF\0')
    data[at + 7:at + 12] = struct.pack('>BHH', unit, density, density)
    return bytes(data)


def made(args):
    """One picture in a drawing sheet or in a schematic, saved by several versions of KiCad."""
    rng = random.Random(3)
    good, count = 0, 0
    empty = os.path.join(args.work, 'empty.kicad_sch')
    schematic = ('(kicad_sch (version %d) (generator "eeschema") (uuid "11111111-1111-4111-8111-111111111111") (paper "A4")\n'
                 ' (lib_symbols)\n%s (sheet_instances (path "/" (page "1"))))\n')
    with open(empty, 'w') as f:
        f.write(schematic % (20250114, ''))
    kinds = [('wks', v) for v in (20220228, 20230606, 20230607, 20231118)] + [('sch', v) for v in (20211123, 20230121, 20230221, 20250114)]
    densities = [None, 2835, 3780, 23622]
    try:
        import PIL
        densities += [(None, 0), (0, 1), (0, 72), (1, 96), (2, 38), (2, 118)]
    except ImportError:
        print('no Pillow: PNG only')
    for kind, version in kinds:
        for density in densities:
            w, h, scale = rng.randint(20, 90), rng.randint(20, 90), rng.choice((1, 0.37, 2.5))
            if isinstance(density, tuple):
                data = jpeg(w, h, *density)
            else:
                pixels = [[(rng.randrange(256),) * 3 for _ in range(w)] for _ in range(h)]
                extra = chunk(b'pHYs', struct.pack('>IIB', density, density, 1)) if density else b''
                data = png(w, h, 2, 8, 0, pixels, extra, rng=rng)
            text = base64.b64encode(data).decode()
            body = '(data ' + ' '.join('"%s"' % text[i:i + 76] for i in range(0, len(text), 76)) + ')'
            path = os.path.join(args.work, 'made.kicad_' + kind)
            if kind == 'sch':
                content = schematic % (version, ' (image (at 100 80) (scale %g) (uuid "22222222-2222-4222-8222-222222222222")\n  %s)\n'
                                       % (scale, body.replace('"', '') if version < 20240000 else body))
            else:
                if version < 20230607:
                    rows = [data[i:i + 32] for i in range(0, len(data), 32)]
                    body = '(pngdata ' + ' '.join('(data "%s")' % ''.join('%02X ' % b for b in r) for r in rows) + ')'
                content = ('(kicad_wks (version %d) (generator pl_editor)\n (setup (textsize 1.5 1.5)(linewidth 0.15)'
                           '(textlinewidth 0.15)(left_margin 10)(right_margin 10)(top_margin 10)(bottom_margin 10))\n'
                           ' (bitmap (name "") (pos 60 40 ltcorner) (scale %g)\n  %s))\n' % (version, scale, body))
            with open(path, 'w') as f:
                f.write(content)
            kicad = theirs(args.kicad_cli, path, args.work) if kind == 'sch' else theirs(args.kicad_cli, empty, args.work, path)
            good += compare('%s version %d density %s scale %g' % (kind, version, density, scale), ours(args.kpcli, path), kicad)
            count += 1
    return good, count


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--kpcli', required=True)
    p.add_argument('--kicad-cli')
    p.add_argument('--work')
    p.add_argument('--fixture')
    p.add_argument('--made', action='store_true')
    p.add_argument('files', nargs='*')
    args = p.parse_args()
    if args.fixture:
        fixture(args.fixture)
        return subprocess.run([args.kpcli, 'pngcheck', os.path.join(args.fixture, 'list.txt')]).returncode
    os.makedirs(args.work, exist_ok=True)
    if args.made:
        good, count = made(args)
    else:
        good = sum(compare(os.path.basename(f), ours(args.kpcli, f), theirs(args.kicad_cli, f, args.work)) for f in args.files)
        count = len(args.files)
    print('%d of %d the same' % (good, count))
    return good != count


if __name__ == '__main__':
    sys.exit(main())
