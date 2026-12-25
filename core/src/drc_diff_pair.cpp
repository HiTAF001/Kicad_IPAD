/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */

/*
 * Differential pair DRC (YH1), written from KiCad 10's documented and observed behaviour and
 * checked against kicad-cli (tools/oracle/dp_drc_check.py); no KiCad code.
 *
 * What KiCad 10 does, and so what is done here:
 * - A net is in a pair when its name ends in + / -, P / N (then optional digits and '_') and the
 *   other net exists.
 * - Every track, arc and via of a pair net gets a diff_pair_gap and a diff_pair_uncoupled
 *   constraint: .kicad_dru rules (last matching rule wins, missing limits from earlier ones),
 *   before them the net class's implicit "(diff pair)" rule whose minimum is the board's
 *   minimum clearance, and a gap minimum below the board's minimum clearance is raised to it
 *   unless an explicit rule set it. Items are grouped by pair and rule names (with KiCad's own
 *   grouping, which also gives some gap violations twice; those are reported once here).
 * - Two straight segments of the pair on one layer are coupled when their lines do not meet
 *   (parallel in integer nm and not on one line, or meeting more than KiCad's 32-bit coordinate
 *   range away), their projections overlap, and nothing else of copper lies
 *   on the shortest line between the overlapping parts (items touching the overlap's ends and
 *   pads a segment leaves are not counted). Two arcs are coupled when they are nearly
 *   concentric and overlap in angle. The gap of a coupled part is its centre line distance
 *   less the half widths.
 * - Gap: a coupled part outside [min, max] (0.5 um tolerance) is a violation, checked again
 *   with the rules of both items. Uncoupled: the longer net's track length less the length of
 *   the coupled parts within the gap rule, against the rule's maximum.
 * Tracks of KiCad's tuning patterns (length meanders) are left out of coupling and lengths, as
 * KiCad does. Not done: skew (needs the length engine, YH2) and time-domain tuning profiles.
 */

#include "drc_diff_pair.h"
#include "custom_rules.h"
#include "pick.h"
#include "sexpr.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <unordered_set>

