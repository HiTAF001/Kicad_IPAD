#!/usr/bin/env python3
"""Check kpcli's schematic annotation against KiCad 10 (ERC and netlist).

For every KiCad project folder given (a .kicad_pro next to its root .kicad_sch):
  keep   every annotated reference becomes PREFIX? ("R12" -> "R?"), then
         `kpcli schedit ROOT OUT --all annotate x` numbers them again;
  reset  `kpcli schedit ROOT OUT --all annotate y reset` on the untouched project.
KiCad 10 then checks each result:
  - ERC: no duplicate_reference / unannotated violations, and no violation type more often than
    in the original project;
  - XML netlist: the same nets as the original. A pin of one unit is identified by its sheet path,
    the uuid of the placed unit and the pin number (annotation never changes units); pins that
    all units share (power pins) are counted per net by part and pin number.

Usage: python sch_annotate_check.py --kpcli build/kpcli DIR [DIR ...]
       (KiCad's demos: C:/Program Files/KiCad/10.0/share/kicad/demos/*)
"""

import argparse
import collections
import glob
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET

KICAD_CLI = os.environ.get( 'KICAD_CLI', r'C:\Program Files\KiCad\10.0\bin\kicad-cli.exe' )
REF_RE = re.compile( r'(\((?:property "Reference"|reference) ")(#?[A-Za-z_]+)(\d+)(")' )


def tokens( text ):
    """S-expression tokens: '(', ')', strings and atoms."""
    return re.findall( r'\(|\)|"(?:\\.|[^"\\])*"|[^\s()"]+', text )


def parse( text ):
    """A KiCad file as nested lists; strings keep their quotes stripped."""
    stack = [[]]

    for t in tokens( text ):
        if t == '(':
            stack.append( [] )
        elif t == ')':
            done = stack.pop()
            stack[-1].append( done )
        else:
            stack[-1].append( t[1:-1] if t.startswith( '"' ) else t )

    return stack[0][0]


def unit_of_uuid( folder ):
    """uuid of every placed symbol -> its unit, over all schematic files of the project."""
    units = {}

    for path in glob.glob( os.path.join( folder, '**', '*.kicad_sch' ), recursive=True ):
        with open( path, encoding='utf-8' ) as f:
            root = parse( f.read() )

        for item in root[1:]:
            if not isinstance( item, list ) or item[0] != 'symbol':
                continue

            unit = next( ( int( c[1] ) for c in item if isinstance( c, list ) and c[0] == 'unit' ), 1 )
            uuid = next( ( c[1] for c in item if isinstance( c, list ) and c[0] == 'uuid' ), None )

            if uuid:
                units[uuid] = unit

    return units


def run( cmd ):
    """Run a command; its output (stdout + stderr) and return code."""
    p = subprocess.run( cmd, capture_output=True, text=True, encoding='utf-8', errors='replace' )
    return p.returncode, p.stdout + p.stderr


def erc( root, out ):
    """KiCad's ERC violation counts by type."""
    run( [KICAD_CLI, 'sch', 'erc', '--format', 'json', '--severity-all', '-o', out, root] )

    with open( out, encoding='utf-8' ) as f:
        data = json.load( f )

    return collections.Counter( v['type'] for s in data['sheets'] for v in s['violations'] )


def nets( root, out, folder ):
    """KiCad's nets as a multiset of (unit pin keys, shared pin keys), independent of references."""
    run( [KICAD_CLI, 'sch', 'export', 'netlist', '--format', 'kicadxml', '-o', out, root] )
    units = unit_of_uuid( folder )
    tree = ET.parse( out ).getroot()
    comps = {}

    for comp in tree.iter( 'comp' ):
        path = comp.find( 'sheetpath' ).get( 'tstamps' )
        stamps = ( comp.findtext( 'tstamps' ) or '' ).split()
        pins_of_unit = [[p.get( 'num' ) for p in u.iter( 'pin' )] for u in comp.iter( 'unit' )]
        src = comp.find( 'libsource' )
        part = ( src.get( 'lib' ), src.get( 'part' ) ) if src is not None else ( '', '' )
        comps[comp.get( 'ref' )] = ( path, stamps, pins_of_unit, part )

    result = collections.Counter()

    for net in tree.iter( 'net' ):
        own, shared = [], []

        for node in net.iter( 'node' ):
            path, stamps, pins_of_unit, part = comps[node.get( 'ref' )]
            pin = node.get( 'pin' )
            holders = [i + 1 for i, pins in enumerate( pins_of_unit ) if pin in pins]
            unit = holders[0] if len( holders ) == 1 and len( pins_of_unit ) > 1 else None
            stamp = next( ( s for s in stamps if units.get( s ) == unit ), None ) if unit else None

            if len( pins_of_unit ) <= 1 and len( stamps ) == 1:
                stamp = stamps[0]

            if stamp:
                own.append( ( path, stamp, pin ) )
            else:
                shared.append( ( part, pin ) )

        result[( frozenset( own ), tuple( sorted( shared ) ) )] += 1

    return result


