/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */


/*
 * A picture (logo, drawing) as polygons of a footprint: KiCad's Image Converter.
 *
 * The apps hand over grey pixels. The edge between dark and light is followed with marching squares,
 * between the pixels where they are smooth, straightened, and cut into outlines without holes as KiCad
 * wants them (Fracture). Checked by tools/oracle/picture_check.py.
 */
#ifndef NETLOOM_PICTURE_H
#define NETLOOM_PICTURE_H

#include "copper_poly.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace kp
{

struct PictureSettings
{
    int    threshold = 128;    ///< darker pixels than this are drawn
    bool   inverted = false;   ///< the light ones instead
    double width = 20.0;       ///< mm, of what is drawn
    double speck = 0.01;       ///< mm2: smaller pieces and holes are left out
};

class Picture
{
public:
    /// Limits of a picture: the apps make larger ones smaller.
    static constexpr int MAX_SIZE = 4096;
    static constexpr size_t MAX_POINTS = 100000;

    /// aGrey: rows from the top, 0 = black.
    Picture( const uint8_t* aGrey, int aWidth, int aHeight );

    /// Coloured pixels, 4 bytes each: red, green, blue already multiplied by the alpha that follows. Clear parts
    /// become the background: white, or black behind a light drawing.
    static Picture FromRgba( const uint8_t* aRgba, int aWidth, int aHeight );

    /// The threshold that parts the picture best (Otsu).
    int BestThreshold() const;

    /// A light drawing on a dark background? The border of the picture tells.
    bool LightOnDark() const;

    /// False with a translated text when nothing or far too much would be drawn.
    bool Trace( const PictureSettings& aSettings, std::string& aError );

    const std::vector<NmPiece>& Pieces() const { return m_pieces; }
    double Width() const { return m_width; }   ///< mm
    double Height() const { return m_height; } ///< mm
    size_t PointCount() const;

    /// What is drawn, in pixels of the picture (0, 0 = the middle of the first one): left, top, right, bottom.
    const std::array<double, 4>& Box() const { return m_box; }

    /// Share of the area (0 .. 1) that is thinner than aWidth mm: a board house may leave it out.
    double ThinShare( double aWidth ) const;

    /// A .kicad_mod file, the picture around its origin. aLayers: one or more board layers.
    std::string Footprint( const std::string& aName, const std::vector<std::string>& aLayers ) const;

private:
    std::vector<uint8_t> m_grey;
    int                  m_columns = 0;
    int                  m_rows = 0;
    std::vector<NmPiece> m_pieces;
    std::array<double, 4> m_box {};
    double               m_width = 0;
    double               m_height = 0;
};

} // namespace kp

#endif
