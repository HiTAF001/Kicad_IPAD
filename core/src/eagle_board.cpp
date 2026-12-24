/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Eagle board (.brd) to KiCad 10 board text. The rules follow what KiCad's importer does, so
 * a board looks the same here as after File > Import in KiCad: Eagle layers map to KiCad
 * layers, packages become footprints placed with the element's rotation and mirroring, pads
 * get their size from the board's design rules ("restring"), signals become nets with their
 * tracks, vias and copper pours (zones, not filled).
 */
#include "eagle.h"

#include "board.h"
#include "edit.h"
#include "eagle_util.h"
#include "i18n.h"
#include "sexpr.h"
#include "xml.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <set>

namespace kp
{

using namespace eagle;

namespace
{

// Eagle layer numbers
enum
{
    E_TOP = 1,
    E_BOTTOM = 16,
    E_UNROUTED = 19,
    E_DIMENSION = 20,
    E_TPLACE = 21,
    E_BPLACE = 22,
    E_TNAMES = 25,
    E_BNAMES = 26,
    E_TVALUES = 27,
    E_BVALUES = 28,
    E_TSTOP = 29,
    E_BSTOP = 30,
    E_TCREAM = 31,
    E_BCREAM = 32,
    E_TFINISH = 33,
    E_BFINISH = 34,
    E_TGLUE = 35,
    E_BGLUE = 36,
    E_TKEEPOUT = 39,
    E_BKEEPOUT = 40,
    E_TRESTRICT = 41,
    E_BRESTRICT = 42,
    E_VRESTRICT = 43,
    E_DOCUMENT = 48,
    E_REFERENCELC = 49,
    E_REFERENCELS = 50,
    E_TDOCU = 51,
    E_BDOCU = 52,
    E_USERLAYER1 = 160,
    E_USERLAYER2 = 161,
    E_USERDRAWINGS = 162,
    E_USERMARGIN = 163,
    E_USER1 = 170,
    E_USER9 = 178
};

/// Eagle pad shapes (KiCad's EPAD values; design rules store them as numbers).
enum
{
    PS_UNDEF = -1,
    PS_SQUARE = 0,
    PS_ROUND = 1,
    PS_OCTAGON = 2,
    PS_LONG = 3,
    PS_OFFSET = 4
};

/// Design rules that change the converted geometry (Eagle defaults as in KiCad's ERULES).
struct Rules
{
    int    psElongationLong = 100;
    double mvStopFrame = 1.0;
    double mvCreamFrame = 0.0;
    double mlMinStopFrame = 4 * NM_PER_MIL;
    double mlMaxStopFrame = 4 * NM_PER_MIL;
    double mlMinCreamFrame = 0.0;
    double mlMaxCreamFrame = 0.0;
    int    psTop = PS_UNDEF;
    int    psBottom = PS_UNDEF;
    int    psFirst = PS_UNDEF;
    double srRoundness = 0.0;
    double srMinRoundness = 0.0;
    double srMaxRoundness = 0.0;
    double rvPadTop = 0.25;
    double rlMinPadTop = 10 * NM_PER_MIL;
    double rlMaxPadTop = 20 * NM_PER_MIL;
    double rvViaOuter = 0.25;
    double rlMinViaOuter = 10 * NM_PER_MIL;
    double rlMaxViaOuter = 20 * NM_PER_MIL;
};

template <typename T>
T clampEagle( T aMin, T aValue, T aMax )
{
    // Eagle allows min > max; max wins then
    return std::min( aMax, std::max( aMin, aValue ) );
}

double kiRound( double v )
{
    return std::round( v );
}

// ------------------------------------------------------------------------------------------
// Converted items, in board coordinates (nanometres) unless noted
// ------------------------------------------------------------------------------------------

struct OText
{
    std::string text;
    P2          pos;
    double      angle = 0.0;
    double      size = 0.0;
    double      thickness = 0.0;
    int         align = ALIGN_BOTTOM_LEFT;
    bool        mirror = false;
    bool        keepUpright = true;
    bool        hidden = false;
    std::string layer;
    // as defined in the package, before placement (fields are re-aligned from these)
    double      defAngle = 0.0;
    bool        defMirror = false;
    bool        defSpin = false;
};

struct OShape
{
    enum Kind { LINE, ARC, CIRCLE, POLY } kind = LINE;
    P2              a, m, b; ///< LINE a-b; ARC a, mid m, b; CIRCLE centre a, point b
    std::vector<P2> pts;
    double          width = 0.0;
    bool            filled = false;
    std::string     layer;
};

struct OPad
{
    std::string              number;
    enum Attr { PTH, SMD, NPTH } attr = PTH;
    std::string              shape = "circle";
    bool                     chamferAll = false;
    double                   rratio = -1.0;
    P2                       pos;
    double                   angle = 0.0;
    double                   sx = 0.0, sy = 0.0;
    double                   drill = 0.0;
    double                   offX = 0.0;
    std::vector<std::string> layers;
    bool                     allCopper = false;
    double                   maskMargin = 0.0;
    double                   pasteMargin = 0.0;
    std::string              net;
};

struct OZone
{
    std::string              net;
    std::vector<std::string> layers;
    bool                     allCopper = false;
    bool                     ruleArea = false;
    bool                     noTracks = false, noVias = false, noPads = false, noPour = false;
    std::vector<P2>          outline;
    double                   clearance = 0.0;
    double                   minThickness = 0.0;
    int                      priority = 0;
    bool                     fillOutline = false; ///< non-copper: its fill is the outline itself
    double                   thermal = 0.0;       ///< thermal gap and spoke width, 0 = KiCad default
    bool                     hatch = false;
    double                   hatchWidth = 0.0, hatchGap = 0.0;
    bool                     keepIslands = false;
};

struct OFootprint
{
    std::string         libId;
    std::string         descr;
    bool                back = false;
    P2                  pos;
    double              angle = 0.0;
    OText               ref, value;
    bool                hasRef = false, hasValue = false; ///< >NAME / >VALUE text in the package
    std::vector<OText>  texts;
    std::vector<OShape> shapes;
    std::vector<OPad>   pads;
    std::vector<OZone>  zones;
};

// ------------------------------------------------------------------------------------------

class BoardConverter
{
public:
    BoardConverter( std::vector<std::string>& aWarnings ) :
            m_warnings( aWarnings )
    {
    }

    std::string Convert( const XmlNode& aRoot );

private:
    void warn( const std::string& aMsg ) const
    {
        if( m_warnings.size() < 40 )
            m_warnings.push_back( aMsg );
    }

    void loadRules( const XmlNode* aRules );
    void loadLayers( const XmlNode* aLayers );
    std::string kicadLayer( int aEagleLayer ) const;
    bool        isCopper( const std::string& aLayer ) const;
    std::string flipLayer( const std::string& aLayer ) const;
    double      defaultLineWidth( const std::string& aLayer ) const;

    void loadPlain( const XmlNode* aPlain );
    void loadSignals( const XmlNode* aSignals );
    void loadLibraries( const XmlNode* aLibs );
    void loadElements( const XmlNode* aElements );

    const OFootprint* footprintTemplate( const std::string& aLibKey, const std::string& aPackage );
    OFootprint        makeTemplate( const XmlNode& aPackage, const std::string& aName );

    bool wireShape( const XmlNode& aWire, const std::string& aLayer, OShape& aOut ) const;
    void packagePad( OFootprint& aFp, const XmlNode& aPad ) const;
    void packageSmd( OFootprint& aFp, const XmlNode& aSmd ) const;
    void packageHole( OFootprint& aFp, const XmlNode& aHole ) const;
    void packageText( OFootprint& aFp, const XmlNode& aText ) const;
    void packageRect( OFootprint& aFp, const XmlNode& aRect ) const;
    void packagePolygon( OFootprint& aFp, const XmlNode& aPoly ) const;
    void packageCircle( OFootprint& aFp, const XmlNode& aCircle ) const;

    OText plainText( const XmlNode& aText, const std::string& aLayer ) const;
    bool  keepoutZone( int aEagleLayer, OZone& aZone ) const;
    bool  polygonZone( const XmlNode& aPoly, OZone& aZone ) const;
    std::vector<P2> circlePolygon( const P2& aCenter, double aRadius ) const;

