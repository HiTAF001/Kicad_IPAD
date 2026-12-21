#!/usr/bin/env python3
"""Checks Netloom's zone editing (kpcli edit ops zone / zoneset / zoneoutline) against KiCad 10.

For every case kpcli edits a board, then pcbnew loads the result and the zone settings it reads
(net, layers, name, priority, clearance, minimum width, pad connection, thermal gap and spoke,
island removal, hatch, corner smoothing, outline, filled or not) must be the ones that were asked
for. The rest of the file must stay byte for byte: an added zone is only an insertion before the
board's last parenthesis, an edited zone changes only the text of that zone.

Boards: samples/calc/zones/planes.kicad_pcb (KiCad 10 file, nets by name) and KiCad's ecc83-pp
demo (KiCad 9 file, net numbers), also with its version number set to KiCad 8, 7 and 6 so that
the older ways of writing a zone are read by KiCad 10's version dependent parser.

Run with KiCad's python.exe:
  "C:/Program Files/KiCad/10.0/bin/python.exe" tools/oracle/zone_edit_check.py --kpcli build/kpcli
"""
import argparse
import os
import re
import subprocess
import sys
import tempfile

import wx

APP = wx.App( False )
wx.Log.SetActiveTarget( wx.LogStderr() )
import pcbnew  # noqa: E402

ROOT = os.path.dirname( os.path.dirname( os.path.dirname( os.path.abspath( __file__ ) ) ) )
DEMOS = os.path.join( os.path.dirname( os.path.dirname( sys.executable ) ), "share", "kicad", "demos" )

DEFAULTS = dict( name="", priority=0, clearance=0.5, min=0.25, connect="thermal", thermal_gap=0.5,
                 thermal_width=0.5, islands="always", island_area=10.0, hatch=0, hatch_thickness=1.0,
                 hatch_gap=1.5, hatch_angle=0.0, smoothing="none", radius=0.0 )
CONNECT = { pcbnew.ZONE_CONNECTION_THERMAL: "thermal", pcbnew.ZONE_CONNECTION_FULL: "solid",
            pcbnew.ZONE_CONNECTION_NONE: "none", pcbnew.ZONE_CONNECTION_THT_THERMAL: "tht" }
ISLANDS = { pcbnew.ISLAND_REMOVAL_MODE_ALWAYS: "always", pcbnew.ISLAND_REMOVAL_MODE_NEVER: "never",
            pcbnew.ISLAND_REMOVAL_MODE_AREA: "area" }
SMOOTHING = { pcbnew.ZONE_SETTINGS.SMOOTHING_NONE: "none", pcbnew.ZONE_SETTINGS.SMOOTHING_CHAMFER: "chamfer",
              pcbnew.ZONE_SETTINGS.SMOOTHING_FILLET: "fillet" }


def zone_spans( aText ):
    """Start and end offsets of every (zone ...) item in file order (Netloom's zone index)."""
    spans = []

    for m in re.finditer( r"\(zone[\s)]", aText ):
        depth = 0
        i = m.start()
        quoted = False

        while True:
            c = aText[i]

            if quoted:
                if c == "\\":
                    i += 1
                elif c == '"':
                    quoted = False
            elif c == '"':
                quoted = True
            elif c == "(":
                depth += 1
            elif c == ")":
                depth -= 1

                if depth == 0:
                    break

            i += 1

        spans.append( ( m.start(), i + 1 ) )

    return spans


def mm( aValue ):
    return round( pcbnew.ToMM( aValue ), 6 )


