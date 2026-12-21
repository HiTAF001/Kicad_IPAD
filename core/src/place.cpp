/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */
#include "place.h"
#include "i18n.h"
#include "sexpr.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace kp
{

namespace
{

constexpr int kKicad8Version = 20240108;
constexpr int kKicad9Version = 20241229;
constexpr int kFirstAffineVersion = 20260616; ///< footprint (transform ...) files (KiCad 11)

struct Patch
{
    size_t      begin;
    size_t      end;
    std::string text;
};

std::string applyPatches( const std::string& aSource, std::vector<Patch> aPatches )
{
    std::stable_sort( aPatches.begin(), aPatches.end(),
                      []( const Patch& a, const Patch& b ) { return a.begin < b.begin; } );
    std::string out;
    size_t      pos = 0;

    for( const Patch& p : aPatches )
    {
        if( p.begin < pos )
            continue;

        out.append( aSource, pos, p.begin - pos );
        out += p.text;
        pos = p.end;
    }

    out.append( aSource, pos, std::string::npos );
    return out;
}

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
};

double normalizeAngle( double a )
{
    a = std::fmod( a, 360.0 );

    if( a < 0 )
        a += 360.0;

    if( std::fabs( a - 360.0 ) < 1e-9 || std::fabs( a ) < 1e-9 )
        a = 0.0;

    return a;
}

/// Whitespace in front of aParent's children (taken from its last list child), "" if none.
std::string childIndent( const ItemTree& aTree, N aParent )
{
    N last;

    for( N c = aParent.first(); c; c = c.next() )
    {
        if( c.isList() )
            last = c;
    }

    if( !last )
        return " ";

    size_t b = last.begin();
    size_t a = b;

    while( a > 0 && ( aTree.body[a - 1] == ' ' || aTree.body[a - 1] == '\t' || aTree.body[a - 1] == '\n'
                      || aTree.body[a - 1] == '\r' ) )
        --a;

    std::string ws = aTree.body.substr( a, b - a );
    return ws.empty() ? " " : ws;
}

/// Remove aChild with the whitespace in front of it.
void removeChild( const ItemTree& aTree, N aChild, std::vector<Patch>& aPatches )
{
    size_t a = aChild.begin();

    while( a > 0 && ( aTree.body[a - 1] == ' ' || aTree.body[a - 1] == '\t' || aTree.body[a - 1] == '\n'
                      || aTree.body[a - 1] == '\r' ) )
        --a;

    aPatches.push_back( { a, aChild.end(), std::string() } );
}

bool textKeepsUpright( N aText )
{
    if( N at = aText.find( "at" ) )
    {
        for( N c = at.first(); c; c = c.next() )
        {
            if( c.isAtom() && !c.isString() && c.text() == "unlocked" )
                return false;
        }
    }

    if( N u = aText.find( "unlocked" ) )
    {
        std::string_view v = u.str( 0 );
        return !( v.empty() || v == "yes" || v == "true" );
    }

    return true;
}

void flipJustify( N aText, std::vector<Patch>& aPatches )
{
    N eff = aText.find( "effects" );
    N just = eff ? eff.find( "justify" ) : N();

    if( !just )
        return;

    std::string text = "(justify";
    bool        changed = false;

    for( N c = just.first().next(); c; c = c.next() )
    {
        std::string w( c.text() );

        if( w == "left" )        { w = "right"; changed = true; }
        else if( w == "right" )  { w = "left"; changed = true; }
        else if( w == "top" )    { w = "bottom"; changed = true; }
        else if( w == "bottom" ) { w = "top"; changed = true; }

        text += " " + w;
    }

    if( changed )
        aPatches.push_back( { just.begin(), just.end(), text + ")" } );
}

/// "(at x y [angle] [extra])" with the angle increased by aDelta (omitted when 0).
std::string turnedAt( const ItemTree& aTree, N aAt, double aDelta )
{
    N           a = aAt.arg( 2 );
    bool        hasAngle = a && a.isNumber();
    double      angle = normalizeAngle( ( hasAngle ? ParseNumber( a.text() ) : 0.0 ) + aDelta );
    std::string s = "(at " + FormatNumber( aAt.num( 0 ) ) + " " + FormatNumber( aAt.num( 1 ) );

    if( angle != 0.0 || hasAngle )
        s += " " + FormatNumber( angle );

    for( N c = hasAngle ? a.next() : aAt.arg( 2 ); c; c = c.next() )
        s += " " + std::string( aTree.body, c.begin(), c.end() - c.begin() );

    return s + ")";
}

bool isCopperLayerName( std::string_view aName )
{
    return aName.size() > 3 && aName.substr( aName.size() - 3 ) == ".Cu";
}

bool padOnCopper( N aPad )
{
    N layers = aPad.find( "layers" );

    if( !layers )
        return false;

    for( N c = layers.arg( 0 ); c; c = c.next() )
    {
        if( isCopperLayerName( c.text() ) )
            return true;
    }

    return false;
}

std::string idText( int aVersion, const std::string& aUuid )
{
    if( aVersion >= 20231100 )
        return "(uuid " + QuoteString( aUuid ) + ")";

    return "(tstamp " + aUuid + ")";
}

/// Heads of footprint children that carry their own UUID.
bool hasOwnId( std::string_view aHead )
{
    static const char* heads[] = { "property",  "fp_text",  "fp_text_box", "fp_line", "fp_rect", "fp_circle",
                                   "fp_arc",    "fp_poly",  "fp_curve",    "pad",     "zone",    "group",
                                   "dimension", "image",    "table",       "barcode" };

    for( const char* h : heads )
    {
        if( aHead == h )
            return true;
    }

    return false;
}

std::string layerName( const Board& aBoard, const char* aCanonical )
{
    for( const Layer& L : aBoard.layers )
    {
        if( L.canonical == aCanonical )
            return L.fileName.empty() ? L.canonical : L.fileName;
    }

    return std::string();
}

} // anonymous namespace


