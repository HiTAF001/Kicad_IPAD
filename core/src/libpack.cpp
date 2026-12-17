/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Library packs, see libpack.h.
 */
#include "libpack.h"

#include "i18n.h"
#include "sexpr.h"
#include "sym_library.h"

#include <zlib.h>

#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace kp
{

namespace
{

constexpr char   MAGIC[8] = { 'N', 'L', 'P', 'A', 'C', 'K', 0, 1 };
constexpr size_t HEADER_SIZE = 24;
constexpr size_t BLOCK_TARGET = 256 * 1024;

/// No real index or block comes near these; they keep a damaged file from asking for gigabytes.
constexpr uint32_t MAX_INDEX = 256u * 1024 * 1024;
constexpr uint32_t MAX_BLOCK = 256u * 1024 * 1024;


[[noreturn]] void damaged()
{
    throw std::runtime_error( Tr( "The library file is damaged." ) );
}


uint32_t readU32( const uint8_t* aData )
{
    return uint32_t( aData[0] ) | uint32_t( aData[1] ) << 8 | uint32_t( aData[2] ) << 16 | uint32_t( aData[3] ) << 24;
}


void putU32( std::string& aOut, uint32_t aValue )
{
    for( int shift = 0; shift < 32; shift += 8 )
        aOut += char( aValue >> shift & 0xFF );
}


void putVar( std::string& aOut, uint32_t aValue )
{
    while( aValue >= 0x80 )
    {
        aOut += char( ( aValue & 0x7F ) | 0x80 );
        aValue >>= 7;
    }

    aOut += char( aValue );
}


void putString( std::string& aOut, const std::string& aText )
{
    putVar( aOut, uint32_t( aText.size() ) );
    aOut += aText;
}


/// Reads the inflated index; every read is checked against its end.
class IndexReader
{
public:
    IndexReader( const std::string& aData ) :
            m_pos( reinterpret_cast<const uint8_t*>( aData.data() ) ),
            m_end( m_pos + aData.size() )
    {
    }

    uint32_t Var()
    {
        uint32_t value = 0;

        for( int shift = 0; shift < 35; shift += 7 )
        {
            if( m_pos == m_end )
                damaged();

            uint8_t  byte = *m_pos++;
            uint32_t part = byte & 0x7F;

            if( shift == 28 && part > 0x0F )
                damaged();

            value |= part << shift;

            if( !( byte & 0x80 ) )
                return value;
        }

        damaged();
    }

    uint32_t U32()
    {
        if( m_end - m_pos < 4 )
            damaged();

        uint32_t value = readU32( m_pos );
        m_pos += 4;
        return value;
    }

    std::string String()
    {
        uint32_t size = Var();

        if( size > size_t( m_end - m_pos ) )
            damaged();

        std::string text( reinterpret_cast<const char*>( m_pos ), size );
        m_pos += size;
        return text;
    }

    /// A number of records that take at least one byte each.
    uint32_t Count()
    {
        uint32_t count = Var();

        if( count > size_t( m_end - m_pos ) )
            damaged();

        return count;
    }

    bool AtEnd() const { return m_pos == m_end; }

private:
    const uint8_t* m_pos;
    const uint8_t* m_end;
};


/// Inflate aData into aOut, which must come out at exactly aSize bytes with the given checksum.
bool inflateTo( const uint8_t* aData, size_t aLength, uint32_t aSize, uint32_t aCrc, std::string& aOut )
{
    aOut.resize( aSize );

    uLongf size = aSize;
    Bytef  none = 0;
    Bytef* out = aSize ? reinterpret_cast<Bytef*>( &aOut[0] ) : &none;

    if( uncompress( out, &size, aData, uLong( aLength ) ) != Z_OK || size != aSize )
        return false;

    return crc32( 0, out, uInt( aSize ) ) == aCrc;
}


std::string deflateAll( const std::string& aData )
{
    uLongf      size = compressBound( uLong( aData.size() ) );
    std::string out( size, '\0' );

    if( compress2( reinterpret_cast<Bytef*>( &out[0] ), &size, reinterpret_cast<const Bytef*>( aData.data() ),
                   uLong( aData.size() ), 9 )
        != Z_OK )
    {
        throw std::runtime_error( "zlib: compress2 failed" );
    }

    out.resize( size );
    return out;
}


uint32_t crcOf( const std::string& aData )
{
    return uint32_t( crc32( 0, reinterpret_cast<const Bytef*>( aData.data() ), uInt( aData.size() ) ) );
}


std::string lower( std::string_view aText )
{
    std::string out( aText );

    for( char& c : out )
    {
        if( c >= 'A' && c <= 'Z' )
            c = char( c - 'A' + 'a' );
    }

    return out;
}

/// True when aWord stands in aText on its own ("0603" in "r_0603_1608metric", not in "r_0201_0603metric").
bool hasWholeWord( const std::string& aText, std::string_view aWord )
{
    auto partOfWord = []( char c ) { return ( c >= 'a' && c <= 'z' ) || ( c >= '0' && c <= '9' ); };

    for( size_t at = aText.find( aWord ); at != std::string::npos; at = aText.find( aWord, at + 1 ) )
    {
        size_t end = at + aWord.size();

        if( ( at == 0 || !partOfWord( aText[at - 1] ) ) && ( end == aText.size() || !partOfWord( aText[end] ) ) )
            return true;
    }

    return false;
}

} // namespace


LibPack::LibPack( const uint8_t* aData, size_t aLength ) :
        m_data( aData )
{
    if( !aData || aLength < HEADER_SIZE || std::memcmp( aData, MAGIC, sizeof( MAGIC ) ) != 0 )
        damaged();

    m_kind = readU32( aData + 8 );

    uint32_t indexSize = readU32( aData + 12 );
    uint32_t indexPacked = readU32( aData + 16 );
    uint32_t indexCrc = readU32( aData + 20 );

    if( indexSize > MAX_INDEX || indexPacked > aLength - HEADER_SIZE )
        damaged();

    std::string index;

    if( !inflateTo( aData + HEADER_SIZE, indexPacked, indexSize, indexCrc, index ) )
        damaged();

    IndexReader in( index );

    m_source = in.String();
    m_version = in.String();
    m_licence = in.String();

    uint32_t total = 0;
    m_libraries.resize( in.Count() );

    for( Library& lib : m_libraries )
    {
        lib.name = in.String();
        lib.first = int32_t( total );

        uint32_t count = in.Var();

        if( count > indexSize || total > indexSize )
            damaged();

        lib.count = int32_t( count );
        total += count;
    }

    size_t begin = HEADER_SIZE + indexPacked;
    m_blocks.resize( in.Count() );

    for( Block& block : m_blocks )
    {
        block.begin = begin;
        block.packed = in.Var();
        block.size = in.Var();
        block.crc = in.U32();

        if( block.packed > aLength - begin || block.size > MAX_BLOCK )
            damaged();

        begin += block.packed;
    }

    if( total > indexSize )
        damaged();

    m_items.reserve( total );

    for( size_t l = 0; l < m_libraries.size(); ++l )
    {
        for( int32_t i = 0; i < m_libraries[l].count; ++i )
        {
            Item item;

            item.library = int32_t( l );
            item.name = in.String();
            item.descr = in.String();
            item.keywords = in.String();
            item.block = in.Var();
            item.offset = in.Var();
            item.size = in.Var();

            if( item.block >= m_blocks.size() || item.offset > m_blocks[item.block].size
                || item.size > m_blocks[item.block].size - item.offset )
            {
                damaged();
            }

            item.searchName = lower( item.name );
            item.searchText = lower( m_libraries[l].name ) + '\n' + lower( item.descr ) + '\n' + lower( item.keywords );
            m_items.push_back( std::move( item ) );
        }
    }

    if( !in.AtEnd() )
        damaged();
}


int32_t LibPack::Find( std::string_view aId ) const
{
    size_t colon = aId.find( ':' );

    if( colon == std::string_view::npos )
        return -1;

    std::string_view library = aId.substr( 0, colon );
    std::string_view name = aId.substr( colon + 1 );

    for( const Library& lib : m_libraries )
    {
        if( lib.name != library )
            continue;

        for( int32_t i = lib.first; i < lib.first + lib.count; ++i )
        {
            if( m_items[size_t( i )].name == name )
                return i;
        }
    }

    return -1;
}


std::vector<int32_t> LibPack::Search( std::string_view aQuery, int32_t aLibrary, size_t aMax ) const
{
    std::string                   query = lower( aQuery );
    std::vector<std::string_view> words;

    for( size_t pos = 0; pos < query.size(); )
    {
        size_t from = query.find_first_not_of( " \t\r\n", pos );

        if( from == std::string::npos )
            break;

        size_t to = std::min( query.find_first_of( " \t\r\n", from ), query.size() );
        words.push_back( std::string_view( query ).substr( from, to - from ) );
        pos = to;
    }

    int32_t first = 0;
    int32_t last = int32_t( m_items.size() );

    if( aLibrary >= 0 )
    {
        if( size_t( aLibrary ) >= m_libraries.size() )
            return {};

        first = m_libraries[size_t( aLibrary )].first;
        last = first + m_libraries[size_t( aLibrary )].count;
    }

    struct Hit
    {
        size_t  elsewhere; ///< words that are not in the name
        size_t  partial;   ///< words that are only a part of a word in the name
        size_t  length;
        int32_t item;
    };

    std::vector<Hit> hits;

    for( int32_t i = first; i < last; ++i )
    {
        const Item& item = m_items[size_t( i )];
        size_t      elsewhere = 0, partial = 0;
        bool        all = true;

        for( std::string_view word : words )
        {
            if( item.searchName.find( word ) != std::string::npos )
            {
                partial += !hasWholeWord( item.searchName, word );
                continue;
            }

            if( item.searchText.find( word ) == std::string::npos )
            {
                all = false;
                break;
            }

            ++elsewhere;
        }

        if( all )
            hits.push_back( { elsewhere, partial, words.empty() ? 0 : item.name.size(), i } );
    }

    size_t count = std::min( aMax, hits.size() );

    std::partial_sort( hits.begin(), hits.begin() + ptrdiff_t( count ), hits.end(),
                       []( const Hit& a, const Hit& b )
                       {
                           if( a.elsewhere != b.elsewhere )
                               return a.elsewhere < b.elsewhere;

                           if( a.partial != b.partial )
                               return a.partial < b.partial;

                           if( a.length != b.length )
                               return a.length < b.length;

                           return a.item < b.item;
                       } );

    std::vector<int32_t> out;
    out.reserve( count );

    for( size_t i = 0; i < count; ++i )
        out.push_back( hits[i].item );

    return out;
}


bool LibPack::Read( int32_t aItem, std::string& aOut ) const
{
    aOut.clear();

    if( aItem < 0 || size_t( aItem ) >= m_items.size() )
        return false;

    const Item&  item = m_items[size_t( aItem )];
    const Block& block = m_blocks[item.block];
    std::string  text;

    if( !inflateTo( m_data + block.begin, block.packed, block.size, block.crc, text ) )
        return false;

    aOut = text.substr( item.offset, item.size );
    return true;
}


LibPackWriter::LibPackWriter( uint32_t aKind, std::string aSource, std::string aVersion, std::string aLicence ) :
        m_kind( aKind ),
        m_source( std::move( aSource ) ),
        m_version( std::move( aVersion ) ),
        m_licence( std::move( aLicence ) )
{
}


void LibPackWriter::flushBlock()
{
    if( m_block.empty() )
        return;

    std::string packed = deflateAll( m_block );

    putVar( m_blockIndex, uint32_t( packed.size() ) );
    putVar( m_blockIndex, uint32_t( m_block.size() ) );
    putU32( m_blockIndex, crcOf( m_block ) );
    m_data += packed;
    m_block.clear();
    ++m_blocks;
}


void LibPackWriter::Add( const std::string& aLibrary, const std::string& aName, const std::string& aDescr,
                         const std::string& aKeywords, std::string_view aText )
{
    if( m_libraries.empty() || m_libraries.back().name != aLibrary )
        m_libraries.push_back( { aLibrary, 0 } );

    ++m_libraries.back().count;

    if( !m_block.empty() && m_block.size() + aText.size() > BLOCK_TARGET )
        flushBlock();

    putString( m_itemIndex, aName );
    putString( m_itemIndex, aDescr );
    putString( m_itemIndex, aKeywords );
    putVar( m_itemIndex, m_blocks );
    putVar( m_itemIndex, uint32_t( m_block.size() ) );
    putVar( m_itemIndex, uint32_t( aText.size() ) );
    m_block += aText;
}


void LibPackWriter::AddFootprint( const std::string& aLibrary, const std::string& aName, std::string_view aText )
{
    std::string descr, keywords;
    std::string text( aText );
    SReader     reader( text.data(), text.size() );
    SPool       pool;

    if( reader.OpenRoot() != "footprint" )
        throw std::runtime_error( "not a footprint file" );

    while( N child = reader.NextTopLevel( pool ) )
    {
        if( child.head() == "descr" )
            descr = std::string( child.str( 0 ) );
        else if( child.head() == "tags" )
            keywords = std::string( child.str( 0 ) );
    }

    Add( aLibrary, aName, descr, keywords, aText );
}


void LibPackWriter::AddSymbol( const std::string& aLibrary, const std::string& aName, std::string_view aText, int aVersion )
{
    const Tokens     symbol = Tokens::Parse( aText );
    const SymbolInfo info = ReadSymbolInfo( symbol );

    // the layout is made again when the symbol is used
    Add( aLibrary, aName, info.description, info.keywords,
         "(kicad_symbol_lib(version " + std::to_string( aVersion ) + ")" + CompactTokens( symbol ) + ")" );
}


std::string LibPackWriter::Finish()
{
    flushBlock();

    std::string index;

    putString( index, m_source );
    putString( index, m_version );
    putString( index, m_licence );
    putVar( index, uint32_t( m_libraries.size() ) );

    for( const Lib& lib : m_libraries )
    {
        putString( index, lib.name );
        putVar( index, lib.count );
    }

    putVar( index, m_blocks );
    index += m_blockIndex;
    index += m_itemIndex;

    std::string packed = deflateAll( index );
    std::string out( MAGIC, sizeof( MAGIC ) );

    putU32( out, m_kind );
    putU32( out, uint32_t( index.size() ) );
    putU32( out, uint32_t( packed.size() ) );
    putU32( out, crcOf( index ) );
    out += packed;
    out += m_data;
    return out;
}

} // namespace kp
