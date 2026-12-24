// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace kp
{
/// A picture as pixels, from the top left; four bytes each: red, green, blue, alpha (not premultiplied).
struct Pixels
{
    int                  width = 0, height = 0;
    std::vector<uint8_t> rgba;
    double               pixelsPerMeter = 0.0; ///< from pHYs, 0 = not given
};

/**
 * Reads a PNG file held in memory: every colour type and bit depth of the standard, interlaced or not, with
 * tRNS. 16 bit samples keep their high byte. Gamma and colour profiles are left alone, as KiCad does.
 * Returns false for anything broken, cut short or larger than aMaxPixels; never reads outside aData.
 */
bool ReadPng( const uint8_t* aData, size_t aSize, Pixels& aOut, size_t aMaxPixels = 40000000 );

/// Reads a PNG or a JPEG file, whichever it is.
bool ReadPicture( const std::string& aFile, Pixels& aOut, size_t aMaxPixels = 40000000 );

/// A picture as it is stored in a schematic or a drawing sheet.
struct StoredImage
{
    std::shared_ptr<const std::string> file;                ///< the PNG or JPEG file itself
    double                             width = 0, height = 0; ///< mm, 0 = unknown
};

/**
 * Takes a picture that was read from a KiCad file. Its size comes from the density in it as KiCad reads it,
 * or from 300 dots per inch when it has none or with aFixedDensity (files of KiCad 7 and older).
 */
StoredImage StoreImage( std::string aFile, double aScale, bool aFixedDensity );
} // namespace kp
