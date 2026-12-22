"""Check adding and editing board texts and graphic shapes against KiCad 10.

    python text_shape_check.py <kpcli> <work dir> [items per board] [board ...]

Run with KiCad's python (pcbnew). For each board (samples/ and KiCad 10 demos, or the given ones):

1. Properties: what `kpcli drawings` reads for the chosen texts and shapes is what pcbnew's getters say.
2. Adds: random texts and shapes (layers, sizes, angles, alignment, bold, italic, knockout, several
   lines) added by `kpcli edit ... addtext / addshape`, and the same ones made with PCB_TEXT / PCB_SHAPE.
3. Edits: random changes to texts (free ones, footprint fields and texts) and shapes (free ones and
   those of footprints) by `kpcli edit ... settext / setshape`, and the same with pcbnew's setters.

Netloom's file goes through one KiCad load + save, KiCad's result through one more, and then every
item of the two files must have the same text (without UUIDs, footprint children in any order; the
middle of an arc within 50 nm, KiCad takes it from a rounded centre). In files of KiCad 10's own
version the text Netloom wrote must also be, token by token, what KiCad saves. Small boards in the
formats of KiCad 5 to 9 are made here, as no demo has them.
"""
import collections
import glob
import itertools
import json
import os
import random
import re
import shutil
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
COUNT = int( sys.argv[3] ) if len( sys.argv ) > 3 else 12
HERE = os.path.dirname( os.path.abspath( __file__ ) )
REPO = os.path.dirname( os.path.dirname( HERE ) )
DEMOS = "C:/Program Files/KiCad/10.0/share/kicad/demos"
KICAD_VERSION = 20260206   # the file version KiCad 10.0 saves
TOKEN = re.compile( r'"(?:[^"\\]|\\.)*"|[()]|[^\s()"]+' )

H = { -1: pcbnew.GR_TEXT_H_ALIGN_LEFT, 0: pcbnew.GR_TEXT_H_ALIGN_CENTER, 1: pcbnew.GR_TEXT_H_ALIGN_RIGHT }
V = { -1: pcbnew.GR_TEXT_V_ALIGN_TOP, 0: pcbnew.GR_TEXT_V_ALIGN_CENTER, 1: pcbnew.GR_TEXT_V_ALIGN_BOTTOM }
TEXTS = [ "Netloom", "R 47k", "two\nlines", 'quote " and \\ slash', "${REFERENCE}", "a=b", "+3V3 ~{RST}" ]

os.makedirs( WORK, exist_ok=True )


def parse( text ):
    """The s-expression as nested lists of tokens."""
    stack = [ [] ]

    for tok in TOKEN.findall( text ):
        if tok == "(":
            stack.append( [] )
        elif tok == ")":
            done = stack.pop()
            stack[-1].append( done )
        else:
            stack[-1].append( tok )

    return stack[0][0]


def read( path ):
    with open( path, encoding="utf-8" ) as f:
        return parse( f.read().replace( ")filter_ratio", ")(filter_ratio" ) )   # KiCad 10 forgets this "("


def is_node( n, *heads ):
    return isinstance( n, list ) and n and n[0] in heads


def uuid_of( n ):
    for c in n:
        if is_node( c, "uuid", "tstamp" ):
            return c[1].strip( '"' )

    return ""


def plain( n ):
    """An item without UUIDs, as a string."""
    if not isinstance( n, list ):
        return n

    return "(" + " ".join( plain( c ) for c in n if not is_node( c, "uuid", "tstamp" ) ) + ")"


def items( root, version ):
    """Every board item and footprint child, as a multiset of texts; children carry their footprint."""
    out = collections.Counter()

    if version < 20211229:   # before KiCad 7 a stroke has no style: KiCad reads "solid"
        root = json.loads( json.dumps( root ).replace( '["type", "solid"]', '["type", "default"]' ) )

    for n in root[1:]:
        if is_node( n, "footprint" ):
            for c in n[1:]:
                if isinstance( c, list ):
                    out[uuid_of( n ) + " " + plain( c )] += 1
        elif isinstance( n, list ) and not is_node( n, "generated" ):   # KiCad rebuilds tuning patterns on every load
            out[plain( n )] += 1

    if version < 20200000:   # KiCad 5 files have no UUIDs: KiCad makes up new ones on every load
        out = collections.Counter( { t: n for t, n in out.items() if t.startswith( "(gr_" ) } )

    return out


