/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * The rules follow KiCad's BOARD_NETLIST_UPDATER (pcbnew/netlist_reader) with the options of
 * the "Update PCB from Schematic" dialog left at their defaults: footprints are found through
 * their symbol path, nothing is deleted and footprints are not replaced; and the netlist
 * exporter (eeschema/netlist_exporters/netlist_exporter_xml.cpp) for which symbols, pins and
 * nets reach the board.
 */
#include "sch_to_pcb.h"
#include "connectivity.h"
#include "i18n.h"
#include "sexpr.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>

namespace kp
{

namespace
{

// ------------------------------------------------------------------------------ text helpers

std::string lowerAscii( std::string aText )
{
    for( char& c : aText )
        c = (char) std::tolower( (unsigned char) c );

    return aText;
}


/// KiCad's natural order (digit runs compare as numbers), ignoring case.
int naturalCompare( const std::string& aA, const std::string& aB )
{
    size_t i = 0, j = 0;

    while( i < aA.size() && j < aB.size() )
    {
        if( std::isdigit( (unsigned char) aA[i] ) && std::isdigit( (unsigned char) aB[j] ) )
        {
            size_t ie = i, je = j;

            while( ie < aA.size() && std::isdigit( (unsigned char) aA[ie] ) )
                ++ie;

            while( je < aB.size() && std::isdigit( (unsigned char) aB[je] ) )
                ++je;

            size_t is = aA.find_first_not_of( '0', i ), js = aB.find_first_not_of( '0', j );
            is = is == std::string::npos || is > ie ? ie : is;
            js = js == std::string::npos || js > je ? je : js;

            if( ie - is != je - js )
                return ie - is < je - js ? -1 : 1;

            int c = aA.compare( is, ie - is, aB, js, je - js );

            if( c )
                return c < 0 ? -1 : 1;

            i = ie;
            j = je;
        }
        else
        {
            int a = std::tolower( (unsigned char) aA[i] ), b = std::tolower( (unsigned char) aB[j] );

            if( a != b )
                return a < b ? -1 : 1;

            ++i;
            ++j;
        }
    }

    if( i < aA.size() )
        return 1;

    return j < aB.size() ? -1 : 0;
}


/// A UUID the way KiCad's KIID compares it: 16 bytes, so hyphens and case do not matter, and a
/// legacy 8 digit time stamp is the last 4 bytes of an otherwise empty UUID.
std::string normalizeKiid( const std::string& aText )
{
    std::string t = lowerAscii( aText );

    if( !t.empty() && t.size() <= 8
        && std::all_of( t.begin(), t.end(), []( unsigned char c ) { return std::isxdigit( c ); } ) )
        return std::string( 24, '0' ) + std::string( 8 - t.size(), '0' ) + t;

    std::string out;

    for( char c : t )
    {
        if( c != '-' )
            out += c;
    }

    return out;
}


/// "/uuid/uuid/uuid" with every step normalised.
std::string normalizePath( const std::string& aPath )
{
    std::string out;
    size_t      start = 0;

    while( start <= aPath.size() )
    {
        size_t slash = aPath.find( '/', start );
        size_t end = slash == std::string::npos ? aPath.size() : slash;

        if( end > start )
            out += "/" + normalizeKiid( aPath.substr( start, end - start ) );

        if( slash == std::string::npos )
            break;

        start = slash + 1;
    }

    return out;
}


bool isStackedSpecial( char c )
{
    return c == '[' || c == ']' || c == ',' || c == '-' || c == '\\';
}


bool escapeAt( const std::string& aText, size_t aIndex )
{
    return aText[aIndex] == '\\' && aIndex + 1 < aText.size() && isStackedSpecial( aText[aIndex + 1] );
}


std::string unescapeStacked( const std::string& aItem )
{
    std::string out;

    for( size_t i = 0; i < aItem.size(); ++i )
    {
        if( escapeAt( aItem, i ) )
            out += aItem[++i];
        else
            out += aItem[i];
    }

    return out;
}


std::string trim( const std::string& aText )
{
    size_t b = aText.find_first_not_of( " \t\r\n" );

    if( b == std::string::npos )
        return std::string();

    return aText.substr( b, aText.find_last_not_of( " \t\r\n" ) - b + 1 );
}


/// Prefix and trailing number of a pin number ("A12" -> "A", 12); number -1 if there is none.
std::pair<std::string, long> splitAlphaNumeric( const std::string& aPin )
{
    size_t start = aPin.size();

    for( int i = (int) aPin.size() - 1; i >= 0; --i )
    {
        if( !std::isdigit( (unsigned char) aPin[(size_t) i] ) )
        {
            start = (size_t) i + 1;
            break;
        }

        if( i == 0 )
            start = 0;
    }

    if( start >= aPin.size() )
        return { std::string(), -1 };

    return { aPin.substr( 0, start ), std::strtol( aPin.c_str() + start, nullptr, 10 ) };
}


/// Pad numbers a symbol pin number stands for: "[1-3,5]" is 1, 2, 3 and 5 (KiCad's stacked
/// pin notation); anything that is not valid notation is one pin.
std::vector<std::string> expandStackedPins( const std::string& aNumber )
{
    const bool open = aNumber.find( '[' ) != std::string::npos;
    const bool close = aNumber.find( ']' ) != std::string::npos;

    if( ( !open && !close ) || aNumber.size() < 2 || aNumber.front() != '[' || aNumber.back() != ']' )
        return { aNumber };

    const std::string        inner = aNumber.substr( 1, aNumber.size() - 2 );
    std::vector<std::string> parts, expanded;
    std::string              current;

    for( size_t i = 0; i < inner.size(); ++i )
    {
        if( escapeAt( inner, i ) )
        {
            current += inner[i];
            current += inner[i + 1];
            ++i;
        }
        else if( inner[i] == ',' )
        {
            parts.push_back( current );
            current.clear();
        }
        else
        {
            current += inner[i];
        }
    }

    parts.push_back( current );

    for( const std::string& raw : parts )
    {
        std::string part = trim( raw );

        if( part.empty() )
            continue;

        size_t dash = std::string::npos;

        for( size_t i = 0; i < part.size(); ++i )
        {
            if( escapeAt( part, i ) )
                ++i;
            else if( part[i] == '-' )
            {
                dash = i;
                break;
            }
        }

        if( dash == std::string::npos )
        {
            expanded.push_back( unescapeStacked( part ) );
            continue;
        }

        auto [sp, sv] = splitAlphaNumeric( trim( unescapeStacked( part.substr( 0, dash ) ) ) );
        auto [ep, ev] = splitAlphaNumeric( trim( unescapeStacked( part.substr( dash + 1 ) ) ) );

        if( sp != ep || sv == -1 || ev == -1 || sv > ev || ev - sv > 100000 )
            return { aNumber };

        for( long n = sv; n <= ev; ++n )
            expanded.push_back( sp + std::to_string( n ) );
    }

    if( expanded.empty() )
        return { aNumber };

    return expanded;
}


bool isAutoNetName( const std::string& aName )
{
    return aName.compare( 0, 13, "unconnected-(" ) == 0 || aName.compare( 0, 5, "Net-(" ) == 0;
}


bool needsQuotes( const std::string& aText )
{
    if( aText.empty() )
        return true;

    for( char c : aText )
    {
        if( c == ' ' || c == '(' || c == ')' || c == '"' || c == '\\' || c == '\t' || c == '\n' || c == '\r' )
            return true;
    }

    return false;
}


bool fpidsEquivalent( const std::string& aBoardId, const std::string& aSchId )
{
    // a symbol footprint without library name only has to agree in the footprint name
    if( aSchId.find( ':' ) == std::string::npos )
    {
        size_t colon = aBoardId.find( ':' );
        return ( colon == std::string::npos ? aBoardId : aBoardId.substr( colon + 1 ) ) == aSchId;
    }

    return aBoardId == aSchId;
}


// -------------------------------------------------------------------- the schematic's side

struct PinNet
{
    std::string pad;
    std::string net;
    bool        noConnect = false; ///< KiCad's "no_connect" pin type (pin type or a no-connect flag)
    std::string function;          ///< the netlist's "pinfunction" ("name_number"), empty = none
    std::string type;              ///< the netlist's "pintype", e.g. "passive" or "input+no_connect"
};


/// KiCad's canonical electrical type names (ElectricalPinType).
const char* pinTypeName( PinType aType )
{
    switch( aType )
    {
    case PinType::INPUT: return "input";
    case PinType::OUTPUT: return "output";
    case PinType::BIDI: return "bidirectional";
    case PinType::TRISTATE: return "tri_state";
    case PinType::PASSIVE: return "passive";
    case PinType::UNSPECIFIED: return "unspecified";
    case PinType::POWER_IN: return "power_in";
    case PinType::POWER_OUT: return "power_out";
    case PinType::OPEN_COLLECTOR: return "open_collector";
    case PinType::OPEN_EMITTER: return "open_emitter";
    case PinType::NO_CONNECT: return "no_connect";
    case PinType::FREE: return "free";
    }

    return "unspecified";
}


struct Component
{
    std::string              ref, value, footprint;
    /// the netlist's fields without reference, value and footprint: user fields, then
    /// "Datasheet" and "Description"
    std::vector<std::pair<std::string, std::string>> fields;
    bool                     dnp = false, excludeFromBom = false, excludeFromPosFiles = false;
    std::string              path;  ///< "/sheet uuids/symbol uuid" of the primary unit as the file spells it
    std::string               sheetName, sheetFile; ///< "/" or "/A/B/", and the sheet's file name
    std::vector<std::string>  keys;  ///< normalised paths of all its units
    std::vector<SchSymbolRef> units; ///< (sheet, symbol) of all its units, on any sheet
    std::vector<PinNet>       pins;  ///< sorted by net name, like the netlist
    std::unordered_map<std::string, std::vector<size_t>> byPad;

