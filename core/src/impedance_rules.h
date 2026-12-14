/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */

/*
 * Target impedance per net class (YH0), kept as KiCad custom design rules.
 *
 * KiCad's net classes have one track width for every layer, but a controlled impedance needs
 * a width per layer. The targets become rules in the project's .kicad_dru, one per class and
 * copper layer, which KiCad's DRC and router both honour:
 *
 *     (rule "Netloom HS 50 ohm F.Cu"
 *         (layer "F.Cu")
 *         (condition "A.NetClass == 'HS'")
 *         (constraint track_width (min 0.31mm) (opt 0.33mm) (max 0.35mm)))
 *
 * min / max are the widths for the target impedance plus / minus the tolerance. A pair rule
 * ("... && A.inDiffPair('*')") follows the single-ended one and sets the pair's width and gap.
 * KiCad applies the last matching rule, so the block goes to the end of the file, where it
 * overrides general width rules above it (checked with KiCad 10, tools/oracle/zrules_check.py).
 *
 * Netloom keeps the targets in comment lines of the same block and rewrites only that block,
 * between its begin and end markers; the rest of the file stays byte for byte.
 */

#ifndef NETLOOM_IMPEDANCE_RULES_H
#define NETLOOM_IMPEDANCE_RULES_H

#include "stackup.h"

#include <string>
#include <vector>

namespace kp
{

/// Impedance target of one net class; 0 = none.
struct ImpedanceClass
{
    std::string netClass;
    double      z0 = 0.0;          ///< single-ended, ohm
    double      zDiff = 0.0;       ///< differential, ohm
    double      gap = 0.0;         ///< pair gap, mm (needed for zDiff)
    double      tolerance = 5.0;   ///< percent of the impedance, gives the min / max widths
};


/// The widths of one class on one copper layer; 0 where there is no target or no width
/// reaches it.
struct ImpedanceWidth
{
    std::string         layer;
    TraceGeometry::Kind kind = TraceGeometry::NONE;
    double              width = 0.0, widthMin = 0.0, widthMax = 0.0;
    double              pairWidth = 0.0, pairMin = 0.0, pairMax = 0.0;
};


/// Widths on every copper layer that has a reference plane, with the impedance sheet's closed
/// forms at 1 GHz (microstrip without solder mask outside, as KiCad's calculator; stripline
/// inside).
std::vector<ImpedanceWidth> ImpedanceWidths( const Stackup& aStackup, const ImpedanceClass& aClass );

/// The targets kept in the Netloom block of a .kicad_dru text (empty without a block).
std::vector<ImpedanceClass> ReadImpedanceRules( const std::string& aDru );

/// aDru with the Netloom block rewritten for aClasses: replaced where it was, appended at the
/// end when missing, removed when no class has a target. Classes whose name cannot be quoted
/// in a rule (contains ' or ") are left out and named in aSkipped.
std::string WriteImpedanceRules( const std::string& aDru, const Stackup& aStackup,
                                 const std::vector<ImpedanceClass>& aClasses, std::string* aSkipped = nullptr );

} // namespace kp

#endif
