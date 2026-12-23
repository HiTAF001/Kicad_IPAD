/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Parts whose 3D model is not at hand: a likely body made from the footprint alone, and the place of
 * another model that stands in for the lost one.
 */
#ifndef KP_PART_BODY_H
#define KP_PART_BODY_H

#include "board.h"
#include "model3d.h"

#include <array>
#include <string>
#include <vector>

namespace kp
{

/// A pad in the frame of the footprint's 3D models: X right, Y up, seen from the part's own side.
struct PadSpot
{
    std::string number;
    Pt          pos;
    double      angle = 0; ///< degrees, counterclockwise
    Pt          size;
    Pt          drill;     ///< 0 = no hole
    bool        copper = true; ///< false: a bare hole
};

/// All that a footprint tells about its part, in the frame of its models.
struct PartShape
{
    std::string          name;      ///< of the footprint, without its library
    std::string          reference;
    std::vector<PadSpot> pads;
    BBox                 fab;       ///< drawing of the body, invalid = none
    BBox                 silk;
    BBox                 outline;   ///< courtyard, or everything drawn
    double               round = 0; ///< diameter of the largest circle drawn on the fabrication layer
};

/// How well a model stands on the pads: 1 = every pad is touched and nothing touches the board beside
/// them, 0 = no contact. aPlace is 3 rows of 4, model -> footprint. Of use only to compare places.
double PadFit( const Model3D& aModel, const std::array<double, 12>& aPlace, const std::vector<PadSpot>& aPads );

/// A likely body with its leads, for a board of aThickness. Empty when the footprint has no pads: such a
/// "part" (a module held by screws, a mark) is only an outline.
Model3D LikelyBody( const PartShape& aPart, double aThickness );

/// Letters and digits only, lower case: "SOT-23-6" and "sot23_6" are the same part.
std::string PlainPartName( const std::string& aName );

} // namespace kp

#endif
