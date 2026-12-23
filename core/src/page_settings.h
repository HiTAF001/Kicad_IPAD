/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Page settings: paper size and title block of a board or a schematic sheet, changed in the
 * file itself (KiCad's File > Page Settings).
 */
#ifndef NETLOOM_PAGE_SETTINGS_H
#define NETLOOM_PAGE_SETTINGS_H

#include "document.h"

#include <array>
#include <string>

namespace kp
{

struct PageSettings
{
    std::string                paper = "A4"; ///< KiCad's name, "User" = width x height
    double                     width = 297, height = 210; ///< mm as the page lies, only read for "User"
    bool                       portrait = false;
    std::string                title, date, revision, company;
    std::array<std::string, 9> comments;
};

/// The settings in a .kicad_pcb or .kicad_sch document.
PageSettings ReadPageSettings( const Document& aDoc );

/// "(paper ...)" for a new file.
std::string PaperText( const PageSettings& aPage );

/// Paper sizes to choose from, in KiCad's order. nullptr after the last.
const char* PaperName( int aIndex );

/// Is this a page KiCad accepts? Gives the reason otherwise.
bool CheckPage( const PageSettings& aPage, std::string& aError );

bool SamePage( const PageSettings& aLeft, const PageSettings& aRight );

/// Write what is different from the document; only inside an open step. False when nothing is.
bool WritePageSettings( Document& aDoc, const PageSettings& aPage );

/// What aFrom -> aTo changes, applied to aPage (one change for several sheets).
PageSettings WithChanges( PageSettings aPage, const PageSettings& aFrom, const PageSettings& aTo );

} // namespace kp

#endif
