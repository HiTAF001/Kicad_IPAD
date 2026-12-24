#!/usr/bin/env python3
"""Damaged files through the core (tools/fuzz.cpp), many at a time.

    python tools/fuzz.py <kpfuzz> <out folder> [--minutes 1] [--jobs 4] [--first 0] [--kind board ...]
                         [--files board=path ...]

Every finding is a line "kind seed file: what", with the place in the core when it is known, and the
damaged file in the out folder. The same place counts once. Exit code 1 when something was found."""
import argparse, collections, concurrent.futures, itertools, os, re, subprocess, sys, tempfile, threading, time

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
S = os.path.join(ROOT, 'samples')
FILES = {
    'board': ['ecc83-pp.kicad_pcb', 'calc/shove/cascade.kicad_pcb', 'calc/shove/pad_in_way.kicad_pcb', 'calc/dru/syn.kicad_pcb',
              'calc/dp/pairs.kicad_pcb', 'calc/parse/teardrop_paren.kicad_pcb', 'calc/step/own_models.kicad_pcb',
              'calc/stackup/sublayers.kicad_pcb', 'calc/zones/pour.kicad_pcb'],
    'sch': ['erc/hierarchy.kicad_sch', 'erc/hierarchy_sub.kicad_sch'],
    'sch2': ['calc/bom/bom.kicad_sch', 'calc/bom/bom_sub.kicad_sch'],
    'sch3': ['erc/references.kicad_sch'],
    'sch4': ['erc/power.kicad_sch'],
    'sch5': ['erc/labels.kicad_sch'],
    'sch6': ['pic_programmer.kicad_sch', 'pic_sockets.kicad_sch'],
    'rules': ['calc/dru/syn.kicad_pcb', 'calc/dru/syn.kicad_dru', 'calc/dru/syn.kicad_pro', 'rules_test.kicad_pro'],
    'rules2': ['calc/dp/pairs.kicad_pcb', 'calc/dp/pairs.kicad_dru', 'calc/dp/pairs.kicad_pro'],
    'lib': ['calc/parts/Test_Amp.kicad_sym', 'calc/sym/Parts.kicad_sym', 'calc/parts/Test_DIP.kicad_mod', 'netloom_test.kicad_mod',
            'libgen/dip8.json', 'libgen/qfn16.json', 'libgen/74hc595.json', 'libgen/sot223.json'],
    'eagle': ['eagle/qwiic_button.brd', 'eagle/qwiic_button.sch'],
    'fab': [], 'project': [], 'sheet': [],
}


