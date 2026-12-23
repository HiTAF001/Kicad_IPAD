/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Checks the triangles of thick lines and arcs (mesh_acc.h) against the shape they stand for: every
 * point closer to the line than half its width. Random lines, random points; exits with 1 when a
 * point outside is covered or one inside is not.
 */
#include "mesh_acc.h"

#include <cstdio>
#include <random>

using namespace kp;

namespace
{

double segmentDistance( const Pt& aP, const Pt& aA, const Pt& aB )
{
    Pt     d = aB - aA;
    double len2 = d.x * d.x + d.y * d.y;
    double t = len2 > 0 ? ( ( aP.x - aA.x ) * d.x + ( aP.y - aA.y ) * d.y ) / len2 : 0;
    Pt     foot = aA + d * std::clamp( t, 0.0, 1.0 );
    return std::hypot( aP.x - foot.x, aP.y - foot.y );
}

bool covered( const Acc& aMesh, const Pt& aP )
{
    for( size_t k = 0; k + 2 < aMesh.i.size(); k += 3 )
    {
        Pt p[3];

        for( size_t j = 0; j < 3; ++j )
            p[j] = Pt( aMesh.v[aMesh.i[k + j] * 2], aMesh.v[aMesh.i[k + j] * 2 + 1] );

        double area = ( p[1].x - p[0].x ) * ( p[2].y - p[0].y ) - ( p[1].y - p[0].y ) * ( p[2].x - p[0].x );

        if( area == 0 )
            continue;

        if( area < 0 )
            std::swap( p[1], p[2] );

        bool in = true;

        for( size_t j = 0; in && j < 3; ++j )
        {
            Pt a = p[j], d = p[( j + 1 ) % 3] - a;
            in = ( d.x * ( aP.y - a.y ) - d.y * ( aP.x - a.x ) ) >= -1e-7 * std::hypot( d.x, d.y );
        }

        if( in )
            return true;
    }

    return false;
}

struct Counts
{
    long points = 0;
    long outside = 0;
    long holes = 0;

    /// A point aDistance from the line: covered up to aFull, never beyond aMost.
    void add( bool aCovered, double aDistance, double aFull, double aMost )
    {
        ++points;
        outside += aCovered && aDistance > aMost;
        holes += !aCovered && aDistance < aFull;
    }
};

/// Sagitta of the round ends: they are polygons inside of the circle.
double flatness( double aR )
{
    int half = std::max( 3, roundSegments( aR ) / 2 );
    return aR * ( 1 - std::cos( PI / half / 2 ) );
}

} // namespace

int main()
{
    std::mt19937                           gen( 7 );
    std::uniform_real_distribution<double> u( 0, 1 );
    Counts                                 lines, arcs;

    for( int n = 0; n < 3000; ++n )
    {
        // short and long segments, sharp and flat corners, points on top of each other
        double w = 0.02 + u( gen ) * 1.5, step = std::pow( 10, -2 + 2.5 * u( gen ) ), heading = u( gen ) * 2 * PI;
        bool   closed = u( gen ) < 0.4, square = u( gen ) < 0.3;
        size_t count = 2 + size_t( u( gen ) * 9 );
        Pt     at( u( gen ) * 4, u( gen ) * 4 );
        Path   path;

        for( size_t k = 0; k < count; ++k )
        {
            path.push_back( at );

            if( u( gen ) < 0.05 )
                continue;

            if( square )
                heading = std::floor( u( gen ) * 4 ) * PI / 2;
            else
                heading += ( u( gen ) - 0.5 ) * ( u( gen ) < 0.5 ? 0.6 : 6.2 );

            double len = step * ( 0.05 + u( gen ) );
            at = at + Pt( std::cos( heading ), std::sin( heading ) ) * len;
        }

        if( closed && u( gen ) < 0.3 )
            path.push_back( path.front() );

        Acc mesh;
        mesh.polyline( path, w, closed );

        double r = w / 2, flat = flatness( r );

        for( int s = 0; s < 100; ++s )
        {
            const Pt& near = path[std::min( path.size() - 1, size_t( u( gen ) * double( path.size() ) ) )];
            double    a = u( gen ) * 2 * PI, d = r * 1.3 * std::sqrt( u( gen ) ), least = 1e9;
            Pt        p( near.x + d * std::cos( a ), near.y + d * std::sin( a ) );

            for( size_t k = 0; k + 1 < path.size(); ++k )
                least = std::min( least, segmentDistance( p, path[k], path[k + 1] ) );

            if( closed && path.size() > 2 )
                least = std::min( least, segmentDistance( p, path.back(), path.front() ) );

            lines.add( covered( mesh, p ), least, r - flat - 2e-6, r + 2e-6 );
        }
    }

    for( int n = 0; n < 1500; ++n )
    {
        double radius = 0.05 + u( gen ) * 3, w = 0.02 + u( gen ) * std::min( 1.2, 1.9 * radius - 0.02 ), from = u( gen ) * 2 * PI;
        double sweep = ( 0.1 + u( gen ) * 5.9 ) * ( u( gen ) < 0.5 ? -1 : 1 ), r = w / 2;
        Pt     c( u( gen ) * 5, u( gen ) * 5 );

        auto on = [&]( double aAngle ) { return Pt( c.x + radius * std::cos( aAngle ), c.y + radius * std::sin( aAngle ) ); };

        Acc mesh;
        mesh.arcStroke( on( from ), on( from + sweep / 2 ), on( from + sweep ), w );

        for( int s = 0; s < 100; ++s )
        {
            double a = from + sweep * ( u( gen ) * 1.4 - 0.2 ), d = radius + r * 1.3 * ( 2 * u( gen ) - 1 ), least = 1e9;
            Pt     p( c.x + d * std::cos( a ), c.y + d * std::sin( a ) );

            for( int k = 0; k < 200; ++k )
                least = std::min( least, segmentDistance( p, on( from + sweep * k / 200 ), on( from + sweep * ( k + 1 ) / 200 ) ) );

            // the strip follows the arc within 0.002 mm at its middle, more at its outer edge
            double chord = 0.002 * ( radius + r ) / radius + 0.0005;
            arcs.add( covered( mesh, p ), least, r - flatness( r ) - chord, r + chord );
        }
    }

    printf( "lines: %ld points, %ld outside, %ld holes\narcs: %ld points, %ld outside, %ld holes\n", lines.points,
            lines.outside, lines.holes, arcs.points, arcs.outside, arcs.holes );
    return lines.outside + lines.holes + arcs.outside + arcs.holes ? 1 : 0;
}
