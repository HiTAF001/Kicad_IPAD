/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * The footprint editor: pads, texts, graphics and settings of a .kicad_mod file (see part_edit.h).
 * Every list of the file is an item of the document; the name in front of them is kept apart.
 */
#include "part_edit_impl.h"

#include "edit.h"
#include "fab.h"
#include "geom.h"
#include "i18n.h"
#include "sexpr.h"
#include "symgen.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>

namespace kp
{

using namespace part;

namespace
{

using Type = PartField::Type;

constexpr int FP_VERSION_10 = 20260206; ///< footprint files of KiCad 10
constexpr int FP_OLDEST = 20200000;     ///< KiCad 6; older files name things differently
constexpr int FP_FILL_YES = 20241229;   ///< "(fill yes)" instead of "(fill solid)"

/// File order of a footprint's own lists.
const Order TOP = { "version", "generator", "generator_version", "locked", "layer", "descr", "tags", "property", "path",
                    "sheetname", "sheetfile", "solder_mask_margin", "solder_paste_margin", "solder_paste_margin_ratio",
                    "clearance", "zone_connect", "attr", "stackup", "private_layers", "net_tie_pad_groups",
                    "duplicate_pad_numbers_are_jumpers", "jumper_pad_groups", "units", "fp_text", "fp_text_box", "fp_line",
                    "fp_rect", "fp_circle", "fp_arc", "fp_poly", "fp_curve", "dimension", "pad", "zone", "group",
                    "embedded_fonts", "embedded_files", "model" };

const Order PAD = { "at", "locked", "size", "rect_delta", "drill", "property", "layers", "remove_unused_layers",
                    "keep_end_layers", "zone_layer_connections", "roundrect_rratio", "chamfer_ratio", "chamfer", "net",
                    "pinfunction", "pintype", "die_length", "die_delay", "solder_mask_margin", "solder_paste_margin",
                    "solder_paste_margin_ratio", "clearance", "zone_connect", "thermal_bridge_width",
                    "thermal_bridge_angle", "thermal_gap", "options", "primitives", "padstack", "tenting", "teardrops",
                    "uuid", "tstamp" };

const Order TEXT = { "start", "end", "pts", "margins", "angle", "at", "unlocked", "layer", "hide", "uuid", "tstamp",
                     "effects", "border", "stroke", "knockout", "render_cache" };

const Order SHAPE = { "center", "start", "mid", "end", "pts", "radius", "stroke", "width", "fill", "locked", "layer",
                      "layers", "solder_mask_margin", "net", "uuid", "tstamp" };

const char* CORNERS[] = { "top_left", "top_right", "bottom_left", "bottom_right" };

bool isShape( std::string_view h )
{
    return h == "fp_line" || h == "fp_rect" || h == "fp_circle" || h == "fp_arc" || h == "fp_poly" || h == "fp_curve";
}

bool isText( std::string_view h )
{
    return h == "fp_text" || h == "fp_text_box" || h == "property";
}

/// Width KiCad gives a new line on a layer.
double defaultWidth( const std::string& aLayer )
{
    const bool fab = aLayer == "F.Fab" || aLayer == "B.Fab";
    const bool yard = aLayer == "F.CrtYd" || aLayer == "B.CrtYd" || aLayer == "Edge.Cuts";
    return yard ? 0.05 : fab ? 0.1 : aLayer.find( ".Cu" ) != std::string::npos ? 0.2 : 0.12;
}

/// The technical layers a pad can be on, and how KiCad writes both sides at once.
struct PadLayers
{
    std::string              copper; ///< "front", "back", "all", "outer", "none", or the atoms themselves
    std::vector<std::string> copperAtoms;
    bool                     mask[2] = { false, false }, paste[2] = { false, false };
    std::vector<std::string> others;

    static PadLayers Read( const Tokens& aPad )
    {
        PadLayers     p;
        const Tokens* layers = aPad.find( "layers" );

        for( size_t k = 0; layers && k + 1 < layers->kids.size(); ++k )
        {
            const std::string name = layers->str( k );

            if( name.size() > 3 && name.compare( name.size() - 3, 3, ".Cu" ) == 0 )
                p.copperAtoms.push_back( name );
            else if( name == "*.Mask" || name == "F&B.Mask" )
                p.mask[0] = p.mask[1] = true;
            else if( name == "*.Paste" || name == "F&B.Paste" )
                p.paste[0] = p.paste[1] = true;
            else if( name == "F.Mask" || name == "B.Mask" )
                p.mask[name[0] == 'B'] = true;
            else if( name == "F.Paste" || name == "B.Paste" )
                p.paste[name[0] == 'B'] = true;
            else
                p.others.push_back( name );
        }

        const std::vector<std::string>& c = p.copperAtoms;
        const auto has = [&]( const char* n ) { return std::find( c.begin(), c.end(), n ) != c.end(); };
        p.copper = c.empty()                                                   ? "none"
                   : has( "*.Cu" )                                             ? "all"
                   : has( "F&B.Cu" ) || ( c.size() == 2 && has( "F.Cu" ) && has( "B.Cu" ) ) ? "outer"
                   : c.size() == 1 && has( "F.Cu" )                            ? "front"
                   : c.size() == 1 && has( "B.Cu" )                            ? "back"
                                                                               : "other";
        return p;
    }

    void SetCopper( const std::string& aCopper )
    {
        if( aCopper == copper || aCopper == "other" )
            return;

        copper = aCopper;
        copperAtoms.clear();

        if( copper != "none" )
        {
            copperAtoms.push_back( copper == "all"     ? "*.Cu"
                                   : copper == "outer" ? "F&B.Cu"
                                   : copper == "back"  ? "B.Cu"
                                                       : "F.Cu" );
        }
    }

    void Write( Tokens& aPad ) const
    {
        Tokens layers = Tokens::List( "layers" );
        auto   add = [&]( const std::string& n ) { layers.add( Tokens::Quoted( n ) ); };

        for( const std::string& n : copperAtoms )
            add( n );

        for( const auto& [on, name] : { std::make_pair( mask, "Mask" ), std::make_pair( paste, "Paste" ) } )
        {
            if( on[0] && on[1] )
                add( std::string( "*." ) + name );
            else if( on[0] || on[1] )
                add( std::string( on[0] ? "F." : "B." ) + name );
        }

        for( const std::string& n : others )
            add( n );

        Put( aPad, std::move( layers ), PAD );
    }
};

bool isBack( const std::string& aLayer )
{
    return aLayer.compare( 0, 2, "B." ) == 0;
}

} // anonymous namespace


class FootprintEditor : public PartEditor
{
public:
    explicit FootprintEditor( const std::string& aText ) :
            PartEditor( PartKind::FOOTPRINT )
    {
        // says what is wrong with a file that is no footprint
        Board board;
        LoadFootprintFile( board, aText.data(), aText.size() );

        if( board.version < FP_OLDEST )
            throw std::runtime_error( Tr( "Footprints of KiCad 5 and older cannot be edited" ) );

        m_doc.Load( aText.data(), aText.size() );

        if( !nameRange( aText, m_nameStart, m_nameEnd ) )
            throw std::runtime_error( Tr( "The library file is not a footprint" ) );

        const Tokens name = Tokens::Parse( "(n " + aText.substr( m_nameStart, m_nameEnd - m_nameStart ) + ")" );
        m_fileName = m_name = name.str( 0 );
        m_names[m_doc.StateId()] = m_name;
    }

    std::string Text() const override
    {
        std::string text = m_doc.Text();

        if( m_name != m_fileName )
            text.replace( m_nameStart, m_nameEnd - m_nameStart, QuoteString( m_name ) );

        return text;
    }

    void Show( Board& aBoard, std::shared_ptr<const Schematic>& aSheet ) override
    {
        aSheet.reset();
        aBoard = view();
    }

    bool Has( ItemType aType, int aIndex ) override { return find( aType, aIndex ).doc >= 0; }

    std::vector<PartEntry>   Entries() override;
    std::vector<PartProblem> Check() override;

protected:
    Handle find( ItemType aType, int aIndex ) override
    {
        const Board& b = view();
        int          item = -1;

        if( aType == ItemType::PAD && aIndex >= 0 && aIndex < (int) b.pads.size() )
            item = b.pads[(size_t) aIndex].docItem;
        else if( aType == ItemType::TEXT && aIndex >= 0 && aIndex < (int) b.texts.size() )
            item = b.texts[(size_t) aIndex].docItem;
        else if( aType == ItemType::SHAPE && aIndex >= 0 && aIndex < (int) b.shapes.size() )
            item = b.shapes[(size_t) aIndex].docItem;

        Handle h;

        if( item < 0 || item >= (int) m_live.size() )
            return h;

        const std::string key = headOf( m_live[(size_t) item] );

        if( key == "pad" || isText( key ) || isShape( key ) )
            h.doc = m_live[(size_t) item];

        return h;
    }

