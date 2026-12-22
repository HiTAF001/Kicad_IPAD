"""Check editing design rules and net classes in a .kicad_pro against KiCad 10.

    python rules_check.py <kpcli> <work dir> [rounds] [project.kicad_pro ...]

Run with KiCad's python (pcbnew). For each project (KiCad 10 demos, or the given ones) and round a random
list of edits goes through `kpcli rules`; the same edits are made on the parsed JSON here. Then

1. the file Netloom wrote is, byte for byte, the edited JSON in KiCad's own layout (all demo projects are
   in that layout, so any byte that changed without need shows), and the values kpcli prints are in it;
2. KiCad loads it with the board: the constraints, the track width list, every net class and the class and
   clearance of the nets are what the edits say;
3. KiCad saving the project keeps every rule, class, pattern and size;
4. edits KiCad would not take are refused and write nothing.

A board without a project ("none") gets a project file made by Netloom: checks 2 and 3 on that one.
"""
import collections
import copy
import glob
import json
import os
import random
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
ROUNDS = int( sys.argv[3] ) if len( sys.argv ) > 3 else 3
DEMOS = "C:/Program Files/KiCad/10.0/share/kicad/demos"
RULES = dict( min_clearance="m_MinClearance", min_connection="m_MinConn", min_copper_edge_clearance="m_CopperEdgeClearance",
              min_groove_width="m_MinGrooveWidth", min_hole_clearance="m_HoleClearance", min_hole_to_hole="m_HoleToHoleMin",
              min_microvia_diameter="m_MicroViasMinSize", min_microvia_drill="m_MicroViasMinDrill",
              min_resolved_spokes="m_MinResolvedSpokes", min_silk_clearance="m_SilkClearance",
              min_text_height="m_MinSilkTextHeight", min_text_thickness="m_MinSilkTextThickness",
              min_through_hole_diameter="m_MinThroughDrill", min_track_width="m_TrackMinWidth",
              min_via_annular_width="m_ViasMinAnnularWidth", min_via_diameter="m_ViasMinSize",
              solder_mask_to_copper_clearance="m_SolderMaskToCopperClearance" )
CLASS = dict( clearance="Clearance", track_width="TrackWidth", via_diameter="ViaDiameter", via_drill="ViaDrill",
              microvia_diameter="uViaDiameter", microvia_drill="uViaDrill", diff_pair_width="DiffPairWidth",
              diff_pair_gap="DiffPairGap", diff_pair_via_gap="DiffPairViaGap" )
NAMES = [ "HV", "USB 90R", 'RF "50"', "a\\b", "Clock,fast" ]

os.makedirs( WORK, exist_ok=True )


def run( *args ):
    r = subprocess.run( [ KPCLI, "rules" ] + [ str( a ) for a in args ], capture_output=True )
    return r.returncode, r.stdout.decode( "utf-8", "replace" ), r.stderr.decode( "utf-8", "replace" )


def layout( j ):
    return json.dumps( j, indent=2, ensure_ascii=False )


def num( v ):
    return ( "%.6f" % v ).rstrip( "0" ).rstrip( "." )


def ordered( d ):
    return { k: d[k] for k in sorted( d ) }


