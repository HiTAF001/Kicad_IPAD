/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Seyhan Labs
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Eagle schematic (.sch) to KiCad 10 schematic files (work in progress).
 */
#include "eagle.h"

#include "i18n.h"
#include "sexpr.h"

namespace kp
{

std::vector<SchFile> EagleSchematicToKicad( const char*, size_t, const std::string&, std::vector<std::string>& )
{
    throw ParseError( Tr( "Eagle schematics cannot be opened yet" ), 0 );
}


void LoadEagleSchematic( Schematic& aSch, const char* aData, size_t aLen, const std::string& aBaseName )
{
    std::vector<std::string> warnings;
    std::vector<SchFile>     files = EagleSchematicToKicad( aData, aLen, aBaseName, warnings );
    LoadSchematic( aSch, files, 0 );
}

} // namespace kp
