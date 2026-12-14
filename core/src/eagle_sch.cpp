/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Eagle schematic (.sch) to KiCad 10 schematic files, with the connection rules of KiCad's own
 * importer: every Eagle sheet becomes a sub-sheet, a named net keeps its name across segments
 * and sheets through global labels, labels move onto the wires of their segment, supply
 * symbols become power symbols, and unconnected power pins of a part (also of gates that are
 * not placed) join the net named like the pin. The result is read by the KiCad schematic
 * parser, so nets and highlighting work as for any KiCad schematic.
 */
#include "eagle.h"

#include "edit.h"
#include "eagle_util.h"
#include "i18n.h"
#include "sexpr.h"
#include "xml.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <set>

namespace kp
{

using namespace eagle;

namespace
{

std::string mm( double aNm )
{
    return FormatNumber( std::round( aNm ) / NM_PER_MM );
}

std::string xy( const P2& p )
{
    return mm( p.x ) + " " + mm( p.y );
}

/// Library coordinates: Eagle millimetres, Y up (as KiCad symbol files store them).
P2 libXY( const XmlNode& n, const char* aX, const char* aY )
{
    return P2 { std::round( AttrNm( n, aX ) ), std::round( AttrNm( n, aY ) ) };
}

std::string effects( double aSize, int aH, int aV, bool aHide )
{
    std::string s = "(effects (font (size " + mm( aSize ) + " " + mm( aSize ) + "))";

    if( aH || aV )
    {
        s += " (justify";

        if( aH < 0 )
            s += " left";
        else if( aH > 0 )
            s += " right";

        if( aV < 0 )
            s += " top";
        else if( aV > 0 )
            s += " bottom";

        s += ")";
    }

    if( aHide )
        s += " (hide yes)";

    return s + ")";
}

/// KiCad's eagleToKicadAlignment: schematic texts are horizontal or vertical only.
void schTextAlign( int aAlign, int aRelDeg, bool aMirror, int aAbsDeg, int& aH, int& aV, int& aAngle )
{
    int align = aAlign;
    aAngle = 0;

    if( aRelDeg == 90 )
    {
        aAngle = 90;
    }
    else if( aRelDeg == 180 )
    {
        align = -align;
    }
    else if( aRelDeg == 270 )
    {
        aAngle = 90;
        align = -align;
    }

    if( aMirror )
    {
        if( aAbsDeg == 90 || aAbsDeg == 270 )
        {
            if( align == ALIGN_BOTTOM_RIGHT )
                align = ALIGN_TOP_RIGHT;
            else if( align == ALIGN_BOTTOM_LEFT )
                align = ALIGN_TOP_LEFT;
            else if( align == ALIGN_TOP_LEFT )
                align = ALIGN_BOTTOM_LEFT;
            else if( align == ALIGN_TOP_RIGHT )
                align = ALIGN_BOTTOM_RIGHT;
        }
        else
        {
            if( align == ALIGN_BOTTOM_RIGHT )
                align = ALIGN_BOTTOM_LEFT;
            else if( align == ALIGN_BOTTOM_LEFT )
                align = ALIGN_BOTTOM_RIGHT;
            else if( align == ALIGN_TOP_LEFT )
                align = ALIGN_TOP_RIGHT;
            else if( align == ALIGN_TOP_RIGHT )
                align = ALIGN_TOP_LEFT;
            else if( align == ALIGN_CENTER_LEFT )
                align = ALIGN_CENTER_RIGHT;
            else if( align == ALIGN_CENTER_RIGHT )
                align = ALIGN_CENTER_LEFT;
        }
    }

    AlignToJustify( align, aH, aV );
}

int quarter( double aDeg )
{
    return ( (int) std::lround( Normalize360( aDeg ) / 90.0 ) % 4 ) * 90;
}

std::string pinType( const std::string& aDir )
{
    static const std::map<std::string, std::string> types = {
        { "sup", "power_in" }, { "pas", "passive" },          { "out", "output" },
        { "in", "input" },     { "nc", "no_connect" },        { "io", "bidirectional" },
        { "oc", "open_collector" }, { "hiz", "tri_state" },   { "pwr", "power_in" }
    };

    auto it = types.find( Upper( aDir ) == aDir ? aDir : std::string( aDir ) );

    if( it == types.end() )
    {
        std::string low = aDir;

        for( char& c : low )
            c = (char) std::tolower( (unsigned char) c );

        it = types.find( low );
    }

    return it == types.end() ? "bidirectional" : it->second;
}

/// Pin name without Eagle's "@n" suffix (pins of the same name on one symbol).
std::string netNameOfPin( const std::string& aPin )
{
    size_t at = aPin.find( '@' );
    return at == std::string::npos ? aPin : aPin.substr( 0, at );
}

// ------------------------------------------------------------------------------------------

struct LibPin
{
    std::string raw;    ///< Eagle name (with "@n")
    std::string name;   ///< shown name
    std::string number;
    std::string type;
    std::string shape = "line";
    P2          pos;    ///< connection point, library coordinates
    int         angle = 0;
    double      length = 7.62 * NM_PER_MM;
    bool        hideName = false, hideNumber = false;
};

struct LibField
{
    bool   present = false;
    P2     pos;
    double size = 1.778 * NM_PER_MM;
    int    align = ALIGN_BOTTOM_LEFT;
    int    deg = 0;
    bool   mirror = false;
};

struct LibUnit
{
    std::string              gate;
    std::vector<std::string> items; ///< graphics, already written
    std::vector<LibPin>      pins;
    LibField                 ref, value;
};

struct LibSym
{
    std::string          id;   ///< "lib:name"
    std::string          name; ///< item name
    std::string          prefix;
    std::string          defaultValue;
    bool                 power = false;
    bool                 userValue = false;
    bool                 hasPackage = false;
    std::vector<LibUnit> units;
};

struct Part
{
    std::string name, libKey, deviceset, device, value;
    LibSym*     sym = nullptr;
    std::set<int> placedUnits;
    int         firstSheet = -1;
};

struct PinAt
{
    P2         pos;
    const Part* part;
    int        unit;
    size_t     pin;
};

struct PtKey
{
    long long x, y;
    bool      operator<( const PtKey& o ) const { return x != o.x ? x < o.x : y < o.y; }
};

/// For loops over the children of an element that may be missing (no temporary copy).
const std::vector<XmlNode> kNoNodes;

PtKey key( const P2& p )
{
    return PtKey { std::llround( p.x ), std::llround( p.y ) };
}


class SchConverter
{
public:
    SchConverter( const std::string& aBase, std::vector<std::string>& aWarnings ) :
            m_base( aBase ), m_warnings( aWarnings )
    {
    }

