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

/// Board items as (type, index) pairs, as kp_board_pick reports them.
using ItemList = std::vector<std::pair<ItemType, int>>;

/// A selection edited together (KiCad's move / rotate / delete of a selection), one undo step.
/// A pad, or a footprint's text, graphic or zone, stands for its footprint; an item listed
/// twice counts once; a locked item refuses the whole edit.
bool MoveItems( EditTarget& t, const ItemList& aItems, double aDx, double aDy, std::string& aError );
/// Counter-clockwise on screen by aDegrees about aCentre; footprints also turn about their anchor.
bool RotateItems( EditTarget& t, const ItemList& aItems, const Pt& aCentre, double aDegrees, std::string& aError );
/// Flip items to the other side about aCentre (direction: 0 = left/right, 1 = top/bottom).
bool FlipItems( EditTarget& t, const ItemList& aItems, const Pt& aCentre, int aDirection, std::string& aError );
bool DeleteItems( EditTarget& t, const ItemList& aItems, std::string& aError );

/// What clipboard text holds (matches KP_CLIP_NONE / BOARD / FOOTPRINT / SCHEMATIC).
int ClipboardKind( const char* aText, size_t aLength );

/// Serialize selected board items into KiCad 10 clipboard text with (aX, aY) as origin.
bool CopyItems( const EditTarget& t, const ItemList& aItems, double aX, double aY, std::string& aOut,
                std::string& aError );

/// Paste clipboard text (KP_CLIP_BOARD or KP_CLIP_FOOTPRINT) with its origin at (aX, aY) in one
/// undo step. Returns the number of top-level items added (0 on failure). aFirst (optional) gets
/// the document index of the first pasted item.
int PasteItems( EditTarget& t, const char* aText, size_t aLength, double aX, double aY, int* aFirst,
                std::string& aError );

/// Flip a serialized "(footprint ...)" item about aCentre (direction: 0 = left/right, 1 = top/bottom).
bool FlipFootprintText( const Board& aBoard, const std::string& aBody, const Pt& aCentre, int aDirection,
                        std::string& aOut, std::string& aError );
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

struct NewArc
{
    Pt     start, mid, end;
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

/// The settings of a copper zone that the app can change (KiCad's zone dialog).
struct ZoneSettings
{
    int              net = 0;              ///< board net index (Board::nets), 0 = no net
    std::vector<int> layers;               ///< copper layer indices, at least one
    std::string      name;
    int              priority = 0;
    double           clearance = 0.5;      ///< mm
    double           minThickness = 0.25;  ///< mm
    PadConnection    padConnection = PadConnection::THERMAL;
    double           thermalGap = 0.5;
    double           thermalWidth = 0.5;
    Zone::Islands    islands = Zone::Islands::ALWAYS;
    double           islandAreaMin = 10.0; ///< mm2
    bool             hatch = false;
    double           hatchThickness = 1.0;
    double           hatchGap = 1.5;
    double           hatchAngle = 0.0;
    Zone::Smoothing  smoothing = Zone::Smoothing::NONE;
    double           smoothingRadius = 0.0;
};

/// Read the editable settings of a parsed copper zone.
ZoneSettings ZoneSettingsOf( const Zone& aZone );

/// Append a new copper zone with the given outline and settings in one undo step.
bool AddZone( EditTarget& t, const Path& aOutline, const ZoneSettings& aSettings, std::string& aError );

/// Patch a copper zone's properties in place in one undo step; clears fills when net or layers change.
bool SetZoneSettings( EditTarget& t, int aZone, const ZoneSettings& aSettings, std::string& aError );

/// Replace the outer outline polygon of a copper zone in one undo step, keeping cutouts and clearing fills.
bool SetZoneOutline( EditTarget& t, int aZone, const Path& aOutline, std::string& aError );

/// What a text is; the names KiCad gives a footprint's fields.
enum class TextRole : int
{
    BOARD = 0,     ///< free text of the board
    REFERENCE = 1,
    VALUE = 2,
    FIELD = 3,     ///< another field of the footprint (Datasheet, ...)
    FOOTPRINT = 4  ///< free text of the footprint
};

/// Properties of a board text or a footprint's text, as the file has them.
struct TextProps
{
    TextRole    role = TextRole::BOARD;
    std::string text;
    int         layer = -1;
    double      width = 1.0, height = 1.0; ///< of the letters, mm
    double      thickness = 0.0;           ///< mm; 0 = KiCad's for the size: 1/8 of it, bold 1/5
    double      angle = 0.0;               ///< degrees; of a footprint's text on the board, too
    HAlign      hAlign = HAlign::CENTER;
    VAlign      vAlign = VAlign::CENTER;
    bool        bold = false;
    bool        italic = false;
    bool        mirror = false;
    bool        knockout = false;
    bool        visible = true;            ///< only a footprint's texts can be hidden
};

/// Read a text's properties from the file. False for texts that are not items of their own (text
/// boxes, tables, dimensions).
bool TextPropsOf( const EditTarget& t, int aText, TextProps& aOut, std::string& aError );

/// Append a board text in one undo step.
bool AddText( EditTarget& t, const Pt& aPos, const TextProps& aProps, std::string& aError );

/// Patch what differs from a text's present properties, in one undo step. The role stays.
bool SetText( EditTarget& t, int aText, const TextProps& aProps, std::string& aError );

/// Editable properties of a graphic shape.
struct ShapeProps
{
    int    layer = -1;
    double width = 0.0;     ///< of the stroke, mm; 0 = none (filled shapes only)
    bool   filled = false;  ///< rectangles, circles and polygons
};

/// Read a graphic shape's properties from the file; false for the lines of dimensions and text boxes.
/// aFillable: whether it can be filled.
bool ShapePropsOf( const EditTarget& t, int aShape, ShapeProps& aOut, bool& aFillable, std::string& aError );

/// Append a graphic shape in one undo step. aPoints: SEGMENT start, end; RECT two corners; CIRCLE
/// centre and a point on it; ARC start, mid, end; POLY the corners.
bool AddShape( EditTarget& t, ShapeType aType, const std::vector<Pt>& aPoints, const ShapeProps& aProps,
               std::string& aError );

/// Patch what differs from a shape's present properties, in one undo step.
bool SetShape( EditTarget& t, int aShape, const ShapeProps& aProps, std::string& aError );

/// "(stackup ...)" in KiCad's file format: aIndent before "(stackup", aUnit per nesting level.
std::string FormatStackup( const Stackup& aStackup, const std::string& aIndent, const std::string& aUnit );

} // namespace kp

#endif
