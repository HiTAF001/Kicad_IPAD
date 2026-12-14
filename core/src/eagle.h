/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Autodesk Eagle files (6.0 and later, XML). They are converted to KiCad 10 text with the same
 * rules as KiCad's own Eagle importer (layer mapping, pad restring, text alignment, ...) and
 * then read by the KiCad parsers, so everything that works on KiCad files works on them too,
 * and the converted text can be saved as a KiCad file.
 */
#ifndef NETLOOM_EAGLE_H
#define NETLOOM_EAGLE_H

#include "schematic.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace kp
{

class Board;

enum class EagleKind : uint8_t
{
    NONE,      ///< not an Eagle XML file
    BOARD,     ///< .brd
    SCHEMATIC, ///< .sch
    LIBRARY    ///< .lbr
};

/// What kind of Eagle file this is, from a quick look at its start (no full parse).
EagleKind EagleFileKind( const char* aData, size_t aLen );

/// An Eagle board as .kicad_pcb text (KiCad 10). Problems that do not stop the conversion are
/// added to aWarnings. Throws ParseError when the file cannot be read.
std::string EagleBoardToKicad( const char* aData, size_t aLen, std::vector<std::string>& aWarnings );

/// Read an Eagle board: converted, then parsed like a KiCad board. Board::generator is
/// "eagle" and Board::generatorVersion the Eagle version that wrote the file.
void LoadEagleBoard( Board& aBoard, const char* aData, size_t aLen );

/// An Eagle schematic as KiCad 10 schematic files: one file for a single sheet, else a root
/// file with one sub-sheet per Eagle sheet. aBaseName (without extension) names the files.
/// The first entry is the root.
std::vector<SchFile> EagleSchematicToKicad( const char* aData, size_t aLen, const std::string& aBaseName,
                                            std::vector<std::string>& aWarnings );

/// Read an Eagle schematic (all its sheets) into aSch, nets included.
void LoadEagleSchematic( Schematic& aSch, const char* aData, size_t aLen, const std::string& aBaseName );

} // namespace kp

#endif
