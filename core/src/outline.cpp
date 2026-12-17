/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Closed outlines, see outline.h.
 */
#include "outline.h"

#include <algorithm>
#include <cmath>

namespace kp
{

constexpr double CHAIN_EPS = 0.02; // mm
constexpr double CURVE_ERR = 0.005;


Path OutlinePiece( const Shape& aShape )
{
    Path p;

    switch( aShape.type )
    {
    case ShapeType::SEGMENT: p = { aShape.start, aShape.end }; break;
    case ShapeType::ARC: ArcToPoints( p, aShape.start, aShape.mid, aShape.end, CURVE_ERR ); break;

    case ShapeType::CIRCLE:
    {
        double r = std::hypot( aShape.end.x - aShape.start.x, aShape.end.y - aShape.start.y );
        int    n = std::max( 16, CircleSegments( r, CURVE_ERR ) );

        for( int k = 0; k <= n; ++k )
        {
            double a = 2 * 3.14159265358979323846 * k / n;
            p.push_back( Pt( aShape.start.x + r * std::cos( a ), aShape.start.y + r * std::sin( a ) ) );
        }

        break;
    }

    case ShapeType::RECT:
        p = { aShape.start, Pt( aShape.end.x, aShape.start.y ), aShape.end, Pt( aShape.start.x, aShape.end.y ), aShape.start };
        break;

    case ShapeType::POLY:
        p = aShape.poly;

        if( !p.empty() )
            p.push_back( p.front() );

        break;

    case ShapeType::BEZIER: p = aShape.poly; break;
    }

    return p;
}


bool ChainOutlines( std::vector<Path> aPieces, std::vector<Path>& aClosed, Pt* aGap )
{
    auto near = []( const Pt& a, const Pt& b ) { return std::hypot( a.x - b.x, a.y - b.y ) <= CHAIN_EPS; };
    bool allClosed = true;

    aClosed.clear();

    while( !aPieces.empty() )
    {
        Path cur = std::move( aPieces.back() );
        aPieces.pop_back();

        bool grew = true;

        while( !near( cur.front(), cur.back() ) && grew )
        {
            grew = false;

            for( size_t i = 0; i < aPieces.size(); ++i )
            {
                Path& p = aPieces[i];

                if( near( cur.back(), p.front() ) )
                    cur.insert( cur.end(), p.begin() + 1, p.end() );
                else if( near( cur.back(), p.back() ) )
                    cur.insert( cur.end(), p.rbegin() + 1, p.rend() );
                else if( near( cur.front(), p.back() ) )
                    cur.insert( cur.begin(), p.begin(), p.end() - 1 );
                else if( near( cur.front(), p.front() ) )
                    cur.insert( cur.begin(), p.rbegin(), p.rend() - 1 );
                else
                    continue;

                aPieces.erase( aPieces.begin() + (long) i );
                grew = true;
                break;
            }
        }

        if( !near( cur.front(), cur.back() ) || cur.size() < 3 )
        {
            if( aGap && allClosed )
                *aGap = cur.back();

            allClosed = false;
            continue;
        }

        cur.pop_back();
        aClosed.push_back( std::move( cur ) );
    }

    return allClosed;
}

} // namespace kp
