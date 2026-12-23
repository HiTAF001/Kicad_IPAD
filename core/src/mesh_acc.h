/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Triangle accumulator shared by the board and schematic mesh builders: strokes, circles,
 * rings, arcs and polygons (earcut) in one vertex/index list.
 */
#ifndef NETLOOM_MESH_ACC_H
#define NETLOOM_MESH_ACC_H

#include "board.h"

#include "../third_party/earcut.hpp"

#include <algorithm>
#include "vec_list.h"

#include <cmath>
#include <cstdint>
#include <vector>

namespace mapbox
{
namespace util
{
template <>
struct nth<0, kp::Pt>
{
    inline static double get( const kp::Pt& t ) { return t.x; }
};

template <>
struct nth<1, kp::Pt>
{
    inline static double get( const kp::Pt& t ) { return t.y; }
};
} // namespace util
} // namespace mapbox

namespace kp
{

static constexpr double PI = 3.14159265358979323846;

/// Segments for a full circle used for strokes/pads: relative error with sane bounds.
inline int roundSegments( double r )
{
    if( r <= 0 )
        return 12;

    double err = std::clamp( r * 0.02, 0.0005, 0.005 );
    double step = 2.0 * std::acos( std::max( -1.0, 1.0 - err / r ) );
    int    n = (int) std::ceil( 2.0 * PI / step );
    return std::clamp( n, 12, 128 );
}


struct Acc
{
    std::vector<float>    v;
    std::vector<uint32_t> i;
    VecList*              rec = nullptr; ///< keeps the primitives here instead of triangulating them

    /// Marks the first index of a fine triangle: one of a fan at a round end, or between a circle and the
    /// octagon in it. Without them a shape looks the same from far away. Only with markFine; what reads i
    /// has to take the mark off (AppendParts does).
    static constexpr uint32_t FINE = 0x80000000u;
    bool                      markFine = false;

    void recordStroke( const Path& pts, double w, bool closed )
    {
        VecPrim p;
        p.kind = VecPrim::Kind::STROKE;
        p.width = w;
        p.closed = closed;
        p.rings.push_back( pts );
        rec->push_back( std::move( p ) );
    }

    void recordFill( const std::vector<Path>& rings )
    {
        VecPrim p;
        p.kind = VecPrim::Kind::FILL;
        p.rings = rings;
        rec->push_back( std::move( p ) );
    }

    void recordCircle( const Pt& c, double r, double w )
    {
        VecPrim p;
        p.kind = VecPrim::Kind::CIRCLE;
        p.centre = c;
        p.radius = r;
        p.width = w;
        rec->push_back( std::move( p ) );
    }

    uint32_t base() const { return (uint32_t) ( v.size() / 2 ); }

    void vert( const Pt& p )
    {
        v.push_back( (float) p.x );
        v.push_back( (float) p.y );
    }

    void tri( uint32_t a, uint32_t b, uint32_t c )
    {
        i.push_back( a );
        i.push_back( b );
        i.push_back( c );
    }

    void fineTri( uint32_t a, uint32_t b, uint32_t c ) { tri( a | FINE, b, c ); }

    /// Convex polygon (fan).
    void convex( const Path& pts )
    {
        if( pts.size() < 3 )
            return;

        if( rec )
        {
            recordFill( { pts } );
            return;
        }

        uint32_t b = base();

        for( const Pt& p : pts )
            vert( p );

        for( uint32_t k = 1; k + 1 < pts.size(); ++k )
            tri( b, b + k, b + k + 1 );
    }

    void circle( const Pt& c, double r )
    {
        if( r <= 0 )
            return;

        if( rec )
        {
            recordCircle( c, r, 0.0 );
            return;
        }

        int  n = roundSegments( r );
        Path pts;
        pts.reserve( (size_t) n );

        for( int k = 0; k < n; ++k )
        {
            double a = 2 * PI * k / n;
            pts.push_back( Pt( c.x + r * std::cos( a ), c.y + r * std::sin( a ) ) );
        }

        if( !markFine )
        {
            convex( pts );
            return;
        }

        // an octagon (a hexagon in small circles), then a fan on each of its sides
        const uint32_t sides = n < 16 ? 6 : 8, b = base();
        auto           corner = [&]( uint32_t k ) { return b + k * (uint32_t) n / sides; };

        for( const Pt& p : pts )
            vert( p );

        for( uint32_t k = 1; k + 1 < sides; ++k )
            tri( b, corner( k ), corner( k + 1 ) );

        for( uint32_t k = 0; k < sides; ++k )
        {
            for( uint32_t j = corner( k ) + 1; j < corner( k + 1 ); ++j )
                fineTri( corner( k ), j, j + 1 == b + (uint32_t) n ? b : j + 1 );
        }
    }