    bool itemOf( const Handle& aHandle, ItemType& aType, int& aIndex ) override
    {
        const Board& b = view();
        const int    item = (int) ( std::find( m_live.begin(), m_live.end(), aHandle.doc ) - m_live.begin() );

        auto search = [&]( const auto& aList, ItemType aAs )
        {
            for( size_t i = 0; i < aList.size(); ++i )
            {
                if( aList[i].docItem == item )
                {
                    aType = aAs;
                    aIndex = (int) i;
                    return true;
                }
            }

            return false;
        };

        return search( b.pads, ItemType::PAD ) || search( b.shapes, ItemType::SHAPE ) || search( b.texts, ItemType::TEXT );
    }

    int version() override { return view().version; }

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
        return item && !isOwnField( *item );
    }

private:
    /// The two texts every footprint has.
    static bool isOwnField( const Tokens& aItem )
    {
        const std::string what = aItem.str( 0 );
        return ( aItem.head() == "property" && ( what == "Reference" || what == "Value" ) )
               || ( aItem.head() == "fp_text" && ( what == "reference" || what == "value" ) );
    }

    static bool nameRange( const std::string& aText, size_t& aStart, size_t& aEnd )
    {
        const auto space = []( char c ) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
        size_t     at = aText.find( '(' );

        if( at == std::string::npos )
            return false;

        ++at;

        while( at < aText.size() && space( aText[at] ) )
            ++at;

        while( at < aText.size() && !space( aText[at] ) && aText[at] != '"' )
            ++at;

        while( at < aText.size() && space( aText[at] ) )
            ++at;

        aStart = at;

        if( at >= aText.size() || aText[at] == '(' || aText[at] == ')' )
            return false;

        if( aText[at] == '"' )
        {
            for( ++at; at < aText.size() && aText[at] != '"'; ++at )
            {
                if( aText[at] == '\\' )
                    ++at;
            }

            aEnd = std::min( at + 1, aText.size() );
            return true;
        }

        while( at < aText.size() && !space( aText[at] ) && aText[at] != '(' && aText[at] != ')' )
            ++at;

        aEnd = at;
        return true;
    }

    /// The footprint as it is now, as a board; also refreshes m_live.
    const Board& view()
    {
        if( m_viewState != m_doc.StateId() || !m_viewState )
        {
            const std::string text = Text();
            Board             board;
            LoadFootprintFile( board, text.data(), text.size() );
            m_board = std::move( board );
            m_live = m_doc.LiveItems();
            m_viewState = m_doc.StateId();
        }

        return m_board;
    }

    std::string headOf( int aDoc ) const
    {
        const std::string& body = m_doc.Item( (size_t) aDoc ).body;
        const size_t       start = body.find_first_not_of( " \t\r\n", 1 );
        return start == std::string::npos ? std::string()
                                          : body.substr( start, body.find_first_of( " \t\r\n()\"", start ) - start );
    }

    /// Document index of the first list aHead, -1 if there is none.
    int top( const std::string& aHead ) const
    {
        for( int i : m_doc.LiveItems() )
        {
            if( headOf( i ) == aHead )
                return i;
        }

        return -1;
    }

    /// Insert a new list where KiCad writes its kind, after those of the same kind.
    int insertTop( const Tokens& aItem )
    {
        auto rank = [&]( const std::string& aHead )
        {
            for( size_t i = 0; i < TOP.size(); ++i )
            {
                if( TOP[i] == aHead )
                    return (int) i;
            }

            return -1;
        };

        const std::string head( aItem.head() );
        const int         mine = rank( head );
        int               after = -1, first = -1;

        for( int i : m_doc.LiveItems() )
        {
            const int other = rank( headOf( i ) );

            if( first < 0 )
                first = i;

            // graphics of all kinds are written one after the other
            if( other >= 0 && ( other <= mine || ( isShape( head ) && isShape( headOf( i ) ) ) ) )
                after = i;
        }

        std::string text = FormatTokens( aItem, 1 );
        std::string space = "\n\t";

        if( first >= 0 && m_doc.Item( (size_t) first ).ws.find( "\r\n" ) != std::string::npos )
        {
            space = "\r\n\t";

            for( size_t at = text.find( '\n' ); at != std::string::npos; at = text.find( '\n', at + 2 ) )
                text.insert( at, 1, '\r' );
        }

        return after >= 0 ? m_doc.InsertAfter( after, text, space ) : m_doc.InsertBefore( first, text, space );
    }

    /// Give a new item an identifier of its own, if this file's items have one.
    void freshId( Tokens& aItem, bool aAlways )
    {
        const bool had = aItem.find( "uuid" ) || aItem.find( "tstamp" );
        aItem.removeAll( "uuid" );
        aItem.removeAll( "tstamp" );

        if( !had && !aAlways )
            return;

        const Order& order = aItem.head() == "pad" ? PAD : isText( aItem.head() ) ? TEXT : SHAPE;

        if( version() >= KICAD_8 )
            Put( aItem, Tokens::List( "uuid", { QuoteString( NewUuid() ) } ), order );
        else
            Put( aItem, Tokens::List( "tstamp", { NewUuid() } ), order );
    }

    /// Whether the file's pads, texts and graphics carry identifiers (KiCad's own libraries: no).
    bool hasIds()
    {
        for( int i : m_doc.LiveItems() )
        {
            const std::string head = headOf( i );

            if( head == "pad" || isShape( head ) || isText( head ) )
            {
                const std::string& body = m_doc.Item( (size_t) i ).body;
                return body.find( "(uuid" ) != std::string::npos || body.find( "(tstamp" ) != std::string::npos;
            }
        }

        return true;
    }

    std::vector<std::pair<std::string, std::string>> layerChoices( bool aText );

    PartField layerField( const Tokens& aItem );
    bool      setLayer( Tokens& aItem, const std::string& aLayer );
    void      padFields( const Tokens& aPad, std::vector<PartField>& aOut );
    bool      setPad( Tokens& aPad, const std::string& aKey, const std::string& aValue, std::string& aError );
    void      setPadType( Tokens& aPad, const std::string& aType );
    void      setPadShape( Tokens& aPad, const std::string& aShape );
    void      textFields( const Tokens& aText, std::vector<PartField>& aOut );
    bool      setText( Tokens& aText, const std::string& aKey, const std::string& aValue, std::string& aError );
    bool      setTopNumber( Tree& aTree, const std::string& aKey, const std::string& aValue, double aFactor,
                            std::string& aError );
    std::string topNumber( const std::string& aKey, double aFactor );

    size_t           m_nameStart = 0, m_nameEnd = 0;
    std::string      m_fileName; ///< the name the document's text has
    Board            m_board;
    std::vector<int> m_live;     ///< document index of the n-th list of the file
    uint64_t         m_viewState = 0;
};


