#!/usr/bin/env python3
# Netloom - PCB design for iPad
# Copyright (C) 2026 Fatih Yenigün
# SPDX-License-Identifier: GPL-3.0-or-later
"""YH1: push and shove (the pencil router pushing other nets' tracks aside) checked with KiCad 10.

Synthetic cases: boards built here with pcbnew, where a route between two pads runs next to other
nets' track runs (parallel, 45 degrees, around a corner, several deep) or where pushing must be
refused (a run crossing the route, a pad or via in the way, a locked run, a free end next to the
route, a stub joining the run in the middle). `kpcli edit ... shove` routes and commits; KiCad 10's
DRC then checks the saved board: no new clearance, short or crossing violations, and one
unconnected item less when the route commits (none less when it is refused). The number of pushed
runs is compared with what the case expects.

--demos: on KiCad's demo boards, pad-to-pad track runs are deleted (pcbnew) and drawn again with a
stroke shifted sideways, so that it comes close to neighbouring tracks. Every committed route must
leave KiCad's DRC with no new clearance, short or crossing violations and as many unconnected items
as the original board. The clearance given to the router is the largest net class clearance.

--classes N: N random boards whose nets have net classes of different clearances, track widths and
vias (and pads with a clearance of their own), half of them with custom rules for the sizes, drawn
with width 0 and clearance -1: everything from the rules; every other one without pushing. A route
the router finds no fault with must have none in KiCad's DRC, one it marks as too close must have
some, and the new tracks and vias are as wide as the rules say.

Run with KiCad's python.exe (pcbnew):

    "C:/Program Files/KiCad/10.0/bin/python.exe" tools/oracle/shove_check.py --kpcli build/kpcli \\
        [--demos] [--per 8] [--classes 60] [--seed 1] [--only NAME] [--keep DIR] [--fixture samples/calc/shove]
"""

import argparse
import collections
import json
import math
import os
import random
import re
import shutil
import subprocess
import sys
import tempfile

import wx

# pcbnew reports a missing font in a message box nobody sees, and LoadBoard waits for it
APP = wx.App( False )
wx.Log.SetActiveTarget( wx.LogStderr() )

import pcbnew  # noqa: E402

KICAD_CLI = os.environ.get( "KICAD_CLI", r"C:\Program Files\KiCad\10.0\bin\kicad-cli.exe" )
DEMOS_DIR = os.environ.get( "KICAD_DEMOS", r"C:\Program Files\KiCad\10.0\share\kicad\demos" )
DEMOS = [ "pic_programmer/pic_programmer.kicad_pcb", "video/video.kicad_pcb",
          "kit-dev-coldfire-xilinx_5213/kit-dev-coldfire-xilinx_5213.kicad_pcb", "StickHub/StickHub.kicad_pcb",
          "interf_u/interf_u.kicad_pcb" ]
BAD = ( "clearance", "shorting_items", "tracks_crossing" )
SIZES = ( "track_width", "via_diameter", "drill_out_of_range" )
W, CLR = 0.25, 0.2


# ---- synthetic boards ------------------------------------------------------------------------

