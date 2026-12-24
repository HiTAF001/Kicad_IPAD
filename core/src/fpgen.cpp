/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */
#include "fpgen.h"
#include "i18n.h"
#include "json.h"
#include "sexpr.h"
#include "sexpr_out.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <set>

namespace kp
{

namespace
{

// IPC-7351B allowances
constexpr double kFabTol = 0.10;          ///< F: board fabrication tolerance
constexpr double kPlaceTol = 0.05;        ///< P: part placement tolerance
constexpr double kRoundBase = 0.05;       ///< Z, G and X are rounded to this
constexpr double kEpClearance = 0.2;      ///< exposed pad to the other pads
constexpr double kMaxPasteOpening = 1.3;  ///< exposed pad paste is split into openings at most this big
constexpr double kMinPadGap = 0.1;        ///< closer pads get a warning

// KiCad library conventions (KLC)
constexpr double kSilkWidth = 0.12;
constexpr double kSilkPadClearance = 0.2;
constexpr double kSilkFabOffset = 0.11;
constexpr double kSilkMinLength = 0.2;
constexpr double kFabWidth = 0.1;
constexpr double kFabBevel = 1.0;         ///< pin 1 corner of the body: at most 1 mm ...
constexpr double kFabBevelRatio = 0.25;   ///< ... or a quarter of the short body side
constexpr double kCourtyardWidth = 0.05;
constexpr double kCourtyardGrid = 0.01;
constexpr double kCornerRadius = 0.25;    ///< pad corners: 25 % of the short side, at most 0.25 mm
constexpr double kCornerRatio = 0.25;
constexpr double kTextGap = 0.7;          ///< reference / value centre beyond the courtyard
constexpr double kMarkerWidth = 0.48;     ///< pin 1 triangle on the silk screen
constexpr double kMarkerHeight = 0.33;
constexpr double kHandSolderExtra = 0.35; ///< hand soldering: the land grows this much outwards (KiCad _HandSolder)
constexpr double kChipPasteRatio = 0.9;   ///< smallest chips: paste openings 10 % smaller ...
constexpr double kChipPasteHeel = 0.05;   ///< ... and this much further from the centre
constexpr double kChipSilkClearance = 0.1; ///< chips: silk may come this close to a pad when 0.2 leaves nothing
constexpr double kTabCourtyard = 0.25;    ///< TO-252 style packages: courtyard offset
constexpr double kTabSilkNudge = 0.2;     ///< TO-252 style packages: silk lines this far off the body

constexpr int kFootprintVersion = 20241229; ///< KiCad 9 footprint format (KiCad 9 and 10 read it)

double clean( double v )
{
    double r = std::round( v * 1e6 ) / 1e6;
    return r == 0.0 ? 0.0 : r;
}

double roundTo( double v, double aBase )
{
    return clean( std::round( v / aBase ) * aBase );
}

/// Round to the base with ties to even (std::nearbyint in the default rounding mode), unclean.
/// The KiCad library generator rounds exposed pad paste openings this way.
double roundEvenRaw( double v, double aBase )
{
    return std::nearbyint( v / aBase ) * aBase;
}

/// Round away from zero to the grid (values within a nanometre of a grid line stay on it).
double roundOut( double v, double aGrid )
{
    double n = std::ceil( std::fabs( v ) / aGrid - 1e-6 ) * aGrid;
    return clean( v < 0 ? -n : n );
}

double rss( double a, double b, double c )
{
    return std::sqrt( a * a + b * b + c * c );
}

std::string num( double v )
{
    return FormatNumber( clean( v ) );
}

struct Offsets
{
    double toe, heel, side, courtyard;
};

/// Fillet goals of IPC-7351B for a package class, pitch and density level.
Offsets ipcOffsets( PackageClass aClass, double aPitch, char aDensity )
{
    int level = aDensity == 'A' ? 0 : aDensity == 'C' ? 2 : 1;

    if( aClass == PackageClass::NOLEAD_DUAL || aClass == PackageClass::NOLEAD_QUAD )
    {
        // table 3-15: flat no-lead with toe fillet
        static const Offsets t[3] = { { 0.4, 0.0, -0.04, 0.5 }, { 0.3, 0.0, -0.04, 0.25 }, { 0.2, 0.0, -0.04, 0.1 } };
        return t[level];
    }

    if( aClass == PackageClass::THT_DUAL )
        return { 0.0, 0.0, 0.0, level == 0 ? 0.5 : level == 1 ? 0.25 : 0.1 };

    if( aPitch <= 0.625 )
    {
        // table 3-3: gull-wing, pitch <= 0.625 mm
        static const Offsets t[3] = { { 0.55, 0.45, 0.01, 0.5 }, { 0.35, 0.35, -0.02, 0.25 }, { 0.15, 0.25, -0.04, 0.1 } };
        return t[level];
    }

    // table 3-2: gull-wing, pitch > 0.625 mm
    static const Offsets t[3] = { { 0.55, 0.45, 0.05, 0.5 }, { 0.35, 0.35, 0.03, 0.25 }, { 0.15, 0.25, 0.01, 0.1 } };
    return t[level];
}

/// Fillet goals of a package; hand soldering takes the toe of the "most" level (A).
Offsets smdOffsets( PackageClass aClass, const PackageSpec& s )
{
    Offsets o = ipcOffsets( aClass, s.pitch, s.density );

    if( s.handSolder )
        o.toe = std::max( o.toe, ipcOffsets( aClass, s.pitch, 'A' ).toe );

    return o;
}

/// IPC-7351B two-terminal chip tables (below 0603 / 0603 and larger) for a density level.
Offsets chipOffsets( bool aSmall, char aDensity )
{
    int                  level = aDensity == 'A' ? 0 : aDensity == 'C' ? 2 : 1;
    static const Offsets small[3] = { { 0.3, 0.0, 0.05, 0.2 }, { 0.2, 0.0, 0.0, 0.15 }, { 0.1, 0.0, -0.05, 0.1 } };
    static const Offsets large[3] = { { 0.55, 0.0, 0.05, 0.5 }, { 0.35, 0.0, 0.0, 0.25 }, { 0.15, 0.0, -0.05, 0.1 } };
    return aSmall ? small[level] : large[level];
}

/// Usual chip sizes as the KiCad library uses them (IPC-SM-782 and maker datasheets): body
/// length, width, terminal length or the gap between the terminals, [min, nom, max] in mm.
struct ChipSize
{
    char        prefix;
    const char* imperial;
    const char* metric;
    TolDim      length, width, terminal, spacing;
    bool        small; ///< IPC table for chips below 0603
    bool        paste; ///< reduced paste openings (01005, 0201)
};

// clang-format off
const ChipSize kChipSizes[] = {
    { 'R', "01005", "0402", { 0.38, 0.4, 0.42 }, { 0.18, 0.2, 0.22 }, { 0.07, 0.1, 0.13 }, {}, true, true },
    { 'R', "0201", "0603", { 0.55, 0.6, 0.65 }, { 0.25, 0.3, 0.35 }, { 0.1, 0.15, 0.2 }, {}, true, true },
    { 'R', "0402", "1005", { 1, 1.05, 1.1 }, { 0.48, 0.54, 0.6 }, { 0.1, 0.2, 0.3 }, {}, true, false },
    { 'R', "0603", "1608", { 1.5, 1.6, 1.7 }, { 0.7, 0.825, 0.95 }, { 0.15, 0.275, 0.4 }, {}, false, false },
    { 'R', "0805", "2012", { 1.85, 2, 2.15 }, { 1.1, 1.25, 1.4 }, { 0.15, 0.4, 0.65 }, {}, false, false },
    { 'R', "1206", "3216", { 3.05, 3.2, 3.35 }, { 1.45, 1.6, 1.75 }, { 0.25, 0.5, 0.75 }, {}, false, false },
    { 'R', "1210", "3225", { 3.05, 3.2, 3.35 }, { 2.34, 2.49, 2.64 }, { 0.25, 0.5, 0.75 }, {}, false, false },
    { 'R', "1812", "4532", { 4.3, 4.5, 4.7 }, { 3, 3.2, 3.4 }, { 0.3, 0.5, 0.7 }, {}, false, false },
    { 'R', "2010", "5025", { 4.85, 5, 5.15 }, { 2.35, 2.5, 2.65 }, { 0.35, 0.6, 0.85 }, {}, false, false },
    { 'R', "2512", "6332", { 6.15, 6.3, 6.45 }, { 3.05, 3.2, 3.35 }, { 0.35, 0.6, 0.85 }, {}, false, false },
    { 'R', "2816", "7142", { 6.846, 7.1, 7.354 }, { 3.946, 4.2, 4.454 }, { 1.316, 2.03, 2.744 }, {}, false, false },
    { 'R', "4020", "10251", { 10.15, 10.2, 10.4 }, { 5.05, 5.1, 5.3 }, { 0.7, 0.9, 1.1 }, {}, false, false },
    { 'C', "01005", "0402", { 0.38, 0.4, 0.42 }, { 0.18, 0.2, 0.22 }, { 0.07, 0.1, 0.13 }, {}, true, true },
    { 'C', "0201", "0603", { 0.55, 0.6, 0.65 }, { 0.25, 0.3, 0.35 }, { 0.1, 0.15, 0.2 }, {}, true, true },
    { 'C', "0402", "1005", { 0.9, 1, 1.1 }, { 0.4, 0.5, 0.6 }, { 0.1, 0.2, 0.3 }, {}, true, false },
    { 'C', "0504", "1310", { 1.02, 1.17, 1.32 }, { 0.77, 1.02, 1.27 }, { 0.13, 0.255, 0.38 }, {}, true, false },
    { 'C', "0603", "1608", { 1.45, 1.6, 1.75 }, { 0.65, 0.8, 0.95 }, { 0.2, 0.35, 0.5 }, {}, false, false },
    { 'C', "0805", "2012", { 1.8, 2, 2.2 }, { 1.05, 1.25, 1.45 }, { 0.25, 0.4, 0.55 }, {}, false, false },
    { 'C', "1206", "3216", { 3, 3.2, 3.4 }, { 1.4, 1.6, 1.8 }, { 0.25, 0.5, 0.75 }, {}, false, false },
    { 'C', "1210", "3225", { 3, 3.2, 3.4 }, { 2.3, 2.5, 2.7 }, { 0.25, 0.5, 0.75 }, {}, false, false },
    { 'C', "1812", "4532", { 4.2, 4.5, 4.8 }, { 3, 3.2, 3.4 }, { 0.25, 0.6, 0.95 }, {}, false, false },
    { 'C', "1825", "4564", { 4.2, 4.5, 4.8 }, { 6, 6.4, 6.8 }, { 0.25, 0.6, 0.95 }, {}, false, false },
    { 'C', "1808", "4520", { 4.1, 4.55, 5 }, { 1.8, 2.05, 2.3 }, { 0.2, 0.6, 1 }, {}, false, false },
    { 'C', "2220", "5750", { 5.2, 5.7, 6.2 }, { 4.6, 5, 5.4 }, { 0.5, 0.85, 1.2 }, {}, false, false },
    { 'C', "2225", "5664", { 5.47, 5.72, 5.97 }, { 6.1, 6.35, 6.6 }, { 0.5, 0.85, 1.2 }, {}, false, false },
    { 'C', "3640", "9110", { 8.89, 9.14, 9.39 }, { 9.95, 10.2, 10.45 }, { 0.76, 1.14, 1.52 }, {}, false, false },
    { 'L', "01005", "0402", { 0.38, 0.4, 0.42 }, { 0.18, 0.2, 0.22 }, { 0.07, 0.1, 0.13 }, {}, true, true },
    { 'L', "0201", "0603", { 0.55, 0.6, 0.65 }, { 0.25, 0.3, 0.35 }, { 0.1, 0.15, 0.2 }, {}, true, true },
    { 'L', "0402", "1005", { 1, 1, 1.1 }, { 0.48, 0.5, 0.6 }, {}, { 0.4, 0.55, 0.7 }, true, false },
    { 'L', "0603", "1608", { 1.5, 1.6, 1.7 }, { 0.7, 0.8, 0.95 }, {}, { 0.7, 0.905, 1.11 }, false, false },
    { 'L', "0805", "2012", { 1.7, 2, 2.3 }, { 0.6, 0.9, 1.2 }, { 0.1, 0.2, 0.3 }, {}, false, false },
    { 'L', "1008", "2520", { 2.3, 2.5, 2.7 }, { 1.8, 2, 2.2 }, { 0.35, 0.6, 0.85 }, {}, false, false },
    { 'L', "1206", "3216", { 2.9, 3.2, 3.5 }, { 1.3, 1.6, 1.9 }, { 0.2, 0.35, 0.5 }, {}, false, false },
    { 'L', "1210", "3225", { 3.05, 3.2, 3.35 }, { 2.34, 2.5, 2.64 }, {}, { 1.55, 1.935, 2.32 }, false, false },
    { 'L', "1812", "4532", { 4.3, 4.5, 4.7 }, { 3, 3.2, 3.4 }, { 0.3, 0.5, 0.7 }, {}, false, false },
    { 'L', "1806", "4516", { 4.2, 4.5, 4.8 }, { 1.3, 1.6, 1.9 }, { 0.3, 0.55, 0.8 }, {}, false, false },
    { 'L', "2010", "5025", { 4.85, 5, 5.15 }, { 2.35, 2.5, 2.65 }, {}, { 3.15, 3.535, 3.92 }, false, false },
    { 'L', "2512", "6332", { 6.15, 6.3, 6.45 }, { 3.05, 3.2, 3.35 }, {}, { 4.45, 4.835, 5.22 }, false, false },
};
// clang-format on

/// A known size of a chip family ("0603", "0603_1608" or "0603_1608Metric"), or nullptr.
const ChipSize* findChipSize( char aPrefix, const std::string& aCode )
{
    std::string imperial = aCode.substr( 0, aCode.find( '_' ) );

    for( const ChipSize& c : kChipSizes )
    {
        if( c.prefix == aPrefix && imperial == c.imperial )
            return &c;
    }

    return nullptr;
}

/// TO-252 style series: the KiCad library's land patterns and device outlines (from the
/// Infineon / ON package drawings it cites).
struct TabVariant
{
    int    pins;
    double pitch, padX, padY, pinX, pinY;
};

struct TabSeries
{
    const char* family;
    double      landLength, tabPadX, tabPadY;
    double      deviceX, bodyX, bodyY, tabX, tabY, tabProject;
    TabVariant  variants[3];
};

// clang-format off
const TabSeries kTabSeries[] = {
    { "TO-252", 10.6, 6.4, 5.8, 9.9, 6.22, 6.5, 5.24, 5.4, 1.0,
      { { 3, 2.28, 2.2, 1.2, 2.7, 0.75 }, { 5, 1.14, 2.2, 0.8, 2.7, 0.6 }, {} } },
    { "TO-263", 16.15, 9.4, 10.8, 15.0, 9.25, 10.0, 7.55, 10.0, 1.0,
      { { 3, 2.54, 4.6, 1.1, 4.7, 1.0 }, { 5, 1.7, 4.6, 1.1, 4.7, 0.8 }, { 7, 1.27, 4.6, 0.8, 4.7, 0.6 } } },
    { "TO-268", 21.95, 13.5, 16.6, 19.0, 14.0, 15.9, 12.5, 15.9, 1.0, { { 3, 5.45, 5.0, 3.0, 3.9, 1.3 }, {}, {} } },
    { "ATPAK", 10.3, 6.7, 6.5, 9.5, 7.3, 6.5, 6.05, 6.5, 0.5, { { 3, 2.3, 1.6, 1.5, 1.7, 0.6 }, {}, {} } },
};
// clang-format on

/// Land pattern extents across one pair of opposite rows: Z outer, G inner, X pad width.
struct Land
{
    double Z = 0.0, G = 0.0, X = 0.0;
};

/// IPC-7351B: Zmax = Lmin + 2 Jt + RSS(CL, F, P), Gmin = Smax - 2 Jh - RSS(CS, F, P),
/// Xmax = Wmin + 2 Js + RSS(CW, F, P). S = L - 2T, its tolerance taken as RSS of the lead
/// span and both lead lengths (CS = sqrt( CL^2 + 2 CT^2 )), Smax lowered by the difference.
Land ipcLand( const TolDim& aOutside, const TolDim& aLength, const TolDim& aWidth, const Offsets& o )
{
    double sMin = aOutside.min - 2.0 * aLength.max;
    double sMax = aOutside.max - 2.0 * aLength.min;
    double sTol = sMax - sMin;
    double sTolRms = std::min( sTol, std::sqrt( aOutside.Tol() * aOutside.Tol() + 2.0 * aLength.Tol() * aLength.Tol() ) );
    double sMaxRms = sMax - ( sTol - sTolRms ) / 2.0;

    Land land;
    land.Z = roundTo( aOutside.min + 2.0 * o.toe + rss( aOutside.Tol(), kFabTol, kPlaceTol ), kRoundBase );
    land.G = roundTo( sMaxRms - 2.0 * o.heel - rss( sTolRms, kFabTol, kPlaceTol ), kRoundBase );
    land.X = roundTo( aWidth.min + 2.0 * o.side + rss( aWidth.Tol(), kFabTol, kPlaceTol ), kRoundBase );
    return land;
}

/// Chip land pattern in the KiCad library's float steps (its hand-soldering names carry the pad
/// size, so the last digit matters): S = L - 2T with an RSS tolerance, or the terminal gap as
/// given; Z, G and X rounded half to even like Python's round().
Land chipLand( const PackageSpec& s, const Offsets& o, double aBase )
{
    const TolDim& L = s.bodyX;
    const TolDim& W = s.leadWidth.IsSet() ? s.leadWidth : s.bodyY;
    double        sMax, sTolRms;

    if( s.termSpacing.IsSet() )
    {
        sMax = s.termSpacing.max;
        sTolRms = s.termSpacing.max - s.termSpacing.min;
    }
    else
    {
        const TolDim& T = s.leadLength;
        double        t2 = ( T.max - T.min ) * std::sqrt( 2.0 );
        double        lTol = L.max - L.min;
        double        sMin = L.min - T.max * 2;
        double        sMaxRaw = L.max - T.min * 2;
        double        sTol = sMaxRaw - sMin;
        sTolRms = std::min( sTol, std::sqrt( lTol * lTol + t2 * t2 ) );
        sMax = sMaxRaw - ( sTol - sTolRms ) / 2;
    }

    double lTol = L.max - L.min;
    double wTol = W.max - W.min;
    double fp2 = kFabTol * kFabTol;
    double pp2 = kPlaceTol * kPlaceTol;
    Land   land;
    land.Z = roundEvenRaw( L.min + 2 * o.toe + std::sqrt( lTol * lTol + fp2 + pp2 ), aBase );
    land.G = roundEvenRaw( sMax - 2 * o.heel - std::sqrt( sTolRms * sTolRms + fp2 + pp2 ), aBase );
    land.X = roundEvenRaw( W.min + 2 * o.side + std::sqrt( wTol * wTol + fp2 + pp2 ), aBase );
    return land;
}

struct Box
{
    double x0 = 0.0, y0 = 0.0, x1 = 0.0, y1 = 0.0;

