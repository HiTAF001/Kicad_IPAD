/*
 * Netloom - PCB design for tablets
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */
#include "step_out.h"

#include "copper_poly.h"
#include "i18n.h"
#include "outline.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <tuple>
#include <unordered_map>

namespace kp
{

namespace
{

constexpr double PI = 3.14159265358979323846;

/// Ends of board edges this close belong together (as in ChainOutlines).
constexpr double JOIN = 0.02;

/// Holes closer than this to another hole or to the board's edge are cut out together with it.
constexpr double TOUCH = 0.005;

/// How exact the polygons are that holes are cut from; the arcs are found again afterwards.
constexpr double FINE = 0.0003;

/// Triangles whose corners are this close to one plane are one face; the models of the library
/// are kept in steps of 0.004 mm.
constexpr double FLAT = 0.004;

/// Borders of a face keep this distance from each other.
constexpr double CLEAR = 1e-4;

/// Models with more faces than this are written as a box.
constexpr size_t MAX_FACES = 12000;

using Vec3 = std::array<double, 3>;

Vec3 operator-( const Vec3& a, const Vec3& b )
{
    return { a[0] - b[0], a[1] - b[1], a[2] - b[2] };
}

Vec3 cross( const Vec3& a, const Vec3& b )
{
    return { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] };
}

double dot( const Vec3& a, const Vec3& b )
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

double length( const Vec3& a )
{
    return std::sqrt( dot( a, a ) );
}

Vec3 unit( const Vec3& a )
{
    const double l = length( a );
    return l > 0 ? Vec3 { a[0] / l, a[1] / l, a[2] / l } : Vec3 { 0, 0, 1 };
}


// ---- Flat geometry of the bare board, Y up ---------------------------------------------------

/// A line or an arc; a full circle starts and ends at the same point.
struct Edge
{
    Pt     a, b;
    bool   arc = false;
    bool   ccw = true;
    Pt     centre;
    double radius = 0;

    bool Closed() const { return arc && a.x == b.x && a.y == b.y; }
};

using Loop = std::vector<Edge>;

struct Region
{
    Loop              outer; ///< counterclockwise
    std::vector<Loop> holes; ///< clockwise
};

double cross2( const Pt& a, const Pt& b )
{
    return a.x * b.y - a.y * b.x;
}


double distance( const Pt& a, const Pt& b )
{
    return std::hypot( a.x - b.x, a.y - b.y );
}


/// A piece of the board's edge before it is joined to its neighbours: a line, or an arc over m.
struct Piece
{
    Pt   a, m, b;
    bool arc = false;
};


Edge edgeOf( const Piece& p )
{
    Edge e;
    e.a = p.a;
    e.b = p.b;

    if( !p.arc )
        return e;

    const Pt     u = p.m - p.a, v = p.b - p.a;
    const double d = 2 * cross2( u, v );

    // three points in a line: an arc of a huge circle is as good as a line
    if( std::fabs( d ) < 1e-9 )
        return e;

    const double uu = u.x * u.x + u.y * u.y, vv = v.x * v.x + v.y * v.y;
    const Pt     c( ( v.y * uu - u.y * vv ) / d, ( u.x * vv - v.x * uu ) / d );
    e.radius = std::hypot( c.x, c.y );

    if( e.radius > 1e5 )
        return e;

    e.arc = true;
    e.centre = p.a + c;
    e.ccw = d > 0;
    return e;
}


Edge circle( const Pt& aCentre, double aRadius, bool aCcw )
{
    Edge e;
    e.arc = true;
    e.ccw = aCcw;
    e.centre = aCentre;
    e.radius = aRadius;
    e.a = e.b = Pt( aCentre.x + aRadius, aCentre.y );
    return e;
}


Loop reversed( const Loop& aLoop )
{
    Loop out( aLoop.rbegin(), aLoop.rend() );

    for( Edge& e : out )
    {
        std::swap( e.a, e.b );
        e.ccw = !e.ccw;
    }

    return out;
}


Loop loopOf( const Path& aPath )
{
    Loop out;

    for( size_t i = 0; i < aPath.size(); ++i )
    {
        Edge e;
        e.a = aPath[i];
        e.b = aPath[( i + 1 ) % aPath.size()];

        if( distance( e.a, e.b ) > 1e-6 )
            out.push_back( e );
    }

    return out;
}


/// The loop as a polygon.
Path flatten( const Loop& aLoop, double aError = 0.005 )
{
    Path out;

    for( const Edge& e : aLoop )
    {
        out.push_back( e.a );

        if( !e.arc )
            continue;

        const double from = std::atan2( e.a.y - e.centre.y, e.a.x - e.centre.x );
        double       sweep = 2 * PI;

        if( !e.Closed() )
        {
            sweep = std::atan2( e.b.y - e.centre.y, e.b.x - e.centre.x ) - from;

            if( !e.ccw )
                sweep = -sweep;

            while( sweep <= 0 )
                sweep += 2 * PI;
        }

        const double step = 2 * std::acos( std::max( 0.0, 1 - aError / std::max( e.radius, aError ) ) );
        const int    n = std::max( e.Closed() ? 12 : 2, (int) std::ceil( sweep / std::max( step, 0.002 ) ) );

        for( int k = 1; k < n; ++k )
        {
            const double t = from + ( e.ccw ? sweep : -sweep ) * k / n;
            out.push_back( Pt( e.centre.x + e.radius * std::cos( t ), e.centre.y + e.radius * std::sin( t ) ) );
        }
    }

    return out;
}


double area( const Path& p )
{
    double sum = 0;

    for( size_t i = 0; i < p.size(); ++i )
        sum += cross2( p[i], p[( i + 1 ) % p.size()] );

    return sum / 2;
}


bool contains( const Path& p, const Pt& q )
{
    bool in = false;

    for( size_t i = 0, j = p.size() - 1; i < p.size(); j = i++ )
    {
        if( ( p[i].y > q.y ) != ( p[j].y > q.y )
            && q.x < ( p[j].x - p[i].x ) * ( q.y - p[i].y ) / ( p[j].y - p[i].y ) + p[i].x )
            in = !in;
    }

    return in;
}


double pointToSegment( const Pt& p, const Pt& a, const Pt& b )
{
    const Pt     d = b - a;
    const double l = d.x * d.x + d.y * d.y;
    const double t = l > 0 ? std::clamp( ( ( p.x - a.x ) * d.x + ( p.y - a.y ) * d.y ) / l, 0.0, 1.0 ) : 0.0;
    return distance( p, a + d * t );
}


double segmentToSegment( const Pt& a, const Pt& b, const Pt& c, const Pt& d )
{
    const Pt     u = b - a, v = d - c;
    const double k = cross2( u, v );

    if( std::fabs( k ) > 1e-12 )
    {
        const double s = cross2( c - a, v ) / k, t = cross2( c - a, u ) / k;

        if( s >= 0 && s <= 1 && t >= 0 && t <= 1 )
            return 0;
    }

    return std::min( { pointToSegment( a, c, d ), pointToSegment( b, c, d ), pointToSegment( c, a, b ),
                       pointToSegment( d, a, b ) } );
}


/// A drilled hole or slot: everything within radius of the line p-q.
struct Drill
{
    Pt     p, q;
    double radius = 0;

    bool Round() const { return distance( p, q ) < 1e-6; }

