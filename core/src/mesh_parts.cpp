/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */
#include "mesh_parts.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <thread>

namespace kp
{

namespace
{

constexpr uint32_t PART_TRIANGLES = 2048;
constexpr uint32_t NO_ITEM = 0xFFFFFFFFu;
constexpr double   CELL = 2.0; ///< mm, side of the squares that the order goes by

struct Box
{
    float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;

    void add( float aX, float aY )
    {
        x0 = std::min( x0, aX );
        y0 = std::min( y0, aY );
        x1 = std::max( x1, aX );
        y1 = std::max( y1, aY );
    }

    void add( const Box& aBox )
    {
        add( aBox.x0, aBox.y0 );
        add( aBox.x1, aBox.y1 );
    }
};


/// Neighbouring triangles that stay together: an item, or a primitive that belongs to none.
struct Piece
{
    uint32_t start = 0, count = 0;  ///< in Acc::i
    uint32_t first = 0, last = 0;   ///< vertices
    uint32_t shift = 0;             ///< from an index in Acc::i to one in Mesh::indices (modulo 2^32)
    uint32_t fine = 0;              ///< how many of the indices are of fine triangles
    uint32_t id = NO_ITEM;
    float    detail = 0;            ///< mm that are missing at most without the fine triangles
    uint64_t key = 0;
    Box      box;
};


/// Spreads the lower 16 bits to the even places (Morton order).
uint64_t spread( uint32_t aValue )
{
    uint64_t v = aValue & 0xFFFF;
    v = ( v | v << 8 ) & 0x00FF00FF;
    v = ( v | v << 4 ) & 0x0F0F0F0F;
    v = ( v | v << 2 ) & 0x33333333;
    v = ( v | v << 1 ) & 0x55555555;
    return v;
}


/// How far the vertices of a fan of fine triangles are from its chord. The fan starts at a corner of the
/// chord; the other corner is its first or its last vertex.
double fanHeight( const Acc& aAcc, uint32_t aFrom, uint32_t aTo )
{
    auto at = [&]( uint32_t aIndex )
    {
        const size_t v = aAcc.i[aIndex] & ~Acc::FINE;
        return Pt( aAcc.v[2 * v], aAcc.v[2 * v + 1] );
    };

    const Pt a = at( aFrom ), p = at( aFrom + 1 ), q = at( aTo - 1 );
    const Pt b = std::hypot( p.x - a.x, p.y - a.y ) > std::hypot( q.x - a.x, q.y - a.y ) ? p : q;
    const double len = std::hypot( b.x - a.x, b.y - a.y );
    double       height = 0;

    for( uint32_t k = aFrom; k < aTo; k += 3 )
    {
        for( uint32_t j : { k + 1, k + 2 } )
        {
            const Pt c = at( j );
            height = std::max( height, len < 1e-9 ? std::hypot( c.x - a.x, c.y - a.y )
                                                  : std::fabs( ( b.x - a.x ) * ( c.y - a.y ) - ( b.y - a.y ) * ( c.x - a.x ) ) / len );
        }
    }

    return height;
}


/// Size of a piece as a small number: pieces of about the same size share a part.
uint64_t sizeClass( double aSize )
{
    if( aSize <= 0 )
        return 0;

    return (uint64_t) std::clamp( (int) std::floor( std::log2( aSize ) ) + 8, 1, 15 );
}


void measure( const Acc& aAcc, Piece& aPiece )
{
    Box&           box = aPiece.box;
    const uint32_t end = aPiece.start + aPiece.count;
    aPiece.first = 0xFFFFFFFFu;
    aPiece.last = 0;

    for( uint32_t k = aPiece.start; k < end; )
    {
        const bool     fine = ( aAcc.i[k] & Acc::FINE ) != 0;
        const uint32_t a = aAcc.i[k] & ~Acc::FINE;
        uint32_t       to = k;

        // a fan, or one triangle
        do
        {
            for( uint32_t j = to; j < to + 3; ++j )
            {
                const uint32_t v = aAcc.i[j] & ~Acc::FINE;
                aPiece.first = std::min( aPiece.first, v );
                aPiece.last = std::max( aPiece.last, v );
                box.add( aAcc.v[2 * size_t( v )], aAcc.v[2 * size_t( v ) + 1] );
            }

            to += 3;
        } while( fine && to < end && aAcc.i[to] == ( a | Acc::FINE ) );

        if( fine )
        {
            aPiece.fine += to - k;
            aPiece.detail = std::max( aPiece.detail, (float) fanHeight( aAcc, k, to ) );
        }

        k = to;
    }

    // big pieces apart, so that the box of a part stays small, then by the place on the board
    const double   size = std::max( box.x1 - box.x0, box.y1 - box.y0 );
    const uint64_t large = size < 2 * CELL ? 0 : size < 8 * CELL ? 1 : 2;
    const uint32_t cx = (uint32_t) std::clamp( ( box.x0 + box.x1 ) / 2 / CELL + 32768.0, 0.0, 65535.0 );
    const uint32_t cy = (uint32_t) std::clamp( ( box.y0 + box.y1 ) / 2 / CELL + 32768.0, 0.0, 65535.0 );
    aPiece.key = large << 40 | sizeClass( aPiece.detail ) << 36 | spread( cx ) << 1 | spread( cy );
}


/// Cuts a run of triangles in Mesh::indices into parts.
class PartWriter
{
public:
    PartWriter( Mesh& aMesh ) : m_mesh( aMesh ) {}

