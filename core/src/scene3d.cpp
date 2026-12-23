/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * The board in 3D, see scene3d.h.
 */
#include "scene3d.h"
#include "part_body.h"
#include "part_models.h"

#include "geom.h"
#include "mesh_acc.h"
#include "outline.h"
#include "pick.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <string>
#include <unordered_map>
#include <utility>

namespace kp
{

namespace
{

constexpr double RAD = 3.14159265358979323846 / 180;

/// A model of another file stands in for a lost one only when it meets the pads this well (see PadFit).
constexpr double GOOD_FIT = 0.75;

using Rgb = std::array<float, 3>;
using Mat = std::array<double, 12>; ///< 3 rows of 4
using Run = std::pair<uint32_t, uint32_t>; ///< first index, count

// stencil bits of a board face
constexpr uint8_t S_HOLE = 1;
constexpr uint8_t S_OPENING = 2;
constexpr uint8_t S_BOARD = 4;
constexpr uint8_t S_COPPER = 8;


Rgb rgb( int r, int g, int b )
{
    return { float( r ) / 255, float( g ) / 255, float( b ) / 255 };
}


Rgb mix( const Rgb& a, const Rgb& b, float t )
{
    return { a[0] + ( b[0] - a[0] ) * t, a[1] + ( b[1] - a[1] ) * t, a[2] + ( b[2] - a[2] ) * t };
}


std::array<uint8_t, 4> bytes( const Rgb& c, int aAlpha = 255 )
{
    return { uint8_t( std::lround( c[0] * 255 ) ), uint8_t( std::lround( c[1] * 255 ) ),
             uint8_t( std::lround( c[2] * 255 ) ), uint8_t( aAlpha ) };
}


std::string lower( std::string s )
{
    for( char& c : s )
    {
        if( c >= 'A' && c <= 'Z' )
            c = char( c - 'A' + 'a' );
    }

    return s;
}


/// A stackup colour: one of KiCad's names or "#RRGGBB".
Rgb stackupColor( const std::string& aName, const Rgb& aDefault )
{
    std::string n = lower( aName );

    if( n.size() >= 7 && n[0] == '#' && n.find_first_not_of( "0123456789abcdef", 1 ) == std::string::npos )
    {
        auto part = [&]( size_t at ) { return int( std::stoul( n.substr( at, 2 ), nullptr, 16 ) ); };
        return rgb( part( 1 ), part( 3 ), part( 5 ) );
    }

    static const std::pair<const char*, Rgb> names[] = {
        { "green", rgb( 24, 92, 52 ) },   { "red", rgb( 158, 26, 26 ) },    { "blue", rgb( 22, 58, 140 ) },
        { "purple", rgb( 76, 30, 104 ) }, { "black", rgb( 26, 27, 29 ) },   { "white", rgb( 232, 234, 232 ) },
        { "yellow", rgb( 196, 164, 28 ) }
    };

    for( const auto& [name, color] : names )
    {
        if( n == name )
            return color;
    }

    return aDefault;
}


/// Bare copper as the finish leaves it.
Rgb finishColor( const std::string& aFinish )
{
    std::string f = lower( aFinish );

    for( const char* silver : { "hal", "hasl", "tin", "silver", "nickel" } )
    {
        if( f.find( silver ) != std::string::npos && f.find( "gold" ) == std::string::npos )
            return rgb( 188, 192, 196 );
    }

    if( f.find( "osp" ) != std::string::npos )
        return rgb( 200, 128, 84 );

    return rgb( 208, 172, 84 );
}


Mat multiply( const Mat& a, const Mat& b )
{
    Mat m {};

    for( size_t r = 0; r < 3; ++r )
    {
        for( size_t c = 0; c < 4; ++c )
        {
            m[r * 4 + c] = a[r * 4] * b[c] + a[r * 4 + 1] * b[4 + c] + a[r * 4 + 2] * b[8 + c]
                           + ( c == 3 ? a[r * 4 + 3] : 0 );
        }
    }

    return m;
}


Mat translation( double x, double y, double z )
{
    return { 1, 0, 0, x, 0, 1, 0, y, 0, 0, 1, z };
}


/// Right-handed rotation about an axis (0 = X, 1 = Y, 2 = Z).
Mat rotation( int aAxis, double aDeg )
{
    double c = std::cos( aDeg * RAD ), s = std::sin( aDeg * RAD );

    if( std::fmod( aDeg, 90.0 ) == 0 )
    {
        c = std::round( c );
        s = std::round( s );
    }

    if( aAxis == 0 )
        return { 1, 0, 0, 0, 0, c, -s, 0, 0, s, c, 0 };

    if( aAxis == 1 )
        return { c, 0, s, 0, 0, 1, 0, 0, -s, 0, c, 0 };

    return { c, -s, 0, 0, s, c, 0, 0, 0, 0, 1, 0 };
}


/// A drilled hole: its outline as a convex polygon, and the heights it runs between.
struct Hole
{
    Path   path;
    Pt     centre;
    double reach = 0;        ///< furthest point from the centre
    bool   front = true;     ///< open on the front side
    bool   back = true;
    bool   plated = true;
    bool   cut = false;      ///< crosses the board edge
    double from = 0, to = 0; ///< Z of the lower and the upper end
};


Path holePath( const Pt& aPos, double aAngle, Pt aSize )
{
    double r = std::min( aSize.x, aSize.y ) / 2;
    Pt     half( aSize.x / 2 - r, aSize.y / 2 - r );
    bool   slot = half.x > 1e-9 || half.y > 1e-9;
    bool   alongX = half.x >= half.y;
    int    n = std::clamp( CircleSegments( r, 0.01 ), 12, 48 );
    Path   out;

    n += n % 2;

    // two half circles, each around one end of the slot (for a round hole both are the centre)
    for( int side : { 1, -1 } )
    {
        Pt  c = alongX ? Pt( half.x * side, 0 ) : Pt( 0, half.y * side );
        int from = side > 0 ? 0 : n / 2;

        for( int k = from; k < from + n / 2 + ( slot ? 1 : 0 ); ++k )
        {
            double a = ( ( alongX ? -90.0 : 0.0 ) + 360.0 * k / n ) * RAD;
            out.push_back( aPos + RotatePt( c + Pt( std::cos( a ) * r, std::sin( a ) * r ), aAngle ) );
        }
    }

    return out;
}


/// Triangles in the world frame without normals.
struct Soup
{
    std::vector<float>    pos;
    std::vector<uint32_t> idx;

