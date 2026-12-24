/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Differential pair routing: one stroke draws both tracks of a pair.
 *
 * The stroke begins at (or between) two pads, vias or track ends of a pair. It is cleaned as for
 * one track (route.h) and is then the middle of the pair: the two tracks run beside it with the
 * wanted gap, corners included. From the pads they first go straight out, then at 45 degrees
 * together. Beginning on track ends of another copper layer adds a via to each track, far enough
 * apart from each other. The stroke may end on the same pair's copper or anywhere.
 */
#ifndef NETLOOM_PAIR_ROUTE_H
#define NETLOOM_PAIR_ROUTE_H

#include "drc.h"
#include "route.h"

namespace kp
{

/// Both tracks of the pair the stroke begins (or ends) on, aRequest.width wide and aGap apart.
/// The result's net is the one whose copper is start and end, partner the other one. Of aRules (may be null)
/// is what the request leaves open for the net class: a width or gap of 0, a clearance below 0.
RouteResult RoutePair( const Board& aBoard, const CopperIndex& aIndex, const RouteRequest& aRequest, double aGap,
                       const DesignRules* aRules = nullptr );

/// The polyline at aDistance to the left (y down: to the right on the screen) of aLine with mitred
/// corners. False if a corner is too sharp or a segment too short for it.
bool OffsetLine( const Path& aLine, double aDistance, Path& aOut );

} // namespace kp

#endif
