/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Bill of materials from the schematic (see sch_bom.h).
 */
#include "sch_bom.h"

#include "fab.h"

#include <algorithm>
#include <cctype>
#include <map>
#include <set>

namespace kp
{

namespace
{

struct Part
{
    std::string                        reference, value, footprint;
    std::pair<int, int>                symbol;
    bool                               dnp = false;
    std::map<std::string, std::string> fields;
};


std::string upperCase( std::string aText )
{
    for( char& c : aText )
        c = (char) std::toupper( (unsigned char) c );

    return aText;
}


/// A column of its own: not one of the standard fields (their names match without case, as in KiCad)
/// and not a field for the tools.
bool isOwnField( const std::string& aName )
{
    static const char* SKIP[] = { "REFERENCE", "VALUE", "FOOTPRINT", "DATASHEET", "DESCRIPTION", "COMPONENT CLASS", "DNP" };

    if( aName.empty() || aName.rfind( "ki_", 0 ) == 0 || aName.rfind( "Sim.", 0 ) == 0 )
        return false;

    const std::string upper = upperCase( aName );
    return std::none_of( std::begin( SKIP ), std::end( SKIP ), [&]( const char* s ) { return upper == s; } );
}


/// "R12" -> "R", 12; the number is -1 without one, or when it has no place in a range ("R01").
std::pair<std::string, long> splitReference( const std::string& aReference )
{
    size_t digits = aReference.size();

    while( digits > 0 && std::isdigit( (unsigned char) aReference[digits - 1] ) )
        --digits;

    if( digits == aReference.size() || aReference[digits] == '0' || aReference.size() - digits > 9 )
        return { aReference, -1 };

    return { aReference.substr( 0, digits ), std::stol( aReference.substr( digits ) ) };
}


/// A quoted cell; line breaks and tabs go, as in KiCad's export.
std::string cell( const std::string& aText )
{
    std::string out = "\"";

    for( char c : aText )
    {
        if( c == '"' )
            out += "\"\"";
        else if( c != '\n' && c != '\r' && c != '\t' )
            out += c;
    }

    return out + "\"";
}


/// The parts of the whole hierarchy, their units merged.
std::vector<Part> collectParts( const Schematic& aSch, int& aUnannotated )
{
    std::vector<Part>             parts;
    std::map<std::string, size_t> known; // reference -> part

    for( size_t sheet = 0; sheet < aSch.sheets.size(); ++sheet )
    {
        const SheetNode& node = aSch.sheets[sheet];

        if( node.screen < 0 || node.screen >= (int) aSch.screens.size() )
            continue;

        const SchScreen& screen = aSch.screens[(size_t) node.screen];

        for( size_t s = 0; s < screen.symbols.size(); ++s )
        {
            const SchSymbol&  sym = screen.symbols[s];
            const std::string ref = aSch.Reference( node, sym );

            if( ref.empty() || ref[0] == '#' || !aSch.IsInBom( node, sym ) )
                continue;

            Part*      part = nullptr;
            const bool open = ref.back() == '?'; // not known whether two "U?" are one part

            if( auto it = known.find( ref ); !open && it != known.end() )
            {
                part = &parts[it->second];
            }
            else
            {
                known[ref] = parts.size();
                parts.emplace_back();
                part = &parts.back();
                part->reference = ref;
                part->symbol = { (int) sheet, (int) s };
                aUnannotated += open;
            }

            part->dnp |= aSch.IsDnp( node, sym );

            for( const SchField& f : sym.fields )
            {
                const std::string text = SchematicResolveText( aSch, node, &sym, aSch.FieldValue( node, sym, f ) );

                // files before KiCad 10 write "~" for an empty text
                if( text.empty() || ( text == "~" && screen.version < 20250318 ) )
                    continue;

                if( f.name == "Value" && part->value.empty() )
                    part->value = text;
                else if( f.name == "Footprint" && part->footprint.empty() )
                    part->footprint = text;
                else if( isOwnField( f.name ) )
                    part->fields.emplace( f.name, text );
            }
        }
    }

    return parts;
}

} // namespace


Bom BuildSchematicBom( const Schematic& aSch, const BomOptions& aOptions )
{
    Bom               bom;
    std::vector<Part> parts = collectParts( aSch, bom.unannotated );

    bom.ranges = aOptions.ranges;
    bom.dnpParts = (int) std::count_if( parts.begin(), parts.end(), []( const Part& p ) { return p.dnp; } );

    if( aOptions.excludeDnp )
        parts.erase( std::remove_if( parts.begin(), parts.end(), []( const Part& p ) { return p.dnp; } ), parts.end() );

    std::stable_sort( parts.begin(), parts.end(),
                      []( const Part& a, const Part& b )
                      { return NaturalLess( upperCase( a.reference ), upperCase( b.reference ) ); } );

    std::set<std::string> names;

    for( const Part& p : parts )
    {
        for( const auto& field : p.fields )
            names.insert( field.first );
    }

    bom.fieldNames.assign( names.begin(), names.end() );
    bom.parts = (int) parts.size();

    std::map<std::vector<std::string>, size_t> lineOf; // everything but the reference -> line

    for( const Part& p : parts )
    {
        BomLine line;
        line.references = { p.reference };
        line.symbols = { p.symbol };
        line.value = p.value;
        line.footprint = p.footprint;
        line.dnp = p.dnp;

        for( const std::string& name : bom.fieldNames )
        {
            auto it = p.fields.find( name );
            line.fields.push_back( it == p.fields.end() ? std::string() : it->second );
        }

        if( aOptions.group )
        {
            std::vector<std::string> key = line.fields;
            key.push_back( line.value );
            key.push_back( line.footprint );
            key.push_back( line.dnp ? "1" : "" );

            auto [it, added] = lineOf.emplace( std::move( key ), bom.lines.size() );

            if( !added )
            {
                bom.lines[it->second].references.push_back( p.reference );
                bom.lines[it->second].symbols.push_back( p.symbol );
                continue;
            }
        }

        bom.lines.push_back( std::move( line ) );
    }

    return bom;
}


std::string BomReferences( const std::vector<std::string>& aReferences, bool aRanges )
{
    std::string out;

    for( size_t i = 0; i < aReferences.size(); )
    {
        const auto [prefix, number] = splitReference( aReferences[i] );
        size_t     run = 1;

        while( aRanges && number >= 0 && i + run < aReferences.size()
               && splitReference( aReferences[i + run] ) == std::make_pair( prefix, number + (long) run ) )
            ++run;

        if( run < 3 )
            run = 1;

        out += ( out.empty() ? "" : "," ) + aReferences[i];

        if( run > 1 )
            out += "-" + aReferences[i + run - 1];

        i += run;
    }

    return out;
}


std::string BomCsv( const Bom& aBom )
{
    std::string out = "\"Refs\",\"Value\",\"Footprint\",\"Qty\",\"DNP\"";

    for( const std::string& name : aBom.fieldNames )
        out += "," + cell( name );

    out += "\n";

    for( const BomLine& line : aBom.lines )
    {
        out += cell( BomReferences( line.references, aBom.ranges ) ) + "," + cell( line.value ) + "," + cell( line.footprint )
               + ",\"" + std::to_string( line.references.size() ) + "\"," + cell( line.dnp ? "DNP" : "" );

        for( const std::string& field : line.fields )
            out += "," + cell( field );

        out += "\n";
    }

    return out;
}

} // namespace kp
