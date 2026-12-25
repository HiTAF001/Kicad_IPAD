/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */
#include "shove.h"
#include "i18n.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <set>
#include <utility>

namespace kp
{

namespace
{

constexpr double TAN_22_5 = 0.41421356237309504880;
constexpr double MARGIN = 0.001; ///< kept on top of the clearance when walking around a hull (mm)
constexpr double TOUCH = 1e-6;   ///< gaps below this count as touching (mm)
constexpr int    MAX_LINES = 48;
constexpr int    MAX_STEPS = 160;
constexpr size_t SMOOTH_SPAN = 3; ///< most segments a tidying shortcut replaces
constexpr double JOG = 0.02;      ///< runs shorter than this between two others are folded away (mm)

double cross( const Pt& a, const Pt& b ) { return a.x * b.y - a.y * b.x; }
double dist( const Pt& a, const Pt& b ) { return std::hypot( a.x - b.x, a.y - b.y ); }

Pt snap( const Pt& p ) { return Pt( std::round( p.x * 1e6 ) / 1e6, std::round( p.y * 1e6 ) / 1e6 ); }

double pathLength( const Path& p, size_t aFrom, size_t aTo )
{
    double l = 0;

    for( size_t i = aFrom; i < aTo && i + 1 < p.size(); ++i )
        l += dist( p[i], p[i + 1] );

    return l;
}

bool octilinear( const Pt& a, const Pt& b )
{
    double dx = std::fabs( b.x - a.x ), dy = std::fabs( b.y - a.y );
    return dx < 1e-9 || dy < 1e-9 || std::fabs( dx - dy ) < 1e-9;
}

/// Drop repeated points, points in the middle of a straight run and folds back onto itself.
Path tidy( const Path& aIn )
{
    Path out;

    for( const Pt& p : aIn )
    {
        if( !out.empty() && dist( out.back(), p ) < 1e-7 )
            continue;

        while( out.size() >= 2 )
        {
            Pt u = out.back() - out[out.size() - 2];
            Pt v = p - out.back();
            double lu = std::hypot( u.x, u.y ), lv = std::hypot( v.x, v.y );

            if( std::fabs( cross( u, v ) ) > 1e-9 * lu * lv + 1e-15 )
                break;

            out.pop_back(); // straight on, or back over itself

            if( dist( out.back(), p ) < 1e-7 )
                break;
        }

        if( out.empty() || dist( out.back(), p ) >= 1e-7 )
            out.push_back( p );
    }

    return out;
}

Path convexHull( std::vector<Pt> pts )
{
    std::sort( pts.begin(), pts.end(),
               []( const Pt& a, const Pt& b ) { return a.x < b.x || ( a.x == b.x && a.y < b.y ); } );

    if( pts.size() < 3 )
        return pts;

    Path   h( 2 * pts.size() );
    size_t k = 0;

    for( size_t i = 0; i < pts.size(); ++i )
    {
        while( k >= 2 && cross( h[k - 1] - h[k - 2], pts[i] - h[k - 2] ) <= 1e-12 )
            --k;

        h[k++] = pts[i];
    }

    for( size_t i = pts.size() - 1, lower = k + 1; i-- > 0; )
    {
        while( k >= lower && cross( h[k - 1] - h[k - 2], pts[i] - h[k - 2] ) <= 1e-12 )
            --k;

        h[k++] = pts[i];
    }

    h.resize( k - 1 );
    return h;
}

bool insideConvex( const Path& h, const Pt& p )
{
    for( size_t k = 0; k < h.size(); ++k )
    {
        if( cross( h[( k + 1 ) % h.size()] - h[k], p - h[k] ) <= 1e-9 )
            return false;
    }

    return true;
}

bool segCross( const Pt& p0, const Pt& p1, const Pt& q0, const Pt& q1, double& t, double& s )
{
    Pt     r = p1 - p0, u = q1 - q0;
    double den = cross( r, u );

    if( std::fabs( den ) < 1e-18 )
        return false;

    Pt w = q0 - p0;
    t = cross( w, u ) / den;
    s = cross( w, r ) / den;
    return t >= -1e-12 && t <= 1 + 1e-12 && s >= -1e-12 && s <= 1 + 1e-12;
}

/// A piece of pushing copper: a segment (a == b for a via), its half width and its net.
struct Piece
{
    Pt     a, b;
    double r = 0;
    int    net = 0;
};

CuShape segmentShape( const Pt& a, const Pt& b, double r, int layer, int net = 0 )
{
    CuShape s;
    s.type = ItemType::TRACK;
    s.layer = layer;
    s.net = net;
    Prim p;
    p.kind = Prim::SEGMENT;
    p.a = a;
    p.b = b;
    p.r = r;
    p.Finish();
    s.prims.push_back( p );
    s.Finish();
    return s;
}

BBox grown( BBox b, double d )
{
    b.minX -= d;
    b.minY -= d;
    b.maxX += d;
    b.maxY += d;
    return b;
}

struct Line
{
    std::vector<int> tracks;
    Path             path, orig;
    double           width = 0;
    int              net = 0;
    bool             moved = false;
    std::map<int, double> oldHits; ///< other nets' shapes the original line was already too close to (gap)
    std::set<int>    touching; ///< own net's shapes the original line touches (must stay touched)
};

class Shover
{
public:
    Shover( const Board& aBoard, const CopperIndex& aIndex, int aLayer, const ClearanceRules& aClearance,
            const std::vector<std::pair<ItemType, int>>& aSkip ) :
            m_b( aBoard ),
            m_idx( aIndex ),
            m_layer( aLayer ),
            m_clear( aClearance ),
            m_reach( aClearance.Largest() ),
            m_skip( aSkip )
    {
        for( size_t i = 0; i < m_b.tracks.size(); ++i )
        {
            const Track& t = m_b.tracks[i];

            if( t.layer != m_layer )
                continue;

            m_ends[key( t.start )].push_back( (int) i );
            m_ends[key( t.end )].push_back( (int) i );
            m_maxHalf = std::max( m_maxHalf, t.width / 2 );
        }

        for( const ArcTrack& a : m_b.arcs )
        {
            if( a.layer != m_layer )
                continue;

            m_arcEnds.insert( key( a.start ) );
            m_arcEnds.insert( key( a.end ) );
        }
    }

