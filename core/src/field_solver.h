/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */

/*
 * Quasi-static 2-D field solver for single PCB lines in layered dielectrics (YH0).
 *
 * Laplace's equation on a graded tensor-product grid (finite volumes, 5-point stencil, one
 * permittivity per cell), half domain with a magnetic wall through the strip centre, far
 * ground lid above (and below for a floating substrate), magnetic wall far to the side.
 * Preconditioned conjugate gradients; each finer grid starts from the coarser solution.
 * The capacitance comes from the field energy with the dielectrics (C) and in air (C0), each
 * extrapolated to zero grid size over three nested grids (Richardson, observed order):
 *
 *     Z0 = eta0 / sqrt( C C0 )  (C, C0 per eps0),   eps_eff = C / C0
 *
 * Used for the lines whose closed forms are not accurate enough: coplanar waveguides (the
 * usual thickness correction is up to 9 % off for PCB copper) and microstrip under a cover.
 * Same algorithm as tools/oracle/fd_line.py; checked against the exact thin-strip limits
 * (samples/calc/line_field.txt).
 */

#ifndef NETLOOM_FIELD_SOLVER_H
#define NETLOOM_FIELD_SOLVER_H

#include <functional>
#include <vector>

namespace kp
{

struct FieldResult
{
    bool   ok = false;
    double z0 = 0.0;
    double epsEff = 0.0;
    double c = 0.0;            // per eps0, with the dielectrics
    double c0 = 0.0;           // per eps0, in air
};


struct FieldGeometry
{
    struct Rect
    {
        double x0, x1, y0, y1;
        double volts;          // 1 = signal strip, 0 = ground
    };

    struct Layer
    {
        double y0, y1, er;     // later layers override earlier ones where they overlap
    };

    std::vector<Rect>   metal;
    std::vector<Layer>  layers;
    std::vector<double> xBreaks;       // grid lines that must exist (0 and the far side included)
    std::vector<double> yBreaks;       // (0 and the lid included)
    bool                groundBelow = true;
};


/// Solve one geometry; aFine = finest grid step at the edges (mm).
FieldResult SolveField( const FieldGeometry& aGeom, double aFine );

/// Microstrip under a planar cover aD thick over the strip top (aD <= 0: no cover).
FieldResult FieldCoveredMicrostrip( double aEr, double aH, double aT, double aW, double aD, double aErCover );

/// Coplanar waveguide: strip aW, side grounds at gap aS on a substrate aH thick; aGrounded =
/// plane under the substrate (CPWG), otherwise air below the substrate.
FieldResult FieldCoplanar( double aEr, double aH, double aT, double aW, double aS, bool aGrounded );

/// Width for a falling impedance( width ) to reach aTarget, by secant steps on log( w ) and
/// log( Z ) from the guess aW0 (few solves: each one costs a field solution). 0 if not reached.
double FieldWidth( double aTarget, double aW0, double aH, const std::function<double( double )>& aZ );

} // namespace kp

#endif
