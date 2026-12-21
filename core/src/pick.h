/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Picking (what is under the finger), item descriptions and highlight ranges.
 */
#ifndef NETLOOM_PICK_H
#define NETLOOM_PICK_H

#include "board.h"
#include "mesh.h"

#include <string>
#include <vector>

namespace kp
{

struct PickHit
{
    ItemType type = ItemType::NONE;
    int      index = -1;
    int      footprint = -1;
    int      net = 0;
    int      layer = -1;
    int      priority = 99;   ///< lower = preferred
    int      layerOrder = 0;  ///< higher = closer to the viewer
    double   size = 0.0;      ///< smaller items first among equals
};

struct PickFilter
{
    const uint8_t* slotVisible = nullptr; ///< per mesh slot, may be null (= all visible)
    int            slotCount = 0;
    uint32_t       hiddenKinds = 0;       ///< bit per ItemKind
    bool           flipped = false;

    bool layerVisible( int aLayer ) const
    {
        if( aLayer < 0 )
            return false;

        if( !slotVisible || aLayer >= slotCount )
            return true;

        return slotVisible[aLayer] != 0;
    }

    bool kindVisible( ItemKind k ) const { return ( hiddenKinds & ( 1u << (unsigned) k ) ) == 0; }
};

/// Geometry helpers shared with the connectivity code.
bool   PadContains( const Pad& aPad, const Pt& aPoint, double aTolerance );
double PointSegmentDistance( const Pt& aPoint, const Pt& aA, const Pt& aB );
bool   PointInPolygon( const Pt& aPoint, const Path& aPolygon );

/// Items under aPoint (mm), best candidate first.
void Pick( const Board& aBoard, const Mesh& aMesh, const Pt& aPoint, double aTolerance,
           const PickFilter& aFilter, std::vector<PickHit>& aOut );

/// Centre of the nearest visible pad or via within aTolerance (for the measuring tool).
bool Snap( const Board& aBoard, const Pt& aPoint, double aTolerance, const PickFilter& aFilter,
           Pt& aOut );

/// "Title\nKey\tValue\n..." description of an item (UTF-8, Turkish).
std::string ItemInfo( const Board& aBoard, const Mesh& aMesh, ItemType aType, int aIndex );

/// Description of a net.
std::string NetInfo( const Board& aBoard, int aNet );

BBox ItemBounds( const Board& aBoard, const Mesh& aMesh, ItemType aType, int aIndex );

/// Items in a rectangle (KiCad's drag selection). aInside: only items entirely inside (dragging
/// left to right); else also those it touches (right to left): tracks, outlines and zone edges
/// that cross it. Footprints come whole (their pads, texts and graphics are not reported).
void PickRect( const Board& aBoard, const Mesh& aMesh, const BBox& aRect, bool aInside, const PickFilter& aFilter,
               std::vector<PickHit>& aOut );

/// The point a selection turns and flips about: a lone footprint's anchor, else the middle of
/// the selection's bounding box (KiCad's EDIT_TOOL). False for an empty selection.
bool SelectionCentre( const Board& aBoard, const Mesh& aMesh, const std::vector<std::pair<ItemType, int>>& aItems,
                      Pt& aOut );
BBox NetBounds( const Board& aBoard, int aNet );

/// Triangle ranges to highlight: one item (a footprint means all its children) or a whole net.
void HighlightRanges( const Board& aBoard, const Mesh& aMesh, ItemType aType, int aIndex,
                      bool aWholeNet, int aNet, std::vector<ItemRange>& aOut );

} // namespace kp

#endif
