// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

#include "png_image.h"
#include "jpeg_image.h"

#include <zlib.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace kp
{
namespace
{
uint32_t be32( const uint8_t* p )
{
    return (uint32_t) p[0] << 24 | (uint32_t) p[1] << 16 | (uint32_t) p[2] << 8 | p[3];
}

struct Header
{
    size_t width = 0, height = 0;
    int    depth = 0, type = 0;
    bool   interlaced = false;

    int samples() const { return type == 2 ? 3 : type == 4 ? 2 : type == 6 ? 4 : 1; }
    int bits() const { return samples() * depth; }

    bool valid() const
    {
        switch( type )
        {
        case 0: return depth == 1 || depth == 2 || depth == 4 || depth == 8 || depth == 16;
        case 3: return depth == 1 || depth == 2 || depth == 4 || depth == 8;
        case 2:
        case 4:
        case 6: return depth == 8 || depth == 16;
        default: return false;
        }
    }
};

/// Every eighth, fourth, ... pixel: an interlaced picture is seven pictures, any other one is one.
struct Pass
{
    size_t x0, y0, dx, dy;

    size_t columns( const Header& h ) const { return h.width > x0 ? ( h.width - x0 + dx - 1 ) / dx : 0; }
    size_t rows( const Header& h ) const { return h.height > y0 ? ( h.height - y0 + dy - 1 ) / dy : 0; }
};

const Pass ADAM7[7] = { { 0, 0, 8, 8 }, { 4, 0, 8, 8 }, { 0, 4, 4, 8 }, { 2, 0, 4, 4 },
                        { 0, 2, 2, 4 }, { 1, 0, 2, 2 }, { 0, 1, 1, 2 } };
const Pass WHOLE = { 0, 0, 1, 1 };

/// Fills aOut completely, or fails.
bool inflateAll( const std::vector<uint8_t>& aIn, std::vector<uint8_t>& aOut )
{
    z_stream z;
    std::memset( &z, 0, sizeof( z ) );

    if( inflateInit( &z ) != Z_OK )
        return false;

    constexpr size_t PIECE = 1u << 30; // zlib counts in 32 bits
    size_t           in = 0, out = 0;
    int              rc = Z_OK;

    while( rc == Z_OK && out < aOut.size() )
    {
        size_t give = std::min( PIECE, aIn.size() - in ), take = std::min( PIECE, aOut.size() - out );
        z.next_in = const_cast<Bytef*>( aIn.data() + in );
        z.avail_in = (uInt) give;
        z.next_out = aOut.data() + out;
        z.avail_out = (uInt) take;
        rc = inflate( &z, Z_NO_FLUSH );
        in += give - z.avail_in;
        out += take - z.avail_out;
    }

    inflateEnd( &z );
    return out == aOut.size();
}

uint8_t paeth( int a, int b, int c )
{
    int pa = std::abs( b - c ), pb = std::abs( a - c ), pc = std::abs( a + b - 2 * c );
    return (uint8_t) ( pa <= pb && pa <= pc ? a : pb <= pc ? b : c );
}

/// Undoes the filter of a line in place. aAbove is the finished line above, null for the first one.
bool unfilter( int aFilter, uint8_t* aLine, const uint8_t* aAbove, size_t aBytes, size_t aStep )
{
    if( aFilter > 4 )
        return false;

    for( size_t i = 0; i < aBytes && aFilter; ++i )
    {
        int left = i >= aStep ? aLine[i - aStep] : 0;
        int up = aAbove ? aAbove[i] : 0;
        int corner = aAbove && i >= aStep ? aAbove[i - aStep] : 0;

        switch( aFilter )
        {
        case 1: aLine[i] = (uint8_t) ( aLine[i] + left ); break;
        case 2: aLine[i] = (uint8_t) ( aLine[i] + up ); break;
        case 3: aLine[i] = (uint8_t) ( aLine[i] + ( left + up ) / 2 ); break;
        default: aLine[i] = (uint8_t) ( aLine[i] + paeth( left, up, corner ) ); break;
        }
    }

    return true;
}

/// Sample aIndex of a line as it is in the file.
int sampleAt( const uint8_t* aLine, size_t aIndex, int aDepth )
{
    if( aDepth == 16 )
        return aLine[aIndex * 2] << 8 | aLine[aIndex * 2 + 1];

    if( aDepth == 8 )
        return aLine[aIndex];

    size_t bit = aIndex * (size_t) aDepth;
    return aLine[bit / 8] >> ( 8 - aDepth - (int) ( bit % 8 ) ) & ( ( 1 << aDepth ) - 1 );
}
} // namespace

bool ReadPng( const uint8_t* aData, size_t aSize, Pixels& aOut, size_t aMaxPixels )
{
    static const uint8_t SIGNATURE[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
    aOut = {};

    if( !aData || aSize < 8 || std::memcmp( aData, SIGNATURE, 8 ) != 0 )
        return false;

    Header               h;
    std::vector<uint8_t> palette, clear, packed;
    double               density = 0.0;

    for( size_t at = 8; aSize - at >= 8; )
    {
        const size_t   length = be32( aData + at );
        const uint8_t* type = aData + at + 4;
        const uint8_t* data = type + 4;

        if( length > aSize - at - 8 )
            return false;

        auto is = [&]( const char* aName ) { return std::memcmp( type, aName, 4 ) == 0; };

        if( is( "IHDR" ) != ( at == 8 ) )
            return false;

        if( at == 8 )
        {
            if( length != 13 )
                return false;

            h.width = be32( data );
            h.height = be32( data + 4 );
            h.depth = data[8];
            h.type = data[9];
            h.interlaced = data[12] == 1;

            if( !h.valid() || data[10] || data[11] || data[12] > 1 || !h.width || !h.height
                || h.width > INT32_MAX || h.height > INT32_MAX || (uint64_t) h.width * h.height > aMaxPixels )
                return false;
        }
        else if( is( "PLTE" ) )
        {
            if( length % 3 || length > 768 )
                return false;

            palette.assign( data, data + length );
        }
        else if( is( "tRNS" ) )
        {
            clear.assign( data, data + length );
        }
        else if( is( "pHYs" ) )
        {
            if( length == 9 && data[8] == 1 )
                density = be32( data );
        }
        else if( is( "IDAT" ) )
        {
            packed.insert( packed.end(), data, data + length );
        }
        else if( is( "IEND" ) )
        {
            break;
        }

        // the check sum of the last chunk may be cut off
        at += 8 + length + std::min<size_t>( 4, aSize - at - 8 - length );
    }

    if( !h.width )
        return false;

    const Pass* passes = h.interlaced ? ADAM7 : &WHOLE;
    const int   passCount = h.interlaced ? 7 : 1;
    uint64_t    needed = 0;

    auto lineBytes = [&]( const Pass& p ) { return ( p.columns( h ) * (size_t) h.bits() + 7 ) / 8; };

    for( int i = 0; i < passCount; ++i )
    {
        if( passes[i].columns( h ) )
            needed += (uint64_t) ( lineBytes( passes[i] ) + 1 ) * passes[i].rows( h );
    }

    // zlib packs 1032 bytes into one at best: a small file cannot ask for a lot of memory
    if( needed > (uint64_t) packed.size() * 1032 + 1032 )
        return false;

    std::vector<uint8_t> raw( (size_t) needed );

    if( !inflateAll( packed, raw ) )
        return false;

    const int n = h.samples();
    const int top = h.depth == 16 ? 0 : 255 / ( ( 1 << h.depth ) - 1 );
    int       key[3] = { -1, -1, -1 }; // the colour that stands for "clear"

    if( ( h.type == 0 && clear.size() >= 2 ) || ( h.type == 2 && clear.size() >= 6 ) )
    {
        for( int k = 0; k < n; ++k )
            key[k] = clear[(size_t) k * 2] << 8 | clear[(size_t) k * 2 + 1];
    }

    std::vector<uint8_t> rgba( h.width * h.height * 4 );
    uint8_t*             next = raw.data();

    for( int i = 0; i < passCount; ++i )
    {
        const Pass&    p = passes[i];
        const size_t   columns = p.columns( h ), rows = p.rows( h ), bytes = lineBytes( p );
        const uint8_t* above = nullptr;

        for( size_t row = 0; row < rows && columns; ++row )
        {
            uint8_t* line = next + 1;

            if( !unfilter( *next, line, above, bytes, (size_t) std::max( 1, h.bits() / 8 ) ) )
                return false;

            above = line;
            next = line + bytes;

            for( size_t column = 0; column < columns; ++column )
            {
                uint8_t* out = rgba.data() + ( ( p.y0 + row * p.dy ) * h.width + p.x0 + column * p.dx ) * 4;
                int      s[4];

                for( int k = 0; k < n; ++k )
                    s[k] = sampleAt( line, column * (size_t) n + (size_t) k, h.depth );

                if( h.type == 3 )
                {
                    size_t c = (size_t) s[0];

                    if( c * 3 >= palette.size() )
                        return false;

                    std::memcpy( out, palette.data() + c * 3, 3 );
                    out[3] = c < clear.size() ? clear[c] : 255;
                    continue;
                }

                auto byte = [&]( int k ) { return (uint8_t) ( h.depth == 16 ? s[k] >> 8 : s[k] * top ); };
                bool colored = h.type & 2;

                for( int k = 0; k < 3; ++k )
                    out[k] = byte( colored ? k : 0 );

                if( h.type & 4 )
                    out[3] = byte( n - 1 );
                else
                    out[3] = s[0] == key[0] && ( !colored || ( s[1] == key[1] && s[2] == key[2] ) ) ? 0 : 255;
            }
        }
    }

    aOut.width = (int) h.width;
    aOut.height = (int) h.height;
    aOut.rgba = std::move( rgba );
    aOut.pixelsPerMeter = density;
    return true;
}

bool ReadPicture( const std::string& aFile, Pixels& aOut, size_t aMaxPixels )
{
    const uint8_t* p = reinterpret_cast<const uint8_t*>( aFile.data() );

    if( aFile.size() >= 2 && p[0] == 0xFF && p[1] == 0xD8 )
        return ReadJpeg( p, aFile.size(), aOut, aMaxPixels );

    return ReadPng( p, aFile.size(), aOut, aMaxPixels );
}


StoredImage StoreImage( std::string aFile, double aScale, bool aFixedDensity )
{
    StoredImage    out;
    JpegSize       jpeg;
    const uint8_t* p = reinterpret_cast<const uint8_t*>( aFile.data() );

    if( aFile.size() >= 33 && std::memcmp( p + 1, "PNG", 3 ) == 0 && std::memcmp( p + 12, "IHDR", 4 ) == 0 )
    {
        double dpi = 300.0;

        for( size_t at = 33; !aFixedDensity && aFile.size() - at >= 21; )
        {
            const size_t length = be32( p + at );

            if( std::memcmp( p + at + 4, "pHYs", 4 ) == 0 && length == 9 && p[at + 16] == 1 )
            {
                // whole dots per centimetre, then whole dots per inch: 96 become 94 on the way
                double dots = std::floor( be32( p + at + 8 ) / 100.0 );
                dpi = dots > 1 ? std::round( dots * 2.54 ) : dpi;
                break;
            }

            if( std::memcmp( p + at + 4, "IDAT", 4 ) == 0 || length > aFile.size() - at - 12 )
                break;

            at += length + 12;
        }

        out.width = be32( p + 16 ) / dpi * 25.4 * aScale;
        out.height = be32( p + 20 ) / dpi * 25.4 * aScale;
    }
    else if( ReadJpegSize( p, aFile.size(), jpeg ) )
    {
        double dpi = 300.0;

        // KiCad takes a density without a unit as one per inch, and one of 1 as none
        if( !aFixedDensity && jpeg.density > 1 )
            dpi = jpeg.densityUnit == 2 ? std::round( jpeg.density * 2.54 ) : jpeg.density;

        out.width = jpeg.width / dpi * 25.4 * aScale;
        out.height = jpeg.height / dpi * 25.4 * aScale;
    }

    out.file = std::make_shared<const std::string>( std::move( aFile ) );
    return out;
}
} // namespace kp