namespace
{

const char* TOP_LAYERS[] = { "F.SilkS", "B.SilkS", "F.Fab", "B.Fab", "F.CrtYd", "B.CrtYd", "F.Cu", "B.Cu", "F.Mask",
                             "B.Mask", "F.Paste", "B.Paste", "F.Adhes", "B.Adhes", "Edge.Cuts", "Margin", "Dwgs.User",
                             "Cmts.User", "Eco1.User", "Eco2.User", "User.1", "User.2", "User.3", "User.4", "User.5",
                             "User.6", "User.7", "User.8", "User.9" };

/// KiCad gives no number to a hole without copper and to an opening in the mask or the paste.
bool hasNumber( const Tokens& aPad )
{
    return aPad.str( 1 ) != "np_thru_hole"
           && ( aPad.find( "padstack" ) || !PadLayers::Read( aPad ).copperAtoms.empty() );
}


std::string shapeTitle( std::string_view aHead )
{
    return aHead == "fp_line"     ? Tr( "Line" )
           : aHead == "fp_rect"   ? Tr( "Rectangle" )
           : aHead == "fp_circle" ? Tr( "Circle" )
           : aHead == "fp_arc"    ? Tr( "Arc" )
           : aHead == "fp_poly"   ? Tr( "Polygon" )
                                  : Tr( "Curve" );
}

std::vector<std::pair<std::string, std::string>> padTypes()
{
    return { { "smd", Tr( "SMD" ) },
             { "thru_hole", Tr( "Through-hole (plated)" ) },
             { "np_thru_hole", Tr( "Through-hole (non-plated)" ) },
             { "connect", Tr( "Edge connector" ) } };
}

std::vector<std::pair<std::string, std::string>> zoneChoices()
{
    return { { "", Tr( "As the board says" ) },
             { "1", Tr( "Thermal relief" ) },
             { "2", Tr( "Solid" ) },
             { "3", Tr( "Thermal relief for through-hole pads only" ) },
             { "0", Tr( "Not connected" ) } };
}

std::string percent( const Tokens* aList )
{
    return aList ? FormatNumber( std::round( aList->num( 0 ) * 1e6 ) / 1e4 ) : std::string();
}

std::string styleOf( const Tokens& aPad )
{
    const std::string shape = aPad.str( 2 );
    const Tokens*     chamfer = aPad.find( "chamfer" );
    return shape == "roundrect" && chamfer && chamfer->kids.size() > 1 ? "chamfered" : shape;
}

/// "(drill oval 1 2 (offset 0.1 0))": the numbers of the hole.
Pt holeOf( const Tokens& aPad )
{
    const Tokens* drill = aPad.find( "drill" );
    Pt            hole;

    if( !drill )
        return hole;

    std::vector<double> n;

    for( size_t k = 0; k + 1 < drill->kids.size(); ++k )
    {
        if( !drill->kids[k + 1].list && drill->str( k ) != "oval" )
            n.push_back( drill->num( k ) );
    }

    if( !n.empty() )
        hole = Pt( n[0], n.size() > 1 ? n[1] : n[0] );

    return hole;
}

void setHole( Tokens& aPad, const Pt& aHole, const Pt& aOffset )
{
    aPad.removeAll( "drill" );
    Tokens drill = Tokens::List( "drill" );

    if( aHole.x > 0.0 )
    {
        if( std::fabs( aHole.x - aHole.y ) > 1e-7 )
        {
            drill.add( Tokens::Atom( "oval" ) );
            drill.add( Tokens::Atom( FormatNumber( aHole.x ) ) );
            drill.add( Tokens::Atom( FormatNumber( aHole.y ) ) );
        }
        else
        {
            drill.add( Tokens::Atom( FormatNumber( aHole.x ) ) );
        }
    }

    if( aOffset.x != 0.0 || aOffset.y != 0.0 )
        drill.add( Tokens::List( "offset", { FormatNumber( aOffset.x ), FormatNumber( aOffset.y ) } ) );

    if( drill.kids.size() > 1 )
        Put( aPad, std::move( drill ), PAD );
}

Pt offsetOf( const Tokens& aPad )
{
    const Tokens* drill = aPad.find( "drill" );
    const Tokens* offset = drill ? drill->find( "offset" ) : nullptr;
    return offset ? Pt( offset->num( 0 ), offset->num( 1 ) ) : Pt();
}

} // anonymous namespace


std::vector<std::pair<std::string, std::string>> FootprintEditor::layerChoices( bool aText )
{
    std::vector<std::pair<std::string, std::string>> out;
    const Board&                                     b = view();

    for( const char* name : TOP_LAYERS )
    {
        const int layer = b.LayerIndex( name );

        if( layer >= 0 && !( aText && std::string( name ).find( "CrtYd" ) != std::string::npos ) )
            out.push_back( { name, b.layers[(size_t) layer].display.empty() ? name : b.layers[(size_t) layer].display } );
    }

    return out;
}


PartField FootprintEditor::layerField( const Tokens& aItem )
{
    const Tokens* layer = aItem.find( "layer" );

    if( !layer )
        layer = aItem.find( "layers" );

    return Choice( "layer", Tr( "Layer" ), "", layer ? layer->str( 0 ) : std::string(), layerChoices( isText( aItem.head() ) ) );
}


bool FootprintEditor::setLayer( Tokens& aItem, const std::string& aLayer )
{
    if( view().LayerIndex( aLayer ) < 0 )
        return false;

    const Tokens*     was = aItem.find( "layer" );
    const std::string old = was ? was->str( 0 ) : std::string();
    const bool        knockout = was && Flag( *was, "knockout" );
    Tokens            layer = Tokens::List( "layer", { QuoteString( aLayer ) } );

    if( knockout )
        layer.add( Tokens::Atom( "knockout" ) );

    aItem.removeAll( "layers" );
    Put( aItem, std::move( layer ), isText( aItem.head() ) ? TEXT : SHAPE );

    // letters on the back are read from the back
    if( isText( aItem.head() ) && isBack( old ) != isBack( aLayer ) )
    {
        Effects e = ReadEffects( aItem );
        e.mirror = isBack( aLayer );
        WriteEffects( aItem, e, version(), TEXT );
    }

    return true;
}


// ---- pads ------------------------------------------------------------------------------------

void FootprintEditor::padFields( const Tokens& pad, std::vector<PartField>& aOut )
{
    const std::string place = Tr( "Position" ), size = Tr( "Size" ), hole = Tr( "Hole" ), layers = Tr( "Layers" ),
                      clearance = Tr( "Clearances" );
    const std::string type = pad.str( 1 ), style = styleOf( pad );
    const Tokens*     at = pad.find( "at" );
    const bool        stack = pad.find( "padstack" ) != nullptr;

    if( hasNumber( pad ) )
        aOut.push_back( Make( Type::TEXT, "number", Tr( "Pad number" ), "", pad.str( 0 ) ) );


    if( !stack )
    {
        aOut.push_back( Choice( "type", Tr( "Pad type" ), "", type, padTypes() ) );
        std::vector<std::pair<std::string, std::string>> shapes = { { "circle", Tr( "Circle" ) },
                                                                    { "rect", Tr( "Rectangle" ) },
                                                                    { "roundrect", Tr( "Rounded rectangle" ) },
                                                                    { "oval", Tr( "Oval" ) },
                                                                    { "chamfered", Tr( "Chamfered rectangle" ) } };

        if( style == "trapezoid" )
            shapes.push_back( { style, Tr( "Trapezoid" ) } );
        else if( style == "custom" )
            shapes.push_back( { style, Tr( "Custom shape" ) } );

        aOut.push_back( Choice( "shape", Tr( "Shape" ), "", style, shapes ) );
    }

    aOut.push_back( Make( Type::NUMBER, "at.x", "X", place, NumberText( at, 0 ), "mm" ) );
    aOut.push_back( Make( Type::NUMBER, "at.y", "Y", place, NumberText( at, 1 ), "mm" ) );
    aOut.push_back( Make( Type::NUMBER, "angle", Tr( "Angle" ), place, FormatNumber( at ? NormalAngle( at->num( 2 ) ) : 0.0 ), "°" ) );

    if( stack )
        return;

    const Tokens* dims = pad.find( "size" );
    aOut.push_back( Make( Type::NUMBER, "size.x", style == "circle" ? Tr( "Diameter" ) : Tr( "Width" ), size,
                          NumberText( dims, 0 ), "mm" ) );

    if( style != "circle" )
        aOut.push_back( Make( Type::NUMBER, "size.y", Tr( "Height" ), size, NumberText( dims, 1 ), "mm" ) );

    if( style == "roundrect" || style == "chamfered" )
    {
        const Tokens* ratio = pad.find( "roundrect_rratio" );
        aOut.push_back( Make( Type::NUMBER, "corner", Tr( "Corner radius" ), size, ratio ? percent( ratio ) : "25", "%" ) );
    }

    if( style == "chamfered" )
    {
        const Tokens* chamfer = pad.find( "chamfer" );
        aOut.push_back( Make( Type::NUMBER, "chamfer", Tr( "Chamfer" ), size, percent( pad.find( "chamfer_ratio" ) ), "%" ) );
        const std::string names[] = { Tr( "Top left corner" ), Tr( "Top right corner" ), Tr( "Bottom left corner" ),
                                      Tr( "Bottom right corner" ) };

        for( int i = 0; i < 4; ++i )
            aOut.push_back( Make( Type::FLAG, std::string( "corner." ) + CORNERS[i], names[i], size, Bool( Flag( *chamfer, CORNERS[i] ) ) ) );
    }

    const Pt offset = offsetOf( pad );

    if( type == "thru_hole" || type == "np_thru_hole" )
    {
        const Pt   d = holeOf( pad );
        const bool oval = std::fabs( d.x - d.y ) > 1e-7;
        aOut.push_back( Make( Type::NUMBER, "hole.x", Tr( "Hole width" ), hole, FormatNumber( d.x ), "mm" ) );
        aOut.push_back( Make( Type::NUMBER, "hole.y", Tr( "Hole height" ), hole, oval ? FormatNumber( d.y ) : FormatNumber( d.x ), "mm" ) );
        aOut.push_back( Make( Type::NUMBER, "offset.x", Tr( "Pad offset X" ), hole, FormatNumber( offset.x ), "mm" ) );
        aOut.push_back( Make( Type::NUMBER, "offset.y", Tr( "Pad offset Y" ), hole, FormatNumber( offset.y ), "mm" ) );
    }

    const PadLayers on = PadLayers::Read( pad );
    std::vector<std::pair<std::string, std::string>> copper = { { "front", Tr( "Front" ) },
                                                                { "back", Tr( "Back" ) },
                                                                { "all", Tr( "All copper layers" ) },
                                                                { "outer", Tr( "Front and back" ) },
                                                                { "none", Tr( "No copper" ) } };

    if( on.copper == "other" )
        copper.push_back( { "other", Tr( "Other layers" ) } );

    aOut.push_back( Choice( "copper", Tr( "Copper" ), layers, on.copper, copper ) );
    aOut.push_back( Make( Type::FLAG, "mask.front", Tr( "Solder mask opening, front" ), layers, Bool( on.mask[0] ) ) );
    aOut.push_back( Make( Type::FLAG, "mask.back", Tr( "Solder mask opening, back" ), layers, Bool( on.mask[1] ) ) );
    aOut.push_back( Make( Type::FLAG, "paste.front", Tr( "Solder paste, front" ), layers, Bool( on.paste[0] ) ) );
    aOut.push_back( Make( Type::FLAG, "paste.back", Tr( "Solder paste, back" ), layers, Bool( on.paste[1] ) ) );

    aOut.push_back( Make( Type::NUMBER, "clearance", Tr( "Clearance" ), clearance, NumberText( pad.find( "clearance" ), 0 ), "mm" ) );
    aOut.push_back( Make( Type::NUMBER, "solder_mask_margin", Tr( "Solder mask expansion" ), clearance,
                          NumberText( pad.find( "solder_mask_margin" ), 0 ), "mm" ) );
    aOut.push_back( Make( Type::NUMBER, "solder_paste_margin", Tr( "Solder paste margin" ), clearance,
                          NumberText( pad.find( "solder_paste_margin" ), 0 ), "mm" ) );
    const Tokens* zone = pad.find( "zone_connect" );
    aOut.push_back( Choice( "zone_connect", Tr( "Connection to copper zones" ), clearance, zone ? zone->str( 0 ) : "", zoneChoices() ) );

    const Tokens* property = pad.find( "property" );
    aOut.push_back( Choice( "property", Tr( "Purpose" ), clearance, property ? property->str( 0 ) : "",
                            { { "", Tr( "None" ) },
                              { "pad_prop_bga", "BGA" },
                              { "pad_prop_fiducial_glob", Tr( "Fiducial of the board" ) },
                              { "pad_prop_fiducial_loc", Tr( "Fiducial of the footprint" ) },
                              { "pad_prop_testpoint", Tr( "Test point" ) },
                              { "pad_prop_heatsink", Tr( "Heat sink" ) },
                              { "pad_prop_castellated", Tr( "Castellated" ) },
                              { "pad_prop_mechanical", Tr( "Mechanical" ) },
                              { "pad_prop_pressfit", Tr( "Press-fit" ) } } ) );
}