    /// KiCad's COMPONENT::GetNet: the first net of the pad, but a net the user named wins over
    /// one KiCad named after a pin.
    const PinNet* NetOf( const std::string& aPad ) const
    {
        auto it = byPad.find( aPad );

        if( it == byPad.end() )
            return nullptr;

        const PinNet* fallback = nullptr;

        for( size_t i : it->second )
        {
            const PinNet& p = pins[i];

            if( !fallback )
                fallback = &p;

            if( !p.net.empty() && !isAutoNetName( p.net ) )
                return &p;
        }

        return fallback;
    }
};


struct Placed
{
    int         node = 0;
    size_t      symbol = 0;
    std::string ref;
    std::string uuidKey;
    const LibSymbol* lib = nullptr;
};


struct Collected
{
    std::vector<Component> comps;
    std::set<std::string>  netNames; ///< nets with pins of components that go to the board
    int                    symbols = 0;
};


/// Collect board-going components from a schematic; skips pin/net extraction when aWithPins is false.
Collected collectComponents( const Schematic& aSch, bool aWithPins = true )
{
    Collected out;

    std::vector<std::vector<int>> pinBase( aSch.sheets.size() );
    std::vector<Placed>           placed;                      // all symbols that reach the board
    std::vector<std::vector<size_t>> placedOfNode( aSch.sheets.size() );

    for( size_t si = 0; si < aSch.sheets.size(); ++si )
    {
        const SheetNode& node = aSch.sheets[si];

        if( node.screen < 0 || node.screen >= (int) aSch.screens.size() )
            continue;

        const SchScreen& sc = aSch.screens[(size_t) node.screen];

        if( aWithPins )
            pinBase[si] = SchematicPinBase( aSch, sc );

        for( size_t s = 0; s < sc.symbols.size(); ++s )
        {
            const SchSymbol& sym = sc.symbols[s];
            const LibSymbol* lib = aSch.Lib( sc, sym );
            std::string      ref = aSch.Reference( node, sym );

            // KiCad leaves out symbols without library symbol, power and virtual symbols
            // ("#..." references) and those that are not on the board
            if( !lib || lib->power || ref.empty() || ref[0] == '#' || !aSch.IsOnBoard( node, sym ) )
                continue;

            placed.push_back( { (int) si, s, ref, normalizeKiid( sym.uuid ), lib } );
            placedOfNode[si].push_back( placed.size() - 1 );
        }
    }

    // a sheet's symbols with one reference are the units of one component: the lowest UUID
    // is the primary one. A multi-unit part is one component for the whole hierarchy.
    std::set<std::string>               multiSeen;
    std::map<std::string, size_t>       firstOfRef; // reference -> component index

    for( size_t si = 0; si < aSch.sheets.size(); ++si )
    {
        const SheetNode& node = aSch.sheets[si];

        if( placedOfNode[si].empty() )
            continue;

        const SchScreen&                          sc = aSch.screens[(size_t) node.screen];
        std::map<std::string, std::vector<size_t>> groups; // lower case reference -> placed index

        for( size_t pi : placedOfNode[si] )
            groups[lowerAscii( placed[pi].ref )].push_back( pi );

        std::vector<std::pair<std::string, size_t>> order; // sort key, primary

        for( auto& [key, members] : groups )
        {
            size_t primary = members.front();

            for( size_t m : members )
            {
                if( placed[m].uuidKey < placed[primary].uuidKey )
                    primary = m;
            }

            order.emplace_back( placed[primary].ref, primary );
        }

        std::stable_sort( order.begin(), order.end(),
                          []( const auto& a, const auto& b ) { return naturalCompare( a.first, b.first ) < 0; } );

        for( const auto& [refText, primary] : order )
        {
            const Placed&    p = placed[primary];
            const SchSymbol& sym = sc.symbols[p.symbol];

            if( p.lib->unitCount > 1 && !multiSeen.insert( p.ref ).second )
            {
                auto existing = firstOfRef.find( p.ref );

                if( existing != firstOfRef.end() )
                {
                    for( size_t m : groups[lowerAscii( p.ref )] )
                        out.comps[existing->second].units.push_back( { (int) si, (int) placed[m].symbol } );
                }

                continue;
            }

            Component c;
            c.ref = p.ref;
            c.path = ( node.path == "/" ? std::string() : node.path ) + "/" + sym.uuid;
            c.sheetName = "/";

            for( int n = (int) si; n >= 0 && aSch.sheets[(size_t) n].parent >= 0; n = aSch.sheets[(size_t) n].parent )
                c.sheetName = "/" + aSch.sheets[(size_t) n].name + c.sheetName;

            size_t slash = sc.fileName.find_last_of( "/\\" );
            c.sheetFile = slash == std::string::npos ? sc.fileName : sc.fileName.substr( slash + 1 );

            for( const SchField& f : sym.fields )
            {
                if( f.name == "Value" )
                    c.value = aSch.FieldValue( node, sym, f );
                else if( f.name == "Footprint" )
                    c.footprint = aSch.FieldValue( node, sym, f );
            }

            for( size_t m : groups[lowerAscii( p.ref )] )
            {
                const SchSymbol& unit = sc.symbols[placed[m].symbol];
                c.keys.push_back( normalizePath( ( node.path == "/" ? std::string() : node.path ) + "/" + unit.uuid ) );
                c.units.push_back( { (int) si, (int) placed[m].symbol } );
            }

            // fields as the netlist exporter gives them (addSymbolFields): user fields, then
            // datasheet and description, each from the lowest unit that has a value
            std::vector<const SchSymbol*> units;

            for( size_t m : groups[lowerAscii( p.ref )] )
                units.push_back( &sc.symbols[placed[m].symbol] );

            std::stable_sort( units.begin(), units.end(),
                              []( const SchSymbol* a, const SchSymbol* b ) { return a->unit < b->unit; } );

            std::string datasheet, description;

            for( const SchSymbol* u : units )
            {
                for( const SchField& f : u->fields )
                {
                    std::string v = aSch.FieldValue( node, *u, f );

                    // the updater leaves reference, value, footprint and component classes alone
                    if( f.name == "Reference" || f.name == "Value" || f.name == "Footprint"
                        || f.name == "Component Class" )
                        continue;

                    if( f.name == "Datasheet" )
                    {
                        if( v == "~" ) // KiCad 10 reads "~" as no datasheet
                            v.clear();

                        if( datasheet.empty() )
                            datasheet = v;
                    }
                    else if( f.name == "Description" )
                    {
                        if( description.empty() )
                            description = v;
                    }
                    else if( std::none_of( c.fields.begin(), c.fields.end(),
                                           [&]( const auto& kv ) { return kv.first == f.name; } ) )
                    {
                        c.fields.emplace_back( f.name, v );
                    }
                }
            }

            c.fields.emplace_back( "Datasheet", datasheet );
            c.fields.emplace_back( "Description", description );
            c.dnp = aSch.IsDnp( node, sym );
            c.excludeFromBom = !aSch.IsInBom( node, sym );
            c.excludeFromPosFiles = !sym.inPosFiles;

            firstOfRef.emplace( c.ref, out.comps.size() );
            out.comps.push_back( std::move( c ) );
        }
    }

    out.symbols = (int) out.comps.size();

    if( !aWithPins )
        return out;

    // pins, from every placed unit; they belong to the first component with their reference
    struct Raw
    {
        size_t      comp;
        std::string pad, net;
        int         netIndex;
        bool        pinNc;
        size_t      placed;  ///< index of the symbol the pin belongs to
        std::string number;  ///< the pin's number as the symbol writes it (before stacked pin expansion)
        std::string name;
        int64_t     x, y;    ///< connection point on the sheet, in 1/1000 mm
        std::string function; ///< the netlist's pinfunction
        PinType     type;
    };

    std::vector<Raw> raws;

    for( size_t pl = 0; pl < placed.size(); ++pl )
    {
        const Placed& p = placed[pl];
        auto          comp = firstOfRef.find( p.ref );

        if( comp == firstOfRef.end() || p.node >= (int) aSch.sheetNets.size() )
            continue;

        const SheetNode& node = aSch.sheets[(size_t) p.node];
        const SheetNets& sn = aSch.sheetNets[(size_t) p.node];
        const SchSymbol& sym = aSch.screens[(size_t) node.screen].symbols[p.symbol];
        const int        base = pinBase[(size_t) p.node][p.symbol];

        for( size_t pi = 0; pi < p.lib->pins.size(); ++pi )
        {
            const size_t flat = (size_t) base + pi;

            if( flat >= sn.pin.size() || sn.pin[flat] < 0 || sn.pin[flat] >= (int) aSch.nets.size() )
                continue;

            const SchNet& net = aSch.nets[(size_t) sn.pin[flat]];

            if( net.bus || net.name.empty() )
                continue;

            const LibPin& pin = p.lib->pins[pi];
            Pt            tip, root;
            SchematicPinPoints( sym, pin, tip, root );

            // pinfunction: the shown name ("~" is none, an alternate replaces it) and the
            // number, written when there is a name or the pin is stacked
            std::string shownName = pin.name == "~" ? std::string() : pin.name;
            auto        alt = sym.pinAlternates.find( pin.number );

            if( alt != sym.pinAlternates.end() && !alt->second.empty() )
                shownName = alt->second;

            const std::vector<std::string> nums = expandStackedPins( pin.number );

            for( const std::string& pad : nums )
            {
                std::string function;

                if( !shownName.empty() )
                    function = shownName + "_" + pad;
                else if( nums.size() > 1 )
                    function = pad;

                raws.push_back( { comp->second, pad, net.name, sn.pin[flat], pin.type == PinType::NO_CONNECT, pl,
                                  pin.number, pin.name, (int64_t) std::llround( tip.x * 1000.0 ),
                                  (int64_t) std::llround( tip.y * 1000.0 ), function, pin.type } );
            }
        }
    }

    // The netlist marks a pin "no_connect" when its type says so, or when its net carries a
    // no-connect flag and the net is one pin, or all its pins are stacked (one symbol, one
    // place, one name). Such pads get a net name of their own on the board.
    std::map<int, std::vector<size_t>> rawsOfNet;

    for( size_t i = 0; i < raws.size(); ++i )
    {
        if( aSch.nets[(size_t) raws[i].netIndex].noConnect )
            rawsOfNet[raws[i].netIndex].push_back( i );
    }

    std::set<int> flaggedNets;

    for( const auto& [netIndex, members] : rawsOfNet )
    {
        std::set<std::pair<std::string, std::string>> nodes; // reference, pin number
        bool                                          stacked = true;

        for( size_t m : members )
        {
            const Raw& r = raws[m];
            nodes.emplace( placed[r.placed].ref, r.number );
            stacked &= r.placed == raws[members.front()].placed && r.x == raws[members.front()].x
                       && r.y == raws[members.front()].y && r.name == raws[members.front()].name;
        }

        if( nodes.size() == 1 || stacked )
            flaggedNets.insert( netIndex );
    }

    for( const Raw& r : raws )
    {
        PinNet pn;
        pn.pad = r.pad;
        pn.net = r.net;
        pn.noConnect = r.pinNc || flaggedNets.count( r.netIndex ) > 0;
        pn.function = r.function;
        pn.type = pinTypeName( r.type );

        if( flaggedNets.count( r.netIndex ) )
            pn.type += "+no_connect";

        out.comps[r.comp].pins.push_back( pn );
        out.netNames.insert( r.net );
    }

    for( Component& c : out.comps )
    {
        std::stable_sort( c.pins.begin(), c.pins.end(),
                          []( const PinNet& a, const PinNet& b ) { return naturalCompare( a.net, b.net ) < 0; } );

        for( size_t i = 0; i < c.pins.size(); ++i )
            c.byPad[c.pins[i].pad].push_back( i );
    }

    return out;
}


// ----------------------------------------------------------------------------- the board's side

/// KiCad's PAD::IsOnCopperLayer: nets only go to pads with copper.
bool padOnCopper( const Board& aBoard, const Pad& aPad )
{
    if( aPad.attr == PadAttr::NPTH )
    {
        bool ring = true;

        auto check = [&]( const PadGeom& g )
        {
            if( g.shape == PadShape::CIRCLE && g.offset.x == 0 && g.offset.y == 0 && g.size.x <= aPad.drill.x )
                ring = false;
            else if( g.shape == PadShape::OVAL && g.offset.x == 0 && g.offset.y == 0 && g.size.x <= aPad.drill.x
                     && g.size.y <= aPad.drill.y )
                ring = false;
        };

        check( aPad.geom );

        for( const auto& lg : aPad.layerGeom )
            check( lg.second );

        if( !ring )
            return false;
    }

    for( int l : aPad.layers )
    {
        if( l >= 0 && l < (int) aBoard.layers.size() && aBoard.layers[(size_t) l].kind == LayerKind::COPPER )
            return true;
    }

    return false;
}


std::string netNameOf( const Board& aBoard, int aNet )
{
    return aNet > 0 && aNet < (int) aBoard.nets.size() ? aBoard.nets[(size_t) aNet] : std::string();
}


bool isBoardOnly( const Footprint& aFp )
{
    return std::find( aFp.attrs.begin(), aFp.attrs.end(), "board_only" ) != aFp.attrs.end();
}


std::string shown( const std::string& aNetName )
{
    return DisplayNetName( aNetName );
}


/// What a footprint is called in the plan: its reference, or its library name if it has none.
std::string footprintLabel( const Footprint& aFp )
{
    if( !aFp.reference.empty() )
        return aFp.reference;

    size_t colon = aFp.libId.find( ':' );
    return colon == std::string::npos ? aFp.libId : aFp.libId.substr( colon + 1 );
}


struct PadDecision
{
    int         pad;
    std::string current, target;
    bool        noPin;
};


struct FootprintDecision
{
    size_t comp;
    int    footprint;
    bool   byReference = false;
    bool   setReference = false, setValue = false, setPath = false, differs = false;
    std::vector<PadDecision> pads; ///< pads whose net changes, and pads without a pin
    bool   setFields = false;
    bool   bomDiffers = false, dnpDiffers = false, posDiffers = false;
    std::vector<PcbUpdate::PinChange> pins; ///< pads whose pin function or pin type changes
};


/// Board file versions: KiCad 6 has pin types and the BOM / position file attributes, KiCad 8
/// keeps footprint fields as properties and has the "dnp" attribute.
constexpr int kKicad6Version = 20211014;
constexpr int kKicad8Version = 20240108;


bool hasAttr( const Footprint& aFp, const char* aName )
{
    return std::find( aFp.attrs.begin(), aFp.attrs.end(), aName ) != aFp.attrs.end();
}


/// Match collected schematic components and board footprints: by symbol path, then by reference.
/// Board-only footprints are left out (Update PCB) unless aBoardOnly (cross-probing, which KiCad
/// does by reference whatever the footprint's attributes).
SchPcbMatch matchComponents( const std::vector<Component>& aComps, const Schematic& aSch, const Board& aBoard,
                             bool aBoardOnly = false )
{
    SchPcbMatch out;
    out.footprintOfComponent.assign( aComps.size(), -1 );
    out.matchedByReference.assign( aComps.size(), 0 );
    out.footprintUsed.assign( aBoard.footprints.size(), 0 );

    std::unordered_map<std::string, std::vector<int>> fpByPath, fpByRef;
    std::unordered_set<std::string>                   allKeys;

    for( const Component& c : aComps )
        allKeys.insert( c.keys.begin(), c.keys.end() );

    for( size_t i = 0; i < aBoard.footprints.size(); ++i )
    {
        const Footprint& fp = aBoard.footprints[i];

        if( !aBoardOnly && isBoardOnly( fp ) )
        {
            out.footprintUsed[i] = 1; // "not in schematic": never matched, never reported
            continue;
        }

        if( !fp.path.empty() )
            fpByPath[normalizePath( fp.path )].push_back( (int) i );

        fpByRef[lowerAscii( fp.reference )].push_back( (int) i );
    }

    auto prefer = [&]( const std::vector<int>& aCandidates, const Component& aComp ) -> int
    {
        int first = -1;

        for( int f : aCandidates )
        {
            if( out.footprintUsed[(size_t) f] )
                continue;

            if( first < 0 )
                first = f;

            if( aComp.footprint.empty() || fpidsEquivalent( aBoard.footprints[(size_t) f].libId, aComp.footprint ) )
                return f;
        }

        return first;
    };

    for( size_t c = 0; c < aComps.size(); ++c )
    {
        for( const std::string& key : aComps[c].keys )
        {
            auto it = fpByPath.find( key );

            if( it == fpByPath.end() )
                continue;

            int f = prefer( it->second, aComps[c] );

            if( f >= 0 )
            {
                out.footprintOfComponent[c] = f;
                out.footprintUsed[(size_t) f] = 1;
                break;
            }
        }
    }

    for( size_t c = 0; c < aComps.size(); ++c )
    {
        if( out.footprintOfComponent[c] >= 0 )
            continue;

        auto it = fpByRef.find( lowerAscii( aComps[c].ref ) );

        if( it == fpByRef.end() )
            continue;

        // footprints that belong to another symbol by their path are not taken over
        std::vector<int> free;

        for( int f : it->second )
        {
            const std::string& path = aBoard.footprints[(size_t) f].path;

            if( path.empty() || !allKeys.count( normalizePath( path ) ) )
                free.push_back( f );
        }

        int f = prefer( free, aComps[c] );

        if( f >= 0 )
        {
            out.footprintOfComponent[c] = f;
            out.footprintUsed[(size_t) f] = 1;
            out.matchedByReference[c] = 1;
        }
    }

    out.symbolsOfFootprint.resize( aBoard.footprints.size() );
    out.footprintOfSymbol.resize( aSch.sheets.size() );

    for( size_t si = 0; si < aSch.sheets.size(); ++si )
    {
        const SheetNode& node = aSch.sheets[si];

        if( node.screen >= 0 && node.screen < (int) aSch.screens.size() )
            out.footprintOfSymbol[si].assign( aSch.screens[(size_t) node.screen].symbols.size(), -1 );
    }

    for( size_t c = 0; c < aComps.size(); ++c )
    {
        int fp = out.footprintOfComponent[c];

        if( fp < 0 )
            continue;

        for( const SchSymbolRef& u : aComps[c].units )
        {
            out.symbolsOfFootprint[(size_t) fp].push_back( u );

            if( u.sheet >= 0 && u.sheet < (int) out.footprintOfSymbol.size()
                && u.symbol >= 0 && u.symbol < (int) out.footprintOfSymbol[(size_t) u.sheet].size() )
            {
                out.footprintOfSymbol[(size_t) u.sheet][(size_t) u.symbol] = fp;
            }
        }
    }

    return out;
}

} // anonymous namespace


// ---------------------------------------------------------------------------------------- plan

/// Match schematic symbols and board footprints by symbol path, then by reference designator.
SchPcbMatch MatchSchematicToBoard( const Schematic& aSch, const Board& aBoard )
{
    const Collected col = collectComponents( aSch, false );
    return matchComponents( col.comps, aSch, aBoard, true );
}


void PlanPcbUpdate( const Schematic& aSch, const Board& aBoard, PcbUpdate& aPlan )
{
    aPlan = PcbUpdate();

    const Collected              col = collectComponents( aSch );
    const std::vector<Component>& comps = col.comps;
    UpdateCounts&                 cnt = aPlan.counts;

    cnt.symbols = col.symbols;
    cnt.footprints = (int) aBoard.footprints.size();

    auto add = [&]( UpdateKind aKind, UpdateSeverity aSeverity, int aFootprint, std::string aText )
    {
        aPlan.lines.push_back( { aKind, aSeverity, aFootprint, std::move( aText ) } );

        if( aSeverity == UpdateSeverity::WARNING )
            ++cnt.warnings;
    };

    for( const std::string& missing : aSch.missingFiles )
    {
        aPlan.incomplete = true;
        add( UpdateKind::INCOMPLETE, UpdateSeverity::WARNING, -1,
             TrF( "The schematic is incomplete: sub-sheet file {0} is missing.", { missing } ) );
    }

    // ---- pads of each footprint
    std::vector<std::vector<int>> padsOf( aBoard.footprints.size() );

    for( size_t i = 0; i < aBoard.pads.size(); ++i )
    {
        int fp = aBoard.pads[i].footprint;

        if( fp >= 0 && fp < (int) padsOf.size() )
            padsOf[(size_t) fp].push_back( (int) i );
    }

    // ---- match symbols and footprints: by symbol path, then by reference designator
    const SchPcbMatch        match = matchComponents( comps, aSch, aBoard );
    const std::vector<int>&  fpOfComp = match.footprintOfComponent;
    const std::vector<char>& byRef = match.matchedByReference;
    const std::vector<char>& fpUsed = match.footprintUsed;

    // ---- decisions per footprint
    std::vector<FootprintDecision> decisions;
    std::vector<std::string>       finalNet( aBoard.pads.size() );

    for( size_t i = 0; i < aBoard.pads.size(); ++i )
        finalNet[i] = netNameOf( aBoard, aBoard.pads[i].net );

    for( size_t c = 0; c < comps.size(); ++c )
    {
        if( fpOfComp[c] < 0 )
            continue;

        const Component& comp = comps[c];
        const Footprint& fp = aBoard.footprints[(size_t) fpOfComp[c]];
        FootprintDecision d;
        d.comp = c;
        d.footprint = fpOfComp[c];
        d.byReference = byRef[c] != 0;
        d.setReference = fp.reference != comp.ref;
        d.setValue = fp.value != comp.value;
        d.setPath = std::find( comp.keys.begin(), comp.keys.end(), normalizePath( fp.path ) ) == comp.keys.end();
        d.differs = !comp.footprint.empty() && !fpidsEquivalent( fp.libId, comp.footprint );

        std::set<std::string> padNetnames;

        // KiCad goes through the pads in the order of their UUIDs: it decides which of several
        // no-connect pads gets the plain net name and which the numbered ones
        std::vector<int> ordered = padsOf[(size_t) fpOfComp[c]];
        std::stable_sort( ordered.begin(), ordered.end(),
                          [&]( int a, int b )
                          {
                              return normalizeKiid( aBoard.pads[(size_t) a].uuid )
                                     < normalizeKiid( aBoard.pads[(size_t) b].uuid );
                          } );

        for( int pi : ordered )
        {
            const Pad&    pad = aBoard.pads[(size_t) pi];
            const PinNet* pin = comp.NetOf( pad.number );
            const bool    onCopper = padOnCopper( aBoard, pad );
            const std::string current = netNameOf( aBoard, pad.net );
            std::string       target;
            bool              noPin = false;

            if( !pin || !onCopper )
            {
                noPin = !pin && onCopper && !pad.number.empty() && current.empty();
            }
            else
            {
                target = pin->net;

                // a pad that must stay unconnected gets a net of its own
                if( pin->noConnect )
                {
                    for( int jj = 1; !padNetnames.insert( target ).second
                                     || ( target != pin->net && col.netNames.count( target ) );
                         ++jj )
                        target = pin->net + "_" + std::to_string( jj );
                }
            }

            finalNet[(size_t) pi] = target;

            if( target != current || noPin )
                d.pads.push_back( { pi, current, target, noPin } );

            // a pad without a net has no pin function; the pin type stays
            if( aBoard.version >= kKicad6Version )
            {
                std::string function = pin && onCopper ? pin->function : std::string();
                std::string type = pin ? pin->type : std::string();

                if( function != pad.pinFunction || type != pad.pinType )
                    d.pins.push_back( { pi, function, type } );
            }
        }

        std::sort( d.pins.begin(), d.pins.end(),
                   []( const PcbUpdate::PinChange& a, const PcbUpdate::PinChange& b ) { return a.pad < b.pad; } );

        // fields: every symbol field must be on the footprint with the same text; footprint
        // fields the symbol does not have are kept (KiCad's default)
        if( aBoard.version >= kKicad8Version )
        {
            for( const auto& [name, value] : comp.fields )
            {
                auto it = fp.fields.find( name );

                if( it == fp.fields.end() || it->second != value )
                {
                    d.setFields = true;
                    break;
                }
            }
        }

        if( aBoard.version >= kKicad6Version )
        {
            d.bomDiffers = comp.excludeFromBom != hasAttr( fp, "exclude_from_bom" );
            d.posDiffers = comp.excludeFromPosFiles != hasAttr( fp, "exclude_from_pos_files" );
        }

        if( aBoard.version >= kKicad8Version )
            d.dnpDiffers = comp.dnp != hasAttr( fp, "dnp" );

        std::sort( d.pads.begin(), d.pads.end(), []( const PadDecision& a, const PadDecision& b ) { return a.pad < b.pad; } );
        decisions.push_back( std::move( d ) );
    }

    // ---- nets
    std::unordered_set<std::string> boardNets;
    std::map<std::string, std::vector<int>> padsOnNet; // before

    for( size_t n = 1; n < aBoard.nets.size(); ++n )
    {
        if( !aBoard.nets[n].empty() )
            boardNets.insert( aBoard.nets[n] );
    }

    for( size_t i = 0; i < aBoard.pads.size(); ++i )
    {
        std::string name = netNameOf( aBoard, aBoard.pads[i].net );

        if( !name.empty() )
            padsOnNet[name].push_back( (int) i );
    }

    std::unordered_set<std::string> usedAfter;

    for( const std::string& n : finalNet )
    {
        if( !n.empty() )
            usedAfter.insert( n );
    }

    // renamed in place: every pad of the old net goes to one new net that does not exist yet
    std::map<std::string, std::pair<std::string, size_t>> bestFor; // new name -> old name, pads
    std::unordered_map<std::string, std::string>          renamed; // old -> new

    for( size_t n = 1; n < aBoard.nets.size(); ++n )
    {
        const std::string& old = aBoard.nets[n];
        auto               on = padsOnNet.find( old );

        if( old.empty() || on == padsOnNet.end() || col.netNames.count( old ) || usedAfter.count( old ) )
            continue;

        const std::string& target = finalNet[(size_t) on->second.front()];

        if( target.empty() || boardNets.count( target ) )
            continue;

        bool same = true;

        for( int pi : on->second )
            same &= finalNet[(size_t) pi] == target;

        if( !same )
            continue;

        auto best = bestFor.find( target );

        if( best == bestFor.end() || on->second.size() > best->second.second )
            bestFor[target] = { old, on->second.size() };
    }

    for( const auto& [target, old] : bestFor )
        renamed[old.first] = target;

    // ---- tracks, arcs, vias and zones. KiCad's updateCopperZoneNets gives vias and zones on a
    // net the schematic no longer has the new net of their pads; when the update is committed,
    // net propagation (CN_CONNECTIVITY_ALGO::PropagateNets) moves the tracks and vias of each
    // copper island to the net of its pads if they all agree. A renamed net takes its items along.
    auto afterRename = [&]( int aNet )
    {
        std::string n = netNameOf( aBoard, aNet );
        auto        r = renamed.find( n );
        return r == renamed.end() ? n : r->second;
    };

    std::vector<std::string> trackNet( aBoard.tracks.size() ), arcNet( aBoard.arcs.size() ),
            viaNet( aBoard.vias.size() ), zoneNet( aBoard.zones.size() );

    for( size_t i = 0; i < aBoard.tracks.size(); ++i )
        trackNet[i] = afterRename( aBoard.tracks[i].net );

    for( size_t i = 0; i < aBoard.arcs.size(); ++i )
        arcNet[i] = afterRename( aBoard.arcs[i].net );

    for( size_t i = 0; i < aBoard.vias.size(); ++i )
        viaNet[i] = afterRename( aBoard.vias[i].net );

    for( size_t i = 0; i < aBoard.zones.size(); ++i )
        zoneNet[i] = afterRename( aBoard.zones[i].net );

    const std::vector<std::string> trackNet0 = trackNet, arcNet0 = arcNet, viaNet0 = viaNet, zoneNet0 = zoneNet;

    // the net a pad left for another one, the last pad wins (KiCad's m_oldToNewNets)
    std::unordered_map<std::string, std::string> oldToNew;

    for( const FootprintDecision& d : decisions )
    {
        std::vector<const PadDecision*> order;

        for( const PadDecision& p : d.pads )
        {
            if( !p.noPin )
                order.push_back( &p );
        }

        std::stable_sort( order.begin(), order.end(),
                          [&]( const PadDecision* a, const PadDecision* b )
                          {
                              return normalizeKiid( aBoard.pads[(size_t) a->pad].uuid )
                                     < normalizeKiid( aBoard.pads[(size_t) b->pad].uuid );
                          } );

        for( const PadDecision* p : order )
        {
            if( !p->current.empty() && !p->target.empty() )
                oldToNew[p->current] = p->target;
        }
    }

    for( std::string& n : viaNet )
    {
        auto o = oldToNew.find( n );

        if( !n.empty() && !col.netNames.count( n ) && o != oldToNew.end() )
            n = o->second;
    }

    // zones: KiCad also takes a zone net that starts with a schematic net name as in the schematic
    auto inSchematic = [&]( const std::string& aName )
    {
        if( col.netNames.count( aName ) )
            return true;

        for( const std::string& s : col.netNames )
        {
            if( !s.empty() && aName.compare( 0, s.size(), s ) == 0 )
                return true;
        }

        return false;
    };

    std::vector<std::vector<int>> zonePads;
    bool                          haveZonePads = false;

    auto padsOfZone = [&]( size_t aZone ) -> const std::vector<int>&
    {
        if( !haveZonePads )
        {
            ComputeZonePads( aBoard, zonePads );
            haveZonePads = true;
        }

        return zonePads[aZone];
    };

    auto onCopper = [&]( const Zone& z )
    {
        for( int l : z.layers )
        {
            if( l >= 0 && l < (int) aBoard.layers.size() && aBoard.layers[(size_t) l].kind == LayerKind::COPPER )
                return true;
        }

        return false;
    };

    for( size_t i = 0; i < aBoard.zones.size(); ++i )
    {
        const Zone&        z = aBoard.zones[i];
        const std::string& n = zoneNet[i];

        if( z.keepout || z.footprint >= 0 || n.empty() || !onCopper( z ) || inSchematic( n ) )
            continue;

        // the new net of the first pad it touched that changes, else where the net's pads went
        std::string target;

        for( int pi : padsOfZone( i ) )
        {
            if( finalNet[(size_t) pi] != n )
            {
                target = finalNet[(size_t) pi];
                break;
            }
        }

        auto o = oldToNew.find( n );

        if( target.empty() && o != oldToNew.end() )
            target = o->second;

        if( !target.empty() )
            zoneNet[i] = target;
    }

    // islands with a pad whose net changes (a rename aside), and the one net of their pads
    CopperIslands isl;
    ComputeCopperIslands( aBoard, isl );
    std::vector<char>        touched( (size_t) isl.count, 0 ), conflict( (size_t) isl.count, 0 );
    std::vector<std::string> islandNet( (size_t) isl.count );

    for( const FootprintDecision& d : decisions )
    {
        for( const PadDecision& p : d.pads )
        {
            auto rn = renamed.find( p.current );

            if( p.noPin || ( rn != renamed.end() && rn->second == p.target ) )
                continue;

            if( isl.pads[(size_t) p.pad] >= 0 )
                touched[(size_t) isl.pads[(size_t) p.pad]] = 1;
        }
    }

    for( size_t i = 0; i < aBoard.pads.size(); ++i )
    {
        int is = isl.pads[i];

        if( is < 0 || !touched[(size_t) is] || finalNet[i].empty() )
            continue;

        std::string& n = islandNet[(size_t) is];

        if( n.empty() )
            n = finalNet[i];
        else if( n != finalNet[i] )
            conflict[(size_t) is] = 1;
    }

    auto follows = [&]( int aIsland )
    {
        return aIsland >= 0 && touched[(size_t) aIsland] && !conflict[(size_t) aIsland]
               && !islandNet[(size_t) aIsland].empty();
    };

    for( size_t i = 0; i < trackNet.size(); ++i )
    {
        if( follows( isl.tracks[i] ) )
            trackNet[i] = islandNet[(size_t) isl.tracks[i]];
    }

    for( size_t i = 0; i < arcNet.size(); ++i )
    {
        if( follows( isl.arcs[i] ) )
            arcNet[i] = islandNet[(size_t) isl.arcs[i]];
    }

    for( size_t i = 0; i < viaNet.size(); ++i )
    {
        if( follows( isl.vias[i] ) )
            viaNet[i] = islandNet[(size_t) isl.vias[i]];
    }

    // items per net afterwards, and those that stay on their net although they touch pads that
    // left it (conflicting islands: KiCad leaves them alone too, DRC reports the short)
    struct ItemCount
    {
        int tracks = 0, vias = 0, zones = 0;
        int total() const { return tracks + vias + zones; }
    };

    std::unordered_map<std::string, ItemCount> itemsAfter, itemsStay;

    for( size_t i = 0; i < trackNet.size(); ++i )
    {
        ++itemsAfter[trackNet[i]].tracks;

        if( isl.tracks[i] >= 0 && touched[(size_t) isl.tracks[i]] && conflict[(size_t) isl.tracks[i]] )
            ++itemsStay[trackNet[i]].tracks;
    }

    for( size_t i = 0; i < arcNet.size(); ++i )
    {
        ++itemsAfter[arcNet[i]].tracks;

        if( isl.arcs[i] >= 0 && touched[(size_t) isl.arcs[i]] && conflict[(size_t) isl.arcs[i]] )
            ++itemsStay[arcNet[i]].tracks;
    }

    for( size_t i = 0; i < viaNet.size(); ++i )
    {
        ++itemsAfter[viaNet[i]].vias;

        if( isl.vias[i] >= 0 && touched[(size_t) isl.vias[i]] && conflict[(size_t) isl.vias[i]] )
            ++itemsStay[viaNet[i]].vias;
    }

    for( size_t i = 0; i < zoneNet.size(); ++i )
    {
        const Zone& z = aBoard.zones[i];

        if( z.keepout || zoneNet[i].empty() )
            continue;

        ++itemsAfter[zoneNet[i]].zones;

        if( zoneNet[i] != zoneNet0[i] || z.footprint >= 0 )
            continue;

        for( int pi : padsOfZone( i ) )
        {
            if( finalNet[(size_t) pi] != zoneNet[i] )
            {
                ++itemsStay[zoneNet[i]].zones;
                break;
            }
        }
    }

    // ---- lines, footprint by footprint
    for( size_t c = 0; c < comps.size(); ++c )
    {
        const Component& comp = comps[c];

        if( fpOfComp[c] < 0 )
        {
            ++cnt.missingFootprints;

            if( comp.footprint.empty() )
                add( UpdateKind::MISSING_FOOTPRINT, UpdateSeverity::INFO, -1,
                     TrF( "Symbol {0} has no footprint yet: select it in the schematic, then Choose footprint.",
                          { comp.ref } ) );
            else
                add( UpdateKind::MISSING_FOOTPRINT, UpdateSeverity::INFO, -1,
                     TrF( "Symbol {0} has no footprint on the board ({1}).", { comp.ref, comp.footprint } ) );

            // what KiCad's updater gives a footprint it adds (addNewFootprint and the updates after it)
            PcbUpdate::MissingFootprint m;
            m.line = (int) aPlan.lines.size() - 1;
            NewFootprint& nf = m.footprint;
            nf.fpid = comp.footprint;
            nf.reference = comp.ref;
            nf.value = comp.value;
            nf.fields = comp.fields;
            nf.path = comp.path;
            nf.sheetName = comp.sheetName;
            nf.sheetFile = comp.sheetFile;
            nf.setAttributes = true;
            nf.dnp = comp.dnp;
            nf.excludeFromBom = comp.excludeFromBom;
            nf.excludeFromPosFiles = comp.excludeFromPosFiles;

            for( const auto& [pad, indices] : comp.byPad )
            {
                if( const PinNet* pn = comp.NetOf( pad ) )
                    nf.pads.push_back( { pad, pn->net, -1, pn->function, pn->type } );
            }

            std::sort( nf.pads.begin(), nf.pads.end(),
                       []( const NewFootprint::PadNet& a, const NewFootprint::PadNet& b ) { return a.number < b.number; } );
            aPlan.missing.push_back( std::move( m ) );
            continue;
        }
    }

    for( const FootprintDecision& d : decisions )
    {
        const Component& comp = comps[d.comp];
        const Footprint& fp = aBoard.footprints[(size_t) d.footprint];
        PcbUpdate::FootprintChange change;
        change.footprint = d.footprint;

        if( d.byReference )
        {
            ++cnt.matchedByReference;
            add( UpdateKind::MATCH_REFERENCE, UpdateSeverity::INFO, d.footprint,
                 TrF( "Footprint {0} was matched to its symbol by reference designator.", { fp.reference } ) );
        }
        else
        {
            ++cnt.matchedByPath;
        }

        if( d.setReference )
        {
            ++cnt.referenceChanges;
            change.setReference = true;
            change.reference = comp.ref;
            add( UpdateKind::REFERENCE, UpdateSeverity::ACTION, d.footprint,
                 TrF( "Change {0} reference designator to {1}.", { fp.reference, comp.ref } ) );
        }

        if( d.setValue )
        {
            ++cnt.valueChanges;
            change.setValue = true;
            change.value = comp.value;
            add( UpdateKind::VALUE, UpdateSeverity::ACTION, d.footprint,
                 TrF( "Change {0} value from {1} to {2}.", { comp.ref, fp.value, comp.value } ) );
        }

        if( d.setPath )
        {
            ++cnt.associationChanges;
            change.setPath = true;
            change.path = comp.path;
            add( UpdateKind::ASSOCIATION, UpdateSeverity::ACTION, d.footprint,
                 TrF( "Update {0} symbol association from {1} to {2}.",
                      { comp.ref, fp.path.empty() ? std::string( Tr( "(none)" ) ) : fp.path, comp.path } ) );
        }

        if( d.differs )
        {
            ++cnt.footprintDiffers;
            add( UpdateKind::FOOTPRINT_DIFFERS, UpdateSeverity::INFO, d.footprint,
                 TrF( "{0} uses footprint {1}, the symbol says {2}; the footprint is not replaced.",
                      { comp.ref, fp.libId, comp.footprint } ) );
        }

        if( d.setFields )
        {
            ++cnt.fieldUpdates;
            change.setFields = true;
            change.fields = comp.fields;
            add( UpdateKind::FIELDS, UpdateSeverity::ACTION, d.footprint, TrF( "Update {0} fields.", { comp.ref } ) );
        }

        if( d.bomDiffers || d.dnpDiffers || d.posDiffers )
        {
            change.setAttributes = true;
            change.dnp = comp.dnp;
            change.excludeFromBom = comp.excludeFromBom;
            change.excludeFromPosFiles = comp.excludeFromPosFiles;

            // without the "dnp" attribute (older boards) the footprint keeps what it has
            if( aBoard.version < kKicad8Version )
                change.dnp = hasAttr( fp, "dnp" );
        }

        if( d.bomDiffers )
        {
            ++cnt.attributeChanges;
            add( UpdateKind::ATTRIBUTE, UpdateSeverity::ACTION, d.footprint,
                 comp.excludeFromBom
                         ? TrF( "Add {0} 'exclude from BOM' fabrication attribute.", { comp.ref } )
                         : TrF( "Remove {0} 'exclude from BOM' fabrication attribute.", { comp.ref } ) );
        }

        if( d.dnpDiffers )
        {
            ++cnt.attributeChanges;
            add( UpdateKind::ATTRIBUTE, UpdateSeverity::ACTION, d.footprint,
                 comp.dnp ? TrF( "Add {0} 'Do not place' fabrication attribute.", { comp.ref } )
                          : TrF( "Remove {0} 'Do not place' fabrication attribute.", { comp.ref } ) );
        }

        if( d.posDiffers )
        {
            ++cnt.attributeChanges;
            add( UpdateKind::ATTRIBUTE, UpdateSeverity::ACTION, d.footprint,
                 comp.excludeFromPosFiles
                         ? TrF( "Add {0} 'exclude from position files' fabrication attribute.", { comp.ref } )
                         : TrF( "Remove {0} 'exclude from position files' fabrication attribute.", { comp.ref } ) );
        }

        for( const PadDecision& p : d.pads )
        {
            const Pad& pad = aBoard.pads[(size_t) p.pad];

            if( p.noPin )
            {
                add( UpdateKind::NO_PIN, UpdateSeverity::WARNING, d.footprint,
                     TrF( "No net found for {0} pad {1} (no pin {1} in the symbol).", { comp.ref, pad.number } ) );
                continue;
            }

            // a pad of a net that is renamed goes with it: no edit of its own
            auto rn = renamed.find( p.current );

            if( rn == renamed.end() || rn->second != p.target )
                change.pads.push_back( { p.pad, p.target } );

            if( p.target.empty() )
            {
                ++cnt.padsDisconnected;
                add( UpdateKind::DISCONNECT, UpdateSeverity::ACTION, d.footprint,
                     TrF( "Disconnect {0} pin {1}.", { comp.ref, pad.number } ) );
            }
            else if( p.current.empty() )
            {
                ++cnt.padsConnected;
                add( UpdateKind::CONNECT, UpdateSeverity::ACTION, d.footprint,
                     TrF( "Connect {0} pin {1} to {2}.", { comp.ref, pad.number, shown( p.target ) } ) );
            }
            else
            {
                ++cnt.padsReconnected;
                add( UpdateKind::RECONNECT, UpdateSeverity::ACTION, d.footprint,
                     TrF( "Reconnect {0} pin {1} from {2} to {3}.",
                          { comp.ref, pad.number, shown( p.current ), shown( p.target ) } ) );
            }
        }

        if( !d.pins.empty() )
        {
            cnt.pinUpdates += (int) d.pins.size();
            change.pins = d.pins;
            add( UpdateKind::PIN_FUNCTIONS, UpdateSeverity::ACTION, d.footprint,
                 TrF( "Update the pin functions and pin types of {0} ({1} pads).",
                      { comp.ref, std::to_string( d.pins.size() ) } ) );
        }

        if( change.setReference || change.setValue || change.setPath || !change.pads.empty() || change.setFields
            || change.setAttributes || !change.pins.empty() )
            aPlan.footprints.push_back( std::move( change ) );
    }

    // ---- net lines
    for( const auto& [target, old] : bestFor )
    {
        ++cnt.netsRenamed;
        aPlan.renames.push_back( { old.first, target } );
        add( UpdateKind::NET_RENAME, UpdateSeverity::ACTION, -1,
             TrF( "Rename net {0} to {1}; its tracks, vias and zones follow.", { shown( old.first ), shown( target ) } ) );
    }

    std::unordered_set<std::string> added;

    for( const FootprintDecision& d : decisions )
    {
        for( const PadDecision& p : d.pads )
        {
            if( p.noPin || p.target.empty() || boardNets.count( p.target ) || bestFor.count( p.target )
                || !added.insert( p.target ).second )
                continue;

            ++cnt.netsAdded;
            aPlan.addedNets.push_back( p.target );
            add( UpdateKind::NET_ADD, UpdateSeverity::ACTION, -1, TrF( "Add net {0}.", { shown( p.target ) } ) );
        }
    }

    // ---- tracks, vias and zones that move to another net
    std::map<std::pair<std::string, std::string>, ItemCount> moved;

    auto moveItem = [&]( PcbUpdate::ItemChange::Kind aKind, size_t aIndex, const std::string& aFrom,
                         const std::string& aTo )
    {
        if( aFrom == aTo )
            return;

        aPlan.items.push_back( { aKind, (int) aIndex, aTo } );

        if( aKind == PcbUpdate::ItemChange::VIA )
            ++moved[{ aFrom, aTo }].vias;
        else
            ++moved[{ aFrom, aTo }].tracks;
    };

    for( size_t i = 0; i < trackNet.size(); ++i )
        moveItem( PcbUpdate::ItemChange::TRACK, i, trackNet0[i], trackNet[i] );

    for( size_t i = 0; i < arcNet.size(); ++i )
        moveItem( PcbUpdate::ItemChange::ARC, i, arcNet0[i], arcNet[i] );

    for( size_t i = 0; i < viaNet.size(); ++i )
        moveItem( PcbUpdate::ItemChange::VIA, i, viaNet0[i], viaNet[i] );

    for( const auto& [nets, count] : moved )
    {
        cnt.itemsReconnected += count.tracks + count.vias;
        add( UpdateKind::ITEMS_RECONNECT, UpdateSeverity::ACTION, -1,
             TrF( "Reconnect tracks and vias from {0} to {1} ({2} tracks, {3} vias).",
                  { shown( nets.first ), shown( nets.second ), std::to_string( count.tracks ),
                    std::to_string( count.vias ) } ) );
    }

    for( size_t i = 0; i < zoneNet.size(); ++i )
    {
        if( zoneNet[i] == zoneNet0[i] )
            continue;

        const Zone& z = aBoard.zones[i];
        aPlan.items.push_back( { PcbUpdate::ItemChange::ZONE, (int) i, zoneNet[i] } );
        ++cnt.zonesReconnected;

        if( z.name.empty() )
            add( UpdateKind::ZONE_RECONNECT, UpdateSeverity::ACTION, -1,
                 TrF( "Reconnect copper zone from {0} to {1}.", { shown( zoneNet0[i] ), shown( zoneNet[i] ) } ) );
        else
            add( UpdateKind::ZONE_RECONNECT, UpdateSeverity::ACTION, -1,
                 TrF( "Reconnect copper zone {0} from {1} to {2}.", { z.name, shown( zoneNet0[i] ), shown( zoneNet[i] ) } ) );
    }

    for( size_t n = 1; n < aBoard.nets.size(); ++n )
    {
        const std::string& name = aBoard.nets[n];

        if( name.empty() || renamed.count( name ) )
            continue;

        auto            after = itemsAfter.find( name );
        const ItemCount left = after == itemsAfter.end() ? ItemCount() : after->second;

        if( !usedAfter.count( name ) )
        {
            if( left.total() > 0 )
            {
                add( UpdateKind::NET_KEPT, UpdateSeverity::WARNING, -1,
                     TrF( "Net {0} has no pads left but is still used by {1} tracks, {2} vias and {3} zones; it is kept.",
                          { shown( name ), std::to_string( left.tracks ), std::to_string( left.vias ),
                            std::to_string( left.zones ) } ) );
            }
            else if( aBoard.netTable )
            {
                ++cnt.netsRemoved;
                aPlan.removedNets.push_back( name );
                add( UpdateKind::NET_REMOVE, UpdateSeverity::ACTION, -1, TrF( "Remove unused net {0}.", { shown( name ) } ) );
            }

            continue;
        }

        auto stay = itemsStay.find( name );

        if( stay != itemsStay.end() && stay->second.total() > 0 )
        {
            ++cnt.netsWithItemsLeft;
            add( UpdateKind::NET_ITEMS_STAY, UpdateSeverity::INFO, -1,
                 TrF( "Pads moved away from net {0}, but its {1} tracks, {2} vias and {3} zones stay on it.",
                      { shown( name ), std::to_string( stay->second.tracks ), std::to_string( stay->second.vias ),
                        std::to_string( stay->second.zones ) } ) );
        }
    }

    // ---- footprints without a symbol stay, but lose their symbol association (KiCad clears the
    // path of a footprint no symbol claims)
    for( size_t i = 0; i < aBoard.footprints.size(); ++i )
    {
        if( fpUsed[i] )
            continue;

        const Footprint& fp = aBoard.footprints[i];
        ++cnt.extraFootprints;
        add( UpdateKind::EXTRA_FOOTPRINT, UpdateSeverity::INFO, (int) i,
             TrF( "Footprint {0} has no symbol in the schematic; it is kept.", { footprintLabel( fp ) } ) );

        if( !fp.path.empty() )
        {
            PcbUpdate::FootprintChange change;
            change.footprint = (int) i;
            change.setPath = true;
            aPlan.footprints.push_back( std::move( change ) );
            ++cnt.associationChanges;
            add( UpdateKind::ASSOCIATION, UpdateSeverity::ACTION, (int) i,
                 TrF( "Remove the symbol association of {0}.", { footprintLabel( fp ) } ) );
        }
    }

    cnt.changes = cnt.referenceChanges + cnt.valueChanges + cnt.associationChanges + cnt.padsConnected
                  + cnt.padsReconnected + cnt.padsDisconnected + cnt.netsAdded + cnt.netsRenamed + cnt.netsRemoved
                  + cnt.itemsReconnected + cnt.zonesReconnected + cnt.fieldUpdates + cnt.attributeChanges
                  + cnt.pinUpdates;
}


std::string PcbUpdateText( const PcbUpdate& aPlan )
{
    std::string out;

    for( const UpdateLine& l : aPlan.lines )
    {
        static const char* sev[] = { "action", "info", "warning" };
        out += std::to_string( (int) l.kind ) + "\t" + sev[(int) l.severity] + "\t" + l.text + "\n";
    }

    return out;
}


// --------------------------------------------------------------------------------------- apply

namespace
{

struct Patch
{
    size_t      begin;
    size_t      end;
    std::string text;
};


std::string applyPatches( const std::string& aSource, std::vector<Patch> aPatches )
{
    std::stable_sort( aPatches.begin(), aPatches.end(),
                      []( const Patch& a, const Patch& b ) { return a.begin < b.begin; } );

    std::string out;
    out.reserve( aSource.size() + 64 );
    size_t pos = 0;

    for( const Patch& p : aPatches )
    {
        if( p.begin < pos || p.end < p.begin )
            continue; // overlapping patch: ignore

        out.append( aSource, pos, p.begin - pos );
        out += p.text;
        pos = p.end;
    }

    out.append( aSource, pos, std::string::npos );
    return out;
}


/// A parsed copy of a document item; the nodes carry byte offsets into the body.
struct ItemTree
{
    std::string body;
    SPool       pool;
    N           root;

