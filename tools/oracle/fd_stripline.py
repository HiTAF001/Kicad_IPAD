#!/usr/bin/env python3
# Netloom - PCB design for iPad
# Copyright (C) 2026 Fatih Yenigün
# SPDX-License-Identifier: GPL-3.0-or-later
"""Independent field-solver check for the stripline impedance models (YH0).

Solves Laplace's equation for one or two rectangular strips centred between two ground
planes (homogeneous dielectric) with a finite-difference grid and conjugate gradients,
takes the capacitance from the field energy and extrapolates the grid size to zero
(Richardson). Z = eta0 / ( C / eps0 ) / sqrt( er ).

Used where KiCad's own calculator is not a usable reference (coupled stripline, see
docs/allegro-denklik.md). Needs numpy; KiCad's bundled python.exe has it:

    "C:/Program Files/KiCad/10.0/bin/python.exe" tools/oracle/fd_stripline.py \
        [--kpcli build/kpcli] [--offset] er b t w s [a] [er b t w s [a] ...]

All lengths in mm and multiples of --unit (default 0.005 mm). Prints even / odd / single
impedances and, with --kpcli, the closed-form values from `kpcli zcalc` next to them.
"""

import argparse
import math
import os
import subprocess
import sys
import tempfile

import numpy as np

ETA0 = 376.730313668


def solve_capacitance( nb, nt, nw, ngap, mode, nside, na=None, tol=1e-10, maxit=20000 ):
    """C / eps0 per strip for one grid. All sizes in cells.

    nb = plane spacing, nt = strip thickness, nw = strip width, ngap = half the gap
    (strip starts ngap cells from the symmetry plane x = 0), nside = free space beside
    the strip. mode: 'even' (magnetic wall at x = 0), 'odd' (electric wall at x = 0).
    na = gap between the upper plane and the top of the strip (None = centred).
    """
    ny = nb
    nx = ngap + nw + nside
    phi = np.zeros( ( ny + 1, nx + 1 ) )
    fixed = np.zeros_like( phi, dtype=bool )
    fixed[0, :] = True
    fixed[ny, :] = True

    y0 = ( nb - nt ) // 2 if na is None else nb - na - nt
    strip = ( slice( y0, y0 + nt + 1 ), slice( ngap, ngap + nw + 1 ) )
    fixed[strip] = True
    phi[strip] = 1.0

    if mode == "odd":
        fixed[:, 0] = True

    free = ~fixed

    def apply( p ):
        # 5-point Laplacian, mirror (Neumann) at x = 0 and x = nx.
        left = np.empty_like( p )
        right = np.empty_like( p )
        left[:, 1:] = p[:, :-1]
        left[:, 0] = p[:, 1]
        right[:, :-1] = p[:, 1:]
        right[:, -1] = p[:, -2]
        up = np.zeros_like( p )
        down = np.zeros_like( p )
        up[1:, :] = p[:-1, :]
        down[:-1, :] = p[1:, :]
        out = 4.0 * p - left - right - up - down
        out[fixed] = 0.0
        return out

    r = -apply( phi )
    p = r.copy()
    rr = float( np.sum( r * r ) )
    rr0 = rr

    for _ in range( maxit ):
        ap = apply( p )
        alpha = rr / float( np.sum( p * ap ) )
        phi += alpha * p
        r -= alpha * ap
        rr_new = float( np.sum( r * r ) )

        if rr_new < tol * tol * rr0:
            break

        p = r + ( rr_new / rr ) * p
        rr = rr_new

    # Field energy: sum of squared differences over all grid edges. The column x = 0 is
    # shared with the mirror image, so its vertical edges count half.
    dx = np.diff( phi, axis=1 )
    dy = np.diff( phi, axis=0 )
    wy = np.ones( dy.shape[1] )
    wy[0] = 0.5
    wy[-1] = 0.5
    return float( np.sum( dx * dx ) + np.sum( dy * dy * wy ) )


