#!/usr/bin/env python3
# Netloom - PCB design for iPad
# Copyright (C) 2026 Fatih Yenigün
# SPDX-License-Identifier: GPL-3.0-or-later
"""Checks `kpcli stackup` against KiCad 10 (YH0).

Reference, per board:
- the file has a stackup: pcbnew loads and saves the board; the stackup KiCad writes back
  (with its defaults filled in) gives layers, types, thickness and materials. KiCad's writer
  drops epsilon_r / loss_tangent of a solder mask or sublayer without a material, so for
  boards under --ipc-limit MB those come from `kicad-cli pcb export ipc2581` (which has the
  values per sublayer); on bigger boards they are not compared.
- no stackup in the file: the IPC-2581 export alone, whose stackup section is KiCad's
  default stack for the board.
KiCad 10's IPC-2581 exporter writes the first sublayer's thickness and material for every
sublayer, so those always come from pcbnew.

Run with KiCad's Python (it has pcbnew):

    "C:/Program Files/KiCad/10.0/bin/python.exe" tools/oracle/stackup_compare.py \
        --kpcli build/kpcli [--synthetic DIR] boards...

--synthetic DIR writes test boards with sublayers, missing values and default stacks
(2-8 copper layers) into DIR and checks them too.
"""

import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile

KICAD_CLI = os.environ.get( "KICAD_CLI", "C:/Program Files/KiCad/10.0/bin/kicad-cli.exe" )


# ---- minimal S-expression reader ------------------------------------------------------------

TOKEN = re.compile( r'\(|\)|"(?:[^"\\]|\\.)*"|[^\s()"]+' )


def parse_sexpr( text ):
    stack = [ [] ]

    for tok in TOKEN.findall( text ):
        if tok == "(":
            stack.append( [] )
        elif tok == ")":
            done = stack.pop()
            stack[-1].append( done )
        elif tok.startswith( '"' ):
            stack[-1].append( bytes( tok[1:-1], "utf-8" ).decode( "unicode_escape" ) )
        else:
            stack[-1].append( tok )

    return stack[0][0]


def find( node, key ):
    for c in node:
        if isinstance( c, list ) and c and c[0] == key:
            return c

    return None


def stackup_from_sexpr( stackup ):
    """Layers with their raw sublayers; values the file does not give are missing."""
    layers = []

    for item in stackup[1:]:
        if not ( isinstance( item, list ) and item and item[0] == "layer" ):
            continue

        layer = { "name": item[1], "type": "", "subs": [ {} ] }

        for c in item[2:]:
            if c == "addsublayer":
                layer["subs"].append( {} )
            elif isinstance( c, list ) and c:
                if c[0] == "type":
                    layer["type"] = c[1]
                elif c[0] in ( "thickness", "epsilon_r", "loss_tangent" ):
                    layer["subs"][-1][c[0]] = float( c[1] )
                elif c[0] == "material":
                    layer["subs"][-1]["material"] = c[1]

        layers.append( layer )

    return layers


def summarise( layer ):
    """Totals of one layer; er / tand are None when a sublayer's value is unknown."""
    subs = layer["subs"]
    t = sum( s.get( "thickness", 0.0 ) for s in subs )
    copper = layer["type"] == "copper"

    def weighted( key, default ):
        if layer["type"] in ( "core", "prepreg" ) or "Solder Mask" in layer["type"]:
            if any( key not in s for s in subs ):
                return None
        else:
            return default

        if t > 0:
            return sum( s.get( "thickness", 0.0 ) * s[key] for s in subs ) / t

        return subs[0][key]

    return {
        "name": layer["name"],
        "type": layer["type"],
        "thickness": t,
        "material": "" if copper else subs[0].get( "material", "" ),
        "er": None if copper else weighted( "epsilon_r", 1.0 ),
        "tand": None if copper else weighted( "loss_tangent", 0.0 ),
        "sub": len( subs ),
    }


# ---- references -----------------------------------------------------------------------------

