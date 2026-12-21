/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Copper zone filling: computes the copper of every zone from its outline, the items around it
 * and the design rules, so that a board edited in Netloom can go to a fab without KiCad.
 *
 * Written from KiCad 10's behaviour (no KiCad code) and checked against its own filler, zone by
 * zone (tools/oracle/zone_fill_compare.py).
 */
#ifndef NETLOOM_ZONE_FILL_H
#define NETLOOM_ZONE_FILL_H

#include "board.h"
#include "drc.h"

#include <atomic>
#include <string>
#include <vector>

namespace kp
{

struct ZoneFillOptions
{
    int                      threads = 0;          ///< 0 = one per processor core
    const std::atomic<bool>* cancel = nullptr;     ///< set it to stop early
    std::atomic<int>*        done = nullptr;       ///< counts finished zone layers, for a progress bar
    std::atomic<int>*        total = nullptr;      ///< zone layers to do
};

/// The new copper of one zone on one layer.
struct ZoneLayerFill
{
    int               zone = -1;  ///< index in Board::zones
    int               layer = -1;
    std::vector<Path> polys;      ///< closed outlines without holes (joined by slits, as KiCad stores them)
    std::vector<char> islands;    ///< per outline: connected to no pad, but kept
};

/// A pad or via that has copper on a layer only where something connects to it (KiCad's "remove
/// unused layers"), and the inner layers where a zone does.
struct ZoneFlashing
{
    ItemType         type = ItemType::NONE; ///< PAD or VIA
    int              index = -1;
    std::vector<int> layers;                ///< copper layers joined to a zone, in stack order
};

struct ZoneFillResult
{
    std::vector<ZoneLayerFill> layers;   ///< every copper layer of every zone, empty fills too
    std::vector<ZoneFlashing>  flashing;
    int                        removedIslands = 0;
};

/// Fills all copper zones of the board. False when it was cancelled.
bool FillZones( const Board& aBoard, const DesignRules& aRules, const ZoneFillOptions& aOptions,
                ZoneFillResult& aResult );

} // namespace kp

#endif
