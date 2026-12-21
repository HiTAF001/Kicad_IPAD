/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * How a zone is filled (one job per zone and copper layer):
 *   1. The outline, merged with neighbours of the same net, cut at the board edge, its corners
 *      smoothed. It reaches a little into those neighbours, so that the seam is not a narrow edge.
 *   2. Thermal reliefs are cut out around pads of the net, then the spokes that end in copper are
 *      put in.
 *   3. Everything else is cut out with its clearance: pads, holes, tracks, vias, graphics, texts,
 *      the board edge, rule areas.
 *   4. Copper narrower than the minimum goes: the fill is shrunk by half the minimum width and
 *      grown again.
 *   5. Higher zones are cut out: those of other nets with a clearance, those of the same net
 *      without one.
 * Then pieces that reach no pad are removed, and zones below them are filled again where a
 * removed piece has made room.
 */

#include "zone_fill.h"

#include "connectivity.h"
#include "outline.h"
#include "pick.h"
#include "stroke_font.h"
#include "zone_fill_hatch.h"

#include "clipper2/clipper.h"

#include <algorithm>
#include <functional>
#include <map>
#include <thread>
#include <unordered_map>
#include <unordered_set>

namespace kp
{

namespace
{

constexpr double EXTRA_MARGIN = 500.0;   ///< nm cut out beyond the clearance, against rounding
constexpr double WIDTH_EPSILON = 1000.0; ///< nm: copper this much below the minimum width may stay
constexpr int    MAX_REFILLS = 8;

bool overlap( const NmRect& aA, const NmRect& aB )
{
    return aA.left <= aB.right && aB.left <= aA.right && aA.top <= aB.bottom && aB.top <= aA.bottom;
}

NmRect grown( NmRect aBox, double aBy )
{
    int64_t d = (int64_t) std::ceil( aBy );
    aBox.left -= d;
    aBox.top -= d;
    aBox.right += d;
    aBox.bottom += d;
    return aBox;
}

NmRect boxOf( const BBox& aBox )
{
    return NmRect( ToNm( aBox.minX ) - 1, ToNm( aBox.minY ) - 1, ToNm( aBox.maxX ) + 1, ToNm( aBox.maxY ) + 1 );
}

NmRect boxOf( const std::vector<Prim>& aPrims )
{
    BBox box;

    for( const Prim& p : aPrims )
        box.add( p.box );

    return boxOf( box );
}

bool contains( const std::vector<int>& aList, int aValue )
{
    return std::find( aList.begin(), aList.end(), aValue ) != aList.end();
}

/// The hole of a pad as a point or a segment with a radius.
Prim padHole( const Pad& aPad )
{
    double dx = std::fabs( aPad.drill.x ), dy = std::fabs( aPad.drill.y > 0 ? aPad.drill.y : aPad.drill.x );
    Pt     half = dx > dy ? Pt( ( dx - dy ) / 2, 0 ) : Pt( 0, ( dy - dx ) / 2 );
    Prim   p;
    p.kind = std::fabs( dx - dy ) < 1e-9 ? Prim::POINT : Prim::SEGMENT;
    p.a = aPad.pos - RotatePt( half, aPad.angle );
    p.b = aPad.pos + RotatePt( half, aPad.angle );
    p.r = std::min( dx, dy ) / 2;

    if( p.kind == Prim::POINT )
        p.a = p.b = aPad.pos;

    p.Finish();
    return p;
}

bool hasHole( const Pad& aPad )
{
    return aPad.drill.x > 0 && ( aPad.attr == PadAttr::PTH || aPad.attr == PadAttr::NPTH );
}

/// Do the sides of a set of outlines meet a convex or concave polygon (or lie inside it)?
bool sidesMeet( const NmPaths& aSet, const NmPaths& aShape )
{
    for( const NmPath& shape : aShape )
    {
        const NmRect     box = Clipper2Lib::GetBounds( shape );
        const NmContains inside( { shape } );

        for( const NmPath& p : aSet )
        {
            for( size_t i = 0; i < p.size(); ++i )
            {
                const NmPoint& a = p[i];
                const NmPoint& b = p[( i + 1 ) % p.size()];

                if( std::max( a.x, b.x ) < box.left || std::min( a.x, b.x ) > box.right || std::max( a.y, b.y ) < box.top
                    || std::min( a.y, b.y ) > box.bottom )
                    continue;

                if( inside( a ) )
                    return true;

                for( size_t k = 0; k < shape.size(); ++k )
                {
                    const Pt c = FromNm( shape[k] ), d = FromNm( shape[( k + 1 ) % shape.size()] );

                    if( SegSegDistance( FromNm( a ), FromNm( b ), c, d ) <= 0 )
                        return true;
                }
            }
        }
    }

    return false;
}


/// The letters of KiCad's font reach a little further than ours in a few places. The fill has to
/// suit both, because the board may be plotted by either program.
void allowForOtherFont( const Text& aText, BBox& aBox )
{
    const double unit = 1.0 / 21.0; // of the letter height
    const bool   one = aText.text.find( '1' ) != std::string::npos; // a foot under the figure one
    const bool   accents = std::any_of( aText.text.begin(), aText.text.end(), []( char c ) { return (unsigned char) c >= 0x80; } );
    const bool   low = accents || aText.text.find( '@' ) != std::string::npos;

    aBox.minX -= ( one ? 5 : 1 ) * unit * aText.sizeX;
    aBox.maxX += ( one ? 5 : 1 ) * unit * aText.sizeX;
    aBox.minY -= ( accents ? 3 : 1 ) * unit * aText.sizeY;
    aBox.maxY += ( low ? 3 : 1 ) * unit * aText.sizeY;
}


/// Something a zone must keep away from, or connect to.
struct Obstacle
{
    enum Kind : uint8_t
    {
        PAD,
        VIA,
        TRACK,   ///< tracks and arcs
        GRAPHIC, ///< copper graphics
        TEXT,    ///< zones keep clear of the whole box of a text
        KNOCKOUT ///< text cut out of the copper: only the letters themselves
    };

    Kind              kind = TRACK;
    int               index = -1;
    int               net = 0;     ///< -1: the item cannot have a net
    int               footprint = -1;
    NmRect            box;
    std::vector<Prim> prims;       ///< copper (TRACK, GRAPHIC, KNOCKOUT)
    BBox              textBox;     ///< TEXT: in the frame of the text, seen from its position
};

/// A pad, or in hatched zones a via, that the zone joins with a thermal relief.
struct Relief
{
    bool via = false;
    int  index = -1;
};

/// One zone on one copper layer.
struct Job
{
    int              zone = -1;
    int              layer = -1;
    std::vector<int> above;      ///< jobs of higher zones of other nets on the layer, close by
    std::vector<int> sameAbove;  ///< jobs of zones of the same net on the layer, close by, with a higher priority
    std::vector<int> sameBefore; ///< like sameAbove, and those of equal priority that are filled before this one
    std::vector<int> sameNear;   ///< all jobs of the same net on the layer, close by

    NmPaths fill;
    NmPaths before;              ///< the fill before higher zones are cut out
    NmPaths apron;               ///< what the outline reaches into neighbours of the net
    NmPaths solid;               ///< hatched zones: the area the grid is cut from
    bool    keepIslands = false; ///< nothing in the whole zone is connected: it stays as it is
    std::vector<NmPiece> pieces; ///< of fill
    std::vector<char>    isolated; ///< per piece: reaches no pad
};

/// Fills the zones of a board.
class Filler
{
public:
    Filler( const Board& aBoard, const DesignRules& aRules, const ZoneFillOptions& aOptions ) :
            m_b( aBoard ),
            m_r( aRules ),
            m_o( aOptions )
    {
    }

    bool Run( ZoneFillResult& aOut );

private:
    struct ZoneShape
    {
        NmPaths outline; ///< with its cutouts
        NmRect  box;
        bool    usable = false;
    };

    static uint64_t flashKey( ItemType aType, int aIndex, int aLayer )
    {
        return ( (uint64_t) aType << 56 ) | ( (uint64_t) (uint32_t) aIndex << 16 ) | (uint64_t) ( aLayer & 0xFFFF );
    }