std::string NewBoardText( int aCopperLayers )
{
    int n = std::max( 2, std::min( 32, aCopperLayers ) );
    n += n % 2;

    std::string s = "(kicad_pcb\n\t(version 20260206)\n\t(generator \"netloom\")\n\t(generator_version \"0.8\")\n"
                    "\t(general\n\t\t(thickness 1.6)\n\t\t(legacy_teardrops no)\n\t)\n\t(paper \"A4\")\n\t(layers\n";
    s += "\t\t(0 \"F.Cu\" signal)\n";

    for( int i = 1; i <= n - 2; ++i )
        s += "\t\t(" + std::to_string( 2 * i + 2 ) + " \"In" + std::to_string( i ) + ".Cu\" signal)\n";

    s += "\t\t(2 \"B.Cu\" signal)\n";

    static const char* other[] = { "(9 \"F.Adhes\" user \"F.Adhesive\")", "(11 \"B.Adhes\" user \"B.Adhesive\")",
                                   "(13 \"F.Paste\" user)", "(15 \"B.Paste\" user)",
                                   "(5 \"F.SilkS\" user \"F.Silkscreen\")", "(7 \"B.SilkS\" user \"B.Silkscreen\")",
                                   "(1 \"F.Mask\" user)", "(3 \"B.Mask\" user)",
                                   "(17 \"Dwgs.User\" user \"User.Drawings\")", "(19 \"Cmts.User\" user \"User.Comments\")",
                                   "(21 \"Eco1.User\" user \"User.Eco1\")", "(23 \"Eco2.User\" user \"User.Eco2\")",
                                   "(25 \"Edge.Cuts\" user)", "(27 \"Margin\" user)",
                                   "(31 \"F.CrtYd\" user \"F.Courtyard\")", "(29 \"B.CrtYd\" user \"B.Courtyard\")",
                                   "(35 \"F.Fab\" user)", "(33 \"B.Fab\" user)" };

    for( const char* l : other )
        s += std::string( "\t\t" ) + l + "\n";

    s += "\t)\n\t(setup\n\t\t(pad_to_mask_clearance 0)\n\t\t(allow_soldermask_bridges_in_footprints no)\n\t)\n"
         "\t(embedded_fonts no)\n)\n";
    return s;
}


