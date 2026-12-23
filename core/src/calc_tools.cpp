/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */

#include "calc_tools.h"

#include "i18n.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <stdexcept>

namespace kp
{

namespace
{

constexpr double PI = 3.14159265358979323846;
constexpr double MIL = 0.0254;            // mm
constexpr double COPPER = 1.72e-8;        // ohm m at 20 °C
constexpr double COPPER_ALPHA = 3.93e-3;  // per °C
constexpr double LIGHT = 299792458.0;     // m/s
constexpr double MU0 = 1.256637e-6;       // H/m

struct CalcError : std::runtime_error
{
    using std::runtime_error::runtime_error;
};


/// Digits without an exponent, no trailing zeros.
std::string digits( double aValue, int aDigits = 4 )
{
    if( aValue == 0 || !std::isfinite( aValue ) )
        return aValue == 0 ? "0" : "-";

    const int size = static_cast<int>( std::floor( std::log10( std::fabs( aValue ) ) ) );

    if( size < -7 || size > 9 )
    {
        char tiny[40];
        std::snprintf( tiny, sizeof tiny, "%.*g", aDigits, aValue );
        return tiny;
    }

    char text[64];
    std::snprintf( text, sizeof text, "%.*f", std::max( 0, aDigits - 1 - size ), aValue );
    std::string out = text;

    if( out.find( '.' ) != std::string::npos )
    {
        out.erase( out.find_last_not_of( '0' ) + 1 );

        if( out.back() == '.' )
            out.pop_back();
    }

    return out;
}


std::string withUnit( double aValue, const char* aUnit )
{
    return *aUnit ? digits( aValue ) + " " + aUnit : digits( aValue );
}


std::string percent( double aValue )
{
    char text[40];
    std::snprintf( text, sizeof text, "%+.2f %%", std::fabs( aValue ) < 0.005 ? 0.0 : aValue );
    return std::fabs( aValue ) < 0.005 ? "0 %" : text;
}

// ---- Fields of a running tool -------------------------------------------------------------

class Form
{
public:
    Form( const CalcTool& aTool, const std::vector<std::string>& aValues, ToolResult& aResult ) :
            m_tool( aTool ), m_values( aValues ), m_result( aResult )
    {
        m_result.used.assign( aTool.fields.size(), false );
    }

    const std::string& Text( const char* aKey )
    {
        const size_t k = use( aKey );
        return k < m_values.size() ? m_values[k] : ( m_start = m_tool.fields[k].value );
    }

    int Choice( const char* aKey )
    {
        const size_t k = use( aKey );
        const int    c = std::atoi( Text( aKey ).c_str() );
        return std::clamp( c, 0, static_cast<int>( m_tool.fields[k].choices.size() ) - 1 );
    }

    /// Any number.
    double Number( const char* aKey )
    {
        double v = 0;

        if( !ParseSiValue( Text( aKey ), v ) )
            throw CalcError( TrF( "{0}: not a number", { label( aKey ) } ) );

        return v;
    }

    double Positive( const char* aKey )
    {
        const double v = Number( aKey );

        if( !( v > 0 ) )
            throw CalcError( TrF( "{0} must be greater than 0", { label( aKey ) } ) );

        return v;
    }

    double NotNegative( const char* aKey )
    {
        const double v = Number( aKey );

        if( v < 0 )
            throw CalcError( TrF( "{0} must not be negative", { label( aKey ) } ) );

        return v;
    }

    void Add( const char* aLabel, const std::string& aText, double aNumber, int32_t aColor = -1 )
    {
        ToolRow row;
        row.label = Tr( aLabel );
        row.value = aText;
        row.number = aNumber;
        row.color = aColor;
        m_result.rows.push_back( std::move( row ) );
    }

    /// With an SI letter: ohms, volts ...
    void Si( const char* aLabel, double aNumber, const char* aUnit )
    {
        Add( aLabel, FormatSiValue( aNumber, aUnit ), aNumber );
    }

    /// In this very unit: mm, °C ...
    void Plain( const char* aLabel, double aNumber, const char* aUnit )
    {
        Add( aLabel, withUnit( aNumber, aUnit ), aNumber );
    }

    void Heading( const char* aLabel )
    {
        ToolRow row;
        row.kind = ToolRow::HEADING;
        row.label = Tr( aLabel );
        m_result.rows.push_back( std::move( row ) );
    }

    void Note( const std::string& aText )
    {
        ToolRow row;
        row.kind = ToolRow::NOTE;
        row.value = aText;
        m_result.rows.push_back( std::move( row ) );
    }

private:
    size_t use( const char* aKey )
    {
        for( size_t k = 0; k < m_tool.fields.size(); ++k )
        {
            if( !std::strcmp( m_tool.fields[k].key, aKey ) )
            {
                m_result.used[k] = true;
                return k;
            }
        }

        throw std::logic_error( aKey );
    }

    std::string label( const char* aKey ) { return Tr( m_tool.fields[use( aKey )].label ); }