namespace kp
{

void DiffPairNets( const Board& aBoard, std::vector<int>& aPartner, std::vector<int>* aPolarity )
{
    aPartner.assign( aBoard.nets.size(), 0 );

    if( aPolarity )
        aPolarity->assign( aBoard.nets.size(), 0 );

    for( size_t n = 1; n < aBoard.nets.size(); ++n )
    {
        std::string base, other;
        int         polarity = 0;

        if( !DiffPairBase( aBoard.nets[n], base, other, &polarity ) )
            continue;

        auto it = aBoard.netByName.find( other );

        if( it == aBoard.netByName.end() || it->second <= 0 || it->second == (int) n )
            continue;

        aPartner[n] = it->second;

        if( aPolarity )
            ( *aPolarity )[n] = polarity;
    }
}


namespace
{

using I64 = int64_t;

constexpr I64    EPS_NM = 500;                ///< KiCad's DRC epsilon (0.0005 mm)
constexpr double MIN_PARALLEL_ANGLE = 0.001;  ///< degrees; arcs overlapping less are not coupled
constexpr double PI = 3.14159265358979323846;

// ---- integer geometry (board units: nm, as KiCad) -------------------------------------------

struct V
{
    I64 x = 0, y = 0;
};

V    operator+( V a, V b ) { return { a.x + b.x, a.y + b.y }; }
V    operator-( V a, V b ) { return { a.x - b.x, a.y - b.y }; }
bool operator==( V a, V b ) { return a.x == b.x && a.y == b.y; }

/// a * b + c * d, the nearest that fits 64 bits: items metres apart would not
I64 sumOfProducts( I64 a, I64 b, I64 c, I64 d )
{
    const auto small = []( I64 v ) { return v < 2100000000 && v > -2100000000; };

    if( small( a ) && small( b ) && small( c ) && small( d ) )
        return a * b + c * d;

    return (I64) LimitNumber( (double) a * (double) b + (double) c * (double) d, 9.2e18 );
}

I64 dot( V a, V b ) { return sumOfProducts( a.x, b.x, a.y, b.y ); }
I64 cross( V a, V b ) { return sumOfProducts( a.x, b.y, -a.y, b.x ); }
I64 sq( V a ) { return dot( a, a ); }

I64    roundI( double v ) { return (I64) std::llround( v ); }   // half away from zero
I64    nm( double aMm ) { return roundI( aMm * 1e6 ); }
V      nm( const Pt& p ) { return { nm( p.x ), nm( p.y ) }; }
Pt     mmPt( V v ) { return Pt( (double) v.x / 1e6, (double) v.y / 1e6 ); }
double mm( double aNm ) { return aNm / 1e6; }
double len( V v ) { return std::hypot( (double) v.x, (double) v.y ); }

/// a * b / c, rounded half away from zero.
I64 rescale( I64 a, I64 b, I64 c )
{
#if defined( __SIZEOF_INT128__ )
    __int128 p = (__int128) a * b;
    __int128 r = ( ( p < 0 ) != ( c < 0 ) ) ? -( c / 2 ) : c / 2;
    return (I64) ( ( p + r ) / c );
#else
    return (I64) std::llround( (long double) a * b / c );
#endif
}

struct Seg
{
    V a, b;
};

/// Projection of p on the segment's line.
V lineProject( const Seg& s, V p )
{
    V   d = s.b - s.a;
    I64 l2 = dot( d, d );

    if( l2 == 0 )
        return s.a;

    I64 t = dot( d, p - s.a );
    return { s.a.x + rescale( t, d.x, l2 ), s.a.y + rescale( t, d.y, l2 ) };
}

/// Nearest point of the segment to p.
V nearestPoint( const Seg& s, V p )
{
    V   d = s.b - s.a;
    I64 l2 = dot( d, d );

    if( l2 == 0 )
        return s.a;

    I64 t = dot( d, p - s.a );

    if( t < 0 )
        return s.a;

    if( t > l2 )
        return s.b;

    return { s.a.x + rescale( t, d.x, l2 ), s.a.y + rescale( t, d.y, l2 ) };
}

constexpr I64 FAR_AWAY = (I64) 1 << 62;   ///< beyond any board, and a place can still be added to it

/// a * b / c as KiCad's Windows build gives it: 0 when the result does not fit 64 bits.
I64 rescaleOrZero( I64 a, I64 b, I64 c )
{
#if defined( __SIZEOF_INT128__ )
    __int128 p = (__int128) a * b;
    __int128 r = ( ( p < 0 ) != ( c < 0 ) ) ? -( c / 2 ) : c / 2;
    __int128 q = ( p + r ) / c;
    return ( q > INT64_MAX || q < INT64_MIN ) ? 0 : std::clamp( (I64) q, -FAR_AWAY, FAR_AWAY );
#else
    long double q = std::round( (long double) a * b / c );
    return ( q > 9.2e18L || q < -9.2e18L ) ? 0 : std::clamp( (I64) q, -FAR_AWAY, FAR_AWAY );
#endif
}

/// Lines that do not meet: parallel and not on one line, or (as KiCad) meeting only outside its
/// 32-bit coordinate range, i.e. more than about 2.1 m away.
bool parallelApart( const Seg& p, const Seg& n )
{
    const V   d1 = p.b - p.a, d2 = n.b - n.a, off = n.a - p.a;
    const I64 det = cross( d2, d1 );

    if( det == 0 )
        return cross( d1, off ) != 0;

    const I64 q = cross( d1, off );
    const I64 x = n.a.x + rescaleOrZero( q, d2.x, det ), y = n.a.y + rescaleOrZero( q, d2.y, det );
    return x > INT32_MAX || x < INT32_MIN || y > INT32_MAX || y < INT32_MIN;
}

/// The parts of p and n that face each other: n projected on p's line, clipped to p.
bool commonProjection( const Seg& p, const Seg& n, Seg& pClip, Seg& nClip )
{
    V   pd = p.b - p.a;
    V   projA = lineProject( p, n.a ), projB = lineProject( p, n.b );
    I64 tA = 0, tB = dot( pd, p.b - p.a );
    I64 tpa = dot( pd, projA - p.a ), tpb = dot( pd, projB - p.a );

    if( tB < tA )
        std::swap( tA, tB );

    if( tpb < tpa )
        std::swap( tpa, tpb );

    if( tB <= tpa || tA >= tpb )
        return false;

    I64 t[4] = { 0, dot( pd, p.b - p.a ), dot( pd, projA - p.a ), dot( pd, projB - p.a ) };
    std::sort( t, t + 4 );

    I64 l2 = dot( pd, pd );
    pClip.a = { p.a.x + rescale( pd.x, t[1], l2 ), p.a.y + rescale( pd.y, t[1], l2 ) };
    pClip.b = { p.a.x + rescale( pd.x, t[2], l2 ), p.a.y + rescale( pd.y, t[2], l2 ) };
    nClip.a = lineProject( n, pClip.a );
    nClip.b = lineProject( n, pClip.b );
    return true;
}

/// Closest points of two parallel segments: the first best of the four end point tests.
I64 nearestPoints( const Seg& p, const Seg& n, V& aOnP, V& aOnN )
{
    const V   o[4] = { nearestPoint( n, p.a ), nearestPoint( n, p.b ), nearestPoint( p, n.a ), nearestPoint( p, n.b ) };
    const V   onP[4] = { p.a, p.b, o[2], o[3] };
    const V   onN[4] = { o[0], o[1], n.a, n.b };
    const I64 d[4] = { sq( o[0] - p.a ), sq( o[1] - p.b ), sq( o[2] - n.a ), sq( o[3] - n.b ) };
    int       best = 0;

    for( int i = 1; i < 4; ++i )
    {
        if( d[i] < d[best] )
            best = i;
    }

    aOnP = onP[best];
    aOnN = onN[best];
    return d[best];
}

// ---- angles and arcs -------------------------------------------------------------------------

double normalize( double a )
{
    while( a < 0.0 )
        a += 360.0;

    while( a >= 360.0 )
        a -= 360.0;

    return a;
}

double normalize180( double a )
{
    while( a <= -180.0 )
        a += 360.0;

    while( a > 180.0 )
        a -= 360.0;

    return a;
}

/// Direction of v in degrees (board frame), exact on the axes and diagonals.
double angleOf( double x, double y )
{
    if( x == 0.0 && y == 0.0 )
        return 0.0;

    if( y == 0.0 )
        return x >= 0.0 ? 0.0 : -180.0;

    if( x == 0.0 )
        return y >= 0.0 ? 90.0 : -90.0;

    if( x == y )
        return x >= 0.0 ? 45.0 : -135.0;

    if( x == -y )
        return x >= 0.0 ? -45.0 : 135.0;

    return std::atan2( y, x ) * 180.0 / PI;
}

double angleOf( V v ) { return angleOf( (double) v.x, (double) v.y ); }

double sinDeg( double a )
{
    a = normalize( a );

    if( a == 0.0 || a == 180.0 )
        return 0.0;

    if( a == 90.0 )
        return 1.0;

    if( a == 270.0 )
        return -1.0;

    return std::sin( a * PI / 180.0 );
}

double cosDeg( double a ) { return sinDeg( a + 90.0 ); }

/// Rotates (x, y) by a (KiCad's sense: +90 takes (1, 0) to (0, -1)).
void rotate( double& x, double& y, double a )
{
    a = normalize( a );

    if( a == 0.0 )
        return;

    double nx, ny;

    if( a == 90.0 )
        nx = y, ny = -x;
    else if( a == 180.0 )
        nx = -x, ny = -y;
    else if( a == 270.0 )
        nx = -y, ny = x;
    else
    {
        double s = sinDeg( a ), c = cosDeg( a );
        nx = y * s + x * c;
        ny = y * c - x * s;
    }

    x = nx;
    y = ny;
}

V rotateI( V p, V c, double a )
{
    double x = (double) ( p.x - c.x ), y = (double) ( p.y - c.y );
    rotate( x, y, a );
    return { c.x + roundI( x ), c.y + roundI( y ) };
}

/// a / b * a / b, in that order of operations.
double relSq( double a, double b )
{
    return a / b * a / b;
}

/// Centre of the circle through three points, in nm, computed as KiCad computes it: from the
/// slopes of the chords start-mid and mid-end, with a first-order estimate of how far the ±0.5 nm
/// rounding of the points can move it. A centre on a round grid (100 nm, else 10 nm) within that
/// uncertainty is taken instead, which KiCad does to keep arc centres on round numbers.
V centre3( V aS, V aM, V aE )
{
    const double sx = (double) aS.x, sy = (double) aS.y, mx = (double) aM.x, my = (double) aM.y;
    const double ex = (double) aE.x, ey = (double) aE.y;

    // points within a few nm of each other: no meaningful circle, their centroid
    if( std::max( { sx, mx, ex } ) - std::min( { sx, mx, ex } ) < 5.0
        && std::max( { sy, my, ey } ) - std::min( { sy, my, ey } ) < 5.0 )
    {
        return { roundI( ( sx + mx + ex ) / 3.0 ), roundI( ( sy + my + ey ) / 3.0 ) };
    }

    double dx1 = mx - sx, dy1 = my - sy, dx2 = ex - mx, dy2 = ey - my;

    // one chord horizontal and the other vertical: a half circle, centred between the ends
    if( ( dx1 == 0.0 && dy2 == 0.0 ) || ( dy1 == 0.0 && dx2 == 0.0 ) )
        return { roundI( ( sx + ex ) / 2.0 ), roundI( ( sy + ey ) / 2.0 ) };

    if( dx1 == 0.0 )
        dx1 = std::numeric_limits<double>::epsilon();

    if( dx2 == 0.0 )
        dx2 = -std::numeric_limits<double>::epsilon();

    double       k1 = dy1 / dx1, k2 = dy2 / dx2;
    const double u1 = k1 * std::hypot( 0.5 / dy1, 0.5 / dx1 );
    const double u2 = k2 * std::hypot( 0.5 / dy2, 0.5 / dx2 );

    if( k1 == k2 )
    {
        if( aS == aE )
            return { roundI( ( sx + mx ) / 2.0 ), roundI( ( sy + my ) / 2.0 ) };

        k1 += std::numeric_limits<double>::epsilon();
        k2 -= std::numeric_limits<double>::epsilon();
    }

    if( k1 == 0.0 )
        k1 = 1e-10;

    if( k2 == 0.0 )
        k2 = 1e-10;

    // x = ( k1 k2 (sy - ey) + k2 (sx + mx) - k1 (mx + ex) ) / ( 2 (k2 - k1) ); each term with its
    // uncertainty (covariances ignored)
    const double h = 0.70710678118654752440;
    const double tA = k1 * k2 * ( sy - ey );
    const double uA = tA * std::sqrt( relSq( u1, k1 ) + relSq( u2, k2 ) + h / ( sy - ey ) * h / ( sy - ey ) );
    const double tB = k2 * ( sx + mx );
    const double uB = tB * std::sqrt( relSq( u2, k2 ) + h / ( sx + mx ) * h / ( sx + mx ) );
    const double tC = k1 * ( mx + ex );
    const double uC = tC * std::sqrt( relSq( u1, k1 ) + h / ( mx + ex ) * h / ( mx + ex ) );
    const double den = 2 * ( k2 - k1 );
    const double uDen = 2 * std::sqrt( u2 * u2 + u1 * u1 );
    const double num = tA + tB - tC;
    const double uNum = std::sqrt( uA * uA + uB * uB + uC * uC );
    const double cx = ( tA + tB - tC ) / den;
    const double ucx = cx * std::sqrt( relSq( uNum, num ) + relSq( uDen, den ) );

    // y from the perpendicular bisector of start-mid
    const double ny = ( sx + mx ) / 2.0 - cx;
    const double uny = std::sqrt( 1.0 / 8.0 + ucx * ucx );
    const double t = ny / k1;
    const double ut = t * std::sqrt( relSq( uny, ny ) + relSq( u1, k1 ) );
    const double cy = t + ( sy + my ) / 2.0;
    const double ucy = std::sqrt( ut * ut + 1.0 / 8.0 );

    for( double step : { 100.0, 10.0 } )
    {
        const double gx = std::floor( ( cx + step / 2 ) / step ) * step;
        const double gy = std::floor( ( cy + step / 2 ) / step ) * step;

        if( std::fabs( gx - cx ) < ucx && std::fabs( gy - cy ) < ucy )
            return { roundI( gx ), roundI( gy ) };
    }

    const double lo = (double) INT32_MIN + 100.0, hi = (double) INT32_MAX - 100.0;
    return { roundI( std::clamp( cx, lo, hi ) ), roundI( std::clamp( cy, lo, hi ) ) };
}

/// An arc given by three points (nm), as a track or a clipped piece of one.
struct Arc
{
    V      start, mid, end;
    V      c;
    double r = 0.0;

