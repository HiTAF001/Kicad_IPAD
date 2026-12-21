#!/usr/bin/env python3
"""How close Netloom's schematic ERC is to KiCad's, as a percentage per demo project.

For each project the score is  matched / (KiCad violations + Netloom extras): 100 % means Netloom
reports exactly KiCad's violations (same sheet, type and item positions, within 0.02 mm), 0 % none
of them. Uses the same comparison as sch_erc_check.py on the unchanged projects.

KiCad's ERC is slow on the big demos, so its result is computed once per project and kept in a
cache folder (--cache); later runs only run kpcli, so the script can be re-run while the ERC is
being worked on. kpcli is copied into the cache first, so a rebuild is not blocked by a running
check.

    python sch_erc_score.py --kpcli build/kpcli.exe "C:/Program Files/KiCad/10.0/share/kicad/demos"/*
"""

import argparse
import collections
import json
import os
import shutil
import sys
import tempfile
import time

sys.path.insert( 0, os.path.dirname( os.path.abspath( __file__ ) ) )

from sch_erc_check import NOT_IN_KICAD_CLI, kicad_erc, netloom_erc, pair_rounding, root_of, violations


def bar( percent, width=20 ):
    """A text progress bar for a percentage."""
    full = int( round( percent / 100.0 * width ) )
    return '#' * full + '.' * ( width - full )


def score_project( kpcli, project, cache, refresh ):
    """(name, KiCad count, matched, missing, extra, missing by type, extra by type) or None."""
    root = root_of( project )

    if not root:
        return None

    name = os.path.basename( os.path.normpath( project ) )
    folder = os.path.join( cache, name )
    kicad_json = os.path.join( cache, name + '.kicad.json' )

    if refresh or not os.path.exists( kicad_json ):
        # KiCad writes files next to the project: work on a copy
        shutil.rmtree( folder, ignore_errors=True )
        shutil.copytree( project, folder )
        kicad_erc( os.path.join( folder, os.path.basename( root ) ), kicad_json )

    with open( kicad_json, encoding='utf-8' ) as f:
        k = json.load( f )

    n = netloom_erc( kpcli, os.path.join( folder, os.path.basename( root ) ),
                     os.path.join( cache, name + '.netloom.json' ) )
    use = set( n.get( 'checks', [] ) ) - NOT_IN_KICAD_CLI
    kv = violations( k, 100.0, use )
    nv = violations( n, 1.0, use )
    missing, extra = kv - nv, nv - kv
    pair_rounding( missing, extra )

    by_missing = collections.Counter()
    by_extra = collections.Counter()

    for key, cnt in missing.items():
        by_missing[key[1]] += cnt

    for key, cnt in extra.items():
        by_extra[key[1]] += cnt

    total = sum( kv.values() )
    lost = sum( missing.values() )
    return name, total, total - lost, lost, sum( extra.values() ), by_missing, by_extra


def main():
    ap = argparse.ArgumentParser( description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter )
    ap.add_argument( '--kpcli', required=True )
    ap.add_argument( '--cache', default=os.path.join( tempfile.gettempdir(), 'netloom_erc_score' ),
                     help='folder for project copies and KiCad results (default: %(default)s)' )
    ap.add_argument( '--refresh', action='store_true', help='run KiCad again instead of using the cache' )
    ap.add_argument( '--types', action='store_true', help='also list the differences by violation type' )
    ap.add_argument( 'projects', nargs='+' )
    args = ap.parse_args()

    os.makedirs( args.cache, exist_ok=True )
    kpcli = os.path.join( args.cache, os.path.basename( args.kpcli ) )
    shutil.copy2( args.kpcli, kpcli )

    start = time.time()
    rows = []

    for project in args.projects:
        try:
            row = score_project( kpcli, project, args.cache, args.refresh )
        except RuntimeError as e:
            print( f'FAIL {os.path.basename( os.path.normpath( project ) )}: {e}' )
            continue

        if row:
            rows.append( row )

    sum_matched = sum( r[2] for r in rows )
    sum_base = sum( r[1] + r[4] for r in rows )
    width = max( [ len( r[0] ) for r in rows ] + [ 5 ] )

    print( f'{"project":<{width}}  {"score":>7}  {"":20}  {"KiCad":>6} {"same":>6} {"missing":>7} {"extra":>6}' )

    for name, total, matched, lost, extra, by_missing, by_extra in rows:
        base = total + extra
        pct = 100.0 * matched / base if base else 100.0
        print( f'{name:<{width}}  {pct:6.1f}%  {bar( pct )}  {total:6} {matched:6} {lost:7} {extra:6}' )

        if args.types and ( by_missing or by_extra ):
            for t in sorted( set( by_missing ) | set( by_extra ) ):
                print( f'{"":<{width}}    {t}: {by_missing[t]} missing, {by_extra[t]} extra' )

    pct = 100.0 * sum_matched / sum_base if sum_base else 100.0
    same = sum( 1 for r in rows if r[3] == 0 and r[4] == 0 )
    print( f'{"ALL":<{width}}  {pct:6.1f}%  {bar( pct )}  {sum( r[1] for r in rows ):6} {sum_matched:6} '
           f'{sum( r[3] for r in rows ):7} {sum( r[4] for r in rows ):6}' )
    print( f'{same} of {len( rows )} projects exactly like KiCad; {time.time() - start:.0f} s' )
    return 0


if __name__ == '__main__':
    sys.exit( main() )
