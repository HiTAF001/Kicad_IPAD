/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */

#include "copper_poly.h"

#include "clipper2/clipper.h"

#include <algorithm>
#include <unordered_map>

namespace kp
{

namespace
{

constexpr double PI = 3.14159265358979323846;

/// Pieces of an arc of aDegrees so that none is further than aError from it.
int arcPieces( double aRadius, double aError, double aDegrees )
{
    aRadius = std::max( aRadius, 1.0 );
    aError = std::max( aError, 1.0 );
    double ratio = std::min( aError / aRadius, 1.0 );
    double step = std::min( 45.0, 2.0 * std::acos( 1.0 - ratio ) * 180.0 / PI );
    return std::max( 2, (int) std::lround( std::fabs( aDegrees ) / step ) );
}

NmPoint rounded( double aX, double aY )
{
    return NmPoint( (int64_t) std::llround( aX ), (int64_t) std::llround( aY ) );
}

NmPaths boolean( Clipper2Lib::ClipType aType, const NmPaths& aSubject, const NmPaths& aClip, bool aCollinear = false )
{
    Clipper2Lib::Clipper64 c;
    c.PreserveCollinear( aCollinear );
    c.AddSubject( aSubject );

    if( !aClip.empty() )
        c.AddClip( aClip );

    NmPaths out;
    c.Execute( aType, Clipper2Lib::FillRule::NonZero, out );
    return out;
}

/// A circle's polygon whose sides touch the circle, with level and upright sides.
NmPath circle( double aX, double aY, double aRadius, double aError )
{
    int    n = CircleCorners( aRadius, aError );
    double step = 2.0 * PI / n;
    double r = aRadius / std::cos( step / 2 );
    NmPath out;
    out.reserve( (size_t) n );

    for( int i = 0; i < n; ++i )
        out.push_back( rounded( aX + r * std::cos( step * ( i + 0.5 ) ), aY + r * std::sin( step * ( i + 0.5 ) ) ) );

    return out;
}

bool isConvex( const Path& aPath )
{
    int    sign = 0;
    size_t n = aPath.size();
    double turn = 0; // an outline that goes round more than once (a star) turns one way too

    for( size_t i = 0; i < n; ++i )
    {
        const Pt& a = aPath[i];
        const Pt& b = aPath[( i + 1 ) % n];
        const Pt& c = aPath[( i + 2 ) % n];
        double    crossed = ( b.x - a.x ) * ( c.y - b.y ) - ( b.y - a.y ) * ( c.x - b.x );
        turn += std::atan2( crossed, ( b.x - a.x ) * ( c.x - b.x ) + ( b.y - a.y ) * ( c.y - b.y ) );

        if( std::fabs( crossed ) < 1e-12 )
            continue;

        int s = crossed > 0 ? 1 : -1;

        if( sign && s != sign )
            return false;

        sign = s;
    }

    return sign != 0 && std::fabs( std::fabs( turn ) - 2 * PI ) < 0.1;
}

/// A convex outline (nm, positive area) grown by aRadius: straight sides move out by exactly
/// that much, corners become arcs whose polygon stays outside them.
NmPath growConvex( const std::vector<Pt>& aPoints, double aRadius, double aError )
{
    std::vector<Pt> p; // without repeated points

    for( size_t i = 0; i < aPoints.size(); ++i )
    {
        const Pt& a = aPoints[( i + aPoints.size() - 1 ) % aPoints.size()];
        const Pt& b = aPoints[i];

        if( std::hypot( b.x - a.x, b.y - a.y ) > 0.5 )
            p.push_back( b );
    }

    NmPath out;
    size_t n = p.size();

    if( aRadius <= 0 )
    {
        for( const Pt& q : p )
            out.push_back( rounded( q.x, q.y ) );

        return out;
    }

    double step = 2.0 * PI / CircleCorners( aRadius, aError );

    for( size_t i = 0; i < n; ++i )
    {
        const Pt& a = p[( i + n - 1 ) % n];
        const Pt& b = p[i];
        const Pt& c = p[( i + 1 ) % n];
        double    in = std::atan2( b.y - a.y, b.x - a.x ) - PI / 2; // outward normal of the side before
        double    turn = std::atan2( c.y - b.y, c.x - b.x ) - PI / 2 - in;
        turn -= 2 * PI * std::floor( turn / ( 2 * PI ) );

        if( turn > 2 * PI - 1e-9 || turn < 1e-9 )
        {
            out.push_back( rounded( b.x + aRadius * std::cos( in ), b.y + aRadius * std::sin( in ) ) );
            continue;
        }

        int    m = std::max( 1, (int) std::ceil( turn / step - 1e-6 ) );
        double r = aRadius / std::cos( turn / m / 2 );

        for( int k = 0; k < m; ++k )
        {
            double t = in + turn * ( k + 0.5 ) / m;
            out.push_back( rounded( b.x + r * std::cos( t ), b.y + r * std::sin( t ) ) );
        }
    }

    return out;
}

uint64_t cellKey( int64_t aX, int64_t aY )
{
    return ( (uint64_t) ( aX & 0xFFFFFFFF ) << 32 ) | (uint64_t) ( aY & 0xFFFFFFFF );
}

int64_t floorDiv( int64_t aA, int64_t aB )
{
    int64_t q = aA / aB;
    return ( aA % aB != 0 && ( aA < 0 ) != ( aB < 0 ) ) ? q - 1 : q;
}

double cross( const NmPoint& aO, const NmPoint& aA, const NmPoint& aB )
{
    return (double) ( aA.x - aO.x ) * (double) ( aB.y - aO.y ) - (double) ( aA.y - aO.y ) * (double) ( aB.x - aO.x );
}

/// Finds the corner pairs of NearCorners.
class CornerSearch
{
public:
    CornerSearch( const NmPaths& aPaths, double aDistance );
    std::vector<std::pair<NmPoint, NmPoint>> Run();

private:
    struct Corner
    {
        NmPoint p;
        int     ring;
        size_t  index;
        double  along; ///< length of the ring up to here
    };

