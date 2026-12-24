/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Minimal, allocation-light S-expression reader for KiCad files.
 *
 * The reader works on an in-memory buffer and builds one top-level element at a time into a
 * reusable node pool, so very large boards (tens of MB) can be read with bounded memory.
 */
#ifndef NETLOOM_SEXPR_H
#define NETLOOM_SEXPR_H

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace kp
{

class ParseError : public std::runtime_error
{
public:
    ParseError( const std::string& aMsg, size_t aOffset ) :
            std::runtime_error( aMsg ),
            offset( aOffset )
    {
    }

    size_t offset;
};

static constexpr uint32_t NIL = 0xFFFFFFFFu;

struct SNode
{
    enum : uint8_t
    {
        LIST,
        ATOM,   ///< unquoted symbol or number
        STRING  ///< quoted string
    };

    uint8_t     type = ATOM;
    uint32_t    first = NIL;  ///< first child (lists only)
    uint32_t    next = NIL;   ///< next sibling
    uint32_t    count = 0;    ///< number of children (lists only)
    const char* text = nullptr;
    uint32_t    len = 0;
    uint32_t    begin = 0; ///< byte offset of the node in the parsed buffer ('(' for lists)
    uint32_t    end = 0;   ///< one past the last byte (after ')' for lists)
};

class SPool
{
public:
    void clear()
    {
        nodes.clear();
        strings.clear();
    }

    std::vector<SNode>      nodes;
    std::deque<std::string> strings; ///< storage for unescaped strings
};

constexpr double MAX_NUMBER = 2e9;   ///< the largest number used from a file, a larger one becomes this
constexpr double MAX_LENGTH = 22000; ///< mm; KiCad's own largest coordinate on a sheet is 21474.8
constexpr size_t MAX_NESTING = 200;  ///< lists in lists; real files have about fifteen

/// A number from a damaged file is used as if it were a sensible one.
inline double LimitNumber( double aValue, double aLimit = MAX_NUMBER )
{
    return std::isnan( aValue ) ? 0.0 : std::clamp( aValue, -aLimit, aLimit );
}

/// Parse a decimal number without locale dependence. Returns aDefault on failure.
double ParseNumber( std::string_view aText, double aDefault = 0.0, bool* aOk = nullptr );

/// Lightweight handle to a node in a pool.
class N
{
public:
    N() = default;
    N( const SPool* aPool, uint32_t aIndex ) :
            m_pool( aPool ),
            m_idx( aIndex )
    {
    }

    bool valid() const { return m_pool && m_idx != NIL; }
    explicit operator bool() const { return valid(); }

    bool isList() const { return valid() && node().type == SNode::LIST; }
    bool isAtom() const { return valid() && node().type != SNode::LIST; }
    bool isString() const { return valid() && node().type == SNode::STRING; }

    /// Text of an atom (empty for lists).
    std::string_view text() const
    {
        if( !isAtom() )
            return {};

        return std::string_view( node().text, node().len );
    }

    /// For a list: the text of its first child when it is an atom (the "keyword").
    std::string_view head() const
    {
        if( !isList() )
            return {};

        return first().text();
    }

    uint32_t size() const { return isList() ? node().count : 0; }

    /// Byte range of this node in the buffer it was parsed from.
    uint32_t begin() const { return valid() ? node().begin : 0; }
    uint32_t end() const { return valid() ? node().end : 0; }

    N first() const { return isList() ? N( m_pool, node().first ) : N(); }
    N next() const { return valid() ? N( m_pool, node().next ) : N(); }

    /// k-th child (0 = keyword).
    N child( uint32_t k ) const
    {
        N c = first();

        while( c && k-- )
            c = c.next();

        return c;
    }

    /// k-th argument after the keyword.
    N arg( uint32_t k ) const { return child( k + 1 ); }

    /// A size, a place or a factor, never beyond MAX_LENGTH. Counts and codes: integer().
    double num( uint32_t k, double aDefault = 0.0 ) const
    {
        return LimitNumber( value( k, aDefault ), MAX_LENGTH );
    }

    int integer( uint32_t k, int aDefault = 0 ) const { return (int) LimitNumber( value( k, aDefault ) ); }

    /// The atom itself as a number, 0 when it is none.
    double number() const { return LimitNumber( ParseNumber( text() ), MAX_LENGTH ); }

    bool isNumber() const
    {
        if( !isAtom() || isString() )
            return false;

        bool ok = false;
        ParseNumber( text(), 0.0, &ok );
        return ok;
    }

    std::string_view str( uint32_t k ) const { return arg( k ).text(); }

    /// First child list whose keyword is aKey.
    N find( std::string_view aKey ) const
    {
        for( N c = first(); c; c = c.next() )
        {
            if( c.isList() && c.head() == aKey )
                return c;
        }

        return N();
    }

    /// True if a bare atom aFlag appears among the children (e.g. "hide", "mirror").
    bool hasAtom( std::string_view aFlag ) const
    {
        for( N c = first(); c; c = c.next() )
        {
            if( c.isAtom() && !c.isString() && c.text() == aFlag )
                return true;
        }

        return false;
    }

    /**
     * KiCad booleans appear as "(key yes)", "(key no)", "(key)" or a bare "key" atom.
     * Returns aDefault when the key is absent.
     */
    bool flag( std::string_view aKey, bool aDefault = false ) const
    {
        for( N c = first(); c; c = c.next() )
        {
            if( c.isAtom() && !c.isString() && c.text() == aKey )
                return true;

            if( c.isList() && c.head() == aKey )
            {
                N v = c.arg( 0 );

                if( !v )
                    return true;

                std::string_view t = v.text();
                return !( t == "no" || t == "false" || t == "0" );
            }
        }

        return aDefault;
    }

    template <typename F>
    void each( std::string_view aKey, F&& aFunc ) const
    {
        for( N c = first(); c; c = c.next() )
        {
            if( c.isList() && c.head() == aKey )
                aFunc( c );
        }
    }

private:
    double value( uint32_t k, double aDefault ) const
    {
        N a = arg( k );

        if( !a.isAtom() )
            return aDefault;

        bool   ok = false;
        double v = ParseNumber( a.text(), aDefault, &ok );
        return ok ? v : aDefault;
    }

    const SNode& node() const { return m_pool->nodes[m_idx]; }

    const SPool* m_pool = nullptr;
    uint32_t     m_idx = NIL;
};

/**
 * Streaming reader. Usage:
 *   SReader r( data, len );
 *   std::string_view root = r.OpenRoot();       // e.g. "kicad_pcb"
 *   SPool pool;
 *   while( N item = r.NextTopLevel( pool ) ) { ... }
 */
class SReader
{
public:
    SReader( const char* aData, size_t aLen ) :
            m_begin( aData ),
            m_p( aData ),
            m_end( aData + aLen )
    {
    }

    /// Consume "(keyword" of the root list and return the keyword.
    std::string_view OpenRoot();

    /// Parse the next child of the root into aPool (cleared first). Invalid N at end.
    N NextTopLevel( SPool& aPool );

    /// Parse a complete standalone expression (whole buffer) into aPool.
    N ParseAll( SPool& aPool );

    /**
     * Find the next child of the root without building a tree. Returns false at the end.
     * aStart/aEnd receive the byte range of the child list.
     */
    bool SkipTopLevel( size_t& aStart, size_t& aEnd );

    size_t Offset() const { return (size_t) ( m_p - m_begin ); }
    size_t Length() const { return (size_t) ( m_end - m_begin ); }

private:
    void     skipSpace();
    uint32_t parseExpr( SPool& aPool );
    uint32_t parseAtom( SPool& aPool );
    [[noreturn]] void fail( const char* aMsg ) const;

    const char* m_begin;
    const char* m_p;
    const char* m_end;
};

} // namespace kp

#endif