    /// A wall along a line given in the board frame.
    void Wall( const Path& aLine, bool aClosed, double z0, double z1 )
    {
        uint32_t base = uint32_t( pos.size() / 3 ), n = uint32_t( aLine.size() );

        for( const Pt& p : aLine )
        {
            for( double z : { z0, z1 } )
                pos.insert( pos.end(), { float( p.x ), float( -p.y ), float( z ) } );
        }

        for( uint32_t k = 0; k + ( aClosed ? 0 : 1 ) < n; ++k )
        {
            uint32_t a = base + k * 2, b = base + ( k + 1 ) % n * 2;
            idx.insert( idx.end(), { a, b, b + 1, a, b + 1, a + 1 } );
        }
    }

    /// A flat convex polygon.
    void Floor( const Path& aLine, double z )
    {
        uint32_t base = uint32_t( pos.size() / 3 );

        for( const Pt& p : aLine )
            pos.insert( pos.end(), { float( p.x ), float( -p.y ), float( z ) } );

        for( uint32_t k = 2; k < aLine.size(); ++k )
            idx.insert( idx.end(), { base, base + k - 1, base + k } );
    }
};


class Builder
{
public:
    Builder( const Board& aBoard, const Mesh& aMesh, const LibPack* aModels, const PartModels* aOwn, Scene3D& aOut ) :
            m_board( aBoard ),
            m_mesh( aMesh ),
            m_models( aModels ),
            m_own( aOwn ),
            m_out( aOut )
    {
    }

    void Build()
    {
        m_thickness = m_board.thickness > 0.05 && m_board.thickness < 50 ? m_board.thickness : 1.6;
        m_out.thickness = m_thickness;

        colors();
        outline();
        holes();
        face( true );
        face( false );
        solids();
        parts();
        splitClear();
        bounds();
    }

private:
    void colors()
    {
        m_bare = finishColor( m_board.stackup.copperFinish );
        m_maskColor[0] = m_maskColor[1] = rgb( 24, 92, 52 );
        m_silkColor[0] = m_silkColor[1] = rgb( 240, 240, 236 );

        for( const StackupLayer& l : m_board.stackup.layers )
        {
            size_t side = !l.name.empty() && l.name[0] == 'B' ? 1 : 0;

            if( l.name == "F.Mask" || l.name == "B.Mask" )
                m_maskColor[side] = stackupColor( l.color, m_maskColor[side] );
            else if( l.name == "F.SilkS" || l.name == "B.SilkS" || l.name == "F.Silkscreen" || l.name == "B.Silkscreen" )
                m_silkColor[side] = stackupColor( l.color, m_silkColor[side] );
        }

        m_out.maskColor = m_maskColor[0];
    }

    void outline()
    {
        std::vector<Path> pieces, closed;
        BBox              box;

        for( const Shape& s : m_board.shapes )
        {
            if( s.decoration || s.layer < 0 || m_board.layers[size_t( s.layer )].kind != LayerKind::EDGE )
                continue;

            Path p = OutlinePiece( s );

            for( const Pt& q : p )
                box.add( q );

            if( p.size() >= 2 )
                pieces.push_back( std::move( p ) );
        }

        Pt gap;
        m_out.outlineClosed = !pieces.empty() && ChainOutlines( pieces, closed, &gap );

        if( closed.empty() )
        {
            if( !box.valid() || box.maxX - box.minX < 1e-3 || box.maxY - box.minY < 1e-3 )
            {
                box = m_mesh.bounds;
                box.add( Pt( m_mesh.bounds.minX, m_mesh.bounds.minY ), 1 );
                box.add( Pt( m_mesh.bounds.maxX, m_mesh.bounds.maxY ), 1 );
            }

            closed.push_back( { Pt( box.minX, box.minY ), Pt( box.maxX, box.minY ), Pt( box.maxX, box.maxY ),
                                Pt( box.minX, box.maxY ) } );
        }

        m_loops = std::move( closed );

        // a loop inside an odd number of others is a cutout of the smallest one around it
        size_t              n = m_loops.size();
        std::vector<double> area( n );
        std::vector<int>    depth( n, 0 ), owner( n, -1 );

        for( size_t i = 0; i < n; ++i )
        {
            double twice = 0;

            for( size_t k = 0; k < m_loops[i].size(); ++k )
            {
                const Pt& p = m_loops[i][k];
                const Pt& q = m_loops[i][( k + 1 ) % m_loops[i].size()];
                twice += p.x * q.y - q.x * p.y;
            }

            area[i] = std::fabs( twice ) / 2;
        }

        for( size_t i = 0; i < n; ++i )
        {
            for( size_t j = 0; j < n; ++j )
            {
                if( i == j || area[j] <= area[i] || !PointInPolygon( m_loops[i][0], m_loops[j] ) )
                    continue;

                ++depth[i];

                if( owner[i] < 0 || area[j] < area[size_t( owner[i] )] )
                    owner[i] = int( j );
            }
        }

        Acc acc;

        for( size_t i = 0; i < n; ++i )
        {
            if( depth[i] % 2 )
                continue;

            std::vector<Path> rings { m_loops[i] };

            for( size_t j = 0; j < n; ++j )
            {
                if( depth[j] % 2 && owner[j] == int( i ) )
                    rings.push_back( m_loops[j] );
            }

            acc.polygon( rings );
        }

        m_face = append( acc );
        m_out.faceStart = m_face.first;
        m_out.faceCount = m_face.second;
    }

