/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * The symbol editor: pins, graphics, fields and settings of one symbol of a .kicad_sym file (see
 * part_edit.h). The document is the whole library, the symbol is one item of it, so the other
 * symbols stay byte for byte.
 *
 * A symbol is shown as a schematic that holds every pin, graphic and field as a symbol of its
 * own, so the schematic's drawing and picking work unchanged: pins first, then the rest.
 */
#include "part_edit_impl.h"

#include "edit.h"
#include "fab.h"
#include "i18n.h"
#include "sexpr.h"
#include "symgen.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <set>
#include <stdexcept>

namespace kp
{

using namespace part;

namespace
{

using Type = PartField::Type;

constexpr int    SYM_VERSION_10 = 20251024; ///< symbol libraries of KiCad 10: fields say show_name and do_not_autoplace
constexpr int    SYM_OLDEST = 20200000;
constexpr double QUANTUM = 1e-4;             ///< resolution of schematic files, mm
constexpr double PIN_GRID = 1.27;

const Order PIN = { "at", "length", "hide", "name", "number", "alternate" };
const Order FIELD = { "at", "show_name", "do_not_autoplace", "hide", "effects" };
const Order GRAPHIC = { "center", "start", "mid", "end", "pts", "radius", "at", "size", "margins", "stroke", "fill",
                        "effects", "uuid" };

/// File order of a symbol's own lists; its units come after the fields.
const Order SYMBOL = { "extends", "power", "body_styles", "pin_numbers", "pin_names", "exclude_from_sim", "in_bom",
                       "on_board", "in_pos_files", "duplicate_pin_numbers_are_jumpers", "jumper_pin_groups", "property",
                       "symbol", "embedded_fonts", "embedded_files" };

const char* LOOK = " (effects (font (size 1.27 1.27))))";

/// Lists of a symbol that are neither drawn nor counted by the schematic reader.
bool isSetting( std::string_view h )
{
    return h == "power" || h == "duplicate_pin_numbers_are_jumpers" || h == "jumper_pin_groups" || h == "pin_names"
           || h == "pin_numbers" || h == "extends" || h == "property" || h == "symbol";
}

/// Texts and fields may start with the word "private".
size_t firstText( const Tokens& aItem )
{
    return aItem.kids.size() > 1 && aItem.kids[1].text == "private" ? 1 : 0;
}

std::string propertyName( const Tokens& aProperty )
{
    return aProperty.str( firstText( aProperty ) );
}

std::string propertyValue( const Tokens& aProperty )
{
    return aProperty.str( firstText( aProperty ) + 1 );
}

Tokens* findProperty( Tokens& aSymbol, const std::string& aName )
{
    for( Tokens& k : aSymbol.kids )
    {
        if( k.head() == "property" && propertyName( k ) == aName )
            return &k;
    }

    return nullptr;
}

/// "Name_2_1" -> 2, 1
void unitOf( const std::string& aName, int& aUnit, int& aStyle )
{
    aUnit = aStyle = 1;
    const size_t last = aName.rfind( '_' );
    const size_t first = last == std::string::npos || last == 0 ? std::string::npos : aName.rfind( '_', last - 1 );

    if( first != std::string::npos )
    {
        aUnit = std::atoi( aName.c_str() + first + 1 );
        aStyle = std::atoi( aName.c_str() + last + 1 );
    }
}

bool isMandatory( const std::string& aName )
{
    return aName == "Reference" || aName == "Value" || aName == "Footprint" || aName == "Datasheet"
           || aName == "Description";
}

std::vector<std::pair<std::string, std::string>> pinTypes()
{
    return { { "input", Tr( "Input" ) },
             { "output", Tr( "Output" ) },
             { "bidirectional", Tr( "Bidirectional" ) },
             { "tri_state", Tr( "Tri-state" ) },
             { "passive", Tr( "Passive" ) },
             { "free", Tr( "Free" ) },
             { "unspecified", Tr( "Unspecified" ) },
             { "power_in", Tr( "Power input" ) },
             { "power_out", Tr( "Power output" ) },
             { "open_collector", Tr( "Open collector" ) },
             { "open_emitter", Tr( "Open emitter" ) },
             { "no_connect", Tr( "Not connected" ) } };
}

std::vector<std::pair<std::string, std::string>> pinShapes()
{
    return { { "line", Tr( "Line" ) },
             { "inverted", Tr( "Inverted" ) },
             { "clock", Tr( "Clock" ) },
             { "inverted_clock", Tr( "Inverted clock" ) },
             { "input_low", Tr( "Input low" ) },
             { "clock_low", Tr( "Clock low" ) },
             { "output_low", Tr( "Output low" ) },
             { "edge_clock_high", Tr( "Falling edge clock" ) },
             { "non_logic", Tr( "Non-logic" ) } };
}

std::string labelOf( const std::vector<std::pair<std::string, std::string>>& aChoices, const std::string& aValue )
{
    for( const auto& [value, label] : aChoices )
    {
        if( value == aValue )
            return label;
    }

    return aValue;
}

} // anonymous namespace


class SymbolEditor : public PartEditor
{
public:
    SymbolEditor( const std::string& aText, const std::string& aName ) :
            PartEditor( PartKind::SYMBOL )
    {
        const SymbolLibrary library( aText ); // says what is wrong with other files
        m_version = library.Version();

        if( m_version < SYM_OLDEST || library.Symbols().empty() )
            throw std::runtime_error( Tr( "The library has no symbols" ) );

        m_doc.Load( aText.data(), aText.size() );
        m_name = aName.empty() ? library.Symbols()[0].name : aName;

        for( size_t i = 0; i < m_doc.ItemCount() && m_symbol < 0; ++i )
        {
            if( nameAt( (int) i ) == m_name )
                m_symbol = (int) i;
        }

        if( m_symbol < 0 )
            throw std::runtime_error( TrF( "The library has no symbol \"{0}\"", { m_name } ) );

        m_names[m_doc.StateId()] = m_name;
        read();
    }

    int UnitCount() override { return read().unitCount; }
    int BodyStyleCount() override { return read().bodyStyleCount; }

    void Show( Board& aBoard, std::shared_ptr<const Schematic>& aSheet ) override;

    bool Has( ItemType aType, int aIndex ) override { return find( aType, aIndex ).doc >= 0; }

    std::vector<PartEntry>   Entries() override;
    std::vector<PartProblem> Check() override;

protected:
    /// Something the view shows; handle.doc < 0 for what a derived symbol takes from its parent.
    struct Shown
    {
        Handle handle;
        int    pin = -1, graphic = -1, field = -1; ///< in the resolved symbol
    };

