/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */

#include "clearance.h"

#include "drc_diff_pair.h"

#include <algorithm>

namespace kp
{

ClearanceRules::ClearanceRules( double aFixed ) :
        m_largest( std::max( 0.0, aFixed ) )
{
}


ClearanceRules::ClearanceRules( const Board& aBoard, const DesignRules& aRules ) :
        m_board( &aBoard ),
        m_rules( &aRules ),
        m_largest( aRules.minClearance )
{
    DiffPairNets( aBoard, m_partner );

    for( const NetClassRule& nc : aRules.classes )
        m_largest = std::max( m_largest, nc.clearance );

    for( const Pad& p : aBoard.pads )
        m_largest = std::max( m_largest, p.localClearance );

    for( const Footprint& f : aBoard.footprints )
        m_largest = std::max( m_largest, f.localClearance );

    for( const Zone& z : aBoard.zones )
        m_largest = std::max( m_largest, z.localClearance );
}


double ClearanceRules::OverrideOf( const CuShape& aShape ) const
{
    if( !m_board || aShape.type != ItemType::PAD || aShape.index < 0 )
        return 0.0;

    const Pad& p = m_board->pads[(size_t) aShape.index];

    if( p.localClearance > 0 )
        return p.localClearance;

    if( p.footprint >= 0 && m_board->footprints[(size_t) p.footprint].localClearance > 0 )
        return m_board->footprints[(size_t) p.footprint].localClearance;

    return 0.0;
}


double ClearanceRules::zoneOf( const CuShape& aShape ) const
{
    if( aShape.type == ItemType::ZONE && aShape.index >= 0 )
        return std::max( 0.0, m_board->zones[(size_t) aShape.index].localClearance );

    return 0.0;
}


double ClearanceRules::BetweenNets( int aA, int aB ) const
{
    if( !m_rules )
        return m_largest;

    const NetClassRule &a = m_rules->ClassOf( aA ), &b = m_rules->ClassOf( aB );
    double              c = std::max( a.clearance, b.clearance );

    // KiCad's implicit net class rule for the two nets of a pair: a class's pair gap smaller
    // than its clearance is the clearance between them (Default's rule first, then by name)
    if( aA > 0 && aB > 0 && aA < (int) m_partner.size() && m_partner[(size_t) aA] == aB )
    {
        const NetClassRule* pick = nullptr;

        for( const NetClassRule* nc : { &a, &b } )
        {
            if( !nc->hasDiffPairGap || nc->diffPairGap >= nc->clearance )
                continue;

            if( !pick || ( pick->name != nc->name && ( pick->name == "Default" || ( nc->name != "Default" && nc->name > pick->name ) ) ) )
                pick = nc;
        }

        if( pick )
            c = pick->diffPairGap;
    }

    return std::max( c, m_rules->minClearance );
}


double ClearanceRules::Between( const CuShape& aA, const CuShape& aB ) const
{
    if( !m_rules )
        return m_largest;

    double a = OverrideOf( aA ), b = OverrideOf( aB );

    if( a > 0 || b > 0 )
        return std::max( { a, b, m_rules->minClearance } );

    // copper graphics have no net here
    auto netOf = []( const CuShape& s ) { return s.type == ItemType::SHAPE ? 0 : s.net; };

    return std::max( { BetweenNets( netOf( aA ), netOf( aB ) ), zoneOf( aA ), zoneOf( aB ) } );
}

} // namespace kp
