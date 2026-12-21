/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Board edits. Each operation rewrites only the affected top-level items of the document,
 * patching just the changed nodes inside them, and forms one undo step.
 */
#ifndef NETLOOM_EDIT_H
#define NETLOOM_EDIT_H

#include "board.h"
#include "document.h"
#include "mesh.h"

#include <string>
#include <vector>

namespace kp
{

struct ZoneFillResult;

struct EditTarget
{
    Document&               doc;
    const Board&            board;
    const std::vector<int>& docMap; ///< board parse index -> document item index
};

bool MoveFootprint( EditTarget& t, int aFootprint, double aDx, double aDy, std::string& aError );
bool RotateFootprint( EditTarget& t, int aFootprint, double aDegrees, std::string& aError );
bool DeleteItem( EditTarget& t, ItemType aType, int aIndex, std::string& aError );
/// Several fields in one undo step (e.g. reference and value).
bool SetFootprintFields( EditTarget& t, int aFp, const std::vector<std::pair<std::string, std::string>>& aFields,
                         std::string& err );
bool SetFootprintField( EditTarget& t, int aFootprint, const std::string& aField, const std::string& aValue,
                        std::string& aError );
bool SetTrackWidth( EditTarget& t, ItemType aType, int aIndex, double aWidth, std::string& aError );
bool SetViaSize( EditTarget& t, int aVia, double aSize, double aDrill, std::string& aError );

struct NewTrack
{
    Pt     start, end;
    double width = 0.25;
    int    layer = -1;
    int    net = 0;
};

struct NewVia
{
    Pt     pos;
    double size = 0.6;
    double drill = 0.3;
    int    layerA = -1; ///< -1 = outermost copper layers (through via)
    int    layerB = -1;
    int    net = 0;
};

/// Add tracks and vias in one undo step, written the way the file's KiCad version writes them.
/// aRemoveTracks: board tracks deleted in the same step (tracks pushed aside by the router).
bool AddItems( EditTarget& t, const std::vector<NewTrack>& aTracks, const std::vector<NewVia>& aVias,
               const std::string& aLabel, std::string& aError, const std::vector<int>& aRemoveTracks = {} );

/// Serialized forms (exposed for tests).
std::string TrackText( const Board& aBoard, const NewTrack& aTrack );
std::string ViaText( const Board& aBoard, const NewVia& aVia );

/// KiCad style number formatting (up to 6 decimals, no trailing zeros).
std::string FormatNumber( double aValue );

/// A new random (version 4) UUID, lower case with hyphens.
std::string NewUuid();

/// KiCad style quoted string.
std::string QuoteString( const std::string& aText );


/// One change to a (sub)layer of the board stackup (YH0 stackup editor); negative values and
/// setMaterial = false leave that value as it is.
struct StackupChange
{
    int         layer = -1;          ///< index in Board::stackup.layers, top to bottom
    int         sub = 0;             ///< sublayer of a dielectric ("addsublayer")
    double      thickness = -1.0;    ///< mm
    bool        setMaterial = false;
    std::string material;
    double      epsilonR = -1.0;
    double      lossTangent = -1.0;
};

/// Change the stackup in one undo step. A stackup in the file is patched in place (everything
/// else stays byte for byte); a board without one gets KiCad's default stackup with the
/// changes, written at the start of "(setup ...)". The board thickness in "(general ...)"
/// becomes the new total, as KiCad's stackup dialog does. aCopperFinish NULL = unchanged.
bool SetStackup( EditTarget& t, const std::vector<StackupChange>& aChanges, const std::string* aCopperFinish,
                 std::string& aError );

/// Writes new zone fills (FillZones) in place of the old ones, in one undo step: the filled
/// polygons of every zone, and the layers on which pads and vias with unused copper removed join
/// a zone. Everything else in the file stays byte for byte.
bool SetZoneFills( EditTarget& t, const ZoneFillResult& aFills, std::string& aError );

/// "(stackup ...)" in KiCad's file format: aIndent before "(stackup", aUnit per nesting level.
std::string FormatStackup( const Stackup& aStackup, const std::string& aIndent, const std::string& aUnit );

} // namespace kp

#endif