    bool onBoard( const Pt& p ) const
    {
        bool in = false;

        for( const Path& loop : m_loops )
            in ^= PointInPolygon( p, loop );

        return in;
    }

    void addHole( Hole aHole )
    {
        BBox box;

        for( const Pt& p : aHole.path )
            box.add( p );

        aHole.centre = Pt( ( box.minX + box.maxX ) / 2, ( box.minY + box.maxY ) / 2 );

        for( const Pt& p : aHole.path )
            aHole.reach = std::max( aHole.reach, std::hypot( p.x - aHole.centre.x, p.y - aHole.centre.y ) );

        m_holes.push_back( std::move( aHole ) );
    }

    void holes()
    {
        for( const Pad& p : m_board.pads )
        {
            Pt size = p.drill;

            if( !p.drillOval )
                size.y = size.x;

            if( size.x <= 0 || size.y <= 0 )
                continue;

            Hole h;
            h.path = holePath( p.pos, p.angle, size );
            h.plated = p.attr != PadAttr::NPTH;
            h.to = m_thickness;
            addHole( std::move( h ) );
        }

        const int last = int( m_board.copperStack.size() ) - 1;

        for( const Via& v : m_board.vias )
        {
            if( v.drill <= 0 )
                continue;

            int a = 0, b = last;

            if( v.layerA >= 0 && v.layerB >= 0 && m_board.layers[size_t( v.layerA )].kind == LayerKind::COPPER
                && m_board.layers[size_t( v.layerB )].kind == LayerKind::COPPER )
            {
                a = m_board.layers[size_t( v.layerA )].copperOrder;
                b = m_board.layers[size_t( v.layerB )].copperOrder;

                if( a > b )
                    std::swap( a, b );
            }

            Hole h;
            h.front = a <= 0;
            h.back = b >= last;

            if( !h.front && !h.back )
                continue; // buried: nothing to see

            h.path = holePath( v.pos, 0, Pt( v.drill, v.drill ) );
            h.to = last > 0 ? m_thickness * ( last - a ) / last : m_thickness;
            h.from = last > 0 ? m_thickness * ( last - b ) / last : 0;
            addHole( std::move( h ) );
        }
    }

    /// Adds flat triangles.
    Run append( const Acc& aAcc )
    {
        uint32_t base = uint32_t( m_out.flatVertices.size() / 2 ), start = uint32_t( m_out.flatIndices.size() );
        m_out.flatVertices.insert( m_out.flatVertices.end(), aAcc.v.begin(), aAcc.v.end() );

        for( uint32_t i : aAcc.i )
            m_out.flatIndices.push_back( base + i );

        return { start, uint32_t( aAcc.i.size() ) };
    }

    /// Copies what the 2D view draws on a layer.
    Run copyLayer( const std::string& aLayer )
    {
        uint32_t start = uint32_t( m_out.flatIndices.size() );

        for( const DrawGroup& g : m_mesh.groups )
        {
            // without labels; fully transparent groups only mask others in the 2D view
            if( m_mesh.slots[size_t( g.slot )].name != aLayer || g.kind > ItemKind::ZONE || g.indexCount == 0 || g.color[3] <= 0 )
                continue;

            const uint32_t* idx = &m_mesh.indices[g.indexStart];
            auto            range = std::minmax_element( idx, idx + g.indexCount );
            uint32_t        first = *range.first, last = *range.second;
            uint32_t        base = uint32_t( m_out.flatVertices.size() / 2 );

            m_out.flatVertices.insert( m_out.flatVertices.end(), m_mesh.vertices.begin() + ptrdiff_t( first ) * 2,
                                       m_mesh.vertices.begin() + ( ptrdiff_t( last ) + 1 ) * 2 );

            for( uint32_t k = 0; k < g.indexCount; ++k )
                m_out.flatIndices.push_back( base + idx[k] - first );
        }

        return { start, uint32_t( m_out.flatIndices.size() ) - start };
    }