    Loop Outline() const // clockwise
    {
        if( Round() )
            return { circle( p, radius, false ) };

        const Pt d = ( q - p ) * ( 1 / distance( p, q ) );
        const Pt n( -d.y * radius, d.x * radius );
        Edge     there, end, back, start;
        there.a = p + n;
        there.b = q + n;
        end.a = q + n;
        end.b = q - n;
        back.a = q - n;
        back.b = p - n;
        start.a = p - n;
        start.b = p + n;

        for( Edge* e : { &end, &start } )
        {
            e->arc = true;
            e->ccw = false;
            e->radius = radius;
        }

        end.centre = q;
        start.centre = p;
        return { there, end, back, start };
    }
};


/// A polygon with the arcs it was made from: runs of sides on one of the circles become an arc again.
Loop withArcs( const Path& aPath, const std::vector<Edge>& aCircles )
{
    constexpr double NEAR = 4 * FINE;
    Path             p;

    for( const Pt& q : aPath )
    {
        if( p.empty() || distance( p.back(), q ) > FINE )
            p.push_back( q );
    }

    while( p.size() > 3 && distance( p.back(), p.front() ) <= FINE )
        p.pop_back();

    const size_t     n = p.size();
    std::vector<int> on( n, -1 );

    auto lies = [&]( size_t i, int k )
    {
        const Pt    &a = p[i], &b = p[( i + 1 ) % n];
        const Edge& e = aCircles[(size_t) k];
        return std::fabs( distance( a, e.centre ) - e.radius ) <= NEAR
               && std::fabs( distance( b, e.centre ) - e.radius ) <= NEAR
               && std::fabs( distance( ( a + b ) * 0.5, e.centre ) - e.radius ) <= 2 * NEAR;
    };

    for( size_t i = 0; i < n; ++i )
    {
        if( i > 0 && on[i - 1] >= 0 && lies( i, on[i - 1] ) )
        {
            on[i] = on[i - 1];
            continue;
        }

        for( int k = 0; k < (int) aCircles.size() && on[i] < 0; ++k )
        {
            if( lies( i, k ) )
                on[i] = k;
        }
    }

    size_t first = 0;

    while( first < n && on[first] == on[( first + n - 1 ) % n] )
        ++first;

    if( first == n && n > 0 && on[0] >= 0 )
        return { circle( aCircles[(size_t) on[0]].centre, aCircles[(size_t) on[0]].radius, area( p ) > 0 ) };

    first %= std::max<size_t>( n, 1 );
    Loop out;

    for( size_t i = 0; i < n; )
    {
        const size_t from = first + i;
        size_t       run = 1;

        while( i + run < n && on[( from + run ) % n] == on[from % n] )
            ++run;

        if( on[from % n] >= 0 && run >= 3 )
        {
            out.push_back( edgeOf( { p[from % n], p[( from + run / 2 ) % n], p[( from + run ) % n], true } ) );
        }
        else
        {
            // straight: corners that turn nothing go
            Pt a = p[from % n];

            for( size_t k = 1; k <= run; ++k )
            {
                const Pt b = p[( from + k ) % n];

                if( k < run && pointToSegment( b, a, p[( from + k + 1 ) % n] ) < FINE / 2 )
                    continue;

                out.push_back( edgeOf( { a, {}, b, false } ) );
                a = b;
            }
        }

        i += run;
    }

    return out;
}


/// Closed loops from the pieces on the edge layer; aOpen gets the number of ends without a partner.
std::vector<Loop> chain( std::vector<Piece> aPieces, int& aOpen )
{
    std::vector<Loop> out;
    std::vector<bool> used( aPieces.size(), false );

    for( size_t first = 0; first < aPieces.size(); ++first )
    {
        if( used[first] )
            continue;

        used[first] = true;
        std::vector<Piece> line { aPieces[first] };
        bool               closed = false;

        while( !closed )
        {
            const Pt end = line.back().b;
            double   best = JOIN;
            size_t   next = aPieces.size();
            bool     turn = false;

            if( distance( end, line.front().a ) <= JOIN && ( line.size() > 1 || line[0].arc ) )
            {
                closed = true;
                break;
            }

            for( size_t i = 0; i < aPieces.size(); ++i )
            {
                if( used[i] )
                    continue;

                if( const double d = distance( end, aPieces[i].a ); d <= best )
                    best = d, next = i, turn = false;

                if( const double d = distance( end, aPieces[i].b ); d < best )
                    best = d, next = i, turn = true;
            }

            if( next == aPieces.size() )
                break;

            used[next] = true;
            Piece p = aPieces[next];

            if( turn )
                std::swap( p.a, p.b );

            p.a = end;
            line.push_back( p );
        }

        if( !closed )
        {
            ++aOpen;
            continue;
        }

        line.back().b = line.front().a;
        Loop loop;

        for( const Piece& p : line )
        {
            if( distance( p.a, p.b ) > 1e-6 )
                loop.push_back( edgeOf( p ) );
        }

        if( !loop.empty() )
            out.push_back( loop );
    }

    return out;
}


/// The loops drawn on Edge.Cuts.
std::vector<Loop> edgeLoops( const Board& b, int& aOpen )
{
    std::vector<Piece> pieces;
    std::vector<Loop>  loops;

    auto flip = []( const Pt& p ) { return Pt( p.x, -p.y ); };

    for( const Shape& s : b.shapes )
    {
        if( s.decoration || s.layer < 0 || b.layers[(size_t) s.layer].kind != LayerKind::EDGE )
            continue;

        if( s.type == ShapeType::CIRCLE )
        {
            if( const double r = distance( s.start, s.end ); r > 1e-3 )
                loops.push_back( { circle( flip( s.start ), r, true ) } );
        }
        else if( s.type == ShapeType::ARC )
        {
            pieces.push_back( { flip( s.start ), flip( s.mid ), flip( s.end ), true } );
        }
        else if( s.type == ShapeType::RECT && s.radius > 1e-6 )
        {
            const double x0 = std::min( s.start.x, s.end.x ), x1 = std::max( s.start.x, s.end.x );
            const double y0 = std::min( -s.start.y, -s.end.y ), y1 = std::max( -s.start.y, -s.end.y );
            const double r = std::min( { s.radius, ( x1 - x0 ) / 2, ( y1 - y0 ) / 2 } ), k = r * ( 1 - std::sqrt( 0.5 ) );
            const Pt     on[8] = { { x0 + r, y0 }, { x1 - r, y0 }, { x1, y0 + r }, { x1, y1 - r },
                                   { x1 - r, y1 }, { x0 + r, y1 }, { x0, y1 - r }, { x0, y0 + r } };
            const Pt     mid[4] = { { x1 - k, y0 + k }, { x1 - k, y1 - k }, { x0 + k, y1 - k }, { x0 + k, y0 + k } };
            Loop         loop;

            for( int i = 0; i < 4; ++i )
            {
                if( distance( on[2 * i], on[2 * i + 1] ) > 1e-6 )
                    loop.push_back( edgeOf( { on[2 * i], {}, on[2 * i + 1], false } ) );

                loop.push_back( edgeOf( { on[2 * i + 1], mid[i], on[( 2 * i + 2 ) % 8], true } ) );
            }

            loops.push_back( loop );
        }
        else
        {
            const Path p = OutlinePiece( s );

            for( size_t i = 0; i + 1 < p.size(); ++i )
            {
                if( distance( p[i], p[i + 1] ) > 1e-6 )
                    pieces.push_back( { flip( p[i] ), {}, flip( p[i + 1] ), false } );
            }
        }
    }

    for( Loop& l : chain( std::move( pieces ), aOpen ) )
        loops.push_back( std::move( l ) );

    return loops;
}


std::vector<Drill> drills( const Board& b, bool aVias )
{
    std::vector<Drill> out;

    for( const Pad& p : b.pads )
    {
        const double w = p.drill.x, h = p.drillOval ? p.drill.y : p.drill.x;

        if( w <= 0 || h <= 0 )
            continue;

        const double r = std::min( w, h ) / 2;
        const Pt     half = RotatePt( w > h ? Pt( w / 2 - r, 0 ) : Pt( 0, h / 2 - r ), p.angle );
        const Pt     from = p.pos - half, to = p.pos + half;
        out.push_back( { Pt( from.x, -from.y ), Pt( to.x, -to.y ), r } );
    }

    const int last = (int) b.copperStack.size() - 1;

    for( const Via& v : b.vias )
    {
        const int a = v.layerA >= 0 ? b.layers[(size_t) v.layerA].copperOrder : 0;
        const int z = v.layerB >= 0 ? b.layers[(size_t) v.layerB].copperOrder : last;

        if( aVias && v.drill > 0 && std::min( a, z ) <= 0 && std::max( a, z ) >= last )
            out.push_back( { Pt( v.pos.x, -v.pos.y ), Pt( v.pos.x, -v.pos.y ), v.drill / 2 } );
    }

    // a hole inside another one says nothing new
    std::stable_sort( out.begin(), out.end(), []( const Drill& x, const Drill& y ) { return x.radius > y.radius; } );
    std::vector<Drill> kept;

    for( const Drill& d : out )
    {
        const bool inside = std::any_of( kept.begin(), kept.end(), [&]( const Drill& k ) {
            const double room = k.radius - d.radius + 1e-6;
            return pointToSegment( d.p, k.p, k.q ) <= room && pointToSegment( d.q, k.p, k.q ) <= room;
        } );

        if( !inside )
            kept.push_back( d );
    }

    return kept;
}


/// The bare board as areas with holes: exact, except where holes run into each other or into the
/// board's edge.
std::vector<Region> regions( std::vector<Loop> aLoops, const std::vector<Drill>& aDrills )
{
    std::vector<Path> flat;

    for( Loop& l : aLoops )
    {
        Path p = flatten( l );

        if( area( p ) < 0 )
        {
            l = reversed( l );
            p = flatten( l );
        }

        flat.push_back( std::move( p ) );
    }

    // loops inside an even number of others hold material, the rest are cutouts
    std::vector<size_t> outers, cutouts;

    for( size_t i = 0; i < aLoops.size(); ++i )
    {
        size_t depth = 0;

        for( size_t k = 0; k < aLoops.size(); ++k )
            depth += k != i && std::fabs( area( flat[k] ) ) > std::fabs( area( flat[i] ) ) && contains( flat[k], flat[i][0] );

        ( depth % 2 ? cutouts : outers ).push_back( i );
    }

    auto touchesLoop = [&]( const Drill& d, const Path& p )
    {
        for( size_t i = 0; i < p.size(); ++i )
        {
            if( segmentToSegment( d.p, d.q, p[i], p[( i + 1 ) % p.size()] ) <= d.radius + TOUCH )
                return true;
        }

        return false;
    };

    std::vector<bool> loopHit( aLoops.size(), false ), drillHit( aDrills.size(), false );

    for( size_t d = 0; d < aDrills.size(); ++d )
    {
        for( size_t i = 0; i < aLoops.size(); ++i )
        {
            if( touchesLoop( aDrills[d], flat[i] ) )
                loopHit[i] = drillHit[d] = true;
        }

        for( size_t k = 0; k < d; ++k )
        {
            if( segmentToSegment( aDrills[d].p, aDrills[d].q, aDrills[k].p, aDrills[k].q )
                <= aDrills[d].radius + aDrills[k].radius + TOUCH )
                drillHit[d] = drillHit[k] = true;
        }
    }

    NmPaths           cut;
    std::vector<Edge> circles;

    auto keepCircles = [&]( const Loop& l )
    {
        for( const Edge& e : l )
        {
            if( e.arc )
                circles.push_back( e );
        }
    };

    for( size_t d = 0; d < aDrills.size(); ++d )
    {
        if( drillHit[d] )
        {
            AppendOutline( ToNm( flatten( aDrills[d].Outline(), FINE ) ), cut );
            keepCircles( aDrills[d].Outline() );
        }
    }

    for( size_t i = 0; i < aLoops.size(); ++i )
    {
        if( loopHit[i] )
            keepCircles( aLoops[i] );
    }

    // thin webs between holes that almost touch would only break
    constexpr double WEB = TOUCH * 1e6, EXACT = 100;
    cut = Offset( Offset( Union( cut ), WEB, Corners::ROUND, EXACT ), -WEB, Corners::ROUND, EXACT );

    std::vector<Region> out;
    std::vector<Loop>   holes;

    auto addPolygons = [&]( const NmPaths& aPaths )
    {
        for( const NmPath& p : aPaths )
        {
            Path points;

            for( const NmPoint& q : p )
                points.push_back( FromNm( q ) );

            if( const double a = area( points ); a > 1e-6 )
                out.push_back( { withArcs( points, circles ), {} } );
            else if( a < -1e-6 )
                holes.push_back( withArcs( points, circles ) );
        }
    };

    for( size_t i : outers )
    {
        // the edge with the holes and cutouts that run into it
        NmPaths touching;

        for( size_t c : cutouts )
        {
            if( loopHit[c] && contains( flat[i], flat[c][0] ) )
                AppendOutline( ToNm( flatten( aLoops[c], FINE ) ), touching );
        }

        if( !loopHit[i] && touching.empty() )
        {
            out.push_back( { aLoops[i], {} } );
            continue;
        }

        NmPaths body;
        AppendOutline( ToNm( flatten( aLoops[i], FINE ) ), body );
        addPolygons( Subtract( body, Union( touching, cut ) ) );
    }

    for( size_t c : cutouts )
    {
        if( !loopHit[c] )
            holes.push_back( reversed( aLoops[c] ) );
    }

    // holes that only run into each other
    for( const NmPath& p : cut )
    {
        Path points;

        for( const NmPoint& q : p )
            points.push_back( FromNm( q ) );

        const bool alone = std::none_of( aLoops.begin(), aLoops.end(), [&]( const Loop& l ) {
            const size_t i = size_t( &l - aLoops.data() );

            if( !loopHit[i] )
                return false;

            for( size_t k = 0; k < points.size(); ++k )
            {
                for( size_t n = 0; n < flat[i].size(); ++n )
                {
                    if( segmentToSegment( points[k], points[( k + 1 ) % points.size()], flat[i][n],
                                          flat[i][( n + 1 ) % flat[i].size()] ) <= 1e-6 )
                        return true;
                }
            }

            return false;
        } );

        if( area( points ) > 1e-6 && alone )
        {
            // inside an area that was cut anyway, the hole is there already
            const bool cutAlready = std::any_of( outers.begin(), outers.end(), [&]( size_t i ) {
                bool touched = loopHit[i];

                for( size_t c : cutouts )
                    touched |= loopHit[c] && contains( flat[i], flat[c][0] );

                return touched && contains( flat[i], points[0] );
            } );

            if( !cutAlready )
                holes.push_back( reversed( withArcs( points, circles ) ) );
        }
    }

    for( size_t d = 0; d < aDrills.size(); ++d )
    {
        if( !drillHit[d] )
            holes.push_back( aDrills[d].Outline() );
    }

    // every hole goes to the smallest area around it; a hole in a cutout or beside the board is none
    std::vector<Path> outerFlat;

    for( const Region& r : out )
        outerFlat.push_back( flatten( r.outer ) );

    std::vector<Path> cutoutFlat;

    for( size_t c : cutouts )
        cutoutFlat.push_back( flat[c] );

    for( Loop& h : holes )
    {
        const Path p = flatten( h );
        size_t     best = out.size();

        for( size_t i = 0; i < out.size(); ++i )
        {
            if( contains( outerFlat[i], p[0] )
                && ( best == out.size() || area( outerFlat[i] ) < area( outerFlat[best] ) ) )
                best = i;
        }

        if( best == out.size() )
            continue;

        const bool gone = std::any_of( cutoutFlat.begin(), cutoutFlat.end(), [&]( const Path& c ) {
            return -area( p ) < area( c ) - 1e-6 && contains( c, p[0] ) && area( c ) < area( outerFlat[best] );
        } );

        if( !gone )
            out[best].holes.push_back( std::move( h ) );
    }

    return out;
}


// ---- The file --------------------------------------------------------------------------------

/// A decimal number as STEP wants it: with a point, without an exponent.
std::string num( double v, int aDigits = 6 )
{
    int64_t scale = 1;

    for( int i = 0; i < aDigits; ++i )
        scale *= 10;

    int64_t     n = std::llround( v * (double) scale );
    std::string out = n < 0 ? "-" : "";
    n = std::llabs( n );
    out += std::to_string( n / scale ) + ".";
    std::string rest = std::to_string( n % scale );
    rest.insert( 0, (size_t) aDigits - rest.size(), '0' );

    while( !rest.empty() && rest.back() == '0' )
        rest.pop_back();

    return out + rest;
}


/// A string literal; other than ASCII is written as UTF-16 (\X2\...\X0\).
std::string quoted( const std::string& s )
{
    std::string out = "'";
    bool        wide = false;

    auto unitOf = [&]( unsigned c )
    {
        char hex[8];
        std::snprintf( hex, sizeof( hex ), "%04X", c );
        out += wide ? "" : "\\X2\\";
        out += hex;
        wide = true;
    };

    for( size_t i = 0; i < s.size(); )
    {
        const unsigned char c = (unsigned char) s[i];
        const int           more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
        unsigned            code = more == 3 ? c & 7 : more == 2 ? c & 15 : more == 1 ? c & 31 : c;
        ++i;

        for( int k = 0; k < more && i < s.size(); ++k )
            code = code << 6 | ( (unsigned char) s[i++] & 63 );

        if( code >= 32 && code < 127 )
        {
            if( wide )
                out += "\\X0\\";

            wide = false;
            out += (char) code;

            if( code == '\'' || code == '\\' )
                out += (char) code;
        }
        else if( code >= 0x10000 )
        {
            unitOf( 0xD800 + ( ( code - 0x10000 ) >> 10 ) );
            unitOf( 0xDC00 + ( ( code - 0x10000 ) & 0x3FF ) );
        }
        else
        {
            unitOf( code >= 32 && code != 127 ? code : ' ' );
        }
    }

    return out + ( wide ? "\\X0\\'" : "'" );
}


using Id = int;

std::string ref( Id i )
{
    return "#" + std::to_string( i );
}


std::string list( const std::vector<Id>& aIds )
{
    std::string out = "(";

    for( size_t i = 0; i < aIds.size(); ++i )
        out += ( i ? "," : "" ) + ref( aIds[i] );

    return out + ")";
}


using Color = std::array<float, 3>;

/// A shell with its colour, ready for a product.
struct Item
{
    Id                                shell = 0;
    bool                              closed = true;
    Color                             color { 0.5f, 0.5f, 0.5f };
    std::vector<std::pair<Id, Color>> faces; ///< those of another colour
};

struct Product
{
    Id definition = 0; ///< PRODUCT_DEFINITION
    Id shape = 0;      ///< its SHAPE_REPRESENTATION
    Id axis = 0;       ///< the placement at its origin
};

class Writer
{
public:
    Writer()
    {
        m_application = add( "APPLICATION_CONTEXT('automotive design')" );
        add( "APPLICATION_PROTOCOL_DEFINITION('international standard','automotive_design',2000," + ref( m_application )
             + ")" );
        m_productContext = add( "PRODUCT_CONTEXT(''," + ref( m_application ) + ",'mechanical')" );
        m_definitionContext = add( "PRODUCT_DEFINITION_CONTEXT('part definition'," + ref( m_application ) + ",'design')" );
        m_units[0] = add( "(LENGTH_UNIT()NAMED_UNIT(*)SI_UNIT(.MILLI.,.METRE.))" );
        m_units[1] = add( "(NAMED_UNIT(*)PLANE_ANGLE_UNIT()SI_UNIT($,.RADIAN.))" );
        m_units[2] = add( "(NAMED_UNIT(*)SI_UNIT($,.STERADIAN.)SOLID_ANGLE_UNIT())" );
        m_up = direction( { 0, 0, 1 } );
        m_right = direction( { 1, 0, 0 } );
    }

