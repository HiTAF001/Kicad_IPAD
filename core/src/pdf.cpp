/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */
#include "pdf.h"

#include "fab.h"
#include "gerber.h"
#include "i18n.h"
#include "mesh_acc.h"
#include "vec_list.h"

#include <zlib.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <stdexcept>

namespace kp
{

namespace
{

constexpr double MM_TO_PT = 72.0 / 25.4;
constexpr double UNITS = 10000.0;     ///< page contents are written in whole 0.1 um steps
constexpr int    GLYPH_WIDTH = 600;   ///< of the invisible search font, in 1/1000 em
constexpr double BOARD_MARGIN = 5.0;  ///< mm kept free around the board
constexpr double CAPTION_SPACE = 8.0; ///< mm for the line under the board
constexpr double DRILL_MARK = 0.35;   ///< mm, diameter of the hand drill marks

using Rgba = std::array<float, 4>;

const Rgba BLACK { 0, 0, 0, 1 };
const Rgba WHITE { 1, 1, 1, 1 };
const Rgba PAD_GREY { 0.66f, 0.66f, 0.66f, 1 };


std::string real( double v, int decimals = 4 )
{
    char buf[64];
    std::snprintf( buf, sizeof( buf ), "%.*f", decimals, v );
    std::string s = buf;

    // the C locale is not guaranteed in an app
    std::replace( s.begin(), s.end(), ',', '.' );

    if( s.find( '.' ) != std::string::npos )
    {
        while( s.back() == '0' )
            s.pop_back();

        if( s.back() == '.' )
            s.pop_back();
    }

    return s == "-0" ? "0" : s;
}


std::string deflated( const std::string& aData )
{
    uLongf      size = compressBound( (uLong) aData.size() );
    std::string out( size, '\0' );

    if( compress2( reinterpret_cast<Bytef*>( &out[0] ), &size, reinterpret_cast<const Bytef*>( aData.data() ),
                   (uLong) aData.size(), 9 )
        != Z_OK )
    {
        throw std::runtime_error( "zlib: compress2 failed" );
    }

    out.resize( size );
    return out;
}


std::string utf16Hex( const std::u32string& aText )
{
    std::string out;
    char        buf[24];

    for( char32_t c : aText )
    {
        if( c >= 0x10000 )
        {
            unsigned v = (unsigned) c - 0x10000;
            std::snprintf( buf, sizeof( buf ), "%04X%04X", 0xD800 + ( v >> 10 ), 0xDC00 + ( v & 0x3FF ) );
        }
        else
        {
            std::snprintf( buf, sizeof( buf ), "%04X", (unsigned) c );
        }

        out += buf;
    }

    return out;
}


/// A text string object (document information, bookmarks).
std::string textString( const std::string& aUtf8 )
{
    return "<FEFF" + utf16Hex( DecodeUtf8( aUtf8 ) ) + ">";
}


/// "2026-12-22T21:00:00+03:00" -> "(D:20261222210000+03'00)"; empty if it isn't a date.
std::string pdfDate( const std::string& aIso )
{
    std::string digits;
    size_t      i = 0;

    for( ; i < aIso.size() && digits.size() < 14; ++i )
    {
        if( aIso[i] >= '0' && aIso[i] <= '9' )
            digits += aIso[i];
        else if( aIso[i] != '-' && aIso[i] != 'T' && aIso[i] != ':' )
            break;
    }

    if( digits.size() < 8 || digits.size() % 2 )
        return std::string();

    std::string zone;

    if( digits.size() == 14 && i < aIso.size() && aIso[i] == 'Z' )
        zone = "Z";
    else if( digits.size() == 14 && i + 6 <= aIso.size() && ( aIso[i] == '+' || aIso[i] == '-' ) )
        zone = aIso.substr( i, 3 ) + "'" + aIso.substr( i + 4, 2 );

    return "(D:" + digits + zone + ")";
}


/// 0 = black, 1 = white, as seen on white paper.
double luminance( const Rgba& c )
{
    double l = 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2];
    return l * c[3] + 1.0 - c[3];
}


/// Layer colours are made for a dark screen: darken the pale ones so they show on paper.
Rgba paperColor( Rgba c )
{
    const double limit = 0.5;
    c[3] = 1.0f;
    double l = luminance( c );

    if( l > limit )
    {
        for( size_t k = 0; k < 3; ++k )
            c[k] = (float) ( c[k] * limit / l );
    }

    return c;
}


/// Millimetres of a drawing (Y down) to page units (Y up).
struct Placement
{
    double scale = 1.0;
    bool   mirror = false;
    Pt     origin;      ///< drawing point that lands on `at`
    Pt     at;          ///< mm from the page's top left corner
    double pageH = 0.0; ///< mm

    Pt operator()( const Pt& p ) const
    {
        double dx = ( p.x - origin.x ) * scale;
        double x = at.x + ( mirror ? -dx : dx );
        double y = at.y + ( p.y - origin.y ) * scale;
        return Pt( x * UNITS, ( pageH - y ) * UNITS );
    }
};


/// The document: pages, bookmarks, links and the font that makes texts searchable.
class PdfDocument
{
public:
    int AddPage( double aW, double aH )
    {
        Page p;
        p.w = aW;
        p.h = aH;
        m_pages.push_back( p );
        return (int) m_pages.size() - 1;
    }

