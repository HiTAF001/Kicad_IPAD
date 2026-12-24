/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */

/*
 * The routed length of a net as KiCad 10's length and skew rules count it (own code, checked
 * against kicad-cli by tools/oracle/length_check.py):
 *   - all tracks and arcs, branches included;
 *   - a line that ends in the middle of a pad, or anywhere on a via, counts straight from the
 *     edge to the middle of it;
 *   - a via counts with its height between the layers it joins (outer copper whole, inner copper
 *     half), one that joins nothing does not;
 *   - the pads' length inside the package ("pad to die length").
 */

#ifndef NETLOOM_NET_LENGTH_H
#define NETLOOM_NET_LENGTH_H

#include "board.h"

#include <vector>

namespace kp
{

struct NetLength
{
    double tracks = 0.0;    ///< mm
    double vias = 0.0;
    double padToDie = 0.0;
    int    viaCount = 0;

    double Total() const { return tracks + vias + padToDie; }
};

/// Items by their index in the board, all of one net.
struct NetItems
{
    std::vector<int> tracks, arcs, vias, pads;
};

/// Height of a via between two copper layers, mm.
double ViaHeight( const Board& aBoard, int aLayerA, int aLayerB );

/// aViaHeight: do vias count (a setting of the project, on by default).
NetLength RoutedLength( const Board& aBoard, const NetItems& aItems, bool aViaHeight = true );
NetLength RoutedLength( const Board& aBoard, int aNet, bool aViaHeight = true );

} // namespace kp

#endif