    Arc() = default;

    Arc( V aStart, V aMid, V aEnd ) :
            start( aStart ),
            mid( aMid ),
            end( aEnd )
    {
        c = centre3( start, mid, end );
        r = len( start - c );
    }

    bool ccw() const { return cross( end - start, mid - start ) < 0; }

    double startAngle() const { return normalize( angleOf( start - c ) ); }
    double endAngle() const { return normalize( angleOf( end - c ) ); }

    /// Signed sweep from start to end through mid (degrees).
    double central() const
    {
        if( start == end )
            return 360.0;

        double a = angleOf( end - c ) - angleOf( start - c );

        if( ccw() )
        {
            if( a < 0.0 )
                a += 360.0;
        }
        else if( a > 0.0 )
        {
            a -= 360.0;
        }

        return a;
    }

    /// The sweep a track's arc reports (via its mid point).
    double trackAngle() const
    {
        return normalize180( angleOf( mid - c ) - angleOf( start - c ) ) + normalize180( angleOf( end - c ) - angleOf( mid - c ) );
    }

    double length() const { return std::fabs( r * central() * PI / 180.0 ); }

    bool inSlice( V p ) const
    {
        double sa = startAngle(), ca = central(), ea = sa + ca;
        double phi = normalize( angleOf( p - c ) );

        if( ca >= 0.0 )
        {
            while( phi < sa )
                phi += 360.0;

            return phi >= sa && phi <= ea;
        }

        while( phi > sa )
            phi -= 360.0;

        return phi <= sa && phi >= ea;
    }

