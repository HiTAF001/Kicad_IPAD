/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */
#include "mcp_http.h"

#include "json.h"
#include "mcp_server.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#endif

namespace kp
{

namespace
{

#ifdef _WIN32
using SocketHandle = SOCKET;
constexpr SocketHandle INVALID_SOCK = INVALID_SOCKET;
#else
using SocketHandle = int;
constexpr SocketHandle INVALID_SOCK = -1;
#endif

constexpr int    MAX_CONNECTIONS = 8;
constexpr size_t MAX_HEADER_BYTES = 16 * 1024;
constexpr int    REQUEST_READ_SECONDS = 30; ///< time for a whole request to arrive
constexpr int    RECV_TIMEOUT_SEC = 10;

/// Initialize Winsock2 once on Windows (no-op on POSIX).
bool ensureSocketsReady( std::string& aError )
{
#ifdef _WIN32
    static std::once_flag once;
    static int            wsaResult = 0;

    std::call_once( once, []()
    {
        WSADATA wsa {};
        wsaResult = WSAStartup( MAKEWORD( 2, 2 ), &wsa );
    } );

    if( wsaResult != 0 )
    {
        aError = "WSAStartup failed (" + std::to_string( wsaResult ) + ")";
        return false;
    }
#else
    (void) aError;
#endif
    return true;
}


/// Close a socket handle safely.
void closeSocket( SocketHandle aSock )
{
    if( aSock == INVALID_SOCK )
        return;

#ifdef _WIN32
    closesocket( aSock );
#else
    ::close( aSock );
#endif
}


/// Format the last platform socket error code.
std::string lastSocketError()
{
#ifdef _WIN32
    return "socket error " + std::to_string( WSAGetLastError() );
#else
    return std::string( std::strerror( errno ) );
#endif
}


/// Configure receive/send timeouts and SIGPIPE suppression on a client socket.
void configureClientSocket( SocketHandle aSock, int aTimeoutSec )
{
#ifdef _WIN32
    DWORD ms = (DWORD) ( aTimeoutSec * 1000 );
    setsockopt( aSock, SOL_SOCKET, SO_RCVTIMEO, (const char*) &ms, sizeof( ms ) );
    setsockopt( aSock, SOL_SOCKET, SO_SNDTIMEO, (const char*) &ms, sizeof( ms ) );
#else
    struct timeval tv {};
    tv.tv_sec = aTimeoutSec;
    tv.tv_usec = 0;
    setsockopt( aSock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof( tv ) );
    setsockopt( aSock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof( tv ) );
#ifdef SO_NOSIGPIPE
    int one = 1;
    setsockopt( aSock, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof( one ) );
#endif
#endif
}


/// Send an entire buffer over a socket without raising SIGPIPE.
bool sendAll( SocketHandle aSock, const char* aData, size_t aLen )
{
    size_t sent = 0;
    int    flags = 0;
#ifdef MSG_NOSIGNAL
    flags = MSG_NOSIGNAL;
#endif

    while( sent < aLen )
    {
#ifdef _WIN32
        int chunk = (int) std::min( aLen - sent, (size_t) 65536 );
        int n = ::send( aSock, aData + sent, chunk, flags );

        if( n <= 0 )
            return false;
#else
        ssize_t n = ::send( aSock, aData + sent, aLen - sent, flags );

        if( n < 0 )
        {
            if( errno == EINTR )
                continue;

            return false;
        }

        if( n == 0 )
            return false;
#endif
        sent += (size_t) n;
    }

    return true;
}


/// Standard HTTP reason phrase for the status codes used by the AI door.
const char* statusReason( int aCode )
{
    switch( aCode )
    {
    case 200: return "OK";
    case 202: return "Accepted";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 411: return "Length Required";
    case 413: return "Content Too Large";
    case 415: return "Unsupported Media Type";
    case 431: return "Request Header Fields Too Large";
    case 500: return "Internal Server Error";
    case 503: return "Service Unavailable";
    case 504: return "Gateway Timeout";
    default: return "Error";
    }
}


/// Format and send a complete HTTP/1.1 response with Connection: close and Content-Length.
void sendHttpResponse( SocketHandle aSock, int aStatus, const std::string& aBody,
                       const std::string& aContentType = std::string(),
                       const std::string& aExtraHeaders = std::string() )
{
    std::string resp;
    resp.reserve( 160 + aExtraHeaders.size() + aBody.size() );
    resp += "HTTP/1.1 ";
    resp += std::to_string( aStatus );
    resp += ' ';
    resp += statusReason( aStatus );
    resp += "\r\n";

    if( !aContentType.empty() )
    {
        resp += "Content-Type: ";
        resp += aContentType;
        resp += "\r\n";
    }

    if( !aExtraHeaders.empty() )
        resp += aExtraHeaders;

    resp += "Content-Length: ";
    resp += std::to_string( aBody.size() );
    resp += "\r\nConnection: close\r\n\r\n";
    resp += aBody;
    sendAll( aSock, resp.data(), resp.size() );
}


/// Return an ASCII lower-case copy of aText.
std::string toLowerAscii( const std::string& aText )
{
    std::string out = aText;

    for( char& c : out )
        c = (char) std::tolower( (unsigned char) c );

    return out;
}


/// Trim leading and trailing ASCII spaces and tabs.
std::string trimOws( const std::string& aText )
{
    size_t b = 0;

    while( b < aText.size() && ( aText[b] == ' ' || aText[b] == '\t' ) )
        ++b;

    size_t e = aText.size();

    while( e > b && ( aText[e - 1] == ' ' || aText[e - 1] == '\t' ) )
        --e;

    return aText.substr( b, e - b );
}


/// Normalize a pairing code by stripping '-' and upper-casing ASCII letters.
std::string normalizeCode( const std::string& aCode )
{
    std::string out;
    out.reserve( aCode.size() );

    for( char c : aCode )
    {
        if( c == '-' )
            continue;

        out.push_back( (char) std::toupper( (unsigned char) c ) );
    }

    return out;
}


/// Compare a candidate pairing code against an already-normalized expected code in constant time.
bool constantTimeCodeEqual( const std::string& aExpectedNorm, const std::string& aCandidate )
{
    std::string candNorm = normalizeCode( aCandidate );
    volatile unsigned char diff = ( candNorm.size() == aExpectedNorm.size() ) ? 0 : 1;
    const size_t           n = aExpectedNorm.size();

    for( size_t i = 0; i < n; ++i )
    {
        unsigned char a = (unsigned char) aExpectedNorm[i];
        unsigned char b = ( i < candNorm.size() ) ? (unsigned char) candNorm[i] : 0;
        diff = (unsigned char) ( diff | ( a ^ b ) );
    }

    return diff == 0 && !aExpectedNorm.empty();
}


/// Generate a random 32-hex-character MCP session identifier.
std::string newSessionId()
{
    static const char                       hex[] = "0123456789abcdef";
    std::random_device                      rd;
    std::uniform_int_distribution<unsigned> dist( 0, 255 );
    std::string                             out;
    out.reserve( 32 );

    for( int i = 0; i < 16; ++i )
    {
        unsigned byte = dist( rd );
        out.push_back( hex[( byte >> 4 ) & 0xF] );
        out.push_back( hex[byte & 0xF] );
    }

    return out;
}


/// True when a JSON-RPC reply object contains a top-level "result" member.
bool replyHasResult( const std::string& aReply )
{
    JValue      val;
    std::string err;

    if( !ParseJson( aReply.data(), aReply.size(), val, err ) )
        return false;

    return val.IsObject() && val.Get( "result" ) != nullptr;
}


/// True when a JSON body represents a JSON-RPC "initialize" request.
bool bodyIsInitialize( const std::string& aBody )
{
    JValue      val;
    std::string err;

    if( !ParseJson( aBody.data(), aBody.size(), val, err ) )
        return false;

    if( !val.IsObject() )
        return false;

    const JValue* method = val.Get( "method" );
    return method && method->IsString() && method->s == "initialize";
}


/// True when an MCP-Protocol-Version header value is one of the supported versions.
bool supportedProtocolVersion( const std::string& aVersion )
{
    return aVersion == "2025-06-18" || aVersion == "2025-03-26" || aVersion == "2024-11-05";
}


/// True when a Content-Type header carries the application/json media type.
bool isJsonContentType( const std::string& aHeader )
{
    size_t      semi = aHeader.find( ';' );
    std::string media = trimOws( semi == std::string::npos ? aHeader : aHeader.substr( 0, semi ) );
    return toLowerAscii( media ) == "application/json";
}


/// Parse a decimal Content-Length header; returns 1 ok, 0 invalid syntax, -1 overflow.
int parseContentLength( const std::string& aText, size_t& aOut )
{
    if( aText.empty() )
        return 0;

    size_t val = 0;

    for( char c : aText )
    {
        if( c < '0' || c > '9' )
            return 0;

        size_t digit = (size_t) ( c - '0' );

        if( val > ( (size_t) -1 - digit ) / 10 )
            return -1;

        val = val * 10 + digit;
    }

    aOut = val;
    return 1;
}


/// Resolve an IPv4 bind address string into a sockaddr_in.
bool resolveBindAddress( const std::string& aHost, int aPort, sockaddr_in& aOut, std::string& aError )
{
    if( aPort < 0 || aPort > 65535 )
    {
        aError = "Invalid port: " + std::to_string( aPort );
        return false;
    }

    std::memset( &aOut, 0, sizeof( aOut ) );
    aOut.sin_family = AF_INET;
    aOut.sin_port = htons( (uint16_t) aPort );

    std::string host = aHost.empty() ? std::string( "127.0.0.1" ) : aHost;

    if( inet_pton( AF_INET, host.c_str(), &aOut.sin_addr ) == 1 )
        return true;

    addrinfo hints {};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* res = nullptr;

    if( getaddrinfo( host.c_str(), nullptr, &hints, &res ) != 0 || !res )
    {
        aError = "Cannot resolve bind address: " + host;
        return false;
    }

    aOut.sin_addr = reinterpret_cast<const sockaddr_in*>( res->ai_addr )->sin_addr;
    freeaddrinfo( res );
    return true;
}


/// Parsed HTTP request headers (before body completion).
struct ParsedHeaders
{
    std::string                        method;
    std::string                        target;
    bool                               hasOrigin = false;
    bool                               isChunked = false;
    bool                               hasContentLength = false;
    bool                               badContentLength = false;
    std::string                        contentLengthStr;
    std::map<std::string, std::string> headers;
};


/// Parse the request line and header lines of an HTTP/1.x request.
bool parseHttpHeaders( const std::string& aHeaderBlock, ParsedHeaders& aOut )
{
    size_t lineEnd = aHeaderBlock.find( "\r\n" );

    if( lineEnd == std::string::npos )
        return false;

    std::string reqLine = aHeaderBlock.substr( 0, lineEnd );
    size_t      sp1 = reqLine.find( ' ' );

    if( sp1 == std::string::npos || sp1 == 0 )
        return false;

    size_t sp2 = reqLine.find( ' ', sp1 + 1 );

    if( sp2 == std::string::npos || sp2 == sp1 + 1 )
        return false;

    std::string version = reqLine.substr( sp2 + 1 );

    if( version.compare( 0, 5, "HTTP/" ) != 0 || version.find( ' ' ) != std::string::npos )
        return false;

    aOut.method = reqLine.substr( 0, sp1 );
    aOut.target = reqLine.substr( sp1 + 1, sp2 - sp1 - 1 );

    size_t pos = lineEnd + 2;

    while( pos < aHeaderBlock.size() )
    {
        size_t next = aHeaderBlock.find( "\r\n", pos );
        size_t len = ( next == std::string::npos ) ? ( aHeaderBlock.size() - pos ) : ( next - pos );

        if( len == 0 )
            break;

        std::string line = aHeaderBlock.substr( pos, len );
        size_t      colon = line.find( ':' );

        if( colon == std::string::npos || colon == 0 )
            return false;

        std::string key = toLowerAscii( line.substr( 0, colon ) );
        std::string val = trimOws( line.substr( colon + 1 ) );

        if( key == "origin" )
        {
            aOut.hasOrigin = true;
        }
        else if( key == "transfer-encoding" )
        {
            if( toLowerAscii( val ).find( "chunked" ) != std::string::npos )
                aOut.isChunked = true;
        }
        else if( key == "content-length" )
        {
            if( aOut.hasContentLength && aOut.contentLengthStr != val )
                aOut.badContentLength = true;

            aOut.hasContentLength = true;
            aOut.contentLengthStr = val;
        }

        aOut.headers[key] = val;

        if( next == std::string::npos )
            break;

        pos = next + 2;
    }

    return true;
}

} // namespace


/// Internal state and socket/queue machinery of McpHttpDoor.
struct McpHttpDoor::Impl
{
    /// One HTTP request queued from a connection thread for execution on Pump().
    struct WorkItem
    {
        enum Kind
        {
            POST_RPC,
            DELETE_SESSION
        };