def impedances( er, b, t, w, s, unit, a=None, levels=( 1, 2, 4 ) ):
    dims = ( b, t, w, s / 2.0 ) + ( () if a is None else ( a, ) )
    cells = [ round( v / unit ) for v in dims ]

    for v, n in zip( dims, cells ):
        if abs( v / unit - n ) > 1e-9:
            raise SystemExit( f"{v} mm is not a multiple of the {unit} mm unit" )

    if a is None and ( cells[0] - cells[1] ) % 2:
        raise SystemExit( "plane spacing minus thickness must be an even number of units" )

    out = {}

    for mode, gap in ( ( "even", cells[3] ), ( "odd", cells[3] ), ( "single", 0 ) ):
        cs = []

        for k in levels:
            nb, nt, nw, ng = ( c * k for c in cells[:4] )
            na = None if a is None else cells[4] * k
            side = 3 * nb

            if mode == "single":
                # Isolated strip: half of it, magnetic wall through its centre.
                c = 2.0 * solve_capacitance( nb, nt, nw // 2, 0, "even", side, na )
            else:
                c = solve_capacitance( nb, nt, nw, ng, mode, side, na )

            cs.append( c )

        # Richardson with the observed convergence order of the last three levels.
        c1, c2, c3 = cs[-3:]
        q = ( c1 - c2 ) / ( c2 - c3 ) if c2 != c3 else 2.0
        order = math.log( q, 2 ) if q > 1.0 else 1.0
        cinf = c3 + ( c3 - c2 ) / ( 2.0 ** order - 1.0 )
        out[mode] = ETA0 / cinf / math.sqrt( er )
        out[mode + "_order"] = order

    return out


def key_pair( er, b, t, w, s, a ):
    if a is None:
        return f"csl {er:g} {b:g} {t:g} {w:g} {s:g} 1e9"

    return f"csla {er:g} {b:g} {t:g} {w:g} {s:g} {a:g} 1e9"


def key_single( er, b, t, w, a ):
    return f"sl {er:g} {b:g} {t:g} {w:g} {( b - t ) / 2 if a is None else a:g} 1e9"


def main():
    ap = argparse.ArgumentParser( description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter )
    ap.add_argument( "--unit", type=float, default=0.005 )
    ap.add_argument( "--kpcli", help="kpcli executable for the closed-form values" )
    ap.add_argument( "--offset", action="store_true",
                     help="cases are er b t w s a, a = gap between the upper plane and the strips" )
    ap.add_argument( "values", nargs="+", type=float, help="er b t w s [a], repeated" )
    args = ap.parse_args()
    n = 6 if args.offset else 5

    if len( args.values ) % n:
        ap.error( f"give {n} values per case" )

    cases = [ ( args.values[i:i + n] + [ None ] )[:6] for i in range( 0, len( args.values ), n ) ]
    closed = {}

    if args.kpcli:
        with tempfile.NamedTemporaryFile( "w", suffix=".txt", delete=False ) as f:
            for er, b, t, w, s, a in cases:
                f.write( key_pair( er, b, t, w, s, a ) + "\n" )
                f.write( key_single( er, b, t, w, a ) + "\n" )

            name = f.name

        try:
            text = subprocess.run( [ args.kpcli, "zcalc", name ], capture_output=True, text=True,
                                   check=True ).stdout
        finally:
            os.unlink( name )

        for line in text.splitlines():
            head, _, res = line.partition( " -> " )
            closed[head.strip()] = dict( kv.split( "=" ) for kv in res.split() )

    for er, b, t, w, s, a in cases:
        z = impedances( er, b, t, w, s, args.unit, a )
        line = f"er={er:g} b={b:g} t={t:g} w={w:g} s={s:g}" + ( "" if a is None else f" a={a:g}" ) + \
               f": field z0e={z['even']:.3f} z0o={z['odd']:.3f} single={z['single']:.3f}"

        if closed:
            c = closed.get( key_pair( er, b, t, w, s, a ), {} )
            sl = closed.get( key_single( er, b, t, w, a ), {} )

            if c:
                ze, zo = float( c["z0e"] ), float( c["z0o"] )
                line += f" | netloom z0e={ze:.3f} ({( ze / z['even'] - 1 ) * 100:+.2f}%)" \
                        f" z0o={zo:.3f} ({( zo / z['odd'] - 1 ) * 100:+.2f}%)"

            if sl:
                zs = float( sl["z0"] )
                line += f" single={zs:.3f} ({( zs / z['single'] - 1 ) * 100:+.2f}%)"

        print( line, flush=True )


if __name__ == "__main__":
    sys.exit( main() )
