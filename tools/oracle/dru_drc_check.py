#!/usr/bin/env python3
# Netloom - PCB design for iPad
# Copyright (C) 2026 Fatih Yenigün
# SPDX-License-Identifier: GPL-3.0-or-later
"""YH0: custom rules (.kicad_dru) in Netloom's DRC, checked against KiCad 10's own DRC.

Each case is a board, the board minimums of its project and a rule file. kicad-cli and
`kpcli drc` run on the same copy; their track_width, via_diameter, drill_out_of_range and
microvia_drill_out_of_range violations must be the same items with the same severity, the
same rule (KiCad names it in the description, Netloom after "rule"), limit and value.
Items are matched by position: KiCad's items are found by UUID in pcbnew and placed where
Netloom puts its marker (track middle, arc middle, via or pad position).

Case "fixture" is the board, project and rules of ctest dru_drc (samples/calc/dru). The
synthetic board (the same as that fixture) is a 4-layer stackup sample with tracks of six widths per net on every
copper layer (nets HS1 and /clk, pairs DP_P/DP_N and USB_D+/USB_D-), through, blind and micro
vias; pic_programmer adds plated and unplated pad holes. A case may also list rules Netloom
must name as not applied (kpcli's summary note).

Run with KiCad's python.exe (pcbnew):

    "C:/Program Files/KiCad/10.0/bin/python.exe" tools/oracle/dru_drc_check.py --kpcli build/kpcli \\
        [--only NAME] [--keep DIR]
"""

import argparse
import collections
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile

import pcbnew

KICAD_CLI = os.environ.get( "KICAD_CLI", r"C:\Program Files\KiCad\10.0\bin\kicad-cli.exe" )
HERE = os.path.dirname( os.path.abspath( __file__ ) )
ROOT = os.path.dirname( os.path.dirname( HERE ) )
TYPES = ( "track_width", "via_diameter", "drill_out_of_range", "microvia_drill_out_of_range" )

SYN = "syn"
PIC = os.path.join( ROOT, "samples", "pic_programmer.kicad_pcb" )
ECC = os.path.join( ROOT, "samples", "ecc83-pp.kicad_pcb" )
FIX = os.path.join( ROOT, "samples", "calc", "dru", "syn.kicad_pcb" )   # ctest dru_drc: its own .kicad_pro / .kicad_dru

