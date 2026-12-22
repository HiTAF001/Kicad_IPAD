"""Check Netloom's drag selection and selection edits against KiCad 10 (week plan step 3).

    python group_edit_check.py <kpcli> <work dir> [rects per board] [board ...]

Run with KiCad's python (pcbnew). For random rectangles on each board:

1. Selection: `kpcli pickrect` (left to right = "in", right to left = "touch") against pcbnew's
   own BOARD_ITEM::HitTest( BOX2I, contained ) for footprints, tracks, arcs, vias, zones,
   board graphics and board texts. Mismatches are counted per kind.
2. Edits on Netloom's selection (the "touch" set): `kpcli edit ... moveitems`, `rotateitems 90`,
   `flipitems lr`, `flipitems tb` and `deleteitems`, against pcbnew doing the same to the same
   items (Move, Rotate, Flip about the centre kpcli reports, Remove). Both results are loaded in
   pcbnew and compared at 2 nm: footprints (position, orientation, side, every pad), tracks,
   arcs, vias, zone outlines and layers, board graphics and texts.
3. Undo: the same edit followed by `undo` must give the original file byte for byte.

Boards: the given ones, else samples/ and the KiCad 10 demos.
"""
import glob
import os
import random
import re
import subprocess
import sys

try:   # KiCad's log messages (e.g. a missing font) would open a modal window and stall LoadBoard
    import wx

    _app = wx.App( False ) if not wx.GetApp() else None
    wx.Log.SetActiveTarget( wx.LogStderr() )
except ImportError:
    pass

import pcbnew

KPCLI = sys.argv[1]
WORK = sys.argv[2]
RECTS = int( sys.argv[3] ) if len( sys.argv ) > 3 else 6
HERE = os.path.dirname( os.path.abspath( __file__ ) )
REPO = os.path.dirname( os.path.dirname( HERE ) )
DEMOS = "C:/Program Files/KiCad/10.0/share/kicad/demos"

os.makedirs( WORK, exist_ok=True )


def mm( v ):
    return pcbnew.ToMM( v )


def nm( p ):
    return ( int( p.x ), int( p.y ) )


def key_shape( s ):
    """As kpcli pickrect: start and end (rectangle corners), a polygon's first point, in nm."""
    if s.GetShape() == pcbnew.SHAPE_T_POLY and s.GetPolyShape().OutlineCount() > 0:
        p = s.GetPolyShape().Outline( 0 ).CPoint( 0 )
        return "shape %d %d" % ( p.x, p.y )

    a, c = s.GetStart(), s.GetEnd()

    if s.GetShape() == pcbnew.SHAPE_T_RECTANGLE:
        return "shape %d %d %d %d" % ( min( a.x, c.x ), min( a.y, c.y ), max( a.x, c.x ), max( a.y, c.y ) )

    return "shape %d %d %d %d" % ( a.x, a.y, c.x, c.y )


def item_key( it ):
    """The key kpcli pickrect prints for an item, or None for kinds it does not report."""
    t = it.GetClass()

    if t == "FOOTPRINT":
        p = it.GetPosition()
        return "footprint %s %d %d" % ( it.GetReference(), p.x, p.y )

    if t == "PCB_TRACK":
        return "track " + it.m_Uuid.AsString()

    if t == "PCB_ARC":
        return "arc " + it.m_Uuid.AsString()

    if t == "PCB_VIA":
        return "via " + it.m_Uuid.AsString()

    if t == "ZONE":
        return "zone " + it.m_Uuid.AsString()

    if t == "PCB_SHAPE":
        return key_shape( it )

    if t == "PCB_TEXT" or t.startswith( "PCB_DIM_" ):
        # kpcli reports a dimension by its text
        p = it.GetTextPos()
        return "text %d %d" % ( p.x, p.y )

    return None


def board_items( board ):
    out = list( board.GetFootprints() ) + list( board.GetTracks() ) + list( board.Zones() )
    out += [ d for d in board.GetDrawings()
             if d.GetClass() in ( "PCB_SHAPE", "PCB_TEXT" ) or d.GetClass().startswith( "PCB_DIM_" ) ]
    return out


def kpcli( *args ):
    r = subprocess.run( [ KPCLI ] + [ str( a ) for a in args ], capture_output=True, text=True )
    return r.returncode, r.stdout + r.stderr


def netloom_pick( path, r, inside ):
    code, out = kpcli( "pickrect", path, r[0], r[1], r[2], r[3], "in" if inside else "touch" )
    return set( l.strip() for l in out.splitlines() if l.strip() ), code


