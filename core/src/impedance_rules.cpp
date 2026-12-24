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
#include "rule_block.h"

namespace kp
{

namespace
{

const RuleBlockMarks MARKS { "# Netloom impedance rules: begin", "# Netloom impedance rules: end", "# netloom-impedance " };
constexpr double     FREQ = 1e9;   // the impedance sheet's default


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


bool hasTarget( const ImpedanceClass& aClass )
{
    return aClass.z0 > 0.0 || ( aClass.zDiff > 0.0 && aClass.gap > 0.0 );
}


/// "(constraint track_width (min ..) (opt ..) (max ..))"; min / max left out when not reached.
std::string widthConstraint( double aOpt, double aMin, double aMax )
{
    std::string c = "(constraint track_width";

    if( aMin > 0.0 && aMin < aOpt )
        c += " (min " + RuleNumber( aMin ) + "mm)";

    c += " (opt " + RuleNumber( aOpt ) + "mm)";

    if( aMax > aOpt )
        c += " (max " + RuleNumber( aMax ) + "mm)";

    return c + ")";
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

    for( const RuleBlockEntry& e : ReadRuleBlock( aDru, MARKS ) )
    {
        ImpedanceClass c;
        c.netClass = e.netClass;
        c.z0 = e.Value( "z0", c.z0 );
        c.zDiff = e.Value( "zdiff", c.zDiff );
        c.gap = e.Value( "gap", c.gap );
        c.tolerance = e.Value( "tol", c.tolerance );
        out.push_back( c );
    }

    return out;
}


std::string WriteImpedanceRules( const std::string& aDru, const Stackup& aStackup,
                                 const std::vector<ImpedanceClass>& aClasses, std::string* aSkipped )
{
    const std::string nl = LineEnd( aDru );
    std::string       block;

    for( const ImpedanceClass& c : aClasses )
    {
        if( !hasTarget( c ) )
            continue;

        if( !RuleQuotable( c.netClass ) )
        {
            if( aSkipped )
                *aSkipped += ( aSkipped->empty() ? "" : ", " ) + c.netClass;

            continue;
        }

        block += MARKS.entry + "\"" + c.netClass + "\" z0=" + RuleNumber( c.z0 ) + " zdiff=" + RuleNumber( c.zDiff ) + " gap="
                 + RuleNumber( c.gap ) + " tol=" + RuleNumber( c.tolerance ) + nl;

        const std::vector<ImpedanceWidth> widths = ImpedanceWidths( aStackup, c );
        const std::string                 cond = "A.NetClass == '" + c.netClass + "'";

        for( const ImpedanceWidth& w : widths )
        {
            if( !( w.width > 0.0 ) )
                continue;

            block += "(rule \"Netloom " + c.netClass + " " + RuleNumber( c.z0 ) + " ohm " + w.layer + "\"" + nl;
            block += "\t(layer \"" + w.layer + "\")" + nl;
            block += "\t(condition \"" + cond + "\")" + nl;
            block += "\t" + widthConstraint( w.width, w.widthMin, w.widthMax ) + ")" + nl;
        }

        // after the single-ended rules: KiCad applies the last matching rule
        for( const ImpedanceWidth& w : widths )
        {
            if( !( w.pairWidth > 0.0 ) )
                continue;

            block += "(rule \"Netloom " + c.netClass + " " + RuleNumber( c.zDiff ) + " ohm pair " + w.layer + "\"" + nl;
            block += "\t(layer \"" + w.layer + "\")" + nl;
            block += "\t(condition \"" + cond + " && A.inDiffPair('*')\")" + nl;
            block += "\t" + widthConstraint( w.pairWidth, w.pairMin, w.pairMax ) + nl;
            block += "\t(constraint diff_pair_gap (opt " + RuleNumber( c.gap ) + "mm)))" + nl;
        }
    }

    return ReplaceRuleBlock( aDru, MARKS,
                             "# Written by Netloom from the net class impedance targets below; set them in Netloom," + nl
                             + "# edits between these markers are replaced." + nl, block );
}

} // namespace kp