    void Bookmark( int aPage, const std::string& aTitle, int aParent )
    {
        m_pages[(size_t) aPage].title = aTitle;
        m_pages[(size_t) aPage].parent = aParent;
    }

    /// aA, aB: opposite corners in page units.
    void Link( int aPage, const Pt& aA, const Pt& aB, int aTarget )
    {
        m_pages[(size_t) aPage].links.push_back( { aA, aB, aTarget } );
    }

    void SetColor( int aPage, const Rgba& c )
    {
        Page&       page = m_pages[(size_t) aPage];
        std::string rgb = real( c[0], 3 ) + " " + real( c[1], 3 ) + " " + real( c[2], 3 );
        int         alpha = (int) std::lround( std::clamp( c[3], 0.0f, 1.0f ) * 100 );
        page.content += rgb + " rg " + rgb + " RG\n";

        if( alpha != page.alpha )
        {
            page.content += "/A" + std::to_string( alpha ) + " gs\n";
            page.alpha = alpha;
            m_alphas[alpha] = true;
        }
    }

    /// Paint primitives in the current colour. Items of one paint share it, so they are sorted
    /// by line width: a page then holds few, long paths.
    void Draw( int aPage, const VecList& aPrims, const Placement& T )
    {
        std::string&               out = m_pages[(size_t) aPage].content;
        std::map<long long, Lines> strokes;
        std::string                texts;

        for( const VecPrim& p : aPrims )
        {
            switch( p.kind )
            {
            case VecPrim::Kind::STROKE:
                if( !p.rings.empty() && p.rings[0].size() >= 2 )
                    stroke( strokes[std::llround( p.width * T.scale * UNITS )], p.rings[0], p.closed, T );

                break;

            case VecPrim::Kind::FILL:
                for( const Path& ring : p.rings )
                    outline( out, ring, T );

                out += p.rings.size() > 1 ? "f*\n" : "f\n";
                break;

            case VecPrim::Kind::CIRCLE:
                if( p.width > 0 )
                {
                    out += std::to_string( std::llround( p.width * T.scale * UNITS ) ) + " w\n";
                    circle( out, p.centre, p.radius, T );
                    out += "S\n";
                }
                else
                {
                    circle( out, p.centre, p.radius, T );
                    out += "f\n";
                }

                break;

            case VecPrim::Kind::TEXT: text( texts, p, T ); break;
            }
        }

        for( auto& [width, lines] : strokes )
        {
            out += std::to_string( std::max( 1LL, width ) ) + " w\n" + lines.path;

            if( lines.count )
                out += "S\n";
        }

        if( !texts.empty() )
            out += "BT 3 Tr\n" + texts + "ET\n";
    }

    std::string Write( const std::string& aTitle, const PdfOptions& aOptions, bool aTrueScale )
    {
        const int        catalog = reserve(), tree = reserve(), info = reserve(), resources = reserve();
        std::vector<int> pageIds;

        for( size_t i = 0; i < m_pages.size(); ++i )
            pageIds.push_back( reserve() );

        std::string kids;

        for( size_t i = 0; i < m_pages.size(); ++i )
        {
            const Page& p = m_pages[i];
            std::string annots;

            for( const LinkArea& l : p.links )
            {
                const double k = MM_TO_PT / UNITS;
                std::string  rect = real( std::min( l.a.x, l.b.x ) * k ) + " " + real( std::min( l.a.y, l.b.y ) * k ) + " "
                                   + real( std::max( l.a.x, l.b.x ) * k ) + " " + real( std::max( l.a.y, l.b.y ) * k );
                annots += ref( add( "<< /Type /Annot /Subtype /Link /Border [0 0 0] /Rect [" + rect + "] /Dest ["
                                    + ref( pageIds[(size_t) l.target] ) + " /Fit] >>" ) )
                          + " ";
            }

            // round caps and joints; the matrix turns page units into points
            const std::string k = real( MM_TO_PT / UNITS, 15 );
            const int         stream = addStream( "q " + k + " 0 0 " + k + " 0 0 cm 1 J 1 j\n" + p.content + "Q\n" );
            m_objects[(size_t) pageIds[i] - 1] =
                    "<< /Type /Page /Parent " + ref( tree ) + " /MediaBox [0 0 " + real( p.w * MM_TO_PT ) + " "
                    + real( p.h * MM_TO_PT ) + "] /Resources " + ref( resources ) + " /Contents " + ref( stream )
                    + ( annots.empty() ? std::string() : " /Annots [" + annots + "]" ) + " >>";
            kids += ref( pageIds[i] ) + " ";
        }

        m_objects[(size_t) tree - 1] =
                "<< /Type /Pages /Count " + std::to_string( m_pages.size() ) + " /Kids [" + kids + "] >>";
        std::string shared = alphaStates() + searchFonts();
        m_objects[(size_t) resources - 1] = "<< " + shared + ">>";

        std::string date = pdfDate( aOptions.date );
        m_objects[(size_t) info - 1] = "<< /Title " + textString( aTitle ) + " /Creator "
                                       + textString( "Netloom " + aOptions.version ) + " /Producer (Netloom)"
                                       + ( date.empty() ? std::string() : " /CreationDate " + date ) + " >>";

        const int outlines = bookmarks( pageIds );
        m_objects[(size_t) catalog - 1] =
                "<< /Type /Catalog /Pages " + ref( tree )
                + ( outlines ? " /Outlines " + ref( outlines ) + " /PageMode /UseOutlines" : std::string() )
                + ( aTrueScale ? " /ViewerPreferences << /PrintScaling /None >>" : "" ) + " >>";

        // the file: objects, then a table of their positions
        std::string         out = "%PDF-1.7\n%\xE2\xE3\xCF\xD3\n";
        std::vector<size_t> at;

        for( size_t i = 0; i < m_objects.size(); ++i )
        {
            at.push_back( out.size() );
            out += std::to_string( i + 1 ) + " 0 obj\n" + m_objects[i] + "\nendobj\n";
        }

        const size_t      table = out.size();
        const std::string size = std::to_string( m_objects.size() + 1 );
        out += "xref\n0 " + size + "\n0000000000 65535 f \n";

        for( size_t pos : at )
        {
            char line[40];
            std::snprintf( line, sizeof( line ), "%010llu 00000 n \n", (unsigned long long) pos );
            out += line;
        }

        out += "trailer\n<< /Size " + size + " /Root " + ref( catalog ) + " /Info " + ref( info ) + " >>\nstartxref\n"
               + std::to_string( table ) + "\n%%EOF\n";
        return out;
    }

private:
    struct LinkArea
    {
        Pt  a, b;
        int target;
    };