def strip( folder ):
    """Every annotated reference becomes PREFIX?; the number of references changed."""
    count = 0

    for path in glob.glob( os.path.join( folder, '**', '*.kicad_sch' ), recursive=True ):
        with open( path, encoding='utf-8', newline='' ) as f:
            text = f.read()

        start = text.find( '(lib_symbols' )
        end = text.find( '\n\t(', text.find( '\n\t)', start ) ) if start >= 0 else 0
        body, n = REF_RE.subn( lambda m: m.group( 1 ) + m.group( 2 ) + '?' + m.group( 4 ), text[end:] )
        count += n

        with open( path, 'w', encoding='utf-8', newline='' ) as f:
            f.write( text[:end] + body )

    return count


def root_of( folder ):
    """The root schematic: the one named like the .kicad_pro."""
    pro = glob.glob( os.path.join( folder, '*.kicad_pro' ) )

    if not pro:
        return None

    root = os.path.splitext( pro[0] )[0] + '.kicad_sch'
    return root if os.path.exists( root ) else None


def check( kpcli, project, work ):
    """Both modes on one project; a list of problems (empty = same as KiCad expects)."""
    name = os.path.basename( project.rstrip( '/\\' ) )
    base = os.path.join( work, name )
    shutil.copytree( project, os.path.join( base, 'orig' ) )
    orig_root = root_of( os.path.join( base, 'orig' ) )

    if not orig_root:
        return None, 'no root schematic'

    rel = os.path.relpath( orig_root, os.path.join( base, 'orig' ) )
    want_erc = erc( orig_root, os.path.join( base, 'orig.json' ) )
    want_nets = nets( orig_root, os.path.join( base, 'orig.xml' ), os.path.join( base, 'orig' ) )
    problems = []
    report = []

    for mode in ( 'keep', 'reset' ):
        src = os.path.join( base, mode + '_in' )
        out = os.path.join( base, mode )
        shutil.copytree( os.path.join( base, 'orig' ), src )
        stripped = strip( src ) if mode == 'keep' else 0
        ops = ['annotate', 'x'] if mode == 'keep' else ['annotate', 'y', 'reset']
        code, log = run( [kpcli, 'schedit', os.path.join( src, rel ), out, '--all'] + ops )

        if code != 0:
            problems.append( f'{mode}: kpcli failed: {log.strip()[-300:]}' )
            continue

        # unedited files (project file, other folders) next to the written sheets
        for item in os.listdir( src ):
            if not os.path.exists( os.path.join( out, item ) ):
                s = os.path.join( src, item )
                ( shutil.copytree if os.path.isdir( s ) else shutil.copy2 )( s, os.path.join( out, item ) )

        root = os.path.join( out, rel )
        got_erc = erc( root, os.path.join( base, mode + '.json' ) )
        got_nets = nets( root, os.path.join( base, mode + '.xml' ), out )

        for bad in ( 'duplicate_reference', 'unannotated' ):
            if got_erc[bad]:
                problems.append( f'{mode}: {got_erc[bad]} {bad}' )

        for kind, n in got_erc.items():
            if n > want_erc[kind] and kind not in ( 'duplicate_reference', 'unannotated' ):
                problems.append( f'{mode}: {kind} {want_erc[kind]} -> {n}' )

        if got_nets != want_nets:
            missing = sum( ( want_nets - got_nets ).values() )
            extra = sum( ( got_nets - want_nets ).values() )
            problems.append( f'{mode}: nets differ ({missing} missing, {extra} new)' )

        changed = re.search( r'annotate[^\n]*', log )
        report.append( f'{mode}: {stripped} stripped, {changed.group( 0 ) if changed else "?"}' )

    return problems, '; '.join( report )


def main():
    ap = argparse.ArgumentParser( description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter )
    ap.add_argument( '--kpcli', required=True )
    ap.add_argument( '--keep', action='store_true', help='keep the work folder' )
    ap.add_argument( 'projects', nargs='+' )
    args = ap.parse_args()
    work = tempfile.mkdtemp( prefix='annotate_' )
    failed = 0

    for project in args.projects:
        problems, report = check( os.path.abspath( args.kpcli ), project, work )

        if problems is None:
            print( f'SKIP {project}: {report}' )
            continue

        failed += bool( problems )
        print( f'{"FAIL" if problems else "ok  "} {os.path.basename( project )}: {report}' )

        for p in problems:
            print( '     ' + p )

    print( f'{failed} project(s) failed; work folder {work}' )

    if not args.keep:
        shutil.rmtree( work, ignore_errors=True )

    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit( main() )