    void rotateAbout( V aCentre, double aAngle )
    {
        *this = Arc( rotateI( start, aCentre, aAngle ), rotateI( mid, aCentre, aAngle ), rotateI( end, aCentre, aAngle ) );
    }
};

/// An arc from its centre, a start point and a signed sweep (degrees).
Arc arcFrom( V aCentre, V aStart, double aSweep )
{
    double mx = (double) ( aStart.x - aCentre.x ), my = (double) ( aStart.y - aCentre.y );
    double ex = mx, ey = my;
    rotate( mx, my, -aSweep / 2.0 );
    rotate( ex, ey, -aSweep );
    return Arc( aStart, { aCentre.x + roundI( mx ), aCentre.y + roundI( my ) }, { aCentre.x + roundI( ex ), aCentre.y + roundI( ey ) } );
}

/// Point of the circle (centre c, integer radius R) nearest to / furthest from p.
V circlePoint( V c, I64 R, V p, bool aFurthest )
{
    V v = p - c;

    if( v.x == 0 && v.y == 0 )
        return aFurthest ? V{ c.x - R, c.y } : V{ c.x + R, c.y };

    double l = (double) roundI( len( v ) );
    V      d = { roundI( (double) v.x * (double) R / l ), roundI( (double) v.y * (double) R / l ) };
    return aFurthest ? c - d : c + d;
}

/// Squared distance between two zero-width arcs, as KiCad measures it for pair arcs.
I64 arcDistanceSq( const Arc& a, const Arc& b )
{
    I64 best = INT64_MAX;
    const I64 eps = roundI( std::min( a.r, b.r ) / 1000.0 );
    const bool colocated = sq( a.c - b.c ) < eps * eps;
    const V    ptsA[2] = { a.start, a.end }, ptsB[2] = { b.start, b.end };

    for( V p : ptsA )
    {
        for( V q : ptsB )
            best = std::min( best, sq( p - q ) );
    }

    if( best == 0 )
        return 0;

    for( V p : ptsA )
    {
        if( b.inSlice( p ) )
        {
            best = sq( p - circlePoint( b.c, (I64) b.r, p, false ) );

            if( colocated || best == 0 )
                return best;
        }
    }

    for( V q : ptsB )
    {
        if( a.inSlice( q ) )
        {
            best = sq( circlePoint( a.c, (I64) a.r, q, false ) - q );

            if( colocated || best == 0 )
                return best;
        }
    }

    if( colocated )
        return best;

    // crossing circles
    const double d = len( b.c - a.c ), ra = (double) (I64) a.r, rb = (double) (I64) b.r;

    if( d > 0.0 && d <= ra + rb && d >= std::fabs( ra - rb ) )
    {
        const double t = ( d * d + ra * ra - rb * rb ) / ( 2.0 * d );
        const double h = std::sqrt( std::max( 0.0, ra * ra - t * t ) );
        const double ux = ( b.c.x - a.c.x ) / d, uy = ( b.c.y - a.c.y ) / d;

        for( int s : { 1, -1 } )
        {
            V x = { a.c.x + roundI( ux * t - s * uy * h ), a.c.y + roundI( uy * t + s * ux * h ) };

            if( a.inSlice( x ) && b.inSlice( x ) )
                return 0;
        }
    }

    const bool contained = (double) sq( a.c - b.c ) < ( a.r - b.r ) * ( a.r - b.r );
    V          p1, p2;

    if( contained && a.r > b.r )
        p1 = circlePoint( a.c, (I64) a.r, b.c, false ), p2 = circlePoint( b.c, (I64) b.r, a.c, true );
    else if( contained )
        p1 = circlePoint( a.c, (I64) a.r, b.c, true ), p2 = circlePoint( b.c, (I64) b.r, a.c, false );
    else
        p1 = circlePoint( a.c, (I64) a.r, b.c, false ), p2 = circlePoint( b.c, (I64) b.r, a.c, false );

    const bool in1 = a.inSlice( p1 ), in2 = b.inSlice( p2 );

    if( in1 && in2 )
        return std::min( best, sq( p1 - p2 ) );

    if( in2 )
    {
        for( V p : ptsA )
            best = std::min( best, sq( p - p2 ) );
    }

    if( in1 )
    {
        for( V q : ptsB )
            best = std::min( best, sq( q - p1 ) );
    }

    return best;
}

/// The angular overlap of two nearly concentric arcs, as pieces of each.
bool commonArcs( const Arc& p, const Arc& n, Arc& pClip, Arc& nClip )
{
    const double ratio = std::fabs( p.r - n.r ) / std::max( p.r, n.r );
    const double centres = (double) roundI( len( p.c - n.c ) );

    if( ratio > 0.5 || centres > std::max( p.r, n.r ) * 0.5 )
        return false;

    const bool pCcw = p.ccw(), nCcw = n.ccw();
    Arc        pa = pCcw ? Arc( p.start, p.mid, p.end ) : Arc( p.end, p.mid, p.start );
    Arc        na = nCcw ? Arc( n.start, n.mid, n.end ) : Arc( n.end, n.mid, n.start );
    const double pStart = pa.startAngle();

    pa.rotateAbout( p.c, pStart );
    na.rotateAbout( n.c, pStart );

    const double pEnd = pa.endAngle(), nStart = na.startAngle(), nEnd = na.endAngle();

    if( nStart >= pEnd || nEnd <= 0.0 )
        return false;

    double clipStart = std::max( 0.0, nStart ), clipEnd = std::min( pEnd, nEnd );
    const double total = clipEnd - clipStart;
    clipStart = normalize( clipStart + pStart );
    clipEnd = normalize( clipEnd + pStart );

    if( total <= MIN_PARALLEL_ANGLE )
        return false;

    auto piece = [&]( const Arc& aArc, bool aCcw )
    {
        const double a = aCcw ? clipStart : clipEnd;
        V            s = { aArc.c.x + roundI( aArc.r * cosDeg( a ) ), aArc.c.y + roundI( aArc.r * sinDeg( a ) ) };
        return arcFrom( aArc.c, s, aCcw ? total : -total );
    };

    pClip = piece( p, pCcw );
    nClip = piece( n, nCcw );
    return pClip.length() >= 1.0 && nClip.length() >= 1.0;
}

// ---- the check -------------------------------------------------------------------------------

struct Item
{
    ItemType type = ItemType::NONE;
    int      index = -1;
    int      net = 0;
    int      layer = -1;
};

/// One evaluated constraint.
struct Limit
{
    RuleLimits  lim;          ///< mm, < 0 = none
    std::string name;         ///< rule name as KiCad keys and reports it
    int         rule = -1;    ///< .kicad_dru rule (explicit), -1 = implicit or none
};

struct Key
{
    int         netP = 0, netN = 0;
    std::string gapName, uncName;
    bool        hasGap = false, hasUnc = false;
    Limit       gap, unc;
};

/// KiCad's ordering of pair groups (it compares the uncoupled rule names only when a gap rule
/// name is set; keys it finds equal share a group).
bool keyLess( const Key& a, const Key& b )
{
    if( a.netP != b.netP )
        return a.netP < b.netP;

    if( a.netN != b.netN )
        return a.netN < b.netN;

    if( a.gapName.empty() )
        return a.gapName < b.gapName;

    return a.uncName < b.uncName;
}

struct Group
{
    Key              key;
    std::vector<int> itemsP, itemsN;   ///< into the item list, file order, unique
};

struct Coupled
{
    int    p = -1, n = -1;   ///< items
    bool   arc = false;
    Seg    segP, segN;       ///< straight: coupled parts
    Arc    arcP, arcN;       ///< arcs: coupled parts
    V      nearP, nearN;
    I64    gap = 0;          ///< nm
    bool   failMin = false, failMax = false;
};

class PairChecker
{
public:
    PairChecker( const Board& b, const DesignRules& r, const CopperIndex& idx, std::vector<DrcItem>& out ) :
            m_b( b ),
            m_r( r ),
            m_idx( idx ),
            m_out( out )
    {
    }

