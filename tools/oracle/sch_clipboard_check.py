"""Check Netloom's schematic clipboard (copy / paste) against KiCad 10 (Task F).

    python sch_clipboard_check.py <kpcli> <work dir> [rects per sheet] [sch ...]

Uses KiCad 10's `kicad-cli.exe` (`sch upgrade`, `sch export netlist`, `sch erc`). All output
files are written under <work dir> (never into the repo or KiCad's install folder).

On samples/*.kicad_sch and C:/Program Files/KiCad/10.0/share/kicad/demos/*/*.kicad_sch (every
sheet that has items), for seeded rectangles per sheet:

1. Copy: `kpcli schcopy` writes clipboard text at (x, y) (Netloom rounds to the 1.27 mm grid).
   Wrap the clipboard text with the source file's header into a temp .kicad_sch and run
   `kicad-cli sch upgrade --force`. Compare every item of KiCad's saved file against the matching
   source items (from `kicad-cli sch upgrade` of the untouched source) shifted by (-gx, -gy):
   kind, position/points, angle, mirror, lib_id, unit, field names/values/positions, label text
   and shape, keyed without UUIDs.
2. Paste: Netloom pastes the clipboard text (a) into the same sheet in an empty area to the right
   of its items, (b) into another demo schematic. Run `kicad-cli sch upgrade --force` on the
   result; check that (result minus target, both upgraded) equals the copied items shifted by
   (x2, y2) (same keys; references may differ per KiCad's annotation rule). Run
   `kicad-cli sch export netlist --format kicadxml` to verify pins of pasted symbols connect among
   themselves as they did in the copied selection (mapping old to new references; excluding nets
   with global labels or power symbols). Verify no new duplicate references (`kicad-cli sch erc`
   and direct instance check).
"""
import collections
import concurrent.futures
import glob
import json
import os
import random
import re
import shutil
import subprocess
import sys
import xml.etree.ElementTree as ET

KPCLI = sys.argv[1]
WORK = sys.argv[2]
RECTS = int( sys.argv[3] ) if len( sys.argv ) > 3 else 3
KICAD_CLI = os.environ.get( "KICAD_CLI", r"C:\Program Files\KiCad\10.0\bin\kicad-cli.exe" )
HERE = os.path.dirname( os.path.abspath( __file__ ) )
REPO = os.path.dirname( os.path.dirname( HERE ) )
DEMOS = r"C:\Program Files\KiCad\10.0\share\kicad\demos"
GRID = 1.27

os.makedirs( WORK, exist_ok=True )

ITEM_HEADS = {
    "symbol", "wire", "bus", "bus_entry", "junction", "no_connect",
    "label", "global_label", "hierarchical_label", "directive_label", "netclass_flag",
    "text", "text_box", "polyline", "rectangle", "circle", "arc", "bezier", "rule_area",
    "image", "table", "sheet", "group",
}

TOK_RE = re.compile( r'\s*(?:(\()|(\))|"((?:[^"\\]|\\.)*)"|([^\s()]+))' )


def unescape( s ):
    return re.sub( r'\\(.)', lambda m: { 'n': '\n', 'r': '\r', 't': '\t' }.get( m.group( 1 ), m.group( 1 ) ), s )


def parse_sexprs( text ):
    """Parse one or more top-level S-expressions into nested tuples/strings."""
    stack = [ [] ]
    pos = 0
    n = len( text )

    while pos < n:
        m = TOK_RE.match( text, pos )

        if not m:
            break

        pos = m.end()

        if m.group( 1 ):
            lst = []
            stack[-1].append( lst )
            stack.append( lst )
        elif m.group( 2 ):
            if len( stack ) > 1:
                stack.pop()
        elif m.group( 3 ) is not None:
            stack[-1].append( unescape( m.group( 3 ) ) )
        else:
            stack[-1].append( m.group( 4 ) )

    return stack[0]


def child( node, head ):
    for k in node[1:]:
        if isinstance( k, list ) and k and k[0] == head:
            return k

    return None


def children( node, head ):
    return [ k for k in node[1:] if isinstance( k, list ) and k and k[0] == head ]


def flt( v, default=0.0 ):
    try:
        return float( v )
    except ( TypeError, ValueError ):
        return default


def qpt( x, y, dx=0.0, dy=0.0 ):
    """Quantize mm point to schematic IU (100 nm = 0.0001 mm)."""
    return ( round( ( x + dx ) * 10000 ), round( ( y + dy ) * 10000 ) )


def grid_round( v ):
    return round( round( v / GRID ) * GRID, 4 )


def item_uuid( node ):
    u = child( node, "uuid" )
    return u[1] if u and len( u ) > 1 else ""


def extract_pts( node, dx=0.0, dy=0.0 ):
    pts = child( node, "pts" )

    if not pts:
        return ()

    return tuple( qpt( flt( p[1] ), flt( p[2] ), dx, dy ) for p in children( pts, "xy" ) if len( p ) >= 3 )


