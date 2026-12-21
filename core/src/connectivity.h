/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Copper connectivity: which pads, vias, tracks and zone fills of a net touch each other, and
 * the "airwires" (ratsnest) still needed to connect the separate islands of each net.
 */
#ifndef NETLOOM_CONNECTIVITY_H
#define NETLOOM_CONNECTIVITY_H

#include "board.h"

#include <vector>

namespace kp
{

struct Airwire
{
    Pt  a;
    Pt  b;
    int net = 0;
};

struct Connectivity
{
    std::vector<Airwire> airwires;
    int                  netsWithIslands = 0;
};

void ComputeConnectivity( const Board& aBoard, Connectivity& aOut );

/// Copper islands the way KiCad's net propagation sees them (clusters searched in
/// CSM_PROPAGATE mode): pads, vias, tracks and arcs that touch, whatever their net (also none),
/// except two pads of different nets; zones are left out. When KiCad commits a change it moves
/// the tracks and vias of an island to the net of its pads if all of them agree.
struct CopperIslands
{
    std::vector<int> pads, vias, tracks, arcs; ///< island of each item, -1 = none (not on copper)
    int              count = 0;
};

void ComputeCopperIslands( const Board& aBoard, CopperIslands& aOut );

/// Per zone: the pads of its net its fill touches (KiCad CONNECTIVITY_DATA::GetConnectedPads).
void ComputeZonePads( const Board& aBoard, std::vector<std::vector<int>>& aOut );

/// For new zone fills (aFills: by zone, instead of those of the board): which pieces reach no pad
/// with a net, directly or through other copper. aOrphan: one entry per polygon, in their order.
void ComputeOrphanFills( const Board& aBoard, const std::vector<std::vector<ZoneFill>>& aFills,
                         std::vector<char>& aOrphan );

} // namespace kp

#endif