def reference_from_pcbnew( board, ipc_values ):
    import pcbnew

    with tempfile.TemporaryDirectory() as tmp:
        # Load a copy: pcbnew writes a .kicad_prl next to the board it opens.
        copy = os.path.join( tmp, "board.kicad_pcb" )
        shutil.copyfile( board, copy )
        out = os.path.join( tmp, "saved.kicad_pcb" )
        pcbnew.SaveBoard( out, pcbnew.LoadBoard( copy ) )

        with open( out, encoding="utf-8" ) as f:
            tree = parse_sexpr( f.read() )

    setup = find( tree, "setup" )
    stackup = find( setup, "stackup" ) if setup else None

    if not stackup:
        return None

    layers = stackup_from_sexpr( stackup )

    if ipc_values:
        dielectrics, masks = ipc_values
        k = 0

        for layer in layers:
            if layer["type"] in ( "core", "prepreg" ):
                values = dielectrics[k] if k < len( dielectrics ) else []
                k += 1

                for sub, ( er, tand ) in zip( layer["subs"], values ):
                    sub["epsilon_r"], sub["loss_tangent"] = er, tand
            elif layer["name"] in masks:
                layer["subs"][0]["epsilon_r"], layer["subs"][0]["loss_tangent"] = masks[layer["name"]]

    return [ summarise( layer ) for layer in layers ]


IPC_NAMES = { "F.Silkscreen": "F.SilkS", "B.Silkscreen": "B.SilkS" }
IPC_TYPES = { "F.Silkscreen": "Top Silk Screen", "F.Paste": "Top Solder Paste", "F.Mask": "Top Solder Mask",
              "B.Mask": "Bottom Solder Mask", "B.Paste": "Bottom Solder Paste",
              "B.Silkscreen": "Bottom Silk Screen" }


def ipc_xml( board ):
    with tempfile.TemporaryDirectory() as tmp:
        copy = os.path.join( tmp, "board.kicad_pcb" )   # kicad-cli also leaves a .kicad_prl
        shutil.copyfile( board, copy )
        out = os.path.join( tmp, "board.xml" )
        subprocess.run( [ KICAD_CLI, "pcb", "export", "ipc2581", "-o", out, copy ], check=True,
                        capture_output=True )

        with open( out, encoding="utf-8" ) as f:
            return f.read()


def ipc_specs( xml ):
    specs = {}

    for m in re.finditer( r'<Spec name="([^"]+)">(.*?)</Spec>', xml, re.S ):
        body = m.group( 2 )
        spec = { "texts": re.findall( r'<Property text="([^"]*)"', body ) }

        for kind, key in ( ( "DIELECTRIC_CONSTANT", "er" ), ( "LOSS_TANGENT", "tand" ) ):
            v = re.search( r'type="' + kind + r'"[^>]*>\s*<Property value="([^"]+)"', body )

            if v:
                spec[key] = float( v.group( 1 ) )

        specs[m.group( 1 )] = spec

    return specs


def ipc_stack( xml ):
    return [ ( m.group( 1 ), float( m.group( 2 ) ), m.group( 3 ) )
             for m in re.finditer( r'<StackupLayer layerOrGroupRef="([^"]+)" thickness="([^"]+)"[^>]*>\s*'
                                   r'<SpecRef id="([^"]+)"', xml ) ]


def ipc_values( board ):
    """Per-sublayer (er, tand) of every dielectric, and (er, tand) of the solder masks."""
    xml = ipc_xml( board )
    specs = ipc_specs( xml )
    dielectrics, masks = [], {}

    for ref, _, spec_id in ipc_stack( xml ):
        spec = specs.get( spec_id, {} )
        value = ( spec.get( "er", 1.0 ), spec.get( "tand", 0.0 ) )

        if re.fullmatch( r"DIELECTRIC_\d+", ref ):
            dielectrics.append( [ value ] )
        elif ref.startswith( "DIELECTRIC_" ) and dielectrics:
            dielectrics[-1].append( value )
        elif ref in ( "F.Mask", "B.Mask" ):
            masks[ref] = value

    return dielectrics, masks