    struct Page
    {
        double                w = 0, h = 0; ///< mm
        std::string           content;
        std::vector<LinkArea> links;
        std::string           title;
        int                   parent = -1;
        int                   alpha = 100;
    };

    struct Lines
    {
        std::string path;
        int         count = 0; ///< points since the last S
        long long   x = -1, y = -1;
    };

    static std::string ref( int aId ) { return std::to_string( aId ) + " 0 R"; }

    int reserve()
    {
        m_objects.emplace_back();
        return (int) m_objects.size();
    }

    int add( const std::string& aBody )
    {
        m_objects.push_back( aBody );
        return (int) m_objects.size();
    }

    int addStream( const std::string& aData )
    {
        std::string packed = deflated( aData );
        return add( "<< /Filter /FlateDecode /Length " + std::to_string( packed.size() ) + " >>\nstream\n" + packed
                    + "\nendstream" );
    }

    static std::string xy( const Pt& p )
    {
        return std::to_string( std::llround( p.x ) ) + " " + std::to_string( std::llround( p.y ) );
    }

    static void outline( std::string& aOut, const Path& aRing, const Placement& T )
    {
        for( size_t k = 0; k < aRing.size(); ++k )
            aOut += xy( T( aRing[k] ) ) + ( k ? " l\n" : " m\n" );

        aOut += "h\n";
    }

    static void stroke( Lines& aLines, const Path& aPath, bool aClosed, const Placement& T )
    {
        for( size_t k = 0; k < aPath.size(); ++k )
        {
            const Pt        p = T( aPath[k] );
            const long long x = std::llround( p.x ), y = std::llround( p.y );

            // a line that starts where the last one ended continues it
            if( k == 0 && aLines.count && !aClosed && x == aLines.x && y == aLines.y )
                continue;

            aLines.path += std::to_string( x ) + " " + std::to_string( y ) + ( k ? " l\n" : " m\n" );
            aLines.x = x;
            aLines.y = y;
            ++aLines.count;
        }

        if( aClosed )
        {
            aLines.path += "h\n";
            aLines.x = aLines.y = -1;
        }

        // endless paths are slow in some viewers and printers
        if( aLines.count > 4000 )
        {
            aLines.path += "S\n";
            aLines.count = 0;
        }
    }

    static void circle( std::string& aOut, const Pt& aCentre, double r, const Placement& T )
    {
        const double k = 0.5522847498 * r;
        auto         at = [&]( double x, double y ) { return xy( T( Pt( aCentre.x + x, aCentre.y + y ) ) ) + " "; };
        aOut += at( r, 0 ) + "m\n" + at( r, k ) + at( k, r ) + at( 0, r ) + "c\n" + at( -k, r ) + at( -r, k )
                + at( -r, 0 ) + "c\n" + at( -r, -k ) + at( -k, -r ) + at( 0, -r ) + "c\n" + at( k, -r ) + at( r, -k )
                + at( r, 0 ) + "c h\n";
    }