    Handle find( ItemType aType, int aIndex ) override
    {
        read();
        const std::vector<Shown>& all = m_shown;

        // a pin's symbol is the pin
        if( ( aType != ItemType::SCH_PIN && aType != ItemType::SCH_SYMBOL ) || aIndex < 0 || aIndex >= (int) all.size()
            || ( aType == ItemType::SCH_PIN && all[(size_t) aIndex].pin < 0 ) )
            return Handle();

        return all[(size_t) aIndex].handle;
    }

    bool itemOf( const Handle& aHandle, ItemType& aType, int& aIndex ) override
    {
        read();

        for( size_t i = 0; i < m_shown.size(); ++i )
        {
            if( m_shown[i].handle == aHandle )
            {
                aType = m_shown[i].pin >= 0 ? ItemType::SCH_PIN : ItemType::SCH_SYMBOL;
                aIndex = (int) i;
                return true;
            }
        }

        return false;
    }

    int version() override { return m_version; }

    void partFields( std::vector<PartField>& aOut ) override;
    bool setPart( Tree& aTree, const std::string& aKey, const std::string& aValue, std::string& aError ) override;
    void itemFields( Tree& aTree, const Handle& aHandle, std::vector<PartField>& aOut ) override;
    bool setItem( Tree& aTree, const Handle& aHandle, const std::string& aKey, const std::string& aValue,
                  bool& aRenumbered, std::string& aError ) override;
    bool addItem( Tree& aTree, const std::string& aWhat, const std::vector<Pt>& aPoints, const std::string& aText,
                  std::vector<Handle>& aNew, std::string& aError ) override;
    bool copyItems( Tree& aTree, const std::vector<Handle>& aItems, const Pt& aOffset, int aCopy,
                    std::vector<Handle>& aNew, std::string& aError ) override;

    bool removable( Tree& aTree, const Handle& aHandle ) override
    {
        const Tokens* item = aTree.At( aHandle );
        return item && ( item->head() != "property" || !isMandatory( propertyName( *item ) ) );
    }

private:
    std::string nameAt( int aDoc ) const
    {
        const std::string& body = m_doc.Item( (size_t) aDoc ).body;

        if( m_doc.Item( (size_t) aDoc ).removed || body.compare( 0, 7, "(symbol" ) != 0 )
            return std::string();

        // the name is the first word: no need to read the whole symbol
        size_t at = 7;

        while( at < body.size() && std::isspace( (unsigned char) body[at] ) )
            ++at;

        size_t end = at;

        if( at < body.size() && body[at] == '"' )
        {
            for( ++end; end < body.size() && body[end] != '"'; ++end )
            {
                if( body[end] == '\\' )
                    ++end;
            }

            ++end;
        }
        else
        {
            while( end < body.size() && !std::isspace( (unsigned char) body[end] ) && body[end] != '(' && body[end] != ')' )
                ++end;
        }

        return end > at && end <= body.size() ? Tokens::Parse( "(n " + body.substr( at, end - at ) + ")" ).str( 0 ) : std::string();
    }

    std::string textOf( const std::string& aName ) const
    {
        for( size_t i = 0; i < m_doc.ItemCount(); ++i )
        {
            if( nameAt( (int) i ) == aName )
                return m_doc.Item( i ).body;
        }

        return std::string();
    }

    bool derived( Tree& aTree ) { return aTree.Root( m_symbol ).find( "extends" ) != nullptr; }

    /// The symbol as it is now with all it inherits, and the list of what is shown of it.
    const LibSymbol& read()
    {
        if( m_state != m_doc.StateId() )
        {
            m_flat = FlattenSymbol( m_name, [&]( const std::string& n ) { return textOf( n ); } );
            m_lib = ParseLibSymbol( m_flat, m_version );
            m_own = Tokens::Parse( m_doc.Item( (size_t) m_symbol ).body );
            m_state = m_doc.StateId();
            m_listedUnit = 0;
        }

        if( m_listedUnit != m_unit || m_listedStyle != m_style )
            list();

        return m_lib;
    }

    void list();

    static bool shownIn( int aUnit, int aStyle, int aItemUnit, int aItemStyle )
    {
        return ( aItemUnit == 0 || aItemUnit == aUnit ) && ( aItemStyle == 0 || aItemStyle == aStyle );
    }

    /// The list of the symbol that holds a unit's items, made if needed. Its index in the root.
    int unitList( Tokens& aRoot, int aUnit, int aStyle )
    {
        int last = -1;

        for( size_t i = 0; i < aRoot.kids.size(); ++i )
        {
            const Tokens& k = aRoot.kids[i];

            if( k.head() == "property" || k.head() == "symbol" || !k.list )
                last = (int) i;

            int unit = 0, style = 0;

            if( k.head() == "symbol" )
            {
                unitOf( k.str( 0 ), unit, style );

                if( unit == aUnit && style == aStyle )
                    return (int) i;
            }
        }

        const std::string bare = m_name.substr( m_name.find( ':' ) == std::string::npos ? 0 : m_name.find( ':' ) + 1 );
        Tokens            list = Tokens::List( "symbol" );
        list.add( Tokens::Quoted( bare + "_" + std::to_string( aUnit ) + "_" + std::to_string( aStyle ) ) );
        aRoot.kids.insert( aRoot.kids.begin() + last + 1, std::move( list ) );
        return last + 1;
    }

    /// Hide a field, show its name: as the file's version writes it.
    void setFieldFlags( Tokens& aField, bool aHide, bool aShowName )
    {
        const bool fixed = Flag( aField, "do_not_autoplace" );

        for( const char* key : { "hide", "show_name", "do_not_autoplace" } )
            DropFlag( aField, key );

        Tokens* effects = aField.find( "effects" );

        if( effects )
            DropFlag( *effects, "hide" );

        if( m_version >= SYM_VERSION_10 )
        {
            Put( aField, Tokens::List( "show_name", { aShowName ? "yes" : "no" } ), FIELD );
            Put( aField, Tokens::List( "do_not_autoplace", { fixed ? "yes" : "no" } ), FIELD );
        }
        else
        {
            if( aShowName )
                Put( aField, Tokens::List( "show_name" ), FIELD );

            if( fixed )
                Put( aField, Tokens::List( "do_not_autoplace" ), FIELD );
        }

        if( aHide && m_version >= SCH_FIELD_HIDE )
            Put( aField, Tokens::List( "hide", { "yes" } ), FIELD );
        else if( aHide && effects )
            aField.find( "effects" )->add( m_version >= SCH_HIDE_LISTS ? Tokens::List( "hide", { "yes" } ) : Tokens::Atom( "hide" ) );
    }

    static bool hiddenField( const Tokens& aField )
    {
        const Tokens* effects = aField.find( "effects" );
        return Flag( aField, "hide" ) || ( effects && Flag( *effects, "hide" ) );
    }

