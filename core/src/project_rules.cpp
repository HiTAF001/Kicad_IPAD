/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * In-place editor for KiCad project design rules and net classes (.kicad_pro).
 */
#include "project_rules.h"
#include "i18n.h"
#include "sexpr.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <utility>

namespace kp
{

namespace
{

constexpr double kMaxSizeMm = 1000.0;
constexpr double kEqTol = 1e-9;

double quietNaN()
{
    return std::numeric_limits<double>::quiet_NaN();
}


struct KeySpec
{
    const char* name;
    bool        isInt;
};

// Keys in board.design_settings.rules (alphabetical).
const KeySpec kRuleKeys[] = {
    { "min_clearance", false },
    { "min_connection", false },
    { "min_copper_edge_clearance", false },
    { "min_groove_width", false },
    { "min_hole_clearance", false },
    { "min_hole_to_hole", false },
    { "min_microvia_diameter", false },
    { "min_microvia_drill", false },
    { "min_resolved_spokes", true },
    { "min_silk_clearance", false },
    { "min_text_height", false },
    { "min_text_thickness", false },
    { "min_through_hole_diameter", false },
    { "min_track_width", false },
    { "min_via_annular_width", false },
    { "min_via_diameter", false },
    { "solder_mask_to_copper_clearance", false },
};

// What KiCad 10 takes for a rule that is not in the file (its new board's values).
const std::pair<const char*, double> kRuleDefaults[] = {
    { "min_clearance", 0.0 },
    { "min_connection", 0.0 },
    { "min_copper_edge_clearance", 0.5 },
    { "min_groove_width", 0.0 },
    { "min_hole_clearance", 0.25 },
    { "min_hole_to_hole", 0.25 },
    { "min_microvia_diameter", 0.2 },
    { "min_microvia_drill", 0.1 },
    { "min_resolved_spokes", 2.0 },
    { "min_silk_clearance", 0.0 },
    { "min_text_height", 0.8 },
    { "min_text_thickness", 0.08 },
    { "min_through_hole_diameter", 0.3 },
    { "min_track_width", 0.2 },
    { "min_via_annular_width", 0.1 },
    { "min_via_diameter", 0.5 },
    { "solder_mask_to_copper_clearance", 0.0 },
};

// Editable numeric keys in net_settings.classes[*] (alphabetical).
const KeySpec kClassKeys[] = {
    { "bus_width", true },
    { "clearance", false },
    { "diff_pair_gap", false },
    { "diff_pair_via_gap", false },
    { "diff_pair_width", false },
    { "microvia_diameter", false },
    { "microvia_drill", false },
    { "track_width", false },
    { "via_diameter", false },
    { "via_drill", false },
    { "wire_width", true },
};

const KeySpec* findKey( const KeySpec* aTable, size_t aCount, const char* aKey )
{
    if( !aKey )
        return nullptr;

    for( size_t i = 0; i < aCount; ++i )
    {
        if( std::strcmp( aTable[i].name, aKey ) == 0 )
            return &aTable[i];
    }

    return nullptr;
}


/// Format a floating-point number as KiCad does: up to 6 decimals, no trailing zeros, 0.0 for zero.
std::string formatDouble( double aVal )
{
    if( std::fabs( aVal ) < 0.5e-6 )
        return "0.0";

    char buf[64];
    std::snprintf( buf, sizeof( buf ), "%.6f", aVal );
    std::string s( buf );

    for( char& c : s )
    {
        if( c == ',' )
            c = '.';
    }

    size_t dot = s.find( '.' );

    if( dot != std::string::npos )
    {
        while( s.size() > dot + 2 && s.back() == '0' )
            s.pop_back();
    }

    return s;
}


std::string formatInt( double aVal )
{
    return std::to_string( (long long) std::llround( aVal ) );
}


std::string formatValue( double aVal, bool aIsInt )
{
    return aIsInt ? formatInt( aVal ) : formatDouble( aVal );
}


std::string quoteJson( const std::string& aStr )
{
    std::string out;
    out.reserve( aStr.size() + 2 );
    out += '"';

    for( unsigned char c : aStr )
    {
        switch( c )
        {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if( c < 0x20 )
            {
                char hex[8];
                std::snprintf( hex, sizeof( hex ), "\\u%04x", (unsigned) c );
                out += hex;
            }
            else
            {
                out += (char) c;
            }

            break;
        }
    }

    out += '"';
    return out;
}


bool validateNonNegSize( double aVal, std::string& aError )
{
    if( !std::isfinite( aVal ) )
    {
        aError = Tr( "Value must be a finite number" );
        return false;
    }

    if( aVal < 0.0 )
    {
        aError = Tr( "Value cannot be negative" );
        return false;
    }

    if( aVal > kMaxSizeMm )
    {
        aError = Tr( "Size cannot exceed 1000 mm" );
        return false;
    }

    return true;
}


bool sameValue( double aCur, double aNew, bool aIsInt )
{
    if( aIsInt )
        return std::llround( aCur ) == std::llround( aNew );

    return std::fabs( aCur - aNew ) < kEqTol;
}


// Position-keeping JSON AST node.
struct JMember;

struct JNode
{
    enum Type : unsigned char
    {
        NUL,
        BOOL,
        NUM,
        STR,
        ARR,
        OBJ
    };

    Type                 type = NUL;
    size_t               start = 0;
    size_t               end = 0;
    bool                 b = false;
    double               n = 0.0;
    std::string          s;
    std::vector<JNode>   arr;
    std::vector<JMember> obj;

    int          FindIndex( const char* aKey ) const;
    const JNode* Get( const char* aKey ) const;
    const JNode* Path( std::initializer_list<const char*> aKeys ) const;
};

struct JMember
{
    std::string key;
    size_t      keyStart = 0;
    size_t      keyEnd = 0;
    JNode       val;
};

int JNode::FindIndex( const char* aKey ) const
{
    if( type != OBJ || !aKey )
        return -1;

    for( size_t i = 0; i < obj.size(); ++i )
    {
        if( obj[i].key == aKey )
            return (int) i;
    }

    return -1;
}


const JNode* JNode::Get( const char* aKey ) const
{
    int idx = FindIndex( aKey );
    return idx >= 0 ? &obj[(size_t) idx].val : nullptr;
}


const JNode* JNode::Path( std::initializer_list<const char*> aKeys ) const
{
    const JNode* cur = this;

    for( const char* k : aKeys )
    {
        cur = cur ? cur->Get( k ) : nullptr;

        if( !cur )
            return nullptr;
    }

    return cur;
}


class Scanner
{
public:
    Scanner( const char* aData, size_t aLen ) :
            m_begin( aData ),
            m_p( aData ),
            m_end( aData + aLen )
    {
    }