    std::string File( const StepOptions& aOptions )
    {
        return "ISO-10303-21;\nHEADER;\nFILE_DESCRIPTION(('Printed circuit board'),'2;1');\nFILE_NAME("
               + quoted( aOptions.name + ".step" ) + "," + quoted( aOptions.date )
               + ",(''),(''),'Netloom','Netloom','');\nFILE_SCHEMA(('AUTOMOTIVE_DESIGN { 1 0 10303 214 1 1 1 1 }'));\n"
                 "ENDSEC;\nDATA;\n"
               + m_out + "ENDSEC;\nEND-ISO-10303-21;\n";
    }

    /// The board: every region as a block with vertical walls.
    Item Plate( const Region& r, double z0, double z1, const Color& aColor )
    {
        std::vector<Id> faces, top, bottom;
        std::vector<Loop> loops { r.outer };
        loops.insert( loops.end(), r.holes.begin(), r.holes.end() );

        for( size_t l = 0; l < loops.size(); ++l )
        {
            const Loop&     loop = loops[l];
            const size_t    n = loop.size();
            std::vector<Id> low( n ), high( n ), post( n );
            std::vector<Id> bottomEdges, topEdges;

            for( size_t i = 0; i < n; ++i )
            {
                low[i] = vertex( { loop[i].a.x, loop[i].a.y, z0 } );
                high[i] = vertex( { loop[i].a.x, loop[i].a.y, z1 } );
                post[i] = line( low[i], high[i], { loop[i].a.x, loop[i].a.y, z0 }, { 0, 0, 1 }, z1 - z0 );
            }

            for( size_t i = 0; i < n; ++i )
            {
                const Edge&  e = loop[i];
                const size_t k = ( i + 1 ) % n;
                const Id     lower = flatEdge( e, low[i], low[k], z0 ), upper = flatEdge( e, high[i], high[k], z1 );
                const bool   along = !e.arc || e.ccw; // circles always run counterclockwise in the file

                bottomEdges.push_back( oriented( lower, !along ) );
                topEdges.push_back( oriented( upper, along ) );

                const Id  wall = bound( { oriented( lower, along ), oriented( post[k], true ), oriented( upper, !along ),
                                          oriented( post[i], false ) },
                                        true );
                const Pt& at = e.arc ? e.centre : e.a;

                if( e.arc )
                {
                    const Id axis = placement( { at.x, at.y, z0 }, m_up, m_right );
                    const Id surface = add( "CYLINDRICAL_SURFACE(''," + ref( axis ) + "," + num( e.radius ) + ")" );
                    faces.push_back( face( { wall }, surface, e.ccw ) );
                }
                else
                {
                    const Vec3 d = unit( { e.b.x - e.a.x, e.b.y - e.a.y, 0 } );
                    faces.push_back( face( { wall }, plane( { at.x, at.y, z0 }, { d[1], -d[0], 0 }, d ), true ) );
                }
            }

            std::reverse( bottomEdges.begin(), bottomEdges.end() );
            top.push_back( bound( topEdges, l == 0 ) );
            bottom.push_back( bound( bottomEdges, l == 0 ) );
        }

        faces.push_back( face( top, plane( { 0, 0, z1 }, { 0, 0, 1 }, { 1, 0, 0 } ), true ) );
        faces.push_back( face( bottom, plane( { 0, 0, z0 }, { 0, 0, -1 }, { 1, 0, 0 } ), true ) );
        return { add( "CLOSED_SHELL(''," + list( faces ) + ")" ), true, aColor, {} };
    }