    void face( bool aFront )
    {
        std::vector<FacePass>& passes = aFront ? m_out.front : m_out.back;
        const std::string      side = aFront ? "F." : "B.";
        const Rgb&             mask = m_maskColor[aFront ? 0 : 1];
        const Rgb              white = rgb( 255, 255, 255 );

        auto add = [&]( Run aRun, const Rgb& aColor, uint8_t aRef, uint8_t aTest, uint8_t aWrite )
        {
            FacePass p;
            p.indexStart = aRun.first;
            p.indexCount = aRun.second;
            p.z = float( aFront ? m_thickness : 0 );
            p.color = aColor;
            p.ref = aRef;
            p.test = aTest;
            p.write = aWrite;

            if( p.indexCount )
                passes.push_back( p );

            return p.indexCount != 0;
        };

        // the holes first: nothing is painted there
        Acc discs;

        for( const Hole& h : m_holes )
        {
            if( aFront ? h.front : h.back )
                discs.convex( h.path );
        }

        if( add( append( discs ), Rgb {}, S_HOLE, 0, S_HOLE ) )
            passes.back().colorWrite = false;

        // solder mask on the laminate, then on copper
        if( add( m_face, mask, S_BOARD, S_HOLE, S_BOARD ) )
            passes.back().depthWrite = true;

        add( copyLayer( side + "Cu" ), mix( mix( mask, white, 0.06f ), m_bare, 0.16f ), S_BOARD | S_COPPER,
             S_BOARD | S_HOLE, S_COPPER );

        // openings in the mask: laminate, and copper where there is some
        Run openings = copyLayer( side + "Mask" );
        Acc vias;

        for( const Via& v : m_board.vias )
        {
            int8_t own = aFront ? v.tentFront : v.tentBack;
            bool   tented = own >= 0 ? own != 0 : ( aFront ? m_board.viasTentedFront : m_board.viasTentedBack );

            if( !tented )
                vias.circle( v.pos, v.size / 2 );
        }

        openings.second += append( vias ).second;

        if( add( openings, rgb( 170, 152, 100 ), S_BOARD | S_OPENING, S_BOARD | S_HOLE, S_OPENING ) )
            add( openings, m_bare, S_BOARD | S_COPPER, S_BOARD | S_HOLE | S_COPPER, 0 );

        // fabs keep silkscreen off the openings
        add( copyLayer( side + "SilkS" ), m_silkColor[aFront ? 0 : 1], S_BOARD, S_BOARD | S_HOLE | S_OPENING, 0 );
    }

    /// The wall of one outline; holes across it (castellated pads) leave gaps.
    void edgeWall( const Path& aLoop, Soup& aOut )
    {
        std::vector<const Hole*> near;
        BBox                     box;

        for( const Pt& p : aLoop )
            box.add( p );

        for( Hole& h : m_holes )
        {
            if( h.centre.x < box.minX - h.reach || h.centre.x > box.maxX + h.reach || h.centre.y < box.minY - h.reach
                || h.centre.y > box.maxY + h.reach )
            {
                continue;
            }

            for( size_t k = 0; k < aLoop.size(); ++k )
            {
                if( PointSegmentDistance( h.centre, aLoop[k], aLoop[( k + 1 ) % aLoop.size()] ) < h.reach )
                {
                    near.push_back( &h );
                    h.cut = true;
                    break;
                }
            }
        }

        if( near.empty() )
        {
            aOut.Wall( aLoop, true, 0, m_thickness );
            return;
        }

        for( size_t k = 0; k < aLoop.size(); ++k )
        {
            Pt     a = aLoop[k], d = aLoop[( k + 1 ) % aLoop.size()] - a;
            double len2 = d.x * d.x + d.y * d.y;

            std::vector<std::pair<double, double>> gaps; // where the line is within a hole's circle

            for( const Hole* h : near )
            {
                Pt     f = a - h->centre;
                double half = f.x * d.x + f.y * d.y;
                double disc = half * half - len2 * ( f.x * f.x + f.y * f.y - h->reach * h->reach );

                if( len2 > 0 && disc > 0 )
                    gaps.push_back( { ( -half - std::sqrt( disc ) ) / len2, ( -half + std::sqrt( disc ) ) / len2 } );
            }

            std::sort( gaps.begin(), gaps.end() );
            gaps.push_back( { 1, 1 } );

            double at = 0;

            for( const auto& [from, to] : gaps )
            {
                if( std::min( from, 1.0 ) > at )
                    aOut.Wall( { a + d * at, a + d * std::min( from, 1.0 ) }, false, 0, m_thickness );

                at = std::max( at, to );
            }
        }
    }

    /// Board edge and hole walls.
    void solids()
    {
        Soup edge, plated, bare;

        for( const Path& loop : m_loops )
            edgeWall( loop, edge );

        for( const Hole& h : m_holes )
        {
            Soup& soup = h.plated ? plated : bare;

            if( !h.cut && !onBoard( h.centre ) )
                continue; // beside the board, e.g. on a frame that is not drawn

            if( !h.cut )
            {
                soup.Wall( h.path, true, h.from, h.to );
            }
            else
            {
                for( size_t k = 0; k < h.path.size(); ++k )
                {
                    Pt a = h.path[k], b = h.path[( k + 1 ) % h.path.size()];

                    if( onBoard( ( a + b ) * 0.5 ) )
                        soup.Wall( { a, b }, false, h.from, h.to );
                }
            }

            // the closed end of a blind via
            if( !h.front || !h.back )
                soup.Floor( h.path, h.front ? h.from : h.to );
        }

        Model3D solid;
        AddSmoothTriangles( solid, edge.pos, edge.idx, bytes( rgb( 160, 148, 92 ) ).data() );
        AddSmoothTriangles( solid, plated.pos, plated.idx, bytes( m_bare ).data() );
        AddSmoothTriangles( solid, bare.pos, bare.idx, bytes( rgb( 150, 138, 88 ) ).data() );
        UpdateBounds( solid );

        m_out.meshes.push_back( std::move( solid ) );
        m_out.instances.push_back( Instance3D() );
    }