    ShoveResult Run( int aNet, const std::vector<NewTrack>& aTracks, const std::vector<NewVia>& aVias );

private:
    using Key = std::pair<long long, long long>;

    static Key key( const Pt& p ) { return { std::llround( p.x * 1e6 ), std::llround( p.y * 1e6 ) }; }

    bool skipped( ItemType t, int i ) const
    {
        for( const auto& s : m_skip )
        {
            if( s.first == t && s.second == i )
                return true;
        }

        return false;
    }

    bool padOrViaAt( const Pt& p ) const;
    bool fixedJoint( const Pt& p, const Track& aFrom, int aFromIndex, int& aNext ) const;
    int  lineOf( int aTrack );
    void survey( Line& L );

    double needed( const Line& L, const Piece& q ) const
    {
        return q.r + m_clear.BetweenNets( q.net, L.net ) + L.width / 2;
    }

    bool   hits( const Line& L, const Path& P, const Piece& q, double aExtra = 0 ) const;
    bool   hitsAny( const Line& L, const Path& P, const std::vector<Piece>& aPieces ) const;
    bool   segmentClear( const Line& L, const Pt& a, const Pt& b, const std::vector<Piece>& aPushers ) const;
    bool   fits( const Line& L, const Path& P ) const;

    /// Is new copper aS of line L closer than the clearance to shape aId (aO)? A shape the
    /// original line was already too close to only counts when the gap shrinks further.
    bool worse( const Line& L, int aId, const CuShape& aS, const CuShape& aO ) const
    {
        auto   it = L.oldHits.find( aId );
        double need = it == L.oldHits.end() ? m_clear.Between( aS, aO ) : it->second;
        return ShapeDistanceTo( aS, aO, need ) < need - TOUCH;
    }
    int    trackHits( const Line& L, const Path& P ) const;
    Path   smooth( const Line& L, const Path& P, const std::vector<Piece>& aPushers ) const;
    Path   foldJogs( const Line& L, const Path& P, const std::vector<Piece>& aPushers ) const;
    bool   shove( Line& L, const std::vector<Piece>& aPushers );

    std::vector<Piece> piecesOf( const Line& L ) const
    {
        std::vector<Piece> v;

        for( size_t i = 0; i + 1 < L.path.size(); ++i )
            v.push_back( { L.path[i], L.path[i + 1], L.width / 2, L.net } );

        return v;
    }