class Builder:
    def __init__( self ):
        self.b = pcbnew.CreateEmptyBoard()
        self.b.SetCopperLayerCount( 2 )
        self.nets = {}

    def net( self, name ):
        if name not in self.nets:
            ni = pcbnew.NETINFO_ITEM( self.b, name )
            self.b.Add( ni )
            self.nets[name] = ni

        return self.nets[name]

    @staticmethod
    def P( x, y ):
        return pcbnew.VECTOR2I( pcbnew.FromMM( x ), pcbnew.FromMM( y ) )

    def run( self, net, pts, w=W, layer=pcbnew.F_Cu, locked=False ):
        for ( x0, y0 ), ( x1, y1 ) in zip( pts, pts[1:] ):
            t = pcbnew.PCB_TRACK( self.b )
            t.SetStart( self.P( x0, y0 ) )
            t.SetEnd( self.P( x1, y1 ) )
            t.SetWidth( pcbnew.FromMM( w ) )
            t.SetLayer( layer )
            t.SetNet( self.net( net ) )
            t.SetLocked( locked )
            self.b.Add( t )

    def via( self, net, x, y, size=0.6, drill=0.3 ):
        v = pcbnew.PCB_VIA( self.b )
        v.SetPosition( self.P( x, y ) )
        v.SetWidth( pcbnew.FromMM( size ) )
        v.SetDrill( pcbnew.FromMM( drill ) )
        v.SetNet( self.net( net ) )
        self.b.Add( v )

    def pad( self, net, x, y, ref, sx=1.0, sy=1.0, clearance=0 ):
        fp = pcbnew.FOOTPRINT( self.b )
        fp.SetReference( ref )
        fp.SetPosition( self.P( x, y ) )
        p = pcbnew.PAD( fp )
        p.SetAttribute( pcbnew.PAD_ATTRIB_SMD )
        p.SetShape( pcbnew.PAD_SHAPE_RECT )
        p.SetSize( pcbnew.VECTOR2I( pcbnew.FromMM( sx ), pcbnew.FromMM( sy ) ) )
        layers = pcbnew.LSET()

        for l in ( pcbnew.F_Cu, pcbnew.F_Mask, pcbnew.F_Paste ):
            layers.AddLayer( l )

        p.SetLayerSet( layers )
        p.SetNumber( "1" )
        p.SetPosition( self.P( x, y ) )
        p.SetNet( self.net( net ) )

        if clearance:
            p.SetLocalClearance( pcbnew.FromMM( clearance ) )

        fp.Add( p )
        self.b.Add( fp )

    def save( self, path, classes=None, patterns=None ):
        pcbnew.SaveBoard( path, self.b )
        pro = { "board": { "design_settings": { "rules": { "min_clearance": 0.0, "min_track_width": 0.0 } } },
                "meta": { "filename": os.path.basename( path )[:-10] + ".kicad_pro", "version": 3 },
                "net_settings": { "classes": [ { "name": "Default", "clearance": CLR, "track_width": W,
                                                 "via_diameter": 0.6, "via_drill": 0.3, "priority": 2147483647 } ],
                                  "meta": { "version": 4 } } }

        if classes:
            pro["net_settings"]["classes"] = classes
            pro["net_settings"]["netclass_patterns"] = patterns

        with open( path[:-10] + ".kicad_pro", "w" ) as f:
            json.dump( pro, f, indent=2 )


def run_b( g, y, net="B", **kw ):
    """A run parallel to the route (y = 10) between vias below it."""
    g.via( net, 5, 13 )
    g.via( net, 45, 13 )
    d = 13 - y
    g.run( net, [ ( 5, 13 ), ( 5 + d, y ), ( 45 - d, y ), ( 45, 13 ) ], **kw )


def case_parallel( g ):
    run_b( g, 10.3 )
    g.via( "C", 4, 15 )
    g.via( "C", 46, 15 )
    g.run( "C", [ ( 4, 15 ), ( 8.1, 10.9 ), ( 41.9, 10.9 ), ( 46, 15 ) ] )


def case_cascade( g ):
    case_parallel( g )
    g.via( "E", 3, 17 )
    g.via( "E", 47, 17 )
    g.run( "E", [ ( 3, 17 ), ( 8.7, 11.3 ), ( 41.3, 11.3 ), ( 47, 17 ) ] )


def case_short( g ):
    run_b( g, 10.2 )   # overlaps the route: pushing is the only way


def case_pad_in_way( g ):
    run_b( g, 10.2 )
    g.pad( "D", 25, 10.95, "U9", 0.4, 0.4 )


def case_via_in_way( g ):
    run_b( g, 10.2 )
    g.via( "D", 25, 11.0, 0.5, 0.25 )


def case_crossing( g ):
    g.via( "B", 25, 7 )
    g.via( "B", 25, 13 )
    g.run( "B", [ ( 25, 7 ), ( 25, 13 ) ] )


def case_locked( g ):
    run_b( g, 10.2, locked=True )


def case_free_end( g ):
    g.via( "B", 40, 13 )
    g.run( "B", [ ( 40, 13 ), ( 37.2, 10.2 ), ( 25, 10.2 ) ] )


def case_stub( g ):
    run_b( g, 10.2 )
    g.via( "B", 25, 14 )
    g.run( "B", [ ( 25, 10.2 ), ( 25, 14 ) ] )


def case_other_layer( g ):
    run_b( g, 10.2, layer=pcbnew.B_Cu )