def reference_from_ipc( board ):
    xml = ipc_xml( board )
    specs = ipc_specs( xml )
    layers = []
    dielectric = 0

    for ref, thickness, spec_id in ipc_stack( xml ):
        if ref.startswith( "COATING_" ):
            continue

        spec = specs.get( spec_id, { "texts": [] } )
        texts = spec["texts"]

        if ref.startswith( "DIELECTRIC_" ):
            dielectric += 1
            kind = next( ( t[7:] for t in texts if t.startswith( "Type : " ) ), "" )
            layers.append( { "name": f"dielectric {dielectric}", "type": kind, "thickness": thickness,
                             "material": texts[0] if texts else "", "er": spec.get( "er", 1.0 ),
                             "tand": spec.get( "tand", 0.0 ), "sub": 1 } )
        elif ref.endswith( ".Cu" ):
            layers.append( { "name": ref, "type": "copper", "thickness": thickness, "material": "", "er": None,
                             "tand": None, "sub": 1 } )
        else:
            mask = "Mask" in ref
            layers.append( { "name": IPC_NAMES.get( ref, ref ), "type": IPC_TYPES.get( ref, "" ),
                             "thickness": thickness, "material": None, "er": spec.get( "er", 1.0 ) if mask else 1.0,
                             "tand": spec.get( "tand", 0.0 ), "sub": 1 } )

    return layers


# ---- kpcli ----------------------------------------------------------------------------------

LINE = re.compile( r'^  (\S+(?: \d+)?)\s+(.+?)\s+(\d+\.\d+)(?:\s+material="([^"]*)" er=(\S+) tand=(\S+) sub=(\d+))?$' )


def netloom_stackup( kpcli, board ):
    text = subprocess.run( [ kpcli, "stackup", board ], capture_output=True, text=True, check=True ).stdout
    from_file = "from file" in text.splitlines()[0]
    layers = []

    for line in text.splitlines()[1:]:
        m = LINE.match( line )

        if not m:
            continue

        copper = m.group( 2 ) == "copper"
        layers.append( { "name": m.group( 1 ), "type": m.group( 2 ), "thickness": float( m.group( 3 ) ),
                         "material": "" if copper else m.group( 4 ),
                         "er": None if copper else float( m.group( 5 ) ),
                         "tand": None if copper else float( m.group( 6 ) ),
                         "sub": 1 if copper else int( m.group( 7 ) ) } )

    return from_file, layers


def compare( ours, ref, exact_subs ):
    problems = []

    if len( ours ) != len( ref ):
        return [ f"{len( ours )} layers vs {len( ref )}" ]

    for a, b in zip( ours, ref ):
        for key in ( "name", "type", "material" ):
            if b[key] is not None and a[key] != b[key]:
                problems.append( f"{b['name']}: {key} {a[key]!r} vs {b[key]!r}" )

        for key, tol in ( ( "thickness", 6e-5 ), ( "er", 6e-3 ), ( "tand", 6e-5 ) ):
            if b[key] is not None and a[key] is not None and abs( a[key] - b[key] ) > tol:
                problems.append( f"{b['name']}: {key} {a[key]} vs {b[key]}" )

        if exact_subs and a["sub"] != b["sub"]:
            problems.append( f"{b['name']}: {a['sub']} sublayers vs {b['sub']}" )

    return problems


# ---- synthetic boards -----------------------------------------------------------------------

