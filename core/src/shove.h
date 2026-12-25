/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Push and shove (the basics) for the pencil router.
 *
 * Tracks of other nets that new copper would touch, or come closer to than their clearance, are
 * pushed aside instead of blocking the route. What moves is a "line": a run of connected
 * segments of one net, width and layer whose inner joints join exactly two segments with no pad
 * or via there. Its two ends stay where they are. The line walks around an octagonal hull of
 * each pushing segment or via (grown by both half widths and the clearance) and is then tidied
 * into horizontal, vertical and 45 degree runs where that stays clear. A pushed line pushes the
 * lines it now comes too close to in turn.
 *
 * Pads, vias, arc tracks, graphics, locked tracks and tuning patterns never move. When a line
 * would have to cross them, lose a connection, keep an end inside a hull or cross the pushing
 * copper, the shove fails and the router reports the conflicts as before.
 */
#ifndef NETLOOM_SHOVE_H
#define NETLOOM_SHOVE_H

#include "board.h"
#include "clearance.h"
#include "edit.h"
#include "geom.h"

#include <string>
#include <utility>
#include <vector>

namespace kp
{

/// A pushed line: the board tracks it replaces and its new segments (same net, layer, width).
struct ShovedLine
{
    std::vector<int>      tracks;
    std::vector<NewTrack> path;
};

struct ShoveResult
{
    bool                    ok = false; ///< nothing is in the way any more (lines may be empty)
    std::vector<ShovedLine> lines;
    std::string             message;    ///< why not, when !ok
};

/// Push other nets' tracks on aLayer clear of new copper of net aNet: aTracks (those on aLayer)
/// and aVias (through vias). aSkip: items the new copper attaches to; they are never pushed.
ShoveResult ShoveTracks( const Board& aBoard, const CopperIndex& aIndex, int aLayer, int aNet,
                         const std::vector<NewTrack>& aTracks, const std::vector<NewVia>& aVias,
                         const ClearanceRules& aClearance,
                         const std::vector<std::pair<ItemType, int>>& aSkip );

/// Octagonal hull of the segment aA-aB grown by aGrow: every point closer than aGrow to the
/// segment is inside. Counter-clockwise in a y-up frame, no repeated or collinear corners.
Path SegmentHull( const Pt& aA, const Pt& aB, double aGrow );

/// Replace the part of aLine inside the convex hull aHull by a path along the hull outline
/// (aForward: in the hull's corner order). False if an end of the line lies inside the hull.
bool WalkAround( Path& aLine, const Path& aHull, bool aForward );

} // namespace kp

#endif