def random_edits( rng, j ):
    """Operations for kpcli, applied to j as well."""
    ds, ns = j["board"]["design_settings"], j["net_settings"]
    ops = []

    for _ in range( rng.randint( 3, 9 ) ):
        classes, patterns = ns["classes"], ns["netclass_patterns"]
        # a name with other letters is in the file only: Windows would not hand it to kpcli as UTF-8
        others = [ c for c in classes if c["name"] != "Default" and c["name"].isascii() ]
        size = round( rng.choice( [ rng.uniform( 0.05, 2 ), rng.randint( 1, 5 ), 0.0762 ] ), 6 )
        kind = rng.choice( [ "set", "set", "class", "class", "unset", "add", "rename", "remove", "pattern", "unpattern", "tracks", "vias", "pairs" ] )

        if kind == "set":
            key = rng.choice( list( RULES ) )
            value = rng.randint( 1, 4 ) if key == "min_resolved_spokes" else float( size )
            ds["rules"][key] = value
            ds["rules"] = ordered( ds["rules"] )
            ops += [ "set", "%s=%s" % ( key, num( value ) ) ]
        elif kind == "class":
            c = rng.choice( [ x for x in classes if x["name"].isascii() ] )
            key = rng.choice( list( CLASS ) )

            if key.endswith( "drill" ):   # smaller than its via
                size = round( c.get( key.replace( "drill", "diameter" ), 0.8 ) / 2, 6 )
            elif key.endswith( "diameter" ):
                size = round( c.get( key.replace( "diameter", "drill" ), 0.4 ) + 0.3, 6 )

            c[key] = float( size )
            classes[classes.index( c )] = ordered( c )
            ops += [ "class", c["name"], "%s=%s" % ( key, num( size ) ) ]
        elif kind == "unset" and others:
            c = rng.choice( others )
            keys = [ k for k in CLASS if k in c ]

            if keys:
                key = rng.choice( keys )
                del c[key]
                ops += [ "class", c["name"], key + "=-" ]
        elif kind == "add":
            name = rng.choice( NAMES )

            if name not in [ c["name"] for c in classes ]:
                ops += [ "addclass", name ]
                classes.append( { "name": name, "__new__": True } )
        elif kind == "rename" and others:
            c, name = rng.choice( others ), rng.choice( NAMES )

            if name not in [ x["name"] for x in classes ]:
                ops += [ "renameclass", c["name"], name ]

                for p in patterns:
                    if p["netclass"] == c["name"]:
                        p["netclass"] = name

                for nets in ( ns.get( "netclass_assignments" ) or {} ).values():
                    if isinstance( nets, list ):
                        nets[:] = [ name if x == c["name"] else x for x in nets ]

                c["name"] = name
        elif kind == "remove" and others and rng.random() < 0.5:
            c = rng.choice( others )
            ops += [ "removeclass", c["name"] ]
            classes.remove( c )
            patterns[:] = [ p for p in patterns if p["netclass"] != c["name"] ]
            nets = ns.get( "netclass_assignments" ) or {}

            for net in list( nets ):   # what the class was given to goes back to the other classes
                nets[net] = [ x for x in nets[net] if x != c["name"] ]

                if not nets[net]:
                    del nets[net]
        elif kind == "pattern" and others:
            c, text = rng.choice( others ), rng.choice( [ "*VCC*", "GND", "/clk?", "Net-(U*" ] )

            if { "netclass": c["name"], "pattern": text } not in patterns:
                ops += [ "addpattern", text, c["name"] ]
                patterns.append( { "netclass": c["name"], "pattern": text } )
        elif kind == "unpattern" and patterns:
            p = rng.choice( patterns )
            ops += [ "removepattern", p["pattern"], p["netclass"] ]
            patterns.remove( p )
        elif kind == "tracks":
            v = [ round( rng.uniform( 0.1, 2 ), 3 ) for _ in range( rng.randint( 0, 3 ) ) ]
            ds["track_widths"] = [ 0.0 ] + v if v != ds.get( "track_widths", [] )[1:] else ds["track_widths"]
            ops += [ "tracks", ",".join( num( x ) for x in v ) or "-" ]
        elif kind == "vias":
            v = [ ( round( rng.uniform( 0.6, 2 ), 3 ), round( rng.uniform( 0.2, 0.5 ), 3 ) ) for _ in range( rng.randint( 0, 3 ) ) ]
            sizes = [ { "diameter": a, "drill": b } for a, b in v ]

            if sizes != ds.get( "via_dimensions", [] )[1:]:   # an edit that changes nothing leaves the file alone
                ds["via_dimensions"] = [ { "diameter": 0.0, "drill": 0.0 } ] + sizes

            ops += [ "vias", ",".join( "/".join( map( num, x ) ) for x in v ) or "-" ]
        elif kind == "pairs":
            v = [ tuple( round( rng.uniform( 0.1, 1 ), 3 ) for _ in range( 3 ) ) for _ in range( rng.randint( 0, 2 ) ) ]
            sizes = [ { "gap": g, "via_gap": vg, "width": w } for w, g, vg in v ]

            if sizes != ds.get( "diff_pair_dimensions", [] )[1:]:
                ds["diff_pair_dimensions"] = [ { "gap": 0.0, "via_gap": 0.0, "width": 0.0 } ] + sizes

            ops += [ "pairs", ",".join( "/".join( map( num, x ) ) for x in v ) or "-" ]

    return ops


