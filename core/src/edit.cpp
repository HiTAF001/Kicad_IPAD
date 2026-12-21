/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */
#include "edit.h"
#include "i18n.h"
#include "sexpr.h"
#include "zone_fill.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <random>

namespace kp
{

static constexpr int FIRST_FP_AFFINE_TRANSFORM = 20260616;

std::string FormatNumber( double v )
{
    if( std::fabs( v ) < 5e-7 )
        return "0";

    char buf[64];
    snprintf( buf, sizeof( buf ), "%.6f", v );
    std::string s( buf );

    while( !s.empty() && s.back() == '0' )
        s.pop_back();

    if( !s.empty() && s.back() == '.' )
        s.pop_back();

    if( s == "-0" )
        s = "0";

    return s;
}


std::string QuoteString( const std::string& t )
{
    std::string out = "\"";

    for( char c : t )
    {
        switch( c )
        {
        case '\\': out += "\\\\"; break;
        case '"': out += "\\\""; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        default: out += c;
        }
    }

    out += "\"";
    return out;
}


namespace
{

double normalizeAngle( double a )
{
    a = std::fmod( a, 360.0 );

    if( a < 0 )
        a += 360.0;

    if( std::fabs( a - 360.0 ) < 1e-9 || std::fabs( a ) < 1e-9 )
        a = 0.0;

    return a;
}

struct Patch
{
    size_t      begin;
    size_t      end;
    std::string text;
};

std::string applyPatches( const std::string& src, std::vector<Patch> patches )
{
    std::sort( patches.begin(), patches.end(),
               []( const Patch& a, const Patch& b ) { return a.begin < b.begin; } );

    std::string out;
    out.reserve( src.size() + 64 );
    size_t pos = 0;

    for( const Patch& p : patches )
    {
        if( p.begin < pos ) // overlapping patch: ignore (should not happen)
            continue;

        out.append( src, pos, p.begin - pos );
        out += p.text;
        pos = p.end;
    }

    out.append( src, pos, std::string::npos );
    return out;
}

/// A parsed copy of one document item, with byte offsets.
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

std::string atText( const char* aKey, double x, double y, const std::string& aAngle )
{
    std::string s = std::string( "(" ) + aKey + " " + FormatNumber( x ) + " " + FormatNumber( y );

    if( !aAngle.empty() )
        s += " " + aAngle;

    return s + ")";
}

/// Patch an "(at x y [angle] [extra...])" node keeping extra atoms (e.g. "unlocked").
Patch rewriteAt( const ItemTree& t, N at, const Pt* aNewPos, const double* aDeltaAngle )
{
    double      x = at.num( 0 ), y = at.num( 1 );
    N           a = at.arg( 2 );
    bool        hasAngle = a && a.isNumber();
    double      angle = hasAngle ? ParseNumber( a.text() ) : 0.0;
    std::string extra;

    for( N c = hasAngle ? a.next() : at.arg( 2 ); c; c = c.next() )
        extra += " " + std::string( t.body, c.begin(), c.end() - c.begin() );

    if( aNewPos )
    {
        x = aNewPos->x;
        y = aNewPos->y;
    }

    std::string angleText;

    if( aDeltaAngle )
    {
        double na = normalizeAngle( angle + *aDeltaAngle );

        if( na != 0.0 )
            angleText = FormatNumber( na );
    }
    else if( hasAngle )
    {
        angleText = std::string( a.text() );
    }

    std::string text = atText( "at", x, y, angleText );
    text.insert( text.size() - 1, extra );
    return { at.begin(), at.end(), text };
}

/// Collect all (xy x y) nodes below aNode.
void collectXY( N aNode, std::vector<N>& aOut )
{
    for( N c = aNode.first(); c; c = c.next() )
    {
        if( !c.isList() )
            continue;

        if( c.head() == "xy" )
            aOut.push_back( c );
        else
            collectXY( c, aOut );
    }
}

bool isLocked( N aNode )
{
    // "(footprint locked ...)", "(segment ... (locked yes))", "(via locked ...)"
    for( N c = aNode.arg( 0 ); c; c = c.next() )
    {
        if( c.isAtom() && !c.isString() && c.text() == "locked" )
            return true;

        if( c.isList() && c.head() == "locked" )
        {
            std::string_view v = c.str( 0 );
            return v.empty() || v == "yes" || v == "true";
        }
    }

    return false;
}

/// "keep upright" unless the text says "unlocked" (inside "at" in old files, a list in new ones).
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

/// Mirror left/right and top/bottom in the text's "(effects (justify ...))".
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

int docIndex( const EditTarget& t, int aParseIndex )
{
    if( aParseIndex < 0 || aParseIndex >= (int) t.docMap.size() )
        return -1;

    return t.docMap[(size_t) aParseIndex];
}

const Footprint* footprintOf( const EditTarget& t, int aFp, std::string& err )
{
    if( aFp < 0 || aFp >= (int) t.board.footprints.size() )
    {
        err = Tr( "Invalid footprint" );
        return nullptr;
    }

    return &t.board.footprints[(size_t) aFp];
}

} // anonymous namespace


bool MoveFootprint( EditTarget& t, int aFp, double dx, double dy, std::string& err )
{
    const Footprint* fp = footprintOf( t, aFp, err );

    if( !fp )
        return false;

    int di = docIndex( t, fp->docItem );

    if( di < 0 )
    {
        err = Tr( "Footprint not found in the file" );
        return false;
    }

    ItemTree tree( t.doc.Item( (size_t) di ).body );

    if( isLocked( tree.root ) )
    {
        err = TrF( "{0} is locked. You can unlock it in KiCad.",
                   { fp->reference.empty() ? std::string( Tr( "Footprint" ) ) : fp->reference } );
        return false;
    }

    std::vector<Patch> patches;

    if( N at = tree.root.find( "at" ) )
    {
        Pt np( at.num( 0 ) + dx, at.num( 1 ) + dy );
        patches.push_back( rewriteAt( tree, at, &np, nullptr ) );
    }

    if( N tr = tree.root.find( "transform" ) )
    {
        if( N tl = tr.find( "translate" ) )
        {
            patches.push_back( { tl.begin(), tl.end(),
                                 "(translate " + FormatNumber( tl.num( 0 ) + dx ) + " "
                                         + FormatNumber( tl.num( 1 ) + dy ) + ")" } );
        }
    }

    if( patches.empty() )
    {
        err = Tr( "Footprint position not found" );
        return false;
    }

    // footprint zones are stored in board coordinates in pre-KiCad 11 files
    if( t.board.version < FIRST_FP_AFFINE_TRANSFORM )
    {
        tree.root.each( "zone",
                        [&]( N zone )
                        {
                            std::vector<N> xys;
                            collectXY( zone, xys );

                            for( N xy : xys )
                            {
                                patches.push_back( { xy.begin(), xy.end(),
                                                     "(xy " + FormatNumber( xy.num( 0 ) + dx ) + " "
                                                             + FormatNumber( xy.num( 1 ) + dy ) + ")" } );
                            }
                        } );
    }

    t.doc.Begin( TrF( "Move {0}", { fp->reference } ) );
    t.doc.Replace( di, applyPatches( tree.body, patches ) );
    t.doc.Commit();
    return true;
}


bool RotateFootprint( EditTarget& t, int aFp, double deg, std::string& err )
{
    const Footprint* fp = footprintOf( t, aFp, err );

    if( !fp )
        return false;

    int di = docIndex( t, fp->docItem );

    if( di < 0 )
    {
        err = Tr( "Footprint not found in the file" );
        return false;
    }

    ItemTree tree( t.doc.Item( (size_t) di ).body );

    if( isLocked( tree.root ) )
    {
        err = TrF( "{0} is locked. You can unlock it in KiCad.",
                   { fp->reference.empty() ? std::string( Tr( "Footprint" ) ) : fp->reference } );
        return false;
    }

    bool affine = t.board.version >= FIRST_FP_AFFINE_TRANSFORM;
    std::vector<Patch> patches;

    if( N at = tree.root.find( "at" ) )
        patches.push_back( rewriteAt( tree, at, nullptr, &deg ) );

    if( N tr = tree.root.find( "transform" ) )
    {
        if( N ro = tr.find( "rotate" ) )
        {
            patches.push_back( { ro.begin(), ro.end(),
                                 "(rotate " + FormatNumber( normalizeAngle( ro.num( 0 ) + deg ) ) + ")" } );
        }
        else
        {
            // insert a rotate node right after "(transform"
            size_t pos = tr.first().end();
            patches.push_back( { pos, pos, " (rotate " + FormatNumber( normalizeAngle( deg ) ) + ")" } );
        }
    }

    // pad orientations are stored in board frame
    tree.root.each( "pad",
                    [&]( N pad )
                    {
                        if( N at = pad.find( "at" ) )
                            patches.push_back( rewriteAt( tree, at, nullptr, &deg ) );
                    } );

    // Footprint texts. Pre-KiCad 11 files store their angle in board frame, so it turns with
    // the footprint; newer files store it relative to the footprint. Either way KiCad then
    // keeps "keep upright" texts readable: a board angle of 180..360 is turned by 180 and the
    // justification mirrored (PCB_TEXT::KeepUpright).
    double newOrientation = normalizeAngle( fp->angle + deg );

    for( const char* key : { "fp_text", "property" } )
    {
        tree.root.each( key,
                        [&]( N text )
                        {
                            N at = text.find( "at" );

                            if( !at )
                                return;

                            N    a = at.arg( 2 );
                            double stored = a && a.isNumber() ? ParseNumber( a.text() ) : 0.0;
                            double delta = affine ? 0.0 : deg;
                            double board = normalizeAngle( affine ? stored + newOrientation : stored + deg );

                            if( textKeepsUpright( text ) && board >= 180.0 - 1e-9 )
                            {
                                delta += 180.0;
                                flipJustify( text, patches );
                            }

                            if( delta != 0.0 )
                                patches.push_back( rewriteAt( tree, at, nullptr, &delta ) );
                        } );
    }

    if( !affine )
    {
        // and footprint zones are in board coordinates: rotate around the anchor
        tree.root.each( "zone",
                        [&]( N zone )
                        {
                            std::vector<N> xys;
                            collectXY( zone, xys );

                            for( N xy : xys )
                            {
                                Pt p = RotatePt( Pt( xy.num( 0 ), xy.num( 1 ) ), fp->pos, deg );
                                patches.push_back( { xy.begin(), xy.end(),
                                                     "(xy " + FormatNumber( p.x ) + " " + FormatNumber( p.y ) + ")" } );
                            }
                        } );
    }

    t.doc.Begin( TrF( "Rotate {0}", { fp->reference } ) );
    t.doc.Replace( di, applyPatches( tree.body, patches ) );
    t.doc.Commit();
    return true;
}


bool DeleteItem( EditTarget& t, ItemType type, int idx, std::string& err )
{
    int         parseIndex = -1;
    std::string label = Tr( "Delete" );

    switch( type )
    {
    case ItemType::FOOTPRINT:
        if( idx >= 0 && idx < (int) t.board.footprints.size() )
        {
            parseIndex = t.board.footprints[(size_t) idx].docItem;
            label = TrF( "Delete {0}", { t.board.footprints[(size_t) idx].reference } );
        }

        break;

    case ItemType::TRACK:
        if( idx >= 0 && idx < (int) t.board.tracks.size() )
            parseIndex = t.board.tracks[(size_t) idx].docItem;

        label = Tr( "Delete track" );
        break;

    case ItemType::ARC:
        if( idx >= 0 && idx < (int) t.board.arcs.size() )
            parseIndex = t.board.arcs[(size_t) idx].docItem;

        label = Tr( "Delete arc track" );
        break;

    case ItemType::VIA:
        if( idx >= 0 && idx < (int) t.board.vias.size() )
            parseIndex = t.board.vias[(size_t) idx].docItem;

        label = Tr( "Delete via" );
        break;

    case ItemType::ZONE:
        if( idx >= 0 && idx < (int) t.board.zones.size() )
        {
            if( t.board.zones[(size_t) idx].footprint >= 0 )
            {
                err = Tr( "A footprint's zone cannot be deleted on its own" );
                return false;
            }

            parseIndex = t.board.zones[(size_t) idx].docItem;
        }

        label = Tr( "Delete zone" );
        break;

    case ItemType::SHAPE:
        if( idx >= 0 && idx < (int) t.board.shapes.size() )
        {
            if( t.board.shapes[(size_t) idx].footprint >= 0 )
            {
                err = Tr( "A footprint's graphic cannot be deleted on its own" );
                return false;
            }

            parseIndex = t.board.shapes[(size_t) idx].docItem;
        }

        label = Tr( "Delete graphic" );
        break;

    case ItemType::TEXT:
        if( idx >= 0 && idx < (int) t.board.texts.size() )
        {
            if( t.board.texts[(size_t) idx].footprint >= 0 )
            {
                err = Tr( "Footprint text cannot be deleted on its own; select the footprint to edit its fields" );
                return false;
            }

            parseIndex = t.board.texts[(size_t) idx].docItem;
        }

        label = Tr( "Delete text" );
        break;

    case ItemType::PAD:
        err = Tr( "A pad cannot be deleted on its own; delete the footprint instead" );
        return false;

    default:
        err = Tr( "This item cannot be deleted" );
        return false;
    }

    int di = docIndex( t, parseIndex );

    if( di < 0 )
    {
        err = Tr( "Item not found in the file" );
        return false;
    }

    ItemTree tree( t.doc.Item( (size_t) di ).body );

    if( isLocked( tree.root ) )
    {
        err = Tr( "The item is locked. You can unlock it in KiCad." );
        return false;
    }

    t.doc.Begin( label );
    t.doc.Remove( di );
    t.doc.Commit();
    return true;
}


bool SetFootprintFields( EditTarget& t, int aFp, const std::vector<std::pair<std::string, std::string>>& aFields,
                         std::string& err )
{
    const Footprint* fp = footprintOf( t, aFp, err );

    if( !fp )
        return false;

    int di = docIndex( t, fp->docItem );

    if( di < 0 )
    {
        err = Tr( "Footprint not found in the file" );
        return false;
    }

    auto lower = []( std::string s )
    {
        for( char& c : s )
            c = (char) tolower( (unsigned char) c );

        return s;
    };

    ItemTree           tree( t.doc.Item( (size_t) di ).body );
    std::vector<Patch> patches;
    std::string        label;

    for( const auto& [field, value] : aFields )
    {
        std::string want = lower( field );
        size_t      before = patches.size();

        for( N c = tree.root.arg( 0 ); c; c = c.next() )
        {
            if( !c.isList() )
                continue;

            std::string_view h = c.head();

            if( ( h == "property" || h == "fp_text" ) && lower( std::string( c.str( 0 ) ) ) == want )
            {
                N valueNode = c.arg( 1 );

                if( valueNode && valueNode.isAtom() )
                    patches.push_back( { valueNode.begin(), valueNode.end(), QuoteString( value ) } );
            }
        }

        if( patches.size() == before )
        {
            err = TrF( "The footprint has no \"{0}\" field", { field } );
            return false;
        }

        label += ( label.empty() ? "" : ", " ) + std::string( Tr( field.c_str() ) ) + " = " + value;
    }

    if( patches.empty() )
    {
        err = Tr( "No change" );
        return false;
    }

    t.doc.Begin( label );
    t.doc.Replace( di, applyPatches( tree.body, patches ) );
    t.doc.Commit();
    return true;
}


bool SetFootprintField( EditTarget& t, int aFp, const std::string& field, const std::string& value,
                        std::string& err )
{
    return SetFootprintFields( t, aFp, { { field, value } }, err );
}


bool SetTrackWidth( EditTarget& t, ItemType type, int idx, double width, std::string& err )
{
    if( width <= 0 || width > 100 )
    {
        err = Tr( "Invalid width" );
        return false;
    }

    int parseIndex = -1;

    if( type == ItemType::TRACK && idx >= 0 && idx < (int) t.board.tracks.size() )
        parseIndex = t.board.tracks[(size_t) idx].docItem;
    else if( type == ItemType::ARC && idx >= 0 && idx < (int) t.board.arcs.size() )
        parseIndex = t.board.arcs[(size_t) idx].docItem;

    int di = docIndex( t, parseIndex );

    if( di < 0 )
    {
        err = Tr( "Track not found in the file" );
        return false;
    }

    ItemTree tree( t.doc.Item( (size_t) di ).body );

    if( isLocked( tree.root ) )
    {
        err = Tr( "The track is locked" );
        return false;
    }

    N w = tree.root.find( "width" );

    if( !w )
    {
        err = Tr( "Track width not found" );
        return false;
    }

    t.doc.Begin( TrF( "Track width {0} mm", { FormatNumber( width ) } ) );
    t.doc.Replace( di, applyPatches( tree.body, { { w.begin(), w.end(), "(width " + FormatNumber( width ) + ")" } } ) );
    t.doc.Commit();
    return true;
}


bool SetViaSize( EditTarget& t, int aVia, double size, double drill, std::string& err )
{
    if( aVia < 0 || aVia >= (int) t.board.vias.size() )
    {
        err = Tr( "Invalid via" );
        return false;
    }

    if( size <= 0 || drill <= 0 || drill >= size )
    {
        err = Tr( "The hole must be smaller than the via diameter" );
        return false;
    }

    int di = docIndex( t, t.board.vias[(size_t) aVia].docItem );

    if( di < 0 )
    {
        err = Tr( "Via not found in the file" );
        return false;
    }

    ItemTree tree( t.doc.Item( (size_t) di ).body );

    if( isLocked( tree.root ) )
    {
        err = Tr( "The via is locked" );
        return false;
    }

    std::vector<Patch> patches;

    if( N s = tree.root.find( "size" ) )
        patches.push_back( { s.begin(), s.end(), "(size " + FormatNumber( size ) + ")" } );

    if( N d = tree.root.find( "drill" ) )
    {
        patches.push_back( { d.begin(), d.end(), "(drill " + FormatNumber( drill ) + ")" } );
    }
    else if( N s = tree.root.find( "size" ) )
    {
        patches.push_back( { s.end(), s.end(), " (drill " + FormatNumber( drill ) + ")" } );
    }

    if( patches.empty() )
    {
        err = Tr( "Via size not found" );
        return false;
    }

    t.doc.Begin( TrF( "Via {0}/{1} mm", { FormatNumber( size ), FormatNumber( drill ) } ) );
    t.doc.Replace( di, applyPatches( tree.body, patches ) );
    t.doc.Commit();
    return true;
}


namespace
{

/// How the file's KiCad version writes board items.
struct ItemStyle
{
    bool multiline = true;   ///< KiCad 8+: one token per line, tab indented
    bool uuid = true;        ///< "(uuid "...")" (KiCad 8+), else "(tstamp ...)" (KiCad 6/7)
    bool tstamp = false;
    bool quoteLayers = true; ///< KiCad 6+ always quotes layer names
    bool netNames = false;   ///< items refer to nets by name (KiCad 10+ files have no net table)
};

ItemStyle styleOf( const Board& b )
{
    ItemStyle s;
    int       v = b.version;
    s.multiline = v >= 20231100;
    s.uuid = v >= 20231100;
    s.tstamp = v >= 20200000 && v < 20231100;
    s.quoteLayers = v >= 20200000;
    s.netNames = !b.netTable && v >= 20251000;
    return s;
}

std::string newUuid()
{
    static std::mt19937_64 rng( std::random_device {}() ^ 0x5eed5eedULL );
    uint64_t hi = rng(), lo = rng();
    hi = ( hi & 0xFFFFFFFFFFFF0FFFULL ) | 0x0000000000004000ULL; // version 4
    lo = ( lo & 0x3FFFFFFFFFFFFFFFULL ) | 0x8000000000000000ULL; // variant 1
    char buf[40];
    snprintf( buf, sizeof( buf ), "%08x-%04x-%04x-%04x-%012llx", (unsigned) ( hi >> 32 ),
              (unsigned) ( ( hi >> 16 ) & 0xFFFF ), (unsigned) ( hi & 0xFFFF ), (unsigned) ( lo >> 48 ),
              (unsigned long long) ( lo & 0xFFFFFFFFFFFFULL ) );
    return buf;
}

bool needsQuotes( const std::string& t )
{
    if( t.empty() )
        return true;

    for( char c : t )
    {
        if( c == ' ' || c == '(' || c == ')' || c == '"' || c == '\\' || c == '\t' || c == '\n' || c == '\r' )
            return true;
    }

    return false;
}

std::string layerToken( const Board& b, const ItemStyle& st, int aLayer )
{
    const Layer& L = b.layers[(size_t) aLayer];
    std::string  name = L.fileName.empty() ? L.canonical : L.fileName;
    return st.quoteLayers || needsQuotes( name ) ? QuoteString( name ) : name;
}

std::string netToken( const Board& b, const ItemStyle& st, int aNet )
{
    if( st.netNames )
        return "(net " + QuoteString( aNet > 0 && aNet < (int) b.nets.size() ? b.nets[(size_t) aNet] : "" ) + ")";

    int code = aNet >= 0 && aNet < (int) b.netCode.size() ? b.netCode[(size_t) aNet] : -1;
    return "(net " + std::to_string( code < 0 ? 0 : code ) + ")";
}

std::string assemble( const ItemStyle& st, const char* aHead, const std::vector<std::string>& aTokens )
{
    std::string out = std::string( "(" ) + aHead;

    for( const std::string& tok : aTokens )
        out += ( st.multiline ? "\n\t\t" : " " ) + tok;

    out += st.multiline ? "\n\t)" : ")";
    return out;
}

std::string idToken( const ItemStyle& st )
{
    if( st.uuid )
        return "(uuid " + QuoteString( newUuid() ) + ")";

    if( st.tstamp )
        return "(tstamp " + newUuid() + ")";

    return std::string();
}

std::string point( const char* aKey, const Pt& p )
{
    return std::string( "(" ) + aKey + " " + FormatNumber( p.x ) + " " + FormatNumber( p.y ) + ")";
}

} // anonymous namespace


std::string TrackText( const Board& b, const NewTrack& tr )
{
    ItemStyle                st = styleOf( b );
    std::vector<std::string> tok { point( "start", tr.start ), point( "end", tr.end ),
                                   "(width " + FormatNumber( tr.width ) + ")",
                                   "(layer " + layerToken( b, st, tr.layer ) + ")", netToken( b, st, tr.net ) };
    std::string id = idToken( st );

    if( !id.empty() )
        tok.push_back( id );

    return assemble( st, "segment", tok );
}


std::string ViaText( const Board& b, const NewVia& v )
{
    ItemStyle st = styleOf( b );
    int       la = v.layerA, lb = v.layerB;

    if( la < 0 || lb < 0 )
    {
        la = b.copperStack.empty() ? 0 : b.copperStack.front();
        lb = b.copperStack.empty() ? 0 : b.copperStack.back();
    }

    std::vector<std::string> tok { point( "at", v.pos ), "(size " + FormatNumber( v.size ) + ")",
                                   "(drill " + FormatNumber( v.drill ) + ")",
                                   "(layers " + layerToken( b, st, la ) + " " + layerToken( b, st, lb ) + ")",
                                   netToken( b, st, v.net ) };
    std::string id = idToken( st );

    if( !id.empty() )
        tok.push_back( id );

    bool through = b.copperStack.size() < 2
                   || ( ( la == b.copperStack.front() && lb == b.copperStack.back() )
                        || ( lb == b.copperStack.front() && la == b.copperStack.back() ) );
    std::string head = through ? "via" : "via blind";
    return assemble( st, head.c_str(), tok );
}


bool AddItems( EditTarget& t, const std::vector<NewTrack>& aTracks, const std::vector<NewVia>& aVias,
               const std::string& aLabel, std::string& err, const std::vector<int>& aRemoveTracks )
{
    std::vector<int> removeItems;

    for( int i : aRemoveTracks )
    {
        int di = i >= 0 && i < (int) t.board.tracks.size() ? docIndex( t, t.board.tracks[(size_t) i].docItem ) : -1;

        if( di < 0 )
        {
            err = Tr( "Item not found in the file" );
            return false;
        }

        if( isLocked( ItemTree( t.doc.Item( (size_t) di ).body ).root ) )
        {
            err = Tr( "The item is locked. You can unlock it in KiCad." );
            return false;
        }

        removeItems.push_back( di );
    }

    if( aTracks.empty() && aVias.empty() )
    {
        err = Tr( "Nothing to add" );
        return false;
    }

    auto copperLayer = [&]( int l )
    {
        return l >= 0 && l < (int) t.board.layers.size() && t.board.layers[(size_t) l].kind == LayerKind::COPPER;
    };

    for( const NewTrack& tr : aTracks )
    {
        if( !copperLayer( tr.layer ) )
        {
            err = Tr( "Tracks can only be drawn on copper layers" );
            return false;
        }

        if( tr.width <= 0 || tr.width > 100 )
        {
            err = Tr( "Invalid width" );
            return false;
        }
    }

    for( const NewVia& v : aVias )
    {
        if( v.size <= 0 || v.drill <= 0 || v.drill >= v.size )
        {
            err = Tr( "The hole must be smaller than the via diameter" );
            return false;
        }

        if( t.board.copperStack.size() < 2 )
        {
            err = Tr( "A via needs at least two copper layers" );
            return false;
        }
    }

    std::string ws = t.doc.LastItemWhitespace();
    size_t      nl = ws.rfind( '\n' );
    ws = nl == std::string::npos ? std::string( "\n" ) + ws : ws.substr( nl );

    t.doc.Begin( aLabel );
    int added = 0;

    for( int di : removeItems )
        t.doc.Remove( di );

    for( const NewTrack& tr : aTracks )
    {
        if( std::hypot( tr.end.x - tr.start.x, tr.end.y - tr.start.y ) < 1e-6 )
            continue;

        t.doc.Append( TrackText( t.board, tr ), ws );
        ++added;
    }

    for( const NewVia& v : aVias )
    {
        t.doc.Append( ViaText( t.board, v ), ws );
        ++added;
    }

    if( added == 0 )
    {
        t.doc.Cancel();
        err = Tr( "Nothing to add" );
        return false;
    }

    t.doc.Commit();
    return true;
}

std::string NewUuid()
{
    return newUuid();
}


// ---- YH0: stackup editor -------------------------------------------------------------------

namespace
{

bool isMask( const StackupLayer& aLayer )
{
    return aLayer.type.find( "Solder Mask" ) != std::string::npos;
}


/// Layers whose thickness KiCad keeps (silk screen and paste have none).
bool hasThickness( const StackupLayer& aLayer )
{
    return aLayer.isCopper() || aLayer.isDielectric() || isMask( aLayer );
}


/// Checks the changes and applies them to aStackup.
bool applyStackupChanges( Stackup& aStackup, const std::vector<StackupChange>& aChanges, std::string& aError )
{
    for( const StackupChange& c : aChanges )
    {
        if( c.layer < 0 || c.layer >= (int) aStackup.layers.size() )
        {
            aError = Tr( "Stackup layer not found" );
            return false;
        }

        StackupLayer& l = aStackup.layers[(size_t) c.layer];

        if( c.sub < 0 || c.sub >= (int) l.subs.size() )
        {
            aError = Tr( "Stackup layer not found" );
            return false;
        }

        StackupLayer::Sub& s = l.subs[(size_t) c.sub];
        const bool         dielectric = l.isDielectric() || isMask( l );

        if( c.thickness >= 0.0 )
        {
            if( !hasThickness( l ) )
            {
                aError = TrF( "{0} has no thickness", { l.name } );
                return false;
            }

            if( c.thickness <= 0.0 || c.thickness > 10.0 )
            {
                aError = Tr( "Invalid thickness" );
                return false;
            }

            s.thickness = c.thickness;
        }

        if( ( c.setMaterial || c.epsilonR >= 0.0 || c.lossTangent >= 0.0 ) && !dielectric )
        {
            aError = TrF( "{0} is not a dielectric", { l.name } );
            return false;
        }

        if( c.epsilonR >= 0.0 && ( c.epsilonR < 1.0 || c.epsilonR > 100.0 ) )
        {
            aError = Tr( "Invalid relative permittivity" );
            return false;
        }

        if( c.lossTangent >= 0.0 && c.lossTangent > 1.0 )
        {
            aError = Tr( "Invalid loss tangent" );
            return false;
        }

        if( c.setMaterial )
            s.material = c.material;

        if( c.epsilonR >= 0.0 )
            s.epsilonR = c.epsilonR;

        if( c.lossTangent >= 0.0 )
            s.lossTangent = c.lossTangent;

        // KiCad writes er and tan d only for a (sub)layer with a material: without one a
        // save in KiCad would drop the values given here
        if( ( c.epsilonR >= 0.0 || c.lossTangent >= 0.0 ) && ( s.material.empty() || s.material == "Not specified" ) )
            s.material = "Custom";
    }

    return true;
}


/// Index of the live document item whose keyword is aKey ("setup", "general"), -1 if none.
int topItem( const Document& aDoc, const std::string& aKey )
{
    const std::string open = "(" + aKey;

    for( int i : aDoc.LiveItems() )
    {
        const std::string& b = aDoc.Item( (size_t) i ).body;

        if( b.compare( 0, open.size(), open ) == 0 && b.size() > open.size()
            && ( std::isspace( (unsigned char) b[open.size()] ) || b[open.size()] == ')' ) )
        {
            return i;
        }
    }

    return -1;
}


/// The whitespace in front of aNode (after aPrev), " " if there is something else.
std::string whitespaceBefore( const std::string& aBody, N aPrev, N aNode )
{
    if( !aPrev || aPrev.end() > aNode.begin() )
        return " ";

    std::string ws = aBody.substr( aPrev.end(), aNode.begin() - aPrev.end() );

    if( ws.empty() || !std::all_of( ws.begin(), ws.end(), []( char ch ) { return std::isspace( (unsigned char) ch ); } ) )
        return " ";

    return ws;
}


std::string subText( const char* aKey, const std::string& aValue )
{
    return std::string( "(" ) + aKey + " " + aValue + ")";
}


/// Patches for one changed sublayer of a "(layer ...)" node of the file.
void patchSublayer( const std::string& aBody, N aLayer, int aSub, const StackupLayer::Sub& aOld,
                    const StackupLayer::Sub& aNew, std::vector<Patch>& aPatches )
{
    struct Child
    {
        N node, prev;
    };

    // children after the layer name, split at "addsublayer"; group k > 0 starts with that atom
    std::vector<std::vector<Child>> groups( 1 );
    std::vector<Child>              starts( 1 );
    N                               prev = aLayer.arg( 0 );
    starts[0] = { prev, aLayer.first() };

    for( N c = aLayer.arg( 1 ); c; prev = c, c = c.next() )
    {
        if( c.isAtom() && c.text() == "addsublayer" )
        {
            groups.emplace_back();
            starts.push_back( { c, prev } );
        }
        else if( c.isList() )
        {
            groups.back().push_back( { c, prev } );
        }
    }

    if( aSub >= (int) groups.size() )
        return;

    const std::vector<Child>& g = groups[(size_t) aSub];

    auto find = [&]( const char* aKey ) -> const Child*
    {
        for( const Child& c : g )
        {
            if( c.node.head() == aKey )
                return &c;
        }

        return nullptr;
    };

    // values in KiCad's order; a missing one goes after the group's last item
    struct Value
    {
        const char* key;
        bool        changed;
        std::string text;
    };

    std::string thickness = FormatNumber( aNew.thickness );

    if( const Child* th = find( "thickness" ) )
    {
        for( N a = th->node.arg( 1 ); a; a = a.next() )
        {
            if( a.isAtom() )
                thickness += " " + std::string( a.text() );    // "locked"
        }
    }

    const Value values[] = {
        { "thickness", aNew.thickness != aOld.thickness, thickness },
        { "material", aNew.material != aOld.material, QuoteString( aNew.material ) },
        { "epsilon_r", aNew.epsilonR != aOld.epsilonR, FormatNumber( aNew.epsilonR ) },
        { "loss_tangent", aNew.lossTangent != aOld.lossTangent, FormatNumber( aNew.lossTangent ) },
    };

    const Child& anchor = g.empty() ? starts[(size_t) aSub] : g.back();
    const std::string ws = whitespaceBefore( aBody, anchor.prev, anchor.node );
    std::string       added;

    for( const Value& v : values )
    {
        if( !v.changed )
            continue;

        if( const Child* c = find( v.key ) )
            aPatches.push_back( { c->node.begin(), c->node.end(), subText( v.key, v.text ) } );
        else
            added += ws + subText( v.key, v.text );
    }

    if( !added.empty() )
        aPatches.push_back( { anchor.node.end(), anchor.node.end(), added } );
}

} // anonymous namespace


std::string FormatStackup( const Stackup& aStackup, const std::string& aIndent, const std::string& aUnit )
{
    const std::string i1 = aIndent + aUnit;
    const std::string i2 = i1 + aUnit;
    std::string       s = "(stackup";

    for( const StackupLayer& l : aStackup.layers )
    {
        s += "\n" + i1 + "(layer " + QuoteString( l.name );
        s += "\n" + i2 + subText( "type", QuoteString( l.type ) );

        if( !l.color.empty() )
            s += "\n" + i2 + subText( "color", QuoteString( l.color ) );

        const bool dielectric = l.isDielectric();
        const bool mask = isMask( l );

        for( size_t k = 0; k < l.subs.size(); ++k )
        {
            const StackupLayer::Sub& sub = l.subs[k];

            if( k > 0 )
                s += "\n" + i2 + "addsublayer";

            if( hasThickness( l ) )
                s += "\n" + i2 + subText( "thickness", FormatNumber( sub.thickness ) );

            if( !sub.material.empty() && ( dielectric || mask ) )
                s += "\n" + i2 + subText( "material", QuoteString( sub.material ) );

            // a mask keeps pcbnew's defaults (er 3.3, tan d 0) unless it has its own values
            if( dielectric || ( mask && ( !sub.material.empty() || sub.epsilonR != 3.3 || sub.lossTangent != 0.0 ) ) )
            {
                s += "\n" + i2 + subText( "epsilon_r", FormatNumber( sub.epsilonR ) );
                s += "\n" + i2 + subText( "loss_tangent", FormatNumber( sub.lossTangent ) );
            }
        }

        s += "\n" + i1 + ")";
    }

    s += "\n" + i1 + subText( "copper_finish", QuoteString( aStackup.copperFinish.empty() ? "None"
                                                                                         : aStackup.copperFinish ) );
    s += "\n" + i1 + subText( "dielectric_constraints", aStackup.dielectricConstraints ? "yes" : "no" );

    if( aStackup.edgeConnector )
        s += "\n" + i1 + subText( "edge_connector", "yes" );

    if( aStackup.castellatedPads )
        s += "\n" + i1 + subText( "castellated_pads", "yes" );

    if( aStackup.edgePlating )
        s += "\n" + i1 + subText( "edge_plating", "yes" );

    return s + "\n" + aIndent + ")";
}


bool SetStackup( EditTarget& t, const std::vector<StackupChange>& aChanges, const std::string* aCopperFinish,
                 std::string& aError )
{
    const Stackup& old = t.board.stackup;
    Stackup        updated = old;

    if( !applyStackupChanges( updated, aChanges, aError ) )
        return false;

    if( aCopperFinish )
        updated.copperFinish = *aCopperFinish;

    const int setupItem = topItem( t.doc, "setup" );

    if( setupItem < 0 )
    {
        aError = Tr( "The file has no setup section" );
        return false;
    }

    ItemTree           setup( t.doc.Item( (size_t) setupItem ).body );
    N                  stackupNode = setup.root.find( "stackup" );
    std::vector<Patch> patches;

    if( stackupNode && old.fromFile )
    {
        size_t k = 0;

        for( N c = stackupNode.arg( 0 ); c; c = c.next() )
        {
            if( !c.isList() || c.head() != "layer" )
                continue;

            if( k < old.layers.size() && k < updated.layers.size() )
            {
                for( size_t s = 0; s < old.layers[k].subs.size(); ++s )
                {
                    patchSublayer( setup.body, c, (int) s, old.layers[k].subs[s], updated.layers[k].subs[s],
                                   patches );
                }
            }

            ++k;
        }

        if( aCopperFinish && updated.copperFinish != old.copperFinish )
        {
            const std::string text = subText( "copper_finish", QuoteString( updated.copperFinish ) );

            if( N cf = stackupNode.find( "copper_finish" ) )
            {
                patches.push_back( { cf.begin(), cf.end(), text } );
            }
            else
            {
                N last, prev, lastPrev;

                for( N c = stackupNode.first(); c; prev = c, c = c.next() )
                    lastPrev = prev, last = c;

                patches.push_back( { last.end(), last.end(), whitespaceBefore( setup.body, lastPrev, last ) + text } );
            }
        }
    }
    else
    {
        // no stackup in the file: KiCad's default with the changes, first in "(setup ...)"
        N           head = setup.root.first();
        N           firstArg = head.next();
        std::string ws = firstArg ? whitespaceBefore( setup.body, head, firstArg ) : std::string( "\n\t\t" );
        std::string indent = ws.substr( ws.rfind( '\n' ) == std::string::npos ? 0 : ws.rfind( '\n' ) + 1 );
        std::string unit = indent.find( '\t' ) != std::string::npos || indent.empty() ? "\t" : "  ";

        if( ws.find( '\n' ) == std::string::npos )
        {
            ws = "\n\t\t";
            indent = "\t\t";
            unit = "\t";
        }

        updated.fromFile = true;
        patches.push_back( { head.end(), head.end(), ws + FormatStackup( updated, indent, unit ) } );
    }

    if( patches.empty() )
    {
        aError = Tr( "Nothing to change" );
        return false;
    }

    t.doc.Begin( Tr( "Stackup" ) );
    t.doc.Replace( setupItem, applyPatches( setup.body, patches ) );

    // the board thickness follows the stackup, as in KiCad's stackup dialog
    const int generalItem = topItem( t.doc, "general" );

    if( generalItem >= 0 )
    {
        ItemTree general( t.doc.Item( (size_t) generalItem ).body );

        if( N th = general.root.find( "thickness" ) )
        {
            const std::string total = FormatNumber( updated.totalThickness() );

            if( th.arg( 0 ).text() != total )
                t.doc.Replace( generalItem, applyPatches( general.body, { { th.begin(), th.end(), subText( "thickness", total ) } } ) );
        }
    }

    t.doc.Commit();
    return true;
}


namespace
{

/// The indentation of a list's children on lines of their own, and one level of it.
struct Indent
{
    std::string child = "\n\t\t";
    std::string unit = "\t";
};

Indent indentOf( const std::string& aBody, N aList )
{
    Indent out;
    N      prev;

    for( N c = aList.first(); c; prev = c, c = c.next() )
    {
        if( !c.isList() || !prev )
            continue;

        const std::string ws = whitespaceBefore( aBody, prev, c );
        const size_t      line = ws.rfind( '\n' );

        if( line == std::string::npos )
            continue;

        out.child = ws.substr( line );
        out.unit = out.child.find( '\t' ) != std::string::npos ? "\t" : "  ";
        break;
    }

    return out;
}

std::string filledPolygonText( const Board& aBoard, const ZoneLayerFill& aFill, size_t aIndex, const Indent& aIndent )
{
    const std::string in = aIndent.child + aIndent.unit, points = in + aIndent.unit;
    std::string       s = aIndent.child + "(filled_polygon";

    if( aBoard.version > 20200000 ) // KiCad 5 has one layer per zone and no name here
        s += in + "(layer " + QuoteString( aBoard.layers[(size_t) aFill.layer].fileName ) + ")";

    if( aFill.islands[aIndex] && aBoard.version > 20200000 )
        s += in + ( aBoard.version >= 20240108 ? "(island yes)" : "(island)" );

    s += in + "(pts";
    size_t column = 1000;

    for( const Pt& p : aFill.polys[aIndex] )
    {
        const std::string xy = "(xy " + FormatNumber( p.x ) + " " + FormatNumber( p.y ) + ")";

        if( column + xy.size() > 95 )
        {
            s += points;
            column = 0;
        }
        else
        {
            s += ' ';
        }

        s += xy;
        column += xy.size() + 1;
    }

    return s + in + ")" + aIndent.child + ")";
}

/// Replaces the fills in a "(zone ...)" list.
void patchZone( const ItemTree& aTree, N aZone, const Board& aBoard, const std::vector<const ZoneLayerFill*>& aFills,
                std::vector<Patch>& aPatches )
{
    const Indent indent = indentOf( aTree.body, aZone );
    N            prev, last, fill;

    for( N c = aZone.first(); c; prev = c, c = c.next() )
    {
        if( c.isList() && ( c.head() == "filled_polygon" || c.head() == "fill_segments" ) )
        {
            aPatches.push_back( { prev.end(), c.end(), "" } );
            continue;
        }

        if( c.isList() && c.head() == "fill" )
            fill = c;

        last = c;
    }

    if( fill && !fill.hasAtom( "yes" ) )
        aPatches.push_back( { fill.first().end(), fill.first().end(), " yes" } );

    std::string text = fill ? "" : indent.child + "(fill yes)";

    for( const ZoneLayerFill* f : aFills )
    {
        for( size_t i = 0; i < f->polys.size(); ++i )
            text += filledPolygonText( aBoard, *f, i, indent );
    }

    // after the last thing that stays, in place of the old polygons if they followed it
    auto old = std::find_if( aPatches.begin(), aPatches.end(), [&]( const Patch& p ) { return p.begin == last.end(); } );

    if( old != aPatches.end() )
        old->text = text;
    else
        aPatches.push_back( { last.end(), last.end(), text } );
}

/// Writes "(zone_layer_connections ...)" of a pad or via; aBody's other text stays.
void patchFlashing( const ItemTree& aTree, N aItem, const Board& aBoard, const ZoneFlashing& aFlashing,
                    std::vector<Patch>& aPatches )
{
    std::string text = "(zone_layer_connections";

    for( int layer : aFlashing.layers )
        text += " " + QuoteString( aBoard.layers[(size_t) layer].fileName );

    text += ")";

    if( N old = aItem.find( "zone_layer_connections" ) )
    {
        if( std::string( aTree.body, old.begin(), old.end() - old.begin() ) != text )
            aPatches.push_back( { old.begin(), old.end(), text } );

        return;
    }

    N after = aItem.find( "keep_end_layers" );

    if( !after )
        after = aItem.find( "remove_unused_layers" );

    if( after && !aFlashing.layers.empty() )
        aPatches.push_back( { after.end(), after.end(), indentOf( aTree.body, aItem ).child + text } );
}

/// The aNth list called aHead of a list.
N nthChild( N aList, std::string_view aHead, int aNth )
{
    for( N c = aList.arg( 0 ); c; c = c.next() )
    {
        if( c.isList() && c.head() == aHead && aNth-- == 0 )
            return c;
    }

    return N();
}

} // anonymous namespace


bool SetZoneFills( EditTarget& t, const ZoneFillResult& aFills, std::string& aError )
{
    const Board& b = t.board;

    // what changes in each item of the file
    struct Work
    {
        std::map<int, std::vector<const ZoneLayerFill*>> zones;
        std::vector<const ZoneFlashing*>                 flashing;
    };

    std::map<int, Work> work; // by document item
    auto itemOf = [&]( int aParseIndex )
    { return aParseIndex >= 0 && aParseIndex < (int) t.docMap.size() ? t.docMap[(size_t) aParseIndex] : -1; };

    for( const ZoneLayerFill& f : aFills.layers )
    {
        const Zone& z = b.zones[(size_t) f.zone];

        // the polygons of such zones are stored in the footprint's own frame
        if( z.footprint >= 0 && b.version >= FIRST_FP_AFFINE_TRANSFORM )
            continue;

        work[itemOf( z.docItem )].zones[f.zone].push_back( &f );
    }

    for( const ZoneFlashing& f : aFills.flashing )
    {
        const int item = f.type == ItemType::VIA ? b.vias[(size_t) f.index].docItem : b.pads[(size_t) f.index].docItem;
        work[itemOf( item )].flashing.push_back( &f );
    }

    work.erase( -1 );

    if( work.empty() )
    {
        aError = Tr( "The board has no copper zones" );
        return false;
    }

    t.doc.Begin( Tr( "Fill zones" ) );

    for( const auto& [item, w] : work )
    {
        ItemTree           tree( t.doc.Item( (size_t) item ).body );
        std::vector<Patch> patches;

        for( const auto& [index, fills] : w.zones )
        {
            const Zone& z = b.zones[(size_t) index];
            N           node = tree.root;

            if( z.footprint >= 0 )
            {
                int nth = 0; // zones of a footprint are in the order of the file

                for( int k = index - 1; k >= 0 && b.zones[(size_t) k].footprint == z.footprint; --k )
                    ++nth;

                node = nthChild( tree.root, "zone", nth );
            }

            if( node )
                patchZone( tree, node, b, fills, patches );
        }

        for( const ZoneFlashing* f : w.flashing )
        {
            N node = tree.root;

            if( f->type == ItemType::PAD )
            {
                int nth = 0;

                for( int k = f->index - 1; k >= 0 && b.pads[(size_t) k].footprint == b.pads[(size_t) f->index].footprint; --k )
                    ++nth;

                node = nthChild( tree.root, "pad", nth );
            }

            if( node )
                patchFlashing( tree, node, b, *f, patches );
        }

        if( !patches.empty() )
            t.doc.Replace( item, applyPatches( tree.body, patches ) );
    }

    t.doc.Commit();
    return true;
}

} // namespace kp
