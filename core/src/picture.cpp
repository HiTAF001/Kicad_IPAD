/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */

#include "picture.h"

#include "i18n.h"
#include "sexpr_out.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>

namespace kp
{

namespace
{

struct Dot
{
    double x, y;
};

using Ring = std::vector<Dot>;


/// Follows the edges between dark and light. The grid's corners are the middles of the pixels, with one row
/// of pixels more on each side.
class Tracer
{
public:
    /// aSettings: what is dark.
    Tracer( const std::vector<uint8_t>& aGrey, int aColumns, int aRows, const PictureSettings& aSettings ) :
            m_grey( aGrey ), m_columns( aColumns ), m_rows( aRows ), m_stride( aColumns + 2 )
    {
        // never zero: a half between two greys
        m_level = std::clamp( aSettings.threshold, 1, 255 ) - 0.5;
        m_sign = aSettings.inverted ? -1.0 : 1.0;
    }

    /// Do the edges go through greys? Otherwise the picture is plain black and white, with stairs.
    bool Smooth() const
    {
        const auto [low, high] = std::minmax_element( m_grey.begin(), m_grey.end() );
        const double jump = 0.95 * ( *high - *low );
        size_t       edges = 0, soft = 0;

        auto look = [&]( uint8_t a, uint8_t b )
        {
            if( ( a < m_level ) != ( b < m_level ) )
                ++edges, soft += std::abs( a - b ) < jump;
        };

        for( int y = 0; y < m_rows; ++y )
        {
            for( int x = 0; x < m_columns; ++x )
            {
                const size_t n = (size_t) y * m_columns + x;

                if( x + 1 < m_columns )
                    look( m_grey[n], m_grey[n + 1] );

                if( y + 1 < m_rows )
                    look( m_grey[n], m_grey[n + m_columns] );
            }
        }

        return soft * 4 > edges;
    }

    std::vector<Ring> Rings()
    {
        // Edge 2n goes from corner n to the right, 2n + 1 downwards. Every one that is crossed leads to one
        // other: the cell on its one side leaves through it, the cell on its other side enters.
        std::vector<int32_t> next( (size_t) 2 * m_stride * ( m_rows + 2 ), -1 );

        for( int y = -1; y < m_rows; ++y )
        {
            for( int x = -1; x < m_columns; ++x )
                addCell( x, y, next );
        }

        std::vector<Ring> out;

        for( size_t first = 0; first < next.size(); ++first )
        {
            if( next[first] < 0 )
                continue;

            Ring   ring;
            size_t edge = first;

            while( next[edge] >= 0 )
            {
                ring.push_back( crossing( edge ) );
                const size_t to = (size_t) next[edge];
                next[edge] = -1;
                edge = to;
            }

            out.push_back( std::move( ring ) );
        }

        return out;
    }

private:
    /// Above zero where something is drawn. Outside, the edge lies on the border of the outermost pixels.
    double at( int x, int y ) const
    {
        const int    column = std::clamp( x, 0, m_columns - 1 );
        const int    row = std::clamp( y, 0, m_rows - 1 );
        const double v = m_sign * ( m_level - m_grey[(size_t) row * m_columns + column] );
        return column == x && row == y ? v : -std::fabs( v );
    }

    size_t corner( int x, int y ) const { return (size_t) ( y + 1 ) * m_stride + ( x + 1 ); }

    void addCell( int x, int y, std::vector<int32_t>& aNext ) const
    {
        const std::array<double, 4> v = { at( x, y ), at( x + 1, y ), at( x + 1, y + 1 ), at( x, y + 1 ) };
        const int                   inside = ( v[0] > 0 ) + ( v[1] > 0 ) + ( v[2] > 0 ) + ( v[3] > 0 );

        if( inside == 0 || inside == 4 )
            return;

        const std::array<size_t, 4> edge = { 2 * corner( x, y ), 2 * corner( x + 1, y ) + 1, 2 * corner( x, y + 1 ),
                                             2 * corner( x, y ) + 1 };
        const bool saddle = inside == 2 && ( v[0] > 0 ) == ( v[2] > 0 );
        // where the dark corners of a saddle hang together, each light one is cut off
        const bool joined = saddle && v[0] + v[1] + v[2] + v[3] > 0;

        for( int k = 0; k < 4; ++k )
        {
            if( v[k] <= 0 || v[( k + 1 ) % 4] > 0 )
                continue; // not from dark to light, going round

            int to = ( k + 1 ) % 4;

            if( saddle && !joined )
                to = ( k + 3 ) % 4;

            while( !( v[to] <= 0 && v[( to + 1 ) % 4] > 0 ) )
                to = ( to + 1 ) % 4;

            aNext[edge[k]] = (int32_t) edge[to];
        }
    }