    void Run()
    {
        std::vector<int> partner, polarity;
        DiffPairNets( m_b, partner, &polarity );

        if( std::none_of( partner.begin(), partner.end(), []( int p ) { return p > 0; } ) )
            return;

        collect( partner );

        if( m_items.empty() )
            return;

        m_boardNets.insert( m_b.nets.begin(), m_b.nets.end() );
        std::vector<Group> groups;

        for( int i = 0; i < (int) m_items.size(); ++i )
        {
            const Item& it = m_items[(size_t) i];
            Key         key;

            if( polarity[(size_t) it.net] > 0 )
                key.netP = it.net, key.netN = partner[(size_t) it.net];
            else
                key.netP = partner[(size_t) it.net], key.netN = it.net;

            const RuleSubject s = subject( it, it.layer );

            for( int type = 0; type < 2; ++type )
            {
                Limit c = type == 0 ? evalGap( s, nullptr, it.net, -1 ) : evalUncoupled( s, nullptr );

                if( c.rule >= 0 && m_r.custom->RuleSeverity( c.rule ) == 2 )
                    continue;

                if( type == 0 )
                    key.gap = c, key.gapName = c.name, key.hasGap = true;
                else
                    key.unc = c, key.uncName = c.name, key.hasUnc = true;

                Group* g = nullptr;

                for( Group& e : groups )
                {
                    if( !keyLess( key, e.key ) && !keyLess( e.key, key ) )
                    {
                        g = &e;
                        break;
                    }
                }

                if( !g )
                {
                    groups.push_back( Group() );
                    g = &groups.back();
                    g->key = key;
                }

                std::vector<int>& list = it.net == key.netN ? g->itemsN : g->itemsP;

                if( std::find( list.begin(), list.end(), i ) == list.end() )
                    list.push_back( i );
            }
        }

        const size_t first = m_out.size();

        for( Group& g : groups )
            check( g );

        dedupe( first );
    }

private:
    void collect( const std::vector<int>& aPartner )
    {
        struct Ordered
        {
            int  order;
            Item item;
        };

        std::vector<Ordered> all;
        auto pairNet = [&]( int n ) { return n > 0 && n < (int) aPartner.size() && aPartner[(size_t) n] > 0; };
        auto orderOf = [&]( int doc, int k ) { return doc >= 0 ? doc : (int) ( 1 << 30 ) + k; };

        for( size_t i = 0; i < m_b.tracks.size(); ++i )
        {
            const Track& t = m_b.tracks[i];

            if( pairNet( t.net ) )
                all.push_back( { orderOf( t.docItem, (int) i ), { ItemType::TRACK, (int) i, t.net, t.layer } } );
        }

        for( size_t i = 0; i < m_b.arcs.size(); ++i )
        {
            const ArcTrack& a = m_b.arcs[i];

            if( pairNet( a.net ) )
                all.push_back( { orderOf( a.docItem, (int) i ), { ItemType::ARC, (int) i, a.net, a.layer } } );
        }

        for( size_t i = 0; i < m_b.vias.size(); ++i )
        {
            const Via& v = m_b.vias[i];

            if( !pairNet( v.net ) )
                continue;

            int layer = v.layerA >= 0 ? v.layerA : ( m_b.copperStack.empty() ? -1 : m_b.copperStack.front() );
            all.push_back( { orderOf( v.docItem, (int) i ), { ItemType::VIA, (int) i, v.net, layer } } );
        }

        std::stable_sort( all.begin(), all.end(), []( const Ordered& a, const Ordered& b ) { return a.order < b.order; } );

        for( const Ordered& o : all )
            m_items.push_back( o.item );
    }