    /// Flat faces that share corners and edges. aFaces: loops of corner numbers, the outer one first
    /// and counterclockwise seen from outside.
    struct FlatFace
    {
        std::vector<std::vector<int>> loops;
        Vec3                          normal { 0, 0, 1 };
        int                           color = 0;
    };

    /// The shell gets the colour of most of its faces.
    Item Shell( const std::vector<Vec3>& aPoints, const std::vector<FlatFace>& aFaces, bool aClosed,
                const std::vector<Color>& aColors )
    {
        std::vector<int> votes( aColors.size(), 0 );

        for( const FlatFace& f : aFaces )
            ++votes[(size_t) f.color];

        const int main = int( std::max_element( votes.begin(), votes.end() ) - votes.begin() );
        Item      out;
        std::unordered_map<int, Id>      vertices;
        std::unordered_map<uint64_t, Id> edges;
        std::vector<Id>                  faces;

        auto corner = [&]( int i )
        {
            auto [it, added] = vertices.try_emplace( i, 0 );

            if( added )
                it->second = vertex( aPoints[(size_t) i] );

            return it->second;
        };

        for( const FlatFace& f : aFaces )
        {
            std::vector<Id> bounds;

            for( const std::vector<int>& loop : f.loops )
            {
                std::vector<Id> around;

                for( size_t i = 0; i < loop.size(); ++i )
                {
                    const int a = loop[i], b = loop[( i + 1 ) % loop.size()];
                    const int lo = std::min( a, b ), hi = std::max( a, b );
                    auto [it, added] = edges.try_emplace( (uint64_t) lo << 32 | (uint32_t) hi, 0 );

                    if( added )
                    {
                        const Vec3 d = aPoints[(size_t) hi] - aPoints[(size_t) lo];
                        const Id   va = corner( lo ), vb = corner( hi );
                        it->second = line( va, vb, aPoints[(size_t) lo], unit( d ), length( d ) );
                    }

                    around.push_back( oriented( it->second, a == lo ) );
                }

                bounds.push_back( bound( around, bounds.empty() ) );
            }

            const std::vector<int>& outer = f.loops[0];
            Vec3 along = unit( aPoints[(size_t) outer[1]] - aPoints[(size_t) outer[0]] );
            faces.push_back( face( bounds, plane( aPoints[(size_t) outer[0]], f.normal, along ), true ) );

            if( f.color != main )
                out.faces.push_back( { faces.back(), aColors[(size_t) f.color] } );
        }

        out.shell = add( ( aClosed ? "CLOSED_SHELL(''," : "OPEN_SHELL(''," ) + list( faces ) + ")" );
        out.closed = aClosed;
        out.color = aColors[(size_t) main];
        return out;
    }

