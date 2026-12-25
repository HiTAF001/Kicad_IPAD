#!/usr/bin/env python3
# Netloom - PCB design for iPad
# Copyright (C) 2026 Fatih Yenigün
# SPDX-License-Identifier: GPL-3.0-or-later
"""YH1: differential pair DRC (diff_pair_gap, diff_pair_uncoupled) checked against KiCad 10.

A synthetic board (built here with pcbnew) has pairs in many shapes: straight, partly
overlapping, reversed, 45 and 30 degree, nearly parallel, on one line, concentric arcs (on the
axes and turned 45 degrees, one drawn backwards), changing layer through vias, something of
another net or a pad between the two, pairs leaving their own pads. Each case is a project
(net class pair gap / clearance, board minimum clearance) and a rule file; kicad-cli and
`kpcli drc` run on the same copy.

Compared: diff_pair_gap_out_of_range (severity, rule, the N item's position, limit, value),
diff_pair_uncoupled_length_too_long (severity, rule, the two nets, limit, value) and the
clearance violations between the two nets of a pair (KiCad's net class rule lets a pair gap
smaller than the clearance stand). KiCad reports some gap violations twice (once per rule
group it puts the items in); Netloom once, so KiCad's are counted once here. Rule names are
compared for .kicad_dru rules (Netloom names only those).

Run with KiCad's python.exe (pcbnew):

    "C:/Program Files/KiCad/10.0/bin/python.exe" tools/oracle/dp_drc_check.py --kpcli build/kpcli \\
        [--only NAME] [--keep DIR] [--fixture DIR]

--fixture writes the synthetic board with the "fixture" case's project and rules into DIR
(samples/calc/dp: ctest dp_drc). --demos also runs KiCad's demo boards that have pairs (their
own projects and rules; gap and uncoupled violations only, as Netloom does not apply their
clearance rules; "edges" = tracks that end right on the edges of their pads, --only edges runs just
that); with --tight their rules are replaced by one tight pair rule, so that the
coupling of every pair on real boards is compared. Gap violations are compared as sets: KiCad
repeats some, and two couplings can share a position and value.
"""

import argparse
import collections
import json
import math
import os
import re
import shutil
import subprocess
import sys
import tempfile

try:   # KiCad's log messages (e.g. a missing font) would open a modal window and stall LoadBoard
    import wx

    _app = wx.App( False ) if not wx.GetApp() else None
    wx.Log.SetActiveTarget( wx.LogStderr() )
except ImportError:
    pass

import pcbnew

KICAD_CLI = os.environ.get( "KICAD_CLI", r"C:\Program Files\KiCad\10.0\bin\kicad-cli.exe" )
KICAD_DEMOS = os.environ.get( "KICAD_DEMOS", r"C:\Program Files\KiCad\10.0\share\kicad\demos" )
# KiCad's demo boards with pairs (--demos): their own project and rules, pair checks only
DEMOS = [ "vme-wren/vme-wren", "stickhub/StickHub", "cm5_minima/CM5_MINIMA_3", "video/video",
          "kit-dev-coldfire-xilinx_5213/kit-dev-coldfire-xilinx_5213", "openair-max/One-Air-Max", "interf_u/interf_u",
          "tiny_tapeout/tinytapeout-demo", "royalblue54L_feather/RoyalBlue54L-Feather",
          "jetson-agx-thor-baseboard/jetson-agx-thor-baseboard" ]