    bool cancelled() const { return m_o.cancel && m_o.cancel->load(); }
    bool isCopper( int aLayer ) const
    {
        return aLayer >= 0 && aLayer < (int) m_b.layers.size() && m_b.layers[(size_t) aLayer].kind == LayerKind::COPPER;
    }

    const Zone& zoneOf( const Job& aJob ) const { return m_b.zones[(size_t) aJob.zone]; }
    double      halfWidth( const Zone& aZone ) const { return aZone.minThickness * 1e6 / 2 - WIDTH_EPSILON; }

    void prepareZones();
    void prepareBoardOutline();
    void prepareObstacles();
    void prepareFlashing();
    void joinedLayers( std::vector<ZoneFlashing>& aOut ) const;
    void prepareJobs();
    void addTexts();
    void parallel( const std::vector<int>& aJobs, const std::function<void( int )>& aWork );

    bool sameNet( const Zone& aA, const Zone& aB ) const { return aA.net == aB.net; }
    bool higher( int aA, int aB ) const;
    double clearance( const Zone& aZone, int aNet, double aOverride ) const;
    double overrideOf( const Pad& aPad ) const;
    bool flashed( const Pad& aPad, int aIndex, int aLayer ) const;
    bool flashed( const Via& aVia, int aIndex, int aLayer ) const;
    int  zoneAt( const Pt& aPoint, double aRadius, int aLayer, int aNet ) const;
    PadConnection connection( const Zone& aZone, const Pad& aPad ) const;
    void padShape( const Pad& aPad, int aLayer, double aGrow, NmPaths& aOut ) const;

    void outline( int aZone, int aLayer, NmPaths& aInside, NmPaths& aWithApron ) const;
    void thermals( const Job& aJob, NmPaths& aFill, std::vector<Relief>& aThermal, std::vector<int>& aApart,
                   NmPaths& aSolidVias ) const;
    NmPaths rings( const Job& aJob, const std::vector<Relief>& aThermal ) const;
    void addSpokes( const Job& aJob, const std::vector<Relief>& aThermal, NmPaths& aSpokes ) const;
    NmPaths clearances( const Job& aJob, const std::vector<int>& aApart ) const;
    bool tiedGraphic( const Obstacle& aItem, const Zone& aZone, int aLayer ) const;
    NmPaths higherZones( const Job& aJob ) const;
    void dropSmall( NmPaths& aFill, double aWidth ) const;
    NmPaths regrow( const NmPaths& aShrunk, const Zone& aZone ) const;
    void pruneAfterKnockout( NmPaths& aFill, const NmPaths& aApron, const Zone& aZone ) const;
    void finish( Job& aJob ) const;
    void fill( Job& aJob ) const;
    NmPaths refill( const Job& aJob ) const;
    bool removeIslands( const std::vector<int>& aJobs, std::vector<int>& aChanged );
    void findIslands();
    void offBoard( Job& aJob ) const;

    const Board&           m_b;
    const DesignRules&     m_r;
    const ZoneFillOptions& m_o;

