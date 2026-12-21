/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * The AI door (docs/mcp.md): a Model Context Protocol server (JSON-RPC 2.0) whose tools read
 * and edit the board open in the host (the app or kpcli). The server opens no files and no
 * sockets: the host hands it the open document, rebuilds the board after a change, asks the
 * user and saves. Transports: lines on stdin/stdout (kpcli) and HTTP (mcp_http.h).
 */
#ifndef NETLOOM_MCP_SERVER_H
#define NETLOOM_MCP_SERVER_H

#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <string>

struct kp_doc;
struct kp_board;

namespace kp
{

struct JValue;

/// What the user is asked (McpHost::Ask).
enum class McpAsk : int
{
    CONNECT = 0, ///< a client wants to edit the open board
    SAVE = 1     ///< the AI asks to save the board
};


/// The host's side: the open board and the user. All calls come on the thread that runs the
/// server (the app's main thread).
class McpHost
{
public:
    virtual ~McpHost() = default;

    /// The open board document, or nullptr when none is open.
    virtual kp_doc* Document() = 0;

    /// A board built from Document()'s current state (the host rebuilds it when the document
    /// changed), or nullptr.
    virtual kp_board* Board() = 0;

    /// The AI changed the document (aLabel: the undo label). The host rebuilds its board and
    /// redraws; Board() returns the new board afterwards.
    virtual void Changed( const std::string& aLabel ) = 0;

    /// Ask the user. aText is the client's name (CONNECT) or the document name (SAVE); the host
    /// words the question in the user's language. Returns 1 for yes, 0 for no, -1 when the
    /// answer comes later through McpServer::Answer( aTicket, ... ).
    virtual int Ask( int aTicket, McpAsk aKind, const std::string& aText ) = 0;

    /// A question that returned -1 is void (the client gave up): hide it.
    virtual void Dismiss( int aTicket ) {}

    /// Write the document to its file and mark it saved (the user said yes). False with a
    /// message on failure.
    virtual bool Save( std::string& aError ) = 0;

    /// Name shown to the AI, e.g. "pic_programmer.kicad_pcb" ("" = unnamed).
    virtual std::string DocumentName() = 0;

    /// The .kicad_pro and .kicad_dru texts next to the board, for DRC ("" = none).
    virtual std::string ProjectJson() { return std::string(); }
    virtual std::string DesignRules() { return std::string(); }
};


/// One MCP session over one host.
class McpServer
{
public:
    explicit McpServer( McpHost& aHost );
    ~McpServer();

    /**
     * Handle one JSON-RPC message (request, notification or response). Returns true when
     * aReply is ready ("" for notifications and responses); false when the call waits for the
     * user's answer to ticket aTicket: its reply then comes from Answer() (or Cancel()).
     */
    bool Handle( const std::string& aMessage, std::string& aReply, int& aTicket );

    /// The user answered ticket aTicket. Returns the reply of the call that waited ("" if none).
    std::string Answer( int aTicket, bool aYes );

    /// The waiting call of ticket aTicket is dropped (the client went away): tells the host
    /// to hide the question. Returns the reply to send if anybody still listens.
    std::string Cancel( int aTicket );

    /// A client finished "initialize" and the user let it in.
    bool        Connected() const { return m_connected; }
    std::string ClientName() const { return m_clientName; }

    /// Forget the client (the transport ended the session).
    void Disconnect();

    /// What the AI did, newest last (at most 200 lines), for the app to show.
    const std::deque<std::string>& Log() const { return m_log; }

    /// The "tools/list" result (for tests and the docs).
    std::string ToolsJson() const;

private:
    struct Pending;
    struct ToolContext;
    struct DrcCounts
    {
        int errors = 0;
        int warnings = 0;
        int unconnected = 0;
    };

    std::string dispatch( const JValue& aMessage, int& aTicket, bool& aWaiting );
    std::string acceptConnect( const std::string& aIdJson, const std::string& aProtocol,
                               const std::string& aClientName );
    std::string callTool( const std::string& aName, const JValue& aArgs, const std::string& aId, int& aTicket,
                          bool& aWaiting );
    std::string finishSave( const std::string& aId );
    template <typename Fn>
    std::string finishEdit( const ToolContext& aCtx, const std::string& aId, const DrcCounts& aBefore,
                            uint64_t aBeforeState, Fn&& aBuildReply );

    std::string toolBoardInfo( const ToolContext& aCtx, const std::string& aId );
    std::string toolListFootprints( const ToolContext& aCtx, const JValue& aArgs, const std::string& aId );
    std::string toolGetFootprint( const ToolContext& aCtx, const JValue& aArgs, const std::string& aId );
    std::string toolListNets( const ToolContext& aCtx, const JValue& aArgs, const std::string& aId );
    std::string toolListTracks( const ToolContext& aCtx, const JValue& aArgs, const std::string& aId );
    std::string toolListVias( const ToolContext& aCtx, const JValue& aArgs, const std::string& aId );
    std::string toolAddTrack( const ToolContext& aCtx, const JValue& aArgs, const std::string& aId );
    std::string toolRoute( const ToolContext& aCtx, const JValue& aArgs, const std::string& aId );
    std::string toolAddVia( const ToolContext& aCtx, const JValue& aArgs, const std::string& aId );
    std::string toolMoveFootprint( const ToolContext& aCtx, const JValue& aArgs, const std::string& aId );
    std::string toolRotateFootprint( const ToolContext& aCtx, const JValue& aArgs, const std::string& aId );
    std::string toolDeleteItem( const ToolContext& aCtx, const JValue& aArgs, const std::string& aId );
    std::string toolRunDrc( const ToolContext& aCtx, const JValue& aArgs, const std::string& aId );
    std::string toolUndo( const ToolContext& aCtx, const std::string& aId );
    std::string toolSave( const ToolContext& aCtx, const std::string& aId, int& aTicket, bool& aWaiting );

    DrcCounts   ensureDrcBefore( kp_doc* aDoc, const kp_board* aBoard );
    DrcCounts   updateDrcAfter( kp_doc* aDoc, const kp_board* aBoard );
    void        recordAiState( kp_doc* aDoc, uint64_t aBeforeState );
    void        log( const std::string& aLine );

    McpHost&                                 m_host;
    bool                                     m_connected = false;
    std::string                              m_clientName;
    std::string                              m_protocol;
    int                                      m_nextTicket = 1;
    std::map<int, std::unique_ptr<Pending>>  m_pending;
    std::deque<std::string>                  m_log;
    const kp_doc*                            m_aiDoc = nullptr;
    std::deque<uint64_t>                     m_aiStates;      ///< document states after consecutive AI changes
    const kp_doc*                            m_drcDoc = nullptr;
    uint64_t                                 m_drcState = 0;  ///< document state of the last DRC summary
    int                                      m_drcErrors = -1;
    int                                      m_drcWarnings = -1;
};

} // namespace kp

#endif