    const CalcTool&                 m_tool;
    const std::vector<std::string>& m_values;
    ToolResult&                     m_result;
    std::string                     m_start;
};

// ---- E series (IEC 60063) -----------------------------------------------------------------

/// Values of a decade, 100 .. 999.
std::vector<int> seriesDecade( int aSeries )
{
    static const std::array<int, 24> E24 = { 100, 110, 120, 130, 150, 160, 180, 200, 220, 240, 270, 300,
                                             330, 360, 390, 430, 470, 510, 560, 620, 680, 750, 820, 910 };
    std::vector<int> out;

    if( aSeries <= 24 )
    {
        for( int k = 0; k < 24; k += 24 / aSeries )
            out.push_back( E24[k] );

        return out;
    }

    for( int k = 0; k < aSeries; ++k )
    {
        const int v = static_cast<int>( std::lround( 100.0 * std::pow( 10.0, static_cast<double>( k ) / aSeries ) ) );
        out.push_back( v == 919 ? 920 : v ); // the one value of the standard that is not the rounded power
    }

    return out;
}


/// aStep: -1 the next value below, 1 above, 0 the nearest one.
double seriesValue( int aSeries, double aValue, int aStep )
{
    const double decade = std::pow( 10.0, std::floor( std::log10( aValue ) + 1e-12 ) - 2 );
    double       below = 0, above = 0;

    std::vector<double> near;

    for( double d : { decade / 10, decade, decade * 10 } )
    {
        for( int v : seriesDecade( aSeries ) )
            near.push_back( v * d );
    }

    for( double v : near )
    {
        if( v <= aValue * ( 1 + 1e-9 ) )
            below = v;

        if( !above && v >= aValue * ( 1 - 1e-9 ) )
            above = v;
    }

    if( aStep )
        return aStep < 0 ? below : above;

    return aValue - below <= above - aValue ? below : above;
}


void checkWithSeries( Form& aForm, const std::function<double( double )>& aOutput, double aValue, const char* aUnit )
{
    for( auto [series, label] : { std::pair<int, const char*>( 24, N_( "Nearest in E24" ) ), { 96, N_( "Nearest in E96" ) } } )
    {
        const double v = seriesValue( series, aValue, 0 );
        const double out = aOutput( v );
        aForm.Add( label, FormatSiValue( v, "Ω" ) + " → " + FormatSiValue( out, aUnit ), v );
    }
}

// ---- Circuits -----------------------------------------------------------------------------

void regulator( Form& f )
{
    const bool   adjust = f.Choice( "type" ) == 0;
    const int    goal = f.Choice( "goal" );
    const double vMin = f.Positive( "vref_min" ), v = f.Positive( "vref" ), vMax = f.Positive( "vref_max" );
    const double iadj = adjust ? f.NotNegative( "iadj" ) * 1e-6 : 0;
    const double iadjMax = adjust ? f.NotNegative( "iadj_max" ) * 1e-6 : 0;
    const double tolerance = f.NotNegative( "tolerance" ) / 100;
    double       out = goal == 2 ? 0 : f.Positive( "vout" );
    double       r1 = goal == 0 ? 0 : f.Positive( "r1" );
    double       r2 = goal == 1 ? 0 : f.Positive( "r2" );

    if( vMin > v || v > vMax || iadj > ( adjust ? iadjMax : 0 ) )
        throw CalcError( Tr( "The lowest, typical and highest values are not in order" ) );

    if( tolerance >= 1 )
        throw CalcError( Tr( "The tolerance must be below 100 %" ) );

    if( goal != 2 && out <= v )
        throw CalcError( Tr( "The output voltage must be higher than the reference voltage" ) );

    const auto output = [&]( double aR1, double aR2, double aVref, double aIadj )
    { return adjust ? aVref * ( aR1 + aR2 ) / aR1 + aIadj * aR2 : aVref * ( aR1 + aR2 ) / aR2; };

    if( goal == 0 )
    {
        r1 = adjust ? v * r2 / ( out - v - r2 * iadj ) : ( out / v - 1 ) * r2;

        if( !( r1 > 0 ) || !std::isfinite( r1 ) )
            throw CalcError( Tr( "R2 is too large: the adjust pin current alone gives more than that" ) );

        f.Si( N_( "R1" ), r1, "Ω" );
        checkWithSeries( f, [&]( double r ) { return output( r, r2, v, iadj ); }, r1, "V" );
    }
    else if( goal == 1 )
    {
        r2 = adjust ? ( out - v ) / ( iadj + v / r1 ) : r1 / ( out / v - 1 );
        f.Si( N_( "R2" ), r2, "Ω" );
        checkWithSeries( f, [&]( double r ) { return output( r1, r, v, iadj ); }, r2, "V" );
    }

    const double lo = 1 - tolerance, hi = 1 + tolerance;
    out = output( r1, r2, v, iadj );
    f.Si( N_( "Output voltage" ), out, "V" );
    f.Si( N_( "Lowest" ), adjust ? output( r1 * hi, r2 * lo, vMin, iadj ) : output( r1 * lo, r2 * hi, vMin, 0 ), "V" );
    f.Si( N_( "Highest" ), adjust ? output( r1 * lo, r2 * hi, vMax, iadjMax ) : output( r1 * hi, r2 * lo, vMax, 0 ), "V" );
    f.Note( adjust ? "Vout = Vref · (R1 + R2) / R1 + Iadj · R2" : "Vout = Vref · (R1 + R2) / R2" );
}


void divider( Form& f )
{
    const int    goal = f.Choice( "goal" );
    const double in = f.Positive( "vin" );
    double       out = goal == 0 ? 0 : f.Positive( "vout" );
    double       r1 = goal == 1 ? 0 : f.Positive( "r1" );
    double       r2 = goal == 2 ? 0 : f.Positive( "r2" );

    if( goal != 0 && out >= in )
        throw CalcError( Tr( "The output voltage must be lower than the input voltage" ) );

    if( goal == 1 )
    {
        r1 = r2 * ( in / out - 1 );
        f.Si( N_( "R1" ), r1, "Ω" );
        checkWithSeries( f, [&]( double r ) { return in * r2 / ( r + r2 ); }, r1, "V" );
    }
    else if( goal == 2 )
    {
        r2 = r1 / ( in / out - 1 );
        f.Si( N_( "R2" ), r2, "Ω" );
        checkWithSeries( f, [&]( double r ) { return in * r / ( r1 + r ); }, r2, "V" );
    }

    out = in * r2 / ( r1 + r2 );
    const double i = in / ( r1 + r2 );
    f.Si( N_( "Output voltage" ), out, "V" );
    f.Si( N_( "Current" ), i, "A" );
    f.Si( N_( "Power in R1" ), i * i * r1, "W" );
    f.Si( N_( "Power in R2" ), i * i * r2, "W" );
    f.Si( N_( "Output resistance" ), r1 * r2 / ( r1 + r2 ), "Ω" );
}


void ledResistor( Form& f )
{
    const double supply = f.Positive( "supply" ), led = f.Positive( "forward" );
    const double count = std::max( 1.0, std::floor( f.Positive( "count" ) ) );
    const double i = f.Positive( "current" ) / 1000;
    const double rest = supply - count * led;

    if( rest <= 0 )
        throw CalcError( Tr( "The supply voltage is too low for the LEDs" ) );

    const double r = rest / i;
    const double chosen = seriesValue( 24, r, 1 );
    f.Si( N_( "Resistor" ), r, "Ω" );
    f.Si( N_( "Next higher in E24" ), chosen, "Ω" );
    f.Si( N_( "Current with it" ), rest / chosen, "A" );
    f.Si( N_( "Power in the resistor" ), rest * rest / chosen, "W" );
}


void rcFilter( Form& f )
{
    const int goal = f.Choice( "goal" );
    double    freq = goal == 0 ? 0 : f.Positive( "frequency" );
    double    r = goal == 1 ? 0 : f.Positive( "r" );
    double    c = goal == 2 ? 0 : f.Positive( "c" );

    if( goal == 1 )
    {
        r = 1 / ( 2 * PI * freq * c );
        f.Si( N_( "R" ), r, "Ω" );
        checkWithSeries( f, [&]( double v ) { return 1 / ( 2 * PI * v * c ); }, r, "Hz" );
    }
    else if( goal == 2 )
    {
        c = 1 / ( 2 * PI * freq * r );
        f.Si( N_( "C" ), c, "F" );
    }

    freq = 1 / ( 2 * PI * r * c );
    f.Si( N_( "Cutoff frequency (−3 dB)" ), freq, "Hz" );
    f.Si( N_( "Time constant" ), r * c, "s" );
    f.Si( N_( "Charged to 99 %" ), r * c * std::log( 100.0 ), "s" );
}


void attenuator( Form& f )
{
    const int    type = f.Choice( "type" );
    const double zOut = f.Positive( "zout" );
    const double zIn = type < 2 ? f.Positive( "zin" ) : zOut;
    const double db = type == 3 ? 6.0 : f.Positive( "attenuation" );

    if( type < 2 )
    {
        const double ratio = std::max( zIn, zOut ) / std::min( zIn, zOut );
        const double least = 10 * std::log10( 2 * ratio - 1 + 2 * std::sqrt( ratio * ( ratio - 1 ) ) );

        if( least > db + 1e-9 )
            throw CalcError( TrF( "Between these impedances the attenuation is at least {0} dB", { digits( least ) } ) );
    }

    const auto row = [&]( const char* aLabel, double aR )
    {
        if( aR > 1e12 || !std::isfinite( aR ) )
            f.Add( aLabel, Tr( "none" ), aR );
        else if( aR < 1e-9 )
            f.Add( aLabel, "0 Ω", 0 );
        else
            f.Add( aLabel, FormatSiValue( aR, "Ω" ) + "   (E96: " + FormatSiValue( seriesValue( 96, aR, 0 ), "Ω" ) + ")", aR );
    };

    if( type < 2 )
    {
        const double l = std::pow( 10, db / 10 ), a = ( l + 1 ) / ( l - 1 );

        if( type == 0 )
        {
            const double r2 = ( l - 1 ) / 2 * std::sqrt( zIn * zOut / l );
            const auto   shunt = [&]( double aZ ) { const double g = a / aZ - 1 / r2; return g > 1e-15 ? 1 / g : INFINITY; };
            row( N_( "R1 (input to ground)" ), shunt( zIn ) );
            row( N_( "R2 (input to output)" ), r2 );
            row( N_( "R3 (output to ground)" ), shunt( zOut ) );
        }
        else
        {
            const double r2 = 2 * std::sqrt( l * zIn * zOut ) / ( l - 1 );
            row( N_( "R1 (input to middle)" ), zIn * a - r2 );
            row( N_( "R2 (middle to ground)" ), r2 );
            row( N_( "R3 (middle to output)" ), zOut * a - r2 );
        }
    }
    else if( type == 2 )
    {
        const double l = std::pow( 10, db / 20 );
        row( N_( "R1 (input to output)" ), zOut * ( l - 1 ) );
        row( N_( "R2 (middle to ground)" ), zOut / ( l - 1 ) );
        row( N_( "Both resistors in series" ), zOut );
    }
    else
    {
        row( N_( "Each of the three resistors" ), zOut / 3 );
        f.Note( Tr( "Every output gets 6 dB less than the input." ) );
    }
}

// ---- Resistors ----------------------------------------------------------------------------

struct Pair
{
    double value;
    double a, b;
    bool   parallel;
};


std::string partName( double aValue )
{
    std::string text = FormatSiValue( aValue, "" );
    text.erase( std::remove( text.begin(), text.end(), ' ' ), text.end() );
    return text;
}


/// aTop: stands alone or in a sum, so a sum needs no brackets.
std::string pairName( const Pair& aPair, bool aTop )
{
    const std::string name = partName( aPair.a ) + ( aPair.parallel ? " || " : " + " ) + partName( aPair.b );
    return aTop ? name : "(" + name + ")";
}


double together( double a, double b, bool aParallel )
{
    return aParallel ? a * b / ( a + b ) : a + b;
}


void combinations( Form& f )
{
    static const int SERIES[] = { 1, 3, 6, 12, 24 };
    const double     want = f.Positive( "value" );
    const int        series = SERIES[f.Choice( "series" )];
    std::vector<double> excluded, parts;

    for( const char* key : { "exclude1", "exclude2" } )
    {
        double v = 0;

        if( ParseSiValue( f.Text( key ), v ) )
            excluded.push_back( v );
    }

    for( double decade = 0.1; decade < 1e5; decade *= 10 )
    {
        for( int v : seriesDecade( series ) )
            parts.push_back( v * decade );
    }

    parts.push_back( 1e6 );
    parts.erase( std::remove_if( parts.begin(), parts.end(),
                                 [&]( double p )
                                 {
                                     return std::any_of( excluded.begin(), excluded.end(),
                                                         [&]( double x ) { return std::fabs( x / p - 1 ) < 1e-6; } );
                                 } ),
                 parts.end() );

    if( parts.empty() )
        throw CalcError( Tr( "No resistor is left" ) );

    std::vector<Pair> pairs;
    pairs.reserve( parts.size() * parts.size() * 2 );

    for( size_t i = 0; i < parts.size(); ++i )
    {
        for( size_t k = i; k < parts.size(); ++k )
        {
            for( bool parallel : { false, true } )
                pairs.push_back( { together( parts[i], parts[k], parallel ), parts[i], parts[k], parallel } );
        }
    }

    std::stable_sort( pairs.begin(), pairs.end(), []( const Pair& a, const Pair& b ) { return a.value < b.value; } );

    double      best = 0, error = INFINITY;
    std::string name;

    const auto offer = [&]( double aValue, const std::function<std::string()>& aName )
    {
        const double e = std::fabs( aValue - want );

        if( std::isfinite( aValue ) && e < error - want * 1e-12 )
        {
            best = aValue;
            error = e;
            name = aName();
        }
    };

    /// The pairs on both sides of a value.
    const auto nearPairs = [&]( double aValue, const std::function<void( const Pair& )>& aUse )
    {
        const auto at = std::lower_bound( pairs.begin(), pairs.end(), aValue,
                                          []( const Pair& p, double v ) { return p.value < v; } );

        if( at != pairs.end() )
            aUse( *at );

        if( at != pairs.begin() )
            aUse( *( at - 1 ) );
    };

    /// What together with a part gives the wanted value; negative when nothing does.
    const auto partner = [&]( double aPart, bool aParallel )
    { return !aParallel ? want - aPart : aPart > want ? want * aPart / ( aPart - want ) : INFINITY; };

    double shown = INFINITY;

    /// More resistors only when they come closer.
    const auto show = [&]( const char* aLabel )
    {
        if( error < shown * ( 1 - 1e-6 ) - want * 1e-9 )
        {
            f.Add( aLabel, name + " = " + FormatSiValue( best, "Ω" ) + "   (" + percent( ( best / want - 1 ) * 100 ) + ")", best );
            shown = error;
        }

        error = INFINITY;
    };

    for( double p : parts )
        offer( p, [&] { return partName( p ); } );

    show( N_( "One resistor" ) );
    nearPairs( want, [&]( const Pair& p ) { offer( p.value, [&] { return pairName( p, true ); } ); } );
    show( N_( "Two resistors" ) );

    for( double r : parts )
    {
        for( bool parallel : { false, true } )
        {
            const double other = partner( r, parallel );

            if( !( other > 0 ) || !std::isfinite( other ) )
                continue;

            nearPairs( other,
                       [&]( const Pair& p )
                       {
                           offer( together( r, p.value, parallel ),
                                  [&] { return partName( r ) + ( parallel ? " || " : " + " ) + pairName( p, !parallel && !p.parallel ); } );
                       } );
        }
    }

    show( N_( "Three resistors" ) );

    for( const Pair& first : pairs )
    {
        for( bool parallel : { false, true } )
        {
            const double other = partner( first.value, parallel );

            if( !( other > 0 ) || !std::isfinite( other ) )
                continue;

            nearPairs( other,
                       [&]( const Pair& p )
                       {
                           offer( together( first.value, p.value, parallel ),
                                  [&]
                                  {
                                      return pairName( first, !parallel && !first.parallel ) + ( parallel ? " || " : " + " )
                                             + pairName( p, !parallel && !p.parallel );
                                  } );
                       } );
        }
    }

    // a resistor with (another one with a pair)
    for( double r1 : parts )
    {
        for( bool outer : { false, true } )
        {
            const double rest = partner( r1, outer );

            if( !( rest > 0 ) || !std::isfinite( rest ) )
                continue;

            for( double r2 : parts )
            {
                const bool   inner = !outer;
                const double other = !inner ? rest - r2 : r2 > rest ? rest * r2 / ( r2 - rest ) : INFINITY;

                if( !( other > 0 ) || !std::isfinite( other ) )
                    continue;

                nearPairs( other,
                           [&]( const Pair& p )
                           {
                               offer( together( r1, together( r2, p.value, inner ), outer ),
                                      [&]
                                      {
                                          return partName( r1 ) + ( outer ? " || (" : " + (" ) + partName( r2 )
                                                 + ( inner ? " || " : " + " ) + pairName( p, !inner && !p.parallel ) + ")";
                                      } );
                           } );
            }
        }
    }

    show( N_( "Four resistors" ) );
}


void seriesParallel( Form& f )
{
    std::string text = f.Text( "values" );
    double      sum = 0, conductance = 0;
    int         count = 0;

    std::replace( text.begin(), text.end(), ';', ' ' );
    std::replace( text.begin(), text.end(), '+', ' ' );

    for( size_t i = 0; i < text.size(); )
    {
        const size_t begin = text.find_first_not_of( " \t\n", i );

        if( begin == std::string::npos )
            break;

        const size_t      end = std::min( text.find_first_of( " \t\n", begin ), text.size() );
        const std::string word = text.substr( begin, end - begin );
        double            v = 0;

        if( !ParseSiValue( word, v ) || !( v > 0 ) )
            throw CalcError( TrF( "Not a value: {0}", { word } ) );

        sum += v;
        conductance += 1 / v;
        ++count;
        i = end;
    }

    if( !count )
        throw CalcError( Tr( "Write the values with a space between them" ) );

    f.Heading( N_( "Resistors or inductors" ) );
    f.Si( N_( "In series" ), sum, "" );
    f.Si( N_( "In parallel" ), 1 / conductance, "" );
    f.Heading( N_( "Capacitors" ) );
    f.Si( N_( "In series" ), 1 / conductance, "" );
    f.Si( N_( "In parallel" ), sum, "" );
}


void eSeries( Form& f )
{
    static const int SERIES[] = { 3, 6, 12, 24, 48, 96, 192 };
    static const char* const NAMES[] = { "E3", "E6", "E12", "E24", "E48", "E96", "E192" };
    const double want = f.Positive( "value" );
    const int    chosen = f.Choice( "series" );

    for( size_t k = 0; k < std::size( SERIES ); ++k )
    {
        const double v = seriesValue( SERIES[k], want, 0 );
        f.Add( NAMES[k], FormatSiValue( v, "" ) + "   (" + percent( ( v / want - 1 ) * 100 ) + ")", v );
    }

    f.Heading( N_( "In the chosen series" ) );
    f.Si( N_( "Next lower" ), seriesValue( SERIES[chosen], want, -1 ), "" );
    f.Si( N_( "Next higher" ), seriesValue( SERIES[chosen], want, 1 ), "" );

    std::string all;

    for( int v : seriesDecade( SERIES[chosen] ) )
    {
        char text[16];
        std::snprintf( text, sizeof text, SERIES[chosen] <= 24 ? "%.1f" : "%.2f", v / 100.0 );
        all += ( all.empty() ? "" : "  " ) + std::string( text );
    }

    f.Note( all );
}


struct Band
{
    const char* name;
    int32_t     color;
    double      multiplier;
    double      tolerance; ///< %, 0 = none
    double      drift;     ///< ppm/K, 0 = none
};

/// IEC 60062
const Band BANDS[] = {
    { N_( "Black" ), 0x000000, 1, 0, 250 },        { N_( "Brown" ), 0x7B4A21, 1e1, 1, 100 },
    { N_( "Red" ), 0xD32F2F, 1e2, 2, 50 },         { N_( "Orange" ), 0xF57C00, 1e3, 0.05, 15 },
    { N_( "Yellow" ), 0xFDD835, 1e4, 0.02, 25 },   { N_( "Green" ), 0x388E3C, 1e5, 0.5, 20 },
    { N_( "Blue" ), 0x1976D2, 1e6, 0.25, 10 },     { N_( "Violet" ), 0x7B1FA2, 1e7, 0.1, 5 },
    { N_( "Grey" ), 0x9E9E9E, 1e8, 0.01, 1 },      { N_( "White" ), 0xFFFFFF, 1e9, 0, 0 },
    { N_( "Gold" ), 0xC9A227, 1e-1, 5, 0 },        { N_( "Silver" ), 0xC0C0C0, 1e-2, 10, 0 }
};

/// Bands a tolerance or temperature choice stands for.
const int TOLERANCE_BANDS[] = { 1, 2, 10, 11, 5, 6, 7, 3, 4, 8 };
const int DRIFT_BANDS[] = { 0, 1, 2, 4, 5, 3, 6, 7, 8 };


void colorCode( Form& f )
{
    const bool toColors = f.Choice( "goal" ) == 1;
    const int  bands = 4 + f.Choice( "bands" );
    const int  digitCount = bands == 4 ? 2 : 3;
    int        digit[3] = {}, multiplier = 0;

    if( toColors )
    {
        const double want = f.Positive( "value" );
        const double scale = digitCount == 2 ? 10 : 100;
        int          exponent = static_cast<int>( std::floor( std::log10( want ) + 1e-12 ) );
        long         number = std::lround( want / std::pow( 10.0, exponent ) * scale );

        if( number >= scale * 10 )
        {
            number /= 10;
            ++exponent;
        }

        const int power = exponent - ( digitCount - 1 );

        if( power < -2 || power > 9 )
            throw CalcError( Tr( "There are no colours for this value" ) );

        for( int k = digitCount - 1; k >= 0; --k, number /= 10 )
            digit[k] = static_cast<int>( number % 10 );

        multiplier = power >= 0 ? power : power == -1 ? 10 : 11;
    }
    else
    {
        static const char* const KEYS[] = { "digit1", "digit2", "digit3" };

        for( int k = 0; k < digitCount; ++k )
            digit[k] = f.Choice( KEYS[k] );

        multiplier = f.Choice( "multiplier" );
    }

    const int tolerance = TOLERANCE_BANDS[f.Choice( "tolerance" )];
    const int drift = bands == 6 ? DRIFT_BANDS[f.Choice( "drift" )] : -1;
    double    value = 0;

    for( int k = 0; k < digitCount; ++k )
        value = value * 10 + digit[k];

    value *= BANDS[multiplier].multiplier;
    f.Si( N_( "Resistance" ), value, "Ω" );
    f.Add( N_( "Tolerance" ), "± " + digits( BANDS[tolerance].tolerance ) + " %", BANDS[tolerance].tolerance );
    f.Si( N_( "Lowest" ), value * ( 1 - BANDS[tolerance].tolerance / 100 ), "Ω" );
    f.Si( N_( "Highest" ), value * ( 1 + BANDS[tolerance].tolerance / 100 ), "Ω" );

    if( drift >= 0 )
        f.Plain( N_( "Temperature drift" ), BANDS[drift].drift, "ppm/K" );

    f.Heading( N_( "Colours" ) );

    const auto band = [&]( const char* aLabel, int aBand ) { f.Add( aLabel, Tr( BANDS[aBand].name ), aBand, BANDS[aBand].color ); };

    static const char* const DIGITS[] = { N_( "First digit" ), N_( "Second digit" ), N_( "Third digit" ) };

    for( int k = 0; k < digitCount; ++k )
        band( DIGITS[k], digit[k] );

    band( N_( "Multiplier" ), multiplier );
    band( N_( "Tolerance" ), tolerance );

    if( drift >= 0 )
        band( N_( "Temperature drift" ), drift );
}

// ---- Board ----------------------------------------------------------------------------------

constexpr double IPC_OUTER = 0.048, IPC_INNER = 0.024, IPC_RISE = 0.44, IPC_AREA = 0.725;

/// IPC-2221; the area in mm².
double ipcCurrent( double aK, double aRise, double aArea )
{
    return aK * std::pow( aRise, IPC_RISE ) * std::pow( aArea / ( MIL * MIL ), IPC_AREA );
}


double ipcArea( double aK, double aRise, double aCurrent )
{
    return std::pow( aCurrent / ( aK * std::pow( aRise, IPC_RISE ) ), 1 / IPC_AREA ) * MIL * MIL;
}


void trackWidth( Form& f )
{
    const bool   fromWidth = f.Choice( "goal" ) == 1;
    const double thickness = f.Positive( "thickness" ) / 1000;
    const double rise = f.Positive( "rise" );
    const double length = f.Positive( "length" );
    const double given = fromWidth ? f.Positive( "width" ) : f.Positive( "current" );
    bool         outside = rise > 100;

    for( auto [heading, k] : { std::pair<const char*, double>( N_( "Outer layer" ), IPC_OUTER ), { N_( "Inner layer" ), IPC_INNER } } )
    {
        const double area = fromWidth ? given * thickness : ipcArea( k, rise, given );
        const double current = fromWidth ? ipcCurrent( k, rise, area ) : given;
        const double width = area / thickness;
        const double r = COPPER * length / area * 1000; // ohm m, mm, mm² -> ohm
        f.Heading( heading );

        if( fromWidth )
            f.Si( N_( "Highest current" ), current, "A" );
        else
            f.Plain( N_( "Width" ), width, "mm" );

        f.Plain( N_( "Cross-section" ), area, "mm²" );
        f.Si( N_( "Resistance" ), r, "Ω" );
        f.Si( N_( "Voltage drop" ), r * current, "V" );
        f.Si( N_( "Power loss" ), r * current * current, "W" );
        outside |= width > 400 * MIL || current > ( k == IPC_OUTER ? 35 : 17.5 );
    }

    if( outside )
        f.Note( Tr( "Outside the range the formula was made for (35 A outside, 17.5 A inside, 100 °C, 10 mm)." ) );
}


void viaSize( Form& f )
{
    const double hole = f.Positive( "hole" ), plating = f.Positive( "plating" ) / 1000;
    const double length = f.Positive( "length" ), pad = f.Positive( "pad" ), clearance = f.Positive( "clearance" );
    const double z0 = f.Positive( "impedance" ), current = f.Positive( "current" ), rise = f.Positive( "rise" );
    const double er = f.Positive( "er" ), riseTime = f.Positive( "rise_time" );
    const double area = PI * ( hole + plating ) * plating; // mm²
    const double r = COPPER * length / area * 1000;

    f.Si( N_( "Resistance" ), r, "Ω" );
    f.Si( N_( "Voltage drop" ), r * current, "V" );
    f.Si( N_( "Power loss" ), r * current * current, "W" );
    f.Si( N_( "Highest current" ), ipcCurrent( IPC_OUTER, rise, area ), "A" );
    f.Plain( N_( "Thermal resistance" ), 2.49e-3 * length / area * 1000, "°C/W" );

    if( clearance > pad )
    {
        const double pf = 55.51 * er * length / 1000 * pad / ( clearance - pad );
        f.Si( N_( "Capacitance" ), pf * 1e-12, "F" );
        f.Si( N_( "Added to the rise time" ), 2.2 * pf * 1e-12 * z0 / 2, "s" );
    }
    else
    {
        f.Note( Tr( "The hole in the plane is not larger than the pad: no capacitance." ) );
    }

    const double nh = 200 * length / 1000 * ( std::log( 4 * length / hole ) + 1 );
    f.Si( N_( "Inductance" ), nh * 1e-9, "H" );
    f.Si( N_( "Reactance" ), PI * nh / riseTime, "Ω" );
}


void spacing( Form& f )
{
    static const char* const COLUMNS[] = {
        N_( "B1: inner layers" ),
        N_( "B2: outer layers, bare, up to 3050 m" ),
        N_( "B3: outer layers, bare, above 3050 m" ),
        N_( "B4: outer layers, solder mask" ),
        N_( "A5: outer layers, coated after assembly" ),
        N_( "A6: pins and pads, bare" ),
        N_( "A7: pins and pads, coated after assembly" )
    };
    struct Row { double volts; double mm[7]; };
    static const Row TABLE[] = {
        { 15, { 0.05, 0.1, 0.1, 0.05, 0.13, 0.13, 0.13 } },  { 30, { 0.05, 0.1, 0.1, 0.05, 0.13, 0.25, 0.13 } },
        { 50, { 0.1, 0.6, 0.6, 0.13, 0.13, 0.4, 0.13 } },    { 100, { 0.1, 0.6, 1.5, 0.13, 0.13, 0.5, 0.13 } },
        { 150, { 0.2, 0.6, 3.2, 0.4, 0.4, 0.8, 0.4 } },      { 170, { 0.2, 1.25, 3.2, 0.4, 0.4, 0.8, 0.4 } },
        { 250, { 0.2, 1.25, 6.4, 0.4, 0.4, 0.8, 0.4 } },     { 300, { 0.2, 1.25, 12.5, 0.4, 0.4, 0.8, 0.8 } },
        { 500, { 0.25, 2.5, 12.5, 0.8, 0.8, 1.5, 0.8 } }
    };
    static const double PER_VOLT[7] = { 0.0025, 0.005, 0.025, 0.00305, 0.00305, 0.00305, 0.00305 };
    const double volts = f.NotNegative( "voltage" );
    const Row*   row = std::find_if( std::begin( TABLE ), std::end( TABLE ) - 1, [&]( const Row& r ) { return volts <= r.volts; } );

    for( int k = 0; k < 7; ++k )
        f.Plain( COLUMNS[k], row->mm[k] + PER_VOLT[k] * std::max( 0.0, volts - 500 ), "mm" );
}


void boardClass( Form& f )
{
    struct Class { double line, clearance, via, pad, bare; };
    static const Class CLASSES[] = { { 0.8, 0.68, 0, 1.19, 1.57 },  { 0.5, 0.5, 0, 0.78, 1.13 }, { 0.31, 0.31, 0.45, 0.6, 0.9 },
                                     { 0.21, 0.21, 0.34, 0.49, 0 }, { 0.15, 0.15, 0.24, 0.39, 0 }, { 0.12, 0.12, 0.2, 0.35, 0 } };
    const Class&       c = CLASSES[f.Choice( "class" )];
    const auto         row = [&]( const char* aLabel, double aMm )
    { f.Add( aLabel, aMm > 0 ? withUnit( aMm, "mm" ) : std::string( Tr( "none" ) ), aMm ); };

    row( N_( "Narrowest track" ), c.line );
    row( N_( "Smallest clearance" ), c.clearance );
    row( N_( "Via: pad minus hole" ), c.via );
    row( N_( "Plated pad: pad minus hole" ), c.pad );
    row( N_( "Pad without plating: pad minus hole" ), c.bare );
}


void galvanic( Form& f )
{
    struct Metal { const char* name; double volts; };
    static const Metal METALS[] = {
        { "Rh", -0.60 }, { "Pt", -0.57 }, { "Pd", -0.50 }, { "Au", -0.44 }, { "X2CrNiMo17-12-2 (316L)", -0.35 }, { "Inconel", -0.35 },
        { "In", -0.34 }, { "Ti", -0.32 }, { "X8CrNiS18-9", -0.32 }, { "Ag", -0.22 }, { "Hg", -0.22 }, { "ENEPIG (Ni/Pd/Au)", -0.18 },
        { "ENIG (Ni/Au)", -0.15 }, { "Ni", -0.14 }, { "C", -0.10 }, { "Cu", 0 }, { "CuAl10", 0.03 }, { "CuZn39Pb", 0.08 },
        { "CuBe2", 0.15 }, { "SAC305", 0.15 }, { "CuSnP", 0.15 }, { "CuSn12", 0.20 }, { "Sn/Ni", 0.21 }, { "Sn63Pb37", 0.21 },
        { "Sn60Pb40", 0.22 }, { "Sn", 0.23 }, { "Pb", 0.27 }, { "AlCu4Mg", 0.37 }, { "Fe-C-Si", 0.38 }, { "Fe-C", 0.43 },
        { "Al (Cr)", 0.50 }, { "Al", 0.52 }, { "Cd", 0.53 }, { "Fe", 0.535 }, { "Cr", 0.63 }, { "Zn", 0.83 }, { "Fe-Zn", 0.83 },
        { "Mn", 0.90 }, { "Mg", 1.38 }
    };
    const Metal& a = METALS[f.Choice( "metal1" )];
    const Metal& b = METALS[f.Choice( "metal2" )];
    const double limit = f.NotNegative( "limit" );
    const double mv = std::round( std::fabs( a.volts - b.volts ) * 1000 );

    f.Plain( N_( "Difference" ), mv, "mV" );

    if( mv > 0 )
        f.Add( N_( "Corrodes first" ), a.volts > b.volts ? a.name : b.name, 0 );

    f.Note( mv > limit ? Tr( "Above the limit: keep moisture away or put another metal between them." )
                       : Tr( "Within the limit." ) );
}

// ---- Wires and waves ------------------------------------------------------------------------

/// KiCad 10's way: heating to the melting point and melting, no heat leaves the copper.
void fusing( Form& f )
{
    constexpr double HEAT = 385, LATENT = 205350, DENSITY = 8940, MELTS = 1084, SIGMA = 5.67e-8, EMISSIVITY = 0.5;
    const int        goal = f.Choice( "goal" );
    const double     ambient = f.Number( "ambient" );
    double           width = goal == 1 ? 0 : f.Positive( "width" ) / 1000;
    double           thickness = goal == 2 ? 0 : f.Positive( "thickness" ) / 1e6;
    double           current = goal == 0 ? 0 : f.Positive( "current" );
    double           time = goal == 3 ? 0 : f.Positive( "time" );

    if( ambient >= MELTS || ambient <= -273.15 )
        throw CalcError( Tr( "The ambient temperature is not possible" ) );

    const auto   rho = []( double aCelsius ) { return COPPER * ( 1 + COPPER_ALPHA * ( aCelsius + 273.15 - 293 ) ); };
    const double k = DENSITY * ( HEAT * ( MELTS - ambient ) + LATENT ) / ( ( rho( MELTS ) + rho( ambient ) ) / 2 );

    if( goal == 0 )
        f.Si( N_( "Fusing current" ), current = width * thickness * std::sqrt( k / time ), "A" );
    else if( goal == 1 )
        f.Plain( N_( "Width" ), ( width = current / std::sqrt( k / time ) / thickness ) * 1000, "mm" );
    else if( goal == 2 )
        f.Plain( N_( "Thickness" ), ( thickness = current / std::sqrt( k / time ) / width ) * 1e6, "µm" );
    else
        f.Si( N_( "Time" ), time = k * std::pow( width * thickness / current, 2 ), "s" );

    f.Plain( N_( "Cross-section" ), width * thickness * 1e6, "mm²" );

    const double radius = std::sqrt( width * thickness / PI );
    const double cooling = HEAT * DENSITY * radius / ( EMISSIVITY * SIGMA * 0.5 * std::pow( MELTS + 273.15 + 293, 3 ) * 2 );

    if( 2 * time >= cooling )
        f.Note( Tr( "The time is long: heat leaves the copper, so the real current is higher." ) );
}


void cable( Form& f )
{
    static const double RADIUS[] = { // AWG 0000 .. 30, mm
        5.842, 5.20192, 4.63296, 4.12623, 3.67411, 3.27152, 2.91338, 2.59461, 2.31013, 2.0574, 1.83261, 1.63195,
        1.45288, 1.29413, 1.15189, 1.02616, 0.9144, 0.81407, 0.72517, 0.64516, 0.57531, 0.51181, 0.45593, 0.4046,
        0.36195, 0.32258, 0.28702, 0.25527, 0.22773, 0.20193, 0.18034, 0.16002, 0.14351, 0.127
    };
    const size_t size = static_cast<size_t>( f.Choice( "size" ) );
    const double d = size < std::size( RADIUS ) ? 2 * RADIUS[size] : f.Positive( "diameter" );
    const double length = f.Positive( "length" ), current = f.NotNegative( "current" );
    const double temperature = f.Number( "temperature" ), density = f.Positive( "density" );
    const double area = PI * d * d / 4; // mm²
    const double rho = COPPER * ( 1 + COPPER_ALPHA * ( temperature - 20 ) );

    if( rho <= 0 )
        throw CalcError( Tr( "The ambient temperature is not possible" ) );

    const double perMetre = rho / ( area * 1e-6 );
    f.Plain( N_( "Diameter" ), d, "mm" );
    f.Plain( N_( "Cross-section" ), area, "mm²" );
    f.Si( N_( "Highest current" ), area * density, "A" );
    f.Si( N_( "Resistance per metre" ), perMetre, "Ω" );
    f.Si( N_( "Resistance" ), perMetre * length, "Ω" );
    f.Si( N_( "Voltage drop" ), perMetre * length * current, "V" );
    f.Si( N_( "Power loss" ), perMetre * length * current * current, "W" );
    f.Si( N_( "Full cross-section up to" ), rho / ( PI * d * d / 4 * 1e-6 * MU0 ), "Hz" );
}


void wavelength( Form& f )
{
    const double freq = f.Positive( "frequency" ) * 1e6;
    const double er = f.Positive( "er" ), mur = f.Positive( "mur" );

    if( er < 1 || mur < 1 )
        throw CalcError( Tr( "The relative permittivity and permeability are 1 or more" ) );

    const double speed = LIGHT / std::sqrt( er * mur );
    f.Si( N_( "Wavelength in vacuum" ), LIGHT / freq, "m" );
    f.Si( N_( "Wavelength in the material" ), speed / freq, "m" );
    f.Si( N_( "Quarter of it" ), speed / freq / 4, "m" );
    f.Si( N_( "Period" ), 1 / freq, "s" );
    f.Add( N_( "Speed" ), digits( speed / 1e6 ) + " · 10⁶ m/s", speed );
}

// ---- The list -------------------------------------------------------------------------------

struct Entry
{
    CalcTool tool;
    void ( *run )( Form& );
};


const std::vector<Entry>& entries()
{
    using F = ToolField;
    static const std::vector<const char*> R1R2V = { N_( "R1" ), N_( "R2" ), N_( "Output voltage" ) };
    static const std::vector<const char*> DIGIT = { N_( "Black" ), N_( "Brown" ), N_( "Red" ), N_( "Orange" ), N_( "Yellow" ),
                                                    N_( "Green" ), N_( "Blue" ), N_( "Violet" ), N_( "Grey" ), N_( "White" ) };
    static const std::vector<const char*> MULTIPLIER = [] { auto m = DIGIT; m.push_back( N_( "Gold" ) ); m.push_back( N_( "Silver" ) ); return m; }();
    static const std::vector<const char*> AWG = {
        "AWG 0000", "AWG 000", "AWG 00", "AWG 0", "AWG 1", "AWG 2", "AWG 3", "AWG 4", "AWG 5", "AWG 6", "AWG 7", "AWG 8", "AWG 9",
        "AWG 10", "AWG 11", "AWG 12", "AWG 13", "AWG 14", "AWG 15", "AWG 16", "AWG 17", "AWG 18", "AWG 19", "AWG 20", "AWG 21",
        "AWG 22", "AWG 23", "AWG 24", "AWG 25", "AWG 26", "AWG 27", "AWG 28", "AWG 29", "AWG 30", N_( "Own diameter" )
    };
    static const std::vector<const char*> METAL = {
        "Rh", "Pt", "Pd", "Au", "X2CrNiMo17-12-2 (316L)", "Inconel", "In", "Ti", "X8CrNiS18-9", "Ag", "Hg", "ENEPIG (Ni/Pd/Au)",
        "ENIG (Ni/Au)", "Ni", "C", "Cu", "CuAl10", "CuZn39Pb", "CuBe2", "SAC305", "CuSnP", "CuSn12", "Sn/Ni", "Sn63Pb37", "Sn60Pb40",
        "Sn", "Pb", "AlCu4Mg", "Fe-C-Si", "Fe-C", "Al (Cr)", "Al", "Cd", "Fe", "Cr", "Zn", "Fe-Zn", "Mn", "Mg"
    };

    static const std::vector<Entry> ENTRIES = {
        { { "track", N_( "Track width" ), N_( "IPC-2221, one track alone in still air. A first value, not a guarantee." ),
            { { "goal", N_( "Calculate" ), "", "0", F::CHOICE, { N_( "Width from current" ), N_( "Current from width" ) } },
              { "current", N_( "Current" ), "A", "1" },
              { "width", N_( "Width" ), "mm", "0.3" },
              { "thickness", N_( "Copper thickness" ), "µm", "35" },
              { "rise", N_( "Temperature rise" ), "°C", "10" },
              { "length", N_( "Length" ), "mm", "20" } } },
          trackWidth },
        { { "via", N_( "Via" ), N_( "Copper plating alone, the hole not filled." ),
            { { "hole", N_( "Hole" ), "mm", "0.4" },
              { "plating", N_( "Plating thickness" ), "µm", "35" },
              { "length", N_( "Length" ), "mm", "1.6" },
              { "pad", N_( "Pad diameter" ), "mm", "0.6" },
              { "clearance", N_( "Hole in the plane" ), "mm", "1" },
              { "current", N_( "Current" ), "A", "1" },
              { "rise", N_( "Temperature rise" ), "°C", "10" },
              { "impedance", N_( "Impedance" ), "Ω", "50" },
              { "er", N_( "Dielectric constant" ), "", "4.5" },
              { "rise_time", N_( "Rise time" ), "ns", "1" } } },
          viaSize },
        { { "spacing", N_( "Electrical spacing" ), N_( "IPC-2221A. Safety standards for the product may ask for more." ),
            { { "voltage", N_( "Voltage (DC or AC peak)" ), "V", "230" } } },
          spacing },
        { { "regulator", N_( "Voltage regulator" ), N_( "R1: output to the adjust or feedback pin. R2: that pin to ground." ),
            { { "type", N_( "Regulator" ), "", "0", F::CHOICE, { N_( "Adjust pin (LM317)" ), N_( "Feedback pin" ) } },
              { "goal", N_( "Calculate" ), "", "1", F::CHOICE, R1R2V },
              { "vout", N_( "Output voltage" ), "V", "5" },
              { "r1", N_( "R1" ), "Ω", "240", F::VALUE },
              { "r2", N_( "R2" ), "Ω", "720", F::VALUE },
              { "vref_min", N_( "Reference, lowest" ), "V", "1.2" },
              { "vref", N_( "Reference, typical" ), "V", "1.25" },
              { "vref_max", N_( "Reference, highest" ), "V", "1.3" },
              { "iadj", N_( "Adjust pin current, typical" ), "µA", "50" },
              { "iadj_max", N_( "Adjust pin current, highest" ), "µA", "100" },
              { "tolerance", N_( "Resistor tolerance" ), "%", "1" } } },
          regulator },
        { { "divider", N_( "Voltage divider" ), N_( "R1: input to output. R2: output to ground. Nothing else draws current." ),
            { { "goal", N_( "Calculate" ), "", "0", F::CHOICE, { N_( "Output voltage" ), N_( "R1" ), N_( "R2" ) } },
              { "vin", N_( "Input voltage" ), "V", "12" },
              { "vout", N_( "Output voltage" ), "V", "3.3" },
              { "r1", N_( "R1" ), "Ω", "10k", F::VALUE },
              { "r2", N_( "R2" ), "Ω", "3k3", F::VALUE } } },
          divider },
        { { "led", N_( "LED resistor" ), N_( "The LEDs are in series with the resistor." ),
            { { "supply", N_( "Supply voltage" ), "V", "5" },
              { "forward", N_( "Voltage of an LED" ), "V", "2" },
              { "current", N_( "Current" ), "mA", "10" },
              { "count", N_( "LEDs in series" ), "", "1" } } },
          ledResistor },
        { { "rc", N_( "RC filter" ), N_( "One resistor and one capacitor, as low-pass or high-pass." ),
            { { "goal", N_( "Calculate" ), "", "0", F::CHOICE, { N_( "Frequency" ), N_( "R" ), N_( "C" ) } },
              { "frequency", N_( "Frequency" ), "Hz", "1k", F::VALUE },
              { "r", N_( "R" ), "Ω", "10k", F::VALUE },
              { "c", N_( "C" ), "F", "100n", F::VALUE } } },
          rcFilter },
        { { "combine", N_( "Make a resistor value" ), N_( "From 10 Ω to 1 MΩ. +: in series, ||: in parallel." ),
            { { "value", N_( "Resistance" ), "Ω", "5k", F::VALUE },
              { "series", N_( "Series" ), "", "2", F::CHOICE, { "E1", "E3", "E6", "E12", "E24" } },
              { "exclude1", N_( "Not this one" ), "Ω", "", F::VALUE },
              { "exclude2", N_( "Nor this one" ), "Ω", "", F::VALUE } } },
          combinations },
        { { "sum", N_( "Series and parallel" ), N_( "Write the values with a space between them" ),
            { { "values", N_( "Values" ), "", "10k 22k 4k7", F::TEXT } } },
          seriesParallel },
        { { "eseries", N_( "Standard values (E series)" ), N_( "IEC 60063, for resistors, capacitors and inductors." ),
            { { "value", N_( "Value" ), "", "5k", F::VALUE },
              { "series", N_( "Series" ), "", "3", F::CHOICE, { "E3", "E6", "E12", "E24", "E48", "E96", "E192" } } } },
          eSeries },
        { { "colors", N_( "Resistor colours" ), N_( "IEC 60062. The last colour stands a little apart from the others." ),
            { { "goal", N_( "Calculate" ), "", "0", F::CHOICE, { N_( "Value from colours" ), N_( "Colours from value" ) } },
              { "bands", N_( "Bands" ), "", "0", F::CHOICE, { "4", "5", "6" } },
              { "value", N_( "Resistance" ), "Ω", "4k7", F::VALUE },
              { "digit1", N_( "First digit" ), "", "4", F::CHOICE, DIGIT },
              { "digit2", N_( "Second digit" ), "", "7", F::CHOICE, DIGIT },
              { "digit3", N_( "Third digit" ), "", "0", F::CHOICE, DIGIT },
              { "multiplier", N_( "Multiplier" ), "", "2", F::CHOICE, MULTIPLIER },
              { "tolerance", N_( "Tolerance" ), "", "2", F::CHOICE,
                { N_( "Brown" ), N_( "Red" ), N_( "Gold" ), N_( "Silver" ), N_( "Green" ), N_( "Blue" ), N_( "Violet" ),
                  N_( "Orange" ), N_( "Yellow" ), N_( "Grey" ) } },
              { "drift", N_( "Temperature drift" ), "", "1", F::CHOICE,
                { N_( "Black" ), N_( "Brown" ), N_( "Red" ), N_( "Yellow" ), N_( "Green" ), N_( "Orange" ), N_( "Blue" ),
                  N_( "Violet" ), N_( "Grey" ) } } } },
          colorCode },
        { { "attenuator", N_( "Attenuator" ), N_( "Matched on both sides." ),
            { { "type", N_( "Shape" ), "", "0", F::CHOICE, { N_( "Pi" ), N_( "Tee" ), N_( "Bridged tee" ), N_( "Splitter" ) } },
              { "attenuation", N_( "Attenuation" ), "dB", "6" },
              { "zin", N_( "Input impedance" ), "Ω", "50" },
              { "zout", N_( "Output impedance" ), "Ω", "50" } } },
          attenuator },
        { { "wavelength", N_( "Wavelength" ), N_( "In a material that fills all the space around." ),
            { { "frequency", N_( "Frequency" ), "MHz", "1000" },
              { "er", N_( "Dielectric constant" ), "", "4.5" },
              { "mur", N_( "Relative permeability" ), "", "1" } } },
          wavelength },
        { { "cable", N_( "Cable size" ), N_( "One round copper wire; a supply has two of them." ),
            { { "size", N_( "Size" ), "", "23", F::CHOICE, AWG },
              { "diameter", N_( "Diameter" ), "mm", "1" },
              { "length", N_( "Length" ), "m", "1" },
              { "current", N_( "Current" ), "A", "1" },
              { "temperature", N_( "Wire temperature" ), "°C", "20" },
              { "density", N_( "Current density" ), "A/mm²", "3" } } },
          cable },
        { { "fusing", N_( "Fusing current" ), N_( "Short pulses: all the heat stays in the copper until it melts." ),
            { { "goal", N_( "Calculate" ), "", "0", F::CHOICE, { N_( "Current" ), N_( "Width" ), N_( "Thickness" ), N_( "Time" ) } },
              { "width", N_( "Width" ), "mm", "0.1" },
              { "thickness", N_( "Copper thickness" ), "µm", "35" },
              { "current", N_( "Current" ), "A", "10" },
              { "time", N_( "Time" ), "s", "0.01" },
              { "ambient", N_( "Ambient temperature" ), "°C", "25" } } },
          fusing },
        { { "classes", N_( "Board classes" ), N_( "What a board maker has to be able to do; class 6 is the finest." ),
            { { "class", N_( "Class" ), "", "2", F::CHOICE, { "1", "2", "3", "4", "5", "6" } } } },
          boardClass },
        { { "galvanic", N_( "Galvanic corrosion" ), N_( "Two metals that touch in moist air." ),
            { { "metal1", N_( "First metal" ), "", "15", F::CHOICE, METAL },
              { "metal2", N_( "Second metal" ), "", "25", F::CHOICE, METAL },
              { "limit", N_( "Limit" ), "mV", "300" } } },
          galvanic }
    };
    return ENTRIES;
}

} // namespace


bool ParseSiValue( const std::string& aInput, double& aValue )
{
    // a unit at the end changes nothing
    std::string text = aInput.substr( 0, aInput.find_last_not_of( " \t" ) + 1 );

    for( const char* unit : { "Hz", "ohm", "\xCE\xA9", "\xE2\x84\xA6", "F", "H", "V", "A", "W", "s" } )
    {
        const size_t n = std::strlen( unit );

        if( text.size() > n && !text.compare( text.size() - n, n, unit ) )
        {
            text.erase( text.size() - n );
            break;
        }
    }

    std::string number;
    double      scale = 1;
    bool        letter = false, point = false, digit = false;

    static const std::pair<const char*, double> LETTERS[] = {
        { "\xC2\xB5", 1e-6 }, { "\xCE\xBC", 1e-6 }, { "p", 1e-12 }, { "n", 1e-9 }, { "u", 1e-6 }, { "m", 1e-3 }, { "R", 1 },
        { "r", 1 },           { "k", 1e3 },         { "K", 1e3 },   { "M", 1e6 },  { "G", 1e9 }
    };

    for( size_t i = 0; i < text.size(); )
    {
        const char c = text[i];

        if( c == ' ' || c == '\t' )
        {
            ++i;
            continue;
        }

        if( c >= '0' && c <= '9' )
        {
            number += c;
            digit = true;
            ++i;
            continue;
        }

        if( ( c == '-' || c == '+' ) && number.empty() && !letter )
        {
            number += c;
            ++i;
            continue;
        }

        if( ( c == '.' || c == ',' ) && !point )
        {
            number += '.';
            point = true;
            ++i;
            continue;
        }

        if( ( c == 'e' || c == 'E' ) && digit && !letter )
        {
            char*        end = nullptr;
            const double exponent = std::strtod( text.c_str() + i + 1, &end );

            if( end == text.c_str() + i + 1 || exponent != std::floor( exponent ) || std::fabs( exponent ) > 30 )
                return false;

            scale *= std::pow( 10.0, exponent );
            i = end - text.c_str();
            letter = true;
            continue;
        }

        const auto* found = std::find_if( std::begin( LETTERS ), std::end( LETTERS ), [&]( const auto& l )
                                          { return !text.compare( i, std::strlen( l.first ), l.first ); } );

        if( found == std::end( LETTERS ) || letter )
            return false;

        scale *= found->second;
        letter = true;
        i += std::strlen( found->first );

        // 4k7: the letter stands for the point
        if( !point && digit && i < text.size() && text[i] >= '0' && text[i] <= '9' )
        {
            number += '.';
            point = true;
        }
    }

    if( !digit )
        return false;

    aValue = std::strtod( number.c_str(), nullptr ) * scale;
    return std::isfinite( aValue );
}


std::string FormatSiValue( double aValue, const char* aUnit )
{
    static const char* const LETTERS[] = { "p", "n", "µ", "m", "", "k", "M", "G", "T" };
    int                      at = 4;
    double                   v = aValue;

    if( v == 0 || !std::isfinite( v ) )
        return withUnit( v, aUnit );

    // four digits first, so that 999.99 becomes 1 k
    const double size = std::floor( std::log10( std::fabs( v ) ) );
    const double unit = std::pow( 10.0, size - 3 );
    v = std::round( v / unit ) * unit;

    while( std::fabs( v ) >= 1000 * ( 1 - 1e-9 ) && at < 8 )
    {
        v /= 1000;
        ++at;
    }

    while( std::fabs( v ) < 1 - 1e-9 && at > 0 )
    {
        v *= 1000;
        --at;
    }

    std::string text = digits( v );
    const std::string tail = std::string( LETTERS[at] ) + aUnit;
    return tail.empty() ? text : text + " " + tail;
}


const std::vector<CalcTool>& CalcTools()
{
    static const std::vector<CalcTool> TOOLS = []
    {
        std::vector<CalcTool> out;

        for( const Entry& e : entries() )
            out.push_back( e.tool );

        return out;
    }();
    return TOOLS;
}


ToolResult RunCalcTool( size_t aTool, const std::vector<std::string>& aValues )
{
    ToolResult result;

    if( aTool >= entries().size() )
        return result;

    const Entry& entry = entries()[aTool];
    Form         form( entry.tool, aValues, result );

    try
    {
        entry.run( form );
    }
    catch( const CalcError& e )
    {
        result.rows.clear();
        result.error = e.what();
    }

    return result;
}

} // namespace kp
