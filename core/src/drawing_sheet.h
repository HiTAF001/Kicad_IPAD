/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Drawing sheets (.kicad_wks): the border and title block of a page. Every point is measured
 * from one of the four corners inside the margins, so one file fits all paper sizes; items can
 * repeat (ticks and letters along the border).
 */
#ifndef NETLOOM_DRAWING_SHEET_H
#define NETLOOM_DRAWING_SHEET_H

#include "schematic.h"

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace kp
{

enum class SheetCorner : unsigned char
{
    RIGHT_BOTTOM, ///< KiCad's default; distances go left and up
    RIGHT_TOP,
    LEFT_BOTTOM,
    LEFT_TOP
};

struct SheetPoint
{
    double      x = 0, y = 0; ///< mm, away from the corner into the page
    SheetCorner corner = SheetCorner::RIGHT_BOTTOM;
};

struct SheetItem
{
    enum Kind : unsigned char
    {
        LINE,
        RECT,
        TEXT,
        POLYGON,
        BITMAP
    };

    enum class Pages : unsigned char
    {
        ALL,
        FIRST_ONLY,
        NOT_FIRST
    };

    Kind        kind = LINE;
    Pages       pages = Pages::ALL;
    std::string name;
    SheetPoint  start, end;       ///< start is the position of texts, polygons and pictures
    double      lineWidth = 0;    ///< 0 = the sheet's own default
    int         repeat = 1;
    double      stepX = 0, stepY = 0;
    int         stepLabel = 1;    ///< repeated texts: added to the last letter or digit

    std::string text;
    SchTextAttr attr;             ///< size 0 = the sheet's own default
    double      angle = 0;        ///< degrees, texts and polygons
    double      maxWidth = 0, maxHeight = 0; ///< texts: narrower / lower letters when longer

    std::vector<Path> polygons;   ///< around start, before turning
    StoredImage       image;      ///< start is its centre
};

struct DrawingSheet
{
    double left = 10, right = 10, top = 10, bottom = 10; ///< margins, mm
    double textSizeX = 1.5, textSizeY = 1.5;
    double lineWidth = 0.15, textWidth = 0.15;
    std::vector<SheetItem> items;

    /// Place of repetition aStep of a point on a page.
    Pt Place( const SheetPoint& aPoint, const SheetItem& aItem, int aStep, double aPageW, double aPageH ) const;

    /// Is repetition aStep drawn? KiCad leaves out those that begin or end outside the margins.
    bool Drawn( const SheetItem& aItem, int aStep, double aPageW, double aPageH ) const;
};

/// Text of repetition aStep ("1" -> "2", "A" -> "B").
std::string SheetLabel( const std::string& aText, int aStep );

/// Read a .kicad_wks file (all versions). Throws ParseError.
DrawingSheet ParseDrawingSheet( const char* aData, size_t aLen );

/// What a page takes from the project file.
struct ProjectPage
{
    std::shared_ptr<const DrawingSheet> sheet;    ///< null = KiCad's default sheet
    std::string                         fileName; ///< the project's setting, "" = default
    std::string                         note;     ///< why a set drawing sheet is not used
    std::string                         name;     ///< of the project
    std::map<std::string, std::string>  variables; ///< the project's text variables
};

/// Is this a .kicad_pro or .kicad_wks file?
bool ProjectPageFile( const std::string& aName );

/// Drawing sheet and text variables for the design file aOwner, from the .kicad_pro and
/// .kicad_wks files among aFiles. aSection: "schematic" or "pcbnew".
ProjectPage ReadProjectPage( const std::vector<SchFile>& aFiles, const std::string& aOwner, const char* aSection );

} // namespace kp

#endif
