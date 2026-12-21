/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * The AI door over HTTP (docs/mcp.md): MCP's "Streamable HTTP" transport for an AI on another
 * computer in the local network (the tablet apps) or on this one (kpcli). One endpoint, /mcp:
 * POST carries one JSON-RPC message and gets the reply as application/json (202 for
 * notifications), GET is 405, DELETE ends the session. Every request needs
 * "Authorization: Bearer <pairing code>"; requests with an Origin header (web pages) are
 * refused; too many wrong codes close the door.
 *
 * Socket threads only parse and queue requests. The McpServer runs on the thread that calls
 * Pump() (the app's main thread), so it never races the UI over the document.
 */
#ifndef NETLOOM_MCP_HTTP_H
#define NETLOOM_MCP_HTTP_H

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace kp
{

class McpServer;

struct McpHttpOptions
{
    std::string host = "127.0.0.1"; ///< address to bind; "0.0.0.0" = every interface (local network)
    int         port = 0;           ///< 0 = any free port
    std::string code;               ///< pairing code; empty = a new random one (XXXX-XXXX-XXXX)
    size_t      maxBody = 1 << 20;  ///< larger requests get 413
    int         maxFailures = 10;   ///< wrong or missing codes before the door closes itself
    int         askTimeout = 120;   ///< seconds a call waits for the user's answer
};


class McpHttpDoor
{
public:
    /// aWake is called from a socket thread when Pump() has work; the app then runs Pump() on
    /// its main thread (kpcli: on its loop thread).
    McpHttpDoor( McpServer& aServer, std::function<void()> aWake );
    ~McpHttpDoor();

    McpHttpDoor( const McpHttpDoor& ) = delete;
    McpHttpDoor& operator=( const McpHttpDoor& ) = delete;

    /// Open the door. False with a message (port in use, ...).
    bool Start( const McpHttpOptions& aOptions, std::string& aError );

    /// Close the door: stop listening, end the session, answer waiting calls with an error.
    void Stop();

    bool        Running() const;
    bool        Locked() const;  ///< closed itself after too many wrong codes
    int         Port() const;    ///< the bound port (0 when not running)
    std::string Code() const;    ///< the pairing code

    /// Run the queued requests through the server on this thread; returns how many.
    int Pump();

    /// The user answered a question (McpHost::Ask returned -1); call on the Pump() thread.
    void Answer( int aTicket, bool aYes );

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};


/// IPv4 addresses of this device's network interfaces (not loopback), to show the user.
std::vector<std::string> McpLocalAddresses();

/// A random pairing code "XXXX-XXXX-XXXX" (Crockford base 32, 60 bits).
std::string McpNewPairingCode();

} // namespace kp

#endif