std::vector<FpLibRow> ParseFpLibTable( const std::string& aText )
{
    std::vector<FpLibRow> rows;
    ItemTree              tree( aText );

    for( N top = tree.root.isList() && tree.root.head() == "fp_lib_table" ? tree.root : tree.root.first(); top;
         top = top.next() )
    {
        if( !top.isList() || top.head() != "fp_lib_table" )
            continue;

        top.each( "lib",
                  [&]( N lib )
                  {
                      FpLibRow r;
                      auto     get = [&]( const char* k ) { N n = lib.find( k ); return n ? std::string( n.str( 0 ) ) : std::string(); };
                      r.name = get( "name" );
                      r.type = get( "type" );
                      r.uri = get( "uri" );
                      r.options = get( "options" );
                      r.descr = get( "descr" );

                      if( !r.name.empty() )
                          rows.push_back( r );
                  } );

        break;
    }

    return rows;
}


std::string ExpandLibUri( const std::string& aUri, const std::vector<std::pair<std::string, std::string>>& aVars )
{
    std::string out;

    for( size_t i = 0; i < aUri.size(); )
    {
        if( aUri[i] == '$' && i + 1 < aUri.size() && ( aUri[i + 1] == '{' || aUri[i + 1] == '(' ) )
        {
            char   close = aUri[i + 1] == '{' ? '}' : ')';
            size_t e = aUri.find( close, i + 2 );

            if( e != std::string::npos )
            {
                std::string name = aUri.substr( i + 2, e - i - 2 );
                auto        it = std::find_if( aVars.begin(), aVars.end(),
                                               [&]( const auto& v ) { return v.first == name; } );

                if( it != aVars.end() )
                {
                    out += it->second;
                    i = e + 1;
                    continue;
                }
            }
        }

        out += aUri[i++];
    }

    return out;
}


void SplitFpid( const std::string& aFpid, std::string& aLib, std::string& aName )
{
    size_t c = aFpid.find( ':' );

    if( c == std::string::npos )
    {
        aLib.clear();
        aName = aFpid;
        return;
    }

    aLib = aFpid.substr( 0, c );
    aName = aFpid.substr( c + 1 );
}


std::string DocumentNewline( const Document& aDoc )
{
    return aDoc.LastItemWhitespace().find( '\r' ) != std::string::npos ? "\r\n" : "\n";
}