TIGHT = """(version 1)

(rule "dp_tight"
	(constraint diff_pair_gap (min 0.3mm) (max 0.31mm))
	(constraint diff_pair_uncoupled (max 0.5mm))
	(condition "A.inDiffPair('*')"))
"""
GAP = "diff_pair_gap_out_of_range"
UNC = "diff_pair_uncoupled_length_too_long"
PAIRS = [ ( "DP_P", "DP_N" ), ( "USB_D+", "USB_D-" ), ( "CLK_P", "CLK_N" ), ( "CK2_P", "CK2_N" ), ( "CK3_P", "CK3_N" ),
          ( "TX_P0", "TX_N0" ), ( "SW_P", "SW_N" ), ( "SW2_P", "SW2_N" ), ( "PD_P", "PD_N" ), ( "LV_P", "LV_N" ),
          ( "PO_P", "PO_N" ), ( "RV_P", "RV_N" ), ( "CO_P", "CO_N" ), ( "TI_P", "TI_N" ), ( "DG_P", "DG_N" ),
          ( "AN_P", "AN_N" ) ]
PARTNER = { a: b for p in PAIRS for a, b in ( p, p[::-1] ) }
ALL_PAIRS = "A.inDiffPair('*')"

# name, project (net class pair gap or None = no key in HS, clearance, board minimum clearance), rules
CASES = [
    ( "class_only", ( 0.15, 0.1, 0.0 ), "" ),
    ( "gap", ( 0.15, 0.1, 0.0 ),
      '(rule "gap" (condition "%s") (constraint diff_pair_gap (min 0.1mm) (max 0.2mm)))' % ALL_PAIRS ),
    ( "gap_uncoupled", ( 0.15, 0.1, 0.0 ),
      '(rule "both" (condition "%s") (constraint diff_pair_gap (min 0.1mm) (max 0.2mm)) '
      '(constraint diff_pair_uncoupled (max 5mm)))' % ALL_PAIRS ),
    ( "uncoupled", ( 0.15, 0.1, 0.0 ),
      '(rule "unc" (condition "%s") (constraint diff_pair_uncoupled (max 2mm)))' % ALL_PAIRS ),
    ( "uncoupled_tight", ( 0.15, 0.1, 0.0 ),
      '(rule "unc0" (constraint diff_pair_uncoupled (max 0.5mm)))' ),
    ( "layer", ( 0.15, 0.1, 0.0 ),
      '(rule "gapB" (layer B.Cu) (condition "%s") (constraint diff_pair_gap (max 0.1mm)) '
      '(constraint diff_pair_uncoupled (max 3mm)))' % ALL_PAIRS ),
    ( "net_name", ( 0.15, 0.1, 0.0 ),
      '(rule "n_only" (condition "A.NetName == \'DP_N\' || A.NetName == \'CLK_N\'") (constraint diff_pair_gap (max 0.2mm)))' ),
    ( "merged_max", ( 0.15, 0.1, 0.0 ),
      '(rule "wide" (condition "%s") (constraint diff_pair_gap (min 0.12mm) (max 1mm)))\n'
      '(rule "narrow" (condition "A.NetClass == \'HS\'") (constraint diff_pair_gap (max 0.25mm)))' % ALL_PAIRS ),
    ( "warning", ( 0.15, 0.1, 0.0 ),
      '(rule "warn" (severity warning) (condition "%s") (constraint diff_pair_gap (min 0.16mm) (max 0.2mm)) '
      '(constraint diff_pair_uncoupled (max 4mm)))' % ALL_PAIRS ),
    ( "ignore", ( 0.15, 0.1, 0.0 ),
      '(rule "gap" (condition "%s") (constraint diff_pair_gap (min 0.1mm) (max 0.2mm)))\n'
      '(rule "quiet" (severity ignore) (condition "A.NetName == \'DP_P\' || A.NetName == \'DP_N\'") '
      '(constraint diff_pair_gap (max 0.2mm)))' % ALL_PAIRS ),
    ( "board_min", ( 0.15, 0.1, 0.12 ), "" ),
    ( "board_min_rule", ( 0.15, 0.1, 0.12 ),
      '(rule "low" (condition "%s") (constraint diff_pair_gap (min 0.02mm)))\n'
      '(rule "maxonly" (condition "A.NetName == \'TX_P0\' || A.NetName == \'TX_N0\'") (constraint diff_pair_gap (max 1mm)))'
      % ALL_PAIRS ),
    ( "no_class_gap", ( None, 0.1, 0.13 ), "" ),
    ( "clearance", ( 0.15, 0.2, 0.0 ), "" ),
    ( "fixture", ( 0.15, 0.2, 0.0 ),
      '(rule "both" (condition "%s") (constraint diff_pair_gap (min 0.1mm) (max 0.2mm)) '
      '(constraint diff_pair_uncoupled (max 5mm)))' % ALL_PAIRS ),
]


