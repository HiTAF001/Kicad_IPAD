/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */
#include "symgen.h"
#include "i18n.h"
#include "json.h"
#include "sexpr.h"
#include "sexpr_out.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <set>

namespace kp
{

namespace
{

constexpr double kGrid = 2.54;          ///< 100 mil: pin ends sit on it
constexpr double kPinLength = 2.54;     ///< 150 mil (3.81) when a pin number has three or more characters
constexpr double kNameOffset = 1.016;   ///< pin name distance from the body edge
constexpr double kTextSize = 1.27;
constexpr double kCharWidth = 1.1;      ///< generous width of one character at 1.27 mm
constexpr double kBodyLine = 0.254;
constexpr int    kSymbolVersion = 20241209; ///< KiCad 9 symbol library format

const char* kTypes[] = { "input",          "output",       "bidirectional", "tri_state",
                         "passive",        "free",         "unspecified",   "power_in",
                         "power_out",      "open_collector", "open_emitter", "no_connect" };

const char* kShapes[] = { "line",       "inverted",  "clock",          "inverted_clock", "input_low",
                          "clock_low",  "output_low", "edge_clock_high", "non_logic" };

std::string lower( std::string s )
{
    for( char& ch : s )
        ch = (char) std::tolower( (unsigned char) ch );

    return s;
}

std::string trim( const std::string& s )
{
    size_t a = s.find_first_not_of( " \t\r\n" );
    size_t b = s.find_last_not_of( " \t\r\n" );
    return a == std::string::npos ? std::string() : s.substr( a, b - a + 1 );
}

/// KiCad electrical type for what a datasheet or a user writes; empty when unknown.
std::string normalizeType( const std::string& aType )
{
    std::string t = lower( trim( aType ) );

    for( char& ch : t )
    {
        if( ch == ' ' || ch == '-' )
            ch = '_';
    }

    for( const char* k : kTypes )
    {
        if( t == k )
            return k;
    }

    static const std::pair<const char*, const char*> synonyms[] = {
        { "", "unspecified" },          { "i", "input" },          { "in", "input" },
        { "o", "output" },              { "out", "output" },       { "io", "bidirectional" },
        { "i/o", "bidirectional" },     { "bidir", "bidirectional" }, { "bidi", "bidirectional" },
        { "tristate", "tri_state" },    { "3_state", "tri_state" }, { "three_state", "tri_state" },
        { "power", "power_in" },        { "pwr", "power_in" },     { "supply", "power_in" },
        { "ground", "power_in" },       { "gnd", "power_in" },     { "p", "power_in" },
        { "nc", "no_connect" },         { "not_connected", "no_connect" },
        { "oc", "open_collector" },     { "od", "open_collector" }, { "open_drain", "open_collector" },
        { "oe", "open_emitter" },       { "open_source", "open_emitter" },
        { "analog", "passive" },        { "a", "passive" },        { "pass", "passive" },
    };

    for( const auto& s : synonyms )
    {
        if( t == s.first )
            return s.second;
    }

    return std::string();
}

/// "~OE", "/OE" and "OE#" (active low) -> "~{OE}" as KiCad draws an overbar.
std::string normalizeName( const std::string& aName )
{
    std::string n = trim( aName );

    if( n.empty() )
        return "~";

    if( n.size() > 1 && ( n[0] == '~' || n[0] == '/' ) && n[1] != '{' )
        return "~{" + n.substr( 1 ) + "}";

    if( n.size() > 1 && n.back() == '#' )
        return "~{" + n.substr( 0, n.size() - 1 ) + "}";

    return n;
}

/// Width of a pin name as drawn (overbar markup not counted).
double nameWidth( const std::string& aName )
{
    if( aName == "~" )
        return 0.0;

    size_t chars = 0;

    for( size_t i = 0; i < aName.size(); ++i )
    {
        unsigned char ch = (unsigned char) aName[i];

        if( ( ch == '~' || ch == '^' || ch == '_' ) && i + 1 < aName.size() && aName[i + 1] == '{' )
        {
            ++i;
            continue;
        }

        if( ch == '{' || ch == '}' || ( ch & 0xC0 ) == 0x80 )
            continue;

        ++chars;
    }

    return chars * kCharWidth;
}

bool looksLikeGround( const std::string& aName )
{
    std::string n = lower( aName );

    for( char& ch : n )
    {
        if( ch == '~' || ch == '{' || ch == '}' )
            ch = ' ';
    }

    n = trim( n );
    static const char* grounds[] = { "gnd", "vss", "vee", "agnd", "dgnd", "pgnd", "gnda", "gndd", "sgnd",
                                     "vssa", "vssd", "avss", "dvss", "v-", "vneg", "ep", "epad", "pad", "0v" };

    for( const char* g : grounds )
    {
        if( n == g || n.rfind( std::string( g ) + "_", 0 ) == 0 || n.rfind( std::string( g ) + " ", 0 ) == 0 )
            return true;
    }

    return n.rfind( "gnd", 0 ) == 0 || n.rfind( "vss", 0 ) == 0;
}

/// 0 left, 1 right, 2 top, 3 bottom, -1 = to be balanced between left and right.
int sideOf( const SymbolPin& aPin, const std::string& aType )
{
    std::string s = lower( trim( aPin.side ) );

    if( s == "left" || s == "l" || s == "west" )
        return 0;

    if( s == "right" || s == "r" || s == "east" )
        return 1;

    if( s == "top" || s == "t" || s == "up" || s == "north" )
        return 2;

    if( s == "bottom" || s == "b" || s == "down" || s == "south" )
        return 3;

    if( aType == "power_in" )
        return looksLikeGround( aPin.name ) ? 3 : 2;

    if( aType == "input" )
        return 0;

    if( aType == "output" || aType == "tri_state" || aType == "open_collector" || aType == "open_emitter"
        || aType == "power_out" )
    {
        return 1;
    }

    return -1;
}

double snapUp( double v )
{
    return std::ceil( v / kGrid - 1e-6 ) * kGrid;
}

double clean( double v )
{
    double r = std::round( v * 1e4 ) / 1e4;
    return r == 0.0 ? 0.0 : r;
}

/// A pin position: pins of a stacked power slot share it.
struct PinSlot
{
    std::vector<size_t> pins; ///< indexes into the resolved pin list, first = the visible one
};

struct Resolved
{
    SymbolPin pin;
    bool      stacked = false; ///< hidden passive copy under the visible pin
};

SOut textEffects( const char* aJustify = nullptr, bool aHide = false )
{
    SOut e( "effects" );
    e.Add( "font" ).Add( "size" ).Num( kTextSize ).Num( kTextSize );

    if( aJustify )
        e.Add( "justify" ).Atom( aJustify );

    if( aHide )
        e.Add( "hide" ).Atom( "yes" );

    return e;
}

} // namespace


std::string SafePartName( const std::string& aName )
{
    std::string out;

    for( char ch : trim( aName ) )
    {
        unsigned char u = (unsigned char) ch;

        if( u < 0x20 || std::string( "<>:\"/\\|?* \t" ).find( ch ) != std::string::npos )
            out += '_';
        else
            out += ch;
    }

    return out;
}


bool ParseSymbolSpec( const std::string& aJson, SymbolSpec& aSpec, std::string& aError )
{
    JValue      root;
    std::string err;

    if( !ParseJson( aJson.data(), aJson.size(), root, err, MAX_NUMBER ) || !root.IsObject() )
    {
        aError = TrF( "Not a valid symbol description: {0}", { err.empty() ? std::string( "JSON" ) : err } );
        return false;
    }

    auto str = []( const JValue& aObj, const char* aKey ) -> std::string
    {
        const JValue* v = aObj.Get( aKey );

        if( !v )
            return std::string();

        if( v->IsString() )
            return v->s;

        if( v->type == JValue::NUM )
            return FormatNumber( v->n );

        return std::string();
    };

    SymbolSpec s;
    s.name = str( root, "name" );
    s.reference = str( root, "reference" );
    s.value = str( root, "value" );
    s.footprint = str( root, "footprint" );
    s.datasheet = str( root, "datasheet" );
    s.description = str( root, "description" );
    s.keywords = str( root, "keywords" );
    s.fpFilters = str( root, "fp_filters" );

    if( s.reference.empty() )
        s.reference = "U";

    const JValue* pins = root.Get( "pins" );

    if( !pins || !pins->IsArray() )
    {
        aError = TrF( "Not a valid symbol description: {0}", { "pins" } );
        return false;
    }

    for( const JValue& p : pins->arr )
    {
        if( !p.IsObject() )
        {
            aError = TrF( "Not a valid symbol description: {0}", { "pins" } );
            return false;
        }

        SymbolPin pin;
        pin.number = trim( str( p, "number" ) );
        pin.name = str( p, "name" );
        pin.type = str( p, "type" );
        pin.side = str( p, "side" );
        pin.shape = str( p, "shape" );
        const JValue* h = p.Get( "hidden" );
        pin.hidden = h && h->type == JValue::BOOL && h->b;
        s.pins.push_back( pin );
    }

    aSpec = s;
    return true;
}


bool GenerateSymbol( const SymbolSpec& aSpec, GeneratedPart& aOut, std::string& aError )
{
    std::string name = SafePartName( aSpec.name );

    if( name.empty() )
    {
        aError = Tr( "The part needs a name" );
        return false;
    }

    if( aSpec.pins.empty() )
    {
        aError = Tr( "The pin list is empty" );
        return false;
    }

    std::vector<std::string> warnings;
    std::vector<Resolved>    pins;
    std::set<std::string>    numbers;
    bool                     longNumbers = false;

    for( const SymbolPin& p : aSpec.pins )
    {
        Resolved r;
        r.pin = p;
        r.pin.number = trim( p.number );
        r.pin.name = normalizeName( p.name );

        if( r.pin.number.empty() )
        {
            aError = TrF( "Pin {0} has no number", { r.pin.name } );
            return false;
        }

        if( !numbers.insert( r.pin.number ).second )
        {
            aError = TrF( "Pin number {0} is used twice", { r.pin.number } );
            return false;
        }

        std::string type = normalizeType( p.type );

        if( type.empty() )
        {
            warnings.push_back( TrF( "Pin {0}: unknown type \"{1}\", set to unspecified", { r.pin.number, p.type } ) );
            type = "unspecified";
        }

        r.pin.type = type;
        std::string shape = lower( trim( p.shape ) );
        r.pin.shape = "line";

        for( const char* k : kShapes )
        {
            if( shape == k )
                r.pin.shape = k;
        }

        longNumbers |= r.pin.number.size() >= 3;
        pins.push_back( r );
    }

    // sides, balancing the pins that could go either way; stacked power pins share a slot
    std::vector<PinSlot> sides[4];
    std::vector<size_t> loose;

    for( size_t i = 0; i < pins.size(); ++i )
    {
        int side = sideOf( pins[i].pin, pins[i].pin.type );

        if( !pins[i].pin.side.empty() && side == -1 )
        {
            aError = TrF( "Pin {0}: unknown side \"{1}\"", { pins[i].pin.number, pins[i].pin.side } );
            return false;
        }

        if( side == -1 )
        {
            loose.push_back( i );
            continue;
        }

        bool power = pins[i].pin.type == "power_in" || pins[i].pin.type == "power_out";
        bool stacked = false;

        if( power && pins[i].pin.name != "~" )
        {
            for( PinSlot& slot : sides[side] )
            {
                const SymbolPin& first = pins[slot.pins.front()].pin;

                if( first.name == pins[i].pin.name && first.type == pins[i].pin.type )
                {
                    slot.pins.push_back( i );
                    pins[i].stacked = true;
                    stacked = true;
                    break;
                }
            }
        }

        if( !stacked )
            sides[side].push_back( { { i } } );
    }

    // pins that could go either way: the first ones fill the left side up to half, the rest go
    // right, so ports listed in order stay together
    size_t total = sides[0].size() + sides[1].size() + loose.size();
    size_t wantLeft = ( total + 1 ) / 2;
    size_t toLeft = wantLeft > sides[0].size() ? std::min( loose.size(), wantLeft - sides[0].size() ) : 0;

    for( size_t k = 0; k < loose.size(); ++k )
        sides[k < toLeft ? 0 : 1].push_back( { { loose[k] } } );

    double pinLen = longNumbers ? 3.81 : kPinLength;
    double widths[4] = { 0, 0, 0, 0 };

    for( int s = 0; s < 4; ++s )
    {
        for( const PinSlot& slot : sides[s] )
            widths[s] = std::max( widths[s], nameWidth( pins[slot.pins.front()].pin.name ) );
    }

    size_t rows = std::max<size_t>( 1, std::max( sides[0].size(), sides[1].size() ) );
    size_t cols = std::max( sides[2].size(), sides[3].size() );

    // half width: names of both sides side by side, or the top / bottom pins
    double halfW = std::max( { ( widths[0] + widths[1] + 2 * kNameOffset + kGrid ) / 2,
                               cols ? ( cols - 1 ) * kGrid / 2 + kGrid : 0.0, 2 * kGrid } );
    double endX = snapUp( halfW + pinLen );
    halfW = endX - pinLen;

    // vertical: top pin names hang down from the top edge, then the rows, then bottom names
    double topMargin = sides[2].empty() ? kGrid : std::max( kGrid, widths[2] + kNameOffset + kTextSize );
    double bottomMargin = sides[3].empty() ? kGrid : std::max( kGrid, widths[3] + kNameOffset + kTextSize );
    double topEnd = snapUp( topMargin + pinLen );
    double bottomEnd = -(double) ( rows - 1 ) * kGrid - snapUp( bottomMargin + pinLen );
    double top = topEnd - pinLen;
    double bottom = bottomEnd + pinLen;
    double shift = std::round( -( top + bottom ) / 2 / kGrid ) * kGrid;
    top += shift;
    bottom += shift;
    topEnd += shift;
    bottomEnd += shift;

    struct Placement
    {
        double x, y;
        int    angle;
    };

    std::vector<Placement> where( pins.size() );

    for( int s = 0; s < 2; ++s )
    {
        for( size_t r = 0; r < sides[s].size(); ++r )
        {
            for( size_t i : sides[s][r].pins )
                where[i] = { s == 0 ? -endX : endX, shift - (double) r * kGrid, s == 0 ? 0 : 180 };
        }
    }

    for( int s = 2; s < 4; ++s )
    {
        if( sides[s].empty() )
            continue;

        double x0 = -(double) ( ( sides[s].size() - 1 ) / 2 ) * kGrid;

        for( size_t c = 0; c < sides[s].size(); ++c )
        {
            for( size_t i : sides[s][c].pins )
                where[i] = { x0 + c * kGrid, s == 2 ? topEnd : bottomEnd, s == 2 ? 270 : 90 };
        }
    }

    // the library
    SOut root( "kicad_symbol_lib" );
    root.Add( "version" ).Atom( std::to_string( kSymbolVersion ) );
    root.Add( "generator" ).Str( "netloom" );
    root.Add( "generator_version" ).Str( "0.9" );

    SOut& sym = root.Add( "symbol" );
    sym.Str( name );
    sym.Add( "pin_names" ).Add( "offset" ).Num( kNameOffset );
    sym.Add( "exclude_from_sim" ).Atom( "no" );
    sym.Add( "in_bom" ).Atom( "yes" );
    sym.Add( "on_board" ).Atom( "yes" );

    double textTop = ( sides[2].empty() ? top : topEnd ) + kTextSize;
    double textBottom = ( sides[3].empty() ? bottom : bottomEnd ) - kTextSize;

    auto property = [&]( const char* aKey, const std::string& aValue, double x, double y, bool aHide )
    {
        SOut& p = sym.Add( "property" );
        p.Str( aKey ).Str( aValue );
        p.Add( "at" ).Num( clean( x ) ).Num( clean( y ) ).Num( 0 );
        p.Add( textEffects( nullptr, aHide ) );
    };

    property( "Reference", aSpec.reference.empty() ? std::string( "U" ) : aSpec.reference, 0, textTop, false );
    property( "Value", aSpec.value.empty() ? name : aSpec.value, 0, textBottom, false );
    property( "Footprint", aSpec.footprint, 0, 0, true );
    property( "Datasheet", aSpec.datasheet.empty() ? std::string( "~" ) : aSpec.datasheet, 0, 0, true );
    property( "Description", aSpec.description, 0, 0, true );

    if( !aSpec.keywords.empty() )
        property( "ki_keywords", aSpec.keywords, 0, 0, true );

    if( !aSpec.fpFilters.empty() )
        property( "ki_fp_filters", aSpec.fpFilters, 0, 0, true );

    SOut& body = sym.Add( "symbol" );
    body.Str( name + "_0_1" );
    SOut& rect = body.Add( "rectangle" );
    rect.Add( SXY( "start", clean( -halfW ), clean( top ) ) );
    rect.Add( SXY( "end", clean( halfW ), clean( bottom ) ) );
    SOut& st = rect.Add( "stroke" );
    st.Add( "width" ).Num( kBodyLine );
    st.Add( "type" ).Atom( "default" );
    rect.Add( "fill" ).Add( "type" ).Atom( "background" );

    SOut& unit = sym.Add( "symbol" );
    unit.Str( name + "_1_1" );

    for( size_t i = 0; i < pins.size(); ++i )
    {
        const SymbolPin& p = pins[i].pin;
        SOut&            pin = unit.Add( "pin" );
        pin.Atom( pins[i].stacked ? "passive" : p.type ).Atom( p.shape );
        pin.Add( "at" ).Num( clean( where[i].x ) ).Num( clean( where[i].y ) ).Num( where[i].angle );
        pin.Add( "length" ).Num( pinLen );

        if( p.hidden || pins[i].stacked )
            pin.Add( "hide" ).Atom( "yes" );

        pin.Add( "name" ).Str( p.name ).Add( textEffects() );
        pin.Add( "number" ).Str( p.number ).Add( textEffects() );
    }

    sym.Add( "embedded_fonts" ).Atom( "no" );

    aOut.name = name;
    aOut.text.clear();
    root.Write( aOut.text );
    aOut.warnings = warnings;
    return true;
}


namespace
{

struct LibTree
{
    std::string text;
    SPool       pool;
    N           root;

