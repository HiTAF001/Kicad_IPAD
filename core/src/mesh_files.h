/*
 * Netloom - PCB design for tablets
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Readers for STL and Wavefront OBJ models. Neither format says what its unit is; both are read as
 * millimetres, as programs for 3D printing do. KiCad has no reader for them: a footprint may name such
 * a file, but only Netloom shows it.
 */
#ifndef NETLOOM_MESH_FILES_H
#define NETLOOM_MESH_FILES_H

#include "model3d.h"

#include <string_view>
#include <vector>

namespace kp
{

/// Whether the data looks like an STL file, binary or text.
bool IsStl( std::string_view aData );

/// False when there is nothing to show. The format has no colours: light grey.
bool ReadStl( std::string_view aData, std::vector<ModelPart>& aOut );

/// Whether the text looks like an OBJ file.
bool IsObj( std::string_view aText );

/// False when the file is damaged or has no faces. Colours come from the corners or from materials
/// in the file itself (EasyEDA writes them there); a separate .mtl file is not read.
bool ReadObj( std::string_view aText, std::vector<ModelPart>& aOut );

} // namespace kp

#endif
