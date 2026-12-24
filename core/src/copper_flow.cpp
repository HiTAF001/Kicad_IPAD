/*
 * Netloom - direct current in the copper of one net. See copper_flow.h.
 */

#include "copper_flow.h"

#include "copper_poly.h"
#include "geom.h"
#include "i18n.h"
#include "stackup.h"

#include "../third_party/earcut.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numeric>

namespace kp
{

namespace
{

constexpr double PI = 3.14159265358979323846;

/// Cells with copper that are enough for a net, and the most cells of all layers together, empty
/// ones too: they take some 30 bytes each.
constexpr double WANTED_CELLS = 100000.0;
constexpr double MAX_CELLS = 2000000.0;
constexpr double MAX_BOX = 4000000.0;


/// A symmetric matrix by rows, without its diagonal.
struct Csr
{
    std::vector<int>    begin;
    std::vector<int>    column;
    std::vector<double> value;    ///< conductance to that neighbour, positive
    std::vector<double> diagonal;

    int Size() const { return (int) diagonal.size(); }

    /// aOut = A aX
    void Times( const std::vector<double>& aX, std::vector<double>& aOut ) const
    {
        for( int i = 0; i < Size(); ++i )
        {
            double sum = diagonal[(size_t) i] * aX[(size_t) i];

            for( int k = begin[(size_t) i]; k < begin[(size_t) i + 1]; ++k )
                sum -= value[(size_t) k] * aX[(size_t) column[(size_t) k]];

            aOut[(size_t) i] = sum;
        }
    }
};


/// A resistor between two nodes.
struct Link
{
    int    a, b;
    double siemens;
};


/// Rows of the matrix for nodes 0 .. aCount - 1; links to node aCount end at the fixed voltage.
Csr matrixOf( const std::vector<Link>& aLinks, int aCount )
{
    Csr m;
    m.diagonal.assign( (size_t) aCount, 0.0 );
    std::vector<int> places( (size_t) aCount + 1, 0 );

    for( const Link& l : aLinks )
    {
        if( l.a < aCount && l.b < aCount )
        {
            ++places[(size_t) l.a + 1];
            ++places[(size_t) l.b + 1];
        }
    }

    std::partial_sum( places.begin(), places.end(), places.begin() );
    std::vector<int>    column( (size_t) places.back() );
    std::vector<double> value( column.size() );
    std::vector<int>    next( places.begin(), places.end() - 1 );

    for( const Link& l : aLinks )
    {
        if( l.a < aCount )
            m.diagonal[(size_t) l.a] += l.siemens;

        if( l.b < aCount )
            m.diagonal[(size_t) l.b] += l.siemens;

        if( l.a < aCount && l.b < aCount )
        {
            size_t p = (size_t) next[(size_t) l.a]++;
            column[p] = l.b;
            value[p] = l.siemens;
            p = (size_t) next[(size_t) l.b]++;
            column[p] = l.a;
            value[p] = l.siemens;
        }
    }

    // several links between the same two nodes become one
    m.column.reserve( column.size() );
    m.value.reserve( column.size() );
    m.begin.assign( (size_t) aCount + 1, 0 );
    std::vector<int> seen( (size_t) aCount, -1 );

    for( int i = 0; i < aCount; ++i )
    {
        const int first = (int) m.column.size();

        for( int k = places[(size_t) i]; k < places[(size_t) i + 1]; ++k )
        {
            const int c = column[(size_t) k];

            if( seen[(size_t) c] >= first )
            {
                m.value[(size_t) seen[(size_t) c]] += value[(size_t) k];
            }
            else
            {
                seen[(size_t) c] = (int) m.column.size();
                m.column.push_back( c );
                m.value.push_back( value[(size_t) k] );
            }
        }

        m.begin[(size_t) i + 1] = (int) m.column.size();
    }

    return m;
}


/// Ever coarser copies of a resistor network, each with groups of up to four nodes of the one
/// before as its nodes. One round over them is a good guess at the answer for any size.
class Multigrid
{
public:
    explicit Multigrid( Csr aMatrix )
    {
        m_levels.emplace_back();
        m_levels.back().matrix = std::move( aMatrix );

        while( m_levels.back().matrix.Size() > SMALLEST && m_levels.size() < 24 )
        {
            Level&           fine = m_levels.back();
            std::vector<int> pairs, pairsOfPairs;
            const Csr        half = joined( fine.matrix, pairs );
            Csr              quarter = joined( half, pairsOfPairs );

            if( quarter.Size() > fine.matrix.Size() * 9 / 10 )
                break;

            for( int& p : pairs )
                p = pairsOfPairs[(size_t) p];

            fine.group = std::move( pairs );
            m_levels.emplace_back();
            m_levels.back().matrix = std::move( quarter );
        }

        for( Level& l : m_levels )
        {
            const size_t n = (size_t) l.matrix.Size();
            l.x.assign( n, 0.0 );
            l.b.assign( n, 0.0 );
            l.r.assign( n, 0.0 );
            l.first.assign( n, 0.0 );
        }

        factor();
    }

    const Csr& Matrix() const { return m_levels.front().matrix; }

    /// aX = about A^-1 aB
    void Guess( const std::vector<double>& aB, std::vector<double>& aX )
    {
        m_levels.front().b = aB;
        round( 0 );
        aX = m_levels.front().x;
    }

private:
    static constexpr int SMALLEST = 60;