def kicad_pick( board, r, inside ):
    box = pcbnew.BOX2I( pcbnew.VECTOR2I( pcbnew.FromMM( r[0] ), pcbnew.FromMM( r[1] ) ),
                        pcbnew.VECTOR2L( pcbnew.FromMM( r[2] - r[0] ), pcbnew.FromMM( r[3] - r[1] ) ) )
    out = set()

    for it in board_items( board ):
        k = item_key( it )

        if k and it.HitTest( box, inside, 0 ):
            out.add( k )

    return out


# per file: keys of tracks inside a length-tuning pattern (a PCB_GENERATOR group)
TUNING_KEYS = {}


def in_tuning_pattern( item ):
    g = item.GetParentGroup()

    return bool( g ) and hasattr( g, "AsEdaItem" ) and g.AsEdaItem().GetClass() == "PCB_GENERATOR"


def facts( path ):
    """What the comparison looks at, in nm and tenths of a degree."""
    b = pcbnew.LoadBoard( path )
    f = {}
    tuning = TUNING_KEYS.setdefault( path, set() )

    for fp in b.GetFootprints():
        # the uuid too: several footprints may share a reference (stitching vias, logos)
        ref = fp.GetReference() + " " + fp.m_Uuid.AsString()
        f["fp " + ref] = ( nm( fp.GetPosition() ), round( fp.GetOrientationDegrees() * 10 ) % 3600, fp.GetLayer() )

        # a footprint's dimensions are kept in board coordinates in the file: they must follow the footprint
        for d in fp.GraphicalItems():
            if d.GetClass().startswith( "PCB_DIM_" ):
                f["fpdim %s %s" % ( ref, d.m_Uuid.AsString() )] = ( nm( d.GetStart() ), nm( d.GetEnd() ),
                                                                   nm( d.GetTextPos() ), d.GetLayer() )

        # KiCad re-sorts duplicate-numbered pads by position on flip/save, so compare as a sorted tuple
        f["pads " + ref] = tuple( sorted(
            ( pad.GetNumber(), nm( pad.GetPosition() ), round( pad.GetOrientationDegrees() * 10 ) % 3600,
              pad.GetLayerSet().FmtHex() )
            for pad in fp.Pads() ) )

    for t in b.GetTracks():
        k = t.GetClass() + " " + t.m_Uuid.AsString()

        if in_tuning_pattern( t ):
            tuning.add( k )

        if t.GetClass() == "PCB_VIA":
            f[k] = ( nm( t.GetPosition() ), t.TopLayer(), t.BottomLayer() )
        elif t.GetClass() == "PCB_ARC":
            f[k] = ( nm( t.GetStart() ), nm( t.GetMid() ), nm( t.GetEnd() ), t.GetLayer() )
        else:
            f[k] = ( nm( t.GetStart() ), nm( t.GetEnd() ), t.GetLayer() )

    for z in b.Zones():
        # teardrops are made from pads and tracks (KiCad makes them again, with new uuids, when it
        # saves), like zone fills: not compared
        if z.IsTeardropArea():
            continue

        o = z.Outline()
        f["zone " + z.m_Uuid.AsString()] = ( z.GetLayerSet().FmtHex(),
                                             tuple( nm( o.CVertex( i ) ) for i in range( o.TotalVertices() ) ) )

    # board drawings: KiCad re-sorts them when it saves, so match them by what they are, not by
    # order (files without uuids get new ones on every load)
    shapes = []

    for d in b.GetDrawings():
        if d.GetClass() == "PCB_TEXT":
            shapes.append( ( "text", d.GetText(), d.GetLayer(), d.IsMirrored(), nm( d.GetTextPos() ),
                             round( d.GetTextAngleDegrees() * 10 ) % 3600 ) )
        elif d.GetClass() != "PCB_SHAPE":
            continue
        elif d.GetShape() == pcbnew.SHAPE_T_POLY:
            ps = d.GetPolyShape()
            shapes.append( ( "poly", d.GetLayer(), tuple( nm( ps.CVertex( j ) ) for j in range( ps.TotalVertices() ) ) ) )
        elif d.GetShape() == pcbnew.SHAPE_T_RECTANGLE:
            # KiCad keeps a turned rectangle's corners as given; compare the corner set
            a, c = nm( d.GetStart() ), nm( d.GetEnd() )
            shapes.append( ( "rect", d.GetLayer(), ( min( a[0], c[0] ), min( a[1], c[1] ), max( a[0], c[0] ),
                                                     max( a[1], c[1] ) ) ) )
        else:
            shapes.append( ( "shape", d.GetLayer(), d.GetShape(), nm( d.GetStart() ), nm( d.GetEnd() ) ) )

    # exact copies once: KiCad drops them when it saves (vme-wren: 1525 drawings -> 1523)
    f["drawings"] = tuple( sorted( set( shapes ), key=repr ) )
    return f


