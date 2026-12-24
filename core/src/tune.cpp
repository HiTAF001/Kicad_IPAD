/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */
#include "tune.h"

#include "drc_length.h"

#include "drc_diff_pair.h"
#include "i18n.h"
#include "net_length.h"
#include "pick.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <unordered_set>

namespace kp
{

namespace
{

constexpr double PI = 3.14159265358979323846;
constexpr double NM = 1e-6;
constexpr double TOUCH = 1e-4;       ///< items closer than this are joined
constexpr double STEP = 0.05;        ///< of the search for room, mm
constexpr double SPARE = 5e-6;       ///< the search keeps this more than the rules, for rounding to nm
constexpr double ARC_ERR = 0.0003;    ///< chords of the arcs that are checked; KiCad's own DRC forgives 0.0005
constexpr double PARALLEL = 2e-5;     ///< two tracks side by side; rounding to nm turns 45 degree ones a little
constexpr double TOLERANCE = 0.1;     ///< mm that KiCad takes for tuned
constexpr double CORNER = 2.0 - PI / 2.0; ///< what rounding a right corner saves, per radius

Pt snapNm( const Pt& p )
{
    return Pt( std::round( p.x * 1e6 ) / 1e6, std::round( p.y * 1e6 ) / 1e6 );
}

double dist( const Pt& a, const Pt& b )
{
    return std::hypot( b.x - a.x, b.y - a.y );
}

uint64_t key( const Pt& p )
{
    return ( (uint64_t) (uint32_t) (int32_t) std::llround( p.x * 1e6 ) << 32 )
           | (uint32_t) (int32_t) std::llround( p.y * 1e6 );
}

CuShape strokeShape( const Path& aPath, double aRadius, int aLayer, int aNet )
{
    CuShape s;
    s.type = ItemType::TRACK;
    s.net = aNet;
    s.layer = aLayer;

    for( size_t i = 0; i + 1 < aPath.size(); ++i )
    {
        Prim p;
        p.kind = Prim::SEGMENT;
        p.a = aPath[i];
        p.b = aPath[i + 1];
        p.r = aRadius;
        p.Finish();
        s.prims.push_back( p );
    }

    s.Finish();
    return s;
}

double pathDistance( const Path& a, const Pt& b0, const Pt& b1 )
{
    double d = 1e300;

    for( size_t i = 0; i + 1 < a.size(); ++i )
        d = std::min( d, SegSegDistance( a[i], a[i + 1], b0, b1 ) );

    return d;
}

} // anonymous namespace


double ArcTrackLength( const Pt& a, const Pt& m, const Pt& e )
{
    // from the chord and the angle over it: exact, and steady for flat arcs
    double c1 = dist( a, m ), c2 = dist( m, e ), c = dist( a, e );

    if( c1 < NM || c2 < NM )
        return c;

    double cross = ( m.x - a.x ) * ( e.y - m.y ) - ( m.y - a.y ) * ( e.x - m.x );
    double dot = ( m.x - a.x ) * ( e.x - m.x ) + ( m.y - a.y ) * ( e.y - m.y );
    double half = std::atan2( std::fabs( cross ), dot ); // half the angle of the whole arc

    if( half < 1e-7 )
        return c1 + c2;

    double sine = std::fabs( cross ) / ( c1 * c2 );
    double radius = c / ( 2.0 * std::max( sine, 1e-12 ) );

    if( c < NM ) // a full circle
        return PI * c1;

    return radius * 2.0 * half;
}


/// A segment of the line with its own axes: along it, and to its right (the way KiCad calls it).
struct Tuner::Frame
{
    Pt     origin, u, n;
    double length = 0.0;

    Frame() = default;

    Frame( const Pt& a, const Pt& b ) :
            origin( a )
    {
        length = dist( a, b );
        u = length > 0 ? Pt( ( b.x - a.x ) / length, ( b.y - a.y ) / length ) : Pt( 1, 0 );
        n = Pt( -u.y, u.x );
    }