    void ring( const Pt& c, double rIn, double rOut )
    {
        if( rOut <= 0 )
            return;

        if( rIn <= 0 )
        {
            circle( c, rOut );
            return;
        }

        if( rec )
        {
            recordCircle( c, ( rIn + rOut ) / 2, rOut - rIn );
            return;
        }

        int      n = roundSegments( rOut );
        uint32_t b = base();

        for( int k = 0; k < n; ++k )
        {
            double a = 2 * PI * k / n;
            double cs = std::cos( a ), sn = std::sin( a );
            vert( Pt( c.x + rIn * cs, c.y + rIn * sn ) );
            vert( Pt( c.x + rOut * cs, c.y + rOut * sn ) );
        }

        for( int k = 0; k < n; ++k )
        {
            uint32_t i0 = b + 2 * (uint32_t) k;
            uint32_t i1 = b + 2 * (uint32_t) ( ( k + 1 ) % n );
            tri( i0, i0 + 1, i1 + 1 );
            tri( i0, i1 + 1, i1 );
        }
    }

    /// Thick segment with round caps.
    void capsule( const Pt& a, const Pt& b, double w )
    {
        if( w <= 0 )
            return;

        double r = w / 2;
        double dx = b.x - a.x, dy = b.y - a.y;
        double len = std::hypot( dx, dy );

        if( len < 1e-9 )
        {
            circle( a, r );
            return;
        }

        if( rec )
        {
            recordStroke( { a, b }, w, false );
            return;
        }

        int    half = std::max( 3, roundSegments( r ) / 2 );
        double th = std::atan2( dy, dx );
        Path   pts;
        pts.reserve( (size_t) ( 2 * half + 2 ) );

        for( int k = 0; k <= half; ++k )
        {
            double ang = th - PI / 2 + PI * k / half;
            pts.push_back( Pt( b.x + r * std::cos( ang ), b.y + r * std::sin( ang ) ) );
        }

        for( int k = 0; k <= half; ++k )
        {
            double ang = th + PI / 2 + PI * k / half;
            pts.push_back( Pt( a.x + r * std::cos( ang ), a.y + r * std::sin( ang ) ) );
        }

        if( !markFine )
        {
            convex( pts );
            return;
        }

        const uint32_t at = base(), other = at + (uint32_t) half + 1;

        for( const Pt& p : pts )
            vert( p );

        tri( at, other - 1, other );
        tri( at, other, other + (uint32_t) half );

        for( uint32_t end : { at, other } )
        {
            for( uint32_t k = 1; k < (uint32_t) half; ++k )
                fineTri( end, end + k, end + k + 1 );
        }
    }

    /// Fills the circle around aCentre from the vertex aFirst (at aFrom) to the vertex aLast (at
    /// aFrom + aSweep). aBase, on the circle too, is where the triangles meet; none is needed there
    /// when it is aLast.
    void roundFan( const Pt& aCentre, double aR, double aFrom, double aSweep, int aHalf, uint32_t aBase,
                   uint32_t aFirst, uint32_t aLast )
    {
        int      n = std::max( 1, (int) std::ceil( std::fabs( aSweep ) * aHalf / PI - 1e-9 ) );
        uint32_t at = aFirst;

        if( markFine )
        {
            // the corner itself, then a fan on its outer side
            if( aBase != aLast )
                tri( aBase, aFirst, aLast );

            for( int k = 1; k <= n; ++k )
            {
                uint32_t next = aLast;

                if( k < n )
                {
                    double a = aFrom + aSweep * k / n;
                    next = base();
                    vert( Pt( aCentre.x + aR * std::cos( a ), aCentre.y + aR * std::sin( a ) ) );
                }

                if( aBase == aLast && k < n )
                    fineTri( aLast, at, next );
                else if( aBase != aLast && k > 1 )
                    fineTri( aFirst, at, next );

                at = next;
            }

            return;
        }

        for( int k = 1; k <= n; ++k )
        {
            uint32_t next = aLast;

            if( k < n )
            {
                double a = aFrom + aSweep * k / n;
                next = base();
                vert( Pt( aCentre.x + aR * std::cos( a ), aCentre.y + aR * std::sin( a ) ) );
            }

            if( next != aBase )
                tri( aBase, at, next );

            at = next;
        }
    }

