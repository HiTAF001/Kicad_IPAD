#!/usr/bin/env python3
"""Compare Netloom's schematic ERC (`kpcli erc`) with KiCad 10's (`kicad-cli sch erc`).

KiCad's demo projects pass ERC, so each project is also broken on purpose: copies with one
change each (a wire, junction, no-connect flag or label removed, a label renamed by case or
moved off its wire, a reference doubled or made "R?"). For every copy both ERCs run and their
violations are compared one by one: same sheet path, same type, same item positions (0.01 mm).
Positions within 0.02 mm count as equal (KiCad rounds to 0.01 mm). Only the types Netloom checks are compared (--types; default: those in kpcli's "checks" list),
less duplicate_reference and unannotated: kicad-cli 10 does not report those two (its ERC skips
the annotation check the ERC dialog runs first), so they are tested by ctest fixtures instead.

    python tools/oracle/sch_erc_check.py --kpcli build/kpcli DEMO_DIR [DEMO_DIR ...]
        [--per-kind 3] [--seed 1] [--keep] [--verbose]

KiCad writes ERC positions in units of 100 mm (KiCad 10.0.4, "coordinate_units": "mm");
kpcli writes millimetres. Exit code 1 if any copy differs.
"""

import argparse
import collections
import glob
import json
import os
import random
import re
import shutil
import subprocess
import sys
import tempfile

KICAD_CLI = os.environ.get( 'KICAD_CLI', r'C:\Program Files\KiCad\10.0\bin\kicad-cli.exe' )
NOT_IN_KICAD_CLI = { 'duplicate_reference', 'unannotated' }


def run( cmd ):
    """Run a command; its output (stdout + stderr) and return code."""
    p = subprocess.run( cmd, capture_output=True, text=True, encoding='utf-8', errors='replace' )
    return p.returncode, p.stdout + p.stderr


def root_of( folder ):
    """The root schematic: the one named like the .kicad_pro."""
    pro = glob.glob( os.path.join( folder, '*.kicad_pro' ) )

    if not pro:
        return None

    root = os.path.splitext( pro[0] )[0] + '.kicad_sch'
    return root if os.path.exists( root ) else None


def top_items( text ):
    """(start, end, kind) of every item directly inside (kicad_sch ...), strings respected."""
    items = []
    depth = 0
    i = 0
    n = len( text )
    start = -1

    while i < n:
        c = text[i]

        if c == '"':
            i += 1

            while i < n and text[i] != '"':
                i += 2 if text[i] == '\\' else 1

        elif c == '(':
            depth += 1

            if depth == 2:
                start = i

        elif c == ')':
            if depth == 2:
                kind = re.match( r'\(([A-Za-z_]+)', text[start:start + 40] )
                items.append( ( start, i + 1, kind.group( 1 ) if kind else '' ) )

            depth -= 1

        i += 1

    return items


def remove_item( text, item ):
    """Text without one top-level item (and the blank line it leaves)."""
    s, e, _ = item

    while s > 0 and text[s - 1] in ' \t':
        s -= 1

    if s > 0 and text[s - 1] == '\n':
        s -= 1

    return text[:s] + text[e:]