        Kind        kind = POST_RPC;
        std::string body;
        std::string reqSessionId;
        bool        isInitialize = false;

        bool        done = false;
        bool        waitingTicket = false;
        int         ticket = 0;
        int         httpStatus = 500;
        std::string responseBody;
        std::string responseContentType;
        std::string responseSessionId;
    };

    /// One active connection worker thread.
    struct Worker
    {
        std::thread       thread;
        std::atomic<bool> finished { false };
        SocketHandle      sock = INVALID_SOCK;
        bool              inRecv = false;
        /// The whole request must arrive before this (slow senders must not hold a slot).
        std::chrono::steady_clock::time_point readDeadline;
    };

    McpServer&            server;
    std::function<void()> wake;

    mutable std::mutex      mu;
    std::condition_variable cv;

    bool           running = false;
    bool           locked = false;
    bool           stopRequested = false;
    bool           acceptClosed = true;
    int            port = 0;
    int            failures = 0;
    int            activeConnections = 0;
    McpHttpOptions options;
    std::string    expectedCodeNorm;
    std::string    sessionId;

    SocketHandle listenSock = INVALID_SOCK;
#ifndef _WIN32
    int wakePipe[2] = { -1, -1 };
#endif

    std::thread                          acceptThread;
    std::vector<std::unique_ptr<Worker>> workers;

