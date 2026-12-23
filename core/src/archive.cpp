/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */
#include "archive.h"

#include "i18n.h"
#include "json.h"
#include "place.h"

#include <zlib.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>

namespace kp
{

const char* const PROJECT_MANIFEST = "netloom.json";

namespace
{

constexpr uint32_t LOCAL_HEADER = 0x04034b50, CENTRAL_HEADER = 0x02014b50, END_RECORD = 0x06054b50;
constexpr uint32_t ENCRYPTED = 0x0001, UTF8_NAMES = 0x0800;
constexpr uint32_t STORED = 0, DEFLATED = 8;

/// Projects are small; more than this is a mistake or an attack on the memory.
constexpr uint64_t MAX_TOTAL = 768ull * 1024 * 1024;
constexpr size_t   MAX_FILES = 20000;

/// The version of the manifest this code writes, and the newest it understands.
constexpr int MANIFEST_FORMAT = 1;


std::string lowerAscii( std::string aText )
{
    for( char& c : aText )
    {
        if( c >= 'A' && c <= 'Z' )
            c = char( c + 32 );
    }

    return aText;
}


std::string baseOf( const std::string& aPath )
{
    const size_t slash = aPath.rfind( '/' );
    return slash == std::string::npos ? aPath : aPath.substr( slash + 1 );
}


std::string folderOf( const std::string& aPath )
{
    const size_t slash = aPath.rfind( '/' );
    return slash == std::string::npos ? std::string() : aPath.substr( 0, slash + 1 );
}


std::string stemOf( const std::string& aPath )
{
    const std::string base = baseOf( aPath );
    return base.substr( 0, base.rfind( '.' ) );
}


bool hasExtension( const std::string& aPath, const char* aExtension )
{
    const std::string name = lowerAscii( aPath );
    const size_t      n = std::strlen( aExtension );
    return name.size() > n && name.compare( name.size() - n, n, aExtension ) == 0;
}


bool isUtf8( const std::string& aText )
{
    for( size_t i = 0; i < aText.size(); )
    {
        const unsigned char c = (unsigned char) aText[i];
        const int           more = c < 0x80 ? 0 : ( c & 0xE0 ) == 0xC0 ? 1 : ( c & 0xF0 ) == 0xE0 ? 2 : ( c & 0xF8 ) == 0xF0 ? 3 : -1;

        if( more < 0 || i + (size_t) more >= aText.size() + ( more == 0 ? 1 : 0 ) )
            return false;

        for( int k = 1; k <= more; ++k )
        {
            if( ( (unsigned char) aText[i + (size_t) k] & 0xC0 ) != 0x80 )
                return false;
        }

        i += 1 + (size_t) more;
    }

    return true;
}


/// The path with '/' between its parts; false when it leaves the folder or cannot be a file name.
bool cleanPath( std::string& aPath )
{
    if( !isUtf8( aPath ) )
    {
        // an old packer's own character set: at least different names stay different
        std::string out;

        for( char c : aPath )
        {
            const unsigned char u = (unsigned char) c;

            if( u < 0x80 )
            {
                out += c;
            }
            else
            {
                out += char( 0xC0 | ( u >> 6 ) );
                out += char( 0x80 | ( u & 0x3F ) );
            }
        }

        aPath = out;
    }

    std::replace( aPath.begin(), aPath.end(), '\\', '/' );

    if( aPath.empty() || aPath.front() == '/' || aPath.size() > 1000 )
        return false;

    std::string out;

    for( size_t p = 0; p <= aPath.size(); )
    {
        const size_t      e = std::min( aPath.find( '/', p ), aPath.size() );
        const std::string part = aPath.substr( p, e - p );
        p = e + 1;

        if( part.empty() || part == "." )
            continue;

        if( part == ".." )
            return false;

        for( char c : part )
        {
            if( (unsigned char) c < 0x20 || c == 0x7F || c == ':' )
                return false;
        }

        out += ( out.empty() ? "" : "/" ) + part;
    }

    aPath = out;
    return !out.empty();
}


/// Left behind by the system or by KiCad, not part of the project.
bool isLitter( const std::string& aPath )
{
    const std::string base = baseOf( aPath );
    return aPath.compare( 0, 9, "__MACOSX/" ) == 0 || base == ".DS_Store" || base == "Thumbs.db" || base == "desktop.ini";
}


bool inflateTo( const char* aData, uint32_t aPacked, uint32_t aSize, std::string& aOut )
{
    aOut.resize( aSize );
    z_stream z {};

    if( inflateInit2( &z, -MAX_WBITS ) != Z_OK )
        return false;

    char none = 0;
    z.next_in = (Bytef*) aData;
    z.avail_in = aPacked;
    z.next_out = (Bytef*) ( aSize ? &aOut[0] : &none );
    z.avail_out = aSize;
    const int rc = inflate( &z, Z_FINISH );
    inflateEnd( &z );
    return rc == Z_STREAM_END && z.total_out == aSize;
}


/// Raw deflate; empty when it does not make the data smaller.
std::string deflated( const std::string& aData )
{
    z_stream z {};

    if( aData.size() < 64 || deflateInit2( &z, 6, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY ) != Z_OK )
        return {};

    std::string out( deflateBound( &z, (uLong) aData.size() ), '\0' );
    z.next_in = (Bytef*) aData.data();
    z.avail_in = (uInt) aData.size();
    z.next_out = (Bytef*) &out[0];
    z.avail_out = (uInt) out.size();
    const int rc = deflate( &z, Z_FINISH );
    out.resize( z.total_out );
    deflateEnd( &z );
    return rc == Z_STREAM_END && out.size() < aData.size() ? out : std::string();
}


/// The quoted text after every aKey in aText.
template <class F>
void quotedAfter( const std::string& aText, const char* aKey, F aFound )
{
    const size_t n = std::strlen( aKey );

    for( size_t p = aText.find( aKey ); p != std::string::npos; p = aText.find( aKey, p + n ) )
    {
        const size_t open = aText.find( '"', p + n );
        const size_t close = open == std::string::npos ? open : aText.find( '"', open + 1 );

        if( close != std::string::npos && close - open < 1024 )
            aFound( aText.substr( open + 1, close - open - 1 ) );
    }
}


/// Where a path of the project's files points to: inside the project (aInside: relative to its
/// folder), outside of it on one computer, or at something KiCad brings along.
enum class Place
{
    INSIDE,
    OUTSIDE,
    KICAD
};

Place placeOf( const std::string& aUri, std::string& aInside )
{
    std::string uri = aUri;
    std::replace( uri.begin(), uri.end(), '\\', '/' );

    for( const char* var : { "${KIPRJMOD}/", "$(KIPRJMOD)/" } )
    {
        if( uri.compare( 0, 12, var ) == 0 )
        {
            aInside = uri.substr( 12 );
            return cleanPath( aInside ) ? Place::INSIDE : Place::OUTSIDE;
        }
    }

    if( uri.empty() || uri[0] == '$' || uri.find( "://" ) != std::string::npos )
        return Place::KICAD;

    if( uri[0] == '/' || ( uri.size() > 1 && uri[1] == ':' ) )
        return Place::OUTSIDE;

    // KiCad's own names, such as ":alias:" or a library table without a path
    return Place::KICAD;
}

} // anonymous namespace


bool ReadArchive( const char* d, size_t n, std::vector<FabInput>& aOut, std::string& aError )
{
    aOut.clear();
    auto u16 = [&]( size_t p ) -> uint32_t { return p + 2 <= n ? (uint32_t) (uint8_t) d[p] | ( (uint32_t) (uint8_t) d[p + 1] << 8 ) : 0; };
    auto u32 = [&]( size_t p ) -> uint32_t { return u16( p ) | ( u16( p + 2 ) << 16 ); };
    auto fail = [&]( const std::string& aText )
    {
        aOut.clear();
        aError = aText;
        return false;
    };
    const std::string damaged = Tr( "The zip archive is damaged" );

    // the end record is the last one, followed by a comment at most
    size_t end = std::string::npos;

    for( size_t p = n >= 22 ? n - 22 + 1 : 0; p-- > 0 && n - p <= 22 + 65535; )
    {
        if( u32( p ) == END_RECORD && p + 22 + u16( p + 20 ) <= n )
        {
            end = p;
            break;
        }
    }

    if( end == std::string::npos )
        return fail( damaged );

    const uint32_t entries = u16( end + 10 );
    size_t         p = u32( end + 16 );

    if( entries == 0xFFFF || p == 0xFFFFFFFFu || entries > MAX_FILES )
        return fail( Tr( "The file is too large for a project." ) );

    // the sizes first: nothing is unpacked from an archive that is too large
    uint64_t total = 0;
    size_t   q = p;

    for( uint32_t k = 0; k < entries; ++k )
    {
        if( q + 46 > end || u32( q ) != CENTRAL_HEADER )
            return fail( damaged );

        total += u32( q + 24 );
        q += 46 + (size_t) u16( q + 28 ) + u16( q + 30 ) + u16( q + 32 );
    }

    if( q > end )
        return fail( damaged );

    if( total > MAX_TOTAL )
        return fail( Tr( "The file is too large for a project." ) );

    std::set<std::string> names;

    for( uint32_t k = 0; k < entries; ++k )
    {
        const uint32_t flags = u16( p + 8 ), method = u16( p + 10 ), crc = u32( p + 16 );
        const uint32_t packed = u32( p + 20 ), size = u32( p + 24 ), length = u16( p + 28 );
        const size_t   local = u32( p + 42 );
        std::string    name( d + p + 46, length );
        p += 46 + (size_t) length + u16( p + 30 ) + u16( p + 32 );

        if( name.empty() || name.back() == '/' || name.back() == '\\' )
            continue;

        if( flags & ENCRYPTED )
            return fail( Tr( "The file is protected with a password." ) );

        if( !cleanPath( name ) )
            return fail( damaged );

        if( isLitter( name ) )
            continue;

        if( local + 30 > n || u32( local ) != LOCAL_HEADER || !names.insert( name ).second )
            return fail( damaged );

        const size_t data = local + 30 + u16( local + 26 ) + u16( local + 28 );

        if( data > n || packed > n - data )
            return fail( damaged );

        FabInput file;
        file.name = name;

        if( method == STORED && packed == size )
            file.data.assign( d + data, size );
        else if( method != DEFLATED || !inflateTo( d + data, packed, size, file.data ) )
            return fail( damaged );

        if( crc32( 0, (const Bytef*) file.data.data(), (uInt) file.data.size() ) != crc )
            return fail( damaged );

        aOut.push_back( std::move( file ) );
    }

    return true;
}


bool WriteArchive( const std::vector<FabInput>& aFiles, const std::string& aDate, std::string& aOut, std::string& aError )
{
    uint64_t total = 0;

    for( const FabInput& f : aFiles )
        total += f.data.size();

    if( total > MAX_TOTAL || aFiles.size() > MAX_FILES )
    {
        aError = Tr( "The file is too large for a project." );
        return false;
    }

    // DOS date and time
    int Y = 2026, M = 1, D = 1, h = 0, m = 0, s = 0;

    if( aDate.size() >= 19 )
        sscanf( aDate.c_str(), "%d-%d-%dT%d:%d:%d", &Y, &M, &D, &h, &m, &s );

    const uint32_t time = uint32_t( ( h << 11 ) | ( m << 5 ) | ( s / 2 ) ) | ( uint32_t( ( ( Y - 1980 ) << 9 ) | ( M << 5 ) | D ) << 16 );

    std::string           central;
    std::set<std::string> names;
    auto                  u16 = []( std::string& o, uint32_t v ) { o += char( v & 0xFF ); o += char( ( v >> 8 ) & 0xFF ); };
    auto                  u32 = [&]( std::string& o, uint32_t v ) { u16( o, v & 0xFFFF ); u16( o, v >> 16 ); };

    aOut.clear();

    for( const FabInput& f : aFiles )
    {
        std::string name = f.name;

        if( !cleanPath( name ) || !names.insert( name ).second )
        {
            aError = TrF( "This file name cannot be stored: {0}", { f.name } );
            return false;
        }

        const std::string  small = deflated( f.data );
        const std::string& data = small.empty() ? f.data : small;
        const uint32_t     offset = (uint32_t) aOut.size();
        std::string        common; // the part both headers share

        u16( common, 20 ); // version needed
        u16( common, UTF8_NAMES );
        u16( common, small.empty() ? STORED : DEFLATED );
        u32( common, time );
        u32( common, (uint32_t) crc32( 0, (const Bytef*) f.data.data(), (uInt) f.data.size() ) );
        u32( common, (uint32_t) data.size() );
        u32( common, (uint32_t) f.data.size() );
        u16( common, (uint32_t) name.size() );
        u16( common, 0 ); // extra field

        u32( aOut, LOCAL_HEADER );
        aOut += common + name;
        aOut += data;

        u32( central, CENTRAL_HEADER );
        u16( central, 0x0314 ); // made by: unix, 2.0
        central += common;
        u16( central, 0 ); // comment
        u16( central, 0 ); // disk
        u16( central, 0 ); // internal attributes
        u32( central, 0100644u << 16 ); // -rw-r--r--
        u32( central, offset );
        central += name;
    }

    const uint32_t start = (uint32_t) aOut.size();
    aOut += central;
    u32( aOut, END_RECORD );
    u32( aOut, 0 );
    u16( aOut, (uint32_t) aFiles.size() );
    u16( aOut, (uint32_t) aFiles.size() );
    u32( aOut, (uint32_t) central.size() );
    u32( aOut, start );
    u16( aOut, 0 );
    return true;
}


bool UnpackProject( const char* aData, size_t aLen, std::vector<FabInput>& aOut, std::string& aError )
{
    if( !ReadArchive( aData, aLen, aOut, aError ) )
        return false;

    auto manifest = std::find_if( aOut.begin(), aOut.end(), []( const FabInput& f ) { return f.name == PROJECT_MANIFEST; } );

    if( manifest != aOut.end() )
    {
        JValue      json;
        std::string ignored;

        if( ParseJson( manifest->data.data(), manifest->data.size(), json, ignored ) )
        {
            const JValue* format = json.Get( "format" );

            if( format && format->Num( 0 ) > MANIFEST_FORMAT )
            {
                aOut.clear();
                aError = Tr( "The project was saved by a newer version of Netloom." );
                return false;
            }
        }

        aOut.erase( manifest );
    }

    // a zipped folder: its own name in front of every path
    if( !aOut.empty() )
    {
        const std::string first = aOut.front().name;
        const std::string top = first.substr( 0, first.find( '/' ) + 1 );

        if( !top.empty()
            && std::all_of( aOut.begin(), aOut.end(), [&]( const FabInput& f ) { return f.name.compare( 0, top.size(), top ) == 0; } ) )
        {
            for( FabInput& f : aOut )
                f.name = f.name.substr( top.size() );
        }
    }

    for( const FabInput& f : aOut )
    {
        if( hasExtension( f.name, ".kicad_pcb" ) || hasExtension( f.name, ".kicad_sch" ) )
            return true;
    }

    aOut.clear();
    aError = Tr( "There is no KiCad board or schematic in the file." );
    return false;
}


bool PackProject( const std::vector<FabInput>& aFiles, const std::string& aDate, std::string& aOut, std::string& aError )
{
    std::vector<FabInput> all;
    all.push_back( { PROJECT_MANIFEST, "{\n  \"format\": " + std::to_string( MANIFEST_FORMAT )
                                               + ",\n  \"about\": \"A KiCad project in one file, made by Netloom. It is a zip: unpack it to get the KiCad files.\"\n}\n" } );

    for( const FabInput& f : aFiles )
    {
        if( f.name != PROJECT_MANIFEST && !isLitter( f.name ) )
            all.push_back( f );
    }

    return WriteArchive( all, aDate, aOut, aError );
}


std::vector<std::string> CheckProject( const std::vector<FabInput>& aFiles )
{
    std::vector<std::string>           problems;
    std::set<std::string>              paths, folders, said;
    std::map<std::string, std::string> byBase; // lower-case file name -> path
    std::vector<std::string>           boards, projects;
    std::set<std::string>              used; // sheet files of other sheets, lower case

    auto say = [&]( const std::string& aText )
    {
        if( said.insert( aText ).second )
            problems.push_back( aText );
    };

    for( const FabInput& f : aFiles )
    {
        paths.insert( f.name );
        byBase.emplace( lowerAscii( baseOf( f.name ) ), f.name );

        for( std::string folder = folderOf( f.name ); !folder.empty(); folder = folderOf( folder.substr( 0, folder.size() - 1 ) ) )
            folders.insert( folder.substr( 0, folder.size() - 1 ) );

        if( hasExtension( f.name, ".kicad_pcb" ) )
            boards.push_back( f.name );

        if( hasExtension( f.name, ".kicad_pro" ) )
            projects.push_back( f.name );
    }

    auto isThere = [&]( const std::string& aPath ) { return paths.count( aPath ) || folders.count( aPath ); };

    // sheets: KiCad looks for them from the folder of the sheet that names them
    for( const FabInput& f : aFiles )
    {
        if( !hasExtension( f.name, ".kicad_sch" ) )
            continue;

        for( const char* key : { "(property \"Sheetfile\"", "(property \"Sheet file\"" } )
        {
            quotedAfter( f.data, key,
                         [&]( std::string aName )
                         {
                             std::replace( aName.begin(), aName.end(), '\\', '/' );

                             if( aName.empty() )
                                 return;

                             used.insert( lowerAscii( baseOf( aName ) ) );
                             std::string path = folderOf( f.name ) + aName;

                             if( cleanPath( path ) && isThere( path ) )
                                 return;

                             if( byBase.count( lowerAscii( baseOf( aName ) ) ) )
                                 say( TrF( "The sheet {0} is not in the folder where KiCad looks for it.", { aName } ) );
                             else
                                 say( TrF( "The sheet {0} is missing.", { aName } ) );
                         } );
        }
    }

    // KiCad finds the board and the schematic of a project by its name
    if( boards.size() == 1 )
    {
        const std::string name = projects.size() == 1 ? stemOf( projects[0] ) : stemOf( boards[0] );

        if( stemOf( boards[0] ) != name )
            say( TrF( "The board {0} does not have the project's name, KiCad would not find it.", { baseOf( boards[0] ) } ) );

        std::vector<std::string> roots;

        for( const FabInput& f : aFiles )
        {
            if( hasExtension( f.name, ".kicad_sch" ) && !used.count( lowerAscii( baseOf( f.name ) ) ) )
                roots.push_back( baseOf( f.name ) );
        }

        if( roots.size() == 1 && stemOf( roots[0] ) != name )
            say( TrF( "The schematic {0} does not have the project's name, KiCad would not find it.", { roots[0] } ) );
    }

    // the project's own libraries
    for( const FabInput& f : aFiles )
    {
        const std::string base = baseOf( f.name );

        if( base != "fp-lib-table" && base != "sym-lib-table" )
            continue;

        for( const FpLibRow& row : ParseFpLibTable( f.data ) )
        {
            std::string inside;
            const Place place = placeOf( row.uri, inside );

            if( place == Place::OUTSIDE )
                say( TrF( "The library {0} lies outside the project: {1}", { row.name, row.uri } ) );
            else if( place == Place::INSIDE && !isThere( folderOf( f.name ) + inside ) )
                say( TrF( "The library {0} is missing: {1}", { row.name, inside } ) );
        }
    }

    // 3D models of the board
    std::set<std::string> missing;

    for( const FabInput& f : aFiles )
    {
        if( !hasExtension( f.name, ".kicad_pcb" ) )
            continue;

        quotedAfter( f.data, "(model ",
                     [&]( const std::string& aName )
                     {
                         std::string inside;
                         const Place place = placeOf( aName, inside );

                         if( place == Place::OUTSIDE || ( place == Place::INSIDE && !isThere( folderOf( f.name ) + inside ) ) )
                             missing.insert( baseOf( place == Place::INSIDE ? inside : aName ) );
                     } );
    }

    if( !missing.empty() )
    {
        std::string list;
        int         shown = 0;

        for( const std::string& name : missing )
        {
            if( shown == 5 )
            {
                list += ", …";
                break;
            }

            list += ( shown++ ? ", " : "" ) + name;
        }

        say( TrF( "3D models that are not in the project: {0}", { list } ) );
    }

    return problems;
}

} // namespace kp
