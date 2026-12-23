/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Likely bodies of parts without a 3D model, see part_body.h.
 */
#include "part_body.h"

#include "geom.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace kp
{

namespace
{

using Color = std::array<uint8_t, 4>;

constexpr Color BLACK { 58, 59, 63, 255 }; ///< lighter than a black solder mask
constexpr Color MARK { 150, 152, 156, 255 };
constexpr Color TIN { 200, 202, 205, 255 };
constexpr Color STEEL { 176, 180, 186, 255 };
constexpr Color FERRITE { 96, 98, 103, 255 };
constexpr Color CERAMIC { 122, 92, 70, 255 };
constexpr Color CARBON { 196, 170, 128, 255 };
constexpr Color DISC { 178, 122, 62, 255 };
constexpr Color IVORY { 224, 217, 196, 255 };
constexpr Color WHITE { 236, 236, 230, 255 };
constexpr Color MOUTH { 16, 17, 19, 255 };

/// What a part looks like.
enum class Kind
{
    CHIP,      ///< two metal ends and a block between them
    PACKAGE,   ///< moulded, with leads
    INDUCTOR,
    CAN,       ///< metal lid: crystals, oscillators
    CONNECTOR,
    SHELL,     ///< a connector in sheet metal
    SWITCH,
    STANDOFF,
    CYLINDER
};


std::string upper( std::string s )
{
    for( char& c : s )
    {
        if( c >= 'a' && c <= 'z' )
            c = char( c - 'a' + 'A' );
    }

    return s;
}


bool has( const std::string& aText, std::initializer_list<const char*> aWords )
{
    return std::any_of( aWords.begin(), aWords.end(),
                        [&]( const char* w ) { return aText.find( w ) != std::string::npos; } );
}


bool starts( const std::string& aText, std::initializer_list<const char*> aWords )
{
    return std::any_of( aWords.begin(), aWords.end(), [&]( const char* w ) { return aText.rfind( w, 0 ) == 0; } );
}


/// The letters a reference begins with: "R12" -> "R".
std::string letters( const std::string& aReference )
{
    size_t n = 0;

    while( n < aReference.size() && std::isalpha( (unsigned char) aReference[n] ) )
        ++n;

    return upper( aReference.substr( 0, n ) );
}


/// The height a footprint's name gives: "..._4x4x0.75mm", "..._H6.5mm"; 0 = none.
double namedHeight( const std::string& aName )
{
    const char* text = aName.c_str();

    for( size_t i = 0; i < aName.size(); ++i )
    {
        const bool fresh = i == 0 || !std::isalnum( (unsigned char) aName[i - 1] );
        char*      end = nullptr;

        if( fresh && ( text[i] == 'H' || text[i] == 'h' ) && std::isdigit( (unsigned char) text[i + 1] ) )
        {
            const double h = std::strtod( text + i + 1, &end );

            if( end[0] == 'm' && end[1] == 'm' && h > 0.1 && h < 60 )
                return h;
        }

        // the last of three sizes
        if( i > 0 && ( i < 2 || !std::isdigit( (unsigned char) text[i] ) ) )
            continue;

        if( !std::isdigit( (unsigned char) text[i] ) || ( i > 0 && ( text[i - 1] == '.' || !fresh ) ) )
            continue;

        double size[3] = { 0, 0, 0 };
        const char* at = text + i;
        int         n = 0;

        for( ; n < 3 && std::isdigit( (unsigned char) *at ); ++n )
        {
            size[n] = std::strtod( at, &end );
            at = end;

            if( n < 2 && *at != 'x' )
                break;

            at += n < 2;
        }

        if( n == 3 && at[0] == 'm' && at[1] == 'm' && size[2] > 0.1 && size[2] < 60 )
            return size[2];
    }

    return 0;
}


/// Collects the triangles of one colour after the other.
class Shaper
{
public:
    /// A block; aBevel is cut off along its upper edges.
    void Block( double x0, double y0, double x1, double y1, double z0, double z1, const Color& aColor, double aBevel = 0 )
    {
        if( x1 - x0 < 1e-4 || y1 - y0 < 1e-4 || z1 - z0 < 1e-4 )
            return;

        aBevel = std::min( { aBevel, ( x1 - x0 ) * 0.3, ( y1 - y0 ) * 0.3, ( z1 - z0 ) * 0.6 } );
        const Path low { Pt( x0, y0 ), Pt( x1, y0 ), Pt( x1, y1 ), Pt( x0, y1 ) };
        const Path top { Pt( x0 + aBevel, y0 + aBevel ), Pt( x1 - aBevel, y0 + aBevel ),
                         Pt( x1 - aBevel, y1 - aBevel ), Pt( x0 + aBevel, y1 - aBevel ) };

        if( aBevel > 1e-4 )
            loft( { low, low, top }, { z0, z1 - aBevel, z1 }, aColor );
        else
            loft( { low, low }, { z0, z1 }, aColor );
    }

    /// A block turned about its middle.
    void Turned( const Pt& aMiddle, const Pt& aSize, double aAngle, double z0, double z1, const Color& aColor )
    {
        Path low;

        for( const Pt& c : { Pt( -0.5, -0.5 ), Pt( 0.5, -0.5 ), Pt( 0.5, 0.5 ), Pt( -0.5, 0.5 ) } )
            low.push_back( aMiddle + turn( Pt( c.x * aSize.x, c.y * aSize.y ), aAngle ) );

        loft( { low, low }, { z0, z1 }, aColor );
    }

    void Cylinder( const Pt& aMiddle, double aRadius, double z0, double z1, const Color& aColor, double aBevel = 0 )
    {
        const int  n = corners( aRadius );
        const Path low = ring( aMiddle, aRadius, n ), top = ring( aMiddle, aRadius - aBevel, n );

        if( aBevel > 1e-4 )
            loft( { low, low, top }, { z0, z1 - aBevel, z1 }, aColor );
        else
            loft( { low, low }, { z0, z1 }, aColor );
    }

    /// A pipe along Z.
    void Pipe( const Pt& aMiddle, double aRadius, double aBore, double z0, double z1, const Color& aColor )
    {
        const uint32_t        n = uint32_t( corners( aRadius ) );
        const Path            out = ring( aMiddle, aRadius, int( n ) ), in = ring( aMiddle, aBore, int( n ) );
        std::vector<float>    pos;
        std::vector<uint32_t> idx;

        for( const auto& [line, z] : { std::pair( &out, z0 ), std::pair( &out, z1 ), std::pair( &in, z1 ), std::pair( &in, z0 ) } )
        {
            for( const Pt& p : *line )
                pos.insert( pos.end(), { float( p.x ), float( p.y ), float( z ) } );
        }

        for( uint32_t ringNo = 0; ringNo < 4; ++ringNo )
        {
            for( uint32_t k = 0; k < n; ++k )
            {
                const uint32_t a = ringNo * n + k, b = ringNo * n + ( k + 1 ) % n;
                const uint32_t c = ( ringNo + 1 ) % 4 * n + ( k + 1 ) % n, d = ( ringNo + 1 ) % 4 * n + k;
                idx.insert( idx.end(), { a, b, c, a, c, d } );
            }
        }

        AddSmoothTriangles( m_out, pos, idx, aColor.data() );
    }

    static Pt turn( const Pt& p, double aAngle )
    {
        const double a = aAngle * 3.14159265358979323846 / 180, c = std::cos( a ), s = std::sin( a );
        return Pt( p.x * c - p.y * s, p.x * s + p.y * c );
    }

    Model3D Take()
    {
        UpdateBounds( m_out );
        return std::move( m_out );
    }

private:
    static int corners( double aRadius ) { return std::clamp( int( 14 + aRadius * 6 ), 16, 40 ); }

    static Path ring( const Pt& aMiddle, double aRadius, int n )
    {
        Path out;

        for( int k = 0; k < n; ++k )
            out.push_back( aMiddle + turn( Pt( aRadius, 0 ), 360.0 * k / n ) );

        return out;
    }

    /// A closed body through convex lines of the same number of points, one above the other.
    void loft( const std::vector<Path>& aLines, const std::vector<double>& aZ, const Color& aColor )
    {
        const uint32_t        n = uint32_t( aLines[0].size() ), last = uint32_t( aLines.size() - 1 ) * n;
        std::vector<float>    pos;
        std::vector<uint32_t> idx;

        for( size_t i = 0; i < aLines.size(); ++i )
        {
            for( const Pt& p : aLines[i] )
                pos.insert( pos.end(), { float( p.x ), float( p.y ), float( aZ[i] ) } );
        }

        for( uint32_t from = 0; from < last; from += n )
        {
            for( uint32_t k = 0; k < n; ++k )
            {
                const uint32_t a = from + k, b = from + ( k + 1 ) % n;
                idx.insert( idx.end(), { a, b, b + n, a, b + n, a + n } );
            }
        }

        for( uint32_t k = 1; k + 1 < n; ++k )
        {
            idx.insert( idx.end(), { 0, k + 1, k } );
            idx.insert( idx.end(), { last, last + k, last + k + 1 } );
        }

        AddSmoothTriangles( m_out, pos, idx, aColor.data() );
    }

    Model3D m_out;
};


/// The body on the board: what is drawn on the fabrication layer, else a little less than the silkscreen,
/// else a little less than the courtyard.
BBox bodyBox( const PartShape& aPart )
{
    auto shrunk = []( BBox b, double d )
    {
        d = std::min( { d, ( b.maxX - b.minX ) * 0.2, ( b.maxY - b.minY ) * 0.2 } );
        b.minX += d;
        b.minY += d;
        b.maxX -= d;
        b.maxY -= d;
        return b;
    };

    auto real = []( const BBox& b ) { return b.valid() && b.maxX - b.minX > 0.15 && b.maxY - b.minY > 0.15; };

    BBox body = real( aPart.fab ) ? aPart.fab : real( aPart.silk ) ? shrunk( aPart.silk, 0.15 ) : shrunk( aPart.outline, 0.3 );

    // a drawing may hold more than the body
    if( real( aPart.outline ) )
    {
        BBox in = body;
        in.minX = std::max( in.minX, aPart.outline.minX );
        in.minY = std::max( in.minY, aPart.outline.minY );
        in.maxX = std::min( in.maxX, aPart.outline.maxX );
        in.maxY = std::min( in.maxY, aPart.outline.maxY );
        body = real( in ) ? in : aPart.outline;
    }

    return body;
}


/// Corners of a pad in the footprint.
BBox padBox( const PadSpot& aPad )
{
    BBox box;

    for( const Pt& c : { Pt( -0.5, -0.5 ), Pt( 0.5, -0.5 ), Pt( 0.5, 0.5 ), Pt( -0.5, 0.5 ) } )
        box.add( aPad.pos + Shaper::turn( Pt( c.x * aPad.size.x, c.y * aPad.size.y ), aPad.angle ) );

    return box;
}


Kind kindOf( const PartShape& aPart, const std::string& aName, const BBox& aBody )
{
    const std::string ref = letters( aPart.reference );
    const double      w = aBody.maxX - aBody.minX, h = aBody.maxY - aBody.minY;
    const bool        drilled = std::any_of( aPart.pads.begin(), aPart.pads.end(), []( const PadSpot& p ) { return p.drill.x > 0; } );

    if( starts( aName, { "SPACER", "STANDOFF", "MOUNTINGHOLE" } ) || has( aName, { "_STANDOFF" } ) )
        return Kind::STANDOFF;

    if( has( aName, { "USB", "SFP", "HDMI", "DISPLAYPORT", "RJ45", "CAGE", "SHIELD", "MICROSD", "MICRO-SD", "SDCARD" } ) )
        return Kind::SHELL;

    if( aPart.round > 0.8 * std::min( w, h ) && std::max( w, h ) < 1.3 * std::min( w, h ) )
        return Kind::CYLINDER;

    if( ref == "SW" || ref == "S" || starts( aName, { "SW_", "PUSH", "TACT" } ) )
        return Kind::SWITCH;

    if( ref == "J" || ref == "P" || ref == "CN" || ref == "CON"
        || starts( aName, { "CONN", "BUS_", "PINHEADER", "PINSOCKET", "MOLEX", "JST", "TERMINALBLOCK" } ) )
        return Kind::CONNECTOR;

    if( ref == "Y" || starts( aName, { "CRYSTAL", "OSCILLATOR", "RESONATOR" } ) )
        return Kind::CAN;

    if( ref == "L" || starts( aName, { "L_", "INDUCTOR" } ) )
        return std::max( w, h ) < 2.2 && aPart.pads.size() == 2 ? Kind::CHIP : Kind::INDUCTOR;

    if( !drilled && aPart.pads.size() == 2
        && ( ref == "R" || ref == "C" || ref == "FB" || ref == "F" || starts( aName, { "R_", "C_", "LED_" } ) ) )
        return Kind::CHIP;

    return Kind::PACKAGE;
}


double heightOf( Kind aKind, const std::string& aName, const BBox& aBody, bool aDrilled )
{
    const double side = std::min( aBody.maxX - aBody.minX, aBody.maxY - aBody.minY );

    if( const double named = namedHeight( aName ); named > 0 )
        return named;

    switch( aKind )
    {
    case Kind::CHIP:
        return std::clamp( starts( aName, { "R_" } ) ? 0.4 * side : 0.8 * side, 0.2, 2.5 );

    case Kind::INDUCTOR:
        return std::clamp( 0.5 * side, 0.6, 8.0 );

    case Kind::CAN:
        return std::clamp( 0.35 * side, 0.6, 3.5 );

    case Kind::SWITCH:
        return std::clamp( 0.5 * side, 0.8, 5.0 );

    case Kind::SHELL:
        return aName.find( "RJ45" ) != std::string::npos ? 13.0
               : aName.find( "SFP" ) != std::string::npos ? ( side > 11 ? 9.0 : 5.0 )
                                                          : std::clamp( 0.4 * side, 1.4, 7.0 );

    case Kind::CONNECTOR:
        return aDrilled ? std::clamp( 0.5 * side, 1.2, 9.0 ) : std::clamp( 0.3 * side, 1.0, 5.0 );

    case Kind::STANDOFF:
    case Kind::CYLINDER:
        return std::clamp( 0.8 * side, 1.0, 12.0 );

    case Kind::PACKAGE:
        break;
    }

    if( has( aName, { "QFN", "DFN", "SON", "MLP", "LGA", "MLF" } ) )
        return std::clamp( 0.5 * side, 0.5, 0.9 );

    if( has( aName, { "SOIC", "SOP-", "SO-", "SOIJ" } ) && !has( aName, { "TSSOP", "MSOP", "VSSOP" } ) )
        return 1.6;

    if( has( aName, { "QFP" } ) )
        return 1.4;

    if( has( aName, { "DIP" } ) )
        return 3.5;

    return std::clamp( 0.6 * side, 0.5, side > 12 ? 3.0 : 1.2 );
}


/// The metal under and beside a body.
void addLeads( Shaper& aShaper, const PartShape& aPart, const BBox& aBody, double aHeight, double aThickness, bool aLegs )
{
    for( const PadSpot& p : aPart.pads )
    {
        if( !p.copper )
            continue;

        const bool under = p.pos.x > aBody.minX && p.pos.x < aBody.maxX && p.pos.y > aBody.minY && p.pos.y < aBody.maxY;

        if( p.drill.x > 0 )
        {
            // a pin through the board; beside the body it comes up and goes in
            const double r = std::max( 0.15, 0.36 * std::min( p.drill.x, p.drill.y > 0 ? p.drill.y : p.drill.x ) );
            const double top = under || !aLegs ? 0.05 : 0.45 * aHeight;
            aShaper.Block( p.pos.x - r, p.pos.y - r, p.pos.x + r, p.pos.y + r, -aThickness - 1.2, top, TIN );

            if( !under && aLegs )
            {
                const Pt in( std::clamp( p.pos.x, aBody.minX + 0.05, aBody.maxX - 0.05 ), std::clamp( p.pos.y, aBody.minY + 0.05, aBody.maxY - 0.05 ) );
                aShaper.Block( std::min( p.pos.x - r, in.x ), std::min( p.pos.y - r, in.y ), std::max( p.pos.x + r, in.x ),
                               std::max( p.pos.y + r, in.y ), top - 0.02, top + 0.28, TIN );
            }

            continue;
        }

        const BBox pad = padBox( p );

        // which side of the body it sticks out of, and how far
        const double out[4] = { aBody.minX - pad.minX, pad.maxX - aBody.maxX, aBody.minY - pad.minY, pad.maxY - aBody.maxY };
        const int    side = int( std::max_element( out, out + 4 ) - out );
        const bool   alongX = side < 2, low = side % 2 == 0;
        const double length = alongX ? pad.maxX - pad.minX : pad.maxY - pad.minY;

        if( out[side] < -0.12 )
            continue; // hidden below the body

        const double cross0 = alongX ? pad.minY : pad.minX, cross1 = alongX ? pad.maxY : pad.maxX;
        const double inset = ( cross1 - cross0 ) * 0.1;
        const double edge = alongX ? ( low ? aBody.minX : aBody.maxX ) : ( low ? aBody.minY : aBody.maxY );
        const double sign = low ? -1 : 1;

        // a piece of metal from `from` to `to` mm outside the edge of the body
        auto strip = [&]( double from, double to, double z0, double z1 )
        {
            const double a = edge + sign * from, b = edge + sign * to;

            if( alongX )
                aShaper.Block( std::min( a, b ), cross0 + inset, std::max( a, b ), cross1 - inset, z0, z1, TIN );
            else
                aShaper.Block( cross0 + inset, std::min( a, b ), cross1 - inset, std::max( a, b ), z0, z1, TIN );
        };

        const double metal = std::clamp( 0.12 * aHeight, 0.08, 0.2 );

        if( aLegs && out[side] > 0.35 && out[side] > 0.3 * length )
        {
            // a gull wing
            const double toe = out[side] * 0.85, knee = toe * 0.45, up = std::clamp( 0.5 * aHeight, metal * 2, 1.2 );
            strip( knee, toe, 0, metal );
            strip( knee - metal * 0.5, knee + metal * 0.5, metal * 0.5, up );
            strip( -0.05, knee + metal * 0.4, up - metal * 0.9, up + metal * 0.1 );
        }
        else
        {
            // a flat contact that shows at the side
            strip( -std::min( 0.3, length * 0.5 ), std::clamp( out[side] * 0.5, 0.02, 0.15 ), 0, std::min( 0.25, aHeight * 0.3 ) );
        }
    }
}


/// The dot beside pin 1.
void addPinOne( Shaper& aShaper, const PartShape& aPart, const BBox& aBody, double aTop )
{
    if( aPart.pads.size() < 3 )
        return;

    for( const PadSpot& p : aPart.pads )
    {
        if( p.number != "1" && p.number != "A1" )
            continue;

        const double side = std::min( aBody.maxX - aBody.minX, aBody.maxY - aBody.minY );
        const double r = std::clamp( side * 0.06, 0.08, 0.5 ), in = std::max( r * 2.2, side * 0.14 );

        // the corner next to it
        const Pt at( p.pos.x < ( aBody.minX + aBody.maxX ) / 2 ? aBody.minX + in : aBody.maxX - in,
                     p.pos.y < ( aBody.minY + aBody.maxY ) / 2 ? aBody.minY + in : aBody.maxY - in );
        aShaper.Cylinder( at, r, aTop - 0.05, aTop + 0.03, MARK );
        return;
    }
}


/// The opening of a socket: at the side that is furthest from the contacts.
void addMouth( Shaper& aShaper, const PartShape& aPart, const BBox& aBody, double aHeight )
{
    Pt     sum;
    size_t n = 0;

    for( const PadSpot& p : aPart.pads )
    {
        if( p.drill.x > 0 )
            continue;

        sum = sum + p.pos;
        ++n;
    }

    if( n == 0 )
        return;

    const Pt     at( sum.x / double( n ), sum.y / double( n ) );
    const double far[4] = { at.x - aBody.minX, aBody.maxX - at.x, at.y - aBody.minY, aBody.maxY - at.y };
    const double wide = aBody.maxX - aBody.minX, deep = aBody.maxY - aBody.minY;
    const double rel[4] = { far[0] / wide, far[1] / wide, far[2] / deep, far[3] / deep };
    const int    side = int( std::max_element( rel, rel + 4 ) - rel );

    if( rel[side] < 0.55 )
        return; // the contacts are in the middle: it opens upwards

    const bool   alongX = side < 2, low = side % 2 == 0;
    const double wall = std::clamp( aHeight * 0.12, 0.15, 0.8 ), out = 0.04;

    if( alongX )
    {
        const double x = low ? aBody.minX : aBody.maxX;
        aShaper.Block( x - out, aBody.minY + wall, x + out, aBody.maxY - wall, wall, aHeight - wall, MOUTH );
    }
    else
    {
        const double y = low ? aBody.minY : aBody.maxY;
        aShaper.Block( aBody.minX + wall, y - out, aBody.maxX - wall, y + out, wall, aHeight - wall, MOUTH );
    }
}

} // namespace


std::string PlainPartName( const std::string& aName )
{
    std::string out;

    for( char c : aName )
    {
        if( c >= 'A' && c <= 'Z' )
            out += char( c - 'A' + 'a' );
        else if( ( c >= 'a' && c <= 'z' ) || ( c >= '0' && c <= '9' ) )
            out += c;
    }

    return out;
}


double PadFit( const Model3D& aModel, const std::array<double, 12>& aPlace, const std::vector<PadSpot>& aPads )
{
    if( aModel.vertices.empty() || aPads.empty() )
        return 0;

    std::vector<std::array<double, 3>> at( aModel.vertices.size() );
    double                             low = 1e30;

    for( size_t i = 0; i < at.size(); ++i )
    {
        const float* p = aModel.vertices[i].pos;

        for( size_t r = 0; r < 3; ++r )
            at[i][r] = aPlace[r * 4] * p[0] + aPlace[r * 4 + 1] * p[1] + aPlace[r * 4 + 2] * p[2] + aPlace[r * 4 + 3];

        low = std::min( low, at[i][2] );
    }

    // pins go through the board; anything else stands on it
    const bool   pins = std::any_of( aPads.begin(), aPads.end(), []( const PadSpot& p ) { return p.copper && p.drill.x > 0; } ) && low < -0.4;
    const double limit = pins ? -0.4 : low + 0.12;
    const double rest = pins ? 0 : std::fabs( low );

    std::vector<char> touched( aPads.size(), 0 );
    size_t            contacts = 0, good = 0;

    auto feel = [&]( double x, double y )
    {
        ++contacts;
        bool on = false;

        for( size_t k = 0; k < aPads.size(); ++k )
        {
            const PadSpot& p = aPads[k];
            const Pt       q = Shaper::turn( Pt( x, y ) - p.pos, -p.angle );
            const double   more = std::min( 0.1, 0.4 * std::min( p.size.x, p.size.y ) );

            if( std::fabs( q.x ) <= p.size.x / 2 + more && std::fabs( q.y ) <= p.size.y / 2 + more )
                on = touched[k] = 1;
        }

        good += on;
    };

    // the corners and the middles of the triangles that lie there (a fine model needs no more than some)
    const size_t step = std::max<size_t>( 1, aModel.indices.size() / 3 / 20000 );

    for( size_t t = 0; t + 2 < aModel.indices.size(); t += 3 * step )
    {
        const auto &a = at[aModel.indices[t]], &b = at[aModel.indices[t + 1]], &c = at[aModel.indices[t + 2]];

        if( a[2] > limit || b[2] > limit || c[2] > limit )
            continue;

        feel( ( a[0] + b[0] + c[0] ) / 3, ( a[1] + b[1] + c[1] ) / 3 );
        feel( a[0], a[1] );
        feel( b[0], b[1] );
        feel( c[0], c[1] );
    }

    if( contacts == 0 )
        return 0;

    size_t copper = 0, met = 0;

    for( size_t k = 0; k < aPads.size(); ++k )
    {
        copper += aPads[k].copper;
        met += aPads[k].copper && touched[k];
    }

    if( copper == 0 )
        return 0;

    const double fit = 0.6 * double( met ) / double( copper ) + 0.4 * double( good ) / double( contacts );
    return std::max( 0.0, fit - 0.5 * std::min( 1.0, rest ) );
}


Model3D LikelyBody( const PartShape& aPart, double aThickness )
{
    Shaper make;

    if( aPart.pads.empty() )
        return make.Take();

    const std::string name = upper( aPart.name );
    const BBox        body = bodyBox( aPart );
    const Kind        kind = kindOf( aPart, name, body );
    const bool        drilled = std::any_of( aPart.pads.begin(), aPart.pads.end(),
                                             []( const PadSpot& p ) { return p.copper && p.drill.x > 0; } );
    const double      h = heightOf( kind, name, body, drilled );
    const double      w = body.maxX - body.minX, d = body.maxY - body.minY, side = std::min( w, d );
    const Pt          middle( ( body.minX + body.maxX ) / 2, ( body.minY + body.maxY ) / 2 );

    switch( kind )
    {
    case Kind::CHIP:
    {
        const bool  alongX = std::fabs( aPart.pads[0].pos.x - aPart.pads[1].pos.x ) >= std::fabs( aPart.pads[0].pos.y - aPart.pads[1].pos.y );
        const bool  resistor = name.rfind( "R_", 0 ) == 0 || letters( aPart.reference ) == "R";
        const bool  light = name.rfind( "LED", 0 ) == 0;
        const Color inner = resistor ? BLACK : light ? WHITE : letters( aPart.reference ) == "C" ? CERAMIC : FERRITE;
        const double end = 0.22 * ( alongX ? w : d ), t = 0.02;

        for( int k : { 0, 1 } )
        {
            if( alongX )
                make.Block( k ? body.maxX - end : body.minX, body.minY, k ? body.maxX : body.minX + end, body.maxY, 0, h, TIN, h * 0.08 );
            else
                make.Block( body.minX, k ? body.maxY - end : body.minY, body.maxX, k ? body.maxY : body.minY + end, 0, h, TIN, h * 0.08 );
        }

        if( alongX )
            make.Block( body.minX + end * 0.9, body.minY + t, body.maxX - end * 0.9, body.maxY - t, t, h - t, inner );
        else
            make.Block( body.minX + t, body.minY + end * 0.9, body.maxX - t, body.maxY - end * 0.9, t, h - t, inner );

        break;
    }

    case Kind::STANDOFF:
    {
        double bore = 0, reach = side / 2;
        Pt     at = middle;

        for( const PadSpot& p : aPart.pads )
        {
            if( p.drill.x > bore )
            {
                bore = p.drill.x;
                at = p.pos;
            }
        }

        if( bore > 0 )
            reach = std::min( reach, bore * 0.8 );

        make.Pipe( at, reach, std::min( bore > 0 ? bore * 0.38 : reach, reach * 0.6 ), 0, h, STEEL );
        break;
    }

    case Kind::CYLINDER:
        make.Cylinder( middle, side / 2, 0.05, h, name.rfind( "CP_RADIAL", 0 ) == 0 ? BLACK : STEEL, std::min( 0.3, h * 0.1 ) );
        addLeads( make, aPart, body, h, aThickness, false );
        break;

    case Kind::SWITCH:
        make.Block( body.minX, body.minY, body.maxX, body.maxY, 0.03, h * 0.75, STEEL, 0.1 );
        make.Cylinder( middle, side * 0.26, h * 0.7, h, BLACK, 0.05 );
        addLeads( make, aPart, body, h * 0.75, aThickness, true );
        break;

    case Kind::CAN:
        make.Block( body.minX, body.minY, body.maxX, body.maxY, 0.02, h * 0.35, IVORY );
        make.Block( body.minX + side * 0.06, body.minY + side * 0.06, body.maxX - side * 0.06, body.maxY - side * 0.06, h * 0.3, h, STEEL, h * 0.12 );
        addPinOne( make, aPart, body, h );
        break;

    case Kind::SHELL:
        make.Block( body.minX, body.minY, body.maxX, body.maxY, 0.05, h, STEEL, std::min( 0.4, h * 0.12 ) );
        addMouth( make, aPart, body, h );
        addLeads( make, aPart, body, h, aThickness, false );
        break;

    case Kind::INDUCTOR:
        make.Block( body.minX, body.minY, body.maxX, body.maxY, 0.04, h, FERRITE, side * 0.05 );
        addLeads( make, aPart, body, h, aThickness, false );
        break;

    case Kind::CONNECTOR:
        make.Block( body.minX, body.minY, body.maxX, body.maxY, 0.04, h, has( name, { "JST", "PICOBLADE" } ) ? IVORY : BLACK,
                    std::min( 0.25, h * 0.1 ) );
        addMouth( make, aPart, body, h );
        addLeads( make, aPart, body, h, aThickness, true );
        break;

    case Kind::PACKAGE:
    {
        const std::string ref = letters( aPart.reference );
        const Color       color = name.rfind( "LED", 0 ) == 0 ? WHITE : ref == "R" ? CARBON : ref == "C" ? DISC : BLACK;
        make.Block( body.minX, body.minY, body.maxX, body.maxY, 0.03, h, color, std::min( side * 0.05, h * 0.2 ) );
        addLeads( make, aPart, body, h, aThickness, true );
        addPinOne( make, aPart, body, h );
        break;
    }
    }

    return make.Take();
}

} // namespace kp