    std::vector<ZoneShape>             m_zones;
    NmPaths                            m_board;       ///< inside of the board outline, empty if it is not closed
    std::vector<std::vector<Obstacle>> m_items;       ///< by layer
    std::vector<Obstacle>              m_edges;       ///< board edge and margin graphics, on every layer
    CopperIndex                        m_copper;      ///< which pads and vias have lost their copper on a layer
    std::unordered_set<uint64_t>       m_forced;      ///< pad / via layers with copper because of a zone
    std::unordered_set<uint64_t>       m_noZone;      ///< pad / via layers no zone may join
    std::vector<Job>                   m_jobs;
    double                             m_reach = 0;   ///< largest clearance, nm
    int                                m_removed = 0;
};


// ---------------------------------------------------------------------------- preparation

void Filler::prepareZones()
{
    double largest = std::max( { m_r.minClearance, m_r.minHoleClearance, m_r.copperEdgeClearance } );

    for( const NetClassRule& nc : m_r.classes )
        largest = std::max( largest, nc.clearance );

    for( const Pad& p : m_b.pads )
        largest = std::max( { largest, p.localClearance, p.thermalGap } );

    for( const Footprint& f : m_b.footprints )
        largest = std::max( largest, f.localClearance );

    m_zones.resize( m_b.zones.size() );

    for( size_t i = 0; i < m_b.zones.size(); ++i )
    {
        const Zone& z = m_b.zones[i];
        largest = std::max( { largest, z.localClearance, z.thermalGap } );

        if( z.outline.size() < 3 )
            continue;

        ZoneShape& s = m_zones[i];
        NmPaths    outer, holes;
        AppendOutline( ToNm( z.outline ), outer );

        for( const Path& h : z.holes )
            AppendOutline( ToNm( h ), holes );

        s.outline = UnionOfOutlines( outer, {} );

        if( !holes.empty() )
            s.outline = Subtract( s.outline, holes );

        s.usable = !s.outline.empty();

        if( s.usable )
            s.box = Clipper2Lib::GetBounds( s.outline );
    }

    m_reach = largest * 1e6 + EXTRA_MARGIN + ARC_ERROR_NM;
}


void Filler::prepareBoardOutline()
{
    std::vector<Path> pieces, closed;

    for( const Shape& s : m_b.shapes )
    {
        if( s.decoration || s.layer < 0 || m_b.layers[(size_t) s.layer].kind != LayerKind::EDGE )
            continue;

        Path p = OutlinePiece( s );

        if( p.size() >= 2 )
            pieces.push_back( std::move( p ) );
    }

    Pt gap;

    if( pieces.empty() || !ChainOutlines( pieces, closed, &gap ) )
        return;

    NmPaths loops;

    for( const Path& p : closed )
        AppendOutline( ToNm( p ), loops );

    // a loop inside another one is a cutout
    Clipper2Lib::Clipper64 c;
    c.AddSubject( loops );
    c.Execute( Clipper2Lib::ClipType::Union, Clipper2Lib::FillRule::EvenOdd, m_board );
}


void Filler::addTexts()
{
    for( size_t i = 0; i < m_b.texts.size(); ++i )
    {
        const Text& t = m_b.texts[i];

        if( !t.visible || !isCopper( t.layer ) )
            continue;

        Obstacle o;
        o.kind = t.knockout ? Obstacle::KNOCKOUT : Obstacle::TEXT;
        o.index = (int) i;
        o.net = -1;
        o.footprint = t.footprint;

        for( const std::vector<Path>& glyph : t.renderCache )
        {
            if( glyph.empty() || glyph[0].size() < 3 )
                continue;

            Prim p;
            p.kind = Prim::POLYGON;
            p.poly = glyph[0];
            p.Finish();
            o.prims.push_back( std::move( p ) );
        }

        if( t.renderCache.empty() )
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
            StrokeFont::Get().Layout( m_b.ResolveText( t.text, t.footprint, t.layer ), L, strokes );

            for( const Path& s : strokes )
            {
                for( size_t k = 0; k + 1 < s.size(); ++k )
                {
                    Prim p;
                    p.kind = Prim::SEGMENT;
                    p.a = s[k];
                    p.b = s[k + 1];
                    p.r = t.thickness / 2;
                    p.Finish();
                    o.prims.push_back( std::move( p ) );
                }
            }
        }

        if( o.prims.empty() )
            continue;

        for( const Prim& p : o.prims )
        {
            for( const Pt& q : p.kind == Prim::POLYGON ? p.poly : Path { p.a, p.b } )
                o.textBox.add( RotatePt( q - t.pos, -t.angle ), p.r );
        }

        if( t.renderCache.empty() )
            allowForOtherFont( t, o.textBox );

        o.box = boxOf( o.prims );
        m_items[(size_t) t.layer].push_back( std::move( o ) );
    }
}


void Filler::prepareObstacles()
{
    const double ARC = 0.001; // arcs of tracks and graphics as segments, mm

    m_items.assign( m_b.layers.size(), {} );

    for( size_t i = 0; i < m_b.pads.size(); ++i )
    {
        const Pad& p = m_b.pads[i];
        bool       everywhere = p.attr == PadAttr::NPTH && hasHole( p );

        for( int layer : m_b.copperStack )
        {
            if( !everywhere && !contains( p.layers, layer ) )
                continue;

            Obstacle          o;
            std::vector<Prim> prims;
            o.kind = Obstacle::PAD;
            o.index = (int) i;
            o.net = p.net;
            o.footprint = p.footprint;
            PadPrims( p, PadGeomOnLayer( m_b, p, layer ), 0.0, prims );

            if( hasHole( p ) )
                prims.push_back( padHole( p ) );

            o.box = boxOf( prims );
            m_items[(size_t) layer].push_back( std::move( o ) );
        }
    }

    for( size_t i = 0; i < m_b.vias.size(); ++i )
    {
        const Via& v = m_b.vias[i];

        for( int layer : m_b.copperStack )
        {
            double size = 0;

            if( !ViaOnLayer( m_b, v, layer, &size ) )
                continue;

            Obstacle o;
            BBox     box;
            o.kind = Obstacle::VIA;
            o.index = (int) i;
            o.net = v.net;
            box.add( v.pos, std::max( size, v.drill ) / 2 );
            o.box = boxOf( box );
            m_items[(size_t) layer].push_back( std::move( o ) );
        }
    }

    auto addPrims = [&]( Obstacle& o, int layer, std::vector<Prim> prims )
    {
        if( prims.empty() )
            return;

        o.prims = std::move( prims );
        o.box = boxOf( o.prims );
        m_items[(size_t) layer].push_back( std::move( o ) );
    };

    for( size_t i = 0; i < m_b.tracks.size(); ++i )
    {
        const Track& t = m_b.tracks[i];

        if( !isCopper( t.layer ) )
            continue;

        Obstacle o;
        o.index = (int) i;
        o.net = t.net;
        Prim p;
        p.kind = Prim::SEGMENT;
        p.a = t.start;
        p.b = t.end;
        p.r = t.width / 2;
        p.Finish();
        addPrims( o, t.layer, { p } );
    }

    for( size_t i = 0; i < m_b.arcs.size(); ++i )
    {
        const ArcTrack& a = m_b.arcs[i];

        if( !isCopper( a.layer ) )
            continue;

        Obstacle o;
        o.index = (int) ( m_b.tracks.size() + i );
        o.net = a.net;
        Shape s;
        s.type = ShapeType::ARC;
        s.start = a.start;
        s.mid = a.mid;
        s.end = a.end;
        s.width = a.width + 2 * ARC;
        std::vector<Prim> prims;
        ShapePrims( s, prims, ARC );
        addPrims( o, a.layer, std::move( prims ) );
    }

    for( size_t i = 0; i < m_b.shapes.size(); ++i )
    {
        Shape s = m_b.shapes[i];

        if( s.layer < 0 || s.layer >= (int) m_b.layers.size() )
            continue;

        LayerKind kind = m_b.layers[(size_t) s.layer].kind;
        bool      edge = kind == LayerKind::EDGE;

        if( !edge && kind != LayerKind::MARGIN && kind != LayerKind::COPPER )
            continue;

        if( edge )
        {
            s.width = 0;
            s.filled = false;
        }

        if( s.type != ShapeType::SEGMENT && s.type != ShapeType::RECT && s.type != ShapeType::POLY )
            s.width += 2 * ARC_ERROR_NM / 1e6; // round ones are checked as polygons that may be this far off

        Obstacle o;
        o.kind = Obstacle::GRAPHIC;
        o.index = (int) i;
        o.net = s.net;
        o.footprint = s.footprint;
        ShapePrims( s, o.prims, ARC );

        if( o.prims.empty() )
            continue;

        o.box = boxOf( o.prims );

        if( kind == LayerKind::COPPER )
            m_items[(size_t) s.layer].push_back( std::move( o ) );
        else
            m_edges.push_back( std::move( o ) );
    }

    addTexts();
}


/// The zone that decides about a pad or via without copper on a layer: the highest one that its
/// hole (aRadius, mm) touches.
int Filler::zoneAt( const Pt& aPoint, double aRadius, int aLayer, int aNet ) const
{
    int           best = -1;
    const NmPoint p = ToNm( aPoint );
    const int64_t r = (int64_t) std::llround( aRadius * 1e6 );

    auto near = [&]( const NmPaths& outline )
    {
        for( const NmPath& path : outline )
        {
            for( size_t k = 0; k < path.size(); ++k )
            {
                if( PointSegmentDistance( aPoint, FromNm( path[k] ), FromNm( path[( k + 1 ) % path.size()] ) ) <= aRadius )
                    return true;
            }
        }

        return false;
    };

    for( size_t i = 0; i < m_b.zones.size(); ++i )
    {
        const Zone& z = m_b.zones[i];
        const ZoneShape& s = m_zones[i];

        if( z.keepout || z.teardrop || !s.usable || !contains( z.layers, aLayer ) || p.x < s.box.left - r
            || p.x > s.box.right + r || p.y < s.box.top - r || p.y > s.box.bottom + r )
            continue;

        if( best >= 0 )
        {
            const Zone& b = m_b.zones[(size_t) best];

            if( z.priority < b.priority || ( z.priority == b.priority && z.net != aNet ) )
                continue;
        }

        if( NmContains( s.outline )( p ) || near( s.outline ) )
            best = (int) i;
    }

    return best;
}


void Filler::prepareFlashing()
{
    m_copper.Build( m_b, false, false, 0.002, true, false );

    auto decide = [&]( ItemType type, int index, const Pt& pos, double radius, int net, int layer )
    {
        int zone = zoneAt( pos, radius, layer, net );

        if( zone < 0 )
            return;

        if( net > 0 && m_b.zones[(size_t) zone].net == net )
            m_forced.insert( flashKey( type, index, layer ) );
        else
            m_noZone.insert( flashKey( type, index, layer ) );
    };

    for( size_t i = 0; i < m_b.vias.size(); ++i )
    {
        const Via& v = m_b.vias[i];

        for( int layer : m_b.copperStack )
        {
            if( v.removeUnused && ViaOnLayer( m_b, v, layer ) && !( v.keepEnd && ( layer == v.layerA || layer == v.layerB ) ) )
                decide( ItemType::VIA, (int) i, v.pos, v.drill / 2, v.net, layer );
        }
    }

    for( size_t i = 0; i < m_b.pads.size(); ++i )
    {
        const Pad& p = m_b.pads[i];

        for( int layer : m_b.copperStack )
        {
            const bool end = layer == m_b.copperStack.front() || layer == m_b.copperStack.back();

            if( p.removeUnused && p.attr == PadAttr::PTH && contains( p.layers, layer ) && !( p.keepEnd && end ) )
                decide( ItemType::PAD, (int) i, p.pos, p.drill.x / 2, p.net, layer );
        }
    }
}


/// The pads and vias without copper on unused layers, each with the layers on which a fill of its
/// net reached it: there it keeps its copper. The zone may have had to stop before it.
void Filler::joinedLayers( std::vector<ZoneFlashing>& aOut ) const
{
    struct Item
    {
        NmPoint at;
        double  reach = 0;
        size_t  out = 0;
    };

    std::map<std::pair<int, int>, std::vector<Item>> wanted; // by net and layer
    std::vector<std::vector<int>>                    joined;

    auto add = [&]( ItemType type, int index, const Pt& pos, int net, double reach )
    {
        for( int layer : m_b.copperStack )
        {
            if( m_forced.count( flashKey( type, index, layer ) ) )
                wanted[{ net, layer }].push_back( { ToNm( pos ), reach * 1e6 + ARC_ERROR_NM, aOut.size() } );
        }

        ZoneFlashing f;
        f.type = type;
        f.index = index;
        aOut.push_back( std::move( f ) );
    };

    for( size_t i = 0; i < m_b.vias.size(); ++i )
    {
        const Via& v = m_b.vias[i];

        if( v.removeUnused )
            add( ItemType::VIA, (int) i, v.pos, v.net, std::max( v.drill, v.size ) / 2 );
    }

    for( size_t i = 0; i < m_b.pads.size(); ++i )
    {
        const Pad& p = m_b.pads[i];

        if( p.removeUnused && p.attr == PadAttr::PTH )
            add( ItemType::PAD, (int) i, p.pos, p.net,
                 std::max( std::max( p.drill.x, p.drill.y ), std::min( p.geom.size.x, p.geom.size.y ) ) / 2 );
    }

    joined.resize( aOut.size() );

    for( auto& [key, items] : wanted )
    {
        NmPaths copper;
        double  reach = 0;

        for( const Job& j : m_jobs )
        {
            if( j.layer == key.second && zoneOf( j ).net == key.first )
                copper.insert( copper.end(), j.fill.begin(), j.fill.end() );
        }

        std::sort( items.begin(), items.end(), []( const Item& a, const Item& b ) { return a.at.y < b.at.y; } );
        std::vector<char> near( items.size(), 0 );
        const NmContains  inside( copper );

        for( size_t k = 0; k < items.size(); ++k )
        {
            near[k] = inside( items[k].at );
            reach = std::max( reach, items[k].reach );
        }

        for( const NmPath& path : copper )
        {
            for( size_t k = 0; k < path.size(); ++k )
            {
                const NmPoint& a = path[k];
                const NmPoint& b = path[( k + 1 ) % path.size()];
                const double   top = (double) std::min( a.y, b.y ) - reach, bottom = (double) std::max( a.y, b.y ) + reach;
                auto           it = std::lower_bound( items.begin(), items.end(), top,
                                                      []( const Item& i, double y ) { return (double) i.at.y < y; } );

                for( ; it != items.end() && (double) it->at.y <= bottom; ++it )
                {
                    char& hit = near[(size_t) ( it - items.begin() )];

                    if( !hit && PointSegmentDistance( FromNm( it->at ), FromNm( a ), FromNm( b ) ) * 1e6 <= it->reach )
                        hit = 1;
                }
            }
        }

        for( size_t k = 0; k < items.size(); ++k )
        {
            if( near[k] )
                joined[items[k].out].push_back( key.second );
        }
    }

    for( size_t i = 0; i < aOut.size(); ++i )
    {
        for( int layer : m_b.copperStack )
        {
            if( contains( joined[i], layer ) )
                aOut[i].layers.push_back( layer );
        }
    }
}


bool Filler::flashed( const Pad& aPad, int aIndex, int aLayer ) const
{
    if( !contains( aPad.layers, aLayer ) )
        return false;

    if( aPad.attr == PadAttr::NPTH )
    {
        return aPad.geom.size.x > aPad.drill.x + 1e-6
               || aPad.geom.size.y > std::max( aPad.drill.x, aPad.drill.y ) + 1e-6;
    }

    return m_forced.count( flashKey( ItemType::PAD, aIndex, aLayer ) ) > 0
           || !m_copper.HoleOnly( ItemType::PAD, aIndex, aLayer );
}


bool Filler::flashed( const Via& aVia, int aIndex, int aLayer ) const
{
    return m_forced.count( flashKey( ItemType::VIA, aIndex, aLayer ) ) > 0
           || !m_copper.HoleOnly( ItemType::VIA, aIndex, aLayer );
}


/// Is zone aA filled before aB, which then has to make room? Teardrops first, then by priority.
bool Filler::higher( int aA, int aB ) const
{
    const Zone& a = m_b.zones[(size_t) aA];
    const Zone& b = m_b.zones[(size_t) aB];

    if( a.teardrop != b.teardrop )
        return a.teardrop;

    if( a.priority != b.priority )
        return a.priority > b.priority;

    if( a.uuid != b.uuid )
        return a.uuid > b.uuid;

    return aA < aB && a.uuid.empty(); // old files without ids: by their order
}


void Filler::prepareJobs()
{
    for( size_t i = 0; i < m_b.zones.size(); ++i )
    {
        if( m_b.zones[i].keepout || !m_zones[i].usable )
            continue;

        for( int layer : m_b.copperStack )
        {
            if( !contains( m_b.zones[i].layers, layer ) )
                continue;

            Job j;
            j.zone = (int) i;
            j.layer = layer;
            m_jobs.push_back( std::move( j ) );
        }
    }

    for( size_t a = 0; a < m_jobs.size(); ++a )
    {
        Job&   low = m_jobs[a];
        NmRect near = grown( m_zones[(size_t) low.zone].box, m_reach + zoneOf( low ).minThickness * 1e6 );

        for( size_t b = 0; b < m_jobs.size(); ++b )
        {
            const Job& high = m_jobs[b];

            if( a == b || high.layer != low.layer || !overlap( near, m_zones[(size_t) high.zone].box ) )
                continue;

            const bool same = sameNet( zoneOf( low ), zoneOf( high ) );
            const bool first = higher( high.zone, low.zone );

            if( !same )
            {
                if( first )
                    low.above.push_back( (int) b );

                continue;
            }

            low.sameNear.push_back( (int) b );

            if( !first || zoneOf( high ).teardrop || zoneOf( low ).teardrop )
                continue;

            low.sameBefore.push_back( (int) b );

            if( zoneOf( high ).priority > zoneOf( low ).priority )
                low.sameAbove.push_back( (int) b );
        }
    }

    if( m_o.total )
        m_o.total->store( (int) m_jobs.size() );
}


// ---------------------------------------------------------------------------- rules

double Filler::overrideOf( const Pad& aPad ) const
{
    if( aPad.localClearance > 0 )
        return aPad.localClearance;

    if( aPad.footprint >= 0 )
        return std::max( 0.0, m_b.footprints[(size_t) aPad.footprint].localClearance );

    return 0.0;
}


/// The clearance (mm) between a zone and an item of net aNet (-1: an item that has no net).
double Filler::clearance( const Zone& aZone, int aNet, double aOverride ) const
{
    if( aOverride > 0 )
        return std::max( aOverride, m_r.minClearance );

    double c = std::max( { m_r.ClassOf( aZone.net ).clearance, aZone.localClearance, m_r.minClearance } );
    return aNet < 0 ? c : std::max( c, m_r.ClassOf( aNet ).clearance );
}


PadConnection Filler::connection( const Zone& aZone, const Pad& aPad ) const
{
    if( aZone.teardrop )
        return PadConnection::FULL;

    PadConnection c = aPad.zoneConnect;

    if( c == PadConnection::INHERITED && aPad.footprint >= 0 )
        c = m_b.footprints[(size_t) aPad.footprint].zoneConnect;

    if( c == PadConnection::INHERITED )
        c = aZone.padConnection;

    if( c == PadConnection::THT_THERMAL )
        c = aPad.attr == PadAttr::PTH ? PadConnection::THERMAL : PadConnection::FULL;

    return c;
}


/// The copper of a pad grown by aGrow nm.
void Filler::padShape( const Pad& aPad, int aLayer, double aGrow, NmPaths& aOut ) const
{
    const PadGeom&    geom = PadGeomOnLayer( m_b, aPad, aLayer );
    std::vector<Prim> prims;
    PadPrims( aPad, geom, 0.0, prims );

    if( geom.shape != PadShape::CUSTOM )
    {
        if( geom.shape == PadShape::CHAMFERED_RECT && aGrow > 0 )
            aGrow += ARC_ERROR_NM / 2; // KiCad's checks see such pads a little larger

        for( const Prim& p : prims )
            AppendPrim( p, aGrow, aOut );

        return;
    }

    // the pieces overlap, so that a concave place between them keeps its clearance too
    NmPaths shape;

    for( const Prim& p : prims )
        AppendPrim( p, 0, shape );

    shape = Union( shape );

    if( aGrow > 0 )
        shape = Offset( shape, aGrow + ARC_ERROR_NM, Corners::ROUND );

    if( geom.hullInZones )
        shape = { ConvexHull( shape ) };

    aOut.insert( aOut.end(), shape.begin(), shape.end() );
}


// ---------------------------------------------------------------------------- one zone

/// The area a zone may fill on a layer (aInside), and the same reaching a little into
/// neighbours of its net (aWithApron).
void Filler::outline( int aZone, int aLayer, NmPaths& aInside, NmPaths& aWithApron ) const
{
    const Zone&      z = m_b.zones[(size_t) aZone];
    const ZoneShape& own = m_zones[(size_t) aZone];
    NmPaths          merged = own.outline;

    if( !z.teardrop )
    {
        NmRect  near = grown( own.box, 1000 );
        NmPaths others;

        for( size_t i = 0; i < m_b.zones.size(); ++i )
        {
            const Zone& o = m_b.zones[i];

            if( (int) i == aZone || o.keepout || o.teardrop || !sameNet( z, o ) || !m_zones[i].usable
                || !contains( o.layers, aLayer ) || !overlap( near, m_zones[i].box ) )
                continue;

            // not when a higher zone of another net lies between them all round
            NmPaths walls;

            for( size_t k = 0; k < m_b.zones.size(); ++k )
            {
                const Zone& w = m_b.zones[k];

                if( !w.keepout && m_zones[k].usable && !sameNet( w, z ) && contains( w.layers, aLayer )
                    && overlap( own.box, m_zones[k].box ) && higher( (int) k, (int) i ) )
                    walls.insert( walls.end(), m_zones[k].outline.begin(), m_zones[k].outline.end() );
            }

            if( !walls.empty() && Subtract( own.outline, walls ).empty() )
                continue;

            others.insert( others.end(), m_zones[i].outline.begin(), m_zones[i].outline.end() );
        }

        if( !others.empty() )
            merged = UnionOfOutlines( merged, others );
    }

    if( !m_board.empty() )
        merged = IntersectionOfOutlines( merged, m_board );

    NmPaths smooth = merged;

    if( !z.teardrop && z.smoothing != Zone::Smoothing::NONE )
        smooth = SmoothCorners( merged, z.smoothingRadius * 1e6, z.smoothing == Zone::Smoothing::FILLET );

    aInside = Intersect( smooth, own.outline );
    aWithApron = Intersect( smooth, Offset( own.outline, z.minThickness * 1e6, Corners::ROUND ) );
}


/// Cuts the thermal reliefs out of aFill. aThermal: pads that get spokes; aApart: pads the zone
/// must stay away from; aSolidVias: discs of vias that a hatched zone joins without a relief.
void Filler::thermals( const Job& aJob, NmPaths& aFill, std::vector<Relief>& aThermal, std::vector<int>& aApart,
                       NmPaths& aSolidVias ) const
{
    const Zone&      z = zoneOf( aJob );
    const NmRect     zoneBox = m_zones[(size_t) aJob.zone].box;
    const NmContains inFill( aFill );
    NmPaths          cut;

    for( const Obstacle& o : m_items[(size_t) aJob.layer] )
    {
        if( !overlap( grown( o.box, m_reach ), zoneBox ) )
            continue;

        if( o.kind == Obstacle::VIA && z.hatch && !z.teardrop && z.net > 0 && o.net == z.net
            && !m_noZone.count( flashKey( ItemType::VIA, o.index, aJob.layer ) ) )
        {
            Prim   disc;
            double size = 0;
            ViaOnLayer( m_b, m_b.vias[(size_t) o.index], aJob.layer, &size );
            disc.kind = Prim::POINT;
            disc.a = m_b.vias[(size_t) o.index].pos;
            disc.r = size / 2;

            if( z.padConnection == PadConnection::THERMAL )
            {
                AppendPrim( disc, z.thermalGap * 1e6, cut );
                aThermal.push_back( { true, o.index } );
            }
            else if( z.padConnection != PadConnection::NONE )
            {
                AppendPrim( disc, 0, aSolidVias );
            }
        }

        if( o.kind != Obstacle::PAD )
            continue;

        const Pad& p = m_b.pads[(size_t) o.index];
        bool       noZone = m_noZone.count( flashKey( ItemType::PAD, o.index, aJob.layer ) ) > 0;

        if( p.net != z.net || ( !z.teardrop && ( z.net == 0 || noZone ) ) )
        {
            aApart.push_back( o.index );
            continue;
        }

        PadConnection c = connection( z, p );
        bool          copper = flashed( p, o.index, aJob.layer );

        if( c == PadConnection::THERMAL && !contains( p.layers, aJob.layer ) )
            c = PadConnection::NONE;

        if( c == PadConnection::THERMAL )
        {
            NmPaths shape;
            padShape( p, aJob.layer, 0, shape );
            bool meets = false;

            for( const NmPath& path : shape )
                meets = meets || std::any_of( path.begin(), path.end(), [&]( const NmPoint& q ) { return inFill( q ); } );

            if( meets || sidesMeet( aFill, shape ) )
            {
                padShape( p, aJob.layer, ( p.thermalGap >= 0 ? p.thermalGap : z.thermalGap ) * 1e6, cut );
                aThermal.push_back( { false, o.index } );
            }
        }
        else if( c == PadConnection::NONE )
        {
            double gap = std::max( 0.0, z.localClearance ) * 1e6;

            if( copper )
                padShape( p, aJob.layer, gap, cut );
            else if( hasHole( p ) )
                AppendPrim( padHole( p ), gap, cut );
        }
    }

    if( !cut.empty() )
        aFill = Subtract( aFill, Union( cut ) );
}


/// Hatched zones: a ring of copper round each relief, so that the spokes end in copper and not in
/// a hole of the grid.
NmPaths Filler::rings( const Job& aJob, const std::vector<Relief>& aThermal ) const
{
    const Zone& z = zoneOf( aJob );
    NmPaths     out;

    for( const Relief& r : aThermal )
    {
        NmPaths      outer, inner;
        const Pad*   p = r.via ? nullptr : &m_b.pads[(size_t) r.index];
        const double gap = p && p->thermalGap >= 0 ? p->thermalGap : z.thermalGap;
        double       width = p && p->thermalWidth > 0 ? std::max( p->thermalWidth, z.minThickness ) : z.thermalWidth;

        if( p )
        {
            const Pt& size = PadGeomOnLayer( m_b, *p, aJob.layer ).size;
            width = std::min( { width, std::fabs( size.x ), std::fabs( size.y ) } );

            if( width < z.minThickness - 1e-9 )
                continue;

            padShape( *p, aJob.layer, ( gap + width ) * 1e6, outer );
            padShape( *p, aJob.layer, gap * 1e6, inner );
        }
        else
        {
            Prim   disc;
            double size = 0;
            ViaOnLayer( m_b, m_b.vias[(size_t) r.index], aJob.layer, &size );
            width = std::min( width, size );

            if( width < z.minThickness - 1e-9 )
                continue;

            disc.kind = Prim::POINT;
            disc.a = m_b.vias[(size_t) r.index].pos;
            disc.r = size / 2;
            AppendPrim( disc, ( gap + width ) * 1e6, outer );
            AppendPrim( disc, gap * 1e6, inner );
        }

        NmPaths ring = Subtract( Union( outer ), Union( inner ) );
        out.insert( out.end(), ring.begin(), ring.end() );
    }

    return out.empty() ? out : Union( out );
}


/// The copper bridges from pads with a thermal relief into the zone: four per pad, from its
/// centre to a point just inside the zone. Point 3 of each is the one that has to meet copper.
void Filler::addSpokes( const Job& aJob, const std::vector<Relief>& aThermal, NmPaths& aSpokes ) const
{
    const Zone&  z = zoneOf( aJob );
    const double inZone = ( z.hatch ? z.hatchThickness : z.minThickness ) / 2 + ARC_ERROR_NM / 1e6;

    for( const Relief& r : aThermal )
    {
        Pad viaPad; // a via is joined like a round pad, but with level and upright spokes
        viaPad.geom.shape = PadShape::CIRCLE;

        if( r.via )
        {
            double size = 0;
            ViaOnLayer( m_b, m_b.vias[(size_t) r.index], aJob.layer, &size );
            viaPad.pos = m_b.vias[(size_t) r.index].pos;
            viaPad.geom.size = Pt( size, size );
        }

        const Pad&     p = r.via ? viaPad : m_b.pads[(size_t) r.index];
        const PadGeom& geom = PadGeomOnLayer( m_b, p, aJob.layer );
        const double   sx = std::fabs( geom.size.x ), sy = std::fabs( geom.size.y );
        double         width = p.thermalWidth > 0 ? std::max( p.thermalWidth, z.minThickness ) : z.thermalWidth;
        width = std::min( width, std::min( sx, sy ) );

        if( width < z.minThickness - 1e-9 )
            continue;

        // the box of the pad as if it was not turned
        Pad flat = p;
        flat.pos = Pt();
        flat.angle = 0;
        PadGeom shape = geom;
        shape.offset = Pt();
        std::vector<Prim> prims;
        PadPrims( flat, shape, 0.0, prims );
        BBox box;

        for( const Prim& q : prims )
            box.add( q.box );

        const double gap = ( p.thermalGap >= 0 ? p.thermalGap : z.thermalGap ) + inZone;
        const Pt     centre( ( box.minX + box.maxX ) / 2, ( box.minY + box.maxY ) / 2 );
        const double hx = ( box.maxX - box.minX ) / 2 + gap, hy = ( box.maxY - box.minY ) / 2 + gap;
        const bool   round = geom.shape == PadShape::CIRCLE || ( geom.shape == PadShape::OVAL && std::fabs( sx - sy ) < 1e-9 );
        const bool   diagonal = geom.shape == PadShape::CIRCLE
                              || ( geom.shape == PadShape::CUSTOM && geom.anchor == PadShape::CIRCLE );
        const double angle = std::isnan( p.thermalAngle ) ? ( diagonal && !r.via ? 45.0 : 90.0 ) : p.thermalAngle;
        const Pt     at = p.pos + RotatePt( geom.offset, p.angle );

        for( int k = 0; k < 4; ++k )
        {
            // round pads: built level and turned afterwards, the box would be too far out else
            const double direction = ( round ? 0.0 : angle ) + 90.0 * k;
            const Pt     ray = RotatePt( Pt( 1, 0 ), direction );
            const double tx = std::fabs( ray.x ) > 1e-9 ? hx / std::fabs( ray.x ) : 1e300;
            const double ty = std::fabs( ray.y ) > 1e-9 ? hy / std::fabs( ray.y ) : 1e300;
            const double length = std::min( tx, ty );
            const Pt     end = centre + Pt( ray.x * length, ray.y * length );
            const Pt     side( -ray.y * width / 2, ray.x * width / 2 );
            NmPath       spoke;

            for( Pt q : { centre + side, centre - side, end - side, end, end + side } )
            {
                if( round )
                    q = RotatePt( q, angle );

                spoke.push_back( ToNm( RotatePt( q, p.angle ) + at ) );
            }

            aSpokes.push_back( std::move( spoke ) );
        }
    }
}


/// Copper graphics of a net tie that touch a pad of the zone's net belong to that net.
bool Filler::tiedGraphic( const Obstacle& aItem, const Zone& aZone, int aLayer ) const
{
    if( aItem.footprint < 0 || m_b.footprints[(size_t) aItem.footprint].netTieGroups.empty() )
        return false;

    CuShape graphic;
    graphic.prims = aItem.prims;
    graphic.Finish();

    for( const Obstacle& o : m_items[(size_t) aLayer] )
    {
        if( o.kind != Obstacle::PAD || o.footprint != aItem.footprint || o.net != aZone.net )
            continue;

        const Pad& p = m_b.pads[(size_t) o.index];
        CuShape    pad;
        PadPrims( p, PadGeomOnLayer( m_b, p, aLayer ), 0.0, pad.prims );
        pad.Finish();

        if( ShapeDistance( graphic, pad ) <= 0 )
            return true;
    }

    return false;
}


/// Everything but other zones that the fill must keep away from, grown by its clearance.
NmPaths Filler::clearances( const Job& aJob, const std::vector<int>& aApart ) const
{
    const Zone&  z = zoneOf( aJob );
    const NmRect near = grown( m_zones[(size_t) aJob.zone].box, m_reach );
    NmPaths      cut;

    for( int index : aApart )
    {
        const Pad&   p = m_b.pads[(size_t) index];
        const double own = overrideOf( p );
        const bool   copper = flashed( p, index, aJob.layer );
        const bool   plated = hasHole( p ) && p.attr == PadAttr::PTH;
        double       gap = copper || plated ? clearance( z, p.net, own ) : -1;

        if( copper )
            padShape( p, aJob.layer, gap * 1e6 + EXTRA_MARGIN, cut );

        if( !hasHole( p ) )
            continue;

        gap = std::max( { p.attr == PadAttr::NPTH ? -1.0 : gap, own, m_r.minHoleClearance } );

        if( p.attr == PadAttr::NPTH && p.drillOval )
            gap = std::max( gap, m_r.copperEdgeClearance ); // a slot is milled like the board edge

        AppendPrim( padHole( p ), gap * 1e6 + EXTRA_MARGIN, cut );
    }

    for( const Obstacle& o : m_items[(size_t) aJob.layer] )
    {
        if( o.kind == Obstacle::PAD || !overlap( near, o.box ) )
            continue;

        bool same = o.net == z.net && ( z.net != 0 || z.teardrop );

        if( o.kind == Obstacle::VIA )
        {
            const Via& v = m_b.vias[(size_t) o.index];

            if( same && !m_noZone.count( flashKey( ItemType::VIA, o.index, aJob.layer ) ) )
                continue;

            double size = v.size, gap = clearance( z, v.net, 0 );
            ViaOnLayer( m_b, v, aJob.layer, &size );
            Prim p;
            p.kind = Prim::POINT;
            p.a = v.pos;
            p.r = size / 2;

            if( flashed( v, o.index, aJob.layer ) )
                AppendPrim( p, gap * 1e6 + EXTRA_MARGIN, cut );

            p.r = v.drill / 2;

            if( v.drill > 0 )
                AppendPrim( p, std::max( gap, m_r.minHoleClearance ) * 1e6 + EXTRA_MARGIN, cut );

            continue;
        }

        if( same || ( ( o.kind == Obstacle::GRAPHIC || o.kind == Obstacle::TEXT ) && tiedGraphic( o, z, aJob.layer ) ) )
            continue;

        double gap = o.kind == Obstacle::KNOCKOUT ? 0.0 : clearance( z, o.net, 0 ) * 1e6 + EXTRA_MARGIN;

        if( o.kind == Obstacle::TEXT )
        {
            const Text&  t = m_b.texts[(size_t) o.index];
            const double g = ( gap + ARC_ERROR_NM ) / 1e6;
            const BBox&  b = o.textBox;
            NmPath       box;

            for( const Pt& q : { Pt( b.minX - g, b.minY - g ), Pt( b.maxX + g, b.minY - g ), Pt( b.maxX + g, b.maxY + g ),
                                 Pt( b.minX - g, b.maxY + g ) } )
                box.push_back( ToNm( t.pos + RotatePt( q, t.angle ) ) );

            AppendOutline( std::move( box ), cut );
            continue;
        }

        for( const Prim& p : o.prims )
            AppendPrim( p, gap, cut );
    }

    for( const Obstacle& o : m_edges )
    {
        if( !overlap( near, o.box ) )
            continue;

        for( const Prim& p : o.prims )
            AppendPrim( p, std::max( 0.0, m_r.copperEdgeClearance ) * 1e6 + EXTRA_MARGIN, cut );
    }

    // rule areas that keep copper out
    for( size_t i = 0; i < m_b.zones.size() && !z.teardrop; ++i )
    {
        const Zone& k = m_b.zones[i];

        if( k.keepout && k.keepoutCopper && m_zones[i].usable && contains( k.layers, aJob.layer ) && overlap( near, m_zones[i].box ) )
            cut.insert( cut.end(), m_zones[i].outline.begin(), m_zones[i].outline.end() );
    }

    return Union( cut );
}


/// The fills of higher zones of other nets, grown by the clearance.
NmPaths Filler::higherZones( const Job& aJob ) const
{
    const Zone& z = zoneOf( aJob );
    NmPaths     cut;

    for( int i : aJob.above )
    {
        const Job&  h = m_jobs[(size_t) i];
        const Zone& o = zoneOf( h );

        if( h.fill.empty() )
            continue;

        double  gap = std::max( clearance( z, o.net, 0 ), o.localClearance );
        NmPaths g = Offset( h.fill, gap * 1e6 + EXTRA_MARGIN + ARC_ERROR_NM, Corners::ROUND );
        cut.insert( cut.end(), g.begin(), g.end() );
    }

    return cut.empty() ? cut : Union( cut );
}


/// Takes out pieces of shrunk copper that are smaller than aWidth both ways.
void Filler::dropSmall( NmPaths& aFill, double aWidth ) const
{
    NmPaths kept;

    for( const NmPiece& p : Pieces( aFill ) )
    {
        NmRect b = p.Box();

        if( (double) std::max( b.right - b.left, b.bottom - b.top ) >= aWidth )
            AppendPiece( p, kept );
    }

    aFill = std::move( kept );
}


/// Grows shrunk copper back. Necks that are a little too narrow, but short, come back as well.
NmPaths Filler::regrow( const NmPaths& aShrunk, const Zone& aZone ) const
{
    const double half = halfWidth( aZone );
    NmPaths      out = Offset( aShrunk, half, Corners::ROUND );
    NmPaths      necks;

    for( const auto& [a, b] : NearCorners( aShrunk, aZone.minThickness * 1e6 ) )
    {
        Prim p;
        p.kind = Prim::SEGMENT;
        p.a = FromNm( a );
        p.b = FromNm( b );
        AppendPrim( p, half, necks );
    }

    return necks.empty() ? out : Union( out, necks );
}


/// After higher zones were cut out: copper that became too narrow goes as well.
void Filler::pruneAfterKnockout( NmPaths& aFill, const NmPaths& aApron, const Zone& aZone ) const
{
    const double half = halfWidth( aZone );

    if( half <= WIDTH_EPSILON || aFill.empty() )
        return;

    NmPaths shrunk = aApron.empty() ? aFill : Union( aFill, Offset( aApron, WIDTH_EPSILON, Corners::ROUND ) );
    shrunk = Offset( shrunk, -half, Corners::SQUARED );
    dropSmall( shrunk, aZone.minThickness * 1e6 );
    aFill = Intersect( regrow( shrunk, aZone ), aFill );
}


/// Splits the fill into its pieces, without crumbs.
void Filler::finish( Job& aJob ) const
{
    aJob.pieces = Pieces( aJob.fill );
    aJob.pieces.erase( std::remove_if( aJob.pieces.begin(), aJob.pieces.end(),
                                       []( const NmPiece& p ) { return p.Area() < ARC_ERROR_NM * ARC_ERROR_NM; } ),
                       aJob.pieces.end() );
    aJob.isolated.assign( aJob.pieces.size(), 0 );
    aJob.fill.clear();

    for( const NmPiece& p : aJob.pieces )
        AppendPiece( p, aJob.fill );
}


void Filler::fill( Job& aJob ) const
{
    const Zone&      z = zoneOf( aJob );
    const double     half = halfWidth( z );
    const bool       prune = half > WIDTH_EPSILON;
    NmPaths             inside, start, solidVias;
    std::vector<Relief> thermal;
    std::vector<int>    apart;
    outline( aJob.zone, aJob.layer, inside, start );

    NmPaths fill = start;
    thermals( aJob, fill, thermal, apart, solidVias );
    NmPaths cut = clearances( aJob, apart );
    NmPaths zones = higherZones( aJob );

    NmPaths hatchRings;

    if( z.hatch )
    {
        hatchRings = Intersect( rings( aJob, thermal ), start );
        fill = Union( fill, hatchRings );
    }

    NmPaths spokes;
    addSpokes( aJob, thermal, spokes );

    if( !spokes.empty() )
    {
        NmPaths copper = Subtract( Subtract( fill, cut ), zones );

        if( prune )
            copper = Offset( Offset( copper, -half, Corners::SQUARED ), half, Corners::SQUARED );

        const NmContains inCopper( copper );
        NmPaths          good;

        for( size_t i = 0; i < spokes.size(); ++i )
        {
            const NmPoint& tip = spokes[i][3];
            bool           ok = inCopper( tip );

            // or it meets the spoke of a neighbouring pad
            for( size_t k = 0; k < spokes.size() && !ok; ++k )
            {
                if( k / 4 != i / 4 && std::llabs( spokes[k][3].x - tip.x ) < 20000000 && std::llabs( spokes[k][3].y - tip.y ) < 20000000 )
                {
                    ok = Clipper2Lib::PointInPolygon( tip, spokes[k] ) != Clipper2Lib::PointInPolygonResult::IsOutside
                         && Clipper2Lib::PointInPolygon( spokes[k][3], spokes[i] ) != Clipper2Lib::PointInPolygonResult::IsOutside;
                }
            }

            if( ok )
                AppendOutline( spokes[i], good );
        }

        fill = Union( fill, good );
    }

    fill = Subtract( fill, cut );

    if( prune )
    {
        fill = Offset( fill, -half, Corners::SQUARED );
        dropSmall( fill, z.minThickness * 1e6 );
    }

    if( z.hatch )
    {
        aJob.solid = Subtract( Intersect( prune ? Offset( fill, half, Corners::ROUND ) : fill, inside ), cut );
        NmPaths protect = hatchRings;
        protect.insert( protect.end(), cut.begin(), cut.end() );
        // KiCad 10 may leave a via alone in the middle of a hole; here it keeps its copper around it
        protect.insert( protect.end(), solidVias.begin(), solidVias.end() );
        fill = CutHatch( fill, m_zones[(size_t) aJob.zone].outline, protect, z );

        if( prune )
            fill = Offset( fill, half, Corners::ROUND );

        fill = Union( fill, hatchRings );
    }
    else if( prune )
    {
        fill = regrow( fill, z );
    }

    // what growing and the spokes added must stay within the zone and off everything else
    for( const Relief& r : thermal )
    {
        if( !r.via && hasHole( m_b.pads[(size_t) r.index] ) )
            AppendPrim( padHole( m_b.pads[(size_t) r.index] ), 0, cut );
    }

    cut = Union( cut );
    aJob.before = Subtract( Intersect( fill, inside ), cut );
    aJob.apron = Subtract( Subtract( start, inside ), cut );
    fill = aJob.before;

    if( !zones.empty() )
    {
        fill = Subtract( fill, zones );
        pruneAfterKnockout( fill, Subtract( aJob.apron, zones ), z );
    }

    NmPaths same;

    for( int i : aJob.sameAbove )
    {
        const NmPaths& o = m_zones[(size_t) m_jobs[(size_t) i].zone].outline;
        same.insert( same.end(), o.begin(), o.end() );
    }

    if( !same.empty() )
        fill = Subtract( fill, Union( same ) );

    aJob.fill = std::move( fill );
    finish( aJob );
}


/// The fill after higher zones have changed: they take only what they really fill.
NmPaths Filler::refill( const Job& aJob ) const
{
    const Zone& z = zoneOf( aJob );
    NmPaths     fill = aJob.before;
    NmPaths     zones = higherZones( aJob );

    if( !zones.empty() )
    {
        fill = Subtract( fill, zones );

        if( z.hatch )
        {
            // a border along the new edge
            NmPaths border = Subtract( Offset( zones, z.minThickness * 1e6, Corners::ROUND ), zones );
            fill = Union( fill, Intersect( border, aJob.solid ) );
        }

        pruneAfterKnockout( fill, Subtract( aJob.apron, zones ), z );
    }

    NmPaths same;

    for( int i : aJob.sameBefore )
    {
        const Job&     h = m_jobs[(size_t) i];
        const bool     outline = zoneOf( h ).hatch && zoneOf( h ).priority > z.priority;
        const NmPaths& o = outline ? m_zones[(size_t) h.zone].outline : h.fill;
        same.insert( same.end(), o.begin(), o.end() );
    }

    if( !same.empty() )
        fill = Subtract( fill, Union( same ) );

    return fill;
}


// ---------------------------------------------------------------------------- islands

/// Marks the pieces that are connected to no pad of their net.
void Filler::findIslands()
{
    std::vector<std::vector<ZoneFill>> fills( m_b.zones.size() );
    std::vector<std::pair<int, int>>   where; // job, piece of each polygon, in the order of the fills

    std::vector<std::vector<int>> jobsOf( m_b.zones.size() );

    for( size_t j = 0; j < m_jobs.size(); ++j )
        jobsOf[(size_t) m_jobs[j].zone].push_back( (int) j );

    for( size_t z = 0; z < m_b.zones.size(); ++z )
    {
        for( int j : jobsOf[z] )
        {
            ZoneFill f;
            f.layer = m_jobs[(size_t) j].layer;

            for( size_t k = 0; k < m_jobs[(size_t) j].pieces.size(); ++k )
            {
                Path p;

                for( const NmPoint& q : Fracture( m_jobs[(size_t) j].pieces[k] ) )
                    p.push_back( FromNm( q ) );

                f.polys.push_back( std::move( p ) );
                where.emplace_back( j, (int) k );
            }

            fills[z].push_back( std::move( f ) );
        }
    }

    std::vector<char> orphan;
    ComputeOrphanFills( m_b, fills, orphan );

    for( size_t i = 0; i < where.size() && i < orphan.size(); ++i )
        m_jobs[(size_t) where[i].first].isolated[(size_t) where[i].second] = orphan[i];
}


/// Removes unconnected pieces as each zone asks for. aChanged: the jobs that lost something.
bool Filler::removeIslands( const std::vector<int>& aJobs, std::vector<int>& aChanged )
{
    aChanged.clear();

    for( int j : aJobs )
    {
        Job&        job = m_jobs[(size_t) j];
        const Zone& z = zoneOf( job );

        if( job.keepIslands || z.islands == Zone::Islands::NEVER )
            continue;

        size_t kept = 0;

        for( size_t i = 0; i < job.pieces.size(); ++i )
        {
            bool go = job.isolated[i]
                      && ( z.islands == Zone::Islands::ALWAYS || job.pieces[i].Area() < z.islandAreaMin * 1e12 );

            if( go )
            {
                ++m_removed;
                continue;
            }

            if( kept != i )
            {
                job.pieces[kept] = std::move( job.pieces[i] );
                job.isolated[kept] = job.isolated[i];
            }

            ++kept;
        }

        if( kept == job.pieces.size() )
            continue;

        job.pieces.resize( kept );
        job.isolated.resize( kept );
        job.fill.clear();

        for( const NmPiece& p : job.pieces )
            AppendPiece( p, job.fill );

        aChanged.push_back( j );
    }

    return !aChanged.empty();
}


/// Removes pieces that lie mostly outside the board.
void Filler::offBoard( Job& aJob ) const
{
    if( m_board.empty() )
        return;

    const double least = 3 * std::pow( zoneOf( aJob ).minThickness * 1e6, 2 );

    for( size_t i = aJob.pieces.size(); i-- > 0; )
    {
        double area = aJob.pieces[i].Area();

        if( area < least )
            continue;

        NmPaths p;
        AppendPiece( aJob.pieces[i], p );

        if( Clipper2Lib::Area( Intersect( p, m_board ) ) < area / 2 )
        {
            aJob.pieces.erase( aJob.pieces.begin() + (long) i );
            aJob.isolated.erase( aJob.isolated.begin() + (long) i );
        }
    }
}


// ---------------------------------------------------------------------------- all zones

void Filler::parallel( const std::vector<int>& aJobs, const std::function<void( int )>& aWork )
{
    std::atomic<size_t> next { 0 };
    auto                run = [&]()
    {
        for( size_t i = next++; i < aJobs.size() && !cancelled(); i = next++ )
        {
            aWork( aJobs[i] );

            if( m_o.done )
                m_o.done->fetch_add( 1 );
        }
    };

    size_t count = m_o.threads > 0 ? (size_t) m_o.threads : std::max( 1u, std::thread::hardware_concurrency() );
    count = std::min( count, aJobs.size() );
    std::vector<std::thread> threads;

    for( size_t i = 1; i < count; ++i )
        threads.emplace_back( run );

    run();

    for( std::thread& t : threads )
        t.join();
}


bool Filler::Run( ZoneFillResult& aOut )
{
    aOut = ZoneFillResult();
    prepareZones();
    prepareBoardOutline();
    prepareObstacles();
    prepareFlashing();
    prepareJobs();

    // every job waits for the higher zones it has to make room for
    std::vector<char> done( m_jobs.size(), 0 );
    std::vector<int>  waiting( m_jobs.size() ), all( m_jobs.size() );

    for( size_t i = 0; i < m_jobs.size(); ++i )
        waiting[i] = all[i] = (int) i;

    while( !waiting.empty() )
    {
        std::vector<int> ready, later;

        for( int j : waiting )
        {
            const std::vector<int>& above = m_jobs[(size_t) j].above;
            bool ok = std::all_of( above.begin(), above.end(), [&]( int a ) { return done[(size_t) a] != 0; } );
            ( ok ? ready : later ).push_back( j );
        }

        if( ready.empty() )
            ready.swap( later ); // a circle of equal zones cannot happen, but must not hang

        parallel( ready, [&]( int j ) { fill( m_jobs[(size_t) j] ); } );

        if( cancelled() )
            return false;

        for( int j : ready )
            done[(size_t) j] = 1;

        waiting = std::move( later );
    }

    findIslands();

    // a zone without any connection stays: its net may not be routed yet
    std::vector<char> connected( m_b.zones.size(), 0 ), copper( m_b.zones.size(), 0 );

    for( const Job& j : m_jobs )
    {
        if( std::find( j.isolated.begin(), j.isolated.end(), 0 ) != j.isolated.end() )
            connected[(size_t) j.zone] = 1;

        if( !j.pieces.empty() )
            copper[(size_t) j.zone] = 1;
    }

    // but not one that lies hidden under another zone of its net
    for( Job& j : m_jobs )
        j.keepIslands = !connected[(size_t) j.zone] && ( copper[(size_t) j.zone] || j.sameBefore.empty() );

    std::vector<int> changed;
    removeIslands( all, changed );

    // where two zones of a net overlap, the lower one fills what the higher one left free
    for( size_t i = 0; i < m_jobs.size(); ++i )
    {
        for( int a : m_jobs[i].sameAbove )
        {
            if( !m_jobs[i].before.empty() && !m_jobs[(size_t) a].fill.empty() )
                changed.push_back( a );
        }
    }

    for( int pass = 0; pass < MAX_REFILLS && !changed.empty(); ++pass )
    {
        std::vector<char> wanted( m_jobs.size(), 0 );

        for( int c : changed )
        {
            wanted[(size_t) c] = 1;

            for( int i : m_jobs[(size_t) c].sameNear )
                wanted[(size_t) i] = 1;
        }

        for( size_t i = 0; i < m_jobs.size(); ++i )
        {
            const std::vector<int>& above = m_jobs[i].above;

            if( std::any_of( above.begin(), above.end(),
                             [&]( int a ) { return std::find( changed.begin(), changed.end(), a ) != changed.end(); } ) )
                wanted[i] = 1;
        }

        std::vector<int>     again;
        std::vector<NmPaths> old, fresh( m_jobs.size() );

        for( size_t i = 0; i < m_jobs.size(); ++i )
        {
            if( !wanted[i] )
                continue;

            again.push_back( (int) i );
            old.push_back( m_jobs[i].fill );
        }

        // all of them see the fills of the pass before; what that changes comes in the next pass
        parallel( again, [&]( int j ) { fresh[(size_t) j] = refill( m_jobs[(size_t) j] ); } );

        if( cancelled() )
            return false;

        for( int j : again )
        {
            m_jobs[(size_t) j].fill = std::move( fresh[(size_t) j] );
            finish( m_jobs[(size_t) j] );
        }

        findIslands();
        std::vector<int> removed;
        removeIslands( again, removed );
        changed.clear();

        for( size_t i = 0; i < again.size(); ++i )
        {
            if( m_jobs[(size_t) again[i]].fill != old[i] )
                changed.push_back( again[i] );
        }
    }

    for( Job& j : m_jobs )
        offBoard( j );

    for( const Job& j : m_jobs )
    {
        ZoneLayerFill f;
        const Zone&   z = zoneOf( j );
        f.zone = j.zone;
        f.layer = j.layer;

        for( size_t i = 0; i < j.pieces.size(); ++i )
        {
            NmPaths piece;
            AppendPiece( j.pieces[i], piece );
            std::vector<NmPiece> parts { j.pieces[i] };

            // KiCad 5 and older draw the stored outline with a pen of the minimum width
            if( z.strokeFill )
                parts = Pieces( Offset( piece, -z.minThickness * 1e6 / 2, Corners::SQUARED ) );

            for( const NmPiece& part : parts )
            {
                Path p;

                for( const NmPoint& q : Fracture( part ) )
                    p.push_back( FromNm( q ) );

                f.polys.push_back( std::move( p ) );
                f.islands.push_back( j.isolated[i] );
            }
        }

        aOut.layers.push_back( std::move( f ) );
    }

    joinedLayers( aOut.flashing );
    aOut.removedIslands = m_removed;
    return true;
}

} // anonymous namespace


bool FillZones( const Board& aBoard, const DesignRules& aRules, const ZoneFillOptions& aOptions, ZoneFillResult& aResult )
{
    return Filler( aBoard, aRules, aOptions ).Run( aResult );
}

} // namespace kp