    std::deque<std::shared_ptr<WorkItem>>    workQueue;
    std::deque<int>                          cancelQueue;
    std::map<int, std::shared_ptr<WorkItem>> waitingTickets;
    bool                                     disconnectPending = false;

    Impl( McpServer& aServer, std::function<void()> aWake ) :
            server( aServer ),
            wake( std::move( aWake ) )
    {
    }

    /// Notify the host callback outside the mutex.
    void callWake()
    {
        if( wake )
            wake();
    }

    /// Wake the accept loop promptly on POSIX.
    void signalAcceptLocked()
    {
#ifndef _WIN32
        if( wakePipe[1] >= 0 )
        {
            char    b = 1;
            ssize_t r = ::write( wakePipe[1], &b, 1 );
            (void) r;
        }
#endif
    }

    /// Close the POSIX wakeup pipe if open.
    void closeWakePipe()
    {
#ifndef _WIN32
        if( wakePipe[0] >= 0 )
        {
            ::close( wakePipe[0] );
            wakePipe[0] = -1;
        }

        if( wakePipe[1] >= 0 )
        {
            ::close( wakePipe[1] );
            wakePipe[1] = -1;
        }
#endif
    }

    /// Join and erase connection workers that have already exited.
    void reapFinishedWorkers()
    {
        std::vector<std::unique_ptr<Worker>> doneList;

        {
            std::lock_guard<std::mutex> lk( mu );
            size_t                      w = 0;

            for( size_t i = 0; i < workers.size(); ++i )
            {
                if( workers[i]->finished.load() )
                    doneList.push_back( std::move( workers[i] ) );
                else
                    workers[w++] = std::move( workers[i] );
            }

            workers.resize( w );
        }

        for( auto& w : doneList )
        {
            if( w->thread.joinable() )
                w->thread.join();
        }
    }

    /// Mark all queued or waiting HTTP requests as aborted with 503.
    void abortWaitingItemsLocked()
    {
        for( auto& item : workQueue )
        {
            if( !item->done )
            {
                item->httpStatus = 503;
                item->responseBody = "Service unavailable";
                item->responseContentType = "text/plain";
                item->done = true;
            }
        }

        for( auto& kv : waitingTickets )
        {
            if( !kv.second->done )
            {
                kv.second->httpStatus = 503;
                kv.second->responseBody = "Service unavailable";
                kv.second->responseContentType = "text/plain";
                kv.second->done = true;
            }
        }

        cv.notify_all();
    }