    /// aTolerance: how exact the geometry is, for programs that heal what they read.
    Product Part( const std::string& aName, const std::vector<Item>& aItems, double aTolerance )
    {
        Product         p;
        const Id        context = geometry( aTolerance );
        const Id        shapeOf = definition( aName, p.definition );
        std::vector<Id> solids, surfaces, styled;

        p.axis = placement( { 0, 0, 0 }, m_up, m_right );
        p.shape = add( "SHAPE_REPRESENTATION(''," + list( { p.axis } ) + "," + ref( context ) + ")" );
        add( "SHAPE_DEFINITION_REPRESENTATION(" + ref( shapeOf ) + "," + ref( p.shape ) + ")" );

        for( const Item& i : aItems )
        {
            const Id body = i.closed ? add( "MANIFOLD_SOLID_BREP(''," + ref( i.shell ) + ")" )
                                     : add( "SHELL_BASED_SURFACE_MODEL('',(" + ref( i.shell ) + "))" );
            ( i.closed ? solids : surfaces ).push_back( body );
            auto paint = [&]( Id aWhat, const Color& aColor )
            {
                const Id s = style( aColor );
                styled.push_back( add( "STYLED_ITEM('color',(" + ref( s ) + ")," + ref( aWhat ) + ")" ) );
            };

            paint( body, i.color );

            for( const auto& [face, color] : i.faces )
                paint( face, color );
        }

        for( const auto& [kind, bodies] : { std::pair { "ADVANCED_BREP_SHAPE_REPRESENTATION", &solids },
                                            std::pair { "MANIFOLD_SURFACE_SHAPE_REPRESENTATION", &surfaces } } )
        {
            if( bodies->empty() )
                continue;

            bodies->insert( bodies->begin(), p.axis );
            const Id shape = add( std::string( kind ) + "(''," + list( *bodies ) + "," + ref( context ) + ")" );
            add( "SHAPE_REPRESENTATION_RELATIONSHIP('',''," + ref( p.shape ) + "," + ref( shape ) + ")" );
        }

        if( !styled.empty() )
        {
            add( "MECHANICAL_DESIGN_GEOMETRIC_PRESENTATION_REPRESENTATION(''," + list( styled ) + "," + ref( context )
                 + ")" );
        }

        return p;
    }

    struct Placed
    {
        std::string label;
        Product     product;
        Vec3        at { 0, 0, 0 }, up { 0, 0, 1 }, right { 1, 0, 0 };
    };

    void Assembly( const std::string& aName, const std::vector<Placed>& aParts )
    {
        const Id        context = geometry( 1e-3 );
        Id              whole = 0;
        const Id        shapeOf = definition( aName, whole );
        std::vector<Id> axes { placement( { 0, 0, 0 }, m_up, m_right ) };

        for( const Placed& p : aParts )
            axes.push_back( placement( p.at, direction( p.up ), direction( p.right ) ) );

        const Id shape = add( "SHAPE_REPRESENTATION(''," + list( axes ) + "," + ref( context ) + ")" );
        add( "SHAPE_DEFINITION_REPRESENTATION(" + ref( shapeOf ) + "," + ref( shape ) + ")" );

        for( size_t i = 0; i < aParts.size(); ++i )
        {
            const Placed& p = aParts[i];
            const Id      move = add( "ITEM_DEFINED_TRANSFORMATION('',''," + ref( p.product.axis ) + "," + ref( axes[i + 1] )
                                      + ")" );
            const Id      relation = add( "(REPRESENTATION_RELATIONSHIP('',''," + ref( p.product.shape ) + "," + ref( shape )
                                          + ")REPRESENTATION_RELATIONSHIP_WITH_TRANSFORMATION(" + ref( move )
                                          + ")SHAPE_REPRESENTATION_RELATIONSHIP())" );
            const Id      use = add( "NEXT_ASSEMBLY_USAGE_OCCURRENCE('" + std::to_string( i + 1 ) + "'," + quoted( p.label )
                                     + ",''," + ref( whole ) + "," + ref( p.product.definition ) + ",$)" );
            const Id      placed = add( "PRODUCT_DEFINITION_SHAPE('',''," + ref( use ) + ")" );
            add( "CONTEXT_DEPENDENT_SHAPE_REPRESENTATION(" + ref( relation ) + "," + ref( placed ) + ")" );
        }
    }

    size_t Size() const { return m_out.size(); }

private:
    Id add( const std::string& aBody )
    {
        m_out += ref( ++m_last ) + "=" + aBody + ";\n";
        return m_last;
    }

    static std::string triple( const Vec3& v, int aDigits )
    {
        return "(''," "(" + num( v[0], aDigits ) + "," + num( v[1], aDigits ) + "," + num( v[2], aDigits ) + "))";
    }

    /// Points and directions repeat a lot: corners are also where lines and planes start.
    Id once( const std::string& aBody )
    {
        auto [it, added] = m_known.try_emplace( aBody, 0 );

        if( added )
            it->second = add( aBody );

        return it->second;
    }

    Id point( const Vec3& v ) { return once( "CARTESIAN_POINT" + triple( v, 6 ) ); }
    Id direction( const Vec3& v ) { return once( "DIRECTION" + triple( v, 9 ) ); }

    Id vertex( const Vec3& v ) { return add( "VERTEX_POINT(''," + ref( point( v ) ) + ")" ); }

    Id placement( const Vec3& aAt, Id aUp, Id aRight )
    {
        const Id at = point( aAt );
        return add( "AXIS2_PLACEMENT_3D(''," + ref( at ) + "," + ref( aUp ) + "," + ref( aRight ) + ")" );
    }

    Id line( Id aFrom, Id aTo, const Vec3& aAt, const Vec3& aDirection, double aLength )
    {
        const Id d = direction( aDirection );
        const Id v = add( "VECTOR(''," + ref( d ) + "," + num( std::max( aLength, 1e-6 ) ) + ")" );
        const Id at = point( aAt );
        const Id l = add( "LINE(''," + ref( at ) + "," + ref( v ) + ")" );
        return add( "EDGE_CURVE(''," + ref( aFrom ) + "," + ref( aTo ) + "," + ref( l ) + ",.T.)" );
    }

    /// An edge of the board's top or bottom; arcs run counterclockwise, from b to a when e does not.
    Id flatEdge( const Edge& e, Id aFrom, Id aTo, double z )
    {
        if( !e.arc )
        {
            const Vec3 d { e.b.x - e.a.x, e.b.y - e.a.y, 0 };
            return line( aFrom, aTo, { e.a.x, e.a.y, z }, unit( d ), length( d ) );
        }

        if( !e.ccw )
            std::swap( aFrom, aTo );

        const Id axis = placement( { e.centre.x, e.centre.y, z }, m_up, m_right );
        const Id c = add( "CIRCLE(''," + ref( axis ) + "," + num( e.radius ) + ")" );
        return add( "EDGE_CURVE(''," + ref( aFrom ) + "," + ref( aTo ) + "," + ref( c ) + ",.T.)" );
    }

    Id oriented( Id aEdge, bool aForward )
    {
        return add( "ORIENTED_EDGE('',*,*," + ref( aEdge ) + ( aForward ? ",.T.)" : ",.F.)" ) );
    }

    Id bound( const std::vector<Id>& aEdges, bool aOuter )
    {
        const Id loop = add( "EDGE_LOOP(''," + list( aEdges ) + ")" );
        return add( ( aOuter ? "FACE_OUTER_BOUND(''," : "FACE_BOUND(''," ) + ref( loop ) + ",.T.)" );
    }

    Id plane( const Vec3& aAt, const Vec3& aNormal, const Vec3& aAlong )
    {
        // the reference direction must not be parallel to the normal; it is made square by readers
        Vec3 along = aAlong;

        if( std::fabs( dot( aNormal, along ) ) > 0.9 )
            along = std::fabs( aNormal[0] ) < 0.9 ? Vec3 { 1, 0, 0 } : Vec3 { 0, 1, 0 };

        const double k = dot( aNormal, along );
        along = unit( { along[0] - k * aNormal[0], along[1] - k * aNormal[1], along[2] - k * aNormal[2] } );
        const Id n = direction( aNormal ), a = direction( along );
        return add( "PLANE(''," + ref( placement( aAt, n, a ) ) + ")" );
    }

    Id face( const std::vector<Id>& aBounds, Id aSurface, bool aSame )
    {
        return add( "ADVANCED_FACE(''," + list( aBounds ) + "," + ref( aSurface ) + ( aSame ? ",.T.)" : ",.F.)" ) );
    }

    Id geometry( double aTolerance )
    {
        const Id error = add( "UNCERTAINTY_MEASURE_WITH_UNIT(LENGTH_MEASURE(" + num( aTolerance ) + ")," + ref( m_units[0] )
                              + ",'distance_accuracy_value','')" );
        return add( "(GEOMETRIC_REPRESENTATION_CONTEXT(3)GLOBAL_UNCERTAINTY_ASSIGNED_CONTEXT((" + ref( error )
                    + "))GLOBAL_UNIT_ASSIGNED_CONTEXT((" + ref( m_units[0] ) + "," + ref( m_units[1] ) + ","
                    + ref( m_units[2] ) + "))REPRESENTATION_CONTEXT('',''))" );
    }

    /// Returns the PRODUCT_DEFINITION_SHAPE.
    Id definition( const std::string& aName, Id& aDefinition )
    {
        const std::string name = quoted( aName );
        const Id          product = add( "PRODUCT(" + name + "," + name + ",'',(" + ref( m_productContext ) + "))" );
        add( "PRODUCT_RELATED_PRODUCT_CATEGORY('part',$,(" + ref( product ) + "))" );
        const Id formation = add( "PRODUCT_DEFINITION_FORMATION('',''," + ref( product ) + ")" );
        aDefinition = add( "PRODUCT_DEFINITION('design',''," + ref( formation ) + "," + ref( m_definitionContext ) + ")" );
        return add( "PRODUCT_DEFINITION_SHAPE('',''," + ref( aDefinition ) + ")" );
    }