    bool Parse( JNode& aOut )
    {
        ws();

        if( !value( aOut, 0 ) )
            return false;

        ws();
        return m_p == m_end;
    }

private:
    const char* m_begin;
    const char* m_p;
    const char* m_end;

    size_t pos() const { return (size_t) ( m_p - m_begin ); }

    void ws()
    {
        while( m_p < m_end && ( *m_p == ' ' || *m_p == '\t' || *m_p == '\n' || *m_p == '\r' ) )
            ++m_p;
    }

    bool value( JNode& aOut, int aDepth )
    {
        if( aDepth > 200 )
            return false;

        ws();

        if( m_p >= m_end )
            return false;

        switch( *m_p )
        {
        case '{': return object( aOut, aDepth );
        case '[': return array( aOut, aDepth );
        case '"':
            aOut.type = JNode::STR;
            aOut.start = pos();

            if( !string( aOut.s ) )
                return false;

            aOut.end = pos();
            return true;
        case 't': return literal( "true", aOut, JNode::BOOL, true );
        case 'f': return literal( "false", aOut, JNode::BOOL, false );
        case 'n': return literal( "null", aOut, JNode::NUL, false );
        default: return number( aOut );
        }
    }

    bool literal( const char* aWord, JNode& aOut, JNode::Type aType, bool aBool )
    {
        size_t len = std::strlen( aWord );

        if( (size_t) ( m_end - m_p ) < len || std::strncmp( m_p, aWord, len ) != 0 )
            return false;

        aOut.type = aType;
        aOut.b = aBool;
        aOut.start = pos();
        m_p += len;
        aOut.end = pos();
        return true;
    }

    bool number( JNode& aOut )
    {
        const char* s = m_p;
        aOut.start = pos();

        if( m_p < m_end && *m_p == '-' )
            ++m_p;

        if( m_p >= m_end || *m_p < '0' || *m_p > '9' )
            return false;

        if( *m_p == '0' )
        {
            ++m_p;
        }
        else
        {
            while( m_p < m_end && *m_p >= '0' && *m_p <= '9' )
                ++m_p;
        }

        if( m_p < m_end && *m_p == '.' )
        {
            ++m_p;

            if( m_p >= m_end || *m_p < '0' || *m_p > '9' )
                return false;

            while( m_p < m_end && *m_p >= '0' && *m_p <= '9' )
                ++m_p;
        }

        if( m_p < m_end && ( *m_p == 'e' || *m_p == 'E' ) )
        {
            ++m_p;

            if( m_p < m_end && ( *m_p == '+' || *m_p == '-' ) )
                ++m_p;

            if( m_p >= m_end || *m_p < '0' || *m_p > '9' )
                return false;

            while( m_p < m_end && *m_p >= '0' && *m_p <= '9' )
                ++m_p;
        }

        aOut.end = pos();
        std::string tmp( s, m_p );
        char*       e = nullptr;
        aOut.n = LimitNumber( std::strtod( tmp.c_str(), &e ) );
        aOut.type = JNode::NUM;
        return e && *e == '\0';
    }

    static void appendUtf8( std::string& aOut, unsigned aCp )
    {
        if( aCp < 0x80 )
        {
            aOut += (char) aCp;
        }
        else if( aCp < 0x800 )
        {
            aOut += (char) ( 0xC0 | ( aCp >> 6 ) );
            aOut += (char) ( 0x80 | ( aCp & 0x3F ) );
        }
        else if( aCp < 0x10000 )
        {
            aOut += (char) ( 0xE0 | ( aCp >> 12 ) );
            aOut += (char) ( 0x80 | ( ( aCp >> 6 ) & 0x3F ) );
            aOut += (char) ( 0x80 | ( aCp & 0x3F ) );
        }
        else
        {
            aOut += (char) ( 0xF0 | ( aCp >> 18 ) );
            aOut += (char) ( 0x80 | ( ( aCp >> 12 ) & 0x3F ) );
            aOut += (char) ( 0x80 | ( ( aCp >> 6 ) & 0x3F ) );
            aOut += (char) ( 0x80 | ( aCp & 0x3F ) );
        }
    }

    bool hex4( unsigned& aOut )
    {
        if( m_end - m_p < 4 )
            return false;

        unsigned v = 0;

        for( int i = 0; i < 4; ++i )
        {
            char     c = *m_p++;
            unsigned d = 0;

            if( c >= '0' && c <= '9' )
                d = (unsigned) ( c - '0' );
            else if( c >= 'a' && c <= 'f' )
                d = (unsigned) ( c - 'a' + 10 );
            else if( c >= 'A' && c <= 'F' )
                d = (unsigned) ( c - 'A' + 10 );
            else
                return false;

            v = ( v << 4 ) | d;
        }

        aOut = v;
        return true;
    }

    bool string( std::string& aOut )
    {
        if( m_p >= m_end || *m_p != '"' )
            return false;

        ++m_p;
        aOut.clear();

        while( m_p < m_end )
        {
            unsigned char c = (unsigned char) *m_p++;

            if( c == '"' )
                return true;

            if( c < 0x20 )
                return false;

            if( c != '\\' )
            {
                aOut += (char) c;
                continue;
            }

            if( m_p >= m_end )
                return false;

            char esc = *m_p++;

            switch( esc )
            {
            case '"': aOut += '"'; break;
            case '\\': aOut += '\\'; break;
            case '/': aOut += '/'; break;
            case 'b': aOut += '\b'; break;
            case 'f': aOut += '\f'; break;
            case 'n': aOut += '\n'; break;
            case 'r': aOut += '\r'; break;
            case 't': aOut += '\t'; break;
            case 'u':
            {
                unsigned cp = 0;

                if( !hex4( cp ) )
                    return false;

                if( cp >= 0xD800 && cp <= 0xDBFF && m_end - m_p >= 2 && m_p[0] == '\\' && m_p[1] == 'u' )
                {
                    m_p += 2;
                    unsigned lo = 0;

                    if( !hex4( lo ) || lo < 0xDC00 || lo > 0xDFFF )
                        return false;

                    cp = 0x10000 + ( ( ( cp - 0xD800 ) << 10 ) | ( lo - 0xDC00 ) );
                }

                appendUtf8( aOut, cp );
                break;
            }
            default: return false;
            }
        }

        return false;
    }

