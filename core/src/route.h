/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Pencil routing: turns a hand-drawn stroke into a clean track.
 *
 * The stroke is attached to the copper it starts and ends on (pad centre, via, track end or a
 * point along a track), simplified, and rebuilt from horizontal, vertical and 45 degree runs
 * fitted to the hand-drawn line. Sharp corners get 45 degree chamfers. Starting or ending on
 * a track of another copper layer adds a via there. The result is checked against the copper
 * of other nets so the preview can show shorts and clearance problems before committing. With
 * pushing on, other nets' tracks in the way are pushed aside first (shove.h).
 */
#ifndef NETLOOM_ROUTE_H
#define NETLOOM_ROUTE_H

#include "board.h"
#include "clearance.h"
#include "edit.h"
#include "geom.h"
#include "shove.h"

#include <functional>
#include <string>
#include <vector>

namespace kp
{

struct RouteRequest
{
    Path   stroke;              ///< raw pencil points, board mm
    int    layer = -1;          ///< copper layer to draw on
    double width = 0.25;        ///< track width; 0: that of the rules (ResolveSizes)
    double tolerance = 0.3;     ///< how far the clean track may stray from the stroke (mm)
    double snapRadius = 0.5;    ///< reach of the stroke ends when looking for copper (mm)
    double viaSize = 0.6;       ///< 0: size and drill of the rules
    double viaDrill = 0.3;
    double clearance = 0.2;     ///< for conflict marking and pushing; below 0: what the rules ask for
    bool   shove = false;       ///< push other nets' tracks in the way aside
};

enum class AnchorKind : uint8_t
{
    NONE,
    PAD,
    VIA,
    TRACK_END,
    TRACK_MID
};

struct Anchor
{
    AnchorKind kind = AnchorKind::NONE;
    ItemType   type = ItemType::NONE;
    int        index = -1;
    int        net = 0;
    int        layer = -1;
    Pt         pos;
    bool       needsVia = false; ///< the copper is on another layer: a via joins it
};

struct RouteConflict
{
    Pt   pos;
    int  net = 0;
    bool shorts = false; ///< overlaps (true) or only closer than the clearance (false)
};

struct RouteResult
{
    bool        ok = false;      ///< geometry was produced
    bool        blocked = false; ///< must not be committed (message says why)
    std::string message;
    int         net = 0;
    int         partner = 0;     ///< the other net of a pair drawn together (pair_route.h), 0 = one track
    double      width = 0.0;     ///< of its tracks, and between them (a pair)
    double      gap = 0.0;
    Anchor      start, end;
    std::vector<NewTrack>      tracks;
    std::vector<NewVia>        vias;
    std::vector<RouteConflict> conflicts;
    std::vector<ShovedLine>    shoved; ///< tracks pushed aside (replaced when committing)
    bool shorts = false;
    bool tooClose = false;
};

/// The design rules of a board, for what a request leaves open.
struct RouteRules
{
    const DesignRules&    design;
    const ClearanceRules& clearance;
};

RouteResult RoutePencil( const Board& aBoard, const CopperIndex& aIndex, const RouteRequest& aRequest,
                         const RouteRules& aRules );

// ---- what the pencil and the pair router (pair_route.h) share

/// An end of the path for a stroke: fixed = it has to be there, slack = how far beside it still is on the copper
struct FitEnd
{
    bool   fixed = false;
    Pt     pos;
    double slack = 0.0;
};

/// The clean path for a stroke: horizontal, vertical and 45 degree runs with chamfered corners.
/// aCount: other nets' copper a candidate touches and comes too close to. Fewer than 2 points: too short.
Path FitStroke( const Path& aStroke, double aTolerance, const FitEnd& aStart, const FitEnd& aEnd, double aWidth,
                const std::function<void( const Path&, int&, int& )>& aCount );

/// Copper to begin or end on; aOtherSidePad: a pad there is only on another layer.
Anchor FindAnchor( const Board& aBoard, const CopperIndex& aIndex, const Pt& aPos, int aLayer, double aReach,
                   bool& aOtherSidePad );

/// Fills in the sizes a request leaves open (0) as KiCad does: what the last .kicad_dru rule for the net and
/// layer asks for (its opt), else the net class, and at least the board's minimum. aGap: that of a pair
/// drawn together, nullptr = one track (as wide as a pair's if its net is of one).
void ResolveSizes( const Board& aBoard, const RouteRules& aRules, int aNet, RouteRequest& aRequest,
                   double* aGap = nullptr );

/// Where a track ends on a pad: the middle of its copper.
Pt PadCentre( const Board& aBoard, const Pad& aPad, int aLayer );

/// Fill conflicts, shorts, tooClose, blocked and the message from the result's tracks and vias.
/// aMoved: per board track, pushed aside. aPairGap: what the nets of a pair keep between them.
void MarkConflicts( const Board& aBoard, const CopperIndex& aIndex, const ClearanceRules& aClearance, double aPairGap,
                    const std::vector<char>& aMoved, const std::string& aShoveMessage, RouteResult& aResult );

/// Ramer-Douglas-Peucker simplification (indices of kept points, first and last included).
std::vector<size_t> SimplifyPath( const Path& aPts, double aTolerance );

} // namespace kp

#endif
