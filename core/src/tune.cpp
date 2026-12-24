/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */
#include "tune.h"

#include "i18n.h"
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


double NetTrackLength( const Board& b, int net )
{
    double len = 0;

    for( const Track& t : b.tracks )
    {
        if( t.net == net )
            len += dist( t.start, t.end );
    }

    for( const ArcTrack& a : b.arcs )
    {
        if( a.net == net )
            len += ArcTrackLength( a.start, a.mid, a.end );
    }

    return len;
}


/// A segment of the line with its own axes: along it, and to its right (the way KiCad calls it).
struct Tuner::Frame
{
    Pt     origin, u, n;
    double length = 0.0;

    Frame( const Pt& a, const Pt& b ) :
            origin( a )
    {
        length = dist( a, b );
        u = length > 0 ? Pt( ( b.x - a.x ) / length, ( b.y - a.y ) / length ) : Pt( 1, 0 );
        n = Pt( -u.y, u.x );
    }

    Pt At( double x, double y ) const { return Pt( origin.x + u.x * x + n.x * y, origin.y + u.y * x + n.y * y ); }
};


Tuner::Tuner( const Board& aBoard, const DesignRules& aRules, ItemType aType, int aIndex ) :
        m_board( aBoard ),
        m_rules( aRules )
{
    std::string uuid;
    bool        tuning = false;

    if( aType == ItemType::TRACK && aIndex >= 0 && aIndex < (int) aBoard.tracks.size() )
    {
        const Track& t = aBoard.tracks[(size_t) aIndex];
        m_net = t.net;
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
        m_net = a.net;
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

    if( m_error.empty() && m_net <= 0 )
        m_error = Tr( "This track has no net" );

    if( !m_error.empty() )
        return;

    m_lengthNow = m_lengthStraight = NetTrackLength( aBoard, m_net );

    if( tuning )
    {
        for( size_t i = 0; i < aBoard.tuningPatterns.size() && m_pattern < 0; ++i )
        {
            const std::vector<std::string>& ids = aBoard.tuningPatterns[i].members;

            if( std::find( ids.begin(), ids.end(), uuid ) != ids.end() )
                m_pattern = (int) i;
        }
    }

    if( m_pattern >= 0 ? !usePattern( m_pattern ) : false )
        return;

    if( m_pattern < 0 )
    {
        if( aType != ItemType::TRACK )
        {
            m_error = Tr( "Only straight tracks can be tuned" );
            return;
        }

        collectLine( aIndex );
    }

    BBox area;

    for( const Pt& p : m_line )
        area.add( p );

    std::vector<std::pair<ItemType, int>> own;

    for( int t : m_tracks )
        own.push_back( { ItemType::TRACK, t } );

    for( int a : m_arcs )
        own.push_back( { ItemType::ARC, a } );

    m_check.reset( new TrackCheck( aBoard, aRules, area, 20.0, own ) );
}


Tuner::~Tuner() = default;


bool Tuner::usePattern( int aPattern )
{
    const TuningPattern& p = m_board.tuningPatterns[(size_t) aPattern];

    if( p.mode != "single" )
    {
        m_error = Tr( "Length patterns of differential pairs can only be changed in KiCad" );
        return false;
    }

    std::unordered_set<std::string> ids( p.members.begin(), p.members.end() );
    double                          tuned = 0;

    for( size_t i = 0; i < m_board.tracks.size(); ++i )
    {
        const Track& t = m_board.tracks[i];

        if( !t.uuid.empty() && ids.count( t.uuid ) )
        {
            m_tracks.push_back( (int) i );
            tuned += dist( t.start, t.end );
        }
    }

    for( size_t i = 0; i < m_board.arcs.size(); ++i )
    {
        const ArcTrack& a = m_board.arcs[i];

        if( !a.uuid.empty() && ids.count( a.uuid ) )
        {
            m_arcs.push_back( (int) i );
            tuned += ArcTrackLength( a.start, a.mid, a.end );
        }
    }

    // the base line must begin and end where the pattern's tracks do
    std::unordered_map<uint64_t, int> ends;

    for( int i : m_tracks )
    {
        ++ends[key( m_board.tracks[(size_t) i].start )];
        ++ends[key( m_board.tracks[(size_t) i].end )];
    }

    for( int i : m_arcs )
    {
        ++ends[key( m_board.arcs[(size_t) i].start )];
        ++ends[key( m_board.arcs[(size_t) i].end )];
    }

    for( const Pt& q : p.baseLine )
    {
        if( m_line.empty() || dist( m_line.back(), q ) > NM )
            m_line.push_back( q );
    }

    if( m_line.size() < 2 || ends[key( m_line.front() )] != 1 || ends[key( m_line.back() )] != 1 )
    {
        m_error = Tr( "The tracks of this length pattern were changed by hand; change it in KiCad" );
        return false;
    }

    double base = 0;

    for( size_t i = 0; i + 1 < m_line.size(); ++i )
        base += dist( m_line[i], m_line[i + 1] );

    m_lengthStraight = m_lengthNow - tuned + base;
    return true;
}


void Tuner::collectLine( int aTrack )
{
    std::unordered_map<uint64_t, std::vector<int>> ends;
    std::unordered_set<uint64_t>                   fixed; // joints with an arc or a via

    for( size_t i = 0; i < m_board.tracks.size(); ++i )
    {
        const Track& t = m_board.tracks[i];

        if( t.net != m_net || t.layer != m_layer || dist( t.start, t.end ) < NM )
            continue;

        ends[key( t.start )].push_back( (int) i );
        ends[key( t.end )].push_back( (int) i );
    }

    for( const ArcTrack& a : m_board.arcs )
    {
        if( a.net == m_net && a.layer == m_layer )
        {
            fixed.insert( key( a.start ) );
            fixed.insert( key( a.end ) );
        }
    }

    for( const Via& v : m_board.vias )
    {
        if( v.net == m_net )
            fixed.insert( key( v.pos ) );
    }

    const Track&     first = m_board.tracks[(size_t) aTrack];
    std::vector<int> seq { aTrack };
    Path             pts { first.start, first.end };

    for( int dir = 0; dir < 2; ++dir )
    {
        int cur = aTrack;
        Pt  p = dir == 0 ? first.end : first.start;

        while( seq.size() < m_board.tracks.size() )
        {
            const std::vector<int>& at = ends[key( p )];

            if( at.size() != 2 || fixed.count( key( p ) ) )
                break;

            int          next = at[0] == cur ? at[1] : at[0];
            const Track& n = m_board.tracks[(size_t) next];

            if( next == cur || std::fabs( n.width - m_width ) > NM || n.tuning || n.locked
                || std::find( seq.begin(), seq.end(), next ) != seq.end() )
                break;

            p = key( n.start ) == key( p ) ? n.end : n.start;

            if( dir == 0 )
            {
                seq.push_back( next );
                pts.push_back( p );
            }
            else
            {
                seq.insert( seq.begin(), next );
                pts.insert( pts.begin(), p );
            }

            cur = next;
        }
    }

    // pieces in one direction are one segment
    m_line.push_back( pts[0] );

    for( size_t i = 0; i < seq.size(); ++i )
    {
        const Pt& a = pts[i];
        const Pt& b = pts[i + 1];

        if( i > 0 )
        {
            const Pt& from = m_line[m_line.size() - 2];
            double    l0 = dist( from, a ), l1 = dist( a, b );
            double    cross = ( a.x - from.x ) * ( b.y - a.y ) - ( a.y - from.y ) * ( b.x - a.x );
            double    dot = ( a.x - from.x ) * ( b.x - a.x ) + ( a.y - from.y ) * ( b.y - a.y );

            // the joint is within a nanometre of the straight line
            if( dot > 0 && std::fabs( cross ) / ( l0 + l1 ) < NM )
                m_line.back() = b;
            else
                m_line.push_back( b );
        }
        else
        {
            m_line.push_back( b );
        }

        m_span.push_back( { seq[i], (int) m_line.size() - 2 } );

        if( seq[i] == aTrack )
            m_selected = (int) m_line.size() - 2;
    }

    m_tracks = seq;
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
        double clearance = std::max( m_rules.ClassOf( m_net ).clearance, m_rules.minClearance );
        o.spacing = std::max( { 0.6, 3.0 * m_width, m_width + clearance } );
        o.spacing = std::ceil( o.spacing * 20.0 - 1e-9 ) / 20.0;
        o.minAmplitude = std::max( 0.2, o.spacing / 2.0 );
        o.maxAmplitude = std::max( 1.0, 2.0 * o.spacing );
    }

    o.target = m_lengthNow;
    return o;
}


