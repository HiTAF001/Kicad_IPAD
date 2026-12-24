/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */
#include "eagle_util.h"
#include "sexpr.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace kp
{
namespace eagle
{

double LengthNm( const std::string& aValue )
{
    double unit = aValue.find( "mil" ) != std::string::npos ? NM_PER_MIL : NM_PER_MM;

    // [-]integer[.fraction], exact like KiCad's ECOORD (fraction digits beyond 8 truncated)
    const char* p = aValue.c_str();

    while( *p == ' ' )
        ++p;

    bool negative = *p == '-';

    if( *p == '-' || *p == '+' )
        ++p;

    if( !std::isdigit( (unsigned char) *p ) && !( *p == '.' && std::isdigit( (unsigned char) p[1] ) ) )
        return 0.0;

    const double limit = MAX_LENGTH * NM_PER_MM;
    long long    integer = 0;

    while( std::isdigit( (unsigned char) *p ) )
    {
        if( integer < 100000000000LL )
            integer = integer * 10 + ( *p - '0' );

        ++p;
    }

    double value = LimitNumber( (double) integer * unit, limit );

    if( *p == '.' )
    {
        ++p;
        long long fraction = 0;
        int       digits = 0;

        while( std::isdigit( (unsigned char) *p ) )
        {
            if( digits < 8 )
            {
                fraction = fraction * 10 + ( *p - '0' );
                ++digits;
            }

            ++p;
        }

        if( *p == 'e' || *p == 'E' )
        {
            // not written by Eagle, but read it anyway
            return LimitNumber( std::strtod( aValue.c_str(), nullptr ) * unit, limit );
        }

        long long scale = 1;

        for( int i = 0; i < digits; ++i )
            scale *= 10;

        // integer division as in KiCad: whole nanometres
        value += (double) ( (long long) ( (double) fraction * unit ) / scale );
    }
    else if( *p == 'e' || *p == 'E' )
    {
        return LimitNumber( std::strtod( aValue.c_str(), nullptr ) * unit, limit );
    }

    return negative ? -value : value;
}


double AttrNm( const XmlNode& aNode, const char* aName, double aDefault )
{
    const std::string* v = aNode.Attr( aName );
    return v ? LengthNm( *v ) : aDefault;
}


double AttrDouble( const XmlNode& aNode, const char* aName, double aDefault )
{
    const std::string* v = aNode.Attr( aName );

    if( !v || v->empty() )
        return aDefault;

    char*  end = nullptr;
    double d = std::strtod( v->c_str(), &end );
    return end == v->c_str() ? aDefault : LimitNumber( d );
}


int AttrInt( const XmlNode& aNode, const char* aName, int aDefault )
{
    const std::string* v = aNode.Attr( aName );

    if( !v || v->empty() )
        return aDefault;

    char* end = nullptr;
    long  n = std::strtol( v->c_str(), &end, 10 );
    return end == v->c_str() ? aDefault : (int) LimitNumber( (double) n );
}


bool AttrBool( const XmlNode& aNode, const char* aName, bool aDefault )
{
    const std::string* v = aNode.Attr( aName );

    if( !v )
        return aDefault;

    return *v == "yes";
}


Rot ParseRot( const std::string& aText )
{
    Rot r;
    r.spin = aText.find( 'S' ) != std::string::npos;
    r.mirror = aText.find( 'M' ) != std::string::npos;

    if( aText.find( 'R' ) == std::string::npos )
        return r;

    size_t i = 0;

    while( i < aText.size() && !std::isdigit( (unsigned char) aText[i] ) )
        ++i;

    if( i < aText.size() )
        r.degrees = LimitNumber( std::strtod( aText.c_str() + i, nullptr ) );

    return r;
}


Rot AttrRot( const XmlNode& aNode, const char* aName )
{
    const std::string* v = aNode.Attr( aName );
    return v ? ParseRot( *v ) : Rot();
}


int ParseAlign( const std::string& a )
{
    if( a == "center" )
        return ALIGN_CENTER;
    if( a == "center-right" )
        return ALIGN_CENTER_RIGHT;
    if( a == "top-left" )
        return ALIGN_TOP_LEFT;
    if( a == "top-center" )
        return ALIGN_TOP_CENTER;
    if( a == "top-right" )
        return ALIGN_TOP_RIGHT;
    if( a == "bottom-center" )
        return ALIGN_BOTTOM_CENTER;
    if( a == "bottom-right" )
        return ALIGN_BOTTOM_RIGHT;
    if( a == "center-left" )
        return ALIGN_CENTER_LEFT;

    return ALIGN_BOTTOM_LEFT;
}


void AlignToJustify( int aAlign, int& aH, int& aV )
{
    switch( aAlign )
    {
    case ALIGN_BOTTOM_LEFT: aH = -1; aV = 1; break;
    case ALIGN_BOTTOM_RIGHT: aH = 1; aV = 1; break;
    case ALIGN_BOTTOM_CENTER: aH = 0; aV = 1; break;
    case ALIGN_CENTER_RIGHT: aH = 1; aV = 0; break;
    case ALIGN_CENTER_LEFT: aH = -1; aV = 0; break;
    case ALIGN_TOP_CENTER: aH = 0; aV = -1; break;
    case ALIGN_TOP_LEFT: aH = -1; aV = -1; break;
    case ALIGN_TOP_RIGHT: aH = 1; aV = -1; break;
    default: aH = 0; aV = 0; break;
    }
}


int JustifyToAlign( int aH, int aV )
{
    for( int a = -4; a <= 4; ++a )
    {
        int h, v;
        AlignToJustify( a, h, v );

        if( h == aH && v == aV )
            return a;
    }

    return ALIGN_CENTER;
}


std::string Upper( const std::string& aText )
{
    std::string s = aText;

    for( char& c : s )
        c = (char) std::toupper( (unsigned char) c );

    return s;
}


namespace
{

/// KiCad's substituteVariable: a lone ">NAME" style token becomes a text variable.
bool substituteVariable( std::string& aText )
{
    if( aText.empty() || aText[0] != '>' )
        return false;

    size_t sp = aText.find( ' ' );

    if( sp != std::string::npos && sp + 1 < aText.size() )
        return false;

    std::string t = Upper( aText );

    static const char* table[][2] = {
        { ">NAME", "${REFERENCE}" },        { ">VALUE", "${VALUE}" },
        { ">PART", "${REFERENCE}" },        { ">GATE", "${UNIT}" },
        { ">MODULE", "${FOOTPRINT_NAME}" }, { ">SHEETNR", "${#}" },
        { ">SHEETS", "${##}" },             { ">SHEET", "${#}/${##}" },
        { ">SHEETNR_TOTAL", "${#}" },       { ">SHEETS_TOTAL", "${##}" },
        { ">SHEET_TOTAL", "${#}/${##}" },   { ">SHEET_HEADLINE", "${SHEETNAME}" },
        { ">ASSEMBLY_VARIANT", "${ASSEMBLY_VARIANT}" }, { ">DRAWING_NAME", "${PROJECTNAME}" },
        { ">LAST_DATE_TIME", "${CURRENT_DATE}" },        { ">PLOT_DATE_TIME", "${CURRENT_DATE}" },
    };

    for( const auto& e : table )
    {
        if( t == e[0] )
        {
            aText = e[1];
            return true;
        }
    }

    std::string name = aText.substr( 1 );

    while( !name.empty() && ( name.back() == ' ' || name.back() == '\t' ) )
        name.pop_back();

    aText = "${" + name + "}";
    return true;
}

} // anonymous namespace


std::string InterpretText( const std::string& aText )
{
    std::string token = aText;

    if( substituteVariable( token ) )
        return token;

    std::string text;
    bool        sectionOpen = false;

    for( size_t i = 0; i < aText.size(); ++i )
    {
        char c = aText[i];

        if( c == '\\' )
        {
            if( i + 1 != aText.size() )
                text += aText[i + 1];

            ++i;
            continue;
        }

        if( c == '~' )
        {
            if( ( i + 1 < aText.size() && aText[i + 1] == '{' ) || aText == "~" )
            {
                text += "~~";
                continue;
            }
        }

        if( c == '!' )
        {
            if( sectionOpen )
            {
                text += '~';
                sectionOpen = false;
                continue;
            }

            static const char* escapeChars = " )]}'\"";

            if( i + 1 != aText.size() && !std::strchr( escapeChars, aText[i + 1] ) )
            {
                sectionOpen = true;
                text += '~';
            }
            else
            {
                text += c;
            }

            continue;
        }

        if( c == ',' && sectionOpen )
        {
            text += '~';
            sectionOpen = false;
        }

        text += c;
    }

    return text;
}


std::string NewOverbarNotation( const std::string& aOld )
{
    if( aOld == "~" )
        return aOld;

    std::string s;
    bool        inOverbar = false;

    for( size_t i = 0; i < aOld.size(); ++i )
    {
        char c = aOld[i];

        if( c == '~' )
        {
            if( i + 1 < aOld.size() && aOld[i + 1] == '~' )
            {
                if( i + 2 < aOld.size() && aOld[i + 2] == '{' )
                {
                    s += "~~{}";
                    continue;
                }

                s += '~';
                ++i;
                continue;
            }
            else if( i + 1 < aOld.size() && aOld[i + 1] == '{' )
            {
                return aOld;
            }
            else
            {
                s += inOverbar ? "}" : "~{";
                inOverbar = !inOverbar;
                continue;
            }
        }
        else if( ( c == ' ' || c == '}' || c == ')' ) && inOverbar )
        {
            s += '}';
            inOverbar = false;
        }

        s += c;
    }

    if( inOverbar )
        s += '}';

    return s;
}


std::string EscapeNetName( const std::string& aName )
{
    std::string s = aName;
    std::replace( s.begin(), s.end(), '!', '~' );
    return NewOverbarNotation( s );
}


std::string LegalFileName( const std::string& aName )
{
    std::string s = aName;

    for( char& c : s )
    {
        if( std::strchr( "\\/:\"<>|*?", c ) && c != 0 )
            c = '_';
    }

    return s;
}


double Normalize360( double a )
{
    a = std::fmod( a, 360.0 );

    if( a < 0 )
        a += 360.0;

    if( a >= 360.0 )
        a -= 360.0;

    return a;
}


double Normalize180( double a )
{
    a = Normalize360( a );

    if( a > 180.0 )
        a -= 360.0;

    return a;
}


P2 AttrXY( const XmlNode& aNode, const char* aX, const char* aY )
{
    return P2 { AttrNm( aNode, aX ), -AttrNm( aNode, aY ) };
}


P2 RotateKi( const P2& p, double aDeg )
{
    double a = Normalize360( aDeg );

    // exact for the right angles, like KiCad
    if( a == 0.0 )
        return p;
    if( a == 90.0 )
        return P2 { p.y, -p.x };
    if( a == 180.0 )
        return P2 { -p.x, -p.y };
    if( a == 270.0 )
        return P2 { -p.y, p.x };

    double r = a * PI / 180.0;
    double c = std::cos( r ), s = std::sin( r );
    return P2 { p.x * c + p.y * s, p.y * c - p.x * s };
}


bool ArcCenter( const P2& aStart, const P2& aEnd, double aCurve, P2& aCenter )
{
    double dx = aEnd.x - aStart.x, dy = aEnd.y - aStart.y;
    double dlen = std::sqrt( dx * dx + dy * dy );

    if( !std::isnormal( dlen ) || !std::isnormal( aCurve ) )
        return false;

    P2     mid { ( aStart.x + aEnd.x ) / 2, ( aStart.y + aEnd.y ) / 2 };
    double dist = dlen / ( 2 * std::tan( aCurve * PI / 180.0 / 2 ) );
    aCenter = P2 { mid.x + dist * ( dy / dlen ), mid.y - dist * ( dx / dlen ) };
    return true;
}


P2 ArcMid( const P2& aStart, const P2& aCenter, double aCurve )
{
    // an Eagle counter-clockwise bend is clockwise in Y-down maths coordinates
    double t = -aCurve / 2 * PI / 180.0;
    double vx = aStart.x - aCenter.x, vy = aStart.y - aCenter.y;
    return P2 { aCenter.x + vx * std::cos( t ) - vy * std::sin( t ), aCenter.y + vx * std::sin( t ) + vy * std::cos( t ) };
}


int ArcSegments( double aRadiusNm, double aDegrees )
{
    double radius = std::max( 1.0, std::round( aRadiusNm ) );
    double relError = 5000.0 / radius;
    double inc = 180.0 / PI * std::acos( std::max( -1.0, 1.0 - relError ) ) * 2;
    inc = std::clamp( inc, 0.01, 360.0 / 8 );
    int n = (int) std::lround( std::min( std::fabs( aDegrees ), 360.0 ) / inc );
    return std::max( n, 2 );
}


std::vector<P2> PolygonPoints( const XmlNode& aPolygon )
{
    std::vector<const XmlNode*> v;

    for( const XmlNode& c : aPolygon.children )
    {
        if( c.name == "vertex" )
            v.push_back( &c );
    }

    std::vector<P2> pts;

    if( v.empty() )
        return pts;

    for( size_t i = 0; i < v.size(); ++i )
    {
        const XmlNode& v1 = *v[i];
        const XmlNode& v2 = *v[( i + 1 ) % v.size()];
        P2             a = AttrXY( v1, "x", "y" );
        pts.push_back( a );

        double curve = AttrDouble( v1, "curve", 0.0 );
        P2     c;

        if( curve == 0.0 || !ArcCenter( a, AttrXY( v2, "x", "y" ), curve, c ) )
            continue;

        P2     b = AttrXY( v2, "x", "y" );
        double angle = curve * PI / 180.0;
        double endAngle = std::atan2( b.y - c.y, b.x - c.x );
        double radius = std::hypot( c.x - a.x, c.y - a.y );

        if( std::round( radius ) == 0 )
            radius = 1.0;

        int    segs = ArcSegments( radius, curve );
        double delta = angle / segs;
        double t = endAngle + angle;

        // counted too: a step may be too small to change the angle
        for( int k = 0; k < segs && std::fabs( t - endAngle ) > std::fabs( delta ); ++k, t -= delta )
            pts.push_back( P2 { std::round( radius * std::cos( t ) ) + c.x, std::round( radius * std::sin( t ) ) + c.y } );
    }

    return pts;
}


std::vector<P2> InflatePolygon( const std::vector<P2>& aPts, double aDist )
{
    // drop repeated points first: they have no direction
    std::vector<P2> p;

    for( const P2& q : aPts )
    {
        if( p.empty() || std::hypot( q.x - p.back().x, q.y - p.back().y ) > 0.5 )
            p.push_back( q );
    }

    while( p.size() > 1 && std::hypot( p.front().x - p.back().x, p.front().y - p.back().y ) <= 0.5 )
        p.pop_back();

    if( aDist == 0.0 || p.size() < 3 )
        return p;

    double area = 0;

    for( size_t i = 0; i < p.size(); ++i )
    {
        const P2& a = p[i];
        const P2& b = p[( i + 1 ) % p.size()];
        area += a.x * b.y - b.x * a.y;
    }

    // outward normal of edge a->b: rotate the direction by -90 degrees for a counter-clockwise
    // (positive area) polygon in these coordinates, +90 for a clockwise one
    double          sign = area > 0 ? 1.0 : -1.0;
    std::vector<P2> out;
    size_t          n = p.size();

    for( size_t i = 0; i < n; ++i )
    {
        const P2& prev = p[( i + n - 1 ) % n];
        const P2& cur = p[i];
        const P2& next = p[( i + 1 ) % n];

        auto normal = [&]( const P2& a, const P2& b )
        {
            double dx = b.x - a.x, dy = b.y - a.y;
            double l = std::hypot( dx, dy );
            return P2 { sign * dy / l, -sign * dx / l };
        };

        P2     n1 = normal( prev, cur );
        P2     n2 = normal( cur, next );
        double dot = n1.x * n2.x + n1.y * n2.y;

        if( dot < -0.999 )
        {
            // the outline turns back on itself: two corners instead of an endless spike
            out.push_back( P2 { cur.x + n1.x * aDist, cur.y + n1.y * aDist } );
            out.push_back( P2 { cur.x + n2.x * aDist, cur.y + n2.y * aDist } );
            continue;
        }

        double k = aDist / ( 1.0 + dot );
        out.push_back( P2 { cur.x + ( n1.x + n2.x ) * k, cur.y + ( n1.y + n2.y ) * k } );
    }

    return out;
}


std::string LibraryKey( const std::string& aName, const std::string& aUrn )
{
    if( aUrn.empty() )
        return aName;

    // urn:adsk.eagle:library:<id>[/version]
    std::vector<std::string> tokens;
    size_t                   start = 0;

    for( size_t i = 0; i <= aUrn.size(); ++i )
    {
        if( i == aUrn.size() || aUrn[i] == ':' )
        {
            if( i > start )
                tokens.push_back( aUrn.substr( start, i - start ) );

            start = i + 1;
        }
    }

    if( tokens.size() < 4 )
        return aName;

    std::string id = tokens[3].substr( 0, tokens[3].find( '/' ) );
    return id.empty() ? aName : aName + "_" + id;
}

} // namespace eagle
} // namespace kp
