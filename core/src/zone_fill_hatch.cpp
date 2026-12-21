/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */

#include "zone_fill_hatch.h"

#include "clipper2/clipper.h"

#include <algorithm>

namespace kp
{

namespace
{

NmPoint turned( const NmPoint& aPoint, double aAngle )
{
    return ToNm( RotatePt( FromNm( aPoint ), aAngle ) );
}

/// One hole of the grid with its corner at the origin.
NmPath gridHole( const Zone& aZone, double aSide )
{
    const int64_t o = 0, s = (int64_t) std::llround( aSide );
    NmPaths       hole { { NmPoint( o, o ), NmPoint( s, o ), NmPoint( s, s ), NmPoint( o, s ) } };
    double        size = aZone.hatchGap * 1e6 * aZone.hatchSmoothingValue / 2;

    if( aZone.hatchSmoothing <= 0 || size <= 20000 )
        return hole[0];

    const bool cut = aZone.hatchSmoothing == 1 || size < 40000;
    // the copper is grown by half of the minimum width afterwards, which takes that much away
    size = std::min( size + aZone.minThickness * 1e6 / 2, aZone.hatchGap * 1e6 / 2 );
    double error = std::max( 2 * ARC_ERROR_NM, size / 20 );

    if( aZone.hatchSmoothing > 2 )
        error /= 2;

    return SmoothCorners( hole, size, !cut, error )[0];
}

} // anonymous namespace


NmPaths CutHatch( const NmPaths& aFill, const NmPaths& aOutline, const NmPaths& aProtect, const Zone& aZone )
{
    const double width = aZone.minThickness * 1e6;
    const double thickness = std::max( aZone.hatchThickness * 1e6, width + 1000 );
    const double side = aZone.hatchGap * 1e6 + width;
    const double grid = thickness + aZone.hatchGap * 1e6;

    if( aFill.empty() || grid < 1000 )
        return aFill;

    // the grid starts at the origin of the board, turned by the angle of the hatch
    NmPaths level = aFill;

    for( NmPath& path : level )
    {
        for( NmPoint& p : path )
            p = turned( p, -aZone.hatchAngle );
    }

    const NmRect box = Clipper2Lib::GetBounds( level );
    const NmPath one = gridHole( aZone, side );
    const double full = Clipper2Lib::Area( one );
    NmPaths      holes;

    for( double x = std::floor( (double) box.left / grid ) - 1; x * grid <= (double) box.right; ++x )
    {
        for( double y = std::floor( (double) box.top / grid ) - 1; y * grid <= (double) box.bottom; ++y )
        {
            NmPath hole;

            for( const NmPoint& p : one )
                hole.push_back( turned( NmPoint( p.x + (int64_t) std::llround( x * grid ), p.y + (int64_t) std::llround( y * grid ) ),
                                        aZone.hatchAngle ) );

            AppendOutline( std::move( hole ), holes );
        }
    }

    // a border of copper along every edge, as wide as the lines of the grid
    const double border = std::max( aZone.hatchThickness * 1e6 - width, 2 * ARC_ERROR_NM );
    holes = Intersect( holes, Offset( aFill, -border, Corners::SQUARED ) );
    holes = Intersect( holes, Offset( aOutline, -width, Corners::SQUARED ) );

    NmPaths kept;

    for( const NmPiece& hole : Pieces( holes ) )
    {
        if( hole.Area() < full * aZone.hatchMinHoleArea )
            continue;

        const NmRect     b = hole.Box();
        const NmContains inside( { hole.outline } );
        const bool       lonely = std::any_of( aProtect.begin(), aProtect.end(),
                                         [&]( const NmPath& p )
                                         {
                                             const NmRect q = Clipper2Lib::GetBounds( p );
                                             return q.left >= b.left && q.right <= b.right && q.top >= b.top && q.bottom <= b.bottom
                                                    && std::all_of( p.begin(), p.end(), inside );
                                         } );

        if( !lonely )
            AppendPiece( hole, kept );
    }

    return Subtract( aFill, kept );
}

} // namespace kp
