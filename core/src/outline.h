/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Closed outlines from loose pieces: board edges and courtyards are drawn as separate lines
 * and arcs whose ends meet.
 */
#ifndef NETLOOM_OUTLINE_H
#define NETLOOM_OUTLINE_H

#include "board.h"

#include <vector>

namespace kp
{

/// The centre line of a shape as points; closed shapes end at their first point.
Path OutlinePiece( const Shape& aShape );

/// Joins pieces whose ends meet (within 0.02 mm) into closed polygons, without the repeated last
/// point. False when a piece stays open: it is left out and aGap gets one of its ends.
bool ChainOutlines( std::vector<Path> aPieces, std::vector<Path>& aClosed, Pt* aGap );

} // namespace kp

#endif