    /// Each line as blank glyphs stretched over the drawn strokes: found and selected, not seen.
    void text( std::string& aOut, const VecPrim& aText, const Placement& T )
    {
        const TextLayout&     L = aText.layout;
        std::vector<TextLine> lines;
        StrokeFont::Get().Lines( aText.text, L, lines );

        auto place = [&]( Pt p )
        {
            if( L.mirror )
                p.x = 2 * L.pos.x - p.x;

            return T( L.angle != 0.0 ? RotatePt( p, L.pos, L.angle ) : p );
        };

        for( const TextLine& line : lines )
        {
            if( line.text.empty() || line.width <= 0 )
                continue;

            const Pt     at = place( line.start );
            const Pt     right = place( Pt( line.start.x + line.width, line.start.y ) ) - at;
            const Pt     up = place( Pt( line.start.x, line.start.y - std::fabs( L.sizeY ) ) ) - at;
            const double n = GLYPH_WIDTH / 1000.0 * (double) line.text.size();
            aOut += real( right.x / n, 2 ) + " " + real( right.y / n, 2 ) + " " + real( up.x, 2 ) + " " + real( up.y, 2 )
                    + " " + xy( at ) + " Tm\n";

            int         font = -1;
            std::string run;
            auto        flush = [&]()
            {
                if( !run.empty() )
                    aOut += "/T" + std::to_string( font ) + " 1 Tf <" + run + "> Tj\n";

                run.clear();
            };

            for( char32_t c : line.text )
            {
                const int code = m_codes.emplace( c == U'\t' ? U' ' : c, (int) m_codes.size() ).first->second;

                if( code / 256 != font )
                {
                    flush();
                    font = code / 256;
                }

                char hex[16];
                std::snprintf( hex, sizeof( hex ), "%02X", (unsigned) code % 256 );
                run += hex;
            }

            flush();
        }
    }

    std::string alphaStates() const
    {
        if( m_alphas.empty() )
            return std::string();

        std::string out = "/ExtGState << ";

        for( const auto& [alpha, used] : m_alphas )
        {
            const std::string v = real( alpha / 100.0, 2 );
            out += "/A" + std::to_string( alpha ) + " << /ca " + v + " /CA " + v + " >> ";
        }

        return out + ">> ";
    }

    /// Type 3 fonts whose glyphs are all blank, 256 characters each, with a Unicode table.
    std::string searchFonts()
    {
        if( m_codes.empty() )
            return std::string();

        std::vector<char32_t> chars( m_codes.size() );

        for( const auto& [c, code] : m_codes )
            chars[(size_t) code] = c;

        // the box makes a glyph's size known: PDFium skips upright text of flat glyphs
        const int   blank = addStream( std::to_string( GLYPH_WIDTH ) + " 0 0 -200 " + std::to_string( GLYPH_WIDTH )
                                       + " 1000 d1\n" );
        std::string out = "/Font << ";

        for( size_t first = 0; first < chars.size(); first += 256 )
        {
            const size_t n = std::min<size_t>( 256, chars.size() - first );
            std::string  widths, names, map;

            for( size_t k = 0; k < n; ++k )
            {
                char hex[16];
                std::snprintf( hex, sizeof( hex ), "%02X", (unsigned) k );
                widths += std::to_string( GLYPH_WIDTH ) + " ";
                names += "/x ";

                // a block of the table holds at most 100 entries
                if( k % 100 == 0 )
                    map += ( k ? "endbfchar\n" : "" ) + std::to_string( std::min<size_t>( 100, n - k ) ) + " beginbfchar\n";

                map += "<" + std::string( hex ) + "> <" + utf16Hex( std::u32string( 1, chars[first + k] ) ) + ">\n";
            }

            const int unicode = addStream( "/CIDInit /ProcSet findresource begin\n12 dict begin\nbegincmap\n"
                                           "/CIDSystemInfo << /Registry (Adobe) /Ordering (UCS) /Supplement 0 >> def\n"
                                           "/CMapName /Adobe-Identity-UCS def\n/CMapType 2 def\n"
                                           "1 begincodespacerange\n<00> <FF>\nendcodespacerange\n"
                                           + map
                                           + "endbfchar\nendcmap\n"
                                             "CMapName currentdict /CMap defineresource pop\nend\nend\n" );
            const int font = add( "<< /Type /Font /Subtype /Type3 /FontBBox [0 -200 " + std::to_string( GLYPH_WIDTH )
                                  + " 1000] /FontMatrix [0.001 0 0 0.001 0 0] /FirstChar 0 /LastChar "
                                  + std::to_string( n - 1 ) + " /Widths [" + widths
                                  + "] /Encoding << /Type /Encoding /Differences [0 " + names + "] >> /CharProcs << /x "
                                  + ref( blank ) + " >> /Resources << >> /ToUnicode " + ref( unicode ) + " >>" );
            out += "/T" + std::to_string( first / 256 ) + " " + ref( font ) + " ";
        }

        return out + ">> ";
    }