def mutants( folder, per_kind, rng ):
    """(description, file name, new text) for single changes to the project's schematics."""
    out = []
    files = sorted( glob.glob( os.path.join( folder, '*.kicad_sch' ) ) )

    for path in files:
        name = os.path.basename( path )

        with open( path, encoding='utf-8' ) as f:
            text = f.read()

        items = top_items( text )
        by_kind = collections.defaultdict( list )

        for it in items:
            by_kind[it[2]].append( it )

        for kind in ( 'wire', 'junction', 'no_connect', 'label', 'global_label', 'hierarchical_label' ):
            for it in rng.sample( by_kind[kind], min( per_kind, len( by_kind[kind] ) ) ):
                out.append( ( f'{name}: remove {kind} at {it[0]}', name, remove_item( text, it ) ) )

        # a local label renamed by case: similar_labels with its twin elsewhere, or a new net
        for it in rng.sample( by_kind['label'], min( per_kind, len( by_kind['label'] ) ) ):
            body = text[it[0]:it[1]]
            m = re.match( r'\(label "([^"]*)"', body )

            if not m or m.group( 1 ).swapcase() == m.group( 1 ):
                continue

            new = body.replace( f'(label "{m.group( 1 )}"', f'(label "{m.group( 1 ).swapcase()}"', 1 )
            out.append( ( f'{name}: label {m.group( 1 )} -> {m.group( 1 ).swapcase()}', name,
                          text[:it[0]] + new + text[it[1]:] ) )

        # a label moved half a grid step off its wire
        for it in rng.sample( by_kind['label'], min( per_kind, len( by_kind['label'] ) ) ):
            body = text[it[0]:it[1]]
            m = re.search( r'\(at ([-\d.]+) ([-\d.]+)', body )

            if not m:
                continue

            moved = f'(at {float( m.group( 1 ) ) + 0.635:g} {float( m.group( 2 ) ) + 0.635:g}'
            out.append( ( f'{name}: move label at {it[0]}', name,
                          text[:it[0]] + body[:m.start()] + moved + body[m.end():] + text[it[1]:] ) )

        # references: one doubled, one made "R?"
        symbols = [ it for it in by_kind['symbol'] ]
        refs = []

        for it in symbols:
            m = re.search( r'\(property "Reference" "([A-Za-z]+)(\d+)"', text[it[0]:it[1]] )

            if m:
                refs.append( ( it, m.group( 1 ), m.group( 2 ) ) )

        by_prefix = collections.defaultdict( list )

        for r in refs:
            by_prefix[r[1]].append( r )

        pairs = [ v for v in by_prefix.values() if len( v ) > 1 ]

        for group in rng.sample( pairs, min( per_kind, len( pairs ) ) ):
            ( a, prefix, num_a ), ( b, _, num_b ) = rng.sample( group, 2 )
            body = text[b[0]:b[1]].replace( f'"{prefix}{num_b}"', f'"{prefix}{num_a}"' )
            out.append( ( f'{name}: {prefix}{num_b} -> {prefix}{num_a}', name, text[:b[0]] + body + text[b[1]:] ) )

        for it, prefix, num in rng.sample( refs, min( per_kind, len( refs ) ) ):
            body = text[it[0]:it[1]].replace( f'"{prefix}{num}"', f'"{prefix}?"' )
            out.append( ( f'{name}: {prefix}{num} -> {prefix}?', name, text[:it[0]] + body + text[it[1]:] ) )

    return out


def key_of( sheet_path, v, scale ):
    """Comparable key of one violation: sheet, type and the sorted item positions."""
    pts = tuple( sorted( ( round( i['pos']['x'] * scale, 2 ), round( i['pos']['y'] * scale, 2 ) )
                         for i in v.get( 'items', [] ) ) )
    return ( sheet_path, v['type'], pts )


def violations( data, scale, types ):
    """Multiset of violation keys of the compared types."""
    c = collections.Counter()

    for s in data.get( 'sheets', [] ):
        for v in s.get( 'violations', [] ):
            if types is None or v['type'] in types:
                c[key_of( s.get( 'path', '/' ), v, scale )] += 1

    return c


def kicad_erc( root, out ):
    run( [KICAD_CLI, 'sch', 'erc', '--format', 'json', '--severity-all', '-o', out, root] )

    with open( out, encoding='utf-8' ) as f:
        return json.load( f )


def netloom_erc( kpcli, root, out ):
    rc, log = run( [kpcli, 'erc', root, '--json', out] )

    if not os.path.exists( out ):
        raise RuntimeError( f'kpcli erc wrote nothing ({rc}): {log[-400:]}' )

    with open( out, encoding='utf-8' ) as f:
        return json.load( f )


def compare( kpcli, root, tag, work, types ):
    """Missing / extra violation keys of one schematic copy."""
    k = kicad_erc( root, os.path.join( work, tag + '.kicad.json' ) )
    n = netloom_erc( kpcli, root, os.path.join( work, tag + '.netloom.json' ) )
    use = types if types is not None else set( n.get( 'checks', [] ) ) - NOT_IN_KICAD_CLI
    kv = violations( k, 100.0, use )
    nv = violations( n, 1.0, use )
    missing, extra = kv - nv, nv - kv
    pair_rounding( missing, extra )
    return missing, extra, kv