    /// The triangles of a piece that are fine, or those that are not. aShift goes on every index.
    void add( const Acc& aAcc, const Piece& aPiece, bool aFine, uint32_t aShift )
    {
        const uint32_t count = aFine ? aPiece.fine : aPiece.count - aPiece.fine;

        if( count == 0 )
            return;

        const bool   small = count <= 3 * PART_TRIANGLES; // goes into one part as it is
        const size_t from = m_mesh.indices.size();
        m_mesh.indices.resize( from + count );
        uint32_t*       out = &m_mesh.indices[from];
        const uint32_t* in = &aAcc.i[aPiece.start];

        for( uint32_t k = 0; k < aPiece.count; k += 3 )
        {
            if( ( ( in[k] & Acc::FINE ) != 0 ) != aFine )
                continue;

            *out++ = ( in[k] & ~Acc::FINE ) + aShift;
            *out++ = in[k + 1] + aShift;
            *out++ = in[k + 2] + aShift;
        }

        if( m_part.indexCount == 0 )
            m_part.indexStart = (uint32_t) from;

        if( small )
        {
            m_box.add( aPiece.box );
            grown( count, aFine ? aPiece.detail : 0 );
            return;
        }

        close();

        for( size_t k = from; k < from + count; k += 3 )
        {
            if( m_part.indexCount == 0 )
                m_part.indexStart = (uint32_t) k;

            for( size_t j = k; j < k + 3; ++j )
            {
                const size_t v = m_mesh.indices[j];
                m_box.add( m_mesh.vertices[2 * v], m_mesh.vertices[2 * v + 1] );
            }

            grown( 3, aFine ? aPiece.detail : 0 );
        }

        close();
    }

    void close()
    {
        if( m_part.indexCount == 0 )
            return;

        m_part.x0 = m_box.x0;
        m_part.y0 = m_box.y0;
        m_part.x1 = m_box.x1;
        m_part.y1 = m_box.y1;
        m_mesh.parts.push_back( m_part );
        m_part = DrawPart();
        m_box = Box();
    }

private:
    void grown( uint32_t aCount, float aDetail )
    {
        m_part.indexCount += aCount;
        m_part.detail = std::max( m_part.detail, aDetail );

        if( m_part.indexCount >= 3 * PART_TRIANGLES )
            close();
    }

    Mesh&    m_mesh;
    DrawPart m_part;
    Box      m_box;
};

} // anonymous namespace


void AppendParts( Mesh& aMesh, DrawGroup& aGroup, const Acc& aAcc, const std::vector<PartItem>& aItems,
                  std::vector<IndexRun>& aBody, std::vector<IndexRun>& aFine )
{
    std::vector<Piece> pieces;
    pieces.reserve( aItems.size() );

    // what belongs to no item (labels, holes): a primitive uses only its own vertices
    auto between = [&]( uint32_t aFrom, uint32_t aTo )
    {
        uint32_t highest = 0;

        for( uint32_t k = aFrom; k < aTo; k += 3 )
        {
            const uint32_t a = aAcc.i[k] & ~Acc::FINE, b = aAcc.i[k + 1], c = aAcc.i[k + 2];

            if( k == aFrom || std::min( { a, b, c } ) > highest )
            {
                Piece p;
                p.start = k;
                pieces.push_back( p );
                highest = 0;
            }

            pieces.back().count += 3;
            highest = std::max( { highest, a, b, c } );
        }
    };

    uint32_t done = 0;

    for( const PartItem& item : aItems )
    {
        between( done, item.start );
        Piece p;
        p.start = item.start;
        p.count = item.count;
        p.id = item.id;
        pieces.push_back( p );
        done = item.start + item.count;
    }

    between( done, (uint32_t) aAcc.i.size() );

    // measured in parallel: this is most of the work
    std::atomic<size_t> next( 0 );

    auto worker = [&]()
    {
        constexpr size_t STEP = 512;

        for( size_t from = next.fetch_add( STEP ); from < pieces.size(); from = next.fetch_add( STEP ) )
        {
            for( size_t k = from; k < std::min( from + STEP, pieces.size() ); ++k )
                measure( aAcc, pieces[k] );
        }
    };

    const unsigned           cores = std::max( 1u, std::thread::hardware_concurrency() );
    std::vector<std::thread> threads( aAcc.i.size() > 300000 ? std::min( cores, 8u ) - 1 : 0 );

    for( std::thread& t : threads )
        t = std::thread( worker );

    worker();

    for( std::thread& t : threads )
        t.join();

    std::stable_sort( pieces.begin(), pieces.end(), []( const Piece& a, const Piece& b ) { return a.key < b.key; } );

    aGroup.indexStart = (uint32_t) aMesh.indices.size();
    aGroup.partStart = (uint32_t) aMesh.parts.size();

    PartWriter writer( aMesh );

    for( Piece& p : pieces )
    {
        const uint32_t to = (uint32_t) ( aMesh.vertices.size() / 2 );
        aMesh.vertices.insert( aMesh.vertices.end(), aAcc.v.begin() + ptrdiff_t( p.first ) * 2,
                               aAcc.v.begin() + ( ptrdiff_t( p.last ) + 1 ) * 2 );
        const uint32_t start = (uint32_t) aMesh.indices.size();
        p.shift = to - p.first;
        writer.add( aAcc, p, false, p.shift );

        if( p.id != NO_ITEM )
            aBody[p.id] = { start, p.count - p.fine };
    }

    writer.close();

    for( const Piece& p : pieces )
    {
        const uint32_t start = (uint32_t) aMesh.indices.size();
        writer.add( aAcc, p, true, p.shift );

        if( p.id != NO_ITEM )
            aFine[p.id] = { start, p.fine };
    }

    writer.close();
    aGroup.indexCount = (uint32_t) aMesh.indices.size() - aGroup.indexStart;
    aGroup.partCount = (uint32_t) aMesh.parts.size() - aGroup.partStart;
}

} // namespace kp
