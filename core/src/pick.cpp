/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */
#include "pick.h"
#include "custom_rules.h"
#include "i18n.h"
#include "impedance.h"

#include <unordered_map>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>

namespace kp
{

namespace
{

double distSeg( const Pt& p, const Pt& a, const Pt& b )
{
    double dx = b.x - a.x, dy = b.y - a.y;
    double l2 = dx * dx + dy * dy;
    double t = l2 > 0 ? ( ( p.x - a.x ) * dx + ( p.y - a.y ) * dy ) / l2 : 0.0;
    t = std::clamp( t, 0.0, 1.0 );
    return std::hypot( p.x - ( a.x + t * dx ), p.y - ( a.y + t * dy ) );
}

double distPath( const Pt& p, const Path& path, bool closed )
{
    double d = 1e300;

    for( size_t i = 0; i + 1 < path.size(); ++i )
        d = std::min( d, distSeg( p, path[i], path[i + 1] ) );

    if( closed && path.size() > 2 )
        d = std::min( d, distSeg( p, path.back(), path.front() ) );

    if( path.size() == 1 )
        d = std::hypot( p.x - path[0].x, p.y - path[0].y );

    return d;
}

bool inPoly( const Pt& p, const Path& poly )
{
    bool   inside = false;
    size_t n = poly.size();

    for( size_t i = 0, j = n - 1; i < n; j = i++ )
    {
        const Pt& a = poly[i];
        const Pt& b = poly[j];

        if( ( ( a.y > p.y ) != ( b.y > p.y ) )
            && ( p.x < ( b.x - a.x ) * ( p.y - a.y ) / ( b.y - a.y ) + a.x ) )
        {
            inside = !inside;
        }
    }

    return inside;
}

double polyArea( const Path& poly )
{
    double a = 0;
    size_t n = poly.size();

    for( size_t i = 0, j = n - 1; i < n; j = i++ )
        a += ( poly[j].x + poly[i].x ) * ( poly[j].y - poly[i].y );

    return std::fabs( a ) / 2;
}

double pathLength( const Path& p )
{
    double l = 0;

    for( size_t i = 0; i + 1 < p.size(); ++i )
        l += std::hypot( p[i + 1].x - p[i].x, p[i + 1].y - p[i].y );

    return l;
}

bool shapeHit( const Shape& s, const Pt& p, double tol )
{
    double hw = s.width / 2 + tol;

    switch( s.type )
    {
    case ShapeType::SEGMENT:
        return distSeg( p, s.start, s.end ) <= hw;

    case ShapeType::ARC:
    {
        Path pts;
        ArcToPoints( pts, s.start, s.mid, s.end, 0.01 );
        return distPath( p, pts, false ) <= hw;
    }

    case ShapeType::CIRCLE:
    {
        double r = std::hypot( s.end.x - s.start.x, s.end.y - s.start.y );
        double d = std::hypot( p.x - s.start.x, p.y - s.start.y );
        return s.filled ? d <= r + hw : std::fabs( d - r ) <= hw;
    }

    case ShapeType::RECT:
    {
        double x0 = std::min( s.start.x, s.end.x ), x1 = std::max( s.start.x, s.end.x );
        double y0 = std::min( s.start.y, s.end.y ), y1 = std::max( s.start.y, s.end.y );

        if( s.filled )
            return p.x >= x0 - hw && p.x <= x1 + hw && p.y >= y0 - hw && p.y <= y1 + hw;

        Path r = { Pt( x0, y0 ), Pt( x1, y0 ), Pt( x1, y1 ), Pt( x0, y1 ) };
        return distPath( p, r, true ) <= hw;
    }

    case ShapeType::POLY:
    case ShapeType::BEZIER:
        if( s.filled && s.poly.size() >= 3 && inPoly( p, s.poly ) )
            return true;

        return distPath( p, s.poly, true ) <= hw;
    }

    return false;
}

/// Is aPoint on pad aPad (default geometry), with tolerance?
bool padHit( const Pad& pad, const Pt& point, double tol )
{
    const PadGeom& g = pad.geom;
    Pt             q = RotatePt( point - pad.pos, -pad.angle ) - g.offset;
    double         sx = std::fabs( g.size.x ), sy = std::fabs( g.size.y );

    switch( g.shape )
    {
    case PadShape::CIRCLE:
        return std::hypot( q.x, q.y ) <= sx / 2 + tol;

    case PadShape::OVAL:
        if( sx >= sy )
            return distSeg( q, Pt( -( sx - sy ) / 2, 0 ), Pt( ( sx - sy ) / 2, 0 ) ) <= sy / 2 + tol;

        return distSeg( q, Pt( 0, -( sy - sx ) / 2 ), Pt( 0, ( sy - sx ) / 2 ) ) <= sx / 2 + tol;

    case PadShape::TRAPEZOID:
        sx += std::fabs( g.delta.y );
        sy += std::fabs( g.delta.x );
        [[fallthrough]];

    case PadShape::RECT:
    case PadShape::ROUNDRECT:
    case PadShape::CHAMFERED_RECT:
        return std::fabs( q.x ) <= sx / 2 + tol && std::fabs( q.y ) <= sy / 2 + tol;

    case PadShape::CUSTOM:
    {
        if( g.anchor == PadShape::RECT )
        {
            if( std::fabs( q.x ) <= sx / 2 + tol && std::fabs( q.y ) <= sy / 2 + tol )
                return true;
        }
        else if( std::hypot( q.x, q.y ) <= std::min( sx, sy ) / 2 + tol )
        {
            return true;
        }

        for( const Shape& prim : g.primitives )
        {
            Shape s = prim;

            if( s.type == ShapeType::POLY )
                s.filled = true;

            if( shapeHit( s, q, tol ) )
                return true;
        }

        return false;
    }
    }

    return false;
}

void shapeBounds( const Shape& s, BBox& b )
{
    double hw = s.width / 2;

    switch( s.type )
    {
    case ShapeType::CIRCLE:
        b.add( s.start, std::hypot( s.end.x - s.start.x, s.end.y - s.start.y ) + hw );
        break;

    case ShapeType::ARC:
    {
        Path p;
        ArcToPoints( p, s.start, s.mid, s.end, 0.01 );

        for( const Pt& q : p )
            b.add( q, hw );

        break;
    }

    case ShapeType::POLY:
    case ShapeType::BEZIER:
        for( const Pt& q : s.poly )
            b.add( q, hw );

        break;

    default:
        b.add( s.start, hw );
        b.add( s.end, hw );
    }
}

std::string num( double v, int maxDecimals = 3 )
{
    char buf[64];
    snprintf( buf, sizeof( buf ), "%.*f", maxDecimals, v );
    std::string s( buf );

    if( s.find( '.' ) != std::string::npos )
    {
        while( !s.empty() && s.back() == '0' )
            s.pop_back();

        if( !s.empty() && s.back() == '.' )
            s.pop_back();
    }

    if( s == "-0" )
        s = "0";

    return s;
}

std::string mm( double v ) { return num( v ) + " mm"; }

std::string xy( const Pt& p ) { return "X " + num( p.x ) + "   Y " + num( p.y ) + " mm"; }

std::string deg( double a )
{
    a = std::fmod( a, 360.0 );

    if( a < 0 )
        a += 360.0;

    return num( a, 1 ) + "°";
}

double arcLength( const ArcTrack& a )
{
    Path p;
    ArcToPoints( p, a.start, a.mid, a.end, 0.0005 );
    return pathLength( p );
}

struct Info
{
    std::string text;

