/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Part models as triangles, see model3d.h.
 */
#include "model3d.h"

#include <zlib.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>

namespace kp
{

namespace
{

constexpr uint8_t  VERSION = 1;
constexpr int      FIFO = 16;
constexpr uint32_t MAX_TRIANGLES = 8u << 20;

/// Neighbouring faces that bend less than this are drawn as one round surface. KiCad's models are
/// tessellated in steps of at most 30 degrees; chamfers are mostly 45.
constexpr double SMOOTH_COS = 0.7660; // 40 degrees


void putVar( std::string& aOut, uint32_t aValue )
{
    while( aValue >= 0x80 )
    {
        aOut += char( ( aValue & 0x7F ) | 0x80 );
        aValue >>= 7;
    }

    aOut += char( aValue );
}


void putFloat( std::string& aOut, float aValue )
{
    uint32_t bits = 0;
    std::memcpy( &bits, &aValue, 4 );

    for( int shift = 0; shift < 32; shift += 8 )
        aOut += char( bits >> shift & 0xFF );
}


struct Reader
{
    const uint8_t* pos;
    const uint8_t* end;
    bool           ok = true;

    uint8_t Byte()
    {
        if( pos == end )
        {
            ok = false;
            return 0;
        }

        return *pos++;
    }

    uint32_t Var()
    {
        uint32_t value = 0;

        for( int shift = 0; shift < 35; shift += 7 )
        {
            uint8_t byte = Byte();
            value |= uint32_t( byte & 0x7F ) << ( shift < 32 ? shift : 31 );

            if( !( byte & 0x80 ) )
                return value;
        }

        ok = false;
        return 0;
    }

    float Float()
    {
        uint32_t bits = 0;

        for( int shift = 0; shift < 32; shift += 8 )
            bits |= uint32_t( Byte() ) << shift;

        float value = 0;
        std::memcpy( &value, &bits, 4 );
        return value;
    }

    /// A run of aSize bytes.
    Reader Take( size_t aSize )
    {
        if( aSize > size_t( end - pos ) )
        {
            ok = false;
            return { end, end, false };
        }

        Reader r { pos, pos + aSize };
        pos += aSize;
        return r;
    }
};


struct IPt
{
    int32_t v[3];

    bool operator==( const IPt& o ) const { return v[0] == o.v[0] && v[1] == o.v[1] && v[2] == o.v[2]; }
};

struct IPtHash
{
    size_t operator()( const IPt& p ) const
    {
        uint64_t h = uint64_t( uint32_t( p.v[0] ) ) * 0x9E3779B97F4A7C15ull;
        h = ( h ^ uint32_t( p.v[1] ) ) * 0xC2B2AE3D27D4EB4Full;
        h = ( h ^ uint32_t( p.v[2] ) ) * 0x165667B19E3779F9ull;
        return size_t( h ^ h >> 32 );
    }
};


/// An edge a triangle has left behind for its neighbour (from b to a there), and the corner
/// opposite to it, from which the position of the neighbour's third corner is guessed.
struct Edge
{
    uint32_t a = 0, b = 0, opposite = 0;
};

/// The last edges and corners; the coder and the decoder keep the same ones.
struct History
{
    Edge     edges[FIFO];
    uint32_t verts[FIFO] = {};
    int      edgeCount = 0, vertCount = 0; ///< filled entries
    int      edgeHead = 0, vertHead = 0;   ///< where the next one goes

    void PushEdge( uint32_t a, uint32_t b, uint32_t aOpposite )
    {
        edges[edgeHead] = { a, b, aOpposite };
        edgeHead = ( edgeHead + 1 ) % FIFO;
        edgeCount = std::min( edgeCount + 1, FIFO );
    }

    void PushVert( uint32_t v )
    {
        verts[vertHead] = v;
        vertHead = ( vertHead + 1 ) % FIFO;
        vertCount = std::min( vertCount + 1, FIFO );
    }