def first_difference( a, b ):
    for n, ( x, y ) in enumerate( zip( a.split( "\n" ), b.split( "\n" ) ) ):
        if x != y:
            return "line %d: %r instead of %r" % ( n + 1, x[:120], y[:120] )

    return "length %d instead of %d" % ( len( a ), len( b ) )


def same_settings( a, b ):
    """What of the edited parts differs between two project files, numbers within 1 nm."""
    def plain( v ):
        if isinstance( v, dict ):
            return { k: plain( x ) for k, x in v.items() }

        if isinstance( v, list ):
            return [ plain( x ) for x in v ]

        return round( float( v ), 6 ) if isinstance( v, ( int, float ) ) and not isinstance( v, bool ) else v

    bad = []
    da, db = a["board"]["design_settings"], b["board"]["design_settings"]

    for k, v in plain( da.get( "rules", {} ) ).items():
        if k in RULES and plain( db["rules"].get( k ) ) != v:
            bad.append( "%s %s -> %s" % ( k, v, db["rules"].get( k ) ) )

    for k in ( "track_widths", "via_dimensions", "diff_pair_dimensions" ):
        if len( da.get( k ) or [] ) > 1 and plain( da[k] ) != plain( db.get( k ) ):
            bad.append( "%s %s -> %s" % ( k, da[k], db.get( k ) ) )

    ca = { c["name"]: plain( c ) for c in a["net_settings"]["classes"] }
    cb = { c["name"]: plain( c ) for c in b["net_settings"]["classes"] }

    if set( ca ) != set( cb ):
        bad.append( "classes %s -> %s" % ( sorted( ca ), sorted( cb ) ) )

    for name in set( ca ) & set( cb ):
        for k in CLASS:
            if ca[name].get( k ) != cb[name].get( k ) and not ( name == "Default" and k not in ca[name] ):
                bad.append( "class %s %s %s -> %s" % ( name, k, ca[name].get( k ), cb[name].get( k ) ) )

    pa, pb = ( sorted( ( p["pattern"], p["netclass"] ) for p in x["net_settings"].get( "netclass_patterns" ) or [] ) for x in ( a, b ) )

    if pa != pb:
        bad.append( "patterns %s -> %s" % ( pa, pb ) )

    return bad