    void place( OFootprint& aFp, const XmlNode& aElement );

    // writing
    void writeHeader( std::string& s ) const;
    void writeFootprint( std::string& s, const OFootprint& aFp ) const;
    void writeText( std::string& s, const OText& t, const char* aHead, const std::string& aField,
                    const OFootprint* aFp ) const;
    void writeShape( std::string& s, const OShape& aShape, const OFootprint* aFp ) const;
    void writePad( std::string& s, const OPad& aPad, const OFootprint& aFp ) const;
    void writeZone( std::string& s, const OZone& aZone, const OFootprint* aFp ) const;

    std::vector<std::string>& m_warnings;
    Rules                     m_rules;

    struct ELayer
    {
        std::string name;
        bool        active = true;
    };

    std::map<int, ELayer>      m_eagleLayers;
    std::map<int, std::string> m_cuMap;       ///< Eagle copper layer -> KiCad copper layer
    int                        m_cuCount = 0; ///< copper layers in use (Eagle active ones)
    int                        m_boardCopper = 2;
    std::set<std::string>      m_usedUserLayers;

    std::map<std::string, const XmlNode*>              m_packages;  ///< libkey + '\x02' + package
    std::map<std::string, std::unique_ptr<OFootprint>> m_templates;
    std::map<std::string, std::string>                 m_padNets;  ///< element + '\x02' + pad -> net

    std::vector<OFootprint> m_footprints;
    std::vector<OShape>     m_shapes;
    std::vector<OText>      m_texts;
    std::vector<OZone>      m_zones;

    struct OTrack
    {
        bool        arc = false;
        P2          a, m, b;
        double      width = 0.0;
        std::string layer, net;
    };

    struct OVia
    {
        P2          pos;
        double      size = 0.0, drill = 0.0;
        std::string top, bottom, type, net;
    };

