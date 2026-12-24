/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */

#include "drc_length.h"

#include "custom_rules.h"
#include "drc_diff_pair.h"
#include "net_length.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <unordered_set>

namespace kp
{

namespace
{

constexpr double EPS = 5e-7; ///< KiCad compares whole nanometres

constexpr RuleConstraint TYPES[] = { RuleConstraint::LENGTH, RuleConstraint::SKEW, RuleConstraint::VIA_COUNT };


/// The items of one net that a rule applies to.
struct Route
{
    int       net = 0;
    NetItems  items;
    NetLength length;
};


class Checker
{
public:
    Checker( const Board& b, const DesignRules& r, std::vector<DrcItem>& aOut ) :
            m_b( b ),
            m_r( r ),
            m_out( aOut ),
            m_boardNets( b.nets.begin(), b.nets.end() )
    {
    }

    void Run()
    {
        collect();

        for( auto& [rule, nets] : m_rules )
        {
            std::vector<Route> routes;

            for( auto& [net, items] : nets )
            {
                routes.push_back( { net, std::move( items ), NetLength() } );
                routes.back().length = RoutedLength( m_b, routes.back().items, m_r.viaHeight );
            }

            std::sort( routes.begin(), routes.end(), [&]( const Route& x, const Route& y )
                       { return m_b.nets[(size_t) x.net] < m_b.nets[(size_t) y.net]; } );

            RuleLimits lim;
            bool       inPairs = false;

            if( m_r.custom->OwnLimits( rule, RuleConstraint::LENGTH, lim ) )
            {
                for( const Route& r : routes )
                    check( DrcCode::LENGTH_OUT_OF_RANGE, rule, lim, r, r.length.Total(), 0 );
            }

            if( m_r.custom->OwnLimits( rule, RuleConstraint::SKEW, lim, &inPairs ) )
                skew( rule, lim, routes, inPairs );

            if( m_r.custom->OwnLimits( rule, RuleConstraint::VIA_COUNT, lim ) )
            {
                for( const Route& r : routes )
                    check( DrcCode::TOO_MANY_VIAS, rule, lim, r, r.length.viaCount, 0 );
            }
        }
    }

    int FindLength( int aNet, int aLayer, RuleLimits& aLimits ) const
    {
        return m_r.custom->Find( RuleConstraint::LENGTH, subject( "Track", aNet, layerName( aLayer ), false ), aLimits );
    }

private:
    /// A rule's (layer ...) looks at one layer: a via's is its upper one, a pad's always the front.
    RuleSubject subject( const char* aType, int aNet, const std::string& aLayer, bool aPlated ) const
    {
        RuleSubject s;
        s.type = aType;
        s.netName = m_b.nets[(size_t) aNet];
        s.netClass = m_r.ClassOf( aNet ).name;
        s.classes = m_r.ClassNames( aNet );
        s.boardNets = &m_boardNets;
        s.plated = aPlated;
        s.layer = aLayer;
        s.outerLayer = aLayer == "F.Cu" || aLayer == "B.Cu";
        return s;
    }

    const std::string& layerName( int aLayer ) const { return m_b.layers[(size_t) aLayer].canonical; }

    std::string upperLayer( const Via& v ) const
    {
        if( v.type == ViaType::THROUGH || v.layerA < 0 || v.layerB < 0 )
            return "F.Cu";

        const bool first = m_b.layers[(size_t) v.layerA].copperOrder < m_b.layers[(size_t) v.layerB].copperOrder;
        return layerName( first ? v.layerA : v.layerB );
    }

    /// Which items belong to which rule.
    void collect()
    {
        auto put = [&]( const RuleSubject& s, int aNet, std::vector<int> NetItems::*aList, size_t aIndex )
        {
            for( RuleConstraint type : TYPES )
            {
                RuleLimits lim;
                const int  rule = m_r.custom->Find( type, s, lim );

                if( rule < 0 || m_r.custom->RuleSeverity( rule ) == (int) Severity::IGNORE )
                    continue;

                std::vector<int>& list = m_rules[rule][aNet].*aList;

                if( list.empty() || list.back() != (int) aIndex )
                    list.push_back( (int) aIndex );
            }
        };

        for( size_t i = 0; i < m_b.tracks.size(); ++i )
        {
            const Track& t = m_b.tracks[i];

            if( t.net > 0 && t.layer >= 0 )
                put( subject( "Track", t.net, layerName( t.layer ), false ), t.net, &NetItems::tracks, i );
        }

        for( size_t i = 0; i < m_b.arcs.size(); ++i )
        {
            const ArcTrack& a = m_b.arcs[i];

            if( a.net > 0 && a.layer >= 0 )
                put( subject( "Track", a.net, layerName( a.layer ), false ), a.net, &NetItems::arcs, i );
        }

        for( size_t i = 0; i < m_b.vias.size(); ++i )
        {
            const Via& v = m_b.vias[i];

            if( v.net > 0 )
                put( subject( "Via", v.net, upperLayer( v ), true ), v.net, &NetItems::vias, i );
        }

        for( size_t i = 0; i < m_b.pads.size(); ++i )
        {
            const Pad& p = m_b.pads[i];

            if( p.net > 0 )
            {
                RuleSubject s = subject( "Pad", p.net, "F.Cu", p.attr == PadAttr::PTH );

                if( p.attr != PadAttr::PTH && !p.layers.empty() )
                    s.layerProperty = layerName( p.layers[0] );

                put( s, p.net, &NetItems::pads, i );
            }
        }
    }

