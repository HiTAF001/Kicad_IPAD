/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */

#include "field_solver.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>

namespace kp
{

namespace
{

constexpr double ETA0 = 376.730313668;
constexpr int    LEVELS = 3;


/// Grid points strictly inside ( aA, aB ): step aFine at both ends growing to aCoarse.
void graded( double aA, double aB, double aFine, double aCoarse, std::vector<double>& aOut )
{
    const double length = aB - aA;

    if( length <= 2.0 * aFine )
    {
        const int n = std::max( 1, (int) std::lround( length / aFine ) );

        for( int k = 1; k < n; ++k )
            aOut.push_back( aA + length * k / n );

        return;
    }

    std::vector<double> steps;
    double              h = aFine;
    double              total = 0.0;

    while( total + h < length / 2.0 )
    {
        steps.push_back( h );
        total += h;
        h = std::min( h * 1.25, aCoarse );
    }

    const double rest = length - 2.0 * total;
    const int    nMid = std::max( 1, (int) std::ceil( rest / aCoarse ) );
    const size_t first = aOut.size();
    double       x = aA;

    for( double s : steps )
    {
        x += s;
        aOut.push_back( x );
    }

    for( int i = 0; i < nMid; ++i )
    {
        x += rest / nMid;
        aOut.push_back( x );
    }

    for( auto it = steps.rbegin(); it != steps.rend(); ++it )
    {
        x += *it;
        aOut.push_back( x );
    }

    if( aOut.size() > first )
        aOut.pop_back();   // that one is aB
}


std::vector<double> axis( std::vector<double> aBreaks, double aFine, double aCoarse )
{
    for( double& b : aBreaks )
        b = std::round( b * 1e9 ) / 1e9;

    std::sort( aBreaks.begin(), aBreaks.end() );
    aBreaks.erase( std::unique( aBreaks.begin(), aBreaks.end() ), aBreaks.end() );

    std::vector<double> out{ aBreaks.front() };

    for( size_t k = 0; k + 1 < aBreaks.size(); ++k )
    {
        graded( aBreaks[k], aBreaks[k + 1], aFine, aCoarse, out );
        out.push_back( aBreaks[k + 1] );
    }

    return out;
}


std::vector<double> refine( const std::vector<double>& aXs )
{
    std::vector<double> out( 2 * aXs.size() - 1 );

    for( size_t i = 0; i < aXs.size(); ++i )
        out[2 * i] = aXs[i];

    for( size_t i = 0; i + 1 < aXs.size(); ++i )
        out[2 * i + 1] = 0.5 * ( aXs[i] + aXs[i + 1] );

    return out;
}


/// Bilinear prolongation of a node field onto the grid with every interval halved.
std::vector<double> upsample( const std::vector<double>& aPhi, size_t aNy, size_t aNx )
{
    const size_t        ny = 2 * aNy - 1, nx = 2 * aNx - 1;
    std::vector<double> out( ny * nx, 0.0 );

    for( size_t j = 0; j < aNy; ++j )
    {
        for( size_t i = 0; i < aNx; ++i )
            out[2 * j * nx + 2 * i] = aPhi[j * aNx + i];

        for( size_t i = 0; i + 1 < aNx; ++i )
            out[2 * j * nx + 2 * i + 1] = 0.5 * ( aPhi[j * aNx + i] + aPhi[j * aNx + i + 1] );
    }

    for( size_t j = 1; j < ny; j += 2 )
    {
        for( size_t i = 0; i < nx; ++i )
            out[j * nx + i] = 0.5 * ( out[( j - 1 ) * nx + i] + out[( j + 1 ) * nx + i] );
    }

    return out;
}


/// C / eps0 of the full line on one grid; aPhi = start (resized when empty), left solved.
double solveGrid( const FieldGeometry& aGeom, const std::vector<double>& aXs, const std::vector<double>& aYs,
                  bool aDielectric, std::vector<double>& aPhi )
{
    const size_t nx = aXs.size(), ny = aYs.size(), n = nx * ny;

    // permittivity per cell
    std::vector<double> eps( ( ny - 1 ) * ( nx - 1 ), 1.0 );

    if( aDielectric )
    {
        for( size_t j = 0; j + 1 < ny; ++j )
        {
            const double yc = 0.5 * ( aYs[j] + aYs[j + 1] );
            double       e = 1.0;

            for( const FieldGeometry::Layer& l : aGeom.layers )
            {
                if( yc > l.y0 && yc < l.y1 )
                    e = l.er;
            }

            std::fill( eps.begin() + j * ( nx - 1 ), eps.begin() + ( j + 1 ) * ( nx - 1 ), e );
        }
    }

    // edge weights: dual-edge length times permittivity over edge length
    std::vector<double> wx( ny * ( nx - 1 ), 0.0 );
    std::vector<double> wy( ( ny - 1 ) * nx, 0.0 );

    for( size_t j = 0; j < ny; ++j )
    {
        for( size_t i = 0; i + 1 < nx; ++i )
        {
            double s = 0.0;

            if( j > 0 )
                s += eps[( j - 1 ) * ( nx - 1 ) + i] * ( aYs[j] - aYs[j - 1] ) / 2.0;

            if( j + 1 < ny )
                s += eps[j * ( nx - 1 ) + i] * ( aYs[j + 1] - aYs[j] ) / 2.0;

            wx[j * ( nx - 1 ) + i] = s / ( aXs[i + 1] - aXs[i] );
        }
    }

    for( size_t j = 0; j + 1 < ny; ++j )
    {
        for( size_t i = 0; i < nx; ++i )
        {
            double s = 0.0;

            if( i > 0 )
                s += eps[j * ( nx - 1 ) + i - 1] * ( aXs[i] - aXs[i - 1] ) / 2.0;

            if( i + 1 < nx )
                s += eps[j * ( nx - 1 ) + i] * ( aXs[i + 1] - aXs[i] ) / 2.0;

            wy[j * nx + i] = s / ( aYs[j + 1] - aYs[j] );
        }
    }

    // fixed potentials
    std::vector<char>   fixed( n, 0 );
    std::vector<double> value( n, 0.0 );
    const double        tol = 1e-9;

    for( const FieldGeometry::Rect& r : aGeom.metal )
    {
        for( size_t j = 0; j < ny; ++j )
        {
            if( aYs[j] < r.y0 - tol || aYs[j] > r.y1 + tol )
                continue;

            for( size_t i = 0; i < nx; ++i )
            {
                if( aXs[i] >= r.x0 - tol && aXs[i] <= r.x1 + tol )
                {
                    fixed[j * nx + i] = 1;
                    value[j * nx + i] = r.volts;
                }
            }
        }
    }

    for( size_t i = 0; i < nx; ++i )
    {
        if( aGeom.groundBelow )
        {
            fixed[i] = 1;
            value[i] = 0.0;
        }

        fixed[( ny - 1 ) * nx + i] = 1;      // far lid
        value[( ny - 1 ) * nx + i] = 0.0;
    }

    if( aPhi.size() != n )
        aPhi.assign( n, 0.0 );

    for( size_t k = 0; k < n; ++k )
    {
        if( fixed[k] )
            aPhi[k] = value[k];
    }

    std::vector<double> diag( n, 0.0 );

    for( size_t j = 0; j < ny; ++j )
    {
        for( size_t i = 0; i + 1 < nx; ++i )
        {
            diag[j * nx + i] += wx[j * ( nx - 1 ) + i];
            diag[j * nx + i + 1] += wx[j * ( nx - 1 ) + i];
        }
    }

    for( size_t j = 0; j + 1 < ny; ++j )
    {
        for( size_t i = 0; i < nx; ++i )
        {
            diag[j * nx + i] += wy[j * nx + i];
            diag[( j + 1 ) * nx + i] += wy[j * nx + i];
        }
    }

    auto apply = [&]( const std::vector<double>& aP, std::vector<double>& aOut )
    {
        std::fill( aOut.begin(), aOut.end(), 0.0 );

        for( size_t j = 0; j < ny; ++j )
        {
            const double* p = &aP[j * nx];
            double*       o = &aOut[j * nx];
            const double* w = &wx[j * ( nx - 1 )];

            for( size_t i = 0; i + 1 < nx; ++i )
            {
                const double f = w[i] * ( p[i + 1] - p[i] );
                o[i] -= f;
                o[i + 1] += f;
            }
        }

        for( size_t j = 0; j + 1 < ny; ++j )
        {
            const double* p0 = &aP[j * nx];
            const double* p1 = &aP[( j + 1 ) * nx];
            double*       o0 = &aOut[j * nx];
            double*       o1 = &aOut[( j + 1 ) * nx];
            const double* w = &wy[j * nx];

            for( size_t i = 0; i < nx; ++i )
            {
                const double f = w[i] * ( p1[i] - p0[i] );
                o0[i] -= f;
                o1[i] += f;
            }
        }

        for( size_t k = 0; k < n; ++k )
        {
            if( fixed[k] )
                aOut[k] = 0.0;
        }
    };

    std::vector<double> r( n ), z( n ), p( n ), ap( n );
    apply( aPhi, r );

    for( double& v : r )
        v = -v;

    double rz = 0.0, rr0 = 0.0;

    for( size_t k = 0; k < n; ++k )
    {
        z[k] = fixed[k] ? 0.0 : r[k] / diag[k];
        p[k] = z[k];
        rz += r[k] * z[k];
        rr0 += r[k] * r[k];
    }

    // |r| < 1e-4 |r0|: the energy error is second order in the potential error, and each
    // grid starts from the coarser solution (0.01 % on Z0 against a 1e-10 solve)
    const double stop = 1e-8 * rr0;

    for( int it = 0; it < 200000 && rr0 > 0.0; ++it )
    {
        apply( p, ap );
        double pap = 0.0;

        for( size_t k = 0; k < n; ++k )
            pap += p[k] * ap[k];

        if( !( pap > 0.0 ) )
            break;

        const double alpha = rz / pap;
        double       rr = 0.0;

        for( size_t k = 0; k < n; ++k )
        {
            aPhi[k] += alpha * p[k];
            r[k] -= alpha * ap[k];
            rr += r[k] * r[k];
        }

        if( rr < stop )
            break;

        double rzNew = 0.0;

        for( size_t k = 0; k < n; ++k )
        {
            z[k] = fixed[k] ? 0.0 : r[k] / diag[k];
            rzNew += r[k] * z[k];
        }

        const double beta = rzNew / rz;

        for( size_t k = 0; k < n; ++k )
            p[k] = z[k] + beta * p[k];

        rz = rzNew;
    }

    double energy = 0.0;

    for( size_t j = 0; j < ny; ++j )
    {
        for( size_t i = 0; i + 1 < nx; ++i )
        {
            const double d = aPhi[j * nx + i + 1] - aPhi[j * nx + i];
            energy += wx[j * ( nx - 1 ) + i] * d * d;
        }
    }

    for( size_t j = 0; j + 1 < ny; ++j )
    {
        for( size_t i = 0; i < nx; ++i )
        {
            const double d = aPhi[( j + 1 ) * nx + i] - aPhi[j * nx + i];
            energy += wy[j * nx + i] * d * d;
        }
    }

    return 2.0 * energy;     // the half domain is half the line
}


double richardson( const double aC[LEVELS] )
{
    const double c1 = aC[0], c2 = aC[1], c3 = aC[2];
    const double q = c2 != c3 ? ( c1 - c2 ) / ( c2 - c3 ) : 4.0;
    const double order = q > 1.0 ? std::log2( q ) : 1.0;
    return c3 + ( c3 - c2 ) / ( std::pow( 2.0, order ) - 1.0 );
}


/// Finest grid step: 8 um, or a smaller feature / 1.5. Within 0.07 % of a grid four times finer
/// after the extrapolation, at about a quarter second per line.
double defaultFine( std::initializer_list<double> aSizes )
{
    double m = 0.008 * 1.5;

    for( double s : aSizes )
    {
        if( s > 0.0 )
            m = std::min( m, s );
    }

    return m / 1.5;
}

} // namespace


FieldResult SolveField( const FieldGeometry& aGeom, double aFine )
{
    FieldResult res;

    if( aGeom.xBreaks.size() < 2 || aGeom.yBreaks.size() < 2 || !( aFine > 0.0 ) )
        return res;

    const double xMax = *std::max_element( aGeom.xBreaks.begin(), aGeom.xBreaks.end() );
    const double yMax = *std::max_element( aGeom.yBreaks.begin(), aGeom.yBreaks.end() );
    const double base = aFine * std::pow( 2.0, LEVELS - 1 );
    const std::vector<double> xs0 = axis( aGeom.xBreaks, base, xMax / 12.0 );
    const std::vector<double> ys0 = axis( aGeom.yBreaks, base, yMax / 12.0 );
    double                    c[2] = { 0.0, 0.0 };

    for( int pass = 0; pass < 2; ++pass )
    {
        double              cs[LEVELS];
        std::vector<double> xs = xs0, ys = ys0, phi;

        for( int k = 0; k < LEVELS; ++k )
        {
            cs[k] = solveGrid( aGeom, xs, ys, pass == 0, phi );

            if( k + 1 < LEVELS )
            {
                phi = upsample( phi, ys.size(), xs.size() );
                xs = refine( xs );
                ys = refine( ys );
            }
        }

        c[pass] = richardson( cs );
    }

    if( !( c[0] > 0.0 ) || !( c[1] > 0.0 ) )
        return res;

    res.ok = true;
    res.c = c[0];
    res.c0 = c[1];
    res.z0 = ETA0 / std::sqrt( c[0] * c[1] );
    res.epsEff = c[0] / c[1];
    return res;
}


FieldResult FieldCoveredMicrostrip( double aEr, double aH, double aT, double aW, double aD, double aErCover )
{
    if( !( aEr >= 1.0 ) || !( aH > 0.0 ) || !( aW > 0.0 ) || aT < 0.0 )
        return {};

    const double  hw = aW / 2.0, top = aH + aT, span = std::max( aH, aW );
    FieldGeometry g;
    g.layers.push_back( { 0.0, aH, aEr } );

    if( aD > 0.0 )
    {
        g.layers.push_back( { aH, top + aD, aErCover } );
        g.yBreaks.push_back( top + aD );
    }

    g.metal.push_back( { 0.0, hw, aH, top, 1.0 } );
    g.xBreaks.insert( g.xBreaks.end(), { 0.0, hw, hw + 25.0 * span } );
    g.yBreaks.insert( g.yBreaks.end(), { 0.0, aH, top, std::max( top + 25.0 * span, top + aD + 5.0 * span ) } );
    return SolveField( g, defaultFine( { aT, hw, aD, aH } ) );
}


FieldResult FieldCoplanar( double aEr, double aH, double aT, double aW, double aS, bool aGrounded )
{
    if( !( aEr >= 1.0 ) || !( aH > 0.0 ) || !( aW > 0.0 ) || !( aS > 0.0 ) || aT < 0.0 )
        return {};

    const double  hw = aW / 2.0, span = std::max( aH, aW );
    const double  below = aGrounded ? 0.0 : 25.0 * span;    // floating substrate: air below
    const double  y0 = below + aH, y1 = y0 + aT;
    const double  xMax = std::max( hw + 25.0 * span, hw + aS + 10.0 * span );
    FieldGeometry g;
    g.groundBelow = aGrounded;
    g.layers.push_back( { below, below + aH, aEr } );
    g.metal.push_back( { 0.0, hw, y0, y1, 1.0 } );
    g.metal.push_back( { hw + aS, xMax, y0, y1, 0.0 } );
    g.xBreaks.insert( g.xBreaks.end(), { 0.0, hw, hw + aS, xMax } );
    g.yBreaks.insert( g.yBreaks.end(), { 0.0, below, y0, y1, y1 + 25.0 * span } );
    return SolveField( g, defaultFine( { aT, hw, aS, aH } ) );
}


double FieldWidth( double aTarget, double aW0, double aH, const std::function<double( double )>& aZ )
{
    if( !( aTarget > 0.0 ) || !( aH > 0.0 ) )
        return 0.0;

    const double lo = std::log( aH * 1e-3 ), hi = std::log( aH * 20.0 );
    const double goal = std::log( aTarget );
    double       x0 = std::log( aW0 > 0.0 ? aW0 : aH );
    x0 = std::min( std::max( x0, lo ), hi );
    double       z0 = aZ( std::exp( x0 ) );

    if( !( z0 > 0.0 ) )
        return 0.0;

    double f0 = std::log( z0 ) - goal;

    // a microstrip-like line falls about as w^-0.5 around 50 ohm: first step from that slope
    double x1 = std::min( std::max( x0 + f0 / 0.5, lo ), hi );

    for( int it = 0; it < 16; ++it )
    {
        if( std::fabs( f0 ) < 1e-4 )
            return std::exp( x0 );

        const double z1 = aZ( std::exp( x1 ) );

        if( !( z1 > 0.0 ) )
            return 0.0;

        const double f1 = std::log( z1 ) - goal;

        if( std::fabs( f1 ) < 1e-4 )
            return std::exp( x1 );

        double slope = ( f1 - f0 ) / ( x1 - x0 );

        if( !( slope < 0.0 ) )
            slope = -0.5;                       // noise or a flat spot: keep going downhill

        double x2 = x1 - f1 / slope;
        x2 = std::min( std::max( x2, x1 - std::log( 4.0 ) ), x1 + std::log( 4.0 ) );
        x2 = std::min( std::max( x2, lo ), hi );

        if( x2 == x1 )
            return 0.0;                         // pinned at a limit: the target is out of range

        x0 = x1;
        f0 = f1;
        x1 = x2;
    }

    return 0.0;
}

} // namespace kp
