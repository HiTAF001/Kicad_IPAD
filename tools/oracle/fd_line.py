#!/usr/bin/env python3
# Netloom - PCB design for iPad
# Copyright (C) 2026 Fatih Yenigün
# SPDX-License-Identifier: GPL-3.0-or-later
"""Independent quasi-static field solver for single PCB lines in layered dielectrics (YH0).

Solves the 2-D Laplace equation on a graded tensor-product grid (finite volumes, 5-point
stencil, permittivity per cell), half domain with a magnetic wall through the strip centre.
The capacitance comes from the field energy, once with the dielectrics (C) and once in air
(C0); both are extrapolated to zero grid size (Richardson over three nested grids).

    Z0 = eta0 / sqrt( C * C0 ) (C, C0 per eps0),   eps_eff = C / C0

Structures (lengths in mm; the open side is closed by a far ground lid):

    ms   er h t w          microstrip, plane at y = 0, air above
    ems  er h t w d        embedded microstrip: dielectric er also d thick above the strip
    cms2 er h t w d er2    coated microstrip: a cover of er2, d thick over the strip top
    cpwg er h t w s        grounded coplanar waveguide (side grounds at gap s, plane below)
    cpw  er h t w s        coplanar waveguide on a substrate h thick, no plane below

Used where KiCad has no model or no usable one; core/src/field_solver.cpp is the same method with
faster settings (samples/calc/line_field.txt). Needs numpy (KiCad's python.exe has it):

    "C:/Program Files/KiCad/10.0/bin/python.exe" tools/oracle/fd_line.py \
        [--kpcli build/kpcli] [--fine 0.002] ems 4.3 0.2 0.035 0.3 0.1  cpwg 4.3 0.2 0.035 0.3 0.15
"""

import argparse
import math
import os
import subprocess
import sys
import tempfile

import numpy as np

ETA0 = 376.730313668


def graded( a, b, fine, coarse, growth=1.25 ):
    """Points strictly inside ( a, b ): spacing 'fine' at both ends, growing to 'coarse'."""
    length = b - a

    if length <= 2.0 * fine:
        n = max( 1, int( round( length / fine ) ) )
        return [ a + length * k / n for k in range( 1, n ) ]

    steps = []
    h = fine
    total = 0.0

    # one side, mirrored: grow until half the interval is covered
    while total + h < length / 2.0:
        steps.append( h )
        total += h
        h = min( h * growth, coarse )

    rest = length - 2.0 * total
    n_mid = max( 1, int( math.ceil( rest / coarse ) ) )
    widths = steps + [ rest / n_mid ] * n_mid + steps[::-1]
    pts = []
    x = a

    for wdt in widths[:-1]:
        x += wdt
        pts.append( x )

    return pts


def axis( breaks, fine, coarse ):
    breaks = sorted( set( round( v, 9 ) for v in breaks ) )
    out = [ breaks[0] ]

    for a, b in zip( breaks, breaks[1:] ):
        out += graded( a, b, fine, coarse )
        out.append( b )

    return np.array( out )


def refine( xs ):
    mid = 0.5 * ( xs[:-1] + xs[1:] )
    out = np.empty( 2 * len( xs ) - 1 )
    out[0::2] = xs
    out[1::2] = mid
    return out


class Geometry:
    """Rectangles of metal (potential 1 or 0) and dielectric layers in y."""

    def __init__( self ):
        self.metal = []        # ( x0, x1, y0, y1, volts )
        self.layers = []       # ( y0, y1, er ), later ones win where they overlap
        self.xbreaks = [ 0.0 ]
        self.ybreaks = [ 0.0 ]
        self.bottom_ground = True

    def eps( self, xc, yc, use_dielectric ):
        e = np.ones( ( len( yc ), len( xc ) ) )

        if not use_dielectric:
            return e

        for y0, y1, er in self.layers:
            rows = ( yc > y0 ) & ( yc < y1 )
            e[rows, :] = er

        return e


