#!/usr/bin/env python3
# Netloom - PCB design for iPad
# Copyright (C) 2026 Fatih Yenigün
# SPDX-License-Identifier: GPL-3.0-or-later
"""YH0: net class impedance rules written by Netloom, checked by KiCad's own DRC.

For each target, `kpcli zrules` writes the .kicad_dru (after a user rule that the Netloom block
must override); kicad-cli runs DRC on a copy of the board with a project whose net class "HS"
holds the chosen nets. KiCad's track_width violations must be exactly the tracks of those nets
whose width lies outside the [min, max] that Netloom wrote for their layer (the pair rule for
nets of a differential pair, the single-ended rule otherwise), and removing the targets must
give the user's file back byte for byte.

kicad-cli says nothing about a .kicad_dru it cannot parse (it drops the rules), so only the
violations show that KiCad read them (KiCad reports at most 199 per type: keep below that): --synthetic builds a 4-layer board from a stackup sample
with tracks of many widths on every copper layer, single-ended (net HS1) and a pair (DP_P/DP_N),
so that microstrip, stripline and pair rules all have something to flag.

Run with KiCad's python.exe (pcbnew):

    "C:/Program Files/KiCad/10.0/bin/python.exe" tools/oracle/zrules_check.py --kpcli build/kpcli \\
        [--board samples/pic_programmer.kicad_pcb --nets VCC,/DATA-RB7 --targets 90.9,104,112]
    ... --synthetic samples/calc/stackup/rogers.kicad_pcb --targets 50:100:0.15,40:85:0.2,65:120:0.1
"""

import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile

import pcbnew

KICAD_CLI = os.environ.get( "KICAD_CLI", r"C:\Program Files\KiCad\10.0\bin\kicad-cli.exe" )

USER_RULES = '(version 1)\n# a user rule above the Netloom block\n(rule "outer min"\n\t(layer outer)\n' \
             '\t(constraint track_width (min 0.05mm)))\n'


def project( patterns ):
    cls = lambda name, prio: { "name": name, "clearance": 0.2, "track_width": 0.25, "via_diameter": 0.8,
                               "via_drill": 0.4, "diff_pair_width": 0.2, "diff_pair_gap": 0.25,
                               "priority": prio }
    return { "board": { "design_settings": { "rules": { "min_track_width": 0.05 } } },
             "meta": { "filename": "zr.kicad_pro", "version": 3 },
             "net_settings": { "classes": [ cls( "Default", 2147483647 ), cls( "HS", 0 ) ],
                               "meta": { "version": 4 },
                               "netclass_patterns": [ { "netclass": "HS", "pattern": p } for p in patterns ] } }


def rule_ranges( dru, pair ):
    """{ layer: (min, max) } of the Netloom rules of class HS, single-ended or pair."""
    out = {}
    kind = r" pair" if pair else ""
    cond = r" && A\.inDiffPair\('\*'\)" if pair else ""

    for m in re.finditer( r'\(rule "Netloom HS [\d.]+ ohm' + kind + r' ([^"]+)"\s*\(layer "([^"]+)"\)\s*'
                          r'\(condition "A\.NetClass == \'HS\'' + cond + r'"\)\s*\(constraint track_width([^\n]*)', dru ):
        cons = m.group( 3 )
        lo = re.search( r"\(min ([\d.]+)mm\)", cons )
        hi = re.search( r"\(max ([\d.]+)mm\)", cons )
        out[m.group( 2 )] = ( float( lo.group( 1 ) ) if lo else 0.0, float( hi.group( 1 ) ) if hi else 1e9 )

    return out


def synthetic( stackup_board, path ):
    """Tracks 0.05 .. 1.5 mm wide on every copper layer for HS1 and the pair DP_P / DP_N: 180 in all,
    below KiCad's limit of 199 reported violations per type."""
    b = pcbnew.LoadBoard( stackup_board )
    nets = {}

    for name in ( "HS1", "DP_P", "DP_N" ):
        ni = pcbnew.NETINFO_ITEM( b, name )
        b.Add( ni )
        nets[name] = ni

    y = 10.0

    for layer in b.GetEnabledLayers().CuStack():
        x = 10.0

        for n, ( name, ni ) in enumerate( nets.items() ):
            for k in range( 15 ):
                w = 0.05 + 0.03 * n + 0.1 * k
                t = pcbnew.PCB_TRACK( b )
                t.SetStart( pcbnew.VECTOR2I( pcbnew.FromMM( x ), pcbnew.FromMM( y ) ) )
                t.SetEnd( pcbnew.VECTOR2I( pcbnew.FromMM( x ), pcbnew.FromMM( y + 5.0 ) ) )
                t.SetWidth( pcbnew.FromMM( w ) )
                t.SetLayer( layer )
                t.SetNet( ni )
                b.Add( t )
                x += 3.0

        y += 10.0

    b.Save( path )