def project( name, setup ):
    dpgap, clearance, minclr = setup

    def cls( n, prio ):
        c = { "name": n, "clearance": clearance, "track_width": 0.2, "via_diameter": 0.6, "via_drill": 0.3,
              "diff_pair_width": 0.2, "priority": prio }

        if n == "Default":
            c["diff_pair_gap"] = 0.25
        elif dpgap is not None:
            c["diff_pair_gap"] = dpgap

        return c

    rules = { "min_track_width": 0.0, "min_clearance": minclr, "min_via_diameter": 0.0, "min_through_hole_diameter": 0.0,
              "min_via_annular_width": 0.0, "min_hole_clearance": 0.0, "min_hole_to_hole": 0.0,
              "min_copper_edge_clearance": 0.0 }
    return { "board": { "design_settings": { "rules": rules } },
             "meta": { "filename": name + ".kicad_pro", "version": 3 },
             "net_settings": { "classes": [ cls( "Default", 2147483647 ), cls( "HS", 0 ) ], "meta": { "version": 4 },
                               "netclass_patterns": [ { "netclass": "HS", "pattern": n } for n in sorted( PARTNER ) ] } }


def synthetic( path ):
    b = pcbnew.CreateEmptyBoard()
    b.SetCopperLayerCount( 2 )
    nets = {}

    for name in sorted( PARTNER ) + [ "GND", "SIG" ]:
        ni = pcbnew.NETINFO_ITEM( b, name )
        b.Add( ni )
        nets[name] = ni

    P = lambda x, y: pcbnew.VECTOR2I( pcbnew.FromMM( x ), pcbnew.FromMM( y ) )

    def seg( net, x0, y0, x1, y1, w=0.2, layer=pcbnew.F_Cu ):
        t = pcbnew.PCB_TRACK( b )
        t.SetStart( P( x0, y0 ) )
        t.SetEnd( P( x1, y1 ) )
        t.SetWidth( pcbnew.FromMM( w ) )
        t.SetLayer( layer )
        t.SetNet( nets[net] )
        b.Add( t )

    def arc( net, cx, cy, r, a0, a1, w=0.2, layer=pcbnew.F_Cu ):
        pt = lambda a: P( cx + r * math.cos( math.radians( a ) ), cy + r * math.sin( math.radians( a ) ) )
        t = pcbnew.PCB_ARC( b )
        t.SetStart( pt( a0 ) )
        t.SetMid( pt( ( a0 + a1 ) / 2 ) )
        t.SetEnd( pt( a1 ) )
        t.SetWidth( pcbnew.FromMM( w ) )
        t.SetLayer( layer )
        t.SetNet( nets[net] )
        b.Add( t )

    def via( net, x, y, size=0.35, drill=0.2 ):
        v = pcbnew.PCB_VIA( b )
        v.SetPosition( P( x, y ) )
        v.SetWidth( pcbnew.FromMM( size ) )
        v.SetDrill( pcbnew.FromMM( drill ) )
        v.SetNet( nets[net] )
        b.Add( v )

    def pad( net, x, y, sx, sy, ref ):
        fp = pcbnew.FOOTPRINT( b )
        fp.SetReference( ref )
        fp.SetPosition( P( x, y ) )
        p = pcbnew.PAD( fp )
        p.SetAttribute( pcbnew.PAD_ATTRIB_SMD )
        p.SetShape( pcbnew.PAD_SHAPE_RECT )
        p.SetSize( pcbnew.VECTOR2I( pcbnew.FromMM( sx ), pcbnew.FromMM( sy ) ) )
        layers = pcbnew.LSET()

        for l in ( pcbnew.F_Cu, pcbnew.F_Mask, pcbnew.F_Paste ):
            layers.AddLayer( l )

        p.SetLayerSet( layers )
        p.SetNumber( "1" )
        p.SetPosition( P( x, y ) )
        p.SetNet( nets[net] )
        fp.Add( p )
        b.Add( fp )

    # gap 0.15 for 20 mm, a step to 0.3 (the step's own track lies between: not coupled), away
    seg( "DP_P", 10, 10, 50, 10 )
    seg( "DP_N", 10, 10.35, 30, 10.35 )
    seg( "DP_N", 30, 10.35, 30, 10.5 )
    seg( "DP_N", 30, 10.5, 40, 10.5 )
    seg( "DP_N", 40, 10.5, 42, 12.5 )
    seg( "DP_N", 42, 12.5, 50, 12.5 )
    # gap 0.15, N 3 mm longer
    seg( "USB_D+", 10, 20, 40, 20 )
    seg( "USB_D-", 10, 20.35, 40, 20.35 )
    seg( "USB_D-", 40, 20.35, 43, 20.35 )
    # concentric arcs on the axes, gap 0.15 (N outside), straight parts before and after
    seg( "CLK_P", 60, 10, 70, 10 )
    arc( "CLK_P", 70, 15, 5, -90, 0 )
    seg( "CLK_P", 75, 15, 75, 25 )
    seg( "CLK_N", 60, 9.65, 70, 9.65 )
    arc( "CLK_N", 70, 15, 5.35, -90, 0 )
    seg( "CLK_N", 75.35, 15, 75.35, 25 )
    # arcs turned 45 degrees, gap 0.25; N drawn backwards
    arc( "CK2_P", 100, 15, 5, 225, 315 )
    arc( "CK2_N", 100, 15, 5.45, 315, 225 )
    # arcs with a wide gap (0.6) and partly overlapping in angle
    arc( "CK3_P", 120, 15, 5, 180, 270 )
    arc( "CK3_N", 120, 15, 5.8, 200, 300 )
    # through vias to B.Cu, gap 0.2
    seg( "TX_P0", 10, 30, 30, 30 )
    via( "TX_P0", 30, 30 )
    seg( "TX_P0", 30, 30, 50, 30, layer=pcbnew.B_Cu )
    seg( "TX_N0", 10, 30.4, 31, 30.4 )
    via( "TX_N0", 31, 30.4 )
    seg( "TX_N0", 31, 30.4, 50, 30.4, layer=pcbnew.B_Cu )
    # another net between the two at the start: not coupled; a crossing elsewhere does not matter
    seg( "SW_P", 10, 40, 30, 40 )
    seg( "SW_N", 10, 40.5, 30, 40.5 )
    seg( "GND", 9.5, 40.25, 10.5, 40.25, w=0.1 )
    seg( "SIG", 20, 38, 20, 42, w=0.1, layer=pcbnew.B_Cu )
    # a pad of another net between the two
    seg( "SW2_P", 35, 40, 45, 40 )
    seg( "SW2_N", 35, 40.5, 45, 40.5 )
    pad( "GND", 35, 40.25, 0.15, 0.15, "TP1" )
    # leaving their own pads: coupled
    pad( "PD_P", 60, 40, 0.3, 0.3, "J1" )
    pad( "PD_N", 60, 40.5, 0.3, 0.3, "J2" )
    seg( "PD_P", 60, 40, 75, 40 )
    seg( "PD_N", 60, 40.5, 75, 40.5 )
    # not quite parallel
    seg( "LV_P", 10, 50, 30, 50 )
    seg( "LV_N", 10, 50.4, 30, 50.5 )
    # partly overlapping
    seg( "PO_P", 10, 60, 30, 60 )
    seg( "PO_N", 20, 60.3, 40, 60.3 )
    # N drawn backwards, gap 0.05 (and a clearance violation)
    seg( "RV_P", 10, 70, 30, 70 )
    seg( "RV_N", 30, 70.25, 10, 70.25 )
    # on one line
    seg( "CO_P", 10, 80, 20, 80 )
    seg( "CO_N", 20.5, 80, 30, 80 )
    # 30 degrees, same direction vector (nm), apart 0.35
    seg( "TI_P", 10, 90, 27.320508, 100 )
    seg( "TI_N", 9.825, 90.303109, 27.145508, 100.303109 )
    # 45 degrees, gap 0.1536
    seg( "DG_P", 10, 100, 20, 110 )
    seg( "DG_N", 10.5, 100, 20.5, 110 )
    # two parallel pieces of N against one P, the second at gap 0.5
    seg( "AN_P", 60, 60, 80, 60 )
    seg( "AN_N", 60, 60.35, 70, 60.35 )
    seg( "AN_N", 70, 60.35, 70, 60.7 )
    seg( "AN_N", 70, 60.7, 80, 60.7 )
    b.Save( path )