void FootprintEditor::setPadType( Tokens& pad, const std::string& aType )
{
    const std::string was = pad.str( 1 );

    if( aType == was )
        return;

    PadLayers  layers = PadLayers::Read( pad );
    const bool back = layers.copper == "back";
    const bool hole = aType == "thru_hole" || aType == "np_thru_hole";
    const Pt   size( pad.find( "size" ) ? pad.find( "size" )->num( 0 ) : 1.0, pad.find( "size" ) ? pad.find( "size" )->num( 1 ) : 1.0 );
    SetArg( pad, 1, aType );

    if( hole )
    {
        layers.SetCopper( "all" );
        layers.mask[0] = layers.mask[1] = true;
        layers.paste[0] = layers.paste[1] = false;
        const double d = std::round( std::min( size.x, size.y ) * 0.5 * 20.0 ) / 20.0;

        if( holeOf( pad ).x <= 0.0 )
            setHole( pad, Pt( std::max( 0.05, d ), std::max( 0.05, d ) ), offsetOf( pad ) );
    }
    else
    {
        layers.SetCopper( back ? "back" : "front" );
        layers.mask[0] = !back;
        layers.mask[1] = back;
        layers.paste[0] = aType == "smd" && !back;
        layers.paste[1] = aType == "smd" && back;
        setHole( pad, Pt(), Pt() );

        for( const char* key : { "remove_unused_layers", "keep_end_layers", "zone_layer_connections" } )
            pad.removeAll( key );
    }

    layers.Write( pad );

    // a hole without copper is no connection
    if( aType == "np_thru_hole" )
        SetArg( pad, 0, Tokens::Quoted( "" ).text );
}


void FootprintEditor::setPadShape( Tokens& pad, const std::string& aShape )
{
    const std::string was = styleOf( pad );

    if( aShape == was || aShape == "custom" || aShape == "trapezoid" )
        return;

    SetArg( pad, 2, aShape == "chamfered" ? "roundrect" : aShape );

    for( const char* key : { "rect_delta", "chamfer_ratio", "chamfer", "options", "primitives" } )
        pad.removeAll( key );

    if( aShape == "roundrect" || aShape == "chamfered" )
    {
        // KiCad's libraries (IPC-7351): a quarter of the shorter side, at most 0.25 mm
        const Tokens* size = pad.find( "size" );
        const double  side = size ? std::min( size->num( 0 ), size->num( 1 ) ) : 1.0;
        const double  ratio = side > 1.0 ? std::round( 0.25 / side * 1e6 ) / 1e6 : 0.25;
        Put( pad, Tokens::List( "roundrect_rratio", { aShape == "chamfered" ? "0" : FormatNumber( ratio ) } ), PAD );
    }
    else
    {
        pad.removeAll( "roundrect_rratio" );
    }

    if( aShape == "chamfered" )
    {
        Put( pad, Tokens::List( "chamfer_ratio", { "0.2" } ), PAD );
        Put( pad, Tokens::List( "chamfer", { "top_left" } ), PAD );
    }

    if( aShape == "circle" )
    {
        if( Tokens* size = pad.find( "size" ) )
            SetArg( *size, 1, size->kids.size() > 1 ? size->kids[1].text : "1" );
    }
}