    struct Level
    {
        Csr                 matrix;
        std::vector<int>    group; ///< node of the next level
        std::vector<double> x, b, r, first;
    };

    std::vector<Level>  m_levels;
    std::vector<double> m_lower; ///< Cholesky factor of the last level, by rows
    bool                m_direct = false;

    /// Pairs every node with the free neighbour it is joined to best.
    static Csr joined( const Csr& aFine, std::vector<int>& aGroup )
    {
        const int n = aFine.Size();
        aGroup.assign( (size_t) n, -1 );
        int count = 0;

        for( int i = 0; i < n; ++i )
        {
            if( aGroup[(size_t) i] >= 0 )
                continue;

            int    best = -1;
            double most = 0;

            for( int k = aFine.begin[(size_t) i]; k < aFine.begin[(size_t) i + 1]; ++k )
            {
                const int c = aFine.column[(size_t) k];

                if( aGroup[(size_t) c] < 0 && aFine.value[(size_t) k] > most )
                {
                    most = aFine.value[(size_t) k];
                    best = c;
                }
            }

            aGroup[(size_t) i] = count;

            if( best >= 0 )
                aGroup[(size_t) best] = count;

            ++count;
        }

        std::vector<Link> links;
        links.reserve( aFine.column.size() / 2 );
        std::vector<double> toFixed( (size_t) count, 0.0 );

        for( int i = 0; i < n; ++i )
        {
            const int a = aGroup[(size_t) i];
            double    rest = aFine.diagonal[(size_t) i];

            for( int k = aFine.begin[(size_t) i]; k < aFine.begin[(size_t) i + 1]; ++k )
            {
                const int c = aFine.column[(size_t) k], b = aGroup[(size_t) c];
                rest -= aFine.value[(size_t) k];

                if( i < c && a != b )
                    links.push_back( { a, b, aFine.value[(size_t) k] } );
            }

            if( rest > 1e-13 * aFine.diagonal[(size_t) i] )
                toFixed[(size_t) a] += rest;
        }

        for( int a = 0; a < count; ++a )
        {
            if( toFixed[(size_t) a] > 0 )
                links.push_back( { a, count, toFixed[(size_t) a] } );
        }

        return matrixOf( links, count );
    }

    void factor()
    {
        const Csr&   a = m_levels.back().matrix;
        const size_t n = (size_t) a.Size();

        if( n > 2000 )
            return;

        m_lower.assign( n * n, 0.0 );

        for( size_t i = 0; i < n; ++i )
        {
            m_lower[i * n + i] = a.diagonal[i];

            for( int k = a.begin[i]; k < a.begin[i + 1]; ++k )
                m_lower[i * n + (size_t) a.column[(size_t) k]] = -a.value[(size_t) k];
        }

        for( size_t j = 0; j < n; ++j )
        {
            for( size_t i = j; i < n; ++i )
            {
                double sum = m_lower[i * n + j];

                for( size_t k = 0; k < j; ++k )
                    sum -= m_lower[i * n + k] * m_lower[j * n + k];

                if( i == j )
                    m_lower[j * n + j] = std::sqrt( std::max( sum, 1e-14 * a.diagonal[j] ) );
                else
                    m_lower[i * n + j] = sum / m_lower[j * n + j];
            }
        }

        m_direct = true;
    }

    /// One Gauss-Seidel sweep over x.
    static void sweep( Level& aLevel, bool aBackwards )
    {
        const Csr& a = aLevel.matrix;
        const int  n = a.Size();

        for( int s = 0; s < n; ++s )
        {
            const size_t i = (size_t) ( aBackwards ? n - 1 - s : s );
            double       sum = aLevel.b[i];

            for( int k = a.begin[i]; k < a.begin[i + 1]; ++k )
                sum += a.value[(size_t) k] * aLevel.x[(size_t) a.column[(size_t) k]];

            aLevel.x[i] = sum / a.diagonal[i];
        }
    }

