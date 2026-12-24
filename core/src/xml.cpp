/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */
#include "xml.h"

#include "i18n.h"
#include "sexpr.h"

#include <algorithm>
#include <cstring>

namespace kp
{

const std::string* XmlNode::Attr( const char* aName ) const
{
    for( const auto& a : attrs )
    {
        if( a.first == aName )
            return &a.second;
    }

    return nullptr;
}


std::string XmlNode::Get( const char* aName, const std::string& aDefault ) const
{
    const std::string* v = Attr( aName );
    return v ? *v : aDefault;
}


const XmlNode* XmlNode::Child( const char* aName ) const
{
    for( const XmlNode& c : children )
    {
        if( c.name == aName )
            return &c;
    }

    return nullptr;
}


const XmlNode* XmlNode::Path( const char* aPath ) const
{
    const XmlNode* n = this;
    const char*    p = aPath;

    while( n && *p )
    {
        const char* slash = std::strchr( p, '/' );
        std::string part = slash ? std::string( p, (size_t) ( slash - p ) ) : std::string( p );
        n = n->Child( part.c_str() );
        p = slash ? slash + 1 : p + part.size();
    }

    return n;
}


namespace
{

void appendUtf8( std::string& aOut, unsigned long aCode )
{
    if( aCode < 0x80 )
    {
        aOut += (char) aCode;
    }
    else if( aCode < 0x800 )
    {
        aOut += (char) ( 0xC0 | ( aCode >> 6 ) );
        aOut += (char) ( 0x80 | ( aCode & 0x3F ) );
    }
    else if( aCode < 0x10000 )
    {
        aOut += (char) ( 0xE0 | ( aCode >> 12 ) );
        aOut += (char) ( 0x80 | ( ( aCode >> 6 ) & 0x3F ) );
        aOut += (char) ( 0x80 | ( aCode & 0x3F ) );
    }
    else if( aCode < 0x110000 )
    {
        aOut += (char) ( 0xF0 | ( aCode >> 18 ) );
        aOut += (char) ( 0x80 | ( ( aCode >> 12 ) & 0x3F ) );
        aOut += (char) ( 0x80 | ( ( aCode >> 6 ) & 0x3F ) );
        aOut += (char) ( 0x80 | ( aCode & 0x3F ) );
    }
}


/// Character data with entities resolved; an unknown entity is kept as written.
void decodeInto( std::string& aOut, const char* aBegin, const char* aEnd )
{
    for( const char* p = aBegin; p < aEnd; ++p )
    {
        if( *p != '&' )
        {
            aOut += *p;
            continue;
        }

        const char* semi = p + 1;

        while( semi < aEnd && semi - p < 12 && *semi != ';' )
            ++semi;

        if( semi >= aEnd || *semi != ';' )
        {
            aOut += *p;
            continue;
        }

        std::string ent( p + 1, (size_t) ( semi - p - 1 ) );

        if( ent == "lt" )
            aOut += '<';
        else if( ent == "gt" )
            aOut += '>';
        else if( ent == "amp" )
            aOut += '&';
        else if( ent == "quot" )
            aOut += '"';
        else if( ent == "apos" )
            aOut += '\'';
        else if( ent.size() > 1 && ent[0] == '#' )
        {
            bool          hex = ent[1] == 'x' || ent[1] == 'X';
            unsigned long code = 0;
            bool          ok = ent.size() > ( hex ? 2u : 1u );

            for( size_t i = hex ? 2 : 1; ok && i < ent.size(); ++i )
            {
                char c = ent[i];
                int  d = c >= '0' && c <= '9'             ? c - '0'
                         : hex && c >= 'a' && c <= 'f' ? c - 'a' + 10
                         : hex && c >= 'A' && c <= 'F' ? c - 'A' + 10
                                                       : -1;

                if( d < 0 || code > 0x10FFFF )
                    ok = false;
                else
                    code = code * ( hex ? 16 : 10 ) + (unsigned long) d;
            }

            if( !ok )
            {
                aOut.append( p, (size_t) ( semi - p + 1 ) );
            }
            else
            {
                appendUtf8( aOut, code );
            }
        }
        else
        {
            aOut.append( p, (size_t) ( semi - p + 1 ) );
        }

        p = semi;
    }
}


bool isNameChar( char c )
{
    return !( c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '/' || c == '>' || c == '='
              || c == '<' || c == '"' || c == '\'' || c == 0 );
}


bool isSpace( char c )
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}


class XmlReader
{
public:
    XmlReader( const char* aData, size_t aLen ) :
            m_begin( aData ),
            m_p( aData ),
            m_end( aData + aLen )
    {
    }

