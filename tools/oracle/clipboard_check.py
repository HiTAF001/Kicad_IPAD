"""Check Netloom's board clipboard (copy / paste) against KiCad 10 (Task E1).

    python clipboard_check.py <kpcli> <work dir> [rects per board] [board ...]

Run with KiCad's python (pcbnew). For seeded random rectangles on each board (samples/ and
KiCad 10 demos, or the given boards):

1. Copy: `kpcli copy` writes clipboard text at (x, y). Save it as a .kicad_pcb, load with
   pcbnew.LoadBoard, and compare every item against the original selected items shifted by
   (-x, -y) (2 nm tolerance, keyed without UUIDs): position/points, angle, layer, net name,
   footprint references, pads and dimensions.
2. Paste: Netloom pastes that clipboard text at (x2, y2) (clear of the target board's copper
   bounding box so pasted zones/tracks do not short onto existing free vias) into another demo
   board that has the required layers. KiCad's side loads the clipboard board, duplicates each
   item into the target board, moves by (x2, y2), matches nets by name (adding missing nets as
   NETINFO_ITEM), and saves. Compare:
   - Every pre-existing item on Netloom's output matches the untouched target board (0 nm).
   - Every newly pasted item on Netloom's output matches KiCad's newly pasted items (2 nm,
     keyed without UUIDs), and every pasted item got a fresh UUID.
3. KiCad text paste: build KiCad 10's own clipboard text with pcbnew's PCB_IO_KICAD_SEXPR
   formatter for the same selection shifted by (-x, -y), paste that with Netloom into the
   same target board at (x2, y2), and compare with KiCad's paste result from step 2.
"""
import collections
import glob
import os
import random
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
RECTS = int( sys.argv[3] ) if len( sys.argv ) > 3 else 4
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
        p = it.GetTextPos()
        return "text %d %d" % ( p.x, p.y )

    return None


def board_items( board ):
    out = list( board.GetFootprints() ) + list( board.GetTracks() )
    out += [ z for z in board.Zones() if not z.IsTeardropArea() ]
    out += [ d for d in board.GetDrawings()
             if d.GetClass() in ( "PCB_SHAPE", "PCB_TEXT" ) or d.GetClass().startswith( "PCB_DIM_" ) ]
    return out


def kpcli( *args ):
    r = subprocess.run( [ KPCLI ] + [ str( a ) for a in args ], capture_output=True, text=True )
    return r.returncode, r.stdout + r.stderr


def netloom_pick( path, r, inside=False ):
    code, out = kpcli( "pickrect", path, r[0], r[1], r[2], r[3], "in" if inside else "touch" )
    return set( l.strip() for l in out.splitlines() if l.strip() ), code


def shift_pt( p, dx_nm, dy_nm ):
    return ( p[0] + dx_nm, p[1] + dy_nm )


def fp_fact( fp, dx_nm=0, dy_nm=0 ):
    pads = tuple( sorted(
        ( pad.GetNumber(), shift_pt( nm( pad.GetPosition() ), dx_nm, dy_nm ),
          round( pad.GetOrientationDegrees() * 10 ) % 3600,
          pad.GetLayerSet().FmtHex(), pad.GetNetname() )
        for pad in fp.Pads() ) )
    fpdims = tuple( sorted(
        ( shift_pt( nm( d.GetStart() ), dx_nm, dy_nm ), shift_pt( nm( d.GetEnd() ), dx_nm, dy_nm ),
          shift_pt( nm( d.GetTextPos() ), dx_nm, dy_nm ), d.GetLayer() )
        for d in fp.GraphicalItems() if d.GetClass().startswith( "PCB_DIM_" ) ) )
    return ( fp.GetReference(), shift_pt( nm( fp.GetPosition() ), dx_nm, dy_nm ),
             round( fp.GetOrientationDegrees() * 10 ) % 3600, fp.GetLayer(), pads, fpdims )