    /// x = about A^-1 b of one level, from nothing.
    void round( size_t aLevel )
    {
        Level&       level = m_levels[aLevel];
        const size_t n = level.x.size();
        std::fill( level.x.begin(), level.x.end(), 0.0 );

        if( aLevel + 1 == m_levels.size() )
        {
            if( !m_direct )
            {
                for( int k = 0; k < 20; ++k )
                    sweep( level, k % 2 == 1 );

                return;
            }

            for( size_t i = 0; i < n; ++i )
            {
                double sum = level.b[i];

                for( size_t k = 0; k < i; ++k )
                    sum -= m_lower[i * n + k] * level.x[k];

                level.x[i] = sum / m_lower[i * n + i];
            }

            for( size_t i = n; i-- > 0; )
            {
                double sum = level.x[i];

                for( size_t k = i + 1; k < n; ++k )
                    sum -= m_lower[k * n + i] * level.x[k];

                level.x[i] = sum / m_lower[i * n + i];
            }

            return;
        }

        sweep( level, false );
        level.matrix.Times( level.x, level.r );

        Level&       next = m_levels[aLevel + 1];
        const size_t m = next.x.size();
        std::fill( next.b.begin(), next.b.end(), 0.0 );

        for( size_t i = 0; i < n; ++i )
            next.b[(size_t) level.group[i]] += level.b[i] - level.r[i];

        round( aLevel + 1 );

        // the coarse answer is improved once more: groups alone lose too much from level to level
        if( aLevel + 2 < m_levels.size() )
        {
            next.first = next.x;
            next.matrix.Times( next.x, next.r );

            for( size_t i = 0; i < m; ++i )
                next.b[i] -= next.r[i];

            round( aLevel + 1 );

            for( size_t i = 0; i < m; ++i )
                next.x[i] += next.first[i];
        }

        for( size_t i = 0; i < n; ++i )
            level.x[i] += next.x[(size_t) level.group[i]];

        sweep( level, true );
    }
};


double dot( const std::vector<double>& aA, const std::vector<double>& aB )
{
    double sum = 0;

    for( size_t i = 0; i < aA.size(); ++i )
        sum += aA[i] * aB[i];

    return sum;
}


/// Conjugate gradients; the number of steps, -1 = stopped, -2 = no answer.
int solve( Multigrid& aGrid, const std::vector<double>& aB, std::vector<double>& aX, const std::function<bool()>& aGoOn )
{
    const size_t        n = aB.size();
    std::vector<double> r = aB, z( n ), p( n ), ap( n ), before( n );
    aX.assign( n, 0.0 );
    const double limit = 1e-9 * std::sqrt( dot( aB, aB ) );

    if( limit <= 0 )
        return 0;

    double rz = 0;

    for( int step = 1; step <= 500; ++step )
    {
        if( aGoOn && !aGoOn() )
            return -1;

        aGrid.Guess( r, z );
        const double now = dot( r, z ), changed = now - dot( before, z );
        const double beta = step == 1 ? 0.0 : std::max( 0.0, changed / rz );
        rz = now;

        for( size_t i = 0; i < n; ++i )
            p[i] = z[i] + beta * p[i];

        aGrid.Matrix().Times( p, ap );
        const double alpha = dot( r, p ) / dot( p, ap );

        if( !std::isfinite( alpha ) )
            return -2;

        before = r;

        for( size_t i = 0; i < n; ++i )
        {
            aX[i] += alpha * p[i];
            r[i] -= alpha * ap[i];
        }

        if( std::sqrt( dot( r, r ) ) <= limit )
            return step;
    }

    return -2;
}


struct LayerSet
{
    int     layer = -1;
    NmPaths copper;
};


std::vector<LayerSet> copperOf( const Board& aBoard, int aNet, CopperIndex& aIndex )
{
    aIndex.Build( aBoard, false, false, 0.002, true );
    std::vector<LayerSet> sets;

    for( int l : aBoard.copperStack )
        sets.push_back( { l, {} } );

    auto setOf = [&]( int aLayer ) -> NmPaths&
    {
        return sets[(size_t) ( std::find( aBoard.copperStack.begin(), aBoard.copperStack.end(), aLayer )
                               - aBoard.copperStack.begin() )].copper;
    };

    for( const CuShape& s : aIndex.Shapes() )
    {
        if( s.net != aNet || aIndex.HoleOnly( s.type, s.index, s.layer ) )
            continue;

        for( const Prim& p : s.prims )
            AppendPrim( p, 0, setOf( s.layer ), 2000.0 );
    }

    for( const Zone& z : aBoard.zones )
    {
        if( z.keepout || z.net != aNet )
            continue;

        for( const ZoneFill& f : z.fills )
        {
            if( std::find( aBoard.copperStack.begin(), aBoard.copperStack.end(), f.layer ) == aBoard.copperStack.end() )
                continue;

            for( const Path& poly : f.polys )
            {
                NmPaths one;
                AppendOutline( ToNm( poly ), one );

                if( z.strokeFill && z.minThickness > 0 )
                    one = Offset( one, z.minThickness * 0.5e6, Corners::ROUND );

                NmPaths& to = setOf( f.layer );
                to.insert( to.end(), one.begin(), one.end() );
            }
        }
    }

    for( LayerSet& s : sets )
        s.copper = Union( s.copper );

    sets.erase( std::remove_if( sets.begin(), sets.end(), []( const LayerSet& s ) { return s.copper.empty(); } ), sets.end() );
    return sets;
}


/// How much of every cell side lies in copper.
struct Sides
{
    std::vector<float> across; ///< the side between cell (i - 1, j) and (i, j), (columns + 1) x rows
    std::vector<float> down;   ///< the side between cell (i, j - 1) and (i, j), columns x (rows + 1)