def drawings_by_uuid( root ):
    """UUID -> node of the texts and shapes of the board and its footprints."""
    out = {}

    def take( n ):
        if isinstance( n, list ) and n and ( n[0].startswith( ( "gr_", "fp_" ) ) or n[0] == "property" ) and uuid_of( n ):
            out[uuid_of( n )] = n

    for n in root[1:]:
        take( n )

        if is_node( n, "footprint", "module" ):
            for c in n[1:]:
                take( c )

    return out


def kpcli( *args ):
    r = subprocess.run( [ KPCLI ] + [ str( a ) for a in args ], capture_output=True )
    return r.returncode, r.stdout.decode( "utf-8", "replace" ) + r.stderr.decode( "utf-8", "replace" )


def nm( v ):
    return int( round( v * 1e6 ) )


def point( x, y ):
    return pcbnew.VECTOR2I( nm( x ), nm( y ) )


def resave( src, dst ):
    pcbnew.SaveBoard( dst, pcbnew.LoadBoard( src ) )


def set_text( t, p ):
    t.SetText( p["text"] )
    t.SetLayer( p["layer_id"] )
    t.SetTextSize( pcbnew.VECTOR2I( nm( p["w"] ), nm( p["h"] ) ) )
    t.SetBold( bool( p["bold"] ) )
    t.SetItalic( bool( p["italic"] ) )
    t.SetTextThickness( nm( p["th"] ) )
    t.SetTextAngle( pcbnew.EDA_ANGLE( p["angle"], pcbnew.DEGREES_T ) )
    t.SetHorizJustify( H[p["ha"]] )
    t.SetVertJustify( V[p["va"]] )
    t.SetMirrored( bool( p["mirror"] ) )
    t.SetIsKnockout( bool( p["knockout"] ) )


def text_args( p ):
    return [ "text=" + p["text"].replace( "\n", "\\n" ), "layer=" + p["layer"] ] + [
        "%s=%.6f" % ( k, p[k] ) for k in ( "w", "h", "th", "angle" ) ] + [
        "%s=%d" % ( k, p[k] ) for k in ( "ha", "va", "bold", "italic", "mirror", "knockout" ) ]


def random_text( rng, layers, knockout ):
    layer = rng.choice( [ l for l in layers if l[0] not in ( "Edge.Cuts", "Margin" ) ] )
    w, h = round( rng.uniform( 0.5, 3 ), 2 ), round( rng.uniform( 0.5, 3 ), 2 )
    return dict( text=rng.choice( TEXTS ), layer=layer[0], layer_id=layer[1], w=w, h=h, th=round( min( w, h ) / 7, 3 ),
                 angle=rng.choice( [ 0, 90, 33.3, 180, 270, 359.9 ] ), ha=rng.choice( [ -1, 0, 1 ] ),
                 va=rng.choice( [ -1, 0, 1 ] ), bold=rng.randint( 0, 1 ), italic=rng.randint( 0, 1 ),
                 mirror=int( layer[0].startswith( "B." ) ), knockout=rng.randint( 0, 1 ) if knockout else 0 )


def random_shape( rng, layers, version=KICAD_VERSION ):
    kind = rng.choice( [ "line", "rect", "circle", "arc", "poly" ] if version >= 20200000 else [ "line", "circle" ] )
    x, y = round( rng.uniform( 50, 150 ), 3 ), round( rng.uniform( 50, 150 ), 3 )
    far = lambda: ( round( x + rng.uniform( 2, 20 ) * rng.choice( [ -1, 1 ] ), 3 ),
                    round( y + rng.uniform( 2, 20 ) * rng.choice( [ -1, 1 ] ), 3 ) )
    pts = [ ( x, y ), far() ]

    if kind == "arc":
        # a point beside the chord's middle: a real arc, either way round
        ( ax, ay ), ( bx, by ) = pts
        k = rng.choice( [ -0.7, -0.2, 0.3, 0.9 ] )
        pts = [ pts[0], ( round( ( ax + bx ) / 2 - ( by - ay ) * k, 3 ), round( ( ay + by ) / 2 + ( bx - ax ) * k, 3 ) ), pts[1] ]
    elif kind == "poly":
        pts = [ ( x, y ), ( x + 10, y + 1 ), ( x + 12, y + 9 ), ( x + 4, y + 13 ) ][:rng.choice( [ 3, 4 ] )]

    layer = rng.choice( layers )
    fill = rng.randint( 0, 1 ) if kind in ( "rect", "circle", "poly" ) else 0
    fill = fill if version >= 20200000 else 0   # KiCad 5 has no filled circles
    return dict( kind=kind, pts=pts, layer=layer[0], layer_id=layer[1], width=rng.choice( [ 0.05, 0.12, 0.254, 1 ] ), fill=fill )


