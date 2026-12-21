/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Netloom board text (docs/board-text.md): strict tokenizer, exact nanometre / micro-degree
 * number reader, whole-document validator and deterministic KiCad 10 board builder, plus the
 * kp_board_text_* C API.
 */
#include "board_text.h"
#include "kpcore.h"

#include "board.h"
#include "document.h"
#include "drc.h"
#include "edit.h"
#include "place.h"
#include "sexpr.h"
#include "zone_fill.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <exception>
#include <limits>
#include <new>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace kp
{

namespace
{

constexpr int     kMaxIssues = 256;
constexpr int     kMaxDepth = 64;
constexpr int64_t kMaxCoordMm = 1000000000LL;       ///< 1e9 mm = 1e15 nm (fits 128-bit cross products)
constexpr int64_t kMaxDimNm = 100000000LL;          ///< 100 mm limit of core track / zone settings
constexpr int64_t kDefaultThicknessNm = 1600000LL;  ///< 1.6 mm
constexpr int64_t kDefaultClearanceNm = 500000LL;   ///< 0.5 mm
constexpr int64_t kDefaultMinWidthNm = 250000LL;    ///< 0.25 mm
constexpr int64_t kDefaultThermalGapNm = 500000LL;  ///< 0.5 mm
constexpr int64_t kDefaultThermalSpokeNm = 500000LL;///< 0.5 mm
constexpr double  kNmPerMm = 1000000.0;

/// Exact 2-D point in nanometres with its source location.
struct NmPt
{
    int64_t x = 0;
    int64_t y = 0;
    int     line = 0;
    int     col = 0;
};


/// Unsigned 128-bit integer for overflow-free exact orientation tests.
struct U128
{
    uint64_t hi = 0;
    uint64_t lo = 0;
};


/// Exact product of two unsigned 64-bit integers.
U128 mulU64( uint64_t aA, uint64_t aB )
{
    const uint64_t aLo = aA & 0xFFFFFFFFULL;
    const uint64_t aHi = aA >> 32;
    const uint64_t bLo = aB & 0xFFFFFFFFULL;
    const uint64_t bHi = aB >> 32;

    const uint64_t p0 = aLo * bLo;
    const uint64_t p1 = aLo * bHi;
    const uint64_t p2 = aHi * bLo;
    const uint64_t p3 = aHi * bHi;

    const uint64_t mid = ( p0 >> 32 ) + ( p1 & 0xFFFFFFFFULL ) + ( p2 & 0xFFFFFFFFULL );
    U128           out;
    out.lo = ( p0 & 0xFFFFFFFFULL ) | ( mid << 32 );
    out.hi = p3 + ( p1 >> 32 ) + ( p2 >> 32 ) + ( mid >> 32 );
    return out;
}


/// Compare two unsigned 128-bit integers (-1, 0, +1).
int cmpU128( const U128& aA, const U128& aB )
{
    if( aA.hi != aB.hi )
        return aA.hi < aB.hi ? -1 : 1;

    if( aA.lo != aB.lo )
        return aA.lo < aB.lo ? -1 : 1;

    return 0;
}


/// Exact signed product (sign, magnitude) of two 64-bit signed integers.
void mulS64( int64_t aA, int64_t aB, int& aSign, U128& aMag )
{
    if( aA == 0 || aB == 0 )
    {
        aSign = 0;
        aMag = { 0, 0 };
        return;
    }

    aSign = ( ( aA < 0 ) == ( aB < 0 ) ) ? 1 : -1;
    const uint64_t ua = aA < 0 ? (uint64_t) ( -( aA + 1 ) ) + 1ULL : (uint64_t) aA;
    const uint64_t ub = aB < 0 ? (uint64_t) ( -( aB + 1 ) ) + 1ULL : (uint64_t) aB;
    aMag = mulU64( ua, ub );
}


/// Exact sign (-1, 0, +1) of cross(aB - aA, aC - aA).
int orientSign( const NmPt& aA, const NmPt& aB, const NmPt& aC )
{
    int  s1 = 0;
    int  s2 = 0;
    U128 m1, m2;
    mulS64( aB.x - aA.x, aC.y - aA.y, s1, m1 );
    mulS64( aB.y - aA.y, aC.x - aA.x, s2, m2 );

    if( s1 != s2 )
        return s1 > s2 ? 1 : -1;

    if( s1 == 0 )
        return 0;

    const int cmp = cmpU128( m1, m2 );
    return s1 > 0 ? cmp : -cmp;
}


/// True when point aP lies on the closed segment [aA, aB].
bool onSegment( const NmPt& aA, const NmPt& aB, const NmPt& aP )
{
    if( orientSign( aA, aB, aP ) != 0 )
        return false;

    const int64_t minX = std::min( aA.x, aB.x );
    const int64_t maxX = std::max( aA.x, aB.x );
    const int64_t minY = std::min( aA.y, aB.y );
    const int64_t maxY = std::max( aA.y, aB.y );
    return aP.x >= minX && aP.x <= maxX && aP.y >= minY && aP.y <= maxY;
}


/// True when closed segments [aA, aB] and [aC, aD] intersect (including touching or overlap).
bool segmentsIntersect( const NmPt& aA, const NmPt& aB, const NmPt& aC, const NmPt& aD )
{
    if( std::max( aA.x, aB.x ) < std::min( aC.x, aD.x ) || std::max( aC.x, aD.x ) < std::min( aA.x, aB.x )
        || std::max( aA.y, aB.y ) < std::min( aC.y, aD.y ) || std::max( aC.y, aD.y ) < std::min( aA.y, aB.y ) )
    {
        return false;
    }

    const int o1 = orientSign( aA, aB, aC );
    const int o2 = orientSign( aA, aB, aD );
    const int o3 = orientSign( aC, aD, aA );
    const int o4 = orientSign( aC, aD, aB );

    if( o1 != o2 && o3 != o4 )
        return true;

    if( o1 == 0 && onSegment( aA, aB, aC ) )
        return true;

    if( o2 == 0 && onSegment( aA, aB, aD ) )
        return true;

    if( o3 == 0 && onSegment( aC, aD, aA ) )
        return true;

    if( o4 == 0 && onSegment( aC, aD, aB ) )
        return true;

    return false;
}


/// Check that a polygon has >= 3 vertices, no zero-length edges, non-zero area and no self-intersection.
bool checkPolygon( const std::vector<NmPt>& aPts, bool aCheckZoneArea, std::string& aReason )
{
    const size_t n = aPts.size();

    if( n < 3 )
    {
        aReason = "Polygon must have at least 3 points";
        return false;
    }

    for( size_t i = 0; i < n; ++i )
    {
        const NmPt& a = aPts[i];
        const NmPt& b = aPts[( i + 1 ) % n];

        if( a.x == b.x && a.y == b.y )
        {
            aReason = "Polygon has a zero-length edge";
            return false;
        }
    }

    for( size_t i = 0; i < n; ++i )
    {
        const NmPt& a = aPts[i];
        const NmPt& b = aPts[( i + 1 ) % n];
        const NmPt& c = aPts[( i + 2 ) % n];

        if( orientSign( a, b, c ) == 0 && ( onSegment( a, b, c ) || onSegment( b, c, a ) ) )
        {
            aReason = "Polygon is self-intersecting";
            return false;
        }
    }

    for( size_t i = 0; i < n; ++i )
    {
        const NmPt& a = aPts[i];
        const NmPt& b = aPts[( i + 1 ) % n];

        for( size_t j = i + 2; j < n; ++j )
        {
            if( i == 0 && j == n - 1 )
                continue;

            const NmPt& c = aPts[j];
            const NmPt& d = aPts[( j + 1 ) % n];

            if( segmentsIntersect( a, b, c, d ) )
            {
                aReason = "Polygon is self-intersecting";
                return false;
            }
        }
    }

    double area2 = 0.0;

    for( size_t i = 0; i < n; ++i )
    {
        const NmPt& a = aPts[i];
        const NmPt& b = aPts[( i + 1 ) % n];
        area2 += ( (double) a.x / kNmPerMm ) * ( (double) b.y / kNmPerMm )
                 - ( (double) b.x / kNmPerMm ) * ( (double) a.y / kNmPerMm );
    }

    const double area = std::fabs( area2 ) * 0.5;

    if( area == 0.0 )
    {
        aReason = "Polygon has zero area";
        return false;
    }

    if( aCheckZoneArea && area < 0.01 )
    {
        aReason = "Zone polygon area is too small (minimum 0.01 mm^2)";
        return false;
    }

    return true;
}


/// True when aP lies inside or on the boundary of a simple polygon.
bool pointInPolygon( const NmPt& aP, const std::vector<NmPt>& aPoly )
{
    const size_t n = aPoly.size();
    bool         inside = false;

    for( size_t i = 0; i < n; ++i )
    {
        const NmPt& a = aPoly[i];
        const NmPt& b = aPoly[( i + 1 ) % n];

        if( onSegment( a, b, aP ) )
            return true;

        if( ( a.y > aP.y ) != ( b.y > aP.y ) )
        {
            const NmPt& lo = a.y < b.y ? a : b;
            const NmPt& hi = a.y < b.y ? b : a;

            if( orientSign( lo, hi, aP ) > 0 )
                inside = !inside;
        }
    }

    return inside;
}


// ---------------------------------------------------------------------------- issue collector

/// Accumulates errors, warnings and notes with a cap against pathological input.
class IssueList
{
public:
    void Error( int aLine, int aCol, const std::string& aMsg )
    {
        ++m_errors;

        if( m_errors <= kMaxIssues )
            m_issues.push_back( { BoardTextIssue::ERROR, aLine, aCol, aMsg } );
    }

    void Warning( int aLine, int aCol, const std::string& aMsg )
    {
        if( m_warnings < kMaxIssues )
            m_issues.push_back( { BoardTextIssue::WARNING, aLine, aCol, aMsg } );

        ++m_warnings;
    }

    void Note( int aLine, int aCol, const std::string& aMsg )
    {
        m_issues.push_back( { BoardTextIssue::NOTE, aLine, aCol, aMsg } );
    }

    int  ErrorCount() const { return m_errors; }
    bool HasErrors() const { return m_errors > 0; }

    std::vector<BoardTextIssue> Finish()
    {
        if( m_errors > kMaxIssues )
        {
            m_issues.push_back( { BoardTextIssue::ERROR, 0, 0,
                                  "Too many errors (" + std::to_string( m_errors ) + " total; further errors omitted)" } );
        }

        std::stable_sort( m_issues.begin(), m_issues.end(),
                          []( const BoardTextIssue& a, const BoardTextIssue& b )
                          {
                              if( a.severity != b.severity )
                                  return a.severity < b.severity;

                              if( a.line != b.line )
                                  return a.line < b.line;

                              return a.column < b.column;
                          } );
        return std::move( m_issues );
    }

private:
    std::vector<BoardTextIssue> m_issues;
    int                         m_errors = 0;
    int                         m_warnings = 0;
};


// ---------------------------------------------------------------------------- strict tokenizer

enum class TokKind : uint8_t
{
    LPAREN,
    RPAREN,
    KEYWORD,
    STRING,
    NUMBER,
    END
};

/// One lexical token with exact integer value (for numbers) and 1-based line/column.
struct Token
{
    TokKind     kind = TokKind::END;
    std::string text;
    int64_t     nm = 0;
    int64_t     intVal = 0;
    bool        hasDecimal = false;
    int         line = 1;
    int         col = 1;
};


/// Strict lexer implementing the lexical rules of docs/board-text.md.
class Tokenizer
{
public:
    Tokenizer( const std::string& aText, IssueList& aIssues ) :
            m_text( aText ),
            m_issues( aIssues )
    {
    }

    std::vector<Token> Run()
    {
        std::vector<Token> out;

        while( m_pos < m_text.size() )
        {
            const unsigned char ch = (unsigned char) m_text[m_pos];

            if( ch == ' ' || ch == '\t' )
            {
                ++m_pos;
                ++m_col;
                continue;
            }

            if( ch == '\n' )
            {
                ++m_pos;
                ++m_line;
                m_col = 1;
                continue;
            }

            if( ch == '\r' )
            {
                if( m_pos + 1 < m_text.size() && m_text[m_pos + 1] == '\n' )
                {
                    m_pos += 2;
                }
                else
                {
                    m_issues.Error( m_line, m_col, "Bare carriage return is not allowed (use LF or CRLF)" );
                    ++m_pos;
                }

                ++m_line;
                m_col = 1;
                continue;
            }

            if( ch == ';' )
            {
                skipComment();
                continue;
            }

            if( ch == '(' )
            {
                out.push_back( { TokKind::LPAREN, "(", 0, 0, false, m_line, m_col } );
                ++m_pos;
                ++m_col;
                continue;
            }

            if( ch == ')' )
            {
                out.push_back( { TokKind::RPAREN, ")", 0, 0, false, m_line, m_col } );
                ++m_pos;
                ++m_col;
                continue;
            }

            if( ch == '"' )
            {
                scanString( out );
                continue;
            }

            if( ch == '-' || ch == '+' || ch == '.' || ( ch >= '0' && ch <= '9' ) )
            {
                scanNumber( out );
                continue;
            }

            if( ch >= 'a' && ch <= 'z' )
            {
                scanKeyword( out );
                continue;
            }

            scanInvalidToken();
        }

        out.push_back( { TokKind::END, "", 0, 0, false, m_line, m_col } );
        return out;
    }

private:
    static bool isDelim( char aCh )
    {
        return aCh == ' ' || aCh == '\t' || aCh == '\r' || aCh == '\n' || aCh == '(' || aCh == ')' || aCh == ';';
    }

    /// Consume one UTF-8 code point starting at m_pos; returns byte length (1..4) or 0 if invalid.
    size_t utf8Len( size_t aPos ) const
    {
        const unsigned char b0 = (unsigned char) m_text[aPos];

        if( b0 < 0x80 )
            return 1;

        size_t need = 0;
        uint32_t cp = 0;

        if( ( b0 & 0xE0 ) == 0xC0 )      { need = 2; cp = b0 & 0x1F; }
        else if( ( b0 & 0xF0 ) == 0xE0 ) { need = 3; cp = b0 & 0x0F; }
        else if( ( b0 & 0xF8 ) == 0xF0 ) { need = 4; cp = b0 & 0x07; }
        else return 0;

        if( aPos + need > m_text.size() )
            return 0;

        for( size_t i = 1; i < need; ++i )
        {
            const unsigned char bi = (unsigned char) m_text[aPos + i];

            if( ( bi & 0xC0 ) != 0x80 )
                return 0;

            cp = ( cp << 6 ) | ( bi & 0x3F );
        }

        if( ( need == 2 && cp < 0x80 ) || ( need == 3 && cp < 0x800 ) || ( need == 4 && ( cp < 0x10000 || cp > 0x10FFFF ) ) )
            return 0;

        if( cp >= 0xD800 && cp <= 0xDFFF )
            return 0;

        return need;
    }

    void skipComment()
    {
        ++m_pos;
        ++m_col;

        while( m_pos < m_text.size() && m_text[m_pos] != '\n' && m_text[m_pos] != '\r' )
        {
            const unsigned char ch = (unsigned char) m_text[m_pos];

            if( ch == 0 )
            {
                m_issues.Error( m_line, m_col, "NUL byte in comment" );
                ++m_pos;
                ++m_col;
                continue;
            }

            if( ch >= 0x80 )
            {
                const size_t n = utf8Len( m_pos );

                if( n == 0 )
                {
                    m_issues.Error( m_line, m_col, "Invalid UTF-8 byte in comment" );
                    ++m_pos;
                    ++m_col;
                }
                else
                {
                    m_pos += n;
                    m_col += (int) n;
                }
            }
            else
            {
                ++m_pos;
                ++m_col;
            }
        }
    }

    void scanString( std::vector<Token>& aOut )
    {
        const int   startLine = m_line;
        const int   startCol = m_col;
        std::string value;
        ++m_pos;
        ++m_col;
        bool closed = false;

        while( m_pos < m_text.size() )
        {
            const unsigned char ch = (unsigned char) m_text[m_pos];

            if( ch == '"' )
            {
                ++m_pos;
                ++m_col;
                closed = true;
                break;
            }

            if( ch == '\n' || ch == '\r' )
            {
                m_issues.Error( startLine, startCol, "Unterminated string literal" );
                return;
            }

            if( ch == '\\' )
            {
                if( m_pos + 1 >= m_text.size() )
                {
                    m_issues.Error( startLine, startCol, "Unterminated string literal" );
                    ++m_pos;
                    ++m_col;
                    return;
                }

                const char esc = m_text[m_pos + 1];

                if( esc == '"' )
                {
                    value.push_back( '"' );
                    m_pos += 2;
                    m_col += 2;
                }
                else if( esc == '\\' )
                {
                    value.push_back( '\\' );
                    m_pos += 2;
                    m_col += 2;
                }
                else if( esc == 'n' )
                {
                    value.push_back( '\n' );
                    m_pos += 2;
                    m_col += 2;
                }
                else if( esc == '\n' || esc == '\r' )
                {
                    m_issues.Error( startLine, startCol, "Unterminated string literal" );
                    ++m_pos;
                    ++m_col;
                    return;
                }
                else
                {
                    std::string shown = ( (unsigned char) esc >= 0x20 && (unsigned char) esc < 0x7F )
                                                ? std::string( 1, esc )
                                                : "?";
                    m_issues.Error( m_line, m_col,
                                    "Invalid string escape '\\" + shown + "' (only \\\", \\\\, \\n are allowed)" );
                    m_pos += 2;
                    m_col += 2;
                }

                continue;
            }

            if( ch < 0x20 && ch != '\t' )
            {
                m_issues.Error( m_line, m_col, "Invalid control character in string" );
                ++m_pos;
                ++m_col;
                continue;
            }

            if( ch >= 0x80 )
            {
                const size_t n = utf8Len( m_pos );

                if( n == 0 )
                {
                    m_issues.Error( m_line, m_col, "Invalid UTF-8 byte in string" );
                    ++m_pos;
                    ++m_col;
                }
                else
                {
                    value.append( m_text, m_pos, n );
                    m_pos += n;
                    m_col += (int) n;
                }

                continue;
            }

            value.push_back( (char) ch );
            ++m_pos;
            ++m_col;
        }

        if( !closed )
        {
            m_issues.Error( startLine, startCol, "Unterminated string literal" );
            return;
        }

        if( m_pos < m_text.size() && !isDelim( m_text[m_pos] ) )
        {
            m_issues.Error( m_line, m_col, "Missing whitespace after string literal" );

            while( m_pos < m_text.size() && !isDelim( m_text[m_pos] ) && m_text[m_pos] != '"' )
            {
                ++m_pos;
                ++m_col;
            }
        }

        aOut.push_back( { TokKind::STRING, std::move( value ), 0, 0, false, startLine, startCol } );
    }

    std::string scanRawWord( int& aStartLine, int& aStartCol )
    {
        aStartLine = m_line;
        aStartCol = m_col;
        const size_t start = m_pos;

        while( m_pos < m_text.size() && !isDelim( m_text[m_pos] ) && m_text[m_pos] != '"' )
        {
            const unsigned char ch = (unsigned char) m_text[m_pos];

            if( ch >= 0x80 )
            {
                const size_t n = utf8Len( m_pos );
                const size_t step = n ? n : 1;
                m_pos += step;
                m_col += (int) step;
            }
            else
            {
                ++m_pos;
                ++m_col;
            }
        }

        return m_text.substr( start, m_pos - start );
    }

    void scanNumber( std::vector<Token>& aOut )
    {
        int               line = 0;
        int               col = 0;
        const std::string raw = scanRawWord( line, col );

        if( m_pos < m_text.size() && m_text[m_pos] == '"' )
            m_issues.Error( m_line, m_col, "Missing whitespace before string literal" );

        if( raw.empty() )
            return;

        if( raw[0] == '+' )
        {
            m_issues.Error( line, col, "Invalid number '" + raw + "': leading '+' is not allowed" );
            return;
        }

        if( raw[0] == '.' )
        {
            m_issues.Error( line, col, "Invalid number '" + raw + "': leading '.' is not allowed" );
            return;
        }

        if( raw.find( ',' ) != std::string::npos )
        {
            m_issues.Error( line, col, "Invalid number '" + raw + "': comma decimal is not allowed" );
            return;
        }

        if( raw.find( 'e' ) != std::string::npos || raw.find( 'E' ) != std::string::npos )
        {
            m_issues.Error( line, col, "Invalid number '" + raw + "': exponent notation is not allowed" );
            return;
        }

        size_t i = 0;
        bool   neg = false;

        if( raw[i] == '-' )
        {
            neg = true;
            ++i;
        }

        if( i >= raw.size() || raw[i] < '0' || raw[i] > '9' )
        {
            m_issues.Error( line, col, "Invalid number '" + raw + "'" );
            return;
        }

        int64_t intPart = 0;
        bool    overflow = false;

        while( i < raw.size() && raw[i] >= '0' && raw[i] <= '9' )
        {
            const int d = raw[i] - '0';

            if( intPart > ( kMaxCoordMm - d ) / 10 )
                overflow = true;
            else
                intPart = intPart * 10 + d;

            ++i;
        }

        bool    hasDec = false;
        int64_t frac = 0;
        int     fracDigits = 0;

        if( i < raw.size() )
        {
            if( raw[i] != '.' )
            {
                m_issues.Error( line, col, "Invalid number '" + raw + "'" );
                return;
            }

            hasDec = true;
            ++i;

            if( i >= raw.size() )
            {
                m_issues.Error( line, col, "Invalid number '" + raw + "': missing digits after '.'" );
                return;
            }

            while( i < raw.size() && raw[i] >= '0' && raw[i] <= '9' )
            {
                if( fracDigits < 6 )
                    frac = frac * 10 + ( raw[i] - '0' );

                ++fracDigits;
                ++i;
            }

            if( i < raw.size() )
            {
                m_issues.Error( line, col, "Invalid number '" + raw + "'" );
                return;
            }

            if( fracDigits == 0 )
            {
                m_issues.Error( line, col, "Invalid number '" + raw + "': missing digits after '.'" );
                return;
            }

            if( fracDigits > 6 )
            {
                m_issues.Error( line, col, "Invalid number '" + raw + "': at most 6 decimal places are allowed" );
                return;
            }

            for( int k = fracDigits; k < 6; ++k )
                frac *= 10;
        }

        if( overflow || ( intPart == kMaxCoordMm && frac > 0 ) )
        {
            m_issues.Error( line, col, "Number out of range: '" + raw + "'" );
            return;
        }

        const int64_t mag = intPart * 1000000LL + frac;
        const int64_t nm = neg ? -mag : mag;
        const int64_t iv = neg ? -intPart : intPart;
        aOut.push_back( { TokKind::NUMBER, raw, nm, iv, hasDec, line, col } );
    }

    void scanKeyword( std::vector<Token>& aOut )
    {
        int               line = 0;
        int               col = 0;
        const std::string raw = scanRawWord( line, col );

        if( m_pos < m_text.size() && m_text[m_pos] == '"' )
            m_issues.Error( m_line, m_col, "Missing whitespace before string literal" );

        for( unsigned char ch : raw )
        {
            if( !( ( ch >= 'a' && ch <= 'z' ) || ( ch >= '0' && ch <= '9' ) || ch == '_' ) )
            {
                m_issues.Error( line, col,
                                "Invalid token '" + raw + "' (keywords use [a-z0-9_]; names must be quoted strings)" );
                return;
            }
        }

        aOut.push_back( { TokKind::KEYWORD, raw, 0, 0, false, line, col } );
    }

    void scanInvalidToken()
    {
        int               line = 0;
        int               col = 0;
        const std::string raw = scanRawWord( line, col );

        if( raw.empty() )
        {
            m_issues.Error( m_line, m_col, "Invalid byte in input" );
            ++m_pos;
            ++m_col;
            return;
        }

        bool printable = true;

        for( unsigned char ch : raw )
        {
            if( ch < 0x20 || ch >= 0x7F )
                printable = false;
        }

        if( printable )
        {
            m_issues.Error( line, col,
                            "Unexpected unquoted token '" + raw
                                    + "' (names must be quoted strings; keywords are lowercase)" );
        }
        else
        {
            m_issues.Error( line, col, "Invalid character in input" );
        }
    }

    const std::string& m_text;
    IssueList&         m_issues;
    size_t             m_pos = 0;
    int                m_line = 1;
    int                m_col = 1;
};


// ---------------------------------------------------------------------------- S-expression AST

/// One AST node produced by the strict S-expression parser.
struct Node
{
    enum class Kind : uint8_t
    {
        LIST,
        KEYWORD,
        STRING,
        NUMBER
    };

    Kind              kind = Kind::LIST;
    std::string       text;
    int64_t           nm = 0;
    int64_t           intVal = 0;
    bool              hasDecimal = false;
    int               line = 0;
    int               col = 0;
    std::vector<Node> children;

    const std::string& Head() const
    {
        static const std::string empty;
        return kind == Kind::LIST && !children.empty() && children[0].kind == Kind::KEYWORD ? children[0].text : empty;
    }
};


/// Strict recursive-descent S-expression parser with depth limit and multi-error recovery.
class Parser
{
public:
    Parser( const std::vector<Token>& aTokens, IssueList& aIssues ) :
            m_toks( aTokens ),
            m_issues( aIssues )
    {
    }

    bool ParseRoot( Node& aOut )
    {
        while( cur().kind == TokKind::RPAREN )
        {
            m_issues.Error( cur().line, cur().col, "Unexpected ')'" );
            ++m_pos;
        }

        if( cur().kind == TokKind::END )
        {
            if( !m_issues.HasErrors() )
                m_issues.Error( cur().line, cur().col, "Empty board text (expected '(netloom_board ...)')" );

            return false;
        }

        if( cur().kind != TokKind::LPAREN )
        {
            m_issues.Error( cur().line, cur().col, "Expected '(' at start of board" );

            while( cur().kind != TokKind::END && cur().kind != TokKind::LPAREN )
                ++m_pos;

            if( cur().kind != TokKind::LPAREN )
                return false;
        }

        bool ok = parseList( aOut, 0 );

        while( cur().kind != TokKind::END )
        {
            if( cur().kind == TokKind::RPAREN )
            {
                m_issues.Error( cur().line, cur().col, "Extra ')' after root expression" );
                ++m_pos;
            }
            else if( cur().kind == TokKind::LPAREN )
            {
                m_issues.Error( cur().line, cur().col, "Unexpected extra top-level expression" );
                Node ignored;
                parseList( ignored, 0 );
            }
            else
            {
                m_issues.Error( cur().line, cur().col, "Unexpected trailing token after root expression" );
                ++m_pos;
            }
        }

        return ok;
    }

private:
    const Token& cur() const { return m_toks[m_pos < m_toks.size() ? m_pos : m_toks.size() - 1]; }

    bool parseList( Node& aOut, int aDepth )
    {
        const Token& open = cur();
        aOut = Node {};
        aOut.kind = Node::Kind::LIST;
        aOut.line = open.line;
        aOut.col = open.col;
        ++m_pos;

        if( aDepth >= kMaxDepth )
        {
            m_issues.Error( open.line, open.col, "Nesting too deep" );
            int depth = 1;

            while( cur().kind != TokKind::END && depth > 0 )
            {
                if( cur().kind == TokKind::LPAREN )
                    ++depth;
                else if( cur().kind == TokKind::RPAREN )
                    --depth;

                ++m_pos;
            }

            return false;
        }

        while( cur().kind != TokKind::END && cur().kind != TokKind::RPAREN )
        {
            if( cur().kind == TokKind::LPAREN )
            {
                Node child;
                parseList( child, aDepth + 1 );
                aOut.children.push_back( std::move( child ) );
            }
            else
            {
                const Token& t = cur();
                Node         atom;
                atom.kind = t.kind == TokKind::KEYWORD  ? Node::Kind::KEYWORD
                            : t.kind == TokKind::STRING ? Node::Kind::STRING
                                                        : Node::Kind::NUMBER;
                atom.text = t.text;
                atom.nm = t.nm;
                atom.intVal = t.intVal;
                atom.hasDecimal = t.hasDecimal;
                atom.line = t.line;
                atom.col = t.col;
                aOut.children.push_back( std::move( atom ) );
                ++m_pos;
            }
        }

        if( cur().kind == TokKind::RPAREN )
        {
            ++m_pos;
        }
        else
        {
            m_issues.Error( cur().line, cur().col,
                            "Missing ')' for '(' at line " + std::to_string( open.line ) + ", column "
                                    + std::to_string( open.col ) );
        }

        if( aOut.children.empty() )
        {
            m_issues.Error( open.line, open.col, "Empty list '()'" );
            return false;
        }

        if( aOut.children[0].kind != Node::Kind::KEYWORD )
        {
            const char* got = aOut.children[0].kind == Node::Kind::STRING   ? "string"
                              : aOut.children[0].kind == Node::Kind::NUMBER ? "number"
                                                                            : "list";
            m_issues.Error( aOut.children[0].line, aOut.children[0].col,
                            std::string( "Expected keyword after '(', got " ) + got );
            return false;
        }

        return true;
    }

    const std::vector<Token>& m_toks;
    IssueList&                m_issues;
    size_t                    m_pos = 0;
};


// ---------------------------------------------------------------------------- validated board spec

struct FpSpec
{
    std::string                                      ref;
    std::string                                      fpid;
    std::string                                      libText;
    std::string                                      value;
    bool                                             hasValue = false;
    NmPt                                             pos;
    int64_t                                          angleUDeg = 0;
    bool                                             locked = false;
    std::vector<std::pair<std::string, std::string>> fields;
    std::vector<std::pair<std::string, std::string>> pads;
    int                                              line = 0;
    int                                              col = 0;
};

struct TrackSpec
{
    std::string       layer;
    std::string       net;
    int64_t           widthNm = 0;
    std::vector<NmPt> pts;
    int               line = 0;
    int               col = 0;
};

struct ViaSpec
{
    NmPt        pos;
    int64_t     sizeNm = 0;
    int64_t     drillNm = 0;
    std::string net;
    std::string layerA;
    std::string layerB;
    bool        hasLayers = false;
    int         line = 0;
    int         col = 0;
};

struct ZoneSpec
{
    std::string              net;
    std::vector<std::string> layers;
    std::vector<NmPt>        poly;
    int                      priority = 0;
    int64_t                  clearanceNm = kDefaultClearanceNm;
    int64_t                  minWidthNm = kDefaultMinWidthNm;
    PadConnection            connect = PadConnection::THERMAL;
    int64_t                  thermalGapNm = kDefaultThermalGapNm;
    int64_t                  thermalSpokeNm = kDefaultThermalSpokeNm;
    bool                     fill = true;
    int                      line = 0;
    int                      col = 0;
};

struct BoardSpec
{
    int                      copperLayers = 2;
    int64_t                  thicknessNm = kDefaultThicknessNm;
    bool                     hasGenerator = false;
    std::string              generatorName;
    std::string              generatorVersion;
    int                      generatorLine = 0;
    int                      generatorCol = 0;
    bool                     outlineValid = false;
    bool                     outlineIsRect = false;
    NmPt                     rectA;
    NmPt                     rectB;
    std::vector<NmPt>        outlinePoly;
    std::vector<std::string> nets;
    std::unordered_set<std::string> netSet;
    std::vector<FpSpec>      footprints;
    std::vector<TrackSpec>   tracks;
    std::vector<ViaSpec>     vias;
    std::vector<ZoneSpec>    zones;

    // default usage counters for NOTE reporting
    int defThickness = 0;
    int defFpAngle = 0;
    int defFpSide = 0;
    int defFpValue = 0;
    int defFpLocked = 0;
    int defViaLayers = 0;
    int defZonePriority = 0;
    int defZoneClearance = 0;
    int defZoneMinWidth = 0;
    int defZoneConnect = 0;
    int defZoneThermalGap = 0;
    int defZoneThermalSpoke = 0;
    int defZoneFill = 0;
};


/// Cached lookup of a library footprint and its pad numbers.
struct CachedLibFp
{
    bool                            found = false;
    bool                            valid = false;
    std::string                     text;
    std::unordered_set<std::string> pads;
};


/// Return stack order 0..aCopperLayers-1 if aLayer is a copper layer of the board, else -1.
int copperLayerOrder( const std::string& aLayer, int aCopperLayers )
{
    if( aLayer == "F.Cu" )
        return 0;

    if( aLayer == "B.Cu" )
        return aCopperLayers - 1;

    if( aLayer.size() > 5 && aLayer.compare( 0, 2, "In" ) == 0 && aLayer.compare( aLayer.size() - 3, 3, ".Cu" ) == 0 )
    {
        if( aLayer[2] == '0' )
            return -1;

        int n = 0;

        for( size_t i = 2; i < aLayer.size() - 3; ++i )
        {
            if( aLayer[i] < '0' || aLayer[i] > '9' )
                return -1;

            n = n * 10 + ( aLayer[i] - '0' );

            if( n > 32 )
                return -1;
        }

        if( n >= 1 && n <= aCopperLayers - 2 )
            return n;
    }

    return -1;
}


/// Whole-document validator for the AST against docs/board-text.md.
class Checker
{
public:
    Checker( const Node& aRoot, const FootprintSource& aLibrary, IssueList& aIssues, BoardSpec& aSpec ) :
            m_root( aRoot ),
            m_library( aLibrary ),
            m_issues( aIssues ),
            m_spec( aSpec )
    {
    }

    void Run()
    {
        if( m_root.Head() != "netloom_board" )
        {
            m_issues.Error( m_root.line, m_root.col,
                            "Expected root keyword 'netloom_board', got '" + m_root.Head() + "'" );
            return;
        }

        if( m_root.children.size() < 2 )
        {
            m_issues.Error( m_root.line, m_root.col, "Missing '(version 1)' element" );
            m_issues.Error( m_root.line, m_root.col, "Missing '(board ...)' element" );
            m_issues.Error( m_root.line, m_root.col, "Missing '(outline ...)' element" );
            return;
        }

        const Node& first = m_root.children[1];

        if( first.kind != Node::Kind::LIST || first.Head() != "version" )
            m_issues.Error( first.line, first.col, "'version' must be the first element in 'netloom_board'" );

        int              versionCount = 0;
        int              boardCount = 0;
        int              outlineCount = 0;
        int              netsCount = 0;
        int              genCount = 0;
        std::vector<size_t> deferred;

        // Pass 1: version, generator, board, outline, nets (so layers and nets are known in any order)
        for( size_t i = 1; i < m_root.children.size(); ++i )
        {
            const Node& c = m_root.children[i];

            if( c.kind != Node::Kind::LIST )
            {
                m_issues.Error( c.line, c.col, "Expected element list inside 'netloom_board'" );
                continue;
            }

            const std::string& h = c.Head();

            if( h.empty() )
                continue;

            if( h == "version" )
            {
                if( ++versionCount > 1 )
                    m_issues.Error( c.line, c.col, "Duplicate 'version' element" );
                else
                    checkVersion( c );
            }
            else if( h == "generator" )
            {
                if( ++genCount > 1 )
                    m_issues.Error( c.line, c.col, "Duplicate 'generator' element" );
                else
                    checkGenerator( c );
            }
            else if( h == "board" )
            {
                if( ++boardCount > 1 )
                    m_issues.Error( c.line, c.col, "Duplicate 'board' element (allowed only once)" );
                else
                    checkBoard( c );
            }
            else if( h == "outline" )
            {
                if( ++outlineCount > 1 )
                    m_issues.Error( c.line, c.col, "Duplicate 'outline' element (allowed only once)" );
                else
                    checkOutline( c );
            }
            else if( h == "nets" )
            {
                if( ++netsCount > 1 )
                    m_issues.Error( c.line, c.col, "Duplicate 'nets' element (allowed at most once)" );
                else
                    checkNets( c );
            }
            else if( h == "footprint" || h == "track" || h == "via" || h == "zone" )
            {
                deferred.push_back( i );
            }
            else
            {
                m_issues.Error( c.children[0].line, c.children[0].col, "Unknown top-level keyword '" + h + "'" );
            }
        }

        if( versionCount == 0 )
            m_issues.Error( m_root.line, m_root.col, "Missing '(version 1)' element" );

        if( boardCount == 0 )
            m_issues.Error( m_root.line, m_root.col, "Missing '(board ...)' element" );

        if( outlineCount == 0 )
            m_issues.Error( m_root.line, m_root.col, "Missing '(outline ...)' element" );

        // Pass 2: footprints, tracks, vias, zones
        for( size_t idx : deferred )
        {
            const Node&        c = m_root.children[idx];
            const std::string& h = c.Head();

            if( h == "footprint" )
                checkFootprint( c );
            else if( h == "track" )
                checkTrack( c );
            else if( h == "via" )
                checkVia( c );
            else if( h == "zone" )
                checkZone( c );
        }

        checkOutlineWarnings();
        emitNotes();
    }

private:
    bool expectString( const Node& aNode, const char* aWhat, std::string& aOut )
    {
        if( aNode.kind != Node::Kind::STRING )
        {
            m_issues.Error( aNode.line, aNode.col, std::string( "Expected quoted string for " ) + aWhat );
            return false;
        }

        aOut = aNode.text;
        return true;
    }

    bool expectNumber( const Node& aNode, const char* aWhat, int64_t& aOutNm )
    {
        if( aNode.kind != Node::Kind::NUMBER )
        {
            m_issues.Error( aNode.line, aNode.col, std::string( "Expected number for " ) + aWhat );
            return false;
        }

        aOutNm = aNode.nm;
        return true;
    }

    bool expectInteger( const Node& aNode, const char* aWhat, int64_t& aOut )
    {
        if( aNode.kind != Node::Kind::NUMBER || aNode.hasDecimal )
        {
            m_issues.Error( aNode.line, aNode.col, std::string( "Expected integer for " ) + aWhat );
            return false;
        }

        aOut = aNode.intVal;
        return true;
    }

    bool expectBool( const Node& aNode, const char* aWhat, bool& aOut )
    {
        if( aNode.kind != Node::Kind::KEYWORD || ( aNode.text != "yes" && aNode.text != "no" ) )
        {
            m_issues.Error( aNode.line, aNode.col, std::string( "Expected 'yes' or 'no' for " ) + aWhat );
            return false;
        }

        aOut = aNode.text == "yes";
        return true;
    }

    bool parseXY( const Node& aNode, NmPt& aOut )
    {
        if( aNode.kind != Node::Kind::LIST || aNode.Head() != "xy" )
        {
            m_issues.Error( aNode.line, aNode.col, "Expected '(xy X Y)'" );
            return false;
        }

        if( aNode.children.size() != 3 )
        {
            m_issues.Error( aNode.line, aNode.col, "'xy' expects exactly 2 numbers (X Y)" );
            return false;
        }

        int64_t x = 0;
        int64_t y = 0;
        bool    ok = expectNumber( aNode.children[1], "xy X", x );
        ok &= expectNumber( aNode.children[2], "xy Y", y );

        if( ok )
            aOut = { x, y, aNode.line, aNode.col };

        return ok;
    }

    bool checkNetRef( const Node& aNode, const std::string& aNet )
    {
        if( aNet.empty() )
            return true;

        if( m_spec.netSet.count( aNet ) == 0 )
        {
            m_issues.Error( aNode.line, aNode.col, "Undeclared net '" + aNet + "'" );
            return false;
        }

        return true;
    }

    int checkCopperLayer( const Node& aNode, const std::string& aLayer )
    {
        const int order = copperLayerOrder( aLayer, m_spec.copperLayers );

        if( order < 0 )
        {
            m_issues.Error( aNode.line, aNode.col,
                            "Layer '" + aLayer + "' is not a copper layer of this "
                                    + std::to_string( m_spec.copperLayers ) + "-layer board" );
        }

        return order;
    }

    void checkVersion( const Node& aNode )
    {
        if( aNode.children.size() != 2 )
        {
            m_issues.Error( aNode.line, aNode.col, "'version' expects exactly 1 integer argument" );
            return;
        }

        int64_t ver = 0;

        if( !expectInteger( aNode.children[1], "version", ver ) )
            return;

        if( ver != 1 )
        {
            m_issues.Error( aNode.children[1].line, aNode.children[1].col,
                            "Unsupported version " + std::to_string( ver ) + " (only version 1 is supported)" );
        }
    }

    void checkGenerator( const Node& aNode )
    {
        if( aNode.children.size() != 3 )
        {
            m_issues.Error( aNode.line, aNode.col, "'generator' expects 2 string arguments (name, version)" );
            return;
        }

        std::string name, ver;
        const bool  ok1 = expectString( aNode.children[1], "generator name", name );
        const bool  ok2 = expectString( aNode.children[2], "generator version", ver );

        if( ok1 && ok2 )
        {
            m_spec.hasGenerator = true;
            m_spec.generatorName = std::move( name );
            m_spec.generatorVersion = std::move( ver );
            m_spec.generatorLine = aNode.line;
            m_spec.generatorCol = aNode.col;
        }
    }

    void checkBoard( const Node& aNode )
    {
        bool hasCopper = false;
        bool hasThick = false;

        for( size_t i = 1; i < aNode.children.size(); ++i )
        {
            const Node& c = aNode.children[i];

            if( c.kind != Node::Kind::LIST )
            {
                m_issues.Error( c.line, c.col, "Unexpected atom inside 'board'" );
                continue;
            }

            const std::string& h = c.Head();

            if( h.empty() )
                continue;

            if( h == "copper_layers" )
            {
                if( hasCopper )
                {
                    m_issues.Error( c.line, c.col, "Duplicate 'copper_layers' in 'board'" );
                    continue;
                }

                hasCopper = true;

                if( c.children.size() != 2 )
                {
                    m_issues.Error( c.line, c.col, "'copper_layers' expects 1 integer argument" );
                    continue;
                }

                int64_t n = 0;

                if( expectInteger( c.children[1], "copper_layers", n ) )
                {
                    if( n < 2 || n > 32 || ( n % 2 ) != 0 )
                    {
                        m_issues.Error( c.children[1].line, c.children[1].col,
                                        "copper_layers must be an even integer in 2..32 (got " + std::to_string( n )
                                                + ")" );
                    }
                    else
                    {
                        m_spec.copperLayers = (int) n;
                    }
                }
            }
            else if( h == "thickness" )
            {
                if( hasThick )
                {
                    m_issues.Error( c.line, c.col, "Duplicate 'thickness' in 'board'" );
                    continue;
                }

                hasThick = true;

                if( c.children.size() != 2 )
                {
                    m_issues.Error( c.line, c.col, "'thickness' expects 1 number argument" );
                    continue;
                }

                int64_t t = 0;

                if( expectNumber( c.children[1], "thickness", t ) )
                {
                    if( t <= 0 )
                        m_issues.Error( c.children[1].line, c.children[1].col, "Board thickness must be > 0" );
                    else
                        m_spec.thicknessNm = t;
                }
            }
            else
            {
                m_issues.Error( c.children[0].line, c.children[0].col, "Unknown keyword '" + h + "' in 'board'" );
            }
        }

        if( !hasCopper )
            m_issues.Error( aNode.line, aNode.col, "Missing '(copper_layers N)' in 'board'" );

        if( !hasThick )
            ++m_spec.defThickness;
    }

    void checkOutline( const Node& aNode )
    {
        if( aNode.children.size() != 2 || aNode.children[1].kind != Node::Kind::LIST )
        {
            m_issues.Error( aNode.line, aNode.col, "'outline' expects a single '(rect ...)' or '(polygon ...)'" );
            return;
        }

        const Node&        shape = aNode.children[1];
        const std::string& h = shape.Head();

        if( h.empty() )
            return;

        if( h == "rect" )
        {
            if( shape.children.size() != 5 )
            {
                m_issues.Error( shape.line, shape.col, "'rect' expects 4 numbers (X0 Y0 X1 Y1)" );
                return;
            }

            int64_t x0 = 0, y0 = 0, x1 = 0, y1 = 0;
            bool    ok = expectNumber( shape.children[1], "rect X0", x0 );
            ok &= expectNumber( shape.children[2], "rect Y0", y0 );
            ok &= expectNumber( shape.children[3], "rect X1", x1 );
            ok &= expectNumber( shape.children[4], "rect Y1", y1 );

            if( !ok )
                return;

            if( x0 >= x1 )
            {
                m_issues.Error( shape.line, shape.col, "Outline rect requires X0 < X1" );
                ok = false;
            }

            if( y0 >= y1 )
            {
                m_issues.Error( shape.line, shape.col, "Outline rect requires Y0 < Y1" );
                ok = false;
            }

            if( ok && ( x1 - x0 < 1000 || y1 - y0 < 1000 ) )
            {
                m_issues.Error( shape.line, shape.col, "Outline rect is too small (minimum 0.001 mm per side)" );
                ok = false;
            }

            if( ok )
            {
                m_spec.outlineIsRect = true;
                m_spec.rectA = { x0, y0, shape.line, shape.col };
                m_spec.rectB = { x1, y1, shape.line, shape.col };
                m_spec.outlineValid = true;
            }
        }
        else if( h == "polygon" )
        {
            std::vector<NmPt> pts;
            bool              ok = true;

            for( size_t i = 1; i < shape.children.size(); ++i )
            {
                NmPt p;

                if( parseXY( shape.children[i], p ) )
                    pts.push_back( p );
                else
                    ok = false;
            }

            if( ok )
            {
                std::string reason;

                if( !checkPolygon( pts, false, reason ) )
                    m_issues.Error( shape.line, shape.col, "Invalid outline polygon: " + reason );
                else
                {
                    m_spec.outlineIsRect = false;
                    m_spec.outlinePoly = std::move( pts );
                    m_spec.outlineValid = true;
                }
            }
        }
        else
        {
            m_issues.Error( shape.children[0].line, shape.children[0].col,
                            "Unknown outline shape '" + h + "' (expected 'rect' or 'polygon')" );
        }
    }

    void checkNets( const Node& aNode )
    {
        for( size_t i = 1; i < aNode.children.size(); ++i )
        {
            const Node& c = aNode.children[i];
            std::string name;

            if( !expectString( c, "net name", name ) )
                continue;

            if( name.empty() )
            {
                m_issues.Error( c.line, c.col, "Net name cannot be empty" );
                continue;
            }

            if( !m_spec.netSet.insert( name ).second )
            {
                m_issues.Error( c.line, c.col, "Duplicate net '" + name + "'" );
                continue;
            }

            m_spec.nets.push_back( std::move( name ) );
        }
    }

    const CachedLibFp& lookupFootprint( const std::string& aFpid )
    {
        auto it = m_fpCache.find( aFpid );

        if( it != m_fpCache.end() )
            return it->second;

        CachedLibFp entry;

        if( m_library && m_library( aFpid, entry.text ) && !entry.text.empty() )
        {
            entry.found = true;

            try
            {
                SPool   pool;
                SReader reader( entry.text.data(), entry.text.size() );
                N       root = reader.ParseAll( pool );

                if( root && root.isList() && root.head() != "footprint" && root.head() != "module" )
                    root = root.first();

                if( root && root.isList() && ( root.head() == "footprint" || root.head() == "module" ) )
                {
                    entry.valid = true;

                    for( N c = root.arg( 1 ); c; c = c.next() )
                    {
                        if( c.isList() && c.head() == "pad" )
                        {
                            const std::string num( c.str( 0 ) );

                            if( !num.empty() )
                                entry.pads.insert( num );
                        }
                    }
                }
            }
            catch( ... )
            {
                entry.valid = false;
            }
        }

        return m_fpCache.emplace( aFpid, std::move( entry ) ).first->second;
    }

    void checkFootprint( const Node& aNode )
    {
        if( aNode.children.size() < 3 )
        {
            m_issues.Error( aNode.line, aNode.col, "'footprint' requires reference, library id and '(at ...)'" );
            return;
        }

        FpSpec fp;
        fp.line = aNode.line;
        fp.col = aNode.col;

        const bool refOk = expectString( aNode.children[1], "footprint reference", fp.ref );
        const bool fpidOk = expectString( aNode.children[2], "footprint library id", fp.fpid );

        if( refOk )
        {
            if( fp.ref.empty() )
                m_issues.Error( aNode.children[1].line, aNode.children[1].col, "Footprint reference cannot be empty" );
            else if( !m_refs.insert( fp.ref ).second )
                m_issues.Error( aNode.children[1].line, aNode.children[1].col,
                                "Duplicate footprint reference '" + fp.ref + "'" );
        }

        const CachedLibFp* lib = nullptr;

        if( fpidOk )
        {
            if( fp.fpid.empty() )
            {
                m_issues.Error( aNode.children[2].line, aNode.children[2].col, "Footprint library id cannot be empty" );
            }
            else
            {
                lib = &lookupFootprint( fp.fpid );

                if( !lib->found )
                {
                    m_issues.Error( aNode.children[2].line, aNode.children[2].col,
                                    "Unknown footprint '" + fp.fpid + "'" );
                }
                else if( !lib->valid )
                {
                    m_issues.Error( aNode.children[2].line, aNode.children[2].col,
                                    "Library footprint '" + fp.fpid + "' is not a valid .kicad_mod file" );
                }
                else
                {
                    fp.libText = lib->text;
                }
            }
        }

        bool                            hasAt = false;
        bool                            hasAngle = false;
        bool                            hasSide = false;
        bool                            hasLocked = false;
        std::unordered_set<std::string> seenFields;
        std::unordered_set<std::string> seenPads;

        for( size_t i = 3; i < aNode.children.size(); ++i )
        {
            const Node& c = aNode.children[i];

            if( c.kind != Node::Kind::LIST )
            {
                m_issues.Error( c.line, c.col, "Unexpected atom inside 'footprint'" );
                continue;
            }

            const std::string& h = c.Head();

            if( h.empty() )
                continue;

            if( h == "at" )
            {
                if( hasAt )
                {
                    m_issues.Error( c.line, c.col, "Duplicate 'at' in footprint" );
                    continue;
                }

                hasAt = true;

                if( c.children.size() != 3 && c.children.size() != 4 )
                {
                    m_issues.Error( c.line, c.col, "'at' expects 2 or 3 numbers (X Y [ANGLE])" );
                    continue;
                }

                int64_t x = 0;
                int64_t y = 0;
                bool    ok = expectNumber( c.children[1], "at X", x );
                ok &= expectNumber( c.children[2], "at Y", y );

                if( c.children.size() == 4 )
                {
                    hasAngle = true;
                    ok &= expectNumber( c.children[3], "at angle", fp.angleUDeg );
                }

                if( ok )
                    fp.pos = { x, y, c.line, c.col };
            }
            else if( h == "side" )
            {
                if( hasSide )
                {
                    m_issues.Error( c.line, c.col, "Duplicate 'side' in footprint" );
                    continue;
                }

                hasSide = true;

                if( c.children.size() != 2 || c.children[1].kind != Node::Kind::KEYWORD
                    || ( c.children[1].text != "front" && c.children[1].text != "back" ) )
                {
                    m_issues.Error( c.line, c.col, "'side' expects keyword 'front' or 'back'" );
                    continue;
                }

                if( c.children[1].text == "back" )
                {
                    m_issues.Error( c.children[1].line, c.children[1].col,
                                    "Back-side placement is not supported yet (version 1 needs the footprint flip, not done)" );
                }
            }
            else if( h == "value" )
            {
                if( fp.hasValue )
                {
                    m_issues.Error( c.line, c.col, "Duplicate 'value' in footprint" );
                    continue;
                }

                fp.hasValue = true;

                if( c.children.size() != 2 )
                    m_issues.Error( c.line, c.col, "'value' expects 1 string argument" );
                else
                    expectString( c.children[1], "footprint value", fp.value );
            }
            else if( h == "field" )
            {
                if( c.children.size() != 3 )
                {
                    m_issues.Error( c.line, c.col, "'field' expects 2 string arguments (name, value)" );
                    continue;
                }

                std::string fname, fval;
                const bool  ok1 = expectString( c.children[1], "field name", fname );
                const bool  ok2 = expectString( c.children[2], "field value", fval );

                if( ok1 && ok2 )
                {
                    if( fname.empty() )
                        m_issues.Error( c.children[1].line, c.children[1].col, "Field name cannot be empty" );
                    else if( fname == "Reference" || fname == "Value" )
                        m_issues.Error( c.children[1].line, c.children[1].col,
                                        "Use footprint header / '(value ...)' instead of field '" + fname + "'" );
                    else if( !seenFields.insert( fname ).second )
                        m_issues.Error( c.children[1].line, c.children[1].col,
                                        "Duplicate field '" + fname + "' in footprint" );
                    else
                        fp.fields.emplace_back( std::move( fname ), std::move( fval ) );
                }
            }
            else if( h == "pad" )
            {
                if( c.children.size() != 3 )
                {
                    m_issues.Error( c.line, c.col, "'pad' expects 2 string arguments (number, net)" );
                    continue;
                }

                std::string pnum, pnet;
                const bool  ok1 = expectString( c.children[1], "pad number", pnum );
                const bool  ok2 = expectString( c.children[2], "pad net", pnet );

                if( ok1 && ok2 )
                {
                    if( pnum.empty() )
                        m_issues.Error( c.children[1].line, c.children[1].col, "Pad number cannot be empty" );
                    else if( !seenPads.insert( pnum ).second )
                        m_issues.Error( c.children[1].line, c.children[1].col,
                                        "Duplicate pad '" + pnum + "' in footprint" );
                    else if( lib && lib->valid && lib->pads.count( pnum ) == 0 )
                        m_issues.Error( c.children[1].line, c.children[1].col,
                                        "Unknown pad '" + pnum + "' in footprint '" + fp.fpid + "'" );

                    checkNetRef( c.children[2], pnet );
                    fp.pads.emplace_back( std::move( pnum ), std::move( pnet ) );
                }
            }
            else if( h == "locked" )
            {
                if( hasLocked )
                {
                    m_issues.Error( c.line, c.col, "Duplicate 'locked' in footprint" );
                    continue;
                }

                hasLocked = true;

                if( c.children.size() != 2 )
                    m_issues.Error( c.line, c.col, "'locked' expects 'yes' or 'no'" );
                else
                    expectBool( c.children[1], "locked", fp.locked );
            }
            else
            {
                m_issues.Error( c.children[0].line, c.children[0].col, "Unknown keyword '" + h + "' in 'footprint'" );
            }
        }

        if( !hasAt )
            m_issues.Error( aNode.line, aNode.col, "Missing '(at X Y [ANGLE])' in footprint" );

        if( hasAt && !hasAngle )
            ++m_spec.defFpAngle;

        if( !hasSide )
            ++m_spec.defFpSide;

        if( !fp.hasValue )
            ++m_spec.defFpValue;

        if( !hasLocked )
            ++m_spec.defFpLocked;

        m_spec.footprints.push_back( std::move( fp ) );
    }

    void checkTrack( const Node& aNode )
    {
        if( aNode.children.size() < 6 )
        {
            m_issues.Error( aNode.line, aNode.col,
                            "'track' requires layer, width, net and at least 2 '(xy X Y)' points" );
            return;
        }

        TrackSpec tr;
        tr.line = aNode.line;
        tr.col = aNode.col;

        if( expectString( aNode.children[1], "track layer", tr.layer ) )
            checkCopperLayer( aNode.children[1], tr.layer );

        if( expectNumber( aNode.children[2], "track width", tr.widthNm ) )
        {
            if( tr.widthNm <= 0 )
                m_issues.Error( aNode.children[2].line, aNode.children[2].col, "Track width must be > 0" );
            else if( tr.widthNm > kMaxDimNm )
                m_issues.Error( aNode.children[2].line, aNode.children[2].col, "Track width exceeds 100 mm" );
        }

        if( expectString( aNode.children[3], "track net", tr.net ) )
            checkNetRef( aNode.children[3], tr.net );

        for( size_t i = 4; i < aNode.children.size(); ++i )
        {
            NmPt p;

            if( parseXY( aNode.children[i], p ) )
            {
                if( !tr.pts.empty() && tr.pts.back().x == p.x && tr.pts.back().y == p.y )
                    m_issues.Error( p.line, p.col, "Zero-length track segment" );

                tr.pts.push_back( p );
            }
        }

        m_spec.tracks.push_back( std::move( tr ) );
    }

    void checkVia( const Node& aNode )
    {
        if( aNode.children.size() != 6 && aNode.children.size() != 7 )
        {
            m_issues.Error( aNode.line, aNode.col,
                            "'via' expects X Y SIZE DRILL \"NET\" and optional '(layers \"A\" \"B\")'" );
            return;
        }

        ViaSpec v;
        v.line = aNode.line;
        v.col = aNode.col;

        expectNumber( aNode.children[1], "via X", v.pos.x );
        expectNumber( aNode.children[2], "via Y", v.pos.y );
        v.pos.line = aNode.line;
        v.pos.col = aNode.col;

        const bool sizeOk = expectNumber( aNode.children[3], "via size", v.sizeNm );
        const bool drillOk = expectNumber( aNode.children[4], "via drill", v.drillNm );

        if( drillOk && v.drillNm <= 0 )
            m_issues.Error( aNode.children[4].line, aNode.children[4].col, "Via drill must be > 0" );

        if( sizeOk && v.sizeNm <= 0 )
            m_issues.Error( aNode.children[3].line, aNode.children[3].col, "Via size must be > 0" );

        if( sizeOk && drillOk && v.drillNm > 0 && v.sizeNm > 0 && v.drillNm >= v.sizeNm )
            m_issues.Error( aNode.children[4].line, aNode.children[4].col, "Via drill must be smaller than via size" );

        if( expectString( aNode.children[5], "via net", v.net ) )
            checkNetRef( aNode.children[5], v.net );

        if( aNode.children.size() == 7 )
        {
            const Node& lay = aNode.children[6];

            if( lay.kind != Node::Kind::LIST || lay.Head() != "layers" )
            {
                m_issues.Error( lay.line, lay.col, "Expected '(layers \"A\" \"B\")' in 'via'" );
            }
            else if( lay.children.size() != 3 )
            {
                m_issues.Error( lay.line, lay.col, "Via 'layers' expects exactly 2 layer strings" );
            }
            else
            {
                v.hasLayers = true;
                const bool aOk = expectString( lay.children[1], "via top layer", v.layerA );
                const bool bOk = expectString( lay.children[2], "via bottom layer", v.layerB );
                const int  ordA = aOk ? checkCopperLayer( lay.children[1], v.layerA ) : -1;
                const int  ordB = bOk ? checkCopperLayer( lay.children[2], v.layerB ) : -1;

                if( ordA >= 0 && ordB >= 0 && ordA >= ordB )
                {
                    m_issues.Error( lay.line, lay.col,
                                    "Via layer '" + v.layerA + "' must be above '" + v.layerB + "' in the stack" );
                }
            }
        }
        else
        {
            ++m_spec.defViaLayers;
        }

        m_spec.vias.push_back( std::move( v ) );
    }

    void checkZone( const Node& aNode )
    {
        if( aNode.children.size() < 4 )
        {
            m_issues.Error( aNode.line, aNode.col, "'zone' requires net, '(layers ...)' and '(polygon ...)'" );
            return;
        }

        ZoneSpec z;
        z.line = aNode.line;
        z.col = aNode.col;

        if( expectString( aNode.children[1], "zone net", z.net ) )
            checkNetRef( aNode.children[1], z.net );

        bool hasLayers = false;
        bool hasPoly = false;
        bool hasPrio = false;
        bool hasClear = false;
        bool hasMinW = false;
        bool hasConn = false;
        bool hasGap = false;
        bool hasSpoke = false;
        bool hasFill = false;

        for( size_t i = 2; i < aNode.children.size(); ++i )
        {
            const Node& c = aNode.children[i];

            if( c.kind != Node::Kind::LIST )
            {
                m_issues.Error( c.line, c.col, "Unexpected atom inside 'zone'" );
                continue;
            }

            const std::string& h = c.Head();

            if( h.empty() )
                continue;

            if( h == "layers" )
            {
                if( hasLayers )
                {
                    m_issues.Error( c.line, c.col, "Duplicate 'layers' in zone" );
                    continue;
                }

                hasLayers = true;

                if( c.children.size() < 2 )
                {
                    m_issues.Error( c.line, c.col, "Zone 'layers' requires at least 1 copper layer" );
                    continue;
                }

                std::unordered_set<std::string> seen;

                for( size_t k = 1; k < c.children.size(); ++k )
                {
                    std::string lname;

                    if( !expectString( c.children[k], "zone layer", lname ) )
                        continue;

                    if( !seen.insert( lname ).second )
                    {
                        m_issues.Error( c.children[k].line, c.children[k].col,
                                        "Duplicate layer '" + lname + "' in zone" );
                        continue;
                    }

                    if( checkCopperLayer( c.children[k], lname ) >= 0 )
                        z.layers.push_back( std::move( lname ) );
                }
            }
            else if( h == "polygon" )
            {
                if( hasPoly )
                {
                    m_issues.Error( c.line, c.col, "Duplicate 'polygon' in zone" );
                    continue;
                }

                hasPoly = true;
                bool ok = true;

                for( size_t k = 1; k < c.children.size(); ++k )
                {
                    NmPt p;

                    if( parseXY( c.children[k], p ) )
                        z.poly.push_back( p );
                    else
                        ok = false;
                }

                if( ok )
                {
                    std::string reason;

                    if( !checkPolygon( z.poly, true, reason ) )
                        m_issues.Error( c.line, c.col, "Invalid zone polygon: " + reason );
                }
            }
            else if( h == "priority" )
            {
                if( hasPrio )
                    m_issues.Error( c.line, c.col, "Duplicate 'priority' in zone" );
                else if( c.children.size() != 2 )
                    m_issues.Error( c.line, c.col, "Zone 'priority' expects 1 integer argument" );
                else
                {
                    hasPrio = true;
                    int64_t p = 0;

                    if( expectInteger( c.children[1], "zone priority", p ) )
                    {
                        if( p < 0 || p > 1000 )
                            m_issues.Error( c.children[1].line, c.children[1].col,
                                            "Zone priority must be in 0..1000" );
                        else
                            z.priority = (int) p;
                    }
                }
            }
            else if( h == "clearance" || h == "min_width" || h == "thermal_gap" || h == "thermal_spoke" )
            {
                bool&    flag = h == "clearance"     ? hasClear
                                : h == "min_width"   ? hasMinW
                                : h == "thermal_gap" ? hasGap
                                                     : hasSpoke;
                int64_t& dst = h == "clearance"     ? z.clearanceNm
                               : h == "min_width"   ? z.minWidthNm
                               : h == "thermal_gap" ? z.thermalGapNm
                                                    : z.thermalSpokeNm;

                if( flag )
                {
                    m_issues.Error( c.line, c.col, "Duplicate '" + h + "' in zone" );
                    continue;
                }

                flag = true;

                if( c.children.size() != 2 )
                {
                    m_issues.Error( c.line, c.col, "Zone '" + h + "' expects 1 number argument" );
                    continue;
                }

                int64_t val = 0;

                if( expectNumber( c.children[1], h.c_str(), val ) )
                {
                    if( val <= 0 )
                        m_issues.Error( c.children[1].line, c.children[1].col, "Zone '" + h + "' must be > 0" );
                    else if( val > kMaxDimNm )
                        m_issues.Error( c.children[1].line, c.children[1].col, "Zone '" + h + "' exceeds 100 mm" );
                    else
                        dst = val;
                }
            }
            else if( h == "connect" )
            {
                if( hasConn )
                {
                    m_issues.Error( c.line, c.col, "Duplicate 'connect' in zone" );
                    continue;
                }

                hasConn = true;

                if( c.children.size() != 2 || c.children[1].kind != Node::Kind::KEYWORD )
                {
                    m_issues.Error( c.line, c.col,
                                    "Zone 'connect' expects 'thermal', 'solid', 'none' or 'thermal_pth'" );
                    continue;
                }

                const std::string& v = c.children[1].text;

                if( v == "thermal" )
                    z.connect = PadConnection::THERMAL;
                else if( v == "solid" )
                    z.connect = PadConnection::FULL;
                else if( v == "none" )
                    z.connect = PadConnection::NONE;
                else if( v == "thermal_pth" )
                    z.connect = PadConnection::THT_THERMAL;
                else
                    m_issues.Error( c.children[1].line, c.children[1].col,
                                    "Invalid zone connect '" + v + "' (expected thermal, solid, none or thermal_pth)" );
            }
            else if( h == "fill" )
            {
                if( hasFill )
                    m_issues.Error( c.line, c.col, "Duplicate 'fill' in zone" );
                else if( c.children.size() != 2 )
                    m_issues.Error( c.line, c.col, "Zone 'fill' expects 'yes' or 'no'" );
                else
                {
                    hasFill = true;
                    expectBool( c.children[1], "zone fill", z.fill );
                }
            }
            else
            {
                m_issues.Error( c.children[0].line, c.children[0].col, "Unknown keyword '" + h + "' in 'zone'" );
            }
        }

        if( !hasLayers )
            m_issues.Error( aNode.line, aNode.col, "Missing '(layers ...)' in zone" );

        if( !hasPoly )
            m_issues.Error( aNode.line, aNode.col, "Missing '(polygon ...)' in zone" );

        if( !hasPrio )
            ++m_spec.defZonePriority;

        if( !hasClear )
            ++m_spec.defZoneClearance;

        if( !hasMinW )
            ++m_spec.defZoneMinWidth;

        if( !hasConn )
            ++m_spec.defZoneConnect;

        if( !hasGap )
            ++m_spec.defZoneThermalGap;

        if( !hasSpoke )
            ++m_spec.defZoneThermalSpoke;

        if( !hasFill )
            ++m_spec.defZoneFill;

        m_spec.zones.push_back( std::move( z ) );
    }

    bool insideOutline( const NmPt& aP ) const
    {
        if( m_spec.outlineIsRect )
            return aP.x >= m_spec.rectA.x && aP.x <= m_spec.rectB.x && aP.y >= m_spec.rectA.y
                   && aP.y <= m_spec.rectB.y;

        return pointInPolygon( aP, m_spec.outlinePoly );
    }

    void checkOutlineWarnings()
    {
        if( !m_spec.outlineValid )
            return;

        for( const FpSpec& fp : m_spec.footprints )
        {
            if( !insideOutline( fp.pos ) )
                m_issues.Warning( fp.line, fp.col, "Footprint '" + fp.ref + "' lies outside the board outline" );
        }

        for( const TrackSpec& tr : m_spec.tracks )
        {
            for( const NmPt& p : tr.pts )
            {
                if( !insideOutline( p ) )
                {
                    m_issues.Warning( p.line, p.col, "Track point lies outside the board outline" );
                    break;
                }
            }
        }

        for( const ViaSpec& v : m_spec.vias )
        {
            if( !insideOutline( v.pos ) )
                m_issues.Warning( v.line, v.col, "Via lies outside the board outline" );
        }

        for( const ZoneSpec& z : m_spec.zones )
        {
            for( const NmPt& p : z.poly )
            {
                if( !insideOutline( p ) )
                {
                    m_issues.Warning( p.line, p.col, "Zone polygon point lies outside the board outline" );
                    break;
                }
            }
        }
    }

    void emitNotes()
    {
        if( m_spec.hasGenerator )
        {
            m_issues.Note( m_spec.generatorLine, m_spec.generatorCol,
                           "Generator: " + m_spec.generatorName
                                   + ( m_spec.generatorVersion.empty() ? "" : " " + m_spec.generatorVersion ) );
        }

        auto defNote = [&]( int aCount, const char* aLabel )
        {
            if( aCount > 0 )
                m_issues.Note( 0, 0, std::string( "Default " ) + aLabel + " used (" + std::to_string( aCount ) + ")" );
        };

        defNote( m_spec.defThickness, "board thickness 1.6 mm" );
        defNote( m_spec.defFpAngle, "footprint angle 0 deg" );
        defNote( m_spec.defFpSide, "footprint side 'front'" );
        defNote( m_spec.defFpValue, "footprint value (library default)" );
        defNote( m_spec.defFpLocked, "footprint locked 'no'" );
        defNote( m_spec.defViaLayers, "via layers (through via)" );
        defNote( m_spec.defZonePriority, "zone priority 0" );
        defNote( m_spec.defZoneClearance, "zone clearance 0.5 mm" );
        defNote( m_spec.defZoneMinWidth, "zone min_width 0.25 mm" );
        defNote( m_spec.defZoneConnect, "zone connect 'thermal'" );
        defNote( m_spec.defZoneThermalGap, "zone thermal_gap 0.5 mm" );
        defNote( m_spec.defZoneThermalSpoke, "zone thermal_spoke 0.5 mm" );
        defNote( m_spec.defZoneFill, "zone fill 'yes'" );
    }

    const Node&                                  m_root;
    const FootprintSource&                       m_library;
    IssueList&                                   m_issues;
    BoardSpec&                                   m_spec;
    std::unordered_set<std::string>              m_refs;
    std::unordered_map<std::string, CachedLibFp> m_fpCache;
};


// ---------------------------------------------------------------------------- board builder

/// Re-parse aDocument into aBoard and refresh its document item map (same as kp_board_load_doc).
void rebuildBoard( const Document& aDoc, Board& aBoard, std::vector<int>& aDocMap )
{
    const std::string text = aDoc.Text();
    aBoard = Board {};
    LoadBoard( aBoard, text.data(), text.size() );
    aBoard.Finalize();
    aDocMap = aDoc.LiveItems();
}


/// Find the live document item index whose top-level keyword is aKey, or -1.
int findTopItem( const Document& aDoc, const std::string& aKey )
{
    const std::string open = "(" + aKey;

    for( int i : aDoc.LiveItems() )
    {
        const std::string& b = aDoc.Item( (size_t) i ).body;

        if( b.compare( 0, open.size(), open ) == 0 && b.size() > open.size()
            && ( b[open.size()] == ' ' || b[open.size()] == '\t' || b[open.size()] == '\n' || b[open.size()] == '\r'
                 || b[open.size()] == ')' ) )
        {
            return i;
        }
    }

    return -1;
}


/// Patch "(general (thickness X) ...)" when the thickness differs from the 1.6 mm default.
bool setBoardThickness( Document& aDoc, int64_t aThicknessNm, std::string& aError )
{
    const int idx = findTopItem( aDoc, "general" );

    if( idx < 0 )
    {
        aError = "Board document has no '(general ...)' section";
        return false;
    }

    const std::string& body = aDoc.Item( (size_t) idx ).body;
    SPool              pool;
    SReader            r( body.data(), body.size() );
    N                  root = r.ParseAll( pool );
    N                  thick = root ? root.find( "thickness" ) : N();

    if( !thick )
    {
        aError = "Board '(general ...)' has no thickness";
        return false;
    }

    std::string patched = body.substr( 0, thick.begin() ) + "(thickness "
                          + FormatNumber( (double) aThicknessNm / kNmPerMm ) + ")" + body.substr( thick.end() );
    aDoc.Begin( "Board thickness" );
    aDoc.Replace( idx, patched );
    aDoc.Commit();
    return true;
}


/// Insert top-level "(net N "NAME")" declarations in exact file order right after "(setup ...)".
void addBoardNets( Document& aDoc, const std::vector<std::string>& aNets )
{
    if( aNets.empty() )
        return;

    int anchor = findTopItem( aDoc, "setup" );

    if( anchor < 0 )
        anchor = findTopItem( aDoc, "layers" );

    const std::string ws = DocumentNewline( aDoc ) + "\t";
    aDoc.Begin( "Add nets" );

    if( anchor >= 0 )
    {
        anchor = aDoc.InsertAfter( anchor, "(net 0 \"\")", ws );

        for( size_t i = 0; i < aNets.size(); ++i )
        {
            anchor = aDoc.InsertAfter( anchor,
                                       "(net " + std::to_string( i + 1 ) + " " + QuoteString( aNets[i] ) + ")", ws );
        }
    }
    else
    {
        aDoc.Append( "(net 0 \"\")", ws );

        for( size_t i = 0; i < aNets.size(); ++i )
            aDoc.Append( "(net " + std::to_string( i + 1 ) + " " + QuoteString( aNets[i] ) + ")", ws );
    }

    aDoc.Commit();
}


/// Build the KiCad 10 board from a validated BoardSpec in canonical step order.
bool buildBoard( const BoardSpec& aSpec, BoardTextResult& aResult, std::string& aError )
{
    Document doc;
    {
        ScopedUuidSeed    seed( "board" );
        const std::string base = NewBoardText( aSpec.copperLayers );
        doc.Load( base.data(), base.size() );
    }

    if( aSpec.thicknessNm != kDefaultThicknessNm && !setBoardThickness( doc, aSpec.thicknessNm, aError ) )
        return false;

    Board            board;
    std::vector<int> docMap;
    rebuildBoard( doc, board, docMap );

    // 1. Outline
    {
        std::vector<Pt> pts;

        if( aSpec.outlineIsRect )
        {
            pts.emplace_back( (double) aSpec.rectA.x / kNmPerMm, (double) aSpec.rectA.y / kNmPerMm );
            pts.emplace_back( (double) aSpec.rectB.x / kNmPerMm, (double) aSpec.rectB.y / kNmPerMm );
        }
        else
        {
            pts.reserve( aSpec.outlinePoly.size() );

            for( const NmPt& p : aSpec.outlinePoly )
                pts.emplace_back( (double) p.x / kNmPerMm, (double) p.y / kNmPerMm );
        }

        EditTarget     target { doc, board, docMap };
        ScopedUuidSeed seed( "outline" );

        if( !AddBoardOutline( target, pts, aError ) )
            return false;
    }

    // 2. Nets (all declared nets in file order, including nets used only by tracks/vias/zones)
    addBoardNets( doc, aSpec.nets );
    rebuildBoard( doc, board, docMap );

    // 3. Footprints (one AddFootprints call; per-footprint deterministic UUID seed)
    if( !aSpec.footprints.empty() )
    {
        std::vector<NewFootprint> fps;
        fps.reserve( aSpec.footprints.size() );

        for( const FpSpec& fp : aSpec.footprints )
        {
            NewFootprint nf;
            nf.libText = fp.libText;
            nf.fpid = fp.fpid;
            nf.pos = Pt( (double) fp.pos.x / kNmPerMm, (double) fp.pos.y / kNmPerMm );
            nf.angle = (double) fp.angleUDeg / kNmPerMm;
            nf.reference = fp.ref;

            if( fp.hasValue )
            {
                if( !fp.value.empty() )
                    nf.value = fp.value;
                else
                    nf.fields.emplace_back( "Value", "" );
            }

            for( const auto& kv : fp.fields )
                nf.fields.push_back( kv );

            for( const auto& pn : fp.pads )
            {
                NewFootprint::PadNet pad;
                pad.number = pn.first;
                pad.net = pn.second;
                nf.pads.push_back( std::move( pad ) );
            }

            nf.locked = fp.locked;
            nf.uuidSeed = "footprint:" + fp.ref;
            fps.push_back( std::move( nf ) );
        }

        EditTarget target { doc, board, docMap };

        if( !AddFootprints( target, fps, "Add footprints", aError ) )
            return false;

        rebuildBoard( doc, board, docMap );
    }

    // 4. Tracks and vias
    int                   trackSegments = 0;
    std::vector<NewTrack> tracks;
    std::vector<NewVia>   vias;

    for( const TrackSpec& tr : aSpec.tracks )
    {
        const int layer = board.LayerIndex( tr.layer );
        const int net = tr.net.empty() ? 0 : board.netByName.at( tr.net );

        for( size_t i = 0; i + 1 < tr.pts.size(); ++i )
        {
            NewTrack nt;
            nt.start = Pt( (double) tr.pts[i].x / kNmPerMm, (double) tr.pts[i].y / kNmPerMm );
            nt.end = Pt( (double) tr.pts[i + 1].x / kNmPerMm, (double) tr.pts[i + 1].y / kNmPerMm );
            nt.width = (double) tr.widthNm / kNmPerMm;
            nt.layer = layer;
            nt.net = net;
            nt.uuidSeed = "track:" + std::to_string( trackSegments++ );
            tracks.push_back( std::move( nt ) );
        }
    }

    for( size_t i = 0; i < aSpec.vias.size(); ++i )
    {
        const ViaSpec& v = aSpec.vias[i];
        NewVia         nv;
        nv.pos = Pt( (double) v.pos.x / kNmPerMm, (double) v.pos.y / kNmPerMm );
        nv.size = (double) v.sizeNm / kNmPerMm;
        nv.drill = (double) v.drillNm / kNmPerMm;
        nv.layerA = v.hasLayers ? board.LayerIndex( v.layerA ) : -1;
        nv.layerB = v.hasLayers ? board.LayerIndex( v.layerB ) : -1;
        nv.net = v.net.empty() ? 0 : board.netByName.at( v.net );
        nv.uuidSeed = "via:" + std::to_string( i );
        vias.push_back( std::move( nv ) );
    }

    if( !tracks.empty() || !vias.empty() )
    {
        EditTarget target { doc, board, docMap };

        if( !AddItems( target, tracks, vias, "Add tracks and vias", aError ) )
            return false;

        rebuildBoard( doc, board, docMap );
    }

    // 5. Zones
    if( !aSpec.zones.empty() )
    {
        EditTarget target { doc, board, docMap };

        for( size_t i = 0; i < aSpec.zones.size(); ++i )
        {
            const ZoneSpec& z = aSpec.zones[i];
            Path            poly;
            poly.reserve( z.poly.size() );

            for( const NmPt& p : z.poly )
                poly.emplace_back( (double) p.x / kNmPerMm, (double) p.y / kNmPerMm );

            ZoneSettings zs;
            zs.net = z.net.empty() ? 0 : board.netByName.at( z.net );

            for( const std::string& l : z.layers )
                zs.layers.push_back( board.LayerIndex( l ) );

            zs.priority = z.priority;
            zs.clearance = (double) z.clearanceNm / kNmPerMm;
            zs.minThickness = (double) z.minWidthNm / kNmPerMm;
            zs.padConnection = z.connect;
            zs.thermalGap = (double) z.thermalGapNm / kNmPerMm;
            zs.thermalWidth = (double) z.thermalSpokeNm / kNmPerMm;

            ScopedUuidSeed seed( "zone:" + std::to_string( i ) );

            if( !AddZone( target, poly, zs, aError ) )
                return false;
        }

        rebuildBoard( doc, board, docMap );

        // 6. Fill zones that asked for (fill yes)
        std::unordered_set<int> wantFill;
        size_t                  topIdx = 0;

        for( size_t bi = 0; bi < board.zones.size(); ++bi )
        {
            if( board.zones[bi].footprint >= 0 )
                continue;

            if( topIdx < aSpec.zones.size() && aSpec.zones[topIdx].fill )
                wantFill.insert( (int) bi );

            ++topIdx;
        }

        if( !wantFill.empty() )
        {
            std::string     rulesNote;
            DesignRules     rules = ResolveRules( board, nullptr, 0, rulesNote );
            ZoneFillOptions opts;
            opts.threads = 1;
            ZoneFillResult  fills;

            if( !FillZones( board, rules, opts, fills ) )
            {
                aError = "Zone filling was cancelled";
                return false;
            }

            std::vector<ZoneLayerFill> filtered;

            for( ZoneLayerFill& f : fills.layers )
            {
                if( wantFill.count( f.zone ) > 0 )
                    filtered.push_back( std::move( f ) );
            }

            fills.layers = std::move( filtered );

            if( !fills.layers.empty() )
            {
                EditTarget fillTarget { doc, board, docMap };

                if( !SetZoneFills( fillTarget, fills, aError ) )
                    return false;
            }
        }
    }

    aResult.ok = true;
    aResult.boardText = doc.Text();
    aResult.footprints = (int) aSpec.footprints.size();
    aResult.nets = (int) aSpec.nets.size();
    aResult.tracks = trackSegments;
    aResult.vias = (int) aSpec.vias.size();
    aResult.zones = (int) aSpec.zones.size();
    return true;
}

} // anonymous namespace


BoardTextResult ConvertBoardText( const std::string& aText, const FootprintSource& aLibrary )
{
    BoardTextResult result;
    IssueList       issues;

    try
    {
        Tokenizer          lexer( aText, issues );
        std::vector<Token> tokens = lexer.Run();

        Node   root;
        Parser parser( tokens, issues );

        if( parser.ParseRoot( root ) )
        {
            BoardSpec spec;
            Checker   checker( root, aLibrary, issues, spec );
            checker.Run();

            if( !issues.HasErrors() )
            {
                std::string err;

                if( !buildBoard( spec, result, err ) )
                {
                    result.ok = false;
                    result.boardText.clear();
                    result.footprints = result.nets = result.tracks = result.vias = result.zones = 0;
                    issues.Error( 0, 0, err.empty() ? "Board conversion failed" : err );
                }
            }
        }
    }
    catch( const std::exception& e )
    {
        result.ok = false;
        result.boardText.clear();
        result.footprints = result.nets = result.tracks = result.vias = result.zones = 0;
        issues.Error( 0, 0, std::string( "Internal error: " ) + e.what() );
    }
    catch( ... )
    {
        result.ok = false;
        result.boardText.clear();
        result.footprints = result.nets = result.tracks = result.vias = result.zones = 0;
        issues.Error( 0, 0, "Internal error" );
    }

    result.issues = issues.Finish();
    return result;
}

} // namespace kp


