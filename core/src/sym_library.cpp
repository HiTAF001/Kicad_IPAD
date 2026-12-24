/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */
#include "sym_library.h"
#include "edit.h"
#include "i18n.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>
#include <tuple>

namespace kp
{

namespace
{

const char* const MANDATORY[] = { "Reference", "Value", "Footprint", "Datasheet", "Description" };

/// Fields every symbol has; a derived symbol's empty one leaves the parent's.
bool isMandatory( const std::string& aName )
{
    return std::find( std::begin( MANDATORY ), std::end( MANDATORY ), aName ) != std::end( MANDATORY );
}


/// "(private ...)" in front of a field's name shifts its arguments by one.
size_t nameIndex( const Tokens& aProperty )
{
    return aProperty.kids.size() > 1 && aProperty.kids[1].text == "private" ? 1 : 0;
}


Tokens* findProperty( Tokens& aSymbol, const std::string& aName )
{
    for( Tokens& k : aSymbol.kids )
    {
        if( k.head() == "property" && k.str( nameIndex( k ) ) == aName )
            return &k;
    }

    return nullptr;
}


/// Place for a new field: behind the last one, else in front of the units.
size_t propertyEnd( const Tokens& aSymbol )
{
    size_t units = aSymbol.kids.size();

    for( size_t i = aSymbol.kids.size(); i > 2; --i )
    {
        if( aSymbol.kids[i - 1].head() == "property" )
            return i;

        if( aSymbol.kids[i - 1].head() == "symbol" )
            units = i - 1;
    }

    return units;
}


/// Library name and colon removed: "Device:R" -> "R".
std::string bareName( const std::string& aName )
{
    size_t colon = aName.find( ':' );
    return colon == std::string::npos ? aName : aName.substr( colon + 1 );
}


/// Is this flag set? "(hide yes)", "(hide)" or a bare "hide".
bool flagOf( const Tokens& aList, std::string_view aKey )
{
    for( size_t i = 1; i < aList.kids.size(); ++i )
    {
        const Tokens& k = aList.kids[i];

        if( !k.list && k.text == aKey )
            return true;

        if( k.head() == aKey )
            return k.kids.size() < 2 || k.kids[1].text == "yes" || k.kids[1].text == "true";
    }

    return false;
}


void dropFlag( Tokens& aList, std::string_view aKey )
{
    aList.kids.erase( std::remove_if( aList.kids.begin() + 1, aList.kids.end(),
                                      [&]( const Tokens& k )
                                      { return k.head() == aKey || ( !k.list && k.text == aKey ); } ),
                      aList.kids.end() );
}


/// Writes tokens as KiCad 8 and later lay them out.
class Layout
{
public:
    std::string out;

    void list( const Tokens& aList, int aLevel )
    {
        put( "(" );
        bool wrapped = false;
        bool endsWithList = false;

        for( size_t i = 0; i < aList.kids.size(); ++i )
        {
            const Tokens& k = aList.kids[i];

            if( k.list )
            {
                const bool point = k.head() == "xy";

                // points share a line
                if( point && m_afterPoint && m_column < 99 )
                    put( " " );
                else
                    newLine( aLevel + 1 );

                m_afterPoint = point;
                list( k, aLevel + 1 );
            }
            else
            {
                if( i > 0 && ( m_afterPoint || m_column < 72 ) )
                {
                    put( " " );
                }
                else if( i > 0 )
                {
                    newLine( aLevel + 1 );
                    wrapped = true;
                }

                put( k.text );
            }

            endsWithList = k.list;
        }

        if( endsWithList || wrapped )
            newLine( aLevel );

        put( ")" );
    }

private:
    void put( const std::string& aText )
    {
        out += aText;
        m_column += aText.size();
    }

    void newLine( int aLevel )
    {
        out += '\n';
        out.append( (size_t) aLevel, '\t' );
        m_column = (size_t) aLevel;
    }