    /// Polyline drawn with round joints and ends. The same area as one capsule per segment, without the
    /// two half circles that would lie on top of each other at every joint.
    void polyline( const Path& pts, double w, bool closed )
    {
        if( pts.empty() || w <= 0 )
            return;

        if( pts.size() == 1 )
        {
            circle( pts[0], w / 2 );
            return;
        }

        if( rec )
        {
            recordStroke( pts, w, closed && pts.size() > 2 );
            return;
        }

        closed = closed && pts.size() > 2;

        Path line;
        line.reserve( pts.size() );

        for( const Pt& p : pts )
        {
            if( line.empty() || std::hypot( p.x - line.back().x, p.y - line.back().y ) >= 1e-9 )
                line.push_back( p );
        }

        while( closed && line.size() > 1
               && std::hypot( line[0].x - line.back().x, line[0].y - line.back().y ) < 1e-9 )
        {
            line.pop_back();
        }

        if( line.size() == 1 )
        {
            circle( line[0], w / 2 );
            return;
        }

        const double r = w / 2;
        const int    half = std::max( 3, roundSegments( r ) / 2 );
        const size_t count = closed && line.size() > 2 ? line.size() : line.size() - 1;
        uint32_t     first = base();

        // a quad per segment: left and right of its start, left and right of its end
        std::vector<double> heading( count );

        for( size_t k = 0; k < count; ++k )
        {
            const Pt &a = line[k], &b = line[( k + 1 ) % line.size()];
            double    len = std::hypot( b.x - a.x, b.y - a.y );
            Pt        n( -( b.y - a.y ) / len * r, ( b.x - a.x ) / len * r );
            uint32_t  at = base();

            heading[k] = std::atan2( b.y - a.y, b.x - a.x );
            vert( a + n );
            vert( a - n );
            vert( b + n );
            vert( b - n );
            tri( at, at + 1, at + 3 );
            tri( at, at + 3, at + 2 );
        }

        for( size_t k = 0; k < count; ++k )
        {
            if( k + 1 == count && count < line.size() )
                break; // the end of an open line

            size_t   next = ( k + 1 ) % count;
            uint32_t from = first + uint32_t( k ) * 4 + 2, to = first + uint32_t( next ) * 4;
            double   turn = std::remainder( heading[next] - heading[k], 2 * PI );

            if( std::fabs( turn ) < 1e-6 )
                continue;

            // the gap opens on the outer side; the triangles meet at the inner corner
            uint32_t outer = turn > 0 ? 1 : 0;
            roundFan( line[( k + 1 ) % line.size()], r, heading[k] + ( turn > 0 ? -PI / 2 : PI / 2 ), turn, half,
                      from + 1 - outer, from + outer, to + outer );
        }

        if( count < line.size() )
        {
            uint32_t last = first + uint32_t( count - 1 ) * 4;
            roundFan( line.front(), r, heading.front() + PI / 2, PI, half, first + 1, first, first + 1 );
            roundFan( line.back(), r, heading.back() - PI / 2, PI, half, last + 2, last + 3, last + 2 );
        }
    }

