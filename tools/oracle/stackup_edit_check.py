#!/usr/bin/env python3
# Netloom - PCB design for iPad
# Copyright (C) 2026 Fatih Yenigün
# SPDX-License-Identifier: GPL-3.0-or-later
"""YH0: the stackup editor (`kpcli stackupedit`) checked against KiCad 10.

For every case the edited board must
- read the same in KiCad as in Netloom: pcbnew loads and saves it, er / tan d of masks and
  sublayers come from the IPC-2581 export (stackup_compare.py's reference);
- hold the requested values in KiCad's reading of the file (per sublayer);
- have a board thickness ("(general (thickness))", as pcbnew saves it) equal to the stack total;
- differ from the input only inside "(setup ...)" and "(general ...)";
- keep its values through a save in KiCad (Netloom reads pcbnew's saved file the same), apart
  from what the input already loses that way (KiCad drops er / tan d of a layer without a
  material, as in the sublayers sample's bottom mask);
- come back byte for byte with one undo (kpcli checks that).

Run with KiCad's python.exe (pcbnew):

    "C:/Program Files/KiCad/10.0/bin/python.exe" tools/oracle/stackup_edit_check.py --kpcli build/kpcli
"""

import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile

sys.path.insert( 0, os.path.dirname( os.path.abspath( __file__ ) ) )

import stackup_compare as sc  # noqa: E402

# (board, [ "LAYER|SUB|THICKNESS|MATERIAL|ER|TAN", ... ], copper finish or None)
CASES = [
    ( "samples/pic_programmer.kicad_pcb",
      [ "dielectric 1|0|1.2|RO4350B|3.66|0.0037", "F.Mask|0|0.02|-|3.8|0.025", "F.Cu|0|0.07|-|-|-" ], "ENIG" ),
    ( "samples/ecc83-pp.kicad_pcb", [ "dielectric 1|0|0.8|370HR|4.17|0.0161", "B.Mask|0|-|-|3.5|-" ], None ),
    ( "samples/calc/stackup/sublayers.kicad_pcb",
      [ "dielectric 1|1|0.09|RO4003C|3.55|0.0027", "dielectric 1|2|0.06|1080|3.91|-", "dielectric 2|0|1|-|-|-",
        "dielectric 3|0|-|-|3.9|-", "B.Mask|0|0.02|-|-|-" ], "HAL lead-free" ),
    ( "samples/calc/stackup/rogers.kicad_pcb",
      [ "In1.Cu|0|0.018|-|-|-", "dielectric 2|0|0.3|370HR|4.17|0.0161", "F.Mask|0|-|-|-|0.02" ], None ),
    ( "samples/calc/stackup/default_4.kicad_pcb", [ "dielectric 2|0|0.2|7628|4.4|-", "B.Cu|0|0.07|-|-|-" ],
      "ENIG" ),
    ( "NOSTACK", [ "dielectric 1|0|-|FR408HR|3.69|0.0091", "F.Mask|0|0.015|-|-|-" ], None ),
]


def top_items( text ):
    """Top-level items of a .kicad_pcb as (keyword, start, end), quotes respected."""
    items, depth, start, i, n = [], 0, 0, 0, len( text )

    while i < n:
        ch = text[i]

        if ch == '"':
            i += 1

            while i < n and text[i] != '"':
                i += 2 if text[i] == "\\" else 1
        elif ch == "(":
            depth += 1

            if depth == 2:
                start = i
        elif ch == ")":
            if depth == 2:
                key = re.match( r"\(\s*([^\s()]+)", text[start:start + 64] ).group( 1 )
                items.append( ( key, start, i + 1 ) )

            depth -= 1

        i += 1

    return items


def without( text, keys ):
    out, pos = [], 0

    for key, a, b in top_items( text ):
        if key in keys:
            out.append( text[pos:a] )
            pos = b

    return "".join( out ) + text[pos:]


def saved_by_pcbnew( board, folder ):
    import pcbnew

    copy = os.path.join( folder, "copy.kicad_pcb" )
    shutil.copyfile( board, copy )
    out = os.path.join( folder, "saved.kicad_pcb" )
    pcbnew.SaveBoard( out, pcbnew.LoadBoard( copy ) )

    with open( out, encoding="utf-8" ) as f:
        return out, f.read()


def requested( changes ):
    for spec in changes:
        name, sub, thickness, material, er, tand = spec.split( "|" )
        yield name, int( sub ), thickness, material, er, tand