def case_diagonal( g ):
    # the route runs from (2, 2) to (32, 32); B parallel 0.3 mm off it
    o = 0.3 * math.sqrt( 2 )
    g.via( "B", 12, 8 - o )
    g.via( "B", 30, 26 - o )
    g.run( "B", [ ( 12, 8 - o ), ( 8, 8 - o ), ( 26, 26 - o ), ( 30, 26 - o ) ] )


def case_corner( g ):
    # the route turns down at x = 40; B runs inside the corner
    g.via( "B", 5, 13 )
    g.via( "B", 37, 39.7 )
    g.run( "B", [ ( 5, 13 ), ( 7.7, 10.3 ), ( 39.4, 10.3 ), ( 39.7, 10.6 ), ( 39.7, 37 ), ( 37, 39.7 ) ] )


STRAIGHT = ( [ ( 2, 10 ), ( 48, 10 ) ], [ ( 2, 10 ), ( 48, 10 ) ] )
# name: (builder, pads, stroke, expected pushed runs (None: any), commits)
CASES = {
    "parallel": ( case_parallel, *STRAIGHT, 2, True ),
    "cascade": ( case_cascade, *STRAIGHT, 3, True ),
    "short": ( case_short, *STRAIGHT, 1, True ),
    "pad_in_way": ( case_pad_in_way, *STRAIGHT, 0, False ),
    "via_in_way": ( case_via_in_way, *STRAIGHT, 0, False ),
    "crossing": ( case_crossing, *STRAIGHT, 0, False ),
    "locked": ( case_locked, *STRAIGHT, 0, False ),
    "free_end": ( case_free_end, *STRAIGHT, 0, False ),
    "stub": ( case_stub, *STRAIGHT, 0, False ),
    "other_layer": ( case_other_layer, *STRAIGHT, 0, True ),
    "diagonal": ( case_diagonal, [ ( 2, 2 ), ( 32, 32 ) ], [ ( 2, 2 ), ( 32, 32 ) ], 1, True ),
    "corner": ( case_corner, [ ( 2, 10 ), ( 40, 40 ) ], [ ( 2, 10 ), ( 40, 10 ), ( 40, 40 ) ], None, True ),
}


# ---- KiCad and kpcli -------------------------------------------------------------------------

def kicad_drc( pcb, types=BAD ):
    rep = pcb + ".drc.json"
    # zones refilled: a fill computed around the old tracks is not the route's problem
    subprocess.run( [ KICAD_CLI, "pcb", "drc", "--format", "json", "--severity-all", "--all-track-errors", "--units",
                      "mm", "--refill-zones",
                      "--output", rep, pcb ], capture_output=True, cwd=os.path.dirname( pcb ) )

    with open( rep, encoding="utf-8" ) as f:
        d = json.load( f )

    bad = [ v for v in d["violations"] if not v.get( "excluded" ) and v["type"] in types ]
    return collections.Counter( v["type"] for v in bad ), bad, len( d.get( "unconnected_items", [] ) )


def shove( kpcli, src, dst, layer, stroke, width, clearance, push=True ):
    pts = [ f"{c:.6f}" for p in stroke for c in p ]
    op = [ "shove", layer, str( width ), str( clearance ) ] if push else [ "route", layer, str( width ) ]
    r = subprocess.run( [ kpcli, "edit", src, dst, *op, str( len( stroke ) ), *pts ], capture_output=True, text=True )
    m = re.search( r"pushed=(\d+)/(\d+)", r.stdout )
    committed = "commit: ok" in r.stdout
    return committed, int( m.group( 1 ) ) if m else -1, r.stdout


def segments_of( text ):
    ends = re.findall( r"\(segment\s+\(start ([-\d.]+) ([-\d.]+)\)\s+\(end ([-\d.]+) ([-\d.]+)\)", text )
    return { tuple( round( float( v ), 3 ) for v in e ) for e in ends }


def octilinear_pushed( out, known=frozenset() ):
    """Pushed pieces at other angles, without those the board already had (known, see segments_of)."""
    bad = 0

    for m in re.finditer( r"pushed \(([-\d.]+), ([-\d.]+)\) -> \(([-\d.]+), ([-\d.]+)\)", out ):
        x0, y0, x1, y1 = map( float, m.groups() )
        dx, dy = abs( x1 - x0 ), abs( y1 - y0 )
        old = any( tuple( round( v, 3 ) for v in e ) in known for e in ( ( x0, y0, x1, y1 ), ( x1, y1, x0, y0 ) ) )
        bad += not ( old or dx < 1e-4 or dy < 1e-4 or abs( dx - dy ) < 1e-4 )   # kpcli prints floats

    return bad