def make_shape( board, p ):
    s = pcbnew.PCB_SHAPE( board )
    kinds = dict( line=pcbnew.SHAPE_T_SEGMENT, rect=pcbnew.SHAPE_T_RECT, circle=pcbnew.SHAPE_T_CIRCLE,
                  arc=pcbnew.SHAPE_T_ARC, poly=pcbnew.SHAPE_T_POLY )
    s.SetShape( kinds[p["kind"]] )
    pts = [ point( *q ) for q in p["pts"] ]

    if p["kind"] == "poly":
        poly = pcbnew.SHAPE_POLY_SET()
        poly.NewOutline()

        for q in pts:
            poly.Append( q.x, q.y )

        s.SetPolyShape( poly )
    elif p["kind"] == "arc":
        s.SetArcGeometry( pts[0], pts[1], pts[2] )
    else:
        s.SetStart( pts[0] )
        s.SetEnd( pts[1] )

    s.SetLayer( p["layer_id"] )
    s.SetWidth( nm( p["width"] ) )
    s.SetFilled( bool( p["fill"] ) )

    if p["kind"] == "rect":
        s.Normalize()   # as KiCad's drawing tool leaves it

    return s


def near( a, b ):
    """Whether two item texts differ only in the middle of an arc, by at most 50 nm."""
    mid = re.compile( r"\(mid ([-\d.]+) ([-\d.]+)\)" )
    m, n = mid.search( a ), mid.search( b )
    return bool( m and n ) and mid.sub( "", a ) == mid.sub( "", b ) and all(
        abs( float( m.group( i ) ) - float( n.group( i ) ) ) < 51e-6 for i in ( 1, 2 ) )


def differences( a, b ):
    """The items only one of two boards has."""
    left, right = list( ( a - b ).elements() ), list( ( b - a ).elements() )

    for x in list( left ):
        y = next( ( y for y in right if near( x, y ) ), None )

        if y is not None:
            left.remove( x )
            right.remove( y )

    return collections.Counter( left ), collections.Counter( right )


def show( title, a, b, log ):
    for tag, diff in ( ( "Netloom", a - b ), ( "KiCad", b - a ) ):
        for text in list( diff.elements() )[:3]:
            log.append( "    %s only in %s: %s" % ( title, tag, text[:300] ) )


def check_adds( path, name, rng, layers, version, log ):
    todo = [ ( "text", random_text( rng, layers, version >= 20220308 ) ) if rng.random() < 0.5
             else ( "shape", random_shape( rng, layers, version ) ) for _ in range( COUNT ) ]
    board = pcbnew.LoadBoard( path )
    args = []

    for kind, p in todo:
        if kind == "text":
            x, y = round( rng.uniform( 50, 150 ), 3 ), round( rng.uniform( 50, 150 ), 3 )
            args += [ "addtext", x, y ] + text_args( p )
            t = pcbnew.PCB_TEXT( board )
            t.SetPosition( point( x, y ) )
            set_text( t, p )
            board.Add( t )
        else:
            args += [ "addshape", p["kind"], len( p["pts"] ) ] + [ c for q in p["pts"] for c in q ]
            args += [ "layer=" + p["layer"], "width=%.6f" % p["width"], "fill=%d" % p["fill"] ]
            board.Add( make_shape( board, p ) )

    mine, saved, theirs = ( os.path.join( WORK, name + s ) for s in ( ".add.kicad_pcb", ".add.saved.kicad_pcb", ".add.kicad.kicad_pcb" ) )
    code, out = kpcli( "edit", path, mine, *args )

    if code or "FAILED" in out:
        log.append( "    kpcli: " + " / ".join( l for l in out.splitlines() if "FAILED" in l or code )[:600] )
        return 0, len( todo ), 0, 0

    pcbnew.SaveBoard( theirs, board )
    resave( theirs, theirs )
    resave( mine, saved )
    a, b = differences( items( read( saved ), version ), items( read( theirs ), version ) )
    show( "add", a, b, log )
    good = len( todo ) - max( sum( ( a - b ).values() ), sum( ( b - a ).values() ) )
    same = total = 0

    if version == KICAD_VERSION:   # the raw text, too
        old = drawings_by_uuid( read( path ) )
        after = { u: plain( n ) for u, n in drawings_by_uuid( read( saved ) ).items() }

        for u, n in drawings_by_uuid( read( mine ) ).items():
            if u not in old:
                total += 1
                same += plain( n ) == after.get( u )

                if plain( n ) != after.get( u ):
                    log.append( "    written: %s\n    KiCad saves: %s" % ( plain( n ), after.get( u ) ) )

    return max( good, 0 ), len( todo ), same, total