def more_files(kpfuzz, folder):
    """Fabrication files, a project in one file, a drawing sheet and a library table: made here."""
    cli = os.path.join(os.path.dirname(kpfuzz), 'kpcli' + ('.exe' if os.name == 'nt' else ''))
    fab = os.path.join(folder, 'fab')
    os.makedirs(fab, exist_ok=True)
    subprocess.run([cli, 'fab', os.path.join(S, 'calc/dru/syn.kicad_pcb'), fab], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    made = [os.path.join(fab, n) for n in sorted(os.listdir(fab))]
    FILES['fab'] = [n for n in made if n.endswith(('.gbr', '.drl', '.zip', '.gtl', '.gko'))][:12]

    import zipfile
    project = os.path.join(folder, 'one.netloom')

    with zipfile.ZipFile(project, 'w', zipfile.ZIP_DEFLATED) as z:
        z.writestr('one.kicad_pro', '{}')
        z.write(os.path.join(S, 'calc/shove/cascade.kicad_pcb'), 'one.kicad_pcb')
        z.write(os.path.join(S, 'erc/labels.kicad_sch'), 'one.kicad_sch')

    FILES['project'] = [project]
    sheet = os.path.join(folder, 'frame.kicad_wks')

    with open(sheet, 'w', newline='\n') as f:
        f.write('''(kicad_wks (version 20220228) (generator "pl_editor")
  (setup (textsize 1.5 1.5) (linewidth 0.15) (textlinewidth 0.15) (left_margin 10) (right_margin 10) (top_margin 10) (bottom_margin 10))
  (rect (name "") (start 0 0 ltcorner) (end 0 0) (repeat 2) (incrx 2) (incry 2))
  (line (name "") (start 50 2 ltcorner) (end 50 0 ltcorner) (repeat 30) (incrx 50))
  (tbtext "1" (name "") (pos 25 1 ltcorner) (font (size 1.3 1.3)) (repeat 100) (incrx 50))
  (tbtext "Title: ${TITLE}" (name "") (pos 109 10.7) (font (size 2 2) bold italic) (maxlen 80) (maxheight 5))
  (polygon (name "") (pos 20 20) (linewidth 0.2) (pts (xy 0 0) (xy 5 0) (xy 5 5)))
  (tbtext "Id: ${#}/${##}" (name "") (pos 24 4.1) (font (face "x") (size 1.5 1.5)) (justify right)))
''')

    FILES['sheet'] = [sheet]
    table = os.path.join(folder, 'fp-lib-table')

    with open(table, 'w', newline='\n') as f:
        f.write('(fp_lib_table\n  (version 7)\n  (lib (name "A")(type "KiCad")(uri "${KIPRJMOD}/a.pretty")(options "")(descr "x"))\n'
                '  (lib (name "B")(type "KiCad")(uri "/b.pretty")(options "")(descr ""))\n)\n')

    FILES['lib'].append(table)


def main():
    p = argparse.ArgumentParser()
    p.add_argument('kpfuzz')
    p.add_argument('out')
    p.add_argument('--minutes', type=float, default=1)
    p.add_argument('--jobs', type=int, default=4)
    p.add_argument('--first', type=int, default=0)
    p.add_argument('--chunk', type=int, default=40)
    p.add_argument('--limit', type=float, default=20)
    p.add_argument('--kind', nargs='*')
    p.add_argument('--files', nargs='*', default=[], help='kind=path, added to the files of that kind')
    a = p.parse_args()
    kpfuzz, a.out = os.path.abspath(a.kpfuzz), os.path.abspath(a.out)
    os.makedirs(a.out, exist_ok=True)
    more_files(kpfuzz, a.out)

    for extra in a.files:
        kind, path = extra.split('=', 1)
        FILES.setdefault(kind, []).append(path)

    kinds = [k for k in FILES if FILES[k] and (not a.kind or k in a.kind or k.rstrip('0123456789') in a.kind)]
    end = time.time() + a.minutes * 60
    lock = threading.Lock()
    following = {k: a.first for k in kinds}
    run, loaded = collections.Counter(), collections.Counter()
    found = collections.OrderedDict()

    def command(kind, *rest):
        paths = [f if os.path.isabs(f) else os.path.join(S, f) for f in FILES[kind]]
        return [kpfuzz, '--limit', str(a.limit), kind.rstrip('0123456789'), *map(str, rest), *paths]

    def note(kind, seed, name, what, place):
        """The first place of our own code tells one fault from another."""
        with lock:
            key = (kind.rstrip('0123456789'), what.split(':')[0], place.split('  <')[0])
            entry = found.setdefault(key, [0, kind, seed, name, what, place])
            entry[0] += 1

            if entry[0] == 1:
                print(f'{kind} {seed} {name}: {what}  {place}', flush=True)
                out = os.path.join(a.out, f'{kind}-{seed}-{name}')
                subprocess.run(command(kind, seed, 'dump', out), stdout=subprocess.DEVNULL)

    def place_of(lines):
        frames = [m.groups() for m in (re.match(r'\s+(?:at|#\d+ 0x\w+ in) (.+?)\s+(\S+?):(\d+)', l) for l in lines) if m]
        own = [f'{f[0].split("(")[0]} {os.path.basename(f[1])}:{f[2]}' for f in frames
               if re.search(r'\.(cpp|h)$', f[1]) and not f[0].startswith('std::') and 'fuzz.cpp' not in f[1]]
        return '  <  '.join(own[:3])

    def work():
        while time.time() < end:
            with lock:
                kind = min(kinds, key=lambda k: following[k])
                first = following[kind]
                following[kind] += a.chunk

            at, last = first, first + a.chunk

            while at < last and time.time() < end:
                r = subprocess.run(command(kind, at, last - at), stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
                lines = r.stdout.decode('utf-8', 'replace').splitlines()
                seeds = [l.split(' ', 2) for l in lines if l.startswith('seed ')]
                last_seed = int(seeds[-1][1]) if seeds else at

                for i, l in enumerate(lines):
                    m = re.match(r'(MESH|CHANGED|BROKEN|NOTREAD|UNDO|REDO|MEMORY|LEAK) (\d+) (\S+) ?(.*)', l)

                    if m:
                        frames = list(itertools.takewhile(lambda x: x.startswith('  at '), lines[i + 1:]))
                        note(kind, int(m[2]), m[3], m[1] + (': ' + m[4] if m[4] else ''), place_of(frames) or (m[4] if m[1] == 'BROKEN' else ''))

                with lock:
                    run[kind] += len(seeds)

                    for l in lines:
                        if l.startswith('done '):
                            loaded[kind] += int(l.split()[3])

                if r.returncode == 0:
                    break

                rest = lines[max(i for i, l in enumerate(lines) if l.startswith('seed ')) + 1:] if seeds else lines
                crash = next((l for l in rest if re.match(r'CRASH|SLOW|.*(ERROR: AddressSanitizer|runtime error)', l)), f'exit code {r.returncode}')
                note(kind, last_seed, seeds[-1][2] if seeds else '?', crash[:120], place_of(rest))
                at = last_seed + 1

    with concurrent.futures.ThreadPoolExecutor(a.jobs) as pool:
        for f in [pool.submit(work) for _ in range(a.jobs)]:
            f.result()

    print()

    for k in kinds:
        print(f'{k:8} {run[k]:6} damaged files')

    print(f'\n{sum(run.values())} damaged files, {len(found)} different findings')

    for count, kind, seed, name, what, place in sorted(found.values(), key=lambda e: -e[0]):
        print(f'{count:5} x  {kind} {seed} {name}: {what}  {place}')

    return 1 if found else 0


sys.exit(main())
