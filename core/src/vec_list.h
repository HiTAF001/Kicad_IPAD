/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Drawings kept as lines, circles and polygons instead of triangles, for page output (PDF).
 */
#ifndef NETLOOM_VEC_LIST_H
#define NETLOOM_VEC_LIST_H

#include "board.h"
#include "stroke_font.h"

#include <array>
#include <string>
#include <vector>

namespace kp
{

/// One drawing primitive in millimetres (Y down). A text comes twice: as its strokes, and as a
/// TEXT entry that paints nothing but lets a page be searched.
struct VecPrim
{
    enum class Kind
    {
        STROKE, ///< rings[0] drawn with round caps and joints, width > 0
        FILL,   ///< rings[0] filled, the other rings are holes
        CIRCLE, ///< centre, radius; width 0 = filled
        TEXT    ///< text, layout
    };

    Kind              kind = Kind::STROKE;
    bool              closed = false;
    double            width = 0.0;
    double            radius = 0.0;
    Pt                centre;
    std::vector<Path> rings;
    std::string       text;
    TextLayout        layout;
};

using VecList = std::vector<VecPrim>;

/// Primitives of one colour; a drawing is a list of them, painted in order.
struct VecPaint
{
    std::array<float, 4> color { 0, 0, 0, 1 };
    bool                 background = false; ///< a fill behind the other items (symbol bodies)
    VecList              prims;
};

} // namespace kp

#endif