def same_value( a, b ):
    return abs( a - b ) < 2e-6 if isinstance( b, float ) else a == b


def kicad_text( t, name_of ):
    s = t.GetTextSize()
    h = { v: k for k, v in H.items() }[t.GetHorizJustify()]
    v = { v: k for k, v in V.items() }[t.GetVertJustify()]
    return dict( text=t.GetText(), layer=name_of[t.GetLayer()], w=s.x / 1e6, h=s.y / 1e6, th=t.GetTextThickness() / 1e6,
                 angle=t.GetTextAngle().AsDegrees(), ha=h, va=v, bold=int( t.IsBold() ), italic=int( t.IsItalic() ),
                 mirror=int( t.IsMirrored() ), knockout=int( t.IsKnockout() ) )


def check_edits( path, name, rng, layers, version, log ):
    code, out = kpcli( "drawings", path )
    found = [ json.loads( l ) for l in out.splitlines() if l.startswith( "{" ) ]
    rng.shuffle( found )
    texts, shapes = ( [ d for d in found if d["kind"] == k ] for k in ( "text", "shape" ) )
    found = [ d for pair in itertools.zip_longest( texts, shapes ) for d in pair if d ]
    before = drawings_by_uuid( read( path ) )
    name_of = { i: n for n, i in layers }
    board = pcbnew.LoadBoard( path )
    by_uuid = {}

    for it in list( board.GetDrawings() ):
        by_uuid[it.m_Uuid.AsString()] = it

    for fp in board.GetFootprints():
        for it in list( fp.GraphicalItems() ) + list( fp.GetFields() ):
            by_uuid[it.m_Uuid.AsString()] = it

    args, done, props, props_ok = [], 0, 0, 0
    probe = os.path.join( WORK, name + ".probe.kicad_pcb" )

    for d in found:
        if done == COUNT:
            break

        # one change of one kind at a time and all together, on this drawing only
        if d["kind"] == "text":
            new = random_text( rng, layers, version >= 20220308 )
            keys = [ "text", "layer", "w", "h", "th", "angle", "ha", "va", "bold", "italic", "mirror", "knockout" ]
            old = { k: d[k] for k in keys }
        else:
            new = random_shape( rng, layers )
            new["fill"] = rng.randint( 0, 1 ) if d["shape"] in ( 1, 2, 4 ) else 0
            keys = [ "layer", "width", "fill" ]
            old = { k: d[k] for k in keys }

        change = keys if rng.random() < 0.4 else rng.sample( keys, 1 )
        p = dict( old, **{ k: new[k] for k in change } )

        if p["layer"] not in dict( layers ):
            continue

        p["layer_id"] = dict( layers )[p["layer"]]

        if all( same_value( p[k], old[k] ) for k in keys ) or ( d["kind"] == "shape" and p["width"] == 0 and not p["fill"] ):
            continue

        if d["kind"] == "text":
            one = [ "settext", d["index"] ] + text_args( p )
        else:
            one = [ "setshape", d["index"], "layer=" + p["layer"], "width=%.6f" % p["width"], "fill=%d" % p["fill"] ]

        code, out = kpcli( "edit", path, probe, *one )

        if code or "FAILED" in out:
            if "locked" not in out:
                log.append( "    refused %s %s: %s" % ( d, change, " / ".join( l for l in out.splitlines() if "FAILED" in l )[:300] ) )
                done += 1
                args.append( None )

            continue

        changed = [ u for u, n in drawings_by_uuid( read( probe ) ).items() if n != before.get( u ) ]

        if len( changed ) != 1 or changed[0] not in by_uuid:
            log.append( "    %s changed %d drawings: %s" % ( d, len( changed ), changed[:3] ) )
            done += 1
            args.append( None )
            continue

        it = by_uuid[changed[0]]
        done += 1
        props += 1

        if d["kind"] == "text":
            theirs = kicad_text( it, name_of )
            theirs["angle"] = old["angle"] if same_value( old["angle"] % 360, theirs["angle"] % 360 ) else theirs["angle"]
            bad = [ ( k, old[k], theirs[k] ) for k in keys if not same_value( old[k], theirs[k] ) ]
            set_text( it, p )
        else:
            theirs = dict( layer=name_of[it.GetLayer()], width=max( it.GetWidth(), 0 ) / 1e6,
                           fill=int( it.IsAnyFill() if hasattr( it, "IsAnyFill" ) else it.IsFilled() ) )
            bad = [ ( k, old[k], theirs[k] ) for k in keys if not same_value( old[k], theirs[k] ) ]

            if p["layer"] != old["layer"]:
                it.SetLayer( p["layer_id"] )

            it.SetWidth( nm( p["width"] ) )

            if p["fill"] != old["fill"]:
                it.SetFilled( bool( p["fill"] ) )

        props_ok += not bad

        if bad:
            log.append( "    properties of %s: %s" % ( d, bad ) )

        args.append( one )

    ops = [ a for one in args if one for a in one ]

    if not ops:
        return 0, done, props_ok, props

    mine, saved, theirs = ( os.path.join( WORK, name + s ) for s in ( ".set.kicad_pcb", ".set.saved.kicad_pcb", ".set.kicad.kicad_pcb" ) )
    code, out = kpcli( "edit", path, mine, *ops )

    if code or "FAILED" in out:
        log.append( "    kpcli all edits: " + " / ".join( l for l in out.splitlines() if "FAILED" in l )[:600] )
        return 0, done, props_ok, props

    pcbnew.SaveBoard( theirs, board )
    resave( theirs, theirs )
    resave( mine, saved )
    a, b = differences( items( read( saved ), version ), items( read( theirs ), version ) )
    show( "edit", a, b, log )
    good = sum( 1 for x in args if x ) - max( sum( ( a - b ).values() ), sum( ( b - a ).values() ) )
    return max( good, 0 ), done, props_ok, props