    bool array( JNode& aOut, int aDepth )
    {
        aOut.type = JNode::ARR;
        aOut.start = pos();
        ++m_p; // '['
        ws();

        if( m_p < m_end && *m_p == ']' )
        {
            ++m_p;
            aOut.end = pos();
            return true;
        }

        for( ;; )
        {
            JNode elem;

            if( !value( elem, aDepth + 1 ) )
                return false;

            aOut.arr.push_back( std::move( elem ) );
            ws();

            if( m_p >= m_end )
                return false;

            if( *m_p == ']' )
            {
                ++m_p;
                aOut.end = pos();
                return true;
            }

            if( *m_p != ',' )
                return false;

            ++m_p;
        }
    }

    bool object( JNode& aOut, int aDepth )
    {
        aOut.type = JNode::OBJ;
        aOut.start = pos();
        ++m_p; // '{'
        ws();

        if( m_p < m_end && *m_p == '}' )
        {
            ++m_p;
            aOut.end = pos();
            return true;
        }

        for( ;; )
        {
            ws();

            if( m_p >= m_end || *m_p != '"' )
                return false;

            JMember m;
            m.keyStart = pos();

            if( !string( m.key ) )
                return false;

            m.keyEnd = pos();
            ws();

            if( m_p >= m_end || *m_p != ':' )
                return false;

            ++m_p;

            if( !value( m.val, aDepth + 1 ) )
                return false;

            aOut.obj.push_back( std::move( m ) );
            ws();

            if( m_p >= m_end )
                return false;

            if( *m_p == '}' )
            {
                ++m_p;
                aOut.end = pos();
                return true;
            }

            if( *m_p != ',' )
                return false;

            ++m_p;
        }
    }
};

} // namespace


struct ProjectRules::Impl
{
    JNode       root;
    std::string eol = "\n";
    std::string indent = "  ";

    bool Parse( const std::string& aText )
    {
        JNode   parsed;
        Scanner sc( aText.data(), aText.size() );

        if( !sc.Parse( parsed ) || parsed.type != JNode::OBJ )
            return false;

        root = std::move( parsed );
        return true;
    }

    void DetectStyle( const std::string& aText )
    {
        eol = "\n";

        for( size_t i = 0; i < aText.size(); ++i )
        {
            if( aText[i] == '\n' )
            {
                if( i > 0 && aText[i - 1] == '\r' )
                    eol = "\r\n";

                break;
            }
        }

        indent = "  ";

        if( root.type == JNode::OBJ && !root.obj.empty() )
        {
            std::string ind = IndentOf( aText, root.obj[0].keyStart );

            if( !ind.empty() )
                indent = ind;
        }
    }

    static std::string IndentOf( const std::string& aText, size_t aPos )
    {
        size_t lineStart = aPos;

        while( lineStart > 0 && aText[lineStart - 1] != '\n' )
            --lineStart;

        size_t i = lineStart;

        while( i < aPos && ( aText[i] == ' ' || aText[i] == '\t' ) )
            ++i;

        return aText.substr( lineStart, i - lineStart );
    }

    static bool IsMultiLine( const std::string& aText, const JNode& aNode )
    {
        for( size_t i = aNode.start; i < aNode.end && i < aText.size(); ++i )
        {
            if( aText[i] == '\n' )
                return true;
        }

        return false;
    }

    // Replace an existing node's text bytes in place and re-parse.
    bool ReplaceSpan( std::string& aText, size_t aStart, size_t aEnd, const std::string& aReplacement )
    {
        if( aEnd - aStart == aReplacement.size()
            && aText.compare( aStart, aEnd - aStart, aReplacement ) == 0 )
            return true;

        aText.replace( aStart, aEnd - aStart, aReplacement );
        return Parse( aText );
    }

    // Insert a new key/value member into aObj in alphabetical order.
    bool InsertMember( std::string& aText, const JNode& aObj, const std::string& aKey, const std::string& aValText )
    {
        std::string quoted = quoteJson( aKey );

        if( aObj.obj.empty() )
        {
            std::string pInd = IndentOf( aText, aObj.start );
            std::string cInd = pInd + indent;
            std::string rep = "{" + eol + cInd + quoted + ": " + aValText + eol + pInd + "}";
            return ReplaceSpan( aText, aObj.start, aObj.end, rep );
        }

        size_t ins = aObj.obj.size();

        for( size_t i = 0; i < aObj.obj.size(); ++i )
        {
            if( aObj.obj[i].key > aKey )
            {
                ins = i;
                break;
            }
        }

        if( IsMultiLine( aText, aObj ) )
        {
            std::string cInd = IndentOf( aText, aObj.obj[0].keyStart );

            if( ins == aObj.obj.size() )
            {
                size_t      at = aObj.obj.back().val.end;
                std::string add = "," + eol + cInd + quoted + ": " + aValText;
                aText.insert( at, add );
            }
            else
            {
                size_t      at = aObj.obj[ins].keyStart;
                std::string add = quoted + ": " + aValText + "," + eol + cInd;
                aText.insert( at, add );
            }
        }
        else
        {
            if( ins == aObj.obj.size() )
            {
                size_t      at = aObj.obj.back().val.end;
                std::string add = ", " + quoted + ": " + aValText;
                aText.insert( at, add );
            }
            else
            {
                size_t      at = aObj.obj[ins].keyStart;
                std::string add = quoted + ": " + aValText + ", ";
                aText.insert( at, add );
            }
        }

        return Parse( aText );
    }

    // Remove member at aIdx from aObj.
    bool RemoveMember( std::string& aText, const JNode& aObj, size_t aIdx )
    {
        if( aObj.obj.size() == 1 )
            return ReplaceSpan( aText, aObj.start, aObj.end, "{}" );

        if( aIdx + 1 < aObj.obj.size() )
            aText.erase( aObj.obj[aIdx].keyStart, aObj.obj[aIdx + 1].keyStart - aObj.obj[aIdx].keyStart );
        else
            aText.erase( aObj.obj[aIdx - 1].val.end, aObj.obj[aIdx].val.end - aObj.obj[aIdx - 1].val.end );

        return Parse( aText );
    }

