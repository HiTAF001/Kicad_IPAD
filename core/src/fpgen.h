/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Phase 9: footprints from package dimensions. A package is described the way a datasheet
 * gives it (body, lead span, lead length and width with their tolerances, pitch, exposed pad)
 * and turned into a KiCad footprint (.kicad_mod, KiCad 9 format) with IPC-7351B land patterns:
 * toe / heel / side fillets for the chosen density level, tolerances stacked as root sum of
 * squares, fabrication 0.10 mm and placement 0.05 mm, results rounded to 0.05 mm. Drawings
 * follow the KiCad library conventions (silk 0.12 mm, fab 0.10 mm, courtyard 0.05 mm).
 * Two-terminal chips (R, C, L) use the IPC two-terminal tables and know the usual sizes;
 * TO-252 / TO-263 style packages take the land pattern the datasheet recommends.
 * tools/oracle/libgen_compare.py compares the result with KiCad 10's own library.
 */
#ifndef NETLOOM_FPGEN_H
#define NETLOOM_FPGEN_H

#include <string>
#include <vector>

namespace kp
{

/// A datasheet dimension in mm: minimum, nominal and maximum (all equal = no tolerance).
struct TolDim
{
    double min = 0.0;
    double nom = 0.0;
    double max = 0.0;

    bool   IsSet() const { return max > 0.0; }
    double Tol() const { return max - min; }

    static TolDim Exact( double aValue ) { return { aValue, aValue, aValue }; }
    static TolDim Range( double aMin, double aMax ) { return { aMin, ( aMin + aMax ) / 2.0, aMax }; }
};

/// How the leads of a package family sit and which IPC table applies.
enum class PackageClass
{
    GULLWING_DUAL, ///< SOIC, SOP, SSOP, TSSOP, MSOP, SOT-23
    GULLWING_QUAD, ///< QFP, LQFP, TQFP
    NOLEAD_DUAL,   ///< DFN, SON
    NOLEAD_QUAD,   ///< QFN
    THT_DUAL,      ///< DIP
    CHIP,          ///< two-terminal chip parts: R, C, L (01005 ... 4020)
    GULLWING_TAB,  ///< SOT-223: gull-wing leads on one side, a wide tab lead on the other
    TAB_SMD        ///< TO-252 (DPAK), TO-263 (D2PAK), TO-268, ATPAK: leads and a soldered tab
};

/// A package as a datasheet describes it. X runs across the pin rows of a dual package
/// (SOIC "3.9x4.9mm" = body X 3.9, body Y 4.9); pin 1 is the top one of the left row.
/// Chips: body X is the length (terminal to terminal), body Y the width. TO-252 style: the leads
/// are on the left, the tab on the right; body X runs along the leads.
struct PackageSpec
{
    std::string      family;        ///< "SOIC", "TSSOP", "QFN", "SOT-23", "DIP", ... (upper case)
    int              pinsX = 0;     ///< lead positions on each of the top and bottom sides (quad)
    int              pinsY = 0;     ///< lead positions on each of the left and right sides
    std::vector<int> deletedPins;   ///< positions without a lead (SOT-23-5: {5}); the rest are numbered in order
    double           pitch = 0.0;
    TolDim           bodyX, bodyY;
    TolDim           spanX, spanY;  ///< lead tip to lead tip (gullwing); no-lead packages use the body
    TolDim           leadLength;    ///< foot length (gullwing) / terminal length (no-lead)
    TolDim           leadWidth;
    TolDim           epX, epY;      ///< exposed (thermal) pad, unset = none
    double           pullBack = 0.0;///< no-lead terminals ending this far inside the body edge
    char             density = 'B'; ///< IPC-7351B level: 'A' most, 'B' nominal, 'C' least
    double           pasteCoverage = 0.65; ///< paste area / exposed pad area
    int              pasteGridX = 0;       ///< exposed pad paste openings across x / y, 0 = openings
    int              pasteGridY = 0;       ///< of at most 1.3 mm
    double           rowSpacing = 0.0;     ///< DIP row distance (default 7.62)
    double           drill = 0.0;          ///< DIP hole (default 0.8)
    double           padDiameter = 0.0;    ///< DIP pad (default 1.6)
    bool             handSolder = false;   ///< longer pads for soldering by hand
    // chips (R, C, L)
    std::string      size;          ///< size code, imperial ("0603") or with the metric one ("0603_1608")
    std::string      sizeMetric;    ///< metric code of a known size (filled in)
    TolDim           termSpacing;   ///< gap between the terminals, instead of the terminal length
    bool             chipSmall = false; ///< IPC table for chips below 0603 (filled in)
    bool             chipPaste = false; ///< reduced paste openings of the smallest chips (filled in)
    // SOT-223 and TO-252 style tabs
    TolDim           tabWidth;      ///< SOT-223: tab lead width; TO-252: device tab across the leads
    TolDim           tabLength;     ///< TO-252: device tab along the leads (unset = from the series)
    int              tabPin = 0;    ///< number of the tab pad, 0 = the next one after the leads
    bool             cutCentre = false; ///< TO-252: centre lead cut off, its number goes to the tab
    double           landLength = 0.0;  ///< TO-252: lead pad outer end to tab pad outer end
    double           leadPadX = 0.0, leadPadY = 0.0; ///< TO-252: lead pads (recommended land pattern)
    double           tabPadX = 0.0, tabPadY = 0.0;   ///< TO-252: tab pad
    double           pasteGutter = 0.3; ///< TO-252: the tab paste is split in four with this gap
    double           tabProject = 0.0;  ///< TO-252: how far the device tab sticks out of the body
    bool             hasTabProject = false;
    std::string      name, description, tags; ///< empty = made up from the dimensions
};

/// A generated library part: its name, the file text and notes for the user.
struct GeneratedPart
{
    std::string              name;
    std::string              text;
    std::vector<std::string> warnings;
};

/// Class of an upper-case family name; false when the family is unknown.
bool PackageClassOf( const std::string& aFamily, PackageClass& aClass );

/// Read a package description (JSON, see docs/faz9-datasheet-kutuphane.md).
bool ParsePackageSpec( const std::string& aJson, PackageSpec& aSpec, std::string& aError );

/// KiCad style name, e.g. SOIC-8_3.9x4.9mm_P1.27mm, QFN-16-1EP_3x3mm_P0.5mm_EP1.7x1.7mm,
/// R_0603_1608Metric or TO-252-3_TabPin2 (hand-soldering suffixes are added by GenerateFootprint).
std::string DefaultFootprintName( const PackageSpec& aSpec );

/// The footprint file. False with a translated message when the dimensions cannot work.
bool GenerateFootprint( const PackageSpec& aSpec, GeneratedPart& aOut, std::string& aError );

} // namespace kp

#endif
