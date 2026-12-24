/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Schematic electrical rule check (ERC), matching KiCad 10 behaviour.
 */
#include "sch_erc.h"

#include "i18n.h"
#include "json.h"
#include "sexpr.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

namespace kp
{

namespace
{

struct ErcCodeInfo
{
    const char* key;
    const char* title;
    ErcSeverity severity;
};

const ErcCodeInfo ERC_CODES[] = {
    { "pin_not_connected", N_( "Pin not connected" ), ErcSeverity::ERROR },
    { "no_connect_connected", N_( "A pin with a \"no connection\" flag is connected" ), ErcSeverity::WARNING },
    { "no_connect_dangling", N_( "Unconnected \"no connection\" flag" ), ErcSeverity::WARNING },
    { "label_dangling", N_( "Label not connected" ), ErcSeverity::ERROR },
    { "isolated_pin_label", N_( "Label connected to only one pin" ), ErcSeverity::WARNING },
    { "unconnected_wire_endpoint", N_( "Unconnected wire endpoint" ), ErcSeverity::WARNING },
    { "wire_dangling", N_( "Wires not connected to anything" ), ErcSeverity::ERROR },
    { "pin_to_pin", N_( "Pin to pin conflict" ), ErcSeverity::ERROR },
    { "pin_not_driven", N_( "Input pin not driven by any Output pins" ), ErcSeverity::ERROR },
    { "power_pin_not_driven", N_( "Input Power pin not driven by any Output Power pins" ), ErcSeverity::ERROR },
    { "hier_label_mismatch", N_( "Hierarchical label mismatch" ), ErcSeverity::ERROR },
    { "similar_labels", N_( "Labels are similar (lower/upper case difference only)" ), ErcSeverity::WARNING },
    { "multiple_net_names", N_( "Multiple net names on the same net" ), ErcSeverity::WARNING },
    { "different_unit_net", N_( "Symbol unit pins connected to different nets" ), ErcSeverity::ERROR },
    { "duplicate_reference", N_( "Duplicate symbol reference" ), ErcSeverity::ERROR },
    { "unannotated", N_( "Symbol not annotated" ), ErcSeverity::ERROR },
    { "endpoint_off_grid", N_( "Symbol pin or wire end off connection grid" ), ErcSeverity::WARNING },
    { "global_label_dangling", N_( "Global label not connected" ), ErcSeverity::WARNING },
    { "single_global_label", N_( "Global label only appears once in the schematic" ), ErcSeverity::IGNORE },
    { "missing_unit", N_( "Symbol has unplaced units" ), ErcSeverity::WARNING },
};

static_assert( sizeof( ERC_CODES ) / sizeof( ERC_CODES[0] ) == (size_t) ErcCode::COUNT, "erc code table" );

// KiCad 10 default 12x12 pin-to-pin matrix.
// Order: input, output, bidirectional, tri_state, passive, free, unspecified,
//        power_in, power_out, open_collector, open_emitter, no_connect.
const uint8_t DEFAULT_PIN_MAP[12][12] = {
    { 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 2 }, // input
    { 0, 2, 0, 1, 0, 0, 1, 0, 2, 2, 2, 2 }, // output
    { 0, 0, 0, 0, 0, 0, 1, 0, 1, 0, 1, 2 }, // bidirectional
    { 0, 1, 0, 0, 0, 0, 1, 1, 2, 1, 1, 2 }, // tri_state
    { 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 2 }, // passive
    { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2 }, // free
    { 1, 1, 1, 1, 1, 0, 1, 1, 1, 1, 1, 2 }, // unspecified
    { 0, 0, 0, 1, 0, 0, 1, 0, 0, 0, 0, 2 }, // power_in
    { 0, 2, 1, 2, 0, 0, 1, 0, 2, 2, 2, 2 }, // power_out
    { 0, 2, 0, 1, 0, 0, 1, 0, 2, 0, 0, 2 }, // open_collector
    { 0, 2, 1, 1, 0, 0, 1, 0, 2, 0, 0, 2 }, // open_emitter
    { 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2 }, // no_connect
};

/// Index into KiCad's 12x12 pin_map for a kp::PinType.
int pinMapIndex( PinType aType )
{
    switch( aType )
    {
    case PinType::INPUT: return 0;
    case PinType::OUTPUT: return 1;
    case PinType::BIDI: return 2;
    case PinType::TRISTATE: return 3;
    case PinType::PASSIVE: return 4;
    case PinType::FREE: return 5;
    case PinType::UNSPECIFIED: return 6;
    case PinType::POWER_IN: return 7;
    case PinType::POWER_OUT: return 8;
    case PinType::OPEN_COLLECTOR: return 9;
    case PinType::OPEN_EMITTER: return 10;
    case PinType::NO_CONNECT: return 11;
    }

    return 6;
}

/// Translated name of a PinType (reusing core.tsv keys).
const char* pinTypeText( PinType aType )
{
    switch( aType )
    {
    case PinType::INPUT: return Tr( "Input" );
    case PinType::OUTPUT: return Tr( "Output" );
    case PinType::BIDI: return Tr( "Bidirectional" );
    case PinType::TRISTATE: return Tr( "Tri-state" );
    case PinType::PASSIVE: return Tr( "Passive" );
    case PinType::UNSPECIFIED: return Tr( "Unspecified" );
    case PinType::POWER_IN: return Tr( "Power input" );
    case PinType::POWER_OUT: return Tr( "Power output" );
    case PinType::OPEN_COLLECTOR: return Tr( "Open collector" );
    case PinType::OPEN_EMITTER: return Tr( "Open emitter" );
    case PinType::NO_CONNECT: return Tr( "Not connected" );
    case PinType::FREE: return Tr( "Free" );
    }

    return Tr( "Unspecified" );
}

/// Translated name of a PinShape.
const char* pinShapeText( PinShape aShape )
{
    switch( aShape )
    {
    case PinShape::LINE: return Tr( "Line" );
    case PinShape::INVERTED: return Tr( "Inverted" );
    case PinShape::CLOCK: return Tr( "Clock" );
    case PinShape::INVERTED_CLOCK: return Tr( "Inverted clock" );
    case PinShape::INPUT_LOW: return Tr( "Input low" );
    case PinShape::CLOCK_LOW: return Tr( "Clock low" );
    case PinShape::OUTPUT_LOW: return Tr( "Output low" );
    case PinShape::FALLING_EDGE_CLOCK: return Tr( "Falling edge clock" );
    case PinShape::NONLOGIC: return Tr( "Non-logic" );
    }

    return Tr( "Line" );
}

/// Unit letter ("A", "B", ..., "AA") matching SchematicShownReference.
std::string unitLetter( int aUnit )
{
    std::string s;
    int         u = std::max( 1, aUnit );

    do
    {
        --u;
        s.insert( s.begin(), (char) ( 'A' + u % 26 ) );
        u /= 26;
    } while( u > 0 );

    return s;
}

/// Quantize a millimetre coordinate to 0.1 um (KiCad schematic internal units).
int64_t q( double aMm )
{
    return (int64_t) std::llround( aMm * 1e4 );
}

/// Pack quantized (x, y) into a 64-bit hash key.
uint64_t pointKey( int64_t aX, int64_t aY )
{
    return ( (uint64_t) (uint32_t) (int32_t) aX << 32 ) | (uint32_t) (int32_t) aY;
}

/// Lower-case an ASCII string (case-folding for similar_labels).
std::string lowerAscii( const std::string& aText )
{
    std::string out = aText;

    for( char& c : out )
        c = (char) std::tolower( (unsigned char) c );

    return out;
}

/// Natural string comparison (e.g. "R2" < "R10", "#PWR08" < "#PWR0109").
int naturalCompare( const std::string& aA, const std::string& aB )
{
    size_t i = 0;
    size_t j = 0;

    while( i < aA.size() && j < aB.size() )
    {
        const unsigned char ca = (unsigned char) aA[i];
        const unsigned char cb = (unsigned char) aB[j];

        if( std::isdigit( ca ) && std::isdigit( cb ) )
        {
            size_t i0 = i;
            size_t j0 = j;

            while( i < aA.size() && std::isdigit( (unsigned char) aA[i] ) )
                ++i;

            while( j < aB.size() && std::isdigit( (unsigned char) aB[j] ) )
                ++j;

            size_t iz = i0;
            size_t jz = j0;

            while( iz < i && aA[iz] == '0' )
                ++iz;

            while( jz < j && aB[jz] == '0' )
                ++jz;

            const size_t lenA = i - iz;
            const size_t lenB = j - jz;

            if( lenA != lenB )
                return lenA < lenB ? -1 : 1;

            for( size_t k = 0; k < lenA; ++k )
            {
                if( aA[iz + k] != aB[jz + k] )
                    return aA[iz + k] < aB[jz + k] ? -1 : 1;
            }

            if( ( i - i0 ) != ( j - j0 ) )
                return ( i - i0 ) < ( j - j0 ) ? -1 : 1;

            continue;
        }

        if( ca != cb )
            return ca < cb ? -1 : 1;

        ++i;
        ++j;
    }

    if( i != aA.size() )
        return 1;

    if( j != aB.size() )
        return -1;

    return 0;
}

/// True if a coordinate is off a connection grid step (in 0.1 um internal units).
bool isOffGrid( double aCoord, int64_t aStepIu )
{
    if( aStepIu <= 0 )
        return false;

    int64_t v = std::llabs( q( aCoord ) );
    int64_t rem = v % aStepIu;
    return rem > 2 && ( aStepIu - rem ) > 2;
}

/// True if a point (x, y) is off the connection grid.
bool pointOffGrid( const Pt& aPt, int64_t aStepIu )
{
    return isOffGrid( aPt.x, aStepIu ) || isOffGrid( aPt.y, aStepIu );
}

/// Format a length in millimetres with 4 decimals (KiCad wire item description style).
std::string formatLen( double aMm )
{
    char buf[32];
    snprintf( buf, sizeof( buf ), "%.4f", aMm );
    return buf;
}

/// True if a LibPin is active for a placed symbol's unit and body style.
bool pinActive( const LibSymbol& aLib, const LibPin& aPin, int aUnit, int aBodyStyle )
{
    if( aPin.unit != 0 && aUnit != 0 && aPin.unit != aUnit )
        return false;

    if( aLib.bodyStyleCount > 1 && aPin.bodyStyle != 0 && aPin.bodyStyle != aBodyStyle )
        return false;

    return true;
}

/// True if a string looks like a 36-character UUID (xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx).
bool looksLikeUuid( const std::string& aText )
{
    if( aText.size() != 36 )
        return false;

    for( size_t i = 0; i < 36; ++i )
    {
        char c = aText[i];

        if( i == 8 || i == 13 || i == 18 || i == 23 )
        {
            if( c != '-' )
                return false;
        }
        else if( !std::isxdigit( (unsigned char) c ) )
        {
            return false;
        }
    }

    return true;
}

/// Extract a UUID from an exclusion token (either raw UUID or "/sheet-uuid/.../item-uuid").
std::string extractUuid( const std::string& aToken )
{
    static const char* NIL_UUID = "00000000-0000-0000-0000-000000000000";

    if( looksLikeUuid( aToken ) )
        return aToken == NIL_UUID ? std::string() : aToken;

    size_t slash = aToken.rfind( '/' );

    if( slash != std::string::npos )
    {
        std::string tail = aToken.substr( slash + 1 );

        if( looksLikeUuid( tail ) && tail != NIL_UUID )
            return tail;
    }

    return std::string();
}

/// Value field of a placed symbol on a sheet.
std::string symbolValue( const Schematic& aSch, const SheetNode& aNode, const SchSymbol& aSym )
{
    for( const SchField& f : aSym.fields )
    {
        if( f.name == "Value" )
            return aSch.FieldValue( aNode, aSym, f );
    }

    return std::string();
}

/// UUID of a placed symbol's pin (from symbol pin map, else symbol UUID).
std::string symbolPinUuid( const SchSymbol& aSym, const LibPin& aPin )
{
    auto it = aSym.pinUuids.find( aPin.number );

    if( it != aSym.pinUuids.end() && !it->second.empty() )
        return it->second;

    return aSym.uuid;
}

/// KiCad-style description of a symbol pin ("Symbol R1 Pin 2 [~, Passive, Line]").
std::string describePin( const std::string& aRef, const LibPin& aPin )
{
    const std::string type = pinTypeText( aPin.type );
    const std::string shape = pinShapeText( aPin.shape );
    const bool        hasName = !aPin.name.empty() && aPin.name != "~";

    if( !aPin.visible )
    {
        if( hasName )
            return TrF( "Symbol {0} Hidden pin {1} [{2}, {3}, {4}]", { aRef, aPin.number, aPin.name, type, shape } );

        return TrF( "Symbol {0} Hidden pin {1} [{2}, {3}]", { aRef, aPin.number, type, shape } );
    }

    if( hasName )
        return TrF( "Symbol {0} Pin {1} [{2}, {3}, {4}]", { aRef, aPin.number, aPin.name, type, shape } );

    return TrF( "Symbol {0} Pin {1} [{2}, {3}]", { aRef, aPin.number, type, shape } );
}

/// KiCad-style description of a symbol ("Symbol U1 [LM358]").
std::string describeSymbol( const std::string& aRef, const std::string& aVal )
{
    return TrF( "Symbol {0} [{1}]", { aRef, aVal } );
}

/// KiCad-style description of a wire or bus segment.
std::string describeWire( const SchLine& aLine )
{
    const double      dx = aLine.b.x - aLine.a.x;
    const double      dy = aLine.b.y - aLine.a.y;
    const double      len = std::hypot( dx, dy );
    const std::string lenStr = formatLen( len );

    if( aLine.kind == SchLine::BUS )
    {
        if( std::fabs( dy ) < 1e-4 )
            return TrF( "Horizontal Bus, length {0} mm", { lenStr } );

        if( std::fabs( dx ) < 1e-4 )
            return TrF( "Vertical Bus, length {0} mm", { lenStr } );

        return TrF( "Bus, length {0} mm", { lenStr } );
    }

    if( std::fabs( dy ) < 1e-4 )
        return TrF( "Horizontal Wire, length {0} mm", { lenStr } );

    if( std::fabs( dx ) < 1e-4 )
        return TrF( "Vertical Wire, length {0} mm", { lenStr } );

    return TrF( "Wire, length {0} mm", { lenStr } );
}

/// KiCad-style description of a schematic label.
std::string describeLabel( const SchLabel& aLabel )
{
    if( aLabel.kind == SchLabel::GLOBAL )
        return TrF( "Global Label '{0}'", { aLabel.text } );

    if( aLabel.kind == SchLabel::HIERARCHICAL )
        return TrF( "Hierarchical Label '{0}'", { aLabel.text } );

    return TrF( "Label '{0}'", { aLabel.text } );
}

/// KiCad-style description of a hierarchical sheet pin.
std::string describeSheetPin( const SchSheetPin& aPin )
{
    return TrF( "Hierarchical Sheet Pin '{0}'", { aPin.name } );
}

/// Check if a point (qx, qy) lies strictly in the interior of segment (ax, ay)-(bx, by).
bool pointOnSegmentInterior( int64_t aPx, int64_t aPy, int64_t aAx, int64_t aAy, int64_t aBx, int64_t aBy )
{
    if( ( aPx == aAx && aPy == aAy ) || ( aPx == aBx && aPy == aBy ) )
        return false;

    const double dx = (double) ( aBx - aAx );
    const double dy = (double) ( aBy - aAy );
    const double px = (double) ( aPx - aAx );
    const double py = (double) ( aPy - aAy );
    const double len2 = dx * dx + dy * dy;
    const double dot = px * dx + py * dy;

    if( len2 <= 0.0 || dot < 0.0 || dot > len2 )
        return false;

    const double cross = px * dy - py * dx;
    return cross * cross <= 3.0 * len2;
}

/// Disjoint-set union for local sheet wire islands.
struct UnionFind
{
    std::vector<int> parent;