def old_boards():
    """A small board in the format of each older KiCad: a line, a text, and a footprint with both."""
    formats = {
        20171130: ( "%s", "(layer %s) (width %s)", "", "(angle 0)" ),
        20211014: ( '"%s"', '(layer "%s") (width %s)', "(tstamp %s)", "" ),
        20221018: ( '"%s"', '(stroke (width %2$s) (type solid)) (layer "%1$s")', "(tstamp %s)", "" ),
        20240108: ( '"%s"', '(stroke (width %2$s) (type solid)) (layer "%1$s")', '(uuid "%s")', "" ),
    }
    names = "0 F.Cu signal|31 B.Cu signal|34 B.Paste user|35 F.Paste user|36 B.SilkS user|37 F.SilkS user|38 B.Mask user|" \
            "39 F.Mask user|40 Dwgs.User user|44 Edge.Cuts user|46 B.CrtYd user|47 F.CrtYd user|48 B.Fab user|49 F.Fab user"
    out = []

    for version, ( quote, look, ident, _ ) in formats.items():
        ids = iter( range( 1, 100 ) )
        uid = lambda: ident % ( "00000000-0000-4000-8000-%012x" % next( ids ) ) if ident else ""
        line = lambda layer: look.replace( "%1$s", layer ).replace( "%2$s", "0.12" ) if "$" in look else look % ( layer, "0.12" )
        layers = " ".join( "(%s %s %s)" % ( n.split()[0], quote % n.split()[1], n.split()[2] ) for n in names.split( "|" ) )
        font = "(effects (font (size 1 1) (thickness 0.15)))"
        module = "footprint" if version >= 20200000 else "module"
        fields = "".join( " (fp_text %s %s (at 0 %d 90) (layer %s) %s %s)" % (
            kind, quote % text, y, quote % layer, uid(), font ) for kind, text, y, layer in (
                ( "reference", "R1", -2, "F.SilkS" ), ( "value", "10k", 2, "F.Fab" ), ( "user", "note", 0, "F.Fab" ) ) )

        if version >= 20230620:
            fields = "".join( ' (property "%s" "%s" (at 0 %d 90) (layer "%s") %s %s)' % ( kind, text, y, layer, uid(), font )
                              for kind, text, y, layer in ( ( "Reference", "R1", -2, "F.SilkS" ), ( "Value", "10k", 2, "F.Fab" ) ) )

        path = os.path.join( WORK, "format_%d.kicad_pcb" % version )

        with open( path, "w", encoding="utf-8", newline="\n" ) as f:
            f.write( '(kicad_pcb (version %d) (%s pcbnew%s)\n  (general (thickness 1.6))\n  (%s "A4")\n  (layers %s)\n  (net 0 "")\n'
                     % ( version, "host" if version < 20200000 else "generator", ' "(5.1.9)"' if version < 20200000 else "",
                         "page" if version < 20200000 else "paper", layers ) )
            f.write( '  (%s %s (layer %s) %s (at 100 100 90)\n   %s\n    (fp_line (start -1 0) (end 1 0) %s %s)\n  )\n' % (
                module, quote % "test:R", quote % "F.Cu", uid(), fields, line( "F.SilkS" ), uid() ) )
            f.write( "  (gr_line (start 80 80) (end 90 80) %s %s)\n" % ( line( "F.SilkS" ), uid() ) )
            f.write( "  (gr_circle (center 80 90) (end 85 90) %s %s)\n" % ( line( "Dwgs.User" ), uid() ) )
            f.write( "  (gr_text %s (at 85 85) (layer %s) %s\n    %s)\n)\n" % ( quote % "hello", quote % "F.SilkS", uid(), font ) )

        out.append( path )

    return out