def item( b, uuid ):
    """(position as Netloom places its marker, net name) of a KiCad item."""
    for t in b.GetTracks():
        if t.m_Uuid.AsString() == uuid:
            if t.Type() == pcbnew.PCB_ARC_T:
                p = t.GetMid()
            elif t.Type() == pcbnew.PCB_VIA_T:
                p = t.GetPosition()
            else:
                p = ( t.GetStart() + t.GetEnd() ) / 2

            return ( pcbnew.ToMM( p.x ), pcbnew.ToMM( p.y ) ), t.GetNetname()

    for fp in b.GetFootprints():
        for p in fp.Pads():
            if p.m_Uuid.AsString() == uuid:
                return ( pcbnew.ToMM( p.GetPosition().x ), pcbnew.ToMM( p.GetPosition().y ) ), p.GetNetname()

    return None, None


def detail( text, names ):
    """(rule, limit, value) from a KiCad description in any language: "(<rule> <words> <limit> mm;
    <words> <value> mm)". Only .kicad_dru rules (names) are named; Netloom names no others."""
    inner = text[text.index( "(" ) + 1:text.rindex( ")" )]
    nums = [ float( n ) for n in re.findall( r"(-?\d+(?:\.\d+)?) ?mm", inner ) ]
    rule = next( ( n for n in names if inner.startswith( n + " " ) ), "" )
    return rule, nums[-2], nums[-1]