    explicit UnionFind( size_t aN = 0 ) : parent( aN )
    {
        for( size_t i = 0; i < aN; ++i )
            parent[i] = (int) i;
    }

    int find( int aX )
    {
        while( parent[(size_t) aX] != aX )
        {
            parent[(size_t) aX] = parent[(size_t) parent[(size_t) aX]];
            aX = parent[(size_t) aX];
        }

        return aX;
    }

    void unite( int aA, int aB )
    {
        aA = find( aA );
        aB = find( aB );

        if( aA != aB )
            parent[(size_t) std::max( aA, aB )] = std::min( aA, aB );
    }
};

/// One active placed pin across the hierarchy.
struct PlacedPin
{
    int         sheet = 0;
    int         symbol = 0;
    int         pin = 0;
    int         flat = 0;
    int         net = -1;
    Pt          tip;
    std::string ref;
    std::string shownRef;
    std::string uuid;
    const LibSymbol* lib = nullptr;
    const LibPin*    libPin = nullptr;
    bool        isPowerSym = false;
    bool        isLocalPowerSym = false;
    bool        isGlobalHiddenPower = false;
};

/// One label instance across the hierarchy.
struct PlacedLabel
{
    int         sheet = 0;
    int         index = 0;
    int         net = -1;
    const SchLabel* label = nullptr;
};

/// One hierarchical sheet pin instance across the hierarchy.
struct PlacedSheetPin
{
    int                sheet = 0;
    int                sheetItem = 0;
    int                pinIndex = 0;
    int                flatIndex = 0;
    int                childSheet = -1;
    int                net = -1;
    const SchSheetPin* pin = nullptr;
};

/// Per-sheet geometric connectivity summary for local ERC checks.
struct SheetGeom
{
    std::vector<int> pinBase;
    std::vector<int> units;

    // For every quantized point on the sheet, what items sit at that point.
    struct PointItems
    {
        std::vector<int> wireEnds;   ///< line index (WIRE only)
        std::vector<int> busEnds;    ///< line index (BUS only)
        std::vector<int> wireMid;    ///< line index (WIRE interior)
        std::vector<int> busMid;     ///< line index (BUS interior)
        std::vector<int> pins;       ///< index into allPins
        std::vector<int> ncPins;     ///< index into allPins (PinType::NO_CONNECT)
        std::vector<int> labels;     ///< index into sc.labels (non-directive)
        std::vector<int> directives; ///< index into sc.labels (DIRECTIVE)
        std::vector<int> junctions;  ///< index into sc.junctions
        std::vector<int> noConnects; ///< index into sc.noConnects
        std::vector<int> sheetPins;  ///< flat sheet pin index
        std::vector<int> busEntries; ///< index into sc.busEntries
    };

    std::unordered_map<uint64_t, PointItems> pts;
    std::vector<int>                         wireIsland;           ///< per sc.lines index (-1 if not WIRE)
    std::vector<int>                         busEntryWireIsland;   ///< per sc.busEntries index
    std::vector<std::vector<int>>            wireIslandLines;      ///< WIRE line indices per island
    std::vector<std::vector<int>>            wireIslandBusEntries; ///< bus entry indices per island
    std::vector<bool>                        wireIslandHasAnchor;
    std::vector<int>                         localIslandOfPin;   ///< per m_sheetPinIndices entry
    std::vector<int>                         localIslandOfLabel; ///< per sc.labels index (-1 if none)
    std::vector<int>                         localIslandPinCount; ///< symbol pins per local island
    std::vector<int>                         localIslandSheetPinCount; ///< sheet pins per local island
    std::vector<int>                         localIslandBusEntryCount; ///< bus entries per local island
    std::vector<int>                         localIslandLocalLabelCount; ///< local labels per local island
    std::vector<int>                         localIslandNonLocalLabelCount; ///< global/hier labels per local island
};

/// Pin-type priority tier for KiCad 10 pin_to_pin conflict direction and pairing.
int pinTypePriority( PinType aType )
{
    switch( aType )
    {
    case PinType::POWER_OUT: return 6;
    case PinType::OUTPUT: return 5;
    case PinType::POWER_IN:
    case PinType::INPUT:
    case PinType::PASSIVE:
    case PinType::FREE:
    case PinType::BIDI: return 4;
    case PinType::TRISTATE: return 3;
    case PinType::OPEN_COLLECTOR:
    case PinType::OPEN_EMITTER: return 2;
    case PinType::UNSPECIFIED: return 1;
    case PinType::NO_CONNECT: return 0;
    }

    return 1;
}

/// True if two wire segments collinearly overlap at endpoint aEnd of aA.
bool wiresCollinearOverlapAt( const SchLine& aA, const Pt& aEnd, const SchLine& aB, bool aInterior )
{
    const int64_t ex = q( aEnd.x );
    const int64_t ey = q( aEnd.y );
    const Pt&     otherA = ( q( aA.a.x ) == ex && q( aA.a.y ) == ey ) ? aA.b : aA.a;
    const double  vax = (double) ( q( otherA.x ) - ex );
    const double  vay = (double) ( q( otherA.y ) - ey );
    const double  la2 = vax * vax + vay * vay;

    if( la2 <= 0.0 )
        return false;

    if( aInterior )
    {
        const double vbx = (double) ( q( aB.b.x ) - q( aB.a.x ) );
        const double vby = (double) ( q( aB.b.y ) - q( aB.a.y ) );
        const double lb2 = vbx * vbx + vby * vby;

        if( lb2 <= 0.0 )
            return false;

        const double cross = vax * vby - vay * vbx;
        return cross * cross <= 1e-6 * la2 * lb2;
    }

    const Pt&    otherB = ( q( aB.a.x ) == ex && q( aB.a.y ) == ey ) ? aB.b : aB.a;
    const double vbx = (double) ( q( otherB.x ) - ex );
    const double vby = (double) ( q( otherB.y ) - ey );
    const double lb2 = vbx * vbx + vby * vby;

    if( lb2 <= 0.0 )
        return false;

    const double cross = vax * vby - vay * vbx;
    const double dot = vax * vbx + vay * vby;
    return cross * cross <= 1e-6 * la2 * lb2 && dot > 0.0;
}

/// True if a pin type can drive a regular Input pin (verified against KiCad 10).
bool drivesInput( PinType aType )
{
    switch( aType )
    {
    case PinType::OUTPUT:
    case PinType::POWER_OUT:
    case PinType::BIDI:
    case PinType::TRISTATE:
    case PinType::PASSIVE:
        return true;
    default:
        return false;
    }
}

/// True if a pin type can drive a Power input pin (verified against KiCad 10).
bool drivesPower( PinType aType )
{
    return aType == PinType::POWER_OUT;
}

/// True if a string is a bus name (vector or group, more than 1 member or contains [/{).
bool isBusLabelName( const SchScreen& aScreen, const std::string& aText )
{
    if( aText.find( '[' ) != std::string::npos || aText.find( '{' ) != std::string::npos )
    {
        if( BusMembers( aText ).size() > 1 )
            return true;
    }

    if( aScreen.busAliases.count( aText ) )
        return true;

    return false;
}

/// True if a violation matches an exclusion entry (same type key + all exclusion UUIDs present).
bool matchesExclusion( const ErcViolation& aViol, const ErcExclusion& aExcl )
{
    if( aExcl.type != ErcKey( aViol.code ) )
        return false;

    if( aExcl.uuids.empty() )
        return false;

    for( const std::string& need : aExcl.uuids )
    {
        bool found = false;

        for( const ErcItem& it : aViol.items )
        {
            if( it.uuid == need )
            {
                found = true;
                break;
            }
        }

        if( !found )
            return false;
    }

    return true;
}

/// Main ERC runner over a loaded schematic.
class ErcRunner
{
public:
    ErcRunner( const Schematic& aSch, const ErcSettings& aSettings ) :
            m_sch( aSch ), m_settings( aSettings )
    {
    }

    std::vector<ErcViolation> Run()
    {
        collectItems();
        buildSheetGeoms();

        checkPinNotConnected();
        checkNoConnects();
        checkLabels();
        checkWires();
        checkPinToPinAndDriven();
        checkHierLabelMismatch();
        checkSimilarLabels();
        checkMultipleNetNames();
        checkDifferentUnitNet();
        checkDuplicateReferenceAndUnannotated();
        checkEndpointOffGrid();
        checkMissingUnit();

        applyExclusions();
        return m_out;
    }

private:
    bool enabled( ErcCode aCode ) const
    {
        return m_settings.severity[(int) aCode] != ErcSeverity::IGNORE;
    }