    std::vector<SchFile> Convert( const XmlNode& aRoot );

private:
    void warn( const std::string& aMsg )
    {
        if( m_warnings.size() < 40 && std::find( m_warnings.begin(), m_warnings.end(), aMsg ) == m_warnings.end() )
            m_warnings.push_back( aMsg );
    }

    LibSym* librarySymbol( const std::string& aLibKey, const std::string& aDeviceset, const std::string& aDevice );
    void    symbolGraphics( const XmlNode& aSymbol, LibUnit& aUnit, const XmlNode* aDevice, const std::string& aGate,
                            bool& aPower );
    std::string writeLibSymbol( const LibSym& aSym ) const;

    std::string sheetText( const XmlNode& aSheet, int aIndex, const std::string& aPath );

    P2 sheetXY( const XmlNode& n, const char* aX, const char* aY ) const
    {
        P2 p = AttrXY( n, aX, aY );
        return P2 { std::round( p.x ) + m_off.x, std::round( p.y ) + m_off.y };
    }

    /// Where a library point lands for a symbol at aPos turned by aDeg (KiCad: rotation,
    /// then mirrored left-right).
    static P2 place( const P2& aLib, const P2& aPos, int aDeg, bool aMirror )
    {
        P2 q = RotateKi( P2 { aLib.x, -aLib.y }, aDeg );

        if( aMirror )
            q.x = -q.x;

        return P2 { aPos.x + std::round( q.x ), aPos.y + std::round( q.y ) };
    }

    std::string reference( const Part& aPart ) const;

