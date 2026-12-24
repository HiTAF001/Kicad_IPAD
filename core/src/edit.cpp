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
#include "tune.h"
#include "zone_fill.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <random>
#include <set>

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
    std::stable_sort( patches.begin(), patches.end(),
                      []( const Patch& a, const Patch& b )
                      { return a.begin != b.begin ? a.begin < b.begin : a.end < b.end; } );

    std::string out;
    out.reserve( src.size() + 64 );
    size_t pos = 0;

    for( const Patch& p : patches )
    {
        if( p.begin < pos || p.end < p.begin ) // overlapping patch: ignore (should not happen)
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
    double      angle = hasAngle ? a.number() : 0.0;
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

/// Patch an "(at x y [angle] [extra...])" node to a specific position and angle.
Patch rewriteAtSetAngle( const ItemTree& t, N at, const Pt* aNewPos, double aNewAngle, bool aKeepZero )
{
    double      x = aNewPos ? aNewPos->x : at.num( 0 );
    double      y = aNewPos ? aNewPos->y : at.num( 1 );
    N           a = at.arg( 2 );
    bool        hasAngle = a && a.isNumber();
    std::string extra;

    for( N c = hasAngle ? a.next() : at.arg( 2 ); c; c = c.next() )
        extra += " " + std::string( t.body, c.begin(), c.end() - c.begin() );

    double      na = normalizeAngle( aNewAngle );
    std::string angleText = ( na != 0.0 || aKeepZero ) ? FormatNumber( na ) : std::string();
    std::string text = atText( "at", x, y, angleText );
    text.insert( text.size() - 1, extra );
    return { at.begin(), at.end(), text };
}

Pt mirrorPt( const Pt& p, const Pt& aCentre, bool aLeftRight )
{
    return aLeftRight ? Pt( 2.0 * aCentre.x - p.x, p.y ) : Pt( p.x, 2.0 * aCentre.y - p.y );
}

/// Opposite side layer name (F.Cu <-> B.Cu, In1.Cu <-> In(n-2).Cu, F.SilkS <-> B.SilkS ...).
std::string flipLayerName( const Board& aBoard, std::string_view aName )
{
    if( aName.find( '*' ) != std::string_view::npos || aName.find( '&' ) != std::string_view::npos )
        return std::string( aName );

    int idx = aBoard.LayerIndex( std::string( aName ) );

    if( idx >= 0 && idx < (int) aBoard.layers.size() )
    {
        const Layer& L = aBoard.layers[(size_t) idx];

        if( L.kind == LayerKind::COPPER && L.copperOrder >= 0 )
        {
            const int n = (int) aBoard.copperStack.size();

            if( n > 0 && L.copperOrder < n )
            {
                const Layer& opp = aBoard.layers[(size_t) aBoard.copperStack[(size_t) ( n - 1 - L.copperOrder )]];
                return opp.fileName.empty() ? opp.canonical : opp.fileName;
            }

            return std::string( aName );
        }

        if( L.side != 0 )
        {
            for( const Layer& opp : aBoard.layers )
            {
                if( opp.kind == L.kind && opp.side == -L.side )
                    return opp.fileName.empty() ? opp.canonical : opp.fileName;
            }
        }

        return std::string( aName );
    }

    if( aName.size() >= 2 && aName[1] == '.' )
    {
        if( aName[0] == 'F' )
            return "B" + std::string( aName.substr( 1 ) );

        if( aName[0] == 'B' )
            return "F" + std::string( aName.substr( 1 ) );
    }

    return std::string( aName );
}

std::string formatLayerToken( N aTok, const std::string& aName )
{
    if( aTok.isString() || aName.find( ' ' ) != std::string::npos )
        return QuoteString( aName );

    return aName;
}

/// Flip layer name(s) inside "(layer ...)", "(layers ...)" or "(zone_layer_connections ...)".
/// Returns true if any layer name changed.
bool patchLayerNode( const Board& aBoard, N aNode, std::vector<Patch>& aPatches )
{
    bool changed = false;

    for( N c = aNode.arg( 0 ); c; c = c.next() )
    {
        if( !c.isAtom() )
            continue;

        std::string_view oldName = c.text();
        std::string      newName = flipLayerName( aBoard, oldName );

        if( newName != oldName )
        {
            aPatches.push_back( { c.begin(), c.end(), formatLayerToken( c, newName ) } );
            changed = true;
        }
    }

    return changed;
}

/// Flip a via's "(layers A B)" keeping the upper copper layer first (through vias stay unchanged).
void patchViaLayers( const Board& aBoard, N aLayers, std::vector<Patch>& aPatches )
{
    std::vector<N>           toks;
    std::vector<std::string> names;

    for( N c = aLayers.arg( 0 ); c; c = c.next() )
    {
        if( !c.isAtom() )
            continue;

        toks.push_back( c );
        names.push_back( flipLayerName( aBoard, c.text() ) );
    }

    if( toks.size() == 2 )
    {
        int ia = aBoard.LayerIndex( names[0] );
        int ib = aBoard.LayerIndex( names[1] );

        if( ia >= 0 && ib >= 0 && aBoard.layers[(size_t) ia].copperOrder >= 0
            && aBoard.layers[(size_t) ib].copperOrder >= 0
            && aBoard.layers[(size_t) ia].copperOrder > aBoard.layers[(size_t) ib].copperOrder )
        {
            std::swap( names[0], names[1] );
        }
    }

    for( size_t i = 0; i < toks.size(); ++i )
    {
        if( names[i] != toks[i].text() )
            aPatches.push_back( { toks[i].begin(), toks[i].end(), formatLayerToken( toks[i], names[i] ) } );
    }
}

/// Whitespace preceding the last list child of aParent, or " " if none.
std::string childIndentOf( const ItemTree& aTree, N aParent )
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

/// Remove aNode along with its preceding whitespace.
void removeNodeWithSpace( const ItemTree& aTree, N aNode, std::vector<Patch>& aPatches )
{
    size_t a = aNode.begin();

    while( a > 0 && ( aTree.body[a - 1] == ' ' || aTree.body[a - 1] == '\t' || aTree.body[a - 1] == '\n'
                      || aTree.body[a - 1] == '\r' ) )
        --a;

    aPatches.push_back( { a, aNode.end(), std::string() } );
}

/// Flip text justification (left<->right, top<->bottom) and/or toggle "mirror" inside "(effects ...)".
void patchTextEffects( const ItemTree& aTree, N aText, bool aFlipJustify, bool aToggleMirror,
                       std::vector<Patch>& aPatches )
{
    if( !aFlipJustify && !aToggleMirror )
        return;

    N eff = aText.find( "effects" );
    N just = eff ? eff.find( "justify" ) : N();

    if( just )
    {
        bool                     hasMirror = false;
        std::vector<std::string> words;

        for( N c = just.arg( 0 ); c; c = c.next() )
        {
            std::string w( c.text() );

            if( w == "mirror" )
            {
                hasMirror = true;
                continue;
            }

            if( aFlipJustify )
            {
                if( w == "left" )        w = "right";
                else if( w == "right" )  w = "left";
                else if( w == "top" )    w = "bottom";
                else if( w == "bottom" ) w = "top";
            }

            words.push_back( std::move( w ) );
        }

        bool wantMirror = aToggleMirror ? !hasMirror : hasMirror;

        if( wantMirror )
            words.push_back( "mirror" );

        if( words.empty() )
        {
            removeNodeWithSpace( aTree, just, aPatches );
        }
        else
        {
            std::string text = "(justify";

            for( const std::string& w : words )
                text += " " + w;

            text += ")";

            if( text != std::string_view( aTree.body.data() + just.begin(), just.end() - just.begin() ) )
                aPatches.push_back( { just.begin(), just.end(), std::move( text ) } );
        }
    }
    else if( aToggleMirror )
    {
        if( eff )
        {
            N last;

            for( N c = eff.first(); c; c = c.next() )
                last = c;

            std::string ind = childIndentOf( aTree, eff );
            aPatches.push_back( { last.end(), last.end(), ind + "(justify mirror)" } );
        }
        else if( aText.end() > aText.begin() )
        {
            size_t pos = aText.end() - 1;
            aPatches.push_back( { pos, pos, " (effects (justify mirror))" } );
        }
    }
}

/// Patch a "(gr_arc ...)" or "(fp_arc ...)" node under a point reflection (swaps start and end).
void flipArcNode( N aArc, const std::function<Pt( const Pt& )>& aMap, std::vector<Patch>& aPatches )
{
    N st = aArc.find( "start" );
    N mid = aArc.find( "mid" );
    N en = aArc.find( "end" );

    if( st && mid && en && st.arg( 1 ) && mid.arg( 1 ) && en.arg( 1 ) )
    {
        Pt pStart = aMap( Pt( en.num( 0 ), en.num( 1 ) ) );
        Pt pMid = aMap( Pt( mid.num( 0 ), mid.num( 1 ) ) );
        Pt pEnd = aMap( Pt( st.num( 0 ), st.num( 1 ) ) );
        aPatches.push_back( { st.arg( 0 ).begin(), st.arg( 1 ).end(),
                              FormatNumber( pStart.x ) + " " + FormatNumber( pStart.y ) } );
        aPatches.push_back( { mid.arg( 0 ).begin(), mid.arg( 1 ).end(),
                              FormatNumber( pMid.x ) + " " + FormatNumber( pMid.y ) } );
        aPatches.push_back( { en.arg( 0 ).begin(), en.arg( 1 ).end(),
                              FormatNumber( pEnd.x ) + " " + FormatNumber( pEnd.y ) } );
        return;
    }

    // legacy KiCad 4/5 arc: (start cx cy) (end ex ey) (angle sweep)
    for( N p : { st, en } )
    {
        if( p && p.arg( 0 ).isNumber() && p.arg( 1 ).isNumber() )
        {
            Pt mp = aMap( Pt( p.num( 0 ), p.num( 1 ) ) );
            aPatches.push_back( { p.arg( 0 ).begin(), p.arg( 1 ).end(),
                                  FormatNumber( mp.x ) + " " + FormatNumber( mp.y ) } );
        }
    }

    if( N ang = aArc.find( "angle" ) )
    {
        if( ang.arg( 0 ).isNumber() )
            aPatches.push_back( { ang.arg( 0 ).begin(), ang.arg( 0 ).end(), FormatNumber( -ang.num( 0 ) ) } );
    }
}

/// Recursively map geometry point nodes (start, end, mid, center, xy) under a reflection.
void flipPointsRec( N aNode, const std::function<Pt( const Pt& )>& aMap, std::vector<Patch>& aPatches )
{
    for( N c = aNode.first(); c; c = c.next() )
    {
        if( !c.isList() )
            continue;

        std::string_view h = c.head();

        if( h == "gr_arc" || h == "fp_arc" )
        {
            flipArcNode( c, aMap, aPatches );
        }
        else if( h == "start" || h == "end" || h == "mid" || h == "center" || h == "xy" )
        {
            N ax = c.arg( 0 ), ay = c.arg( 1 );

            if( ax.isNumber() && ay.isNumber() )
            {
                Pt p = aMap( Pt( c.num( 0 ), c.num( 1 ) ) );
                aPatches.push_back( { ax.begin(), ay.end(), FormatNumber( p.x ) + " " + FormatNumber( p.y ) } );
            }
        }
        else if( h != "render_cache" )
        {
            flipPointsRec( c, aMap, aPatches );
        }
    }
}

/// Patch or insert/remove "(angle ...)" inside a text box node.
void patchTextBoxAngle( const ItemTree& aTree, N aBox, double aNewAngle, std::vector<Patch>& aPatches )
{
    double na = normalizeAngle( aNewAngle );
    N      ang = aBox.find( "angle" );

    if( ang )
    {
        if( na == 0.0 )
            removeNodeWithSpace( aTree, ang, aPatches );
        else
            aPatches.push_back( { ang.begin(), ang.end(), "(angle " + FormatNumber( na ) + ")" } );
    }
    else if( na != 0.0 )
    {
        N anchor = aBox.find( "margins" );

        if( !anchor )
            anchor = aBox.find( "end" );

        if( !anchor )
            anchor = aBox.find( "pts" );

        if( !anchor )
            anchor = aBox.arg( 0 );

        if( anchor )
        {
            std::string ind = childIndentOf( aTree, aBox );
            aPatches.push_back( { anchor.end(), anchor.end(), ind + "(angle " + FormatNumber( na ) + ")" } );
        }
    }
}

/// Swap top/bottom chamfered corners on a pad (Y mirror in pad-local frame).
void patchPadChamfer( N aChamfer, std::vector<Patch>& aPatches )
{
    for( N c = aChamfer.arg( 0 ); c; c = c.next() )
    {
        if( !c.isAtom() )
            continue;

        std::string_view w = c.text();
        const char*      rep = nullptr;

        if( w == "top_left" )          rep = "bottom_left";
        else if( w == "bottom_left" )  rep = "top_left";
        else if( w == "top_right" )    rep = "bottom_right";
        else if( w == "bottom_right" ) rep = "top_right";

        if( rep )
            aPatches.push_back( { c.begin(), c.end(), rep } );
    }
}

/// Mirror pad-local geometry (drill offset, rect_delta, chamfer, custom primitives) across Y.
void flipPadGeomNodes( N aContainer, std::vector<Patch>& aPatches )
{
    auto negY = []( const Pt& p ) { return Pt( p.x, -p.y ); };

    for( N c = aContainer.first(); c; c = c.next() )
    {
        if( !c.isList() )
            continue;

        std::string_view h = c.head();

        if( h == "drill" )
        {
            if( N off = c.find( "offset" ) )
            {
                N ax = off.arg( 0 ), ay = off.arg( 1 );

                if( ax.isNumber() && ay.isNumber() )
                {
                    aPatches.push_back( { ax.begin(), ay.end(),
                                          FormatNumber( off.num( 0 ) ) + " " + FormatNumber( -off.num( 1 ) ) } );
                }
            }
        }
        else if( h == "offset" || h == "rect_delta" )
        {
            N ax = c.arg( 0 ), ay = c.arg( 1 );

            if( ax.isNumber() && ay.isNumber() )
            {
                aPatches.push_back( { ax.begin(), ay.end(),
                                      FormatNumber( c.num( 0 ) ) + " " + FormatNumber( -c.num( 1 ) ) } );
            }
        }
        else if( h == "chamfer" )
        {
            patchPadChamfer( c, aPatches );
        }
        else if( h == "primitives" )
        {
            flipPointsRec( c, negY, aPatches );
        }
    }
}

/// Flip a zone's layer/layers (including filled_polygon / fill_segments) and mirror its points.
void flipZoneNode( const Board& aBoard, N aZone, const std::function<Pt( const Pt& )>& aMap,
                   std::vector<Patch>& aPatches )
{
    for( N c = aZone.first(); c; c = c.next() )
    {
        if( !c.isList() )
            continue;

        std::string_view h = c.head();

        if( h == "layer" || h == "layers" )
        {
            patchLayerNode( aBoard, c, aPatches );
        }
        else if( h == "polygon" || h == "filled_polygon" || h == "fill_segments" )
        {
            if( N lay = c.find( "layer" ) )
                patchLayerNode( aBoard, lay, aPatches );

            flipPointsRec( c, aMap, aPatches );
        }
    }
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


namespace
{
void mapPoints( const ItemTree& aTree, N aNode, const std::function<Pt( const Pt& )>& aMap, double aTurn,
                std::vector<Patch>& aPatches );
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

    // footprint zones and dimensions are stored in board coordinates in pre-KiCad 11 files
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

        auto shift = [&]( const Pt& p ) { return Pt( p.x + dx, p.y + dy ); };
        tree.root.each( "dimension", [&]( N dim ) { mapPoints( tree, dim, shift, 0.0, patches ); } );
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
                            double stored = a && a.isNumber() ? a.number() : 0.0;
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

        // dimensions too, their text turning with them as a free dimension's does
        auto turn = [&]( const Pt& p ) { return RotatePt( p, fp->pos, deg ); };
        tree.root.each( "dimension", [&]( N dim ) { mapPoints( tree, dim, turn, deg, patches ); } );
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


namespace
{

/// One file item of a group edit.
struct GroupMember
{
    ItemType type = ItemType::NONE;
    int      index = -1;
    int      doc = -1;
};

/// The file items behind a selection (see MoveItems), each once. Locked items are left out, as
/// KiCad's default answer ("Skip Locked Items") when a selection holds some; only locked = error.
bool groupMembers( const EditTarget& t, const ItemList& aItems, std::vector<GroupMember>& aOut, std::string& aError,
                   bool aSkipLocked = true )
{
    const Board&      b = t.board;
    std::vector<char> seen( t.doc.ItemCount(), 0 );
    int               locked = 0;

    for( const auto& [listedType, listedIndex] : aItems )
    {
        ItemType type = listedType;
        int      index = listedIndex;
        int      parse = -1;

        auto in = [&]( size_t aCount ) { return index >= 0 && index < (int) aCount; };

        // children stand for their footprint
        if( type == ItemType::PAD && in( b.pads.size() ) )
        {
            type = ItemType::FOOTPRINT;
            index = b.pads[(size_t) index].footprint;
        }
        else if( type == ItemType::TEXT && in( b.texts.size() ) && b.texts[(size_t) index].footprint >= 0 )
        {
            type = ItemType::FOOTPRINT;
            index = b.texts[(size_t) index].footprint;
        }
        else if( type == ItemType::SHAPE && in( b.shapes.size() ) && b.shapes[(size_t) index].footprint >= 0 )
        {
            type = ItemType::FOOTPRINT;
            index = b.shapes[(size_t) index].footprint;
        }
        else if( type == ItemType::ZONE && in( b.zones.size() ) && b.zones[(size_t) index].footprint >= 0 )
        {
            type = ItemType::FOOTPRINT;
            index = b.zones[(size_t) index].footprint;
        }

        switch( type )
        {
        case ItemType::FOOTPRINT: parse = in( b.footprints.size() ) ? b.footprints[(size_t) index].docItem : -1; break;
        case ItemType::TRACK: parse = in( b.tracks.size() ) ? b.tracks[(size_t) index].docItem : -1; break;
        case ItemType::ARC: parse = in( b.arcs.size() ) ? b.arcs[(size_t) index].docItem : -1; break;
        case ItemType::VIA: parse = in( b.vias.size() ) ? b.vias[(size_t) index].docItem : -1; break;
        case ItemType::ZONE: parse = in( b.zones.size() ) ? b.zones[(size_t) index].docItem : -1; break;
        case ItemType::SHAPE: parse = in( b.shapes.size() ) ? b.shapes[(size_t) index].docItem : -1; break;
        case ItemType::TEXT: parse = in( b.texts.size() ) ? b.texts[(size_t) index].docItem : -1; break;
        default: break;
        }

        int di = docIndex( t, parse );

        if( di < 0 || di >= (int) seen.size() )
        {
            aError = Tr( "Item not found in the file" );
            return false;
        }

        if( seen[(size_t) di] )
            continue;

        seen[(size_t) di] = 1;
        ItemTree tree( t.doc.Item( (size_t) di ).body );

        if( aSkipLocked && isLocked( tree.root ) )
        {
            ++locked;
            continue;
        }

        aOut.push_back( { type, index, di } );
    }

    if( aOut.empty() )
    {
        aError = locked > 0 ? Tr( "The item is locked. You can unlock it in KiCad." )
                            : Tr( "Item not found in the file" );
        return false;
    }

    return true;
}

/// Map every point of a board item: start, end, mid, center, xy and at nodes at any depth.
/// aTurn (degrees) also turns the angle of text positions, as KiCad's PCB_TEXT::Rotate.
void mapPoints( const ItemTree& aTree, N aNode, const std::function<Pt( const Pt& )>& aMap, double aTurn,
                std::vector<Patch>& aPatches )
{
    const bool isText = aNode.head() == "gr_text";

    for( N c = aNode.first(); c; c = c.next() )
    {
        if( !c.isList() )
            continue;

        std::string_view h = c.head();

        if( h == "start" || h == "end" || h == "mid" || h == "center" || h == "xy" )
        {
            N ax = c.arg( 0 ), ay = c.arg( 1 );

            if( ax.isNumber() && ay.isNumber() )
            {
                Pt p = aMap( Pt( c.num( 0 ), c.num( 1 ) ) );
                aPatches.push_back( { ax.begin(), ay.end(), FormatNumber( p.x ) + " " + FormatNumber( p.y ) } );
            }
        }
        else if( h == "at" )
        {
            Pt p = aMap( Pt( c.num( 0 ), c.num( 1 ) ) );
            aPatches.push_back( rewriteAt( aTree, c, &p, isText && aTurn != 0.0 ? &aTurn : nullptr ) );
        }
        else
        {
            mapPoints( aTree, c, aMap, aTurn, aPatches );
        }
    }
}

/// Move or turn one top-level item that is not a footprint (track, via, graphic, text, zone).
bool mapItem( EditTarget& t, int aDoc, const std::string& aLabel, const std::function<Pt( const Pt& )>& aMap,
              double aTurn, std::string& aError )
{
    ItemTree           tree( t.doc.Item( (size_t) aDoc ).body );
    std::vector<Patch> patches;
    mapPoints( tree, tree.root, aMap, aTurn, patches );

    if( patches.empty() )
    {
        aError = Tr( "Item not found in the file" );
        return false;
    }

    t.doc.Begin( aLabel );
    t.doc.Replace( aDoc, applyPatches( tree.body, patches ) );
    t.doc.Commit();
    return true;
}

} // anonymous namespace


bool MoveItems( EditTarget& t, const ItemList& aItems, double aDx, double aDy, std::string& aError )
{
    std::vector<GroupMember> members;

    if( !groupMembers( t, aItems, members, aError ) )
        return false;

    auto shift = [&]( const Pt& p ) { return Pt( p.x + aDx, p.y + aDy ); };

    // one footprint keeps its own undo label ("Move R1")
    if( members.size() == 1 && members[0].type == ItemType::FOOTPRINT )
        return MoveFootprint( t, members[0].index, aDx, aDy, aError );

    t.doc.BeginGroup( Tr( "Move" ) );

    for( const GroupMember& m : members )
    {
        bool ok = m.type == ItemType::FOOTPRINT ? MoveFootprint( t, m.index, aDx, aDy, aError )
                                                : mapItem( t, m.doc, Tr( "Move" ), shift, 0.0, aError );

        if( !ok )
        {
            t.doc.Cancel();
            return false;
        }
    }

    t.doc.EndGroup();
    return true;
}


bool RotateItems( EditTarget& t, const ItemList& aItems, const Pt& aCentre, double aDegrees, std::string& aError )
{
    std::vector<GroupMember> members;

    if( !groupMembers( t, aItems, members, aError ) )
        return false;

    auto turn = [&]( const Pt& p ) { return RotatePt( p, aCentre, aDegrees ); };

    // one footprint turning about its anchor keeps its own undo label ("Rotate R1")
    if( members.size() == 1 && members[0].type == ItemType::FOOTPRINT )
    {
        const Pt pos = t.board.footprints[(size_t) members[0].index].pos;

        if( std::hypot( aCentre.x - pos.x, aCentre.y - pos.y ) < 1e-9 )
            return RotateFootprint( t, members[0].index, aDegrees, aError );
    }

    t.doc.BeginGroup( Tr( "Rotate" ) );

    for( const GroupMember& m : members )
    {
        bool ok = true;

        if( m.type == ItemType::FOOTPRINT )
        {
            // turn in place first (RotateFootprint turns zones about the old anchor), then move
            const Pt pos = t.board.footprints[(size_t) m.index].pos;
            const Pt moved = turn( pos );
            ok = RotateFootprint( t, m.index, aDegrees, aError );

            if( ok && std::hypot( moved.x - pos.x, moved.y - pos.y ) > 1e-9 )
                ok = MoveFootprint( t, m.index, moved.x - pos.x, moved.y - pos.y, aError );
        }
        else
        {
            ok = mapItem( t, m.doc, Tr( "Rotate" ), turn, aDegrees, aError );
        }

        if( !ok )
        {
            t.doc.Cancel();
            return false;
        }
    }

    t.doc.EndGroup();
    return true;
}


/// Flip a dimension (free, or a footprint's in board coordinates): layer, points and its text.
static void flipDimensionNode( const Board& aBoard, const ItemTree& aTree, N aDim,
                               const std::function<Pt( const Pt& )>& aMirror, bool aLeftRight,
                               std::vector<Patch>& aPatches )
{
    if( N lay = aDim.find( "layer" ) )
        patchLayerNode( aBoard, lay, aPatches );

    if( N pts = aDim.find( "pts" ) )
        flipPointsRec( pts, aMirror, aPatches );

    // the crossbar stays on its side of the mirrored points: an aligned dimension's height changes
    // sign, an orthogonal one's only when it is offset along the flip (horizontal: top/bottom)
    N    type = aDim.find( "type" );
    N    height = aDim.find( "height" );
    bool negate = false;

    if( type && height && height.arg( 0 ).isNumber() )
    {
        if( type.str( 0 ) == "aligned" )
        {
            negate = true;
        }
        else if( type.str( 0 ) == "orthogonal" )
        {
            N    o = aDim.find( "orientation" );
            bool vertical = o && o.arg( 0 ).isNumber() && o.num( 0 ) != 0.0;
            negate = vertical == aLeftRight;
        }
    }

    if( negate )
    {
        N h = height.arg( 0 );
        aPatches.push_back( { h.begin(), h.end(), FormatNumber( -height.num( 0 ) ) } );
    }

    if( N gt = aDim.find( "gr_text" ) )
    {
        bool layerChanged = false;

        if( N lay = gt.find( "layer" ) )
            layerChanged = patchLayerNode( aBoard, lay, aPatches );

        if( N at = gt.find( "at" ) )
        {
            Pt     p = aMirror( Pt( at.num( 0 ), at.num( 1 ) ) );
            N      a = at.arg( 2 );
            bool   hasAngle = a && a.isNumber();
            double oldA = hasAngle ? a.number() : 0.0;
            double newA = aLeftRight ? -oldA : 180.0 - oldA;
            aPatches.push_back( rewriteAtSetAngle( aTree, at, &p, newA, hasAngle ) );
        }

        patchTextEffects( aTree, gt, false, layerChanged, aPatches );
    }
}


bool FlipFootprintText( const Board& aBoard, const std::string& aBody, const Pt& aCentre, int aDirection,
                        std::string& aOut, std::string& aError )
{
    ItemTree tree( aBody );

    if( !tree.root.isList() || ( tree.root.head() != "footprint" && tree.root.head() != "module" ) )
    {
        aError = Tr( "Footprint not found in the file" );
        return false;
    }

    const bool         lr = ( aDirection == 0 );
    const bool         affine = aBoard.version >= FIRST_FP_AFFINE_TRANSFORM;
    auto               mirror = [&]( const Pt& p ) { return mirrorPt( p, aCentre, lr ); };
    auto               negY = []( const Pt& p ) { return Pt( p.x, -p.y ); };
    std::vector<Patch> patches;

    double oldFpAngle = 0.0;
    double newFpAngle = 0.0;

    if( N at = tree.root.find( "at" ) )
    {
        N a = at.arg( 2 );
        oldFpAngle = ( a && a.isNumber() ) ? a.number() : 0.0;
        newFpAngle = normalizeAngle( lr ? 180.0 - oldFpAngle : -oldFpAngle );
        Pt newPos = mirror( Pt( at.num( 0 ), at.num( 1 ) ) );
        patches.push_back( rewriteAtSetAngle( tree, at, &newPos, newFpAngle, false ) );
    }
    else if( N tr = tree.root.find( "transform" ) )
    {
        if( N tl = tr.find( "translate" ) )
        {
            Pt newPos = mirror( Pt( tl.num( 0 ), tl.num( 1 ) ) );
            patches.push_back( { tl.begin(), tl.end(),
                                 "(translate " + FormatNumber( newPos.x ) + " " + FormatNumber( newPos.y ) + ")" } );
        }

        if( N ro = tr.find( "rotate" ) )
        {
            oldFpAngle = ro.num( 0 );
            newFpAngle = normalizeAngle( lr ? 180.0 - oldFpAngle : -oldFpAngle );
            patches.push_back( { ro.begin(), ro.end(), "(rotate " + FormatNumber( newFpAngle ) + ")" } );
        }
        else
        {
            newFpAngle = lr ? 180.0 : 0.0;

            if( newFpAngle != 0.0 )
            {
                size_t pos = tr.first().end();
                patches.push_back( { pos, pos, " (rotate " + FormatNumber( newFpAngle ) + ")" } );
            }
        }
    }
    else
    {
        aError = Tr( "Footprint position not found" );
        return false;
    }

    if( N lay = tree.root.find( "layer" ) )
        patchLayerNode( aBoard, lay, patches );

    for( N c = tree.root.arg( 0 ); c; c = c.next() )
    {
        if( !c.isList() )
            continue;

        std::string_view h = c.head();

        if( h == "property" || h == "fp_text" )
        {
            bool layerChanged = false;

            if( N lay = c.find( "layer" ) )
                layerChanged = patchLayerNode( aBoard, lay, patches );

            bool flipJ = false;

            if( N tat = c.find( "at" ) )
            {
                Pt     newLocal( tat.num( 0 ), -tat.num( 1 ) );
                N      a = tat.arg( 2 );
                bool   hasAngle = a && a.isNumber();
                double stored = hasAngle ? a.number() : 0.0;
                double boardOld = affine ? normalizeAngle( stored + oldFpAngle ) : stored;
                double boardNew = normalizeAngle( lr ? -boardOld : 180.0 - boardOld );

                if( lr && textKeepsUpright( c ) && boardNew >= 180.0 - 1e-9 )
                {
                    boardNew = normalizeAngle( boardNew + 180.0 );
                    flipJ = true;
                }

                double finalA = affine ? normalizeAngle( boardNew - newFpAngle ) : boardNew;
                patches.push_back( rewriteAtSetAngle( tree, tat, &newLocal, finalA, hasAngle ) );
            }

            patchTextEffects( tree, c, flipJ, layerChanged, patches );
        }
        else if( h == "fp_text_box" )
        {
            bool layerChanged = false;

            if( N lay = c.find( "layer" ) )
                layerChanged = patchLayerNode( aBoard, lay, patches );

            flipPointsRec( c, negY, patches );
            N      ang = c.find( "angle" );
            double oldA = ang ? ang.num( 0 ) : 0.0;
            patchTextBoxAngle( tree, c, 180.0 - oldA, patches );
            patchTextEffects( tree, c, false, layerChanged, patches );
        }
        else if( h == "fp_arc" )
        {
            if( N lay = c.find( "layer" ) )
                patchLayerNode( aBoard, lay, patches );

            if( N lays = c.find( "layers" ) )
                patchLayerNode( aBoard, lays, patches );

            flipArcNode( c, negY, patches );
        }
        else if( h == "fp_line" || h == "fp_rect" || h == "fp_circle" || h == "fp_poly" || h == "fp_curve" )
        {
            if( N lay = c.find( "layer" ) )
                patchLayerNode( aBoard, lay, patches );

            if( N lays = c.find( "layers" ) )
                patchLayerNode( aBoard, lays, patches );

            flipPointsRec( c, negY, patches );
        }
        else if( h == "pad" )
        {
            if( N pat = c.find( "at" ) )
            {
                Pt     newLocal( pat.num( 0 ), -pat.num( 1 ) );
                N      a = pat.arg( 2 );
                double oldA = ( a && a.isNumber() ) ? a.number() : 0.0;
                double newA = lr ? 180.0 - oldA : -oldA;
                patches.push_back( rewriteAtSetAngle( tree, pat, &newLocal, newA, false ) );
            }

            if( N lays = c.find( "layers" ) )
                patchLayerNode( aBoard, lays, patches );

            if( N zlc = c.find( "zone_layer_connections" ) )
                patchLayerNode( aBoard, zlc, patches );

            flipPadGeomNodes( c, patches );

            if( N ps = c.find( "padstack" ) )
            {
                ps.each( "layer",
                         [&]( N lc )
                         {
                             patchLayerNode( aBoard, lc, patches );
                             flipPadGeomNodes( lc, patches );
                         } );
            }
        }
        else if( h == "zone" )
        {
            // pre-KiCad 11 footprint zones store vertices in board coordinates
            flipZoneNode( aBoard, c, affine ? std::function<Pt( const Pt& )>( negY ) : mirror, patches );
        }
        else if( h == "dimension" && !affine )
        {
            // so do its dimensions (a KiCad 11 file's are not known yet: left as they are)
            flipDimensionNode( aBoard, tree, c, mirror, lr, patches );
        }
    }

    aOut = applyPatches( tree.body, patches );
    return true;
}


namespace
{

/// Flip one top-level board item that is not a footprint (track, arc, via, graphic, text, zone).
bool flipNonFootprintItem( EditTarget& t, int aDoc, const std::string& aLabel, const Pt& aCentre, bool aLeftRight,
                           std::string& aError )
{
    ItemTree           tree( t.doc.Item( (size_t) aDoc ).body );
    N                  root = tree.root;
    std::string_view   h = root.head();
    auto               mirror = [&]( const Pt& p ) { return mirrorPt( p, aCentre, aLeftRight ); };
    std::vector<Patch> patches;

    if( h == "segment" || h == "arc" )
    {
        if( N lay = root.find( "layer" ) )
            patchLayerNode( t.board, lay, patches );

        // track/arc start, mid, end are mirrored in place (KiCad keeps PCB_ARC endpoint order)
        for( N c = root.first(); c; c = c.next() )
        {
            if( !c.isList() )
                continue;

            std::string_view k = c.head();

            if( k == "start" || k == "mid" || k == "end" )
            {
                N ax = c.arg( 0 ), ay = c.arg( 1 );

                if( ax.isNumber() && ay.isNumber() )
                {
                    Pt p = mirror( Pt( c.num( 0 ), c.num( 1 ) ) );
                    patches.push_back( { ax.begin(), ay.end(), FormatNumber( p.x ) + " " + FormatNumber( p.y ) } );
                }
            }
        }
    }
    else if( h == "via" )
    {
        if( N at = root.find( "at" ) )
        {
            Pt p = mirror( Pt( at.num( 0 ), at.num( 1 ) ) );
            patches.push_back( rewriteAt( tree, at, &p, nullptr ) );
        }

        if( N lays = root.find( "layers" ) )
            patchViaLayers( t.board, lays, patches );

        if( N zlc = root.find( "zone_layer_connections" ) )
            patchLayerNode( t.board, zlc, patches );

        if( N ps = root.find( "padstack" ) )
        {
            ps.each( "layer", [&]( N lc ) { patchLayerNode( t.board, lc, patches ); } );
        }
    }
    else if( h == "gr_text" )
    {
        bool layerChanged = false;

        if( N lay = root.find( "layer" ) )
            layerChanged = patchLayerNode( t.board, lay, patches );

        if( N at = root.find( "at" ) )
        {
            Pt     p = mirror( Pt( at.num( 0 ), at.num( 1 ) ) );
            N      a = at.arg( 2 );
            bool   hasAngle = a && a.isNumber();
            double oldA = hasAngle ? a.number() : 0.0;
            double newA = aLeftRight ? -oldA : 180.0 - oldA;
            patches.push_back( rewriteAtSetAngle( tree, at, &p, newA, hasAngle ) );
        }

        patchTextEffects( tree, root, false, layerChanged, patches );
    }
    else if( h == "gr_text_box" )
    {
        bool layerChanged = false;

        if( N lay = root.find( "layer" ) )
            layerChanged = patchLayerNode( t.board, lay, patches );

        flipPointsRec( root, mirror, patches );
        N      ang = root.find( "angle" );
        double oldA = ang ? ang.num( 0 ) : 0.0;
        patchTextBoxAngle( tree, root, aLeftRight ? -oldA : 180.0 - oldA, patches );
        patchTextEffects( tree, root, false, layerChanged, patches );
    }
    else if( h == "gr_arc" )
    {
        if( N lay = root.find( "layer" ) )
            patchLayerNode( t.board, lay, patches );

        if( N lays = root.find( "layers" ) )
            patchLayerNode( t.board, lays, patches );

        flipArcNode( root, mirror, patches );
    }
    else if( h == "gr_line" || h == "gr_rect" || h == "gr_circle" || h == "gr_poly" || h == "gr_curve" )
    {
        if( N lay = root.find( "layer" ) )
            patchLayerNode( t.board, lay, patches );

        if( N lays = root.find( "layers" ) )
            patchLayerNode( t.board, lays, patches );

        flipPointsRec( root, mirror, patches );
    }
    else if( h == "zone" )
    {
        flipZoneNode( t.board, root, mirror, patches );
    }
    else if( h == "dimension" )
    {
        flipDimensionNode( t.board, tree, root, mirror, aLeftRight, patches );
    }
    else
    {
        if( N lay = root.find( "layer" ) )
            patchLayerNode( t.board, lay, patches );

        flipPointsRec( root, mirror, patches );
    }

    if( patches.empty() )
        return true;

    t.doc.Begin( aLabel );
    t.doc.Replace( aDoc, applyPatches( tree.body, patches ) );
    t.doc.Commit();
    return true;
}

} // anonymous namespace


bool FlipItems( EditTarget& t, const ItemList& aItems, const Pt& aCentre, int aDirection, std::string& aError )
{
    std::vector<GroupMember> members;

    if( !groupMembers( t, aItems, members, aError ) )
        return false;

    const bool        lr = ( aDirection == 0 );
    const std::string label = "Flip";

    if( members.size() == 1 && members[0].type == ItemType::FOOTPRINT )
    {
        const Footprint& fp = t.board.footprints[(size_t) members[0].index];
        std::string      out;

        if( !FlipFootprintText( t.board, t.doc.Item( (size_t) members[0].doc ).body, aCentre, aDirection, out,
                                aError ) )
            return false;

        t.doc.Begin( fp.reference.empty() ? label : ( "Flip " + fp.reference ) );
        t.doc.Replace( members[0].doc, std::move( out ) );
        t.doc.Commit();
        return true;
    }

    t.doc.BeginGroup( label );

    for( const GroupMember& m : members )
    {
        bool ok = true;

        if( m.type == ItemType::FOOTPRINT )
        {
            std::string out;
            ok = FlipFootprintText( t.board, t.doc.Item( (size_t) m.doc ).body, aCentre, aDirection, out, aError );

            if( ok )
            {
                t.doc.Begin( label );
                t.doc.Replace( m.doc, std::move( out ) );
                t.doc.Commit();
            }
        }
        else
        {
            ok = flipNonFootprintItem( t, m.doc, label, aCentre, lr, aError );
        }

        if( !ok )
        {
            t.doc.Cancel();
            return false;
        }
    }

    t.doc.EndGroup();
    return true;
}


bool DeleteItems( EditTarget& t, const ItemList& aItems, std::string& aError )
{
    std::vector<GroupMember> members;

    if( !groupMembers( t, aItems, members, aError ) )
        return false;

    // one item keeps its own undo label ("Delete R1", "Delete track")
    if( members.size() == 1 )
        return DeleteItem( t, members[0].type, members[0].index, aError );

    t.doc.Begin( Tr( "Delete" ) );

    for( const GroupMember& m : members )
        t.doc.Remove( m.doc );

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
    bool multiline = true;            ///< KiCad 8+: one token per line, tab indented
    bool uuid = true;                 ///< "(uuid "...")" (KiCad 8+), else "(tstamp ...)" (KiCad 6/7)
    bool tstamp = false;
    bool quoteLayers = true;          ///< KiCad 6+ always quotes layer names
    bool netNames = false;            ///< items refer to nets by name (KiCad 10+ files have no net table)
    bool filledAreasThickness = false;///< KiCad 6/7 write "(filled_areas_thickness no)" on zones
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
    // KiCad 6 to 9 write "(filled_areas_thickness no)" on every zone; KiCad 10 stopped, and reads a
    // zone without it in a file older than 20250210 as a legacy zone with stroked fill outlines
    // (KiCad 5 files do not know the token).
    s.filledAreasThickness = v > 20200000 && v < 20250210;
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


bool ApplyTune( EditTarget& t, const TuneResult& R, const std::string& aLabel, std::string& err )
{
    const Board&     b = t.board;
    std::vector<int> gone;

    if( !R.ok )
    {
        err = R.message;
        return false;
    }

    for( int i : R.oldTracks )
        gone.push_back( docIndex( t, b.tracks[(size_t) i].docItem ) );

    for( int i : R.oldArcs )
        gone.push_back( docIndex( t, b.arcs[(size_t) i].docItem ) );

    if( R.oldPattern >= 0 )
        gone.push_back( docIndex( t, b.tuningPatterns[(size_t) R.oldPattern].docItem ) );

    for( int di : gone )
    {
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
    }

    const ItemStyle st = styleOf( b );
    const bool      pattern = st.multiline && R.bumps > 0; // KiCad 8 and later
    std::string     ws = t.doc.LastItemWhitespace();
    size_t          nl = ws.rfind( '\n' );
    ws = nl == std::string::npos ? std::string( "\n" ) + ws : ws.substr( nl );

    std::vector<std::string> ids;

    auto add = [&]( const char* aHead, std::vector<std::string> aTokens, double aWidth, int aNet )
    {
        aTokens.push_back( "(width " + FormatNumber( aWidth ) + ")" );
        aTokens.push_back( "(layer " + layerToken( b, st, R.layer ) + ")" );
        aTokens.push_back( netToken( b, st, aNet ) );

        if( st.uuid )
        {
            ids.push_back( newUuid() );
            aTokens.push_back( "(uuid " + QuoteString( ids.back() ) + ")" );
        }
        else if( std::string id = idToken( st ); !id.empty() )
        {
            aTokens.push_back( id );
        }

        t.doc.Append( assemble( st, aHead, aTokens ), ws );
    };

    t.doc.Begin( aLabel );

    for( int di : gone )
        t.doc.Remove( di );

    for( const NewTrack& s : R.tracks )
        add( "segment", { point( "start", s.start ), point( "end", s.end ) }, s.width, s.net );

    for( const NewArc& a : R.arcs )
        add( "arc", { point( "start", a.start ), point( "mid", a.mid ), point( "end", a.end ) }, a.width, a.net );

    const std::vector<std::string> members = std::move( ids );

    for( const NewTrack& s : R.rest )
        add( "segment", { point( "start", s.start ), point( "end", s.end ) }, s.width, s.net );

    if( pattern )
    {
        const TuneOptions& o = R.options;
        const char*        in = "\n\t\t\t";
        std::string        list = "(members";

        auto lineOf = [&]( const char* aName, const Path& aLine )
        {
            std::string line = std::string( "(" ) + aName + in + "(pts" + in + "\t";

            for( size_t i = 0; i < aLine.size(); ++i )
                line += ( i ? " " : "" ) + point( "xy", aLine[i] );

            return line + in + ")\n\t\t)";
        };

        for( size_t i = 0; i < members.size(); ++i )
            list += ( i && i % 2 == 0 ? in : " " ) + QuoteString( members[i] );

        // KiCad calls a pair's patterns so; without the other track beside it a line is a single one
        const bool   pair = R.mode == TuneMode::PAIR && R.partnerLine.size() >= 2;
        const bool   skew = R.mode == TuneMode::SKEW && R.partnerLine.size() >= 2;
        const double shownLength = pair ? std::max( R.lengthNew, R.partnerNew ) : R.lengthNew;
        const double wantedSkew = skew ? R.target - R.partnerNow : 0.0;
        char         shown[64];
        snprintf( shown, sizeof( shown ), "%.4f mm (%s)", skew ? R.lengthNew - R.partnerNew : shownLength,
                  R.reached ? "tuned" : "too short" );

        std::vector<std::string> tokens {
            "(uuid " + QuoteString( newUuid() ) + ")",
            "(type tuning_pattern)",
            "(name \"Tuning Pattern\")",
            "(layer " + layerToken( b, st, R.layer ) + ")",
            lineOf( "base_line", R.baseLine ),
        };

        if( pair || skew )
            tokens.push_back( lineOf( "base_line_coupled", R.partnerLine ) );

        for( const std::string& token : std::vector<std::string> {
                  "(corner_radius_percent " + std::to_string( o.cornerPercent ) + ")",
                  "(end" + std::string( in ) + point( "xy", R.baseLine.back() ) + "\n\t\t)",
                  std::string( "(initial_side " ) + ( R.leftFirst ? "\"left\")" : "\"right\")" ),
                  "(last_diff_pair_gap " + FormatNumber( pair ? R.gap : 0.18 ) + ")",
                  "(last_netname " + QuoteString( b.nets[(size_t) R.net] ) + ")",
                  std::string( "(last_status " ) + ( R.reached ? "\"tuned\")" : "\"too_short\")" ),
                  "(last_track_width " + FormatNumber( R.width ) + ")",
                  "(last_tuning " + QuoteString( shown ) + ")",
                  "(max_amplitude " + FormatNumber( o.maxAmplitude ) + ")",
                  "(min_amplitude " + FormatNumber( o.minAmplitude ) + ")",
                  "(min_spacing " + FormatNumber( o.spacing ) + ")",
                  "(origin" + std::string( in ) + point( "xy", R.baseLine.front() ) + "\n\t\t)",
                  "(override_custom_rules no)",
                  "(rounded yes)",
                  std::string( "(single_sided " ) + ( o.side ? "yes)" : "no)" ),
                  "(target_length " + FormatNumber( skew ? 1000000.0 : R.target ) + ")",
                  "(target_length_max " + FormatNumber( skew ? 1000000.0 : R.target + 0.1 ) + ")",
                  "(target_length_min " + FormatNumber( skew ? 0.0 : std::max( 0.0, R.target - 0.1 ) ) + ")",
                  "(target_skew " + FormatNumber( wantedSkew ) + ")",
                  "(target_skew_max " + FormatNumber( wantedSkew + 0.1 ) + ")",
                  "(target_skew_min " + FormatNumber( wantedSkew - 0.1 ) + ")",
                  std::string( "(tuning_mode \"" ) + ( pair ? "diff_pair" : skew ? "diff_pair_skew" : "single" ) + "\")",
                  list + in + ")" } )
            tokens.push_back( token );

        t.doc.Append( assemble( st, "generated", tokens ), ws );
    }

    t.doc.Commit();
    return true;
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


// ---- Copper zones: adding, properties and outline editing -----------------------------------

namespace
{

const char* padConnectionAtom( PadConnection aConn )
{
    switch( aConn )
    {
    case PadConnection::FULL: return "yes";
    case PadConnection::NONE: return "no";
    case PadConnection::THT_THERMAL: return "thru_hole_only";
    default: return "";
    }
}


/// Check that a zone outline has at least three finite points and non-negligible area (>= 0.01 mm2).
bool validateZoneOutline( const Path& aOutline, std::string& aError )
{
    if( aOutline.size() < 3 )
    {
        aError = Tr( "A zone outline needs at least three points" );
        return false;
    }

    double area2 = 0.0;

    for( size_t i = 0; i < aOutline.size(); ++i )
    {
        const Pt& a = aOutline[i];
        const Pt& b = aOutline[( i + 1 ) % aOutline.size()];

        if( !std::isfinite( a.x ) || !std::isfinite( a.y ) )
        {
            aError = Tr( "The zone outline is too small" );
            return false;
        }

        area2 += a.x * b.y - b.x * a.y;
    }

    if( std::fabs( area2 ) * 0.5 < 0.01 )
    {
        aError = Tr( "The zone outline is too small" );
        return false;
    }

    return true;
}


/// Check zone settings and return deduplicated copper layers in aLayers.
bool validateZoneSettings( const Board& aBoard, const ZoneSettings& aSettings, std::vector<int>& aLayers,
                           std::string& aError )
{
    if( aSettings.net < 0 || aSettings.net >= (int) aBoard.nets.size() )
    {
        aError = Tr( "Invalid net" );
        return false;
    }

    if( aSettings.layers.empty() )
    {
        aError = Tr( "Choose at least one copper layer" );
        return false;
    }

    aLayers.clear();

    for( int l : aSettings.layers )
    {
        if( l < 0 || l >= (int) aBoard.layers.size() || aBoard.layers[(size_t) l].kind != LayerKind::COPPER )
        {
            aError = Tr( "Zones can only be placed on copper layers" );
            return false;
        }

        if( std::find( aLayers.begin(), aLayers.end(), l ) == aLayers.end() )
            aLayers.push_back( l );
    }

    auto badDim = []( double v ) { return !std::isfinite( v ) || v <= 0.0 || v > 100.0; };

    if( badDim( aSettings.clearance ) )
    {
        aError = Tr( "Invalid clearance" );
        return false;
    }

    if( badDim( aSettings.minThickness ) )
    {
        aError = Tr( "Invalid minimum thickness" );
        return false;
    }

    if( badDim( aSettings.thermalGap ) || badDim( aSettings.thermalWidth ) )
    {
        aError = Tr( "Invalid thermal relief" );
        return false;
    }

    if( aSettings.priority < 0 || aSettings.priority > 1000 )
    {
        aError = Tr( "Invalid zone settings" );
        return false;
    }

    switch( aSettings.padConnection )
    {
    case PadConnection::NONE:
    case PadConnection::THERMAL:
    case PadConnection::FULL:
    case PadConnection::THT_THERMAL:
        break;
    default:
        aError = Tr( "Invalid zone settings" );
        return false;
    }

    switch( aSettings.islands )
    {
    case Zone::Islands::ALWAYS:
    case Zone::Islands::NEVER:
        break;
    case Zone::Islands::BELOW_AREA:
        if( !std::isfinite( aSettings.islandAreaMin ) || aSettings.islandAreaMin < 0.0 )
        {
            aError = Tr( "Invalid zone settings" );
            return false;
        }

        break;
    default:
        aError = Tr( "Invalid zone settings" );
        return false;
    }

    if( aSettings.hatch )
    {
        if( badDim( aSettings.hatchThickness ) || badDim( aSettings.hatchGap )
            || !std::isfinite( aSettings.hatchAngle ) )
        {
            aError = Tr( "Invalid zone settings" );
            return false;
        }
    }

    switch( aSettings.smoothing )
    {
    case Zone::Smoothing::NONE:
        break;
    case Zone::Smoothing::CHAMFER:
    case Zone::Smoothing::FILLET:
        if( !std::isfinite( aSettings.smoothingRadius ) || aSettings.smoothingRadius < 0.0
            || aSettings.smoothingRadius > 100.0 )
        {
            aError = Tr( "Invalid zone settings" );
            return false;
        }

        break;
    default:
        aError = Tr( "Invalid zone settings" );
        return false;
    }

    return true;
}


/// Check that zone aZone can be edited and return its document item index, or -1 on refusal.
int editableZone( const EditTarget& t, int aZone, std::string& aError )
{
    if( aZone < 0 || aZone >= (int) t.board.zones.size() )
    {
        aError = Tr( "Invalid zone" );
        return -1;
    }

    const Zone& z = t.board.zones[(size_t) aZone];

    if( z.footprint >= 0 )
    {
        aError = Tr( "Zones inside footprints cannot be edited here" );
        return -1;
    }

    if( z.keepout )
    {
        aError = Tr( "Rule areas cannot be edited here" );
        return -1;
    }

    if( z.teardrop )
    {
        aError = Tr( "Teardrop zones cannot be edited here" );
        return -1;
    }

    int di = docIndex( t, z.docItem );

    if( di < 0 )
    {
        aError = Tr( "Zone not found in the file" );
        return -1;
    }

    return di;
}


/// Format "(layer ...)" or "(layers ...)" for a zone's copper layers.
std::string formatZoneLayers( const Board& aBoard, const ItemStyle& aStyle, const std::vector<int>& aLayers )
{
    if( aLayers.size() == 1 )
        return "(layer " + layerToken( aBoard, aStyle, aLayers[0] ) + ")";

    std::string out = "(layers";

    for( int l : aLayers )
        out += " " + layerToken( aBoard, aStyle, l );

    return out + ")";
}


/// Format "(connect_pads ... (clearance X))".
std::string formatConnectPads( const ZoneSettings& aSettings, const std::string& aChildWs, const std::string& aCloseWs )
{
    const char* mode = padConnectionAtom( aSettings.padConnection );
    std::string out = "(connect_pads";

    if( *mode )
        out += std::string( " " ) + mode;

    out += aChildWs + "(clearance " + FormatNumber( aSettings.clearance ) + ")" + aCloseWs + ")";
    return out;
}


/// Format "(fill ...)" without "yes", matching KiCad 10's token order.
std::string formatZoneFill( const ZoneSettings& aSettings, const std::string& aChildWs, const std::string& aCloseWs )
{
    std::vector<std::string> items;

    if( aSettings.hatch )
        items.push_back( "(mode hatch)" );

    items.push_back( "(thermal_gap " + FormatNumber( aSettings.thermalGap ) + ")" );
    items.push_back( "(thermal_bridge_width " + FormatNumber( aSettings.thermalWidth ) + ")" );

    if( aSettings.smoothing != Zone::Smoothing::NONE )
    {
        items.push_back( std::string( "(smoothing " )
                         + ( aSettings.smoothing == Zone::Smoothing::CHAMFER ? "chamfer)" : "fillet)" ) );
        items.push_back( "(radius " + FormatNumber( aSettings.smoothingRadius ) + ")" );
    }

    if( aSettings.islands == Zone::Islands::NEVER )
    {
        items.push_back( "(island_removal_mode 1)" );
    }
    else if( aSettings.islands == Zone::Islands::BELOW_AREA )
    {
        items.push_back( "(island_removal_mode 2)" );
        items.push_back( "(island_area_min " + FormatNumber( aSettings.islandAreaMin ) + ")" );
    }

    if( aSettings.hatch )
    {
        items.push_back( "(hatch_thickness " + FormatNumber( aSettings.hatchThickness ) + ")" );
        items.push_back( "(hatch_gap " + FormatNumber( aSettings.hatchGap ) + ")" );
        items.push_back( "(hatch_orientation " + FormatNumber( aSettings.hatchAngle ) + ")" );
    }

    std::string out = "(fill";

    for( const std::string& tok : items )
        out += aChildWs + tok;

    return out + aCloseWs + ")";
}


/// Format "(pts (xy x y) ...)" in single-line or wrapped multi-line form.
std::string formatZonePts( const Path& aOutline, const std::string& aPointWs, const std::string& aCloseWs )
{
    std::string out = "(pts";

    if( aPointWs.find( '\n' ) == std::string::npos )
    {
        for( const Pt& p : aOutline )
            out += " (xy " + FormatNumber( p.x ) + " " + FormatNumber( p.y ) + ")";

        return out + ")";
    }

    size_t column = 1000;

    for( const Pt& p : aOutline )
    {
        const std::string xy = "(xy " + FormatNumber( p.x ) + " " + FormatNumber( p.y ) + ")";

        if( column + xy.size() > 95 )
        {
            out += aPointWs;
            column = 0;
        }
        else
        {
            out += ' ';
        }

        out += xy;
        column += xy.size() + 1;
    }

    return out + aCloseWs + ")";
}


/// Indentation for a list's children, returning single-line (" ", "") when aList has no newlines.
Indent listIndent( const std::string& aBody, N aList, const std::string& aFallbackChild,
                   const std::string& aFallbackUnit )
{
    const size_t nl = aBody.find( '\n', aList.begin() );

    if( nl == std::string::npos || nl >= aList.end() )
        return { " ", "" };

    N prev;

    for( N c = aList.first(); c; prev = c, c = c.next() )
    {
        if( !c.isList() || !prev )
            continue;

        const std::string ws = whitespaceBefore( aBody, prev, c );
        const size_t      line = ws.rfind( '\n' );

        if( line == std::string::npos )
            continue;

        std::string child = ws.substr( line );
        std::string unit = child.find( '\t' ) != std::string::npos ? "\t" : "  ";
        return { child, unit };
    }

    return { aFallbackChild, aFallbackUnit };
}


/// Immediate predecessor of aTarget inside aList.
N prevChild( N aList, N aTarget )
{
    N prev;

    for( N c = aList.first(); c; prev = c, c = c.next() )
    {
        if( c.begin() == aTarget.begin() && c.end() == aTarget.end() )
            return prev;
    }

    return N();
}


/// Last child of aList.
N lastChild( N aList )
{
    N last;

    for( N c = aList.first(); c; c = c.next() )
        last = c;

    return last;
}


/// Remove aTarget together with its preceding whitespace inside aParent.
void removeNode( N aParent, N aTarget, std::vector<Patch>& aPatches )
{
    if( N prev = prevChild( aParent, aTarget ) )
        aPatches.push_back( { prev.end(), aTarget.end(), "" } );
}


/// First child of aParent whose keyword matches one of aKeys, or aParent's keyword if none match.
N findAnchor( N aParent, std::initializer_list<const char*> aKeys )
{
    for( const char* key : aKeys )
    {
        if( N n = aParent.find( key ) )
            return n;
    }

    return aParent.first();
}


/// Remove all filled_polygon / fill_segments children and the "yes" flag of (fill yes ...).
void clearZoneFills( N aZone, std::vector<Patch>& aPatches )
{
    N prev;

    for( N c = aZone.first(); c; prev = c, c = c.next() )
    {
        if( c.isList() && ( c.head() == "filled_polygon" || c.head() == "fill_segments" ) )
            aPatches.push_back( { prev.end(), c.end(), "" } );
    }

    if( N fill = aZone.find( "fill" ) )
    {
        N fprev;

        for( N c = fill.first(); c; fprev = c, c = c.next() )
        {
            if( c.isAtom() && !c.isString() && c.text() == "yes" )
            {
                aPatches.push_back( { fprev.end(), c.end(), "" } );
                break;
            }
        }
    }
}

} // anonymous namespace


ZoneSettings ZoneSettingsOf( const Zone& aZone )
{
    ZoneSettings s;
    s.net = aZone.net;
    s.layers = aZone.layers;
    s.name = aZone.name;
    s.priority = aZone.priority;
    s.clearance = aZone.localClearance >= 0.0 ? aZone.localClearance : 0.5;
    s.minThickness = aZone.minThickness > 0.0 ? aZone.minThickness : 0.25;
    s.padConnection = aZone.padConnection;
    s.thermalGap = aZone.thermalGap;
    s.thermalWidth = aZone.thermalWidth;
    s.islands = aZone.islands;
    s.islandAreaMin = aZone.islandAreaMin;
    s.hatch = aZone.hatch;
    s.hatchThickness = aZone.hatchThickness;
    s.hatchGap = aZone.hatchGap;
    s.hatchAngle = aZone.hatchAngle;
    s.smoothing = aZone.smoothing;
    s.smoothingRadius = aZone.smoothingRadius;
    return s;
}


bool AddZone( EditTarget& t, const Path& aOutline, const ZoneSettings& aSettings, std::string& aError )
{
    if( !validateZoneOutline( aOutline, aError ) )
        return false;

    std::vector<int> layers;

    if( !validateZoneSettings( t.board, aSettings, layers, aError ) )
        return false;

    const Board&             b = t.board;
    const ItemStyle          st = styleOf( b );
    const std::string        netName = aSettings.net > 0 ? b.nets[(size_t) aSettings.net] : "";
    std::vector<std::string> tok;

    tok.push_back( netToken( b, st, aSettings.net ) );

    if( !st.netNames )
        tok.push_back( "(net_name " + QuoteString( netName ) + ")" );

    tok.push_back( formatZoneLayers( b, st, layers ) );

    const std::string id = idToken( st );

    if( !id.empty() )
        tok.push_back( id );

    if( !aSettings.name.empty() )
        tok.push_back( "(name " + QuoteString( aSettings.name ) + ")" );

    tok.push_back( "(hatch edge 0.5)" );

    if( aSettings.priority > 0 )
        tok.push_back( "(priority " + std::to_string( aSettings.priority ) + ")" );

    const std::string subChildWs = st.multiline ? "\n\t\t\t" : " ";
    const std::string subCloseWs = st.multiline ? "\n\t\t" : "";
    tok.push_back( formatConnectPads( aSettings, subChildWs, subCloseWs ) );
    tok.push_back( "(min_thickness " + FormatNumber( aSettings.minThickness ) + ")" );

    if( st.filledAreasThickness )
        tok.push_back( "(filled_areas_thickness no)" );

    tok.push_back( formatZoneFill( aSettings, subChildWs, subCloseWs ) );

    if( st.multiline )
    {
        tok.push_back( "(polygon\n\t\t\t" + formatZonePts( aOutline, "\n\t\t\t\t", "\n\t\t\t" ) + "\n\t\t)" );
    }
    else
    {
        tok.push_back( "(polygon " + formatZonePts( aOutline, " ", "" ) + ")" );
    }

    std::string ws = t.doc.LastItemWhitespace();
    size_t      nl = ws.rfind( '\n' );
    ws = nl == std::string::npos ? std::string( "\n" ) + ws : ws.substr( nl );

    t.doc.Begin( Tr( "Add zone" ) );
    t.doc.Append( assemble( st, "zone", tok ), ws );
    t.doc.Commit();
    return true;
}


bool SetZoneSettings( EditTarget& t, int aZone, const ZoneSettings& aSettings, std::string& aError )
{
    const int di = editableZone( t, aZone, aError );

    if( di < 0 )
        return false;

    std::vector<int> layers;

    if( !validateZoneSettings( t.board, aSettings, layers, aError ) )
        return false;

    ItemTree tree( t.doc.Item( (size_t) di ).body );

    if( isLocked( tree.root ) )
    {
        aError = Tr( "The item is locked. You can unlock it in KiCad." );
        return false;
    }

    const Board&       b = t.board;
    const ItemStyle    st = styleOf( b );
    const Zone&        z = b.zones[(size_t) aZone];
    const ZoneSettings old = ZoneSettingsOf( z );
    const Indent       zIndent = listIndent( tree.body, tree.root, st.multiline ? "\n\t\t" : " ",
                                             st.multiline ? "\t" : "" );
    const std::string  subChildWs = zIndent.child.find( '\n' ) != std::string::npos ? zIndent.child + zIndent.unit : " ";
    const std::string  subCloseWs = zIndent.child.find( '\n' ) != std::string::npos ? zIndent.child : "";
    std::vector<Patch> patches;

    const bool netChanged = old.net != aSettings.net;
    const bool layersChanged = old.layers != layers;

    if( netChanged )
    {
        const std::string netName = aSettings.net > 0 ? b.nets[(size_t) aSettings.net] : "";
        const std::string nTok = netToken( b, st, aSettings.net );
        N                 netNode = tree.root.find( "net" );
        N                 netNameNode = tree.root.find( "net_name" );

        if( netNode )
            patches.push_back( { netNode.begin(), netNode.end(), nTok } );
        else
            patches.push_back( { tree.root.first().end(), tree.root.first().end(), zIndent.child + nTok } );

        if( st.netNames )
        {
            if( netNameNode )
                removeNode( tree.root, netNameNode, patches );
        }
        else
        {
            const std::string nnTok = "(net_name " + QuoteString( netName ) + ")";

            if( netNameNode )
                patches.push_back( { netNameNode.begin(), netNameNode.end(), nnTok } );
            else
            {
                N anchor = netNode ? netNode : tree.root.first();
                patches.push_back( { anchor.end(), anchor.end(), zIndent.child + nnTok } );
            }
        }
    }

    if( layersChanged )
    {
        const std::string lTok = formatZoneLayers( b, st, layers );
        N                 layerNode = tree.root.find( "layer" );
        N                 layersNode = tree.root.find( "layers" );

        if( layerNode )
        {
            patches.push_back( { layerNode.begin(), layerNode.end(), lTok } );

            if( layersNode )
                removeNode( tree.root, layersNode, patches );
        }
        else if( layersNode )
        {
            patches.push_back( { layersNode.begin(), layersNode.end(), lTok } );
        }
        else
        {
            N anchor = findAnchor( tree.root, { "net_name", "net" } );
            patches.push_back( { anchor.end(), anchor.end(), zIndent.child + lTok } );
        }
    }

    if( old.name != aSettings.name )
    {
        N nameNode = tree.root.find( "name" );

        if( aSettings.name.empty() )
        {
            if( nameNode )
                removeNode( tree.root, nameNode, patches );
        }
        else
        {
            const std::string text = "(name " + QuoteString( aSettings.name ) + ")";

            if( nameNode )
                patches.push_back( { nameNode.begin(), nameNode.end(), text } );
            else
            {
                N anchor = findAnchor( tree.root, { "uuid", "tstamp", "layers", "layer", "net_name", "net" } );
                patches.push_back( { anchor.end(), anchor.end(), zIndent.child + text } );
            }
        }
    }

    if( old.priority != aSettings.priority )
    {
        N prioNode = tree.root.find( "priority" );

        if( aSettings.priority == 0 )
        {
            if( prioNode )
                removeNode( tree.root, prioNode, patches );
        }
        else
        {
            const std::string text = "(priority " + std::to_string( aSettings.priority ) + ")";

            if( prioNode )
                patches.push_back( { prioNode.begin(), prioNode.end(), text } );
            else
            {
                N anchor = findAnchor( tree.root, { "hatch", "name", "uuid", "tstamp", "layers", "layer" } );
                patches.push_back( { anchor.end(), anchor.end(), zIndent.child + text } );
            }
        }
    }

    const bool connChanged = old.padConnection != aSettings.padConnection;
    const bool clearanceChanged = std::fabs( old.clearance - aSettings.clearance ) > 1e-9;

    if( connChanged || clearanceChanged )
    {
        if( N cpNode = tree.root.find( "connect_pads" ) )
        {
            if( connChanged )
            {
                const char* want = padConnectionAtom( aSettings.padConnection );
                N           modeAtom;

                for( N c = cpNode.arg( 0 ); c; c = c.next() )
                {
                    if( c.isAtom() && !c.isString()
                        && ( c.text() == "yes" || c.text() == "no" || c.text() == "thru_hole_only" ) )
                    {
                        modeAtom = c;
                        break;
                    }
                }

                if( modeAtom )
                {
                    if( *want )
                        patches.push_back( { modeAtom.begin(), modeAtom.end(), want } );
                    else
                        removeNode( cpNode, modeAtom, patches );
                }
                else if( *want )
                {
                    patches.push_back( { cpNode.first().end(), cpNode.first().end(), std::string( " " ) + want } );
                }
            }

            if( clearanceChanged )
            {
                const std::string clTok = "(clearance " + FormatNumber( aSettings.clearance ) + ")";

                if( N cl = cpNode.find( "clearance" ) )
                {
                    patches.push_back( { cl.begin(), cl.end(), clTok } );
                }
                else
                {
                    const Indent cpIndent = listIndent( tree.body, cpNode, subChildWs, zIndent.unit );
                    const N      endNode = lastChild( cpNode );
                    patches.push_back( { endNode.end(), endNode.end(), cpIndent.child + clTok } );
                }
            }
        }
        else
        {
            N anchor = findAnchor( tree.root, { "priority", "hatch", "name", "uuid", "tstamp", "layers", "layer" } );
            patches.push_back( { anchor.end(), anchor.end(),
                                 zIndent.child + formatConnectPads( aSettings, subChildWs, subCloseWs ) } );
        }
    }

    if( std::fabs( old.minThickness - aSettings.minThickness ) > 1e-9 )
    {
        const std::string mtTok = "(min_thickness " + FormatNumber( aSettings.minThickness ) + ")";

        if( N mt = tree.root.find( "min_thickness" ) )
        {
            patches.push_back( { mt.begin(), mt.end(), mtTok } );
        }
        else
        {
            N anchor = findAnchor( tree.root, { "connect_pads", "priority", "hatch", "uuid", "tstamp" } );
            patches.push_back( { anchor.end(), anchor.end(), zIndent.child + mtTok } );
        }
    }

    const bool gapChanged = std::fabs( old.thermalGap - aSettings.thermalGap ) > 1e-9;
    const bool widthChanged = std::fabs( old.thermalWidth - aSettings.thermalWidth ) > 1e-9;
    const bool islandsChanged = old.islands != aSettings.islands;
    const bool islandAreaChanged = aSettings.islands == Zone::Islands::BELOW_AREA
                                   && ( old.islands != Zone::Islands::BELOW_AREA
                                        || std::fabs( old.islandAreaMin - aSettings.islandAreaMin ) > 1e-9 );
    const bool hatchChanged = old.hatch != aSettings.hatch;
    const bool hatchThickChanged = aSettings.hatch
                                   && ( !old.hatch
                                        || std::fabs( old.hatchThickness - aSettings.hatchThickness ) > 1e-9 );
    const bool hatchGapChanged = aSettings.hatch
                                 && ( !old.hatch || std::fabs( old.hatchGap - aSettings.hatchGap ) > 1e-9 );
    const bool hatchAngleChanged = aSettings.hatch
                                   && ( !old.hatch || std::fabs( old.hatchAngle - aSettings.hatchAngle ) > 1e-9 );
    const bool smoothChanged = old.smoothing != aSettings.smoothing;
    const bool smoothRadiusChanged = aSettings.smoothing != Zone::Smoothing::NONE
                                     && ( old.smoothing != aSettings.smoothing
                                          || std::fabs( old.smoothingRadius - aSettings.smoothingRadius ) > 1e-9 );
    const bool anyFillChanged = gapChanged || widthChanged || islandsChanged || islandAreaChanged || hatchChanged
                                || hatchThickChanged || hatchGapChanged || hatchAngleChanged || smoothChanged
                                || smoothRadiusChanged;

    if( anyFillChanged )
    {
        if( N fillNode = tree.root.find( "fill" ) )
        {
            const Indent fIndent = listIndent( tree.body, fillNode, subChildWs, zIndent.unit );
            std::string  added;

            auto setFillTok = [&]( const char* aKey, const std::string& aVal )
            {
                const std::string tok = std::string( "(" ) + aKey + " " + aVal + ")";

                if( N existing = fillNode.find( aKey ) )
                    patches.push_back( { existing.begin(), existing.end(), tok } );
                else
                    added += fIndent.child + tok;
            };

            auto delFillTok = [&]( const char* aKey )
            {
                if( N existing = fillNode.find( aKey ) )
                    removeNode( fillNode, existing, patches );
            };

            if( hatchChanged )
            {
                if( aSettings.hatch )
                    setFillTok( "mode", "hatch" );
                else
                {
                    delFillTok( "mode" );
                    delFillTok( "hatch_thickness" );
                    delFillTok( "hatch_gap" );
                    delFillTok( "hatch_orientation" );
                }
            }

            if( gapChanged )
                setFillTok( "thermal_gap", FormatNumber( aSettings.thermalGap ) );

            if( widthChanged )
                setFillTok( "thermal_bridge_width", FormatNumber( aSettings.thermalWidth ) );

            if( smoothChanged )
            {
                if( aSettings.smoothing == Zone::Smoothing::NONE )
                {
                    delFillTok( "smoothing" );
                    delFillTok( "radius" );
                }
                else
                {
                    setFillTok( "smoothing", aSettings.smoothing == Zone::Smoothing::CHAMFER ? "chamfer" : "fillet" );
                }
            }

            if( smoothRadiusChanged )
                setFillTok( "radius", FormatNumber( aSettings.smoothingRadius ) );

            if( islandsChanged )
            {
                if( aSettings.islands == Zone::Islands::ALWAYS )
                {
                    delFillTok( "island_removal_mode" );
                    delFillTok( "island_area_min" );
                }
                else if( aSettings.islands == Zone::Islands::NEVER )
                {
                    setFillTok( "island_removal_mode", "1" );
                    delFillTok( "island_area_min" );
                }
                else
                {
                    setFillTok( "island_removal_mode", "2" );
                }
            }

            if( islandAreaChanged )
                setFillTok( "island_area_min", FormatNumber( aSettings.islandAreaMin ) );

            if( hatchThickChanged )
                setFillTok( "hatch_thickness", FormatNumber( aSettings.hatchThickness ) );

            if( hatchGapChanged )
                setFillTok( "hatch_gap", FormatNumber( aSettings.hatchGap ) );

            if( hatchAngleChanged )
                setFillTok( "hatch_orientation", FormatNumber( aSettings.hatchAngle ) );

            if( !added.empty() )
            {
                const N endNode = lastChild( fillNode );
                patches.push_back( { endNode.end(), endNode.end(), added } );
            }
        }
        else
        {
            N anchor = findAnchor( tree.root,
                                   { "filled_areas_thickness", "min_thickness", "connect_pads", "priority", "hatch" } );
            patches.push_back( { anchor.end(), anchor.end(),
                                 zIndent.child + formatZoneFill( aSettings, subChildWs, subCloseWs ) } );
        }
    }

    if( netChanged || layersChanged )
        clearZoneFills( tree.root, patches );

    if( patches.empty() )
    {
        aError = Tr( "Nothing to change" );
        return false;
    }

    t.doc.Begin( Tr( "Zone properties" ) );
    t.doc.Replace( di, applyPatches( tree.body, patches ) );
    t.doc.Commit();
    return true;
}


bool SetZoneOutline( EditTarget& t, int aZone, const Path& aOutline, std::string& aError )
{
    if( !validateZoneOutline( aOutline, aError ) )
        return false;

    const int di = editableZone( t, aZone, aError );

    if( di < 0 )
        return false;

    ItemTree tree( t.doc.Item( (size_t) di ).body );

    if( isLocked( tree.root ) )
    {
        aError = Tr( "The item is locked. You can unlock it in KiCad." );
        return false;
    }

    N poly = tree.root.find( "polygon" );
    N pts = poly ? poly.find( "pts" ) : N();

    if( !pts )
    {
        aError = Tr( "Zone outline not found" );
        return false;
    }

    const size_t nl = tree.body.find( '\n', pts.begin() );
    std::string  pointWs = " ";
    std::string  closeWs;

    if( nl != std::string::npos && nl < pts.end() )
    {
        const std::string ptsWs = whitespaceBefore( tree.body, poly.first(), pts );
        const size_t      line = ptsWs.rfind( '\n' );
        closeWs = line != std::string::npos ? ptsWs.substr( line ) : "\n\t\t\t";
        const std::string unit = closeWs.find( '\t' ) != std::string::npos ? "\t" : "  ";
        pointWs = closeWs + unit;
    }

    std::vector<Patch> patches;
    patches.push_back( { pts.begin(), pts.end(), formatZonePts( aOutline, pointWs, closeWs ) } );
    clearZoneFills( tree.root, patches );

    t.doc.Begin( Tr( "Edit zone outline" ) );
    t.doc.Replace( di, applyPatches( tree.body, patches ) );
    t.doc.Commit();
    return true;
}


namespace
{

constexpr int kClipNone = 0;
constexpr int kClipBoard = 1;
constexpr int kClipFootprint = 2;
constexpr int kClipSchematic = 3;

std::string normalizeNewlines( const std::string& aText, const std::string& aNewline )
{
    if( aNewline == "\n" && aText.find( '\r' ) == std::string::npos )
        return aText;

    std::string out;
    out.reserve( aText.size() + aText.size() / 32 );

    for( size_t i = 0; i < aText.size(); ++i )
    {
        if( aText[i] == '\r' )
        {
            out += aNewline;

            if( i + 1 < aText.size() && aText[i + 1] == '\n' )
                ++i;
        }
        else if( aText[i] == '\n' )
        {
            out += aNewline;
        }
        else
        {
            out += aText[i];
        }
    }

    return out;
}

std::string docNewline( const Document& aDoc )
{
    return aDoc.LastItemWhitespace().find( '\r' ) != std::string::npos ? "\r\n" : "\n";
}

void removeChildWithWs( const ItemTree& aTree, N aChild, std::vector<Patch>& aPatches )
{
    size_t a = aChild.begin();

    while( a > 0 && ( aTree.body[a - 1] == ' ' || aTree.body[a - 1] == '\t' || aTree.body[a - 1] == '\n'
                      || aTree.body[a - 1] == '\r' ) )
        --a;

    aPatches.push_back( { a, aChild.end(), std::string() } );
}

/// Shift every board-frame coordinate of a top-level item by (aDx, aDy).
void shiftItemTree( const ItemTree& aTree, int aVersion, double aDx, double aDy, bool aInsertMissingAt,
                    std::vector<Patch>& aPatches )
{
    std::string_view head = aTree.root.head();
    auto             shift = [&]( const Pt& p ) { return Pt( p.x + aDx, p.y + aDy ); };

    if( head == "footprint" || head == "module" )
    {
        N at = aTree.root.find( "at" );
        N tr = aTree.root.find( "transform" );

        if( at )
        {
            Pt np( at.num( 0 ) + aDx, at.num( 1 ) + aDy );
            aPatches.push_back( rewriteAt( aTree, at, &np, nullptr ) );
        }
        else if( aInsertMissingAt && !tr )
        {
            N           layer = aTree.root.find( "layer" );
            N           anchor = layer ? layer : ( aTree.root.arg( 0 ) ? aTree.root.arg( 0 ) : aTree.root.first() );
            std::string ind = childIndentOf( aTree, aTree.root );
            aPatches.push_back( { anchor.end(), anchor.end(),
                                  ind + "(at " + FormatNumber( aDx ) + " " + FormatNumber( aDy ) + ")" } );
        }

        if( tr )
        {
            if( N tl = tr.find( "translate" ) )
            {
                aPatches.push_back( { tl.begin(), tl.end(),
                                      "(translate " + FormatNumber( tl.num( 0 ) + aDx ) + " "
                                              + FormatNumber( tl.num( 1 ) + aDy ) + ")" } );
            }
        }

        // Pre-KiCad 11 files store footprint zones and dimensions in board coordinates.
        if( aVersion < FIRST_FP_AFFINE_TRANSFORM )
        {
            aTree.root.each( "zone", [&]( N z ) { mapPoints( aTree, z, shift, 0.0, aPatches ); } );
            aTree.root.each( "dimension", [&]( N d ) { mapPoints( aTree, d, shift, 0.0, aPatches ); } );
        }
    }
    else
    {
        mapPoints( aTree, aTree.root, shift, 0.0, aPatches );
    }
}

void collectNetCodes( N aNode, std::set<int>& aCodes )
{
    for( N c = aNode.first(); c; c = c.next() )
    {
        if( !c.isList() )
            continue;

        if( c.head() == "net" )
        {
            N a0 = c.arg( 0 );

            if( a0 && a0.isNumber() )
            {
                int code = c.integer( 0, 0 );

                if( code > 0 )
                    aCodes.insert( code );
            }
        }
        else
        {
            collectNetCodes( c, aCodes );
        }
    }
}

bool isPasteableBoardItem( std::string_view aHead )
{
    return aHead == "footprint" || aHead == "module" || aHead == "segment" || aHead == "arc" || aHead == "via"
           || aHead == "zone" || aHead == "gr_line" || aHead == "gr_rect" || aHead == "gr_circle" || aHead == "gr_arc"
           || aHead == "gr_poly" || aHead == "gr_curve" || aHead == "gr_bbox" || aHead == "gr_vector"
           || aHead == "gr_text" || aHead == "gr_text_box" || aHead == "dimension" || aHead == "target"
           || aHead == "image" || aHead == "table" || aHead == "group";
}

bool isFootprintSubItemWithId( N aChild )
{
    std::string_view h = aChild.head();

    if( h == "property" )
        return (bool) aChild.find( "layer" ) || (bool) aChild.find( "at" );

    return h == "fp_text" || h == "fp_text_box" || h == "fp_line" || h == "fp_arc" || h == "fp_rect"
           || h == "fp_circle" || h == "fp_poly" || h == "fp_curve" || h == "pad" || h == "zone"
           || h == "dimension" || h == "group";
}

/// Resolve the net name referenced by a "(net ...)" node of aOwner.
std::string resolveNetName( N aOwner, N aNetNode, const std::unordered_map<int, std::string>& aClipNets )
{
    if( aNetNode )
    {
        N a0 = aNetNode.arg( 0 );

        if( !a0 )
            return {};

        if( !a0.isNumber() )
            return std::string( a0.text() );

        if( N a1 = aNetNode.arg( 1 ) )
            return std::string( a1.text() );

        int code = aNetNode.integer( 0, 0 );

        if( code <= 0 )
            return {};

        auto it = aClipNets.find( code );

        if( it != aClipNets.end() )
            return it->second;
    }

    if( aOwner.head() == "zone" )
    {
        if( N nn = aOwner.find( "net_name" ); nn && nn.arg( 0 ) )
            return std::string( nn.str( 0 ) );
    }

    return {};
}

void collectItemNetNames( N aItem, const std::unordered_map<int, std::string>& aClipNets,
                          std::vector<std::string>& aOrder, std::set<std::string>& aSeen )
{
    auto add = [&]( const std::string& name )
    {
        if( !name.empty() && aSeen.insert( name ).second )
            aOrder.push_back( name );
    };

    std::string_view h = aItem.head();

    if( h == "footprint" || h == "module" )
    {
        for( N c = aItem.arg( 1 ); c; c = c.next() )
        {
            if( !c.isList() )
                continue;

            if( c.head() == "pad" || c.head() == "zone" )
            {
                N net = c.find( "net" );

                if( net || c.head() == "zone" )
                    add( resolveNetName( c, net, aClipNets ) );
            }
        }
    }
    else
    {
        N net = aItem.find( "net" );

        if( net || h == "zone" )
            add( resolveNetName( aItem, net, aClipNets ) );
    }
}

/// Check that a layer name or wildcard exists on aBoard and return its file name on aBoard.
bool mapLayerForTarget( const Board& aBoard, const std::unordered_map<std::string, std::string>& aClipLayers,
                        const std::string& aName, std::string& aMapped, std::string& aError )
{
    auto        cit = aClipLayers.find( aName );
    std::string canon = cit != aClipLayers.end() ? cit->second : aName;

    if( canon == "*.Cu" )
    {
        if( aBoard.copperStack.empty() )
        {
            aError = TrF( "The board does not have layer {0}", { canon } );
            return false;
        }

        aMapped = canon;
        return true;
    }

    if( canon == "F&B.Cu" )
    {
        if( !aBoard.layerByName.count( "F.Cu" ) || !aBoard.layerByName.count( "B.Cu" ) )
        {
            aError = TrF( "The board does not have layer {0}", { canon } );
            return false;
        }

        aMapped = canon;
        return true;
    }

    if( canon.size() > 2 && ( canon.compare( 0, 2, "*." ) == 0 || canon.compare( 0, 4, "F&B." ) == 0 ) )
    {
        std::string suffix = canon.substr( canon[0] == '*' ? 2 : 4 );

        if( !aBoard.layerByName.count( "F." + suffix ) && !aBoard.layerByName.count( "B." + suffix ) )
        {
            aError = TrF( "The board does not have layer {0}", { canon } );
            return false;
        }

        aMapped = canon;
        return true;
    }

    auto it = aBoard.layerByName.find( canon );

    if( it == aBoard.layerByName.end() )
    {
        aError = TrF( "The board does not have layer {0}", { canon } );
        return false;
    }

    const Layer& L = aBoard.layers[(size_t) it->second];
    aMapped = L.fileName.empty() ? L.canonical : L.fileName;
    return true;
}

/// Validate every layer reference inside aNode and patch names if the target board aliases them.
bool validateAndPatchLayers( const Board& aBoard, const ItemStyle& aStyle,
                             const std::unordered_map<std::string, std::string>& aClipLayers, const ItemTree& aTree,
                             N aNode, bool aInPadstack, std::vector<Patch>& aPatches, std::string& aError )
{
    for( N c = aNode.first(); c; c = c.next() )
    {
        if( !c.isList() )
            continue;

        std::string_view h = c.head();

        if( h == "layer" )
        {
            N a0 = c.arg( 0 );

            if( a0 && a0.isAtom() )
            {
                std::string raw( a0.text() );

                if( !( aInPadstack && ( raw == "front" || raw == "inner" || raw == "back" ) ) )
                {
                    std::string mapped;

                    if( !mapLayerForTarget( aBoard, aClipLayers, raw, mapped, aError ) )
                        return false;

                    if( mapped != raw )
                    {
                        std::string tok = ( aStyle.quoteLayers || a0.isString() || needsQuotes( mapped ) )
                                                  ? QuoteString( mapped )
                                                  : mapped;
                        aPatches.push_back( { a0.begin(), a0.end(), tok } );
                    }
                }
            }

            if( aInPadstack )
            {
                if( !validateAndPatchLayers( aBoard, aStyle, aClipLayers, aTree, c, true, aPatches, aError ) )
                    return false;
            }
        }
        else if( h == "layers" )
        {
            for( N a = c.arg( 0 ); a; a = a.next() )
            {
                if( !a.isAtom() )
                    continue;

                std::string raw( a.text() );
                std::string mapped;

                if( !mapLayerForTarget( aBoard, aClipLayers, raw, mapped, aError ) )
                    return false;

                if( mapped != raw )
                {
                    std::string tok = ( aStyle.quoteLayers || a.isString() || needsQuotes( mapped ) )
                                              ? QuoteString( mapped )
                                              : mapped;
                    aPatches.push_back( { a.begin(), a.end(), tok } );
                }
            }
        }
        else if( h == "zone_layer_connections" )
        {
            // Cached zone fill connections: drop layers the target board lacks instead of failing.
            std::vector<std::string> kept;
            bool                     changed = false;

            for( N a = c.arg( 0 ); a; a = a.next() )
            {
                if( !a.isAtom() )
                    continue;

                std::string raw( a.text() );
                std::string mapped, ignored;

                if( mapLayerForTarget( aBoard, aClipLayers, raw, mapped, ignored ) )
                {
                    kept.push_back( mapped );

                    if( mapped != raw )
                        changed = true;
                }
                else
                {
                    changed = true;
                }
            }

            if( changed )
            {
                if( kept.empty() )
                {
                    removeChildWithWs( aTree, c, aPatches );
                }
                else
                {
                    std::string rep = "(zone_layer_connections";

                    for( const std::string& l : kept )
                        rep += " " + QuoteString( l );

                    rep += ")";
                    aPatches.push_back( { c.begin(), c.end(), rep } );
                }
            }
        }
        else
        {
            if( !validateAndPatchLayers( aBoard, aStyle, aClipLayers, aTree, c, aInPadstack || h == "padstack",
                                         aPatches, aError ) )
                return false;
        }
    }

    return true;
}

std::string formatIdNode( const ItemStyle& aStyle, const std::string& aUuid )
{
    if( aStyle.uuid )
        return "(uuid " + QuoteString( aUuid ) + ")";

    return "(tstamp " + aUuid + ")";
}

/// Regenerate every "(uuid ...)" and "(tstamp ...)" inside aNode, recording old -> new.
void regenerateUuidsRec( N aNode, const ItemStyle& aStyle,
                         std::unordered_map<std::string, std::string>& aOldToNew, std::vector<Patch>& aPatches )
{
    for( N c = aNode.first(); c; c = c.next() )
    {
        if( !c.isList() )
            continue;

        std::string_view h = c.head();

        if( h == "uuid" || h == "tstamp" )
        {
            std::string oldId( c.str( 0 ) );
            std::string fresh = newUuid();

            if( !oldId.empty() )
                aOldToNew[oldId] = fresh;

            aPatches.push_back( { c.begin(), c.end(), formatIdNode( aStyle, fresh ) } );
        }
        else
        {
            regenerateUuidsRec( c, aStyle, aOldToNew, aPatches );
        }
    }
}

/// Insert a fresh UUID on aNode if it has none and the target version uses UUIDs/tstamps.
void ensureOwnUuid( const ItemTree& aTree, N aNode, const ItemStyle& aStyle, std::vector<Patch>& aPatches )
{
    if( !aStyle.uuid && !aStyle.tstamp )
        return;

    if( aNode.find( "uuid" ) || aNode.find( "tstamp" ) )
        return;

    N last;

    for( N c = aNode.first(); c; c = c.next() )
        last = c;

    if( !last )
        return;

    std::string ind = childIndentOf( aTree, aNode );
    aPatches.push_back( { last.end(), last.end(), ind + formatIdNode( aStyle, newUuid() ) } );
}

/// Rewrite "(net ...)" (and "(net_name ...)" on zones) of aOwner to match the target board.
void rewriteOwnerNet( const ItemTree& aTree, N aOwner, int aTargetVersion, const ItemStyle& aStyle,
                      const std::unordered_map<int, std::string>& aClipNets,
                      const std::unordered_map<std::string, int>& aCodeOf, std::vector<Patch>& aPatches )
{
    const bool isPad = aOwner.head() == "pad";
    const bool isZone = aOwner.head() == "zone";
    N          netNode = aOwner.find( "net" );
    N          netNameNode = isZone ? aOwner.find( "net_name" ) : N();

    if( !netNode && !netNameNode )
        return;

    std::string netName = resolveNetName( aOwner, netNode, aClipNets );

    if( aStyle.netNames )
    {
        std::string want = "(net " + QuoteString( netName ) + ")";

        if( netNode )
        {
            if( aTree.body.compare( netNode.begin(), netNode.end() - netNode.begin(), want ) != 0 )
                aPatches.push_back( { netNode.begin(), netNode.end(), want } );

            if( netNameNode )
                removeChildWithWs( aTree, netNameNode, aPatches );
        }
        else if( netNameNode )
        {
            aPatches.push_back( { netNameNode.begin(), netNameNode.end(), want } );
        }
    }
    else
    {
        int code = 0;

        if( !netName.empty() )
        {
            auto it = aCodeOf.find( netName );

            if( it != aCodeOf.end() )
                code = it->second;
        }

        std::string qName = ( aTargetVersion >= 20200000 || needsQuotes( netName ) ) ? QuoteString( netName ) : netName;

        if( isPad )
        {
            std::string want = "(net " + std::to_string( code ) + " " + qName + ")";

            if( aTree.body.compare( netNode.begin(), netNode.end() - netNode.begin(), want ) != 0 )
                aPatches.push_back( { netNode.begin(), netNode.end(), want } );
        }
        else if( isZone )
        {
            std::string wantNet = "(net " + std::to_string( code ) + ")";
            std::string wantName = "(net_name " + qName + ")";

            if( netNode )
            {
                if( netNameNode )
                {
                    if( aTree.body.compare( netNode.begin(), netNode.end() - netNode.begin(), wantNet ) != 0 )
                        aPatches.push_back( { netNode.begin(), netNode.end(), wantNet } );

                    if( aTree.body.compare( netNameNode.begin(), netNameNode.end() - netNameNode.begin(), wantName )
                        != 0 )
                        aPatches.push_back( { netNameNode.begin(), netNameNode.end(), wantName } );
                }
                else
                {
                    std::string ind = childIndentOf( aTree, aOwner );
                    aPatches.push_back( { netNode.begin(), netNode.end(), wantNet + ind + wantName } );
                }
            }
            else if( netNameNode )
            {
                std::string ind = childIndentOf( aTree, aOwner );
                aPatches.push_back( { netNameNode.begin(), netNameNode.end(), wantNet + ind + wantName } );
            }
        }
        else if( netNode )
        {
            std::string want = "(net " + std::to_string( code ) + ")";

            if( aTree.body.compare( netNode.begin(), netNode.end() - netNode.begin(), want ) != 0 )
                aPatches.push_back( { netNode.begin(), netNode.end(), want } );
        }
    }
}

void remapGroupMembersRec( N aNode, const std::unordered_map<std::string, std::string>& aOldToNew,
                           std::vector<Patch>& aPatches )
{
    for( N c = aNode.first(); c; c = c.next() )
    {
        if( !c.isList() )
            continue;

        if( c.head() == "members" )
        {
            for( N m = c.arg( 0 ); m; m = m.next() )
            {
                if( !m.isAtom() )
                    continue;

                auto it = aOldToNew.find( std::string( m.text() ) );

                if( it != aOldToNew.end() )
                    aPatches.push_back( { m.begin(), m.end(), m.isString() ? QuoteString( it->second ) : it->second } );
            }
        }
        else
        {
            remapGroupMembersRec( c, aOldToNew, aPatches );
        }
    }
}

void parseClipLayers( N aLayersNode, int aClipVersion, std::unordered_map<std::string, std::string>& aOut )
{
    // Legacy KiCad 4/5 files may give copper layers custom file names.
    static const char* legacyIds[] = {
        "F.Cu",    "In1.Cu",  "In2.Cu",  "In3.Cu",  "In4.Cu",  "In5.Cu",  "In6.Cu",  "In7.Cu",  "In8.Cu",  "In9.Cu",
        "In10.Cu", "In11.Cu", "In12.Cu", "In13.Cu", "In14.Cu", "In15.Cu", "In16.Cu", "In17.Cu", "In18.Cu", "In19.Cu",
        "In20.Cu", "In21.Cu", "In22.Cu", "In23.Cu", "In24.Cu", "In25.Cu", "In26.Cu", "In27.Cu", "In28.Cu", "In29.Cu",
        "In30.Cu", "B.Cu",    "B.Adhes", "F.Adhes", "B.Paste", "F.Paste", "B.SilkS", "F.SilkS", "B.Mask",  "F.Mask",
        "Dwgs.User", "Cmts.User", "Eco1.User", "Eco2.User", "Edge.Cuts", "Margin", "B.CrtYd", "F.CrtYd", "B.Fab",
        "F.Fab",
    };

    for( N c = aLayersNode.arg( 0 ); c; c = c.next() )
    {
        if( !c.isList() || c.size() < 2 )
            continue;

        int         id = (int) LimitNumber( ParseNumber( c.child( 0 ).text(), -1 ) );
        std::string name( c.child( 1 ).text() );
        Layer       L;

        if( DescribeLayer( name, L ) )
        {
            aOut[name] = L.canonical;
        }
        else if( aClipVersion < 20240401 && id >= 0 && id < (int) ( sizeof( legacyIds ) / sizeof( legacyIds[0] ) ) )
        {
            aOut[name] = legacyIds[id];
        }
    }
}

} // anonymous namespace


int ClipboardKind( const char* aText, size_t aLength )
{
    if( !aText || aLength == 0 )
        return kClipNone;

    size_t i = 0;

    if( aLength >= 3 && (unsigned char) aText[0] == 0xEF && (unsigned char) aText[1] == 0xBB
        && (unsigned char) aText[2] == 0xBF )
        i = 3;

    while( i < aLength && std::isspace( (unsigned char) aText[i] ) )
        ++i;

    if( i >= aLength || aText[i] != '(' )
        return kClipNone;

    ++i;

    while( i < aLength && std::isspace( (unsigned char) aText[i] ) )
        ++i;

    size_t start = i;

    while( i < aLength && !std::isspace( (unsigned char) aText[i] ) && aText[i] != '(' && aText[i] != ')' )
        ++i;

    if( i == start )
        return kClipNone;

    std::string_view head( aText + start, i - start );

    if( head == "kicad_pcb" )
        return kClipBoard;

    if( head == "footprint" || head == "module" )
        return kClipFootprint;

    if( head == "kicad_sch" || head == "lib_symbols" || head == "symbol" || head == "wire" || head == "bus"
        || head == "bus_entry" || head == "junction" || head == "no_connect" || head == "label"
        || head == "global_label" || head == "hierarchical_label" || head == "directive_label" || head == "sheet"
        || head == "rule_area" || head == "netclass_flag" || head == "bus_alias" || head == "text"
        || head == "text_box" || head == "polyline" || head == "rectangle" || head == "circle" || head == "arc"
        || head == "bezier" || head == "image" || head == "table" || head == "group" )
        return kClipSchematic;

    return kClipNone;
}


bool CopyItems( const EditTarget& t, const ItemList& aItems, double aX, double aY, std::string& aOut,
                std::string& aError )
{
    std::vector<GroupMember> members;

    if( !groupMembers( t, aItems, members, aError, /*aSkipLocked=*/false ) )
        return false;

    // Order copied items by their order in the file for deterministic output.
    std::vector<int> live = t.doc.LiveItems();
    std::vector<int> orderOf( t.doc.ItemCount(), -1 );

    for( size_t pos = 0; pos < live.size(); ++pos )
        orderOf[(size_t) live[pos]] = (int) pos;

    std::sort( members.begin(), members.end(),
               [&]( const GroupMember& a, const GroupMember& b )
               { return orderOf[(size_t) a.doc] < orderOf[(size_t) b.doc]; } );

    const int                ver = t.board.version > 0 ? t.board.version : 20260206;
    std::vector<std::string> bodies;
    bodies.reserve( members.size() );
    std::set<int> usedNetCodes;

    for( const GroupMember& m : members )
    {
        ItemTree           tree( t.doc.Item( (size_t) m.doc ).body );
        std::vector<Patch> patches;
        shiftItemTree( tree, t.board.version, -aX, -aY, false, patches );

        if( t.board.netTable )
            collectNetCodes( tree.root, usedNetCodes );

        bodies.push_back( normalizeNewlines( applyPatches( tree.body, patches ), "\n" ) );
    }

    std::string out = "(kicad_pcb\n\t(version " + std::to_string( ver )
                      + ")\n\t(generator \"pcbnew\")\n\t(generator_version \"10.0\")\n";

    // Include the layer table when the board has more than 2 copper layers (so wildcards like
    // "*.Cu" on zones keep every inner copper layer when loaded standalone) or non-canonical names.
    bool needLayerTable = t.board.copperStack.size() > 2;

    for( const Layer& L : t.board.layers )
    {
        if( !L.fileName.empty() && L.fileName != L.canonical )
        {
            needLayerTable = true;
            break;
        }
    }

    if( needLayerTable )
    {
        for( int idx : live )
        {
            const std::string& body = t.doc.Item( (size_t) idx ).body;

            if( body.size() >= 8 && body.compare( 0, 7, "(layers" ) == 0 && std::isspace( (unsigned char) body[7] ) )
            {
                out += "\t" + normalizeNewlines( body, "\n" ) + "\n";
                break;
            }
        }
    }

    if( t.board.netTable )
    {
        out += "\t(net 0 \"\")\n";

        for( int code : usedNetCodes )
        {
            auto it = t.board.netByNumber.find( code );

            if( it == t.board.netByNumber.end() || it->second < 0 || it->second >= (int) t.board.nets.size() )
                continue;

            const std::string& name = t.board.nets[(size_t) it->second];
            std::string        q = ( ver >= 20200000 || needsQuotes( name ) ) ? QuoteString( name ) : name;
            out += "\t(net " + std::to_string( code ) + " " + q + ")\n";
        }
    }

    for( const std::string& body : bodies )
        out += "\t" + body + "\n";

    out += ")\n";
    aOut = std::move( out );
    return true;
}


int PasteItems( EditTarget& t, const char* aText, size_t aLength, double aX, double aY, int* aFirst,
                std::string& aError )
{
    const int kind = ClipboardKind( aText, aLength );

    if( kind != kClipBoard && kind != kClipFootprint )
    {
        aError = Tr( "Clipboard does not contain board items" );
        return 0;
    }

    // Skip optional UTF-8 BOM before handing to SReader.
    if( aLength >= 3 && (unsigned char) aText[0] == 0xEF && (unsigned char) aText[1] == 0xBB
        && (unsigned char) aText[2] == 0xBF )
    {
        aText += 3;
        aLength -= 3;
    }

    int                                          clipVersion = 20260206;
    std::unordered_map<int, std::string>         clipNets;
    std::unordered_map<std::string, std::string> clipLayers;
    std::vector<std::string>                     rawItems;
    const bool                                   fromFootprint = ( kind == kClipFootprint );

    try
    {
        if( kind == kClipBoard )
        {
            SReader r( aText, aLength );
            r.OpenRoot();
            size_t start = 0, end = 0;

            while( r.SkipTopLevel( start, end ) )
            {
                std::string body( aText + start, end - start );
                ItemTree    tree( body );

                if( !tree.root || !tree.root.isList() )
                    continue;

                std::string_view h = tree.root.head();

                if( h == "version" )
                {
                    clipVersion = tree.root.integer( 0, clipVersion );
                }
                else if( h == "net" )
                {
                    if( tree.root.arg( 0 ) && tree.root.arg( 0 ).isNumber() )
                        clipNets[tree.root.integer( 0 )] = std::string( tree.root.str( 1 ) );
                }
                else if( h == "layers" )
                {
                    parseClipLayers( tree.root, clipVersion, clipLayers );
                }
                else if( isPasteableBoardItem( h ) )
                {
                    rawItems.push_back( std::move( body ) );
                }
            }
        }
        else
        {
            SPool   pool;
            SReader r( aText, aLength );
            N       root = r.ParseAll( pool );

            if( !root || !root.isList() || ( root.head() != "footprint" && root.head() != "module" ) )
            {
                aError = Tr( "Clipboard does not contain board items" );
                return 0;
            }

            if( N v = root.find( "version" ) )
                clipVersion = v.integer( 0, clipVersion );

            rawItems.emplace_back( aText + root.begin(), root.end() - root.begin() );
        }
    }
    catch( const ParseError& e )
    {
        aError = TrF( "Could not read clipboard: {0}", { e.what() } );
        return 0;
    }

    if( rawItems.empty() )
    {
        aError = Tr( "Clipboard does not contain board items" );
        return 0;
    }

    const ItemStyle targetStyle = styleOf( t.board );
    const int       targetVer = t.board.version > 0 ? t.board.version : 20260206;

    // Collect target board net codes when the target file uses a top-level net table.
    std::unordered_map<std::string, int> codeOf;
    codeOf[""] = 0;
    int         lastNetDecl = -1;
    int         maxCode = 0;
    std::string netWs;

    if( !targetStyle.netNames )
    {
        for( size_t n = 1; n < t.board.nets.size(); ++n )
        {
            if( n < t.board.netCode.size() && t.board.netCode[n] >= 0 )
            {
                codeOf[t.board.nets[n]] = t.board.netCode[n];
                maxCode = std::max( maxCode, t.board.netCode[n] );
            }
        }

        for( int idx : t.doc.LiveItems() )
        {
            const std::string& body = t.doc.Item( (size_t) idx ).body;

            if( body.size() < 6 || body.compare( 0, 4, "(net" ) != 0 || !std::isspace( (unsigned char) body[4] ) )
                continue;

            ItemTree tree( body );
            int      c = tree.root.integer( 0, -1 );

            if( c >= 0 )
            {
                codeOf[std::string( tree.root.str( 1 ) )] = c;
                maxCode = std::max( maxCode, c );
                lastNetDecl = idx;
                netWs = t.doc.Item( (size_t) idx ).ws;
            }
        }
    }

    // First pass: validate layers and collect referenced net names before modifying anything.
    std::vector<std::string> referencedNets;
    std::set<std::string>    seenNets;

    for( const std::string& raw : rawItems )
    {
        ItemTree           tree( raw );
        std::vector<Patch> dummy;

        if( !validateAndPatchLayers( t.board, targetStyle, clipLayers, tree, tree.root, false, dummy, aError ) )
            return 0;

        collectItemNetNames( tree.root, clipNets, referencedNets, seenNets );
    }

    std::vector<std::pair<int, std::string>> addedNets;

    if( !targetStyle.netNames )
    {
        for( const std::string& name : referencedNets )
        {
            if( !codeOf.count( name ) )
            {
                int code = ++maxCode;
                codeOf[name] = code;
                addedNets.emplace_back( code, name );
            }
        }
    }

    // Second pass: shift coordinates, regenerate UUIDs, rewrite nets and layers.
    std::unordered_map<std::string, std::string> oldToNewUuid;
    std::vector<std::string>                     rewritten;
    rewritten.reserve( rawItems.size() );

    for( const std::string& raw : rawItems )
    {
        ItemTree           tree( raw );
        std::vector<Patch> patches;
        std::string_view   head = tree.root.head();
        const bool         isFp = ( head == "footprint" || head == "module" );

        if( isFp )
        {
            if( head == "module" && targetVer >= 20200000 )
            {
                N h = tree.root.first();
                patches.push_back( { h.begin(), h.end(), "footprint" } );
            }

            // Library footprint header tokens do not belong inside a board's footprint item.
            for( N c = tree.root.arg( 1 ); c; c = c.next() )
            {
                if( !c.isList() )
                    continue;

                std::string_view ch = c.head();

                if( ch == "version" || ch == "generator" || ch == "generator_version" )
                    removeChildWithWs( tree, c, patches );
            }
        }

        if( !validateAndPatchLayers( t.board, targetStyle, clipLayers, tree, tree.root, false, patches, aError ) )
            return 0;

        shiftItemTree( tree, clipVersion, aX, aY, fromFootprint, patches );
        regenerateUuidsRec( tree.root, targetStyle, oldToNewUuid, patches );
        ensureOwnUuid( tree, tree.root, targetStyle, patches );

        if( isFp )
        {
            for( N c = tree.root.arg( 1 ); c; c = c.next() )
            {
                if( !c.isList() )
                    continue;

                if( isFootprintSubItemWithId( c ) )
                    ensureOwnUuid( tree, c, targetStyle, patches );

                if( c.head() == "pad" || c.head() == "zone" )
                    rewriteOwnerNet( tree, c, targetVer, targetStyle, clipNets, codeOf, patches );

                if( c.head() == "zone" && targetStyle.filledAreasThickness && clipVersion >= 20250210
                    && !c.find( "filled_areas_thickness" ) )
                {
                    N anchor = c.find( "min_thickness" );

                    if( !anchor )
                        anchor = c.find( "hatch" );

                    if( !anchor )
                        anchor = c.find( "layer" );

                    if( !anchor )
                        anchor = c.find( "layers" );

                    if( anchor )
                        patches.push_back( { anchor.end(), anchor.end(),
                                             childIndentOf( tree, c ) + "(filled_areas_thickness no)" } );
                }
            }
        }
        else
        {
            rewriteOwnerNet( tree, tree.root, targetVer, targetStyle, clipNets, codeOf, patches );

            if( head == "zone" && targetStyle.filledAreasThickness && clipVersion >= 20250210
                && !tree.root.find( "filled_areas_thickness" ) )
            {
                N anchor = tree.root.find( "min_thickness" );

                if( !anchor )
                    anchor = tree.root.find( "hatch" );

                if( !anchor )
                    anchor = tree.root.find( "layer" );

                if( !anchor )
                    anchor = tree.root.find( "layers" );

                if( anchor )
                    patches.push_back( { anchor.end(), anchor.end(),
                                         childIndentOf( tree, tree.root ) + "(filled_areas_thickness no)" } );
            }
        }

        rewritten.push_back( applyPatches( tree.body, patches ) );
    }

    // Third pass: remap any "(members ...)" UUIDs in pasted groups, and adapt newlines/indent.
    const std::string nl = docNewline( t.doc );

    for( std::string& body : rewritten )
    {
        if( !oldToNewUuid.empty() && body.find( "members" ) != std::string::npos )
        {
            ItemTree           tree( body );
            std::vector<Patch> patches;
            remapGroupMembersRec( tree.root, oldToNewUuid, patches );

            if( !patches.empty() )
                body = applyPatches( tree.body, patches );
        }

        body = normalizeNewlines( body, nl );

        if( fromFootprint )
        {
            std::string indented;
            indented.reserve( body.size() + body.size() / 16 );

            for( size_t i = 0; i < body.size(); ++i )
            {
                indented += body[i];

                if( body[i] == '\n' )
                    indented += '\t';
            }

            body = std::move( indented );
        }
    }

    t.doc.Begin( Tr( "Paste" ) );

    if( !targetStyle.netNames && !addedNets.empty() )
    {
        int         anchor = lastNetDecl;
        std::string ws = netWs.empty() ? nl + "\t" : netWs;

        if( anchor < 0 )
        {
            // Target board has no net table yet: place declarations right after the board header.
            for( int idx : t.doc.LiveItems() )
            {
                const std::string& b = t.doc.Item( (size_t) idx ).body;

                if( b.compare( 0, 8, "(version" ) == 0 || b.compare( 0, 10, "(generator" ) == 0
                    || b.compare( 0, 8, "(general" ) == 0 || b.compare( 0, 6, "(paper" ) == 0
                    || b.compare( 0, 5, "(page" ) == 0 || b.compare( 0, 12, "(title_block" ) == 0
                    || b.compare( 0, 7, "(layers" ) == 0 || b.compare( 0, 6, "(setup" ) == 0 )
                    anchor = idx;
            }

            anchor = t.doc.InsertAfter( anchor, "(net 0 \"\")", ws );
        }

        for( const auto& [code, name] : addedNets )
        {
            std::string q = ( targetVer >= 20200000 || needsQuotes( name ) ) ? QuoteString( name ) : name;
            anchor = t.doc.InsertAfter( anchor, "(net " + std::to_string( code ) + " " + q + ")", ws );
        }
    }

    int firstIdx = -1;

    for( const std::string& body : rewritten )
    {
        int idx = t.doc.Append( body, nl + "\t" );

        if( firstIdx < 0 )
            firstIdx = idx;
    }

    t.doc.Commit();

    if( aFirst )
        *aFirst = firstIdx;

    return (int) rewritten.size();
}


// ---- texts and graphic shapes ----------------------------------------------------------------

namespace
{

constexpr int FIRST_STROKE = 20211229;    ///< KiCad 7: "(stroke (width w) (type t))", before "(width w)"
constexpr int FIRST_KNOCKOUT = 20220308;  ///< KiCad 7
constexpr int FIRST_FILL_BOOL = 20241229; ///< KiCad 9: "(fill yes|no)", before "(fill solid|none)"

/// A text or graphic shape in the file: a board item, or a child of a footprint.
struct DrawNode
{
    int                       item = -1; ///< document index of the board item or footprint
    std::unique_ptr<ItemTree> tree;
    N                         node;
};

/// Find the file node of a parsed text or shape.
bool openDrawing( const EditTarget& t, int aDocItem, int aDocChild, DrawNode& aOut, std::string& aError )
{
    aOut.item = docIndex( t, aDocItem );

    if( aOut.item < 0 )
    {
        aError = Tr( "Item not found in the file" );
        return false;
    }

    aOut.tree = std::make_unique<ItemTree>( t.doc.Item( (size_t) aOut.item ).body );
    aOut.node = aDocChild >= 0 ? aOut.tree->root.arg( (uint32_t) aDocChild ) : aOut.tree->root;

    if( !aOut.node || !aOut.node.isList() )
    {
        aError = Tr( "Item not found in the file" );
        return false;
    }

    return true;
}

/// Whether an item or its footprint may be changed; says why not.
bool drawingEditable( const EditTarget& t, const DrawNode& aNode, bool aInFootprint, std::string& aError )
{
    if( isLocked( aNode.tree->root ) || isLocked( aNode.node ) )
    {
        aError = Tr( "The item is locked. You can unlock it in KiCad." );
        return false;
    }

    if( aInFootprint && t.board.version >= FIRST_FP_AFFINE_TRANSFORM )
    {
        aError = Tr( "The texts and graphics of a footprint cannot be edited in this KiCad version's files yet" );
        return false;
    }

    return true;
}

/// The board layer a file calls aName, -1 if there is none.
int layerNamed( const Board& b, std::string_view aName )
{
    for( size_t i = 0; i < b.layers.size(); ++i )
    {
        if( aName == b.layers[i].canonical || ( !b.layers[i].fileName.empty() && aName == b.layers[i].fileName ) )
            return (int) i;
    }

    return -1;
}

bool validLayer( const Board& b, int aLayer )
{
    return aLayer >= 0 && aLayer < (int) b.layers.size();
}

/// A list node with other arguments, laid out as the node is (one per line, or all in a line).
std::string withArguments( const std::string& aBody, N aNode, const std::vector<std::string>& aArguments )
{
    auto blank = []( const std::string& s )
    { return s.find_first_not_of( " \t\r\n" ) == std::string::npos; };

    size_t      end = aNode.first().end();
    std::string sep, tail;

    for( N c = aNode.arg( 0 ); c; c = c.next() )
    {
        if( sep.empty() && c.isList() && c.begin() > end )
            sep = aBody.substr( end, c.begin() - end );

        end = c.end();
    }

    if( aNode.end() > end + 1 )
        tail = aBody.substr( end, aNode.end() - 1 - end );

    if( sep.empty() || !blank( sep ) )
        sep = " ";

    if( !blank( tail ) || sep.find( '\n' ) == std::string::npos )
        tail.clear();

    std::string out = "(" + std::string( aNode.head() );

    for( const std::string& a : aArguments )
        out += sep + a;

    return out + tail + ")";
}

/// A text's own string: "gr_text TEXT", "fp_text reference TEXT", "property NAME TEXT".
N textValue( N aNode )
{
    N v = aNode.arg( aNode.head() == "gr_text" ? 0 : 1 );

    if( v && v.isAtom() && !v.isString() && v.text() == "locked" ) // KiCad 5
        v = v.next();

    return v && v.isAtom() ? v : N();
}

bool isTextNode( N aNode )
{
    return aNode.head() == "gr_text" || aNode.head() == "fp_text" || aNode.head() == "property";
}

std::string lowerCase( std::string_view aText )
{
    std::string s( aText );

    for( char& c : s )
        c = (char) std::tolower( (unsigned char) c );

    return s;
}

TextRole textRole( N aNode )
{
    if( aNode.head() == "gr_text" )
        return TextRole::BOARD;

    const std::string name = lowerCase( aNode.str( 0 ) );

    if( name == "reference" )
        return TextRole::REFERENCE;

    if( name == "value" )
        return TextRole::VALUE;

    return aNode.head() == "property" ? TextRole::FIELD : TextRole::FOOTPRINT;
}

/// The stroke KiCad gives a text whose thickness is left to it.
double automaticThickness( const TextProps& p )
{
    return std::min( p.width, p.height ) / ( p.bold ? 5.0 : 8.0 );
}

bool sameNumber( double a, double b )
{
    return std::fabs( a - b ) < 5e-7; // what the file can tell apart
}

/// "left top mirror" as the arguments of "(justify ...)", empty for a centred text.
std::string justifyWords( const TextProps& p )
{
    std::string out;

    if( p.hAlign != HAlign::CENTER )
        out += p.hAlign == HAlign::LEFT ? " left" : " right";

    if( p.vAlign != VAlign::CENTER )
        out += p.vAlign == VAlign::TOP ? " top" : " bottom";

    if( p.mirror )
        out += " mirror";

    return out;
}

std::string sizeText( const TextProps& p )
{
    return "(size " + FormatNumber( p.height ) + " " + FormatNumber( p.width ) + ")";
}

/// An "(effects ...)" node with the font and alignment of aProps; everything else in it stays.
std::string effectsWith( const ItemTree& aTree, const ItemStyle& aStyle, N aEffects, const TextProps& aProps,
                         bool aThickness )
{
    auto raw = [&]( N c ) { return aTree.body.substr( c.begin(), c.end() - c.begin() ); };

    std::vector<std::string> font, late;
    const std::string        thickness = "(thickness " + FormatNumber( aProps.thickness ) + ")";
    N                        oldFont = aEffects.find( "font" );
    bool                     hasThickness = false;

    if( oldFont && oldFont.find( "face" ) )
        font.push_back( raw( oldFont.find( "face" ) ) );

    font.push_back( sizeText( aProps ) );

    for( N c = oldFont ? oldFont.arg( 0 ) : N(); c; c = c.next() )
    {
        const std::string_view k = c.isList() ? c.head() : c.text();

        if( k == "face" || k == "size" || k == "bold" || k == "italic" )
            continue;

        if( k == "line_spacing" )
            font.push_back( raw( c ) );
        else if( k == "thickness" )
            hasThickness = true;
        else
            late.push_back( raw( c ) );
    }

    if( hasThickness || aThickness )
        font.push_back( thickness );

    if( aProps.bold )
        font.push_back( aStyle.multiline ? "(bold yes)" : "bold" );

    if( aProps.italic )
        font.push_back( aStyle.multiline ? "(italic yes)" : "italic" );

    font.insert( font.end(), late.begin(), late.end() );

    std::vector<std::string> out;
    const std::string        words = justifyWords( aProps );

    if( oldFont )
    {
        out.push_back( withArguments( aTree.body, oldFont, font ) );
    }
    else
    {
        std::string f = "(font";

        for( const std::string& a : font )
            f += " " + a;

        out.push_back( f + ")" );
    }

    if( !words.empty() )
        out.push_back( "(justify" + words + ")" );

    for( N c = aEffects.arg( 0 ); c; c = c.next() )
    {
        if( !c.isList() || ( c.head() != "font" && c.head() != "justify" ) )
            out.push_back( raw( c ) );
    }

    return withArguments( aTree.body, aEffects, out );
}

/// Check what a dialog can get wrong in a text.
bool validText( const Board& b, const TextProps& p, std::string& aError )
{
    constexpr double maxSize = 250.0; // KiCad's limit

    if( p.text.find_first_not_of( " \t\r\n" ) == std::string::npos
        && ( p.role == TextRole::BOARD || p.role == TextRole::REFERENCE || p.role == TextRole::FOOTPRINT ) )
    {
        aError = Tr( "The text is empty" );
        return false;
    }

    if( !( p.width >= 0.001 && p.width <= maxSize && p.height >= 0.001 && p.height <= maxSize ) )
    {
        aError = Tr( "Invalid text size" );
        return false;
    }

    if( !( p.thickness >= 0.0 && p.thickness <= maxSize ) || !std::isfinite( p.angle ) )
    {
        aError = Tr( "Invalid width" );
        return false;
    }

    if( !validLayer( b, p.layer ) )
    {
        aError = Tr( "Invalid layer" );
        return false;
    }

    const LayerKind kind = b.layers[(size_t) p.layer].kind;

    if( kind == LayerKind::EDGE || kind == LayerKind::MARGIN )
    {
        aError = Tr( "Text cannot be on the board outline or margin layer" );
        return false;
    }

    if( p.knockout && b.version < FIRST_KNOCKOUT )
    {
        aError = Tr( "Knockout text needs a board saved by KiCad 7 or newer" );
        return false;
    }

    return true;
}

/// "(stroke (width w) (type default))", or "(width w)" in files older than KiCad 7.
std::string strokeText( const Board& b, const ItemStyle& st, double aWidth )
{
    const std::string width = "(width " + FormatNumber( aWidth ) + ")";

    if( b.version < FIRST_STROKE )
        return width;

    return st.multiline ? "(stroke\n\t\t\t" + width + "\n\t\t\t(type default)\n\t\t)"
                        : "(stroke " + width + " (type default))";
}

std::string fillText( const Board& b, bool aFilled )
{
    if( b.version >= FIRST_FILL_BOOL )
        return aFilled ? "(fill yes)" : "(fill no)";

    return aFilled ? "(fill solid)" : "(fill none)";
}

bool validStroke( const Board& b, const ShapeProps& p, std::string& aError )
{
    if( !( p.width >= 0.0 && p.width <= 100.0 ) || ( p.width == 0.0 && !p.filled ) )
    {
        aError = Tr( "Invalid width" );
        return false;
    }

    if( !validLayer( b, p.layer ) )
    {
        aError = Tr( "Invalid layer" );
        return false;
    }

    return true;
}

/// Whether the corners given for a new shape make one.
bool validPoints( ShapeType aType, const std::vector<Pt>& p )
{
    constexpr double tiny = 1e-4;
    const size_t     want = aType == ShapeType::ARC ? 3 : 2;

    for( const Pt& q : p )
    {
        if( !std::isfinite( q.x ) || !std::isfinite( q.y ) )
            return false;
    }

    if( aType == ShapeType::POLY )
    {
        double area = 0.0;

        for( size_t i = 0; i < p.size(); ++i )
        {
            const Pt &a = p[i], &c = p[( i + 1 ) % p.size()];
            area += a.x * c.y - c.x * a.y;
        }

        return p.size() >= 3 && std::fabs( area ) > tiny * tiny;
    }

    if( p.size() != want )
        return false;

    const Pt d = p[1] - p[0];

    if( aType == ShapeType::RECT )
        return std::fabs( d.x ) > tiny && std::fabs( d.y ) > tiny;

    if( aType == ShapeType::ARC )
    {
        const Pt e = p[2] - p[1];
        return std::fabs( d.x * e.y - d.y * e.x ) > tiny * tiny;
    }

    return std::hypot( d.x, d.y ) > tiny;
}

/// The middle of the arc from a over b to c, which turns the way KiCad's arcs do.
Pt arcMiddle( const Pt& a, const Pt& b, const Pt& c )
{
    auto       nm = []( double v ) { return std::round( v * 1e6 ) / 1e6; };
    const Pt   p = b - a, q = c - a;
    const double cross = 2.0 * ( p.x * q.y - p.y * q.x );
    const double pp = p.x * p.x + p.y * p.y, qq = q.x * q.x + q.y * q.y;
    const Pt     centre( nm( a.x + ( q.y * pp - p.y * qq ) / cross ), nm( a.y + ( p.x * qq - q.x * pp ) / cross ) );
    double       sweep = std::atan2( c.y - centre.y, c.x - centre.x ) - std::atan2( a.y - centre.y, a.x - centre.x );

    if( sweep < 0.0 )
        sweep += 2.0 * std::acos( -1.0 );

    const Pt     r = a - centre;
    const double cs = std::cos( sweep / 2.0 ), sn = std::sin( sweep / 2.0 );
    return Pt( nm( centre.x + r.x * cs - r.y * sn ), nm( centre.y + r.x * sn + r.y * cs ) );
}

/// Append one new board item in one undo step, on a line of its own like the last one.
void appendItem( EditTarget& t, const std::string& aLabel, const std::string& aText )
{
    std::string ws = t.doc.LastItemWhitespace();
    size_t      nl = ws.rfind( '\n' );
    ws = nl == std::string::npos ? std::string( "\n" ) + ws : ws.substr( nl );

    t.doc.Begin( aLabel );
    t.doc.Append( aText, ws );
    t.doc.Commit();
}

/// Replace the changed parts of a drawing's item in one undo step.
bool commitDrawing( EditTarget& t, const DrawNode& aNode, const std::vector<Patch>& aPatches,
                    const std::string& aLabel, std::string& aError )
{
    if( aPatches.empty() )
    {
        aError = Tr( "No change" );
        return false;
    }

    t.doc.Begin( aLabel );
    t.doc.Replace( aNode.item, applyPatches( aNode.tree->body, aPatches ) );
    t.doc.Commit();
    return true;
}

/// Read a text node; false if it is not a text of its own.
bool readText( const Board& b, N aNode, TextProps& p )
{
    N value = isTextNode( aNode ) ? textValue( aNode ) : N();
    N layer = aNode.find( "layer" ), at = aNode.find( "at" ), effects = aNode.find( "effects" );

    if( !value || !layer || !at || !effects )
        return false;

    N angle = at.arg( 2 );
    p = TextProps();
    p.role = textRole( aNode );
    p.text = std::string( value.text() );
    p.layer = layerNamed( b, layer.str( 0 ) );
    p.knockout = layer.hasAtom( "knockout" );
    p.angle = angle && angle.isNumber() ? angle.number() : 0.0;
    p.visible = !( aNode.hasAtom( "hide" ) || aNode.flag( "hide" ) );

    if( N font = effects.find( "font" ) )
    {
        if( N size = font.find( "size" ) )
        {
            p.height = size.num( 0, 1.0 );
            p.width = size.num( 1, p.height );
        }

        p.bold = font.flag( "bold" );
        p.italic = font.flag( "italic" );
        N th = font.find( "thickness" );
        p.thickness = th ? th.num( 0 ) : 0.0;
    }

    if( p.thickness <= 0.0 )
        p.thickness = automaticThickness( p );

    if( N j = effects.find( "justify" ) )
    {
        p.hAlign = j.hasAtom( "left" ) ? HAlign::LEFT : j.hasAtom( "right" ) ? HAlign::RIGHT : HAlign::CENTER;
        p.vAlign = j.hasAtom( "top" ) ? VAlign::TOP : j.hasAtom( "bottom" ) ? VAlign::BOTTOM : VAlign::CENTER;
        p.mirror = j.hasAtom( "mirror" );
    }

    return true;
}

} // anonymous namespace


bool TextPropsOf( const EditTarget& t, int aText, TextProps& aOut, std::string& aError )
{
    if( aText < 0 || aText >= (int) t.board.texts.size() )
    {
        aError = Tr( "Item not found in the file" );
        return false;
    }

    const Text& text = t.board.texts[(size_t) aText];
    DrawNode    d;

    if( !openDrawing( t, text.docItem, text.docChild, d, aError ) )
        return false;

    if( !readText( t.board, d.node, aOut ) )
    {
        aError = Tr( "Text boxes, tables and dimension texts cannot be edited yet" );
        return false;
    }

    return true;
}


bool AddText( EditTarget& t, const Pt& aPos, const TextProps& aProps, std::string& aError )
{
    TextProps p = aProps;
    p.role = TextRole::BOARD;

    if( !validText( t.board, p, aError ) )
        return false;

    if( p.thickness <= 0.0 )
        p.thickness = automaticThickness( p );

    const ItemStyle   st = styleOf( t.board );
    const std::string words = justifyWords( p );
    const double      angle = normalizeAngle( p.angle );
    const std::string in = st.multiline ? "\n\t\t\t" : " ", deep = st.multiline ? "\n\t\t\t\t" : " ";
    std::string       at = "(at " + FormatNumber( aPos.x ) + " " + FormatNumber( aPos.y );
    std::string       font = "(font" + deep + sizeText( p ) + deep + "(thickness " + FormatNumber( p.thickness ) + ")";

    if( st.multiline || angle != 0.0 )
        at += " " + FormatNumber( angle );

    if( p.bold )
        font += deep + ( st.multiline ? "(bold yes)" : "bold" );

    if( p.italic )
        font += deep + ( st.multiline ? "(italic yes)" : "italic" );

    font += st.multiline ? "\n\t\t\t)" : ")";

    std::vector<std::string> tok { at + ")", "(layer " + layerToken( t.board, st, p.layer )
                                                     + ( p.knockout ? " knockout)" : ")" ) };
    const std::string        id = idToken( st );

    if( !id.empty() )
        tok.push_back( id );

    tok.push_back( "(effects" + in + font + ( words.empty() ? std::string() : in + "(justify" + words + ")" )
                   + ( st.multiline ? "\n\t\t)" : ")" ) );

    appendItem( t, Tr( "Add text" ), assemble( st, ( "gr_text " + QuoteString( p.text ) ).c_str(), tok ) );
    return true;
}


bool SetText( EditTarget& t, int aText, const TextProps& aProps, std::string& aError )
{
    TextProps now;

    if( !TextPropsOf( t, aText, now, aError ) )
        return false;

    const Text& text = t.board.texts[(size_t) aText];
    DrawNode    d;

    if( !openDrawing( t, text.docItem, text.docChild, d, aError )
        || !drawingEditable( t, d, text.docChild >= 0, aError ) )
        return false;

    TextProps p = aProps;
    p.role = now.role;
    p.visible = p.visible || p.role == TextRole::BOARD;
    p.angle = std::isfinite( p.angle ) && !sameNumber( p.angle, now.angle ) ? normalizeAngle( p.angle ) : p.angle;

    if( !validText( t.board, p, aError ) )
        return false;

    const bool automatic = p.thickness <= 0.0;

    if( automatic )
        p.thickness = automaticThickness( p );

    const ItemStyle    st = styleOf( t.board );
    const ItemTree&    tree = *d.tree;
    std::vector<Patch> patches;
    N                  layer = d.node.find( "layer" ), at = d.node.find( "at" ), effects = d.node.find( "effects" );

    if( p.text != now.text )
    {
        N value = textValue( d.node );
        patches.push_back( { value.begin(), value.end(), QuoteString( p.text ) } );

        // KiCad 7 files may hold a reference or value twice, as a text and as a property
        for( N c = tree.root.arg( 0 ); c && ( p.role == TextRole::REFERENCE || p.role == TextRole::VALUE );
             c = c.next() )
        {
            if( c.isList() && c.begin() != d.node.begin() && isTextNode( c ) && textRole( c ) == p.role )
            {
                if( N v = textValue( c ) )
                    patches.push_back( { v.begin(), v.end(), QuoteString( p.text ) } );
            }
        }
    }

    const bool angle = !sameNumber( p.angle, now.angle );
    const bool thickness = !sameNumber( p.thickness, now.thickness );
    const bool look = thickness || !sameNumber( p.width, now.width ) || !sameNumber( p.height, now.height )
                      || p.bold != now.bold || p.italic != now.italic || p.hAlign != now.hAlign
                      || p.vAlign != now.vAlign || p.mirror != now.mirror;

    if( angle )
    {
        N a = at.arg( 2 );

        if( a && a.isNumber() )
            patches.push_back( { a.begin(), a.end(), FormatNumber( p.angle ) } );
        else if( at.arg( 1 ) )
            patches.push_back( { at.arg( 1 ).end(), at.arg( 1 ).end(), " " + FormatNumber( p.angle ) } );
    }

    if( p.layer != now.layer || p.knockout != now.knockout )
    {
        patches.push_back( { layer.begin(), layer.end(), "(layer " + layerToken( t.board, st, p.layer )
                                                                 + ( p.knockout ? " knockout)" : ")" ) } );
    }

    if( p.visible != now.visible )
    {
        N hide = d.node.find( "hide" );

        for( N c = d.node.arg( 0 ); c && !hide; c = c.next() )
        {
            if( c.isAtom() && !c.isString() && c.text() == "hide" )
                hide = c;
        }

        if( hide && p.visible )
            removeChildWithWs( tree, hide, patches );
        else if( hide )
            patches.push_back( { hide.begin(), hide.end(), "(hide yes)" } );
        else
        {
            size_t ws = layer.begin();

            while( ws > 0 && std::isspace( (unsigned char) tree.body[ws - 1] ) )
                --ws;

            patches.push_back( { layer.end(), layer.end(), tree.body.substr( ws, layer.begin() - ws )
                                                                   + ( st.multiline ? "(hide yes)" : "hide" ) } );
        }
    }

    if( look )
        patches.push_back( { effects.begin(), effects.end(), effectsWith( tree, st, effects, p, thickness ) } );

    // the letters of an outline font, as KiCad drew them: it draws them again when they are missing
    if( look || angle || p.text != now.text )
    {
        if( N cache = d.node.find( "render_cache" ) )
            removeChildWithWs( tree, cache, patches );
    }

    return commitDrawing( t, d, patches, Tr( "Edit text" ), aError );
}


bool ShapePropsOf( const EditTarget& t, int aShape, ShapeProps& aOut, bool& aFillable, std::string& aError )
{
    if( aShape < 0 || aShape >= (int) t.board.shapes.size() )
    {
        aError = Tr( "Item not found in the file" );
        return false;
    }

    const Shape& shape = t.board.shapes[(size_t) aShape];
    DrawNode     d;

    if( !openDrawing( t, shape.docItem, shape.docChild, d, aError ) )
        return false;

    const std::string_view head = d.node.head();
    const std::string_view kind = head.size() > 3 ? head.substr( 3 ) : std::string_view();
    N                      layer = d.node.find( "layer" ), layers = d.node.find( "layers" );
    N                      stroke = d.node.find( "stroke" );
    N                      width = stroke ? stroke.find( "width" ) : d.node.find( "width" );

    if( ( head.substr( 0, 3 ) != "gr_" && head.substr( 0, 3 ) != "fp_" ) || ( !layer && !layers ) || !width
        || ( kind != "line" && kind != "rect" && kind != "circle" && kind != "arc" && kind != "poly" && kind != "curve" ) )
    {
        aError = Tr( "This graphic cannot be edited yet" );
        return false;
    }

    aFillable = kind == "rect" || kind == "circle" || kind == "poly";
    aOut.layer = layerNamed( t.board, layer ? layer.str( 0 ) : layers.str( 0 ) );
    aOut.width = std::max( 0.0, width.num( 0 ) );
    aOut.filled = aFillable && shape.filled;
    return true;
}


bool AddShape( EditTarget& t, ShapeType aType, const std::vector<Pt>& aPoints, const ShapeProps& aProps,
               std::string& aError )
{
    const Board& b = t.board;
    ShapeProps   p = aProps;
    const bool   fillable = aType == ShapeType::RECT || aType == ShapeType::CIRCLE || aType == ShapeType::POLY;
    p.filled = p.filled && fillable;

    if( p.width == 0.0 && validLayer( b, p.layer ) && b.layers[(size_t) p.layer].kind == LayerKind::EDGE )
        p.width = 0.05;

    if( !validStroke( b, p, aError ) )
        return false;

    if( aType == ShapeType::BEZIER || !validPoints( aType, aPoints ) )
    {
        aError = Tr( "The shape is too small" );
        return false;
    }

    if( b.version < 20200000 && ( aType == ShapeType::RECT || aType == ShapeType::ARC || aType == ShapeType::POLY ) )
    {
        aError = Tr( "This board was saved by KiCad 5 or older. Save it once in a newer KiCad to add this shape." );
        return false;
    }

    const ItemStyle          st = styleOf( b );
    std::vector<std::string> tok;
    const char*              head = "gr_line";

    switch( aType )
    {
    case ShapeType::SEGMENT:
        tok = { point( "start", aPoints[0] ), point( "end", aPoints[1] ) };
        break;

    case ShapeType::RECT:
    {
        head = "gr_rect";
        const Pt &q = aPoints[0], &r = aPoints[1];
        tok = { point( "start", Pt( std::min( q.x, r.x ), std::min( q.y, r.y ) ) ),
                point( "end", Pt( std::max( q.x, r.x ), std::max( q.y, r.y ) ) ) };
        break;
    }

    case ShapeType::CIRCLE:
        head = "gr_circle";
        tok = { point( "center", aPoints[0] ), point( "end", aPoints[1] ) };
        break;

    case ShapeType::ARC:
    {
        // KiCad keeps the ends of an arc in one sense of rotation; when it swaps them it puts the
        // point in between to the arc's middle
        head = "gr_arc";
        const Pt   d = aPoints[1] - aPoints[0], e = aPoints[2] - aPoints[1];
        const bool swap = d.x * e.y - d.y * e.x < 0.0;
        tok = { point( "start", aPoints[swap ? 2 : 0] ),
                point( "mid", swap ? arcMiddle( aPoints[2], aPoints[1], aPoints[0] ) : aPoints[1] ),
                point( "end", aPoints[swap ? 0 : 2] ) };
        break;
    }

    default:
    {
        head = "gr_poly";
        std::string pts = st.multiline ? "(pts\n\t\t\t" : "(pts ";

        for( size_t i = 0; i < aPoints.size(); ++i )
            pts += ( i ? " " : "" ) + point( "xy", aPoints[i] );

        tok = { pts + ( st.multiline ? "\n\t\t)" : ")" ) };
        break;
    }
    }

    const std::string layer = "(layer " + layerToken( b, st, p.layer ) + ")";
    const std::string id = idToken( st );

    if( b.version < FIRST_STROKE )
        tok.push_back( layer );

    tok.push_back( strokeText( b, st, p.width ) );

    if( fillable && b.version >= 20200000 )
        tok.push_back( fillText( b, p.filled ) );

    if( b.version >= FIRST_STROKE )
        tok.push_back( layer );

    if( !id.empty() )
        tok.push_back( id );

    appendItem( t, Tr( "Add shape" ), assemble( st, head, tok ) );
    return true;
}


bool SetShape( EditTarget& t, int aShape, const ShapeProps& aProps, std::string& aError )
{
    ShapeProps now;
    bool       fillable = false;

    if( !ShapePropsOf( t, aShape, now, fillable, aError ) )
        return false;

    const Board& b = t.board;
    const Shape& shape = b.shapes[(size_t) aShape];
    DrawNode     d;

    if( !openDrawing( t, shape.docItem, shape.docChild, d, aError )
        || !drawingEditable( t, d, shape.docChild >= 0, aError ) )
        return false;

    ShapeProps p = aProps;
    p.filled = p.filled && fillable;

    if( !validStroke( b, p, aError ) )
        return false;

    const ItemStyle    st = styleOf( b );
    std::vector<Patch> patches;
    N                  stroke = d.node.find( "stroke" );

    if( !sameNumber( p.width, now.width ) )
    {
        N width = stroke ? stroke.find( "width" ) : d.node.find( "width" );
        patches.push_back( { width.begin(), width.end(), "(width " + FormatNumber( p.width ) + ")" } );
    }

    if( p.filled != now.filled )
    {
        N fill = d.node.find( "fill" );

        if( fill )
        {
            patches.push_back( { fill.begin(), fill.end(), fillText( b, p.filled ) } );
        }
        else
        {
            N after = stroke ? stroke : d.node.find( "width" );
            patches.push_back( { after.end(), after.end(), " " + fillText( b, p.filled ) } );
        }
    }

    if( p.layer != now.layer )
    {
        // copper graphics may be exposed too, on "layers": the opening moves along to an outer side
        const Layer& L = b.layers[(size_t) p.layer];
        N            layers = d.node.find( "layers" ), old = layers ? layers : d.node.find( "layer" );
        const int    mask = layers && L.kind == LayerKind::COPPER && L.side != 0
                                    ? layerNamed( b, L.side < 0 ? "B.Mask" : "F.Mask" ) : -1;
        std::string  layer = "(layer " + layerToken( b, st, p.layer ) + ")";

        if( mask >= 0 )
            layer = "(layers " + layerToken( b, st, p.layer ) + " " + layerToken( b, st, mask ) + ")";

        patches.push_back( { old.begin(), old.end(), layer } );

        if( N margin = mask < 0 ? d.node.find( "solder_mask_margin" ) : N() )
            removeChildWithWs( *d.tree, margin, patches );

        if( N net = L.kind != LayerKind::COPPER ? d.node.find( "net" ) : N() )
            removeChildWithWs( *d.tree, net, patches );
    }

    return commitDrawing( t, d, patches, Tr( "Edit shape" ), aError );
}

} // namespace kp
