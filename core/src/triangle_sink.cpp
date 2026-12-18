/*
 * Netloom - PCB design for tablets
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * See triangle_sink.h.
 */
#include "triangle_sink.h"
#include "../third_party/earcut.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace kp
{

namespace
{

constexpr size_t MAX_TRIANGLES = 4000000;
constexpr double MAX_SIZE = 1e6; ///< mm, no part is that large

} // namespace


float ReadNumber( std::string_view aText )
{
    std::string_view t = aText;
    size_t           i = 0;
    bool             minus = !t.empty() && t[0] == '-';
    double           v = 0;
    int              exponent = 0;

    auto digits = [&]( auto aEach )
    {
        for( ; i < t.size() && t[i] >= '0' && t[i] <= '9'; ++i )
            aEach( t[i] - '0' );
    };

    i += minus || ( !t.empty() && t[0] == '+' );

    digits( [&]( int d ) { v = v * 10 + d; } );

    if( i < t.size() && t[i] == '.' )
    {
        ++i;
        digits( [&]( int d ) { v = v * 10 + d; --exponent; } );
    }

    if( i < t.size() && ( t[i] == 'e' || t[i] == 'E' ) )
    {
        ++i;
        bool down = i < t.size() && t[i] == '-';
        int  e = 0;
        i += i < t.size() && ( t[i] == '-' || t[i] == '+' );
        digits( [&]( int d ) { e = std::min( e * 10 + d, 9999 ); } );
        exponent += down ? -e : e;
    }

    v *= std::pow( 10.0, exponent );
    return std::isfinite( v ) && std::fabs( v ) < 1e30 ? float( minus ? -v : v ) : 0.0f;
}


std::vector<float>& TriangleSink::Corners( const Color& aColor )
{
    uint8_t  c[4];
    uint32_t id = 0;

    for( size_t k = 0; k < 4; ++k )
    {
        c[k] = uint8_t( std::lround( std::clamp( aColor[k], 0.0, 1.0 ) * 255 ) );
        id = id << 8 | c[k];
    }

    auto [it, added] = m_parts.try_emplace( id, m_out.size() );

    if( added )
    {
        m_out.emplace_back();
        std::copy_n( c, 4, m_out.back().color );
    }

    return m_out[it->second].corners;
}


void TriangleSink::Triangle( const Point3& a, const Point3& b, const Point3& c, std::vector<float>& aCorners )
{
    if( ++m_count > MAX_TRIANGLES )
        throw std::runtime_error( "too many triangles" );

    for( const Point3* p : { &a, &b, &c } )
    {
        for( double v : { p->x, p->y, p->z } )
        {
            if( !( std::fabs( v ) < MAX_SIZE ) )
                throw std::runtime_error( "too large" );

            aCorners.push_back( float( v ) );
        }
    }
}


void TriangleSink::Polygon( const std::vector<Point3>& aPolygon, std::vector<float>& aCorners )
{
    if( aPolygon.size() < 3 )
        return;

    if( aPolygon.size() == 3 )
    {
        Triangle( aPolygon[0], aPolygon[1], aPolygon[2], aCorners );
        return;
    }

    Point3        n; // twice the area, seen along the axes
    const Point3& o = aPolygon[0];

    for( size_t i = 1; i + 1 < aPolygon.size(); ++i )
    {
        const Point3 &p = aPolygon[i], &q = aPolygon[i + 1];
        n.x += ( p.y - o.y ) * ( q.z - o.z ) - ( p.z - o.z ) * ( q.y - o.y );
        n.y += ( p.z - o.z ) * ( q.x - o.x ) - ( p.x - o.x ) * ( q.z - o.z );
        n.z += ( p.x - o.x ) * ( q.y - o.y ) - ( p.y - o.y ) * ( q.x - o.x );
    }

    double ax = std::fabs( n.x ), ay = std::fabs( n.y ), az = std::fabs( n.z );
    std::vector<std::vector<std::array<double, 2>>> ring( 1 );

    // onto the plane that shows most of it, counter-clockwise
    for( const Point3& p : aPolygon )
    {
        if( az >= ax && az >= ay )
            ring[0].push_back( { n.z < 0 ? -p.x : p.x, p.y } );
        else if( ax >= ay )
            ring[0].push_back( { n.x < 0 ? -p.y : p.y, p.z } );
        else
            ring[0].push_back( { n.y < 0 ? -p.z : p.z, p.x } );
    }

    std::vector<uint32_t> cut = mapbox::earcut<uint32_t>( ring );

    for( size_t i = 0; i + 2 < cut.size(); i += 3 )
    {
        const auto &a = ring[0][cut[i]], &b = ring[0][cut[i + 1]], &c = ring[0][cut[i + 2]];
        bool left = ( b[0] - a[0] ) * ( c[1] - a[1] ) - ( b[1] - a[1] ) * ( c[0] - a[0] ) >= 0;
        Triangle( aPolygon[cut[i]], aPolygon[cut[left ? i + 1 : i + 2]], aPolygon[cut[left ? i + 2 : i + 1]], aCorners );
    }
}

} // namespace kp