    int bookmarks( const std::vector<int>& aPageIds )
    {
        const int                     n = (int) m_pages.size();
        std::vector<std::vector<int>> children( (size_t) n + 1 ); // [n] = top level
        std::vector<int>              ids( (size_t) n + 1, 0 );

        for( int i = 0; i < n; ++i )
        {
            const Page& p = m_pages[(size_t) i];

            if( !p.title.empty() )
                children[(size_t) ( p.parent >= 0 && p.parent < i ? p.parent : n )].push_back( i );
        }

        if( children[(size_t) n].empty() )
            return 0;

        for( int i = 0; i <= n; ++i )
        {
            if( i == n || !m_pages[(size_t) i].title.empty() )
                ids[(size_t) i] = reserve();
        }

        auto family = [&]( int aNode )
        {
            const std::vector<int>& c = children[(size_t) aNode];
            return c.empty() ? std::string()
                             : " /First " + ref( ids[(size_t) c.front()] ) + " /Last " + ref( ids[(size_t) c.back()] )
                                       + " /Count " + std::to_string( c.size() );
        };

        for( int parent = 0; parent <= n; ++parent )
        {
            const std::vector<int>& c = children[(size_t) parent];

            for( size_t k = 0; k < c.size(); ++k )
            {
                const size_t i = (size_t) c[k];
                m_objects[(size_t) ids[i] - 1] =
                        "<< /Title " + textString( m_pages[i].title ) + " /Parent " + ref( ids[(size_t) parent] )
                        + ( k ? " /Prev " + ref( ids[(size_t) c[k - 1]] ) : std::string() )
                        + ( k + 1 < c.size() ? " /Next " + ref( ids[(size_t) c[k + 1]] ) : std::string() ) + " /Dest ["
                        + ref( aPageIds[i] ) + " /Fit]" + family( c[k] ) + " >>";
            }
        }

        m_objects[(size_t) ids[(size_t) n] - 1] = "<< /Type /Outlines" + family( n ) + " >>";
        return ids[(size_t) n];
    }

    std::vector<std::string> m_objects; ///< object n is m_objects[n - 1]
    std::vector<Page>        m_pages;
    std::map<int, bool>      m_alphas;  ///< percent
    std::map<char32_t, int>  m_codes;   ///< characters of the search font
};


/// Paint a schematic drawing (or a drawing sheet); without colour, dark on white.
void drawPaints( PdfDocument& aPdf, int aPage, const std::vector<VecPaint>& aPaints, const Placement& T, bool aColor )
{
    for( const VecPaint& paint : aPaints )
    {
        if( paint.prims.empty() )
            continue;

        if( aColor )
        {
            aPdf.SetColor( aPage, paint.color );
            aPdf.Draw( aPage, paint.prims, T );
            continue;
        }

        // pale areas become white so that what lies on them stays readable; the rest is black
        VecList white, black;

        for( const VecPrim& p : paint.prims )
        {
            bool pale = p.kind == VecPrim::Kind::FILL && ( paint.background || luminance( paint.color ) > 0.5 );
            ( pale ? white : black ).push_back( p );
        }

        if( !white.empty() )
        {
            aPdf.SetColor( aPage, WHITE );
            aPdf.Draw( aPage, white, T );
        }

        if( !black.empty() )
        {
            aPdf.SetColor( aPage, BLACK );
            aPdf.Draw( aPage, black, T );
        }
    }
}


std::string baseName( const std::string& aPath )
{
    size_t      slash = aPath.find_last_of( "/\\" );
    std::string s = slash == std::string::npos ? aPath : aPath.substr( slash + 1 );
    size_t      dot = s.rfind( '.' );
    return dot == std::string::npos || dot == 0 ? s : s.substr( 0, dot );
}


/// Is there copper (or a mask opening) around this pad's hole? Mounting holes have none.
bool hasRim( const Pad& p )
{
    const PadGeom& g = p.geom;

    if( g.shape == PadShape::CUSTOM )
        return true;

    const double hx = p.drill.x, hy = p.drillOval ? p.drill.y : p.drill.x;
    return g.size.x > hx + 1e-6 || g.size.y > hy + 1e-6;
}


/// Holes to paint over the pads of a page: aOver in the paper's colour, aDark (hand drill marks
/// of the holes without copper) in the copper's. Blind vias only count on the copper they reach;
/// a page without copper gets the holes that go through the whole board.
void holes( const Board& b, const std::vector<int>& aLayers, PdfOptions::Holes aMode, VecList& aOver, VecList& aDark )
{
    const bool marks = aMode == PdfOptions::Holes::MARKS;

    auto disc = [&]( VecList& aOut, const Pt& c, double d, double aRing = 0.0 )
    {
        VecPrim p;
        p.kind = VecPrim::Kind::CIRCLE;
        p.centre = c;
        p.radius = d / 2;
        p.width = aRing;
        aOut.push_back( p );
    };

    const int bottom = (int) b.copperStack.size() - 1;
    int       first = bottom + 1, last = -1;

    for( int l : aLayers )
    {
        if( b.layers[(size_t) l].kind == LayerKind::COPPER )
        {
            first = std::min( first, b.layers[(size_t) l].copperOrder );
            last = std::max( last, b.layers[(size_t) l].copperOrder );
        }
    }

    for( const Via& v : b.vias )
    {
        int from = v.layerA >= 0 ? b.layers[(size_t) v.layerA].copperOrder : 0;
        int to = v.layerB >= 0 ? b.layers[(size_t) v.layerB].copperOrder : bottom;

        if( from > to )
            std::swap( from, to );

        if( v.drill > 0 && ( last < 0 ? from <= 0 && to >= bottom : from <= last && to >= first ) )
            disc( aOver, v.pos, marks ? std::min( v.drill, DRILL_MARK ) : v.drill );
    }

    for( const Pad& p : b.pads )
    {
        const double w = p.drillOval ? std::min( p.drill.x, p.drill.y ) : p.drill.x;

        if( w <= 0 )
            continue;

        if( !hasRim( p ) && p.attr != PadAttr::NPTH )
        {
            // plated without a ring: the Gerber has a disc as large as the hole, keep it
            if( marks )
                disc( aOver, p.pos, std::min( w, DRILL_MARK ) );

            continue;
        }

        if( !hasRim( p ) )
        {
            // nothing to paint over; by hand, a dot and a thin line that the drill takes away
            if( marks && last >= 0 )
            {
                disc( aDark, p.pos, std::min( w, DRILL_MARK ) );

                if( !p.drillOval && w > 4 * DRILL_MARK )
                    disc( aDark, p.pos, w - 0.3, 0.15 );
            }

            continue;
        }

        if( marks )
        {
            disc( aOver, p.pos, std::min( w, DRILL_MARK ) );
        }
        else if( !p.drillOval || std::fabs( p.drill.x - p.drill.y ) < 1e-6 )
        {
            disc( aOver, p.pos, w );
        }
        else
        {
            const Pt half = RotatePt( p.drill.x > p.drill.y ? Pt( ( p.drill.x - w ) / 2, 0 )
                                                            : Pt( 0, ( p.drill.y - w ) / 2 ),
                                      p.angle );
            VecPrim  slot;
            slot.width = w;
            slot.rings.push_back( { p.pos - half, p.pos + half } );
            aOver.push_back( slot );
        }
    }
}


/// A layer exactly as its Gerber file has it (mask and paste margins, plotted zones, ...): the
/// Gerber is written and read back, so a PDF can't differ from what a board house gets.
std::vector<Shape> plottedLayer( const Board& b, int aLayer )
{
    FabOptions o;
    FabInput   in;
    in.name = "layer.gbr";
    in.data = GerberForLayer( b, aLayer, o );

    Board plotted;
    LoadFabFiles( plotted, { in } );
    return plotted.shapes;
}


/// Border and title block for a board page, drawn by the schematic code.
Schematic frameFor( const Board& b, const std::string& aName, size_t aPages )
{
    Schematic s;
    s.screens.emplace_back();
    SchScreen& sc = s.screens[0];
    sc.fileName = aName + ".kicad_pcb";
    sc.generatorVersion = b.generatorVersion;
    sc.paper = b.paper;
    sc.paperW = b.paperW;
    sc.paperH = b.paperH;
    s.page = b.page;

    auto entry = [&]( const std::string& aKey )
    {
        auto it = b.titleBlock.find( aKey );
        return it == b.titleBlock.end() ? std::string() : it->second;
    };

    sc.titleBlock.title = entry( "TITLE" );
    sc.titleBlock.date = entry( "ISSUE_DATE" );
    sc.titleBlock.rev = entry( "REVISION" );
    sc.titleBlock.company = entry( "COMPANY" );

    for( size_t k = 0; k < sc.titleBlock.comments.size(); ++k )
        sc.titleBlock.comments[k] = entry( "COMMENT" + std::to_string( k + 1 ) );

    for( size_t k = 0; k < aPages; ++k )
    {
        SheetNode n;
        n.screen = 0;
        n.path = "/";
        n.page = std::to_string( k + 1 );
        s.sheets.push_back( n );
    }

    return s;
}


/// "1:1", "1:2", "1.5:1"
std::string scaleText( double aScale )
{
    return aScale >= 1.0 ? real( aScale, 2 ) + ":1" : "1:" + real( 1.0 / aScale, 2 );
}

} // anonymous namespace


