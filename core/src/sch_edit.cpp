/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Wire changes (drag, splits, junctions) are planned on a small model of the sheet's
 * connections and then written as a difference: items that keep their place keep their bytes.
 * Coordinates are compared in KiCad's schematic internal units (100 nm).
 */
#include "sch_edit.h"
#include "page_settings.h"
#include "edit.h"
#include "i18n.h"
#include "sexpr.h"
#include "sym_library.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <tuple>

namespace kp
{

namespace
{

constexpr double SCH_PI = 3.14159265358979323846;

// ---- numbers and points ----------------------------------------------------------------------

int64_t iu( double aMM )
{
    return (int64_t) std::llround( aMM * 1e4 );
}


double roundIU( double aMM )
{
    return (double) iu( aMM ) / 1e4;
}


Pt roundIU( const Pt& p )
{
    return Pt( roundIU( p.x ), roundIU( p.y ) );
}


bool same( const Pt& a, const Pt& b )
{
    return iu( a.x ) == iu( b.x ) && iu( a.y ) == iu( b.y );
}


using PtKey = std::pair<int64_t, int64_t>;

PtKey key( const Pt& p )
{
    return { iu( p.x ), iu( p.y ) };
}


std::string num( double aMM )
{
    return FormatNumber( roundIU( aMM ) );
}


double dist( const Pt& a, const Pt& b )
{
    return std::hypot( a.x - b.x, a.y - b.y );
}


/// Is p on segment a-b, but not at its ends? (the connectivity's tolerance)
bool inside( const Pt& p, const Pt& a, const Pt& b )
{
    if( same( p, a ) || same( p, b ) )
        return false;

    const double dx = (double) ( iu( b.x ) - iu( a.x ) ), dy = (double) ( iu( b.y ) - iu( a.y ) );
    const double px = (double) ( iu( p.x ) - iu( a.x ) ), py = (double) ( iu( p.y ) - iu( a.y ) );
    const double len2 = dx * dx + dy * dy, dot = px * dx + py * dy;

    if( len2 <= 0 || dot <= 0 || dot >= len2 )
        return false;

    const double cross = px * dy - py * dx;
    return cross * cross <= 3.0 * len2;
}


/// Direction from one point to another in tenths of a degree (KiCad SCH_LINE::GetAngleFrom).
int dirKey( const Pt& aFrom, const Pt& aTo )
{
    int a = (int) std::lround( std::atan2( (double) ( iu( aTo.y ) - iu( aFrom.y ) ),
                                           (double) ( iu( aTo.x ) - iu( aFrom.x ) ) ) * 1800.0 / SCH_PI );
    return a == -1800 ? 1800 : a;
}


bool horizontal( const Pt& a, const Pt& b )
{
    return iu( a.y ) == iu( b.y ) && iu( a.x ) != iu( b.x );
}


bool vertical( const Pt& a, const Pt& b )
{
    return iu( a.x ) == iu( b.x ) && iu( a.y ) != iu( b.y );
}


std::string newUuid()
{
    static std::mt19937_64 rng( std::random_device {}() ^ 0x6e65746c6f6f6dULL );
    uint64_t hi = rng(), lo = rng();
    hi = ( hi & 0xFFFFFFFFFFFF0FFFULL ) | 0x0000000000004000ULL; // version 4
    lo = ( lo & 0x3FFFFFFFFFFFFFFFULL ) | 0x8000000000000000ULL; // variant 1
    char buf[40];
    snprintf( buf, sizeof( buf ), "%08x-%04x-%04x-%04x-%012llx", (unsigned) ( hi >> 32 ),
              (unsigned) ( ( hi >> 16 ) & 0xFFFF ), (unsigned) ( hi & 0xFFFF ), (unsigned) ( lo >> 48 ),
              (unsigned long long) ( lo & 0xFFFFFFFFFFFFULL ) );
    return buf;
}

// ---- patching items --------------------------------------------------------------------------

struct Patch
{
    size_t      begin;
    size_t      end;
    std::string text;
};

std::string applyPatches( const std::string& aSrc, std::vector<Patch> aPatches )
{
    std::stable_sort( aPatches.begin(), aPatches.end(),
                      []( const Patch& a, const Patch& b ) { return a.begin < b.begin; } );

    std::string out;
    out.reserve( aSrc.size() + 64 );
    size_t pos = 0;

    for( const Patch& p : aPatches )
    {
        if( p.begin < pos || p.end < p.begin ) // overlapping patch: ignore (should not happen)
            continue;

        out.append( aSrc, pos, p.begin - pos );
        out += p.text;
        pos = p.end;
    }

    out.append( aSrc, pos, std::string::npos );
    return out;
}

/// A parsed copy of one document item, with byte offsets. Not copyable (nodes point into body).
struct ItemTree
{
    std::string body;
    SPool       pool;
    N           root;

    explicit ItemTree( const std::string& aBody ) :
            body( aBody )
    {
        SReader r( body.data(), body.size() );
        root = r.ParseAll( pool );
    }

    ItemTree( const ItemTree& ) = delete;
    ItemTree& operator=( const ItemTree& ) = delete;
};

/// Start of the whitespace in front of offset aPos.
size_t wsStart( const std::string& aBody, size_t aPos )
{
    while( aPos > 0 && std::isspace( (unsigned char) aBody[aPos - 1] ) )
        --aPos;

    return aPos;
}


/// Replace a number atom if its value changes (unchanged numbers keep their bytes).
void setNumber( std::vector<Patch>& aPatches, N aAtom, double aValue )
{
    if( !aAtom.isAtom() || aAtom.isString() )
        return;

    bool   ok = false;
    double old = ParseNumber( aAtom.text(), 0.0, &ok );

    if( ok && iu( old ) == iu( aValue ) )
        return;

    aPatches.push_back( { aAtom.begin(), aAtom.end(), num( aValue ) } );
}


void setPoint( std::vector<Patch>& aPatches, N aNode, const Pt& aPos )
{
    setNumber( aPatches, aNode.arg( 0 ), aPos.x );
    setNumber( aPatches, aNode.arg( 1 ), aPos.y );
}


/// Angle (third atom) of an "(at x y angle)" node, added when the node has none.
void setAngle( std::vector<Patch>& aPatches, N aAt, int aAngle )
{
    N a = aAt.arg( 2 );

    if( a && a.isNumber() )
    {
        if( (int) std::lround( a.number() ) != aAngle )
            aPatches.push_back( { a.begin(), a.end(), std::to_string( aAngle ) } );
    }
    else if( N y = aAt.arg( 1 ) )
    {
        aPatches.push_back( { y.end(), y.end(), " " + std::to_string( aAngle ) } );
    }
}


/// Replace a string atom if the text changes.
void setString( std::vector<Patch>& aPatches, N aAtom, const std::string& aValue )
{
    if( !aAtom || !aAtom.isAtom() || ( aAtom.isString() && std::string( aAtom.text() ) == aValue ) )
        return;

    aPatches.push_back( { aAtom.begin(), aAtom.end(), QuoteString( aValue ) } );
}


/// Remove a child node together with the whitespace in front of it.
void removeNode( std::vector<Patch>& aPatches, const ItemTree& t, N aNode )
{
    aPatches.push_back( { wsStart( t.body, aNode.begin() ), aNode.end(), std::string() } );
}


/// Move every point of an item: (at), (xy), (start), (end), (center), (mid) at any depth.
void translateNodes( N aNode, const Pt& aDelta, std::vector<Patch>& aPatches )
{
    for( N c = aNode.first(); c; c = c.next() )
    {
        if( !c.isList() )
            continue;

        std::string_view h = c.head();

        if( ( h == "at" || h == "xy" || h == "start" || h == "end" || h == "center" || h == "mid" )
            && c.arg( 0 ).isNumber() && c.arg( 1 ).isNumber() )
        {
            setPoint( aPatches, c, Pt( c.num( 0 ) + aDelta.x, c.num( 1 ) + aDelta.y ) );
        }
        else
        {
            translateNodes( c, aDelta, aPatches );
        }
    }
}


/// Horizontal justification of a text's effects: "left", "right" or "" (centred).
std::string hJustify( N aText )
{
    N eff = aText.find( "effects" );
    N just = eff ? eff.find( "justify" ) : N();

    for( N c = just ? just.arg( 0 ) : N(); c; c = c.next() )
    {
        if( c.text() == "left" || c.text() == "right" )
            return std::string( c.text() );
    }

    return std::string();
}


/// Set the horizontal justification of a text to "left", "right" or "" (centred).
void setHJustify( const ItemTree& t, N aText, const std::string& aWant, std::vector<Patch>& aPatches )
{
    N eff = aText.find( "effects" );

    if( !eff )
        return;

    if( N just = eff.find( "justify" ) )
    {
        for( N c = just.arg( 0 ); c; c = c.next() )
        {
            if( c.text() == "left" || c.text() == "right" )
            {
                if( aWant.empty() )
                {
                    // centred: drop the word (or the whole node when it was the only one)
                    bool alone = just.size() == 2;

                    if( alone )
                        removeNode( aPatches, t, just );
                    else
                        aPatches.push_back( { wsStart( t.body, c.begin() ), c.end(), std::string() } );
                }
                else if( c.text() != aWant )
                {
                    aPatches.push_back( { c.begin(), c.end(), aWant } );
                }

                return;
            }
        }

        if( !aWant.empty() )
            aPatches.push_back( { just.first().end(), just.first().end(), " " + aWant } );

        return;
    }

    if( aWant.empty() )
        return;

    // no justify yet: add one after the font, separated like it
    N           font = eff.find( "font" );
    size_t      at = font ? font.end() : eff.first().end();
    size_t      ws = font ? wsStart( t.body, font.begin() ) : at;
    std::string sep = font ? t.body.substr( ws, font.begin() - ws ) : std::string( " " );

    if( sep.empty() )
        sep = " ";

    aPatches.push_back( { at, at, sep + "(justify " + aWant + ")" } );
}


std::string headOf( const std::string& aBody )
{
    size_t i = aBody.find( '(' );

    if( i == std::string::npos )
        return std::string();

    size_t e = i + 1;

    while( e < aBody.size() && !std::isspace( (unsigned char) aBody[e] ) && aBody[e] != '(' && aBody[e] != ')' )
        ++e;

    return aBody.substr( i + 1, e - i - 1 );
}

// ---- writing new items -----------------------------------------------------------------------

/// How the file's KiCad version writes schematic items.
struct Style
{
    int         version = 0;
    bool        multiline = false;   ///< KiCad 8+: one token per line, tab indented, quoted UUIDs
    bool        strokeColor = false; ///< KiCad 6 writes a stroke colour
    bool        labelAutoplaced = false; ///< KiCad 7 marks labels "(fields_autoplaced)"
    std::string indent;              ///< indentation of top-level items
    std::string unit;                ///< one more level

    std::string in( int aLevel ) const
    {
        std::string s = indent;

        for( int i = 0; i < aLevel; ++i )
            s += unit;

        return s;
    }

    std::string uuid() const
    {
        return multiline ? "(uuid \"" + newUuid() + "\")" : "(uuid " + newUuid() + ")";
    }
};

std::string xyText( const char* aKey, const Pt& p )
{
    return std::string( "(" ) + aKey + " " + num( p.x ) + " " + num( p.y ) + ")";
}


std::string wireText( const Style& st, bool aBus, const Pt& a, const Pt& b )
{
    const std::string head = aBus ? "bus" : "wire";

    if( st.multiline )
    {
        return "(" + head + "\n" + st.in( 1 ) + "(pts\n" + st.in( 2 ) + xyText( "xy", a ) + " " + xyText( "xy", b ) + "\n"
               + st.in( 1 ) + ")\n" + st.in( 1 ) + "(stroke\n" + st.in( 2 ) + "(width 0)\n" + st.in( 2 )
               + "(type default)\n" + st.in( 1 ) + ")\n" + st.in( 1 ) + st.uuid() + "\n" + st.in( 0 ) + ")";
    }

    return "(" + head + " (pts " + xyText( "xy", a ) + " " + xyText( "xy", b ) + ")\n" + st.in( 1 )
           + "(stroke (width 0) (type default)" + ( st.strokeColor ? " (color 0 0 0 0)" : "" ) + ")\n" + st.in( 1 )
           + st.uuid() + "\n" + st.in( 0 ) + ")";
}


std::string junctionText( const Style& st, const Pt& p )
{
    if( st.multiline )
    {
        return "(junction\n" + st.in( 1 ) + xyText( "at", p ) + "\n" + st.in( 1 ) + "(diameter 0)\n" + st.in( 1 )
               + "(color 0 0 0 0)\n" + st.in( 1 ) + st.uuid() + "\n" + st.in( 0 ) + ")";
    }

    return "(junction " + xyText( "at", p ) + " (diameter 0) (color 0 0 0 0)\n" + st.in( 1 ) + st.uuid() + "\n"
           + st.in( 0 ) + ")";
}


std::string noConnectText( const Style& st, const Pt& p )
{
    if( st.multiline )
        return "(no_connect\n" + st.in( 1 ) + xyText( "at", p ) + "\n" + st.in( 1 ) + st.uuid() + "\n" + st.in( 0 ) + ")";

    return "(no_connect " + xyText( "at", p ) + " " + st.uuid() + ")";
}


std::string labelText( const Style& st, SchLabelKind aKind, const std::string& aText, const Pt& p, int aAngle,
                       double aSize )
{
    const char* head = aKind == SchLabelKind::GLOBAL         ? "global_label"
                       : aKind == SchLabelKind::HIERARCHICAL ? "hierarchical_label"
                                                             : "label";
    std::string just = aAngle == 180 || aAngle == 270 ? "right" : "left";
    std::string at = "(at " + num( p.x ) + " " + num( p.y ) + " " + std::to_string( aAngle ) + ")";
    std::string size = "(size " + num( aSize ) + " " + num( aSize ) + ")";

    if( aKind == SchLabelKind::LOCAL )
        just += " bottom";

    if( st.multiline )
    {
        std::string s = std::string( "(" ) + head + " " + QuoteString( aText ) + "\n";

        if( aKind != SchLabelKind::LOCAL )
            s += st.in( 1 ) + "(shape input)\n";

        s += st.in( 1 ) + at + "\n";

        if( aKind == SchLabelKind::GLOBAL )
            s += st.in( 1 ) + "(fields_autoplaced yes)\n";

        s += st.in( 1 ) + "(effects\n" + st.in( 2 ) + "(font\n" + st.in( 3 ) + size + "\n" + st.in( 2 ) + ")\n" + st.in( 2 )
             + "(justify " + just + ")\n" + st.in( 1 ) + ")\n" + st.in( 1 ) + st.uuid() + "\n" + st.in( 0 ) + ")";
        return s;
    }

    bool autoplaced = aKind == SchLabelKind::GLOBAL || st.labelAutoplaced;
    return std::string( "(" ) + head + " " + QuoteString( aText ) + ( aKind != SchLabelKind::LOCAL ? " (shape input)" : "" )
           + " " + at + ( autoplaced ? " (fields_autoplaced)" : "" ) + "\n" + st.in( 1 ) + "(effects (font " + size
           + ") (justify " + just + "))\n" + st.in( 1 ) + st.uuid() + "\n" + st.in( 0 ) + ")";
}

// ---- the sheet being edited ------------------------------------------------------------------

/// Items of a sheet picked by the user, sorted by kind (indices into the screen's lists).
struct Sel
{
    std::set<int> symbols, sheets, labels, junctions, noConnects, entries, texts, graphics, images, lines, sheetPins;

    bool empty() const
    {
        return symbols.empty() && sheets.empty() && labels.empty() && junctions.empty() && noConnects.empty()
               && entries.empty() && texts.empty() && graphics.empty() && images.empty() && lines.empty()
               && sheetPins.empty();
    }

    size_t count() const
    {
        return symbols.size() + sheets.size() + labels.size() + junctions.size() + noConnects.size() + entries.size()
               + texts.size() + graphics.size() + images.size() + lines.size() + sheetPins.size();
    }
};

class Ctx
{
public:
    explicit Ctx( SchEditTarget& aT ) :
            t( aT ),
            sch( aT.sch )
    {
    }

    /// Check the target and prepare; false (with a message) if the sheet cannot be edited.
    bool Init( std::string& err )
    {
        if( t.sheet < 0 || t.sheet >= (int) sch.sheets.size() )
        {
            err = Tr( "Not a schematic" );
            return false;
        }

        node = &sch.sheets[(size_t) t.sheet];

        if( node->screen < 0 || node->screen >= (int) sch.screens.size() )
        {
            err = Tr( "Not a schematic" );
            return false;
        }

        sc = &sch.screens[(size_t) node->screen];
        file = sc->file;

        if( file < 0 || file >= (int) t.doc.FileCount() || !t.doc.FileEditable( (size_t) file ) )
        {
            err = Tr( "Item not found in the file" );
            return false;
        }

        items = t.doc.Doc( (size_t) file ).LiveItems();
        style = styleFor( file, sc->version );
        return true;
    }

    /// Document item of a parsed element (-1 if unknown).
    int docItem( int aOrdinal ) const
    {
        return aOrdinal >= 0 && aOrdinal < (int) items.size() ? items[(size_t) aOrdinal] : -1;
    }

    const std::string& body( int aDocItem ) const { return t.doc.Doc( (size_t) file ).Item( (size_t) aDocItem ).body; }

    void begin( const std::string& aLabel ) { t.doc.Begin( aLabel ); }
    void commit() { t.doc.Commit(); }

    void replace( int aDocItem, const std::string& aOld, const std::vector<Patch>& aPatches, int aFile = -1 )
    {
        if( aPatches.empty() )
            return;

        std::string n = applyPatches( aOld, aPatches );

        if( n != aOld )
            t.doc.Edit( aFile < 0 ? file : aFile ).Replace( aDocItem, n );
    }

    void remove( int aDocItem ) { t.doc.Edit( file ).Remove( aDocItem ); }

    /// Insert a new item where KiCad keeps its kind: after the last item of the same kind, else
    /// in front of the closing sections (sheet and symbol instances, embedded files).
    void insert( const std::string& aBody )
    {
        const Document&   d = t.doc.Doc( (size_t) file );
        const std::string head = headOf( aBody );
        int               lastSame = -1, firstTail = -1, last = -1;

        for( int i : d.LiveItems() )
        {
            std::string h = headOf( d.Item( (size_t) i ).body );

            if( firstTail < 0
                && ( h == "sheet_instances" || h == "symbol_instances" || h == "embedded_fonts" || h == "embedded_files" ) )
            {
                firstTail = i;
            }

            if( h == head && firstTail < 0 )
                lastSame = i;

            last = i;
        }

        const std::string ws = "\n" + style.indent;
        std::vector<int>  live = d.LiveItems();
        Document&         e = t.doc.Edit( file );

        if( lastSame >= 0 )
        {
            // after lastSame = in front of the item that follows it
            auto it = std::find( live.begin(), live.end(), lastSame );

            if( it + 1 != live.end() )
                e.InsertBefore( *( it + 1 ), aBody, ws );
            else
                e.Append( aBody, ws );
        }
        else if( firstTail >= 0 )
        {
            e.InsertBefore( firstTail, aBody, ws );
        }
        else
        {
            e.Append( aBody, last >= 0 ? ws : "\n" + style.indent );
        }
    }

    std::string shownRef( int aSymbol ) const { return SchematicShownReference( sch, *node, sc->symbols[(size_t) aSymbol] ); }

    /// Unit of a symbol on this sheet (pins of other units are not there).
    int unitOf( int aSymbol ) const { return sch.Unit( *node, sc->symbols[(size_t) aSymbol] ); }

    SchEditTarget&     t;
    const Schematic&   sch;
    const SheetNode*   node = nullptr;
    const SchScreen*   sc = nullptr;
    int                file = -1;
    std::vector<int>   items;
    Style              style;

private:
    Style styleFor( int aFile, int aVersion ) const
    {
        Style st;
        st.version = aVersion;
        st.multiline = aVersion >= 20231120;
        st.strokeColor = aVersion <= 20211123;
        st.labelAutoplaced = aVersion > 20211123 && aVersion < 20231120;
        st.unit = st.multiline ? "\t" : "  ";
        st.indent = st.unit;

        // indentation of the file's own items
        const Document& d = t.doc.Doc( (size_t) aFile );

        for( int i : d.LiveItems() )
        {
            const std::string& ws = d.Item( (size_t) i ).ws;
            size_t             nl = ws.rfind( '\n' );

            if( nl != std::string::npos )
            {
                std::string ind = ws.substr( nl + 1 );

                if( ind.find_first_not_of( " \t" ) == std::string::npos )
                {
                    st.indent = ind;

                    if( !ind.empty() )
                        st.unit = ind[0] == '\t' ? "\t" : "  ";
                }

                break;
            }
        }

        return st;
    }
};

bool checkIndex( int i, size_t n, std::string& err )
{
    if( i >= 0 && i < (int) n )
        return true;

    err = Tr( "Invalid item" );
    return false;
}


int pinOwner( const Ctx& c, int aFlatPin )
{
    std::vector<int> base = SchematicPinBase( c.sch, *c.sc );

    for( size_t s = 0; s + 1 < base.size(); ++s )
    {
        if( aFlatPin >= base[s] && aFlatPin < base[s + 1] )
            return (int) s;
    }

    return -1;
}


bool sheetPinRef( const SchScreen& sc, int aFlat, int& aSheet, int& aPin )
{
    if( aFlat < 0 )
        return false;

    for( size_t s = 0; s < sc.sheets.size(); ++s )
    {
        if( aFlat < (int) sc.sheets[s].pins.size() )
        {
            aSheet = (int) s;
            aPin = aFlat;
            return true;
        }

        aFlat -= (int) sc.sheets[s].pins.size();
    }

    return false;
}


/// Sort picked items into a selection. A pin stands for its symbol (and a sheet pin for its
/// sheet) when aPinIsOwner; otherwise a sheet pin is an item of its own and a symbol pin an
/// error.
bool resolve( const Ctx& c, const std::vector<SchItemRef>& aItems, Sel& sel, bool aPinIsOwner, std::string& err )
{
    const SchScreen& sc = *c.sc;

    for( const SchItemRef& r : aItems )
    {
        const int i = r.index;

        switch( r.type )
        {
        case ItemType::SCH_SYMBOL:
            if( !checkIndex( i, sc.symbols.size(), err ) )
                return false;

            sel.symbols.insert( i );
            break;

        case ItemType::SCH_PIN:
        {
            if( !aPinIsOwner )
            {
                err = Tr( "A pin cannot be deleted on its own; delete the symbol instead" );
                return false;
            }

            const int s = pinOwner( c, i );

            if( !checkIndex( s, sc.symbols.size(), err ) )
                return false;

            sel.symbols.insert( s );
            break;
        }

        case ItemType::SCH_WIRE:
            if( !checkIndex( i, sc.lines.size(), err ) )
                return false;

            sel.lines.insert( i );
            break;

        case ItemType::SCH_JUNCTION:
            if( !checkIndex( i, sc.junctions.size(), err ) )
                return false;

            sel.junctions.insert( i );
            break;

        case ItemType::SCH_LABEL:
            if( !checkIndex( i, sc.labels.size(), err ) )
                return false;

            sel.labels.insert( i );
            break;

        case ItemType::SCH_SHEET:
            if( !checkIndex( i, sc.sheets.size(), err ) )
                return false;

            sel.sheets.insert( i );
            break;

        case ItemType::SCH_SHEET_PIN:
        {
            int sh = -1, pin = -1;

            if( !sheetPinRef( sc, i, sh, pin ) )
                return checkIndex( -1, 0, err );

            if( aPinIsOwner )
                sel.sheets.insert( sh );
            else
                sel.sheetPins.insert( i );

            break;
        }

        case ItemType::SCH_NOTE:
        {
            size_t n = i < 0 ? SIZE_MAX : (size_t) i;

            if( n < sc.texts.size() )
            {
                sel.texts.insert( (int) n );
                break;
            }

            n -= sc.texts.size();

            if( n < sc.graphics.size() )
            {
                sel.graphics.insert( (int) n );
                break;
            }

            n -= sc.graphics.size();

            if( n < sc.images.size() )
            {
                sel.images.insert( (int) n );
                break;
            }

            n -= sc.images.size();

            if( n < sc.noConnects.size() )
            {
                sel.noConnects.insert( (int) n );
                break;
            }

            n -= sc.noConnects.size();

            if( n < sc.busEntries.size() )
            {
                sel.entries.insert( (int) n );
                break;
            }

            return checkIndex( -1, 0, err );
        }

        default:
            err = Tr( "Invalid item" );
            return false;
        }
    }

    // a wire with several points (and a table) is one file item: take all of it
    std::set<int> lineItems, graphicItems;

    for( int i : sel.lines )
        lineItems.insert( sc.lines[(size_t) i].item );

    for( int i : sel.graphics )
        graphicItems.insert( sc.graphics[(size_t) i].item );

    for( size_t i = 0; i < sc.lines.size(); ++i )
    {
        if( lineItems.count( sc.lines[i].item ) )
            sel.lines.insert( (int) i );
    }

    for( size_t i = 0; i < sc.graphics.size(); ++i )
    {
        if( graphicItems.count( sc.graphics[i].item ) )
            sel.graphics.insert( (int) i );
    }

    return true;
}


/// Connection points of the pins a symbol has on this sheet.
std::vector<Pt> pinTips( const Ctx& c, int aSymbol )
{
    std::vector<Pt>  out;
    const SchSymbol& s = c.sc->symbols[(size_t) aSymbol];
    const LibSymbol* lib = c.sch.Lib( *c.sc, s );

    if( !lib )
        return out;

    const int unit = c.unitOf( aSymbol );

    for( const LibPin& pin : lib->pins )
    {
        if( pin.unit != 0 && unit != 0 && pin.unit != unit )
            continue;

        if( lib->bodyStyleCount > 1 && pin.bodyStyle != 0 && pin.bodyStyle != s.bodyStyle )
            continue;

        out.push_back( roundIU( s.pos + s.transform.apply( pin.pos ) ) );
    }

    return out;
}


bool isBusLabel( const std::string& aText )
{
    std::vector<std::string> m = BusMembers( aText );
    return !m.empty() && !( m.size() == 1 && m[0] == aText );
}

// ---- connection model ------------------------------------------------------------------------

struct GSeg
{
    Pt   a, b;
    Pt   a0, b0;          ///< as in the file
    bool bus = false;
    int  line = -1;       ///< SchScreen::lines index, -1 = new
    int  item = -1;       ///< document item, -1 = new
    bool multi = false;   ///< part of a wire item with more than two points
    bool dead = false;
};

struct GJunction
{
    Pt   p, p0;
    int  index = -1; ///< SchScreen::junctions index, -1 = new
    int  item = -1;  ///< document item, -1 = new
    bool keep = false; ///< placed or moved by the user: not removed here
    bool dead = false;
};

struct GAnchor
{
    enum Kind { PIN, SHEET_PIN, LABEL, BUS_LABEL, PORT_LABEL, ENTRY, NO_CONNECT };

