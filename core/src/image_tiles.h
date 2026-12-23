// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
//
// A picture as coloured rectangles, so that it is drawn, picked, dimmed and printed like everything else on
// a sheet and no renderer has to know about pictures.
#pragma once

#include "png_image.h"

#include <array>

namespace kp
{
struct ImageTile
{
    int      x0, y0, x1, y1; ///< pixels of ImageTiles::width x height, x1 and y1 past the end
    uint16_t color;          ///< in ImageTiles::palette
};

struct ImageTiles
{
    int                                 width = 0, height = 0;
    std::vector<std::array<uint8_t, 4>> palette; ///< red, green, blue, alpha
    std::vector<ImageTile>              tiles;   ///< they do not overlap; clear pixels have none
};

/**
 * Covers the picture with rectangles of one colour. Up to aMaxColors colours are kept as they are, more are
 * brought down to that number. Where that takes more than aMaxTiles rectangles (a photograph) the picture is
 * made half as large until it fits.
 */
ImageTiles TileImage( Pixels aImage, size_t aMaxTiles = 60000, size_t aMaxColors = 128 );
} // namespace kp
