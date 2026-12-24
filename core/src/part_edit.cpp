/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */
#include "part_edit.h"
#include "part_edit_impl.h"

#include "edit.h"
#include "i18n.h"
#include "sexpr.h"
#include "json.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace kp
{

namespace part
{

namespace
{

size_t firstList( const Tokens& aList )
{
    size_t at = 1;

    while( at < aList.kids.size() && !aList.kids[at].list )
        ++at;

    return std::min( at, aList.kids.size() );
}

int rankOf( const Order& aOrder, std::string_view aKey )
{
    for( size_t i = 0; i < aOrder.size(); ++i )
    {
        if( aOrder[i] == aKey )
            return (int) i;
    }

    return -1;
}

bool isPoint( std::string_view h )
{
    return h == "start" || h == "end" || h == "mid" || h == "center" || h == "xy" || h == "at";
}

} // anonymous namespace


void Put( Tokens& aList, Tokens aMember, const Order& aOrder )
{
    if( Tokens* old = aList.find( aMember.head() ) )
    {
        *old = std::move( aMember );
        return;
    }

    const int mine = rankOf( aOrder, aMember.head() );
    size_t    at = mine < 0 ? aList.kids.size() : firstList( aList );

    for( size_t i = firstList( aList ); mine >= 0 && i < aList.kids.size(); ++i )
    {
        const int rank = aList.kids[i].list ? rankOf( aOrder, aList.kids[i].head() ) : -1;

        if( rank >= 0 && rank < mine )
            at = i + 1;
    }

    aList.kids.insert( aList.kids.begin() + (long) at, std::move( aMember ) );
}


bool Flag( const Tokens& aList, std::string_view aKey )
{
    for( size_t i = 1; i < aList.kids.size(); ++i )
    {
        const Tokens& k = aList.kids[i];

        if( !k.list && k.text == aKey )
            return true;

        if( k.list && k.head() == aKey )
            return k.kids.size() < 2 || k.kids[1].text == "yes" || k.kids[1].text == "true";
    }

    return false;
}


void DropFlag( Tokens& aList, std::string_view aKey )
{
    for( size_t i = aList.kids.size(); i-- > 1; )
    {
        const Tokens& k = aList.kids[i];

        if( ( k.list && k.head() == aKey ) || ( !k.list && k.text == aKey ) )
            aList.kids.erase( aList.kids.begin() + (long) i );
    }
}


void SetArg( Tokens& aList, size_t k, const std::string& aAtom )
{
    if( k + 1 < aList.kids.size() && !aList.kids[k + 1].list )
        aList.kids[k + 1] = Tokens::Atom( aAtom );
    else
        aList.kids.insert( aList.kids.begin() + (long) std::min( k + 1, aList.kids.size() ), Tokens::Atom( aAtom ) );
}


std::string NumberText( const Tokens* aList, size_t k )
{
    return aList && k + 1 < aList->kids.size() && !aList->kids[k + 1].list ? FormatNumber( aList->num( k ) )
                                                                          : std::string();
}


bool ParseUserNumber( const std::string& aText, double aLimit, double& aOut, std::string& aError )
{
    std::string s;

    for( char c : aText )
    {
        if( c == ',' )
            s += '.';
        else if( c != ' ' && c != '\t' )
            s += c;
    }

    // "-1.25": no hexadecimal, exponent or "nan"
    const size_t sign = s.find_last_of( "+-" );
    const bool   plain = !s.empty() && s.size() < 24 && s.find_first_not_of( "+-.0123456789" ) == std::string::npos
                       && ( sign == std::string::npos || sign == 0 ) && std::count( s.begin(), s.end(), '.' ) <= 1
                       && s.find_first_of( "0123456789" ) != std::string::npos;

    aOut = plain ? ParseNumber( s[0] == '+' ? s.substr( 1 ) : s ) : 0.0;

    if( !plain || std::fabs( aOut ) > aLimit )
    {
        aError = TrF( "\"{0}\" is not a valid number here", { aText } );
        return false;
    }

    return true;
}


std::string FileNumber( double aValue, double aQuantum )
{
    const double v = std::round( aValue / aQuantum ) * aQuantum;
    return FormatNumber( std::fabs( v ) < aQuantum / 2 ? 0.0 : v );
}


void SetPoint( Tokens& aList, const Pt& aPoint, double aQuantum )
{
    SetArg( aList, 0, FileNumber( aPoint.x, aQuantum ) );
    SetArg( aList, 1, FileNumber( aPoint.y, aQuantum ) );
}


void MapPoints( Tokens& aList, const std::function<Pt( const Pt& )>& aMap, double aQuantum )
{
    for( Tokens& k : aList.kids )
    {
        if( !k.list )
            continue;

        if( isPoint( k.head() ) )
            SetPoint( k, aMap( Pt( k.num( 0 ), k.num( 1 ) ) ), aQuantum );
        else
            MapPoints( k, aMap, aQuantum );
    }
}


double NormalAngle( double aDegrees )
{
    double a = std::fmod( aDegrees, 360.0 );

    if( a < 0.0 )
        a += 360.0;

    return a < 1e-9 || a > 360.0 - 1e-9 ? 0.0 : a;
}


std::string CountOn( const std::string& aNumber, int aStep )
{
    size_t at = aNumber.size();

    while( at > 0 && aNumber[at - 1] >= '0' && aNumber[at - 1] <= '9' )
        --at;

    if( at == aNumber.size() || aNumber.size() - at > 8 )
        return aNumber;

    std::string digits = std::to_string( std::max( 0L, std::strtol( aNumber.c_str() + at, nullptr, 10 ) + aStep ) );

    // "A01" goes on with "A02"
    if( aNumber[at] == '0' && digits.size() < aNumber.size() - at )
        digits.insert( 0, aNumber.size() - at - digits.size(), '0' );

    return aNumber.substr( 0, at ) + digits;
}


std::map<std::string, int> NumberSpans( const std::vector<std::string>& aNumbers )
{
    std::map<std::string, std::pair<long, long>> range;

    for( const std::string& number : aNumbers )
    {
        const size_t at = number.find_last_not_of( "0123456789" ) + 1;

        if( at == number.size() || number.size() - at > 8 )
            continue;

        const long value = std::strtol( number.c_str() + at, nullptr, 10 );
        auto [it, fresh] = range.insert( { number.substr( 0, at ), { value, value } } );

        if( !fresh )
            it->second = { std::min( it->second.first, value ), std::max( it->second.second, value ) };
    }

    std::map<std::string, int> out;

    for( const auto& [prefix, ends] : range )
        out[prefix] = (int) ( ends.second - ends.first ) + 1;

    return out;
}


std::string CountCopy( const std::string& aNumber, const std::map<std::string, int>& aSpans, int aCopy )
{
    auto it = aSpans.find( aNumber.substr( 0, aNumber.find_last_not_of( "0123456789" ) + 1 ) );
    return it == aSpans.end() ? aNumber : CountOn( aNumber, it->second * aCopy );
}


// ---- text effects ----------------------------------------------------------------------------

Effects ReadEffects( const Tokens& aText )
{
    Effects       e;
    const Tokens* effects = aText.find( "effects" );

    if( !effects )
        return e;

    if( const Tokens* font = effects->find( "font" ) )
    {
        if( const Tokens* size = font->find( "size" ) )
        {
            e.height = size->num( 0 );
            e.width = size->kids.size() > 2 ? size->num( 1 ) : e.height;
        }

        e.thickness = NumberText( font->find( "thickness" ), 0 );
        e.bold = Flag( *font, "bold" );
        e.italic = Flag( *font, "italic" );
    }

    if( const Tokens* justify = effects->find( "justify" ) )
    {
        e.h = Flag( *justify, "left" ) ? -1 : Flag( *justify, "right" ) ? 1 : 0;
        e.v = Flag( *justify, "top" ) ? -1 : Flag( *justify, "bottom" ) ? 1 : 0;
        e.mirror = Flag( *justify, "mirror" );
    }

    return e;
}


void WriteEffects( Tokens& aText, const Effects& e, int aVersion, const Order& aOrder )
{
    static const Order FONT = { "face", "size", "line_spacing", "thickness", "bold", "italic", "color" };
    static const Order EFFECTS = { "font", "justify", "hide", "href" };

    Tokens effects = aText.find( "effects" ) ? *aText.find( "effects" ) : Tokens::List( "effects" );
    Tokens font = effects.find( "font" ) ? *effects.find( "font" ) : Tokens::List( "font" );

    Put( font, Tokens::List( "size", { FormatNumber( e.height ), FormatNumber( e.width ) } ), FONT );

    if( e.thickness.empty() )
        font.removeAll( "thickness" );
    else
        Put( font, Tokens::List( "thickness", { e.thickness } ), FONT );

    for( const auto& [key, on] : { std::make_pair( "bold", e.bold ), std::make_pair( "italic", e.italic ) } )
    {
        if( Flag( font, key ) == on )
            continue;

        DropFlag( font, key );

        if( on && aVersion >= KICAD_8 )
            Put( font, Tokens::List( key, { "yes" } ), FONT );
        else if( on )
            font.add( Tokens::Atom( key ) );
    }

    Put( effects, std::move( font ), EFFECTS );

    if( e.h || e.v || e.mirror )
    {
        Tokens justify = Tokens::List( "justify" );

        if( e.h )
            justify.add( Tokens::Atom( e.h < 0 ? "left" : "right" ) );

        if( e.v )
            justify.add( Tokens::Atom( e.v < 0 ? "top" : "bottom" ) );

        if( e.mirror )
            justify.add( Tokens::Atom( "mirror" ) );

        Put( effects, std::move( justify ), EFFECTS );
    }
    else
    {
        effects.removeAll( "justify" );
    }

    Put( aText, std::move( effects ), aOrder );
}


void EffectFields( const Effects& e, bool aThickness, bool aMirror, std::vector<PartField>& aOut )
{
    using Type = PartField::Type;
    const std::string look = Tr( "Text style" );
    aOut.push_back( Make( Type::NUMBER, "text_height", Tr( "Text height" ), look, FormatNumber( e.height ), "mm" ) );
    aOut.push_back( Make( Type::NUMBER, "text_width", Tr( "Text width" ), look, FormatNumber( e.width ), "mm" ) );

    if( aThickness )
        aOut.push_back( Make( Type::NUMBER, "thickness", Tr( "Thickness" ), look, e.thickness, "mm" ) );

    aOut.push_back( Choice( "h_align", Tr( "Horizontal alignment" ), look, std::to_string( e.h ),
                            { { "-1", Tr( "Left" ) }, { "0", Tr( "Centre" ) }, { "1", Tr( "Right" ) } } ) );
    aOut.push_back( Choice( "v_align", Tr( "Vertical alignment" ), look, std::to_string( e.v ),
                            { { "-1", Tr( "Top" ) }, { "0", Tr( "Centre" ) }, { "1", Tr( "Bottom" ) } } ) );
    aOut.push_back( Make( Type::FLAG, "bold", Tr( "Bold" ), look, Bool( e.bold ) ) );
    aOut.push_back( Make( Type::FLAG, "italic", Tr( "Italic" ), look, Bool( e.italic ) ) );

    if( aMirror )
        aOut.push_back( Make( Type::FLAG, "mirror", Tr( "Mirrored" ), look, Bool( e.mirror ) ) );
}


bool SetEffect( Effects& e, const std::string& aKey, const std::string& aValue, bool& aKnown, std::string& aError )
{
    aKnown = true;

    if( aKey == "text_height" || aKey == "text_width" || ( aKey == "thickness" && !aValue.empty() ) )
    {
        double v = 0.0;

        if( !ParseUserNumber( aValue, 100.0, v, aError ) )
            return false;

        if( v < 0.001 )
        {
            aError = TrF( "\"{0}\" is not a valid number here", { aValue } );
            return false;
        }

        if( aKey == "text_height" )
            e.height = v;
        else if( aKey == "text_width" )
            e.width = v;
        else
            e.thickness = FormatNumber( v );
    }
    else if( aKey == "thickness" )
    {
        e.thickness.clear();
    }
    else if( aKey == "h_align" || aKey == "v_align" )
    {
        ( aKey == "h_align" ? e.h : e.v ) = aValue == "-1" ? -1 : aValue == "1" ? 1 : 0;
    }
    else if( aKey == "bold" )
    {
        // KiCad draws bold letters with a wider stroke
        if( e.bold != ( aValue == "1" ) && !e.thickness.empty() )
        {
            const double size = std::min( e.width, e.height );
            e.thickness = FormatNumber( std::round( size / ( e.bold ? 8.0 : 5.0 ) * 1000.0 ) / 1000.0 );
        }

        e.bold = aValue == "1";
    }
    else if( aKey == "italic" )
    {
        e.italic = aValue == "1";
    }
    else if( aKey == "mirror" )
    {
        e.mirror = aValue == "1";
    }
    else
    {
        aKnown = false;
    }

    return true;
}


void FlipH( Tokens& aText, int aVersion, const Order& aOrder )
{
    Effects e = ReadEffects( aText );

    if( e.h )
    {
        e.h = -e.h;
        WriteEffects( aText, e, aVersion, aOrder );
    }
}


void FlipV( Tokens& aText, int aVersion, const Order& aOrder )
{
    Effects e = ReadEffects( aText );

    if( e.v )
    {
        e.v = -e.v;
        WriteEffects( aText, e, aVersion, aOrder );
    }
}


// ---- strokes and points ----------------------------------------------------------------------

void StrokeFields( const Tokens& aItem, std::vector<PartField>& aOut )
{
    const Tokens* stroke = aItem.find( "stroke" );
    const Tokens* width = stroke ? stroke->find( "width" ) : aItem.find( "width" );
    aOut.push_back( Make( PartField::Type::NUMBER, "line_width", Tr( "Line width" ), "", NumberText( width, 0 ), "mm" ) );

    if( stroke )
    {
        const Tokens*     type = stroke->find( "type" );
        const std::string style = type ? type->str( 0 ) : "default";
        aOut.push_back( Choice( "line_style", Tr( "Line style" ), "", style,
                                { { "default", Tr( "Default" ) },
                                  { "solid", Tr( "Solid line" ) },
                                  { "dash", Tr( "Dashed" ) },
                                  { "dot", Tr( "Dotted" ) },
                                  { "dash_dot", Tr( "Dash-dot" ) },
                                  { "dash_dot_dot", Tr( "Dash-dot-dot" ) } } ) );
    }
}


bool SetStroke( Tokens& aItem, const std::string& aKey, const std::string& aValue, const Order& aOrder, bool& aKnown,
                std::string& aError )
{
    static const Order STROKE = { "width", "type", "color" };
    aKnown = aKey == "line_width" || aKey == "line_style";

    if( aKey == "line_width" )
    {
        double w = 0.0;

        if( !ParseUserNumber( aValue, 100.0, w, aError ) )
            return false;

        // less than nothing: a filled shape of a symbol without an outline
        if( w < 0.0 && aItem.head().substr( 0, 3 ) == "fp_" )
        {
            aError = Tr( "Invalid width" );
            return false;
        }

        Tokens width = Tokens::List( "width", { FormatNumber( w ) } );

        if( Tokens* stroke = aItem.find( "stroke" ) )
            Put( *stroke, std::move( width ), STROKE );
        else
            Put( aItem, std::move( width ), aOrder );
    }
    else if( aKey == "line_style" )
    {
        if( Tokens* stroke = aItem.find( "stroke" ) )
            Put( *stroke, Tokens::List( "type", { aValue } ), STROKE );
    }

    return true;
}


void PointFields( const Tokens& aItem, bool aYUp, std::vector<PartField>& aOut )
{
    using Type = PartField::Type;
    const std::string place = Tr( "Position" );
    auto              add = [&]( const std::string& aList, const std::string& aX, const std::string& aY )
    {
        const Tokens* p = aItem.find( aList );

        if( !p )
            return;

        const double y = aYUp && p->num( 1 ) != 0.0 ? -p->num( 1 ) : p->num( 1 );
        aOut.push_back( Make( Type::NUMBER, aList + ".x", aX, place, FormatNumber( p->num( 0 ) ), "mm" ) );
        aOut.push_back( Make( Type::NUMBER, aList + ".y", aY, place, FormatNumber( y ), "mm" ) );
    };

    add( "center", Tr( "Centre X" ), Tr( "Centre Y" ) );
    add( "start", Tr( "Start X" ), Tr( "Start Y" ) );
    add( "mid", Tr( "Middle X" ), Tr( "Middle Y" ) );

    if( const Tokens* centre = aItem.find( "center" ) )
    {
        const Tokens* end = aItem.find( "end" );
        const Tokens* radius = aItem.find( "radius" );
        const double  r = radius ? radius->num( 0 )
                          : end  ? std::hypot( end->num( 0 ) - centre->num( 0 ), end->num( 1 ) - centre->num( 1 ) )
                                 : 0.0;
        aOut.push_back( Make( Type::NUMBER, "radius", Tr( "Radius" ), place, FormatNumber( r ), "mm" ) );
        return;
    }

    add( "end", Tr( "End X" ), Tr( "End Y" ) );
}


bool SetPointField( Tokens& aItem, const std::string& aKey, double aValue, bool aYUp, double aQuantum )
{
    if( aKey == "radius" )
    {
        Tokens* centre = aItem.find( "center" );

        if( !centre || aValue < aQuantum )
            return false;

        if( Tokens* radius = aItem.find( "radius" ) )
            SetArg( *radius, 0, FileNumber( aValue, aQuantum ) );
        else if( Tokens* end = aItem.find( "end" ) )
        {
            // the point on the circle stays in its direction
            const Pt     c( centre->num( 0 ), centre->num( 1 ) ), d( end->num( 0 ) - c.x, end->num( 1 ) - c.y );
            const double r = std::hypot( d.x, d.y );
            SetPoint( *end, r > aQuantum ? Pt( c.x + d.x * aValue / r, c.y + d.y * aValue / r ) : Pt( c.x + aValue, c.y ), aQuantum );
        }

        return true;
    }

    const size_t dot = aKey.find( '.' );
    Tokens*      point = dot == std::string::npos ? nullptr : aItem.find( aKey.substr( 0, dot ) );

    if( !point || !isPoint( point->head() ) )
        return false;

    const bool y = aKey.substr( dot ) == ".y";
    const Pt   was( point->num( 0 ), point->num( 1 ) );
    const Pt   now = y ? Pt( was.x, aYUp ? -aValue : aValue ) : Pt( aValue, was.y );

    // a circle keeps its size when its centre moves
    if( point->head() == "center" )
    {
        if( Tokens* end = aItem.find( "end" ) )
            SetPoint( *end, Pt( end->num( 0 ) + now.x - was.x, end->num( 1 ) + now.y - was.y ), aQuantum );
    }

    SetPoint( *point, now, aQuantum );
    return true;
}


PartField Make( PartField::Type aType, const std::string& aKey, const std::string& aLabel, const std::string& aGroup,
                const std::string& aValue, const std::string& aUnit )
{
    PartField f;
    f.type = aType;
    f.key = aKey;
    f.label = aLabel;
    f.group = aGroup;
    f.value = aValue;
    f.unit = aUnit;
    return f;
}


PartField Choice( const std::string& aKey, const std::string& aLabel, const std::string& aGroup,
                  const std::string& aValue, std::vector<std::pair<std::string, std::string>> aChoices )
{
    PartField f = Make( PartField::Type::CHOICE, aKey, aLabel, aGroup, aValue );
    f.choices = std::move( aChoices );

    // what the file says stays on offer
    if( std::none_of( f.choices.begin(), f.choices.end(), [&]( const auto& c ) { return c.first == aValue; } ) )
        f.choices.push_back( { aValue, aValue.empty() ? std::string( "-" ) : aValue } );

    return f;
}

} // namespace part


using namespace part;


// ---- the parsed items of an edit -------------------------------------------------------------

Tokens& PartEditor::Tree::Root( int aDoc )
{
    auto it = m_trees.find( aDoc );

    if( it == m_trees.end() )
    {
        it = m_trees.emplace( aDoc, Tokens::Parse( doc.Item( (size_t) aDoc ).body ) ).first;
        m_was[aDoc] = CompactTokens( it->second );
    }

    return it->second;
}


Tokens* PartEditor::Tree::At( const Handle& h )
{
    if( h.doc < 0 || h.doc >= (int) doc.ItemCount() )
        return nullptr;

    Tokens* t = &Root( h.doc );

    for( int k : { h.top, h.sub } )
    {
        if( k < 0 )
            break;

        if( k >= (int) t->kids.size() )
            return nullptr;

        t = &t->kids[(size_t) k];
    }

    return t->list ? t : nullptr;
}


/// Between the words only: a line end inside quotes belongs to the text.
static std::string withWindowsLineEnds( const std::string& aText )
{
    std::string out;
    bool        quoted = false;
    out.reserve( aText.size() + aText.size() / 16 );

    for( size_t i = 0; i < aText.size(); ++i )
    {
        const char c = aText[i];

        if( quoted && c == '\\' && i + 1 < aText.size() )
        {
            out += c;
            out += aText[++i];
            continue;
        }

        if( c == '"' )
            quoted = !quoted;
        else if( c == '\n' && !quoted )
            out += '\r';

        out += c;
    }

    return out;
}


void PartEditor::Tree::Write()
{
    for( auto& [index, tree] : m_trees )
    {
        std::string now = CompactTokens( tree );

        if( now == m_was[index] )
            continue;

        std::string text = FormatTokens( tree, 1 );

        // files with Windows line ends keep them
        if( doc.Item( (size_t) index ).body.find( "\r\n" ) != std::string::npos )
            text = withWindowsLineEnds( text );

        doc.Replace( index, text );
        m_was[index] = std::move( now );
    }
}


// ---- the editor ------------------------------------------------------------------------------

std::unique_ptr<PartEditor> PartEditor::Open( PartKind aKind, const std::string& aText, const std::string& aName )
{
    return aKind == PartKind::FOOTPRINT ? OpenFootprintEditor( aText ) : OpenSymbolEditor( aText, aName );
}


std::string PartEditor::NewText( PartKind aKind, const std::string& aName )
{
    return aKind == PartKind::FOOTPRINT ? NewFootprintText( aName ) : NewSymbolText( aName );
}


void PartEditor::commit()
{
    m_doc.Commit();
    m_names[m_doc.StateId()] = m_name;
    SetView( m_unit, m_style );
}


void PartEditor::cancel()
{
    m_doc.Cancel();
    m_name = m_names[m_doc.StateId()];
}


bool PartEditor::Undo()
{
    if( !m_doc.Undo() )
        return false;

    m_name = m_names[m_doc.StateId()];
    SetView( m_unit, m_style );
    return true;
}


bool PartEditor::Redo()
{
    if( !m_doc.Redo() )
        return false;

    m_name = m_names[m_doc.StateId()];
    SetView( m_unit, m_style );
    return true;
}


void PartEditor::SetView( int aUnit, int aBodyStyle )
{
    m_unit = std::max( 1, std::min( aUnit, UnitCount() ) );
    m_style = std::max( 1, std::min( aBodyStyle, BodyStyleCount() ) );
}


bool PartEditor::handles( const Items& aItems, std::vector<Handle>& aOut, std::string& aError )
{
    for( const auto& [type, index] : aItems )
    {
        const Handle h = find( type, index );

        if( h.doc >= 0 && std::find( aOut.begin(), aOut.end(), h ) == aOut.end() )
            aOut.push_back( h );
    }

    if( aOut.empty() )
        aError = Tr( "Nothing that can be edited is selected" );

    return !aOut.empty();
}


std::vector<PartField> PartEditor::Fields( const Items& aItems )
{
    std::vector<PartField> out;

    if( aItems.empty() )
    {
        partFields( out );
        return out;
    }

    std::vector<Handle> items;
    std::string         ignored;
    Tree                tree( m_doc );

    if( !handles( aItems, items, ignored ) )
        return out;

    itemFields( tree, items[0], out );

    for( size_t i = 1; i < items.size() && !out.empty(); ++i )
    {
        std::vector<PartField> other;
        itemFields( tree, items[i], other );

        for( size_t k = out.size(); k-- > 0; )
        {
            auto same = std::find_if( other.begin(), other.end(),
                                      [&]( const PartField& f ) { return f.key == out[k].key; } );

            if( same == other.end() || out[k].type == PartField::Type::ACTION )
                out.erase( out.begin() + (long) k );
            else if( same->value != out[k].value )
                out[k].mixed = true;
        }
    }

    return out;
}


bool PartEditor::Set( const Items& aItems, const std::string& aKey, const std::string& aValue, bool& aRenumbered,
                      std::string& aError )
{
    aRenumbered = false;
    std::vector<Handle> items;

    if( !aItems.empty() && !handles( aItems, items, aError ) )
        return false;

    Tree tree( m_doc );
    m_doc.Begin( Tr( "Edit properties" ) );
    bool ok = true;

    // a form hands back what it showed, rounded numbers too: that is no change
    auto asShown = [&]( const std::vector<PartField>& aFields )
    {
        return std::any_of( aFields.begin(), aFields.end(), [&]( const PartField& f )
                            { return f.key == aKey && f.value == aValue && f.type != PartField::Type::ACTION; } );
    };

    if( aItems.empty() )
    {
        std::vector<PartField> fields;
        partFields( fields );
        aRenumbered = true; // units and texts may come and go
        ok = asShown( fields ) || setPart( tree, aKey, aValue, aError );
    }

    // later items first: moving one to another unit does not disturb the others
    std::sort( items.begin(), items.end() );
    bool known = items.empty();

    for( size_t i = items.size(); ok && i-- > 0; )
    {
        std::vector<PartField> fields;
        itemFields( tree, items[i], fields );

        // (what an item has nothing of stays out of it: the number of a hole without copper)
        if( std::none_of( fields.begin(), fields.end(), [&]( const PartField& f ) { return f.key == aKey; } ) )
            continue;

        known = true;
        ok = asShown( fields ) || setItem( tree, items[i], aKey, aValue, aRenumbered, aError );
    }

    if( ok && !known )
    {
        aError = Tr( "Unknown property" );
        ok = false;
    }

    if( !ok )
    {
        cancel();
        return false;
    }

    tree.Write();
    commit();
    return true;
}


bool PartEditor::transform( const Items& aItems, const std::string& aLabel, const Pt& aCentre, const Pt& aShift,
                            int aTurn, int aMirror, std::string& aError )
{
    std::vector<Handle> items;

    if( !handles( aItems, items, aError ) )
        return false;

    const bool   symbol = m_kind == PartKind::SYMBOL;
    const double quantum = symbol ? 1e-4 : 1e-6;
    Tree         tree( m_doc );

    auto map = [&]( const Pt& p )
    {
        Pt q( p.x, symbol ? -p.y : p.y );

        if( aMirror == 1 )
            q.x = 2 * aCentre.x - q.x;
        else if( aMirror == 2 )
            q.y = 2 * aCentre.y - q.y;

        if( aTurn )
            q = RotatePt( q, aCentre, aTurn );

        return Pt( q.x + aShift.x, symbol ? -( q.y + aShift.y ) : q.y + aShift.y );
    };

    for( const Handle& h : items )
    {
        Tokens* item = tree.At( h );

        if( !item )
            continue;

        const std::string key( item->head() );
        const bool        pad = key == "pad", pin = key == "pin";
        const bool        text = key == "fp_text" || key == "property" || key == "text";
        Tokens*           at = item->find( "at" );

        if( symbol && key == "text_box" )
        {
            // kept as the upper left corner and a size that goes down
            Tokens* size = item->find( "size" );

            if( !at || !size )
                continue;

            const Pt a = map( Pt( at->num( 0 ), at->num( 1 ) ) );
            const Pt b = map( Pt( at->num( 0 ) + size->num( 0 ), at->num( 1 ) + size->num( 1 ) ) );
            SetPoint( *at, Pt( std::min( a.x, b.x ), std::max( a.y, b.y ) ), quantum );
            SetPoint( *size, Pt( std::fabs( a.x - b.x ), -std::fabs( a.y - b.y ) ), quantum );

            if( aTurn % 180 )
                SetArg( *at, 2, NormalAngle( at->num( 2 ) ) == 0.0 ? "90" : "0" );

            continue;
        }

        if( !pad && !pin && !text )
        {
            MapPoints( *item, map, quantum );
            Tokens *start = item->find( "start" ), *end = item->find( "end" );

            // arcs keep their direction, as KiCad writes them
            if( start && end && aMirror && ( key == "arc" || key == "fp_arc" ) )
                std::swap( start->kids, end->kids ), std::swap( start->kids[0], end->kids[0] );

            // the first corner of a text box is its upper left one
            if( start && end && key == "fp_text_box" && ( aTurn || aMirror ) )
            {
                const Pt a( start->num( 0 ), start->num( 1 ) ), b( end->num( 0 ), end->num( 1 ) );
                SetPoint( *start, Pt( std::min( a.x, b.x ), std::min( a.y, b.y ) ), quantum );
                SetPoint( *end, Pt( std::max( a.x, b.x ), std::max( a.y, b.y ) ), quantum );
            }

            if( key == "fp_text_box" && aTurn )
            {
                const Tokens* was = item->find( "angle" );
                Put( *item, Tokens::List( "angle", { FormatNumber( NormalAngle( ( was ? was->num( 0 ) : 0.0 ) + aTurn ) ) } ),
                     { "start", "end", "pts", "margins", "angle", "layer", "uuid", "tstamp", "effects" } );
            }

            continue;
        }

        if( !at )
            continue;

        SetPoint( *at, map( Pt( at->num( 0 ), at->num( 1 ) ) ), quantum );

        if( Tokens* cache = item->find( "render_cache" ) )
            MapPoints( *cache, map, quantum );

        double angle = at->num( 2 );

        if( pin )
        {
            angle = NormalAngle( angle );

            if( ( aMirror == 1 && ( angle == 0.0 || angle == 180.0 ) )
                || ( aMirror == 2 && ( angle == 90.0 || angle == 270.0 ) ) )
                angle += 180.0;

            SetArg( *at, 2, FormatNumber( NormalAngle( angle + aTurn ) ) );
        }
        else if( pad )
        {
            if( aMirror )
            {
                angle = -angle;

                // the hole's place in the pad, chamfered corners and a custom outline change sides too
                const double sx = aMirror == 1 ? -1.0 : 1.0, sy = -sx;
                auto         flip = [&]( const Pt& p ) { return Pt( p.x * sx, p.y * sy ); };

                if( Tokens* drill = item->find( "drill" ) )
                {
                    if( Tokens* offset = drill->find( "offset" ) )
                        SetPoint( *offset, flip( Pt( offset->num( 0 ), offset->num( 1 ) ) ), quantum );
                }

                if( Tokens* outline = item->find( "primitives" ) )
                    MapPoints( *outline, flip, quantum );

                if( Tokens* chamfer = item->find( "chamfer" ) )
                {
                    std::vector<std::string> corners;

                    for( const char* v : { "top", "bottom" } )
                    {
                        for( const char* s : { "left", "right" } )
                        {
                            std::string fv = v, fs = s;

                            if( aMirror == 1 )
                                fs = fs == "left" ? "right" : "left";
                            else
                                fv = fv == "top" ? "bottom" : "top";

                            if( Flag( *chamfer, fv + "_" + fs ) )
                                corners.push_back( std::string( v ) + "_" + s );
                        }
                    }

                    *chamfer = Tokens::List( "chamfer", corners );
                }
            }

            angle = NormalAngle( angle + aTurn );

            if( angle != 0.0 )
                SetArg( *at, 2, FormatNumber( angle ) );
            else if( at->kids.size() > 3 )
                at->kids.erase( at->kids.begin() + 3 );
        }
        else
        {
            // symbol texts are written in tenths of a degree, and read left to right or upwards only
            static const Order none;
            const double       unit = symbol && key == "text" ? 10.0 : 1.0;
            const bool         upright = std::fabs( std::remainder( angle / unit, 180.0 ) ) > 45.0;
            const int          ver = version();

            if( ( aMirror == 1 && !upright ) || ( aMirror == 2 && upright ) )
                FlipH( *item, ver, none );
            else if( aMirror )
                FlipV( *item, ver, none );

            // (writing the effects may have moved the members)
            at = item->find( "at" );
            angle = NormalAngle( angle / unit + aTurn );

            if( symbol && angle >= 180.0 )
            {
                angle -= 180.0;
                FlipH( *item, ver, none );
                FlipV( *item, ver, none );
                at = item->find( "at" );
            }

            if( aTurn )
                SetArg( *at, 2, FormatNumber( angle * unit ) );
        }
    }

    m_doc.Begin( aLabel );
    tree.Write();
    commit();
    return true;
}


bool PartEditor::Move( const Items& aItems, double aDx, double aDy, std::string& aError )
{
    if( !std::isfinite( aDx ) || !std::isfinite( aDy ) || std::fabs( aDx ) > 2000.0 || std::fabs( aDy ) > 2000.0 )
    {
        aError = Tr( "Invalid position" );
        return false;
    }

    return transform( aItems, Tr( "Move" ), Pt(), Pt( aDx, aDy ), 0, 0, aError );
}


bool PartEditor::Rotate( const Items& aItems, const Pt& aCentre, int aDegrees, std::string& aError )
{
    return transform( aItems, Tr( "Rotate" ), aCentre, Pt(), ( aDegrees / 90 * 90 % 360 + 360 ) % 360, 0, aError );
}


bool PartEditor::Mirror( const Items& aItems, const Pt& aCentre, bool aLeftRight, std::string& aError )
{
    return transform( aItems, Tr( "Mirror" ), aCentre, Pt(), 0, aLeftRight ? 1 : 2, aError );
}


bool PartEditor::Delete( const Items& aItems, std::string& aError )
{
    std::vector<Handle> items;

    if( !handles( aItems, items, aError ) )
        return false;

    Tree tree( m_doc );
    items.erase( std::remove_if( items.begin(), items.end(), [&]( const Handle& h ) { return !removable( tree, h ); } ),
                 items.end() );

    if( items.empty() )
    {
        aError = Tr( "The reference and the value of a part cannot be deleted; they can be hidden" );
        return false;
    }

    std::sort( items.begin(), items.end() );
    m_doc.Begin( Tr( "Delete" ) );

    for( size_t i = items.size(); i-- > 0; )
    {
        const Handle& h = items[i];

        if( h.top < 0 )
        {
            m_doc.Remove( h.doc );
            continue;
        }

        Tokens& root = tree.Root( h.doc );
        Tokens& list = h.sub < 0 ? root : root.kids[(size_t) h.top];
        list.kids.erase( list.kids.begin() + ( h.sub < 0 ? h.top : h.sub ) );
    }

    if( m_kind == PartKind::SYMBOL )
        tree.Write();

    commit();
    return true;
}


bool PartEditor::Duplicate( const Items& aItems, int aColumns, int aRows, double aDx, double aDy, Items& aCopies,
                            std::string& aError )
{
    std::vector<Handle> items, made;

    if( !handles( aItems, items, aError ) )
        return false;

    const int columns = std::max( 1, std::min( aColumns, 4000 ) ), rows = std::max( 1, std::min( aRows, 4000 ) );

    if( !std::isfinite( aDx ) || !std::isfinite( aDy ) || std::fabs( aDx ) > 200.0 || std::fabs( aDy ) > 200.0
        || (double) columns * rows * (double) items.size() > 4000.0 || columns * rows < 2 )
    {
        aError = Tr( "That is not a valid number of copies" );
        return false;
    }

    std::sort( items.begin(), items.end() );
    Tree tree( m_doc );
    m_doc.Begin( Tr( "Duplicate" ) );

    for( int copy = 1; copy < columns * rows; ++copy )
    {
        if( !copyItems( tree, items, Pt( copy % columns * aDx, copy / columns * aDy ), copy, made, aError ) )
        {
            cancel();
            return false;
        }
    }

    tree.Write();
    commit();

    for( const Handle& h : made )
    {
        ItemType type = ItemType::NONE;
        int      index = -1;

        if( itemOf( h, type, index ) )
            aCopies.push_back( { type, index } );
    }

    return true;
}


bool PartEditor::Add( const std::string& aWhat, const std::vector<Pt>& aPoints, const std::string& aText, Items& aAdded,
                      std::string& aError )
{
    const bool   one = aWhat == "pad" || aWhat == "pin" || aWhat == "text";
    const size_t need = one ? 1 : aWhat == "arc" || aWhat == "poly" ? 3 : 2;
    bool         good = aWhat == "poly" ? aPoints.size() >= need && aPoints.size() <= 2000 : aPoints.size() == need;

    for( const Pt& p : aPoints )
        good = good && std::isfinite( p.x ) && std::isfinite( p.y ) && std::fabs( p.x ) < 2000.0 && std::fabs( p.y ) < 2000.0;

    // two equal corners make nothing that could be seen
    if( good && !one )
    {
        BBox box;

        for( const Pt& p : aPoints )
            box.add( p );

        const bool wide = box.maxX - box.minX > 0.005, high = box.maxY - box.minY > 0.005;
        good = aWhat == "rect" ? wide && high : wide || high;
    }

    if( good && aWhat == "arc" )
    {
        const Pt d = aPoints[1] - aPoints[0], e = aPoints[2] - aPoints[1];
        good = std::fabs( d.x * e.y - d.y * e.x ) > 1e-6;
    }

    if( !good )
    {
        aError = Tr( "The shape is too small" );
        return false;
    }

    std::vector<Handle> made;
    Tree                tree( m_doc );
    m_doc.Begin( aWhat == "pad"    ? Tr( "Add pad" )
                 : aWhat == "pin"  ? Tr( "Add pin" )
                 : aWhat == "text" ? Tr( "Add text" )
                                   : Tr( "Add shape" ) );

    if( !addItem( tree, aWhat, aPoints, aText, made, aError ) )
    {
        cancel();
        return false;
    }

    tree.Write();
    commit();

    for( const Handle& h : made )
    {
        ItemType type = ItemType::NONE;
        int      index = -1;

        if( itemOf( h, type, index ) )
            aAdded.push_back( { type, index } );
    }

    return true;
}


Pt PartEditor::anchor( Tree& aTree, const Handle& aHandle )
{
    const Tokens* item = aTree.At( aHandle );
    const Tokens* point = nullptr;

    if( item )
    {
        for( const char* key : { "at", "center", "start" } )
        {
            if( !point )
                point = item->find( key );
        }

        if( const Tokens* pts = point ? nullptr : item->find( "pts" ) )
            point = pts->find( "xy" );
    }

    return point ? Pt( point->num( 0 ), m_kind == PartKind::SYMBOL ? -point->num( 1 ) : point->num( 1 ) ) : Pt();
}


Pt PartEditor::SnapDelta( const Items& aItems, const Pt& aDelta, double aGrid )
{
    std::vector<Handle> items;
    std::string         ignored;

    if( aGrid <= 0.0 || !handles( aItems, items, ignored ) )
        return aDelta;

    Tree     tree( m_doc );
    const Pt from = anchor( tree, items[0] );
    return Pt( std::round( ( from.x + aDelta.x ) / aGrid ) * aGrid - from.x,
               std::round( ( from.y + aDelta.y ) / aGrid ) * aGrid - from.y );
}


Pt PartEditor::Centre( const Items& aItems, double aGrid )
{
    std::vector<Handle> items;
    std::string         ignored;

    if( !handles( aItems, items, ignored ) )
        return Pt();

    Tree tree( m_doc );

    // one pad, pin or text turns about its own anchor
    if( items.size() == 1 && tree.At( items[0] ) && tree.At( items[0] )->find( "at" ) )
        return anchor( tree, items[0] );

    BBox box;

    for( const Handle& h : items )
    {
        const Tokens* item = tree.At( h );

        if( !item )
            continue;

        if( item->find( "at" ) )
        {
            box.add( anchor( tree, h ) );
            continue;
        }

        Tokens copy = *item;
        MapPoints( copy,
                   [&]( const Pt& p )
                   {
                       box.add( Pt( p.x, m_kind == PartKind::SYMBOL ? -p.y : p.y ) );
                       return p;
                   },
                   1e-6 );
    }

    if( !box.valid() )
        return Pt();

    const Pt c( ( box.minX + box.maxX ) / 2, ( box.minY + box.maxY ) / 2 );
    return aGrid > 0.0 ? Pt( std::round( c.x / aGrid ) * aGrid, std::round( c.y / aGrid ) * aGrid ) : c;
}


// ---- grid ------------------------------------------------------------------------------------

void AddPartGrid( Mesh& aMesh, double aGrid )
{
    BBox box;

    for( const ItemRange& r : aMesh.ranges )
    {
        for( uint32_t i = r.start; i < r.start + r.count && i < aMesh.indices.size(); ++i )
        {
            const size_t v = 2 * (size_t) aMesh.indices[i];
            box.add( Pt( aMesh.vertices[v], aMesh.vertices[v + 1] ) );
        }
    }

    const double least = aGrid > 0.0 ? std::max( 2.0, aGrid * 4 ) : 2.0;
    box.add( Pt( 0, 0 ), least );
    const double margin = std::max( 1.0, 0.12 * std::max( box.maxX - box.minX, box.maxY - box.minY ) );
    const BBox   shown { box.minX - margin, box.minY - margin, box.maxX + margin, box.maxY + margin };
    aMesh.bounds = shown;

    // the grid goes on beyond what is shown at first
    const double more = std::max( shown.maxX - shown.minX, shown.maxY - shown.minY );
    const BBox   wide { shown.minX - more, shown.minY - more, shown.maxX + more, shown.maxY + more };

    Slot slot;
    slot.name = "PartGrid";
    slot.display = Tr( "Grid" );
    slot.kind = 10;
    slot.sortFront = slot.sortBack = -1000;
    slot.color = { 0.5f, 0.55f, 0.62f, 1.0f };

    std::vector<DrawGroup> groups;

    auto open = [&]( float aAlpha, double aMinZoom )
    {
        DrawGroup g;
        g.slot = (int) aMesh.slots.size();
        g.kind = ItemKind::GRAPHIC;
        g.color = { slot.color[0], slot.color[1], slot.color[2], aAlpha };
        g.indexStart = (uint32_t) aMesh.indices.size();
        g.minZoom = (float) aMinZoom;
        groups.push_back( g );
    };

    auto close = [&]()
    {
        groups.back().indexCount = (uint32_t) aMesh.indices.size() - groups.back().indexStart;
        slot.indexCount += groups.back().indexCount;
    };

    auto quad = [&]( double x0, double y0, double x1, double y1 )
    {
        const uint32_t at = (uint32_t) ( aMesh.vertices.size() / 2 );

        for( double v : { x0, y0, x1, y0, x1, y1, x0, y1 } )
            aMesh.vertices.push_back( (float) v );

        for( uint32_t k : { 0u, 1u, 2u, 0u, 2u, 3u } )
            aMesh.indices.push_back( at + k );
    };

    // dots on every grid point while they are far enough apart, and on every tenth
    for( int every : { 10, 1 } )
    {
        const double step = aGrid * every;

        if( step <= 0.0 || ( wide.maxX - wide.minX ) / step * ( ( wide.maxY - wide.minY ) / step ) > 60000.0 )
            continue;

        open( every == 1 ? 0.55f : 0.8f, 9.0 / step );
        const double d = aGrid * ( every == 1 ? 0.045 : 0.09 );
        const int    x0 = (int) std::ceil( wide.minX / step ), x1 = (int) std::floor( wide.maxX / step );
        const int    y0 = (int) std::ceil( wide.minY / step ), y1 = (int) std::floor( wide.maxY / step );

        for( int x = x0; x <= x1; ++x )
        {
            for( int y = y0; y <= y1; ++y )
                quad( x * step - d, y * step - d, x * step + d, y * step + d );
        }

        close();
    }

    // the axes cross at the part's origin
    open( 0.6f, 0.0 );
    const double w = 0.0012 * more;
    quad( wide.minX, -w, wide.maxX, w );
    quad( -w, wide.minY, w, wide.maxY );
    close();

    aMesh.slots.push_back( slot );
    aMesh.groups.insert( aMesh.groups.begin(), groups.begin(), groups.end() );
}


// ---- JSON ------------------------------------------------------------------------------------

namespace
{

std::string quoted( const std::string& aText )
{
    return JsonQuoted( aText );
}

std::string itemJson( ItemType aType, int aIndex )
{
    return "\"type\":" + std::to_string( (int) aType ) + ",\"index\":" + std::to_string( aIndex );
}

} // anonymous namespace


std::string PartFieldsJson( const std::vector<PartField>& aFields )
{
    static const char* TYPES[] = { "text", "long_text", "number", "choice", "flag", "action" };
    std::string        out = "[";

    for( const PartField& f : aFields )
    {
        out += out.size() > 1 ? ",{" : "{";
        out += "\"key\":" + quoted( f.key ) + ",\"label\":" + quoted( f.label ) + ",\"group\":" + quoted( f.group );
        out += std::string( ",\"type\":\"" ) + TYPES[(int) f.type] + "\",\"value\":" + quoted( f.value );
        out += ",\"unit\":" + quoted( f.unit ) + ",\"mixed\":" + ( f.mixed ? "true" : "false" ) + ",\"choices\":[";

        for( size_t i = 0; i < f.choices.size(); ++i )
        {
            out += i ? ",{" : "{";
            out += "\"value\":" + quoted( f.choices[i].first ) + ",\"label\":" + quoted( f.choices[i].second ) + "}";
        }

        out += "]}";
    }

    return out + "]";
}


std::string PartEntriesJson( const std::vector<PartEntry>& aEntries )
{
    std::string out = "[";

    for( const PartEntry& e : aEntries )
    {
        out += out.size() > 1 ? ",{" : "{";
        out += itemJson( e.type, e.index ) + ",\"title\":" + quoted( e.title ) + ",\"detail\":" + quoted( e.detail ) + "}";
    }

    return out + "]";
}


std::string PartProblemsJson( const std::vector<PartProblem>& aProblems )
{
    std::string out = "[";

    for( const PartProblem& p : aProblems )
    {
        out += out.size() > 1 ? ",{" : "{";
        out += "\"text\":" + quoted( p.text ) + ",\"items\":[";

        for( size_t i = 0; i < p.items.size(); ++i )
            out += ( i ? ",{" : "{" ) + itemJson( p.items[i].first, p.items[i].second ) + "}";

        out += "]}";
    }

    return out + "]";
}

} // namespace kp