    double Along( const Pt& p ) const { return ( p.x - origin.x ) * u.x + ( p.y - origin.y ) * u.y; }
    double Across( const Pt& p ) const { return ( p.x - origin.x ) * n.x + ( p.y - origin.y ) * n.y; }
    Pt     At( double x, double y ) const { return Pt( origin.x + u.x * x + n.x * y, origin.y + u.y * x + n.y * y ); }
};


/// A straight part that bumps can go on: a segment of the line, or where both lines of a pair run
/// side by side.
struct Tuner::Stretch
{
    int    segment[2] = { -1, -1 }; ///< of each line
    Frame  centre;
    double offset[2] = { 0, 0 };    ///< of each line from the centre, to the right
};


/** Widths no board has: a damaged file. */
static bool badWidth( double aWidth )
{
    return !( aWidth > 0 && aWidth < 1000 );
}


Tuner::Tuner( const Board& aBoard, const DesignRules& aRules, ItemType aType, int aIndex, TuneMode aMode ) :
        m_board( aBoard ),
        m_rules( aRules ),
        m_mode( aMode )
{
    std::string uuid;
    bool        tuning = false;

    if( aType == ItemType::TRACK && aIndex >= 0 && aIndex < (int) aBoard.tracks.size() )
    {
        const Track& t = aBoard.tracks[(size_t) aIndex];
        m_line[0].net = t.net;
        m_layer = t.layer;
        m_width = t.width;
        uuid = t.uuid;
        tuning = t.tuning;

        if( t.locked )
            m_error = Tr( "The item is locked. You can unlock it in KiCad." );
    }
    else if( aType == ItemType::ARC && aIndex >= 0 && aIndex < (int) aBoard.arcs.size() )
    {
        const ArcTrack& a = aBoard.arcs[(size_t) aIndex];
        m_line[0].net = a.net;
        m_layer = a.layer;
        m_width = a.width;
        uuid = a.uuid;
        tuning = a.tuning;

        if( !tuning )
            m_error = Tr( "Only straight tracks can be tuned" );
    }
    else
    {
        m_error = Tr( "Only straight tracks can be tuned" );
    }

    if( m_error.empty() && m_line[0].net <= 0 )
        m_error = Tr( "This track has no net" );

    if( m_error.empty() && badWidth( m_width ) )
        m_error = Tr( "There is no room for meanders on this line" );

    if( !m_error.empty() )
        return;

    if( tuning )
    {
        for( size_t i = 0; i < aBoard.tuningPatterns.size() && m_pattern < 0; ++i )
        {
            const std::vector<std::string>& ids = aBoard.tuningPatterns[i].members;

            if( std::find( ids.begin(), ids.end(), uuid ) != ids.end() )
                m_pattern = (int) i;
        }
    }

    if( m_pattern < 0 && aType != ItemType::TRACK )
    {
        m_error = Tr( "Only straight tracks can be tuned" );
        return;
    }

    if( m_pattern >= 0 ? !usePattern( m_pattern ) : !choose( aIndex ) )
        return;

    makeStretches();

    if( m_stretches.empty() )
    {
        m_error = Tr( "The other track of the pair does not run beside this one" );
        return;
    }

    BBox                                  area;
    std::vector<std::pair<ItemType, int>> own;

    for( const Line& l : m_line )
    {
        for( const Pt& p : l.pts )
            area.add( p );

        for( int t : l.tracks )
            own.push_back( { ItemType::TRACK, t } );

        for( const Piece& p : l.pieces )
        {
            if( p.track >= 0 )
                own.push_back( { ItemType::TRACK, p.track } );
        }

        for( int a : l.arcs )
            own.push_back( { ItemType::ARC, a } );
    }

    m_check.reset( new TrackCheck( aBoard, aRules, area, 20.0, own ) );
}


Tuner::~Tuner() = default;


/// The lines to tune, from a track that is in no pattern.
bool Tuner::choose( int aTrack )
{
    auto length = [&]( Line& aLine )
    {
        aLine.lengthNow = aLine.lengthStraight = RoutedLength( m_board, aLine.net, m_rules.viaHeight ).Total();
    };

    length( m_line[0] );

    std::vector<int> partners;
    DiffPairNets( m_board, partners );
    m_line[1].net = std::max( 0, partners[(size_t) m_line[0].net] );

    if( m_line[1].net > 0 )
        length( m_line[1] );

    if( m_mode == TuneMode::SINGLE )
    {
        collectLine( aTrack, {}, m_line[0] );
        return true;
    }

    if( m_line[1].net == 0 )
    {
        m_error = Tr( "This net is not one of a differential pair" );
        return false;
    }

    const Track& t = m_board.tracks[(size_t) aTrack];

    if( m_mode == TuneMode::SKEW )
    {
        int beside = trackBeside( t.start, t.end, m_line[1].net, 0.02 );

        if( m_line[0].lengthNow > m_line[1].lengthNow + NM )
        {
            if( beside < 0 || m_board.tracks[(size_t) beside].locked )
            {
                m_error = Tr( "This is the longer track of the pair. Choose the other one." );
                return false;
            }

            std::swap( aTrack, beside );
            std::swap( m_line[0], m_line[1] );
            m_width = m_board.tracks[(size_t) aTrack].width;

            if( badWidth( m_width ) )
            {
                m_error = Tr( "There is no room for meanders on this line" );
                return false;
            }
        }

        collectLine( aTrack, {}, m_line[0] );

        if( beside >= 0 )
        {
            Line other;
            other.net = m_line[1].net;
            collectLine( beside, {}, other );
            m_beside = other.pts;
        }

        return true;
    }

    const int beside = trackBeside( t.start, t.end, m_line[1].net, 0.0 );

    if( beside < 0 || std::fabs( m_board.tracks[(size_t) beside].width - m_width ) > NM
        || m_board.tracks[(size_t) beside].locked )
    {
        m_error = Tr( "The other track of the pair does not run beside this one" );
        return false;
    }

    m_lines = 2;
    collectLine( aTrack, {}, m_line[0] );
    collectLine( beside, {}, m_line[1] );

    // both the same way
    const Line& l = m_line[0];
    Line&       o = m_line[1];
    const Frame f( l.pts[(size_t) l.selected], l.pts[(size_t) l.selected + 1] );
    const Pt    a = o.pts[(size_t) o.selected], b = o.pts[(size_t) o.selected + 1];

    if( ( b.x - a.x ) * f.u.x + ( b.y - a.y ) * f.u.y < 0 )
    {
        o.selected = (int) o.pts.size() - 2 - o.selected;
        std::reverse( o.pieces.begin(), o.pieces.end() );

        for( Piece& p : o.pieces )
            std::reverse( p.pts.begin(), p.pts.end() );

        const int selected = o.selected;
        finishLine( o );
        o.selected = selected;
    }

    m_apart = std::fabs( f.Across( a ) );
    return true;
}


/// Do the pattern's items lead from one end of the line to the other, with nothing beside them? They all go
/// when it is tuned anew.
bool Tuner::oneChain( const Line& aLine, const Path& aPlain ) const
{
    std::unordered_map<uint64_t, std::vector<uint64_t>> ways;

    auto join = [&]( const Pt& a, const Pt& b )
    {
        ways[key( a )].push_back( key( b ) );
        ways[key( b )].push_back( key( a ) );
    };

    for( int i : aLine.tracks )
        join( m_board.tracks[(size_t) i].start, m_board.tracks[(size_t) i].end );

    for( int i : aLine.arcs )
        join( m_board.arcs[(size_t) i].start, m_board.arcs[(size_t) i].end );

    uint64_t from = 0, at = key( aPlain.front() );
    size_t   passed = 0;

    while( ways[at].size() == ( passed == 0 ? 1u : 2u ) )
    {
        const std::vector<uint64_t>& w = ways[at];
        const uint64_t               next = passed > 0 && w[0] == from ? w[1] : w[0];
        from = at;
        at = next;
        ++passed;

        if( at == key( aPlain.back() ) )
            break;
    }

    return at == key( aPlain.back() ) && ways[at].size() == 1 && passed == aLine.tracks.size() + aLine.arcs.size();
}


/// Where the pattern's items end, as its base line does. KiCad may have made one track of the last one and the plain
/// track after it: that goes with the pattern, and the line gets longer. False if the items do not lie on the line.
bool Tuner::findEnd( Line& aLine, Path& aPlain, bool aFront, double& aTuned ) const
{
    std::unordered_map<uint64_t, int> count;
    Path                              points;

    auto end = [&]( const Pt& p )
    {
        ++count[key( p )];
        points.push_back( p );
    };

    for( int i : aLine.tracks )
    {
        end( m_board.tracks[(size_t) i].start );
        end( m_board.tracks[(size_t) i].end );
    }

    for( int i : aLine.arcs )
    {
        end( m_board.arcs[(size_t) i].start );
        end( m_board.arcs[(size_t) i].end );
    }

    const Pt p = aFront ? aPlain.front() : aPlain.back();
    const Pt next = aFront ? aPlain[1] : aPlain[aPlain.size() - 2];
    double&  beyond = aFront ? aLine.lead : aLine.tail;

    if( count[key( p )] == 1 )
        return true;

    auto extend = [&]( const Pt& q )
    {
        beyond = dist( p, q );

        if( beyond > NM )
            aPlain.insert( aFront ? aPlain.begin() : aPlain.end(), q );

        return true;
    };

    for( const Pt& loose : points )
    {
        if( count[key( loose )] != 1 )
            continue;

        for( int i : aLine.tracks )
        {
            const Track& t = m_board.tracks[(size_t) i];

            if( ( key( t.start ) == key( loose ) || key( t.end ) == key( loose ) )
                && PointSegmentDistance( p, t.start, t.end ) < TOUCH )
                return extend( loose );
        }

        if( PointSegmentDistance( loose, p, next ) > TOUCH )
            continue;

        // the other way round: the pattern's last track became part of the plain one
        for( size_t i = 0; i < m_board.tracks.size(); ++i )
        {
            const Track& t = m_board.tracks[i];

            if( t.net != aLine.net || t.layer != m_layer || PointSegmentDistance( p, t.start, t.end ) > TOUCH
                || ( key( t.start ) != key( loose ) && key( t.end ) != key( loose ) ) )
                continue;

            if( t.tuning || t.locked )
            {
                ( aFront ? aPlain.front() : aPlain.back() ) = loose; // of the pattern next to this one
                return true;
            }

            aLine.tracks.push_back( (int) i );
            aTuned += dist( t.start, t.end );
            return extend( key( t.start ) == key( loose ) ? t.end : t.start );
        }
    }

    return false;
}


/// The track of aNet that runs along another one, at most aDrift (a slope) off its direction.
int Tuner::trackBeside( const Pt& aStart, const Pt& aEnd, int aNet, double aDrift ) const
{
    const Frame  f( aStart, aEnd );
    double       nearest = m_width + 2.0; // farther apart they are no pair any more
    int          best = -1;

    for( size_t i = 0; i < m_board.tracks.size(); ++i )
    {
        const Track& o = m_board.tracks[i];

        if( o.net != aNet || o.layer != m_layer || o.tuning )
            continue;

        const double x0 = f.Along( o.start ), x1 = f.Along( o.end ), y0 = f.Across( o.start ), y1 = f.Across( o.end );

        if( std::fabs( y1 - y0 ) > aDrift * std::fabs( x1 - x0 ) + PARALLEL
            || std::min( std::max( x0, x1 ), f.length ) - std::max( std::min( x0, x1 ), 0.0 ) < TOUCH )
            continue;

        const double y = std::fabs( y0 + y1 ) / 2;

        if( y < nearest )
        {
            nearest = y;
            best = (int) i;
        }
    }

    return best;
}


bool Tuner::usePattern( int aPattern )
{
    const TuningPattern& p = m_board.tuningPatterns[(size_t) aPattern];
    const bool           pair = p.mode == "diff_pair";
    std::vector<int>     partners;
    DiffPairNets( m_board, partners );

    if( pair )
        m_mode = TuneMode::PAIR;
    else if( p.mode == "diff_pair_skew" )
        m_mode = TuneMode::SKEW;
    else
        m_mode = TuneMode::SINGLE;

    m_line[1].net = std::max( 0, partners[(size_t) m_line[0].net] );

    if( m_line[1].net > 0 )
        m_line[1].lengthNow = m_line[1].lengthStraight = RoutedLength( m_board, m_line[1].net, m_rules.viaHeight ).Total();

    m_lines = pair ? 2 : 1;

    const Path*                     base[2] = { &p.baseLine, &p.baseLineCoupled };
    std::unordered_set<std::string> ids( p.members.begin(), p.members.end() );
    double                          tuned[2] = { 0, 0 };

    for( int k = 0; k < m_lines; ++k )
    {
        Line& l = m_line[k];

        for( size_t i = 0; i < m_board.tracks.size(); ++i )
        {
            const Track& t = m_board.tracks[i];

            if( t.net == l.net && !t.uuid.empty() && ids.count( t.uuid ) )
            {
                l.tracks.push_back( (int) i );
                tuned[k] += dist( t.start, t.end );
            }
        }

        for( size_t i = 0; i < m_board.arcs.size(); ++i )
        {
            const ArcTrack& a = m_board.arcs[i];

            if( a.net == l.net && !a.uuid.empty() && ids.count( a.uuid ) )
            {
                l.arcs.push_back( (int) i );
                tuned[k] += ArcTrackLength( a.start, a.mid, a.end );
            }
        }
    }

    // which of the two lines is whose
    auto away = [&]( const Path& aLine, const Line& aNet )
    {
        double least = 1e300;

        for( const Pt& p : { aLine.front(), aLine.back() } )
        {
            for( int t : aNet.tracks )
                least = std::min( least, PointSegmentDistance( p, m_board.tracks[(size_t) t].start, m_board.tracks[(size_t) t].end ) );

            for( int a : aNet.arcs )
                least = std::min( { least, dist( p, m_board.arcs[(size_t) a].start ), dist( p, m_board.arcs[(size_t) a].end ) } );
        }

        return least;
    };

    if( pair && base[0]->size() >= 2 && base[1]->size() >= 2
        && away( *base[0], m_line[0] ) + away( *base[1], m_line[1] ) > away( *base[1], m_line[0] ) + away( *base[0], m_line[1] ) )
        std::swap( base[0], base[1] );

    Path   plain[2];
    double longest = 0;

    for( int k = 0; k < m_lines; ++k )
    {
        Line& l = m_line[k];

        for( const Pt& q : *base[k] )
        {
            if( plain[k].empty() || dist( plain[k].back(), q ) > NM )
                plain[k].push_back( q );
        }

        if( l.net <= 0 || plain[k].size() < 2 || !findEnd( l, plain[k], true, tuned[k] )
            || !findEnd( l, plain[k], false, tuned[k] ) || !oneChain( l, plain[k] ) )
        {
            m_error = Tr( "The tracks of this length pattern were changed by hand; change it in KiCad" );
            return false;
        }

        double length = 0;

        for( size_t i = 0; i + 1 < plain[k].size(); ++i )
            length += dist( plain[k][i], plain[k][i + 1] );

        l.lengthNow = RoutedLength( m_board, l.net, m_rules.viaHeight ).Total();
        l.lengthStraight = l.lengthNow - tuned[k] + length;
    }

    if( pair && dist( plain[0].front(), plain[1].front() ) + dist( plain[0].back(), plain[1].back() )
                        > dist( plain[0].front(), plain[1].back() ) + dist( plain[0].back(), plain[1].front() ) )
    {
        std::reverse( plain[1].begin(), plain[1].end() );
        std::swap( m_line[1].lead, m_line[1].tail );
    }

    for( int k = 0; k < m_lines; ++k )
        collectLine( -1, plain[k], m_line[k] );

    if( m_mode == TuneMode::SKEW )
    {
        m_beside = p.baseLineCoupled;
        m_line[1].lengthNow = m_line[1].lengthStraight
                = m_line[1].net > 0 ? RoutedLength( m_board, m_line[1].net, m_rules.viaHeight ).Total() : 0.0;

        const Path& pts = m_line[0].pts;
        const int   seg = m_line[0].selected;
        const int   beside = trackBeside( pts[(size_t) seg], pts[(size_t) seg + 1], m_line[1].net, 0.02 );

        if( m_line[1].net > 0 && beside >= 0 )
        {
            Line other;
            other.net = m_line[1].net;
            collectLine( beside, {}, other );
            m_beside = other.pts;
        }
    }

    // the distance the two keep for the longest way
    for( size_t i = 0; pair && i + 1 < plain[0].size(); ++i )
    {
        const Frame f( plain[0][i], plain[0][i + 1] );

        for( size_t j = 0; j + 1 < plain[1].size(); ++j )
        {
            const Pt &   a = plain[1][j], &b = plain[1][j + 1];
            const double common = std::min( f.Along( b ), f.length ) - std::max( f.Along( a ), 0.0 );

            if( std::fabs( f.Across( b ) - f.Across( a ) ) < PARALLEL && common > longest )
            {
                longest = common;
                m_apart = std::fabs( f.Across( a ) );
            }
        }
    }

    return true;
}


void Tuner::makeStretches()
{
    const Path& pts = m_line[0].pts;

    for( size_t i = 0; i + 1 < pts.size(); ++i )
    {
        const Frame f( pts[i], pts[i + 1] );

        if( m_lines == 1 )
        {
            m_stretches.push_back( { { (int) i, -1 }, f, { 0, 0 } } );
            continue;
        }

        const Path& other = m_line[1].pts;

        for( size_t j = 0; j + 1 < other.size(); ++j )
        {
            const double x0 = f.Along( other[j] ), x1 = f.Along( other[j + 1] );
            const double y0 = f.Across( other[j] ), y1 = f.Across( other[j + 1] ), y = ( y0 + y1 ) / 2;
            const double from = std::max( x0, 0.0 ), to = std::min( x1, f.length );

            if( std::fabs( y1 - y0 ) > PARALLEL || std::fabs( std::fabs( y ) - m_apart ) > 0.002 || to - from < TOUCH )
                continue;

            if( (int) i == m_line[0].selected && (int) j == m_line[1].selected )
                m_selected = (int) m_stretches.size();

            m_stretches.push_back( { { (int) i, (int) j }, Frame( f.At( from, y / 2 ), f.At( to, y / 2 ) ), { -y / 2, y / 2 } } );
        }
    }

    if( m_lines == 1 )
        m_selected = m_line[0].selected;
}


double Tuner::clearance() const
{
    return std::max( m_rules.ClassOf( m_line[0].net ).clearance, m_rules.minClearance );
}


/// Of the corners on the middle line of a pair, so that the inner track's corners are round too.
double Tuner::leastRadius() const
{
    return m_lines == 2 ? ( m_apart + m_width ) / 2 : 0.0;
}


double Tuner::longer() const
{
    return m_lines == 2 ? std::max( m_line[0].lengthStraight, m_line[1].lengthStraight ) : m_line[0].lengthStraight;
}


/// The tracks in a row with a track, or with the plain line of the pattern (aTrack -1).
void Tuner::collectLine( int aTrack, const Path& aPattern, Line& aLine ) const
{
    std::unordered_map<uint64_t, std::vector<int>> ends;
    std::unordered_set<uint64_t>                   fixed; // joints with an arc or a via
    const std::unordered_set<int>                  members( aLine.tracks.begin(), aLine.tracks.end() );
    const std::unordered_set<int>                  memberArcs( aLine.arcs.begin(), aLine.arcs.end() );

    for( size_t i = 0; i < m_board.tracks.size(); ++i )
    {
        const Track& t = m_board.tracks[i];

        if( t.net != aLine.net || t.layer != m_layer || dist( t.start, t.end ) < NM || members.count( (int) i ) )
            continue;

        ends[key( t.start )].push_back( (int) i );
        ends[key( t.end )].push_back( (int) i );
    }

    for( size_t i = 0; i < m_board.arcs.size(); ++i )
    {
        const ArcTrack& a = m_board.arcs[i];

        if( a.net == aLine.net && a.layer == m_layer && !memberArcs.count( (int) i ) )
        {
            fixed.insert( key( a.start ) );
            fixed.insert( key( a.end ) );
        }
    }

    for( const Via& v : m_board.vias )
    {
        if( v.net == aLine.net )
            fixed.insert( key( v.pos ) );
    }

    Piece first;
    first.track = aTrack;
    first.pts = aTrack < 0 ? aPattern : Path { m_board.tracks[(size_t) aTrack].start, m_board.tracks[(size_t) aTrack].end };

    const double            width = aTrack < 0 ? m_width : m_board.tracks[(size_t) aTrack].width;
    std::unordered_set<int> used { aTrack };
    aLine.pieces = { first };

    for( bool forward : { true, false } )
    {
        int cur = aTrack;
        Pt  p = forward ? first.pts.back() : first.pts.front();

        while( true )
        {
            const std::vector<int>& at = ends[key( p )];

            if( at.size() != ( cur < 0 ? 1u : 2u ) || fixed.count( key( p ) ) )
                break;

            const int    next = at[0] == cur ? at.back() : at[0];
            const Track& n = m_board.tracks[(size_t) next];

            if( std::fabs( n.width - width ) > NM || n.tuning || n.locked || !used.insert( next ).second )
                break;

            const Pt from = p;
            p = key( n.start ) == key( p ) ? n.end : n.start;

            Piece piece;
            piece.track = next;
            piece.pts = forward ? Path { from, p } : Path { p, from };
            aLine.pieces.insert( forward ? aLine.pieces.end() : aLine.pieces.begin(), piece );
            cur = next;
        }
    }

    finishLine( aLine );

    // begin where the longest segment of the chosen piece is
    double longest = -1;

    for( const Piece& piece : aLine.pieces )
    {
        for( size_t i = 0; i + 1 < aLine.pts.size() && piece.track == aTrack; ++i )
        {
            const double common = std::min( piece.to - aLine.tail, aLine.at[i + 1] ) - std::max( piece.from + aLine.lead, aLine.at[i] );

            if( common > longest + NM )
            {
                longest = common;
                aLine.selected = (int) i;
            }
        }
    }
}


/// The corners of the pieces in a row; pieces in one direction are one segment.
void Tuner::finishLine( Line& aLine ) const
{
    Path& pts = aLine.pts;
    pts = { aLine.pieces.front().pts.front() };

    for( const Piece& piece : aLine.pieces )
    {
        for( size_t i = 1; i < piece.pts.size(); ++i )
        {
            const Pt b = piece.pts[i];

            if( pts.size() > 1 )
            {
                const Pt& from = pts[pts.size() - 2];
                const Pt& a = pts.back();
                double    l0 = dist( from, a ), l1 = dist( a, b );
                double    cross = ( a.x - from.x ) * ( b.y - a.y ) - ( a.y - from.y ) * ( b.x - a.x );
                double    dot = ( a.x - from.x ) * ( b.x - a.x ) + ( a.y - from.y ) * ( b.y - a.y );

                // the joint is within a nanometre of the straight line
                if( dot > 0 && std::fabs( cross ) / ( l0 + l1 ) < NM )
                {
                    pts.back() = b;
                    continue;
                }
            }

            pts.push_back( b );
        }
    }

    aLine.at = { 0.0 };

    for( size_t i = 0; i + 1 < pts.size(); ++i )
        aLine.at.push_back( aLine.at.back() + dist( pts[i], pts[i + 1] ) );

    double along = 0;

    for( Piece& piece : aLine.pieces )
    {
        piece.from = along;

        for( size_t i = 0; i + 1 < piece.pts.size(); ++i )
            along += dist( piece.pts[i], piece.pts[i + 1] );

        piece.to = along;
    }
}


/// The line between two places on it. The ends of its pieces are given exactly.
Path Tuner::slice( const Line& aLine, double aFrom, double aTo ) const
{
    auto place = [&]( double x )
    {
        for( const Piece& p : aLine.pieces )
        {
            if( std::fabs( x - p.from ) < 2 * NM )
                return p.pts.front();

            if( std::fabs( x - p.to ) < 2 * NM )
                return p.pts.back();
        }

        size_t i = 0;

        while( i + 2 < aLine.pts.size() && aLine.at[i + 1] < x )
            ++i;

        return snapNm( Frame( aLine.pts[i], aLine.pts[i + 1] ).At( x - aLine.at[i], 0 ) );
    };

    Path out { place( aFrom ) };

    for( size_t i = 0; i < aLine.pts.size(); ++i )
    {
        if( aLine.at[i] > aFrom + 2 * NM && aLine.at[i] < aTo - 2 * NM )
            out.push_back( aLine.pts[i] );
    }

    out.push_back( place( aTo ) );
    return out;
}


TuneOptions Tuner::Defaults() const
{
    TuneOptions o;

    if( m_pattern >= 0 )
    {
        const TuningPattern& p = m_board.tuningPatterns[(size_t) m_pattern];
        o.minAmplitude = p.minAmplitude;
        o.maxAmplitude = p.maxAmplitude;
        o.spacing = p.spacing;
        o.cornerPercent = p.cornerPercent;
        o.side = !p.singleSided ? 0 : p.left ? -1 : 1;
    }
    else
    {
        o.spacing = std::max( { 0.6, 3.0 * m_width + m_apart, m_width + m_apart + clearance() } );
        o.spacing = std::ceil( o.spacing * 20.0 - 1e-9 ) / 20.0;
        o.minAmplitude = std::max( { 0.2, o.spacing / 2.0, 2.0 * leastRadius() } ) - m_apart / 2;
        o.minAmplitude = std::ceil( o.minAmplitude * 20.0 - 1e-9 ) / 20.0;
        o.maxAmplitude = std::max( 1.0, 2.0 * o.spacing );
    }

    if( m_mode == TuneMode::SKEW )
        o.target = m_line[1].lengthNow;
    else if( m_mode == TuneMode::PAIR )
        o.target = std::max( m_line[0].lengthNow, m_line[1].lengthNow );
    else
        o.target = m_line[0].lengthNow;

    // too short for a rule: the length it asks for
    RuleLimits rule;

    if( m_mode != TuneMode::SKEW && LengthLimits( m_board, m_rules, m_line[0].net, m_layer, rule ) && rule.min > o.target )
    {
        if( rule.opt >= rule.min )
            o.target = rule.opt;
        else
            o.target = rule.max > rule.min ? ( rule.min + rule.max ) / 2 : rule.min + 0.01;
    }

    return o;
}


/// One bump with its rounded corners, from the line and back to it, for a track that runs beside the
/// middle line at aOffset (to its right).
Path Tuner::bumpPath( const Frame& f, double x, int aSide, double s, double a, double r, double aOffset ) const
{
    const double q = aOffset * aSide; // outwards: wider legs, a higher top
    Path         p { f.At( x - r, aOffset ) };

    auto corner = [&]( double cx, double cy, double fromX, double fromY, double toX, double toY, double radius )
    {
        Pt     from = f.At( fromX, aSide * fromY ), to = f.At( toX, aSide * toY ), c = f.At( cx, aSide * cy );
        Pt     m( ( from.x + to.x ) / 2 - c.x, ( from.y + to.y ) / 2 - c.y );
        double l = std::hypot( m.x, m.y );

        if( radius < 1e-4 )
            p.push_back( to );
        else
            ArcToPoints( p, from, Pt( c.x + m.x / l * radius, c.y + m.y / l * radius ), to, ARC_ERR );
    };

    corner( x - r, r, x - r, q, x - q, r, r - q );
    corner( x + r, a - r, x - q, a - r, x + r, a + q, r + q );
    corner( x + s - r, a - r, x + s - r, a + q, x + s + q, a - r, r + q );
    corner( x + s + r, r, x + s + q, r, x + s + r, q, r - q );
    return p;
}


/// Is there room for a bump, and aSpare more around what is new? Its feet lie on the line that is there
/// already, often at the least distance from the other track of the pair.
bool Tuner::bumpClear( int aWhich, const Frame& f, int aSide, double aOffset, const Path& aPath, double aSpare ) const
{
    const int net = m_line[aWhich].net;
    Path      raised;

    for( const Pt& p : aPath )
    {
        if( ( f.Across( p ) - aOffset ) * aSide > 2 * aSpare )
            raised.push_back( p );
    }

    return m_check->Clear( strokeShape( aPath, m_width / 2, m_layer, net ) )
           && ( raised.size() < 2 || m_check->Clear( strokeShape( raised, m_width / 2 + aSpare, m_layer, net ) ) );
}


/// How high a bump may get here; 0 = there is no room.
double Tuner::room( const TuneOptions& o, double r, int aStretch, double x, int aSide,
                    const std::vector<Bump>& aPlaced ) const
{
    const Stretch& st = m_stretches[(size_t) aStretch];
    const Frame&   f = st.centre;
    const double   s = o.spacing, w2 = m_width / 2, half = ( m_width + m_apart ) / 2;
    const double   gap = std::min( s - 2 * half, clearance() ); // to the rest of the line

    // the piece of the line that goes must not be what other copper of the net joins
    for( int k = 0; k < m_lines; ++k )
    {
        const Path piece { f.At( x - r, st.offset[k] ), f.At( x + s + r, st.offset[k] ) };

        if( m_check->Touches( strokeShape( piece, w2, m_layer, m_line[k].net ), TOUCH ) )
            return 0.0;
    }

    double best = 0.0;

    for( double a = o.minAmplitude;; a = std::min( a + STEP, o.maxAmplitude ) )
    {
        bool clear = true;

        for( int k = 0; k < m_lines && clear; ++k )
            clear = bumpClear( k, f, aSide, st.offset[k], bumpPath( f, x, aSide, s, a, r, st.offset[k] ), SPARE );

        if( !clear )
            break;

        double y = a * aSide;
        Path   u { f.At( x, r * aSide ), f.At( x, y ), f.At( x + s, y ), f.At( x + s, r * aSide ) };

        for( int k = 0; k < m_lines; ++k )
        {
            const Path& line = m_line[k].pts;

            for( size_t i = 0; i + 1 < line.size() && clear; ++i )
            {
                // the line itself, and what goes away to the other side after a corner
                if( (int) i == st.segment[k]
                    || std::max( f.Across( line[i] ) * aSide, f.Across( line[i + 1] ) * aSide ) <= m_apart / 2 + NM )
                    continue;

                clear = pathDistance( u, line[i], line[i + 1] ) - half - w2 >= gap - NM;
            }
        }

        for( const Bump& b : aPlaced )
        {
            if( b.stretch == aStretch || !clear )
                continue;

            const Frame& g = m_stretches[(size_t) b.stretch].centre;
            Path         v { g.At( b.at, 0 ), g.At( b.at, b.room * b.side ), g.At( b.at + s, b.room * b.side ), g.At( b.at + s, 0 ) };

            for( size_t k = 0; k + 1 < v.size() && clear; ++k )
                clear = pathDistance( u, v[k], v[k + 1] ) - 2 * half >= gap - NM;
        }

        if( !clear )
            break;

        best = a;

        if( a >= o.maxAmplitude - 1e-9 )
            break;
    }

    return best;
}


/// As many bumps as fit on a stretch between two places.
void Tuner::fill( const TuneOptions& o, double r, int aStretch, double aFrom, double aTo, int aFirstSide,
                  std::vector<Bump>& aBumps ) const
{
    const std::vector<Bump> placed = aBumps;
    double                  x = aFrom + r, lastEnd = 0;
    int                     lastSide = 0;

    // a metre without room, or many metres of bumps: longer than any board needs
    for( int tries = 0; x + o.spacing + r <= aTo + 1e-9 && tries < 20000; ++tries )
    {
        const bool joined = lastSide != 0 && x - lastEnd < 1e-9;
        Bump       best;

        for( int side : { aFirstSide, -aFirstSide } )
        {
            if( o.side != 0 && side != o.side )
                continue;

            // neighbours on one side keep the spacing, on both sides they share a leg
            if( lastSide == side && x - lastEnd < o.spacing - 1e-9 )
                continue;

            if( lastSide == -side && !joined && x - lastEnd < 2 * r - 1e-9 )
                continue;

            double a = room( o, r, aStretch, x, side, placed );

            if( a > best.room + 1e-9 )
                best = { aStretch, x, side, a };
        }

        if( best.room > 0 )
        {
            aBumps.push_back( best );
            lastSide = best.side;
            lastEnd = x + o.spacing;
            x = o.side == 0 ? lastEnd : lastEnd + o.spacing;
        }
        else
        {
            x += STEP;
        }
    }
}


/// What the first aCount bumps add to the length when none is higher than aAmplitude.
double Tuner::extra( const std::vector<Bump>& aBumps, size_t aCount, double aAmplitude, double aRadius,
                     double aSpacing ) const
{
    auto joined = [&]( size_t i ) // to the one before it
    {
        return i > 0 && i < aCount && aBumps[i].stretch == aBumps[i - 1].stretch
               && std::fabs( aBumps[i].at - aBumps[i - 1].at ) < aSpacing + 1e-9;
    };

    double sum = 0;

    for( size_t i = 0; i < aCount; ++i )
    {
        double a = std::min( aAmplitude, aBumps[i].room );
        double r = std::min( aRadius, a / 2 );
        int    corners = 2 + ( joined( i ) ? 0 : 1 ) + ( joined( i + 1 ) ? 0 : 1 );
        sum += 2 * a - corners * CORNER * r;
    }

    return sum;
}


void Tuner::build( const std::vector<Bump>& aBumps, double aAmplitude, double aRadius, TuneResult& R ) const
{
    double first = 1e300;

    for( const Bump& b : aBumps )
    {
        double at = b.stretch * 1e6 + b.at;

        if( at < first )
            R.leftFirst = b.side < 0;

        first = std::min( first, at );
    }

    for( int k = 0; k < m_lines; ++k )
        buildLine( k, aBumps, aAmplitude, aRadius, R );

    if( m_pattern >= 0 )
        R.oldPattern = m_pattern;

    if( m_mode != TuneMode::SKEW || m_beside.size() < 2 )
        return;

    // the part of the other track along the pattern
    struct Place
    {
        size_t segment = 0;
        double along = 0, off = 1e300;
        Pt     at;
    };

    auto nearest = [&]( const Pt& p )
    {
        Place best;

        for( size_t i = 0; i + 1 < m_beside.size(); ++i )
        {
            const Frame  f( m_beside[i], m_beside[i + 1] );
            const double x = std::clamp( f.Along( p ), 0.0, f.length );
            const Pt     q = f.At( x, 0 );

            if( dist( p, q ) < best.off - NM )
                best = { i, x, dist( p, q ), q };
        }

        return best;
    };

    Place from = nearest( R.baseLine.front() ), to = nearest( R.baseLine.back() );
    const bool turned = std::make_pair( to.segment, to.along ) < std::make_pair( from.segment, from.along );

    if( turned )
        std::swap( from, to );

    R.partnerLine = { snapNm( from.at ) };

    for( size_t i = from.segment + 1; i <= to.segment; ++i )
        R.partnerLine.push_back( m_beside[i] );

    R.partnerLine.push_back( snapNm( to.at ) );

    if( turned )
        std::reverse( R.partnerLine.begin(), R.partnerLine.end() );
}


/// The new tracks of one net, along its own line.
void Tuner::buildLine( int aWhich, const std::vector<Bump>& aBumps, double aAmplitude, double aRadius,
                       TuneResult& R ) const
{
    const Line&  line = m_line[aWhich];
    const double s = R.options.spacing;
    Path&        path = aWhich ? R.partnerPath : R.path;
    double       from = 1e300, to = -1e300, gone = 0, made = 0;

    // the pattern: from a little before the first bump to a little after the last one
    for( const Bump& b : aBumps )
    {
        const Stretch& st = m_stretches[(size_t) b.stretch];
        const int      seg = st.segment[aWhich];
        const double   r = std::min( aRadius, std::min( aAmplitude, b.room ) / 2 );
        const Frame    own( line.pts[(size_t) seg], line.pts[(size_t) seg + 1] );

        auto along = [&]( double x )
        {
            const double l = std::clamp( own.Along( st.centre.At( std::clamp( x, 0.0, st.centre.length ), st.offset[aWhich] ) ),
                                         0.0, own.length );
            return line.at[(size_t) seg] + l;
        };

        from = std::min( from, along( b.at - r - s ) );
        to = std::max( to, along( b.at + s + r + s ) );
    }

    // what goes: the pattern, and the tracks that the new one covers
    std::vector<const Piece*> old;

    for( const Piece& p : line.pieces )
    {
        if( p.track < 0 && aBumps.empty() )
        {
            from = p.from;
            to = p.to;
        }
    }

    for( const Piece& p : line.pieces )
    {
        if( p.track >= 0 && ( aBumps.empty() || p.to < from + 2 * NM || p.from > to - 2 * NM ) )
            continue;

        old.push_back( &p );

        if( p.track >= 0 )
        {
            R.oldTracks.push_back( p.track );
            gone += p.to - p.from;
        }
    }

    for( int t : line.tracks )
        gone += dist( m_board.tracks[(size_t) t].start, m_board.tracks[(size_t) t].end );

    for( int i : line.arcs )
        gone += ArcTrackLength( m_board.arcs[(size_t) i].start, m_board.arcs[(size_t) i].mid, m_board.arcs[(size_t) i].end );

    R.oldTracks.insert( R.oldTracks.end(), line.tracks.begin(), line.tracks.end() );
    R.oldArcs.insert( R.oldArcs.end(), line.arcs.begin(), line.arcs.end() );

    auto newTrack = [&]( const Pt& a, const Pt& b )
    {
        NewTrack t;
        t.start = a;
        t.end = b;
        t.width = m_width;
        t.layer = m_layer;
        t.net = line.net;
        made += dist( a, b );
        return t;
    };

    for( const Piece* p : old )
    {
        for( const auto& [a, b] : { std::make_pair( p->from, std::min( p->to, from ) ),
                                    std::make_pair( std::max( p->from, to ), p->to ) } )
        {
            if( b - a < 2 * NM )
                continue;

            const Path rest = slice( line, a, b );

            for( size_t i = 0; i + 1 < rest.size(); ++i )
                R.rest.push_back( newTrack( rest[i], rest[i + 1] ) );
        }
    }

    const Path base = slice( line, from, to );
    ( aWhich ? R.partnerLine : R.baseLine ) = base;
    Pt last = base.front();
    path.push_back( last );

    auto lineTo = [&]( const Pt& aPoint )
    {
        Pt p = snapNm( aPoint );

        if( dist( last, p ) < NM / 2 )
            return;

        R.tracks.push_back( newTrack( last, p ) );
        path.push_back( p );
        last = p;
    };

    auto arcTo = [&]( const Pt& aCentre, const Pt& aEnd, double r )
    {
        Pt p = snapNm( aEnd );

        // a few nanometres are not worth an arc
        if( r < 1e-4 )
        {
            lineTo( aEnd );
            return;
        }

        Pt     m( ( last.x + p.x ) / 2 - aCentre.x, ( last.y + p.y ) / 2 - aCentre.y );
        double l = std::hypot( m.x, m.y );
        NewArc a;
        a.start = last;
        a.mid = snapNm( Pt( aCentre.x + m.x / l * r, aCentre.y + m.y / l * r ) );
        a.end = p;
        a.width = m_width;
        a.layer = m_layer;
        a.net = line.net;
        R.arcs.push_back( a );
        made += ArcTrackLength( a.start, a.mid, a.end );
        ArcToPoints( path, a.start, a.mid, a.end, 0.002 );
        last = p;
    };

    for( int seg = 0; seg + 1 < (int) line.pts.size(); ++seg )
    {
        for( size_t n = 0; n < m_stretches.size(); ++n )
        {
            const Stretch& st = m_stretches[n];

            if( st.segment[aWhich] != seg )
                continue;

            const Frame&      f = st.centre;
            std::vector<Bump> here;

            for( const Bump& b : aBumps )
            {
                if( b.stretch == (int) n )
                    here.push_back( b );
            }

            for( size_t i = 0; i < here.size(); ++i )
            {
                const Bump&  b = here[i];
                const bool   before = i > 0 && b.at - here[i - 1].at < s + 1e-9;
                const bool   after = i + 1 < here.size() && here[i + 1].at - b.at < s + 1e-9;
                const double a = std::min( aAmplitude, b.room );
                const double r = std::min( aRadius, a / 2 );
                const double x = b.at, d = b.side;
                const double q = st.offset[aWhich] * d; // outwards from the middle line

                if( !before )
                {
                    lineTo( f.At( x - r, d * q ) );
                    arcTo( f.At( x - r, d * r ), f.At( x - q, d * r ), r - q );
                }

                lineTo( f.At( x - q, d * ( a - r ) ) );
                arcTo( f.At( x + r, d * ( a - r ) ), f.At( x + r, d * ( a + q ) ), r + q );
                lineTo( f.At( x + s - r, d * ( a + q ) ) );
                arcTo( f.At( x + s - r, d * ( a - r ) ), f.At( x + s + q, d * ( a - r ) ), r + q );

                if( !after )
                {
                    lineTo( f.At( x + s + q, d * r ) );
                    arcTo( f.At( x + s + r, d * r ), f.At( x + s + r, d * q ), r - q );
                }
            }
        }

        // the corner, if the pattern goes on after it
        if( line.at[(size_t) seg + 1] > from + 2 * NM && line.at[(size_t) seg + 1] < to - 2 * NM )
            lineTo( line.pts[(size_t) seg + 1] );
    }

    lineTo( base.back() );
    ( aWhich ? R.partnerNew : R.lengthNew ) = line.lengthNow - gone + made;
}


TuneResult Tuner::Plan( const TuneOptions& aOptions ) const
{
    TuneResult R;
    R.options = aOptions;
    R.mode = m_mode;
    R.net = m_line[0].net;
    R.partner = m_line[1].net;
    R.layer = m_layer;
    R.width = m_width;
    R.gap = m_lines == 2 ? m_apart - m_width : 0.0;
    R.target = aOptions.target;
    R.lengthNow = R.lengthNew = m_line[0].lengthNow;
    R.partnerNow = R.partnerNew = m_line[1].lengthNow;

    if( !m_error.empty() )
    {
        R.message = m_error;
        return R;
    }

    // KiCad measures the bumps of a pair from the track on the inside; here it is the middle line
    TuneOptions  o = aOptions;
    const double least = leastRadius(), inside = m_lines == 2 ? m_apart / 2 : 0.0;
    o.spacing = std::max( o.spacing, m_width + m_apart + clearance() );
    o.cornerPercent = std::clamp( o.cornerPercent, 0, 100 );
    o.minAmplitude = std::max( { o.minAmplitude + inside, 0.01, 2 * least } );
    o.maxAmplitude = std::max( o.maxAmplitude + inside, o.minAmplitude );
    o.side = o.side > 0 ? 1 : o.side < 0 ? -1 : 0;
    R.options = o;
    R.options.minAmplitude -= inside;
    R.options.maxAmplitude -= inside;

    const double r = std::max( std::min( o.spacing * o.cornerPercent / 200.0, o.minAmplitude / 2 ), least );
    const double need = o.target - longer();

    if( need < NM )
    {
        // nothing to add; an old pattern still goes
        R.reached = need > -0.001;

        if( m_pattern >= 0 )
        {
            build( {}, 0, 0, R );
            R.ok = true;
        }

        if( !R.reached )
            R.message = TrF( "The net is already {0} mm long without a pattern", { FormatNumber( std::round( longer() * 1e4 ) / 1e4 ) } );
        else if( m_mode == TuneMode::SKEW && m_pattern < 0 )
            R.message = Tr( "Both tracks of the pair are equally long already" );

        return R;
    }

    // the selected stretch first, then its neighbours on both sides
    std::vector<int> order;
    const int        stretches = (int) m_stretches.size();

    for( int d = 0; d < stretches; ++d )
    {
        if( m_selected + d < stretches )
            order.push_back( m_selected + d );

        if( d > 0 && m_selected - d >= 0 )
            order.push_back( m_selected - d );
    }

    std::vector<Bump> bumps;
    int               side = o.side != 0 ? o.side : 1;

    auto enough = [&]() { return extra( bumps, bumps.size(), o.maxAmplitude, r, o.spacing ) >= need; };

    auto add = [&]( int aStretch, double aFrom, double aTo )
    {
        std::vector<Bump> one = bumps, other = bumps;
        fill( o, r, aStretch, aFrom, aTo, side, one );

        if( o.side == 0 )
            fill( o, r, aStretch, aFrom, aTo, -side, other );

        bumps = extra( other, other.size(), o.maxAmplitude, r, o.spacing )
                                > extra( one, one.size(), o.maxAmplitude, r, o.spacing ) + 1e-9
                        ? other
                        : one;
    };

    for( int stretch : order )
    {
        const Frame& f = m_stretches[(size_t) stretch].centre;
        double       from = 0;

        // a pattern stays where it is, as long as there is room
        if( m_pattern >= 0 )
        {
            const Path& base = m_board.tuningPatterns[(size_t) m_pattern].baseLine;

            for( const Pt& p : { base.front(), base.back() } )
            {
                const double x = f.Along( p ), y = std::fabs( f.Across( p ) );

                if( x > 0 && x < f.length && y < m_apart / 2 + TOUCH && ( from == 0 || x < from ) )
                    from = x;
            }

            // the end of the base line only: it came from the segment before
            if( from > 0 && std::fabs( f.Along( base.front() ) - from ) > TOUCH && std::fabs( f.Along( base.back() ) - from ) < TOUCH
                && std::fabs( f.Across( base.front() ) ) > m_apart / 2 + TOUCH )
                from = 0;
        }

        const size_t before = bumps.size();
        add( stretch, from, f.length );

        if( from > 0 && !enough() )
        {
            const double first = bumps.size() > before ? bumps[before].at : f.length;
            add( stretch, 0, bumps.size() > before ? first - std::max( o.spacing - r, r ) : f.length );
        }

        if( enough() )
            break;
    }

    size_t count = 0;
    double most = 0, height = 0;

    // the search tried some heights only: a bump that does not fit at the height it gets is made
    // lower, or left out
    for( bool again = true; again; )
    {
        for( count = 0; count < bumps.size() && extra( bumps, count, o.maxAmplitude, r, o.spacing ) < need; )
            ++count;

        most = extra( bumps, count, o.maxAmplitude, r, o.spacing );
        height = o.maxAmplitude;

        if( most > need )
        {
            double low = 2 * least;

            for( int i = 0; i < 60; ++i )
            {
                double mid = ( low + height ) / 2;
                ( extra( bumps, count, mid, r, o.spacing ) < need ? low : height ) = mid;
            }
        }

        again = false;

        for( size_t i = 0; i < count && !again; ++i )
        {
            Bump&  b = bumps[i];
            double a = std::min( height, b.room );
            bool   clear = true;

            for( int k = 0; k < m_lines && clear; ++k )
            {
                const Stretch& st = m_stretches[(size_t) b.stretch];
                Path           p = bumpPath( st.centre, b.at, b.side, o.spacing, a, std::min( r, a / 2 ), st.offset[k] );
                clear = bumpClear( k, st.centre, b.side, st.offset[k], p, SPARE / 2 );
            }

            if( clear )
                continue;

            b.room = a - STEP;
            again = true;

            if( b.room < o.minAmplitude )
                bumps.erase( bumps.begin() + (long) i );
        }
    }

    if( bumps.empty() )
    {
        R.message = Tr( "There is no room for meanders on this line" );
        return R;
    }

    // the inner track of a pair needs its corners: a bump has a least height
    if( m_lines == 2 && extra( bumps, count, 2 * least, r, o.spacing ) > need )
    {
        if( count == 1 )
        {
            R.message = TrF( "One meander makes the pair at least {0} mm longer",
                             { FormatNumber( std::ceil( extra( bumps, 1, 2 * least, r, o.spacing ) * 1e3 ) / 1e3 ) } );
            return R;
        }

        // one less and higher; if they cannot be that high, a hair too long is better than too short
        if( extra( bumps, count - 1, o.maxAmplitude, r, o.spacing ) >= need
            || extra( bumps, count, 2 * least, r, o.spacing ) - need > TOLERANCE )
        {
            --count;
            height = o.maxAmplitude;
            most = extra( bumps, count, height, r, o.spacing );

            for( double low = 2 * least; most > need && height - low > 1e-12; )
            {
                const double mid = ( low + height ) / 2;
                ( extra( bumps, count, mid, r, o.spacing ) < need ? low : height ) = mid;
            }
        }
        else
        {
            height = 2 * least;
            most = extra( bumps, count, height, r, o.spacing );
        }
    }

    bumps.resize( count );
    std::sort( bumps.begin(), bumps.end(), []( const Bump& a, const Bump& b )
               { return std::make_pair( a.stretch, a.at ) < std::make_pair( b.stretch, b.at ); } );
    build( bumps, height, r, R );
    R.bumps = (int) count;
    R.reached = most >= need;

    // the search looked at the outlines; now every new piece itself
    const double w2 = m_width / 2;

    for( const NewArc& a : R.arcs )
    {
        Path p;
        ArcToPoints( p, a.start, a.mid, a.end, ARC_ERR );

        if( !m_check->Clear( strokeShape( p, w2, m_layer, a.net ) ) )
            R.message = Tr( "There is no room for meanders on this line" );
    }

    for( const NewTrack& t : R.tracks )
    {
        bool plain = false; // a piece of the line itself was there before

        const Path& line = m_line[t.net == m_line[0].net ? 0 : 1].pts;

        for( size_t i = 0; i + 1 < line.size() && !plain; ++i )
        {
            plain = PointSegmentDistance( t.start, line[i], line[i + 1] ) < PARALLEL
                    && PointSegmentDistance( t.end, line[i], line[i + 1] ) < PARALLEL;
        }

        if( !plain && !m_check->Clear( strokeShape( { t.start, t.end }, w2, m_layer, t.net ) ) )
            R.message = Tr( "There is no room for meanders on this line" );
    }

    if( !R.message.empty() )
    {
        R.reached = false;
        return R;
    }

    R.ok = true;

    if( !R.reached )
        R.message = TrF( "There is room for {0} mm only",
                         { FormatNumber( std::floor( ( longer() + R.lengthNew - m_line[0].lengthStraight ) * 1e3 ) / 1e3 ) } );

    return R;
}


TuneResult Tuner::Straighten() const
{
    TuneOptions o = Defaults();
    o.target = longer();
    TuneResult R = Plan( o );

    if( m_pattern < 0 )
    {
        R.ok = false;
        R.message = Tr( "This line has no length pattern" );
    }

    return R;
}

} // namespace kp
