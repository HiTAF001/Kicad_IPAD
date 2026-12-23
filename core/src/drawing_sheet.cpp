/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */
#include "drawing_sheet.h"
#include "base64.h"
#include "i18n.h"
#include "json.h"
#include "sexpr.h"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace kp
{

namespace
{

constexpr int MAX_REPEAT = 100;

/// "(bold yes)", "(bold)" or a bare "bold".
bool flag( const N& aNode, std::string_view aName )
{
    if( aNode.hasAtom( aName ) )
        return true;

    N c = aNode.find( aName );
    return c && c.str( 0 ) != "no" && c.str( 0 ) != "false";
}


SheetPoint point( const N& aNode )
{
    SheetPoint p;
    p.x = aNode.num( 0 );
    p.y = aNode.num( 1 );

    if( aNode.hasAtom( "ltcorner" ) )
        p.corner = SheetCorner::LEFT_TOP;
    else if( aNode.hasAtom( "lbcorner" ) )
        p.corner = SheetCorner::LEFT_BOTTOM;
    else if( aNode.hasAtom( "rtcorner" ) )
        p.corner = SheetCorner::RIGHT_TOP;

    return p;
}


/// The "%T" codes of files before KiCad 6 as text variables.
std::string oldCodes( const std::string& aText )
{
    std::string out;

    for( size_t i = 0; i < aText.size(); ++i )
    {
        if( aText[i] != '%' || i + 1 >= aText.size() )
        {
            out += aText[i];
            continue;
        }

        char c = aText[++i];

        switch( c )
        {
        case '%': out += '%'; break;
        case 'D': out += "${ISSUE_DATE}"; break;
        case 'R': out += "${REVISION}"; break;
        case 'K': out += "${KICAD_VERSION}"; break;
        case 'Z': out += "${PAPER}"; break;
        case 'S': out += "${#}"; break;
        case 'N': out += "${##}"; break;
        case 'F': out += "${FILENAME}"; break;
        case 'L': out += "${LAYER}"; break;
        case 'P': out += "${SHEETPATH}"; break;
        case 'Y': out += "${COMPANY}"; break;
        case 'T': out += "${TITLE}"; break;
        case 'C':
            if( i + 1 < aText.size() && aText[i + 1] >= '0' && aText[i + 1] <= '8' )
                out += std::string( "${COMMENT" ) + (char) ( aText[++i] + 1 ) + "}";

            break;
        default:
            out += '%';
            out += c;
            break;
        }
    }

    return out;
}


void common( SheetItem& aItem, const N& aNode )
{
    if( N c = aNode.find( "name" ) )
        aItem.name = std::string( c.str( 0 ) );

    if( N c = aNode.find( "option" ) )
    {
        if( c.str( 0 ) == "page1only" )
            aItem.pages = SheetItem::Pages::FIRST_ONLY;
        else if( c.str( 0 ) == "notonpage1" )
            aItem.pages = SheetItem::Pages::NOT_FIRST;
    }

    if( N c = aNode.find( "linewidth" ) )
        aItem.lineWidth = c.num( 0 );

    if( N c = aNode.find( "repeat" ) )
        aItem.repeat = std::clamp( (int) c.num( 0, 1 ), 1, MAX_REPEAT );

    if( N c = aNode.find( "incrx" ) )
        aItem.stepX = c.num( 0 );

    if( N c = aNode.find( "incry" ) )
        aItem.stepY = c.num( 0 );

    if( N c = aNode.find( "incrlabel" ) )
        aItem.stepLabel = (int) c.num( 0, 1 );

    if( N c = aNode.find( "rotate" ) )
        aItem.angle = c.num( 0 );
}


/// The file of a picture: base64 in "data", or hexadecimal lines in "pngdata" before KiCad 8.
void picture( SheetItem& aItem, const N& aNode, bool aFixedDensity )
{
    double      scale = 1.0;
    std::string bytes;

    if( N c = aNode.find( "scale" ) )
        scale = c.num( 0, 1.0 );

    if( N data = aNode.find( "data" ) )
    {
        Base64Reader reader( bytes );

        for( N c = data.first().next(); c; c = c.next() )
            reader.Add( c.text() );
    }
    else if( N lines = aNode.find( "pngdata" ) )
    {
        int  high = -1;
        auto digit = []( char ch )
        {
            return ch >= '0' && ch <= '9' ? ch - '0' : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10
                   : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10 : -1;
        };

        for( N line = lines.first().next(); line; line = line.next() )
        {
            for( N c = line.first().next(); c; c = c.next() )
            {
                for( char ch : c.text() )
                {
                    int d = digit( ch );

                    if( d < 0 )
                        continue;

                    if( high >= 0 )
                        bytes += (char) ( high << 4 | d );

                    high = high < 0 ? d : -1;
                }
            }
        }
    }

    aItem.image = StoreImage( std::move( bytes ), scale, aFixedDensity );
}


void text( SheetItem& aItem, const N& aNode, bool aOldCodes )
{
    aItem.text = std::string( aNode.str( 0 ) );

    if( aOldCodes )
        aItem.text = oldCodes( aItem.text );

    if( N c = aNode.find( "pos" ) )
        aItem.start = point( c );

    aItem.attr.sizeX = aItem.attr.sizeY = 0;
    aItem.attr.hAlign = HAlign::LEFT;
    aItem.attr.vAlign = VAlign::CENTER;

    if( N f = aNode.find( "font" ) )
    {
        if( N c = f.find( "size" ) )
        {
            aItem.attr.sizeX = c.num( 0 );
            aItem.attr.sizeY = c.num( 1 );
        }

        if( N c = f.find( "linewidth" ) )
            aItem.lineWidth = c.num( 0 );

        if( N c = f.find( "color" ) )
        {
            aItem.attr.color = { (float) ( c.num( 0 ) / 255.0 ), (float) ( c.num( 1 ) / 255.0 ),
                                 (float) ( c.num( 2 ) / 255.0 ), (float) c.num( 3, 1.0 ) };
        }

        aItem.attr.bold = flag( f, "bold" );
        aItem.attr.italic = flag( f, "italic" );
    }

    if( N j = aNode.find( "justify" ) )
    {
        if( j.hasAtom( "center" ) )
            aItem.attr.hAlign = HAlign::CENTER;
        else if( j.hasAtom( "right" ) )
            aItem.attr.hAlign = HAlign::RIGHT;

        if( j.hasAtom( "top" ) )
            aItem.attr.vAlign = VAlign::TOP;
        else if( j.hasAtom( "bottom" ) )
            aItem.attr.vAlign = VAlign::BOTTOM;
    }

    if( N c = aNode.find( "maxlen" ) )
        aItem.maxWidth = c.num( 0 );

    if( N c = aNode.find( "maxheight" ) )
        aItem.maxHeight = c.num( 0 );
}


std::string lower( std::string aText )
{
    for( char& c : aText )
        c = (char) std::tolower( (unsigned char) c );

    return aText;
}


std::string fileOf( const std::string& aPath )
{
    size_t slash = aPath.find_last_of( "/\\" );
    return slash == std::string::npos ? aPath : aPath.substr( slash + 1 );
}


std::string folderOf( const std::string& aPath )
{
    return aPath.substr( 0, aPath.size() - fileOf( aPath ).size() );
}


std::string stemOf( const std::string& aPath )
{
    std::string f = fileOf( aPath );
    size_t      dot = f.rfind( '.' );
    return dot == std::string::npos ? f : f.substr( 0, dot );
}


bool endsWith( const std::string& aText, const char* aEnd )
{
    const std::string end = aEnd;
    return aText.size() >= end.size() && lower( aText.substr( aText.size() - end.size() ) ) == end;
}

} // anonymous namespace


Pt DrawingSheet::Place( const SheetPoint& aPoint, const SheetItem& aItem, int aStep, double aPageW, double aPageH ) const
{
    double x = aPoint.x + aStep * aItem.stepX, y = aPoint.y + aStep * aItem.stepY;
    bool   fromLeft = aPoint.corner == SheetCorner::LEFT_TOP || aPoint.corner == SheetCorner::LEFT_BOTTOM;
    bool   fromTop = aPoint.corner == SheetCorner::LEFT_TOP || aPoint.corner == SheetCorner::RIGHT_TOP;
    return Pt( fromLeft ? left + x : aPageW - right - x, fromTop ? top + y : aPageH - bottom - y );
}


bool DrawingSheet::Drawn( const SheetItem& aItem, int aStep, double aPageW, double aPageH ) const
{
    if( aStep == 0 )
        return true;

    auto inside = [&]( const Pt& p )
    {
        return p.x >= left && p.x <= aPageW - right && p.y >= top && p.y <= aPageH - bottom;
    };

    Pt start = Place( aItem.start, aItem, aStep, aPageW, aPageH );

    if( aItem.kind != SheetItem::POLYGON )
    {
        return inside( start )
               && ( ( aItem.kind != SheetItem::LINE && aItem.kind != SheetItem::RECT )
                    || inside( Place( aItem.end, aItem, aStep, aPageW, aPageH ) ) );
    }

    for( const Path& path : aItem.polygons )
    {
        for( const Pt& p : path )
        {
            if( !inside( start + p ) )
                return false;
        }
    }

    return true;
}


std::string SheetLabel( const std::string& aText, int aStep )
{
    if( aText.empty() || aStep == 0 )
        return aText;

    std::string out = aText.substr( 0, aText.size() - 1 );
    char        last = aText.back();

    if( last >= '0' && last <= '9' )
        return out + std::to_string( last - '0' + aStep );

    int code = (unsigned char) last + aStep;
    return code > 0 && code < 128 && (unsigned char) last < 128 ? out + (char) code : aText;
}


DrawingSheet ParseDrawingSheet( const char* aData, size_t aLen )
{
    SReader reader( aData, aLen );
    SPool   pool;
    N       root = reader.ParseAll( pool );

    if( root.head() != "kicad_wks" && root.head() != "page_layout" && root.head() != "drawing_sheet" )
        throw ParseError( Tr( "Not a KiCad drawing sheet file" ), 0 );

    DrawingSheet s;
    bool         old = root.head() == "page_layout" || !root.find( "version" );

    if( N setup = root.find( "setup" ) )
    {
        auto value = [&]( const char* aName, double& aOut )
        {
            if( N c = setup.find( aName ) )
                aOut = c.num( 0, aOut );
        };

        if( N c = setup.find( "textsize" ) )
        {
            s.textSizeX = c.num( 0, s.textSizeX );
            s.textSizeY = c.num( 1, s.textSizeY );
        }

        value( "linewidth", s.lineWidth );
        value( "textlinewidth", s.textWidth );
        value( "left_margin", s.left );
        value( "right_margin", s.right );
        value( "top_margin", s.top );
        value( "bottom_margin", s.bottom );
    }

    for( N c = root.first().next(); c; c = c.next() )
    {
        std::string_view h = c.head();
        SheetItem        item;

        if( h == "line" || h == "rect" )
        {
            item.kind = h == "line" ? SheetItem::LINE : SheetItem::RECT;
            common( item, c );

            if( N p = c.find( "start" ) )
                item.start = point( p );

            if( N p = c.find( "end" ) )
                item.end = point( p );
        }
        else if( h == "tbtext" )
        {
            item.kind = SheetItem::TEXT;
            common( item, c );
            text( item, c, old );
        }
        else if( h == "polygon" )
        {
            item.kind = SheetItem::POLYGON;
            common( item, c );

            if( N p = c.find( "pos" ) )
                item.start = point( p );

            for( N pts = c.first(); pts; pts = pts.next() )
            {
                if( pts.head() != "pts" )
                    continue;

                Path path;

                for( N p = pts.first(); p; p = p.next() )
                {
                    if( p.head() == "xy" )
                        path.push_back( Pt( p.num( 0 ), p.num( 1 ) ) );
                }

                if( path.size() >= 3 )
                    item.polygons.push_back( std::move( path ) );
            }
        }
        else if( h == "bitmap" )
        {
            item.kind = SheetItem::BITMAP;
            common( item, c );

            if( N p = c.find( "pos" ) )
                item.start = point( p );

            picture( item, c, old || root.find( "version" ).num( 0 ) < 20230607 );
        }
        else
        {
            continue;
        }

        s.items.push_back( std::move( item ) );
    }

    return s;
}


bool ProjectPageFile( const std::string& aName )
{
    return endsWith( aName, ".kicad_pro" ) || endsWith( aName, ".kicad_wks" );
}


ProjectPage ReadProjectPage( const std::vector<SchFile>& aFiles, const std::string& aOwner, const char* aSection )
{
    ProjectPage    page;
    const SchFile* project = nullptr;
    const SchFile* only = nullptr;
    int            count = 0;

    // the project of a design has its name
    for( const SchFile& f : aFiles )
    {
        if( !endsWith( f.name, ".kicad_pro" ) )
            continue;

        only = &f;
        ++count;

        if( stemOf( f.name ) == stemOf( aOwner ) && ( !project || folderOf( f.name ) == folderOf( aOwner ) ) )
            project = &f;
    }

    if( !project && count == 1 )
        project = only;

    page.name = project ? stemOf( project->name ) : stemOf( aOwner );

    if( !project )
        return page;

    JValue      json;
    std::string error;

    if( !ParseJson( project->data.data(), project->data.size(), json, error ) )
        return page;

    if( const JValue* vars = json.Get( "text_variables" ); vars && vars->IsObject() )
    {
        for( const auto& [name, value] : vars->obj )
        {
            if( value.IsString() )
                page.variables[name] = value.s;
        }
    }

    const JValue* setting = json.Path( { aSection, "page_layout_descr_file" } );

    if( !setting || !setting->IsString() || setting->s.empty() )
        return page;

    page.fileName = setting->s;
    const std::string wanted = lower( fileOf( page.fileName ) );
    const SchFile*    found = nullptr;

    // the path may lead through a variable or another computer's folders: the name decides, and
    // among files of that name the one whose path ends like the setting
    for( const SchFile& f : aFiles )
    {
        if( lower( fileOf( f.name ) ) != wanted )
            continue;

        std::string path = page.fileName;
        std::replace( path.begin(), path.end(), '\\', '/' );

        if( !found || ( path.size() >= f.name.size() && path.compare( path.size() - f.name.size(), f.name.size(), f.name ) == 0 ) )
            found = &f;
    }

    if( !found )
    {
        page.note = TrF( "Drawing sheet not available: {0}", { page.fileName } );
        return page;
    }

    try
    {
        page.sheet = std::make_shared<DrawingSheet>( ParseDrawingSheet( found->data.data(), found->data.size() ) );
    }
    catch( const ParseError& e )
    {
        page.note = TrF( "{0} could not be read: {1}", { found->name, e.what() } );
    }

    return page;
}

} // namespace kp
