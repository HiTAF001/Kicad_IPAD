/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * One-file projects (.netloom): a zip that holds the files of a KiCad project as they are, with a
 * small manifest in front. The zip of KiCad's "Archive Project" is read as well.
 */
#ifndef NETLOOM_ARCHIVE_H
#define NETLOOM_ARCHIVE_H

#include "gerber.h"

#include <string>
#include <vector>

namespace kp
{

/// The manifest's name in the zip.
extern const char* const PROJECT_MANIFEST;

/// Every file of a zip under its path, or an error: a damaged, encrypted or oversized archive and
/// one with paths outside its folder is refused as a whole, never read in part.
bool ReadArchive( const char* aData, size_t aLen, std::vector<FabInput>& aOut, std::string& aError );

/// The files as a zip, deflated where that helps. aDate is "YYYY-MM-DDThh:mm:ss".
bool WriteArchive( const std::vector<FabInput>& aFiles, const std::string& aDate, std::string& aOut, std::string& aError );

/// The project in a .netloom file or in a zip of a project folder: without the manifest, and without
/// the folder that everything lies in.
bool UnpackProject( const char* aData, size_t aLen, std::vector<FabInput>& aOut, std::string& aError );
bool PackProject( const std::vector<FabInput>& aFiles, const std::string& aDate, std::string& aOut, std::string& aError );

/// What KiCad would miss in these files or not find, in words for the user.
std::vector<std::string> CheckProject( const std::vector<FabInput>& aFiles );

} // namespace kp

#endif