    /// aAge 0 = the latest
    const Edge& EdgeAt( int aAge ) const { return edges[( edgeHead + FIFO - 1 - aAge ) % FIFO]; }
    uint32_t    VertAt( int aAge ) const { return verts[( vertHead + FIFO - 1 - aAge ) % FIFO]; }
};

constexpr int NO_EDGE = 15;     ///< high half of a triangle code: no shared edge
constexpr int NEW_VERTEX = 0;   ///< a corner that has not been used before
constexpr int EXPLICIT = 15;    ///< a corner given by its number


/// Where a new corner is expected: after the last new one, at the shared edge, or across it.
IPt predict( int aMode, const std::vector<IPt>& aVerts, uint32_t aBase, const Edge* aEdge )
{
    if( aVerts.size() == aBase )
        return aVerts.empty() ? IPt { { 0, 0, 0 } } : aVerts.back();

    if( !aEdge || aMode == 0 )
        return aVerts.back();

    const IPt& a = aVerts[aEdge->a];
    const IPt& b = aVerts[aEdge->b];

    if( aMode == 1 )
        return b;

    const IPt& c = aVerts[aEdge->opposite];
    return { { a.v[0] + b.v[0] - c.v[0], a.v[1] + b.v[1] - c.v[1], a.v[2] + b.v[2] - c.v[2] } };
}


struct Streams
{
    std::string codes, extra, low[3], high[3];
};


/// Codes one part. aTris are corner numbers into aPoints; aVerts receives the points in coding order.
void encodePart( const std::vector<IPt>& aPoints, const std::vector<uint32_t>& aTris, int aMode,
                 std::vector<IPt>& aVerts, Streams& aOut )
{
    size_t triCount = aTris.size() / 3;

    auto key = []( uint32_t a, uint32_t b ) { return uint64_t( a ) << 32 | b; };

    // directed edge -> triangles with it
    std::vector<std::pair<uint64_t, uint32_t>> byEdge;
    byEdge.reserve( aTris.size() );

    for( size_t t = 0; t < triCount; ++t )
    {
        for( size_t k = 0; k < 3; ++k )
            byEdge.push_back( { key( aTris[t * 3 + k], aTris[t * 3 + ( k + 1 ) % 3] ), uint32_t( t ) } );
    }

    std::sort( byEdge.begin(), byEdge.end() );

    constexpr uint32_t    UNSEEN = ~0u;
    std::vector<char>     used( triCount, 0 );
    std::vector<uint32_t> number( aPoints.size(), UNSEEN );
    uint32_t              base = uint32_t( aVerts.size() );
    History               history; // corner numbers as written: base + order of first use
    std::vector<uint32_t> pointOf;  // written number - base -> point

    auto findNeighbour = [&]( uint32_t a, uint32_t b ) -> int64_t
    {
        uint64_t k = key( a, b );

        for( auto it = std::lower_bound( byEdge.begin(), byEdge.end(), std::make_pair( k, 0u ) );
             it != byEdge.end() && it->first == k; ++it )
        {
            if( !used[it->second] )
                return it->second;
        }

        return -1;
    };

    // writes one corner, returns its code
    auto corner = [&]( uint32_t aPoint, const Edge* aEdge, std::string& aExtra ) -> int
    {
        if( number[aPoint] == UNSEEN )
        {
            IPt guess = predict( aMode, aVerts, base, aEdge );
            IPt real = aPoints[aPoint];

            for( int axis = 0; axis < 3; ++axis )
            {
                int16_t  d = int16_t( uint16_t( real.v[axis] ) - uint16_t( guess.v[axis] ) );
                uint16_t z = uint16_t( uint16_t( d ) << 1 ) ^ uint16_t( d >> 15 );
                aOut.low[axis] += char( z & 0xFF );
                aOut.high[axis] += char( z >> 8 );
            }

            number[aPoint] = uint32_t( aVerts.size() );
            aVerts.push_back( real );
            pointOf.push_back( aPoint );
            history.PushVert( number[aPoint] );
            return NEW_VERTEX;
        }

        for( int age = 0; age < history.vertCount && age < EXPLICIT - 1; ++age )
        {
            if( history.VertAt( age ) == number[aPoint] )
                return age + 1;
        }

        putVar( aExtra, uint32_t( aVerts.size() ) - 1 - number[aPoint] );
        history.PushVert( number[aPoint] );
        return EXPLICIT;
    };

    size_t next = 0;

    for( size_t done = 0; done < triCount; ++done )
    {
        int64_t tri = -1;
        int     edgeAge = NO_EDGE;

        for( int age = 0; age < history.edgeCount && age < NO_EDGE && tri < 0; ++age )
        {
            const Edge& e = history.EdgeAt( age );
            tri = findNeighbour( pointOf[e.a - base], pointOf[e.b - base] );
            edgeAge = age;
        }

        if( tri < 0 )
        {
            edgeAge = NO_EDGE;

            while( used[next] )
                ++next;

            tri = int64_t( next );
        }

        used[size_t( tri )] = 1;

        uint32_t p[3] = { aTris[size_t( tri ) * 3], aTris[size_t( tri ) * 3 + 1], aTris[size_t( tri ) * 3 + 2] };

        if( edgeAge != NO_EDGE )
        {
            Edge e = history.EdgeAt( edgeAge );

            while( number[p[0]] != e.a || number[p[1]] != e.b )
                std::rotate( p, p + 1, p + 3 );

            int code = corner( p[2], &e, aOut.extra );
            aOut.codes += char( edgeAge << 4 | code );
        }
        else
        {
            size_t at = aOut.codes.size();
            aOut.codes.append( 2, '\0' );

            int c0 = corner( p[0], nullptr, aOut.extra );
            int c1 = corner( p[1], nullptr, aOut.extra );
            int c2 = corner( p[2], nullptr, aOut.extra );

            aOut.codes[at] = char( NO_EDGE << 4 | c0 );
            aOut.codes[at + 1] = char( c1 << 4 | c2 );
            history.PushEdge( number[p[1]], number[p[0]], number[p[2]] );
        }

        history.PushEdge( number[p[0]], number[p[2]], number[p[1]] );
        history.PushEdge( number[p[2]], number[p[1]], number[p[0]] );
    }
}


size_t packedSize( const std::string& aData )
{
    uLongf      size = compressBound( uLong( aData.size() ) );
    std::string out( size, '\0' );
    compress2( reinterpret_cast<Bytef*>( &out[0] ), &size, reinterpret_cast<const Bytef*>( aData.data() ),
               uLong( aData.size() ), 9 );
    return size;
}

} // namespace


std::string EncodeModel( const std::vector<ModelPart>& aParts )
{
    float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };

    for( const ModelPart& part : aParts )
    {
        for( size_t i = 0; i < part.corners.size(); ++i )
        {
            lo[i % 3] = std::min( lo[i % 3], part.corners[i] );
            hi[i % 3] = std::max( hi[i % 3], part.corners[i] );
        }
    }

    float extent = 0;

    for( int axis = 0; axis < 3; ++axis )
    {
        if( lo[axis] > hi[axis] )
            lo[axis] = hi[axis] = 0;

        extent = std::max( extent, hi[axis] - lo[axis] );
    }

    float step = std::max( MODEL_STEP, extent / 65535.0f );

    // join parts of one colour, with shared corners
    struct Job
    {
        const uint8_t*                                color;
        std::vector<IPt>                              points;
        std::unordered_map<IPt, uint32_t, IPtHash>    index;
        std::vector<uint32_t>                         tris;
    };

    std::vector<Job> jobs;

    for( const ModelPart& part : aParts )
    {
        auto it = std::find_if( jobs.begin(), jobs.end(), [&]( const Job& j ) { return !std::memcmp( j.color, part.color, 4 ); } );

        if( it == jobs.end() )
        {
            jobs.push_back( { part.color, {}, {}, {} } );
            it = jobs.end() - 1;
        }

        for( size_t t = 0; t + 9 <= part.corners.size(); t += 9 )
        {
            IPt p[3];

            for( size_t k = 0; k < 9; ++k )
            {
                int axis = int( k % 3 );
                p[k / 3].v[axis] = std::clamp( int32_t( std::lround( ( part.corners[t + k] - lo[axis] ) / step ) ), 0, 65535 );
            }

            // flat after rounding: nothing to see
            double ux = p[1].v[0] - p[0].v[0], uy = p[1].v[1] - p[0].v[1], uz = p[1].v[2] - p[0].v[2];
            double vx = p[2].v[0] - p[0].v[0], vy = p[2].v[1] - p[0].v[1], vz = p[2].v[2] - p[0].v[2];
            double nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;

            if( nx == 0 && ny == 0 && nz == 0 )
                continue;

            for( const IPt& q : p )
            {
                auto [entry, added] = it->index.try_emplace( q, uint32_t( it->points.size() ) );

                if( added )
                    it->points.push_back( q );

                it->tris.push_back( entry->second );
            }
        }
    }

