/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */

#include "rule_block.h"

#include "sexpr.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace kp
{

namespace
{

/// [start, end) of the Netloom block in aText, end past its last line end; false without one.
bool findBlock( const std::string& aText, const RuleBlockMarks& aMarks, size_t& aStart, size_t& aEnd )
{
    size_t b = 0;

    while( ( b = aText.find( aMarks.begin, b ) ) != std::string::npos && b > 0 && aText[b - 1] != '\n' )
        b += aMarks.begin.size();

    if( b == std::string::npos )
        return false;

    size_t e = b;

    while( ( e = aText.find( aMarks.end, e ) ) != std::string::npos && aText[e - 1] != '\n' )
        e += aMarks.end.size();

    if( e == std::string::npos )
        return false;

    e = aText.find( '\n', e );
    aStart = b;
    aEnd = e == std::string::npos ? aText.size() : e + 1;
    return true;
}

} // namespace


std::string RuleNumber( double aValue )
{
    char buf[48];
    snprintf( buf, sizeof( buf ), "%.4f", aValue );
    std::string s( buf );

    while( !s.empty() && s.back() == '0' )
        s.pop_back();

    if( !s.empty() && s.back() == '.' )
        s.pop_back();

    return s.empty() || s == "-0" ? "0" : s;
}


bool RuleQuotable( const std::string& aName )
{
    return !aName.empty() && aName.find_first_of( "'\"\r\n" ) == std::string::npos;
}


std::string LineEnd( const std::string& aText )
{
    return aText.find( "\r\n" ) != std::string::npos ? "\r\n" : "\n";
}


std::vector<RuleBlockEntry> ReadRuleBlock( const std::string& aDru, const RuleBlockMarks& aMarks )
{
    std::vector<RuleBlockEntry> out;
    size_t                      start = 0, end = 0;

    if( !findBlock( aDru, aMarks, start, end ) )
        return out;

    for( size_t pos = start; pos < end; )
    {
        const size_t eol = std::min( aDru.find( '\n', pos ), end );
        std::string  line = aDru.substr( pos, eol - pos );
        pos = eol + 1;

        if( !line.empty() && line.back() == '\r' )
            line.pop_back();

        if( line.compare( 0, aMarks.entry.size(), aMarks.entry ) != 0 )
            continue;

        // <mark>"<class>" z0=50 zdiff=90 gap=0.15 tol=5
        const size_t q0 = line.find( '"', aMarks.entry.size() );
        const size_t q1 = q0 == std::string::npos ? q0 : line.find( '"', q0 + 1 );

        if( q1 == std::string::npos )
            continue;

        RuleBlockEntry e;
        e.netClass = line.substr( q0 + 1, q1 - q0 - 1 );

        for( size_t p = line.find_first_not_of( ' ', q1 + 1 ); p != std::string::npos; )
        {
            const size_t      space = line.find( ' ', p );
            const std::string kv = line.substr( p, space == std::string::npos ? space : space - p );
            const size_t      eq = kv.find( '=' );
            p = space == std::string::npos ? space : line.find_first_not_of( ' ', space );

            if( eq != std::string::npos )
                e.values[kv.substr( 0, eq )] = LimitNumber( std::strtod( kv.c_str() + eq + 1, nullptr ) );
        }

        if( RuleQuotable( e.netClass ) )
            out.push_back( e );
    }

    return out;
}


std::string ReplaceRuleBlock( const std::string& aDru, const RuleBlockMarks& aMarks, const std::string& aNote,
                              const std::string& aRules )
{
    const std::string nl = LineEnd( aDru );
    const std::string block = aRules.empty() ? "" : aMarks.begin + nl + aNote + aRules + aMarks.end + nl;
    size_t            start = 0, end = 0;

    if( findBlock( aDru, aMarks, start, end ) )
        return aDru.substr( 0, start ) + block + aDru.substr( end );

    if( block.empty() )
        return aDru;

    if( aDru.find_first_not_of( " \t\r\n" ) == std::string::npos )
        return "(version 1)" + nl + block;

    return aDru + ( aDru.back() == '\n' ? "" : nl ) + block;
}

} // namespace kp