bool FootprintItemText( const Board& aBoard, const NewFootprint& aFp, const std::string& aNewline,
                        std::string& aOut, std::string& aError )
{
    if( aBoard.version < kKicad8Version || aBoard.version >= kFirstAffineVersion )
    {
        aError = Tr( "Placing footprints needs a KiCad 8, 9 or 10 board" );
        return false;
    }

    ItemTree tree( aFp.libText );
    N        fp = tree.root;

    if( fp && fp.isList() && fp.head() != "footprint" && fp.head() != "module" )
        fp = fp.first();

    if( !fp || !fp.isList() || ( fp.head() != "footprint" && fp.head() != "module" ) )
    {
        aError = Tr( "The library file is not a footprint" );
        return false;
    }

    const int          ver = aBoard.version;
    const double       A = normalizeAngle( aFp.angle );
    const std::string  ind = childIndent( tree, fp );
    std::vector<Patch> patches;
    std::map<std::string, std::string> newIds; // library UUID -> placed UUID

    auto freshId = [&]( const std::string& aOld )
    {
        std::string id = NewUuid();

        if( !aOld.empty() )
            newIds[aOld] = id;

        return id;
    };

    // header: "module" (KiCad 5 libraries) becomes "footprint", the name becomes the library id
    N head = fp.first();
    N name = fp.arg( 0 );
    patches.push_back( { head.begin(), head.end(), "footprint" } );

    if( name && name.isAtom() )
    {
        std::string id = aFp.fpid.empty() ? std::string( name.text() ) : aFp.fpid;
        patches.push_back( { name.begin(), name.end(), QuoteString( id ) } );
    }

    N layer, lastProperty, at, ownId;

    for( N c = fp.arg( 1 ); c; c = c.next() )
    {
        if( !c.isList() )
            continue;

        std::string_view h = c.head();

        if( h == "version" || h == "generator" || h == "generator_version" || h == "tedit" || h == "path"
            || h == "sheetname" || h == "sheetfile" )
            removeChild( tree, c, patches );
        else if( h == "layer" )
            layer = c;
        else if( h == "at" )
            at = c;
        else if( h == "uuid" || h == "tstamp" )
            ownId = c;
        else if( h == "property" || ( h == "fp_text" && !lastProperty ) )
            lastProperty = c;
    }

    // footprint id and position, after the layer
    std::string atText = "(at " + FormatNumber( aFp.pos.x ) + " " + FormatNumber( aFp.pos.y )
                         + ( A != 0.0 ? " " + FormatNumber( A ) : std::string() ) + ")";
    std::string idTok = idText( ver, freshId( ownId ? std::string( ownId.str( 0 ) ) : std::string() ) );

    if( ownId )
        patches.push_back( { ownId.begin(), ownId.end(), idTok } );

    if( at )
        patches.push_back( { at.begin(), at.end(), atText } );

    if( layer )
    {
        if( aFp.locked )
        {
            N anchor = name ? name : head;
            patches.push_back( { anchor.end(), anchor.end(), ind + "(locked yes)" } );
        }

        std::string ins = ( ownId ? std::string() : ind + idTok ) + ( at ? std::string() : ind + atText );
        patches.push_back( { layer.end(), layer.end(), ins } );
    }
    else
    {
        std::string ins = ( aFp.locked ? ind + "(locked yes)" : std::string() ) + ind + "(layer \"F.Cu\")"
                          + ( ownId ? std::string() : ind + idTok ) + ( at ? std::string() : ind + atText );
        N anchor = name ? name : head;
        patches.push_back( { anchor.end(), anchor.end(), ins } );
    }

    // children: fresh UUIDs, reference / value / fields, pad nets, board-frame angles
    std::vector<std::pair<std::string, std::string>> fields = aFp.fields;

    if( !aFp.reference.empty() )
        fields.insert( fields.begin(), { "Reference", aFp.reference } );

    if( !aFp.value.empty() )
        fields.insert( fields.begin() + ( aFp.reference.empty() ? 0 : 1 ), { "Value", aFp.value } );

    std::vector<bool> fieldDone( fields.size(), false );

    auto setField = [&]( const std::string& aName, N aValueNode )
    {
        for( size_t i = 0; i < fields.size(); ++i )
        {
            if( !fieldDone[i] && fields[i].first == aName )
            {
                fieldDone[i] = true;
                patches.push_back( { aValueNode.begin(), aValueNode.end(), QuoteString( fields[i].second ) } );
                return;
            }
        }
    };

    std::vector<N>           groups;
    std::vector<std::string> libFields;

    for( N c = fp.arg( 1 ); c; c = c.next() )
    {
        if( !c.isList() || !hasOwnId( c.head() ) )
            continue;

        std::string_view h = c.head();
        std::string      sub = childIndent( tree, c );
        std::string      tail; // inserted after the last child

        if( h == "group" )
            groups.push_back( c );

        // a fresh UUID (old ones are mapped for group members)
        N id = c.find( "uuid" );

        if( !id )
            id = c.find( "tstamp" );

        std::string newId = idText( ver, freshId( id ? std::string( id.str( 0 ) ) : std::string() ) );

        if( id )
            patches.push_back( { id.begin(), id.end(), newId } );

        if( h == "property" )
        {
            libFields.push_back( std::string( c.str( 0 ) ) );

            if( N v = c.arg( 1 ) )
                setField( std::string( c.str( 0 ) ), v );
        }
        else if( h == "fp_text" )
        {
            std::string_view kind = c.str( 0 );

            if( kind == "reference" && c.arg( 1 ) )
                setField( "Reference", c.arg( 1 ) );
            else if( kind == "value" && c.arg( 1 ) )
                setField( "Value", c.arg( 1 ) );
        }

        // texts: angles in the board frame, kept upright like KiCad does
        if( ( h == "property" || h == "fp_text" ) && A != 0.0 )
        {
            if( N tat = c.find( "at" ) )
            {
                N      a = tat.arg( 2 );
                double stored = a && a.isNumber() ? ParseNumber( a.text() ) : 0.0;
                double delta = A;

                if( textKeepsUpright( c ) && normalizeAngle( stored + A ) >= 180.0 - 1e-9 )
                {
                    delta += 180.0;
                    flipJustify( c, patches );
                }

                patches.push_back( { tat.begin(), tat.end(), turnedAt( tree, tat, delta ) } );
            }
        }

        if( h == "pad" )
        {
            if( A != 0.0 )
            {
                if( N pat = c.find( "at" ) )
                    patches.push_back( { pat.begin(), pat.end(), turnedAt( tree, pat, A ) } );
            }

            std::string number( c.str( 0 ) );
            bool        copper = padOnCopper( c );

            for( N old : { c.find( "net" ), c.find( "pinfunction" ), c.find( "pintype" ) } )
            {
                if( old )
                    removeChild( tree, old, patches );
            }

            for( const NewFootprint::PadNet& pn : aFp.pads )
            {
                if( pn.number != number || number.empty() )
                    continue;

                if( copper && !pn.net.empty() )
                {
                    if( !aBoard.netTable && ver >= 20251000 )
                    {
                        tail += sub + "(net " + QuoteString( pn.net ) + ")";
                    }
                    else
                    {
                        int code = pn.code;

                        for( size_t k = 1; code < 0 && k < aBoard.nets.size(); ++k )
                        {
                            if( aBoard.nets[k] == pn.net && k < aBoard.netCode.size() )
                                code = aBoard.netCode[k];
                        }

                        if( code < 0 )
                        {
                            aError = TrF( "Net {0} is not on the board", { pn.net } );
                            return false;
                        }

                        tail += sub + "(net " + std::to_string( code ) + " " + QuoteString( pn.net ) + ")";
                    }
                }

                if( copper && !pn.function.empty() )
                    tail += sub + "(pinfunction " + QuoteString( pn.function ) + ")";

                if( !pn.type.empty() )
                    tail += sub + "(pintype " + QuoteString( pn.type ) + ")";

                break;
            }
        }

        // footprint zones are stored in board coordinates in KiCad 8-10 files
        if( h == "zone" )
        {
            std::vector<N> xys;
            std::vector<N> stack { c };

            while( !stack.empty() )
            {
                N n = stack.back();
                stack.pop_back();

                for( N k = n.first(); k; k = k.next() )
                {
                    if( !k.isList() )
                        continue;

                    if( k.head() == "xy" )
                        xys.push_back( k );
                    else
                        stack.push_back( k );
                }
            }

            for( N xy : xys )
            {
                Pt p = RotatePt( Pt( aFp.pos.x + xy.num( 0 ), aFp.pos.y + xy.num( 1 ) ), aFp.pos, A );
                patches.push_back( { xy.begin(), xy.end(), "(xy " + FormatNumber( p.x ) + " " + FormatNumber( p.y ) + ")" } );
            }
        }

        if( !id )
            tail += sub + newId;

        if( !tail.empty() )
        {
            N last;

            for( N k = c.first(); k; k = k.next() )
                last = k;

            patches.push_back( { last.end(), last.end(), tail } );
        }
    }

    // fields the library does not have, and the symbol association, after the last property
    std::string extra;
    std::string fabLayer = QuoteString( layerName( aBoard, "F.Fab" ).empty() ? "F.Fab" : layerName( aBoard, "F.Fab" ) );

    // KiCad gives every footprint a Datasheet and a Description field (hidden, upright)
    for( const char* mandatory : { "Datasheet", "Description" } )
    {
        if( std::find( libFields.begin(), libFields.end(), mandatory ) != libFields.end() )
            continue;

        std::string value;

        for( size_t i = 0; i < fields.size(); ++i )
        {
            if( !fieldDone[i] && fields[i].first == mandatory )
            {
                value = fields[i].second;
                fieldDone[i] = true;
            }
        }

        double      up = A >= 180.0 - 1e-9 ? normalizeAngle( A + 180.0 ) : A;
        std::string in = ind + "\t";
        extra += ind + "(property " + QuoteString( mandatory ) + " " + QuoteString( value ) + in + "(at 0 0 "
                 + FormatNumber( up ) + ")" + in + "(layer " + fabLayer + ")" + in + "(hide yes)" + in
                 + idText( ver, NewUuid() ) + in + "(effects" + in + "\t(font" + in + "\t\t(size 1.27 1.27)" + in
                 + "\t)" + in + ")" + ind + ")";
    }

    for( size_t i = 0; i < fields.size(); ++i )
    {
        if( fieldDone[i] || fields[i].first == "Footprint" )
            continue;


        std::string in = ind + "\t";
        extra += ind + "(property " + QuoteString( fields[i].first ) + " " + QuoteString( fields[i].second ) + in
                 + "(at 0 0 " + FormatNumber( A ) + ")" + in + "(layer " + fabLayer + ")" + in + "(hide yes)" + in
                 + idText( ver, NewUuid() ) + in + "(effects" + in + "\t(font" + in + "\t\t(size 1 1)" + in
                 + "\t\t(thickness 0.15)" + in + "\t)" + in + ")" + ind + ")";
    }

    if( !aFp.path.empty() )
    {
        extra += ind + "(path " + QuoteString( aFp.path ) + ")";

        if( ver >= kKicad8Version )
        {
            extra += ind + "(sheetname " + QuoteString( aFp.sheetName.empty() ? "/" : aFp.sheetName ) + ")";
            extra += ind + "(sheetfile " + QuoteString( aFp.sheetFile ) + ")";
        }
    }

    // fabrication attributes from the symbol, in KiCad's token order
    if( aFp.setAttributes )
    {
        N           attr = fp.find( "attr" );
        std::string type;
        bool        boardOnly = false, noCourtyard = false, bridges = false;

        for( N k = attr ? attr.arg( 0 ) : N(); k; k = k.next() )
        {
            std::string_view w = k.text();

            if( w == "smd" || w == "through_hole" )
                type = std::string( w );
            else if( w == "board_only" )
                boardOnly = true;
            else if( w == "allow_missing_courtyard" )
                noCourtyard = true;
            else if( w == "allow_soldermask_bridges" )
                bridges = true;
        }

        std::string t = "(attr";
        t += type.empty() ? "" : " " + type;
        t += boardOnly ? " board_only" : "";
        t += aFp.excludeFromPosFiles ? " exclude_from_pos_files" : "";
        t += aFp.excludeFromBom ? " exclude_from_bom" : "";
        t += noCourtyard ? " allow_missing_courtyard" : "";
        t += aFp.dnp ? " dnp" : "";
        t += bridges ? " allow_soldermask_bridges" : "";
        t += ")";

        if( attr && t == "(attr)" )
            removeChild( tree, attr, patches );
        else if( attr )
            patches.push_back( { attr.begin(), attr.end(), t } );
        else if( t != "(attr)" )
            extra += ind + t;
    }

    if( !extra.empty() )
    {
        size_t pos = lastProperty ? lastProperty.end() : ( layer ? layer.end() : name.end() );
        patches.push_back( { pos, pos, extra } );
    }

    // group members follow their items' new UUIDs
    for( N g : groups )
    {
        if( N m = g.find( "members" ) )
        {
            for( N k = m.arg( 0 ); k; k = k.next() )
            {
                auto it = newIds.find( std::string( k.text() ) );

                if( it != newIds.end() )
                    patches.push_back( { k.begin(), k.end(), QuoteString( it->second ) } );
            }
        }
    }

    std::string text = applyPatches( tree.body, patches );
    text = text.substr( fp.begin() - 0, std::string::npos );
    text.resize( text.size() - ( tree.body.size() - fp.end() ) );

    // one level deeper than in the library file, with the board's line ending
    std::string out;
    out.reserve( text.size() + text.size() / 16 );

    for( size_t i = 0; i < text.size(); ++i )
    {
        if( text[i] == '\r' )
            continue;

        if( text[i] == '\n' )
            out += aNewline + "\t";
        else
            out += text[i];
    }

    aOut = std::move( out );
    return true;
}