    bool Parse( const std::string& aText, const char* aHead )
    {
        text = aText;
        SReader r( text.data(), text.size() );
        root = r.ParseAll( pool );
        return root.isList() && root.head() == aHead;
    }
};

struct Patch
{
    size_t      begin, end;
    std::string text;
};

std::string applyPatches( const std::string& aText, std::vector<Patch> aPatches )
{
    std::sort( aPatches.begin(), aPatches.end(), []( const Patch& a, const Patch& b ) { return a.begin > b.begin; } );
    std::string out = aText;

    for( const Patch& p : aPatches )
        out.replace( p.begin, p.end - p.begin, p.text );

    return out;
}

/// Byte offset of a list's closing parenthesis.
size_t closingParen( const N& aList )
{
    return aList.end() - 1;
}

/// Line ending used by a file.
std::string newlineOf( const std::string& aText )
{
    size_t lf = aText.find( '\n' );
    return lf != std::string::npos && lf > 0 && aText[lf - 1] == '\r' ? "\r\n" : "\n";
}

std::string withNewlines( std::string aText, const std::string& aNewline )
{
    if( aNewline == "\n" )
        return aText;

    std::string out;

    for( char ch : aText )
    {
        if( ch == '\n' )
            out += aNewline;
        else
            out += ch;
    }

    return out;
}

} // namespace


bool PutSymbolsInLibrary( const std::string& aLibrary, const std::string& aSymbols, std::string& aOut,
                          std::string& aError )
{
    try
    {
        LibTree add;

        if( !add.Parse( aSymbols, "kicad_symbol_lib" ) )
        {
            aError = Tr( "Not a symbol library" );
            return false;
        }

        std::string lib = aLibrary;

        if( lib.find_first_not_of( " \t\r\n" ) == std::string::npos )
        {
            SOut root( "kicad_symbol_lib" );
            root.Add( "version" ).Atom( std::to_string( kSymbolVersion ) );
            root.Add( "generator" ).Str( "netloom" );
            root.Add( "generator_version" ).Str( "0.9" );
            lib.clear();
            root.Write( lib );
        }

        LibTree base;

        if( !base.Parse( lib, "kicad_symbol_lib" ) )
        {
            aError = Tr( "Not a symbol library" );
            return false;
        }

        std::string             nl = newlineOf( lib );
        std::map<std::string, N> existing;

        for( N c = base.root.first(); c; c = c.next() )
        {
            if( c.isList() && c.head() == "symbol" )
                existing[std::string( c.str( 0 ) )] = c;
        }

        std::vector<Patch> patches;
        std::string        appended;

        for( N c = add.root.first(); c; c = c.next() )
        {
            if( !c.isList() || c.head() != "symbol" )
                continue;

            std::string text = withNewlines( add.text.substr( c.begin(), c.end() - c.begin() ), nl );
            auto        it = existing.find( std::string( c.str( 0 ) ) );

            if( it != existing.end() )
                patches.push_back( { it->second.begin(), it->second.end(), text } );
            else
                appended += "\t" + text + nl;
        }

        if( !appended.empty() )
        {
            // after the last child, keeping the closing parenthesis on its own line
            size_t close = closingParen( base.root );
            size_t lineStart = lib.rfind( '\n', close );
            bool   ownLine = lineStart != std::string::npos
                           && lib.find_first_not_of( " \t\r", lineStart + 1 ) == close;

            if( ownLine )
                patches.push_back( { lineStart + 1, lineStart + 1, appended } );
            else
                patches.push_back( { close, close, nl + appended } );
        }

        // a library older than the KiCad 9 format takes the newer version number
        N version = base.root.find( "version" );

        if( version && version.arg( 0 ) && version.integer( 0 ) < kSymbolVersion )
            patches.push_back( { version.arg( 0 ).begin(), version.arg( 0 ).end(), std::to_string( kSymbolVersion ) } );

        aOut = applyPatches( lib, patches );
        return true;
    }
    catch( const std::exception& e )
    {
        aError = TrF( "The file could not be read: {0}", { e.what() } );
        return false;
    }
}


bool PutLibraryRow( const std::string& aTable, bool aSymbols, const std::string& aName, const std::string& aUri,
                    const std::string& aDescr, std::string& aOut, std::string& aError )
{
    const char* head = aSymbols ? "sym_lib_table" : "fp_lib_table";

    try
    {
        std::string table = aTable;

        if( table.find_first_not_of( " \t\r\n" ) == std::string::npos )
            table = std::string( "(" ) + head + "\n\t(version 7)\n)\n";

        LibTree t;

        if( !t.Parse( table, head ) )
        {
            aError = Tr( "Not a library table" );
            return false;
        }

        std::string nl = newlineOf( table );
        std::string row = "(lib (name " + QuoteString( aName ) + ")(type \"KiCad\")(uri " + QuoteString( aUri )
                          + ")(options \"\")(descr " + QuoteString( aDescr ) + "))";

        for( N c = t.root.first(); c; c = c.next() )
        {
            if( c.isList() && c.head() == "lib" && c.find( "name" ) && c.find( "name" ).str( 0 ) == aName )
            {
                aOut = applyPatches( table, { { c.begin(), c.end(), row } } );
                return true;
            }
        }

        size_t close = closingParen( t.root );
        size_t lineStart = table.rfind( '\n', close );
        bool   ownLine = lineStart != std::string::npos && table.find_first_not_of( " \t\r", lineStart + 1 ) == close;

        if( ownLine )
            aOut = applyPatches( table, { { lineStart + 1, lineStart + 1, "\t" + row + nl } } );
        else
            aOut = applyPatches( table, { { close, close, nl + "\t" + row + nl } } );

        return true;
    }
    catch( const std::exception& e )
    {
        aError = TrF( "The file could not be read: {0}", { e.what() } );
        return false;
    }
}

} // namespace kp