    void emit( ErcCode aCode, int aSheet, const std::string& aDesc, std::vector<ErcItem> aItems,
               ErcSeverity aOverride = ErcSeverity::IGNORE )
    {
        ErcSeverity sev = aOverride != ErcSeverity::IGNORE ? aOverride : m_settings.severity[(int) aCode];

        if( sev == ErcSeverity::IGNORE )
            return;

        ErcViolation v;
        v.code = aCode;
        v.severity = sev;
        v.sheet = aSheet;
        v.description = aDesc;
        v.items = std::move( aItems );
        m_out.push_back( std::move( v ) );
    }

    void collectItems()
    {
        const size_t nSheets = m_sch.sheets.size();
        const size_t nNets = m_sch.nets.size();
        m_netPins.resize( nNets );
        m_netLabels.resize( nNets );
        m_netSheetPins.resize( nNets );
        m_netNoConnects.resize( nNets );
        m_sheetPinIndices.resize( nSheets );
        m_sheetLabelIndices.resize( nSheets );
        m_sheetSheetPinIndices.resize( nSheets );

        m_sheetOrder.resize( nSheets );
        m_sheetPageRank.resize( nSheets );

        for( size_t si = 0; si < nSheets; ++si )
            m_sheetOrder[si] = (int) si;

        std::stable_sort( m_sheetOrder.begin(), m_sheetOrder.end(), [&]( int aA, int aB )
                          {
                              const std::string& pa = m_sch.sheets[(size_t) aA].page;
                              const std::string& pb = m_sch.sheets[(size_t) aB].page;

                              if( pa.empty() != pb.empty() )
                                  return !pa.empty();

                              if( !pa.empty() )
                              {
                                  int c = naturalCompare( pa, pb );

                                  if( c != 0 )
                                      return c < 0;
                              }

                              return aA < aB;
                          } );

        for( size_t r = 0; r < nSheets; ++r )
            m_sheetPageRank[(size_t) m_sheetOrder[r]] = (int) r;

        for( size_t si = 0; si < nSheets; ++si )
        {
            const SheetNode& node = m_sch.sheets[si];

            if( node.screen < 0 )
                continue;

            const SchScreen& sc = m_sch.screens[(size_t) node.screen];
            const SheetNets* sn = si < m_sch.sheetNets.size() ? &m_sch.sheetNets[si] : nullptr;
            const std::vector<int> pinBase = SchematicPinBase( m_sch, sc );

            // Symbols and active pins
            for( size_t s = 0; s < sc.symbols.size(); ++s )
            {
                const SchSymbol& sym = sc.symbols[s];
                const LibSymbol* lib = m_sch.Lib( sc, sym );

                if( !lib )
                    continue;

                const int         unit = m_sch.Unit( node, sym );
                const std::string ref = m_sch.Reference( node, sym );
                const std::string shownRef = SchematicShownReference( m_sch, node, sym );

                for( size_t pi = 0; pi < lib->pins.size(); ++pi )
                {
                    const LibPin& lp = lib->pins[pi];

                    if( !pinActive( *lib, lp, unit, sym.bodyStyle ) )
                        continue;

                    Pt tip, root;
                    SchematicPinPoints( sym, lp, tip, root );

                    PlacedPin pp;
                    pp.sheet = (int) si;
                    pp.symbol = (int) s;
                    pp.pin = (int) pi;
                    pp.flat = pinBase[s] + (int) pi;
                    pp.net = ( sn && (size_t) pp.flat < sn->pin.size() ) ? sn->pin[(size_t) pp.flat] : -1;
                    pp.tip = tip;
                    pp.ref = ref;
                    pp.shownRef = shownRef;
                    pp.uuid = symbolPinUuid( sym, lp );
                    pp.lib = lib;
                    pp.libPin = &lp;
                    pp.isPowerSym = lib->power && !lib->localPower;
                    pp.isLocalPowerSym = lib->power && lib->localPower;
                    pp.isGlobalHiddenPower = lp.type == PinType::POWER_IN && !lp.visible && !lib->power;

                    const int idx = (int) m_pins.size();
                    m_pins.push_back( pp );
                    m_sheetPinIndices[si].push_back( idx );

                    if( pp.net >= 0 && (size_t) pp.net < nNets )
                        m_netPins[(size_t) pp.net].push_back( idx );
                }
            }

            // Labels
            for( size_t li = 0; li < sc.labels.size(); ++li )
            {
                const SchLabel& L = sc.labels[li];

                if( L.kind == SchLabel::DIRECTIVE )
                    continue;

                PlacedLabel pl;
                pl.sheet = (int) si;
                pl.index = (int) li;
                pl.net = ( sn && li < sn->label.size() ) ? sn->label[li] : -1;
                pl.label = &L;

                const int idx = (int) m_labels.size();
                m_labels.push_back( pl );
                m_sheetLabelIndices[si].push_back( idx );

                if( pl.net >= 0 && (size_t) pl.net < nNets )
                    m_netLabels[(size_t) pl.net].push_back( idx );
            }

            // Map child sheet item -> child sheet index
            std::map<int, int> childOf;

            for( int c : node.children )
                childOf[m_sch.sheets[(size_t) c].sheetItem] = c;

            // Sheet pins
            int flatSp = 0;

            for( size_t shi = 0; shi < sc.sheets.size(); ++shi )
            {
                auto chIt = childOf.find( (int) shi );
                int  childIdx = chIt == childOf.end() ? -1 : chIt->second;

                for( size_t pi = 0; pi < sc.sheets[shi].pins.size(); ++pi )
                {
                    PlacedSheetPin psp;
                    psp.sheet = (int) si;
                    psp.sheetItem = (int) shi;
                    psp.pinIndex = (int) pi;
                    psp.flatIndex = flatSp;
                    psp.childSheet = childIdx;
                    psp.net = ( sn && (size_t) flatSp < sn->sheetPin.size() ) ? sn->sheetPin[(size_t) flatSp] : -1;
                    psp.pin = &sc.sheets[shi].pins[pi];

                    const int idx = (int) m_sheetPins.size();
                    m_sheetPins.push_back( psp );
                    m_sheetSheetPinIndices[si].push_back( idx );

                    if( psp.net >= 0 && (size_t) psp.net < nNets )
                        m_netSheetPins[(size_t) psp.net].push_back( idx );

                    ++flatSp;
                }
            }

            // No-connects per net
            for( size_t ni = 0; ni < sc.noConnects.size(); ++ni )
            {
                int net = ( sn && ni < sn->noConnect.size() ) ? sn->noConnect[ni] : -1;

                if( net >= 0 && (size_t) net < nNets )
                    m_netNoConnects[(size_t) net].emplace_back( (int) si, (int) ni );
            }
        }
    }

