/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Shared by the footprint and the symbol editor (part_edit.h): reading and changing the tokens
 * of an item the way KiCad writes them.
 */
#ifndef NETLOOM_PART_EDIT_IMPL_H
#define NETLOOM_PART_EDIT_IMPL_H

#include "part_edit.h"
#include "sym_library.h"

#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace kp
{

/// The document items an edit works on, parsed once and written back together.
struct PartEditor::Tree
{
    explicit Tree( Document& aDoc ) :
            doc( aDoc )
    {
    }

    Document& doc;

    Tokens& Root( int aDoc );

    /// The item's tokens; nullptr if it is not there.
    Tokens* At( const Handle& aHandle );

    /// Write the changed items to the document (inside an open step).
    void Write();

private:
    std::map<int, Tokens>      m_trees;
    std::map<int, std::string> m_was;
};

namespace part
{

constexpr int KICAD_8 = 20231100; ///< flags are lists from here on: "(bold yes)"; "(uuid ...)"

/// File order of the members of a list; what is not in it goes to the end.
using Order = std::vector<std::string_view>;

/// Replace the member of the same name, or insert it where KiCad writes it.
void Put( Tokens& aList, Tokens aMember, const Order& aOrder );

/// "(key yes)", "(key)" or a bare "key".
bool Flag( const Tokens& aList, std::string_view aKey );
void DropFlag( Tokens& aList, std::string_view aKey );

/// Replace the k-th argument (Tokens::str), adding it if it is the next one.
void SetArg( Tokens& aList, size_t k, const std::string& aAtom );

/// The k-th argument, a number, as KiCad writes it; "" if there is none.
std::string NumberText( const Tokens* aList, size_t k );

/// What a user typed: a decimal point or comma, within +-aLimit.
bool ParseUserNumber( const std::string& aText, double aLimit, double& aOut, std::string& aError );

/// Position lists ("start", "at", "xy" ...) at any depth through aMap; aQuantum: file resolution.
void MapPoints( Tokens& aList, const std::function<Pt( const Pt& )>& aMap, double aQuantum );
void SetPoint( Tokens& aList, const Pt& aPoint, double aQuantum );
std::string FileNumber( double aValue, double aQuantum );

double NormalAngle( double aDegrees ); ///< 0 <= angle < 360

/// "U7" with aStep 2 -> "U9", "3" -> "5"; texts without a number at the end stay.
std::string CountOn( const std::string& aNumber, int aStep );

/// How many numbers a selection covers, per text in front of them: { "1", "2", "3", "A7" } -> 3, A 1.
/// The aCopy-th copy of it counts on from there.
std::map<std::string, int> NumberSpans( const std::vector<std::string>& aNumbers );
std::string CountCopy( const std::string& aNumber, const std::map<std::string, int>& aSpans, int aCopy );

// ---- text effects
struct Effects
{
    double      width = 1.0, height = 1.0;
    std::string thickness; ///< "" = automatic
    bool        bold = false, italic = false, mirror = false;
    int         h = 0, v = 0; ///< -1 left / top, 0 centre, 1 right / bottom
};

Effects ReadEffects( const Tokens& aText );
void    WriteEffects( Tokens& aText, const Effects& aEffects, int aVersion, const Order& aOrder );

/// The fields of a text's look, and changing one of them.
void EffectFields( const Effects& aEffects, bool aThickness, bool aMirror, std::vector<PartField>& aOut );
bool SetEffect( Effects& aEffects, const std::string& aKey, const std::string& aValue, bool& aKnown,
                std::string& aError );

/// "left" and "right" (top and bottom) change places.
void FlipH( Tokens& aText, int aVersion, const Order& aOrder );
void FlipV( Tokens& aText, int aVersion, const Order& aOrder );

// ---- strokes: "(stroke (width w) (type t))"
void StrokeFields( const Tokens& aItem, std::vector<PartField>& aOut );
bool SetStroke( Tokens& aItem, const std::string& aKey, const std::string& aValue, const Order& aOrder,
                bool& aKnown, std::string& aError );

// ---- coordinates of lines, rectangles, circles and arcs
void PointFields( const Tokens& aItem, bool aYUp, std::vector<PartField>& aOut );
bool SetPointField( Tokens& aItem, const std::string& aKey, double aValue, bool aYUp, double aQuantum );

PartField Make( PartField::Type aType, const std::string& aKey, const std::string& aLabel, const std::string& aGroup,
                const std::string& aValue, const std::string& aUnit = std::string() );
PartField Choice( const std::string& aKey, const std::string& aLabel, const std::string& aGroup,
                  const std::string& aValue, std::vector<std::pair<std::string, std::string>> aChoices );

inline std::string Bool( bool aOn ) { return aOn ? "1" : "0"; }

std::unique_ptr<PartEditor> OpenFootprintEditor( const std::string& aText );
std::unique_ptr<PartEditor> OpenSymbolEditor( const std::string& aText, const std::string& aName );
std::string                 NewFootprintText( const std::string& aName );
std::string                 NewSymbolText( const std::string& aName );

} // namespace part

} // namespace kp

#endif