def same( a, b, tol=2 ):
    """Equal facts, numbers within tol nm (Netloom writes mm with 6 decimals)."""
    if isinstance( a, tuple ) and isinstance( b, tuple ):
        return len( a ) == len( b ) and all( same( x, y, tol ) for x, y in zip( a, b ) )

    if isinstance( a, int ) and isinstance( b, int ):
        return abs( a - b ) <= tol

    return a == b


def compare( expected, got ):
    bad = []

    for k in sorted( set( expected ) | set( got ) ):
        if k not in got or k not in expected or not same( expected[k], got[k] ):
            bad.append( ( k, expected.get( k ), got.get( k ) ) )

    return bad


def kicad_edit( src, dst, keys, op, value ):
    b = pcbnew.LoadBoard( src )
    # KiCad's default for a selection with locked items: "Skip Locked Items"
    chosen = [ it for it in board_items( b ) if item_key( it ) in keys and not it.IsLocked() ]

    for it in chosen:
        if op == "move":
            it.Move( pcbnew.VECTOR2I( pcbnew.FromMM( value[0] ), pcbnew.FromMM( value[1] ) ) )
        elif op == "rotate":
            it.Rotate( pcbnew.VECTOR2I( pcbnew.FromMM( value[0] ), pcbnew.FromMM( value[1] ) ),
                       pcbnew.EDA_ANGLE( value[2], pcbnew.DEGREES_T ) )
        elif op == "flip_lr":
            it.Flip( pcbnew.VECTOR2I( pcbnew.FromMM( value[0] ), pcbnew.FromMM( value[1] ) ),
                     pcbnew.FLIP_DIRECTION_LEFT_RIGHT )
        elif op == "flip_tb":
            it.Flip( pcbnew.VECTOR2I( pcbnew.FromMM( value[0] ), pcbnew.FromMM( value[1] ) ),
                     pcbnew.FLIP_DIRECTION_TOP_BOTTOM )
        else:
            b.Delete( it )

    pcbnew.SaveBoard( dst, b )


def boards():
    if len( sys.argv ) > 4:
        return sys.argv[4:]

    out = sorted( glob.glob( os.path.join( REPO, "samples", "*.kicad_pcb" ) ) )
    out += sorted( glob.glob( os.path.join( DEMOS, "*", "*.kicad_pcb" ) ) )
    return out