    void buildSheetGeoms()
    {
        m_geoms.resize( m_sch.sheets.size() );

        for( size_t si = 0; si < m_sch.sheets.size(); ++si )
        {
            const SheetNode& node = m_sch.sheets[si];

            if( node.screen < 0 )
                continue;

            const SchScreen& sc = m_sch.screens[(size_t) node.screen];
            SheetGeom&       g = m_geoms[si];
            g.pinBase = SchematicPinBase( m_sch, sc );
            g.units.resize( sc.symbols.size() );

            for( size_t s = 0; s < sc.symbols.size(); ++s )
                g.units[s] = m_sch.Unit( node, sc.symbols[s] );

            auto ptAt = [&]( const Pt& p ) -> SheetGeom::PointItems&
            {
                return g.pts[pointKey( q( p.x ), q( p.y ) )];
            };

            // Wires and buses endpoints
            for( size_t i = 0; i < sc.lines.size(); ++i )
            {
                const SchLine& l = sc.lines[i];

                if( l.kind == SchLine::WIRE )
                {
                    ptAt( l.a ).wireEnds.push_back( (int) i );
                    ptAt( l.b ).wireEnds.push_back( (int) i );
                }
                else if( l.kind == SchLine::BUS )
                {
                    ptAt( l.a ).busEnds.push_back( (int) i );
                    ptAt( l.b ).busEnds.push_back( (int) i );
                }
            }

            // Pins
            for( int pidx : m_sheetPinIndices[si] )
            {
                const PlacedPin& pp = m_pins[(size_t) pidx];

                if( pp.libPin->type == PinType::NO_CONNECT )
                    ptAt( pp.tip ).ncPins.push_back( pidx );
                else
                    ptAt( pp.tip ).pins.push_back( pidx );
            }

            // Labels (including directives)
            for( size_t li = 0; li < sc.labels.size(); ++li )
            {
                if( sc.labels[li].kind == SchLabel::DIRECTIVE )
                    ptAt( sc.labels[li].pos ).directives.push_back( (int) li );
                else
                    ptAt( sc.labels[li].pos ).labels.push_back( (int) li );
            }

            // Junctions
            for( size_t i = 0; i < sc.junctions.size(); ++i )
                ptAt( sc.junctions[i].pos ).junctions.push_back( (int) i );

            // No-connects
            for( size_t i = 0; i < sc.noConnects.size(); ++i )
                ptAt( sc.noConnects[i].pos ).noConnects.push_back( (int) i );

            // Sheet pins
            for( int spIdx : m_sheetSheetPinIndices[si] )
                ptAt( m_sheetPins[(size_t) spIdx].pin->pos ).sheetPins.push_back( spIdx );

            // Bus entries
            for( size_t i = 0; i < sc.busEntries.size(); ++i )
            {
                const SchBusEntry& e = sc.busEntries[i];
                ptAt( e.pos ).busEntries.push_back( (int) i );
                ptAt( Pt( e.pos.x + e.size.x, e.pos.y + e.size.y ) ).busEntries.push_back( (int) i );
            }

            // Segment interior hits using a coarse spatial grid (25.4 mm cells)
            const int64_t CELL = 254000;
            std::unordered_map<uint64_t, std::vector<int>> grid;

            auto cellOf = [&]( int64_t c ) -> int64_t
            {
                return (int64_t) std::floor( (double) c / (double) CELL );
            };

            for( size_t i = 0; i < sc.lines.size(); ++i )
            {
                const SchLine& l = sc.lines[i];

                if( l.kind == SchLine::NOTES )
                    continue;

                int64_t ax = q( l.a.x ), ay = q( l.a.y );
                int64_t bx = q( l.b.x ), by = q( l.b.y );
                int64_t x0 = cellOf( std::min( ax, bx ) - 2 );
                int64_t x1 = cellOf( std::max( ax, bx ) + 2 );
                int64_t y0 = cellOf( std::min( ay, by ) - 2 );
                int64_t y1 = cellOf( std::max( ay, by ) + 2 );

                if( ( x1 - x0 + 1 ) * ( y1 - y0 + 1 ) > 4096 )
                    continue;

                for( int64_t cx = x0; cx <= x1; ++cx )
                    for( int64_t cy = y0; cy <= y1; ++cy )
                        grid[pointKey( cx, cy )].push_back( (int) i );
            }

            for( auto& [key, item] : g.pts )
            {
                int64_t px = (int32_t) ( key >> 32 );
                int64_t py = (int32_t) ( key & 0xFFFFFFFFu );
                auto    git = grid.find( pointKey( cellOf( px ), cellOf( py ) ) );

                if( git == grid.end() )
                    continue;

                for( int li : git->second )
                {
                    const SchLine& l = sc.lines[(size_t) li];

                    if( pointOnSegmentInterior( px, py, q( l.a.x ), q( l.a.y ), q( l.b.x ), q( l.b.y ) ) )
                    {
                        if( l.kind == SchLine::WIRE )
                            item.wireMid.push_back( li );
                        else
                            item.busMid.push_back( li );
                    }
                }
            }

            // Build local wire islands (connected components of WIRE segments and bus entries)
            const size_t nLines = sc.lines.size();
            const size_t nBusEntries = sc.busEntries.size();
            g.wireIsland.assign( nLines, -1 );
            g.busEntryWireIsland.assign( nBusEntries, -1 );
            UnionFind uf( nLines + nBusEntries );

            for( const auto& [key, item] : g.pts )
            {
                const bool hasBeWire = !item.busEntries.empty() && item.busEnds.empty() && item.busMid.empty();

                if( item.wireEnds.empty() && item.wireMid.empty() && !hasBeWire )
                    continue;

                // Two wire segments (or a bus entry's wire side) meeting at an endpoint or T unite.
                // Note: crossing wires without a junction do not share a point key unless
                // another item sits there, and wireMid+wireMid without a junction does not unite.
                std::vector<int> touching = item.wireEnds;

                if( hasBeWire )
                {
                    for( int be : item.busEntries )
                        touching.push_back( (int) nLines + be );
                }

                if( !item.wireEnds.empty() || !item.junctions.empty() || !item.pins.empty()
                    || !item.labels.empty() || !item.sheetPins.empty() || !item.noConnects.empty()
                    || hasBeWire )
                {
                    touching.insert( touching.end(), item.wireMid.begin(), item.wireMid.end() );
                }

                for( size_t k = 1; k < touching.size(); ++k )
                    uf.unite( touching[0], touching[k] );
            }

            std::map<int, int> rootToIsland;
            auto               islandFor = [&]( int aRoot ) -> int
            {
                auto [it, ins] = rootToIsland.emplace( aRoot, (int) g.wireIslandLines.size() );

                if( ins )
                {
                    g.wireIslandLines.emplace_back();
                    g.wireIslandBusEntries.emplace_back();
                    g.wireIslandHasAnchor.push_back( false );
                }

                return it->second;
            };

            for( size_t i = 0; i < nLines; ++i )
            {
                if( sc.lines[i].kind != SchLine::WIRE )
                    continue;

                int isl = islandFor( uf.find( (int) i ) );
                g.wireIsland[i] = isl;
                g.wireIslandLines[(size_t) isl].push_back( (int) i );
            }

            for( size_t i = 0; i < nBusEntries; ++i )
            {
                int isl = islandFor( uf.find( (int) ( nLines + i ) ) );
                g.busEntryWireIsland[i] = isl;
                g.wireIslandBusEntries[(size_t) isl].push_back( (int) i );
            }

            // Mark wire islands that touch any electrical anchor (pin, label, sheet pin, no_connect)
            for( const auto& [key, item] : g.pts )
            {
                const bool anchor = !item.pins.empty() || !item.ncPins.empty() || !item.labels.empty()
                                    || !item.sheetPins.empty() || !item.noConnects.empty();

                if( !anchor )
                    continue;

                for( int li : item.wireEnds )
                {
                    if( g.wireIsland[(size_t) li] >= 0 )
                        g.wireIslandHasAnchor[(size_t) g.wireIsland[(size_t) li]] = true;
                }

                for( int li : item.wireMid )
                {
                    if( g.wireIsland[(size_t) li] >= 0 )
                        g.wireIslandHasAnchor[(size_t) g.wireIsland[(size_t) li]] = true;
                }

                for( int be : item.busEntries )
                {
                    if( g.busEntryWireIsland[(size_t) be] >= 0 )
                        g.wireIslandHasAnchor[(size_t) g.busEntryWireIsland[(size_t) be]] = true;
                }
            }

            // Build full physical islands on this sheet (wires + pins + labels + sheet pins + bus entries)
            // so we know which items are physically wired together on the sheet (without label-name joins).
            const size_t nW = sc.lines.size();
            const size_t nP = m_sheetPinIndices[si].size();
            const size_t nL = sc.labels.size();
            const size_t nSP = m_sheetSheetPinIndices[si].size();
            const size_t nBE = sc.busEntries.size();
            const size_t offP = nW;
            const size_t offL = offP + nP;
            const size_t offSP = offL + nL;
            const size_t offBE = offSP + nSP;
            UnionFind    physUf( offBE + nBE );

            std::unordered_map<int, int> pinToLocal;

            for( size_t k = 0; k < nP; ++k )
                pinToLocal[m_sheetPinIndices[si][k]] = (int) k;

            std::unordered_map<int, int> spToLocal;

            for( size_t k = 0; k < nSP; ++k )
                spToLocal[m_sheetSheetPinIndices[si][k]] = (int) k;

            for( const auto& [key, item] : g.pts )
            {
                std::vector<int> nodes;

                for( int w : item.wireEnds )
                    nodes.push_back( w );

                for( int p : item.pins )
                    nodes.push_back( (int) offP + pinToLocal[p] );

                for( int l : item.labels )
                    nodes.push_back( (int) offL + l );

                for( int sp : item.sheetPins )
                    nodes.push_back( (int) offSP + spToLocal[sp] );

                // Connect bus entry only on its wire side (not where it touches a bus line)
                if( item.busEnds.empty() && item.busMid.empty() )
                {
                    for( int be : item.busEntries )
                        nodes.push_back( (int) offBE + be );
                }

                if( !nodes.empty() || !item.junctions.empty() )
                {
                    for( int w : item.wireMid )
                        nodes.push_back( w );
                }

                for( size_t k = 1; k < nodes.size(); ++k )
                    physUf.unite( nodes[0], nodes[k] );
            }

            std::map<int, int> physIds;
            auto               physId = [&]( int aNode ) -> int
            {
                int r = physUf.find( aNode );
                auto [it, ins] = physIds.emplace( r, (int) g.localIslandPinCount.size() );

                if( ins )
                {
                    g.localIslandPinCount.push_back( 0 );
                    g.localIslandSheetPinCount.push_back( 0 );
                    g.localIslandBusEntryCount.push_back( 0 );
                    g.localIslandLocalLabelCount.push_back( 0 );
                    g.localIslandNonLocalLabelCount.push_back( 0 );
                }

                return it->second;
            };

            g.localIslandOfPin.resize( nP, -1 );

            for( size_t k = 0; k < nP; ++k )
            {
                int id = physId( (int) offP + (int) k );
                g.localIslandOfPin[k] = id;
                g.localIslandPinCount[(size_t) id]++;
            }

            for( size_t k = 0; k < nSP; ++k )
            {
                int id = physId( (int) offSP + (int) k );
                g.localIslandSheetPinCount[(size_t) id]++;
            }

            for( size_t k = 0; k < nBE; ++k )
            {
                int id = physId( (int) offBE + (int) k );
                g.localIslandBusEntryCount[(size_t) id]++;
            }

            g.localIslandOfLabel.assign( nL, -1 );

            for( size_t k = 0; k < nL; ++k )
            {
                if( sc.labels[k].kind != SchLabel::DIRECTIVE )
                {
                    int id = physId( (int) offL + (int) k );
                    g.localIslandOfLabel[k] = id;

                    if( sc.labels[k].kind == SchLabel::LOCAL )
                        g.localIslandLocalLabelCount[(size_t) id]++;
                    else
                        g.localIslandNonLocalLabelCount[(size_t) id]++;
                }
            }
        }
    }

    // --------------------------------------------------------------------------------------
    // 1. pin_not_connected
    // --------------------------------------------------------------------------------------
    void checkPinNotConnected()
    {
        if( !enabled( ErcCode::PIN_NOT_CONNECTED ) )
            return;

        // Count distinct (non-stacked) symbol pin groups per net. Stacked pins at the same tip on
        // the same symbol collapse only when they share the same pin name (matching KiCad 10).
        // Virtual PWR_FLAG pins (power symbol with POWER_OUT) do not count as connecting other pins.
        std::vector<int> netDistinctPins( m_sch.nets.size(), 0 );

        for( size_t ni = 0; ni < m_sch.nets.size(); ++ni )
        {
            std::set<std::tuple<int, int, int64_t, int64_t, std::string>> seen;

            for( int pidx : m_netPins[ni] )
            {
                const PlacedPin& pp = m_pins[(size_t) pidx];

                if( pp.lib && pp.lib->power && pp.libPin->type == PinType::POWER_OUT )
                    continue;

                seen.emplace( pp.sheet, pp.symbol, q( pp.tip.x ), q( pp.tip.y ), pp.libPin->name );
            }

            netDistinctPins[ni] = (int) seen.size();
        }

        // Deduplicate screen-local unconnected pins across shared sub-sheet instances (KiCad 10
        // reports them once on the first sheet instance in page-number order) and across stacked
        // same-name pins sharing the same tip on one symbol.
        std::set<std::tuple<int, int, int64_t, int64_t, std::string>> reportedPinTip;
        std::set<std::tuple<int, int, int>>                           reportedSheetPin;

        for( int si : m_sheetOrder )
        {
            const SheetNode& node = m_sch.sheets[(size_t) si];

            if( node.screen < 0 )
                continue;

            const SheetGeom& g = m_geoms[(size_t) si];

            // Symbol pins
            for( int pidx : m_sheetPinIndices[(size_t) si] )
            {
                const PlacedPin& pp = m_pins[(size_t) pidx];
                const PinType    pt = pp.libPin->type;

                if( pt == PinType::NO_CONNECT || pt == PinType::FREE )
                    continue;

                // Hidden power pins on regular (non-power) symbols connect globally by pin name
                if( pp.isGlobalHiddenPower )
                    continue;

                // Named power symbols (GND, +5V, ... with POWER_IN) connect by net name and only
                // need to touch something locally on their sheet. Power output flags (PWR_FLAG)
                // do not join by name and follow the normal net check below.
                if( pp.lib && pp.lib->power && pt == PinType::POWER_IN )
                {
                    auto pit = g.pts.find( pointKey( q( pp.tip.x ), q( pp.tip.y ) ) );
                    bool touchesLocal = false;

                    if( pit != g.pts.end() )
                    {
                        const auto& it = pit->second;
                        touchesLocal = !it.wireEnds.empty() || !it.wireMid.empty() || !it.labels.empty()
                                       || !it.sheetPins.empty() || !it.noConnects.empty() || !it.busEntries.empty()
                                       || it.pins.size() > 1;
                    }

                    if( touchesLocal )
                        continue;

                    if( !reportedPinTip.insert( { node.screen, pp.symbol, q( pp.tip.x ), q( pp.tip.y ),
                                                  pp.libPin->name } ).second )
                    {
                        continue;
                    }

                    emit( ErcCode::PIN_NOT_CONNECTED, si, Tr( "Pin not connected" ),
                          { { describePin( pp.ref, *pp.libPin ), pp.tip, pp.uuid } } );
                    continue;
                }

                const int net = pp.net;

                if( net < 0 || (size_t) net >= m_sch.nets.size() )
                    continue;

                // Connected if the net has a no_connect flag, any label, any sheet pin, or enough
                // distinct real pins (>= 1 for a virtual PWR_FLAG, >= 2 for normal pins).
                const bool isPwrFlag = pp.lib && pp.lib->power && pt == PinType::POWER_OUT;
                const bool hasNc = !m_netNoConnects[(size_t) net].empty();
                const bool hasLabel = !m_netLabels[(size_t) net].empty();
                const bool hasSheetPin = !m_netSheetPins[(size_t) net].empty();
                const int  pinCount = netDistinctPins[(size_t) net];

                if( hasNc || hasLabel || hasSheetPin || pinCount >= ( isPwrFlag ? 1 : 2 ) )
                    continue;

                auto pit = g.pts.find( pointKey( q( pp.tip.x ), q( pp.tip.y ) ) );

                if( pit != g.pts.end() && !pit->second.noConnects.empty() )
                    continue;

                if( !reportedPinTip.insert( { node.screen, pp.symbol, q( pp.tip.x ), q( pp.tip.y ),
                                              pp.libPin->name } ).second )
                {
                    continue;
                }

                emit( ErcCode::PIN_NOT_CONNECTED, si, Tr( "Pin not connected" ),
                      { { describePin( pp.ref, *pp.libPin ), pp.tip, pp.uuid } } );
            }

            // Hierarchical sheet pins: must touch something on the parent sheet
            for( int spIdx : m_sheetSheetPinIndices[(size_t) si] )
            {
                const PlacedSheetPin& psp = m_sheetPins[(size_t) spIdx];
                auto pit = g.pts.find( pointKey( q( psp.pin->pos.x ), q( psp.pin->pos.y ) ) );

                if( pit == g.pts.end() )
                    continue;

                const auto& items = pit->second;
                const bool  connected = !items.wireEnds.empty() || !items.wireMid.empty() || !items.busEnds.empty()
                                        || !items.busMid.empty() || !items.pins.empty() || !items.labels.empty()
                                        || !items.noConnects.empty() || !items.busEntries.empty()
                                        || items.sheetPins.size() > 1;

                if( connected )
                    continue;

                if( !reportedSheetPin.insert( { node.screen, psp.sheetItem, psp.pinIndex } ).second )
                    continue;

                emit( ErcCode::PIN_NOT_CONNECTED, si, Tr( "Pin not connected" ),
                      { { describeSheetPin( *psp.pin ), psp.pin->pos, psp.pin->uuid } } );
            }
        }
    }