    /// The way from middle to middle over that side: 1, or less where a pad reaches over the middle
    /// of one of the two cells and ends before the other.
    std::vector<float> acrossWay, downWay;
};


/// Lengths of the grid lines inside aCopper, cut at the crossing lines. aSwap: the lines of constant y.
void measure( const NmPaths& aCopper, bool aSwap, double a0, double b0, double aCell, int aLines, int aParts,
              std::vector<float>& aOut )
{
    std::vector<std::vector<double>> crossings( (size_t) aLines + 1 );

    for( const NmPath& path : aCopper )
    {
        for( size_t k = 0; k < path.size(); ++k )
        {
            const NmPoint &p = path[k], &q = path[k + 1 == path.size() ? 0 : k + 1];
            double         pa = (double) ( aSwap ? p.y : p.x ), pb = (double) ( aSwap ? p.x : p.y );
            double         qa = (double) ( aSwap ? q.y : q.x ), qb = (double) ( aSwap ? q.x : q.y );

            if( pa == qa )
                continue;

            if( pa > qa )
            {
                std::swap( pa, qa );
                std::swap( pb, qb );
            }

            const int first = std::max( 0, (int) std::ceil( ( pa - a0 ) / aCell ) );

            for( int line = first; line <= aLines; ++line )
            {
                const double a = a0 + line * aCell;

                if( a >= qa )
                    break;

                if( a >= pa )
                    crossings[(size_t) line].push_back( ( pb + ( qb - pb ) * ( a - pa ) / ( qa - pa ) - b0 ) / aCell );
            }
        }
    }

    for( int line = 0; line <= aLines; ++line )
    {
        std::vector<double>& c = crossings[(size_t) line];
        std::sort( c.begin(), c.end() );

        for( size_t k = 0; k + 1 < c.size(); k += 2 )
        {
            for( int part = std::max( 0, (int) std::floor( c[k] ) ); part < aParts && part < c[k + 1]; ++part )
            {
                const double open = std::min( c[k + 1], part + 1.0 ) - std::max( c[k], (double) part );
                const size_t at = aSwap ? (size_t) line * (size_t) aParts + (size_t) part
                                        : (size_t) part * (size_t) ( aLines + 1 ) + (size_t) line;
                aOut[at] += (float) std::max( 0.0, open );
            }
        }
    }
}


/// Groups of nodes that are one piece of metal.
struct Groups
{
    std::vector<int> parent;

    int Add()
    {
        parent.push_back( (int) parent.size() );
        return parent.back();
    }

    int Of( int aNode )
    {
        while( parent[(size_t) aNode] != aNode )
        {
            parent[(size_t) aNode] = parent[(size_t) parent[(size_t) aNode]];
            aNode = parent[(size_t) aNode];
        }

        return aNode;
    }