def read_zone( aZone, aBoard ):
    """The settings of a pcbnew zone in kpcli's key names."""
    clearance = aZone.GetLocalClearance()

    if clearance is None:
        clearance = 0

    layers = [ pcbnew.BOARD.GetStandardLayerName( l ) for l in aZone.GetLayerSet().CuStack() ]
    pts = aZone.Outline().COutline( 0 )
    return dict(
        net=aZone.GetNetname(), layers=",".join( layers ), name=aZone.GetZoneName(),
        priority=aZone.GetAssignedPriority(), clearance=mm( clearance ), min=mm( aZone.GetMinThickness() ),
        connect=CONNECT.get( aZone.GetPadConnection(), str( aZone.GetPadConnection() ) ),
        thermal_gap=mm( aZone.GetThermalReliefGap() ), thermal_width=mm( aZone.GetThermalReliefSpokeWidth() ),
        islands=ISLANDS.get( aZone.GetIslandRemovalMode(), "?" ),
        island_area=round( aZone.GetMinIslandArea() / 1e12, 6 ),
        hatch=1 if aZone.GetFillMode() == pcbnew.ZONE_FILL_MODE_HATCH_PATTERN else 0,
        hatch_thickness=mm( aZone.GetHatchThickness() ), hatch_gap=mm( aZone.GetHatchGap() ),
        hatch_angle=round( aZone.GetHatchOrientation().AsDegrees(), 6 ),
        smoothing=SMOOTHING.get( aZone.GetCornerSmoothingType(), "?" ), radius=mm( aZone.GetCornerRadius() ),
        outline=[ ( mm( pts.CPoint( i ).x ), mm( pts.CPoint( i ).y ) ) for i in range( pts.PointCount() ) ],
        filled=aZone.IsFilled() )


def compare( aGot, aWant ):
    """Differences between what pcbnew read and what was asked for."""
    bad = []

    for key, want in aWant.items():
        got = aGot.get( key )

        if key in ( "hatch_thickness", "hatch_gap", "hatch_angle", "island_area", "radius" ):
            # KiCad keeps these but only uses them in that mode; compare where they mean something
            if key.startswith( "hatch" ) and not aWant.get( "hatch", 0 ):
                continue

            if key == "island_area" and aWant.get( "islands" ) != "area":
                continue

            if key == "radius" and aWant.get( "smoothing", "none" ) == "none":
                continue

        if isinstance( want, float ):
            ok = abs( float( got ) - want ) < 1e-6
        elif key == "outline":
            ok = len( got ) == len( want ) and all( abs( a - c ) < 1e-6 and abs( b - d ) < 1e-6
                                                    for ( a, b ), ( c, d ) in zip( got, want ) )
        else:
            ok = got == want

        if not ok:
            bad.append( f"{key}: KiCad reads {got!r}, asked {want!r}" )

    return bad


def run_kpcli( aKpcli, aIn, aOut, aOps ):
    r = subprocess.run( [ aKpcli, "edit", aIn, aOut ] + aOps, capture_output=True, text=True )
    return r.returncode, r.stdout + r.stderr


def legacy_after_fill( aKpcli, aBoard ):
    """Fills aBoard with kpcli and loads it in a fresh KiCad process: KiCad must not read the new
    zone as a KiCad 5 zone (stroked fill outlines), which happens in files older than KiCad 10 when
    "(filled_areas_thickness no)" is missing, and makes the copper min_thickness / 2 wider."""
    filled = aBoard.replace( ".kicad_pcb", "_filled.kicad_pcb" )
    r = subprocess.run( [ aKpcli, "zonefill", aBoard, filled ], capture_output=True, text=True )

    if r.returncode != 0:
        return [ "kpcli zonefill: " + ( r.stdout + r.stderr ).strip().replace( "\n", " | " ) ]

    load = ( "import sys, wx\napp = wx.App( False )\nwx.Log.SetActiveTarget( wx.LogStderr() )\n"
             "import pcbnew\npcbnew.LoadBoard( sys.argv[ 1 ] )\n" )
    r = subprocess.run( [ sys.executable, "-c", load, filled ], capture_output=True, text=True )
    return [ "KiCad reads the filled zone as a legacy (stroked) zone" ] if "Legacy zone fill" in r.stderr else []


def outline_ops( aPts ):
    return [ str( len( aPts ) ) ] + [ f"{v:g}" for p in aPts for v in p ]