    /// Accept loop running on acceptThread; closes listenSock before returning.
    void acceptLoop()
    {
        for( ;; )
        {
            SocketHandle ls = INVALID_SOCK;
#ifndef _WIN32
            int wp = -1;
#endif
            {
                std::lock_guard<std::mutex> lk( mu );

                if( stopRequested || !running )
                    break;

                ls = listenSock;
#ifndef _WIN32
                wp = wakePipe[0];
#endif
            }

            if( ls == INVALID_SOCK )
                break;

            bool ready = false;

#ifdef _WIN32
            fd_set rfds;
            FD_ZERO( &rfds );
            FD_SET( ls, &rfds );
            struct timeval tv {};
            tv.tv_sec = 0;
            tv.tv_usec = 10000; // 10 ms so Stop() and lockout close promptly
            int rc = ::select( 0, &rfds, nullptr, nullptr, &tv );

            if( rc > 0 && FD_ISSET( ls, &rfds ) )
                ready = true;
#else
            struct pollfd pfds[2];
            int           nfds = 1;
            pfds[0].fd = ls;
            pfds[0].events = POLLIN;
            pfds[0].revents = 0;

            if( wp >= 0 )
            {
                pfds[1].fd = wp;
                pfds[1].events = POLLIN;
                pfds[1].revents = 0;
                nfds = 2;
            }

            int rc = ::poll( pfds, (nfds_t) nfds, 50 );

            if( rc > 0 && ( pfds[0].revents & POLLIN ) )
                ready = true;
#endif

            reapFinishedWorkers();

            if( !ready )
                continue;

            {
                std::lock_guard<std::mutex> lk( mu );

                if( stopRequested || !running )
                    break;
            }

            sockaddr_in clientAddr {};
            socklen_t   clientLen = sizeof( clientAddr );
            SocketHandle cs = ::accept( ls, reinterpret_cast<sockaddr*>( &clientAddr ), &clientLen );

            if( cs == INVALID_SOCK )
                continue;

            configureClientSocket( cs, RECV_TIMEOUT_SEC );

            std::unique_ptr<Worker> worker;
            bool                    busy = false;

            {
                std::lock_guard<std::mutex> lk( mu );

                if( stopRequested || !running )
                {
                    closeSocket( cs );
                    break;
                }

                if( activeConnections >= MAX_CONNECTIONS )
                {
                    busy = true;
                }
                else
                {
                    ++activeConnections;
                    worker = std::make_unique<Worker>();
                    worker->sock = cs;
                }
            }

            if( busy )
            {
                configureClientSocket( cs, 1 );
                sendHttpResponse( cs, 503, "Too many connections", "text/plain" );
                closeSocket( cs );
                continue;
            }

            Worker* rawWorker = worker.get();

            {
                std::lock_guard<std::mutex> lk( mu );
                workers.push_back( std::move( worker ) );
                rawWorker->thread = std::thread( [this, rawWorker, cs]() { handleConnection( rawWorker, cs ); } );
            }
        }

        // Always close listenSock on this thread so connect() is refused before acceptClosed is signalled.
        SocketHandle toClose = INVALID_SOCK;

        {
            std::lock_guard<std::mutex> lk( mu );
            toClose = listenSock;
            listenSock = INVALID_SOCK;
        }

        closeSocket( toClose );

        {
            std::lock_guard<std::mutex> lk( mu );
            acceptClosed = true;
            cv.notify_all();
        }
    }

    /// Record one authentication failure and lock the door once maxFailures is reached.
    bool recordAuthFailure()
    {
        bool justLocked = false;

        {
            std::unique_lock<std::mutex> lk( mu );
            ++failures;

            if( options.maxFailures > 0 && failures >= options.maxFailures && !locked )
            {
                locked = true;
                running = false;
                stopRequested = true;
                port = 0;
                sessionId.clear();
                disconnectPending = true;
                justLocked = true;
                signalAcceptLocked();
                abortWaitingItemsLocked();
                // Wait for the accept thread to close the listening socket before replying 401.
                cv.wait( lk, [this]() { return acceptClosed; } );
            }
        }

        return justLocked;
    }

    /// Receive up to aMax bytes from aSock while tracking inRecv for Stop().
    int recvChunk( Worker* aWorker, SocketHandle aSock, char* aBuf, size_t aMax )
    {
        if( std::chrono::steady_clock::now() > aWorker->readDeadline )
            return -1;

        {
            std::lock_guard<std::mutex> lk( mu );
            aWorker->inRecv = true;
        }

        int n = 0;

        for( ;; )
        {
#ifdef _WIN32
            int chunk = (int) std::min( aMax, (size_t) 65536 );
            n = ::recv( aSock, aBuf, chunk, 0 );
            break;
#else
            ssize_t r = ::recv( aSock, aBuf, aMax, 0 );

            if( r < 0 && errno == EINTR )
                continue;

            n = (int) r;
            break;
#endif
        }

        {
            std::lock_guard<std::mutex> lk( mu );
            aWorker->inRecv = false;
        }

        return n;
    }

    /// Handle one HTTP/1.1 connection from start to finish on a worker thread.
    void handleConnection( Worker* aWorker, SocketHandle aSock )
    {
        bool wakeAfterClose = false;
        aWorker->readDeadline = std::chrono::steady_clock::now() + std::chrono::seconds( REQUEST_READ_SECONDS );

        // 1. Read request line and headers (at most 16 KB).
        std::string raw;
        size_t      headerEnd = std::string::npos;
        bool        tooLargeHeaders = false;
        bool        readFailed = false;
        char        buf[4096];

        while( headerEnd == std::string::npos )
        {
            int n = recvChunk( aWorker, aSock, buf, sizeof( buf ) );

            if( n <= 0 )
            {
                readFailed = true;
                break;
            }

            raw.append( buf, (size_t) n );
            headerEnd = raw.find( "\r\n\r\n" );

            if( headerEnd == std::string::npos && raw.size() > MAX_HEADER_BYTES )
            {
                tooLargeHeaders = true;
                break;
            }

            if( headerEnd != std::string::npos && headerEnd + 4 > MAX_HEADER_BYTES )
            {
                tooLargeHeaders = true;
                break;
            }
        }

        if( tooLargeHeaders )
        {
            sendHttpResponse( aSock, 431, "Headers too large", "text/plain" );
        }
        else if( !readFailed )
        {
            ParsedHeaders req;

            if( !parseHttpHeaders( raw.substr( 0, headerEnd + 2 ), req ) )
            {
                sendHttpResponse( aSock, 400, "Bad request", "text/plain" );
            }
            else
            {
                std::string initialBody = raw.substr( headerEnd + 4 );
                wakeAfterClose = dispatchRequest( aWorker, aSock, req, initialBody );
            }
        }

        // Detach the socket from Worker before closing it.
        {
            std::lock_guard<std::mutex> lk( mu );
            aWorker->sock = INVALID_SOCK;
            aWorker->inRecv = false;
        }

        closeSocket( aSock );

        if( wakeAfterClose )
            callWake();

        {
            std::lock_guard<std::mutex> lk( mu );
            --activeConnections;
            aWorker->finished.store( true );
        }
    }

