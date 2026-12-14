// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
//
// Oracle for the impedance calculator: runs KiCad 10's own transmission line models
// (common/transline_calculations in a KiCad source checkout) on test cases and prints the
// results. It is a test tool only; nothing from KiCad goes into Netloom. Build (paths are
// examples; the KiCad files must sit under <inc>/transline_calculations/):
//
//   c++ -std=c++17 -O2 -I<inc> tools/oracle/transline_ref.cpp <inc>/transline_calculations/*.cpp -o transline_ref
//
// Input on stdin, one case per line, lengths in mm, '#' starts a comment:
//   ms   er h t w f            microstrip (no cover)
//   sl   er h t w a f          stripline, h = plane to plane, a = track to top plane
//   cms  er h t w s f          edge-coupled microstrip, s = gap
//   csl  er h t w s f          edge-coupled stripline (centred)
//   ms_w er h t z f            microstrip width for a target Z0 (synthesis)
//   sl_w er h t z a f          stripline width for a target Z0
//   cms_w er h t zdiff s f     coupled microstrip width for a target Zdiff at a fixed gap
//   csl_w er h t zdiff s f     coupled stripline width for a target Zdiff at a fixed gap
// Output: the input line, then " -> " and key=value results (Z0, Zdiff, eps_eff, delay in ps/cm,
// widths in mm).

#include <transline_calculations/coupled_microstrip.h>
#include <transline_calculations/coupled_stripline.h>
#include <transline_calculations/microstrip.h>
#include <transline_calculations/stripline.h>

#include <cstdio>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

using TCP = TRANSLINE_PARAMETERS;

namespace
{

constexpr double MM = 1e-3;

/// Sets a parameter if this model has it (each model keeps only its own parameters).
void trySet( TRANSLINE_CALCULATION_BASE& aLine, TCP aParam, double aValue )
{
    try
    {
        aLine.SetParameter( aParam, aValue );
    }
    catch( const std::out_of_range& )
    {
    }
}


/// Common defaults: copper conductor, no loss tangent, no roughness, 1 m line.
void setDefaults( TRANSLINE_CALCULATION_BASE& aLine, double aEr, double aH, double aT, double aF )
{
    trySet( aLine, TCP::EPSILONR, aEr );
    trySet( aLine, TCP::TAND, 0.0 );
    trySet( aLine, TCP::SIGMA, 5.8e7 );
    trySet( aLine, TCP::H, aH * MM );
    trySet( aLine, TCP::H_T, 1e20 );
    trySet( aLine, TCP::T, aT * MM );
    trySet( aLine, TCP::ROUGH, 0.0 );
    trySet( aLine, TCP::MUR, 1.0 );
    trySet( aLine, TCP::MURC, 1.0 );
    trySet( aLine, TCP::FREQUENCY, aF );
    trySet( aLine, TCP::PHYS_LEN, 1.0 );
    trySet( aLine, TCP::ANG_L, 0.0 );
}


/// The model's own analysis results (what KiCad's calculator shows), plus the geometry.
std::string result( TRANSLINE_CALCULATION_BASE& aLine, bool aCoupled )
{
    auto& results = aLine.GetAnalysisResults();
    auto  get = [&]( TCP aParam ) -> double
    {
        auto it = results.find( aParam );

        if( it != results.end() )
            return it->second.first;

        try
        {
            return aLine.GetParameter( aParam );
        }
        catch( const std::out_of_range& )
        {
            return -1.0;
        }
    };

    char buf[320];

    if( aCoupled )
    {
        std::snprintf( buf, sizeof( buf ),
                       "z0e=%.6f z0o=%.6f zdiff=%.6f eeff_e=%.6f eeff_o=%.6f "
                       "delay_e=%.6f delay_o=%.6f w=%.6f s=%.6f",
                       get( TCP::Z0_E ), get( TCP::Z0_O ), get( TCP::Z_DIFF ),
                       get( TCP::EPSILON_EFF_EVEN ), get( TCP::EPSILON_EFF_ODD ),
                       get( TCP::UNIT_PROP_DELAY_EVEN ), get( TCP::UNIT_PROP_DELAY_ODD ),
                       aLine.GetParameter( TCP::PHYS_WIDTH ) / MM,
                       aLine.GetParameter( TCP::PHYS_S ) / MM );
    }
    else
    {
        std::snprintf( buf, sizeof( buf ), "z0=%.6f eeff=%.6f delay=%.6f w=%.6f",
                       get( TCP::Z0 ), get( TCP::EPSILON_EFF ), get( TCP::UNIT_PROP_DELAY ),
                       aLine.GetParameter( TCP::PHYS_WIDTH ) / MM );
    }

    return buf;
}

} // namespace


