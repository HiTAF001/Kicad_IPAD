#!/usr/bin/env python3
"""JPEG pictures, against the pixels libjpeg-turbo reads from them (needs Pillow and numpy).

  jpeg_check.py --kpcli KPCLI --work DIR [--count N]
      N random pictures of every size, sampling, quality, sequential and progressive, with and without restart
      markers, grey, colour and CMYK; kpcli jpegcheck compares them with Pillow's pixels
  jpeg_check.py --kpcli KPCLI --work DIR FILE.jpg ...
      the same for files that are there
  jpeg_check.py --kpcli KPCLI --fixture samples/calc/jpeg
      writes the small files of ctest jpeg_read
"""
import argparse, io, os, random, subprocess, sys
import numpy as np
from PIL import Image

SAMPLINGS = ('4:4:4', '4:2:2', '4:2:0')


def scene(rng, width, height):
    """Slopes, sharp edges and some noise."""
    y, x = np.mgrid[0:height, 0:width].astype(float)
    out = np.zeros((height, width, 3))
    for c in range(3):
        out[..., c] = 128 + 110 * np.sin(x / rng.uniform(2, 30) + y / rng.uniform(2, 30) + rng.uniform(0, 6))
    for _ in range(3):
        x0, y0 = rng.randrange(width), rng.randrange(height)
        out[y0:y0 + rng.randint(1, 20), x0:x0 + rng.randint(1, 20)] = [rng.randrange(256) for _ in range(3)]
    out += np.random.default_rng(rng.randrange(1 << 30)).normal(0, rng.choice((0, 0, 4, 20)), out.shape)
    return Image.fromarray(np.clip(out, 0, 255).astype(np.uint8))


def write(folder, name, data):
    """The file and Pillow's reading of it as PNG."""
    with open(os.path.join(folder, name + '.jpg'), 'wb') as f:
        f.write(data)
    im = Image.open(io.BytesIO(data))
    if im.mode == 'CMYK':
        # as wxWidgets and most programs do it, without a colour profile; Pillow has undone Adobe's inversion
        v = 255 - np.asarray(im).astype(int)
        im = Image.fromarray(((v[..., :3] * v[..., 3:] + 127) // 255).astype(np.uint8))
    im.convert('RGB').save(os.path.join(folder, name + '.png'))


def made(folder, count, sizes, seed):
    rng = random.Random(seed)
    lines = []  # the last two numbers: how far one sample and all of them on average may be off
    for i in range(count):
        kind = ('RGB', 'RGB', 'RGB', 'L', 'CMYK')[i % 5]
        width, height = rng.randint(*sizes), rng.randint(*sizes)
        options = {'quality': rng.choice((5, 30, 75, 90, 100)), 'progressive': i // 5 % 2 == 1, 'optimize': rng.random() < 0.5}
        if kind == 'RGB':
            options['subsampling'] = SAMPLINGS[i % 5]
        if rng.random() < 0.4:
            options['restart_marker_blocks'] = rng.randint(1, 9)
        if rng.random() < 0.5:
            options['dpi'] = (96, 96)
        b = io.BytesIO()
        scene(rng, width, height).convert(kind).save(b, 'JPEG', **options)
        name = '%s%d%s' % (kind.lower(), i, 'p' if options['progressive'] else '')
        write(folder, name, b.getvalue())
        lines.append('%s.jpg %s.png %s' % (name, name, '0 0'))
    return lines


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--kpcli', required=True)
    p.add_argument('--work')
    p.add_argument('--fixture')
    p.add_argument('--count', type=int, default=400)
    p.add_argument('files', nargs='*')
    args = p.parse_args()
    folder = args.fixture or args.work
    os.makedirs(folder, exist_ok=True)
    if args.fixture:
        lines = made(folder, 20, (1, 40), 5)
    elif args.files:
        lines = []
        for i, path in enumerate(args.files):
            with open(path, 'rb') as f:
                write(folder, 'file%d' % i, f.read())
            lines.append('file%d.jpg file%d.png 0 0' % (i, i))
    else:
        lines = made(folder, args.count, (1, 200), 11)
    listing = os.path.join(folder, 'list.txt')
    with open(listing, 'w', newline='\n') as f:
        f.write('\n'.join(lines) + '\n')
    return subprocess.run([args.kpcli, 'jpegcheck', listing] + ([] if args.fixture else ['nodamage'])).returncode


if __name__ == '__main__':
    sys.exit(main())