bool FootprintEditor::setPad( Tokens& pad, const std::string& aKey, const std::string& aValue, std::string& aError )
{
    const bool on = aValue == "1";

    if( aKey == "number" && !hasNumber( pad ) )
        return true;

    if( aKey == "number" )
    {
        SetArg( pad, 0, Tokens::Quoted( aValue ).text );
        return true;
    }

    if( aKey == "type" )
    {
        setPadType( pad, aValue );
        return true;
    }

    if( aKey == "shape" )
    {
        setPadShape( pad, aValue );
        return true;
    }

    if( aKey == "copper" || aKey.compare( 0, 5, "mask." ) == 0 || aKey.compare( 0, 6, "paste." ) == 0 )
    {
        PadLayers layers = PadLayers::Read( pad );

        if( aKey == "copper" )
            layers.SetCopper( aValue );
        else
            ( aKey[0] == 'm' ? layers.mask : layers.paste )[aKey.back() == 'k'] = on;

        layers.Write( pad );
        return true;
    }

    if( aKey.compare( 0, 7, "corner." ) == 0 )
    {
        const Tokens*            chamfer = pad.find( "chamfer" );
        std::vector<std::string> corners;

        for( const char* corner : CORNERS )
        {
            if( aKey.substr( 7 ) == corner ? on : chamfer && Flag( *chamfer, corner ) )
                corners.push_back( corner );
        }

        if( corners.empty() )
        {
            aError = Tr( "A chamfered pad needs at least one cut corner" );
            return false;
        }

        Put( pad, Tokens::List( "chamfer", corners ), PAD );
        return true;
    }

    if( aKey == "zone_connect" || aKey == "property" )
    {
        pad.removeAll( aKey );

        if( !aValue.empty() )
            Put( pad, Tokens::List( aKey, { aValue } ), PAD );

        return true;
    }

    const bool own = aKey == "clearance" || aKey == "solder_mask_margin" || aKey == "solder_paste_margin";

    if( own && aValue.empty() )
    {
        pad.removeAll( aKey );
        return true;
    }

    double v = 0.0;

    if( !ParseUserNumber( aValue, aKey == "angle" ? 3600.0 : 1000.0, v, aError ) )
        return false;

    auto bad = [&]()
    {
        aError = TrF( "\"{0}\" is not a valid number here", { aValue } );
        return false;
    };

    if( aKey == "at.x" || aKey == "at.y" )
    {
        if( Tokens* at = pad.find( "at" ) )
            SetArg( *at, aKey.back() == 'y', FileNumber( v, 1e-6 ) );
    }
    else if( aKey == "angle" )
    {
        if( Tokens* at = pad.find( "at" ) )
        {
            v = NormalAngle( v );

            if( v != 0.0 )
                SetArg( *at, 2, FormatNumber( v ) );
            else if( at->kids.size() > 3 )
                at->kids.erase( at->kids.begin() + 3 );
        }
    }
    else if( aKey == "size.x" || aKey == "size.y" )
    {
        Tokens* size = pad.find( "size" );

        if( v < 0.001 || !size )
            return bad();

        SetArg( *size, aKey.back() == 'y', FileNumber( v, 1e-6 ) );

        if( styleOf( pad ) == "circle" )
            SetArg( *size, 1, FileNumber( v, 1e-6 ) );
    }
    else if( aKey == "corner" || aKey == "chamfer" )
    {
        if( v < 0.0 || v > 50.0 )
            return bad();

        Put( pad, Tokens::List( aKey == "corner" ? "roundrect_rratio" : "chamfer_ratio", { FormatNumber( v / 100.0 ) } ), PAD );
    }
    else if( aKey == "hole.x" || aKey == "hole.y" )
    {
        Pt         hole = holeOf( pad );
        const bool round = std::fabs( hole.x - hole.y ) < 1e-7;

        if( v < 0.01 )
            return bad();

        // the width of a round hole is its diameter
        if( aKey == "hole.x" )
            hole = Pt( v, round ? v : hole.y );
        else
            hole.y = v;

        setHole( pad, hole, offsetOf( pad ) );
    }
    else if( aKey == "offset.x" || aKey == "offset.y" )
    {
        Pt offset = offsetOf( pad );
        ( aKey.back() == 'x' ? offset.x : offset.y ) = v;
        setHole( pad, holeOf( pad ), offset );
    }
    else if( own )
    {
        if( aKey == "clearance" && v < 0.0 )
            return bad();

        Put( pad, Tokens::List( aKey, { FileNumber( v, 1e-6 ) } ), PAD );
    }

    return true;
}


// ---- texts -----------------------------------------------------------------------------------

void FootprintEditor::textFields( const Tokens& text, std::vector<PartField>& aOut )
{
    const std::string place = Tr( "Position" );
    const bool        property = text.head() == "property", box = text.head() == "fp_text_box";
    const std::string what = property || !box ? text.str( 0 ) : "";
    const bool        reference = what == "Reference" || what == "reference", value = what == "Value" || what == "value";

    aOut.push_back( Make( reference || value ? Type::TEXT : Type::LONG_TEXT, "text",
                          reference  ? Tr( "Reference" )
                          : value    ? Tr( "Value" )
                          : property ? what
                                     : Tr( "Text" ),
                          "", text.str( box ? 0 : 1 ) ) );
    aOut.push_back( layerField( text ) );

    if( !box )
        aOut.push_back( Make( Type::FLAG, "visible", Tr( "Visible" ), "", Bool( !Flag( text, "hide" ) ) ) );

    if( const Tokens* at = text.find( "at" ) )
    {
        aOut.push_back( Make( Type::NUMBER, "at.x", "X", place, NumberText( at, 0 ), "mm" ) );
        aOut.push_back( Make( Type::NUMBER, "at.y", "Y", place, NumberText( at, 1 ), "mm" ) );
        aOut.push_back( Make( Type::NUMBER, "angle", Tr( "Angle" ), place, FormatNumber( NormalAngle( at->num( 2 ) ) ), "°" ) );
    }

    EffectFields( ReadEffects( text ), true, true, aOut );
}


bool FootprintEditor::setText( Tokens& text, const std::string& aKey, const std::string& aValue, std::string& aError )
{
    if( aKey == "text" )
    {
        SetArg( text, text.head() == "fp_text_box" ? 0 : 1, Tokens::Quoted( aValue ).text );
        text.removeAll( "render_cache" );
        return true;
    }

    if( aKey == "layer" )
        return setLayer( text, aValue );

    if( aKey == "visible" )
    {
        DropFlag( text, "hide" );

        // KiCad 6 wrote it into the effects
        if( Tokens* effects = text.find( "effects" ) )
            DropFlag( *effects, "hide" );

        if( aValue != "1" && version() >= KICAD_8 )
            Put( text, Tokens::List( "hide", { "yes" } ), TEXT );
        else if( aValue != "1" )
            Put( text, Tokens::Atom( "hide" ), {} );

        return true;
    }

    if( aKey == "at.x" || aKey == "at.y" || aKey == "angle" )
    {
        double  v = 0.0;
        Tokens* at = text.find( "at" );

        if( !ParseUserNumber( aValue, aKey == "angle" ? 3600.0 : 1000.0, v, aError ) )
            return false;

        if( at && aKey == "angle" )
            SetArg( *at, 2, FormatNumber( NormalAngle( v ) ) );
        else if( at )
            SetArg( *at, aKey == "at.y", FileNumber( v, 1e-6 ) );

        text.removeAll( "render_cache" );
        return true;
    }

    Effects e = ReadEffects( text );
    bool    known = false;

    if( !SetEffect( e, aKey, aValue, known, aError ) )
        return false;

    if( known )
    {
        WriteEffects( text, e, version(), TEXT );
        text.removeAll( "render_cache" );
    }

    return true;
}


// ---- items -----------------------------------------------------------------------------------

void FootprintEditor::itemFields( Tree& aTree, const Handle& aHandle, std::vector<PartField>& aOut )
{
    const Tokens* item = aTree.At( aHandle );

    if( !item )
        return;

    if( item->head() == "pad" )
    {
        padFields( *item, aOut );
        return;
    }

    if( isText( item->head() ) )
    {
        textFields( *item, aOut );
        return;
    }

    aOut.push_back( layerField( *item ) );
    StrokeFields( *item, aOut );

    if( item->head() == "fp_rect" || item->head() == "fp_circle" || item->head() == "fp_poly" )
    {
        const Tokens*     fill = item->find( "fill" );
        const std::string how = fill ? fill->str( 0 ) : "";
        aOut.push_back( Make( Type::FLAG, "filled", Tr( "Filled" ), "", Bool( how == "yes" || how == "solid" ) ) );
    }

    PointFields( *item, false, aOut );
}


bool FootprintEditor::setItem( Tree& aTree, const Handle& aHandle, const std::string& aKey, const std::string& aValue,
                               bool&, std::string& aError )
{
    Tokens* item = aTree.At( aHandle );

    if( !item )
        return true;

    if( item->head() == "pad" )
        return setPad( *item, aKey, aValue, aError );

    if( isText( item->head() ) )
        return setText( *item, aKey, aValue, aError );

    if( aKey == "layer" )
        return setLayer( *item, aValue );

    if( aKey == "filled" )
    {
        const bool yes = version() >= FP_FILL_YES;
        Put( *item, Tokens::List( "fill", { aValue == "1" ? yes ? "yes" : "solid" : yes ? "no" : "none" } ), SHAPE );
        return true;
    }

    bool known = false;

    if( !SetStroke( *item, aKey, aValue, SHAPE, known, aError ) )
        return false;

    if( known )
        return true;

    double v = 0.0;

    if( !ParseUserNumber( aValue, 1000.0, v, aError ) )
        return false;

    if( !SetPointField( *item, aKey, v, false, 1e-6 ) )
    {
        aError = TrF( "\"{0}\" is not a valid number here", { aValue } );
        return false;
    }

    return true;
}