def describe( bad ):
    return "; ".join( v["type"] + ": " + v["description"] for v in bad[:4] )


# ---- synthetic -------------------------------------------------------------------------------

def synthetic( kpcli, work, only ):
    ok = total = 0

    for name, ( build, pads, stroke, want_pushed, want_commit ) in CASES.items():
        if only and name != only:
            continue

        total += 1
        g = Builder()
        g.pad( "A", *pads[0], "U1" )
        g.pad( "A", *pads[1], "U2" )
        build( g )
        src = os.path.join( work, name + ".kicad_pcb" )
        dst = os.path.join( work, name + "_out.kicad_pcb" )
        g.save( src )
        shutil.copy( src[:-10] + ".kicad_pro", dst[:-10] + ".kicad_pro" )
        committed, pushed, out = shove( kpcli, src, dst, "F.Cu", stroke, W, CLR )
        before, _, u0 = kicad_drc( src )
        problems = []

        if committed != want_commit:
            problems.append( f"commit {committed}, expected {want_commit}" )

        if want_pushed is not None and pushed != want_pushed:
            problems.append( f"pushed {pushed}, expected {want_pushed}" )

        if committed:
            after, bad, u1 = kicad_drc( dst )
            new = { k: after[k] - before[k] for k in BAD if after[k] > before[k] }

            if new:
                problems.append( f"new KiCad violations {new}: {describe( bad )}" )

            if u1 != u0 - 1:
                problems.append( f"unconnected {u0} -> {u1}, expected {u0 - 1}" )

            if octilinear_pushed( out ):
                problems.append( "pushed segments not at 0/45/90 degrees" )

        ok += not problems
        print( f"  {name:12s} pushed {pushed:2d} commit {int( committed )}  " +
               ( "ok" if not problems else "FAIL: " + "; ".join( problems ) ) )

        if problems:
            print( "    " + out.replace( "\n", "\n    " ).rstrip() )

    return ok, total


# ---- net classes ------------------------------------------------------------------------------

def class_board( rng, path ):
    """A random board; the class of the net to draw, the stroke, and does it end on another layer."""
    sizes = [ ( rng.choice( ( 0.1, 0.15, 0.2, 0.3, 0.45 ) ), rng.choice( ( 0.15, 0.2, 0.3, 0.5 ) ),
                rng.choice( ( ( 0.5, 0.3 ), ( 0.6, 0.3 ), ( 0.9, 0.5 ) ) ) ) for _ in range( 4 ) ]
    classes = [ { "name": "Default" if i == 0 else f"C{i}", "clearance": c, "track_width": w, "via_diameter": v[0],
                  "via_drill": v[1], "priority": 2147483647 if i == 0 else i } for i, ( c, w, v ) in enumerate( sizes ) ]
    patterns, of = [], {}

    def classed( net ):
        of[net] = rng.randrange( 4 )

        if of[net]:
            patterns.append( { "netclass": f"C{of[net]}", "pattern": net } )

        return classes[of[net]]

    g = Builder()
    mine = classed( "A" )
    g.pad( "A", 2, 10, "U1" )
    other_layer = rng.random() < 0.3

    if other_layer:
        g.run( "A", [ ( 48, 10 ), ( 48, 20 ) ], mine["track_width"], pcbnew.B_Cu )
    else:
        g.pad( "A", 48, 10, "U2" )

    # runs of other nets beside the route, on both sides
    for side in ( -1, 1 ):
        y = 10.0 + side * rng.uniform( 0.3, 1.2 )

        for k in range( rng.randrange( 1, 4 ) ):
            net = f"B{side + 1}{k}"
            c = classed( net )
            x0, x1 = rng.uniform( 6, 14 ), rng.uniform( 34, 44 )
            g.run( net, [ ( x0, y + side * 4 ), ( x0, y ), ( x1, y ), ( x1, y + side * 4 ) ], c["track_width"] )
            y += side * ( c["track_width"] + rng.uniform( 0.3, 1.0 ) )

    # and pads of other nets
    for k in range( rng.randrange( 0, 3 ) ):
        classed( f"P{k}" )
        g.pad( f"P{k}", rng.uniform( 16, 32 ), 10 + rng.choice( ( -1, 1 ) ) * rng.uniform( 0.7, 1.6 ), f"R{k}",
               0.8, 0.8, rng.choice( ( 0, 0, 0.05, 0.5 ) ) )

    g.save( path, classes, patterns )
    dru = path[:-10] + ".kicad_dru"

    if os.path.exists( dru ):
        os.remove( dru )

    # custom rules: limits the class sizes may break, and the size to draw with (of the last rule that says one)
    if rng.random() < 0.5:
        width, via = rng.choice( ( 0.18, 0.25, 0.35 ) ), rng.choice( ( 0.7, 0.8 ) )
        text = "(version 1)\n"
        text += f"(rule first (condition \"A.NetName == 'A'\") (constraint track_width (opt 0.6mm)))\n"
        text += ( f"(rule width (layer F.Cu) (condition \"A.NetName == 'A'\") (constraint track_width "
                  f"(min {width - 0.02:.2f}mm) (opt {width}mm) (max {width + 0.02:.2f}mm)))\n" )
        text += f"(rule other (condition \"A.NetName == 'B*'\") (constraint track_width (opt 0.9mm)))\n"
        text += ( f"(rule via (condition \"A.Type == 'Via' && A.NetName == 'A'\") (constraint via_diameter "
                  f"(min {via - 0.02:.2f}mm) (opt {via}mm)) (constraint hole_size (opt 0.35mm) (max 0.4mm)))\n" )
        text += f"(rule last (condition \"A.NetName == 'A'\") (constraint track_width (max {width + 0.01:.2f}mm)))\n"
        mine = { **mine, "track_width": width, "via_diameter": via, "via_drill": 0.35 }

        with open( dru, "w", encoding="utf-8" ) as f:
            f.write( text )

    bend = rng.uniform( -0.6, 0.6 )
    return mine, [ ( 2, 10 ), ( 15, 10 ), ( 20, 10 + bend ), ( 30, 10 + bend ), ( 35, 10 ), ( 48, 10 ) ], other_layer


