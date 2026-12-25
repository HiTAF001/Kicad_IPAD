/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * Licensed under the MIT licence, see LICENSE.
 *
 * Stroke font glyph table (generated into stroke_glyphs.cpp by tools/gen_stroke_font.py).
 */
#ifndef KIPAD_STROKE_GLYPHS_H
#define KIPAD_STROKE_GLYPHS_H

#include <cstdint>

namespace kp
{

struct StrokeGlyphData
{
    uint32_t    codePoint;
    const char* data; ///< Hershey .jhf encoding: bearings, then 'R'-relative pairs, " R" = pen up
};

/// Sorted by code point.
extern const StrokeGlyphData g_strokeGlyphs[];
extern const int             g_strokeGlyphCount;

} // namespace kp

#endif
