/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */

/*
 * A block of rules that Netloom keeps in the project's .kicad_dru, between a begin and an end line. The
 * settings it was made from stand in it as comment lines, "<mark>"<net class>" key=value ...", and only the
 * block is written anew; the rest of the file stays byte for byte.
 */

#ifndef NETLOOM_RULE_BLOCK_H
#define NETLOOM_RULE_BLOCK_H

#include <map>
#include <string>
#include <vector>

namespace kp
{

/// The settings of one net class, from its comment line.
struct RuleBlockEntry
{
    std::string                   netClass;
    std::map<std::string, double> values;

    double Value( const std::string& aKey, double aMissing ) const
    {
        auto it = values.find( aKey );
        return it == values.end() ? aMissing : it->second;
    }
};

/// The lines a block stands between.
struct RuleBlockMarks
{
    std::string begin, end;
    std::string entry; ///< start of the comment lines with the settings
};

/// Up to 4 decimals, without trailing zeros.
std::string RuleNumber( double aValue );

/// Can the class be named in a rule?
bool RuleQuotable( const std::string& aName );

/// "\r\n" or "\n", as the text has them.
std::string LineEnd( const std::string& aText );

std::vector<RuleBlockEntry> ReadRuleBlock( const std::string& aDru, const RuleBlockMarks& aMarks );

/// aDru with the block's rules replaced by aRules (whole lines): where the block was, at the end when there
/// was none, removed when aRules is empty. aNote: comment lines under the begin line.
std::string ReplaceRuleBlock( const std::string& aDru, const RuleBlockMarks& aMarks, const std::string& aNote,
                              const std::string& aRules );

} // namespace kp

#endif