int main()
{
    std::string line;

    while( std::getline( std::cin, line ) )
    {
        if( line.empty() || line[0] == '#' )
            continue;

        std::istringstream in( line );
        std::string        kind;
        std::vector<double> v;
        in >> kind;

        for( double x; in >> x; )
            v.push_back( x );

        std::string out;

        if( ( kind == "ms" || kind == "ms_w" ) && v.size() == 5 )
        {
            MICROSTRIP ms;
            setDefaults( ms, v[0], v[1], v[2], v[4] );

            if( kind == "ms" )
            {
                ms.SetParameter( TCP::PHYS_WIDTH, v[3] * MM );
                ms.Analyse();
            }
            else
            {
                ms.SetParameter( TCP::PHYS_WIDTH, v[1] * MM );
                ms.SetParameter( TCP::Z0, v[3] );
                ms.Synthesize( SYNTHESIZE_OPTS::DEFAULT );
                ms.Analyse();
            }

            out = result( ms, false );
        }
        else if( ( kind == "sl" || kind == "sl_w" ) && v.size() == 6 )
        {
            STRIPLINE sl;
            setDefaults( sl, v[0], v[1], v[2], v[5] );
            sl.SetParameter( TCP::STRIPLINE_A, v[4] * MM );

            if( kind == "sl" )
            {
                sl.SetParameter( TCP::PHYS_WIDTH, v[3] * MM );
                sl.Analyse();
            }
            else
            {
                sl.SetParameter( TCP::PHYS_WIDTH, v[1] * MM );
                sl.SetParameter( TCP::Z0, v[3] );
                sl.Synthesize( SYNTHESIZE_OPTS::DEFAULT );
                sl.Analyse();
            }

            out = result( sl, false );
        }
        else if( ( kind == "cms" || kind == "cms_w" ) && v.size() == 6 )
        {
            COUPLED_MICROSTRIP cms;
            setDefaults( cms, v[0], v[1], v[2], v[5] );
            cms.SetParameter( TCP::PHYS_S, v[4] * MM );

            if( kind == "cms" )
            {
                cms.SetParameter( TCP::PHYS_WIDTH, v[3] * MM );
                cms.Analyse();
            }
            else
            {
                cms.SetParameter( TCP::PHYS_WIDTH, v[1] * MM );
                cms.SetParameter( TCP::Z0_O, v[3] / 2.0 );
                cms.SetParameter( TCP::Z_DIFF, v[3] );
                cms.Synthesize( SYNTHESIZE_OPTS::FIX_SPACING );
                cms.Analyse();
            }

            out = result( cms, true );
        }
        else if( ( kind == "csl" || kind == "csl_w" ) && v.size() == 6 )
        {
            COUPLED_STRIPLINE csl;
            setDefaults( csl, v[0], v[1], v[2], v[5] );
            csl.SetParameter( TCP::PHYS_S, v[4] * MM );

            if( kind == "csl" )
            {
                csl.SetParameter( TCP::PHYS_WIDTH, v[3] * MM );
                csl.Analyse();
            }
            else
            {
                csl.SetParameter( TCP::PHYS_WIDTH, v[1] * MM );
                csl.SetParameter( TCP::Z0_O, v[3] / 2.0 );
                csl.SetParameter( TCP::Z_DIFF, v[3] );
                csl.Synthesize( SYNTHESIZE_OPTS::FIX_SPACING );
                csl.Analyse();
            }

            out = result( csl, true );
        }
        else
        {
            out = "error=bad-line";
        }

        std::cout << line << " -> " << out << "\n";
    }

    return 0;
}