    Id style( const Color& c )
    {
        auto [it, added] = m_styles.try_emplace( c, 0 );

        if( added )
        {
            Id id = add( "COLOUR_RGB(''," + num( c[0], 4 ) + "," + num( c[1], 4 ) + "," + num( c[2], 4 ) + ")" );
            id = add( "FILL_AREA_STYLE_COLOUR(''," + ref( id ) + ")" );
            id = add( "FILL_AREA_STYLE('',(" + ref( id ) + "))" );
            id = add( "SURFACE_STYLE_FILL_AREA(" + ref( id ) + ")" );
            id = add( "SURFACE_SIDE_STYLE('',(" + ref( id ) + "))" );
            id = add( "SURFACE_STYLE_USAGE(.BOTH.," + ref( id ) + ")" );
            it->second = add( "PRESENTATION_STYLE_ASSIGNMENT((" + ref( id ) + "))" );
        }

        return it->second;
    }

    std::string m_out;
    Id          m_last = 0;
    Id          m_application = 0, m_productContext = 0, m_definitionContext = 0;
    Id          m_units[3] = { 0, 0, 0 };
    Id          m_up = 0, m_right = 0;

    std::unordered_map<std::string, Id> m_known;
    std::map<Color, Id>                 m_styles;
};


// ---- Parts: triangles to flat faces ----------------------------------------------------------

struct Triangles
{
    std::vector<Vec3>               points;
    std::vector<std::array<int, 3>> corners;
    std::vector<int>                color; ///< of each triangle, index into colors
    std::vector<Color>              colors;
};

/// Triangles as shells of flat faces, a shell per connected piece.
class FaceBuilder
{
public:
    explicit FaceBuilder( const Triangles& aTriangles ) :
            m_points( aTriangles.points ), m_tris( aTriangles.corners ), m_color( aTriangles.color )
    {
        neighbours();
        grow();
        shells();
    }

    struct Piece
    {
        std::vector<Writer::FlatFace> faces;
        bool                          closed = true;
    };

    std::vector<Piece> pieces;

private:
    static uint64_t key( int a, int b ) { return (uint64_t) std::min( a, b ) << 32 | (uint32_t) std::max( a, b ); }

    Vec3 normalOf( size_t t ) const // twice the area long
    {
        const Vec3& a = m_points[(size_t) m_tris[t][0]];
        return cross( m_points[(size_t) m_tris[t][1]] - a, m_points[(size_t) m_tris[t][2]] - a );
    }

    void neighbours()
    {
        m_beside.assign( m_tris.size(), { -1, -1, -1 } );
        std::unordered_map<uint64_t, std::vector<std::pair<int, int>>> sides;
        sides.reserve( m_tris.size() * 2 );

        for( size_t t = 0; t < m_tris.size(); ++t )
        {
            for( int k = 0; k < 3; ++k )
                sides[key( m_tris[t][(size_t) k], m_tris[t][( (size_t) k + 1 ) % 3] )].push_back( { (int) t, k } );
        }

        for( const auto& [edge, users] : sides )
        {
            if( users.size() != 2 )
                continue;

            const auto [t0, k0] = users[0];
            const auto [t1, k1] = users[1];

            // neighbours run along their common side in opposite directions
            if( m_tris[(size_t) t0][(size_t) k0] == m_tris[(size_t) t1][(size_t) k1] )
                continue;

            m_beside[(size_t) t0][(size_t) k0] = t1;
            m_beside[(size_t) t1][(size_t) k1] = t0;
        }
    }

    void grow()
    {
        std::vector<size_t> order( m_tris.size() );
        std::vector<double> size( m_tris.size() );

        for( size_t t = 0; t < order.size(); ++t )
        {
            order[t] = t;
            size[t] = length( normalOf( t ) );
        }

        std::stable_sort( order.begin(), order.end(), [&]( size_t a, size_t b ) { return size[a] > size[b]; } );
        std::vector<int> region( m_tris.size(), -1 );
        int              count = 0;

        for( size_t seed : order )
        {
            if( region[seed] >= 0 )
                continue;

            const Vec3          n = unit( normalOf( seed ) ), at = m_points[(size_t) m_tris[seed][0]];
            std::vector<size_t> members { seed };
            region[seed] = count;

            for( size_t i = 0; i < members.size(); ++i )
            {
                for( int next : m_beside[members[i]] )
                {
                    if( next < 0 || region[(size_t) next] >= 0 || m_color[(size_t) next] != m_color[seed]
                        || dot( unit( normalOf( (size_t) next ) ), n ) < 0.9 )
                        continue;

                    bool flat = true;

                    for( int c : m_tris[(size_t) next] )
                        flat &= std::fabs( dot( n, m_points[(size_t) c] - at ) ) <= FLAT;

                    if( flat )
                    {
                        region[(size_t) next] = count;
                        members.push_back( (size_t) next );
                    }
                }
            }

            if( !merge( members, region, count ) )
            {
                for( size_t t : members )
                {
                    const std::array<int, 3>& c = m_tris[t];
                    m_faces.push_back( { { { c[0], c[1], c[2] } }, unit( normalOf( t ) ), m_color[t] } );
                }
            }

            ++count;
        }
    }

    /// Whether the borders stay clear of each other in the plane of the face, holes inside the outer
    /// one: tiny triangles that are only nearly flat can fold.
    bool simple( const Writer::FlatFace& f ) const
    {
        const Vec3        side = unit( cross( f.normal, std::fabs( f.normal[0] ) < 0.9 ? Vec3 { 1, 0, 0 } : Vec3 { 0, 1, 0 } ) );
        const Vec3        up = cross( f.normal, side );
        std::vector<Path> flat;

        struct Side
        {
            Pt     a, b;
            size_t loop, index;
        };

        std::vector<Side> sides;

        for( const std::vector<int>& loop : f.loops )
        {
            Path p;

            for( int i : loop )
                p.push_back( Pt( dot( m_points[(size_t) i], side ), dot( m_points[(size_t) i], up ) ) );

            for( size_t i = 0; i < p.size(); ++i )
                sides.push_back( { p[i], p[( i + 1 ) % p.size()], flat.size(), i } );

            flat.push_back( std::move( p ) );
        }

        if( area( flat[0] ) <= 0 )
            return false;

        for( size_t k = 1; k < flat.size(); ++k )
        {
            if( area( flat[k] ) >= 0 || !contains( flat[0], flat[k][0] ) )
                return false;
        }

        std::sort( sides.begin(), sides.end(),
                   []( const Side& x, const Side& y ) { return std::min( x.a.x, x.b.x ) < std::min( y.a.x, y.b.x ); } );

        for( size_t i = 0; i < sides.size(); ++i )
        {
            const Side&  s = sides[i];
            const double end = std::max( s.a.x, s.b.x ) + CLEAR;

            for( size_t k = i + 1; k < sides.size() && std::min( sides[k].a.x, sides[k].b.x ) <= end; ++k )
            {
                const Side&  t = sides[k];
                const size_t n = flat[s.loop].size();

                if( s.loop == t.loop && ( ( s.index + 1 ) % n == t.index || ( t.index + 1 ) % n == s.index ) )
                {
                    // neighbours may only meet in their corner
                    const Side &before = ( s.index + 1 ) % n == t.index ? s : t, &after = &before == &s ? t : s;

                    if( pointToSegment( after.b, before.a, before.b ) < CLEAR || pointToSegment( before.a, after.a, after.b ) < CLEAR )
                        return false;
                }
                else if( segmentToSegment( s.a, s.b, t.a, t.b ) < CLEAR )
                {
                    return false;
                }
            }
        }

        return true;
    }

