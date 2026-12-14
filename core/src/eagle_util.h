/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Helpers shared by the Eagle board and schematic converters: numbers, rotations, text and
 * name conventions of Eagle files, and the arc maths both need.
 */
#ifndef NETLOOM_EAGLE_UTIL_H
#define NETLOOM_EAGLE_UTIL_H

#include "xml.h"

#include <string>
#include <vector>

namespace kp
{
namespace eagle
{

constexpr double PI = 3.14159265358979323846;
constexpr double NM_PER_MM = 1e6;
constexpr double NM_PER_MIL = 25400.0;

/// An Eagle length in nanometres. Millimetres unless the text says "mil" (design rules); the
/// decimal digits are read the way KiCad reads them (exact to the nanometre).
double LengthNm( const std::string& aValue );

/// Attribute aName of aNode as a length in nanometres, or aDefault when it is missing.
double AttrNm( const XmlNode& aNode, const char* aName, double aDefault = 0.0 );

double AttrDouble( const XmlNode& aNode, const char* aName, double aDefault = 0.0 );
int    AttrInt( const XmlNode& aNode, const char* aName, int aDefault = 0 );

/// "yes" / "no" attribute; aDefault when missing.
bool AttrBool( const XmlNode& aNode, const char* aName, bool aDefault );

/// Eagle rotation "[S][M]R<degrees>".
struct Rot
{
    double degrees = 0.0;
    bool   mirror = false;
    bool   spin = false;
};

Rot ParseRot( const std::string& aText );
Rot AttrRot( const XmlNode& aNode, const char* aName = "rot" );

/// Text alignment (KiCad's ETEXT values: the opposite alignment is the negated value).
enum Align
{
    ALIGN_CENTER = 0,
    ALIGN_CENTER_LEFT = 1,
    ALIGN_TOP_CENTER = 2,
    ALIGN_TOP_LEFT = 3,
    ALIGN_TOP_RIGHT = 4,
    ALIGN_CENTER_RIGHT = -1,
    ALIGN_BOTTOM_CENTER = -2,
    ALIGN_BOTTOM_LEFT = -4,
    ALIGN_BOTTOM_RIGHT = -3
};

int ParseAlign( const std::string& aText ); ///< Eagle's default is bottom-left

/// KiCad justification of an alignment: h = -1 left, 0 centre, 1 right; v = -1 top, 0, 1 bottom.
void AlignToJustify( int aAlign, int& aH, int& aV );

/// The alignment of a justification (inverse of AlignToJustify).
int JustifyToAlign( int aH, int aV );

/// Eagle text to KiCad text: ">NAME" -> ${REFERENCE} etc., "!" overbars, "\" escapes.
std::string InterpretText( const std::string& aText );

/// Eagle net name to KiCad: "!" overbars become "~{...}".
std::string EscapeNetName( const std::string& aName );

/// KiCad's ConvertToNewOverbarNotation: "~text~" -> "~{text}".
std::string NewOverbarNotation( const std::string& aText );

/// Characters not allowed in file names replaced by '_' (KiCad's footprint names).
std::string LegalFileName( const std::string& aName );

/// Upper case copy (ASCII).
std::string Upper( const std::string& aText );

/// Angle in [0, 360).
double Normalize360( double aDeg );

/// Angle in (-180, 180].
double Normalize180( double aDeg );

/// A point in KiCad coordinates (nanometres, Y down).
struct P2
{
    double x = 0.0;
    double y = 0.0;
};

/// Eagle coordinates (mm, Y up) of a node's attributes to KiCad nanometres.
P2 AttrXY( const XmlNode& aNode, const char* aX, const char* aY );

/// KiCad RotatePoint: positive angles turn counter-clockwise on a Y-down screen.
P2 RotateKi( const P2& aPt, double aDeg );

/// Centre of an Eagle arc from aStart to aEnd (KiCad coordinates) bending by aCurve degrees
/// (KiCad's ConvertArcCenter). False when the arc is degenerate.
bool ArcCenter( const P2& aStart, const P2& aEnd, double aCurve, P2& aCenter );

/// The point halfway along that arc.
P2 ArcMid( const P2& aStart, const P2& aCenter, double aCurve );

/// Number of segments KiCad uses for an arc (GetArcToSegmentCount, max error 5 um).
int ArcSegments( double aRadiusNm, double aDegrees );

/// A polygon of Eagle vertices ("curve" bends to the next vertex) flattened like KiCad does.
std::vector<P2> PolygonPoints( const XmlNode& aPolygon );

/// Grow a simple polygon by aDist with sharp (mitred) corners.
std::vector<P2> InflatePolygon( const std::vector<P2>& aPts, double aDist );

/// Library key of an Eagle library / element reference: name + "_" + URN asset id.
std::string LibraryKey( const std::string& aName, const std::string& aUrn );

} // namespace eagle
} // namespace kp

#endif
