// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
#pragma once

#include "png_image.h"

namespace kp
{
/**
 * Reads a JPEG file held in memory: 8 bits, sequential or progressive with Huffman codes, grey, YCbCr, RGB, CMYK
 * and YCCK with any sampling. The orientation in the Exif data is left alone, as KiCad does. A file that is cut
 * off or damaged after its header keeps what could be read. Returns false for anything else that is broken, for
 * other kinds of JPEG and for more than aMaxPixels; never reads outside aData.
 */
bool ReadJpeg( const uint8_t* aData, size_t aSize, Pixels& aOut, size_t aMaxPixels = 40000000 );

/// What the headers of a JPEG file say about its size, without decoding it.
struct JpegSize
{
    int width = 0, height = 0;
    int density = 0, densityUnit = 0; ///< of JFIF: across, 1 = per inch, 2 = per cm, 0 = not said
};

/// Returns false when there is no frame header.
bool ReadJpegSize( const uint8_t* aData, size_t aSize, JpegSize& aOut );
} // namespace kp