    jobs.erase( std::remove_if( jobs.begin(), jobs.end(), []( const Job& j ) { return j.tris.empty(); } ), jobs.end() );

    std::string best;
    size_t      bestSize = 0;

    for( int mode = 0; mode < 3; ++mode )
    {
        std::string out;
        Streams     streams;

        out += 'M';
        out += char( VERSION );
        out += char( mode );
        putVar( out, uint32_t( jobs.size() ) );
        putFloat( out, step );

        for( float v : lo )
            putFloat( out, v );

        std::vector<IPt> verts;

        for( const Job& job : jobs )
        {
            size_t before = verts.size();
            encodePart( job.points, job.tris, mode, verts, streams );
            out.append( reinterpret_cast<const char*>( job.color ), 4 );
            putVar( out, uint32_t( verts.size() - before ) );
            putVar( out, uint32_t( job.tris.size() / 3 ) );
        }

        putVar( out, uint32_t( streams.codes.size() ) );
        out += streams.codes;
        putVar( out, uint32_t( streams.extra.size() ) );
        out += streams.extra;

        for( int axis = 0; axis < 3; ++axis )
        {
            out += streams.low[axis];
            out += streams.high[axis];
        }

        size_t size = packedSize( out );

        if( best.empty() || size < bestSize )
        {
            best = std::move( out );
            bestSize = size;
        }
    }

    return best;
}