    void parts()
    {
        std::unordered_map<int32_t, int> loaded; // pack item -> mesh, -1 = damaged
        std::map<std::string, int>       bodies; // shape of a part -> mesh, -1 = there is nothing to draw

        for( size_t f = 0; f < m_board.footprints.size(); ++f )
        {
            const Footprint& fp = m_board.footprints[f];
            bool             wanted = false, shown = false;

            // footprint frame: Y up, Z away from the board
            Mat place = multiply( translation( fp.pos.x, -fp.pos.y, fp.back ? 0 : m_thickness ), rotation( 2, fp.angle ) );

            if( fp.back )
                place = multiply( place, multiply( rotation( 1, 180 ), rotation( 2, 180 ) ) );

            for( const ModelRef& ref : fp.models )
            {
                if( ref.hidden || ref.path.empty() || replaced( fp, ref ) )
                    continue;

                wanted = true;

                Mat m = translation( ref.offset[0], ref.offset[1], ref.offset[2] );

                for( int axis : { 2, 1, 0 } )
                    m = multiply( m, rotation( axis, -ref.rotate[axis] ) );

                m = multiply( m, { ref.scale[0], 0, 0, 0, 0, ref.scale[1], 0, 0, 0, 0, ref.scale[2], 0 } );

                const int mesh = modelMesh( f, ref.path, loaded, m );

                if( mesh < 0 )
                    continue;

                addInstance( mesh, int( f ), multiply( place, m ) );
                shown = true;
            }

            m_out.parts += wanted;

            if( !wanted || shown )
                continue;

            // no model at hand: a body as the footprint suggests it, its height is a guess
            m_out.missing.push_back( fp.reference );

            const PartShape& part = shape( f );
            auto [body, first] = bodies.try_emplace( shapeKey( part ), -1 );

            if( first )
            {
                if( Model3D made = LikelyBody( part, m_thickness ); !made.indices.empty() )
                {
                    body->second = int( m_out.meshes.size() );
                    m_out.meshes.push_back( std::move( made ) );
                }
            }

            if( body->second >= 0 )
            {
                addInstance( body->second, int( f ), place );
                m_out.instances.back().box = true;
            }
        }
    }

    /// What the footprint tells about its part, in the frame of its models.
    const PartShape& shape( size_t aFootprint )
    {
        if( m_shapes.empty() )
            readShapes();

        return m_shapes[aFootprint];
    }

    void readShapes()
    {
        m_shapes.resize( m_board.footprints.size() );

        // models look at the part from its own side with Y up; the file keeps it as seen from the front
        auto local = [&]( int aFootprint, const Pt& p )
        {
            const Footprint& fp = m_board.footprints[size_t( aFootprint )];
            const Pt         q = RotatePt( p - fp.pos, -fp.angle );
            return Pt( q.x, fp.back ? q.y : -q.y );
        };

        for( size_t f = 0; f < m_shapes.size(); ++f )
        {
            const Footprint& fp = m_board.footprints[f];
            const BBox&      b = fp.localBox;
            m_shapes[f].name = fp.libId.substr( fp.libId.find( ':' ) + 1 );
            m_shapes[f].reference = fp.reference;
            m_shapes[f].outline.add( Pt( b.minX, fp.back ? b.minY : -b.minY ) );
            m_shapes[f].outline.add( Pt( b.maxX, fp.back ? b.maxY : -b.maxY ) );
        }

        for( const Pad& p : m_board.pads )
        {
            if( p.footprint < 0 || size_t( p.footprint ) >= m_shapes.size() )
                continue;

            const Footprint& fp = m_board.footprints[size_t( p.footprint )];
            PadSpot          spot;
            spot.number = p.number;
            spot.pos = local( p.footprint, p.pos + RotatePt( p.geom.offset, p.angle ) );
            spot.angle = fp.back ? fp.angle - p.angle : p.angle - fp.angle;
            spot.size = p.geom.size;
            spot.drill = p.drill;
            spot.copper = p.attr != PadAttr::NPTH;

            // a pad of paste or mask only is a part of its neighbour, one on the other side is not met
            const bool met = std::any_of( p.layers.begin(), p.layers.end(), [&]( int l ) {
                const Layer& layer = m_board.layers[size_t( l )];
                return layer.kind == LayerKind::COPPER && ( p.drill.x > 0 || layer.side == ( fp.back ? -1 : 1 ) );
            } );

            if( met || !spot.copper )
                m_shapes[size_t( p.footprint )].pads.push_back( std::move( spot ) );
        }

        for( const Shape& s : m_board.shapes )
        {
            if( s.footprint < 0 || size_t( s.footprint ) >= m_shapes.size() || s.layer < 0 )
                continue;

            const LayerKind kind = m_board.layers[size_t( s.layer )].kind;

            if( kind != LayerKind::FAB && kind != LayerKind::SILK )
                continue;

            PartShape& part = m_shapes[size_t( s.footprint )];
            BBox&      box = kind == LayerKind::FAB ? part.fab : part.silk;

            if( s.type == ShapeType::CIRCLE )
            {
                const double r = std::hypot( s.end.x - s.start.x, s.end.y - s.start.y );
                box.add( local( s.footprint, s.start ), r );

                if( kind == LayerKind::FAB )
                    part.round = std::max( part.round, 2 * r );
            }
            else if( s.type == ShapeType::POLY || s.type == ShapeType::BEZIER )
            {
                for( const Pt& p : s.poly )
                    box.add( local( s.footprint, p ) );
            }
            else
            {
                box.add( local( s.footprint, s.start ) );
                box.add( local( s.footprint, s.end ) );

                if( s.type == ShapeType::ARC )
                    box.add( local( s.footprint, s.mid ) );
            }
        }
    }