    std::string                          m_base;
    std::vector<std::string>&            m_warnings;
    std::map<std::string, const XmlNode*> m_libs;      ///< library key -> <library>
    std::map<std::string, std::unique_ptr<LibSym>> m_syms;
    std::map<std::string, Part>          m_parts;
    std::map<std::string, int>           m_netSheets;  ///< net name -> sheets it appears on
    P2                                   m_off;
    P2                                   m_max;
    std::string                          m_project;
    std::string                          m_version; ///< Eagle version that wrote the file
};


LibSym* SchConverter::librarySymbol( const std::string& aLibKey, const std::string& aDeviceset,
                                     const std::string& aDevice )
{
    std::string k = aLibKey + '\x02' + aDeviceset + '\x02' + aDevice;
    auto        it = m_syms.find( k );

    if( it != m_syms.end() )
        return it->second.get();

    auto lib = m_libs.find( aLibKey );

    if( lib == m_libs.end() )
        return nullptr;

    const XmlNode* dsets = lib->second->Child( "devicesets" );
    const XmlNode* syms = lib->second->Child( "symbols" );
    const XmlNode* ds = nullptr;

    for( const XmlNode& d : dsets ? dsets->children : kNoNodes )
    {
        if( d.name == "deviceset" && d.Get( "name" ) == aDeviceset )
            ds = &d;
    }

    if( !ds )
        return nullptr;

    const XmlNode* device = nullptr;

    if( const XmlNode* devs = ds->Child( "devices" ) )
    {
        for( const XmlNode& d : devs->children )
        {
            if( d.name == "device" && d.Get( "name" ) == aDevice )
                device = &d;
        }
    }

    auto sym = std::make_unique<LibSym>();
    std::string libName = lib->second->Get( "name" );
    sym->name = LegalFileName( aDeviceset + aDevice );
    sym->id = LegalFileName( libName.empty() ? std::string( "eagle" ) : libName ) + ":" + sym->name;

    // two libraries of the same name (other URN) must not share symbols
    for( const auto& [other, s] : m_syms )
    {
        if( s->id == sym->id )
        {
            sym->id = LegalFileName( aLibKey ) + ":" + sym->name;
            break;
        }
    }

    sym->prefix = ds->Get( "prefix" );
    sym->defaultValue = sym->name;
    sym->userValue = AttrBool( *ds, "uservalue", false );
    sym->hasPackage = device && device->Has( "package" );

    bool power = false;

    if( const XmlNode* gates = ds->Child( "gates" ) )
    {
        for( const XmlNode& g : gates->children )
        {
            if( g.name != "gate" )
                continue;

            LibUnit u;
            u.gate = g.Get( "name" );
            std::string symName = g.Get( "symbol" );

            for( const XmlNode& s : syms ? syms->children : kNoNodes )
            {
                if( s.name == "symbol" && s.Get( "name" ) == symName )
                {
                    symbolGraphics( s, u, device, u.gate, power );
                    break;
                }
            }

            sym->units.push_back( std::move( u ) );
        }
    }

    sym->power = power && sym->units.size() == 1;

    LibSym* ptr = sym.get();
    m_syms.emplace( k, std::move( sym ) );
    return ptr;
}


void SchConverter::symbolGraphics( const XmlNode& aSymbol, LibUnit& u, const XmlNode* aDevice,
                                   const std::string& aGate, bool& aPower )
{
    int  pinCount = 0;
    bool supply = false;
    const XmlNode* connects = aDevice ? aDevice->Child( "connects" ) : nullptr;

    for( const XmlNode& e : aSymbol.children )
    {
        if( e.name == "wire" )
        {
            P2     a = libXY( e, "x1", "y1" ), b = libXY( e, "x2", "y2" );
            double w = std::round( AttrNm( e, "width" ) );
            double curve = AttrDouble( e, "curve", 0.0 );
            P2     c;
            std::string stroke = " (stroke (width " + mm( w ) + ") (type default)) (fill (type none)))";

            // the arc maths works in Y-down coordinates
            if( curve != 0.0 && ArcCenter( P2 { a.x, -a.y }, P2 { b.x, -b.y }, curve, c ) )
            {
                P2 m = ArcMid( P2 { a.x, -a.y }, c, curve );
                u.items.push_back( "(arc (start " + xy( a ) + ") (mid " + mm( m.x ) + " " + mm( -m.y ) + ") (end "
                                   + xy( b ) + ")" + stroke );
            }
            else
            {
                u.items.push_back( "(polyline (pts (xy " + xy( a ) + ") (xy " + xy( b ) + "))" + stroke );
            }
        }
        else if( e.name == "circle" )
        {
            double w = std::round( AttrNm( e, "width" ) );
            u.items.push_back( "(circle (center " + xy( libXY( e, "x", "y" ) ) + ") (radius "
                               + mm( AttrNm( e, "radius" ) ) + ") (stroke (width " + mm( w ) + ") (type default)) (fill (type "
                               + ( w <= 0 ? "outline" : "none" ) + ")))" );
        }
        else if( e.name == "rectangle" )
        {
            P2  a = libXY( e, "x1", "y1" ), b = libXY( e, "x2", "y2" );
            Rot r = AttrRot( e );

            if( quarter( r.degrees ) % 180 != 0 )
            {
                // a quarter turn about the centre swaps width and height
                P2     c { ( a.x + b.x ) / 2, ( a.y + b.y ) / 2 };
                double hw = std::fabs( b.x - a.x ) / 2, hh = std::fabs( b.y - a.y ) / 2;
                a = P2 { c.x - hh, c.y - hw };
                b = P2 { c.x + hh, c.y + hw };
            }

            u.items.push_back( "(rectangle (start " + xy( a ) + ") (end " + xy( b )
                               + ") (stroke (width 0) (type default)) (fill (type outline)))" );
        }
        else if( e.name == "polygon" )
        {
            std::vector<P2> pts = PolygonPoints( e );

            if( pts.size() < 3 )
                continue;

            std::string s = "(polyline (pts";

            for( const P2& p : pts )
                s += " (xy " + mm( p.x ) + " " + mm( -p.y ) + ")";

            s += " (xy " + mm( pts[0].x ) + " " + mm( -pts[0].y ) + "))";
            s += " (stroke (width " + mm( std::round( AttrNm( e, "width" ) ) ) + ") (type default)) (fill (type outline)))";
            u.items.push_back( s );
        }
        else if( e.name == "text" )
        {
            std::string up = Upper( e.text );
            Rot         r = AttrRot( e );
            int         align = e.Has( "align" ) ? ParseAlign( e.Get( "align" ) ) : ALIGN_BOTTOM_LEFT;
            double      size = std::round( AttrNm( e, "size" ) );

            if( up == ">NAME" || up == ">VALUE" || up == ">PART" )
            {
                LibField& f = up == ">VALUE" ? u.value : u.ref;

                if( !f.present )
                {
                    f.present = true;
                    f.pos = libXY( e, "x", "y" );
                    f.size = size;
                    f.align = align;
                    f.deg = quarter( r.degrees );
                    f.mirror = r.mirror;
                }

                continue;
            }

            if( !e.text.empty() && e.text[0] == '>' )
                continue; // attribute placeholders: shown from the part's attributes

            int h, v, angle;
            schTextAlign( align, quarter( r.degrees ), r.mirror, 0, h, v, angle );
            u.items.push_back( "(text " + QuoteString( InterpretText( e.text ) ) + " (at " + xy( libXY( e, "x", "y" ) )
                               + " " + std::to_string( angle * 10 ) + ") " + effects( size, h, v, false ) + ")" );
        }
        else if( e.name == "pin" )
        {
            LibPin p;
            ++pinCount;
            p.raw = e.Get( "name" );
            p.name = EscapeNetName( netNameOfPin( p.raw ) );
            p.pos = libXY( e, "x", "y" );
            p.angle = quarter( AttrRot( e ).degrees );
            p.type = pinType( e.Get( "direction", "io" ) );

            if( e.Get( "direction" ) == "sup" )
                supply = true;

            std::string len = e.Get( "length", "long" );
            p.length = ( len == "point" ? 0.0 : len == "short" ? 2.54 : len == "middle" ? 5.08 : 7.62 ) * NM_PER_MM;

            std::string fn = e.Get( "function" );
            p.shape = fn == "dot" ? "inverted" : fn == "clk" ? "clock" : fn == "dotclk" ? "inverted_clock" : "line";

            std::string vis = e.Get( "visible", "both" );
            p.hideName = vis == "off" || vis == "pad";
            p.hideNumber = vis == "off" || vis == "pin";

            if( connects )
            {
                for( const XmlNode& c : connects->children )
                {
                    if( c.name != "connect" || c.Get( "gate" ) != aGate || c.Get( "pin" ) != p.raw )
                        continue;

                    // one pin per pad; several pads share the pin (numbers not shown)
                    std::string pads = c.Get( "pad" );
                    std::vector<std::string> list;
                    size_t start = 0;

                    while( start < pads.size() )
                    {
                        size_t sp = pads.find( ' ', start );
                        std::string one = pads.substr( start, sp == std::string::npos ? std::string::npos : sp - start );

                        if( !one.empty() )
                            list.push_back( one );

                        if( sp == std::string::npos )
                            break;

                        start = sp + 1;
                    }

                    for( const std::string& pad : list )
                    {
                        LibPin q = p;
                        q.number = pad;
                        q.hideNumber = q.hideNumber || list.size() > 1;
                        u.pins.push_back( q );
                    }

                    break;
                }
            }
            else
            {
                p.number = std::to_string( pinCount );
                u.pins.push_back( p );
            }
        }
    }

    // KiCad: a supply pin makes a power symbol only when it is the symbol's only pin
    aPower = supply && pinCount == 1;
}


std::string SchConverter::writeLibSymbol( const LibSym& aSym ) const
{
    std::string s = "(symbol " + QuoteString( aSym.id );

    if( aSym.power )
        s += " (power)";

    s += " (pin_names (offset 0)) (exclude_from_sim no) (in_bom yes) (on_board yes)\n";

    const LibUnit* first = aSym.units.empty() ? nullptr : &aSym.units[0];
    auto field = [&]( const char* aName, const std::string& aText, const LibField* f )
    {
        if( f && f->present )
        {
            int h, v, angle;
            schTextAlign( f->align, f->deg, f->mirror, 0, h, v, angle );
            s += "(property \"" + std::string( aName ) + "\" " + QuoteString( aText ) + " (at " + xy( f->pos ) + " "
                 + std::to_string( angle ) + ") " + effects( f->size, h, v, false ) + ")\n";
        }
        else
        {
            s += "(property \"" + std::string( aName ) + "\" " + QuoteString( aText ) + " (at 0 0 0) "
                 + effects( 1.27 * NM_PER_MM, 0, 0, true ) + ")\n";
        }
    };

    field( "Reference", aSym.power ? "#PWR" : aSym.prefix.empty() ? "U" : aSym.prefix, first ? &first->ref : nullptr );
    field( "Value", aSym.defaultValue, first ? &first->value : nullptr );
    field( "Footprint", "", nullptr );
    field( "Datasheet", "", nullptr );

    for( size_t u = 0; u < aSym.units.size(); ++u )
    {
        const LibUnit& unit = aSym.units[u];
        s += "(symbol " + QuoteString( aSym.name + "_" + std::to_string( u + 1 ) + "_1" ) + "\n";

        for( const std::string& item : unit.items )
            s += item + "\n";

        for( const LibPin& p : unit.pins )
        {
            s += "(pin " + p.type + " " + p.shape + " (at " + xy( p.pos ) + " " + std::to_string( p.angle )
                 + ") (length " + mm( p.length ) + ") (name " + QuoteString( p.name ) + " "
                 + effects( p.hideName ? 0.0 : 1.27 * NM_PER_MM, 0, 0, false ) + ") (number " + QuoteString( p.number )
                 + " " + effects( p.hideNumber ? 0.0 : 1.27 * NM_PER_MM, 0, 0, false ) + "))\n";
        }

        s += ")\n";
    }

    return s + ")\n";
}


std::string SchConverter::reference( const Part& aPart ) const
{
    // KiCad's rules: a part without package is not on the board ('#'), references end with a
    // digit and do not start with one
    std::string ref = aPart.sym && aPart.sym->hasPackage ? aPart.name : "#" + aPart.name;

    if( ref.empty() || !std::isdigit( (unsigned char) ref.back() ) )
        ref += "0";

    if( ref.find_first_not_of( "0123456789" ) != 0 )
        ref = "UNK" + ref;

    if( !aPart.name.empty() && aPart.name[0] == '#' )
        ref = "UNK" + ref;

    return ref;
}


std::string SchConverter::sheetText( const XmlNode& aSheet, int aIndex, const std::string& aPath )
{
    // extent of the drawing (Eagle millimetres), to put it on the page
    double minX = 1e300, minY = 1e300, maxX = -1e300, maxY = -1e300;
    std::vector<const XmlNode*> stack = { &aSheet };

    while( !stack.empty() )
    {
        const XmlNode* n = stack.back();
        stack.pop_back();

        if( n->name == "frame" )
            continue;

        for( const char* a : { "x", "x1", "x2" } )
        {
            if( n->Has( a ) )
            {
                minX = std::min( minX, AttrNm( *n, a ) );
                maxX = std::max( maxX, AttrNm( *n, a ) );
            }
        }

        for( const char* a : { "y", "y1", "y2" } )
        {
            if( n->Has( a ) )
            {
                minY = std::min( minY, AttrNm( *n, a ) );
                maxY = std::max( maxY, AttrNm( *n, a ) );
            }
        }

        for( const XmlNode& c : n->children )
            stack.push_back( &c );
    }

    if( minX > maxX )
        minX = maxX = minY = maxY = 0;

    const double grid = 2.54 * NM_PER_MM;
    m_off.x = std::ceil( ( 25.4 * NM_PER_MM - minX ) / grid ) * grid;
    m_off.y = std::ceil( ( 25.4 * NM_PER_MM + maxY ) / grid ) * grid;
    m_max = P2 { maxX + m_off.x, -minY + m_off.y };

    std::string body;
    std::set<PtKey> wireEnds;
    std::vector<PinAt> pins;
    std::vector<std::pair<const Part*, std::pair<P2, int>>> placed; // for the power pins
    std::vector<std::tuple<const Part*, int, P2, int, bool>> instances;

    // plain graphics and texts
    if( const XmlNode* plain = aSheet.Child( "plain" ) )
    {
        for( const XmlNode& g : plain->children )
        {
            if( g.name == "wire" )
            {
                P2     a = sheetXY( g, "x1", "y1" ), b = sheetXY( g, "x2", "y2" );
                double w = std::round( AttrNm( g, "width" ) );
                double curve = AttrDouble( g, "curve", 0.0 );
                P2     c;
                std::string stroke = " (stroke (width " + mm( w ) + ") (type default))";

                if( curve != 0.0 && ArcCenter( a, b, curve, c ) )
                    body += "(arc (start " + xy( a ) + ") (mid " + xy( ArcMid( a, c, curve ) ) + ") (end " + xy( b ) + ")"
                            + stroke + " (fill (type none)) (uuid \"" + NewUuid() + "\"))\n";
                else
                    body += "(polyline (pts (xy " + xy( a ) + ") (xy " + xy( b ) + "))" + stroke + " (uuid \"" + NewUuid()
                            + "\"))\n";
            }
            else if( g.name == "text" )
            {
                Rot r = AttrRot( g );
                int h, v, angle;
                schTextAlign( g.Has( "align" ) ? ParseAlign( g.Get( "align" ) ) : ALIGN_BOTTOM_LEFT, quarter( r.degrees ),
                              r.mirror, 0, h, v, angle );
                body += "(text " + QuoteString( InterpretText( g.text ) ) + " (exclude_from_sim no) (at "
                        + xy( sheetXY( g, "x", "y" ) ) + " " + std::to_string( angle ) + ") "
                        + effects( std::round( AttrNm( g, "size" ) ), h, v, false ) + " (uuid \"" + NewUuid() + "\"))\n";
            }
            else if( g.name == "circle" )
            {
                double w = std::round( AttrNm( g, "width" ) );
                body += "(circle (center " + xy( sheetXY( g, "x", "y" ) ) + ") (radius " + mm( AttrNm( g, "radius" ) )
                        + ") (stroke (width " + mm( w ) + ") (type default)) (fill (type " + ( w <= 0 ? "outline" : "none" )
                        + ")) (uuid \"" + NewUuid() + "\"))\n";
            }
            else if( g.name == "rectangle" )
            {
                body += "(rectangle (start " + xy( sheetXY( g, "x1", "y1" ) ) + ") (end " + xy( sheetXY( g, "x2", "y2" ) )
                        + ") (stroke (width 0) (type default)) (fill (type outline)) (uuid \"" + NewUuid() + "\"))\n";
            }
            else if( g.name == "polygon" )
            {
                std::vector<P2> pts = PolygonPoints( g );

                if( pts.size() < 3 )
                    continue;

                body += "(polyline (pts";

                for( P2 p : pts )
                    body += " (xy " + mm( p.x + m_off.x ) + " " + mm( p.y + m_off.y ) + ")";

                body += " (xy " + mm( pts[0].x + m_off.x ) + " " + mm( pts[0].y + m_off.y ) + ")) (stroke (width "
                        + mm( std::round( AttrNm( g, "width" ) ) ) + ") (type default)) (fill (type outline)) (uuid \""
                        + NewUuid() + "\"))\n";
            }
        }
    }

    // symbols
    if( const XmlNode* insts = aSheet.Child( "instances" ) )
    {
        for( const XmlNode& in : insts->children )
        {
            if( in.name != "instance" )
                continue;

            auto pit = m_parts.find( in.Get( "part" ) );

            if( pit == m_parts.end() || !pit->second.sym )
            {
                warn( TrF( "Eagle part {0} is missing from its library", { in.Get( "part" ) } ) );
                continue;
            }

            Part&         part = pit->second;
            const LibSym& sym = *part.sym;
            int           unit = 0;

            for( size_t u = 0; u < sym.units.size(); ++u )
            {
                if( sym.units[u].gate == in.Get( "gate" ) )
                    unit = (int) u + 1;
            }

            if( unit == 0 )
                continue;

            Rot r = AttrRot( in );
            int deg = quarter( r.degrees );

            if( std::fabs( Normalize360( r.degrees ) - deg ) > 0.01 && std::fabs( Normalize360( r.degrees ) - deg ) < 359.99 )
                warn( Tr( "Eagle symbols turned by other than a quarter turn are shown at the nearest quarter turn" ) );

            part.placedUnits.insert( unit );

            if( part.firstSheet < 0 )
                part.firstSheet = aIndex;

            instances.emplace_back( &part, unit, sheetXY( in, "x", "y" ), deg, r.mirror );

            // fields: the smashed attributes where they were put, else as in the library
            const XmlNode* nameAttr = nullptr;
            const XmlNode* valueAttr = nullptr;

            if( AttrBool( in, "smashed", false ) )
            {
                for( const XmlNode& a : in.children )
                {
                    if( a.name == "attribute" && a.Get( "name" ) == "NAME" )
                        nameAttr = &a;
                    else if( a.name == "attribute" && a.Get( "name" ) == "VALUE" )
                        valueAttr = &a;
                }
            }

            const LibUnit& lu = sym.units[(size_t) unit - 1];
            P2             pos = sheetXY( in, "x", "y" );
            std::string    value = part.value;
            bool           valueHidden = false;

            if( value.empty() )
            {
                value = sym.defaultValue;
                valueHidden = sym.userValue;

                // a supply symbol names its net after its pin
                if( sym.power && !lu.pins.empty() )
                    value = netNameOfPin( lu.pins[0].raw );
            }

            auto fieldText = [&]( const char* aName, const std::string& aText, const LibField& f, const XmlNode* aAttr,
                                  bool aHide )
            {
                P2     at = place( f.pos, pos, deg, r.mirror );
                double size = f.size;
                int    align = f.align;
                int    rel = ( f.deg + deg ) % 360;
                bool   mirror = f.mirror != r.mirror;
                bool   hide = aHide || !f.present;

                if( aAttr )
                {
                    if( aAttr->Has( "x" ) && aAttr->Has( "y" ) )
                        at = sheetXY( *aAttr, "x", "y" );

                    if( aAttr->Has( "size" ) )
                        size = std::round( AttrNm( *aAttr, "size" ) );

                    Rot ar = AttrRot( *aAttr );
                    rel = quarter( ar.degrees );
                    mirror = ar.mirror;
                    align = aAttr->Has( "align" ) ? ParseAlign( aAttr->Get( "align" ) ) : ALIGN_BOTTOM_LEFT;
                    hide = aHide || aAttr->Get( "display" ) == "off";
                }

                int h, v, angle;
                schTextAlign( align, rel, mirror, deg, h, v, angle );
                return "(property \"" + std::string( aName ) + "\" " + QuoteString( aText ) + " (at " + xy( at ) + " "
                       + std::to_string( angle ) + ") " + effects( size, h, v, hide ) + ")\n";
            };

            std::string ref = reference( part );
            std::string uuid = NewUuid();
            body += "(symbol (lib_id " + QuoteString( sym.id ) + ") (at " + xy( pos ) + " " + std::to_string( deg ) + ")"
                    + ( r.mirror ? " (mirror y)" : "" ) + " (unit " + std::to_string( unit )
                    + ") (exclude_from_sim no) (in_bom yes) (on_board yes) (dnp no) (uuid \"" + uuid + "\")\n";
            body += fieldText( "Reference", ref, lu.ref, nameAttr, sym.power );
            body += fieldText( "Value", value, lu.value, valueAttr, valueHidden );
            body += "(property \"Footprint\" \"\" (at " + xy( pos ) + " 0) " + effects( 1.27 * NM_PER_MM, 0, 0, true ) + ")\n";
            body += "(instances (project " + QuoteString( m_project ) + " (path " + QuoteString( aPath ) + " (reference "
                    + QuoteString( ref ) + ") (unit " + std::to_string( unit ) + "))))\n)\n";

            for( size_t p = 0; p < lu.pins.size(); ++p )
                pins.push_back( { place( lu.pins[p].pos, pos, deg, r.mirror ), &part, unit, p } );
        }
    }

    // nets and busses
    for( const char* kind : { "busses", "nets" } )
    {
        const XmlNode* list = aSheet.Child( kind );
        bool           isBus = std::string( kind ) == "busses";

        if( !list )
            continue;

        for( const XmlNode& net : list->children )
        {
            if( net.name != ( isBus ? "bus" : "net" ) )
                continue;

            std::string name = EscapeNetName( net.Get( "name" ) );
            size_t      segments = 0;

            for( const XmlNode& seg : net.children )
                segments += seg.name == "segment" ? 1 : 0;

            for( const XmlNode& seg : net.children )
            {
                if( seg.name != "segment" )
                    continue;

                std::vector<std::pair<P2, P2>> wires;
                bool                           labelled = false;

                for( const XmlNode& w : seg.children )
                {
                    if( w.name != "wire" )
                        continue;

                    P2 a = sheetXY( w, "x1", "y1" ), b = sheetXY( w, "x2", "y2" );
                    wires.emplace_back( a, b );
                    body += std::string( isBus ? "(bus" : "(wire" ) + " (pts (xy " + xy( a ) + ") (xy " + xy( b )
                            + ")) (stroke (width 0) (type default)) (uuid \"" + NewUuid() + "\"))\n";

                    if( !isBus )
                    {
                        wireEnds.insert( key( a ) );
                        wireEnds.insert( key( b ) );
                    }
                }

                for( const XmlNode& j : seg.children )
                {
                    if( j.name == "junction" )
                        body += "(junction (at " + xy( sheetXY( j, "x", "y" ) ) + ") (diameter 0) (color 0 0 0 0) (uuid \""
                                + NewUuid() + "\"))\n";
                }

                // labels: on the nearest point of their segment's wires (KiCad needs them there)
                for( const XmlNode& l : seg.children )
                {
                    if( l.name != "label" )
                        continue;

                    P2     at = sheetXY( l, "x", "y" );
                    P2     best = at;
                    double bestD = 1e300;

                    for( const auto& [a, b] : wires )
                    {
                        std::vector<P2> cands = { a, b };

                        if( a.x == b.x )
                            cands.push_back( P2 { a.x, std::clamp( at.y, std::min( a.y, b.y ), std::max( a.y, b.y ) ) } );
                        else if( a.y == b.y )
                            cands.push_back( P2 { std::clamp( at.x, std::min( a.x, b.x ), std::max( a.x, b.x ) ), a.y } );

                        for( const P2& q : cands )
                        {
                            double d = std::hypot( q.x - at.x, q.y - at.y );

                            if( d < bestD )
                            {
                                bestD = d;
                                best = q;
                            }
                        }
                    }

                    Rot    r = AttrRot( l );
                    int    angle = quarter( r.degrees + ( r.mirror ? 180.0 : 0.0 ) );
                    double size = std::round( AttrNm( l, "size" ) * 0.7 );

                    if( isBus )
                        body += "(label " + QuoteString( name ) + " (at " + xy( best ) + " " + std::to_string( angle ) + ") "
                                + effects( size, -1, 1, false ) + " (uuid \"" + NewUuid() + "\"))\n";
                    else
                        body += "(global_label " + QuoteString( name ) + " (shape passive) (at " + xy( best ) + " "
                                + std::to_string( angle ) + ") " + effects( size, -1, 0, false ) + " (uuid \"" + NewUuid()
                                + "\"))\n";

                    labelled = true;
                }

                if( isBus || wires.empty() )
                    continue;

                // a supply symbol on the segment already names it
                for( const XmlNode& pr : seg.children )
                {
                    if( pr.name != "pinref" )
                        continue;

                    auto pit = m_parts.find( pr.Get( "part" ) );

                    if( pit != m_parts.end() && pit->second.sym && pit->second.sym->power && pit->second.value.empty()
                        && EscapeNetName( netNameOfPin( pr.Get( "pin" ) ) ) == name )
                    {
                        labelled = true;
                    }
                }

                // Eagle nets are named across segments and sheets: a small global label keeps
                // the name on every part of the net (KiCad does the same)
                if( !labelled && ( segments > 1 || m_netSheets[name] > 1 ) )
                {
                    const P2& a = wires[0].first;
                    const P2& b = wires[0].second;
                    int       angle = 0;

                    if( a.y == b.y )
                        angle = b.x > a.x ? 180 : 0;
                    else if( a.x == b.x )
                        angle = b.y > a.y ? 90 : 270;

                    body += "(global_label " + QuoteString( name ) + " (shape passive) (at " + xy( a ) + " "
                            + std::to_string( angle ) + ") " + effects( 1.016 * NM_PER_MM, -1, 0, false ) + " (uuid \""
                            + NewUuid() + "\"))\n";
                }
            }
        }
    }

    // power pins left open join the net named like the pin
    std::map<PtKey, int> pinCount;

    for( const PinAt& p : pins )
        pinCount[key( p.pos )]++;

    std::set<PtKey> labelled;

    for( const PinAt& p : pins )
    {
        const LibPin& lp = p.part->sym->units[(size_t) p.unit - 1].pins[p.pin];

        if( p.part->sym->power || lp.type != "power_in" )
            continue;

        PtKey k = key( p.pos );

        if( wireEnds.count( k ) || pinCount[k] > 1 || labelled.count( k ) )
            continue;

        labelled.insert( k );
        int angle = lp.angle == 0 ? 0 : lp.angle == 90 ? 270 : lp.angle == 180 ? 180 : 90;
        body += "(global_label " + QuoteString( lp.name ) + " (shape passive) (at " + xy( p.pos ) + " "
                + std::to_string( angle ) + ") " + effects( 1.016 * NM_PER_MM, -1, 0, false ) + " (uuid \"" + NewUuid()
                + "\"))\n";
    }

    return body;
}


std::vector<SchFile> SchConverter::Convert( const XmlNode& aRoot )
{
    if( aRoot.name != "eagle" )
        throw ParseError( Tr( "This is not an Eagle file" ), 0 );

    const XmlNode* drawing = aRoot.Child( "drawing" );
    const XmlNode* sch = drawing ? drawing->Child( "schematic" ) : nullptr;

    if( !sch )
    {
        if( drawing && drawing->Child( "board" ) )
            throw ParseError( Tr( "This is an Eagle board, not a schematic" ), 0 );

        throw ParseError( Tr( "This Eagle file has no schematic" ), 0 );
    }

    m_project = m_base;
    m_version = aRoot.Get( "version" );

    if( const XmlNode* libs = sch->Child( "libraries" ) )
    {
        for( const XmlNode& l : libs->children )
        {
            if( l.name == "library" )
                m_libs.emplace( LibraryKey( l.Get( "name" ), l.Get( "urn" ) ), &l );
        }
    }

    if( sch->Child( "modules" ) && !sch->Child( "modules" )->children.empty() )
        warn( Tr( "Eagle modules (design blocks) are not shown yet" ) );

    if( const XmlNode* parts = sch->Child( "parts" ) )
    {
        for( const XmlNode& p : parts->children )
        {
            if( p.name != "part" )
                continue;

            Part part;
            part.name = p.Get( "name" );
            part.libKey = LibraryKey( p.Get( "library" ), p.Get( "library_urn" ) );
            part.deviceset = p.Get( "deviceset" );
            part.device = p.Get( "device" );
            part.value = p.Get( "value" );
            part.sym = librarySymbol( part.libKey, part.deviceset, part.device );

            if( !part.sym )
                warn( TrF( "Eagle part {0}: {1} is not in library {2}", { part.name, part.deviceset, p.Get( "library" ) } ) );

            m_parts.emplace( part.name, std::move( part ) );
        }
    }

    std::vector<const XmlNode*> sheets;

    if( const XmlNode* list = sch->Child( "sheets" ) )
    {
        for( const XmlNode& s : list->children )
        {
            if( s.name == "sheet" )
                sheets.push_back( &s );
        }
    }

    if( sheets.empty() )
        throw ParseError( Tr( "This Eagle schematic has no sheets" ), 0 );

    for( const XmlNode* s : sheets )
    {
        std::set<std::string> here;

        if( const XmlNode* nets = s->Child( "nets" ) )
        {
            for( const XmlNode& n : nets->children )
            {
                if( n.name == "net" )
                    here.insert( EscapeNetName( n.Get( "name" ) ) );
            }
        }

        for( const std::string& n : here )
            m_netSheets[n]++;
    }

    std::string rootUuid = NewUuid();
    bool        single = sheets.size() == 1;
    std::vector<std::string> sheetUuids, bodies, pages;
    std::vector<P2> extents;

    for( size_t i = 0; i < sheets.size(); ++i )
    {
        sheetUuids.push_back( NewUuid() );
        std::string path = single ? "/" + rootUuid : "/" + rootUuid + "/" + sheetUuids.back();
        bodies.push_back( sheetText( *sheets[i], (int) i, path ) );
        extents.push_back( m_max );
    }

    // gates with power pins that no sheet shows still connect them (as KiCad does): put them
    // beside the drawing of the sheet with the part's first gate
    for( auto& [name, part] : m_parts )
    {
        if( !part.sym || part.sym->power || part.firstSheet < 0 )
            continue;

        int k = 0;

        for( size_t u = 0; u < part.sym->units.size(); ++u )
        {
            const LibUnit& lu = part.sym->units[u];
            bool           hasPower = std::any_of( lu.pins.begin(), lu.pins.end(),
                                                   []( const LibPin& p ) { return p.type == "power_in"; } );

            if( !hasPower || part.placedUnits.count( (int) u + 1 ) )
                continue;

            size_t      si = (size_t) part.firstSheet;
            const double grid = 2.54 * NM_PER_MM;
            P2          pos { std::ceil( ( extents[si].x + 25.4 * NM_PER_MM ) / grid ) * grid,
                              std::ceil( ( 25.4 * NM_PER_MM ) / grid ) * grid + k * 25.4 * NM_PER_MM };
            std::string ref = reference( part );
            std::string path = single ? "/" + rootUuid : "/" + rootUuid + "/" + sheetUuids[si];
            std::string& body = bodies[si];
            ++k;

            body += "(symbol (lib_id " + QuoteString( part.sym->id ) + ") (at " + xy( pos ) + " 0) (unit "
                    + std::to_string( u + 1 ) + ") (exclude_from_sim no) (in_bom yes) (on_board yes) (dnp no) (uuid \""
                    + NewUuid() + "\")\n";
            body += "(property \"Reference\" " + QuoteString( ref ) + " (at " + xy( pos ) + " 0) "
                    + effects( 1.27 * NM_PER_MM, -1, 1, false ) + ")\n";
            body += "(property \"Value\" " + QuoteString( part.value.empty() ? part.sym->defaultValue : part.value )
                    + " (at " + xy( pos ) + " 0) " + effects( 1.27 * NM_PER_MM, -1, 1, true ) + ")\n";
            body += "(instances (project " + QuoteString( m_project ) + " (path " + QuoteString( path ) + " (reference "
                    + QuoteString( ref ) + ") (unit " + std::to_string( u + 1 ) + "))))\n)\n";

            for( const LibPin& lp : lu.pins )
            {
                if( lp.type != "power_in" )
                    continue;

                P2  at = place( lp.pos, pos, 0, false );
                int angle = lp.angle == 0 ? 0 : lp.angle == 90 ? 270 : lp.angle == 180 ? 180 : 90;
                body += "(global_label " + QuoteString( lp.name ) + " (shape passive) (at " + xy( at ) + " "
                        + std::to_string( angle ) + ") " + effects( 1.016 * NM_PER_MM, -1, 0, false ) + " (uuid \""
                        + NewUuid() + "\"))\n";
            }
        }
    }

    // the library symbols every file needs
    std::string libText = "(lib_symbols\n";

    for( const auto& [k, sym] : m_syms )
        libText += writeLibSymbol( *sym );

    libText += ")\n";

    auto paper = [&]( const P2& aExtent )
    {
        struct Size { const char* name; double w, h; };
        static const Size sizes[] = { { "A4", 297, 210 }, { "A3", 420, 297 }, { "A2", 594, 420 },
                                      { "A1", 841, 594 }, { "A0", 1189, 841 } };
        double w = aExtent.x / NM_PER_MM + 25.4, h = aExtent.y / NM_PER_MM + 25.4;

        for( const Size& s : sizes )
        {
            if( w <= s.w && h <= s.h )
                return "(paper \"" + std::string( s.name ) + "\")";
        }

        return "(paper \"User\" " + FormatNumber( std::ceil( w ) ) + " " + FormatNumber( std::ceil( h ) ) + ")";
    };

    auto header = [&]( const std::string& aUuid, const P2& aExtent )
    {
        // generator "eagle": the app shows such files for viewing only
        return "(kicad_sch (version 20250114) (generator \"eagle\") (generator_version " + QuoteString( m_version )
               + ") (uuid \"" + aUuid + "\")\n" + paper( aExtent ) + "\n";
    };

    std::vector<SchFile> files;

    if( single )
    {
        files.push_back( { m_base + ".kicad_sch", header( rootUuid, extents[0] ) + libText + bodies[0]
                                                          + "(sheet_instances (path \"/\" (page \"1\")))\n)\n" } );
        return files;
    }

    // the root: one sheet box per Eagle sheet, side by side
    std::string root = header( rootUuid, P2 { ( 40.0 * sheets.size() + 20 ) * NM_PER_MM, 60 * NM_PER_MM } )
                       + "(lib_symbols)\n";

    for( size_t i = 0; i < sheets.size(); ++i )
    {
        std::string file = m_base + "-" + std::to_string( i + 1 ) + ".kicad_sch";
        std::string title;

        if( const XmlNode* d = sheets[i]->Child( "description" ) )
            title = d->text;

        if( title.empty() || title.size() > 60 )
            title = "Sheet " + std::to_string( i + 1 );

        P2 at { ( 25.4 + 40.0 * i ) * NM_PER_MM, 25.4 * NM_PER_MM };
        root += "(sheet (at " + xy( at ) + ") (size 30.48 20.32) (stroke (width 0.1524) (type solid)) (fill (color 0 0 0 0))"
                " (uuid \"" + sheetUuids[i] + "\")\n(property \"Sheetname\" " + QuoteString( title ) + " (at " + mm( at.x )
                + " " + mm( at.y - 0.7 * NM_PER_MM ) + " 0) " + effects( 1.27 * NM_PER_MM, -1, 1, false ) + ")\n"
                + "(property \"Sheetfile\" " + QuoteString( file ) + " (at " + mm( at.x ) + " "
                + mm( at.y + 20.96 * NM_PER_MM ) + " 0) " + effects( 1.27 * NM_PER_MM, -1, -1, false ) + ")\n"
                + "(instances (project " + QuoteString( m_project ) + " (path \"/" + rootUuid + "\" (page \""
                + std::to_string( i + 2 ) + "\"))))\n)\n";
    }

    root += "(sheet_instances (path \"/\" (page \"1\")))\n)\n";
    files.push_back( { m_base + ".kicad_sch", root } );

    for( size_t i = 0; i < sheets.size(); ++i )
    {
        files.push_back( { m_base + "-" + std::to_string( i + 1 ) + ".kicad_sch",
                           header( NewUuid(), extents[i] ) + libText + bodies[i] + ")\n" } );
    }

    return files;
}

} // anonymous namespace


std::vector<SchFile> EagleSchematicToKicad( const char* aData, size_t aLen, const std::string& aBaseName,
                                            std::vector<std::string>& aWarnings )
{
    XmlNode      root = ParseXml( aData, aLen );
    SchConverter conv( aBaseName.empty() ? std::string( "eagle" ) : aBaseName, aWarnings );
    return conv.Convert( root );
}


void LoadEagleSchematic( Schematic& aSch, const char* aData, size_t aLen, const std::string& aBaseName )
{
    std::vector<std::string> warnings;
    std::vector<SchFile>     files = EagleSchematicToKicad( aData, aLen, aBaseName, warnings );
    LoadSchematic( aSch, files, 0 );
    aSch.warnings.insert( aSch.warnings.begin(), warnings.begin(), warnings.end() );
}

} // namespace kp