bool DecodeModel( std::string_view aData, Model3D& aOut )
{
    aOut = Model3D();

    Reader in { reinterpret_cast<const uint8_t*>( aData.data() ),
                reinterpret_cast<const uint8_t*>( aData.data() ) + aData.size() };

    if( in.Byte() != 'M' || in.Byte() != VERSION )
        return false;

    int      mode = in.Byte();
    uint32_t partCount = in.Var();

    if( !in.ok || mode > 2 || partCount > aData.size() )
        return false;

    float step = in.Float();
    float origin[3] = { in.Float(), in.Float(), in.Float() };

    if( !( step > 0 && step < 1000 ) || !std::isfinite( origin[0] + origin[1] + origin[2] ) )
        return false;

    struct Part
    {
        uint8_t  color[4];
        uint32_t verts, tris;
    };

    std::vector<Part> parts( partCount );
    uint64_t          vertTotal = 0, triTotal = 0;

    for( Part& p : parts )
    {
        for( uint8_t& c : p.color )
            c = in.Byte();

        p.verts = in.Var();
        p.tris = in.Var();
        vertTotal += p.verts;
        triTotal += p.tris;
    }

    if( !in.ok || triTotal > MAX_TRIANGLES || vertTotal > aData.size() )
        return false;

    uint32_t codeSize = in.Var();
    Reader   codes = in.Take( codeSize );
    uint32_t extraSize = in.Var();
    Reader   extra = in.Take( extraSize );

    if( !in.ok || triTotal > codeSize || size_t( in.end - in.pos ) != vertTotal * 6 )
        return false;

    const uint8_t* plane = in.pos;
    size_t         planeSize = size_t( vertTotal );

    std::vector<IPt>      verts;
    std::vector<float>    positions;
    std::vector<uint32_t> tris;
    verts.reserve( planeSize );

    for( const Part& part : parts )
    {
        uint32_t base = uint32_t( verts.size() );
        uint64_t limit = uint64_t( base ) + part.verts;
        History  history;
        bool     ok = true;

        tris.clear();
        tris.reserve( size_t( part.tris ) * 3 );

        auto corner = [&]( int aCode, const Edge* aEdge ) -> uint32_t
        {
            if( aCode == NEW_VERTEX )
            {
                if( verts.size() >= limit )
                {
                    ok = false;
                    return base;
                }

                IPt    p = predict( mode, verts, base, aEdge );
                size_t at = verts.size();

                for( int axis = 0; axis < 3; ++axis )
                {
                    const uint8_t* low = plane + size_t( axis * 2 ) * planeSize;
                    uint16_t       z = uint16_t( low[at] | low[planeSize + at] << 8 );
                    uint16_t       d = uint16_t( z >> 1 ) ^ uint16_t( -int( z & 1 ) );
                    p.v[axis] = uint16_t( uint16_t( p.v[axis] ) + d );
                }

                verts.push_back( p );
                history.PushVert( uint32_t( at ) );
                return uint32_t( at );
            }

            if( aCode != EXPLICIT )
            {
                if( aCode > history.vertCount )
                {
                    ok = false;
                    return base;
                }

                return history.VertAt( aCode - 1 );
            }

            uint32_t back = extra.Var();

            if( !extra.ok || verts.size() <= base || back > verts.size() - 1 - base )
            {
                ok = false;
                return base;
            }

            uint32_t v = uint32_t( verts.size() ) - 1 - back;
            history.PushVert( v );
            return v;
        };

        for( uint32_t t = 0; t < part.tris; ++t )
        {
            uint8_t  code = codes.Byte();
            int      age = code >> 4;
            uint32_t a, b, c;

            if( age == NO_EDGE )
            {
                uint8_t more = codes.Byte();
                a = corner( code & 15, nullptr );
                b = corner( more >> 4, nullptr );
                c = corner( more & 15, nullptr );
                history.PushEdge( b, a, c );
            }
            else
            {
                if( age >= history.edgeCount )
                    return false;

                Edge e = history.EdgeAt( age );
                a = e.a;
                b = e.b;
                c = corner( code & 15, &e );
            }

            if( !ok || !codes.ok )
                return false;

            history.PushEdge( a, c, b );
            history.PushEdge( c, b, a );
            tris.insert( tris.end(), { a - base, b - base, c - base } );
        }

        if( verts.size() != limit )
            return false;

        positions.clear();
        positions.reserve( size_t( part.verts ) * 3 );

        for( size_t i = base; i < verts.size(); ++i )
        {
            for( int axis = 0; axis < 3; ++axis )
                positions.push_back( origin[axis] + step * float( verts[i].v[axis] ) );
        }

        AddSmoothTriangles( aOut, positions, tris, part.color );
    }

    UpdateBounds( aOut );
    return true;
}


