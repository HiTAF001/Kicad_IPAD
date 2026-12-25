/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */
#include "pair_route.h"

#include "drc_diff_pair.h"
#include "i18n.h"

#include <algorithm>
#include <cmath>

namespace kp
{

namespace
{

constexpr double PI = 3.14159265358979323846;
constexpr double MAX_ENDS_APART = 6.0; ///< between the two pads a pair begins on, mm

double dot( const Pt& a, const Pt& b ) { return a.x * b.x + a.y * b.y; }
double cross2( const Pt& a, const Pt& b ) { return a.x * b.y - a.y * b.x; }
double len( const Pt& a ) { return std::hypot( a.x, a.y ); }
Pt     leftOf( const Pt& a ) { return Pt( -a.y, a.x ); }

Pt unit( const Pt& a )
{
    double l = len( a );
    return l > 0 ? Pt( a.x / l, a.y / l ) : Pt( 1, 0 );
}

/// The nearest of the eight routing directions.
Pt routingDirection( const Pt& a )
{
    static const double c = std::sqrt( 0.5 );
    static const Pt     d[8] = { { 1, 0 }, { c, c }, { 0, 1 }, { -c, c }, { -1, 0 }, { -c, -c }, { 0, -1 }, { c, -c } };
    int                 q = (int) std::lround( std::atan2( a.y, a.x ) / ( PI / 4 ) );
    return d[( ( q % 8 ) + 8 ) % 8];
}

Pt snapNm( const Pt& p )
{
    return Pt( std::round( p.x * 1e6 ) / 1e6, std::round( p.y * 1e6 ) / 1e6 );
}

/// Drop repeated points and corners that are none.
void simplify( Path& aLine )
{
    Path out;

    for( const Pt& p : aLine )
    {
        if( !out.empty() && len( p - out.back() ) < 2e-6 )
            continue;

        while( out.size() >= 2 )
        {
            Pt u = unit( out.back() - out[out.size() - 2] ), v = p - out.back();

            if( std::fabs( cross2( u, v ) ) > 2e-6 || dot( u, v ) < 0 )
                break;

            out.pop_back();
        }

        out.push_back( p );
    }

    aLine = out;
}


/// Copper a track of a pair can begin on.
struct Attach
{
    Anchor anchor;
    double off = 0.0; ///< from the stroke's end to this copper
};

/// Both tracks' copper at one end of the stroke.
struct PairEnd
{
    bool   found = false;
    Anchor a, b; ///< a: of the net the result is named after
};

/// A pair leaves its copper: straight out, then together at 45 degrees.
struct Fan
{
    Path   a, b;
    Pt     centre;     ///< middle of the pair where it is together
    Pt     direction;  ///< away from the copper
    double side = 1.0; ///< +1: a is on the left of direction
};


void attachPoints( const Board& aBoard, const CopperIndex& aIndex, const std::vector<int>& aPartner, const Pt& aPos,
                   int aLayer, int aRouteLayer, double aRadius, std::vector<Attach>& aOut )
{
    BBox box;
    box.add( aPos, aRadius );

    Prim probe;
    probe.kind = Prim::POINT;
    probe.a = aPos;
    probe.Finish();

    std::vector<int> ids;
    aIndex.Query( aLayer, box, ids );
    std::sort( ids.begin(), ids.end() ); // the order of a query is not a promise

    for( int id : ids )
    {
        const CuShape& s = aIndex.Shapes()[(size_t) id];

        if( s.net <= 0 || s.net >= (int) aPartner.size() || aPartner[(size_t) s.net] <= 0 )
            continue;

        double d = 1e300;

        for( const Prim& q : s.prims )
            d = std::min( d, PrimDistance( probe, q ) );

        if( d > aRadius )
            continue;

        Attach t;
        t.off = std::max( d, 0.0 );
        t.anchor.type = s.type;
        t.anchor.index = s.index;
        t.anchor.net = s.net;
        t.anchor.layer = aLayer;

        auto trackEnds = [&]( const Pt& aStart, const Pt& aEnd, double aWidth )
        {
            t.anchor.kind = AnchorKind::TRACK_END;
            t.anchor.needsVia = aLayer != aRouteLayer;

            for( const Pt& e : { aStart, aEnd } )
            {
                t.anchor.pos = e;
                t.off = std::max( len( aPos - e ) - aWidth / 2, 0.0 );
                aOut.push_back( t );
            }
        };

        switch( s.type )
        {
        case ItemType::PAD:
            if( aLayer == aRouteLayer )
            {
                t.anchor.kind = AnchorKind::PAD;
                t.anchor.pos = PadCentre( aBoard, aBoard.pads[(size_t) s.index], aLayer );
                aOut.push_back( t );
            }

            break;

        case ItemType::VIA:
            if( aLayer == aRouteLayer )
            {
                t.anchor.kind = AnchorKind::VIA;
                t.anchor.pos = aBoard.vias[(size_t) s.index].pos;
                aOut.push_back( t );
            }

            break;

        case ItemType::TRACK:
        {
            const Track& k = aBoard.tracks[(size_t) s.index];
            trackEnds( k.start, k.end, k.width );
            break;
        }

        case ItemType::ARC:
        {
            const ArcTrack& k = aBoard.arcs[(size_t) s.index];
            trackEnds( k.start, k.end, k.width );
            break;
        }

        default: break;
        }
    }
}


/// The copper of a pair at aPos: the stroke touches one of the two, or passes between them.
/// aNet: only this net and its partner (0 = any pair). Track ends of other layers come last.
PairEnd findPairEnd( const Board& aBoard, const CopperIndex& aIndex, const std::vector<int>& aPartner, const Pt& aPos,
                     int aLayer, double aReach, int aNet )
{
    PairEnd best;
    double  bestScore = 1e300;

    auto rank = []( const Anchor& a ) { return a.kind == AnchorKind::PAD ? 0 : a.kind == AnchorKind::VIA ? 1 : 2; };

    auto consider = [&]( int aFrom )
    {
        std::vector<Attach> at;
        attachPoints( aBoard, aIndex, aPartner, aPos, aFrom, aLayer, aReach + MAX_ENDS_APART, at );

        for( const Attach& i : at )
        {
            if( aNet > 0 && i.anchor.net != aNet )
                continue;

            for( const Attach& j : at )
            {
                double apart = len( i.anchor.pos - j.anchor.pos );

                if( j.anchor.net != aPartner[(size_t) i.anchor.net] || apart < 1e-3 || apart > MAX_ENDS_APART )
                    continue;

                Prim between, probe;
                between.kind = Prim::SEGMENT;
                between.a = i.anchor.pos;
                between.b = j.anchor.pos;
                between.Finish();
                probe.kind = Prim::POINT;
                probe.a = aPos;
                probe.Finish();

                if( std::min( { i.off, j.off, PrimDistance( probe, between ) } ) > aReach )
                    continue;

                double toI = len( aPos - i.anchor.pos ), toJ = len( aPos - j.anchor.pos );

                // each pair of ends comes twice: name the result after the nearer one
                if( aNet <= 0 && ( toI > toJ + 1e-9 || ( std::fabs( toI - toJ ) <= 1e-9 && i.anchor.net > j.anchor.net ) ) )
                    continue;

                double score = toI + toJ + 0.02 * ( rank( i.anchor ) + rank( j.anchor ) );

                if( score < bestScore - 1e-9 )
                {
                    bestScore = score;
                    best.found = true;
                    best.a = i.anchor;
                    best.b = j.anchor;
                }
            }
        }
    };

    consider( aLayer );

    if( !best.found )
    {
        for( int l : aBoard.copperStack )
        {
            if( l != aLayer )
                consider( l );
        }
    }

    return best;
}


/// How far the copper reaches from its middle in aDirection.
double copperReach( const Board& aBoard, const Anchor& aAnchor, const Pt& aDirection )
{
    if( aAnchor.type == ItemType::VIA )
        return aBoard.vias[(size_t) aAnchor.index].size / 2;

    if( aAnchor.type != ItemType::PAD )
        return 0.0;

    const Pad&     p = aBoard.pads[(size_t) aAnchor.index];
    const PadGeom& g = PadGeomOnLayer( aBoard, p, aAnchor.layer );
    return std::fabs( dot( RotatePt( Pt( 1, 0 ), p.angle ), aDirection ) * g.size.x / 2 )
           + std::fabs( dot( RotatePt( Pt( 0, 1 ), p.angle ), aDirection ) * g.size.y / 2 );
}


/// The way out of two pieces of copper, square to the line between them and on the side of aTowards,
/// until the tracks are aPitch apart. aReach: of the copper in a direction, for a and b.
bool fanOut( const Pt& a, const Pt& b, const Pt& aTowards, double aPitch,
             const std::function<double( bool aFirst, const Pt& aDirection )>& aReach, Fan& aOut )
{
    Pt out = leftOf( unit( b - a ) );

    if( dot( out, aTowards ) < 0 )
        out = out * -1.0;

    const Pt d = routingDirection( out ), l = leftOf( d );
    double   xa = dot( a, d ), ya = dot( a, l ), xb = dot( b, d ), yb = dot( b, l );

    if( std::fabs( ya - yb ) < 1e-6 )
        return false;

    aOut.direction = d;
    aOut.side = ya > yb ? 1.0 : -1.0;

    double middle = ( ya + yb ) / 2;
    double ta = middle + aOut.side * aPitch / 2, tb = middle - aOut.side * aPitch / 2;
    double da = std::fabs( ya - ta ), db = std::fabs( yb - tb );

    // tracks that are as far apart as the pair already just go on
    double x = std::max( xa + da + ( da > 1e-6 ? aReach( true, d ) : 0.0 ), xb + db + ( db > 1e-6 ? aReach( false, d ) : 0.0 ) );
    auto   at = [&]( double ax, double ay ) { return d * ax + l * ay; };

    aOut.a = { a, at( x - da, ya ), at( x, ta ) };
    aOut.b = { b, at( x - db, yb ), at( x, tb ) };
    aOut.centre = at( x, middle );
    return true;
}


/// Cut corners sharper than 45 degrees, as far as the segments beside them allow.
void cutCorners( Path& aLine, double aSize )
{
    Path out { aLine.front() };

    for( size_t i = 1; i + 1 < aLine.size(); ++i )
    {
        Pt     u = aLine[i] - aLine[i - 1], v = aLine[i + 1] - aLine[i];
        double c = dot( unit( u ), unit( v ) );

        if( c > 0.5 || c < -0.5 )
        {
            out.push_back( aLine[i] );
            continue;
        }

        double cut = std::min( { aSize, len( u ) / 2, len( v ) / 2 } );
        out.push_back( aLine[i] - unit( u ) * cut );
        out.push_back( aLine[i] + unit( v ) * cut );
    }

    out.push_back( aLine.back() );
    aLine = out;
}


CuShape trackShape( const Pt& a, const Pt& b, double aWidth, int aLayer, int aNet )
{
    CuShape s;
    s.type = ItemType::TRACK;
    s.layer = aLayer;
    s.net = aNet;

    Prim p;
    p.kind = Prim::SEGMENT;
    p.a = a;
    p.b = b;
    p.r = aWidth / 2;
    p.Finish();
    s.prims.push_back( p );
    s.Finish();
    return s;
}

} // namespace


bool OffsetLine( const Path& aLine, double aDistance, Path& aOut )
{
    aOut.clear();

    if( aLine.size() < 2 )
        return false;

    std::vector<Pt> u;

    for( size_t i = 0; i + 1 < aLine.size(); ++i )
        u.push_back( unit( aLine[i + 1] - aLine[i] ) );

    aOut.push_back( aLine.front() + leftOf( u.front() ) * aDistance );

    for( size_t i = 1; i + 1 < aLine.size(); ++i )
    {
        double c = dot( u[i - 1], u[i] );

        if( c < -0.18 ) // more than about 100 degrees
            return false;

        aOut.push_back( aLine[i] + ( leftOf( u[i - 1] ) + leftOf( u[i] ) ) * ( aDistance / ( 1.0 + c ) ) );
    }

    aOut.push_back( aLine.back() + leftOf( u.back() ) * aDistance );

    for( size_t i = 0; i < u.size(); ++i )
    {
        if( dot( aOut[i + 1] - aOut[i], u[i] ) < 1e-4 )
            return false;
    }

    return true;
}


RouteResult RoutePair( const Board& b, const CopperIndex& idx, const RouteRequest& aRequest, double aGap,
                       const RouteRules& aRules )
{
    RouteRequest req = aRequest;
    RouteResult R;

    if( req.layer < 0 || req.layer >= (int) b.layers.size() || b.layers[(size_t) req.layer].kind != LayerKind::COPPER )
    {
        R.message = Tr( "Choose a copper layer to draw tracks on" );
        return R;
    }

    Path raw = req.stroke;
    raw.erase( std::unique( raw.begin(), raw.end(), []( const Pt& p, const Pt& q ) { return len( p - q ) < 1e-4; } ),
               raw.end() );

    const double reach = std::max( req.snapRadius, 0.0 );
    double       drawn = 0.0;

    for( size_t i = 0; i + 1 < raw.size(); ++i )
        drawn += len( raw[i + 1] - raw[i] );

    if( raw.size() < 2 || drawn < 0.05 )
    {
        R.message = Tr( "The stroke is too short" );
        return R;
    }

    std::vector<int> partner;
    DiffPairNets( b, partner );

    PairEnd start = findPairEnd( b, idx, partner, raw.front(), req.layer, reach, 0 );
    PairEnd end = findPairEnd( b, idx, partner, raw.back(), req.layer, reach, start.found ? start.a.net : 0 );
    bool    turned = false;

    if( !start.found && end.found ) // drawn towards the pair: the same from its other end
    {
        std::reverse( raw.begin(), raw.end() );
        std::swap( start, end );
        turned = true;
    }

    if( !start.found )
    {
        bool otherSide = false;
        FindAnchor( b, idx, raw.front(), req.layer, reach, otherSide );
        R.message = otherSide ? Tr( "That pad is on the other side of the board; switch the layer to reach it" )
                              : Tr( "Begin on two pads, vias or track ends of a pair: nets named like USB_P and USB_N" );
        return R;
    }

    if( end.found && len( start.a.pos - end.a.pos ) < 1e-6 )
    {
        R.message = Tr( "The stroke starts and ends on the same spot" );
        return R;
    }

    const int          net = start.a.net, other = start.b.net;
    const NetClassRule& sizes = aRules.design.ClassOf( net );

    if( req.width <= 0 )
        req.width = std::max( sizes.diffPairWidth > 0 ? sizes.diffPairWidth : sizes.trackWidth, aRules.design.minTrackWidth );

    if( aGap <= 0 )
        aGap = std::max( sizes.diffPairGap > 0 ? sizes.diffPairGap : sizes.clearance, aRules.design.minClearance );

    ResolveVia( req, aRules.design, net );

    const ClearanceRules  fixed( req.clearance );
    const ClearanceRules& rules = req.clearance < 0 ? aRules.clearance : fixed;
    const double          farthest = rules.Largest();

    // of the pair itself
    const double pitch = req.width + aGap;
    const double clearance = req.clearance < 0 ? std::max( sizes.clearance, aRules.design.minClearance ) : req.clearance;
    R.net = net;
    R.partner = other;
    R.width = req.width;
    R.gap = aGap;

    if( drawn < pitch )
    {
        R.message = Tr( "The stroke is too short" );
        return R;
    }

    auto addTracks = [&]( Path aLine, int aLayer, int aNet, double aWidth )
    {
        for( Pt& p : aLine )
            p = snapNm( p );

        simplify( aLine );

        for( size_t i = 0; i + 1 < aLine.size(); ++i )
        {
            NewTrack t;
            t.start = aLine[i];
            t.end = aLine[i + 1];
            t.width = aWidth;
            t.layer = aLayer;
            t.net = aNet;
            R.tracks.push_back( t );
        }
    };

    // ---- both ends: from the copper to where the pair is together
    auto leave = [&]( const PairEnd& aEnd, const Pt& aTowards, Fan& aFan ) -> bool
    {
        Pt a = aEnd.a.pos, c = aEnd.b.pos;

        auto reachOf = [&]( bool aFirst, const Pt& d ) { return copperReach( b, aFirst ? aEnd.a : aEnd.b, d ); };

        if( !aEnd.a.needsVia && !aEnd.b.needsVia )
            return fanOut( a, c, aTowards, pitch, reachOf, aFan );

        // on the old layer the tracks first go as far apart as the vias have to be
        double apart = std::max( len( a - c ), req.viaSize + std::max( aGap, clearance ) );
        auto   none = []( bool, const Pt& ) { return 0.0; };
        auto   viaReach = [&]( bool, const Pt& ) { return req.viaSize / 2; };
        Fan    old;

        if( !fanOut( a, c, aTowards, apart, none, old ) )
            return false;

        auto widthOf = [&]( const Anchor& k )
        { return k.type == ItemType::ARC ? b.arcs[(size_t) k.index].width : b.tracks[(size_t) k.index].width; };

        for( bool first : { true, false } )
        {
            const Anchor& k = first ? aEnd.a : aEnd.b;
            Path&         line = first ? old.a : old.b;

            if( k.needsVia )
            {
                NewVia v;
                v.pos = snapNm( line.back() );
                v.size = req.viaSize;
                v.drill = req.viaDrill;
                v.net = k.net;
                R.vias.push_back( v );
                addTracks( line, k.layer, k.net, widthOf( k ) );
            }
            else
            {
                addTracks( line, req.layer, k.net, req.width );
            }
        }

        return fanOut( snapNm( old.a.back() ), snapNm( old.b.back() ), aTowards, pitch, viaReach, aFan );
    };

    // which way the stroke leaves an end: a little along it, not its first shaky points
    auto heading = [&]( bool aFromBack, const Pt& aMiddle )
    {
        const double far = std::max( 2.0, 4 * pitch );

        for( size_t i = 0; i < raw.size(); ++i )
        {
            const Pt& p = aFromBack ? raw[raw.size() - 1 - i] : raw[i];

            if( len( p - aMiddle ) >= far )
                return p - aMiddle;
        }

        return ( aFromBack ? raw.front() : raw.back() ) - aMiddle;
    };

    const Pt fromHeading = heading( false, ( start.a.pos + start.b.pos ) * 0.5 );
    const Pt toHeading = end.found ? heading( true, ( end.a.pos + end.b.pos ) * 0.5 ) : Pt();
    Fan      from, to;

    auto leaveBoth = [&]( double aFrom, double aTo )
    {
        R.tracks.clear();
        R.vias.clear();
        return leave( start, fromHeading * aFrom, from ) && ( !end.found || leave( end, toHeading * aTo, to ) );
    };

    auto giveUp = [&]( const char* aWhy )
    {
        R.message = aWhy;
        R.tracks.clear();
        R.vias.clear();
        return R;
    };

    if( !leaveBoth( 1, 1 ) )
        return giveUp( Tr( "There is no way out of here for a pair" ) );

    if( end.found && from.side == to.side )
    {
        // The nets lie the other way round at one end. Where the stroke runs along the two pads rather than
        // between them, either side of them will do.
        auto along = []( const PairEnd& e, const Pt& aHeading )
        { return std::fabs( dot( leftOf( unit( e.b.pos - e.a.pos ) ), unit( aHeading ) ) ); };

        double atStart = along( start, fromHeading ), atEnd = along( end, toHeading );
        bool   turnEnd = atEnd <= atStart;

        if( std::min( atStart, atEnd ) > 0.6 || !leaveBoth( turnEnd ? 1 : -1, turnEnd ? -1 : 1 )
            || from.side == to.side )
            return giveUp( Tr( "The two tracks would cross: come from the other side, or swap the two nets" ) );
    }

    // ---- the middle of the pair
    const double body = 2 * req.width + aGap;
    const Pt     first = from.centre + from.direction * pitch;
    const Pt     last = end.found ? to.centre + to.direction * pitch : raw.back();
    size_t       i0 = 0, i1 = raw.size();

    for( size_t i = 1; i < raw.size(); ++i )
    {
        if( len( raw[i] - first ) < len( raw[i0] - first ) )
            i0 = i;
    }

    if( end.found )
    {
        i1 = i0;

        for( size_t i = i0; i < raw.size(); ++i )
        {
            if( i1 == i0 || len( raw[i] - last ) < len( raw[i1] - last ) )
                i1 = i;
        }
    }

    Path stroke { first };

    for( size_t i = i0 + 1; i < i1; ++i )
        stroke.push_back( raw[i] );

    if( end.found || stroke.size() < 2 )
        stroke.push_back( last );

    auto count = [&]( const Path& p, int& aShorts, int& aClose )
    {
        std::vector<int> found;

        for( size_t i = 0; i + 1 < p.size(); ++i )
        {
            CuShape s = trackShape( p[i], p[i + 1], body, req.layer, net );
            BBox    box = s.box;
            box.minX -= farthest;
            box.minY -= farthest;
            box.maxX += farthest;
            box.maxY += farthest;
            idx.Query( req.layer, box, found );

            for( int id : found )
            {
                const CuShape& o = idx.Shapes()[(size_t) id];

                if( o.net == net || o.net == other )
                    continue;

                double d = ShapeDistance( s, o );

                if( d <= 0 )
                    ++aShorts;
                else if( d < rules.Between( s, o ) )
                    ++aClose;
            }
        }
    };

    const double tolerance = std::clamp( req.tolerance, 0.02, 5.0 );
    Path         centre, left, right;
    bool         together = false;

    // the middle with both ways out, and the two tracks beside it
    auto accept = [&]( Path aMiddle )
    {
        aMiddle.insert( aMiddle.begin(), from.centre );

        if( end.found )
            aMiddle.push_back( to.centre );

        simplify( aMiddle );

        if( aMiddle.size() < 2 )
            return false;

        cutCorners( aMiddle, 2 * pitch );
        simplify( aMiddle );

        Path l, r;

        if( !OffsetLine( aMiddle, pitch / 2, l ) || !OffsetLine( aMiddle, -pitch / 2, r ) )
            return false;

        centre = std::move( aMiddle );
        left = std::move( l );
        right = std::move( r );
        return true;
    };

    if( len( last - first ) < 1e-4 )
        together = accept( { first } );

    for( double t : { tolerance, 2 * tolerance, 4 * tolerance } )
    {
        if( !together )
            together = accept( FitStroke( stroke, t, { true, first, 0.0 }, { end.found, last, 0.0 }, body, count ) );
    }

    if( !together )
    {
        // the stroke cannot be followed this close to the ends: at most two bends between them, the one
        // that keeps clear of other copper and near the stroke
        double bestScore = 1e300;
        Path   best;

        for( const Pt& a : { from.direction, routingDirection( last - first ) } )
        {
            for( int half = 0; half <= 4; ++half )
            {
                // some way along a, then on as one track would be drawn
                Pt     start2 = first + a * ( std::max( dot( last - first, a ), 0.0 ) * half / 4 );
                Pt     d = last - start2;
                double ax = std::fabs( d.x ), ay = std::fabs( d.y ), diagonal = std::min( ax, ay );
                Pt     slant( d.x >= 0 ? diagonal : -diagonal, d.y >= 0 ? diagonal : -diagonal );

                for( const Pt& bend : { start2 + slant, last - slant } )
                {
                    Path line { first, start2, bend, last };
                    simplify( line );

                    if( !accept( line ) )
                        continue;

                    int shorts = 0, close = 0;
                    count( centre, shorts, close );
                    double score = 100.0 * shorts + 10.0 * close + 0.5 * (double) centre.size();

                    for( const Pt& p : stroke )
                    {
                        double off = 1e300;

                        for( size_t i = 0; i + 1 < centre.size(); ++i )
                            off = std::min( off, SegSegDistance( centre[i], centre[i + 1], p, p ) );

                        score += off / (double) stroke.size();
                    }

                    if( score < bestScore )
                    {
                        bestScore = score;
                        best = line;
                    }
                }
            }
        }

        together = !best.empty() && accept( best );
    }

    if( !together )
        return giveUp( Tr( "The stroke turns too sharply for a pair here" ) );

    // ---- both tracks from copper to copper
    std::vector<NewTrack> ends = R.tracks; // on the way to vias
    R.tracks.clear();

    auto whole = [&]( bool aFirst )
    {
        Path        line = aFirst ? from.a : from.b;
        const Path& side = aFirst == ( from.side > 0 ) ? left : right;
        line.insert( line.end(), side.begin(), side.end() );

        if( end.found )
        {
            const Path& in = aFirst ? to.a : to.b;
            line.insert( line.end(), in.rbegin(), in.rend() );
        }

        if( turned )
            std::reverse( line.begin(), line.end() );

        addTracks( line, req.layer, aFirst ? net : other, req.width );
    };

    whole( true );
    whole( false );
    R.start = start.a;
    R.end = end.a;

    if( turned )
        std::swap( R.start, R.end );

    std::vector<NewTrack> pairTracks = R.tracks;
    R.tracks.insert( R.tracks.end(), ends.begin(), ends.end() );

    // ---- push other nets' tracks aside: the pair does it as one wide track
    std::vector<char> moved( b.tracks.size(), 0 );
    std::string       shoveMessage;

    if( req.shove )
    {
        std::vector<NewTrack> wide;

        for( size_t i = 0; i + 1 < centre.size(); ++i )
        {
            NewTrack t;
            t.start = centre[i];
            t.end = centre[i + 1];
            t.width = body;
            t.layer = req.layer;
            t.net = net;
            wide.push_back( t );
        }

        for( const Path* p : { &from.a, &from.b, &to.a, &to.b } )
        {
            for( size_t i = 0; i + 1 < p->size(); ++i )
            {
                NewTrack t;
                t.start = ( *p )[i];
                t.end = ( *p )[i + 1];
                t.width = req.width;
                t.layer = req.layer;
                t.net = net;

                if( len( t.end - t.start ) > 1e-6 )
                    wide.push_back( t );
            }
        }

        std::vector<std::pair<ItemType, int>> skip;

        for( const Anchor* k : { &start.a, &start.b, &end.a, &end.b } )
        {
            if( k->type != ItemType::NONE )
                skip.push_back( { k->type, k->index } );
        }

        ShoveResult S = ShoveTracks( b, idx, req.layer, net, wide, R.vias, rules, skip );

        if( S.ok )
        {
            R.shoved = std::move( S.lines );

            for( const ShovedLine& l : R.shoved )
            {
                for( int t : l.tracks )
                    moved[(size_t) t] = 1;
            }
        }
        else
        {
            shoveMessage = S.message;
        }
    }

    MarkConflicts( b, idx, rules, aGap, moved, shoveMessage, R );

    // the two tracks themselves, where they leave copper that is close together or askew
    for( const NewTrack& t : R.tracks )
    {
        for( const NewTrack& o : R.tracks )
        {
            if( t.net != net || o.net != other || t.layer != o.layer )
                continue;

            CuShape s = trackShape( t.start, t.end, t.width, t.layer, t.net );
            CuShape q = trackShape( o.start, o.end, o.width, o.layer, o.net );
            double  d = ShapeDistance( s, q );

            if( d >= std::min( aGap, clearance ) - 1e-4 || R.conflicts.size() >= 64 )
                continue;

            RouteConflict c;
            c.net = other;
            c.shorts = d <= 0;
            c.pos = PrimNearPoint( s.prims.front(), q.prims.front() );
            R.shorts |= c.shorts;
            R.tooClose |= !c.shorts;
            R.conflicts.push_back( c );

            if( c.shorts && !R.blocked )
            {
                R.blocked = true;
                R.message = Tr( "The two tracks of the pair would touch" );
            }
        }
    }

    R.ok = true;
    return R;
}

} // namespace kp