# name, board, board minimums {track, via, hole, uvia, uhole}, rules, rules Netloom must not apply
# (minimums / rules None: the board's own .kicad_pro / .kicad_dru)
CASES = [
    ( "fixture", FIX, None, None, [ "hs clearance" ] ),
    ( "board_only", SYN, { "track": 0.3 }, "", [] ),
    ( "net_overrides_board", SYN, { "track": 0.3 },
      '(rule "hs" (condition "A.NetName == \'HS1\'") (constraint track_width (min 0.1mm)))', [] ),
    ( "max_only_drops_board_min", SYN, { "track": 0.3 },
      '(rule "hsmax" (condition "A.NetName == \'HS1\'") (constraint track_width (max 0.4mm)))', [] ),
    ( "wildcard", SYN, {}, '(rule "wild" (condition "A.NetName == \'DP_*\'") (constraint track_width (min 0.3mm)))', [] ),
    ( "case_and_question_mark", SYN, {},
      '(rule "ci" (condition "A.NetName == \'hs1\' || A.NetClass == \'h?\'") (constraint track_width (min 0.2mm)))', [] ),
    ( "later_rule_wins", SYN, {},
      '(rule "a" (condition "A.NetClass == \'HS\'") (constraint track_width (min 0.3mm)))\n'
      '(rule "b" (condition "A.NetName == \'HS1\'") (constraint track_width (min 0.1mm)))', [] ),
    ( "later_rule_wins_2", SYN, {},
      '(rule "b" (condition "A.NetName == \'HS1\'") (constraint track_width (min 0.1mm)))\n'
      '(rule "a" (condition "A.NetClass == \'HS\'") (constraint track_width (min 0.3mm)))', [] ),
    ( "layer_outer", SYN, { "track": 0.1 }, '(rule "out" (layer outer) (constraint track_width (min 0.3mm)))', [] ),
    ( "layer_inner_max_mil", SYN, {},
      '(rule "in" (layer inner) (condition "A.NetName == \'/clk\'") (constraint track_width (min 4mil) (max 8mil)))', [] ),
    ( "layer_named", SYN, {}, '(rule "b" (layer "B.Cu") (constraint track_width (min 0.4mm)))', [] ),
    ( "a_layer", SYN, {}, '(rule "al" (condition "A.Layer == \'In2.Cu\'") (constraint track_width (min 0.4mm)))', [] ),
    ( "in_diff_pair_any", SYN, {}, '(rule "dp" (condition "A.inDiffPair(\'*\')") (constraint track_width (min 0.3mm)))', [] ),
    ( "in_diff_pair_named", SYN, {},
      '(rule "dpu" (condition "A.inDiffPair(\'USB_D\')") (constraint track_width (min 0.3mm)))', [] ),
    ( "not_pair_warning", SYN, {},
      '(rule "notdp" (condition "!A.inDiffPair(\'*\') && A.Type == \'Track\'") (constraint track_width (min 0.3mm))'
      ' (severity warning))', [] ),
    ( "ignore", SYN, { "track": 0.3 },
      '(rule "quiet" (condition "A.NetClass == \'HS\'") (constraint track_width (min 0.01mm)) (severity ignore))', [] ),
    ( "netclass_not", SYN, {}, '(rule "nc" (condition "A.NetClass != \'HS\'") (constraint track_width (min 0.3mm)))', [] ),
    ( "parentheses", SYN, {},
      '(rule "p" (condition "(A.NetName == \'HS1\' || A.NetName == \'/clk\') && !(A.Type == \'Via\')")'
      ' (constraint track_width (min 0.4mm)))', [] ),
    ( "unconditional", SYN, {}, '(rule "all" (constraint track_width (min 0.2mm) (max 0.5mm)))', [] ),
    ( "via_rules", SYN, { "via": 0.5, "hole": 0.3 },
      '(rule "via" (condition "A.Type == \'Via\'") (constraint via_diameter (min 0.6mm)) (constraint hole_size (min 0.3mm)))', [] ),
    ( "via_max", SYN, {},
      '(rule "vmax" (condition "A.Type == \'Via\'") (constraint via_diameter (max 0.7mm)) (constraint hole_size (max 0.3mm)))', [] ),
    ( "via_inner_layer", SYN, { "via": 0.55 },
      '(rule "vin" (layer inner) (constraint via_diameter (min 0.45mm)))', [] ),
    ( "via_outer_layer", SYN, { "via": 0.45 },
      '(rule "vout" (layer "F.Cu") (constraint via_diameter (min 0.65mm)))', [] ),
    ( "micro_via", SYN, { "uvia": 0.2, "uhole": 0.1 },
      '(rule "uv" (condition "A.NetName == \'HS1\'") (constraint via_diameter (min 0.35mm)) (constraint hole_size (min 0.15mm)))', [] ),
    ( "not_applied", SYN, { "track": 0.25 },
      '(rule "pair" (condition "A.NetClass == \'HS\' && B.NetClass == \'HS\'") (constraint clearance (min 0.3mm)))\n'
      '(rule "len" (condition "A.NetName == \'HS1\'") (constraint length (max 50mm)))\n'
      '(rule "hs" (condition "A.NetName == \'HS1\'") (constraint track_width (min 0.1mm)))',
      [ "pair", "len" ] ),
    ( "pads_plated", PIC, { "track": 0.2, "hole": 0.3 },
      '(rule "pth" (condition "A.Type == \'Pad\' && A.isPlated()") (constraint hole_size (min 1mm)))\n'
      '(rule "npth" (condition "!A.isPlated()") (constraint hole_size (min 3.5mm) (max 3.9mm)))', [] ),
    ( "pads_and_vias", PIC, { "hole": 0.3 },
      '(rule "holes" (constraint hole_size (min 0.9mm)))\n'
      '(rule "vcc" (condition "A.NetName == \'VCC\'") (constraint track_width (min 0.5mm)) (constraint hole_size (min 1.0mm)))', [] ),
    ( "ecc_wildcard_parens", ECC, { "track": 0.25 },
      '(rule "p" (condition "A.NetName == \'Net-(P*\'") (constraint track_width (min 1mm)))\n'
      '(rule "rest" (condition "A.NetName != \'Net-(P*\' && A.Type == \'Track\'") (constraint track_width (max 0.5mm)))', [] ),
    ( "min_then_max", SYN, {},
      '(rule "a" (condition "A.NetClass == \'HS\'") (constraint track_width (min 0.2mm)))\n'
      '(rule "b" (condition "A.NetName == \'HS1\'") (constraint track_width (max 0.4mm)))', [] ),
    ( "max_then_min", SYN, { "track": 0.1 },
      '(rule "b" (condition "A.NetName == \'HS1\'") (constraint track_width (max 0.4mm)))\n'
      '(rule "a" (condition "A.NetClass == \'HS\'") (constraint track_width (min 0.2mm)))', [] ),
    ( "via_max_keeps_board_min", SYN, { "via": 0.55, "hole": 0.3 },
      '(rule "v" (condition "A.Type == \'Via\'") (constraint via_diameter (max 0.7mm)) (constraint hole_size (max 0.3mm)))', [] ),
    ( "max_only_warning_board_min", SYN, { "track": 0.3 },
      '(rule "w" (condition "A.NetName == \'HS1\'") (constraint track_width (max 0.4mm)) (severity warning))', [] ),
    ( "max_only_ignore_board_min", SYN, { "track": 0.3 },
      '(rule "q" (condition "A.NetName == \'HS1\'") (constraint track_width (max 0.4mm)) (severity ignore))', [] ),
    ( "two_rules_split_severity", SYN, {},
      '(rule "a" (condition "A.NetClass == \'HS\'") (constraint track_width (min 0.2mm)) (severity warning))\n'
      '(rule "b" (condition "A.NetName == \'HS1\'") (constraint track_width (max 0.4mm)))', [] ),
]