void AddSmoothTriangles( Model3D& aOut, const std::vector<float>& aPositions, const std::vector<uint32_t>& aIndices,
                         const uint8_t aColor[4] )
{
    size_t triCount = aIndices.size() / 3, vertCount = aPositions.size() / 3;

    struct Face
    {
        float n[3];   ///< unit normal
        float w[3];   ///< angle at each corner
    };

    std::vector<Face> faces( triCount );

    for( size_t t = 0; t < triCount; ++t )
    {
        const float* p[3];
        double       e[3][3], len[3];

        for( size_t k = 0; k < 3; ++k )
            p[k] = &aPositions[size_t( aIndices[t * 3 + k] ) * 3];

        for( size_t k = 0; k < 3; ++k )
        {
            for( int x = 0; x < 3; ++x )
                e[k][x] = double( p[( k + 1 ) % 3][x] ) - p[k][x];

            len[k] = std::sqrt( e[k][0] * e[k][0] + e[k][1] * e[k][1] + e[k][2] * e[k][2] );
        }

        double n[3] = { e[0][1] * e[1][2] - e[0][2] * e[1][1], e[0][2] * e[1][0] - e[0][0] * e[1][2],
                        e[0][0] * e[1][1] - e[0][1] * e[1][0] };
        double size = std::sqrt( n[0] * n[0] + n[1] * n[1] + n[2] * n[2] );

        for( size_t k = 0; k < 3; ++k )
        {
            faces[t].n[k] = size > 0 ? float( n[k] / size ) : ( k == 2 ? 1.0f : 0.0f );

            size_t in = ( k + 2 ) % 3;
            double dot = -( e[k][0] * e[in][0] + e[k][1] * e[in][1] + e[k][2] * e[in][2] );
            double scale = len[k] * len[in];
            faces[t].w[k] = scale > 0 ? float( std::acos( std::clamp( dot / scale, -1.0, 1.0 ) ) ) : 0.0f;
        }
    }

    // corners by position
    std::vector<uint32_t> first( vertCount + 1, 0 ), corners( aIndices.size() );

    for( uint32_t v : aIndices )
        ++first[v + 1];

    for( size_t v = 0; v < vertCount; ++v )
        first[v + 1] += first[v];

    std::vector<uint32_t> fill( first.begin(), first.end() - 1 );

    for( size_t c = 0; c < aIndices.size(); ++c )
        corners[fill[aIndices[c]]++] = uint32_t( c );

    size_t start = aOut.indices.size();
    aOut.indices.resize( start + aIndices.size() );

    struct Made
    {
        int8_t   n[3];
        uint32_t vertex;
    };

    std::vector<Made> made;

    for( size_t v = 0; v < vertCount; ++v )
    {
        made.clear();

        for( uint32_t i = first[v]; i < first[v + 1]; ++i )
        {
            const Face& face = faces[corners[i] / 3];
            double      n[3] = { 0, 0, 0 };

            for( uint32_t j = first[v]; j < first[v + 1]; ++j )
            {
                const Face& other = faces[corners[j] / 3];

                if( face.n[0] * other.n[0] + face.n[1] * other.n[1] + face.n[2] * other.n[2] < SMOOTH_COS )
                    continue;

                double w = other.w[corners[j] % 3];

                for( int x = 0; x < 3; ++x )
                    n[x] += w * other.n[x];
            }

            double size = std::sqrt( n[0] * n[0] + n[1] * n[1] + n[2] * n[2] );
            Made   m;

            for( int x = 0; x < 3; ++x )
                m.n[x] = int8_t( std::lround( 127 * ( size > 1e-9 ? n[x] / size : double( face.n[x] ) ) ) );

            auto same = std::find_if( made.begin(), made.end(), [&]( const Made& o ) { return !std::memcmp( o.n, m.n, 3 ); } );

            if( same == made.end() )
            {
                Vertex3 vertex;

                for( int x = 0; x < 3; ++x )
                {
                    vertex.pos[x] = aPositions[v * 3 + size_t( x )];
                    vertex.normal[x] = m.n[x];
                }

                std::memcpy( vertex.color, aColor, 4 );
                m.vertex = uint32_t( aOut.vertices.size() );
                aOut.vertices.push_back( vertex );
                made.push_back( m );
                same = made.end() - 1;
            }

            aOut.indices[start + corners[i]] = same->vertex;
        }
    }
}


void UpdateBounds( Model3D& aModel )
{
    for( int axis = 0; axis < 3; ++axis )
    {
        aModel.min[axis] = aModel.vertices.empty() ? 0.0f : 1e30f;
        aModel.max[axis] = aModel.vertices.empty() ? 0.0f : -1e30f;
    }

    for( const Vertex3& v : aModel.vertices )
    {
        for( int axis = 0; axis < 3; ++axis )
        {
            aModel.min[axis] = std::min( aModel.min[axis], v.pos[axis] );
            aModel.max[axis] = std::max( aModel.max[axis], v.pos[axis] );
        }
    }
}

} // namespace kp