def cases( aNets, aLayers, aBox ):
    """(name, ops builder(new zone index), expected settings of the new zone or None, edits existing)."""
    x0, y0, x1, y1 = aBox
    poly = [ ( x0, y0 ), ( x1, y0 ), ( x1 + 4, ( y0 + y1 ) / 2 ), ( x1, y1 ), ( x0, y1 ) ]
    quad = [ ( x0 + 2, y0 + 2 ), ( x1 - 2, y0 + 2 ), ( x1 - 2, y1 - 2 ), ( x0 + 2, y1 - 2 ) ]
    net, other = aNets
    top, bottom = aLayers
    add = [ "zone", net, top ] + outline_ops( poly )
    add2 = [ "zone", net, f"{top},{bottom}" ] + outline_ops( poly )
    base = dict( DEFAULTS, net=net, layers=top, outline=poly, filled=False )
    return [
        ( "add", lambda n: add, base ),
        ( "add two layers", lambda n: add2, dict( base, layers=f"{top},{bottom}" ) ),
        ( "no net", lambda n: [ "zone", "-", top ] + outline_ops( poly ), dict( base, net="" ) ),
        ( "hatch", lambda n: add + [ "zoneset", str( n ), "priority=4", "hatch=1", "hatch_thickness=0.6",
                                     "hatch_gap=0.9", "hatch_angle=30", "name=Plane 1" ],
          dict( base, priority=4, hatch=1, hatch_thickness=0.6, hatch_gap=0.9, hatch_angle=30.0, name="Plane 1" ) ),
        ( "solid chamfer area", lambda n: add + [ "zoneset", str( n ), "connect=solid", "clearance=0.3", "min=0.2",
                                                  "islands=area", "island_area=2.5", "smoothing=chamfer", "radius=1" ],
          dict( base, connect="solid", clearance=0.3, min=0.2, islands="area", island_area=2.5,
                smoothing="chamfer", radius=1.0 ) ),
        ( "none fillet never", lambda n: add + [ "zoneset", str( n ), "connect=none", "smoothing=fillet", "radius=0.8",
                                                 "islands=never", "thermal_gap=0.4", "thermal_width=0.3" ],
          dict( base, connect="none", smoothing="fillet", radius=0.8, islands="never", thermal_gap=0.4,
                thermal_width=0.3 ) ),
        ( "tht, priority back to 0", lambda n: add + [ "zoneset", str( n ), "priority=4", "connect=tht",
                                                       "zoneset", str( n ), "priority=0" ],
          dict( base, connect="tht" ) ),
        ( "net and layers", lambda n: add + [ "zoneset", str( n ), f"net={other}", f"layers={bottom}" ],
          dict( base, net=other, layers=bottom ) ),
        ( "outline", lambda n: add + [ "zoneoutline", str( n ) ] + outline_ops( quad ), dict( base, outline=quad ) ),
        ( "undo all", lambda n: add + [ "zoneset", str( n ), "hatch=1", "zoneoutline", str( n ) ] + outline_ops( quad )
          + [ "undo", "undo", "undo" ], None ),
    ]


def check_board( aKpcli, aBoard, aNets, aLayers, aBox, aTmp, aTag ):
    """Runs every case on one board; returns the number of failures."""
    text = open( aBoard, encoding="utf-8" ).read()
    before = zone_spans( text )
    n = len( before )
    old = pcbnew.LoadBoard( aBoard )
    uuids = { z.m_Uuid.AsString() for z in old.Zones() }
    fails = 0

    for name, ops, want in cases( aNets, aLayers, aBox ):
        out = os.path.join( aTmp, f"{aTag}_{re.sub( r'[^a-z0-9]+', '_', name )}.kicad_pcb" )
        rc, log = run_kpcli( aKpcli, aBoard, out, ops( n ) )
        problems = []

        if rc != 0:
            problems.append( "kpcli: " + log.strip().replace( "\n", " | " ) )
        else:
            new = open( out, encoding="utf-8" ).read()

            if want is None:
                if new != text:
                    problems.append( "undo did not give the file back byte for byte" )
            else:
                end = text.rstrip().rfind( ")" )

                if not ( new.startswith( text[ :end ].rstrip() ) and new.endswith( text[ end: ] ) ):
                    problems.append( "the file changed outside the inserted zone" )

                board = pcbnew.LoadBoard( out )
                added = [ z for z in board.Zones() if z.m_Uuid.AsString() not in uuids ]

                if len( added ) != 1:
                    problems.append( f"KiCad finds {len( added )} new zones" )
                else:
                    problems += compare( read_zone( added[ 0 ], board ), want )

                if name == "add":
                    problems += legacy_after_fill( aKpcli, out )

        print( f"  {'ok  ' if not problems else 'FAIL'} {name}" )

        for p in problems:
            print( f"       {p}" )

        fails += bool( problems )

    # edit a zone that is already there and filled
    if n:
        s, e = before[ 0 ]
        z0 = [ z for z in old.Zones() if z.m_Uuid.AsString() in text[ s:e ] ]
        tests = [ ( "existing: clearance keeps fill", [ "zoneset", "0", "clearance=0.45" ], dict( clearance=0.45 ), True ),
                  ( "existing: new net drops fill", [ "zoneset", "0", f"net={aNets[ 1 ]}" ], dict( net=aNets[ 1 ] ), False ) ]

        for name, ops, want, filled in tests:
            out = os.path.join( aTmp, f"{aTag}_{re.sub( r'[^a-z0-9]+', '_', name )}.kicad_pcb" )
            rc, log = run_kpcli( aKpcli, aBoard, out, ops )
            problems = []

            if rc != 0 or len( z0 ) != 1:
                problems.append( "kpcli: " + log.strip().replace( "\n", " | " ) if rc else "zone 0 not found by uuid" )
            else:
                new = open( out, encoding="utf-8" ).read()
                tail = len( text ) - e

                if not ( new[ :s ] == text[ :s ] and new[ len( new ) - tail: ] == text[ e: ] ):
                    problems.append( "the file changed outside the edited zone" )

                board = pcbnew.LoadBoard( out )
                z = [ x for x in board.Zones() if x.m_Uuid.AsString() == z0[ 0 ].m_Uuid.AsString() ]
                got = read_zone( z[ 0 ], board )
                problems += compare( got, dict( want, filled=filled and z0[ 0 ].IsFilled() ) )

            print( f"  {'ok  ' if not problems else 'FAIL'} {name}" )

            for p in problems:
                print( f"       {p}" )

            fails += bool( problems )

    return fails


