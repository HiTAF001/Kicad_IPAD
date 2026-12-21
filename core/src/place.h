/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Phase 8: boards from scratch. A new empty board in KiCad 10's format, board outlines on
 * Edge.Cuts, footprint library tables (fp-lib-table) and footprints placed from library files
 * (.kicad_mod). A placed footprint is the library text turned into a board item the way KiCad
 * writes one: library-only tokens dropped, the library id, position and fresh UUIDs added, pad
 * and text angles in the board frame, footprint zones in board coordinates (KiCad 8-10 files).
 * tools/oracle/place_check.py compares the result with pcbnew placing the same footprints.
 */
#ifndef NETLOOM_PLACE_H
#define NETLOOM_PLACE_H

#include "board.h"
#include "edit.h"

#include <string>
#include <utility>
#include <vector>

namespace kp
{

/// Text of a new, empty board (KiCad 10 format) with aCopperLayers copper layers (2..32, even).
std::string NewBoardText( int aCopperLayers );

/// One row of an fp-lib-table file.
struct FpLibRow
{
    std::string name, type, uri, options, descr;
};

std::vector<FpLibRow> ParseFpLibTable( const std::string& aText );

/// Expand ${VAR} and $(VAR) from aVars; unknown variables are left as they are.
std::string ExpandLibUri( const std::string& aUri, const std::vector<std::pair<std::string, std::string>>& aVars );

/// "Lib:Name" -> lib, name (lib empty when there is no nickname).
void SplitFpid( const std::string& aFpid, std::string& aLib, std::string& aName );

/// A footprint to place from its library file.
struct NewFootprint
{
    struct PadNet
    {
        std::string number;            ///< pad number ("1", "A3", ...)
        std::string net;               ///< net name, empty = no net
        int         code = -1;         ///< net number for files with a net table (-1 = look it up by name)
        std::string function, type;    ///< pin function / pin type, empty = none
    };

    std::string libText;               ///< contents of the .kicad_mod file
    std::string fpid;                  ///< "Lib:Name" written to the board; empty = the name in the file
    Pt          pos;
    double      angle = 0.0;           ///< degrees, counterclockwise as in KiCad
    std::string reference, value;      ///< empty = keep the library's
    std::vector<std::pair<std::string, std::string>> fields; ///< set or added (hidden on F.Fab)
    std::string path, sheetName, sheetFile;                   ///< symbol association, empty = none
    bool        setAttributes = false;                         ///< set the three flags below
    bool        dnp = false, excludeFromBom = false, excludeFromPosFiles = false;
    std::vector<PadNet> pads;
    bool        locked = false;                                ///< write "(locked yes)" on the footprint
    std::string uuidSeed;                                      ///< optional ScopedUuidSeed key
};

/// The footprint as a top-level board item for aBoard's file format, aNewline being the
/// file's line ending. False with aError when the text is not a footprint or the board's
/// format cannot take one.
bool FootprintItemText( const Board& aBoard, const NewFootprint& aFp, const std::string& aNewline,
                        std::string& aOut, std::string& aError );

/// Add footprints in one undo step.
bool AddFootprints( EditTarget& t, const std::vector<NewFootprint>& aFps, const std::string& aLabel,
                    std::string& aError );

/// Add a board outline on Edge.Cuts: two points give a rectangle, three or more a polygon.
bool AddBoardOutline( EditTarget& t, const std::vector<Pt>& aPoints, std::string& aError );

/// File line ending of a document ("\r\n" or "\n").
std::string DocumentNewline( const Document& aDoc );

} // namespace kp

#endif
