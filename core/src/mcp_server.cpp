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

} // anonymous namespace


McpServer::McpServer( McpHost& aHost ) :
        m_host( aHost )
{
}


McpServer::~McpServer() = default;


void McpServer::log( const std::string& aLine )
{
    m_log.push_back( aLine );

    while( m_log.size() > MAX_LOG_LINES )
        m_log.pop_front();
}


void McpServer::Disconnect()
{
    for( const auto& [ticket, p] : m_pending )
        m_host.Dismiss( ticket );

    m_pending.clear();
    m_connected = false;
    m_clientName.clear();
    m_protocol.clear();
}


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
        {
            m_connected = true;
            m_clientName = p->clientName;
            m_protocol = p->protocol;
            log( "Connected: " + m_clientName );
            return initResult( p->idJson, p->protocol );
        }

        return rpcError( p->idJson, -32000, "The user did not allow this connection." );
    }

    if( !aYes )
        return toolError( p->idJson, "The user did not allow saving." );

    return finishSave( p->idJson );
}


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


std::string McpServer::ToolsJson() const
{
    JWriter w;
    w.BeginObject().Key( "tools" ).BeginArray();

    beginToolSchema( w, "board_info",
                     "Return general information about the open board: name, modified and undo state, "
                     "dimensions and bounds in mm, layer names, item counts, and unconnected airwires." );
    endToolSchema( w, {} );

    beginToolSchema( w, "list_footprints",
                     "List footprints on the board with reference, value, library id, position, angle, "
                     "side, and pad count. Supports case-insensitive substring filtering and paging." );
    schemaProp( w, "match", "string", "Optional case-insensitive substring to match against reference or value." );
    schemaProp( w, "offset", "integer", "First item index to return (default 0)." );
    schemaProp( w, "limit", "integer", "Maximum number of items to return (default 100, max 1000)." );
    endToolSchema( w, {} );

    beginToolSchema( w, "get_footprint",
                     "Return detailed information for one footprint by exact reference, including all "
                     "pads with board-frame positions, nets, layers, shapes, sizes, drills, and angles." );
    schemaProp( w, "reference", "string", "Exact footprint reference designator (for example 'R1')." );
    endToolSchema( w, { "reference" } );

    beginToolSchema( w, "list_nets",
                     "List named electrical nets on the board with pad counts (excluding the empty net). "
                     "Supports case-insensitive substring filtering and paging." );
    schemaProp( w, "match", "string", "Optional case-insensitive substring to match against net names." );
    schemaProp( w, "offset", "integer", "First item index to return (default 0)." );
    schemaProp( w, "limit", "integer", "Maximum number of items to return (default 100, max 1000)." );
    endToolSchema( w, {} );

    beginToolSchema( w, "list_tracks",
                     "List copper tracks and arc tracks with ids, layers, endpoints, widths, and nets. "
                     "Can filter by exact net name and/or canonical layer name." );
    schemaProp( w, "net", "string", "Optional exact net name to filter by." );
    schemaProp( w, "layer", "string", "Optional canonical layer name (for example 'F.Cu')." );
    schemaProp( w, "offset", "integer", "First item index to return (default 0)." );
    schemaProp( w, "limit", "integer", "Maximum number of items to return (default 100, max 1000)." );
    endToolSchema( w, {} );

    beginToolSchema( w, "list_vias",
                     "List vias on the board with ids, positions, sizes, drills, nets, and span layers. "
                     "Can filter by exact net name." );
    schemaProp( w, "net", "string", "Optional exact net name to filter by." );
    schemaProp( w, "offset", "integer", "First item index to return (default 0)." );
    schemaProp( w, "limit", "integer", "Maximum number of items to return (default 100, max 1000)." );
    endToolSchema( w, {} );

    beginToolSchema( w, "add_track",
                     "Add an exact polyline of straight copper track segments on one copper layer in a "
                     "single undo step. If net is omitted, the net is inferred from copper at the first "
                     "or last point." );
    schemaPointsProp( w, "Ordered polyline vertices [[x, y], ...] in mm (2 to 500 points)." );
    schemaProp( w, "layer", "string", "Canonical copper layer name (for example 'F.Cu' or 'B.Cu')." );
    schemaProp( w, "width", "number", "Track width in mm (default 0.25)." );
    schemaProp( w, "net", "string", "Optional exact net name (omit to infer from copper at the ends)." );
    endToolSchema( w, { "points", "layer" } );

    beginToolSchema( w, "route",
                     "Route a 45-degree track from a stroke of waypoints on a copper layer, automatically "
                     "snapping to pads/vias/tracks, adding vias for layer changes, pushing other nets "
                     "aside when shove is enabled, and refusing shorts." );
    schemaPointsProp( w, "Ordered stroke waypoints [[x, y], ...] in mm (2 to 500 points)." );
    schemaProp( w, "layer", "string", "Canonical copper layer name (for example 'F.Cu')." );
    schemaProp( w, "width", "number", "Track width in mm (default 0.25)." );
    schemaProp( w, "clearance", "number", "Clearance to other nets in mm (default 0.2)." );
    schemaProp( w, "shove", "boolean", "Push other nets' tracks aside when in the way (default true)." );
    endToolSchema( w, { "points", "layer" } );

    beginToolSchema( w, "add_via",
                     "Add a through via at (x, y) in mm. If net is omitted, the net is inferred from "
                     "copper at that point on any copper layer." );
    schemaProp( w, "x", "number", "X coordinate in mm." );
    schemaProp( w, "y", "number", "Y coordinate in mm." );
    schemaProp( w, "size", "number", "Via outer diameter in mm (default 0.6)." );
    schemaProp( w, "drill", "number", "Via drill diameter in mm (default 0.3)." );
    schemaProp( w, "net", "string", "Optional exact net name (omit to infer from copper at the point)." );
    endToolSchema( w, { "x", "y" } );

    beginToolSchema( w, "move_footprint",
                     "Move a footprint to an absolute (x, y) board position in mm in one undo step." );
    schemaProp( w, "reference", "string", "Exact footprint reference designator." );
    schemaProp( w, "x", "number", "Target absolute X coordinate in mm." );
    schemaProp( w, "y", "number", "Target absolute Y coordinate in mm." );
    endToolSchema( w, { "reference", "x", "y" } );

    beginToolSchema( w, "rotate_footprint",
                     "Rotate a footprint to an absolute angle in degrees (counter-clockwise in KiCad's "
                     "board frame) in one undo step." );
    schemaProp( w, "reference", "string", "Exact footprint reference designator." );
    schemaProp( w, "angle", "number", "Target absolute angle in degrees." );
    endToolSchema( w, { "reference", "angle" } );

    beginToolSchema( w, "delete_item",
                     "Delete a track, arc, via, zone (by UUID or fallback id like 'track:0'), or a "
                     "footprint (using 'footprint:REF') in one undo step." );
    schemaProp( w, "id", "string", "Item identifier (UUID, 'track:N', 'arc:N', 'via:N', 'zone:N', or 'footprint:REF')." );
    endToolSchema( w, { "id" } );

    beginToolSchema( w, "run_drc",
                     "Run the Design Rule Check on the open board using project and custom rules when "
                     "available, returning error/warning counts, unconnected airwires, and violation details." );
    schemaProp( w, "limit", "integer", "Maximum number of violations to return (default 50, max 500)." );
    endToolSchema( w, {} );

    beginToolSchema( w, "undo",
                     "Undo the AI's own last board change, provided no other edits happened since. "
                     "Consecutive AI edits can be undone one by one." );
    endToolSchema( w, {} );

    beginToolSchema( w, "save",
                     "Ask the user for permission and save the open board to disk if it has unsaved changes." );
    endToolSchema( w, {} );

    w.EndArray().EndObject();
    return w.Text();
}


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
        {
            m_connected = true;
            m_clientName = client;
            m_protocol = proto;
            log( "Connected: " + m_clientName );
            return initResult( idJson, proto );
        }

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

    kp_doc*         doc = m_host.Document();
    kp_board*       kb = m_host.Board();
    const Board*    board = BoardOf( kb );
    Document*       docCpp = DocumentOf( doc );

    if( !doc || !kb || !board || !docCpp || !kp_doc_board_current( doc, kb ) )
        return toolError( aId, "No board is open in Netloom." );

    std::string err;

    // ---- board_info
    if( aName == "board_info" )
    {
        kp_stats st {};
        kp_board_stats( kb, &st );
        bool canUndo = kp_doc_can_undo( doc ) != 0;

        BBox box = board->OutlineBBox();
        bool hasOutline = box.valid();

        if( !hasOutline )
            box = board->ContentBBox();

        JWriter w;
        w.BeginObject()
                .Key( "name" )
                .Str( m_host.DocumentName() )
                .Key( "modified" )
                .Bool( kp_doc_modified( doc ) != 0 )
                .Key( "can_undo" )
                .Bool( canUndo )
                .Key( "undo_label" )
                .Str( canUndo ? kp_doc_undo_label( doc ) : "" )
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

        for( int l : board->copperStack )
            w.Str( layerNameOf( *board, l ) );

        w.EndArray().Key( "other_layers" ).BeginArray();

        for( const Layer& l : board->layers )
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

    // ---- list_footprints
    if( aName == "list_footprints" )
    {
        std::string match;
        bool        hasMatch = false;
        int         offset = 0;
        int         limit = 100;

        if( !optString( aArgs, "match", match, hasMatch, err )
            || !optInt( aArgs, "offset", offset, 0, std::numeric_limits<int>::max(), err )
            || !optInt( aArgs, "limit", limit, 0, 1000, err ) )
            return toolError( aId, err );

        std::vector<int> matched;

        for( size_t i = 0; i < board->footprints.size(); ++i )
        {
            const Footprint& fp = board->footprints[i];

            if( !hasMatch || match.empty() || containsCI( fp.reference, match ) || containsCI( fp.value, match ) )
                matched.push_back( (int) i );
        }

        JWriter w;
        w.BeginObject().Key( "total" ).Int( (long long) matched.size() ).Key( "items" ).BeginArray();

        size_t start = std::min( (size_t) offset, matched.size() );
        size_t end = std::min( start + (size_t) limit, matched.size() );

        for( size_t i = start; i < end; ++i )
        {
            const Footprint& fp = board->footprints[(size_t) matched[i]];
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

    // ---- get_footprint
    if( aName == "get_footprint" )
    {
        std::string ref;
        int         fpIdx = -1;

        if( !reqString( aArgs, "reference", ref, err ) || !findFootprint( *board, ref, fpIdx, err ) )
            return toolError( aId, err );

        const Footprint& fp = board->footprints[(size_t) fpIdx];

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

        for( const Pad& pad : board->pads )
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
                    .Str( netNameOf( *board, pad.net ) )
                    .Key( "layers" )
                    .BeginArray();

            for( int l : pad.layers )
            {
                std::string ln = layerNameOf( *board, l );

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

    // ---- list_nets
    if( aName == "list_nets" )
    {
        std::string match;
        bool        hasMatch = false;
        int         offset = 0;
        int         limit = 100;

        if( !optString( aArgs, "match", match, hasMatch, err )
            || !optInt( aArgs, "offset", offset, 0, std::numeric_limits<int>::max(), err )
            || !optInt( aArgs, "limit", limit, 0, 1000, err ) )
            return toolError( aId, err );

        std::vector<int> padCounts( board->nets.size(), 0 );

        for( const Pad& pad : board->pads )
        {
            if( pad.net > 0 && pad.net < (int) padCounts.size() )
                padCounts[(size_t) pad.net]++;
        }

        std::vector<int> matched;

        for( size_t i = 1; i < board->nets.size(); ++i )
        {
            if( !hasMatch || match.empty() || containsCI( board->nets[i], match ) )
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
                    .Str( board->nets[(size_t) n] )
                    .Key( "pads" )
                    .Int( padCounts[(size_t) n] )
                    .EndObject();
        }

        w.EndArray().EndObject();
        return toolResult( aId, w.Text() );
    }

    // ---- list_tracks
    if( aName == "list_tracks" )
    {
        std::string netFilter;
        std::string layerFilter;
        bool        hasNet = false;
        bool        hasLayer = false;
        int         offset = 0;
        int         limit = 100;

        if( !optString( aArgs, "net", netFilter, hasNet, err )
            || !optString( aArgs, "layer", layerFilter, hasLayer, err )
            || !optInt( aArgs, "offset", offset, 0, std::numeric_limits<int>::max(), err )
            || !optInt( aArgs, "limit", limit, 0, 1000, err ) )
            return toolError( aId, err );

        int filterNetIdx = -1;
        int filterLayerIdx = -1;

        if( hasNet && !findNet( *board, netFilter, filterNetIdx, err ) )
            return toolError( aId, err );

        if( hasLayer && !findLayer( *board, layerFilter, false, filterLayerIdx, err ) )
            return toolError( aId, err );

        struct Entry
        {
            bool isArc;
            int  index;
        };

        std::vector<Entry> matched;

        for( size_t i = 0; i < board->tracks.size(); ++i )
        {
            const Track& tr = board->tracks[i];

            if( ( !hasNet || tr.net == filterNetIdx ) && ( !hasLayer || tr.layer == filterLayerIdx ) )
                matched.push_back( { false, (int) i } );
        }

        for( size_t i = 0; i < board->arcs.size(); ++i )
        {
            const ArcTrack& arc = board->arcs[i];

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
                const Track& tr = board->tracks[(size_t) e.index];
                w.BeginObject()
                        .Key( "id" )
                        .Str( itemId( *board, KP_ITEM_TRACK, e.index ) )
                        .Key( "kind" )
                        .Str( "track" )
                        .Key( "layer" )
                        .Str( layerNameOf( *board, tr.layer ) )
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
                        .Str( netNameOf( *board, tr.net ) )
                        .EndObject();
            }
            else
            {
                const ArcTrack& arc = board->arcs[(size_t) e.index];
                w.BeginObject()
                        .Key( "id" )
                        .Str( itemId( *board, KP_ITEM_ARC, e.index ) )
                        .Key( "kind" )
                        .Str( "arc" )
                        .Key( "layer" )
                        .Str( layerNameOf( *board, arc.layer ) )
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
                        .Str( netNameOf( *board, arc.net ) )
                        .EndObject();
            }
        }

        w.EndArray().EndObject();
        return toolResult( aId, w.Text() );
    }

    // ---- list_vias
    if( aName == "list_vias" )
    {
        std::string netFilter;
        bool        hasNet = false;
        int         offset = 0;
        int         limit = 100;

        if( !optString( aArgs, "net", netFilter, hasNet, err )
            || !optInt( aArgs, "offset", offset, 0, std::numeric_limits<int>::max(), err )
            || !optInt( aArgs, "limit", limit, 0, 1000, err ) )
            return toolError( aId, err );

        int filterNetIdx = -1;

        if( hasNet && !findNet( *board, netFilter, filterNetIdx, err ) )
            return toolError( aId, err );

        std::vector<int> matched;

        for( size_t i = 0; i < board->vias.size(); ++i )
        {
            if( !hasNet || board->vias[i].net == filterNetIdx )
                matched.push_back( (int) i );
        }

        JWriter w;
        w.BeginObject().Key( "total" ).Int( (long long) matched.size() ).Key( "items" ).BeginArray();

        size_t start = std::min( (size_t) offset, matched.size() );
        size_t end = std::min( start + (size_t) limit, matched.size() );

        for( size_t i = start; i < end; ++i )
        {
            const Via& v = board->vias[(size_t) matched[i]];
            w.BeginObject()
                    .Key( "id" )
                    .Str( itemId( *board, KP_ITEM_VIA, matched[i] ) )
                    .Key( "x" )
                    .Num( v.pos.x )
                    .Key( "y" )
                    .Num( v.pos.y )
                    .Key( "size" )
                    .Num( v.size )
                    .Key( "drill" )
                    .Num( v.drill )
                    .Key( "net" )
                    .Str( netNameOf( *board, v.net ) )
                    .Key( "layers" )
                    .BeginArray()
                    .Str( layerNameOf( *board, v.layerA ) )
                    .Str( layerNameOf( *board, v.layerB ) )
                    .EndArray()
                    .EndObject();
        }

        w.EndArray().EndObject();
        return toolResult( aId, w.Text() );
    }

    // ---- add_track
    if( aName == "add_track" )
    {
        Path        pts;
        std::string layerName;
        std::string netName;
        bool        hasNet = false;
        double      width = 0.25;

        if( !parsePoints( aArgs, pts, err ) || !reqString( aArgs, "layer", layerName, err )
            || !optNumber( aArgs, "width", width, err ) || !optString( aArgs, "net", netName, hasNet, err ) )
            return toolError( aId, err );

        if( width <= 0.0 )
            return toolError( aId, "Track width must be greater than zero." );

        int layerIdx = -1;

        if( !findLayer( *board, layerName, true, layerIdx, err ) )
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
            if( !findNet( *board, netName, netIdx, err ) )
                return toolError( aId, err );
        }
        else
        {
            netIdx = copperNetAt( *board, pts.front(), layerIdx );

            if( netIdx == 0 )
                netIdx = copperNetAt( *board, pts.back(), layerIdx );
        }

        const std::vector<int>* docMap = DocMapOf( kb );

        if( !docMap )
            return toolError( aId, "No board is open in Netloom." );

        std::vector<NewTrack> tracks;
        tracks.reserve( pts.size() - 1 );

        for( size_t i = 0; i + 1 < pts.size(); ++i )
        {
            NewTrack tr;
            tr.start = pts[i];
            tr.end = pts[i + 1];
            tr.width = width;
            tr.layer = layerIdx;
            tr.net = netIdx;
            tracks.push_back( tr );
        }

        DrcCounts before = ensureDrcBefore( doc, kb );
        uint64_t  beforeState = docCpp->StateId();
        size_t    prevTracks = board->tracks.size();

        bool ok = false;

        try
        {
            EditTarget t { *docCpp, *board, *docMap };
            ok = AddItems( t, tracks, {}, Tr( "Add track" ), err );
        }
        catch( const std::exception& e )
        {
            docCpp->Cancel();
            err = e.what();
            ok = false;
        }

        if( !ok )
            return toolError( aId, err.empty() ? "Failed to add track." : err );

        recordAiState( doc, beforeState );
        std::string label = kp_doc_undo_label( doc );
        m_host.Changed( label );
        kb = m_host.Board();
        const Board* nb = BoardOf( kb );
        DrcCounts    after = updateDrcAfter( doc, kb );

        std::string resNet = netNameOf( nb ? *nb : *board, netIdx );
        log( "Added track (" + std::to_string( tracks.size() ) + " seg on " + layerName + ")" );

        JWriter w;
        w.BeginObject()
                .Key( "tracks" )
                .Int( (long long) tracks.size() )
                .Key( "ids" )
                .BeginArray();

        if( nb && nb->tracks.size() >= prevTracks + tracks.size() )
        {
            for( size_t i = prevTracks; i < nb->tracks.size(); ++i )
                w.Str( itemId( *nb, KP_ITEM_TRACK, (int) i ) );
        }

        w.EndArray()
                .Key( "layer" )
                .Str( layerName )
                .Key( "width" )
                .Num( width )
                .Key( "net" )
                .Str( resNet )
                .Key( "length" )
                .Num( totalLen );
        writeDrcSummary( w, after.errors, after.warnings, after.unconnected, before.errors, before.warnings );
        w.EndObject();
        return toolResult( aId, w.Text() );
    }

    // ---- route
    if( aName == "route" )
    {
        Path        pts;
        std::string layerName;
        double      width = 0.25;
        double      clearance = 0.2;
        bool        shove = true;

        if( !parsePoints( aArgs, pts, err ) || !reqString( aArgs, "layer", layerName, err )
            || !optNumber( aArgs, "width", width, err ) || !optNumber( aArgs, "clearance", clearance, err )
            || !optBool( aArgs, "shove", shove, err ) )
            return toolError( aId, err );

        if( width <= 0.0 )
            return toolError( aId, "Track width must be greater than zero." );

        if( clearance < 0.0 )
            return toolError( aId, "Clearance must be non-negative." );

        int layerIdx = -1;

        if( !findLayer( *board, layerName, true, layerIdx, err ) )
            return toolError( aId, err );

        int slot = kp_board_layer_slot( kb, layerIdx );

        if( slot < 0 )
            return toolError( aId, "Layer is not available for routing: " + layerName );

        std::vector<float> xy;
        xy.reserve( pts.size() * 2 );

        for( const Pt& p : pts )
        {
            xy.push_back( (float) p.x );
            xy.push_back( (float) p.y );
        }

        kp_route* r = kp_route_build( kb, xy.data(), (int32_t) pts.size(), slot, width, 0.3, 0.5, 0.6, 0.3, clearance,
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

        DrcCounts before = ensureDrcBefore( doc, kb );
        uint64_t  beforeState = docCpp->StateId();
        char      ce[512] = { 0 };
        int32_t   ok = kp_edit_add_route( doc, kb, r, ce, sizeof( ce ) );
        kp_route_free( r );

        if( !ok )
            return toolError( aId, ce[0] ? std::string( ce ) : "Failed to commit route." );

        recordAiState( doc, beforeState );
        std::string label = kp_doc_undo_label( doc );
        m_host.Changed( label );
        kb = m_host.Board();
        const Board* nb = BoardOf( kb );
        DrcCounts    after = updateDrcAfter( doc, kb );

        std::string resNet = netNameOf( nb ? *nb : *board, info.net );
        log( "Routed " + std::to_string( info.track_count ) + " track(s) on " + layerName );

        JWriter w;
        w.BeginObject()
                .Key( "net" )
                .Str( resNet )
                .Key( "tracks" )
                .Int( info.track_count )
                .Key( "vias" )
                .Int( info.via_count )
                .Key( "length" )
                .Num( info.length )
                .Key( "pushed" )
                .Int( info.shoved_tracks );
        writeDrcSummary( w, after.errors, after.warnings, after.unconnected, before.errors, before.warnings );
        w.EndObject();
        return toolResult( aId, w.Text() );
    }

    // ---- add_via
    if( aName == "add_via" )
    {
        double      x = 0.0;
        double      y = 0.0;
        double      size = 0.6;
        double      drill = 0.3;
        std::string netName;
        bool        hasNet = false;

        if( !reqNumber( aArgs, "x", x, err ) || !reqNumber( aArgs, "y", y, err )
            || !optNumber( aArgs, "size", size, err ) || !optNumber( aArgs, "drill", drill, err )
            || !optString( aArgs, "net", netName, hasNet, err ) )
            return toolError( aId, err );

        if( size <= 0.0 || drill <= 0.0 || drill >= size )
            return toolError( aId, "Via requires 0 < drill < size." );

        int netIdx = 0;

        if( hasNet )
        {
            if( !findNet( *board, netName, netIdx, err ) )
                return toolError( aId, err );
        }
        else
        {
            netIdx = copperNetAt( *board, Pt( x, y ), -1 );
        }

        DrcCounts before = ensureDrcBefore( doc, kb );
        uint64_t  beforeState = docCpp->StateId();
        char      ce[512] = { 0 };

        if( !kp_edit_add_via( doc, kb, x, y, size, drill, netIdx, ce, sizeof( ce ) ) )
            return toolError( aId, ce[0] ? std::string( ce ) : "Failed to add via." );

        recordAiState( doc, beforeState );
        std::string label = kp_doc_undo_label( doc );
        m_host.Changed( label );
        kb = m_host.Board();
        const Board* nb = BoardOf( kb );
        DrcCounts    after = updateDrcAfter( doc, kb );

        std::string viaId;

        if( nb && !nb->vias.empty() )
            viaId = itemId( *nb, KP_ITEM_VIA, (int) nb->vias.size() - 1 );

        std::string resNet = netNameOf( nb ? *nb : *board, netIdx );
        log( "Added via at (" + FormatNumber( x ) + ", " + FormatNumber( y ) + ")" );

        JWriter w;
        w.BeginObject()
                .Key( "id" )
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
        writeDrcSummary( w, after.errors, after.warnings, after.unconnected, before.errors, before.warnings );
        w.EndObject();
        return toolResult( aId, w.Text() );
    }

    // ---- move_footprint
    if( aName == "move_footprint" )
    {
        std::string ref;
        double      x = 0.0;
        double      y = 0.0;
        int         fpIdx = -1;

        if( !reqString( aArgs, "reference", ref, err ) || !reqNumber( aArgs, "x", x, err )
            || !reqNumber( aArgs, "y", y, err ) || !findFootprint( *board, ref, fpIdx, err ) )
            return toolError( aId, err );

        const Footprint& fp = board->footprints[(size_t) fpIdx];
        double           dx = x - fp.pos.x;
        double           dy = y - fp.pos.y;

        DrcCounts before = ensureDrcBefore( doc, kb );
        uint64_t  beforeState = docCpp->StateId();
        char      ce[512] = { 0 };

        if( !kp_edit_move_footprint( doc, kb, fpIdx, dx, dy, ce, sizeof( ce ) ) )
            return toolError( aId, ce[0] ? std::string( ce ) : "Failed to move footprint." );

        recordAiState( doc, beforeState );
        std::string label = kp_doc_undo_label( doc );
        m_host.Changed( label );
        kb = m_host.Board();
        const Board* nb = BoardOf( kb );
        DrcCounts    after = updateDrcAfter( doc, kb );

        double newX = x;
        double newY = y;

        if( nb && fpIdx < (int) nb->footprints.size() )
        {
            newX = nb->footprints[(size_t) fpIdx].pos.x;
            newY = nb->footprints[(size_t) fpIdx].pos.y;
        }

        log( "Moved " + ref + " to (" + FormatNumber( newX ) + ", " + FormatNumber( newY ) + ")" );

        JWriter w;
        w.BeginObject()
                .Key( "reference" )
                .Str( ref )
                .Key( "x" )
                .Num( newX )
                .Key( "y" )
                .Num( newY );
        writeDrcSummary( w, after.errors, after.warnings, after.unconnected, before.errors, before.warnings );
        w.EndObject();
        return toolResult( aId, w.Text() );
    }

    // ---- rotate_footprint
    if( aName == "rotate_footprint" )
    {
        std::string ref;
        double      angle = 0.0;
        int         fpIdx = -1;

        if( !reqString( aArgs, "reference", ref, err ) || !reqNumber( aArgs, "angle", angle, err )
            || !findFootprint( *board, ref, fpIdx, err ) )
            return toolError( aId, err );

        const Footprint& fp = board->footprints[(size_t) fpIdx];
        double           delta = normalizeDelta( angle - fp.angle );

        DrcCounts before = ensureDrcBefore( doc, kb );
        uint64_t  beforeState = docCpp->StateId();
        char      ce[512] = { 0 };

        if( !kp_edit_rotate_footprint( doc, kb, fpIdx, delta, ce, sizeof( ce ) ) )
            return toolError( aId, ce[0] ? std::string( ce ) : "Failed to rotate footprint." );

        recordAiState( doc, beforeState );
        std::string label = kp_doc_undo_label( doc );
        m_host.Changed( label );
        kb = m_host.Board();
        const Board* nb = BoardOf( kb );
        DrcCounts    after = updateDrcAfter( doc, kb );

        double newAngle = angle;

        if( nb && fpIdx < (int) nb->footprints.size() )
            newAngle = nb->footprints[(size_t) fpIdx].angle;

        log( "Rotated " + ref + " to " + FormatNumber( newAngle ) + " deg" );

        JWriter w;
        w.BeginObject()
                .Key( "reference" )
                .Str( ref )
                .Key( "angle" )
                .Num( newAngle );
        writeDrcSummary( w, after.errors, after.warnings, after.unconnected, before.errors, before.warnings );
        w.EndObject();
        return toolResult( aId, w.Text() );
    }

    // ---- delete_item
    if( aName == "delete_item" )
    {
        std::string id;

        if( !reqString( aArgs, "id", id, err ) )
            return toolError( aId, err );

        kp_item target { KP_ITEM_NONE, -1, -1, 0, -1 };

        if( id.compare( 0, 10, "footprint:" ) == 0 )
        {
            int fpIdx = -1;

            if( !findFootprint( *board, id.substr( 10 ), fpIdx, err ) )
                return toolError( aId, err );

            target.type = KP_ITEM_FOOTPRINT;
            target.index = fpIdx;
            target.footprint = fpIdx;
        }
        else
        {
            // Search UUIDs across tracks, arcs, vias and zones.
            for( size_t i = 0; i < board->tracks.size() && target.type == KP_ITEM_NONE; ++i )
            {
                if( !board->tracks[i].uuid.empty() && board->tracks[i].uuid == id )
                    target = { KP_ITEM_TRACK, (int) i, -1, board->tracks[i].net, -1 };
            }

            for( size_t i = 0; i < board->arcs.size() && target.type == KP_ITEM_NONE; ++i )
            {
                if( !board->arcs[i].uuid.empty() && board->arcs[i].uuid == id )
                    target = { KP_ITEM_ARC, (int) i, -1, board->arcs[i].net, -1 };
            }

            for( size_t i = 0; i < board->vias.size() && target.type == KP_ITEM_NONE; ++i )
            {
                if( !board->vias[i].uuid.empty() && board->vias[i].uuid == id )
                    target = { KP_ITEM_VIA, (int) i, -1, board->vias[i].net, -1 };
            }

            for( size_t i = 0; i < board->zones.size() && target.type == KP_ITEM_NONE; ++i )
            {
                if( !board->zones[i].uuid.empty() && board->zones[i].uuid == id )
                    target = { KP_ITEM_ZONE, (int) i, -1, board->zones[i].net, -1 };
            }

            // Fallback "kind:N" identifiers.
            if( target.type == KP_ITEM_NONE )
            {
                int idx = -1;

                if( id.compare( 0, 6, "track:" ) == 0 && parseNonNegInt( id.substr( 6 ), idx )
                    && idx < (int) board->tracks.size() )
                {
                    target = { KP_ITEM_TRACK, idx, -1, board->tracks[(size_t) idx].net, -1 };
                }
                else if( id.compare( 0, 4, "arc:" ) == 0 && parseNonNegInt( id.substr( 4 ), idx )
                         && idx < (int) board->arcs.size() )
                {
                    target = { KP_ITEM_ARC, idx, -1, board->arcs[(size_t) idx].net, -1 };
                }
                else if( id.compare( 0, 4, "via:" ) == 0 && parseNonNegInt( id.substr( 4 ), idx )
                         && idx < (int) board->vias.size() )
                {
                    target = { KP_ITEM_VIA, idx, -1, board->vias[(size_t) idx].net, -1 };
                }
                else if( id.compare( 0, 5, "zone:" ) == 0 && parseNonNegInt( id.substr( 5 ), idx )
                         && idx < (int) board->zones.size() )
                {
                    target = { KP_ITEM_ZONE, idx, -1, board->zones[(size_t) idx].net, -1 };
                }
            }
        }

        if( target.type == KP_ITEM_NONE )
            return toolError( aId, "Item not found: " + id );

        DrcCounts before = ensureDrcBefore( doc, kb );
        uint64_t  beforeState = docCpp->StateId();
        char      ce[512] = { 0 };

        if( !kp_edit_delete( doc, kb, &target, ce, sizeof( ce ) ) )
            return toolError( aId, ce[0] ? std::string( ce ) : "Failed to delete item." );

        recordAiState( doc, beforeState );
        std::string label = kp_doc_undo_label( doc );
        m_host.Changed( label );
        kb = m_host.Board();
        DrcCounts after = updateDrcAfter( doc, kb );

        log( "Deleted " + id );

        JWriter w;
        w.BeginObject().Key( "deleted" ).Str( id );
        writeDrcSummary( w, after.errors, after.warnings, after.unconnected, before.errors, before.warnings );
        w.EndObject();
        return toolResult( aId, w.Text() );
    }

    // ---- run_drc
    if( aName == "run_drc" )
    {
        int limit = 50;

        if( !optInt( aArgs, "limit", limit, 0, 500, err ) )
            return toolError( aId, err );

        std::string pro = m_host.ProjectJson();
        std::string dru = m_host.DesignRules();
        kp_drc*     drc = kp_board_drc_rules( kb, pro.empty() ? nullptr : pro.data(), pro.size(),
                                              dru.empty() ? nullptr : dru.data(), dru.size(), 0 );

        if( !drc )
            return toolError( aId, "Failed to run DRC." );

        int errors = kp_drc_error_count( drc );
        int warnings = kp_drc_warning_count( drc );
        int total = kp_drc_count( drc );
        int shown = std::min( total, limit );
        int srcCode = kp_drc_rules_source( drc );
        const char* rulesName = srcCode == KP_RULES_PROJECT ? "project"
                                                            : ( srcCode == KP_RULES_BOARD ? "board" : "defaults" );

        kp_stats st {};
        kp_board_stats( kb, &st );

        m_drcDoc = doc;
        m_drcState = docCpp->StateId();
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
                w.Str( kp_board_slot_name( kb, it.layer_slot ) );
            else
                w.Null();

            w.Key( "message" ).Str( kp_drc_message( drc, i ) ).Key( "items" ).BeginArray();

            if( it.a.type != KP_ITEM_NONE )
            {
                std::string aid = itemId( *board, it.a.type, it.a.index );

                if( !aid.empty() )
                    w.Str( aid );
            }

            if( it.b.type != KP_ITEM_NONE )
            {
                std::string bid = itemId( *board, it.b.type, it.b.index );

                if( !bid.empty() )
                    w.Str( bid );
            }

            w.EndArray().EndObject();
        }

        w.EndArray().EndObject();
        kp_drc_free( drc );
        return toolResult( aId, w.Text() );
    }

    // ---- undo
    if( aName == "undo" )
    {
        if( m_aiDoc != doc || m_aiStates.empty() || docCpp->StateId() != m_aiStates.back()
            || !kp_doc_can_undo( doc ) )
        {
            return toolError( aId,
                              "Cannot undo: the board changed since the AI's last edit (or there is no AI edit to "
                              "undo). The user can undo changes in Netloom." );
        }

        DrcCounts   before = ensureDrcBefore( doc, kb );
        std::string undone = kp_doc_undo_label( doc );

        if( !kp_doc_undo( doc ) )
            return toolError( aId, "Nothing to undo." );

        m_aiStates.pop_back();
        m_host.Changed( undone );
        kb = m_host.Board();
        DrcCounts after = updateDrcAfter( doc, kb );

        log( "Undo: " + undone );

        JWriter w;
        w.BeginObject().Key( "undone" ).Str( undone );
        writeDrcSummary( w, after.errors, after.warnings, after.unconnected, before.errors, before.warnings );
        w.EndObject();
        return toolResult( aId, w.Text() );
    }

    // ---- save
    if( aName == "save" )
    {
        if( !kp_doc_modified( doc ) )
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

    return rpcError( aId, -32602, "Unknown tool: " + aName );
}

} // namespace kp
