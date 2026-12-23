/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */
#include "mesh.h"
#include "i18n.h"
#include "stroke_font.h"

#include "mesh_acc.h"
#include "mesh_parts.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <thread>
#include <unordered_set>

namespace kp
{

const std::array<float, 4> BACKGROUND_COLOR { 0.0f, 16.0f / 255.0f, 35.0f / 255.0f, 1.0f };

/// KiCad draws zones at 60 % of the layer colour (a project's default "opacity.zones"), so the
/// tracks of a poured layer stand out and the layers under a plane still show through.
constexpr float ZONE_OPACITY = 0.6f;


namespace
{

// (roundSegments, Acc and roundRectPath live in mesh_acc.h)


class Builder
{
public:
    Builder( const Board& aBoard, Mesh& aMesh ) :
            m_board( aBoard ),
            m_mesh( aMesh )
    {
    }

    void Build();

private:
    static constexpr size_t LABEL_TRIANGLE_BUDGET = 4'000'000;

    size_t accId( int aSlot, ItemKind aKind ) const
    {
        return (size_t) aSlot * (size_t) ItemKind::COUNT + (size_t) aKind;
    }

    Acc& acc( int aSlot, ItemKind aKind ) { return m_acc[accId( aSlot, aKind )]; }

    /// Run aDraw on the accumulator of (slot, kind) and remember the triangles it added as a
    /// range of the current item.
    template <typename F>
    void record( int aSlot, ItemKind aKind, F&& aDraw )
    {
        size_t   id = accId( aSlot, aKind );
        Acc&     a = m_acc[id];
        uint32_t s0 = (uint32_t) a.i.size();
        aDraw( a );
        uint32_t n = (uint32_t) a.i.size() - s0;

        if( n )
            m_pending.push_back( { id, s0, n } );
    }

    void beginItem( ItemType t ) { m_mesh.offsets[(size_t) t].push_back( (uint32_t) m_pending.size() ); }
    void endType( ItemType t ) { m_mesh.offsets[(size_t) t].push_back( (uint32_t) m_pending.size() ); }

    void addShape( Acc& a, const Shape& s, const Pt* aPadPos = nullptr, double aPadAngle = 0 );
    void padGeomToAcc( Acc& a, const Pad& p, const PadGeom& g );
    void addHole( Acc& a, const Pt& pos, double angle, const Pt& size, double grow );
    void addText( size_t aIndex, const Text& t );
    void addLabels();
    void addLabel( int aLayer, const std::string& aText, const Pt& aCenter, double aAngle,
                   double aMaxH, double aMaxW, bool aMirror );

    struct Pending
    {
        size_t   acc;
        uint32_t start;
        uint32_t count;
    };

    const Board&         m_board;
    Mesh&                m_mesh;
    std::vector<Acc>     m_acc;
    std::vector<Pending> m_pending;

    /// Layers with clear polarity shapes (Gerber): their graphics are drawn last shape first
    /// in runs of one polarity, appended to m_acc after the (slot, kind) accumulators. With
    /// the per-slot stencil ("each pixel once") the later shape wins, and a clear run drawn
    /// with a fully transparent colour erases what earlier shapes would have painted.
    struct Run
    {
        int  slot;
        bool clear;
    };

