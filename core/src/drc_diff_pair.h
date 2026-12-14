/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */

/*
 * Differential pair DRC (YH1): pair gap and uncoupled length, as KiCad 10 checks them.
 */

#ifndef NETLOOM_DRC_DIFF_PAIR_H
#define NETLOOM_DRC_DIFF_PAIR_H

#include "drc.h"
#include "geom.h"

#include <vector>

namespace kp
{

/// Per board net: the other net of its differential pair (0 = not in a pair) and its polarity
/// (+1 positive, -1 negative, 0 none). A net is in a pair when its name ends in a pair mark
/// (+ / -, P / N, then optional digits and '_') and the net with the opposite mark exists.
void DiffPairNets( const Board& aBoard, std::vector<int>& aPartner, std::vector<int>* aPolarity = nullptr );

/// KiCad 10's differential pair checks: the gap of coupled segments (diff_pair_gap: net class
/// gap and .kicad_dru rules) and the uncoupled length (diff_pair_uncoupled rules).
/// aCopper: the DRC's copper index (anything between two segments breaks their coupling).
void CheckDiffPairs( const Board& aBoard, const DesignRules& aRules, const CopperIndex& aCopper,
                     std::vector<DrcItem>& aOut );

} // namespace kp

#endif
