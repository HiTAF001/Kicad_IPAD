/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */
#include "kpcore.h"

#include "mcp_http.h"
#include "mcp_server.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

namespace
{

/// Copy an error string into a C output buffer safely.
void writeError( char* aOut, size_t aSize, const std::string& aMessage )
{
    if( !aOut || aSize == 0 )
        return;

    size_t n = std::min( aMessage.size(), aSize - 1 );

    if( n > 0 )
        std::memcpy( aOut, aMessage.data(), n );

    aOut[n] = '\0';
}


/// McpHost adapter that forwards calls to a C kp_mcp_host callback table.
class CapiMcpHost final : public kp::McpHost
{
public:
    explicit CapiMcpHost( const kp_mcp_host& aHost ) :
            m_host( aHost )
    {
    }

    kp_doc* Document() override
    {
        return m_host.document ? m_host.document( m_host.context ) : nullptr;
    }

    kp_board* Board() override
    {
        return m_host.board ? m_host.board( m_host.context ) : nullptr;
    }

    void Changed( const std::string& aLabel ) override
    {
        if( m_host.changed )
            m_host.changed( m_host.context, aLabel.c_str() );
    }

    int Ask( int aTicket, kp::McpAsk aKind, const std::string& aText ) override
    {
        if( !m_host.ask )
            return 0;

        int32_t kind = ( aKind == kp::McpAsk::CONNECT ) ? KP_MCP_ASK_CONNECT : KP_MCP_ASK_SAVE;
        return (int) m_host.ask( m_host.context, (int32_t) aTicket, kind, aText.c_str() );
    }

    void Dismiss( int aTicket ) override
    {
        if( m_host.dismiss )
            m_host.dismiss( m_host.context, (int32_t) aTicket );
    }

    bool Save( std::string& aError ) override
    {
        if( !m_host.save )
        {
            aError = "Saving is not supported by this host.";
            return false;
        }

        char    err[512] = { 0 };
        int32_t ok = m_host.save( m_host.context, err, sizeof( err ) );

        if( ok )
            return true;

        aError = err[0] ? std::string( err ) : "Failed to save the board.";
        return false;
    }

    std::string DocumentName() override
    {
        if( !m_host.name )
            return std::string();

        const char* s = m_host.name( m_host.context );
        return s ? std::string( s ) : std::string();
    }

    std::string ProjectJson() override
    {
        if( !m_host.project_json )
            return std::string();

        size_t      len = 0;
        const char* s = m_host.project_json( m_host.context, &len );
        return ( s && len > 0 ) ? std::string( s, len ) : std::string();
    }

    std::string DesignRules() override
    {
        if( !m_host.design_rules )
            return std::string();

        size_t      len = 0;
        const char* s = m_host.design_rules( m_host.context, &len );
        return ( s && len > 0 ) ? std::string( s, len ) : std::string();
    }

private:
    const kp_mcp_host& m_host;
};

} // namespace


/// Opaque C API handle owning the host copy, adapter, MCP server, HTTP door, and scratch buffers.
struct kp_mcp
{
    kp_mcp_host     host {};
    CapiMcpHost     adapter;
    kp::McpServer   server;
    kp::McpHttpDoor door;
    int             askTimeout = 120;
    std::string     codeScratch;
    std::string     clientScratch;
    std::string     logScratch;
    std::string     addrScratch;

    explicit kp_mcp( const kp_mcp_host& aHost ) :
            host( aHost ),
            adapter( host ),
            server( adapter ),
            door( server, [this]()
            {
                if( host.wake )
                    host.wake( host.context );
            } )
    {
    }
};


namespace kp
{

/// Override the ask timeout used by kp_mcp_start (internal helper for automated tests).
void McpCapiSetAskTimeout( kp_mcp* aMcp, int aSeconds )
{
    if( aMcp && aSeconds > 0 )
        aMcp->askTimeout = aSeconds;
}

} // namespace kp


extern "C" {

kp_mcp* kp_mcp_create( const kp_mcp_host* aHost )
{
    kp_mcp_host copy {};

    if( aHost )
        copy = *aHost;

    return new kp_mcp( copy );
}


void kp_mcp_free( kp_mcp* aMcp )
{
    delete aMcp;
}


int32_t kp_mcp_start( kp_mcp* aMcp, const char* aBind, int32_t aPort, const char* aCode, char* aError,
                      size_t aErrorSize )
{
    if( aError && aErrorSize > 0 )
        aError[0] = '\0';

    if( !aMcp )
    {
        writeError( aError, aErrorSize, "Invalid MCP handle." );
        return 0;
    }

    kp::McpHttpOptions opts;
    opts.host = ( aBind && aBind[0] ) ? std::string( aBind ) : std::string( "127.0.0.1" );
    opts.port = (int) aPort;
    opts.code = ( aCode && aCode[0] ) ? std::string( aCode ) : std::string();
    opts.askTimeout = aMcp->askTimeout;

    std::string err;

    if( !aMcp->door.Start( opts, err ) )
    {
        writeError( aError, aErrorSize, err );
        return 0;
    }

    return 1;
}


void kp_mcp_stop( kp_mcp* aMcp )
{
    if( aMcp )
        aMcp->door.Stop();
}


int32_t kp_mcp_running( const kp_mcp* aMcp )
{
    return ( aMcp && aMcp->door.Running() ) ? 1 : 0;
}


int32_t kp_mcp_locked( const kp_mcp* aMcp )
{
    return ( aMcp && aMcp->door.Locked() ) ? 1 : 0;
}


int32_t kp_mcp_port( const kp_mcp* aMcp )
{
    return aMcp ? (int32_t) aMcp->door.Port() : 0;
}


const char* kp_mcp_code( kp_mcp* aMcp )
{
    if( !aMcp )
        return "";

    aMcp->codeScratch = aMcp->door.Code();
    return aMcp->codeScratch.c_str();
}


const char* kp_mcp_client( kp_mcp* aMcp )
{
    if( !aMcp )
        return "";

    aMcp->clientScratch = aMcp->server.ClientName();
    return aMcp->clientScratch.c_str();
}


int32_t kp_mcp_pump( kp_mcp* aMcp )
{
    return aMcp ? (int32_t) aMcp->door.Pump() : 0;
}


void kp_mcp_answer( kp_mcp* aMcp, int32_t aTicket, int32_t aYes )
{
    if( aMcp )
        aMcp->door.Answer( (int) aTicket, aYes != 0 );
}


int32_t kp_mcp_log_count( const kp_mcp* aMcp )
{
    return aMcp ? (int32_t) aMcp->server.Log().size() : 0;
}


const char* kp_mcp_log_line( kp_mcp* aMcp, int32_t aIndex )
{
    if( !aMcp )
        return "";

    const auto& log = aMcp->server.Log();

    if( aIndex < 0 || (size_t) aIndex >= log.size() )
        return "";

    aMcp->logScratch = log[(size_t) aIndex];
    return aMcp->logScratch.c_str();
}


const char* kp_mcp_addresses( kp_mcp* aMcp )
{
    if( !aMcp )
        return "";

    std::vector<std::string> addrs = kp::McpLocalAddresses();
    aMcp->addrScratch.clear();

    for( size_t i = 0; i < addrs.size(); ++i )
    {
        if( i > 0 )
            aMcp->addrScratch.push_back( '\n' );

        aMcp->addrScratch += addrs[i];
    }

    return aMcp->addrScratch.c_str();
}

} // extern "C"