def project( name, mins ):
    rules = { "min_track_width": mins.get( "track", 0.0 ), "min_via_diameter": mins.get( "via", 0.0 ),
              "min_through_hole_diameter": mins.get( "hole", 0.0 ), "min_microvia_diameter": mins.get( "uvia", 0.0 ),
              "min_microvia_drill": mins.get( "uhole", 0.0 ), "min_via_annular_width": 0.0, "min_clearance": 0.0,
              "min_hole_clearance": 0.0, "min_hole_to_hole": 0.0, "min_copper_edge_clearance": 0.0 }
    cls = lambda n, prio: { "name": n, "clearance": 0.0, "track_width": 0.25, "via_diameter": 0.8, "via_drill": 0.4,
                            "priority": prio }
    return { "board": { "design_settings": { "rules": rules } },
             "meta": { "filename": name + ".kicad_pro", "version": 3 },
             "net_settings": { "classes": [ cls( "Default", 2147483647 ), cls( "HS", 0 ) ], "meta": { "version": 4 },
                               "netclass_patterns": [ { "netclass": "HS", "pattern": p }
                                                      for p in ( "HS1", "DP_*", "USB_D*", "VCC" ) ] } }


def via_type( kind ):
    names = { "blind": ( "VIATYPE_BLIND", "VIATYPE_BLIND_BURIED" ), "micro": ( "VIATYPE_MICROVIA", ) }

    for n in names[kind]:
        if hasattr( pcbnew, n ):
            return getattr( pcbnew, n )

    raise SystemExit( "pcbnew has no via type for " + kind )