    RuleSubject subject( const Item& aItem, int aLayer ) const
    {
        RuleSubject s;
        s.type = aItem.type == ItemType::VIA ? "Via" : "Track";

        if( !m_r.custom || m_r.custom->Empty() )
            return s;

        s.netName = m_b.nets[(size_t) aItem.net];
        s.netClass = m_r.ClassOf( aItem.net ).name;
        s.classes = m_r.ClassNames( aItem.net );

        if( aLayer >= 0 && aLayer < (int) m_b.layers.size() )
        {
            s.layer = m_b.layers[(size_t) aLayer].canonical;
            s.outerLayer = s.layer == "F.Cu" || s.layer == "B.Cu";
        }

        if( aItem.type == ItemType::VIA )
            s.plated = true;

        s.boardNets = &m_boardNets;
        return s;
    }

    /// Net class (of the item, or of either item) whose implicit "(diff pair)" gap rule applies
    /// last: KiCad adds Default's rules first, then the other classes by name.
    const NetClassRule* gapClass( int aNetA, int aNetB ) const
    {
        const NetClassRule* best = nullptr;

        for( int n : { aNetA, aNetB } )
        {
            if( n < 0 )
                continue;

            const NetClassRule& nc = m_r.ClassOf( n );

            if( !nc.hasDiffPairGap )
                continue;

            if( !best || ( best->name != nc.name && ( best->name == "Default" || ( nc.name != "Default" && nc.name > best->name ) ) ) )
                best = &nc;
        }

        return best;
    }

    /// diff_pair_gap for one item (b = nullptr, aNetB = -1) or for two.
    Limit evalGap( const RuleSubject& a, const RuleSubject* b, int aNetA, int aNetB ) const
    {
        Limit c;

        if( m_r.custom )
            c.rule = m_r.custom->Find( RuleConstraint::DIFF_PAIR_GAP, a, c.lim, b );

        const NetClassRule* cls = gapClass( aNetA, aNetB );

        if( c.rule >= 0 )
        {
            c.name = m_r.custom->RuleName( c.rule );

            if( cls && c.lim.min < 0 )
                c.lim.min = m_r.minClearance;

            return c;   // an explicit rule: no board minimum
        }

        if( cls )
        {
            c.lim.min = m_r.minClearance;
            c.name = "netclass '" + cls->diffPairGapFrom + "' (diff pair)";
        }

        if( ( c.lim.min < 0 ? 0.0 : c.lim.min ) < m_r.minClearance )
        {
            c.lim.min = m_r.minClearance;
            c.name = "board minimum";
        }

        return c;
    }

    Limit evalUncoupled( const RuleSubject& a, const RuleSubject* b ) const
    {
        Limit c;

        if( m_r.custom )
            c.rule = m_r.custom->Find( RuleConstraint::DIFF_PAIR_UNCOUPLED, a, c.lim, b );

        if( c.rule >= 0 )
            c.name = m_r.custom->RuleName( c.rule );

        return c;
    }

    // ---- geometry of the board items ----

    Seg seg( const Item& it ) const
    {
        const Track& t = m_b.tracks[(size_t) it.index];
        return { nm( t.start ), nm( t.end ) };
    }

    Arc arc( const Item& it ) const
    {
        const ArcTrack& a = m_b.arcs[(size_t) it.index];
        return Arc( nm( a.start ), nm( a.mid ), nm( a.end ) );
    }

    /// Made by KiCad's length tuner: KiCad leaves these out of coupling and of the lengths.
    bool tuning( const Item& it ) const
    {
        if( it.type == ItemType::TRACK )
            return m_b.tracks[(size_t) it.index].tuning;

        if( it.type == ItemType::ARC )
            return m_b.arcs[(size_t) it.index].tuning;

        return false;
    }

    I64 width( const Item& it ) const
    {
        if( it.type == ItemType::TRACK )
            return nm( m_b.tracks[(size_t) it.index].width );

        if( it.type == ItemType::ARC )
            return nm( m_b.arcs[(size_t) it.index].width );

        return 0;
    }

    double itemLength( const Item& it ) const
    {
        if( it.type == ItemType::TRACK )
        {
            const Seg s = seg( it );
            return len( s.b - s.a );
        }

        if( it.type == ItemType::ARC )
        {
            const Arc a = arc( it );
            return a.r * std::fabs( a.trackAngle() ) * PI / 180.0;
        }

        return 0.0;   // vias
    }

    /// Does a board item (track, arc, via) cover the point (within its half width)?
    bool hits( const CuShape& s, V aPoint ) const
    {
        const Pt p = mmPt( aPoint );

        switch( s.type )
        {
        case ItemType::TRACK:
        {
            const Track& t = m_b.tracks[(size_t) s.index];
            return PointSegmentDistance( p, t.start, t.end ) <= t.width / 2 + 1e-7;
        }
        case ItemType::ARC:
        {
            const ArcTrack& t = m_b.arcs[(size_t) s.index];
            const Arc       a( nm( t.start ), nm( t.mid ), nm( t.end ) );
            const double    w = t.width / 2 * 1e6 + 0.5;
            const V         q = aPoint;

            if( len( q - a.start ) <= w || len( q - a.end ) <= w )
                return true;

            return std::fabs( len( q - a.c ) - a.r ) <= w && a.inSlice( q );
        }
        case ItemType::VIA:
        {
            const Via& v = m_b.vias[(size_t) s.index];
            double     size = v.size;

            for( const auto& o : v.sizeOverride )
                size = std::max( size, o.second );

            return std::hypot( p.x - v.pos.x, p.y - v.pos.y ) <= size / 2 + 1e-7;
        }
        default: return false;
        }
    }

