/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */

/*
 * Board stackup (YH0): the "(setup (stackup ...))" section of a .kicad_pcb, or KiCad's
 * default stackup when the file has none, and the geometry the impedance calculator needs
 * for a trace on each copper layer.
 */

#ifndef NETLOOM_STACKUP_H
#define NETLOOM_STACKUP_H

#include <string>
#include <vector>

namespace kp
{

class N;

/// One physical layer of the stack. A dielectric can be made of several sublayers
/// (KiCad's "addsublayer"); every other layer has exactly one.
struct StackupLayer
{
    struct Sub
    {
        double      thickness = 0.0;    ///< mm
        std::string material;
        double      epsilonR = 1.0;
        double      lossTangent = 0.0;
    };

    std::string      name;               ///< "F.Cu", "dielectric 1", "F.Mask", ...
    std::string      type;               ///< "copper", "core", "prepreg", "Top Solder Mask", ...
    std::string      color;
    std::vector<Sub> subs;

    bool   isCopper() const { return type == "copper"; }
    bool   isDielectric() const { return type == "core" || type == "prepreg"; }
    double thickness() const;
    /// Thickness-weighted permittivity of the sublayers.
    double epsilonR() const;
    double lossTangent() const;
};


struct Stackup
{
    bool                      fromFile = false;   ///< false: KiCad's default for this board
    std::vector<StackupLayer> layers;             ///< top to bottom
    std::string               copperFinish;
    bool                      dielectricConstraints = false;
    bool                      edgeConnector = false;
    bool                      castellatedPads = false;
    bool                      edgePlating = false;

    double totalThickness() const;
    int    copperCount() const;
};


/// Reads "(stackup ...)". Missing values keep their defaults.
Stackup ParseStackup( N aNode );

/// KiCad's default stackup for aCopperLayers layers on a board aThickness mm thick:
/// 35 um copper, 10 um solder mask (er 3.3), FR4 (er 4.5, tan d 0.02) filling the rest.
Stackup DefaultStackup( int aCopperLayers, double aThickness );


/// Where a trace on one copper layer sits, for the impedance calculator. Planes are taken
/// to be the next copper layers above and below.
struct TraceGeometry
{
    enum Kind
    {
        NONE,        ///< no reference plane (single-layer board) or not a copper layer
        MICROSTRIP,  ///< outer layer over one plane
        STRIPLINE    ///< inner layer between two planes
    };

    Kind   kind = NONE;
    double t = 0.0;           ///< trace copper thickness
    double h = 0.0;           ///< microstrip: dielectric height; stripline: plane-to-plane spacing
    double a = 0.0;           ///< stripline: gap between the upper plane and the top of the trace
    double epsilonR = 1.0;    ///< of the dielectric(s) between the trace and its planes
    double lossTangent = 0.0;
    std::string refAbove;     ///< copper layer used as the plane above ("" = none)
    std::string refBelow;
};

TraceGeometry TraceGeometryFor( const Stackup& aStackup, const std::string& aCopperLayer );

} // namespace kp

#endif