def pair_nets( nets ):
    nets = frozenset( nets )
    return len( nets ) == 2 and all( PARTNER.get( n ) in nets for n in nets )


def kicad( pcb, rules, run=True ):
    rep = pcb + ".json"

    if run:
        subprocess.run( [ KICAD_CLI, "pcb", "drc", "--format", "json", "--severity-all", "--units", "mm", "--output", rep,
                          pcb ], capture_output=True, cwd=os.path.dirname( pcb ) )

    b = pcbnew.LoadBoard( pcb )
    out = collections.Counter()
    names = collections.defaultdict( set )   # gap violation -> the rule names KiCad gave it
    dups = 0
    for v in json.load( open( rep, encoding="utf-8" ) )["violations"]:
        if v.get( "excluded" ):
            continue

        d = v["description"]
        found = [ item( b, i["uuid"] ) for i in v["items"] ]
        nets = { n for _, n in found if n }

        if v["type"] in ( GAP, UNC ):
            if None in [ p for p, _ in found ]:
                raise SystemExit( "cannot read KiCad item: " + d )

            rule, limit, actual = detail( d, rules )

            if v["type"] == GAP:
                pos = [ round( round( c, 4 ), 3 ) for c in found[1][0] ]   # as kpcli prints, then rounded
                k = ( GAP, v["severity"], pos[0], pos[1], actual > limit, round( limit, 3 ),
                      round( actual, 3 ) )
                names[k].add( rule )

                if out[k]:
                    dups += 1   # KiCad's second report of the same coupled parts (maybe another rule name)
                    continue
            else:
                k = ( UNC, v["severity"], rule, tuple( sorted( nets ) ), round( limit, 3 ), round( actual, 3 ) )

            out[k] += 1
        elif v["type"] == "clearance" and pair_nets( nets ):
            _, limit, actual = detail( d, rules )
            out[( "clearance", v["severity"], tuple( sorted( nets ) ), round( limit, 3 ), round( actual, 3 ) )] += 1

    return out, names, dups