def synthetic( path ):
    b = pcbnew.LoadBoard( os.path.join( ROOT, "samples", "calc", "stackup", "rogers.kicad_pcb" ) )
    nets = {}

    for name in ( "HS1", "DP_P", "DP_N", "USB_D+", "USB_D-", "/clk" ):
        ni = pcbnew.NETINFO_ITEM( b, name )
        b.Add( ni )
        nets[name] = ni

    mm = lambda x, y: pcbnew.VECTOR2I( pcbnew.FromMM( x ), pcbnew.FromMM( y ) )
    y = 10.0

    for layer in b.GetEnabledLayers().CuStack():
        x = 10.0

        for ni in nets.values():
            for k in range( 6 ):
                t = pcbnew.PCB_TRACK( b )
                t.SetStart( mm( x, y ) )
                t.SetEnd( mm( x, y + 5 ) )
                t.SetWidth( pcbnew.FromMM( 0.05 + 0.1 * k ) )
                t.SetLayer( layer )
                t.SetNet( ni )
                b.Add( t )
                x += 2.5

        # one arc per layer
        a = pcbnew.PCB_ARC( b )
        a.SetStart( mm( x, y ) )
        a.SetMid( mm( x + 1.5, y + 2.5 ) )
        a.SetEnd( mm( x, y + 5 ) )
        a.SetWidth( pcbnew.FromMM( 0.12 ) )
        a.SetLayer( layer )
        a.SetNet( nets["HS1"] )
        b.Add( a )
        y += 8

    def via( x, size, drill, net, kind=None ):
        v = pcbnew.PCB_VIA( b )
        v.SetPosition( mm( x, y + 5 ) )

        if kind:
            v.SetViaType( via_type( kind ) )
            v.SetLayerPair( pcbnew.F_Cu, pcbnew.In1_Cu )

        v.SetWidth( pcbnew.FromMM( size ) )
        v.SetDrill( pcbnew.FromMM( drill ) )
        v.SetNet( nets[net] )
        b.Add( v )

    x = 10.0

    for k in range( 6 ):
        via( x, 0.4 + 0.1 * k, 0.2 + 0.05 * k, "HS1" if k % 2 else "/clk" )
        x += 3

    via( x, 0.5, 0.25, "DP_P", "blind" )
    via( x + 3, 0.7, 0.3, "DP_N", "blind" )
    via( x + 6, 0.25, 0.1, "HS1", "micro" )
    via( x + 9, 0.4, 0.2, "HS1", "micro" )
    b.Save( path )


def item_pos( b, uuid ):
    for t in b.GetTracks():
        if t.m_Uuid.AsString() == uuid:
            if t.Type() == pcbnew.PCB_ARC_T:
                p = t.GetMid()
            elif t.Type() == pcbnew.PCB_VIA_T:
                p = t.GetPosition()
            else:
                p = ( t.GetStart() + t.GetEnd() ) / 2

            return pcbnew.ToMM( p.x ), pcbnew.ToMM( p.y )

    for fp in b.GetFootprints():
        for p in fp.Pads():
            if p.m_Uuid.AsString() == uuid:
                return pcbnew.ToMM( p.GetPosition().x ), pcbnew.ToMM( p.GetPosition().y )

    return None


def key( kind, sev, rule, x, y, limit, actual ):
    return ( kind, sev, rule, round( x, 3 ), round( y, 3 ), round( limit, 4 ), round( actual, 4 ) )


def kicad( pcb, b ):
    rep = pcb + ".json"
    subprocess.run( [ KICAD_CLI, "pcb", "drc", "--format", "json", "--severity-all", "--units", "mm", "--output", rep, pcb ],
                    capture_output=True, cwd=os.path.dirname( pcb ) )
    out = collections.Counter()

    for v in json.load( open( rep, encoding="utf-8" ) )["violations"]:
        if v["type"] not in TYPES or v.get( "excluded" ):
            continue

        d = v["description"]
        rule = re.search( r"'([^']*)'", d )
        nums = [ float( n ) for n in re.findall( r"(-?\d+(?:\.\d+)?) ?mm", d ) ]
        pos = item_pos( b, v["items"][0]["uuid"] )

        if pos is None or len( nums ) < 2:
            raise SystemExit( "cannot read KiCad item: " + d )

        out[key( v["type"], v["severity"], rule.group( 1 ) if rule else "", pos[0], pos[1], nums[0], nums[1] )] += 1

    return out