bool AddFootprints( EditTarget& t, const std::vector<NewFootprint>& aFps, const std::string& aLabel,
                    std::string& aError )
{
    if( aFps.empty() )
    {
        aError = Tr( "Nothing to add" );
        return false;
    }

    std::string nl = DocumentNewline( t.doc );
    std::vector<std::string> texts;

    for( const NewFootprint& f : aFps )
    {
        std::string text;
        bool        ok = false;

        if( !f.uuidSeed.empty() )
        {
            ScopedUuidSeed seed( f.uuidSeed );
            ok = FootprintItemText( t.board, f, nl, text, aError );
        }
        else
        {
            ok = FootprintItemText( t.board, f, nl, text, aError );
        }

        if( !ok )
            return false;

        texts.push_back( std::move( text ) );
    }

    t.doc.Begin( aLabel );

    for( const std::string& text : texts )
        t.doc.Append( text, nl + "\t" );

    t.doc.Commit();
    return true;
}


bool AddBoardOutline( EditTarget& t, const std::vector<Pt>& aPoints, std::string& aError )
{
    if( aPoints.size() < 2 )
    {
        aError = Tr( "A board outline needs at least two points" );
        return false;
    }

    std::string edge = layerName( t.board, "Edge.Cuts" );

    if( edge.empty() )
    {
        aError = Tr( "The board has no Edge.Cuts layer" );
        return false;
    }

    const int   ver = t.board.version;
    bool        multi = ver >= 20231100;
    std::string nl = DocumentNewline( t.doc );
    std::string in = multi ? nl + "\t\t" : std::string( " " );
    std::string end = multi ? nl + "\t)" : std::string( ")" );
    std::string stroke = multi ? "(stroke" + in + "\t(width 0.05)" + in + "\t(type default)" + in + ")"
                               : std::string( "(stroke (width 0.05) (type default))" );
    std::string fill = std::string( "(fill " ) + ( ver >= kKicad9Version ? "no" : "none" ) + ")";
    std::string text;

    if( aPoints.size() == 2 )
    {
        Pt a( std::min( aPoints[0].x, aPoints[1].x ), std::min( aPoints[0].y, aPoints[1].y ) );
        Pt b( std::max( aPoints[0].x, aPoints[1].x ), std::max( aPoints[0].y, aPoints[1].y ) );

        if( b.x - a.x < 1e-3 || b.y - a.y < 1e-3 )
        {
            aError = Tr( "The board outline is too small" );
            return false;
        }

        text = "(gr_rect" + in + "(start " + FormatNumber( a.x ) + " " + FormatNumber( a.y ) + ")" + in + "(end "
               + FormatNumber( b.x ) + " " + FormatNumber( b.y ) + ")";
    }
    else
    {
        text = "(gr_poly" + in + "(pts" + in + "\t";

        for( size_t i = 0; i < aPoints.size(); ++i )
            text += ( i ? " " : "" ) + std::string( "(xy " ) + FormatNumber( aPoints[i].x ) + " "
                    + FormatNumber( aPoints[i].y ) + ")";

        text += in + ")";
    }

    text += in + stroke + in + fill + in + "(layer " + QuoteString( edge ) + ")";

    if( ver >= 20200000 )
        text += in + idText( ver, NewUuid() );

    text += end;

    t.doc.Begin( Tr( "Add board outline" ) );
    t.doc.Append( text, nl + "\t" );
    t.doc.Commit();
    return true;
}

} // namespace kp