    const Board&                               m_b;
    const CopperIndex&                         m_idx;
    int                                        m_layer;
    const ClearanceRules&                      m_clear;
    double                                     m_reach; ///< no clearance is larger
    std::vector<std::pair<ItemType, int>>      m_skip;
    std::map<Key, std::vector<int>>            m_ends;
    std::set<Key>                              m_arcEnds;
    double                                     m_maxHalf = 0;
    std::vector<Line>                          m_lines;
    std::vector<Piece>                         m_route; ///< the new copper (never crossed)
    int                                        m_routeNet = 0;
    std::map<int, int>                         m_lineOf; ///< track -> line (-1: cannot be pushed)
};


bool Shover::padOrViaAt( const Pt& p ) const
{
    BBox box;
    box.minX = p.x - 1e-6;
    box.maxX = p.x + 1e-6;
    box.minY = p.y - 1e-6;
    box.maxY = p.y + 1e-6;
    std::vector<int> ids;
    m_idx.Query( m_layer, box, ids );
    CuShape dot = segmentShape( p, p, 0, m_layer );

    for( int id : ids )
    {
        const CuShape& s = m_idx.Shapes()[(size_t) id];

        if( ( s.type == ItemType::PAD || s.type == ItemType::VIA ) && ShapeDistance( dot, s ) <= TOUCH )
            return true;
    }

    return false;
}


bool Shover::fixedJoint( const Pt& p, const Track& aFrom, int aFromIndex, int& aNext ) const
{
    Key  k = key( p );
    auto it = m_ends.find( k );

    if( it == m_ends.end() || it->second.size() != 2 || m_arcEnds.count( k ) )
        return true;

    int o = it->second[0] == aFromIndex ? it->second[1] : it->second[0];

    if( o == aFromIndex )
        return true;

    const Track& t = m_b.tracks[(size_t) o];

    if( t.net != aFrom.net || std::fabs( t.width - aFrom.width ) > 1e-9 || t.tuning || t.locked
        || skipped( ItemType::TRACK, o ) )
        return true;

    if( padOrViaAt( p ) )
        return true;

    aNext = o;
    return false;
}


void Shover::survey( Line& L )
{
    std::vector<int> ids;

    for( size_t i = 0; i + 1 < L.orig.size(); ++i )
    {
        CuShape seg = segmentShape( L.orig[i], L.orig[i + 1], L.width / 2, m_layer, L.net );
        m_idx.Query( m_layer, grown( seg.box, m_reach + TOUCH ), ids );

        for( int id : ids )
        {
            const CuShape& s = m_idx.Shapes()[(size_t) id];

            if( s.type == ItemType::TRACK
                && std::find( L.tracks.begin(), L.tracks.end(), s.index ) != L.tracks.end() )
                continue;

            double d = ShapeDistance( seg, s );

            if( L.net > 0 && s.net == L.net )
            {
                if( d <= TOUCH )
                    L.touching.insert( id );
            }
            else if( d < m_clear.Between( seg, s ) - TOUCH )
            {
                auto it = L.oldHits.find( id );
                L.oldHits[id] = it == L.oldHits.end() ? d : std::min( it->second, d );
            }
        }
    }
}


int Shover::lineOf( int aTrack )
{
    auto found = m_lineOf.find( aTrack );

    if( found != m_lineOf.end() )
        return found->second;

    const Track& T = m_b.tracks[(size_t) aTrack];
    int          result = -1;

    if( !T.tuning && !T.locked && T.layer == m_layer && !skipped( ItemType::TRACK, aTrack ) )
    {
        std::vector<int> seq{ aTrack };
        Path             pts{ T.start, T.end };
        bool             ring = false;

        for( int dir = 0; dir < 2 && !ring; ++dir )
        {
            int cur = aTrack;
            Pt  p = dir == 0 ? T.end : T.start;

            for( size_t guard = 0; guard < m_b.tracks.size(); ++guard )
            {
                int next = -1;

                if( fixedJoint( p, m_b.tracks[(size_t) cur], cur, next ) )
                    break;

                if( next == aTrack )
                {
                    ring = true;
                    break;
                }

                const Track& N = m_b.tracks[(size_t) next];
                Pt           far = key( N.start ) == key( p ) ? N.end : N.start;

                if( dir == 0 )
                {
                    seq.push_back( next );
                    pts.push_back( far );
                }
                else
                {
                    seq.insert( seq.begin(), next );
                    pts.insert( pts.begin(), far );
                }

                cur = next;
                p = far;
            }
        }

        if( !ring )
        {
            Line L;
            L.tracks = seq;
            L.path = L.orig = pts;
            L.width = T.width;
            L.net = T.net;
            survey( L );
            result = (int) m_lines.size();
            m_lines.push_back( std::move( L ) );
        }
    }

    if( result >= 0 )
    {
        for( int t : m_lines[(size_t) result].tracks )
            m_lineOf[t] = result;
    }
    else
    {
        m_lineOf[aTrack] = -1;
    }

    return result;
}


bool Shover::hits( const Line& L, const Path& P, const Piece& q, double aExtra ) const
{
    double need = needed( L, q ) + aExtra - TOUCH;

    for( size_t i = 0; i + 1 < P.size(); ++i )
    {
        if( SegSegDistance( P[i], P[i + 1], q.a, q.b ) < need )
            return true;
    }

    return false;
}


bool Shover::hitsAny( const Line& L, const Path& P, const std::vector<Piece>& aPieces ) const
{
    for( const Piece& q : aPieces )
    {
        if( hits( L, P, q ) )
            return true;
    }

    return false;
}


/// A new run a-b for line L (while tidying): clear of the pushing copper and of everything else
/// of other nets on the layer, moved lines included.
bool Shover::segmentClear( const Line& L, const Pt& a, const Pt& b, const std::vector<Piece>& aPushers ) const
{
    Path seg{ a, b };

    for( const Piece& q : aPushers )
    {
        if( hits( L, seg, q ) )
            return false;
    }

    if( !( L.net > 0 && L.net == m_routeNet ) )
    {
        for( const Piece& q : m_route )
        {
            if( hits( L, seg, q ) )
                return false;
        }
    }

    CuShape          s = segmentShape( a, b, L.width / 2, m_layer, L.net );
    std::vector<int> ids;
    m_idx.Query( m_layer, grown( s.box, m_reach ), ids );

    for( int id : ids )
    {
        const CuShape& o = m_idx.Shapes()[(size_t) id];

        if( L.net > 0 && o.net == L.net )
            continue;

        if( o.type == ItemType::TRACK )
        {
            auto it = m_lineOf.find( o.index );

            if( it != m_lineOf.end() && it->second >= 0 && m_lines[(size_t) it->second].moved )
                continue; // checked at its new place below
        }

        if( worse( L, id, s, o ) )
            return false;
    }

    for( const Line& M : m_lines )
    {
        if( !M.moved || &M == &L || ( L.net > 0 && M.net == L.net ) )
            continue;

        const double need = L.width / 2 + M.width / 2 + m_clear.BetweenNets( L.net, M.net ) - TOUCH;

        for( size_t i = 0; i + 1 < M.path.size(); ++i )
        {
            if( SegSegDistance( a, b, M.path[i], M.path[i + 1] ) < need )
                return false;
        }
    }

    return true;
}


/// Can line L take the course P: clear of everything that does not move (pads, vias, arcs,
/// graphics; tracks are pushed in turn), still touching its own net's copper, not crossing itself.
bool Shover::fits( const Line& L, const Path& P ) const
{
    if( P.size() < 2 || dist( P.front(), L.orig.front() ) > TOUCH || dist( P.back(), L.orig.back() ) > TOUCH )
        return false;

    std::vector<CuShape> segs;

    for( size_t i = 0; i + 1 < P.size(); ++i )
        segs.push_back( segmentShape( P[i], P[i + 1], L.width / 2, m_layer, L.net ) );

    for( size_t i = 0; i < segs.size(); ++i )
    {
        for( size_t j = i + 2; j < segs.size(); ++j )
        {
            if( SegSegDistance( P[i], P[i + 1], P[j], P[j + 1] ) < TOUCH )
                return false;
        }
    }

    std::vector<int> ids;

    for( const CuShape& s : segs )
    {
        m_idx.Query( m_layer, grown( s.box, m_reach ), ids );

        for( int id : ids )
        {
            const CuShape& o = m_idx.Shapes()[(size_t) id];

            if( o.type == ItemType::TRACK || ( L.net > 0 && o.net == L.net ) )
                continue;

            if( worse( L, id, s, o ) )
                return false;
        }
    }

    for( int id : L.touching )
    {
        const CuShape& o = m_idx.Shapes()[(size_t) id];
        bool           touched = false;

        for( const CuShape& s : segs )
        {
            if( ShapeDistance( s, o ) <= TOUCH )
            {
                touched = true;
                break;
            }
        }

        if( !touched )
            return false;
    }

    return true;
}


/// Other nets' tracks course P would push (fewer is better).
int Shover::trackHits( const Line& L, const Path& P ) const
{
    std::set<int> found;
    std::vector<int> ids;

    for( size_t i = 0; i + 1 < P.size(); ++i )
    {
        CuShape s = segmentShape( P[i], P[i + 1], L.width / 2, m_layer, L.net );
        m_idx.Query( m_layer, grown( s.box, m_reach ), ids );

        for( int id : ids )
        {
            const CuShape& o = m_idx.Shapes()[(size_t) id];

            if( o.type != ItemType::TRACK || ( L.net > 0 && o.net == L.net ) || L.oldHits.count( id )
                || std::find( L.tracks.begin(), L.tracks.end(), o.index ) != L.tracks.end() )
                continue;

            auto it = m_lineOf.find( o.index );

            if( it != m_lineOf.end() && it->second >= 0 && m_lines[(size_t) it->second].moved )
                continue; // no longer there

            const double need = m_clear.Between( s, o );

            if( ShapeDistanceTo( s, o, need ) < need - TOUCH )
                found.insert( id );
        }
    }

    return (int) found.size();
}


/// Straighten the changed part of P into horizontal, vertical and 45 degree runs where the
/// shorter course stays clear.
Path Shover::smooth( const Line& L, const Path& P, const std::vector<Piece>& aPushers ) const
{
    size_t n = P.size();

    if( n < 3 )
        return P;

    size_t pre = 0, suf = 0;

    while( pre < n && pre < L.path.size() && dist( P[pre], L.path[pre] ) < 1e-9 )
        ++pre;

    while( suf < n - pre && suf < L.path.size() && dist( P[n - 1 - suf], L.path[L.path.size() - 1 - suf] ) < 1e-9 )
        ++suf;

    size_t lo = pre > 0 ? pre - 1 : 0;
    size_t hi = std::min( n - 1, n - suf );

    if( hi <= lo + 1 )
        return P;

    // shortcuts stay next to the pushing copper (where the line was bent): their corners at most
    // one more track pitch away than the bend itself, not across the board
    auto near = [&]( const Pt& p )
    {
        for( const Piece& q : aPushers )
        {
            if( SegSegDistance( p, p, q.a, q.b ) <= needed( L, q ) + MARGIN + L.width + m_clear.BetweenNets( q.net, L.net ) + TOUCH )
                return true;
        }

        return false;
    };

    auto nearRun = [&]( const Pt& a, const Pt& b )
    {
        int n = 1 + (int) std::ceil( dist( a, b ) / std::max( L.width, 0.05 ) );

        for( int k = 0; k <= n; ++k )
        {
            if( !near( a + ( b - a ) * ( (double) k / n ) ) )
                return false;
        }

        return true;
    };

    Path out( P.begin(), P.begin() + (long) lo + 1 );
    size_t i = lo;

    while( i < hi )
    {
        size_t next = i + 1;
        Path   via;

        // only short spans: a pushed line keeps its course and only bends around what pushed it
        for( size_t j = std::min( hi, i + SMOOTH_SPAN ); j >= i + 2; --j )
        {
            double old = pathLength( P, i, j );
            Pt     a = P[i], b = P[j];

            if( octilinear( a, b ) && dist( a, b ) <= old + 1e-9 && nearRun( a, b )
                && segmentClear( L, a, b, aPushers ) )
            {
                next = j;
                break;
            }

            double dx = b.x - a.x, dy = b.y - a.y;
            double m = std::min( std::fabs( dx ), std::fabs( dy ) );
            Pt     diag( dx < 0 ? -m : m, dy < 0 ? -m : m );
            bool   done = false;

            for( const Pt& c : { a + diag, b - diag } )
            {
                if( dist( a, c ) < 1e-9 || dist( c, b ) < 1e-9 || !nearRun( a, c ) || !nearRun( c, b ) )
                    continue;

                if( dist( a, c ) + dist( c, b ) <= old + 1e-9 && segmentClear( L, a, c, aPushers )
                    && segmentClear( L, c, b, aPushers ) )
                {
                    via = { c };
                    next = j;
                    done = true;
                    break;
                }
            }

            if( done )
                break;
        }

        out.insert( out.end(), via.begin(), via.end() );
        out.push_back( P[next] );
        i = next;
    }

    out.insert( out.end(), P.begin() + (long) hi + 1, P.end() );
    return tidy( out );
}


Path Shover::foldJogs( const Line& L, const Path& P, const std::vector<Piece>& aPushers ) const
{
    Path out = tidy( P );

    // A tiny jog (a hull corner the walk cut through): extend the runs around it to meet. When
    // the runs on both sides are parallel, the run before or after them takes the jog instead.
    // The runs keep their directions.
    auto meet = [&]( size_t a, size_t b, Pt& x )
    {
        Pt     u = out[a + 1] - out[a], v = out[b + 1] - out[b];
        double den = cross( u, v );

        if( std::fabs( den ) < 1e-4 * std::hypot( u.x, u.y ) * std::hypot( v.x, v.y ) )
            return false; // parallel (up to the nanometre grid)

        x = out[a] + u * ( cross( out[b] - out[a], v ) / den );
        return true;
    };

    for( size_t k = 1; k + 2 < out.size(); ++k )
    {
        if( dist( out[k], out[k + 1] ) >= JOG )
            continue;

        Pt x;

        // runs k-1 and k+1 meet: x replaces points k, k+1
        if( meet( k - 1, k + 1, x ) && dist( x, out[k] ) < 4 * JOG && segmentClear( L, out[k - 1], x, aPushers )
            && segmentClear( L, x, out[k + 2], aPushers ) )
        {
            out[k] = x;
            out.erase( out.begin() + (long) k + 1 );
            k = 0;
            continue;
        }

        // runs k-2 and k+1 meet: x replaces points k-1, k, k+1
        if( k >= 2 && meet( k - 2, k + 1, x ) && dist( x, out[k - 1] ) < 4 * JOG
            && segmentClear( L, out[k - 2], x, aPushers ) && segmentClear( L, x, out[k + 2], aPushers ) )
        {
            out[k - 1] = x;
            out.erase( out.begin() + (long) k, out.begin() + (long) k + 2 );
            k = 0;
            continue;
        }

        // runs k-1 and k+2 meet: x replaces points k, k+1, k+2
        if( k + 3 < out.size() && meet( k - 1, k + 2, x ) && dist( x, out[k + 2] ) < 4 * JOG
            && segmentClear( L, out[k - 1], x, aPushers ) && segmentClear( L, x, out[k + 3], aPushers ) )
        {
            out[k] = x;
            out.erase( out.begin() + (long) k + 1, out.begin() + (long) k + 3 );
            k = 0;
        }
    }

    return tidy( out );
}


bool Shover::shove( Line& L, const std::vector<Piece>& aPushers )
{
    // a line crossing the pushing copper is a short, not something to push
    for( const Piece& q : aPushers )
    {
        for( size_t i = 0; i + 1 < L.path.size(); ++i )
        {
            if( SegSegDistance( L.path[i], L.path[i + 1], q.a, q.b ) < TOUCH )
                return false;
        }
    }

    Path   best;
    int    bestHits = 0;
    double bestLen = 0;

    for( bool forward : { true, false } )
    {
        Path P = L.path;
        bool ok = true;

        for( int pass = 0; pass < 4 && ok; ++pass )
        {
            bool changed = false;

            for( const Piece& q : aPushers )
            {
                // a sliver between two segments lies inside their hulls; walking around it as
                // well only leaves tiny jogs
                double l = dist( q.a, q.b );

                if( ( l > 0 && l < JOG ) || !hits( L, P, q ) )
                    continue;

                if( !WalkAround( P, SegmentHull( q.a, q.b, needed( L, q ) + MARGIN ), forward ) )
                {
                    ok = false;
                    break;
                }

                changed = true;
            }

            if( !changed )
                break;
        }

        if( !ok || hitsAny( L, P, aPushers ) )
            continue;

        for( Path cand : { foldJogs( L, smooth( L, P, aPushers ), aPushers ), foldJogs( L, P, aPushers ), P } )
        {
            for( Pt& p : cand )
                p = snap( p );

            cand = tidy( cand );

            if( hitsAny( L, cand, aPushers ) || !fits( L, cand )
                || ( !( L.net > 0 && L.net == m_routeNet ) && hitsAny( L, cand, m_route ) ) )
                continue;

            int    h = trackHits( L, cand );
            double l = pathLength( cand, 0, cand.size() );

            if( best.empty() || h < bestHits || ( h == bestHits && l < bestLen - 1e-9 ) )
            {
                best = cand;
                bestHits = h;
                bestLen = l;
            }
        }
    }

    if( best.empty() )
        return false;

    L.path = best;
    L.moved = true;
    return true;
}


ShoveResult Shover::Run( int aNet, const std::vector<NewTrack>& aTracks, const std::vector<NewVia>& aVias )
{
    ShoveResult        R;
    std::vector<Piece> route;

    for( const NewTrack& t : aTracks )
    {
        if( t.layer == m_layer )
            route.push_back( { t.start, t.end, t.width / 2, aNet } );
    }

    for( const NewVia& v : aVias )
        route.push_back( { v.pos, v.pos, v.size / 2, aNet } );

    m_route = route;
    m_routeNet = aNet;

    struct Job
    {
        std::vector<Piece> pieces;
        int                net;
        int                line; ///< -1: the new copper
    };

    std::vector<Job> jobs{ { route, aNet, -1 } };
    int              steps = 0;

    auto fail = [&]( const std::string& aWhy )
    {
        R.ok = false;
        R.lines.clear();
        R.message = aWhy;
        return R;
    };

    auto netName = [&]( int n )
    {
        return n > 0 && n < (int) m_b.nets.size() ? DisplayNetName( m_b.nets[(size_t) n] ) : std::string( "?" );
    };

    for( size_t qi = 0; qi < jobs.size(); ++qi )
    {
        if( ++steps > MAX_STEPS )
            return fail( Tr( "Too many tracks would have to be pushed aside" ) );

        Job              job = jobs[qi];
        std::vector<int> inWay;
        std::vector<int> ids;

        auto sameNet = [&]( int n ) { return job.net > 0 && n == job.net; };

        for( const Piece& q : job.pieces )
        {
            BBox box;
            box.minX = std::min( q.a.x, q.b.x );
            box.maxX = std::max( q.a.x, q.b.x );
            box.minY = std::min( q.a.y, q.b.y );
            box.maxY = std::max( q.a.y, q.b.y );
            m_idx.Query( m_layer, grown( box, q.r + m_reach + m_maxHalf ), ids );

            for( int id : ids )
            {
                const CuShape& s = m_idx.Shapes()[(size_t) id];

                if( s.type != ItemType::TRACK || sameNet( s.net ) || skipped( ItemType::TRACK, s.index ) )
                    continue;

                const Track& t = m_b.tracks[(size_t) s.index];
                Line         probe;
                probe.width = t.width;
                probe.net = t.net;

                if( !hits( probe, Path{ t.start, t.end }, q ) )
                    continue;

                int lid = lineOf( s.index );

                if( lid < 0 )
                    return fail( TrF( "The track of {0} in the way cannot be pushed aside", { netName( s.net ) } ) );

                if( lid == job.line || m_lines[(size_t) lid].moved )
                    continue; // a moved line is checked at its new place below

                inWay.push_back( lid );
            }
        }

        for( size_t lid = 0; lid < m_lines.size(); ++lid )
        {
            const Line& M = m_lines[lid];

            if( M.moved && (int) lid != job.line && !sameNet( M.net ) && hitsAny( M, M.path, job.pieces ) )
                inWay.push_back( (int) lid );
        }

        std::sort( inWay.begin(), inWay.end() );
        inWay.erase( std::unique( inWay.begin(), inWay.end() ), inWay.end() );

        for( int lid : inWay )
        {
            if( (int) m_lines.size() > MAX_LINES )
                return fail( Tr( "Too many tracks would have to be pushed aside" ) );

            Line& L = m_lines[(size_t) lid];

            if( !shove( L, job.pieces ) )
                return fail( TrF( "The track of {0} in the way cannot be pushed aside", { netName( L.net ) } ) );

            jobs.push_back( { piecesOf( L ), L.net, lid } );
        }
    }

    // everything that moved keeps its clearance from the new copper and from each other
    for( size_t i = 0; i < m_lines.size(); ++i )
    {
        const Line& L = m_lines[i];

        if( !L.moved )
            continue;

        if( !( aNet > 0 && L.net == aNet ) && hitsAny( L, L.path, route ) )
            return fail( TrF( "The track of {0} in the way cannot be pushed aside", { netName( L.net ) } ) );

        for( size_t j = i + 1; j < m_lines.size(); ++j )
        {
            const Line& M = m_lines[j];

            if( M.moved && !( L.net > 0 && M.net == L.net ) && hitsAny( L, L.path, piecesOf( M ) ) )
                return fail( TrF( "The track of {0} in the way cannot be pushed aside", { netName( L.net ) } ) );
        }
    }

    for( const Line& L : m_lines )
    {
        if( !L.moved )
            continue;

        ShovedLine S;
        S.tracks = L.tracks;

        for( size_t i = 0; i + 1 < L.path.size(); ++i )
        {
            NewTrack t;
            t.start = L.path[i];
            t.end = L.path[i + 1];
            t.width = L.width;
            t.layer = m_layer;
            t.net = L.net;
            S.path.push_back( t );
        }

        R.lines.push_back( std::move( S ) );
    }

    R.ok = true;
    return R;
}

} // namespace


Path SegmentHull( const Pt& aA, const Pt& aB, double aGrow )
{
    double d = aGrow, t = aGrow * TAN_22_5;
    const Pt corner[8] = { { d, -t }, { d, t }, { t, d }, { -t, d }, { -d, t }, { -d, -t }, { -t, -d }, { t, -d } };
    std::vector<Pt> pts;

    for( const Pt& c : corner )
    {
        pts.push_back( aA + c );
        pts.push_back( aB + c );
    }

    return convexHull( pts );
}


bool WalkAround( Path& aLine, const Path& aHull, bool aForward )
{
    const size_t n = aHull.size();

    if( n < 3 || aLine.size() < 2 )
        return false;

    if( insideConvex( aHull, aLine.front() ) || insideConvex( aHull, aLine.back() ) )
        return false;

    struct Hit
    {
        size_t seg = 0;
        double t = 0;
        size_t edge = 0;
        double s = 0;
    };

    auto before = []( const Hit& a, const Hit& b ) { return a.seg < b.seg || ( a.seg == b.seg && a.t < b.t ); };
    bool have = false;
    Hit  first, last;

    for( size_t i = 0; i + 1 < aLine.size(); ++i )
    {
        for( size_t k = 0; k < n; ++k )
        {
            double t = 0, s = 0;

            if( !segCross( aLine[i], aLine[i + 1], aHull[k], aHull[( k + 1 ) % n], t, s ) )
                continue;

            Hit h{ i, std::clamp( t, 0.0, 1.0 ), k, std::clamp( s, 0.0, 1.0 ) };

            if( !have )
            {
                first = last = h;
                have = true;
                continue;
            }

            if( before( h, first ) )
                first = h;

            if( before( last, h ) )
                last = h;
        }
    }

    if( !have )
        return true;

    Pt in = aLine[first.seg] + ( aLine[first.seg + 1] - aLine[first.seg] ) * first.t;
    Pt out = aLine[last.seg] + ( aLine[last.seg + 1] - aLine[last.seg] ) * last.t;

    if( dist( in, out ) < TOUCH )
        return true; // only grazes a corner

    Path   around;
    size_t k = first.edge;

    if( aForward )
    {
        if( !( k == last.edge && last.s >= first.s ) )
        {
            for( size_t step = 0; step < n; ++step )
            {
                k = ( k + 1 ) % n;
                around.push_back( aHull[k] );

                if( k == last.edge )
                    break;
            }
        }
    }
    else if( !( k == last.edge && last.s <= first.s ) )
    {
        for( size_t step = 0; step < n; ++step )
        {
            around.push_back( aHull[k] );

            if( k == ( last.edge + 1 ) % n )
                break;

            k = ( k + n - 1 ) % n;
        }
    }

    Path r( aLine.begin(), aLine.begin() + (long) first.seg + 1 );
    r.push_back( in );
    r.insert( r.end(), around.begin(), around.end() );
    r.push_back( out );
    r.insert( r.end(), aLine.begin() + (long) last.seg + 1, aLine.end() );
    aLine = tidy( r );
    return true;
}


ShoveResult ShoveTracks( const Board& aBoard, const CopperIndex& aIndex, int aLayer, int aNet,
                         const std::vector<NewTrack>& aTracks, const std::vector<NewVia>& aVias,
                         const ClearanceRules& aClearance,
                         const std::vector<std::pair<ItemType, int>>& aSkip )
{
    Shover s( aBoard, aIndex, aLayer, aClearance, aSkip );
    return s.Run( aNet, aTracks, aVias );
}

} // namespace kp