    XmlNode Parse();

private:
    [[noreturn]] void fail( const char* aWhat ) const
    {
        throw ParseError( TrF( "XML: {0} at line {1}", { aWhat, std::to_string( m_line ) } ),
                          (size_t) ( m_p - m_begin ) );
    }

    bool startsWith( const char* aStr ) const
    {
        size_t n = std::strlen( aStr );
        return (size_t) ( m_end - m_p ) >= n && std::memcmp( m_p, aStr, n ) == 0;
    }

    /// Advance past aStr (which must come later), counting lines.
    void skipPast( const char* aStr )
    {
        size_t n = std::strlen( aStr );

        while( m_p < m_end )
        {
            if( (size_t) ( m_end - m_p ) >= n && std::memcmp( m_p, aStr, n ) == 0 )
            {
                m_p += n;
                return;
            }

            if( *m_p == '\n' )
                ++m_line;

            ++m_p;
        }

        fail( "unterminated markup" );
    }

    void skipSpace()
    {
        while( m_p < m_end && isSpace( *m_p ) )
        {
            if( *m_p == '\n' )
                ++m_line;

            ++m_p;
        }
    }

    std::string name()
    {
        const char* s = m_p;

        while( m_p < m_end && isNameChar( *m_p ) )
            ++m_p;

        if( m_p == s )
            fail( "a name was expected" );

        return std::string( s, (size_t) ( m_p - s ) );
    }

    void skipDoctype();
    void openTag( std::vector<XmlNode*>& aStack, XmlNode& aRoot, bool& aHaveRoot );

