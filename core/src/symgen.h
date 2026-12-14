/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Phase 9: schematic symbols from a pin list (number, name, electrical type, side), laid out
 * the way the KiCad library conventions ask: pins on a 100 mil grid with 100 mil long pins,
 * inputs left, outputs right, positive supplies on top, grounds at the bottom, power pins of
 * the same name stacked (one visible, the others hidden and passive). The result is a symbol
 * library (.kicad_sym, KiCad 9 format). Also the library helpers the app needs to add parts
 * to a project: a symbol put into an existing library, a row put into fp-lib-table /
 * sym-lib-table.
 */
#ifndef NETLOOM_SYMGEN_H
#define NETLOOM_SYMGEN_H

#include "fpgen.h"

#include <string>
#include <vector>

namespace kp
{

/// One pin as a datasheet lists it.
struct SymbolPin
{
    std::string number;
    std::string name;          ///< "~{OE}" style overbars; "~OE" and "/OE" are turned into that
    std::string type;          ///< KiCad electrical type (input, output, power_in, ...); empty = unspecified
    std::string side;          ///< left, right, top, bottom; empty = from the type and name
    std::string shape;         ///< line (default), inverted, clock, inverted_clock, ...
    bool        hidden = false;
};

struct SymbolSpec
{
    std::string            name;           ///< symbol name, e.g. 74HC595
    std::string            reference = "U";
    std::string            value;          ///< empty = the name
    std::string            footprint;      ///< "Lib:Footprint"
    std::string            datasheet, description, keywords, fpFilters;
    std::vector<SymbolPin> pins;
};

/// Read a symbol description (JSON, see docs/faz9-datasheet-kutuphane.md).
bool ParseSymbolSpec( const std::string& aJson, SymbolSpec& aSpec, std::string& aError );

/// A symbol library holding the one symbol. False with a translated message for an empty or
/// broken pin list (no pins, duplicate numbers, unknown side).
bool GenerateSymbol( const SymbolSpec& aSpec, GeneratedPart& aOut, std::string& aError );

/// aLibrary (a .kicad_sym file, empty = new library) with the symbols of aSymbols added;
/// symbols of the same name are replaced.
bool PutSymbolsInLibrary( const std::string& aLibrary, const std::string& aSymbols, std::string& aOut,
                          std::string& aError );

/// aTable (fp-lib-table or sym-lib-table text, empty = new table) with a KiCad library row
/// for aName -> aUri; an existing row of that name is replaced.
bool PutLibraryRow( const std::string& aTable, bool aSymbols, const std::string& aName, const std::string& aUri,
                    const std::string& aDescr, std::string& aOut, std::string& aError );

/// A name usable as a KiCad symbol / footprint name and file name ("/", ":" and the like -> "_").
std::string SafePartName( const std::string& aName );

} // namespace kp

#endif
