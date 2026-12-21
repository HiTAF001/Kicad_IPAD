#!/usr/bin/env python3
# Netloom - PCB design for iPad
# Copyright (C) 2026 Fatih Yenigün
# SPDX-License-Identifier: GPL-3.0-or-later
"""
Board text oracle (docs/board-text.md): KiCad 10 reads what the text says.

For each board text: `kpcli boardtext` converts it, pcbnew loads the result, and every element
of the text is compared with what KiCad sees: footprints (reference, library id, position,
angle, side, value, fields, locked, the net of every pad), tracks (start, end, width, layer,
net), vias (position, size, drill, layers, net), zones (net, layers, outline, priority,
clearance, minimum width, pad connection, thermal gap and spoke) and the board outline, to
1 nm (angles to 1e-6 degree). Then pcbnew saves the board, loads it again and the comparison
is repeated. Last, both DRCs (kicad-cli pcb drc and kpcli drc) run and their counts are shown.

Run with KiCad's python:
  "C:\\Program Files\\KiCad\\10.0\\bin\\python.exe" tools/oracle/board_text_check.py
      --kpcli <kpcli> --fp-dir samples/calc/boardtext/lib samples/calc/boardtext/good/*.nlboard
"""
import argparse
import decimal
import glob
import json
import os
import re
import subprocess
import sys
import tempfile

try:   # KiCad's log messages (e.g. a missing font) would open a modal window and stall LoadBoard
    import wx
    _app = wx.App( False ) if not wx.GetApp() else None
    wx.Log.SetActiveTarget( wx.LogStderr() )
except Exception:
    pass

import pcbnew

KICAD_CLI = os.environ.get( "KICAD_CLI", r"C:\Program Files\KiCad\10.0\bin\kicad-cli.exe" )
TOKEN = re.compile( r'\s*(?:(;[^\n]*)|(\()|(\))|"((?:[^"\\]|\\.)*)"|([^\s()"]+))' )


class Str( str ):
    """A quoted string of the text (keywords and numbers stay plain str)."""


def parse( text ):
    """The text as nested lists; quoted strings are Str."""
    stack, pos = [ [] ], 0

    while pos < len( text ):
        m = TOKEN.match( text, pos )

        if not m or m.end() == pos:
            break

        pos = m.end()

        if m.group( 1 ) is not None:
            continue

        if m.group( 2 ):
            stack.append( [] )
        elif m.group( 3 ):
            done = stack.pop()
            stack[-1].append( done )
        elif m.group( 4 ) is not None:
            s = m.group( 4 ).replace( '\\n', '\n' ).replace( '\\"', '"' ).replace( '\\\\', '\\' )
            stack[-1].append( Str( s ) )
        else:
            stack[-1].append( m.group( 5 ) )

    return stack[0][0]


def nm( v ):
    return int( decimal.Decimal( v ) * 1000000 )


def deg( v ):
    """Angle in micro-degrees, normalised to [0, 360) like KiCad."""
    return int( decimal.Decimal( v ) * 1000000 ) % 360000000


def kids( node, key ):
    return [ c for c in node[1:] if isinstance( c, list ) and c and c[0] == key ]


def kid( node, key ):
    k = kids( node, key )
    return k[0] if k else None


def expected( tree ):
    """What the text describes, in KiCad's terms."""
    e = { "fp": {}, "tracks": [], "vias": [], "zones": [], "outline": None }

    for fp in kids( tree, "footprint" ):
        at = kid( fp, "at" )
        side = kid( fp, "side" )
        value = kid( fp, "value" )
        locked = kid( fp, "locked" )
        pads = {}

        for p in kids( fp, "pad" ):
            pads[ str( p[1] ) ] = str( p[2] )

        e["fp"][ str( fp[1] ) ] = {
            "fpid": str( fp[2] ), "pos": ( nm( at[1] ), nm( at[2] ) ),
            "angle": deg( at[3] ) if len( at ) > 3 else 0,
            "back": bool( side and side[1] == "back" ), "value": str( value[1] ) if value else None,
            "fields": { str( f[1] ): str( f[2] ) for f in kids( fp, "field" ) },
            "locked": bool( locked and locked[1] == "yes" ), "pads": pads }

    for t in kids( tree, "track" ):
        pts = [ ( nm( p[1] ), nm( p[2] ) ) for p in kids( t, "xy" ) ]

        for a, b in zip( pts, pts[1:] ):
            e["tracks"].append( ( a, b, nm( t[2] ), str( t[1] ), str( t[3] ) ) )

    for v in kids( tree, "via" ):
        layers = kid( v, "layers" )
        e["vias"].append( ( ( nm( v[1] ), nm( v[2] ) ), nm( v[3] ), nm( v[4] ), str( v[5] ),
                            ( str( layers[1] ), str( layers[2] ) ) if layers else None ) )

    for z in kids( tree, "zone" ):
        opt = lambda k, d: ( kid( z, k )[1] if kid( z, k ) else d )
        e["zones"].append( {
            "net": str( z[1] ), "layers": sorted( str( l ) for l in kid( z, "layers" )[1:] ),
            "outline": [ ( nm( p[1] ), nm( p[2] ) ) for p in kids( kid( z, "polygon" ), "xy" ) ],
            "priority": int( opt( "priority", "0" ) ), "clearance": nm( opt( "clearance", "0.5" ) ),
            "min_width": nm( opt( "min_width", "0.25" ) ), "connect": opt( "connect", "thermal" ),
            "gap": nm( opt( "thermal_gap", "0.5" ) ), "spoke": nm( opt( "thermal_spoke", "0.5" ) ) } )

    o = kid( tree, "outline" )[1]

    if o[0] == "rect":
        x0, y0, x1, y1 = ( nm( v ) for v in o[1:5] )
        e["outline"] = [ ( x0, y0 ), ( x1, y0 ), ( x1, y1 ), ( x0, y1 ) ]
    else:
        e["outline"] = [ ( nm( p[1] ), nm( p[2] ) ) for p in kids( o, "xy" ) ]

    return e