    /// Run all HTTP validation checks in contract order and dispatch POST / DELETE through Pump().
    bool dispatchRequest( Worker* aWorker, SocketHandle aSock, const ParsedHeaders& aReq,
                          const std::string& aInitialBody )
    {
        // Check 1: path "/mcp" (query ignored) else 404.
        size_t      qpos = aReq.target.find( '?' );
        std::string path = ( qpos == std::string::npos ) ? aReq.target : aReq.target.substr( 0, qpos );

        if( path != "/mcp" )
        {
            sendHttpResponse( aSock, 404, "Not found", "text/plain" );
            return false;
        }

        // Check 2: any Origin header -> 403.
        if( aReq.hasOrigin )
        {
            sendHttpResponse( aSock, 403, "Origin not allowed", "text/plain" );
            return false;
        }

        // Check 3: Authorization: Bearer <code> (constant-time, case- and '-'-insensitive).
        bool authorized = false;
        auto authIt = aReq.headers.find( "authorization" );

        if( authIt != aReq.headers.end() )
        {
            const std::string& auth = authIt->second;
            size_t             sp = auth.find_first_of( " \t" );

            if( sp != std::string::npos && toLowerAscii( auth.substr( 0, sp ) ) == "bearer" )
            {
                std::string token = trimOws( auth.substr( sp + 1 ) );
                std::string expected;

                {
                    std::lock_guard<std::mutex> lk( mu );
                    expected = expectedCodeNorm;
                }

                authorized = constantTimeCodeEqual( expected, token );
            }
        }

        if( !authorized )
        {
            bool justLocked = recordAuthFailure();
            sendHttpResponse( aSock, 401, "Unauthorized", "text/plain", "WWW-Authenticate: Bearer\r\n" );
            return justLocked;
        }

        // Check 4: GET -> 405 with Allow: POST, DELETE.
        if( aReq.method == "GET" )
        {
            sendHttpResponse( aSock, 405, "Method not allowed", "text/plain", "Allow: POST, DELETE\r\n" );
            return false;
        }

        // Check 5: DELETE with current Mcp-Session-Id ends the session through Pump() -> 200, else 404.
        if( aReq.method == "DELETE" )
        {
            std::string reqSid;
            auto        sidIt = aReq.headers.find( "mcp-session-id" );

            if( sidIt != aReq.headers.end() )
                reqSid = sidIt->second;

            bool matches = false;

            {
                std::lock_guard<std::mutex> lk( mu );
                matches = !sessionId.empty() && reqSid == sessionId;
            }

            if( !matches )
            {
                sendHttpResponse( aSock, 404, "Session not found", "text/plain" );
                return false;
            }

            auto item = std::make_shared<WorkItem>();
            item->kind = WorkItem::DELETE_SESSION;
            item->reqSessionId = reqSid;

            if( !queueAndWait( item ) )
            {
                sendHttpResponse( aSock, 503, "Service unavailable", "text/plain" );
                return false;
            }

            sendHttpResponse( aSock, item->httpStatus, item->responseBody, item->responseContentType );
            return false;
        }

        // Check 6: any method other than POST -> 405.
        if( aReq.method != "POST" )
        {
            sendHttpResponse( aSock, 405, "Method not allowed", "text/plain", "Allow: POST, DELETE\r\n" );
            return false;
        }

        // Check 7: MCP-Protocol-Version header (if present) must be a supported version.
        auto protoIt = aReq.headers.find( "mcp-protocol-version" );

        if( protoIt != aReq.headers.end() && !supportedProtocolVersion( protoIt->second ) )
        {
            sendHttpResponse( aSock, 400, "Unsupported MCP-Protocol-Version", "text/plain" );
            return false;
        }

        // Check 8: Content-Type must be application/json.
        auto ctIt = aReq.headers.find( "content-type" );

        if( ctIt == aReq.headers.end() || !isJsonContentType( ctIt->second ) )
        {
            sendHttpResponse( aSock, 415, "Unsupported Media Type", "text/plain" );
            return false;
        }

        // Body framing: chunked or missing Content-Length -> 411; larger than maxBody -> 413.
        if( aReq.isChunked || !aReq.hasContentLength )
        {
            sendHttpResponse( aSock, 411, "Length Required", "text/plain" );
            return false;
        }

        if( aReq.badContentLength )
        {
            sendHttpResponse( aSock, 400, "Invalid Content-Length", "text/plain" );
            return false;
        }

        size_t contentLength = 0;
        int    clRes = parseContentLength( aReq.contentLengthStr, contentLength );

        if( clRes == 0 )
        {
            sendHttpResponse( aSock, 400, "Invalid Content-Length", "text/plain" );
            return false;
        }

        size_t maxBody = 0;

        {
            std::lock_guard<std::mutex> lk( mu );
            maxBody = options.maxBody;
        }

        if( clRes < 0 || contentLength > maxBody )
        {
            sendHttpResponse( aSock, 413, "Payload too large", "text/plain" );
            return false;
        }

        // Read the exact request body.
        std::string body = aInitialBody;

        if( body.size() > contentLength )
            body.resize( contentLength );

        body.reserve( contentLength );
        char buf[4096];

        while( body.size() < contentLength )
        {
            size_t want = std::min( sizeof( buf ), contentLength - body.size() );
            int    n = recvChunk( aWorker, aSock, buf, want );

            if( n <= 0 )
            {
                sendHttpResponse( aSock, 400, "Incomplete request body", "text/plain" );
                return false;
            }

            body.append( buf, (size_t) n );
        }

        // Inspect JSON only to check if this is an "initialize" request.
        bool isInit = bodyIsInitialize( body );

        if( !isInit )
        {
            auto sidIt = aReq.headers.find( "mcp-session-id" );

            if( sidIt == aReq.headers.end() || sidIt->second.empty() )
            {
                sendHttpResponse( aSock, 400, "Missing Mcp-Session-Id", "text/plain" );
                return false;
            }

            bool validSession = false;

            {
                std::lock_guard<std::mutex> lk( mu );
                validSession = !sessionId.empty() && sidIt->second == sessionId;
            }

            if( !validSession )
            {
                sendHttpResponse( aSock, 404, "Session not found", "text/plain" );
                return false;
            }
        }

        auto item = std::make_shared<WorkItem>();
        item->kind = WorkItem::POST_RPC;
        item->body = std::move( body );
        item->isInitialize = isInit;

        if( !queueAndWait( item ) )
        {
            sendHttpResponse( aSock, 503, "Service unavailable", "text/plain" );
            return false;
        }

        std::string extra;

        if( !item->responseSessionId.empty() )
            extra = "Mcp-Session-Id: " + item->responseSessionId + "\r\n";

        sendHttpResponse( aSock, item->httpStatus, item->responseBody, item->responseContentType, extra );
        return false;
    }