def item_fact( node, dx=0.0, dy=0.0, keep_ref=True, keep_sheetname=True ):
    """Canonical comparable fact tuple (no UUIDs) for one top-level schematic item."""
    h = node[0]

    if h == "symbol":
        lib_id_n = child( node, "lib_id" )
        lib_id = lib_id_n[1] if lib_id_n and len( lib_id_n ) > 1 else ""
        at = child( node, "at" )
        pos = qpt( flt( at[1] ), flt( at[2] ), dx, dy ) if at and len( at ) >= 3 else ( 0, 0 )
        ang = round( flt( at[3] ) ) % 360 if at and len( at ) >= 4 else 0
        mir_n = child( node, "mirror" )
        mir = "".join( sorted( str( x ) for x in mir_n[1:] ) ) if mir_n else ""
        unit_n = child( node, "unit" )
        unit = int( flt( unit_n[1], 1 ) ) if unit_n and len( unit_n ) > 1 else 1

        fields = []

        for p in children( node, "property" ):
            if len( p ) < 3:
                continue

            fname = p[1]
            fval = p[2] if ( keep_ref or fname != "Reference" ) else "<REF>"
            fat = child( p, "at" )
            fpos = qpt( flt( fat[1] ), flt( fat[2] ), dx, dy ) if fat and len( fat ) >= 3 else ( 0, 0 )
            fang = round( flt( fat[3] ) ) % 360 if fat and len( fat ) >= 4 else 0
            fields.append( ( fname, fval, fpos, fang ) )

        fields.sort()
        return ( "symbol", lib_id, pos, ang, mir, unit, tuple( fields ) )

    if h in ( "wire", "bus", "polyline", "bezier" ):
        return ( h, extract_pts( node, dx, dy ) )

    if h == "rule_area":
        pl = child( node, "polyline" )
        return ( h, extract_pts( pl, dx, dy ) if pl else () )

    if h in ( "junction", "no_connect" ):
        at = child( node, "at" )
        pos = qpt( flt( at[1] ), flt( at[2] ), dx, dy ) if at and len( at ) >= 3 else ( 0, 0 )
        return ( h, pos )

    if h == "bus_entry":
        at = child( node, "at" )
        sz = child( node, "size" )
        pos = qpt( flt( at[1] ), flt( at[2] ), dx, dy ) if at and len( at ) >= 3 else ( 0, 0 )
        size = qpt( flt( sz[1] ), flt( sz[2] ) ) if sz and len( sz ) >= 3 else ( 0, 0 )
        return ( h, pos, size )

    if h in ( "label", "global_label", "hierarchical_label", "directive_label", "netclass_flag" ):
        txt = node[1] if len( node ) > 1 else ""
        at = child( node, "at" )
        pos = qpt( flt( at[1] ), flt( at[2] ), dx, dy ) if at and len( at ) >= 3 else ( 0, 0 )
        ang = round( flt( at[3] ) ) % 360 if at and len( at ) >= 4 else 0
        sh_n = child( node, "shape" )
        shape = sh_n[1] if sh_n and len( sh_n ) > 1 else ""
        return ( h, txt, shape, pos, ang )

    if h == "text":
        txt = node[1] if len( node ) > 1 else ""
        at = child( node, "at" )
        pos = qpt( flt( at[1] ), flt( at[2] ), dx, dy ) if at and len( at ) >= 3 else ( 0, 0 )
        ang = round( flt( at[3] ) ) % 360 if at and len( at ) >= 4 else 0
        return ( h, txt, pos, ang )

    if h == "text_box":
        txt = node[1] if len( node ) > 1 else ""
        at = child( node, "at" )
        sz = child( node, "size" )
        pos = qpt( flt( at[1] ), flt( at[2] ), dx, dy ) if at and len( at ) >= 3 else ( 0, 0 )
        ang = round( flt( at[3] ) ) % 360 if at and len( at ) >= 4 else 0
        size = qpt( flt( sz[1] ), flt( sz[2] ) ) if sz and len( sz ) >= 3 else ( 0, 0 )
        return ( h, txt, pos, ang, size )

    if h == "rectangle":
        st = child( node, "start" )
        en = child( node, "end" )
        a = qpt( flt( st[1] ), flt( st[2] ), dx, dy ) if st and len( st ) >= 3 else ( 0, 0 )
        b = qpt( flt( en[1] ), flt( en[2] ), dx, dy ) if en and len( en ) >= 3 else ( 0, 0 )
        return ( h, a, b )

    if h == "circle":
        ct = child( node, "center" )
        rd = child( node, "radius" )
        c = qpt( flt( ct[1] ), flt( ct[2] ), dx, dy ) if ct and len( ct ) >= 3 else ( 0, 0 )
        r = round( flt( rd[1] ) * 10000 ) if rd and len( rd ) > 1 else 0
        return ( h, c, r )

    if h == "arc":
        st = child( node, "start" )
        md = child( node, "mid" )
        en = child( node, "end" )
        a = qpt( flt( st[1] ), flt( st[2] ), dx, dy ) if st and len( st ) >= 3 else ( 0, 0 )
        m = qpt( flt( md[1] ), flt( md[2] ), dx, dy ) if md and len( md ) >= 3 else ( 0, 0 )
        b = qpt( flt( en[1] ), flt( en[2] ), dx, dy ) if en and len( en ) >= 3 else ( 0, 0 )
        return ( h, a, m, b )

    if h == "image":
        at = child( node, "at" )
        pos = qpt( flt( at[1] ), flt( at[2] ), dx, dy ) if at and len( at ) >= 3 else ( 0, 0 )
        return ( h, pos )

    if h == "sheet":
        at = child( node, "at" )
        sz = child( node, "size" )
        pos = qpt( flt( at[1] ), flt( at[2] ), dx, dy ) if at and len( at ) >= 3 else ( 0, 0 )
        size = qpt( flt( sz[1] ), flt( sz[2] ) ) if sz and len( sz ) >= 3 else ( 0, 0 )
        fields = []

        for p in children( node, "property" ):
            if len( p ) < 3:
                continue

            fname = p[1]
            fval = p[2] if ( keep_sheetname or fname not in ( "Sheetname", "Sheet name" ) ) else "<SHEET>"
            fat = child( p, "at" )
            fpos = qpt( flt( fat[1] ), flt( fat[2] ), dx, dy ) if fat and len( fat ) >= 3 else ( 0, 0 )
            fields.append( ( fname, fval, fpos ) )

        fields.sort()
        pins = []

        for pin in children( node, "pin" ):
            if len( pin ) < 3:
                continue

            pat = child( pin, "at" )
            ppos = qpt( flt( pat[1] ), flt( pat[2] ), dx, dy ) if pat and len( pat ) >= 3 else ( 0, 0 )
            pang = round( flt( pat[3] ) ) % 360 if pat and len( pat ) >= 4 else 0
            pins.append( ( pin[1], pin[2], ppos, pang ) )

        pins.sort()
        return ( h, pos, size, tuple( fields ), tuple( pins ) )

    if h == "table":
        cells_n = child( node, "cells" )
        cells = []

        if cells_n:
            for tc in children( cells_n, "table_cell" ):
                txt = tc[1] if len( tc ) > 1 else ""
                at = child( tc, "at" )
                pos = qpt( flt( at[1] ), flt( at[2] ), dx, dy ) if at and len( at ) >= 3 else ( 0, 0 )
                cells.append( ( txt, pos ) )

        cells.sort()
        return ( h, tuple( cells ) )

    if h == "group":
        return ( h, node[1] if len( node ) > 1 else "" )

    return ( h, )


