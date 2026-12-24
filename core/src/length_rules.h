/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */

/*
 * Length limits per net class (YH2), kept as KiCad custom design rules in a block of the project's
 * .kicad_dru (rule_block.h), one rule per class:
 *
 *     (rule "Netloom HS length"
 *         (condition "A.NetClass == 'HS'")
 *         (constraint length (min 52mm) (max 53mm))
 *         (constraint skew (max 0.1mm) (within_diff_pairs))
 *         (constraint via_count (max 2)))
 *
 * KiCad takes the last rule that matches, so a class has either a skew limit between all of its nets or one
 * within each of its pairs, not both. Checked with KiCad 10 by tools/oracle/length_check.py --written.
 */

#ifndef NETLOOM_LENGTH_RULES_H
#define NETLOOM_LENGTH_RULES_H

#include <string>
#include <vector>

namespace kp
{

/// Limits of one net class.
struct LengthClass
{
    std::string netClass;
    double      min = 0.0;      ///< length of each net, mm, 0 = none
    double      max = 0.0;
    double      skew = 0.0;     ///< greatest difference in length, mm, 0 = none
    bool        inPairs = true; ///< between the two nets of a pair only, else to the longest net of the class
    int         vias = -1;      ///< most vias of each net, < 0 = none
};

/// The limits kept in the block of a .kicad_dru text (empty without one).
std::vector<LengthClass> ReadLengthRules( const std::string& aDru );

/// aDru with the block written anew for aClasses. Classes whose name cannot be quoted in a rule are left out
/// and named in aSkipped.
std::string WriteLengthRules( const std::string& aDru, const std::vector<LengthClass>& aClasses,
                              std::string* aSkipped = nullptr );

} // namespace kp

#endif