bool FootprintEditor::addItem( Tree& aTree, const std::string& aWhat, const std::vector<Pt>& p, const std::string& aText,
                               std::vector<Handle>& aNew, std::string& aError )
{
    Tokens     item;
    const bool ids = hasIds();
    auto       pt = []( const char* aKey, const Pt& q )
    { return Tokens::List( aKey, { FileNumber( q.x, 1e-6 ), FileNumber( q.y, 1e-6 ) } ); };

    if( aWhat == "pad" )
    {
        int last = -1;

        for( int i : m_doc.LiveItems() )
        {
            if( headOf( i ) == "pad" && hasNumber( aTree.Root( i ) ) )
                last = i;
        }

        if( last >= 0 )
        {
            item = aTree.Root( last );
            SetArg( item, 0, Tokens::Quoted( CountOn( item.str( 0 ), 1 ) ).text );

            if( !item.find( "at" ) )
                item.add( Tokens::List( "at", { "0", "0" } ) );

            SetPoint( *item.find( "at" ), p[0], 1e-6 );
        }
        else
        {
            const int  attr = top( "attr" );
            const bool through = attr >= 0 && Flag( aTree.Root( attr ), "through_hole" );
            item = Tokens::Parse( through ? "(pad \"1\" thru_hole circle (at 0 0) (size 1.6 1.6) (drill 0.8) "
                                            "(layers \"*.Cu\" \"*.Mask\"))"
                                          : "(pad \"1\" smd roundrect (at 0 0) (size 1 1.5) (layers \"F.Cu\" \"F.Mask\" "
                                            "\"F.Paste\") (roundrect_rratio 0.25))" );
            SetPoint( *item.find( "at" ), p[0], 1e-6 );
        }

        if( !aText.empty() )
            item.kids[1] = Tokens::Quoted( aText );
    }
    else if( aWhat == "text" )
    {
        if( aText.empty() )
        {
            aError = Tr( "The text is empty" );
            return false;
        }

        item = Tokens::Parse( "(fp_text user \"\" (at 0 0 0) (layer \"F.SilkS\") (effects (font (size 1 1) (thickness 0.15))))" );
        item.kids[2] = Tokens::Quoted( aText );
        SetPoint( *item.find( "at" ), p[0], 1e-6 );
    }
    else
    {
        const std::string layer = aText.empty() ? "F.SilkS" : aText;

        if( view().LayerIndex( layer ) < 0 )
        {
            aError = Tr( "Unknown layer" );
            return false;
        }

        const bool closed = aWhat == "rect" || aWhat == "circle" || aWhat == "poly";
        item = Tokens::List( "fp_" + aWhat );

        if( aWhat == "poly" )
        {
            Tokens pts = Tokens::List( "pts" );

            for( const Pt& q : p )
                pts.add( pt( "xy", q ) );

            item.add( pts );
        }
        else if( aWhat == "circle" )
        {
            item.add( pt( "center", p[0] ) );
            item.add( pt( "end", p[1] ) );
        }
        else if( aWhat == "arc" )
        {
            item.add( pt( "start", p[0] ) );
            item.add( pt( "mid", p[1] ) );
            item.add( pt( "end", p[2] ) );
        }
        else if( aWhat == "rect" )
        {
            item.add( pt( "start", Pt( std::min( p[0].x, p[1].x ), std::min( p[0].y, p[1].y ) ) ) );
            item.add( pt( "end", Pt( std::max( p[0].x, p[1].x ), std::max( p[0].y, p[1].y ) ) ) );
        }
        else if( aWhat == "line" )
        {
            item.add( pt( "start", p[0] ) );
            item.add( pt( "end", p[1] ) );
        }
        else
        {
            aError = Tr( "Unknown item" );
            return false;
        }

        Tokens stroke = Tokens::List( "stroke" );
        stroke.add( Tokens::List( "width", { FormatNumber( defaultWidth( layer ) ) } ) );
        stroke.add( Tokens::List( "type", { "solid" } ) );

        // KiCad 6 has no stroke lists
        if( version() >= 20211229 )
            item.add( std::move( stroke ) );
        else
            item.add( Tokens::List( "width", { FormatNumber( defaultWidth( layer ) ) } ) );

        if( closed )
            item.add( Tokens::List( "fill", { version() >= FP_FILL_YES ? "no" : "none" } ) );

        item.add( Tokens::List( "layer", { QuoteString( layer ) } ) );
    }

    freshId( item, ids );
    Handle h;
    h.doc = insertTop( item );
    aNew.push_back( h );
    return true;
}


bool FootprintEditor::copyItems( Tree& aTree, const std::vector<Handle>& aItems, const Pt& aOffset, int aCopy,
                                 std::vector<Handle>& aNew, std::string& )
{
    std::vector<std::string> numbers;

    for( const Handle& h : aItems )
    {
        if( aTree.At( h )->head() == "pad" )
            numbers.push_back( aTree.At( h )->str( 0 ) );
    }

    const std::map<std::string, int> spans = NumberSpans( numbers );
    const auto                       map = [&]( const Pt& p ) { return p + aOffset; };

    for( const Handle& h : aItems )
    {
        Tokens copy = *aTree.At( h );

        if( isOwnField( copy ) )
        {
            // a second reference or value is a plain text
            const std::string text = copy.str( 1 );
            const bool        reference = copy.str( 0 ) == "Reference" || copy.str( 0 ) == "reference";
            copy.kids[0] = Tokens::Atom( "fp_text" );
            SetArg( copy, 0, "user" );
            SetArg( copy, 1, Tokens::Quoted( reference ? "${REFERENCE}" : "${VALUE}" ).text );
        }
        else if( copy.head() == "property" )
        {
            continue; // field names are unique
        }

        if( copy.head() == "pad" || copy.head() == "fp_text" )
        {
            if( Tokens* at = copy.find( "at" ) )
                SetPoint( *at, map( Pt( at->num( 0 ), at->num( 1 ) ) ), 1e-6 );

            if( Tokens* cache = copy.find( "render_cache" ) )
                MapPoints( *cache, map, 1e-6 );
        }
        else
        {
            MapPoints( copy, map, 1e-6 );
        }

        if( copy.head() == "pad" )
            SetArg( copy, 0, Tokens::Quoted( CountCopy( copy.str( 0 ), spans, aCopy ) ).text );

        freshId( copy, false );
        Handle made;
        made.doc = insertTop( copy );
        aNew.push_back( made );
    }

    return true;
}


// ---- the footprint itself --------------------------------------------------------------------

std::string FootprintEditor::topNumber( const std::string& aKey, double aFactor )
{
    const int i = top( aKey );

    if( i < 0 )
        return std::string();

    return FormatNumber( std::round( Tokens::Parse( m_doc.Item( (size_t) i ).body ).num( 0 ) * aFactor * 1e6 ) / 1e6 );
}


