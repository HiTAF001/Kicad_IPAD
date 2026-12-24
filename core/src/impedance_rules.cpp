/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */

#include "impedance_rules.h"
#include "impedance.h"
#include "sexpr.h"

#include <cstdio>
#include <cstdlib>

namespace kp
{

namespace
{

const std::string BEGIN = "# Netloom impedance rules: begin";
const std::string END = "# Netloom impedance rules: end";
const std::string TARGET = "# netloom-impedance ";
constexpr double  FREQ = 1e9;   // the impedance sheet's default


/// Up to 4 decimals, without trailing zeros.
std::string num( double aValue )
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


double singleWidth( const TraceGeometry& aG, double aZ )
{
    if( !( aZ > 0.0 ) )
        return 0.0;

    if( aG.kind == TraceGeometry::MICROSTRIP )
        return MicrostripWidth( aG.epsilonR, aG.h, aG.t, aZ, FREQ );

    if( aG.kind == TraceGeometry::STRIPLINE )
        return StriplineWidth( aG.epsilonR, aG.h, aG.t, aZ, aG.a, FREQ );

    return 0.0;
}


double pairWidth( const TraceGeometry& aG, double aZ, double aGap )
{
    if( !( aZ > 0.0 ) || !( aGap > 0.0 ) )
        return 0.0;

    if( aG.kind == TraceGeometry::MICROSTRIP )
        return CoupledMicrostripWidth( aG.epsilonR, aG.h, aG.t, aZ, aGap, FREQ );

    if( aG.kind == TraceGeometry::STRIPLINE )
        return CoupledStriplineWidth( aG.epsilonR, aG.h, aG.t, aZ, aGap, aG.a, FREQ );

    return 0.0;
}


bool quotable( const std::string& aName )
{
    return !aName.empty() && aName.find_first_of( "'\"\r\n" ) == std::string::npos;
}


bool hasTarget( const ImpedanceClass& aClass )
{
    return aClass.z0 > 0.0 || ( aClass.zDiff > 0.0 && aClass.gap > 0.0 );
}


/// "(constraint track_width (min ..) (opt ..) (max ..))"; min / max left out when not reached.
std::string widthConstraint( double aOpt, double aMin, double aMax )
{
    std::string c = "(constraint track_width";

    if( aMin > 0.0 && aMin < aOpt )
        c += " (min " + num( aMin ) + "mm)";

    c += " (opt " + num( aOpt ) + "mm)";

    if( aMax > aOpt )
        c += " (max " + num( aMax ) + "mm)";

    return c + ")";
}


/// [start, end) of the Netloom block in aText, end past its last line end; false without one.
bool findBlock( const std::string& aText, size_t& aStart, size_t& aEnd )
{
    size_t b = 0;

    while( ( b = aText.find( BEGIN, b ) ) != std::string::npos && b > 0 && aText[b - 1] != '\n' )
        b += BEGIN.size();

    if( b == std::string::npos )
        return false;

    size_t e = b;

    while( ( e = aText.find( END, e ) ) != std::string::npos && aText[e - 1] != '\n' )
        e += END.size();

    if( e == std::string::npos )
        return false;

    e = aText.find( '\n', e );
    aStart = b;
    aEnd = e == std::string::npos ? aText.size() : e + 1;
    return true;
}

} // namespace


std::vector<ImpedanceWidth> ImpedanceWidths( const Stackup& aStackup, const ImpedanceClass& aClass )
{
    std::vector<ImpedanceWidth> out;
    const double                tol = aClass.tolerance > 0.0 && aClass.tolerance < 50.0 ? aClass.tolerance / 100.0 : 0.0;

    for( const StackupLayer& l : aStackup.layers )
    {
        if( !l.isCopper() )
            continue;

        const TraceGeometry g = TraceGeometryFor( aStackup, l.name );
        ImpedanceWidth      w;
        w.layer = l.name;
        w.kind = g.kind;

        if( g.kind != TraceGeometry::NONE )
        {
            w.width = singleWidth( g, aClass.z0 );

            if( w.width > 0.0 && tol > 0.0 )
            {
                // a narrower trace has the higher impedance
                w.widthMin = singleWidth( g, aClass.z0 * ( 1.0 + tol ) );
                w.widthMax = singleWidth( g, aClass.z0 * ( 1.0 - tol ) );
            }

            w.pairWidth = pairWidth( g, aClass.zDiff, aClass.gap );

            if( w.pairWidth > 0.0 && tol > 0.0 )
            {
                w.pairMin = pairWidth( g, aClass.zDiff * ( 1.0 + tol ), aClass.gap );
                w.pairMax = pairWidth( g, aClass.zDiff * ( 1.0 - tol ), aClass.gap );
            }
        }

        out.push_back( w );
    }

    return out;
}


std::vector<ImpedanceClass> ReadImpedanceRules( const std::string& aDru )
{
    std::vector<ImpedanceClass> out;
    size_t                      start = 0, end = 0;

    if( !findBlock( aDru, start, end ) )
        return out;

    size_t pos = start;

    while( pos < end )
    {
        size_t eol = aDru.find( '\n', pos );

        if( eol == std::string::npos || eol > end )
            eol = end;

        std::string line = aDru.substr( pos, eol - pos );
        pos = eol + 1;

        if( !line.empty() && line.back() == '\r' )
            line.pop_back();

        if( line.compare( 0, TARGET.size(), TARGET ) != 0 )
            continue;

        // # netloom-impedance "<class>" z0=50 zdiff=90 gap=0.15 tol=5
        size_t q0 = line.find( '"', TARGET.size() );
        size_t q1 = q0 == std::string::npos ? q0 : line.find( '"', q0 + 1 );

        if( q1 == std::string::npos )
            continue;

        ImpedanceClass c;
        c.netClass = line.substr( q0 + 1, q1 - q0 - 1 );
        size_t p = q1 + 1;

        while( p < line.size() )
        {
            while( p < line.size() && line[p] == ' ' )
                p++;

            size_t sp = line.find( ' ', p );
            std::string kv = line.substr( p, sp == std::string::npos ? std::string::npos : sp - p );
            p = sp == std::string::npos ? line.size() : sp;
            size_t eq = kv.find( '=' );

            if( eq == std::string::npos )
                continue;

            const std::string key = kv.substr( 0, eq );
            const double      v = LimitNumber( std::strtod( kv.c_str() + eq + 1, nullptr ) );

            if( key == "z0" )
                c.z0 = v;
            else if( key == "zdiff" )
                c.zDiff = v;
            else if( key == "gap" )
                c.gap = v;
            else if( key == "tol" )
                c.tolerance = v;
        }

        if( quotable( c.netClass ) )
            out.push_back( c );
    }

    return out;
}


std::string WriteImpedanceRules( const std::string& aDru, const Stackup& aStackup,
                                 const std::vector<ImpedanceClass>& aClasses, std::string* aSkipped )
{
    const std::string nl = aDru.find( "\r\n" ) != std::string::npos ? "\r\n" : "\n";
    std::string       block;

    for( const ImpedanceClass& c : aClasses )
    {
        if( !hasTarget( c ) )
            continue;

        if( !quotable( c.netClass ) )
        {
            if( aSkipped )
                *aSkipped += ( aSkipped->empty() ? "" : ", " ) + c.netClass;

            continue;
        }

        block += TARGET + "\"" + c.netClass + "\" z0=" + num( c.z0 ) + " zdiff=" + num( c.zDiff ) + " gap="
                 + num( c.gap ) + " tol=" + num( c.tolerance ) + nl;

        const std::vector<ImpedanceWidth> widths = ImpedanceWidths( aStackup, c );
        const std::string                 cond = "A.NetClass == '" + c.netClass + "'";

        for( const ImpedanceWidth& w : widths )
        {
            if( !( w.width > 0.0 ) )
                continue;

            block += "(rule \"Netloom " + c.netClass + " " + num( c.z0 ) + " ohm " + w.layer + "\"" + nl;
            block += "\t(layer \"" + w.layer + "\")" + nl;
            block += "\t(condition \"" + cond + "\")" + nl;
            block += "\t" + widthConstraint( w.width, w.widthMin, w.widthMax ) + ")" + nl;
        }

        // after the single-ended rules: KiCad applies the last matching rule
        for( const ImpedanceWidth& w : widths )
        {
            if( !( w.pairWidth > 0.0 ) )
                continue;

            block += "(rule \"Netloom " + c.netClass + " " + num( c.zDiff ) + " ohm pair " + w.layer + "\"" + nl;
            block += "\t(layer \"" + w.layer + "\")" + nl;
            block += "\t(condition \"" + cond + " && A.inDiffPair('*')\")" + nl;
            block += "\t" + widthConstraint( w.pairWidth, w.pairMin, w.pairMax ) + nl;
            block += "\t(constraint diff_pair_gap (opt " + num( c.gap ) + "mm)))" + nl;
        }
    }

    if( !block.empty() )
    {
        block = BEGIN + nl
                + "# Written by Netloom from the net class impedance targets below; set them in Netloom,"
                + nl + "# edits between these markers are replaced." + nl + block + END + nl;
    }

    size_t start = 0, end = 0;

    if( findBlock( aDru, start, end ) )
        return aDru.substr( 0, start ) + block + aDru.substr( end );

    if( block.empty() )
        return aDru;

    if( aDru.find_first_not_of( " \t\r\n" ) == std::string::npos )
        return "(version 1)" + nl + block;

    std::string out = aDru;

    if( out.back() != '\n' )
        out += nl;

    return out + block;
}

} // namespace kp