std::string SchematicPdf( const Schematic& aSch, const PdfOptions& aOptions )
{
    PdfDocument      pdf;
    std::vector<int> pageOf( aSch.sheets.size(), -1 );
    bool             any = false;

    for( size_t i = 0; i < aSch.sheets.size(); ++i )
    {
        if( aSch.sheets[i].screen < 0 || ( aOptions.sheet >= 0 && aOptions.sheet != (int) i ) )
            continue;

        const SchScreen& sc = aSch.screens[(size_t) aSch.sheets[i].screen];
        pageOf[i] = pdf.AddPage( sc.paperW, sc.paperH );
        any = true;
    }

    if( !any )
        throw std::runtime_error( Tr( "Nothing to draw" ) );

    std::string title = aOptions.title;

    for( size_t i = 0; i < aSch.sheets.size(); ++i )
    {
        const SheetNode& node = aSch.sheets[i];
        const int        page = pageOf[i];

        if( page < 0 )
            continue;

        const SchScreen&      sc = aSch.screens[(size_t) node.screen];
        std::vector<VecPaint> paints;
        Placement             T;
        T.pageH = sc.paperH;
        PaintSchematicSheet( aSch, (int) i, aOptions.frame, paints );
        drawPaints( pdf, page, paints, T, aOptions.color );

        if( title.empty() )
            title = sc.titleBlock.title.empty() ? baseName( sc.fileName ) : sc.titleBlock.title;

        std::string name = node.name.empty() ? baseName( sc.fileName ) : node.name;
        pdf.Bookmark( page, node.page.empty() ? name : node.page + "  " + name,
                      node.parent >= 0 ? pageOf[(size_t) node.parent] : -1 );

        for( int child : node.children )
        {
            const SheetNode& c = aSch.sheets[(size_t) child];

            if( pageOf[(size_t) child] >= 0 && c.sheetItem >= 0 && c.sheetItem < (int) sc.sheets.size() )
            {
                const SchSheet& box = sc.sheets[(size_t) c.sheetItem];
                pdf.Link( page, T( box.pos ), T( box.pos + box.size ), pageOf[(size_t) child] );
            }
        }
    }

    return pdf.Write( title, aOptions, false );
}