    /// Queue a WorkItem for Pump(), wake the host, and wait for its reply or askTimeout cancel.
    bool queueAndWait( const std::shared_ptr<WorkItem>& aItem )
    {
        int askTimeout = 120;

        {
            std::lock_guard<std::mutex> lk( mu );

            if( stopRequested || !running )
                return false;

            askTimeout = options.askTimeout > 0 ? options.askTimeout : 120;
            workQueue.push_back( aItem );
        }

        callWake();

        auto                         deadline = std::chrono::steady_clock::now() + std::chrono::seconds( askTimeout );
        std::unique_lock<std::mutex> lk( mu );

        if( cv.wait_until( lk, deadline, [&]() { return aItem->done; } ) )
            return true;

        // Timed out: if Pump() already handed this to McpServer and received a ticket, request Cancel().
        if( aItem->waitingTicket )
        {
            cancelQueue.push_back( aItem->ticket );
            lk.unlock();
            callWake();
            lk.lock();

            auto cancelDeadline = std::chrono::steady_clock::now() + std::chrono::seconds( 5 );

            if( cv.wait_until( lk, cancelDeadline, [&]() { return aItem->done; } ) )
                return true;

            aItem->httpStatus = 504;
            aItem->responseBody = "Gateway timeout";
            aItem->responseContentType = "text/plain";
            aItem->done = true;
            return true;
        }

        // Pump() never ran this item in time: mark it done so Pump() skips it.
        aItem->httpStatus = 504;
        aItem->responseBody = "Gateway timeout";
        aItem->responseContentType = "text/plain";
        aItem->done = true;
        return true;
    }