    // --------------------------------------------------------------------------------------
    // 2. no_connect_connected & 3. no_connect_dangling
    // --------------------------------------------------------------------------------------
    void checkNoConnects()
    {
        const bool chkConn = enabled( ErcCode::NO_CONNECT_CONNECTED );
        const bool chkDang = enabled( ErcCode::NO_CONNECT_DANGLING );

        if( !chkConn && !chkDang )
            return;

        for( size_t si = 0; si < m_sch.sheets.size(); ++si )
        {
            const SheetNode& node = m_sch.sheets[si];

            if( node.screen < 0 )
                continue;

            const SchScreen& sc = m_sch.screens[(size_t) node.screen];
            const SheetNets* sn = si < m_sch.sheetNets.size() ? &m_sch.sheetNets[si] : nullptr;
            const SheetGeom& g = m_geoms[si];

            for( size_t ni = 0; ni < sc.noConnects.size(); ++ni )
            {
                const SchNoConnect& nc = sc.noConnects[ni];
                const int           net = ( sn && ni < sn->noConnect.size() ) ? sn->noConnect[ni] : -1;
                const int64_t       ncx = q( nc.pos.x );
                const int64_t       ncy = q( nc.pos.y );

                bool hasLocalNcPin = false;
                bool onSheetPin = false;
                auto pit = g.pts.find( pointKey( ncx, ncy ) );

                if( pit != g.pts.end() )
                {
                    hasLocalNcPin = !pit->second.ncPins.empty();
                    onSheetPin = !pit->second.sheetPins.empty();
                }

                // Collapse stacked same-name pins at the same tip on the same symbol into one pin.
                // Same-sheet pins come first in file order, then pins from other sheets.
                int totalSheetPins = 0;
                std::vector<int> sameSheetPins;
                std::vector<int> otherSheetPins;
                std::set<std::tuple<int, int, int64_t, int64_t, std::string>> seenGroup;

                if( net >= 0 && (size_t) net < m_sch.nets.size() )
                {
                    totalSheetPins = (int) m_netSheetPins[(size_t) net].size();

                    for( int pidx : m_netPins[(size_t) net] )
                    {
                        const PlacedPin& pp = m_pins[(size_t) pidx];
                        auto             key = std::make_tuple( pp.sheet, pp.symbol, q( pp.tip.x ), q( pp.tip.y ),
                                                                pp.libPin->name );

                        if( !seenGroup.insert( key ).second )
                            continue;

                        if( pp.sheet == (int) si )
                            sameSheetPins.push_back( pidx );
                        else
                            otherSheetPins.push_back( pidx );
                    }
                }

                const size_t totalGroups = sameSheetPins.size() + otherSheetPins.size();

                if( totalGroups == 0 && totalSheetPins == 0 && !hasLocalNcPin )
                {
                    if( chkDang )
                    {
                        emit( ErcCode::NO_CONNECT_DANGLING, (int) si, Tr( "Unconnected \"no connection\" flag" ),
                              { { Tr( "No connect" ), nc.pos, nc.uuid } } );
                    }

                    continue;
                }

                // A no_connect directly on a hierarchical sheet pin suppresses sub-sheet pins
                // unless at least 2 distinct pins sit on the parent sheet itself.
                if( onSheetPin && sameSheetPins.size() < 2 )
                    continue;

                // Connected only when at least 2 distinct (non-stacked) symbol pins sit on the net.
                // KiCad reports the second pin (preferring pins on the no-connect's own sheet).
                if( totalGroups >= 2 && chkConn )
                {
                    int chosenPin = -1;

                    if( sameSheetPins.size() >= 2 )
                        chosenPin = sameSheetPins[1];
                    else if( sameSheetPins.size() == 1 && !otherSheetPins.empty() )
                        chosenPin = otherSheetPins[0];
                    else if( otherSheetPins.size() >= 2 )
                        chosenPin = otherSheetPins[1];

                    if( chosenPin >= 0 )
                    {
                        const PlacedPin& pp = m_pins[(size_t) chosenPin];
                        emit( ErcCode::NO_CONNECT_CONNECTED, (int) si,
                              Tr( "A pin with a \"no connection\" flag is connected" ),
                              { { describePin( pp.ref, *pp.libPin ), pp.tip, pp.uuid },
                                { Tr( "No connect" ), nc.pos, nc.uuid } } );
                    }
                }
            }
        }
    }

    // --------------------------------------------------------------------------------------
    // 4. label_dangling, 5. isolated_pin_label, 18. global_label_dangling, 19. single_global_label
    // --------------------------------------------------------------------------------------
    void checkLabels()
    {
        const bool chkDangling = enabled( ErcCode::LABEL_DANGLING );
        const bool chkIsolated = enabled( ErcCode::ISOLATED_PIN_LABEL );
        const bool chkGlobDang = enabled( ErcCode::GLOBAL_LABEL_DANGLING );
        const bool chkSingleGlob = enabled( ErcCode::SINGLE_GLOBAL_LABEL );

        if( !chkDangling && !chkIsolated && !chkGlobDang && !chkSingleGlob )
            return;

        // Count global label occurrences across all sheet instances
        std::map<std::string, int> globalCounts;

        for( const PlacedLabel& pl : m_labels )
        {
            if( pl.label->kind == SchLabel::GLOBAL )
                globalCounts[DisplayNetName( pl.label->text )]++;
        }

        // Count distinct (non-stacked same-name) symbol pins per net
        std::vector<int> netDistinctPins( m_sch.nets.size(), 0 );

        for( size_t ni = 0; ni < m_sch.nets.size(); ++ni )
        {
            std::set<std::tuple<int, int, int64_t, int64_t, std::string>> seen;

            for( int pidx : m_netPins[ni] )
            {
                const PlacedPin& pp = m_pins[(size_t) pidx];
                seen.emplace( pp.sheet, pp.symbol, q( pp.tip.x ), q( pp.tip.y ), pp.libPin->name );
            }

            netDistinctPins[ni] = (int) seen.size();
        }

        // Count labels of each display name per sheet and record names that have a floating
        // (locally unconnected) label on the same sheet (which suppresses isolated_pin_label on
        // same-name labels on that sheet, matching KiCad 10).
        std::vector<std::map<std::string, int>> sheetLabelCounts( m_sch.sheets.size() );
        std::vector<std::set<std::string>>      sheetHasFloatingName( m_sch.sheets.size() );

        auto labelTouchesLocal = [&]( const PlacedLabel& aPl ) -> bool
        {
            const SheetGeom& g = m_geoms[(size_t) aPl.sheet];
            auto             pit = g.pts.find( pointKey( q( aPl.label->pos.x ), q( aPl.label->pos.y ) ) );

            if( pit == g.pts.end() )
                return false;

            const auto& it = pit->second;
            return !it.wireEnds.empty() || !it.wireMid.empty() || !it.pins.empty() || !it.sheetPins.empty()
                   || !it.busEntries.empty() || !it.busEnds.empty() || !it.busMid.empty()
                   || it.labels.size() > 1;
        };

        for( const PlacedLabel& pl : m_labels )
        {
            const std::string disp = DisplayNetName( pl.label->text );
            sheetLabelCounts[(size_t) pl.sheet][disp]++;

            if( !labelTouchesLocal( pl ) )
                sheetHasFloatingName[(size_t) pl.sheet].insert( disp );
        }

        // KiCad 10 reports label_dangling and isolated_pin_label once per unique screen, on sheet 0.
        std::set<std::pair<int, int>> reportedDangling;
        std::set<std::pair<int, int>> reportedIsolated;

        for( const PlacedLabel& pl : m_labels )
        {
            const SchLabel&   L = *pl.label;
            const SheetNode&  node = m_sch.sheets[(size_t) pl.sheet];
            const SchScreen&  sc = m_sch.screens[(size_t) node.screen];
            const SheetGeom&  g = m_geoms[(size_t) pl.sheet];
            const bool        isBus = ( pl.net >= 0 && (size_t) pl.net < m_sch.nets.size() && m_sch.nets[(size_t) pl.net].bus )
                                      || isBusLabelName( sc, L.text );
            const std::string dispName = DisplayNetName( L.text );

            // Check single_global_label independently of connectivity
            if( chkSingleGlob && L.kind == SchLabel::GLOBAL && globalCounts[dispName] == 1 )
            {
                emit( ErcCode::SINGLE_GLOBAL_LABEL, pl.sheet,
                      Tr( "Global label only appears once in the schematic" ),
                      { { describeLabel( L ), L.pos, L.uuid } } );
            }

            if( isBus )
                continue;

            const bool touchesLocal = labelTouchesLocal( pl );
            const bool validNet = pl.net >= 0 && (size_t) pl.net < m_sch.nets.size();
            const int  netPins = validNet ? netDistinctPins[(size_t) pl.net] : 0;
            const bool hasNoConnect = validNet && !m_netNoConnects[(size_t) pl.net].empty();
            const int  localIsl = ( (size_t) pl.index < g.localIslandOfLabel.size() )
                                      ? g.localIslandOfLabel[(size_t) pl.index]
                                      : -1;
            const int  localPins = ( localIsl >= 0 && (size_t) localIsl < g.localIslandPinCount.size() )
                                       ? g.localIslandPinCount[(size_t) localIsl]
                                       : 0;
            const int  localSheetPins = ( localIsl >= 0 && (size_t) localIsl < g.localIslandSheetPinCount.size() )
                                            ? g.localIslandSheetPinCount[(size_t) localIsl]
                                            : 0;
            const int  localBusEntries = ( localIsl >= 0 && (size_t) localIsl < g.localIslandBusEntryCount.size() )
                                             ? g.localIslandBusEntryCount[(size_t) localIsl]
                                             : 0;
            const int  localLocalLabels = ( localIsl >= 0 && (size_t) localIsl < g.localIslandLocalLabelCount.size() )
                                              ? g.localIslandLocalLabelCount[(size_t) localIsl]
                                              : 0;
            const int  localNonLocalLabels = ( localIsl >= 0 && (size_t) localIsl < g.localIslandNonLocalLabelCount.size() )
                                                 ? g.localIslandNonLocalLabelCount[(size_t) localIsl]
                                                 : 0;
            const bool loneLocalStub = L.kind == SchLabel::LOCAL
                                       && sheetLabelCounts[(size_t) pl.sheet][dispName] == 1
                                       && localPins == 0 && localLocalLabels <= 1
                                       && ( localSheetPins + localBusEntries + localNonLocalLabels ) <= 1;

            // 1) Floating or zero-pin label -> label_dangling
            if( !touchesLocal || netPins == 0 )
            {
                if( chkDangling && reportedDangling.insert( { node.screen, pl.index } ).second )
                {
                    emit( ErcCode::LABEL_DANGLING, 0, Tr( "Label not connected" ),
                          { { describeLabel( L ), L.pos, L.uuid } } );
                }

                continue;
            }

            // 2) Connected to only one pin across the hierarchy -> isolated_pin_label
            // (suppressed by a no_connect on the net or a floating same-name label on this sheet)
            if( netPins == 1 )
            {
                if( chkIsolated && !hasNoConnect && !sheetHasFloatingName[(size_t) pl.sheet].count( dispName )
                    && reportedIsolated.insert( { node.screen, pl.index } ).second )
                {
                    emit( ErcCode::ISOLATED_PIN_LABEL, 0, Tr( "Label connected to only one pin" ),
                          { { describeLabel( L ), L.pos, L.uuid } } );
                }

                continue;
            }

            // 3) Lone local label stub on a single sheet pin, bus entry, or non-local label
            if( loneLocalStub )
            {
                if( chkDangling && reportedDangling.insert( { node.screen, pl.index } ).second )
                {
                    emit( ErcCode::LABEL_DANGLING, 0, Tr( "Label not connected" ),
                          { { describeLabel( L ), L.pos, L.uuid } } );
                }
            }
        }
    }