def ours( kpcli, pcb ):
    r = subprocess.run( [ kpcli, "drc", pcb ], capture_output=True, text=True, encoding="utf-8" )
    out = collections.Counter()
    names = {}
    line_re = re.compile( r"^(\w+)\s+([EW]) \((-?[\d.]+), (-?[\d.]+)\) actual=(-?[\d.]+) req=(-?[\d.]+) \| (.*)$" )

    for line in r.stdout.splitlines():
        m = line_re.match( line )

        if not m:
            continue

        kind, sev = m.group( 1 ), "error" if m.group( 2 ) == "E" else "warning"
        x, y, actual, req, msg = float( m.group( 3 ) ), float( m.group( 4 ) ), float( m.group( 5 ) ), float( m.group( 6 ) ), m.group( 7 )
        rule = re.search( r" · rule (.*?)(?: — |$)", msg )
        rule = rule.group( 1 ) if rule else ""
        nets = set( re.findall( r"\(([^()]*)\)", msg.split( " — " )[-1] ) )

        if kind == GAP:
            k = ( GAP, sev, round( x, 3 ), round( y, 3 ), actual > req, round( req, 3 ), round( actual, 3 ) )
            out[k] += 1
            names[k] = rule
        elif kind == UNC:
            out[( UNC, sev, rule, tuple( sorted( nets ) ), round( req, 3 ), round( actual, 3 ) )] += 1
        elif kind == "clearance" and pair_nets( nets ):
            out[( "clearance", sev, tuple( sorted( nets ) ), round( req, 3 ), round( actual, 3 ) )] += 1

    return out, names


def compare( label, k, kn, o, on, dups, clearance=True ):
    """Print one line per case (and the differences); True if Netloom agrees with KiCad. A gap
    violation KiCad reports under two rule names matches Netloom's one under either."""
    if not clearance:
        k = collections.Counter( { kk: n for kk, n in k.items() if kk[0] != "clearance" } )
        o = collections.Counter( { kk: n for kk, n in o.items() if kk[0] != "clearance" } )

    ourDups = sum( n - 1 for kk, n in o.items() if kk[0] == GAP )
    o = collections.Counter( { kk: ( 1 if kk[0] == GAP else n ) for kk, n in o.items() } )
    missing = k - o
    extra = o - k
    named = [ kk for kk in on if kk in kn and on[kk] not in kn[kk] ]

    # positions are rounded to µm on both sides: a gap violation 1 µm away is the same one
    for mk in [ kk for kk in missing if kk[0] == GAP ]:
        for ek in [ kk for kk in extra if kk[0] == GAP ]:
            if ( mk[:2] + mk[4:] == ek[:2] + ek[4:] and abs( mk[2] - ek[2] ) <= 0.0011
                 and abs( mk[3] - ek[3] ) <= 0.0011 ):
                missing[mk] -= 1
                extra[ek] -= 1

                if ek in on and on[ek] not in kn.get( mk, { on[ek] } ):
                    named.append( ek )
                    kn[ek] = kn[mk]

                break

        missing = +missing
        extra = +extra

    ok = not missing and not extra and not named
    kinds = collections.Counter( kk[0] for kk in k.elements() )
    print( "%-16s %s kicad=%-3d ours=%-3d (gap %d, uncoupled %d, clearance %d; repeats: KiCad %d, Netloom %d)"
           % ( label[:16], "ok  " if ok else "DIFF", sum( k.values() ), sum( o.values() ), kinds[GAP], kinds[UNC],
               kinds["clearance"], dups, ourDups ) )

    for kk, n in sorted( missing.items(), key=str )[:12]:
        print( "    only KiCad  ", n, kk )

    for kk, n in sorted( extra.items(), key=str )[:12]:
        print( "    only Netloom", n, kk )

    for kk in named[:12]:
        print( "    rule name   ", on[kk], "not in", sorted( kn[kk] ), kk )

    return ok