    /// Set a field of the symbol, adding a hidden one if it has none.
    void setProperty( Tokens& aRoot, const std::string& aName, const std::string& aValue )
    {
        if( Tokens* p = findProperty( aRoot, aName ) )
        {
            p->kids[firstText( *p ) + 2] = Tokens::Quoted( aValue );

            // keywords and filters are only there when they say something
            if( aValue.empty() && aName.compare( 0, 3, "ki_" ) == 0 )
                aRoot.kids.erase( aRoot.kids.begin() + ( p - aRoot.kids.data() ) );

            return;
        }

        Tokens p = Tokens::Parse( "(property " + QuoteString( aName ) + " " + QuoteString( aValue ) + " (at 0 0 0)" + LOOK );
        setFieldFlags( p, true, false );
        size_t at = 0;

        for( size_t i = 0; i < aRoot.kids.size(); ++i )
        {
            const auto rank = std::find( SYMBOL.begin(), SYMBOL.end(), aRoot.kids[i].head() );

            if( !aRoot.kids[i].list || rank <= std::find( SYMBOL.begin(), SYMBOL.end(), std::string_view( "property" ) ) )
                at = i + 1;
        }

        aRoot.kids.insert( aRoot.kids.begin() + (long) at, std::move( p ) );
    }

    std::string pinText( const Tokens& aPin, const char* aKey )
    {
        const Tokens*     t = aPin.find( aKey );
        const std::string text = t ? t->str( 0 ) : std::string();
        return text == "~" && m_version < SCH_EMPTY_TEXT ? std::string() : text;
    }

    void setPinText( Tokens& aPin, const char* aKey, const std::string& aValue )
    {
        const Tokens text = Tokens::Quoted( aValue.empty() && m_version < SCH_EMPTY_TEXT ? std::string( "~" ) : aValue );

        if( Tokens* t = aPin.find( aKey ) )
            SetArg( *t, 0, text.text );
        else
            Put( aPin, Tokens::Parse( std::string( "(" ) + aKey + " " + text.text + LOOK ), PIN );
    }

    /// A number no pin of the symbol has yet, counting on from aNumber.
    std::string freeNumber( const Tokens& aRoot, const std::string& aNumber )
    {
        std::set<std::string> taken;

        for( const Tokens& unit : aRoot.kids )
        {
            for( const Tokens& item : unit.kids )
            {
                if( unit.head() == "symbol" && item.head() == "pin" )
                    taken.insert( pinText( item, "number" ) );
            }
        }

        std::string number = aNumber.empty() ? "1" : aNumber;

        for( int i = 0; i < 10000 && taken.count( number ); ++i )
        {
            const std::string next = CountOn( number, 1 );

            if( next == number )
                break;

            number = next;
        }

        return number;
    }

    void unitFields( const Handle& aHandle, std::vector<PartField>& aOut );