/// One bump with its rounded corners, from the line and back to it.
Path Tuner::bumpPath( const Frame& f, double x, int aSide, double s, double a, double r ) const
{
    Path p { f.At( x - r, 0 ) };

    auto corner = [&]( double cx, double cy, double fromX, double fromY, double toX, double toY )
    {
        Pt     from = f.At( fromX, aSide * fromY ), to = f.At( toX, aSide * toY ), c = f.At( cx, aSide * cy );
        Pt     m( ( from.x + to.x ) / 2 - c.x, ( from.y + to.y ) / 2 - c.y );
        double l = std::hypot( m.x, m.y );

        if( r < 1e-4 )
            p.push_back( to );
        else
            ArcToPoints( p, from, Pt( c.x + m.x / l * r, c.y + m.y / l * r ), to, ARC_ERR );
    };

    corner( x - r, r, x - r, 0, x, r );
    corner( x + r, a - r, x, a - r, x + r, a );
    corner( x + s - r, a - r, x + s - r, a, x + s, a - r );
    corner( x + s + r, r, x + s, r, x + s + r, 0 );
    return p;
}


/// How high a bump may get here; 0 = there is no room.
double Tuner::room( const TuneOptions& o, double r, int aSegment, double x, int aSide,
                    const std::vector<Bump>& aPlaced ) const
{
    const Frame  f( m_line[(size_t) aSegment], m_line[(size_t) aSegment + 1] );
    const double s = o.spacing, w2 = m_width / 2, gap = s - m_width;

    // the piece of the line that goes must not be what other copper of the net joins
    if( m_check->Touches( strokeShape( { f.At( x - r, 0 ), f.At( x + s + r, 0 ) }, w2, m_layer, m_net ), TOUCH ) )
        return 0.0;

    double best = 0.0;

    for( double a = o.minAmplitude;; a = std::min( a + STEP, o.maxAmplitude ) )
    {
        if( !m_check->Clear( strokeShape( bumpPath( f, x, aSide, s, a, r ), w2 + SPARE, m_layer, m_net ) ) )
            break;

        double y = a * aSide;
        Path   u { f.At( x, r * aSide ), f.At( x, y ), f.At( x + s, y ), f.At( x + s, r * aSide ) };

        bool clear = true;

        for( size_t k = 0; k + 1 < m_line.size() && clear; ++k )
        {
            if( (int) k != aSegment )
                clear = pathDistance( u, m_line[k], m_line[k + 1] ) - m_width >= gap - NM;
        }

        for( const Bump& b : aPlaced )
        {
            if( b.segment == aSegment || !clear )
                continue;

            Frame g( m_line[(size_t) b.segment], m_line[(size_t) b.segment + 1] );
            Path  v { g.At( b.at, 0 ), g.At( b.at, b.room * b.side ), g.At( b.at + s, b.room * b.side ), g.At( b.at + s, 0 ) };

            for( size_t k = 0; k + 1 < v.size() && clear; ++k )
                clear = pathDistance( u, v[k], v[k + 1] ) - m_width >= gap - NM;
        }

        if( !clear )
            break;

        best = a;

        if( a >= o.maxAmplitude - 1e-9 )
            break;
    }

    return best;
}


