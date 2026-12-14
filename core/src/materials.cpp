/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */

#include "materials.h"

namespace kp
{

namespace
{

// Rogers: "design Dk" (what Rogers recommends for circuit design), Df at 10 GHz, RO4000 data
// sheet. Isola: 1 GHz column of the FR408HR (rev. F, 2024) and 370HR (rev. C, 2021) data
// sheets. JLCPCB: the prepreg values on its capabilities page (its impedance calculator
// gives slightly different ones; no loss tangent is published). FR4 and the solder mask:
// the values pcbnew gives a layer that has none, so a board without them stays the same.
const Material MATERIALS[] = {
    { "FR4", Material::LAMINATE, 4.5, 0.02, 0.0, "KiCad default" },
    { "RO4350B", Material::LAMINATE, 3.66, 0.0037, 10.0, "Rogers RO4000 data sheet (design Dk)" },
    { "RO4003C", Material::LAMINATE, 3.55, 0.0027, 10.0, "Rogers RO4000 data sheet (design Dk)" },
    { "FR408HR", Material::LAMINATE, 3.69, 0.0091, 1.0, "Isola FR408HR data sheet" },
    { "370HR", Material::LAMINATE, 4.17, 0.0161, 1.0, "Isola 370HR data sheet" },
    { "7628", Material::LAMINATE, 4.4, -1.0, 0.0, "JLCPCB prepreg" },
    { "3313", Material::LAMINATE, 4.1, -1.0, 0.0, "JLCPCB prepreg" },
    { "2116", Material::LAMINATE, 4.16, -1.0, 0.0, "JLCPCB prepreg" },
    { "1080", Material::LAMINATE, 3.91, -1.0, 0.0, "JLCPCB prepreg" },
    { "Solder mask", Material::MASK, 3.3, 0.0, 0.0, "KiCad default" },
};

} // namespace


int MaterialCount()
{
    return (int) ( sizeof( MATERIALS ) / sizeof( MATERIALS[0] ) );
}


const Material& MaterialAt( int aIndex )
{
    if( aIndex < 0 || aIndex >= MaterialCount() )
        return MATERIALS[0];

    return MATERIALS[aIndex];
}

} // namespace kp