def main():
    totals = { "pick": 0, "pick_bad": 0, "edit": 0, "edit_bad": 0, "flip": 0, "flip_bad": 0, "undo": 0, "undo_bad": 0,
               "tuning_left_out": 0 }
    pick_bad_kinds = {}

    for path in boards():
        name = os.path.basename( path )
        b = pcbnew.LoadBoard( path ) if os.path.isfile( path ) else None

        if b is None:
            print( "%s: cannot be loaded, skipped" % path )
            continue

        bb = b.GetBoundingBox()

        if bb.GetWidth() <= 0:
            continue

        x0, y0, w, h = mm( bb.GetX() ), mm( bb.GetY() ), mm( bb.GetWidth() ), mm( bb.GetHeight() )
        report = []
        rnd = random.Random( name )  # each board's rectangles do not depend on the others

        for n in range( RECTS ):
            rw, rh = w * rnd.uniform( 0.1, 0.4 ), h * rnd.uniform( 0.1, 0.4 )
            rx, ry = x0 + rnd.uniform( 0, w - rw ), y0 + rnd.uniform( 0, h - rh )
            r = ( round( rx, 3 ), round( ry, 3 ), round( rx + rw, 3 ), round( ry + rh, 3 ) )

            # 1. selection
            for inside in ( True, False ):
                mine, _ = netloom_pick( path, r, inside )
                theirs = kicad_pick( b, r, inside )
                totals["pick"] += 1

                if mine != theirs:
                    totals["pick_bad"] += 1

                    for k in mine ^ theirs:
                        kind = k.split()[0] + ( " extra" if k in mine else " missing" )
                        pick_bad_kinds[kind] = pick_bad_kinds.get( kind, 0 ) + 1
                        report.append( "  rect %d %s %s: %s %s" % ( n, "in" if inside else "touch", r, k,
                                                               "extra" if k in mine else "missing" ) )

            # 2. edits on Netloom's own touch selection
            sel, _ = netloom_pick( path, r, False )

            if len( sel ) < 2:
                continue

            spec = "rect:%s:%s:%s:%s:touch" % r
            dx, dy = round( rnd.uniform( -20, 20 ), 3 ), round( rnd.uniform( -20, 20 ), 3 )

            for op in ( "move", "rotate", "flip_lr", "flip_tb", "delete" ):
                mine = os.path.join( WORK, "%s.%d.%s.netloom.kicad_pcb" % ( name, n, op ) )
                theirs = os.path.join( WORK, "%s.%d.%s.kicad.kicad_pcb" % ( name, n, op ) )

                if op == "move":
                    code, out = kpcli( "edit", path, mine, "moveitems", spec, dx, dy )
                    value = ( dx, dy )
                elif op == "rotate":
                    code, out = kpcli( "edit", path, mine, "rotateitems", spec, 90 )
                    m = re.search( r"about (-?[\d.]+) (-?[\d.]+)", out )
                    value = ( float( m.group( 1 ) ), float( m.group( 2 ) ), 90.0 ) if m else None
                elif op in ( "flip_lr", "flip_tb" ):
                    d = "lr" if op == "flip_lr" else "tb"
                    code, out = kpcli( "edit", path, mine, "flipitems", spec, d )
                    m = re.search( r"about (-?[\d.]+) (-?[\d.]+)", out )
                    value = ( float( m.group( 1 ) ), float( m.group( 2 ) ) ) if m else None
                else:
                    code, out = kpcli( "edit", path, mine, "deleteitems", spec )
                    value = None

                totals["edit"] += 1

                if op in ( "flip_lr", "flip_tb" ):
                    totals["flip"] += 1

                if code != 0 or ( op in ( "rotate", "flip_lr", "flip_tb" ) and value is None ):
                    totals["edit_bad"] += 1

                    if op in ( "flip_lr", "flip_tb" ):
                        totals["flip_bad"] += 1

                    report.append( "  rect %d %s: kpcli failed (%s): %s" % ( n, op, spec, out.strip().splitlines()[:2] ) )
                    continue

                kicad_edit( path, theirs, sel, op, value )
                bad = compare( facts( theirs ), facts( mine ) )

                if bad:
                    # KiCad changes a few items when it saves, untouched ones too (CM5: the pads of
                    # five footprints, the same after a plain load + save): give Netloom's file the
                    # same load + save before comparing
                    saved = mine.replace( ".netloom.kicad_pcb", ".netloom.saved.kicad_pcb" )
                    pcbnew.SaveBoard( saved, pcbnew.LoadBoard( mine ) )
                    bad = compare( facts( theirs ), facts( saved ) )

                if bad and op in ( "flip_lr", "flip_tb" ):
                    # KiCad 10 rebuilds a flipped length-tuning meander differently on every load,
                    # its own flipped file too (vme-wren): no reference for those tracks
                    left = [ k for k in bad if k[0] not in TUNING_KEYS.get( theirs, set() ) ]
                    totals["tuning_left_out"] += len( bad ) - len( left )
                    bad = left

                if bad:
                    totals["edit_bad"] += 1

                    if op in ( "flip_lr", "flip_tb" ):
                        totals["flip_bad"] += 1

                    report.append( "  rect %d %s: %d differences, first %s" % ( n, op, len( bad ), bad[0] ) )

                # 3. undo gives the file back
                undone = os.path.join( WORK, "%s.%d.%s.undo.kicad_pcb" % ( name, n, op ) )
                args = { "move": [ "moveitems", spec, dx, dy ], "rotate": [ "rotateitems", spec, 90 ],
                         "flip_lr": [ "flipitems", spec, "lr" ], "flip_tb": [ "flipitems", spec, "tb" ],
                         "delete": [ "deleteitems", spec ] }[op]
                code, out = kpcli( "edit", path, undone, *args, "undo" )
                totals["undo"] += 1

                with open( path, "rb" ) as a, open( undone, "rb" ) as c:
                    if a.read() != c.read():
                        totals["undo_bad"] += 1
                        report.append( "  rect %d %s: undo did not restore the file" % ( n, op ) )

        print( "%s: %s" % ( name, "ok" if not report else "%d problem(s)" % len( report ) ) )

        # edit and undo problems first: there are many more selection lines
        edits = [ l for l in report if " in (" not in l and " touch (" not in l ]
        picks = [ l for l in report if l not in edits ]

        for line in edits + picks[:6]:
            print( line )

        sys.stdout.flush()

    print()
    print( "selection: %d of %d rectangles the same as KiCad's HitTest" % ( totals["pick"] - totals["pick_bad"],
                                                                         totals["pick"] ) )

    for k, v in sorted( pick_bad_kinds.items() ):
        print( "  %s: %d" % ( k, v ) )

    print( "edits: %d of %d the same as pcbnew" % ( totals["edit"] - totals["edit_bad"], totals["edit"] ) )
    print( "flips (lr+tb): %d of %d the same as pcbnew" % ( totals["flip"] - totals["flip_bad"], totals["flip"] ) )
    print( "undo: %d of %d byte for byte" % ( totals["undo"] - totals["undo_bad"], totals["undo"] ) )

    if totals["tuning_left_out"]:
        print( "left out of flips: %d differences on length-tuning tracks (KiCad reloads them differently "
               "each time)" % totals["tuning_left_out"] )


main()
