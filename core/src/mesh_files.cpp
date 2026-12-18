/*
 * Netloom - PCB design for tablets
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * See mesh_files.h.
 */
#include "mesh_files.h"
#include "triangle_sink.h"

#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace kp
{

namespace
{

constexpr size_t STL_HEAD = 84, STL_FACE = 50; ///< bytes

/// Number of triangles of a binary STL file, 0 when it is none.
size_t binaryFaces( std::string_view aData )
{
    if( aData.size() < STL_HEAD + STL_FACE )
        return 0;

    size_t count = 0;

    for( size_t k = 0; k < 4; ++k )
        count |= size_t( uint8_t( aData[80 + k] ) ) << ( 8 * k );

    // some binary files begin with the first word of the text format, so the number decides: four
    // letters in its place would make more faces than any file has
    return count <= ( aData.size() - STL_HEAD ) / STL_FACE ? count : 0;
}


/// Cuts a text into lines and words.
class Words
{
public:
    explicit Words( std::string_view aText ) : m_text( aText ) {}

    /// The next line that has words; a backslash at the end joins it to the one after it.
    bool Line()
    {
        m_words.clear();

        while( m_at < m_text.size() && m_words.empty() )
        {
            for( bool more = true; more; )
            {
                size_t end = m_text.find_first_of( "\r\n", m_at );
                end = end == std::string_view::npos ? m_text.size() : end;
                split( m_text.substr( m_at, end - m_at ) );
                m_at = std::min( m_text.size(), end + 1 + ( m_text.substr( end, 2 ) == "\r\n" ) );
                more = !m_words.empty() && m_words.back() == "\\" && m_at < m_text.size();

                if( more )
                    m_words.pop_back();
            }
        }

        return !m_words.empty();
    }

    size_t           Count() const { return m_words.size(); }
    std::string_view operator[]( size_t i ) const { return i < m_words.size() ? m_words[i] : std::string_view(); }
    double           Number( size_t i ) const { return ReadNumber( ( *this )[i] ); }

private:
    void split( std::string_view aLine )
    {
        aLine = aLine.substr( 0, aLine.find( '#' ) );

        for( size_t i = 0; i < aLine.size(); )
        {
            size_t from = aLine.find_first_not_of( " \t", i );

            if( from == std::string_view::npos )
                break;

            i = std::min( aLine.size(), aLine.find_first_of( " \t", from ) );
            m_words.push_back( aLine.substr( from, i - from ) );
        }
    }

    std::string_view              m_text;
    size_t                        m_at = 0;
    std::vector<std::string_view> m_words;
};


/// The place in a list that "7", "7/2/3" or "-1" (the last one) names; aCount when it names none.
size_t cornerIndex( std::string_view aWord, size_t aCount )
{
    double v = ReadNumber( aWord.substr( 0, aWord.find( '/' ) ) );

    if( v >= 1 && v <= double( aCount ) )
        return size_t( v ) - 1;

    return v <= -1 && -v <= double( aCount ) ? aCount - size_t( -v ) : aCount;
}

} // namespace


bool IsStl( std::string_view aData )
{
    return binaryFaces( aData ) > 0
           || ( aData.substr( 0, 5 ) == "solid" && aData.substr( 0, 4096 ).find( "facet" ) != std::string_view::npos );
}


bool ReadStl( std::string_view aData, std::vector<ModelPart>& aOut )
{
    aOut.clear();

    try
    {
        TriangleSink        sink( aOut );
        std::vector<float>& corners = sink.Corners( TriangleSink::PLAIN );
        Point3              p[3];

        if( size_t count = binaryFaces( aData ) )
        {
            for( size_t i = 0; i < count; ++i )
            {
                // the normal in front of the corners follows from them
                const char* at = aData.data() + STL_HEAD + i * STL_FACE + 12;
                float       v[9];

                for( size_t k = 0; k < 9; ++k )
                {
                    uint32_t bits = 0;

                    for( size_t b = 0; b < 4; ++b )
                        bits |= uint32_t( uint8_t( at[k * 4 + b] ) ) << ( 8 * b );

                    std::memcpy( &v[k], &bits, 4 );
                }

                for( size_t k = 0; k < 3; ++k )
                    p[k] = { v[k * 3], v[k * 3 + 1], v[k * 3 + 2] };

                sink.Triangle( p[0], p[1], p[2], corners );
            }
        }
        else
        {
            Words  words( aData );
            size_t n = 0;

            while( words.Line() )
            {
                if( words[0] == "outer" || words[0] == "facet" )
                {
                    n = 0;
                }
                else if( words[0] == "vertex" && n < 3 )
                {
                    p[n++] = { words.Number( 1 ), words.Number( 2 ), words.Number( 3 ) };

                    if( n == 3 )
                        sink.Triangle( p[0], p[1], p[2], corners );
                }
            }
        }
    }
    catch( const std::runtime_error& )
    {
        aOut.clear();
    }

    return !aOut.empty() && !aOut[0].corners.empty();
}


bool IsObj( std::string_view aText )
{
    Words words( aText.substr( 0, 65536 ) );

    if( !words.Line() )
        return false;

    for( std::string_view known : { "v", "vn", "vt", "o", "g", "s", "mtllib", "usemtl", "newmtl" } )
    {
        if( words[0] == known )
            return true;
    }

    return false;
}


bool ReadObj( std::string_view aText, std::vector<ModelPart>& aOut )
{
    using Color = TriangleSink::Color;

    aOut.clear();

    try
    {
        TriangleSink                                sink( aOut );
        Words                                       words( aText );
        std::vector<Point3>                         points, polygon;
        std::vector<Color>                          colors; ///< of the points, as far as they have one
        std::unordered_map<std::string_view, Color> materials;
        Color                                       color = TriangleSink::PLAIN;
        Color*                                      material = nullptr;

        while( words.Line() )
        {
            std::string_view key = words[0];

            if( key == "v" )
            {
                points.push_back( { words.Number( 1 ), words.Number( 2 ), words.Number( 3 ) } );

                if( words.Count() >= 7 )
                {
                    colors.resize( points.size() - 1 ); // those before have none: opacity 0
                    colors.push_back( { words.Number( 4 ), words.Number( 5 ), words.Number( 6 ), 1 } );
                }
            }
            else if( key == "f" )
            {
                Color sum {};
                polygon.clear();

                for( size_t i = 1; i < words.Count(); ++i )
                {
                    size_t at = cornerIndex( words[i], points.size() );

                    if( at >= points.size() )
                        throw std::runtime_error( "no such point" );

                    polygon.push_back( points[at] );

                    for( size_t k = 0; k < 4 && at < colors.size(); ++k )
                        sum[k] += colors[at][k] / double( words.Count() - 1 );
                }

                // only a face whose corners all have a colour goes without its material's
                if( polygon.size() >= 3 )
                    sink.Polygon( polygon, sink.Corners( sum[3] > 0.99 ? sum : color ) );
            }
            else if( key == "newmtl" )
            {
                material = &materials.try_emplace( words[1], TriangleSink::PLAIN ).first->second;
            }
            else if( key == "Kd" && material )
            {
                for( size_t k = 0; k < 3; ++k )
                    ( *material )[k] = words.Number( k + 1 );
            }
            else if( ( key == "d" || key == "Tr" ) && material )
            {
                // some programs write 0 for a solid material
                double v = key == "d" ? words.Number( 1 ) : 1 - words.Number( 1 );
                ( *material )[3] = v > 0 ? v : 1;
            }
            else if( key == "usemtl" )
            {
                auto it = materials.find( words[1] );
                color = it != materials.end() ? it->second : TriangleSink::PLAIN;
            }
        }
    }
    catch( const std::runtime_error& )
    {
        aOut.clear();
    }

    return !aOut.empty();
}

} // namespace kp