def vec( v ):
    return ( int( v.x ), int( v.y ) )


def same_ring( a, b ):
    """Same closed polygon, whatever the start point and direction."""
    if len( a ) != len( b ) or not a:
        return False

    for ring in ( b, b[::-1] ):
        for s in range( len( ring ) ):
            if ring[s:] + ring[:s] == a:
                return True

    return False


CONNECT = { "thermal": pcbnew.ZONE_CONNECTION_THERMAL, "solid": pcbnew.ZONE_CONNECTION_FULL,
            "none": pcbnew.ZONE_CONNECTION_NONE, "thermal_pth": pcbnew.ZONE_CONNECTION_THT_THERMAL }


def outline_points( board ):
    """Corners of the Edge.Cuts outline: a rectangle, a polygon or a closed chain of segments."""
    pts = []

    for d in board.GetDrawings():
        if d.GetLayer() != pcbnew.Edge_Cuts:
            continue

        if d.GetShape() == pcbnew.SHAPE_T_RECT:
            s, t = vec( d.GetStart() ), vec( d.GetEnd() )
            return [ ( s[0], s[1] ), ( t[0], s[1] ), ( t[0], t[1] ), ( s[0], t[1] ) ]

        if d.GetShape() == pcbnew.SHAPE_T_POLY:
            ch = d.GetPolyShape().Outline( 0 )
            return [ vec( ch.CPoint( i ) ) for i in range( ch.PointCount() ) ]

        pts.append( vec( d.GetStart() ) )

    return pts


def compare( board, e ):
    """Differences between the board KiCad loaded and the text; (items compared, messages)."""
    diffs, count = [], 0
    fps = { f.GetReference(): f for f in board.GetFootprints() }

    if set( fps ) != set( e["fp"] ):
        diffs.append( "footprints %s vs %s" % ( sorted( fps ), sorted( e["fp"] ) ) )

    for ref, want in e["fp"].items():
        f = fps.get( ref )

        if not f:
            continue

        count += 1
        got = { "fpid": f.GetFPIDAsString(), "pos": vec( f.GetPosition() ),
                "angle": round( f.GetOrientation().AsDegrees() * 1000000 ) % 360000000,
                "back": f.IsFlipped(), "locked": f.IsLocked() }

        for k in got:
            if got[k] != want[k]:
                diffs.append( "%s %s: %s, text %s" % ( ref, k, got[k], want[k] ) )

        if want["value"] is not None and f.GetValue() != want["value"]:
            diffs.append( "%s value: %r, text %r" % ( ref, f.GetValue(), want["value"] ) )

        for name, v in want["fields"].items():
            text = { fl.GetName(): fl.GetText() for fl in f.GetFields() }.get( name )

            if text != v:
                diffs.append( "%s field %s: %r, text %r" % ( ref, name, text, v ) )

        for p in f.Pads():
            num = p.GetNumber()
            net = want["pads"].get( num, "" )

            if num == "":
                continue

            count += 1

            if p.GetNetname() != net:
                diffs.append( "%s pad %s net %r, text %r" % ( ref, num, p.GetNetname(), net ) )

    tracks, vias = [], []

    for t in board.GetTracks():
        if t.GetClass() == "PCB_VIA":
            top, bottom = t.TopLayer(), t.BottomLayer()
            vias.append( ( vec( t.GetPosition() ), t.GetWidth( top ), t.GetDrillValue(), t.GetNetname(),
                           ( board.GetLayerName( top ), board.GetLayerName( bottom ) ) ) )
        else:
            tracks.append( ( vec( t.GetStart() ), vec( t.GetEnd() ), t.GetWidth(),
                             board.GetLayerName( t.GetLayer() ), t.GetNetname() ) )

    outer = ( board.GetLayerName( pcbnew.F_Cu ), board.GetLayerName( pcbnew.B_Cu ) )
    want_vias = [ v[:4] + ( v[4] or outer, ) for v in e["vias"] ]
    count += len( e["tracks"] ) + len( want_vias )

    if sorted( tracks ) != sorted( e["tracks"] ):
        diffs.append( "tracks differ: only KiCad %s, only text %s"
                      % ( sorted( set( tracks ) - set( e["tracks"] ) )[:3], sorted( set( e["tracks"] ) - set( tracks ) )[:3] ) )

    if sorted( vias ) != sorted( want_vias ):
        diffs.append( "vias differ: KiCad %s, text %s" % ( sorted( vias )[:3], sorted( want_vias )[:3] ) )

    zones = [ z for z in board.Zones() if not z.GetIsRuleArea() ]

    if len( zones ) != len( e["zones"] ):
        diffs.append( "zones: %d, text %d" % ( len( zones ), len( e["zones"] ) ) )

    for want in e["zones"]:
        count += 1
        match = None

        for z in zones:
            ch = z.Outline().Outline( 0 )
            ring = [ vec( ch.CPoint( i ) ) for i in range( ch.PointCount() ) ]

            if z.GetNetname() == want["net"] and same_ring( ring, want["outline"] ):
                match = z

        if not match:
            diffs.append( "zone %s %s: no zone with this net and outline" % ( want["net"], want["outline"][:2] ) )
            continue

        got = { "layers": sorted( board.GetLayerName( l ) for l in match.GetLayerSet().Seq() ),
                "priority": match.GetAssignedPriority(), "clearance": match.GetLocalClearance().value_or( -1 )
                if hasattr( match.GetLocalClearance(), "value_or" ) else match.GetLocalClearance(),
                "min_width": match.GetMinThickness(), "gap": match.GetThermalReliefGap(),
                "spoke": match.GetThermalReliefSpokeWidth() }

        for k, v in got.items():
            if v != want[k]:
                diffs.append( "zone %s %s: %s, text %s" % ( want["net"], k, v, want[k] ) )

        if match.GetPadConnection() != CONNECT[ want["connect"] ]:
            diffs.append( "zone %s connect: %s, text %s" % ( want["net"], match.GetPadConnection(), want["connect"] ) )

    count += 1

    if not same_ring( outline_points( board ), e["outline"] ):
        diffs.append( "outline: %s, text %s" % ( outline_points( board ), e["outline"] ) )

    return count, diffs


