/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */

/*
 * The clearance two pieces of copper of different nets keep, as KiCad 10 works it out from the
 * net classes, the board's minimum and what pads, footprints and zones ask for themselves. The
 * design rule check, the pencil and the push-aside router share it. (Clearance rules of a
 * .kicad_dru are not applied; the check says so.)
 */

#ifndef NETLOOM_CLEARANCE_H
#define NETLOOM_CLEARANCE_H

#include "board.h"
#include "drc.h"
#include "geom.h"

#include <vector>

namespace kp
{

class ClearanceRules
{
public:
    /// The same distance everywhere.
    explicit ClearanceRules( double aFixed );

    /// Both have to outlive it.
    ClearanceRules( const Board& aBoard, const DesignRules& aRules );

    double Between( const CuShape& aA, const CuShape& aB ) const;

    /// Between tracks and vias, which ask for nothing themselves.
    double BetweenNets( int aA, int aB ) const;

    /// The other net of a differential pair (0 = the net is of none).
    int PartnerOf( int aNet ) const
    {
        return aNet > 0 && aNet < (int) m_partner.size() ? m_partner[(size_t) aNet] : 0;
    }

    /// No two items keep more than this.
    double Largest() const { return m_largest; }

    /// A pad's own clearance, else its footprint's; it replaces the others. 0 = none.
    double OverrideOf( const CuShape& aShape ) const;

private:
    double zoneOf( const CuShape& aShape ) const;

    const Board*       m_board = nullptr;
    const DesignRules* m_rules = nullptr;
    std::vector<int>   m_partner; ///< per net: the other net of its pair (0 = none)
    double             m_largest = 0.0;
};

} // namespace kp

#endif
