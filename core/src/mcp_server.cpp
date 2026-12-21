/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */
#include "mcp_server.h"

#include "board.h"
#include "document.h"
#include "edit.h"
#include "geom.h"
#include "i18n.h"
#include "json.h"
#include "kpcore.h"
#include "kpcore_access.h"
#include "pick.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace kp
{

/// State of a request waiting for the user's answer (McpHost::Ask returned -1).
struct McpServer::Pending
{
    enum Kind
    {
        CONNECT,
        SAVE
    };

    Kind        kind = CONNECT;
    std::string idJson;
    std::string protocol;
    std::string clientName;
};


/// Open board handles resolved once by McpServer::callTool and passed to each tool handler.
struct McpServer::ToolContext
{
    kp_doc*      doc = nullptr;
    kp_board*    kb = nullptr;
    const Board* board = nullptr;
    Document*    docCpp = nullptr;
};


namespace
{

constexpr size_t MAX_LOG_LINES = 200;

/// Lower-case copy of an ASCII string (for case-insensitive substring matching).
std::string toLower( const std::string& aText )
{
    std::string out = aText;

    for( char& c : out )
        c = (char) std::tolower( (unsigned char) c );

    return out;
}


/// True when aNeedle is a case-insensitive substring of aHaystack.
bool containsCI( const std::string& aHaystack, const std::string& aNeedle )
{
    if( aNeedle.empty() )
        return true;

    return toLower( aHaystack ).find( toLower( aNeedle ) ) != std::string::npos;
}


/// JSON-RPC 2.0 success reply with an already-serialized result JSON.
std::string rpcResult( const std::string& aIdJson, const std::string& aResultJson )
{
    JWriter w;
    w.BeginObject()
            .Key( "jsonrpc" )
            .Str( "2.0" )
            .Key( "id" )
            .Raw( aIdJson )
            .Key( "result" )
            .Raw( aResultJson )
            .EndObject();
    return w.Text();
}


/// JSON-RPC 2.0 error reply.
std::string rpcError( const std::string& aIdJson, int aCode, const std::string& aMessage )
{
    JWriter w;
    w.BeginObject()
            .Key( "jsonrpc" )
            .Str( "2.0" )
            .Key( "id" )
            .Raw( aIdJson )
            .Key( "error" )
            .BeginObject()
            .Key( "code" )
            .Int( aCode )
            .Key( "message" )
            .Str( aMessage )
            .EndObject()
            .EndObject();
    return w.Text();
}


/// MCP tool result carrying compact JSON text (isError = false).
std::string toolResult( const std::string& aIdJson, const std::string& aJsonText )
{
    JWriter res;
    res.BeginObject()
            .Key( "content" )
            .BeginArray()
            .BeginObject()
            .Key( "type" )
            .Str( "text" )
            .Key( "text" )
            .Str( aJsonText )
            .EndObject()
            .EndArray()
            .Key( "isError" )
            .Bool( false )
            .EndObject();
    return rpcResult( aIdJson, res.Text() );
}


/// MCP tool failure result (isError = true).
std::string toolError( const std::string& aIdJson, const std::string& aMessage )
{
    JWriter res;
    res.BeginObject()
            .Key( "content" )
            .BeginArray()
            .BeginObject()
            .Key( "type" )
            .Str( "text" )
            .Key( "text" )
            .Str( aMessage )
            .EndObject()
            .EndArray()
            .Key( "isError" )
            .Bool( true )
            .EndObject();
    return rpcResult( aIdJson, res.Text() );
}


/// Initialize response body for an accepted connection.
std::string initResult( const std::string& aIdJson, const std::string& aProtocol )
{
    static const char* instructions =
            "All coordinates and sizes are in millimetres in KiCad's board frame (x right, y down, "
            "angles in degrees counter-clockwise). Every edit is one undo step in Netloom. "
            "Check run_drc after making changes; save asks the user before writing to disk.";

    JWriter res;
    res.BeginObject()
            .Key( "protocolVersion" )
            .Str( aProtocol )
            .Key( "capabilities" )
            .BeginObject()
            .Key( "tools" )
            .BeginObject()
            .Key( "listChanged" )
            .Bool( false )
            .EndObject()
            .EndObject()
            .Key( "serverInfo" )
            .BeginObject()
            .Key( "name" )
            .Str( "Netloom" )
            .Key( "version" )
            .Str( kp_core_version() )
            .EndObject()
            .Key( "instructions" )
            .Str( instructions )
            .EndObject();
    return rpcResult( aIdJson, res.Text() );
}


/// Choose the negotiated MCP protocol version.
std::string pickProtocol( const JValue* aParams )
{
    const JValue* pv = aParams ? aParams->Get( "protocolVersion" ) : nullptr;

    if( pv && pv->IsString() )
    {
        if( pv->s == "2025-06-18" || pv->s == "2025-03-26" || pv->s == "2024-11-05" )
            return pv->s;
    }

    return "2025-06-18";
}


/// Extract a client name from initialize params, defaulting to "an AI client".
std::string pickClientName( const JValue* aParams )
{
    const JValue* ci = aParams ? aParams->Get( "clientInfo" ) : nullptr;
    const JValue* nm = ci ? ci->Get( "name" ) : nullptr;

    if( nm && nm->IsString() && !nm->s.empty() )
        return nm->s;

    return "an AI client";
}


/// Canonical name of a board layer index, or "" if out of range.
std::string layerNameOf( const Board& aBoard, int aLayer )
{
    if( aLayer < 0 || aLayer >= (int) aBoard.layers.size() )
        return std::string();

    return aBoard.layers[(size_t) aLayer].canonical;
}


/// Net name of a board net index, or "" for net 0 / out of range.
std::string netNameOf( const Board& aBoard, int aNet )
{
    if( aNet <= 0 || aNet >= (int) aBoard.nets.size() )
        return std::string();

    return aBoard.nets[(size_t) aNet];
}


/// String name of a pad shape enum.
const char* padShapeName( PadShape aShape )
{
    switch( aShape )
    {
    case PadShape::CIRCLE: return "circle";
    case PadShape::RECT: return "rect";
    case PadShape::OVAL: return "oval";
    case PadShape::TRAPEZOID: return "trapezoid";
    case PadShape::ROUNDRECT: return "roundrect";
    case PadShape::CHAMFERED_RECT: return "chamfered_rect";
    case PadShape::CUSTOM: return "custom";
    }

    return "circle";
}


/// Stable item identifier (KiCad UUID when present, else "kind:N").
std::string itemId( const Board& aBoard, int aType, int aIndex )
{
    if( aIndex < 0 )
        return std::string();

    switch( aType )
    {
    case KP_ITEM_TRACK:
        if( aIndex < (int) aBoard.tracks.size() )
        {
            const std::string& u = aBoard.tracks[(size_t) aIndex].uuid;
            return u.empty() ? "track:" + std::to_string( aIndex ) : u;
        }

        break;

    case KP_ITEM_ARC:
        if( aIndex < (int) aBoard.arcs.size() )
        {
            const std::string& u = aBoard.arcs[(size_t) aIndex].uuid;
            return u.empty() ? "arc:" + std::to_string( aIndex ) : u;
        }

        break;

    case KP_ITEM_VIA:
        if( aIndex < (int) aBoard.vias.size() )
        {
            const std::string& u = aBoard.vias[(size_t) aIndex].uuid;
            return u.empty() ? "via:" + std::to_string( aIndex ) : u;
        }

        break;

    case KP_ITEM_ZONE:
        if( aIndex < (int) aBoard.zones.size() )
        {
            const std::string& u = aBoard.zones[(size_t) aIndex].uuid;
            return u.empty() ? "zone:" + std::to_string( aIndex ) : u;
        }

        break;

    case KP_ITEM_FOOTPRINT:
        if( aIndex < (int) aBoard.footprints.size() )
        {
            const std::string& r = aBoard.footprints[(size_t) aIndex].reference;
            return "footprint:" + ( r.empty() ? std::to_string( aIndex ) : r );
        }

        break;

    case KP_ITEM_PAD:
        if( aIndex < (int) aBoard.pads.size() )
        {
            const Pad& p = aBoard.pads[(size_t) aIndex];

            if( !p.uuid.empty() )
                return p.uuid;

            if( p.footprint >= 0 && p.footprint < (int) aBoard.footprints.size()
                && !aBoard.footprints[(size_t) p.footprint].reference.empty() )
            {
                return "pad:" + aBoard.footprints[(size_t) p.footprint].reference + ":" + p.number;
            }

            return "pad:" + std::to_string( aIndex );
        }

        break;

    case KP_ITEM_SHAPE:
        return "shape:" + std::to_string( aIndex );

    case KP_ITEM_TEXT:
        return "text:" + std::to_string( aIndex );

    default:
        break;
    }

    return std::string();
}


/// Parse a non-negative integer from a string (strict digits only).
bool parseNonNegInt( const std::string& aText, int& aOut )
{
    if( aText.empty() )
        return false;

    long long val = 0;

    for( char c : aText )
    {
        if( c < '0' || c > '9' )
            return false;

        val = val * 10 + ( c - '0' );

        if( val > std::numeric_limits<int>::max() )
            return false;
    }

    aOut = (int) val;
    return true;
}


/// Find a unique footprint by exact reference designator.
bool findFootprint( const Board& aBoard, const std::string& aRef, int& aIndex, std::string& aError )
{
    int found = -1;
    int count = 0;

    for( size_t i = 0; i < aBoard.footprints.size(); ++i )
    {
        if( aBoard.footprints[i].reference == aRef )
        {
            found = (int) i;
            ++count;
        }
    }

    if( count == 0 )
    {
        aError = "Footprint not found: " + aRef;
        return false;
    }

    if( count > 1 )
    {
        aError = "Multiple footprints share reference " + aRef + ".";
        return false;
    }

    aIndex = found;
    return true;
}


/// Find a net by exact name ("" -> net 0). On miss, suggests up to 5 nets containing aName.
bool findNet( const Board& aBoard, const std::string& aName, int& aNet, std::string& aError )
{
    if( aName.empty() )
    {
        aNet = 0;
        return true;
    }

    for( size_t i = 1; i < aBoard.nets.size(); ++i )
    {
        if( aBoard.nets[i] == aName )
        {
            aNet = (int) i;
            return true;
        }
    }

    std::vector<std::string> suggestions;

    for( size_t i = 1; i < aBoard.nets.size() && suggestions.size() < 5; ++i )
    {
        if( containsCI( aBoard.nets[i], aName ) )
            suggestions.push_back( aBoard.nets[i] );
    }

    aError = "Net not found: " + aName + ".";

    if( !suggestions.empty() )
    {
        aError += " Matching nets: ";

        for( size_t i = 0; i < suggestions.size(); ++i )
        {
            if( i > 0 )
                aError += ", ";

            aError += suggestions[i];
        }

        aError += ".";
    }

    return false;
}


/// Find a layer by canonical name, optionally requiring a copper layer.
bool findLayer( const Board& aBoard, const std::string& aName, bool aCopperOnly, int& aLayer, std::string& aError )
{
    int idx = aBoard.LayerIndex( aName );

    if( idx < 0 || idx >= (int) aBoard.layers.size() )
    {
        aError = "Unknown layer: " + aName;
        return false;
    }

    if( aCopperOnly && aBoard.layers[(size_t) idx].kind != LayerKind::COPPER )
    {
        aError = "Layer is not a copper layer: " + aName;
        return false;
    }

    aLayer = idx;
    return true;
}


/// Read a required string argument from a JSON object.
bool reqString( const JValue& aArgs, const char* aKey, std::string& aOut, std::string& aError )
{
    const JValue* v = aArgs.Get( aKey );

    if( !v || !v->IsString() )
    {
        aError = std::string( "Missing or invalid string parameter: " ) + aKey;
        return false;
    }

    aOut = v->s;
    return true;
}


/// Read an optional string argument; sets aPresent = true if supplied.
bool optString( const JValue& aArgs, const char* aKey, std::string& aOut, bool& aPresent, std::string& aError )
{
    aPresent = false;
    const JValue* v = aArgs.Get( aKey );

    if( !v || v->type == JValue::NUL )
        return true;

    if( !v->IsString() )
    {
        aError = std::string( "Parameter must be a string: " ) + aKey;
        return false;
    }

    aOut = v->s;
    aPresent = true;
    return true;
}


/// Read a required finite number argument.
bool reqNumber( const JValue& aArgs, const char* aKey, double& aOut, std::string& aError )
{
    const JValue* v = aArgs.Get( aKey );

    if( !v || v->type != JValue::NUM || !std::isfinite( v->n ) )
    {
        aError = std::string( "Missing or invalid numeric parameter: " ) + aKey;
        return false;
    }

    aOut = v->n;
    return true;
}


/// Read an optional finite number argument, keeping aOut as default when absent.
bool optNumber( const JValue& aArgs, const char* aKey, double& aOut, std::string& aError )
{
    const JValue* v = aArgs.Get( aKey );

    if( !v || v->type == JValue::NUL )
        return true;

    if( v->type != JValue::NUM || !std::isfinite( v->n ) )
    {
        aError = std::string( "Parameter must be a number: " ) + aKey;
        return false;
    }

    aOut = v->n;
    return true;
}


/// Read an optional integer argument with bounds.
bool optInt( const JValue& aArgs, const char* aKey, int& aOut, int aMin, int aMax, std::string& aError )
{
    const JValue* v = aArgs.Get( aKey );

    if( !v || v->type == JValue::NUL )
        return true;

    if( v->type != JValue::NUM || !std::isfinite( v->n ) || std::trunc( v->n ) != v->n )
    {
        aError = std::string( "Parameter must be an integer: " ) + aKey;
        return false;
    }

    if( v->n < aMin )
    {
        aError = std::string( "Parameter is below minimum: " ) + aKey;
        return false;
    }

    aOut = v->n > aMax ? aMax : (int) v->n;
    return true;
}


/// Read an optional boolean argument.
bool optBool( const JValue& aArgs, const char* aKey, bool& aOut, std::string& aError )
{
    const JValue* v = aArgs.Get( aKey );

    if( !v || v->type == JValue::NUL )
        return true;

    if( v->type != JValue::BOOL )
    {
        aError = std::string( "Parameter must be a boolean: " ) + aKey;
        return false;
    }

    aOut = v->b;
    return true;
}


/// Parse a required polyline "points" array of 2..500 [x, y] coordinate pairs.
bool parsePoints( const JValue& aArgs, Path& aOut, std::string& aError )
{
    const JValue* v = aArgs.Get( "points" );

    if( !v || !v->IsArray() )
    {
        aError = "Missing or invalid 'points' array.";
        return false;
    }

    if( v->arr.size() < 2 || v->arr.size() > 500 )
    {
        aError = "'points' must contain between 2 and 500 [x, y] pairs.";
        return false;
    }

    aOut.clear();
    aOut.reserve( v->arr.size() );

    for( size_t i = 0; i < v->arr.size(); ++i )
    {
        const JValue& pt = v->arr[i];

        if( !pt.IsArray() || pt.arr.size() != 2 || pt.arr[0].type != JValue::NUM || pt.arr[1].type != JValue::NUM
            || !std::isfinite( pt.arr[0].n ) || !std::isfinite( pt.arr[1].n ) )
        {
            aError = "Point at index " + std::to_string( i ) + " must be [x, y] numbers.";
            return false;
        }

        aOut.emplace_back( pt.arr[0].n, pt.arr[1].n );
    }

    return true;
}


/// True if aPad contains aPoint on aLayer (using exact pad primitives).
bool padContainsPoint( const Board& aBoard, const Pad& aPad, int aLayer, const Pt& aPoint )
{
    const PadGeom&    g = PadGeomOnLayer( aBoard, aPad, aLayer );
    std::vector<Prim> prims;
    PadPrims( aPad, g, 0.0, prims );

    Prim probe;
    probe.kind = Prim::POINT;
    probe.a = aPoint;
    probe.r = 0.0;
    probe.Finish();

    for( const Prim& p : prims )
    {
        if( PrimDistance( probe, p ) <= 1e-6 )
            return true;
    }

    return false;
}


/// Find the net of copper at aPoint on aLayer (>= 0: that copper layer; < 0: any copper layer).
int copperNetAt( const Board& aBoard, const Pt& aPoint, int aLayer )
{
    // 1. Pads whose copper shape contains the point.
    for( const Pad& pad : aBoard.pads )
    {
        if( pad.net <= 0 )
            continue;

        for( int l : pad.layers )
        {
            if( l < 0 || l >= (int) aBoard.layers.size() || aBoard.layers[(size_t) l].kind != LayerKind::COPPER )
                continue;

            if( aLayer >= 0 && l != aLayer )
                continue;

            if( padContainsPoint( aBoard, pad, l, aPoint ) )
                return pad.net;
        }
    }

    // 2. Vias covering the point.
    for( const Via& via : aBoard.vias )
    {
        if( via.net <= 0 )
            continue;

        double dist = std::hypot( aPoint.x - via.pos.x, aPoint.y - via.pos.y );

        if( aLayer >= 0 )
        {
            double sz = 0.0;

            if( ViaOnLayer( aBoard, via, aLayer, &sz ) && dist <= sz / 2.0 + 1e-6 )
                return via.net;
        }
        else
        {
            for( int l : aBoard.copperStack )
            {
                double sz = 0.0;

                if( ViaOnLayer( aBoard, via, l, &sz ) && dist <= sz / 2.0 + 1e-6 )
                    return via.net;
            }
        }
    }

    // 3. Track ends within half their width (and track body when searching any layer for a via).
    for( const Track& tr : aBoard.tracks )
    {
        if( tr.net <= 0 || tr.layer < 0 || tr.layer >= (int) aBoard.layers.size()
            || aBoard.layers[(size_t) tr.layer].kind != LayerKind::COPPER )
            continue;

        if( aLayer >= 0 && tr.layer != aLayer )
            continue;

        double hw = tr.width / 2.0 + 1e-6;

        if( std::hypot( aPoint.x - tr.start.x, aPoint.y - tr.start.y ) <= hw
            || std::hypot( aPoint.x - tr.end.x, aPoint.y - tr.end.y ) <= hw )
            return tr.net;

        if( aLayer < 0 && PointSegmentDistance( aPoint, tr.start, tr.end ) <= hw )
            return tr.net;
    }

    // 4. Arc ends within half their width (and arc body when searching any layer for a via).
    for( const ArcTrack& arc : aBoard.arcs )
    {
        if( arc.net <= 0 || arc.layer < 0 || arc.layer >= (int) aBoard.layers.size()
            || aBoard.layers[(size_t) arc.layer].kind != LayerKind::COPPER )
            continue;

        if( aLayer >= 0 && arc.layer != aLayer )
            continue;

        double hw = arc.width / 2.0 + 1e-6;

        if( std::hypot( aPoint.x - arc.start.x, aPoint.y - arc.start.y ) <= hw
            || std::hypot( aPoint.x - arc.end.x, aPoint.y - arc.end.y ) <= hw )
            return arc.net;

        if( aLayer < 0 )
        {
            Path pts;
            ArcToPoints( pts, arc.start, arc.mid, arc.end, 0.01 );

            for( size_t i = 0; i + 1 < pts.size(); ++i )
            {
                if( PointSegmentDistance( aPoint, pts[i], pts[i + 1] ) <= hw )
                    return arc.net;
            }
        }
    }

    return 0;
}


/// Write the common DRC delta object after a board edit.
void writeDrcSummary( JWriter& aW, int aErrors, int aWarnings, int aUnconnected, int aBeforeErrors, int aBeforeWarnings )
{
    aW.Key( "drc" )
            .BeginObject()
            .Key( "errors" )
            .Int( aErrors )
            .Key( "warnings" )
            .Int( aWarnings )
            .Key( "unconnected" )
            .Int( aUnconnected )
            .Key( "errors_change" )
            .Int( aErrors - aBeforeErrors )
            .Key( "warnings_change" )
            .Int( aWarnings - aBeforeWarnings )
            .EndObject();
}


/// Normalize an angle difference into (-180, 180].
double normalizeDelta( double aDeg )
{
    double d = std::fmod( aDeg, 360.0 );

    if( d > 180.0 )
        d -= 360.0;

    if( d <= -180.0 )
        d += 360.0;

    if( std::fabs( d ) < 1e-9 )
        d = 0.0;

    return d;
}


/// Helper for writing a single JSON schema property.
void schemaProp( JWriter& aW, const char* aName, const char* aType, const char* aDesc )
{
    aW.Key( aName )
            .BeginObject()
            .Key( "type" )
            .Str( aType )
            .Key( "description" )
            .Str( aDesc )
            .EndObject();
}


/// Helper for writing a polyline "points" schema property (2..500 [x, y] pairs).
void schemaPointsProp( JWriter& aW, const char* aDesc )
{
    aW.Key( "points" )
            .BeginObject()
            .Key( "type" )
            .Str( "array" )
            .Key( "description" )
            .Str( aDesc )
            .Key( "minItems" )
            .Int( 2 )
            .Key( "maxItems" )
            .Int( 500 )
            .Key( "items" )
            .BeginObject()
            .Key( "type" )
            .Str( "array" )
            .Key( "items" )
            .BeginObject()
            .Key( "type" )
            .Str( "number" )
            .EndObject()
            .Key( "minItems" )
            .Int( 2 )
            .Key( "maxItems" )
            .Int( 2 )
            .EndObject()
            .EndObject();
}


/// Helper to begin a tool descriptor entry in tools/list.
void beginToolSchema( JWriter& aW, const char* aName, const char* aDesc )
{
    aW.BeginObject()
            .Key( "name" )
            .Str( aName )
            .Key( "description" )
            .Str( aDesc )
            .Key( "inputSchema" )
            .BeginObject()
            .Key( "type" )
            .Str( "object" )
            .Key( "properties" )
            .BeginObject();
}


/// Helper to end a tool descriptor entry with required keys and additionalProperties: false.
void endToolSchema( JWriter& aW, std::initializer_list<const char*> aRequired )
{
    aW.EndObject().Key( "required" ).BeginArray();

    for( const char* req : aRequired )
        aW.Str( req );

    aW.EndArray().Key( "additionalProperties" ).Bool( false ).EndObject().EndObject();
}


/// Write the read-only board inspection tool schemas for tools/list.
void writeReadToolSchemas( JWriter& aW )
{
    beginToolSchema( aW, "board_info",
                     "Return general information about the open board: name, modified and undo state, "
                     "dimensions and bounds in mm, layer names, item counts, and unconnected airwires." );
    endToolSchema( aW, {} );

    beginToolSchema( aW, "list_footprints",
                     "List footprints on the board with reference, value, library id, position, angle, "
                     "side, and pad count. Supports case-insensitive substring filtering and paging." );
    schemaProp( aW, "match", "string", "Optional case-insensitive substring to match against reference or value." );
    schemaProp( aW, "offset", "integer", "First item index to return (default 0)." );
    schemaProp( aW, "limit", "integer", "Maximum number of items to return (default 100, max 1000)." );
    endToolSchema( aW, {} );

    beginToolSchema( aW, "get_footprint",
                     "Return detailed information for one footprint by exact reference, including all "
                     "pads with board-frame positions, nets, layers, shapes, sizes, drills, and angles." );
    schemaProp( aW, "reference", "string", "Exact footprint reference designator (for example 'R1')." );
    endToolSchema( aW, { "reference" } );

    beginToolSchema( aW, "list_nets",
                     "List named electrical nets on the board with pad counts (excluding the empty net). "
                     "Supports case-insensitive substring filtering and paging." );
    schemaProp( aW, "match", "string", "Optional case-insensitive substring to match against net names." );
    schemaProp( aW, "offset", "integer", "First item index to return (default 0)." );
    schemaProp( aW, "limit", "integer", "Maximum number of items to return (default 100, max 1000)." );
    endToolSchema( aW, {} );

    beginToolSchema( aW, "list_tracks",
                     "List copper tracks and arc tracks with ids, layers, endpoints, widths, and nets. "
                     "Can filter by exact net name and/or canonical layer name." );
    schemaProp( aW, "net", "string", "Optional exact net name to filter by." );
    schemaProp( aW, "layer", "string", "Optional canonical layer name (for example 'F.Cu')." );
    schemaProp( aW, "offset", "integer", "First item index to return (default 0)." );
    schemaProp( aW, "limit", "integer", "Maximum number of items to return (default 100, max 1000)." );
    endToolSchema( aW, {} );

    beginToolSchema( aW, "list_vias",
                     "List vias on the board with ids, positions, sizes, drills, nets, and span layers. "
                     "Can filter by exact net name." );
    schemaProp( aW, "net", "string", "Optional exact net name to filter by." );
    schemaProp( aW, "offset", "integer", "First item index to return (default 0)." );
    schemaProp( aW, "limit", "integer", "Maximum number of items to return (default 100, max 1000)." );
    endToolSchema( aW, {} );
}


/// Write the board editing, DRC, undo, and save tool schemas for tools/list.
void writeEditToolSchemas( JWriter& aW )
{
    beginToolSchema( aW, "add_track",
                     "Add an exact polyline of straight copper track segments on one copper layer in a "
                     "single undo step. If net is omitted, the net is inferred from copper at the first "
                     "or last point." );
    schemaPointsProp( aW, "Ordered polyline vertices [[x, y], ...] in mm (2 to 500 points)." );
    schemaProp( aW, "layer", "string", "Canonical copper layer name (for example 'F.Cu' or 'B.Cu')." );
    schemaProp( aW, "width", "number", "Track width in mm (default 0.25)." );
    schemaProp( aW, "net", "string", "Optional exact net name (omit to infer from copper at the ends)." );
    endToolSchema( aW, { "points", "layer" } );

    beginToolSchema( aW, "route",
                     "Route a 45-degree track from a stroke of waypoints on a copper layer, automatically "
                     "snapping to pads/vias/tracks, adding vias for layer changes, pushing other nets "
                     "aside when shove is enabled, and refusing shorts." );
    schemaPointsProp( aW, "Ordered stroke waypoints [[x, y], ...] in mm (2 to 500 points)." );
    schemaProp( aW, "layer", "string", "Canonical copper layer name (for example 'F.Cu')." );
    schemaProp( aW, "width", "number", "Track width in mm (default 0.25)." );
    schemaProp( aW, "clearance", "number", "Clearance to other nets in mm (default 0.2)." );
    schemaProp( aW, "shove", "boolean", "Push other nets' tracks aside when in the way (default true)." );
    endToolSchema( aW, { "points", "layer" } );

    beginToolSchema( aW, "add_via",
                     "Add a through via at (x, y) in mm. If net is omitted, the net is inferred from "
                     "copper at that point on any copper layer." );
    schemaProp( aW, "x", "number", "X coordinate in mm." );
    schemaProp( aW, "y", "number", "Y coordinate in mm." );
    schemaProp( aW, "size", "number", "Via outer diameter in mm (default 0.6)." );
    schemaProp( aW, "drill", "number", "Via drill diameter in mm (default 0.3)." );
    schemaProp( aW, "net", "string", "Optional exact net name (omit to infer from copper at the point)." );
    endToolSchema( aW, { "x", "y" } );

    beginToolSchema( aW, "move_footprint",
                     "Move a footprint to an absolute (x, y) board position in mm in one undo step." );
    schemaProp( aW, "reference", "string", "Exact footprint reference designator." );
    schemaProp( aW, "x", "number", "Target absolute X coordinate in mm." );
    schemaProp( aW, "y", "number", "Target absolute Y coordinate in mm." );
    endToolSchema( aW, { "reference", "x", "y" } );

    beginToolSchema( aW, "rotate_footprint",
                     "Rotate a footprint to an absolute angle in degrees (counter-clockwise in KiCad's "
                     "board frame) in one undo step." );
    schemaProp( aW, "reference", "string", "Exact footprint reference designator." );
    schemaProp( aW, "angle", "number", "Target absolute angle in degrees." );
    endToolSchema( aW, { "reference", "angle" } );

    beginToolSchema( aW, "delete_item",
                     "Delete a track, arc, via, zone (by UUID or fallback id like 'track:0'), or a "
                     "footprint (using 'footprint:REF') in one undo step." );
    schemaProp( aW, "id", "string", "Item identifier (UUID, 'track:N', 'arc:N', 'via:N', 'zone:N', or 'footprint:REF')." );
    endToolSchema( aW, { "id" } );

    beginToolSchema( aW, "run_drc",
                     "Run the Design Rule Check on the open board using project and custom rules when "
                     "available, returning error/warning counts, unconnected airwires, and violation details." );
    schemaProp( aW, "limit", "integer", "Maximum number of violations to return (default 50, max 500)." );
    endToolSchema( aW, {} );

    beginToolSchema( aW, "undo",
                     "Undo the AI's own last board change, provided no other edits happened since. "
                     "Consecutive AI edits can be undone one by one." );
    endToolSchema( aW, {} );

    beginToolSchema( aW, "save",
                     "Ask the user for permission and save the open board to disk if it has unsaved changes." );
    endToolSchema( aW, {} );
}


/// Collect all non-empty track UUIDs currently present on aBoard.
std::unordered_set<std::string> collectTrackUuids( const Board& aBoard )
{
    std::unordered_set<std::string> out;
    out.reserve( aBoard.tracks.size() );

    for( const Track& tr : aBoard.tracks )
    {
        if( !tr.uuid.empty() )
            out.insert( tr.uuid );
    }

    return out;
}


/// Collect all non-empty via UUIDs currently present on aBoard.
std::unordered_set<std::string> collectViaUuids( const Board& aBoard )
{
    std::unordered_set<std::string> out;
    out.reserve( aBoard.vias.size() );

    for( const Via& v : aBoard.vias )
    {
        if( !v.uuid.empty() )
            out.insert( v.uuid );
    }

    return out;
}


/// True when two board points lie within aTol mm of each other.
bool ptsClose( const Pt& aA, const Pt& aB, double aTol )
{
    return std::hypot( aA.x - aB.x, aA.y - aB.y ) <= aTol;
}


/// True when aTrack's endpoints match (aStart, aEnd) in either direction within aTol mm.
bool trackMatchesSeg( const Track& aTrack, const Pt& aStart, const Pt& aEnd, double aTol )
{
    return ( ptsClose( aTrack.start, aStart, aTol ) && ptsClose( aTrack.end, aEnd, aTol ) )
           || ( ptsClose( aTrack.start, aEnd, aTol ) && ptsClose( aTrack.end, aStart, aTol ) );
}


/// Return indices of tracks whose UUID was not in aOldUuids (or appended tracks if UUID-less).
std::vector<int> findNewTrackIndices( const Board& aBoard, const std::unordered_set<std::string>& aOldUuids,
                                      size_t aExpectedExisting )
{
    std::vector<int> out;

    for( size_t i = 0; i < aBoard.tracks.size(); ++i )
    {
        const std::string& u = aBoard.tracks[i].uuid;

        if( !u.empty() && aOldUuids.find( u ) == aOldUuids.end() )
            out.push_back( (int) i );
    }

    if( out.empty() && aBoard.tracks.size() > aExpectedExisting )
    {
        for( size_t i = aExpectedExisting; i < aBoard.tracks.size(); ++i )
            out.push_back( (int) i );
    }

    return out;
}


/// Return indices of vias whose UUID was not in aOldUuids (or appended vias if UUID-less).
std::vector<int> findNewViaIndices( const Board& aBoard, const std::unordered_set<std::string>& aOldUuids,
                                    size_t aExpectedExisting )
{
    std::vector<int> out;

    for( size_t i = 0; i < aBoard.vias.size(); ++i )
    {
        const std::string& u = aBoard.vias[i].uuid;

        if( !u.empty() && aOldUuids.find( u ) == aOldUuids.end() )
            out.push_back( (int) i );
    }

    if( out.empty() && aBoard.vias.size() > aExpectedExisting )
    {
        for( size_t i = aExpectedExisting; i < aBoard.vias.size(); ++i )
            out.push_back( (int) i );
    }

    return out;
}


/// Order candidate new track indices to match aSegments within aTol mm, appending any leftovers.
std::vector<std::string> matchNewTrackIds( const Board& aBoard, const std::vector<int>& aCandidates,
                                           const std::vector<std::pair<Pt, Pt>>& aSegments, double aTol )
{
    std::vector<bool>        used( aCandidates.size(), false );
    std::vector<std::string> ids;
    ids.reserve( aCandidates.size() );

    for( const auto& seg : aSegments )
    {
        for( size_t ci = 0; ci < aCandidates.size(); ++ci )
        {
            if( used[ci] )
                continue;

            const Track& tr = aBoard.tracks[(size_t) aCandidates[ci]];

            if( trackMatchesSeg( tr, seg.first, seg.second, aTol ) )
            {
                used[ci] = true;
                ids.push_back( itemId( aBoard, KP_ITEM_TRACK, aCandidates[ci] ) );
                break;
            }
        }
    }

    for( size_t ci = 0; ci < aCandidates.size(); ++ci )
    {
        if( !used[ci] )
            ids.push_back( itemId( aBoard, KP_ITEM_TRACK, aCandidates[ci] ) );
    }

    return ids;
}


/// Order candidate new via indices to match aPositions within aTol mm, appending any leftovers.
std::vector<std::string> matchNewViaIds( const Board& aBoard, const std::vector<int>& aCandidates,
                                         const std::vector<Pt>& aPositions, double aTol )
{
    std::vector<bool>        used( aCandidates.size(), false );
    std::vector<std::string> ids;
    ids.reserve( aCandidates.size() );

    for( const Pt& pos : aPositions )
    {
        for( size_t ci = 0; ci < aCandidates.size(); ++ci )
        {
            if( used[ci] )
                continue;

            const Via& v = aBoard.vias[(size_t) aCandidates[ci]];

            if( ptsClose( v.pos, pos, aTol ) )
            {
                used[ci] = true;
                ids.push_back( itemId( aBoard, KP_ITEM_VIA, aCandidates[ci] ) );
                break;
            }
        }
    }

    for( size_t ci = 0; ci < aCandidates.size(); ++ci )
    {
        if( !used[ci] )
            ids.push_back( itemId( aBoard, KP_ITEM_VIA, aCandidates[ci] ) );
    }

    return ids;
}


/// Resolve a delete_item identifier (UUID, fallback 'kind:N', or 'footprint:REF') to a kp_item.
bool findDeletableItem( const Board& aBoard, const std::string& aId, kp_item& aTarget, std::string& aError )
{
    aTarget = { KP_ITEM_NONE, -1, -1, 0, -1 };

    if( aId.compare( 0, 10, "footprint:" ) == 0 )
    {
        int fpIdx = -1;

        if( !findFootprint( aBoard, aId.substr( 10 ), fpIdx, aError ) )
            return false;

        aTarget.type = KP_ITEM_FOOTPRINT;
        aTarget.index = fpIdx;
        aTarget.footprint = fpIdx;
        return true;
    }

    for( size_t i = 0; i < aBoard.tracks.size() && aTarget.type == KP_ITEM_NONE; ++i )
    {
        if( !aBoard.tracks[i].uuid.empty() && aBoard.tracks[i].uuid == aId )
            aTarget = { KP_ITEM_TRACK, (int) i, -1, aBoard.tracks[i].net, -1 };
    }

    for( size_t i = 0; i < aBoard.arcs.size() && aTarget.type == KP_ITEM_NONE; ++i )
    {
        if( !aBoard.arcs[i].uuid.empty() && aBoard.arcs[i].uuid == aId )
            aTarget = { KP_ITEM_ARC, (int) i, -1, aBoard.arcs[i].net, -1 };
    }

    for( size_t i = 0; i < aBoard.vias.size() && aTarget.type == KP_ITEM_NONE; ++i )
    {
        if( !aBoard.vias[i].uuid.empty() && aBoard.vias[i].uuid == aId )
            aTarget = { KP_ITEM_VIA, (int) i, -1, aBoard.vias[i].net, -1 };
    }

    for( size_t i = 0; i < aBoard.zones.size() && aTarget.type == KP_ITEM_NONE; ++i )
    {
        if( !aBoard.zones[i].uuid.empty() && aBoard.zones[i].uuid == aId )
            aTarget = { KP_ITEM_ZONE, (int) i, -1, aBoard.zones[i].net, -1 };
    }

    if( aTarget.type == KP_ITEM_NONE )
    {
        int idx = -1;

        if( aId.compare( 0, 6, "track:" ) == 0 && parseNonNegInt( aId.substr( 6 ), idx )
            && idx < (int) aBoard.tracks.size() )
        {
            aTarget = { KP_ITEM_TRACK, idx, -1, aBoard.tracks[(size_t) idx].net, -1 };
        }
        else if( aId.compare( 0, 4, "arc:" ) == 0 && parseNonNegInt( aId.substr( 4 ), idx )
                 && idx < (int) aBoard.arcs.size() )
        {
            aTarget = { KP_ITEM_ARC, idx, -1, aBoard.arcs[(size_t) idx].net, -1 };
        }
        else if( aId.compare( 0, 4, "via:" ) == 0 && parseNonNegInt( aId.substr( 4 ), idx )
                 && idx < (int) aBoard.vias.size() )
        {
            aTarget = { KP_ITEM_VIA, idx, -1, aBoard.vias[(size_t) idx].net, -1 };
        }
        else if( aId.compare( 0, 5, "zone:" ) == 0 && parseNonNegInt( aId.substr( 5 ), idx )
                 && idx < (int) aBoard.zones.size() )
        {
            aTarget = { KP_ITEM_ZONE, idx, -1, aBoard.zones[(size_t) idx].net, -1 };
        }
    }

    if( aTarget.type == KP_ITEM_NONE )
    {
        aError = "Item not found: " + aId;
        return false;
    }

    return true;
}

} // anonymous namespace


/// Construct an MCP server bound to aHost.
McpServer::McpServer( McpHost& aHost ) :
        m_host( aHost )
{
}


/// Destroy the MCP server.
McpServer::~McpServer() = default;


/// Append a line to the bounded activity log.
void McpServer::log( const std::string& aLine )
{
    m_log.push_back( aLine );

    while( m_log.size() > MAX_LOG_LINES )
        m_log.pop_front();
}


/// End the active session and dismiss any pending user prompts.
void McpServer::Disconnect()
{
    for( const auto& [ticket, p] : m_pending )
        m_host.Dismiss( ticket );

    m_pending.clear();
    m_connected = false;
    m_clientName.clear();
    m_protocol.clear();
}


/// Parse and dispatch one JSON-RPC message; returns false while waiting on a user answer.
bool McpServer::Handle( const std::string& aMessage, std::string& aReply, int& aTicket )
{
    aReply.clear();
    aTicket = 0;

    JValue      msg;
    std::string err;

    if( !ParseJson( aMessage.data(), aMessage.size(), msg, err ) )
    {
        aReply = rpcError( "null", -32700, "Parse error" );
        return true;
    }

    if( !msg.IsObject() )
    {
        aReply = rpcError( "null", -32600, "Invalid Request" );
        return true;
    }

    const JValue* rpc = msg.Get( "jsonrpc" );

    if( !rpc || !rpc->IsString() || rpc->s != "2.0" )
    {
        aReply = rpcError( "null", -32600, "Invalid Request" );
        return true;
    }

    bool waiting = false;
    aReply = dispatch( msg, aTicket, waiting );
    return !waiting;
}


/// Complete a pending connect or save prompt with the user's answer.
std::string McpServer::Answer( int aTicket, bool aYes )
{
    auto it = m_pending.find( aTicket );

    if( it == m_pending.end() )
        return std::string();

    std::unique_ptr<Pending> p = std::move( it->second );
    m_pending.erase( it );

    if( p->kind == Pending::CONNECT )
    {
        if( aYes )
            return acceptConnect( p->idJson, p->protocol, p->clientName );

        return rpcError( p->idJson, -32000, "The user did not allow this connection." );
    }

    if( !aYes )
        return toolError( p->idJson, "The user did not allow saving." );

    return finishSave( p->idJson );
}


/// Cancel a waiting prompt, dismiss it on the host, and return a timeout error reply.
std::string McpServer::Cancel( int aTicket )
{
    auto it = m_pending.find( aTicket );

    if( it == m_pending.end() )
        return std::string();

    std::unique_ptr<Pending> p = std::move( it->second );
    m_pending.erase( it );
    m_host.Dismiss( aTicket );
    return rpcError( p->idJson, -32000, "No answer from the user in time." );
}


/// Serialize the tools/list result describing all board tools.
std::string McpServer::ToolsJson() const
{
    JWriter w;
    w.BeginObject().Key( "tools" ).BeginArray();
    writeReadToolSchemas( w );
    writeEditToolSchemas( w );
    w.EndArray().EndObject();
    return w.Text();
}


/// Activate an approved client session, replacing any previous client and dismissing its pending saves.
std::string McpServer::acceptConnect( const std::string& aIdJson, const std::string& aProtocol,
                                      const std::string& aClientName )
{
    if( m_connected )
    {
        for( auto it = m_pending.begin(); it != m_pending.end(); )
        {
            if( it->second->kind == Pending::SAVE )
            {
                m_host.Dismiss( it->first );
                it = m_pending.erase( it );
            }
            else
            {
                ++it;
            }
        }
    }

    m_connected = true;
    m_clientName = aClientName;
    m_protocol = aProtocol;
    log( "Connected: " + m_clientName );
    return initResult( aIdJson, aProtocol );
}


/// Route a validated JSON-RPC 2.0 request object to its method handler.
std::string McpServer::dispatch( const JValue& aMessage, int& aTicket, bool& aWaiting )
{
    const JValue* methodVal = aMessage.Get( "method" );

    if( !methodVal )
        return std::string(); // response from client: ignore

    if( !methodVal->IsString() )
        return rpcError( "null", -32600, "Invalid Request" );

    const JValue* idVal = aMessage.Get( "id" );

    if( !idVal )
        return std::string(); // notification: no reply

    std::string idJson;

    if( idVal->IsString() )
    {
        idJson = JsonQuote( idVal->s );
    }
    else if( idVal->type == JValue::NUM && std::isfinite( idVal->n ) )
    {
        JWriter iw;
        iw.Num( idVal->n );
        idJson = iw.Text();
    }
    else
    {
        return rpcError( "null", -32600, "Invalid Request" );
    }

    const std::string& method = methodVal->s;
    const JValue*      params = aMessage.Get( "params" );

    if( method == "ping" )
        return rpcResult( idJson, "{}" );

    if( method == "initialize" )
    {
        if( params && !params->IsObject() && params->type != JValue::NUL )
            return rpcError( idJson, -32602, "Invalid params" );

        std::string proto = pickProtocol( params );
        std::string client = pickClientName( params );
        int         ticket = m_nextTicket++;
        int         ans = m_host.Ask( ticket, McpAsk::CONNECT, client );

        if( ans == 1 )
            return acceptConnect( idJson, proto, client );

        if( ans == 0 )
            return rpcError( idJson, -32000, "The user did not allow this connection." );

        auto p = std::make_unique<Pending>();
        p->kind = Pending::CONNECT;
        p->idJson = idJson;
        p->protocol = proto;
        p->clientName = client;
        m_pending[ticket] = std::move( p );
        aTicket = ticket;
        aWaiting = true;
        return std::string();
    }

    if( !m_connected )
        return rpcError( idJson, -32000, "Call initialize first; the user must allow the connection in Netloom." );

    if( method == "tools/list" )
        return rpcResult( idJson, ToolsJson() );

    if( method == "tools/call" )
    {
        if( !params || !params->IsObject() )
            return rpcError( idJson, -32602, "Invalid params" );

        const JValue* nameVal = params->Get( "name" );

        if( !nameVal || !nameVal->IsString() )
            return rpcError( idJson, -32602, "Invalid params: missing tool name" );

        const JValue* argsVal = params->Get( "arguments" );
        JValue        emptyObj;
        emptyObj.type = JValue::OBJ;

        if( argsVal && argsVal->type != JValue::NUL && !argsVal->IsObject() )
            return rpcError( idJson, -32602, "Invalid params: arguments must be an object" );

        const JValue& args = ( argsVal && argsVal->IsObject() ) ? *argsVal : emptyObj;
        return callTool( nameVal->s, args, idJson, aTicket, aWaiting );
    }

    return rpcError( idJson, -32601, "Method not found" );
}


/// Return cached DRC counts for the document's current state, running DRC if stale.
McpServer::DrcCounts McpServer::ensureDrcBefore( kp_doc* aDoc, const kp_board* aBoard )
{
    Document* docCpp = DocumentOf( aDoc );
    uint64_t  state = docCpp ? docCpp->StateId() : 0;

    if( m_drcDoc == aDoc && m_drcState == state && m_drcErrors >= 0 && m_drcWarnings >= 0 )
    {
        kp_stats st {};
        kp_board_stats( aBoard, &st );
        return { m_drcErrors, m_drcWarnings, st.unconnected };
    }

    return updateDrcAfter( aDoc, aBoard );
}


/// Run DRC on aBoard, cache its counts for aDoc's current state, and return the counts.
McpServer::DrcCounts McpServer::updateDrcAfter( kp_doc* aDoc, const kp_board* aBoard )
{
    DrcCounts out;

    if( !aDoc || !aBoard )
        return out;

    std::string pro = m_host.ProjectJson();
    std::string dru = m_host.DesignRules();
    kp_drc*     drc = kp_board_drc_rules( aBoard, pro.empty() ? nullptr : pro.data(), pro.size(),
                                          dru.empty() ? nullptr : dru.data(), dru.size(), 0 );

    if( drc )
    {
        out.errors = kp_drc_error_count( drc );
        out.warnings = kp_drc_warning_count( drc );
        kp_drc_free( drc );
    }

    kp_stats st {};
    kp_board_stats( aBoard, &st );
    out.unconnected = st.unconnected;

    Document* docCpp = DocumentOf( aDoc );
    m_drcDoc = aDoc;
    m_drcState = docCpp ? docCpp->StateId() : 0;
    m_drcErrors = out.errors;
    m_drcWarnings = out.warnings;
    return out;
}


/// Record aDoc's new state id in the stack of consecutive AI edits for undo tracking.
void McpServer::recordAiState( kp_doc* aDoc, uint64_t aBeforeState )
{
    if( m_aiDoc != aDoc )
    {
        m_aiStates.clear();
        m_aiDoc = aDoc;
    }
    else if( !m_aiStates.empty() && m_aiStates.back() != aBeforeState )
    {
        m_aiStates.clear();
    }

    Document* docCpp = DocumentOf( aDoc );

    if( docCpp )
        m_aiStates.push_back( docCpp->StateId() );
}


/// Ask the host to write the open board to disk and build the save tool reply.
std::string McpServer::finishSave( const std::string& aId )
{
    std::string err;

    if( !m_host.Save( err ) )
        return toolError( aId, err.empty() ? "Failed to save the board." : err );

    std::string name = m_host.DocumentName();
    log( name.empty() ? "Saved board" : "Saved " + name );

    JWriter w;
    w.BeginObject().Key( "saved" ).Bool( true ).EndObject();
    return toolResult( aId, w.Text() );
}


/// Finalize a board edit: track AI undo state, notify the host, refresh DRC, log, and format reply.
template <typename Fn>
std::string McpServer::finishEdit( const ToolContext& aCtx, const std::string& aId, const DrcCounts& aBefore,
                                   uint64_t aBeforeState, Fn&& aBuildReply )
{
    recordAiState( aCtx.doc, aBeforeState );
    std::string label = kp_doc_undo_label( aCtx.doc );
    m_host.Changed( label );
    kp_board*    newKb = m_host.Board();
    const Board* newBoard = BoardOf( newKb );
    DrcCounts    after = updateDrcAfter( aCtx.doc, newKb );

    std::string logLine;
    JWriter     w;
    w.BeginObject();
    aBuildReply( newBoard, w, logLine );

    if( !logLine.empty() )
        log( logLine );

    writeDrcSummary( w, after.errors, after.warnings, after.unconnected, aBefore.errors, aBefore.warnings );
    w.EndObject();
    return toolResult( aId, w.Text() );
}


/// Validate tool name and open board, then dispatch to the corresponding tool handler.
std::string McpServer::callTool( const std::string& aName, const JValue& aArgs, const std::string& aId, int& aTicket,
                                 bool& aWaiting )
{
    // Verify the tool name first so unknown tools always return JSON-RPC -32602.
    static const char* knownTools[] = {
        "board_info",  "list_footprints", "get_footprint", "list_nets",        "list_tracks",
        "list_vias",   "add_track",       "route",         "add_via",          "move_footprint",
        "rotate_footprint", "delete_item", "run_drc",      "undo",             "save"
    };

    bool known = false;

    for( const char* k : knownTools )
    {
        if( aName == k )
        {
            known = true;
            break;
        }
    }

    if( !known )
        return rpcError( aId, -32602, "Unknown tool: " + aName );

    ToolContext ctx;
    ctx.doc = m_host.Document();
    ctx.kb = m_host.Board();
    ctx.board = BoardOf( ctx.kb );
    ctx.docCpp = DocumentOf( ctx.doc );

    if( !ctx.doc || !ctx.kb || !ctx.board || !ctx.docCpp || !kp_doc_board_current( ctx.doc, ctx.kb ) )
        return toolError( aId, "No board is open in Netloom." );

    if( aName == "board_info" )
        return toolBoardInfo( ctx, aId );

    if( aName == "list_footprints" )
        return toolListFootprints( ctx, aArgs, aId );

    if( aName == "get_footprint" )
        return toolGetFootprint( ctx, aArgs, aId );

    if( aName == "list_nets" )
        return toolListNets( ctx, aArgs, aId );

    if( aName == "list_tracks" )
        return toolListTracks( ctx, aArgs, aId );

    if( aName == "list_vias" )
        return toolListVias( ctx, aArgs, aId );

    if( aName == "add_track" )
        return toolAddTrack( ctx, aArgs, aId );

    if( aName == "route" )
        return toolRoute( ctx, aArgs, aId );

    if( aName == "add_via" )
        return toolAddVia( ctx, aArgs, aId );

    if( aName == "move_footprint" )
        return toolMoveFootprint( ctx, aArgs, aId );

    if( aName == "rotate_footprint" )
        return toolRotateFootprint( ctx, aArgs, aId );

    if( aName == "delete_item" )
        return toolDeleteItem( ctx, aArgs, aId );

    if( aName == "run_drc" )
        return toolRunDrc( ctx, aArgs, aId );

    if( aName == "undo" )
        return toolUndo( ctx, aId );

    if( aName == "save" )
        return toolSave( ctx, aId, aTicket, aWaiting );

    return rpcError( aId, -32602, "Unknown tool: " + aName );
}

/// Handle the board_info tool: summary metadata, dimensions, layers, and item counts.
std::string McpServer::toolBoardInfo( const ToolContext& aCtx, const std::string& aId )
{
    const Board& board = *aCtx.board;
    kp_stats     st {};
    kp_board_stats( aCtx.kb, &st );
    bool canUndo = kp_doc_can_undo( aCtx.doc ) != 0;

    BBox box = board.OutlineBBox();
    bool hasOutline = box.valid();

    if( !hasOutline )
        box = board.ContentBBox();

    JWriter w;
    w.BeginObject()
            .Key( "name" )
            .Str( m_host.DocumentName() )
            .Key( "modified" )
            .Bool( kp_doc_modified( aCtx.doc ) != 0 )
            .Key( "can_undo" )
            .Bool( canUndo )
            .Key( "undo_label" )
            .Str( canUndo ? kp_doc_undo_label( aCtx.doc ) : "" )
            .Key( "has_outline" )
            .Bool( hasOutline );

    if( box.valid() )
    {
        w.Key( "width" )
                .Num( box.maxX - box.minX )
                .Key( "height" )
                .Num( box.maxY - box.minY )
                .Key( "bounds" )
                .BeginObject()
                .Key( "min_x" )
                .Num( box.minX )
                .Key( "min_y" )
                .Num( box.minY )
                .Key( "max_x" )
                .Num( box.maxX )
                .Key( "max_y" )
                .Num( box.maxY )
                .EndObject();
    }
    else
    {
        w.Key( "width" ).Num( 0.0 ).Key( "height" ).Num( 0.0 ).Key( "bounds" ).Null();
    }

    w.Key( "copper_layers" ).BeginArray();

    for( int l : board.copperStack )
        w.Str( layerNameOf( board, l ) );

    w.EndArray().Key( "other_layers" ).BeginArray();

    for( const Layer& l : board.layers )
    {
        if( l.kind != LayerKind::COPPER )
            w.Str( l.canonical );
    }

    w.EndArray()
            .Key( "counts" )
            .BeginObject()
            .Key( "footprints" )
            .Int( st.footprints )
            .Key( "pads" )
            .Int( st.pads )
            .Key( "tracks" )
            .Int( st.tracks )
            .Key( "arcs" )
            .Int( st.arcs )
            .Key( "vias" )
            .Int( st.vias )
            .Key( "zones" )
            .Int( st.zones )
            .Key( "nets" )
            .Int( st.nets )
            .EndObject()
            .Key( "unconnected" )
            .Int( st.unconnected )
            .EndObject();
    return toolResult( aId, w.Text() );
}


/// Handle the list_footprints tool: filtered, paged list of board footprints.
std::string McpServer::toolListFootprints( const ToolContext& aCtx, const JValue& aArgs, const std::string& aId )
{
    const Board& board = *aCtx.board;
    std::string  err;
    std::string  match;
    bool         hasMatch = false;
    int          offset = 0;
    int          limit = 100;

    if( !optString( aArgs, "match", match, hasMatch, err )
        || !optInt( aArgs, "offset", offset, 0, std::numeric_limits<int>::max(), err )
        || !optInt( aArgs, "limit", limit, 0, 1000, err ) )
        return toolError( aId, err );

    std::vector<int> matched;

    for( size_t i = 0; i < board.footprints.size(); ++i )
    {
        const Footprint& fp = board.footprints[i];

        if( !hasMatch || match.empty() || containsCI( fp.reference, match ) || containsCI( fp.value, match ) )
            matched.push_back( (int) i );
    }

    JWriter w;
    w.BeginObject().Key( "total" ).Int( (long long) matched.size() ).Key( "items" ).BeginArray();

    size_t start = std::min( (size_t) offset, matched.size() );
    size_t end = std::min( start + (size_t) limit, matched.size() );

    for( size_t i = start; i < end; ++i )
    {
        const Footprint& fp = board.footprints[(size_t) matched[i]];
        w.BeginObject()
                .Key( "reference" )
                .Str( fp.reference )
                .Key( "value" )
                .Str( fp.value )
                .Key( "lib_id" )
                .Str( fp.libId )
                .Key( "x" )
                .Num( fp.pos.x )
                .Key( "y" )
                .Num( fp.pos.y )
                .Key( "angle" )
                .Num( fp.angle )
                .Key( "side" )
                .Str( fp.back ? "back" : "front" )
                .Key( "pads" )
                .Int( fp.padCount )
                .EndObject();
    }

    w.EndArray().EndObject();
    return toolResult( aId, w.Text() );
}


/// Handle the get_footprint tool: full details and pads of one footprint by reference.
std::string McpServer::toolGetFootprint( const ToolContext& aCtx, const JValue& aArgs, const std::string& aId )
{
    const Board& board = *aCtx.board;
    std::string  err;
    std::string  ref;
    int          fpIdx = -1;

    if( !reqString( aArgs, "reference", ref, err ) || !findFootprint( board, ref, fpIdx, err ) )
        return toolError( aId, err );

    const Footprint& fp = board.footprints[(size_t) fpIdx];

    JWriter w;
    w.BeginObject()
            .Key( "reference" )
            .Str( fp.reference )
            .Key( "value" )
            .Str( fp.value )
            .Key( "lib_id" )
            .Str( fp.libId )
            .Key( "x" )
            .Num( fp.pos.x )
            .Key( "y" )
            .Num( fp.pos.y )
            .Key( "angle" )
            .Num( fp.angle )
            .Key( "side" )
            .Str( fp.back ? "back" : "front" )
            .Key( "pads" )
            .BeginArray();

    for( const Pad& pad : board.pads )
    {
        if( pad.footprint != fpIdx )
            continue;

        w.BeginObject()
                .Key( "number" )
                .Str( pad.number )
                .Key( "x" )
                .Num( pad.pos.x )
                .Key( "y" )
                .Num( pad.pos.y )
                .Key( "net" )
                .Str( netNameOf( board, pad.net ) )
                .Key( "layers" )
                .BeginArray();

        for( int l : pad.layers )
        {
            std::string ln = layerNameOf( board, l );

            if( !ln.empty() )
                w.Str( ln );
        }

        w.EndArray()
                .Key( "shape" )
                .Str( padShapeName( pad.geom.shape ) )
                .Key( "size" )
                .BeginArray()
                .Num( pad.geom.size.x )
                .Num( pad.geom.size.y )
                .EndArray()
                .Key( "drill" )
                .Num( pad.drill.x > 0.0 ? pad.drill.x : 0.0 )
                .Key( "angle" )
                .Num( pad.angle )
                .EndObject();
    }

    w.EndArray().EndObject();
    return toolResult( aId, w.Text() );
}


/// Handle the list_nets tool: filtered, paged list of named nets with pad counts.
std::string McpServer::toolListNets( const ToolContext& aCtx, const JValue& aArgs, const std::string& aId )
{
    const Board& board = *aCtx.board;
    std::string  err;
    std::string  match;
    bool         hasMatch = false;
    int          offset = 0;
    int          limit = 100;

    if( !optString( aArgs, "match", match, hasMatch, err )
        || !optInt( aArgs, "offset", offset, 0, std::numeric_limits<int>::max(), err )
        || !optInt( aArgs, "limit", limit, 0, 1000, err ) )
        return toolError( aId, err );

    std::vector<int> padCounts( board.nets.size(), 0 );

    for( const Pad& pad : board.pads )
    {
        if( pad.net > 0 && pad.net < (int) padCounts.size() )
            padCounts[(size_t) pad.net]++;
    }

    std::vector<int> matched;

    for( size_t i = 1; i < board.nets.size(); ++i )
    {
        if( !hasMatch || match.empty() || containsCI( board.nets[i], match ) )
            matched.push_back( (int) i );
    }

    JWriter w;
    w.BeginObject().Key( "total" ).Int( (long long) matched.size() ).Key( "items" ).BeginArray();

    size_t start = std::min( (size_t) offset, matched.size() );
    size_t end = std::min( start + (size_t) limit, matched.size() );

    for( size_t i = start; i < end; ++i )
    {
        int n = matched[i];
        w.BeginObject()
                .Key( "name" )
                .Str( board.nets[(size_t) n] )
                .Key( "pads" )
                .Int( padCounts[(size_t) n] )
                .EndObject();
    }

    w.EndArray().EndObject();
    return toolResult( aId, w.Text() );
}


/// Handle the list_tracks tool: filtered, paged list of straight and arc copper tracks.
std::string McpServer::toolListTracks( const ToolContext& aCtx, const JValue& aArgs, const std::string& aId )
{
    const Board& board = *aCtx.board;
    std::string  err;
    std::string  netFilter;
    std::string  layerFilter;
    bool         hasNet = false;
    bool         hasLayer = false;
    int          offset = 0;
    int          limit = 100;

    if( !optString( aArgs, "net", netFilter, hasNet, err )
        || !optString( aArgs, "layer", layerFilter, hasLayer, err )
        || !optInt( aArgs, "offset", offset, 0, std::numeric_limits<int>::max(), err )
        || !optInt( aArgs, "limit", limit, 0, 1000, err ) )
        return toolError( aId, err );

    int filterNetIdx = -1;
    int filterLayerIdx = -1;

    if( hasNet && !findNet( board, netFilter, filterNetIdx, err ) )
        return toolError( aId, err );

    if( hasLayer && !findLayer( board, layerFilter, false, filterLayerIdx, err ) )
        return toolError( aId, err );

    struct Entry
    {
        bool isArc;
        int  index;
    };

    std::vector<Entry> matched;

    for( size_t i = 0; i < board.tracks.size(); ++i )
    {
        const Track& tr = board.tracks[i];

        if( ( !hasNet || tr.net == filterNetIdx ) && ( !hasLayer || tr.layer == filterLayerIdx ) )
            matched.push_back( { false, (int) i } );
    }

    for( size_t i = 0; i < board.arcs.size(); ++i )
    {
        const ArcTrack& arc = board.arcs[i];

        if( ( !hasNet || arc.net == filterNetIdx ) && ( !hasLayer || arc.layer == filterLayerIdx ) )
            matched.push_back( { true, (int) i } );
    }

    JWriter w;
    w.BeginObject().Key( "total" ).Int( (long long) matched.size() ).Key( "items" ).BeginArray();

    size_t start = std::min( (size_t) offset, matched.size() );
    size_t end = std::min( start + (size_t) limit, matched.size() );

    for( size_t i = start; i < end; ++i )
    {
        const Entry& e = matched[i];

        if( !e.isArc )
        {
            const Track& tr = board.tracks[(size_t) e.index];
            w.BeginObject()
                    .Key( "id" )
                    .Str( itemId( board, KP_ITEM_TRACK, e.index ) )
                    .Key( "kind" )
                    .Str( "track" )
                    .Key( "layer" )
                    .Str( layerNameOf( board, tr.layer ) )
                    .Key( "start" )
                    .BeginArray()
                    .Num( tr.start.x )
                    .Num( tr.start.y )
                    .EndArray()
                    .Key( "end" )
                    .BeginArray()
                    .Num( tr.end.x )
                    .Num( tr.end.y )
                    .EndArray()
                    .Key( "width" )
                    .Num( tr.width )
                    .Key( "net" )
                    .Str( netNameOf( board, tr.net ) )
                    .EndObject();
        }
        else
        {
            const ArcTrack& arc = board.arcs[(size_t) e.index];
            w.BeginObject()
                    .Key( "id" )
                    .Str( itemId( board, KP_ITEM_ARC, e.index ) )
                    .Key( "kind" )
                    .Str( "arc" )
                    .Key( "layer" )
                    .Str( layerNameOf( board, arc.layer ) )
                    .Key( "start" )
                    .BeginArray()
                    .Num( arc.start.x )
                    .Num( arc.start.y )
                    .EndArray()
                    .Key( "mid" )
                    .BeginArray()
                    .Num( arc.mid.x )
                    .Num( arc.mid.y )
                    .EndArray()
                    .Key( "end" )
                    .BeginArray()
                    .Num( arc.end.x )
                    .Num( arc.end.y )
                    .EndArray()
                    .Key( "width" )
                    .Num( arc.width )
                    .Key( "net" )
                    .Str( netNameOf( board, arc.net ) )
                    .EndObject();
        }
    }

    w.EndArray().EndObject();
    return toolResult( aId, w.Text() );
}


/// Handle the list_vias tool: filtered, paged list of board vias.
std::string McpServer::toolListVias( const ToolContext& aCtx, const JValue& aArgs, const std::string& aId )
{
    const Board& board = *aCtx.board;
    std::string  err;
    std::string  netFilter;
    bool         hasNet = false;
    int          offset = 0;
    int          limit = 100;

    if( !optString( aArgs, "net", netFilter, hasNet, err )
        || !optInt( aArgs, "offset", offset, 0, std::numeric_limits<int>::max(), err )
        || !optInt( aArgs, "limit", limit, 0, 1000, err ) )
        return toolError( aId, err );

    int filterNetIdx = -1;

    if( hasNet && !findNet( board, netFilter, filterNetIdx, err ) )
        return toolError( aId, err );

    std::vector<int> matched;

    for( size_t i = 0; i < board.vias.size(); ++i )
    {
        if( !hasNet || board.vias[i].net == filterNetIdx )
            matched.push_back( (int) i );
    }

    JWriter w;
    w.BeginObject().Key( "total" ).Int( (long long) matched.size() ).Key( "items" ).BeginArray();

    size_t start = std::min( (size_t) offset, matched.size() );
    size_t end = std::min( start + (size_t) limit, matched.size() );

    for( size_t i = start; i < end; ++i )
    {
        const Via& v = board.vias[(size_t) matched[i]];
        w.BeginObject()
                .Key( "id" )
                .Str( itemId( board, KP_ITEM_VIA, matched[i] ) )
                .Key( "x" )
                .Num( v.pos.x )
                .Key( "y" )
                .Num( v.pos.y )
                .Key( "size" )
                .Num( v.size )
                .Key( "drill" )
                .Num( v.drill )
                .Key( "net" )
                .Str( netNameOf( board, v.net ) )
                .Key( "layers" )
                .BeginArray()
                .Str( layerNameOf( board, v.layerA ) )
                .Str( layerNameOf( board, v.layerB ) )
                .EndArray()
                .EndObject();
    }

    w.EndArray().EndObject();
    return toolResult( aId, w.Text() );
}

/// Handle the add_track tool: append straight copper track segments in one undo step.
std::string McpServer::toolAddTrack( const ToolContext& aCtx, const JValue& aArgs, const std::string& aId )
{
    const Board& board = *aCtx.board;
    std::string  err;
    Path         pts;
    std::string  layerName;
    std::string  netName;
    bool         hasNet = false;
    double       width = 0.25;

    if( !parsePoints( aArgs, pts, err ) || !reqString( aArgs, "layer", layerName, err )
        || !optNumber( aArgs, "width", width, err ) || !optString( aArgs, "net", netName, hasNet, err ) )
        return toolError( aId, err );

    if( width <= 0.0 )
        return toolError( aId, "Track width must be greater than zero." );

    int layerIdx = -1;

    if( !findLayer( board, layerName, true, layerIdx, err ) )
        return toolError( aId, err );

    double totalLen = 0.0;

    for( size_t i = 0; i + 1 < pts.size(); ++i )
    {
        double segLen = std::hypot( pts[i + 1].x - pts[i].x, pts[i + 1].y - pts[i].y );

        if( segLen <= 1e-9 )
            return toolError( aId, "Track contains a zero-length segment." );

        totalLen += segLen;
    }

    int netIdx = 0;

    if( hasNet )
    {
        if( !findNet( board, netName, netIdx, err ) )
            return toolError( aId, err );
    }
    else
    {
        netIdx = copperNetAt( board, pts.front(), layerIdx );

        if( netIdx == 0 )
            netIdx = copperNetAt( board, pts.back(), layerIdx );
    }

    const std::vector<int>* docMap = DocMapOf( aCtx.kb );

    if( !docMap )
        return toolError( aId, "No board is open in Netloom." );

    std::vector<NewTrack>          tracks;
    std::vector<std::pair<Pt, Pt>> segments;
    tracks.reserve( pts.size() - 1 );
    segments.reserve( pts.size() - 1 );

    for( size_t i = 0; i + 1 < pts.size(); ++i )
    {
        NewTrack tr;
        tr.start = pts[i];
        tr.end = pts[i + 1];
        tr.width = width;
        tr.layer = layerIdx;
        tr.net = netIdx;
        tracks.push_back( tr );
        segments.emplace_back( pts[i], pts[i + 1] );
    }

    DrcCounts                       before = ensureDrcBefore( aCtx.doc, aCtx.kb );
    uint64_t                        beforeState = aCtx.docCpp->StateId();
    std::unordered_set<std::string> oldUuids = collectTrackUuids( board );
    size_t                          prevTracks = board.tracks.size();

    bool ok = false;

    try
    {
        EditTarget t { *aCtx.docCpp, board, *docMap };
        ok = AddItems( t, tracks, {}, Tr( "Add track" ), err );
    }
    catch( const std::exception& e )
    {
        aCtx.docCpp->Cancel();
        err = e.what();
        ok = false;
    }

    if( !ok )
        return toolError( aId, err.empty() ? "Failed to add track." : err );

    return finishEdit( aCtx, aId, before, beforeState,
                       [&]( const Board* aNewBoard, JWriter& aW, std::string& aLog )
                       {
                           std::string resNet = netNameOf( aNewBoard ? *aNewBoard : board, netIdx );
                           aLog = "Added track (" + std::to_string( tracks.size() ) + " seg on " + layerName + ")";

                           aW.Key( "tracks" )
                                   .Int( (long long) tracks.size() )
                                   .Key( "ids" )
                                   .BeginArray();

                           if( aNewBoard )
                           {
                               std::vector<int>         cand = findNewTrackIndices( *aNewBoard, oldUuids, prevTracks );
                               std::vector<std::string> ids = matchNewTrackIds( *aNewBoard, cand, segments, 1e-6 );

                               for( const std::string& id : ids )
                                   aW.Str( id );
                           }

                           aW.EndArray()
                                   .Key( "layer" )
                                   .Str( layerName )
                                   .Key( "width" )
                                   .Num( width )
                                   .Key( "net" )
                                   .Str( resNet )
                                   .Key( "length" )
                                   .Num( totalLen );
                       } );
}


/// Handle the route tool: build and commit a 45-degree pencil route with optional shove.
std::string McpServer::toolRoute( const ToolContext& aCtx, const JValue& aArgs, const std::string& aId )
{
    const Board& board = *aCtx.board;
    std::string  err;
    Path         pts;
    std::string  layerName;
    double       width = 0.25;
    double       clearance = 0.2;
    bool         shove = true;

    if( !parsePoints( aArgs, pts, err ) || !reqString( aArgs, "layer", layerName, err )
        || !optNumber( aArgs, "width", width, err ) || !optNumber( aArgs, "clearance", clearance, err )
        || !optBool( aArgs, "shove", shove, err ) )
        return toolError( aId, err );

    if( width <= 0.0 )
        return toolError( aId, "Track width must be greater than zero." );

    if( clearance < 0.0 )
        return toolError( aId, "Clearance must be non-negative." );

    int layerIdx = -1;

    if( !findLayer( board, layerName, true, layerIdx, err ) )
        return toolError( aId, err );

    int slot = kp_board_layer_slot( aCtx.kb, layerIdx );

    if( slot < 0 )
        return toolError( aId, "Layer is not available for routing: " + layerName );

    std::vector<float> xy;
    xy.reserve( pts.size() * 2 );

    for( const Pt& p : pts )
    {
        xy.push_back( (float) p.x );
        xy.push_back( (float) p.y );
    }

    kp_route* r = kp_route_build( aCtx.kb, xy.data(), (int32_t) pts.size(), slot, width, 0.3, 0.5, 0.6, 0.3, clearance,
                                  shove ? 1 : 0 );

    if( !r )
        return toolError( aId, "Failed to build route." );

    kp_route_info info {};
    kp_route_get_info( r, &info );

    if( !info.ok || info.blocked )
    {
        std::string msg = kp_route_message( r );
        kp_route_free( r );

        if( msg.empty() )
            msg = info.blocked ? "Route is blocked." : "Could not build route.";

        return toolError( aId, msg );
    }

    std::vector<std::pair<Pt, Pt>> routeSegs;
    size_t                         trackFloats = 0;
    const float*                   tData = kp_route_tracks( r, &trackFloats );

    for( size_t i = 0; i + 3 < trackFloats; i += 4 )
        routeSegs.emplace_back( Pt( tData[i], tData[i + 1] ), Pt( tData[i + 2], tData[i + 3] ) );

    std::vector<Pt> routeVias;
    size_t          viaFloats = 0;
    const float*    vData = kp_route_vias( r, &viaFloats );

    for( size_t i = 0; i + 2 < viaFloats; i += 3 )
        routeVias.emplace_back( vData[i], vData[i + 1] );

    size_t shovedOldCount = 0;
    (void) kp_route_shoved_old( r, &shovedOldCount );

    DrcCounts                       before = ensureDrcBefore( aCtx.doc, aCtx.kb );
    uint64_t                        beforeState = aCtx.docCpp->StateId();
    std::unordered_set<std::string> oldTrackUuids = collectTrackUuids( board );
    std::unordered_set<std::string> oldViaUuids = collectViaUuids( board );
    size_t                          prevTracks = board.tracks.size();
    size_t                          prevVias = board.vias.size();

    char    ce[512] = { 0 };
    int32_t ok = kp_edit_add_route( aCtx.doc, aCtx.kb, r, ce, sizeof( ce ) );
    kp_route_free( r );

    if( !ok )
        return toolError( aId, ce[0] ? std::string( ce ) : "Failed to commit route." );

    return finishEdit( aCtx, aId, before, beforeState,
                       [&]( const Board* aNewBoard, JWriter& aW, std::string& aLog )
                       {
                           std::string resNet = netNameOf( aNewBoard ? *aNewBoard : board, info.net );
                           aLog = "Routed " + std::to_string( info.track_count ) + " track(s) on " + layerName;

                           aW.Key( "net" )
                                   .Str( resNet )
                                   .Key( "tracks" )
                                   .Int( info.track_count )
                                   .Key( "vias" )
                                   .Int( info.via_count )
                                   .Key( "ids" )
                                   .BeginArray();

                           if( aNewBoard )
                           {
                               size_t expectedOld = prevTracks >= shovedOldCount ? prevTracks - shovedOldCount : 0;
                               std::vector<int> trackCand = findNewTrackIndices( *aNewBoard, oldTrackUuids, expectedOld );
                               std::vector<std::string> trackIds = matchNewTrackIds( *aNewBoard, trackCand, routeSegs, 1e-4 );
                               std::vector<int> viaCand = findNewViaIndices( *aNewBoard, oldViaUuids, prevVias );
                               std::vector<std::string> viaIds = matchNewViaIds( *aNewBoard, viaCand, routeVias, 1e-4 );

                               for( const std::string& id : trackIds )
                                   aW.Str( id );

                               for( const std::string& id : viaIds )
                                   aW.Str( id );
                           }

                           aW.EndArray()
                                   .Key( "length" )
                                   .Num( info.length )
                                   .Key( "pushed" )
                                   .Int( info.shoved_tracks );
                       } );
}


/// Handle the add_via tool: add a through via at (x, y) with optional net inference.
std::string McpServer::toolAddVia( const ToolContext& aCtx, const JValue& aArgs, const std::string& aId )
{
    const Board& board = *aCtx.board;
    std::string  err;
    double       x = 0.0;
    double       y = 0.0;
    double       size = 0.6;
    double       drill = 0.3;
    std::string  netName;
    bool         hasNet = false;

    if( !reqNumber( aArgs, "x", x, err ) || !reqNumber( aArgs, "y", y, err )
        || !optNumber( aArgs, "size", size, err ) || !optNumber( aArgs, "drill", drill, err )
        || !optString( aArgs, "net", netName, hasNet, err ) )
        return toolError( aId, err );

    if( size <= 0.0 || drill <= 0.0 || drill >= size )
        return toolError( aId, "Via requires 0 < drill < size." );

    int netIdx = 0;

    if( hasNet )
    {
        if( !findNet( board, netName, netIdx, err ) )
            return toolError( aId, err );
    }
    else
    {
        netIdx = copperNetAt( board, Pt( x, y ), -1 );
    }

    DrcCounts                       before = ensureDrcBefore( aCtx.doc, aCtx.kb );
    uint64_t                        beforeState = aCtx.docCpp->StateId();
    std::unordered_set<std::string> oldViaUuids = collectViaUuids( board );
    size_t                          prevVias = board.vias.size();
    char                            ce[512] = { 0 };

    if( !kp_edit_add_via( aCtx.doc, aCtx.kb, x, y, size, drill, netIdx, ce, sizeof( ce ) ) )
        return toolError( aId, ce[0] ? std::string( ce ) : "Failed to add via." );

    return finishEdit( aCtx, aId, before, beforeState,
                       [&]( const Board* aNewBoard, JWriter& aW, std::string& aLog )
                       {
                           std::string viaId;

                           if( aNewBoard )
                           {
                               std::vector<int>         cand = findNewViaIndices( *aNewBoard, oldViaUuids, prevVias );
                               std::vector<std::string> ids = matchNewViaIds( *aNewBoard, cand, { Pt( x, y ) }, 1e-6 );

                               if( !ids.empty() )
                                   viaId = ids.front();
                           }

                           std::string resNet = netNameOf( aNewBoard ? *aNewBoard : board, netIdx );
                           aLog = "Added via at (" + FormatNumber( x ) + ", " + FormatNumber( y ) + ")";

                           aW.Key( "id" )
                                   .Str( viaId )
                                   .Key( "x" )
                                   .Num( x )
                                   .Key( "y" )
                                   .Num( y )
                                   .Key( "size" )
                                   .Num( size )
                                   .Key( "drill" )
                                   .Num( drill )
                                   .Key( "net" )
                                   .Str( resNet );
                       } );
}


/// Handle the move_footprint tool: move a footprint to an absolute (x, y) position.
std::string McpServer::toolMoveFootprint( const ToolContext& aCtx, const JValue& aArgs, const std::string& aId )
{
    const Board& board = *aCtx.board;
    std::string  err;
    std::string  ref;
    double       x = 0.0;
    double       y = 0.0;
    int          fpIdx = -1;

    if( !reqString( aArgs, "reference", ref, err ) || !reqNumber( aArgs, "x", x, err )
        || !reqNumber( aArgs, "y", y, err ) || !findFootprint( board, ref, fpIdx, err ) )
        return toolError( aId, err );

    const Footprint& fp = board.footprints[(size_t) fpIdx];
    double           dx = x - fp.pos.x;
    double           dy = y - fp.pos.y;

    DrcCounts before = ensureDrcBefore( aCtx.doc, aCtx.kb );
    uint64_t  beforeState = aCtx.docCpp->StateId();
    char      ce[512] = { 0 };

    if( !kp_edit_move_footprint( aCtx.doc, aCtx.kb, fpIdx, dx, dy, ce, sizeof( ce ) ) )
        return toolError( aId, ce[0] ? std::string( ce ) : "Failed to move footprint." );

    return finishEdit( aCtx, aId, before, beforeState,
                       [&]( const Board* aNewBoard, JWriter& aW, std::string& aLog )
                       {
                           double newX = x;
                           double newY = y;

                           if( aNewBoard && fpIdx < (int) aNewBoard->footprints.size() )
                           {
                               newX = aNewBoard->footprints[(size_t) fpIdx].pos.x;
                               newY = aNewBoard->footprints[(size_t) fpIdx].pos.y;
                           }

                           aLog = "Moved " + ref + " to (" + FormatNumber( newX ) + ", " + FormatNumber( newY ) + ")";

                           aW.Key( "reference" )
                                   .Str( ref )
                                   .Key( "x" )
                                   .Num( newX )
                                   .Key( "y" )
                                   .Num( newY );
                       } );
}


/// Handle the rotate_footprint tool: rotate a footprint to an absolute angle in degrees.
std::string McpServer::toolRotateFootprint( const ToolContext& aCtx, const JValue& aArgs, const std::string& aId )
{
    const Board& board = *aCtx.board;
    std::string  err;
    std::string  ref;
    double       angle = 0.0;
    int          fpIdx = -1;

    if( !reqString( aArgs, "reference", ref, err ) || !reqNumber( aArgs, "angle", angle, err )
        || !findFootprint( board, ref, fpIdx, err ) )
        return toolError( aId, err );

    const Footprint& fp = board.footprints[(size_t) fpIdx];
    double           delta = normalizeDelta( angle - fp.angle );

    DrcCounts before = ensureDrcBefore( aCtx.doc, aCtx.kb );
    uint64_t  beforeState = aCtx.docCpp->StateId();
    char      ce[512] = { 0 };

    if( !kp_edit_rotate_footprint( aCtx.doc, aCtx.kb, fpIdx, delta, ce, sizeof( ce ) ) )
        return toolError( aId, ce[0] ? std::string( ce ) : "Failed to rotate footprint." );

    return finishEdit( aCtx, aId, before, beforeState,
                       [&]( const Board* aNewBoard, JWriter& aW, std::string& aLog )
                       {
                           double newAngle = angle;

                           if( aNewBoard && fpIdx < (int) aNewBoard->footprints.size() )
                               newAngle = aNewBoard->footprints[(size_t) fpIdx].angle;

                           aLog = "Rotated " + ref + " to " + FormatNumber( newAngle ) + " deg";

                           aW.Key( "reference" )
                                   .Str( ref )
                                   .Key( "angle" )
                                   .Num( newAngle );
                       } );
}


/// Handle the delete_item tool: delete a track, arc, via, zone, or footprint by id.
std::string McpServer::toolDeleteItem( const ToolContext& aCtx, const JValue& aArgs, const std::string& aId )
{
    std::string err;
    std::string id;

    if( !reqString( aArgs, "id", id, err ) )
        return toolError( aId, err );

    kp_item target {};

    if( !findDeletableItem( *aCtx.board, id, target, err ) )
        return toolError( aId, err );

    DrcCounts before = ensureDrcBefore( aCtx.doc, aCtx.kb );
    uint64_t  beforeState = aCtx.docCpp->StateId();
    char      ce[512] = { 0 };

    if( !kp_edit_delete( aCtx.doc, aCtx.kb, &target, ce, sizeof( ce ) ) )
        return toolError( aId, ce[0] ? std::string( ce ) : "Failed to delete item." );

    return finishEdit( aCtx, aId, before, beforeState,
                       [&]( const Board* /*aNewBoard*/, JWriter& aW, std::string& aLog )
                       {
                           aLog = "Deleted " + id;
                           aW.Key( "deleted" ).Str( id );
                       } );
}


/// Handle the run_drc tool: run DRC with project/custom rules and return violations.
std::string McpServer::toolRunDrc( const ToolContext& aCtx, const JValue& aArgs, const std::string& aId )
{
    const Board& board = *aCtx.board;
    std::string  err;
    int          limit = 50;

    if( !optInt( aArgs, "limit", limit, 0, 500, err ) )
        return toolError( aId, err );

    std::string pro = m_host.ProjectJson();
    std::string dru = m_host.DesignRules();
    kp_drc*     drc = kp_board_drc_rules( aCtx.kb, pro.empty() ? nullptr : pro.data(), pro.size(),
                                          dru.empty() ? nullptr : dru.data(), dru.size(), 0 );

    if( !drc )
        return toolError( aId, "Failed to run DRC." );

    int         errors = kp_drc_error_count( drc );
    int         warnings = kp_drc_warning_count( drc );
    int         total = kp_drc_count( drc );
    int         shown = std::min( total, limit );
    int         srcCode = kp_drc_rules_source( drc );
    const char* rulesName = srcCode == KP_RULES_PROJECT ? "project"
                                                        : ( srcCode == KP_RULES_BOARD ? "board" : "defaults" );

    kp_stats st {};
    kp_board_stats( aCtx.kb, &st );

    m_drcDoc = aCtx.doc;
    m_drcState = aCtx.docCpp->StateId();
    m_drcErrors = errors;
    m_drcWarnings = warnings;

    log( "DRC: " + std::to_string( errors ) + " error(s), " + std::to_string( warnings ) + " warning(s)" );

    JWriter w;
    w.BeginObject()
            .Key( "errors" )
            .Int( errors )
            .Key( "warnings" )
            .Int( warnings )
            .Key( "unconnected" )
            .Int( st.unconnected )
            .Key( "rules" )
            .Str( rulesName )
            .Key( "note" )
            .Str( kp_drc_note( drc ) )
            .Key( "shown" )
            .Int( shown )
            .Key( "items" )
            .BeginArray();

    for( int i = 0; i < shown; ++i )
    {
        kp_drc_item it {};
        kp_drc_get( drc, i, &it );

        w.BeginObject()
                .Key( "type" )
                .Str( kp_drc_key( it.code ) )
                .Key( "severity" )
                .Str( it.severity == KP_SEVERITY_ERROR ? "error" : "warning" )
                .Key( "x" )
                .Num( it.x )
                .Key( "y" )
                .Num( it.y )
                .Key( "layer" );

        if( it.layer_slot >= 0 )
            w.Str( kp_board_slot_name( aCtx.kb, it.layer_slot ) );
        else
            w.Null();

        w.Key( "message" ).Str( kp_drc_message( drc, i ) ).Key( "items" ).BeginArray();

        if( it.a.type != KP_ITEM_NONE )
        {
            std::string aid = itemId( board, it.a.type, it.a.index );

            if( !aid.empty() )
                w.Str( aid );
        }

        if( it.b.type != KP_ITEM_NONE )
        {
            std::string bid = itemId( board, it.b.type, it.b.index );

            if( !bid.empty() )
                w.Str( bid );
        }

        w.EndArray().EndObject();
    }

    w.EndArray().EndObject();
    kp_drc_free( drc );
    return toolResult( aId, w.Text() );
}


/// Handle the undo tool: undo the AI's last board edit if no other edits occurred since.
std::string McpServer::toolUndo( const ToolContext& aCtx, const std::string& aId )
{
    if( m_aiDoc != aCtx.doc || m_aiStates.empty() || aCtx.docCpp->StateId() != m_aiStates.back()
        || !kp_doc_can_undo( aCtx.doc ) )
    {
        return toolError( aId,
                          "Cannot undo: the board changed since the AI's last edit (or there is no AI edit to "
                          "undo). The user can undo changes in Netloom." );
    }

    DrcCounts   before = ensureDrcBefore( aCtx.doc, aCtx.kb );
    std::string undone = kp_doc_undo_label( aCtx.doc );

    if( !kp_doc_undo( aCtx.doc ) )
        return toolError( aId, "Nothing to undo." );

    m_aiStates.pop_back();
    m_host.Changed( undone );
    kp_board* newKb = m_host.Board();
    DrcCounts after = updateDrcAfter( aCtx.doc, newKb );

    log( "Undo: " + undone );

    JWriter w;
    w.BeginObject().Key( "undone" ).Str( undone );
    writeDrcSummary( w, after.errors, after.warnings, after.unconnected, before.errors, before.warnings );
    w.EndObject();
    return toolResult( aId, w.Text() );
}


/// Handle the save tool: ask the user for permission and save when the document is modified.
std::string McpServer::toolSave( const ToolContext& aCtx, const std::string& aId, int& aTicket, bool& aWaiting )
{
    if( !kp_doc_modified( aCtx.doc ) )
    {
        JWriter w;
        w.BeginObject()
                .Key( "saved" )
                .Bool( false )
                .Key( "reason" )
                .Str( "No changes since the last save." )
                .EndObject();
        return toolResult( aId, w.Text() );
    }

    std::string name = m_host.DocumentName();
    int         ticket = m_nextTicket++;
    int         ans = m_host.Ask( ticket, McpAsk::SAVE, name );

    if( ans == 1 )
        return finishSave( aId );

    if( ans == 0 )
        return toolError( aId, "The user did not allow saving." );

    auto p = std::make_unique<Pending>();
    p->kind = Pending::SAVE;
    p->idJson = aId;
    m_pending[ticket] = std::move( p );
    aTicket = ticket;
    aWaiting = true;
    return std::string();
}

} // namespace kp