def class_case( kpcli, work, name, push, mine, stroke, other_layer ):
    src, dst = os.path.join( work, name + ".kicad_pcb" ), os.path.join( work, name + "_out.kicad_pcb" )
    shutil.copy( src[:-10] + ".kicad_pro", dst[:-10] + ".kicad_pro" )

    if os.path.exists( dst[:-10] + ".kicad_dru" ):
        os.remove( dst[:-10] + ".kicad_dru" )

    if os.path.exists( src[:-10] + ".kicad_dru" ):
        shutil.copy( src[:-10] + ".kicad_dru", dst[:-10] + ".kicad_dru" )

    committed, pushed, out = shove( kpcli, src, dst, "F.Cu", stroke, 0, -1, push )

    if not committed:
        return "refused", []

    close = "close=1" in out
    old, new = ( set( re.findall( r'\(uuid "([^"]+)"\)', open( p, encoding="utf-8" ).read() ) ) for p in ( src, dst ) )
    before, bad0, u0 = kicad_drc( src, BAD + SIZES )
    after, bad, u1 = kicad_drc( dst, BAD + SIZES )
    known = { frozenset( i["uuid"] for i in v["items"] ) for v in bad0 }
    fresh = [ v for v in bad if frozenset( i["uuid"] for i in v["items"] ) not in known
              and any( i["uuid"] not in old for i in v["items"] ) ]
    sizes = [ v for v in fresh if v["type"] in SIZES ]
    fresh = [ v for v in fresh if v["type"] not in SIZES ]
    problems = [ f"KiCad does not take the sizes: {describe( sizes )}" ] if sizes else []

    if fresh and not close:
        problems.append( f"KiCad finds {len( fresh )} the router did not: {describe( fresh )}" )

    if close and not fresh:
        problems.append( "the router says too close, KiCad does not" )

    if u1 != u0 - 1:
        problems.append( f"unconnected {u0} -> {u1}, expected {u0 - 1}" )

    text = open( dst, encoding="utf-8" ).read()
    fresh_items = [ m for m in re.findall( r"\n\t\((segment|via)\n(.*?)\n\t\)", text, re.S )
                    if re.search( r'uuid "([^"]+)"', m[1] ).group( 1 ) not in old and '(net "A")' in m[1] ]

    for kind, body in fresh_items:
        size = float( re.search( r"\((?:width|size) ([\d.]+)\)", body ).group( 1 ) )
        want = mine["track_width"] if kind == "segment" else mine["via_diameter"]

        if abs( size - want ) > 1e-6:
            problems.append( f"new {kind} is {size}, the rules say {want}" )

        if kind == "via" and f'(drill {mine["via_drill"]:g})' not in body:
            problems.append( f"the new via's hole is not {mine['via_drill']}" )

    if other_layer and not any( k == "via" for k, _ in fresh_items ):
        problems.append( "no via to the other layer" )

    return ( "too close" if close else f"clean{' pushed' if pushed > 0 else ''}" ), problems