def main():
    ap = argparse.ArgumentParser( description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter )
    ap.add_argument( "--kpcli", required=True )
    args = ap.parse_args()
    failures = 0

    with tempfile.TemporaryDirectory() as tmp:
        for board, changes, finish in CASES:
            if board == "NOSTACK":
                # pic_programmer without its stackup: KiCad's default stack
                with open( "samples/pic_programmer.kicad_pcb", encoding="utf-8" ) as f:
                    text = f.read()

                board = os.path.join( tmp, "nostack.kicad_pcb" )
                text = re.sub( r"\n\t\t\(stackup\n.*?\n\t\t\)", "", text, count=1, flags=re.S )

                with open( board, "w", encoding="utf-8", newline="" ) as f:
                    f.write( text )

            out = os.path.join( tmp, "edited.kicad_pcb" )
            cmd = [ args.kpcli, "stackupedit", board, out ]

            for c in changes:
                cmd += [ "--set", c ]

            if finish:
                cmd += [ "--finish", finish ]

            run = subprocess.run( cmd, capture_output=True, text=True )
            problems = [] if run.returncode == 0 else [ "kpcli: " + run.stdout.strip().splitlines()[0] ]

            with open( board, encoding="utf-8", newline="" ) as f:
                before = f.read()

            with open( out, encoding="utf-8", newline="" ) as f:
                after = f.read()

            # only setup and general changed
            if without( before, ( "setup", "general" ) ) != without( after, ( "setup", "general" ) ):
                problems.append( "text outside (setup) / (general) changed" )

            # KiCad reads what Netloom reads
            _, ours = sc.netloom_stackup( args.kpcli, out )
            ref = sc.reference_from_pcbnew( out, sc.ipc_values( out ) )
            problems += sc.compare( ours, ref or [], exact_subs=True )

            with tempfile.TemporaryDirectory() as work:
                saved, text = saved_by_pcbnew( out, work )
                tree = sc.parse_sexpr( text )
                layers = sc.stackup_from_sexpr( sc.find( sc.find( tree, "setup" ), "stackup" ) )
                by_name = { l["name"]: l for l in layers }

                # the requested values, sublayer by sublayer, as KiCad saved them
                for name, sub, thickness, material, er, tand in requested( changes ):
                    s = by_name[name]["subs"][sub]

                    for key, want in ( ( "thickness", thickness ), ( "material", material ),
                                       ( "epsilon_r", er ), ( "loss_tangent", tand ) ):
                        if want == "-":
                            continue

                        got = s.get( key )

                        if key == "material":
                            ok = got == want
                        else:
                            ok = got is not None and abs( float( got ) - float( want ) ) < 1e-6

                        if not ok:
                            problems.append( f"{name}/{sub}: {key} {got!r}, asked {want}" )

                if finish:
                    cf = sc.find( sc.find( sc.find( tree, "setup" ), "stackup" ), "copper_finish" )

                    if not cf or cf[1].strip( '"' ) != finish:
                        problems.append( f"copper finish {cf}" )

                # board thickness = stack total
                general = sc.find( tree, "general" )
                th = float( sc.find( general, "thickness" )[1] )
                total = sum( l["thickness"] for l in ours )

                if abs( th - total ) > 1e-6:
                    problems.append( f"board thickness {th} vs stack {total:.4f}" )

                # a save in KiCad keeps the values, except those the input loses the same way
                _, again = sc.netloom_stackup( args.kpcli, saved )
                lost = sc.compare( again, ours, exact_subs=True )

            with tempfile.TemporaryDirectory() as work:
                saved_input, _ = saved_by_pcbnew( board, work )
                _, input_ours = sc.netloom_stackup( args.kpcli, board )
                _, input_again = sc.netloom_stackup( args.kpcli, saved_input )
                already = { p.split( " " )[0] + " " + p.split( " " )[1]
                            for p in sc.compare( input_again, input_ours, exact_subs=True ) }
                problems += [ "after a KiCad save: " + p for p in lost
                              if p.split( " " )[0] + " " + p.split( " " )[1] not in already ]

            status = "ok" if not problems else "DIFF"
            print( f"{status:4s} {os.path.basename( board )}: {len( changes )} changes, total {total:.4f} mm" )

            for p in problems[:12]:
                print( "     " + p )

            failures += bool( problems )

    print( f"{len( CASES ) - failures}/{len( CASES )} cases match" )
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit( main() )