    std::vector<OTrack>      m_tracks;
    std::vector<OVia>        m_vias;
    std::vector<std::string> m_nets;
    int                      m_holeCount = 0;
};


void BoardConverter::loadRules( const XmlNode* aRules )
{
    if( !aRules )
        return;

    for( const XmlNode& p : aRules->children )
    {
        if( p.name != "param" )
            continue;

        std::string n = p.Get( "name" );
        std::string v = p.Get( "value" );
        double      d = LimitNumber( std::strtod( v.c_str(), nullptr ) );

        if( n == "psElongationLong" )
            m_rules.psElongationLong = (int) d;
        else if( n == "mvStopFrame" )
            m_rules.mvStopFrame = d;
        else if( n == "mvCreamFrame" )
            m_rules.mvCreamFrame = d;
        else if( n == "mlMinStopFrame" )
            m_rules.mlMinStopFrame = kiRound( LengthNm( v ) );
        else if( n == "mlMaxStopFrame" )
            m_rules.mlMaxStopFrame = kiRound( LengthNm( v ) );
        else if( n == "mlMinCreamFrame" )
            m_rules.mlMinCreamFrame = kiRound( LengthNm( v ) );
        else if( n == "mlMaxCreamFrame" )
            m_rules.mlMaxCreamFrame = kiRound( LengthNm( v ) );
        else if( n == "srRoundness" )
            m_rules.srRoundness = d;
        else if( n == "srMinRoundness" )
            m_rules.srMinRoundness = kiRound( LengthNm( v ) );
        else if( n == "srMaxRoundness" )
            m_rules.srMaxRoundness = kiRound( LengthNm( v ) );
        else if( n == "psTop" )
            m_rules.psTop = (int) d;
        else if( n == "psBottom" )
            m_rules.psBottom = (int) d;
        else if( n == "psFirst" )
            m_rules.psFirst = (int) d;
        else if( n == "rvPadTop" )
            m_rules.rvPadTop = d;
        else if( n == "rlMinPadTop" )
            m_rules.rlMinPadTop = kiRound( LengthNm( v ) );
        else if( n == "rlMaxPadTop" )
            m_rules.rlMaxPadTop = kiRound( LengthNm( v ) );
        else if( n == "rvViaOuter" )
            m_rules.rvViaOuter = d;
        else if( n == "rlMinViaOuter" )
            m_rules.rlMinViaOuter = kiRound( LengthNm( v ) );
        else if( n == "rlMaxViaOuter" )
            m_rules.rlMaxViaOuter = kiRound( LengthNm( v ) );
    }
}


void BoardConverter::loadLayers( const XmlNode* aLayers )
{
    std::vector<int> cu;

    if( aLayers )
    {
        for( const XmlNode& l : aLayers->children )
        {
            if( l.name != "layer" )
                continue;

            int    number = AttrInt( l, "number", -1 );
            ELayer e;
            e.name = l.Get( "name" );
            e.active = AttrBool( l, "active", true );
            m_eagleLayers[number] = e;

            if( number >= 1 && number <= 16 && e.active )
                cu.push_back( number );
        }
    }

    // the active copper layers in file order: first = F.Cu, last = B.Cu, the rest inner
    for( size_t i = 0; i < cu.size(); ++i )
    {
        if( i == 0 )
            m_cuMap[cu[i]] = "F.Cu";
        else if( i == cu.size() - 1 )
            m_cuMap[cu[i]] = "B.Cu";
        else
            m_cuMap[cu[i]] = "In" + std::to_string( i ) + ".Cu";
    }

    m_cuCount = (int) cu.size();
    m_boardCopper = std::max( 2, m_cuCount );
    m_boardCopper += m_boardCopper % 2;
}


std::string BoardConverter::kicadLayer( int aEagle ) const
{
    // a layer the file does not define is not drawn
    if( !m_eagleLayers.count( aEagle ) )
        return std::string();

    if( aEagle >= 1 && aEagle <= 16 )
    {
        auto it = m_cuMap.find( aEagle );
        return it == m_cuMap.end() ? std::string() : it->second;
    }

    switch( aEagle )
    {
    case E_DIMENSION: return "Edge.Cuts";
    case E_TPLACE: return "F.SilkS";
    case E_BPLACE: return "B.SilkS";
    case E_TNAMES: return "F.SilkS";
    case E_BNAMES: return "B.SilkS";
    case E_TVALUES: return "F.Fab";
    case E_BVALUES: return "B.Fab";
    case E_TSTOP: return "F.Mask";
    case E_BSTOP: return "B.Mask";
    case E_TCREAM: return "F.Paste";
    case E_BCREAM: return "B.Paste";
    case E_TFINISH: return "F.Mask";
    case E_BFINISH: return "B.Mask";
    case E_TGLUE: return "F.Adhes";
    case E_BGLUE: return "B.Adhes";
    case E_DOCUMENT: return "Cmts.User";
    case E_REFERENCELC: return "Cmts.User";
    case E_REFERENCELS: return "Cmts.User";
    case E_TDOCU: return "F.Fab";
    case E_BDOCU: return "B.Fab";
    case E_USERLAYER1: return "Eco1.User";
    case E_USERLAYER2: return "Eco2.User";
    case E_USERDRAWINGS: return "Dwgs.User";
    case E_USERMARGIN: return "Margin";
    case E_UNROUTED: return "Dwgs.User";
    case E_TKEEPOUT: return "F.CrtYd";
    case E_BKEEPOUT: return "B.CrtYd";
    default: break;
    }

    if( aEagle >= E_USER1 && aEagle <= E_USER9 )
        return "User." + std::to_string( aEagle - E_USER1 + 1 );

    // milling, test points, holes, measures, schematic layers and the like: KiCad leaves
    // them on an undefined layer, which nothing shows
    return std::string();
}


bool BoardConverter::isCopper( const std::string& aLayer ) const
{
    return aLayer.size() > 3 && aLayer.compare( aLayer.size() - 3, 3, ".Cu" ) == 0;
}


std::string BoardConverter::flipLayer( const std::string& aLayer ) const
{
    if( aLayer.size() > 2 && aLayer[1] == '.' && ( aLayer[0] == 'F' || aLayer[0] == 'B' ) )
        return std::string( 1, aLayer[0] == 'F' ? 'B' : 'F' ) + aLayer.substr( 1 );

    // inner layers swap too, counted on the layers the file defines
    if( aLayer.size() > 5 && aLayer.compare( 0, 2, "In" ) == 0 && isCopper( aLayer ) )
    {
        int k = std::atoi( aLayer.c_str() + 2 );
        int n = m_cuCount;

        if( n > 2 && k >= 1 && k <= n - 2 )
            return "In" + std::to_string( n - 1 - k ) + ".Cu";
    }

    return aLayer;
}


double BoardConverter::defaultLineWidth( const std::string& aLayer ) const
{
    // KiCad 10 board defaults
    if( aLayer == "F.SilkS" || aLayer == "B.SilkS" )
        return 0.1 * NM_PER_MM;

    if( isCopper( aLayer ) )
        return 0.2 * NM_PER_MM;

    if( aLayer == "Edge.Cuts" || aLayer == "Margin" || aLayer == "F.CrtYd" || aLayer == "B.CrtYd" )
        return 0.05 * NM_PER_MM;

    return 0.1 * NM_PER_MM;
}


bool BoardConverter::wireShape( const XmlNode& w, const std::string& aLayer, OShape& s ) const
{
    s.layer = aLayer;
    s.a = AttrXY( w, "x1", "y1" );
    s.b = AttrXY( w, "x2", "y2" );
    s.width = kiRound( AttrNm( w, "width" ) );

    if( s.width <= 0 )
        s.width = defaultLineWidth( aLayer );

    double curve = AttrDouble( w, "curve", 0.0 );
    P2     c;

    if( curve != 0.0 && ArcCenter( s.a, s.b, curve, c ) )
    {
        s.kind = OShape::ARC;
        s.m = ArcMid( s.a, c, curve );
    }
    else
    {
        s.kind = OShape::LINE;
    }

    return true;
}


OText BoardConverter::plainText( const XmlNode& n, const std::string& aLayer ) const
{
    OText  t;
    double size = AttrNm( n, "size" );
    double ratio = AttrDouble( n, "ratio", 8.0 );

    t.layer = aLayer;
    t.text = InterpretText( n.text );
    t.thickness = kiRound( size * ratio / 100.0 );
    t.size = kiRound( size ) - t.thickness;
    t.pos = AttrXY( n, "x", "y" );
    t.align = n.Has( "align" ) ? ParseAlign( n.Get( "align" ) ) : ALIGN_BOTTOM_LEFT;

    Rot r = AttrRot( n );
    t.defAngle = r.degrees;
    t.defMirror = r.mirror;
    t.defSpin = r.spin;
    return t;
}


/// KiCad's EaglePcbTextToKiCadAlignment: final angle, mirroring and justification of a text
/// defined with (aTxt*) and placed by an element (aElem*).
void alignText( OText& t, int aAlign, double aTxtDeg, bool aTxtMirror, bool aTxtSpin, double aElemDeg = 0.0,
                bool aElemMirror = false, bool aElemSpin = false )
{
    int    align = aAlign;
    bool   spin = aTxtSpin != aElemSpin;
    bool   mirror = aTxtMirror != aElemMirror;
    double degrees = ( aTxtMirror ? -1.0 : 1.0 ) * Normalize360( aTxtDeg ) + Normalize360( aElemDeg );
    degrees = Normalize360( degrees );

    if( !spin )
    {
        if( ( !aTxtMirror && degrees > 90 && degrees <= 270 ) || ( aTxtMirror && degrees >= 90 && degrees < 270 ) )
        {
            align = -align;
            degrees = degrees - 180;
        }
    }

    if( aElemMirror )
        degrees = -degrees;

    t.angle = Normalize360( degrees );
    t.mirror = mirror;
    t.keepUpright = false;
    t.align = align;
}


bool BoardConverter::keepoutZone( int aEagleLayer, OZone& z ) const
{
    if( aEagleLayer == E_TRESTRICT || aEagleLayer == E_BRESTRICT )
    {
        z.ruleArea = true;
        z.noVias = z.noTracks = z.noPour = z.noPads = true;
        z.layers = { aEagleLayer == E_TRESTRICT ? "F.Cu" : "B.Cu" };
        return true;
    }

    if( aEagleLayer == E_VRESTRICT )
    {
        z.ruleArea = true;
        z.noVias = true;
        z.allCopper = true;
        return true;
    }

    return false;
}


std::vector<P2> BoardConverter::circlePolygon( const P2& c, double r ) const
{
    std::vector<P2> pts;
    int             n = ArcSegments( r, 360.0 );
    double          step = 360.0 / n;

    for( int i = 0; i < n; ++i )
    {
        P2 q = RotateKi( P2 { r, 0 }, i * step );
        pts.push_back( P2 { c.x + std::round( q.x ), c.y + std::round( q.y ) } );
    }

    return pts;
}


bool BoardConverter::polygonZone( const XmlNode& p, OZone& z ) const
{
    int         el = AttrInt( p, "layer", -1 );
    std::string layer = kicadLayer( el );
    bool        keepout = el == E_TRESTRICT || el == E_BRESTRICT || el == E_VRESTRICT;

    if( keepout )
        keepoutZone( el, z );
    else if( layer.empty() )
        return false;
    else
        z.layers = { layer };

    std::vector<P2> pts = PolygonPoints( p );

    if( pts.size() < 3 )
    {
        warn( TrF( "Eagle polygon with fewer than 3 corners skipped (layer {0})", { std::to_string( el ) } ) );
        return false;
    }

    double width = kiRound( AttrNm( p, "width" ) );

    // Eagle draws the outline with the pen centred on it; KiCad keeps the copper inside
    z.outline = InflatePolygon( pts, width / 2 );

    if( p.Get( "pour" ) == "cutout" )
    {
        z.ruleArea = true;
        z.noPour = true;
    }

    z.minThickness = std::max( 0.025 * NM_PER_MM, std::floor( width / 2 ) );
    z.clearance = p.Has( "isolate" ) ? kiRound( AttrNm( p, "isolate" ) ) : 1.0;
    z.priority = p.Has( "rank" ) ? 6 - AttrInt( p, "rank", 0 ) : 6;
    z.fillOutline = !z.ruleArea && !z.allCopper && !z.layers.empty() && !isCopper( z.layers[0] );

    // thermal reliefs as wide as the pour pen, a little more
    z.thermal = width + 0.05 * NM_PER_MM;
    z.keepIslands = AttrBool( p, "orphans", false );

    if( p.Get( "pour" ) == "hatch" )
    {
        z.hatch = true;
        z.hatchWidth = width;
        z.hatchGap = p.Has( "spacing" ) ? kiRound( AttrNm( p, "spacing" ) ) : 0.0;
    }
    return true;
}


void BoardConverter::loadPlain( const XmlNode* aPlain )
{
    if( !aPlain )
        return;

    for( const XmlNode& g : aPlain->children )
    {
        int         el = AttrInt( g, "layer", -1 );
        std::string layer = kicadLayer( el );

        if( g.name == "wire" )
        {
            OShape s;

            if( !layer.empty() && wireShape( g, layer, s ) )
                m_shapes.push_back( s );
        }
        else if( g.name == "text" )
        {
            if( layer.empty() )
                continue;

            OText t = plainText( g, layer );
            alignText( t, t.align, t.defAngle, t.defMirror, t.defSpin );
            m_texts.push_back( t );
        }
        else if( g.name == "circle" )
        {
            P2     c = AttrXY( g, "x", "y" );
            double r = kiRound( AttrNm( g, "radius" ) );
            double w = kiRound( AttrNm( g, "width" ) );
            OZone  z;

            if( keepoutZone( el, z ) )
            {
                z.outline = circlePolygon( c, r + std::floor( w / 2 ) );
                m_zones.push_back( z );
            }
            else if( !layer.empty() )
            {
                OShape s;
                s.kind = OShape::CIRCLE;
                s.a = c;
                s.b = P2 { c.x + r, c.y };
                s.width = w;
                s.layer = layer;
                m_shapes.push_back( s );
            }
        }
        else if( g.name == "rectangle" )
        {
            // KiCad turns a board rectangle into a zone on its layer
            if( layer.empty() )
                continue;

            P2    a = AttrXY( g, "x1", "y1" ), b = AttrXY( g, "x2", "y2" );
            OZone z;
            z.layers = { layer };
            z.outline = { a, P2 { b.x, a.y }, b, P2 { a.x, b.y } };
            z.clearance = 0.5 * NM_PER_MM;
            z.minThickness = 0.25 * NM_PER_MM;
            Rot r = AttrRot( g );

            if( r.degrees != 0.0 )
            {
                P2 c { std::trunc( ( a.x + b.x ) / 2 ), std::trunc( ( a.y + b.y ) / 2 ) };

                for( P2& q : z.outline )
                {
                    P2 d = RotateKi( P2 { q.x - c.x, q.y - c.y }, r.degrees );
                    q = P2 { c.x + std::round( d.x ), c.y + std::round( d.y ) };
                }
            }

            z.fillOutline = !isCopper( layer );
            m_zones.push_back( z );
        }
        else if( g.name == "hole" )
        {
            double drill = kiRound( AttrNm( g, "drill" ) );

            if( drill <= 0 )
                continue;

            OFootprint fp;
            int        n = m_holeCount++;
            fp.libId = "dummyfp" + std::to_string( n );
            fp.pos = AttrXY( g, "x", "y" );
            fp.ref.text = "UNK_HOLE_" + std::to_string( n );
            fp.ref.hidden = true;
            fp.ref.layer = "F.SilkS";
            fp.ref.pos = fp.pos;
            fp.ref.size = fp.value.size = 1.27 * NM_PER_MM;
            fp.value.hidden = false; // empty, as in KiCad
            fp.value.layer = "F.Fab";
            fp.value.pos = fp.pos;

            OPad p;
            p.attr = OPad::NPTH;
            p.pos = fp.pos;
            p.sx = p.sy = p.drill = drill;
            p.allCopper = true;
            p.layers = { "*.Mask" };
            fp.pads.push_back( p );
            m_footprints.push_back( fp );
        }
        else if( g.name == "polygon" )
        {
            OZone z;

            if( polygonZone( g, z ) )
                m_zones.push_back( z );
        }
        else if( g.name == "dimension" )
        {
            if( !layer.empty() )
                warn( Tr( "Eagle dimensions are not shown yet" ) );
        }
    }
}


void BoardConverter::loadSignals( const XmlNode* aSignals )
{
    if( !aSignals )
        return;

    for( const XmlNode& sig : aSignals->children )
    {
        if( sig.name != "signal" )
            continue;

        std::string net = EscapeNetName( sig.Get( "name" ) );
        bool        sawPad = false;
        size_t      firstZone = m_zones.size();

        m_nets.push_back( net );

        for( const XmlNode& it : sig.children )
        {
            if( it.name == "wire" )
            {
                std::string layer = kicadLayer( AttrInt( it, "layer", -1 ) );

                if( layer.empty() || !isCopper( layer ) )
                    continue;

                OShape s;
                wireShape( it, layer, s );
                OTrack t;
                t.arc = s.kind == OShape::ARC;
                t.a = s.a;
                t.m = s.m;
                t.b = s.b;
                t.width = kiRound( AttrNm( it, "width" ) );
                t.layer = layer;
                t.net = net;
                m_tracks.push_back( t );
            }
            else if( it.name == "via" )
            {
                int front = 0, back = 0;
                std::sscanf( it.Get( "extent" ).c_str(), "%d-%d", &front, &back );

                if( front > back )
                    std::swap( front, back );

                std::string top = kicadLayer( front ), bottom = kicadLayer( back );

                if( top.empty() || bottom.empty() || !isCopper( top ) || !isCopper( bottom ) || top == bottom )
                    continue;

                OVia   v;
                double drill = kiRound( AttrNm( it, "drill" ) );
                double diam;

                if( it.Has( "diameter" ) )
                {
                    diam = kiRound( AttrNm( it, "diameter" ) );
                }
                else
                {
                    double annulus = clampEagle( m_rules.rlMinViaOuter, drill * m_rules.rvViaOuter, m_rules.rlMaxViaOuter );
                    diam = kiRound( drill + 2 * annulus );
                }

                // the restring rules win over a diameter that is too small
                if( !it.Has( "diameter" ) || diam <= drill )
                {
                    double annular = ( diam - drill ) / 2.0;
                    double clamped = clampEagle( m_rules.rlMinViaOuter, annular, m_rules.rlMaxViaOuter );
                    diam = std::trunc( drill + 2 * clamped );
                }

                v.pos = AttrXY( it, "x", "y" );
                v.size = diam;
                v.drill = drill;
                v.top = top;
                v.bottom = bottom;
                v.net = net;

                if( !( top == "F.Cu" && bottom == "B.Cu" ) )
                    v.type = ( top == "F.Cu" || bottom == "B.Cu" ) ? "blind" : "buried";

                m_vias.push_back( v );
            }
            else if( it.name == "contactref" )
            {
                m_padNets[it.Get( "element" ) + '\x02' + it.Get( "pad" )] = net;
                sawPad = true;
            }
            else if( it.name == "polygon" )
            {
                OZone z;

                if( polygonZone( it, z ) )
                {
                    if( !z.ruleArea )
                        z.net = net;

                    m_zones.push_back( z );
                }
            }
        }

        // KiCad keeps a pour of a net without pads, but on no net
        if( !sawPad )
        {
            for( size_t i = firstZone; i < m_zones.size(); ++i )
                m_zones[i].net.clear();
        }
    }
}


void BoardConverter::loadLibraries( const XmlNode* aLibs )
{
    if( !aLibs )
        return;

    for( const XmlNode& lib : aLibs->children )
    {
        if( lib.name != "library" )
            continue;

        std::string    key = LibraryKey( lib.Get( "name" ), lib.Get( "urn" ) );
        const XmlNode* pkgs = lib.Child( "packages" );

        if( !pkgs )
            continue;

        for( const XmlNode& pkg : pkgs->children )
        {
            if( pkg.name == "package" )
                m_packages.emplace( key + '\x02' + LegalFileName( pkg.Get( "name" ) ), &pkg );
        }
    }
}


const OFootprint* BoardConverter::footprintTemplate( const std::string& aLibKey, const std::string& aPackage )
{
    std::string key = aLibKey + '\x02' + aPackage;
    auto        it = m_templates.find( key );

    if( it != m_templates.end() )
        return it->second.get();

    auto pk = m_packages.find( key );

    if( pk == m_packages.end() )
        return nullptr;

    auto fp = std::make_unique<OFootprint>( makeTemplate( *pk->second, aPackage ) );
    const OFootprint* ptr = fp.get();
    m_templates.emplace( key, std::move( fp ) );
    return ptr;
}


OFootprint BoardConverter::makeTemplate( const XmlNode& aPackage, const std::string& aName )
{
    OFootprint fp;
    fp.libId = aName;
    fp.ref.layer = "F.SilkS";
    fp.ref.hidden = true;
    fp.ref.size = fp.value.size = 1.27 * NM_PER_MM;
    fp.ref.keepUpright = fp.value.keepUpright = true;
    fp.value.layer = kicadLayer( E_TVALUES );
    fp.value.hidden = true;

    if( fp.value.layer.empty() )
        fp.value.layer = "F.Fab";

    for( const XmlNode& it : aPackage.children )
    {
        if( it.name == "description" )
            fp.descr = it.text;
        else if( it.name == "wire" )
        {
            std::string layer = kicadLayer( AttrInt( it, "layer", -1 ) );
            OShape      s;

            if( !layer.empty() && wireShape( it, layer, s ) )
                fp.shapes.push_back( s );
        }
        else if( it.name == "pad" )
            packagePad( fp, it );
        else if( it.name == "smd" )
            packageSmd( fp, it );
        else if( it.name == "text" )
            packageText( fp, it );
        else if( it.name == "rectangle" )
            packageRect( fp, it );
        else if( it.name == "polygon" )
            packagePolygon( fp, it );
        else if( it.name == "circle" )
            packageCircle( fp, it );
        else if( it.name == "hole" )
            packageHole( fp, it );
    }

    return fp;
}


void BoardConverter::packagePad( OFootprint& fp, const XmlNode& e ) const
{
    OPad   p;
    int    shape = PS_UNDEF;
    double drill = kiRound( AttrNm( e, "drill" ) );

    p.number = e.Get( "name" );
    p.pos = AttrXY( e, "x", "y" );
    p.attr = OPad::PTH;
    p.drill = drill;
    p.allCopper = true;

    // the template is on the front, so the "first" and "top" rules apply
    if( AttrBool( e, "first", false ) && m_rules.psFirst != PS_UNDEF )
        shape = m_rules.psFirst;
    else if( m_rules.psTop != PS_UNDEF )
        shape = m_rules.psTop;

    if( AttrBool( e, "stop", true ) )
        p.layers = { "*.Mask" };

    int eshape = PS_ROUND;
    std::string s = e.Get( "shape" );

    if( s == "square" )
        eshape = PS_SQUARE;
    else if( s == "octagon" )
        eshape = PS_OCTAGON;
    else if( s == "long" )
        eshape = PS_LONG;
    else if( s == "offset" )
        eshape = PS_OFFSET;

    if( shape == PS_ROUND || shape == PS_SQUARE || shape == PS_OCTAGON )
        eshape = shape;

    switch( eshape )
    {
    case PS_OCTAGON: p.shape = "rect"; p.chamferAll = true; break;
    case PS_LONG:
    case PS_OFFSET: p.shape = "oval"; break;
    case PS_SQUARE: p.shape = "rect"; break;
    default: p.shape = "circle"; break;
    }

    double diameter = AttrNm( e, "diameter" );

    if( diameter > 0 )
    {
        diameter = kiRound( diameter );
    }
    else
    {
        double annulus = clampEagle( m_rules.rlMinPadTop, drill * m_rules.rvPadTop, m_rules.rlMaxPadTop );
        diameter = kiRound( drill + 2 * annulus );
    }

    p.sx = p.sy = diameter;

    if( p.shape == "oval" )
    {
        p.sx = std::trunc( p.sx * ( 100 + m_rules.psElongationLong ) / 100 );

        if( eshape == PS_OFFSET )
            p.offX = kiRound( ( p.sx - p.sy ) / 2.0 );
    }

    p.angle = AttrRot( e ).degrees;

    // solder mask margin from the rules, on KiCad's default pad size (as its importer does)
    p.maskMargin = std::trunc( clampEagle( m_rules.mlMinStopFrame, std::trunc( m_rules.mvStopFrame * 1524000.0 ),
                                           m_rules.mlMaxStopFrame ) );

    // design rule minimum annular ring for round through-hole pads
    if( p.shape == "circle" && !p.chamferAll && m_rules.rlMinPadTop != 0.0 )
    {
        double minSize = drill + m_rules.rlMinPadTop * 2;

        if( p.sx < minSize )
            p.sx = p.sy = std::trunc( minSize );
    }

    if( p.sx > 0 && p.sy > 0 && drill > 0 )
        fp.pads.push_back( p );
    else
        warn( TrF( "Eagle pad {0} without size or hole skipped", { p.number } ) );
}


void BoardConverter::packageSmd( OFootprint& fp, const XmlNode& e ) const
{
    std::string layer = kicadLayer( AttrInt( e, "layer", -1 ) );
    double      dx = kiRound( AttrNm( e, "dx" ) ), dy = kiRound( AttrNm( e, "dy" ) );

    if( !isCopper( layer ) || dx == 0 || dy == 0 )
        return;

    OPad p;
    p.number = e.Get( "name" );
    p.pos = AttrXY( e, "x", "y" );
    p.attr = OPad::SMD;
    p.shape = "rect";
    p.sx = dx;
    p.sy = dy;
    p.maskMargin = std::trunc( clampEagle( m_rules.mlMinStopFrame, std::trunc( m_rules.mvStopFrame * 1524000.0 ),
                                           m_rules.mlMaxStopFrame ) );

    bool stop = AttrBool( e, "stop", true );
    bool cream = AttrBool( e, "cream", true );

    if( layer == "F.Cu" || layer == "B.Cu" )
    {
        std::string side( 1, layer[0] );
        p.layers.push_back( layer );

        if( stop )
            p.layers.push_back( side + ".Mask" );

        if( cream )
            p.layers.push_back( side + ".Paste" );
    }
    else
    {
        p.layers.push_back( layer );
    }

    double minSize = std::min( dx, dy );
    double roundRadius = clampEagle( m_rules.srMinRoundness * 2, std::trunc( minSize * m_rules.srRoundness ),
                                     m_rules.srMaxRoundness * 2 );

    if( e.Has( "roundness" ) || roundRadius > 0 )
    {
        double ratio = roundRadius / minSize / 2.0;

        if( e.Has( "roundness" ) )
            ratio = std::fmax( AttrInt( e, "roundness", 0 ) / 200.0, ratio );

        p.shape = "roundrect";
        p.rratio = ratio;
    }

    p.angle = AttrRot( e ).degrees;
    p.pasteMargin = -clampEagle( m_rules.mlMinCreamFrame, std::trunc( m_rules.mvCreamFrame * minSize ),
                                 m_rules.mlMaxCreamFrame );
    fp.pads.push_back( p );
}


void BoardConverter::packageHole( OFootprint& fp, const XmlNode& e ) const
{
    double drill = kiRound( AttrNm( e, "drill" ) );

    if( drill <= 0 )
        return;

    OPad p;
    p.attr = OPad::NPTH;
    p.pos = AttrXY( e, "x", "y" );
    p.sx = p.sy = p.drill = drill;
    p.allCopper = true;
    p.layers = { "*.Mask" };
    fp.pads.push_back( p );
}


void BoardConverter::packageText( OFootprint& fp, const XmlNode& e ) const
{
    std::string layer = kicadLayer( AttrInt( e, "layer", -1 ) );

    if( layer.empty() )
        return;

    std::string up = Upper( e.text );
    OText       t = plainText( e, layer );
    OText*      target;

    if( up == ">NAME" && !fp.hasRef )
    {
        fp.hasRef = true;
        target = &fp.ref;
        t.text = "REF**";
    }
    else if( up == ">VALUE" && !fp.hasValue )
    {
        fp.hasValue = true;
        target = &fp.value;
        t.text = fp.libId;
    }
    else
    {
        fp.texts.push_back( OText() );
        target = &fp.texts.back();
    }

    t.angle = t.defAngle;
    t.mirror = t.defMirror;
    t.keepUpright = false;
    t.hidden = false;
    *target = t;
}


void BoardConverter::packageRect( OFootprint& fp, const XmlNode& e ) const
{
    int el = AttrInt( e, "layer", -1 );
    P2  a = AttrXY( e, "x1", "y1" ), b = AttrXY( e, "x2", "y2" );
    Rot r = AttrRot( e );
    std::vector<P2> pts = { a, P2 { b.x, a.y }, b, P2 { a.x, b.y } };

    if( r.degrees != 0.0 )
    {
        P2 c { ( a.x + b.x ) / 2, ( a.y + b.y ) / 2 };

        for( P2& q : pts )
        {
            P2 d = RotateKi( P2 { q.x - c.x, q.y - c.y }, r.degrees );
            q = P2 { c.x + std::round( d.x ), c.y + std::round( d.y ) };
        }
    }

    OZone z;

    if( keepoutZone( el, z ) )
    {
        z.outline = pts;
        fp.zones.push_back( z );
        return;
    }

    std::string layer = kicadLayer( el );

    if( layer.empty() )
        return;

    OShape s;
    s.kind = OShape::POLY;
    s.pts = pts;
    s.filled = true;
    s.width = 0;
    s.layer = layer;
    fp.shapes.push_back( s );
}


void BoardConverter::packagePolygon( OFootprint& fp, const XmlNode& e ) const
{
    int             el = AttrInt( e, "layer", -1 );
    std::string     layer = kicadLayer( el );
    std::vector<P2> pts = PolygonPoints( e );

    if( pts.empty() )
        return;

    OZone z;

    if( keepoutZone( el, z ) || ( e.Get( "pour" ) == "cutout" && !layer.empty() ) )
    {
        if( !z.ruleArea )
        {
            z.ruleArea = true;
            z.noPour = true;
            z.layers = { layer };
        }

        z.outline = pts;
        fp.zones.push_back( z );
        return;
    }

    if( layer.empty() )
        return;

    OShape s;
    s.kind = OShape::POLY;
    s.pts = InflatePolygon( pts, std::trunc( kiRound( AttrNm( e, "width" ) ) / 2 ) );
    s.filled = true;
    s.width = 0;
    s.layer = layer;

    if( s.pts.size() >= 3 )
        fp.shapes.push_back( s );
}


void BoardConverter::packageCircle( OFootprint& fp, const XmlNode& e ) const
{
    int    el = AttrInt( e, "layer", -1 );
    P2     c = AttrXY( e, "x", "y" );
    double w = kiRound( AttrNm( e, "width" ) );
    double r = kiRound( AttrNm( e, "radius" ) );
    OZone  z;

    if( keepoutZone( el, z ) )
    {
        z.outline = circlePolygon( c, r + std::floor( w / 2 ) );
        fp.zones.push_back( z );
        return;
    }

    std::string layer = kicadLayer( el );

    if( layer.empty() )
        return;

    OShape s;
    s.kind = OShape::CIRCLE;
    s.layer = layer;

    // a width of 0 means filled: KiCad draws a ring as wide as the radius
    if( w <= 0 )
    {
        w = r;
        r = std::trunc( r / 2 );
        s.filled = true;
    }

    s.a = c;
    s.b = P2 { c.x + r, c.y };
    s.width = w;
    fp.shapes.push_back( s );
}


void BoardConverter::place( OFootprint& fp, const XmlNode& e )
{
    Rot    rot = AttrRot( e );
    P2     pos = AttrXY( e, "x", "y" );
    double deg = rot.degrees;
    bool   mirror = rot.mirror;

    // KiCad: orientation deg (+180 and flipped top/bottom for mirrored parts)
    auto xf = [&]( const P2& p ) -> P2
    {
        P2 q = RotateKi( p, mirror ? deg + 180.0 : deg );
        return mirror ? P2 { pos.x + q.x, pos.y - q.y } : P2 { pos.x + q.x, pos.y + q.y };
    };

    auto flip = [&]( const std::string& aLayer ) { return mirror ? flipLayer( aLayer ) : aLayer; };

    auto sideSpecific = []( const std::string& l )
    {
        return l.size() > 2 && l[1] == '.' && ( l[0] == 'F' || l[0] == 'B' );
    };

    fp.pos = pos;
    fp.back = mirror;
    fp.angle = mirror ? Normalize180( -Normalize180( deg + 180.0 ) ) : Normalize180( deg );

    for( OPad& p : fp.pads )
    {
        p.pos = xf( p.pos );
        p.angle = mirror ? -( p.angle + deg + 180.0 ) : p.angle + deg;

        for( std::string& l : p.layers )
        {
            if( l != "*.Mask" )
                l = flip( l );
        }
    }

    for( OShape& s : fp.shapes )
    {
        s.a = xf( s.a );
        s.m = xf( s.m );
        s.b = xf( s.b );

        for( P2& q : s.pts )
            q = xf( q );

        s.layer = flip( s.layer );
    }

    for( OZone& z : fp.zones )
    {
        for( P2& q : z.outline )
            q = xf( q );

        for( std::string& l : z.layers )
            l = flip( l );
    }

    for( OText& t : fp.texts )
    {
        t.pos = xf( t.pos );
        t.angle = mirror ? Normalize360( 180.0 - ( t.angle + deg + 180.0 ) ) : Normalize360( t.angle + deg );

        if( mirror && sideSpecific( t.layer ) )
            t.mirror = !t.mirror;

        t.layer = flip( t.layer );
    }

    // references and values: placed like the rest, then turned as Eagle shows them
    std::string name = e.Get( "name" );
    std::string reference = name;

    if( reference.empty() || std::isdigit( (unsigned char) reference[0] ) )
        reference = "UNK" + reference;

    if( reference[0] == '#' )
        reference = "UNK" + reference;

    if( !std::isdigit( (unsigned char) reference.back() ) )
        reference += "0";

    std::string value = e.Get( "value" );
    bool        smashed = AttrBool( e, "smashed", false );
    const XmlNode* nameAttr = nullptr;
    const XmlNode* valueAttr = nullptr;

    fp.ref.text = reference;
    fp.value.text = value;
    fp.ref.hidden = !fp.hasRef;
    fp.value.hidden = !fp.hasValue;

    if( smashed )
    {
        fp.ref.hidden = true;
        fp.value.hidden = true;

        for( const XmlNode& a : e.children )
        {
            if( a.name != "attribute" )
                continue;

            std::string an = a.Get( "name" );
            std::string display = a.Get( "display", "value" );

            if( an == "NAME" )
            {
                nameAttr = &a;

                if( !a.Has( "display" ) )
                    fp.ref.hidden = false;
                else if( display == "off" )
                    fp.ref.hidden = true;
                else if( display == "name" )
                {
                    if( fp.hasRef )
                    {
                        fp.ref.text = "NAME";
                        fp.ref.hidden = false;
                    }
                }
                else if( display == "both" )
                {
                    if( fp.hasRef )
                        fp.ref.hidden = false;

                    fp.ref.text = "NAME = " + name;
                }
                else if( fp.hasRef )
                {
                    fp.ref.hidden = false;
                }
            }
            else if( an == "VALUE" )
            {
                valueAttr = &a;

                if( !a.Has( "display" ) )
                    fp.value.hidden = false;
                else if( display == "off" )
                    fp.value.hidden = true;
                else if( display == "name" )
                {
                    if( fp.hasValue )
                        fp.value.hidden = false;

                    fp.value.text = "VALUE";
                }
                else if( display == "both" )
                {
                    if( fp.hasValue )
                        fp.value.hidden = false;

                    fp.value.text = "VALUE = " + value;
                }
                else if( fp.hasValue )
                {
                    fp.value.hidden = false;
                }
            }
        }
    }

    for( int which = 0; which < 2; ++which )
    {
        OText&         t = which == 0 ? fp.ref : fp.value;
        const XmlNode* attr = which == 0 ? nameAttr : valueAttr;

        // moved with the footprint first
        t.pos = xf( t.pos );
        t.layer = flip( t.layer );

        if( attr )
        {
            const XmlNode& a = *attr;

            if( a.Has( "value" ) && !( which == 1 && a.Get( "display", "value" ) == "both" ) )
                t.text = a.Get( "value" );

            if( which == 1 && a.Get( "display", "value" ) == "both" )
                t.text = "VALUE = " + a.Get( "value", value );

            if( a.Has( "x" ) && a.Has( "y" ) )
                t.pos = AttrXY( a, "x", "y" );

            double ratio = AttrDouble( a, "ratio", 8.0 );
            double thickness = kiRound( t.size * ratio / 100.0 );
            t.thickness = thickness;

            if( a.Has( "size" ) )
                t.size = kiRound( AttrNm( a, "size" ) ) - thickness;

            int align = a.Has( "align" ) ? ParseAlign( a.Get( "align" ) ) : ALIGN_BOTTOM_LEFT;
            Rot r = AttrRot( a );
            alignText( t, align, r.degrees, r.mirror, r.spin );
        }
        else if( which == 0 ? fp.hasRef : fp.hasValue )
        {
            alignText( t, t.align, t.defAngle, t.defMirror, t.defSpin, deg, mirror, rot.spin );
        }
        else
        {
            // not in the package: KiCad's hidden default field, turned with the footprint
            t.angle = Normalize360( fp.angle );
        }
    }

    // nets of the pads
    for( OPad& p : fp.pads )
    {
        auto it = m_padNets.find( name + '\x02' + p.number );

        if( it != m_padNets.end() )
            p.net = it->second;
    }
}


void BoardConverter::loadElements( const XmlNode* aElements )
{
    if( !aElements )
        return;

    for( const XmlNode& e : aElements->children )
    {
        if( e.name != "element" )
            continue;

        std::string       libKey = LibraryKey( e.Get( "library" ), e.Get( "library_urn" ) );
        std::string       package = LegalFileName( e.Get( "package" ) );
        const OFootprint* tpl = footprintTemplate( libKey, package );

        if( !tpl )
        {
            warn( TrF( "Eagle element {0}: package {1} is not in library {2}",
                       { e.Get( "name" ), package, e.Get( "library" ) } ) );
            continue;
        }

        OFootprint fp = *tpl;
        place( fp, e );
        m_footprints.push_back( std::move( fp ) );
    }
}


// ------------------------------------------------------------------------------------------
// Writing
// ------------------------------------------------------------------------------------------

std::string num( double aNm )
{
    return FormatNumber( std::round( aNm ) / NM_PER_MM );
}

std::string ang( double aDeg )
{
    return FormatNumber( aDeg );
}

std::string xy( const P2& p )
{
    return num( p.x ) + " " + num( p.y );
}

/// A board point in the frame of a footprint (as KiCad files store footprint children).
P2 local( const P2& p, const OFootprint* aFp )
{
    if( !aFp )
        return p;

    P2 d = RotateKi( P2 { p.x - aFp->pos.x, p.y - aFp->pos.y }, -aFp->angle );
    return d;
}


void BoardConverter::writeHeader( std::string& s ) const
{
    s += "(kicad_pcb\n(version 20260206)\n(generator \"netloom\")\n(generator_version \"eagle\")\n"
         "(general (thickness 1.6) (legacy_teardrops no))\n(paper \"A4\")\n(layers\n";
    s += "(0 \"F.Cu\" signal)\n";

    for( int i = 1; i <= m_boardCopper - 2; ++i )
        s += "(" + std::to_string( 2 * i + 2 ) + " \"In" + std::to_string( i ) + ".Cu\" signal)\n";

    s += "(2 \"B.Cu\" signal)\n"
         "(9 \"F.Adhes\" user \"F.Adhesive\")\n(11 \"B.Adhes\" user \"B.Adhesive\")\n"
         "(13 \"F.Paste\" user)\n(15 \"B.Paste\" user)\n"
         "(5 \"F.SilkS\" user \"F.Silkscreen\")\n(7 \"B.SilkS\" user \"B.Silkscreen\")\n"
         "(1 \"F.Mask\" user)\n(3 \"B.Mask\" user)\n"
         "(17 \"Dwgs.User\" user \"User.Drawings\")\n(19 \"Cmts.User\" user \"User.Comments\")\n"
         "(21 \"Eco1.User\" user \"User.Eco1\")\n(23 \"Eco2.User\" user \"User.Eco2\")\n"
         "(25 \"Edge.Cuts\" user)\n(27 \"Margin\" user)\n"
         "(31 \"F.CrtYd\" user \"F.Courtyard\")\n(29 \"B.CrtYd\" user \"B.Courtyard\")\n"
         "(35 \"F.Fab\" user)\n(33 \"B.Fab\" user)\n";

    for( int u = 1; u <= 9; ++u )
    {
        std::string n = "User." + std::to_string( u );

        if( m_usedUserLayers.count( n ) )
            s += "(" + std::to_string( 37 + 2 * u ) + " \"" + n + "\" user)\n";
    }

    s += ")\n(setup (pad_to_mask_clearance 0) (allow_soldermask_bridges_in_footprints no))\n";
}


void BoardConverter::writeText( std::string& s, const OText& t, const char* aHead, const std::string& aField,
                                const OFootprint* aFp ) const
{
    s += std::string( "(" ) + aHead + " ";

    if( !aField.empty() )
        s += QuoteString( aField ) + " ";

    s += QuoteString( t.text ) + " (at " + xy( local( t.pos, aFp ) ) + " " + ang( Normalize360( t.angle ) ) + ")";

    if( aFp && !t.keepUpright )
        s += " (unlocked yes)";

    s += " (layer " + QuoteString( t.layer ) + ")";

    if( t.hidden )
        s += " (hide yes)";

    int h, v;
    AlignToJustify( t.align, h, v );
    s += " (effects (font (size " + num( t.size ) + " " + num( t.size ) + ") (thickness " + num( t.thickness ) + "))";

    if( h != 0 || v != 0 || t.mirror )
    {
        s += " (justify";

        if( h < 0 )
            s += " left";
        else if( h > 0 )
            s += " right";

        if( v < 0 )
            s += " top";
        else if( v > 0 )
            s += " bottom";

        if( t.mirror )
            s += " mirror";

        s += ")";
    }

    s += "))\n";
}


void BoardConverter::writeShape( std::string& s, const OShape& g, const OFootprint* aFp ) const
{
    const char* pre = aFp ? "fp_" : "gr_";
    std::string stroke = " (stroke (width " + num( g.width ) + ") (type solid))";

    switch( g.kind )
    {
    case OShape::LINE:
        s += std::string( "(" ) + pre + "line (start " + xy( local( g.a, aFp ) ) + ") (end " + xy( local( g.b, aFp ) )
             + ")" + stroke;
        break;

    case OShape::ARC:
        s += std::string( "(" ) + pre + "arc (start " + xy( local( g.a, aFp ) ) + ") (mid " + xy( local( g.m, aFp ) )
             + ") (end " + xy( local( g.b, aFp ) ) + ")" + stroke;
        break;

    case OShape::CIRCLE:
        s += std::string( "(" ) + pre + "circle (center " + xy( local( g.a, aFp ) ) + ") (end "
             + xy( local( g.b, aFp ) ) + ")" + stroke + ( g.filled ? " (fill yes)" : " (fill no)" );
        break;

    case OShape::POLY:
        s += std::string( "(" ) + pre + "poly (pts";

        for( const P2& p : g.pts )
            s += " (xy " + xy( local( p, aFp ) ) + ")";

        s += ")" + stroke + ( g.filled ? " (fill yes)" : " (fill no)" );
        break;
    }

    s += " (layer " + QuoteString( g.layer ) + "))\n";
}


void BoardConverter::writePad( std::string& s, const OPad& p, const OFootprint& fp ) const
{
    const char* type = p.attr == OPad::PTH ? "thru_hole" : p.attr == OPad::NPTH ? "np_thru_hole" : "smd";
    std::string shape = p.chamferAll || p.shape == "roundrect" ? "roundrect" : p.shape;

    s += "(pad " + QuoteString( p.number ) + " " + type + " " + shape + " (at " + xy( local( p.pos, &fp ) ) + " "
         + ang( Normalize360( p.angle ) ) + ") (size " + num( p.sx ) + " " + num( p.sy ) + ")";

    if( p.attr != OPad::SMD )
    {
        s += " (drill " + num( p.drill );

        if( p.offX != 0.0 )
            s += " (offset " + num( p.offX ) + " 0)";

        s += ")";
    }

    s += " (layers";

    if( p.allCopper )
        s += " \"*.Cu\"";

    for( const std::string& l : p.layers )
        s += " " + QuoteString( l );

    s += ")";

    if( p.chamferAll )
        s += " (roundrect_rratio 0) (chamfer_ratio 0.292893) (chamfer top_left top_right bottom_left bottom_right)";
    else if( p.shape == "roundrect" )
        s += " (roundrect_rratio " + FormatNumber( p.rratio ) + ")";

    if( !p.net.empty() )
        s += " (net " + QuoteString( p.net ) + ")";

    if( p.attr != OPad::NPTH )
        s += " (solder_mask_margin " + num( p.maskMargin ) + ")";

    if( p.attr == OPad::SMD )
        s += " (solder_paste_margin " + num( p.pasteMargin ) + ")";

    s += ")\n";
}


void BoardConverter::writeZone( std::string& s, const OZone& z, const OFootprint* ) const
{
    if( z.outline.size() < 3 )
        return;

    s += "(zone";

    if( !z.net.empty() )
        s += " (net " + QuoteString( z.net ) + ")";

    if( z.allCopper )
    {
        s += " (layers \"F.Cu\"";

        for( int i = 1; i <= m_boardCopper - 2; ++i )
            s += " \"In" + std::to_string( i ) + ".Cu\"";

        s += " \"B.Cu\")";
    }
    else if( z.layers.size() == 1 )
        s += " (layer " + QuoteString( z.layers[0] ) + ")";
    else
    {
        s += " (layers";

        for( const std::string& l : z.layers )
            s += " " + QuoteString( l );

        s += ")";
    }

    s += " (hatch edge 0.5)";

    if( z.priority > 0 )
        s += " (priority " + std::to_string( z.priority ) + ")";

    s += " (connect_pads (clearance " + num( z.clearance ) + ")) (min_thickness " + num( z.minThickness ) + ")";

    if( !z.ruleArea && ( z.thermal > 0 || z.hatch || z.keepIslands ) )
    {
        s += " (fill";

        if( z.hatch )
            s += " (mode hatch) (hatch_thickness " + num( z.hatchWidth ) + ") (hatch_gap " + num( z.hatchGap )
                 + ") (hatch_orientation 0)";

        if( z.thermal > 0 )
            s += " (thermal_gap " + num( z.thermal ) + ") (thermal_bridge_width " + num( z.thermal ) + ")";

        if( z.keepIslands )
            s += " (island_removal_mode 1)";

        s += ")";
    }

    if( z.ruleArea )
    {
        s += std::string( " (keepout (tracks " ) + ( z.noTracks ? "not_allowed" : "allowed" ) + ") (vias "
             + ( z.noVias ? "not_allowed" : "allowed" ) + ") (pads " + ( z.noPads ? "not_allowed" : "allowed" )
             + ") (copperpour " + ( z.noPour ? "not_allowed" : "allowed" ) + ") (footprints allowed))";
    }

    s += " (polygon (pts";

    for( const P2& p : z.outline )
        s += " (xy " + xy( p ) + ")";

    s += "))";

    // a zone on a drawing layer is filled with its outline: show it that way
    if( z.fillOutline && z.layers.size() == 1 )
    {
        s += " (filled_polygon (layer " + QuoteString( z.layers[0] ) + ") (pts";

        for( const P2& p : z.outline )
            s += " (xy " + xy( p ) + ")";

        s += "))";
    }

    s += ")\n";
}


void BoardConverter::writeFootprint( std::string& s, const OFootprint& fp ) const
{
    s += "(footprint " + QuoteString( fp.libId ) + " (layer " + ( fp.back ? "\"B.Cu\"" : "\"F.Cu\"" ) + ") (at "
         + xy( fp.pos ) + " " + ang( fp.angle ) + ")\n";

    if( !fp.descr.empty() )
        s += "(descr " + QuoteString( fp.descr ) + ")\n";

    writeText( s, fp.ref, "property", "Reference", &fp );
    writeText( s, fp.value, "property", "Value", &fp );

    for( const OText& t : fp.texts )
        writeText( s, t, "fp_text user", std::string(), &fp );

    for( const OShape& g : fp.shapes )
        writeShape( s, g, &fp );

    for( const OPad& p : fp.pads )
        writePad( s, p, fp );

    for( const OZone& z : fp.zones )
        writeZone( s, z, &fp );

    s += ")\n";
}


std::string BoardConverter::Convert( const XmlNode& aRoot )
{
    if( aRoot.name != "eagle" )
        throw ParseError( Tr( "This is not an Eagle file" ), 0 );

    const XmlNode* drawing = aRoot.Child( "drawing" );
    const XmlNode* board = drawing ? drawing->Child( "board" ) : nullptr;

    if( !board )
    {
        if( drawing && drawing->Child( "schematic" ) )
            throw ParseError( Tr( "This is an Eagle schematic, not a board" ), 0 );

        throw ParseError( Tr( "This Eagle file has no board" ), 0 );
    }

    loadRules( board->Child( "designrules" ) );
    loadLayers( drawing->Child( "layers" ) );
    loadPlain( board->Child( "plain" ) );
    loadSignals( board->Child( "signals" ) );
    loadLibraries( board->Child( "libraries" ) );
    loadElements( board->Child( "elements" ) );

    auto noteLayer = [&]( const std::string& l )
    {
        if( l.compare( 0, 5, "User." ) == 0 )
            m_usedUserLayers.insert( l );
    };

    for( const OShape& g : m_shapes )
        noteLayer( g.layer );

    for( const OText& t : m_texts )
        noteLayer( t.layer );

    for( const OFootprint& fp : m_footprints )
    {
        for( const OShape& g : fp.shapes )
            noteLayer( g.layer );

        for( const OText& t : fp.texts )
            noteLayer( t.layer );
    }

    std::string s;
    s.reserve( 1 << 20 );
    writeHeader( s );

    for( const OFootprint& fp : m_footprints )
        writeFootprint( s, fp );

    for( const OShape& g : m_shapes )
        writeShape( s, g, nullptr );

    for( const OText& t : m_texts )
        writeText( s, t, "gr_text", std::string(), nullptr );

    for( const OTrack& t : m_tracks )
    {
        if( t.arc )
            s += "(arc (start " + xy( t.a ) + ") (mid " + xy( t.m ) + ") (end " + xy( t.b ) + ")";
        else
            s += "(segment (start " + xy( t.a ) + ") (end " + xy( t.b ) + ")";

        s += " (width " + num( t.width ) + ") (layer " + QuoteString( t.layer ) + ") (net " + QuoteString( t.net )
             + "))\n";
    }

    for( const OVia& v : m_vias )
    {
        s += "(via ";

        if( !v.type.empty() )
            s += v.type + " ";

        s += "(at " + xy( v.pos ) + ") (size " + num( v.size ) + ") (drill " + num( v.drill ) + ") (layers "
             + QuoteString( v.top ) + " " + QuoteString( v.bottom ) + ") (net " + QuoteString( v.net ) + "))\n";
    }

    for( const OZone& z : m_zones )
        writeZone( s, z, nullptr );

    s += ")\n";
    return s;
}

} // anonymous namespace


EagleKind EagleFileKind( const char* aData, size_t aLen )
{
    if( !aData || XmlRootName( aData, aLen ) != "eagle" )
        return EagleKind::NONE;

    std::string_view v( aData, aLen );
    size_t           drawing = v.find( "<drawing" );

    if( drawing == std::string_view::npos )
        return EagleKind::NONE;

    // the first section after the layer table tells the kind
    size_t sch = v.find( "<schematic", drawing );
    size_t brd = v.find( "<board", drawing );
    size_t lbr = v.find( "<library", drawing );

    size_t first = std::min( { sch, brd, lbr } );

    if( first == std::string_view::npos )
        return EagleKind::NONE;

    if( first == sch )
        return EagleKind::SCHEMATIC;

    if( first == brd )
        return EagleKind::BOARD;

    return EagleKind::LIBRARY;
}


std::string EagleBoardToKicad( const char* aData, size_t aLen, std::vector<std::string>& aWarnings )
{
    XmlNode        root = ParseXml( aData, aLen );
    BoardConverter conv( aWarnings );
    return conv.Convert( root );
}


void LoadEagleBoard( Board& aBoard, const char* aData, size_t aLen )
{
    std::vector<std::string> warnings;
    std::string              text = EagleBoardToKicad( aData, aLen, warnings );

    LoadBoard( aBoard, text.data(), text.size() );

    std::string version;
    std::string_view v( aData, std::min<size_t>( aLen, 4096 ) );
    size_t           p = v.find( "<eagle version=\"" );

    if( p != std::string_view::npos )
    {
        size_t q = v.find( '"', p + 16 );

        if( q != std::string_view::npos )
            version = std::string( v.substr( p + 16, q - p - 16 ) );
    }

    aBoard.generator = "eagle";
    aBoard.generatorVersion = version;

    for( const std::string& w : warnings )
    {
        if( aBoard.warnings.size() >= 40 )
            break;

        aBoard.warnings.push_back( w );
    }
}

} // namespace kp
