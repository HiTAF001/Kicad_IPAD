/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */

/*
 * Closed-form transmission line models for the impedance calculator (YH0).
 *
 * - Microstrip: Hammerstad & Jensen (1980) static Z0 and eps_eff, strip thickness by the
 *   width correction plus the filling-factor term of Hammerstad & Bekkadal (1975);
 *   dispersion of eps_eff and Z0 by Kirschning & Jansen (1982).
 * - Stripline: Cohn (1954) for wide strips, Wheeler's equivalent round conductor for
 *   narrow ones; an off-centre strip is the parallel combination of two centred lines.
 * - Covered (embedded / solder-masked) microstrip: Bahl's buried-microstrip eps_eff on top of
 *   the microstrip above, cover measured from the substrate surface (Wadell 3.6.3).
 * - Coupled microstrip: Kirschning & Jansen (1984) even/odd Z0 and eps_eff with
 *   dispersion, thickness correction after Jansen.
 * - Coupled stripline: Cohn (1955) zero-thickness even/odd impedances with his
 *   finite-thickness corrections (the close-spacing odd mode scaled by sqrt( er ), which
 *   KiCad 10 leaves out); an off-centre pair as two centred pairs in parallel. Homogeneous
 *   dielectric, so eps_eff = er for both modes.
 *
 * Lengths are in mm (any consistent unit works), frequency in Hz, impedances in ohm,
 * delays in ps/cm. zDiff is always 2 * z0Odd at the given frequency.
 *
 * Verified against KiCad 10's calculator (samples/calc/impedance_kicad10.txt,
 * `kpcli zcheck`); see docs/allegro-denklik.md for the known differences.
 */

#ifndef NETLOOM_IMPEDANCE_H
#define NETLOOM_IMPEDANCE_H

namespace kp
{

struct LineImpedance
{
    double z0 = 0.0;
    double epsEff = 0.0;
    double delayPsPerCm = 0.0;
};


struct PairImpedance
{
    double z0Even = 0.0;
    double z0Odd = 0.0;
    double zDiff = 0.0;
    double epsEffEven = 0.0;
    double epsEffOdd = 0.0;
    double delayEvenPsPerCm = 0.0;
    double delayOddPsPerCm = 0.0;
};


/// Single microstrip: aH = dielectric height under the strip, aT = copper thickness.
LineImpedance Microstrip( double aEr, double aH, double aT, double aW, double aFreq );

/// Single stripline: aH = plane-to-plane distance, aA = gap between the upper plane and the
/// top of the strip (centred strip: aA = ( aH - aT ) / 2).
LineImpedance Stripline( double aEr, double aH, double aT, double aW, double aA, double aFreq );

/// Microstrip under a dielectric cover aD thick over the top of the strip (planar, filling the
/// space beside the strip too) of permittivity aErCover: embedded microstrip (aErCover = aEr)
/// or a solder mask. aD <= 0 is the uncovered microstrip.
LineImpedance CoveredMicrostrip( double aEr, double aH, double aT, double aW, double aD, double aErCover,
                                 double aFreq );

/// Edge-coupled microstrip pair, aS = edge-to-edge gap.
PairImpedance CoupledMicrostrip( double aEr, double aH, double aT, double aW, double aS, double aFreq );

/// Edge-coupled stripline pair, aH = plane-to-plane distance, aA = gap between the upper plane
/// and the top of the traces (negative = centred).
PairImpedance CoupledStripline( double aEr, double aH, double aT, double aW, double aS, double aA, double aFreq );

/// Width for a target impedance (0 if the target cannot be reached).
double MicrostripWidth( double aEr, double aH, double aT, double aZ0, double aFreq );
double StriplineWidth( double aEr, double aH, double aT, double aZ0, double aA, double aFreq );
double CoveredMicrostripWidth( double aEr, double aH, double aT, double aZ0, double aD, double aErCover,
                               double aFreq );
double CoupledMicrostripWidth( double aEr, double aH, double aT, double aZdiff, double aS, double aFreq );
double CoupledStriplineWidth( double aEr, double aH, double aT, double aZdiff, double aS, double aA,
                              double aFreq );

} // namespace kp

#endif
