/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Editing one library part: a footprint (.kicad_mod) or a symbol of a library (.kicad_sym).
 *
 * The file is a kp::Document, so everything that is not edited stays byte for byte; an edited
 * pad, text or symbol is written in KiCad's own layout. What the user can change about an item is
 * described as a list of fields (Fields), and one call changes one field of a whole selection
 * (Set), so the apps draw one form for every kind of item.
 *
 * Coordinates are those of the screen: mm, Y down, the part's origin at 0,0 (symbol files have
 * Y up; that is turned here).
 */
#ifndef NETLOOM_PART_EDIT_H
#define NETLOOM_PART_EDIT_H

#include "board.h"
#include "document.h"
#include "mesh.h"
#include "schematic.h"

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace kp
{

enum class PartKind : int
{
    FOOTPRINT = 0,
    SYMBOL = 1
};

/// A property of the selected items or of the part, as a form shows it.
struct PartField
{
    enum class Type : int
    {
        TEXT,      ///< one line
        LONG_TEXT, ///< may have several lines
        NUMBER,    ///< a decimal number, see unit; may be empty where that means "inherited"
        CHOICE,    ///< one of choices
        FLAG,      ///< "1" or "0"
        ACTION     ///< a button: Set with value "1"
    };

    std::string key;
    std::string label;
    std::string group; ///< heading over the field, "" = none
    Type        type = Type::TEXT;
    std::string value;
    std::string unit;  ///< "mm", "°", "%"
    bool        mixed = false; ///< the selected items differ
    std::vector<std::pair<std::string, std::string>> choices; ///< value, label
};

/// One line of the part's item list (pads or pins first).
struct PartEntry
{
    ItemType    type = ItemType::NONE;
    int         index = -1;
    std::string title;  ///< pad or pin number, text
    std::string detail;
};

/// Something KiCad or a manufacturer would stumble over.
struct PartProblem
{
    std::string                           text;
    std::vector<std::pair<ItemType, int>> items;
};

class PartEditor
{
public:
    using Items = std::vector<std::pair<ItemType, int>>;

    /// Open a .kicad_mod file, or the symbol aName of a .kicad_sym file (empty: the first one).
    /// Throws kp::ParseError or std::runtime_error with a translated message.
    static std::unique_ptr<PartEditor> Open( PartKind aKind, const std::string& aText, const std::string& aName );

    /// A new part's file: a footprint with its reference and value, or a library with one symbol.
    static std::string NewText( PartKind aKind, const std::string& aName );

    virtual ~PartEditor() = default;

    PartKind           Kind() const { return m_kind; }
    const std::string& Name() const { return m_name; }

    /// The whole file with the changes.
    virtual std::string Text() const { return m_doc.Text(); }

    bool         Modified() const { return m_doc.Modified(); }
    void         MarkSaved() { m_doc.MarkSaved(); }
    void         MarkUnsaved() { m_doc.MarkUnsaved(); }
    const Document& Doc() const { return m_doc; }
    bool         Undo();
    bool         Redo();

    // ---- what is shown
    virtual int         UnitCount() { return 1; }
    virtual int         BodyStyleCount() { return 1; }
    int                 Unit() const { return m_unit; }
    int                 BodyStyle() const { return m_style; }
    void                SetView( int aUnit, int aBodyStyle );

    /// The part as a board (footprints) or as a schematic (symbols) whose items are the ones the
    /// other calls take: PAD, SHAPE, TEXT; SCH_PIN and SCH_SYMBOL (a graphic, text or field).
    virtual void Show( Board& aBoard, std::shared_ptr<const Schematic>& aSheet ) = 0;

    /// Whether an item can be edited (parents of derived symbols and dimensions cannot).
    virtual bool Has( ItemType aType, int aIndex ) = 0;

    virtual std::vector<PartEntry>   Entries() = 0;
    virtual std::vector<PartProblem> Check() = 0;

    /// Fields that all of aItems have; no items: the part's own.
    std::vector<PartField> Fields( const Items& aItems );

    // ---- editing: one undo step each; false with a translated message
    /// aRenumbered: the items changed places, a selection does not fit any more.
    bool Set( const Items& aItems, const std::string& aKey, const std::string& aValue, bool& aRenumbered,
              std::string& aError );
    bool Move( const Items& aItems, double aDx, double aDy, std::string& aError );
    /// Counter-clockwise by a multiple of 90 degrees.
    bool Rotate( const Items& aItems, const Pt& aCentre, int aDegrees, std::string& aError );
    /// aLeftRight false: top and bottom change places.
    bool Mirror( const Items& aItems, const Pt& aCentre, bool aLeftRight, std::string& aError );
    bool Delete( const Items& aItems, std::string& aError );

    /// Copies in aColumns x aRows places, the items themselves at the first one. Pad and pin
    /// numbers count on. aCopies: the new items.
    bool Duplicate( const Items& aItems, int aColumns, int aRows, double aDx, double aDy, Items& aCopies,
                    std::string& aError );

    /// aWhat: "pad" (at a point), "pin" (at its connection point), "line", "rect", "circle"
    /// (centre, a point on it), "arc" (start, middle, end), "poly", "text" (aText).
    /// Pads and pins are made like the last one, with the next number.
    bool Add( const std::string& aWhat, const std::vector<Pt>& aPoints, const std::string& aText, Items& aAdded,
              std::string& aError );

    /// aDelta changed so that the first item's anchor ends on the grid.
    Pt SnapDelta( const Items& aItems, const Pt& aDelta, double aGrid );

    /// The middle of the items' anchors, on the grid: what a selection turns about.
    Pt Centre( const Items& aItems, double aGrid );

protected:
    struct Tree;     ///< the parsed items an edit works on
    struct Handle    ///< where an item is in the file
    {
        int doc = -1; ///< document item
        int top = -1; ///< symbols: member of the symbol (a field, a unit)
        int sub = -1; ///< symbols: member of the unit

        bool operator<( const Handle& o ) const
        {
            return doc != o.doc ? doc < o.doc : top != o.top ? top < o.top : sub < o.sub;
        }

        bool operator==( const Handle& o ) const { return doc == o.doc && top == o.top && sub == o.sub; }
    };

    PartEditor( PartKind aKind ) :
            m_kind( aKind )
    {
    }

    virtual Handle find( ItemType aType, int aIndex ) = 0;
    virtual bool   itemOf( const Handle& aHandle, ItemType& aType, int& aIndex ) = 0;
    virtual int    version() = 0;

    virtual void partFields( std::vector<PartField>& aOut ) = 0;
    virtual bool setPart( Tree& aTree, const std::string& aKey, const std::string& aValue, std::string& aError ) = 0;
    virtual void itemFields( Tree& aTree, const Handle& aHandle, std::vector<PartField>& aOut ) = 0;
    virtual bool setItem( Tree& aTree, const Handle& aHandle, const std::string& aKey, const std::string& aValue,
                          bool& aRenumbered, std::string& aError ) = 0;
    virtual bool addItem( Tree& aTree, const std::string& aWhat, const std::vector<Pt>& aPoints,
                          const std::string& aText, std::vector<Handle>& aNew, std::string& aError ) = 0;
    virtual bool copyItems( Tree& aTree, const std::vector<Handle>& aItems, const Pt& aOffset, int aCopy,
                            std::vector<Handle>& aNew, std::string& aError ) = 0;
    virtual bool removable( Tree& aTree, const Handle& aHandle ) = 0;

    bool handles( const Items& aItems, std::vector<Handle>& aOut, std::string& aError );
    bool transform( const Items& aItems, const std::string& aLabel, const Pt& aCentre, const Pt& aShift, int aTurn,
                    int aMirror, std::string& aError );
    Pt   anchor( Tree& aTree, const Handle& aHandle );

    /// Close the open step; the name belongs to it.
    void commit();
    void cancel();

    PartKind    m_kind;
    Document    m_doc;
    std::string m_name;
    std::map<uint64_t, std::string> m_names; ///< the part's name at each state of the document
    int         m_unit = 1;
    int         m_style = 1;
};

/// Grid dots, the axes and the area around the part, drawn behind everything (not selectable);
/// sets the mesh bounds to the part with some space around it. aGrid: mm, 0 = no dots.
void AddPartGrid( Mesh& aMesh, double aGrid );

// ---- for the C interface: JSON arrays of objects
std::string PartFieldsJson( const std::vector<PartField>& aFields );
std::string PartEntriesJson( const std::vector<PartEntry>& aEntries );
std::string PartProblemsJson( const std::vector<PartProblem>& aProblems );

} // namespace kp

#endif