def main():
    ap = argparse.ArgumentParser( description=__doc__.splitlines()[ 0 ] )
    ap.add_argument( "--kpcli", required=True )
    ap.add_argument( "--work", default=None, help="folder for the edited boards (default: a temporary one)" )
    args = ap.parse_args()
    tmp = args.work or tempfile.mkdtemp( prefix="zone_edit_" )
    os.makedirs( tmp, exist_ok=True )
    boards = [ ( os.path.join( ROOT, "samples", "calc", "zones", "planes.kicad_pcb" ), ( "GND", "+5V" ),
                 ( "In1.Cu", "In2.Cu" ), ( 8, 6, 30, 20 ), "planes10" ) ]
    ecc = os.path.join( DEMOS, "ecc83", "ecc83-pp.kicad_pcb" )

    if os.path.exists( ecc ):
        text = open( ecc, encoding="utf-8" ).read()

        for version, tag in ( ( None, "ecc83_9" ), ( "20240108", "ecc83_8" ), ( "20221018", "ecc83_7" ),
                              ( "20211014", "ecc83_6" ) ):
            path = os.path.join( tmp, tag + ".kicad_pcb" )
            body = text if version is None else re.sub( r"\(version \d+\)", f"(version {version})", text, count=1 )
            open( path, "w", encoding="utf-8", newline="" ).write( body )
            board = pcbnew.LoadBoard( path )
            box = board.GetBoardEdgesBoundingBox()
            x0, y0 = pcbnew.ToMM( box.GetX() ) + 5, pcbnew.ToMM( box.GetY() ) + 5
            nets = [ n for n in ( "GND", "+B" ) if board.FindNet( n ) ] or [ "GND" ]
            other = next( ( n for n in board.GetNetsByName().keys() if str( n ) not in ( "", nets[ 0 ] ) ), "" )
            boards.append( ( path, ( nets[ 0 ], str( other ) ), ( "F.Cu", "B.Cu" ),
                             ( round( x0, 1 ), round( y0, 1 ), round( x0 + 20, 1 ), round( y0 + 12, 1 ) ), tag ) )

    fails = 0

    for path, nets, layers, box, tag in boards:
        print( f"{tag}: {os.path.basename( path )}, nets {nets[ 0 ]} / {nets[ 1 ]}" )
        fails += check_board( args.kpcli, path, nets, layers, box, tmp, tag )

    print( f"{'all cases match KiCad' if not fails else f'{fails} case(s) differ'} (work folder {tmp})" )
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit( main() )
