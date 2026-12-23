/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Bill of materials from the schematic, as KiCad's "sch export bom" lists it.
 */
#ifndef NETLOOM_SCH_BOM_H
#define NETLOOM_SCH_BOM_H

#include "schematic.h"

#include <string>
#include <utility>
#include <vector>

namespace kp
{

struct BomOptions
{
    bool group = true;       ///< one line for all equal parts; false = a line per part
    bool excludeDnp = false; ///< leave out the parts marked "do not populate"
    bool ranges = true;      ///< "R1-R7" for three or more in a row
};

struct BomLine
{
    std::vector<std::string> references; ///< in natural order; its size is the quantity
    std::vector<std::pair<int, int>> symbols; ///< per reference: sheet (Schematic::sheets), symbol on it
    std::string              value;
    std::string              footprint;  ///< with the library's name
    bool                     dnp = false;
    std::vector<std::string> fields;     ///< per Bom::fieldNames
};

struct Bom
{
    std::vector<std::string> fieldNames; ///< the user's own fields that hold something, e.g. "MPN"
    std::vector<BomLine>     lines;
    int                      parts = 0;       ///< all lines together
    int                      dnpParts = 0;    ///< marked "do not populate", also those left out
    int                      unannotated = 0; ///< parts whose reference still ends in "?"
    bool                     ranges = true;
};

/// Power symbols and what is excluded from the BOM (itself or by its sheet) are left out; the units
/// of a part count once.
Bom BuildSchematicBom( const Schematic& aSch, const BomOptions& aOptions );

/// "R1-R7,R9" for a line's references.
std::string BomReferences( const std::vector<std::string>& aReferences, bool aRanges );

/// The columns of KiCad's own CSV (Refs, Value, Footprint, Qty, DNP), then the user's fields.
std::string BomCsv( const Bom& aBom );

} // namespace kp

#endif
