/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * PDF output of schematics and board layers: line drawings (not pictures), searchable text,
 * true to scale.
 */
#ifndef NETLOOM_PDF_H
#define NETLOOM_PDF_H

#include "board.h"
#include "schematic.h"

#include <string>
#include <vector>

namespace kp
{

struct PdfOptions
{
    std::string title;           ///< document title; empty = the title block's, else the file name
    std::string date;            ///< ISO 8601 creation date, may be empty
    std::string version;         ///< Netloom version written into the file
    bool        color = true;    ///< false: black on white
    bool        frame = true;    ///< border and title block
    bool        frameLines = true; ///< false: boards only, KiCad's place on the page without the border

    // schematics
    int sheet = -1;              ///< one sheet only (index), -1 = all

    // boards
    enum class Holes
    {
        NONE,   ///< pads and vias stay solid
        MARKS,  ///< small white dots that guide a hand drill
        ACTUAL  ///< white holes in their real size
    };

    Holes       holes = Holes::ACTUAL;
    bool        mirror = false;   ///< left-right, e.g. for toner transfer
    bool        negative = false; ///< light copper on a black board area
    double      scale = 1.0;      ///< 0 = as large as the page allows
    std::string paper = "A4";     ///< without a frame: page size, the board is centred on it
};

/// Every sheet on a page of its own, with bookmarks and links into the sub-sheets.
std::string SchematicPdf( const Schematic& aSch, const PdfOptions& aOptions );

struct BoardPdfPage
{
    std::vector<int> layers;         ///< painted in this order
    bool             mirror = false; ///< turns PdfOptions::mirror around for this page
};

/// One page per aPages entry. With a frame the
/// board sits on its own page as in KiCad; without one it is centred on aOptions.paper, on a
/// larger page when it does not fit (aNotes says so). Throws std::runtime_error when there is
/// nothing to draw.
std::string BoardPdf( const Board& aBoard, const std::string& aName, const std::vector<BoardPdfPage>& aPages,
                      const PdfOptions& aOptions, std::vector<std::string>& aNotes );

} // namespace kp

#endif