    void Join( int aA, int aB ) { parent[(size_t) Of( aA )] = Of( aB ); }
};


/// Height of the middle of every copper layer of the stack, mm below the first one, and its thickness.
void heights( const Board& aBoard, std::vector<double>& aMiddle, std::vector<double>& aThickness )
{
    const size_t n = aBoard.copperStack.size();
    double       z = 0;

    for( const StackupLayer& l : aBoard.stackup.layers )
    {
        if( l.isCopper() )
        {
            aMiddle.push_back( z + l.thickness() / 2 );
            aThickness.push_back( l.thickness() > 0 ? l.thickness() : 0.035 );
        }

        if( l.isCopper() || l.isDielectric() )
            z += l.thickness();
    }

    if( aMiddle.size() == n )
        return;

    aMiddle.clear(); // a stackup that does not fit the board
    aThickness.assign( n, 0.035 );

    for( size_t k = 0; k < n; ++k )
        aMiddle.push_back( n > 1 ? aBoard.thickness * (double) k / (double) ( n - 1 ) : 0.0 );
}

} // namespace


double CopperResistivity( double aCelsius )
{
    return 1.72e-5 * ( 1.0 + 0.00393 * ( aCelsius - 20.0 ) );
}


std::vector<NetCopper> CopperOfNet( const Board& aBoard, int aNet )
{
    CopperIndex            index;
    std::vector<NetCopper> out;

    for( const LayerSet& s : copperOf( aBoard, aNet, index ) )
    {
        out.emplace_back();
        out.back().layer = s.layer;

        for( const NmPath& p : s.copper )
        {
            out.back().outlines.emplace_back();

            for( const NmPoint& q : p )
                out.back().outlines.back().push_back( FromNm( q ) );
        }
    }

    return out;
}


bool SolveCopperFlow( const Board& aBoard, const FlowSettings& aSettings, FlowResult& aResult, std::string& aError,
                      const std::function<bool()>& aGoOn )
{
    aResult = FlowResult();
    aError.clear();

    auto usable = [&]( int aPad )
    { return aPad >= 0 && aPad < (int) aBoard.pads.size() && aBoard.pads[(size_t) aPad].net == aSettings.net; };

    if( aSettings.net <= 0 || aSettings.sources.empty() || aSettings.loads.empty() )
    {
        aError = Tr( "Choose where the current comes from and where it goes" );
        return false;
    }

    for( int s : aSettings.sources )
    {
        if( !usable( s ) )
        {
            aError = Tr( "A chosen pad is not on this net" );
            return false;
        }
    }

    for( const FlowLoad& l : aSettings.loads )
    {
        if( !usable( l.pad ) )
        {
            aError = Tr( "A chosen pad is not on this net" );
            return false;
        }

        if( !( l.amps > 0 ) || !std::isfinite( l.amps ) )
        {
            aError = Tr( "The current must be more than 0" );
            return false;
        }
    }

    CopperIndex                 index;
    const std::vector<LayerSet> sets = copperOf( aBoard, aSettings.net, index );

    if( sets.empty() )
    {
        aError = Tr( "This net has no copper" );
        return false;
    }

    // the grid
    double area = 0, left = 1e18, top = 1e18, right = -1e18, bottom = -1e18;

    for( const LayerSet& s : sets )
    {
        for( const NmPath& p : s.copper )
        {
            area += Clipper2Lib::Area( p );

            for( const NmPoint& q : p )
            {
                left = std::min( left, (double) q.x );
                right = std::max( right, (double) q.x );
                top = std::min( top, (double) q.y );
                bottom = std::max( bottom, (double) q.y );
            }
        }
    }

    double cell = aSettings.cell * 1e6;

    if( !( cell > 0 ) )
        cell = std::clamp( std::sqrt( area / WANTED_CELLS ), 0.025e6, 0.5e6 );

    cell = std::max( { cell, 1000.0, std::sqrt( area / MAX_CELLS ),
                       std::sqrt( ( right - left ) * ( bottom - top ) * (double) sets.size() / MAX_BOX ) } );

    // a little off the round numbers boards are drawn on, so that few outlines lie on a grid line
    const double x0 = left - 0.37 * cell, y0 = top - 0.41 * cell;
    const int    columns = (int) std::ceil( ( right - x0 ) / cell ), rows = (int) std::ceil( ( bottom - y0 ) / cell );
    const size_t cells = (size_t) columns * (size_t) rows;

    aResult.x0 = x0 / 1e6;
    aResult.y0 = y0 / 1e6;
    aResult.cell = cell / 1e6;
    aResult.columns = columns;
    aResult.rows = rows;

    std::vector<double> middle, thickness;
    heights( aBoard, middle, thickness );
    const double rho = CopperResistivity( aSettings.celsius );

    auto stackPlace = [&]( int aLayer )
    {
        return (size_t) ( std::find( aBoard.copperStack.begin(), aBoard.copperStack.end(), aLayer ) - aBoard.copperStack.begin() );
    };

    // cells with copper become nodes
    Groups                        groups;
    std::vector<std::vector<int>> node( sets.size() );
    std::vector<Sides>            sides( sets.size() );

    for( size_t s = 0; s < sets.size(); ++s )
    {
        Sides& side = sides[s];
        side.across.assign( (size_t) ( columns + 1 ) * (size_t) rows, 0.0f );
        side.down.assign( (size_t) columns * (size_t) ( rows + 1 ), 0.0f );
        side.acrossWay.assign( side.across.size(), 1.0f );
        side.downWay.assign( side.down.size(), 1.0f );
        measure( sets[s].copper, false, x0, y0, cell, columns, rows, side.across );
        measure( sets[s].copper, true, y0, x0, cell, rows, columns, side.down );
        node[s].assign( cells, -1 );

        for( int j = 0; j < rows; ++j )
        {
            for( int i = 0; i < columns; ++i )
            {
                const size_t c = (size_t) j * (size_t) columns + (size_t) i;
                const size_t w = (size_t) j * (size_t) ( columns + 1 ) + (size_t) i;

                if( side.across[w] > 0 || side.across[w + 1] > 0 || side.down[c] > 0 || side.down[c + (size_t) columns] > 0 )
                    node[s][c] = groups.Add();
            }
        }

        if( aGoOn && !aGoOn() )
            return false;
    }

    auto setOf = [&]( int aLayer )
    {
        for( size_t s = 0; s < sets.size(); ++s )
        {
            if( sets[s].layer == aLayer )
                return (int) s;
        }

        return -1;
    };

    // the cells inside a set of outlines are one piece with aHub, or the one at aAt when it is too small for any
    auto fuse = [&]( int aSet, const NmPaths& aArea, const Pt& aAt, int aHub )
    {
        const NmContains inside( aArea );
        double           l = 1e18, t = 1e18, r = -1e18, b = -1e18;

        for( const NmPath& p : aArea )
        {
            for( const NmPoint& q : p )
            {
                l = std::min( l, (double) q.x );
                r = std::max( r, (double) q.x );
                t = std::min( t, (double) q.y );
                b = std::max( b, (double) q.y );
            }
        }

        auto middleInside = [&]( double i, double j )
        { return inside( NmPoint( (int64_t) ( x0 + ( i + 0.5 ) * cell ), (int64_t) ( y0 + ( j + 0.5 ) * cell ) ) ); };

        // where between the middles of two cells the outline lies, seen from the one outside
        auto way = [&]( int i, int j, int aToI, int aToJ, float& aWay )
        {
            if( aToI < 0 || aToJ < 0 || aToI >= columns || aToJ >= rows || middleInside( aToI, aToJ ) )
                return;

            double in = 0, out = 1;

            for( int k = 0; k < 8; ++k )
            {
                const double half = ( in + out ) / 2;
                ( middleInside( i + ( aToI - i ) * half, j + ( aToJ - j ) * half ) ? in : out ) = half;
            }

            aWay = std::min( aWay, (float) std::max( 0.05, 1.0 - ( in + out ) / 2 ) );
        };

        auto join = [&]( int i, int j )
        {
            if( i < 0 || j < 0 || i >= columns || j >= rows )
                return;

            const int n = node[(size_t) aSet][(size_t) j * (size_t) columns + (size_t) i];

            if( n >= 0 )
                groups.Join( n, aHub );
        };

        bool any = false;

        // only cells there are: the drill of a damaged file can be wider than any board
        auto cellOf = [&]( double aPos, double aStart, int aCount )
        { return (int) std::clamp( std::floor( ( aPos - aStart ) / cell ), -1.0, (double) aCount ); };

        const int firstRow = std::max( 0, cellOf( t, y0, rows ) ), lastRow = std::min( rows - 1, cellOf( b, y0, rows ) );
        const int firstColumn = std::max( 0, cellOf( l, x0, columns ) );
        const int lastColumn = std::min( columns - 1, cellOf( r, x0, columns ) );

        for( int j = firstRow; j <= lastRow; ++j )
        {
            for( int i = firstColumn; i <= lastColumn; ++i )
            {
                if( !middleInside( i, j ) )
                    continue;

                any = true;
                join( i, j );
                Sides&       side = sides[(size_t) aSet];
                const size_t c = (size_t) j * (size_t) columns + (size_t) i;
                const size_t w = (size_t) j * (size_t) ( columns + 1 ) + (size_t) i;
                way( i, j, i - 1, j, side.acrossWay[w] );
                way( i, j, i + 1, j, side.acrossWay[w + 1] );
                way( i, j, i, j - 1, side.downWay[c] );
                way( i, j, i, j + 1, side.downWay[c + (size_t) columns] );
            }
        }

        if( !any )
            join( (int) std::floor( ( aAt.x * 1e6 - x0 ) / cell ), (int) std::floor( ( aAt.y * 1e6 - y0 ) / cell ) );
    };

    // pads with a wire or a part on them are one piece of metal, through the board as well
    auto padHub = [&]( int aPad )
    {
        const int hub = groups.Add();

        for( const CuShape& s : index.Shapes() )
        {
            if( s.type != ItemType::PAD || s.index != aPad )
                continue;

            const int set = setOf( s.layer );

            if( set < 0 || index.HoleOnly( s.type, s.index, s.layer ) )
                continue;

            NmPaths shape;

            for( const Prim& p : s.prims )
                AppendPrim( p, 0, shape );

            const Pad& pad = aBoard.pads[(size_t) aPad];
            const bool hole = pad.drill.x > 0;
            const BBox box = s.box;
            fuse( set, Union( shape ), hole ? pad.pos : Pt( ( box.minX + box.maxX ) / 2, ( box.minY + box.maxY ) / 2 ), hub );
        }

        return hub;
    };

    const int        source = groups.Add();
    std::vector<int> loadHub;
    std::vector<char> terminal( aBoard.pads.size(), 0 );

    for( int s : aSettings.sources )
    {
        groups.Join( padHub( s ), source );
        terminal[(size_t) s] = 1;
    }

    for( const FlowLoad& l : aSettings.loads )
    {
        loadHub.push_back( padHub( l.pad ) );
        terminal[(size_t) l.pad] = 1;
    }

    // holes with a plated wall
    struct Wall
    {
        ItemType type;
        int      index, from, to;
        int      a, b;
        double   siemens;
    };

    std::vector<Wall> walls;
    std::vector<Link> rims; ///< from the wall of a hole to the cells around it

    auto addHole = [&]( ItemType aType, int aIndex, const Pt& aAt, double aDrill, double aSize, int aFirst, int aLast )
    {
        int    before = -1, layerBefore = -1;
        double zBefore = 0;

        for( size_t k = (size_t) std::max( 0, aFirst ); k <= (size_t) aLast && k < aBoard.copperStack.size(); ++k )
        {
            const int set = setOf( aBoard.copperStack[k] );

            if( set < 0 )
                continue; // no copper of the net on this layer: the wall goes on

            // a hole smaller than the cells: a wider ring is one piece instead, and the copper from
            // the hole to the ring becomes a resistor
            const double radius = aDrill / 2;
            const double wide = std::max( radius, std::min( aSize / 2, 0.9 * cell / 1e6 ) );
            const int    hub = groups.Add(), ring = wide > radius ? groups.Add() : hub;
            NmPaths      hole;
            Prim         disc;
            disc.kind = Prim::POINT;
            disc.a = aAt;
            disc.r = wide;
            AppendPrim( disc, 0, hole );
            fuse( set, hole, aAt, ring );

            if( ring != hub )
                rims.push_back( { hub, ring, 2 * PI * thickness[k] / ( rho * std::log( wide / radius ) ) } );

            if( before >= 0 )
            {
                const double length = middle[k] - zBefore;
                const double wall = PI * ( aDrill + aSettings.plating ) * aSettings.plating;
                walls.push_back( { aType, aIndex, layerBefore, aBoard.copperStack[k], before, hub,
                                   wall / ( rho * std::max( length, 1e-3 ) ) } );
            }

            before = hub;
            layerBefore = aBoard.copperStack[k];
            zBefore = middle[k];
        }
    };

    for( size_t v = 0; v < aBoard.vias.size(); ++v )
    {
        const Via& via = aBoard.vias[v];

        if( via.net != aSettings.net )
            continue;

        int first = 0, last = (int) aBoard.copperStack.size() - 1;

        if( via.type != ViaType::THROUGH )
        {
            first = (int) stackPlace( via.layerA );
            last = (int) stackPlace( via.layerB );

            if( first > last )
                std::swap( first, last );
        }

        addHole( ItemType::VIA, (int) v, via.pos, via.drill, via.size, first, last );
    }

    for( size_t p = 0; p < aBoard.pads.size(); ++p )
    {
        const Pad& pad = aBoard.pads[p];

        if( pad.net == aSettings.net && pad.attr == PadAttr::PTH && pad.drill.x > 0 && !terminal[p] )
        {
            const double drill = pad.drillOval && pad.drill.y > 0 ? ( pad.drill.x + pad.drill.y ) / 2 : pad.drill.x;
            addHole( ItemType::PAD, (int) p, pad.pos, drill, std::min( pad.geom.size.x, pad.geom.size.y ), 0,
                     (int) aBoard.copperStack.size() - 1 );
        }
    }

    // resistors between neighbours
    std::vector<Link> links;

    auto link = [&]( int aA, int aB, double aSiemens )
    {
        aA = groups.Of( aA );
        aB = groups.Of( aB );

        if( aA != aB && aSiemens > 0 )
            links.push_back( { aA, aB, aSiemens } );
    };

    for( size_t s = 0; s < sets.size(); ++s )
    {
        const double sheet = thickness[stackPlace( sets[s].layer )] / rho;

        for( int j = 0; j < rows; ++j )
        {
            for( int i = 0; i < columns; ++i )
            {
                const size_t c = (size_t) j * (size_t) columns + (size_t) i;

                if( node[s][c] < 0 )
                    continue;

                const size_t w = (size_t) j * (size_t) ( columns + 1 ) + (size_t) i;

                if( i > 0 && node[s][c - 1] >= 0 )
                    link( node[s][c - 1], node[s][c], sheet * sides[s].across[w] / sides[s].acrossWay[w] );

                if( j > 0 && node[s][c - (size_t) columns] >= 0 )
                    link( node[s][c - (size_t) columns], node[s][c], sheet * sides[s].down[c] / sides[s].downWay[c] );
            }
        }
    }

    for( const Wall& w : walls )
        link( w.a, w.b, w.siemens );

    for( const Link& r : rims )
        link( r.a, r.b, r.siemens );

    // only what hangs together with a source carries current
    const int        root = groups.Of( source );
    std::vector<int> number( groups.parent.size(), -1 );
    int              unknowns = 0;

    {
        const Csr        all = matrixOf( links, (int) groups.parent.size() );
        std::vector<int> waiting { root };
        std::vector<char> seen( groups.parent.size(), 0 );
        seen[(size_t) root] = 1;

        while( !waiting.empty() )
        {
            const int n = waiting.back();
            waiting.pop_back();

            for( int k = all.begin[(size_t) n]; k < all.begin[(size_t) n + 1]; ++k )
            {
                const int c = all.column[(size_t) k];

                if( !seen[(size_t) c] )
                {
                    seen[(size_t) c] = 1;
                    waiting.push_back( c );
                }
            }
        }

        // in the order of the grid, so that neighbours stay close in memory
        for( size_t n = 0; n < seen.size(); ++n )
        {
            if( seen[n] && (int) n != root )
                number[n] = unknowns++;
        }

        number[(size_t) root] = unknowns;
    }

    std::vector<Link> kept;
    kept.reserve( links.size() );

    for( const Link& l : links )
    {
        if( number[(size_t) l.a] >= 0 )
            kept.push_back( { number[(size_t) l.a], number[(size_t) l.b], l.siemens } );
    }

    std::vector<Link>().swap( links ); // the ground of a large board has millions

    std::vector<double> amps( (size_t) unknowns, 0.0 ), drop;
    bool                any = false;

    for( size_t k = 0; k < aSettings.loads.size(); ++k )
    {
        const FlowLoad&  l = aSettings.loads[k];
        const int        n = number[(size_t) groups.Of( loadHub[k] )];
        FlowResult::Load load;
        load.pad = l.pad;
        load.amps = l.amps;
        load.connected = n >= 0;
        aResult.loads.push_back( load );

        if( n < 0 )
            continue;

        any = true;
        aResult.amps += l.amps;

        if( n < unknowns )
            amps[(size_t) n] += l.amps;
    }

    if( !any )
    {
        aError = Tr( "No copper leads from the source to the chosen pads" );
        return false;
    }

    aResult.unknowns = unknowns;

    if( unknowns > 0 )
    {
        Csr matrix = matrixOf( kept, unknowns );
        std::vector<Link>().swap( kept );
        Multigrid grid( std::move( matrix ) );
        aResult.steps = solve( grid, amps, drop, aGoOn );

        if( aResult.steps < 0 )
        {
            aError = aResult.steps == -1 ? "" : Tr( "No answer was found" );
            return false;
        }
    }

    drop.push_back( 0.0 ); // the sources

    auto dropOf = [&]( int aNode )
    {
        const int n = number[(size_t) groups.Of( aNode )];
        return n < 0 ? std::numeric_limits<double>::quiet_NaN() : drop[(size_t) n];
    };

    for( size_t k = 0; k < aResult.loads.size(); ++k )
    {
        FlowResult::Load& l = aResult.loads[k];

        if( l.connected )
        {
            l.drop = dropOf( loadHub[k] );
            aResult.watts += l.drop * l.amps;
            aResult.maxDrop = std::max( aResult.maxDrop, l.drop );
        }
    }

    for( const Wall& w : walls )
    {
        const double through = std::fabs( dropOf( w.a ) - dropOf( w.b ) ) * w.siemens;

        if( through > 1e-6 * aResult.amps )
            aResult.barrels.push_back( { w.type, w.index, w.from, w.to, through } );
    }

    std::sort( aResult.barrels.begin(), aResult.barrels.end(),
               []( const FlowResult::Barrel& a, const FlowResult::Barrel& b ) { return a.amps > b.amps; } );

    // the field in every cell: the mean over its two sides that have copper
    for( size_t s = 0; s < sets.size(); ++s )
    {
        FlowResult::Sheet sheet;
        sheet.layer = sets[s].layer;
        sheet.thickness = thickness[stackPlace( sheet.layer )];
        sheet.copper = sets[s].copper;
        sheet.drop.assign( cells, std::numeric_limits<float>::quiet_NaN() );
        sheet.density.assign( cells, std::numeric_limits<float>::quiet_NaN() );

        for( size_t c = 0; c < cells; ++c )
        {
            if( node[s][c] >= 0 )
                sheet.drop[c] = (float) dropOf( node[s][c] );
        }

        for( int j = 0; j < rows; ++j )
        {
            for( int i = 0; i < columns; ++i )
            {
                const size_t c = (size_t) j * (size_t) columns + (size_t) i;

                if( node[s][c] < 0 || std::isnan( sheet.drop[c] ) )
                    continue;

                const double here = dropOf( node[s][c] );

                auto along = [&]( bool aBefore, bool aAfter, size_t aStep, float aOpenBefore, float aOpenAfter,
                                  float aWayBefore, float aWayAfter )
                {
                    double sum = 0, weight = 0;

                    if( aBefore && aOpenBefore > 0 )
                    {
                        sum += aOpenBefore * ( here - dropOf( node[s][c - aStep] ) ) / aWayBefore;
                        weight += aOpenBefore;
                    }

                    if( aAfter && aOpenAfter > 0 )
                    {
                        sum += aOpenAfter * ( dropOf( node[s][c + aStep] ) - here ) / aWayAfter;
                        weight += aOpenAfter;
                    }

                    return weight > 0 ? sum / weight : 0.0;
                };

                const size_t w = (size_t) j * (size_t) ( columns + 1 ) + (size_t) i;
                const double dx = along( i > 0, i + 1 < columns, 1, sides[s].across[w], sides[s].across[w + 1],
                                         sides[s].acrossWay[w], sides[s].acrossWay[w + 1] );
                const double dy = along( j > 0, j + 1 < rows, (size_t) columns, sides[s].down[c],
                                         sides[s].down[c + (size_t) columns], sides[s].downWay[c],
                                         sides[s].downWay[c + (size_t) columns] );
                const double density = std::hypot( dx, dy ) / ( aResult.cell * rho );
                sheet.density[c] = (float) density;

                if( density > aResult.maxDensity )
                {
                    aResult.maxDensity = density;
                    aResult.hottest = Pt( aResult.x0 + ( i + 0.5 ) * aResult.cell, aResult.y0 + ( j + 0.5 ) * aResult.cell );
                    aResult.hottestLayer = sheet.layer;
                }
            }
        }

        aResult.sheets.push_back( std::move( sheet ) );
    }

    // the few cells at sharp corners would leave everything else at the dark end of a scale
    std::vector<float> all;

    for( const FlowResult::Sheet& sheet : aResult.sheets )
    {
        for( float v : sheet.density )
        {
            if( v > 0 )
                all.push_back( v );
        }
    }

    if( !all.empty() )
    {
        const auto place = all.begin() + (std::ptrdiff_t) ( all.size() * 995 / 1000 );
        std::nth_element( all.begin(), place, all.end() );
        aResult.usualDensity = *place;
    }

    return true;
}


std::vector<float> FlowTriangles( const FlowResult& aResult, size_t aSheet, bool aDensity, int aStep, int aSteps )
{
    std::vector<float> out;

    if( aSheet >= aResult.sheets.size() || aStep < 0 || aStep >= aSteps )
        return out;

    const FlowResult::Sheet&  sheet = aResult.sheets[aSheet];
    const std::vector<float>& cells = aDensity ? sheet.density : sheet.drop;
    const double              least = ( aDensity ? aResult.usualDensity : aResult.maxDrop ) * aStep / aSteps;

    if( aStep > 0 && least <= 0 )
        return out;

    // the cells of each row that are high enough, as long boxes
    NmPaths boxes;
    auto    x = [&]( int i ) { return ToNm( aResult.x0 + i * aResult.cell ); };
    auto    y = [&]( int j ) { return ToNm( aResult.y0 + j * aResult.cell ); };

    for( int j = 0; j < aResult.rows; ++j )
    {
        for( int i = 0; i < aResult.columns; ++i )
        {
            auto high = [&]( int k )
            {
                const float v = cells[(size_t) j * (size_t) aResult.columns + (size_t) k];
                return aStep == 0 ? !std::isnan( v ) : v >= least;
            };

            if( !high( i ) )
                continue;

            const int first = i;

            while( i < aResult.columns && high( i ) )
                ++i;

            boxes.push_back( { NmPoint( x( first ), y( j ) ), NmPoint( x( i ), y( j ) ), NmPoint( x( i ), y( j + 1 ) ),
                               NmPoint( x( first ), y( j + 1 ) ) } );
        }
    }

    // they end where the copper ends
    for( const NmPiece& piece : Pieces( Intersect( Union( boxes ), sheet.copper ) ) )
    {
        std::vector<std::vector<std::array<double, 2>>> rings;

        auto add = [&]( const NmPath& aPath )
        {
            rings.emplace_back();

            for( const NmPoint& p : aPath )
                rings.back().push_back( { (double) p.x / 1e6, (double) p.y / 1e6 } );
        };

        add( piece.outline );

        for( const NmPath& hole : piece.holes )
            add( hole );

        std::vector<const std::array<double, 2>*> points;

        for( const auto& ring : rings )
        {
            for( const auto& p : ring )
                points.push_back( &p );
        }

        for( uint32_t k : mapbox::earcut<uint32_t>( rings ) )
        {
            out.push_back( (float) ( *points[k] )[0] );
            out.push_back( (float) ( *points[k] )[1] );
        }
    }

    return out;
}

} // namespace kp