    void check( DrcCode aCode, int aRule, const RuleLimits& aLimits, const Route& aRoute, double aActual, int aOther )
    {
        const bool over = aLimits.max >= 0 && aActual > aLimits.max + EPS;
        const bool under = !over && aLimits.min >= 0 && aActual < aLimits.min - EPS;
        Severity   severity = m_r.severity[(int) aCode];

        if( m_r.custom->RuleSeverity( aRule ) >= 0 )
            severity = (Severity) m_r.custom->RuleSeverity( aRule );

        if( ( !over && !under ) || severity == Severity::IGNORE )
            return;

        DrcItem it;
        it.code = aCode;
        it.severity = severity;
        it.actual = aActual;
        it.required = over ? aLimits.max : aLimits.min;
        it.aboveMax = over;
        it.netA = aRoute.net;
        it.netB = aOther;
        it.rule = m_r.custom->RuleName( aRule );
        place( aRoute, it );
        m_out.push_back( it );
    }

    /// The marker stands on the net's longest track, else on what it has.
    void place( const Route& r, DrcItem& it ) const
    {
        double longest = -1.0;

        for( int i : r.items.tracks )
        {
            const Track& t = m_b.tracks[(size_t) i];
            const double l = std::hypot( t.end.x - t.start.x, t.end.y - t.start.y );

            if( l > longest )
            {
                longest = l;
                it.a = { ItemType::TRACK, i };
                it.pos = ( t.start + t.end ) * 0.5;
                it.layer = t.layer;
            }
        }

        if( longest >= 0 )
            return;

        if( !r.items.arcs.empty() )
        {
            const ArcTrack& a = m_b.arcs[(size_t) r.items.arcs[0]];
            it.a = { ItemType::ARC, r.items.arcs[0] };
            it.pos = a.mid;
            it.layer = a.layer;
        }
        else if( !r.items.vias.empty() )
        {
            it.a = { ItemType::VIA, r.items.vias[0] };
            it.pos = m_b.vias[(size_t) r.items.vias[0]].pos;
        }
        else if( !r.items.pads.empty() )
        {
            it.a = { ItemType::PAD, r.items.pads[0] };
            it.pos = m_b.pads[(size_t) r.items.pads[0]].pos;
        }
    }

    void skew( int aRule, const RuleLimits& aLimits, const std::vector<Route>& aRoutes, bool aInPairs )
    {
        auto compare = [&]( const std::vector<const Route*>& aGroup )
        {
            const Route* longest = nullptr;

            for( const Route* r : aGroup )
            {
                if( r->length.Total() > ( longest ? longest->length.Total() : 0.0 ) )
                    longest = r;
            }

            for( const Route* r : aGroup )
            {
                if( longest )
                    check( DrcCode::SKEW_OUT_OF_RANGE, aRule, aLimits, *r, longest->length.Total() - r->length.Total(),
                           longest->net );
            }
        };

        if( !aInPairs )
        {
            std::vector<const Route*> all;

            for( const Route& r : aRoutes )
                all.push_back( &r );

            compare( all );
            return;
        }

        std::vector<int> partner;
        DiffPairNets( m_b, partner );

        for( const Route& r : aRoutes )
        {
            const int other = partner[(size_t) r.net];

            for( const Route& o : aRoutes )
            {
                if( other > 0 && o.net == other && r.net < other )
                    compare( { &r, &o } );
            }
        }
    }

    const Board&             m_b;
    const DesignRules&       m_r;
    std::vector<DrcItem>&    m_out;
    std::unordered_set<std::string> m_boardNets;
    std::map<int, std::map<int, NetItems>> m_rules; ///< per rule and net
};

} // anonymous namespace


void CheckLengths( const Board& aBoard, const DesignRules& aRules, std::vector<DrcItem>& aOut )
{
    if( !aRules.custom
        || std::none_of( std::begin( TYPES ), std::end( TYPES ), [&]( RuleConstraint t ) { return aRules.custom->Has( t ); } ) )
        return;

    Checker( aBoard, aRules, aOut ).Run();
}


bool LengthLimits( const Board& aBoard, const DesignRules& aRules, int aNet, int aLayer, RuleLimits& aLimits )
{
    std::vector<DrcItem> none;
    return aRules.custom && aNet > 0 && aLayer >= 0 && Checker( aBoard, aRules, none ).FindLength( aNet, aLayer, aLimits ) >= 0;
}

} // namespace kp