    /// Thick arc through 3 points: radial strip plus round end caps.
    void arcStroke( const Pt& s, const Pt& m, const Pt& e, double w )
    {
        if( w <= 0 )
            return;

        Path center;
        ArcToPoints( center, s, m, e, 0.002 );

        if( rec )
        {
            polyline( center, w, false );
            return;
        }

        // find circle centre from the three points
        double d = 2.0 * ( s.x * ( m.y - e.y ) + m.x * ( e.y - s.y ) + e.x * ( s.y - m.y ) );

        if( std::fabs( d ) < 1e-12 || center.size() < 2 )
        {
            capsule( s, e, w );
            return;
        }

        double s2 = s.x * s.x + s.y * s.y, m2 = m.x * m.x + m.y * m.y, e2 = e.x * e.x + e.y * e.y;
        Pt     c( ( s2 * ( m.y - e.y ) + m2 * ( e.y - s.y ) + e2 * ( s.y - m.y ) ) / d,
                  ( s2 * ( e.x - m.x ) + m2 * ( s.x - e.x ) + e2 * ( m.x - s.x ) ) / d );
        double r = std::hypot( s.x - c.x, s.y - c.y );

        if( r > 1e5 )
        {
            capsule( s, e, w );
            return;
        }

        double   rIn = std::max( 0.0, r - w / 2 ), rOut = r + w / 2;
        uint32_t b = base();

        for( const Pt& p : center )
        {
            double ux = ( p.x - c.x ) / r, uy = ( p.y - c.y ) / r;
            vert( Pt( c.x + ux * rIn, c.y + uy * rIn ) );
            vert( Pt( c.x + ux * rOut, c.y + uy * rOut ) );
        }

        for( uint32_t k = 0; k + 1 < center.size(); ++k )
        {
            uint32_t i0 = b + 2 * k, i1 = b + 2 * ( k + 1 );
            tri( i0, i0 + 1, i1 + 1 );
            tri( i0, i1 + 1, i1 );
        }

        if( r < w / 2 )
        {
            circle( s, w / 2 );
            circle( e, w / 2 );
            return;
        }

        // half circles that go on from the ends of the strip
        const int    half = std::max( 3, roundSegments( w / 2 ) / 2 );
        const size_t n = center.size();
        const double sweep = ( center[0].x - c.x ) * ( center[1].y - c.y ) - ( center[0].y - c.y ) * ( center[1].x - c.x );
        const double back = sweep > 0 ? -PI : PI;
        const Pt     from = center.front(), to = center.back();
        uint32_t     last = b + 2 * uint32_t( n - 1 );

        roundFan( from, w / 2, std::atan2( from.y - c.y, from.x - c.x ), back, half, b, b + 1, b );
        roundFan( to, w / 2, std::atan2( to.y - c.y, to.x - c.x ), -back, half, last, last + 1, last );
    }

    /// Arbitrary polygon with optional holes (earcut).
    void polygon( const std::vector<Path>& rings )
    {
        if( rings.empty() || rings[0].size() < 3 )
            return;

        if( rec )
        {
            recordFill( rings );
            return;
        }

        std::vector<Path> clean;
        clean.reserve( rings.size() );

        for( const Path& r : rings )
        {
            Path c;
            c.reserve( r.size() );

            for( const Pt& p : r )
            {
                if( c.empty() || std::fabs( c.back().x - p.x ) > 1e-9 || std::fabs( c.back().y - p.y ) > 1e-9 )
                    c.push_back( p );
            }

            while( c.size() > 1 && std::fabs( c.front().x - c.back().x ) < 1e-9
                   && std::fabs( c.front().y - c.back().y ) < 1e-9 )
            {
                c.pop_back();
            }

            if( c.size() >= 3 )
                clean.push_back( std::move( c ) );
            else if( clean.empty() )
                return; // degenerate outer ring
        }

        if( clean.empty() )
            return;

        std::vector<uint32_t> idx = mapbox::earcut<uint32_t>( clean );

        if( idx.empty() )
            return;

        uint32_t b = base();

        for( const Path& r : clean )
        {
            for( const Pt& p : r )
                vert( p );
        }

        for( uint32_t k : idx )
            i.push_back( b + k );
    }

    /**
     * Large single-ring polygons (zone fills can have 100k+ points) make ear clipping
     * super-linear. Split them recursively with half-plane clips (Sutherland-Hodgman) into
     * pieces small enough for earcut. The clip leaves zero-width seams along the cut lines,
     * which earcut treats like the "fracture" bridges KiCad already puts in zone fills.
     */
    void bigPolygon( const Path& ring, int depth = 0 )
    {
        if( rec || ring.size() <= 2500 || depth >= 24 )
        {
            polygon( { ring } );
            return;
        }

        BBox b;

        for( const Pt& p : ring )
            b.add( p );

        int    axis = ( b.maxX - b.minX ) >= ( b.maxY - b.minY ) ? 0 : 1;
        double m = axis == 0 ? ( b.minX + b.maxX ) / 2 : ( b.minY + b.maxY ) / 2;

        for( int side = 0; side < 2; ++side )
        {
            Path   out;
            size_t n = ring.size();
            out.reserve( n / 2 + 16 );

            for( size_t k = 0; k < n; ++k )
            {
                const Pt& a = ring[k];
                const Pt& c = ring[( k + 1 ) % n];
                double    va = ( axis == 0 ? a.x : a.y ) - m;
                double    vc = ( axis == 0 ? c.x : c.y ) - m;

                if( side == 1 )
                {
                    va = -va;
                    vc = -vc;
                }

                bool ina = va <= 0;
                bool inc = vc <= 0;

                if( ina )
                    out.push_back( a );

                if( ina != inc )
                {
                    double t = va / ( va - vc );
                    Pt     q( a.x + ( c.x - a.x ) * t, a.y + ( c.y - a.y ) * t );

                    if( axis == 0 )
                        q.x = m;
                    else
                        q.y = m;

                    out.push_back( q );
                }
            }

            if( out.size() >= 3 && out.size() < n )
                bigPolygon( out, depth + 1 );
            else if( out.size() >= 3 )
                polygon( { out } ); // could not reduce: give up splitting
        }
    }