    // --------------------------------------------------------------------------------------
    // 6. unconnected_wire_endpoint & 7. wire_dangling
    // --------------------------------------------------------------------------------------
    void checkWires()
    {
        const bool chkEnd = enabled( ErcCode::UNCONNECTED_WIRE_ENDPOINT );
        const bool chkDang = enabled( ErcCode::WIRE_DANGLING );

        if( !chkEnd && !chkDang )
            return;

        // KiCad 10 checks wires per unique screen and reports them under sheet 0 ("/").
        std::set<int> seenScreens;

        for( size_t si = 0; si < m_sch.sheets.size(); ++si )
        {
            const SheetNode& node = m_sch.sheets[si];

            if( node.screen < 0 || !seenScreens.insert( node.screen ).second )
                continue;

            const SchScreen& sc = m_sch.screens[(size_t) node.screen];
            const SheetGeom& g = m_geoms[si];

            if( chkDang )
            {
                for( size_t isl = 0; isl < g.wireIslandLines.size(); ++isl )
                {
                    if( g.wireIslandHasAnchor[isl] )
                        continue;

                    std::vector<ErcItem> items;

                    for( int be : g.wireIslandBusEntries[isl] )
                    {
                        const SchBusEntry& e = sc.busEntries[(size_t) be];
                        items.push_back( { Tr( "Wire to bus entry" ), e.pos, e.uuid } );
                    }

                    for( int li : g.wireIslandLines[isl] )
                    {
                        const SchLine& l = sc.lines[(size_t) li];
                        items.push_back( { describeWire( l ), l.a, l.uuid } );
                    }

                    if( !items.empty() )
                        emit( ErcCode::WIRE_DANGLING, 0, Tr( "Wires not connected to anything" ),
                              std::move( items ) );
                }
            }

            if( chkEnd )
            {
                auto endpointConnected = [&]( int aLineIdx, const Pt& aEnd ) -> bool
                {
                    auto pit = g.pts.find( pointKey( q( aEnd.x ), q( aEnd.y ) ) );

                    if( pit == g.pts.end() )
                        return false;

                    const auto& it = pit->second;

                    if( !it.pins.empty() || !it.ncPins.empty() || !it.labels.empty() || !it.sheetPins.empty()
                        || !it.noConnects.empty() || !it.busEntries.empty() )
                    {
                        return true;
                    }

                    const SchLine& cur = sc.lines[(size_t) aLineIdx];

                    // Connected if another non-collinear wire passes through this endpoint
                    for( int mid : it.wireMid )
                    {
                        if( mid != aLineIdx && !wiresCollinearOverlapAt( cur, aEnd, sc.lines[(size_t) mid], true ) )
                            return true;
                    }

                    // Connected if another wire meets this endpoint without collinear overlap
                    for( int other : it.wireEnds )
                    {
                        if( other != aLineIdx && !wiresCollinearOverlapAt( cur, aEnd, sc.lines[(size_t) other], false ) )
                            return true;
                    }

                    return false;
                };

                for( size_t i = 0; i < sc.lines.size(); ++i )
                {
                    const SchLine& l = sc.lines[i];

                    if( l.kind != SchLine::WIRE )
                        continue;

                    if( !endpointConnected( (int) i, l.a ) )
                    {
                        emit( ErcCode::UNCONNECTED_WIRE_ENDPOINT, 0, Tr( "Unconnected wire endpoint" ),
                              { { describeWire( l ), l.a, l.uuid } } );
                    }

                    if( !endpointConnected( (int) i, l.b ) )
                    {
                        emit( ErcCode::UNCONNECTED_WIRE_ENDPOINT, 0, Tr( "Unconnected wire endpoint" ),
                              { { describeWire( l ), l.a, l.uuid } } );
                    }
                }
            }

            // Bus entries: check whether their wire/bus endpoints are connected
            auto beTouchesWire = [&]( const Pt& aPt ) -> bool
            {
                auto pit = g.pts.find( pointKey( q( aPt.x ), q( aPt.y ) ) );

                if( pit == g.pts.end() )
                    return false;

                const auto& it = pit->second;
                return !it.wireEnds.empty() || !it.wireMid.empty() || !it.pins.empty() || !it.ncPins.empty()
                       || !it.labels.empty() || !it.sheetPins.empty() || !it.noConnects.empty();
            };

            auto beTouchesBus = [&]( const Pt& aPt ) -> bool
            {
                auto pit = g.pts.find( pointKey( q( aPt.x ), q( aPt.y ) ) );

                if( pit == g.pts.end() )
                    return false;

                const auto& it = pit->second;
                return !it.busEnds.empty() || !it.busMid.empty() || it.busEntries.size() > 1;
            };

            if( chkEnd )
            {
                for( const SchBusEntry& e : sc.busEntries )
                {
                    const Pt   p0 = e.pos;
                    const Pt   p1( e.pos.x + e.size.x, e.pos.y + e.size.y );
                    const bool w0 = beTouchesWire( p0 );
                    const bool w1 = beTouchesWire( p1 );
                    const bool b0 = beTouchesBus( p0 );
                    const bool b1 = beTouchesBus( p1 );

                    if( !w0 && !b0 )
                    {
                        emit( ErcCode::UNCONNECTED_WIRE_ENDPOINT, 0, Tr( "Unconnected wire endpoint" ),
                              { { Tr( "Wire to bus entry" ), e.pos, e.uuid } } );
                    }

                    if( !w1 && !b1 )
                    {
                        emit( ErcCode::UNCONNECTED_WIRE_ENDPOINT, 0, Tr( "Unconnected wire endpoint" ),
                              { { Tr( "Wire to bus entry" ), e.pos, e.uuid } } );
                    }
                }
            }
        }
    }

    // --------------------------------------------------------------------------------------
    // 8. pin_to_pin, 9. pin_not_driven, 10. power_pin_not_driven
    // --------------------------------------------------------------------------------------
    void checkPinToPinAndDriven()
    {
        const bool chkP2P = enabled( ErcCode::PIN_TO_PIN );
        const bool chkIn = enabled( ErcCode::PIN_NOT_DRIVEN );
        const bool chkPwr = enabled( ErcCode::POWER_PIN_NOT_DRIVEN );

        if( !chkP2P && !chkIn && !chkPwr )
            return;

        auto pinLess = [&]( int aA, int aB ) -> bool
        {
            const PlacedPin& pa = m_pins[(size_t) aA];
            const PlacedPin& pb = m_pins[(size_t) aB];
            const int        rc = naturalCompare( pa.ref, pb.ref );

            if( rc != 0 )
                return rc < 0;

            const int nc = naturalCompare( pa.libPin->number, pb.libPin->number );

            if( nc != 0 )
                return nc < 0;

            if( m_sheetPageRank[(size_t) pa.sheet] != m_sheetPageRank[(size_t) pb.sheet] )
                return m_sheetPageRank[(size_t) pa.sheet] < m_sheetPageRank[(size_t) pb.sheet];

            if( q( pa.tip.x ) != q( pb.tip.x ) )
                return q( pa.tip.x ) < q( pb.tip.x );

            if( q( pa.tip.y ) != q( pb.tip.y ) )
                return q( pa.tip.y ) < q( pb.tip.y );

            return aA < aB;
        };

        for( size_t ni = 0; ni < m_sch.nets.size(); ++ni )
        {
            if( m_sch.nets[ni].bus )
                continue;

            const std::vector<int>& netPins = m_netPins[ni];

            if( netPins.empty() )
                continue;

            std::vector<int> ordered = netPins;
            std::sort( ordered.begin(), ordered.end(), pinLess );

            // --- pin_not_driven & power_pin_not_driven ---
            if( chkPwr || chkIn )
            {
                bool hasPowerDriver = false;
                bool hasSignalDriver = false;
                int  firstPowerIn = -1;
                int  firstInput = -1;

                for( int pidx : ordered )
                {
                    const PlacedPin& pp = m_pins[(size_t) pidx];
                    const PinType    pt = pp.libPin->type;

                    if( drivesPower( pt ) )
                        hasPowerDriver = true;

                    if( drivesInput( pt ) )
                        hasSignalDriver = true;

                    if( pt == PinType::POWER_IN && firstPowerIn < 0 )
                        firstPowerIn = pidx;

                    if( pt == PinType::INPUT && firstInput < 0 )
                        firstInput = pidx;
                }

                const bool hasNoConnect = !m_netNoConnects[ni].empty();

                if( firstPowerIn >= 0 && !hasPowerDriver && !hasNoConnect )
                {
                    if( chkPwr )
                    {
                        const PlacedPin& pp = m_pins[(size_t) firstPowerIn];
                        emit( ErcCode::POWER_PIN_NOT_DRIVEN, pp.sheet,
                              Tr( "Input Power pin not driven by any Output Power pins" ),
                              { { describePin( pp.ref, *pp.libPin ), pp.tip, pp.uuid } } );
                    }
                }
                else if( firstInput >= 0 && !hasSignalDriver && !hasNoConnect )
                {
                    if( chkIn )
                    {
                        const PlacedPin& pp = m_pins[(size_t) firstInput];
                        emit( ErcCode::PIN_NOT_DRIVEN, pp.sheet,
                              Tr( "Input pin not driven by any Output pins" ),
                              { { describePin( pp.ref, *pp.libPin ), pp.tip, pp.uuid } } );
                    }
                }
            }

            // --- pin_to_pin ---
            if( !chkP2P || ordered.size() < 2 )
                continue;

            for( size_t i = 0; i < ordered.size(); ++i )
            {
                const PlacedPin& A = m_pins[(size_t) ordered[i]];
                const int        pa = pinTypePriority( A.libPin->type );
                const int        mi = pinMapIndex( A.libPin->type );
                int              bestJ = -1;
                bool             bestSameSheet = false;
                double           bestDist2 = 0.0;
                uint8_t          bestVal = 0;

                for( size_t j = 0; j < ordered.size(); ++j )
                {
                    if( j == i )
                        continue;

                    const PlacedPin& B = m_pins[(size_t) ordered[j]];
                    const int        pb = pinTypePriority( B.libPin->type );

                    if( pb < pa || ( pb == pa && j < i ) )
                        continue;

                    const uint8_t val = m_settings.pinMap[mi][pinMapIndex( B.libPin->type )];

                    if( val != 1 && val != 2 )
                        continue;

                    const bool   sameSheet = A.sheet == B.sheet;
                    const double dx = A.tip.x - B.tip.x;
                    const double dy = A.tip.y - B.tip.y;
                    const double d2 = dx * dx + dy * dy;

                    bool take = false;

                    if( bestJ < 0 )
                        take = true;
                    else if( sameSheet && !bestSameSheet )
                        take = true;
                    else if( sameSheet && bestSameSheet && d2 < bestDist2 - 1e-9 )
                        take = true;
                    else if( !sameSheet && !bestSameSheet )
                        take = true;

                    if( take )
                    {
                        bestJ = (int) j;
                        bestSameSheet = sameSheet;
                        bestDist2 = d2;
                        bestVal = val;
                    }
                }

                if( bestJ >= 0 )
                {
                    const PlacedPin& B = m_pins[(size_t) ordered[(size_t) bestJ]];
                    const ErcSeverity sev = bestVal == 2 ? ErcSeverity::ERROR : ErcSeverity::WARNING;
                    const std::string desc = TrF( "Pins of type {0} and {1} are connected",
                                                  { pinTypeText( A.libPin->type ), pinTypeText( B.libPin->type ) } );
                    emit( ErcCode::PIN_TO_PIN, A.sheet, desc,
                          { { describePin( A.ref, *A.libPin ), A.tip, A.uuid },
                            { describePin( B.ref, *B.libPin ), B.tip, B.uuid } },
                          sev );
                }
            }
        }
    }

