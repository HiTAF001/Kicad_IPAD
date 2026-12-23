/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */
#include "new_project.h"

#include "i18n.h"
#include "place.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace kp
{

namespace
{

constexpr int    kKicad9Version = 20241229; ///< copper layers are numbered 0, 4, 6 ... 2 from here on
constexpr size_t kMaxNameBytes = 80;

/// The lists right inside a list, as (start, length); texts in quotes are skipped over.
std::vector<std::pair<size_t, size_t>> innerLists( const std::string& aList )
{
    std::vector<std::pair<size_t, size_t>> lists;
    int                                    depth = 0;
    size_t                                 start = 0;

    for( size_t i = 0; i < aList.size(); ++i )
    {
        if( aList[i] == '"' )
        {
            for( ++i; i < aList.size() && aList[i] != '"'; ++i )
                i += aList[i] == '\\';
        }
        else if( aList[i] == '(' && ++depth == 2 )
        {
            start = i;
        }
        else if( aList[i] == ')' && depth-- == 2 )
        {
            lists.emplace_back( start, i + 1 - start );
        }
    }

    return lists;
}


bool startsWith( const std::string& aText, const char* aStart )
{
    return aText.compare( 0, std::strlen( aStart ), aStart ) == 0;
}


/// "(layers ...)" of a board with aCount copper layers; everything but the inner layers stays.
std::string withCopperLayers( const std::string& aLayers, int aCount, int aVersion )
{
    const auto  lists = innerLists( aLayers );
    std::string out;
    size_t      from = 0;

    for( size_t k = 0; k < lists.size(); ++k )
    {
        const auto& [start, length] = lists[k];
        const std::string layer = aLayers.substr( start, length );
        const size_t      quote = layer.find( '"' );
        const bool        inner = quote != std::string::npos && layer.compare( quote, 3, "\"In" ) == 0
                           && layer.find( ".Cu\"", quote ) != std::string::npos;

        if( inner )
        {
            from = start + length;
            continue;
        }

        const std::string gap = aLayers.substr( from, start - from );
        out += gap + layer;
        from = start + length;

        if( layer.find( "\"F.Cu\"" ) == std::string::npos )
            continue;

        for( int i = 1; i <= aCount - 2; ++i )
        {
            const size_t line = gap.find_first_of( "\r\n" );
            out += ( line == std::string::npos ? std::string( " " ) : gap.substr( line ) ) + "("
                   + std::to_string( aVersion >= kKicad9Version ? 2 * i + 2 : i ) + " \"In" + std::to_string( i ) + ".Cu\" signal)";
        }
    }

    return out + aLayers.substr( from );
}


/// "(setup ...)" without the stackup, which belongs to another number of layers; KiCad makes a new one.
std::string withoutStackup( const std::string& aSetup )
{
    for( const auto& [start, length] : innerLists( aSetup ) )
    {
        if( aSetup.compare( start, 8, "(stackup" ) != 0 )
            continue;

        size_t from = start;

        while( from > 0 && std::strchr( " \t\r\n", aSetup[from - 1] ) )
            --from;

        return aSetup.substr( 0, from ) + aSetup.substr( start + length );
    }

    return aSetup;
}

} // anonymous namespace


std::string ProjectFileName( const std::string& aTyped, const std::string& aFallback )
{
    std::string name;

    for( char c : aTyped )
        name += (unsigned char) c < 0x20 || c == 0x7f || std::strchr( "/\\:*?\"<>|", c ) ? '_' : c;

    if( name.size() > kMaxNameBytes )
    {
        size_t end = kMaxNameBytes;

        while( end > 0 && ( (unsigned char) name[end] & 0xC0 ) == 0x80 ) // not in the middle of a letter
            --end;

        name.resize( end );
    }

    // a leading dot hides a file, a dot or blank at the end is lost on Windows
    const size_t first = name.find_first_not_of( ". " ), last = name.find_last_not_of( ". " );
    name = first == std::string::npos ? std::string() : name.substr( first, last + 1 - first );
    return name.find_first_not_of( '_' ) == std::string::npos ? aFallback : name;
}


std::vector<FabInput> NewProjectFiles( const std::string& aName )
{
    const std::string root = NewUuid();

    const std::string settings =
            "{\n  \"board\": {},\n  \"meta\": {\n    \"filename\": \"" + aName
            + ".kicad_pro\",\n    \"version\": 3\n  },\n  \"schematic\": {\n    \"legacy_lib_dir\": \"\",\n"
              "    \"legacy_lib_list\": []\n  },\n  \"sheets\": [\n    [\n      \""
            + root + "\",\n      \"Root\"\n    ]\n  ],\n  \"text_variables\": {}\n}\n";

    const std::string schematic =
            "(kicad_sch\n\t(version 20260101)\n\t(generator \"netloom\")\n\t(generator_version \"0.11\")\n\t(uuid \"" + root
            + "\")\n\t(paper \"A4\")\n\t(lib_symbols)\n\t(sheet_instances\n\t\t(path \"/\"\n\t\t\t(page \"1\")\n\t\t)\n\t)\n"
              "\t(embedded_fonts no)\n)\n";

    return { { aName + ".kicad_pro", settings }, { aName + ".kicad_sch", schematic }, { aName + ".kicad_pcb", NewBoardText( 2 ) } };
}


FabInput NewBoardFile( const std::vector<FabInput>& aFiles, int aRoot )
{
    auto stem = []( const std::string& aPath )
    {
        const size_t slash = aPath.find_last_of( "/\\" ), from = slash == std::string::npos ? 0 : slash + 1;
        const size_t dot = aPath.rfind( '.' );
        return aPath.substr( from, dot == std::string::npos || dot < from ? std::string::npos : dot - from );
    };

    std::string  like = aRoot >= 0 && aRoot < (int) aFiles.size() ? aFiles[(size_t) aRoot].name : std::string();
    const auto   root = stem( like );
    const size_t none = std::string::npos;
    size_t       best = none;

    // the project file of the root sheet, else the one nearest the top
    for( const FabInput& f : aFiles )
    {
        if( f.name.size() <= 10 || f.name.compare( f.name.size() - 10, 10, ".kicad_pro" ) != 0 )
            continue;

        const size_t depth = stem( f.name ) == root ? 0 : 1 + (size_t) std::count( f.name.begin(), f.name.end(), '/' );

        if( best == none || depth < best )
        {
            best = depth;
            like = f.name;
        }
    }

    const size_t slash = like.find_last_of( "/\\" );
    const std::string folder = slash == none ? std::string() : like.substr( 0, slash + 1 ), name = stem( like );
    return { folder + ( name.empty() ? "Project" : name ) + ".kicad_pcb", NewBoardText( 2 ) };
}


bool IsBlank( const Board& aBoard )
{
    const BoardStats s = aBoard.Stats();
    return s.footprints + s.pads + s.tracks + s.arcs + s.vias + s.zones + s.keepouts + s.graphics + s.texts + s.holes == 0;
}


bool IsBlank( const Schematic& aSchematic )
{
    for( const SchScreen& s : aSchematic.screens )
    {
        if( !s.symbols.empty() || !s.lines.empty() || !s.junctions.empty() || !s.noConnects.empty() || !s.busEntries.empty()
            || !s.labels.empty() || !s.texts.empty() || !s.graphics.empty() || !s.images.empty() || !s.sheets.empty() )
            return false;
    }

    return true;
}


bool StartBoard( EditTarget& t, int aCopperLayers, double aWidth, double aHeight, std::string& aError )
{
    if( !IsBlank( t.board ) )
    {
        aError = Tr( "The board is not empty any more" );
        return false;
    }

    if( !( aWidth >= 1.0 && aHeight >= 1.0 && aWidth <= 1000.0 && aHeight <= 1000.0 ) )
    {
        aError = Tr( "A board is 1 to 1000 mm wide and high" );
        return false;
    }

    const int count = std::max( 2, std::min( 32, aCopperLayers + aCopperLayers % 2 ) );

    t.doc.BeginGroup( Tr( "Start board" ) );

    if( count != t.board.Stats().copperLayers )
    {
        t.doc.Begin( Tr( "Start board" ) );

        for( int item : t.doc.LiveItems() )
        {
            const std::string& body = t.doc.Item( (size_t) item ).body;

            if( startsWith( body, "(layers" ) )
                t.doc.Replace( item, withCopperLayers( body, count, t.board.version ) );
            else if( startsWith( body, "(setup" ) )
                t.doc.Replace( item, withoutStackup( body ) );
        }

        t.doc.Commit();
    }

    const double x = std::round( ( t.board.paperW - aWidth ) / 2 ), y = std::round( ( t.board.paperH - aHeight ) / 2 );
    const bool   ok = AddBoardOutline( t, { Pt( x, y ), Pt( x + aWidth, y + aHeight ) }, aError );
    t.doc.EndGroup();
    return ok;
}

} // namespace kp