def track_fact( t, dx_nm=0, dy_nm=0 ):
    cls = t.GetClass()

    if cls == "PCB_VIA":
        return ( "via", shift_pt( nm( t.GetPosition() ), dx_nm, dy_nm ),
                 t.TopLayer(), t.BottomLayer(), t.GetNetname() )

    if cls == "PCB_ARC":
        return ( "arc", shift_pt( nm( t.GetStart() ), dx_nm, dy_nm ),
                 shift_pt( nm( t.GetMid() ), dx_nm, dy_nm ),
                 shift_pt( nm( t.GetEnd() ), dx_nm, dy_nm ), t.GetLayer(), t.GetNetname() )

    return ( "track", shift_pt( nm( t.GetStart() ), dx_nm, dy_nm ),
             shift_pt( nm( t.GetEnd() ), dx_nm, dy_nm ), t.GetLayer(), t.GetNetname() )


def zone_fact( z, dx_nm=0, dy_nm=0 ):
    o = z.Outline()
    pts = tuple( shift_pt( nm( o.CVertex( i ) ), dx_nm, dy_nm ) for i in range( o.TotalVertices() ) )
    return ( z.GetLayerSet().FmtHex(), z.GetNetname(), pts )


def drawing_fact( d, dx_nm=0, dy_nm=0 ):
    cls = d.GetClass()

    if cls == "PCB_TEXT":
        return ( "text", d.GetText(), d.GetLayer(), d.IsMirrored(),
                 shift_pt( nm( d.GetTextPos() ), dx_nm, dy_nm ),
                 round( d.GetTextAngleDegrees() * 10 ) % 3600 )

    if cls.startswith( "PCB_DIM_" ):
        return ( "dim", cls, d.GetLayer(),
                 shift_pt( nm( d.GetStart() ), dx_nm, dy_nm ),
                 shift_pt( nm( d.GetEnd() ), dx_nm, dy_nm ),
                 shift_pt( nm( d.GetTextPos() ), dx_nm, dy_nm ) )

    if cls != "PCB_SHAPE":
        return None

    if d.GetShape() == pcbnew.SHAPE_T_POLY:
        ps = d.GetPolyShape()
        pts = tuple( shift_pt( nm( ps.CVertex( j ) ), dx_nm, dy_nm ) for j in range( ps.TotalVertices() ) )
        return ( "poly", d.GetLayer(), pts )

    a = shift_pt( nm( d.GetStart() ), dx_nm, dy_nm )
    c = shift_pt( nm( d.GetEnd() ), dx_nm, dy_nm )

    if d.GetShape() == pcbnew.SHAPE_T_RECTANGLE:
        return ( "rect", d.GetLayer(), ( min( a[0], c[0] ), min( a[1], c[1] ), max( a[0], c[0] ), max( a[1], c[1] ) ) )

    return ( "shape", d.GetLayer(), d.GetShape(), a, c )


def facts_from_items( items, dx_nm=0, dy_nm=0 ):
    f = { "fp": [], "track": [], "zone": [], "drawing": [] }

    for it in items:
        cls = it.GetClass()

        if cls == "FOOTPRINT":
            f["fp"].append( fp_fact( it, dx_nm, dy_nm ) )
        elif cls in ( "PCB_TRACK", "PCB_ARC", "PCB_VIA" ):
            f["track"].append( track_fact( it, dx_nm, dy_nm ) )
        elif cls == "ZONE":
            if not it.IsTeardropArea():
                f["zone"].append( zone_fact( it, dx_nm, dy_nm ) )
        else:
            df = drawing_fact( it, dx_nm, dy_nm )

            if df is not None:
                f["drawing"].append( df )

    return f


def split_board_facts( path, orig_uuids ):
    """Load path and return (existing_facts, pasted_facts, pasted_uuids)."""
    b = pcbnew.LoadBoard( path )
    existing = []
    pasted = []
    pasted_uuids = set()

    for it in board_items( b ):
        u = it.m_Uuid.AsString()

        if u in orig_uuids:
            existing.append( it )
        else:
            pasted.append( it )
            pasted_uuids.add( u )

    return facts_from_items( existing ), facts_from_items( pasted ), pasted_uuids