def write_case( d, name, setup, rules, src ):
    os.makedirs( d, exist_ok=True )
    pcb = os.path.join( d, name + ".kicad_pcb" )
    shutil.copy( src, pcb )
    json.dump( project( name, setup ), open( os.path.join( d, name + ".kicad_pro" ), "w" ), indent=2 )

    if rules:
        open( os.path.join( d, name + ".kicad_dru" ), "w" ).write( "(version 1)\n" + rules + "\n" )

    return pcb


def pad_edges( kpcli, work ):
    """Pairs whose tracks end inside, right on (and 1 nm beside) and outside of the edges of their pads."""
    items, nets, n = [], [ '(net 0 "")' ], 0

    for shape in ( "rect", "roundrect (roundrect_rratio 0.25)", "oval", "circle" ):
        for angle in ( 0, 90 ):
            for dx, dy in ( ( 1, 0 ), ( -1, 0 ), ( 0, 1 ), ( 0, -1 ) ):
                for beyond in ( -0.1, -1e-6, 0, 1e-6, 0.1 ):
                    x0, y0 = 10 + 6 * ( n % 20 ), 10 + 6 * ( n // 20 )
                    w, h = ( 0.6, 0.6 ) if shape == "circle" else ( 1.5, 0.6 )
                    half = ( h if ( dy != 0 ) == ( angle == 0 ) else w ) / 2 + beyond

                    for k, pole in enumerate( "PN" ):
                        x, y = x0 + 2 * k * abs( dy ), y0 + 2 * k * abs( dx )
                        nets.append( f'(net {2 * n + k + 1} "E{n}_{pole}")' )
                        net = f'(net {2 * n + k + 1} "E{n}_{pole}")'
                        kind, _, rest = shape.partition( " " )
                        items.append( f'(footprint "t:P" (layer "F.Cu") (at {x} {y} {angle}) (attr smd) (pad "1" smd {kind} '
                                      f'(at 0 0 {angle}) (size {w} {h}) (layers "F.Cu") {rest} {net}))' )
                        items.append( f'(segment (start {x} {y}) (end {x + dx * half:.6f} {y + dy * half:.6f}) (width 0.2) '
                                      f'(layer "F.Cu") (net {2 * n + k + 1}))' )

                    n += 1

    pcb = os.path.join( work, "edges.kicad_pcb" )

    with open( pcb, "w", encoding="utf-8", newline="\n" ) as f:
        f.write( '(kicad_pcb (version 20241229) (generator "netloom_oracle") (general (thickness 1.6)) (paper "A4")\n'
                 '(layers (0 "F.Cu" signal) (2 "B.Cu" signal) (25 "Edge.Cuts" user))\n'
                 + "\n".join( nets + items ) + "\n)\n" )

    json.dump( project( "edges", ( None, 0.2, 0.0 ) ), open( pcb[:-10] + ".kicad_pro", "w" ) )
    open( pcb[:-10] + ".kicad_dru", "w" ).write( "(version 1)\n(rule a (condition \"A.inDiffPair('*')\") "
                                                 "(constraint diff_pair_gap (max 0.1mm)))\n" )
    subprocess.run( [ KICAD_CLI, "pcb", "drc", "--format", "json", "--severity-all", "-o", pcb + ".json", pcb ],
                    capture_output=True )
    report = json.load( open( pcb + ".json", encoding="utf-8" ) )
    found = lambda text: set( re.findall( r"\b(E\d+)_[PN]", text ) )
    theirs = found( json.dumps( [ v for v in report["violations"] if v["type"] == "diff_pair_gap_out_of_range" ] ) )
    out = subprocess.run( [ kpcli, "drc", pcb ], capture_output=True, text=True, encoding="utf-8" ).stdout
    mine = found( "\n".join( l for l in out.splitlines() if l.startswith( "diff_pair_gap_out_of_range" ) ) )
    print( f"pad edges: {n} pairs, KiCad {len( theirs )}, Netloom {len( mine )}, differ: {sorted( theirs ^ mine )}" )
    return theirs == mine


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument( "--kpcli", required=True )
    ap.add_argument( "--only" )
    ap.add_argument( "--keep" )
    ap.add_argument( "--fixture" )
    ap.add_argument( "--demos", action="store_true" )
    ap.add_argument( "--tight", action="store_true" )
    ap.add_argument( "--reuse", action="store_true", help="demos: keep KiCad's report from an earlier --keep run" )
    args = ap.parse_args()
    kpcli = os.path.abspath( args.kpcli )
    work = args.keep or tempfile.mkdtemp( prefix="dp_drc_" )
    os.makedirs( work, exist_ok=True )
    syn = os.path.join( work, "synthetic.kicad_pcb" )
    synthetic( syn )

    if args.fixture:
        name, setup, rules = next( c for c in CASES if c[0] == "fixture" )
        write_case( args.fixture, "pairs", setup, rules, syn )
        print( "fixture written to", args.fixture )

    failed = 0

    if not args.only or args.only == "edges":
        failed += not pad_edges( kpcli, work )

    for name, setup, rules in CASES:
        if args.only and args.only not in name:
            continue

        d = os.path.join( work, name )
        shutil.rmtree( d, ignore_errors=True )
        pcb = write_case( d, name, setup, rules, syn )
        names = sorted( re.findall( r'\(rule "([^"]+)"', rules ), key=len, reverse=True )
        k, kn, dups = kicad( pcb, names )
        o, on = ours( kpcli, pcb )
        failed += not compare( name, k, kn, o, on, dups )

    for demo in DEMOS if args.demos else []:
        name = os.path.basename( demo )

        if args.only and args.only not in name:
            continue

        d = os.path.join( work, "demo_" + name )
        pcb = os.path.join( d, name + ".kicad_pcb" )
        dru = os.path.join( d, name + ".kicad_dru" )
        reuse = args.reuse and os.path.exists( pcb + ".json" )

        if not reuse:
            shutil.rmtree( d, ignore_errors=True )
            os.makedirs( d )

            for ext in ( ".kicad_pcb", ".kicad_pro", ".kicad_dru" ):
                src = os.path.join( KICAD_DEMOS, demo + ext )

                if os.path.exists( src ):
                    shutil.copy( src, d )

        if args.tight and not reuse:
            with open( dru, "w", encoding="utf-8", newline="\n" ) as f:
                f.write( TIGHT )

        rules = open( dru, encoding="utf-8" ).read() if os.path.exists( dru ) else ""
        names = sorted( re.findall( r'\(rule\s+"?([^"\s)]+)', rules ), key=len, reverse=True )
        k, kn, dups = kicad( pcb, names, run=not reuse )
        o, on = ours( kpcli, pcb )
        failed += not compare( name, k, kn, o, on, dups, clearance=False )

    print( "%d case(s) differ" % failed if failed else "all cases agree" )

    if not args.keep:
        shutil.rmtree( work, ignore_errors=True )

    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit( main() )