def main():
    boards = sys.argv[4:] or old_boards() + sorted( glob.glob( REPO + "/samples/*.kicad_pcb" ) ) \
        + sorted( glob.glob( DEMOS + "/*/*.kicad_pcb" ) )

    if boards == [ "old" ]:
        boards = old_boards()

    total = collections.Counter()

    for path in boards:
        name = os.path.splitext( os.path.basename( path ) )[0]
        local = os.path.join( WORK, name + ".kicad_pcb" )

        if os.path.abspath( path ) != os.path.abspath( local ):
            shutil.copyfile( path, local )

        with open( path, encoding="utf-8" ) as f:
            m = re.search( r"\(version (\d+)\)", f.read( 4096 ) )

        version = int( m.group( 1 ) ) if m else 0
        board = pcbnew.LoadBoard( local )
        layers = [ ( pcbnew.LSET.Name( i ), i ) for i in board.GetEnabledLayers().Seq() ]
        rng = random.Random( name )
        log = []
        listed = next( n for n in read( local ) if is_node( n, "layers" ) )
        listed = { c[1].strip( '"' ) for c in listed[1:] }
        layers = [ l for l in layers if l[0] in listed ]   # KiCad turns the margin on in files without it
        add = check_adds( local, name, rng, layers, version, log )
        edit = check_edits( local, name, rng, layers, version, log ) if version >= 20200000 else ( 0, 0, 0, 0 )   # no UUIDs
        total.update( dict( add=add[0], adds=add[1], raw=add[2], raws=add[3], edit=edit[0], edits=edit[1], prop=edit[2], props=edit[3] ) )
        print( "%s (%d): adds %d/%d, raw %d/%d, edits %d/%d, properties %d/%d" % ( ( name, version ) + add + edit ), flush=True )

        for line in log[:14]:
            print( line, flush=True )

    print( "\nadds: %(add)d of %(adds)d the same as KiCad; written text: %(raw)d of %(raws)d as KiCad saves it\n"
           "edits: %(edit)d of %(edits)d the same as KiCad; properties read: %(prop)d of %(props)d" % collections.defaultdict( int, total ) )


main()