def solve( geo, xs, ys, use_dielectric, guess=None, tol=1e-10, maxit=200000 ):
    nx, ny = len( xs ), len( ys )
    hx = np.diff( xs )
    hy = np.diff( ys )
    xc = 0.5 * ( xs[:-1] + xs[1:] )
    yc = 0.5 * ( ys[:-1] + ys[1:] )
    e = geo.eps( xc, yc, use_dielectric )          # ( ny-1, nx-1 )

    # horizontal edge (j, i)-(j, i+1): cells (j-1, i) and (j, i) above / below it
    wx = np.zeros( ( ny, nx - 1 ) )
    wx[:-1, :] += e * hy[:, None] / 2.0
    wx[1:, :] += e * hy[:, None] / 2.0
    wx /= hx[None, :]

    # vertical edge (j, i)-(j+1, i): cells (j, i-1) and (j, i)
    wy = np.zeros( ( ny - 1, nx ) )
    wy[:, :-1] += e * hx[None, :] / 2.0
    wy[:, 1:] += e * hx[None, :] / 2.0
    wy /= hy[:, None]

    phi = np.zeros( ( ny, nx ) ) if guess is None else guess.copy()
    fixed = np.zeros( ( ny, nx ), dtype=bool )
    value = np.zeros( ( ny, nx ) )
    X, Y = np.meshgrid( xs, ys )
    eps_geo = 1e-12

    for x0, x1, y0, y1, volts in geo.metal:
        m = ( X >= x0 - eps_geo ) & ( X <= x1 + eps_geo ) & ( Y >= y0 - eps_geo ) & ( Y <= y1 + eps_geo )
        fixed |= m
        value[m] = volts

    if geo.bottom_ground:
        fixed[0, :] = True
        value[0, :] = 0.0

    fixed[-1, :] = True        # far lid
    value[-1, :] = 0.0
    phi[fixed] = value[fixed]

    diag = np.zeros( ( ny, nx ) )
    diag[:, :-1] += wx
    diag[:, 1:] += wx
    diag[:-1, :] += wy
    diag[1:, :] += wy
    diag[fixed] = 1.0

    def apply( p ):
        fx = wx * ( p[:, 1:] - p[:, :-1] )
        fy = wy * ( p[1:, :] - p[:-1, :] )
        out = np.zeros_like( p )
        out[:, :-1] -= fx
        out[:, 1:] += fx
        out[:-1, :] -= fy
        out[1:, :] += fy
        out[fixed] = 0.0
        return out

    r = -apply( phi )
    z = r / diag
    p = z.copy()
    rz = float( np.sum( r * z ) )
    r0 = math.sqrt( float( np.sum( r * r ) ) ) or 1.0

    for _ in range( maxit ):
        ap = apply( p )
        alpha = rz / float( np.sum( p * ap ) )
        phi += alpha * p
        r -= alpha * ap

        if math.sqrt( float( np.sum( r * r ) ) ) < tol * r0:
            break

        z = r / diag
        rz_new = float( np.sum( r * z ) )
        p = z + ( rz_new / rz ) * p
        rz = rz_new

    energy = float( np.sum( wx * np.diff( phi, axis=1 ) ** 2 ) + np.sum( wy * np.diff( phi, axis=0 ) ** 2 ) )
    return 2.0 * energy, phi       # full line = twice the half domain


def upsample( phi ):
    ny, nx = phi.shape
    out = np.zeros( ( 2 * ny - 1, 2 * nx - 1 ) )
    out[0::2, 0::2] = phi
    out[0::2, 1::2] = 0.5 * ( phi[:, :-1] + phi[:, 1:] )
    out[1::2, :] = 0.5 * ( out[0:-2:2, :] + out[2::2, :] )
    return out


def richardson( cs ):
    c1, c2, c3 = cs[-3:]
    q = ( c1 - c2 ) / ( c2 - c3 ) if c2 != c3 else 4.0
    order = math.log( q, 2 ) if q > 1.0 else 1.0
    return c3 + ( c3 - c2 ) / ( 2.0 ** order - 1.0 ), order


def build( kind, v ):
    """Half-domain geometry (x >= 0, magnetic wall at x = 0) of one structure."""
    g = Geometry()
    er, h, t, w = v[0], v[1], v[2], v[3]
    hw = w / 2.0
    span = max( h, w )

    # a floating substrate (cpw) has air below it down to the domain's bottom edge
    below = 25.0 * span if kind == "cpw" else 0.0
    y0s = below + h
    y1s = y0s + t
    xmax = hw + 25.0 * span

    if kind in ( "ms", "cpwg", "cpw" ):
        g.layers = [ ( below, below + h, er ) ]
    elif kind == "ems":
        d = v[4]
        g.layers = [ ( 0.0, y1s + d, er ) ]
        g.ybreaks.append( y1s + d )
    elif kind == "cms2":
        d, er2 = v[4], v[5]
        g.layers = [ ( 0.0, h, er ), ( h, y1s + d, er2 ) ]
        g.ybreaks.append( y1s + d )
    else:
        raise SystemExit( "unknown structure " + kind )

    if kind == "cpw":
        g.bottom_ground = False
        g.ybreaks += [ 0.0, below ]

    g.metal.append( ( 0.0, hw, y0s, y1s, 1.0 ) )
    g.xbreaks += [ hw, xmax ]
    g.ybreaks += [ y0s, y1s, y1s + 25.0 * span ]

    if kind in ( "cpwg", "cpw" ):
        s = v[4]
        g.metal.append( ( hw + s, xmax, y0s, y1s, 0.0 ) )
        g.xbreaks.append( hw + s )

    return g


