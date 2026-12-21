/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Netloom board text (docs/board-text.md): a strict text description of a finished board
 * (outline, nets, library footprints with pad nets, tracks, vias, copper zones) turned into a
 * KiCad 10 board without guessing. The reader accepts exactly the grammar of the document,
 * reads numbers as exact nanometres, checks the whole text before building anything and gives
 * the same file for the same text.
 */
#ifndef NETLOOM_BOARD_TEXT_H
#define NETLOOM_BOARD_TEXT_H

#include <functional>
#include <string>
#include <vector>

namespace kp
{

/// One finding of the reader or the converter.
struct BoardTextIssue
{
    enum Severity : int
    {
        ERROR = 0,   ///< nothing is created
        WARNING = 1, ///< the board is created; something looks wrong (e.g. outside the outline)
        NOTE = 2     ///< a default that was used, and similar information
    };

    Severity    severity = ERROR;
    int         line = 0;   ///< 1-based; 0 = not tied to a place in the text
    int         column = 0; ///< 1-based, in bytes
    std::string message;    ///< English, one line
};


/// The .kicad_mod text of library footprint aFpid ("Lib:Name"); false when the library does
/// not have it.
using FootprintSource = std::function<bool( const std::string& aFpid, std::string& aText )>;


struct BoardTextResult
{
    bool                        ok = false;  ///< no errors; boardText holds the board
    std::string                 boardText;   ///< the .kicad_pcb (KiCad 10 format)
    std::vector<BoardTextIssue> issues;      ///< errors first (in text order), then warnings, notes
    int                         footprints = 0;
    int                         nets = 0;
    int                         tracks = 0;
    int                         vias = 0;
    int                         zones = 0;
};


/// Convert board text into a KiCad board. Never throws; never returns a partial board.
BoardTextResult ConvertBoardText( const std::string& aText, const FootprintSource& aLibrary );

} // namespace kp

#endif