    /// Parts of one key look the same.
    static std::string shapeKey( const PartShape& aPart )
    {
        std::string key = aPart.name + '|' + aPart.reference.substr( 0, aPart.reference.find_first_of( "0123456789" ) );

        auto add = [&]( double v ) { key += ' ' + std::to_string( std::lround( v * 100 ) ); };

        for( const BBox* b : { &aPart.fab, &aPart.silk, &aPart.outline } )
        {
            if( !b->valid() )
                continue;

            for( double v : { b->minX, b->minY, b->maxX, b->maxY } )
                add( v );
        }

        for( const PadSpot& p : aPart.pads )
        {
            key += '|' + p.number;

            for( double v : { p.pos.x, p.pos.y, p.angle, p.size.x, p.size.y, p.drill.x } )
                add( v );
        }

        return key;
    }

    /// Whether a model of KiCad's library that does not exist (any more) stands beside the project's own
    /// file of the same name: found by its name it would be drawn twice, KiCad draws the project's.
    bool replaced( const Footprint& fp, const ModelRef& aRef ) const
    {
        auto nameOf = []( const std::string& aPath )
        {
            const size_t from = aPath.find_last_of( "/\\" ) + 1; // npos + 1 = 0
            return aPath.substr( from, aPath.rfind( '.' ) - from );
        };

        if( aRef.path.rfind( "${KI", 0 ) != 0 || aRef.path.rfind( "${KIPRJMOD}", 0 ) == 0
            || ( m_models && FindLibraryModel( *m_models, aRef.path ) >= 0 ) )
            return false;

        return std::any_of( fp.models.begin(), fp.models.end(), [&]( const ModelRef& other ) {
            return !other.hidden && other.path.rfind( "${KIPRJMOD}", 0 ) == 0 && nameOf( other.path ) == nameOf( aRef.path );
        } );
    }

    /// The mesh of a model, unpacked on first use; -1 when there is none. aPlace (model -> footprint) is what
    /// the file says; it is put right when another model stands in for the one it was made for.
    int modelMesh( size_t aFootprint, const std::string& aPath, std::unordered_map<int32_t, int>& aLoaded, Mat& aPlace )
    {
        int32_t item = m_models ? FindLibraryModel( *m_models, aPath ) : -1;

        if( item < 0 )
        {
            if( const Model3D* model = m_own ? m_own->Find( aPath ) : nullptr )
            {
                auto [own, first] = m_ownMeshes.try_emplace( model, int( m_out.meshes.size() ) );

                if( first )
                    m_out.meshes.push_back( *model );

                return own->second;
            }

            return m_models ? standIn( aFootprint, aPath, aLoaded, aPlace ) : -1;
        }

        return packMesh( item, aLoaded );
    }

    /// A model of KiCad's library in place of a file that is not at hand. The offset and the turn in the board
    /// belong to the lost file, whose origin may be elsewhere: the place at which it meets the pads best counts.
    int standIn( size_t aFootprint, const std::string& aPath, std::unordered_map<int32_t, int>& aLoaded, Mat& aPlace )
    {
        const PartShape& part = shape( aFootprint );
        std::string      key = shapeKey( part ) + '|' + aPath;

        for( double v : aPlace )
            key += ' ' + std::to_string( std::lround( v * 1000 ) );

        auto [known, first] = m_standIns.try_emplace( std::move( key ), -1, aPlace );

        if( first )
        {
            const int32_t        named = FindModel( *m_models, aPath );
            std::vector<int32_t> items;

            if( named >= 0 )
                items.push_back( named );
            else if( !part.pads.empty() )
                items = alike( aPath, part.name );

            double best = named >= 0 ? 0 : GOOD_FIT;

            for( int32_t item : items )
            {
                const int mesh = packMesh( item, aLoaded );

                if( mesh < 0 )
                    continue;

                // (without pads there is nothing to go by)
                const Model3D& model = m_out.meshes[size_t( mesh )];
                const double   given = part.pads.empty() ? 1 : PadFit( model, aPlace, part.pads );

                if( known->second.first < 0 ? given >= best : given > best + 0.05 )
                {
                    known->second = { mesh, aPlace };
                    best = given;
                }

                for( int quarter = 0; quarter < 4 && !part.pads.empty(); ++quarter )
                {
                    const Mat    turned = rotation( 2, 90 * quarter );
                    const double fit = PadFit( model, turned, part.pads );

                    if( fit > best + 0.05 )
                    {
                        known->second = { mesh, turned };
                        best = fit;
                    }
                }
            }
        }

        aPlace = known->second.second;
        return known->second.first;
    }