    const char* m_begin;
    const char* m_p;
    const char* m_end;
    int         m_line = 1;
};


void XmlReader::skipDoctype()
{
    // <!DOCTYPE name SYSTEM "x" [ internal subset ]>
    int depth = 0;

    while( m_p < m_end )
    {
        char c = *m_p++;

        if( c == '\n' )
            ++m_line;
        else if( c == '[' )
            ++depth;
        else if( c == ']' )
            --depth;
        else if( c == '"' || c == '\'' )
        {
            while( m_p < m_end && *m_p != c )
            {
                if( *m_p == '\n' )
                    ++m_line;

                ++m_p;
            }

            if( m_p < m_end )
                ++m_p;
        }
        else if( c == '>' && depth <= 0 )
            return;
    }

    fail( "unterminated DOCTYPE" );
}


void XmlReader::openTag( std::vector<XmlNode*>& aStack, XmlNode& aRoot, bool& aHaveRoot )
{
    ++m_p; // '<'

    XmlNode node;
    node.line = m_line;
    node.name = name();

    for( ;; )
    {
        skipSpace();

        if( m_p >= m_end )
            fail( "unterminated tag" );

        if( *m_p == '>' || *m_p == '/' )
            break;

        std::string key = name();
        skipSpace();

        if( m_p >= m_end || *m_p != '=' )
            fail( "'=' expected after an attribute name" );

        ++m_p;
        skipSpace();

        if( m_p >= m_end || ( *m_p != '"' && *m_p != '\'' ) )
            fail( "a quoted attribute value was expected" );

        char        q = *m_p++;
        const char* s = m_p;

        while( m_p < m_end && *m_p != q )
        {
            if( *m_p == '\n' )
                ++m_line;

            ++m_p;
        }

        if( m_p >= m_end )
            fail( "unterminated attribute value" );

        std::string value;
        decodeInto( value, s, m_p );
        ++m_p;
        node.attrs.emplace_back( std::move( key ), std::move( value ) );
    }

    bool selfClosing = *m_p == '/';

    if( selfClosing )
    {
        ++m_p;

        if( m_p >= m_end || *m_p != '>' )
            fail( "'>' expected" );
    }

    ++m_p; // '>'

    XmlNode* placed;

    if( aStack.empty() )
    {
        if( aHaveRoot )
            fail( "more than one root element" );

        aRoot = std::move( node );
        aHaveRoot = true;
        placed = &aRoot;
    }
    else
    {
        aStack.back()->children.push_back( std::move( node ) );
        placed = &aStack.back()->children.back();
    }

    if( !selfClosing )
        aStack.push_back( placed );

    if( aStack.size() > MAX_NESTING )
        fail( "too many elements inside each other" );
}


XmlNode XmlReader::Parse()
{
    XmlNode               root;
    bool                  haveRoot = false;
    std::vector<XmlNode*> stack;

    if( startsWith( "\xEF\xBB\xBF" ) )
        m_p += 3;

    while( m_p < m_end )
    {
        if( *m_p != '<' )
        {
            const char* s = m_p;

            while( m_p < m_end && *m_p != '<' )
            {
                if( *m_p == '\n' )
                    ++m_line;

                ++m_p;
            }

            if( !stack.empty() )
                decodeInto( stack.back()->text, s, m_p );

            continue;
        }

        if( startsWith( "<!--" ) )
        {
            skipPast( "-->" );
        }
        else if( startsWith( "<![CDATA[" ) )
        {
            m_p += 9;
            const char* s = m_p;
            skipPast( "]]>" );

            if( !stack.empty() )
                stack.back()->text.append( s, (size_t) ( m_p - 3 - s ) );
        }
        else if( startsWith( "<!" ) )
        {
            m_p += 2;
            skipDoctype();
        }
        else if( startsWith( "<?" ) )
        {
            skipPast( "?>" );
        }
        else if( startsWith( "</" ) )
        {
            m_p += 2;
            std::string n = name();
            skipSpace();

            if( m_p >= m_end || *m_p != '>' )
                fail( "'>' expected" );

            ++m_p;

            if( stack.empty() || stack.back()->name != n )
                fail( "mismatched end tag" );

            stack.pop_back();
        }
        else
        {
            openTag( stack, root, haveRoot );
        }
    }

    if( !stack.empty() )
        fail( "the document ends inside an element" );

    if( !haveRoot )
        fail( "no root element" );

    return root;
}

} // anonymous namespace


XmlNode ParseXml( const char* aData, size_t aLen )
{
    XmlReader reader( aData, aLen );
    return reader.Parse();
}


std::string XmlRootName( const char* aData, size_t aLen )
{
    if( !aData )
        return std::string();

    const char* p = aData;
    const char* end = aData + std::min<size_t>( aLen, 8192 );

    if( end - p >= 3 && std::memcmp( p, "\xEF\xBB\xBF", 3 ) == 0 )
        p += 3;

    while( p < end )
    {
        while( p < end && isSpace( *p ) )
            ++p;

        if( p >= end || *p != '<' )
            return std::string();

        if( end - p >= 4 && std::memcmp( p, "<!--", 4 ) == 0 )
        {
            const char* q = p + 4;

            while( q + 2 < end && !( q[0] == '-' && q[1] == '-' && q[2] == '>' ) )
                ++q;

            if( q + 2 >= end )
                return std::string();

            p = q + 3;
        }
        else if( end - p >= 2 && ( p[1] == '?' || p[1] == '!' ) )
        {
            // declaration or DOCTYPE (an internal subset with '>' inside is not expected here)
            int depth = 0;
            ++p;

            while( p < end && !( *p == '>' && depth <= 0 ) )
            {
                if( *p == '[' )
                    ++depth;
                else if( *p == ']' )
                    --depth;

                ++p;
            }

            if( p >= end )
                return std::string();

            ++p;
        }
        else
        {
            const char* s = ++p;

            while( p < end && isNameChar( *p ) )
                ++p;

            return std::string( s, (size_t) ( p - s ) );
        }
    }

    return std::string();
}

} // namespace kp