    Box Grown( double d ) const { return { x0 - d, y0 - d, x1 + d, y1 + d }; }

    void Merge( const Box& b )
    {
        x0 = std::min( x0, b.x0 );
        y0 = std::min( y0, b.y0 );
        x1 = std::max( x1, b.x1 );
        y1 = std::max( y1, b.y1 );
    }
};

struct Pad
{
    enum Kind
    {
        SMD,     ///< copper, mask, paste
        EXPOSED, ///< copper and mask; paste in separate openings
        PASTE,   ///< paste opening only, no number
        THT
    };

    enum Shape
    {
        RECT,
        ROUNDRECT,
        CIRCLE
    };

    std::string number;
    Kind        kind = SMD;
    Shape       shape = ROUNDRECT;
    double      x = 0.0, y = 0.0, w = 0.0, h = 0.0;
    double      rratio = 0.0, drill = 0.0;

    Box Bounds() const { return { x - w / 2, y - h / 2, x + w / 2, y + h / 2 }; }
};

struct Line
{
    double      x0, y0, x1, y1;
    const char* layer;
    double      width;
};

struct Poly
{
    std::vector<std::pair<double, double>> pts;
    const char*                            layer;
    double                                 width;
    bool                                   fill;
};

struct Arc
{
    double      sx, sy, mx, my, ex, ey;
    const char* layer;
    double      width;
};

struct Rect
{
    Box         box;
    const char* layer;
    double      width;
};

/// The footprint being built, in footprint coordinates (mm, y down).
struct Fp
{
    bool              tht = false;
    std::vector<Pad>  pads;
    std::vector<Line> lines;
    std::vector<Poly> polys;
    std::vector<Arc>  arcs;
    std::vector<Rect> rects;           ///< courtyard / body as one rectangle
    double            refX = 0.0, refY = 0.0, valueX = 0.0, valueY = 0.0;
    double            fabX = 0.0, fabY = 0.0, fabAngle = 0.0, fabSize = 1.0, fabThickness = 0.15;
    std::string       nameSuffix;      ///< added to a made-up name (hand soldering)
};

/// One lead position: where it is and which side of the body it is on.
struct LeadPos
{
    double x, y;
    int    side; ///< 0 left, 1 bottom, 2 right, 3 top
};

/// Positions counterclockwise from the top of the left side: left top to bottom, bottom left to
/// right, right bottom to top, top right to left (the KiCad and JEDEC order).
std::vector<LeadPos> leadPositions( int aPinsX, int aPinsY, double aPitch, double aRowX, double aRowY )
{
    std::vector<LeadPos> out;
    double               y0 = ( aPinsY - 1 ) * aPitch / 2.0;
    double               x0 = ( aPinsX - 1 ) * aPitch / 2.0;

    for( int i = 0; i < aPinsY; ++i )
        out.push_back( { -aRowX, -y0 + i * aPitch, 0 } );

    for( int i = 0; i < aPinsX; ++i )
        out.push_back( { -x0 + i * aPitch, aRowY, 1 } );

    for( int i = 0; i < aPinsY; ++i )
        out.push_back( { aRowX, y0 - i * aPitch, 2 } );

    for( int i = 0; i < aPinsX; ++i )
        out.push_back( { x0 - i * aPitch, -aRowY, 3 } );

    return out;
}

/// Outline of a union of axis-aligned boxes as line segments (cells of the box edges' grid,
/// boundary edges merged where they continue straight).
std::vector<Line> unionOutline( const std::vector<Box>& aBoxes, const char* aLayer, double aWidth )
{
    std::vector<double> xs, ys;

    for( const Box& b : aBoxes )
    {
        xs.push_back( b.x0 );
        xs.push_back( b.x1 );
        ys.push_back( b.y0 );
        ys.push_back( b.y1 );
    }

    auto uniq = []( std::vector<double>& v )
    {
        std::sort( v.begin(), v.end() );
        v.erase( std::unique( v.begin(), v.end(), []( double a, double b ) { return std::fabs( a - b ) < 1e-9; } ),
                 v.end() );
    };

    uniq( xs );
    uniq( ys );

    int  nx = (int) xs.size() - 1;
    int  ny = (int) ys.size() - 1;
    auto covered = [&]( int i, int j )
    {
        if( i < 0 || j < 0 || i >= nx || j >= ny )
            return false;

        double cx = ( xs[(size_t) i] + xs[(size_t) i + 1] ) / 2;
        double cy = ( ys[(size_t) j] + ys[(size_t) j + 1] ) / 2;

        for( const Box& b : aBoxes )
        {
            if( cx > b.x0 && cx < b.x1 && cy > b.y0 && cy < b.y1 )
                return true;
        }

        return false;
    };

    // directed boundary edges, clockwise on screen (y down)
    struct Edge
    {
        double a0, a1; ///< along the edge, a0 -> a1
        double c;      ///< the fixed coordinate
    };

    std::vector<Edge> top, bottom, left, right;

    for( int i = 0; i < nx; ++i )
    {
        for( int j = 0; j < ny; ++j )
        {
            if( !covered( i, j ) )
                continue;

            double x0 = xs[(size_t) i], x1 = xs[(size_t) i + 1], y0 = ys[(size_t) j], y1 = ys[(size_t) j + 1];

            if( !covered( i, j - 1 ) )
                top.push_back( { x0, x1, y0 } );

            if( !covered( i + 1, j ) )
                right.push_back( { y0, y1, x1 } );

            if( !covered( i, j + 1 ) )
                bottom.push_back( { x1, x0, y1 } );

            if( !covered( i - 1, j ) )
                left.push_back( { y1, y0, x0 } );
        }
    }

    auto merge = []( std::vector<Edge>& v )
    {
        std::sort( v.begin(), v.end(),
                   []( const Edge& a, const Edge& b )
                   { return a.c != b.c ? a.c < b.c : std::min( a.a0, a.a1 ) < std::min( b.a0, b.a1 ); } );
        std::vector<Edge> out;

        for( const Edge& e : v )
        {
            if( !out.empty() && std::fabs( out.back().c - e.c ) < 1e-9 && std::fabs( out.back().a1 - e.a0 ) < 1e-9 )
                out.back().a1 = e.a1;
            else if( !out.empty() && std::fabs( out.back().c - e.c ) < 1e-9 && std::fabs( out.back().a0 - e.a1 ) < 1e-9 )
                out.back().a0 = e.a0;
            else
                out.push_back( e );
        }

        v = out;
    };

    merge( top );
    merge( bottom );
    merge( left );
    merge( right );

    std::vector<Line> out;

    for( const Edge& e : top )
        out.push_back( { e.a0, e.c, e.a1, e.c, aLayer, aWidth } );

    for( const Edge& e : right )
        out.push_back( { e.c, e.a0, e.c, e.a1, aLayer, aWidth } );

    for( const Edge& e : bottom )
        out.push_back( { e.a0, e.c, e.a1, e.c, aLayer, aWidth } );

    for( const Edge& e : left )
        out.push_back( { e.c, e.a0, e.c, e.a1, aLayer, aWidth } );

    return out;
}

/// Silk screen body outline: the rectangle without the parts that come too close to a pad;
/// short leftovers are dropped unless they hang on a corner.
void addSilkOutline( Fp& aFp, const Box& aRect, const std::vector<Box>& aKeepouts )
{
    struct Side
    {
        bool   horizontal;
        double c, a0, a1;
    };

    const Side sides[4] = { { true, aRect.y0, aRect.x0, aRect.x1 },
                            { false, aRect.x1, aRect.y0, aRect.y1 },
                            { true, aRect.y1, aRect.x0, aRect.x1 },
                            { false, aRect.x0, aRect.y0, aRect.y1 } };

    for( const Side& s : sides )
    {
        std::vector<std::pair<double, double>> pieces = { { s.a0, s.a1 } };

        for( const Box& k : aKeepouts )
        {
            double c0 = s.horizontal ? k.y0 : k.x0;
            double c1 = s.horizontal ? k.y1 : k.x1;
            double b0 = s.horizontal ? k.x0 : k.y0;
            double b1 = s.horizontal ? k.x1 : k.y1;

            if( s.c <= c0 || s.c >= c1 )
                continue;

            std::vector<std::pair<double, double>> next;

            for( const auto& p : pieces )
            {
                if( b1 <= p.first || b0 >= p.second )
                {
                    next.push_back( p );
                    continue;
                }

                if( b0 > p.first )
                    next.push_back( { p.first, b0 } );

                if( b1 < p.second )
                    next.push_back( { b1, p.second } );
            }

            pieces = next;
        }

        for( const auto& p : pieces )
        {
            bool corner = std::fabs( p.first - s.a0 ) < 1e-9 || std::fabs( p.second - s.a1 ) < 1e-9;

            if( p.second - p.first < 1e-6 || ( p.second - p.first < kSilkMinLength && !corner ) )
                continue;

            if( s.horizontal )
                aFp.lines.push_back( { p.first, s.c, p.second, s.c, "F.SilkS", kSilkWidth } );
            else
                aFp.lines.push_back( { s.c, p.first, s.c, p.second, "F.SilkS", kSilkWidth } );
        }
    }
}

/// Body outline on F.Fab with the pin 1 corner bevelled.
void addFabBody( Fp& aFp, const Box& aBody )
{
    double w = aBody.x1 - aBody.x0;
    double h = aBody.y1 - aBody.y0;
    double c = std::min( kFabBevel, kFabBevelRatio * std::min( w, h ) );
    Poly   p{ { { aBody.x0 + c, aBody.y0 },
                { aBody.x1, aBody.y0 },
                { aBody.x1, aBody.y1 },
                { aBody.x0, aBody.y1 },
                { aBody.x0, aBody.y0 + c } },
              "F.Fab",
              kFabWidth,
              false };
    aFp.polys.push_back( p );
}

/// ${REFERENCE} on F.Fab, sized to the body and turned when the body is tall and narrow.
void placeFabText( Fp& aFp, const Box& aBody )
{
    double w = aBody.x1 - aBody.x0;
    double h = aBody.y1 - aBody.y0;
    double size = std::floor( 0.25 * std::max( w, h ) * 100.0 + 1e-6 ) / 100.0;
    size = std::max( 0.25, std::min( 1.0, size ) );
    aFp.fabSize = size;
    aFp.fabThickness = roundTo( 0.15 * size, 0.01 );
    aFp.fabX = ( aBody.x0 + aBody.x1 ) / 2;
    aFp.fabY = ( aBody.y0 + aBody.y1 ) / 2;
    aFp.fabAngle = ( w < 4.0 * size && h > w ) ? 90.0 : 0.0;
}

/// Courtyard lines around the pads and the body; reference above it, value below.
void addCourtyard( Fp& aFp, std::vector<Box> aBoxes, double aOffset, bool aRect )
{
    Box all = aBoxes.front();

    for( Box& b : aBoxes )
    {
        b = b.Grown( aOffset );
        b = { roundOut( b.x0, kCourtyardGrid ), roundOut( b.y0, kCourtyardGrid ), roundOut( b.x1, kCourtyardGrid ),
              roundOut( b.y1, kCourtyardGrid ) };
        all.Merge( b );
    }

    if( aRect )
    {
        aFp.rects.push_back( { all, "F.CrtYd", kCourtyardWidth } );
    }
    else
    {
        for( const Line& l : unionOutline( aBoxes, "F.CrtYd", kCourtyardWidth ) )
            aFp.lines.push_back( l );
    }

    aFp.refX = aFp.valueX = ( all.x0 + all.x1 ) / 2;
    aFp.refY = all.y0 - kTextGap;
    aFp.valueY = all.y1 + kTextGap;
}

/// Common corner radius of the pads, as a ratio of each pad's short side.
void setCornerRatios( std::vector<Pad>& aPads, Pad::Kind aKind )
{
    double radius = kCornerRadius;

    for( const Pad& p : aPads )
    {
        if( p.kind == aKind && p.shape == Pad::ROUNDRECT )
            radius = std::min( radius, kCornerRatio * std::min( p.w, p.h ) );
    }

    for( Pad& p : aPads )
    {
        if( p.kind == aKind && p.shape == Pad::ROUNDRECT )
            p.rratio = std::round( radius / std::min( p.w, p.h ) * 1e6 ) / 1e6;
    }
}

/// Exposed pad: copper and mask, paste split into a grid of openings covering aCoverage of it.
void addExposedPad( Fp& aFp, const std::string& aNumber, double aW, double aH, double aCoverage, int aGridX,
                    int aGridY )
{
    Pad ep;
    ep.number = aNumber;
    ep.kind = Pad::EXPOSED;
    ep.shape = Pad::RECT;
    ep.w = aW;
    ep.h = aH;
    aFp.pads.push_back( ep );

    double k = std::sqrt( std::max( 0.05, std::min( 1.0, aCoverage ) ) );
    int    nx = aGridX > 0 ? aGridX : std::max( 1, (int) std::ceil( aW * k / kMaxPasteOpening - 1e-9 ) );
    int    ny = aGridY > 0 ? aGridY : std::max( 1, (int) std::ceil( aH * k / kMaxPasteOpening - 1e-9 ) );
    // openings of the reduced size on a 0.01 mm pitch, centred: the pitch is the opening plus
    // its share of the gap, rounded as the KiCad library does it (the same float steps)
    double swRaw = roundEvenRaw( k * aW / nx, 0.01 );
    double shRaw = roundEvenRaw( k * aH / ny, 0.01 );
    double pitchX = roundEvenRaw( swRaw + ( aW - swRaw * nx ) / nx, 0.01 );
    double pitchY = roundEvenRaw( shRaw + ( aH - shRaw * ny ) / ny, 0.01 );
    double sw = clean( swRaw );
    double sh = clean( shRaw );

    for( int i = 0; i < nx; ++i )
    {
        for( int j = 0; j < ny; ++j )
        {
            Pad p;
            p.kind = Pad::PASTE;
            p.x = clean( ( i - ( nx - 1 ) / 2.0 ) * pitchX );
            p.y = clean( ( j - ( ny - 1 ) / 2.0 ) * pitchY );
            p.w = sw;
            p.h = sh;
            aFp.pads.push_back( p );
        }
    }

    setCornerRatios( aFp.pads, Pad::PASTE );
}

/// Smallest gap between two copper pads (rectangles; circles as their squares).
double smallestPadGap( const std::vector<Pad>& aPads )
{
    double best = 1e9;

    for( size_t i = 0; i < aPads.size(); ++i )
    {
        if( aPads[i].kind == Pad::PASTE )
            continue;

        Box a = aPads[i].Bounds();

        for( size_t j = i + 1; j < aPads.size(); ++j )
        {
            if( aPads[j].kind == Pad::PASTE )
                continue;

            Box    b = aPads[j].Bounds();
            double dx = std::max( 0.0, std::max( a.x0 - b.x1, b.x0 - a.x1 ) );
            double dy = std::max( 0.0, std::max( a.y0 - b.y1, b.y0 - a.y1 ) );
            best = std::min( best, std::sqrt( dx * dx + dy * dy ) );
        }
    }

    return best;
}

/// Lead positions that carry a pin (1-based position numbers, deleted ones left out).
bool keptPositions( const PackageSpec& aSpec, int aCount, std::vector<int>& aKept, std::string& aError )
{
    std::set<int> deleted;

    for( int d : aSpec.deletedPins )
    {
        if( d < 1 || d > aCount )
        {
            aError = TrF( "Pin {0} cannot be left out: the package has no such position", { std::to_string( d ) } );
            return false;
        }

        deleted.insert( d );
    }

    for( int i = 1; i <= aCount; ++i )
    {
        if( !deleted.count( i ) )
            aKept.push_back( i );
    }

    if( aKept.empty() )
    {
        aError = Tr( "The package has no pins" );
        return false;
    }

    return true;
}

/// Silk screen of an SMD package: the body outline clear of the pads and a pin 1 triangle, above
/// pad 1 (dual rows) or beyond its outer end (quad).
void addSmdSilk( Fp& fp, const Box& aBody, bool aDual )
{
    std::vector<Box> keepouts;

    for( const Pad& p : fp.pads )
    {
        if( p.kind != Pad::PASTE )
            keepouts.push_back( p.Bounds().Grown( kSilkPadClearance + kSilkWidth / 2 ) );
    }

    addSilkOutline( fp, aBody.Grown( kSilkFabOffset ), keepouts );

    const Pad& p1 = fp.pads.front();
    Box        b1 = p1.Bounds();
    double     clear = kSilkPadClearance + kSilkWidth / 2;
    Poly       marker{ {}, "F.SilkS", kSilkWidth, true };

    if( aDual )
    {
        double tip = b1.y0 - clear;
        marker.pts = { { p1.x, tip }, { p1.x - kMarkerWidth / 2, tip - kMarkerHeight }, { p1.x + kMarkerWidth / 2, tip - kMarkerHeight } };
    }
    else
    {
        double tip = b1.x0 - clear;
        marker.pts = { { tip, p1.y }, { tip - kMarkerHeight, p1.y - kMarkerWidth / 2 }, { tip - kMarkerHeight, p1.y + kMarkerWidth / 2 } };
    }

    fp.polys.push_back( marker );
}

/// An open polyline as line segments.
void addPolyline( Fp& fp, const std::vector<std::pair<double, double>>& aPts, const char* aLayer, double aWidth )
{
    for( size_t i = 1; i < aPts.size(); ++i )
        fp.lines.push_back( { aPts[i - 1].first, aPts[i - 1].second, aPts[i].first, aPts[i].second, aLayer, aWidth } );
}

/// Chips: a known size fills in the body and terminals; dimensions given in the spec win.
bool completeChip( PackageSpec& s, int aPins, std::string& aError )
{
    if( aPins != 0 && aPins != 2 )
    {
        aError = Tr( "A chip part has two terminals" );
        return false;
    }

    if( !s.size.empty() )
    {
        const ChipSize* chip = findChipSize( s.family[0], s.size );

        if( !chip )
        {
            aError = TrF( "Unknown chip size: {0}", { s.size } );
            return false;
        }

        s.size = chip->imperial;
        s.sizeMetric = chip->metric;
        s.chipSmall = chip->small;
        s.chipPaste = chip->paste;

        if( !s.bodyX.IsSet() )
            s.bodyX = chip->length;

        if( !s.bodyY.IsSet() )
            s.bodyY = chip->width;

        if( !s.leadLength.IsSet() && !s.termSpacing.IsSet() )
        {
            s.leadLength = chip->terminal;
            s.termSpacing = chip->spacing;
        }
    }
    else if( s.bodyX.IsSet() )
    {
        // below 0603 (1.6 mm long) the smaller IPC allowances apply, 0201 and less get less paste
        s.chipSmall = s.bodyX.nom < 1.4;
        s.chipPaste = s.bodyX.nom < 0.8;
    }

    if( !s.bodyX.IsSet() || !s.bodyY.IsSet() )
    {
        aError = Tr( "The body size is missing" );
        return false;
    }

    if( !s.leadLength.IsSet() && !s.termSpacing.IsSet() )
    {
        aError = Tr( "The terminal length is needed" );
        return false;
    }

    s.pinsX = 0;
    s.pinsY = 1;
    s.deletedPins.clear();
    return true;
}

/// TO-252 style: lead positions, the tab number and what the series' land pattern fills in.
bool completeTab( PackageSpec& s, int aPins, std::string& aError )
{
    if( s.pinsY == 0 )
        s.pinsY = aPins > 0 ? aPins : 3;

    s.pinsX = 0;

    if( s.pinsY < 2 || s.pinsY > 40 )
    {
        aError = Tr( "The pin count is missing or does not fit the package" );
        return false;
    }

    if( s.cutCentre && s.pinsY % 2 == 0 )
    {
        aError = Tr( "Only an odd number of leads has a centre lead to cut" );
        return false;
    }

    const TabSeries*  series = nullptr;
    const TabVariant* variant = nullptr;

    for( const TabSeries& ts : kTabSeries )
    {
        if( s.family == ts.family )
            series = &ts;
    }

    if( series )
    {
        for( const TabVariant& v : series->variants )
        {
            if( v.pins == s.pinsY )
                variant = &v;
        }
    }

    if( variant && ( s.pitch <= 0 || std::fabs( s.pitch - variant->pitch ) < 1e-9 ) )
    {
        s.pitch = variant->pitch;

        if( s.leadPadX <= 0 )
            s.leadPadX = variant->padX;

        if( s.leadPadY <= 0 )
            s.leadPadY = variant->padY;

        if( !s.leadLength.IsSet() )
            s.leadLength = TolDim::Exact( variant->pinX );

        if( !s.leadWidth.IsSet() )
            s.leadWidth = TolDim::Exact( variant->pinY );
    }

    if( series )
    {
        if( s.landLength <= 0 )
            s.landLength = series->landLength;

        if( s.tabPadX <= 0 )
            s.tabPadX = series->tabPadX;

        if( s.tabPadY <= 0 )
            s.tabPadY = series->tabPadY;

        if( !s.spanX.IsSet() )
            s.spanX = TolDim::Exact( series->deviceX );

        if( !s.bodyX.IsSet() )
            s.bodyX = TolDim::Exact( series->bodyX );

        if( !s.bodyY.IsSet() )
            s.bodyY = TolDim::Exact( series->bodyY );

        if( !s.tabLength.IsSet() )
            s.tabLength = TolDim::Exact( series->tabX );

        if( !s.tabWidth.IsSet() )
            s.tabWidth = TolDim::Exact( series->tabY );

        if( !s.hasTabProject )
        {
            s.tabProject = series->tabProject;
            s.hasTabProject = true;
        }
    }

    if( s.pitch <= 0 || s.leadPadX <= 0 || s.leadPadY <= 0 || s.tabPadX <= 0 || s.tabPadY <= 0 || s.landLength <= 0 )
    {
        aError = Tr( "The land pattern is needed: lead pad, tab pad and land length from the datasheet" );
        return false;
    }

    if( !s.bodyX.IsSet() || !s.bodyY.IsSet() )
    {
        aError = Tr( "The body size is missing" );
        return false;
    }

    // a device outline the datasheet does not give: leads as long as their pads, tab under the body
    if( !s.leadLength.IsSet() )
        s.leadLength = TolDim::Exact( s.leadPadX );

    if( !s.leadWidth.IsSet() )
        s.leadWidth = TolDim::Exact( clean( s.leadPadY * 0.6 ) );

    if( !s.tabWidth.IsSet() )
        s.tabWidth = TolDim::Exact( std::min( s.bodyY.nom, s.tabPadY ) );

    if( !s.tabLength.IsSet() )
        s.tabLength = TolDim::Exact( std::min( s.bodyX.nom, s.tabPadX ) );

    if( !s.spanX.IsSet() )
        s.spanX = TolDim::Exact( s.bodyX.nom + s.leadLength.nom + ( s.hasTabProject ? std::max( 0.0, s.tabProject ) : 0.0 ) );

    if( !s.hasTabProject )
    {
        s.tabProject = clean( s.spanX.nom - s.bodyX.nom - s.leadLength.nom );
        s.hasTabProject = true;
    }

    if( s.tabPin <= 0 )
        s.tabPin = s.cutCentre ? 1 + s.pinsY / 2 : s.pinsY + 1;

    return true;
}

/// Fill in what a spec leaves to defaults: positions per side, SOT-23 pin layouts, spans of
/// no-lead packages, DIP row spacing and holes.
bool completeSpec( PackageSpec& s, PackageClass c, int aPins, std::string& aError )
{
    if( c == PackageClass::CHIP )
        return completeChip( s, aPins, aError );

    if( c == PackageClass::TAB_SMD )
        return completeTab( s, aPins, aError );

    if( c == PackageClass::GULLWING_TAB )
    {
        // SOT-223: "pins" counts the leads; the tab gets the next number unless told otherwise
        if( s.pinsY == 0 )
            s.pinsY = aPins > 0 ? aPins : 3;

        if( s.pitch <= 0 )
            s.pitch = 2.3;

        if( s.tabPin <= 0 )
            s.tabPin = s.pinsY + 1;

        if( !s.tabWidth.IsSet() )
        {
            aError = Tr( "The tab width is needed" );
            return false;
        }
    }

    bool dual = c == PackageClass::GULLWING_DUAL || c == PackageClass::NOLEAD_DUAL || c == PackageClass::THT_DUAL
                || c == PackageClass::GULLWING_TAB;

    if( s.family.rfind( "SOT-23", 0 ) == 0 && s.pinsY == 0 && s.deletedPins.empty() && aPins > 0 )
    {
        // SOT-23 layouts: three positions a side for 3, 5 and 6 pins, four for 8
        if( aPins == 3 )
            s.deletedPins = { 2, 4, 6 };
        else if( aPins == 5 )
            s.deletedPins = { 5 };

        s.pinsY = aPins == 8 ? 4 : 3;
    }

    if( s.pinsX == 0 && s.pinsY == 0 && aPins > 0 )
    {
        int positions = aPins + (int) s.deletedPins.size();

        if( dual && positions % 2 == 0 )
        {
            s.pinsY = positions / 2;
        }
        else if( !dual && positions % 4 == 0 )
        {
            s.pinsX = s.pinsY = positions / 4;
        }
        else
        {
            aError = TrF( "{0} pins do not fit this package", { std::to_string( aPins ) } );
            return false;
        }
    }

    if( dual )
        s.pinsX = 0;

    if( s.pinsY < 1 || ( !dual && s.pinsX < 1 ) || s.pinsX > 500 || s.pinsY > 500 )
    {
        aError = Tr( "The pin count is missing or does not fit the package" );
        return false;
    }

    if( c == PackageClass::THT_DUAL )
    {
        if( s.pitch <= 0 )
            s.pitch = 2.54;

        if( s.rowSpacing <= 0 )
            s.rowSpacing = 7.62;

        if( s.drill <= 0 )
            s.drill = 0.8;

        if( s.padDiameter <= 0 )
            s.padDiameter = std::max( 1.6, s.drill + 0.5 );

        if( !s.bodyX.IsSet() )
            s.bodyX = TolDim::Exact( s.rowSpacing - 1.27 );

        if( !s.bodyY.IsSet() )
            s.bodyY = TolDim::Exact( s.pinsY * s.pitch );
    }

    if( s.pitch <= 0 )
    {
        aError = Tr( "The pitch must be greater than zero" );
        return false;
    }

    if( !s.bodyX.IsSet() )
    {
        aError = Tr( "The body size is missing" );
        return false;
    }

    if( !s.bodyY.IsSet() )
        s.bodyY = s.bodyX;

    if( c == PackageClass::NOLEAD_DUAL || c == PackageClass::NOLEAD_QUAD )
    {
        // terminals reach the body edge unless they are pulled back
        s.spanX = { s.bodyX.min - 2 * s.pullBack, s.bodyX.nom - 2 * s.pullBack, s.bodyX.max - 2 * s.pullBack };
        s.spanY = { s.bodyY.min - 2 * s.pullBack, s.bodyY.nom - 2 * s.pullBack, s.bodyY.max - 2 * s.pullBack };
    }
    else if( c == PackageClass::GULLWING_QUAD && !s.spanY.IsSet() )
    {
        s.spanY = s.spanX;
    }

    if( c != PackageClass::THT_DUAL )
    {
        if( !s.leadLength.IsSet() || !s.leadWidth.IsSet() || !s.spanX.IsSet() )
        {
            aError = c == PackageClass::GULLWING_DUAL || c == PackageClass::GULLWING_QUAD || c == PackageClass::GULLWING_TAB
                             ? Tr( "The lead span, lead length and lead width are needed" )
                             : Tr( "The terminal length and width are needed" );
            return false;
        }
    }

    if( s.epX.IsSet() && !s.epY.IsSet() )
        s.epY = s.epX;

    return true;
}

/// SMD packages: IPC lands on two or four sides, optional exposed pad.
bool buildSmd( const PackageSpec& s, PackageClass c, Fp& fp, std::vector<std::string>& aWarnings,
               std::string& aError )
{
    Offsets o = smdOffsets( c, s );
    Land    lx = ipcLand( s.spanX, s.leadLength, s.leadWidth, o );
    Land    ly = s.pinsX > 0 ? ipcLand( s.spanY, s.leadLength, s.leadWidth, o ) : Land();
    bool    ep = s.epX.IsSet();

    if( s.handSolder )
    {
        lx.Z += kHandSolderExtra;

        if( s.pinsX > 0 )
            ly.Z += kHandSolderExtra;
    }

    if( ep )
    {
        // keep the pads clear of the exposed pad: their inner ends move out
        lx.G = std::max( lx.G, clean( s.epX.nom + 2 * kEpClearance ) );

        if( s.pinsX > 0 )
            ly.G = std::max( ly.G, clean( s.epY.nom + 2 * kEpClearance ) );
    }

    if( lx.G >= lx.Z || ( s.pinsX > 0 && ly.G >= ly.Z ) )
    {
        aError = ep ? Tr( "The exposed pad leaves no room for the pads" )
                    : Tr( "The pads of opposite rows would overlap: check the lead span and lead length" );
        return false;
    }

    if( lx.G <= 0 || ( s.pinsX > 0 && ly.G <= 0 ) )
    {
        aError = Tr( "The pads of opposite rows would overlap: check the lead span and lead length" );
        return false;
    }

    if( lx.X >= s.pitch )
    {
        aError = Tr( "The pads would be as wide as the pitch: check the lead width" );
        return false;
    }

    int                  positions = 2 * ( s.pinsX + s.pinsY );
    std::vector<int>     kept;
    std::vector<LeadPos> pos = leadPositions( s.pinsX, s.pinsY, s.pitch, ( lx.Z + lx.G ) / 4, ( ly.Z + ly.G ) / 4 );

    if( !keptPositions( s, positions, kept, aError ) )
        return false;

    int number = 0;

    for( int p : kept )
    {
        const LeadPos& lp = pos[(size_t) p - 1];
        Pad            pad;
        pad.number = std::to_string( ++number );
        pad.x = clean( lp.x );
        pad.y = clean( lp.y );
        bool across = lp.side == 0 || lp.side == 2;
        pad.w = clean( across ? ( lx.Z - lx.G ) / 2 : ly.X );
        pad.h = clean( across ? lx.X : ( ly.Z - ly.G ) / 2 );
        fp.pads.push_back( pad );
    }

    setCornerRatios( fp.pads, Pad::SMD );

    if( ep )
        addExposedPad( fp, std::to_string( number + 1 ), s.epX.nom, s.epY.nom, s.pasteCoverage, s.pasteGridX,
                       s.pasteGridY );

    double gap = smallestPadGap( fp.pads );

    if( gap < kMinPadGap )
        aWarnings.push_back( TrF( "Pads are only {0} mm apart; check the lead width", { num( gap ) } ) );

    // courtyard around the pad rows, the exposed pad and the body
    Box              body{ -s.bodyX.nom / 2, -s.bodyY.nom / 2, s.bodyX.nom / 2, s.bodyY.nom / 2 };
    std::vector<Box> boxes = { body };
    Box              rowsX{ 1e9, 1e9, -1e9, -1e9 }, rowsY{ 1e9, 1e9, -1e9, -1e9 };
    bool             haveX = false, haveY = false;

    for( size_t i = 0; i < fp.pads.size(); ++i )
    {
        const Pad& p = fp.pads[i];

        if( p.kind == Pad::PASTE )
            continue;

        if( p.kind == Pad::EXPOSED )
        {
            boxes.push_back( p.Bounds() );
            continue;
        }

        const LeadPos& lp = pos[(size_t) kept[i] - 1];

        if( lp.side == 0 || lp.side == 2 )
        {
            rowsX.Merge( p.Bounds() );
            haveX = true;
        }
        else
        {
            rowsY.Merge( p.Bounds() );
            haveY = true;
        }
    }

    // both rows of a pair as one box, symmetric like the land pattern
    if( haveX )
        boxes.push_back( { -lx.Z / 2, std::min( rowsX.y0, -rowsX.y1 ), lx.Z / 2, std::max( rowsX.y1, -rowsX.y0 ) } );

    if( haveY )
        boxes.push_back( { std::min( rowsY.x0, -rowsY.x1 ), -ly.Z / 2, std::max( rowsY.x1, -rowsY.x0 ), ly.Z / 2 } );

    addCourtyard( fp, boxes, o.courtyard, false );
    addFabBody( fp, body );
    placeFabText( fp, body );
    addSmdSilk( fp, body, c == PackageClass::GULLWING_DUAL || c == PackageClass::NOLEAD_DUAL );
    return true;
}

/// DIP: round pads (pin 1 rounded square) in two rows, pin 1 at the origin as in KiCad.
bool buildDip( const PackageSpec& s, Fp& fp, std::vector<std::string>& aWarnings, std::string& aError )
{
    fp.tht = true;

    if( s.drill >= s.padDiameter )
    {
        aError = Tr( "The hole must be smaller than the pad" );
        return false;
    }

    std::vector<int> kept;

    if( !keptPositions( s, 2 * s.pinsY, kept, aError ) )
        return false;

    int number = 0;

    for( int p : kept )
    {
        bool left = p <= s.pinsY;
        int  i = left ? p - 1 : 2 * s.pinsY - p;
        Pad  pad;
        pad.number = std::to_string( ++number );
        pad.kind = Pad::THT;
        pad.shape = number == 1 ? Pad::ROUNDRECT : Pad::CIRCLE;
        pad.x = left ? 0.0 : s.rowSpacing;
        pad.y = clean( i * s.pitch );
        pad.w = pad.h = s.padDiameter;
        pad.drill = s.drill;
        pad.rratio = number == 1 ? std::round( std::min( kCornerRadius, kCornerRatio * s.padDiameter ) / s.padDiameter * 1e6 ) / 1e6
                                 : 0.0;
        fp.pads.push_back( pad );
    }

    double gap = smallestPadGap( fp.pads );

    if( gap < kMinPadGap )
        aWarnings.push_back( TrF( "Pads are only {0} mm apart; check the lead width", { num( gap ) } ) );

    double cx = s.rowSpacing / 2;
    double cy = ( s.pinsY - 1 ) * s.pitch / 2;
    Box    body{ cx - s.bodyX.nom / 2, cy - s.bodyY.nom / 2, cx + s.bodyX.nom / 2, cy + s.bodyY.nom / 2 };
    double r = s.padDiameter / 2;
    Box    pads{ -r, -r, s.rowSpacing + r, ( s.pinsY - 1 ) * s.pitch + r };

    addCourtyard( fp, { pads, body }, ipcOffsets( PackageClass::THT_DUAL, s.pitch, s.density ).courtyard, true );
    addFabBody( fp, body );
    placeFabText( fp, body );

    // silk between the pad rows (allowed under a through-hole part), notch at the pin 1 end
    double x0 = r + kSilkPadClearance + kSilkWidth / 2;
    double x1 = s.rowSpacing - x0;
    double y0 = body.y0 - kSilkFabOffset;
    double y1 = body.y1 + kSilkFabOffset;

    if( x1 - x0 > 2.0 + 2 * kSilkMinLength )
    {
        fp.lines.push_back( { x0, y0, cx - 1.0, y0, "F.SilkS", kSilkWidth } );
        fp.lines.push_back( { cx + 1.0, y0, x1, y0, "F.SilkS", kSilkWidth } );
        fp.arcs.push_back( { cx - 1.0, y0, cx, y0 + 1.0, cx + 1.0, y0, "F.SilkS", kSilkWidth } );
    }
    else if( x1 > x0 )
    {
        fp.lines.push_back( { x0, y0, x1, y0, "F.SilkS", kSilkWidth } );
    }

    if( x1 > x0 )
    {
        fp.lines.push_back( { x1, y0, x1, y1, "F.SilkS", kSilkWidth } );
        fp.lines.push_back( { x1, y1, x0, y1, "F.SilkS", kSilkWidth } );
        fp.lines.push_back( { x0, y1, x0, y0, "F.SilkS", kSilkWidth } );
    }

    return true;
}

/// Two-terminal chip: pad 1 at -x, pad 2 at +x, drawn as the KiCad library draws R, C and L.
bool buildChip( const PackageSpec& s, Fp& fp, std::string& aError )
{
    Offsets o = chipOffsets( s.chipSmall, s.density );
    Land    land = chipLand( s, o, s.chipSmall ? 0.02 : 0.05 );

    if( s.handSolder )
        land.Z += kHandSolderExtra;

    if( land.G <= 0 || land.G >= land.Z || land.X <= 0 )
    {
        aError = Tr( "The pads of a chip would overlap: check the body length and terminal length" );
        return false;
    }

    double    padW = ( land.Z - land.G ) / 2;
    double    padX = ( land.Z + land.G ) / 4;
    Pad::Kind kind = s.chipPaste ? Pad::EXPOSED : Pad::SMD;

    for( int i = 0; i < 2; ++i )
    {
        Pad pad;
        pad.number = i == 0 ? "1" : "2";
        pad.kind = kind;
        pad.x = i == 0 ? -padX : padX;
        pad.w = padW;
        pad.h = land.X;
        fp.pads.push_back( pad );
    }

    setCornerRatios( fp.pads, kind );

    if( s.chipPaste )
    {
        // the smallest chips: paste 10 % smaller on every side and pulled away from the centre
        double reduce = ( 1 - kChipPasteRatio ) * padW;
        double z = land.Z - 2 * reduce;
        double g = land.G + ( 2 * reduce + 2 * kChipPasteHeel );

        for( int i = 0; i < 2; ++i )
        {
            Pad paste;
            paste.kind = Pad::PASTE;
            paste.x = ( i == 0 ? -1 : 1 ) * ( z + g ) / 4;
            paste.w = ( z - g ) / 2;
            paste.h = land.X * kChipPasteRatio;
            fp.pads.push_back( paste );
        }

        setCornerRatios( fp.pads, Pad::PASTE );
    }

    if( s.handSolder )
    {
        char buf[64];
        std::snprintf( buf, sizeof( buf ), "_Pad%.2fx%.2fmm_HandSolder", padW, land.X );
        fp.nameSuffix = buf;
    }

    // courtyard: a rectangle around the pads and the body width
    double hx = roundOut( padX + padW / 2 + o.courtyard, kCourtyardGrid );
    double hy = roundOut( std::max( land.X, s.bodyY.nom ) / 2 + o.courtyard, kCourtyardGrid );
    fp.rects.push_back( { { -hx, -hy, hx, hy }, "F.CrtYd", kCourtyardWidth } );
    fp.refX = fp.valueX = 0.0;
    fp.refY = -hy - kTextGap;
    fp.valueY = hy + kTextGap;

    Box body{ -s.bodyX.nom / 2, -s.bodyY.nom / 2, s.bodyX.nom / 2, s.bodyY.nom / 2 };
    fp.rects.push_back( { body, "F.Fab", kFabWidth } );
    placeFabText( fp, body );

    // silk: a line above and below the body, ending clear of the pads' rounded corners; when the
    // usual clearance leaves too little, a smaller one, else none (KiCad's rule for small parts)
    double silkY = s.bodyY.nom / 2 + kSilkFabOffset;
    double radius = std::min( kCornerRadius, kCornerRatio * std::min( padW, land.X ) );
    double rc = land.X / 2 - radius;

    for( double offset : { kSilkWidth / 2 + kSilkPadClearance, kSilkWidth / 2 + kChipSilkClearance } )
    {
        double x;

        if( rc < silkY )
        {
            double dr = silkY - rc;
            double r = radius + offset;

            if( std::round( dr * 1e6 ) >= std::round( r * 1e6 ) )
                x = s.bodyX.nom / 2;
            else
                x = padX - ( padW / 2 - ( radius - std::sqrt( r * r - dr * dr ) ) );
        }
        else
        {
            x = padX - ( padW / 2 + offset );
        }

        if( x < kSilkMinLength / 2 )
            continue;

        x = std::min( x, s.bodyX.nom / 2 );
        fp.lines.push_back( { -x, -silkY, x, -silkY, "F.SilkS", kSilkWidth } );
        fp.lines.push_back( { -x, silkY, x, silkY, "F.SilkS", kSilkWidth } );
        break;
    }

    return true;
}

/// SOT-223: IPC gull-wing lands, the leads on the left and the wide tab lead centred on the right.
bool buildGullwingTab( const PackageSpec& s, Fp& fp, std::vector<std::string>& aWarnings, std::string& aError )
{
    Offsets o = smdOffsets( PackageClass::GULLWING_DUAL, s );
    Land    lead = ipcLand( s.spanX, s.leadLength, s.leadWidth, o );
    Land    tab = ipcLand( s.spanX, s.leadLength, s.tabWidth, o );

    if( s.handSolder )
    {
        lead.Z += kHandSolderExtra;
        tab.Z += kHandSolderExtra;
    }

    if( lead.G <= 0 || lead.G >= lead.Z )
    {
        aError = Tr( "The pads of opposite rows would overlap: check the lead span and lead length" );
        return false;
    }

    if( lead.X >= s.pitch )
    {
        aError = Tr( "The pads would be as wide as the pitch: check the lead width" );
        return false;
    }

    double row = ( lead.Z + lead.G ) / 4;
    double w = ( lead.Z - lead.G ) / 2;

    for( int i = 0; i < s.pinsY; ++i )
    {
        Pad pad;
        pad.number = std::to_string( i + 1 );
        pad.x = -row;
        pad.y = clean( ( i - ( s.pinsY - 1 ) / 2.0 ) * s.pitch );
        pad.w = w;
        pad.h = lead.X;
        fp.pads.push_back( pad );
    }

    Pad tabPad;
    tabPad.number = std::to_string( s.tabPin );
    tabPad.x = row;
    tabPad.w = w;
    tabPad.h = tab.X;
    fp.pads.push_back( tabPad );
    setCornerRatios( fp.pads, Pad::SMD );

    double gap = smallestPadGap( fp.pads );

    if( gap < kMinPadGap )
        aWarnings.push_back( TrF( "Pads are only {0} mm apart; check the lead width", { num( gap ) } ) );

    Box body{ -s.bodyX.nom / 2, -s.bodyY.nom / 2, s.bodyX.nom / 2, s.bodyY.nom / 2 };
    Box rows{ -lead.Z / 2, 1e9, lead.Z / 2, -1e9 };

    for( const Pad& p : fp.pads )
    {
        rows.y0 = std::min( rows.y0, p.Bounds().y0 );
        rows.y1 = std::max( rows.y1, p.Bounds().y1 );
    }

    rows.y0 = std::min( rows.y0, -rows.y1 );
    rows.y1 = -rows.y0;
    addCourtyard( fp, { body, rows }, o.courtyard, false );
    addFabBody( fp, body );
    placeFabText( fp, body );
    addSmdSilk( fp, body, true );
    return true;
}

/// TO-252 style: the recommended land pattern (lead pads, tab pad, overall length), tab paste
/// in four openings, origin at the body centre, as the KiCad library generates DPAKs.
bool buildTabSmd( const PackageSpec& s, Fp& fp, std::string& aError )
{
    int    n = s.pinsY;
    int    centre = 1 + n / 2;
    double devX = s.spanX.nom;
    double bodyX = s.bodyX.nom;
    double bodyY = s.bodyY.nom;
    double proj = s.tabProject;
    double shift = 0.0;

    if( proj < 0 )
    {
        // a tab inside the body: the drawing moves so that the tab sits on its pad
        double tabRight = devX / 2 + std::min( 0.0, proj );
        shift = ( s.landLength - s.tabPadX ) / 2 - ( tabRight - s.tabLength.nom / 2 );
    }

    double origin = devX / 2 - std::max( 0.0, proj ) + shift - bodyX / 2;
    double pad1X = s.leadPadX / 2 - s.landLength / 2;
    double pad1Y = -s.pitch * ( n - 1 ) / 2.0;
    double tabX = ( s.landLength - s.tabPadX ) / 2;

    if( s.leadPadX + s.tabPadX >= s.landLength )
    {
        aError = Tr( "The lead pads and the tab pad overlap: check the land length" );
        return false;
    }

    if( s.leadPadY >= s.pitch )
    {
        aError = Tr( "The pads would be as wide as the pitch: check the lead width" );
        return false;
    }

    double extra = s.handSolder ? kHandSolderExtra : 0.0;

    for( int pin = 1; pin <= n; ++pin )
    {
        if( s.cutCentre && pin == centre )
            continue;

        Pad pad;
        pad.number = std::to_string( pin );
        pad.x = pad1X - origin - extra / 2;
        pad.y = pad1Y + ( pin - 1 ) * s.pitch;
        pad.w = s.leadPadX + extra;
        pad.h = s.leadPadY;
        fp.pads.push_back( pad );
    }

    setCornerRatios( fp.pads, Pad::SMD );

    Pad tab;
    tab.number = std::to_string( s.tabPin );
    tab.kind = Pad::EXPOSED;
    tab.x = tabX - origin;
    tab.w = s.tabPadX;
    tab.h = s.tabPadY;
    fp.pads.push_back( tab );
    setCornerRatios( fp.pads, Pad::EXPOSED );

    double g = s.pasteGutter;
    double px = ( s.tabPadX - g ) / 2;
    double py = ( s.tabPadY - g ) / 2;
    double ox = ( px + g ) / 2;
    double oy = ( py + g ) / 2;

    for( int i = 0; i < 4; ++i )
    {
        Pad paste;
        paste.kind = Pad::PASTE;
        paste.x = tabX + ( i % 2 ? ox : -ox ) - origin;
        paste.y = i < 2 ? -oy : oy;
        paste.w = px;
        paste.h = py;
        fp.pads.push_back( paste );
    }

    setCornerRatios( fp.pads, Pad::PASTE );

    // courtyard: the land pattern or the device, whichever reaches further
    double left = std::min( -devX / 2 + shift, -s.landLength / 2 - extra ) - kTabCourtyard;
    double right = std::max( devX / 2 + shift, s.landLength / 2 ) + kTabCourtyard;
    double offY = kTabCourtyard + std::max( { s.tabPadY, bodyY, 2.0 * pad1Y + s.leadPadY } ) / 2.0;
    Box    cy{ std::floor( ( left - origin ) / kCourtyardGrid ) * kCourtyardGrid, std::floor( -offY / kCourtyardGrid ) * kCourtyardGrid,
               std::ceil( ( right - origin ) / kCourtyardGrid ) * kCourtyardGrid, std::ceil( offY / kCourtyardGrid ) * kCourtyardGrid };
    fp.rects.push_back( { cy, "F.CrtYd", kCourtyardWidth } );
    fp.refX = fp.valueX = 0.0;
    fp.refY = -( offY + 1.0 );
    fp.valueY = offY + 1.0;
    fp.fabX = fp.fabY = 0.0;
    fp.fabSize = 1.0;
    fp.fabThickness = 0.15;

    // fab: the tab sticking out on the right, the body with its pin 1 corner, the leads
    double tabTop = s.tabWidth.nom / 2;

    if( proj > 0 )
    {
        double r = devX / 2 + shift - origin;
        addPolyline( fp, { { r - proj, -tabTop }, { r, -tabTop }, { r, tabTop }, { r - proj, tabTop } }, "F.Fab", kFabWidth );
    }

    double bx = bodyX / 2;
    double by = bodyY / 2;
    double corner = 1.0;
    fp.polys.push_back( { { { bx, -by }, { bx, by }, { -bx, by }, { -bx, -by + corner }, { -bx + corner, -by }, { bx, -by } },
                          "F.Fab",
                          kFabWidth,
                          false } );

    double pinRight = -bx;
    double pinLeft = pinRight - s.leadLength.nom;
    double pinHalf = s.leadWidth.nom / 2;
    double pin1Top = pad1Y - pinHalf;
    double extend = pin1Top < -by + corner ? -by + corner - pin1Top : 0.0;

    for( int pin = 1; pin <= n; ++pin )
    {
        if( s.cutCentre && pin == centre )
            continue;

        double y = pad1Y + ( pin - 1 ) * s.pitch;
        addPolyline( fp, { { pinRight + ( pin == 1 ? extend : 0.0 ), y - pinHalf }, { pinLeft, y - pinHalf },
                           { pinLeft, y + pinHalf }, { pinRight, y + pinHalf } },
                     "F.Fab", kFabWidth );
    }

    // silk: an L at the top and the bottom of the body, ending clear of the tab pad; pin 1 triangle
    double silkRight = by < s.tabPadY / 2 ? tab.x - s.tabPadX / 2 - kSilkPadClearance - kSilkWidth / 2 : bx;
    double silkMiddle = -bx - kTabSilkNudge;
    double silkTop = -by - kTabSilkNudge;
    double silkEnd = pad1Y - s.leadPadY / 2 - 1.5 * kTabSilkNudge;
    addPolyline( fp, { { silkRight, silkTop }, { silkMiddle, silkTop }, { silkMiddle, silkEnd } }, "F.SilkS", kSilkWidth );
    addPolyline( fp, { { silkRight, -silkTop }, { silkMiddle, -silkTop }, { silkMiddle, -silkEnd } }, "F.SilkS", kSilkWidth );

    const Pad& p1 = fp.pads.front();
    double     tip = p1.Bounds().y0 - kSilkPadClearance - kSilkWidth / 2;
    fp.polys.push_back( { { { p1.x, tip }, { p1.x - kMarkerWidth / 2, tip - kMarkerHeight }, { p1.x + kMarkerWidth / 2, tip - kMarkerHeight } },
                          "F.SilkS",
                          kSilkWidth,
                          true } );
    return true;
}

/// Pad numbers a package ends up with (the tab of SOT-223 / TO-252 may share a lead's number).
int padNumbers( const PackageSpec& s, PackageClass c )
{
    switch( c )
    {
    case PackageClass::CHIP: return 2;
    case PackageClass::GULLWING_TAB: return s.pinsY + ( s.tabPin > s.pinsY ? 1 : 0 );
    case PackageClass::TAB_SMD:
    {
        // a cut centre lead leaves its number to the tab
        int  centre = 1 + s.pinsY / 2;
        bool shared = s.tabPin <= s.pinsY && !( s.cutCentre && s.tabPin == centre );
        return s.pinsY - ( s.cutCentre ? 1 : 0 ) + ( shared ? 0 : 1 );
    }
    default: return 2 * ( s.pinsX + s.pinsY ) - (int) s.deletedPins.size();
    }
}

SOut stroke( double aWidth )
{
    SOut s( "stroke" );
    s.Add( "width" ).Num( aWidth );
    s.Add( "type" ).Atom( "solid" );
    return s;
}

SOut effects( double aSize, double aThickness )
{
    SOut e( "effects" );
    SOut& f = e.Add( "font" );
    f.Add( "size" ).Num( aSize ).Num( aSize );
    f.Add( "thickness" ).Num( aThickness );
    return e;
}

std::string writeFootprint( const Fp& fp, const std::string& aName, const std::string& aDescr, const std::string& aTags )
{
    SOut root( "footprint" );
    root.Str( aName );
    root.Add( "version" ).Atom( std::to_string( kFootprintVersion ) );
    root.Add( "generator" ).Str( "netloom" );
    root.Add( "generator_version" ).Str( "0.9" );
    root.Add( "layer" ).Str( "F.Cu" );
    root.Add( "descr" ).Str( aDescr );
    root.Add( "tags" ).Str( aTags );

    auto property = [&]( const char* aKey, const std::string& aValue, double x, double y, const char* aLayer )
    {
        SOut& p = root.Add( "property" );
        p.Str( aKey ).Str( aValue );
        p.Add( "at" ).Num( x ).Num( y ).Num( 0 );
        p.Add( "layer" ).Str( aLayer );
        p.Add( effects( 1.0, 0.15 ) );
    };

    property( "Reference", "REF**", fp.refX, fp.refY, "F.SilkS" );
    property( "Value", aName, fp.valueX, fp.valueY, "F.Fab" );
    root.Add( "attr" ).Atom( fp.tht ? "through_hole" : "smd" );

    for( const Line& l : fp.lines )
    {
        SOut& s = root.Add( "fp_line" );
        s.Add( SXY( "start", clean( l.x0 ), clean( l.y0 ) ) );
        s.Add( SXY( "end", clean( l.x1 ), clean( l.y1 ) ) );
        s.Add( stroke( l.width ) );
        s.Add( "layer" ).Str( l.layer );
    }

    for( const Arc& a : fp.arcs )
    {
        SOut& s = root.Add( "fp_arc" );
        s.Add( SXY( "start", clean( a.sx ), clean( a.sy ) ) );
        s.Add( SXY( "mid", clean( a.mx ), clean( a.my ) ) );
        s.Add( SXY( "end", clean( a.ex ), clean( a.ey ) ) );
        s.Add( stroke( a.width ) );
        s.Add( "layer" ).Str( a.layer );
    }

    for( const Rect& r : fp.rects )
    {
        SOut& s = root.Add( "fp_rect" );
        s.Add( SXY( "start", clean( r.box.x0 ), clean( r.box.y0 ) ) );
        s.Add( SXY( "end", clean( r.box.x1 ), clean( r.box.y1 ) ) );
        s.Add( stroke( r.width ) );
        s.Add( "fill" ).Atom( "no" );
        s.Add( "layer" ).Str( r.layer );
    }

    for( const Poly& p : fp.polys )
    {
        SOut& s = root.Add( "fp_poly" );
        SOut& pts = s.Add( "pts" );

        for( const auto& xy : p.pts )
            pts.Add( SXY( "xy", clean( xy.first ), clean( xy.second ) ) );

        s.Add( stroke( p.width ) );
        s.Add( "fill" ).Atom( p.fill ? "yes" : "no" );
        s.Add( "layer" ).Str( p.layer );
    }

    SOut& text = root.Add( "fp_text" );
    text.Atom( "user" ).Str( "${REFERENCE}" );
    SOut& at = text.Add( "at" );
    at.Num( clean( fp.fabX ) ).Num( clean( fp.fabY ) );

    if( fp.fabAngle != 0.0 )
        at.Num( fp.fabAngle );

    text.Add( "layer" ).Str( "F.Fab" );
    text.Add( effects( fp.fabSize, fp.fabThickness ) );

    for( const Pad& p : fp.pads )
    {
        SOut& s = root.Add( "pad" );
        s.Str( p.number );
        s.Atom( p.kind == Pad::THT ? "thru_hole" : "smd" );
        s.Atom( p.shape == Pad::RECT ? "rect" : p.shape == Pad::CIRCLE ? "circle" : "roundrect" );
        s.Add( SXY( "at", clean( p.x ), clean( p.y ) ) );
        s.Add( SXY( "size", clean( p.w ), clean( p.h ) ) );

        if( p.kind == Pad::THT )
            s.Add( "drill" ).Num( p.drill );

        SOut& layers = s.Add( "layers" );

        switch( p.kind )
        {
        case Pad::SMD: layers.Str( "F.Cu" ).Str( "F.Mask" ).Str( "F.Paste" ); break;
        case Pad::EXPOSED: layers.Str( "F.Cu" ).Str( "F.Mask" ); break;
        case Pad::PASTE: layers.Str( "F.Paste" ); break;
        case Pad::THT: layers.Str( "*.Cu" ).Str( "*.Mask" ); break;
        }

        if( p.shape == Pad::ROUNDRECT )
            s.Add( "roundrect_rratio" ).Num( p.rratio );
    }

    std::string out;
    root.Write( out );
    return out;
}

std::string upper( std::string s )
{
    for( char& ch : s )
        ch = (char) std::toupper( (unsigned char) ch );

    return s;
}

bool readDim( const JValue& aObj, const char* aKey, TolDim& aDim, std::string& aError )
{
    const JValue* v = aObj.Get( aKey );

    if( !v || v->type == JValue::NUL )
        return true;

    TolDim d;

    if( v->type == JValue::NUM )
    {
        d = TolDim::Exact( v->n );
    }
    else if( v->IsArray() && ( v->arr.size() == 2 || v->arr.size() == 3 ) )
    {
        for( const JValue& e : v->arr )
        {
            if( e.type != JValue::NUM )
            {
                aError = aKey;
                return false;
            }
        }

        d.min = v->arr.front().n;
        d.max = v->arr.back().n;
        d.nom = v->arr.size() == 3 ? v->arr[1].n : ( d.min + d.max ) / 2;
    }
    else if( v->IsObject() )
    {
        const JValue* mn = v->Get( "min" );
        const JValue* nm = v->Get( "nom" );
        const JValue* mx = v->Get( "max" );
        const JValue* tl = v->Get( "tol" );
        auto          isNum = []( const JValue* x ) { return x && x->type == JValue::NUM; };

        if( isNum( nm ) && isNum( tl ) )
        {
            d = { nm->n - std::fabs( tl->n ), nm->n, nm->n + std::fabs( tl->n ) };
        }
        else if( isNum( mn ) && isNum( mx ) )
        {
            d = { mn->n, isNum( nm ) ? nm->n : ( mn->n + mx->n ) / 2, mx->n };
        }
        else if( isNum( nm ) )
        {
            d = TolDim::Exact( nm->n );
        }
        else
        {
            aError = aKey;
            return false;
        }
    }
    else
    {
        aError = aKey;
        return false;
    }

    if( !( d.min <= d.nom && d.nom <= d.max ) || d.max <= 0 || d.max > 1000 )
    {
        aError = aKey;
        return false;
    }

    aDim = d;
    return true;
}

} // namespace


bool PackageClassOf( const std::string& aFamily, PackageClass& aClass )
{
    static const char* gullDual[] = { "SOIC", "SO", "SOP", "SSOP", "TSSOP", "MSOP", "VSSOP", "HTSSOP", "HSOP",
                                      "TSOP-II", "SOT-23", "TSOT-23", "SC-70", "SOT-323", "SOT-353", "SOT-363" };
    static const char* gullQuad[] = { "QFP", "LQFP", "TQFP", "VQFP", "HTQFP", "MQFP" };
    static const char* noleadDual[] = { "DFN", "SON", "VSON", "WSON", "USON", "TDFN", "UDFN" };
    static const char* noleadQuad[] = { "QFN", "VQFN", "WQFN", "UQFN", "TQFN", "HVQFN" };
    static const char* tht[] = { "DIP", "PDIP", "CDIP" };
    static const char* chip[] = { "R", "C", "L" };
    static const char* tabSmd[] = { "TO-252", "TO-263", "TO-268", "ATPAK" };

    if( aFamily == "SOT-223" )
    {
        aClass = PackageClass::GULLWING_TAB;
        return true;
    }

    for( const char* f : chip )
    {
        if( aFamily == f )
        {
            aClass = PackageClass::CHIP;
            return true;
        }
    }

    for( const char* f : tabSmd )
    {
        if( aFamily == f )
        {
            aClass = PackageClass::TAB_SMD;
            return true;
        }
    }

    for( const char* f : gullDual )
    {
        if( aFamily == f )
        {
            aClass = PackageClass::GULLWING_DUAL;
            return true;
        }
    }

    for( const char* f : gullQuad )
    {
        if( aFamily == f )
        {
            aClass = PackageClass::GULLWING_QUAD;
            return true;
        }
    }

    for( const char* f : noleadDual )
    {
        if( aFamily == f )
        {
            aClass = PackageClass::NOLEAD_DUAL;
            return true;
        }
    }

    for( const char* f : noleadQuad )
    {
        if( aFamily == f )
        {
            aClass = PackageClass::NOLEAD_QUAD;
            return true;
        }
    }

    for( const char* f : tht )
    {
        if( aFamily == f )
        {
            aClass = PackageClass::THT_DUAL;
            return true;
        }
    }

    return false;
}


bool ParsePackageSpec( const std::string& aJson, PackageSpec& aSpec, std::string& aError )
{
    JValue      root;
    std::string err;

    if( !ParseJson( aJson.data(), aJson.size(), root, err, MAX_LENGTH ) || !root.IsObject() )
    {
        aError = TrF( "Not a valid package description: {0}", { err.empty() ? std::string( "JSON" ) : err } );
        return false;
    }

    PackageSpec s;
    auto        str = [&]( const char* aKey ) -> std::string
    {
        const JValue* v = root.Get( aKey );
        return v && v->IsString() ? v->s : std::string();
    };
    auto number = [&]( const char* aKey, double aDefault ) -> double
    {
        const JValue* v = root.Get( aKey );
        return v ? v->Num( aDefault ) : aDefault;
    };

    s.family = upper( str( "family" ) );

    static const std::pair<const char*, const char*> synonyms[] = {
        { "SOT23", "SOT-23" },  { "SOT223", "SOT-223" }, { "DPAK", "TO-252" },   { "D2PAK", "TO-263" },
        { "DDPAK", "TO-263" },  { "D3PAK", "TO-268" },   { "RESISTOR", "R" },    { "CAPACITOR", "C" },
        { "INDUCTOR", "L" },    { "TO252", "TO-252" },   { "TO263", "TO-263" },  { "TO268", "TO-268" }
    };

    for( const auto& syn : synonyms )
    {
        if( s.family == syn.first )
            s.family = syn.second;
    }

    auto boolean = [&]( const char* aKey ) -> bool
    {
        const JValue* v = root.Get( aKey );
        return v && v->type == JValue::BOOL && v->b;
    };
    auto pair = [&]( const char* aKey, double& aX, double& aY )
    {
        const JValue* v = root.Get( aKey );

        if( v && v->IsArray() && v->arr.size() == 2 )
        {
            aX = std::max( 0.0, v->arr[0].Num( 0 ) );
            aY = std::max( 0.0, v->arr[1].Num( 0 ) );
        }
    };

    s.size = str( "size" );
    s.handSolder = boolean( "hand_solder" );
    s.cutCentre = boolean( "cut_centre" );
    s.tabPin = std::max( 0, (int) number( "tab_pin", 0 ) );
    s.landLength = std::max( 0.0, number( "land_length", 0 ) );
    s.pasteGutter = std::max( 0.0, number( "paste_gutter", 0.3 ) );
    pair( "lead_pad", s.leadPadX, s.leadPadY );
    pair( "tab_pad", s.tabPadX, s.tabPadY );

    if( const JValue* v = root.Get( "tab_project" ) )
    {
        if( v->type == JValue::NUM )
        {
            s.tabProject = v->n;
            s.hasTabProject = true;
        }
    }

    s.pinsX = (int) number( "pins_x", 0 );
    s.pinsY = (int) number( "pins_y", 0 );
    s.pitch = number( "pitch", 0 );
    s.pullBack = std::max( 0.0, number( "pull_back", 0 ) );
    s.pasteCoverage = number( "paste_coverage", 0.65 );
    s.rowSpacing = number( "row_spacing", 0 );
    s.drill = number( "drill", 0 );
    s.padDiameter = number( "pad_diameter", 0 );
    s.name = str( "name" );
    s.description = str( "description" );
    s.tags = str( "tags" );

    std::string density = upper( str( "density" ) );

    if( density == "A" || density == "MOST" )
        s.density = 'A';
    else if( density == "C" || density == "LEAST" )
        s.density = 'C';

    if( const JValue* g = root.Get( "ep_paste_grid" ) )
    {
        if( g->IsArray() && g->arr.size() == 2 )
        {
            s.pasteGridX = std::max( 0, std::min( 20, (int) g->arr[0].Num( 0 ) ) );
            s.pasteGridY = std::max( 0, std::min( 20, (int) g->arr[1].Num( 0 ) ) );
        }
    }

    if( const JValue* d = root.Get( "deleted_pins" ) )
    {
        for( const JValue& e : d->arr )
        {
            if( e.type == JValue::NUM )
                s.deletedPins.push_back( (int) e.n );
        }
    }

    const char* dims[] = { "body_x", "body_y", "lead_span_x", "lead_span_y", "lead_length", "lead_width", "ep_x", "ep_y",
                           "terminal_spacing", "tab_width", "tab_length" };
    TolDim*     targets[] = { &s.bodyX,     &s.bodyY,      &s.spanX, &s.spanY,       &s.leadLength,  &s.leadWidth,
                              &s.epX,       &s.epY,        &s.termSpacing, &s.tabWidth, &s.tabLength };

    for( size_t i = 0; i < sizeof( dims ) / sizeof( dims[0] ); ++i )
    {
        if( !readDim( root, dims[i], *targets[i], err ) )
        {
            aError = TrF( "Not a valid package description: {0}", { err } );
            return false;
        }
    }

    PackageClass c;

    if( !PackageClassOf( s.family, c ) )
    {
        aError = TrF( "Unknown package family: {0}", { s.family.empty() ? std::string( "?" ) : s.family } );
        return false;
    }

    if( !completeSpec( s, c, (int) number( "pins", 0 ), aError ) )
        return false;

    aSpec = s;
    return true;
}


std::string DefaultFootprintName( const PackageSpec& s )
{
    PackageClass c = PackageClass::GULLWING_DUAL;
    PackageClassOf( s.family, c );
    int pins = 2 * ( s.pinsX + s.pinsY ) - (int) s.deletedPins.size();

    if( c == PackageClass::CHIP )
    {
        if( !s.sizeMetric.empty() )
            return s.family + "_" + s.size + "_" + s.sizeMetric + "Metric";

        return s.family + "_" + num( s.bodyX.nom ) + "x" + num( s.bodyY.nom ) + "mm";
    }

    if( c == PackageClass::GULLWING_TAB )
    {
        int tab = s.tabPin > 0 ? s.tabPin : s.pinsY + 1;

        if( s.pinsY == 3 && tab == 4 )
            return "SOT-223";

        std::string name = s.family + "-" + std::to_string( s.pinsY );
        return tab == s.pinsY + 1 ? name : name + "_TabPin" + std::to_string( tab );
    }

    if( c == PackageClass::TAB_SMD )
    {
        // KiCad: TO-252-2 (centre lead cut, the tab takes its number), TO-252-3_TabPin2 / _TabPin4
        if( s.cutCentre )
            return s.family + "-" + std::to_string( s.pinsY - 1 );

        int tab = s.tabPin > 0 ? s.tabPin : s.pinsY + 1;
        return s.family + "-" + std::to_string( s.pinsY ) + "_TabPin" + std::to_string( tab );
    }

    if( c == PackageClass::THT_DUAL )
        return s.family + "-" + std::to_string( pins ) + "_W" + num( s.rowSpacing ) + "mm";

    if( s.family == "SOT-23" )
        return pins == 3 ? std::string( "SOT-23" ) : "SOT-23-" + std::to_string( pins );

    std::string name = s.family + "-" + std::to_string( pins );

    if( s.epX.IsSet() )
        name += "-1EP";

    name += "_" + num( s.bodyX.nom ) + "x" + num( s.bodyY.nom ) + "mm_P" + num( s.pitch ) + "mm";

    if( s.epX.IsSet() )
        name += "_EP" + num( s.epX.nom ) + "x" + num( s.epY.nom ) + "mm";

    return name;
}


bool GenerateFootprint( const PackageSpec& aSpec, GeneratedPart& aOut, std::string& aError )
{
    PackageClass c;

    if( !PackageClassOf( aSpec.family, c ) )
    {
        aError = TrF( "Unknown package family: {0}", { aSpec.family } );
        return false;
    }

    PackageSpec s = aSpec;

    if( !completeSpec( s, c, 0, aError ) )
        return false;

    Fp                       fp;
    std::vector<std::string> warnings;
    bool                     built = false;

    switch( c )
    {
    case PackageClass::THT_DUAL: built = buildDip( s, fp, warnings, aError ); break;
    case PackageClass::CHIP: built = buildChip( s, fp, aError ); break;
    case PackageClass::GULLWING_TAB: built = buildGullwingTab( s, fp, warnings, aError ); break;
    case PackageClass::TAB_SMD: built = buildTabSmd( s, fp, aError ); break;
    default: built = buildSmd( s, c, fp, warnings, aError ); break;
    }

    if( !built )
        return false;

    if( s.handSolder && !fp.tht && fp.nameSuffix.empty() )
        fp.nameSuffix = "_HandSolder";

    std::string name = s.name.empty() ? DefaultFootprintName( s ) + fp.nameSuffix : s.name;
    int         pins = padNumbers( s, c );
    std::string descr = s.description;
    std::string tags = s.tags;

    if( descr.empty() && c == PackageClass::CHIP )
    {
        const char* kind = s.family == "R" ? "Resistor" : s.family == "C" ? "Capacitor" : "Inductor";
        descr = std::string( kind ) + " SMD ";
        descr += s.sizeMetric.empty() ? num( s.bodyX.nom ) + "x" + num( s.bodyY.nom ) + " mm"
                                      : s.size + " (" + s.sizeMetric + " Metric)";
        descr += std::string( ", square (rectangular) end terminal, IPC-7351B density " ) + s.density;
        descr += s.handSolder ? ", elongated pads for hand soldering" : "";
        descr += " (generated by Netloom)";
    }
    else if( descr.empty() && c == PackageClass::TAB_SMD )
    {
        descr = s.family + ", " + std::to_string( pins ) + " Pin, pitch " + num( s.pitch ) + " mm, tab pad "
                + num( s.tabPadX ) + "x" + num( s.tabPadY ) + " mm, land pattern from the datasheet";
        descr += s.handSolder ? ", lead pads lengthened for hand soldering" : "";
        descr += " (generated by Netloom)";
    }

    if( descr.empty() )
    {
        descr = s.family + ", " + std::to_string( pins ) + " Pin";

        if( c != PackageClass::THT_DUAL )
            descr += ", body " + num( s.bodyX.nom ) + "x" + num( s.bodyY.nom ) + " mm";

        descr += ", pitch " + num( s.pitch ) + " mm";

        if( s.epX.IsSet() )
            descr += ", exposed pad " + num( s.epX.nom ) + "x" + num( s.epY.nom ) + " mm";

        if( c != PackageClass::THT_DUAL )
            descr += std::string( " (IPC-7351B density " ) + s.density + ( s.handSolder ? ", hand soldering" : "" )
                     + ", generated by Netloom)";
        else
            descr += ", row spacing " + num( s.rowSpacing ) + " mm (generated by Netloom)";
    }

    if( tags.empty() )
    {
        static const char* classTags[] = { "SO", "QFP", "DFN NoLead", "QFN NoLead", "THT DIP DIL", "", "SOT TabPin", "DPAK TabPin" };

        if( c == PackageClass::CHIP )
            tags = s.family == "R" ? "resistor" : s.family == "C" ? "capacitor" : "inductor";
        else
            tags = s.family + " " + classTags[(int) c];

        if( s.handSolder )
            tags += " handsolder";
    }

    aOut.name = name;
    aOut.text = writeFootprint( fp, name, descr, tags );
    aOut.warnings = warnings;
    return true;
}

} // namespace kp