/// As many bumps as fit on a segment, from its beginning.
void Tuner::fill( const TuneOptions& o, double r, int aSegment, int aFirstSide, std::vector<Bump>& aBumps ) const
{
    const double            length = dist( m_line[(size_t) aSegment], m_line[(size_t) aSegment + 1] );
    const std::vector<Bump> placed = aBumps;
    double                  x = r, lastEnd = 0;
    int                     lastSide = 0;

    // a metre without room, or many metres of bumps: longer than any board needs
    for( int tries = 0; x + o.spacing + r <= length + 1e-9 && tries < 20000; ++tries )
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

            double a = room( o, r, aSegment, x, side, placed );

            if( a > best.room + 1e-9 )
                best = { aSegment, x, side, a };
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
        return i > 0 && i < aCount && aBumps[i].segment == aBumps[i - 1].segment
               && aBumps[i].at - aBumps[i - 1].at < aSpacing + 1e-9;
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
    int from = (int) m_line.size(), to = -1;

    for( const Bump& b : aBumps )
    {
        from = std::min( from, b.segment );
        to = std::max( to, b.segment );
    }

    // a pattern is replaced whole, whatever part of its line has bumps
    if( m_pattern >= 0 || aBumps.empty() )
    {
        from = 0;
        to = (int) m_line.size() - 2;
    }

    double first = 1e300;

    for( const Bump& b : aBumps )
    {
        double at = b.segment * 1e6 + b.at;

        if( at < first )
            R.leftFirst = b.side < 0;

        first = std::min( first, at );
    }

    Pt last = snapNm( m_line[(size_t) from] );
    R.baseLine.assign( m_line.begin() + from, m_line.begin() + to + 2 );
    R.path.push_back( last );

    auto lineTo = [&]( const Pt& aPoint )
    {
        Pt p = snapNm( aPoint );

        if( dist( last, p ) < NM / 2 )
            return;

        NewTrack t;
        t.start = last;
        t.end = p;
        t.width = m_width;
        t.layer = m_layer;
        t.net = m_net;
        R.tracks.push_back( t );
        R.path.push_back( p );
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
        a.net = m_net;
        R.arcs.push_back( a );
        ArcToPoints( R.path, a.start, a.mid, a.end, 0.002 );
        last = p;
    };

    for( int seg = from; seg <= to; ++seg )
    {
        const Frame       f( m_line[(size_t) seg], m_line[(size_t) seg + 1] );
        const double      s = R.options.spacing;
        std::vector<Bump> here;

        for( const Bump& b : aBumps )
        {
            if( b.segment == seg )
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

            if( !before )
            {
                lineTo( f.At( x - r, 0 ) );
                arcTo( f.At( x - r, d * r ), f.At( x, d * r ), r );
            }

            lineTo( f.At( x, d * ( a - r ) ) );
            arcTo( f.At( x + r, d * ( a - r ) ), f.At( x + r, d * a ), r );
            lineTo( f.At( x + s - r, d * a ) );
            arcTo( f.At( x + s - r, d * ( a - r ) ), f.At( x + s, d * ( a - r ) ), r );

            if( !after )
            {
                lineTo( f.At( x + s, d * r ) );
                arcTo( f.At( x + s + r, d * r ), f.At( x + s + r, 0 ), r );
            }
        }

        lineTo( m_line[(size_t) seg + 1] );
    }

    // what goes: the pattern, or the tracks of the segments with bumps
    if( m_pattern >= 0 )
    {
        R.oldTracks = m_tracks;
        R.oldArcs = m_arcs;
        R.oldPattern = m_pattern;
    }
    else
    {
        for( const auto& [track, seg] : m_span )
        {
            if( seg >= from && seg <= to )
                R.oldTracks.push_back( track );
        }
    }

    double gone = 0, made = 0;

    for( int t : R.oldTracks )
        gone += dist( m_board.tracks[(size_t) t].start, m_board.tracks[(size_t) t].end );

    for( int i : R.oldArcs )
    {
        const ArcTrack& a = m_board.arcs[(size_t) i];
        gone += ArcTrackLength( a.start, a.mid, a.end );
    }

    for( const NewTrack& t : R.tracks )
        made += dist( t.start, t.end );

    for( const NewArc& a : R.arcs )
        made += ArcTrackLength( a.start, a.mid, a.end );

    R.lengthNew = m_lengthNow - gone + made;
}