    // Append an element (formatted for child indent) to aArr.
    bool AppendElement( std::string& aText, const JNode& aArr, const std::string& aValText )
    {
        if( aArr.arr.empty() )
        {
            std::string pInd = IndentOf( aText, aArr.start );
            std::string cInd = pInd + indent;
            std::string rep = "[" + eol + cInd + aValText + eol + pInd + "]";
            return ReplaceSpan( aText, aArr.start, aArr.end, rep );
        }

        if( IsMultiLine( aText, aArr ) )
        {
            std::string cInd = IndentOf( aText, aArr.arr[0].start );
            aText.insert( aArr.arr.back().end, "," + eol + cInd + aValText );
        }
        else
        {
            aText.insert( aArr.arr.back().end, ", " + aValText );
        }

        return Parse( aText );
    }

    // Remove element at aIdx from aArr.
    bool RemoveElement( std::string& aText, const JNode& aArr, size_t aIdx )
    {
        if( aArr.arr.size() == 1 )
            return ReplaceSpan( aText, aArr.start, aArr.end, "[]" );

        if( aIdx + 1 < aArr.arr.size() )
            aText.erase( aArr.arr[aIdx].start, aArr.arr[aIdx + 1].start - aArr.arr[aIdx].start );
        else
            aText.erase( aArr.arr[aIdx - 1].end, aArr.arr[aIdx].end - aArr.arr[aIdx - 1].end );

        return Parse( aText );
    }

    std::string ChildIndent( const std::string& aText, const JNode& aContainer ) const
    {
        if( aContainer.type == JNode::ARR && !aContainer.arr.empty() && IsMultiLine( aText, aContainer ) )
            return IndentOf( aText, aContainer.arr[0].start );

        if( aContainer.type == JNode::OBJ && !aContainer.obj.empty() && IsMultiLine( aText, aContainer ) )
            return IndentOf( aText, aContainer.obj[0].keyStart );

        return IndentOf( aText, aContainer.start ) + indent;
    }

    // Ensure every object along aPath exists; returns pointer into current root AST.
    const JNode* EnsureObjectPath( std::string& aText, std::initializer_list<const char*> aPath )
    {
        std::vector<const char*> walked;

        for( const char* key : aPath )
        {
            const JNode* parent = &root;

            for( const char* w : walked )
                parent = parent->Get( w );

            const JNode* child = parent->Get( key );

            if( !child )
            {
                if( !InsertMember( aText, *parent, key, "{}" ) )
                    return nullptr;
            }
            else if( child->type != JNode::OBJ )
            {
                if( !ReplaceSpan( aText, child->start, child->end, "{}" ) )
                    return nullptr;
            }

            walked.push_back( key );
        }

        const JNode* cur = &root;

        for( const char* w : walked )
            cur = cur->Get( w );

        return cur;
    }

    std::string FormatClassObject( const std::string& aName, long long aPriority, const std::string& aBaseInd ) const
    {
        std::string cInd = aBaseInd + indent;
        return "{" + eol + cInd + "\"name\": " + quoteJson( aName ) + "," + eol + cInd + "\"priority\": "
               + std::to_string( aPriority ) + eol + aBaseInd + "}";
    }

    std::string FormatPatternObject( const std::string& aPattern, const std::string& aNetClass,
                                     const std::string& aBaseInd ) const
    {
        std::string cInd = aBaseInd + indent;
        return "{" + eol + cInd + "\"netclass\": " + quoteJson( aNetClass ) + "," + eol + cInd
               + "\"pattern\": " + quoteJson( aPattern ) + eol + aBaseInd + "}";
    }

    std::string FormatMinimalProject() const
    {
        std::string i1 = indent;
        std::string i2 = i1 + indent;
        std::string i3 = i2 + indent;
        return "{" + eol
               + i1 + "\"board\": {" + eol
               + i2 + "\"design_settings\": {}" + eol
               + i1 + "}," + eol
               + i1 + "\"meta\": {" + eol
               + i2 + "\"filename\": \"project.kicad_pro\"," + eol
               + i2 + "\"version\": 3" + eol
               + i1 + "}," + eol
               + i1 + "\"net_settings\": {" + eol
               + i2 + "\"classes\": [" + eol
               + i3 + FormatClassObject( "Default", 2147483647LL, i3 ) + eol
               + i2 + "]," + eol
               + i2 + "\"meta\": {" + eol
               + i3 + "\"version\": 5" + eol
               + i2 + "}," + eol
               + i2 + "\"netclass_patterns\": []" + eol
               + i1 + "}" + eol
               + "}" + eol;
    }

    // Ensure net_settings and net_settings.classes exist (with Default if missing).
    const JNode* EnsureClassesArray( std::string& aText )
    {
        const JNode* ns = root.Get( "net_settings" );

        if( !ns )
        {
            std::string pInd = IndentOf( aText, root.start ) + indent;
            std::string i2 = pInd + indent;
            std::string i3 = i2 + indent;
            std::string block = "{" + eol
                                + i2 + "\"classes\": [" + eol
                                + i3 + FormatClassObject( "Default", 2147483647LL, i3 ) + eol
                                + i2 + "]," + eol
                                + i2 + "\"meta\": {" + eol
                                + i3 + "\"version\": 5" + eol
                                + i2 + "}," + eol
                                + i2 + "\"netclass_patterns\": []" + eol
                                + pInd + "}";

            if( !InsertMember( aText, root, "net_settings", block ) )
                return nullptr;

            return root.Path( { "net_settings", "classes" } );
        }

        if( ns->type != JNode::OBJ )
            return nullptr;

        const JNode* cls = ns->Get( "classes" );

        if( !cls || cls->type != JNode::ARR )
        {
            std::string pInd = ChildIndent( aText, *ns );
            std::string elemInd = pInd + indent;
            std::string arrText = "[" + eol + elemInd + FormatClassObject( "Default", 2147483647LL, elemInd )
                                  + eol + pInd + "]";

            if( !cls )
            {
                if( !InsertMember( aText, *ns, "classes", arrText ) )
                    return nullptr;
            }
            else
            {
                if( !ReplaceSpan( aText, cls->start, cls->end, arrText ) )
                    return nullptr;
            }

            return root.Path( { "net_settings", "classes" } );
        }

        if( cls->arr.empty() )
        {
            std::string elemInd = ChildIndent( aText, *cls );

            if( !AppendElement( aText, *cls, FormatClassObject( "Default", 2147483647LL, elemInd ) ) )
                return nullptr;

            return root.Path( { "net_settings", "classes" } );
        }

        return cls;
    }