void FootprintEditor::partFields( std::vector<PartField>& aOut )
{
    const std::string flags = Tr( "Fabrication" ), clearance = Tr( "Clearances" );
    auto              text = [&]( const char* aKey ) -> std::string
    {
        const int i = top( aKey );
        return i < 0 ? std::string() : Tokens::Parse( m_doc.Item( (size_t) i ).body ).str( 0 );
    };

    aOut.push_back( Make( Type::TEXT, "name", Tr( "Name" ), "", m_name ) );
    aOut.push_back( Make( Type::LONG_TEXT, "descr", Tr( "Description" ), "", text( "descr" ) ) );
    aOut.push_back( Make( Type::TEXT, "tags", Tr( "Keywords" ), "", text( "tags" ) ) );

    const int    a = top( "attr" );
    const Tokens attr = a < 0 ? Tokens::List( "attr" ) : Tokens::Parse( m_doc.Item( (size_t) a ).body );
    aOut.push_back( Choice( "type", Tr( "Component type" ), "",
                            Flag( attr, "smd" ) ? "smd" : Flag( attr, "through_hole" ) ? "through_hole" : "",
                            { { "smd", Tr( "SMD" ) }, { "through_hole", Tr( "Through-hole" ) }, { "", Tr( "Other" ) } } ) );

    const std::pair<const char*, std::string> all[] = {
        { "exclude_from_pos_files", Tr( "Exclude from position files" ) },
        { "exclude_from_bom", Tr( "Exclude from bill of materials" ) },
        { "board_only", Tr( "Not in the schematic" ) },
        { "dnp", Tr( "Do not populate" ) },
        { "allow_missing_courtyard", Tr( "May have no courtyard" ) },
        { "allow_soldermask_bridges", Tr( "Solder mask bridges between pads allowed" ) },
    };

    for( const auto& [key, label] : all )
        aOut.push_back( Make( Type::FLAG, std::string( "attr." ) + key, label, flags, Bool( Flag( attr, key ) ) ) );

    aOut.push_back( Make( Type::NUMBER, "clearance", Tr( "Clearance" ), clearance, topNumber( "clearance", 1 ), "mm" ) );
    aOut.push_back( Make( Type::NUMBER, "solder_mask_margin", Tr( "Solder mask expansion" ), clearance,
                          topNumber( "solder_mask_margin", 1 ), "mm" ) );
    aOut.push_back( Make( Type::NUMBER, "solder_paste_margin", Tr( "Solder paste margin" ), clearance,
                          topNumber( "solder_paste_margin", 1 ), "mm" ) );
    aOut.push_back( Choice( "zone_connect", Tr( "Connection to copper zones" ), clearance, text( "zone_connect" ), zoneChoices() ) );

    int n = 0;

    for( int i : m_doc.LiveItems() )
    {
        if( headOf( i ) != "model" )
            continue;

        const Tokens      model = Tokens::Parse( m_doc.Item( (size_t) i ).body );
        const std::string group = TrF( "3D model {0}", { std::to_string( n + 1 ) } ), key = "model" + std::to_string( n++ ) + ".";
        aOut.push_back( Make( Type::TEXT, key + "path", Tr( "File" ), group, model.str( 0 ) ) );
        aOut.push_back( Make( Type::FLAG, key + "visible", Tr( "Visible" ), group, Bool( !Flag( model, "hide" ) ) ) );

        const std::pair<const char*, std::string> parts[] = { { "offset", Tr( "Offset" ) }, { "rotate", Tr( "Rotation" ) },
                                                              { "scale", Tr( "Scale" ) } };

        for( const auto& [part, label] : parts )
        {
            const Tokens* list = model.find( part );
            const Tokens* xyz = list ? list->find( "xyz" ) : nullptr;

            for( int k = 0; k < 3; ++k )
            {
                const char axis = (char) ( 'x' + k );
                aOut.push_back( Make( Type::NUMBER, key + part + "." + axis, label + " " + (char) ( 'X' + k ), group,
                                      xyz ? NumberText( xyz, (size_t) k ) : part == std::string( "scale" ) ? "1" : "0",
                                      part == std::string( "offset" )   ? "mm"
                                      : part == std::string( "rotate" ) ? "°"
                                                                        : "" ) );
            }
        }

        aOut.push_back( Make( Type::ACTION, key + "remove", Tr( "Remove the 3D model" ), group, "" ) );
    }

    aOut.push_back( Make( Type::ACTION, "model.add", Tr( "Add a 3D model" ), Tr( "3D models" ), "" ) );
}


bool FootprintEditor::setTopNumber( Tree& aTree, const std::string& aKey, const std::string& aValue, double aFactor,
                                    std::string& aError )
{
    const int i = top( aKey );

    if( aValue.empty() )
    {
        if( i >= 0 )
            m_doc.Remove( i );

        return true;
    }

    double v = 0.0;

    if( !ParseUserNumber( aValue, 1000.0, v, aError ) )
        return false;

    if( i >= 0 )
        SetArg( aTree.Root( i ), 0, FileNumber( v / aFactor, 1e-6 ) );
    else
        insertTop( Tokens::List( aKey, { FileNumber( v / aFactor, 1e-6 ) } ) );

    return true;
}


bool FootprintEditor::setPart( Tree& aTree, const std::string& aKey, const std::string& aValue, std::string& aError )
{
    if( aKey == "name" )
    {
        const std::string name = SafePartName( aValue );

        if( name.empty() )
        {
            aError = Tr( "The part needs a name" );
            return false;
        }

        // the value of a library footprint is its name
        for( int i : m_doc.LiveItems() )
        {
            Tokens* item = isText( headOf( i ) ) ? &aTree.Root( i ) : nullptr;

            if( item && ( item->str( 0 ) == "Value" || item->str( 0 ) == "value" ) && item->str( 1 ) == m_name )
                SetArg( *item, 1, Tokens::Quoted( name ).text );
        }

        // the name is not an item of the document: this makes the step
        const std::vector<int> live = m_doc.LiveItems();

        if( !live.empty() && name != m_name )
            m_doc.Replace( live[0], m_doc.Item( (size_t) live[0] ).body );

        m_name = name;
        return true;
    }

    if( aKey == "descr" || aKey == "tags" || aKey == "zone_connect" )
    {
        const int    i = top( aKey );
        const Tokens value = aKey == "zone_connect" ? Tokens::Atom( aValue ) : Tokens::Quoted( aValue );

        if( aValue.empty() && i >= 0 )
        {
            m_doc.Remove( i );
        }
        else if( i >= 0 )
        {
            SetArg( aTree.Root( i ), 0, value.text );
        }
        else if( !aValue.empty() )
        {
            Tokens item = Tokens::List( aKey );
            item.add( value );
            insertTop( item );
        }

        return true;
    }

    if( aKey == "type" || aKey.compare( 0, 5, "attr." ) == 0 )
    {
        static const char* ALL[] = { "smd", "through_hole", "board_only", "exclude_from_pos_files", "exclude_from_bom",
                                     "allow_missing_courtyard", "dnp", "allow_soldermask_bridges" };
        const int          i = top( "attr" );
        const Tokens       was = i < 0 ? Tokens::List( "attr" ) : aTree.Root( i );
        Tokens             attr = Tokens::List( "attr" );

        for( const char* word : ALL )
        {
            const std::string w = word;
            const bool        kind = w == "smd" || w == "through_hole";
            const bool        on = aKey == "type" && kind ? aValue == w : aKey == "attr." + w ? aValue == "1" : Flag( was, w );

            if( on )
                attr.add( Tokens::Atom( w ) );
        }

        // words of a newer KiCad stay
        for( size_t k = 1; k < was.kids.size(); ++k )
        {
            if( std::none_of( std::begin( ALL ), std::end( ALL ), [&]( const char* w ) { return was.kids[k].text == w; } ) )
                attr.add( was.kids[k] );
        }

        if( attr.kids.size() < 2 && i >= 0 )
            m_doc.Remove( i );
        else if( i >= 0 )
            aTree.Root( i ) = attr;
        else if( attr.kids.size() > 1 )
            insertTop( attr );

        return true;
    }

    if( aKey == "model.add" )
    {
        Tokens model = Tokens::Parse( "(model \"\" (offset (xyz 0 0 0)) (scale (xyz 1 1 1)) (rotate (xyz 0 0 0)))" );

        if( aValue != "1" )
            model.kids[1] = Tokens::Quoted( aValue );

        insertTop( model );
        return true;
    }

    if( aKey.compare( 0, 5, "model" ) == 0 )
    {
        const size_t      dot = aKey.find( '.' );
        const int         wanted = std::atoi( aKey.c_str() + 5 );
        const std::string what = dot == std::string::npos ? "" : aKey.substr( dot + 1 );
        int               n = 0;

        for( int i : m_doc.LiveItems() )
        {
            if( headOf( i ) != "model" || n++ != wanted )
                continue;

            if( what == "remove" )
            {
                m_doc.Remove( i );
                return true;
            }

            Tokens&            model = aTree.Root( i );
            static const Order MODEL = { "hide", "opacity", "offset", "scale", "rotate" };

            if( what == "path" )
            {
                SetArg( model, 0, Tokens::Quoted( aValue ).text );
                return true;
            }

            if( what == "visible" )
            {
                DropFlag( model, "hide" );

                if( aValue != "1" && version() >= KICAD_8 )
                    Put( model, Tokens::List( "hide", { "yes" } ), MODEL );
                else if( aValue != "1" )
                    model.kids.insert( model.kids.begin() + 2, Tokens::Atom( "hide" ) );

                return true;
            }

            const size_t      axisDot = what.find( '.' );
            const std::string list = what.substr( 0, axisDot );
            const int         axis = axisDot == std::string::npos ? -1 : what[axisDot + 1] - 'x';
            double            v = 0.0;

            if( axis < 0 || axis > 2 || ( list != "offset" && list != "scale" && list != "rotate" ) )
                break;

            if( !ParseUserNumber( aValue, 100000.0, v, aError ) )
                return false;

            Tokens* xyz = model.find( list ) ? model.find( list )->find( "xyz" ) : nullptr;

            if( !xyz )
            {
                Tokens      fresh = Tokens::List( list );
                const char* zero = list == "scale" ? "1" : "0";
                fresh.add( Tokens::List( "xyz", { zero, zero, zero } ) );
                Put( model, std::move( fresh ), MODEL );
                xyz = model.find( list )->find( "xyz" );
            }

            SetArg( *xyz, (size_t) axis, FormatNumber( v ) );
            return true;
        }

        aError = Tr( "Unknown property" );
        return false;
    }

    if( aKey == "clearance" || aKey == "solder_mask_margin" || aKey == "solder_paste_margin" )
        return setTopNumber( aTree, aKey, aValue, 1.0, aError );

    aError = Tr( "Unknown property" );
    return false;
}