def same( a, b, tol=2 ):
    """Equal facts, integer coordinates within tol nm (Netloom writes mm with 6 decimals)."""
    if isinstance( a, tuple ) and isinstance( b, tuple ):
        return len( a ) == len( b ) and all( same( x, y, tol ) for x, y in zip( a, b ) )

    if isinstance( a, int ) and isinstance( b, int ):
        return abs( a - b ) <= tol

    return a == b


def compare_multiset( kind, expected, got, tol=2 ):
    """Compare two lists of fact tuples without UUID keys, allowing tol nm coordinate tolerance."""
    exp_cnt = collections.Counter( expected )
    got_cnt = collections.Counter( got )
    common = exp_cnt & got_cnt
    exp_rem = list( ( exp_cnt - common ).elements() )
    got_rem = list( ( got_cnt - common ).elements() )

    if not exp_rem and not got_rem:
        return []

    used = [ False ] * len( got_rem )
    still_exp = []

    for e in exp_rem:
        found = -1

        for j, g in enumerate( got_rem ):
            if not used[j] and same( e, g, tol ):
                found = j
                break

        if found >= 0:
            used[found] = True
        else:
            still_exp.append( e )

    still_got = [ g for j, g in enumerate( got_rem ) if not used[j] ]
    bad = []

    for e in still_exp:
        bad.append( ( kind + " missing", e, None ) )

    for g in still_got:
        bad.append( ( kind + " extra", None, g ) )

    return bad


def compare_facts( expected, got, tol=2 ):
    bad = []

    for kind in ( "fp", "track", "zone", "drawing" ):
        bad += compare_multiset( kind, expected[kind], got[kind], tol )

    return bad


def ensure_net( board, name ):
    if not name:
        return board.FindNet( 0 )

    ni = board.FindNet( name )

    if ni is None:
        ni = pcbnew.NETINFO_ITEM( board, name )
        board.Add( ni )

    return ni


def duplicate_item( it ):
    try:
        return it.Duplicate( False )
    except TypeError:
        return it.Duplicate()


def cast_item( eda_item ):
    bi = pcbnew.Cast_to_BOARD_ITEM( eda_item )
    cls = bi.GetClass()

    if cls == "FOOTPRINT":
        return pcbnew.Cast_to_FOOTPRINT( bi )
    if cls == "PCB_VIA":
        return pcbnew.Cast_to_PCB_VIA( bi )
    if cls == "PCB_ARC":
        return pcbnew.Cast_to_PCB_ARC( bi )
    if cls == "PCB_TRACK":
        return pcbnew.Cast_to_PCB_TRACK( bi )
    if cls == "ZONE":
        return pcbnew.Cast_to_ZONE( bi )
    if cls == "PCB_SHAPE":
        return pcbnew.Cast_to_PCB_SHAPE( bi )
    if cls == "PCB_TEXT":
        return pcbnew.Cast_to_PCB_TEXT( bi )
    if cls == "PCB_TEXTBOX":
        return pcbnew.Cast_to_PCB_TEXTBOX( bi )

    return bi


def kicad_paste( clip_path, target_path, dst_path, x2, y2 ):
    """KiCad reference paste: load clipboard board, duplicate items into target, move, set nets, save."""
    clip = pcbnew.LoadBoard( clip_path )
    target = pcbnew.LoadBoard( target_path )
    delta = pcbnew.VECTOR2I( pcbnew.FromMM( x2 ), pcbnew.FromMM( y2 ) )

    for it in board_items( clip ):
        bi = cast_item( duplicate_item( it ) )
        cls = bi.GetClass()
        target.Add( bi )
        bi.Move( delta )

        if cls == "FOOTPRINT":
            for op, cp in zip( it.Pads(), bi.Pads() ):
                cp.SetNet( ensure_net( target, op.GetNetname() ) )
        elif cls in ( "PCB_TRACK", "PCB_ARC", "PCB_VIA", "ZONE" ):
            bi.SetNet( ensure_net( target, it.GetNetname() ) )
        elif cls == "PCB_SHAPE" and it.IsOnCopperLayer():
            bi.SetNet( ensure_net( target, it.GetNetname() ) )

    pcbnew.SaveBoard( dst_path, target )