    /// Text strokes drawn as quads with square ends: cheap, fine for small labels.
    void strokeQuads( const std::vector<Path>& strokes, double w )
    {
        double hw = w / 2;

        for( const Path& s : strokes )
        {
            for( size_t k = 0; k + 1 < s.size(); ++k )
            {
                const Pt& a = s[k];
                const Pt& b = s[k + 1];
                double    dx = b.x - a.x, dy = b.y - a.y;
                double    len = std::hypot( dx, dy );
                double    ux = len > 1e-12 ? dx / len : 1.0, uy = len > 1e-12 ? dy / len : 0.0;
                Pt        n( -uy * hw, ux * hw );
                Pt        a2( a.x - ux * hw, a.y - uy * hw ), b2( b.x + ux * hw, b.y + uy * hw );
                uint32_t  base_ = base();
                vert( a2 + n );
                vert( a2 - n );
                vert( b2 - n );
                vert( b2 + n );
                tri( base_, base_ + 1, base_ + 2 );
                tri( base_, base_ + 2, base_ + 3 );
            }
        }
    }

    void append( const Acc& o )
    {
        uint32_t b = base();
        v.insert( v.end(), o.v.begin(), o.v.end() );

        for( uint32_t k : o.i )
            i.push_back( b + k );
    }
};


inline Path roundRectPath( double hx, double hy, double r, uint8_t chamferCorners, double chamfer )
{
    // corners: 0 = top-left (-x,-y), 1 = top-right, 2 = bottom-right, 3 = bottom-left (Y down)
    struct C
    {
        double  x, y;
        uint8_t flag;
        double  startAngle; // math angle (atan2 sense in Y-down coords) of arc start
    };

    const C corners[4] = { { -hx, -hy, CHAMFER_TOP_LEFT, PI },
                           { hx, -hy, CHAMFER_TOP_RIGHT, 1.5 * PI },
                           { hx, hy, CHAMFER_BOTTOM_RIGHT, 0.0 },
                           { -hx, hy, CHAMFER_BOTTOM_LEFT, 0.5 * PI } };

    r = std::max( 0.0, std::min( { r, hx, hy } ) );
    chamfer = std::max( 0.0, std::min( { chamfer, 2 * hx, 2 * hy } ) );

    Path out;

    for( int k = 0; k < 4; ++k )
    {
        const C& c = corners[k];
        double   sx = c.x > 0 ? 1.0 : -1.0;
        double   sy = c.y > 0 ? 1.0 : -1.0;

        if( chamfer > 0 && ( chamferCorners & c.flag ) )
        {
            // order: going clockwise in Y-down coords (TL -> TR -> BR -> BL)
            Pt a, b;

            switch( k )
            {
            case 0: a = Pt( c.x, c.y + chamfer ); b = Pt( c.x + chamfer, c.y ); break;
            case 1: a = Pt( c.x - chamfer, c.y ); b = Pt( c.x, c.y + chamfer ); break;
            case 2: a = Pt( c.x, c.y - chamfer ); b = Pt( c.x - chamfer, c.y ); break;
            default: a = Pt( c.x + chamfer, c.y ); b = Pt( c.x, c.y - chamfer ); break;
            }

            out.push_back( a );
            out.push_back( b );
        }
        else if( r > 0 )
        {
            Pt  cc( c.x - sx * r, c.y - sy * r );
            int n = std::max( 2, roundSegments( r ) / 4 );

            for( int s = 0; s <= n; ++s )
            {
                double a = c.startAngle + ( PI / 2 ) * s / n;
                out.push_back( Pt( cc.x + r * std::cos( a ), cc.y + r * std::sin( a ) ) );
            }
        }
        else
        {
            out.push_back( Pt( c.x, c.y ) );
        }
    }

    return out;
}

/// Draw a graphic item (board coordinates); in mesh.cpp.
void DrawShape( Acc& a, const Shape& s );

} // namespace kp

#endif
