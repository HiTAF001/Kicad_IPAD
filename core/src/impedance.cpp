/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */

#include "impedance.h"

#include <algorithm>
#include <cmath>
#include <functional>

namespace kp
{

namespace
{

constexpr double PI = 3.14159265358979323846;
constexpr double ETA0 = 376.730313668;       // free-space wave impedance, ohm
constexpr double C0 = 299792458.0;           // speed of light, m/s


double delayPsPerCm( double aEpsEff )
{
    // sqrt( eps ) / c in s/m -> ps/cm
    return std::sqrt( aEpsEff ) / C0 * 1e10;
}


/// Complete elliptic integral of the first kind K( k ) by the arithmetic-geometric mean.
double ellipticK( double aK )
{
    double a = 1.0;
    double b = std::sqrt( std::max( 0.0, 1.0 - aK * aK ) );

    if( b <= 0.0 )
        return HUGE_VAL;

    for( int i = 0; i < 60 && std::fabs( a - b ) > 1e-15 * a; ++i )
    {
        const double an = 0.5 * ( a + b );
        b = std::sqrt( a * b );
        a = an;
    }

    return PI / ( 2.0 * a );
}


/// K'( k ) / K( k ), the ratio used by the conformal-mapping stripline formulas.
double ellipticRatio( double aK )
{
    const double kp = std::sqrt( std::max( 0.0, 1.0 - aK * aK ) );
    return ellipticK( kp ) / ellipticK( aK );
}


// ---- microstrip ---------------------------------------------------------------------------

/// Impedance of an air-filled microstrip of normalised width aU (Hammerstad & Jensen).
double airMicrostripZ0( double aU )
{
    const double f = 6.0 + ( 2.0 * PI - 6.0 ) * std::exp( -std::pow( 30.666 / aU, 0.7528 ) );
    return ETA0 / ( 2.0 * PI ) * std::log( f / aU + std::sqrt( 1.0 + 4.0 / ( aU * aU ) ) );
}


/// Filling factor q of a zero-thickness microstrip: eps_eff = ( er + 1 ) / 2 + q ( er - 1 ) / 2.
double microstripFilling( double aU, double aEr )
{
    const double u4 = std::pow( aU, 4.0 );
    const double a = 1.0 + std::log( ( u4 + std::pow( aU / 52.0, 2.0 ) ) / ( u4 + 0.432 ) ) / 49.0
                     + std::log( 1.0 + std::pow( aU / 18.1, 3.0 ) ) / 18.7;
    const double b = 0.564 * std::pow( ( aEr - 0.9 ) / ( aEr + 3.0 ), 0.053 );
    return std::pow( 1.0 + 10.0 / aU, -a * b );
}


/// Reduction of the filling factor caused by the strip thickness.
double thicknessFilling( double aU, double aTH )
{
    return aTH > 0.0 ? 2.0 * std::log( 2.0 ) / PI * aTH / std::sqrt( aU ) : 0.0;
}


/// Width increase for strip thickness aTH = t / h, in a medium of permittivity aEr.
double thicknessWidth( double aU, double aTH, double aEr )
{
    if( aTH <= 0.0 )
        return 0.0;

    const double th = std::tanh( std::sqrt( 6.517 * aU ) );
    const double du1 = aTH / PI * std::log( 1.0 + 4.0 * std::exp( 1.0 ) * th * th / aTH );
    return 0.5 * du1 * ( 1.0 + 1.0 / std::cosh( std::sqrt( aEr - 1.0 ) ) );
}


struct StaticLine
{
    double z0;
    double epsEff;
};


StaticLine microstripStatic( double aEr, double aU, double aTH )
{
    const double u1 = aU + thicknessWidth( aU, aTH, 1.0 );
    const double ur = aU + thicknessWidth( aU, aTH, aEr );
    const double q = microstripFilling( ur, aEr ) - thicknessFilling( ur, aTH );
    const double epsT = 0.5 * ( aEr + 1.0 ) + 0.5 * q * ( aEr - 1.0 );
    const double zr = airMicrostripZ0( ur );
    const double z1 = airMicrostripZ0( u1 );

    return { zr / std::sqrt( epsT ), epsT * ( z1 / zr ) * ( z1 / zr ) };
}


/// Kirschning & Jansen dispersion factor P: eps( f ) = er - ( er - eps0 ) / ( 1 + P ).
double microstripDispersionP( double aEr, double aU, double aFn )
{
    const double p1 = 0.27488 + ( 0.6315 + 0.525 / std::pow( 1.0 + 0.0157 * aFn, 20.0 ) ) * aU
                      - 0.065683 * std::exp( -8.7513 * aU );
    const double p2 = 0.33622 * ( 1.0 - std::exp( -0.03442 * aEr ) );
    const double p3 = 0.0363 * std::exp( -4.6 * aU ) * ( 1.0 - std::exp( -std::pow( aFn / 38.7, 4.97 ) ) );
    const double p4 = 1.0 + 2.751 * ( 1.0 - std::exp( -std::pow( aEr / 15.916, 8.0 ) ) );
    return p1 * p2 * std::pow( ( 0.1844 + p3 * p4 ) * aFn, 1.5763 );
}


/// Kirschning & Jansen: Z0( f ) / Z0( 0 ).
double microstripZ0Dispersion( double aEr, double aU, double aFn, double aEps0, double aEpsF )
{
    const double r1 = 0.03891 * std::pow( aEr, 1.4 );
    const double r2 = 0.267 * std::pow( aU, 7.0 );
    const double r3 = 4.766 * std::exp( -3.228 * std::pow( aU, 0.641 ) );
    const double r4 = 0.016 + std::pow( 0.0514 * aEr, 4.524 );
    const double r5 = std::pow( aFn / 28.843, 12.0 );
    const double r6 = 22.2 * std::pow( aU, 1.92 );
    const double r7 = 1.206 - 0.3144 * std::exp( -r1 ) * ( 1.0 - std::exp( -r2 ) );
    const double r8 = 1.0 + 1.275 * ( 1.0 - std::exp( -0.004625 * r3 * std::pow( aEr, 1.674 )
                                                       * std::pow( aFn / 18.365, 2.745 ) ) );
    const double er6 = std::pow( aEr - 1.0, 6.0 );
    const double r9 = 5.086 * r4 * r5 / ( 0.3838 + 0.386 * r4 ) * std::exp( -r6 ) / ( 1.0 + 1.2992 * r5 )
                      * er6 / ( 1.0 + 10.0 * er6 );
    const double r10 = 0.00044 * std::pow( aEr, 2.136 ) + 0.0184;
    const double f6 = std::pow( aFn / 19.47, 6.0 );
    const double r11 = f6 / ( 1.0 + 0.0962 * f6 );
    const double r12 = 1.0 / ( 1.0 + 0.00245 * aU * aU );
    const double r13 = 0.9408 * std::pow( aEpsF, r8 ) - 0.9603;
    const double r14 = ( 0.9408 - r9 ) * std::pow( aEps0, r8 ) - 0.9603;
    const double r15 = 0.707 * r10 * std::pow( aFn / 12.3, 1.097 );
    const double r16 = 1.0 + 0.0503 * aEr * aEr * r11 * ( 1.0 - std::exp( -std::pow( aU / 15.0, 6.0 ) ) );
    const double r17 = r7 * ( 1.0 - 1.1241 * r12 / r16 * std::exp( -0.026 * std::pow( aFn, 1.15656 ) - r15 ) );
    return std::pow( r13 / r14, r17 );
}


struct MicrostripResult
{
    double z0Static;
    double epsStatic;
    double z0;
    double epsEff;
};


MicrostripResult microstrip( double aEr, double aH, double aT, double aW, double aFreq )
{
    const double u = aW / aH;
    const double fn = aFreq * 1e-9 * aH;        // GHz * mm
    const StaticLine s = microstripStatic( aEr, u, aT / aH );
    const double epsF = aEr - ( aEr - s.epsEff ) / ( 1.0 + microstripDispersionP( aEr, u, fn ) );
    const double z0F = s.z0 * microstripZ0Dispersion( aEr, u, fn, s.epsEff, epsF );

    return { s.z0, s.epsEff, z0F, epsF };
}


// ---- stripline ----------------------------------------------------------------------------

/// Strip of width aW and thickness aT centred between planes aB apart.
double centredStriplineZ0( double aEr, double aB, double aT, double aW )
{
    const double bt = aB - aT;

    if( aW / bt >= 0.35 )
    {
        // Cohn: parallel-plate capacitance plus the fringing of a thick strip edge.
        const double fringe = ( 2.0 * aB * std::log( ( 2.0 * aB - aT ) / bt )
                                - aT * std::log( aB * aB / ( bt * bt ) - 1.0 ) ) / PI;
        return ETA0 * bt / ( 4.0 * std::sqrt( aEr ) * ( aW + fringe ) );
    }

    // Narrow strip: Wheeler's equivalent round conductor.
    double d = 0.5 * aW;

    if( aT > 0.0 )
    {
        const double big = std::max( aW, aT );
        const double x = std::min( aW, aT ) / big;
        d = 0.5 * big * ( 1.0 + x / PI * ( 1.0 + std::log( 4.0 * PI / x ) ) + 0.236 * std::pow( x, 1.65 ) );
    }

    return ETA0 / ( 2.0 * PI * std::sqrt( aEr ) ) * std::log( 4.0 * aB / ( PI * d ) );
}


double striplineZ0( double aEr, double aH, double aT, double aW, double aA )
{
    const double z1 = centredStriplineZ0( aEr, 2.0 * aA + aT, aT, aW );
    const double z2 = centredStriplineZ0( aEr, 2.0 * ( aH - aA ) - aT, aT, aW );
    return 2.0 / ( 1.0 / z1 + 1.0 / z2 );
}


// ---- width synthesis ----------------------------------------------------------------------

/// Bisection in log( width ) for a strictly falling impedance( width ).
double solveWidth( double aH, double aTarget, const std::function<double( double )>& aZ )
{
    if( !( aTarget > 0.0 ) || !( aH > 0.0 ) )
        return 0.0;

    // w / h from 0.001 to 20 covers every practical board (20 h is a few ohm); the closed
    // forms are not meant for more and some saturate before that. So step up from the
    // narrow end until the impedance falls below the target, then bisect.
    double       lo = std::log( aH * 1e-3 );
    const double top = std::log( aH * 20.0 );

    if( !( aZ( std::exp( lo ) ) >= aTarget ) )
        return 0.0;

    double hi = lo;

    while( true )
    {
        hi = std::min( hi + std::log( 2.0 ), top );
        const double z = aZ( std::exp( hi ) );

        if( !std::isfinite( z ) )
            return 0.0;

        if( z <= aTarget )
            break;

        if( hi >= top )
            return 0.0;

        lo = hi;
    }

    for( int i = 0; i < 200 && hi - lo > 1e-13; ++i )
    {
        const double mid = 0.5 * ( lo + hi );

        if( aZ( std::exp( mid ) ) > aTarget )
            lo = mid;
        else
            hi = mid;
    }

    return std::exp( 0.5 * ( lo + hi ) );
}

} // namespace


LineImpedance Microstrip( double aEr, double aH, double aT, double aW, double aFreq )
{
    const MicrostripResult m = microstrip( aEr, aH, aT, aW, aFreq );
    return { m.z0, m.epsEff, delayPsPerCm( m.epsEff ) };
}


LineImpedance Stripline( double aEr, double aH, double aT, double aW, double aA, double aFreq )
{
    (void) aFreq;   // TEM line: no dispersion in this model
    return { striplineZ0( aEr, aH, aT, aW, aA ), aEr, delayPsPerCm( aEr ) };
}


LineImpedance CoveredMicrostrip( double aEr, double aH, double aT, double aW, double aD, double aErCover,
                                 double aFreq )
{
    const MicrostripResult m = microstrip( aEr, aH, aT, aW, aFreq );

    if( !( aD > 0.0 ) )
        return { m.z0, m.epsEff, delayPsPerCm( m.epsEff ) };

    // Bahl's buried microstrip (Wadell 3.6.3): eps_eff moves from the uncovered value towards
    // that of a fully buried strip as exp( -2 b / h ), b = cover height over the substrate
    // surface (so the strip thickness counts). A cover of another permittivity keeps the
    // substrate's filling factor q of the uncovered line in the fully buried limit.
    const double x = std::exp( -2.0 * ( aD + aT ) / aH );
    const double q = aEr > 1.0 ? ( m.epsEff - 1.0 ) / ( aEr - 1.0 ) : 0.0;
    const double epsBuried = aErCover + ( aEr - aErCover ) * q;
    const double eps = m.epsEff * x + epsBuried * ( 1.0 - x );
    return { m.z0 * std::sqrt( m.epsEff / eps ), eps, delayPsPerCm( eps ) };
}


PairImpedance CoupledMicrostrip( double aEr, double aH, double aT, double aW, double aS, double aFreq )
{
    const double u = aW / aH;
    const double g = aS / aH;
    const double tH = aT / aH;
    const double fn = aFreq * 1e-9 * aH;
    const double erMean = 0.5 * ( aEr + 1.0 );

    // Thickness: the even mode sees a wider strip, the odd mode also the gap walls.
    double ue = u;
    double uo = u;

    if( tH > 0.0 )
    {
        const double sw = ( 4.0 * PI * u - 2.0 ) / ( 1.0 + std::exp( -100.0 * ( u - 1.0 / ( 2.0 * PI ) ) ) );
        const double du = 1.25 * tH / PI * ( 1.0 + std::log( ( 2.0 + sw ) / tH ) );
        const double dt = tH / ( g * aEr );
        const double due = du * ( 1.0 - 0.5 * std::exp( -0.69 * du / dt ) );
        ue = u + due;
        uo = u + due + dt;
    }

    // Zero-thickness single line of the same width, static and at frequency.
    const MicrostripResult single = microstrip( aEr, aH, 0.0, aW, aFreq );
    const double eS = single.epsStatic;
    const double zS = single.z0Static;

    // Static even-mode permittivity.
    const double v = ue * ( 20.0 + g * g ) / ( 10.0 + g * g ) + g * std::exp( -g );
    const double qe = microstripFilling( v, aEr ) - thicknessFilling( ue, tH );
    const double epsE0 = erMean + 0.5 * ( aEr - 1.0 ) * qe;

    // Static odd-mode permittivity.
    const double bo = 0.747 * aEr / ( 0.15 + aEr );
    const double co = bo - ( bo - 0.207 ) * std::exp( -0.414 * uo );
    const double dOdd = 0.593 + 0.694 * std::exp( -0.562 * uo );
    const double qo = std::exp( -co * std::pow( g, dOdd ) ) - thicknessFilling( uo, tH );
    const double ao = 0.7287 * ( eS - erMean ) * ( 1.0 - std::exp( -0.179 * uo ) );
    const double epsO0 = ( erMean + ao - eS ) * qo + eS;

    // Static impedances.
    const double q1 = 0.8695 * std::pow( ue, 0.194 );
    const double q2 = 1.0 + 0.7519 * g + 0.189 * std::pow( g, 2.31 );
    const double q3 = 0.1975 + std::pow( 16.6 + std::pow( 8.4 / g, 6.0 ), -0.387 )
                      + std::log( std::pow( g, 10.0 ) / ( 1.0 + std::pow( g / 3.4, 10.0 ) ) ) / 241.0;
    const double q4 = 2.0 * q1 / ( q2 * ( std::exp( -g ) * std::pow( ue, q3 )
                                          + ( 2.0 - std::exp( -g ) ) * std::pow( ue, -q3 ) ) );
    const double zE0 = zS * std::sqrt( eS / epsE0 ) / ( 1.0 - std::sqrt( eS ) * q4 * zS / ETA0 );

    const double q5 = 1.794 + 1.14 * std::log( 1.0 + 0.638 / ( g + 0.517 * std::pow( g, 2.43 ) ) );
    const double q6 = 0.2305 + std::log( std::pow( g, 10.0 ) / ( 1.0 + std::pow( g / 5.8, 10.0 ) ) ) / 281.3
                      + std::log( 1.0 + 0.598 * std::pow( g, 1.154 ) ) / 5.1;
    const double q7 = ( 10.0 + 190.0 * g * g ) / ( 1.0 + 82.3 * g * g * g );
    const double q8 = std::exp( -6.5 - 0.95 * std::log( g ) - std::pow( g / 0.15, 5.0 ) );
    const double q9 = std::log( q7 ) * ( q8 + 1.0 / 16.5 );
    const double q10 = ( q2 * q4 - q5 * std::pow( uo, q6 * std::pow( uo, -q9 ) ) ) / q2;
    const double zO0 = zS * std::sqrt( eS / epsO0 ) / ( 1.0 - std::sqrt( eS ) * q10 * zS / ETA0 );

    // Permittivity dispersion (uses the uncorrected width).
    const double p1 = 0.27488 + ( 0.6315 + 0.525 / std::pow( 1.0 + 0.0157 * fn, 20.0 ) ) * u
                      - 0.065683 * std::exp( -8.7513 * u );
    const double p2 = 0.33622 * ( 1.0 - std::exp( -0.03442 * aEr ) );
    const double p3 = 0.0363 * std::exp( -4.6 * u ) * ( 1.0 - std::exp( -std::pow( fn / 38.7, 4.97 ) ) );
    const double p4 = 1.0 + 2.751 * ( 1.0 - std::exp( -std::pow( aEr / 15.916, 8.0 ) ) );
    const double p5 = 0.334 * std::exp( -3.3 * std::pow( aEr / 15.0, 3.0 ) ) + 0.746;
    const double p6 = p5 * std::exp( -std::pow( fn / 18.0, 0.368 ) );
    const double p7 = 1.0 + 4.069 * p6 * std::pow( g, 0.479 )
                                * std::exp( -1.347 * std::pow( g, 0.595 ) - 0.17 * std::pow( g, 2.5 ) );
    const double fe = p1 * p2 * std::pow( ( p3 * p4 + 0.1844 * p7 ) * fn, 1.5763 );
    const double epsE = aEr - ( aEr - epsE0 ) / ( 1.0 + fe );

    const double p8 = 0.7168 * ( 1.0 + 1.076 / ( 1.0 + 0.0576 * ( aEr - 1.0 ) ) );
    const double p9 = p8 - 0.7913 * ( 1.0 - std::exp( -std::pow( fn / 20.0, 1.424 ) ) )
                                 * std::atan( 2.481 * std::pow( aEr / 8.0, 0.946 ) );
    const double p10 = 0.242 * std::pow( aEr - 1.0, 0.55 );
    const double p11 = 0.6366 * ( std::exp( -0.3401 * fn ) - 1.0 ) * std::atan( 1.263 * std::pow( u / 3.0, 1.629 ) );
    const double p12 = p9 + ( 1.0 - p9 ) / ( 1.0 + 1.183 * std::pow( u, 1.376 ) );
    const double p13 = 1.695 * p10 / ( 0.414 + 1.605 * p10 );
    const double p14 = 0.8928 + 0.1072 * ( 1.0 - std::exp( -0.42 * std::pow( fn / 20.0, 3.215 ) ) );
    const double p15 = std::fabs( 1.0 - 0.8928 * ( 1.0 + p11 ) * p12 * std::exp( -p13 * std::pow( g, 1.092 ) ) / p14 );
    const double fo = p1 * p2 * std::pow( ( p3 * p4 + 0.1844 ) * fn * p15, 1.5763 );
    const double epsO = aEr - ( aEr - epsO0 ) / ( 1.0 + fo );

    // Even-mode impedance dispersion.
    const double q11 = 0.893 * ( 1.0 - 0.3 / ( 1.0 + 0.7 * ( aEr - 1.0 ) ) );
    const double f20 = std::pow( fn / 20.0, 4.91 );
    const double q12 = 2.121 * f20 / ( 1.0 + q11 * f20 ) * std::exp( -2.87 * g ) * std::pow( g, 0.902 );
    const double q13 = 1.0 + 0.038 * std::pow( aEr / 8.0, 5.1 );
    const double e15 = std::pow( aEr / 15.0, 4.0 );
    const double q14 = 1.0 + 1.203 * e15 / ( 1.0 + e15 );
    const double q15 = 1.887 * std::exp( -1.5 * std::pow( g, 0.84 ) ) * std::pow( g, q14 )
                       / ( 1.0 + 0.41 * std::pow( fn / 15.0, 3.0 ) * std::pow( u, 2.0 / q13 )
                                     / ( 0.125 + std::pow( u, 1.626 / q13 ) ) );
    const double q16 = ( 1.0 + 9.0 / ( 1.0 + 0.403 * ( aEr - 1.0 ) * ( aEr - 1.0 ) ) ) * q15;
    const double q17 = 0.394 * ( 1.0 - std::exp( -1.47 * std::pow( u / 7.0, 0.672 ) ) )
                       * ( 1.0 - std::exp( -4.25 * std::pow( fn / 20.0, 1.87 ) ) );
    const double q18 = 0.61 * ( 1.0 - std::exp( -2.13 * std::pow( u / 8.0, 1.593 ) ) )
                       / ( 1.0 + 6.544 * std::pow( g, 4.17 ) );
    const double q19 = 0.21 * std::pow( g, 4.0 )
                       / ( ( 1.0 + 0.18 * std::pow( g, 4.9 ) ) * ( 1.0 + 0.1 * u * u )
                           * ( 1.0 + std::pow( fn / 24.0, 3.0 ) ) );
    const double q20 = ( 0.09 + 1.0 / ( 1.0 + 0.1 * std::pow( aEr - 1.0, 2.7 ) ) ) * q19;
    const double q21 = std::fabs( 1.0 - 42.54 * std::pow( g, 0.133 ) * std::exp( -0.812 * g ) * std::pow( u, 2.5 )
                                            / ( 1.0 + 0.033 * std::pow( u, 2.5 ) ) );
    const double re = std::pow( fn / 28.843, 12.0 );
    const double qe2 = 0.016 + std::pow( 0.0514 * aEr * q21, 4.524 );
    const double pe = 4.766 * std::exp( -3.228 * std::pow( u, 0.641 ) );
    const double er6 = std::pow( aEr - 1.0, 6.0 );
    const double de = 5.086 * qe2 * re / ( 0.3838 + 0.386 * qe2 ) * std::exp( -22.2 * std::pow( u, 1.92 ) )
                      / ( 1.0 + 1.2992 * re ) * er6 / ( 1.0 + 10.0 * er6 );
    const double ce = 1.0 + 1.275 * ( 1.0 - std::exp( -0.004625 * pe * std::pow( aEr, 1.674 )
                                                       * std::pow( fn / 18.365, 2.745 ) ) )
                      - q12 + q16 - q17 + q18 + q20;
    const double r1 = 0.03891 * std::pow( aEr, 1.4 );
    const double r2 = 0.267 * std::pow( u, 7.0 );
    const double r7 = 1.206 - 0.3144 * std::exp( -r1 ) * ( 1.0 - std::exp( -r2 ) );
    const double r10 = 0.00044 * std::pow( aEr, 2.136 ) + 0.0184;
    const double f6 = std::pow( fn / 19.47, 6.0 );
    const double r11 = f6 / ( 1.0 + 0.0962 * f6 );
    const double r12 = 1.0 / ( 1.0 + 0.00245 * u * u );
    const double r15 = 0.707 * r10 * std::pow( fn / 12.3, 1.097 );
    const double r16 = 1.0 + 0.0503 * aEr * aEr * r11 * ( 1.0 - std::exp( -std::pow( u / 15.0, 6.0 ) ) );
    const double q0 = r7 * ( 1.0 - 1.1241 * r12 / r16 * std::exp( -0.026 * std::pow( fn, 1.15656 ) - r15 ) );
    const double zE = zE0 * std::pow( 0.9408 * std::pow( single.epsEff, ce ) - 0.9603, q0 )
                      / std::pow( ( 0.9408 - de ) * std::pow( eS, ce ) - 0.9603, q0 );

    // Odd-mode impedance dispersion.
    const double q29 = 15.16 / ( 1.0 + 0.196 * ( aEr - 1.0 ) * ( aEr - 1.0 ) );
    const double er3 = std::pow( aEr - 1.0, 3.0 );
    const double q28 = 0.149 * er3 / ( 94.5 + 0.038 * er3 );
    const double er15 = std::pow( aEr - 1.0, 1.5 );
    const double q27 = 0.4 * std::pow( g, 0.84 ) * ( 1.0 + 2.5 * er15 / ( 5.0 + er15 ) );
    const double er12 = std::pow( ( aEr - 1.0 ) / 13.0, 12.0 );
    const double q26 = 30.0 - 22.2 * er12 / ( 1.0 + 3.0 * er12 ) - q29;
    const double er2 = ( aEr - 1.0 ) * ( aEr - 1.0 );
    const double q25 = 0.3 * fn * fn / ( 10.0 + fn * fn ) * ( 1.0 + 2.333 * er2 / ( 5.0 + er2 ) );
    const double q24 = 2.506 * q28 * std::pow( u, 0.894 ) * std::pow( ( 1.0 + 1.3 * u ) * fn / 99.25, 4.29 )
                       / ( 3.575 + std::pow( u, 0.894 ) );
    const double q23 = 1.0 + 0.005 * fn * q27 / ( ( 1.0 + 0.812 * std::pow( fn / 15.0, 1.9 ) ) * ( 1.0 + 0.025 * u * u ) );
    const double q22 = 0.925 * std::pow( fn / q26, 1.536 ) / ( 1.0 + 0.3 * std::pow( fn / 30.0, 1.536 ) );
    const double zO = single.z0 + ( zO0 * std::pow( epsO / epsO0, q22 ) - single.z0 * q23 )
                                          / ( 1.0 + q24 + std::pow( 0.46 * g, 2.2 ) * q25 );

    PairImpedance r;
    r.z0Even = zE;
    r.z0Odd = zO;
    r.zDiff = 2.0 * zO;
    r.epsEffEven = epsE;
    r.epsEffOdd = epsO;
    r.delayEvenPsPerCm = delayPsPerCm( epsE );
    r.delayOddPsPerCm = delayPsPerCm( epsO );
    return r;
}


/// Even and odd impedance of a pair centred between planes aB apart.
static void centredCoupledStripline( double aEr, double aB, double aT, double aW, double aS, double& aZe,
                                     double& aZo )
{
    const double b = aB;
    const double zScale = ETA0 / ( 4.0 * std::sqrt( aEr ) );
    const double tw = std::tanh( PI * aW / ( 2.0 * b ) );
    const double tws = std::tanh( PI * ( aW + aS ) / ( 2.0 * b ) );

    // Cohn (1955): zero-thickness strips by conformal mapping.
    double zE = zScale * ellipticRatio( tw * tws );
    double zO = zScale * ellipticRatio( tw / tws );

    if( aT > 0.0 )
    {
        // Single strip with and without thickness, and the fringing capacitance ratio.
        const double zSt = striplineZ0( aEr, b, aT, aW, 0.5 * ( b - aT ) );
        const double zS0 = zScale * ellipticRatio( tw );
        const double x = 1.0 / ( 1.0 - aT / b );
        // Normalised fringing capacitance C'f / eps of one thick edge (Cohn 1954) and of a thin one.
        const double cft = ( 2.0 * x * std::log( x + 1.0 ) - ( x - 1.0 ) * std::log( x * x - 1.0 ) ) / PI;
        const double cf0 = 2.0 * std::log( 2.0 ) / PI;
        const double ratio = cft / cf0;

        const double yE = 1.0 / zSt - ratio * ( 1.0 / zS0 - 1.0 / zE );

        double yO;

        if( aS / aT >= 5.0 )
        {
            yO = 1.0 / zSt + ratio * ( 1.0 / zO - 1.0 / zS0 );
        }
        else
        {
            // Close spacing: the facing walls form a parallel-plate capacitor to the odd-mode
            // electric wall. Admittance = v * C, so both terms scale with sqrt( er ).
            const double sq = std::sqrt( aEr );
            yO = 1.0 / zO + ( 1.0 / zSt - 1.0 / zS0 ) - 2.0 * sq / ETA0 * ( cft - cf0 )
                 + 2.0 * sq * aT / ( ETA0 * aS );
        }

        zE = 1.0 / yE;
        zO = 1.0 / yO;
    }

    aZe = zE;
    aZo = zO;
}


PairImpedance CoupledStripline( double aEr, double aH, double aT, double aW, double aS, double aA, double aFreq )
{
    (void) aFreq;
    double zE, zO;

    if( aA < 0.0 || std::fabs( aA - 0.5 * ( aH - aT ) ) < 1e-9 * aH )
    {
        centredCoupledStripline( aEr, aH, aT, aW, aS, zE, zO );
    }
    else
    {
        // Off-centre pair: each mode as two centred pairs in parallel, one with the upper and
        // one with the lower plane mirrored (the same construction as the single stripline).
        double ze1, zo1, ze2, zo2;
        centredCoupledStripline( aEr, 2.0 * aA + aT, aT, aW, aS, ze1, zo1 );
        centredCoupledStripline( aEr, 2.0 * ( aH - aA ) - aT, aT, aW, aS, ze2, zo2 );
        zE = 2.0 / ( 1.0 / ze1 + 1.0 / ze2 );
        zO = 2.0 / ( 1.0 / zo1 + 1.0 / zo2 );
    }

    PairImpedance r;
    r.z0Even = zE;
    r.z0Odd = zO;
    r.zDiff = 2.0 * zO;
    r.epsEffEven = aEr;
    r.epsEffOdd = aEr;
    r.delayEvenPsPerCm = delayPsPerCm( aEr );
    r.delayOddPsPerCm = r.delayEvenPsPerCm;
    return r;
}


double MicrostripWidth( double aEr, double aH, double aT, double aZ0, double aFreq )
{
    return solveWidth( aH, aZ0, [&]( double w ) { return Microstrip( aEr, aH, aT, w, aFreq ).z0; } );
}


double StriplineWidth( double aEr, double aH, double aT, double aZ0, double aA, double aFreq )
{
    return solveWidth( aH, aZ0, [&]( double w ) { return Stripline( aEr, aH, aT, w, aA, aFreq ).z0; } );
}


double CoveredMicrostripWidth( double aEr, double aH, double aT, double aZ0, double aD, double aErCover,
                               double aFreq )
{
    return solveWidth( aH, aZ0,
                       [&]( double w ) { return CoveredMicrostrip( aEr, aH, aT, w, aD, aErCover, aFreq ).z0; } );
}


double CoupledMicrostripWidth( double aEr, double aH, double aT, double aZdiff, double aS, double aFreq )
{
    return solveWidth( aH, aZdiff,
                       [&]( double w ) { return CoupledMicrostrip( aEr, aH, aT, w, aS, aFreq ).zDiff; } );
}


double CoupledStriplineWidth( double aEr, double aH, double aT, double aZdiff, double aS, double aA,
                              double aFreq )
{
    return solveWidth( aH, aZdiff,
                       [&]( double w ) { return CoupledStripline( aEr, aH, aT, w, aS, aA, aFreq ).zDiff; } );
}

} // namespace kp
