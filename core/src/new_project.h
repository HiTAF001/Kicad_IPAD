/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * A project from scratch, as KiCad's "New project" makes one: settings, an empty schematic and an
 * empty board. Work starts in the schematic; layers and outline of the board are chosen when it is
 * the board's turn (StartBoard).
 */
#ifndef NETLOOM_NEW_PROJECT_H
#define NETLOOM_NEW_PROJECT_H

#include "board.h"
#include "edit.h"
#include "gerber.h"
#include "schematic.h"

#include <string>
#include <vector>

namespace kp
{

/// A name that every file system takes, from what the user typed; aFallback when nothing is left.
std::string ProjectFileName( const std::string& aTyped, const std::string& aFallback );

/// <name>.kicad_pro, <name>.kicad_sch and <name>.kicad_pcb; aName comes from ProjectFileName.
std::vector<FabInput> NewProjectFiles( const std::string& aName );

/// An empty board for a project that has only its schematic, with the name KiCad looks for: that of the
/// .kicad_pro, else that of the root sheet aFiles[aRoot], in the same folder.
FabInput NewBoardFile( const std::vector<FabInput>& aFiles, int aRoot );

/// Nothing has been put on the board, or on any sheet, yet.
bool IsBlank( const Board& aBoard );
bool IsBlank( const Schematic& aSchematic );

/// The copper layers (2..32, even) and a rectangular outline (mm, in the middle of the page) for a board
/// that is still blank, in one undo step.
bool StartBoard( EditTarget& t, int aCopperLayers, double aWidth, double aHeight, std::string& aError );

} // namespace kp

#endif