    Pt itemStart( const Item& it ) const
    {
        if( it.type == ItemType::TRACK )
            return m_b.tracks[(size_t) it.index].start;

        if( it.type == ItemType::ARC )
            return m_b.arcs[(size_t) it.index].start;

        return m_b.vias[(size_t) it.index].pos;
    }

    Pt itemEnd( const Item& it ) const
    {
        if( it.type == ItemType::TRACK )
            return m_b.tracks[(size_t) it.index].end;

        if( it.type == ItemType::ARC )
            return m_b.arcs[(size_t) it.index].end;

        return m_b.vias[(size_t) it.index].pos;
    }

    bool leavesPad( const Pad& aPad, const Item& it ) const
    {
        // a point right on the outline: KiCad has it outside at a right or top edge, inside at a left or bottom
        // one, and outside at a round end (a polygon within the curve)
        auto inside = [&]( const Pt& aPt )
        {
            const PadGeom& g = aPad.geom;
            const double   sx = std::fabs( g.size.x ), sy = std::fabs( g.size.y ), middle = std::fabs( sx - sy ) / 2;

            if( g.shape == PadShape::CIRCLE || g.shape == PadShape::OVAL )
            {
                const Pt q = RotatePt( aPt - aPad.pos, -aPad.angle ) - g.offset;

                if( g.shape == PadShape::CIRCLE || std::fabs( sx > sy ? q.x : q.y ) >= middle )
                    return PadContains( aPad, aPt, -2e-6 );
            }

            return PadContains( aPad, Pt( aPt.x + 2e-7, aPt.y - 2e-7 ), 0.0 );
        };

        return inside( itemStart( it ) ) != inside( itemEnd( it ) );
    }

    /// Is there copper on the line between the two coupled parts (other than the exceptions)?
    bool blocked( const Coupled& c ) const
    {
        const Item& ip = m_items[(size_t) c.p];
        const Item& in = m_items[(size_t) c.n];
        const V     from = c.arc ? c.arcN.mid : c.nearN;
        const V     to = c.arc ? c.arcP.mid : c.nearP;

        CuShape probe;
        Prim    line;
        line.kind = Prim::SEGMENT;
        line.a = mmPt( from );
        line.b = mmPt( to );
        line.Finish();
        probe.layer = ip.layer;
        probe.prims.push_back( line );
        probe.Finish();

        BBox box = probe.box;
        box.add( Pt( box.minX, box.minY ), 1e-6 );
        box.add( Pt( box.maxX, box.maxY ), 1e-6 );

        std::vector<int> near;
        m_idx.Query( ip.layer, box, near );

        const V ends[4] = { c.arc ? c.arcN.start : c.segN.a, c.arc ? c.arcN.end : c.segN.b,
                            c.arc ? c.arcP.start : c.segP.a, c.arc ? c.arcP.end : c.segP.b };

        for( int id : near )
        {
            const CuShape& s = m_idx.Shapes()[(size_t) id];

            if( s.type == ItemType::ZONE )
                continue;   // zones are not part of this test in KiCad

            if( ( s.type == ip.type && s.index == ip.index ) || ( s.type == in.type && s.index == in.index ) )
                continue;

            if( s.type == ItemType::TRACK || s.type == ItemType::ARC || s.type == ItemType::VIA )
            {
                if( c.arc )
                {
                    if( s.net == ip.net || s.net == in.net )
                        continue;
                }
                else if( hits( s, ends[0] ) || hits( s, ends[1] ) || hits( s, ends[2] ) || hits( s, ends[3] ) )
                {
                    continue;
                }
            }
            else if( s.type == ItemType::PAD )
            {
                const Pad& pad = m_b.pads[(size_t) s.index];

                if( leavesPad( pad, ip ) || leavesPad( pad, in ) )
                    continue;
            }

            if( ShapeDistance( probe, s ) <= 1e-7 )
                return true;
        }

        return false;
    }

    void couple( const Group& g, std::vector<Coupled>& aOut ) const
    {
        for( int p : g.itemsP )
        {
            const Item& ip = m_items[(size_t) p];

            if( ip.type != ItemType::TRACK || tuning( ip ) )
                continue;

            const Seg sp = seg( ip );

            for( int n : g.itemsN )
            {
                const Item& in = m_items[(size_t) n];

                if( in.type != ItemType::TRACK || in.layer != ip.layer || tuning( in ) )
                    continue;

                const Seg sn = seg( in );

                if( sq( sp.b - sp.a ) <= 2 || sq( sn.b - sn.a ) <= 2 || !parallelApart( sp, sn ) )
                    continue;

                Coupled c;
                c.p = p;
                c.n = n;

                if( !commonProjection( sp, sn, c.segP, c.segN ) )
                    continue;

                const I64 d2 = nearestPoints( c.segP, c.segN, c.nearP, c.nearN );
                c.gap = (I64) std::sqrt( (double) d2 ) - ( width( ip ) + width( in ) ) / 2;

                if( !blocked( c ) )
                    aOut.push_back( c );
            }
        }

        for( int p : g.itemsP )
        {
            const Item& ip = m_items[(size_t) p];

            if( ip.type != ItemType::ARC || tuning( ip ) )
                continue;

            const Arc ap = arc( ip );

            for( int n : g.itemsN )
            {
                const Item& in = m_items[(size_t) n];

                if( in.type != ItemType::ARC || in.layer != ip.layer || tuning( in ) )
                    continue;

                const Arc an = arc( in );
                const I64 w = width( ip );

                if( itemLength( ip ) <= 2.0 || itemLength( in ) <= 2.0 || sq( ap.c - an.c ) >= sq( { w, 0 } ) )
                    continue;

                Coupled c;
                c.p = p;
                c.n = n;
                c.arc = true;

                if( !commonArcs( ap, an, c.arcP, c.arcN ) )
                    continue;

                c.gap = (I64) std::sqrt( (double) arcDistanceSq( c.arcP, c.arcN ) ) - ( width( ip ) + width( in ) ) / 2;

                if( !blocked( c ) )
                    aOut.push_back( c );
            }
        }
    }

