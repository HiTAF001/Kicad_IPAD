/*
 * Netloom - PCB design for tablets
 * Copyright (C) 2026 Fatih Yenigün
 *
 * Licensed under the MIT licence, see LICENSE.
 *
 * Reader for VRML 2.0 (VRML97, .wrl) part models, the format of older libraries and of converters
 * such as easyeda2kicad. Written from the public standard ISO/IEC 14772-1.
 */
#ifndef NETLOOM_VRML_H
#define NETLOOM_VRML_H

#include "model3d.h"

#include <string_view>
#include <vector>

namespace kp
{

/// Whether a file begins as a VRML file of any version does.
bool IsVrml( std::string_view aText );

/// Reads the faces as triangles in millimetres; a unit of the file is 0.1 inch, as in KiCad, unless the
/// file has a scale of its own. False when the file is damaged, of another version or has no faces.
bool ReadVrml( std::string_view aText, std::vector<ModelPart>& aOut );

} // namespace kp

#endif