    const JNode* EnsurePatternsArray( std::string& aText )
    {
        if( !EnsureClassesArray( aText ) )
            return nullptr;

        const JNode* ns = root.Get( "net_settings" );
        const JNode* pats = ns->Get( "netclass_patterns" );

        if( !pats )
        {
            if( !InsertMember( aText, *ns, "netclass_patterns", "[]" ) )
                return nullptr;
        }
        else if( pats->type != JNode::ARR )
        {
            if( !ReplaceSpan( aText, pats->start, pats->end, "[]" ) )
                return nullptr;
        }

        return root.Path( { "net_settings", "netclass_patterns" } );
    }

    const JNode* ClassesArray() const
    {
        const JNode* cls = root.Path( { "net_settings", "classes" } );
        return ( cls && cls->type == JNode::ARR && !cls->arr.empty() ) ? cls : nullptr;
    }

    const JNode* PatternsArray() const
    {
        const JNode* pats = root.Path( { "net_settings", "netclass_patterns" } );
        return ( pats && pats->type == JNode::ARR ) ? pats : nullptr;
    }

    int FindClassByName( const char* aName ) const
    {
        if( !aName )
            return -1;

        const JNode* cls = ClassesArray();

        if( !cls )
            return std::strcmp( aName, "Default" ) == 0 ? 0 : -1;

        for( size_t i = 0; i < cls->arr.size(); ++i )
        {
            const JNode* nm = cls->arr[i].Get( "name" );

            if( nm && nm->type == JNode::STR && nm->s == aName )
                return (int) i;
        }

        return -1;
    }
};


ProjectRules::ProjectRules() :
        m_impl( std::make_unique<Impl>() )
{
}


ProjectRules::~ProjectRules() = default;
ProjectRules::ProjectRules( ProjectRules&& ) noexcept = default;
ProjectRules& ProjectRules::operator=( ProjectRules&& ) noexcept = default;


bool ProjectRules::Open( const char* aJson, size_t aLen )
{
    bool empty = !aJson || aLen == 0;

    if( !empty )
    {
        bool allWs = true;

        for( size_t i = 0; i < aLen; ++i )
        {
            char c = aJson[i];

            if( c != ' ' && c != '\t' && c != '\n' && c != '\r' )
            {
                allWs = false;
                break;
            }
        }

        empty = allWs;
    }

    if( empty )
    {
        m_impl->eol = "\n";
        m_impl->indent = "  ";
        m_text = m_impl->FormatMinimalProject();
        return m_impl->Parse( m_text );
    }

    m_text.assign( aJson, aLen );

    if( !m_impl->Parse( m_text ) )
    {
        m_text.clear();
        return false;
    }

    m_impl->DetectStyle( m_text );
    return true;
}


double ProjectRules::RuleDefault( const std::string& aKey )
{
    for( const auto& [key, value] : kRuleDefaults )
    {
        if( aKey == key )
            return value;
    }

    return std::numeric_limits<double>::quiet_NaN();
}


double ProjectRules::GetRule( const char* aKey ) const
{
    if( !findKey( kRuleKeys, sizeof( kRuleKeys ) / sizeof( kRuleKeys[0] ), aKey ) )
        return quietNaN();

    const JNode* v = m_impl->root.Path( { "board", "design_settings", "rules", aKey } );

    if( !v || v->type != JNode::NUM )
        return quietNaN();

    return v->n;
}


bool ProjectRules::SetRule( const char* aKey, double aValue, std::string& aError )
{
    const KeySpec* spec = findKey( kRuleKeys, sizeof( kRuleKeys ) / sizeof( kRuleKeys[0] ), aKey );

    if( !spec )
    {
        aError = Tr( "Unknown design rule" );
        return false;
    }

    if( !validateNonNegSize( aValue, aError ) )
        return false;

    const JNode* existing = m_impl->root.Path( { "board", "design_settings", "rules", aKey } );

    if( existing && existing->type == JNode::NUM && sameValue( existing->n, aValue, spec->isInt ) )
        return true;

    const JNode* rulesObj = m_impl->EnsureObjectPath( m_text, { "board", "design_settings", "rules" } );

    if( !rulesObj )
        return false;

    std::string formatted = formatValue( aValue, spec->isInt );
    const JNode* cur = rulesObj->Get( aKey );

    if( cur )
        return m_impl->ReplaceSpan( m_text, cur->start, cur->end, formatted );

    return m_impl->InsertMember( m_text, *rulesObj, aKey, formatted );
}


int ProjectRules::ClassCount() const
{
    const JNode* cls = m_impl->ClassesArray();
    return cls ? (int) cls->arr.size() : 1;
}


const char* ProjectRules::ClassName( int aIndex ) const
{
    const JNode* cls = m_impl->ClassesArray();

    if( !cls )
        return aIndex == 0 ? "Default" : "";

    if( aIndex < 0 || aIndex >= (int) cls->arr.size() )
        return "";

    const JNode* nm = cls->arr[(size_t) aIndex].Get( "name" );
    return ( nm && nm->type == JNode::STR ) ? nm->s.c_str() : "";
}


double ProjectRules::GetClassValue( int aIndex, const char* aKey ) const
{
    if( !findKey( kClassKeys, sizeof( kClassKeys ) / sizeof( kClassKeys[0] ), aKey ) )
        return quietNaN();

    const JNode* cls = m_impl->ClassesArray();

    if( !cls || aIndex < 0 || aIndex >= (int) cls->arr.size() )
        return quietNaN();

    const JNode* v = cls->arr[(size_t) aIndex].Get( aKey );
    return ( v && v->type == JNode::NUM ) ? v->n : quietNaN();
}


bool ProjectRules::SetClassValue( int aIndex, const char* aKey, double aValue, std::string& aError )
{
    if( aIndex < 0 || aIndex >= ClassCount() )
    {
        aError = Tr( "Net class does not exist" );
        return false;
    }

    const KeySpec* spec = findKey( kClassKeys, sizeof( kClassKeys ) / sizeof( kClassKeys[0] ), aKey );

    if( !spec )
    {
        aError = Tr( "Unknown net class property" );
        return false;
    }

    bool isDefault = std::strcmp( ClassName( aIndex ), "Default" ) == 0;

    if( std::isnan( aValue ) )
    {
        if( isDefault )
        {
            aError = Tr( "Default net class values cannot be cleared" );
            return false;
        }

        const JNode* cls = m_impl->ClassesArray();

        if( !cls || aIndex >= (int) cls->arr.size() )
            return true;

        const JNode& obj = cls->arr[(size_t) aIndex];
        int          mIdx = obj.FindIndex( aKey );

        if( mIdx < 0 )
            return true;

        return m_impl->RemoveMember( m_text, obj, (size_t) mIdx );
    }

    if( !validateNonNegSize( aValue, aError ) )
        return false;

    // Enforce drill < diameter when both values are present on this class.
    auto checkPair = [&]( const char* aDrillKey, const char* aDiaKey ) -> bool
    {
        if( std::strcmp( aKey, aDrillKey ) == 0 )
        {
            double dia = GetClassValue( aIndex, aDiaKey );

            if( !std::isnan( dia ) && !( aValue < dia ) )
            {
                aError = Tr( "Drill must be smaller than diameter" );
                return false;
            }
        }
        else if( std::strcmp( aKey, aDiaKey ) == 0 )
        {
            double drill = GetClassValue( aIndex, aDrillKey );

            if( !std::isnan( drill ) && !( drill < aValue ) )
            {
                aError = Tr( "Drill must be smaller than diameter" );
                return false;
            }
        }

        return true;
    };

    if( !checkPair( "via_drill", "via_diameter" ) || !checkPair( "microvia_drill", "microvia_diameter" ) )
        return false;

    double curVal = GetClassValue( aIndex, aKey );

    if( !std::isnan( curVal ) && sameValue( curVal, aValue, spec->isInt ) )
        return true;

    const JNode* cls = m_impl->EnsureClassesArray( m_text );

    if( !cls || aIndex >= (int) cls->arr.size() )
        return false;

    const JNode& obj = cls->arr[(size_t) aIndex];
    std::string  formatted = formatValue( aValue, spec->isInt );
    const JNode* cur = obj.Get( aKey );

    if( cur )
        return m_impl->ReplaceSpan( m_text, cur->start, cur->end, formatted );

    return m_impl->InsertMember( m_text, obj, aKey, formatted );
}


bool ProjectRules::AddClass( const char* aName, std::string& aError )
{
    if( !aName || aName[0] == '\0' )
    {
        aError = Tr( "Net class name cannot be empty" );
        return false;
    }

    if( m_impl->FindClassByName( aName ) >= 0 )
    {
        aError = Tr( "A net class with this name already exists" );
        return false;
    }

    const JNode* cls = m_impl->EnsureClassesArray( m_text );

    if( !cls )
        return false;

    long long maxPri = -1;

    for( const JNode& c : cls->arr )
    {
        const JNode* nm = c.Get( "name" );

        if( nm && nm->type == JNode::STR && nm->s == "Default" )
            continue;

        const JNode* p = c.Get( "priority" );

        if( p && p->type == JNode::NUM )
        {
            long long pv = (long long) std::llround( p->n );

            if( pv > maxPri )
                maxPri = pv;
        }
    }

    long long   newPri = maxPri + 1;
    std::string elemInd = m_impl->ChildIndent( m_text, *cls );
    std::string objText = m_impl->FormatClassObject( aName, newPri, elemInd );
    return m_impl->AppendElement( m_text, *cls, objText );
}


bool ProjectRules::RenameClass( int aIndex, const char* aNewName, std::string& aError )
{
    if( aIndex < 0 || aIndex >= ClassCount() )
    {
        aError = Tr( "Net class does not exist" );
        return false;
    }

    std::string oldName = ClassName( aIndex );

    if( oldName == "Default" )
    {
        aError = Tr( "The Default net class cannot be renamed" );
        return false;
    }

    if( !aNewName || aNewName[0] == '\0' )
    {
        aError = Tr( "Net class name cannot be empty" );
        return false;
    }

    if( oldName == aNewName )
        return true;

    if( m_impl->FindClassByName( aNewName ) >= 0 )
    {
        aError = Tr( "A net class with this name already exists" );
        return false;
    }

    const JNode* cls = m_impl->ClassesArray();

    if( !cls || aIndex >= (int) cls->arr.size() )
        return false;

    const JNode* nmNode = cls->arr[(size_t) aIndex].Get( "name" );

    if( !nmNode )
        return false;

    std::string quotedNew = quoteJson( aNewName );

    if( !m_impl->ReplaceSpan( m_text, nmNode->start, nmNode->end, quotedNew ) )
        return false;

    // Update netclass_patterns referencing oldName.
    for( ;; )
    {
        const JNode* pats = m_impl->PatternsArray();
        const JNode* target = nullptr;

        if( pats )
        {
            for( const JNode& p : pats->arr )
            {
                const JNode* nc = p.Get( "netclass" );

                if( nc && nc->type == JNode::STR && nc->s == oldName )
                {
                    target = nc;
                    break;
                }
            }
        }

        if( !target )
            break;

        if( !m_impl->ReplaceSpan( m_text, target->start, target->end, quotedNew ) )
            return false;
    }

    // Update netclass_assignments referencing oldName (string or array of strings).
    for( ;; )
    {
        const JNode* as = m_impl->root.Path( { "net_settings", "netclass_assignments" } );
        const JNode* target = nullptr;

        if( as && as->type == JNode::OBJ )
        {
            for( const JMember& m : as->obj )
            {
                if( m.val.type == JNode::STR && m.val.s == oldName )
                {
                    target = &m.val;
                    break;
                }

                if( m.val.type == JNode::ARR )
                {
                    for( const JNode& e : m.val.arr )
                    {
                        if( e.type == JNode::STR && e.s == oldName )
                        {
                            target = &e;
                            break;
                        }
                    }

                    if( target )
                        break;
                }
            }
        }

        if( !target )
            break;

        if( !m_impl->ReplaceSpan( m_text, target->start, target->end, quotedNew ) )
            return false;
    }

    return true;
}


bool ProjectRules::RemoveClass( int aIndex, std::string& aError )
{
    if( aIndex < 0 || aIndex >= ClassCount() )
    {
        aError = Tr( "Net class does not exist" );
        return false;
    }

    std::string oldName = ClassName( aIndex );

    if( oldName == "Default" )
    {
        aError = Tr( "The Default net class cannot be removed" );
        return false;
    }

    const JNode* cls = m_impl->ClassesArray();

    if( !cls || aIndex >= (int) cls->arr.size() )
        return false;

    if( !m_impl->RemoveElement( m_text, *cls, (size_t) aIndex ) )
        return false;

    // Remove patterns targeting oldName.
    for( ;; )
    {
        const JNode* pats = m_impl->PatternsArray();
        int          found = -1;

        if( pats )
        {
            for( size_t i = 0; i < pats->arr.size(); ++i )
            {
                const JNode* nc = pats->arr[i].Get( "netclass" );

                if( nc && nc->type == JNode::STR && nc->s == oldName )
                {
                    found = (int) i;
                    break;
                }
            }
        }

        if( found < 0 )
            break;

        if( !m_impl->RemoveElement( m_text, *pats, (size_t) found ) )
            return false;
    }

    // Remove references to oldName in netclass_assignments, if any.
    for( ;; )
    {
        const JNode* as = m_impl->root.Path( { "net_settings", "netclass_assignments" } );
        bool         changed = false;

        if( as && as->type == JNode::OBJ )
        {
            for( size_t i = 0; i < as->obj.size(); ++i )
            {
                const JNode& v = as->obj[i].val;

                if( v.type == JNode::STR && v.s == oldName )
                {
                    if( !m_impl->RemoveMember( m_text, *as, i ) )
                        return false;

                    changed = true;
                    break;
                }

                if( v.type == JNode::ARR )
                {
                    for( size_t j = 0; j < v.arr.size(); ++j )
                    {
                        if( v.arr[j].type == JNode::STR && v.arr[j].s == oldName )
                        {
                            if( v.arr.size() == 1 )
                            {
                                if( !m_impl->RemoveMember( m_text, *as, i ) )
                                    return false;
                            }
                            else
                            {
                                if( !m_impl->RemoveElement( m_text, v, j ) )
                                    return false;
                            }

                            changed = true;
                            break;
                        }
                    }

                    if( changed )
                        break;
                }
            }
        }

        if( !changed )
            break;
    }

    return true;
}


int ProjectRules::PatternCount() const
{
    const JNode* pats = m_impl->PatternsArray();
    return pats ? (int) pats->arr.size() : 0;
}


bool ProjectRules::GetPattern( int aIndex, const char*& aPattern, const char*& aNetClass ) const
{
    const JNode* pats = m_impl->PatternsArray();

    if( !pats || aIndex < 0 || aIndex >= (int) pats->arr.size() )
        return false;

    const JNode& p = pats->arr[(size_t) aIndex];
    const JNode* pt = p.Get( "pattern" );
    const JNode* nc = p.Get( "netclass" );
    aPattern = ( pt && pt->type == JNode::STR ) ? pt->s.c_str() : "";
    aNetClass = ( nc && nc->type == JNode::STR ) ? nc->s.c_str() : "";
    return true;
}


bool ProjectRules::AddPattern( const char* aPattern, const char* aNetClass, std::string& aError )
{
    if( !aPattern || aPattern[0] == '\0' )
    {
        aError = Tr( "Pattern cannot be empty" );
        return false;
    }

    if( !aNetClass || m_impl->FindClassByName( aNetClass ) < 0 )
    {
        aError = Tr( "Net class does not exist" );
        return false;
    }

    // No-op if exact (pattern, netclass) already exists.
    if( const JNode* pats = m_impl->PatternsArray() )
    {
        for( const JNode& p : pats->arr )
        {
            const JNode* pt = p.Get( "pattern" );
            const JNode* nc = p.Get( "netclass" );

            if( pt && nc && pt->type == JNode::STR && nc->type == JNode::STR
                && pt->s == aPattern && nc->s == aNetClass )
                return true;
        }
    }

    const JNode* pats = m_impl->EnsurePatternsArray( m_text );

    if( !pats )
        return false;

    std::string elemInd = m_impl->ChildIndent( m_text, *pats );
    std::string objText = m_impl->FormatPatternObject( aPattern, aNetClass, elemInd );
    return m_impl->AppendElement( m_text, *pats, objText );
}


bool ProjectRules::RemovePattern( int aIndex, std::string& aError )
{
    const JNode* pats = m_impl->PatternsArray();

    if( !pats || aIndex < 0 || aIndex >= (int) pats->arr.size() )
    {
        aError = Tr( "Pattern does not exist" );
        return false;
    }

    return m_impl->RemoveElement( m_text, *pats, (size_t) aIndex );
}


std::vector<double> ProjectRules::TrackWidths() const
{
    std::vector<double> out;
    const JNode*        arr = m_impl->root.Path( { "board", "design_settings", "track_widths" } );

    if( !arr || arr->type != JNode::ARR )
        return out;

    // the first entry stands for the net class, whatever it says: older files have a size there
    for( size_t i = 1; i < arr->arr.size(); ++i )
    {
        const JNode& e = arr->arr[i];

        if( e.type != JNode::NUM )
            continue;

        out.push_back( e.n );
    }

    return out;
}


bool ProjectRules::SetTrackWidths( const double* aWidths, int aCount, std::string& aError )
{
    if( aCount < 0 )
        aCount = 0;

    if( aCount > 0 && !aWidths )
    {
        aError = Tr( "Value must be a finite number" );
        return false;
    }

    for( int i = 0; i < aCount; ++i )
    {
        if( !validateNonNegSize( aWidths[i], aError ) )
            return false;
    }

    // No-op check against current values.
    std::vector<double> cur = TrackWidths();

    if( (int) cur.size() == aCount )
    {
        bool same = true;

        for( int i = 0; i < aCount; ++i )
        {
            if( !sameValue( cur[(size_t) i], aWidths[i], false ) )
            {
                same = false;
                break;
            }
        }

        if( same )
            return true;
    }

    const JNode* ds = m_impl->EnsureObjectPath( m_text, { "board", "design_settings" } );

    if( !ds )
        return false;

    const JNode* curNode = ds->Get( "track_widths" );
    std::string  baseInd = curNode ? Impl::IndentOf( m_text, curNode->start ) : m_impl->ChildIndent( m_text, *ds );
    std::string  elemInd = baseInd + m_impl->indent;
    std::string  arrText = "[" + m_impl->eol + elemInd + "0.0";

    for( int i = 0; i < aCount; ++i )
        arrText += "," + m_impl->eol + elemInd + formatDouble( aWidths[i] );

    arrText += m_impl->eol + baseInd + "]";

    if( curNode )
        return m_impl->ReplaceSpan( m_text, curNode->start, curNode->end, arrText );

    return m_impl->InsertMember( m_text, *ds, "track_widths", arrText );
}


std::vector<ViaSize> ProjectRules::ViaSizes() const
{
    std::vector<ViaSize> out;
    const JNode*         arr = m_impl->root.Path( { "board", "design_settings", "via_dimensions" } );

    if( !arr || arr->type != JNode::ARR )
        return out;

    // the first entry stands for the net class, whatever it says: older files have a size there
    for( size_t i = 1; i < arr->arr.size(); ++i )
    {
        const JNode& e = arr->arr[i];

        if( e.type != JNode::OBJ )
            continue;

        const JNode* d = e.Get( "diameter" );
        const JNode* h = e.Get( "drill" );
        double       dia = ( d && d->type == JNode::NUM ) ? d->n : 0.0;
        double       drl = ( h && h->type == JNode::NUM ) ? h->n : 0.0;

        out.push_back( { dia, drl } );
    }

    return out;
}


bool ProjectRules::SetViaSizes( const double* aDiameters, const double* aDrills, int aCount, std::string& aError )
{
    if( aCount < 0 )
        aCount = 0;

    if( aCount > 0 && ( !aDiameters || !aDrills ) )
    {
        aError = Tr( "Value must be a finite number" );
        return false;
    }

    for( int i = 0; i < aCount; ++i )
    {
        if( !validateNonNegSize( aDiameters[i], aError ) || !validateNonNegSize( aDrills[i], aError ) )
            return false;

        if( !( aDrills[i] < aDiameters[i] ) )
        {
            aError = Tr( "Drill must be smaller than diameter" );
            return false;
        }
    }

    std::vector<ViaSize> cur = ViaSizes();

    if( (int) cur.size() == aCount )
    {
        bool same = true;

        for( int i = 0; i < aCount; ++i )
        {
            if( !sameValue( cur[(size_t) i].diameter, aDiameters[i], false )
                || !sameValue( cur[(size_t) i].drill, aDrills[i], false ) )
            {
                same = false;
                break;
            }
        }

        if( same )
            return true;
    }

    const JNode* ds = m_impl->EnsureObjectPath( m_text, { "board", "design_settings" } );

    if( !ds )
        return false;

    const JNode* curNode = ds->Get( "via_dimensions" );
    std::string  baseInd = curNode ? Impl::IndentOf( m_text, curNode->start ) : m_impl->ChildIndent( m_text, *ds );
    std::string  elemInd = baseInd + m_impl->indent;
    std::string  fieldInd = elemInd + m_impl->indent;

    auto fmtVia = [&]( double aDia, double aDrill )
    {
        return "{" + m_impl->eol + fieldInd + "\"diameter\": " + formatDouble( aDia ) + "," + m_impl->eol
               + fieldInd + "\"drill\": " + formatDouble( aDrill ) + m_impl->eol + elemInd + "}";
    };

    std::string arrText = "[" + m_impl->eol + elemInd + fmtVia( 0.0, 0.0 );

    for( int i = 0; i < aCount; ++i )
        arrText += "," + m_impl->eol + elemInd + fmtVia( aDiameters[i], aDrills[i] );

    arrText += m_impl->eol + baseInd + "]";

    if( curNode )
        return m_impl->ReplaceSpan( m_text, curNode->start, curNode->end, arrText );

    return m_impl->InsertMember( m_text, *ds, "via_dimensions", arrText );
}


std::vector<DiffPairSize> ProjectRules::DiffPairSizes() const
{
    std::vector<DiffPairSize> out;
    const JNode*              arr = m_impl->root.Path( { "board", "design_settings", "diff_pair_dimensions" } );

    if( !arr || arr->type != JNode::ARR )
        return out;

    // the first entry stands for the net class, whatever it says: older files have a size there
    for( size_t i = 1; i < arr->arr.size(); ++i )
    {
        const JNode& e = arr->arr[i];

        if( e.type != JNode::OBJ )
            continue;

        const JNode* w = e.Get( "width" );
        const JNode* g = e.Get( "gap" );
        const JNode* vg = e.Get( "via_gap" );
        double       wv = ( w && w->type == JNode::NUM ) ? w->n : 0.0;
        double       gv = ( g && g->type == JNode::NUM ) ? g->n : 0.0;
        double       vgv = ( vg && vg->type == JNode::NUM ) ? vg->n : 0.0;

        out.push_back( { wv, gv, vgv } );
    }

    return out;
}


bool ProjectRules::SetDiffPairSizes( const double* aWidths, const double* aGaps, const double* aViaGaps,
                                     int aCount, std::string& aError )
{
    if( aCount < 0 )
        aCount = 0;

    if( aCount > 0 && ( !aWidths || !aGaps || !aViaGaps ) )
    {
        aError = Tr( "Value must be a finite number" );
        return false;
    }

    for( int i = 0; i < aCount; ++i )
    {
        if( !validateNonNegSize( aWidths[i], aError ) || !validateNonNegSize( aGaps[i], aError )
            || !validateNonNegSize( aViaGaps[i], aError ) )
            return false;
    }

    std::vector<DiffPairSize> cur = DiffPairSizes();

    if( (int) cur.size() == aCount )
    {
        bool same = true;

        for( int i = 0; i < aCount; ++i )
        {
            if( !sameValue( cur[(size_t) i].width, aWidths[i], false )
                || !sameValue( cur[(size_t) i].gap, aGaps[i], false )
                || !sameValue( cur[(size_t) i].viaGap, aViaGaps[i], false ) )
            {
                same = false;
                break;
            }
        }

        if( same )
            return true;
    }

    const JNode* ds = m_impl->EnsureObjectPath( m_text, { "board", "design_settings" } );

    if( !ds )
        return false;

    const JNode* curNode = ds->Get( "diff_pair_dimensions" );
    std::string  baseInd = curNode ? Impl::IndentOf( m_text, curNode->start ) : m_impl->ChildIndent( m_text, *ds );
    std::string  elemInd = baseInd + m_impl->indent;
    std::string  fieldInd = elemInd + m_impl->indent;

    auto fmtPair = [&]( double aWidth, double aGap, double aViaGap )
    {
        return "{" + m_impl->eol + fieldInd + "\"gap\": " + formatDouble( aGap ) + "," + m_impl->eol
               + fieldInd + "\"via_gap\": " + formatDouble( aViaGap ) + "," + m_impl->eol
               + fieldInd + "\"width\": " + formatDouble( aWidth ) + m_impl->eol + elemInd + "}";
    };

    std::string arrText = "[" + m_impl->eol + elemInd + fmtPair( 0.0, 0.0, 0.0 );

    for( int i = 0; i < aCount; ++i )
        arrText += "," + m_impl->eol + elemInd + fmtPair( aWidths[i], aGaps[i], aViaGaps[i] );

    arrText += m_impl->eol + baseInd + "]";

    if( curNode )
        return m_impl->ReplaceSpan( m_text, curNode->start, curNode->end, arrText );

    return m_impl->InsertMember( m_text, *ds, "diff_pair_dimensions", arrText );
}

} // namespace kp