    size_t           m_baseAcc = 0;
    std::vector<Run> m_runs; ///< m_acc[m_baseAcc + k] holds run k
    std::vector<int>     m_labelSlot;
    size_t               m_labelTriangles = 0;
    int                  m_wallSlot = 0;
    int                  m_holeSlot = 0;
};


void Builder::addShape( Acc& a, const Shape& s0, const Pt* aPadPos, double aPadAngle )
{
    Shape s = s0;

    if( aPadPos )
    {
        auto tx = [&]( Pt p ) { return RotatePt( p, aPadAngle ) + *aPadPos; };

        if( s.type == ShapeType::RECT && std::fmod( std::fabs( aPadAngle ), 90.0 ) != 0.0 )
        {
            // rotated rectangle -> polygon
            Path p = { s.start, Pt( s.end.x, s.start.y ), s.end, Pt( s.start.x, s.end.y ) };
            s.type = ShapeType::POLY;
            s.poly = p;
        }

        s.start = tx( s.start );
        s.mid = tx( s.mid );
        s.end = tx( s.end );

        for( Pt& p : s.poly )
            p = tx( p );
    }

    DrawShape( a, s );
}


void Builder::padGeomToAcc( Acc& a, const Pad& p, const PadGeom& g )
{
    const double sx = std::fabs( g.size.x ), sy = std::fabs( g.size.y );
    auto         tx = [&]( const Pt& local ) { return RotatePt( local + g.offset, p.angle ) + p.pos; };

    auto convexLocal = [&]( const Path& local )
    {
        Path pts;
        pts.reserve( local.size() );

        for( const Pt& q : local )
            pts.push_back( tx( q ) );

        a.convex( pts );
    };

    switch( g.shape )
    {
    case PadShape::CIRCLE:
        a.circle( tx( Pt() ), sx / 2 );
        break;

    case PadShape::RECT:
        convexLocal( { Pt( -sx / 2, -sy / 2 ), Pt( sx / 2, -sy / 2 ), Pt( sx / 2, sy / 2 ), Pt( -sx / 2, sy / 2 ) } );
        break;

    case PadShape::OVAL:
        if( sx > sy )
            a.capsule( tx( Pt( -( sx - sy ) / 2, 0 ) ), tx( Pt( ( sx - sy ) / 2, 0 ) ), sy );
        else if( sy > sx )
            a.capsule( tx( Pt( 0, -( sy - sx ) / 2 ) ), tx( Pt( 0, ( sy - sx ) / 2 ) ), sx );
        else
            a.circle( tx( Pt() ), sx / 2 );

        break;

    case PadShape::TRAPEZOID:
    {
        double hx = sx / 2, hy = sy / 2;
        double dx = g.delta.x / 2, dy = g.delta.y / 2;
        convexLocal( { Pt( -hx - dy, hy + dx ), Pt( hx + dy, hy - dx ), Pt( hx - dy, -hy + dx ),
                       Pt( -hx + dy, -hy - dx ) } );
        break;
    }

    case PadShape::ROUNDRECT:
        convexLocal( roundRectPath( sx / 2, sy / 2, g.rratio * std::min( sx, sy ), 0, 0 ) );
        break;

    case PadShape::CHAMFERED_RECT:
        convexLocal( roundRectPath( sx / 2, sy / 2, g.rratio * std::min( sx, sy ), g.chamferCorners,
                                    g.chamferRatio * std::min( sx, sy ) ) );
        break;

    case PadShape::CUSTOM:
    {
        if( g.anchor == PadShape::RECT )
            convexLocal( { Pt( -sx / 2, -sy / 2 ), Pt( sx / 2, -sy / 2 ), Pt( sx / 2, sy / 2 ),
                           Pt( -sx / 2, sy / 2 ) } );
        else
            a.circle( tx( Pt() ), std::min( sx, sy ) / 2 );

        Pt shapePos = RotatePt( g.offset, p.angle ) + p.pos;

        for( const Shape& prim : g.primitives )
        {
            Shape s = prim;

            if( s.type == ShapeType::POLY && !s.filled )
                s.filled = true; // custom pad polygons are always filled copper

            addShape( a, s, &shapePos, p.angle );
        }

        break;
    }
    }
}


void Builder::addHole( Acc& a, const Pt& pos, double angle, const Pt& size, double grow )
{
    double sx = size.x + 2 * grow, sy = size.y + 2 * grow;

    if( sx <= 0 || sy <= 0 )
        return;

    if( std::fabs( sx - sy ) < 1e-9 )
    {
        a.circle( pos, sx / 2 );
    }
    else if( sx > sy )
    {
        Pt d = RotatePt( Pt( ( sx - sy ) / 2, 0 ), angle );
        a.capsule( pos - d, pos + d, sy );
    }
    else
    {
        Pt d = RotatePt( Pt( 0, ( sy - sx ) / 2 ), angle );
        a.capsule( pos - d, pos + d, sx );
    }
}


void Builder::addText( size_t aIndex, const Text& t )
{
    if( t.layer < 0 || !t.visible )
        return;

    BBox& box = m_mesh.textBounds[aIndex];

    record( t.layer, ItemKind::TEXT,
            [&]( Acc& a )
            {
                size_t v0 = a.v.size();

                if( !t.renderCache.empty() )
                {
                    for( const std::vector<Path>& glyph : t.renderCache )
                        a.polygon( glyph );
                }
                else
                {
                    std::string text = m_board.ResolveText( t.text, t.footprint, t.layer );

                    if( !text.empty() )
                    {
                        TextLayout L;
                        L.pos = t.pos;
                        L.sizeX = t.sizeX;
                        L.sizeY = t.sizeY;
                        L.thickness = t.thickness;
                        L.angle = t.angle;
                        L.lineSpacing = t.lineSpacing;
                        L.mirror = t.mirror;
                        L.italic = t.italic;
                        L.hAlign = t.hAlign;
                        L.vAlign = t.vAlign;

                        std::vector<Path> strokes;
                        StrokeFont::Get().Layout( text, L, strokes );

                        for( const Path& s : strokes )
                            a.polyline( s, t.thickness, false );
                    }
                }

                for( size_t k = v0; k + 1 < a.v.size(); k += 2 )
                    box.add( Pt( a.v[k], a.v[k + 1] ) );
            } );
}


std::string ShortNetName( const std::string& aName )
{
    std::string s = aName;
    size_t      slash = s.rfind( '/' );

    if( slash != std::string::npos && slash + 1 < s.size() )
        s = s.substr( slash + 1 );

    auto replaceAll = [&]( const char* a, const char* b )
    {
        size_t      p = 0;
        std::string from( a ), to( b );

        while( ( p = s.find( from, p ) ) != std::string::npos )
        {
            s.replace( p, from.size(), to );
            p += to.size();
        }
    };

    replaceAll( "{slash}", "/" );
    replaceAll( "{backslash}", "\\" );
    replaceAll( "{colon}", ":" );
    replaceAll( "{dblquote}", "\"" );
    replaceAll( "{tab}", " " );
    replaceAll( "{return}", " " );
    return s;
}


void Builder::addLabel( int aLayer, const std::string& aText, const Pt& aCenter, double aAngle,
                        double aMaxH, double aMaxW, bool aMirror )
{
    if( aLayer < 0 || aText.empty() || m_labelSlot[(size_t) aLayer] < 0 )
        return;

    if( m_labelTriangles > LABEL_TRIANGLE_BUDGET )
        return;

    // measure at size 1
    TextLayout M;
    M.sizeX = M.sizeY = 1.0;
    M.thickness = 0.0;
    std::vector<Path> strokes;
    StrokeFont::Get().Layout( aText, M, strokes );

    BBox ink;

    for( const Path& s : strokes )
    {
        for( const Pt& q : s )
            ink.add( q );
    }

    if( !ink.valid() )
        return;

    double w1 = std::max( ink.maxX - ink.minX, 0.3 );
    double h1 = std::max( ink.maxY - ink.minY, 0.5 );
    double size = std::min( aMaxH / h1, aMaxW / w1 );

    if( size < 0.04 )
        return;

    // keep the text readable: angle in ]-90, 90]
    double a = std::fmod( aAngle, 360.0 );

    while( a > 90.0 )
        a -= 180.0;

    while( a <= -90.0 )
        a += 180.0;

    TextLayout L;
    L.pos = aCenter;
    L.sizeX = L.sizeY = size;
    L.thickness = size * 0.13;
    L.angle = a;
    L.mirror = aMirror;

    strokes.clear();
    StrokeFont::Get().Layout( aText, L, strokes );

    // Layout() anchors the ink box only approximately at the centre: re-centre exactly
    BBox box;

    for( const Path& s : strokes )
    {
        for( const Pt& q : s )
            box.add( q );
    }

    Pt shift( aCenter.x - ( box.minX + box.maxX ) / 2, aCenter.y - ( box.minY + box.maxY ) / 2 );

    for( Path& s : strokes )
    {
        for( Pt& q : s )
            q = q + shift;
    }

    int bucket = size < 0.15 ? 0 : size < 0.3 ? 1 : size < 0.6 ? 2 : size < 1.2 ? 3 : 4;
    Acc& acc_ = acc( m_labelSlot[(size_t) aLayer], (ItemKind) ( (int) ItemKind::LABEL0 + bucket ) );
    size_t i0 = acc_.i.size();
    acc_.strokeQuads( strokes, L.thickness );
    m_labelTriangles += ( acc_.i.size() - i0 ) / 3;
}


void Builder::addLabels()
{
    const auto& layers = m_board.layers;
    int         front = m_board.LayerIndex( "F.Cu" );
    int         back = m_board.LayerIndex( "B.Cu" );

    // ---- pads: number and net name
    for( const Pad& p : m_board.pads )
    {
        bool onFront = false, onBack = false;

        for( int l : p.layers )
        {
            if( l == front )
                onFront = true;
            else if( l == back )
                onBack = true;
        }

        if( !onFront && !onBack )
            continue;

        std::string net = p.net > 0 && p.net < (int) m_board.nets.size()
                                  ? ShortNetName( m_board.nets[(size_t) p.net] )
                                  : std::string();
        std::string text = p.number;

        if( !net.empty() )
            text = text.empty() ? net : text + "\n" + net;

        if( text.empty() )
            continue;

        const PadGeom& g = p.geom;
        double         sx = std::fabs( g.size.x ), sy = std::fabs( g.size.y );
        double         along = std::max( sx, sy ), across = std::min( sx, sy );
        double         angle = p.angle + ( sx >= sy ? 0.0 : 90.0 );
        bool           round = g.shape == PadShape::CIRCLE || g.shape == PadShape::OVAL;
        double         maxW = along * ( round ? 0.72 : 0.85 );
        double         maxH = across * ( round ? 0.62 : 0.75 );

        // a plated hole leaves only the annular ring: keep the label off the hole
        if( p.drill.x > 0 && p.attr != PadAttr::NPTH )
            maxH = std::min( maxH, across * 0.6 );

        Pt c = p.pos + RotatePt( g.offset, p.angle );

        if( onFront )
            addLabel( front, text, c, angle, maxH, maxW, false );

        if( onBack )
            addLabel( back, text, c, angle, maxH, maxW, true );
    }

    // ---- tracks: net names, at most one per net/layer in each 10 mm cell
    std::unordered_set<uint64_t> used;

    for( const Track& t : m_board.tracks )
    {
        if( t.net <= 0 || t.layer < 0 || layers[(size_t) t.layer].kind != LayerKind::COPPER )
            continue;

        double dx = t.end.x - t.start.x, dy = t.end.y - t.start.y;
        double len = std::hypot( dx, dy );

        if( len < std::max( 2.0, 6.0 * t.width ) || t.width < 0.08 )
            continue;

        Pt       mid( ( t.start.x + t.end.x ) / 2, ( t.start.y + t.end.y ) / 2 );
        int64_t  cx = (int64_t) std::floor( mid.x / 10.0 ) & 0xFFFF;
        int64_t  cy = (int64_t) std::floor( mid.y / 10.0 ) & 0xFFFF;
        uint64_t key = ( (uint64_t) ( t.net & 0xFFFFF ) << 44 ) | ( (uint64_t) ( t.layer & 0xFF ) << 36 )
                       | ( (uint64_t) cx << 16 ) | (uint64_t) cy;

        if( !used.insert( key ).second )
            continue;

        double angle = std::atan2( -dy, dx ) * 180.0 / PI;
        bool   mirror = ( t.layer == back );
        addLabel( t.layer, ShortNetName( m_board.nets[(size_t) t.net] ), mid, angle, t.width * 0.7,
                  len * 0.6, mirror );
    }
}


void Builder::Build()
{
    const auto& layers = m_board.layers;

    // ---- slots
    m_mesh = Mesh();

    for( size_t i = 0; i < layers.size(); ++i )
    {
        const Layer& L = layers[i];
        Slot         s;
        s.name = L.canonical;
        s.display = L.display;
        s.layer = (int) i;
        s.kind = (int) L.kind;
        s.side = L.side;
        s.sortFront = L.sortKey;
        s.sortBack = L.sortKey < 300 ? 270 - L.sortKey : L.sortKey;
        s.color = L.color;
        s.defaultVisible = L.defaultVisible;
        m_mesh.slots.push_back( s );
    }

    {
        Slot w;
        w.name = "HoleWalls";
        w.display = Tr( "Hole walls" );
        w.kind = 10;
        w.sortFront = w.sortBack = 950;
        w.color = { 194 / 255.0f, 194 / 255.0f, 0.0f, 1.0f };
        m_wallSlot = (int) m_mesh.slots.size();
        m_mesh.slots.push_back( w );

        Slot h;
        h.name = "Holes";
        h.display = Tr( "Holes" );
        h.kind = 10;
        h.sortFront = h.sortBack = 960;
        h.color = BACKGROUND_COLOR;
        m_holeSlot = (int) m_mesh.slots.size();
        m_mesh.slots.push_back( h );
    }

    // one label slot per copper layer (pad numbers, net names), drawn above everything
    m_labelSlot.assign( layers.size(), -1 );

    for( int l : m_board.copperStack )
    {
        const Layer& L = layers[(size_t) l];
        Slot         s;
        s.name = "Labels:" + L.canonical;
        s.display = TrF( "Labels ({0})", { L.display } );
        s.kind = 10;
        s.parentSlot = l;
        s.viewSide = ( L.canonical == "B.Cu" ) ? -1 : 1;
        s.sortFront = s.sortBack = 970 + L.copperOrder;
        s.color = { 1.0f, 1.0f, 1.0f, 0.88f };
        m_labelSlot[(size_t) l] = (int) m_mesh.slots.size();
        m_mesh.slots.push_back( s );
    }

    Acc marking;
    marking.markFine = true;
    m_acc.assign( m_mesh.slots.size() * (size_t) ItemKind::COUNT, marking );
    m_mesh.offsets.assign( (size_t) ItemType::COUNT, {} );
    m_mesh.textBounds.assign( m_board.texts.size(), BBox() );

    auto isCopper = [&]( int l ) { return l >= 0 && layers[l].kind == LayerKind::COPPER; };

    // ---- tracks
    for( const Track& t : m_board.tracks )
    {
        beginItem( ItemType::TRACK );
        record( t.layer, ItemKind::TRACK, [&]( Acc& a ) { a.capsule( t.start, t.end, t.width ); } );
    }

    endType( ItemType::TRACK );

    for( const ArcTrack& t : m_board.arcs )
    {
        beginItem( ItemType::ARC );
        record( t.layer, ItemKind::TRACK, [&]( Acc& a ) { a.arcStroke( t.start, t.mid, t.end, t.width ); } );
    }

    endType( ItemType::ARC );

    // ---- vias
    const std::vector<int>& stack = m_board.copperStack;

    for( const Via& v : m_board.vias )
    {
        beginItem( ItemType::VIA );
        int oa = 0, ob = (int) stack.size() - 1;

        if( isCopper( v.layerA ) && isCopper( v.layerB ) )
        {
            oa = layers[v.layerA].copperOrder;
            ob = layers[v.layerB].copperOrder;

            if( oa > ob )
                std::swap( oa, ob );
        }

        for( int o = oa; o <= ob && o < (int) stack.size(); ++o )
        {
            int    l = stack[(size_t) o];
            double size = v.size;
            bool   inner = ( o != 0 && o != (int) stack.size() - 1 );

            if( inner && v.innerSize > 0 )
                size = v.innerSize;

            for( const auto& [ol, os] : v.sizeOverride )
            {
                if( ol == l )
                    size = os;
            }

            record( l, ItemKind::VIA, [&]( Acc& a ) { a.circle( v.pos, size / 2 ); } );
        }

        if( v.drill > 0 )
        {
            double wall = std::max( 0.025, v.drill * 0.06 );
            acc( m_wallSlot, ItemKind::WALL_VIA ).circle( v.pos, v.drill / 2 + wall );
            acc( m_holeSlot, ItemKind::HOLE ).circle( v.pos, v.drill / 2 );
        }
    }

    endType( ItemType::VIA );

    // ---- pads
    for( const Pad& p : m_board.pads )
    {
        beginItem( ItemType::PAD );
        Acc  defaultGeom = marking;
        bool haveDefault = false;

        for( int l : p.layers )
        {
            if( l < 0 )
                continue;

            const PadGeom* g = &p.geom;
            bool           custom = false;

            for( const auto& [ol, og] : p.layerGeom )
            {
                if( ol == l )
                {
                    g = &og;
                    custom = true;
                }
            }

            if( !custom && p.innerGeom >= 0 && isCopper( l ) && layers[l].side == 0 )
            {
                g = &p.layerGeom[(size_t) p.innerGeom].second;
                custom = true;
            }

            if( custom )
            {
                record( l, ItemKind::PAD, [&]( Acc& a ) { padGeomToAcc( a, p, *g ); } );
            }
            else
            {
                if( !haveDefault )
                {
                    padGeomToAcc( defaultGeom, p, p.geom );
                    haveDefault = true;
                }

                record( l, ItemKind::PAD, [&]( Acc& a ) { a.append( defaultGeom ); } );
            }
        }

        if( p.drill.x > 0 || p.drill.y > 0 )
        {
            Pt     size = p.drill;
            double wall = std::max( 0.025, std::min( size.x, size.y ) * 0.06 );

            if( !p.drillOval )
                size.y = size.x;

            ItemKind wk = ( p.attr == PadAttr::NPTH ) ? ItemKind::WALL_NPTH : ItemKind::WALL_PTH;
            addHole( acc( m_wallSlot, wk ), p.pos, p.angle, size, wall );
            addHole( acc( m_holeSlot, ItemKind::HOLE ), p.pos, p.angle, size, 0 );
        }
    }

    endType( ItemType::PAD );

    // ---- zones (triangulated in parallel: this dominates the time on big boards)
    {
        struct Job
        {
            size_t      zone;
            int         layer;
            const Path* poly;
            double      stroke;
            size_t      cost;
        };

        std::vector<Job> jobs;

        for( size_t zi = 0; zi < m_board.zones.size(); ++zi )
        {
            const Zone& z = m_board.zones[zi];

            if( z.keepout )
                continue;

            for( const ZoneFill& f : z.fills )
            {
                if( f.layer < 0 )
                    continue;

                for( const Path& poly : f.polys )
                    jobs.push_back( { zi, f.layer, &poly, z.strokeFill ? z.minThickness : 0.0, poly.size() } );
            }
        }

        std::vector<Acc>    results( jobs.size(), marking );
        std::atomic<size_t> next( 0 );

        // biggest first for better load balancing
        std::vector<size_t> order( jobs.size() );

        for( size_t k = 0; k < order.size(); ++k )
            order[k] = k;

        std::sort( order.begin(), order.end(),
                   [&]( size_t a, size_t b ) { return jobs[a].cost > jobs[b].cost; } );

        auto worker = [&]()
        {
            for( ;; )
            {
                size_t k = next.fetch_add( 1 );

                if( k >= order.size() )
                    break;

                const Job& j = jobs[order[k]];
                Acc&       r = results[order[k]];
                r.bigPolygon( *j.poly );

                if( j.stroke > 0 )
                    r.polyline( *j.poly, j.stroke, true );
            }
        };

        size_t totalPts = 0;

        for( const Job& j : jobs )
            totalPts += j.cost;

        unsigned hw = std::max( 1u, std::thread::hardware_concurrency() );
        unsigned nThreads = totalPts > 20000 ? std::min( hw, 8u ) : 1u;
        std::vector<std::thread> threads;

        for( unsigned t = 1; t < nThreads; ++t )
            threads.emplace_back( worker );

        worker();

        for( std::thread& t : threads )
            t.join();

        size_t k = 0;

        for( size_t zi = 0; zi < m_board.zones.size(); ++zi )
        {
            beginItem( ItemType::ZONE );

            for( ; k < jobs.size() && jobs[k].zone == zi; ++k )
            {
                record( jobs[k].layer, ItemKind::ZONE, [&]( Acc& a ) { a.append( results[k] ); } );
                results[k] = Acc(); // free memory early
            }
        }

        endType( ItemType::ZONE );
    }

    // ---- graphics
    {
        std::vector<char> polarity( m_board.layers.size(), 0 );

        for( const Shape& s : m_board.shapes )
        {
            if( s.clear && s.layer >= 0 )
                polarity[(size_t) s.layer] = 1;
        }

        // layers with clear shapes: triangulate last shape first into polarity runs
        std::vector<Pending> drawn( m_board.shapes.size(), Pending { 0, 0, 0 } );
        m_baseAcc = m_acc.size();

        for( size_t L = 0; L < polarity.size(); ++L )
        {
            if( !polarity[L] )
                continue;

            int runIdx = -1;

            for( size_t i = m_board.shapes.size(); i-- > 0; )
            {
                const Shape& s = m_board.shapes[i];

                if( s.layer != (int) L )
                    continue;

                if( runIdx < 0 || m_runs[(size_t) runIdx].clear != s.clear )
                {
                    m_runs.push_back( { (int) L, s.clear } );
                    m_acc.push_back( marking );
                    runIdx = (int) m_runs.size() - 1;
                }

                size_t   id = m_baseAcc + (size_t) runIdx;
                uint32_t s0 = (uint32_t) m_acc[id].i.size();
                addShape( m_acc[id], s );
                drawn[i] = { id, s0, (uint32_t) m_acc[id].i.size() - s0 };
            }
        }

        for( size_t i = 0; i < m_board.shapes.size(); ++i )
        {
            const Shape& s = m_board.shapes[i];
            beginItem( ItemType::SHAPE );

            if( s.layer < 0 )
                continue;

            if( polarity[(size_t) s.layer] )
            {
                // clear shapes are not items: nothing to highlight
                if( !s.clear && drawn[i].count )
                    m_pending.push_back( drawn[i] );
            }
            else
            {
                record( s.layer, ItemKind::GRAPHIC, [&]( Acc& a ) { addShape( a, s ); } );
            }
        }

        endType( ItemType::SHAPE );
    }

    // ---- text
    for( size_t i = 0; i < m_board.texts.size(); ++i )
    {
        beginItem( ItemType::TEXT );
        addText( i, m_board.texts[i] );
    }

    endType( ItemType::TEXT );

    // footprints own no geometry of their own (their children carry it)
    m_mesh.offsets[(size_t) ItemType::FOOTPRINT].assign( 1, 0 );

    // ---- pad numbers / net names
    addLabels();

    // ---- merge in draw order
    std::vector<int> order( m_mesh.slots.size() );

    for( size_t i = 0; i < order.size(); ++i )
        order[i] = (int) i;

    std::stable_sort( order.begin(), order.end(),
                      [&]( int a, int b ) { return m_mesh.slots[a].sortFront < m_mesh.slots[b].sortFront; } );

    static const ItemKind kindOrder[] = { ItemKind::PAD,      ItemKind::VIA,       ItemKind::TRACK,
                                          ItemKind::GRAPHIC,  ItemKind::TEXT,      ItemKind::ZONE,
                                          ItemKind::WALL_VIA, ItemKind::WALL_PTH,  ItemKind::WALL_NPTH,
                                          ItemKind::HOLE,     ItemKind::LABEL4,    ItemKind::LABEL3,
                                          ItemKind::LABEL2,   ItemKind::LABEL1,    ItemKind::LABEL0 };

    // a label bucket becomes visible when its smallest text is ~6.5 px tall
    static const float labelMinZoom[] = { 6.5f / 0.06f, 6.5f / 0.15f, 6.5f / 0.3f, 6.5f / 0.6f,
                                          6.5f / 1.2f };

    size_t totalV = 0, totalI = 0;

    for( const Acc& a : m_acc )
    {
        totalV += a.v.size();
        totalI += a.i.size();
    }

    m_mesh.vertices.reserve( totalV );
    m_mesh.indices.reserve( totalI );

    // the items of each accumulator in the order of their triangles
    std::vector<std::vector<PartItem>> items( m_acc.size() );
    std::vector<IndexRun>              body( m_pending.size() ), fine( m_pending.size() );

    for( size_t k = 0; k < m_pending.size(); ++k )
        items[m_pending[k].acc].push_back( { m_pending[k].start, m_pending[k].count, (uint32_t) k } );

    for( size_t id = m_baseAcc; id < m_acc.size(); ++id ) // polarity runs go backwards
        std::reverse( items[id].begin(), items[id].end() );

    const std::array<float, 4> wallPth { 194 / 255.0f, 194 / 255.0f, 0.0f, 1.0f };
    const std::array<float, 4> wallNpth { 26 / 255.0f, 196 / 255.0f, 210 / 255.0f, 1.0f };
    const std::array<float, 4> wallVia { 236 / 255.0f, 236 / 255.0f, 236 / 255.0f, 1.0f };

    for( int slot : order )
    {
        // accumulators of this slot in draw order; polarity runs go with the graphics
        std::vector<std::pair<size_t, ItemKind>> ids;

        for( ItemKind k : kindOrder )
        {
            ids.push_back( { accId( slot, k ), k } );

            if( k == ItemKind::GRAPHIC )
            {
                for( size_t r = 0; r < m_runs.size(); ++r )
                {
                    if( m_runs[r].slot == slot )
                        ids.push_back( { m_baseAcc + r, k } );
                }
            }
        }

        for( const auto& [id, k] : ids )
        {
            Acc& a = m_acc[id];

            if( a.i.empty() )
                continue;

            DrawGroup g;
            g.slot = slot;
            g.kind = k;
            g.color = m_mesh.slots[slot].color;

            if( k == ItemKind::ZONE )
                g.color[3] *= ZONE_OPACITY;

            if( id >= m_baseAcc && m_runs[id - m_baseAcc].clear )
                g.color = { 0.0f, 0.0f, 0.0f, 0.0f }; // paints nothing, but claims the pixels

            if( k == ItemKind::WALL_PTH )
                g.color = wallPth;
            else if( k == ItemKind::WALL_NPTH )
                g.color = wallNpth;
            else if( k == ItemKind::WALL_VIA )
                g.color = wallVia;
            else if( k == ItemKind::HOLE )
                g.color = BACKGROUND_COLOR;

            if( k >= ItemKind::LABEL0 && k <= ItemKind::LABEL4 )
                g.minZoom = labelMinZoom[(int) k - (int) ItemKind::LABEL0];

            AppendParts( m_mesh, g, a, items[id], body, fine );
            m_mesh.slots[slot].indexCount += g.indexCount;
            m_mesh.groups.push_back( g );

            // release memory as we go
            std::vector<float>().swap( a.v );
            std::vector<uint32_t>().swap( a.i );
            std::vector<PartItem>().swap( items[id] );
        }
    }

    m_acc.clear();

    // item ranges: one for the body of an item on a layer, one more for its fine triangles
    std::vector<uint32_t> firstRange( m_pending.size() + 1, 0 );
    m_mesh.ranges.reserve( m_pending.size() * 2 );

    for( size_t k = 0; k < m_pending.size(); ++k )
    {
        const Pending& p = m_pending[k];
        ItemRange      r;

        if( p.acc >= m_baseAcc )
        {
            r.slot = (int32_t) m_runs[p.acc - m_baseAcc].slot;
            r.kind = (uint8_t) ItemKind::GRAPHIC;
        }
        else
        {
            r.slot = (int32_t) ( p.acc / (size_t) ItemKind::COUNT );
            r.kind = (uint8_t) ( p.acc % (size_t) ItemKind::COUNT );
        }

        for( const IndexRun& run : { body[k], fine[k] } )
        {
            r.start = run.start;
            r.count = run.count;

            if( r.count )
                m_mesh.ranges.push_back( r );
        }

        firstRange[k + 1] = (uint32_t) m_mesh.ranges.size();
    }

    for( std::vector<uint32_t>& list : m_mesh.offsets )
    {
        for( uint32_t& at : list )
            at = firstRange[at];
    }

    std::vector<Pending>().swap( m_pending );

    // "Zoom to fit" shows everything, like KiCad (labels often sit outside the outline)
    m_mesh.bounds = m_board.ContentBBox();
    m_mesh.bounds.add( m_board.OutlineBBox() );

    if( !m_mesh.bounds.valid() )
    {
        m_mesh.bounds.add( Pt( 0, 0 ) );
        m_mesh.bounds.add( Pt( 100, 100 ) );
    }
}

} // anonymous namespace


void DrawShape( Acc& a, const Shape& s )
{
    switch( s.type )
    {
    case ShapeType::SEGMENT:
        a.capsule( s.start, s.end, s.width );
        break;

    case ShapeType::ARC:
        a.arcStroke( s.start, s.mid, s.end, s.width );
        break;

    case ShapeType::CIRCLE:
    {
        double r = std::hypot( s.end.x - s.start.x, s.end.y - s.start.y );

        if( s.filled )
            a.circle( s.start, r + s.width / 2 );
        else
            a.ring( s.start, r - s.width / 2, r + s.width / 2 );

        break;
    }

    case ShapeType::RECT:
    {
        double x0 = std::min( s.start.x, s.end.x ), x1 = std::max( s.start.x, s.end.x );
        double y0 = std::min( s.start.y, s.end.y ), y1 = std::max( s.start.y, s.end.y );
        Path   outline;

        if( s.radius > 0 )
            outline = roundRectPath( ( x1 - x0 ) / 2, ( y1 - y0 ) / 2, s.radius, 0, 0 );
        else
            outline = { Pt( -( x1 - x0 ) / 2, -( y1 - y0 ) / 2 ), Pt( ( x1 - x0 ) / 2, -( y1 - y0 ) / 2 ),
                        Pt( ( x1 - x0 ) / 2, ( y1 - y0 ) / 2 ), Pt( -( x1 - x0 ) / 2, ( y1 - y0 ) / 2 ) };

        Pt c( ( x0 + x1 ) / 2, ( y0 + y1 ) / 2 );

        for( Pt& p : outline )
            p = p + c;

        if( s.filled )
            a.convex( outline );

        a.polyline( outline, s.width, true );
        break;
    }

    case ShapeType::POLY:
    case ShapeType::BEZIER:
        if( s.filled )
            a.polygon( { s.poly } );

        a.polyline( s.poly, s.width, true );
        break;
    }
}


void BuildMesh( const Board& aBoard, Mesh& aMesh )
{
    Builder b( aBoard, aMesh );
    b.Build();
}

} // namespace kp