    Pt   p;
    Kind kind;
    int  owner = -1; ///< symbol, sheet, label, bus entry or no-connect index
};

struct Geo
{
    std::vector<GSeg>      segs;
    std::vector<GJunction> juncs;
    std::vector<GAnchor>   anchors;
};

bool alive( const GSeg& s )
{
    return !s.dead && !same( s.a, s.b );
}


Geo buildGeo( const Ctx& c )
{
    Geo              g;
    const SchScreen& sc = *c.sc;
    std::map<int, int> perItem;

    for( const SchLine& l : sc.lines )
        perItem[l.item]++;

    for( size_t i = 0; i < sc.lines.size(); ++i )
    {
        const SchLine& l = sc.lines[i];

        if( l.kind == SchLine::NOTES )
            continue;

        GSeg s;
        s.a = s.a0 = roundIU( l.a );
        s.b = s.b0 = roundIU( l.b );
        s.bus = l.kind == SchLine::BUS;
        s.line = (int) i;
        s.item = c.docItem( l.item );
        s.multi = perItem[l.item] > 1;
        g.segs.push_back( s );
    }

    for( size_t i = 0; i < sc.junctions.size(); ++i )
    {
        GJunction j;
        j.p = j.p0 = roundIU( sc.junctions[i].pos );
        j.index = (int) i;
        j.item = c.docItem( sc.junctions[i].item );
        g.juncs.push_back( j );
    }

    for( size_t s = 0; s < sc.symbols.size(); ++s )
    {
        for( const Pt& p : pinTips( c, (int) s ) )
            g.anchors.push_back( { p, GAnchor::PIN, (int) s } );
    }

    for( size_t s = 0; s < sc.sheets.size(); ++s )
    {
        for( const SchSheetPin& pin : sc.sheets[s].pins )
            g.anchors.push_back( { roundIU( pin.pos ), GAnchor::SHEET_PIN, (int) s } );
    }

    for( size_t i = 0; i < sc.labels.size(); ++i )
    {
        const SchLabel& L = sc.labels[i];

        if( L.kind == SchLabel::DIRECTIVE )
            continue;

        GAnchor::Kind k = L.kind != SchLabel::LOCAL ? GAnchor::PORT_LABEL
                          : isBusLabel( L.text ) ? GAnchor::BUS_LABEL
                                                 : GAnchor::LABEL;
        g.anchors.push_back( { roundIU( L.pos ), k, (int) i } );
    }

    for( size_t i = 0; i < sc.busEntries.size(); ++i )
    {
        const SchBusEntry& e = sc.busEntries[i];
        g.anchors.push_back( { roundIU( e.pos ), GAnchor::ENTRY, (int) i } );
        g.anchors.push_back( { roundIU( e.pos + e.size ), GAnchor::ENTRY, (int) i } );
    }

    for( size_t i = 0; i < sc.noConnects.size(); ++i )
        g.anchors.push_back( { roundIU( sc.noConnects[i].pos ), GAnchor::NO_CONNECT, (int) i } );

    return g;
}


/// KiCad's rule (JUNCTION_HELPERS::AnalyzePoint): a junction dot belongs where items leave a
/// point in three or more directions on the wire layer (or on the bus layer). Each symbol and
/// sheet with a pin there, and each bus entry, counts as a direction of its own; a wire passing
/// through counts twice when something ends on it there.
bool junctionNeeded( const Geo& g, const Pt& p )
{
    std::set<int>            exits[2];
    bool                     brk[2] = { false, false };
    std::vector<const GSeg*> mids[2];
    int                      unique = 100000, entryBusAngles = 0, busEnds = 0;
    bool                     hasEntry = false;
    std::set<std::pair<int, int>> owners; // (kind, owner) of pins and sheet pins counted

    for( const GSeg& s : g.segs )
    {
        if( !alive( s ) )
            continue;

        const int L = s.bus ? 1 : 0;

        if( same( p, s.a ) || same( p, s.b ) )
        {
            exits[L].insert( dirKey( p, same( p, s.a ) ? s.b : s.a ) );
            brk[L] = true;
            busEnds += L;
        }
        else if( inside( p, s.a, s.b ) )
        {
            mids[L].push_back( &s );
        }
    }

    for( const GAnchor& a : g.anchors )
    {
        if( !same( a.p, p ) )
            continue;

        switch( a.kind )
        {
        case GAnchor::PIN:
        case GAnchor::SHEET_PIN:
            if( owners.insert( { (int) a.kind, a.owner } ).second )
                exits[0].insert( unique++ );

            brk[0] = true;
            break;

        case GAnchor::LABEL:
        case GAnchor::PORT_LABEL: brk[0] = true; break;
        case GAnchor::BUS_LABEL: brk[1] = true; break;

        case GAnchor::ENTRY:
            exits[1].insert( unique++ );
            exits[0].insert( unique++ );
            brk[0] = brk[1] = true;
            ++entryBusAngles;
            hasEntry = true;
            break;

        case GAnchor::NO_CONNECT: break;
        }
    }

    for( int L = 0; L < 2; ++L )
    {
        if( !brk[L] )
            continue;

        for( const GSeg* s : mids[L] )
        {
            exits[L].insert( dirKey( p, s->a ) );
            exits[L].insert( dirKey( p, s->b ) );
        }
    }

    if( exits[0].size() < 3 && exits[1].size() < 3 )
        return false;

    if( !hasEntry )
        return true;

    bool toWires = exits[0].size() > 2 && exits[1].size() == 1;
    bool toBuses = (int) exits[1].size() - entryBusAngles >= 3 && busEnds >= 1;
    return toWires || toBuses;
}


GJunction* junctionAt( Geo& g, const Pt& p )
{
    for( GJunction& j : g.juncs )
    {
        if( !j.dead && same( j.p, p ) )
            return &j;
    }

    return nullptr;
}


/// Split the wires passing through p (KiCad breaks wires at junctions).
void splitAt( Geo& g, const Pt& p )
{
    const size_t n = g.segs.size();

    for( size_t i = 0; i < n; ++i )
    {
        if( !alive( g.segs[i] ) || g.segs[i].multi || !inside( p, g.segs[i].a, g.segs[i].b ) )
            continue;

        GSeg rest = g.segs[i];
        rest.line = -1;
        rest.item = -1;
        rest.a = p;
        rest.a0 = rest.b0 = Pt();
        g.segs[i].b = p;
        g.segs.push_back( rest );
    }
}


void addJunction( Geo& g, const Pt& p, bool aKeep )
{
    GJunction j;
    j.p = p;
    j.keep = aKeep;
    g.juncs.push_back( j );
    splitAt( g, p );
}


/// Junctions at the points an edit touched: add the ones that became necessary, drop the ones
/// that became needless, and split the wires running through a junction (KiCad breaks them;
/// KiCad 7 does not join a wire to a junction in its middle). Other points keep what the file
/// has.
void fixJunctions( Geo& g, std::vector<Pt> aPoints, bool aAdd, bool aRemove )
{
    std::sort( aPoints.begin(), aPoints.end(), []( const Pt& a, const Pt& b ) { return key( a ) < key( b ); } );
    aPoints.erase( std::unique( aPoints.begin(), aPoints.end(), []( const Pt& a, const Pt& b ) { return same( a, b ); } ),
                   aPoints.end() );

    for( const Pt& p : aPoints )
    {
        const bool need = junctionNeeded( g, p );
        GJunction* j = junctionAt( g, p );

        if( need && !j && aAdd )
            addJunction( g, p, false );
        else if( !need && j && !j->keep && aRemove )
            j->dead = true;
        else if( j )
            splitAt( g, p );
    }
}


/// A part dropped on a wire interrupts it: where exactly two of its pins are on one wire, the
/// piece between them goes (as KiCad does).
void cutBetweenPins( Geo& g, const std::vector<Pt>& aPins )
{
    const size_t n = g.segs.size();

    for( size_t i = 0; i < n; ++i )
    {
        if( !alive( g.segs[i] ) || g.segs[i].multi || g.segs[i].bus )
            continue;

        const Pt        a = g.segs[i].a, b = g.segs[i].b;
        std::vector<Pt> on;

        for( const Pt& p : aPins )
        {
            const bool hit = same( p, a ) || same( p, b ) || inside( p, a, b );
            const bool seen = std::any_of( on.begin(), on.end(), [&]( const Pt& q ) { return same( p, q ); } );

            if( hit && !seen )
                on.push_back( p );
        }

        if( on.size() != 2 )
            continue;

        if( dist( a, on[1] ) < dist( a, on[0] ) )
            std::swap( on[0], on[1] );

        // what is left: a .. first pin and second pin .. b
        GSeg rest = g.segs[i];
        rest.line = -1;
        rest.item = -1;
        rest.a = on[1];
        rest.a0 = rest.b0 = Pt();

        if( same( a, on[0] ) )
        {
            g.segs[i].a = on[1];

            if( same( on[1], b ) )
                g.segs[i].dead = true;
        }
        else
        {
            g.segs[i].b = on[0];

            if( !same( on[1], b ) )
                g.segs.push_back( rest );
        }
    }
}


/// Connection points of the sheet (pins, sheet pins, labels, entries, junctions, wire ends).
std::vector<Pt> connectionPoints( const Geo& g )
{
    std::vector<Pt> out;

    for( const GAnchor& a : g.anchors )
        out.push_back( a.p );

    for( const GJunction& j : g.juncs )
    {
        if( !j.dead )
            out.push_back( j.p );
    }

    for( const GSeg& s : g.segs )
    {
        if( alive( s ) )
        {
            out.push_back( s.a );
            out.push_back( s.b );
        }
    }

    return out;
}


/// The points of the sheet lying inside segment a-b (KiCad SCH_SCREEN::GetNeededJunctions
/// checks them when a wire is added or moved).
void pointsOn( const Geo& g, const Pt& a, const Pt& b, std::vector<Pt>& aOut )
{
    for( const Pt& p : connectionPoints( g ) )
    {
        if( inside( p, a, b ) )
            aOut.push_back( p );
    }
}


/// Set the points of a wire item (the xy nodes of its segments).
void writeWireItem( Ctx& c, int aItem, const std::map<int, Pt>& aPoints )
{
    ItemTree       tree( c.body( aItem ) );
    N              pts = tree.root.find( "pts" );
    std::vector<N> xys;

    for( N x = pts ? pts.first() : N(); x; x = x.next() )
    {
        if( x.isList() && x.head() == "xy" )
            xys.push_back( x );
    }

    std::vector<Patch> p;

    for( const auto& [index, pos] : aPoints )
    {
        if( index >= 0 && index < (int) xys.size() )
            setPoint( p, xys[(size_t) index], pos );
    }

    c.replace( aItem, tree.body, p );
}


/// Write the planned wires and junctions: changed items are patched, the rest is removed or
/// inserted.
void writeGeo( Ctx& c, const Geo& g )
{
    // wire items: new point positions per item, or removal
    std::map<int, std::map<int, Pt>> points;
    std::map<int, bool>              anyAlive;

    for( const GSeg& s : g.segs )
    {
        if( s.item < 0 )
            continue;

        bool live = s.multi ? !s.dead : alive( s );
        anyAlive[s.item] = anyAlive[s.item] || live;

        if( !live )
            continue;

        const int first = c.sc->lines[(size_t) s.line].point;

        if( !same( s.a, s.a0 ) )
            points[s.item][first] = s.a;

        if( !same( s.b, s.b0 ) )
            points[s.item][first + 1] = s.b;
    }

    for( const auto& [item, live] : anyAlive )
    {
        if( !live )
            c.remove( item );
        else if( points.count( item ) )
            writeWireItem( c, item, points[item] );
    }

    for( const GSeg& s : g.segs )
    {
        if( s.item == -1 && alive( s ) )
            c.insert( wireText( c.style, s.bus, s.a, s.b ) );
    }

    for( const GJunction& j : g.juncs )
    {
        if( j.item >= 0 && j.dead )
        {
            c.remove( j.item );
        }
        else if( j.item >= 0 && !same( j.p, j.p0 ) )
        {
            ItemTree           tree( c.body( j.item ) );
            std::vector<Patch> p;

            if( N at = tree.root.find( "at" ) )
                setPoint( p, at, j.p );

            c.replace( j.item, tree.body, p );
        }
        else if( j.item == -1 && !j.dead )
        {
            c.insert( junctionText( c.style, j.p ) );
        }
    }
}


/// Translate a whole file item.
void translateItem( Ctx& c, int aOrdinal, const Pt& aDelta, std::set<int>& aDone )
{
    const int di = c.docItem( aOrdinal );

    if( di < 0 || !aDone.insert( di ).second )
        return;

    ItemTree           tree( c.body( di ) );
    std::vector<Patch> p;
    translateNodes( tree.root, aDelta, p );
    c.replace( di, tree.body, p );
}

// ---- symbol orientation (KiCad SCH_SYMBOL::SetOrientation / GetOrientation) ------------------

/// KiCad composes an incremental transform after the current one: new = temp * old.
SymTransform compose( const SymTransform& m, const SymTransform& t )
{
    SymTransform r;
    r.x1 = m.x1 * t.x1 + m.x2 * t.y1;
    r.y1 = m.y1 * t.x1 + m.y2 * t.y1;
    r.x2 = m.x1 * t.x2 + m.x2 * t.y2;
    r.y2 = m.y1 * t.x2 + m.y2 * t.y2;
    return r;
}


bool sameTransform( const SymTransform& a, const SymTransform& b )
{
    return a.x1 == b.x1 && a.y1 == b.y1 && a.x2 == b.x2 && a.y2 == b.y2;
}


const SymTransform T_ID { 1, 0, 0, 1 };
const SymTransform T_CCW { 0, 1, -1, 0 };
const SymTransform T_CW { 0, -1, 1, 0 };
const SymTransform T_MX { 1, 0, 0, -1 };
const SymTransform T_MY { -1, 0, 0, 1 };

/// The angle and mirror KiCad writes for a transform (first match in GetOrientation's order).
void orientationOf( const SymTransform& aT, int& aAngle, char& aMirror )
{
    const SymTransform o90 = compose( T_ID, T_CCW ), o180 = compose( o90, T_CCW ), o270 = compose( T_ID, T_CW );
    const struct
    {
        SymTransform t;
        int          angle;
        char         mirror;
    } order[] = { { T_ID, 0, 0 },
                  { o90, 90, 0 },
                  { o180, 180, 0 },
                  { o270, 270, 0 },
                  { compose( T_ID, T_MX ), 0, 'x' },
                  { compose( o90, T_MX ), 90, 'x' },
                  { compose( o270, T_MX ), 270, 'x' },
                  { compose( T_ID, T_MY ), 0, 'y' },
                  { compose( o90, T_MY ), 90, 'y' },
                  { compose( o180, T_MY ), 180, 'y' },
                  { compose( o270, T_MY ), 270, 'y' } };

    for( const auto& o : order )
    {
        if( sameTransform( o.t, aT ) )
        {
            aAngle = o.angle;
            aMirror = o.mirror;
            return;
        }
    }

    aAngle = 0;
    aMirror = 0;
}


/// Rotate or mirror a placed symbol about its anchor (KiCad SCH_SYMBOL::SetOrientation). Field
/// positions are stored as drawn, so they turn with the symbol (KiCad keeps them fixed in the
/// symbol's frame); their angles and justification stay.
/// aNewPos, when given, also moves the symbol's anchor (group edits rotate about the selection
/// centre, not the item's own anchor).
void transformSymbol( Ctx& c, int aSymbol, const SymTransform& aTemp, bool aClearAutoplaced,
                      const Pt* aNewPos = nullptr )
{
    const SchSymbol& s = c.sc->symbols[(size_t) aSymbol];
    const int        di = c.docItem( s.item );
    ItemTree         tree( c.body( di ) );
    N                at = tree.root.find( "at" );

    if( !at )
        return;

    const SymTransform& T = s.transform;
    const SymTransform  T2 = compose( T, aTemp );
    const SymTransform  inv { T.x1, T.x2, T.y1, T.y2 }; // orthogonal: inverse = transpose
    const Pt            oldPos = roundIU( s.pos );
    const Pt            newPos = aNewPos ? *aNewPos : oldPos;
    int                 angle = 0;
    char                mirror = 0;
    orientationOf( T2, angle, mirror );

    std::vector<Patch> p;
    setPoint( p, at, newPos );
    setAngle( p, at, angle );
    N mir = tree.root.find( "mirror" );

    if( !mirror && mir )
    {
        removeNode( p, tree, mir );
    }
    else if( mirror && mir )
    {
        N tok = mir.arg( 0 );

        if( !tok || tok.text() != std::string( 1, mirror ) || mir.size() != 2 )
            p.push_back( { mir.begin(), mir.end(), std::string( "(mirror " ) + mirror + ")" } );
    }
    else if( mirror )
    {
        size_t      ws = wsStart( tree.body, at.begin() );
        std::string sep = tree.body.substr( ws, at.begin() - ws );
        p.push_back( { at.end(), at.end(), ( sep.empty() ? std::string( " " ) : sep ) + "(mirror " + mirror + ")" } );
    }

    if( aClearAutoplaced )
    {
        if( N fa = tree.root.find( "fields_autoplaced" ) )
            removeNode( p, tree, fa );
    }

    tree.root.each( "property",
                    [&]( N prop )
                    {
                        N fat = prop.find( "at" );

                        if( !fat )
                            return;

                        Pt rel = inv.apply( roundIU( Pt( fat.num( 0 ), fat.num( 1 ) ) ) - oldPos );
                        setPoint( p, fat, newPos + T2.apply( rel ) );
                    } );

    c.replace( di, tree.body, p );
}


/// The same symbol with another transform (pins only matter here).
std::vector<Pt> transformedTips( const Ctx& c, int aSymbol, const SymTransform& aT, const Pt* aNewPos = nullptr )
{
    SchSymbol s = c.sc->symbols[(size_t) aSymbol];
    s.transform = aT;

    if( aNewPos )
        s.pos = *aNewPos;

    std::vector<Pt>  out;
    const LibSymbol* lib = c.sch.Lib( *c.sc, s );

    if( !lib )
        return out;

    const int unit = c.unitOf( aSymbol );

    for( const LibPin& pin : lib->pins )
    {
        if( pin.unit != 0 && unit != 0 && pin.unit != unit )
            continue;

        if( lib->bodyStyleCount > 1 && pin.bodyStyle != 0 && pin.bodyStyle != s.bodyStyle )
            continue;

        out.push_back( roundIU( s.pos + aT.apply( pin.pos ) ) );
    }

    return out;
}

// ---- labels ----------------------------------------------------------------------------------

int spinAngle( Spin s )
{
    return s == Spin::UP ? 90 : s == Spin::LEFT ? 180 : s == Spin::BOTTOM ? 270 : 0;
}


bool isVerticalAngle( double aAngle )
{
    return ( (int) std::lround( aAngle ) % 180 + 180 ) % 180 == 90;
}


/// Give a label a new spin (angle and justification as KiCad writes them) and move or turn its
/// fields with aField.
template <typename F>
void respinLabel( Ctx& c, int aLabel, Spin aSpin, F&& aField )
{
    const SchLabel& L = c.sc->labels[(size_t) aLabel];
    const int       di = c.docItem( L.item );
    ItemTree        tree( c.body( di ) );
    std::vector<Patch> p;

    if( N at = tree.root.find( "at" ) )
        setAngle( p, at, spinAngle( aSpin ) );

    setHJustify( tree, tree.root, aSpin == Spin::LEFT || aSpin == Spin::BOTTOM ? "right" : "left", p );

    tree.root.each( "property", [&]( N prop ) { aField( tree, prop, p ); } );
    c.replace( di, tree.body, p );
}


// ---- references ------------------------------------------------------------------------------

/// Live item of a file with the given head ("symbol_instances"), -1 if none.
int findItem( const SchDocument& aDoc, int aFile, const char* aHead )
{
    const Document& d = aDoc.Doc( (size_t) aFile );

    for( int i : d.LiveItems() )
    {
        if( headOf( d.Item( (size_t) i ).body ) == aHead )
            return i;
    }

    return -1;
}


struct RefPatch
{
    std::string p7;
    std::string p6;
    std::string value;
};

/// Patch a symbol item's Reference property and matching (instances ...) entries.
void patchSymbolReferences( const ItemTree& aTree, const std::vector<RefPatch>& aChanges, bool aFallbackSingle,
                            std::vector<Patch>& aPatches )
{
    if( aChanges.empty() )
        return;

    N prop;

    aTree.root.each( "property",
                     [&]( N p )
                     {
                         if( !prop && p.str( 0 ) == "Reference" )
                             prop = p;
                     } );

    if( prop )
        setString( aPatches, prop.arg( 1 ), aChanges.front().value );

    std::vector<N> paths;

    if( N inst = aTree.root.find( "instances" ) )
    {
        inst.each( "project", [&]( N proj ) { proj.each( "path", [&]( N path ) { paths.push_back( path ); } ); } );
    }

    for( const RefPatch& ch : aChanges )
    {
        bool found = false;

        for( N path : paths )
        {
            std::string_view v = path.str( 0 );

            if( v == ch.p7 || v == ch.p6 || ( ch.p6.empty() && v == "/" ) )
            {
                if( N r = path.find( "reference" ) )
                {
                    setString( aPatches, r.arg( 0 ), ch.value );
                    found = true;
                }
            }
        }

        if( !found && aFallbackSingle && paths.size() == 1 )
        {
            if( N r = paths[0].find( "reference" ) )
                setString( aPatches, r.arg( 0 ), ch.value );
        }
    }
}


/// Patch per-instance fields in a KiCad 6 root file's (symbol_instances ...) section.
void patchLegacySymbolInstances( Ctx& c, const char* aToken, const std::map<std::string, std::string>& aValues,
                                 bool aOverwriteEmpty )
{
    if( aValues.empty() || c.sch.screens.empty() )
        return;

    const int rootFile = c.sch.screens[0].file;

    if( rootFile < 0 || !c.t.doc.FileEditable( (size_t) rootFile ) )
        return;

    const int si = findItem( c.t.doc, rootFile, "symbol_instances" );

    if( si < 0 )
        return;

    ItemTree           rt( c.t.doc.Doc( (size_t) rootFile ).Item( (size_t) si ).body );
    std::vector<Patch> rp;

    rt.root.each( "path",
                  [&]( N path )
                  {
                      auto it = aValues.find( std::string( path.str( 0 ) ) );

                      if( it == aValues.end() )
                          return;

                      if( N v = path.find( aToken ) )
                      {
                          if( aOverwriteEmpty || !v.str( 0 ).empty() )
                              setString( rp, v.arg( 0 ), it->second );
                      }
                  } );

    c.replace( si, rt.body, rp, rootFile );
}


/// Split a reference into its prefix (without trailing digits and '?') and number (-1 if unannotated).
void splitReference( const std::string& aRef, std::string& aPrefix, long& aNumber )
{
    size_t end = aRef.size();

    while( end > 0 && ( std::isdigit( (unsigned char) aRef[end - 1] ) || aRef[end - 1] == '?' ) )
        --end;

    aPrefix = aRef.substr( 0, end );
    const std::string tail = aRef.substr( end );
    aNumber = -1;

    if( !tail.empty() && tail.size() < 10 && tail.find_first_not_of( "0123456789" ) == std::string::npos )
        aNumber = std::stol( tail );
}


/// Format a reference from its prefix and number; power symbols get a leading zero ("#PWR01").
std::string formatReference( const std::string& aPrefix, long aNumber )
{
    return aPrefix + ( !aPrefix.empty() && aPrefix[0] == '#' ? "0" : "" ) + std::to_string( aNumber );
}


/// Allocate the lowest free number >= 1 not in aUsed and mark it taken.
long nextFreeNumber( std::set<long>& aUsed )
{
    long n = 1;

    while( aUsed.count( n ) )
        ++n;

    aUsed.insert( n );
    return n;
}


/// Value field of a symbol on a sheet instance (empty if absent).
std::string symbolValue( const Schematic& aSch, const SheetNode& aNode, const SchSymbol& aSym )
{
    for( const SchField& f : aSym.fields )
    {
        if( f.name == "Value" )
            return aSch.FieldValue( aNode, aSym, f );
    }

    return std::string();
}


/// Canonical library id of a symbol for multi-unit grouping: uses (lib_id ...) instead of the
/// sheet-local (lib_name ...) copy name, and strips a matching "_N" copy suffix from (lib_id ...).
std::string canonicalLibId( const SchDocument& aDoc, const SchScreen& aScreen, const SchSymbol& aSym,
                            const std::vector<int>& aLive )
{
    if( aScreen.file < 0 || aScreen.file >= (int) aDoc.FileCount() || !aDoc.FileEditable( (size_t) aScreen.file )
        || aSym.item < 0 || aSym.item >= (int) aLive.size() )
    {
        return aSym.libId;
    }

    const int di = aLive[(size_t) aSym.item];
    ItemTree  tree( aDoc.Doc( (size_t) aScreen.file ).Item( (size_t) di ).body );
    N         idNode = tree.root.find( "lib_id" );

    if( !idNode )
        return aSym.libId;

    std::string libId( idNode.str( 0 ) );
    N           nameNode = tree.root.find( "lib_name" );

    if( !nameNode )
        return libId;

    const std::string libName( nameNode.str( 0 ) );
    const size_t      colon = libId.find( ':' );
    const std::string part = colon == std::string::npos ? libId : libId.substr( colon + 1 );

    if( part == libName )
    {
        size_t under = libId.rfind( '_' );

        if( under != std::string::npos && under + 1 < libId.size()
            && libId.find_first_not_of( "0123456789", under + 1 ) == std::string::npos )
        {
            libId.resize( under );
        }
    }

    return libId;
}


std::string describe( const Ctx& c, const Sel& sel )
{
    if( sel.count() != 1 )
        return std::string();

    if( !sel.symbols.empty() )
        return c.shownRef( *sel.symbols.begin() );

    if( !sel.labels.empty() )
        return c.sc->labels[(size_t) *sel.labels.begin()].text;

    if( !sel.sheets.empty() )
        return c.sc->sheets[(size_t) *sel.sheets.begin()].name;

    if( !sel.lines.empty() )
        return Tr( "Wire" );

    if( !sel.junctions.empty() )
        return Tr( "Junction" );

    if( !sel.noConnects.empty() )
        return Tr( "No-connect flag" );

    if( !sel.entries.empty() )
        return Tr( "Bus entry" );

    if( !sel.texts.empty() )
        return Tr( "Text" );

    if( !sel.images.empty() )
        return Tr( "Image" );

    return Tr( "Graphic" );
}


template <typename F>
bool runEdit( SchEditTarget& t, std::string& err, F&& aBody )
{
    try
    {
        if( !aBody() )
        {
            t.doc.Cancel();
            return false;
        }
    }
    catch( const std::exception& e )
    {
        t.doc.Cancel();
        err = TrF( "Edit error: {0}", { e.what() } );
        return false;
    }

    return true;
}

} // anonymous namespace


// ================================================================================================
// Edits
// ================================================================================================

namespace
{

/// Move the free end of wire i from aOld to aNew; a horizontal or vertical wire that would turn
/// slanted gets a bend (the part at the fixed end keeps its direction; the other way round if
/// that one would touch something; slanted if both would). Returns the bend points.
void dragEnd( Geo& g, size_t i, bool aEndA, const Pt& aNew, std::vector<Pt>& aBends )
{
    GSeg&    s = g.segs[i];
    const Pt F = aEndA ? s.b : s.a;
    const Pt M = aEndA ? s.a : s.b;
    const bool zero = same( F, M ); // a new wire: it may start either way
    const bool h = zero || horizontal( F, M ), v = zero || vertical( F, M );

    auto set = [&]( const Pt& aEnd )
    {
        if( aEndA )
            g.segs[i].a = aEnd;
        else
            g.segs[i].b = aEnd;
    };

    if( s.multi || ( !h && !v ) || ( h && iu( aNew.y ) == iu( F.y ) ) || ( v && iu( aNew.x ) == iu( F.x ) ) )
    {
        set( aNew );
        return;
    }

    // a bend at E: F-E keeps the wire's direction (option A) or turns at F (option B)
    const Pt candidates[2] = { h ? Pt( aNew.x, F.y ) : Pt( F.x, aNew.y ), h ? Pt( F.x, aNew.y ) : Pt( aNew.x, F.y ) };

    // would the new pieces touch anything that is not theirs?
    auto touches = [&]( const Pt& E )
    {
        std::vector<Pt> mine = { F, aNew, M };

        auto own = [&]( const Pt& q )
        {
            return std::any_of( mine.begin(), mine.end(), [&]( const Pt& m ) { return same( m, q ); } );
        };

        std::vector<Pt> foreign;

        for( size_t k = 0; k < g.segs.size(); ++k )
        {
            if( k != i && alive( g.segs[k] ) )
            {
                foreign.push_back( g.segs[k].a );
                foreign.push_back( g.segs[k].b );

                if( !same( E, F ) && !same( E, aNew ) && ( same( E, g.segs[k].a ) || same( E, g.segs[k].b )
                                                           || inside( E, g.segs[k].a, g.segs[k].b ) ) )
                {
                    return true;
                }
            }
        }

        for( const GAnchor& a : g.anchors )
            foreign.push_back( a.p );

        for( const GJunction& j : g.juncs )
        {
            if( !j.dead )
                foreign.push_back( j.p );
        }

        for( const Pt& q : foreign )
        {
            if( own( q ) )
                continue;

            if( same( q, E ) || inside( q, F, E ) || inside( q, E, aNew ) )
                return true;
        }

        return false;
    };

    for( const Pt& E : candidates )
    {
        if( touches( E ) )
            continue;

        if( same( E, F ) )
        {
            set( aNew );
        }
        else
        {
            set( E );
            GSeg piece;
            piece.a = E;
            piece.b = aNew;
            piece.bus = s.bus;
            g.segs.push_back( piece );
            aBends.push_back( E );
        }

        return;
    }

    set( aNew );
}

} // anonymous namespace


bool SchMoveItems( SchEditTarget& t, const std::vector<SchItemRef>& aItems, double aDx, double aDy, bool aDrag,
                   std::string& err )
{
    Ctx c( t );
    Sel sel;

    if( !c.Init( err ) || !resolve( c, aItems, sel, true, err ) )
        return false;

    const Pt d = roundIU( Pt( aDx, aDy ) );

    if( sel.empty() )
    {
        err = Tr( "Invalid item" );
        return false;
    }

    if( iu( d.x ) == 0 && iu( d.y ) == 0 )
    {
        err = Tr( "No change" );
        return false;
    }

    return runEdit( t, err, [&]()
    {
        const SchScreen& sc = *c.sc;
        const std::string what = describe( c, sel );
        if( what.empty() )
            c.begin( aDrag ? Tr( "Drag" ) : Tr( "Move" ) );
        else
            c.begin( aDrag ? TrF( "Drag {0}", { what } ) : TrF( "Move {0}", { what } ) );

        Geo             g = buildGeo( c );
        std::set<int>   done;
        std::vector<Pt> moving; // connection points that move (old positions)

        auto movePt = [&]( const Pt& p ) { return roundIU( p + d ); };

        // whole items
        for( int s : sel.symbols )
            translateItem( c, sc.symbols[(size_t) s].item, d, done );

        for( int s : sel.sheets )
            translateItem( c, sc.sheets[(size_t) s].item, d, done );

        for( int i : sel.labels )
            translateItem( c, sc.labels[(size_t) i].item, d, done );

        for( int i : sel.noConnects )
            translateItem( c, sc.noConnects[(size_t) i].item, d, done );

        for( int i : sel.entries )
            translateItem( c, sc.busEntries[(size_t) i].item, d, done );

        for( int i : sel.texts )
            translateItem( c, sc.texts[(size_t) i].item, d, done );

        for( int i : sel.graphics )
            translateItem( c, sc.graphics[(size_t) i].item, d, done );

        for( int i : sel.images )
            translateItem( c, sc.images[(size_t) i].item, d, done );

        // graphic lines are drawn as lines but written as polylines: move them as items
        for( int i : sel.lines )
        {
            if( sc.lines[(size_t) i].kind == SchLine::NOTES )
                translateItem( c, sc.lines[(size_t) i].item, d, done );
        }

        // the connection model follows
        std::vector<bool> anchorMoves( g.anchors.size(), false );
        std::set<PtKey>   busMoving; // old places of moving bus labels and bus ends

        for( size_t k = 0; k < g.anchors.size(); ++k )
        {
            GAnchor& a = g.anchors[k];
            bool     m = false;

            switch( a.kind )
            {
            case GAnchor::PIN: m = sel.symbols.count( a.owner ) > 0; break;
            case GAnchor::SHEET_PIN: m = sel.sheets.count( a.owner ) > 0; break;
            case GAnchor::LABEL:
            case GAnchor::BUS_LABEL:
            case GAnchor::PORT_LABEL: m = sel.labels.count( a.owner ) > 0; break;
            case GAnchor::ENTRY: m = sel.entries.count( a.owner ) > 0; break;
            case GAnchor::NO_CONNECT: m = sel.noConnects.count( a.owner ) > 0; break;
            }

            if( m )
            {
                if( a.kind != GAnchor::NO_CONNECT )
                    moving.push_back( a.p );

                if( a.kind == GAnchor::BUS_LABEL )
                    busMoving.insert( key( a.p ) );

                anchorMoves[k] = true;
                a.p = movePt( a.p );
            }
        }

        for( GSeg& s : g.segs )
        {
            if( s.line >= 0 && sel.lines.count( s.line ) )
            {
                moving.push_back( s.a );
                moving.push_back( s.b );

                if( s.bus )
                {
                    busMoving.insert( key( s.a ) );
                    busMoving.insert( key( s.b ) );
                }

                s.a = movePt( s.a );
                s.b = movePt( s.b );
            }
        }

        for( GJunction& j : g.juncs )
        {
            if( sel.junctions.count( j.index ) )
            {
                moving.push_back( j.p );
                j.p = movePt( j.p );
                j.keep = true;
            }
        }

        std::vector<Pt> touched = moving;

        for( const Pt& p : moving )
            touched.push_back( movePt( p ) );

        std::vector<Pt> bends;

        if( aDrag )
        {
            std::set<PtKey> m;

            for( const Pt& p : moving )
                m.insert( key( p ) );

            // junctions, labels and flags sitting on a moving point go along
            for( GJunction& j : g.juncs )
            {
                if( !sel.junctions.count( j.index ) && m.count( key( j.p0 ) ) )
                    j.p = movePt( j.p0 );
            }

            for( size_t k = 0; k < g.anchors.size(); ++k )
            {
                GAnchor& a = g.anchors[k];
                bool label = a.kind == GAnchor::LABEL || a.kind == GAnchor::BUS_LABEL || a.kind == GAnchor::PORT_LABEL;

                if( ( label && !sel.labels.count( a.owner ) ) || ( a.kind == GAnchor::NO_CONNECT && !sel.noConnects.count( a.owner ) ) )
                {
                    if( m.count( key( a.p ) ) )
                    {
                        translateItem( c, label ? sc.labels[(size_t) a.owner].item : sc.noConnects[(size_t) a.owner].item, d, done );
                        anchorMoves[k] = true;
                        a.p = movePt( a.p );
                    }
                }
            }

            // wire ends: whole wires first, then single ends (bends see the final places)
            std::vector<std::pair<size_t, bool>> ends;

            for( size_t i = 0; i < g.segs.size(); ++i )
            {
                GSeg& s = g.segs[i];

                if( s.line < 0 || sel.lines.count( s.line ) )
                    continue;

                const bool ea = m.count( key( s.a0 ) ) > 0, eb = m.count( key( s.b0 ) ) > 0;

                if( ea && eb )
                {
                    s.a = movePt( s.a0 );
                    s.b = movePt( s.b0 );
                }
                else if( ea || eb )
                {
                    ends.emplace_back( i, ea );
                }
            }

            for( const auto& [i, endA] : ends )
            {
                const Pt old = endA ? g.segs[i].a : g.segs[i].b;
                dragEnd( g, i, endA, movePt( old ), bends );
                touched.push_back( g.segs[i].a );
                touched.push_back( g.segs[i].b );
            }

            // a moving point that leaves a pin, a sheet pin, a bus entry or the middle of a wire
            // behind gets a new wire from there to its new place (KiCad
            // SCH_MOVE_TOOL::getConnectedDragItems adds one for items touching without a wire)
            auto leftBehind = [&]( const Pt& p, bool aBus )
            {
                for( size_t k = 0; k < g.anchors.size(); ++k )
                {
                    const GAnchor& a = g.anchors[k];

                    if( anchorMoves[k] || !same( a.p, p ) )
                        continue;

                    if( a.kind == GAnchor::SHEET_PIN || a.kind == GAnchor::ENTRY || ( a.kind == GAnchor::PIN && !aBus ) )
                        return true;
                }

                for( const GSeg& s : g.segs )
                {
                    if( s.line >= 0 && s.bus == aBus && alive( s ) && same( s.a, s.a0 ) && same( s.b, s.b0 )
                        && inside( p, s.a, s.b ) )
                    {
                        return true;
                    }
                }

                return false;
            };

            std::set<PtKey> linked;

            for( const Pt& p : moving )
            {
                const bool bus = busMoving.count( key( p ) ) > 0;

                if( !linked.insert( key( p ) ).second || !leftBehind( p, bus ) )
                    continue;

                GSeg w;
                w.a = w.b = p;
                w.bus = bus;
                g.segs.push_back( w );

                const size_t i = g.segs.size() - 1;
                dragEnd( g, i, false, movePt( p ), bends );
                touched.push_back( g.segs[i].a );
                touched.push_back( g.segs[i].b );
            }
        }

        touched.insert( touched.end(), bends.begin(), bends.end() );

        // points of the sheet that moved wires now run over
        for( const GSeg& s : g.segs )
        {
            if( alive( s ) && ( s.line < 0 || !same( s.a, s.a0 ) || !same( s.b, s.b0 ) ) )
            {
                touched.push_back( s.a );
                touched.push_back( s.b );
                pointsOn( g, s.a, s.b, touched );
            }
        }

        // and moved pins / labels / sheet pins landing on wires
        fixJunctions( g, touched, true, true );
        writeGeo( c, g );
        c.commit();
        return true;
    } );
}


bool SchRotateItem( SchEditTarget& t, const SchItemRef& aItem, std::string& err )
{
    Ctx c( t );
    Sel sel;

    if( !c.Init( err ) || !resolve( c, { aItem }, sel, true, err ) )
        return false;

    if( sel.symbols.size() == 1 && sel.count() == 1 )
    {
        const int s = *sel.symbols.begin();

        return runEdit( t, err, [&]()
        {
            const SchSymbol& sym = c.sc->symbols[(size_t) s];
            c.begin( TrF( "Rotate {0}", { c.shownRef( s ) } ) );

            Geo             g = buildGeo( c );
            std::vector<Pt> before = pinTips( c, s );
            std::vector<Pt> after = transformedTips( c, s, compose( sym.transform, T_CCW ) );
            transformSymbol( c, s, T_CCW, false );

            std::vector<Pt> touched = before;
            size_t          k = 0;

            for( GAnchor& a : g.anchors )
            {
                if( a.kind == GAnchor::PIN && a.owner == s && k < after.size() )
                    a.p = after[k++];
            }

            touched.insert( touched.end(), after.begin(), after.end() );
            fixJunctions( g, touched, true, true );
            writeGeo( c, g );
            c.commit();
            return true;
        } );
    }

    if( sel.labels.size() == 1 && sel.count() == 1 )
    {
        const int i = *sel.labels.begin();

        return runEdit( t, err, [&]()
        {
            const SchLabel& L = c.sc->labels[(size_t) i];
            const Spin      next = L.spin == Spin::RIGHT ? Spin::UP
                                   : L.spin == Spin::UP  ? Spin::LEFT
                                   : L.spin == Spin::LEFT ? Spin::BOTTOM
                                                          : Spin::RIGHT;
            c.begin( TrF( "Rotate {0}", { L.text } ) );
            const Pt pos = roundIU( L.pos );

            // fields turn about the label (KiCad SCH_FIELD::Rotate)
            respinLabel( c, i, next,
                         [&]( const ItemTree& tree, N prop, std::vector<Patch>& p )
                         {
                             N at = prop.find( "at" );

                             if( !at )
                                 return;

                             const bool  vert = isVerticalAngle( at.num( 2 ) );
                             std::string just = hJustify( prop );

                             if( vert && !just.empty() )
                                 setHJustify( tree, prop, just == "left" ? "right" : "left", p );

                             Pt rel = roundIU( Pt( at.num( 0 ), at.num( 1 ) ) ) - pos;
                             setPoint( p, at, pos + Pt( rel.y, -rel.x ) );
                             setAngle( p, at, vert ? 0 : 90 );
                         } );

            c.commit();
            return true;
        } );
    }

    err = Tr( "Only symbols and labels can be rotated" );
    return false;
}


bool SchMirrorItem( SchEditTarget& t, const SchItemRef& aItem, bool aMirrorX, std::string& err )
{
    Ctx c( t );
    Sel sel;

    if( !c.Init( err ) || !resolve( c, { aItem }, sel, true, err ) )
        return false;

    if( sel.symbols.size() == 1 && sel.count() == 1 )
    {
        const int s = *sel.symbols.begin();

        return runEdit( t, err, [&]()
        {
            const SchSymbol&   sym = c.sc->symbols[(size_t) s];
            const SymTransform temp = aMirrorX ? T_MX : T_MY;
            c.begin( TrF( "Mirror {0}", { c.shownRef( s ) } ) );

            Geo             g = buildGeo( c );
            std::vector<Pt> before = pinTips( c, s );
            std::vector<Pt> after = transformedTips( c, s, compose( sym.transform, temp ) );

            // KiCad drops the autoplaced flag of a mirrored symbol
            transformSymbol( c, s, temp, true );

            size_t k = 0;

            for( GAnchor& a : g.anchors )
            {
                if( a.kind == GAnchor::PIN && a.owner == s && k < after.size() )
                    a.p = after[k++];
            }

            std::vector<Pt> touched = before;
            touched.insert( touched.end(), after.begin(), after.end() );
            fixJunctions( g, touched, true, true );
            writeGeo( c, g );
            c.commit();
            return true;
        } );
    }

    if( sel.labels.size() == 1 && sel.count() == 1 )
    {
        const int i = *sel.labels.begin();

        return runEdit( t, err, [&]()
        {
            // KiCad SCH_LABEL_BASE::MirrorSpinStyle: only a label across the mirror axis flips
            const SchLabel& L = c.sc->labels[(size_t) i];
            const bool      leftRight = !aMirrorX;
            Spin            next = L.spin;

            if( leftRight && ( L.spin == Spin::LEFT || L.spin == Spin::RIGHT ) )
                next = L.spin == Spin::LEFT ? Spin::RIGHT : Spin::LEFT;
            else if( !leftRight && ( L.spin == Spin::UP || L.spin == Spin::BOTTOM ) )
                next = L.spin == Spin::UP ? Spin::BOTTOM : Spin::UP;

            c.begin( TrF( "Mirror {0}", { L.text } ) );
            const Pt pos = roundIU( L.pos );

            respinLabel( c, i, next,
                         [&]( const ItemTree& tree, N prop, std::vector<Patch>& p )
                         {
                             N at = prop.find( "at" );

                             if( !at )
                                 return;

                             const bool vert = isVerticalAngle( at.num( 2 ) );

                             if( ( leftRight && !vert ) || ( !leftRight && vert ) )
                             {
                                 std::string just = hJustify( prop );
                                 setHJustify( tree, prop, just == "right" ? "left" : "right", p );
                             }

                             Pt q = roundIU( Pt( at.num( 0 ), at.num( 1 ) ) );

                             if( leftRight )
                                 q.x = 2 * pos.x - q.x;
                             else
                                 q.y = 2 * pos.y - q.y;

                             setPoint( p, at, q );
                         } );

            c.commit();
            return true;
        } );
    }

    err = Tr( "Only symbols and labels can be mirrored" );
    return false;
}


namespace
{

/// Snap a coordinate to the nearest half-grid point (0.635 mm), ties to even.
double snapHalfGrid( double aMM )
{
    constexpr int64_t halfGrid = 6350; // 0.635 mm in 100 nm IU
    const int64_t     v = iu( aMM );
    const int64_t     q = v >= 0 ? v / halfGrid : -( ( -v ) / halfGrid );
    const int64_t     r = v - q * halfGrid;
    int64_t           n = q;

    if( std::llabs( r ) * 2 > halfGrid || ( std::llabs( r ) * 2 == halfGrid && ( q & 1 ) != 0 ) )
        n += r > 0 ? 1 : -1;

    return (double) ( n * halfGrid ) / 1e4;
}


/// True if a library graphic or pin belongs to the symbol's shown unit and body style.
bool itemShown( const LibSymbol& aLib, int aUnit, int aBodyStyle, int aItemUnit, int aItemBody )
{
    if( aItemUnit != 0 && aUnit != 0 && aItemUnit != aUnit )
        return false;

    return aLib.bodyStyleCount <= 1 || aItemBody == 0 || aItemBody == aBodyStyle;
}


/// Bounding box of a symbol's body (graphics and pins, without fields).
BBox symbolBounds( const SchSymbol& sym, const LibSymbol* lib, int unit )
{
    BBox b;

    if( lib )
    {
        auto      add = [&]( const Pt& p ) { b.add( roundIU( sym.pos + sym.transform.apply( p ) ) ); };

        for( const SchGraphic& g : lib->graphics )
        {
            if( !itemShown( *lib, unit, sym.bodyStyle, g.unit, g.bodyStyle ) || g.kind == SchGraphic::TEXT )
                continue;

            switch( g.kind )
            {
            case SchGraphic::CIRCLE:
                add( g.center - Pt( g.radius, g.radius ) );
                add( g.center + Pt( g.radius, g.radius ) );
                break;
            case SchGraphic::ARC:
                add( g.start );
                add( g.mid );
                add( g.end );
                break;
            default:
                for( const Pt& p : g.pts )
                    add( p );
            }
        }

        for( const LibPin& p : lib->pins )
        {
            if( !itemShown( *lib, unit, sym.bodyStyle, p.unit, p.bodyStyle ) )
                continue;

            Pt tip, root;
            SchematicPinPoints( sym, p, tip, root );
            b.add( roundIU( tip ) );
            b.add( roundIU( root ) );
        }
    }

    if( !b.valid() )
        b.add( roundIU( sym.pos ) );

    return b;
}


BBox symbolBounds( const Ctx& aCtx, int aSymbol )
{
    const SchSymbol& sym = aCtx.sc->symbols[(size_t) aSymbol];
    return symbolBounds( sym, aCtx.sch.Lib( *aCtx.sc, sym ), aCtx.unitOf( aSymbol ) );
}


/// The place nearest to aWish where a symbol with the body aBody (around its own origin) lies on nothing,
/// with room for the texts; rather beside what is there than below it. aWish itself if the page is full.
Pt freePlace( const Ctx& aCtx, const BBox& aBody, const Pt& aWish )
{
    constexpr double STEP = 2.54, ROOM_X = 7.62, ROOM_Y = 5.08, BORDER = 12.0;
    std::vector<BBox> taken;

    for( size_t i = 0; i < aCtx.sc->symbols.size(); ++i )
        taken.push_back( symbolBounds( aCtx, (int) i ) );

    for( const SchSheet& s : aCtx.sc->sheets )
    {
        taken.emplace_back();
        taken.back().add( s.pos );
        taken.back().add( s.pos + s.size );
    }

    for( const SchLine& l : aCtx.sc->lines )
    {
        taken.emplace_back();
        taken.back().add( l.a );
        taken.back().add( l.b );
    }

    for( const SchLabel& l : aCtx.sc->labels )
    {
        taken.emplace_back();
        taken.back().add( l.pos );
    }

    auto isFree = [&]( const Pt& p )
    {
        return std::none_of( taken.begin(), taken.end(), [&]( const BBox& b )
        {
            return b.maxX > p.x + aBody.minX - ROOM_X && b.minX < p.x + aBody.maxX + ROOM_X
                   && b.maxY > p.y + aBody.minY - ROOM_Y && b.minY < p.y + aBody.maxY + ROOM_Y;
        } );
    };

    Pt     best = aWish;
    double bestCost = 1e300;
    const int nx = (int) ( aCtx.sc->paperW / STEP ), ny = (int) ( aCtx.sc->paperH / STEP );

    for( int iy = -ny; iy <= ny; ++iy )
    {
        for( int ix = -nx; ix <= nx; ++ix )
        {
            // to the right before to the left, below before above
            const Pt     p = aWish + Pt( ix * STEP, iy * STEP );
            const double cost = std::hypot( (double) ix, 1.5 * iy ) + ( ix < 0 ? 0.02 : 0.0 ) + ( iy < 0 ? 0.01 : 0.0 );

            if( cost >= bestCost || p.x + aBody.minX < BORDER || p.y + aBody.minY < BORDER
                || p.x + aBody.maxX > aCtx.sc->paperW - BORDER || p.y + aBody.maxY > aCtx.sc->paperH - BORDER
                || !isFree( p ) )
            {
                continue;
            }

            best = p;
            bestCost = cost;
        }
    }

    return best;
}


/// Bounding box of a selection, used to find the common rotation or mirror centre.
BBox selectionBounds( const Ctx& aCtx, const Sel& aSel )
{
    const SchScreen& sc = *aCtx.sc;
    BBox             b;

    for( int s : aSel.symbols )
    {
        BBox sb = symbolBounds( aCtx, s );

        if( sb.valid() )
        {
            b.add( Pt( sb.minX, sb.minY ) );
            b.add( Pt( sb.maxX, sb.maxY ) );
        }
    }

    for( int s : aSel.sheets )
    {
        const SchSheet& sh = sc.sheets[(size_t) s];
        b.add( roundIU( sh.pos ) );
        b.add( roundIU( sh.pos + sh.size ) );

        for( const SchSheetPin& pin : sh.pins )
            b.add( roundIU( pin.pos ) );
    }

    for( int i : aSel.lines )
    {
        b.add( roundIU( sc.lines[(size_t) i].a ) );
        b.add( roundIU( sc.lines[(size_t) i].b ) );
    }

    for( int i : aSel.junctions )
        b.add( roundIU( sc.junctions[(size_t) i].pos ) );

    for( int i : aSel.noConnects )
        b.add( roundIU( sc.noConnects[(size_t) i].pos ) );

    for( int i : aSel.entries )
    {
        const SchBusEntry& e = sc.busEntries[(size_t) i];
        b.add( roundIU( e.pos ) );
        b.add( roundIU( e.pos + e.size ) );
    }

    for( int i : aSel.labels )
        b.add( roundIU( sc.labels[(size_t) i].pos ) );

    for( int i : aSel.texts )
        b.add( roundIU( sc.texts[(size_t) i].pos ) );

    return b;
}


/// Next spin after a 90-degree counter-clockwise rotation.
Spin rotateSpin( Spin aSpin )
{
    return aSpin == Spin::RIGHT ? Spin::UP
           : aSpin == Spin::UP  ? Spin::LEFT
           : aSpin == Spin::LEFT ? Spin::BOTTOM
                                 : Spin::RIGHT;
}


/// Next spin after a mirror (aMirrorX = top/bottom, else left/right).
Spin mirrorSpin( Spin aSpin, bool aMirrorX )
{
    if( !aMirrorX && ( aSpin == Spin::LEFT || aSpin == Spin::RIGHT ) )
        return aSpin == Spin::LEFT ? Spin::RIGHT : Spin::LEFT;

    if( aMirrorX && ( aSpin == Spin::UP || aSpin == Spin::BOTTOM ) )
        return aSpin == Spin::UP ? Spin::BOTTOM : Spin::UP;

    return aSpin;
}


/// Rotate or mirror a label and its fields about aCentre.
void transformLabel( Ctx& aCtx, int aLabel, const Pt& aCentre, const SymTransform& aTemp, bool aMirror,
                     bool aMirrorX )
{
    const SchLabel&    L = aCtx.sc->labels[(size_t) aLabel];
    const int          di = aCtx.docItem( L.item );
    ItemTree           tree( aCtx.body( di ) );
    std::vector<Patch> p;
    auto               xform = [&]( const Pt& q ) { return roundIU( aCentre + aTemp.apply( q - aCentre ) ); };
    const Spin         next = aMirror ? mirrorSpin( L.spin, aMirrorX ) : rotateSpin( L.spin );

    if( N at = tree.root.find( "at" ) )
    {
        setPoint( p, at, xform( roundIU( L.pos ) ) );

        if( !aMirror || next != L.spin )
            setAngle( p, at, spinAngle( next ) );
    }

    if( !aMirror || next != L.spin )
        setHJustify( tree, tree.root, next == Spin::LEFT || next == Spin::BOTTOM ? "right" : "left", p );

    tree.root.each( "property",
                    [&]( N prop )
                    {
                        N fat = prop.find( "at" );

                        if( !fat )
                            return;

                        const Pt   oldPos = roundIU( Pt( fat.num( 0 ), fat.num( 1 ) ) );
                        const bool vert = isVerticalAngle( fat.num( 2 ) );
                        setPoint( p, fat, xform( oldPos ) );

                        if( !aMirror )
                        {
                            std::string just = hJustify( prop );

                            if( vert && !just.empty() )
                                setHJustify( tree, prop, just == "left" ? "right" : "left", p );

                            setAngle( p, fat, vert ? 0 : 90 );
                        }
                        else
                        {
                            const bool leftRight = !aMirrorX;

                            if( ( leftRight && !vert ) || ( !leftRight && vert ) )
                            {
                                std::string just = hJustify( prop );

                                if( !just.empty() )
                                    setHJustify( tree, prop, just == "right" ? "left" : "right", p );
                            }
                        }
                    } );

    aCtx.replace( di, tree.body, p );
}


/// Move a no-connect flag to aNewPos.
void transformNoConnect( Ctx& aCtx, int aIndex, const Pt& aNewPos )
{
    const int          di = aCtx.docItem( aCtx.sc->noConnects[(size_t) aIndex].item );
    ItemTree           tree( aCtx.body( di ) );
    std::vector<Patch> p;

    if( N at = tree.root.find( "at" ) )
        setPoint( p, at, aNewPos );

    aCtx.replace( di, tree.body, p );
}


/// Update a bus entry's position and size.
void transformBusEntry( Ctx& aCtx, int aIndex, const Pt& aNewPos, const Pt& aNewSize )
{
    const int          di = aCtx.docItem( aCtx.sc->busEntries[(size_t) aIndex].item );
    ItemTree           tree( aCtx.body( di ) );
    std::vector<Patch> p;

    if( N at = tree.root.find( "at" ) )
        setPoint( p, at, aNewPos );

    if( N sz = tree.root.find( "size" ) )
        setPoint( p, sz, aNewSize );

    aCtx.replace( di, tree.body, p );
}


/// Rotate or mirror a schematic text about aCentre.
void transformText( Ctx& aCtx, int aIndex, const Pt& aNewPos, bool aMirror, bool aMirrorX )
{
    const SchText&     tx = aCtx.sc->texts[(size_t) aIndex];
    const int          di = aCtx.docItem( tx.item );
    ItemTree           tree( aCtx.body( di ) );
    std::vector<Patch> p;
    N                  at = tree.root.find( "at" );

    if( !at )
        return;

    setPoint( p, at, aNewPos );
    const int  a = ( (int) std::lround( tx.angle ) % 360 + 360 ) % 360;
    const bool vert = isVerticalAngle( tx.angle );

    if( !aMirror )
    {
        if( a == 0 || a == 90 )
        {
            std::string just = hJustify( tree.root );

            if( vert && !just.empty() )
                setHJustify( tree, tree.root, just == "left" ? "right" : "left", p );

            setAngle( p, at, vert ? 0 : 90 );
        }
        else
        {
            setAngle( p, at, ( a + 90 ) % 360 );
        }
    }
    else
    {
        const bool leftRight = !aMirrorX;

        if( ( leftRight && !vert ) || ( !leftRight && vert ) )
        {
            std::string just = hJustify( tree.root );

            if( !just.empty() )
                setHJustify( tree, tree.root, just == "right" ? "left" : "right", p );
        }
    }

    aCtx.replace( di, tree.body, p );
}


/// Rotate or mirror a hierarchical sheet box, its fields and its pins about aCentre.
void transformSheet( Ctx& aCtx, int aSheet, const Pt& aCentre, const SymTransform& aTemp, bool aMirror,
                     bool aMirrorX )
{
    const SchSheet&    sh = aCtx.sc->sheets[(size_t) aSheet];
    const int          di = aCtx.docItem( sh.item );
    ItemTree           tree( aCtx.body( di ) );
    std::vector<Patch> p;
    auto               xform = [&]( const Pt& q ) { return roundIU( aCentre + aTemp.apply( q - aCentre ) ); };

    const Pt q0 = xform( roundIU( sh.pos ) );
    const Pt q1 = xform( roundIU( sh.pos + sh.size ) );
    const Pt newPos( std::min( q0.x, q1.x ), std::min( q0.y, q1.y ) );
    const Pt newSize( std::fabs( q1.x - q0.x ), std::fabs( q1.y - q0.y ) );

    if( N at = tree.root.find( "at" ) )
        setPoint( p, at, newPos );

    if( N sz = tree.root.find( "size" ) )
        setPoint( p, sz, newSize );

    tree.root.each( "property",
                    [&]( N prop )
                    {
                        if( N fat = prop.find( "at" ) )
                            setPoint( p, fat, xform( roundIU( Pt( fat.num( 0 ), fat.num( 1 ) ) ) ) );
                    } );

    tree.root.each( "pin",
                    [&]( N pin )
                    {
                        N pat = pin.find( "at" );

                        if( !pat )
                            return;

                        setPoint( p, pat, xform( roundIU( Pt( pat.num( 0 ), pat.num( 1 ) ) ) ) );
                        const int oldA = ( (int) std::lround( pat.num( 2 ) ) % 360 + 360 ) % 360;
                        int       newA = oldA;

                        if( !aMirror )
                        {
                            newA = ( oldA + 90 ) % 360;
                        }
                        else if( aMirrorX )
                        {
                            if( oldA == 90 )
                                newA = 270;
                            else if( oldA == 270 )
                                newA = 90;
                        }
                        else
                        {
                            if( oldA == 0 )
                                newA = 180;
                            else if( oldA == 180 )
                                newA = 0;
                        }

                        if( !aMirror || newA != oldA )
                        {
                            setAngle( p, pat, newA );
                            setHJustify( tree, pin, ( newA == 0 || newA == 90 ) ? "right" : "left", p );
                        }
                    } );

    aCtx.replace( di, tree.body, p );
}


/// Rotate or mirror a selection of schematic items together as one undo step.
bool transformSelection( SchEditTarget& t, const std::vector<SchItemRef>& aItems, bool aMirror, bool aMirrorX,
                         std::string& err )
{
    Ctx c( t );
    Sel sel;

    if( !c.Init( err ) || !resolve( c, aItems, sel, true, err ) )
        return false;

    if( sel.empty() )
    {
        err = Tr( "Invalid item" );
        return false;
    }

    // One symbol or label behaves identically to the single-item operation.
    if( sel.count() == 1 )
    {
        if( sel.symbols.size() == 1 )
        {
            const SchItemRef one { ItemType::SCH_SYMBOL, *sel.symbols.begin() };
            return aMirror ? SchMirrorItem( t, one, aMirrorX, err ) : SchRotateItem( t, one, err );
        }

        if( sel.labels.size() == 1 )
        {
            const SchItemRef one { ItemType::SCH_LABEL, *sel.labels.begin() };
            return aMirror ? SchMirrorItem( t, one, aMirrorX, err ) : SchRotateItem( t, one, err );
        }
    }

    if( !sel.graphics.empty() || !sel.images.empty() )
    {
        err = aMirror ? Tr( "Graphic shapes and images cannot be mirrored" )
                      : Tr( "Graphic shapes and images cannot be rotated" );
        return false;
    }

    const BBox box = selectionBounds( c, sel );

    if( !box.valid() )
    {
        err = Tr( "Invalid item" );
        return false;
    }

    const Pt           centre( snapHalfGrid( ( box.minX + box.maxX ) * 0.5 ),
                               snapHalfGrid( ( box.minY + box.maxY ) * 0.5 ) );
    const SymTransform temp = aMirror ? ( aMirrorX ? T_MX : T_MY ) : T_CCW;
    auto               xform = [&]( const Pt& p ) { return roundIU( centre + temp.apply( p - centre ) ); };

    return runEdit( t, err, [&]()
    {
        const SchScreen&  sc = *c.sc;
        const std::string what = describe( c, sel );

        if( what.empty() )
            c.begin( aMirror ? Tr( "Mirror" ) : Tr( "Rotate" ) );
        else
            c.begin( aMirror ? TrF( "Mirror {0}", { what } ) : TrF( "Rotate {0}", { what } ) );

        Geo             g = buildGeo( c );
        std::vector<Pt> touched;

        for( int s : sel.symbols )
        {
            const SchSymbol&   sym = sc.symbols[(size_t) s];
            const Pt           newPos = xform( roundIU( sym.pos ) );
            const SymTransform T2 = compose( sym.transform, temp );
            std::vector<Pt>    before = pinTips( c, s );
            std::vector<Pt>    after = transformedTips( c, s, T2, &newPos );

            transformSymbol( c, s, temp, aMirror, &newPos );

            size_t k = 0;

            for( GAnchor& a : g.anchors )
            {
                if( a.kind == GAnchor::PIN && a.owner == s && k < after.size() )
                    a.p = after[k++];
            }

            touched.insert( touched.end(), before.begin(), before.end() );
            touched.insert( touched.end(), after.begin(), after.end() );
        }

        for( int s : sel.sheets )
        {
            transformSheet( c, s, centre, temp, aMirror, aMirrorX );

            for( GAnchor& a : g.anchors )
            {
                if( a.kind == GAnchor::SHEET_PIN && a.owner == s )
                {
                    touched.push_back( a.p );
                    a.p = xform( a.p );
                    touched.push_back( a.p );
                }
            }
        }

        for( int i : sel.labels )
        {
            transformLabel( c, i, centre, temp, aMirror, aMirrorX );

            for( GAnchor& a : g.anchors )
            {
                if( ( a.kind == GAnchor::LABEL || a.kind == GAnchor::BUS_LABEL || a.kind == GAnchor::PORT_LABEL )
                    && a.owner == i )
                {
                    touched.push_back( a.p );
                    a.p = xform( a.p );
                    touched.push_back( a.p );
                }
            }
        }

        for( int i : sel.noConnects )
        {
            const Pt newPos = xform( roundIU( sc.noConnects[(size_t) i].pos ) );
            transformNoConnect( c, i, newPos );

            for( GAnchor& a : g.anchors )
            {
                if( a.kind == GAnchor::NO_CONNECT && a.owner == i )
                    a.p = newPos;
            }
        }

        for( int i : sel.entries )
        {
            const SchBusEntry& e = sc.busEntries[(size_t) i];
            const Pt           q0 = xform( roundIU( e.pos ) );
            const Pt           q1 = xform( roundIU( e.pos + e.size ) );
            transformBusEntry( c, i, q0, roundIU( q1 - q0 ) );

            for( GAnchor& a : g.anchors )
            {
                if( a.kind == GAnchor::ENTRY && a.owner == i )
                {
                    touched.push_back( a.p );
                    a.p = xform( a.p );
                    touched.push_back( a.p );
                }
            }
        }

        for( int i : sel.texts )
            transformText( c, i, xform( roundIU( sc.texts[(size_t) i].pos ) ), aMirror, aMirrorX );

        for( GSeg& s : g.segs )
        {
            if( s.line >= 0 && sel.lines.count( s.line ) )
            {
                touched.push_back( s.a );
                touched.push_back( s.b );
                s.a = xform( s.a );
                s.b = xform( s.b );
                touched.push_back( s.a );
                touched.push_back( s.b );
            }
        }

        // Graphic lines (notes) are 2-point polylines outside the electrical connection model.
        std::map<int, std::map<int, Pt>> notePoints;

        for( int i : sel.lines )
        {
            const SchLine& l = sc.lines[(size_t) i];

            if( l.kind != SchLine::NOTES )
                continue;

            const int di = c.docItem( l.item );

            if( di >= 0 )
            {
                notePoints[di][l.point] = xform( roundIU( l.a ) );
                notePoints[di][l.point + 1] = xform( roundIU( l.b ) );
            }
        }

        for( const auto& [di, pts] : notePoints )
            writeWireItem( c, di, pts );

        for( GJunction& j : g.juncs )
        {
            if( sel.junctions.count( j.index ) )
            {
                touched.push_back( j.p );
                j.p = xform( j.p );
                j.keep = true;
                touched.push_back( j.p );
            }
        }

        for( const GSeg& s : g.segs )
        {
            if( alive( s ) && ( s.line < 0 || !same( s.a, s.a0 ) || !same( s.b, s.b0 ) ) )
            {
                touched.push_back( s.a );
                touched.push_back( s.b );
                pointsOn( g, s.a, s.b, touched );
            }
        }

        fixJunctions( g, touched, true, true );
        writeGeo( c, g );
        c.commit();
        return true;
    } );
}

} // anonymous namespace


/// Rotate several schematic items by 90 degrees counter-clockwise together about the snapped centre.
bool SchRotateItems( SchEditTarget& t, const std::vector<SchItemRef>& aItems, std::string& err )
{
    return transformSelection( t, aItems, false, false, err );
}


/// Mirror several schematic items together about the snapped centre.
bool SchMirrorItems( SchEditTarget& t, const std::vector<SchItemRef>& aItems, bool aMirrorX, std::string& err )
{
    return transformSelection( t, aItems, true, aMirrorX, err );
}


bool SchDeleteItems( SchEditTarget& t, const std::vector<SchItemRef>& aItems, std::string& err )
{
    Ctx c( t );
    Sel sel;

    if( !c.Init( err ) || !resolve( c, aItems, sel, false, err ) )
        return false;

    if( sel.empty() )
    {
        err = Tr( "Invalid item" );
        return false;
    }

    return runEdit( t, err, [&]()
    {
        const SchScreen&  sc = *c.sc;
        const std::string what = describe( c, sel );
        c.begin( what.empty() ? std::string( Tr( "Delete" ) ) : TrF( "Delete {0}", { what } ) );

        Geo             g = buildGeo( c );
        std::set<int>   gone; // document items
        std::vector<Pt> touched;

        auto drop = [&]( int aOrdinal )
        {
            const int di = c.docItem( aOrdinal );

            if( di >= 0 && gone.insert( di ).second )
                c.remove( di );
        };

        for( int s : sel.symbols )
            drop( sc.symbols[(size_t) s].item );

        for( int s : sel.sheets )
            drop( sc.sheets[(size_t) s].item );

        for( int i : sel.labels )
            drop( sc.labels[(size_t) i].item );

        for( int i : sel.noConnects )
            drop( sc.noConnects[(size_t) i].item );

        for( int i : sel.entries )
            drop( sc.busEntries[(size_t) i].item );

        for( int i : sel.texts )
            drop( sc.texts[(size_t) i].item );

        for( int i : sel.graphics )
            drop( sc.graphics[(size_t) i].item );

        for( int i : sel.images )
            drop( sc.images[(size_t) i].item );

        for( int i : sel.lines )
        {
            if( sc.lines[(size_t) i].kind == SchLine::NOTES )
                drop( sc.lines[(size_t) i].item );
        }

        // sheet pins: remove the pin from its sheet
        std::map<int, std::vector<int>> pinsOf;

        for( int flat : sel.sheetPins )
        {
            int sh = -1, pin = -1;

            if( sheetPinRef( sc, flat, sh, pin ) && !sel.sheets.count( sh ) )
                pinsOf[sh].push_back( pin );
        }

        for( const auto& [sh, pins] : pinsOf )
        {
            const int di = c.docItem( sc.sheets[(size_t) sh].item );

            if( di < 0 )
                continue;

            ItemTree                tree( c.body( di ) );
            std::vector<Patch>      p;
            int                     k = 0;
            const std::vector<int>& gone = pins; // C++17 lambdas cannot capture structured bindings

            tree.root.each( "pin",
                            [&]( N pinNode )
                            {
                                if( std::find( gone.begin(), gone.end(), k++ ) != gone.end() )
                                    removeNode( p, tree, pinNode );
                            } );

            c.replace( di, tree.body, p );
        }

        // the connection model without the deleted items
        g.anchors.erase( std::remove_if( g.anchors.begin(), g.anchors.end(),
                                         [&]( const GAnchor& a )
                                         {
                                             bool del = false;

                                             switch( a.kind )
                                             {
                                             case GAnchor::PIN: del = sel.symbols.count( a.owner ) > 0; break;
                                             case GAnchor::SHEET_PIN: del = sel.sheets.count( a.owner ) > 0; break;
                                             case GAnchor::LABEL:
                                             case GAnchor::BUS_LABEL:
                                             case GAnchor::PORT_LABEL: del = sel.labels.count( a.owner ) > 0; break;
                                             case GAnchor::ENTRY: del = sel.entries.count( a.owner ) > 0; break;
                                             case GAnchor::NO_CONNECT: del = sel.noConnects.count( a.owner ) > 0; break;
                                             }

                                             if( del )
                                                 touched.push_back( a.p );

                                             return del;
                                         } ),
                         g.anchors.end() );

        for( int flat : sel.sheetPins )
        {
            int sh = -1, pin = -1;

            if( sheetPinRef( sc, flat, sh, pin ) )
            {
                Pt p = roundIU( sc.sheets[(size_t) sh].pins[(size_t) pin].pos );
                touched.push_back( p );

                for( auto it = g.anchors.begin(); it != g.anchors.end(); ++it )
                {
                    if( it->kind == GAnchor::SHEET_PIN && it->owner == sh && same( it->p, p ) )
                    {
                        g.anchors.erase( it );
                        break;
                    }
                }
            }
        }

        for( GSeg& s : g.segs )
        {
            if( s.line >= 0 && sel.lines.count( s.line ) )
            {
                s.dead = true;
                touched.push_back( s.a );
                touched.push_back( s.b );
            }
        }

        for( GJunction& j : g.juncs )
        {
            if( sel.junctions.count( j.index ) )
                j.dead = true;
        }

        // junctions that only the deleted items needed go too
        fixJunctions( g, touched, false, true );
        writeGeo( c, g );

        // KiCad 6: the root file lists the references of every symbol
        const int rootFile = c.sch.screens.empty() ? -1 : c.sch.screens[0].file;

        if( !sel.symbols.empty() && rootFile >= 0 && t.doc.FileEditable( (size_t) rootFile ) )
        {
            const int si = findItem( t.doc, rootFile, "symbol_instances" );

            if( si >= 0 )
            {
                ItemTree           tree( t.doc.Doc( (size_t) rootFile ).Item( (size_t) si ).body );
                std::vector<Patch> p;
                std::set<std::string> tails;

                for( int s : sel.symbols )
                    tails.insert( "/" + sc.symbols[(size_t) s].uuid );

                tree.root.each( "path",
                                [&]( N path )
                                {
                                    std::string v( path.str( 0 ) );
                                    size_t      slash = v.rfind( '/' );

                                    if( slash != std::string::npos && tails.count( v.substr( slash ) ) )
                                        removeNode( p, tree, path );
                                } );

                c.replace( si, tree.body, p, rootFile );
            }
        }

        c.commit();
        return true;
    } );
}


bool SchSetField( SchEditTarget& t, int aSymbol, const std::string& aName, const std::string& aValue,
                  std::string& err )
{
    Ctx c( t );

    if( !c.Init( err ) || !checkIndex( aSymbol, c.sc->symbols.size(), err ) )
        return false;

    const SchSymbol& sym = c.sc->symbols[(size_t) aSymbol];
    const int        di = c.docItem( sym.item );

    if( di < 0 )
    {
        err = Tr( "Item not found in the file" );
        return false;
    }

    ItemTree tree( c.body( di ) );
    N        prop;

    tree.root.each( "property",
                    [&]( N p )
                    {
                        if( !prop && p.str( 0 ) == aName )
                            prop = p;
                    } );

    if( !prop )
    {
        err = TrF( "The symbol has no \"{0}\" field", { aName } );
        return false;
    }

    const std::string p6 = c.node->path == "/" ? std::string() : c.node->path;
    const std::string p7 = "/" + c.sch.screens[0].uuid + p6;
    const bool        isRef = aName == "Reference";
    const bool        isValue = aName == "Value", isFootprint = aName == "Footprint";

    std::string current = isRef ? c.sch.Reference( *c.node, sym ) : std::string( prop.str( 1 ) );

    if( !isRef )
    {
        for( const SchField& f : sym.fields )
        {
            if( f.name == aName )
                current = c.sch.FieldValue( *c.node, sym, f );
        }
    }

    // KiCad keeps the value and the footprint of a part the same in all its units: the other
    // units with this reference on this sheet change with it
    std::vector<int> others;

    if( isValue || isFootprint )
    {
        const std::string ref = c.sch.Reference( *c.node, sym );

        for( size_t j = 0; j < c.sc->symbols.size(); ++j )
        {
            const SchSymbol& other = c.sc->symbols[j];

            if( (int) j != aSymbol && !ref.empty() && ref.back() != '?' && other.libId == sym.libId
                && c.sch.Reference( *c.node, other ) == ref )
            {
                others.push_back( (int) j );
            }
        }
    }

    auto sameAlready = [&]( const SchSymbol& aOther )
    {
        for( const SchField& f : aOther.fields )
        {
            if( f.name == aName )
                return c.sch.FieldValue( *c.node, aOther, f ) == aValue;
        }

        return true; // no such field: nothing to change
    };

    const bool othersSame = std::all_of( others.begin(), others.end(),
                                         [&]( int j ) { return sameAlready( c.sc->symbols[(size_t) j] ); } );

    if( current == aValue && std::string( prop.str( 1 ) ) == aValue && othersSame )
    {
        err = Tr( "No change" );
        return false;
    }

    return runEdit( t, err, [&]()
    {
        c.begin( TrF( "Change {0} of {1}", { Tr( aName.c_str() ), c.shownRef( aSymbol ) } ) );
        std::vector<Patch> p;

        if( isRef )
            patchSymbolReferences( tree, { { p7, p6, aValue } }, true, p );
        else
            setString( p, prop.arg( 1 ), aValue );

        c.replace( di, tree.body, p );

        for( int j : others )
        {
            const int oi = c.docItem( c.sc->symbols[(size_t) j].item );

            if( oi < 0 )
                continue;

            ItemTree           other( c.body( oi ) );
            std::vector<Patch> op;

            other.root.each( "property",
                             [&]( N p2 )
                             {
                                 if( op.empty() && p2.str( 0 ) == aName )
                                     setString( op, p2.arg( 1 ), aValue );
                             } );

            if( !op.empty() )
                c.replace( oi, other.body, op );
        }

        // KiCad 6: per-instance reference, value and footprint in the root file
        if( isRef || isValue || isFootprint )
        {
            std::map<std::string, std::string> legacy;
            legacy[p6 + "/" + sym.uuid] = aValue;

            for( int j : others )
                legacy[p6 + "/" + c.sc->symbols[(size_t) j].uuid] = aValue;

            const char* tok = isRef ? "reference" : isValue ? "value" : "footprint";
            patchLegacySymbolInstances( c, tok, legacy, isRef );
        }

        c.commit();
        return true;
    } );
}


bool SchSetLabelText( SchEditTarget& t, int aLabel, const std::string& aText, std::string& err )
{
    Ctx c( t );

    if( !c.Init( err ) || !checkIndex( aLabel, c.sc->labels.size(), err ) )
        return false;

    if( aText.empty() )
    {
        err = Tr( "The label needs a name" );
        return false;
    }

    const SchLabel& L = c.sc->labels[(size_t) aLabel];

    if( L.text == aText )
    {
        err = Tr( "No change" );
        return false;
    }

    const int di = c.docItem( L.item );

    if( di < 0 )
    {
        err = Tr( "Item not found in the file" );
        return false;
    }

    return runEdit( t, err, [&]()
    {
        c.begin( TrF( "Rename label {0}", { L.text } ) );
        ItemTree           tree( c.body( di ) );
        std::vector<Patch> p;
        setString( p, tree.root.arg( 0 ), aText );
        c.replace( di, tree.body, p );
        c.commit();
        return true;
    } );
}


bool SchAddWire( SchEditTarget& t, const std::vector<Pt>& aPoints, bool aBus, std::string& err )
{
    Ctx c( t );

    if( !c.Init( err ) )
        return false;

    std::vector<Pt> pts;

    for( const Pt& p : aPoints )
    {
        Pt q = roundIU( p );

        if( pts.empty() || !same( pts.back(), q ) )
            pts.push_back( q );
    }

    // drop points in the middle of a straight run
    for( size_t i = 1; i + 1 < pts.size(); )
    {
        const Pt& a = pts[i - 1];
        const Pt& b = pts[i];
        const Pt& n = pts[i + 1];
        const double cross = ( b.x - a.x ) * ( n.y - b.y ) - ( b.y - a.y ) * ( n.x - b.x );
        const double dot = ( b.x - a.x ) * ( n.x - b.x ) + ( b.y - a.y ) * ( n.y - b.y );

        if( std::fabs( cross ) < 1e-12 && dot > 0 )
            pts.erase( pts.begin() + (std::ptrdiff_t) i );
        else
            ++i;
    }

    if( pts.size() < 2 )
    {
        err = Tr( "A wire needs two different points" );
        return false;
    }

    return runEdit( t, err, [&]()
    {
        c.begin( aBus ? Tr( "Add bus" ) : Tr( "Add wire" ) );
        Geo             g = buildGeo( c );
        std::vector<Pt> touched;

        for( size_t i = 0; i + 1 < pts.size(); ++i )
        {
            // existing connection points along the new piece
            pointsOn( g, pts[i], pts[i + 1], touched );
            touched.push_back( pts[i] );
            touched.push_back( pts[i + 1] );

            GSeg s;
            s.a = pts[i];
            s.b = pts[i + 1];
            s.bus = aBus;
            g.segs.push_back( s );
        }

        fixJunctions( g, touched, true, false );
        writeGeo( c, g );
        c.commit();
        return true;
    } );
}


bool SchAddLabel( SchEditTarget& t, const Pt& aPos, const std::string& aText, SchLabelKind aKind, int aAngle,
                  std::string& err )
{
    Ctx c( t );

    if( !c.Init( err ) )
        return false;

    if( aText.empty() )
    {
        err = Tr( "The label needs a name" );
        return false;
    }

    aAngle = ( ( aAngle % 360 ) + 360 ) % 360;
    aAngle = ( aAngle + 45 ) / 90 * 90 % 360;

    return runEdit( t, err, [&]()
    {
        c.begin( aKind == SchLabelKind::GLOBAL         ? Tr( "Add global label" )
                 : aKind == SchLabelKind::HIERARCHICAL ? Tr( "Add hierarchical label" )
                                                       : Tr( "Add label" ) );

        // the text size the file's labels use (KiCad takes the project default)
        std::map<int64_t, int> sizes;

        for( const SchLabel& L : c.sc->labels )
            sizes[iu( L.attr.sizeY )]++;

        double size = 1.27;
        int    best = 0;

        for( const auto& [s, n] : sizes )
        {
            if( n > best && s > 0 )
            {
                best = n;
                size = (double) s / 1e4;
            }
        }

        const Pt p = roundIU( aPos );
        Geo      g = buildGeo( c );
        c.insert( labelText( c.style, aKind, aText, p, aAngle, size ) );

        // a label on crossing wires joins them: KiCad wants a junction there
        GAnchor a { p, aKind == SchLabelKind::LOCAL ? ( isBusLabel( aText ) ? GAnchor::BUS_LABEL : GAnchor::LABEL ) : GAnchor::PORT_LABEL, -1 };
        g.anchors.push_back( a );
        fixJunctions( g, { p }, true, false );
        writeGeo( c, g );
        c.commit();
        return true;
    } );
}


namespace
{

/// Numbers taken by the references that start with aPrefix, on every sheet of the hierarchy.
std::set<long> usedNumbers( const Schematic& aSch, const std::string& aPrefix )
{
    std::set<long> used;

    for( const SheetNode& node : aSch.sheets )
    {
        if( node.screen < 0 || node.screen >= (int) aSch.screens.size() )
            continue;

        for( const SchSymbol& s : aSch.screens[(size_t) node.screen].symbols )
        {
            const std::string ref = aSch.Reference( node, s );

            if( ref.size() <= aPrefix.size() || ref.compare( 0, aPrefix.size(), aPrefix ) != 0 )
                continue;

            const std::string digits = ref.substr( aPrefix.size() );

            if( digits.size() < 10 && digits.find_first_not_of( "0123456789" ) == std::string::npos )
                used.insert( std::stol( digits ) );
        }
    }

    return used;
}


/// The lowest free reference; KiCad writes the numbers of power symbols with a leading zero.
std::string nextReference( const std::string& aPrefix, std::set<long>& aUsed )
{
    return formatReference( aPrefix, nextFreeNumber( aUsed ) );
}


/// Project name in symbol instances: the one the files use, else the root sheet's file name.
std::string projectName( const ItemTree* aSymbol, const std::string& aRootFile )
{
    if( aSymbol )
    {
        if( N inst = aSymbol->root.find( "instances" ) )
        {
            if( N project = inst.find( "project" ) )
                return std::string( project.str( 0 ) );
        }
    }

    size_t      slash = aRootFile.find_last_of( "/\\" );
    std::string name = slash == std::string::npos ? aRootFile : aRootFile.substr( slash + 1 );
    size_t      dot = name.rfind( '.' );
    return dot == std::string::npos ? name : name.substr( 0, dot );
}


/// Where a point of the symbol ends up for a placing angle (symbol frame and sheet: Y down).
Pt turned( const Pt& p, int aAngle )
{
    switch( aAngle )
    {
    case 90:  return Pt( p.y, -p.x );
    case 180: return Pt( -p.x, -p.y );
    case 270: return Pt( -p.y, p.x );
    default:  return p;
    }
}


/// Put the library symbol among the sheet's copies, sorted by name as KiCad keeps them.
std::string withLibSymbol( const std::string& aLibSymbols, const Tokens& aSymbol, int aLevel )
{
    const ItemTree    tree( aLibSymbols );
    const std::string name = aSymbol.str( 0 );
    const std::string text = "\n" + std::string( (size_t) aLevel + 1, '\t' ) + FormatTokens( aSymbol, aLevel + 1 );
    size_t            at = tree.root.first().end();
    bool              any = false;

    for( N k = tree.root.first().next(); k; k = k.next() )
    {
        any = true;

        if( k.head() == "symbol" && std::string( k.str( 0 ) ) < name )
            at = k.end();
    }

    return aLibSymbols.substr( 0, at ) + text + ( any ? "" : "\n" + std::string( (size_t) aLevel, '\t' ) )
           + aLibSymbols.substr( at );
}

} // anonymous namespace


bool SchAddSymbol( SchEditTarget& t, const NewSymbol& aNew, std::string& err, std::string* aPlaced )
{
    Ctx c( t );

    if( !c.Init( err ) )
        return false;

    const int version = c.sc->version;

    if( version < SCH_KICAD_8 )
    {
        err = Tr( "This sheet was saved by KiCad 7 or older. Save it once in KiCad 8 or newer to add symbols." );
        return false;
    }

    return runEdit( t, err, [&]()
    {
        // ---- the library symbol, as this file would keep it
        const SymbolLibrary library( aNew.text );

        if( library.Symbols().empty() )
        {
            err = Tr( "Not a symbol library" );
            return false;
        }

        const std::string name = library.Symbols()[0].name;
        Tokens            lib = FlattenSymbol( name, [&]( const std::string& n ) { return library.Text( n ); } );

        if( !ConvertSymbol( lib, library.Version(), version ) )
        {
            err = TrF( "The symbol {0} needs a sheet saved by KiCad 10", { name } );
            return false;
        }

        const std::string libId = aNew.library.empty() ? name : aNew.library + ":" + name;
        std::string       key = libId; // name of the sheet's copy
        bool              known = false;
        RenameSymbol( lib, libId );
        const LibSymbol shape = ParseLibSymbol( lib, version );

        // another symbol of that name is on the sheet already: KiCad counts "R_1", "R_2" ...
        for( int n = 1;; ++n )
        {
            auto it = c.sc->libSymbols.find( key );

            if( it == c.sc->libSymbols.end() )
                break;

            if( SameSymbolShape( it->second, shape ) )
            {
                known = true;
                break;
            }

            key = name + "_" + std::to_string( n );
        }

        RenameSymbol( lib, key );

        if( aNew.unit < 1 || aNew.unit > std::max( 1, shape.unitCount ) )
        {
            err = Tr( "The symbol has no such unit" );
            return false;
        }

        // ---- references, one for every place the sheet is used
        const SymbolInfo info = ReadSymbolInfo( lib );
        std::string      prefix = info.reference.empty() ? "U" : info.reference;

        while( prefix.size() > 1 && ( std::isdigit( (unsigned char) prefix.back() ) || prefix.back() == '?' ) )
            prefix.pop_back();

        std::set<long> used = usedNumbers( c.sch, prefix );
        std::string    reference = aNew.reference;

        if( reference.empty() )
            reference = nextReference( prefix, used );
        else if( reference.compare( 0, prefix.size(), prefix ) == 0 )
            used.insert( std::strtol( reference.c_str() + prefix.size(), nullptr, 10 ) );

        // ---- the symbol on the sheet
        const int angle = ( ( aNew.angle % 360 + 360 ) % 360 + 45 ) / 90 * 90 % 360;
        Pt        pos = aNew.pos;

        if( aNew.findPlace )
        {
            const Pt  x = turned( Pt( 1, 0 ), angle ), y = turned( Pt( 0, 1 ), angle );
            SchSymbol there;
            there.transform = { (int) x.x, (int) y.x, (int) x.y, (int) y.y };
            pos = freePlace( c, symbolBounds( there, &shape, aNew.unit ), pos );
        }

        pos = roundIU( pos );

        auto      yesNo = [&]( const char* aKey, bool aDefault )
        {
            const Tokens*     k = lib.find( aKey );
            const std::string v = k ? k->str( 0 ) : std::string( aDefault ? "yes" : "no" );
            return Tokens::List( aKey, { v } );
        };

        Tokens sym = Tokens::List( "symbol" );

        if( key != libId )
            sym.add( Tokens::List( "lib_name", { QuoteString( key ) } ) );

        sym.add( Tokens::List( "lib_id", { QuoteString( libId ) } ) );
        sym.add( Tokens::List( "at", { num( pos.x ), num( pos.y ), std::to_string( angle ) } ) );
        sym.add( Tokens::List( "unit", { std::to_string( aNew.unit ) } ) );

        if( version >= SCH_BODY_STYLES )
            sym.add( Tokens::List( "body_style", { "1" } ) );

        // KiCad 7's "Sim.Enable" field: KiCad drops it from a placed symbol, and "0" excludes the
        // symbol from simulation
        bool simDisabled = false;

        for( const Tokens& k : lib.kids )
        {
            if( k.head() == "property" && k.kids.size() >= 3 && k.kids[1].text != "private"
                && k.str( 0 ) == "Sim.Enable" && k.str( 1 ) == "0" )
            {
                simDisabled = true;
            }
        }

        sym.add( simDisabled ? Tokens::List( "exclude_from_sim", { "yes" } ) : yesNo( "exclude_from_sim", false ) );
        sym.add( yesNo( "in_bom", true ) );
        sym.add( yesNo( "on_board", true ) );

        if( version >= SCH_FIELD_FLAGS )
            sym.add( yesNo( "in_pos_files", true ) );

        sym.add( Tokens::List( "dnp", { "no" } ) );
        sym.add( Tokens::List( "uuid", { QuoteString( newUuid() ) } ) );

        for( const Tokens& k : lib.kids )
        {
            if( k.head() != "property" || k.kids.size() < 3 || k.kids[1].text == "private" )
                continue;

            const std::string field = k.str( 0 );

            if( field.compare( 0, 3, "ki_" ) == 0 || field == "Sim.Enable" )
                continue;

            Tokens f = k;

            if( field == "Reference" )
                f.kids[2] = Tokens::Quoted( reference );
            else if( field == "Value" && !aNew.value.empty() )
                f.kids[2] = Tokens::Quoted( aNew.value );
            else if( field == "Footprint" && !aNew.footprint.empty() )
                f.kids[2] = Tokens::Quoted( aNew.footprint );

            if( Tokens* at = f.find( "at" ) )
            {
                const Pt    p = pos + turned( Pt( at->num( 0 ), -at->num( 1 ) ), angle );
                std::string turn = at->kids.size() > 3 ? at->kids[3].text : "0";
                *at = Tokens::List( "at", { num( p.x ), num( p.y ), turn } );
            }

            // KiCad writes "hide" of a placed symbol's field right after its position, of a
            // library field after the flags
            auto isHead = []( const char* aHead )
            {
                return [aHead]( const Tokens& aMember ) { return aMember.head() == aHead; };
            };
            auto at = std::find_if( f.kids.begin(), f.kids.end(), isHead( "at" ) );
            auto hide = std::find_if( f.kids.begin(), f.kids.end(), isHead( "hide" ) );

            if( at != f.kids.end() && hide != f.kids.end() && hide > at + 1 )
            {
                Tokens h = std::move( *hide );
                f.kids.erase( hide );
                f.kids.insert( at + 1, std::move( h ) );
            }

            sym.add( std::move( f ) );
        }

        std::vector<Pt> tips;

        for( const LibPin& pin : shape.pins )
        {
            if( shape.bodyStyleCount > 1 && pin.bodyStyle > 1 )
                continue;

            Tokens p = Tokens::List( "pin", { QuoteString( pin.number ) } );
            p.add( Tokens::List( "uuid", { QuoteString( newUuid() ) } ) );
            sym.add( std::move( p ) );

            if( pin.unit == 0 || pin.unit == aNew.unit )
                tips.push_back( roundIU( pos + turned( pin.pos, angle ) ) );
        }

        std::unique_ptr<ItemTree> sibling;

        for( const SchSymbol& s : c.sc->symbols )
        {
            if( c.docItem( s.item ) >= 0 && !s.instances.empty() )
            {
                sibling = std::make_unique<ItemTree>( c.body( c.docItem( s.item ) ) );
                break;
            }
        }

        const int rootFile = c.sch.screens[0].file;
        Tokens    project = Tokens::List(
                "project", { QuoteString( projectName( sibling.get(), rootFile >= 0 ? t.doc.FileName( (size_t) rootFile )
                                                                                    : std::string() ) ) } );

        for( const SheetNode& node : c.sch.sheets )
        {
            if( node.screen != c.node->screen )
                continue;

            const std::string sheetPath = "/" + c.sch.screens[0].uuid + ( node.path == "/" ? std::string() : node.path );
            const std::string ref = &node == c.node ? reference : nextReference( prefix, used );
            Tokens            path = Tokens::List( "path", { QuoteString( sheetPath ) } );
            path.add( Tokens::List( "reference", { QuoteString( ref ) } ) );
            path.add( Tokens::List( "unit", { std::to_string( aNew.unit ) } ) );
            project.add( std::move( path ) );
        }

        Tokens instances = Tokens::List( "instances" );
        instances.add( std::move( project ) );
        sym.add( std::move( instances ) );

        // ---- one undo step
        c.begin( TrF( "Add {0}", { reference } ) );

        if( !known )
        {
            const int li = findItem( t.doc, c.file, "lib_symbols" );

            if( li < 0 )
            {
                err = Tr( "Item not found in the file" );
                return false;
            }

            t.doc.Edit( c.file ).Replace( li, withLibSymbol( t.doc.Doc( (size_t) c.file ).Item( (size_t) li ).body, lib, 1 ) );
        }

        Geo g = buildGeo( c );
        c.insert( FormatTokens( sym, 1 ) );

        for( const Pt& p : tips )
            g.anchors.push_back( { p, GAnchor::PIN, (int) c.sc->symbols.size() } );

        cutBetweenPins( g, tips );
        fixJunctions( g, tips, true, false );
        writeGeo( c, g );
        c.commit();

        if( aPlaced )
            *aPlaced = reference;

        return true;
    } );
}


bool SchAddNoConnect( SchEditTarget& t, const Pt& aPos, std::string& err )
{
    Ctx c( t );

    if( !c.Init( err ) )
        return false;

    const Pt p = roundIU( aPos );

    for( const SchNoConnect& n : c.sc->noConnects )
    {
        if( same( roundIU( n.pos ), p ) )
        {
            err = Tr( "No change" );
            return false;
        }
    }

    return runEdit( t, err, [&]()
    {
        c.begin( Tr( "Add no-connect flag" ) );
        c.insert( noConnectText( c.style, p ) );
        c.commit();
        return true;
    } );
}


bool SchAddJunction( SchEditTarget& t, const Pt& aPos, std::string& err )
{
    Ctx c( t );

    if( !c.Init( err ) )
        return false;

    const Pt p = roundIU( aPos );

    for( const SchJunction& j : c.sc->junctions )
    {
        if( same( roundIU( j.pos ), p ) )
        {
            err = Tr( "No change" );
            return false;
        }
    }

    return runEdit( t, err, [&]()
    {
        c.begin( Tr( "Add junction" ) );
        Geo g = buildGeo( c );
        addJunction( g, p, true );
        writeGeo( c, g );
        c.commit();
        return true;
    } );
}


bool SchAnnotate( SchEditTarget& t, int aOrder, bool aReset, int* aChanged, std::string& err )
{
    if( aChanged )
        *aChanged = 0;

    Ctx c( t );

    if( !c.Init( err ) )
        return false;

    struct Entry
    {
        int         sheet = -1;
        int         screen = -1;
        int         symbol = -1;
        std::string oldRef;
        std::string prefix;
        long        oldNum = -1;
        std::string libId;
        std::string value;
        int         unit = 1;
        bool        multiUnit = false;
        Pt          pos;
        std::string uuid;
        std::string newRef;
    };

    std::vector<Entry>              entries;
    std::map<int, int>              screenUses;
    std::map<int, std::vector<int>> liveByFile;

    auto liveForFile = [&]( int aFile ) -> const std::vector<int>&
    {
        static const std::vector<int> empty;

        if( aFile < 0 || aFile >= (int) t.doc.FileCount() || !t.doc.FileEditable( (size_t) aFile ) )
            return empty;

        auto it = liveByFile.find( aFile );

        if( it == liveByFile.end() )
            it = liveByFile.emplace( aFile, t.doc.Doc( (size_t) aFile ).LiveItems() ).first;

        return it->second;
    };

    for( size_t si = 0; si < c.sch.sheets.size(); ++si )
    {
        const SheetNode& node = c.sch.sheets[si];

        if( node.screen < 0 || node.screen >= (int) c.sch.screens.size() )
            continue;

        screenUses[node.screen]++;
        const SchScreen& sc = c.sch.screens[(size_t) node.screen];

        for( size_t j = 0; j < sc.symbols.size(); ++j )
        {
            const SchSymbol& sym = sc.symbols[j];
            const LibSymbol* lib = c.sch.Lib( sc, sym );
            Entry            e;
            e.sheet = (int) si;
            e.screen = node.screen;
            e.symbol = (int) j;
            e.oldRef = c.sch.Reference( node, sym );
            splitReference( e.oldRef, e.prefix, e.oldNum );
            e.unit = c.sch.Unit( node, sym );
            e.multiUnit = ( lib && lib->unitCount > 1 ) || e.unit > 1;
            e.libId = e.multiUnit ? canonicalLibId( t.doc, sc, sym, liveForFile( sc.file ) ) : sym.libId;
            e.value = symbolValue( c.sch, node, sym );
            e.pos = sym.pos;
            e.uuid = sym.uuid;
            entries.push_back( std::move( e ) );
        }
    }

    const bool byY = aOrder != 0;

    std::sort( entries.begin(), entries.end(),
               [byY]( const Entry& a, const Entry& b )
               {
                   if( a.prefix != b.prefix )
                       return a.prefix < b.prefix;

                   if( a.sheet != b.sheet )
                       return a.sheet < b.sheet;

                   const int64_t ap = byY ? iu( a.pos.y ) : iu( a.pos.x );
                   const int64_t bp = byY ? iu( b.pos.y ) : iu( b.pos.x );

                   if( ap != bp )
                       return ap < bp;

                   const int64_t as = byY ? iu( a.pos.x ) : iu( a.pos.y );
                   const int64_t bs = byY ? iu( b.pos.x ) : iu( b.pos.y );

                   if( as != bs )
                       return as < bs;

                   if( a.uuid != b.uuid )
                       return a.uuid < b.uuid;

                   return a.symbol < b.symbol;
               } );

    using PkgKey = std::tuple<std::string, std::string, std::string>;
    std::map<std::string, std::set<long>>                 used;
    std::map<PkgKey, std::map<long, std::set<int>>>       packages;
    std::map<std::pair<std::string, long>, std::set<int>> takenUnits;

    if( !aReset )
    {
        for( Entry& e : entries )
        {
            if( e.oldNum < 0 )
                continue;

            // a reference given twice keeps its number only the first time (in sort order); a
            // unit may share its number only with other units of its part
            auto       taken = takenUnits.find( { e.prefix, e.oldNum } );
            const bool numberUsed = used[e.prefix].count( e.oldNum ) > 0;

            if( e.multiUnit ? ( numberUsed && ( taken == takenUnits.end() || taken->second.count( e.unit ) ) )
                            : numberUsed )
            {
                continue;
            }

            e.newRef = e.oldRef;
            used[e.prefix].insert( e.oldNum );

            if( e.multiUnit )
            {
                packages[{ e.prefix, e.libId, e.value }][e.oldNum].insert( e.unit );
                takenUnits[{ e.prefix, e.oldNum }].insert( e.unit );
            }
        }
    }

    for( Entry& e : entries )
    {
        if( !e.newRef.empty() )
            continue;

        if( !e.multiUnit )
        {
            e.newRef = formatReference( e.prefix, nextFreeNumber( used[e.prefix] ) );
            continue;
        }

        auto& pkgs = packages[{ e.prefix, e.libId, e.value }];
        long  chosen = -1;

        for( auto& [num, units] : pkgs )
        {
            if( !units.count( e.unit ) && !takenUnits[{ e.prefix, num }].count( e.unit ) )
            {
                chosen = num;
                units.insert( e.unit );
                takenUnits[{ e.prefix, num }].insert( e.unit );
                break;
            }
        }

        if( chosen < 0 )
        {
            chosen = nextFreeNumber( used[e.prefix] );
            pkgs[chosen].insert( e.unit );
            takenUnits[{ e.prefix, chosen }].insert( e.unit );
        }

        e.newRef = formatReference( e.prefix, chosen );
    }

    int                                                  count = 0;
    std::map<std::pair<int, int>, std::vector<RefPatch>> bySymbol;
    std::map<std::string, std::string>                   legacy;
    const std::string                                    rootUuid = c.sch.screens[0].uuid;

    for( const Entry& e : entries )
    {
        if( e.newRef == e.oldRef )
            continue;

        ++count;
        const SheetNode&  node = c.sch.sheets[(size_t) e.sheet];
        const std::string p6 = node.path == "/" ? std::string() : node.path;
        const std::string p7 = "/" + rootUuid + p6;
        bySymbol[{ e.screen, e.symbol }].push_back( { p7, p6, e.newRef } );
        legacy[p6 + "/" + e.uuid] = e.newRef;
    }

    // nothing to number: success without an undo step, *aChanged stays 0
    if( count == 0 )
        return true;

    for( const auto& [symKey, changes] : bySymbol )
    {
        const SchScreen& sc = c.sch.screens[(size_t) symKey.first];
        const int        file = sc.file;

        if( file < 0 || file >= (int) t.doc.FileCount() || !t.doc.FileEditable( (size_t) file ) )
        {
            err = Tr( "Item not found in the file" );
            return false;
        }

        const std::vector<int>& live = liveForFile( file );
        const int               ord = sc.symbols[(size_t) symKey.second].item;

        if( ord < 0 || ord >= (int) live.size() )
        {
            err = Tr( "Item not found in the file" );
            return false;
        }
    }

    return runEdit( t, err, [&]()
    {
        c.begin( TrF( "Annotate symbols: {0}", { std::to_string( count ) } ) );

        for( const auto& [symKey, changes] : bySymbol )
        {
            const SchScreen&   sc = c.sch.screens[(size_t) symKey.first];
            const int          file = sc.file;
            const int          di = liveByFile[file][(size_t) sc.symbols[(size_t) symKey.second].item];
            ItemTree           tree( t.doc.Doc( (size_t) file ).Item( (size_t) di ).body );
            std::vector<Patch> p;
            patchSymbolReferences( tree, changes, screenUses[symKey.first] == 1, p );
            c.replace( di, tree.body, p, file );
        }

        patchLegacySymbolInstances( c, "reference", legacy, true );
        c.commit();

        if( aChanged )
            *aChanged = count;

        return true;
    } );
}


// ================================================================================================
// Pencil routing
// ================================================================================================

namespace
{

struct Snap
{
    Pt        p;
    SchAnchor kind = SchAnchor::NONE;
};

double segDist( const Pt& p, const Pt& a, const Pt& b, Pt* aFoot = nullptr )
{
    const double dx = b.x - a.x, dy = b.y - a.y, len2 = dx * dx + dy * dy;
    double       u = len2 > 0 ? ( ( p.x - a.x ) * dx + ( p.y - a.y ) * dy ) / len2 : 0.0;
    u = std::max( 0.0, std::min( 1.0, u ) );
    Pt f( a.x + u * dx, a.y + u * dy );

    if( aFoot )
        *aFoot = f;

    return dist( p, f );
}


double gridSnap( double v, double aGrid )
{
    return roundIU( std::round( v / aGrid ) * aGrid );
}


Snap snapEnd( const Ctx& c, const Geo& g, const Pt& p, double aGrid, double aRadius )
{
    Snap   best;
    double bestD = aRadius;
    int    bestRank = 99;

    auto offer = [&]( const Pt& q, SchAnchor k, int aRank )
    {
        double dd = dist( p, q );

        if( dd < bestD - 1e-9 || ( dd <= bestD + 1e-9 && aRank < bestRank ) )
        {
            if( dd <= aRadius )
            {
                best = { q, k };
                bestD = dd;
                bestRank = aRank;
            }
        }
    };

    for( const GAnchor& a : g.anchors )
    {
        switch( a.kind )
        {
        case GAnchor::PIN: offer( a.p, SchAnchor::PIN, 0 ); break;
        case GAnchor::SHEET_PIN: offer( a.p, SchAnchor::SHEET_PIN, 1 ); break;
        case GAnchor::LABEL:
        case GAnchor::BUS_LABEL:
        case GAnchor::PORT_LABEL: offer( a.p, SchAnchor::LABEL, 3 ); break;
        case GAnchor::ENTRY: offer( a.p, SchAnchor::BUS_ENTRY, 4 ); break;
        case GAnchor::NO_CONNECT: break;
        }
    }

    for( const GJunction& j : g.juncs )
        offer( j.p, SchAnchor::JUNCTION, 1 );

    for( const GSeg& s : g.segs )
    {
        if( !alive( s ) || s.bus )
            continue;

        offer( s.a, SchAnchor::WIRE_END, 2 );
        offer( s.b, SchAnchor::WIRE_END, 2 );
    }

    if( best.kind != SchAnchor::NONE )
        return best;

    // a point on a wire: on the grid along it where it runs straight
    double wireD = aRadius;

    for( const GSeg& s : g.segs )
    {
        if( !alive( s ) || s.bus )
            continue;

        Pt     foot;
        double dd = segDist( p, s.a, s.b, &foot );

        if( dd > wireD )
            continue;

        Pt q = roundIU( foot );

        if( horizontal( s.a, s.b ) )
        {
            double x = gridSnap( foot.x, aGrid );
            double lo = std::min( s.a.x, s.b.x ), hi = std::max( s.a.x, s.b.x );

            if( x > lo + 1e-9 && x < hi - 1e-9 )
                q = Pt( x, s.a.y );
        }
        else if( vertical( s.a, s.b ) )
        {
            double y = gridSnap( foot.y, aGrid );
            double lo = std::min( s.a.y, s.b.y ), hi = std::max( s.a.y, s.b.y );

            if( y > lo + 1e-9 && y < hi - 1e-9 )
                q = Pt( s.a.x, y );
        }

        wireD = dd;
        best = { q, inside( q, s.a, s.b ) ? SchAnchor::WIRE : SchAnchor::WIRE_END };
    }

    if( best.kind != SchAnchor::NONE )
        return best;

    return { Pt( gridSnap( p.x, aGrid ), gridSnap( p.y, aGrid ) ), SchAnchor::NONE };
}


double polyDist( const Pt& p, const std::vector<Pt>& aPoly )
{
    double best = 1e300;

    for( size_t i = 0; i + 1 < aPoly.size(); ++i )
        best = std::min( best, segDist( p, aPoly[i], aPoly[i + 1] ) );

    return best;
}


double median( std::vector<double> v )
{
    if( v.empty() )
        return 0.0;

    std::sort( v.begin(), v.end() );
    return v[v.size() / 2];
}

// ---- schematic clipboard (KiCad 10 copy / paste) ---------------------------------------------

std::string normalizeLF( std::string aText )
{
    std::string out;
    out.reserve( aText.size() );

    for( size_t i = 0; i < aText.size(); ++i )
    {
        if( aText[i] == '\r' )
        {
            if( i + 1 < aText.size() && aText[i + 1] == '\n' )
                ++i;

            out.push_back( '\n' );
        }
        else
        {
            out.push_back( aText[i] );
        }
    }

    return out;
}


/// Convert legacy "~" empty placeholders (pre-20250318 files) to "" so clipboard text is
/// KiCad 10 native and parses identically across KiCad 6..10 target files.
void stripTildeEmpty( N aNode, bool aLibSymbol, std::vector<Patch>& aPatches )
{
    for( N c = aNode.first(); c; c = c.next() )
    {
        if( !c.isList() )
            continue;

        std::string_view h = c.head();

        if( h == "property" )
        {
            if( N val = c.arg( 1 ); val && val.isAtom() && val.text() == "~" )
                setString( aPatches, val, std::string() );

            continue;
        }

        if( !aLibSymbol && ( h == "value" || h == "footprint" ) )
        {
            if( N val = c.arg( 0 ); val && val.isAtom() && val.text() == "~" )
                setString( aPatches, val, std::string() );

            continue;
        }

        if( aLibSymbol && h == "pin" )
        {
            for( N k = c.first().next(); k; k = k.next() )
            {
                if( k.isList() && ( k.head() == "name" || k.head() == "number" ) )
                {
                    if( N val = k.arg( 0 ); val && val.isAtom() && val.text() == "~" )
                        setString( aPatches, val, std::string() );
                }
            }

            continue;
        }

        stripTildeEmpty( c, aLibSymbol, aPatches );
    }
}


/// KiCad 7+ sheet path ("/<root-uuid>" or "/<root-uuid>/<sheet-uuid>...").
std::string sheetPath7( const Schematic& aSch, const SheetNode& aNode )
{
    const std::string rootUuid = aSch.screens.empty() ? std::string() : aSch.screens[0].uuid;
    return "/" + rootUuid + ( aNode.path == "/" ? std::string() : aNode.path );
}


/// Project name of a schematic: taken from an existing symbol's (instances (project ...)) on
/// the current or another sheet, else the root file's stem.
std::string schematicProjectName( const Ctx& c )
{
    auto fromScreen = [&]( const SchScreen& sc ) -> std::string
    {
        if( sc.file < 0 || sc.file >= (int) c.t.doc.FileCount() || !c.t.doc.FileEditable( (size_t) sc.file ) )
            return std::string();

        const std::vector<int> live = c.t.doc.Doc( (size_t) sc.file ).LiveItems();

        for( const SchSymbol& s : sc.symbols )
        {
            if( s.item < 0 || s.item >= (int) live.size() || s.instances.empty() )
                continue;

            ItemTree tree( c.t.doc.Doc( (size_t) sc.file ).Item( (size_t) live[(size_t) s.item] ).body );

            if( N inst = tree.root.find( "instances" ) )
            {
                if( N proj = inst.find( "project" ) )
                    return std::string( proj.str( 0 ) );
            }
        }

        for( const SchSheet& sh : sc.sheets )
        {
            if( sh.item < 0 || sh.item >= (int) live.size() || sh.pages.empty() )
                continue;

            ItemTree tree( c.t.doc.Doc( (size_t) sc.file ).Item( (size_t) live[(size_t) sh.item] ).body );

            if( N inst = tree.root.find( "instances" ) )
            {
                if( N proj = inst.find( "project" ) )
                    return std::string( proj.str( 0 ) );
            }
        }

        return std::string();
    };

    if( std::string p = fromScreen( *c.sc ); !p.empty() )
        return p;

    for( const SchScreen& sc : c.sch.screens )
    {
        if( &sc == c.sc )
            continue;

        if( std::string p = fromScreen( sc ); !p.empty() )
            return p;
    }

    const int         rootFile = c.sch.screens.empty() ? -1 : c.sch.screens[0].file;
    const std::string rf = rootFile >= 0 ? c.t.doc.FileName( (size_t) rootFile ) : std::string();
    return projectName( nullptr, rf );
}


/// Replace every (uuid ...) node at any depth inside a pasted item (skipped inside instances).
void replaceAllUuids( N aNode, const Style& aStyle, std::vector<Patch>& aPatches, std::string* aTopOld = nullptr,
                      std::string* aTopNew = nullptr, bool aTopLevel = true )
{
    for( N c = aNode.first(); c; c = c.next() )
    {
        if( !c.isList() )
            continue;

        std::string_view h = c.head();

        if( h == "instances" )
            continue;

        if( h == "uuid" )
        {
            if( N u = c.arg( 0 ); u && u.isAtom() )
            {
                const std::string fresh = newUuid();

                if( aTopLevel && aTopOld && aTopOld->empty() )
                {
                    *aTopOld = std::string( u.text() );

                    if( aTopNew )
                        *aTopNew = fresh;
                }

                aPatches.push_back( { u.begin(), u.end(), aStyle.multiline ? QuoteString( fresh ) : fresh } );
            }

            continue;
        }

        replaceAllUuids( c, aStyle, aPatches, nullptr, nullptr, false );
    }
}


bool isPasteableSchItem( std::string_view h )
{
    return h == "symbol" || h == "wire" || h == "bus" || h == "bus_entry" || h == "junction" || h == "no_connect"
           || h == "label" || h == "global_label" || h == "hierarchical_label" || h == "directive_label"
           || h == "netclass_flag" || h == "text" || h == "text_box" || h == "polyline" || h == "rectangle"
           || h == "circle" || h == "arc" || h == "bezier" || h == "rule_area" || h == "image" || h == "table"
           || h == "sheet" || h == "group";
}


bool sameLibSymbol( const LibSymbol& a, const LibSymbol& b )
{
    return SameSymbolShape( a, b ) && a.bodyStyleCount == b.bodyStyleCount && a.showPinNames == b.showPinNames
           && a.showPinNumbers == b.showPinNumbers
           && a.duplicatePinNumbersAreJumpers == b.duplicatePinNumbersAreJumpers
           && a.jumperPinGroups == b.jumperPinGroups && iu( a.pinNameOffset ) == iu( b.pinNameOffset );
}


/// Insert a raw "(symbol "NAME" ...)" body into "(lib_symbols ...)" sorted by name.
std::string withLibSymbolRaw( const std::string& aLibSymbols, const std::string& aName, const std::string& aBody,
                              int aLevel )
{
    const ItemTree    tree( aLibSymbols );
    const std::string text = "\n" + std::string( (size_t) aLevel + 1, '\t' ) + aBody;
    size_t            at = tree.root.first().end();
    bool              any = false;

    for( N k = tree.root.first().next(); k; k = k.next() )
    {
        any = true;

        if( k.head() == "symbol" && std::string( k.str( 0 ) ) < aName )
            at = k.end();
    }

    return aLibSymbols.substr( 0, at ) + text + ( any ? "" : "\n" + std::string( (size_t) aLevel, '\t' ) )
           + aLibSymbols.substr( at );
}


/// Format a symbol's (instances ...) block for a list of (path, reference, unit, variants).
struct InstEntry
{
    std::string              path;
    std::string              reference;
    int                      unit = 1;
    std::vector<std::string> variants;
};

std::string formatSymbolInstances( const Style& aStyle, const std::string& aProject,
                                   const std::vector<InstEntry>& aEntries )
{
    if( !aStyle.multiline )
    {
        std::string s = "(instances (project " + QuoteString( aProject );

        for( const InstEntry& e : aEntries )
        {
            s += " (path " + QuoteString( e.path ) + " (reference " + QuoteString( e.reference ) + ") (unit "
                 + std::to_string( e.unit ) + ")";

            for( const std::string& v : e.variants )
                s += " " + v;

            s += ")";
        }

        s += "))";
        return s;
    }

    std::string s = "(instances\n" + aStyle.in( 2 ) + "(project " + QuoteString( aProject );

    for( const InstEntry& e : aEntries )
    {
        s += "\n" + aStyle.in( 3 ) + "(path " + QuoteString( e.path ) + "\n" + aStyle.in( 4 ) + "(reference "
             + QuoteString( e.reference ) + ")\n" + aStyle.in( 4 ) + "(unit " + std::to_string( e.unit ) + ")";

        for( const std::string& v : e.variants )
            s += "\n" + aStyle.in( 4 ) + v;

        s += "\n" + aStyle.in( 3 ) + ")";
    }

    s += "\n" + aStyle.in( 2 ) + ")\n" + aStyle.in( 1 ) + ")";
    return s;
}


std::string formatSheetInstances( const Style& aStyle, const std::string& aProject,
                                  const std::vector<std::pair<std::string, std::string>>& aPaths )
{
    if( !aStyle.multiline )
    {
        std::string s = "(instances (project " + QuoteString( aProject );

        for( const auto& [path, page] : aPaths )
            s += " (path " + QuoteString( path ) + " (page " + QuoteString( page ) + "))";

        s += "))";
        return s;
    }

    std::string s = "(instances\n" + aStyle.in( 2 ) + "(project " + QuoteString( aProject );

    for( const auto& [path, page] : aPaths )
    {
        s += "\n" + aStyle.in( 3 ) + "(path " + QuoteString( path ) + "\n" + aStyle.in( 4 ) + "(page "
             + QuoteString( page ) + ")\n" + aStyle.in( 3 ) + ")";
    }

    s += "\n" + aStyle.in( 2 ) + ")\n" + aStyle.in( 1 ) + ")";
    return s;
}


/// Canonical library ID from a symbol's S-expression (strips a matching "_N" suffix from lib_id
/// when lib_name is set).
std::string canonicalLibIdFromTree( N aRoot )
{
    N idNode = aRoot.find( "lib_id" );

    if( !idNode )
        return std::string();

    std::string libId( idNode.str( 0 ) );
    N           nameNode = aRoot.find( "lib_name" );

    if( !nameNode )
        return libId;

    const std::string libName( nameNode.str( 0 ) );
    const size_t      colon = libId.find( ':' );
    const std::string part = colon == std::string::npos ? libId : libId.substr( colon + 1 );

    if( part == libName )
    {
        size_t under = libId.rfind( '_' );

        if( under != std::string::npos && under + 1 < libId.size()
            && libId.find_first_not_of( "0123456789", under + 1 ) == std::string::npos )
        {
            libId.resize( under );
        }
    }

    return libId;
}


/// Existing symbol occupancy for one reference number (mirrors KiCad's REFDES_TRACKER).
struct RefSlot
{
    std::string libId;
    std::string value;
    int         unit = 1;
};

using RefTracker = std::map<std::string, std::map<long, std::vector<RefSlot>>>;

/// Smallest number >= aMinNum free for a single-unit symbol or compatible with all aReqUnits.
long findUnusedRefNumber( const RefTracker& aTracker, const std::string& aPrefix, long aMinNum, bool aMultiUnit,
                          const std::string& aLibId, const std::string& aValue, const std::set<int>& aReqUnits )
{
    long       cand = std::max<long>( 1, aMinNum );
    const auto pit = aTracker.find( aPrefix );

    if( pit == aTracker.end() )
        return cand;

    const auto& byNum = pit->second;

    for( ;; ++cand )
    {
        auto it = byNum.find( cand );

        if( it == byNum.end() )
            return cand;

        if( !aMultiUnit || aReqUnits.empty() )
            continue;

        bool ok = true;

        for( const RefSlot& slot : it->second )
        {
            if( slot.libId != aLibId || slot.value != aValue || aReqUnits.count( slot.unit ) )
            {
                ok = false;
                break;
            }
        }

        if( ok )
            return cand;
    }
}


/// Resolve a sub-sheet filename relative to aParentFile inside aDoc (-1 if missing).
int findSubSheetFile( const SchDocument& aDoc, const std::string& aParentFile, const std::string& aSheetFile )
{
    auto norm = []( std::string p )
    {
        std::replace( p.begin(), p.end(), '\\', '/' );
        std::vector<std::string> parts;
        size_t                   s = 0;

        while( s <= p.size() )
        {
            size_t      e = p.find( '/', s );
            std::string part = p.substr( s, e == std::string::npos ? std::string::npos : e - s );

            if( part == ".." && !parts.empty() && parts.back() != ".." )
                parts.pop_back();
            else if( !part.empty() && part != "." )
                parts.push_back( part );

            if( e == std::string::npos )
                break;

            s = e + 1;
        }

        std::string out;

        for( size_t i = 0; i < parts.size(); ++i )
        {
            if( i )
                out.push_back( '/' );

            out += parts[i];
        }

        return out;
    };

    auto lowerBase = []( const std::string& p )
    {
        size_t      sl = p.find_last_of( "/\\" );
        std::string b = sl == std::string::npos ? p : p.substr( sl + 1 );

        for( char& ch : b )
            ch = (char) std::tolower( (unsigned char) ch );

        return b;
    };

    size_t            sl = aParentFile.find_last_of( "/\\" );
    const std::string dir = sl == std::string::npos ? std::string() : aParentFile.substr( 0, sl + 1 );
    const std::string wantPath = norm( dir + aSheetFile );

    for( size_t i = 0; i < aDoc.FileCount(); ++i )
    {
        if( norm( aDoc.FileName( i ) ) == wantPath )
            return (int) i;
    }

    const std::string wantBase = lowerBase( aSheetFile );

    for( size_t i = 0; i < aDoc.FileCount(); ++i )
    {
        if( lowerBase( aDoc.FileName( i ) ) == wantBase )
            return (int) i;
    }

    return -1;
}


/// Collect all file indices reachable from aFile (including aFile) for recursion checks.
void collectDescendantFiles( const SchDocument& aDoc, const Schematic& aSch, int aFile, std::set<int>& aVisited )
{
    if( aFile < 0 || aFile >= (int) aDoc.FileCount() || !aVisited.insert( aFile ).second )
        return;

    for( const SchScreen& sc : aSch.screens )
    {
        if( sc.file != aFile )
            continue;

        for( const SchSheet& sh : sc.sheets )
        {
            int child = findSubSheetFile( aDoc, sc.fileName, sh.file );

            if( child >= 0 )
                collectDescendantFiles( aDoc, aSch, child, aVisited );
        }

        return;
    }

    if( !aDoc.FileEditable( (size_t) aFile ) )
        return;

    SchScreen tmp;
    tmp.fileName = aDoc.FileName( (size_t) aFile );
    const std::string txt = aDoc.FileText( (size_t) aFile );

    try
    {
        ParseSchematicFile( tmp, txt.data(), txt.size() );
    }
    catch( ... )
    {
        return;
    }

    for( const SchSheet& sh : tmp.sheets )
    {
        int child = findSubSheetFile( aDoc, tmp.fileName, sh.file );

        if( child >= 0 )
            collectDescendantFiles( aDoc, aSch, child, aVisited );
    }
}


/// Allocate the lowest positive integer page number not yet in aUsedPages.
std::string nextFreePage( std::set<std::string>& aUsedPages )
{
    for( int p = 1;; ++p )
    {
        std::string s = std::to_string( p );

        if( aUsedPages.insert( s ).second )
            return s;
    }
}


/// Append a new (path ...) entry inside a symbol or sheet's (instances ...) block.
void appendInstancePath( const ItemTree& aTree, const Style& aStyle, const std::string& aProject,
                         const std::string& aPathBlock, bool aIsSymbol, const InstEntry* aSymEntry,
                         const std::pair<std::string, std::string>* aSheetEntry, std::vector<Patch>& aPatches )
{
    N inst = aTree.root.find( "instances" );

    if( inst )
    {
        N matchProj;
        inst.each( "project",
                   [&]( N proj )
                   {
                       if( !matchProj && proj.str( 0 ) == aProject )
                           matchProj = proj;
                   } );

        if( matchProj )
        {
            size_t      at = matchProj.end() - 1;
            std::string ins = aStyle.multiline ? ( "\n" + aStyle.in( 3 ) + aPathBlock + "\n" + aStyle.in( 2 ) )
                                               : ( " " + aPathBlock );

            // If closing paren already has leading indentation on its own line, insert before that whitespace.
            if( aStyle.multiline )
            {
                size_t ws = wsStart( aTree.body, at );
                at = ws;
                ins = "\n" + aStyle.in( 3 ) + aPathBlock;
            }

            aPatches.push_back( { at, at, ins } );
            return;
        }

        // Insert a new (project ...) inside (instances ...).
        std::string projBlock;

        if( aStyle.multiline )
            projBlock = "\n" + aStyle.in( 2 ) + "(project " + QuoteString( aProject ) + "\n" + aStyle.in( 3 )
                        + aPathBlock + "\n" + aStyle.in( 2 ) + ")";
        else
            projBlock = " (project " + QuoteString( aProject ) + " " + aPathBlock + ")";

        size_t at = aStyle.multiline ? wsStart( aTree.body, inst.end() - 1 ) : inst.end() - 1;
        aPatches.push_back( { at, at, projBlock } );
        return;
    }

    // No (instances ...) yet: add one before the closing parenthesis.
    std::string block;

    if( aIsSymbol && aSymEntry )
        block = formatSymbolInstances( aStyle, aProject, { *aSymEntry } );
    else if( !aIsSymbol && aSheetEntry )
        block = formatSheetInstances( aStyle, aProject, { *aSheetEntry } );

    size_t      at = aStyle.multiline ? wsStart( aTree.body, aTree.root.end() - 1 ) : aTree.root.end() - 1;
    std::string prefix = aStyle.multiline ? ( "\n" + aStyle.in( 1 ) ) : " ";
    aPatches.push_back( { at, at, prefix + block } );
}

} // anonymous namespace


bool SchCopyItems( SchEditTarget& t, const std::vector<SchItemRef>& aItems, double aX, double aY, std::string& aOut,
                   std::string& aError )
{
    aOut.clear();
    Ctx c( t );

    if( !c.Init( aError ) )
        return false;

    Sel sel;

    if( !resolve( c, aItems, sel, /*aPinIsOwner=*/true, aError ) || sel.empty() )
        return false;

    const Pt origin( roundIU( std::round( aX / SCH_GRID ) * SCH_GRID ),
                     roundIU( std::round( aY / SCH_GRID ) * SCH_GRID ) );
    const Pt delta( -origin.x, -origin.y );

    // Collect distinct file-item ordinals in file order, plus symbol index for symbol items.
    std::map<int, int> ordinalToSymbol; // parse ordinal -> symbol index (-1 if not a symbol)

    auto addOrdinal = [&]( int aOrd, int aSymIdx )
    {
        if( aOrd < 0 || c.docItem( aOrd ) < 0 )
            return;

        auto it = ordinalToSymbol.find( aOrd );

        if( it == ordinalToSymbol.end() )
            ordinalToSymbol[aOrd] = aSymIdx;
    };

    for( int s : sel.symbols )
        addOrdinal( c.sc->symbols[(size_t) s].item, s );

    for( int i : sel.lines )
        addOrdinal( c.sc->lines[(size_t) i].item, -1 );

    for( int i : sel.junctions )
        addOrdinal( c.sc->junctions[(size_t) i].item, -1 );

    for( int i : sel.labels )
        addOrdinal( c.sc->labels[(size_t) i].item, -1 );

    for( int i : sel.sheets )
        addOrdinal( c.sc->sheets[(size_t) i].item, -1 );

    for( int i : sel.texts )
        addOrdinal( c.sc->texts[(size_t) i].item, -1 );

    for( int i : sel.graphics )
        addOrdinal( c.sc->graphics[(size_t) i].item, -1 );

    for( int i : sel.images )
        addOrdinal( c.sc->images[(size_t) i].item, -1 );

    for( int i : sel.noConnects )
        addOrdinal( c.sc->noConnects[(size_t) i].item, -1 );

    for( int i : sel.entries )
        addOrdinal( c.sc->busEntries[(size_t) i].item, -1 );

    if( ordinalToSymbol.empty() )
        return false;

    // Collect needed library symbol keys (lib_name if present, else lib_id).
    std::set<std::string> neededLibs;

    for( int s : sel.symbols )
        neededLibs.insert( c.sc->symbols[(size_t) s].libId );

    const std::string p7 = sheetPath7( c.sch, *c.node );
    const std::string p6 = c.node->path == "/" ? std::string() : c.node->path;
    const std::string projName = schematicProjectName( c );
    const bool        legacyTilde = c.sc->version > 0 && c.sc->version < SCH_EMPTY_TEXT;

    std::string out;

    // Emit (lib_symbols ...) first, as KiCad 10 does.
    if( !neededLibs.empty() )
    {
        const int li = findItem( t.doc, c.file, "lib_symbols" );

        if( li >= 0 )
        {
            const ItemTree           libTree( c.body( li ) );
            std::vector<std::string> copiedLibs;

            for( N k = libTree.root.first().next(); k; k = k.next() )
            {
                if( !k.isList() || k.head() != "symbol" )
                    continue;

                const std::string symName( k.str( 0 ) );

                if( !neededLibs.count( symName ) )
                    continue;

                std::string raw = libTree.body.substr( k.begin(), k.end() - k.begin() );

                if( legacyTilde )
                {
                    ItemTree           st( raw );
                    std::vector<Patch> patches;
                    stripTildeEmpty( st.root, true, patches );
                    raw = applyPatches( st.body, patches );
                }

                copiedLibs.push_back( normalizeLF( std::move( raw ) ) );
            }

            if( !copiedLibs.empty() )
            {
                out += "(lib_symbols\n";

                for( const std::string& ls : copiedLibs )
                    out += "\t" + ls + "\n";

                out += ")\n";
            }
        }
    }

    // Emit each copied item in file order, shifted by (-gx, -gy).
    for( const auto& [ord, symIdx] : ordinalToSymbol )
    {
        const int          di = c.docItem( ord );
        const ItemTree     tree( c.body( di ) );
        std::vector<Patch> patches;

        translateNodes( tree.root, delta, patches );

        if( legacyTilde )
            stripTildeEmpty( tree.root, false, patches );

        if( symIdx >= 0 )
        {
            const SchSymbol& sym = c.sc->symbols[(size_t) symIdx];
            std::string      activeRef = c.sch.Reference( *c.node, sym );
            int              activeUnit = c.sch.Unit( *c.node, sym );

            // When a shared sub-sheet is opened standalone (no instance matches p7/p6),
            // match KiCad's ordinal fallback: use the first instance's reference and unit.
            bool hasPathMatch = false;

            for( const SymbolInstance& in : sym.instances )
            {
                if( in.path == p7 || in.path == p6 || ( p6.empty() && in.path == "/" ) )
                {
                    hasPathMatch = true;
                    break;
                }
            }

            if( !hasPathMatch && !sym.instances.empty() )
            {
                if( !sym.instances[0].reference.empty() )
                    activeRef = sym.instances[0].reference;

                activeUnit = std::max( 1, sym.instances[0].unit );
            }

            // Match KiCad's clipboard copy: Reference, Value/Footprint overrides (KiCad 6), unit,
            // and instances relative to the open sheet path ("/").
            tree.root.each( "property",
                            [&]( N prop )
                            {
                                std::string_view pname = prop.str( 0 );

                                if( pname == "Reference" )
                                    setString( patches, prop.arg( 1 ), activeRef );
                                else if( pname == "Value" || pname == "Footprint" )
                                {
                                    for( const SchField& f : sym.fields )
                                    {
                                        if( f.name == pname )
                                        {
                                            const std::string fv = c.sch.FieldValue( *c.node, sym, f );

                                            if( fv != f.value )
                                                setString( patches, prop.arg( 1 ), fv );

                                            break;
                                        }
                                    }
                                }
                            } );

            if( N u = tree.root.find( "unit" ); u && u.arg( 0 ) && u.arg( 0 ).isNumber()
                && u.integer( 0 ) != activeUnit )
            {
                patches.push_back( { u.arg( 0 ).begin(), u.arg( 0 ).end(), std::to_string( activeUnit ) } );
            }

            if( N inst = tree.root.find( "instances" ) )
            {
                // Count total path nodes and look for the open sheet's instance.
                std::vector<N> allPaths;
                N              matchedPath;
                int            projCount = 0;

                inst.each( "project",
                           [&]( N proj )
                           {
                               ++projCount;
                               proj.each( "path",
                                          [&]( N path )
                                          {
                                              allPaths.push_back( path );
                                              std::string_view v = path.str( 0 );

                                              if( !matchedPath
                                                  && ( v == p7 || v == p6 || ( p6.empty() && v == "/" ) ) )
                                              {
                                                  matchedPath = path;
                                              }
                                          } );
                           } );

                if( projCount == 1 && allPaths.size() == 1 && matchedPath )
                {
                    // Single instance matching the open sheet: patch path in place to "/" (lossless).
                    setString( patches, matchedPath.arg( 0 ), "/" );

                    if( N r = matchedPath.find( "reference" ) )
                        setString( patches, r.arg( 0 ), activeRef );

                    if( N u = matchedPath.find( "unit" ); u && u.arg( 0 ) && u.arg( 0 ).isNumber()
                        && u.integer( 0 ) != activeUnit )
                    {
                        patches.push_back( { u.arg( 0 ).begin(), u.arg( 0 ).end(), std::to_string( activeUnit ) } );
                    }
                }
                else
                {
                    // Multiple instances or shared sheet: write a clean "/" instance for the open sheet,
                    // keeping any variant overrides from the matched instance.
                    InstEntry e;
                    e.path = "/";
                    e.reference = activeRef;
                    e.unit = activeUnit;

                    if( matchedPath )
                    {
                        matchedPath.each( "variant",
                                          [&]( N v )
                                          { e.variants.push_back( tree.body.substr( v.begin(), v.end() - v.begin() ) ); } );
                    }

                    patches.push_back(
                            { inst.begin(), inst.end(), formatSymbolInstances( c.style, projName, { e } ) } );
                }
            }
        }

        out += normalizeLF( applyPatches( tree.body, patches ) );
        out += "\n";
    }

    aOut = std::move( out );
    return !aOut.empty();
}


int SchPasteItems( SchEditTarget& t, const char* aText, size_t aLength, double aX, double aY, int* aFirst,
                   std::string& aError, const char* aUndoLabel )
{
    if( aFirst )
        *aFirst = -1;

    if( ClipboardKind( aText, aLength ) != 3 ) // KP_CLIP_SCHEMATIC
    {
        aError = Tr( "Clipboard does not contain schematic items" );
        return 0;
    }

    Ctx c( t );

    if( !c.Init( aError ) )
        return 0;

    // Skip optional UTF-8 BOM.
    if( aLength >= 3 && (unsigned char) aText[0] == 0xEF && (unsigned char) aText[1] == 0xBB
        && (unsigned char) aText[2] == 0xBF )
    {
        aText += 3;
        aLength -= 3;
    }

    // Parse top-level S-expressions (wrapped in "(kicad_sch ...)" if bare KiCad clipboard text).
    size_t i = 0;

    while( i < aLength && std::isspace( (unsigned char) aText[i] ) )
        ++i;

    bool wrapped = false;

    if( i < aLength && aText[i] == '(' )
    {
        size_t j = i + 1;

        while( j < aLength && std::isspace( (unsigned char) aText[j] ) )
            ++j;

        size_t s = j;

        while( j < aLength && !std::isspace( (unsigned char) aText[j] ) && aText[j] != '(' && aText[j] != ')' )
            ++j;

        wrapped = ( std::string_view( aText + s, j - s ) == "kicad_sch" );
    }

    std::string buf;

    if( wrapped )
        buf.assign( aText, aLength );
    else
        buf = "(kicad_sch\n" + std::string( aText, aLength ) + "\n)";

    int                                clipVersion = c.sc->version > 0 ? c.sc->version : 20260101;
    std::map<std::string, std::string> clipLibRaw;
    std::vector<std::string>           rawItems;

    try
    {
        SReader r( buf.data(), buf.size() );
        r.OpenRoot();
        size_t start = 0, end = 0;

        while( r.SkipTopLevel( start, end ) )
        {
            std::string body( buf.data() + start, end - start );
            ItemTree    tree( body );

            if( !tree.root || !tree.root.isList() )
                continue;

            std::string_view h = tree.root.head();

            if( h == "version" )
            {
                clipVersion = tree.root.integer( 0, clipVersion );
            }
            else if( h == "lib_symbols" )
            {
                for( N k = tree.root.first().next(); k; k = k.next() )
                {
                    if( k.isList() && k.head() == "symbol" )
                        clipLibRaw[std::string( k.str( 0 ) )] = tree.body.substr( k.begin(), k.end() - k.begin() );
                }
            }
            else if( isPasteableSchItem( h ) )
            {
                rawItems.push_back( normalizeLF( std::move( body ) ) );
            }
        }
    }
    catch( const ParseError& e )
    {
        aError = TrF( "Could not read clipboard: {0}", { e.what() } );
        return 0;
    }

    if( rawItems.empty() )
    {
        aError = Tr( "Clipboard does not contain schematic items" );
        return 0;
    }

    // If clipboard contains sheets, validate every sheet before mutating anything.
    std::set<int> ancestorFiles;

    for( int cur = t.sheet; cur >= 0 && cur < (int) c.sch.sheets.size(); cur = c.sch.sheets[(size_t) cur].parent )
    {
        int scIdx = c.sch.sheets[(size_t) cur].screen;

        if( scIdx >= 0 && scIdx < (int) c.sch.screens.size() && c.sch.screens[(size_t) scIdx].file >= 0 )
            ancestorFiles.insert( c.sch.screens[(size_t) scIdx].file );
    }

    struct PastedSheetInfo
    {
        size_t      rawIndex = 0;
        std::string sheetFile;
        int         subFile = -1;
        std::string newName;
        std::string newUuid;
        std::vector<std::pair<std::string, std::string>> pageInstances; // (parentPath7, page)
    };

    std::vector<PastedSheetInfo> pastedSheets;
    std::set<std::string>        existingSheetNames;

    for( const SchSheet& sh : c.sc->sheets )
        existingSheetNames.insert( sh.name );

    for( size_t idx = 0; idx < rawItems.size(); ++idx )
    {
        if( headOf( rawItems[idx] ) != "sheet" )
            continue;

        if( c.sc->version > 0 && c.sc->version < 20220914 )
        {
            aError = Tr( "This sheet was saved by KiCad 7 or older. Save it once in KiCad 8 or newer to add symbols." );
            return 0;
        }

        ItemTree    tree( rawItems[idx] );
        std::string sheetFile, sheetName;

        tree.root.each( "property",
                        [&]( N prop )
                        {
                            std::string_view k = prop.str( 0 );

                            if( k == "Sheetfile" || k == "Sheet file" )
                                sheetFile = std::string( prop.str( 1 ) );
                            else if( k == "Sheetname" || k == "Sheet name" )
                                sheetName = std::string( prop.str( 1 ) );
                        } );

        const int subFile = findSubSheetFile( t.doc, c.sc->fileName, sheetFile );

        if( subFile < 0 || !t.doc.FileEditable( (size_t) subFile ) )
        {
            aError = TrF( "Sub-sheet file not available: {0}", { sheetFile } );
            return 0;
        }

        std::set<int> descendants;
        collectDescendantFiles( t.doc, c.sch, subFile, descendants );

        for( int df : descendants )
        {
            if( ancestorFiles.count( df ) )
            {
                aError = TrF( "Sheet {0} includes itself", { sheetFile } );
                return 0;
            }
        }

        // Make sheet name unique on the destination screen (KiCad rule: strip trailing digits,
        // increment from max(0, trailingNum) + 1).
        std::string base = sheetName;
        std::string numStr;

        while( !base.empty() && std::isdigit( (unsigned char) base.back() ) )
        {
            numStr.insert( numStr.begin(), base.back() );
            base.pop_back();
        }

        long        uniq = ( numStr.empty() ? 0 : std::strtol( numStr.c_str(), nullptr, 10 ) ) + 1;
        std::string cand = sheetName;

        while( cand.empty() || existingSheetNames.count( cand ) )
            cand = base + std::to_string( uniq++ );

        existingSheetNames.insert( cand );

        PastedSheetInfo psi;
        psi.rawIndex = idx;
        psi.sheetFile = sheetFile;
        psi.subFile = subFile;
        psi.newName = cand;
        pastedSheets.push_back( std::move( psi ) );
    }

    int addedCount = 0;
    int firstDocItem = -1;

    const bool ok = runEdit( t, aError, [&]()
    {
        const Pt origin( roundIU( std::round( aX / SCH_GRID ) * SCH_GRID ),
                         roundIU( std::round( aY / SCH_GRID ) * SCH_GRID ) );
        const std::string projName = schematicProjectName( c );

        // All sheet instances in the hierarchy that share the open sheet's file.
        std::vector<const SheetNode*> sheetPaths;

        for( const SheetNode& node : c.sch.sheets )
        {
            if( node.screen == c.node->screen )
                sheetPaths.push_back( &node );
        }

        if( sheetPaths.empty() )
            sheetPaths.push_back( c.node );

        // Build occupancy map of all existing symbol references across the whole schematic.
        RefTracker                      refTracker;
        std::map<int, std::vector<int>> liveByFile;

        auto liveForFile = [&]( int aFile ) -> const std::vector<int>&
        {
            static const std::vector<int> empty;

            if( aFile < 0 || aFile >= (int) t.doc.FileCount() || !t.doc.FileEditable( (size_t) aFile ) )
                return empty;

            auto it = liveByFile.find( aFile );

            if( it == liveByFile.end() )
                it = liveByFile.emplace( aFile, t.doc.Doc( (size_t) aFile ).LiveItems() ).first;

            return it->second;
        };

        for( const SheetNode& node : c.sch.sheets )
        {
            if( node.screen < 0 || node.screen >= (int) c.sch.screens.size() )
                continue;

            const SchScreen& sc = c.sch.screens[(size_t) node.screen];

            for( const SchSymbol& sym : sc.symbols )
            {
                const std::string libId = canonicalLibId( t.doc, sc, sym, liveForFile( sc.file ) );
                const std::string val = symbolValue( c.sch, node, sym );
                const std::string ref = c.sch.Reference( node, sym );
                std::string       prefix;
                long              numVal = -1;
                splitReference( ref, prefix, numVal );

                if( numVal >= 0 )
                    refTracker[prefix][numVal].push_back( { libId, val, c.sch.Unit( node, sym ) } );
            }
        }

        // Also reserve every reference recorded in any symbol's (instances ...) table (covers
        // shared sub-sheets opened standalone without their parent hierarchy).
        for( const SchScreen& sc : c.sch.screens )
        {
            for( const SchSymbol& sym : sc.symbols )
            {
                if( sym.instances.empty() )
                    continue;

                const std::string libId = canonicalLibId( t.doc, sc, sym, liveForFile( sc.file ) );
                std::string       val;

                for( const SchField& f : sym.fields )
                {
                    if( f.name == "Value" )
                    {
                        val = f.value;
                        break;
                    }
                }

                for( const SymbolInstance& inst : sym.instances )
                {
                    std::string prefix;
                    long        numVal = -1;
                    splitReference( inst.reference, prefix, numVal );

                    if( numVal >= 0 )
                        refTracker[prefix][numVal].push_back( { libId, val, std::max( 1, inst.unit ) } );
                }
            }
        }

        // Destination library symbols (existing + any added during this paste).
        std::map<std::string, LibSymbol>                 destLibMap = c.sc->libSymbols;
        std::vector<std::pair<std::string, std::string>> newLibEntries; // (name, raw body)

        // Pre-parse clipboard symbols so we can resolve library symbols and run multi-unit
        // duplicate-reannotation across all pasted symbols together.
        struct PastedSymInfo
        {
            size_t                   rawIndex = 0;
            std::string              origLibId;
            std::string              origLibName;
            std::string              chosenLibKey;
            std::string              canonLibId;
            std::string              value;
            std::string              origRef;
            std::string              prefix;
            long                     origNum = -1;
            int                      unit = 1;
            int                      bodyStyle = 1;
            bool                     multiUnit = false;
            Pt                       pos;
            SymTransform             transform;
            std::vector<std::string> variants;
            std::vector<std::string> assignedRefs; // one per sheetPaths[] entry
        };

        std::vector<PastedSymInfo> pastedSyms;
        std::map<size_t, size_t>   rawToSym;

        for( size_t idx = 0; idx < rawItems.size(); ++idx )
        {
            if( headOf( rawItems[idx] ) != "symbol" )
                continue;

            ItemTree      tree( rawItems[idx] );
            PastedSymInfo ps;
            ps.rawIndex = idx;

            if( N n = tree.root.find( "lib_id" ) )
                ps.origLibId = std::string( n.str( 0 ) );

            if( N n = tree.root.find( "lib_name" ) )
                ps.origLibName = std::string( n.str( 0 ) );
            else
                ps.origLibName = ps.origLibId;

            ps.canonLibId = canonicalLibIdFromTree( tree.root );

            if( N u = tree.root.find( "unit" ) )
                ps.unit = std::max( 1, u.integer( 0, 1 ) );

            if( N bs = tree.root.find( "body_style" ) )
                ps.bodyStyle = std::max( 1, bs.integer( 0, 1 ) );
            else if( N cv = tree.root.find( "convert" ) )
                ps.bodyStyle = std::max( 1, cv.integer( 0, 1 ) );

            if( N at = tree.root.find( "at" ) )
            {
                ps.pos = Pt( at.num( 0 ) + origin.x, at.num( 1 ) + origin.y );

                switch( ( (int) std::lround( at.num( 2 ) ) % 360 + 360 ) % 360 )
                {
                case 90:  ps.transform = { 0, 1, -1, 0 }; break;
                case 180: ps.transform = { -1, 0, 0, -1 }; break;
                case 270: ps.transform = { 0, -1, 1, 0 }; break;
                default:  ps.transform = { 1, 0, 0, 1 }; break;
                }
            }

            if( N mir = tree.root.find( "mirror" ) )
            {
                for( N m = mir.first().next(); m; m = m.next() )
                {
                    int tx1 = 1, ty2 = 1;

                    if( m.text() == "x" )
                        ty2 = -1;
                    else if( m.text() == "y" )
                        tx1 = -1;
                    else
                        continue;

                    SymTransform& tr = ps.transform;
                    tr = { tx1 * tr.x1, tx1 * tr.y1, ty2 * tr.x2, ty2 * tr.y2 };
                }
            }

            tree.root.each( "property",
                            [&]( N prop )
                            {
                                std::string_view k = prop.str( 0 );

                                if( k == "Reference" )
                                    ps.origRef = std::string( prop.str( 1 ) );
                                else if( k == "Value" )
                                    ps.value = std::string( prop.str( 1 ) );
                            } );

            // Prefer the clipboard's "/" instance for reference, unit, and variants (KiCad rule).
            if( N inst = tree.root.find( "instances" ) )
            {
                N matched;
                inst.each( "project",
                           [&]( N proj )
                           {
                               proj.each( "path",
                                          [&]( N path )
                                          {
                                              if( !matched && path.str( 0 ) == "/" )
                                                  matched = path;
                                          } );
                           } );

                if( matched )
                {
                    if( N r = matched.find( "reference" ) )
                        ps.origRef = std::string( r.str( 0 ) );

                    if( N u = matched.find( "unit" ) )
                        ps.unit = std::max( 1, u.integer( 0, ps.unit ) );

                    matched.each( "variant",
                                  [&]( N v )
                                  { ps.variants.push_back( tree.body.substr( v.begin(), v.end() - v.begin() ) ); } );
                }
            }

            // Resolve library symbol (ChoosePasteLibSymbol + SCH_SCREEN::Append rename rule).
            const size_t      colon = ps.origLibId.find( ':' );
            const std::string itemName = colon == std::string::npos ? ps.origLibId : ps.origLibId.substr( colon + 1 );

            auto clipIt = clipLibRaw.find( ps.origLibName );

            if( clipIt == clipLibRaw.end() && ps.origLibName != ps.origLibId )
                clipIt = clipLibRaw.find( ps.origLibId );

            if( clipIt != clipLibRaw.end() )
            {
                Tokens          libTok = Tokens::Parse( clipIt->second );
                const LibSymbol clipShape = ParseLibSymbol( libTok, clipVersion );

                auto destIt = destLibMap.find( ps.origLibName );

                if( destIt == destLibMap.end() )
                {
                    ps.chosenLibKey = ps.origLibName;
                    std::string bodyToAdd = clipIt->second;

                    if( libTok.str( 0 ) != ps.chosenLibKey )
                    {
                        RenameSymbol( libTok, ps.chosenLibKey );
                        bodyToAdd = FormatTokens( libTok, 2 );
                    }

                    destLibMap[ps.chosenLibKey] = clipShape;
                    newLibEntries.push_back( { ps.chosenLibKey, bodyToAdd } );
                }
                else if( sameLibSymbol( destIt->second, clipShape ) )
                {
                    ps.chosenLibKey = ps.origLibName;
                }
                else
                {
                    // Same name, different content: check lib_id and "<itemName>_<N>" matches first.
                    std::string matchedKey;
                    std::vector<std::string> candidates;

                    if( destLibMap.count( ps.origLibId ) )
                        candidates.push_back( ps.origLibId );

                    const std::string pref = itemName + "_";

                    for( const auto& [k, _] : destLibMap )
                    {
                        if( k.size() > pref.size() && k.compare( 0, pref.size(), pref ) == 0
                            && k.find_first_not_of( "0123456789", pref.size() ) == std::string::npos )
                        {
                            candidates.push_back( k );
                        }
                    }

                    for( const std::string& cand : candidates )
                    {
                        if( sameLibSymbol( destLibMap[cand], clipShape ) )
                        {
                            matchedKey = cand;
                            break;
                        }
                    }

                    if( !matchedKey.empty() )
                    {
                        ps.chosenLibKey = matchedKey;
                    }
                    else
                    {
                        int cnt = 1;
                        std::string newKey;

                        do
                        {
                            newKey = itemName + "_" + std::to_string( cnt++ );
                        }
                        while( destLibMap.count( newKey ) );

                        ps.chosenLibKey = newKey;
                        RenameSymbol( libTok, newKey );
                        destLibMap[newKey] = clipShape;
                        newLibEntries.push_back( { newKey, FormatTokens( libTok, 2 ) } );
                    }
                }
            }
            else
            {
                // Fallback to destination cache if clipboard omitted lib_symbols.
                if( destLibMap.count( ps.origLibName ) )
                    ps.chosenLibKey = ps.origLibName;
                else
                    ps.chosenLibKey = ps.origLibId;
            }

            auto dit = destLibMap.find( ps.chosenLibKey );
            const int unitCount = dit != destLibMap.end() ? dit->second.unitCount : 1;
            ps.multiUnit = unitCount > 1 || ps.unit > 1;

            splitReference( ps.origRef, ps.prefix, ps.origNum );

            if( ps.prefix.empty() )
                ps.prefix = "U";

            ps.assignedRefs.resize( sheetPaths.size() );
            rawToSym[idx] = pastedSyms.size();
            pastedSyms.push_back( std::move( ps ) );
        }

        // Annotate pasted symbols for every path of the destination screen (KiCad's
        // PASTE_MODE::UNIQUE_ANNOTATIONS -> ReannotateDuplicates with aStartAtCurrent = true).
        for( size_t pi = 0; pi < sheetPaths.size(); ++pi )
        {
            std::vector<bool> done( pastedSyms.size(), false );

            for( size_t si = 0; si < pastedSyms.size(); ++si )
            {
                if( done[si] )
                    continue;

                PastedSymInfo& ps = pastedSyms[si];
                const long     minNum = ps.origNum > 0 ? ps.origNum : 1;

                if( !ps.multiUnit )
                {
                    const long n = findUnusedRefNumber( refTracker, ps.prefix, minNum, false, ps.canonLibId, ps.value,
                                                        {} );
                    ps.assignedRefs[pi] = ( ps.origNum > 0 && n == ps.origNum ) ? ps.origRef
                                                                                : formatReference( ps.prefix, n );
                    refTracker[ps.prefix][n].push_back( { ps.canonLibId, ps.value, ps.unit } );
                    done[si] = true;
                    continue;
                }

                // Multi-unit: group pasted units sharing the same annotated original reference,
                // library id, and value (distinct units only).
                std::vector<size_t> group = { si };
                std::set<int>       reqUnits = { ps.unit };

                if( ps.origNum > 0 )
                {
                    for( size_t sj = si + 1; sj < pastedSyms.size(); ++sj )
                    {
                        if( done[sj] )
                            continue;

                        const PastedSymInfo& other = pastedSyms[sj];

                        if( other.multiUnit && other.origRef == ps.origRef && other.canonLibId == ps.canonLibId
                            && other.value == ps.value && !reqUnits.count( other.unit ) )
                        {
                            group.push_back( sj );
                            reqUnits.insert( other.unit );
                        }
                    }
                }

                const long n = findUnusedRefNumber( refTracker, ps.prefix, minNum, true, ps.canonLibId, ps.value,
                                                    reqUnits );

                for( size_t idx : group )
                {
                    PastedSymInfo& m = pastedSyms[idx];
                    m.assignedRefs[pi] = ( m.origNum > 0 && n == m.origNum ) ? m.origRef
                                                                             : formatReference( m.prefix, n );
                    refTracker[m.prefix][n].push_back( { m.canonLibId, m.value, m.unit } );
                    done[idx] = true;
                }
            }
        }

        // ---- build transformed text for every pasted item, refresh UUIDs, collect geometry
        std::vector<std::string>          finalBodies( rawItems.size() );
        std::map<std::string, std::string> uuidMap; // old top-level UUID -> new UUID

        Geo             g = buildGeo( c );
        const size_t    origSegCount = g.segs.size();
        const size_t    origAnchorCount = g.anchors.size();
        std::vector<Pt> pastedPts;

        auto ptTouchesExistingWire = [&]( const Pt& p ) -> bool
        {
            for( size_t k = 0; k < origSegCount; ++k )
            {
                if( same( p, g.segs[k].a ) || same( p, g.segs[k].b ) || inside( p, g.segs[k].a, g.segs[k].b ) )
                    return true;
            }

            return false;
        };

        // Pass 1: all non-group items (so uuidMap is filled before groups remap member UUIDs).
        for( size_t idx = 0; idx < rawItems.size(); ++idx )
        {
            const std::string h = headOf( rawItems[idx] );

            if( h == "group" )
                continue;

            const ItemTree     tree( rawItems[idx] );
            std::vector<Patch> patches;
            std::string        oldU, newU;

            translateNodes( tree.root, origin, patches );
            replaceAllUuids( tree.root, c.style, patches, &oldU, &newU );

            if( !oldU.empty() && !newU.empty() )
                uuidMap[oldU] = newU;

            if( h == "symbol" )
            {
                const PastedSymInfo& ps = pastedSyms[rawToSym[idx]];

                // Update (lib_name ...) when the resolved library symbol differs from lib_id.
                N libNameNode = tree.root.find( "lib_name" );
                N libIdNode = tree.root.find( "lib_id" );

                if( ps.chosenLibKey == ps.origLibId )
                {
                    if( libNameNode )
                        removeNode( patches, tree, libNameNode );
                }
                else
                {
                    if( libNameNode )
                    {
                        setString( patches, libNameNode.arg( 0 ), ps.chosenLibKey );
                    }
                    else if( libIdNode )
                    {
                        const std::string sep = c.style.multiline ? ( "\n" + c.style.in( 1 ) ) : " ";
                        patches.push_back( { libIdNode.begin(), libIdNode.begin(),
                                             "(lib_name " + QuoteString( ps.chosenLibKey ) + ")" + sep } );
                    }
                }

                // Patch top-level Reference property and unit to ordinal sheet's assignment.
                tree.root.each( "property",
                                [&]( N prop )
                                {
                                    if( prop.str( 0 ) == "Reference" )
                                        setString( patches, prop.arg( 1 ), ps.assignedRefs[0] );
                                } );

                if( N u = tree.root.find( "unit" ); u && u.arg( 0 ) && u.arg( 0 ).isNumber()
                    && u.integer( 0 ) != ps.unit )
                {
                    patches.push_back( { u.arg( 0 ).begin(), u.arg( 0 ).end(), std::to_string( ps.unit ) } );
                }

                // Patch or rebuild (instances ...) for every path of the destination screen.
                std::vector<InstEntry> entries;
                entries.reserve( sheetPaths.size() );

                for( size_t pi = 0; pi < sheetPaths.size(); ++pi )
                    entries.push_back( { sheetPath7( c.sch, *sheetPaths[pi] ), ps.assignedRefs[pi], ps.unit,
                                         ps.variants } );

                N inst = tree.root.find( "instances" );

                if( inst )
                {
                    std::vector<N> projs, paths;
                    inst.each( "project",
                               [&]( N proj )
                               {
                                   projs.push_back( proj );
                                   proj.each( "path", [&]( N path ) { paths.push_back( path ); } );
                               } );

                    if( entries.size() == 1 && projs.size() == 1 && paths.size() == 1 )
                    {
                        // Single instance: patch in place to preserve exact formatting.
                        setString( patches, projs[0].arg( 0 ), projName );
                        setString( patches, paths[0].arg( 0 ), entries[0].path );

                        if( N r = paths[0].find( "reference" ) )
                            setString( patches, r.arg( 0 ), entries[0].reference );

                        if( N u = paths[0].find( "unit" ); u && u.arg( 0 ) && u.arg( 0 ).isNumber()
                            && u.integer( 0 ) != entries[0].unit )
                        {
                            patches.push_back(
                                    { u.arg( 0 ).begin(), u.arg( 0 ).end(), std::to_string( entries[0].unit ) } );
                        }
                    }
                    else
                    {
                        patches.push_back(
                                { inst.begin(), inst.end(), formatSymbolInstances( c.style, projName, entries ) } );
                    }
                }
                else if( c.sc->version >= 20220914 )
                {
                    const size_t      at = c.style.multiline ? wsStart( tree.body, tree.root.end() - 1 )
                                                             : tree.root.end() - 1;
                    const std::string pref = c.style.multiline ? ( "\n" + c.style.in( 1 ) ) : " ";
                    patches.push_back( { at, at, pref + formatSymbolInstances( c.style, projName, entries ) } );
                }

                // Add pasted symbol pin tips to geometry for junction detection.
                auto dit = destLibMap.find( ps.chosenLibKey );

                if( dit != destLibMap.end() )
                {
                    const LibSymbol& lib = dit->second;
                    const int        ownerId = (int) c.sc->symbols.size() + (int) rawToSym[idx];

                    for( const LibPin& pin : lib.pins )
                    {
                        if( pin.unit != 0 && ps.unit != 0 && pin.unit != ps.unit )
                            continue;

                        if( lib.bodyStyleCount > 1 && pin.bodyStyle != 0 && pin.bodyStyle != ps.bodyStyle )
                            continue;

                        const Pt tip = roundIU( ps.pos + ps.transform.apply( pin.pos ) );
                        g.anchors.push_back( { tip, GAnchor::PIN, ownerId } );

                        if( ptTouchesExistingWire( tip ) )
                            pastedPts.push_back( tip );
                    }
                }
            }
            else if( h == "wire" || h == "bus" )
            {
                const bool      isBus = ( h == "bus" );
                std::vector<Pt> pts;

                if( N pn = tree.root.find( "pts" ) )
                {
                    pn.each( "xy", [&]( N q ) { pts.push_back( roundIU( Pt( q.num( 0 ) + origin.x, q.num( 1 ) + origin.y ) ) ); } );
                }

                for( size_t k = 0; k + 1 < pts.size(); ++k )
                {
                    GSeg s;
                    s.a = s.a0 = pts[k];
                    s.b = s.b0 = pts[k + 1];
                    s.bus = isBus;
                    s.item = -2; // pasted item: context only, do not re-insert in writeGeo
                    s.multi = true;
                    g.segs.push_back( s );

                    if( ptTouchesExistingWire( pts[k] ) )
                        pastedPts.push_back( pts[k] );

                    if( ptTouchesExistingWire( pts[k + 1] ) )
                        pastedPts.push_back( pts[k + 1] );

                    // Any existing connection point landing on this pasted wire.
                    for( size_t ai = 0; ai < origAnchorCount; ++ai )
                    {
                        if( inside( g.anchors[ai].p, pts[k], pts[k + 1] ) )
                            pastedPts.push_back( g.anchors[ai].p );
                    }

                    for( size_t si = 0; si < origSegCount; ++si )
                    {
                        if( inside( g.segs[si].a, pts[k], pts[k + 1] ) )
                            pastedPts.push_back( g.segs[si].a );

                        if( inside( g.segs[si].b, pts[k], pts[k + 1] ) )
                            pastedPts.push_back( g.segs[si].b );
                    }
                }
            }
            else if( h == "junction" )
            {
                if( N at = tree.root.find( "at" ) )
                {
                    const Pt p = roundIU( Pt( at.num( 0 ) + origin.x, at.num( 1 ) + origin.y ) );
                    GJunction j;
                    j.p = j.p0 = p;
                    j.item = -2;
                    j.keep = true;
                    g.juncs.push_back( j );

                    if( ptTouchesExistingWire( p ) )
                        pastedPts.push_back( p );
                }
            }
            else if( h == "label" || h == "global_label" || h == "hierarchical_label" )
            {
                if( N at = tree.root.find( "at" ) )
                {
                    const Pt          p = roundIU( Pt( at.num( 0 ) + origin.x, at.num( 1 ) + origin.y ) );
                    const std::string txt( tree.root.str( 0 ) );
                    GAnchor::Kind     ak = h != "label" ? GAnchor::PORT_LABEL
                                           : isBusLabel( txt ) ? GAnchor::BUS_LABEL
                                                               : GAnchor::LABEL;
                    g.anchors.push_back( { p, ak, (int) c.sc->labels.size() + (int) idx } );

                    if( ptTouchesExistingWire( p ) )
                        pastedPts.push_back( p );
                }
            }
            else if( h == "bus_entry" )
            {
                if( N at = tree.root.find( "at" ) )
                {
                    const Pt p = roundIU( Pt( at.num( 0 ) + origin.x, at.num( 1 ) + origin.y ) );
                    Pt       sz( 2.54, 2.54 );

                    if( N sn = tree.root.find( "size" ) )
                        sz = Pt( sn.num( 0 ), sn.num( 1 ) );

                    const Pt p2 = roundIU( p + sz );
                    g.anchors.push_back( { p, GAnchor::ENTRY, (int) c.sc->busEntries.size() + (int) idx } );
                    g.anchors.push_back( { p2, GAnchor::ENTRY, (int) c.sc->busEntries.size() + (int) idx } );

                    if( ptTouchesExistingWire( p ) )
                        pastedPts.push_back( p );

                    if( ptTouchesExistingWire( p2 ) )
                        pastedPts.push_back( p2 );
                }
            }
            else if( h == "no_connect" )
            {
                if( N at = tree.root.find( "at" ) )
                {
                    const Pt p = roundIU( Pt( at.num( 0 ) + origin.x, at.num( 1 ) + origin.y ) );
                    g.anchors.push_back( { p, GAnchor::NO_CONNECT, (int) c.sc->noConnects.size() + (int) idx } );
                }
            }
            else if( h == "sheet" )
            {
                for( PastedSheetInfo& psi : pastedSheets )
                {
                    if( psi.rawIndex != idx )
                        continue;

                    psi.newUuid = newU.empty() ? newUuid() : newU;

                    tree.root.each( "property",
                                    [&]( N prop )
                                    {
                                        std::string_view k = prop.str( 0 );

                                        if( k == "Sheetname" || k == "Sheet name" )
                                            setString( patches, prop.arg( 1 ), psi.newName );
                                    } );

                    tree.root.each( "pin",
                                    [&]( N pin )
                                    {
                                        if( N at = pin.find( "at" ) )
                                        {
                                            const Pt p = roundIU( Pt( at.num( 0 ) + origin.x, at.num( 1 ) + origin.y ) );
                                            g.anchors.push_back(
                                                    { p, GAnchor::SHEET_PIN, (int) c.sc->sheets.size() + (int) idx } );

                                            if( ptTouchesExistingWire( p ) )
                                                pastedPts.push_back( p );
                                        }
                                    } );

                    // Sheet instances are filled once page numbers are allocated below.
                    break;
                }
            }

            finalBodies[idx] = applyPatches( tree.body, patches );
        }

        // Handle pasted sheets: allocate page numbers and add symbol/subsheet instances to sub-sheet files.
        std::set<std::string> usedPages;

        for( const SheetNode& node : c.sch.sheets )
        {
            if( !node.page.empty() )
                usedPages.insert( node.page );
        }

        struct SubFileEdit
        {
            int         file = -1;
            int         docItem = -1;
            bool        isSymbol = true;
            InstEntry   symEntry;
            std::string sheetPath;
            std::string sheetPage;
        };

        std::vector<SubFileEdit> subFileEdits;

        // Recursively populate new instances for a pasted sub-sheet and its descendants.
        std::function<void( int, const std::string& )> populateSubSheet =
                [&]( int aFile, const std::string& aSheetPath7 )
        {
            if( aFile < 0 || aFile >= (int) t.doc.FileCount() || !t.doc.FileEditable( (size_t) aFile ) )
                return;

            const SchScreen* scPtr = nullptr;
            SchScreen        parsedTmp;

            for( const SchScreen& sc : c.sch.screens )
            {
                if( sc.file == aFile )
                {
                    scPtr = &sc;
                    break;
                }
            }

            if( !scPtr )
            {
                parsedTmp.file = aFile;
                parsedTmp.fileName = t.doc.FileName( (size_t) aFile );
                const std::string txt = t.doc.FileText( (size_t) aFile );
                ParseSchematicFile( parsedTmp, txt.data(), txt.size() );
                scPtr = &parsedTmp;
            }

            const std::vector<int>& live = liveForFile( aFile );

            // Annotate symbols in this sub-sheet under aSheetPath7.
            struct SubSym
            {
                int         docItem = -1;
                std::string origRef;
                std::string prefix;
                long        origNum = -1;
                std::string libId;
                std::string value;
                int         unit = 1;
                bool        multiUnit = false;
            };

            std::vector<SubSym> syms;

            for( const SchSymbol& sym : scPtr->symbols )
            {
                if( sym.item < 0 || sym.item >= (int) live.size() )
                    continue;

                SubSym ss;
                ss.docItem = live[(size_t) sym.item];
                const LibSymbol* lib = c.sch.Lib( *scPtr, sym );
                ss.unit = sym.unit;

                if( !sym.instances.empty() )
                {
                    ss.origRef = sym.instances.front().reference;
                    ss.unit = sym.instances.front().unit;
                }
                else
                {
                    for( const SchField& f : sym.fields )
                    {
                        if( f.name == "Reference" )
                            ss.origRef = f.value;
                    }
                }

                for( const SchField& f : sym.fields )
                {
                    if( f.name == "Value" )
                        ss.value = f.value;
                }

                splitReference( ss.origRef, ss.prefix, ss.origNum );

                if( ss.prefix.empty() )
                    ss.prefix = "U";

                ss.multiUnit = ( lib && lib->unitCount > 1 ) || ss.unit > 1;
                ss.libId = canonicalLibId( t.doc, *scPtr, sym, live );
                syms.push_back( std::move( ss ) );
            }

            std::vector<bool> done( syms.size(), false );

            for( size_t si = 0; si < syms.size(); ++si )
            {
                if( done[si] )
                    continue;

                const SubSym& ss = syms[si];
                const long    minNum = ss.origNum > 0 ? ss.origNum : 1;

                if( !ss.multiUnit )
                {
                    const long        n = findUnusedRefNumber( refTracker, ss.prefix, minNum, false, ss.libId,
                                                               ss.value, {} );
                    const std::string ref = ( ss.origNum > 0 && n == ss.origNum ) ? ss.origRef
                                                                                  : formatReference( ss.prefix, n );
                    refTracker[ss.prefix][n].push_back( { ss.libId, ss.value, ss.unit } );
                    subFileEdits.push_back( { aFile, ss.docItem, true, { aSheetPath7, ref, ss.unit, {} }, {}, {} } );
                    done[si] = true;
                    continue;
                }

                std::vector<size_t> group = { si };
                std::set<int>       reqUnits = { ss.unit };

                if( ss.origNum > 0 )
                {
                    for( size_t sj = si + 1; sj < syms.size(); ++sj )
                    {
                        if( done[sj] )
                            continue;

                        if( syms[sj].multiUnit && syms[sj].origRef == ss.origRef && syms[sj].libId == ss.libId
                            && syms[sj].value == ss.value && !reqUnits.count( syms[sj].unit ) )
                        {
                            group.push_back( sj );
                            reqUnits.insert( syms[sj].unit );
                        }
                    }
                }

                const long n = findUnusedRefNumber( refTracker, ss.prefix, minNum, true, ss.libId, ss.value, reqUnits );

                for( size_t idx : group )
                {
                    const SubSym&     m = syms[idx];
                    const std::string ref = ( m.origNum > 0 && n == m.origNum ) ? m.origRef
                                                                                : formatReference( m.prefix, n );
                    refTracker[m.prefix][n].push_back( { m.libId, m.value, m.unit } );
                    subFileEdits.push_back( { aFile, m.docItem, true, { aSheetPath7, ref, m.unit, {} }, {}, {} } );
                    done[idx] = true;
                }
            }

            // Recurse into sub-sub-sheets.
            for( const SchSheet& sh : scPtr->sheets )
            {
                if( sh.item < 0 || sh.item >= (int) live.size() )
                    continue;

                const std::string page = nextFreePage( usedPages );
                subFileEdits.push_back( { aFile, live[(size_t) sh.item], false, {}, aSheetPath7, page } );
                const int childFile = findSubSheetFile( t.doc, scPtr->fileName, sh.file );

                if( childFile >= 0 )
                    populateSubSheet( childFile, aSheetPath7 + "/" + sh.uuid );
            }
        };

        for( PastedSheetInfo& psi : pastedSheets )
        {
            for( const SheetNode* parent : sheetPaths )
            {
                const std::string parentPath = sheetPath7( c.sch, *parent );
                const std::string page = nextFreePage( usedPages );
                psi.pageInstances.push_back( { parentPath, page } );
                populateSubSheet( psi.subFile, parentPath + "/" + psi.newUuid );
            }

            // Patch (instances ...) on the pasted sheet body.
            const ItemTree     st( finalBodies[psi.rawIndex] );
            std::vector<Patch> sp;
            const std::string  instBlock = formatSheetInstances( c.style, projName, psi.pageInstances );

            if( N inst = st.root.find( "instances" ) )
            {
                sp.push_back( { inst.begin(), inst.end(), instBlock } );
            }
            else
            {
                const size_t      at = c.style.multiline ? wsStart( st.body, st.root.end() - 1 ) : st.root.end() - 1;
                const std::string pref = c.style.multiline ? ( "\n" + c.style.in( 1 ) ) : " ";
                sp.push_back( { at, at, pref + instBlock } );
            }

            finalBodies[psi.rawIndex] = applyPatches( st.body, sp );
        }

        // Pass 2: groups (remap member UUIDs to the fresh UUIDs of pasted items).
        for( size_t idx = 0; idx < rawItems.size(); ++idx )
        {
            if( headOf( rawItems[idx] ) != "group" )
                continue;

            const ItemTree     tree( rawItems[idx] );
            std::vector<Patch> patches;
            replaceAllUuids( tree.root, c.style, patches );

            if( N mem = tree.root.find( "members" ) )
            {
                for( N m = mem.first().next(); m; m = m.next() )
                {
                    if( !m.isAtom() )
                        continue;

                    auto it = uuidMap.find( std::string( m.text() ) );

                    if( it != uuidMap.end() )
                        patches.push_back( { m.begin(), m.end(), c.style.multiline ? QuoteString( it->second ) : it->second } );
                }
            }

            finalBodies[idx] = applyPatches( tree.body, patches );
        }

        // ---- apply all edits in one undo step
        c.begin( aUndoLabel ? std::string( aUndoLabel ) : std::string( Tr( "Paste" ) ) );

        // 1. Add missing / renamed library symbols to (lib_symbols ...).
        if( !newLibEntries.empty() )
        {
            int li = findItem( t.doc, c.file, "lib_symbols" );

            if( li < 0 )
            {
                std::string libSec = "(lib_symbols\n" + c.style.indent + ")";
                c.insert( libSec );
                li = findItem( t.doc, c.file, "lib_symbols" );
            }

            if( li >= 0 )
            {
                std::string body = t.doc.Doc( (size_t) c.file ).Item( (size_t) li ).body;

                for( const auto& [name, rawLib] : newLibEntries )
                    body = withLibSymbolRaw( body, name, rawLib, 1 );

                t.doc.Edit( c.file ).Replace( li, body );
            }
        }

        // 2. Split existing wires and add junctions BEFORE recording firstDocItem so
        //    kp_board_items_since returns only the pasted items.
        if( !pastedPts.empty() )
        {
            fixJunctions( g, pastedPts, true, false );
            writeGeo( c, g );
        }

        // 3. Insert all pasted top-level items contiguously before the closing tail sections
        //    (sheet_instances, symbol_instances, embedded_fonts, embedded_files) so clipboard
        //    order is preserved and all pasted items have document indices >= firstDocItem.
        const Document&   docNow = t.doc.Doc( (size_t) c.file );
        int               firstTail = -1;

        for( int li : docNow.LiveItems() )
        {
            std::string h = headOf( docNow.Item( (size_t) li ).body );

            if( h == "sheet_instances" || h == "symbol_instances" || h == "embedded_fonts" || h == "embedded_files" )
            {
                firstTail = li;
                break;
            }
        }

        const std::string ws = "\n" + c.style.indent;
        Document&         editDoc = t.doc.Edit( c.file );
        firstDocItem = (int) docNow.ItemCount();

        for( const std::string& body : finalBodies )
        {
            if( firstTail >= 0 )
                editDoc.InsertBefore( firstTail, body, ws );
            else
                editDoc.Append( body, ws );

            ++addedCount;
        }

        // 4. Add sub-sheet symbol / sheet instances for any pasted sheets.
        for( const SubFileEdit& se : subFileEdits )
        {
            const std::string& oldBody = t.doc.Doc( (size_t) se.file ).Item( (size_t) se.docItem ).body;
            const ItemTree     tree( oldBody );
            std::vector<Patch> patches;

            if( se.isSymbol )
            {
                std::string pathBlock = c.style.multiline
                                                ? ( "(path " + QuoteString( se.symEntry.path ) + "\n" + c.style.in( 4 )
                                                    + "(reference " + QuoteString( se.symEntry.reference ) + ")\n"
                                                    + c.style.in( 4 ) + "(unit " + std::to_string( se.symEntry.unit )
                                                    + ")\n" + c.style.in( 3 ) + ")" )
                                                : ( "(path " + QuoteString( se.symEntry.path ) + " (reference "
                                                    + QuoteString( se.symEntry.reference ) + ") (unit "
                                                    + std::to_string( se.symEntry.unit ) + "))" );
                appendInstancePath( tree, c.style, projName, pathBlock, true, &se.symEntry, nullptr, patches );
            }
            else
            {
                std::pair<std::string, std::string> shPair { se.sheetPath, se.sheetPage };
                std::string pathBlock = c.style.multiline
                                                ? ( "(path " + QuoteString( se.sheetPath ) + "\n" + c.style.in( 4 )
                                                    + "(page " + QuoteString( se.sheetPage ) + ")\n" + c.style.in( 3 )
                                                    + ")" )
                                                : ( "(path " + QuoteString( se.sheetPath ) + " (page "
                                                    + QuoteString( se.sheetPage ) + "))" );
                appendInstancePath( tree, c.style, projName, pathBlock, false, nullptr, &shPair, patches );
            }

            c.replace( se.docItem, tree.body, patches, se.file );
        }

        c.commit();
        return addedCount > 0;
    } );

    if( !ok )
        return 0;

    if( aFirst )
        *aFirst = firstDocItem;

    return addedCount;
}


SchRoute SchSnapPoint( const Schematic& aSch, int aSheet, const Pt& aPoint, double aGrid, double aSnapRadius )
{
    SchRoute snap;

    if( aSheet < 0 || aSheet >= (int) aSch.sheets.size() )
        return snap;

    if( aGrid <= 0 )
        aGrid = SCH_GRID;

    SchDocument   dummy;
    SchEditTarget t { dummy, aSch, aSheet };
    Ctx           c( t );
    c.node = &aSch.sheets[(size_t) aSheet];

    if( c.node->screen < 0 || c.node->screen >= (int) aSch.screens.size() )
        return snap;

    c.sc = &aSch.screens[(size_t) c.node->screen];
    const Snap s = snapEnd( c, buildGeo( c ), aPoint, aGrid, aSnapRadius );
    snap.points.push_back( s.p );
    snap.start = s.kind;
    snap.end = s.kind;
    return snap;
}


SchRoute SchRouteStroke( const Schematic& aSch, int aSheet, const std::vector<Pt>& aStroke, double aGrid,
                         double aSnapRadius )
{
    SchRoute route;

    if( aStroke.size() < 2 || aSheet < 0 || aSheet >= (int) aSch.sheets.size() )
        return route;

    if( aGrid <= 0 )
        aGrid = SCH_GRID;

    // a read-only view of the sheet (no document needed)
    SchDocument   dummy;
    SchEditTarget t { dummy, aSch, aSheet };
    Ctx           c( t );
    c.node = &aSch.sheets[(size_t) aSheet];

    if( c.node->screen < 0 || c.node->screen >= (int) aSch.screens.size() )
        return route;

    c.sc = &aSch.screens[(size_t) c.node->screen];
    const Geo g = buildGeo( c );

    const Snap s = snapEnd( c, g, aStroke.front(), aGrid, aSnapRadius );
    const Snap e = snapEnd( c, g, aStroke.back(), aGrid, aSnapRadius );
    route.start = s.kind;
    route.end = e.kind;
    const Pt S = s.p, E = e.p;

    if( same( S, E ) )
        return route;

    if( iu( S.x ) == iu( E.x ) || iu( S.y ) == iu( E.y ) )
    {
        route.points = { S, E };
        return route;
    }

    // samples along the stroke
    std::vector<Pt> samples;

    for( size_t i = 0; i + 1 < aStroke.size(); ++i )
    {
        const double len = dist( aStroke[i], aStroke[i + 1] );
        const int    n = std::max( 1, (int) std::ceil( len / ( aGrid / 2 ) ) );

        for( int k = 0; k < n; ++k )
            samples.push_back( aStroke[i] + ( aStroke[i + 1] - aStroke[i] ) * ( (double) k / n ) );
    }

    samples.push_back( aStroke.back() );

    std::vector<std::vector<Pt>> candidates;
    candidates.push_back( { S, Pt( E.x, S.y ), E } ); // horizontal first
    candidates.push_back( { S, Pt( S.x, E.y ), E } ); // vertical first

    // two bends: the middle run where the stroke crosses between the ends
    std::vector<double> xs, ys;

    for( const Pt& p : samples )
    {
        if( p.y > std::min( S.y, E.y ) && p.y < std::max( S.y, E.y ) )
            xs.push_back( p.x );

        if( p.x > std::min( S.x, E.x ) && p.x < std::max( S.x, E.x ) )
            ys.push_back( p.y );
    }

    if( !xs.empty() )
    {
        double m = gridSnap( median( xs ), aGrid );

        if( iu( m ) != iu( S.x ) && iu( m ) != iu( E.x ) )
            candidates.push_back( { S, Pt( m, S.y ), Pt( m, E.y ), E } );
    }

    if( !ys.empty() )
    {
        double m = gridSnap( median( ys ), aGrid );

        if( iu( m ) != iu( S.y ) && iu( m ) != iu( E.y ) )
            candidates.push_back( { S, Pt( S.x, m ), Pt( E.x, m ), E } );
    }

    double bestScore = 1e300;

    for( const std::vector<Pt>& cand : candidates )
    {
        double sum = 0.0;

        for( const Pt& p : samples )
            sum += polyDist( p, cand );

        // a bend more must earn its place
        const double score = sum / (double) samples.size() + 0.25 * aGrid * (double) ( cand.size() - 2 );

        if( score < bestScore )
        {
            bestScore = score;
            route.points = cand;
        }
    }

    return route;
}


// ================================================================================================
// Buses and sub-sheets
// ================================================================================================

namespace
{

std::string busEntryText( const Style& st, const Pt& p, const Pt& aSize )
{
    const std::string size = "(size " + num( aSize.x ) + " " + num( aSize.y ) + ")";

    if( st.multiline )
    {
        return "(bus_entry\n" + st.in( 1 ) + xyText( "at", p ) + "\n" + st.in( 1 ) + size + "\n" + st.in( 1 )
               + "(stroke\n" + st.in( 2 ) + "(width 0)\n" + st.in( 2 ) + "(type default)\n" + st.in( 1 ) + ")\n"
               + st.in( 1 ) + st.uuid() + "\n" + st.in( 0 ) + ")";
    }

    return "(bus_entry " + xyText( "at", p ) + " " + size + "\n" + st.in( 1 ) + "(stroke (width 0) (type default)"
           + ( st.strokeColor ? " (color 0 0 0 0)" : "" ) + ")\n" + st.in( 1 ) + st.uuid() + "\n" + st.in( 0 ) + ")";
}


/// The text size most labels of the sheet have.
double usualLabelSize( const SchScreen& aScreen )
{
    std::map<int64_t, int> sizes;
    double                 size = 1.27;
    int                    best = 0;

    for( const SchLabel& L : aScreen.labels )
        sizes[iu( L.attr.sizeY )]++;

    for( const auto& [s, n] : sizes )
    {
        if( n > best && s > 0 )
        {
            best = n;
            size = (double) s / 1e4;
        }
    }

    return size;
}


const char* shapeWord( LabelShape aShape )
{
    switch( aShape )
    {
    case LabelShape::INPUT:    return "input";
    case LabelShape::OUTPUT:   return "output";
    case LabelShape::BIDI:     return "bidirectional";
    case LabelShape::TRISTATE: return "tri_state";
    default:                   return "passive";
    }
}


std::string lowerText( std::string aText )
{
    for( char& ch : aText )
        ch = (char) std::tolower( (unsigned char) ch );

    return aText;
}


/// A sheet name as a file name that no file of the project has.
std::string freeSheetFile( const SchDocument& aDoc, const std::string& aName )
{
    std::string stem;

    for( char ch : aName )
        stem += (unsigned char) ch < 32 || std::strchr( "/\\:*?\"<>|", ch ) ? '_' : ch;

    while( !stem.empty() && ( stem.back() == ' ' || stem.back() == '.' ) )
        stem.pop_back();

    while( !stem.empty() && ( stem.front() == ' ' || stem.front() == '.' ) )
        stem.erase( stem.begin() );

    if( stem.empty() )
        stem = "sheet";

    std::set<std::string> taken;

    for( size_t i = 0; i < aDoc.FileCount(); ++i )
    {
        const std::string& f = aDoc.FileName( i );
        const size_t       sl = f.find_last_of( "/\\" );
        taken.insert( lowerText( sl == std::string::npos ? f : f.substr( sl + 1 ) ) );
    }

    std::string file = stem + ".kicad_sch";

    for( int n = 2; taken.count( lowerText( file ) ); ++n )
        file = stem + "-" + std::to_string( n ) + ".kicad_sch";

    return file;
}


/// A file of the project as a sheet in aParent names it: from the folder of aParent.
std::string pathFrom( const std::string& aParent, const std::string& aFile )
{
    auto split = []( const std::string& p )
    {
        std::vector<std::string> parts( 1 );

        for( char ch : p )
        {
            if( ch == '/' || ch == '\\' )
                parts.emplace_back();
            else
                parts.back() += ch;
        }

        return parts;
    };

    const std::vector<std::string> from = split( aParent ), to = split( aFile );
    size_t                         same = 0;

    while( same + 1 < from.size() && same + 1 < to.size() && from[same] == to[same] )
        ++same;

    std::string out;

    for( size_t i = same + 1; i < from.size(); ++i )
        out += "../";

    for( size_t i = same; i < to.size(); ++i )
        out += ( i > same ? "/" : "" ) + to[i];

    return out;
}


/// The hierarchical labels of a sheet's file that the sheet has no pin for, one per name, from top to
/// bottom.
std::vector<const SchLabel*> labelsWithoutPin( const Schematic& aSch, int aNode, int aSheet )
{
    std::vector<const SchLabel*> out;

    if( aNode < 0 || aNode >= (int) aSch.sheets.size() || aSch.sheets[(size_t) aNode].screen < 0 )
        return out;

    const SchScreen& sc = aSch.screens[(size_t) aSch.sheets[(size_t) aNode].screen];

    if( aSheet < 0 || aSheet >= (int) sc.sheets.size() )
        return out;

    std::set<std::string> have;

    for( const SchSheetPin& pin : sc.sheets[(size_t) aSheet].pins )
        have.insert( pin.name );

    for( int child : aSch.sheets[(size_t) aNode].children )
    {
        const SheetNode& node = aSch.sheets[(size_t) child];

        if( node.sheetItem != aSheet || node.screen < 0 )
            continue;

        for( const SchLabel& L : aSch.screens[(size_t) node.screen].labels )
        {
            if( L.kind == SchLabel::HIERARCHICAL )
                out.push_back( &L );
        }
    }

    std::stable_sort( out.begin(), out.end(),
                      []( const SchLabel* a, const SchLabel* b )
                      { return iu( a->pos.y ) != iu( b->pos.y ) ? a->pos.y < b->pos.y : a->pos.x < b->pos.x; } );
    out.erase( std::remove_if( out.begin(), out.end(),
                               [&]( const SchLabel* L ) { return !have.insert( L->text ).second; } ),
               out.end() );
    return out;
}

} // anonymous namespace


bool SchAddBusEntry( SchEditTarget& t, const Pt& aPos, const Pt& aSize, std::string& err )
{
    Ctx c( t );

    if( !c.Init( err ) )
        return false;

    const Pt p = roundIU( aPos );
    const Pt size = roundIU( aSize );

    if( iu( size.x ) == 0 || iu( size.y ) == 0 )
    {
        err = Tr( "No change" );
        return false;
    }

    return runEdit( t, err, [&]()
    {
        c.begin( Tr( "Add bus entry" ) );
        Geo g = buildGeo( c );
        c.insert( busEntryText( c.style, p, size ) );
        g.anchors.push_back( { p, GAnchor::ENTRY, -1 } );
        g.anchors.push_back( { roundIU( p + size ), GAnchor::ENTRY, -1 } );
        fixJunctions( g, { p, roundIU( p + size ) }, true, false );
        writeGeo( c, g );
        c.commit();
        return true;
    } );
}


std::vector<std::string> SchBusNets( const Schematic& aSch, int aSheet, int aLine )
{
    std::vector<std::string> out;

    if( aSheet < 0 || aSheet >= (int) aSch.sheets.size() || aSheet >= (int) aSch.sheetNets.size() )
        return out;

    const SheetNode& node = aSch.sheets[(size_t) aSheet];
    const SheetNets& nets = aSch.sheetNets[(size_t) aSheet];

    if( node.screen < 0 || aLine < 0 || aLine >= (int) nets.wire.size() )
        return out;

    const SchScreen& sc = aSch.screens[(size_t) node.screen];
    const int        net = nets.wire[(size_t) aLine];

    if( net < 0 || sc.lines[(size_t) aLine].kind != SchLine::BUS )
        return out;

    std::set<std::string> seen;

    auto add = [&]( const std::string& aName )
    {
        for( const std::string& m : BusMembers( aSch, aName ) )
        {
            if( m != aName && seen.insert( m ).second )
                out.push_back( m );
        }
    };

    // the kind of label that names the net in KiCad gives the members, not the ones it overrules
    for( SchLabel::Kind kind : { SchLabel::GLOBAL, SchLabel::LOCAL, SchLabel::HIERARCHICAL } )
    {
        for( size_t i = 0; i < sc.labels.size() && i < nets.label.size(); ++i )
        {
            if( sc.labels[i].kind == kind && nets.label[i] == net )
                add( sc.labels[i].text );
        }

        if( !out.empty() )
            return out;
    }

    size_t flat = 0;

    for( const SchSheet& sh : sc.sheets )
    {
        for( const SchSheetPin& pin : sh.pins )
        {
            if( flat < nets.sheetPin.size() && nets.sheetPin[flat] == net )
                add( pin.name );

            ++flat;
        }
    }

    return out;
}


bool SchUnfoldBus( SchEditTarget& t, int aLine, const Pt& aPos, const std::vector<std::string>& aNets, const Pt& aSide,
                   std::string& err )
{
    Ctx c( t );

    if( !c.Init( err ) || !checkIndex( aLine, c.sc->lines.size(), err ) )
        return false;

    const SchLine& l = c.sc->lines[(size_t) aLine];

    if( l.kind != SchLine::BUS || aNets.empty() )
    {
        err = Tr( "Select a bus" );
        return false;
    }

    const Pt     d = l.b - l.a;
    const bool   flat = std::fabs( d.x ) >= std::fabs( d.y ); // the wires leave a flat bus upwards or downwards
    const double lo = flat ? std::min( l.a.x, l.b.x ) : std::min( l.a.y, l.b.y );
    const double hi = flat ? std::max( l.a.x, l.b.x ) : std::max( l.a.y, l.b.y );
    const double step = 2.0 * SCH_GRID;
    const double sx = aSide.x < 0.0 ? -1.0 : 1.0, sy = aSide.y < 0.0 ? -1.0 : 1.0;

    // the place on the bus at a coordinate along it
    auto onBus = [&]( double u )
    {
        const double s = flat ? ( u - l.a.x ) / d.x : ( u - l.a.y ) / d.y;
        return roundIU( flat ? Pt( u, l.a.y + s * d.y ) : Pt( l.a.x + s * d.x, u ) );
    };

    // where entries leave the bus on this side already
    std::vector<double> taken;

    for( const SchBusEntry& e : c.sc->busEntries )
    {
        for( const bool other : { false, true } )
        {
            const Pt     p = other ? e.pos + e.size : e.pos;
            const Pt     to = other ? Pt( -e.size.x, -e.size.y ) : e.size;
            const double u = flat ? p.x : p.y;

            if( u > lo - 0.01 && u < hi + 0.01 && std::hypot( onBus( u ).x - p.x, onBus( u ).y - p.y ) < 0.01
                && ( flat ? to.y * sy : to.x * sx ) > 0.0 )
                taken.push_back( u );
        }
    }

    // free places on the grid, the nearest ones to the point first
    const double        want = std::min( hi, std::max( lo, flat ? aPos.x : aPos.y ) );
    std::vector<double> at;

    for( const double sign : { 1.0, -1.0 } )
    {
        for( double u = gridSnap( want, SCH_GRID ) + ( sign < 0.0 ? -SCH_GRID : 0.0 );
             at.size() < aNets.size() && u > lo - 0.01 && u < hi + 0.01; u += sign * SCH_GRID )
        {
            bool open = true;

            for( const std::vector<double>* list : { &taken, &at } )
            {
                for( double v : *list )
                    open = open && std::fabs( u - v ) > step - 0.01;
            }

            if( open )
                at.push_back( u );
        }
    }

    // a bus off the grid, or shorter than a grid step
    if( at.empty() && taken.empty() )
        at.push_back( want );

    if( at.size() < aNets.size() )
    {
        err = TrF( "There is room for {0} more nets on this side of the bus", { std::to_string( at.size() ) } );
        return false;
    }

    std::sort( at.begin(), at.end() );

    const double textSize = usualLabelSize( *c.sc );
    const Pt     size( sx * step, sy * step );
    size_t       longest = 0;

    for( const std::string& n : aNets )
        longest = std::max( longest, n.size() );

    const double run = std::ceil( std::max( 2.0, (double) longest * textSize / SCH_GRID ) + 1.0 ) * SCH_GRID;
    const int    angle = flat ? ( sy < 0.0 ? 90 : 270 ) : ( sx < 0.0 ? 180 : 0 );

    return runEdit( t, err, [&]()
    {
        c.begin( aNets.size() == 1 ? TrF( "Take {0} out of the bus", { aNets[0] } )
                                   : TrF( "Take {0} nets out of the bus", { std::to_string( aNets.size() ) } ) );
        Geo             g = buildGeo( c );
        std::vector<Pt> touched;

        for( size_t i = 0; i < aNets.size(); ++i )
        {
            const Pt p = onBus( at[i] );
            const Pt from = roundIU( p + size );
            const Pt to = roundIU( flat ? Pt( from.x, from.y + sy * run ) : Pt( from.x + sx * run, from.y ) );
            c.insert( busEntryText( c.style, p, size ) );
            c.insert( labelText( c.style, SchLabelKind::LOCAL, aNets[i], from, angle, textSize ) );
            g.anchors.push_back( { p, GAnchor::ENTRY, -1 } );
            g.anchors.push_back( { from, GAnchor::ENTRY, -1 } );
            g.anchors.push_back( { from, GAnchor::LABEL, -1 } );
            touched.insert( touched.end(), { p, from, to } );
            pointsOn( g, from, to, touched );
            GSeg w;
            w.a = from;
            w.b = to;
            g.segs.push_back( w );
        }

        fixJunctions( g, touched, true, false );
        writeGeo( c, g );
        c.commit();
        return true;
    } );
}


bool SchAddSheet( SchEditTarget& t, const NewSheet& aSheet, std::string& err, std::string* aFile )
{
    Ctx c( t );

    if( !c.Init( err ) )
        return false;

    if( !c.style.multiline )
    {
        err = Tr( "This sheet was saved by KiCad 7 or older. Save it once in KiCad 8 or newer to add symbols." );
        return false;
    }

    if( aSheet.name.empty() )
    {
        err = Tr( "The sheet needs a name" );
        return false;
    }

    const double x = gridSnap( aSheet.pos.x, SCH_GRID ), y = gridSnap( aSheet.pos.y, SCH_GRID );
    const double w = std::max( 4.0 * SCH_GRID, gridSnap( aSheet.size.x, SCH_GRID ) );
    const double h = std::max( 4.0 * SCH_GRID, gridSnap( aSheet.size.y, SCH_GRID ) );
    std::string  file = aSheet.file;

    if( file.empty() )
    {
        // a new file beside the one of this sheet, written the way this one is
        file = freeSheetFile( t.doc, aSheet.name );
        const std::string& parent = t.doc.FileName( (size_t) c.file );
        const size_t       sl = parent.find_last_of( "/\\" );
        const std::string  dir = sl == std::string::npos ? std::string() : parent.substr( 0, sl + 1 );
        t.doc.AddFile( dir + file, "(kicad_sch\n\t(version " + std::to_string( c.style.version )
                                           + ")\n\t(generator \"netloom\")\n\t(generator_version \"0.11\")\n\t(uuid \"" + newUuid()
                                           + "\")\n\t" + PaperText( ReadPageSettings( t.doc.Doc( (size_t) c.file ) ) )
                                           + "\n\t(lib_symbols)\n)\n" );
    }
    else
    {
        file = pathFrom( t.doc.FileName( (size_t) c.file ), file );
    }

    auto field = [&]( const char* aKey, const std::string& aValue, double aY, const char* aJustify )
    {
        return std::string( "\t(property " ) + QuoteString( aKey ) + " " + QuoteString( aValue ) + "\n\t\t(at 0 " + num( aY )
               + " 0)\n\t\t(show_name no)\n\t\t(do_not_autoplace no)\n\t\t(effects\n\t\t\t(font\n\t\t\t\t(size 1.27 1.27)\n"
                 "\t\t\t)\n\t\t\t(justify left "
               + aJustify + ")\n\t\t)\n\t)\n";
    };

    // KiCad puts the fields a little above and below the box
    std::string text = "(sheet\n\t(at 0 0)\n\t(size " + num( w ) + " " + num( h )
                       + ")\n\t(exclude_from_sim no)\n\t(in_bom yes)\n\t(on_board yes)\n\t(dnp no)\n\t(fields_autoplaced yes)\n"
                         "\t(stroke\n\t\t(width 0.1524)\n\t\t(type solid)\n\t)\n\t(fill\n\t\t(color 0 0 0 0)\n\t)\n\t(uuid \""
                       + newUuid() + "\")\n" + field( "Sheetname", aSheet.name, -0.7116, "bottom" )
                       + field( "Sheetfile", file, h + 0.5846, "top" ) + ")";

    // older files do not know these two
    if( c.style.version < 20250114 )
    {
        for( const char* drop : { "\t\t(show_name no)\n", "\t\t(do_not_autoplace no)\n" } )
        {
            for( size_t at = text.find( drop ); at != std::string::npos; at = text.find( drop ) )
                text.erase( at, std::strlen( drop ) );
        }
    }

    // pasting numbers the page, checks that the file does not hold itself and gives the parts of a file
    // that is used again their own references
    const std::string label = TrF( "Add sheet {0}", { aSheet.name } );

    if( SchPasteItems( t, text.data(), text.size(), x, y, nullptr, err, label.c_str() ) <= 0 )
    {
        t.doc.Cancel();
        return false;
    }

    if( aFile )
        *aFile = file;

    return true;
}


bool SchSetSheetName( SchEditTarget& t, int aSheet, const std::string& aName, std::string& err )
{
    Ctx c( t );

    if( !c.Init( err ) || !checkIndex( aSheet, c.sc->sheets.size(), err ) )
        return false;

    const SchSheet& sh = c.sc->sheets[(size_t) aSheet];

    if( aName.empty() )
    {
        err = Tr( "The sheet needs a name" );
        return false;
    }

    if( aName == sh.name )
    {
        err = Tr( "No change" );
        return false;
    }

    for( const SchSheet& other : c.sc->sheets )
    {
        if( &other != &sh && lowerText( other.name ) == lowerText( aName ) )
        {
            err = TrF( "There is already a sheet named {0} here", { aName } );
            return false;
        }
    }

    const int di = c.docItem( sh.item );

    if( di < 0 )
    {
        err = Tr( "Item not found in the file" );
        return false;
    }

    return runEdit( t, err, [&]()
    {
        ItemTree           tree( c.body( di ) );
        std::vector<Patch> p;

        for( N k = tree.root.first(); k; k = k.next() )
        {
            if( k.isList() && k.head() == "property" && ( k.str( 0 ) == "Sheetname" || k.str( 0 ) == "Sheet name" ) )
                setString( p, k.arg( 1 ), aName );
        }

        if( p.empty() )
        {
            err = Tr( "Item not found in the file" );
            return false;
        }

        c.begin( TrF( "Rename sheet {0}", { sh.name } ) );
        c.replace( di, tree.body, p );
        c.commit();
        return true;
    } );
}


int SchMissingSheetPins( const Schematic& aSch, int aNode, int aSheet )
{
    return (int) labelsWithoutPin( aSch, aNode, aSheet ).size();
}


bool SchImportSheetPins( SchEditTarget& t, int aSheet, int* aAdded, std::string& err )
{
    if( aAdded )
        *aAdded = 0;

    Ctx c( t );

    if( !c.Init( err ) || !checkIndex( aSheet, c.sc->sheets.size(), err ) )
        return false;

    const std::vector<const SchLabel*> labels = labelsWithoutPin( c.sch, t.sheet, aSheet );

    if( labels.empty() )
    {
        err = Tr( "Every hierarchical label of this sheet has a pin" );
        return false;
    }

    const SchSheet& sh = c.sc->sheets[(size_t) aSheet];
    const int       di = c.docItem( sh.item );

    if( di < 0 )
    {
        err = Tr( "Item not found in the file" );
        return false;
    }

    // outputs go to the right side, the others to the left, two grid steps apart, below what is there
    const double     step = 2.0 * SCH_GRID;
    const double     left = sh.pos.x, right = sh.pos.x + sh.size.x;
    double           bottom = sh.pos.y + sh.size.y;
    std::vector<Pt>  taken;
    std::vector<Pt>  added;
    std::string      pins;
    const double     first = gridSnap( sh.pos.y, SCH_GRID ) + step;

    for( const SchSheetPin& pin : sh.pins )
        taken.push_back( pin.pos );

    auto freeRow = [&]( double aX )
    {
        for( double y = first;; y += step )
        {
            bool used = false;

            for( const Pt& q : taken )
                used = used || ( std::fabs( q.x - aX ) < 0.01 && std::fabs( q.y - y ) < step - 0.01 );

            if( !used )
                return y;
        }
    };

    for( const SchLabel* L : labels )
    {
        bool onRight = L->shape == LabelShape::OUTPUT;

        // a full side gives way to the other one before the sheet grows
        if( freeRow( onRight ? right : left ) > bottom - step / 2.0 && freeRow( onRight ? left : right ) <= bottom - step / 2.0 )
            onRight = !onRight;

        const Pt p = roundIU( Pt( onRight ? right : left, freeRow( onRight ? right : left ) ) );
        taken.push_back( p );
        added.push_back( p );
        bottom = std::max( bottom, p.y + step );

        const std::string at = "(at " + num( p.x ) + " " + num( p.y ) + ( onRight ? " 0)" : " 180)" );
        const std::string just = onRight ? "right" : "left";
        const std::string head = "(pin " + QuoteString( L->text ) + " " + shapeWord( L->shape );
        const Style&      st = c.style;

        if( st.multiline )
        {
            pins += "\n" + st.in( 1 ) + head + "\n" + st.in( 2 ) + at + "\n" + st.in( 2 ) + st.uuid() + "\n" + st.in( 2 )
                    + "(effects\n" + st.in( 3 ) + "(font\n" + st.in( 4 ) + "(size 1.27 1.27)\n" + st.in( 3 ) + ")\n"
                    + st.in( 3 ) + "(justify " + just + ")\n" + st.in( 2 ) + ")\n" + st.in( 1 ) + ")";
        }
        else
        {
            pins += "\n" + st.in( 1 ) + head + " " + at + "\n" + st.in( 2 ) + "(effects (font (size 1.27 1.27)) (justify " + just
                    + "))\n" + st.in( 2 ) + st.uuid() + "\n" + st.in( 1 ) + ")";
        }
    }

    const double grow = bottom - ( sh.pos.y + sh.size.y );

    return runEdit( t, err, [&]()
    {
        c.begin( TrF( "Import sheet pins of {0}", { sh.name } ) );
        Geo                g = buildGeo( c );
        ItemTree           tree( c.body( di ) );
        std::vector<Patch> p;
        N                  inst = tree.root.find( "instances" );
        const size_t       end = inst ? inst.begin() : tree.root.end() - 1;
        const size_t       at = wsStart( tree.body, end );
        p.push_back( { at, at, pins } );

        if( grow > 0.005 )
        {
            // the lower edge goes down, and what hangs on it
            const double old = sh.pos.y + sh.size.y;

            if( N size = tree.root.find( "size" ) )
                setNumber( p, size.arg( 1 ), roundIU( sh.size.y + grow ) );

            for( N k = tree.root.first(); k; k = k.next() )
            {
                if( !k.isList() || ( k.head() != "property" && k.head() != "pin" ) )
                    continue;

                N kat = k.find( "at" );

                if( kat && kat.num( 1 ) > old - 0.01 )
                    setNumber( p, kat.arg( 1 ), roundIU( kat.num( 1 ) + grow ) );
            }
        }

        c.replace( di, tree.body, p );

        for( const Pt& q : added )
            g.anchors.push_back( { q, GAnchor::SHEET_PIN, aSheet } );

        fixJunctions( g, added, true, false );
        writeGeo( c, g );
        c.commit();

        if( aAdded )
            *aAdded = (int) added.size();

        return true;
    } );
}


bool SchSetLabelShape( SchEditTarget& t, int aLabel, LabelShape aShape, std::string& err )
{
    Ctx c( t );

    if( !c.Init( err ) || !checkIndex( aLabel, c.sc->labels.size(), err ) )
        return false;

    const SchLabel& L = c.sc->labels[(size_t) aLabel];
    const int       di = c.docItem( L.item );

    if( di < 0 || ( L.kind != SchLabel::HIERARCHICAL && L.kind != SchLabel::GLOBAL ) || L.shape == aShape )
    {
        err = di < 0 ? Tr( "Item not found in the file" ) : Tr( "No change" );
        return false;
    }

    return runEdit( t, err, [&]()
    {
        c.begin( TrF( "Change label {0}", { L.text } ) );
        ItemTree           tree( c.body( di ) );
        std::vector<Patch> p;

        if( N shape = tree.root.find( "shape" ) )
            p.push_back( { shape.begin(), shape.end(), std::string( "(shape " ) + shapeWord( aShape ) + ")" } );

        c.replace( di, tree.body, p );
        c.commit();
        return true;
    } );
}

} // namespace kp