std::string BoardPdf( const Board& b, const std::string& aName, const std::vector<BoardPdfPage>& aPages,
                      const PdfOptions& aOptions, std::vector<std::string>& aNotes )
{
    BBox area = b.OutlineBBox();

    if( !area.valid() )
        area = b.ContentBBox();

    if( !area.valid() || aPages.empty() )
        throw std::runtime_error( Tr( "Nothing to draw" ) );

    const double boardW = std::max( 0.01, area.maxX - area.minX ), boardH = std::max( 0.01, area.maxY - area.minY );
    const Pt     middle( ( area.minX + area.maxX ) / 2, ( area.minY + area.maxY ) / 2 );
    double       paperW = b.paperW, paperH = b.paperH;
    Placement    T;
    T.scale = aOptions.scale;

    // the board is at the same place on every page, so that films line up
    if( aOptions.frame )
    {
        // the free area: inside the border, above the title block
        const double left = 14, top = 14, freeW = std::max( 20.0, paperW - 28 ), freeH = std::max( 20.0, paperH - 62 );

        if( T.scale <= 0 )
            T.scale = std::min( freeW / boardW, freeH / boardH );

        if( T.scale == 1.0 )
        {
            // like KiCad: where the board lies on its page, mirrored about the middle of the page
            T.origin = Pt( paperW / 2, 0 );
            T.at = Pt( paperW / 2, 0 );
        }
        else
        {
            T.origin = middle;
            T.at = Pt( left + freeW / 2, top + freeH / 2 );
        }
    }
    else
    {
        const double roomW = 2 * BOARD_MARGIN, roomH = 2 * BOARD_MARGIN + 2 * CAPTION_SPACE;
        std::string  name;
        bool         found = false;
        paperW = paperH = 0;

        for( const char* size : { "", "A4", "A3", "A2", "A1", "A0" } )
        {
            double w = 0, h = 0;
            name = *size ? std::string( size ) : aOptions.paper;

            if( !PaperSize( name, w, h ) || w * h <= paperW * paperH )
                continue;

            // the board decides whether the page stands or lies
            if( ( boardW > boardH ) != ( w > h ) )
                std::swap( w, h );

            paperW = w;
            paperH = h;

            if( T.scale <= 0 )
                T.scale = std::min( ( w - roomW ) / boardW, ( h - roomH ) / boardH );

            found = boardW * T.scale + roomW <= w + 1e-6 && boardH * T.scale + roomH <= h + 1e-6;

            if( found )
                break;
        }

        if( !found )
        {
            paperW = boardW * T.scale + roomW;
            paperH = boardH * T.scale + roomH;
            aNotes.push_back( TrF( "The board is larger than A0: the page is {0} x {1} mm",
                                   { real( paperW, 0 ), real( paperH, 0 ) } ) );
        }
        else if( name != aOptions.paper )
        {
            aNotes.push_back( TrF( "The board does not fit on {0} at {1}: the page is {2}",
                                   { aOptions.paper, scaleText( T.scale ), name } ) );
        }

        T.origin = middle;
        T.at = Pt( paperW / 2, paperH / 2 );
    }

    T.pageH = paperH;

    const auto copperPage = [&]( const BoardPdfPage& aPage )
    {
        return std::any_of( aPage.layers.begin(), aPage.layers.end(), [&]( int l )
                            { return b.layers.at( (size_t) l ).kind == LayerKind::COPPER; } );
    };
    const auto open = std::count_if( b.zones.begin(), b.zones.end(), []( const Zone& z ) { return z.NeedsFill(); } );

    if( open && std::any_of( aPages.begin(), aPages.end(), copperPage ) )
    {
        aNotes.push_back( TrF( "Copper zones without fill: {0}. Their copper is missing here.",
                               { std::to_string( open ) } ) );
    }

    PdfDocument                       pdf;
    std::map<int, std::vector<Shape>> plotted;
    const Schematic                   frame = frameFor( b, aName, aPages.size() );
    const bool                        color = aOptions.color && !aOptions.negative;
    Placement                         sheet; // things that belong to the page, not the board
    sheet.pageH = paperH;

    for( size_t i = 0; i < aPages.size(); ++i )
    {
        const int               page = pdf.AddPage( paperW, paperH );
        const std::vector<int>& onPage = aPages[i].layers;
        std::string             names;
        T.mirror = aOptions.mirror != aPages[i].mirror;

        if( aOptions.frame && aOptions.frameLines )
        {
            std::vector<VecPaint> paints;
            PaintSchematicSheet( frame, (int) i, true, paints );
            drawPaints( pdf, page, paints, sheet, color );
        }

        if( aOptions.negative )
        {
            const double m = BOARD_MARGIN / 2 / T.scale;
            VecPrim      box;
            box.kind = VecPrim::Kind::FILL;
            box.rings.push_back( { Pt( area.minX - m, area.minY - m ), Pt( area.maxX + m, area.minY - m ),
                                   Pt( area.maxX + m, area.maxY + m ), Pt( area.minX - m, area.maxY + m ) } );
            pdf.SetColor( page, BLACK );
            pdf.Draw( page, { box }, T );
        }

        // holes go over the last layer that has pads
        int  holesAfter = -1;
        bool silk = false;

        for( size_t k = 0; k < onPage.size(); ++k )
        {
            const LayerKind kind = b.layers.at( (size_t) onPage[k] ).kind;

            if( kind == LayerKind::COPPER || kind == LayerKind::MASK )
                holesAfter = (int) k;

            silk |= kind == LayerKind::SILK;
        }

        for( size_t k = 0; k < onPage.size(); ++k )
        {
            const int    l = onPage[k];
            const Layer& layer = b.layers[(size_t) l];
            // under a silkscreen the mask openings stand for the pads (assembly drawings)
            const Rgba   ink = silk && layer.kind == LayerKind::MASK ? PAD_GREY : paperColor( layer.color );
            const Rgba   dark = aOptions.negative ? WHITE : color ? ink : BLACK;
            const Rgba   light = aOptions.negative ? BLACK : WHITE;
            names += ( k ? " + " : "" ) + layer.display;

            if( !plotted.count( l ) )
                plotted[l] = plottedLayer( b, l );

            // runs of one polarity: a clear shape erases what came before it
            VecList prims;
            Acc     acc;
            acc.rec = &prims;
            bool    clear = false;
            auto    flush = [&]()
            {
                if( !prims.empty() )
                {
                    pdf.SetColor( page, clear ? light : dark );
                    pdf.Draw( page, prims, T );
                }

                prims.clear();
            };

            for( const Shape& s : plotted[l] )
            {
                if( s.clear != clear )
                {
                    flush();
                    clear = s.clear;
                }

                DrawShape( acc, s );
            }

            flush();

            for( const Text& t : b.texts )
            {
                if( t.layer != l || !t.visible )
                    continue;

                VecPrim p;
                p.kind = VecPrim::Kind::TEXT;
                p.text = b.ResolveText( t.text, t.footprint, t.layer );
                p.layout.pos = t.pos;
                p.layout.sizeX = t.sizeX;
                p.layout.sizeY = t.sizeY;
                p.layout.thickness = t.thickness;
                p.layout.angle = t.angle;
                p.layout.lineSpacing = t.lineSpacing;
                p.layout.mirror = t.mirror;
                p.layout.italic = t.italic;
                p.layout.hAlign = t.hAlign;
                p.layout.vAlign = t.vAlign;
                prims.push_back( std::move( p ) );
            }

            if( !prims.empty() )
                pdf.Draw( page, prims, T );

            if( (int) k == holesAfter && aOptions.holes != PdfOptions::Holes::NONE )
            {
                VecList over, solid;
                holes( b, onPage, aOptions.holes, over, solid );
                pdf.SetColor( page, light );
                pdf.Draw( page, over, T );
                pdf.SetColor( page, dark );
                pdf.Draw( page, solid, T );
            }
        }

        if( !aOptions.frame )
        {
            // under the board, readable on the paper: which film this is
            std::string caption = aName + "  -  " + names + "  -  " + scaleText( T.scale );

            if( T.mirror )
                caption += std::string( "  -  " ) + Tr( "mirrored" );

            if( aOptions.negative )
                caption += std::string( "  -  " ) + Tr( "negative" );

            TextLayout L;
            L.sizeX = L.sizeY = 2.0;
            L.thickness = 0.2;
            const Pt     size = StrokeFont::Get().Extents( caption, L );
            const double shrink = std::min( 1.0, ( paperW - 2 * BOARD_MARGIN ) / std::max( 1.0, size.x ) );
            L.sizeX *= shrink;
            L.sizeY *= shrink;
            L.thickness *= shrink;
            L.pos = Pt( paperW / 2, ( paperH + boardH * T.scale ) / 2 + CAPTION_SPACE );

            std::vector<Path> strokes;
            StrokeFont::Get().Layout( caption, L, strokes );
            VecList prims;
            Acc     acc;
            acc.rec = &prims;

            for( const Path& s : strokes )
                acc.polyline( s, L.thickness, false );

            VecPrim t;
            t.kind = VecPrim::Kind::TEXT;
            t.text = caption;
            t.layout = L;
            prims.push_back( t );
            pdf.SetColor( page, BLACK );
            pdf.Draw( page, prims, sheet );
        }

        pdf.Bookmark( page, names, -1 );
    }

    std::string title = aOptions.title;

    if( title.empty() )
    {
        auto it = b.titleBlock.find( "TITLE" );
        title = it != b.titleBlock.end() && !it->second.empty() ? it->second : aName;
    }

    return pdf.Write( title, aOptions, !aOptions.frame );
}

} // namespace kp