def load_sch_items( path ):
    """Parse a .kicad_sch file and return (root_node, list_of_item_nodes)."""
    text = open( path, "r", encoding="utf-8", errors="replace" ).read()
    trees = parse_sexprs( text )

    if not trees or not isinstance( trees[0], list ) or trees[0][0] != "kicad_sch":
        return None, []

    root = trees[0]
    items = [ k for k in root[1:] if isinstance( k, list ) and k and k[0] in ITEM_HEADS ]
    return root, items


def sheet_bbox( items ):
    xs, ys = [], []

    def add_node( n ):
        if not isinstance( n, list ) or not n:
            return

        if n[0] in ( "at", "xy", "start", "end", "center", "mid" ) and len( n ) >= 3:
            try:
                xs.append( float( n[1] ) )
                ys.append( float( n[2] ) )
            except ValueError:
                pass
        else:
            for c in n[1:]:
                if isinstance( c, list ):
                    add_node( c )

    for it in items:
        add_node( it )

    if not xs:
        return None

    return ( min( xs ), min( ys ), max( xs ), max( ys ) )


def same_fact( a, b, tol=15 ):
    """Compare fact tuples with tol in 100-nm schematic IU (15 IU = 0.0015 mm)."""
    if isinstance( a, tuple ) and isinstance( b, tuple ):
        return len( a ) == len( b ) and all( same_fact( x, y, tol ) for x, y in zip( a, b ) )

    if isinstance( a, int ) and isinstance( b, int ):
        return abs( a - b ) <= tol

    return a == b


def compare_multisets( expected, got, tol=15 ):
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
            if not used[j] and same_fact( e, g, tol ):
                found = j
                break

        if found >= 0:
            used[found] = True
        else:
            still_exp.append( e )

    still_got = [ g for j, g in enumerate( got_rem ) if not used[j] ]
    bad = []

    for e in still_exp:
        bad.append( ( "missing", e ) )

    for g in still_got:
        bad.append( ( "extra", g ) )

    return bad