    explicit Info( const std::string& aTitle ) :
            text( aTitle )
    {
    }

    /// Key from the code: translated.
    void add( const char* k, const std::string& v ) { addRaw( Tr( k ), v ); }

    /// Key from the file (e.g. a footprint field name): shown as is.
    void addRaw( const std::string& k, const std::string& v )
    {
        if( v.empty() )
            return;

        text += "\n" + k + "\t" + v;
    }
};

/// YH0: impedance and delay of a track of width aWidth and length aLength on copper layer aLayer,
/// from the board's stackup with the impedance sheet's closed forms (plain microstrip on an outer
/// layer, as KiCad's calculator; stripline inside). Nothing without a reference plane.
void addLineImpedance( Info& aInfo, const Board& b, int aLayer, double aWidth, double aLength )
{
    if( aLayer < 0 || aLayer >= (int) b.layers.size() || !( aWidth > 0.0 ) )
        return;

    const TraceGeometry g = TraceGeometryFor( b.stackup, b.layers[(size_t) aLayer].canonical );
    const double        freq = 1e9;    // the sheet's default
    LineImpedance       z;
    const char*         model = nullptr;

    if( g.kind == TraceGeometry::MICROSTRIP )
    {
        z = Microstrip( g.epsilonR, g.h, g.t, aWidth, freq );
        model = N_( "microstrip" );
    }
    else if( g.kind == TraceGeometry::STRIPLINE )
    {
        z = Stripline( g.epsilonR, g.h, g.t, aWidth, g.a, freq );
        model = N_( "stripline" );
    }

    if( !model || !( z.z0 > 0.0 ) || !std::isfinite( z.z0 ) )
        return;

    aInfo.add( "Impedance", num( z.z0, 1 ) + " Ω · " + Tr( model ) );
    aInfo.add( "Delay", num( z.delayPsPerCm * aLength / 10.0, 1 ) + " ps" );
}

std::string netName( const Board& b, int net );

/// YH1: the other net of a differential pair (KiCad's naming: _P/_N, +/-, P/N), when it exists.
void addDiffPair( Info& aInfo, const Board& b, int aNet )
{
    std::string base, other;

    if( aNet <= 0 || aNet >= (int) b.nets.size() || !DiffPairBase( b.nets[(size_t) aNet], base, other ) )
        return;

    for( size_t n = 1; n < b.nets.size(); ++n )
    {
        if( b.nets[n] == other )
        {
            aInfo.add( "Differential pair", netName( b, (int) n ) );
            return;
        }
    }
}

std::string netName( const Board& b, int net )
{
    if( net <= 0 || net >= (int) b.nets.size() || b.nets[(size_t) net].empty() )
        return Tr( "(no net)" );

    return DisplayNetName( b.nets[(size_t) net] );
}

std::string layerName( const Board& b, int l )
{
    if( l < 0 || l >= (int) b.layers.size() )
        return "?";

    const Layer& L = b.layers[(size_t) l];

    if( L.display.empty() || L.display == L.canonical )
        return L.canonical;

    return L.canonical + " (" + L.display + ")";
}

std::string layerList( const Board& b, const std::vector<int>& ls )
{
    int copper = 0;

    for( int l : ls )
    {
        if( l >= 0 && b.layers[(size_t) l].kind == LayerKind::COPPER )
            ++copper;
    }

    bool        allCopper = copper == (int) b.copperStack.size() && copper > 2;
    std::string out;

    if( allCopper )
        out = TrF( "All copper ({0})", { std::to_string( copper ) } );

    for( int l : ls )
    {
        if( l < 0 )
            continue;

        if( allCopper && b.layers[(size_t) l].kind == LayerKind::COPPER )
            continue;

        if( !out.empty() )
            out += ", ";

        out += b.layers[(size_t) l].canonical;
    }

    return out;
}

double netTrackLength( const Board& b, int net )
{
    double len = 0;

    for( const Track& t : b.tracks )
    {
        if( t.net == net )
            len += std::hypot( t.end.x - t.start.x, t.end.y - t.start.y );
    }

    for( const ArcTrack& a : b.arcs )
    {
        if( a.net == net )
            len += arcLength( a );
    }

    return len;
}

void viaSpan( const Board& b, const Via& v, int& oa, int& ob )
{
    oa = 0;
    ob = (int) b.copperStack.size() - 1;

    auto isCopper = [&]( int l ) { return l >= 0 && b.layers[(size_t) l].kind == LayerKind::COPPER; };

    if( isCopper( v.layerA ) && isCopper( v.layerB ) )
    {
        oa = b.layers[(size_t) v.layerA].copperOrder;
        ob = b.layers[(size_t) v.layerB].copperOrder;

        if( oa > ob )
            std::swap( oa, ob );
    }
}

} // anonymous namespace


bool PadContains( const Pad& aPad, const Pt& aPoint, double aTolerance )
{
    return padHit( aPad, aPoint, aTolerance );
}


double PointSegmentDistance( const Pt& aPoint, const Pt& aA, const Pt& aB )
{
    return distSeg( aPoint, aA, aB );
}


bool PointInPolygon( const Pt& aPoint, const Path& aPolygon )
{
    return aPolygon.size() >= 3 && inPoly( aPoint, aPolygon );
}


void Pick( const Board& b, const Mesh& m, const Pt& p, double tol, const PickFilter& f,
           std::vector<PickHit>& out )
{
    out.clear();

    auto order = [&]( int layer ) -> int
    {
        if( layer < 0 || layer >= (int) m.slots.size() )
            return 0;

        return f.flipped ? m.slots[(size_t) layer].sortBack : m.slots[(size_t) layer].sortFront;
    };

    // pads
    if( f.kindVisible( ItemKind::PAD ) )
    {
        for( size_t i = 0; i < b.pads.size(); ++i )
        {
            const Pad& pad = b.pads[i];
            int        best = -1, bestOrder = -1000000;

            for( int l : pad.layers )
            {
                if( f.layerVisible( l ) && order( l ) > bestOrder )
                {
                    best = l;
                    bestOrder = order( l );
                }
            }

            if( best < 0 || !padHit( pad, p, tol ) )
                continue;

            PickHit h;
            h.type = ItemType::PAD;
            h.index = (int) i;
            h.footprint = pad.footprint;
            h.net = pad.net;
            h.layer = best;
            h.priority = 0;
            h.layerOrder = bestOrder;
            h.size = pad.geom.size.x * pad.geom.size.y;
            out.push_back( h );
        }
    }

    // vias
    if( f.kindVisible( ItemKind::VIA ) )
    {
        for( size_t i = 0; i < b.vias.size(); ++i )
        {
            const Via& v = b.vias[i];

            if( std::hypot( p.x - v.pos.x, p.y - v.pos.y ) > v.size / 2 + tol )
                continue;

            int oa, ob;
            viaSpan( b, v, oa, ob );
            int best = -1, bestOrder = -1000000;

            for( int o = oa; o <= ob && o < (int) b.copperStack.size(); ++o )
            {
                int l = b.copperStack[(size_t) o];

                if( f.layerVisible( l ) && order( l ) > bestOrder )
                {
                    best = l;
                    bestOrder = order( l );
                }
            }

            if( best < 0 )
                continue;

            PickHit h;
            h.type = ItemType::VIA;
            h.index = (int) i;
            h.net = v.net;
            h.layer = best;
            h.priority = 0;
            h.layerOrder = bestOrder;
            h.size = v.size * v.size;
            out.push_back( h );
        }
    }

    // tracks
    if( f.kindVisible( ItemKind::TRACK ) )
    {
        for( size_t i = 0; i < b.tracks.size(); ++i )
        {
            const Track& t = b.tracks[i];

            if( !f.layerVisible( t.layer ) || distSeg( p, t.start, t.end ) > t.width / 2 + tol )
                continue;

            PickHit h;
            h.type = ItemType::TRACK;
            h.index = (int) i;
            h.net = t.net;
            h.layer = t.layer;
            h.priority = 1;
            h.layerOrder = order( t.layer );
            h.size = t.width;
            out.push_back( h );
        }

        for( size_t i = 0; i < b.arcs.size(); ++i )
        {
            const ArcTrack& a = b.arcs[i];

            if( !f.layerVisible( a.layer ) )
                continue;

            Path pts;
            ArcToPoints( pts, a.start, a.mid, a.end, 0.005 );

            if( distPath( p, pts, false ) > a.width / 2 + tol )
                continue;

            PickHit h;
            h.type = ItemType::ARC;
            h.index = (int) i;
            h.net = a.net;
            h.layer = a.layer;
            h.priority = 1;
            h.layerOrder = order( a.layer );
            h.size = a.width;
            out.push_back( h );
        }
    }

    // footprint children (texts, drawings) select their footprint
    std::vector<int> fpBest( b.footprints.size(), -1 );

    auto addFootprintHit = [&]( int fp, int layer, int priority )
    {
        if( fp < 0 || fp >= (int) b.footprints.size() )
            return;

        const Footprint& F = b.footprints[(size_t) fp];
        PickHit          h;
        h.type = ItemType::FOOTPRINT;
        h.index = fp;
        h.footprint = fp;
        h.layer = layer;
        h.priority = priority;
        h.layerOrder = order( layer );
        h.size = ( F.localBox.maxX - F.localBox.minX ) * ( F.localBox.maxY - F.localBox.minY );

        if( fpBest[(size_t) fp] >= 0 )
        {
            PickHit& old = out[(size_t) fpBest[(size_t) fp]];

            if( old.priority > h.priority
                || ( old.priority == h.priority && old.layerOrder < h.layerOrder ) )
            {
                old = h;
            }

            return;
        }

        fpBest[(size_t) fp] = (int) out.size();
        out.push_back( h );
    };

    // texts
    if( f.kindVisible( ItemKind::TEXT ) )
    {
        for( size_t i = 0; i < b.texts.size() && i < m.textBounds.size(); ++i )
        {
            const Text& t = b.texts[i];
            const BBox& bb = m.textBounds[i];

            if( !bb.valid() || !f.layerVisible( t.layer ) )
                continue;

            if( p.x < bb.minX - tol || p.x > bb.maxX + tol || p.y < bb.minY - tol || p.y > bb.maxY + tol )
                continue;

            if( t.footprint >= 0 && !b.footprintFile )
            {
                addFootprintHit( t.footprint, t.layer, 2 );
                continue;
            }

            PickHit h;
            h.type = ItemType::TEXT;
            h.index = (int) i;
            h.layer = t.layer;
            h.priority = 2;
            h.layerOrder = order( t.layer );
            h.size = ( bb.maxX - bb.minX ) * ( bb.maxY - bb.minY );
            out.push_back( h );
        }
    }

    // drawings
    if( f.kindVisible( ItemKind::GRAPHIC ) )
    {
        for( size_t i = 0; i < b.shapes.size(); ++i )
        {
            const Shape& s = b.shapes[i];

            if( s.clear || !f.layerVisible( s.layer ) || !shapeHit( s, p, tol ) )
                continue;

            if( s.footprint >= 0 && !b.footprintFile )
            {
                addFootprintHit( s.footprint, s.layer, 2 );
                continue;
            }

            BBox bb;
            shapeBounds( s, bb );

            PickHit h;
            h.type = ItemType::SHAPE;
            h.index = (int) i;
            h.layer = s.layer;
            h.priority = 3;
            h.layerOrder = order( s.layer );
            h.size = bb.valid() ? ( bb.maxX - bb.minX ) * ( bb.maxY - bb.minY ) : 0.0;
            out.push_back( h );
        }
    }

    // footprint bodies
    {
        bool sideVisible[2] = { false, false }; // [0] = front, [1] = back

        for( size_t l = 0; l < b.layers.size(); ++l )
        {
            const Layer& L = b.layers[l];

            if( L.side == 0 || !f.layerVisible( (int) l ) )
                continue;

            if( L.kind == LayerKind::COPPER || L.kind == LayerKind::SILK || L.kind == LayerKind::FAB
                || L.kind == LayerKind::COURTYARD )
            {
                sideVisible[L.side > 0 ? 0 : 1] = true;
            }
        }

        for( size_t i = 0; i < b.footprints.size() && !b.footprintFile; ++i )
        {
            const Footprint& F = b.footprints[i];

            if( !sideVisible[F.back ? 1 : 0] )
                continue;

            Pt          q = RotatePt( p - F.pos, -F.angle );
            const BBox& bb = F.localBox;

            if( q.x < bb.minX - tol || q.x > bb.maxX + tol || q.y < bb.minY - tol || q.y > bb.maxY + tol )
                continue;

            addFootprintHit( (int) i, F.layer, 4 );
        }
    }

    // zones
    if( f.kindVisible( ItemKind::ZONE ) )
    {
        for( size_t i = 0; i < b.zones.size(); ++i )
        {
            const Zone& z = b.zones[i];

            if( z.keepout )
                continue;

            for( const ZoneFill& fill : z.fills )
            {
                if( !f.layerVisible( fill.layer ) )
                    continue;

                bool hit = false;

                for( const Path& poly : fill.polys )
                {
                    if( inPoly( p, poly ) )
                    {
                        hit = true;
                        break;
                    }
                }

                if( !hit )
                    continue;

                PickHit h;
                h.type = ItemType::ZONE;
                h.index = (int) i;
                h.footprint = z.footprint;
                h.net = z.net;
                h.layer = fill.layer;
                h.priority = 5;
                h.layerOrder = order( fill.layer );
                out.push_back( h );
                break;
            }
        }
    }

    std::stable_sort( out.begin(), out.end(),
                      []( const PickHit& a, const PickHit& c )
                      {
                          if( a.priority != c.priority )
                              return a.priority < c.priority;

                          if( a.layerOrder != c.layerOrder )
                              return a.layerOrder > c.layerOrder;

                          return a.size < c.size;
                      } );
}


bool Snap( const Board& b, const Pt& p, double tol, const PickFilter& f, Pt& outPt )
{
    double best = 1e300;
    bool   found = false;

    for( const Pad& pad : b.pads )
    {
        bool visible = false;

        for( int l : pad.layers )
            visible = visible || f.layerVisible( l );

        if( !visible )
            continue;

        Pt     c = pad.pos + RotatePt( pad.geom.offset, pad.angle );
        double d = std::hypot( p.x - c.x, p.y - c.y );

        if( ( d <= tol || padHit( pad, p, 0 ) ) && d < best )
        {
            best = d;
            outPt = c;
            found = true;
        }
    }

    for( const Via& v : b.vias )
    {
        double d = std::hypot( p.x - v.pos.x, p.y - v.pos.y );

        if( d <= std::max( tol, v.size / 2 ) && d < best )
        {
            best = d;
            outPt = v.pos;
            found = true;
        }
    }

    return found;
}


std::string ItemInfo( const Board& b, const Mesh& m, ItemType type, int idx )
{
    switch( type )
    {
    case ItemType::PAD:
    {
        if( idx < 0 || idx >= (int) b.pads.size() )
            break;

        const Pad&  p = b.pads[(size_t) idx];
        std::string ref;
        std::string fpLine;

        if( p.footprint >= 0 )
        {
            const Footprint& F = b.footprints[(size_t) p.footprint];
            ref = F.reference;
            fpLine = F.value.empty() ? F.reference : F.reference + " (" + F.value + ")";
        }

        if( p.footprint < 0 && p.number.empty() && b.generator == "gerber" )
        {
            // a hit from a drill file
            Info info( p.attr == PadAttr::NPTH ? Tr( "Drill hole (non-plated)" ) : Tr( "Drill hole (plated)" ) );

            if( p.drillOval && std::fabs( p.drill.x - p.drill.y ) > 1e-9 )
                info.add( "Hole", TrF( "oval {0}", { num( p.drill.x ) + " × " + num( p.drill.y ) + " mm" } ) );
            else
                info.add( "Hole", "Ø " + mm( p.drill.x ) );

            info.add( "Position", xy( p.pos ) );
            return info.text;
        }

        std::string title = TrF( "Pad {0}", { ref.empty() ? p.number : ref + "-" + p.number } );
        Info        info( title );
        info.add( "Footprint", fpLine );
        info.add( "Net", netName( b, p.net ) );
        info.add( "Pin function", p.pinFunction );
        info.add( "Pin type", p.pinType );

        const char* attr = p.attr == PadAttr::SMD    ? "SMD"
                           : p.attr == PadAttr::PTH  ? N_( "Through-hole (plated)" )
                           : p.attr == PadAttr::NPTH ? N_( "Through-hole (non-plated)" )
                                                     : N_( "Edge connector" );
        info.add( "Type", Tr( attr ) );

        const char* shape = N_( "Circle" );

        switch( p.geom.shape )
        {
        case PadShape::CIRCLE: shape = N_( "Circle" ); break;
        case PadShape::RECT: shape = N_( "Rectangle" ); break;
        case PadShape::OVAL: shape = N_( "Oval" ); break;
        case PadShape::TRAPEZOID: shape = N_( "Trapezoid" ); break;
        case PadShape::ROUNDRECT: shape = N_( "Rounded rectangle" ); break;
        case PadShape::CHAMFERED_RECT: shape = N_( "Chamfered rectangle" ); break;
        case PadShape::CUSTOM: shape = N_( "Custom shape" ); break;
        }

        info.add( "Shape", Tr( shape ) );
        info.add( "Size", num( p.geom.size.x ) + " × " + num( p.geom.size.y ) + " mm" );

        if( p.drill.x > 0 )
        {
            if( p.drillOval && std::fabs( p.drill.x - p.drill.y ) > 1e-9 )
                info.add( "Hole", TrF( "oval {0}", { num( p.drill.x ) + " × " + num( p.drill.y ) + " mm" } ) );
            else
                info.add( "Hole", "Ø " + mm( p.drill.x ) );
        }

        info.add( "Angle", deg( p.angle ) );
        info.add( "Position", xy( p.pos ) );
        info.add( "Layers", layerList( b, p.layers ) );
        return info.text;
    }

    case ItemType::VIA:
    {
        if( idx < 0 || idx >= (int) b.vias.size() )
            break;

        const Via&  v = b.vias[(size_t) idx];
        const char* kind = v.type == ViaType::BLIND    ? N_( "Blind" )
                           : v.type == ViaType::BURIED ? N_( "Buried" )
                           : v.type == ViaType::MICRO  ? N_( "Micro" )
                                                       : N_( "Through" );
        Info info( Tr( "Via" ) );
        info.add( "Net", netName( b, v.net ) );
        addDiffPair( info, b, v.net );
        info.add( "Type", Tr( kind ) );
        info.add( "Diameter", mm( v.size ) );
        info.add( "Hole", "Ø " + mm( v.drill ) );
        info.add( "Annular ring", mm( ( v.size - v.drill ) / 2 ) );

        int oa, ob;
        viaSpan( b, v, oa, ob );

        if( !b.copperStack.empty() )
        {
            info.add( "Layers", b.layers[(size_t) b.copperStack[(size_t) oa]].canonical + " → "
                                           + b.layers[(size_t) b.copperStack[(size_t) ob]].canonical );
        }

        info.add( "Position", xy( v.pos ) );
        return info.text;
    }

    case ItemType::TRACK:
    {
        if( idx < 0 || idx >= (int) b.tracks.size() )
            break;

        const Track& t = b.tracks[(size_t) idx];
        Info         info( Tr( "Track" ) );
        info.add( "Net", netName( b, t.net ) );
        addDiffPair( info, b, t.net );
        info.add( "Layer", layerName( b, t.layer ) );
        info.add( "Width", mm( t.width ) );
        info.add( "Length", mm( std::hypot( t.end.x - t.start.x, t.end.y - t.start.y ) ) );
        addLineImpedance( info, b, t.layer, t.width, std::hypot( t.end.x - t.start.x, t.end.y - t.start.y ) );

        if( t.net > 0 )
            info.add( "Net track length", mm( netTrackLength( b, t.net ) ) );

        info.add( "Start", xy( t.start ) );
        info.add( "End", xy( t.end ) );
        return info.text;
    }

    case ItemType::ARC:
    {
        if( idx < 0 || idx >= (int) b.arcs.size() )
            break;

        const ArcTrack& a = b.arcs[(size_t) idx];
        Info            info( Tr( "Arc track" ) );
        info.add( "Net", netName( b, a.net ) );
        addDiffPair( info, b, a.net );
        info.add( "Layer", layerName( b, a.layer ) );
        info.add( "Width", mm( a.width ) );
        info.add( "Length", mm( arcLength( a ) ) );
        addLineImpedance( info, b, a.layer, a.width, arcLength( a ) );

        if( a.net > 0 )
            info.add( "Net track length", mm( netTrackLength( b, a.net ) ) );

        info.add( "Start", xy( a.start ) );
        info.add( "End", xy( a.end ) );
        return info.text;
    }

    case ItemType::FOOTPRINT:
    {
        if( idx < 0 || idx >= (int) b.footprints.size() )
            break;

        const Footprint& F = b.footprints[(size_t) idx];
        Info             info( F.reference.empty() ? Tr( "Footprint" ) : F.reference );
        info.add( "Value", F.value );
        info.add( "Library", F.libId );
        info.add( "Side", Tr( F.back ? N_( "Back (B)" ) : N_( "Front (F)" ) ) );
        info.add( "Position", xy( F.pos ) );
        info.add( "Angle", deg( F.angle ) );
        info.add( "Pads", std::to_string( F.padCount ) );
        info.add( "Size", num( F.localBox.maxX - F.localBox.minX ) + " × "
                                   + num( F.localBox.maxY - F.localBox.minY ) + " mm" );

        std::string attrs;

        for( const std::string& a : F.attrs )
        {
            std::string t = a == "smd"                      ? "SMD"
                            : a == "through_hole"           ? Tr( "Through-hole" )
                            : a == "board_only"             ? Tr( "Board only" )
                            : a == "exclude_from_pos_files" ? Tr( "Not in position files" )
                            : a == "exclude_from_bom"       ? Tr( "Not in BOM" )
                            : a == "dnp"                    ? Tr( "Do not populate (DNP)" )
                            : a == "allow_missing_courtyard" ? Tr( "Courtyard not required" )
                            : a == "allow_soldermask_bridges" ? Tr( "Solder mask bridges allowed" )
                            : a == "virtual"                ? Tr( "Virtual" )
                                                            : a;

            attrs += ( attrs.empty() ? "" : ", " ) + t;
        }

        info.add( "Attributes", attrs );

        // remaining fields, alphabetically
        std::set<std::string> keys;

        for( const auto& [k, v] : F.fields )
        {
            if( v.empty() || v == "~" || k == "Reference" || k == "Value" || k == "Footprint"
                || k.rfind( "ki_", 0 ) == 0 )
            {
                continue;
            }

            keys.insert( k );
        }

        for( const std::string& k : keys )
        {
            std::string label = k == "Datasheet" ? Tr( "Datasheet" ) : k == "Description" ? Tr( "Description" ) : k;
            info.addRaw( label, F.fields.at( k ) );
        }

        return info.text;
    }

    case ItemType::ZONE:
    {
        if( idx < 0 || idx >= (int) b.zones.size() )
            break;

        const Zone& z = b.zones[(size_t) idx];
        Info        info( z.name.empty() ? std::string( Tr( "Copper zone" ) ) : TrF( "Copper zone: {0}", { z.name } ) );
        info.add( "Net", netName( b, z.net ) );
        info.add( "Layers", layerList( b, z.layers ) );

        double area = 0;

        for( const ZoneFill& f : z.fills )
        {
            for( const Path& poly : f.polys )
                area += polyArea( poly );
        }

        if( area > 0 )
            info.add( "Filled area", num( area, 1 ) + " mm²" );

        info.add( "Outline corners", std::to_string( z.outline.size() ) );

        if( z.minThickness > 0 )
            info.add( "Min. thickness", mm( z.minThickness ) );

        return info.text;
    }

    case ItemType::SHAPE:
    {
        if( idx < 0 || idx >= (int) b.shapes.size() )
            break;

        const Shape& s = b.shapes[(size_t) idx];
        const char*  kind = s.type == ShapeType::SEGMENT  ? N_( "Line" )
                            : s.type == ShapeType::ARC    ? N_( "Arc" )
                            : s.type == ShapeType::CIRCLE ? N_( "Circle" )
                            : s.type == ShapeType::RECT   ? N_( "Rectangle" )
                                                          : N_( "Polygon" );
        Info info( TrF( "Graphic: {0}", { Tr( kind ) } ) );
        info.add( "Layer", layerName( b, s.layer ) );
        info.add( "Thickness", mm( s.width ) );

        switch( s.type )
        {
        case ShapeType::SEGMENT:
            info.add( "Length", mm( std::hypot( s.end.x - s.start.x, s.end.y - s.start.y ) ) );
            info.add( "Start", xy( s.start ) );
            info.add( "End", xy( s.end ) );
            break;

        case ShapeType::ARC:
        {
            Path pts;
            ArcToPoints( pts, s.start, s.mid, s.end, 0.0005 );
            info.add( "Length", mm( pathLength( pts ) ) );
            break;
        }

        case ShapeType::CIRCLE:
            info.add( "Center", xy( s.start ) );
            info.add( "Radius", mm( std::hypot( s.end.x - s.start.x, s.end.y - s.start.y ) ) );
            break;

        case ShapeType::RECT:
            info.add( "Size", num( std::fabs( s.end.x - s.start.x ) ) + " × "
                                       + num( std::fabs( s.end.y - s.start.y ) ) + " mm" );
            break;

        default:
            info.add( "Corners", std::to_string( s.poly.size() ) );
        }

        info.add( "Fill", Tr( s.filled ? N_( "Yes" ) : N_( "No" ) ) );
        return info.text;
    }

    case ItemType::TEXT:
    {
        if( idx < 0 || idx >= (int) b.texts.size() )
            break;

        const Text& t = b.texts[(size_t) idx];
        Info        info( Tr( "Text" ) );
        info.add( "Content", b.ResolveText( t.text, t.footprint, t.layer ) );
        info.add( "Layer", layerName( b, t.layer ) );
        info.add( "Size", num( t.sizeX ) + " × " + num( t.sizeY ) + " mm" );
        info.add( "Thickness", mm( t.thickness ) );
        info.add( "Angle", deg( t.angle ) );

        if( t.mirror )
            info.add( "Mirrored", Tr( "Yes" ) );

        if( !t.renderCache.empty() )
            info.add( "Font", "TrueType" );

        return info.text;
    }

    default:
        break;
    }

    (void) m;
    return std::string();
}


std::string NetInfo( const Board& b, int net )
{
    if( net <= 0 || net >= (int) b.nets.size() )
        return std::string();

    int                   pads = 0, vias = 0, tracks = 0, zones = 0;
    std::set<std::string> refs;

    for( const Pad& p : b.pads )
    {
        if( p.net != net )
            continue;

        ++pads;

        if( p.footprint >= 0 && !b.footprints[(size_t) p.footprint].reference.empty() )
            refs.insert( b.footprints[(size_t) p.footprint].reference );
    }

    for( const Via& v : b.vias )
        vias += v.net == net;

    for( const Track& t : b.tracks )
        tracks += t.net == net;

    for( const ArcTrack& a : b.arcs )
        tracks += a.net == net;

    for( const Zone& z : b.zones )
        zones += ( z.net == net && !z.keepout );

    Info info( b.nets[(size_t) net] );
    info.add( "Pads", std::to_string( pads ) );
    info.add( "Vias", std::to_string( vias ) );
    info.add( "Tracks", std::to_string( tracks ) );
    info.add( "Total track length", mm( netTrackLength( b, net ) ) );

    if( zones )
        info.add( "Copper zones", std::to_string( zones ) );

    std::string list;
    int         n = 0;

    for( const std::string& r : refs )
    {
        if( n++ == 24 )
        {
            list += ", …";
            break;
        }

        list += ( list.empty() ? "" : ", " ) + r;
    }

    info.add( "Components", list );
    return info.text;
}


BBox ItemBounds( const Board& b, const Mesh& m, ItemType type, int idx )
{
    BBox bb;

    switch( type )
    {
    case ItemType::PAD:
        if( idx >= 0 && idx < (int) b.pads.size() )
        {
            const Pad& p = b.pads[(size_t) idx];
            bb.add( p.pos + RotatePt( p.geom.offset, p.angle ), std::max( p.geom.size.x, p.geom.size.y ) / 2 );
        }

        break;

    case ItemType::VIA:
        if( idx >= 0 && idx < (int) b.vias.size() )
            bb.add( b.vias[(size_t) idx].pos, b.vias[(size_t) idx].size / 2 );

        break;

    case ItemType::TRACK:
        if( idx >= 0 && idx < (int) b.tracks.size() )
        {
            const Track& t = b.tracks[(size_t) idx];
            bb.add( t.start, t.width / 2 );
            bb.add( t.end, t.width / 2 );
        }

        break;

    case ItemType::ARC:
        if( idx >= 0 && idx < (int) b.arcs.size() )
        {
            const ArcTrack& a = b.arcs[(size_t) idx];
            Path            pts;
            ArcToPoints( pts, a.start, a.mid, a.end, 0.01 );

            for( const Pt& q : pts )
                bb.add( q, a.width / 2 );
        }

        break;

    case ItemType::FOOTPRINT:
        if( idx >= 0 && idx < (int) b.footprints.size() )
        {
            const Footprint& F = b.footprints[(size_t) idx];
            const BBox&      L = F.localBox;

            for( const Pt& c : { Pt( L.minX, L.minY ), Pt( L.maxX, L.minY ), Pt( L.maxX, L.maxY ),
                                 Pt( L.minX, L.maxY ) } )
            {
                bb.add( RotatePt( c, F.angle ) + F.pos );
            }
        }

        break;

    case ItemType::ZONE:
        if( idx >= 0 && idx < (int) b.zones.size() )
        {
            for( const Pt& q : b.zones[(size_t) idx].outline )
                bb.add( q );
        }

        break;

    case ItemType::SHAPE:
        if( idx >= 0 && idx < (int) b.shapes.size() )
            shapeBounds( b.shapes[(size_t) idx], bb );

        break;

    case ItemType::TEXT:
        if( idx >= 0 && idx < (int) m.textBounds.size() )
            bb = m.textBounds[(size_t) idx];

        break;

    default:
        break;
    }

    return bb;
}


BBox NetBounds( const Board& b, int net )
{
    BBox bb;

    if( net <= 0 )
        return bb;

    for( const Track& t : b.tracks )
    {
        if( t.net == net )
        {
            bb.add( t.start, t.width / 2 );
            bb.add( t.end, t.width / 2 );
        }
    }

    for( const ArcTrack& a : b.arcs )
    {
        if( a.net == net )
        {
            bb.add( a.start, a.width / 2 );
            bb.add( a.mid, a.width / 2 );
            bb.add( a.end, a.width / 2 );
        }
    }

    for( const Via& v : b.vias )
    {
        if( v.net == net )
            bb.add( v.pos, v.size / 2 );
    }

    for( const Pad& p : b.pads )
    {
        if( p.net == net )
            bb.add( p.pos, std::max( p.geom.size.x, p.geom.size.y ) / 2 );
    }

    for( const Zone& z : b.zones )
    {
        if( z.net == net && !z.keepout )
        {
            for( const Pt& q : z.outline )
                bb.add( q );
        }
    }

    return bb;
}


void HighlightRanges( const Board& b, const Mesh& m, ItemType type, int idx, bool wholeNet, int net,
                      std::vector<ItemRange>& out )
{
    out.clear();

    auto addItem = [&]( ItemType t, size_t i )
    {
        if( (size_t) t >= m.offsets.size() )
            return;

        const std::vector<uint32_t>& off = m.offsets[(size_t) t];

        if( i + 1 >= off.size() )
            return;

        for( uint32_t k = off[i]; k < off[i + 1] && k < m.ranges.size(); ++k )
            out.push_back( m.ranges[k] );
    };

    if( wholeNet && net > 0 )
    {
        for( size_t i = 0; i < b.tracks.size(); ++i )
        {
            if( b.tracks[i].net == net )
                addItem( ItemType::TRACK, i );
        }

        for( size_t i = 0; i < b.arcs.size(); ++i )
        {
            if( b.arcs[i].net == net )
                addItem( ItemType::ARC, i );
        }

        for( size_t i = 0; i < b.vias.size(); ++i )
        {
            if( b.vias[i].net == net )
                addItem( ItemType::VIA, i );
        }

        for( size_t i = 0; i < b.pads.size(); ++i )
        {
            if( b.pads[i].net == net )
                addItem( ItemType::PAD, i );
        }

        for( size_t i = 0; i < b.zones.size(); ++i )
        {
            if( b.zones[i].net == net )
                addItem( ItemType::ZONE, i );
        }
    }
    else if( type == ItemType::FOOTPRINT )
    {
        for( size_t i = 0; i < b.pads.size(); ++i )
        {
            if( b.pads[i].footprint == idx )
                addItem( ItemType::PAD, i );
        }

        for( size_t i = 0; i < b.shapes.size(); ++i )
        {
            if( b.shapes[i].footprint == idx )
                addItem( ItemType::SHAPE, i );
        }

        for( size_t i = 0; i < b.texts.size(); ++i )
        {
            if( b.texts[i].footprint == idx )
                addItem( ItemType::TEXT, i );
        }

        for( size_t i = 0; i < b.zones.size(); ++i )
        {
            if( b.zones[i].footprint == idx )
                addItem( ItemType::ZONE, i );
        }
    }
    else if( type != ItemType::NONE && idx >= 0 )
    {
        addItem( type, (size_t) idx );
    }

    // merge neighbouring ranges of the same slot/kind (fewer draw calls)
    std::sort( out.begin(), out.end(),
               []( const ItemRange& a, const ItemRange& c ) { return a.start < c.start; } );

    std::vector<ItemRange> merged;
    merged.reserve( out.size() );

    for( const ItemRange& r : out )
    {
        if( !merged.empty() && merged.back().slot == r.slot && merged.back().kind == r.kind
            && merged.back().start + merged.back().count == r.start )
        {
            merged.back().count += r.count;
        }
        else
        {
            merged.push_back( r );
        }
    }

    out.swap( merged );
}


namespace
{

bool inRect( const Pt& p, const BBox& r )
{
    return p.x >= r.minX && p.x <= r.maxX && p.y >= r.minY && p.y <= r.maxY;
}

bool boxInside( const BBox& aBox, const BBox& r )
{
    return aBox.valid() && aBox.minX >= r.minX && aBox.maxX <= r.maxX && aBox.minY >= r.minY && aBox.maxY <= r.maxY;
}

bool boxTouches( const BBox& aBox, const BBox& r )
{
    return aBox.valid() && aBox.minX <= r.maxX && aBox.maxX >= r.minX && aBox.minY <= r.maxY && aBox.maxY >= r.minY;
}

/// Whether segment a-b has a point in the rectangle (Liang-Barsky clipping).
bool segmentTouches( const Pt& a, const Pt& b, const BBox& r )
{
    double t0 = 0.0, t1 = 1.0;
    const double dx = b.x - a.x, dy = b.y - a.y;
    const double p[4] = { -dx, dx, -dy, dy };
    const double q[4] = { a.x - r.minX, r.maxX - a.x, a.y - r.minY, r.maxY - a.y };

    for( int i = 0; i < 4; ++i )
    {
        if( std::fabs( p[i] ) < 1e-15 )
        {
            if( q[i] < 0 )
                return false;

            continue;
        }

        double t = q[i] / p[i];

        if( p[i] < 0 )
            t0 = std::max( t0, t );
        else
            t1 = std::min( t1, t );

        if( t0 > t1 )
            return false;
    }

    return true;
}

bool pathTouches( const Path& aPath, bool aClosed, const BBox& r )
{
    for( size_t i = 0; i + 1 < aPath.size(); ++i )
    {
        if( segmentTouches( aPath[i], aPath[i + 1], r ) )
            return true;
    }

    return aClosed && aPath.size() > 2 && segmentTouches( aPath.back(), aPath.front(), r );
}

/// A filled area touches the rectangle: an edge crosses it, or it covers the rectangle.
bool areaTouches( const Path& aPoly, const BBox& r )
{
    return pathTouches( aPoly, true, r ) || inPoly( Pt( r.minX, r.minY ), aPoly );
}

bool shapeTouches( const Shape& s, const BBox& r )
{
    switch( s.type )
    {
    case ShapeType::SEGMENT:
        return segmentTouches( s.start, s.end, r );

    case ShapeType::RECT:
    {
        Path box { s.start, Pt( s.end.x, s.start.y ), s.end, Pt( s.start.x, s.end.y ) };
        return s.filled ? areaTouches( box, r ) : pathTouches( box, true, r );
    }

    case ShapeType::CIRCLE:
    {
        const double radius = std::hypot( s.end.x - s.start.x, s.end.y - s.start.y );
        const double nx = std::clamp( s.start.x, r.minX, r.maxX ), ny = std::clamp( s.start.y, r.minY, r.maxY );
        const double nearest = std::hypot( nx - s.start.x, ny - s.start.y );
        const double fx = std::max( std::fabs( r.minX - s.start.x ), std::fabs( r.maxX - s.start.x ) );
        const double fy = std::max( std::fabs( r.minY - s.start.y ), std::fabs( r.maxY - s.start.y ) );
        return nearest <= radius && ( s.filled || std::hypot( fx, fy ) >= radius );
    }

    case ShapeType::ARC:
    {
        Path pts;
        ArcToPoints( pts, s.start, s.mid, s.end, 0.005 );
        return pathTouches( pts, false, r );
    }

    case ShapeType::POLY:
        return s.filled ? areaTouches( s.poly, r ) : pathTouches( s.poly, true, r );

    default:
    {
        BBox bb;
        shapeBounds( s, bb );
        return boxTouches( bb, r );
    }
    }
}

/// The four corners of a footprint's outline box, on the board.
Path footprintCorners( const Footprint& F )
{
    const BBox& bb = F.localBox;
    Path        out;

    for( const Pt& q : { Pt( bb.minX, bb.minY ), Pt( bb.maxX, bb.minY ), Pt( bb.maxX, bb.maxY ), Pt( bb.minX, bb.maxY ) } )
        out.push_back( F.pos + RotatePt( q, F.angle ) );

    return out;
}

} // anonymous namespace


void PickRect( const Board& b, const Mesh& m, const BBox& r, bool aInside, const PickFilter& f,
               std::vector<PickHit>& out )
{
    out.clear();

    auto add = [&]( ItemType aType, int aIndex, int aFootprint, int aNet, int aLayer )
    {
        PickHit h;
        h.type = aType;
        h.index = aIndex;
        h.footprint = aFootprint;
        h.net = aNet;
        h.layer = aLayer;
        out.push_back( h );
    };

    // footprints, whole (as Pick, only when a layer of their side is shown)
    {
        bool sideVisible[2] = { false, false };

        for( size_t l = 0; l < b.layers.size(); ++l )
        {
            const Layer& L = b.layers[l];

            if( L.side == 0 || !f.layerVisible( (int) l ) )
                continue;

            if( L.kind == LayerKind::COPPER || L.kind == LayerKind::SILK || L.kind == LayerKind::FAB
                || L.kind == LayerKind::COURTYARD )
            {
                sideVisible[L.side > 0 ? 0 : 1] = true;
            }
        }

        for( size_t i = 0; i < b.footprints.size() && !b.footprintFile; ++i )
        {
            const Footprint& F = b.footprints[i];

            if( !sideVisible[F.back ? 1 : 0] || !F.localBox.valid() )
                continue;

            Path corners = footprintCorners( F );
            BBox bb;

            for( const Pt& c : corners )
                bb.add( c );

            if( aInside ? boxInside( bb, r ) : areaTouches( corners, r ) )
                add( ItemType::FOOTPRINT, (int) i, (int) i, 0, F.layer );
        }
    }

    // the pads of a footprint's own file
    if( b.footprintFile && f.kindVisible( ItemKind::PAD ) )
    {
        for( size_t i = 0; i < b.pads.size(); ++i )
        {
            const Pad& pad = b.pads[i];
            bool       shown = false;

            for( int l : pad.layers )
                shown = shown || f.layerVisible( l );

            const BBox bb = ItemBounds( b, m, ItemType::PAD, (int) i );

            if( shown && bb.valid() && ( aInside ? boxInside( bb, r ) : boxTouches( bb, r ) ) )
                add( ItemType::PAD, (int) i, pad.footprint, pad.net, pad.layers.empty() ? -1 : pad.layers[0] );
        }
    }

    if( f.kindVisible( ItemKind::VIA ) )
    {
        for( size_t i = 0; i < b.vias.size(); ++i )
        {
            const Via& v = b.vias[i];
            BBox       bb;
            bb.add( v.pos, v.size / 2 );
            const double nx = std::clamp( v.pos.x, r.minX, r.maxX ), ny = std::clamp( v.pos.y, r.minY, r.maxY );
            bool hit = aInside ? boxInside( bb, r ) : std::hypot( nx - v.pos.x, ny - v.pos.y ) <= v.size / 2;

            if( hit && ( f.layerVisible( v.layerA ) || f.layerVisible( v.layerB ) ) )
                add( ItemType::VIA, (int) i, -1, v.net, v.layerA );
        }
    }

    if( f.kindVisible( ItemKind::TRACK ) )
    {
        for( size_t i = 0; i < b.tracks.size(); ++i )
        {
            const Track& t = b.tracks[i];

            if( !f.layerVisible( t.layer ) )
                continue;

            if( aInside ? inRect( t.start, r ) && inRect( t.end, r ) : segmentTouches( t.start, t.end, r ) )
                add( ItemType::TRACK, (int) i, -1, t.net, t.layer );
        }

        for( size_t i = 0; i < b.arcs.size(); ++i )
        {
            const ArcTrack& a = b.arcs[i];

            if( !f.layerVisible( a.layer ) )
                continue;

            Path pts;
            ArcToPoints( pts, a.start, a.mid, a.end, 0.005 );
            BBox bb;

            for( const Pt& p : pts )
                bb.add( p );

            if( aInside ? boxInside( bb, r ) : pathTouches( pts, false, r ) )
                add( ItemType::ARC, (int) i, -1, a.net, a.layer );
        }
    }

    if( f.kindVisible( ItemKind::TEXT ) )
    {
        // a dimension is one item in KiCad (its text stands for it here). KiCad tests it by its
        // bounding box: the lines and arrows with the text's box as if the text were not turned
        std::unordered_map<int, std::vector<size_t>> dimension;

        for( size_t i = 0; i < b.shapes.size(); ++i )
        {
            const Shape& s = b.shapes[i];

            if( s.decoration && s.footprint < 0 && s.docItem >= 0 )
                dimension[s.docItem].push_back( i );
        }

        for( size_t i = 0; i < b.texts.size() && i < m.textBounds.size(); ++i )
        {
            const Text& t = b.texts[i];
            BBox        bb = m.textBounds[i];

            if( ( t.footprint >= 0 && !b.footprintFile ) || !f.layerVisible( t.layer ) )
                continue;

            auto dim = dimension.find( t.docItem );

            if( dim != dimension.end() && bb.valid() )
            {
                const double turn = std::fmod( std::fabs( t.angle ), 180.0 );

                if( std::fabs( turn - 90.0 ) < 1.0 )
                {
                    const Pt   c( ( bb.minX + bb.maxX ) / 2, ( bb.minY + bb.maxY ) / 2 );
                    const double hw = ( bb.maxY - bb.minY ) / 2, hh = ( bb.maxX - bb.minX ) / 2;
                    bb = BBox();
                    bb.add( Pt( c.x - hw, c.y - hh ) );
                    bb.add( Pt( c.x + hw, c.y + hh ) );
                }

                for( size_t k : dim->second )
                    shapeBounds( b.shapes[k], bb );
            }

            if( aInside ? boxInside( bb, r ) : boxTouches( bb, r ) )
                add( ItemType::TEXT, (int) i, -1, 0, t.layer );
        }
    }

    if( f.kindVisible( ItemKind::GRAPHIC ) )
    {
        for( size_t i = 0; i < b.shapes.size(); ++i )
        {
            const Shape& s = b.shapes[i];

            if( ( s.footprint >= 0 && !b.footprintFile ) || s.decoration || s.clear || !f.layerVisible( s.layer ) )
                continue;

            BBox bb;
            shapeBounds( s, bb );

            if( aInside ? boxInside( bb, r ) : shapeTouches( s, r ) )
                add( ItemType::SHAPE, (int) i, -1, s.net, s.layer );
        }
    }

    if( f.kindVisible( ItemKind::ZONE ) )
    {
        for( size_t i = 0; i < b.zones.size(); ++i )
        {
            const Zone& z = b.zones[i];
            int         shown = -1;

            for( int l : z.layers )
            {
                if( f.layerVisible( l ) )
                {
                    shown = l;
                    break;
                }
            }

            if( z.footprint >= 0 || shown < 0 || z.outline.size() < 3 )
                continue;

            BBox bb;

            for( const Pt& p : z.outline )
                bb.add( p );

            // a zone is touched by its edges only: a rectangle inside a pour does not take it (KiCad)
            if( aInside ? boxInside( bb, r ) : pathTouches( z.outline, true, r ) )
                add( ItemType::ZONE, (int) i, -1, z.net, shown );
        }
    }
}


/// Whether the file item behind a board item (its footprint for a child) is locked in KiCad.
static bool itemLocked( const Board& b, ItemType aType, int aIndex, int aFootprint )
{
    int  doc = -1;
    auto at = [&]( const auto& aList ) { return aIndex >= 0 && aIndex < (int) aList.size() ? aList[(size_t) aIndex].docItem : -1; };

    if( aFootprint >= 0 )
        doc = b.footprints[(size_t) aFootprint].docItem;
    else if( aType == ItemType::TRACK )
        doc = at( b.tracks );
    else if( aType == ItemType::ARC )
        doc = at( b.arcs );
    else if( aType == ItemType::VIA )
        doc = at( b.vias );
    else if( aType == ItemType::ZONE )
        doc = at( b.zones );
    else if( aType == ItemType::SHAPE )
        doc = at( b.shapes );
    else if( aType == ItemType::TEXT )
        doc = at( b.texts );

    return doc >= 0 && doc < (int) b.lockedItems.size() && b.lockedItems[(size_t) doc];
}


bool SelectionCentre( const Board& b, const Mesh& m, const std::vector<std::pair<ItemType, int>>& aItems, Pt& aOut )
{
    BBox bb;
    int  lone = -2; // -2: none yet, -1: not a lone footprint, else that footprint

    auto footprintOf = [&]( ItemType aType, int aIndex )
    {
        int fp = -1;

        if( aType == ItemType::FOOTPRINT )
            fp = aIndex;
        else if( aType == ItemType::PAD && aIndex >= 0 && aIndex < (int) b.pads.size() )
            fp = b.pads[(size_t) aIndex].footprint;
        else if( aType == ItemType::TEXT && aIndex >= 0 && aIndex < (int) b.texts.size() )
            fp = b.texts[(size_t) aIndex].footprint;
        else if( aType == ItemType::SHAPE && aIndex >= 0 && aIndex < (int) b.shapes.size() )
            fp = b.shapes[(size_t) aIndex].footprint;
        else if( aType == ItemType::ZONE && aIndex >= 0 && aIndex < (int) b.zones.size() )
            fp = b.zones[(size_t) aIndex].footprint;

        return fp < (int) b.footprints.size() ? fp : -1;
    };

    // locked items are left out of the edit (KiCad: "Skip Locked Items"), so out of its centre
    // too, unless all are locked
    bool skipLocked = false;

    for( const auto& [type, index] : aItems )
        skipLocked = skipLocked || !itemLocked( b, type, index, footprintOf( type, index ) );

    for( const auto& [type, index] : aItems )
    {
        const int fp = footprintOf( type, index );

        if( skipLocked && itemLocked( b, type, index, fp ) )
            continue;

        lone = lone == -2 ? fp : ( lone == fp ? lone : -1 );
        BBox ib = fp >= 0 ? ItemBounds( b, m, ItemType::FOOTPRINT, fp ) : ItemBounds( b, m, type, index );

        if( ib.valid() )
        {
            bb.add( Pt( ib.minX, ib.minY ) );
            bb.add( Pt( ib.maxX, ib.maxY ) );
        }
    }

    if( lone >= 0 )
    {
        aOut = b.footprints[(size_t) lone].pos;
        return true;
    }

    if( !bb.valid() )
        return false;

    aOut = Pt( ( bb.minX + bb.maxX ) / 2, ( bb.minY + bb.maxY ) / 2 );
    return true;
}

} // namespace kp
