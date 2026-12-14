/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */

#include "stackup.h"

#include "sexpr.h"

#include <algorithm>

namespace kp
{

double StackupLayer::thickness() const
{
    double t = 0.0;

    for( const Sub& s : subs )
        t += s.thickness;

    return t;
}


double StackupLayer::epsilonR() const
{
    double t = 0.0, et = 0.0;

    for( const Sub& s : subs )
    {
        t += s.thickness;
        et += s.thickness * s.epsilonR;
    }

    if( t > 0.0 )
        return et / t;

    return subs.empty() ? 1.0 : subs.front().epsilonR;
}


double StackupLayer::lossTangent() const
{
    double t = 0.0, lt = 0.0;

    for( const Sub& s : subs )
    {
        t += s.thickness;
        lt += s.thickness * s.lossTangent;
    }

    if( t > 0.0 )
        return lt / t;

    return subs.empty() ? 0.0 : subs.front().lossTangent;
}


double Stackup::totalThickness() const
{
    double t = 0.0;

    for( const StackupLayer& l : layers )
        t += l.thickness();

    return t;
}


int Stackup::copperCount() const
{
    return (int) std::count_if( layers.begin(), layers.end(),
                                []( const StackupLayer& l ) { return l.isCopper(); } );
}


namespace
{

bool yes( N aNode )
{
    return aNode && aNode.str( 0 ) != "no";
}


/// Reads one "(layer NAME (type ..) (thickness ..) ... addsublayer (thickness ..) ...)".
/// Values the file leaves out get what pcbnew gives them when it loads the file: the first
/// sublayer of a dielectric FR4, er 4.5, tan d 0.02, a solder mask er 3.3; further
/// sublayers ("addsublayer") start empty (no material, er 1, tan d 0).
StackupLayer parseLayer( N aNode )
{
    struct Read
    {
        StackupLayer::Sub sub;
        bool              material = false, er = false, tan = false;
    };

    StackupLayer      layer;
    std::vector<Read> subs( 1 );
    layer.name = std::string( aNode.str( 0 ) );

    for( N c = aNode.arg( 1 ); c; c = c.next() )
    {
        if( c.isAtom() )
        {
            if( c.text() == "addsublayer" )
                subs.emplace_back();

            continue;
        }

        std::string_view key = c.head();
        Read&            r = subs.back();

        if( key == "type" )
            layer.type = std::string( c.str( 0 ) );
        else if( key == "color" )
            layer.color = std::string( c.str( 0 ) );
        else if( key == "thickness" )
            r.sub.thickness = c.num( 0, 0.0 );          // may be followed by "locked"
        else if( key == "material" )
            r.material = true, r.sub.material = std::string( c.str( 0 ) );
        else if( key == "epsilon_r" )
            r.er = true, r.sub.epsilonR = c.num( 0, 1.0 );
        else if( key == "loss_tangent" )
            r.tan = true, r.sub.lossTangent = c.num( 0, 0.0 );
    }

    const bool dielectric = layer.type == "core" || layer.type == "prepreg";
    const bool mask = layer.type.find( "Solder Mask" ) != std::string::npos;

    for( size_t i = 0; i < subs.size(); ++i )
    {
        Read& r = subs[i];

        if( dielectric && i == 0 )
        {
            if( !r.material )
                r.sub.material = "FR4";

            if( !r.er )
                r.sub.epsilonR = 4.5;

            if( !r.tan )
                r.sub.lossTangent = 0.02;
        }
        else if( mask && !r.er )
        {
            r.sub.epsilonR = 3.3;
        }

        layer.subs.push_back( r.sub );
    }

    return layer;
}


/// Sum of dielectric thickness, and thickness-weighted er and tan d, between two indices
/// (exclusive) of the layer list.
struct Gap
{
    double thickness = 0.0;
    double erT = 0.0;
    double tanT = 0.0;
};


Gap dielectricBetween( const Stackup& aStackup, size_t aFrom, size_t aTo )
{
    Gap g;

    for( size_t i = std::min( aFrom, aTo ) + 1; i < std::max( aFrom, aTo ); ++i )
    {
        const StackupLayer& l = aStackup.layers[i];

        if( !l.isDielectric() )
            continue;

        for( const StackupLayer::Sub& s : l.subs )
        {
            g.thickness += s.thickness;
            g.erT += s.thickness * s.epsilonR;
            g.tanT += s.thickness * s.lossTangent;
        }
    }

    return g;
}

} // namespace


Stackup ParseStackup( N aNode )
{
    Stackup s;
    s.fromFile = true;

    for( N c = aNode.first(); c; c = c.next() )
    {
        if( !c.isList() )
            continue;

        std::string_view key = c.head();

        if( key == "layer" )
            s.layers.push_back( parseLayer( c ) );
        else if( key == "copper_finish" )
            s.copperFinish = std::string( c.str( 0 ) );
        else if( key == "dielectric_constraints" )
            s.dielectricConstraints = yes( c );
        else if( key == "edge_connector" )
            s.edgeConnector = yes( c );
        else if( key == "castellated_pads" )
            s.castellatedPads = yes( c );
        else if( key == "edge_plating" )
            s.edgePlating = yes( c );
    }

    return s;
}


Stackup DefaultStackup( int aCopperLayers, double aThickness )
{
    const int    n = std::max( 2, aCopperLayers );
    const double copper = 0.035;
    const double mask = 0.01;
    const double dielectric = std::max( 0.0, ( aThickness - n * copper - 2.0 * mask ) / ( n - 1 ) );

    Stackup s;

    auto add = [&]( const std::string& aName, const std::string& aType, double aT, const std::string& aMaterial,
                    double aEr, double aTan )
    {
        StackupLayer l;
        l.name = aName;
        l.type = aType;
        l.subs.push_back( { aT, aMaterial, aEr, aTan } );
        s.layers.push_back( l );
    };

    add( "F.SilkS", "Top Silk Screen", 0.0, "", 1.0, 0.0 );
    add( "F.Paste", "Top Solder Paste", 0.0, "", 1.0, 0.0 );
    add( "F.Mask", "Top Solder Mask", mask, "", 3.3, 0.0 );

    for( int i = 0; i < n; ++i )
    {
        const std::string name = i == 0 ? "F.Cu" : i == n - 1 ? "B.Cu" : "In" + std::to_string( i ) + ".Cu";
        add( name, "copper", copper, "", 1.0, 0.0 );

        if( i < n - 1 )
            add( "dielectric " + std::to_string( i + 1 ), i % 2 == 0 ? "core" : "prepreg", dielectric, "FR4", 4.5,
                 0.02 );
    }

    add( "B.Mask", "Bottom Solder Mask", mask, "", 3.3, 0.0 );
    add( "B.Paste", "Bottom Solder Paste", 0.0, "", 1.0, 0.0 );
    add( "B.SilkS", "Bottom Silk Screen", 0.0, "", 1.0, 0.0 );
    return s;
}


TraceGeometry TraceGeometryFor( const Stackup& aStackup, const std::string& aCopperLayer )
{
    TraceGeometry g;
    const auto&   layers = aStackup.layers;
    size_t        idx = layers.size();

    for( size_t i = 0; i < layers.size(); ++i )
    {
        if( layers[i].isCopper() && layers[i].name == aCopperLayer )
            idx = i;
    }

    if( idx == layers.size() )
        return g;

    g.t = layers[idx].thickness();

    long above = -1, below = -1;

    for( long i = (long) idx - 1; i >= 0 && above < 0; --i )
    {
        if( layers[i].isCopper() )
            above = i;
    }

    for( size_t i = idx + 1; i < layers.size() && below < 0; ++i )
    {
        if( layers[i].isCopper() )
            below = (long) i;
    }

    Gap up, down;

    if( above >= 0 )
    {
        up = dielectricBetween( aStackup, (size_t) above, idx );
        g.refAbove = layers[above].name;
    }

    if( below >= 0 )
    {
        down = dielectricBetween( aStackup, idx, (size_t) below );
        g.refBelow = layers[below].name;
    }

    const double total = up.thickness + down.thickness;

    if( total <= 0.0 )
        return g;

    g.epsilonR = ( up.erT + down.erT ) / total;
    g.lossTangent = ( up.tanT + down.tanT ) / total;

    if( above >= 0 && below >= 0 )
    {
        g.kind = TraceGeometry::STRIPLINE;
        g.h = up.thickness + g.t + down.thickness;
        g.a = up.thickness;
    }
    else
    {
        g.kind = TraceGeometry::MICROSTRIP;
        g.h = total;
    }

    return g;
}

} // namespace kp
