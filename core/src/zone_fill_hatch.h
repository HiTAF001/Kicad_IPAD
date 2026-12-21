/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * The grid of hatched copper zones.
 */
#ifndef NETLOOM_ZONE_FILL_HATCH_H
#define NETLOOM_ZONE_FILL_HATCH_H

#include "copper_poly.h"

namespace kp
{

/// Cuts the holes of the zone's grid into its solid copper.
///  aFill:    the copper, already shrunk by half of the minimum width; it is grown again later
///  aOutline: the outline of the zone
///  aProtect: shapes that must not end up alone in the middle of a hole: thermal rings, cut out
///            items, solid vias. A hole round one of them stays copper.
NmPaths CutHatch( const NmPaths& aFill, const NmPaths& aOutline, const NmPaths& aProtect, const Zone& aZone );

} // namespace kp

#endif