def line( kind, v, fine, levels=3 ):
    g = build( kind, v )
    coarse_x = max( g.xbreaks ) / 12.0
    coarse_y = max( g.ybreaks ) / 12.0
    xs = axis( g.xbreaks, fine * 2 ** ( levels - 1 ), coarse_x )
    ys = axis( g.ybreaks, fine * 2 ** ( levels - 1 ), coarse_y )
    out = {}

    for name, diel in ( ( "c", True ), ( "c0", False ) ):
        cs = []
        guess = None
        gx, gy = xs, ys

        for k in range( levels ):
            c, phi = solve( g, gx, gy, diel, guess )
            cs.append( c )

            if k + 1 < levels:
                guess = upsample( phi )
                gx, gy = refine( gx ), refine( gy )

        out[name], out[name + "_order"] = richardson( cs )
        out[name + "_n"] = len( gx ) * len( gy )

    out["z0"] = ETA0 / math.sqrt( out["c"] * out["c0"] )
    out["eeff"] = out["c"] / out["c0"]
    return out


NARGS = { "ms": 4, "ems": 5, "cms2": 6, "cpwg": 5, "cpw": 5 }


def kpcli_values( kpcli, cases ):
    with tempfile.TemporaryDirectory() as tmp:
        path = os.path.join( tmp, "cases.txt" )

        with open( path, "w" ) as f:
            for kind, v in cases:
                # Netloom's kinds: closed form for the microstrips, its own field solver for cpw
                if kind == "ms":
                    kind, v = "cvms", v + [ 0.0, 1.0 ]
                elif kind == "ems":
                    kind, v = "cvms", v + [ v[0] ]
                elif kind == "cms2":
                    kind = "cvms"

                f.write( kind + " " + " ".join( repr( x ) for x in v ) + " 1e6\n" )

        res = subprocess.run( [ kpcli, "zcalc", path ], capture_output=True, text=True )

    out = []

    for ln in res.stdout.splitlines():
        if " -> " not in ln:
            continue

        kv = dict( p.split( "=" ) for p in ln.split( " -> " )[1].split() if "=" in p )
        out.append( { k: float( x ) for k, x in kv.items() } )

    return out


def main():
    ap = argparse.ArgumentParser( description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter )
    ap.add_argument( "--fine", type=float, default=0.002, help="finest grid step at the edges, mm" )
    ap.add_argument( "--kpcli", help="kpcli executable for Netloom's values" )
    ap.add_argument( "spec", nargs="+" )
    args = ap.parse_args()

    cases = []
    i = 0

    while i < len( args.spec ):
        kind = args.spec[i]
        n = NARGS.get( kind )

        if n is None:
            raise SystemExit( "unknown structure " + kind )

        cases.append( ( kind, [ float( x ) for x in args.spec[i + 1:i + 1 + n] ] ) )
        i += 1 + n

    closed = kpcli_values( args.kpcli, cases ) if args.kpcli else [ None ] * len( cases )

    for ( kind, v ), cf in zip( cases, closed ):
        r = line( kind, v, args.fine )
        txt = "%s %s: field z0=%.3f eeff=%.4f (order %.2f/%.2f, %d nodes)" % (
            kind, " ".join( "%g" % x for x in v ), r["z0"], r["eeff"], r["c_order"], r["c0_order"], r["c_n"] )

        if cf:
            txt += " | netloom z0=%.3f (%+.2f%%) eeff=%.4f (%+.2f%%)" % (
                cf.get( "z0", float( "nan" ) ), 100.0 * ( cf.get( "z0", 0 ) / r["z0"] - 1.0 ),
                cf.get( "eeff", float( "nan" ) ), 100.0 * ( cf.get( "eeff", 0 ) / r["eeff"] - 1.0 ) )

        print( txt, flush=True )


if __name__ == "__main__":
    main()