def with_classes( kpcli, work, count, seed ):
    from concurrent.futures import ThreadPoolExecutor

    rng = random.Random( seed )
    cases = []

    for k in range( count ):
        name = f"class_{seed}_{k}"
        cases.append( ( name, k % 2 == 0, *class_board( rng, os.path.join( work, name + ".kicad_pcb" ) ) ) )

    stats = collections.Counter()

    with ThreadPoolExecutor( 4 ) as pool:
        for case, ( kind, problems ) in zip( cases, pool.map( lambda c: class_case( kpcli, work, *c ), cases ) ):
            stats[kind] += 1

            if problems:
                stats["bad"] += 1
                print( f"  {case[0]}: {'; '.join( problems )}" )

    return stats


# ---- demo boards -----------------------------------------------------------------------------

def runs_between_pads( b ):
    """Track runs on an outer layer from one pad to another: inner joints join two segments."""
    tracks = [ t for t in b.GetTracks() if t.Type() == pcbnew.PCB_TRACE_T ]
    ends = collections.defaultdict( list )

    for t in tracks:
        ends[( t.GetStart().x, t.GetStart().y, t.GetLayer() )].append( t )
        ends[( t.GetEnd().x, t.GetEnd().y, t.GetLayer() )].append( t )

    vias = { ( v.GetPosition().x, v.GetPosition().y ) for v in b.GetTracks() if v.Type() == pcbnew.PCB_VIA_T }
    pads = list( b.GetPads() )

    def pad_at( p, layer, net ):
        for pd in pads:
            if pd.GetNetCode() == net and pd.IsOnLayer( layer ) and pd.HitTest( p ):
                return pd

        return None

    seen, runs = set(), []

    for t in tracks:
        if t.m_Uuid.AsString() in seen or t.GetLayer() not in ( pcbnew.F_Cu, pcbnew.B_Cu ) or t.IsLocked():
            continue

        chain, pts = [ t ], [ t.GetStart(), t.GetEnd() ]
        ok = True

        for forward in ( True, False ):
            cur, p = t, ( t.GetEnd() if forward else t.GetStart() )

            while True:
                k = ( p.x, p.y, t.GetLayer() )
                others = [ o for o in ends[k] if o is not cur and o.m_Uuid != cur.m_Uuid ]

                if len( ends[k] ) != 2 or ( p.x, p.y ) in vias or pad_at( p, t.GetLayer(), t.GetNetCode() ):
                    break

                n = others[0]

                if n.GetNetCode() != t.GetNetCode() or n.GetWidth() != t.GetWidth() or n.m_Uuid == t.m_Uuid:
                    ok = False
                    break

                far = n.GetEnd() if ( n.GetStart().x, n.GetStart().y ) == ( p.x, p.y ) else n.GetStart()

                if forward:
                    chain.append( n )
                    pts.append( far )
                else:
                    chain.insert( 0, n )
                    pts.insert( 0, far )

                cur, p = n, far

        for c in chain:
            seen.add( c.m_Uuid.AsString() )

        if not ok:
            continue

        a = pad_at( pts[0], t.GetLayer(), t.GetNetCode() )
        z = pad_at( pts[-1], t.GetLayer(), t.GetNetCode() )

        if a and z and a.m_Uuid != z.m_Uuid and len( chain ) >= 2:
            centre = lambda pd: ( pcbnew.ToMM( pd.GetPosition().x ), pcbnew.ToMM( pd.GetPosition().y ) )
            layer = "F.Cu" if t.GetLayer() == pcbnew.F_Cu else "B.Cu"
            # plain values: the board these items belong to is not kept
            runs.append( ( { c.m_Uuid.AsString() for c in chain }, len( chain ), pcbnew.ToMM( t.GetWidth() ), layer,
                           [ ( pcbnew.ToMM( q.x ), pcbnew.ToMM( q.y ) ) for q in pts ], centre( a ), centre( z ) ) )

    return runs