    // --------------------------------------------------------------------------------------
    // 11. hier_label_mismatch
    // --------------------------------------------------------------------------------------
    void checkHierLabelMismatch()
    {
        if( !enabled( ErcCode::HIER_LABEL_MISMATCH ) )
            return;

        // Collect hierarchical label names per sheet
        std::vector<std::set<std::string>> hierNames( m_sch.sheets.size() );

        for( const PlacedLabel& pl : m_labels )
        {
            if( pl.label->kind == SchLabel::HIERARCHICAL )
                hierNames[(size_t) pl.sheet].insert( pl.label->text );
        }

        // Collect sheet pin names per child sheet
        std::vector<std::set<std::string>> parentPinNames( m_sch.sheets.size() );

        for( const PlacedSheetPin& psp : m_sheetPins )
        {
            if( psp.childSheet >= 0 && (size_t) psp.childSheet < m_sch.sheets.size() )
                parentPinNames[(size_t) psp.childSheet].insert( psp.pin->name );
        }

        // Sheet pin without matching hierarchical label in child sheet
        for( const PlacedSheetPin& psp : m_sheetPins )
        {
            if( psp.childSheet < 0 || (size_t) psp.childSheet >= m_sch.sheets.size() )
                continue;

            if( hierNames[(size_t) psp.childSheet].count( psp.pin->name ) )
                continue;

            emit( ErcCode::HIER_LABEL_MISMATCH, psp.sheet,
                  TrF( "Sheet pin {0} has no matching hierarchical label inside the sheet", { psp.pin->name } ),
                  { { describeSheetPin( *psp.pin ), psp.pin->pos, psp.pin->uuid } } );
        }

        // Hierarchical label without matching sheet pin in parent sheet
        for( const PlacedLabel& pl : m_labels )
        {
            if( pl.label->kind != SchLabel::HIERARCHICAL )
                continue;

            if( m_sch.sheets[(size_t) pl.sheet].parent < 0 )
                continue; // root sheet has no parent sheet box

            if( parentPinNames[(size_t) pl.sheet].count( pl.label->text ) )
                continue;

            emit( ErcCode::HIER_LABEL_MISMATCH, pl.sheet,
                  TrF( "Hierarchical label {0} has no matching sheet pin in the parent sheet", { pl.label->text } ),
                  { { describeLabel( *pl.label ), pl.label->pos, pl.label->uuid } } );
        }
    }

    // --------------------------------------------------------------------------------------
    // 12. similar_labels
    // --------------------------------------------------------------------------------------
    void checkSimilarLabels()
    {
        if( !enabled( ErcCode::SIMILAR_LABELS ) )
            return;

        // Report every pair of labels whose normalized names differ only by ASCII case:
        //   1) On the same sheet (any label kinds)
        //   2) Cross-sheet when at least one label is GLOBAL
        //   3) Child sheet hierarchical label vs parent sheet label
        // Precompute normalized display names and lowercased keys
        std::vector<std::string>                 disp( m_labels.size() );
        std::vector<std::string>                 low( m_labels.size() );
        std::map<std::string, std::vector<int>>  byLowerAll;

        for( size_t i = 0; i < m_labels.size(); ++i )
        {
            disp[i] = DisplayNetName( m_labels[i].label->text );
            low[i] = lowerAscii( disp[i] );
            byLowerAll[low[i]].push_back( (int) i );
        }

        std::set<std::pair<int, int>> emitted;

        auto reportPair = [&]( int aIdxA, int aIdxB )
        {
            int lo = std::min( aIdxA, aIdxB );
            int hi = std::max( aIdxA, aIdxB );

            if( !emitted.insert( { lo, hi } ).second )
                return;

            // Order by exact label text (uppercase < lowercase) on same sheet; cross-sheet, report
            // on the hierarchical label's sheet when electrically connected (same net), otherwise on
            // the local label's sheet (matching KiCad 10).
            int firstIdx = aIdxA;
            int secondIdx = aIdxB;

            if( disp[(size_t) secondIdx] < disp[(size_t) firstIdx] )
                std::swap( firstIdx, secondIdx );

            const PlacedLabel& A = m_labels[(size_t) firstIdx];
            const PlacedLabel& B = m_labels[(size_t) secondIdx];
            int                sheet = A.sheet;

            if( A.sheet != B.sheet )
            {
                const bool sameNet = A.net >= 0 && A.net == B.net;
                const bool aLocal = A.label->kind == SchLabel::LOCAL;
                const bool bLocal = B.label->kind == SchLabel::LOCAL;

                if( sameNet )
                {
                    if( aLocal && !bLocal )
                        sheet = B.sheet;
                    else if( !aLocal && bLocal )
                        sheet = A.sheet;
                }
                else
                {
                    if( aLocal && !bLocal )
                        sheet = A.sheet;
                    else if( !aLocal && bLocal )
                        sheet = B.sheet;
                }
            }

            emit( ErcCode::SIMILAR_LABELS, sheet,
                  Tr( "Labels are similar (lower/upper case difference only)" ),
                  { { describeLabel( *A.label ), A.label->pos, A.label->uuid },
                    { describeLabel( *B.label ), B.label->pos, B.label->uuid } } );
        };

        for( const auto& [key, group] : byLowerAll )
        {
            if( group.size() < 2 )
                continue;

            for( size_t i = 0; i < group.size(); ++i )
            {
                const int          ia = group[i];
                const PlacedLabel& A = m_labels[(size_t) ia];

                for( size_t j = i + 1; j < group.size(); ++j )
                {
                    const int          ib = group[j];
                    const PlacedLabel& B = m_labels[(size_t) ib];

                    if( disp[(size_t) ia] == disp[(size_t) ib] )
                        continue;

                    if( A.sheet == B.sheet || A.label->kind == SchLabel::GLOBAL
                        || B.label->kind == SchLabel::GLOBAL || A.label->kind == SchLabel::HIERARCHICAL
                        || B.label->kind == SchLabel::HIERARCHICAL )
                    {
                        reportPair( ia, ib );
                    }
                }
            }
        }
    }

    // --------------------------------------------------------------------------------------
    // 13. multiple_net_names
    // --------------------------------------------------------------------------------------
    void checkMultipleNetNames()
    {
        if( !enabled( ErcCode::MULTIPLE_NET_NAMES ) )
            return;

        struct NameClaim
        {
            int         prio = 0; ///< 3 = global/power, 2 = local, 1 = hier
            int         localIsland = -1;
            std::string name;
            ErcItem     item;
        };

        // Check per unique screen in page-number order, using sheet-local connectivity (wires +
        // same-name label/power merges on that sheet only, not cross-sheet joins via hierarchy).
        std::set<int> seenScreens;

        for( int si : m_sheetOrder )
        {
            const SheetNode& node = m_sch.sheets[(size_t) si];

            if( node.screen < 0 || !seenScreens.insert( node.screen ).second )
                continue;

            const SchScreen& sc = m_sch.screens[(size_t) node.screen];
            const SheetGeom& g = m_geoms[(size_t) si];

            std::vector<NameClaim> claims;

            for( int lidx : m_sheetLabelIndices[(size_t) si] )
            {
                const PlacedLabel& pl = m_labels[(size_t) lidx];

                if( ( pl.net >= 0 && (size_t) pl.net < m_sch.nets.size() && m_sch.nets[(size_t) pl.net].bus )
                    || isBusLabelName( sc, pl.label->text ) )
                {
                    continue;
                }

                NameClaim c;
                c.prio = pl.label->kind == SchLabel::GLOBAL ? 3 : pl.label->kind == SchLabel::LOCAL ? 2 : 1;
                c.localIsland = ( (size_t) pl.index < g.localIslandOfLabel.size() )
                                    ? g.localIslandOfLabel[(size_t) pl.index]
                                    : -1;
                c.name = DisplayNetName( pl.label->text );
                c.item = { describeLabel( *pl.label ), pl.label->pos, pl.label->uuid };
                claims.push_back( std::move( c ) );
            }

            for( size_t k = 0; k < m_sheetPinIndices[(size_t) si].size(); ++k )
            {
                const PlacedPin& pp = m_pins[(size_t) m_sheetPinIndices[(size_t) si][k]];

                if( pp.libPin->type != PinType::POWER_IN )
                    continue;

                if( !pp.isPowerSym && !pp.isLocalPowerSym && !pp.isGlobalHiddenPower )
                    continue;

                std::string pname = ( pp.isPowerSym || pp.isLocalPowerSym )
                                        ? symbolValue( m_sch, node, sc.symbols[(size_t) pp.symbol] )
                                        : pp.libPin->name;

                if( pname.empty() )
                    continue;

                NameClaim c;
                c.prio = pp.isLocalPowerSym ? 2 : 3;
                c.localIsland = k < g.localIslandOfPin.size() ? g.localIslandOfPin[k] : -1;
                c.name = DisplayNetName( pname );
                c.item = { describePin( pp.ref, *pp.libPin ), pp.tip, pp.uuid };
                claims.push_back( std::move( c ) );
            }

            if( claims.size() < 2 )
                continue;

            // Unite sheet-local islands that share a physical island or a claim name on this sheet
            UnionFind uf( claims.size() );
            std::unordered_map<int, int>         byIsland;
            std::unordered_map<std::string, int> byName;

            for( size_t i = 0; i < claims.size(); ++i )
            {
                if( claims[i].localIsland >= 0 )
                {
                    auto [it, ins] = byIsland.emplace( claims[i].localIsland, (int) i );

                    if( !ins )
                        uf.unite( (int) i, it->second );
                }

                auto [nit, nins] = byName.emplace( claims[i].name, (int) i );

                if( !nins )
                    uf.unite( (int) i, nit->second );
            }

            std::map<int, std::vector<size_t>> groups;

            for( size_t i = 0; i < claims.size(); ++i )
                groups[uf.find( (int) i )].push_back( i );

            for( const auto& [root, idxs] : groups )
            {
                if( idxs.size() < 2 )
                    continue;

                size_t bestIdx = idxs[0];

                for( size_t idx : idxs )
                {
                    if( claims[idx].prio > claims[bestIdx].prio )
                        bestIdx = idx;
                }

                const NameClaim& best = claims[bestIdx];

                for( size_t idx : idxs )
                {
                    if( claims[idx].name != best.name )
                    {
                        const NameClaim& other = claims[idx];
                        emit( ErcCode::MULTIPLE_NET_NAMES, si,
                              TrF( "Both {0} and {1} are attached to the same items; {0} will be used in the netlist",
                                   { best.name, other.name } ),
                              { best.item, other.item } );
                        break;
                    }
                }
            }
        }
    }

    // --------------------------------------------------------------------------------------
    // 14. different_unit_net
    // --------------------------------------------------------------------------------------
    void checkDifferentUnitNet()
    {
        if( !enabled( ErcCode::DIFFERENT_UNIT_NET ) )
            return;

        // Group active pins of multi-unit symbols by (reference, pin number)
        std::map<std::pair<std::string, std::string>, std::vector<int>> byRefPin;

        for( size_t i = 0; i < m_pins.size(); ++i )
        {
            const PlacedPin& pp = m_pins[i];

            if( !pp.lib || pp.lib->unitCount <= 1 )
                continue;

            if( pp.ref.empty() || pp.ref[0] == '#' || pp.ref.find( '?' ) != std::string::npos )
                continue;

            if( pp.libPin->type == PinType::NO_CONNECT )
                continue;

            byRefPin[{ pp.ref, pp.libPin->number }].push_back( (int) i );
        }

        for( const auto& [key, list] : byRefPin )
        {
            if( list.size() < 2 )
                continue;

            const PlacedPin& first = m_pins[(size_t) list[0]];

            for( size_t k = 1; k < list.size(); ++k )
            {
                const PlacedPin& other = m_pins[(size_t) list[k]];

                // Only compare pins belonging to different placed symbol instances
                if( other.sheet == first.sheet && other.symbol == first.symbol )
                    continue;

                if( other.net == first.net )
                    continue;

                std::string netFirst = ( first.net >= 0 && (size_t) first.net < m_sch.nets.size() )
                                           ? DisplayNetName( m_sch.nets[(size_t) first.net].name )
                                           : std::string();
                std::string netOther = ( other.net >= 0 && (size_t) other.net < m_sch.nets.size() )
                                           ? DisplayNetName( m_sch.nets[(size_t) other.net].name )
                                           : std::string();

                emit( ErcCode::DIFFERENT_UNIT_NET, first.sheet,
                      TrF( "Pin {0} is connected to both {1} and {2}", { key.second, netFirst, netOther } ),
                      { { describePin( first.ref, *first.libPin ), first.tip, first.uuid },
                        { describePin( other.ref, *other.libPin ), other.tip, other.uuid } } );
            }
        }
    }