SYNTHETIC = {
    "sublayers": '''(stackup
        (layer "F.SilkS" (type "Top Silk Screen"))
        (layer "F.Paste" (type "Top Solder Paste"))
        (layer "F.Mask" (type "Top Solder Mask") (thickness 0.015))
        (layer "F.Cu" (type "copper") (thickness 0.035))
        (layer "dielectric 1" (type "prepreg") (thickness 0.1) (material "PR7628") (epsilon_r 4.4)
            (loss_tangent 0.018) addsublayer (thickness 0.08) (material "PR2116") (epsilon_r 4.2)
            (loss_tangent 0.015) addsublayer (thickness 0.05 locked))
        (layer "In1.Cu" (type "copper") (thickness 0.018))
        (layer "dielectric 2" (type "core") (thickness 1.065 locked) (material "FR4"))
        (layer "In2.Cu" (type "copper") (thickness 0.018))
        (layer "dielectric 3" (type "prepreg") (thickness 0.18) (epsilon_r 3.7) (loss_tangent 0.004))
        (layer "B.Cu" (type "copper") (thickness 0.035))
        (layer "B.Mask" (type "Bottom Solder Mask") (thickness 0.01) (epsilon_r 3.8) (loss_tangent 0.025))
        (layer "B.Paste" (type "Bottom Solder Paste"))
        (layer "B.SilkS" (type "Bottom Silk Screen"))
        (copper_finish "ENIG")
        (dielectric_constraints no))''',
    "rogers": '''(stackup
        (layer "F.Mask" (type "Top Solder Mask") (thickness 0.02) (epsilon_r 3.5))
        (layer "F.Cu" (type "copper") (thickness 0.035))
        (layer "dielectric 1" (type "core") (thickness 0.508) (material "RO4350B") (epsilon_r 3.66)
            (loss_tangent 0.0037))
        (layer "In1.Cu" (type "copper") (thickness 0.035))
        (layer "dielectric 2" (type "prepreg") (thickness 0.4) (material "FR408HR") (epsilon_r 3.68)
            (loss_tangent 0.0092))
        (layer "In2.Cu" (type "copper") (thickness 0.035))
        (layer "dielectric 3" (type "core") (thickness 0.508) (material "RO4350B") (epsilon_r 3.66)
            (loss_tangent 0.0037))
        (layer "B.Cu" (type "copper") (thickness 0.035))
        (layer "B.Mask" (type "Bottom Solder Mask") (thickness 0.02))
        (copper_finish "Immersion silver"))''',
}


def make_synthetic( kpcli, folder ):
    os.makedirs( folder, exist_ok=True )
    boards = []

    for n in ( 2, 4, 6, 8 ):
        path = os.path.join( folder, f"default_{n}.kicad_pcb" )
        subprocess.run( [ kpcli, "newboard", path, str( n ) ], check=True, capture_output=True )
        boards.append( path )

    for name, stackup in SYNTHETIC.items():
        base = os.path.join( folder, f"default_4.kicad_pcb" )

        with open( base, encoding="utf-8" ) as f:
            text = f.read()

        path = os.path.join( folder, f"{name}.kicad_pcb" )

        with open( path, "w", encoding="utf-8", newline="\n" ) as f:
            f.write( text.replace( "\t(setup\n", "\t(setup\n\t\t" + stackup + "\n", 1 ) )

        boards.append( path )

    return boards


def main():
    ap = argparse.ArgumentParser( description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter )
    ap.add_argument( "--kpcli", required=True )
    ap.add_argument( "--synthetic", help="folder for generated test boards" )
    ap.add_argument( "--ipc-limit", type=float, default=1.0,
                     help="take er / tand from the IPC-2581 export for boards below this size (MB)" )
    ap.add_argument( "boards", nargs="*" )
    args = ap.parse_args()

    boards = list( args.boards )

    if args.synthetic:
        boards += make_synthetic( args.kpcli, args.synthetic )

    failed = 0

    for board in boards:
        from_file, ours = netloom_stackup( args.kpcli, board )
        small = os.path.getsize( board ) < args.ipc_limit * 1e6
        ref = None
        source = "pcbnew"

        if from_file:
            ref = reference_from_pcbnew( board, ipc_values( board ) if small else None )
            source = "pcbnew + ipc2581" if small else "pcbnew"

        if ref is None:
            ref = reference_from_ipc( board )
            source = "ipc2581"

        problems = compare( ours, ref, exact_subs=source != "ipc2581" )
        status = "ok" if not problems else "DIFF"
        print( f"{status:4s} {os.path.basename( board )}: {len( ours )} layers "
               f"({'file' if from_file else 'default'}, reference {source})" )

        for p in problems[:12]:
            print( "     " + p )

        failed += bool( problems )

    print( f"{len( boards ) - failed}/{len( boards )} boards match" )
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit( main() )