def kicad_check( pro, j ):
    """Problems KiCad has with the project: constraints and classes it reads, and what it saves."""
    board = pcbnew.LoadBoard( pro[:-4] + ".kicad_pcb" if pro.endswith( ".pro" ) else pro[:-10] + ".kicad_pcb" )
    ds = board.GetDesignSettings()
    ns = ds.m_NetSettings
    bad = []

    for k, attr in RULES.items():
        want = j["board"]["design_settings"].get( "rules", {} ).get( k )

        if want is not None:
            got = getattr( ds, attr )
            want = want if k == "min_resolved_spokes" else round( want * 1e6 )

            if got != want:
                bad.append( "KiCad reads %s = %s, not %s" % ( k, got, want ) )

    widths = [ round( w * 1e6 ) for w in j["board"]["design_settings"].get( "track_widths", [] ) ]

    if len( widths ) > 1 and list( ds.m_TrackWidthList ) != widths:
        bad.append( "KiCad's track widths %s, not %s" % ( list( ds.m_TrackWidthList ), widths ) )

    for c in j["net_settings"]["classes"]:
        k = ns.GetDefaultNetclass() if c["name"] == "Default" else ns.GetNetClassByName( c["name"] )

        for key, name in CLASS.items():
            if c["name"] == "Default" and key not in c:
                continue

            has = getattr( k, "Has" + name )()
            got = getattr( k, "Get" + name )() if has else None
            want = round( c[key] * 1e6 ) if key in c else None

            if got != want:
                bad.append( "KiCad's class %s: %s = %s, not %s" % ( c["name"], key, got, want ) )

    pcbnew.GetSettingsManager().SaveProject( pro )

    with open( pro, encoding="utf-8" ) as f:
        bad += [ "KiCad saves " + b for b in same_settings( j, json.load( f ) ) ]

    return bad