def ours( kpcli, pcb ):
    r = subprocess.run( [ kpcli, "drc", pcb ], capture_output=True, text=True, encoding="utf-8" )
    out = collections.Counter()
    line_re = re.compile( r"^(\w+)\s+([EW]) \((-?[\d.]+), (-?[\d.]+)\) actual=(-?[\d.]+) req=(-?[\d.]+) \| (.*)$" )

    for line in r.stdout.splitlines():
        m = line_re.match( line )

        if not m or m.group( 1 ) not in TYPES:
            continue

        rule = re.search( r" · rule (.*?)(?: — |$)", m.group( 7 ) )
        out[key( m.group( 1 ), "error" if m.group( 2 ) == "E" else "warning", rule.group( 1 ) if rule else "",
                 float( m.group( 3 ) ), float( m.group( 4 ) ), float( m.group( 6 ) ), float( m.group( 5 ) ) )] += 1

    note = re.search( r"note='(.*)'", r.stdout )
    return out, note.group( 1 ) if note else ""


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument( "--kpcli", required=True )
    ap.add_argument( "--only" )
    ap.add_argument( "--keep" )
    args = ap.parse_args()
    kpcli = os.path.abspath( args.kpcli )
    work = args.keep or tempfile.mkdtemp( prefix="dru_drc_" )
    os.makedirs( work, exist_ok=True )
    syn = os.path.join( work, "synthetic.kicad_pcb" )
    synthetic( syn )
    boards = {}
    failed = 0

    for name, src, mins, rules, not_applied in CASES:
        if args.only and args.only not in name:
            continue

        d = os.path.join( work, name )
        shutil.rmtree( d, ignore_errors=True )
        os.makedirs( d )
        pcb = os.path.join( d, name + ".kicad_pcb" )
        shutil.copy( syn if src == SYN else src, pcb )
        if mins is None:
            shutil.copy( os.path.splitext( src )[0] + ".kicad_pro", os.path.join( d, name + ".kicad_pro" ) )
        else:
            json.dump( project( name, mins ), open( os.path.join( d, name + ".kicad_pro" ), "w" ) )

        if rules is None:
            shutil.copy( os.path.splitext( src )[0] + ".kicad_dru", os.path.join( d, name + ".kicad_dru" ) )
        elif rules:
            open( os.path.join( d, name + ".kicad_dru" ), "w" ).write( "(version 1)\n" + rules + "\n" )

        if src not in boards:
            boards[src] = pcbnew.LoadBoard( pcb )

        k = kicad( pcb, boards[src] )
        o, note = ours( kpcli, pcb )
        missing = k - o
        extra = o - k
        note_ok = all( "%s:" % n in note for n in not_applied ) and ( bool( not_applied ) or "not applied" not in note )
        ok = not missing and not extra and note_ok and sum( k.values() ) > 0
        failed += not ok
        print( "%-26s %s kicad=%-4d ours=%-4d %s" % ( name, "ok  " if ok else "DIFF", sum( k.values() ), sum( o.values() ),
                                                      ( "note: " + note ) if not_applied else "" ) )

        if not ok:
            for kk, n in sorted( missing.items() )[:8]:
                print( "    only KiCad ", n, kk )

            for kk, n in sorted( extra.items() )[:8]:
                print( "    only Netloom", n, kk )

            if not note_ok:
                print( "    note:", note )

            if sum( k.values() ) == 0:
                print( "    KiCad reported nothing: the case tests nothing" )

    print( "%d case(s) differ" % failed if failed else "all cases agree" )

    if not args.keep:
        shutil.rmtree( work, ignore_errors=True )

    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit( main() )