    const std::vector<int>* cell( int64_t aX, int64_t aY ) const
    {
        auto it = m_grid.find( cellKey( aX, aY ) );
        return it == m_grid.end() ? nullptr : &it->second;
    }

    int  neighbour( int aCorner, int aStep ) const;
    bool findPointed( int aCorner ) const;
    bool isPointed( int aCorner );
    int  nearest( int aCorner );

    const NmPaths&                                 m_paths;
    double                                         m_distance;
    int64_t                                        m_cell;
    std::vector<Corner>                            m_all;
    std::vector<double>                            m_length; ///< of each ring
    std::vector<size_t>                            m_start;  ///< first corner of each ring
    std::unordered_map<uint64_t, std::vector<int>> m_grid;
    std::vector<int8_t>                            m_pointed; ///< -1 = not looked at yet
    std::vector<char>                              m_used;
};

CornerSearch::CornerSearch( const NmPaths& aPaths, double aDistance ) :
        m_paths( aPaths ),
        m_distance( aDistance ),
        m_cell( std::max<int64_t>( 1000, (int64_t) aDistance ) )
{
    for( size_t r = 0; r < aPaths.size(); ++r )
    {
        const NmPath& p = aPaths[r];
        double        length = 0;
        m_start.push_back( m_all.size() );

        for( size_t i = 0; i < p.size(); ++i )
        {
            m_grid[cellKey( floorDiv( p[i].x, m_cell ), floorDiv( p[i].y, m_cell ) )].push_back( (int) m_all.size() );
            m_all.push_back( { p[i], (int) r, i, length } );
            const NmPoint& b = p[( i + 1 ) % p.size()];
            length += std::hypot( (double) ( b.x - p[i].x ), (double) ( b.y - p[i].y ) );
        }

        m_length.push_back( length );
    }

    m_pointed.assign( m_all.size(), -1 );
    m_used.assign( m_all.size(), 0 );
}

int CornerSearch::neighbour( int aCorner, int aStep ) const
{
    const Corner& c = m_all[(size_t) aCorner];
    int64_t       n = (int64_t) m_paths[(size_t) c.ring].size();
    return (int) ( (int64_t) m_start[(size_t) c.ring] + ( ( (int64_t) c.index + aStep ) % n + n ) % n );
}

/// Does the corner point out of the copper, with no other corner in the triangle of its sides?
bool CornerSearch::findPointed( int aCorner ) const
{
    const NmPoint& b = m_all[(size_t) aCorner].p;
    const NmPoint& a = m_all[(size_t) neighbour( aCorner, -1 )].p;
    const NmPoint& c = m_all[(size_t) neighbour( aCorner, 1 )].p;

    if( cross( a, b, c ) <= 0 )
        return false;

    auto inTriangle = [&]( const NmPoint& q )
    {
        return q != a && q != b && q != c && cross( a, b, q ) >= 0 && cross( b, c, q ) >= 0 && cross( c, a, q ) >= 0;
    };

    int64_t x0 = floorDiv( std::min( { a.x, b.x, c.x } ), m_cell ), x1 = floorDiv( std::max( { a.x, b.x, c.x } ), m_cell );
    int64_t y0 = floorDiv( std::min( { a.y, b.y, c.y } ), m_cell ), y1 = floorDiv( std::max( { a.y, b.y, c.y } ), m_cell );

    if( ( x1 - x0 + 1 ) * ( y1 - y0 + 1 ) > (int64_t) m_grid.size() )
        return std::none_of( m_all.begin(), m_all.end(), [&]( const Corner& q ) { return inTriangle( q.p ); } );

    for( int64_t x = x0; x <= x1; ++x )
    {
        for( int64_t y = y0; y <= y1; ++y )
        {
            const std::vector<int>* ids = cell( x, y );

            if( ids && std::any_of( ids->begin(), ids->end(), [&]( int i ) { return inTriangle( m_all[(size_t) i].p ); } ) )
                return false;
        }
    }

    return true;
}

bool CornerSearch::isPointed( int aCorner )
{
    int8_t& known = m_pointed[(size_t) aCorner];

    if( known < 0 )
        known = findPointed( aCorner ) ? 1 : 0;

    return known == 1;
}

/// The nearest free pointed corner within the distance, -1 = none.
int CornerSearch::nearest( int aCorner )
{
    const Corner& c = m_all[(size_t) aCorner];
    const int64_t cx = floorDiv( c.p.x, m_cell ), cy = floorDiv( c.p.y, m_cell );
    int           best = -1;
    double        bestD = m_distance * m_distance;

    for( int64_t x = cx - 1; x <= cx + 1; ++x )
    {
        for( int64_t y = cy - 1; y <= cy + 1; ++y )
        {
            const std::vector<int>* ids = cell( x, y );

            if( !ids )
                continue;

            for( int k : *ids )
            {
                const Corner& q = m_all[(size_t) k];
                double        dx = (double) ( q.p.x - c.p.x ), dy = (double) ( q.p.y - c.p.y ), d = dx * dx + dy * dy;

                if( k == aCorner || m_used[(size_t) k] || d >= bestD )
                    continue;

                if( q.ring == c.ring )
                {
                    double way = std::fabs( q.along - c.along );

                    if( std::min( way, m_length[(size_t) c.ring] - way ) < m_distance )
                        continue;
                }

                if( !isPointed( aCorner ) )
                    return -1;

                if( isPointed( k ) )
                {
                    best = k;
                    bestD = d;
                }
            }
        }
    }

    return best;
}

std::vector<std::pair<NmPoint, NmPoint>> CornerSearch::Run()
{
    std::vector<std::pair<NmPoint, NmPoint>> out;

    for( int i = 0; i < (int) m_all.size(); ++i )
    {
        int other = m_used[(size_t) i] ? -1 : nearest( i );

        if( other < 0 )
            continue;

        out.emplace_back( m_all[(size_t) i].p, m_all[(size_t) other].p );

        for( int step = -2; step <= 2; ++step )
        {
            m_used[(size_t) neighbour( i, step )] = 1;
            m_used[(size_t) neighbour( other, step )] = 1;
        }
    }

    return out;
}

} // anonymous namespace


NmPath ToNm( const Path& aPath )
{
    NmPath out;
    out.reserve( aPath.size() );

    for( const Pt& p : aPath )
        out.push_back( ToNm( p ) );

    return out;
}


int CircleCorners( double aRadius, double aError )
{
    return ( arcPieces( aRadius, aError, 360.0 ) + 7 ) / 8 * 8;
}


NmPaths Offset( const NmPaths& aPaths, double aAmount, Corners aCorners, double aError )
{
    if( aPaths.empty() || std::fabs( aAmount ) < 1.0 )
        return aPaths;

    int    n = std::max( 6, arcPieces( std::fabs( aAmount ), aError, 360.0 ) );
    double tolerance = std::fabs( aAmount ) * ( 1.0 - std::cos( PI / n ) );

    Clipper2Lib::ClipperOffset o( 2.0, tolerance );
    o.AddPaths( aPaths, aCorners == Corners::ROUND ? Clipper2Lib::JoinType::Round : Clipper2Lib::JoinType::Square,
                Clipper2Lib::EndType::Polygon );
    NmPaths out;
    o.Execute( aAmount, out );
    return out;
}


NmPaths Union( const NmPaths& aPaths )
{
    return boolean( Clipper2Lib::ClipType::Union, aPaths, {} );
}


NmPaths Union( const NmPaths& aA, const NmPaths& aB )
{
    return boolean( Clipper2Lib::ClipType::Union, aA, aB );
}


NmPaths UnionOfOutlines( const NmPaths& aA, const NmPaths& aB )
{
    return boolean( Clipper2Lib::ClipType::Union, aA, aB, true );
}


NmPaths IntersectionOfOutlines( const NmPaths& aA, const NmPaths& aB )
{
    return boolean( Clipper2Lib::ClipType::Intersection, aA, aB, true );
}


NmPaths Subtract( const NmPaths& aFrom, const NmPaths& aWhat )
{
    if( aFrom.empty() || aWhat.empty() )
        return aFrom;

    return boolean( Clipper2Lib::ClipType::Difference, aFrom, aWhat );
}


NmPaths Intersect( const NmPaths& aA, const NmPaths& aB )
{
    if( aA.empty() || aB.empty() )
        return {};

    return boolean( Clipper2Lib::ClipType::Intersection, aA, aB );
}


void AppendOutline( NmPath aPath, NmPaths& aOut )
{
    if( aPath.size() < 3 )
        return;

    if( Clipper2Lib::Area( aPath ) < 0 )
        std::reverse( aPath.begin(), aPath.end() );

    aOut.push_back( std::move( aPath ) );
}


void AppendPrim( const Prim& aPrim, double aGrow, NmPaths& aOut, double aError )
{
    const double r = std::max( 0.0, aPrim.r * 1e6 + aGrow );

    switch( aPrim.kind )
    {
    case Prim::POINT:
        if( r > 0 )
            aOut.push_back( circle( aPrim.a.x * 1e6, aPrim.a.y * 1e6, r, aError ) );

        break;

    case Prim::SEGMENT:
    {
        const Pt a( aPrim.a.x * 1e6, aPrim.a.y * 1e6 ), b( aPrim.b.x * 1e6, aPrim.b.y * 1e6 );

        if( r <= 0 )
            break;

        if( std::hypot( b.x - a.x, b.y - a.y ) < 1.0 )
        {
            aOut.push_back( circle( a.x, a.y, r, aError ) );
            break;
        }

        const int    n = CircleCorners( r, aError );
        const double step = 2.0 * PI / n, corner = r / std::cos( step / 2 );
        const double dir = std::atan2( b.y - a.y, b.x - a.x );
        NmPath       out;
        out.reserve( (size_t) n );

        for( int k = 0; k < n; ++k )
        {
            const Pt& end = k < n / 2 ? b : a;
            double    t = dir - PI / 2 + step * ( k + 0.5 );
            out.push_back( rounded( end.x + corner * std::cos( t ), end.y + corner * std::sin( t ) ) );
        }

        aOut.push_back( std::move( out ) );
        break;
    }

    case Prim::POLYGON:
    {
        if( aPrim.poly.size() < 3 )
            break;

        if( isConvex( aPrim.poly ) )
        {
            std::vector<Pt> pts;
            double          area = 0;

            for( size_t i = 0; i < aPrim.poly.size(); ++i )
            {
                const Pt& a = aPrim.poly[i];
                const Pt& b = aPrim.poly[( i + 1 ) % aPrim.poly.size()];
                area += a.x * b.y - b.x * a.y;
                pts.push_back( Pt( a.x * 1e6, a.y * 1e6 ) );
            }

            if( area < 0 )
                std::reverse( pts.begin(), pts.end() );

            AppendOutline( growConvex( pts, r, aError ), aOut );
            break;
        }

        NmPaths one;
        AppendOutline( ToNm( aPrim.poly ), one );
        one = Union( one ); // an outline may cross itself

        if( r > 0 )
            one = Offset( one, r + aError, Corners::ROUND, aError );

        aOut.insert( aOut.end(), one.begin(), one.end() );
        break;
    }

    case Prim::CHAIN:
        for( size_t i = 0; i + 1 < aPrim.poly.size(); ++i )
        {
            Prim s;
            s.kind = Prim::SEGMENT;
            s.a = aPrim.poly[i];
            s.b = aPrim.poly[i + 1];
            s.r = aPrim.r;
            AppendPrim( s, aGrow, aOut, aError );
        }

        break;
    }
}


NmPath ConvexHull( const NmPaths& aPaths )
{
    NmPath all;

    for( const NmPath& p : aPaths )
        all.insert( all.end(), p.begin(), p.end() );

    std::sort( all.begin(), all.end(), []( const NmPoint& a, const NmPoint& b ) { return a.x != b.x ? a.x < b.x : a.y < b.y; } );
    all.erase( std::unique( all.begin(), all.end() ), all.end() );

    if( all.size() < 3 )
        return all;

    NmPath hull;

    // the lower chain from left to right, then the upper one back
    for( int pass = 0; pass < 2; ++pass )
    {
        size_t base = hull.size();

        for( const NmPoint& q : all )
        {
            while( hull.size() >= base + 2 && cross( hull[hull.size() - 2], hull.back(), q ) <= 0 )
                hull.pop_back();

            hull.push_back( q );
        }

        hull.pop_back(); // first point of the next chain
        std::reverse( all.begin(), all.end() );
    }

    return hull;
}


NmPaths SmoothCorners( const NmPaths& aPaths, double aSize, bool aRound, double aError )
{
    if( aSize < 1.0 )
        return aPaths;

    NmPaths out;

    for( const NmPath& path : aPaths )
    {
        const size_t n = path.size();
        NmPath       r;

        for( size_t i = 0; i < n; ++i )
        {
            const NmPoint& p = path[i];
            const NmPoint& a = path[( i + n - 1 ) % n];
            const NmPoint& b = path[( i + 1 ) % n];
            const double   px = (double) p.x, py = (double) p.y;
            double         ax = (double) a.x - px, ay = (double) a.y - py, bx = (double) b.x - px, by = (double) b.y - py;
            const double   la = std::hypot( ax, ay ), lb = std::hypot( bx, by );

            if( la < 1 || lb < 1 )
                continue;

            ax /= la;
            ay /= la;
            bx /= lb;
            by /= lb;

            // half of the angle between the two sides
            const double half = std::acos( std::clamp( ax * bx + ay * by, -1.0, 1.0 ) ) / 2;

            if( half > PI / 2 - 1e-6 || half < 1e-6 )
            {
                r.push_back( p );
                continue;
            }

            if( !aRound )
            {
                const double d = std::min( { aSize, la / 2, lb / 2 } );
                r.push_back( rounded( px + ax * d, py + ay * d ) );
                r.push_back( rounded( px + bx * d, py + by * d ) );
                continue;
            }

            const double radius = std::min( aSize, std::min( la, lb ) / 2 * std::tan( half ) );
            const double d = radius / std::tan( half );
            const double mx = ax + bx, my = ay + by, ml = std::hypot( mx, my );
            const double cx = px + mx / ml * radius / std::sin( half ), cy = py + my / ml * radius / std::sin( half );
            const double t0 = std::atan2( py + ay * d - cy, px + ax * d - cx );
            const double sweep = std::remainder( std::atan2( py + by * d - cy, px + bx * d - cx ) - t0, 2 * PI );
            const int    m = std::max( 1, arcPieces( radius, aError, sweep * 180.0 / PI ) );

            for( int k = 0; k <= m; ++k )
                r.push_back( rounded( cx + radius * std::cos( t0 + sweep * k / m ), cy + radius * std::sin( t0 + sweep * k / m ) ) );
        }

        if( r.size() >= 3 )
            out.push_back( std::move( r ) );
    }

    return out;
}


double NmPiece::Area() const
{
    double a = Clipper2Lib::Area( outline );

    for( const NmPath& h : holes )
        a += Clipper2Lib::Area( h );

    return a;
}


NmRect NmPiece::Box() const
{
    return Clipper2Lib::GetBounds( outline );
}


std::vector<NmPiece> Pieces( const NmPaths& aPaths )
{
    std::vector<NmPiece> out;

    if( aPaths.empty() )
        return out;

    Clipper2Lib::Clipper64 c;
    c.PreserveCollinear( false );
    c.AddSubject( aPaths );
    Clipper2Lib::PolyTree64 tree;
    c.Execute( Clipper2Lib::ClipType::Union, Clipper2Lib::FillRule::NonZero, tree );

    // the levels of the tree are outline, hole, outline in the hole ...
    std::vector<const Clipper2Lib::PolyPath64*> todo;

    for( size_t i = tree.Count(); i-- > 0; )
        todo.push_back( tree.Child( i ) );

    while( !todo.empty() )
    {
        const Clipper2Lib::PolyPath64* node = todo.back();
        todo.pop_back();
        NmPiece piece;
        piece.outline = node->Polygon();

        for( size_t i = 0; i < node->Count(); ++i )
        {
            const Clipper2Lib::PolyPath64* hole = node->Child( i );
            piece.holes.push_back( hole->Polygon() );

            for( size_t k = 0; k < hole->Count(); ++k )
                todo.push_back( hole->Child( k ) );
        }

        if( piece.outline.size() >= 3 )
            out.push_back( std::move( piece ) );
    }

    return out;
}


void AppendPiece( const NmPiece& aPiece, NmPaths& aOut )
{
    aOut.push_back( aPiece.outline );
    aOut.insert( aOut.end(), aPiece.holes.begin(), aPiece.holes.end() );
}


NmPath Fracture( const NmPiece& aPiece )
{
    if( aPiece.holes.empty() )
        return aPiece.outline;

    // Ring 0 is the outline. From the leftmost corner of each hole a slit goes to the left until
    // it meets a side of another ring; that ring reaches further left, so no slits form a loop.
    std::vector<const NmPath*> rings { &aPiece.outline };
    size_t                     total = aPiece.outline.size();

    for( const NmPath& h : aPiece.holes )
    {
        rings.push_back( &h );
        total += h.size();
    }

    struct Side
    {
        int    ring;
        size_t index;
    };

    struct Slit
    {
        int     ring;  ///< the hole
        size_t  start; ///< its leftmost corner
        NmPoint hit;
        double  along; ///< place on the side it meets, 0 .. 1
    };

    const NmRect  box = aPiece.Box();
    const int     rows = std::clamp( (int) std::sqrt( (double) total ) * 2, 1, 20000 );
    const int64_t rowHeight = std::max<int64_t>( 1, box.bottom - box.top ) / rows + 1;
    auto rowOf = [&]( int64_t y ) { return (size_t) std::clamp<int64_t>( ( y - box.top ) / rowHeight, 0, rows - 1 ); };
    std::vector<std::vector<Side>> grid( (size_t) rows );

    for( size_t r = 0; r < rings.size(); ++r )
    {
        const NmPath& p = *rings[r];

        for( size_t i = 0; i < p.size(); ++i )
        {
            const int64_t y0 = p[i].y, y1 = p[( i + 1 ) % p.size()].y;

            for( size_t row = rowOf( std::min( y0, y1 ) ); row <= rowOf( std::max( y0, y1 ) ); ++row )
                grid[row].push_back( { (int) r, i } );
        }
    }

    std::vector<size_t> leftmost( rings.size(), 0 );
    auto before = []( const NmPoint& a, const NmPoint& b ) { return a.x != b.x ? a.x < b.x : a.y < b.y; };

    for( size_t r = 1; r < rings.size(); ++r )
    {
        const NmPath& p = *rings[r];
        leftmost[r] = (size_t) ( std::min_element( p.begin(), p.end(), before ) - p.begin() );
    }

    std::vector<std::unordered_map<size_t, std::vector<Slit>>> slits( rings.size() );

    for( size_t r = 1; r < rings.size(); ++r )
    {
        const NmPoint& q = ( *rings[r] )[leftmost[r]];
        double         best = -1e300, along = 0;
        Side           hit { -1, 0 };

        for( const Side& e : grid[rowOf( q.y )] )
        {
            // only to a ring that begins further left (equal: higher), see above
            if( e.ring == (int) r || ( e.ring > 0 && !before( ( *rings[(size_t) e.ring] )[leftmost[(size_t) e.ring]], q ) ) )
                continue;

            const NmPath&  p = *rings[(size_t) e.ring];
            const NmPoint& a = p[e.index];
            const NmPoint& b = p[( e.index + 1 ) % p.size()];

            if( std::min( a.y, b.y ) > q.y || std::max( a.y, b.y ) < q.y )
                continue;

            double t, x;

            if( a.y == b.y )
            {
                // a level side: its end further right that is not beyond the hole
                bool first = a.x <= q.x && ( b.x > q.x || a.x > b.x );
                t = first ? 0.0 : 1.0;
                x = (double) ( first ? a.x : b.x );
            }
            else
            {
                t = (double) ( q.y - a.y ) / (double) ( b.y - a.y );
                x = (double) a.x + t * (double) ( b.x - a.x );
            }

            if( x <= (double) q.x + 0.5 && x > best )
            {
                best = x;
                along = t;
                hit = e;
            }
        }

        if( hit.ring >= 0 )
            slits[(size_t) hit.ring][hit.index].push_back( { (int) r, leftmost[r], NmPoint( (int64_t) std::llround( best ), q.y ), along } );
    }

    // walk round the outline and go round each hole where its slit begins
    struct Frame
    {
        int               ring;
        size_t            start, count;
        std::vector<Slit> pending; ///< slits of the side being walked, the next one last
        NmPoint           back;    ///< where the slit to this ring begins
    };

    NmPath out;
    out.reserve( total + 3 * rings.size() );
    std::vector<Frame> stack;
    stack.push_back( { 0, 0, 0, {}, NmPoint() } );

    while( !stack.empty() )
    {
        Frame&        f = stack.back();
        const NmPath& p = *rings[(size_t) f.ring];

        if( !f.pending.empty() )
        {
            Slit s = f.pending.back();
            f.pending.pop_back();

            if( out.back() != s.hit )
                out.push_back( s.hit );

            stack.push_back( { s.ring, s.start, 0, {}, s.hit } );
            continue;
        }

        if( f.count == p.size() )
        {
            if( f.ring != 0 )
            {
                out.push_back( p[f.start] );
                out.push_back( f.back );
            }

            stack.pop_back();
            continue;
        }

        size_t i = ( f.start + f.count ) % p.size();
        out.push_back( p[i] );
        ++f.count;
        auto it = slits[(size_t) f.ring].find( i );

        if( it != slits[(size_t) f.ring].end() )
        {
            f.pending = it->second;
            std::sort( f.pending.begin(), f.pending.end(), []( const Slit& a, const Slit& b ) { return a.along > b.along; } );
        }
    }

    return out;
}


NmContains::NmContains( const NmPaths& aPaths )
{
    int64_t top = INT64_MAX, bottom = INT64_MIN;

    for( const NmPath& p : aPaths )
    {
        for( size_t i = 0; i < p.size(); ++i )
        {
            const NmPoint& a = p[i];
            const NmPoint& b = p[( i + 1 ) % p.size()];
            top = std::min( top, a.y );
            bottom = std::max( bottom, a.y );

            if( a.y != b.y )
                m_edges.push_back( { a, b } );
        }
    }

    if( m_edges.empty() )
        return;

    const size_t rows = std::clamp<size_t>( m_edges.size() / 4, 1, 4096 );
    m_top = top;
    m_rowHeight = ( bottom - top ) / (int64_t) rows + 1;
    m_rows.resize( rows );

    for( size_t i = 0; i < m_edges.size(); ++i )
    {
        const Edge& e = m_edges[i];

        for( int r = rowOf( std::min( e.a.y, e.b.y ) ); r <= rowOf( std::max( e.a.y, e.b.y ) ); ++r )
            m_rows[(size_t) r].push_back( (int) i );
    }
}


int NmContains::rowOf( int64_t aY ) const
{
    return (int) std::clamp<int64_t>( ( aY - m_top ) / m_rowHeight, 0, (int64_t) m_rows.size() - 1 );
}


bool NmContains::operator()( const NmPoint& aPoint ) const
{
    if( m_rows.empty() || aPoint.y < m_top || aPoint.y > m_top + m_rowHeight * (int64_t) m_rows.size() )
        return false;

    bool inside = false;

    for( int i : m_rows[(size_t) rowOf( aPoint.y )] )
    {
        const Edge& e = m_edges[(size_t) i];

        if( ( e.a.y > aPoint.y ) == ( e.b.y > aPoint.y ) )
            continue;

        double x = (double) e.a.x + (double) ( aPoint.y - e.a.y ) / (double) ( e.b.y - e.a.y ) * (double) ( e.b.x - e.a.x );

        if( (double) aPoint.x < x )
            inside = !inside;
    }

    return inside;
}


std::vector<std::pair<NmPoint, NmPoint>> NearCorners( const NmPaths& aPaths, double aDistance )
{
    return CornerSearch( aPaths, aDistance ).Run();
}

} // namespace kp