def pair_rounding( missing, extra, tol=0.02 ):
    """Drop missing / extra pairs that differ only by rounding: KiCad writes 0.01 mm steps, so
    109.855 can be 109.85 on one side and 109.86 on the other."""
    for m in list( missing ):
        for e in list( extra ):
            if missing[m] <= 0:
                break

            if extra[e] <= 0 or m[:2] != e[:2] or len( m[2] ) != len( e[2] ):
                continue

            if all( abs( a[0] - b[0] ) <= tol and abs( a[1] - b[1] ) <= tol for a, b in zip( m[2], e[2] ) ):
                n = min( missing[m], extra[e] )
                missing[m] -= n
                extra[e] -= n

    for c in ( missing, extra ):
        for key in [ k for k, v in c.items() if v <= 0 ]:
            del c[key]


def main():
    ap = argparse.ArgumentParser( description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter )
    ap.add_argument( '--kpcli', required=True )
    ap.add_argument( '--per-kind', type=int, default=3, help='changes of each kind per file' )
    ap.add_argument( '--seed', type=int, default=1 )
    ap.add_argument( '--types', help='comma-separated violation types (default: kpcli\'s "checks")' )
    ap.add_argument( '--keep', action='store_true', help='keep the work folder' )
    ap.add_argument( '--verbose', action='store_true' )
    ap.add_argument( '--relative', action='store_true',
                     help='for changed copies, report only differences the unchanged project does not have' )
    ap.add_argument( '--dump', help='write every difference (all items) to this JSON-lines file' )
    ap.add_argument( 'projects', nargs='+' )
    args = ap.parse_args()
    types = set( args.types.split( ',' ) ) if args.types else None
    kpcli = os.path.abspath( args.kpcli )
    work = tempfile.mkdtemp( prefix='erc_' )
    dump = open( args.dump, 'w', encoding='utf-8' ) if args.dump else None
    rng = random.Random( args.seed )
    copies = 0
    bad = 0
    per_type = collections.Counter()
    missing_by_type = collections.Counter()
    extra_by_type = collections.Counter()

    for project in args.projects:
        root = root_of( project )

        if not root:
            print( f'SKIP {project}: no root schematic' )
            continue

        base = os.path.basename( os.path.normpath( project ) )
        cases = [ ( 'original', None, None ) ] + mutants( project, args.per_kind, rng )
        base_missing = collections.Counter()
        base_extra = collections.Counter()

        for i, ( desc, name, text ) in enumerate( cases ):
            folder = os.path.join( work, f'{base}_{i}' )
            shutil.copytree( project, folder )

            if name:
                with open( os.path.join( folder, name ), 'w', encoding='utf-8', newline='' ) as f:
                    f.write( text )

            try:
                missing, extra, kv = compare( kpcli, os.path.join( folder, os.path.basename( root ) ),
                                              f'{base}_{i}', work, types )
            except RuntimeError as e:
                print( f'FAIL {base} [{desc}]: {e}' )
                bad += 1
                continue

            copies += 1

            if not name:
                base_missing, base_extra = collections.Counter( missing ), collections.Counter( extra )

            elif args.relative:
                missing = collections.Counter( missing ) - base_missing
                extra = collections.Counter( extra ) - base_extra

            if dump and ( missing or extra ):
                for kind, c in ( ( 'missing', missing ), ( 'extra', extra ) ):
                    for key, cnt in c.items():
                        dump.write( json.dumps( { 'project': base, 'case': desc, 'kind': kind,
                                                  'sheet': key[0], 'type': key[1],
                                                  'items': key[2], 'count': cnt } ) + '\n' )

            for key, cnt in kv.items():
                per_type[key[1]] += cnt

            for key, cnt in missing.items():
                missing_by_type[key[1]] += cnt

            for key, cnt in extra.items():
                extra_by_type[key[1]] += cnt

            if missing or extra:
                bad += 1
                print( f'DIFF {base} [{desc}]: {sum( missing.values() )} missing, {sum( extra.values() )} extra' )

                for key in list( missing )[:6]:
                    print( f'     missing {key}' )

                for key in list( extra )[:6]:
                    print( f'     extra   {key}' )

            elif args.verbose:
                print( f'ok   {base} [{desc}]: {sum( kv.values() )} violations' )

            if not args.keep:
                shutil.rmtree( folder, ignore_errors=True )

    print( f'{copies} copies, {bad} differ; KiCad violations by type: {dict( per_type )}' )

    if missing_by_type or extra_by_type:
        print( f'missing by type: {dict( missing_by_type )}; extra by type: {dict( extra_by_type )}' )

    print( f'work folder {work}' )

    if not args.keep:
        shutil.rmtree( work, ignore_errors=True )

    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit( main() )