// ---------------------------------------------------------------------------- C API (kpcore.h)

struct kp_board_text
{
    kp::BoardTextResult result;
};


extern "C" kp_board_text* kp_board_text_convert( const char* text, size_t length, const kp_libpack* pack )
{
    kp_board_text* out = new( std::nothrow ) kp_board_text();

    if( !out )
        return nullptr;

    kp::FootprintSource lib = [pack]( const std::string& aFpid, std::string& aOut ) -> bool
    {
        if( !pack )
            return false;

        const int32_t item = kp_libpack_find( pack, aFpid.c_str() );

        if( item < 0 )
            return false;

        size_t len = 0;
        char*  raw = kp_libpack_read( pack, item, &len );

        if( !raw )
            return false;

        aOut.assign( raw, len );
        kp_libpack_text_free( raw );
        return true;
    };

    try
    {
        std::string input( text ? text : "", text ? length : 0 );
        out->result = kp::ConvertBoardText( input, lib );
    }
    catch( const std::exception& e )
    {
        out->result.ok = false;
        out->result.boardText.clear();
        out->result.issues.push_back( { kp::BoardTextIssue::ERROR, 0, 0, std::string( "Internal error: " ) + e.what() } );
    }
    catch( ... )
    {
        out->result.ok = false;
        out->result.boardText.clear();
        out->result.issues.push_back( { kp::BoardTextIssue::ERROR, 0, 0, "Internal error" } );
    }

    return out;
}