// ---- list and checks -------------------------------------------------------------------------

std::vector<PartEntry> FootprintEditor::Entries()
{
    std::vector<PartEntry> out;
    const Board&           b = view();
    auto                   layer = [&]( int aLayer )
    { return aLayer >= 0 && aLayer < (int) b.layers.size() ? b.layers[(size_t) aLayer].display : std::string(); };

    for( size_t i = 0; i < b.pads.size(); ++i )
    {
        const Pad& p = b.pads[i];
        PartEntry  e;
        e.type = ItemType::PAD;
        e.index = (int) i;
        e.title = p.number.empty() ? Tr( "No number" ) : TrF( "Pad {0}", { p.number } );
        e.detail = FormatNumber( std::round( p.geom.size.x * 1000 ) / 1000 ) + " × " + FormatNumber( std::round( p.geom.size.y * 1000 ) / 1000 ) + " mm";

        if( p.drill.x > 0.0 )
            e.detail += "  ⌀" + FormatNumber( std::round( std::min( p.drill.x, p.drill.y ) * 1000 ) / 1000 );

        out.push_back( std::move( e ) );
    }

    std::stable_sort( out.begin(), out.end(), []( const PartEntry& x, const PartEntry& y ) { return NaturalLess( x.title, y.title ); } );
    std::set<int> seen;

    for( size_t i = 0; i < b.texts.size(); ++i )
    {
        if( !Has( ItemType::TEXT, (int) i ) || !seen.insert( b.texts[i].docItem ).second )
            continue;

        PartEntry e;
        e.type = ItemType::TEXT;
        e.index = (int) i;
        e.title = b.texts[i].text;
        e.detail = layer( b.texts[i].layer ) + ( b.texts[i].visible ? std::string() : std::string( ", " ) + Tr( "hidden" ) );
        out.push_back( std::move( e ) );
    }

    for( size_t i = 0; i < b.shapes.size(); ++i )
    {
        const Handle h = Has( ItemType::SHAPE, (int) i ) ? find( ItemType::SHAPE, (int) i ) : Handle();

        if( h.doc < 0 || !isShape( headOf( h.doc ) ) || !seen.insert( b.shapes[i].docItem ).second )
            continue;

        PartEntry e;
        e.type = ItemType::SHAPE;
        e.index = (int) i;
        e.title = shapeTitle( headOf( h.doc ) );
        e.detail = layer( b.shapes[i].layer );
        out.push_back( std::move( e ) );
    }

    return out;
}


std::vector<PartProblem> FootprintEditor::Check()
{
    std::vector<PartProblem> out;
    const Board&             b = view();
    const int                a = top( "attr" );
    const Tokens             attr = a < 0 ? Tokens::List( "attr" ) : Tokens::Parse( m_doc.Item( (size_t) a ).body );
    bool                     through = false, smd = false;

    auto tell = [&]( const std::string& aText, std::vector<std::pair<ItemType, int>> aItems )
    { out.push_back( { aText, std::move( aItems ) } ); };

    for( size_t i = 0; i < b.pads.size(); ++i )
    {
        const Pad&                                  p = b.pads[i];
        const std::vector<std::pair<ItemType, int>> me = { { ItemType::PAD, (int) i } };
        const double                                hole = std::min( p.drill.x, p.drill.y );
        bool                                        copper = false;

        for( int layer : p.layers )
            copper = copper || b.layers[(size_t) layer].kind == LayerKind::COPPER;

        through = through || p.attr == PadAttr::PTH;
        smd = smd || ( p.attr == PadAttr::SMD && copper );

        if( p.attr == PadAttr::PTH || p.attr == PadAttr::NPTH )
        {
            if( hole <= 0.0 )
                tell( TrF( "Pad {0} has no hole", { p.number } ), me );
            else if( p.attr == PadAttr::PTH && p.geom.shape != PadShape::CUSTOM
                     && ( p.drill.x >= p.geom.size.x || p.drill.y >= p.geom.size.y ) )
                tell( TrF( "The hole of pad {0} leaves no copper around it", { p.number } ), me );
        }

        if( p.attr != PadAttr::NPTH && copper && p.number.empty() )
            tell( Tr( "A copper pad has no number, so no pin of a symbol can connect to it" ), me );

        // KiCad's antennas have "connect" pads under the mask: nothing is soldered to them
        if( copper && p.attr != PadAttr::NPTH && p.attr != PadAttr::CONN && !p.castellated
            && std::none_of( p.layers.begin(), p.layers.end(),
                             [&]( int l ) { return b.layers[(size_t) l].kind == LayerKind::MASK; } ) )
        {
            // pads under a coating are made of several pads of one number
            bool other = p.number.empty();

            for( const Pad& q : b.pads )
                other = other || ( &q != &p && q.number == p.number );

            if( !other )
                tell( TrF( "Pad {0} is covered by solder mask", { p.number } ), me );
        }
    }

    // copper of different numbers that touches
    CopperIndex index;
    index.Build( b, false, false );
    const std::vector<CuShape>&   shapes = index.Shapes();
    std::set<std::pair<int, int>> told;

    for( size_t i = 0; i < shapes.size(); ++i )
    {
        if( shapes[i].type != ItemType::PAD )
            continue;

        std::vector<int> near;
        index.Query( shapes[i].layer, shapes[i].box, near );

        for( int j : near )
        {
            const CuShape& other = shapes[(size_t) j];

            if( other.type != ItemType::PAD || other.index <= shapes[i].index )
                continue;

            const Pad &p = b.pads[(size_t) shapes[i].index], &q = b.pads[(size_t) other.index];

            if( p.number == q.number || p.number.empty() || q.number.empty() || told.count( { shapes[i].index, other.index } )
                || ShapeDistance( shapes[i], other ) > 0.0 )
                continue;

            told.insert( { shapes[i].index, other.index } );
            tell( TrF( "Pads {0} and {1} touch each other", { p.number, q.number } ),
                  { { ItemType::PAD, shapes[i].index }, { ItemType::PAD, other.index } } );
        }
    }

    if( Flag( attr, "smd" ) && through && !smd )
        tell( Tr( "The component type is SMD, but the pads are through-hole" ), {} );
    else if( Flag( attr, "through_hole" ) && smd && !through )
        tell( Tr( "The component type is through-hole, but the pads are SMD" ), {} );

    const bool yard = std::any_of( b.shapes.begin(), b.shapes.end(), [&]( const Shape& s )
                                   { return s.layer >= 0 && b.layers[(size_t) s.layer].canonical.find( ".CrtYd" ) != std::string::npos; } );

    if( !yard && !b.pads.empty() && !Flag( attr, "allow_missing_courtyard" ) )
        tell( Tr( "There is no courtyard: an outline on F.Courtyard that says how much room the part needs" ), {} );

    return out;
}


// ---- making and opening ----------------------------------------------------------------------

std::unique_ptr<PartEditor> part::OpenFootprintEditor( const std::string& aText )
{
    return std::make_unique<FootprintEditor>( aText );
}


std::string part::NewFootprintText( const std::string& aName )
{
    const std::string name = SafePartName( aName ).empty() ? std::string( "Footprint" ) : SafePartName( aName );
    Tokens            fp = Tokens::List( "footprint" );
    fp.add( Tokens::Quoted( name ) );
    fp.add( Tokens::List( "version", { std::to_string( FP_VERSION_10 ) } ) );
    fp.add( Tokens::List( "generator", { "\"netloom\"" } ) );
    fp.add( Tokens::List( "generator_version", { "\"10.0\"" } ) );
    fp.add( Tokens::List( "layer", { "\"F.Cu\"" } ) );
    const std::string look = " (effects (font (size 1 1) (thickness 0.15))))";
    fp.add( Tokens::Parse( "(property \"Reference\" \"REF**\" (at 0 -3 0) (layer \"F.SilkS\")" + look ) );
    fp.add( Tokens::Parse( "(property \"Value\" " + QuoteString( name ) + " (at 0 3 0) (layer \"F.Fab\")" + look ) );
    fp.add( Tokens::List( "attr", { "smd" } ) );
    fp.add( Tokens::Parse( "(fp_text user \"${REFERENCE}\" (at 0 0 0) (layer \"F.Fab\")" + look ) );
    fp.add( Tokens::List( "embedded_fonts", { "no" } ) );
    return FormatTokens( fp, 0 ) + "\n";
}

} // namespace kp