def without_segments( text, ids ):
    """The board file without the (segment ...) items whose uuid is in ids (pcbnew does not survive
    removing tracks and loading the next copy in one process)."""
    out, pos = [], 0

    for m in re.finditer( r"\n[ \t]*\(segment\b", text ):
        if m.start() < pos:
            continue

        depth, i = 0, m.start() + 1

        while True:
            c = text[i]
            depth += c == "("
            depth -= c == ")"
            i += 1

            if c == ")" and depth == 0:
                break

        u = re.search( r'\(uuid "([^"]+)"\)', text[m.start():i] )

        if u and u.group( 1 ) in ids:
            out.append( text[pos:m.start()] )
            pos = i

    out.append( text[pos:] )
    return "".join( out )


def shifted_stroke( rng, pts, a, z ):
    """The run's corners shifted sideways by up to 0.35 mm, ends on the pad centres."""
    out = [ a ]
    off = rng.choice( ( -1, 1 ) ) * rng.uniform( 0.15, 0.35 )

    for i in range( 1, len( pts ) - 1 ):
        ( x0, y0 ), ( x1, y1 ), ( x2, y2 ) = pts[i - 1], pts[i], pts[i + 1]
        nx, ny = -( y2 - y0 ), x2 - x0
        l = math.hypot( nx, ny ) or 1
        out.append( ( x1 + off * nx / l, y1 + off * ny / l ) )

    out.append( z )
    return out


def max_clearance( pcb ):
    pro = pcb[:-10] + ".kicad_pro"
    best = 0.2

    if os.path.exists( pro ):
        with open( pro, encoding="utf-8" ) as f:
            for c in json.load( f ).get( "net_settings", {} ).get( "classes", [] ):
                best = max( best, c.get( "clearance", 0 ) or 0 )

    return best


