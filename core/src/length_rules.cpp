/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */

#include "length_rules.h"

#include "rule_block.h"

#include <algorithm>

namespace kp
{

namespace
{

const RuleBlockMarks MARKS { "# Netloom length rules: begin", "# Netloom length rules: end", "# netloom-length " };


bool hasLimit( const LengthClass& c )
{
    return c.min > 0.0 || c.max > 0.0 || c.skew > 0.0 || c.vias >= 0;
}

} // namespace


std::vector<LengthClass> ReadLengthRules( const std::string& aDru )
{
    std::vector<LengthClass> out;

    for( const RuleBlockEntry& e : ReadRuleBlock( aDru, MARKS ) )
    {
        LengthClass c;
        c.netClass = e.netClass;
        c.min = std::max( 0.0, e.Value( "min", 0.0 ) );
        c.max = std::max( 0.0, e.Value( "max", 0.0 ) );
        c.skew = std::max( 0.0, e.Value( "skew", 0.0 ) );
        c.inPairs = e.Value( "pairs", 1.0 ) != 0.0;
        c.vias = (int) std::clamp( e.Value( "vias", -1.0 ), -1.0, 1e6 );
        out.push_back( c );
    }

    return out;
}


std::string WriteLengthRules( const std::string& aDru, const std::vector<LengthClass>& aClasses, std::string* aSkipped )
{
    const std::string nl = LineEnd( aDru );
    std::string       rules;

    for( const LengthClass& c : aClasses )
    {
        if( !hasLimit( c ) )
            continue;

        if( !RuleQuotable( c.netClass ) )
        {
            if( aSkipped )
                *aSkipped += ( aSkipped->empty() ? "" : ", " ) + c.netClass;

            continue;
        }

        rules += MARKS.entry + "\"" + c.netClass + "\" min=" + RuleNumber( c.min ) + " max=" + RuleNumber( c.max )
                 + " skew=" + RuleNumber( c.skew ) + " pairs=" + ( c.inPairs ? "1" : "0" ) + " vias=" + std::to_string( c.vias ) + nl;
        rules += "(rule \"Netloom " + c.netClass + " length\"" + nl + "\t(condition \"A.NetClass == '" + c.netClass + "'\")";

        if( c.min > 0.0 || c.max > 0.0 )
        {
            rules += nl + "\t(constraint length" + ( c.min > 0.0 ? " (min " + RuleNumber( c.min ) + "mm)" : "" )
                     + ( c.max > 0.0 ? " (max " + RuleNumber( c.max ) + "mm)" : "" ) + ")";
        }

        if( c.skew > 0.0 )
            rules += nl + "\t(constraint skew (max " + RuleNumber( c.skew ) + "mm)" + ( c.inPairs ? " (within_diff_pairs)" : "" ) + ")";

        if( c.vias >= 0 )
            rules += nl + "\t(constraint via_count (max " + std::to_string( c.vias ) + "))";

        rules += ")" + nl;
    }

    return ReplaceRuleBlock( aDru, MARKS,
                             "# Written by Netloom from the net class limits below; set them in Netloom, edits" + nl
                             + "# between these markers are replaced." + nl, rules );
}

} // namespace kp