def kicad_clipboard_text( b, chosen, x, y, layers_block=None ):
    """Build KiCad 10 clipboard text with PCB_IO_KICAD_SEXPR for chosen items shifted by (-x, -y)."""
    delta = pcbnew.VECTOR2I( -pcbnew.FromMM( x ), -pcbnew.FromMM( y ) )
    io = pcbnew.PCB_IO_KICAD_SEXPR()
    parts = [
        "(kicad_pcb",
        "\t(version %d)" % pcbnew.SEXPR_BOARD_FILE_VERSION,
        '\t(generator "pcbnew")',
        '\t(generator_version "%s")' % pcbnew.GetMajorMinorVersion(),
    ]

    if layers_block:
        parts.append( "\t" + layers_block )

    for it in chosen:
        dup = cast_item( duplicate_item( it ) )
        dup.Move( delta )
        sf = pcbnew.STRING_FORMATTER()
        io.SetOutputFormatter( sf )
        io.Format( dup )
        parts.append( "\t" + sf.GetString().strip() )

    parts.append( ")\n" )
    return "\n".join( parts )


def extract_layers_block( path ):
    """Return the top-level (layers ...) S-expression from a .kicad_pcb file, or None."""
    txt = open( path, "r", encoding="utf-8", errors="ignore" ).read()
    idx = txt.find( "(layers" )

    if idx < 0:
        return None

    depth = 0

    for i in range( idx, len( txt ) ):
        if txt[i] == "(":
            depth += 1
        elif txt[i] == ")":
            depth -= 1

            if depth == 0:
                return txt[idx:i + 1]

    return None


def board_enabled_layers( b ):
    """Set of enabled layer IDs on board b."""
    return set( b.GetEnabledLayers().Seq() )


def item_used_layers( it ):
    """Layer IDs explicitly used by item it (excluding wildcards across all copper)."""
    cls = it.GetClass()
    out = set()

    if cls == "FOOTPRINT":
        out.add( it.GetLayer() )

        for g in it.GraphicalItems():
            out.add( g.GetLayer() )

        for f in it.GetFields():
            out.add( f.GetLayer() )

        for z in it.Zones():
            out.update( z.GetLayerSet().Seq() )

        for p in it.Pads():
            ls = p.GetLayerSet()
            # Through-hole pads use *.Cu which adapts to the target board's copper layers.
            if not ls.Contains( pcbnew.F_Cu ) or not ls.Contains( pcbnew.B_Cu ):
                out.update( ls.Seq() )
    elif cls == "PCB_VIA":
        out.add( it.TopLayer() )
        out.add( it.BottomLayer() )
    elif cls == "ZONE":
        out.update( it.GetLayerSet().Seq() )
    else:
        out.add( it.GetLayer() )

    return out


def boards():
    if len( sys.argv ) > 4:
        return sys.argv[4:]

    out = sorted( glob.glob( os.path.join( REPO, "samples", "*.kicad_pcb" ) ) )
    out += sorted( glob.glob( os.path.join( DEMOS, "*", "*.kicad_pcb" ) ) )
    return out


