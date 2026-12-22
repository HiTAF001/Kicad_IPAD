/*
 * Netloom - PCB design for tablets
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * The board as a STEP file (ISO 10303-21, AP214) for mechanical CAD: an assembly of the bare board
 * and its parts, in millimetres, Z out of the front side, the back of the board at Z = 0.
 *
 * The bare board is exact: lines stay planes, arcs and holes cylinders. The parts come from the
 * same models as the 3D view, which are triangles: triangles in one plane become one face, round
 * surfaces stay faceted.
 */
#ifndef NETLOOM_STEP_OUT_H
#define NETLOOM_STEP_OUT_H

#include "board.h"
#include "scene3d.h"

#include <string>
#include <vector>

namespace kp
{

struct StepOptions
{
    enum class Parts
    {
        NONE,
        BOXES, ///< one box per part
        MODELS
    };

    enum class Origin
    {
        CENTRE, ///< the middle of the board
        DRILL,  ///< the drill / place origin
        PAGE    ///< the corner of the sheet, as in the board file
    };

    Parts       parts = Parts::MODELS;
    Origin      origin = Origin::CENTRE;
    bool        viaHoles = false;
    std::string name = "board"; ///< of the board and the file
    std::string date;           ///< ISO 8601, empty = left out
};

/// aScene: the board in 3D, for its parts; may be null when there are none to write. aNotes gets
/// remarks for the user.
std::string BoardStep( const Board& aBoard, const Scene3D* aScene, const StepOptions& aOptions,
                       std::vector<std::string>& aNotes );

} // namespace kp

#endif