def subtract_facts( all_nodes, all_facts, base_facts, tol=15 ):
    """Subtract base_facts from (all_nodes, all_facts). Returns (missing_base, remaining_nodes)."""
    used = [ False ] * len( all_facts )
    # Fast exact pass first.
    by_exact = collections.defaultdict( list )

    for i, f in enumerate( all_facts ):
        by_exact[f].append( i )

    rem_base = []

    for bf in base_facts:
        idxs = by_exact.get( bf )

        if idxs:
            used[idxs.pop()] = True
        else:
            rem_base.append( bf )

    missing = []

    for bf in rem_base:
        found = -1

        for i, f in enumerate( all_facts ):
            if not used[i] and same_fact( bf, f, tol ):
                found = i
                break

        if found >= 0:
            used[found] = True
        else:
            missing.append( ( "missing", bf ) )

    remaining = [ all_nodes[i] for i in range( len( all_nodes ) ) if not used[i] ]
    return missing, remaining


def run( args ):
    r = subprocess.run( args, capture_output=True, text=True, encoding="utf-8", errors="replace" )
    return r.returncode, r.stdout + r.stderr


def copy_project_dir( src_sch, dst_dir ):
    """Copy a schematic and all sibling .kicad_sch/.kicad_pro files to a temp folder."""
    os.makedirs( dst_dir, exist_ok=True )
    src_dir = os.path.dirname( src_sch )

    for fn in os.listdir( src_dir ):
        if fn.endswith( ( ".kicad_sch", ".kicad_pro" ) ):
            shutil.copy2( os.path.join( src_dir, fn ), os.path.join( dst_dir, fn ) )

    return os.path.join( dst_dir, os.path.basename( src_sch ) )


def kicad_upgrade( sch_path ):
    rc, out = run( [ KICAD_CLI, "sch", "upgrade", "--force", sch_path ] )
    return rc == 0, out


def extract_header( sch_path ):
    """Extract the opening header of a .kicad_sch file (version, generator, uuid, paper)."""
    text = open( sch_path, "r", encoding="utf-8", errors="replace" ).read()
    trees = parse_sexprs( text )
    root = trees[0]
    parts = [ "(kicad_sch" ]

    for k in root[1:]:
        if not isinstance( k, list ) or not k:
            continue

        if k[0] in ( "version", "generator", "generator_version", "uuid", "paper" ):
            if k[0] == "version":
                parts.append( "\t(version %s)" % k[1] )
            elif k[0] in ( "generator", "generator_version", "uuid" ):
                parts.append( '\t(%s "%s")' % ( k[0], k[1] ) )
            elif k[0] == "paper":
                parts.append( "\t(paper " + " ".join(
                    ( '"%s"' % x if not re.fullmatch( r'[-0-9.]+|portrait', x ) else x ) for x in k[1:] ) + ")" )

    return "\n".join( parts ) + "\n"


def symbol_ref( node ):
    for p in children( node, "property" ):
        if len( p ) >= 3 and p[1] == "Reference":
            return p[2]

    return ""


def symbol_key_no_ref( node, dx=0.0, dy=0.0 ):
    lib_id_n = child( node, "lib_id" )
    lib_id = lib_id_n[1] if lib_id_n and len( lib_id_n ) > 1 else ""
    at = child( node, "at" )
    pos = qpt( flt( at[1] ), flt( at[2] ), dx, dy ) if at and len( at ) >= 3 else ( 0, 0 )
    unit_n = child( node, "unit" )
    unit = int( flt( unit_n[1], 1 ) ) if unit_n and len( unit_n ) > 1 else 1
    return ( lib_id, pos, unit )


def is_power_symbol( node ):
    r = symbol_ref( node )
    return r.startswith( "#" )


def export_xml_nets( sch_path, xml_path ):
    rc, out = run( [ KICAD_CLI, "sch", "export", "netlist", "--format", "kicadxml", "-o", xml_path, sch_path ] )

    if rc != 0 or not os.path.exists( xml_path ):
        return None, out

    try:
        root = ET.parse( xml_path ).getroot()
    except ET.ParseError as e:
        return None, str( e )

    nets = []

    for net in root.iter( "net" ):
        name = net.get( "name", "" )
        pins = set()

        for nd in net.findall( "node" ):
            ref = nd.get( "ref", "" )
            pin = nd.get( "pin", "" )
            pins.add( ( ref, pin ) )

        nets.append( ( name, pins ) )

    return nets, ""


def global_label_names( items ):
    out = set()

    for it in items:
        if it[0] in ( "global_label", "hierarchical_label" ) and len( it ) > 1:
            out.add( it[1] )

    return out


def power_net_names( root ):
    """Names of power symbols' values / pins on the sheet (global power nets)."""
    names = set()

    for it in root[1:]:
        if isinstance( it, list ) and it and it[0] == "symbol" and is_power_symbol( it ):
            for p in children( it, "property" ):
                if len( p ) >= 3 and p[1] == "Value":
                    names.add( p[2] )

    return names