    size_t m_column = 0;
    bool   m_afterPoint = false;
};

} // anonymous namespace


// ---- tokens ----------------------------------------------------------------------------------

Tokens Tokens::From( const N& aNode, std::string_view aSource )
{
    Tokens t;

    if( !aNode.isList() )
    {
        t.text = std::string( aSource.substr( aNode.begin(), aNode.end() - aNode.begin() ) );
        return t;
    }

    t.list = true;
    t.kids.reserve( aNode.size() );

    for( N k = aNode.first(); k; k = k.next() )
        t.kids.push_back( From( k, aSource ) );

    return t;
}


Tokens Tokens::Parse( std::string_view aText )
{
    SPool   pool;
    SReader reader( aText.data(), aText.size() );
    return From( reader.ParseAll( pool ), aText );
}


Tokens Tokens::Atom( const std::string& aText )
{
    Tokens t;
    t.text = aText;
    return t;
}


Tokens Tokens::Quoted( const std::string& aText )
{
    return Atom( QuoteString( aText ) );
}


Tokens Tokens::List( const std::string& aKey, const std::vector<std::string>& aAtoms )
{
    Tokens t;
    t.list = true;
    t.kids.push_back( Atom( aKey ) );

    for( const std::string& a : aAtoms )
        t.kids.push_back( Atom( a ) );

    return t;
}


std::string Tokens::str( size_t k ) const
{
    if( k + 1 >= kids.size() || kids[k + 1].list )
        return std::string();

    const std::string& raw = kids[k + 1].text;

    if( raw.empty() || raw[0] != '"' )
        return raw;

    // let the reader undo the quotes and escapes
    const std::string one = "(x " + raw + ")";
    SPool             pool;
    SReader           reader( one.data(), one.size() );
    return std::string( reader.ParseAll( pool ).str( 0 ) );
}


double Tokens::num( size_t k ) const
{
    return k + 1 < kids.size() ? LimitNumber( ParseNumber( kids[k + 1].text ), MAX_LENGTH ) : 0.0;
}


Tokens* Tokens::find( std::string_view aKey )
{
    for( Tokens& k : kids )
    {
        if( k.list && k.head() == aKey )
            return &k;
    }

    return nullptr;
}


const Tokens* Tokens::find( std::string_view aKey ) const
{
    return const_cast<Tokens*>( this )->find( aKey );
}


void Tokens::removeAll( std::string_view aKey )
{
    kids.erase( std::remove_if( kids.begin(), kids.end(),
                                [&]( const Tokens& k ) { return k.list && k.head() == aKey; } ),
                kids.end() );
}


std::string FormatTokens( const Tokens& aTokens, int aLevel )
{
    if( !aTokens.list )
        return aTokens.text;

    Layout layout;
    layout.list( aTokens, aLevel );
    return std::move( layout.out );
}


std::string CompactTokens( const Tokens& aTokens )
{
    if( !aTokens.list )
        return aTokens.text;

    std::string out = "(";

    for( size_t i = 0; i < aTokens.kids.size(); ++i )
    {
        if( i > 0 && !aTokens.kids[i].list && !aTokens.kids[i - 1].list )
            out += ' ';

        out += CompactTokens( aTokens.kids[i] );
    }

    return out + ")";
}


// ---- libraries -------------------------------------------------------------------------------

SymbolInfo ReadSymbolInfo( const Tokens& aSymbol )
{
    SymbolInfo info;
    info.name = aSymbol.str( 0 );
    info.power = aSymbol.find( "power" ) != nullptr;

    if( const Tokens* parent = aSymbol.find( "extends" ) )
        info.parent = parent->str( 0 );

    for( const Tokens& k : aSymbol.kids )
    {
        if( k.head() != "property" )
            continue;

        const std::string name = k.str( 0 );

        if( name == "Reference" )
            info.reference = k.str( 1 );
        else if( name == "Footprint" )
            info.footprint = k.str( 1 );
        else if( name == "Description" || name == "ki_description" )
            info.description = k.str( 1 );
        else if( name == "ki_keywords" )
            info.keywords = k.str( 1 );
    }

    return info;
}


SymbolLibrary::SymbolLibrary( std::string aText ) :
        m_text( std::move( aText ) )
{
    SReader reader( m_text.data(), m_text.size() );
    SPool   pool;

    if( reader.OpenRoot() != "kicad_symbol_lib" )
        throw std::runtime_error( Tr( "Not a symbol library" ) );

    while( N item = reader.NextTopLevel( pool ) )
    {
        if( item.head() == "version" )
        {
            m_version = item.integer( 0 );
        }
        else if( item.head() == "symbol" )
        {
            m_ranges.push_back( { item.begin(), item.end() } );

            // only the symbol's own members are needed, not its units
            Tokens head;
            head.list = true;

            for( N k = item.first(); k; k = k.next() )
            {
                if( k.head() != "symbol" )
                    head.kids.push_back( Tokens::From( k, m_text ) );
            }

            m_symbols.push_back( ReadSymbolInfo( head ) );
        }

        pool.clear();
    }
}


std::string SymbolLibrary::Text( const std::string& aName ) const
{
    for( size_t i = 0; i < m_symbols.size(); ++i )
    {
        if( m_symbols[i].name == aName )
            return m_text.substr( m_ranges[i].first, m_ranges[i].second - m_ranges[i].first );
    }

    return std::string();
}


std::string SymbolLibrary::Single( const std::string& aName ) const
{
    return SymbolLibraryText( FlattenSymbol( aName, [&]( const std::string& n ) { return Text( n ); } ), m_version );
}


Tokens FlattenSymbol( const std::string& aName, const SymbolTextFn& aGet )
{
    std::vector<Tokens>   chain; // the symbol, its parent, the parent's parent ...
    std::set<std::string> seen;

    for( std::string name = aName; !name.empty(); )
    {
        const std::string text = seen.insert( name ).second ? aGet( name ) : std::string();

        if( text.empty() )
            throw std::runtime_error( TrF( "The library has no symbol \"{0}\"", { name } ) );

        chain.push_back( Tokens::Parse( text ) );
        const Tokens* parent = chain.back().find( "extends" );
        name = parent ? parent->str( 0 ) : std::string();
    }

    if( chain.empty() )
        throw std::runtime_error( TrF( "The library has no symbol \"{0}\"", { aName } ) );

    Tokens symbol = std::move( chain.back() );
    chain.pop_back();

    while( !chain.empty() )
    {
        for( Tokens& k : chain.back().kids )
        {
            if( k.head() == "property" )
            {
                const std::string name = k.str( nameIndex( k ) );
                const bool        keep = isMandatory( name ) || name == "ki_keywords" || name == "ki_fp_filters";

                if( keep && k.str( nameIndex( k ) + 1 ).empty() )
                    continue;

                if( Tokens* old = findProperty( symbol, name ) )
                    *old = std::move( k );
                else
                    symbol.kids.insert( symbol.kids.begin() + (long) propertyEnd( symbol ), std::move( k ) );
            }
            else if( k.head() == "embedded_files" || k.head() == "embedded_fonts" )
            {
                if( Tokens* old = symbol.find( k.head() ) )
                    *old = std::move( k );
                else
                    symbol.add( std::move( k ) );
            }
        }

        chain.pop_back();
    }

    RenameSymbol( symbol, aName );
    return symbol;
}


std::string SymbolLibraryText( const Tokens& aSymbol, int aVersion )
{
    return "(kicad_symbol_lib\n\t(version " + std::to_string( aVersion ) + ")\n\t(generator \"netloom\")\n\t"
           + FormatTokens( aSymbol, 1 ) + "\n)\n";
}


void RenameSymbol( Tokens& aSymbol, const std::string& aName )
{
    if( aSymbol.kids.size() < 2 )
        return;

    const std::string from = bareName( aSymbol.str( 0 ) );
    const std::string to = bareName( aName );
    aSymbol.kids[1] = Tokens::Quoted( aName );

    for( Tokens& k : aSymbol.kids )
    {
        if( k.head() != "symbol" || k.kids.size() < 2 )
            continue;

        const std::string unit = k.str( 0 );

        if( unit.compare( 0, from.size(), from ) == 0 )
            k.kids[1] = Tokens::Quoted( to + unit.substr( from.size() ) );
    }
}


// ---- other file versions ---------------------------------------------------------------------

namespace
{

/// Fields and text effects: how a file of version aTo hides them.
void convertField( Tokens& aField, int aTo )
{
    const bool hide = flagOf( aField, "hide" ) || ( aField.find( "effects" ) && flagOf( *aField.find( "effects" ), "hide" ) );
    const bool showName = flagOf( aField, "show_name" );
    const bool fixed = flagOf( aField, "do_not_autoplace" );

    dropFlag( aField, "hide" );
    dropFlag( aField, "show_name" );
    dropFlag( aField, "do_not_autoplace" );
    aField.removeAll( "id" );

    if( Tokens* effects = aField.find( "effects" ) )
        dropFlag( *effects, "hide" );

    size_t at = aField.kids.size();

    for( size_t i = 0; i < aField.kids.size(); ++i )
    {
        if( aField.kids[i].head() == "effects" )
        {
            at = i;
            break;
        }
    }

    auto put = [&]( Tokens aToken ) { aField.kids.insert( aField.kids.begin() + (long) at++, std::move( aToken ) ); };

    if( aTo >= SCH_FIELD_FLAGS )
    {
        put( Tokens::List( "show_name", { showName ? "yes" : "no" } ) );
        put( Tokens::List( "do_not_autoplace", { fixed ? "yes" : "no" } ) );
    }
    else
    {
        if( showName )
            put( Tokens::List( "show_name" ) );

        if( fixed )
            put( Tokens::List( "do_not_autoplace" ) );
    }

    if( hide && aTo >= SCH_FIELD_HIDE )
        put( Tokens::List( "hide", { "yes" } ) );
    else if( hide && aField.find( "effects" ) )
        aField.find( "effects" )->add( Tokens::List( "hide", { "yes" } ) );
}


/// "hide" of a pin, of the pin names or of the pin numbers.
void convertHide( Tokens& aList, int aTo, bool aLast )
{
    if( !flagOf( aList, "hide" ) )
    {
        dropFlag( aList, "hide" );
        return;
    }

    dropFlag( aList, "hide" );

    Tokens hide = aTo >= SCH_HIDE_LISTS ? Tokens::List( "hide", { "yes" } ) : Tokens::Atom( "hide" );

    if( aLast || aList.kids.size() < 3 )
    {
        aList.add( std::move( hide ) );
        return;
    }

    // a pin: behind its length
    size_t at = 3;

    for( size_t i = 3; i < aList.kids.size(); ++i )
    {
        if( aList.kids[i].head() == "length" )
            at = i + 1;
    }

    aList.kids.insert( aList.kids.begin() + (long) at, std::move( hide ) );
}


/// Items of a unit. False if the older format cannot hold one of them.
bool convertItem( Tokens& aItem, int aFrom, int aTo )
{
    if( aItem.head() == "pin" )
    {
        convertHide( aItem, aTo, false );

        for( const char* key : { "name", "number" } )
        {
            Tokens* text = aItem.find( key );

            if( !text || text->kids.size() < 2 )
                continue;

            const std::string value = text->str( 0 );

            if( value == "~" && aFrom < SCH_EMPTY_TEXT && aTo >= SCH_EMPTY_TEXT )
                text->kids[1] = Tokens::Quoted( "" );
            else if( value.empty() && aTo < SCH_EMPTY_TEXT )
                text->kids[1] = Tokens::Quoted( "~" );

            if( key[1] == 'u' && value.size() > 1 && value[0] == '[' && aTo < SCH_STACKED_PINS )
                return false;
        }

        return true;
    }

    if( aTo < SCH_ROUNDED_RECT && aItem.head() == "rectangle" )
        aItem.removeAll( "radius" );

    return true;
}

} // anonymous namespace


bool ConvertSymbol( Tokens& aSymbol, int aFrom, int aTo )
{
    if( Tokens* power = aSymbol.find( "power" ) )
    {
        const bool local = power->str( 0 ) == "local";

        if( local && aTo < SCH_POWER_SCOPE )
            return false;

        *power = aTo >= SCH_POWER_SCOPE ? Tokens::List( "power", { local ? "local" : "global" } ) : Tokens::List( "power" );
    }

    if( const Tokens* groups = aSymbol.find( "jumper_pin_groups" ); groups && aTo < SCH_JUMPER_PINS )
    {
        if( groups->kids.size() > 1 )
            return false;

        aSymbol.removeAll( "jumper_pin_groups" );
    }

    if( aTo < SCH_JUMPER_PINS )
        aSymbol.removeAll( "duplicate_pin_numbers_are_jumpers" );

    if( aTo < SCH_BODY_STYLES )
        aSymbol.removeAll( "body_styles" );

    if( aTo < SCH_FIELD_FLAGS )
        aSymbol.removeAll( "in_pos_files" );

    // sheets keep fonts and files of their own
    if( aTo < SCH_HIDE_LISTS )
    {
        aSymbol.removeAll( "embedded_fonts" );
        aSymbol.removeAll( "embedded_files" );
    }

    for( const char* key : { "pin_names", "pin_numbers" } )
    {
        if( Tokens* k = aSymbol.find( key ) )
        {
            convertHide( *k, aTo, true );

            if( k->kids.size() < 2 )
                aSymbol.removeAll( key );
        }
    }

    for( Tokens& k : aSymbol.kids )
    {
        if( k.head() == "property" )
        {
            if( k.str( 0 ) == "ki_description" )
                k.kids[1] = Tokens::Quoted( "Description" );

            convertField( k, aTo );
        }
        else if( k.head() == "symbol" )
        {
            for( Tokens& item : k.kids )
            {
                if( item.list && !convertItem( item, aFrom, aTo ) )
                    return false;
            }
        }
        else if( k.list && !convertItem( k, aFrom, aTo ) )
        {
            return false;
        }
    }

    // private fields came with KiCad 9
    if( aTo < 20241209 )
    {
        aSymbol.kids.erase( std::remove_if( aSymbol.kids.begin(), aSymbol.kids.end(),
                                            []( const Tokens& k ) { return k.head() == "property" && nameIndex( k ) == 1; } ),
                            aSymbol.kids.end() );
    }

    return true;
}


// ---- comparing -------------------------------------------------------------------------------

LibSymbol ParseLibSymbol( const Tokens& aSymbol, int aVersion )
{
    const std::string text = "(kicad_sch (version " + std::to_string( aVersion ) + ") (lib_symbols "
                             + FormatTokens( aSymbol, 0 ) + "))";
    SchScreen         screen;
    ParseSchematicFile( screen, text.data(), text.size() );

    if( screen.libSymbols.empty() )
        throw std::runtime_error( Tr( "Not a symbol library" ) );

    return screen.libSymbols.begin()->second;
}


bool SameSymbolShape( const LibSymbol& a, const LibSymbol& b )
{
    auto at = []( const Pt& p ) { return std::make_pair( std::llround( p.x * 1e4 ), std::llround( p.y * 1e4 ) ); };

    if( a.power != b.power || a.localPower != b.localPower || a.unitCount != b.unitCount || a.pins.size() != b.pins.size()
        || a.graphics.size() != b.graphics.size() )
    {
        return false;
    }

    // KiCad sorts pins and shapes when it saves
    using PinKey = std::tuple<int, int, std::string, std::string, std::pair<long long, long long>, int, long long, int, int, bool>;
    using ShapeKey = std::tuple<int, int, int, std::vector<std::pair<long long, long long>>, long long, int, std::string>;

    auto pins = [&]( const LibSymbol& s )
    {
        std::multiset<PinKey> keys;

        for( const LibPin& p : s.pins )
        {
            keys.insert( { p.unit, p.bodyStyle, p.number, p.name, at( p.pos ), p.orient, std::llround( p.length * 1e4 ),
                           (int) p.type, (int) p.shape, p.visible } );
        }

        return keys;
    };

    auto shapes = [&]( const LibSymbol& s )
    {
        std::multiset<ShapeKey> keys;

        for( const SchGraphic& g : s.graphics )
        {
            std::vector<std::pair<long long, long long>> pts;

            for( const Pt& p : g.pts )
                pts.push_back( at( p ) );

            for( const Pt& p : { g.center, g.start, g.mid, g.end, g.textPos } )
                pts.push_back( at( p ) );

            keys.insert( { g.unit, g.bodyStyle, (int) g.kind, pts, std::llround( g.radius * 1e4 ), (int) g.fill, g.text } );
        }

        return keys;
    };

    return pins( a ) == pins( b ) && shapes( a ) == shapes( b );
}


std::string JoinSymbolFiles( const std::vector<std::string>& aFiles )
{
    std::string                                      header;
    std::vector<std::pair<std::string, std::string>> symbols; // name, text

    for( const std::string& text : aFiles )
    {
        std::string fileHeader;
        bool        inSymbol = false;
        size_t      at = 0;

        // KiCad's layout puts each symbol of a library on lines of its own that start with
        // "\t(symbol ", and the library's closing parenthesis alone on the last line
        while( at < text.size() )
        {
            size_t end = text.find( '\n', at );
            end = end == std::string::npos ? text.size() : end + 1;
            const std::string_view line( text.data() + at, end - at );
            at = end;

            if( line.substr( 0, 9 ) == "\t(symbol " )
            {
                const size_t open = line.find( '"' );
                const size_t close = open == std::string_view::npos ? open : line.find( '"', open + 1 );

                if( close == std::string_view::npos )
                    throw std::runtime_error( "a symbol without a name" );

                symbols.emplace_back( std::string( line.substr( open + 1, close - open - 1 ) ), std::string() );
                inSymbol = true;
            }
            else if( !inSymbol )
            {
                fileHeader += line;
                continue;
            }
            else if( line == ")\n" || line == ")" )
            {
                break;
            }

            symbols.back().second += line;
        }

        if( header.empty() && inSymbol )
            header = std::move( fileHeader );
    }

    if( header.compare( 0, 17, "(kicad_symbol_lib" ) != 0 )
        throw std::runtime_error( "no symbol library" );

    std::stable_sort( symbols.begin(), symbols.end(),
                      []( const auto& a, const auto& b ) { return a.first < b.first; } );

    for( const auto& [name, text] : symbols )
        header += text;

    return header + ")\n";
}

} // namespace kp
