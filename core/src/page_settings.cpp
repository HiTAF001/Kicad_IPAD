/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */
#include "page_settings.h"
#include "i18n.h"
#include "schematic.h"
#include "sexpr.h"
#include "sexpr_out.h"

#include <cmath>
#include <iterator>
#include <vector>

namespace kp
{

namespace
{

// KiCad's limits for a page of one's own size
constexpr double MIN_SIZE = 25.4, MAX_SIZE = 3048;

const char* const PAPERS[] = { "A5", "A4", "A3", "A2", "A1", "A0", "A", "B", "C", "D", "E",
                               "USLetter", "USLegal", "USLedger", "User" };


/// Keyword of a file item.
std::string head( const DocItem& aItem )
{
    size_t s = aItem.body.find_first_not_of( "( \t\r\n" );
    size_t e = aItem.body.find_first_of( " \t\r\n()\"", s == std::string::npos ? 0 : s );
    return s == std::string::npos ? std::string() : aItem.body.substr( s, e == std::string::npos ? e : e - s );
}


int find( const Document& aDoc, const char* aHead, const char* aOther = "" )
{
    for( int i : aDoc.LiveItems() )
    {
        std::string h = head( aDoc.Item( (size_t) i ) );

        if( h == aHead || ( *aOther && h == aOther ) )
            return i;
    }

    return -1;
}


std::string paperText( const PageSettings& aPage, const std::string& aHead = "paper" )
{
    std::string out = "(" + aHead + " " + QuoteString( aPage.paper );

    if( aPage.paper == "User" )
        out += " " + FormatNumber( aPage.width ) + " " + FormatNumber( aPage.height );
    else if( aPage.portrait )
        out += " portrait";

    return out + ")";
}


/// The title block as KiCad writes it, "" when every field is empty.
std::string titleText( const PageSettings& aPage )
{
    SOut s( "title_block" );

    auto add = [&]( const char* aName, const std::string& aValue )
    {
        if( !aValue.empty() )
            s.Add( aName ).Str( aValue );
    };

    add( "title", aPage.title );
    add( "date", aPage.date );
    add( "rev", aPage.revision );
    add( "company", aPage.company );

    for( size_t k = 0; k < aPage.comments.size(); ++k )
    {
        if( !aPage.comments[k].empty() )
            s.Add( "comment" ).Num( (double) k + 1 ).Str( aPage.comments[k] );
    }

    if( s.children.empty() )
        return std::string();

    std::string out;
    s.Write( out, 1 );
    return out.substr( 1, out.size() - 2 ); // the item's own whitespace is kept apart
}


bool samePaper( const PageSettings& a, const PageSettings& b )
{
    if( a.paper != b.paper )
        return false;

    return a.paper == "User" ? std::fabs( a.width - b.width ) < 1e-6 && std::fabs( a.height - b.height ) < 1e-6
                             : a.portrait == b.portrait;
}


bool sameTitle( const PageSettings& a, const PageSettings& b )
{
    return a.title == b.title && a.date == b.date && a.revision == b.revision && a.company == b.company
           && a.comments == b.comments;
}

} // anonymous namespace


std::string PaperText( const PageSettings& aPage )
{
    return paperText( aPage );
}


const char* PaperName( int aIndex )
{
    return aIndex >= 0 && aIndex < (int) std::size( PAPERS ) ? PAPERS[aIndex] : nullptr;
}


PageSettings ReadPageSettings( const Document& aDoc )
{
    PageSettings p;

    if( int i = find( aDoc, "paper", "page" ); i >= 0 )
    {
        const std::string& body = aDoc.Item( (size_t) i ).body;
        SReader            reader( body.data(), body.size() );
        SPool              pool;
        N                  n = reader.ParseAll( pool );
        p.paper = std::string( n.str( 0 ) );
        p.portrait = n.hasAtom( "portrait" );
        double w = 0, h = 0;

        if( p.paper == "User" )
        {
            p.width = n.num( 1, p.width );
            p.height = n.num( 2, p.height );
        }
        else if( PaperSize( p.paper, w, h ) )
        {
            p.width = p.portrait ? h : w;
            p.height = p.portrait ? w : h;
        }
    }

    if( int i = find( aDoc, "title_block" ); i >= 0 )
    {
        const std::string& body = aDoc.Item( (size_t) i ).body;
        SReader            reader( body.data(), body.size() );
        SPool              pool;
        N                  n = reader.ParseAll( pool );

        for( N c = n.first(); c; c = c.next() )
        {
            std::string_view k = c.head();

            if( k == "title" )
                p.title = std::string( c.str( 0 ) );
            else if( k == "date" )
                p.date = std::string( c.str( 0 ) );
            else if( k == "rev" )
                p.revision = std::string( c.str( 0 ) );
            else if( k == "company" )
                p.company = std::string( c.str( 0 ) );
            else if( k == "comment" && c.num( 0 ) >= 1 && c.num( 0 ) <= 9 )
                p.comments[(size_t) c.integer( 0 ) - 1] = std::string( c.str( 1 ) );
        }
    }

    return p;
}


bool CheckPage( const PageSettings& aPage, std::string& aError )
{
    double w = 0, h = 0;

    if( aPage.paper == "User" )
    {
        auto fits = []( double aSize ) { return aSize >= MIN_SIZE && aSize <= MAX_SIZE; };

        if( fits( aPage.width ) && fits( aPage.height ) )
            return true;

        aError = TrF( "The page must be between {0} and {1} mm wide and high", { FormatNumber( MIN_SIZE ), FormatNumber( MAX_SIZE ) } );
        return false;
    }

    if( PaperSize( aPage.paper, w, h ) )
        return true;

    aError = TrF( "Unknown paper size {0}", { aPage.paper } );
    return false;
}


bool WritePageSettings( Document& aDoc, const PageSettings& aPage )
{
    const PageSettings before = ReadPageSettings( aDoc );
    const bool         paper = !samePaper( before, aPage ), title = !sameTitle( before, aPage );

    if( !paper && !title )
        return false;

    int paperItem = find( aDoc, "paper", "page" );
    int titleItem = find( aDoc, "title_block" );

    // KiCad's order: version, generator, general or uuid, paper, title block
    auto insert = [&]( const std::string& aBody, const std::vector<const char*>& aAfter )
    {
        int at = -1;

        for( const char* h : aAfter )
        {
            if( int i = find( aDoc, h ); i >= 0 )
                at = i;
        }

        const std::string ws = aDoc.LastItemWhitespace();
        return at >= 0 ? aDoc.InsertAfter( at, aBody, ws ) : aDoc.Append( aBody, ws );
    };

    if( paper && paperItem >= 0 )
        aDoc.Replace( paperItem, paperText( aPage, head( aDoc.Item( (size_t) paperItem ) ) ) ); // KiCad 5: "page"
    else if( paper )
        paperItem = insert( paperText( aPage ), { "version", "generator", "generator_version", "general", "uuid" } );

    if( title )
    {
        const std::string text = titleText( aPage );

        if( titleItem >= 0 && text.empty() )
            aDoc.Remove( titleItem );
        else if( titleItem >= 0 )
            aDoc.Replace( titleItem, text );
        else
            insert( text, { "version", "generator", "generator_version", "general", "uuid", "page", "paper" } );
    }

    return true;
}


bool SamePage( const PageSettings& aLeft, const PageSettings& aRight )
{
    return samePaper( aLeft, aRight ) && sameTitle( aLeft, aRight );
}


PageSettings WithChanges( PageSettings aPage, const PageSettings& aFrom, const PageSettings& aTo )
{
    if( !samePaper( aFrom, aTo ) )
    {
        aPage.paper = aTo.paper;
        aPage.width = aTo.width;
        aPage.height = aTo.height;
        aPage.portrait = aTo.portrait;
    }

    auto take = []( std::string& aValue, const std::string& aOld, const std::string& aNew )
    {
        if( aOld != aNew )
            aValue = aNew;
    };

    take( aPage.title, aFrom.title, aTo.title );
    take( aPage.date, aFrom.date, aTo.date );
    take( aPage.revision, aFrom.revision, aTo.revision );
    take( aPage.company, aFrom.company, aTo.company );

    for( size_t k = 0; k < aPage.comments.size(); ++k )
        take( aPage.comments[k], aFrom.comments[k], aTo.comments[k] );

    return aPage;
}

} // namespace kp