    /// One face from triangles in a plane; false when their border is not simple.
    bool merge( const std::vector<size_t>& aMembers, const std::vector<int>& aRegion, int aIndex )
    {
        std::unordered_map<int, int> next;
        Vec3                         sum { 0, 0, 0 };

        for( size_t t : aMembers )
        {
            const Vec3 n = normalOf( t );

            for( size_t k = 0; k < 3; ++k )
                sum[k] += n[k];

            for( size_t k = 0; k < 3; ++k )
            {
                const int other = m_beside[t][k];

                if( other >= 0 && aRegion[(size_t) other] == aIndex )
                    continue;

                if( !next.emplace( m_tris[t][k], m_tris[t][( k + 1 ) % 3] ).second )
                    return false; // two borders meet in this corner
            }
        }

        Writer::FlatFace f;
        f.color = m_color[aMembers[0]];
        f.normal = unit( sum );
        int outer = 0;

        while( !next.empty() )
        {
            std::vector<int> loop;
            Vec3             around { 0, 0, 0 };

            for( int at = next.begin()->first;; )
            {
                auto it = next.find( at );

                if( it == next.end() )
                    break;

                loop.push_back( at );
                at = it->second;
                next.erase( it );
            }

            for( size_t i = 1; i + 1 < loop.size(); ++i )
            {
                const Vec3 n = cross( m_points[(size_t) loop[i]] - m_points[(size_t) loop[0]],
                                      m_points[(size_t) loop[i + 1]] - m_points[(size_t) loop[0]] );

                for( size_t k = 0; k < 3; ++k )
                    around[k] += n[k];
            }

            if( loop.size() < 3 )
                return false;

            if( dot( around, f.normal ) > 0 )
            {
                f.loops.insert( f.loops.begin(), loop );
                ++outer;
            }
            else
            {
                f.loops.push_back( loop );
            }
        }

        if( outer != 1 || ( aMembers.size() > 1 && !simple( f ) ) )
            return false;

        m_faces.push_back( std::move( f ) );
        return true;
    }

    void shells()
    {
        std::vector<int> parent( m_faces.size() );

        for( size_t i = 0; i < parent.size(); ++i )
            parent[i] = (int) i;

        auto root = [&]( int i )
        {
            while( parent[(size_t) i] != i )
                i = parent[(size_t) i] = parent[(size_t) parent[(size_t) i]];

            return i;
        };

        // where bodies only touch, more than two faces meet in an edge: those stay apart
        struct Use
        {
            int faces[2] = { -1, -1 }, forward = 0, backward = 0;
        };

        auto forEdges = [&]( const Writer::FlatFace& aFace, auto aDo )
        {
            for( const std::vector<int>& loop : aFace.loops )
            {
                for( size_t i = 0; i < loop.size(); ++i )
                    aDo( loop[i], loop[( i + 1 ) % loop.size()] );
            }
        };

        std::unordered_map<uint64_t, Use> uses;

        for( size_t f = 0; f < m_faces.size(); ++f )
        {
            forEdges( m_faces[f], [&]( int a, int b ) {
                Use& u = uses[key( a, b )];
                u.faces[u.faces[0] >= 0] = (int) f;
                ( a < b ? u.forward : u.backward )++;
            } );
        }

        for( const auto& [edge, u] : uses )
        {
            if( u.forward == 1 && u.backward == 1 )
                parent[(size_t) root( u.faces[0] )] = root( u.faces[1] );
        }

        std::unordered_map<int, size_t> index;

        for( size_t f = 0; f < m_faces.size(); ++f )
        {
            auto [it, added] = index.try_emplace( root( (int) f ), pieces.size() );

            if( added )
                pieces.emplace_back();

            pieces[it->second].faces.push_back( std::move( m_faces[f] ) );
        }

        for( Piece& p : pieces )
        {
            std::unordered_map<uint64_t, std::pair<int, int>> balance;

            for( const Writer::FlatFace& f : p.faces )
            {
                forEdges( f, [&]( int a, int b ) {
                    auto& [forward, backward] = balance[key( a, b )];
                    ( a < b ? forward : backward )++;
                } );
            }

            p.closed = std::all_of( balance.begin(), balance.end(),
                                    []( const auto& e ) { return e.second.first == 1 && e.second.second == 1; } );
        }

        for( Piece& p : pieces )
        {
            // a closed shell that is inside out would be a hole in the universe
            double volume = 0;

            for( const Writer::FlatFace& f : p.faces )
            {
                for( const std::vector<int>& loop : f.loops )
                {
                    for( size_t i = 1; i + 1 < loop.size(); ++i )
                    {
                        volume += dot( m_points[(size_t) loop[0]],
                                       cross( m_points[(size_t) loop[i]], m_points[(size_t) loop[i + 1]] ) );
                    }
                }
            }

            if( !p.closed || volume >= 0 )
                continue;

            for( Writer::FlatFace& f : p.faces )
            {
                f.normal = { -f.normal[0], -f.normal[1], -f.normal[2] };

                for( std::vector<int>& loop : f.loops )
                    std::reverse( loop.begin(), loop.end() );
            }
        }
    }

    const std::vector<Vec3>&               m_points;
    const std::vector<std::array<int, 3>>& m_tris;
    const std::vector<int>&                m_color;
    std::vector<std::array<int, 3>>        m_beside; ///< the triangle at each side, -1 = none or several
    std::vector<Writer::FlatFace>          m_faces;
};


/// The mesh with a scale, corners that coincide joined.
Triangles weld( const Model3D& aMesh, const Vec3& aScale )
{
    std::map<std::tuple<int64_t, int64_t, int64_t>, int> known;
    std::map<std::array<uint8_t, 3>, int>                colors;
    std::vector<int>                                     number( aMesh.vertices.size() );
    Triangles                                            out;
    const bool mirrored = aScale[0] * aScale[1] * aScale[2] < 0;

    for( size_t i = 0; i < number.size(); ++i )
    {
        const float* p = aMesh.vertices[i].pos;
        const Vec3   v { p[0] * aScale[0], p[1] * aScale[1], p[2] * aScale[2] };
        auto [it, added] = known.try_emplace( { std::llround( v[0] * 1000 ), std::llround( v[1] * 1000 ),
                                                std::llround( v[2] * 1000 ) },
                                              (int) out.points.size() );

        if( added )
            out.points.push_back( v );

        number[i] = it->second;
    }

    for( size_t i = 0; i + 2 < aMesh.indices.size(); i += 3 )
    {
        const int a = number[aMesh.indices[i]];
        int       b = number[aMesh.indices[i + 1]], c = number[aMesh.indices[i + 2]];

        if( a == b || b == c || a == c )
            continue;

        if( mirrored )
            std::swap( b, c );

        const uint8_t* rgb = aMesh.vertices[aMesh.indices[i]].color;
        auto [it, added] = colors.try_emplace( { rgb[0], rgb[1], rgb[2] }, (int) out.colors.size() );

        if( added )
            out.colors.push_back( { rgb[0] / 255.0f, rgb[1] / 255.0f, rgb[2] / 255.0f } );

        out.corners.push_back( { a, b, c } );
        out.color.push_back( it->second );
    }

    return out;
}


/// Closes seams where a corner of one triangle lies on the side of its neighbour: that side is split
/// there. (Triangles that became lines on the grid of the models are gone and leave such seams.)
void closeSeams( Triangles& aMesh )
{
    constexpr double NEAR = 1e-4;

    auto key = []( int a, int b ) { return (uint64_t) std::min( a, b ) << 32 | (uint32_t) std::max( a, b ); };

    std::unordered_map<uint64_t, int> balance; // forward minus backward
    balance.reserve( aMesh.corners.size() * 2 );

    for( const std::array<int, 3>& t : aMesh.corners )
    {
        for( size_t k = 0; k < 3; ++k )
        {
            const int a = t[k], b = t[( k + 1 ) % 3];
            balance[key( a, b )] += a < b ? 1 : -1;
        }
    }

    std::vector<int> ends; // corners at an open side, from left to right

    for( const auto& [edge, sum] : balance )
    {
        if( sum != 0 )
        {
            ends.push_back( int( edge >> 32 ) );
            ends.push_back( int( edge & 0xFFFFFFFF ) );
        }
    }

    const std::vector<Vec3>& p = aMesh.points;
    std::sort( ends.begin(), ends.end(), [&]( int a, int b ) { return std::tie( p[(size_t) a], a ) < std::tie( p[(size_t) b], b ); } );
    ends.erase( std::unique( ends.begin(), ends.end() ), ends.end() );

    auto between = [&]( int a, int b ) // a corner on the side, -1 = none
    {
        const Vec3 &from = p[(size_t) a], &to = p[(size_t) b], d = to - from;
        const double l = length( d ), left = std::min( from[0], to[0] ) - NEAR, right = std::max( from[0], to[0] ) + NEAR;
        auto         it = std::lower_bound( ends.begin(), ends.end(), left, [&]( int i, double x ) { return p[(size_t) i][0] < x; } );

        for( ; it != ends.end() && p[(size_t) *it][0] <= right; ++it )
        {
            const Vec3   v = p[(size_t) *it] - from;
            const double along = dot( v, d ) / l;

            if( *it != a && *it != b && along > NEAR && along < l - NEAR && length( cross( v, d ) ) / l < NEAR )
                return *it;
        }

        return -1;
    };

    struct Work
    {
        std::array<int, 3>  t;
        std::array<bool, 3> open;
    };

    std::vector<std::array<int, 3>> corners;
    std::vector<int>                color;
    std::vector<Work>               work;

    for( size_t i = 0; i < aMesh.corners.size(); ++i )
    {
        const std::array<int, 3>& t = aMesh.corners[i];
        work.push_back( { t, { balance[key( t[0], t[1] )] != 0, balance[key( t[1], t[2] )] != 0, balance[key( t[2], t[0] )] != 0 } } );

        while( !work.empty() )
        {
            Work w = work.back();
            work.pop_back();
            bool split = false;

            for( size_t k = 0; k < 3 && !split; ++k )
            {
                const int a = w.t[k], b = w.t[( k + 1 ) % 3], c = w.t[( k + 2 ) % 3];
                const int m = w.open[k] ? between( a, b ) : -1;

                if( m < 0 || m == c )
                    continue;

                work.push_back( { { a, m, c }, { true, false, w.open[( k + 2 ) % 3] } } );
                work.push_back( { { m, b, c }, { true, w.open[( k + 1 ) % 3], false } } );
                split = true;
            }

            if( !split )
            {
                corners.push_back( w.t );
                color.push_back( aMesh.color[i] );
            }
        }
    }

    aMesh.corners = std::move( corners );
    aMesh.color = std::move( color );
}


/// The box of a mesh in its most common colour.
Item boxOf( Writer& aWriter, const Model3D& aMesh, const Vec3& aScale )
{
    std::map<std::array<uint8_t, 3>, int> votes;
    Color                                 color { 0.5f, 0.5f, 0.5f };
    int                                   most = 0;

    for( const Vertex3& v : aMesh.vertices )
    {
        const int n = ++votes[{ v.color[0], v.color[1], v.color[2] }];

        if( n > most )
        {
            most = n;
            color = { v.color[0] / 255.0f, v.color[1] / 255.0f, v.color[2] / 255.0f };
        }
    }

    double lo[3], hi[3];

    for( size_t k = 0; k < 3; ++k )
    {
        lo[k] = std::min( aMesh.min[k] * aScale[k], aMesh.max[k] * aScale[k] );
        hi[k] = std::max( { aMesh.min[k] * aScale[k], aMesh.max[k] * aScale[k], lo[k] + 0.01 } );
    }

    Region r;
    r.outer = loopOf( { { lo[0], lo[1] }, { hi[0], lo[1] }, { hi[0], hi[1] }, { lo[0], hi[1] } } );
    return aWriter.Plate( r, lo[2], hi[2], color );
}

} // namespace