    explicit ItemTree( const std::string& aBody ) :
            body( aBody )
    {
        SReader r( body.data(), body.size() );
        root = r.ParseAll( pool );
    }
};


/// A text the way the node it replaces was written: quoted if that was, else if it must be.
std::string textToken( N aOriginal, const std::string& aText )
{
    if( ( aOriginal && aOriginal.isString() ) || needsQuotes( aText ) )
        return QuoteString( aText );

    return aText;
}


/// Replace nodes "(net ... name)", "(net_name name)" and "(add_net name)" that carry aFrom.
void collectNetRenames( const ItemTree& aTree, N aNode, const std::string& aFrom, const std::string& aTo,
                        std::vector<Patch>& aPatches )
{
    for( N c = aNode.first(); c; c = c.next() )
    {
        if( !c.isList() )
            continue;

        const std::string_view head = c.head();

        if( head == "net" )
        {
            N a0 = c.arg( 0 ), a1 = c.arg( 1 );

            if( a0 && a0.isNumber() )
            {
                if( a1 && a1.isAtom() && a1.text() == aFrom )
                    aPatches.push_back( { a1.begin(), a1.end(), textToken( a1, aTo ) } );
            }
            else if( a0 && a0.isAtom() && !a1 && a0.text() == aFrom )
            {
                aPatches.push_back( { a0.begin(), a0.end(), textToken( a0, aTo ) } );
            }
        }
        else if( head == "net_name" || head == "add_net" )
        {
            N a0 = c.arg( 0 );

            if( a0 && a0.isAtom() && a0.text() == aFrom )
                aPatches.push_back( { a0.begin(), a0.end(), textToken( a0, aTo ) } );
        }

        collectNetRenames( aTree, c, aFrom, aTo, aPatches );
    }
}


bool isHead( N aNode, std::initializer_list<const char*> aHeads )
{
    if( !aNode.isList() )
        return false;

    for( const char* h : aHeads )
    {
        if( aNode.head() == h )
            return true;
    }

    return false;
}


/// The white space in front of a child node (the text since the previous sibling).
std::string spaceBefore( const ItemTree& aTree, N aParent, N aChild )
{
    size_t prevEnd = aParent.begin() + 1;

    for( N c = aParent.first(); c; c = c.next() )
    {
        if( c.begin() == aChild.begin() )
            break;

        prevEnd = c.end();
    }

    return aTree.body.substr( prevEnd, aChild.begin() - prevEnd );
}


/// The file's text for a net reference of a pad.
struct NetStyle
{
    bool namesOnly = false; ///< "(net "name")", no net numbers (KiCad 10)
    int  version = 0;
};

std::string netNodeText( const NetStyle& aStyle, int aCode, const std::string& aName )
{
    if( aStyle.namesOnly )
        return "(net " + QuoteString( aName ) + ")";

    // KiCad 6 and later always quote net names; KiCad 4 and 5 only when needed
    std::string name = aStyle.version >= 20200000 || needsQuotes( aName ) ? QuoteString( aName ) : aName;
    return "(net " + std::to_string( aCode ) + " " + name + ")";
}


/// Remove a child node together with the white space in front of it.
void removeChild( const ItemTree& aTree, N aParent, N aChild, std::vector<Patch>& aPatches )
{
    (void) aTree;
    size_t prevEnd = aParent.begin() + 1;

    for( N c = aParent.first(); c; c = c.next() )
    {
        if( c.begin() == aChild.begin() )
            break;

        prevEnd = c.end();
    }

    aPatches.push_back( { prevEnd, aChild.end(), std::string() } );
}


/// The net of a track, arc, via or zone item: "(net N)", "(net N name)" or "(net name)" in the
/// file's style, and a zone's "(net_name name)".
void setItemNet( const ItemTree& aTree, const NetStyle& aStyle, int aCode, const std::string& aName,
                 std::vector<Patch>& aPatches )
{
    N net = aTree.root.find( "net" );

    if( net )
    {
        N        a0 = net.arg( 0 );
        NetStyle here = aStyle;
        here.namesOnly = !( a0 && a0.isNumber() );

        if( !here.namesOnly && !net.arg( 1 ) )
            aPatches.push_back( { net.begin(), net.end(), "(net " + std::to_string( aCode ) + ")" } );
        else
            aPatches.push_back( { net.begin(), net.end(), netNodeText( here, aCode, aName ) } );
    }
    else
    {
        // an item without a net: right before its uuid, where KiCad writes the net
        N anchor;

        for( N c = aTree.root.arg( 0 ); c && !anchor; c = c.next() )
        {
            if( isHead( c, { "uuid", "tstamp" } ) )
                anchor = c;
        }

        const std::string text = netNodeText( aStyle, aCode, aName );

        if( anchor )
            aPatches.push_back( { anchor.begin(), anchor.begin(), text + spaceBefore( aTree, aTree.root, anchor ) } );
        else
            aPatches.push_back( { aTree.root.end() - 1, aTree.root.end() - 1, " " + text } );
    }

    N netName = aTree.root.find( "net_name" );

    if( netName && netName.arg( 0 ) )
        aPatches.push_back( { netName.arg( 0 ).begin(), netName.arg( 0 ).end(), QuoteString( aName ) } );
}


/// Insert aText as a child of aParent in front of the first child whose head is in aBefore,
/// else after its last child list, with the white space of the child it goes next to.
void insertChild( const ItemTree& aTree, N aParent, std::initializer_list<const char*> aBefore,
                  const std::string& aText, std::vector<Patch>& aPatches )
{
    N anchor;

    for( N c = aParent.arg( 0 ); c && !anchor; c = c.next() )
    {
        if( isHead( c, aBefore ) )
            anchor = c;
    }

    if( anchor )
    {
        aPatches.push_back( { anchor.begin(), anchor.begin(), aText + spaceBefore( aTree, aParent, anchor ) } );
        return;
    }

    N last;

    for( N c = aParent.first(); c; c = c.next() )
    {
        if( c.isList() )
            last = c;
    }

    if( last )
        aPatches.push_back( { last.end(), last.end(), spaceBefore( aTree, aParent, last ) + aText } );
    else
        aPatches.push_back( { aParent.end() - 1, aParent.end() - 1, " " + aText } );
}


/// Remove a child node and the white space after it (before it when it is the last child), so
/// that an insertion in front of it stays intact.
void removeChildForward( const ItemTree& aTree, N aParent, N aChild, std::vector<Patch>& aPatches )
{
    N next = aChild.next();

    if( next )
        aPatches.push_back( { aChild.begin(), next.begin(), std::string() } );
    else
        removeChild( aTree, aParent, aChild, aPatches );
}


/// A new footprint field the way KiCad adds one in an update: hidden, on the fabrication layer
/// of the footprint's side, at the footprint's origin, turned with it. aTemplate is a field of
/// the same footprint whose layout (one node per line or one line) is copied.
std::string newFieldText( const ItemTree& aTree, N aTemplate, const std::string& aName, const std::string& aValue,
                          const Footprint& aFp )
{
    double angle = std::fmod( aFp.angle, 360.0 );

    if( angle < 0 )
        angle += 360.0;

    const std::string head = "(property " + QuoteString( aName ) + " " + QuoteString( aValue );
    const std::vector<std::string> parts = { "(at 0 0 " + FormatNumber( angle ) + ")",
                                             "(layer " + QuoteString( aFp.back ? "B.Fab" : "F.Fab" ) + ")",
                                             "(hide yes)", "(uuid " + QuoteString( NewUuid() ) + ")" };
    std::string ws, inner;

    if( aTemplate )
    {
        ws = spaceBefore( aTree, aTree.root, aTemplate );

        for( N c = aTemplate.first(); c && inner.empty(); c = c.next() )
        {
            if( c.isList() )
                inner = spaceBefore( aTree, aTemplate, c );
        }
    }

    if( inner.find( '\n' ) == std::string::npos )
    {
        std::string text = head;

        for( const std::string& p : parts )
            text += " " + p;

        return text + " (effects (font (size 1 1) (thickness 0.15))))";
    }

    // one node per line: the step is what the template's children are indented more than it
    size_t nl = ws.rfind( '\n' );

    if( nl != std::string::npos && nl > 0 && ws[nl - 1] == '\r' )
        --nl; // CRLF files

    const std::string own = nl == std::string::npos ? std::string( "\n" ) : ws.substr( nl );
    std::string       step = "\t";

    if( inner.size() > own.size() && inner.compare( 0, own.size(), own ) == 0 )
        step = inner.substr( own.size() );

    const std::string in1 = own + step, in2 = in1 + step, in3 = in2 + step;
    std::string       text = head;

    for( const std::string& p : parts )
        text += in1 + p;

    text += in1 + "(effects" + in2 + "(font" + in3 + "(size 1 1)" + in3 + "(thickness 0.15)" + in2 + ")" + in1 + ")";
    return text + own + ")";
}

} // anonymous namespace


bool ApplyPcbUpdate( EditTarget& aTarget, const PcbUpdate& aPlan, std::string& aError )
{
    Document&    doc = aTarget.doc;
    const Board& board = aTarget.board;

    if( aPlan.incomplete )
    {
        aError = Tr( "The schematic is incomplete (sub-sheet files are missing); the board was not changed" );
        return false;
    }

    if( aPlan.counts.changes == 0 )
    {
        aError = Tr( "The board is already up to date with the schematic" );
        return false;
    }

    NetStyle style;
    style.namesOnly = !board.netTable;
    style.version = board.version;

    if( style.namesOnly && board.version < 20251000 && !aPlan.addedNets.empty() )
    {
        aError = Tr( "This board file has no net table to add nets to" );
        return false;
    }

    // net declarations "(net N name)" at the top level of the file
    struct Decl
    {
        int         item;
        int         code;
        std::string name;
    };

    std::vector<Decl> decls;
    int               lastDecl = -1, maxCode = 0;

    for( int i : doc.LiveItems() )
    {
        const std::string& body = doc.Item( (size_t) i ).body;

        if( body.size() < 6 || body.compare( 0, 4, "(net" ) != 0 || !std::isspace( (unsigned char) body[4] ) )
            continue;

        ItemTree tree( body );
        decls.push_back( { i, tree.root.integer( 0, -1 ), std::string( tree.root.str( 1 ) ) } );
        lastDecl = i;
        maxCode = std::max( maxCode, decls.back().code );
    }

    // net numbers the pads can use
    std::unordered_map<std::string, int> codeOf;

    for( size_t n = 1; n < board.nets.size(); ++n )
    {
        if( n < board.netCode.size() && board.netCode[n] >= 0 )
            codeOf[board.nets[n]] = board.netCode[n];
    }

    for( const PcbUpdate::NetRename& r : aPlan.renames )
    {
        auto from = codeOf.find( r.from );

        if( from != codeOf.end() )
            codeOf[r.to] = from->second;
    }

    for( const std::string& name : aPlan.addedNets )
        codeOf[name] = ++maxCode;

    if( !style.namesOnly && lastDecl < 0 )
    {
        aError = Tr( "This board file has no net table to add nets to" );
        return false;
    }

    std::string label = Tr( "Update PCB from schematic" );
    doc.Begin( label );

    try
    {
        // renamed nets: every place that names them
        for( const PcbUpdate::NetRename& r : aPlan.renames )
        {
            const std::string quoted = QuoteString( r.from );
            const std::string inner = quoted.substr( 1, quoted.size() - 2 );

            for( int i : doc.LiveItems() )
            {
                const std::string& body = doc.Item( (size_t) i ).body;

                if( body.find( r.from ) == std::string::npos && body.find( inner ) == std::string::npos )
                    continue;

                ItemTree           tree( body );
                std::vector<Patch> patches;
                collectNetRenames( tree, tree.root, r.from, r.to, patches );

                if( !patches.empty() )
                    doc.Replace( i, applyPatches( tree.body, patches ) );
            }
        }

        // footprints
        std::vector<std::vector<int>> padsOf( board.footprints.size() );

        for( size_t i = 0; i < board.pads.size(); ++i )
        {
            int fp = board.pads[i].footprint;

            if( fp >= 0 && fp < (int) padsOf.size() )
                padsOf[(size_t) fp].push_back( (int) i );
        }

        for( const PcbUpdate::FootprintChange& fc : aPlan.footprints )
        {
            const Footprint& fp = board.footprints[(size_t) fc.footprint];
            int di = fp.docItem >= 0 && fp.docItem < (int) aTarget.docMap.size() ? aTarget.docMap[(size_t) fp.docItem] : -1;

            if( di < 0 )
                throw std::runtime_error( Tr( "Footprint not found in the file" ) );

            ItemTree           tree( doc.Item( (size_t) di ).body );
            std::vector<Patch> patches;

            auto setText = [&]( const char* aField, const std::string& aValue )
            {
                bool found = false;

                for( N c = tree.root.arg( 0 ); c; c = c.next() )
                {
                    if( !isHead( c, { "property", "fp_text" } ) || lowerAscii( std::string( c.str( 0 ) ) ) != lowerAscii( aField ) )
                        continue;

                    N v = c.arg( 1 );

                    if( v && v.isAtom() )
                    {
                        patches.push_back( { v.begin(), v.end(), textToken( v, aValue ) } );
                        found = true;
                    }
                }

                if( !found )
                    throw std::runtime_error( TrF( "The footprint has no \"{0}\" field", { std::string( aField ) } ) );
            };

            if( fc.setReference )
                setText( "Reference", fc.reference );

            if( fc.setValue )
                setText( "Value", fc.value );

            if( fc.setPath && fc.path.empty() )
            {
                // no symbol: KiCad writes no path at all
                if( N pathNode = tree.root.find( "path" ) )
                    removeChild( tree, tree.root, pathNode, patches );
            }
            else if( fc.setPath )
            {
                N pathNode = tree.root.find( "path" );

                if( pathNode )
                {
                    N a = pathNode.arg( 0 );
                    patches.push_back( { a ? a.begin() : pathNode.end() - 1, a ? a.end() : pathNode.end() - 1,
                                         QuoteString( fc.path ) } );
                }
                else
                {
                    // right before what KiCad writes after it
                    N anchor;

                    for( N c = tree.root.arg( 0 ); c && !anchor; c = c.next() )
                    {
                        if( c.isList() && !isHead( c, { "property", "descr", "tags", "layer", "uuid", "tstamp", "at",
                                                        "locked", "placed", "version", "generator", "tedit", "sheetname",
                                                        "sheetfile" } ) )
                            anchor = c;
                    }

                    if( anchor )
                        patches.push_back( { anchor.begin(), anchor.begin(),
                                             "(path " + QuoteString( fc.path ) + ")" + spaceBefore( tree, tree.root, anchor ) } );
                    else
                        patches.push_back( { tree.root.end() - 1, tree.root.end() - 1,
                                             " (path " + QuoteString( fc.path ) + ")" } );
                }
            }

            if( fc.setFields )
            {
                // the last field (a property with a position and a layer, not a key/value pair):
                // new fields go after it
                N lastField;

                for( N c = tree.root.arg( 0 ); c; c = c.next() )
                {
                    if( isHead( c, { "property" } ) && c.arg( 2 ) )
                        lastField = c;
                }

                for( const auto& [name, value] : fc.fields )
                {
                    N node;

                    for( N c = tree.root.arg( 0 ); c && !node; c = c.next() )
                    {
                        if( isHead( c, { "property" } ) && c.arg( 1 ) && c.str( 0 ) == name )
                            node = c;
                    }

                    if( node )
                    {
                        auto have = fp.fields.find( name );
                        N    v = node.arg( 1 );

                        if( v.isAtom() && ( have == fp.fields.end() || have->second != value ) )
                            patches.push_back( { v.begin(), v.end(), textToken( v, value ) } );
                    }
                    else if( lastField )
                    {
                        patches.push_back( { lastField.end(), lastField.end(),
                                             spaceBefore( tree, tree.root, lastField )
                                                     + newFieldText( tree, lastField, name, value, fp ) } );
                    }
                    else
                    {
                        insertChild( tree, tree.root, { "path", "sheetname", "sheetfile", "attr", "fp_line", "pad" },
                                     newFieldText( tree, N(), name, value, fp ), patches );
                    }
                }
            }

            if( fc.setAttributes )
            {
                N                        attr = tree.root.find( "attr" );
                std::vector<std::string> tokens;

                if( attr )
                {
                    for( N a = attr.arg( 0 ); a; a = a.next() )
                        tokens.emplace_back( a.text() );
                }

                auto setToken = [&]( const char* aToken, bool aOn )
                {
                    tokens.erase( std::remove( tokens.begin(), tokens.end(), aToken ), tokens.end() );

                    if( aOn )
                        tokens.emplace_back( aToken );
                };

                setToken( "exclude_from_bom", fc.excludeFromBom );
                setToken( "dnp", fc.dnp );
                setToken( "exclude_from_pos_files", fc.excludeFromPosFiles );

                // KiCad's order; tokens it does not know stay at the end
                static const char* const kOrder[] = { "smd", "through_hole", "board_only", "exclude_from_pos_files",
                                                      "exclude_from_bom", "allow_missing_courtyard", "dnp",
                                                      "allow_soldermask_bridges" };
                std::string text = "(attr";
                bool        any = false;

                for( const char* o : kOrder )
                {
                    if( std::find( tokens.begin(), tokens.end(), o ) != tokens.end() )
                    {
                        text += std::string( " " ) + o;
                        any = true;
                    }
                }

                for( const std::string& t : tokens )
                {
                    if( std::none_of( std::begin( kOrder ), std::end( kOrder ), [&]( const char* o ) { return t == o; } ) )
                    {
                        text += " " + t;
                        any = true;
                    }
                }

                text += ")";

                if( attr && any )
                    patches.push_back( { attr.begin(), attr.end(), text } );
                else if( attr )
                    removeChild( tree, tree.root, attr, patches );
                else if( any )
                    insertChild( tree, tree.root,
                                 { "duplicate_pad_numbers_are_jumpers", "net_tie_pad_groups", "jumper_pad_groups",
                                   "private_layers", "fp_line", "fp_arc", "fp_circle", "fp_rect", "fp_poly", "fp_curve",
                                   "fp_text", "fp_text_box", "pad", "zone", "group", "embedded_fonts", "model" },
                                 text, patches );
            }

            std::vector<N>                  padNodes;
            std::unordered_map<int, size_t> position;

            if( !fc.pads.empty() || !fc.pins.empty() )
            {
                tree.root.each( "pad", [&]( N p ) { padNodes.push_back( p ); } );

                if( padNodes.size() != padsOf[(size_t) fc.footprint].size() )
                    throw std::runtime_error(
                            TrF( "The footprint {0} cannot be updated: its pads in the file do not match the board model",
                                 { fp.reference } ) );

                for( size_t k = 0; k < padsOf[(size_t) fc.footprint].size(); ++k )
                    position[padsOf[(size_t) fc.footprint][k]] = k;
            }

            if( !fc.pads.empty() )
            {
                for( const PcbUpdate::PadChange& pc : fc.pads )
                {
                    N pad = padNodes[position.at( pc.pad )];
                    N net = pad.find( "net" );

                    if( pc.net.empty() )
                    {
                        // no net: no node
                        if( net )
                        {
                            size_t prevEnd = pad.begin() + 1;

                            for( N c = pad.first(); c; c = c.next() )
                            {
                                if( c.begin() == net.begin() )
                                    break;

                                prevEnd = c.end();
                            }

                            patches.push_back( { prevEnd, net.end(), std::string() } );
                        }

                        continue;
                    }

                    int         code = codeOf.count( pc.net ) ? codeOf[pc.net] : 0;
                    NetStyle    here = style;
                    std::string text;

                    if( net )
                    {
                        N a0 = net.arg( 0 );
                        here.namesOnly = !( a0 && a0.isNumber() );

                        if( !here.namesOnly && !net.arg( 1 ) )
                            text = "(net " + std::to_string( code ) + ")"; // code only
                        else
                            text = netNodeText( here, code, pc.net );

                        patches.push_back( { net.begin(), net.end(), text } );
                    }
                    else
                    {
                        text = netNodeText( here, code, pc.net );

                        // where KiCad writes it: after the layers, before pin function, margins, uuid
                        N anchor;

                        for( N c = pad.arg( 0 ); c && !anchor; c = c.next() )
                        {
                            if( isHead( c, { "pinfunction", "pintype", "die_length", "die_delay", "solder_mask_margin",
                                             "solder_paste_margin", "solder_paste_margin_ratio", "clearance",
                                             "zone_connect", "thermal_width", "thermal_bridge_width", "thermal_gap",
                                             "thermal_bridge_angle", "teardrops", "options", "primitives", "tstamp",
                                             "uuid", "property", "padstack", "net_tie" } ) )
                                anchor = c;
                        }

                        if( anchor )
                            patches.push_back( { anchor.begin(), anchor.begin(), text + spaceBefore( tree, pad, anchor ) } );
                        else
                        {
                            // last node: same indent as the one before it
                            N last;

                            for( N c = pad.first(); c; c = c.next() )
                            {
                                if( c.isList() )
                                    last = c;
                            }

                            std::string ws = last ? spaceBefore( tree, pad, last ) : std::string( " " );
                            patches.push_back( { pad.end() - 1, pad.end() - 1, ws + text } );
                        }
                    }
                }
            }

            // pin functions and pin types, after the pad's net (insertions in front of the same
            // node keep their order: net, then pin function, then pin type)
            for( const PcbUpdate::PinChange& pc : fc.pins )
            {
                N pad = padNodes[position.at( pc.pad )];

                auto setPinNode = [&]( const char* aHead, const std::string& aValue,
                                       std::initializer_list<const char*> aBefore )
                {
                    N node = pad.find( aHead );

                    if( aValue.empty() )
                    {
                        if( node )
                            removeChildForward( tree, pad, node, patches );

                        return;
                    }

                    const std::string text = std::string( "(" ) + aHead + " " + QuoteString( aValue ) + ")";

                    if( node )
                    {
                        if( node.str( 0 ) != aValue )
                            patches.push_back( { node.begin(), node.end(), text } );
                    }
                    else
                    {
                        insertChild( tree, pad, aBefore, text, patches );
                    }
                };

                setPinNode( "pinfunction", pc.function,
                            { "pintype", "die_length", "die_delay", "solder_mask_margin", "solder_paste_margin",
                              "solder_paste_margin_ratio", "clearance", "zone_connect", "thermal_width",
                              "thermal_bridge_width", "thermal_gap", "thermal_bridge_angle", "teardrops", "options",
                              "primitives", "tstamp", "uuid", "property", "padstack", "net_tie" } );
                setPinNode( "pintype", pc.type,
                            { "die_length", "die_delay", "solder_mask_margin", "solder_paste_margin",
                              "solder_paste_margin_ratio", "clearance", "zone_connect", "thermal_width",
                              "thermal_bridge_width", "thermal_gap", "thermal_bridge_angle", "teardrops", "options",
                              "primitives", "tstamp", "uuid", "property", "padstack", "net_tie" } );
            }

            if( !patches.empty() )
                doc.Replace( di, applyPatches( tree.body, patches ) );
        }

        // tracks, arcs, vias and zones that move to another net
        for( const PcbUpdate::ItemChange& ic : aPlan.items )
        {
            int item = -1;

            switch( ic.kind )
            {
            case PcbUpdate::ItemChange::TRACK: item = board.tracks.at( (size_t) ic.index ).docItem; break;
            case PcbUpdate::ItemChange::ARC: item = board.arcs.at( (size_t) ic.index ).docItem; break;
            case PcbUpdate::ItemChange::VIA: item = board.vias.at( (size_t) ic.index ).docItem; break;
            case PcbUpdate::ItemChange::ZONE: item = board.zones.at( (size_t) ic.index ).docItem; break;
            }

            int di = item >= 0 && item < (int) aTarget.docMap.size() ? aTarget.docMap[(size_t) item] : -1;
            auto code = codeOf.find( ic.net );

            if( di < 0 || ( !style.namesOnly && code == codeOf.end() ) )
                throw std::runtime_error( Tr( "A track, via or zone was not found in the file" ) );

            ItemTree           tree( doc.Item( (size_t) di ).body );
            std::vector<Patch> patches;
            setItemNet( tree, style, code == codeOf.end() ? 0 : code->second, ic.net, patches );
            doc.Replace( di, applyPatches( tree.body, patches ) );
        }

        // new nets are declared next to the others, before anything refers to them
        if( !style.namesOnly )
        {
            std::string ws = doc.Item( (size_t) lastDecl ).ws;
            int         anchor = lastDecl;

            for( const std::string& name : aPlan.addedNets )
                anchor = doc.InsertAfter( anchor, netNodeText( style, codeOf[name], name ), ws );

            std::set<std::string> removed( aPlan.removedNets.begin(), aPlan.removedNets.end() );

            for( const Decl& d : decls )
            {
                if( d.code != 0 && removed.count( d.name ) )
                    doc.Remove( d.item );
            }
        }

        // missing footprints from their libraries, with their pads' nets
        std::string nl = DocumentNewline( doc );

        for( const PcbUpdate::MissingFootprint& m : aPlan.missing )
        {
            if( m.footprint.libText.empty() )
                continue;

            NewFootprint nf = m.footprint;

            for( NewFootprint::PadNet& pn : nf.pads )
            {
                auto code = codeOf.find( pn.net );
                pn.code = code == codeOf.end() ? -1 : code->second;
            }

            std::string text, err;

            if( !FootprintItemText( board, nf, nl, text, err ) )
                throw std::runtime_error( err );

            doc.Append( text, nl + "\t" );
        }
    }
    catch( const std::exception& e )
    {
        doc.Cancel();
        aError = e.what();
        return false;
    }

    doc.Commit();
    return true;
}


/// The room a library footprint takes around its origin.
static BBox footprintRoom( const std::string& aText )
{
    Board probe;

    try
    {
        LoadFootprintFile( probe, aText.data(), aText.size() );
    }
    catch( const std::exception& )
    {
        probe.footprints.clear();
    }

    BBox box;

    if( probe.footprints.empty() )
        box.add( Pt( 0, 0 ), 2.5 );
    else
        box = probe.footprints[0].localBox;

    return box;
}


/// Puts the footprints that are added in rows below the board, in the order of the schematic, so that
/// none lies on another one. Without an outline they go below what is there, on an empty board into the
/// middle of the page.
static void layOutNewFootprints( PcbUpdate& aPlan, const Board& aBoard )
{
    const double gapX = 1.5, gapY = 3.0; // the names above and below need room too
    const double grid = 0.5;

    BBox   board = aBoard.OutlineBBox();
    double area = 0, widest = 0;

    if( !board.valid() )
        board = aBoard.ContentBBox();

    for( const PcbUpdate::MissingFootprint& m : aPlan.missing )
    {
        if( m.footprint.libText.empty() )
            continue;

        const double w = m.box.maxX - m.box.minX + gapX;
        area += w * ( m.box.maxY - m.box.minY + gapY );
        widest = std::max( widest, w );
    }

    if( area <= 0 )
        return;

    const bool   empty = !board.valid();
    const double limit = std::max( { widest, std::sqrt( area ) * 1.4, empty ? 0.0 : board.maxX - board.minX } );
    const double centre = empty ? 297.0 / 2 : ( board.minX + board.maxX ) / 2; // of an A4 page
    double       top = empty ? 0.0 : board.maxY;

    // parts of an update before this one may still wait there
    for( const Footprint& f : aBoard.footprints )
    {
        for( const Pt& corner : { Pt( f.localBox.minX, f.localBox.minY ), Pt( f.localBox.maxX, f.localBox.minY ),
                                  Pt( f.localBox.minX, f.localBox.maxY ), Pt( f.localBox.maxX, f.localBox.maxY ) } )
        {
            top = std::max( top, f.pos.y + RotatePt( corner, f.angle ).y );
        }
    }

    std::vector<NewFootprint*> placed;
    size_t                     n = 0;
    top += empty ? 0.0 : 5.0;

    while( n < aPlan.missing.size() )
    {
        std::vector<PcbUpdate::MissingFootprint*> row;
        double                                    width = 0, height = 0;

        for( ; n < aPlan.missing.size(); ++n )
        {
            PcbUpdate::MissingFootprint& m = aPlan.missing[n];

            if( m.footprint.libText.empty() )
                continue;

            const double w = m.box.maxX - m.box.minX + gapX;

            if( !row.empty() && width + w > limit )
                break;

            row.push_back( &m );
            width += w;
            height = std::max( height, m.box.maxY - m.box.minY );
        }

        double x = centre - ( width - gapX ) / 2;

        for( PcbUpdate::MissingFootprint* m : row )
        {
            m->footprint.pos = Pt( std::round( ( x - m->box.minX ) / grid ) * grid,
                                   std::round( ( top - m->box.minY ) / grid ) * grid );
            placed.push_back( &m->footprint );
            x += m->box.maxX - m->box.minX + gapX;
        }

        top += height + gapY;
    }

    if( !empty )
        return;

    const double shift = std::round( ( 210.0 - top + gapY ) / 2 / grid ) * grid;

    for( NewFootprint* f : placed )
        f->pos.y += shift;
}


void ResolveMissingFootprints( PcbUpdate& aPlan, const Board& aBoard,
                               const std::function<std::string( const std::string& )>& aLoad )
{
    if( aPlan.incomplete )
        return;

    std::set<std::string> known;

    for( size_t n = 1; n < aBoard.nets.size(); ++n )
        known.insert( aBoard.nets[n] );

    for( const PcbUpdate::NetRename& r : aPlan.renames )
        known.insert( r.to );

    known.insert( aPlan.addedNets.begin(), aPlan.addedNets.end() );
    std::set<std::string> keep; // removed nets an added footprint needs after all
    UpdateCounts&         cnt = aPlan.counts;

    for( PcbUpdate::MissingFootprint& m : aPlan.missing )
    {
        NewFootprint& nf = m.footprint;

        if( !nf.libText.empty() || nf.fpid.empty() )
            continue;

        std::string text = aLoad( nf.fpid );

        if( text.empty() )
            continue;

        NewFootprint probe = nf;
        probe.libText = text;
        probe.pads.clear();
        std::string out, err;

        if( !FootprintItemText( aBoard, probe, "\n", out, err ) )
        {
            aPlan.lines.push_back( { UpdateKind::MISSING_FOOTPRINT, UpdateSeverity::WARNING, -1,
                                     TrF( "{0} cannot be added: {1}", { nf.reference, err } ) } );
            ++cnt.warnings;
            continue;
        }

        m.box = footprintRoom( text );
        nf.libText = std::move( text );
        UpdateLine& line = aPlan.lines[(size_t) m.line];
        line.kind = UpdateKind::ADD_FOOTPRINT;
        line.severity = UpdateSeverity::ACTION;
        line.text = TrF( "Add {0} (footprint {1}).", { nf.reference, nf.fpid } );
        ++cnt.footprintsAdded;
        --cnt.missingFootprints;
        ++cnt.changes;

        for( const NewFootprint::PadNet& pn : nf.pads )
        {
            if( pn.net.empty() )
                continue;

            if( std::find( aPlan.removedNets.begin(), aPlan.removedNets.end(), pn.net ) != aPlan.removedNets.end() )
            {
                keep.insert( pn.net );
            }
            else if( !known.count( pn.net ) )
            {
                known.insert( pn.net );
                aPlan.addedNets.push_back( pn.net );
                ++cnt.netsAdded;
                ++cnt.changes;
                aPlan.lines.push_back( { UpdateKind::NET_ADD, UpdateSeverity::ACTION, -1,
                                         TrF( "Add net {0}.", { shown( pn.net ) } ) } );
            }
        }
    }

    layOutNewFootprints( aPlan, aBoard );

    if( keep.empty() )
        return;

    // nets the added footprints use are not removed after all
    std::set<std::string> dropText;

    for( const std::string& name : keep )
    {
        aPlan.removedNets.erase( std::remove( aPlan.removedNets.begin(), aPlan.removedNets.end(), name ),
                                 aPlan.removedNets.end() );
        dropText.insert( TrF( "Remove unused net {0}.", { shown( name ) } ) );
        --cnt.netsRemoved;
        --cnt.changes;
    }

    std::vector<int>        newIndex( aPlan.lines.size(), -1 );
    std::vector<UpdateLine> lines;

    for( size_t i = 0; i < aPlan.lines.size(); ++i )
    {
        const UpdateLine& l = aPlan.lines[i];

        if( l.kind == UpdateKind::NET_REMOVE && dropText.count( l.text ) )
            continue;

        newIndex[i] = (int) lines.size();
        lines.push_back( l );
    }

    aPlan.lines = std::move( lines );

    for( PcbUpdate::MissingFootprint& m : aPlan.missing )
        m.line = m.line >= 0 ? newIndex[(size_t) m.line] : -1;
}


bool UpdatePcbFromSchematic( EditTarget& aTarget, const Schematic& aSch, std::string& aError )
{
    PcbUpdate plan;
    PlanPcbUpdate( aSch, aTarget.board, plan );
    return ApplyPcbUpdate( aTarget, plan, aError );
}

} // namespace kp
