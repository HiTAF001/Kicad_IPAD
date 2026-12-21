/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Polygon sets in whole nanometres for the zone filler: copper shapes grown by a clearance,
 * boolean operations and offsets (Clipper2), and the helpers a fill needs.
 *
 * A set holds outlines (positive area) and their holes (negative area). Round shapes become
 * polygons that stay outside the true circle, by at most the arc error, so that a clearance cut
 * out with them is never too small.
 */
#ifndef NETLOOM_COPPER_POLY_H
#define NETLOOM_COPPER_POLY_H

#include "board.h"
#include "geom.h"

#include "clipper2/clipper.core.h"

#include <cmath>
#include <utility>
#include <vector>

namespace kp
{

using NmPoint = Clipper2Lib::Point64;
using NmPath = Clipper2Lib::Path64;
using NmPaths = Clipper2Lib::Paths64;
using NmRect = Clipper2Lib::Rect64;

/// Largest distance between a true arc and the polygon that stands for it (KiCad's default).
constexpr double ARC_ERROR_NM = 5000.0;

inline int64_t ToNm( double aMm )
{
    return (int64_t) std::llround( aMm * 1e6 );
}

inline NmPoint ToNm( const Pt& aPoint )
{
    return NmPoint( ToNm( aPoint.x ), ToNm( aPoint.y ) );
}

inline Pt FromNm( const NmPoint& aPoint )
{
    return Pt( (double) aPoint.x / 1e6, (double) aPoint.y / 1e6 );
}

NmPath ToNm( const Path& aPath );

/// The corners an offset gets.
enum class Corners : uint8_t
{
    SQUARED, ///< cut off at the offset distance: few points, for shrinking and test areas
    ROUND
};

/// Grows (aAmount > 0) or shrinks a set.
NmPaths Offset( const NmPaths& aPaths, double aAmount, Corners aCorners, double aError = ARC_ERROR_NM );

NmPaths Union( const NmPaths& aPaths );
NmPaths Union( const NmPaths& aA, const NmPaths& aB );
NmPaths Subtract( const NmPaths& aFrom, const NmPaths& aWhat );
NmPaths Intersect( const NmPaths& aA, const NmPaths& aB );

/// Union( aA, aB ), or aA inside aB, with the corners that lie on a straight side: they limit
/// how much SmoothCorners takes off their neighbours.
NmPaths UnionOfOutlines( const NmPaths& aA, const NmPaths& aB );
NmPaths IntersectionOfOutlines( const NmPaths& aA, const NmPaths& aB );

/// Points of a full circle's polygon (a multiple of 8).
int CircleCorners( double aRadius, double aError = ARC_ERROR_NM );

/// A copper primitive grown by aGrow (nm), appended to aOut as outlines of positive area.
void AppendPrim( const Prim& aPrim, double aGrow, NmPaths& aOut, double aError = ARC_ERROR_NM );

/// A closed line of points as an outline of positive area.
void AppendOutline( NmPath aPath, NmPaths& aOut );

/// The convex hull of all points.
NmPath ConvexHull( const NmPaths& aPaths );

/// Cuts (aRound = false) or rounds the corners of every outline; aSize: the length cut off along
/// the edges, or the radius. A corner never takes more than half of an edge.
NmPaths SmoothCorners( const NmPaths& aPaths, double aSize, bool aRound, double aError = ARC_ERROR_NM );

/// One outline with its holes: a piece of copper.
struct NmPiece
{
    NmPath  outline;
    NmPaths holes;

    double Area() const; ///< nm2, without the holes
    NmRect Box() const;
};

/// Splits a set into its separate pieces of copper.
std::vector<NmPiece> Pieces( const NmPaths& aPaths );
void AppendPiece( const NmPiece& aPiece, NmPaths& aOut );

/// One closed line without holes for a piece: each hole is joined to the rest by a slit of no
/// width, the way KiCad keeps fills in its files.
NmPath Fracture( const NmPiece& aPiece );

/// Is a point inside a set? Fast for many questions about one large set.
class NmContains
{
public:
    explicit NmContains( const NmPaths& aPaths );
    bool operator()( const NmPoint& aPoint ) const;

private:
    struct Edge
    {
        NmPoint a, b;
    };

    int rowOf( int64_t aY ) const;

    std::vector<Edge>             m_edges;
    std::vector<std::vector<int>> m_rows;
    int64_t                       m_top = 0, m_rowHeight = 1;
};

/// Pairs of pointed corners of the set that are closer than aDistance: where shrinking cut a
/// narrow neck of copper in two. Corners of one outline count only when the way between them
/// along the outline is at least aDistance. Each corner is used once.
std::vector<std::pair<NmPoint, NmPoint>> NearCorners( const NmPaths& aPaths, double aDistance );

} // namespace kp

#endif