TuneResult Tuner::Plan( const TuneOptions& aOptions ) const
{
    TuneResult R;
    R.options = aOptions;
    R.net = m_net;
    R.layer = m_layer;
    R.width = m_width;
    R.target = aOptions.target;
    R.lengthNow = R.lengthNew = m_lengthNow;

    if( !m_error.empty() )
    {
        R.message = m_error;
        return R;
    }

    TuneOptions& o = R.options;
    double       clearance = std::max( m_rules.ClassOf( m_net ).clearance, m_rules.minClearance );
    o.spacing = std::max( o.spacing, m_width + clearance );
    o.cornerPercent = std::clamp( o.cornerPercent, 0, 100 );
    o.minAmplitude = std::max( o.minAmplitude, 0.01 );
    o.maxAmplitude = std::max( o.maxAmplitude, o.minAmplitude );
    o.side = o.side > 0 ? 1 : o.side < 0 ? -1 : 0;

    const double r = std::min( o.spacing * o.cornerPercent / 200.0, o.minAmplitude / 2 );
    const double need = o.target - m_lengthStraight;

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
            R.message = TrF( "The net is already {0} mm long without a pattern", { FormatNumber( std::round( m_lengthStraight * 1e4 ) / 1e4 ) } );

        return R;
    }

    // the selected segment first, then its neighbours on both sides
    std::vector<int> order;
    const int        segments = (int) m_line.size() - 1;

    for( int d = 0; d < segments; ++d )
    {
        if( m_selected + d < segments )
            order.push_back( m_selected + d );

        if( d > 0 && m_selected - d >= 0 )
            order.push_back( m_selected - d );
    }

    std::vector<Bump> bumps;
    int               side = o.side != 0 ? o.side : 1;

    for( int seg : order )
    {
        std::vector<Bump> one = bumps, other = bumps;
        fill( o, r, seg, side, one );

        if( o.side == 0 )
            fill( o, r, seg, -side, other );

        bumps = extra( other, other.size(), o.maxAmplitude, r, o.spacing )
                                > extra( one, one.size(), o.maxAmplitude, r, o.spacing ) + 1e-9
                        ? other
                        : one;

        if( extra( bumps, bumps.size(), o.maxAmplitude, r, o.spacing ) >= need )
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
            double low = 0;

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
            Frame  f( m_line[(size_t) b.segment], m_line[(size_t) b.segment + 1] );
            Path   p = bumpPath( f, b.at, b.side, o.spacing, a, std::min( r, a / 2 ) );

            if( m_check->Clear( strokeShape( p, m_width / 2 + SPARE / 2, m_layer, m_net ) ) )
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

    bumps.resize( count );
    build( bumps, height, r, R );
    R.bumps = (int) count;
    R.reached = most >= need;

    // the search looked at the outlines; now every new piece itself
    const double w2 = m_width / 2;

    for( const NewArc& a : R.arcs )
    {
        Path p;
        ArcToPoints( p, a.start, a.mid, a.end, ARC_ERR );

        if( !m_check->Clear( strokeShape( p, w2, m_layer, m_net ) ) )
            R.message = Tr( "There is no room for meanders on this line" );
    }

    for( const NewTrack& t : R.tracks )
    {
        bool plain = false; // a piece of the line itself was there before

        for( size_t i = 0; i + 1 < m_line.size() && !plain; ++i )
        {
            plain = PointSegmentDistance( t.start, m_line[i], m_line[i + 1] ) < 1e-5
                    && PointSegmentDistance( t.end, m_line[i], m_line[i + 1] ) < 1e-5;
        }

        if( !plain && !m_check->Clear( strokeShape( { t.start, t.end }, w2, m_layer, m_net ) ) )
            R.message = Tr( "There is no room for meanders on this line" );
    }

    if( !R.message.empty() )
    {
        R.reached = false;
        return R;
    }

    R.ok = true;

    if( !R.reached )
        R.message = TrF( "There is room for {0} mm only", { FormatNumber( std::floor( R.lengthNew * 1e3 ) / 1e3 ) } );

    return R;
}


TuneResult Tuner::Straighten() const
{
    TuneOptions o = Defaults();
    o.target = m_lengthStraight;
    TuneResult R = Plan( o );

    if( m_pattern < 0 )
    {
        R.ok = false;
        R.message = Tr( "This line has no length pattern" );
    }

    return R;
}

} // namespace kp