def main():
    ap = argparse.ArgumentParser( description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter )
    ap.add_argument( "--kpcli", required=True )
    ap.add_argument( "--board", default="samples/pic_programmer.kicad_pcb" )
    ap.add_argument( "--nets", default="VCC", help="nets of class HS (real board)" )
    ap.add_argument( "--synthetic", metavar="STACKUP_BOARD", help="build the 4-layer test board from this one" )
    ap.add_argument( "--targets", default="40,50,70,90.9,110,140", help="z0[:zdiff:gap],..." )
    args = ap.parse_args()

    failures = 0

    with tempfile.TemporaryDirectory() as tmp:
        pcb = os.path.join( tmp, "zr.kicad_pcb" )

        if args.synthetic:
            synthetic( args.synthetic, pcb )
            nets = [ "HS1", "DP_P", "DP_N" ]
        else:
            shutil.copy( args.board, pcb )
            nets = args.nets.split( "," )

        board = pcbnew.LoadBoard( pcb )
        tracks = []

        for t in board.GetTracks():
            if t.GetClass() in ( "PCB_TRACK", "PCB_ARC" ) and t.GetNetname() in nets:
                # canonical names ("F.Cu"): the rules use them, the board may rename its layers
                tracks.append( ( pcbnew.BOARD.GetStandardLayerName( t.GetLayer() ), pcbnew.ToMM( t.GetWidth() ),
                                 t.GetNetname().startswith( "DP_" ) ) )

        print( "%d tracks on %s" % ( len( tracks ), ", ".join( nets ) ) )
        pro = os.path.join( tmp, "zr.kicad_pro" )

        with open( pro, "w" ) as f:
            json.dump( project( nets ), f, indent=2 )

        user = os.path.join( tmp, "user.kicad_dru" )

        with open( user, "w", newline="\n" ) as f:
            f.write( USER_RULES )

        dru_path = os.path.join( tmp, "zr.kicad_dru" )

        for spec in args.targets.split( "," ):
            parts = ( spec.split( ":" ) + [ "0", "0" ] )[:3]
            z0, zdiff, gap = parts
            subprocess.run( [ args.kpcli, "zrules", pcb, "--pro", pro, "--dru", user, "--target",
                              "HS %s %s %s 5" % ( z0, zdiff, gap ), "--out", dru_path ],
                            check=True, capture_output=True )

            with open( dru_path, newline="" ) as f:
                dru = f.read()

            single, pair = rule_ranges( dru, False ), rule_ranges( dru, True )
            expected = 0

            for layer, w, in_pair in tracks:
                r = pair.get( layer ) if in_pair and layer in pair else single.get( layer )

                if r and not ( r[0] <= w <= r[1] ):
                    expected += 1

            report = os.path.join( tmp, "drc.json" )
            subprocess.run( [ KICAD_CLI, "pcb", "drc", "--format", "json", "--severity-all", "--output", report, pcb ],
                            check=True, capture_output=True, cwd=tmp )

            with open( report, encoding="utf-8" ) as f:
                found = [ v for v in json.load( f )["violations"] if v["type"] == "track_width" ]

            netloom = sum( 1 for v in found if "Netloom HS" in v["description"] )
            ok = len( found ) == expected and netloom == expected and len( single ) + len( pair ) > 0
            failures += not ok
            print( "%-16s single %s pair %s: KiCad %d track_width (%d by Netloom rules), expected %d  %s"
                   % ( spec, { k: tuple( round( x, 3 ) for x in v ) for k, v in single.items() },
                       { k: tuple( round( x, 3 ) for x in v ) for k, v in pair.items() }, len( found ), netloom,
                       expected, "ok" if ok else "DIFFERENT" ) )

            # the targets read back from the file, then removed: the user's file again
            listing = subprocess.run( [ args.kpcli, "zrules", pcb, "--pro", pro, "--dru", dru_path ],
                                      check=True, capture_output=True, text=True ).stdout
            read_back = ( "class HS: z0=%g zdiff=%g" % ( float( z0 ), float( zdiff ) ) ) in listing
            back = os.path.join( tmp, "back.kicad_dru" )
            subprocess.run( [ args.kpcli, "zrules", pcb, "--pro", pro, "--dru", dru_path, "--target", "HS 0 0 0 5",
                              "--out", back ], check=True, capture_output=True )

            with open( back, newline="" ) as f:
                restored = f.read() == USER_RULES

            if not ( restored and read_back ):
                failures += 1
                print( "  read back %s, user file restored %s" % ( read_back, restored ) )

    print( "%d failure(s)" % failures )
    sys.exit( 1 if failures else 0 )


if __name__ == "__main__":
    main()