def demos( kpcli, work, per, seed, only ):
    rng = random.Random( seed )
    stats = collections.Counter()

    for rel in DEMOS:
        name = os.path.splitext( os.path.basename( rel ) )[0]

        if only and name != only:
            continue

        d = os.path.join( work, name )
        shutil.copytree( os.path.dirname( os.path.join( DEMOS_DIR, rel ) ), d, dirs_exist_ok=True )
        orig = os.path.join( d, os.path.basename( rel ) )
        clr = max_clearance( orig )
        before, _, u0 = kicad_drc( orig )
        b = pcbnew.LoadBoard( orig )
        runs = runs_between_pads( b )
        rng.shuffle( runs )
        print( f"  {name}: {len( runs )} pad-to-pad runs, clearance {clr}, "
               f"KiCad before: {dict( before )} unconnected {u0}" )

        with open( orig, encoding="utf-8" ) as f:
            text = f.read()

        for k, ( ids, segs, width, layer, pts, a, z ) in enumerate( runs[:per] ):
            cut = os.path.join( d, f"{name}_cut{k}.kicad_pcb" )
            out = os.path.join( d, f"{name}_shove{k}.kicad_pcb" )

            with open( cut, "w", encoding="utf-8" ) as f:
                f.write( without_segments( text, ids ) )

            for p in ( cut, out ):
                shutil.copy( orig[:-10] + ".kicad_pro", p[:-10] + ".kicad_pro" )

                if os.path.exists( orig[:-10] + ".kicad_dru" ):
                    shutil.copy( orig[:-10] + ".kicad_dru", p[:-10] + ".kicad_dru" )

            stroke = shifted_stroke( rng, pts, a, z )
            committed, pushed, log = shove( kpcli, cut, out, layer, stroke, width, clr )
            stats["routes"] += 1

            with open( out[:-10] + ".log", "w", encoding="utf-8" ) as f:
                f.write( " ".join( f"{c:.6f}" for p in stroke for c in p ) + "\n" + log )

            msg = re.search( r"msg='([^']*)'", log )
            err = re.search( r"commit: \S+ ?(.*)", log )
            why = ( msg.group( 1 ) if msg else "" ) or ( err.group( 1 ).strip() if err else "?" )

            if pushed < 0:
                print( log )
                raise SystemExit( "kpcli did not route" )

            if not committed:
                stats["refused"] += 1
                print( f"    run {k} ({layer}, {segs} segs): refused, {why}" )
                continue

            stats["committed"] += 1
            stats["pushed runs"] += pushed
            stats["with pushing"] += pushed > 0
            after, bad, u1 = kicad_drc( out )
            problems = []
            # the router commits a route that is too close to something it may not push (it says
            # so: close=1); KiCad's violations on the route's own net are that warning
            net = re.search( r" net=(\S+)", log ).group( 1 )
            warned = re.search( r" close=1", log ) is not None
            mine = lambda v: any( f"[{net}]" in i.get( "description", "" ) for i in v["items"] )
            others = [ v for v in bad if not ( warned and mine( v ) ) ]

            if len( others ) > sum( before.values() ):
                problems.append( f"new KiCad violations: {describe( others )}" )

            if u1 > u0:
                problems.append( f"unconnected {u0} -> {u1}" )

            if octilinear_pushed( log, segments_of( text ) ):
                problems.append( "pushed segments not at 0/45/90 degrees" )

            stats["warned"] += warned
            stats["bad" if problems else "clean"] += 1
            print( f"    run {k} ({layer}, {segs} segs): pushed {pushed}, unconnected {u1}" +
                   ( f", router warned ({why})" if warned else "" ) + "  " +
                   ( "ok" if not problems else "FAIL: " + "; ".join( problems ) ) )

    return stats


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument( "--kpcli", required=True )
    ap.add_argument( "--demos", action="store_true" )
    ap.add_argument( "--per", type=int, default=8 )
    ap.add_argument( "--classes", type=int, default=0 )
    ap.add_argument( "--seed", type=int, default=1 )
    ap.add_argument( "--only" )
    ap.add_argument( "--keep" )
    ap.add_argument( "--fixture", help="write the ctest boards (cascade, pad_in_way, classes) into this folder" )
    a = ap.parse_args()

    if a.fixture:
        os.makedirs( a.fixture, exist_ok=True )

        for name in ( "cascade", "pad_in_way" ):
            build, pads, *_ = CASES[name]
            g = Builder()
            g.pad( "A", *pads[0], "U1" )
            g.pad( "A", *pads[1], "U2" )
            build( g )
            g.save( os.path.join( a.fixture, name + ".kicad_pcb" ) )

        # A goes to the other layer, 0.3 mm beside a net that keeps 0.5 mm
        g = Builder()
        g.pad( "A", 2, 10, "U1" )
        g.run( "A", [ ( 48, 10 ), ( 48, 20 ) ], 0.4, pcbnew.B_Cu )
        g.run( "B", [ ( 10, 14 ), ( 10, 10.6 ), ( 40, 10.6 ), ( 40, 14 ) ], 0.2 )
        size = { "via_diameter": 0.6, "via_drill": 0.3 }
        g.save( os.path.join( a.fixture, "classes.kicad_pcb" ),
                [ { "name": "Default", "clearance": 0.2, "track_width": 0.2, "priority": 2147483647, **size },
                  { "name": "Wide", "clearance": 0.15, "track_width": 0.4, "via_diameter": 0.9, "via_drill": 0.5,
                    "priority": 1 },
                  { "name": "Far", "clearance": 0.5, "track_width": 0.2, "priority": 2, **size } ],
                [ { "netclass": "Wide", "pattern": "A" }, { "netclass": "Far", "pattern": "B" } ] )
        print( "fixture written to", a.fixture )
        return
    kpcli = os.path.abspath( a.kpcli )
    work = a.keep or tempfile.mkdtemp( prefix="shove_" )
    os.makedirs( work, exist_ok=True )
    failed = False

    if a.classes:
        s = with_classes( kpcli, work, a.classes, a.seed )
        print( f"net classes: {a.classes} boards, " + ", ".join( f"{k} {v}" for k, v in sorted( s.items() ) ) )
        failed = s["bad"] > 0
    elif not a.demos:
        print( "synthetic cases:" )
        ok, total = synthetic( kpcli, work, a.only )
        print( f"synthetic: {ok}/{total} as expected" )
        failed = ok != total
    else:
        print( "demo boards:" )
        s = demos( kpcli, work, a.per, a.seed, a.only )
        print( "demos: " + ", ".join( f"{k} {v}" for k, v in sorted( s.items() ) ) )
        failed = s["bad"] > 0

    if not a.keep:
        shutil.rmtree( work, ignore_errors=True )

    sys.exit( 1 if failed else 0 )


if __name__ == "__main__":
    main()