    Severity severityOf( DrcCode aCode, int aRule ) const
    {
        if( aRule >= 0 && m_r.custom && m_r.custom->RuleSeverity( aRule ) >= 0 )
            return (Severity) m_r.custom->RuleSeverity( aRule );

        return m_r.severity[(int) aCode];
    }

    DrcItem& add( DrcCode aCode, int aRule, const Pt& aPos, int aLayer )
    {
        DrcItem it;
        it.code = aCode;
        it.severity = severityOf( aCode, aRule );
        it.pos = aPos;
        it.layer = aLayer;

        if( aRule >= 0 )
            it.rule = m_r.custom->RuleName( aRule );

        m_out.push_back( it );
        return m_out.back();
    }

    static DrcRef ref( const Item& it ) { return { it.type, it.index }; }

    void check( const Group& g )
    {
        std::vector<Coupled> coupled;
        couple( g, coupled );

        // lengths as KiCad sums them (whole nm after each item)
        I64 lenP = 0, lenN = 0;

        for( int i : g.itemsN )
        {
            if( !tuning( m_items[(size_t) i] ) )
                lenN = (I64) ( (double) lenN + itemLength( m_items[(size_t) i] ) );
        }

        for( int i : g.itemsP )
        {
            if( !tuning( m_items[(size_t) i] ) )
                lenP = (I64) ( (double) lenP + itemLength( m_items[(size_t) i] ) );
        }

        I64 total = 0;

        for( Coupled& c : coupled )
        {
            const I64 l = c.arc ? (I64) c.arcN.length() : roundI( len( c.segN.b - c.segN.a ) );

            if( g.key.hasGap )
            {
                const RuleLimits& lim = g.key.gap.lim;
                c.failMin = lim.min >= 0 && c.gap < nm( lim.min ) - EPS_NM;
                c.failMax = lim.max >= 0 && c.gap > nm( lim.max ) + EPS_NM;
            }

            if( !c.failMin && !c.failMax )
                total += l;
        }

        const I64 uncoupled = std::max( lenN, lenP ) - total;
        bool      uncoupledViolation = false;

        if( g.key.hasUnc && ( !g.itemsP.empty() || !g.itemsN.empty() ) && g.key.unc.lim.max >= 0
            && uncoupled > nm( g.key.unc.lim.max ) )
        {
            const Item& first = !g.itemsN.empty() ? m_items[(size_t) g.itemsN.front()] : m_items[(size_t) g.itemsP.front()];
            DrcItem&    it = add( DrcCode::DIFF_PAIR_UNCOUPLED, g.key.unc.rule, itemStart( first ), first.layer );

            if( !g.itemsP.empty() )
                it.a = ref( m_items[(size_t) g.itemsP.front()] );

            if( !g.itemsN.empty() )
                it.b = ref( m_items[(size_t) g.itemsN.front()] );

            it.actual = mm( (double) uncoupled );
            it.required = g.key.unc.lim.max;
            it.aboveMax = true;
            it.netA = g.key.netP;
            it.netB = g.key.netN;
            uncoupledViolation = true;
        }

        if( !g.key.hasGap || !( uncoupledViolation || !g.key.hasUnc ) )
            return;

        for( Coupled& c : coupled )
        {
            if( !c.failMin && !c.failMax )
                continue;

            // again with the rules of both items (KiCad: a rule may name either)
            const Item&       ip = m_items[(size_t) c.p];
            const Item&       in = m_items[(size_t) c.n];
            const RuleSubject sp = subject( ip, ip.layer ), sn = subject( in, ip.layer );
            const Limit       v = evalGap( sp, &sn, ip.net, in.net );

            if( !( v.lim.min >= 0 && c.gap < nm( v.lim.min ) ) )
                c.failMin = false;

            if( !( v.lim.max >= 0 && c.gap > nm( v.lim.max ) ) )
                c.failMax = false;

            if( !c.failMin && !c.failMax )
                continue;

            Pt pos;

            if( in.type == ItemType::TRACK )
            {
                const Track& t = m_b.tracks[(size_t) in.index];
                pos = Pt( ( t.start.x + t.end.x ) / 2, ( t.start.y + t.end.y ) / 2 );
            }
            else
            {
                pos = m_b.arcs[(size_t) in.index].mid;
            }

            DrcItem& it = add( DrcCode::DIFF_PAIR_GAP, g.key.gap.rule, pos, in.layer );
            it.a = ref( ip );
            it.b = ref( in );
            it.actual = mm( (double) c.gap );
            it.required = c.failMin ? v.lim.min : v.lim.max;
            it.aboveMax = !c.failMin;
            it.netA = ip.net;
            it.netB = in.net;
        }
    }

    /// KiCad reports a gap violation once per group it is in; keep one.
    void dedupe( size_t aFirst )
    {
        std::vector<DrcItem> kept;

        for( size_t i = aFirst; i < m_out.size(); ++i )
        {
            const DrcItem& it = m_out[i];
            bool           dup = std::any_of( kept.begin(), kept.end(), [&]( const DrcItem& k )
            {
                return k.code == it.code && k.a.type == it.a.type && k.a.index == it.a.index && k.b.type == it.b.type
                       && k.b.index == it.b.index && k.actual == it.actual && k.required == it.required;
            } );

            if( !dup )
                kept.push_back( it );
        }

        m_out.resize( aFirst );
        m_out.insert( m_out.end(), kept.begin(), kept.end() );
    }

    const Board&          m_b;
    const DesignRules&    m_r;
    const CopperIndex&    m_idx;
    std::vector<DrcItem>& m_out;
    std::vector<Item>     m_items;
    std::unordered_set<std::string> m_boardNets;
};

} // anonymous namespace


void CheckDiffPairs( const Board& aBoard, const DesignRules& aRules, const CopperIndex& aCopper,
                     std::vector<DrcItem>& aOut )
{
    PairChecker( aBoard, aRules, aCopper, aOut ).Run();
}

} // namespace kp