def count_erc_dup_refs( sch_path, json_path ):
    rc, out = run( [ KICAD_CLI, "sch", "erc", "--format", "json", "--severity-all", "-o", json_path, sch_path ] )

    if not os.path.exists( json_path ):
        return None, out

    data = json.load( open( json_path, "r", encoding="utf-8" ) )
    dups = 0

    for sh in data.get( "sheets", [] ):
        for v in sh.get( "violations", [] ):
            if v.get( "type" ) == "duplicate_reference":
                dups += 1

    return dups, ""


def count_instance_dup_refs( sch_path ):
    """Direct check of duplicate (reference, unit) pairs on the upgraded sheet itself."""
    _, items = load_sch_items( sch_path )
    seen = collections.Counter()

    for it in items:
        if it[0] != "symbol":
            continue

        inst = child( it, "instances" )
        unit_n = child( it, "unit" )
        base_unit = int( flt( unit_n[1], 1 ) ) if unit_n and len( unit_n ) > 1 else 1
        found_inst = False

        if inst:
            for proj in children( inst, "project" ):
                for p in children( proj, "path" ):
                    rn = child( p, "reference" )
                    un = child( p, "unit" )
                    ref = rn[1] if rn and len( rn ) > 1 else ""
                    u = int( flt( un[1], base_unit ) ) if un and len( un ) > 1 else base_unit

                    if ref and not ref.endswith( "?" ):
                        seen[( ref, u )] += 1
                        found_inst = True

        if not found_inst:
            ref = symbol_ref( it )

            if ref and not ref.endswith( "?" ):
                seen[( ref, base_unit )] += 1

    return sum( c - 1 for c in seen.values() if c > 1 )


def all_schematics():
    if len( sys.argv ) > 4:
        return sys.argv[4:]

    out = sorted( glob.glob( os.path.join( REPO, "samples", "*.kicad_sch" ) ) )
    out += sorted( glob.glob( os.path.join( DEMOS, "*", "*.kicad_sch" ) ) )
    return out