def drc_counts( kpcli, pcb, work ):
    rep = os.path.join( work, "drc.json" )
    subprocess.run( [ KICAD_CLI, "pcb", "drc", "--format", "json", "--severity-all", "--units", "mm", "--output", rep, pcb ],
                    capture_output=True )

    with open( rep, encoding="utf-8" ) as f:
        r = json.load( f )

    kicad = ( len( r.get( "violations", [] ) ), len( r.get( "unconnected_items", [] ) ) )
    out = subprocess.run( [ kpcli, "drc", pcb ], capture_output=True, text=True, encoding="utf-8" ).stdout
    m = re.search( r"errors=(\d+) warnings=(\d+)", out )
    return kicad, ( int( m.group( 1 ) ), int( m.group( 2 ) ) ) if m else None


def check( path, args, work ):
    name = os.path.splitext( os.path.basename( path ) )[0]
    pcb = os.path.join( work, name + ".kicad_pcb" )
    cmd = [ args.kpcli, "boardtext", path, pcb ]

    for d in args.fp_dir:
        cmd += [ "--fp-dir", d ]

    r = subprocess.run( cmd, capture_output=True, text=True, encoding="utf-8" )

    if r.returncode != 0:
        print( "%-24s conversion failed\n%s" % ( name, r.stdout + r.stderr ) )
        return False

    with open( path, encoding="utf-8" ) as f:
        want = expected( parse( f.read() ) )

    n, diffs = compare( pcbnew.LoadBoard( pcb ), want )
    saved = os.path.join( work, name + "_saved.kicad_pcb" )
    pcbnew.SaveBoard( saved, pcbnew.LoadBoard( pcb ) )
    n2, diffs2 = compare( pcbnew.LoadBoard( saved ), want )
    kicad, own = drc_counts( args.kpcli, pcb, work )
    print( "%-24s %4d items, %d differences, after KiCad save %d; DRC KiCad %d violations %d unconnected, "
           "Netloom %s" % ( name, n, len( diffs ), len( diffs2 ), kicad[0], kicad[1],
                            "%d errors %d warnings" % own if own else "?" ) )

    for d in ( diffs + [ "after save: " + d for d in diffs2 ] )[:20]:
        print( "    " + d )

    return not diffs and not diffs2


def main():
    ap = argparse.ArgumentParser( description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter )
    ap.add_argument( "--kpcli", required=True )
    ap.add_argument( "--fp-dir", action="append", default=[] )
    ap.add_argument( "texts", nargs="+" )
    args = ap.parse_args()
    paths = [ p for t in args.texts for p in sorted( glob.glob( t ) ) ]
    work = tempfile.mkdtemp( prefix="boardtext_oracle_" )
    ok = all( [ check( p, args, work ) for p in paths ] )
    print( "board text oracle: %d files, %s" % ( len( paths ), "all as the text says" if ok else "DIFFERENCES" ) )
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit( main() )
