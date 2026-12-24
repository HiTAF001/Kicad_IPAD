/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */

#include "net_length.h"

#include "geom.h"
#include "tune.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace kp
{

namespace
{

double dist( const Pt& a, const Pt& b )
{
    return std::hypot( b.x - a.x, b.y - a.y );
}


/// Nanometres on both axes.
uint64_t key( const Pt& p )
{
    return ( (uint64_t) (uint32_t) (int32_t) std::llround( p.x * 1e6 ) << 32 )
           | (uint32_t) (int32_t) std::llround( p.y * 1e6 );
}


/// A track or an arc.
struct Line
{
    Pt     a, m, b;
    bool   arc = false;
    int    layer = -1;
    double length = 0.0;
};


/// One end of a line.
struct End
{
    int  line = -1;
    bool atB = false;
};


/// The lines of one layer with their ends, joined to ways where two of them meet.
struct LayerLines
{
    std::unordered_map<uint64_t, std::vector<End>> at;
    std::vector<End>                               loose;  ///< where a way begins or ends
    std::unordered_map<uint64_t, std::pair<End, End>> joints;

    /// Of three and more ends in one point two are one way, the others end there (which ones is
    /// chance in KiCad too).
    void Join()
    {
        for( const auto& [k, ends] : at )
        {
            const size_t joined = ends.size() > 1 ? 2 : 0;

            for( size_t i = 0; i + joined < ends.size(); ++i )
                loose.push_back( ends[i] );

            if( joined )
                joints[k] = { ends[ends.size() - 2], ends.back() };
        }
    }
};


/// A pad or via on a layer.
struct Land
{
    Pt                pos;
    std::vector<Prim> prims;

    bool Has( const Pt& p ) const
    {
        Prim point;
        point.a = p;
        point.Finish();

        return std::any_of( prims.begin(), prims.end(), [&]( const Prim& k ) { return PrimDistance( point, k ) <= 0; } );
    }
};


/// How much shorter a way that begins in a land gets when it is counted straight from the land's
/// edge to its middle.
double savedIn( const Land& aLand, const std::vector<Line>& aLines, const LayerLines& aLayer, const End& aFirst )
{
    if( aLines[(size_t) aFirst.line].arc )
        return 0.0; // KiCad leaves these as they are

    double way = 0.0;
    End    at = aFirst;
    Pt     last;

    for( size_t step = 0; step < aLines.size(); ++step )
    {
        const Line& l = aLines[(size_t) at.line];
        Path        points { at.atB ? l.b : l.a };

        if( l.arc )
            ArcToPoints( points, points[0], l.m, at.atB ? l.a : l.b, 0.005 );
        else
            points.push_back( at.atB ? l.a : l.b );

        for( size_t i = 0; i + 1 < points.size(); ++i )
        {
            const Pt p = points[i], q = points[i + 1];
            last = q;

            if( aLand.Has( q ) )
            {
                way += dist( p, q );
                continue;
            }

            // where it leaves
            double in = 0.0, out = 1.0;

            for( int k = 0; k < 40; ++k )
            {
                double t = ( in + out ) / 2;
                ( aLand.Has( Pt( p.x + ( q.x - p.x ) * t, p.y + ( q.y - p.y ) * t ) ) ? in : out ) = t;
            }

            last = Pt( p.x + ( q.x - p.x ) * in, p.y + ( q.y - p.y ) * in );
            return way + dist( p, last ) - dist( aLand.pos, last );
        }

        auto joint = aLayer.joints.find( key( last ) );

        if( joint == aLayer.joints.end() )
            break;

        const auto& [one, other] = joint->second;

        if( one.line == at.line && one.atB != at.atB )
            at = other;
        else if( other.line == at.line && other.atB != at.atB )
            at = one;
        else
            break;

        if( at.line == aFirst.line )
            break;
    }

    // the whole way lies in the land: once, from the end in the middle
    const Line& f = aLines[(size_t) aFirst.line];
    return key( aFirst.atB ? f.b : f.a ) == key( aLand.pos ) ? way - dist( aLand.pos, last ) : 0.0;
}

} // anonymous namespace


double ViaHeight( const Board& aBoard, int aLayerA, int aLayerB )
{
    const int count = (int) aBoard.copperStack.size();
    int       from = aBoard.layers[(size_t) aLayerA].copperOrder, to = aBoard.layers[(size_t) aLayerB].copperOrder;

    if( from == to || from < 0 || to < 0 )
        return 0.0;

    if( from > to )
        std::swap( from, to );

    double height = 0.0;
    int    copper = -1;

    for( const StackupLayer& l : aBoard.stackup.layers )
    {
        if( l.isCopper() )
            ++copper;

        if( copper < from || ( !l.isCopper() && !l.isDielectric() ) )
            continue;

        const bool half = l.isCopper() && ( copper == from || copper == to ) && copper > 0 && copper < count - 1;
        height += half ? l.thickness() / 2 : l.thickness();

        if( copper == to )
            break;
    }

    return height;
}


NetLength RoutedLength( const Board& aBoard, const NetItems& aItems, bool aViaHeight )
{
    NetLength         out;
    std::vector<Line> lines;

    for( int i : aItems.tracks )
    {
        const Track& t = aBoard.tracks[(size_t) i];
        lines.push_back( { t.start, Pt(), t.end, false, t.layer, dist( t.start, t.end ) } );
    }

    for( int i : aItems.arcs )
    {
        const ArcTrack& a = aBoard.arcs[(size_t) i];
        lines.push_back( { a.start, a.mid, a.end, true, a.layer, ArcTrackLength( a.start, a.mid, a.end ) } );
    }

    std::unordered_map<int, LayerLines>            layers;
    std::unordered_map<uint64_t, std::vector<int>> padsAt;

    for( size_t i = 0; i < lines.size(); ++i )
    {
        const Line& l = lines[i];
        out.tracks += l.length;

        for( bool atB : { false, true } )
        {
            uint64_t k = key( atB ? l.b : l.a );
            layers[l.layer].at[k].push_back( { (int) i, atB } );
        }
    }

    for( auto& entry : layers )
        entry.second.Join();

    auto endPoint = [&]( const End& e )
    {
        const Line& l = lines[(size_t) e.line];
        return e.atB ? l.b : l.a;
    };

    for( int i : aItems.pads )
    {
        const Pad& p = aBoard.pads[(size_t) i];
        out.padToDie += p.dieLength;
        padsAt[key( p.pos )].push_back( i );

        for( const auto& [layer, on] : layers )
        {
            if( !on.at.count( key( p.pos ) ) || std::find( p.layers.begin(), p.layers.end(), layer ) == p.layers.end() )
                continue;

            Land land;
            land.pos = p.pos;
            PadPrims( p, PadGeomOnLayer( aBoard, p, layer ), 0.0, land.prims );

            for( const End& e : on.loose )
            {
                if( key( endPoint( e ) ) == key( p.pos ) )
                    out.tracks -= savedIn( land, lines, on, e );
            }
        }
    }

    // ways that end anywhere on a via go on to its middle
    for( int i : aItems.vias )
    {
        const Via& v = aBoard.vias[(size_t) i];

        for( const auto& [layer, on] : layers )
        {
            double size = 0.0;

            if( !ViaOnLayer( aBoard, v, layer, &size ) )
                continue;

            for( const End& e : on.loose )
            {
                if( dist( endPoint( e ), v.pos ) >= size / 2 )
                    continue;

                Land land;
                land.pos = v.pos;
                land.prims.resize( 1 );
                land.prims[0].a = v.pos;
                land.prims[0].r = size / 2;
                land.prims[0].Finish();
                out.tracks -= savedIn( land, lines, on, e );
            }
        }
    }

    for( int i : aItems.vias )
    {
        const Via& v = aBoard.vias[(size_t) i];
        ++out.viaCount;

        if( !aViaHeight )
            continue;

        // the layers of the track ends on it
        int from = -1, to = -1, count = 0;

        auto order = [&]( int aLayer ) { return aBoard.layers[(size_t) aLayer].copperOrder; };

        for( const auto& [layer, on] : layers )
        {
            double size = 0.0;

            if( !ViaOnLayer( aBoard, v, layer, &size ) )
                continue;

            int here = 0;

            for( const Line& l : lines )
            {
                if( l.layer == layer )
                    here += ( dist( l.a, v.pos ) < size / 2 ) + ( dist( l.b, v.pos ) < size / 2 );
            }

            if( !here )
                continue;

            count += here;
            from = from < 0 || order( layer ) < order( from ) ? layer : from;
            to = to < 0 || order( layer ) > order( to ) ? layer : to;
        }

        if( !count )
            continue;

        if( count == 1 )
        {
            // one track: a stub, or a via in a pad of another layer
            auto pads = padsAt.find( key( v.pos ) );

            if( pads == padsAt.end() || pads->second.size() != 1 )
                continue;

            const Pad& p = aBoard.pads[(size_t) pads->second[0]];

            if( std::find( p.layers.begin(), p.layers.end(), from ) != p.layers.end() )
                continue;

            for( int l : p.layers )
            {
                if( order( l ) >= 0 )
                    to = l;
            }
        }

        out.vias += ViaHeight( aBoard, from, to );
    }

    return out;
}


NetLength RoutedLength( const Board& aBoard, int aNet, bool aViaHeight )
{
    NetItems items;

    auto collect = [&]( const auto& aFrom, std::vector<int>& aTo )
    {
        for( size_t i = 0; i < aFrom.size(); ++i )
        {
            if( aFrom[i].net == aNet )
                aTo.push_back( (int) i );
        }
    };

    collect( aBoard.tracks, items.tracks );
    collect( aBoard.arcs, items.arcs );
    collect( aBoard.vias, items.vias );
    collect( aBoard.pads, items.pads );
    return RoutedLength( aBoard, items, aViaHeight );
}

} // namespace kp