def main():
    files = all_schematics()
    print( "found %d schematic files" % len( files ) )

    # Pre-upgrade each schematic once in parallel so we know its items, bbox, and baseline dup-ref counts.
    base_dir = os.path.join( WORK, "_base" )
    info = {}
    valid_files = []

    def prepare_base( idx_src ):
        idx, src = idx_src
        rel = os.path.basename( os.path.dirname( src ) ) + "_" + os.path.basename( src )
        bdir = os.path.join( base_dir, "%03d_%s" % ( idx, rel[:-10] ) )
        bpath = copy_project_dir( src, bdir )
        ok, err = kicad_upgrade( bpath )

        if not ok:
            return ( src, rel, None, "baseline kicad-cli sch upgrade failed: %s" % err.strip().splitlines()[:2] )

        root, items = load_sch_items( bpath )
        bb = sheet_bbox( items )

        if not items or not bb or ( bb[2] - bb[0] ) <= 0 or ( bb[3] - bb[1] ) <= 0:
            return ( src, rel, None, None )

        d0, _ = count_erc_dup_refs( bpath, os.path.join( bdir, "base.erc.json" ) )
        return ( src, rel, {
            "rel": rel,
            "up_path": bpath,
            "root": root,
            "items": items,
            "by_uuid": { item_uuid( it ): it for it in items if item_uuid( it ) },
            "bbox": bb,
            "header": extract_header( src ),
            "facts_keep": [ item_fact( it, 0, 0, True, True ) for it in items ],
            "facts_noref": [ item_fact( it, 0, 0, False, False ) for it in items ],
            "dup_inst": count_instance_dup_refs( bpath ),
            "dup_erc": d0 if d0 is not None else 0,
        }, None )

    jobs = int( os.environ.get( "ORACLE_JOBS", "4" ) )

    with concurrent.futures.ThreadPoolExecutor( max_workers=jobs ) as ex:
        for src, rel, meta, skip_msg in ex.map( prepare_base, enumerate( files ) ):
            if skip_msg:
                print( "SKIP %s: %s" % ( rel, skip_msg ) )
            elif meta is not None:
                info[src] = meta
                valid_files.append( src )

    print( "sheets with items: %d" % len( valid_files ) )
    sys.stdout.flush()

    def process_file( fi ):
        src = valid_files[fi]
        meta = info[src]
        rel = meta["rel"]
        x0, y0, x1, y1 = meta["bbox"]
        w, h = x1 - x0, y1 - y0
        rnd = random.Random( rel )
        report = []
        ltotals = collections.Counter()

        for ridx in range( RECTS ):
            rw = w * rnd.uniform( 0.15, 0.40 )
            rh = h * rnd.uniform( 0.15, 0.40 )
            rx = x0 + rnd.uniform( 0.0, max( 0.0, w - rw ) )
            ry = y0 + rnd.uniform( 0.0, max( 0.0, h - rh ) )
            r = ( round( rx, 3 ), round( ry, 3 ), round( rx + rw, 3 ), round( ry + rh, 3 ) )
            cx, cy = round( ( r[0] + r[2] ) * 0.5, 3 ), round( ( r[1] + r[3] ) * 0.5, 3 )
            gx, gy = grid_round( cx ), grid_round( cy )

            case_dir = os.path.join( WORK, "%03d_%s_r%d" % ( fi, rel[:-10], ridx ) )
            os.makedirs( case_dir, exist_ok=True )
            clip_txt_path = os.path.join( case_dir, "clip.txt" )
            spec = "rect:%s:%s:%s:%s:touch" % r

            # ---- 1. Copy ----
            rc, out = run( [ KPCLI, "schcopy", src, "0", spec, str( cx ), str( cy ), clip_txt_path ] )

            if rc != 0:
                if "no items matched" in out:
                    continue

                ltotals["copy_total"] += 1
                ltotals["copy_bad"] += 1
                report.append( "  r%d copy: kpcli failed: %s" % ( ridx, out.strip().splitlines()[:2] ) )
                continue

            clip_raw = open( clip_txt_path, "r", encoding="utf-8", errors="replace" ).read()
            clip_nodes = parse_sexprs( clip_raw )
            clip_item_nodes = [ n for n in clip_nodes if isinstance( n, list ) and n and n[0] in ITEM_HEADS ]

            if len( clip_item_nodes ) < 2:
                continue

            ltotals["copy_total"] += 1
            copied_uuids = [ item_uuid( n ) for n in clip_item_nodes if item_uuid( n ) ]
            has_sheet = any( n[0] == "sheet" for n in clip_item_nodes )

            # Wrap into a .kicad_sch file using the source file's header (and sibling sheets if any).
            # KiCad's clipboard stores symbol instances relative to "/" (MakeRelativeTo on copy);
            # standalone `kicad-cli sch upgrade` crashes (0xC0000005) on empty KIID_PATH "/" when
            # saving a full schematic file, so resolve "(path "/"" to the header's root UUID here,
            # just as KiCad's Paste updates the path on load.
            wrap_dir = os.path.join( case_dir, "wrap" )
            copy_project_dir( src, wrap_dir )
            wrap_file = os.path.join( wrap_dir, "__clip_wrap.kicad_sch" )
            hdr_uuid_m = re.search( r'\(uuid "([^"]+)"\)', meta["header"] )
            hdr_uuid = hdr_uuid_m.group( 1 ) if hdr_uuid_m else ""
            wrap_body = clip_raw.replace( '(path "/"', '(path "/%s"' % hdr_uuid ) if hdr_uuid else clip_raw

            with open( wrap_file, "w", encoding="utf-8", newline="\n" ) as f:
                f.write( meta["header"] )
                f.write( wrap_body )
                f.write( ")\n" )

            ok_up, err_up = kicad_upgrade( wrap_file )

            if not ok_up:
                ltotals["copy_bad"] += 1
                report.append( "  r%d copy: kicad-cli sch upgrade failed: %s" % ( ridx, err_up.strip().splitlines()[:2] ) )
                continue

            wrap_root, wrap_items = load_sch_items( wrap_file )
            # Match copied items with UUIDs via by_uuid; for UUID-less items (rule_area, table,
            # or images whose UUID is generated on upgrade), match against source items by shifted fact.
            src_matched = []
            uuidless_wrap = []

            for wn in wrap_items:
                u = item_uuid( wn )

                if u and u in meta["by_uuid"]:
                    src_matched.append( meta["by_uuid"][u] )
                else:
                    uuidless_wrap.append( wn )

            bad_copy = []

            if src_matched:
                exp_u = [ item_fact( it, -gx, -gy, True, True ) for it in src_matched ]
                got_u = [ item_fact( wn, 0.0, 0.0, True, True ) for wn in wrap_items if item_uuid( wn ) in meta["by_uuid"] ]
                bad_copy += compare_multisets( exp_u, got_u )

            if uuidless_wrap:
                src_shifted_all = [ item_fact( it, -gx, -gy, True, True ) for it in meta["items"] ]
                got_ul = [ item_fact( wn, 0.0, 0.0, True, True ) for wn in uuidless_wrap ]
                miss_ul, _ = subtract_facts( meta["items"], src_shifted_all, got_ul )
                bad_copy += miss_ul

            if len( wrap_items ) != len( clip_item_nodes ):
                bad_copy.append( ( "count", ( len( clip_item_nodes ), len( wrap_items ) ) ) )

            if bad_copy:
                ltotals["copy_bad"] += 1
                report.append( "  r%d copy: %d diff(s), first %s" % ( ridx, len( bad_copy ), bad_copy[0] ) )
            else:
                ltotals["copy_ok"] += 1

            # Export clipboard netlist once for step 2 netlist check.
            wrap_xml = os.path.join( case_dir, "wrap.xml" )
            wrap_nets, _ = export_xml_nets( wrap_file, wrap_xml )
            wrap_globals = global_label_names( wrap_items ) | power_net_names( wrap_root )
            wrap_non_power_syms = [ it for it in wrap_items if it[0] == "symbol" and not is_power_symbol( it ) ]

            # ---- 2. Paste: (a) same sheet, (b) another demo schematic ----
            other_src = valid_files[( fi + 1 + ridx ) % len( valid_files )]

            if other_src == src and len( valid_files ) > 1:
                other_src = valid_files[( fi + 1 ) % len( valid_files )]

            targets = [ ( "same", src ) ]

            if other_src != src:
                targets.append( ( "other", other_src ) )

            for mode, tsrc in targets:
                tmeta = info[tsrc]
                tx0, ty0, tx1, ty1 = tmeta["bbox"]
                # Place well to the right of target sheet's bounding box, on 1.27 mm grid.
                x2 = grid_round( tx1 + w + 50.8 )
                y2 = grid_round( ty0 + h * 0.5 )
                pdir = os.path.join( case_dir, "paste_" + mode )
                os.makedirs( pdir, exist_ok=True )

                ltotals["paste_total"] += 1
                rc, pout = run( [ KPCLI, "schedit", tsrc, pdir, "--all", "paste", clip_txt_path, str( x2 ), str( y2 ) ] )

                if rc != 0:
                    if has_sheet and ( "Sub-sheet file not available" in pout or "includes itself" in pout ):
                        ltotals["paste_sheet_refused"] += 1
                        ltotals["paste_ok"] += 1
                        continue

                    ltotals["paste_bad"] += 1
                    report.append( "  r%d paste(%s->%s): kpcli failed: %s"
                                   % ( ridx, mode, tmeta["rel"], pout.strip().splitlines()[:2] ) )
                    continue

                # Copy any .kicad_pro from tsrc's dir into pdir so kicad-cli uses the same project settings.
                for fn in os.listdir( os.path.dirname( tsrc ) ):
                    if fn.endswith( ".kicad_pro" ):
                        shutil.copy2( os.path.join( os.path.dirname( tsrc ), fn ), os.path.join( pdir, fn ) )

                pasted_sch = os.path.join( pdir, os.path.basename( tsrc ) )
                ok_pup, err_pup = kicad_upgrade( pasted_sch )

                if not ok_pup:
                    ltotals["paste_bad"] += 1
                    report.append( "  r%d paste(%s->%s): kicad-cli sch upgrade failed: %s"
                                   % ( ridx, mode, tmeta["rel"], err_pup.strip().splitlines()[:2] ) )
                    continue

                p_root, p_items = load_sch_items( pasted_sch )

                # Result minus target (both after sch upgrade) by multiset subtraction (handles
                # UUID-less items such as rule_area, table, or upgrade-generated image UUIDs).
                p_all_facts = [ item_fact( it, 0.0, 0.0, True, True ) for it in p_items ]
                bad_exist, p_added = subtract_facts( p_items, p_all_facts, tmeta["facts_keep"] )
                exp_added = [ item_fact( it, x2, y2, False, False ) for it in wrap_items ]
                got_added = [ item_fact( it, 0.0, 0.0, False, False ) for it in p_added ]
                bad_added = compare_multisets( exp_added, got_added )

                # Duplicate reference check: direct instance check + kicad-cli sch erc.
                dup_inst_after = count_instance_dup_refs( pasted_sch )
                dup_inst_grew = dup_inst_after > tmeta["dup_inst"]

                dup_erc_after, _ = count_erc_dup_refs( pasted_sch, os.path.join( pdir, "erc.json" ) )
                dup_erc_grew = ( dup_erc_after is not None ) and ( dup_erc_after > tmeta["dup_erc"] )

                if bad_exist or bad_added or dup_inst_grew or dup_erc_grew:
                    ltotals["paste_bad"] += 1

                    if bad_exist:
                        report.append( "  r%d paste(%s->%s): %d existing diff(s), first %s"
                                       % ( ridx, mode, tmeta["rel"], len( bad_exist ), bad_exist[0] ) )
                    elif bad_added:
                        report.append( "  r%d paste(%s->%s): %d pasted diff(s), first %s"
                                       % ( ridx, mode, tmeta["rel"], len( bad_added ), bad_added[0] ) )
                    elif dup_inst_grew:
                        report.append( "  r%d paste(%s->%s): duplicate references grew %d -> %d"
                                       % ( ridx, mode, tmeta["rel"], tmeta["dup_inst"], dup_inst_after ) )
                    else:
                        report.append( "  r%d paste(%s->%s): ERC duplicate_reference grew %d -> %d"
                                       % ( ridx, mode, tmeta["rel"], tmeta["dup_erc"], dup_erc_after ) )
                else:
                    ltotals["paste_ok"] += 1

                # Netlist check (skip if no annotated non-power symbols or if sheets were pasted).
                wrap_ann_syms = [ it for it in wrap_non_power_syms if not symbol_ref( it ).endswith( "?" ) ]

                if wrap_nets is not None and wrap_ann_syms and not has_sheet:
                    ltotals["net_total"] += 1
                    p_xml = os.path.join( pdir, "pasted.xml" )
                    p_nets, p_net_err = export_xml_nets( pasted_sch, p_xml )

                    if p_nets is None:
                        ltotals["net_bad"] += 1
                        report.append( "  r%d netlist(%s->%s): export failed: %s"
                                       % ( ridx, mode, tmeta["rel"], p_net_err.strip().splitlines()[:2] ) )
                        continue

                    # Map old_ref -> new_ref by matching (lib_id, shifted pos, unit).
                    added_syms = [ it for it in p_added if it[0] == "symbol" and not is_power_symbol( it ) ]
                    added_by_key = collections.defaultdict( list )

                    for it in added_syms:
                        added_by_key[symbol_key_no_ref( it, 0.0, 0.0 )].append( symbol_ref( it ) )

                    ref_map = {}
                    map_ok = True

                    for it in wrap_ann_syms:
                        oref = symbol_ref( it )
                        k = symbol_key_no_ref( it, x2, y2 )
                        cands = added_by_key.get( k, [] )

                        if not cands:
                            for ak, vals in added_by_key.items():
                                if vals and ak[0] == k[0] and ak[2] == k[2] and same_fact( ak[1], k[1] ):
                                    cands = vals
                                    break

                        if not cands:
                            map_ok = False
                            break

                        nref = cands.pop( 0 )
                        ref_map[oref] = nref

                    if not map_ok:
                        ltotals["net_bad"] += 1
                        report.append( "  r%d netlist(%s->%s): could not map all symbol refs"
                                       % ( ridx, mode, tmeta["rel"] ) )
                        continue

                    # Restrict to exact (new_ref, pin) pairs from the copied units (so shared
                    # multi-unit symbols on the target sheet do not mix in pre-existing units' pins).
                    pasted_new_pins = set()

                    for _, pins in wrap_nets:
                        for r, p in pins:
                            if r in ref_map:
                                pasted_new_pins.add( ( ref_map[r], p ) )

                    all_globals = wrap_globals | global_label_names( p_items ) | power_net_names( p_root )

                    def net_is_global_or_power( nname, pins ):
                        if any( r.startswith( "#" ) for r, _ in pins ):
                            return True

                        base = nname.lstrip( "/" )
                        return base in all_globals or nname in all_globals

                    excluded_pins = set()

                    for nname, pins in wrap_nets:
                        if net_is_global_or_power( nname, pins ):
                            for r, p in pins:
                                if r in ref_map:
                                    excluded_pins.add( ( ref_map[r], p ) )

                    for nname, pins in p_nets:
                        if net_is_global_or_power( nname, pins ):
                            for r, p in pins:
                                if ( r, p ) in pasted_new_pins:
                                    excluded_pins.add( ( r, p ) )

                    exp_groups = set()

                    for nname, pins in wrap_nets:
                        mapped = frozenset( ( ref_map[r], p ) for r, p in pins
                                            if r in ref_map and ( ref_map[r], p ) not in excluded_pins )

                        if len( mapped ) >= 2:
                            exp_groups.add( mapped )

                    got_groups = set()

                    for nname, pins in p_nets:
                        mine = frozenset( ( r, p ) for r, p in pins
                                          if ( r, p ) in pasted_new_pins and ( r, p ) not in excluded_pins )

                        if len( mine ) >= 2:
                            got_groups.add( mine )

                    if exp_groups != got_groups:
                        ltotals["net_bad"] += 1
                        missing = exp_groups - got_groups
                        extra = got_groups - exp_groups
                        report.append( "  r%d netlist(%s->%s): missing=%d extra=%d first=%s"
                                       % ( ridx, mode, tmeta["rel"], len( missing ), len( extra ),
                                           next( iter( missing ), next( iter( extra ), () ) ) ) )
                    else:
                        ltotals["net_ok"] += 1

        return rel, report, ltotals

    totals = collections.Counter()

    with concurrent.futures.ThreadPoolExecutor( max_workers=jobs ) as ex:
        for rel, report, ltotals in ex.map( process_file, range( len( valid_files ) ) ):
            totals.update( ltotals )
            print( "%s: %s" % ( rel, "ok" if not report else "%d problem(s)" % len( report ) ) )

            for line in report[:6]:
                print( line )

            sys.stdout.flush()

    print()
    print( "copies: %d of %d loaded and the same in KiCad" % ( totals["copy_ok"], totals["copy_total"] ) )
    print( "pastes: %d of %d loaded and the same in KiCad (including %d cross-project sheet refusals)"
           % ( totals["paste_ok"], totals["paste_total"], totals["paste_sheet_refused"] ) )
    print( "netlists: %d of %d the same in KiCad" % ( totals["net_ok"], totals["net_total"] ) )


if __name__ == "__main__":
    main()