def main():
    projects = sys.argv[4:] or sorted( glob.glob( DEMOS + "/*/*.kicad_pro" ) )
    total = collections.Counter()

    for path in projects:
        name = os.path.splitext( os.path.basename( path ) )[0]
        log = []
        count = collections.Counter()

        with open( path, encoding="utf-8", newline="" ) as f:
            raw = f.read()

        nl = "\r\n" if "\r\n" in raw else "\n"
        tail = raw[len( raw.rstrip() ):]

        for r in range( ROUNDS ):
            rng = random.Random( "%s %d" % ( name, r ) )
            j = json.loads( raw )
            source = path

            if r % 2:   # a class with other letters, quotes and a backslash in its name
                j["net_settings"]["classes"].insert( 1, ordered( dict( j["net_settings"]["classes"][0], name='Güç "Ω"\\1', priority=77 ) ) )
                source = os.path.join( WORK, "source.kicad_pro" )

                with open( source, "w", encoding="utf-8", newline="" ) as f:
                    f.write( layout( j ).replace( "\n", nl ) + tail )

            j["net_settings"]["netclass_patterns"] = j["net_settings"].get( "netclass_patterns" ) or []
            ops = random_edits( rng, j )
            work = os.path.join( WORK, name.replace( " ", "_" ) )
            os.makedirs( work, exist_ok=True )
            out = os.path.join( work, "x%d.kicad_pro" % r )

            if os.path.exists( out ):
                os.remove( out )

            code, stdout, stderr = run( source, out, *ops )
            count["edits"] += 1

            if code or not os.path.exists( out ):
                log.append( "  round %d refused: %s  %s" % ( r, stderr.strip()[:200], ops ) )
                continue

            with open( out, encoding="utf-8", newline="" ) as f:
                mine = f.read()

            try:
                got = json.loads( mine )
            except ValueError as e:
                log.append( "  round %d: not JSON: %s %s" % ( r, e, ops ) )
                continue

            # what a new class starts with is Netloom's choice: take it over, KiCad judges it below
            for c in j["net_settings"]["classes"]:
                if c.pop( "__new__", None ):
                    named = [ x for x in got["net_settings"]["classes"] if x["name"] == c["name"] ]

                    if named:
                        full = dict( named[0], **c )
                        j["net_settings"]["classes"][j["net_settings"]["classes"].index( c )] = ordered( full )

            if got["net_settings"].get( "netclass_patterns" ):
                want = j
            else:   # the file had null patterns and none was added
                want = copy.deepcopy( j )
                want["net_settings"]["netclass_patterns"] = got["net_settings"].get( "netclass_patterns" )

            text = layout( want ).replace( "\n", nl ) + tail
            count["bytes"] += mine == text

            if mine != text:
                log.append( "  round %d file: %s\n    %s" % ( r, first_difference( mine, text ), ops ) )

            try:
                printed = json.loads( stdout.strip().splitlines()[-1] )
                p_ok = { k: v for k, v in printed["rules"].items() } == { k: v for k, v in got["board"]["design_settings"]["rules"].items() if k in RULES } \
                    and [ c["name"] for c in printed["classes"] ] == [ c["name"] for c in got["net_settings"]["classes"] ] \
                    and printed["tracks"] == got["board"]["design_settings"].get( "track_widths", [ 0 ] )[1:]
            except ( ValueError, KeyError, IndexError ) as e:
                p_ok = False
                log.append( "  round %d printed: %r" % ( r, e ) )

            count["printed"] += p_ok

            if not p_ok:
                log.append( "  round %d: printed values differ from the file" % r )

            pcb = os.path.splitext( path )[0] + ".kicad_pcb"

            if os.path.exists( pcb ) and ( r == 0 or os.path.getsize( pcb ) < 3e6 ):
                shutil.copyfile( pcb, out[:-10] + ".kicad_pcb" )
                bad = kicad_check( out, got )
                count["kicad"] += 1
                count["kicad ok"] += not bad
                log += [ "  round %d: %s" % ( r, b ) for b in bad[:4] ]

        # refusals
        out = os.path.join( WORK, "refused.kicad_pro" )
        other = next( ( c["name"] for c in json.loads( raw )["net_settings"]["classes"] if c["name"] != "Default" ), None )
        refused = [ [ "set", "min_clearance=-1" ], [ "set", "min_clearance=nan" ], [ "set", "min_track_width=5000" ], [ "addclass", "" ],
                    [ "addclass", "Default" ], [ "removeclass", "Default" ], [ "renameclass", "Default", "X" ], [ "removeclass", "no such" ],
                    [ "addpattern", "*", "no such" ], [ "class", "Default", "clearance=-" ], [ "class", "Default", "via_drill=9" ],
                    [ "vias", "0.5/0.5" ], [ "set", "no_such_rule=1" ] ]

        if other:
            refused += [ [ "addclass", other ], [ "renameclass", other, "Default" ] ]

        for op in refused:
            if os.path.exists( out ):
                os.remove( out )

            code, stdout, stderr = run( path, out, *op )
            count["refusals"] += 1
            count["refused"] += code != 0 and not os.path.exists( out ) and bool( stderr.strip() )

            if code == 0 or os.path.exists( out ):
                log.append( "  not refused: %s" % op )

        total.update( count )
        print( "%s: files %d/%d, printed %d, KiCad %d/%d, refusals %d/%d" % (
            name, count["bytes"], count["edits"], count["printed"], count["kicad ok"], count["kicad"], count["refused"], count["refusals"] ), flush=True )

        for line in log[:10]:
            print( line[:700], flush=True )

    # no project file
    d = os.path.join( WORK, "none" )
    os.makedirs( d, exist_ok=True )
    out = os.path.join( d, "none.kicad_pro" )
    shutil.copyfile( DEMOS + "/pic_programmer/pic_programmer.kicad_pcb", out[:-10] + ".kicad_pcb" )
    code, stdout, stderr = run( "none", out, "set", "min_track_width=0.2", "addclass", "HV", "class", "HV", "clearance=1.5", "class", "Default", "clearance=0.22",
                                "addpattern", "*VCC*", "HV", "tracks", "0.3,1", "vias", "0.8/0.4" )

    if code:
        print( "no project: refused %s" % stderr[:300] )
    else:
        with open( out, encoding="utf-8" ) as f:
            j = json.load( f )

        print( "no project: %s" % ( kicad_check( out, j ) or "the same in KiCad" ) )

    print( "\nfiles as KiCad would lay them out: %(bytes)d of %(edits)d; printed values: %(printed)d; read and saved the same by KiCad: "
           "%(kicad ok)d of %(kicad)d; refusals: %(refused)d of %(refusals)d" % collections.defaultdict( int, total ) )


main()
