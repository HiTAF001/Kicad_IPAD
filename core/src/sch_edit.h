/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Schematic edits. Each operation works on the file (screen) of one sheet instance, as KiCad
 * does (a file used by several sheets changes for all of them), rewrites only the affected
 * top-level items, patching just the changed nodes inside them, and forms one undo step.
 * New items are written the way the file's KiCad version writes them. Junctions follow
 * KiCad's rule (three or more directions meet) at the points an edit touches.
 */
#ifndef NETLOOM_SCH_EDIT_H
#define NETLOOM_SCH_EDIT_H

#include "mesh.h"
#include "sch_document.h"

#include <string>
#include <vector>

namespace kp
{

/// KiCad's default schematic grid, 50 mil.
constexpr double SCH_GRID = 1.27;

struct SchEditTarget
{
    SchDocument&     doc;
    const Schematic& sch;   ///< built from the document's current state
    int              sheet; ///< index into sch.sheets
};

/// An item of the sheet as picking reports it (SCH_PIN: flat pin index, SCH_NOTE: flat note
/// index, SCH_SHEET_PIN: flat sheet pin index).
struct SchItemRef
{
    ItemType type = ItemType::NONE;
    int      index = -1;
};

enum class SchLabelKind : int { LOCAL = 0, GLOBAL = 1, HIERARCHICAL = 2 };

/// Move items. With aDrag, wire ends on the moving connection points (pins, sheet pins,
/// labels, junctions, ends of moved wires) follow, and a horizontal or vertical wire that
/// would turn slanted gets a bend instead.
bool SchMoveItems( SchEditTarget& t, const std::vector<SchItemRef>& aItems, double aDx, double aDy, bool aDrag,
                   std::string& aError );

/// Turn a symbol or label by 90 degrees counter-clockwise about its anchor (KiCad's R).
bool SchRotateItem( SchEditTarget& t, const SchItemRef& aItem, std::string& aError );

/// Rotate several symbols/labels by 90 degrees counter-clockwise together about the half-grid
/// point nearest the centre of their bounding box (KiCad's R on a selection).
bool SchRotateItems( SchEditTarget& t, const std::vector<SchItemRef>& aItems, std::string& aError );

/// Mirror a symbol or label: aMirrorX flips top and bottom (KiCad's X), else left and right (Y).
bool SchMirrorItem( SchEditTarget& t, const SchItemRef& aItem, bool aMirrorX, std::string& aError );

/// Mirror several symbols/labels together about the half-grid point nearest the centre of their
/// bounding box (KiCad's M on a selection).
bool SchMirrorItems( SchEditTarget& t, const std::vector<SchItemRef>& aItems, bool aMirrorX, std::string& aError );

/// Copy schematic items of the open sheet as KiCad 10 clipboard text (no header, optional
/// lib_symbols, items shifted by (-aX, -aY) after rounding to the 1.27 mm grid). A pin stands
/// for its symbol and a sheet pin for its sheet.
bool SchCopyItems( SchEditTarget& t, const std::vector<SchItemRef>& aItems, double aX, double aY, std::string& aOut,
                   std::string& aError );

/// Paste schematic clipboard text (from Netloom or KiCad) with its origin at (aX, aY) rounded to
/// the 1.27 mm grid, as KiCad's plain Paste with automatic annotation. Returns the number of
/// top-level items added (0 on failure, message in aError); aFirst (may be null) receives the
/// document index of the first pasted item, for kp_board_items_since.
int SchPasteItems( SchEditTarget& t, const char* aText, size_t aLength, double aX, double aY, int* aFirst,
                   std::string& aError, const char* aUndoLabel = nullptr );

bool SchDeleteItems( SchEditTarget& t, const std::vector<SchItemRef>& aItems, std::string& aError );

/// Set an existing field of a symbol. "Reference" sets the reference of the symbol on this
/// sheet (its instance data too).
bool SchSetField( SchEditTarget& t, int aSymbol, const std::string& aName, const std::string& aValue,
                  std::string& aError );

bool SchSetLabelText( SchEditTarget& t, int aLabel, const std::string& aText, std::string& aError );

/// Add a wire (or bus) polyline. Wires the new ends land on are split, and junctions are
/// added where three or more connections meet.
bool SchAddWire( SchEditTarget& t, const std::vector<Pt>& aPoints, bool aBus, std::string& aError );

/// aAngle: 0 = text to the right of the anchor, 90 = up, 180 = left, 270 = down.
bool SchAddLabel( SchEditTarget& t, const Pt& aPos, const std::string& aText, SchLabelKind aKind, int aAngle,
                  std::string& aError );
bool SchAddNoConnect( SchEditTarget& t, const Pt& aPos, std::string& aError );

/// A symbol to be placed from a library.
struct NewSymbol
{
    std::string library;   ///< the library's name in KiCad ("Device"), may be empty
    std::string text;      ///< the symbol as a library of its own (SymbolLibrary::Single)
    int         unit = 1;
    Pt          pos;
    int         angle = 0; ///< 0, 90, 180 or 270 degrees, counterclockwise
    std::string reference; ///< "U3"; empty = the next free number
    std::string value;     ///< empty = the library's
    std::string footprint; ///< empty = the library's
    bool        findPlace = false; ///< pos is only a wish: the free place nearest to it is taken
};

/// Place a symbol. The sheet keeps a copy of the library symbol like KiCad does (KiCad 8 and
/// later files). A wire running through exactly two of its pins is cut between them, and
/// junctions are added where the pins need them. aPlaced: the reference it got.
bool SchAddSymbol( SchEditTarget& t, const NewSymbol& aSymbol, std::string& aError, std::string* aPlaced = nullptr );
bool SchAddJunction( SchEditTarget& t, const Pt& aPos, std::string& aError );

// ---- buses

/// The slanted piece between a bus and a wire: aSize goes from aPos to its other end.
bool SchAddBusEntry( SchEditTarget& t, const Pt& aPos, const Pt& aSize, std::string& aError );

/// The nets a bus line carries, by the labels and sheet pins on it (none: it has no name on this sheet).
std::vector<std::string> SchBusNets( const Schematic& aSch, int aSheet, int aLine );

/// Take nets out of a bus (KiCad's Unfold from Bus), side by side: for each an entry at a free place of the
/// bus near aPos, a short wire and its label. aSide: signs of the directions the entries go to; the wires of
/// a horizontal bus go up or down, those of a vertical one to the left or right.
bool SchUnfoldBus( SchEditTarget& t, int aLine, const Pt& aPos, const std::vector<std::string>& aNets, const Pt& aSide,
                   std::string& aError );

// ---- sub-sheets

struct NewSheet
{
    Pt          pos, size;
    std::string name;
    std::string file; ///< a file of the project to use again; empty = a new, empty one
};

/// Add a sub-sheet (KiCad 8 and later files). A new file joins the document in the same undo step, named
/// after the sheet; aFile (may be null) receives its name.
bool SchAddSheet( SchEditTarget& t, const NewSheet& aSheet, std::string& aError, std::string* aFile = nullptr );
bool SchSetSheetName( SchEditTarget& t, int aSheet, const std::string& aName, std::string& aError );

/// Hierarchical labels inside a sub-sheet that have no pin on its box yet. aNode: the open sheet.
int SchMissingSheetPins( const Schematic& aSch, int aNode, int aSheet );

/// Give each of them a pin: outputs on the right side, the others on the left. The box grows downwards when
/// it has no room.
bool SchImportSheetPins( SchEditTarget& t, int aSheet, int* aAdded, std::string& aError );

/// Direction of a global or hierarchical label.
bool SchSetLabelShape( SchEditTarget& t, int aLabel, LabelShape aShape, std::string& aError );

/// Number the symbols of the whole schematic like KiCad's Annotate Schematic. aOrder: 0 = by X
/// position (KiCad's default), 1 = by Y; aReset: false keeps existing references, true renumbers
/// all. aChanged (may be null) receives how many references changed.
bool SchAnnotate( SchEditTarget& t, int aOrder, bool aReset, int* aChanged, std::string& aError );

/// What an end of a routed wire attaches to.
enum class SchAnchor : int { NONE = 0, PIN = 1, WIRE_END = 2, WIRE = 3, LABEL = 4, JUNCTION = 5, SHEET_PIN = 6,
                             BUS_ENTRY = 7 };

struct SchRoute
{
    std::vector<Pt> points; ///< empty if the stroke gives no wire
    SchAnchor       start = SchAnchor::NONE;
    SchAnchor       end = SchAnchor::NONE;
};

/// A pencil stroke as a wire: the ends snap to the nearest connection point within
/// aSnapRadius (else to the grid), and the path between them is orthogonal, follows the
/// stroke and has at most two bends. No document change.
SchRoute SchRouteStroke( const Schematic& aSch, int aSheet, const std::vector<Pt>& aStroke, double aGrid,
                         double aSnapRadius );

/// One point snapped as a wire end would be: the nearest connection point within aSnapRadius,
/// else a grid point on a nearby wire, else the grid. The result has one point (none if the
/// sheet is not valid) and its kind in start.
SchRoute SchSnapPoint( const Schematic& aSch, int aSheet, const Pt& aPoint, double aGrid, double aSnapRadius );

} // namespace kp

#endif