    // --------------------------------------------------------------------------------------
    // 15. duplicate_reference & 16. unannotated
    // --------------------------------------------------------------------------------------
    void checkDuplicateReferenceAndUnannotated()
    {
        const bool chkDup = enabled( ErcCode::DUPLICATE_REFERENCE );
        const bool chkUnann = enabled( ErcCode::UNANNOTATED );

        if( !chkDup && !chkUnann )
            return;

        struct SymRec
        {
            int         sheet;
            int         symbol;
            std::string ref;
            std::string val;
            Pt          pos;
            std::string uuid;
        };

        std::map<std::pair<std::string, int>, SymRec> seen;

        for( size_t si = 0; si < m_sch.sheets.size(); ++si )
        {
            const SheetNode& node = m_sch.sheets[si];

            if( node.screen < 0 )
                continue;

            const SchScreen& sc = m_sch.screens[(size_t) node.screen];

            for( size_t s = 0; s < sc.symbols.size(); ++s )
            {
                const SchSymbol&  sym = sc.symbols[s];
                const LibSymbol*  lib = m_sch.Lib( sc, sym );
                const std::string ref = m_sch.Reference( node, sym );
                const std::string val = symbolValue( m_sch, node, sym );
                const int         unit = m_sch.Unit( node, sym );

                // Unannotated: empty reference or contains '?'
                if( ref.empty() || ref.find( '?' ) != std::string::npos )
                {
                    if( chkUnann )
                    {
                        emit( ErcCode::UNANNOTATED, (int) si, Tr( "Symbol not annotated" ),
                              { { describeSymbol( ref, val ), sym.pos, sym.uuid } } );
                    }

                    continue;
                }

                // Skip power symbols (starting with '#') for duplicate_reference
                if( !chkDup || ref[0] == '#' || ( lib && lib->power ) )
                    continue;

                SymRec cur { (int) si, (int) s, ref, val, sym.pos, sym.uuid };
                auto [it, ins] = seen.emplace( std::make_pair( ref, unit ), cur );

                if( !ins )
                {
                    const SymRec& prev = it->second;
                    emit( ErcCode::DUPLICATE_REFERENCE, (int) si,
                          TrF( "Duplicate reference {0}", { ref } ),
                          { { describeSymbol( cur.ref, cur.val ), cur.pos, cur.uuid },
                            { describeSymbol( prev.ref, prev.val ), prev.pos, prev.uuid } } );
                }
            }
        }
    }

    // --------------------------------------------------------------------------------------
    // 17. endpoint_off_grid
    // --------------------------------------------------------------------------------------
    void checkEndpointOffGrid()
    {
        if( !enabled( ErcCode::ENDPOINT_OFF_GRID ) )
            return;

        const int64_t stepIu = q( m_settings.connectionGridMm );

        if( stepIu <= 0 )
            return;

        // KiCad 10 checks endpoints per unique screen and reports them under sheet 0 ("/").
        std::set<int> seenScreens;

        for( size_t si = 0; si < m_sch.sheets.size(); ++si )
        {
            const SheetNode& node = m_sch.sheets[si];

            if( node.screen < 0 || !seenScreens.insert( node.screen ).second )
                continue;

            const SchScreen& sc = m_sch.screens[(size_t) node.screen];

            // Wires and buses (at most one violation per segment, at l.a)
            for( const SchLine& l : sc.lines )
            {
                if( l.kind != SchLine::WIRE && l.kind != SchLine::BUS )
                    continue;

                if( pointOffGrid( l.a, stepIu ) || pointOffGrid( l.b, stepIu ) )
                {
                    emit( ErcCode::ENDPOINT_OFF_GRID, 0,
                          Tr( "Symbol pin or wire end off connection grid" ),
                          { { describeWire( l ), l.a, l.uuid } } );
                }
            }

            // Bus entries (KiCad reports each off-grid endpoint separately at e.pos)
            for( const SchBusEntry& e : sc.busEntries )
            {
                if( pointOffGrid( e.pos, stepIu ) )
                {
                    emit( ErcCode::ENDPOINT_OFF_GRID, 0,
                          Tr( "Symbol pin or wire end off connection grid" ),
                          { { Tr( "Wire to bus entry" ), e.pos, e.uuid } } );
                }

                if( pointOffGrid( Pt( e.pos.x + e.size.x, e.pos.y + e.size.y ), stepIu ) )
                {
                    emit( ErcCode::ENDPOINT_OFF_GRID, 0,
                          Tr( "Symbol pin or wire end off connection grid" ),
                          { { Tr( "Wire to bus entry" ), e.pos, e.uuid } } );
                }
            }

            // Active symbol pins (at most one violation per placed symbol)
            std::set<int> reportedSymbol;

            for( int pidx : m_sheetPinIndices[si] )
            {
                const PlacedPin& pp = m_pins[(size_t) pidx];

                if( pp.isGlobalHiddenPower || reportedSymbol.count( pp.symbol ) )
                    continue;

                if( pointOffGrid( pp.tip, stepIu ) )
                {
                    reportedSymbol.insert( pp.symbol );
                    emit( ErcCode::ENDPOINT_OFF_GRID, 0,
                          Tr( "Symbol pin or wire end off connection grid" ),
                          { { describePin( pp.ref, *pp.libPin ), pp.tip, pp.uuid } } );
                }
            }
        }
    }

    // --------------------------------------------------------------------------------------
    // 20. missing_unit
    // --------------------------------------------------------------------------------------
    void checkMissingUnit()
    {
        if( !enabled( ErcCode::MISSING_UNIT ) )
            return;

        struct PartUnits
        {
            int           unitCount = 1;
            int           firstSheet = 0;
            std::string   ref;
            std::string   val;
            Pt            pos;
            std::string   uuid;
            std::set<int> present;
        };

        std::map<std::string, PartUnits> parts;

        for( int si : m_sheetOrder )
        {
            const SheetNode& node = m_sch.sheets[(size_t) si];

            if( node.screen < 0 )
                continue;

            const SchScreen& sc = m_sch.screens[(size_t) node.screen];

            for( size_t s = 0; s < sc.symbols.size(); ++s )
            {
                const SchSymbol& sym = sc.symbols[s];
                const LibSymbol* lib = m_sch.Lib( sc, sym );

                if( !lib || lib->unitCount <= 1 || lib->power )
                    continue;

                const std::string ref = m_sch.Reference( node, sym );

                if( ref.empty() || ref[0] == '#' || ref.find( '?' ) != std::string::npos )
                    continue;

                const int unit = m_sch.Unit( node, sym );
                auto [it, ins] = parts.emplace( ref, PartUnits() );

                if( ins )
                {
                    it->second.unitCount = lib->unitCount;
                    it->second.firstSheet = (int) si;
                    it->second.ref = ref;
                    it->second.val = symbolValue( m_sch, node, sym );
                    it->second.pos = sym.pos;
                    it->second.uuid = sym.uuid;
                }

                it->second.present.insert( unit );
            }
        }

        for( const auto& [ref, p] : parts )
        {
            std::string missing;

            for( int u = 1; u <= p.unitCount; ++u )
            {
                if( p.present.count( u ) )
                    continue;

                if( !missing.empty() )
                    missing += ", ";

                missing += unitLetter( u );
            }

            if( missing.empty() )
                continue;

            emit( ErcCode::MISSING_UNIT, p.firstSheet,
                  TrF( "Symbol {0} has unplaced units [ {1} ]", { p.ref, missing } ),
                  { { describeSymbol( p.ref, p.val ), p.pos, p.uuid } } );
        }
    }

    // --------------------------------------------------------------------------------------
    // Exclusions
    // --------------------------------------------------------------------------------------
    void applyExclusions()
    {
        if( m_settings.exclusions.empty() )
            return;

        for( ErcViolation& v : m_out )
        {
            for( const ErcExclusion& ex : m_settings.exclusions )
            {
                if( matchesExclusion( v, ex ) )
                {
                    v.severity = ErcSeverity::EXCLUSION;
                    break;
                }
            }
        }
    }

    const Schematic&                m_sch;
    const ErcSettings&              m_settings;
    std::vector<PlacedPin>          m_pins;
    std::vector<PlacedLabel>        m_labels;
    std::vector<PlacedSheetPin>     m_sheetPins;
    std::vector<std::vector<int>>   m_netPins;
    std::vector<std::vector<int>>   m_netLabels;
    std::vector<std::vector<int>>   m_netSheetPins;
    std::vector<std::vector<std::pair<int, int>>> m_netNoConnects;
    std::vector<std::vector<int>>   m_sheetPinIndices;
    std::vector<std::vector<int>>   m_sheetLabelIndices;
    std::vector<std::vector<int>>   m_sheetSheetPinIndices;
    std::vector<int>                m_sheetOrder;
    std::vector<int>                m_sheetPageRank;
    std::vector<SheetGeom>          m_geoms;
    std::vector<ErcViolation>       m_out;
};

} // anonymous namespace


const char* ErcKey( ErcCode aCode )
{
    return ERC_CODES[(int) aCode].key;
}


const char* ErcTitle( ErcCode aCode )
{
    return ERC_CODES[(int) aCode].title;
}


ErcSeverity DefaultErcSeverity( ErcCode aCode )
{
    return ERC_CODES[(int) aCode].severity;
}


ErcSettings::ErcSettings()
{
    for( int i = 0; i < (int) ErcCode::COUNT; ++i )
        severity[i] = ERC_CODES[i].severity;

    for( int r = 0; r < 12; ++r )
        for( int c = 0; c < 12; ++c )
            pinMap[r][c] = DEFAULT_PIN_MAP[r][c];
}


ErcSettings ResolveErcSettings( const char* aProject, size_t aProjectLen )
{
    ErcSettings S;

    if( !aProject || aProjectLen == 0 )
        return S;

    JValue      root;
    std::string err;

    if( !ParseJson( aProject, aProjectLen, root, err, MAX_NUMBER ) )
        return S;

    // Schematic connection grid size (in mils, default 50 mil = 1.27 mm; 0 disables off-grid check)
    if( const JValue* sch = root.Get( "schematic" ); sch && sch->IsObject() )
    {
        if( const JValue* grid = sch->Get( "connection_grid_size" ); grid && grid->type == JValue::NUM )
            S.connectionGridMm = grid->n > 0.0 ? grid->n * 0.0254 : 0.0;
    }

    const JValue* erc = root.Get( "erc" );

    if( !erc || !erc->IsObject() )
        return S;

    // Rule severities
    if( const JValue* sevs = erc->Get( "rule_severities" ); sevs && sevs->IsObject() )
    {
        for( int i = 0; i < (int) ErcCode::COUNT; ++i )
        {
            const JValue* v = sevs->Get( ERC_CODES[i].key );

            if( !v || !v->IsString() )
                continue;

            if( v->s == "error" )
                S.severity[i] = ErcSeverity::ERROR;
            else if( v->s == "warning" )
                S.severity[i] = ErcSeverity::WARNING;
            else if( v->s == "ignore" )
                S.severity[i] = ErcSeverity::IGNORE;
        }
    }

    // 12x12 pin-to-pin matrix
    if( const JValue* pm = erc->Get( "pin_map" ); pm && pm->IsArray() && pm->arr.size() == 12 )
    {
        for( size_t r = 0; r < 12; ++r )
        {
            const JValue& row = pm->arr[r];

            if( !row.IsArray() || row.arr.size() != 12 )
                continue;

            for( size_t c = 0; c < 12; ++c )
            {
                int val = (int) std::llround( row.arr[c].Num( (double) S.pinMap[r][c] ) );
                S.pinMap[r][c] = (uint8_t) std::clamp( val, 0, 2 );
            }
        }
    }

    // Exclusions: "type|...|uuid1|uuid2"
    if( const JValue* excls = erc->Get( "erc_exclusions" ); excls && excls->IsArray() )
    {
        for( const JValue& e : excls->arr )
        {
            if( !e.IsString() || e.s.empty() )
                continue;

            ErcExclusion ex;
            size_t       pos = 0;
            int          field = 0;

            while( pos <= e.s.size() )
            {
                size_t      bar = e.s.find( '|', pos );
                std::string tok = bar == std::string::npos ? e.s.substr( pos ) : e.s.substr( pos, bar - pos );

                if( field == 0 )
                {
                    ex.type = tok;
                }
                else
                {
                    std::string u = extractUuid( tok );

                    if( !u.empty() )
                        ex.uuids.push_back( std::move( u ) );
                }

                ++field;

                if( bar == std::string::npos )
                    break;

                pos = bar + 1;
            }

            if( !ex.type.empty() && !ex.uuids.empty() )
                S.exclusions.push_back( std::move( ex ) );
        }
    }

    return S;
}


std::vector<ErcViolation> RunSchematicErc( const Schematic& aSch, const ErcSettings& aSettings )
{
    return ErcRunner( aSch, aSettings ).Run();
}

} // namespace kp
