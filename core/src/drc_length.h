/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */

/*
 * Length rules of the project (YH2): length, skew and via_count of a .kicad_dru, as KiCad 10
 * checks them. An item belongs to the last rule that matches it; the items of a rule are
 * measured net by net (net_length.h). Skew compares each net with the longest one of the rule,
 * or of its differential pair with (within_diff_pairs).
 */

#ifndef NETLOOM_DRC_LENGTH_H
#define NETLOOM_DRC_LENGTH_H

#include "custom_rules.h"
#include "drc.h"

#include <vector>

namespace kp
{

void CheckLengths( const Board& aBoard, const DesignRules& aRules, std::vector<DrcItem>& aOut );

/// The length that the rules ask of a net with a track on aLayer; false without such a rule.
bool LengthLimits( const Board& aBoard, const DesignRules& aRules, int aNet, int aLayer, RuleLimits& aLimits );

} // namespace kp

#endif