extern "C" void kp_board_text_free( kp_board_text* result )
{
    delete result;
}


extern "C" int32_t kp_board_text_ok( const kp_board_text* result )
{
    return result && result->result.ok ? 1 : 0;
}


extern "C" const char* kp_board_text_output( const kp_board_text* result, size_t* length )
{
    if( !result || !result->result.ok )
    {
        if( length )
            *length = 0;

        return nullptr;
    }

    if( length )
        *length = result->result.boardText.size();

    return result->result.boardText.c_str();
}


extern "C" int32_t kp_board_text_issue_count( const kp_board_text* result )
{
    return result ? (int32_t) result->result.issues.size() : 0;
}


extern "C" const char* kp_board_text_issue( const kp_board_text* result, int32_t index, int32_t* severity,
                                            int32_t* line, int32_t* column )
{
    if( !result || index < 0 || index >= (int32_t) result->result.issues.size() )
        return "";

    const kp::BoardTextIssue& issue = result->result.issues[(size_t) index];

    if( severity )
        *severity = (int32_t) issue.severity;

    if( line )
        *line = issue.line;

    if( column )
        *column = issue.column;

    return issue.message.c_str();
}


extern "C" void kp_board_text_counts( const kp_board_text* result, int32_t* out )
{
    if( !out )
        return;

    if( !result )
    {
        for( int i = 0; i < 5; ++i )
            out[i] = 0;

        return;
    }

    out[0] = result->result.footprints;
    out[1] = result->result.nets;
    out[2] = result->result.tracks;
    out[3] = result->result.vias;
    out[4] = result->result.zones;
}