    Dot crossing( size_t aEdge ) const
    {
        const size_t n = aEdge / 2;
        const int    x = (int) ( n % m_stride ) - 1;
        const int    y = (int) ( n / m_stride ) - 1;
        const bool   down = aEdge & 1;
        const double a = at( x, y );
        const double b = down ? at( x, y + 1 ) : at( x + 1, y );
        const double t = a / ( a - b );
        return down ? Dot { (double) x, y + t } : Dot { x + t, (double) y };
    }

    const std::vector<uint8_t>& m_grey;
    int                         m_columns;
    int                         m_rows;
    size_t                      m_stride;
    double                      m_level = 0;
    double                      m_sign = 1;
};


/// Leaves out the points that lie within aTolerance of the line without them (Douglas-Peucker), for a closed line.
Ring straightened( const Ring& aRing, double aTolerance )
{
    if( aRing.size() < 4 )
        return aRing;

    // two points that stay: one at the end of the ring, and the one furthest from it
    const size_t n = aRing.size();
    const size_t start = (size_t) ( std::min_element( aRing.begin(), aRing.end(), []( const Dot& a, const Dot& b )
                                                      { return a.x != b.x ? a.x < b.x : a.y < b.y; } )
                                    - aRing.begin() );
    auto   point = [&]( size_t k ) -> const Dot& { return aRing[( start + k ) % n]; };
    size_t far = 0;
    double best = -1;

    for( size_t k = 1; k < n; ++k )
    {
        const double d = std::hypot( point( k ).x - point( 0 ).x, point( k ).y - point( 0 ).y );

        if( d > best )
            best = d, far = k;
    }

    std::vector<char>                      keep( n + 1, 0 );
    std::vector<std::pair<size_t, size_t>> todo { { 0, far }, { far, n } };
    keep[0] = keep[far] = keep[n] = 1;

    while( !todo.empty() )
    {
        const auto [from, to] = todo.back();
        todo.pop_back();
        const Dot&   a = point( from );
        const Dot&   b = point( to );
        const double dx = b.x - a.x, dy = b.y - a.y, length2 = dx * dx + dy * dy;
        double       worst = aTolerance * aTolerance;
        size_t       at = 0;

        for( size_t k = from + 1; k < to; ++k )
        {
            const Dot&   p = point( k );
            const double t = length2 > 0 ? std::clamp( ( ( p.x - a.x ) * dx + ( p.y - a.y ) * dy ) / length2, 0.0, 1.0 ) : 0.0;
            const double ex = p.x - a.x - t * dx, ey = p.y - a.y - t * dy;

            if( ex * ex + ey * ey > worst )
                worst = ex * ex + ey * ey, at = k;
        }

        if( at )
        {
            keep[at] = 1;
            todo.push_back( { from, at } );
            todo.push_back( { at, to } );
        }
    }

    Ring out;

    for( size_t k = 0; k < n; ++k )
    {
        if( keep[k] )
            out.push_back( point( k ) );
    }

    return out;
}


double area( const Ring& aRing )
{
    double sum = 0;

    for( size_t k = 0; k < aRing.size(); ++k )
    {
        const Dot& p = aRing[k];
        const Dot& q = aRing[( k + 1 ) % aRing.size()];
        sum += 0.5 * ( p.x * q.y - q.x * p.y );
    }

    return sum;
}

} // namespace


Picture::Picture( const uint8_t* aGrey, int aWidth, int aHeight )
{
    if( aGrey && aWidth > 0 && aHeight > 0 && aWidth <= MAX_SIZE && aHeight <= MAX_SIZE )
    {
        m_grey.assign( aGrey, aGrey + (size_t) aWidth * aHeight );
        m_columns = aWidth;
        m_rows = aHeight;
    }
}


Picture Picture::FromRgba( const uint8_t* aRgba, int aWidth, int aHeight )
{
    if( !aRgba || aWidth < 1 || aHeight < 1 || aWidth > MAX_SIZE || aHeight > MAX_SIZE )
        return Picture( nullptr, 0, 0 );

    const size_t         count = (size_t) aWidth * aHeight;
    std::vector<uint8_t> grey( count );
    double               light = 0, covered = 0;

    for( size_t n = 0; n < count; ++n )
    {
        const uint8_t* p = aRgba + 4 * n;
        grey[n] = (uint8_t) std::min( ( 299 * p[0] + 587 * p[1] + 114 * p[2] + 500 ) / 1000, (int) p[3] );
        light += grey[n];
        covered += p[3];
    }

    // the drawing itself is light: it would not be seen on white
    const bool onBlack = covered < 0.99 * 255 * (double) count && light > 0.7 * covered;

    if( !onBlack )
    {
        for( size_t n = 0; n < count; ++n )
            grey[n] = (uint8_t) ( grey[n] + 255 - aRgba[4 * n + 3] );
    }

    return Picture( grey.data(), aWidth, aHeight );
}


bool Picture::LightOnDark() const
{
    const int threshold = BestThreshold();
    size_t    dark = 0, all = 0;

    auto look = [&]( int x, int y )
    {
        ++all;
        dark += m_grey[(size_t) y * m_columns + x] < threshold;
    };

    for( int x = 0; x < m_columns; ++x )
        look( x, 0 ), look( x, m_rows - 1 );

    for( int y = 1; y + 1 < m_rows; ++y )
        look( 0, y ), look( m_columns - 1, y );

    return dark * 2 > all;
}


int Picture::BestThreshold() const
{
    std::array<double, 256> count {};
    double                  sum = 0;

    for( uint8_t g : m_grey )
        count[g] += 1, sum += g;

    double dark = 0, darkSum = 0, best = -1;
    int    first = 128, last = 128;

    for( int t = 1; t < 256; ++t )
    {
        dark += count[t - 1];
        darkSum += count[t - 1] * ( t - 1 );
        const double light = (double) m_grey.size() - dark;

        if( dark == 0 || light == 0 )
            continue;

        const double d = darkSum / dark - ( sum - darkSum ) / light;
        const double between = dark * light * d * d;

        if( between > best * ( 1 + 1e-12 ) )
            best = between, first = last = t;
        else if( between >= best * ( 1 - 1e-12 ) )
            last = t;
    }

    return ( first + last ) / 2; // the middle of a gap between two greys
}


bool Picture::Trace( const PictureSettings& aSettings, std::string& aError )
{
    m_pieces.clear();
    m_width = m_height = 0;

    if( m_grey.empty() )
    {
        aError = Tr( "The picture cannot be read" );
        return false;
    }

    if( !( aSettings.width >= 0.1 && aSettings.width <= 1000 ) )
    {
        aError = Tr( "The width must be between 0.1 and 1000 mm" );
        return false;
    }

    Tracer            tracer( m_grey, m_columns, m_rows, aSettings );
    std::vector<Ring> rings = tracer.Rings();
    double            scale = 0; // mm per pixel

    auto measure = [&]
    {
        m_box = { 1e9, 1e9, -1e9, -1e9 };

        for( const Ring& ring : rings )
        {
            for( const Dot& p : ring )
            {
                m_box[0] = std::min( m_box[0], p.x ), m_box[2] = std::max( m_box[2], p.x );
                m_box[1] = std::min( m_box[1], p.y ), m_box[3] = std::max( m_box[3], p.y );
            }
        }

        scale = m_box[2] - m_box[0] > 1e-6 ? aSettings.width / ( m_box[2] - m_box[0] ) : 0.0;
    };

    measure();
    // The stairs of a black and white picture are half a pixel deep; smooth edges are known better.
    // Finer than 0.01 mm nothing can be made.
    const double tolerance = std::max( tracer.Smooth() ? 0.15 : 0.45, scale > 0 ? 0.01 / scale : 0.0 );

    for( Ring& ring : rings )
        ring = straightened( ring, tolerance );

    // Without its specks the picture may be narrower: then it is drawn larger, and more of them may stay.
    for( size_t before = rings.size() + 1; rings.size() < before; )
    {
        before = rings.size();
        measure();
        rings.erase( std::remove_if( rings.begin(), rings.end(), [&]( const Ring& r )
                                     { return r.size() < 3 || std::fabs( area( r ) ) * scale * scale < aSettings.speck; } ),
                     rings.end() );
    }

    if( rings.empty() || scale <= 0 )
    {
        aError = Tr( "Nothing would be drawn: move the threshold" );
        return false;
    }

    NmPaths paths;
    size_t  total = 0;

    for( const Ring& ring : rings )
    {
        NmPath path;

        for( const Dot& p : ring )
        {
            // whole micrometres
            path.push_back( NmPoint( std::llround( ( p.x - 0.5 * ( m_box[0] + m_box[2] ) ) * scale * 1e3 ) * 1000,
                                     std::llround( ( p.y - 0.5 * ( m_box[1] + m_box[3] ) ) * scale * 1e3 ) * 1000 ) );
        }

        total += path.size();

        if( total > MAX_POINTS )
        {
            aError = Tr( "The picture has too many details: choose a simpler one or leave out larger specks" );
            return false;
        }

        paths.push_back( std::move( path ) );
    }

    m_pieces = kp::Pieces( paths );
    // what is left of a speck's hole, or of lines that lay on each other
    const double least = std::max( aSettings.speck, 1e-6 ) * 1e12;

    for( NmPiece& piece : m_pieces )
    {
        piece.holes.erase( std::remove_if( piece.holes.begin(), piece.holes.end(), [&]( const NmPath& h )
                                           { return h.size() < 3 || std::fabs( Clipper2Lib::Area( h ) ) < 0.5 * least; } ),
                           piece.holes.end() );
    }

    m_pieces.erase( std::remove_if( m_pieces.begin(), m_pieces.end(), [&]( const NmPiece& p )
                                    { return std::fabs( Clipper2Lib::Area( p.outline ) ) < 0.5 * least; } ),
                    m_pieces.end() );

    if( m_pieces.empty() )
    {
        aError = Tr( "Nothing would be drawn: move the threshold" );
        return false;
    }

    m_width = aSettings.width;
    m_height = ( m_box[3] - m_box[1] ) * scale;
    return true;
}


size_t Picture::PointCount() const
{
    size_t n = 0;

    for( const NmPiece& piece : m_pieces )
    {
        n += piece.outline.size();

        for( const NmPath& h : piece.holes )
            n += h.size() + 2;
    }

    return n;
}


double Picture::ThinShare( double aWidth ) const
{
    NmPaths all;

    for( const NmPiece& piece : m_pieces )
        AppendPiece( piece, all );

    const double area = Clipper2Lib::Area( all );

    if( area <= 0 )
        return 0;

    // what a pen of that width can still draw; a little less, for lines that are just as wide
    const double r = 0.49 * aWidth * 1e6;
    const NmPaths wide = Offset( Offset( all, -r, Corners::SQUARED ), r, Corners::ROUND, 15000.0 );
    const NmPaths lost = Offset( Subtract( all, wide ), -0.1 * r, Corners::SQUARED );
    return std::clamp( Clipper2Lib::Area( lost ) / area, 0.0, 1.0 );
}


std::string Picture::Footprint( const std::string& aName, const std::vector<std::string>& aLayers ) const
{
    // no signs that part a library from its footprint, or folders
    std::string name = aName;

    for( char& c : name )
    {
        if( (unsigned char) c < 0x20 || std::string( ":/\\<>\"%{}" ).find( c ) != std::string::npos )
            c = '_';
    }

    if( name.empty() )
        name = "Picture";

    SOut root( "footprint" );
    root.Str( name );
    root.Add( "version" ).Atom( "20241229" );
    root.Add( "generator" ).Str( "netloom" );
    root.Add( "generator_version" ).Str( "0.11" );
    root.Add( "layer" ).Str( "F.Cu" );
    root.Add( "descr" ).Str( "Picture, " + FormatNumber( m_width ) + " x " + FormatNumber( std::round( m_height * 1e3 ) / 1e3 )
                             + " mm; made with Netloom" );
    root.Add( "tags" ).Str( "logo picture" );

    // a logo has no reference on the board
    auto property = [&]( const char* aKey, const std::string& aValue, double y, const char* aLayer )
    {
        SOut& p = root.Add( "property" );
        p.Str( aKey ).Str( aValue );
        p.Add( "at" ).Num( 0 ).Num( std::round( y * 1e3 ) / 1e3 ).Num( 0 );
        p.Add( "layer" ).Str( aLayer );
        p.Add( "hide" ).Atom( "yes" );
        SOut& font = p.Add( "effects" ).Add( "font" );
        font.Add( "size" ).Num( 1.0 ).Num( 1.0 );
        font.Add( "thickness" ).Num( 0.15 );
    };
    property( "Reference", "G***", -0.5 * m_height - 2.0, "F.SilkS" );
    property( "Value", name, 0.5 * m_height + 2.0, "F.Fab" );
    root.Add( "attr" ).Atom( "board_only" ).Atom( "exclude_from_pos_files" ).Atom( "exclude_from_bom" ).Atom( "allow_missing_courtyard" );

    for( const NmPiece& piece : m_pieces )
    {
        const NmPath line = Fracture( piece );

        for( const std::string& layer : aLayers )
        {
            SOut& poly = root.Add( "fp_poly" );
            SOut& pts = poly.Add( "pts" );

            for( const NmPoint& p : line )
                pts.Add( "xy" ).Num( p.x / 1e6 ).Num( p.y / 1e6 );

            SOut& stroke = poly.Add( "stroke" );
            stroke.Add( "width" ).Num( 0 );
            stroke.Add( "type" ).Atom( "solid" );
            poly.Add( "fill" ).Atom( "yes" );
            poly.Add( "layer" ).Str( layer );
        }
    }

    std::string out;
    root.Write( out );
    out += '\n';
    return out;
}

} // namespace kp
