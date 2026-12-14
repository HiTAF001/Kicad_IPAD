/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */

/*
 * Dielectric materials for the stackup editor (YH0): permittivity and loss tangent as the
 * makers publish them, with the frequency they are given at.
 */

#ifndef NETLOOM_MATERIALS_H
#define NETLOOM_MATERIALS_H

namespace kp
{

struct Material
{
    enum Kind
    {
        LAMINATE,   ///< core or prepreg
        MASK        ///< solder mask
    };

    const char* name;         ///< written to the file as the layer's material
    Kind        kind;
    double      epsilonR;
    double      lossTangent;  ///< < 0: not published (keep the layer's own)
    double      frequencyGHz; ///< where the values are given, 0 = not stated
    const char* source;
};

int             MaterialCount();
const Material& MaterialAt( int aIndex );

} // namespace kp

#endif