    /// Models whose name says the same as the lost file's or the footprint's: "sot23-6" and "SOT-23-6",
    /// "QFN-16-1EP_4x4mm_P0.65mm" and the same with the size of its thermal pad.
    std::vector<int32_t> alike( const std::string& aPath, const std::string& aFootprint )
    {
        const auto& items = m_models->Items();

        if( m_plain.empty() )
        {
            for( size_t i = 0; i < items.size(); ++i )
                m_plain.emplace_back( PlainPartName( items[i].name ), int32_t( i ) );

            std::sort( m_plain.begin(), m_plain.end() );
        }

        std::vector<int32_t> out;
        const size_t         slash = aPath.find_last_of( "/\\" ) + 1; // npos + 1 = 0

        for( std::string name : { aPath.substr( slash, aPath.rfind( '.' ) - slash ), aFootprint } )
        {
            // "C_0603_1608Metric_EIA": what follows the size is the owner's own
            for( bool cut = false;; cut = true )
            {
                const std::string plain = PlainPartName( name );

                if( plain.size() < 5 )
                    break;

                for( auto it = std::lower_bound( m_plain.begin(), m_plain.end(), std::pair( plain, int32_t( -1 ) ) );
                     it != m_plain.end() && it->first.rfind( plain, 0 ) == 0 && out.size() < 12; ++it )
                {
                    // a digit more is another part: SOT-23-6 is not SOT-23-60
                    if( it->first.size() > plain.size() && std::isdigit( (unsigned char) it->first[plain.size()] )
                        && std::isdigit( (unsigned char) plain.back() ) )
                        continue;

                    if( std::find( out.begin(), out.end(), it->second ) == out.end() )
                        out.push_back( it->second );
                }

                const size_t at = name.rfind( '_' );

                if( cut || at == std::string::npos || name.find( "Metric" ) >= at )
                    break;

                name.resize( at );
            }
        }

        return out;
    }

    int packMesh( int32_t item, std::unordered_map<int32_t, int>& aLoaded )
    {
        auto [entry, added] = aLoaded.try_emplace( item, -1 );

        if( added )
        {
            std::string data;
            Model3D     model;

            if( m_models->Read( item, data ) && DecodeModel( data, model ) )
            {
                entry->second = int( m_out.meshes.size() );
                m_out.meshes.push_back( std::move( model ) );
            }
        }

        return entry->second;
    }

    /// Clear faces of the models (the glass of a valve) get a mesh of their own: they are drawn last, blended.
    void splitClear()
    {
        const size_t meshes = m_out.meshes.size(), instances = m_out.instances.size();
        m_out.clear.assign( meshes, -1 );
        std::vector<bool> all( meshes, false );

        for( size_t k = 0; k < meshes; ++k )
        {
            Model3D& mesh = m_out.meshes[k];

            if( std::none_of( mesh.vertices.begin(), mesh.vertices.end(),
                                        []( const Vertex3& v ) { return v.color[3] < 255; } ) )
                continue;

            Model3D parts[2];

            for( int clear : { 0, 1 } )
            {
                std::vector<uint32_t> moved( mesh.vertices.size(), UINT32_MAX );

                for( size_t n = 0; n + 2 < mesh.indices.size(); n += 3 )
                {
                    const uint8_t alpha = mesh.vertices[mesh.indices[n]].color[3];

                    // (what is not to be seen at all is left out)
                    if( alpha == 0 || ( alpha < 255 ) != ( clear == 1 ) )
                        continue;

                    for( size_t q = n; q < n + 3; ++q )
                    {
                        uint32_t& to = moved[mesh.indices[q]];

                        if( to == UINT32_MAX )
                        {
                            to = uint32_t( parts[clear].vertices.size() );
                            parts[clear].vertices.push_back( mesh.vertices[mesh.indices[q]] );
                        }

                        parts[clear].indices.push_back( to );
                    }
                }

                UpdateBounds( parts[clear] );
            }

            all[k] = parts[0].indices.empty();
            mesh = std::move( parts[all[k] ? 1 : 0] );

            if( !all[k] && !parts[1].indices.empty() )
            {
                m_out.clear[k] = int( m_out.meshes.size() );
                m_out.meshes.push_back( std::move( parts[1] ) );
            }
        }

        m_out.clear.resize( m_out.meshes.size(), -1 );
        std::vector<Instance3D> split;
        split.reserve( instances );

        for( Instance3D& i : m_out.instances )
        {
            i.translucent = all[size_t( i.mesh )];
            split.push_back( i );

            if( const int clear = m_out.clear[size_t( i.mesh )]; clear >= 0 )
            {
                split.push_back( i );
                split.back().mesh = clear;
                split.back().translucent = split.back().clearPart = true;
            }
        }

        m_out.instances = std::move( split );
    }

    void addInstance( int aMesh, int aFootprint, const Mat& aMatrix )
    {
        Instance3D i;
        i.mesh = aMesh;
        i.footprint = aFootprint;

        for( size_t k = 0; k < 12; ++k )
            i.matrix[k] = float( aMatrix[k] );

        m_out.instances.push_back( i );
    }