def main():
    all_boards = boards()
    # Preload baseline info (layers, bounding box, pre-existing UUIDs and facts) once per board.
    board_info = {}

    for p in all_boards:
        b = pcbnew.LoadBoard( p )
        items = board_items( b )
        bb = b.GetBoundingBox()
        board_info[p] = {
            "layers": board_enabled_layers( b ),
            "bbox": ( mm( bb.GetX() ), mm( bb.GetY() ), mm( bb.GetWidth() ), mm( bb.GetHeight() ) ),
            "uuids": set( it.m_Uuid.AsString() for it in items ),
            "facts": facts_from_items( items ),
        }

    totals = {
        "copy": 0, "copy_bad": 0, "copy_kclip_bad": 0,
        "paste": 0, "paste_bad": 0,
        "kpaste": 0, "kpaste_bad": 0,
    }

    for bi, path in enumerate( all_boards ):
        name = os.path.basename( path )
        x0, y0, w, h = board_info[path]["bbox"]

        if w <= 0:
            continue

        b = pcbnew.LoadBoard( path )
        all_items = board_items( b )
        report = []
        rnd = random.Random( name )

        for n in range( RECTS ):
            rw, rh = w * rnd.uniform( 0.1, 0.35 ), h * rnd.uniform( 0.1, 0.35 )
            rx, ry = x0 + rnd.uniform( 0, w - rw ), y0 + rnd.uniform( 0, h - rh )
            r = ( round( rx, 3 ), round( ry, 3 ), round( rx + rw, 3 ), round( ry + rh, 3 ) )
            cx, cy = round( ( r[0] + r[2] ) * 0.5, 3 ), round( ( r[1] + r[3] ) * 0.5, 3 )

            sel, _ = netloom_pick( path, r, False )

            if len( sel ) < 2:
                continue

            chosen = [ it for it in all_items if item_key( it ) in sel ]

            if not chosen:
                continue

            spec = "rect:%s:%s:%s:%s:touch" % r
            clip_file = os.path.join( WORK, "%s.%d.clip.kicad_pcb" % ( name, n ) )

            # 1. Copy
            totals["copy"] += 1
            code, out = kpcli( "copy", path, spec, cx, cy, clip_file )

            if code != 0:
                totals["copy_bad"] += 1
                report.append( "  rect %d copy: kpcli failed: %s" % ( n, out.strip().splitlines()[:2] ) )
                continue

            try:
                clip_board = pcbnew.LoadBoard( clip_file )
                clip_items = board_items( clip_board )
                clip_facts = facts_from_items( clip_items )
                clip_uuids = set( it.m_Uuid.AsString() for it in clip_items )
            except Exception as e:
                totals["copy_bad"] += 1
                report.append( "  rect %d copy: pcbnew.LoadBoard failed: %s" % ( n, e ) )
                continue

            expected_copy = facts_from_items( chosen, -pcbnew.FromMM( cx ), -pcbnew.FromMM( cy ) )
            bad = compare_facts( expected_copy, clip_facts )

            if bad:
                totals["copy_bad"] += 1
                # Also compare against KiCad's own clipboard text loaded by pcbnew.LoadBoard
                # (reveals KiCad LoadBoard side effects such as arc re-tessellation or shorted net propagation).
                lb_layers = extract_layers_block( path ) if b.GetCopperLayerCount() > 2 else None
                kc_ref = os.path.join( WORK, "%s.%d.kclip_ref.kicad_pcb" % ( name, n ) )

                with open( kc_ref, "w", encoding="utf-8" ) as f:
                    f.write( kicad_clipboard_text( b, chosen, cx, cy, lb_layers ) )

                kref_facts = facts_from_items( board_items( pcbnew.LoadBoard( kc_ref ) ) )
                bad_vs_kclip = compare_facts( kref_facts, clip_facts )

                if bad_vs_kclip:
                    totals["copy_kclip_bad"] += 1

                report.append( "  rect %d copy: %d diff(s) vs shifted orig (vs KiCad clip LoadBoard: %d), first %s"
                               % ( n, len( bad ), len( bad_vs_kclip ), bad[0] ) )

            # Pick another demo board that has every layer required by the selection
            needed = set()

            for it in chosen:
                needed.update( item_used_layers( it ) )

            target = None

            for offset in range( 1, len( all_boards ) ):
                cand = all_boards[( bi + offset ) % len( all_boards )]

                if os.path.abspath( cand ) != os.path.abspath( path ) and needed.issubset( board_info[cand]["layers"] ):
                    target = cand
                    break

            if target is None:
                target = path  # fallback when no other board has all required layers

            # Paste clear of the target board's bounding box so pasted copper does not overlap
            # existing target vias/zones (which triggers non-deterministic net reassignment in LoadBoard).
            tx0, ty0, tw, th = board_info[target]["bbox"]
            x2 = round( tx0 + tw + max( w, 50.0 ) + rnd.uniform( 20, 60 ), 3 )
            y2 = round( ty0 + rnd.uniform( 0, max( th, 20.0 ) ), 3 )
            tname = os.path.basename( target )
            t_uuids = board_info[target]["uuids"]
            t_facts = board_info[target]["facts"]

            # 2. Paste Netloom clipboard text into target
            totals["paste"] += 1
            mine_paste = os.path.join( WORK, "%s.%d.to_%s.netloom.kicad_pcb" % ( name, n, tname ) )
            kicad_out = os.path.join( WORK, "%s.%d.to_%s.kicad.kicad_pcb" % ( name, n, tname ) )

            code, out = kpcli( "edit", target, mine_paste, "paste", clip_file, x2, y2 )

            if code != 0:
                totals["paste_bad"] += 1
                report.append( "  rect %d paste -> %s: kpcli failed: %s" % ( n, tname, out.strip().splitlines()[:2] ) )
                continue

            kicad_paste( clip_file, target, kicad_out, x2, y2 )
            _, exp_pasted, _ = split_board_facts( kicad_out, t_uuids )
            got_existing, got_pasted, got_pasted_uuids = split_board_facts( mine_paste, t_uuids )

            bad_existing = compare_facts( t_facts, got_existing, tol=0 )
            bad_pasted = compare_facts( exp_pasted, got_pasted, tol=2 )
            reused = clip_uuids & got_pasted_uuids

            if bad_existing or bad_pasted or reused:
                totals["paste_bad"] += 1

                if bad_existing:
                    report.append( "  rect %d paste -> %s: %d existing-item diff(s), first %s"
                                   % ( n, tname, len( bad_existing ), bad_existing[0] ) )
                elif reused:
                    report.append( "  rect %d paste -> %s: %d UUID(s) not regenerated" % ( n, tname, len( reused ) ) )
                else:
                    report.append( "  rect %d paste -> %s: %d pasted-item diff(s), first %s"
                                   % ( n, tname, len( bad_pasted ), bad_pasted[0] ) )

            # 3. KiCad's own clipboard text pasted by Netloom
            totals["kpaste"] += 1
            kclip_file = os.path.join( WORK, "%s.%d.kclip.kicad_pcb" % ( name, n ) )
            kclip_txt = kicad_clipboard_text( b, chosen, cx, cy )

            with open( kclip_file, "w", encoding="utf-8" ) as f:
                f.write( kclip_txt )

            mine_kpaste = os.path.join( WORK, "%s.%d.to_%s.netloom_kclip.kicad_pcb" % ( name, n, tname ) )
            code, out = kpcli( "edit", target, mine_kpaste, "paste", kclip_file, x2, y2 )

            if code != 0:
                totals["kpaste_bad"] += 1
                report.append( "  rect %d kicad-text paste -> %s: kpcli failed: %s"
                               % ( n, tname, out.strip().splitlines()[:2] ) )
                continue

            got_kexisting, got_kpasted, _ = split_board_facts( mine_kpaste, t_uuids )
            bad_kexisting = compare_facts( t_facts, got_kexisting, tol=0 )
            bad_kpasted = compare_facts( exp_pasted, got_kpasted, tol=2 )

            if bad_kexisting or bad_kpasted:
                totals["kpaste_bad"] += 1

                if bad_kexisting:
                    report.append( "  rect %d kicad-text paste -> %s: %d existing-item diff(s), first %s"
                                   % ( n, tname, len( bad_kexisting ), bad_kexisting[0] ) )
                else:
                    report.append( "  rect %d kicad-text paste -> %s: %d pasted-item diff(s), first %s"
                                   % ( n, tname, len( bad_kpasted ), bad_kpasted[0] ) )

        print( "%s: %s" % ( name, "ok" if not report else "%d problem(s)" % len( report ) ) )

        for line in report[:6]:
            print( line )

        sys.stdout.flush()

    print()
    print( "copies: %d of %d the same as KiCad" % ( totals["copy"] - totals["copy_bad"], totals["copy"] ) )
    print( "copies vs KiCad clipboard LoadBoard: %d of %d the same as KiCad"
           % ( totals["copy"] - totals["copy_kclip_bad"], totals["copy"] ) )
    print( "pastes: %d of %d the same as KiCad" % ( totals["paste"] - totals["paste_bad"], totals["paste"] ) )
    print( "KiCad text pastes: %d of %d the same as KiCad" % ( totals["kpaste"] - totals["kpaste_bad"],
                                                               totals["kpaste"] ) )


if __name__ == "__main__":
    main()