    int                m_version = 0;
    int                m_symbol = -1;    ///< document item of the symbol
    uint64_t           m_state = 0;      ///< what the following were read from
    Tokens             m_flat, m_own;
    LibSymbol          m_lib;            ///< resolved
    std::vector<Shown> m_shown;
    int                m_listedUnit = 0, m_listedStyle = 0;
};


// ---- what is shown ---------------------------------------------------------------------------

void SymbolEditor::list()
{
    m_listedUnit = m_unit;
    m_listedStyle = m_style;
    m_shown.clear();

    // the drawing items in the order the reader counts them
    std::vector<Handle> drawn;
    const Tokens&       from = m_own.find( "extends" ) ? m_flat : m_own;
    const bool          own = &from == &m_own;

    for( size_t i = 0; i < from.kids.size(); ++i )
    {
        const Tokens& k = from.kids[i];

        if( !k.list )
            continue;

        Handle h;
        h.doc = own ? m_symbol : -1;
        h.top = (int) i;

        if( k.head() == "symbol" )
        {
            for( size_t j = 0; j < k.kids.size(); ++j )
            {
                if( k.kids[j].list && k.kids[j].head() != "unit_name" )
                {
                    h.sub = (int) j;
                    drawn.push_back( h );
                }
            }
        }
        else if( !isSetting( k.head() ) )
        {
            drawn.push_back( h );
        }
    }

    auto handleOf = [&]( int aItem ) { return aItem >= 0 && aItem < (int) drawn.size() ? drawn[(size_t) aItem] : Handle(); };

    for( size_t i = 0; i < m_lib.pins.size(); ++i )
    {
        if( !shownIn( m_unit, m_style, m_lib.pins[i].unit, m_lib.pins[i].bodyStyle ) )
            continue;

        Shown s;
        s.pin = (int) i;
        s.handle = handleOf( m_lib.pins[i].item );
        m_shown.push_back( s );
    }

    for( size_t i = 0; i < m_lib.graphics.size(); ++i )
    {
        if( !shownIn( m_unit, m_style, m_lib.graphics[i].unit, m_lib.graphics[i].bodyStyle ) )
            continue;

        Shown s;
        s.graphic = (int) i;
        s.handle = handleOf( m_lib.graphics[i].item );
        m_shown.push_back( s );
    }

    for( size_t i = 0; i < m_lib.fields.size(); ++i )
    {
        // keywords and footprint filters are settings, not texts
        if( m_lib.fields[i].name.compare( 0, 3, "ki_" ) == 0 )
            continue;

        Shown s;
        s.field = (int) i;

        for( size_t k = 0; k < m_own.kids.size(); ++k )
        {
            if( m_own.kids[k].head() == "property" && propertyName( m_own.kids[k] ) == m_lib.fields[i].name )
            {
                s.handle.doc = m_symbol;
                s.handle.top = (int) k;
            }
        }

        m_shown.push_back( s );
    }
}


void SymbolEditor::Show( Board& aBoard, std::shared_ptr<const Schematic>& aSheet )
{
    const LibSymbol& lib = read();
    auto             sch = std::make_shared<Schematic>();
    SchScreen        screen;
    SheetNode        root;

    LibSymbol base;
    base.pinNameOffset = lib.pinNameOffset;
    base.showPinNames = lib.showPinNames;
    base.showPinNumbers = lib.showPinNumbers;
    base.power = lib.power;
    screen.version = m_version;

    for( size_t i = 0; i < m_shown.size(); ++i )
    {
        const Shown& s = m_shown[i];
        LibSymbol    one = base;
        SchSymbol    symbol;
        one.id = symbol.libId = std::to_string( i );
        symbol.uuid = one.id;

        if( s.pin >= 0 )
        {
            one.pins.push_back( lib.pins[(size_t) s.pin] );
            one.pins[0].unit = one.pins[0].bodyStyle = 0;
            one.pins[0].visible = true; // hidden ones are edited too
        }
        else if( s.graphic >= 0 )
        {
            one.graphics.push_back( lib.graphics[(size_t) s.graphic] );
            one.graphics[0].unit = one.graphics[0].bodyStyle = 0;
            one.graphics[0].isPrivate = false;
        }
        else
        {
            symbol.fields.push_back( lib.fields[(size_t) s.field] );
        }

        screen.libSymbols[one.id] = std::move( one );
        screen.symbols.push_back( std::move( symbol ) );
    }

    root.screen = 0;
    root.path = "/";
    sch->drawingSheet = false;
    sch->screens.push_back( std::move( screen ) );
    sch->sheets.push_back( std::move( root ) );
    aSheet = sch;
    aBoard = Board();
    aBoard.nets.push_back( std::string() );
}


std::vector<PartEntry> SymbolEditor::Entries()
{
    std::vector<PartEntry> out;
    const LibSymbol&       lib = read();
    const auto             types = pinTypes();

    for( size_t i = 0; i < m_shown.size(); ++i )
    {
        const Shown& s = m_shown[i];

        if( s.handle.doc < 0 )
            continue;

        PartEntry e;
        e.type = s.pin >= 0 ? ItemType::SCH_PIN : ItemType::SCH_SYMBOL;
        e.index = (int) i;
        const Tokens& item = s.handle.sub < 0 ? m_own.kids[(size_t) s.handle.top]
                                              : m_own.kids[(size_t) s.handle.top].kids[(size_t) s.handle.sub];

        if( s.pin >= 0 )
        {
            const LibPin& p = lib.pins[(size_t) s.pin];
            e.title = p.number.empty() ? Tr( "No number" ) : TrF( "Pin {0}", { p.number } );

            if( !p.name.empty() )
                e.title += "  " + p.name;

            e.detail = labelOf( types, item.str( 0 ) ) + ( p.visible ? std::string() : std::string( ", " ) + Tr( "hidden" ) );
        }
        else if( s.graphic >= 0 )
        {
            const std::string_view h = item.head();
            const bool             text = h == "text" || h == "text_box";
            e.title = text                ? item.str( firstText( item ) )
                      : h == "rectangle"  ? Tr( "Rectangle" )
                      : h == "circle"     ? Tr( "Circle" )
                      : h == "arc"        ? Tr( "Arc" )
                      : h == "bezier"     ? Tr( "Curve" )
                                          : Tr( "Line" );
            e.detail = text ? Tr( "Text" ) : std::string();
        }
        else
        {
            const SchField& f = lib.fields[(size_t) s.field];
            e.title = f.value.empty() ? std::string( "-" ) : f.value;
            e.detail = f.name + ( f.attr.hidden ? std::string( ", " ) + Tr( "hidden" ) : std::string() );
        }

        out.push_back( std::move( e ) );
    }

    // pins by their numbers, the rest as the file has it
    const auto rest = std::stable_partition( out.begin(), out.end(), []( const PartEntry& e ) { return e.type == ItemType::SCH_PIN; } );
    std::stable_sort( out.begin(), rest, []( const PartEntry& x, const PartEntry& y ) { return NaturalLess( x.title, y.title ); } );
    return out;
}


std::vector<PartProblem> SymbolEditor::Check()
{
    std::vector<PartProblem> out;
    const LibSymbol&         lib = read();
    auto                     indexOf = [&]( size_t aPin )
    {
        std::vector<std::pair<ItemType, int>> items;

        for( size_t i = 0; i < m_shown.size(); ++i )
        {
            if( m_shown[i].pin == (int) aPin )
                items.push_back( { ItemType::SCH_PIN, (int) i } );
        }

        return items;
    };

    std::vector<std::pair<ItemType, int>> off;

    for( size_t i = 0; i < lib.pins.size(); ++i )
    {
        const LibPin& p = lib.pins[i];

        if( p.number.empty() )
            out.push_back( { p.name.empty() ? Tr( "A pin has no number" ) : TrF( "Pin \"{0}\" has no number", { p.name } ), indexOf( i ) } );

        const Pt grid( p.pos.x / PIN_GRID, p.pos.y / PIN_GRID );

        if( std::fabs( grid.x - std::round( grid.x ) ) > 1e-3 || std::fabs( grid.y - std::round( grid.y ) ) > 1e-3 )
        {
            const auto items = indexOf( i );
            off.insert( off.end(), items.begin(), items.end() );

            if( items.empty() )
                off.push_back( { ItemType::NONE, -1 } );
        }

        if( !p.visible && p.type == PinType::POWER_IN && !lib.power )
            out.push_back( { TrF( "Pin {0} is a hidden power input: it joins the net of its name without being seen", { p.number } ), indexOf( i ) } );

        for( size_t j = i + 1; j < lib.pins.size() && !p.number.empty() && !lib.duplicatePinNumbersAreJumpers; ++j )
        {
            const LibPin& q = lib.pins[j];
            const bool    together = p.unit == q.unit || p.unit == 0 || q.unit == 0;
            const bool    style = p.bodyStyle == q.bodyStyle || p.bodyStyle == 0 || q.bodyStyle == 0;

            if( p.number != q.number || !together || !style )
                continue;

            auto       items = indexOf( i );
            const auto more = indexOf( j );
            items.insert( items.end(), more.begin(), more.end() );
            out.push_back( { TrF( "Two pins have the number {0}", { p.number } ), items } );
        }
    }

    if( !off.empty() )
    {
        const std::string count = std::to_string( off.size() );
        off.erase( std::remove_if( off.begin(), off.end(), []( const auto& i ) { return i.second < 0; } ), off.end() );
        out.push_back( { TrF( "{0} pins are off the 1.27 mm grid, so wires may miss them", { count } ), off } );
    }

    for( const SchField& f : lib.fields )
    {
        if( f.name == "Reference" && f.value.empty() )
            out.push_back( { Tr( "The symbol has no reference letter, such as R or U" ), {} } );
    }

    return out;
}


// ---- items -----------------------------------------------------------------------------------

void SymbolEditor::unitFields( const Handle& h, std::vector<PartField>& aOut )
{
    const LibSymbol& lib = read();

    if( h.sub < 0 )
        return;

    int unit = 1, style = 1;
    unitOf( m_own.kids[(size_t) h.top].str( 0 ), unit, style );

    if( lib.unitCount > 1 )
    {
        std::vector<std::pair<std::string, std::string>> units = { { "0", Tr( "All units" ) } };

        for( int u = 1; u <= lib.unitCount; ++u )
            units.push_back( { std::to_string( u ), TrF( "Unit {0}", { std::string( 1, (char) ( 'A' + ( u - 1 ) % 26 ) ) } ) } );

        aOut.push_back( Choice( "unit", Tr( "Unit" ), Tr( "Belongs to" ), std::to_string( unit ), units ) );
    }

    if( lib.bodyStyleCount > 1 )
    {
        aOut.push_back( Choice( "body_style", Tr( "Body style" ), Tr( "Belongs to" ), std::to_string( style ),
                                { { "0", Tr( "All body styles" ) }, { "1", Tr( "Standard" ) }, { "2", Tr( "Alternate" ) } } ) );
    }
}


void SymbolEditor::itemFields( Tree& aTree, const Handle& aHandle, std::vector<PartField>& aOut )
{
    const Tokens* item = aTree.At( aHandle );

    if( !item )
        return;

    const std::string key( item->head() ), place = Tr( "Position" );
    const Tokens*     at = item->find( "at" );
    auto              y = []( const Tokens* p, size_t k )
    { return FormatNumber( p && p->num( k ) != 0.0 ? -p->num( k ) : 0.0 ); };

    if( key == "pin" )
    {
        const Effects name = item->find( "name" ) ? ReadEffects( *item->find( "name" ) ) : Effects();
        const Effects number = item->find( "number" ) ? ReadEffects( *item->find( "number" ) ) : Effects();
        aOut.push_back( Make( Type::TEXT, "number", Tr( "Pin number" ), "", pinText( *item, "number" ) ) );
        aOut.push_back( Make( Type::TEXT, "name", Tr( "Pin name" ), "", pinText( *item, "name" ) ) );
        aOut.push_back( Choice( "type", Tr( "Electrical type" ), "", item->str( 0 ), pinTypes() ) );
        aOut.push_back( Choice( "shape", Tr( "Shape" ), "", item->str( 1 ), pinShapes() ) );
        aOut.push_back( Make( Type::FLAG, "visible", Tr( "Visible" ), "", Bool( !Flag( *item, "hide" ) ) ) );
        aOut.push_back( Make( Type::NUMBER, "at.x", "X", place, NumberText( at, 0 ), "mm" ) );
        aOut.push_back( Make( Type::NUMBER, "at.y", "Y", place, y( at, 1 ), "mm" ) );
        aOut.push_back( Choice( "angle", Tr( "Body side" ), place, FormatNumber( at ? NormalAngle( at->num( 2 ) ) : 0.0 ),
                                { { "0", Tr( "Right" ) }, { "180", Tr( "Left" ) }, { "90", Tr( "Top" ) }, { "270", Tr( "Bottom" ) } } ) );
        aOut.push_back( Make( Type::NUMBER, "length", Tr( "Length" ), place, NumberText( item->find( "length" ), 0 ), "mm" ) );
        aOut.push_back( Make( Type::NUMBER, "number_size", Tr( "Number text size" ), Tr( "Text style" ), FormatNumber( number.height ), "mm" ) );
        aOut.push_back( Make( Type::NUMBER, "name_size", Tr( "Name text size" ), Tr( "Text style" ), FormatNumber( name.height ), "mm" ) );
        unitFields( aHandle, aOut );
        return;
    }

    if( key == "property" )
    {
        const std::string name = propertyName( *item );
        aOut.push_back( Make( Type::TEXT, "text",
                              name == "Reference" ? Tr( "Reference" )
                              : name == "Value"   ? Tr( "Value" )
                                                  : name,
                              "", propertyValue( *item ) ) );
        aOut.push_back( Make( Type::FLAG, "visible", Tr( "Visible" ), "", Bool( !hiddenField( *item ) ) ) );
        aOut.push_back( Make( Type::FLAG, "show_name", Tr( "Show the field name" ), "", Bool( Flag( *item, "show_name" ) ) ) );
    }
    else if( key == "text" || key == "text_box" )
    {
        aOut.push_back( Make( Type::LONG_TEXT, "text", Tr( "Text" ), "", item->str( firstText( *item ) ) ) );
    }

    if( at )
    {
        const double unit = key == "text" ? 10.0 : 1.0;
        aOut.push_back( Make( Type::NUMBER, "at.x", "X", place, NumberText( at, 0 ), "mm" ) );
        aOut.push_back( Make( Type::NUMBER, "at.y", "Y", place, y( at, 1 ), "mm" ) );
        aOut.push_back( Choice( "angle", Tr( "Direction" ), place, FormatNumber( NormalAngle( at->num( 2 ) / unit ) ),
                                { { "0", Tr( "Horizontal" ) }, { "90", Tr( "Vertical" ) } } ) );
    }

    if( const Tokens* size = item->find( "size" ) )
    {
        aOut.push_back( Make( Type::NUMBER, "size.x", Tr( "Width" ), place, FormatNumber( std::fabs( size->num( 0 ) ) ), "mm" ) );
        aOut.push_back( Make( Type::NUMBER, "size.y", Tr( "Height" ), place, FormatNumber( std::fabs( size->num( 1 ) ) ), "mm" ) );
    }

    if( key != "property" && key != "text" )
    {
        StrokeFields( *item, aOut );
        const Tokens* fill = item->find( "fill" );
        const Tokens* type = fill ? fill->find( "type" ) : nullptr;
        std::vector<std::pair<std::string, std::string>> fills = { { "none", Tr( "No fill" ) },
                                                                   { "background", Tr( "Body colour" ) },
                                                                   { "outline", Tr( "Line colour" ) } };

        if( type && type->str( 0 ) == "color" )
            fills.push_back( { "color", Tr( "Own colour" ) } );

        aOut.push_back( Choice( "fill", Tr( "Fill" ), "", type ? type->str( 0 ) : "none", fills ) );
    }

    if( key == "property" || key == "text" || key == "text_box" )
        EffectFields( ReadEffects( *item ), false, false, aOut );
    else
        PointFields( *item, true, aOut );

    unitFields( aHandle, aOut );
}


bool SymbolEditor::setItem( Tree& aTree, const Handle& aHandle, const std::string& aKey, const std::string& aValue,
                            bool& aRenumbered, std::string& aError )
{
    Tokens* item = aTree.At( aHandle );

    if( !item )
        return true;

    const std::string key( item->head() );

    if( aKey == "unit" || aKey == "body_style" )
    {
        Tokens& root = aTree.Root( aHandle.doc );

        if( aHandle.sub < 0 )
            return true;

        int unit = 1, style = 1;
        unitOf( root.kids[(size_t) aHandle.top].str( 0 ), unit, style );
        ( aKey == "unit" ? unit : style ) = std::max( 0, std::atoi( aValue.c_str() ) );
        Tokens    moved = *item;
        const int to = unitList( root, unit, style );

        if( to != aHandle.top )
        {
            // (a new list goes behind the others, so this item's list is where it was)
            Tokens& from = root.kids[(size_t) aHandle.top];
            from.kids.erase( from.kids.begin() + aHandle.sub );
            root.kids[(size_t) to].add( std::move( moved ) );
            aRenumbered = true;
        }

        return true;
    }

    auto number = [&]( double aLeast, double& aOut )
    {
        if( !ParseUserNumber( aValue, 2000.0, aOut, aError ) )
            return false;

        if( aOut < aLeast )
        {
            aError = TrF( "\"{0}\" is not a valid number here", { aValue } );
            return false;
        }

        return true;
    };

    double  v = 0.0;
    Tokens* at = item->find( "at" );

    if( at && ( aKey == "at.x" || aKey == "at.y" ) )
    {
        if( !number( -1e9, v ) )
            return false;

        SetArg( *at, aKey == "at.y", FileNumber( aKey == "at.y" ? -v : v, QUANTUM ) );
        return true;
    }

    if( at && aKey == "angle" )
    {
        if( !number( -1e9, v ) )
            return false;

        SetArg( *at, 2, FormatNumber( NormalAngle( v ) * ( key == "text" ? 10.0 : 1.0 ) ) );
        return true;
    }

    if( key == "pin" )
    {
        if( aKey == "number" || aKey == "name" )
        {
            setPinText( *item, aKey.c_str(), aValue );
        }
        else if( aKey == "type" || aKey == "shape" )
        {
            SetArg( *item, aKey == "shape", aValue );
        }
        else if( aKey == "visible" )
        {
            DropFlag( *item, "hide" );

            if( aValue != "1" && m_version >= SCH_HIDE_LISTS )
                Put( *item, Tokens::List( "hide", { "yes" } ), PIN );
            else if( aValue != "1" )
                item->kids.insert( item->kids.begin() + 3, Tokens::Atom( "hide" ) );
        }
        else if( aKey == "length" )
        {
            if( !number( 0.0, v ) )
                return false;

            Put( *item, Tokens::List( "length", { FileNumber( v, QUANTUM ) } ), PIN );
        }
        else if( aKey == "number_size" || aKey == "name_size" )
        {
            const char* which = aKey == "number_size" ? "number" : "name";

            if( !number( 0.01, v ) )
                return false;

            if( !item->find( which ) )
                setPinText( *item, which, "" );

            Effects e = ReadEffects( *item->find( which ) );
            e.width = e.height = v;
            WriteEffects( *item->find( which ), e, m_version, { "effects" } );
        }

        return true;
    }

    if( aKey == "text" )
    {
        const size_t k = firstText( *item ) + ( key == "property" ? 2 : 1 );

        if( key == "property" && propertyName( *item ) == "Value" && Flag( *aTree.At( { aHandle.doc, -1, -1 } ), "power" )
            && aValue.empty() )
        {
            aError = Tr( "The value of a power symbol is the name of its net" );
            return false;
        }

        if( item->kids.size() > k )
            item->kids[k] = Tokens::Quoted( aValue );

        return true;
    }

    if( key == "property" && ( aKey == "visible" || aKey == "show_name" ) )
    {
        const bool hidden = aKey == "visible" ? aValue != "1" : hiddenField( *item );
        setFieldFlags( *item, hidden, aKey == "show_name" ? aValue == "1" : Flag( *item, "show_name" ) );
        return true;
    }

    if( aKey == "size.x" || aKey == "size.y" )
    {
        if( !number( 0.01, v ) )
            return false;

        if( Tokens* size = item->find( "size" ) )
            SetArg( *size, aKey == "size.y", FileNumber( aKey == "size.y" ? -v : v, QUANTUM ) );

        return true;
    }

    if( aKey == "fill" )
    {
        if( aValue != "color" )
        {
            Tokens fill = Tokens::List( "fill" );
            fill.add( Tokens::List( "type", { aValue } ) );
            Put( *item, std::move( fill ), GRAPHIC );
        }

        return true;
    }

    bool known = false;

    if( !SetStroke( *item, aKey, aValue, GRAPHIC, known, aError ) )
        return false;

    if( known )
        return true;

    if( key == "property" || key == "text" || key == "text_box" )
    {
        Effects e = ReadEffects( *item );

        if( !SetEffect( e, aKey, aValue, known, aError ) )
            return false;

        if( known )
            WriteEffects( *item, e, m_version, key == "property" ? FIELD : GRAPHIC );

        return true;
    }

    if( !number( -1e9, v ) )
        return false;

    if( !SetPointField( *item, aKey, v, true, QUANTUM ) )
    {
        aError = TrF( "\"{0}\" is not a valid number here", { aValue } );
        return false;
    }

    return true;
}


bool SymbolEditor::addItem( Tree& aTree, const std::string& aWhat, const std::vector<Pt>& p, const std::string& aText,
                            std::vector<Handle>& aNew, std::string& aError )
{
    if( derived( aTree ) )
    {
        aError = Tr( "The drawing of this symbol comes from another one; edit that symbol instead" );
        return false;
    }

    Tokens&    root = aTree.Root( m_symbol );
    const bool styles = read().bodyStyleCount > 1;
    int        unit = m_unit;
    const int  style = styles ? m_style : 1;
    Tokens     item;
    auto       pt = []( const char* aKey, const Pt& q )
    { return Tokens::List( aKey, { FileNumber( q.x, QUANTUM ), FileNumber( q.y == 0.0 ? 0.0 : -q.y, QUANTUM ) } ); };

    if( aWhat == "pin" )
    {
        const Tokens* last = nullptr;

        for( const Tokens& list : root.kids )
        {
            for( const Tokens& k : list.kids )
            {
                if( list.head() == "symbol" && k.head() == "pin" )
                    last = &k;
            }
        }

        if( last )
        {
            item = *last;
            setPinText( item, "name", "" );
            item.removeAll( "alternate" );
            DropFlag( item, "hide" );
        }
        else
        {
            const std::string look( LOOK );
            item = Tokens::Parse( "(pin passive line (at 0 0 0) (length 2.54) (name \"\"" + look + " (number \"1\"" + look + ")" );
        }

        if( Tokens* at = item.find( "at" ) )
        {
            SetArg( *at, 0, FileNumber( p[0].x, QUANTUM ) );
            SetArg( *at, 1, FileNumber( p[0].y == 0.0 ? 0.0 : -p[0].y, QUANTUM ) );

            // the body is on the side of the origin
            const bool   upright = NormalAngle( at->num( 2 ) ) == 90.0 || NormalAngle( at->num( 2 ) ) == 270.0;
            const double way = upright ? -p[0].y : p[0].x;

            if( std::fabs( way ) > QUANTUM )
                SetArg( *at, 2, upright ? ( way > 0.0 ? "270" : "90" ) : ( way > 0.0 ? "180" : "0" ) );
        }

        setPinText( item, "number", aText.empty() ? freeNumber( root, last ? pinText( *last, "number" ) : "1" ) : aText );
    }
    else if( aWhat == "text" )
    {
        if( aText.empty() )
        {
            aError = Tr( "The text is empty" );
            return false;
        }

        item = Tokens::Parse( "(text " + QuoteString( aText ) + " (at 0 0 0)" + LOOK );
        *item.find( "at" ) = pt( "at", p[0] );
        SetArg( *item.find( "at" ), 2, "0" );
    }
    else
    {
        if( aWhat == "line" || aWhat == "poly" )
        {
            Tokens pts = Tokens::List( "pts" );

            for( const Pt& q : p )
                pts.add( pt( "xy", q ) );

            if( aWhat == "poly" )
                pts.add( pt( "xy", p[0] ) );

            item = Tokens::List( "polyline" );
            item.add( std::move( pts ) );
        }
        else if( aWhat == "rect" )
        {
            item = Tokens::List( "rectangle" );
            item.add( pt( "start", Pt( std::min( p[0].x, p[1].x ), std::min( p[0].y, p[1].y ) ) ) );
            item.add( pt( "end", Pt( std::max( p[0].x, p[1].x ), std::max( p[0].y, p[1].y ) ) ) );
        }
        else if( aWhat == "circle" )
        {
            item = Tokens::List( "circle" );
            item.add( pt( "center", p[0] ) );
            item.add( Tokens::List( "radius", { FileNumber( std::hypot( p[1].x - p[0].x, p[1].y - p[0].y ), QUANTUM ) } ) );
        }
        else if( aWhat == "arc" )
        {
            item = Tokens::List( "arc" );
            item.add( pt( "start", p[0] ) );
            item.add( pt( "mid", p[1] ) );
            item.add( pt( "end", p[2] ) );
        }
        else
        {
            aError = Tr( "Unknown item" );
            return false;
        }

        // a part's body is usually a filled rectangle
        item.add( Tokens::Parse( "(stroke (width 0.254) (type default))" ) );
        item.add( Tokens::Parse( aWhat == "rect" ? "(fill (type background))" : "(fill (type none))" ) );

        // what all units share when there is only one
        unit = read().unitCount > 1 ? m_unit : 0;
    }

    Handle h;
    h.doc = m_symbol;
    h.top = unitList( root, unit, style );
    root.kids[(size_t) h.top].add( std::move( item ) );
    h.sub = (int) root.kids[(size_t) h.top].kids.size() - 1;
    aNew.push_back( h );
    return true;
}


bool SymbolEditor::copyItems( Tree& aTree, const std::vector<Handle>& aItems, const Pt& aOffset, int aCopy,
                              std::vector<Handle>& aNew, std::string& aError )
{
    Tokens&                  root = aTree.Root( m_symbol );
    std::vector<std::string> numbers;
    bool                     any = false;

    for( const Handle& h : aItems )
    {
        if( aTree.At( h )->head() == "pin" )
            numbers.push_back( pinText( *aTree.At( h ), "number" ) );
    }

    const std::map<std::string, int> spans = NumberSpans( numbers );
    const auto map = [&]( const Pt& p ) { return Pt( p.x + aOffset.x, p.y - aOffset.y ); };

    for( const Handle& h : aItems )
    {
        if( h.sub < 0 )
            continue; // fields are there once

        Tokens  copy = *aTree.At( h );
        Tokens* at = copy.find( "at" );

        if( at )
            SetPoint( *at, map( Pt( at->num( 0 ), at->num( 1 ) ) ), QUANTUM );
        else
            MapPoints( copy, map, QUANTUM );

        if( copy.head() == "pin" )
            setPinText( copy, "number", CountCopy( pinText( copy, "number" ), spans, aCopy ) );

        Tokens& list = root.kids[(size_t) h.top];
        list.add( std::move( copy ) );
        Handle made = h;
        made.sub = (int) list.kids.size() - 1;
        aNew.push_back( made );
        any = true;
    }

    if( !any )
        aError = Tr( "Fields of a symbol cannot be copied" );

    return any;
}


// ---- the symbol itself -----------------------------------------------------------------------

void SymbolEditor::partFields( std::vector<PartField>& aOut )
{
    const LibSymbol&  lib = read();
    const bool        child = m_own.find( "extends" ) != nullptr;
    const std::string flags = Tr( "Use" ), pins = Tr( "Pins" ), units = Tr( "Units" ), fields = Tr( "Fields" );
    auto              value = [&]( const std::string& aName )
    {
        const Tokens* p = findProperty( m_flat, aName );
        return p ? propertyValue( *p ) : std::string();
    };

    const std::string description = findProperty( m_flat, "ki_description" ) ? "ki_description" : "Description";

    aOut.push_back( Make( Type::TEXT, "name", Tr( "Name" ), "", m_name ) );

    if( child )
        aOut.push_back( Make( Type::TEXT, "extends", Tr( "Drawing from" ), "", m_own.find( "extends" )->str( 0 ) ) );

    aOut.push_back( Make( Type::TEXT, "field.Reference", Tr( "Reference" ), "", value( "Reference" ) ) );
    aOut.push_back( Make( Type::TEXT, "field.Value", Tr( "Value" ), "", value( "Value" ) ) );
    aOut.push_back( Make( Type::TEXT, "field.Footprint", Tr( "Footprint" ), "", value( "Footprint" ) ) );
    aOut.push_back( Make( Type::TEXT, "field.Datasheet", Tr( "Datasheet" ), "", value( "Datasheet" ) ) );
    aOut.push_back( Make( Type::LONG_TEXT, "field." + description, Tr( "Description" ), "", value( description ) ) );
    aOut.push_back( Make( Type::TEXT, "field.ki_keywords", Tr( "Keywords" ), "", value( "ki_keywords" ) ) );
    aOut.push_back( Make( Type::TEXT, "field.ki_fp_filters", Tr( "Footprint filters" ), "", value( "ki_fp_filters" ) ) );

    auto flag = [&]( const char* aKey, bool aDefault )
    {
        const Tokens* t = m_flat.find( aKey );
        return Bool( t ? Flag( m_flat, aKey ) : aDefault );
    };

    // (KiCad writes none of these for a derived symbol)
    if( !child )
    {
        aOut.push_back( Make( Type::FLAG, "in_bom", Tr( "In the bill of materials" ), flags, flag( "in_bom", true ) ) );
        aOut.push_back( Make( Type::FLAG, "on_board", Tr( "On the board" ), flags, flag( "on_board", true ) ) );

        if( m_version >= SCH_KICAD_8 )
            aOut.push_back( Make( Type::FLAG, "exclude_from_sim", Tr( "Exclude from simulation" ), flags, flag( "exclude_from_sim", false ) ) );

        std::vector<std::pair<std::string, std::string>> power = { { "", Tr( "No" ) }, { "global", Tr( "Power symbol" ) } };

        if( m_version >= SCH_POWER_SCOPE )
            power.push_back( { "local", Tr( "Power symbol of one sheet" ) } );

        aOut.push_back( Choice( "power", Tr( "Power symbol" ), flags, lib.localPower ? "local" : lib.power ? "global" : "", power ) );
        aOut.push_back( Make( Type::FLAG, "pin_numbers", Tr( "Show pin numbers" ), pins, Bool( lib.showPinNumbers ) ) );
        aOut.push_back( Make( Type::FLAG, "pin_names", Tr( "Show pin names" ), pins, Bool( lib.showPinNames ) ) );
        aOut.push_back( Make( Type::NUMBER, "pin_name_offset", Tr( "Pin name offset (0: over the pin)" ), pins,
                              FormatNumber( lib.pinNameOffset ), "mm" ) );
        aOut.push_back( Make( Type::ACTION, "unit.add", Tr( "Add a unit" ), units, "" ) );

        if( lib.unitCount > 1 )
        {
            const std::string last( 1, (char) ( 'A' + ( lib.unitCount - 1 ) % 26 ) );
            aOut.push_back( Make( Type::ACTION, "unit.remove", TrF( "Remove unit {0} with its pins", { last } ), units, "" ) );
        }
    }

    for( const Tokens& k : m_flat.kids )
    {
        const std::string name = k.head() == "property" ? propertyName( k ) : std::string();

        if( !name.empty() && !isMandatory( name ) && name.compare( 0, 3, "ki_" ) != 0 )
            aOut.push_back( Make( Type::TEXT, "field." + name, name, fields, propertyValue( k ) ) );
    }

    aOut.push_back( Make( Type::TEXT, "field_add", Tr( "New field: its name" ), fields, "" ) );
}


bool SymbolEditor::setPart( Tree& aTree, const std::string& aKey, const std::string& aValue, std::string& aError )
{
    Tokens& root = aTree.Root( m_symbol );

    if( aKey == "name" )
    {
        const std::string name = SafePartName( aValue );

        if( name.empty() )
        {
            aError = Tr( "The part needs a name" );
            return false;
        }

        if( name == m_name )
            return true;

        if( !textOf( name ).empty() )
        {
            aError = TrF( "The library already has a symbol \"{0}\"", { name } );
            return false;
        }

        if( Tokens* value = findProperty( root, "Value" ); value && propertyValue( *value ) == m_name )
            value->kids[firstText( *value ) + 2] = Tokens::Quoted( name );

        // symbols that take their drawing from this one
        for( size_t i = 0; i < m_doc.ItemCount(); ++i )
        {
            if( (int) i == m_symbol || nameAt( (int) i ).empty() || m_doc.Item( i ).body.find( "(extends" ) == std::string::npos )
                continue;

            Tokens* parent = aTree.Root( (int) i ).find( "extends" );

            if( parent && parent->str( 0 ) == m_name )
                parent->kids[1] = Tokens::Quoted( name );
        }

        RenameSymbol( root, name );
        m_name = name;
        return true;
    }

    if( aKey.compare( 0, 6, "field." ) == 0 )
    {
        setProperty( root, aKey.substr( 6 ), aValue );
        return true;
    }

    if( aKey == "field_add" )
    {
        if( aValue.empty() || findProperty( root, aValue ) )
        {
            aError = aValue.empty() ? Tr( "The part needs a name" ) : TrF( "There is already a field \"{0}\"", { aValue } );
            return false;
        }

        setProperty( root, aValue, "" );
        return true;
    }

    if( derived( aTree ) )
    {
        aError = Tr( "The drawing of this symbol comes from another one; edit that symbol instead" );
        return false;
    }

    if( aKey == "in_bom" || aKey == "on_board" || aKey == "exclude_from_sim" )
    {
        Put( root, Tokens::List( aKey, { aValue == "1" ? "yes" : "no" } ), SYMBOL );
        return true;
    }

    if( aKey == "power" )
    {
        DropFlag( root, "power" );

        if( !aValue.empty() )
            Put( root, m_version >= SCH_POWER_SCOPE ? Tokens::List( "power", { aValue } ) : Tokens::List( "power" ), SYMBOL );

        return true;
    }

    if( aKey == "pin_numbers" || aKey == "pin_names" )
    {
        Tokens list = root.find( aKey ) ? *root.find( aKey ) : Tokens::List( aKey );
        DropFlag( list, "hide" );

        if( aValue != "1" )
            list.add( m_version >= SCH_HIDE_LISTS ? Tokens::List( "hide", { "yes" } ) : Tokens::Atom( "hide" ) );

        if( list.kids.size() > 1 )
            Put( root, std::move( list ), SYMBOL );
        else
            root.removeAll( aKey );

        return true;
    }

    if( aKey == "pin_name_offset" )
    {
        double v = 0.0;

        if( !ParseUserNumber( aValue, 100.0, v, aError ) )
            return false;

        Tokens list = root.find( "pin_names" ) ? *root.find( "pin_names" ) : Tokens::List( "pin_names" );
        list.removeAll( "offset" );

        if( std::fabs( v - LibSymbol().pinNameOffset ) > QUANTUM / 2 )
            Put( list, Tokens::List( "offset", { FileNumber( v, QUANTUM ) } ), { "offset", "hide" } );

        if( list.kids.size() > 1 )
            Put( root, std::move( list ), SYMBOL );
        else
            root.removeAll( "pin_names" );

        return true;
    }

    if( aKey == "unit.add" )
    {
        const int units = read().unitCount, styles = read().bodyStyleCount;

        if( units >= 250 )
            return true;

        for( int style = 1; style <= styles; ++style )
        {
            // a symbol without items of its first unit gets the list for it too
            unitList( root, 1, style );
            unitList( root, units + 1, style );
        }

        return true;
    }

    if( aKey == "unit.remove" )
    {
        const int units = read().unitCount;

        if( units < 2 )
            return true;

        root.kids.erase( std::remove_if( root.kids.begin(), root.kids.end(),
                                         [&]( const Tokens& k )
                                         {
                                             int unit = 0, style = 0;

                                             if( k.head() == "symbol" )
                                                 unitOf( k.str( 0 ), unit, style );

                                             return unit == units;
                                         } ),
                         root.kids.end() );
        return true;
    }

    aError = Tr( "Unknown property" );
    return false;
}


// ---- making and opening ----------------------------------------------------------------------

std::unique_ptr<PartEditor> part::OpenSymbolEditor( const std::string& aText, const std::string& aName )
{
    return std::make_unique<SymbolEditor>( aText, aName );
}


std::string part::NewSymbolText( const std::string& aName )
{
    const std::string safe = SafePartName( aName );
    const std::string name = QuoteString( safe.empty() ? std::string( "Symbol" ) : safe );
    const std::string flags = " (show_name no) (do_not_autoplace no)", hide = " (hide yes)";
    std::string       text = "(symbol " + name
                       + " (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes) "
                         "(duplicate_pin_numbers_are_jumpers no)";
    text += " (property \"Reference\" \"U\" (at 0 2.54 0)" + flags + LOOK;
    text += " (property \"Value\" " + name + " (at 0 -2.54 0)" + flags + LOOK;

    for( const char* field : { "Footprint", "Datasheet", "Description" } )
        text += " (property \"" + std::string( field ) + "\" \"\" (at 0 0 0)" + flags + hide + LOOK;

    return SymbolLibraryText( Tokens::Parse( text + ")" ), SYM_VERSION_10 );
}

} // namespace kp