std::string BoardStep( const Board& b, const Scene3D* aScene, const StepOptions& aOptions, std::vector<std::string>& aNotes )
{
    // the bare board
    int               open = 0;
    std::vector<Loop> loops = edgeLoops( b, open );

    if( loops.empty() || open )
        aNotes.push_back( Tr( "The board outline is not closed; the board in the file may be wrong." ) );

    if( loops.empty() )
    {
        BBox box;

        for( const Shape& s : b.shapes )
        {
            if( s.layer >= 0 && !s.decoration && b.layers[(size_t) s.layer].kind == LayerKind::EDGE )
            {
                for( const Pt& p : OutlinePiece( s ) )
                    box.add( Pt( p.x, -p.y ) );
            }
        }

        if( !box.valid() || box.maxX - box.minX < 0.01 || box.maxY - box.minY < 0.01 )
        {
            for( const Pad& p : b.pads )
                box.add( Pt( p.pos.x, -p.pos.y ), 3 );
        }

        if( !box.valid() )
            throw std::runtime_error( Tr( "Nothing to draw" ) );

        loops.push_back( loopOf( { { box.minX, box.minY }, { box.maxX, box.minY }, { box.maxX, box.maxY },
                                   { box.minX, box.maxY } } ) );
    }

    BBox whole;

    for( const Loop& l : loops )
    {
        for( const Pt& p : flatten( l ) )
            whole.add( p );
    }

    Pt origin;

    if( aOptions.origin == StepOptions::Origin::CENTRE )
        origin = Pt( ( whole.minX + whole.maxX ) / 2, ( whole.minY + whole.maxY ) / 2 );
    else if( aOptions.origin == StepOptions::Origin::DRILL )
        origin = Pt( b.auxOrigin.x, -b.auxOrigin.y );

    const double thickness = b.thickness > 0.05 && b.thickness < 50 ? b.thickness : 1.6;
    std::vector<Region> areas = regions( std::move( loops ), drills( b, aOptions.viaHoles ) );

    if( areas.empty() )
        throw std::runtime_error( Tr( "Nothing to draw" ) );

    auto shift = [&]( Loop& l )
    {
        for( Edge& e : l )
        {
            e.a = e.a - origin;
            e.b = e.b - origin;
            e.centre = e.centre - origin;
        }
    };

    Writer            file;
    std::vector<Item> plates;
    const Color       green = aScene ? aScene->maskColor : Color { 0.09f, 0.36f, 0.2f };

    for( Region& r : areas )
    {
        shift( r.outer );

        for( Loop& h : r.holes )
            shift( h );

        plates.push_back( file.Plate( r, 0, thickness, green ) );
    }

    std::vector<Writer::Placed> placed;
    placed.push_back( { aOptions.name + " PCB", file.Part( aOptions.name + " PCB", plates, 1e-3 ), {}, { 0, 0, 1 }, { 1, 0, 0 } } );

    // the parts
    std::map<std::tuple<int, int64_t, int64_t, int64_t>, Product> products;
    int                                                           coarse = 0, guessed = 0;

    for( size_t i = 0; aScene && aOptions.parts != StepOptions::Parts::NONE && i < aScene->instances.size(); ++i )
    {
        const Instance3D& part = aScene->instances[i];

        if( part.footprint < 0 || part.mesh < 0 || part.clearPart || aScene->meshes[(size_t) part.mesh].indices.empty() )
            continue;

        // a turn and a scale: the file can only place things, the scale goes into the shape
        const float* m = part.matrix.data();
        Vec3         axis[3], scale;

        for( size_t k = 0; k < 3; ++k )
        {
            axis[k] = { m[k], m[4 + k], m[8 + k] };
            scale[k] = length( axis[k] );
            axis[k] = unit( axis[k] );
        }

        if( scale[0] < 1e-6 || scale[1] < 1e-6 || scale[2] < 1e-6 )
            continue;

        if( dot( cross( axis[0], axis[1] ), axis[2] ) < 0 )
        {
            scale[2] = -scale[2];
            axis[2] = { -axis[2][0], -axis[2][1], -axis[2][2] };
        }

        for( double& s : scale )
            s = std::fabs( std::fabs( s ) - 1 ) < 1e-4 ? ( s < 0 ? -1.0 : 1.0 ) : s;

        const Footprint& fp = b.footprints[(size_t) part.footprint];
        auto [it, added] = products.try_emplace( { part.mesh, std::llround( scale[0] * 1e4 ), std::llround( scale[1] * 1e4 ),
                                                   std::llround( scale[2] * 1e4 ) } );
        guessed += part.box;

        if( added )
        {
            std::vector<Item>               items;
            std::vector<FaceBuilder::Piece> pieces;
            Triangles                       triangles;
            size_t                          faces = 0;
            const std::string               name = fp.libId.substr( fp.libId.find( ':' ) + 1 );
            const Model3D                   mesh = WholeMesh( *aScene, part.mesh );

            if( aOptions.parts == StepOptions::Parts::MODELS )
            {
                triangles = weld( mesh, scale );
                closeSeams( triangles );
                pieces = std::move( FaceBuilder( triangles ).pieces );
            }

            for( const FaceBuilder::Piece& p : pieces )
                faces += p.faces.size();

            if( faces == 0 || faces > MAX_FACES )
            {
                coarse += faces > MAX_FACES;
                items.push_back( boxOf( file, mesh, scale ) );
            }
            else
            {
                for( const FaceBuilder::Piece& p : pieces )
                    items.push_back( file.Shell( triangles.points, p.faces, p.closed, triangles.colors ) );
            }

            it->second = file.Part( name.empty() ? "part" : name, items, 0.005 );
        }

        placed.push_back( { fp.reference.empty() ? "part" : fp.reference, it->second,
                            { m[3] - origin.x, m[7] - origin.y, m[11] }, axis[2], axis[0] } );
    }

    if( coarse )
        aNotes.push_back( TrF( "Very detailed models written as boxes: {0}", { std::to_string( coarse ) } ) );

    if( guessed )
        aNotes.push_back( TrF( "Parts without a 3D model, written as simple bodies of a guessed height: {0}", { std::to_string( guessed ) } ) );

    file.Assembly( aOptions.name, placed );
    return file.File( aOptions );
}

} // namespace kp