    void bounds()
    {
        for( int axis = 0; axis < 3; ++axis )
        {
            m_out.min[axis] = 1e30f;
            m_out.max[axis] = -1e30f;
        }

        for( const Instance3D& i : m_out.instances )
        {
            const Model3D& mesh = m_out.meshes[size_t( i.mesh )];

            if( mesh.vertices.empty() )
                continue;

            for( int corner = 0; corner < 8; ++corner )
            {
                float p[3];

                for( int axis = 0; axis < 3; ++axis )
                    p[axis] = corner >> axis & 1 ? mesh.max[axis] : mesh.min[axis];

                for( size_t axis = 0; axis < 3; ++axis )
                {
                    const float* row = &i.matrix[axis * 4];
                    float        v = row[0] * p[0] + row[1] * p[1] + row[2] * p[2] + row[3];
                    m_out.min[axis] = std::min( m_out.min[axis], v );
                    m_out.max[axis] = std::max( m_out.max[axis], v );
                }
            }
        }
    }

    const Board&   m_board;
    const Mesh&    m_mesh;
    const LibPack* m_models;
    const PartModels* m_own;
    Scene3D&       m_out;

    std::unordered_map<const Model3D*, int> m_ownMeshes; ///< model of m_own -> mesh

    std::vector<PartShape>                         m_shapes;   ///< per footprint, read on first use
    std::map<std::string, std::pair<int, Mat>>     m_standIns; ///< mesh (-1 = none) and its place
    std::vector<std::pair<std::string, int32_t>>   m_plain;    ///< plain name -> pack item, sorted

    double            m_thickness = 1.6;
    Rgb               m_bare {}, m_maskColor[2], m_silkColor[2];
    std::vector<Path> m_loops;
    std::vector<Hole> m_holes;
    Run               m_face { 0, 0 };
};

} // namespace


namespace
{

/// The folder ("Package_SO") and name of a model path, without ".3dshapes" and the format: KiCad has
/// the same models as STEP and, before 10, as VRML. The name is empty when the path has none.
std::pair<std::string, std::string> splitModelPath( std::string aPath )
{
    std::replace( aPath.begin(), aPath.end(), '\\', '/' );

    size_t      slash = aPath.rfind( '/' );
    std::string file = slash == std::string::npos ? aPath : aPath.substr( slash + 1 );
    std::string folder = slash == std::string::npos ? std::string() : aPath.substr( 0, slash );
    size_t      dot = file.rfind( '.' );

    if( dot == std::string::npos || dot == 0 )
        return {};

    folder = folder.substr( folder.rfind( '/' ) + 1 );

    if( size_t end = folder.rfind( ".3dshapes" ); end != std::string::npos )
        folder.resize( end );

    return { folder, file.substr( 0, dot ) };
}


/// True when a path starts in KiCad's model folder: with its variable (KISYS3DMOD up to KiCad 5,
/// KICAD6_3DMODEL_DIR and so on later) or, in old boards, with nothing before the library.
bool inKiCadLibrary( const std::string& aPath )
{
    if( aPath.rfind( "${", 0 ) != 0 )
        return !aPath.empty() && aPath[0] != '/' && aPath[0] != '\\' && aPath.find( ':' ) == std::string::npos;

    size_t end = aPath.find( '}' );

    if( end == std::string::npos )
        return false;

    std::string var = aPath.substr( 2, end - 2 );

    if( var == "KISYS3DMOD" )
        return true;

    if( var.rfind( "KICAD", 0 ) != 0 )
        return false;

    size_t digits = var.find_first_not_of( "0123456789", 5 );
    return digits != std::string::npos && var.compare( digits, std::string::npos, "_3DMODEL_DIR" ) == 0;
}

} // namespace


int32_t FindLibraryModel( const LibPack& aModels, const std::string& aPath )
{
    if( !inKiCadLibrary( aPath ) )
        return -1;

    auto [folder, name] = splitModelPath( aPath );
    return name.empty() ? -1 : aModels.Find( folder + ":" + name );
}


int32_t FindModel( const LibPack& aModels, const std::string& aPath )
{
    auto [folder, name] = splitModelPath( aPath );

    if( name.empty() )
        return -1;

    if( int32_t item = aModels.Find( folder + ":" + name ); item >= 0 )
        return item;

    // a copy of KiCad's model in a folder of its own
    const auto& items = aModels.Items();

    for( size_t i = 0; i < items.size(); ++i )
    {
        if( items[i].name == name )
            return int32_t( i );
    }

    return -1;
}


void BuildScene3D( const Board& aBoard, const Mesh& aMesh, const LibPack* aModels, const PartModels* aOwn,
                   Scene3D& aOut )
{
    aOut = Scene3D();
    Builder( aBoard, aMesh, aModels, aOwn, aOut ).Build();
}


Model3D WholeMesh( const Scene3D& aScene, int aMesh )
{
    Model3D   out = aScene.meshes[size_t( aMesh )];
    const int clear = size_t( aMesh ) < aScene.clear.size() ? aScene.clear[size_t( aMesh )] : -1;

    if( clear < 0 )
        return out;

    const Model3D& more = aScene.meshes[size_t( clear )];
    const uint32_t base = uint32_t( out.vertices.size() );
    out.vertices.insert( out.vertices.end(), more.vertices.begin(), more.vertices.end() );

    for( uint32_t k : more.indices )
        out.indices.push_back( base + k );

    UpdateBounds( out );
    return out;
}

} // namespace kp
