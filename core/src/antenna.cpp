/*
 * Netloom - PCB design for tablets
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */

#include "antenna.h"

#include "i18n.h"
#include "impedance.h"
#include "sexpr_out.h"

#ifdef NETLOOM_STEP
#include "netloom_em.h"
#endif

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>
#include <cstdlib>

namespace kp
{

namespace
{

constexpr double PI = 3.14159265358979323846;
constexpr double C0 = 299792458.0;
constexpr double Z0 = 50.0;
constexpr double FEED_GAP = 0.5;   ///< between the ground's edge and the feed (mm)
constexpr double PATCH_EDGE = 2.0; ///< between the board's edge and the feed line
constexpr int    POINTS = 201;
constexpr double BAND = 0.35;      ///< of the frequency, to both sides
constexpr double MATCHED = -10.0;  ///< dB

double rounded( double aValue )
{
    return std::round( aValue * 1000.0 ) / 1000.0;
}

/// The width of a 50 ohm line over the ground.
double lineWidth( const AntennaBoard& b, double aFreq )
{
    double lo = 0.02 * b.height;
    double hi = 20.0 * b.height;

    for( int i = 0; i < 60; ++i )
    {
        const double w = std::sqrt( lo * hi );

        if( Microstrip( b.er, b.height, b.copper, w, aFreq ).z0 > Z0 )
            lo = w;
        else
            hi = w;
    }

    return std::sqrt( lo * hi );
}

/// What the two radiating edges of a patch give away together (siemens): Balanis 14-12 and 14-18a.
double radiation( double aWidth, double aLength, double aWave )
{
    constexpr int STEPS = 200;
    const double  k = 2.0 * PI / aWave;
    double        sum = 0.0;

    for( int i = 0; i < STEPS; ++i )
    {
        const double th = PI * ( i + 0.5 ) / STEPS;
        const double c = std::cos( th );
        const double s = std::sin( th );
        const double a = std::fabs( c ) < 1e-6 ? 0.5 * k * aWidth : std::sin( 0.5 * k * aWidth * c ) / c;

        // the Bessel function J0, for what one edge does to the other
        double j = 0.0;

        for( int n = 0; n < 24; ++n )
            j += std::cos( k * aLength * s * std::sin( PI * ( n + 0.5 ) / 24.0 ) ) / 24.0;

        sum += a * a * s * s * s * ( 1.0 + j ) * PI / STEPS;
    }

    return 2.0 * sum / ( 120.0 * PI * PI );
}

std::string number( double aValue )
{
    return FormatNumber( rounded( aValue ) );
}

std::string listJson( const std::vector<double>& aValues, int aDigits )
{
    std::string out = "[";
    char        buf[48];

    for( double v : aValues )
    {
        snprintf( buf, sizeof( buf ), "%s%.*f", out.size() > 1 ? "," : "", aDigits, std::isfinite( v ) ? v : 0.0 );
        out += buf;
    }

    return out + "]";
}

std::string rectsJson( const std::vector<AntennaRect>& aRects, bool aTop )
{
    std::string out = "[";

    for( const AntennaRect& r : aRects )
    {
        if( r.top == aTop )
            out += ( out.size() > 1 ? "," : "" ) + listJson( { r.x0, r.y0, r.x1, r.y1 }, 4 );
    }

    return out + "]";
}

} // namespace


Antenna::Antenna( AntennaKind aKind, double aFrequency, const AntennaBoard& aBoard ) :
        m_kind( aKind ), m_freq( std::clamp( aFrequency, 1e8, 1.5e10 ) ), m_board( aBoard )
{
    m_board.er = std::clamp( m_board.er, 1.0, 20.0 );
    m_board.tanD = std::clamp( m_board.tanD, 0.0, 0.2 );
    m_board.height = std::clamp( m_board.height, 0.05, 10.0 );
    m_board.copper = std::clamp( m_board.copper, 0.0, 0.5 );
    Design();
}


void Antenna::Design()
{
    const double h = m_board.height;
    const double er = m_board.er;
    const double wave = 1e3 * C0 / m_freq; // mm
    m_result = AntennaResult();

    if( m_kind == AntennaKind::PATCH )
    {
        m_width = 0.5 * wave * std::sqrt( 2.0 / ( er + 1.0 ) );
        const double eff = 0.5 * ( er + 1.0 ) + 0.5 * ( er - 1.0 ) / std::sqrt( 1.0 + 12.0 * h / m_width );
        const double more = 0.412 * h * ( eff + 0.3 ) * ( m_width / h + 0.264 ) / ( ( eff - 0.258 ) * ( m_width / h + 0.8 ) );
        m_length = 0.5 * wave / std::sqrt( eff ) - 2.0 * more;
        m_line = lineWidth( m_board, m_freq );
        m_insetGap = std::max( 0.5 * m_line, 0.3 );

        // the resistance at the patch's edge, radiation and loss together
        const double stored = PI * m_width * er * m_length / ( 376.73 * h * wave );
        const double skin = 0.0661 / std::sqrt( m_freq / 1e6 ); // of copper, mm
        const double loss = m_board.tanD + ( m_board.copper > 0.0 ? skin / h : 0.0 );
        const double edge = 1.0 / ( radiation( m_width, m_length, wave ) + stored * loss );
        m_inset = edge > Z0 ? m_length / PI * std::acos( std::sqrt( Z0 / edge ) ) : 0.0;
        m_lineLength = std::max( 0.08 * wave, 2.0 );
        const double margin = std::max( 6.0 * h, 0.08 * wave );
        m_groundWidth = m_width + 2.0 * margin;
        m_groundLength = PATCH_EDGE + m_lineLength + m_length + margin;
    }
    else
    {
        const bool f = m_kind == AntennaKind::INVERTED_F;
        m_trace = std::clamp( wave / 120.0, 0.3, 3.0 );
        m_height = f ? wave / 20.0 : 0.0;
        m_feedAt = f ? wave / 70.0 : 0.0;
        // along the middle of the strip, from the ground to the open end; the board makes it shorter. For the
        // inverted F this fits what tuning found on boards of 0.8 to 1.6 mm from 868 to 5800 MHz
        const double shorter = f ? 0.945 - 4.26 * std::min( ( er - 1.0 ) * h / wave, 0.06 )
                                 : 0.97 - 0.01 * ( er - 1.0 ) * std::min( h / 0.8, 2.0 );
        m_length = f ? 0.25 * wave * shorter - m_height + m_trace : 0.25 * wave * ( shorter - 0.08 );
        m_groundWidth = f ? std::max( 0.25 * wave, m_length + 6.0 ) : 0.25 * wave;
        m_groundLength = 0.5 * wave;
        m_offset = f ? std::min( 3.0, 0.5 * ( m_groundWidth - m_length ) ) : 0.5 * ( m_groundWidth - m_trace );
    }

    for( const Size& s : sizes() )
        this->*s.value = rounded( this->*s.value );

    keepInside();
}


std::vector<Antenna::Size> Antenna::sizes() const
{
    const double wave = 1e3 * C0 / m_freq;

    switch( m_kind )
    {
    case AntennaKind::PATCH:
        return { { "width", &Antenna::m_width, 0.05 * wave, wave },
                 { "length", &Antenna::m_length, 0.05 * wave, wave },
                 { "inset", &Antenna::m_inset, 0.0, 0.45 * m_length },
                 { "inset_gap", &Antenna::m_insetGap, 0.1, 0.2 * m_width },
                 { "line_width", &Antenna::m_line, 0.1, 0.4 * m_width },
                 { "line_length", &Antenna::m_lineLength, 0.5, wave },
                 { "ground_width", &Antenna::m_groundWidth, m_width + 2.0, 4.0 * wave },
                 { "ground_length", &Antenna::m_groundLength, PATCH_EDGE + m_lineLength + m_length + 1.0, 4.0 * wave } };
    case AntennaKind::INVERTED_F:
        return { { "length", &Antenna::m_length, 0.05 * wave, wave },
                 { "height", &Antenna::m_height, 2.0 * m_trace + FEED_GAP, 0.25 * wave },
                 { "trace", &Antenna::m_trace, 0.1, 0.05 * wave },
                 { "feed_at", &Antenna::m_feedAt, 1.5 * m_trace, std::max( 1.5 * m_trace, m_length - m_trace ) },
                 { "offset", &Antenna::m_offset, 0.0, std::max( 0.0, m_groundWidth - m_length ) },
                 { "ground_width", &Antenna::m_groundWidth, m_length, 4.0 * wave },
                 { "ground_length", &Antenna::m_groundLength, 0.05 * wave, 4.0 * wave } };
    default:
        return { { "length", &Antenna::m_length, 0.05 * wave, wave },
                 { "trace", &Antenna::m_trace, 0.1, 0.05 * wave },
                 { "offset", &Antenna::m_offset, 0.0, std::max( 0.0, m_groundWidth - m_trace ) },
                 { "ground_width", &Antenna::m_groundWidth, 0.05 * wave, 4.0 * wave },
                 { "ground_length", &Antenna::m_groundLength, 0.05 * wave, 4.0 * wave } };
    }
}


void Antenna::keepInside()
{
    // twice: the limits of one size depend on another
    for( int i = 0; i < 2; ++i )
    {
        for( const Size& s : sizes() )
        {
            double& v = this->*s.value;
            v = std::clamp( v, s.least, std::max( s.least, s.most ) );
        }
    }
}


std::vector<PartField> Antenna::Fields() const
{
    std::vector<PartField> out;
    auto add = [&]( const char* aKey, const std::string& aLabel, const std::string& aGroup, double aValue, const char* aUnit )
    {
        PartField f;
        f.key = aKey;
        f.label = aLabel;
        f.group = aGroup;
        f.type = PartField::Type::NUMBER;
        f.value = number( aValue );
        f.unit = aUnit;
        out.push_back( std::move( f ) );
    };
    const std::string board = Tr( "Board" );
    const std::string size = Tr( "Size" );
    const std::string ground = Tr( "Ground plane" );
    const bool        patch = m_kind == AntennaKind::PATCH;

    add( "frequency", Tr( "Frequency" ), "", m_freq / 1e6, "MHz" );
    add( "er", Tr( "Dielectric constant" ), board, m_board.er, "" );
    add( "tan_d", Tr( "Loss tangent" ), board, m_board.tanD, "" );
    add( "thickness", Tr( "Dielectric thickness" ), board, m_board.height, "mm" );
    add( "copper", Tr( "Copper thickness" ), board, m_board.copper * 1e3, "µm" );

    for( const Size& s : sizes() )
    {
        const std::string key = s.key;
        const std::string label = key == "width"           ? Tr( "Width" )
                                  : key == "length"        ? Tr( "Length" )
                                  : key == "inset"         ? Tr( "Feed inset" )
                                  : key == "inset_gap"     ? Tr( "Gap beside the feed" )
                                  : key == "line_width"    ? Tr( "Feed line width" )
                                  : key == "line_length"   ? Tr( "Feed line length" )
                                  : key == "height"        ? Tr( "Height above the ground" )
                                  : key == "trace"         ? Tr( "Track width" )
                                  : key == "feed_at"       ? Tr( "Short to feed" )
                                  : key == "offset"        ? Tr( "From the left edge" )
                                  : key == "ground_width"  ? Tr( "Width" )
                                                           : Tr( "Length" );
        const bool        isGround = key == "ground_width" || key == "ground_length" || ( key == "offset" && !patch );
        add( s.key, label, isGround ? ground : size, this->*s.value, "mm" );
    }

    return out;
}


bool Antenna::Set( const std::string& aKey, const std::string& aValue, std::string& aError )
{
    std::string text = aValue;
    std::replace( text.begin(), text.end(), ',', '.' );
    char*        end = nullptr;
    const double v = strtod( text.c_str(), &end );

    if( text.empty() || *end || !std::isfinite( v ) )
    {
        aError = Tr( "Enter a valid number" );
        return false;
    }

    auto within = [&]( double aLeast, double aMost )
    {
        if( v >= aLeast - 1e-9 && v <= aMost + 1e-9 )
            return true;

        aError = TrF( "The value must be between {0} and {1}", { number( aLeast ), number( aMost ) } );
        return false;
    };
    struct
    {
        const char* key;
        double*     value;
        double      least, most, unit;
    } const settings[] = { { "frequency", &m_freq, 100.0, 15000.0, 1e6 },
                           { "er", &m_board.er, 1.0, 20.0, 1.0 },
                           { "tan_d", &m_board.tanD, 0.0, 0.2, 1.0 },
                           { "thickness", &m_board.height, 0.05, 10.0, 1.0 },
                           { "copper", &m_board.copper, 0.0, 500.0, 1e-3 } };

    for( const auto& s : settings )
    {
        if( aKey != s.key )
            continue;

        if( !within( s.least, s.most ) )
            return false;

        *s.value = v * s.unit;
        Design();
        return true;
    }

    for( const Size& s : sizes() )
    {
        if( aKey != s.key )
            continue;

        if( !within( s.least, std::max( s.least, s.most ) ) )
            return false;

        this->*s.value = v;
        keepInside();
        m_result = AntennaResult();
        return true;
    }

    aError = Tr( "The edit could not be made." );
    return false;
}


AntennaShape Antenna::Shape() const
{
    AntennaShape out;
    out.width = m_groundWidth;

    if( m_kind == AntennaKind::PATCH )
    {
        out.length = m_groundLength;
        const double c = 0.5 * m_groundWidth;
        const double y0 = PATCH_EDGE + m_lineLength;
        const double x0 = c - 0.5 * m_width;
        const double x1 = c + 0.5 * m_width;
        const double half = 0.5 * m_line;
        out.copper = { { 0.0, 0.0, out.width, out.length, false },
                       { x0, y0 + m_inset, x1, y0 + m_length, true },
                       { c - half, PATCH_EDGE, c + half, y0 + m_inset, true } };

        if( m_inset > 0.0 )
        {
            out.copper.push_back( { x0, y0, c - half - m_insetGap, y0 + m_inset, true } );
            out.copper.push_back( { c + half + m_insetGap, y0, x1, y0 + m_inset, true } );
        }

        out.feed = { c - half, PATCH_EDGE, c + half, PATCH_EDGE, true };
        return out;
    }

    const double y0 = m_groundLength;
    const double t = m_trace;
    const bool   f = m_kind == AntennaKind::INVERTED_F;
    const double x0 = m_offset;
    const double top = y0 + ( f ? m_height : FEED_GAP + m_length );
    const double feed = f ? x0 + m_feedAt : x0;
    out.length = top + 1.0;
    out.copper = { { 0.0, 0.0, out.width, y0, true }, { 0.0, 0.0, out.width, y0, false } };

    if( f )
    {
        out.copper.push_back( { x0, y0, x0 + t, top, true } );
        out.copper.push_back( { x0, top - t, x0 + m_length, top, true } );
        out.copper.push_back( { feed, y0 + FEED_GAP, feed + t, top, true } );
    }
    else
    {
        out.copper.push_back( { x0, y0 + FEED_GAP, x0 + t, top, true } );
    }

    out.feed = { feed, y0, feed + t, y0 + FEED_GAP, true };
    out.feedAxis = 2;

    // both sides of the ground are one: a row of vias along its edge, a few at the other end
    auto via = [&]( double x, double y )
    {
        const double r = 0.25;
        out.vias.push_back( { x - r, y - r, x + r, y + r, true } );
    };
    const double pitch = std::max( 1e3 * C0 / m_freq / 12.0, 3.0 );
    const int    count = std::max( 2, (int) std::ceil( out.width / pitch ) );

    for( int i = 0; i <= count; ++i )
    {
        const double x = 1.0 + ( out.width - 2.0 ) * i / count;

        // not under the feed: the line to it passes there
        if( std::fabs( x - feed - 0.5 * t ) > 0.5 * t + 0.8 )
            via( x, y0 - 1.0 );

        if( i % 2 == 0 )
            via( x, 1.0 );
    }

    if( f )
        via( x0 + 0.5 * t, y0 - 1.0 );

    return out;
}


bool Antenna::solve( const Tell& aTell, bool aFar, double aQuality, int aThreads, AntennaResult& aOut,
                     std::string& aError ) const
{
#ifdef NETLOOM_STEP
    const AntennaShape   shape = Shape();
    std::vector<NemRect> rects;
    std::vector<NemVia>  vias;

    for( const AntennaRect& r : shape.copper )
        rects.push_back( { r.x0, r.y0, r.x1, r.y1, r.top ? 1 : 0 } );

    for( const AntennaRect& v : shape.vias )
        vias.push_back( { 0.5 * ( v.x0 + v.x1 ), 0.5 * ( v.y0 + v.y1 ), v.x1 - v.x0 } );

    NemModel m = {};
    m.board[2] = shape.width;
    m.board[3] = shape.length;
    m.height = m_board.height;
    m.er = m_board.er;
    m.tan_d = m_board.tanD;
    m.copper = m_board.copper;
    m.rects = rects.data();
    m.rect_count = rects.size();
    m.vias = vias.data();
    m.via_count = vias.size();
    m.feed = shape.feedAxis;
    m.feed_box[0] = shape.feed.x0;
    m.feed_box[1] = shape.feed.y0;
    m.feed_box[2] = shape.feed.x1;
    m.feed_box[3] = shape.feed.y1;
    m.impedance = Z0;
    m.f_min = m_freq * ( 1.0 - BAND );
    m.f_max = m_freq * ( 1.0 + BAND );
    m.f_far = aFar ? m_freq : 0.0;
    m.quality = aQuality;
    m.end_db = 30.0;
    m.threads = aThreads;

    char       error[256] = { 0 };
    const auto tell = []( void* aContext, double aPart ) -> int32_t
    { return ( *static_cast<const Tell*>( aContext ) )( aPart ) ? 1 : 0; };
    NemResult* r = nem_solve( &m, POINTS, tell, const_cast<Tell*>( &aTell ), error, sizeof( error ) );

    if( !r )
    {
        aError = error[0] ? TrF( "The antenna could not be calculated: {0}", { error } ) : std::string();
        return false;
    }

    size_t        count = 0;
    const double* z = nem_values( r, NEM_IMPEDANCE, &count );
    aOut = AntennaResult();
    size_t best = 0;
    size_t at = 0;

    for( size_t i = 0; i * 2 + 1 < count; ++i )
    {
        const double f = m.f_min + ( m.f_max - m.f_min ) * (double) i / ( POINTS - 1 );
        aOut.freqs.push_back( f );
        aOut.resistance.push_back( z[2 * i] );
        aOut.reactance.push_back( z[2 * i + 1] );

        if( std::fabs( f - m_freq ) < std::fabs( aOut.freqs[at] - m_freq ) )
            at = i;
    }

    const double* s = nem_values( r, NEM_REFLECTION, &count );

    for( size_t i = 0; i * 2 + 1 < count; ++i )
    {
        aOut.s11.push_back( std::clamp( 20.0 * std::log10( std::max( std::hypot( s[2 * i], s[2 * i + 1] ), 1e-4 ) ), -80.0, 0.0 ) );

        if( aOut.s11[i] < aOut.s11[best] )
            best = i;
    }

    if( aOut.s11.empty() )
    {
        nem_free( r );
        aError = TrF( "The antenna could not be calculated: {0}", { "-" } );
        return false;
    }

    aOut.best = aOut.freqs[best];
    aOut.bestDb = aOut.s11[best];
    aOut.atDb = aOut.s11[at];
    aOut.atR = aOut.resistance[at];
    aOut.atX = aOut.reactance[at];

    if( aOut.bestDb <= MATCHED )
    {
        // the band's ends between two points
        auto cross = [&]( size_t aIn, size_t aBeyond )
        {
            const double t = ( MATCHED - aOut.s11[aIn] ) / ( aOut.s11[aBeyond] - aOut.s11[aIn] );
            return aOut.freqs[aIn] + t * ( aOut.freqs[aBeyond] - aOut.freqs[aIn] );
        };
        size_t lo = best;
        size_t hi = best;

        while( lo > 0 && aOut.s11[lo - 1] <= MATCHED )
            --lo;

        while( hi + 1 < aOut.s11.size() && aOut.s11[hi + 1] <= MATCHED )
            ++hi;

        aOut.lower = lo > 0 ? cross( lo, lo - 1 ) : aOut.freqs[0];
        aOut.upper = hi + 1 < aOut.s11.size() ? cross( hi, hi + 1 ) : aOut.freqs.back();
    }

    const double* n = nem_values( r, NEM_NUMBERS, &count );

    if( count >= 5 )
    {
        aOut.cells = n[2];
        aOut.steps = n[3];
        aOut.seconds = n[4];

        if( aFar )
        {
            aOut.directivity = n[0];
            aOut.efficiency = std::clamp( n[1], 0.0, 1.0 );
            aOut.gain = n[0] + 10.0 * std::log10( std::max( aOut.efficiency, 1e-6 ) );
        }
    }

    if( aFar )
    {
        const double* p = nem_values( r, NEM_PATTERN, &count );
        aOut.pattern.assign( p, p + count );
    }

    nem_free( r );
    aOut.valid = true;
    return true;
#else
    aError = Tr( "This version cannot calculate fields" );
    return false;
#endif
}


void Antenna::tuneInvertedF( const AntennaResult& aFound, Tuning& aTuning )
{
    // The reflection runs clockwise around a circle. Where it is smallest it passes 50 ohm on the near side
    // (the match is too strong, positive) or on the far side (too weak, negative); this signed value goes
    // smoothly through zero when the feed moves, unlike the reflection itself.
    const size_t n = aFound.freqs.size();
    auto         gamma = [&]( size_t i )
    {
        const std::complex<double> z( aFound.resistance[i], aFound.reactance[i] );
        return ( z - Z0 ) / ( z + Z0 );
    };
    size_t best = 1;

    for( size_t i = 1; i + 1 < n; ++i )
    {
        if( aFound.s11[i] < aFound.s11[best] )
            best = i;
    }

    const std::complex<double> g = gamma( best );
    const std::complex<double> along = gamma( best + 1 ) - gamma( best - 1 );
    const bool                 inside = g.real() * along.imag() - g.imag() * along.real() < 0.0;
    const double               whole = m_length - m_trace + m_height;
    const double               size[2] = { std::log( whole ), std::log( m_feedAt ) };
    const double               found[2] = { std::log( aFound.freqs[best] / m_freq ), inside ? std::abs( g ) : -std::abs( g ) };
    auto&                      slope = aTuning.slope;

    // Broyden: the slopes are corrected by what the last step really did
    if( aTuning.known )
    {
        const double step[2] = { size[0] - aTuning.size[0], size[1] - aTuning.size[1] };
        const double square = step[0] * step[0] + step[1] * step[1];

        if( square > 1e-8 )
        {
            for( int i = 0; i < 2; ++i )
            {
                const double off = found[i] - aTuning.found[i] - slope[i][0] * step[0] - slope[i][1] * step[1];
                slope[i][0] += off * step[0] / square;
                slope[i][1] += off * step[1] / square;
            }
        }

        slope[0][0] = std::clamp( slope[0][0], -1.5, -0.5 );
        slope[0][1] = std::clamp( slope[0][1], 0.0, 0.4 );
        slope[1][0] = std::clamp( slope[1][0], -0.5, 0.5 );
        slope[1][1] = std::clamp( slope[1][1], 0.2, 1.5 );
    }

    for( int i = 0; i < 2; ++i )
    {
        aTuning.size[i] = size[i];
        aTuning.found[i] = found[i];
    }

    aTuning.known = true;
    const double det = slope[0][0] * slope[1][1] - slope[0][1] * slope[1][0]; // below zero with these limits
    const double wanted = std::exp( std::clamp( ( slope[1][0] * found[0] - slope[0][0] * found[1] ) / det, -0.7, 0.7 ) );
    const double feedAt = std::max( m_feedAt * wanted, 1.5 * m_trace );
    const double move = std::log( feedAt / m_feedAt );
    const double grow = -( found[0] + slope[0][1] * move ) / slope[0][0];
    m_feedAt = feedAt;
    m_length = std::max( whole * std::exp( std::clamp( grow, -0.3, 0.3 ) ) - m_height + m_trace, 2.0 * m_trace );
    m_groundWidth = std::max( m_groundWidth, m_offset + m_length );
}


void Antenna::tune( const AntennaResult& aFound, Tuning& aTuning )
{
    if( m_kind == AntennaKind::INVERTED_F )
    {
        tuneInvertedF( aFound, aTuning );

        for( const Size& s : sizes() )
            this->*s.value = rounded( this->*s.value );

        keepInside();
        return;
    }

    // the patch is a parallel resonance behind the reactance X of the feed:
    // Z = jX + R / ( 1 + jd ), d = 2Q( f / resonance - 1 )
    const size_t                      n = aFound.freqs.size();
    std::vector<std::complex<double>> z( n );
    size_t                            peak = 0;
    size_t                            best = 0;

    // the patch's feed line turns the reflection: back to where it meets the patch
    const double line = m_kind == AntennaKind::PATCH ? m_lineLength + m_inset : 0.0;
    const double eff = Microstrip( m_board.er, m_board.height, m_board.copper, std::max( m_line, 0.1 ), m_freq ).epsEff;

    for( size_t i = 0; i < n; ++i )
    {
        const std::complex<double> in( aFound.resistance[i], aFound.reactance[i] );
        const double               turn = 4.0 * PI * aFound.freqs[i] * std::sqrt( eff ) / ( 1e3 * C0 ) * line;
        const std::complex<double> g = ( in - Z0 ) / ( in + Z0 ) * std::polar( 1.0, turn );
        z[i] = Z0 * ( 1.0 + g ) / ( 1.0 - g );

        if( aFound.s11[i] < aFound.s11[best] )
            best = i;
    }

    // the peak of the resistance next to the best reflection
    const size_t around = n / 10;
    peak = best;

    for( size_t i = best > around ? best - around : 0; i < std::min( n, best + around + 1 ); ++i )
    {
        if( z[i].real() > z[peak].real() )
            peak = i;
    }

    double k = aFound.best / m_freq;
    double r = z[peak].real();
    double wanted = Z0;

    if( m_kind == AntennaKind::PATCH && peak > 0 && peak + 1 < n )
    {
        size_t lo = peak;
        size_t hi = peak;

        while( lo > 0 && z[lo].real() > 0.5 * r )
            --lo;

        while( hi + 1 < n && z[hi].real() > 0.5 * r )
            ++hi;

        // 50 ohm without reactance is at d = X / 50 when R = 50 ( 1 + d^2 )
        const double d = std::clamp( z[peak].imag() / Z0, -1.0, 1.0 );
        const double q = aFound.freqs[peak] / ( aFound.freqs[hi] - aFound.freqs[lo] );
        wanted = Z0 * ( 1.0 + d * d );
        k = aFound.freqs[peak] / ( m_freq / ( 1.0 + 0.5 * d / q ) );
    }

    k = std::clamp( k, 0.7, 1.4 );
    r = std::clamp( r, 2.0, 2000.0 );

    if( m_kind == AntennaKind::PATCH )
    {
        // R = R(edge) * cos^2( pi * inset / length )
        const double part = std::cos( PI * m_inset / m_length );
        const double edge = r / std::max( part * part, 0.01 );
        m_length *= k;
        const double next = edge > wanted ? m_length / PI * std::acos( std::sqrt( wanted / edge ) ) : 0.0;
        m_inset += 0.7 * ( next - m_inset ); // not all the way: the cut itself changes the patch
        m_groundLength = std::max( m_groundLength, PATCH_EDGE + m_lineLength + m_length + 1.0 );
    }
    else
    {
        m_length *= k;
    }

    for( const Size& s : sizes() )
        this->*s.value = rounded( this->*s.value );

    keepInside();
}


bool Antenna::Run( bool aTune, double aQuality, int aThreads, const Tell& aTell, std::string& aError )
{
    constexpr int TRIES = 6;
    const double  quality = std::clamp( aQuality, 0.5, 3.0 );
    const Antenna before = *this;
    Antenna       best = *this;
    double        bestDb = 1.0;
    double        done = 0.0; // of the whole work
    Tuning        tuning;
    AntennaResult found;

    if( aTune )
    {
        for( int i = 0; i < TRIES; ++i )
        {
            const Tell part = [&]( double p ) { return aTell( done + 0.13 * p ); };

            if( !solve( part, false, quality, aThreads, found, aError ) )
            {
                *this = before;
                return false;
            }

            done += 0.13;

            if( found.atDb < bestDb )
            {
                bestDb = found.atDb;
                best = *this;
            }

            if( found.atDb < -20.0 || ( found.atDb < -14.0 && std::fabs( found.best / m_freq - 1.0 ) < 0.004 ) )
                break;

            if( i + 1 < TRIES )
                tune( found, tuning );
        }

        *this = best;
    }

    const double from = done;
    const Tell   last = [&]( double p ) { return aTell( from + ( 1.0 - from ) * p ); };

    if( !solve( last, true, quality, aThreads, found, aError ) )
    {
        *this = before;
        return false;
    }

    m_result = found;
    return true;
}


std::string Antenna::DefaultName() const
{
    char buf[64];
    snprintf( buf, sizeof( buf ), "%s_%.0fMHz",
              m_kind == AntennaKind::PATCH        ? "Antenna_Patch"
              : m_kind == AntennaKind::INVERTED_F ? "Antenna_InvertedF"
                                                  : "Antenna_Monopole",
              m_freq / 1e6 );
    return buf;
}


std::string Antenna::Footprint( const std::string& aName ) const
{
    // the origin is the feed, y down
    const AntennaShape shape = Shape();
    const double       cx = 0.5 * ( shape.feed.x0 + shape.feed.x1 );
    const double       cy = shape.feed.y0;
    auto               X = [&]( double x ) { return rounded( x - cx ); };
    auto               Y = [&]( double y ) { return rounded( cy - y ); };
    using Points = std::vector<std::pair<double, double>>;

    const std::string name = aName.empty() ? DefaultName() : aName;
    const bool        patch = m_kind == AntennaKind::PATCH;
    const bool        f = m_kind == AntennaKind::INVERTED_F;
    SOut              root( "footprint" );
    root.Str( name );
    root.Add( "version" ).Atom( "20241229" );
    root.Add( "generator" ).Str( "netloom" );
    root.Add( "generator_version" ).Str( "0.11" );
    root.Add( "layer" ).Str( "F.Cu" );

    char descr[256];
    snprintf( descr, sizeof( descr ), "%s antenna, %s MHz, for a %s mm dielectric of er %s; made with Netloom",
              patch ? "Microstrip patch" : f ? "Inverted-F" : "Quarter-wave monopole", number( m_freq / 1e6 ).c_str(),
              number( m_board.height ).c_str(), number( m_board.er ).c_str() );
    root.Add( "descr" ).Str( descr );
    root.Add( "tags" ).Str( "antenna PCB RF" );

    auto effects = []( SOut& aTo )
    {
        SOut& font = aTo.Add( "effects" ).Add( "font" );
        font.Add( "size" ).Num( 1.0 ).Num( 1.0 );
        font.Add( "thickness" ).Num( 0.15 );
    };
    auto stroke = []( SOut& aTo, double aWidth )
    {
        SOut& s = aTo.Add( "stroke" );
        s.Add( "width" ).Num( aWidth );
        s.Add( "type" ).Atom( "solid" );
    };
    auto points = []( SOut& aTo, const Points& aPoints )
    {
        SOut& pts = aTo.Add( "pts" );

        for( const auto& p : aPoints )
            pts.Add( SXY( "xy", rounded( p.first ), rounded( p.second ) ) );
    };

    // the copper of the antenna itself as one outline
    Points copper;
    double x0, y0, x1, y1; // its box, y0 is the top

    if( patch )
    {
        const double half = 0.5 * m_line;
        const double w = 0.5 * m_width;
        const double a = -m_lineLength;            // the patch's near edge
        const double b = a - m_inset;
        const double c = a - m_length;
        copper = { { -half, 0.0 }, { half, 0.0 } };

        if( m_inset > 0.0 )
        {
            const Points right = { { half, b }, { half + m_insetGap, b }, { half + m_insetGap, a }, { w, a }, { w, c } };
            copper.insert( copper.end(), right.begin(), right.end() );

            for( auto it = right.rbegin(); it != right.rend(); ++it )
                copper.push_back( { -it->first, it->second } );
        }
        else
        {
            const Points right = { { half, a }, { w, a }, { w, c } };
            copper.insert( copper.end(), right.begin(), right.end() );

            for( auto it = right.rbegin(); it != right.rend(); ++it )
                copper.push_back( { -it->first, it->second } );
        }

        x0 = -w, x1 = w, y0 = c, y1 = 0.0;
    }
    else
    {
        const double half = 0.5 * m_trace;
        y1 = 0.0;

        if( f )
        {
            const double s = X( m_offset );              // the short's left side
            const double e = X( m_offset + m_length );
            const double t = -m_height;
            copper = { { s, 0.0 }, { s, t }, { e, t }, { e, t + m_trace }, { half, t + m_trace }, { half, -FEED_GAP },
                       { -half, -FEED_GAP }, { -half, t + m_trace }, { s + m_trace, t + m_trace }, { s + m_trace, 0.0 } };
            x0 = s, x1 = e, y0 = t;
        }
        else
        {
            y0 = -FEED_GAP - m_length;
            copper = { { -half, -FEED_GAP }, { -half, y0 }, { half, y0 }, { half, -FEED_GAP } };
            x0 = -half, x1 = half;
        }
    }

    auto property = [&]( const char* aKey, const std::string& aValue, double y, const char* aLayer )
    {
        SOut& p = root.Add( "property" );
        p.Str( aKey ).Str( aValue );
        p.Add( "at" ).Num( rounded( 0.5 * ( x0 + x1 ) ) ).Num( rounded( y ) ).Num( 0 );
        p.Add( "layer" ).Str( aLayer );
        effects( p );
    };
    property( "Reference", "REF**", y0 - 2.0, "F.SilkS" );
    property( "Value", name, y1 + 3.0, "F.Fab" );
    SOut& attr = root.Add( "attr" );
    attr.Atom( "exclude_from_pos_files" ).Atom( "exclude_from_bom" ).Atom( "allow_missing_courtyard" );

    if( f )
        root.Add( "net_tie_pad_groups" ).Str( "1, 2" );

    auto rect = [&]( double ax, double ay, double bx, double by, const char* aLayer, double aWidth )
    {
        SOut& r = root.Add( "fp_rect" );
        r.Add( SXY( "start", rounded( ax ), rounded( ay ) ) );
        r.Add( SXY( "end", rounded( bx ), rounded( by ) ) );
        stroke( r, aWidth );
        r.Add( "fill" ).Atom( "no" );
        r.Add( "layer" ).Str( aLayer );
    };

    // where the ground was in the calculation
    if( patch )
        rect( X( 0.0 ), Y( shape.length ), X( shape.width ), Y( 0.0 ), "Dwgs.User", 0.1 );
    else
        rect( X( 0.0 ), 0.0, X( shape.width ), rounded( m_groundLength ), "Dwgs.User", 0.1 );

    auto pad = [&]( const char* aNumber, const char* aShape, double x, double y, double w ) -> SOut&
    {
        SOut& p = root.Add( "pad" );
        p.Str( aNumber ).Atom( "connect" ).Atom( aShape );
        p.Add( SXY( "at", rounded( x ), rounded( y ) ) );
        p.Add( SXY( "size", rounded( w ), rounded( w ) ) );
        p.Add( "layers" ).Str( "F.Cu" );
        return p;
    };

    if( f )
    {
        // copper that joins two pads
        SOut& poly = root.Add( "fp_poly" );
        points( poly, copper );
        stroke( poly, 0.0 );
        poly.Add( "fill" ).Atom( "yes" );
        poly.Add( "layer" ).Str( "F.Cu" );
        pad( "1", "rect", 0.0, -FEED_GAP - 0.5 * m_trace, m_trace );
        SOut& ground = pad( "2", "rect", X( m_offset ) + 0.5 * m_trace, 0.5 * m_trace, m_trace );
        ground.Add( "zone_connect" ).Atom( "2" );
    }
    else
    {
        // the whole antenna is the feed's pad
        const double w = patch ? m_line : m_trace;
        const double y = patch ? -0.5 * w : -FEED_GAP - 0.5 * w;
        SOut&        p = pad( "1", "custom", 0.0, y, w );
        SOut&        options = p.Add( "options" );
        options.Add( "clearance" ).Atom( "outline" );
        options.Add( "anchor" ).Atom( "rect" );
        SOut&  poly = p.Add( "primitives" ).Add( "gr_poly" );
        Points own;

        for( const auto& c : copper )
            own.push_back( { c.first, c.second - rounded( y ) } );

        points( poly, own );
        poly.Add( "width" ).Num( 0.0 );
        poly.Add( "fill" ).Atom( "yes" );
    }

    // no copper areas near it, on every layer unless the ground belongs under it; tracks may come in
    const double clear = patch ? std::max( 3.0 * m_board.height, 1.0 ) : 0.0;
    const double left = patch ? x0 - clear : X( 0.0 );
    const double right = patch ? x1 + clear : X( shape.width );
    const double up = patch ? y0 - clear : y0 - 1.0;
    SOut&        zone = root.Add( "zone" );
    zone.Add( "net" ).Num( 0 );
    zone.Add( "net_name" ).Str( "" );
    zone.Add( patch ? "layer" : "layers" ).Str( patch ? "F.Cu" : "*.Cu" );
    zone.Add( "hatch" ).Atom( "edge" ).Num( 0.5 );
    zone.Add( "connect_pads" ).Add( "clearance" ).Num( 0 );
    zone.Add( "min_thickness" ).Num( 0.25 );
    zone.Add( "filled_areas_thickness" ).Atom( "no" );
    SOut& keepout = zone.Add( "keepout" );
    keepout.Add( "tracks" ).Atom( "allowed" );
    keepout.Add( "vias" ).Atom( patch ? "allowed" : "not_allowed" );
    keepout.Add( "pads" ).Atom( "allowed" );
    keepout.Add( "copperpour" ).Atom( "not_allowed" );
    keepout.Add( "footprints" ).Atom( "allowed" );
    SOut& fill = zone.Add( "fill" );
    fill.Add( "thermal_gap" ).Num( 0.5 );
    fill.Add( "thermal_bridge_width" ).Num( 0.5 );
    points( zone.Add( "polygon" ), { { left, up }, { right, up }, { right, 0.0 }, { left, 0.0 } } );

    std::string text;
    root.Write( text );
    return text;
}


std::string Antenna::ShapeJson() const
{
    const AntennaShape s = Shape();
    return "{\"board\":" + listJson( { s.width, s.length }, 4 ) + ",\"front\":" + rectsJson( s.copper, true )
           + ",\"back\":" + rectsJson( s.copper, false ) + ",\"vias\":" + rectsJson( s.vias, true )
           + ",\"feed\":" + listJson( { s.feed.x0, s.feed.y0, s.feed.x1, s.feed.y1 }, 4 ) + "}";
}


std::string Antenna::ResultJson() const
{
    const AntennaResult& r = m_result;

    if( !r.valid )
        return "{\"valid\":false}";

    std::vector<double> mhz, cuts[2];

    for( double v : r.freqs )
        mhz.push_back( v / 1e6 );

    // two cuts through the pattern: from straight up all the way round, in dB under the strongest direction
    const int columns = 73; // phi 0..360

    if( r.pattern.size() == 37u * columns )
    {
        const double top = std::max( *std::max_element( r.pattern.begin(), r.pattern.end() ), 1e-9 );

        for( int cut = 0; cut < 2; ++cut )
        {
            const int phi = cut * 18; // 90 degrees

            for( int i = 0; i <= 72; ++i )
            {
                const int    row = i <= 36 ? i : 72 - i;
                const double d = r.pattern[(size_t) ( row * columns + ( i <= 36 ? phi : phi + 36 ) )];
                cuts[cut].push_back( std::max( 10.0 * std::log10( std::max( d / top, 1e-9 ) ), -60.0 ) );
            }
        }
    }

    char buf[640];
    snprintf( buf, sizeof( buf ),
              "{\"valid\":true,\"frequency\":%.3f,\"best\":%.3f,\"bestDb\":%.2f,\"lower\":%.3f,\"upper\":%.3f,"
              "\"atDb\":%.2f,\"atR\":%.2f,\"atX\":%.2f,\"directivity\":%.2f,\"efficiency\":%.4f,\"gain\":%.2f,"
              "\"cells\":%.0f,\"steps\":%.0f,\"seconds\":%.2f",
              m_freq / 1e6, r.best / 1e6, r.bestDb, r.lower / 1e6, r.upper / 1e6, r.atDb, r.atR, r.atX, r.directivity,
              r.efficiency, r.gain, r.cells, r.steps, r.seconds );
    return std::string( buf ) + ",\"mhz\":" + listJson( mhz, 2 ) + ",\"s11\":" + listJson( r.s11, 3 )
           + ",\"resistance\":" + listJson( r.resistance, 2 ) + ",\"reactance\":" + listJson( r.reactance, 2 )
           + ",\"cutX\":" + listJson( cuts[0], 2 ) + ",\"cutY\":" + listJson( cuts[1], 2 ) + "}";
}

} // namespace kp