    /// Fill a WorkItem from a JSON-RPC reply string and create a new session on initialize result.
    void finishRpcItemLocked( const std::shared_ptr<WorkItem>& aItem, const std::string& aReply )
    {
        if( aItem->done )
            return;

        if( aReply.empty() )
        {
            aItem->httpStatus = 202;
            aItem->responseBody.clear();
            aItem->responseContentType.clear();
        }
        else
        {
            aItem->httpStatus = 200;
            aItem->responseBody = aReply;
            aItem->responseContentType = "application/json";

            if( aItem->isInitialize && replyHasResult( aReply ) )
            {
                std::string sid = newSessionId();
                sessionId = sid;
                aItem->responseSessionId = sid;
            }
        }

        aItem->done = true;
        cv.notify_all();
    }
};


McpHttpDoor::McpHttpDoor( McpServer& aServer, std::function<void()> aWake ) :
        m_impl( std::make_unique<Impl>( aServer, std::move( aWake ) ) )
{
}


McpHttpDoor::~McpHttpDoor()
{
    Stop();
}


bool McpHttpDoor::Start( const McpHttpOptions& aOptions, std::string& aError )
{
    aError.clear();
    Stop();

    if( !ensureSocketsReady( aError ) )
        return false;

    sockaddr_in bindAddr {};

    if( !resolveBindAddress( aOptions.host, aOptions.port, bindAddr, aError ) )
        return false;

    SocketHandle sock = ::socket( AF_INET, SOCK_STREAM, 0 );

    if( sock == INVALID_SOCK )
    {
        aError = "Cannot create socket: " + lastSocketError();
        return false;
    }

#ifndef _WIN32
    int one = 1;
    setsockopt( sock, SOL_SOCKET, SO_REUSEADDR, &one, sizeof( one ) );
#ifdef SO_NOSIGPIPE
    setsockopt( sock, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof( one ) );
#endif
#endif

    if( ::bind( sock, reinterpret_cast<const sockaddr*>( &bindAddr ), sizeof( bindAddr ) ) != 0 )
    {
        aError = "Cannot bind " + aOptions.host + ":" + std::to_string( aOptions.port ) + ": " + lastSocketError();
        closeSocket( sock );
        return false;
    }

    if( ::listen( sock, 16 ) != 0 )
    {
        aError = "Cannot listen on socket: " + lastSocketError();
        closeSocket( sock );
        return false;
    }

    sockaddr_in boundAddr {};
    socklen_t   boundLen = sizeof( boundAddr );

    if( ::getsockname( sock, reinterpret_cast<sockaddr*>( &boundAddr ), &boundLen ) != 0 )
    {
        aError = "Cannot read bound port: " + lastSocketError();
        closeSocket( sock );
        return false;
    }

    int boundPort = (int) ntohs( boundAddr.sin_port );

#ifndef _WIN32
    if( ::pipe( m_impl->wakePipe ) == 0 )
    {
        fcntl( m_impl->wakePipe[0], F_SETFL, O_NONBLOCK );
        fcntl( m_impl->wakePipe[1], F_SETFL, O_NONBLOCK );
    }
#endif

    McpHttpOptions opts = aOptions;

    if( opts.code.empty() )
        opts.code = McpNewPairingCode();

    {
        std::lock_guard<std::mutex> lk( m_impl->mu );
        m_impl->options = opts;
        m_impl->expectedCodeNorm = normalizeCode( opts.code );
        m_impl->running = true;
        m_impl->locked = false;
        m_impl->stopRequested = false;
        m_impl->acceptClosed = false;
        m_impl->port = boundPort;
        m_impl->failures = 0;
        m_impl->activeConnections = 0;
        m_impl->sessionId.clear();
        m_impl->disconnectPending = false;
        m_impl->workQueue.clear();
        m_impl->cancelQueue.clear();
        m_impl->waitingTickets.clear();
        m_impl->listenSock = sock;
    }

    m_impl->acceptThread = std::thread( [this]() { m_impl->acceptLoop(); } );
    return true;
}


void McpHttpDoor::Stop()
{
    std::thread                          acceptToJoin;
    std::vector<std::unique_ptr<Impl::Worker>> workersToJoin;
    bool                                 needServerCleanup = false;

    {
        std::lock_guard<std::mutex> lk( m_impl->mu );
        needServerCleanup = m_impl->running || m_impl->acceptThread.joinable() || !m_impl->workers.empty()
                            || !m_impl->waitingTickets.empty() || !m_impl->sessionId.empty()
                            || m_impl->disconnectPending;

        m_impl->stopRequested = true;
        m_impl->running = false;
        m_impl->port = 0;
        m_impl->signalAcceptLocked();
        m_impl->abortWaitingItemsLocked();

        for( auto& w : m_impl->workers )
        {
            if( w->sock != INVALID_SOCK && w->inRecv )
            {
#ifdef _WIN32
                ::shutdown( w->sock, SD_RECEIVE );
#else
                ::shutdown( w->sock, SHUT_RD );
#endif
            }
        }

        acceptToJoin = std::move( m_impl->acceptThread );
    }

    if( acceptToJoin.joinable() )
        acceptToJoin.join();

    {
        std::lock_guard<std::mutex> lk( m_impl->mu );
        workersToJoin = std::move( m_impl->workers );
        m_impl->workers.clear();
    }

    for( auto& w : workersToJoin )
    {
        if( w->thread.joinable() )
            w->thread.join();
    }

    m_impl->closeWakePipe();

    std::vector<int> ticketsToCancel;

    {
        std::lock_guard<std::mutex> lk( m_impl->mu );

        for( const auto& kv : m_impl->waitingTickets )
            ticketsToCancel.push_back( kv.first );

        m_impl->waitingTickets.clear();
        m_impl->workQueue.clear();
        m_impl->cancelQueue.clear();
        m_impl->sessionId.clear();
        m_impl->disconnectPending = false;
        m_impl->activeConnections = 0;
    }

    for( int ticket : ticketsToCancel )
        (void) m_impl->server.Cancel( ticket );

    if( needServerCleanup || m_impl->server.Connected() )
        m_impl->server.Disconnect();
}


bool McpHttpDoor::Running() const
{
    std::lock_guard<std::mutex> lk( m_impl->mu );
    return m_impl->running;
}


bool McpHttpDoor::Locked() const
{
    std::lock_guard<std::mutex> lk( m_impl->mu );
    return m_impl->locked;
}


int McpHttpDoor::Port() const
{
    std::lock_guard<std::mutex> lk( m_impl->mu );
    return m_impl->port;
}


std::string McpHttpDoor::Code() const
{
    std::lock_guard<std::mutex> lk( m_impl->mu );
    return m_impl->options.code;
}


int McpHttpDoor::Pump()
{
    int processed = 0;

    for( ;; )
    {
        // 1. Handle pending cancel requests first.
        int  cancelTicket = 0;
        bool hasCancel = false;

        {
            std::lock_guard<std::mutex> lk( m_impl->mu );

            if( !m_impl->cancelQueue.empty() )
            {
                cancelTicket = m_impl->cancelQueue.front();
                m_impl->cancelQueue.pop_front();
                hasCancel = true;
            }
        }

        if( hasCancel )
        {
            std::string reply = m_impl->server.Cancel( cancelTicket );

            {
                std::lock_guard<std::mutex> lk( m_impl->mu );
                auto                        it = m_impl->waitingTickets.find( cancelTicket );

                if( it != m_impl->waitingTickets.end() )
                {
                    auto item = std::move( it->second );
                    m_impl->waitingTickets.erase( it );

                    if( !item->done )
                    {
                        if( reply.empty() )
                        {
                            item->httpStatus = 504;
                            item->responseBody = "Gateway timeout";
                            item->responseContentType = "text/plain";
                        }
                        else
                        {
                            item->httpStatus = 200;
                            item->responseBody = reply;
                            item->responseContentType = "application/json";
                        }

                        item->done = true;
                        m_impl->cv.notify_all();
                    }
                }
            }

            ++processed;
            continue;
        }

        // 2. Handle a pending self-lock disconnect.
        bool doDisconnect = false;

        {
            std::lock_guard<std::mutex> lk( m_impl->mu );

            if( m_impl->disconnectPending )
            {
                m_impl->disconnectPending = false;
                doDisconnect = true;
                m_impl->waitingTickets.clear();
            }
        }

        if( doDisconnect )
        {
            m_impl->server.Disconnect();
            ++processed;
            continue;
        }

        // 3. Handle the next queued HTTP request.
        std::shared_ptr<Impl::WorkItem> item;

        {
            std::lock_guard<std::mutex> lk( m_impl->mu );

            while( !m_impl->workQueue.empty() )
            {
                auto front = std::move( m_impl->workQueue.front() );
                m_impl->workQueue.pop_front();

                if( !front->done )
                {
                    item = std::move( front );
                    break;
                }
            }
        }

        if( !item )
            break;

        if( item->kind == Impl::WorkItem::DELETE_SESSION )
        {
            bool ended = false;

            {
                std::lock_guard<std::mutex> lk( m_impl->mu );

                if( !m_impl->sessionId.empty() && item->reqSessionId == m_impl->sessionId )
                {
                    m_impl->sessionId.clear();
                    ended = true;

                    for( auto& kv : m_impl->waitingTickets )
                    {
                        if( !kv.second->done )
                        {
                            kv.second->httpStatus = 503;
                            kv.second->responseBody = "Session ended";
                            kv.second->responseContentType = "text/plain";
                            kv.second->done = true;
                        }
                    }

                    m_impl->waitingTickets.clear();
                }
            }

            if( ended )
                m_impl->server.Disconnect();

            {
                std::lock_guard<std::mutex> lk( m_impl->mu );

                if( !item->done )
                {
                    item->httpStatus = ended ? 200 : 404;
                    item->responseBody.clear();
                    item->responseContentType.clear();
                    item->done = true;
                    m_impl->cv.notify_all();
                }
            }

            ++processed;
            continue;
        }

        std::string reply;
        int         ticket = 0;
        bool        ready = m_impl->server.Handle( item->body, reply, ticket );
        bool        cancelLate = false;

        {
            std::lock_guard<std::mutex> lk( m_impl->mu );

            if( ready )
            {
                m_impl->finishRpcItemLocked( item, reply );
            }
            else if( !item->done )
            {
                item->waitingTicket = true;
                item->ticket = ticket;
                m_impl->waitingTickets[ticket] = item;
            }
            else
            {
                cancelLate = true;
            }
        }

        if( cancelLate )
            (void) m_impl->server.Cancel( ticket );

        ++processed;
    }

    return processed;
}


void McpHttpDoor::Answer( int aTicket, bool aYes )
{
    std::string reply = m_impl->server.Answer( aTicket, aYes );

    std::lock_guard<std::mutex> lk( m_impl->mu );
    auto                        it = m_impl->waitingTickets.find( aTicket );

    if( it == m_impl->waitingTickets.end() )
        return;

    auto item = std::move( it->second );
    m_impl->waitingTickets.erase( it );
    m_impl->finishRpcItemLocked( item, reply );
}


std::string McpNewPairingCode()
{
    static const char                     alphabet[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
    std::random_device                    rd;
    std::uniform_int_distribution<size_t> dist( 0, 31 );
    std::string                           out;
    out.reserve( 14 );

    for( int i = 0; i < 12; ++i )
    {
        if( i == 4 || i == 8 )
            out.push_back( '-' );

        out.push_back( alphabet[dist( rd )] );
    }

    return out;
}


std::vector<std::string> McpLocalAddresses()
{
    std::vector<std::string> addrs;

    auto addUnique = [&]( const std::string& aIp )
    {
        if( aIp.empty() )
            return;

        if( std::find( addrs.begin(), addrs.end(), aIp ) == addrs.end() )
            addrs.push_back( aIp );
    };

#ifdef _WIN32
    std::string err;

    if( !ensureSocketsReady( err ) )
        return addrs;

    char host[256] = { 0 };

    if( ::gethostname( host, sizeof( host ) - 1 ) != 0 )
        return addrs;

    addrinfo hints {};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* res = nullptr;

    if( ::getaddrinfo( host, nullptr, &hints, &res ) != 0 || !res )
        return addrs;

    for( addrinfo* p = res; p; p = p->ai_next )
    {
        if( p->ai_family != AF_INET || !p->ai_addr )
            continue;

        const sockaddr_in* sin = reinterpret_cast<const sockaddr_in*>( p->ai_addr );
        uint32_t           ip = ntohl( sin->sin_addr.s_addr );

        if( ip == 0 || ( ip >> 24 ) == 127 )
            continue;

        char buf[INET_ADDRSTRLEN] = { 0 };

        if( inet_ntop( AF_INET, &sin->sin_addr, buf, sizeof( buf ) ) )
            addUnique( buf );
    }

    freeaddrinfo( res );
#else
    struct ifaddrs* ifa = nullptr;

    if( ::getifaddrs( &ifa ) != 0 || !ifa )
        return addrs;

    for( struct ifaddrs* p = ifa; p; p = p->ifa_next )
    {
        if( !p->ifa_addr || p->ifa_addr->sa_family != AF_INET )
            continue;

        if( !( p->ifa_flags & IFF_UP ) || ( p->ifa_flags & IFF_LOOPBACK ) )
            continue;

        const sockaddr_in* sin = reinterpret_cast<const sockaddr_in*>( p->ifa_addr );
        uint32_t           ip = ntohl( sin->sin_addr.s_addr );

        if( ip == 0 || ( ip >> 24 ) == 127 )
            continue;

        char buf[INET_ADDRSTRLEN] = { 0 };

        if( inet_ntop( AF_INET, &sin->sin_addr, buf, sizeof( buf ) ) )
            addUnique( buf );
    }

    ::freeifaddrs( ifa );
#endif

    return addrs;
}

} // namespace kp
